# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
Config endpoints — compatibility shim for the "Default" named configuration.

These endpoints preserve backward compatibility with external tools or scripts
that were written before multi-configuration support was added.  All operations
are automatically forwarded to the named configuration whose name is "Default".

  GET  /api/config           – return current config (Default named config)
  PUT  /api/config           – save new config version (Default named config)
  GET  /api/config/export    – download config as JSON file
  POST /api/config/push/mqtt   – push via MQTT
  POST /api/config/push/serial – push via serial
  POST /api/config/validate  – validate config only
  GET  /api/config/history   – list all config versions
  GET  /api/config/push/history – list push events
"""

from __future__ import annotations

import json
import time
from datetime import datetime
from typing import Any, Optional

from fastapi import APIRouter, Depends, HTTPException, Response
from fastapi.responses import JSONResponse
from pydantic import BaseModel
from sqlalchemy.ext.asyncio import AsyncSession

from database import get_db
from models.config import ConfigDocument, SaveConfigRequest
from services.config_store import (
    create_push_event,
    get_push_history,
    resolve_hmac_key,
    resolve_topic_prefix,
    save_config,
    update_push_event_status,
)
from services.mqtt_client import mqtt_service
from services.named_config_service import (
    get_latest_version,
    get_named_config_by_name,
    get_version_history,
)
from services.credential_crypto import credential_crypto
from services.serial_client import serial_service
from validators.config_validator import validate_config

router = APIRouter(prefix="/config", tags=["config"])

_DEFAULT_NAME = "Default"


# ---------------------------------------------------------------------------
# Helper: resolve the "Default" named config, raising 404 if missing
# ---------------------------------------------------------------------------

async def _get_default_nc_id(db: AsyncSession) -> int:
    nc = await get_named_config_by_name(db, _DEFAULT_NAME)
    if nc is None:
        raise HTTPException(
            status_code=404,
            detail=(
                f"No named configuration called '{_DEFAULT_NAME}' found. "
                "This shim endpoint requires a configuration named 'Default'."
            ),
        )
    return nc.id


def _config_row_to_record(row) -> dict[str, Any]:
    return {
        "id":               row.id,
        "named_config_id":  row.named_config_id,
        "version":          row.version,
        "label":            row.label,
        "description":      row.description,
        "config_json":      row.config_json,
        "is_valid":         row.is_valid,
        "created_at":       row.created_at.isoformat() if row.created_at else None,
    }


# ---------------------------------------------------------------------------
# GET /api/config
# ---------------------------------------------------------------------------

@router.get("", summary="Get current config (Default configuration)")
async def get_config(db: AsyncSession = Depends(get_db)) -> JSONResponse:
    nc_id = await _get_default_nc_id(db)
    row   = await get_latest_version(db, nc_id)
    if row is None:
        return JSONResponse(content={
            "id":               None,
            "named_config_id":  nc_id,
            "version":          None,
            "label":            None,
            "description":      None,
            "config_json":      {"devices": [], "pipelines": []},
            "is_valid":         False,
            "created_at":       None,
        })
    return JSONResponse(content=_config_row_to_record(row))


# ---------------------------------------------------------------------------
# PUT /api/config
# ---------------------------------------------------------------------------

@router.put("", summary="Save new config version (Default configuration)")
async def put_config(
    body: SaveConfigRequest,
    db:   AsyncSession = Depends(get_db),
) -> JSONResponse:
    nc_id       = await _get_default_nc_id(db)
    config_dict = body.config.model_dump()
    errors      = validate_config(config_dict)
    is_valid    = len(errors) == 0

    new_row = await save_config(
        db              = db,
        named_config_id = nc_id,
        config_json     = config_dict,
        label           = body.label,
        description     = body.description,
        is_valid        = is_valid,
    )

    # Encrypt sensitive credential fields for at-rest storage, mirroring
    # the same call in configurations.py.
    stored_config = credential_crypto.process_config_for_storage(new_row.config_json)
    if stored_config is not new_row.config_json:
        new_row.config_json = stored_config
        await db.commit()

    return JSONResponse(
        status_code=201,
        content={
            **_config_row_to_record(new_row),
            "validation_errors": errors,
        },
    )


# ---------------------------------------------------------------------------
# GET /api/config/export
# ---------------------------------------------------------------------------

@router.get("/export", summary="Download current config as JSON file")
async def export_config(db: AsyncSession = Depends(get_db)) -> Response:
    nc_id = await _get_default_nc_id(db)
    row   = await get_latest_version(db, nc_id)
    if row is None:
        raise HTTPException(status_code=404, detail="No config found")

    filename   = f"config_v{row.version}.json"
    json_bytes = json.dumps(row.config_json, indent=2).encode("utf-8")
    return Response(
        content    = json_bytes,
        media_type = "application/json",
        headers    = {"Content-Disposition": f'attachment; filename="{filename}"'},
    )


# ---------------------------------------------------------------------------
# POST /api/config/validate
# ---------------------------------------------------------------------------

class ValidateRequest(BaseModel):
    config: ConfigDocument


@router.post("/validate", summary="Validate config and return errors")
async def validate_endpoint(body: ValidateRequest) -> JSONResponse:
    errors = validate_config(body.config.model_dump())
    return JSONResponse(content={"valid": len(errors) == 0, "errors": errors})


# ---------------------------------------------------------------------------
# GET /api/config/history
# ---------------------------------------------------------------------------

@router.get("/history", summary="List all config versions (Default configuration)")
async def config_history(
    limit: int = 20,
    db:    AsyncSession = Depends(get_db),
) -> JSONResponse:
    nc_id = await _get_default_nc_id(db)
    rows  = await get_version_history(db, nc_id, limit=limit)
    return JSONResponse(content=[_config_row_to_record(r) for r in rows])


# ---------------------------------------------------------------------------
# GET /api/config/push/history
# ---------------------------------------------------------------------------

@router.get("/push/history", summary="List push events (Default configuration)")
async def push_history(
    limit: int = 20,
    db:    AsyncSession = Depends(get_db),
) -> JSONResponse:
    nc_id  = await _get_default_nc_id(db)
    events = await get_push_history(db, limit=limit, named_config_id=nc_id)
    for ev in events:
        for k, v in ev.items():
            if isinstance(v, datetime):
                ev[k] = v.isoformat()
    return JSONResponse(content=events)


# ---------------------------------------------------------------------------
# POST /api/config/push/mqtt
# ---------------------------------------------------------------------------

class MqttPushRequest(BaseModel):
    topic_prefix:   Optional[str] = None
    hmac_key_hex:   Optional[str] = None
    layer:          str = "ota"
    edge_device_id: Optional[str] = None


@router.post("/push/mqtt", summary="Push current config via MQTT (Default configuration)")
async def push_via_mqtt(
    body: MqttPushRequest,
    db:   AsyncSession = Depends(get_db),
) -> JSONResponse:
    nc_id = await _get_default_nc_id(db)
    row   = await get_latest_version(db, nc_id)
    if row is None:
        raise HTTPException(status_code=404, detail="No config to push")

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
        # push_event.id is monotonic within a DB lifecycle, but resets on
        # DB rebuild.  The device NVS counter persists in flash, so epoch
        # seconds as a floor ensures versions always exceed previous values.
        ota_version = max(push_event.id, int(time.time()))
        mqtt_service.push_config(
            config_json  = config,
            version      = ota_version,
            hmac_key_hex = hmac_key,
        )

        mqtt_service._topic_prefix = original_prefix
    except RuntimeError as exc:
        await update_push_event_status(
            db=db, push_id=push_event.id, status="error", error_message=str(exc)
        )
        raise HTTPException(status_code=502, detail=str(exc))

    await update_push_event_status(db=db, push_id=push_event.id, status="sent")

    return JSONResponse(content={
        "push_event_id":  push_event.id,
        "status":         "sent",
        "config_version": row.version,
    })


# ---------------------------------------------------------------------------
# POST /api/config/push/serial
# ---------------------------------------------------------------------------

class SerialPushRequest(BaseModel):
    layer:          str = "ota"
    edge_device_id: Optional[str] = None


@router.post("/push/serial", summary="Push current config via serial (Default configuration)")
async def push_via_serial(
    body: SerialPushRequest,
    db:   AsyncSession = Depends(get_db),
) -> JSONResponse:
    nc_id = await _get_default_nc_id(db)
    row   = await get_latest_version(db, nc_id)
    if row is None:
        raise HTTPException(status_code=404, detail="No config to push")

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
            db=db, push_id=push_event.id, status="error", error_message=str(exc)
        )
        raise HTTPException(status_code=502, detail=str(exc))

    await update_push_event_status(db=db, push_id=push_event.id, status="sent")

    return JSONResponse(content={
        "push_event_id":  push_event.id,
        "status":         "sent",
        "config_version": row.version,
    })
