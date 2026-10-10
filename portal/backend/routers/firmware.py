# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
Firmware image management endpoints + firmware OTA push.

  GET    /api/firmware              – list stored firmware images (metadata only)
  POST   /api/firmware/upload       – upload a firmware .bin file
  GET    /api/firmware/{id}         – get firmware metadata
  DELETE /api/firmware/{id}         – delete a stored firmware image
  GET    /api/firmware/{id}/download – download raw binary (device fetches this)
  POST   /api/firmware/{id}/push    – trigger firmware OTA on device via MQTT
  POST   /api/firmware/{id}/push-direct – push firmware binary directly to device HTTP server
"""

from __future__ import annotations

import hashlib
import logging

import httpx
from fastapi import APIRouter, Depends, File, Form, HTTPException, Request, UploadFile
from fastapi.responses import JSONResponse, Response
from sqlalchemy import select
from sqlalchemy.ext.asyncio import AsyncSession

from database import get_db
from models.db import EdgeDevice, FirmwareImage
from models.firmware import FirmwareDirectPushRequest, FirmwarePushRequest, FirmwareUpdateRequest
from services.config_store import create_ota_push_event, resolve_topic_prefix
from services.mqtt_client import mqtt_service

logger = logging.getLogger(__name__)
router = APIRouter(prefix="/firmware", tags=["firmware"])


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def _fw_to_dict(fw: FirmwareImage) -> dict:
    return {
        "id":            fw.id,
        "filename":      fw.filename,
        "label":         fw.label,
        "version":       fw.version,
        "sha256":        fw.sha256,
        "size_bytes":    fw.size_bytes,
        "signature_b64": fw.signature_b64,
        "uploaded_at":   fw.uploaded_at.isoformat() if fw.uploaded_at else None,
    }


# ---------------------------------------------------------------------------
# GET /api/firmware  – list firmware images
# ---------------------------------------------------------------------------

@router.get("", summary="List stored firmware images")
async def list_firmware(db: AsyncSession = Depends(get_db)) -> JSONResponse:
    result = await db.execute(
        select(FirmwareImage).order_by(FirmwareImage.uploaded_at.desc())
    )
    images = list(result.scalars().all())
    return JSONResponse(content={
        "firmware_images": [_fw_to_dict(fw) for fw in images],
        "total": len(images),
    })


# ---------------------------------------------------------------------------
# POST /api/firmware/upload  – upload a firmware .bin file
# ---------------------------------------------------------------------------

@router.post("/upload", summary="Upload a firmware binary", status_code=201)
async def upload_firmware(
    file:          UploadFile = File(...),
    filename:      str        = Form(""),
    label:         str        = Form(""),
    version:       str        = Form(""),
    signature_b64: str        = Form(""),
    db:            AsyncSession = Depends(get_db),
) -> JSONResponse:
    data = await file.read()
    if not data:
        raise HTTPException(status_code=400, detail="Uploaded file is empty")

    display_name = filename or file.filename or "firmware.bin"
    sha256       = hashlib.sha256(data).hexdigest()
    size_bytes   = len(data)

    # Check for duplicate (by sha256)
    existing = await db.execute(
        select(FirmwareImage).where(FirmwareImage.sha256 == sha256)
    )
    if existing.scalar_one_or_none() is not None:
        raise HTTPException(
            status_code=409,
            detail=f"A firmware image with sha256 {sha256[:16]}... is already stored",
        )

    fw = FirmwareImage(
        filename      = display_name,
        label         = label,
        version       = version,
        sha256        = sha256,
        size_bytes    = size_bytes,
        image_data    = data,
        signature_b64 = signature_b64 or None,
    )
    db.add(fw)
    await db.flush()
    await db.refresh(fw)
    await db.commit()

    logger.info("Stored firmware '%s' (%d bytes, sha256=%s...)",
                display_name, size_bytes, sha256[:16])
    return JSONResponse(status_code=201, content={"firmware": _fw_to_dict(fw)})


# ---------------------------------------------------------------------------
# PATCH /api/firmware/{id}  – update mutable fields (signature_b64)
# ---------------------------------------------------------------------------

@router.patch("/{fw_id}", summary="Update firmware metadata (e.g. attach signature)")
async def update_firmware(
    fw_id: int,
    body:  FirmwareUpdateRequest,
    db:    AsyncSession = Depends(get_db),
) -> JSONResponse:
    fw = await db.get(FirmwareImage, fw_id)
    if fw is None:
        raise HTTPException(status_code=404, detail=f"Firmware {fw_id} not found")
    if body.signature_b64 is not None:
        fw.signature_b64 = body.signature_b64 or None
    await db.commit()
    await db.refresh(fw)
    return JSONResponse(content={"firmware": _fw_to_dict(fw)})


# ---------------------------------------------------------------------------
# GET /api/firmware/{id}  – firmware metadata
# ---------------------------------------------------------------------------

@router.get("/{fw_id}", summary="Get firmware image metadata")
async def get_firmware(
    fw_id: int,
    db:    AsyncSession = Depends(get_db),
) -> JSONResponse:
    fw = await db.get(FirmwareImage, fw_id)
    if fw is None:
        raise HTTPException(status_code=404, detail=f"Firmware {fw_id} not found")
    return JSONResponse(content={"firmware": _fw_to_dict(fw)})


# ---------------------------------------------------------------------------
# DELETE /api/firmware/{id}
# ---------------------------------------------------------------------------

@router.delete("/{fw_id}", summary="Delete a stored firmware image")
async def delete_firmware(
    fw_id: int,
    db:    AsyncSession = Depends(get_db),
) -> JSONResponse:
    fw = await db.get(FirmwareImage, fw_id)
    if fw is None:
        raise HTTPException(status_code=404, detail=f"Firmware {fw_id} not found")
    await db.delete(fw)
    await db.commit()
    return JSONResponse(content={"deleted": fw_id})


# ---------------------------------------------------------------------------
# GET /api/firmware/{id}/download  – serve raw binary
# ---------------------------------------------------------------------------

@router.get("/{fw_id}/download", summary="Download firmware binary")
async def download_firmware(
    fw_id: int,
    db:    AsyncSession = Depends(get_db),
) -> Response:
    fw = await db.get(FirmwareImage, fw_id)
    if fw is None:
        raise HTTPException(status_code=404, detail=f"Firmware {fw_id} not found")
    return Response(
        content=bytes(fw.image_data),
        media_type="application/octet-stream",
        headers={
            "Content-Disposition": f'attachment; filename="{fw.filename}"',
            "X-SHA256": fw.sha256,
        },
    )


# ---------------------------------------------------------------------------
# POST /api/firmware/{id}/push  – trigger firmware OTA via MQTT
# ---------------------------------------------------------------------------

@router.post("/{fw_id}/push", summary="Push firmware OTA trigger to device via MQTT")
async def push_firmware(
    fw_id:   int,
    body:    FirmwarePushRequest,
    request: Request,
    db:      AsyncSession = Depends(get_db),
) -> JSONResponse:
    fw = await db.get(FirmwareImage, fw_id)
    if fw is None:
        raise HTTPException(status_code=404, detail=f"Firmware {fw_id} not found")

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

    # Build download URL that the device can reach.
    # Use the request's host header so it works in Docker and on LAN.
    download_url = str(request.url_for("download_firmware", fw_id=fw_id))

    try:
        mqtt_service.push_firmware_ota(
            download_url   = download_url,
            topic_prefix   = prefix,
            signature_b64  = body.signature_b64 or "",
        )
    except RuntimeError as exc:
        raise HTTPException(status_code=502, detail=str(exc))

    logger.info("Firmware %d OTA trigger published: prefix=%s, url=%s",
                fw_id, prefix, download_url)
    return JSONResponse(content={
        "firmware_id":  fw_id,
        "topic_prefix": prefix,
        "download_url": download_url,
        "size_bytes":   fw.size_bytes,
        "sha256":       fw.sha256,
    })


# ---------------------------------------------------------------------------
# POST /api/firmware/{id}/push-direct  – push binary to device HTTP server
# ---------------------------------------------------------------------------

@router.post("/{fw_id}/push-direct",
             summary="Push firmware binary directly to device OTA push server via HTTP")
async def push_firmware_direct(
    fw_id: int,
    body:  FirmwareDirectPushRequest,
    db:    AsyncSession = Depends(get_db),
) -> JSONResponse:
    fw = await db.get(FirmwareImage, fw_id)
    if fw is None:
        raise HTTPException(status_code=404, detail=f"Firmware {fw_id} not found")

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

    if not fw.signature_b64:
        raise HTTPException(
            status_code=422,
            detail="No ECDSA signature stored for this firmware image. "
                   "Re-upload with signature_b64 or use MQTT push instead.",
        )

    target_url = f"{device.push_server_url.rstrip('/')}/ota/firmware"
    try:
        # Device uses a self-signed ATECC-backed certificate; TLS content
        # integrity is provided by the ECDSA signature over the binary payload.
        async with httpx.AsyncClient(verify=False, timeout=30.0) as client:
            resp = await client.post(
                target_url,
                content=bytes(fw.image_data),
                headers={
                    "Content-Type": "application/octet-stream",
                    "X-Signature":  fw.signature_b64,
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

    logger.info("Firmware %d pushed directly to %s (%d bytes)",
                fw_id, target_url, fw.size_bytes)
    return JSONResponse(content={
        "firmware_id":   fw_id,
        "device_id":     body.edge_device_id,
        "target_url":    target_url,
        "size_bytes":    fw.size_bytes,
        "sha256":        fw.sha256,
        "push_event_id": event.id,
    })
