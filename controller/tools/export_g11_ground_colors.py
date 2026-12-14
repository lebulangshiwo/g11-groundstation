"""Export display colors for the ground and sparse layers of an existing G11 map."""

import argparse
from pathlib import Path
from tempfile import NamedTemporaryFile

import numpy as np
from scipy.spatial import cKDTree


ELEVATION_COLORS = np.array([[83, 134, 167], [96, 174, 206], [140, 205, 195], [229, 199, 140]])


def classify_ground(points):
    import CSF

    classifier = CSF.CSF()
    classifier.params.cloth_resolution = 0.5
    classifier.params.class_threshold = 0.30
    classifier.params.bSloopSmooth = True
    classifier.setPointCloud(points.astype(np.float64))
    ground, raised = CSF.VecInt(), CSF.VecInt()
    classifier.do_filtering(ground, raised, False)
    if len(ground) + len(raised) != len(points):
        raise ValueError("CSF did not classify every point")
    mask = np.zeros(len(points), dtype=np.uint8)
    mask[np.asarray(list(ground), dtype=np.intp)] = 1
    return mask


def export(asset, ground_mask):
    with asset.open("rb") as file:
        magic, count, _ = file.readline(192).split()
        payload = file.read()
    count = int(count)
    if magic != b"GCSPOINTS1" or not 1 <= count <= 200000 or len(payload) != count * 12:
        raise ValueError("Invalid G11 point-cloud file")
    points = np.frombuffer(payload, dtype="<f4").reshape(-1, 3)
    if not np.isfinite(points).all():
        raise ValueError("Non-finite G11 point coordinates")
    ground = np.fromfile(ground_mask, dtype=np.uint8) if ground_mask else classify_ground(points)
    if len(ground) != count or np.any(ground > 1):
        raise ValueError("Expected one Boolean ground flag per point")

    neighbors = min(len(points), 10)
    distance, _ = cKDTree(points).query(points, k=[neighbors], workers=4)
    sparse = (distance[:, 0] > 0.7).astype(np.uint8)
    lower, upper = points.min(axis=0), points.max(axis=0)
    span = max(float((upper - lower).max()), 0.01)
    elevation = (2 + (points[:, 2] - (lower[2] + upper[2]) * 0.5) * (4 / span)).clip(0, 3).astype(np.uint8)
    indices = elevation | (ground << 2) | (sparse << 3)

    codes = np.arange(256)
    palette = ELEVATION_COLORS[codes & 3].astype(float)
    palette[(codes & 4) != 0] *= 0.38
    palette = np.floor(palette)
    palette[(codes & 8) != 0] *= 0.32
    palette = palette.astype(np.uint8)
    fingerprint = 2166136261
    for byte in payload:
        fingerprint = ((fingerprint ^ byte) * 16777619) & 0xffffffff

    destination = asset.with_name(asset.name + ".ground")
    with NamedTemporaryFile(dir=asset.parent, delete=False) as file:
        temporary = Path(file.name)
        try:
            file.write(f"GCSGROUND1 {count} {fingerprint:08x}\n".encode("ascii"))
            palette.tofile(file)
            indices.tofile(file)
            file.close()
            temporary.replace(destination)
        finally:
            if temporary.exists():
                file.close()
                temporary.unlink()
    print(f"{destination}: {count} points, {int(ground.sum())} ground candidates")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("asset", type=Path, help="G11 cloud.gcp file")
    parser.add_argument("--mask", type=Path, help="Optional CSF classification with one 0/1 byte per point")
    args = parser.parse_args()
    export(args.asset.resolve(), args.mask)
