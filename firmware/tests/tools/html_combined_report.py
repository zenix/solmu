#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""Combined HTML dashboard for IoT Gateway test suites.

Generates a single index.html that shows aggregate results across system,
load, and unit test suites with links to individual suite reports.

Usage:
    python3 html_combined_report.py \
        --system  system/results.json \
        --load    load/aggregate_report.json \
        --load-summary load/summary.log \
        --unit    unit/results.json \
        --system-report  system/system_test_report.html \
        --load-report    load/load_test_report.html \
        --unit-report    unit/unit_test_report.html \
        --output  index.html

All suite arguments are optional — missing suites show "Not Run".
"""

import argparse
import json
import os
import sys
from datetime import datetime
from html import escape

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


def status_badge(status):
    if status == "PASS":
        return '<span class="badge badge-pass">PASS</span>'
    if status == "FAIL":
        return '<span class="badge badge-fail">FAIL</span>'
    if status == "SKIP":
        return '<span class="badge badge-skip">SKIP</span>'
    return '<span class="badge badge-skip">N/A</span>'


# ---------------------------------------------------------------------------
# Data loading
# ---------------------------------------------------------------------------

def load_system_results(path):
    """Load system test results.json."""
    if not path or not os.path.exists(path):
        return None
    with open(path) as f:
        return json.load(f)


def load_unit_results(path):
    """Load unit test results.json."""
    if not path or not os.path.exists(path):
        return None
    with open(path) as f:
        return json.load(f)


def load_load_results(agg_path, summary_path):
    """Load load test aggregate_report.json and summary.log."""
    if not agg_path or not os.path.exists(agg_path):
        return None, {}

    with open(agg_path) as f:
        data = json.load(f)

    statuses = {}
    if summary_path and os.path.exists(summary_path):
        with open(summary_path) as f:
            for line in f:
                line = line.strip()
                if not line:
                    continue
                parts = line.split(None, 2)
                if len(parts) >= 2:
                    statuses[parts[1]] = parts[0]

    return data, statuses


# ---------------------------------------------------------------------------
# Suite summarization
# ---------------------------------------------------------------------------

def summarize_system(results):
    """Extract summary from system test results."""
    if not results:
        return None
    summary = results.get("summary", {})
    tests = results.get("tests", [])
    return {
        "suite": "System Tests",
        "pass": summary.get("pass", 0),
        "fail": summary.get("fail", 0),
        "skip": summary.get("skip", 0),
        "total": summary.get("total", 0),
        "duration_s": results.get("duration_s", 0),
        "timestamp": results.get("timestamp", ""),
        "tests": tests,
    }


def summarize_unit(results):
    """Extract summary from unit test results (normalizes 'ignored' to 'skip')."""
    if not results:
        return None
    summary = results.get("summary", {})
    tests = results.get("tests", [])
    return {
        "suite": "Unit Tests",
        "pass": summary.get("pass", 0),
        "fail": summary.get("fail", 0),
        "skip": summary.get("ignored", 0),
        "total": summary.get("total", 0),
        "duration_s": 0,  # unit tests don't track total duration
        "timestamp": results.get("timestamp", ""),
        "tests": tests,
    }


def summarize_load(data, statuses):
    """Extract summary from load test results."""
    if not data:
        return None
    n_pass = sum(1 for v in statuses.values() if v == "PASS")
    n_fail = sum(1 for v in statuses.values() if v == "FAIL")
    n_skip = sum(1 for v in statuses.values() if v == "SKIP")
    total = n_pass + n_fail + n_skip

    # Build a flat test list for the combined table
    tests = []
    for test_id in sorted(data.keys()):
        status = statuses.get(test_id, "PASS")
        tests.append({
            "test_id": test_id,
            "status": status,
            "duration_s": None,
        })

    return {
        "suite": "Load Tests",
        "pass": n_pass,
        "fail": n_fail,
        "skip": n_skip,
        "total": total,
        "duration_s": 0,
        "timestamp": "",
        "tests": tests,
    }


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

/* Overall summary bar */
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
.badge-notrun { background: #f1f5f9; color: var(--text-muted); }

/* Suite cards grid */
.suite-grid {
    display: grid;
    grid-template-columns: repeat(auto-fit, minmax(320px, 1fr));
    gap: 16px;
    margin-bottom: 24px;
}
.suite-card {
    background: var(--card-bg);
    border: 1px solid var(--border);
    border-radius: 8px;
    padding: 20px;
    position: relative;
}
.suite-card.has-failures { border-color: var(--bad); }
.suite-card.not-run { opacity: 0.6; }
.suite-card h3 {
    font-size: 16px;
    font-weight: 600;
    margin-bottom: 12px;
    display: flex;
    align-items: center;
    gap: 10px;
}
.suite-card .suite-badge {
    padding: 2px 8px;
    border-radius: 4px;
    font-size: 11px;
    font-weight: 600;
    color: white;
}
.suite-card .suite-counts {
    display: flex;
    gap: 16px;
    margin-bottom: 12px;
}
.suite-card .count-item {
    text-align: center;
}
.suite-card .count-num {
    font-size: 22px;
    font-weight: 700;
}
.suite-card .count-label {
    font-size: 11px;
    color: var(--text-muted);
    text-transform: uppercase;
}
.suite-card .suite-footer {
    display: flex;
    justify-content: space-between;
    align-items: center;
    padding-top: 12px;
    border-top: 1px solid var(--border);
    font-size: 13px;
}
.suite-card .suite-footer a {
    color: #2563eb;
    text-decoration: none;
    font-weight: 600;
}
.suite-card .suite-footer a:hover { text-decoration: underline; }
.suite-card .suite-duration { color: var(--text-muted); }

/* Fail alert */
.fail-alert {
    background: var(--bad-bg);
    border: 1px solid var(--bad);
    border-radius: 8px;
    padding: 16px 20px;
    margin-bottom: 24px;
}
.fail-alert h3 {
    color: var(--bad);
    font-size: 15px;
    margin-bottom: 8px;
}
.fail-alert .fail-item {
    padding: 6px 0;
    border-bottom: 1px solid rgba(220,38,38,0.15);
    font-size: 13px;
    display: flex;
    align-items: center;
    gap: 8px;
}
.fail-alert .fail-item:last-child { border-bottom: none; }
.fail-alert .fail-suite {
    font-size: 11px;
    font-weight: 600;
    color: white;
    padding: 1px 6px;
    border-radius: 3px;
}
.fail-alert .fail-id { font-family: monospace; font-weight: 600; }
.fail-alert .fail-reason { color: var(--bad); font-size: 12px; }

/* Combined table */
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


# ---------------------------------------------------------------------------
# HTML rendering
# ---------------------------------------------------------------------------

SUITE_COLORS = {
    "System Tests": "#3b82f6",
    "Load Tests": "#8b5cf6",
    "Unit Tests": "#f59e0b",
}


def render_header(timestamp, total_duration):
    dur_str = fmt_duration(total_duration) if total_duration else ""
    html = '<div class="header">\n'
    html += '    <h1>IoT Gateway &mdash; Test Dashboard</h1>\n'
    html += f'    <div class="subtitle">'
    html += f'Generated {escape(timestamp)}'
    if dur_str:
        html += f' &middot; Total duration: {escape(dur_str)}'
    html += '</div>\n'
    html += '</div>\n'
    return html


def render_overall_summary(suites):
    """Render aggregate pass/fail/skip/total across all suites."""
    total_pass = sum(s["pass"] for s in suites if s)
    total_fail = sum(s["fail"] for s in suites if s)
    total_skip = sum(s["skip"] for s in suites if s)
    total = sum(s["total"] for s in suites if s)

    html = '<div class="summary">\n'
    html += f'<div><span class="summary-count pass">{total_pass}</span><div class="summary-label">Passed</div></div>\n'
    html += f'<div><span class="summary-count fail">{total_fail}</span><div class="summary-label">Failed</div></div>\n'
    html += f'<div><span class="summary-count skip">{total_skip}</span><div class="summary-label">Skipped</div></div>\n'
    html += f'<div><span class="summary-count" style="color:var(--text)">{total}</span><div class="summary-label">Total</div></div>\n'
    html += '</div>\n'
    return html


def render_suite_card(suite_summary, report_path):
    """Render a single suite card."""
    if suite_summary is None:
        return ""

    name = suite_summary["suite"]
    color = SUITE_COLORS.get(name, "#6b7280")
    n_pass = suite_summary["pass"]
    n_fail = suite_summary["fail"]
    n_skip = suite_summary["skip"]
    total = suite_summary["total"]
    duration = suite_summary.get("duration_s", 0)

    card_cls = "suite-card"
    if n_fail > 0:
        card_cls += " has-failures"

    html = f'<div class="{card_cls}">\n'
    html += f'<h3><span class="suite-badge" style="background:{color}">{escape(name)}</span>'
    if n_fail > 0:
        html += f' <span class="badge badge-fail">FAIL</span>'
    elif total > 0:
        html += f' <span class="badge badge-pass">PASS</span>'
    html += '</h3>\n'

    html += '<div class="suite-counts">\n'
    html += f'<div class="count-item"><div class="count-num" style="color:var(--ok)">{n_pass}</div><div class="count-label">Pass</div></div>\n'
    html += f'<div class="count-item"><div class="count-num" style="color:var(--bad)">{n_fail}</div><div class="count-label">Fail</div></div>\n'
    html += f'<div class="count-item"><div class="count-num" style="color:var(--warn)">{n_skip}</div><div class="count-label">Skip</div></div>\n'
    html += f'<div class="count-item"><div class="count-num">{total}</div><div class="count-label">Total</div></div>\n'
    html += '</div>\n'

    html += '<div class="suite-footer">\n'
    if report_path and os.path.exists(report_path):
        rel = os.path.basename(os.path.dirname(report_path)) + "/" + os.path.basename(report_path)
        html += f'<a href="{escape(rel)}">View Report &rarr;</a>\n'
    else:
        html += '<span style="color:var(--text-muted);font-size:12px">No detailed report</span>\n'
    if duration:
        html += f'<span class="suite-duration">{fmt_duration(duration)}</span>\n'
    else:
        html += '<span></span>\n'
    html += '</div>\n'
    html += '</div>\n'
    return html


def render_notrun_card(name):
    """Render a 'Not Run' card for a suite that wasn't executed."""
    color = SUITE_COLORS.get(name, "#6b7280")
    html = '<div class="suite-card not-run">\n'
    html += f'<h3><span class="suite-badge" style="background:{color}">{escape(name)}</span>'
    html += ' <span class="badge badge-notrun">NOT RUN</span></h3>\n'
    html += '<div class="suite-counts">\n'
    html += '<div class="count-item"><div class="count-num" style="color:var(--text-muted)">&mdash;</div><div class="count-label">Pass</div></div>\n'
    html += '<div class="count-item"><div class="count-num" style="color:var(--text-muted)">&mdash;</div><div class="count-label">Fail</div></div>\n'
    html += '<div class="count-item"><div class="count-num" style="color:var(--text-muted)">&mdash;</div><div class="count-label">Skip</div></div>\n'
    html += '<div class="count-item"><div class="count-num" style="color:var(--text-muted)">&mdash;</div><div class="count-label">Total</div></div>\n'
    html += '</div>\n'
    html += '<div class="suite-footer"><span style="color:var(--text-muted);font-size:12px">Suite was not selected</span><span></span></div>\n'
    html += '</div>\n'
    return html


