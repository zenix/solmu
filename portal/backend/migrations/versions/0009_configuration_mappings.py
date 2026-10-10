# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Replace device_ids/pipeline_ids with mappings JSONB on named_configurations.

Data migration: converts existing device_ids + pipeline_ids into the new
mappings format where each pipeline gets all existing devices with
auth_profile_id = null.

Revision ID: 0009
Revises: 0008
Create Date: 2026-02-28 00:00:00.000000
"""

from __future__ import annotations

import sqlalchemy as sa
from alembic import op
from sqlalchemy.dialects.postgresql import JSONB

revision      = "0009"
down_revision = "0008"
branch_labels = None
depends_on    = None


def upgrade() -> None:
    # 1. Add mappings column
    op.add_column(
        "named_configurations",
        sa.Column("mappings", JSONB, nullable=False, server_default="[]"),
    )

    # 2. Migrate existing device_ids + pipeline_ids into mappings format
    #    Each pipeline gets all existing devices with auth_profile_id = null
    op.execute(sa.text("""
        UPDATE named_configurations
        SET mappings = (
            SELECT COALESCE(
                jsonb_agg(
                    jsonb_build_object(
                        'pipeline_id', pid,
                        'devices', (
                            SELECT COALESCE(
                                jsonb_agg(
                                    jsonb_build_object(
                                        'device_id', did,
                                        'auth_profile_id', null
                                    )
                                ),
                                '[]'::jsonb
                            )
                            FROM unnest(device_ids) AS did
                        )
                    )
                ),
                '[]'::jsonb
            )
            FROM unnest(pipeline_ids) AS pid
        )
        WHERE array_length(pipeline_ids, 1) > 0
    """))

    # 3. Drop old columns
    op.drop_column("named_configurations", "device_ids")
    op.drop_column("named_configurations", "pipeline_ids")


def downgrade() -> None:
    # 1. Re-add old columns
    op.add_column(
        "named_configurations",
        sa.Column("device_ids", sa.ARRAY(sa.Text), nullable=False, server_default="{}"),
    )
    op.add_column(
        "named_configurations",
        sa.Column("pipeline_ids", sa.ARRAY(sa.Text), nullable=False, server_default="{}"),
    )

    # 2. Migrate mappings back to device_ids/pipeline_ids
    #    Collect unique pipeline_ids from mappings
    op.execute(sa.text("""
        UPDATE named_configurations
        SET pipeline_ids = (
            SELECT COALESCE(
                array_agg(DISTINCT pm->>'pipeline_id'),
                ARRAY[]::text[]
            )
            FROM jsonb_array_elements(mappings) AS pm
        ),
        device_ids = (
            SELECT COALESCE(
                array_agg(DISTINCT dm->>'device_id'),
                ARRAY[]::text[]
            )
            FROM jsonb_array_elements(mappings) AS pm,
                 jsonb_array_elements(pm->'devices') AS dm
        )
        WHERE jsonb_array_length(mappings) > 0
    """))

    # 3. Drop mappings column
    op.drop_column("named_configurations", "mappings")
