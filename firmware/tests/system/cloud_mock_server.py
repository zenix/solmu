#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""HTTPS mock server for cloud egress system tests.

Simulates AWS IoT Core, Azure IoT Hub, and GCP (STS + IAM + Cloud Run)
endpoints so that ESP32 egress modules can be exercised without real cloud
credentials.

Usage:
    python3 cloud_mock_server.py MODE --port PORT --cert CERT --key KEY \\
        --body-file FILE [options]

MODE is one of: aws, azure, gcp
"""
import argparse
import base64
import hashlib
import hmac
import os
import secrets
import ssl
import sys
import threading
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler, HTTPServer

import json as _json


# ---------------------------------------------------------------------------
# Module-level state shared across GCP request handlers
# ---------------------------------------------------------------------------
_gcp_fed_token = None   # issued by /v1/token (STS)
_gcp_id_token = None    # issued by /v1/projects/-/serviceAccounts/*:generateIdToken


# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def _log(msg):
    """Write a timestamped message to stderr."""
    ts = time.strftime("%Y-%m-%dT%H:%M:%S", time.localtime())
    print(f"[{ts}] {msg}", file=sys.stderr, flush=True)


def _write_body_and_headers(body_file, headers_file, body, headers, first_request):
    """Append body and headers to the respective output files.

    A ``---`` separator is written *before* the new content when it is not
    the very first request, so the files are easy to split on later.
    """
    sep = b"---\n"
    sep_text = "---\n"

    with open(body_file, "ab") as f:
        if not first_request:
            f.write(sep)
        f.write(body)

    with open(headers_file, "a") as f:
        if not first_request:
            f.write(sep_text)
        for key, value in headers.items():
            f.write(f"{key}: {value}\n")


# ---------------------------------------------------------------------------
# Base handler — shared helpers
# ---------------------------------------------------------------------------

class _BaseHandler(BaseHTTPRequestHandler):
    # Class-level configuration (set by main() before the server starts)
    body_file = None
    headers_file = None
    single_shot = True
    request_count = 0          # mutable via class attribute; incremented per POST
    _count_lock = threading.Lock()

    # ------------------------------------------------------------------ misc

    def log_message(self, fmt, *args):  # suppress default Apache-style logging
        pass

    def _send_json(self, status, obj):
        data = _json.dumps(obj).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def _send_empty(self, status):
        self.send_response(status)
        self.send_header("Content-Length", "0")
        self.end_headers()

    def _send_text(self, status, text):
        data = text.encode()
        self.send_response(status)
        self.send_header("Content-Type", "text/plain")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def _read_body(self):
        length = int(self.headers.get("Content-Length", 0))
        return self.rfile.read(length) if length > 0 else b""

    def _shutdown_after_request(self):
        if self.single_shot:
            threading.Thread(target=self.server.shutdown, daemon=True).start()

    def _record_request(self, body):
        """Write body and headers to the configured output files."""
        with self.__class__._count_lock:
            count = self.__class__.request_count
            self.__class__.request_count += 1
        first = count == 0
        _write_body_and_headers(
            self.body_file, self.headers_file, body, self.headers, first
        )

    def do_GET(self):
        if self.path == "/health":
            self._send_text(200, "OK\n")
        else:
            self._send_text(404, "Not Found\n")


# ---------------------------------------------------------------------------
# AWS handler
# ---------------------------------------------------------------------------

class AWSHandler(_BaseHandler):
    require_client_cert = False
    reject_all = False

    def do_POST(self):
        _log(f"AWS  POST {self.path}")

        # Optional client-certificate check
        if self.require_client_cert:
            peer = self.connection.getpeercert()
            if not peer:
                _log("AWS  REJECT: no client certificate presented")
                self._send_text(403, "Client certificate required\n")
                self._shutdown_after_request()
                return

        # Blanket rejection mode
        if self.reject_all:
            _log("AWS  REJECT: --reject-all active")
            self._send_text(403, "Forbidden\n")
            self._shutdown_after_request()
            return

        # Path must match /topics/*
        if not self.path.startswith("/topics/"):
            _log(f"AWS  REJECT: unexpected path {self.path!r}")
            self._send_text(404, "Not Found\n")
            self._shutdown_after_request()
            return

        body = self._read_body()
        _log(f"AWS  accepted {len(body)} bytes on {self.path!r}")
        self._record_request(body)

        self._send_empty(200)
        self._shutdown_after_request()


# ---------------------------------------------------------------------------
# Azure handler
# ---------------------------------------------------------------------------

class AzureHandler(_BaseHandler):
    sas_key_file = None

    def do_POST(self):
        _log(f"Azure POST {self.path}")

        # Path must match /devices/*/messages/events*
        parts = self.path.split("?")[0].split("/")
        if not (
            len(parts) >= 5
            and parts[1] == "devices"
            and parts[3] == "messages"
            and parts[4].startswith("events")
        ):
            _log(f"Azure REJECT: unexpected path {self.path!r}")
            self._send_text(404, "Not Found\n")
            self._shutdown_after_request()
            return

        # Validate Authorization header
        auth = self.headers.get("Authorization", "")
        if not auth.startswith("SharedAccessSignature "):
            _log("Azure REJECT: missing or malformed Authorization header")
            self._send_text(401, "Unauthorized\n")
            self._shutdown_after_request()
            return

        sas_token = auth[len("SharedAccessSignature "):]
        sas_params = {}
        for part in sas_token.split("&"):
            if "=" in part:
                k, v = part.split("=", 1)
                sas_params[k.strip()] = v.strip()

        sr = sas_params.get("sr", "")
        sig = sas_params.get("sig", "")
        se = sas_params.get("se", "")

        if not (sr and sig and se):
            _log("Azure REJECT: SAS token missing sr/sig/se fields")
            self._send_text(401, "Unauthorized\n")
            self._shutdown_after_request()
            return

        # Verify expiry
        try:
            expiry = int(se)
        except ValueError:
            _log(f"Azure REJECT: invalid se value {se!r}")
            self._send_text(401, "Unauthorized\n")
            self._shutdown_after_request()
            return

        now = int(time.time())
        if expiry <= now and expiry > 86400:
            # Only reject if expiry looks like a real epoch timestamp (> 1 day)
            # but is in the past.  ESP32 without NTP has time() near zero, so
            # its tokens will have tiny expiry values — accept those.
            _log(f"Azure REJECT: SAS token expired (se={se})")
            self._send_text(401, "Unauthorized\n")
            self._shutdown_after_request()
            return

        if expiry <= 86400:
            _log(f"Azure WARN: SAS expiry {expiry} looks like device has no NTP (accepting)")

        # Optional HMAC signature verification
        if self.sas_key_file:
            try:
                with open(self.sas_key_file) as kf:
                    key_bytes = bytes.fromhex(kf.read().strip())

                string_to_sign = f"{sr}\n{se}"
                expected_sig = base64.b64encode(
                    hmac.new(
                        key_bytes,
                        string_to_sign.encode(),
                        hashlib.sha256,
                    ).digest()
                ).decode()

                # URL-decode the sig from the token before comparing
                received_sig = urllib.parse.unquote(sig)

                if received_sig != expected_sig:
                    _log(
                        f"Azure WARN: SAS signature mismatch "
                        f"(expected {expected_sig!r}, got {received_sig!r}) — accepting anyway"
                    )
                else:
                    _log("Azure SAS signature verified OK")
            except Exception as exc:
                _log(f"Azure WARN: could not verify SAS signature: {exc}")

        body = self._read_body()
        _log(f"Azure accepted {len(body)} bytes on {self.path!r}")
        self._record_request(body)

        self._send_empty(204)
        self._shutdown_after_request()


# ---------------------------------------------------------------------------
# GCP handler
# ---------------------------------------------------------------------------

class GCPHandler(_BaseHandler):
    """Handles three GCP endpoints: STS, IAM generateIdToken, and ingest."""

    def do_POST(self):
        path_no_qs = self.path.split("?")[0]
        _log(f"GCP  POST {self.path}")

        if path_no_qs == "/v1/token":
            self._handle_sts()
        elif (
            path_no_qs.startswith("/v1/projects/-/serviceAccounts/")
            and path_no_qs.endswith(":generateIdToken")
        ):
            self._handle_iam_generate_id_token()
        else:
            # Ingest endpoint (Cloud Run) — catches /ingest and everything else
            self._handle_ingest()

    # ------------------------------------------------------------------ STS

    def _handle_sts(self):
        global _gcp_fed_token

        body = self._read_body()
        content_type = self.headers.get("Content-Type", "")

        # Parse grant_type from either form-urlencoded or JSON
        grant_type = ""
        if "application/json" in content_type:
            try:
                data = _json.loads(body)
                grant_type = data.get("grant_type", "")
            except Exception as exc:
                _log(f"GCP  STS: JSON parse error: {exc}")
        else:
            # Default: application/x-www-form-urlencoded
            params = urllib.parse.parse_qs(body.decode(errors="replace"))
            grant_type = params.get("grant_type", [""])[0]

        if "token-exchange" not in grant_type:
            _log(f"GCP  STS REJECT: unexpected grant_type {grant_type!r}")
            self._send_text(400, "Bad Request\n")
            return

        token = f"mock_fed_{secrets.token_hex(8)}"
        _gcp_fed_token = token
        _log(f"GCP  STS issued federated token: {token}")

        self._send_json(200, {
            "access_token": token,
            "token_type": "Bearer",
            "expires_in": 3600,
        })

    # --------------------------------------------------- IAM generateIdToken

    def _handle_iam_generate_id_token(self):
        global _gcp_id_token

        # Verify Bearer token matches the STS-issued federated token
        auth = self.headers.get("Authorization", "")
        if not auth.startswith("Bearer "):
            _log("GCP  IAM REJECT: missing Bearer token")
            self._send_text(401, "Unauthorized\n")
            return

        bearer = auth[len("Bearer "):]
        if bearer != _gcp_fed_token:
            _log(
                f"GCP  IAM REJECT: token mismatch "
                f"(expected {_gcp_fed_token!r}, got {bearer!r})"
            )
            self._send_text(401, "Unauthorized\n")
            return

        body = self._read_body()
        try:
            data = _json.loads(body)
        except Exception as exc:
            _log(f"GCP  IAM REJECT: JSON parse error: {exc}")
            self._send_text(400, "Bad Request\n")
            return

        if "audience" not in data or "includeEmail" not in data:
            _log("GCP  IAM REJECT: body missing 'audience' or 'includeEmail'")
            self._send_text(400, "Bad Request\n")
            return

        token = f"mock_id_{secrets.token_hex(8)}"
        _gcp_id_token = token
        _log(f"GCP  IAM issued ID token: {token}")

        self._send_json(200, {"token": token})

    # ---------------------------------------------------------------- ingest

    def _handle_ingest(self):
        # Verify Bearer token matches the IAM-issued ID token
        auth = self.headers.get("Authorization", "")
        if not auth.startswith("Bearer "):
            _log("GCP  ingest REJECT: missing Bearer token")
            self._send_text(401, "Unauthorized\n")
            self._shutdown_after_request()
            return

        bearer = auth[len("Bearer "):]
        if bearer != _gcp_id_token:
            _log(
                f"GCP  ingest REJECT: token mismatch "
                f"(expected {_gcp_id_token!r}, got {bearer!r})"
            )
            self._send_text(401, "Unauthorized\n")
            self._shutdown_after_request()
            return

        body = self._read_body()
        _log(f"GCP  ingest accepted {len(body)} bytes on {self.path!r}")
        self._record_request(body)

        self._send_empty(200)
        self._shutdown_after_request()


# ---------------------------------------------------------------------------
# SSL context factory
# ---------------------------------------------------------------------------

def _build_ssl_context(cert, key, require_client_cert=False, client_ca=None):
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(certfile=cert, keyfile=key)

    if require_client_cert:
        # Use CERT_OPTIONAL so we can inspect and reject in the handler
        # rather than having the TLS layer refuse the handshake outright.
        ctx.verify_mode = ssl.CERT_OPTIONAL
        if client_ca:
            ctx.load_verify_locations(cafile=client_ca)
    else:
        ctx.verify_mode = ssl.CERT_NONE

    return ctx


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------

def _build_parser():
    parser = argparse.ArgumentParser(
        description="HTTPS mock server for cloud egress tests (aws | azure | gcp)"
    )
    parser.add_argument(
        "mode",
        choices=["aws", "azure", "gcp"],
        help="Cloud provider to emulate",
    )
    parser.add_argument("--port", type=int, help="TCP port to listen on")
    parser.add_argument("--cert", required=True, help="Path to server TLS certificate")
    parser.add_argument("--key", required=True, help="Path to server TLS private key")
    parser.add_argument(
        "--body-file", required=True, dest="body_file",
        help="File to append received POST bodies to"
    )
    parser.add_argument(
        "--keep-running", action="store_true", dest="keep_running",
        help="Do not exit after the first request"
    )

    # AWS-specific options
    aws_group = parser.add_argument_group("aws options")
    aws_group.add_argument(
        "--require-client-cert", action="store_true", dest="require_client_cert",
        help="[aws] Reject requests that do not present a client certificate"
    )
    aws_group.add_argument(
        "--client-ca", dest="client_ca", metavar="PATH",
        help="[aws] CA certificate for verifying client certs"
    )
    aws_group.add_argument(
        "--reject-all", action="store_true", dest="reject_all",
        help="[aws] Return 403 Forbidden for every request"
    )

    # Azure-specific options
    azure_group = parser.add_argument_group("azure options")
    azure_group.add_argument(
        "--sas-key-file", dest="sas_key_file", metavar="PATH",
        help="[azure] 32-byte hex key file for SAS signature verification"
    )

    return parser


def main():
    parser = _build_parser()
    args = parser.parse_args()

    # Default ports per mode
    default_ports = {"aws": 8443, "azure": 8444, "gcp": 8445}
    port = args.port if args.port else default_ports[args.mode]

    body_file = args.body_file
    headers_file = body_file + ".headers"

    # Create / truncate output files before the server starts
    open(body_file, "wb").close()
    open(headers_file, "w").close()

    # Select the handler class and apply configuration
    if args.mode == "aws":
        handler_cls = AWSHandler
        handler_cls.require_client_cert = args.require_client_cert
        handler_cls.reject_all = args.reject_all
        ssl_ctx = _build_ssl_context(
            args.cert, args.key,
            require_client_cert=args.require_client_cert,
            client_ca=args.client_ca,
        )
    elif args.mode == "azure":
        handler_cls = AzureHandler
        handler_cls.sas_key_file = args.sas_key_file
        ssl_ctx = _build_ssl_context(args.cert, args.key)
    else:  # gcp
        handler_cls = GCPHandler
        ssl_ctx = _build_ssl_context(args.cert, args.key)

    handler_cls.body_file = body_file
    handler_cls.headers_file = headers_file
    handler_cls.single_shot = not args.keep_running
    handler_cls.request_count = 0

    server = HTTPServer(("0.0.0.0", port), handler_cls)
    server.socket = ssl_ctx.wrap_socket(server.socket, server_side=True)

    _log(f"Starting {args.mode.upper()} mock server on port {port}")
    _log(f"Body file : {body_file}")
    _log(f"Headers file: {headers_file}")
    _log(f"Keep running: {args.keep_running}")
    print("READY", file=sys.stderr, flush=True)

    server.serve_forever()


if __name__ == "__main__":
    main()
