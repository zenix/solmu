# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

from __future__ import annotations

from typing import Optional

from pydantic import BaseModel


class EdgeDeviceCreate(BaseModel):
    id: str
    label: Optional[str] = None
    description: Optional[str] = None
    hmac_key_hex: Optional[str] = None
    topic_prefix: Optional[str] = None
    wifi_prov_hmac_key_hex: Optional[str] = None
    push_server_url: Optional[str] = None


class EdgeDeviceUpdate(BaseModel):
    label: Optional[str] = None
    description: Optional[str] = None
    hmac_key_hex: Optional[str] = None
    topic_prefix: Optional[str] = None
    wifi_prov_hmac_key_hex: Optional[str] = None
    push_server_url: Optional[str] = None
