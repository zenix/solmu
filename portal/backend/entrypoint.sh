#!/bin/sh

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

set -e

echo "[entrypoint] Running Alembic migrations..."
alembic upgrade head

echo "[entrypoint] Starting FastAPI server..."
exec uvicorn main:app --host 0.0.0.0 --port 8000 --log-level "${LOG_LEVEL:-info}"
