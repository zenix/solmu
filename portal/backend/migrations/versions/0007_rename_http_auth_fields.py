# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Rename auth_user/auth_pass to username/password in HTTP module configs.

For each config_json row in the configs table:
  - For each pipeline whose egress type is http_send or https_post, rename
    auth_user -> username and auth_pass -> password in egress.config.
  - For each pipeline whose ingress type is http_pull or https_pull, rename
    auth_user -> username and auth_pass -> password in ingress.config.

MQTT modules and ingress-auth blocks already use username/password natively,
so only the HTTP-specific blocks need updating.

Revision ID: 0007
Revises: 0006
Create Date: 2026-02-28 00:00:00.000000
"""

from __future__ import annotations

import sqlalchemy as sa
from alembic import op

revision      = "0007"
down_revision = "0006"
branch_labels = None
depends_on    = None

# Module types whose config blocks use auth_user / auth_pass
_HTTP_EGRESS_TYPES = ("http_send", "https_post")
_HTTP_INGRESS_TYPES = ("http_pull", "https_pull")


def upgrade() -> None:
    # Rename auth_user -> username and auth_pass -> password inside every
    # pipeline's egress.config / ingress.config for HTTP module types.
    op.execute(sa.text("""
        UPDATE configs
        SET config_json = (
            WITH new_pipelines AS (
                SELECT jsonb_agg(
                    CASE
                        -- Egress is an HTTP type with a config sub-object
                        WHEN p->'egress'->>'type' IN ('http_send', 'https_post')
                             AND p->'egress'->'config' IS NOT NULL
                             AND jsonb_typeof(p->'egress'->'config') = 'object'
                        THEN jsonb_set(
                            -- Also handle ingress if it's HTTP
                            CASE
                                WHEN p->'ingress'->>'type' IN ('http_pull', 'https_pull')
                                     AND p->'ingress'->'config' IS NOT NULL
                                     AND jsonb_typeof(p->'ingress'->'config') = 'object'
                                THEN jsonb_set(
                                    p,
                                    '{ingress,config}',
                                    (
                                        SELECT COALESCE(
                                            jsonb_object_agg(
                                                CASE k
                                                    WHEN 'auth_user' THEN 'username'
                                                    WHEN 'auth_pass' THEN 'password'
                                                    ELSE k
                                                END,
                                                v
                                            ),
                                            '{}'::jsonb
                                        )
                                        FROM jsonb_each(p->'ingress'->'config') AS t(k, v)
                                    ),
                                    false
                                )
                                ELSE p
                            END,
                            '{egress,config}',
                            (
                                SELECT COALESCE(
                                    jsonb_object_agg(
                                        CASE k
                                            WHEN 'auth_user' THEN 'username'
                                            WHEN 'auth_pass' THEN 'password'
                                            ELSE k
                                        END,
                                        v
                                    ),
                                    '{}'::jsonb
                                )
                                FROM jsonb_each(p->'egress'->'config') AS t(k, v)
                            ),
                            false
                        )

                        -- Ingress is an HTTP type (but egress is NOT http)
                        WHEN p->'ingress'->>'type' IN ('http_pull', 'https_pull')
                             AND p->'ingress'->'config' IS NOT NULL
                             AND jsonb_typeof(p->'ingress'->'config') = 'object'
                        THEN jsonb_set(
                            p,
                            '{ingress,config}',
                            (
                                SELECT COALESCE(
                                    jsonb_object_agg(
                                        CASE k
                                            WHEN 'auth_user' THEN 'username'
                                            WHEN 'auth_pass' THEN 'password'
                                            ELSE k
                                        END,
                                        v
                                    ),
                                    '{}'::jsonb
                                )
                                FROM jsonb_each(p->'ingress'->'config') AS t(k, v)
                            ),
                            false
                        )

                        ELSE p
                    END
                    ORDER BY idx
                ) AS arr
                FROM jsonb_array_elements(config_json->'pipelines') WITH ORDINALITY AS t(p, idx)
            )

            SELECT
                config_json
                || jsonb_build_object(
                    'pipelines',
                    COALESCE((SELECT arr FROM new_pipelines), '[]'::jsonb)
                )
        )
    """))


def downgrade() -> None:
    # Reverse: rename username -> auth_user and password -> auth_pass, but
    # ONLY inside HTTP module config blocks (not MQTT/ingress-auth which
    # legitimately use username/password).
    op.execute(sa.text("""
        UPDATE configs
        SET config_json = (
            WITH new_pipelines AS (
                SELECT jsonb_agg(
                    CASE
                        -- Egress is an HTTP type
                        WHEN p->'egress'->>'type' IN ('http_send', 'https_post')
                             AND p->'egress'->'config' IS NOT NULL
                             AND jsonb_typeof(p->'egress'->'config') = 'object'
                        THEN jsonb_set(
                            CASE
                                WHEN p->'ingress'->>'type' IN ('http_pull', 'https_pull')
                                     AND p->'ingress'->'config' IS NOT NULL
                                     AND jsonb_typeof(p->'ingress'->'config') = 'object'
                                THEN jsonb_set(
                                    p,
                                    '{ingress,config}',
                                    (
                                        SELECT COALESCE(
                                            jsonb_object_agg(
                                                CASE k
                                                    WHEN 'username' THEN 'auth_user'
                                                    WHEN 'password' THEN 'auth_pass'
                                                    ELSE k
                                                END,
                                                v
                                            ),
                                            '{}'::jsonb
                                        )
                                        FROM jsonb_each(p->'ingress'->'config') AS t(k, v)
                                    ),
                                    false
                                )
                                ELSE p
                            END,
                            '{egress,config}',
                            (
                                SELECT COALESCE(
                                    jsonb_object_agg(
                                        CASE k
                                            WHEN 'username' THEN 'auth_user'
                                            WHEN 'password' THEN 'auth_pass'
                                            ELSE k
                                        END,
                                        v
                                    ),
                                    '{}'::jsonb
                                )
                                FROM jsonb_each(p->'egress'->'config') AS t(k, v)
                            ),
                            false
                        )

                        -- Ingress is an HTTP type (but egress is NOT http)
                        WHEN p->'ingress'->>'type' IN ('http_pull', 'https_pull')
                             AND p->'ingress'->'config' IS NOT NULL
                             AND jsonb_typeof(p->'ingress'->'config') = 'object'
                        THEN jsonb_set(
                            p,
                            '{ingress,config}',
                            (
                                SELECT COALESCE(
                                    jsonb_object_agg(
                                        CASE k
                                            WHEN 'username' THEN 'auth_user'
                                            WHEN 'password' THEN 'auth_pass'
                                            ELSE k
                                        END,
                                        v
                                    ),
                                    '{}'::jsonb
                                )
                                FROM jsonb_each(p->'ingress'->'config') AS t(k, v)
                            ),
                            false
                        )

                        ELSE p
                    END
                    ORDER BY idx
                ) AS arr
                FROM jsonb_array_elements(config_json->'pipelines') WITH ORDINALITY AS t(p, idx)
            )

            SELECT
                config_json
                || jsonb_build_object(
                    'pipelines',
                    COALESCE((SELECT arr FROM new_pipelines), '[]'::jsonb)
                )
        )
    """))
