# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
Crypto endpoints for server-side and device-side encryption helpers.

  POST /api/crypto/pre-encrypt  – encrypt plaintext via the ESP32 serial bridge
  GET  /api/crypto/status       – return current crypto/connection status
"""

from __future__ import annotations

import base64
import logging

from fastapi import APIRouter
from fastapi.responses import JSONResponse
from pydantic import BaseModel

from services.credential_crypto import credential_crypto
from services.serial_client import serial_service

logger = logging.getLogger(__name__)

router = APIRouter(prefix="/crypto", tags=["crypto"])


# ---------------------------------------------------------------------------
# Request / response models
# ---------------------------------------------------------------------------

class PreEncryptRequest(BaseModel):
    plaintext: str


# ---------------------------------------------------------------------------
# POST /api/crypto/pre-encrypt
# ---------------------------------------------------------------------------

@router.post("/pre-encrypt", summary="Encrypt plaintext via ESP32 serial bridge")
async def pre_encrypt(body: PreEncryptRequest) -> JSONResponse:
    """
    Base64-encode ``plaintext``, send it to the connected ESP32 device over
    the serial bridge using the command ``crypto encrypt <base64>``, and
    return the device's response (a ``$enc:v1:…`` or ``$enc:v2:…`` token).
    """
    status_info = serial_service.get_status()
    if not status_info["connected"]:
        return JSONResponse(
            status_code=503,
            content={"detail": "Serial port not connected"},
        )

    b64_plaintext = base64.b64encode(body.plaintext.encode("utf-8")).decode("ascii")
    command = f"crypto encrypt {b64_plaintext}"

    try:
        response_line = serial_service.send_and_wait_response(command, timeout=5.0)
    except TimeoutError as exc:
        logger.warning("pre_encrypt: device timeout — %s", exc)
        return JSONResponse(
            status_code=504,
            content={"detail": str(exc)},
        )
    except RuntimeError as exc:
        logger.error("pre_encrypt: serial error — %s", exc)
        return JSONResponse(
            status_code=502,
            content={"detail": str(exc)},
        )

    # The device already returns the full token with prefix ($enc:v1:… or
    # $enc:v2:…).  Do NOT prepend an additional prefix.
    encrypted = response_line.strip()
    if not encrypted.startswith("$enc:"):
        logger.error("pre_encrypt: unexpected device response: %s", encrypted)
        return JSONResponse(
            status_code=502,
            content={"detail": f"Unexpected device response: {encrypted}"},
        )
    return JSONResponse(content={"encrypted": encrypted})


# ---------------------------------------------------------------------------
# GET /api/crypto/status
# ---------------------------------------------------------------------------

@router.get("/status", summary="Return current crypto and device connection status")
async def crypto_status() -> JSONResponse:
    """
    Return whether server-side encryption is available and whether the serial
    bridge is connected to a device.
    """
    status_info = serial_service.get_status()
    return JSONResponse(content={
        "server_encryption": credential_crypto.available,
        "device_connected":  status_info["connected"],
    })
