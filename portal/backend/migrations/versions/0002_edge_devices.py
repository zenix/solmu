# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Add edge_devices table and edge_device_id FK column to push_events.

Revision ID: 0002
Revises: 0001
Create Date: 2024-01-02 00:00:00.000000
"""

from __future__ import annotations

from alembic import op
import sqlalchemy as sa

# ---------------------------------------------------------------------------
# Alembic revision metadata
# ---------------------------------------------------------------------------

revision = "0002"
down_revision = "0001"
branch_labels = None
depends_on = None


# ---------------------------------------------------------------------------
# Upgrade
# ---------------------------------------------------------------------------

def upgrade() -> None:
    # ------------------------------------------------------------------
    # edge_devices
    # ------------------------------------------------------------------
    op.create_table(
        "edge_devices",
        sa.Column("id",          sa.Text(),                  nullable=False),
        sa.Column("label",       sa.Text(),                  nullable=True),
        sa.Column("description", sa.Text(),                  nullable=True),
        sa.Column(
            "created_at",
            sa.DateTime(timezone=True),
            nullable=False,
            server_default=sa.text("now()"),
        ),
        sa.PrimaryKeyConstraint("id"),
    )

    # ------------------------------------------------------------------
    # push_events – add edge_device_id FK column
    # ------------------------------------------------------------------
    op.add_column(
        "push_events",
        sa.Column("edge_device_id", sa.Text(), nullable=True),
    )

    op.create_foreign_key(
        "push_events_edge_device_id_fkey",
        "push_events",
        "edge_devices",
        ["edge_device_id"],
        ["id"],
        ondelete="SET NULL",
    )

    op.create_index(
        "idx_push_events_edge_device_id",
        "push_events",
        ["edge_device_id"],
        unique=False,
    )


# ---------------------------------------------------------------------------
# Downgrade
# ---------------------------------------------------------------------------

def downgrade() -> None:
    op.drop_index("idx_push_events_edge_device_id", table_name="push_events")
    op.drop_constraint("push_events_edge_device_id_fkey", "push_events", type_="foreignkey")
    op.drop_column("push_events", "edge_device_id")
    op.drop_table("edge_devices")
