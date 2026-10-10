#! /bin/sh

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

idf.py set-target esp32c6   # only needed once
idf.py build
