#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""HTML report generator for IoT Gateway load tests.

Produces a self-contained HTML report from load test JSON results.
Supports two modes:
  --aggregate <dir>       Aggregate report from all test results in <dir>
  --results-dir <dir>     Single-test report from one result directory
"""

import argparse
import glob
import json
import os
import re
import sys
from datetime import datetime
from html import escape

# ---------------------------------------------------------------------------
# Test metadata
# ---------------------------------------------------------------------------
TEST_INFO = {
    "LT001": {
        "name": "MQTT Passthrough Baseline",
        "desc": "mqtt_sub \u2192 mqtt_pub (no stages)",
        "category": "Baseline",
    },
    "LT002": {
        "name": "HTTP Ingress",
        "desc": "http_listen \u2192 mqtt_pub",
        "category": "Baseline",
    },
    "LT003": {
        "name": "TCP Baseline",
        "desc": "tcp_listen \u2192 tcp_send",
        "category": "Baseline",
    },
    "LT004": {
        "name": "Embedded MQTT Broker",
        "desc": "mqtt_listen (device broker) \u2192 mqtt_pub",
        "category": "Baseline",
    },
    "LT005": {
        "name": "Range Check Filter",
        "desc": "mqtt_sub \u2192 range_check [0,100] \u2192 mqtt_pub",
        "category": "Filter",
    },
    "LT006": {
        "name": "Deduplicate Filter",
        "desc": "mqtt_sub \u2192 deduplicate (SHA-256) \u2192 mqtt_pub",
        "category": "Filter",
    },
    "LT007": {
        "name": "Rate Limit Filter",
        "desc": "mqtt_sub \u2192 rate_limit (10 tok/s) \u2192 mqtt_pub @20 msg/s",
        "category": "Filter",
        "notes": "59% loss expected \u2014 rate limiter caps egress at ~10 msg/s",
    },
    "LT008": {
        "name": "Enrich Metadata",
        "desc": "mqtt_sub \u2192 enrich_metadata \u2192 mqtt_pub",
        "category": "Transform",
    },
    "LT009": {
        "name": "Sign Payload (ATECC608B)",
        "desc": "mqtt_sub \u2192 sign_payload (ECDSA P-256) \u2192 mqtt_pub @3 msg/s",
        "category": "Transform",
        "notes": "Hardware crypto \u2014 expect higher latency (~195ms P50 vs ~120ms baseline)",
    },
    "LT010": {
        "name": "Chained Transforms",
        "desc": "mqtt_sub \u2192 unit_convert + json_map \u2192 mqtt_pub",
        "category": "Transform",
    },
    "LT011": {
        "name": "Nanopb Encode",
        "desc": "mqtt_sub \u2192 nanopb_encode (JSON\u2192TLV) \u2192 mqtt_pub",
        "category": "Transform",
        "notes": "Binary TLV egress \u2014 latency measurement N/A",
    },
    "LT012": {
        "name": "5-Stage Pipeline",
        "desc": "dedup \u2192 range_check \u2192 unit_convert \u2192 enrich \u2192 json_map",
        "category": "Complex",
    },
    "LT013": {
        "name": "6-Stage + Crypto",
        "desc": "dedup \u2192 range \u2192 unit_convert \u2192 enrich \u2192 json_map \u2192 sign_payload @3 msg/s",
        "category": "Complex",
        "notes": "Max pipeline depth + ATECC608B ECDSA signing",
    },
    "LT014": {
        "name": "3-Way Fan-out",
        "desc": "mqtt_sub \u2192 mqtt_pub + http_send + tcp_send",
        "category": "Stress",
    },
    "LT015": {
        "name": "4x Concurrent Pipelines",
        "desc": "4\u00d7 mqtt_sub \u2192 range_check \u2192 mqtt_pub",
        "category": "Stress",
    },
    "LT016": {
        "name": "Ramp to Exhaustion",
        "desc": "mqtt_sub \u2192 mqtt_pub, 1\u2192100 msg/s (+5 every 10s)",
        "category": "Stress",
    },
    "LT017": {
        "name": "TinyML Inference",
        "desc": "mqtt_sub \u2192 tinyml_inference \u2192 mqtt_pub",
        "category": "Transform",
    },
}

CATEGORY_COLORS = {
    "Baseline": "#3b82f6",
    "Filter": "#8b5cf6",
    "Transform": "#f59e0b",
    "Complex": "#ef4444",
    "Stress": "#ec4899",
}

# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def fmt_num(v, decimals=2):
    if v is None:
        return "N/A"
    return f"{v:.{decimals}f}"


def fmt_pct(v):
    if v is None:
        return "N/A"
    return f"{v:.2f}%"


def fmt_lat(v):
    if v is None:
        return "N/A"
    return f"{v:.1f}"


def fmt_heap(v):
    if v is None:
        return "N/A"
    return f"{v / 1024:.1f} KB"


def loss_color(loss_pct, test_id=""):
    """Return CSS color class for loss percentage."""
    if test_id == "LT007":
        return "ok"  # expected loss
    if loss_pct is None or loss_pct == 0:
        return "ok"
    if loss_pct <= 5:
        return "warn"
    return "bad"


def stability_badge(s):
    if s == "STABLE":
        return '<span class="badge badge-pass">STABLE</span>'
    return '<span class="badge badge-fail">UNSTABLE</span>'


def pass_fail_badge(status):
    if status == "PASS":
        return '<span class="badge badge-pass">PASS</span>'
    if status == "FAIL":
        return '<span class="badge badge-fail">FAIL</span>'
    return '<span class="badge badge-skip">SKIP</span>'


# ---------------------------------------------------------------------------
# Data loading
# ---------------------------------------------------------------------------

def load_aggregate(results_dir):
    """Load aggregate_report.json and summary.log from results directory."""
    agg_path = os.path.join(results_dir, "aggregate_report.json")
    if not os.path.exists(agg_path):
        return None, {}

    with open(agg_path) as f:
        data = json.load(f)

    # Parse summary.log for pass/fail status
    statuses = {}
    summary_path = os.path.join(results_dir, "summary.log")
    if os.path.exists(summary_path):
        with open(summary_path) as f:
            for line in f:
                line = line.strip()
                if not line:
                    continue
                parts = line.split(None, 2)
                if len(parts) >= 2:
                    statuses[parts[1]] = parts[0]  # e.g. "LT001" -> "PASS"

    return data, statuses


def load_single_test(results_dir):
    """Load report from a single test result directory."""
    # Try sustained_report.json first, then ramp_report.json
    for name in ["sustained_report.json", "ramp_report.json"]:
        path = os.path.join(results_dir, name)
        if os.path.exists(path):
            with open(path) as f:
                return json.load(f), name.replace("_report.json", "")
    return None, None


def detect_test_id(dirname):
    """Extract test ID from directory name like LT001_20260226_085735."""
    m = re.match(r"(LT\d+)", os.path.basename(dirname))
    return m.group(1) if m else None


def find_latest_results(results_dir):
    """Find the latest result directory for each test ID."""
    latest = {}
    for d in sorted(glob.glob(os.path.join(results_dir, "LT*_*"))):
        if not os.path.isdir(d):
            continue
        test_id = detect_test_id(d)
        if test_id:
            latest[test_id] = d  # sorted, so last wins = latest
    return latest


# ---------------------------------------------------------------------------
# HTML generation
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
    --blue: #2563eb;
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
.header .subtitle { color: var(--text-muted); font-size: 14px; margin-top: 4px; }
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
    white-space: nowrap;
}
.comp-table tr:last-child td { border-bottom: none; }
.comp-table tr:hover td { background: #f8fafc; }
.comp-table .num { text-align: right; font-variant-numeric: tabular-nums; }
td.ok { color: var(--ok); }
td.warn { color: var(--warn); }
td.bad { color: var(--bad); font-weight: 600; }

/* Detail sections */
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
    margin-bottom: 16px;
}

/* Metric cards */
.metrics-grid {
    display: grid;
    grid-template-columns: repeat(auto-fit, minmax(250px, 1fr));
    gap: 12px;
    margin-bottom: 16px;
}
.metric-card {
    border: 1px solid var(--border);
    border-radius: 6px;
    padding: 14px;
}
.metric-card h4 {
    font-size: 12px;
    text-transform: uppercase;
    color: var(--text-muted);
    margin-bottom: 8px;
}
.metric-row {
    display: flex;
    justify-content: space-between;
    padding: 3px 0;
    font-size: 13px;
}
.metric-row .label { color: var(--text-muted); }
.metric-row .value { font-weight: 600; font-variant-numeric: tabular-nums; }

/* Ramp table */
.ramp-table {
    width: 100%;
    border-collapse: collapse;
    font-size: 13px;
    margin-top: 12px;
}
.ramp-table th {
    background: #f1f5f9;
    padding: 8px 10px;
    text-align: right;
    font-weight: 600;
    font-size: 12px;
    text-transform: uppercase;
    color: var(--text-muted);
    border-bottom: 2px solid var(--border);
}
.ramp-table th:first-child { text-align: left; }
.ramp-table td {
    padding: 6px 10px;
    text-align: right;
    border-bottom: 1px solid var(--border);
    font-variant-numeric: tabular-nums;
}
.ramp-table td:first-child { text-align: left; }
.ramp-table tr:hover td { background: #f8fafc; }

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
        // Reset other headers
        table.querySelectorAll('th').forEach(h => { if (h !== th) delete h.dataset.dir; });
        rows.sort((a, b) => {
            let va = a.cells[idx].textContent.trim();
            let vb = b.cells[idx].textContent.trim();
            if (type === 'num') {
                va = va === 'N/A' ? -Infinity : parseFloat(va.replace('%',''));
                vb = vb === 'N/A' ? -Infinity : parseFloat(vb.replace('%',''));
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


def render_metric_card(title, rows):
    """Render a metric card with label/value rows."""
    html = f'<div class="metric-card"><h4>{escape(title)}</h4>'
    for label, value, cls in rows:
        cls_attr = f' class="{cls}"' if cls else ""
        html += (
            f'<div class="metric-row">'
            f'<span class="label">{escape(label)}</span>'
            f'<span class="value"{cls_attr}>{escape(str(value))}</span>'
            f"</div>"
        )
    html += "</div>"
    return html


def render_test_detail(test_id, data, status="PASS"):
    """Render a single test's detail section."""
    info = TEST_INFO.get(test_id, {"name": test_id, "desc": "", "category": "?"})
    cat_color = CATEGORY_COLORS.get(info["category"], "#6b7280")

    m = data.get("messages", {})
    th = data.get("throughput", {})
    la = data.get("latency_ms", {})
    res = data.get("resources", {})
    stab = data.get("stability", "?")
    ramp = data.get("ramp", None)

    html = f"""<details>
<summary>
    <span class="test-id">{escape(test_id)}</span>
    <span class="test-name">{escape(info['name'])}</span>
    <span class="badge badge-category" style="background:{cat_color}">{escape(info['category'])}</span>
    {pass_fail_badge(status)}
</summary>
<div class="detail-body">
    <div class="detail-desc">{escape(info['desc'])}</div>
"""

    notes = info.get("notes", "")
    if notes:
        html += f'    <div class="detail-notes">{escape(notes)}</div>\n'

    # Metrics cards
    loss_cls = loss_color(m.get("loss_pct", 0), test_id)
    msg_rows = [
        ("Sent", str(m.get("sent", 0)), ""),
        ("Received", str(m.get("received", 0)), ""),
        ("Lost", str(m.get("lost", 0)), loss_cls if m.get("lost", 0) > 0 else ""),
        ("Loss Rate", fmt_pct(m.get("loss_pct")), loss_cls),
    ]

    thru_rows = [
        ("Ingress", f'{fmt_num(th.get("ingress_msg_per_s"))} msg/s', ""),
        ("Egress", f'{fmt_num(th.get("egress_msg_per_s"))} msg/s', ""),
        ("Duration", f'{fmt_num(th.get("send_duration_s"), 1)}s', ""),
    ]

    lat_rows = [
        ("P50", f'{fmt_lat(la.get("p50"))} ms', ""),
        ("P95", f'{fmt_lat(la.get("p95"))} ms', ""),
        ("P99", f'{fmt_lat(la.get("p99"))} ms', ""),
        ("Min", f'{fmt_lat(la.get("min"))} ms', ""),
        ("Max", f'{fmt_lat(la.get("max"))} ms', ""),
        ("Mean", f'{fmt_lat(la.get("mean"))} ms', ""),
        ("Samples", str(la.get("samples", 0)), ""),
    ]

    pool_peak = res.get("pool_peak_used", 0)
    pool_size = res.get("pool_size", 32)
    pool_pct = (pool_peak / pool_size * 100) if pool_size else 0
    res_rows = [
        ("Heap Min Free", fmt_heap(res.get("heap_min_free")), ""),
        ("Pool Peak", f'{pool_peak}/{pool_size} ({pool_pct:.0f}%)', "warn" if pool_pct > 50 else ""),
        ("Pool HWM", str(res.get("pool_hwm", "N/A")), ""),
        ("Drops QoS-0", str(res.get("drops_q0", 0)), "bad" if res.get("drops_q0", 0) > 0 else ""),
        ("Drops QoS-1", str(res.get("drops_q1", 0)), "bad" if res.get("drops_q1", 0) > 0 else ""),
        ("DLQ Total", str(res.get("dlq_total", 0)), "warn" if res.get("dlq_total", 0) > 0 else ""),
        ("Wi-Fi RSSI", f'{res.get("rssi", "N/A")} dBm', ""),
    ]

    html += '    <div class="metrics-grid">\n'
    html += render_metric_card("Messages", msg_rows) + "\n"
    html += render_metric_card("Throughput", thru_rows) + "\n"
    html += render_metric_card("Latency", lat_rows) + "\n"
    html += render_metric_card("Resources", res_rows) + "\n"
    html += "    </div>\n"

    # Stability
    html += f"    <p>{stability_badge(stab)}</p>\n"

    # Ramp table for LT016
    if ramp and ramp.get("intervals"):
        thresholds = ramp.get("thresholds", {})
        html += '    <h4 style="margin-top:16px;font-size:14px;font-weight:600">Ramp Analysis</h4>\n'

        # Thresholds summary
        thr_items = []
        for key, label in [
            ("first_loss_rate", "First Loss"),
            ("loss_1pct_rate", "1% Loss"),
            ("loss_5pct_rate", "5% Loss"),
            ("loss_10pct_rate", "10% Loss"),
        ]:
            val = thresholds.get(key)
            thr_items.append(f"{label}: {fmt_num(val, 0) + ' msg/s' if val else 'not reached'}")
        html += f'    <p style="font-size:13px;color:var(--text-muted);margin:8px 0">{" | ".join(thr_items)}</p>\n'

        html += '    <table class="ramp-table"><thead><tr>'
        html += "<th>Rate (msg/s)</th><th>Sent</th><th>Recv</th><th>Loss %</th><th>P50 (ms)</th><th>P99 (ms)</th>"
        html += "</tr></thead><tbody>\n"
        for iv in ramp["intervals"]:
            lc = loss_color(iv.get("loss_pct", 0))
            html += "<tr>"
            html += f'<td>{fmt_num(iv.get("rate_msg_s"), 0)}</td>'
            html += f'<td>{iv.get("sent", 0)}</td>'
            html += f'<td>{iv.get("received", 0)}</td>'
            html += f'<td class="{lc}">{fmt_pct(iv.get("loss_pct"))}</td>'
            html += f'<td>{fmt_lat(iv.get("latency_p50_ms"))}</td>'
            html += f'<td>{fmt_lat(iv.get("latency_p99_ms"))}</td>'
            html += "</tr>\n"
        html += "    </tbody></table>\n"

    html += "</div></details>\n"
    return html


