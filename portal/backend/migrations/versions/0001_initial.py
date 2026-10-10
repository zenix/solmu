# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Initial schema – configs, push_events, app_settings tables plus views.

Revision ID: 0001
Revises:
Create Date: 2024-01-01 00:00:00.000000
"""

from __future__ import annotations

from alembic import op
import sqlalchemy as sa
from sqlalchemy.dialects import postgresql

# ---------------------------------------------------------------------------
# Alembic revision metadata
# ---------------------------------------------------------------------------

revision = "0001"
down_revision = None
branch_labels = None
depends_on = None


# ---------------------------------------------------------------------------
# Upgrade
# ---------------------------------------------------------------------------

def upgrade() -> None:
    # ------------------------------------------------------------------
    # configs
    # ------------------------------------------------------------------
    op.create_table(
        "configs",
        sa.Column("id",          sa.BigInteger(),                  autoincrement=True, nullable=False),
        sa.Column("version",     sa.Integer(),                     nullable=False),
        sa.Column("label",       sa.Text(),                        nullable=True),
        sa.Column("description", sa.Text(),                        nullable=True),
        sa.Column("config_json", postgresql.JSONB(astext_type=sa.Text()), nullable=False),
        sa.Column(
            "is_valid",
            sa.Boolean(),
            nullable=False,
            server_default=sa.text("false"),
        ),
        sa.Column(
            "created_at",
            sa.DateTime(timezone=True),
            nullable=False,
            server_default=sa.text("now()"),
        ),
        sa.PrimaryKeyConstraint("id"),
        sa.UniqueConstraint("version", name="configs_version_unique"),
        sa.CheckConstraint("version > 0", name="configs_version_positive"),
    )

    op.create_index(
        "idx_configs_version_desc",
        "configs",
        [sa.text("version DESC")],
        unique=False,
    )

    # ------------------------------------------------------------------
    # push_events
    # ------------------------------------------------------------------
    op.create_table(
        "push_events",
        sa.Column("id",             sa.BigInteger(),             autoincrement=True, nullable=False),
        sa.Column("config_id",      sa.BigInteger(),             nullable=False),
        sa.Column("config_version", sa.Integer(),                nullable=False),
        sa.Column("push_method",    sa.Text(),                   nullable=False),
        sa.Column("target",         sa.Text(),                   nullable=False),
        sa.Column(
            "status",
            sa.Text(),
            nullable=False,
            server_default=sa.text("'pending'"),
        ),
        sa.Column("error_message",  sa.Text(),                   nullable=True),
        sa.Column("ack_payload",    postgresql.JSONB(astext_type=sa.Text()), nullable=True),
        sa.Column(
            "layer",
            sa.Text(),
            nullable=False,
            server_default=sa.text("'ota'"),
        ),
        sa.Column(
            "pushed_at",
            sa.DateTime(timezone=True),
            nullable=False,
            server_default=sa.text("now()"),
        ),
        sa.Column("acked_at",       sa.DateTime(timezone=True),  nullable=True),
        sa.ForeignKeyConstraint(
            ["config_id"],
            ["configs.id"],
            name     = "push_events_config_id_fkey",
            ondelete = "RESTRICT",
        ),
        sa.PrimaryKeyConstraint("id"),
        sa.CheckConstraint(
            "push_method IN ('mqtt', 'serial')",
            name="push_method_check",
        ),
        sa.CheckConstraint(
            "status IN ('pending', 'sent', 'ack_ok', 'ack_failed', 'error')",
            name="push_status_check",
        ),
        sa.CheckConstraint(
            "layer IN ('ota', 'user')",
            name="push_layer_check",
        ),
    )

    op.create_index(
        "idx_push_events_config_id",
        "push_events",
        ["config_id"],
        unique=False,
    )
    op.create_index(
        "idx_push_events_pushed_at",
        "push_events",
        [sa.text("pushed_at DESC")],
        unique=False,
    )

    # ------------------------------------------------------------------
    # app_settings
    # ------------------------------------------------------------------
    op.create_table(
        "app_settings",
        sa.Column("key",   sa.Text(), nullable=False),
        sa.Column("value", sa.Text(), nullable=True),
        sa.Column(
            "updated_at",
            sa.DateTime(timezone=True),
            nullable=False,
            server_default=sa.text("now()"),
        ),
        sa.PrimaryKeyConstraint("key"),
    )

    # Seed default settings
    op.execute(
        sa.text(
            """
            INSERT INTO app_settings (key, value) VALUES
                ('default_mqtt_broker',       'mqtt://localhost:1883'),
                ('default_mqtt_topic_prefix', 'config'),
                ('default_serial_port',       ''),
                ('default_serial_baud',       '115200'),
                ('hmac_signing_key_hex',      '')
            """
        )
    )

    # ------------------------------------------------------------------
    # Views (raw SQL via op.execute)
    # ------------------------------------------------------------------
    op.execute(
        sa.text(
            """
            CREATE VIEW v_current_config AS
                SELECT * FROM configs ORDER BY version DESC LIMIT 1
            """
        )
    )

    op.execute(
        sa.text(
            """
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
            """
        )
    )


# ---------------------------------------------------------------------------
# Downgrade
# ---------------------------------------------------------------------------

def downgrade() -> None:
    op.execute(sa.text("DROP VIEW IF EXISTS v_push_history"))
    op.execute(sa.text("DROP VIEW IF EXISTS v_current_config"))

    op.drop_index("idx_push_events_pushed_at",  table_name="push_events")
    op.drop_index("idx_push_events_config_id",  table_name="push_events")
    op.drop_table("push_events")

    op.drop_index("idx_configs_version_desc", table_name="configs")
    op.drop_table("configs")

    op.drop_table("app_settings")
