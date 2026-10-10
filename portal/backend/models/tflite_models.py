# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

from __future__ import annotations

from typing import Optional

from pydantic import BaseModel, ConfigDict


class TfliteModelResponse(BaseModel):
    """Metadata for a stored .tflite model (no binary data)."""

    model_config = ConfigDict(from_attributes=True)

    id:          int
    filename:    str
    label:       str
    sha256:      str
    size_bytes:  int
    uploaded_at: str


class TfliteModelListResponse(BaseModel):
    models: list[TfliteModelResponse]
    total:  int


class ModelPushRequest(BaseModel):
    topic_prefix:   Optional[str] = None
    hmac_key_hex:   Optional[str] = None
    edge_device_id: Optional[str] = None
    chunk_size:     int = 65536   # 64 KB default per chunk
    version:        int = 1


class ModelDirectPushRequest(BaseModel):
    edge_device_id: str
