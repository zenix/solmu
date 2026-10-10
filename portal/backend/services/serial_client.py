# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
Serial bridge service using pyserial.

The singleton SerialBridgeService manages one serial port connection at a time.
A background thread continuously reads lines from the port and pushes them into
an asyncio queue.  The WebSocket handler drains that queue to stream output to
connected browser clients.
"""

from __future__ import annotations

import asyncio
import logging
import queue
import threading
from typing import Any, Optional

import serial
import serial.tools.list_ports

logger = logging.getLogger(__name__)

# Maximum lines buffered between the reader thread and async consumers.
_QUEUE_SIZE = 512


class SerialBridgeService:
    """Singleton serial bridge that manages port state and output streaming."""

    def __init__(self) -> None:
        self._port:        Optional[serial.Serial] = None
        self._port_name:   str = ""
        self._baud_rate:   int = 115200
        self._connected:   bool = False
        self._error:       Optional[str] = None
        self._lock:        threading.Lock = threading.Lock()

        # Thread-safe queue filled by the reader thread; asyncio consumers
        # copy lines into their own asyncio.Queue on demand.
        self._line_queue:  queue.Queue[str] = queue.Queue(maxsize=_QUEUE_SIZE)
        self._reader_thread: Optional[threading.Thread] = None
        self._stop_event:    threading.Event = threading.Event()

        # Asyncio queue for WebSocket broadcast.
        # Lazy-initialised on first use so it is bound to the correct event loop.
        self._async_queue: Optional[asyncio.Queue] = None

    def _get_async_queue(self) -> asyncio.Queue:
        """Return (or lazily create) the asyncio line queue."""
        if self._async_queue is None:
            self._async_queue = asyncio.Queue(maxsize=_QUEUE_SIZE)
        return self._async_queue

    # ------------------------------------------------------------------
    # Port discovery
    # ------------------------------------------------------------------

    def list_ports(self) -> list[dict[str, str]]:
        """Return a list of available serial ports with device/description info."""
        ports = serial.tools.list_ports.comports()
        return [
            {
                "device":      p.device,
                "description": p.description or "",
                "hwid":        p.hwid or "",
            }
            for p in sorted(ports, key=lambda p: p.device)
        ]

    # ------------------------------------------------------------------
    # Connection management
    # ------------------------------------------------------------------

    def connect(self, port: str, baud_rate: int = 115200) -> None:
        """
        Open the serial port and start the background reader thread.
        Raises RuntimeError if already connected or the port cannot be opened.
        """
        with self._lock:
            if self._connected:
                raise RuntimeError(
                    f"Already connected to {self._port_name}"
                )
            self._error = None

        try:
            ser = serial.Serial(
                port=port,
                baudrate=baud_rate,
                bytesize=serial.EIGHTBITS,
                parity=serial.PARITY_NONE,
                stopbits=serial.STOPBITS_ONE,
                timeout=1.0,
            )
        except serial.SerialException as exc:
            with self._lock:
                self._error = str(exc)
            raise RuntimeError(str(exc)) from exc

        self._stop_event.clear()

        # Capture the running event loop so the reader thread can schedule
        # coroutines back onto it.
        try:
            loop: Optional[asyncio.AbstractEventLoop] = asyncio.get_running_loop()
        except RuntimeError:
            loop = None

        reader = threading.Thread(
            target=self._reader_loop,
            args=(ser, loop),
            daemon=True,
            name="serial-reader",
        )

        with self._lock:
            self._port      = ser
            self._port_name = port
            self._baud_rate = baud_rate
            self._connected = True
            self._reader_thread = reader

        reader.start()
        logger.info("Serial connected to %s @ %d baud", port, baud_rate)

    def disconnect(self) -> None:
        """Close the serial port and stop the reader thread."""
        with self._lock:
            ser  = self._port
            self._port      = None
            self._connected = False
            self._port_name = ""

        self._stop_event.set()

        if ser is not None:
            try:
                ser.close()
            except Exception:
                pass

        if self._reader_thread is not None:
            self._reader_thread.join(timeout=3.0)
            self._reader_thread = None

        logger.info("Serial disconnected")

    def get_status(self) -> dict[str, Any]:
        """Return current connection status as a serialisable dict."""
        with self._lock:
            return {
                "connected": self._connected,
                "port":      self._port_name,
                "baud_rate": self._baud_rate,
                "error":     self._error,
            }

    # ------------------------------------------------------------------
    # Commands
    # ------------------------------------------------------------------

    def push_config(self, config_json_str: str) -> None:
        """
        Send the command ``config set <json>\\n`` over the serial port.
        Raises RuntimeError if not connected.
        """
        with self._lock:
            if not self._connected or self._port is None:
                raise RuntimeError("Not connected to serial port")
            ser = self._port

        command = f"config set {config_json_str}\n"
        try:
            ser.write(command.encode("utf-8"))
            ser.flush()
        except serial.SerialException as exc:
            raise RuntimeError(str(exc)) from exc

        logger.info("Sent config via serial (%d bytes)", len(command))

    def read_output(self) -> list[str]:
        """
        Non-blocking drain of all lines currently in the line queue.
        Returns a list of strings (without trailing newlines).
        """
        lines: list[str] = []
        while True:
            try:
                lines.append(self._line_queue.get_nowait())
            except queue.Empty:
                break
        return lines

    def send_and_wait_response(self, command: str, timeout: float = 5.0) -> str:
        """
        Send a command string over the serial port and wait for the first
        non-empty response line from the device.

        Uses the synchronous ``_line_queue`` (not the asyncio queue) so it can
        be called from a regular (non-async) context without an event loop.

        Raises
        ------
        RuntimeError
            If the serial port is not connected or a serial I/O error occurs.
        TimeoutError
            If no non-empty response line is received within ``timeout`` seconds.
        """
        with self._lock:
            if not self._connected or self._port is None:
                raise RuntimeError("Not connected to serial port")
            ser = self._port

        line_to_send = command if command.endswith("\n") else command + "\n"
        try:
            ser.write(line_to_send.encode("utf-8"))
            ser.flush()
        except serial.SerialException as exc:
            raise RuntimeError(str(exc)) from exc

        logger.debug("send_and_wait_response: sent %r", command)

        # Drain any pre-existing stale lines so we only read the response to
        # the command we just sent.
        while True:
            try:
                self._line_queue.get_nowait()
            except queue.Empty:
                break

        # Block until we receive a non-empty line or the timeout expires.
        import time as _time
        deadline = _time.monotonic() + timeout
        while True:
            remaining = deadline - _time.monotonic()
            if remaining <= 0:
                raise TimeoutError(
                    f"No response from device within {timeout}s for command: {command!r}"
                )
            try:
                line = self._line_queue.get(timeout=remaining)
            except queue.Empty:
                raise TimeoutError(
                    f"No response from device within {timeout}s for command: {command!r}"
                )
            if line:
                logger.debug("send_and_wait_response: received %r", line)
                return line

    # ------------------------------------------------------------------
    # Async interface for WebSocket streaming
    # ------------------------------------------------------------------

    async def get_next_line(self, timeout: float = 30.0) -> Optional[str]:
        """
        Await the next line from the async queue.
        Returns None if nothing arrives within `timeout` seconds.
        """
        try:
            return await asyncio.wait_for(self._get_async_queue().get(), timeout=timeout)
        except asyncio.TimeoutError:
            return None

    # ------------------------------------------------------------------
    # Internal reader thread
    # ------------------------------------------------------------------

    def _reader_loop(
        self,
        ser:  serial.Serial,
        loop: Optional[asyncio.AbstractEventLoop],
    ) -> None:
        """Background thread: read lines from the serial port and enqueue them."""
        while not self._stop_event.is_set():
            try:
                raw = ser.readline()
                if not raw:
                    continue
                line = raw.decode("utf-8", errors="replace").rstrip("\r\n")
                if not line:
                    continue

                # Push to the synchronous queue (for read_output())
                try:
                    self._line_queue.put_nowait(line)
                except queue.Full:
                    pass

                # Push to the asyncio queue (for WebSocket streaming)
                if loop is not None and loop.is_running():
                    asyncio.run_coroutine_threadsafe(
                        self._enqueue_async(line), loop
                    )
            except serial.SerialException:
                if not self._stop_event.is_set():
                    logger.error("Serial read error — disconnecting")
                    with self._lock:
                        self._connected = False
                        self._error     = "Serial read error"
                break
            except Exception as exc:
                if not self._stop_event.is_set():
                    logger.warning("Serial reader unexpected error: %s", exc)

        logger.debug("Serial reader thread exiting")

    async def _enqueue_async(self, line: str) -> None:
        try:
            self._get_async_queue().put_nowait(line)
        except asyncio.QueueFull:
            pass


# Module-level singleton
serial_service = SerialBridgeService()
