# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

from __future__ import annotations

from typing import Any, Optional

from pydantic import BaseModel, Field

from models.config import StageConfig


class DeviceCreate(BaseModel):
    """Request body for POST /api/devices."""
    id:     str = Field(..., description="Device ID, max 31 chars, [A-Za-z0-9_-]")
    label:  Optional[str] = None
    hw_addr: Optional[str] = None
    tags:   list[str] = Field(default_factory=list)
    stages: list[StageConfig] = Field(default_factory=list)


class DeviceUpdate(BaseModel):
    """Request body for PUT /api/devices/{id}."""
    label:  Optional[str] = None
    hw_addr: Optional[str] = None
    tags:   Optional[list[str]] = None
    stages: Optional[list[StageConfig]] = None


class DeviceResponse(BaseModel):
    """Response shape for a single device."""
    id:     str
    label:  Optional[str]
    hw_addr: Optional[str] = None
    tags:   list[str]
    stages: list[StageConfig]

    model_config = {"from_attributes": True}


class DeviceListResponse(BaseModel):
    """Response shape for GET /api/devices."""
    devices: list[DeviceResponse]
    total:   int
