# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
PostgreSQL-backed config persistence service.

All functions accept a SQLAlchemy AsyncSession and perform the relevant
database operations, returning ORM objects or plain dicts.
"""

from __future__ import annotations

from datetime import datetime
from typing import Any, Optional

from sqlalchemy import select, func, text
from sqlalchemy.ext.asyncio import AsyncSession

from models.db import AppSetting, Config, EdgeDevice, PushEvent


# ---------------------------------------------------------------------------
# Config helpers
# ---------------------------------------------------------------------------

async def get_current_config(
    db: AsyncSession,
    named_config_id: int,
) -> Optional[Config]:
    """Return the Config row with the highest version for the given named config, or None."""
    result = await db.execute(
        select(Config)
        .where(Config.named_config_id == named_config_id)
        .order_by(Config.version.desc())
        .limit(1)
    )
    return result.scalars().first()


async def get_all_configs(
    db: AsyncSession,
    named_config_id: int,
    limit: int = 20,
) -> list[Config]:
    """Return Config rows for the given named config ordered by version descending."""
    result = await db.execute(
        select(Config)
        .where(Config.named_config_id == named_config_id)
        .order_by(Config.version.desc())
        .limit(limit)
    )
    return list(result.scalars().all())


async def save_config(
    db:               AsyncSession,
    named_config_id:  int,
    config_json:      dict[str, Any],
    label:            Optional[str],
    description:      Optional[str],
    is_valid:         bool,
) -> Config:
    """
    Insert a new Config row with version = MAX(version for this named config) + 1.
    Returns the newly created Config.
    """
    max_version_result = await db.execute(
        select(func.max(Config.version))
        .where(Config.named_config_id == named_config_id)
    )
    max_version: Optional[int] = max_version_result.scalar()
    next_version = (max_version or 0) + 1

    new_config = Config(
        named_config_id = named_config_id,
        version         = next_version,
        label           = label,
        description     = description,
        config_json     = config_json,
        is_valid        = is_valid,
    )
    db.add(new_config)
    await db.flush()
    await db.refresh(new_config)
    await db.commit()
    return new_config


# ---------------------------------------------------------------------------
# Push event helpers
# ---------------------------------------------------------------------------

async def get_push_history(
    db:              AsyncSession,
    limit:           int = 20,
    named_config_id: Optional[int] = None,
) -> list[dict[str, Any]]:
    """
    Return push events joined with config info, ordered by pushed_at desc.
    Optionally filter by named_config_id.
    """
    query = (
        select(
            PushEvent.id,
            PushEvent.config_version,
            Config.label.label("config_label"),
            PushEvent.push_method,
            PushEvent.target,
            PushEvent.status,
            PushEvent.layer,
            PushEvent.error_message,
            PushEvent.ack_payload,
            PushEvent.edge_device_id,
            PushEvent.named_config_id,
            PushEvent.pushed_at,
            PushEvent.acked_at,
        )
        .outerjoin(Config, Config.id == PushEvent.config_id)
        .order_by(PushEvent.pushed_at.desc())
        .limit(limit)
    )

    if named_config_id is not None:
        query = query.where(PushEvent.named_config_id == named_config_id)

    result = await db.execute(query)
    rows = result.mappings().all()
    return [dict(row) for row in rows]


async def create_push_event(
    db:              AsyncSession,
    config_id:       int,
    config_version:  int,
    push_method:     str,
    target:          str,
    layer:           str = "ota",
    status:          str = "pending",
    edge_device_id:  Optional[str] = None,
    named_config_id: Optional[int] = None,
) -> PushEvent:
    """Create and persist a new PushEvent row."""
    event = PushEvent(
        config_id       = config_id,
        config_version  = config_version,
        push_method     = push_method,
        target          = target,
        layer           = layer,
        status          = status,
        edge_device_id  = edge_device_id,
        named_config_id = named_config_id,
    )
    db.add(event)
    await db.flush()
    await db.refresh(event)
    await db.commit()
    return event


async def create_ota_push_event(
    db:              AsyncSession,
    push_method:     str,
    target:          str,
    edge_device_id:  str,
    status:          str = "sent",
) -> PushEvent:
    """Create a push event for firmware or model OTA (no associated config record)."""
    event = PushEvent(
        config_id       = None,
        config_version  = 0,
        push_method     = push_method,
        target          = target,
        layer           = "ota",
        status          = status,
        edge_device_id  = edge_device_id,
    )
    db.add(event)
    await db.flush()
    await db.refresh(event)
    await db.commit()
    return event


async def update_push_event_status(
    db:            AsyncSession,
    push_id:       int,
    status:        str,
    error_message: Optional[str]          = None,
    ack_payload:   Optional[dict[str, Any]] = None,
    acked_at:      Optional[datetime]      = None,
) -> Optional[PushEvent]:
    """Update the status (and optionally ack fields) of an existing PushEvent."""
    result = await db.execute(
        select(PushEvent).where(PushEvent.id == push_id)
    )
    event: Optional[PushEvent] = result.scalars().first()
    if event is None:
        return None

    event.status = status
    if error_message is not None:
        event.error_message = error_message
    if ack_payload is not None:
        event.ack_payload = ack_payload
    if acked_at is not None:
        event.acked_at = acked_at

    await db.commit()
    await db.refresh(event)
    return event


# ---------------------------------------------------------------------------
# App settings helpers
# ---------------------------------------------------------------------------

async def get_all_settings(db: AsyncSession) -> dict[str, str]:
    """Return all app_settings as a plain key→value dict."""
    result = await db.execute(select(AppSetting))
    rows = result.scalars().all()
    return {row.key: (row.value or "") for row in rows}


async def set_setting(db: AsyncSession, key: str, value: str) -> AppSetting:
    """Upsert a single setting."""
    result = await db.execute(
        select(AppSetting).where(AppSetting.key == key)
    )
    setting: Optional[AppSetting] = result.scalars().first()
    if setting is None:
        setting = AppSetting(key=key, value=value)
        db.add(setting)
    else:
        setting.value = value
        setting.updated_at = func.now()

    await db.commit()
    await db.refresh(setting)
    return setting


async def set_settings(db: AsyncSession, updates: dict[str, str]) -> dict[str, str]:
    """Upsert multiple settings at once. Returns the full settings dict afterwards."""
    for key, value in updates.items():
        await set_setting(db, key, value)
    return await get_all_settings(db)


# ---------------------------------------------------------------------------
# HMAC key resolution: on-the-fly → per-device → global → reject
# ---------------------------------------------------------------------------

async def resolve_hmac_key(
    db: AsyncSession,
    on_the_fly_key: Optional[str] = None,
    edge_device_id: Optional[str] = None,
) -> str:
    """
    Resolve HMAC signing key using the priority chain:
      1. on-the-fly key from the request body
      2. per-device key from EdgeDevice.hmac_key_hex
    Raises ValueError if no key is found at any level.
    """
    # 1. On-the-fly key from request
    if on_the_fly_key:
        return on_the_fly_key

    # 2. Per-device key
    if edge_device_id:
        device = await db.get(EdgeDevice, edge_device_id)
        if device and device.hmac_key_hex:
            return device.hmac_key_hex

    raise ValueError(
        "HMAC signing key is required. Provide hmac_key_hex in the request "
        "or configure a per-device key on the target edge device."
    )


async def resolve_topic_prefix(
    db: AsyncSession,
    explicit_prefix: Optional[str] = None,
    edge_device_id: Optional[str] = None,
    mqtt_default: Optional[str] = None,
) -> str:
    """
    Resolve MQTT topic prefix using the priority chain:
      1. Explicit prefix from the request body
      2. Per-device prefix from EdgeDevice.topic_prefix
      3. MQTT service default (from connection status)
    Falls back to "config" if nothing is set.
    """
    if explicit_prefix:
        return explicit_prefix

    if edge_device_id:
        device = await db.get(EdgeDevice, edge_device_id)
        if device and device.topic_prefix:
            return device.topic_prefix

    return mqtt_default or "config"
