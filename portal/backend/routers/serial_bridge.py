# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
Serial port management endpoints.

  GET  /api/serial/ports      – list available serial ports
  POST /api/serial/connect    – connect to serial port
  POST /api/serial/disconnect – disconnect
  GET  /api/serial/status     – serial connection status
"""

from __future__ import annotations

from typing import Optional

from fastapi import APIRouter, HTTPException
from fastapi.responses import JSONResponse
from pydantic import BaseModel

from services.serial_client import serial_service

router = APIRouter(prefix="/serial", tags=["serial"])


# ---------------------------------------------------------------------------
# Request models
# ---------------------------------------------------------------------------

class SerialConnectRequest(BaseModel):
    port:      str
    baud_rate: Optional[int] = 115200


# ---------------------------------------------------------------------------
# GET /api/serial/ports
# ---------------------------------------------------------------------------

@router.get("/ports", summary="List available serial ports")
async def list_serial_ports() -> JSONResponse:
    ports = serial_service.list_ports()
    return JSONResponse(content={"ports": ports})


# ---------------------------------------------------------------------------
# GET /api/serial/status
# ---------------------------------------------------------------------------

@router.get("/status", summary="Serial connection status")
async def serial_status() -> JSONResponse:
    return JSONResponse(content=serial_service.get_status())


# ---------------------------------------------------------------------------
# POST /api/serial/connect
# ---------------------------------------------------------------------------

@router.post("/connect", summary="Connect to a serial port")
async def serial_connect(body: SerialConnectRequest) -> JSONResponse:
    try:
        serial_service.connect(
            port      = body.port,
            baud_rate = body.baud_rate or 115200,
        )
    except RuntimeError as exc:
        raise HTTPException(status_code=400, detail=str(exc))

    return JSONResponse(
        status_code=200,
        content={
            "detail": f"Connected to {body.port} @ {body.baud_rate} baud",
            **serial_service.get_status(),
        },
    )


# ---------------------------------------------------------------------------
# POST /api/serial/disconnect
# ---------------------------------------------------------------------------

@router.post("/disconnect", summary="Disconnect from serial port")
async def serial_disconnect() -> JSONResponse:
    serial_service.disconnect()
    return JSONResponse(
        content={"detail": "Disconnected", **serial_service.get_status()}
    )
