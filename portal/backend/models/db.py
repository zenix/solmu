# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

from sqlalchemy import BigInteger, Boolean, Column, DateTime, ForeignKey, Integer, LargeBinary, String, Text, func
from sqlalchemy.dialects.postgresql import ARRAY, JSONB
from sqlalchemy.orm import DeclarativeBase, relationship


class Base(DeclarativeBase):
    pass


class EdgeDevice(Base):
    __tablename__ = "edge_devices"

    id            = Column(Text, primary_key=True)
    label         = Column(Text)
    description   = Column(Text)
    hmac_key_hex           = Column(Text)  # per-device HMAC signing key (ATECC slot 1)
    topic_prefix           = Column(Text)  # per-device MQTT topic prefix
    wifi_prov_hmac_key_hex = Column(Text)  # per-device WiFi provisioning key (ATECC slot 15)
    push_server_url        = Column(Text, nullable=True)  # HTTP(S) OTA push server, e.g. http://192.168.1.100:8444
    created_at             = Column(DateTime(timezone=True), server_default=func.now())

    push_events = relationship("PushEvent", back_populates="edge_device")


class AuthProfile(Base):
    __tablename__ = "auth_profiles"

    id          = Column(Text, primary_key=True)
    name        = Column(Text, nullable=False)
    description = Column(Text)
    method      = Column(Text, nullable=False)
    psk         = Column(Text)
    psk_hex     = Column(Text)
    atecc_slot  = Column(Integer)
    token       = Column(Text)
    username    = Column(Text)
    password    = Column(Text)
    created_at  = Column(DateTime(timezone=True), server_default=func.now())
    updated_at  = Column(DateTime(timezone=True), server_default=func.now(), onupdate=func.now())


class VpnProfile(Base):
    __tablename__ = "vpn_profiles"

    id                       = Column(Text, primary_key=True)
    name                     = Column(Text, nullable=False)
    description              = Column(Text)
    enabled                  = Column(Boolean, nullable=False, default=True)
    private_key              = Column(Text)
    address                  = Column(Text, nullable=False)
    netmask                  = Column(Text)
    dns                      = Column(Text)
    listen_port              = Column(Integer)
    peer_public_key          = Column(Text, nullable=False)
    peer_preshared_key       = Column(Text)
    peer_endpoint            = Column(Text, nullable=False)
    peer_allowed_ips         = Column(Text, nullable=False)
    peer_persistent_keepalive = Column(Integer)
    reconnect_interval_sec   = Column(Integer)
    connect_timeout_sec      = Column(Integer)
    created_at               = Column(DateTime(timezone=True), server_default=func.now())
    updated_at               = Column(DateTime(timezone=True), server_default=func.now(), onupdate=func.now())


class Device(Base):
    __tablename__ = "devices"

    id         = Column(Text, primary_key=True)
    label      = Column(Text)
    hw_addr    = Column(Text, nullable=True)
    tags       = Column(JSONB, nullable=False, default=list)
    stages     = Column(JSONB, nullable=False, default=list)
    created_at = Column(DateTime(timezone=True), server_default=func.now())
    updated_at = Column(DateTime(timezone=True), server_default=func.now(), onupdate=func.now())


class Pipeline(Base):
    __tablename__ = "pipelines"

    id         = Column(Text, primary_key=True)
    exec_mode  = Column(Text)          # maps to 'exec' in API responses; avoids SQL reserved word
    ingress    = Column(JSONB)
    stages     = Column(JSONB, nullable=False, default=list)
    egress     = Column(JSONB, nullable=False, default=list)
    created_at = Column(DateTime(timezone=True), server_default=func.now())
    updated_at = Column(DateTime(timezone=True), server_default=func.now(), onupdate=func.now())


class NamedConfiguration(Base):
    __tablename__ = "named_configurations"

    id              = Column(BigInteger, primary_key=True, autoincrement=True)
    name            = Column(Text, nullable=False, unique=True)
    description     = Column(Text)
    mappings        = Column(JSONB, nullable=False, default=list)
    vpn_profile_id  = Column(Text, nullable=True)
    created_at      = Column(DateTime(timezone=True), server_default=func.now())
    updated_at      = Column(DateTime(timezone=True), server_default=func.now(), onupdate=func.now())

    configs = relationship("Config", back_populates="named_config")


class Config(Base):
    __tablename__ = "configs"

    id               = Column(BigInteger, primary_key=True, autoincrement=True)
    named_config_id  = Column(BigInteger, ForeignKey("named_configurations.id", ondelete="RESTRICT"), nullable=False)
    version          = Column(Integer, nullable=False)
    label            = Column(Text)
    description      = Column(Text)
    config_json      = Column(JSONB, nullable=False)
    is_valid         = Column(Boolean, nullable=False, default=False)
    created_at       = Column(DateTime(timezone=True), server_default=func.now())

    push_events  = relationship("PushEvent", back_populates="config")
    named_config = relationship("NamedConfiguration", back_populates="configs")


class PushEvent(Base):
    __tablename__ = "push_events"

    id               = Column(BigInteger, primary_key=True, autoincrement=True)
    config_id        = Column(BigInteger, ForeignKey("configs.id"), nullable=True)
    config_version   = Column(Integer, nullable=False)
    push_method      = Column(String(16), nullable=False)
    target           = Column(Text, nullable=False)
    status           = Column(String(16), nullable=False, default="pending")
    error_message    = Column(Text)
    ack_payload      = Column(JSONB)
    layer            = Column(String(8), nullable=False, default="ota")
    edge_device_id   = Column(Text, ForeignKey("edge_devices.id", ondelete="SET NULL"), nullable=True)
    named_config_id  = Column(BigInteger, ForeignKey("named_configurations.id", ondelete="SET NULL"), nullable=True)
    pushed_at        = Column(DateTime(timezone=True), server_default=func.now())
    acked_at         = Column(DateTime(timezone=True))

    config      = relationship("Config", back_populates="push_events")
    edge_device = relationship("EdgeDevice", back_populates="push_events")


class AppSetting(Base):
    __tablename__ = "app_settings"

    key        = Column(Text, primary_key=True)
    value      = Column(Text)
    updated_at = Column(DateTime(timezone=True), server_default=func.now(), onupdate=func.now())


class FirmwareImage(Base):
    __tablename__ = "firmware_images"

    id            = Column(BigInteger, primary_key=True, autoincrement=True)
    filename      = Column(Text, nullable=False)
    label         = Column(Text, nullable=False, server_default='')
    version       = Column(Text, nullable=False, server_default='')
    sha256        = Column(Text, nullable=False, unique=True)
    size_bytes    = Column(BigInteger, nullable=False)
    image_data    = Column(LargeBinary, nullable=False)
    signature_b64 = Column(Text, nullable=True)  # ECDSA P-256 base64 over SHA-256, for HTTP push
    uploaded_at   = Column(DateTime(timezone=True), server_default=func.now())


class TfliteModel(Base):
    __tablename__ = "tflite_models"

    id          = Column(BigInteger, primary_key=True, autoincrement=True)
    filename    = Column(Text, nullable=False)
    label       = Column(Text, nullable=False, server_default='')
    sha256      = Column(Text, nullable=False, unique=True)
    size_bytes  = Column(BigInteger, nullable=False)
    model_data  = Column(LargeBinary, nullable=False)
    uploaded_at = Column(DateTime(timezone=True), server_default=func.now())
