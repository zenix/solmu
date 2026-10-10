/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

void test_ingress_register(void);
void test_ingress_push_message(const char *payload, const char *topic);

void test_egress_register(void);
void test_egress_clear(void);
int test_egress_get_count(void);
const char *test_egress_get_payload(int index);
