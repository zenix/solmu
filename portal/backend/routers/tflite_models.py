# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
TFLite model management endpoints + model OTA push.

  GET    /api/tflite                 – list stored models (metadata only)
  POST   /api/tflite/upload          – upload a .tflite file
  GET    /api/tflite/{id}            – get model metadata
  DELETE /api/tflite/{id}            – delete a stored model
  POST   /api/tflite/{id}/push       – push model to device via MQTT chunks
  POST   /api/tflite/{id}/push-direct – push model binary to device HTTP server

  WS /ws/model_ack                   – stream model OTA ack messages to browser
"""

from __future__ import annotations

import hashlib
import hmac as hmac_module
import logging
import time

import httpx
from fastapi import APIRouter, Depends, File, Form, HTTPException, UploadFile
from fastapi.responses import JSONResponse
from sqlalchemy import select
from sqlalchemy.ext.asyncio import AsyncSession

from database import get_db
from models.db import EdgeDevice, TfliteModel
from models.tflite_models import ModelDirectPushRequest, ModelPushRequest
from services.config_store import create_ota_push_event, resolve_hmac_key, resolve_topic_prefix
from services.mqtt_client import mqtt_service

logger = logging.getLogger(__name__)
router = APIRouter(prefix="/tflite", tags=["tflite-models"])


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def _model_to_dict(m: TfliteModel) -> dict:
    return {
        "id":          m.id,
        "filename":    m.filename,
        "label":       m.label,
        "sha256":      m.sha256,
        "size_bytes":  m.size_bytes,
        "uploaded_at": m.uploaded_at.isoformat() if m.uploaded_at else None,
    }


# ---------------------------------------------------------------------------
# GET /api/tflite  – list models
# ---------------------------------------------------------------------------

@router.get("", summary="List stored TFLite models")
async def list_models(db: AsyncSession = Depends(get_db)) -> JSONResponse:
    result = await db.execute(
        select(TfliteModel).order_by(TfliteModel.uploaded_at.desc())
    )
    models = list(result.scalars().all())
    return JSONResponse(content={
        "models": [_model_to_dict(m) for m in models],
        "total":  len(models),
    })


# ---------------------------------------------------------------------------
# POST /api/tflite/upload  – upload a .tflite file
# ---------------------------------------------------------------------------

@router.post("/upload", summary="Upload a .tflite model binary", status_code=201)
async def upload_model(
    file:     UploadFile = File(...),
    filename: str        = Form(""),
    label:    str        = Form(""),
    db:       AsyncSession = Depends(get_db),
) -> JSONResponse:
    data = await file.read()
    if not data:
        raise HTTPException(status_code=400, detail="Uploaded file is empty")

    display_name = filename or file.filename or "model.tflite"
    sha256       = hashlib.sha256(data).hexdigest()
    size_bytes   = len(data)

    # Check for duplicate (by sha256)
    existing = await db.execute(
        select(TfliteModel).where(TfliteModel.sha256 == sha256)
    )
    if existing.scalar_one_or_none() is not None:
        raise HTTPException(
            status_code=409,
            detail=f"A model with sha256 {sha256[:16]}… is already stored",
        )

    model = TfliteModel(
        filename   = display_name,
        label      = label,
        sha256     = sha256,
        size_bytes = size_bytes,
        model_data = data,
    )
    db.add(model)
    await db.flush()
    await db.refresh(model)
    await db.commit()

    logger.info("Stored .tflite model '%s' (%d bytes, sha256=%s…)",
                display_name, size_bytes, sha256[:16])
    return JSONResponse(status_code=201, content={"model": _model_to_dict(model)})


# ---------------------------------------------------------------------------
# GET /api/tflite/{id}  – model metadata
# ---------------------------------------------------------------------------

@router.get("/{model_id}", summary="Get TFLite model metadata")
async def get_model(
    model_id: int,
    db:       AsyncSession = Depends(get_db),
) -> JSONResponse:
    model = await db.get(TfliteModel, model_id)
    if model is None:
        raise HTTPException(status_code=404, detail=f"Model {model_id} not found")
    return JSONResponse(content={"model": _model_to_dict(model)})


# ---------------------------------------------------------------------------
# DELETE /api/tflite/{id}
# ---------------------------------------------------------------------------

@router.delete("/{model_id}", summary="Delete a stored TFLite model")
async def delete_model(
    model_id: int,
    db:       AsyncSession = Depends(get_db),
) -> JSONResponse:
    model = await db.get(TfliteModel, model_id)
    if model is None:
        raise HTTPException(status_code=404, detail=f"Model {model_id} not found")
    await db.delete(model)
    await db.commit()
    return JSONResponse(content={"deleted": model_id})


# ---------------------------------------------------------------------------
# POST /api/tflite/{id}/push  – push model via MQTT chunks
# ---------------------------------------------------------------------------

@router.post("/{model_id}/push", summary="Push TFLite model to device via MQTT")
async def push_model(
    model_id: int,
    body:     ModelPushRequest,
    db:       AsyncSession = Depends(get_db),
) -> JSONResponse:
    model = await db.get(TfliteModel, model_id)
    if model is None:
        raise HTTPException(status_code=404, detail=f"Model {model_id} not found")

    status = mqtt_service.get_status()
    if not status["connected"]:
        raise HTTPException(
            status_code=503,
            detail="Not connected to MQTT broker. Connect first via /api/mqtt/connect.",
        )

    # Resolve topic prefix: request → per-device → MQTT default
    prefix = await resolve_topic_prefix(
        db, body.topic_prefix, body.edge_device_id, status.get("topic_prefix"),
    )

    # Resolve HMAC key: on-the-fly → per-device → global
    try:
        hmac_key = await resolve_hmac_key(db, body.hmac_key_hex, body.edge_device_id)
    except ValueError as exc:
        raise HTTPException(status_code=422, detail=str(exc))

    # Floor the version at epoch seconds so it always exceeds any
    # previously stored NVS counter, even after a database rebuild.
    ota_version = max(body.version, int(time.time()))

    try:
        session_id = mqtt_service.push_model_chunked(
            data         = bytes(model.model_data),
            topic_prefix = prefix,
            chunk_size   = body.chunk_size,
            version      = ota_version,
            hmac_key_hex = hmac_key,
        )
    except RuntimeError as exc:
        raise HTTPException(status_code=502, detail=str(exc))

    logger.info("Model %d push started: session=%s, prefix=%s, version=%d",
                model_id, session_id, prefix, ota_version)
    return JSONResponse(content={
        "session_id":   session_id,
        "model_id":     model_id,
        "topic_prefix": prefix,
        "total_bytes":  model.size_bytes,
        "version":      body.version,
    })


# ---------------------------------------------------------------------------
# POST /api/tflite/{id}/push-direct  – push model binary to device HTTP server
# ---------------------------------------------------------------------------

@router.post("/{model_id}/push-direct",
             summary="Push TFLite model directly to device OTA push server via HTTP")
async def push_model_direct(
    model_id: int,
    body:     ModelDirectPushRequest,
    db:       AsyncSession = Depends(get_db),
) -> JSONResponse:
    model = await db.get(TfliteModel, model_id)
    if model is None:
        raise HTTPException(status_code=404, detail=f"Model {model_id} not found")

    device = await db.get(EdgeDevice, body.edge_device_id)
    if device is None:
        raise HTTPException(status_code=404,
                            detail=f"Edge device '{body.edge_device_id}' not found")

    if not device.push_server_url:
        raise HTTPException(
            status_code=422,
            detail="Device has no push_server_url configured. "
                   "Set it on the Gateway settings page.",
        )

    try:
        hmac_key = await resolve_hmac_key(db, None, body.edge_device_id)
    except ValueError as exc:
        raise HTTPException(status_code=422, detail=str(exc))

    model_bytes = bytes(model.model_data)
    sha256_digest = hashlib.sha256(model_bytes).digest()
    hmac_hex = hmac_module.new(
        bytes.fromhex(hmac_key),
        sha256_digest,
        hashlib.sha256,
    ).hexdigest()

    target_url = f"{device.push_server_url.rstrip('/')}/ota/model"
    try:
        # Device uses a self-signed ATECC-backed certificate; integrity is
        # enforced by HMAC-SHA256 verification on the device side.
        async with httpx.AsyncClient(verify=False, timeout=30.0) as client:
            resp = await client.post(
                target_url,
                content=model_bytes,
                headers={
                    "Content-Type": "application/octet-stream",
                    "X-HMAC":       hmac_hex,
                },
            )
    except httpx.RequestError as exc:
        raise HTTPException(status_code=502,
                            detail=f"Could not reach device: {exc}")

    if resp.status_code != 200:
        raise HTTPException(
            status_code=502,
            detail=f"Device returned HTTP {resp.status_code}: {resp.text[:200]}",
        )

    event = await create_ota_push_event(
        db,
        push_method    = "http_push",
        target         = target_url,
        edge_device_id = body.edge_device_id,
    )

    logger.info("Model %d pushed directly to %s (%d bytes)",
                model_id, target_url, model.size_bytes)
    return JSONResponse(content={
        "model_id":      model_id,
        "device_id":     body.edge_device_id,
        "target_url":    target_url,
        "size_bytes":    model.size_bytes,
        "sha256":        model.sha256,
        "push_event_id": event.id,
    })


