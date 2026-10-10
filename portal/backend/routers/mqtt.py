# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
MQTT broker management endpoints.

  GET  /api/mqtt/status     – MQTT connection status
  POST /api/mqtt/connect    – connect to broker
  POST /api/mqtt/disconnect – disconnect
"""

from __future__ import annotations

from typing import Optional

from fastapi import APIRouter, HTTPException
from fastapi.responses import JSONResponse
from pydantic import BaseModel

from services.mqtt_client import mqtt_service

router = APIRouter(prefix="/mqtt", tags=["mqtt"])


# ---------------------------------------------------------------------------
# Request models
# ---------------------------------------------------------------------------

class MqttConnectRequest(BaseModel):
    broker_url:    str
    topic_prefix:  Optional[str] = "config"


# ---------------------------------------------------------------------------
# GET /api/mqtt/status
# ---------------------------------------------------------------------------

@router.get("/status", summary="MQTT connection status")
async def mqtt_status() -> JSONResponse:
    return JSONResponse(content=mqtt_service.get_status())


# ---------------------------------------------------------------------------
# POST /api/mqtt/connect
# ---------------------------------------------------------------------------

@router.post("/connect", summary="Connect to MQTT broker")
async def mqtt_connect(body: MqttConnectRequest) -> JSONResponse:
    try:
        mqtt_service.connect(
            broker_url   = body.broker_url,
            topic_prefix = body.topic_prefix or "config",
        )
    except RuntimeError as exc:
        raise HTTPException(status_code=400, detail=str(exc))

    return JSONResponse(
        status_code=200,
        content={"detail": f"Connecting to {body.broker_url}", **mqtt_service.get_status()},
    )


# ---------------------------------------------------------------------------
# POST /api/mqtt/disconnect
# ---------------------------------------------------------------------------

@router.post("/disconnect", summary="Disconnect from MQTT broker")
async def mqtt_disconnect() -> JSONResponse:
    mqtt_service.disconnect()
    return JSONResponse(content={"detail": "Disconnected", **mqtt_service.get_status()})
