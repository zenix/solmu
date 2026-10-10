# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Add label column to tflite_models table.

Revision ID: 0005
Revises: 0004
Create Date: 2024-01-05 00:00:00.000000
"""

from __future__ import annotations

import sqlalchemy as sa
from alembic import op

revision      = "0005"
down_revision = "0004"
branch_labels = None
depends_on    = None


def upgrade() -> None:
    op.add_column(
        "tflite_models",
        sa.Column("label", sa.Text(), nullable=False, server_default=""),
    )


def downgrade() -> None:
    op.drop_column("tflite_models", "label")
