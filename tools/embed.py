"""Bundle the readable shaders into the static device library."""
from pathlib import Path
import sys

source, target = map(Path, sys.argv[1:])
common = (source/"common.glsl").read_text()
chunks = ["#pragma once", "namespace shader {"]
for path in sorted(source.iterdir()):
    if path.suffix not in {".vert", ".frag", ".comp"}:
        continue
    name = path.name.replace(".", "_")
    text = path.read_text().replace('#include "common.glsl"', common)
    if "#include" in text or ')SHADER"' in text:
        raise ValueError(path)
    chunks.append(f'inline constexpr char {name}[] = R"SHADER({text})SHADER";')
    if path.name=="scene.vert":
        version, body=text.split("\n",1)
        chunks.append(f'inline constexpr char mirror_vert[] = R"SHADER({version}\n#define MIRROR\n{body})SHADER";')
    if path.name=="scene.frag":
        version, body=text.split("\n",1)
        chunks.append(f'inline constexpr char local_frag[] = R"SHADER({version}\n#define LOCAL_LIGHTS\n{body})SHADER";')
chunks.append("}")
target.write_text("\n".join(chunks)+"\n")
