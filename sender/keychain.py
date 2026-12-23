"""Small macOS Keychain wrapper with a private-file fallback for development."""

from __future__ import annotations

import json
import os
import platform
import subprocess
from pathlib import Path

SERVICE_NAME = "AsciiDrop SC owner token"
FALLBACK_PATH = Path.home() / ".config" / "asciidrop" / "sc_owner_tokens.json"


def _fallback_tokens() -> dict[str, str]:
    try:
        return json.loads(FALLBACK_PATH.read_text())
    except FileNotFoundError:
        return {}


def get_token(device_id: str) -> bytes | None:
    if platform.system() == "Darwin":
        result = subprocess.run(
            ["security", "find-generic-password", "-s", SERVICE_NAME, "-a", device_id, "-w"],
            capture_output=True,
            text=True,
        )
        if result.returncode == 0:
            return bytes.fromhex(result.stdout.strip())

    encoded = _fallback_tokens().get(device_id)
    return bytes.fromhex(encoded) if encoded else None


def save_token(device_id: str, token: bytes) -> None:
    if platform.system() == "Darwin":
        result = subprocess.run(
            ["security", "add-generic-password", "-U", "-s", SERVICE_NAME, "-a", device_id, "-w", token.hex()],
            capture_output=True,
            text=True,
        )
        if result.returncode == 0:
            return
        raise RuntimeError(result.stderr.strip() or "Could not save the Keychain item.")

    FALLBACK_PATH.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    tokens = _fallback_tokens()
    tokens[device_id] = token.hex()
    FALLBACK_PATH.write_text(json.dumps(tokens, indent=2) + "\n")
    os.chmod(FALLBACK_PATH, 0o600)
