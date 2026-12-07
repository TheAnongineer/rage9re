# Copyright 2026 The rage9re Authors
# SPDX-License-Identifier: GPL-3.0-only

"""Validate the package-decoded boot-flow JSON exporter without opening a window."""
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
EXE = Path(
    os.environ.get(
        "RAGE9RE_EXE",
        ROOT / "build" / "release" / "rage9re.exe",
    )
)
PACKAGE = Path(os.environ.get("RAGE9RE_PACKAGE_DIR", ROOT.parent))


def export(path, output):
    run = subprocess.run(
        [
            str(EXE),
            "--package",
            str(PACKAGE),
            "--flow-json",
            path,
            str(output),
        ],
        cwd=PACKAGE,
        capture_output=True,
        text=True,
    )
    if run.returncode != 0:
        raise RuntimeError(f"{path}: exit {run.returncode}\n{run.stdout}\n{run.stderr}")
    return json.loads(output.read_text(encoding="utf-8"))


def main():
    with tempfile.TemporaryDirectory(prefix="flow-json-") as folder:
        main_path = Path(folder) / "boot_flow_main.json"
        host_path = Path(folder) / "boot_flow_host.json"
        flow = export("boot_flow_new/flow/boot_flow_main", main_path)
        host = export("boot_flow_new/boot_flow_host", host_path)

        assert flow["hash32"] == "0xFDC5EBAA"
        assert flow["source"] == "readable"
        assert flow["format"] == {"magic": "RBF0", "wide": True, "version": 1, "bytes": 16214}
        assert flow["flow"]["id"] == "boot_flow_main"
        assert flow["flow"]["exits"] == ["exit"]
        assert [e["id"] for e in flow["flow"]["entries"]] == ["default", "sign_out"]
        assert len(flow["resources"]) == 21
        root = flow["flow"]["root"]
        assert root["id"] == "code_generated_resource_loader"
        assert root["children"][0]["id"] == "main"
        assert root["children"][0]["children"][0]["id"] == "splash_screen"
        assert flow["resources"][0]["name"] == "boot_flow_new/boot_flow_host"
        assert flow["resources"][0]["hash32"] == "0x48044836"
        assert flow["resources"][0]["status"] == "readable"

        assert host["hash32"] == "0x48044836"
        assert host["format"] == {"magic": "RBF0", "wide": True, "version": 1, "bytes": 1245}
        assert host["flow"] is None
        assert host["document"]["name"] == "UIMovieView"
        names = [c.get("name") for c in host["document"].get("children", [])]
        assert "Name" in names and "MovieFileName" in names

    print("PASS: boot_flow_main and boot_flow_host decoded from original package bytes")


if __name__ == "__main__":
    try:
        main()
    except Exception as error:
        print(f"FAIL: {error}", file=sys.stderr)
        raise SystemExit(1)
