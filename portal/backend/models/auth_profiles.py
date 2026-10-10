# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

from __future__ import annotations

from datetime import datetime
from typing import Optional

from pydantic import BaseModel, Field


class AuthProfileCreate(BaseModel):
    """POST /api/auth-profiles"""
    id:          str = Field(..., min_length=1, max_length=64, pattern=r"^[A-Za-z0-9_\-]+$")
    name:        str = Field(..., min_length=1, max_length=100)
    description: Optional[str] = None
    method:      str = Field(..., pattern=r"^(none|psk|token|cert|userpass)$")
    psk:         Optional[str] = None
    psk_hex:     Optional[str] = None
    atecc_slot:  Optional[int] = None
    token:       Optional[str] = None
    username:    Optional[str] = None
    password:    Optional[str] = None


class AuthProfileUpdate(BaseModel):
    """PUT /api/auth-profiles/{id}"""
    name:        Optional[str] = Field(None, min_length=1, max_length=100)
    description: Optional[str] = None
    method:      Optional[str] = Field(None, pattern=r"^(none|psk|token|cert|userpass)$")
    psk:         Optional[str] = None
    psk_hex:     Optional[str] = None
    atecc_slot:  Optional[int] = None
    token:       Optional[str] = None
    username:    Optional[str] = None
    password:    Optional[str] = None


class AuthProfileResponse(BaseModel):
    """Response shape for a single auth profile."""
    id:          str
    name:        str
    description: Optional[str]
    method:      str
    psk:         Optional[str]
    psk_hex:     Optional[str]
    atecc_slot:  Optional[int]
    token:       Optional[str]
    username:    Optional[str]
    password:    Optional[str]
    created_at:  Optional[datetime]
    updated_at:  Optional[datetime]

    model_config = {"from_attributes": True}
