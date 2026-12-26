"""Negative controls for two completed author-panel.py --exercise --edits runs."""
import io
import json
from pathlib import Path
import runpy
import struct
import sys
import tempfile

tools = Path(__file__).resolve().parents[1] / "tools"
author = runpy.run_path(str(tools / "author-panel.py"))
class Snapshot(io.BytesIO):
    def read_bytes(self):
        return self.getvalue()


inspect = author["inspect"]
comparison = runpy.run_path(str(tools / "compare-edits.py"))
compare = comparison["compare"]


def refused(operation, reason):
    try:
        operation()
    except ValueError as error:
        if reason in str(error):
            return
        raise
    raise AssertionError(f"accepted control: {reason}")


def chunk(blob):
    n = struct.unpack_from("<I", blob, 12)[0]
    return json.loads(blob[20:20+n]), n+28


def handle(blob):
    info, base = chunk(blob)
    node = next(p for p in info["nodes"] if p["name"]=="Lid.Handle")
    mesh = info["meshes"][node["mesh"]]["primitives"][0]
    data = info["accessors"][mesh["attributes"]["POSITION"]]
    view = info["bufferViews"][data["bufferView"]]
    start = base+view.get("byteOffset", 0)
    return slice(start, start+view["byteLength"])


def check(root, n):
    baseline = inspect(root/"panel.glb")
    first, second = (root/"edit000.glb").read_bytes(), (root/"edit001.glb").read_bytes()
    for i in range(1, n):
        refused(lambda: inspect(Snapshot(first), i, baseline), "roughness")
    refused(lambda: inspect(Snapshot(second), 0, baseline), "roughness")
    # Give the edit the right roughness and declared bounds but restore the
    # wrong position bytes. Then try the reverse. Neither may be accepted.
    for old, factor, problem in ((second, .034/.0341, "span"), (first, .0341/.034, "roughness")):
        mixed = bytearray(old)
        points = handle(old)
        # A change in radius can change the number of split UV vertices.
        # Keep this GLB's exact shape and strides while changing the radius.
        for offset in range(points.start, points.stop, 12):
            x, y, z = struct.unpack_from("<3f", old, offset)
            struct.pack_into("<3f", mixed, offset,
                             .561+(x-.561)*factor, y, .25+(z-.25)*factor)
        refused(lambda: inspect(Snapshot(mixed), 1, baseline), problem)
    points = handle(second)
    for height in (0.89, 1.31):
        collapsed = bytearray(second)
        for offset in range(points.start, points.stop, 12):
            struct.pack_into("<f", collapsed, offset+4, height)
        refused(lambda: inspect(Snapshot(collapsed), 1, baseline), "missing Lid.Handle ring")
    source = (root/"source"/"panel.blood").read_text()
    refused(lambda: author["edit_source"](source+source, 0), "expected one")
    refused(lambda: author["edit_source"](source.replace("0.033,0.42)?", ""), 0), "expected one")
    return n-1


if __name__=="__main__":
    fresh, live = map(Path, sys.argv[1:3])
    count = int(sys.argv[3])
    if count < 2:
        raise ValueError("need at least two edits")
    compare(fresh, live, count)
    refused(lambda: compare(fresh, fresh, count), "distinct host folders")
    refused(lambda: compare(live, fresh, count), "expected fresh report")
    # This is an alias in an isolated fixture. Leave both completed runs intact.
    with tempfile.TemporaryDirectory() as temp:
        alias = Path(temp)
        for name in ("source", "0", "report.json", "panel.glb"):
            (alias/name).symlink_to((live/name).resolve())
        (alias/"edit000.glb").symlink_to((fresh/"edit000.glb").resolve())
        refused(lambda: compare(fresh, alias, 1), "shared edit file")
    row = {"host":"fresh", "sha256":"0"*64}
    refused(lambda: comparison["verify"](row, "fresh", fresh/"edit000.glb"), "stale report")
    wrong = sum(check(folder, count) for folder in (fresh, live))
    print(f"PASS rejected {wrong} repeated outputs, transposed edits, single-field errors, collapsed rings, aliased outputs, bad receipts and broken substitutions")