def render_fail_section(suites):
    """Render the failed tests section (red box) across all suites."""
    failures = []

    for suite_summary in suites:
        if not suite_summary:
            continue
        name = suite_summary["suite"]
        color = SUITE_COLORS.get(name, "#6b7280")

        for t in suite_summary.get("tests", []):
            status = t.get("status", "")
            if status != "FAIL":
                continue

            # System tests use test_id, unit tests use name
            test_id = t.get("test_id", t.get("name", "unknown"))
            reason = t.get("reason", t.get("message", ""))
            failures.append((name, color, test_id, reason))

    if not failures:
        return ""

    html = '<div class="fail-alert">\n'
    html += f'<h3>{len(failures)} Failed Test{"s" if len(failures) != 1 else ""}</h3>\n'
    for suite_name, color, test_id, reason in failures:
        html += '<div class="fail-item">\n'
        html += f'  <span class="fail-suite" style="background:{color}">{escape(suite_name)}</span>\n'
        html += f'  <span class="fail-id">{escape(str(test_id))}</span>\n'
        if reason:
            html += f'  <span class="fail-reason">{escape(str(reason))}</span>\n'
        html += '</div>\n'
    html += '</div>\n'
    return html


def render_combined_table(suites):
    """Render a sortable table of all tests across all suites."""
    rows = []
    for suite_summary in suites:
        if not suite_summary:
            continue
        name = suite_summary["suite"]
        color = SUITE_COLORS.get(name, "#6b7280")

        for t in suite_summary.get("tests", []):
            test_id = t.get("test_id", t.get("name", "unknown"))
            status = t.get("status", "?")
            duration = t.get("duration_s")
            rows.append((name, color, test_id, status, duration))

    if not rows:
        return ""

    html = '<h2 style="font-size:18px;margin-bottom:12px">All Tests</h2>\n'
    html += '<table class="comp-table"><thead><tr>'
    headers = [
        ("", "text"),
        ("Suite", "text"),
        ("Test", "text"),
        ("Status", "text"),
        ("Duration", "num"),
    ]
    for label, sort_type in headers:
        html += f'<th data-sort="{sort_type}">{escape(label)}</th>'
    html += '</tr></thead><tbody>\n'

    for suite_name, color, test_id, status, duration in rows:
        html += '<tr>'
        html += f'<td>{status_badge(status)}</td>'
        html += f'<td><span class="badge" style="background:{color};color:white;font-size:11px">{escape(suite_name)}</span></td>'
        html += f'<td style="font-family:monospace;font-weight:600">{escape(str(test_id))}</td>'
        html += f'<td>{escape(status)}</td>'
        if duration is not None:
            html += f'<td class="num">{duration}s</td>'
        else:
            html += '<td class="num" style="color:var(--text-muted)">N/A</td>'
        html += '</tr>\n'

    html += '</tbody></table>\n'
    return html


