#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
mtconnect_mock_agent.py — Mock MTConnect agent for system tests.

Serves MTConnect XML responses for /current and /sample endpoints.

Usage:
    python3 mtconnect_mock_agent.py <port> [--auth HEADER]

    --auth HEADER   Require this Authorization header value on all requests.
"""

import argparse
import json
import sys
import threading
import time
from http.server import HTTPServer, BaseHTTPRequestHandler

# Shared state for sample mode sequence tracking
_lock = threading.Lock()
_sequence = 40  # starts at 40 so nextSequence = 41 on first /current


def make_current_xml(next_seq=None):
    """Generate a /current response with a single SpindleSpeed data item."""
    seq = next_seq if next_seq is not None else 42
    return f"""\
<?xml version="1.0" encoding="UTF-8"?>
<MTConnectStreams>
<Header nextSequence="{seq}" firstSequence="1" lastSequence="{seq - 1}"/>
<Streams>
<DeviceStream name="MockDevice" uuid="mock-uuid-001">
<ComponentStream name="Rotary" component="Rotary" componentId="r1">
<Samples>
<SpindleSpeed dataItemId="ss1" timestamp="2024-01-01T00:00:00Z" subType="ACTUAL">12000</SpindleSpeed>
</Samples>
</ComponentStream>
<ComponentStream name="Linear" component="Linear" componentId="x1">
<Events>
<Execution dataItemId="e1" timestamp="2024-01-01T00:00:00Z">ACTIVE</Execution>
</Events>
</ComponentStream>
</DeviceStream>
</Streams>
</MTConnectStreams>"""


def make_sample_xml(from_seq, count):
    """Generate a /sample response with sequence-numbered items."""
    global _sequence
    with _lock:
        # Produce items starting at from_seq
        items = []
        seq = from_seq
        for i in range(min(count, 5)):  # cap at 5 items per response
            items.append(
                f'<SpindleSpeed dataItemId="ss1" timestamp="2024-01-01T00:00:{seq:02d}Z" '
                f'subType="ACTUAL" sequence="{seq}">{10000 + seq * 10}</SpindleSpeed>'
            )
            seq += 1
        _sequence = seq
        next_seq = seq

    samples = "\n".join(items)
    return f"""\
<?xml version="1.0" encoding="UTF-8"?>
<MTConnectStreams>
<Header nextSequence="{next_seq}" firstSequence="1" lastSequence="{next_seq - 1}"/>
<Streams>
<DeviceStream name="MockDevice" uuid="mock-uuid-001">
<ComponentStream name="Rotary" component="Rotary" componentId="r1">
<Samples>
{samples}
</Samples>
</ComponentStream>
</DeviceStream>
</Streams>
</MTConnectStreams>"""


class MTConnectHandler(BaseHTTPRequestHandler):
    auth_header = None
    stats_file = None
    _stats_lock = threading.Lock()
    _request_seq = 0

    def log_message(self, fmt, *args):
        # Suppress default logging
        pass

    def _write_stats(self, path, items_served):
        if not self.stats_file:
            return
        with MTConnectHandler._stats_lock:
            seq = MTConnectHandler._request_seq
            MTConnectHandler._request_seq += 1
        record = {
            "wall_ts": time.time(),
            "request_seq": seq,
            "path": path,
            "items_served": items_served,
        }
        try:
            with open(self.stats_file, "a") as f:
                f.write(json.dumps(record) + "\n")
        except OSError:
            pass

    def do_GET(self):
        # Check auth if required
        if self.auth_header:
            got = self.headers.get("Authorization", "")
            if got != self.auth_header:
                self.send_error(401, "Unauthorized")
                return

        if self.path == "/current" or self.path.startswith("/current?"):
            body = make_current_xml().encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "application/xml")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            self._write_stats("/current", 2)  # 2 data items: SpindleSpeed + Execution

        elif self.path.startswith("/sample"):
            # Parse from= and count= query params
            from_seq = 0
            count = 100
            if "?" in self.path:
                params = self.path.split("?", 1)[1]
                for p in params.split("&"):
                    if p.startswith("from="):
                        try:
                            from_seq = int(p.split("=", 1)[1])
                        except ValueError:
                            pass
                    elif p.startswith("count="):
                        try:
                            count = int(p.split("=", 1)[1])
                        except ValueError:
                            pass

            body = make_sample_xml(from_seq, count).encode("utf-8")
            items = min(count, 5)  # make_sample_xml caps at 5
            self.send_response(200)
            self.send_header("Content-Type", "application/xml")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            self._write_stats("/sample", items)

        else:
            self.send_error(404, "Not Found")


def main():
    parser = argparse.ArgumentParser(description="Mock MTConnect Agent")
    parser.add_argument("port", type=int, help="Listen port")
    parser.add_argument("--auth", default=None, help="Required Authorization header value")
    parser.add_argument("--stats-file", default=None,
                        help="JSONL file for per-request stats logging (load tests)")
    args = parser.parse_args()

    MTConnectHandler.auth_header = args.auth
    MTConnectHandler.stats_file = args.stats_file

    server = HTTPServer(("0.0.0.0", args.port), MTConnectHandler)
    print(f"MTConnect mock agent listening on port {args.port}", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    server.server_close()


if __name__ == "__main__":
    main()
