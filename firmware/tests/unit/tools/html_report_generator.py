#!/usr/bin/env python3

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""HTML report generator for IoT Gateway unit tests.

Produces a self-contained HTML report from parsed Unity test results.json.

Usage:
    python3 html_report_generator.py --results .unittest_tmp/results.json
    python3 html_report_generator.py --results .unittest_tmp/results.json -o report.html
"""

import argparse
import json
import os
import sys
from datetime import datetime
from html import escape

# ---------------------------------------------------------------------------
# Component metadata
# ---------------------------------------------------------------------------

COMPONENT_ORDER = [
    "gateway_core",
    "gateway_filters",
    "gateway_transforms",
    "gateway_ingress",
    "gateway_egress",
    "gateway_security",
    "gateway_provisioning",
    "gateway_diagnostics",
    "gateway_ota",
]

COMPONENT_COLORS = {
    "gateway_core": "#3b82f6",
    "gateway_filters": "#8b5cf6",
    "gateway_transforms": "#f59e0b",
    "gateway_ingress": "#06b6d4",
    "gateway_egress": "#10b981",
    "gateway_security": "#ec4899",
    "gateway_provisioning": "#f97316",
    "gateway_diagnostics": "#6366f1",
    "gateway_ota": "#ef4444",
}

COMPONENT_NAMES = {
    "gateway_core": "Core",
    "gateway_filters": "Filters",
    "gateway_transforms": "Transforms",
    "gateway_ingress": "Ingress",
    "gateway_egress": "Egress",
    "gateway_security": "Security",
    "gateway_provisioning": "Provisioning",
    "gateway_diagnostics": "Diagnostics",
    "gateway_ota": "OTA",
}

MODE_COLORS = {
    "flash": "#f97316",
}

# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

def status_badge(status):
    if status == "PASS":
        return '<span class="badge badge-pass">PASS</span>'
    if status == "FAIL":
        return '<span class="badge badge-fail">FAIL</span>'
    return '<span class="badge badge-skip">IGNORE</span>'


def mode_badge(mode):
    color = MODE_COLORS.get(mode, "#6b7280")
    return f'<span class="badge" style="background:{color};color:white">{escape(mode)}</span>'


def component_badge(component):
    color = COMPONENT_COLORS.get(component, "#6b7280")
    name = COMPONENT_NAMES.get(component, component)
    return f'<span class="badge badge-category" style="background:{color}">{escape(name)}</span>'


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

/* Failed tests alert */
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
}
.fail-alert .fail-item:last-child { border-bottom: none; }
.fail-alert .fail-name { font-weight: 600; }
.fail-alert .fail-loc { font-family: monospace; font-size: 12px; color: var(--text-muted); }
.fail-alert .fail-msg { color: var(--bad); font-size: 12px; margin-top: 2px; }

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
.comp-table .mono { font-family: monospace; font-size: 12px; }
.comp-table .msg-cell {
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
.detail-body { padding: 0 20px 20px 20px; }
.test-list {
    list-style: none;
    padding: 0;
}
.test-list li {
    display: flex;
    align-items: center;
    gap: 10px;
    padding: 6px 0;
    border-bottom: 1px solid var(--border);
    font-size: 13px;
}
.test-list li:last-child { border-bottom: none; }
.test-list .test-name { flex: 1; }
.test-list .test-loc {
    font-family: monospace;
    font-size: 11px;
    color: var(--text-muted);
}
.test-list .test-msg {
    font-size: 11px;
    color: var(--bad);
}

/* Component section headers */
.component-header {
    display: flex;
    align-items: center;
    gap: 12px;
    margin: 24px 0 12px 0;
}
.component-header h3 { font-size: 16px; font-weight: 600; }
.component-header .comp-count { font-size: 13px; color: var(--text-muted); }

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
                va = parseFloat(va) || 0;
                vb = parseFloat(vb) || 0;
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
            document.querySelectorAll('tr[data-component]').forEach(el => el.style.display = '');
            document.querySelectorAll('.component-section').forEach(el => el.style.display = '');
            return;
        }
        btn.classList.toggle('inactive');
        const active = {};
        document.querySelectorAll('.filter-bar button[data-filter]:not(.inactive)').forEach(b => {
            const f = b.dataset.filter;
            if (f !== 'all') active[f] = true;
        });
        const comps = Object.keys(active).filter(k => !['PASS','FAIL','IGNORE'].includes(k));
        const stats = Object.keys(active).filter(k => ['PASS','FAIL','IGNORE'].includes(k));
        function shouldShow(comp, status) {
            const compOk = comps.length === 0 || comps.includes(comp);
            const statOk = stats.length === 0 || stats.includes(status);
            return compOk && statOk;
        }
        document.querySelectorAll('tr[data-component]').forEach(el => {
            el.style.display = shouldShow(el.dataset.component, el.dataset.status) ? '' : 'none';
        });
        document.querySelectorAll('.component-section').forEach(sec => {
            const comp = sec.dataset.component;
            const visible = sec.querySelectorAll('li[data-status]:not([style*="display: none"])');
            // Show section if component filter matches and has visible items
            const compOk = comps.length === 0 || comps.includes(comp);
            sec.style.display = compOk ? '' : 'none';
            // Also filter individual list items
            sec.querySelectorAll('li[data-status]').forEach(li => {
                const statOk = stats.length === 0 || stats.includes(li.dataset.status);
                li.style.display = (compOk && statOk) ? '' : 'none';
            });
        });
    });
});
</script>
"""

