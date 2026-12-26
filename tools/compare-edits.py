"""Compare the same procedural source and evaluated parts across authoring strategies."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy

author = runpy.run_path(str(Path(__file__).with_name("author-panel.py")))
require = author["require"]
inspect = author["inspect"]


def receipts(root):
    entries = json.loads((root/"report.json").read_bytes())
    by_name = {row["edit"]: row for row in entries}
    require(len(by_name) == len(entries), f"duplicate export in {root}")
    return by_name


def verify(row, host, path):
    require(row and row.get("host") == host, f"{path}: expected {host} report")
    require(row.get("sha256") == hashlib.sha256(path.read_bytes()).hexdigest(), f"{path}: stale report")


def compare(fresh, retained, count):
    require(count>0,"expected edits")
    require(not fresh.samefile(retained), "expected distinct host folders")
    roots = (fresh, retained)
    reports = [receipts(root) for root in roots]
    base = (fresh/"source"/"panel.blood").read_text()
    require(base == (retained/"source"/"panel.blood").read_text(), "different source templates")
    original = [inspect(root/"panel.glb") for root in roots]
    require(original[0] == original[1], "different baseline panels")
    raw, changed = 0, 0
    for i in range(count):
        inputs=[(root/str(i)/"panel.blood").read_bytes() for root in (fresh,retained)]
        require(inputs[0] == inputs[1] == author["edit_source"](base, i).encode(), f"wrong source at edit {i}")
        paths=[root/f"edit{i:03}.glb" for root in (fresh,retained)]
        require(not paths[0].samefile(paths[1]), f"shared edit file at {i}")
        for rows, host, path in zip(reports, ("fresh", "session"), paths, strict=True):
            verify(rows.get(path.stem), host, path)
        raw+=paths[0].read_bytes()!=paths[1].read_bytes()
        a,b=(inspect(path, i, baseline) for path, baseline in zip(paths, original, strict=True))
        diff=sorted(key for key in set(a)|set(b) if a.get(key)!=b.get(key))
        if diff:
            print(json.dumps(dict(edit=i,changed=len(diff),examples=diff[:8])))
            changed+=1
    print(json.dumps(dict(edits=count,byte_differences=raw,part_differences=changed)),flush=True)
    require(changed==0,"retained source edits differ from fresh exports")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fresh",type=Path)
    parser.add_argument("retained",type=Path)
    parser.add_argument("count",type=int)
    args=parser.parse_args()
    compare(args.fresh,args.retained,args.count)
