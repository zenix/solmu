# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Add named_configurations, devices, and pipelines pool tables.

Introduces multi-configuration support:
  - devices    table: global pool of IoT devices (extracted from config_json)
  - pipelines  table: global pool of pipelines (extracted from config_json)
  - named_configurations table: named sets of device_ids + pipeline_ids
  - configs.named_config_id FK scopes versions per named-configuration
  - push_events.named_config_id for efficient per-config push history

Revision ID: 0004
Revises: 0003
Create Date: 2024-01-04 00:00:00.000000
"""

from __future__ import annotations

import sqlalchemy as sa
from alembic import op
from sqlalchemy.dialects import postgresql

revision      = "0004"
down_revision = "0003"
branch_labels = None
depends_on    = None


# ---------------------------------------------------------------------------
# Upgrade
# ---------------------------------------------------------------------------

def upgrade() -> None:
    # ------------------------------------------------------------------
    # 1. devices (global pool)
    # ------------------------------------------------------------------
    op.create_table(
        "devices",
        sa.Column("id",         sa.Text(),                nullable=False),
        sa.Column("label",      sa.Text(),                nullable=True),
        sa.Column("auth",       postgresql.JSONB(astext_type=sa.Text()),
                  nullable=False, server_default=sa.text("'{\"method\":\"none\"}'::jsonb")),
        sa.Column("tags",       postgresql.JSONB(astext_type=sa.Text()),
                  nullable=False, server_default=sa.text("'[]'::jsonb")),
        sa.Column("stages",     postgresql.JSONB(astext_type=sa.Text()),
                  nullable=False, server_default=sa.text("'[]'::jsonb")),
        sa.Column("created_at", sa.DateTime(timezone=True),
                  nullable=False, server_default=sa.text("now()")),
        sa.Column("updated_at", sa.DateTime(timezone=True),
                  nullable=False, server_default=sa.text("now()")),
        sa.PrimaryKeyConstraint("id"),
        sa.CheckConstraint(
            r"id ~ '^[A-Za-z0-9_\-]{1,31}$'",
            name="devices_id_format",
        ),
    )
    op.create_index("idx_devices_created_at", "devices",
                    [sa.text("created_at DESC")])

    # ------------------------------------------------------------------
    # 2. pipelines (global pool)
    # ------------------------------------------------------------------
    op.create_table(
        "pipelines",
        sa.Column("id",         sa.Text(),                nullable=False),
        sa.Column("exec_mode",  sa.Text(),                nullable=True),
        sa.Column("ingress",    postgresql.JSONB(astext_type=sa.Text()), nullable=True),
        sa.Column("stages",     postgresql.JSONB(astext_type=sa.Text()),
                  nullable=False, server_default=sa.text("'[]'::jsonb")),
        sa.Column("egress",     postgresql.JSONB(astext_type=sa.Text()),
                  nullable=False, server_default=sa.text("'[]'::jsonb")),
        sa.Column("created_at", sa.DateTime(timezone=True),
                  nullable=False, server_default=sa.text("now()")),
        sa.Column("updated_at", sa.DateTime(timezone=True),
                  nullable=False, server_default=sa.text("now()")),
        sa.PrimaryKeyConstraint("id"),
        sa.CheckConstraint(
            r"id ~ '^[A-Za-z0-9_]{1,15}$'",
            name="pipelines_id_format",
        ),
    )
    op.create_index("idx_pipelines_created_at", "pipelines",
                    [sa.text("created_at DESC")])

    # ------------------------------------------------------------------
    # 3. named_configurations
    # ------------------------------------------------------------------
    op.create_table(
        "named_configurations",
        sa.Column("id",           sa.BigInteger(), autoincrement=True, nullable=False),
        sa.Column("name",         sa.Text(),       nullable=False),
        sa.Column("description",  sa.Text(),       nullable=True),
        sa.Column("device_ids",
                  postgresql.ARRAY(sa.Text()),
                  nullable=False, server_default=sa.text("'{}'::text[]")),
        sa.Column("pipeline_ids",
                  postgresql.ARRAY(sa.Text()),
                  nullable=False, server_default=sa.text("'{}'::text[]")),
        sa.Column("created_at", sa.DateTime(timezone=True),
                  nullable=False, server_default=sa.text("now()")),
        sa.Column("updated_at", sa.DateTime(timezone=True),
                  nullable=False, server_default=sa.text("now()")),
        sa.PrimaryKeyConstraint("id"),
        sa.UniqueConstraint("name", name="named_configurations_name_unique"),
        sa.CheckConstraint("name <> ''", name="named_configurations_name_nonempty"),
    )
    op.create_index("idx_named_configurations_name", "named_configurations", ["name"])

    # ------------------------------------------------------------------
    # 4. Data migration – extract devices from latest config_json
    # ------------------------------------------------------------------
    op.execute(sa.text("""
        INSERT INTO devices (id, label, auth, tags, stages)
        SELECT DISTINCT ON (d->>'id')
            d->>'id'                                               AS id,
            NULLIF(d->>'label', '')                                AS label,
            COALESCE(d->'auth', '{\"method\":\"none\"}'::jsonb)    AS auth,
            COALESCE(d->'tags', '[]'::jsonb)                       AS tags,
            COALESCE(d->'stages', '[]'::jsonb)                     AS stages
        FROM (
            SELECT config_json
            FROM configs
            ORDER BY version DESC
            LIMIT 1
        ) latest,
        jsonb_array_elements(latest.config_json->'devices') AS d
        WHERE d->>'id' IS NOT NULL
          AND d->>'id' ~ '^[A-Za-z0-9_\\-]{1,31}$'
        ON CONFLICT (id) DO NOTHING
    """))

    # ------------------------------------------------------------------
    # 5. Data migration – extract pipelines from latest config_json
    # ------------------------------------------------------------------
    op.execute(sa.text("""
        INSERT INTO pipelines (id, exec_mode, ingress, stages, egress)
        SELECT DISTINCT ON (p->>'id')
            p->>'id'                             AS id,
            NULLIF(p->>'exec', '')               AS exec_mode,
            p->'ingress'                         AS ingress,
            COALESCE(p->'stages', '[]'::jsonb)   AS stages,
            COALESCE(p->'egress', '[]'::jsonb)   AS egress
        FROM (
            SELECT config_json
            FROM configs
            ORDER BY version DESC
            LIMIT 1
        ) latest,
        jsonb_array_elements(latest.config_json->'pipelines') AS p
        WHERE p->>'id' IS NOT NULL
          AND p->>'id' ~ '^[A-Za-z0-9_]{1,15}$'
        ON CONFLICT (id) DO NOTHING
    """))

    # ------------------------------------------------------------------
    # 6. Create "Default" named configuration from latest config_json
    # ------------------------------------------------------------------
    op.execute(sa.text("""
        INSERT INTO named_configurations (name, description, device_ids, pipeline_ids)
        SELECT
            'Default',
            'Migrated from initial single-configuration setup',
            COALESCE(
                ARRAY(
                    SELECT d->>'id'
                    FROM jsonb_array_elements(config_json->'devices') d
                    WHERE d->>'id' IS NOT NULL
                      AND d->>'id' ~ '^[A-Za-z0-9_\\-]{1,31}$'
                ),
                '{}'::text[]
            ),
            COALESCE(
                ARRAY(
                    SELECT p->>'id'
                    FROM jsonb_array_elements(config_json->'pipelines') p
                    WHERE p->>'id' IS NOT NULL
                      AND p->>'id' ~ '^[A-Za-z0-9_]{1,15}$'
                ),
                '{}'::text[]
            )
        FROM configs
        ORDER BY version DESC
        LIMIT 1
    """))

    # Handle fresh install (no existing config rows)
    op.execute(sa.text("""
        INSERT INTO named_configurations (name, description, device_ids, pipeline_ids)
        SELECT 'Default', 'Default configuration', '{}', '{}'
        WHERE NOT EXISTS (
            SELECT 1 FROM named_configurations WHERE name = 'Default'
        )
    """))

    # ------------------------------------------------------------------
    # 7. Add named_config_id FK to configs
    # ------------------------------------------------------------------
    op.add_column(
        "configs",
        sa.Column("named_config_id", sa.BigInteger(), nullable=True),
    )

    # Back-fill: all existing config rows belong to the Default named config
    op.execute(sa.text("""
        UPDATE configs
        SET named_config_id = (
            SELECT id FROM named_configurations WHERE name = 'Default' LIMIT 1
        )
        WHERE named_config_id IS NULL
    """))

    op.alter_column("configs", "named_config_id", nullable=False)

    op.create_foreign_key(
        "configs_named_config_id_fkey",
        "configs", "named_configurations",
        ["named_config_id"], ["id"],
        ondelete="RESTRICT",
    )

    # Drop old global version uniqueness; add per-named-config version uniqueness
    op.drop_constraint("configs_version_unique", "configs", type_="unique")
    op.create_unique_constraint(
        "configs_named_config_version_unique",
        "configs",
        ["named_config_id", "version"],
    )

    # Drop old version index and add new composite index
    op.drop_index("idx_configs_version_desc", table_name="configs")
    op.create_index(
        "idx_configs_named_config_version",
        "configs",
        ["named_config_id", sa.text("version DESC")],
    )

    # ------------------------------------------------------------------
    # 8. Add named_config_id FK to push_events
    # ------------------------------------------------------------------
    op.add_column(
        "push_events",
        sa.Column("named_config_id", sa.BigInteger(), nullable=True),
    )

    # Back-fill from configs
    op.execute(sa.text("""
        UPDATE push_events pe
        SET named_config_id = c.named_config_id
        FROM configs c
        WHERE pe.config_id = c.id
    """))

    op.create_foreign_key(
        "push_events_named_config_id_fkey",
        "push_events", "named_configurations",
        ["named_config_id"], ["id"],
        ondelete="SET NULL",
    )
    op.create_index(
        "idx_push_events_named_config_id",
        "push_events",
        ["named_config_id"],
    )

    # ------------------------------------------------------------------
    # 9. Recreate views to reflect new schema
    # ------------------------------------------------------------------
    op.execute(sa.text("DROP VIEW IF EXISTS v_push_history"))
    op.execute(sa.text("DROP VIEW IF EXISTS v_current_config"))

    op.execute(sa.text("""
        CREATE VIEW v_current_config AS
            SELECT DISTINCT ON (named_config_id) *
            FROM configs
            ORDER BY named_config_id, version DESC
    """))

    op.execute(sa.text("""
        CREATE VIEW v_push_history AS
            SELECT
                pe.id,
                pe.named_config_id,
                nc.name              AS named_config_name,
                pe.config_version,
                c.label              AS config_label,
                pe.push_method,
                pe.target,
                pe.status,
                pe.layer,
                pe.error_message,
                pe.ack_payload,
                pe.edge_device_id,
                pe.pushed_at,
                pe.acked_at
            FROM push_events pe
            JOIN configs c ON c.id = pe.config_id
            LEFT JOIN named_configurations nc ON nc.id = pe.named_config_id
            ORDER BY pe.pushed_at DESC
    """))


# ---------------------------------------------------------------------------
# Downgrade
# ---------------------------------------------------------------------------

def downgrade() -> None:
    op.execute(sa.text("DROP VIEW IF EXISTS v_push_history"))
    op.execute(sa.text("DROP VIEW IF EXISTS v_current_config"))

    # Restore original views
    op.execute(sa.text("""
        CREATE VIEW v_current_config AS
            SELECT * FROM configs ORDER BY version DESC LIMIT 1
    """))

    op.execute(sa.text("""
        CREATE VIEW v_push_history AS
            SELECT
                pe.id,
                pe.config_version,
                c.label       AS config_label,
                pe.push_method,
                pe.target,
                pe.status,
                pe.layer,
                pe.error_message,
                pe.ack_payload,
                pe.pushed_at,
                pe.acked_at
            FROM push_events pe
            JOIN configs c ON c.id = pe.config_id
            ORDER BY pe.pushed_at DESC
    """))

    # Remove named_config_id from push_events
    op.drop_index("idx_push_events_named_config_id", table_name="push_events")
    op.drop_constraint("push_events_named_config_id_fkey", "push_events", type_="foreignkey")
    op.drop_column("push_events", "named_config_id")

    # Restore configs constraints
    op.drop_index("idx_configs_named_config_version", table_name="configs")
    op.drop_constraint("configs_named_config_version_unique", "configs", type_="unique")
    op.drop_constraint("configs_named_config_id_fkey", "configs", type_="foreignkey")
    op.drop_column("configs", "named_config_id")

    op.create_unique_constraint("configs_version_unique", "configs", ["version"])
    op.create_index("idx_configs_version_desc", "configs", [sa.text("version DESC")])

    # Drop new tables
    op.drop_index("idx_named_configurations_name", table_name="named_configurations")
    op.drop_table("named_configurations")

    op.drop_index("idx_pipelines_created_at", table_name="pipelines")
    op.drop_table("pipelines")

    op.drop_index("idx_devices_created_at", table_name="devices")
    op.drop_table("devices")
