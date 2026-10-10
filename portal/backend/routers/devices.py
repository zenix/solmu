# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
Device CRUD endpoints — global device pool.

Devices are now stored in the dedicated `devices` table (global pool).
They are referenced by named configurations; no config version is created
on device mutations. Use PUT /api/configurations/{id}/config to snapshot.

  GET    /api/devices        – list all devices
  POST   /api/devices        – add a device
  PUT    /api/devices/{id}   – update a device
  DELETE /api/devices/{id}   – remove a device (409 if referenced by any configuration)
"""

from __future__ import annotations

from datetime import datetime, timezone
from typing import Any

from fastapi import APIRouter, Depends, HTTPException
from fastapi.responses import JSONResponse
from sqlalchemy import select
from sqlalchemy.ext.asyncio import AsyncSession

from database import get_db
from models.db import Device, NamedConfiguration
from models.devices import DeviceCreate, DeviceUpdate
from services.credential_crypto import credential_crypto

router = APIRouter(prefix="/devices", tags=["devices"])


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def _device_to_dict(d: Device) -> dict[str, Any]:
    result = {
        "id":     d.id,
        "label":  d.label,
        "hw_addr": d.hw_addr,
        "tags":   d.tags or [],
        "stages": d.stages or [],
    }
    if result["stages"]:
        result["stages"] = credential_crypto.process_config_for_response(
            {"_": result["stages"]}
        )["_"]
    return result


def _encrypt_device_fields(device: Device) -> None:
    """Encrypt sensitive credential fields within device JSONB columns."""
    if device.stages:
        device.stages = credential_crypto.process_config_for_storage(
            {"_": device.stages}
        )["_"]


# ---------------------------------------------------------------------------
# GET /api/devices
# ---------------------------------------------------------------------------

@router.get("", summary="List all devices")
async def list_devices(db: AsyncSession = Depends(get_db)) -> JSONResponse:
    result  = await db.execute(select(Device).order_by(Device.id))
    devices = list(result.scalars().all())

    # Build "referenced by" map: device_id → list of configuration names
    nc_result = await db.execute(select(NamedConfiguration))
    refs: dict[str, list[str]] = {}
    for nc in nc_result.scalars().all():
        for pm in (nc.mappings or []):
            for dm in pm.get("devices", []):
                did = dm.get("device_id")
                if did:
                    refs.setdefault(did, [])
                    if nc.name not in refs[did]:
                        refs[did].append(nc.name)

    device_dicts = []
    for d in devices:
        dd = _device_to_dict(d)
        dd["referenced_by"] = refs.get(d.id, [])
        device_dicts.append(dd)

    return JSONResponse(content={
        "devices": device_dicts,
        "total":   len(devices),
    })


# ---------------------------------------------------------------------------
# POST /api/devices
# ---------------------------------------------------------------------------

@router.post("", summary="Add a device to the global pool", status_code=201)
async def add_device(
    body: DeviceCreate,
    db:   AsyncSession = Depends(get_db),
) -> JSONResponse:
    existing = await db.execute(select(Device).where(Device.id == body.id))
    if existing.scalars().first() is not None:
        raise HTTPException(
            status_code=409,
            detail=f"Device with id '{body.id}' already exists",
        )

    device = Device(
        id      = body.id,
        label   = body.label,
        hw_addr = body.hw_addr,
        tags    = body.tags,
        stages  = [s.model_dump() for s in body.stages],
    )
    _encrypt_device_fields(device)
    db.add(device)
    await db.flush()
    await db.refresh(device)
    await db.commit()

    return JSONResponse(
        status_code=201,
        content={"device": _device_to_dict(device)},
    )


# ---------------------------------------------------------------------------
# PUT /api/devices/{id}
# ---------------------------------------------------------------------------

@router.put("/{device_id}", summary="Update a device in the global pool")
async def update_device(
    device_id: str,
    body:      DeviceUpdate,
    db:        AsyncSession = Depends(get_db),
) -> JSONResponse:
    result = await db.execute(select(Device).where(Device.id == device_id))
    device = result.scalars().first()
    if device is None:
        raise HTTPException(
            status_code=404,
            detail=f"Device '{device_id}' not found",
        )

    if body.label is not None:
        device.label = body.label
    if body.hw_addr is not None:
        device.hw_addr = body.hw_addr
    if body.tags is not None:
        device.tags = body.tags
    if body.stages is not None:
        device.stages = [s.model_dump() for s in body.stages]

    _encrypt_device_fields(device)

    # Explicitly update updated_at (JSONB changes may not be auto-detected)
    device.updated_at = datetime.now(timezone.utc)

    await db.commit()
    await db.refresh(device)

    return JSONResponse(content={"device": _device_to_dict(device)})


# ---------------------------------------------------------------------------
# DELETE /api/devices/{id}
# ---------------------------------------------------------------------------

@router.delete("/{device_id}", summary="Remove a device from the global pool")
async def delete_device(
    device_id: str,
    db:        AsyncSession = Depends(get_db),
) -> JSONResponse:
    result = await db.execute(select(Device).where(Device.id == device_id))
    device = result.scalars().first()
    if device is None:
        raise HTTPException(
            status_code=404,
            detail=f"Device '{device_id}' not found",
        )

    # Check if any named configuration references this device in its mappings
    nc_result = await db.execute(select(NamedConfiguration))
    affected: list[str] = []
    for nc in nc_result.scalars().all():
        for pm in (nc.mappings or []):
            if any(dm.get("device_id") == device_id for dm in pm.get("devices", [])):
                affected.append(nc.name)
                break
    if affected:
        raise HTTPException(
            status_code=409,
            detail=(
                f"Device '{device_id}' is referenced by configuration(s): "
                + ", ".join(f"'{n}'" for n in affected)
                + ". Remove it from those configurations first."
            ),
        )

    await db.delete(device)
    await db.commit()

    return JSONResponse(content={"deleted": device_id})
