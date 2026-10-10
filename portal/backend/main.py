# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
FastAPI application entry point for the IoT Gateway Config UI backend.

Environment variables consumed:
  DATABASE_URL  – PostgreSQL asyncpg DSN (required)
  CORS_ORIGINS  – comma-separated list of allowed origins
                  (default: "http://localhost:3000")
"""

from __future__ import annotations

import logging
import os
from contextlib import asynccontextmanager
from typing import AsyncGenerator

from fastapi import FastAPI
from fastapi.middleware.cors import CORSMiddleware
from fastapi.responses import JSONResponse

from database import engine
from routers import auth_profiles, config, configurations, crypto, devices, edge_devices, firmware, mqtt, pipelines, serial_bridge, settings, tflite_models, vpn_profiles, websocket, wifi_provision

# ---------------------------------------------------------------------------
# Logging
# ---------------------------------------------------------------------------

logging.basicConfig(
    level  = logging.INFO,
    format = "%(asctime)s  %(levelname)-8s  %(name)s  %(message)s",
)
logger = logging.getLogger(__name__)


# ---------------------------------------------------------------------------
# Lifespan
# ---------------------------------------------------------------------------

@asynccontextmanager
async def lifespan(app: FastAPI) -> AsyncGenerator[None, None]:
    """Startup / shutdown lifecycle handler."""
    logger.info("Starting IoT Gateway Config UI backend")
    # Verify the DB engine can reach the database on startup.
    try:
        async with engine.connect() as conn:
            from sqlalchemy import text
            await conn.execute(text("SELECT 1"))
        logger.info("Database connection verified")
    except Exception as exc:
        logger.error("Database connection failed on startup: %s", exc)
        # Don't prevent startup; individual requests will surface the error.

    yield

    logger.info("Shutting down IoT Gateway Config UI backend")
    await engine.dispose()


# ---------------------------------------------------------------------------
# Application
# ---------------------------------------------------------------------------

def _cors_origins() -> list[str]:
    raw = os.environ.get("CORS_ORIGINS", "http://localhost:3000")
    return [origin.strip() for origin in raw.split(",") if origin.strip()]


app = FastAPI(
    title       = "IoT Gateway Config UI",
    description = "Backend API for configuring IoT edge gateway devices",
    version     = "1.0.0",
    lifespan    = lifespan,
)

app.add_middleware(
    CORSMiddleware,
    allow_origins     = _cors_origins(),
    allow_credentials = True,
    allow_methods     = ["*"],
    allow_headers     = ["*"],
)

# ---------------------------------------------------------------------------
# Routers
# ---------------------------------------------------------------------------

app.include_router(auth_profiles.router,  prefix="/api")
app.include_router(config.router,          prefix="/api")
app.include_router(configurations.router, prefix="/api")
app.include_router(crypto.router,         prefix="/api")
app.include_router(devices.router,        prefix="/api")
app.include_router(edge_devices.router,   prefix="/api")
app.include_router(firmware.router,      prefix="/api")
app.include_router(pipelines.router,      prefix="/api")
app.include_router(mqtt.router,          prefix="/api")
app.include_router(serial_bridge.router, prefix="/api")
app.include_router(settings.router,      prefix="/api")
app.include_router(tflite_models.router, prefix="/api")
app.include_router(vpn_profiles.router,  prefix="/api")
app.include_router(wifi_provision.router, prefix="/api")

# WebSocket router – no /api prefix (WebSocket paths start at root /ws/...)
app.include_router(websocket.router)


# ---------------------------------------------------------------------------
# Health check
# ---------------------------------------------------------------------------

@app.get("/health", tags=["health"], summary="Health check")
async def health() -> JSONResponse:
    return JSONResponse(content={"status": "ok"})
