# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
Config validation logic for IoT Edge Gateway configuration documents.

Rules enforced:
  - Pipeline IDs: max 15 chars, unique, alphanumeric + underscore only
  - Device IDs:   max 31 chars, unique, alphanumeric + underscore + hyphen
  - Max 8 pipelines total
  - Max 8 stages per pipeline
  - Max 4 egress per pipeline
  - Max 32 devices
  - Device IDs referenced in device_filter.device_ids stage config must exist
  - Required fields per module type
"""

from __future__ import annotations

import re
from typing import Any

_PIPELINE_ID_RE = re.compile(r"^[A-Za-z0-9_]{1,15}$")
_DEVICE_ID_RE   = re.compile(r"^[A-Za-z0-9_\-]{1,31}$")

MAX_PIPELINES       = 8
MAX_STAGES_PIPELINE = 8
MAX_EGRESS_PIPELINE = 4
MAX_DEVICES         = 32

# Required config keys for known ingress / egress / stage module types.
# Keys map to a list of required config-dict fields.
_INGRESS_REQUIRED: dict[str, list[str]] = {
    "mqtt_listen":  [],
    "mqtt_sub":     ["broker", "topic"],
    "http_pull":    ["url"],
    "https_pull":   ["url"],
    "http_listen":  [],
    "https_listen": [],
    "tcp_listen":   [],
    "gpio_adc":     ["device_id"],
    "ble_scan":     [],
    "mtconnect":    ["base_url"],
}

_EGRESS_REQUIRED: dict[str, list[str]] = {
    "mqtt_pub":   ["broker", "topic"],
    "http_send":  ["url"],
    "https_post": ["url"],
    "tcp_send":   ["host"],
    "aws_iot":    ["endpoint", "thing_name"],
    "azure_iot":  ["hub_hostname", "device_id"],
    "gcp_wif":    ["audience", "service_account_email", "cloud_run_url"],
    "influxdb_send": ["url"],
}

_STAGE_REQUIRED: dict[str, dict[str, list[str]]] = {
    # filter stages
    "filter": {
        "device_filter":  ["device_ids"],
        "tag_filter":     ["tags"],
        "threshold":      ["field", "operator", "value"],
        "rate_limit":     ["max_tokens"],
        "deduplicate":    [],
    },
    # transform stages
    "transform": {
        "rename_fields":    ["mapping"],
        "add_tag":          ["key", "value"],
        "unit_convert":     ["field"],
        "json_flatten":     [],
        "lua_script":       ["script"],
        "tinyml_inference": ["model"],
    },
}


def _check_str_field(errors: list[str], obj: dict[str, Any], field: str, path: str) -> bool:
    """Verify a required string field exists and is non-empty."""
    val = obj.get(field)
    if val is None or (isinstance(val, str) and val.strip() == ""):
        errors.append(f"{path}: required field '{field}' is missing or empty")
        return False
    return True


def validate_config(config: dict[str, Any]) -> list[str]:
    """
    Validate a raw config dict and return a list of human-readable error strings.
    An empty list means the config is valid.
    """
    errors: list[str] = []

    devices:   list[dict[str, Any]] = config.get("devices", [])
    pipelines: list[dict[str, Any]] = config.get("pipelines", [])

    if not isinstance(devices, list):
        errors.append("Top-level 'devices' must be a list")
        devices = []

    if not isinstance(pipelines, list):
        errors.append("Top-level 'pipelines' must be a list")
        pipelines = []

    # -------------------------------------------------------------------------
    # Device validation
    # -------------------------------------------------------------------------
    if len(devices) > MAX_DEVICES:
        errors.append(
            f"Too many devices: {len(devices)} (max {MAX_DEVICES})"
        )

    seen_device_ids: set[str] = set()
    valid_device_ids: set[str] = set()

    for idx, device in enumerate(devices):
        path = f"devices[{idx}]"
        dev_id = device.get("id", "")

        if not dev_id:
            errors.append(f"{path}: 'id' is required")
        elif not _DEVICE_ID_RE.match(dev_id):
            errors.append(
                f"{path}: id '{dev_id}' is invalid — max 31 chars, "
                "only alphanumeric, underscore, and hyphen allowed"
            )
        elif dev_id in seen_device_ids:
            errors.append(f"{path}: duplicate device id '{dev_id}'")
        else:
            seen_device_ids.add(dev_id)
            valid_device_ids.add(dev_id)

        # Validate device-level stages
        dev_stages = device.get("stages", [])
        if isinstance(dev_stages, list):
            _validate_stages(dev_stages, f"{path}.stages", valid_device_ids, errors)

    # -------------------------------------------------------------------------
    # Pipeline validation
    # -------------------------------------------------------------------------
    if len(pipelines) > MAX_PIPELINES:
        errors.append(
            f"Too many pipelines: {len(pipelines)} (max {MAX_PIPELINES})"
        )

    seen_pipeline_ids: set[str] = set()

    for idx, pipeline in enumerate(pipelines):
        path = f"pipelines[{idx}]"
        pipe_id = pipeline.get("id", "")

        if not pipe_id:
            errors.append(f"{path}: 'id' is required")
        elif not _PIPELINE_ID_RE.match(pipe_id):
            errors.append(
                f"{path}: id '{pipe_id}' is invalid — max 15 chars, "
                "only alphanumeric and underscore allowed"
            )
        elif pipe_id in seen_pipeline_ids:
            errors.append(f"{path}: duplicate pipeline id '{pipe_id}'")
        else:
            seen_pipeline_ids.add(pipe_id)

        # Ingress
        ingress = pipeline.get("ingress")
        if ingress is not None:
            _validate_ingress(ingress, f"{path}.ingress", valid_device_ids, errors)

        # Stages
        stages = pipeline.get("stages", [])
        if isinstance(stages, list):
            if len(stages) > MAX_STAGES_PIPELINE:
                errors.append(
                    f"{path}.stages: too many stages ({len(stages)}, max {MAX_STAGES_PIPELINE})"
                )
            _validate_stages(stages, f"{path}.stages", valid_device_ids, errors)
        else:
            errors.append(f"{path}.stages: must be a list")

        # Egress
        egress = pipeline.get("egress", [])
        if isinstance(egress, list):
            if len(egress) > MAX_EGRESS_PIPELINE:
                errors.append(
                    f"{path}.egress: too many egress sinks ({len(egress)}, max {MAX_EGRESS_PIPELINE})"
                )
            for eidx, eg in enumerate(egress):
                _validate_egress(eg, f"{path}.egress[{eidx}]", errors)
        else:
            errors.append(f"{path}.egress: must be a list")

    # Validate optional top-level ota_broker
    ota_broker = config.get("ota_broker")
    if ota_broker is not None:
        if not isinstance(ota_broker, str):
            errors.append("'ota_broker' must be a string")
        elif ota_broker and not ota_broker.startswith(("mqtt://", "mqtts://")):
            errors.append("'ota_broker' must be a mqtt:// or mqtts:// URI, or empty")

    return errors


def _validate_ingress(
    ingress: dict[str, Any],
    path: str,
    valid_device_ids: set[str],
    errors: list[str],
) -> None:
    if not isinstance(ingress, dict):
        errors.append(f"{path}: must be an object")
        return

    ingress_type = ingress.get("type", "")
    if not ingress_type:
        errors.append(f"{path}: 'type' is required")
        return

    cfg = ingress.get("config", {})
    if not isinstance(cfg, dict):
        errors.append(f"{path}.config: must be an object")
        cfg = {}

    required_fields = _INGRESS_REQUIRED.get(ingress_type, [])
    for field in required_fields:
        _check_str_field(errors, cfg, field, f"{path}.config")

    if "auth" in cfg:
        _validate_ingress_auth(cfg["auth"], f"{path}.config.auth", valid_device_ids, errors)


_AUTH_METHODS = {"none", "psk", "token", "cert", "userpass"}


def _validate_ingress_auth(
    auth_dict: Any,
    path: str,
    valid_device_ids: set[str],
    errors: list[str],
) -> None:
    """Validate the ingress auth dict (keyed by device_id, values are auth entries)."""
    if not isinstance(auth_dict, dict):
        errors.append(f"{path}: must be an object mapping device_id to auth config")
        return

    for device_id, entry in auth_dict.items():
        entry_path = f"{path}[{device_id!r}]"

        if device_id not in valid_device_ids:
            errors.append(
                f"{entry_path}: device_id '{device_id}' does not exist in the devices list"
            )

        if not isinstance(entry, dict):
            errors.append(f"{entry_path}: auth entry must be an object")
            continue

        method = entry.get("method", "none")
        if method not in _AUTH_METHODS:
            errors.append(
                f"{entry_path}: method '{method}' is invalid — "
                f"must be one of: {', '.join(sorted(_AUTH_METHODS))}"
            )
            continue

        if method == "psk":
            atecc_slot = entry.get("atecc_slot")
            if atecc_slot is not None:
                if atecc_slot not in (4, 5):
                    errors.append(
                        f"{entry_path}: atecc_slot must be 4 or 5, got {atecc_slot}"
                    )
            elif not entry.get("psk") and not entry.get("psk_hex"):
                errors.append(
                    f"{entry_path}: method='psk' requires 'psk', 'psk_hex', or 'atecc_slot' field"
                )
        elif method == "token" and not entry.get("token"):
            errors.append(f"{entry_path}: method='token' requires 'token' field")
        elif method == "userpass":
            if not entry.get("username"):
                errors.append(f"{entry_path}: method='userpass' requires 'username' field")
            if not entry.get("password"):
                errors.append(f"{entry_path}: method='userpass' requires 'password' field")


def _validate_egress(egress: dict[str, Any], path: str, errors: list[str]) -> None:
    if not isinstance(egress, dict):
        errors.append(f"{path}: must be an object")
        return

    egress_type = egress.get("type", "")
    if not egress_type:
        errors.append(f"{path}: 'type' is required")
        return

    cfg = egress.get("config", {})
    if not isinstance(cfg, dict):
        errors.append(f"{path}.config: must be an object")
        cfg = {}

    required_fields = _EGRESS_REQUIRED.get(egress_type, [])
    for field in required_fields:
        _check_str_field(errors, cfg, field, f"{path}.config")


def _validate_stages(
    stages: list[Any],
    path: str,
    valid_device_ids: set[str],
    errors: list[str],
) -> None:
    for sidx, stage in enumerate(stages):
        spath = f"{path}[{sidx}]"

        if not isinstance(stage, dict):
            errors.append(f"{spath}: stage must be an object")
            continue

        stage_type = stage.get("type", "")
        stage_name = stage.get("name", "")

        if stage_type not in ("filter", "transform"):
            errors.append(
                f"{spath}: 'type' must be 'filter' or 'transform', got '{stage_type}'"
            )

        if not stage_name:
            errors.append(f"{spath}: 'name' is required")
            continue

        cfg = stage.get("config", {})
        if not isinstance(cfg, dict):
            errors.append(f"{spath}.config: must be an object")
            cfg = {}

        # Check required fields for known module names
        type_map = _STAGE_REQUIRED.get(stage_type, {})
        required_fields = type_map.get(stage_name, None)

        if required_fields is not None:
            for field in required_fields:
                _check_str_field(errors, cfg, field, f"{spath}.config")

        # Special cross-reference check: device_filter references real devices
        if stage_name == "device_filter":
            device_ids_ref = cfg.get("device_ids", [])
            if not isinstance(device_ids_ref, list):
                errors.append(f"{spath}.config.device_ids: must be a list")
            else:
                for ref_id in device_ids_ref:
                    if ref_id not in valid_device_ids:
                        errors.append(
                            f"{spath}.config.device_ids: unknown device id '{ref_id}'"
                        )
