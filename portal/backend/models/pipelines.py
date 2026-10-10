# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

from __future__ import annotations

from typing import Any, Optional

from pydantic import BaseModel, Field

from models.config import EgressConfig, IngressConfig, StageConfig


class PipelineCreate(BaseModel):
    """Request body for POST /api/pipelines."""
    id:      str = Field(..., min_length=1, max_length=15, pattern=r"^[A-Za-z0-9_]+$")
    exec:    Optional[str] = None
    ingress: Optional[IngressConfig] = None
    stages:  list[StageConfig] = Field(default_factory=list)
    egress:  list[EgressConfig] = Field(default_factory=list)


class PipelineUpdate(BaseModel):
    """Request body for PUT /api/pipelines/{id}."""
    exec:    Optional[str] = None
    ingress: Optional[IngressConfig] = None
    stages:  Optional[list[StageConfig]] = None
    egress:  Optional[list[EgressConfig]] = None


class PipelineResponse(BaseModel):
    """Response shape for a single pipeline."""
    id:      str
    exec:    Optional[str]
    ingress: Optional[IngressConfig]
    stages:  list[StageConfig]
    egress:  list[EgressConfig]

    model_config = {"from_attributes": True}


class PipelineListResponse(BaseModel):
    """Response shape for GET /api/pipelines."""
    pipelines: list[PipelineResponse]
    total:     int
