#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Minimal HTTP GET server with Authorization header validation.

Usage:
    python3 http_auth_server.py <port> <expected_auth> [response_body]
           [--certfile FILE --keyfile FILE [--cafile FILE]]

Returns 200 with response_body when the Authorization header matches
expected_auth, 401 otherwise.  Keeps running until killed.

Optional TLS support: pass --certfile and --keyfile to enable HTTPS.
Pass --cafile additionally to require client certificates (mTLS).
"""
import sys
import ssl
from http.server import HTTPServer, BaseHTTPRequestHandler


class AuthHandler(BaseHTTPRequestHandler):
    expected_auth = None
    response_body = b'{"value":0}'

    def do_GET(self):
        auth = self.headers.get('Authorization', '')
        if auth != self.expected_auth:
            self.send_response(401)
            self.send_header('Content-Type', 'text/plain')
            self.end_headers()
            self.wfile.write(b'Unauthorized\n')
            return

        body = self.response_body
        self.send_response(200)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, format, *args):
        pass  # suppress default stderr logging


def _get_opt(args, name):
    """Extract --name VALUE from argument list."""
    try:
        idx = args.index(name)
        return args[idx + 1]
    except (ValueError, IndexError):
        return None


def main():
    if len(sys.argv) < 3:
        print(f"Usage: {sys.argv[0]} <port> <expected_auth> [response_body] "
              f"[--certfile FILE --keyfile FILE [--cafile FILE]]",
              file=sys.stderr)
        sys.exit(1)

    port = int(sys.argv[1])
    AuthHandler.expected_auth = sys.argv[2]

    # Find positional response_body (3rd arg that doesn't start with --)
    if len(sys.argv) > 3 and not sys.argv[3].startswith('--'):
        AuthHandler.response_body = sys.argv[3].encode()

    certfile = _get_opt(sys.argv, '--certfile')
    keyfile = _get_opt(sys.argv, '--keyfile')
    cafile = _get_opt(sys.argv, '--cafile')

    server = HTTPServer(('0.0.0.0', port), AuthHandler)

    if certfile and keyfile:
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(certfile=certfile, keyfile=keyfile)
        if cafile:
            ctx.load_verify_locations(cafile)
            ctx.verify_mode = ssl.CERT_REQUIRED
        server.socket = ctx.wrap_socket(server.socket, server_side=True)
        print(f"Listening on port {port} (TLS, mTLS={cafile is not None})",
              flush=True)
    else:
        print(f"Listening on port {port}", flush=True)

    server.serve_forever()


if __name__ == '__main__':
    main()
