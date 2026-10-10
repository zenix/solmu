# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Add tflite_models table for storing .tflite model binaries.

Revision ID: 0003
Revises: 0002
Create Date: 2024-01-03 00:00:00.000000
"""

from __future__ import annotations

import sqlalchemy as sa
from alembic import op

revision    = "0003"
down_revision = "0002"
branch_labels = None
depends_on    = None


def upgrade() -> None:
    op.create_table(
        "tflite_models",
        sa.Column("id",          sa.BigInteger(), autoincrement=True, nullable=False),
        sa.Column("filename",    sa.Text(),        nullable=False),
        sa.Column("sha256",      sa.Text(),        nullable=False),
        sa.Column("size_bytes",  sa.BigInteger(),  nullable=False),
        sa.Column("model_data",  sa.LargeBinary(), nullable=False),
        sa.Column("uploaded_at", sa.DateTime(timezone=True),
                  server_default=sa.text("now()"), nullable=False),
        sa.PrimaryKeyConstraint("id"),
        sa.UniqueConstraint("sha256"),
    )


def downgrade() -> None:
    op.drop_table("tflite_models")
