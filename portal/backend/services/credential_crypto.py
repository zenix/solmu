# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

"""
Server-side credential encryption service using Fernet symmetric encryption.

Credentials stored in PostgreSQL are encrypted at rest with a server-side key
loaded from the ``CREDENTIAL_ENCRYPTION_KEY`` environment variable.  The wire
format for an encrypted value is::

    "$senc:v1:" + base64url(Fernet-token)

When a config is pushed to a device the ``$senc:v1:`` tokens are decrypted and
re-wrapped as ``$encrypt:`` tokens so that the device-side encryption layer can
handle them transparently.

If ``CREDENTIAL_ENCRYPTION_KEY`` is not set the service operates in passthrough
mode: ``encrypt`` returns the plaintext unchanged and ``decrypt`` returns its
input unchanged.  A warning is logged at startup.
"""

from __future__ import annotations

import copy
import logging
import os
from typing import Any

logger = logging.getLogger(__name__)

# Prefix that identifies a server-side encrypted value.
_PREFIX = "$senc:v1:"

# Prefixes that identify device-side encrypted values ($enc:v1b: for HMAC-KDF
# slot 13, $enc:v1: for legacy HMAC-KDF slot 1, $enc:v2: for ATECC608B
# hardware AES-128-GCM).  v1b must precede v1 to avoid prefix-match ambiguity.
_DEVICE_ENC_PREFIXES = ("$enc:v1b:", "$enc:v1:", "$enc:v2:")

# Leaf keys whose values should be encrypted when stored in the database.
_SENSITIVE_FIELDS: frozenset[str] = frozenset(
    ["psk", "psk_hex", "token", "auth_header", "client_key_pem", "password",
     "private_key", "preshared_key"]
)


