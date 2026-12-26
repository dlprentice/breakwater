"""Four regions of a colour chart, authored in Blood and checked after upload."""
from pathlib import Path
import json
import struct
import subprocess
import os
import zlib

from tint import chunk

COLOURS=((231,173,121),(59,217,196),(219,85,95),(104,123,231))
TINT=(.048,.154,.19)


def write_texture(path):
    rows=[b"\x00"+bytes(COLOURS[j*2])*8+bytes(COLOURS[j*2+1])*8 for j in range(2)]
    path.write_bytes(b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",struct.pack(">IIBBBBB",16,16,8,2,0,0,0))
                     +chunk(b"IDAT",zlib.compress(rows[0]*8+rows[1]*8))+chunk(b"IEND",b""))


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def attributes(raw, binary, scene, index, dim):
    a=scene["accessors"][index]
    v=scene["bufferViews"][a["bufferView"]]
    require(a["componentType"]==5126 and a["count"]==4 and a["type"]==f"VEC{dim}"
            and v["buffer"]==0 and v["byteLength"]==16*dim and not a.get("byteOffset",0)
            and "byteStride" not in v and "sparse" not in a, "unexpected chart accessor layout")
    start=binary+v.get("byteOffset",0)
    return list(struct.iter_unpack("<"+"f"*dim,raw[start:start+16*dim]))


def generate(folder):
    source=Path(__file__).resolve().parent
    author=folder/"author"
    author.mkdir()
    scene=author/"chart.blood"
    scene.write_bytes((source/"paint.blood").read_bytes())
    texture=folder/"uv.png"
    write_texture(texture)
    dest=folder/"original.glb"
    proc=subprocess.run(["ba","run",str(scene),"--out",str(dest),"--","texture="+str(texture)],
                        stdout=subprocess.PIPE,check=True,timeout=120,env=dict(os.environ,BAKU_GPU="0"))
    require(json.loads(proc.stdout)["ok"],"Baku did not export the paint fixture")
    raw=dest.read_bytes()
    magic,version,size,n,chunk_id=struct.unpack_from("<4sIII4s",raw)
    require((magic,version,size,chunk_id)==(b"glTF",2,len(raw),b"JSON"),"invalid GLB header")
    scene=json.loads(raw[20:20+n])
    require({node["name"] for node in scene["nodes"]}=={f"Patch{i}" for i in range(4)}
            and len(scene["nodes"])==4,"missing or duplicated patch")
    for node in scene["nodes"]:
        i=int(node["name"][-1])
        [prim]=scene["meshes"][node["mesh"]]["primitives"]
        attrs=prim["attributes"]
        require("TEXCOORD_0" in attrs and ("COLOR_0" in attrs)==(i in (1,2)), "UV or colour missing")
        pos=attributes(raw,28+n,scene,attrs["POSITION"],3)
        uv=attributes(raw,28+n,scene,attrs["TEXCOORD_0"],2)
        require(set(uv)=={(0.,0.),(0.,1.),(1.,0.),(1.,1.)},"missing chart corners")
        for (x,y,z),(u,vv) in zip(pos,uv,strict=True):
            require(abs(x-(i-1.9+.8*u))<1e-6 and abs(y-(.4-.8*vv))<1e-6 and z==0,
                    "unexpected UV mapping")
        if i in (1,2):
            rgba=attributes(raw,28+n,scene,attrs["COLOR_0"],4)
            require(all(all(abs(a-b)<1e-6 for a,b in zip(vertex,(*TINT,1),strict=True))
                        for vertex in rgba),"incorrect linear colour")
        mat=scene["materials"][prim["material"]]
        require(mat["name"]==("Tint" if i in (0,2) else "White"),"unexpected material binding")
        pbr=mat["pbrMetallicRoughness"]
        require(pbr["baseColorFactor"]==[1,1,1,1],"expected the pinned dev-117 mapped factor")
        index=pbr["baseColorTexture"]["index"]
        image=scene["images"][scene["textures"][index]["source"]]
        v=scene["bufferViews"][image["bufferView"]]
        start=28+n+v.get("byteOffset",0)
        require(image["mimeType"]=="image/png" and raw[start:start+v["byteLength"]]==texture.read_bytes(),
                "missing or changed embedded colour chart")
    print("dev-117 albedo_map exported white factors. Checking vertex colour against an explicit factor.")
    # A second independent input for the renderer. Leave the authored GLB intact.
    [tile]=[m for m in scene["materials"] if m["name"]=="Tint"]
    tile["pbrMetallicRoughness"]["baseColorFactor"]=[*TINT,1]
    data=json.dumps(scene,separators=(",",":"),allow_nan=False).encode()
    data+=b" "*(-len(data)%4)
    header=struct.pack("<4sIII4s",magic,version,size-n+len(data),len(data),chunk_id)
    with (folder/"control.glb").open("xb") as f:
        f.write(header+data+raw[20+n:])


if __name__=="__main__":
    generate(Path.cwd())
