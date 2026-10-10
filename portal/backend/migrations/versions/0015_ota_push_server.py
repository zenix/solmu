# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Add push OTA server support: push_server_url on edge_devices,
signature_b64 on firmware_images, nullable config_id on push_events.

push_server_url enables direct HTTP POST to the device's built-in
ota_push_server (port 8444 by default). signature_b64 stores the ECDSA
P-256 signature alongside the firmware image so it can be reused across
pushes. config_id becomes nullable so firmware/model HTTP push events can
be tracked without a corresponding config record.

Revision ID: 0015
Revises: 0014
Create Date: 2026-04-28 00:00:00.000000
"""

from __future__ import annotations

import sqlalchemy as sa
from alembic import op

revision      = "0015"
down_revision = "0014"
branch_labels = None
depends_on    = None


def upgrade() -> None:
    op.add_column("edge_devices",
        sa.Column("push_server_url", sa.Text(), nullable=True))
    op.add_column("firmware_images",
        sa.Column("signature_b64", sa.Text(), nullable=True))
    op.alter_column("push_events", "config_id", nullable=True)


def downgrade() -> None:
    # Re-applying NOT NULL requires no existing NULLs; callers must clean up.
    op.alter_column("push_events", "config_id", nullable=False)
    op.drop_column("firmware_images", "signature_b64")
    op.drop_column("edge_devices", "push_server_url")
