#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""HTML report generator for IoT Gateway system tests.

Produces a self-contained HTML report from system test results.json.

Usage:
    python3 html_report_generator.py --results .systest_tmp/results.json
    python3 html_report_generator.py --results .systest_tmp/results.json -o report.html
"""

import argparse
import json
import os
import sys
from datetime import datetime
from html import escape

# ---------------------------------------------------------------------------
# Test metadata
# ---------------------------------------------------------------------------

TEST_INFO = {
    "ST001": {
        "name": "MQTT Passthrough",
        "desc": "mqtt_sub \u2192 (no stages) \u2192 mqtt_pub",
        "category": "Passthrough",
        "modes": ["flash"],
        "config": "ST001_passthrough.json",
    },
    "ST002": {
        "name": "Range Filter (Pass)",
        "desc": "mqtt_sub \u2192 range_check(0\u2013100) \u2192 mqtt_pub [in-range passes]",
        "category": "Filter",
        "modes": ["flash"],
        "config": "ST002_range_filter.json",
    },
    "ST003": {
        "name": "Range Filter (Block)",
        "desc": "mqtt_sub \u2192 range_check(0\u2013100) \u2192 mqtt_pub [out-of-range blocked]",
        "category": "Filter",
        "modes": ["flash"],
        "config": "ST002_range_filter.json",
        "notes": "Reuses ST002 config; verifies DLQ on out-of-range value",
    },
    "ST004": {
        "name": "Deduplicate",
        "desc": "mqtt_sub \u2192 deduplicate(window_ms=5000) \u2192 mqtt_pub",
        "category": "Filter",
        "modes": ["flash"],
        "config": "ST004_deduplicate.json",
    },
    "ST005": {
        "name": "Rate Limit",
        "desc": "mqtt_sub \u2192 rate_limit(max_tokens=3, refill_ms=30000) \u2192 mqtt_pub",
        "category": "Filter",
        "modes": ["flash"],
        "config": "ST005_rate_limit.json",
        "notes": "Publishes 5 messages; first 3 pass, last 2 go to DLQ",
    },
    "ST006": {
        "name": "Topic Match",
        "desc": "mqtt_sub(+) \u2192 topic_match(pattern) \u2192 mqtt_pub",
        "category": "Filter",
        "modes": ["flash"],
        "config": "ST006_topic_match.json",
    },
    "ST007": {
        "name": "Change Detect",
        "desc": "mqtt_sub \u2192 change_detect(field=value, delta=5.0) \u2192 mqtt_pub",
        "category": "Filter",
        "modes": ["flash"],
        "config": "ST007_change_detect.json",
    },
    "ST008": {
        "name": "Device Filter",
        "desc": "mqtt_sub(device_auth) \u2192 device_filter(whitelist) \u2192 mqtt_pub",
        "category": "Filter",
        "modes": ["flash"],
        "config": "ST008_device_filter.json",
    },
    "ST009": {
        "name": "JSON Map",
        "desc": "mqtt_sub \u2192 json_map(value\u2192reading, drop raw) \u2192 mqtt_pub",
        "category": "Transform",
        "modes": ["flash"],
        "config": "ST009_json_map.json",
    },
    "ST010": {
        "name": "Unit Convert",
        "desc": "mqtt_sub \u2192 unit_convert(celsius\u2192fahrenheit: y=1.8x+32) \u2192 mqtt_pub",
        "category": "Transform",
        "modes": ["flash"],
        "config": "ST010_unit_convert.json",
    },
    "ST011": {
        "name": "Aggregate",
        "desc": "mqtt_sub \u2192 aggregate(field=value, window_count=3) \u2192 mqtt_pub",
        "category": "Transform",
        "modes": ["flash"],
        "config": "ST011_aggregate.json",
    },
    "ST012": {
        "name": "Enrich Metadata",
        "desc": "mqtt_sub \u2192 enrich_metadata(timestamp, topic) \u2192 mqtt_pub",
        "category": "Transform",
        "modes": ["flash"],
        "config": "ST012_enrich_metadata.json",
    },
    "ST013": {
        "name": "Protobuf Roundtrip",
        "desc": "mqtt_sub \u2192 nanopb_encode \u2192 nanopb_decode \u2192 mqtt_pub",
        "category": "Transform",
        "modes": ["flash"],
        "config": "ST013_proto_roundtrip.json",
        "notes": "Skips if nanopb modules not compiled",
    },
    "ST014": {
        "name": "Multi-Stage Pipeline",
        "desc": "range_check(0\u2013200) \u2192 unit_convert(\u00d70.5) \u2192 json_map(half\u2192reading)",
        "category": "Transform",
        "modes": ["flash"],
        "config": "ST014_multi_stage.json",
    },
    "ST015": {
        "name": "Multi Pipeline",
        "desc": "Two concurrent pipelines receiving and forwarding independently",
        "category": "Transform",
        "modes": ["flash"],
        "config": "ST015_multi_pipeline.json",
    },
    "ST016": {
        "name": "HTTP Listen Ingress",
        "desc": "http_listen(port=8080, path=/data) \u2192 mqtt_pub",
        "category": "Ingress",
        "modes": ["flash"],
        "config": "ST016_http_listen.json",
    },
    "ST017": {
        "name": "TCP Listen Ingress",
        "desc": "tcp_listen(port=9000) \u2192 mqtt_pub",
        "category": "Ingress",
        "modes": ["flash"],
        "config": "ST017_tcp_listen.json",
    },
    "ST018": {
        "name": "HTTP Pull Ingress",
        "desc": "http_pull(url, interval_ms=2000) \u2192 mqtt_pub",
        "category": "Ingress",
        "modes": ["flash"],
        "config": "ST018_http_pull.json",
    },
    "ST019": {
        "name": "TCP Send Egress",
        "desc": "mqtt_sub \u2192 tcp_send(host, port=9001)",
        "category": "Egress",
        "modes": ["flash"],
        "config": "ST019_tcp_send.json",
    },
    "ST020": {
        "name": "TinyML Inference",
        "desc": "mqtt_sub \u2192 tinyml_inference(model partition) \u2192 mqtt_pub",
        "category": "ML/OTA",
        "modes": ["flash"],
        "config": "ST020_tinyml_inference.json",
        "notes": "Requires tflite_model.bin partition image",
    },
    "ST021": {
        "name": "MQTT Listen (Embedded Broker)",
        "desc": "mqtt_listen(port=1883) \u2192 mqtt_pub [real device only]",
        "category": "Ingress",
        "modes": ["flash"],
        "config": "ST021_mqtt_listen.json",
    },
    "ST022": {
        "name": "Config OTA Hot-Reload",
        "desc": "Passthrough \u2192 unit_convert via MQTT config/update",
        "category": "ML/OTA",
        "modes": ["flash"],
        "config": "ST022_ota_config.json",
    },
    "ST023": {
        "name": "Model OTA Update",
        "desc": "Chunked TFLite model update via MQTT model/chunk",
        "category": "ML/OTA",
        "modes": ["flash"],
        "config": "ST023_ota_model.json",
        "notes": "Requires minimal_identity.tflite + tflite_model.bin",
    },
    "ST024": {
        "name": "HTTP Auth Bearer",
        "desc": "http_listen(device_auth) Bearer token: valid \u2192 200",
        "category": "Auth",
        "modes": ["flash"],
        "config": "ST024_http_auth_bearer.json",
    },
    "ST025": {
        "name": "HTTP Auth Basic",
        "desc": "http_listen(device_auth) Basic auth: valid \u2192 200",
        "category": "Auth",
        "modes": ["flash"],
        "config": "ST025_http_auth_basic.json",
    },
    "ST026": {
        "name": "HTTP Auth X-Token",
        "desc": "http_listen(device_auth) X-Device-Id + X-Device-Token: valid \u2192 200",
        "category": "Auth",
        "modes": ["flash"],
        "config": "ST026_http_auth_xtoken.json",
    },
    "ST027": {
        "name": "HTTP Auth Reject",
        "desc": "http_listen(device_auth): wrong credential \u2192 401, unknown device \u2192 403",
        "category": "Auth",
        "modes": ["flash"],
        "config": "ST027_http_auth_reject.json",
    },
    "ST028": {
        "name": "HTTP Auth No Headers",
        "desc": "http_listen(device_auth): no auth headers / partial \u2192 403",
        "category": "Auth",
        "modes": ["flash"],
        "config": "ST028_http_auth_noheaders.json",
    },
    "ST029": {
        "name": "TCP Auth Valid",
        "desc": "tcp_listen(device_auth): valid JSON auth frame + data \u2192 egress",
        "category": "Auth",
        "modes": ["flash"],
        "config": "ST029_tcp_auth_valid.json",
    },
    "ST030": {
        "name": "TCP Auth Reject",
        "desc": "tcp_listen(device_auth): invalid auth \u2192 connection closed",
        "category": "Auth",
        "modes": ["flash"],
        "config": "ST030_tcp_auth_reject.json",
    },
    "ST031": {
        "name": "MQTT Auth",
        "desc": "mqtt_listen(port=1884, device_auth): username/password auth",
        "category": "Auth",
        "modes": ["flash"],
        "config": "ST031_mqtt_auth.json",
    },
    "ST032": {
        "name": "HTTP Auth HMAC",
        "desc": "http_listen(device_auth): HMAC-SHA256-signed request \u2192 200",
        "category": "Auth",
        "modes": ["flash"],
        "config": "ST032_http_auth_hmac.json",
    },
    "ST033": {
        "name": "TCP Auth HMAC",
        "desc": "tcp_listen(device_auth): HMAC-signed auth frame + data \u2192 egress",
        "category": "Auth",
        "modes": ["flash"],
        "config": "ST033_tcp_auth_hmac.json",
    },
    "ST034": {
        "name": "MQTT Enhanced Auth",
        "desc": "mqtt_listen(1884) MQTT 5.0 Enhanced Auth (HMAC-SHA256 challenge)",
        "category": "Auth",
        "modes": ["flash"],
        "config": "ST034_mqtt_auth_enhanced.json",
    },
    "ST035": {
        "name": "MQTT Pub Egress",
        "desc": "mqtt_sub \u2192 mqtt_pub egress (standalone validation)",
        "category": "Egress",
        "modes": ["flash"],
        "config": "ST035_mqtt_pub_egress.json",
    },
    "ST036": {
        "name": "HTTP Send Egress",
        "desc": "mqtt_sub \u2192 http_send egress (HTTP POST to host receiver)",
        "category": "Egress",
        "modes": ["flash"],
        "config": "ST036_http_send_egress.json",
    },
    "ST037": {
        "name": "HTTPS Post Egress",
        "desc": "mqtt_sub \u2192 https_post egress (with auth_header)",
        "category": "Egress",
        "modes": ["flash"],
        "config": "ST037_https_post_egress.json",
    },
    "ST038": {
        "name": "MQTT Pub Signed",
        "desc": "mqtt_sub \u2192 sign_payload(ECDSA P-256) \u2192 mqtt_pub",
        "category": "Egress",
        "modes": ["flash"],
        "config": "ST038_mqtt_pub_signed.json",
        "notes": "Requires ATECC608B hardware",
    },
    "ST039": {
        "name": "HTTP Send Signed",
        "desc": "mqtt_sub \u2192 sign_payload(ECDSA) \u2192 http_send",
        "category": "Egress",
        "modes": ["flash"],
        "config": "ST039_http_send_signed.json",
        "notes": "Requires ATECC608B hardware",
    },
    "ST040": {
        "name": "HTTPS Post Signed",
        "desc": "mqtt_sub \u2192 sign_payload(ECDSA) \u2192 https_post",
        "category": "Egress",
        "modes": ["flash"],
        "config": "ST040_https_post_signed.json",
        "notes": "Requires ATECC608B hardware",
    },
    "ST041": {
        "name": "TCP Send Signed",
        "desc": "mqtt_sub \u2192 sign_payload(ECDSA) \u2192 tcp_send",
        "category": "Egress",
        "modes": ["flash"],
        "config": "ST041_tcp_send_signed.json",
        "notes": "Requires ATECC608B hardware",
    },
    "ST042": {
        "name": "AWS IoT Egress",
        "desc": "mqtt_sub \u2192 aws_iot egress (HTTPS POST to mock, no mTLS)",
        "category": "Cloud",
        "modes": ["flash"],
        "config": "ST042_aws_iot_egress.json",
    },
    "ST043": {
        "name": "AWS IoT mTLS",
        "desc": "mqtt_sub \u2192 aws_iot egress with mTLS (ATECC opaque signing)",
        "category": "Cloud",
        "modes": ["flash"],
        "config": "ST043_aws_iot_mtls.json",
        "notes": "Requires ATECC608B for mTLS client cert",
    },
    "ST044": {
        "name": "Azure IoT Egress",
        "desc": "mqtt_sub \u2192 azure_iot egress (SAS token via ATECC slot 1)",
        "category": "Cloud",
        "modes": ["flash"],
        "config": "ST044_azure_iot_egress.json",
    },
    "ST045": {
        "name": "GCP WIF Egress",
        "desc": "mqtt_sub \u2192 gcp_wif egress (3-leg WIF token exchange, config PEM)",
        "category": "Cloud",
        "modes": ["flash"],
        "config": "ST045_gcp_wif_egress.json",
    },
    "ST046": {
        "name": "GCP WIF ATECC",
        "desc": "mqtt_sub \u2192 gcp_wif egress with ATECC slot 8 cert (3-leg WIF)",
        "category": "Cloud",
        "modes": ["flash"],
        "config": "ST046_gcp_wif_atecc.json",
        "notes": "Requires ATECC608B hardware",
    },
    "ST047": {
        "name": "AWS IoT Reject (DLQ)",
        "desc": "mqtt_sub \u2192 aws_iot egress error path (HTTP 403 \u2192 DLQ)",
        "category": "Cloud",
        "modes": ["flash"],
        "config": "ST047_aws_iot_reject.json",
        "notes": "Verifies DLQ handling on cloud egress failure",
    },
    "ST048": {
        "name": "HTTP Auth ATECC Slot",
        "desc": "http_listen(atecc_slot=4): HMAC-signed request via ATECC hardware slot",
        "category": "Auth",
        "modes": ["flash"],
        "config": "ST048_http_auth_atecc_slot.json",
        "notes": "Requires ATECC608B hardware",
    },
}

CATEGORY_ORDER = [
    "Passthrough", "Filter", "Transform", "Ingress",
    "Egress", "ML/OTA", "Auth", "Cloud",
]

CATEGORY_COLORS = {
    "Passthrough": "#3b82f6",
    "Filter": "#8b5cf6",
    "Transform": "#f59e0b",
    "Ingress": "#06b6d4",
    "Egress": "#10b981",
    "ML/OTA": "#ec4899",
    "Auth": "#f97316",
    "Cloud": "#6366f1",
}

MODE_COLORS = {
    "flash": "#f97316",
}

# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def fmt_duration(seconds):
    if seconds is None or seconds == 0:
        return "0s"
    m, s = divmod(int(seconds), 60)
    h, m = divmod(m, 60)
    if h:
        return f"{h}h {m}m {s}s"
    if m:
        return f"{m}m {s}s"
    return f"{s}s"


def pass_fail_badge(status):
    if status == "PASS":
        return '<span class="badge badge-pass">PASS</span>'
    if status == "FAIL":
        return '<span class="badge badge-fail">FAIL</span>'
    return '<span class="badge badge-skip">SKIP</span>'


def mode_badge(mode):
    color = MODE_COLORS.get(mode, "#6b7280")
    return f'<span class="badge" style="background:{color};color:white">{escape(mode)}</span>'


def mode_dots(modes, run_mode=None):
    """Render mode support dots for a test."""
    html = ""
    for m in ["flash"]:
        active = m in modes
        cls = "mode-active" if active else "mode-inactive"
        current = " mode-current" if m == run_mode else ""
        html += f'<span class="mode-dot {cls}{current}">{m}</span>'
    return html


# ---------------------------------------------------------------------------
# CSS
# ---------------------------------------------------------------------------

CSS = """
:root {
    --bg: #f8fafc;
    --card-bg: #ffffff;
    --border: #e2e8f0;
    --text: #1e293b;
    --text-muted: #64748b;
    --header-bg: #0f172a;
    --header-text: #f1f5f9;
    --ok: #16a34a;
    --ok-bg: #dcfce7;
    --warn: #d97706;
    --warn-bg: #fef3c7;
    --bad: #dc2626;
    --bad-bg: #fee2e2;
}
* { box-sizing: border-box; margin: 0; padding: 0; }
body {
    font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif;
    background: var(--bg);
    color: var(--text);
    line-height: 1.5;
}
.header {
    background: var(--header-bg);
    color: var(--header-text);
    padding: 24px 32px;
}
.header h1 { font-size: 22px; font-weight: 600; }
.header .subtitle {
    color: var(--text-muted);
    font-size: 14px;
    margin-top: 4px;
    display: flex;
    align-items: center;
    gap: 12px;
}
.container { max-width: 1400px; margin: 0 auto; padding: 24px 32px; }