def render_html(system_summary, load_summary, unit_summary,
                system_report, load_report, unit_report,
                total_duration=None):
    """Render the complete combined dashboard HTML."""
    now = datetime.now().strftime("%Y-%m-%d %H:%M:%S")

    suites = [system_summary, load_summary, unit_summary]
    active_suites = [s for s in suites if s is not None]

    html = f"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>IoT Gateway — Test Dashboard</title>
<style>{CSS}</style>
</head>
<body>
"""
    html += render_header(now, total_duration)
    html += '<div class="container">\n'

    # Overall summary
    if active_suites:
        html += render_overall_summary(active_suites)

    # Suite cards
    html += '<div class="suite-grid">\n'
    if system_summary:
        html += render_suite_card(system_summary, system_report)
    else:
        html += render_notrun_card("System Tests")
    if load_summary:
        html += render_suite_card(load_summary, load_report)
    else:
        html += render_notrun_card("Load Tests")
    if unit_summary:
        html += render_suite_card(unit_summary, unit_report)
    else:
        html += render_notrun_card("Unit Tests")
    html += '</div>\n'

    # Failed tests section
    html += render_fail_section(active_suites)

    # Combined test table
    html += render_combined_table(active_suites)

    html += '</div>\n'
    html += f'<div class="footer">IoT Gateway Test Dashboard &mdash; {escape(now)}</div>\n'
    html += SORT_JS + "\n"
    html += '</body>\n</html>\n'
    return html


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------

def main():
    p = argparse.ArgumentParser(description="Generate combined HTML test dashboard")
    p.add_argument("--system", metavar="FILE",
                   help="Path to system test results.json")
    p.add_argument("--load", metavar="FILE",
                   help="Path to load test aggregate_report.json")
    p.add_argument("--load-summary", metavar="FILE",
                   help="Path to load test summary.log")
    p.add_argument("--unit", metavar="FILE",
                   help="Path to unit test results.json")
    p.add_argument("--system-report", metavar="FILE",
                   help="Path to system_test_report.html")
    p.add_argument("--load-report", metavar="FILE",
                   help="Path to load_test_report.html")
    p.add_argument("--unit-report", metavar="FILE",
                   help="Path to unit_test_report.html")
    p.add_argument("--duration", type=int, default=None,
                   help="Total run duration in seconds")
    p.add_argument("--output", "-o", default="index.html",
                   help="Output HTML file path (default: index.html)")
    args = p.parse_args()

    # Load available data
    system_results = load_system_results(args.system)
    unit_results = load_unit_results(args.unit)
    load_data, load_statuses = load_load_results(args.load, args.load_summary)

    # Summarize
    system_summary = summarize_system(system_results)
    unit_summary = summarize_unit(unit_results)
    load_summary = summarize_load(load_data, load_statuses)

    html = render_html(
        system_summary, load_summary, unit_summary,
        args.system_report, args.load_report, args.unit_report,
        total_duration=args.duration,
    )

    with open(args.output, "w") as f:
        f.write(html)

    print(f"Combined dashboard: {args.output}", file=sys.stderr)


if __name__ == "__main__":
    main()
