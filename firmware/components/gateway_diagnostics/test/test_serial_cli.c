/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Serial CLI unit tests.
 *
 * serial_cli_init() takes over the UART/USB-serial-JTAG console, which
 * conflicts with the Unity test runner that also uses the same console
 * for interactive test selection and output.  Running serial_cli_init()
 * would corrupt test output or hang.
 *
 * All tests in this file are unconditionally skipped.
 */
#include "unity.h"
#include "serial_cli.h"

TEST_CASE("serial_cli_init skipped (conflicts with Unity console)", "[serial_cli]")
{
    TEST_IGNORE_MESSAGE("serial_cli conflicts with Unity test console");
}
