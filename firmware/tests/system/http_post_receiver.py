#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Minimal HTTP POST receiver for IoT gateway system tests.

Usage:
    python3 http_post_receiver.py <port> <body_file> [--keep-running]
           [--certfile FILE --keyfile FILE [--cafile FILE]]

Listens for HTTP POST requests, writes the body to <body_file> and
request headers to <body_file>.headers.  Exits after one request
unless --keep-running is passed.

Optional TLS support: pass --certfile and --keyfile to enable HTTPS.
Pass --cafile additionally to require client certificates (mTLS).
"""
import sys
import os
import ssl
import threading
from http.server import HTTPServer, BaseHTTPRequestHandler


class PostHandler(BaseHTTPRequestHandler):
    body_file = None
    headers_file = None
    single_shot = True

    def do_POST(self):
        content_length = int(self.headers.get('Content-Length', 0))
        body = self.rfile.read(content_length) if content_length > 0 else b''

        with open(self.body_file, 'ab') as f:
            f.write(body)

        with open(self.headers_file, 'a') as f:
            for key, value in self.headers.items():
                f.write(f"{key}: {value}\n")
            f.write("---\n")

        resp = b'OK\n'
        self.send_response(200)
        self.send_header('Content-Type', 'text/plain')
        self.send_header('Content-Length', str(len(resp)))
        self.end_headers()
        self.wfile.write(resp)

        if self.single_shot:
            threading.Thread(target=self.server.shutdown).start()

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
        print(f"Usage: {sys.argv[0]} <port> <body_file> [--keep-running]"
              f" [--certfile FILE --keyfile FILE [--cafile FILE]]",
              file=sys.stderr)
        sys.exit(1)

    port = int(sys.argv[1])
    body_file = sys.argv[2]
    keep_running = '--keep-running' in sys.argv

    PostHandler.body_file = body_file
    PostHandler.headers_file = body_file + '.headers'
    PostHandler.single_shot = not keep_running

    # Create / truncate output files
    open(body_file, 'wb').close()
    open(body_file + '.headers', 'w').close()

    certfile = _get_opt(sys.argv, '--certfile')
    keyfile = _get_opt(sys.argv, '--keyfile')
    cafile = _get_opt(sys.argv, '--cafile')

    server = HTTPServer(('0.0.0.0', port), PostHandler)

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
