"""Desktop-only bounded preview export; never parse a full PCD on the G11."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import random
import re
import struct
import sys
import time

PROJECT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(PROJECT / "service"))
from planner.scene_graph.tools.editor.pcd import PCDReader


def export(source, destination, frame="unverified_local", max_points=8192, voxel=0.15):
    if not 1 <= max_points <= 200000:
        raise ValueError("G11 preview budget must be 1..200000 points")
    if not re.fullmatch(r"[A-Za-z0-9_/-]{1,63}", frame):
        raise ValueError("frame must be an ASCII identifier, at most 63 characters")
    if destination.resolve() == source.resolve():
        raise ValueError("Output must not overwrite source")
    started = time.perf_counter()
    cloud = PCDReader.read(source, max_points * 16, sampling_mode="voxel", voxel_size=voxel)
    points = cloud["points"]
    # Seeded permutation distributes every prefix across the map for low LOD.
    random.Random(1107).shuffle(points)
    points = points[:max_points]
    if not points:
        raise ValueError("No finite points in source")
    for p in points:
        if any(abs(float(v)) > 1_000_000 for v in p[:3]):
            raise ValueError("Coordinates exceed the G11 local preview range")
    payload = f"GCSPOINTS1 {len(points)} {frame}\n".encode("ascii")
    payload += b"".join(struct.pack("<fff", *p[:3]) for p in points)
    destination.parent.mkdir(parents=True, exist_ok=True)
    temporary = destination.with_suffix(destination.suffix + ".tmp")
    temporary.write_bytes(payload)
    temporary.replace(destination)
    with source.open("rb") as handle:
        source_sha256 = hashlib.file_digest(handle, "sha256").hexdigest()
    record = {
        "schema": "g11-local-cloud-preview", "version": 1,
        "source": str(source.resolve()), "source_sha256": source_sha256,
        "source_points": cloud["total"], "preview_points": len(points), "voxel_m": voxel,
        "frame": frame, "coordinates_verified": False, "flight_usable": False,
        "preview": destination.name, "bytes": len(payload), "sha256": hashlib.sha256(payload).hexdigest(),
        "seconds": round(time.perf_counter()-started, 3),
        "boundary": "Local file format; not an agreed NetBridge B transport protocol. Selected points are sampled preview coordinates."
    }
    destination.with_suffix(".json").write_text(json.dumps(record, ensure_ascii=False, indent=2)+"\n", encoding="utf-8")
    return record


def topology_preview(source):
    """Build the read-only node/edge layer from a paired scene graph."""
    graph = json.loads(source.read_bytes())
    nodes = sorted(graph["polyhedrons"], key=lambda node: node["id"])
    if not 1 <= len(nodes) <= 256:
        raise ValueError("G11 topology preview requires 1..256 nodes")
    index = {node["id"]: i for i, node in enumerate(nodes)}
    if len(index) != len(nodes):
        raise ValueError("Duplicate topology node ID")
    centers = []
    edges = set()
    for i, node in enumerate(nodes):
        center = node["center"]
        if len(center) != 3 or any(not math.isfinite(v) or abs(v)>1_000_000 for v in center):
            raise ValueError(f"Invalid center for topology node {node['id']}")
        centers.append(" ".join(f"{v:.9g}" for v in center))
        for edge in node.get("edges", []):
            j = index.get(edge["dst_poly_id"])
            if j is None:
                raise ValueError(f"Missing topology edge destination {edge['dst_poly_id']}")
            if i != j:
                edges.add(tuple(sorted((i,j))))
    if len(edges)>1024:
        raise ValueError("G11 topology preview supports at most 1024 connections")
    lines = [f"GCSTOPO1 {len(nodes)} {len(edges)}", *centers]
    lines.extend(f"{i} {j}" for i, j in sorted(edges))
    return "\n".join(lines)+"\n"


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--input", type=Path, required=True)
    p.add_argument("--output", type=Path, required=True)
    p.add_argument("--frame", default="unverified_local")
    p.add_argument("--max-points", type=int, default=8192)
    p.add_argument("--voxel", type=float, default=0.15)
    p.add_argument("--scene-graph", type=Path, help="Scene graph paired with the input PCD")
    args = p.parse_args()
    topology = topology_preview(args.scene_graph) if args.scene_graph else None
    print(json.dumps(export(args.input, args.output, args.frame, args.max_points, args.voxel), ensure_ascii=False))
    if topology is not None:
        sidecar = args.output.with_name(args.output.name + ".topo")
        temporary = sidecar.with_suffix(".tmp")
        temporary.write_text(topology, encoding="ascii")
        temporary.replace(sidecar)
        print(topology.splitlines()[0], sidecar)
