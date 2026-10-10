# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Add per-device security fields to edge_devices.

Moves HMAC signing key and topic prefix from global settings to per-device,
so each physical device can have its own ATECC608B slot 1 key.

Revision ID: 0011
Revises: 0010
Create Date: 2026-03-06 00:00:00.000000
"""

from __future__ import annotations

import sqlalchemy as sa
from alembic import op

revision    = "0011"
down_revision = "0010"
branch_labels = None
depends_on    = None


def upgrade() -> None:
    op.add_column("edge_devices", sa.Column("hmac_key_hex",   sa.Text(), nullable=True))
    op.add_column("edge_devices", sa.Column("topic_prefix",   sa.Text(), nullable=True))


def downgrade() -> None:
    op.drop_column("edge_devices", "topic_prefix")
    op.drop_column("edge_devices", "hmac_key_hex")
