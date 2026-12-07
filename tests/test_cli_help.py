# Copyright 2026 The rage9re Authors
# SPDX-License-Identifier: GPL-3.0-only

"""Check that the executable starts and exposes its command-line contract."""

import subprocess
import sys


def main() -> None:
    completed = subprocess.run(
        [sys.argv[1], "--help"],
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
    )
    output = completed.stdout + completed.stderr
    assert completed.returncode == 0, output
    assert "usage: rage9re.exe" in output, output
    assert "--package" in output, output
    assert "--boot-report" in output, output


if __name__ == "__main__":
    main()

