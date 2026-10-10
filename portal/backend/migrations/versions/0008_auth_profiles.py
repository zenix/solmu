# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Add auth_profiles table for reusable authentication templates.

Revision ID: 0008
Revises: 0007
Create Date: 2026-02-28 00:00:00.000000
"""

from __future__ import annotations

import sqlalchemy as sa
from alembic import op

revision      = "0008"
down_revision = "0007"
branch_labels = None
depends_on    = None


def upgrade() -> None:
    op.create_table(
        "auth_profiles",
        sa.Column("id",          sa.Text, primary_key=True),
        sa.Column("name",        sa.Text, nullable=False),
        sa.Column("description", sa.Text),
        sa.Column("method",      sa.Text, nullable=False),
        sa.Column("psk",         sa.Text),
        sa.Column("psk_hex",     sa.Text),
        sa.Column("atecc_slot",  sa.Integer),
        sa.Column("token",       sa.Text),
        sa.Column("username",    sa.Text),
        sa.Column("password",    sa.Text),
        sa.Column("created_at",  sa.DateTime(timezone=True), server_default=sa.func.now()),
        sa.Column("updated_at",  sa.DateTime(timezone=True), server_default=sa.func.now()),
    )


def downgrade() -> None:
    op.drop_table("auth_profiles")
