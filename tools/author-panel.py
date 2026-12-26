"""Author the neutral test assembly and optionally exercise a persistent session."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import statistics
import struct
import subprocess
import time


def require(condition, explanation):
    if not condition:
        raise ValueError(explanation)


PAINT = {"Lid.Plate", "Lid.Recess", "Cover.Panel"}


def edit_source(original, edit):
    """Exactly two source changes per trial. Never silently repeat a baseline."""
    replacements = (
        ('arg_f32("rough",0.335)', f'arg_f32("rough",{0.36+edit/1000:.5f})'),
        ('0.033,0.42)?', f'{0.034+edit/10000:.5f},0.42)?'),
    )
    for token, change in replacements:
        require(original.count(token) == 1, f"edit {edit}: expected one {token!r}")
        original = original.replace(token, change)
    return original


def check_handle(positions, edit):
    """Check the authored cylinder from the vertices, ignoring cached GLB bounds."""
    radius = 0.034 + edit / 10000
    limit = 2e-6  # metres
    require(positions and all(math.isfinite(c) for p in positions for c in p),
            f"edit {edit}: missing or nonfinite Lid.Handle vertices")
    for y in (0.89, 1.31):
        ring = [p for p in positions if abs(p[1]-y) <= limit]
        require(ring, f"edit {edit}: missing Lid.Handle ring at {y:.2f} m")
        for axis, centre in ((0, 0.561), (2, 0.25)):
            coords = [p[axis] for p in ring]
            require(abs(min(coords)-(centre-radius)) <= limit and abs(max(coords)-(centre+radius)) <= limit
                    and abs(max(coords)-min(coords)-2*radius) <= limit,
                    f"edit {edit}: Lid.Handle {'XZ'[axis//2]} span expected {2*radius:.6f} m")
    for x, y, z in positions:
        r = math.hypot(x-0.561, z-0.25)
        require(abs(r-radius) <= limit and abs(abs(y-1.10)-0.21) <= limit,
                f"edit {edit}: unexpected Lid.Handle vertex")


def inspect(path, edit=None, original=None):
    """Compare named evaluated parts independent of node order and buffer offsets."""
    blob = path.read_bytes()
    magic, version, size, length, kind = struct.unpack_from("<4sIII4s", blob)
    require((magic, version, size, kind) == (b"glTF", 2, len(blob), b"JSON"), "invalid GLB header")
    meta = json.loads(blob[20:20+length])
    data = memoryview(blob)[28+length:]
    parts = {}
    for node in meta["nodes"]:
        name = node["name"]
        require(name not in parts and set(node) == {"name", "mesh"}, f"unexpected node {name}")
        [primitive] = meta["meshes"][node["mesh"]]["primitives"]
        material = meta["materials"][primitive["material"]]
        if edit is not None and name in PAINT:
            rough = material.get("pbrMetallicRoughness", {}).get("roughnessFactor", 1.0)
            expected = 0.36 + edit / 1000
            require(material.get("name") == "DeepTeal" and abs(rough-expected) <= 1e-6,
                    f"edit {edit}: {name} expected DeepTeal roughness {expected:.6f}, got {rough}")
        digest = hashlib.sha256(json.dumps(material, sort_keys=True).encode())
        attrs = primitive["attributes"]
        require(set(attrs) >= {"NORMAL", "POSITION", "TEXCOORD_0"}, f"missing attributes for {name}")
        for key, idx in sorted(dict(attrs, indices=primitive["indices"]).items()):
            a = meta["accessors"][idx]
            v = meta["bufferViews"][a["bufferView"]]
            require("byteStride" not in v and not a.get("byteOffset", 0), "expected flat fixture")
            start = v.get("byteOffset", 0)
            digest.update(f"{key}:{a['componentType']}:{a['type']}:{a['count']}".encode())
            chunk = data[start:start+v["byteLength"]]
            if edit is not None and name == "Lid.Handle" and key == "POSITION":
                require(a["componentType"] == 5126 and a["type"] == "VEC3" and "sparse" not in a
                        and len(chunk) == v["byteLength"] == 12*a["count"],
                        f"edit {edit}: expected packed Lid.Handle points")
                check_handle(list(struct.iter_unpack("<3f", chunk)), edit)
            digest.update(chunk)
        parts[name] = digest.hexdigest()
    lens = next(m for m in meta["materials"] if m["name"] == "Heat")
    require(lens["extensions"]["KHR_materials_emissive_strength"]["emissiveStrength"] == 6,
            "missing emission strength")
    if edit is not None:
        require(original is not None and parts.keys() == original.keys(), f"edit {edit}: changed part set")
        changed = {key for key in original if parts[key] != original[key]}
        require(changed == PAINT | {"Lid.Handle"}, f"edit {edit}: unexpected parts {sorted(changed)}")
    return parts


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="new output directory")
    parser.add_argument("--exercise", action="store_true", help="exercise edits and rollback in a new session")
    parser.add_argument("--edits", type=int, default=0, help="also compile N different roughness defaults")
    parser.add_argument("--reuse-source-session", action="store_true",
                        help="profile repeated source edits in one host, including its memory growth")
    args = parser.parse_args()
    if args.edits < 0 or ((args.edits or args.reuse_source_session) and not args.exercise):
        parser.error("use --exercise for a nonnegative edit count or a reused host")
    dest = args.output.resolve()
    dest.mkdir(parents=True)
    original = (Path(__file__).resolve().parents[1]/"examples/panel/panel.blood").read_text()
    base = dest/"source"/"panel.blood"
    base.parent.mkdir()
    base.write_text(original)
    host = os.environ.get("BA", "ba")
    os.environ["BAKU_GPU"] = "0"
    session = "panel" + os.urandom(5).hex()
    rows = []
    live = ["--session", session] if args.exercise else []
    pid = None

    def export(name, *arguments, src=base, expect_error=False, fresh=False, edit=None):
        nonlocal pid
        out = dest/(name+".glb")
        cmd = [host, "run", str(src), *([] if fresh else live), "--out", str(out), "--", *arguments]
        start = time.monotonic_ns()
        p = subprocess.run(cmd, capture_output=True, text=True, timeout=90)
        elapsed = (time.monotonic_ns()-start)/1e6
        if expect_error:
            failure = json.loads(p.stderr or p.stdout)["error"]
            details = failure["details"]
            require(p.returncode and not out.exists() and failure["code"] == "SCRIPT_ERROR"
                    and details["rolled_back"] and details["entry_invoked"]
                    and details["status_name"] == "BA_INVALID_HANDLE" and not details["trapped"],
                    "expected a deliberate failed edit with rollback")
            return
        if p.returncode:
            raise RuntimeError((p.stderr or p.stdout)[:2000])
        reply = json.loads(p.stdout)
        require(reply["ok"], "Baku rejected export")
        rss = None
        if live and not fresh:
            info = subprocess.run([host, "--session", session, "session.info"],
                                  timeout=10, capture_output=True, check=True)
            worker = json.loads(info.stdout).get("pid")
            if worker:
                pid = pid or worker
                require(pid == worker, "daemon restarted")
                status = Path(f"/proc/{pid}/status")
                if status.exists():
                    rss = int(status.read_text().split("VmRSS:", 1)[1].split()[0])
        parts = inspect(out, edit, first if edit is not None else None)
        row = dict(edit=name, parts=len(parts), wall_ms=round(elapsed, 3), rss_kib=rss,
                   host="session" if live and not fresh else "fresh",
                   cache_hit=reply["blood"]["cache_hit"],
                   sha256=hashlib.sha256(out.read_bytes()).hexdigest(), **reply["elapsed_ms"])
        rows.append(row)
        print(json.dumps(row), flush=True)
        return parts

    try:
        first = export("panel")
        require(len(first) == 152, f"unexpected part count {len(first)}")
        if live:
            tuned = export("tune", "parameter_edit=true", "hinge=-0.529", "rough=0.28", "seal=0.054")
            for part in ("Frame.Pin0", "Frame.VSeal1", "Lid.Plate"):
                require(first[part] != tuned[part], f"{part} did not change")
            require(first["Frame.Back"] == tuned["Frame.Back"], "unrelated material changed")
            export("bad", "parameter_edit=true", "hinge=-0.542", "reject=true", expect_error=True)
            require(tuned == export("after", "snapshot=true"), "rollback failed")
            require(rows[-2]["sha256"] == rows[-1]["sha256"], "rollback changed export bytes")
        revised = export("revision", "revision=2", "parameter_edit=true")
        require(len(revised) == 144 and "Lid.Handle" not in revised and "Lid.Replacement" in revised,
                "handle replacement failed")
        for name, digest in first.items():
            if not name.startswith("Lid."):
                require(revised.get(name) == digest, f"unexpected change to {name}")
        if live:
            undo = export("undo", "parameter_edit=true")
            require(first == undo, f"undo differs: {[k for k,v in first.items() if undo.get(k) != v][:8]}")
            for i in range(args.edits):
                src = dest/str(i)/"panel.blood"
                src.parent.mkdir()
                src.write_text(edit_source(original, i))
                export(f"edit{i:03}", src=src, fresh=not args.reuse_source_session, edit=i)
            require(first == export("restore"), "restore differs")
    finally:
        if live:
            result = subprocess.run([host, "--session", session, "session.shutdown"],
                                    capture_output=True, timeout=30, check=True)
            require(json.loads(result.stdout)["exited"], "session did not exit")
    if live:
        require(first == export("rebuild", fresh=True), "fresh export differs")
        require(rows[0]["sha256"] == rows[-1]["sha256"], "fresh bytes differ")
        timings = [r["wall_ms"] for r in rows if r["edit"].startswith("edit")]
        if timings:
            print(f"Compiled edits median {statistics.median(timings):.1f} ms")
    (dest/"report.json").write_text(json.dumps(rows, indent=2)+"\n")
    if not live:
        root = Path(__file__).resolve().parents[1]
        inputs = ["examples/panel/panel.blood", "tools/author-panel.py"]
        def manifest(base_dir, filenames):
            return "".join(f"{hashlib.sha256((base_dir/name).read_bytes()).hexdigest()}  {name}\n"
                           for name in filenames)
        require((root/inputs[0]).read_text() == original, "source changed during export")
        (dest/"inputs.sha256").write_text(manifest(root, inputs))
        (dest/"assets.sha256").write_text(manifest(dest, ["panel.glb", "revision.glb"]))


if __name__ == "__main__":
    main()
