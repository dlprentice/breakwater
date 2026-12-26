"""Supply missing Debian 13 development files in a new user-owned directory."""
from pathlib import Path, PurePosixPath
import hashlib
import json
import lzma
import os
import re
import subprocess
import sys
from datetime import datetime, timezone
from email.utils import parsedate_to_datetime

REPO = "https://deb.debian.org/debian/"
INDEX = "main/binary-amd64/Packages.xz"
HEADERS = """libepoxy-dev libsdl2-dev libglm-dev libpng-dev libjson-c-dev
libegl-dev libgl-dev libglx-dev libgles-dev libx11-dev libxau-dev libxdmcp-dev
libxcb1-dev x11proto-dev xtrans-dev""".split()
CLANG = "clang-18 libclang-common-18-dev libclang-cpp18 libllvm18".split()
RUNTIME = {"libSDL2.so": "libSDL2-2.0.so.0", "libepoxy.so": "libepoxy.so.0",
           "libpng16.so": "libpng16.so.16", "libjson-c.so": "libjson-c.so.5",
           "libstdc++.so": "libstdc++.so.6"}


def require(ok, explanation):
    if not ok:
        raise SystemExit(explanation)


def fields(paragraph):
    return dict(line.split(": ", 1) for line in paragraph.splitlines()
                if line and line[0] != " " and ": " in line)


def fetch(folder, name, source, digest=None):
    require(not PurePosixPath(source).is_absolute() and ".." not in source.split("/"), "unexpected path")
    path = folder / name
    subprocess.run(["curl", "--proto", "=https", "--proto-redir", "=https", "-fsSL", "--retry", "2",
                    "--connect-timeout", "20", "--max-time", "360", "-o", str(path), REPO+source], check=True)
    if digest:
        with path.open("rb") as f:
            require(hashlib.file_digest(f, "sha256").hexdigest() == digest, "mismatched "+name)
    return path


def packages(cache, names):
    key = Path("/usr/share/keyrings/debian-archive-keyring.pgp")
    if not key.is_file():
        key = key.with_suffix(".gpg")
    require(key.is_file(), "missing Debian archive keyring")
    signed = fetch(cache, "InRelease", "dists/trixie/InRelease")
    release = cache / "Release"
    subprocess.run(["sqv", "--keyring="+str(key), "--output="+str(release),
                    "--cleartext", str(signed)], check=True)
    header = release.read_text()
    metadata = fields(header)
    require(metadata.get("Codename") == "trixie", "wrong Debian suite")
    if "Valid-Until" in metadata:
        require(datetime.now(timezone.utc) < parsedate_to_datetime(metadata["Valid-Until"]),
                "expired Debian index")
    matches = re.findall(r"^ +([0-9a-f]{64}) +[0-9]+ +"+re.escape(INDEX)+r"$", header, re.M)
    require(len(matches) == 1, "missing or ambiguous package index checksum")
    index = fetch(cache, "Packages.xz", "dists/trixie/"+INDEX, matches[0])
    found = {}
    # Read only the requested paragraphs from the verified index.
    with lzma.open(index, "rt", encoding="utf-8") as f:
        for line in f:
            if not line.startswith("Package: "):
                continue
            name = line[9:].strip()
            if name not in names:
                continue
            paragraph = [line]
            for part in f:
                if part == "\n":
                    break
                paragraph.append(part)
            meta = fields("".join(paragraph))
            require(name not in found and meta.get("Architecture") in ("amd64", "all"),
                    "ambiguous or incorrect architecture for "+name)
            require(re.fullmatch(r"[0-9a-f]{64}", meta["SHA256"]) and
                    meta["Filename"].startswith("pool/main/"), "invalid metadata for "+name)
            found[name] = {k: meta[k] for k in ("Version", "Filename", "SHA256")}
    require(set(names) == set(found), f"missing packages {sorted(set(names)-set(found))}")
    return found


def main(prefix):
    require("VERSION_CODENAME=trixie" in Path("/etc/os-release").read_text().splitlines()
            and os.uname().machine == "x86_64", "the user-space dependency set targets Debian 13 amd64")
    lib = Path("/usr/lib/x86_64-linux-gnu")
    for runtime in RUNTIME.values():
        require((lib/runtime).is_file(), "base image lacks "+runtime)
    links = prefix / "links"
    cache = prefix / "debs"
    packages_dir = prefix / "pkgs"
    cache.mkdir()
    links.mkdir()
    packages_dir.mkdir()
    wanted = HEADERS + CLANG
    found = packages(cache, wanted)
    for name in wanted:
        item = found[name]
        print(name, item["Version"], flush=True)
        archive = fetch(cache, name+".deb", item["Filename"], item["SHA256"])
        subprocess.run(["dpkg-deb", "-x", str(archive), str(packages_dir)], check=True)
    for alias, runtime in RUNTIME.items():
        (links/alias).symlink_to(lib/runtime)
    (cache/"versions.json").write_text(json.dumps(found, indent=2, sort_keys=True)+"\n")


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve(strict=True))