class CredentialCrypto:
    """Fernet-backed server-side credential encryption service."""

    def __init__(self) -> None:
        raw_key = os.environ.get("CREDENTIAL_ENCRYPTION_KEY", "")
        if not raw_key:
            logger.warning(
                "CREDENTIAL_ENCRYPTION_KEY is not set — credential encryption is "
                "disabled (passthrough mode).  Set this variable to a Fernet key to "
                "enable at-rest encryption of sensitive config values."
            )
            self._fernet = None
            return

        try:
            # Import deferred so the module can be imported even when
            # the cryptography package is absent (tests, etc.) as long as
            # encryption is not actually invoked.
            from cryptography.fernet import Fernet

            self._fernet = Fernet(raw_key.encode())
            logger.info("CredentialCrypto initialised with Fernet key")
        except Exception as exc:
            logger.error(
                "Failed to initialise CredentialCrypto from CREDENTIAL_ENCRYPTION_KEY: %s",
                exc,
            )
            self._fernet = None

    # ------------------------------------------------------------------
    # Public API
    # ------------------------------------------------------------------

    @property
    def available(self) -> bool:
        """Return True when a Fernet key is loaded and encryption is active."""
        return self._fernet is not None

    def encrypt(self, plaintext: str) -> str:
        """
        Encrypt *plaintext* and return a ``$senc:v1:…`` token.

        In passthrough mode (no key configured) the original plaintext is
        returned unchanged.
        """
        if self._fernet is None:
            return plaintext
        token = self._fernet.encrypt(plaintext.encode()).decode()
        return _PREFIX + token

    def decrypt(self, token: str) -> str:
        """
        Decrypt a ``$senc:v1:…`` token and return the original plaintext.

        If the value does not carry the expected prefix it is returned as-is
        (idempotent passthrough).  Raises ``ValueError`` on decryption failure.
        """
        if not self.is_encrypted(token):
            return token
        if self._fernet is None:
            logger.warning(
                "decrypt() called on an encrypted value but no key is configured; "
                "returning token unchanged"
            )
            return token
        raw_token = token[len(_PREFIX):]
        try:
            return self._fernet.decrypt(raw_token.encode()).decode()
        except Exception as exc:
            raise ValueError(f"Failed to decrypt credential token: {exc}") from exc

    def is_encrypted(self, value: str) -> bool:
        """Return True when *value* carries the ``$senc:v1:`` prefix."""
        return isinstance(value, str) and value.startswith(_PREFIX)

    def process_config_for_storage(self, config: dict) -> dict:
        """
        Deep-walk *config*, encrypt values at sensitive leaf keys, and return
        a new dict.  The original dict is not mutated.
        """
        result = copy.deepcopy(config)
        self._walk_and_encrypt(result)
        return result

    def process_config_for_response(self, config: dict) -> dict:
        """
        Deep-walk *config*, decrypt ``$senc:v1:`` tokens back to plaintext
        for API responses.  The original dict is not mutated.
        """
        result = copy.deepcopy(config)
        self._walk_and_decrypt(result)
        return result

    def process_config_for_push(self, config: dict) -> dict:
        """
        Deep-walk *config*, decrypt ``$senc:v1:`` tokens and re-wrap them as
        ``$encrypt:`` values for device-side encryption, then return a new dict.
        The original dict is not mutated.
        """
        result = copy.deepcopy(config)
        self._walk_and_unwrap(result)
        return result

    # ------------------------------------------------------------------
    # Internal helpers
    # ------------------------------------------------------------------

    def _walk_and_encrypt(self, node: Any) -> None:
        """Recursively encrypt sensitive leaf values in-place."""
        if isinstance(node, dict):
            for key, value in node.items():
                if isinstance(value, (dict, list)):
                    self._walk_and_encrypt(value)
                elif isinstance(value, str) and key in _SENSITIVE_FIELDS:
                    # Skip values already server-encrypted or device-encrypted.
                    if not self.is_encrypted(value) \
                            and not value.startswith(_DEVICE_ENC_PREFIXES):
                        node[key] = self.encrypt(value)
        elif isinstance(node, list):
            for item in node:
                self._walk_and_encrypt(item)

    def _walk_and_decrypt(self, node: Any) -> None:
        """Recursively decrypt server-encrypted values to plaintext."""
        if isinstance(node, dict):
            for key, value in node.items():
                if isinstance(value, (dict, list)):
                    self._walk_and_decrypt(value)
                elif isinstance(value, str) and self.is_encrypted(value):
                    node[key] = self.decrypt(value)
        elif isinstance(node, list):
            for item in node:
                self._walk_and_decrypt(item)

    def _walk_and_unwrap(self, node: Any) -> None:
        """Recursively prepare credential values for device push.

        * ``$senc:v1:`` tokens wrapping plaintext are decrypted and re-wrapped
          as ``$encrypt:<plaintext>`` so the device encrypts them on write.
        * ``$senc:v1:`` tokens wrapping a device-encrypted value (``$enc:v1b:``
          / ``$enc:v1:`` / ``$enc:v2:`` — pre-encrypted via serial) are
          unwrapped and passed through as-is; the device already has them
          encrypted.
        * Bare ``$enc:v1b:`` / ``$enc:v1:`` / ``$enc:v2:`` tokens (e.g. from
          a JSON import) are left untouched.
        """
        if isinstance(node, dict):
            for key, value in node.items():
                if isinstance(value, (dict, list)):
                    self._walk_and_unwrap(value)
                elif isinstance(value, str):
                    if self.is_encrypted(value):
                        inner = self.decrypt(value)
                        if inner.startswith(_DEVICE_ENC_PREFIXES):
                            # Already device-encrypted — pass through as-is.
                            node[key] = inner
                        else:
                            node[key] = "$encrypt:" + inner
                    # Bare device-encrypted tokens need no transformation.
        elif isinstance(node, list):
            for item in node:
                self._walk_and_unwrap(item)


# Module-level singleton
credential_crypto = CredentialCrypto()
