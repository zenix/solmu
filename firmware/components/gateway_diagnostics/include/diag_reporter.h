/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "esp_err.h"

esp_err_t diag_reporter_init(void);
void      diag_reporter_stop(void);
