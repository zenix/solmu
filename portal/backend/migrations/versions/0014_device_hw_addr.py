# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Add hw_addr column to devices table.

Hardware address field (e.g. BLE MAC "AA:BB:CC:DD:EE:FF") on device
entries.  BLE scan uses this to build its MAC→device_id lookup from
the device registry, removing the need for inline ble_scan.config.devices.

Revision ID: 0014
Revises: 0013
Create Date: 2026-03-08 00:00:00.000000
"""

from __future__ import annotations

import sqlalchemy as sa
from alembic import op

revision    = "0014"
down_revision = "0013"
branch_labels = None
depends_on    = None


def upgrade() -> None:
    op.add_column("devices", sa.Column("hw_addr", sa.Text(), nullable=True))


def downgrade() -> None:
    op.drop_column("devices", "hw_addr")