def render_comparison_table(data, statuses):
    """Render the aggregate comparison table."""
    html = '<table class="comp-table"><thead><tr>'
    headers = [
        ("", "text"), ("Test", "text"), ("Name", "text"), ("Pipeline", "text"),
        ("Sent", "num"), ("Recv", "num"), ("Loss", "num"),
        ("In (msg/s)", "num"), ("Out (msg/s)", "num"),
        ("P50", "num"), ("P95", "num"), ("P99", "num"),
        ("Heap Min", "num"), ("Pool", "text"), ("DLQ", "num"), ("Stable", "text"),
    ]
    for label, sort_type in headers:
        html += f'<th data-sort="{sort_type}">{escape(label)}</th>'
    html += "</tr></thead><tbody>\n"

    for test_id in sorted(data.keys()):
        d = data[test_id]
        info = TEST_INFO.get(test_id, {"name": test_id, "desc": "", "category": "?"})
        cat_color = CATEGORY_COLORS.get(info["category"], "#6b7280")
        status = statuses.get(test_id, "?")

        m = d.get("messages", {})
        th = d.get("throughput", {})
        la = d.get("latency_ms", {})
        res = d.get("resources", {})
        stab = d.get("stability", "?")

        lc = loss_color(m.get("loss_pct", 0), test_id)
        pool_peak = res.get("pool_peak_used", 0)
        pool_size = res.get("pool_size", 32)
        dlq = res.get("dlq_total", 0)

        html += "<tr>"
        html += f"<td>{pass_fail_badge(status)}</td>"
        html += f'<td style="font-family:monospace;font-weight:600">{escape(test_id)}</td>'
        html += f"<td>{escape(info['name'])}</td>"
        html += f'<td style="font-size:12px;color:var(--text-muted)">{escape(info["desc"])}</td>'
        html += f'<td class="num">{m.get("sent", 0)}</td>'
        html += f'<td class="num">{m.get("received", 0)}</td>'
        html += f'<td class="num {lc}">{fmt_pct(m.get("loss_pct"))}</td>'
        html += f'<td class="num">{fmt_num(th.get("ingress_msg_per_s"))}</td>'
        html += f'<td class="num">{fmt_num(th.get("egress_msg_per_s"))}</td>'
        html += f'<td class="num">{fmt_lat(la.get("p50"))}</td>'
        html += f'<td class="num">{fmt_lat(la.get("p95"))}</td>'
        html += f'<td class="num">{fmt_lat(la.get("p99"))}</td>'
        html += f'<td class="num">{fmt_heap(res.get("heap_min_free"))}</td>'
        html += f'<td class="num">{pool_peak}/{pool_size}</td>'
        html += f'<td class="num {"warn" if dlq > 0 else ""}">{dlq}</td>'
        html += f"<td>{stability_badge(stab)}</td>"
        html += "</tr>\n"

    html += "</tbody></table>\n"
    return html


