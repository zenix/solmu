# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
MQTT bridge service using paho-mqtt >= 2.0.

Uses the paho-mqtt CallbackAPIVersion.VERSION2 callback style together with
MQTTv5 protocol.  The singleton MQTTBridgeService is initialised once at
application startup and shared across all requests via a module-level instance.
"""

from __future__ import annotations

import asyncio
import base64
import hashlib
import hmac
import json
import logging
import threading
import uuid
from typing import Any, Callable, Optional

import paho.mqtt.client as mqtt
from paho.mqtt.enums import CallbackAPIVersion

logger = logging.getLogger(__name__)


class MQTTBridgeService:
    """Singleton MQTT bridge that manages connection state and message routing."""

    def __init__(self) -> None:
        self._client:        Optional[mqtt.Client] = None
        self._broker_url:    str = ""
        self._topic_prefix:  str = "config"
        self._connected:     bool = False
        self._connecting:    bool = False
        self._error_message: Optional[str] = None
        self._lock:          threading.Lock = threading.Lock()

        # Queue for inbound config ack messages; consumed by the WebSocket broadcaster.
        # Lazy-initialised on first use so it is created in the correct event loop.
        self._ack_queue:       Optional[asyncio.Queue] = None

        # Separate queue for model OTA ack messages (model/ack topic).
        self._model_ack_queue: Optional[asyncio.Queue] = None

        # Separate queue for firmware OTA ack messages (firmware_ack topic).
        self._firmware_ack_queue: Optional[asyncio.Queue] = None

        # Optional external ack callback (can be set by router layer).
        self._ack_callbacks: list[Callable[[dict[str, Any]], None]] = []

    def _get_ack_queue(self) -> asyncio.Queue:
        """Return (or lazily create) the asyncio config-ack queue."""
        if self._ack_queue is None:
            self._ack_queue = asyncio.Queue()
        return self._ack_queue

    def _get_model_ack_queue(self) -> asyncio.Queue:
        """Return (or lazily create) the asyncio model-ack queue."""
        if self._model_ack_queue is None:
            self._model_ack_queue = asyncio.Queue()
        return self._model_ack_queue

    def _get_firmware_ack_queue(self) -> asyncio.Queue:
        """Return (or lazily create) the asyncio firmware-ack queue."""
        if self._firmware_ack_queue is None:
            self._firmware_ack_queue = asyncio.Queue()
        return self._firmware_ack_queue

    # ------------------------------------------------------------------
    # Public API
    # ------------------------------------------------------------------

    def connect(self, broker_url: str, topic_prefix: str = "config") -> None:
        """
        Connect to the MQTT broker synchronously.

        broker_url format: mqtt://host:port  or  mqtt://host
        Raises RuntimeError if already connected.
        """
        with self._lock:
            if self._connected:
                raise RuntimeError("Already connected to an MQTT broker")
            if self._connecting:
                raise RuntimeError("Connection attempt already in progress")

            self._broker_url   = broker_url
            self._topic_prefix = topic_prefix.rstrip("/")
            self._error_message = None
            self._connecting    = True

        host, port = self._parse_broker_url(broker_url)

        client = mqtt.Client(
            callback_api_version=CallbackAPIVersion.VERSION2,
            protocol=mqtt.MQTTv5,
        )
        client.on_connect    = self._on_connect
        client.on_disconnect = self._on_disconnect
        client.on_message    = self._on_message

        try:
            client.connect(host, port, keepalive=60)
        except Exception as exc:
            with self._lock:
                self._connecting    = False
                self._error_message = str(exc)
            raise

        # Start the paho network loop in a background thread.
        client.loop_start()

        with self._lock:
            self._client = client

    def disconnect(self) -> None:
        """Disconnect from the MQTT broker gracefully."""
        with self._lock:
            client = self._client
            self._connected  = False
            self._connecting = False
            self._client     = None

        if client is not None:
            try:
                client.loop_stop()
                client.disconnect()
            except Exception:
                pass

    def get_status(self) -> dict[str, Any]:
        """Return current connection status as a serialisable dict."""
        with self._lock:
            return {
                "connected":    self._connected,
                "connecting":   self._connecting,
                "broker_url":   self._broker_url,
                "topic_prefix": self._topic_prefix,
                "error":        self._error_message,
            }

    def push_config(
        self,
        config_json: dict[str, Any],
        version:     int,
        hmac_key_hex: str = "",
    ) -> None:
        """
        Serialise config_json and publish it to `<topic_prefix>/update`.

        If hmac_key_hex is non-empty, a detached HMAC-SHA256 signature is
        appended as the `hmac_sha256` field in the envelope.

        Raises RuntimeError if not connected.
        """
        with self._lock:
            if not self._connected or self._client is None:
                raise RuntimeError("Not connected to MQTT broker")
            client = self._client
            prefix = self._topic_prefix

        if not hmac_key_hex:
            raise RuntimeError(
                "HMAC signing key is required for config OTA push"
            )

        payload_bytes = json.dumps(config_json, separators=(",", ":")).encode()

        key_bytes = bytes.fromhex(hmac_key_hex)
        sig = hmac.new(key_bytes, payload_bytes, hashlib.sha256).hexdigest()

        envelope: dict[str, Any] = {
            "version": version,
            "json":    config_json,
            "hmac":    sig,
        }

        topic   = f"{prefix}/update"
        message = json.dumps(envelope, separators=(",", ":"))

        result = client.publish(topic, message, qos=1)
        if result.rc != mqtt.MQTT_ERR_SUCCESS:
            raise RuntimeError(
                f"MQTT publish failed with code {result.rc}"
            )

        # Wait for broker PUBACK (QoS 1) to confirm actual delivery,
        # not just local queuing.
        try:
            result.wait_for_publish(timeout=5)
        except (ValueError, RuntimeError) as exc:
            raise RuntimeError(
                f"MQTT publish to {topic} not delivered: {exc}"
            ) from exc

        logger.info("Published config v%d to %s (confirmed)", version, topic)

    def subscribe_ack_callback(self, cb: Callable[[dict[str, Any]], None]) -> None:
        """Register a callback that is invoked for every ack message received."""
        self._ack_callbacks.append(cb)

    def remove_ack_callback(self, cb: Callable[[dict[str, Any]], None]) -> None:
        try:
            self._ack_callbacks.remove(cb)
        except ValueError:
            pass

    async def get_next_ack(self, timeout: float = 30.0) -> Optional[dict[str, Any]]:
        """
        Await the next config ack message from the queue.
        Returns None if no message arrives within `timeout` seconds.
        """
        try:
            return await asyncio.wait_for(self._get_ack_queue().get(), timeout=timeout)
        except asyncio.TimeoutError:
            return None

    async def get_next_model_ack(self, timeout: float = 30.0) -> Optional[dict[str, Any]]:
        """
        Await the next model OTA ack message from the queue.
        Returns None if no message arrives within `timeout` seconds.
        """
        try:
            return await asyncio.wait_for(self._get_model_ack_queue().get(), timeout=timeout)
        except asyncio.TimeoutError:
            return None

    async def get_next_firmware_ack(self, timeout: float = 30.0) -> Optional[dict[str, Any]]:
        """
        Await the next firmware OTA ack message from the queue.
        Returns None if no message arrives within `timeout` seconds.
        """
        try:
            return await asyncio.wait_for(self._get_firmware_ack_queue().get(), timeout=timeout)
        except asyncio.TimeoutError:
            return None

    def push_firmware_ota(
        self,
        download_url:  str,
        topic_prefix:  str,
        signature_b64: str = "",
    ) -> None:
        """
        Publish a firmware OTA trigger message to `<topic_prefix>/firmware_update`.

        The device will download the firmware from `download_url` and optionally
        verify the ECDSA signature before committing the update.

        Raises RuntimeError if not connected.
        """
        with self._lock:
            if not self._connected or self._client is None:
                raise RuntimeError("Not connected to MQTT broker")
            client = self._client

        envelope: dict[str, Any] = {"url": download_url}
        if signature_b64:
            envelope["signature"] = signature_b64

        topic   = f"{topic_prefix}/firmware_update"
        message = json.dumps(envelope, separators=(",", ":"))

        result = client.publish(topic, message, qos=1)
        if result.rc != mqtt.MQTT_ERR_SUCCESS:
            raise RuntimeError(f"MQTT publish failed with code {result.rc}")

        try:
            result.wait_for_publish(timeout=5)
        except (ValueError, RuntimeError) as exc:
            raise RuntimeError(
                f"MQTT publish to {topic} not delivered: {exc}"
            ) from exc

        logger.info("Published firmware OTA trigger to %s", topic)

    def push_model_chunked(
        self,
        data:         bytes,
        topic_prefix: str,
        chunk_size:   int = 65536,
        version:      int = 0,
        hmac_key_hex: str = "",
    ) -> str:
        """
        Send a .tflite model binary to the device in base64-encoded JSON chunks.

        Each chunk is published to `<topic_prefix>/model_chunk` at QoS 1.
        The last chunk includes the SHA-256 hex digest of the full binary
        for integrity verification on the device.

        Returns the session_id UUID hex string.
        Raises RuntimeError if not connected or if a publish fails.
        """
        if not hmac_key_hex:
            raise RuntimeError(
                "HMAC signing key is required for model OTA push"
            )

        with self._lock:
            if not self._connected or self._client is None:
                raise RuntimeError("Not connected to MQTT broker")
            client = self._client

        session_id   = uuid.uuid4().hex
        total_size   = len(data)
        full_sha256  = hashlib.sha256(data).hexdigest()
        chunks       = [data[i:i + chunk_size] for i in range(0, total_size, chunk_size)]
        total_chunks = len(chunks)
        topic        = f"{topic_prefix}/model_chunk"

        logger.info(
            "Pushing model: session=%s, %d bytes, %d chunks → %s",
            session_id, total_size, total_chunks, topic,
        )

        for idx, chunk in enumerate(chunks):
            envelope: dict[str, Any] = {
                "session_id":   session_id,
                "chunk_index":  idx,
                "total_chunks": total_chunks,
                "total_size":   total_size,
                "version":      version,
                "data_b64":     base64.b64encode(chunk).decode(),
            }
            if idx == total_chunks - 1:
                envelope["sha256"] = full_sha256
                key_bytes = bytes.fromhex(hmac_key_hex)
                sha256_bytes = bytes.fromhex(full_sha256)
                envelope["hmac"] = hmac.new(
                    key_bytes, sha256_bytes, hashlib.sha256,
                ).hexdigest()

            message = json.dumps(envelope, separators=(",", ":"))
            result  = client.publish(topic, message, qos=1)
            if result.rc != mqtt.MQTT_ERR_SUCCESS:
                raise RuntimeError(
                    f"MQTT publish failed for chunk {idx}/{total_chunks}: rc={result.rc}"
                )
            try:
                result.wait_for_publish(timeout=10)
            except (ValueError, RuntimeError) as exc:
                raise RuntimeError(
                    f"MQTT chunk {idx}/{total_chunks} not delivered: {exc}"
                ) from exc

        logger.info("All %d chunks published for session %s", total_chunks, session_id)
        return session_id

    # ------------------------------------------------------------------
    # Internal paho callbacks  (called from paho's thread)
    # ------------------------------------------------------------------

    def _on_connect(
        self,
        client:     mqtt.Client,
        userdata:   Any,
        flags:      Any,
        reason_code: Any,
        properties: Any,
    ) -> None:
        rc = reason_code.value if hasattr(reason_code, "value") else int(reason_code)
        if rc == 0:
            with self._lock:
                self._connected  = True
                self._connecting = False
                self._error_message = None
            ack_topic          = f"{self._topic_prefix}/ack"
            model_ack_topic    = f"{self._topic_prefix}/model_ack"
            firmware_ack_topic = f"{self._topic_prefix}/firmware_ack"
            client.subscribe(ack_topic, qos=1)
            client.subscribe(model_ack_topic, qos=1)
            client.subscribe(firmware_ack_topic, qos=1)
            logger.info("MQTT connected; subscribed to %s, %s, %s",
                        ack_topic, model_ack_topic, firmware_ack_topic)
        else:
            msg = f"Connection refused: reason code {rc}"
            with self._lock:
                self._connected  = False
                self._connecting = False
                self._error_message = msg
            logger.error("MQTT %s", msg)

    def _on_disconnect(
        self,
        client:     mqtt.Client,
        userdata:   Any,
        flags:      Any,
        reason_code: Any,
        properties: Any,
    ) -> None:
        with self._lock:
            self._connected  = False
            self._connecting = False
        logger.info("MQTT disconnected (rc=%s)", reason_code)

    def _on_message(
        self,
        client:   mqtt.Client,
        userdata: Any,
        message:  mqtt.MQTTMessage,
    ) -> None:
        try:
            payload = json.loads(message.payload.decode())
        except Exception:
            logger.warning("MQTT ack: non-JSON payload on %s", message.topic)
            return

        logger.debug("MQTT message received on %s: %s", message.topic, payload)

        # Route to firmware_ack, model_ack, or config ack queue based on topic suffix
        if message.topic.endswith("/firmware_ack"):
            try:
                self._get_firmware_ack_queue().put_nowait(payload)
            except asyncio.QueueFull:
                pass
        elif message.topic.endswith("/model_ack"):
            try:
                self._get_model_ack_queue().put_nowait(payload)
            except asyncio.QueueFull:
                pass
        else:
            # Config ack (topic ends with /ack)
            try:
                self._get_ack_queue().put_nowait(payload)
            except asyncio.QueueFull:
                pass

            # Fire registered callbacks (config ack only)
            for cb in list(self._ack_callbacks):
                try:
                    cb(payload)
                except Exception as exc:
                    logger.warning("MQTT ack callback error: %s", exc)

    # ------------------------------------------------------------------
    # Helper
    # ------------------------------------------------------------------

    @staticmethod
    def _parse_broker_url(url: str) -> tuple[str, int]:
        """Parse mqtt://host:port → (host, port).  Default port is 1883."""
        url = url.strip()
        if url.startswith("mqtt://"):
            url = url[len("mqtt://"):]
        if ":" in url:
            host, port_str = url.rsplit(":", 1)
            return host, int(port_str)
        return url, 1883


# Module-level singleton
mqtt_service = MQTTBridgeService()
