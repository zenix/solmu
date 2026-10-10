# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

from __future__ import annotations

from typing import Optional

from pydantic import BaseModel


class FirmwarePushRequest(BaseModel):
    topic_prefix:   Optional[str] = None
    signature_b64:  Optional[str] = None
    edge_device_id: Optional[str] = None


class FirmwareDirectPushRequest(BaseModel):
    edge_device_id: str


class FirmwareUpdateRequest(BaseModel):
    signature_b64: Optional[str] = None
