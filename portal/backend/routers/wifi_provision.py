# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
WiFi provisioning HMAC computation endpoint.

  POST /api/wifi-provision/hmac — Compute HMAC-SHA256 for WiFi credential challenge
"""

from __future__ import annotations

import hashlib
import hmac as hmac_mod

from fastapi import APIRouter, Depends, HTTPException
from fastapi.responses import JSONResponse
from pydantic import BaseModel
from sqlalchemy.ext.asyncio import AsyncSession

from database import get_db
from models.db import EdgeDevice

router = APIRouter(prefix="/wifi-provision", tags=["wifi-provision"])


class HmacRequest(BaseModel):
    edge_device_id: str
    nonce: str
    ssid: str
    password: str


@router.post("/hmac", summary="Compute HMAC for WiFi provisioning challenge")
async def compute_hmac(
    body: HmacRequest,
    db: AsyncSession = Depends(get_db),
) -> JSONResponse:
    device = await db.get(EdgeDevice, body.edge_device_id)
    if device is None:
        raise HTTPException(
            status_code=404,
            detail=f"Edge device '{body.edge_device_id}' not found.",
        )

    key_hex = device.wifi_prov_hmac_key_hex or ""
    if not key_hex:
        raise HTTPException(
            status_code=422,
            detail=f"WiFi provisioning HMAC key not configured on device '{body.edge_device_id}'. "
                   "Set wifi_prov_hmac_key_hex on the edge device first.",
        )

    if len(key_hex) != 64:
        raise HTTPException(
            status_code=422,
            detail="wifi_prov_hmac_key_hex must be exactly 64 hex characters (32 bytes).",
        )

    try:
        nonce_bytes = bytes.fromhex(body.nonce)
    except ValueError:
        raise HTTPException(status_code=400, detail="Invalid hex in nonce field.")

    if len(nonce_bytes) != 32:
        raise HTTPException(
            status_code=400,
            detail="Nonce must be exactly 32 bytes (64 hex characters).",
        )

    # data = nonce || ssid || password
    data = nonce_bytes + body.ssid.encode() + body.password.encode()
    key_bytes = bytes.fromhex(key_hex)
    sig = hmac_mod.new(key_bytes, data, hashlib.sha256).hexdigest()

    return JSONResponse(content={"hmac": sig})
