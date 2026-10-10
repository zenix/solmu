# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

from __future__ import annotations

from datetime import datetime
from enum import Enum
from typing import Any, Optional

from pydantic import BaseModel, Field


# ---------------------------------------------------------------------------
# Sub-models
# ---------------------------------------------------------------------------

class AuthMethod(str, Enum):
    none     = "none"
    psk      = "psk"
    token    = "token"
    cert     = "cert"
    userpass = "userpass"


class AuthConfig(BaseModel):
    method: AuthMethod = AuthMethod.none
    psk:    Optional[str] = None
    token:  Optional[str] = None


class StageConfig(BaseModel):
    type:   str  # "filter" | "transform"
    name:   str
    config: dict[str, Any] = Field(default_factory=dict)


class IngressConfig(BaseModel):
    type:   str
    config: dict[str, Any] = Field(default_factory=dict)


class EgressConfig(BaseModel):
    type:   str
    config: dict[str, Any] = Field(default_factory=dict)


# ---------------------------------------------------------------------------
# Device
# ---------------------------------------------------------------------------

class DeviceEntry(BaseModel):
    id:     str
    label:  Optional[str] = None
    tags:   list[str] = Field(default_factory=list)
    stages: list[StageConfig] = Field(default_factory=list)


# ---------------------------------------------------------------------------
# Pipeline
# ---------------------------------------------------------------------------

class Pipeline(BaseModel):
    id:      str
    exec:    Optional[str] = None
    ingress: Optional[IngressConfig] = None
    stages:  list[StageConfig] = Field(default_factory=list)
    egress:  list[EgressConfig] = Field(default_factory=list)


# ---------------------------------------------------------------------------
# Top-level document
# ---------------------------------------------------------------------------

class ConfigDocument(BaseModel):
    devices:    list[DeviceEntry] = Field(default_factory=list)
    pipelines:  list[Pipeline]    = Field(default_factory=list)
    ota_broker: Optional[str]     = None


# ---------------------------------------------------------------------------
# API request / response wrappers
# ---------------------------------------------------------------------------

class SaveConfigRequest(BaseModel):
    config:      ConfigDocument
    label:       Optional[str] = None
    description: Optional[str] = None


class ConfigRecord(BaseModel):
    id:               int
    named_config_id:  int
    version:          int
    label:            Optional[str]
    description:      Optional[str]
    config_json:      dict[str, Any]
    is_valid:         bool
    created_at:       Optional[datetime]

    model_config = {"from_attributes": True}
