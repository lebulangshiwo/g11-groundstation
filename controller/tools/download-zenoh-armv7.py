"""Fetch and SHA256-verify the pinned official Zenoh C 1.10.2 ARMv7 asset.

Downloads and temporary ranges stay in D:/地面站/工具/netbridge-v06.
"""
import concurrent.futures
import hashlib
import json
from pathlib import Path
import subprocess
import time

ROOT = Path("D:/地面站/工具/netbridge-v06")
ASSET_ID = 685171380
EXPECTED = "41d981909c48d30961cdb4e9207e4ff3d81d12a8f0e777964fc72e1e0d4e9a2f"
URL = f"https://api.github.com/repos/eclipse-zenoh/zenoh-c/releases/assets/{ASSET_ID}"
NAME = "zenoh-c-1.10.2-armv7-unknown-linux-gnueabihf-standalone.zip"
SIZE = 17329793
STEP = 1024 * 1024


def fetch(index):
    start, end = index * STEP, min(SIZE - 1, (index + 1) * STEP - 1)
    target = ROOT / f"armv7-part-{index}"
    if target.exists() and target.stat().st_size == end - start + 1:
        return target
    for attempt in range(8):
        part = ROOT / f"armv7-part-{index}.partial"
        part.unlink(missing_ok=True)
        result = subprocess.run(["curl.exe", "-sS", "--fail", "-L", "--range", f"{start}-{end}",
            "--max-time", "120", "-H", "Accept: application/octet-stream", "-o", str(part), URL + f"?armv7={index}&retry={attempt}"],
            capture_output=True, text=True)
        if result.returncode == 0 and part.exists() and part.stat().st_size == end - start + 1:
            part.replace(target)
            print(f"ARMv7 range {index} verified", flush=True)
            return target
        time.sleep(min(2 ** attempt, 20))
    raise RuntimeError(f"Could not fetch Zenoh ARMv7 range {index}: {result.stderr[-300:]}")


def main():
    ROOT.mkdir(parents=True, exist_ok=True)
    count = (SIZE + STEP - 1) // STEP
    with concurrent.futures.ThreadPoolExecutor(max_workers=6) as pool:
        paths = list(pool.map(fetch, range(count)))
    output = ROOT / NAME
    with output.open("wb") as stream:
        for path in paths:
            stream.write(path.read_bytes())
    digest = hashlib.sha256(output.read_bytes()).hexdigest()
    if digest != EXPECTED:
        output.unlink(missing_ok=True)
        raise RuntimeError(f"Zenoh ARMv7 SHA256 mismatch: {digest}")
    (ROOT / "zenoh-armv7-asset.json").write_text(json.dumps({"name": NAME, "asset_id": ASSET_ID,
        "version": "1.10.2", "sha256": digest, "verified": True}, indent=2), encoding="utf-8")
    print(json.dumps({"path": str(output), "sha256": digest, "bytes": SIZE}, indent=2), flush=True)


if __name__ == "__main__":
    main()
