# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

from __future__ import annotations

from datetime import datetime
from typing import Optional

from pydantic import BaseModel, Field


class VpnProfileCreate(BaseModel):
    """POST /api/vpn-profiles"""
    id:                        str = Field(..., min_length=1, max_length=64, pattern=r"^[A-Za-z0-9_\-]+$")
    name:                      str = Field(..., min_length=1, max_length=100)
    description:               Optional[str] = None
    enabled:                   bool = True
    private_key:               str = Field(..., min_length=1)
    address:                   str = Field(..., min_length=1)
    netmask:                   Optional[str] = None
    dns:                       Optional[str] = None
    listen_port:               Optional[int] = None
    peer_public_key:           str = Field(..., min_length=1)
    peer_preshared_key:        Optional[str] = None
    peer_endpoint:             str = Field(..., min_length=1)
    peer_allowed_ips:          str = Field(..., min_length=1)
    peer_persistent_keepalive: Optional[int] = None
    reconnect_interval_sec:    Optional[int] = None
    connect_timeout_sec:       Optional[int] = None


class VpnProfileUpdate(BaseModel):
    """PUT /api/vpn-profiles/{id}"""
    name:                      Optional[str] = Field(None, min_length=1, max_length=100)
    description:               Optional[str] = None
    enabled:                   Optional[bool] = None
    private_key:               Optional[str] = None
    address:                   Optional[str] = None
    netmask:                   Optional[str] = None
    dns:                       Optional[str] = None
    listen_port:               Optional[int] = None
    peer_public_key:           Optional[str] = None
    peer_preshared_key:        Optional[str] = None
    peer_endpoint:             Optional[str] = None
    peer_allowed_ips:          Optional[str] = None
    peer_persistent_keepalive: Optional[int] = None
    reconnect_interval_sec:    Optional[int] = None
    connect_timeout_sec:       Optional[int] = None


class VpnProfileResponse(BaseModel):
    """Response shape for a single VPN profile."""
    id:                        str
    name:                      str
    description:               Optional[str]
    enabled:                   bool
    private_key:               Optional[str]
    address:                   str
    netmask:                   Optional[str]
    dns:                       Optional[str]
    listen_port:               Optional[int]
    peer_public_key:           str
    peer_preshared_key:        Optional[str]
    peer_endpoint:             str
    peer_allowed_ips:          str
    peer_persistent_keepalive: Optional[int]
    reconnect_interval_sec:    Optional[int]
    connect_timeout_sec:       Optional[int]
    created_at:                Optional[datetime]
    updated_at:                Optional[datetime]

    model_config = {"from_attributes": True}
