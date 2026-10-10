# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Add wifi_prov_hmac_key_hex to edge_devices.

Moves WiFi provisioning HMAC key from global settings to per-device,
since each ATECC608B has its own slot 15 PSK.

Revision ID: 0012
Revises: 0011
Create Date: 2026-03-06 00:00:00.000000
"""

from __future__ import annotations

import sqlalchemy as sa
from alembic import op

revision    = "0012"
down_revision = "0011"
branch_labels = None
depends_on    = None


def upgrade() -> None:
    op.add_column("edge_devices", sa.Column("wifi_prov_hmac_key_hex", sa.Text(), nullable=True))


def downgrade() -> None:
    op.drop_column("edge_devices", "wifi_prov_hmac_key_hex")
