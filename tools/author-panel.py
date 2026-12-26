"""Author the neutral test assembly and optionally exercise a persistent session."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import statistics
import struct
import subprocess
import time


def require(condition, explanation):
    if not condition:
        raise ValueError(explanation)


def inspect(path):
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
        digest = hashlib.sha256(json.dumps(material, sort_keys=True).encode())
        attrs = primitive["attributes"]
        require(set(attrs) >= {"NORMAL", "POSITION", "TEXCOORD_0"}, f"missing attributes for {name}")
        for key, idx in sorted(dict(attrs, indices=primitive["indices"]).items()):
            a = meta["accessors"][idx]
            v = meta["bufferViews"][a["bufferView"]]
            require("byteStride" not in v and not a.get("byteOffset", 0), "expected flat fixture")
            start = v.get("byteOffset", 0)
            digest.update(f"{key}:{a['componentType']}:{a['type']}:{a['count']}".encode())
            digest.update(data[start:start+v["byteLength"]])
        parts[name] = digest.hexdigest()
    lens = next(m for m in meta["materials"] if m["name"] == "Heat")
    require(lens["extensions"]["KHR_materials_emissive_strength"]["emissiveStrength"] == 6,
            "missing emission strength")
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

    def export(name, *arguments, src=base, expect_error=False, fresh=False):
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
        parts = inspect(out)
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
                changed = original.replace('arg_f32("rough",0.335)', f'arg_f32("rough",{0.36+i/1000:.5f})')
                src.write_text(changed.replace("0.033,0.42)?",f"{0.034+i/10000:.5f},0.42)?"))
                edit = export(f"edit{i:03}", src=src, fresh=not args.reuse_source_session)
                require(edit["Lid.Plate"] != first["Lid.Plate"], "compiled edit missing")
                require(edit["Lid.Handle"] != first["Lid.Handle"], "dimension edit missing")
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
