# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Move auth from device entries to ingress config block.

For each config_json row in the configs table:
  - Build a device_id -> auth map from the devices[] array
  - For each pipeline, if its ingress.config dict exists, populate an
    ingress.config.auth dict from the device_id -> auth map
  - Strip the auth key from every device entry
Drop the auth column from the devices table.

Revision ID: 0006
Revises: 0005
Create Date: 2024-01-06 00:00:00.000000
"""

from __future__ import annotations

import sqlalchemy as sa
from alembic import op
from sqlalchemy.dialects import postgresql

revision      = "0006"
down_revision = "0005"
branch_labels = None
depends_on    = None


# ---------------------------------------------------------------------------
# Upgrade
# ---------------------------------------------------------------------------

def upgrade() -> None:
    # ------------------------------------------------------------------
    # 1. Data migration: move auth from device entries into ingress config
    # ------------------------------------------------------------------
    # For every row in configs, rewrite config_json:
    #   a) Build device_id -> auth map from devices[]
    #   b) For each pipeline, merge that map into ingress.config.auth
    #      (only pipelines that have an ingress with a config dict)
    #   c) Remove the auth key from every device entry in devices[]
    op.execute(sa.text("""
        UPDATE configs
        SET config_json = (
            WITH
            -- Extract device_id -> auth mapping from this row's config_json
            device_auth AS (
                SELECT
                    jsonb_object_agg(
                        d->>'id',
                        COALESCE(d->'auth', '{"method":"none"}'::jsonb)
                    ) AS auth_map
                FROM jsonb_array_elements(config_json->'devices') AS d
                WHERE d->>'id' IS NOT NULL
            ),

            -- Rebuild devices[] without the auth key on each entry
            new_devices AS (
                SELECT jsonb_agg(d - 'auth' ORDER BY idx) AS arr
                FROM jsonb_array_elements(config_json->'devices') WITH ORDINALITY AS t(d, idx)
            ),

            -- Rebuild pipelines[], injecting auth into each ingress.config
            new_pipelines AS (
                SELECT jsonb_agg(
                    CASE
                        -- Pipeline has ingress with a config sub-object
                        WHEN p->'ingress' IS NOT NULL
                             AND jsonb_typeof(p->'ingress') = 'object'
                             AND p->'ingress'->'config' IS NOT NULL
                             AND jsonb_typeof(p->'ingress'->'config') = 'object'
                        THEN
                            jsonb_set(
                                p,
                                '{ingress,config,auth}',
                                COALESCE((SELECT auth_map FROM device_auth), '{}'::jsonb),
                                true
                            )
                        ELSE p
                    END
                    ORDER BY idx
                ) AS arr
                FROM jsonb_array_elements(config_json->'pipelines') WITH ORDINALITY AS t(p, idx)
            )

            SELECT
                config_json
                -- Replace devices array
                || jsonb_build_object('devices', COALESCE((SELECT arr FROM new_devices), '[]'::jsonb))
                -- Replace pipelines array
                || jsonb_build_object('pipelines', COALESCE((SELECT arr FROM new_pipelines), '[]'::jsonb))
        )
    """))

    # ------------------------------------------------------------------
    # 2. Drop auth column from the devices pool table
    # ------------------------------------------------------------------
    op.drop_column("devices", "auth")


# ---------------------------------------------------------------------------
# Downgrade
# ---------------------------------------------------------------------------

def downgrade() -> None:
    # Re-add auth column with a default of {"method": "none"}
    op.add_column(
        "devices",
        sa.Column(
            "auth",
            postgresql.JSONB(astext_type=sa.Text()),
            nullable=False,
            server_default=sa.text("'{\"method\":\"none\"}'::jsonb"),
        ),
    )

    # Reverse the config_json transformation: strip auth from ingress.config
    # and restore it to each device entry.
    # NOTE: The per-device auth detail cannot be fully recovered from the
    # ingress.config.auth dict (which is keyed by device_id), but the best-
    # effort approach is to restore it for devices present in config_json.
    op.execute(sa.text("""
        UPDATE configs
        SET config_json = (
            WITH
            -- Collect the merged auth map from the first pipeline ingress.config.auth
            -- (all pipelines should have the same map after the upgrade)
            ingress_auth AS (
                SELECT COALESCE(
                    (
                        SELECT p->'ingress'->'config'->'auth'
                        FROM jsonb_array_elements(config_json->'pipelines') AS p
                        WHERE p->'ingress'->'config'->'auth' IS NOT NULL
                        LIMIT 1
                    ),
                    '{}'::jsonb
                ) AS auth_map
            ),

            -- Rebuild devices[] with auth restored from the ingress auth map
            new_devices AS (
                SELECT jsonb_agg(
                    jsonb_set(
                        d,
                        '{auth}',
                        COALESCE(
                            (SELECT auth_map->>(d->>'id') FROM ingress_auth),
                            '{"method":"none"}'::jsonb
                        ),
                        true
                    )
                    ORDER BY idx
                ) AS arr
                FROM jsonb_array_elements(config_json->'devices') WITH ORDINALITY AS t(d, idx)
            ),

            -- Rebuild pipelines[], stripping auth from ingress.config
            new_pipelines AS (
                SELECT jsonb_agg(
                    CASE
                        WHEN p->'ingress'->'config'->'auth' IS NOT NULL
                        THEN
                            jsonb_set(
                                p,
                                '{ingress,config}',
                                (p->'ingress'->'config') - 'auth',
                                false
                            )
                        ELSE p
                    END
                    ORDER BY idx
                ) AS arr
                FROM jsonb_array_elements(config_json->'pipelines') WITH ORDINALITY AS t(p, idx)
            )

            SELECT
                config_json
                || jsonb_build_object('devices', COALESCE((SELECT arr FROM new_devices), '[]'::jsonb))
                || jsonb_build_object('pipelines', COALESCE((SELECT arr FROM new_pipelines), '[]'::jsonb))
        )
    """))