def render_html(data, statuses, title="Load Test Report", single_test_id=None):
    """Render the complete HTML report."""
    now = datetime.now().strftime("%Y-%m-%d %H:%M:%S")

    # Count pass/fail/skip
    n_pass = sum(1 for v in statuses.values() if v == "PASS")
    n_fail = sum(1 for v in statuses.values() if v == "FAIL")
    n_skip = sum(1 for v in statuses.values() if v == "SKIP")
    total = n_pass + n_fail + n_skip

    html = f"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{escape(title)}</title>
<style>{CSS}</style>
</head>
<body>
<div class="header">
    <h1>{escape(title)}</h1>
    <div class="subtitle">Generated {now}</div>
</div>
<div class="container">
"""

    # Summary bar (only in aggregate mode)
    if not single_test_id and total > 0:
        html += '<div class="summary">\n'
        html += f'<div><span class="summary-count pass">{n_pass}</span><div class="summary-label">Passed</div></div>\n'
        html += f'<div><span class="summary-count fail">{n_fail}</span><div class="summary-label">Failed</div></div>\n'
        html += f'<div><span class="summary-count skip">{n_skip}</span><div class="summary-label">Skipped</div></div>\n'
        html += f'<div><span class="summary-count" style="color:var(--text)">{total}</span><div class="summary-label">Total</div></div>\n'
        html += "</div>\n"

    # Comparison table (only in aggregate mode)
    if not single_test_id and len(data) > 1:
        html += "<h2 style='font-size:18px;margin-bottom:12px'>Comparison</h2>\n"
        html += render_comparison_table(data, statuses)

    # Per-test details
    html += "<h2 style='font-size:18px;margin-bottom:12px'>Test Details</h2>\n"
    for test_id in sorted(data.keys()):
        if single_test_id and test_id != single_test_id:
            continue
        status = statuses.get(test_id, "PASS")
        html += render_test_detail(test_id, data[test_id], status)

    html += f"""</div>
