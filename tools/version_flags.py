#!/usr/bin/env python3
"""Print compiler flags with the firmware version and build time.

Called by platformio.ini (build_flags = !python3 tools/version_flags.py).
Version = `git describe --tags --always --dirty`, e.g. "v1.0-3-g967dbd5" or
"967dbd5-dirty"; "unknown" when git is unavailable.
"""
import datetime
import subprocess

try:
    version = subprocess.check_output(
        ["git", "describe", "--tags", "--always", "--dirty"], stderr=subprocess.DEVNULL, text=True
    ).strip()
except (OSError, subprocess.CalledProcessError):
    version = "unknown"

build = datetime.datetime.now().strftime("%Y-%m-%dT%H:%M")
print(f'-DFIRMWARE_VERSION=\\"{version}\\" -DFIRMWARE_BUILD=\\"{build}\\"')
