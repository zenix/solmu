# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
Auth profile CRUD endpoints — reusable authentication templates.

Auth profiles define how devices authenticate with pipeline ingress endpoints.
They are referenced by configuration mappings (device-pipeline pairs).

  GET    /api/auth-profiles        - list all
  POST   /api/auth-profiles        - create
  PUT    /api/auth-profiles/{id}   - update
  DELETE /api/auth-profiles/{id}   - delete (409 if referenced in any configuration mapping)
"""

from __future__ import annotations

from datetime import datetime, timezone
from typing import Any

from fastapi import APIRouter, Depends, HTTPException
from fastapi.responses import JSONResponse
from sqlalchemy import select
from sqlalchemy.ext.asyncio import AsyncSession

from database import get_db
from models.db import AuthProfile, NamedConfiguration
from models.auth_profiles import AuthProfileCreate, AuthProfileUpdate
from services.credential_crypto import credential_crypto

router = APIRouter(prefix="/auth-profiles", tags=["auth-profiles"])

# Credential fields that are encrypted at rest
_CREDENTIAL_FIELDS = ("psk", "psk_hex", "token", "password")


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def _profile_to_dict(p: AuthProfile) -> dict[str, Any]:
    result = {
        "id":          p.id,
        "name":        p.name,
        "description": p.description,
        "method":      p.method,
        "psk":         p.psk,
        "psk_hex":     p.psk_hex,
        "atecc_slot":  p.atecc_slot,
        "token":       p.token,
        "username":    p.username,
        "password":    p.password,
        "created_at":  p.created_at.isoformat() if p.created_at else None,
        "updated_at":  p.updated_at.isoformat() if p.updated_at else None,
    }
    # Decrypt credential fields for response
    for field in _CREDENTIAL_FIELDS:
        val = result.get(field)
        if val and credential_crypto.is_encrypted(val):
            result[field] = credential_crypto.decrypt(val)
    return result


def _encrypt_profile_fields(profile: AuthProfile) -> None:
    """Encrypt sensitive credential fields before storage."""
    for field in _CREDENTIAL_FIELDS:
        val = getattr(profile, field, None)
        if val and isinstance(val, str) and not credential_crypto.is_encrypted(val):
            setattr(profile, field, credential_crypto.encrypt(val))


def _is_profile_referenced(mappings: list[dict]) -> bool:
    """Check if any mapping references the given auth profile by scanning mappings."""
    # This is called per-profile from the delete handler
    return False  # placeholder; real check is in delete handler


# ---------------------------------------------------------------------------
# GET /api/auth-profiles
# ---------------------------------------------------------------------------

@router.get("", summary="List all auth profiles")
async def list_auth_profiles(db: AsyncSession = Depends(get_db)) -> JSONResponse:
    result = await db.execute(select(AuthProfile).order_by(AuthProfile.name))
    profiles = list(result.scalars().all())

    # Build "referenced by" map: profile_id → list of configuration names
    nc_result = await db.execute(select(NamedConfiguration))
    refs: dict[str, list[str]] = {}
    for nc in nc_result.scalars().all():
        for pm in (nc.mappings or []):
            for dm in pm.get("devices", []):
                pid = dm.get("auth_profile_id")
                if pid:
                    refs.setdefault(pid, [])
                    if nc.name not in refs[pid]:
                        refs[pid].append(nc.name)

    profile_dicts = []
    for p in profiles:
        pd = _profile_to_dict(p)
        pd["referenced_by"] = refs.get(p.id, [])
        profile_dicts.append(pd)

    return JSONResponse(content={
        "auth_profiles": profile_dicts,
        "total": len(profiles),
    })


# ---------------------------------------------------------------------------
# POST /api/auth-profiles
# ---------------------------------------------------------------------------

@router.post("", summary="Create an auth profile", status_code=201)
async def create_auth_profile(
    body: AuthProfileCreate,
    db:   AsyncSession = Depends(get_db),
) -> JSONResponse:
    # Check for duplicate ID
    existing = await db.execute(select(AuthProfile).where(AuthProfile.id == body.id))
    if existing.scalars().first() is not None:
        raise HTTPException(
            status_code=409,
            detail=f"Auth profile with id '{body.id}' already exists",
        )

    profile = AuthProfile(
        id          = body.id,
        name        = body.name,
        description = body.description,
        method      = body.method,
        psk         = body.psk,
        psk_hex     = body.psk_hex,
        atecc_slot  = body.atecc_slot,
        token       = body.token,
        username    = body.username,
        password    = body.password,
    )
    _encrypt_profile_fields(profile)
    db.add(profile)
    await db.flush()
    await db.refresh(profile)
    await db.commit()

    return JSONResponse(status_code=201, content=_profile_to_dict(profile))


# ---------------------------------------------------------------------------
# PUT /api/auth-profiles/{id}
# ---------------------------------------------------------------------------

@router.put("/{profile_id}", summary="Update an auth profile")
async def update_auth_profile(
    profile_id: str,
    body:       AuthProfileUpdate,
    db:         AsyncSession = Depends(get_db),
) -> JSONResponse:
    result = await db.execute(select(AuthProfile).where(AuthProfile.id == profile_id))
    profile = result.scalars().first()
    if profile is None:
        raise HTTPException(status_code=404, detail=f"Auth profile '{profile_id}' not found")

    if body.name is not None:
        profile.name = body.name
    if body.description is not None:
        profile.description = body.description
    if body.method is not None:
        profile.method = body.method
    # Always allow updating credential fields (even to None to clear them)
    if body.psk is not None:
        profile.psk = body.psk
    if body.psk_hex is not None:
        profile.psk_hex = body.psk_hex
    if body.atecc_slot is not None:
        profile.atecc_slot = body.atecc_slot
    if body.token is not None:
        profile.token = body.token
    if body.username is not None:
        profile.username = body.username
    if body.password is not None:
        profile.password = body.password

    _encrypt_profile_fields(profile)
    profile.updated_at = datetime.now(timezone.utc)
    await db.commit()
    await db.refresh(profile)

    return JSONResponse(content=_profile_to_dict(profile))


# ---------------------------------------------------------------------------
# DELETE /api/auth-profiles/{id}
# ---------------------------------------------------------------------------

@router.delete("/{profile_id}", summary="Delete an auth profile")
async def delete_auth_profile(
    profile_id: str,
    db:         AsyncSession = Depends(get_db),
) -> JSONResponse:
    result = await db.execute(select(AuthProfile).where(AuthProfile.id == profile_id))
    profile = result.scalars().first()
    if profile is None:
        raise HTTPException(status_code=404, detail=f"Auth profile '{profile_id}' not found")

    # Check if any named configuration references this auth profile in its mappings
    nc_result = await db.execute(select(NamedConfiguration))
    referencing_configs: list[str] = []
    for nc in nc_result.scalars().all():
        mappings = nc.mappings or []
        for pm in mappings:
            for dm in pm.get("devices", []):
                if dm.get("auth_profile_id") == profile_id:
                    referencing_configs.append(nc.name)
                    break
            if nc.name in referencing_configs:
                break

    if referencing_configs:
        raise HTTPException(
            status_code=409,
            detail=(
                f"Auth profile '{profile_id}' is referenced by configuration(s): "
                + ", ".join(f"'{n}'" for n in referencing_configs)
                + ". Remove it from those configurations first."
            ),
        )

    await db.delete(profile)
    await db.commit()

    return JSONResponse(content={"deleted": profile_id})
