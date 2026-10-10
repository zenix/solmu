#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
encrypt_credential.py - Encrypt credentials via serial connection to an ESP32 device.

Usage:
    python3 encrypt_credential.py --port /dev/ttyUSB0 --plaintext "my-secret"
    python3 encrypt_credential.py --port /dev/ttyUSB0 --file secret.pem
    echo "my-secret" | python3 encrypt_credential.py --port /dev/ttyUSB0
"""

import argparse
import base64
import sys
import time

try:
    import serial
except ImportError:
    print("Error: pyserial is not installed. Run: pip install pyserial", file=sys.stderr)
    sys.exit(1)


TIMEOUT_SECONDS = 10
PROMPT_PREFIX = "gw>"
ENC_TOKEN_PREFIX = "$enc:v"


def open_serial(port: str, baud: int) -> serial.Serial:
    """Open the serial port and return the Serial object."""
    try:
        ser = serial.Serial(
            port=port,
            baudrate=baud,
            timeout=1,
        )
        return ser
    except serial.SerialException as exc:
        print(f"Error: Could not open serial port {port!r}: {exc}", file=sys.stderr)
        sys.exit(1)


def send_command(ser: serial.Serial, command: str) -> None:
    """Flush the input buffer and write a command followed by a newline."""
    ser.reset_input_buffer()
    ser.write((command + "\n").encode("utf-8"))
    ser.flush()


def read_response(ser: serial.Serial, stop_prefix: str) -> str | None:
    """
    Read lines from the serial port until a line starting with stop_prefix is
    found, or until TIMEOUT_SECONDS have elapsed.

    Returns the matching line (stripped), or None on timeout.
    Lines that are echo-back of the command or prompt lines (starting with
    PROMPT_PREFIX) are silently ignored.
    """
    deadline = time.monotonic() + TIMEOUT_SECONDS
    while time.monotonic() < deadline:
        try:
            raw = ser.readline()
        except serial.SerialException as exc:
            print(f"Error: Serial read failed: {exc}", file=sys.stderr)
            sys.exit(1)

        if not raw:
            # Timeout on readline (1-second inner timeout); loop again.
            continue

        line = raw.decode("utf-8", errors="replace").strip()

        if not line:
            continue

        # Skip prompt lines and empty-ish lines
        if line.startswith(PROMPT_PREFIX):
            continue

        if line.startswith(stop_prefix):
            return line

    return None


def check_crypto_available(ser: serial.Serial) -> None:
    """
    Send 'crypto status' and verify that the response contains 'available: yes'.
    Exits with code 1 if not available.
    """
    send_command(ser, "crypto status")

    deadline = time.monotonic() + TIMEOUT_SECONDS
    found_status = False

    while time.monotonic() < deadline:
        try:
            raw = ser.readline()
        except serial.SerialException as exc:
            print(f"Error: Serial read failed: {exc}", file=sys.stderr)
            sys.exit(1)

        if not raw:
            continue

        line = raw.decode("utf-8", errors="replace").strip()

        if not line or line.startswith(PROMPT_PREFIX):
            continue

        if "available:" in line.lower():
            found_status = True
            if "available: yes" in line.lower():
                return
            else:
                print(
                    f"Error: Crypto subsystem reports not available: {line}",
                    file=sys.stderr,
                )
                sys.exit(1)

        # Once we have seen the status line and it was not "yes", we already
        # exited above.  If we reach a blank-ish boundary after finding it,
        # stop scanning.
        if found_status:
            break

    print(
        "Error: Timed out waiting for 'crypto status' response from device.",
        file=sys.stderr,
    )
    sys.exit(1)


def encrypt_plaintext(ser: serial.Serial, plaintext: bytes) -> str:
    """
    Base64-encode plaintext, send 'crypto encrypt <base64>' to the device, and
    return the $enc:v... token.  Exits with code 1 on timeout or serial error.
    """
    b64 = base64.b64encode(plaintext).decode("ascii")
    send_command(ser, f"crypto encrypt {b64}")

    token = read_response(ser, ENC_TOKEN_PREFIX)
    if token is None:
        print(
            "Error: Timed out waiting for encrypted token from device.",
            file=sys.stderr,
        )
        sys.exit(1)

    return token


def read_plaintext(args: argparse.Namespace) -> bytes:
    """
    Resolve the plaintext bytes from --plaintext, --file, or stdin.
    Exits with code 1 on file errors.
    """
    if args.plaintext is not None and args.file is not None:
        print(
            "Error: --plaintext and --file are mutually exclusive.", file=sys.stderr
        )
        sys.exit(1)

    if args.plaintext is not None:
        return args.plaintext.encode("utf-8")

    if args.file is not None:
        try:
            with open(args.file, "rb") as fh:
                return fh.read()
        except OSError as exc:
            print(f"Error: Could not read file {args.file!r}: {exc}", file=sys.stderr)
            sys.exit(1)

    # Fall back to stdin
    if sys.stdin.isatty():
        print(
            "Reading plaintext from stdin (no --plaintext or --file supplied)...",
            file=sys.stderr,
        )
    return sys.stdin.buffer.read()


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Encrypt credentials via serial connection to an ESP32 device.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=__doc__,
    )
    parser.add_argument(
        "--port",
        required=True,
        help="Serial port, e.g. /dev/ttyUSB0",
    )
    parser.add_argument(
        "--baud",
        type=int,
        default=115200,
        help="Baud rate (default: 115200)",
    )
    parser.add_argument(
        "--plaintext",
        default=None,
        help="Plaintext string to encrypt",
    )
    parser.add_argument(
        "--file",
        default=None,
        metavar="PATH",
        help="Path to a file whose contents will be encrypted",
    )
    parser.add_argument(
        "--verify",
        action="store_true",
        help=(
            "Encrypt the same plaintext twice and print both tokens. "
            "The two ciphertexts must differ (proves salt randomness)."
        ),
    )
    return parser.parse_args()


def main() -> None:
    args = parse_args()
    plaintext = read_plaintext(args)

    ser = open_serial(args.port, args.baud)

    try:
        # Give the device a moment to settle after port open (some boards reset).
        time.sleep(0.5)

        # Step 1: verify crypto subsystem is ready.
        check_crypto_available(ser)

        if args.verify:
            token1 = encrypt_plaintext(ser, plaintext)
            token2 = encrypt_plaintext(ser, plaintext)

            print(token1)
            print(token2)

            if token1 == token2:
                print(
                    "Warning: Both tokens are identical — salt randomness may be broken!",
                    file=sys.stderr,
                )
                sys.exit(1)
            else:
                print(
                    "Verification passed: tokens differ (salt randomness confirmed).",
                    file=sys.stderr,
                )
        else:
            token = encrypt_plaintext(ser, plaintext)
            print(token)

    finally:
        ser.close()


if __name__ == "__main__":
    main()
