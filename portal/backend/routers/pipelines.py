# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
Pipeline CRUD endpoints — global pipeline pool.

Pipelines are now stored in the dedicated `pipelines` table (global pool).
They are referenced by named configurations; no config version is created
on pipeline mutations. Use PUT /api/configurations/{id}/config to snapshot.

  GET    /api/pipelines        – list all pipelines
  POST   /api/pipelines        – add a pipeline
  PUT    /api/pipelines/{id}   – update a pipeline
  DELETE /api/pipelines/{id}   – remove a pipeline (409 if referenced by any configuration)
"""

from __future__ import annotations

from datetime import datetime, timezone
from typing import Any, Optional

from fastapi import APIRouter, Depends, HTTPException
from fastapi.responses import JSONResponse
from sqlalchemy import select
from sqlalchemy.ext.asyncio import AsyncSession

from database import get_db
from models.db import NamedConfiguration, Pipeline
from models.pipelines import PipelineCreate, PipelineUpdate
from services.credential_crypto import credential_crypto

router = APIRouter(prefix="/pipelines", tags=["pipelines"])


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def _pipeline_to_dict(p: Pipeline) -> dict[str, Any]:
    d: dict[str, Any] = {
        "id":      p.id,
        "exec":    p.exec_mode,   # exec_mode in DB → exec in JSON response
        "ingress": p.ingress,
        "stages":  p.stages or [],
        "egress":  p.egress or [],
    }
    # Decrypt $senc:v1: tokens so the frontend receives plaintext.
    if d["ingress"]:
        d["ingress"] = credential_crypto.process_config_for_response(d["ingress"])
    if d["stages"]:
        d["stages"] = credential_crypto.process_config_for_response({"_": d["stages"]})["_"]
    if d["egress"]:
        d["egress"] = credential_crypto.process_config_for_response({"_": d["egress"]})["_"]
    return d


def _encrypt_pipeline_fields(pipeline: Pipeline) -> None:
    """Encrypt sensitive credential fields within pipeline JSONB columns."""
    if pipeline.ingress:
        pipeline.ingress = credential_crypto.process_config_for_storage(pipeline.ingress)
    if pipeline.stages:
        pipeline.stages = credential_crypto.process_config_for_storage(
            {"_": pipeline.stages}
        )["_"]
    if pipeline.egress:
        pipeline.egress = credential_crypto.process_config_for_storage(
            {"_": pipeline.egress}
        )["_"]


# ---------------------------------------------------------------------------
# GET /api/pipelines
# ---------------------------------------------------------------------------

@router.get("", summary="List all pipelines")
async def list_pipelines(db: AsyncSession = Depends(get_db)) -> JSONResponse:
    result    = await db.execute(select(Pipeline).order_by(Pipeline.id))
    pipelines = list(result.scalars().all())
    return JSONResponse(content={
        "pipelines": [_pipeline_to_dict(p) for p in pipelines],
        "total":     len(pipelines),
    })


# ---------------------------------------------------------------------------
# POST /api/pipelines
# ---------------------------------------------------------------------------

@router.post("", summary="Add a pipeline to the global pool", status_code=201)
async def add_pipeline(
    body: PipelineCreate,
    db:   AsyncSession = Depends(get_db),
) -> JSONResponse:
    existing = await db.execute(select(Pipeline).where(Pipeline.id == body.id))
    if existing.scalars().first() is not None:
        raise HTTPException(
            status_code=409,
            detail=f"Pipeline with id '{body.id}' already exists",
        )

    pipeline = Pipeline(
        id        = body.id,
        exec_mode = body.exec,   # exec in request → exec_mode in DB
        ingress   = body.ingress.model_dump() if body.ingress else None,
        stages    = [s.model_dump() for s in body.stages],
        egress    = [e.model_dump() for e in body.egress],
    )
    _encrypt_pipeline_fields(pipeline)
    db.add(pipeline)
    await db.flush()
    await db.refresh(pipeline)
    await db.commit()

    return JSONResponse(
        status_code=201,
        content={"pipeline": _pipeline_to_dict(pipeline)},
    )


# ---------------------------------------------------------------------------
# PUT /api/pipelines/{id}
# ---------------------------------------------------------------------------

@router.put("/{pipeline_id}", summary="Update a pipeline in the global pool")
async def update_pipeline(
    pipeline_id: str,
    body:        PipelineUpdate,
    db:          AsyncSession = Depends(get_db),
) -> JSONResponse:
    result   = await db.execute(select(Pipeline).where(Pipeline.id == pipeline_id))
    pipeline = result.scalars().first()
    if pipeline is None:
        raise HTTPException(
            status_code=404,
            detail=f"Pipeline '{pipeline_id}' not found",
        )

    if body.exec is not None:
        pipeline.exec_mode = body.exec
    if body.ingress is not None:
        pipeline.ingress = body.ingress.model_dump()
    if body.stages is not None:
        pipeline.stages = [s.model_dump() for s in body.stages]
    if body.egress is not None:
        pipeline.egress = [e.model_dump() for e in body.egress]

    _encrypt_pipeline_fields(pipeline)

    # Explicitly update updated_at (JSONB changes may not be auto-detected)
    pipeline.updated_at = datetime.now(timezone.utc)

    await db.commit()
    await db.refresh(pipeline)

    return JSONResponse(content={"pipeline": _pipeline_to_dict(pipeline)})


# ---------------------------------------------------------------------------
# DELETE /api/pipelines/{id}
# ---------------------------------------------------------------------------

@router.delete("/{pipeline_id}", summary="Remove a pipeline from the global pool")
async def delete_pipeline(
    pipeline_id: str,
    db:          AsyncSession = Depends(get_db),
) -> JSONResponse:
    result   = await db.execute(select(Pipeline).where(Pipeline.id == pipeline_id))
    pipeline = result.scalars().first()
    if pipeline is None:
        raise HTTPException(
            status_code=404,
            detail=f"Pipeline '{pipeline_id}' not found",
        )

    # Check if any named configuration references this pipeline in its mappings
    nc_result = await db.execute(select(NamedConfiguration))
    affected: list[str] = []
    for nc in nc_result.scalars().all():
        for pm in (nc.mappings or []):
            if pm.get("pipeline_id") == pipeline_id:
                affected.append(nc.name)
                break
    if affected:
        raise HTTPException(
            status_code=409,
            detail=(
                f"Pipeline '{pipeline_id}' is referenced by configuration(s): "
                + ", ".join(f"'{n}'" for n in affected)
                + ". Remove it from those configurations first."
            ),
        )

    await db.delete(pipeline)
    await db.commit()

    return JSONResponse(content={"deleted": pipeline_id})
