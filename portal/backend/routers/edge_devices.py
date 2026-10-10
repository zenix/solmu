# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
Edge Device CRUD endpoints.

  GET    /api/edge-devices         – list all edge devices with last push info
  POST   /api/edge-devices         – create an edge device
  GET    /api/edge-devices/{id}    – get edge device + last 20 push events
  PUT    /api/edge-devices/{id}    – update label / description
  DELETE /api/edge-devices/{id}    – delete (push_events retain, FK → NULL)
"""

from __future__ import annotations

from typing import Any, Optional

from fastapi import APIRouter, Depends, HTTPException
from fastapi.responses import JSONResponse
from sqlalchemy import select
from sqlalchemy.ext.asyncio import AsyncSession

from database import get_db
from models.db import Config, EdgeDevice, PushEvent
from models.edge_devices import EdgeDeviceCreate, EdgeDeviceUpdate

router = APIRouter(prefix="/edge-devices", tags=["edge-devices"])


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def _device_to_dict(d: EdgeDevice, last_push: Optional[dict] = None) -> dict[str, Any]:
    result: dict[str, Any] = {
        "id":                            d.id,
        "label":                         d.label,
        "description":                   d.description,
        "hmac_key_configured":           bool(d.hmac_key_hex),
        "topic_prefix":                  d.topic_prefix,
        "wifi_prov_hmac_key_configured": bool(d.wifi_prov_hmac_key_hex),
        "push_server_url":               d.push_server_url,
        "created_at":                    d.created_at.isoformat() if d.created_at else None,
    }
    if last_push is not None:
        result["last_push"] = last_push
    return result


def _push_to_dict(ev: PushEvent, config_label: Optional[str] = None) -> dict[str, Any]:
    return {
        "id":             ev.id,
        "config_version": ev.config_version,
        "config_label":   config_label,
        "push_method":    ev.push_method,
        "target":         ev.target,
        "status":         ev.status,
        "layer":          ev.layer,
        "error_message":  ev.error_message,
        "ack_payload":    ev.ack_payload,
        "edge_device_id": ev.edge_device_id,
        "pushed_at":      ev.pushed_at.isoformat() if ev.pushed_at else None,
        "acked_at":       ev.acked_at.isoformat() if ev.acked_at else None,
    }


# ---------------------------------------------------------------------------
# GET /api/edge-devices
# ---------------------------------------------------------------------------

@router.get("", summary="List all edge devices")
async def list_edge_devices(db: AsyncSession = Depends(get_db)) -> JSONResponse:
    result = await db.execute(
        select(EdgeDevice).order_by(EdgeDevice.created_at.desc())
    )
    devices = list(result.scalars().all())

    device_list = []
    for d in devices:
        last_push_result = await db.execute(
            select(PushEvent, Config.label.label("config_label"))
            .outerjoin(Config, Config.id == PushEvent.config_id)
            .where(PushEvent.edge_device_id == d.id)
            .order_by(PushEvent.pushed_at.desc())
            .limit(1)
        )
        row = last_push_result.first()
        last_push = _push_to_dict(row[0], row[1]) if row else None
        device_list.append(_device_to_dict(d, last_push))

    return JSONResponse(content={"edge_devices": device_list, "total": len(device_list)})


# ---------------------------------------------------------------------------
# POST /api/edge-devices
# ---------------------------------------------------------------------------

@router.post("", summary="Create an edge device", status_code=201)
async def create_edge_device(
    body: EdgeDeviceCreate,
    db:   AsyncSession = Depends(get_db),
) -> JSONResponse:
    existing = await db.get(EdgeDevice, body.id)
    if existing is not None:
        raise HTTPException(
            status_code=409,
            detail=f"Edge device with id '{body.id}' already exists",
        )

    device = EdgeDevice(
        id=body.id,
        label=body.label,
        description=body.description,
        hmac_key_hex=body.hmac_key_hex,
        topic_prefix=body.topic_prefix,
        wifi_prov_hmac_key_hex=body.wifi_prov_hmac_key_hex,
        push_server_url=body.push_server_url,
    )
    db.add(device)
    await db.flush()
    await db.refresh(device)
    await db.commit()

    return JSONResponse(status_code=201, content={"edge_device": _device_to_dict(device)})


# ---------------------------------------------------------------------------
# GET /api/edge-devices/{id}
# ---------------------------------------------------------------------------

@router.get("/{device_id}", summary="Get edge device with push history")
async def get_edge_device(
    device_id: str,
    db:        AsyncSession = Depends(get_db),
) -> JSONResponse:
    device = await db.get(EdgeDevice, device_id)
    if device is None:
        raise HTTPException(status_code=404, detail=f"Edge device '{device_id}' not found")

    push_result = await db.execute(
        select(PushEvent, Config.label.label("config_label"))
        .outerjoin(Config, Config.id == PushEvent.config_id)
        .where(PushEvent.edge_device_id == device_id)
        .order_by(PushEvent.pushed_at.desc())
        .limit(20)
    )
    push_history = [_push_to_dict(ev, config_label) for ev, config_label in push_result.all()]

    return JSONResponse(content={
        "edge_device":  _device_to_dict(device),
        "push_history": push_history,
    })


# ---------------------------------------------------------------------------
# PUT /api/edge-devices/{id}
# ---------------------------------------------------------------------------

@router.put("/{device_id}", summary="Update edge device label / description")
async def update_edge_device(
    device_id: str,
    body:      EdgeDeviceUpdate,
    db:        AsyncSession = Depends(get_db),
) -> JSONResponse:
    device = await db.get(EdgeDevice, device_id)
    if device is None:
        raise HTTPException(status_code=404, detail=f"Edge device '{device_id}' not found")

    if body.label is not None:
        device.label = body.label
    if body.description is not None:
        device.description = body.description
    if body.hmac_key_hex is not None:
        # Empty string clears the key; non-empty sets it.
        device.hmac_key_hex = body.hmac_key_hex or None
    if body.topic_prefix is not None:
        device.topic_prefix = body.topic_prefix or None
    if body.wifi_prov_hmac_key_hex is not None:
        device.wifi_prov_hmac_key_hex = body.wifi_prov_hmac_key_hex or None
    if body.push_server_url is not None:
        device.push_server_url = body.push_server_url or None

    await db.commit()
    await db.refresh(device)

    return JSONResponse(content={"edge_device": _device_to_dict(device)})


# ---------------------------------------------------------------------------
# DELETE /api/edge-devices/{id}
# ---------------------------------------------------------------------------

@router.delete("/{device_id}", summary="Delete an edge device")
async def delete_edge_device(
    device_id: str,
    db:        AsyncSession = Depends(get_db),
) -> JSONResponse:
    device = await db.get(EdgeDevice, device_id)
    if device is None:
        raise HTTPException(status_code=404, detail=f"Edge device '{device_id}' not found")

    await db.delete(device)
    await db.commit()

    return JSONResponse(content={"deleted": device_id})
