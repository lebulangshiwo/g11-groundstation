"""Check ARM artifact identity and provenance without running or deploying it."""
from pathlib import Path
import argparse
import hashlib
import json
import os
import re
import subprocess


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def linux_path(path):
    path = str(path).replace("\\", "/")
    if re.match(r"^[A-Za-z]:/", path):
        return f"/mnt/{path[0].lower()}/{path[3:]}"
    return path


def main():
    controller = Path(__file__).resolve().parents[1]
    data = controller.parent.parent
    parser = argparse.ArgumentParser()
    parser.add_argument("--sdk", type=Path, default=data / "g11-sdk")
    parser.add_argument("--toolchain", type=Path, default=data / "工具/G11工具链/gcc-arm-8.2-2018.08-x86_64-arm-linux-gnueabihf")
    parser.add_argument("--evidence", type=Path, default=data / "验收记录/G11原生迁移_2026-12-09")
    args = parser.parse_args()
    output = controller / "dist/g11"
    app = output / "app"
    baseline = output / "vendor-baseline-app"
    record = json.loads((args.sdk / "gcs-overlay.json").read_text(encoding="utf-8"))

    def tool(name, *params):
        executable = args.toolchain / "bin" / f"arm-linux-gnueabihf-{name}"
        command = [linux_path(executable), *map(str, params)]
        if os.name == "nt":
            command = ["wsl.exe", "-d", "Ubuntu", "--", *command]
        return subprocess.check_output(command, text=True, encoding="utf-8", errors="replace", stderr=subprocess.PIPE)

    elf = tool("readelf", "-h", "-A", "-d", "-l", linux_path(app))
    versions = tool("readelf", "--version-info", linux_path(app))
    baseline_versions = tool("readelf", "--version-info", linux_path(baseline))
    baseline_elf = tool("readelf", "-h", "-A", "-d", "-l", linux_path(baseline))
    symbols = tool("nm", "-g", "-S", "--defined-only", linux_path(app))
    match = re.search(r"^([0-9a-f]+)\s+([0-9a-f]+)\s+T\s+ui_video_init$", symbols, re.M)
    assert match, "No ui_video_init symbol"
    start, length = [int(value, 16) for value in match.groups()]
    entry = tool("objdump", "-d", f"--start-address={start}", f"--stop-address={start + length}", linux_path(app))
    assert "gcs_g11_screen_create" in entry, "New UI is present but not selected by ui_video_init"
    assert "Drones_demo_init" not in entry
    for name in ("gcs_g11_screen_create", "gcs_g11_submit_sample", "gcs_ui_create", "gcs_font_32", "gcs_model_confirm"):
        assert re.search(rf"\b{name}$", symbols, re.M), f"Missing native symbol: {name}"
    assert "ELF32" in elf and "Machine:                           ARM" in elf and "hard-float ABI" in elf
    assert "/lib/ld-linux-armhf.so.3" in elf
    for name, digest in record["native_sources"].items():
        assert sha(controller / "lvgl/src" / name) == digest, f"Unsynced main source: {name}"
        assert sha(args.sdk / "app/yunzhuo/lvgl_ui/gcs_native" / name) == digest, f"Unsynced SDK source: {name}"
    assert sha(app) != sha(baseline), "Native output equals the original app"
    assert json.loads((output / "source.json").read_text(encoding="utf-8")) == record
    needed = re.findall(r"Shared library: \[([^]]+)\]", elf)
    glibc = sorted(set(re.findall(r"Name: (GLIBC_[0-9.]+)", versions)), key=lambda value: tuple(map(int, value[6:].split("."))))
    summary = {
        "passed": True, "sdk_baseline": record["baseline"],
        "architecture": "ELF32 ARMv7 little-endian hard-float",
        "interpreter": "/lib/ld-linux-armhf.so.3",
        "direct_needed_libraries": needed,
        "same_direct_libraries_as_vendor_baseline": needed == re.findall(r"Shared library: \[([^]]+)\]", baseline_elf),
        "required_glibc_versions": glibc,
        "same_glibc_versions_as_vendor_baseline": set(glibc) == set(re.findall(r"Name: (GLIBC_[0-9.]+)", baseline_versions)),
        "native_entrypoint_selected": True, "native_source_hashes_match": True,
        "app": {"bytes": app.stat().st_size, "sha256": sha(app)},
        "vendor_baseline_app": {"bytes": baseline.stat().st_size, "sha256": sha(baseline)},
        "hardware_tested": False, "deployed": False,
        "limits": ["Static inspection cannot establish target libc or library compatibility", "File size is not RAM usage", "Vendor warnings remain in the build log"],
    }
    args.evidence.mkdir(parents=True, exist_ok=True)
    for name, content in (("arm-elf.txt", elf), ("arm-version-needs.txt", versions), ("arm-native-entrypoint.txt", entry), ("arm-native-symbols.txt", symbols)):
        (args.evidence / name).write_text(content, encoding="utf-8", newline="\n")
    (args.evidence / "arm-artifact-checks.json").write_text(json.dumps(summary, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(summary, ensure_ascii=False))


if __name__ == "__main__":
    main()
