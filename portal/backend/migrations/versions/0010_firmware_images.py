# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Add firmware_images table for storing firmware binaries for OTA.

Revision ID: 0010
Revises: 0009
Create Date: 2026-03-06 00:00:00.000000
"""

from __future__ import annotations

import sqlalchemy as sa
from alembic import op

revision    = "0010"
down_revision = "0009"
branch_labels = None
depends_on    = None


def upgrade() -> None:
    op.create_table(
        "firmware_images",
        sa.Column("id",          sa.BigInteger(), autoincrement=True, nullable=False),
        sa.Column("filename",    sa.Text(),        nullable=False),
        sa.Column("label",       sa.Text(),        nullable=False, server_default=""),
        sa.Column("version",     sa.Text(),        nullable=False, server_default=""),
        sa.Column("sha256",      sa.Text(),        nullable=False),
        sa.Column("size_bytes",  sa.BigInteger(),  nullable=False),
        sa.Column("image_data",  sa.LargeBinary(), nullable=False),
        sa.Column("uploaded_at", sa.DateTime(timezone=True),
                  server_default=sa.text("now()"), nullable=False),
        sa.PrimaryKeyConstraint("id"),
        sa.UniqueConstraint("sha256"),
    )


def downgrade() -> None:
    op.drop_table("firmware_images")
