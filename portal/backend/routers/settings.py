# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
Application settings endpoints.

  GET /api/settings – get all settings as a flat key→value dict
  PUT /api/settings – update one or more settings
"""

from __future__ import annotations

from fastapi import APIRouter, Depends
from fastapi.responses import JSONResponse
from sqlalchemy.ext.asyncio import AsyncSession

from database import get_db
from services.config_store import get_all_settings, set_settings

router = APIRouter(prefix="/settings", tags=["settings"])


@router.get("", summary="Get all application settings")
async def get_settings(db: AsyncSession = Depends(get_db)) -> JSONResponse:
    settings = await get_all_settings(db)
    return JSONResponse(content=settings)


@router.put("", summary="Update application settings")
async def update_settings(
    body: dict[str, str],
    db:   AsyncSession = Depends(get_db),
) -> JSONResponse:
    updated = await set_settings(db, body)
    return JSONResponse(content=updated)
