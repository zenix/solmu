# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
WebSocket endpoints for real-time streaming.

  WS /ws/serial    – stream serial output lines to the browser
  WS /ws/mqtt_ack  – stream MQTT ack messages to the browser

Both endpoints use a shared ConnectionManager that tracks active WebSocket
connections, making it easy to broadcast from service callbacks.
"""

from __future__ import annotations

import asyncio
import json
import logging
from typing import Any

from fastapi import APIRouter, WebSocket, WebSocketDisconnect

from services.mqtt_client import mqtt_service
from services.serial_client import serial_service

logger = logging.getLogger(__name__)
router = APIRouter(tags=["websocket"])


# ---------------------------------------------------------------------------
# Connection manager
# ---------------------------------------------------------------------------

class ConnectionManager:
    """Tracks active WebSocket connections and provides broadcast helpers."""

    def __init__(self) -> None:
        self._active: list[WebSocket] = []

    async def connect(self, ws: WebSocket) -> None:
        await ws.accept()
        self._active.append(ws)

    def disconnect(self, ws: WebSocket) -> None:
        try:
            self._active.remove(ws)
        except ValueError:
            pass

    async def send(self, ws: WebSocket, message: str) -> None:
        try:
            await ws.send_text(message)
        except Exception:
            self.disconnect(ws)

    async def broadcast(self, message: str) -> None:
        dead: list[WebSocket] = []
        for ws in list(self._active):
            try:
                await ws.send_text(message)
            except Exception:
                dead.append(ws)
        for ws in dead:
            self.disconnect(ws)


serial_manager = ConnectionManager()
mqtt_ack_manager = ConnectionManager()


# ---------------------------------------------------------------------------
# WS /ws/serial
# ---------------------------------------------------------------------------

@router.websocket("/ws/serial")
async def ws_serial(websocket: WebSocket) -> None:
    """
    Stream serial output to the connected browser.

    The endpoint continuously drains `serial_service`'s async queue and
    forwards each line as a JSON-encoded message:
      {"type": "line", "data": "<line text>"}
    """
    await serial_manager.connect(websocket)
    logger.info("WebSocket /ws/serial connected")

    try:
        while True:
            # Wait up to 5 s for a new line; send a keepalive ping if idle.
            line = await serial_service.get_next_line(timeout=5.0)

            if line is None:
                # Keepalive: check the connection is still alive.
                try:
                    await websocket.send_text(
                        json.dumps({"type": "ping"})
                    )
                except Exception:
                    break
                continue

            message = json.dumps({"type": "line", "data": line})
            try:
                await websocket.send_text(message)
            except Exception:
                break
    except WebSocketDisconnect:
        pass
    finally:
        serial_manager.disconnect(websocket)
        logger.info("WebSocket /ws/serial disconnected")


# ---------------------------------------------------------------------------
# WS /ws/mqtt_ack
# ---------------------------------------------------------------------------

@router.websocket("/ws/model_ack")
async def ws_model_ack(websocket: WebSocket) -> None:
    """
    Stream model OTA ack messages from the device to the connected browser.

    Each ack payload is forwarded as a JSON-encoded message:
      {"type": "ack", "data": <model_ack_payload>}
    """
    await websocket.accept()
    logger.info("WebSocket /ws/model_ack connected")

    try:
        while True:
            ack = await mqtt_service.get_next_model_ack(timeout=5.0)

            if ack is None:
                try:
                    await websocket.send_text(json.dumps({"type": "ping"}))
                except Exception:
                    break
                continue

            message = json.dumps({"type": "ack", "data": ack})
            try:
                await websocket.send_text(message)
            except Exception:
                break
    except WebSocketDisconnect:
        pass
    finally:
        logger.info("WebSocket /ws/model_ack disconnected")


@router.websocket("/ws/firmware_ack")
async def ws_firmware_ack(websocket: WebSocket) -> None:
    """
    Stream firmware OTA ack messages from the device to the connected browser.

    Each ack payload is forwarded as a JSON-encoded message:
      {"type": "ack", "data": <firmware_ack_payload>}
    """
    await websocket.accept()
    logger.info("WebSocket /ws/firmware_ack connected")

    try:
        while True:
            ack = await mqtt_service.get_next_firmware_ack(timeout=5.0)

            if ack is None:
                try:
                    await websocket.send_text(json.dumps({"type": "ping"}))
                except Exception:
                    break
                continue

            message = json.dumps({"type": "ack", "data": ack})
            try:
                await websocket.send_text(message)
            except Exception:
                break
    except WebSocketDisconnect:
        pass
    finally:
        logger.info("WebSocket /ws/firmware_ack disconnected")


@router.websocket("/ws/mqtt_ack")
async def ws_mqtt_ack(websocket: WebSocket) -> None:
    """
    Stream MQTT ack messages to the connected browser.

    Each ack payload is forwarded as a JSON-encoded message:
      {"type": "ack", "data": <ack_payload_dict>}
    """
    await mqtt_ack_manager.connect(websocket)
    logger.info("WebSocket /ws/mqtt_ack connected")

    try:
        while True:
            ack = await mqtt_service.get_next_ack(timeout=5.0)

            if ack is None:
                # Keepalive
                try:
                    await websocket.send_text(
                        json.dumps({"type": "ping"})
                    )
                except Exception:
                    break
                continue

            message = json.dumps({"type": "ack", "data": ack})
            try:
                await websocket.send_text(message)
            except Exception:
                break
    except WebSocketDisconnect:
        pass
    finally:
        mqtt_ack_manager.disconnect(websocket)
        logger.info("WebSocket /ws/mqtt_ack disconnected")
