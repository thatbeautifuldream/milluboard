#!/usr/bin/env python3
"""Flash MilluBoard firmware and dashboard over USB."""

from __future__ import annotations

import argparse
import getpass
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
PIO_BIN = Path.home() / ".platformio" / "penv" / "bin" / "pio"


class CommandFailed(Exception):
    def __init__(self, returncode: int) -> None:
        self.returncode = returncode


def pio() -> str:
    if PIO_BIN.is_file():
        return str(PIO_BIN)
    path = shutil.which("pio")
    if path:
        return path
    raise SystemExit("PlatformIO not found. Expected ~/.platformio/penv/bin/pio or pio in PATH.")


def run(command: list[str], *, cwd: Path = ROOT) -> None:
    result = subprocess.run(command, cwd=cwd, check=False)
    if result.returncode != 0:
        raise CommandFailed(result.returncode)


def ensure_usb_access(port: str) -> None:
    if os.access(port, os.R_OK | os.W_OK):
        return

    pkexec = shutil.which("pkexec")
    if not pkexec:
        raise SystemExit(
            f"{port} is not writable and pkexec is not installed. "
            "Check USB serial permissions."
        )

    user = getpass.getuser()
    print(f"Granting this login temporary access to {port} via pkexec setfacl...")
    run([pkexec, "setfacl", "-m", f"u:{user}:rw", port], cwd=Path("/"))


def flash_usb(port: str | None) -> None:
    command = [pio(), "run", "-e", "esp32dev"]
    if port:
        ensure_usb_access(port)
        command.extend(["--upload-port", port])
    run([*command, "--target", "upload"])
    run([*command, "--target", "uploadfs"])


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", nargs="?", choices=("usb",), default="usb")
    parser.add_argument("--port", help="USB serial port (auto-detected by default)")
    args = parser.parse_args()

    try:
        flash_usb(args.port)
        return 0
    except CommandFailed as error:
        return error.returncode


if __name__ == "__main__":
    raise SystemExit(main())
