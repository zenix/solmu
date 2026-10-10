# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
Service layer for named configuration operations.

Handles assembly of ConfigDocument from global device/pipeline/auth-profile
pools using the mappings format, validation, and versioned snapshot saving.
"""

from __future__ import annotations

from typing import Optional

from sqlalchemy import func, select
from sqlalchemy.exc import IntegrityError
from sqlalchemy.ext.asyncio import AsyncSession

from models.db import AuthProfile, Config, Device, NamedConfiguration, Pipeline, VpnProfile
from services.credential_crypto import credential_crypto
from validators.config_validator import validate_config


# ---------------------------------------------------------------------------
# Auth-method compatibility by ingress protocol
# ---------------------------------------------------------------------------

METHODS_BY_PROTOCOL: dict[str, set[str]] = {
    "mqtt_listen":  {"none", "userpass", "psk", "token"},
    "mqtt_sub":     {"none", "userpass", "psk", "token"},
    "http_listen":  {"none", "userpass", "psk", "token"},
    "https_listen": {"none", "userpass", "psk", "token", "cert"},
    "http_pull":    {"none", "userpass", "psk", "token"},
    "https_pull":   {"none", "userpass", "psk", "token"},
    "tcp_listen":   {"none", "psk", "token"},
    "ble_scan":     {"none"},
    "mtconnect":    {"none", "userpass", "token"},
}


# ---------------------------------------------------------------------------
# Read helpers
# ---------------------------------------------------------------------------

async def get_all_named_configs(db: AsyncSession) -> list[NamedConfiguration]:
    result = await db.execute(
        select(NamedConfiguration).order_by(NamedConfiguration.name)
    )
    return list(result.scalars().all())


async def get_named_config_by_id(
    db: AsyncSession, nc_id: int
) -> Optional[NamedConfiguration]:
    result = await db.execute(
        select(NamedConfiguration).where(NamedConfiguration.id == nc_id)
    )
    return result.scalars().first()


async def get_named_config_by_name(
    db: AsyncSession, name: str
) -> Optional[NamedConfiguration]:
    result = await db.execute(
        select(NamedConfiguration).where(NamedConfiguration.name == name)
    )
    return result.scalars().first()


# ---------------------------------------------------------------------------
# Mapping helpers
# ---------------------------------------------------------------------------

def extract_ids_from_mappings(
    mappings: list[dict],
) -> tuple[list[str], list[str], list[str]]:
    """
    Extract unique device_ids, pipeline_ids, and auth_profile_ids from mappings.
    Returns (device_ids, pipeline_ids, auth_profile_ids).
    """
    device_ids: set[str] = set()
    pipeline_ids: list[str] = []
    auth_profile_ids: set[str] = set()
    seen_pipelines: set[str] = set()

    for pm in mappings:
        pid = pm.get("pipeline_id", "")
        if pid and pid not in seen_pipelines:
            pipeline_ids.append(pid)
            seen_pipelines.add(pid)
        for dm in pm.get("devices", []):
            did = dm.get("device_id", "")
            if did:
                device_ids.add(did)
            apid = dm.get("auth_profile_id")
            if apid:
                auth_profile_ids.add(apid)

    return list(device_ids), pipeline_ids, list(auth_profile_ids)


# ---------------------------------------------------------------------------
# Pool validation
# ---------------------------------------------------------------------------

async def validate_pool_ids(
    db: AsyncSession,
    device_ids: list[str],
    pipeline_ids: list[str],
    auth_profile_ids: list[str] | None = None,
    vpn_profile_id: str | None = None,
) -> list[str]:
    """Return error strings for any IDs not found in the pool tables."""
    errors: list[str] = []

    if device_ids:
        result = await db.execute(
            select(Device.id).where(Device.id.in_(device_ids))
        )
        found = {row[0] for row in result}
        for did in device_ids:
            if did not in found:
                errors.append(f"Device '{did}' not found in pool")

    if pipeline_ids:
        result = await db.execute(
            select(Pipeline.id).where(Pipeline.id.in_(pipeline_ids))
        )
        found = {row[0] for row in result}
        for pid in pipeline_ids:
            if pid not in found:
                errors.append(f"Pipeline '{pid}' not found in pool")

    if auth_profile_ids:
        result = await db.execute(
            select(AuthProfile.id).where(AuthProfile.id.in_(auth_profile_ids))
        )
        found = {row[0] for row in result}
        for apid in auth_profile_ids:
            if apid not in found:
                errors.append(f"Auth profile '{apid}' not found")

    if vpn_profile_id:
        result = await db.execute(
            select(VpnProfile.id).where(VpnProfile.id == vpn_profile_id)
        )
        if result.scalars().first() is None:
            errors.append(f"VPN profile '{vpn_profile_id}' not found")

    return errors


# ---------------------------------------------------------------------------
# Auth profile → auth entry builder
# ---------------------------------------------------------------------------

def _build_auth_entry(profile: AuthProfile) -> dict:
    """Build an ingress auth entry dict from an AuthProfile row."""
    entry: dict = {"method": profile.method}
    if profile.method == "psk":
        if profile.atecc_slot is not None:
            entry["atecc_slot"] = profile.atecc_slot
        if profile.psk:
            entry["psk"] = profile.psk
        if profile.psk_hex:
            entry["psk_hex"] = profile.psk_hex
    elif profile.method == "token":
        if profile.token:
            entry["token"] = profile.token
    elif profile.method == "userpass":
        if profile.username:
            entry["username"] = profile.username
        if profile.password:
            entry["password"] = profile.password
    elif profile.method == "cert":
        pass  # cert method has no additional fields
    return entry


# ---------------------------------------------------------------------------
# VPN profile → wireguard config builder
# ---------------------------------------------------------------------------

def _build_wireguard_dict(profile: VpnProfile) -> dict:
    """Build the top-level 'wireguard' config dict from a VpnProfile row."""
    # Decrypt credential fields
    private_key = profile.private_key or ""
    if private_key and credential_crypto.is_encrypted(private_key):
        private_key = credential_crypto.decrypt(private_key)

    peer: dict = {
        "public_key":  profile.peer_public_key,
        "endpoint":    profile.peer_endpoint,
        "allowed_ips": profile.peer_allowed_ips,
    }

    preshared_key = profile.peer_preshared_key or ""
    if preshared_key and credential_crypto.is_encrypted(preshared_key):
        preshared_key = credential_crypto.decrypt(preshared_key)
    if preshared_key:
        peer["preshared_key"] = preshared_key

    if profile.peer_persistent_keepalive is not None:
        peer["persistent_keepalive"] = profile.peer_persistent_keepalive

    wg: dict = {
        "enabled":     profile.enabled,
        "private_key": private_key,
        "address":     profile.address,
        "peer":        peer,
    }

    if profile.netmask:
        wg["netmask"] = profile.netmask
    if profile.dns:
        wg["dns"] = profile.dns
    if profile.listen_port is not None:
        wg["listen_port"] = profile.listen_port
    if profile.reconnect_interval_sec is not None:
        wg["reconnect_interval_sec"] = profile.reconnect_interval_sec
    if profile.connect_timeout_sec is not None:
        wg["connect_timeout_sec"] = profile.connect_timeout_sec

    return wg


# ---------------------------------------------------------------------------
# Config document assembly
# ---------------------------------------------------------------------------

async def validate_mappings_auth_compat(
    db: AsyncSession,
    mappings: list[dict],
) -> list[str]:
    """
    Validate that every auth profile assigned in mappings is compatible with
    the pipeline's ingress protocol.  Returns a list of error strings (empty
    if everything is compatible).
    """
    errors: list[str] = []

    # Collect IDs we need to look up
    pipeline_ids: list[str] = []
    auth_profile_ids: set[str] = set()
    seen_pids: set[str] = set()

    for pm in mappings:
        pid = pm.get("pipeline_id", "")
        if pid and pid not in seen_pids:
            pipeline_ids.append(pid)
            seen_pids.add(pid)
        for dm in pm.get("devices", []):
            apid = dm.get("auth_profile_id")
            if apid:
                auth_profile_ids.add(apid)

    if not pipeline_ids or not auth_profile_ids:
        return errors  # nothing to validate

    # Fetch pipelines (we only need ingress type)
    pipeline_ingress: dict[str, str] = {}
    result = await db.execute(
        select(Pipeline).where(Pipeline.id.in_(pipeline_ids))
    )
    for p in result.scalars().all():
        ingress = p.ingress or {}
        pipeline_ingress[p.id] = ingress.get("type", "")

    # Fetch auth profiles (we only need method)
    profile_methods: dict[str, str] = {}
    result = await db.execute(
        select(AuthProfile).where(AuthProfile.id.in_(list(auth_profile_ids)))
    )
    for ap in result.scalars().all():
        profile_methods[ap.id] = ap.method

    # Check compatibility
    for pm in mappings:
        pid = pm.get("pipeline_id", "")
        ingress_type = pipeline_ingress.get(pid, "")
        allowed = METHODS_BY_PROTOCOL.get(ingress_type)
        if allowed is None:
            continue  # unknown ingress type — skip

        for dm in pm.get("devices", []):
            did = dm.get("device_id", "")
            apid = dm.get("auth_profile_id")
            if not apid:
                continue
            method = profile_methods.get(apid)
            if method is None:
                continue  # profile doesn't exist — caught by validate_pool_ids
            if method not in allowed:
                errors.append(
                    f"Device '{did}' uses auth profile '{apid}' (method: {method}) "
                    f"but pipeline '{pid}' uses {ingress_type} which only supports "
                    f"{', '.join(sorted(allowed))}"
                )

    return errors


async def assemble_config_document(
    db: AsyncSession,
    mappings: list[dict],
    vpn_profile_id: str | None = None,
) -> tuple[dict, list[str]]:
    """
    Fetch devices, pipelines, and auth profiles from pool tables and assemble
    a ConfigDocument dict from the given mappings.

    Auth profiles are resolved per device-pipeline pair and injected into
    pipeline.ingress.config.auth.

    If vpn_profile_id is set, the VPN profile is fetched and injected as
    the top-level "wireguard" object.

    Returns (config_document, assembly_errors).
    Incompatible auth profiles are skipped and reported in assembly_errors.
    """
    device_ids, pipeline_ids, auth_profile_ids = extract_ids_from_mappings(mappings)

    # Fetch pool entities
    devices_map: dict[str, dict] = {}
    pipelines_map: dict[str, dict] = {}
    auth_profiles_map: dict[str, AuthProfile] = {}

    if device_ids:
        result = await db.execute(
            select(Device).where(Device.id.in_(device_ids))
        )
        for d in result.scalars().all():
            entry = {
                "id":     d.id,
                "label":  d.label,
                "tags":   d.tags or [],
                "stages": d.stages or [],
            }
            if d.hw_addr:
                entry["hw_addr"] = d.hw_addr
            devices_map[d.id] = entry

    if pipeline_ids:
        result = await db.execute(
            select(Pipeline).where(Pipeline.id.in_(pipeline_ids))
        )
        for p in result.scalars().all():
            pipelines_map[p.id] = {
                "id":      p.id,
                "exec":    p.exec_mode,
                "ingress": p.ingress,
                "stages":  p.stages or [],
                "egress":  p.egress or [],
            }

    if auth_profile_ids:
        result = await db.execute(
            select(AuthProfile).where(AuthProfile.id.in_(auth_profile_ids))
        )
        for ap in result.scalars().all():
            auth_profiles_map[ap.id] = ap

    # Build per-pipeline auth maps from mappings
    import copy
    assembled_pipelines: list[dict] = []
    assembly_errors: list[str] = []

    for pm in mappings:
        pid = pm.get("pipeline_id", "")
        pipeline_data = pipelines_map.get(pid)
        if pipeline_data is None:
            continue

        pipeline_out = copy.deepcopy(pipeline_data)

        # Build auth map for this pipeline
        auth_map: dict[str, dict] = {}
        ingress = pipeline_out.get("ingress") or {}
        ingress_type = ingress.get("type", "")
        allowed_methods = METHODS_BY_PROTOCOL.get(ingress_type, set())

        for dm in pm.get("devices", []):
            did = dm.get("device_id", "")
            if not did or did not in devices_map:
                continue

            apid = dm.get("auth_profile_id")
            if apid and apid in auth_profiles_map:
                profile = auth_profiles_map[apid]
                # Validate protocol compatibility
                if allowed_methods and profile.method not in allowed_methods:
                    assembly_errors.append(
                        f"Device '{did}' uses auth profile '{apid}' ({profile.method}) "
                        f"but pipeline '{pid}' uses {ingress_type} which doesn't support "
                        f"{profile.method}"
                    )
                    # Fall back to 'none' for incompatible profiles
                    auth_map[did] = {"method": "none"}
                else:
                    auth_map[did] = _build_auth_entry(profile)
            else:
                auth_map[did] = {"method": "none"}

        # Inject auth map into ingress config
        if ingress:
            config = ingress.get("config", {})
            if not isinstance(config, dict):
                config = {}
            config["auth"] = auth_map

            # For ble_scan pipelines: build config.devices from device
            # registry hw_addr entries (overwrites any stale inline mappings).
            if ingress_type == "ble_scan":
                ble_device_mappings = []
                for dm in pm.get("devices", []):
                    did = dm.get("device_id", "")
                    dev_data = devices_map.get(did)
                    if dev_data and dev_data.get("hw_addr"):
                        ble_device_mappings.append({
                            "mac": dev_data["hw_addr"],
                            "device_id": did,
                        })
                if ble_device_mappings:
                    config["devices"] = ble_device_mappings
                else:
                    config.pop("devices", None)

            ingress["config"] = config
            pipeline_out["ingress"] = ingress

        assembled_pipelines.append(pipeline_out)

    # Build unique devices list (preserving order from mappings)
    seen_devices: set[str] = set()
    assembled_devices: list[dict] = []
    for pm in mappings:
        for dm in pm.get("devices", []):
            did = dm.get("device_id", "")
            if did and did not in seen_devices and did in devices_map:
                seen_devices.add(did)
                assembled_devices.append(devices_map[did])

    doc: dict = {
        "devices":   assembled_devices,
        "pipelines": assembled_pipelines,
    }

    # Inject wireguard from VPN profile if configured
    if vpn_profile_id:
        vpn_result = await db.execute(
            select(VpnProfile).where(VpnProfile.id == vpn_profile_id)
        )
        vpn_profile = vpn_result.scalars().first()
        if vpn_profile:
            doc["wireguard"] = _build_wireguard_dict(vpn_profile)
        else:
            assembly_errors.append(f"VPN profile '{vpn_profile_id}' not found")

    # Inject ota_broker from app settings if configured
    from services.config_store import get_all_settings
    settings = await get_all_settings(db)
    ota_broker = settings.get("ota_broker", "")
    if ota_broker:
        doc["ota_broker"] = ota_broker

    return doc, assembly_errors


# ---------------------------------------------------------------------------
# Version saving
# ---------------------------------------------------------------------------

async def save_named_config_version(
    db:          AsyncSession,
    nc_id:       int,
    mappings:    list[dict],
    label:       Optional[str],
    description: Optional[str],
) -> tuple[Config, list[str]]:
    """
    Assemble a config document from pool using mappings, validate, save as a
    new version, and update the named_configuration's mappings.

    Returns (Config row, validation_errors).
    Retries once on version uniqueness collision (race condition guard).
    """
    nc = await get_named_config_by_id(db, nc_id)
    if nc is None:
        raise ValueError(f"Named configuration {nc_id} not found")

    config_dict, assembly_errors = await assemble_config_document(
        db, mappings, vpn_profile_id=nc.vpn_profile_id,
    )
    validation_errors = validate_config(config_dict)
    errors            = assembly_errors + validation_errors
    is_valid          = len(errors) == 0

    # Update named_configuration mappings
    nc.mappings = mappings

    for attempt in range(2):
        max_result = await db.execute(
            select(func.max(Config.version)).where(Config.named_config_id == nc_id)
        )
        next_version = (max_result.scalar() or 0) + 1

        new_config = Config(
            named_config_id = nc_id,
            version         = next_version,
            label           = label,
            description     = description,
            config_json     = config_dict,
            is_valid        = is_valid,
        )
        db.add(new_config)

        try:
            await db.flush()
            await db.refresh(new_config)
            await db.commit()
            return new_config, errors
        except IntegrityError:
            await db.rollback()
            if attempt == 1:
                raise  # re-raise on second failure

    # unreachable, but satisfies type checker
    raise RuntimeError("Failed to save config version")


# ---------------------------------------------------------------------------
# Latest version retrieval
# ---------------------------------------------------------------------------

async def get_latest_version(
    db: AsyncSession, nc_id: int
) -> Optional[Config]:
    """Return the Config row with the highest version for a named configuration."""
    result = await db.execute(
        select(Config)
        .where(Config.named_config_id == nc_id)
        .order_by(Config.version.desc())
        .limit(1)
    )
    return result.scalars().first()


async def get_version_history(
    db: AsyncSession, nc_id: int, limit: int = 20
) -> list[Config]:
    """Return Config rows for a named configuration, newest first."""
    result = await db.execute(
        select(Config)
        .where(Config.named_config_id == nc_id)
        .order_by(Config.version.desc())
        .limit(limit)
    )
    return list(result.scalars().all())