<div class="footer">IoT Gateway Load Test Report &mdash; {now}</div>
{SORT_JS}
</body>
</html>
"""
    return html


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------

def main():
    p = argparse.ArgumentParser(description="Generate HTML load test report")
    p.add_argument("--aggregate", metavar="DIR",
                   help="Generate aggregate report from all results in DIR")
    p.add_argument("--results-dir", metavar="DIR",
                   help="Generate single-test report from result directory")
    p.add_argument("--output", "-o", default="load_test_report.html",
                   help="Output HTML file path")
    args = p.parse_args()

    if args.aggregate:
        data, statuses = load_aggregate(args.aggregate)
        if not data:
            # No aggregate_report.json — try building from individual reports
            latest = find_latest_results(args.aggregate)
            if not latest:
                print("No test results found", file=sys.stderr)
                sys.exit(1)
            data = {}
            for test_id, result_dir in sorted(latest.items()):
                report, _ = load_single_test(result_dir)
                if report:
                    data[test_id] = report

            # Parse summary.log
            statuses = {}
            summary_path = os.path.join(args.aggregate, "summary.log")
            if os.path.exists(summary_path):
                with open(summary_path) as f:
                    for line in f:
                        parts = line.strip().split(None, 2)
                        if len(parts) >= 2:
                            statuses[parts[1]] = parts[0]

        html = render_html(data, statuses,
                          title="IoT Gateway Load Test Report")

    elif args.results_dir:
        report, prefix = load_single_test(args.results_dir)
        if not report:
            print(f"No report found in {args.results_dir}", file=sys.stderr)
            sys.exit(1)
        test_id = detect_test_id(args.results_dir) or "Unknown"
        data = {test_id: report}
        statuses = {test_id: "PASS"}  # assume pass for single test
        html = render_html(data, statuses,
                          title=f"Load Test Report \u2014 {test_id}",
                          single_test_id=test_id)

    else:
        p.print_help()
        sys.exit(1)

    with open(args.output, "w") as f:
        f.write(html)
    print(f"HTML report: {args.output}", file=sys.stderr)


if __name__ == "__main__":
    main()
