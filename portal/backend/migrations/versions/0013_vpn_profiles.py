# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Add vpn_profiles table and vpn_profile_id to named_configurations.

VPN profiles are reusable WireGuard configurations that can be attached
to a Named Configuration.  During config assembly the selected profile
is injected as the top-level "wireguard" object in the config JSON.

Revision ID: 0013
Revises: 0012
Create Date: 2026-03-07 00:00:00.000000
"""

from __future__ import annotations

import sqlalchemy as sa
from alembic import op

revision    = "0013"
down_revision = "0012"
branch_labels = None
depends_on    = None


def upgrade() -> None:
    op.create_table(
        "vpn_profiles",
        sa.Column("id", sa.Text(), primary_key=True),
        sa.Column("name", sa.Text(), nullable=False),
        sa.Column("description", sa.Text()),
        sa.Column("enabled", sa.Boolean(), nullable=False, server_default=sa.text("true")),
        sa.Column("private_key", sa.Text()),
        sa.Column("address", sa.Text(), nullable=False),
        sa.Column("netmask", sa.Text()),
        sa.Column("dns", sa.Text()),
        sa.Column("listen_port", sa.Integer()),
        sa.Column("peer_public_key", sa.Text(), nullable=False),
        sa.Column("peer_preshared_key", sa.Text()),
        sa.Column("peer_endpoint", sa.Text(), nullable=False),
        sa.Column("peer_allowed_ips", sa.Text(), nullable=False),
        sa.Column("peer_persistent_keepalive", sa.Integer()),
        sa.Column("reconnect_interval_sec", sa.Integer()),
        sa.Column("connect_timeout_sec", sa.Integer()),
        sa.Column("created_at", sa.DateTime(timezone=True), server_default=sa.func.now()),
        sa.Column("updated_at", sa.DateTime(timezone=True), server_default=sa.func.now()),
    )

    op.add_column(
        "named_configurations",
        sa.Column("vpn_profile_id", sa.Text(), nullable=True),
    )


def downgrade() -> None:
    op.drop_column("named_configurations", "vpn_profile_id")
    op.drop_table("vpn_profiles")