/* Summary bar */
.summary {
    display: flex;
    gap: 16px;
    align-items: center;
    margin-bottom: 24px;
    padding: 16px 20px;
    background: var(--card-bg);
    border: 1px solid var(--border);
    border-radius: 8px;
}
.summary-count {
    font-size: 28px;
    font-weight: 700;
    padding: 0 12px;
}
.summary-count.pass { color: var(--ok); }
.summary-count.fail { color: var(--bad); }
.summary-count.skip { color: var(--warn); }
.summary-label { font-size: 13px; color: var(--text-muted); text-transform: uppercase; }

/* Badges */
.badge {
    display: inline-block;
    padding: 2px 10px;
    border-radius: 4px;
    font-size: 12px;
    font-weight: 600;
    text-transform: uppercase;
}
.badge-pass { background: var(--ok-bg); color: var(--ok); }
.badge-fail { background: var(--bad-bg); color: var(--bad); }
.badge-skip { background: var(--warn-bg); color: var(--warn); }
.badge-category {
    padding: 2px 8px;
    border-radius: 4px;
    font-size: 11px;
    font-weight: 600;
    color: white;
}

/* Filter bar */
.filter-bar {
    display: flex;
    flex-wrap: wrap;
    gap: 8px;
    align-items: center;
    margin-bottom: 20px;
}
.filter-bar .filter-label {
    font-size: 13px;
    font-weight: 600;
    color: var(--text-muted);
    text-transform: uppercase;
    margin-right: 4px;
}
.filter-bar button {
    cursor: pointer;
    border: 2px solid transparent;
    padding: 3px 10px;
    border-radius: 4px;
    font-size: 12px;
    font-weight: 600;
    color: white;
    opacity: 1;
    transition: opacity 0.2s;
}
.filter-bar button.inactive { opacity: 0.3; }
.filter-bar .sep {
    width: 1px;
    height: 24px;
    background: var(--border);
    margin: 0 4px;
}

