"""Small glTF material and instance fixture using only original samples."""
from pathlib import Path
import json
import struct
import sys
import zlib


def chunk(kind, payload):
    return (struct.pack(">I", len(payload)) + kind + payload +
            struct.pack(">I", zlib.crc32(kind+payload)))


def png(rgb, gamma):
    # The exact stored bytes must survive even when the PNG contains a transfer tag.
    pixels = bytes([0, *rgb, *rgb])*2
    return (b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR", struct.pack(">IIBBBBB", 2,2,8,2,0,0,0)) +
            chunk(b"gAMA", struct.pack(">I", gamma)) +
            chunk(b"IDAT", zlib.compress(pixels)) + chunk(b"IEND", b""))


def glb(duplicate=False, padding=2048):
    buffer = bytearray()
    views, arrays, meshes, nodes, images = [], [], [], [], []

    def block(data):
        buffer.extend(bytes(-len(buffer)%4))
        views.append(dict(buffer=0, byteOffset=len(buffer), byteLength=len(data)))
        buffer.extend(data)
        return len(views)-1

    def attribute(width, items):
        view = block(struct.pack(f"<{len(items)}f", *items))
        arrays.append(dict(bufferView=view, type=f"VEC{width}", count=len(items)//width,
                           componentType=5126))
        return len(arrays)-1

    pos = attribute(3, [-.4,-.4,0, .4,-.4,0, .4,.4,0, -.4,.4,0])
    arrays[pos].update(min=[-.4,-.4,0],max=[.4,.4,0])
    normal = attribute(3, [0,0,1]*4)
    tangent = attribute(4, [1,0,0,-1]*4)
    uv = attribute(2, [0,1,1,1,1,0,0,0])
    tint = [.048,.154,.19]
    rgb = attribute(3, tint*4)
    rgba = attribute(4, (tint+[1])*4)
    indices = len(arrays)
    arrays.append(dict(bufferView=block(struct.pack("<6H",0,1,2,0,2,3)),type="SCALAR",count=6,componentType=5123))
    for color,gamma in [((224,199,128),45455),((128,128,255),100000),((255,121,53),100000)]:
        images.append(dict(bufferView=block(png(color,gamma)),mimeType="image/png"))
    materials = [{} for _ in range(padding)]
    for i in range(3):
        factors = [1,1,1,1] if i==1 else [*tint,1]
        m = dict(baseColorFactor=factors, baseColorTexture=dict(index=0), metallicRoughnessTexture=dict(index=2),
                 metallicFactor=.54,roughnessFactor=.68)
        materials.append(dict(pbrMetallicRoughness=m,normalTexture=dict(index=1,scale=.85),
                              emissiveFactor=[.05,.07,.1],emissiveTexture=dict(index=0)))
        attrs = dict(POSITION=pos,NORMAL=normal,TANGENT=tangent,TEXCOORD_0=uv)
        if i:
            attrs["COLOR_0"] = rgb if i==1 else rgba
        meshes.append(dict(primitives=[dict(attributes=attrs,indices=indices,material=padding+i)]))
    for i, name in enumerate(["factor","vertex","both","mirrored"]):
        key = "factor" if duplicate and i==1 else name
        nodes.append(dict(name="Tile."+name,mesh=i%3,translation=[i-1.5,0,0],
                          scale=[-1 if i==3 else 1,1,1],extras=dict(breakwater_id=key)))
    metadata = dict(asset=dict(version="2.0"),scene=0,scenes=[dict(nodes=[0,1,2,3])],
                    nodes=nodes,meshes=meshes,materials=materials,accessors=arrays,bufferViews=views,
                    buffers=[dict(byteLength=len(buffer))],images=images,
                    textures=[dict(source=i,sampler=0) for i in range(3)],
                    samplers=[dict(minFilter=9729,magFilter=9729,wrapS=10497,wrapT=33071)])
    manifest = json.dumps(metadata,separators=(",",":")).encode()
    manifest += b" "*(-len(manifest)%4)
    buffer.extend(bytes(-len(buffer)%4))
    return (struct.pack("<4sIII4s",b"glTF",2,28+len(manifest)+len(buffer),len(manifest),b"JSON") +
            manifest+struct.pack("<I4s",len(buffer),b"BIN\0")+buffer)


if __name__ == "__main__":
    dest=Path(sys.argv[1])
    dest.mkdir(exist_ok=True)
    for name, data in [("tint",glb()),("duplicate",glb(True)),("small",glb(False,0))]:
        with (dest/(name+".glb")).open("xb") as out:
            out.write(data)
