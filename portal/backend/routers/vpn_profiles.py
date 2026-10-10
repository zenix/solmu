# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
VPN profile CRUD endpoints — reusable WireGuard configurations.

VPN profiles define WireGuard tunnel settings that are injected as the
top-level "wireguard" object in the assembled config document.
They are referenced by named configurations via vpn_profile_id.

  GET    /api/vpn-profiles        - list all
  POST   /api/vpn-profiles        - create
  PUT    /api/vpn-profiles/{id}   - update
  DELETE /api/vpn-profiles/{id}   - delete (409 if referenced by any configuration)
"""

from __future__ import annotations

from datetime import datetime, timezone
from typing import Any

from fastapi import APIRouter, Depends, HTTPException
from fastapi.responses import JSONResponse
from sqlalchemy import select
from sqlalchemy.ext.asyncio import AsyncSession

from database import get_db
from models.db import NamedConfiguration, VpnProfile
from models.vpn_profiles import VpnProfileCreate, VpnProfileUpdate
from services.credential_crypto import credential_crypto

router = APIRouter(prefix="/vpn-profiles", tags=["vpn-profiles"])

# Credential fields that are encrypted at rest
_CREDENTIAL_FIELDS = ("private_key", "peer_preshared_key")


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def _profile_to_dict(p: VpnProfile) -> dict[str, Any]:
    result = {
        "id":                        p.id,
        "name":                      p.name,
        "description":               p.description,
        "enabled":                   p.enabled,
        "private_key":               p.private_key,
        "address":                   p.address,
        "netmask":                   p.netmask,
        "dns":                       p.dns,
        "listen_port":               p.listen_port,
        "peer_public_key":           p.peer_public_key,
        "peer_preshared_key":        p.peer_preshared_key,
        "peer_endpoint":             p.peer_endpoint,
        "peer_allowed_ips":          p.peer_allowed_ips,
        "peer_persistent_keepalive": p.peer_persistent_keepalive,
        "reconnect_interval_sec":    p.reconnect_interval_sec,
        "connect_timeout_sec":       p.connect_timeout_sec,
        "created_at":                p.created_at.isoformat() if p.created_at else None,
        "updated_at":                p.updated_at.isoformat() if p.updated_at else None,
    }
    # Decrypt credential fields for response
    for field in _CREDENTIAL_FIELDS:
        val = result.get(field)
        if val and credential_crypto.is_encrypted(val):
            result[field] = credential_crypto.decrypt(val)
    return result


def _encrypt_profile_fields(profile: VpnProfile) -> None:
    """Encrypt sensitive credential fields before storage."""
    for field in _CREDENTIAL_FIELDS:
        val = getattr(profile, field, None)
        if val and isinstance(val, str) and not credential_crypto.is_encrypted(val):
            setattr(profile, field, credential_crypto.encrypt(val))


# ---------------------------------------------------------------------------
# GET /api/vpn-profiles
# ---------------------------------------------------------------------------

@router.get("", summary="List all VPN profiles")
async def list_vpn_profiles(db: AsyncSession = Depends(get_db)) -> JSONResponse:
    result = await db.execute(select(VpnProfile).order_by(VpnProfile.name))
    profiles = list(result.scalars().all())
    return JSONResponse(content={
        "vpn_profiles": [_profile_to_dict(p) for p in profiles],
        "total": len(profiles),
    })


# ---------------------------------------------------------------------------
# POST /api/vpn-profiles
# ---------------------------------------------------------------------------

@router.post("", summary="Create a VPN profile", status_code=201)
async def create_vpn_profile(
    body: VpnProfileCreate,
    db:   AsyncSession = Depends(get_db),
) -> JSONResponse:
    existing = await db.execute(select(VpnProfile).where(VpnProfile.id == body.id))
    if existing.scalars().first() is not None:
        raise HTTPException(
            status_code=409,
            detail=f"VPN profile with id '{body.id}' already exists",
        )

    profile = VpnProfile(
        id                        = body.id,
        name                      = body.name,
        description               = body.description,
        enabled                   = body.enabled,
        private_key               = body.private_key,
        address                   = body.address,
        netmask                   = body.netmask,
        dns                       = body.dns,
        listen_port               = body.listen_port,
        peer_public_key           = body.peer_public_key,
        peer_preshared_key        = body.peer_preshared_key,
        peer_endpoint             = body.peer_endpoint,
        peer_allowed_ips          = body.peer_allowed_ips,
        peer_persistent_keepalive = body.peer_persistent_keepalive,
        reconnect_interval_sec    = body.reconnect_interval_sec,
        connect_timeout_sec       = body.connect_timeout_sec,
    )
    _encrypt_profile_fields(profile)
    db.add(profile)
    await db.flush()
    await db.refresh(profile)
    await db.commit()

    return JSONResponse(status_code=201, content=_profile_to_dict(profile))


# ---------------------------------------------------------------------------
# PUT /api/vpn-profiles/{id}
# ---------------------------------------------------------------------------

@router.put("/{profile_id}", summary="Update a VPN profile")
async def update_vpn_profile(
    profile_id: str,
    body:       VpnProfileUpdate,
    db:         AsyncSession = Depends(get_db),
) -> JSONResponse:
    result = await db.execute(select(VpnProfile).where(VpnProfile.id == profile_id))
    profile = result.scalars().first()
    if profile is None:
        raise HTTPException(status_code=404, detail=f"VPN profile '{profile_id}' not found")

    if body.name is not None:
        profile.name = body.name
    if body.description is not None:
        profile.description = body.description
    if body.enabled is not None:
        profile.enabled = body.enabled
    if body.private_key is not None:
        profile.private_key = body.private_key
    if body.address is not None:
        profile.address = body.address
    if body.netmask is not None:
        profile.netmask = body.netmask
    if body.dns is not None:
        profile.dns = body.dns
    if body.listen_port is not None:
        profile.listen_port = body.listen_port
    if body.peer_public_key is not None:
        profile.peer_public_key = body.peer_public_key
    if body.peer_preshared_key is not None:
        profile.peer_preshared_key = body.peer_preshared_key
    if body.peer_endpoint is not None:
        profile.peer_endpoint = body.peer_endpoint
    if body.peer_allowed_ips is not None:
        profile.peer_allowed_ips = body.peer_allowed_ips
    if body.peer_persistent_keepalive is not None:
        profile.peer_persistent_keepalive = body.peer_persistent_keepalive
    if body.reconnect_interval_sec is not None:
        profile.reconnect_interval_sec = body.reconnect_interval_sec
    if body.connect_timeout_sec is not None:
        profile.connect_timeout_sec = body.connect_timeout_sec

    _encrypt_profile_fields(profile)
    profile.updated_at = datetime.now(timezone.utc)
    await db.commit()
    await db.refresh(profile)

    return JSONResponse(content=_profile_to_dict(profile))


# ---------------------------------------------------------------------------
# DELETE /api/vpn-profiles/{id}
# ---------------------------------------------------------------------------

@router.delete("/{profile_id}", summary="Delete a VPN profile")
async def delete_vpn_profile(
    profile_id: str,
    db:         AsyncSession = Depends(get_db),
) -> JSONResponse:
    result = await db.execute(select(VpnProfile).where(VpnProfile.id == profile_id))
    profile = result.scalars().first()
    if profile is None:
        raise HTTPException(status_code=404, detail=f"VPN profile '{profile_id}' not found")

    # Check if any named configuration references this VPN profile
    nc_result = await db.execute(select(NamedConfiguration))
    referencing_configs: list[str] = []
    for nc in nc_result.scalars().all():
        if nc.vpn_profile_id == profile_id:
            referencing_configs.append(nc.name)

    if referencing_configs:
        raise HTTPException(
            status_code=409,
            detail=(
                f"VPN profile '{profile_id}' is referenced by configuration(s): "
                + ", ".join(f"'{n}'" for n in referencing_configs)
                + ". Remove it from those configurations first."
            ),
        )

    await db.delete(profile)
    await db.commit()

    return JSONResponse(content={"deleted": profile_id})