/* Comparison table */
.comp-table {
    width: 100%;
    border-collapse: collapse;
    font-size: 13px;
    margin-bottom: 32px;
    background: var(--card-bg);
    border: 1px solid var(--border);
    border-radius: 8px;
    overflow: hidden;
}
.comp-table th {
    background: #f1f5f9;
    padding: 10px 12px;
    text-align: left;
    font-weight: 600;
    font-size: 12px;
    text-transform: uppercase;
    color: var(--text-muted);
    border-bottom: 2px solid var(--border);
    position: sticky;
    top: 0;
    cursor: pointer;
    user-select: none;
    white-space: nowrap;
}
.comp-table th:hover { background: #e2e8f0; }
.comp-table td {
    padding: 8px 12px;
    border-bottom: 1px solid var(--border);
}
.comp-table tr:last-child td { border-bottom: none; }
.comp-table tr:hover td { background: #f8fafc; }
.comp-table .num { text-align: right; font-variant-numeric: tabular-nums; }
.comp-table .reason-cell {
    max-width: 300px;
    white-space: normal;
    font-size: 12px;
    color: var(--text-muted);
}

/* Details */
details {
    margin-bottom: 12px;
    background: var(--card-bg);
    border: 1px solid var(--border);
    border-radius: 8px;
    overflow: hidden;
}
details[open] { margin-bottom: 16px; }
summary {
    padding: 14px 20px;
    cursor: pointer;
    font-weight: 600;
    font-size: 15px;
    display: flex;
    align-items: center;
    gap: 12px;
    user-select: none;
}
summary:hover { background: #f8fafc; }
summary .test-id { font-family: monospace; min-width: 50px; }
summary .test-name { flex: 1; }
summary .duration {
    margin-left: auto;
    color: var(--text-muted);
    font-size: 13px;
    font-weight: 400;
}
.detail-body { padding: 0 20px 20px 20px; }
.detail-desc {
    color: var(--text-muted);
    font-size: 14px;
    margin-bottom: 12px;
    font-family: monospace;
}
.detail-notes {
    background: var(--warn-bg);
    color: var(--warn);
    padding: 8px 12px;
    border-radius: 4px;
    font-size: 13px;
    margin-bottom: 12px;
}
.fail-reason {
    background: var(--bad-bg);
    color: var(--bad);
    padding: 8px 12px;
    border-radius: 4px;
    font-size: 13px;
    margin-bottom: 12px;
}
.config-ref {
    font-size: 12px;
    color: var(--text-muted);
    font-family: monospace;
    margin: 4px 0;
}

/* Mode dots */
.mode-support { display: flex; gap: 8px; margin: 8px 0; }
.mode-dot {
    padding: 2px 8px;
    border-radius: 4px;
    font-size: 11px;
    font-weight: 600;
}
.mode-dot.mode-active { background: var(--ok-bg); color: var(--ok); }
.mode-dot.mode-inactive { background: #f1f5f9; color: #cbd5e1; text-decoration: line-through; }
.mode-dot.mode-current { border: 2px solid var(--ok); }

/* Category section headers */
.category-header {
    display: flex;
    align-items: center;
    gap: 12px;
    margin: 24px 0 12px 0;
}
.category-header h3 { font-size: 16px; font-weight: 600; }
.category-header .cat-count { font-size: 13px; color: var(--text-muted); }

/* Mode matrix */
.mode-matrix {
    width: 100%;
    border-collapse: collapse;
    font-size: 12px;
    margin-top: 8px;
}
.mode-matrix th {
    padding: 6px 10px;
    text-align: center;
    font-weight: 600;
    background: #f1f5f9;
    border-bottom: 2px solid var(--border);
}
.mode-matrix th:first-child { text-align: left; }
.mode-matrix td {
    padding: 4px 10px;
    text-align: center;
    border-bottom: 1px solid var(--border);
}
.mode-matrix td:first-child { text-align: left; font-family: monospace; font-weight: 600; }
.mode-matrix tr:hover td { background: #f8fafc; }

.footer {
    text-align: center;
    padding: 24px;
    color: var(--text-muted);
    font-size: 12px;
}
"""

SORT_JS = """
<script>
document.querySelectorAll('.comp-table th[data-sort]').forEach(th => {
    th.addEventListener('click', () => {
        const table = th.closest('table');
        const tbody = table.querySelector('tbody');
        const rows = Array.from(tbody.querySelectorAll('tr'));
        const idx = th.cellIndex;
        const type = th.dataset.sort;
        const asc = th.dataset.dir !== 'asc';
        th.dataset.dir = asc ? 'asc' : 'desc';
        table.querySelectorAll('th').forEach(h => { if (h !== th) delete h.dataset.dir; });
        rows.sort((a, b) => {
            let va = a.cells[idx].textContent.trim();
            let vb = b.cells[idx].textContent.trim();
            if (type === 'num') {
                va = va === 'N/A' ? -Infinity : parseFloat(va.replace(/[^0-9.\\-]/g, '') || '-Infinity');
                vb = vb === 'N/A' ? -Infinity : parseFloat(vb.replace(/[^0-9.\\-]/g, '') || '-Infinity');
            }
            if (va < vb) return asc ? -1 : 1;
            if (va > vb) return asc ? 1 : -1;
            return 0;
        });
        rows.forEach(r => tbody.appendChild(r));
    });
});
</script>
"""

FILTER_JS = """
<script>
document.querySelectorAll('.filter-bar button[data-filter]').forEach(btn => {
    btn.addEventListener('click', () => {
        const filter = btn.dataset.filter;
        if (filter === 'all') {
            document.querySelectorAll('.filter-bar button[data-filter]').forEach(b => {
                b.classList.remove('inactive');
            });
            document.querySelectorAll('tr[data-category]').forEach(el => el.style.display = '');
            document.querySelectorAll('details[data-category]').forEach(el => el.style.display = '');
            document.querySelectorAll('.category-section').forEach(el => el.style.display = '');
            return;
        }
        btn.classList.toggle('inactive');
        const active = {};
        document.querySelectorAll('.filter-bar button[data-filter]:not(.inactive)').forEach(b => {
            const f = b.dataset.filter;
            if (f !== 'all') active[f] = true;
        });
        const cats = Object.keys(active).filter(k => !['PASS','FAIL','SKIP'].includes(k));
        const stats = Object.keys(active).filter(k => ['PASS','FAIL','SKIP'].includes(k));
        function shouldShow(cat, status) {
            const catOk = cats.length === 0 || cats.includes(cat);
            const statOk = stats.length === 0 || stats.includes(status);
            return catOk && statOk;
        }
        document.querySelectorAll('tr[data-category]').forEach(el => {
            el.style.display = shouldShow(el.dataset.category, el.dataset.status) ? '' : 'none';
        });
        document.querySelectorAll('details[data-category]').forEach(el => {
            el.style.display = shouldShow(el.dataset.category, el.dataset.status) ? '' : 'none';
        });
        // Hide category sections if all their children are hidden
        document.querySelectorAll('.category-section').forEach(sec => {
            const visible = sec.querySelectorAll('details[data-category]:not([style*="display: none"])');
            sec.style.display = visible.length > 0 ? '' : 'none';
        });
    });
});
</script>
"""

# ---------------------------------------------------------------------------
# HTML rendering
# ---------------------------------------------------------------------------

def render_header(run_mode, timestamp, duration_str, single_test_id=None):
    if single_test_id:
        info = TEST_INFO.get(single_test_id, {})
        title = f"System Test Report \u2014 {single_test_id}"
        if info.get("name"):
            title += f" {info['name']}"
    else:
        title = "IoT Gateway System Test Report"

    html = f'<div class="header">\n'
    html += f'    <h1>{escape(title)}</h1>\n'
    html += f'    <div class="subtitle">'
    html += mode_badge(run_mode)
    html += f' Generated {escape(timestamp)}'
    if duration_str:
        html += f' &middot; Duration: {escape(duration_str)}'
    html += '</div>\n'
    html += '</div>\n'
    return html


def render_summary_bar(summary):
    n_pass = summary.get("pass", 0)
    n_fail = summary.get("fail", 0)
    n_skip = summary.get("skip", 0)
    total = summary.get("total", n_pass + n_fail + n_skip)

    html = '<div class="summary">\n'
    html += f'<div><span class="summary-count pass">{n_pass}</span><div class="summary-label">Passed</div></div>\n'
    html += f'<div><span class="summary-count fail">{n_fail}</span><div class="summary-label">Failed</div></div>\n'
    html += f'<div><span class="summary-count skip">{n_skip}</span><div class="summary-label">Skipped</div></div>\n'
    html += f'<div><span class="summary-count" style="color:var(--text)">{total}</span><div class="summary-label">Total</div></div>\n'
    html += '</div>\n'
    return html


def render_filter_bar(tests):
    """Render category and status filter toggle buttons."""
    # Collect categories present in results
    cats_present = set()
    stats_present = set()
    for t in tests:
        info = TEST_INFO.get(t["test_id"], {})
        cats_present.add(info.get("category", "Other"))
        stats_present.add(t["status"])

    html = '<div class="filter-bar">\n'
    html += '  <span class="filter-label">Filter:</span>\n'
    html += '  <button data-filter="all" style="background:#475569;color:white">All</button>\n'

    # Category buttons
    for cat in CATEGORY_ORDER:
        if cat not in cats_present:
            continue
        color = CATEGORY_COLORS.get(cat, "#6b7280")
        html += f'  <button data-filter="{escape(cat)}" style="background:{color}">{escape(cat)}</button>\n'

    html += '  <span class="sep"></span>\n'

    # Status buttons
    status_styles = {
        "PASS": f"background:var(--ok-bg);color:var(--ok)",
        "FAIL": f"background:var(--bad-bg);color:var(--bad)",
        "SKIP": f"background:var(--warn-bg);color:var(--warn)",
    }
    for st in ["PASS", "FAIL", "SKIP"]:
        if st not in stats_present:
            continue
        html += f'  <button data-filter="{st}" style="{status_styles[st]}">{st}</button>\n'

    html += '</div>\n'
    return html


def render_comparison_table(tests, run_mode):
    """Render the sortable comparison table."""
    headers = [
        ("", "text"),
        ("Test", "text"),
        ("Name", "text"),
        ("Category", "text"),
        ("Modes", "text"),
        ("Duration", "num"),
        ("Reason", "text"),
    ]

    html = '<table class="comp-table"><thead><tr>'
    for label, sort_type in headers:
        html += f'<th data-sort="{sort_type}">{escape(label)}</th>'
    html += '</tr></thead><tbody>\n'

    for t in tests:
        test_id = t["test_id"]
        status = t["status"]
        duration = t.get("duration_s", 0)
        reason = t.get("reason") or ""
        info = TEST_INFO.get(test_id, {"name": test_id, "desc": "", "category": "Other", "modes": []})
        cat = info.get("category", "Other")
        cat_color = CATEGORY_COLORS.get(cat, "#6b7280")

        html += f'<tr data-category="{escape(cat)}" data-status="{status}">'
        html += f'<td>{pass_fail_badge(status)}</td>'
        html += f'<td style="font-family:monospace;font-weight:600">{escape(test_id)}</td>'
        html += f'<td>{escape(info["name"])}</td>'
        html += f'<td><span class="badge badge-category" style="background:{cat_color}">{escape(cat)}</span></td>'
        html += f'<td>{mode_dots(info.get("modes", []), run_mode)}</td>'
        html += f'<td class="num">{duration}s</td>'
        html += f'<td class="reason-cell">{escape(reason)}</td>'
        html += '</tr>\n'

    html += '</tbody></table>\n'
    return html


def render_mode_matrix(tests, run_mode):
    """Render collapsible mode support matrix."""
    html = '<details style="margin-bottom:24px">\n'
    html += '<summary style="font-size:14px">Mode Support Matrix</summary>\n'
    html += '<div class="detail-body">\n'
    html += '<table class="mode-matrix"><thead><tr>'
    html += '<th>Test</th><th>Name</th>'
    for m in ["flash"]:
        style = f' style="color:{MODE_COLORS[m]}"' if m == run_mode else ""
        html += f'<th{style}>{m}</th>'
    html += '</tr></thead><tbody>\n'

    for test_id in sorted(TEST_INFO.keys()):
        info = TEST_INFO[test_id]
        modes = info.get("modes", [])
        html += '<tr>'
        html += f'<td>{escape(test_id)}</td>'
        html += f'<td style="font-size:12px">{escape(info["name"])}</td>'
        for m in ["flash"]:
            if m in modes:
                html += '<td style="color:var(--ok);font-weight:600">\u2713</td>'
            else:
                html += '<td style="color:#cbd5e1">\u2014</td>'
        html += '</tr>\n'

    html += '</tbody></table>\n'
    html += '</div></details>\n'
    return html


def render_test_detail(test_id, test_result, run_mode, auto_open=False):
    """Render a single test's collapsible detail section."""
    info = TEST_INFO.get(test_id, {"name": test_id, "desc": "", "category": "Other", "modes": []})
    cat = info.get("category", "Other")
    cat_color = CATEGORY_COLORS.get(cat, "#6b7280")
    status = test_result["status"]
    duration = test_result.get("duration_s", 0)
    reason = test_result.get("reason") or ""

    open_attr = " open" if auto_open else ""
    html = f'<details data-category="{escape(cat)}" data-status="{status}"{open_attr}>\n'
    html += '<summary>\n'
    html += f'    <span class="test-id">{escape(test_id)}</span>\n'
    html += f'    <span class="test-name">{escape(info["name"])}</span>\n'
    html += f'    <span class="badge badge-category" style="background:{cat_color}">{escape(cat)}</span>\n'
    html += f'    {pass_fail_badge(status)}\n'
    html += f'    <span class="duration">{fmt_duration(duration)}</span>\n'
    html += '</summary>\n'
    html += '<div class="detail-body">\n'
    html += f'    <div class="detail-desc">{escape(info["desc"])}</div>\n'

    # Fail reason
    if status == "FAIL" and reason:
        html += f'    <div class="fail-reason">Failure: {escape(reason)}</div>\n'

    # Skip reason
    if status == "SKIP" and reason:
        html += f'    <div class="detail-notes">Skipped: {escape(reason)}</div>\n'

    # Notes
    notes = info.get("notes", "")
    if notes:
        html += f'    <div class="detail-notes">{escape(notes)}</div>\n'

    # Mode support
    html += '    <div class="mode-support">'
    html += mode_dots(info.get("modes", []), run_mode)
    html += '</div>\n'

    # Config file
    config = info.get("config", "")
    if config:
        html += f'    <div class="config-ref">Config: {escape(config)}</div>\n'

    html += '</div></details>\n'
    return html


def render_category_sections(tests, run_mode, single_test=False):
    """Render per-category grouped test details."""
    # Group tests by category
    by_cat = {}
    for t in tests:
        info = TEST_INFO.get(t["test_id"], {})
        cat = info.get("category", "Other")
        by_cat.setdefault(cat, []).append(t)

    html = ""
    for cat in CATEGORY_ORDER:
        cat_tests = by_cat.get(cat, [])
        if not cat_tests:
            continue

        cat_color = CATEGORY_COLORS.get(cat, "#6b7280")
        n_pass = sum(1 for t in cat_tests if t["status"] == "PASS")
        n_fail = sum(1 for t in cat_tests if t["status"] == "FAIL")
        n_skip = sum(1 for t in cat_tests if t["status"] == "SKIP")

        html += f'<div class="category-section">\n'
        html += f'<div class="category-header">\n'
        html += f'    <span class="badge badge-category" style="background:{cat_color}">{escape(cat)}</span>\n'
        html += f'    <h3>{escape(cat)}</h3>\n'
        html += f'    <span class="cat-count">'
        parts = []
        if n_pass:
            parts.append(f'{n_pass} pass')
        if n_fail:
            parts.append(f'{n_fail} fail')
        if n_skip:
            parts.append(f'{n_skip} skip')
        html += ' / '.join(parts)
        html += f'</span>\n'
        html += '</div>\n'

        for t in cat_tests:
            html += render_test_detail(t["test_id"], t, run_mode, auto_open=single_test)

        html += '</div>\n'

    # Handle tests not in any known category
    other = by_cat.get("Other", [])
    if other:
        html += '<div class="category-section">\n'
        html += '<div class="category-header"><h3>Other</h3></div>\n'
        for t in other:
            html += render_test_detail(t["test_id"], t, run_mode, auto_open=single_test)
        html += '</div>\n'

    return html


def render_html(results):
    """Render the complete HTML report."""
    run_mode = results.get("run_mode", "unknown")
    timestamp = results.get("timestamp", datetime.now().strftime("%Y-%m-%dT%H:%M:%S"))
    duration = results.get("duration_s", 0)
    tests = results.get("tests", [])
    summary = results.get("summary", {})

    # Auto-compute summary if not provided
    if not summary:
        summary = {
            "pass": sum(1 for t in tests if t["status"] == "PASS"),
            "fail": sum(1 for t in tests if t["status"] == "FAIL"),
            "skip": sum(1 for t in tests if t["status"] == "SKIP"),
            "total": len(tests),
        }

    dur_str = fmt_duration(duration)
    single_test = len(tests) == 1
    single_id = tests[0]["test_id"] if single_test else None

    # Format timestamp for display
    ts_display = timestamp.replace("T", " ")

    html = f"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>System Test Report{(' — ' + escape(single_id)) if single_id else ''}</title>
<style>{CSS}</style>
</head>
<body>
"""
    html += render_header(run_mode, ts_display, dur_str, single_id)
    html += '<div class="container">\n'

    if not single_test:
        html += render_summary_bar(summary)
        html += render_filter_bar(tests)
        html += '<h2 style="font-size:18px;margin-bottom:12px">Results</h2>\n'
        html += render_comparison_table(tests, run_mode)
        html += render_mode_matrix(tests, run_mode)

    html += '<h2 style="font-size:18px;margin-bottom:12px">Test Details</h2>\n'
    html += render_category_sections(tests, run_mode, single_test)

    html += '</div>\n'
    html += f'<div class="footer">IoT Gateway System Test Report &mdash; {escape(ts_display)}</div>\n'
    html += SORT_JS + "\n"
    if not single_test:
        html += FILTER_JS + "\n"
    html += '</body>\n</html>\n'
    return html


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------

def main():
    p = argparse.ArgumentParser(description="Generate HTML system test report")
    p.add_argument("--results", required=True,
                   help="Path to results.json from run_all.sh")
    p.add_argument("--output", "-o", default=None,
                   help="Output HTML file path (default: <results_dir>/system_test_report.html)")
    args = p.parse_args()

    with open(args.results) as f:
        results = json.load(f)

    output_path = args.output
    if output_path is None:
        output_path = os.path.join(os.path.dirname(args.results), "system_test_report.html")

    html = render_html(results)

    with open(output_path, "w") as f:
        f.write(html)

    print(f"HTML report: {output_path}", file=sys.stderr)


if __name__ == "__main__":
    main()