# ---------------------------------------------------------------------------
# HTML rendering
# ---------------------------------------------------------------------------

def render_header(run_mode, timestamp):
    html = '<div class="header">\n'
    html += '    <h1>IoT Gateway Unit Test Report</h1>\n'
    html += f'    <div class="subtitle">'
    html += mode_badge(run_mode)
    html += f' Generated {escape(timestamp)}'
    html += '</div>\n'
    html += '</div>\n'
    return html


def render_summary_bar(summary):
    n_pass = summary.get("pass", 0)
    n_fail = summary.get("fail", 0)
    n_ignored = summary.get("ignored", 0)
    total = summary.get("total", n_pass + n_fail + n_ignored)

    html = '<div class="summary">\n'
    html += f'<div><span class="summary-count pass">{n_pass}</span><div class="summary-label">Passed</div></div>\n'
    html += f'<div><span class="summary-count fail">{n_fail}</span><div class="summary-label">Failed</div></div>\n'
    html += f'<div><span class="summary-count skip">{n_ignored}</span><div class="summary-label">Ignored</div></div>\n'
    html += f'<div><span class="summary-count" style="color:var(--text)">{total}</span><div class="summary-label">Total</div></div>\n'
    html += '</div>\n'
    return html


def render_fail_alert(tests):
    """Render red alert box for failed tests."""
    failed = [t for t in tests if t["status"] == "FAIL"]
    if not failed:
        return ""

    html = '<div class="fail-alert">\n'
    html += f'<h3>{len(failed)} Failed Test{"s" if len(failed) != 1 else ""}</h3>\n'
    for t in failed:
        html += '<div class="fail-item">\n'
        html += f'  <div class="fail-name">{escape(t["name"])}</div>\n'
        html += f'  <div class="fail-loc">{escape(t["file"])}:{t["line"]}</div>\n'
        if t.get("message"):
            html += f'  <div class="fail-msg">{escape(t["message"])}</div>\n'
        html += '</div>\n'
    html += '</div>\n'
    return html


def render_filter_bar(tests):
    """Render filter toggle buttons."""
    comps_present = set()
    stats_present = set()
    for t in tests:
        comps_present.add(t["component"])
        stats_present.add(t["status"])

    html = '<div class="filter-bar">\n'
    html += '  <span class="filter-label">Filter:</span>\n'
    html += '  <button data-filter="all" style="background:#475569;color:white">All</button>\n'

    for comp in COMPONENT_ORDER:
        if comp not in comps_present:
            continue
        color = COMPONENT_COLORS.get(comp, "#6b7280")
        name = COMPONENT_NAMES.get(comp, comp)
        html += f'  <button data-filter="{escape(comp)}" style="background:{color}">{escape(name)}</button>\n'

    html += '  <span class="sep"></span>\n'

    status_styles = {
        "PASS": "background:var(--ok-bg);color:var(--ok)",
        "FAIL": "background:var(--bad-bg);color:var(--bad)",
        "IGNORE": "background:var(--warn-bg);color:var(--warn)",
    }
    for st in ["PASS", "FAIL", "IGNORE"]:
        if st not in stats_present:
            continue
        html += f'  <button data-filter="{st}" style="{status_styles[st]}">{st}</button>\n'

    html += '</div>\n'
    return html


def render_comparison_table(tests):
    """Render sortable comparison table."""
    headers = [
        ("", "text"),
        ("Test Name", "text"),
        ("Component", "text"),
        ("Module", "text"),
        ("File:Line", "text"),
        ("Message", "text"),
    ]

    html = '<table class="comp-table"><thead><tr>'
    for label, sort_type in headers:
        html += f'<th data-sort="{sort_type}">{escape(label)}</th>'
    html += '</tr></thead><tbody>\n'

    for t in tests:
        comp = t["component"]
        html += f'<tr data-component="{escape(comp)}" data-status="{t["status"]}">'
        html += f'<td>{status_badge(t["status"])}</td>'
        html += f'<td>{escape(t["name"])}</td>'
        html += f'<td>{component_badge(comp)}</td>'
        html += f'<td>{escape(t["module"])}</td>'
        html += f'<td class="mono">{escape(t["file"])}:{t["line"]}</td>'
        html += f'<td class="msg-cell">{escape(t.get("message") or "")}</td>'
        html += '</tr>\n'

    html += '</tbody></table>\n'
    return html


