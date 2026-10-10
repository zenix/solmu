# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

from __future__ import annotations

from datetime import datetime
from typing import Optional

from pydantic import BaseModel, Field


class DeviceMapping(BaseModel):
    """A single device assignment within a pipeline mapping."""
    device_id:       str
    auth_profile_id: Optional[str] = None


class PipelineMapping(BaseModel):
    """A pipeline with its assigned devices and per-device auth profiles."""
    pipeline_id: str
    devices:     list[DeviceMapping] = Field(default_factory=list)


class NamedConfigCreate(BaseModel):
    """POST /api/configurations"""
    name:           str = Field(..., min_length=1, max_length=100)
    description:    Optional[str] = None
    mappings:       list[PipelineMapping] = Field(default_factory=list)
    vpn_profile_id: Optional[str] = None


class NamedConfigUpdate(BaseModel):
    """PUT /api/configurations/{id}"""
    name:           Optional[str] = Field(None, min_length=1, max_length=100)
    description:    Optional[str] = None
    mappings:       Optional[list[PipelineMapping]] = None
    vpn_profile_id: Optional[str] = None


class NamedConfigResponse(BaseModel):
    """Response for a single named configuration."""
    id:             int
    name:           str
    description:    Optional[str]
    mappings:       list[PipelineMapping]
    device_count:   int
    pipeline_count: int
    created_at:     Optional[datetime]
    updated_at:     Optional[datetime]

    model_config = {"from_attributes": True}


class SaveNamedConfigVersionRequest(BaseModel):
    """PUT /api/configurations/{id}/config — save a new version snapshot."""
    mappings:    list[PipelineMapping]
    label:       Optional[str] = None
    description: Optional[str] = None
