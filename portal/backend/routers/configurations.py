# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
Named configuration endpoints.

A named configuration maps devices to pipelines with per-device auth profiles.
Each named configuration maintains its own versioned snapshot history.

  GET    /api/configurations                       – list all named configs
  POST   /api/configurations                       – create named config
  GET    /api/configurations/{id}                  – get named config detail
  PUT    /api/configurations/{id}                  – update name/description/mappings
  DELETE /api/configurations/{id}                  – delete (rejected if push history exists)

  GET    /api/configurations/{id}/config           – get latest version snapshot
  POST   /api/configurations/{id}/validate         – validate latest config
  PUT    /api/configurations/{id}/config           – save new version snapshot
  GET    /api/configurations/{id}/history          – list version history
  POST   /api/configurations/{id}/push/mqtt        – push via MQTT
  POST   /api/configurations/{id}/push/serial      – push via Serial
  GET    /api/configurations/{id}/push/history     – push history for this config
  GET    /api/configurations/{id}/export           – download latest snapshot as JSON file
"""

from __future__ import annotations

import json
import time
from datetime import datetime, timezone
from typing import Any, Optional

from fastapi import APIRouter, Depends, HTTPException, Response
from fastapi.responses import JSONResponse
from pydantic import BaseModel
from sqlalchemy import func, select
from sqlalchemy.ext.asyncio import AsyncSession

from database import get_db
from models.db import Config, NamedConfiguration, PushEvent
from models.named_config import (
    NamedConfigCreate,
    NamedConfigUpdate,
    PipelineMapping,
    SaveNamedConfigVersionRequest,
)
from services.config_store import (
    create_push_event,
    get_push_history,
    resolve_hmac_key,
    resolve_topic_prefix,
    update_push_event_status,
)
from services.credential_crypto import credential_crypto
from services.mqtt_client import mqtt_service
from services.named_config_service import (
    assemble_config_document,
    extract_ids_from_mappings,
    get_all_named_configs,
    get_latest_version,
    get_named_config_by_id,
    get_version_history,
    save_named_config_version,
    validate_mappings_auth_compat,
    validate_pool_ids,
)
from services.serial_client import serial_service
from validators.config_validator import validate_config

router = APIRouter(prefix="/configurations", tags=["configurations"])


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def _mappings_to_dicts(mappings: list[dict] | None) -> list[dict]:
    """Normalise stored mappings to a JSON-safe list."""
    return mappings or []


def _count_unique_devices(mappings: list[dict]) -> int:
    device_ids: set[str] = set()
    for pm in mappings:
        for dm in pm.get("devices", []):
            device_ids.add(dm.get("device_id", ""))
    device_ids.discard("")
    return len(device_ids)


def _nc_to_dict(nc: NamedConfiguration, latest_version: Optional[int] = None) -> dict[str, Any]:
    mappings = _mappings_to_dicts(nc.mappings)
    return {
        "id":             nc.id,
        "name":           nc.name,
        "description":    nc.description,
        "mappings":       mappings,
        "vpn_profile_id": nc.vpn_profile_id,
        "device_count":   _count_unique_devices(mappings),
        "pipeline_count": len(mappings),
        "latest_version": latest_version,
        "created_at":     nc.created_at.isoformat() if nc.created_at else None,
        "updated_at":     nc.updated_at.isoformat() if nc.updated_at else None,
    }


def _config_row_to_dict(row: Config) -> dict[str, Any]:
    config_json = row.config_json
    if config_json:
        config_json = credential_crypto.process_config_for_response(config_json)
    return {
        "id":               row.id,
        "named_config_id":  row.named_config_id,
        "version":          row.version,
        "label":            row.label,
        "description":      row.description,
        "config_json":      config_json,
        "is_valid":         row.is_valid,
        "created_at":       row.created_at.isoformat() if row.created_at else None,
    }


async def _get_nc_or_404(db: AsyncSession, nc_id: int) -> NamedConfiguration:
    nc = await get_named_config_by_id(db, nc_id)
    if nc is None:
        raise HTTPException(status_code=404, detail=f"Configuration {nc_id} not found")
    return nc


async def _get_latest_version_number(db: AsyncSession, nc_id: int) -> Optional[int]:
    result = await db.execute(
        select(func.max(Config.version)).where(Config.named_config_id == nc_id)
    )
    return result.scalar()


# ---------------------------------------------------------------------------
# GET /api/configurations
# ---------------------------------------------------------------------------

@router.get("", summary="List all named configurations")
async def list_configurations(db: AsyncSession = Depends(get_db)) -> JSONResponse:
    configs = await get_all_named_configs(db)

    # Batch-fetch latest version numbers
    if configs:
        nc_ids = [nc.id for nc in configs]
        result = await db.execute(
            select(Config.named_config_id, func.max(Config.version).label("max_v"))
            .where(Config.named_config_id.in_(nc_ids))
            .group_by(Config.named_config_id)
        )
        version_map = {row[0]: row[1] for row in result}
    else:
        version_map = {}

    items = [_nc_to_dict(nc, version_map.get(nc.id)) for nc in configs]
    return JSONResponse(content={"configurations": items, "total": len(items)})


# ---------------------------------------------------------------------------
# POST /api/configurations
# ---------------------------------------------------------------------------

@router.post("", summary="Create a named configuration", status_code=201)
async def create_configuration(
    body: NamedConfigCreate,
    db:   AsyncSession = Depends(get_db),
) -> JSONResponse:
    # Check for duplicate name
    existing = await db.execute(
        select(NamedConfiguration).where(NamedConfiguration.name == body.name)
    )
    if existing.scalars().first() is not None:
        raise HTTPException(
            status_code=409,
            detail=f"A configuration named '{body.name}' already exists",
        )

    # Validate pool IDs from mappings
    mappings_dicts = [m.model_dump() for m in body.mappings]
    device_ids, pipeline_ids, auth_profile_ids = extract_ids_from_mappings(mappings_dicts)
    if device_ids or pipeline_ids or body.vpn_profile_id:
        errors = await validate_pool_ids(
            db, device_ids, pipeline_ids, auth_profile_ids,
            vpn_profile_id=body.vpn_profile_id,
        )
        if errors:
            raise HTTPException(status_code=422, detail=errors)

    # Validate auth profile / ingress protocol compatibility
    compat_errors = await validate_mappings_auth_compat(db, mappings_dicts)
    if compat_errors:
        raise HTTPException(status_code=422, detail=compat_errors)

    nc = NamedConfiguration(
        name           = body.name,
        description    = body.description,
        mappings       = mappings_dicts,
        vpn_profile_id = body.vpn_profile_id,
    )
    db.add(nc)
    await db.flush()
    await db.refresh(nc)
    await db.commit()

    return JSONResponse(status_code=201, content=_nc_to_dict(nc))


# ---------------------------------------------------------------------------
# GET /api/configurations/{id}
# ---------------------------------------------------------------------------

@router.get("/{nc_id}", summary="Get a named configuration")
async def get_configuration(
    nc_id: int,
    db:    AsyncSession = Depends(get_db),
) -> JSONResponse:
    nc      = await _get_nc_or_404(db, nc_id)
    latest  = await _get_latest_version_number(db, nc_id)
    return JSONResponse(content=_nc_to_dict(nc, latest))


# ---------------------------------------------------------------------------
# PUT /api/configurations/{id}
# ---------------------------------------------------------------------------

@router.put("/{nc_id}", summary="Update a named configuration")
async def update_configuration(
    nc_id: int,
    body:  NamedConfigUpdate,
    db:    AsyncSession = Depends(get_db),
) -> JSONResponse:
    nc = await _get_nc_or_404(db, nc_id)

    if body.name is not None:
        # Check uniqueness
        dup = await db.execute(
            select(NamedConfiguration)
            .where(NamedConfiguration.name == body.name)
            .where(NamedConfiguration.id != nc_id)
        )
        if dup.scalars().first() is not None:
            raise HTTPException(
                status_code=409,
                detail=f"A configuration named '{body.name}' already exists",
            )
        nc.name = body.name

    if body.description is not None:
        nc.description = body.description

    if body.vpn_profile_id is not None:
        # Empty string clears the VPN profile
        if body.vpn_profile_id == "":
            nc.vpn_profile_id = None
        else:
            errors = await validate_pool_ids(db, [], [], vpn_profile_id=body.vpn_profile_id)
            if errors:
                raise HTTPException(status_code=422, detail=errors)
            nc.vpn_profile_id = body.vpn_profile_id

    if body.mappings is not None:
        mappings_dicts = [m.model_dump() for m in body.mappings]
        device_ids, pipeline_ids, auth_profile_ids = extract_ids_from_mappings(mappings_dicts)
        errors = await validate_pool_ids(db, device_ids, pipeline_ids, auth_profile_ids)
        if errors:
            raise HTTPException(status_code=422, detail=errors)
        compat_errors = await validate_mappings_auth_compat(db, mappings_dicts)
        if compat_errors:
            raise HTTPException(status_code=422, detail=compat_errors)
        nc.mappings = mappings_dicts

    nc.updated_at = datetime.now(timezone.utc)
    await db.commit()
    await db.refresh(nc)

    latest = await _get_latest_version_number(db, nc_id)
    return JSONResponse(content=_nc_to_dict(nc, latest))


# ---------------------------------------------------------------------------
# DELETE /api/configurations/{id}
# ---------------------------------------------------------------------------

@router.delete("/{nc_id}", summary="Delete a named configuration", status_code=204)
async def delete_configuration(
    nc_id: int,
    db:    AsyncSession = Depends(get_db),
) -> Response:
    nc = await _get_nc_or_404(db, nc_id)

    # Delete any push events referencing this configuration first
    pe_rows = await db.execute(
        select(PushEvent).where(PushEvent.named_config_id == nc_id)
    )
    for pe in pe_rows.scalars().all():
        await db.delete(pe)

    # Delete all config versions for this named config
    configs_result = await db.execute(
        select(Config).where(Config.named_config_id == nc_id)
    )
    for cfg in configs_result.scalars().all():
        await db.delete(cfg)

    await db.delete(nc)
    await db.commit()
    return Response(status_code=204)


# ---------------------------------------------------------------------------
# GET /api/configurations/{id}/config  – current assembled snapshot
# ---------------------------------------------------------------------------

@router.get("/{nc_id}/config", summary="Get the latest config snapshot")
async def get_configuration_config(
    nc_id: int,
    db:    AsyncSession = Depends(get_db),
) -> JSONResponse:
    nc  = await _get_nc_or_404(db, nc_id)
    row = await get_latest_version(db, nc_id)

    if row is None:
        # No saved versions yet — assemble a live preview from pool
        config_dict, _assembly_errors = await assemble_config_document(
            db, nc.mappings or [], vpn_profile_id=nc.vpn_profile_id,
        )
        config_dict = credential_crypto.process_config_for_response(config_dict)
        return JSONResponse(content={
            "id":              None,
            "named_config_id": nc_id,
            "version":         None,
            "label":           None,
            "description":     None,
            "config_json":     config_dict,
            "is_valid":        False,
            "created_at":      None,
        })

    return JSONResponse(content=_config_row_to_dict(row))


# ---------------------------------------------------------------------------
# POST /api/configurations/{id}/validate  – validate current config
# ---------------------------------------------------------------------------

@router.post("/{nc_id}/validate", summary="Validate the latest config snapshot")
async def validate_configuration(
    nc_id: int,
    db:    AsyncSession = Depends(get_db),
) -> JSONResponse:
    nc  = await _get_nc_or_404(db, nc_id)
    row = await get_latest_version(db, nc_id)

    if row is not None:
        config_dict = row.config_json
        assembly_errors: list[str] = []
    else:
        config_dict, assembly_errors = await assemble_config_document(
            db, nc.mappings or [], vpn_profile_id=nc.vpn_profile_id,
        )

    validation_errors = validate_config(config_dict)
    all_errors = assembly_errors + validation_errors
    return JSONResponse(content={"valid": len(all_errors) == 0, "errors": all_errors})


# ---------------------------------------------------------------------------
# PUT /api/configurations/{id}/config  – save new version snapshot
# ---------------------------------------------------------------------------

@router.put("/{nc_id}/config", summary="Save a new version snapshot", status_code=201)
async def save_configuration_config(
    nc_id: int,
    body:  SaveNamedConfigVersionRequest,
    db:    AsyncSession = Depends(get_db),
) -> JSONResponse:
    await _get_nc_or_404(db, nc_id)

    # Validate pool IDs
    mappings_dicts = [m.model_dump() for m in body.mappings]
    device_ids, pipeline_ids, auth_profile_ids = extract_ids_from_mappings(mappings_dicts)
    errors = await validate_pool_ids(db, device_ids, pipeline_ids, auth_profile_ids)
    if errors:
        raise HTTPException(status_code=422, detail=errors)

    # Validate auth profile / ingress protocol compatibility
    compat_errors = await validate_mappings_auth_compat(db, mappings_dicts)
    if compat_errors:
        raise HTTPException(status_code=422, detail=compat_errors)

    new_row, validation_errors = await save_named_config_version(
        db          = db,
        nc_id       = nc_id,
        mappings    = mappings_dicts,
        label       = body.label,
        description = body.description,
    )

    # Apply server-side credential processing before persisting the final form.
    stored_config = credential_crypto.process_config_for_storage(new_row.config_json)
    if stored_config is not new_row.config_json:
        new_row.config_json = stored_config
        await db.commit()
        await db.refresh(new_row)

    return JSONResponse(
        status_code=201,
        content={
            **_config_row_to_dict(new_row),
            "validation_errors": validation_errors,
        },
    )


# ---------------------------------------------------------------------------
# GET /api/configurations/{id}/history
# ---------------------------------------------------------------------------

@router.get("/{nc_id}/history", summary="List version history for a named configuration")
async def get_configuration_history(
    nc_id: int,
    limit: int = 20,
    db:    AsyncSession = Depends(get_db),
) -> JSONResponse:
    await _get_nc_or_404(db, nc_id)
    rows = await get_version_history(db, nc_id, limit=limit)
    return JSONResponse(content=[_config_row_to_dict(r) for r in rows])


# ---------------------------------------------------------------------------
# POST /api/configurations/{id}/push/mqtt
# ---------------------------------------------------------------------------

class MqttPushRequest(BaseModel):
    topic_prefix:   Optional[str] = None
    hmac_key_hex:   Optional[str] = None
    layer:          str = "ota"
    edge_device_id: Optional[str] = None


@router.post("/{nc_id}/push/mqtt", summary="Push latest config via MQTT")
async def push_via_mqtt(
    nc_id: int,
    body:  MqttPushRequest,
    db:    AsyncSession = Depends(get_db),
) -> JSONResponse:
    nc = await _get_nc_or_404(db, nc_id)

    row = await get_latest_version(db, nc_id)
    if row is None:
        raise HTTPException(
            status_code=404,
            detail=f"Configuration '{nc.name}' has no saved versions. Save a version first.",
        )

    status_info = mqtt_service.get_status()
    if not status_info["connected"]:
        raise HTTPException(status_code=503, detail="MQTT broker not connected")

    try:
        hmac_key = await resolve_hmac_key(db, body.hmac_key_hex, body.edge_device_id)
    except ValueError as exc:
        raise HTTPException(status_code=422, detail=str(exc))

    broker_url   = status_info["broker_url"]
    topic_prefix = await resolve_topic_prefix(
        db, body.topic_prefix, body.edge_device_id, status_info["topic_prefix"],
    )

    push_event = await create_push_event(
        db              = db,
        config_id       = row.id,
        config_version  = row.version,
        push_method     = "mqtt",
        target          = f"{broker_url}/{topic_prefix}/update",
        layer           = body.layer,
        status          = "pending",
        edge_device_id  = body.edge_device_id,
        named_config_id = nc_id,
    )

    try:
        original_prefix = mqtt_service._topic_prefix
        mqtt_service._topic_prefix = topic_prefix

        config = credential_crypto.process_config_for_push(row.config_json)

        # Use max(push_event.id, epoch_seconds) as the OTA version.
        # push_event.id is monotonic within a DB lifecycle, but its sequence
        # resets on DB rebuild (docker compose down -v).  The device's NVS
        # counter persists in flash, so epoch seconds as a floor guarantees
        # the version always exceeds any previously accepted value.
        ota_version = max(push_event.id, int(time.time()))
        mqtt_service.push_config(
            config_json  = config,
            version      = ota_version,
            hmac_key_hex = hmac_key,
        )

        mqtt_service._topic_prefix = original_prefix
    except RuntimeError as exc:
        await update_push_event_status(
            db            = db,
            push_id       = push_event.id,
            status        = "error",
            error_message = str(exc),
        )
        raise HTTPException(status_code=502, detail=str(exc))

    await update_push_event_status(db=db, push_id=push_event.id, status="sent")

    return JSONResponse(content={
        "push_event_id":  push_event.id,
        "status":         "sent",
        "config_version": row.version,
    })


# ---------------------------------------------------------------------------
# POST /api/configurations/{id}/push/serial
# ---------------------------------------------------------------------------

class SerialPushRequest(BaseModel):
    layer:          str = "ota"
    edge_device_id: Optional[str] = None


@router.post("/{nc_id}/push/serial", summary="Push latest config via Serial")
async def push_via_serial(
    nc_id: int,
    body:  SerialPushRequest,
    db:    AsyncSession = Depends(get_db),
) -> JSONResponse:
    nc = await _get_nc_or_404(db, nc_id)

    row = await get_latest_version(db, nc_id)
    if row is None:
        raise HTTPException(
            status_code=404,
            detail=f"Configuration '{nc.name}' has no saved versions. Save a version first.",
        )

    status_info = serial_service.get_status()
    if not status_info["connected"]:
        raise HTTPException(status_code=503, detail="Serial port not connected")

    push_event = await create_push_event(
        db              = db,
        config_id       = row.id,
        config_version  = row.version,
        push_method     = "serial",
        target          = status_info["port"],
        layer           = body.layer,
        status          = "pending",
        edge_device_id  = body.edge_device_id,
        named_config_id = nc_id,
    )

    config = credential_crypto.process_config_for_push(row.config_json)
    config_str = json.dumps(config, separators=(",", ":"))

    try:
        serial_service.push_config(config_str)
    except RuntimeError as exc:
        await update_push_event_status(
            db            = db,
            push_id       = push_event.id,
            status        = "error",
            error_message = str(exc),
        )
        raise HTTPException(status_code=502, detail=str(exc))

    await update_push_event_status(db=db, push_id=push_event.id, status="sent")

    return JSONResponse(content={
        "push_event_id":  push_event.id,
        "status":         "sent",
        "config_version": row.version,
    })


# ---------------------------------------------------------------------------
# GET /api/configurations/{id}/push/history
# ---------------------------------------------------------------------------

@router.get("/{nc_id}/push/history", summary="Push history for a named configuration")
async def push_history(
    nc_id: int,
    limit: int = 20,
    db:    AsyncSession = Depends(get_db),
) -> JSONResponse:
    await _get_nc_or_404(db, nc_id)
    events = await get_push_history(db, limit=limit, named_config_id=nc_id)
    for ev in events:
        for k, v in ev.items():
            if isinstance(v, datetime):
                ev[k] = v.isoformat()
    return JSONResponse(content=events)


# ---------------------------------------------------------------------------
# GET /api/configurations/{id}/export
# ---------------------------------------------------------------------------

@router.get("/{nc_id}/export", summary="Download latest config snapshot as JSON")
async def export_configuration(
    nc_id: int,
    db:    AsyncSession = Depends(get_db),
) -> Response:
    nc  = await _get_nc_or_404(db, nc_id)
    row = await get_latest_version(db, nc_id)

    if row is not None:
        config_dict = row.config_json
        version_tag = f"v{row.version}"
    else:
        # No saved versions yet — assemble a live preview from pool
        config_dict, _assembly_errors = await assemble_config_document(
            db, nc.mappings or [], vpn_profile_id=nc.vpn_profile_id,
        )
        version_tag = "draft"

    config_dict = credential_crypto.process_config_for_push(config_dict)

    safe_name  = nc.name.replace(" ", "_")
    filename   = f"config-{safe_name}-{version_tag}.json"
    json_bytes = json.dumps(config_dict, indent=2).encode("utf-8")

    return Response(
        content    = json_bytes,
        media_type = "application/json",
        headers    = {"Content-Disposition": f'attachment; filename="{filename}"'},
    )