def render_component_sections(tests):
    """Render per-component collapsible sections with test lists."""
    by_comp = {}
    for t in tests:
        by_comp.setdefault(t["component"], []).append(t)

    html = ""
    for comp in COMPONENT_ORDER:
        comp_tests = by_comp.get(comp, [])
        if not comp_tests:
            continue

        color = COMPONENT_COLORS.get(comp, "#6b7280")
        name = COMPONENT_NAMES.get(comp, comp)
        n_pass = sum(1 for t in comp_tests if t["status"] == "PASS")
        n_fail = sum(1 for t in comp_tests if t["status"] == "FAIL")
        n_ign = sum(1 for t in comp_tests if t["status"] == "IGNORE")

        # Group by module within component
        by_module = {}
        for t in comp_tests:
            by_module.setdefault(t["module"], []).append(t)

        # Auto-open if any failures
        open_attr = " open" if n_fail > 0 else ""

        html += f'<div class="component-section" data-component="{escape(comp)}">\n'
        html += f'<details{open_attr}>\n'
        html += f'<summary>\n'
        html += f'    <span class="badge badge-category" style="background:{color}">{escape(name)}</span>\n'
        html += f'    <span style="flex:1">{escape(comp)}</span>\n'

        parts = []
        if n_pass:
            parts.append(f'{n_pass} pass')
        if n_fail:
            parts.append(f'{n_fail} fail')
        if n_ign:
            parts.append(f'{n_ign} ignored')
        html += f'    <span style="color:var(--text-muted);font-size:13px;font-weight:400">'
        html += ' / '.join(parts)
        html += '</span>\n'
        html += '</summary>\n'
        html += '<div class="detail-body">\n'

        for module, mod_tests in sorted(by_module.items()):
            html += f'<h4 style="font-size:13px;color:var(--text-muted);margin:12px 0 6px 0;'
            html += f'text-transform:uppercase;letter-spacing:0.5px">{escape(module)}</h4>\n'
            html += '<ul class="test-list">\n'
            for t in mod_tests:
                html += f'<li data-status="{t["status"]}">'
                html += f'{status_badge(t["status"])} '
                html += f'<span class="test-name">{escape(t["name"])}</span>'
                html += f'<span class="test-loc">{escape(t["file"])}:{t["line"]}</span>'
                if t.get("message"):
                    html += f'<span class="test-msg">{escape(t["message"])}</span>'
                html += '</li>\n'
            html += '</ul>\n'

        html += '</div></details>\n'
        html += '</div>\n'

    # Handle unknown components
    other = by_comp.get("unknown", [])
    if other:
        html += '<div class="component-section" data-component="unknown">\n'
        html += '<details><summary>Unknown</summary>\n'
        html += '<div class="detail-body"><ul class="test-list">\n'
        for t in other:
            html += f'<li data-status="{t["status"]}">'
            html += f'{status_badge(t["status"])} '
            html += f'<span class="test-name">{escape(t["name"])}</span>'
            html += f'<span class="test-loc">{escape(t["file"])}:{t["line"]}</span>'
            html += '</li>\n'
        html += '</ul></div></details>\n'
        html += '</div>\n'

    return html


def render_html(results):
    """Render the complete HTML report."""
    run_mode = results.get("run_mode", "unknown")
    timestamp = results.get("timestamp", datetime.now().strftime("%Y-%m-%dT%H:%M:%S"))
    tests = results.get("tests", [])
    summary = results.get("summary", {})

    ts_display = timestamp.replace("T", " ")

    html = f"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Unit Test Report</title>
<style>{CSS}</style>
</head>
<body>
"""
    html += render_header(run_mode, ts_display)
    html += '<div class="container">\n'
    html += render_summary_bar(summary)
    html += render_fail_alert(tests)
    html += render_filter_bar(tests)
    html += '<h2 style="font-size:18px;margin-bottom:12px">Results</h2>\n'
    html += render_comparison_table(tests)
    html += '<h2 style="font-size:18px;margin-bottom:12px">By Component</h2>\n'
    html += render_component_sections(tests)
    html += '</div>\n'
    html += f'<div class="footer">IoT Gateway Unit Test Report &mdash; {escape(ts_display)}</div>\n'
    html += SORT_JS + "\n"
    html += FILTER_JS + "\n"
    html += '</body>\n</html>\n'
    return html


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------

def main():
    p = argparse.ArgumentParser(description="Generate HTML unit test report")
    p.add_argument("--results", required=True,
                   help="Path to results.json from parse_unity_log.py")
    p.add_argument("--output", "-o", default=None,
                   help="Output HTML file path")
    args = p.parse_args()

    with open(args.results) as f:
        results = json.load(f)

    output_path = args.output
    if output_path is None:
        output_path = os.path.join(
            os.path.dirname(args.results), "unit_test_report.html"
        )

    html = render_html(results)

    with open(output_path, "w") as f:
        f.write(html)

    print(f"HTML report: {output_path}", file=sys.stderr)


if __name__ == "__main__":
    main()
