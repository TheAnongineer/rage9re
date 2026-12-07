# Copyright 2026 The rage9re Authors
# SPDX-License-Identifier: GPL-3.0-only

"""Run the actual package boot flow headless and assert the decoded transition path."""
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
EXE = Path(
    os.environ.get(
        "RAGE9RE_EXE",
        ROOT / "build" / "release" / "rage9re.exe",
    )
)
PACKAGE = Path(os.environ.get("RAGE9RE_PACKAGE_DIR", ROOT.parent))


def main():
    run = subprocess.run(
        [
            str(EXE),
            "--package",
            str(PACKAGE),
            "--flow",
            "boot_flow_new/flow/boot_flow_main",
        ],
        cwd=PACKAGE,
        capture_output=True,
        text=True,
        timeout=120,
    )
    if run.returncode != 0:
        raise RuntimeError(f"exit {run.returncode}\n{run.stdout}\n{run.stderr}")
    output = run.stdout + run.stderr
    required = [
        "flow: block boot_flow_new/flow/boot_flow_main: package",
        "flow: start boot_flow_main",
        "flow: enter code_generated_resource_loader [rage__StateResourceLoader]",
        "flow: enter code_generated_resource_loader/main [StateUIObjectStreamedSceneHost]",
        "scene boot_flow_new/boot_flow_host",
        "account_picker_wrapper [StateAccountPicker]",
        "initial_interaction_screen [StateUIObjectStreamedSceneHost]",
    ]
    missing = [line for line in required if line not in output]
    if missing:
        raise RuntimeError("missing observed transitions:\n" + "\n".join(missing))
    print("PASS: package boot flow loaded, resource loader and account/initial-interaction states observed")


if __name__ == "__main__":
    try:
        main()
    except Exception as error:
        print(f"FAIL: {error}", file=sys.stderr)
        raise SystemExit(1)
