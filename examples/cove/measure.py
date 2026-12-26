"""Measure changes in a band of water below the boat in a fixed view."""
from pathlib import Path
import numpy as np
from PIL import Image


def read(name):
    with Image.open(f"{name}.png") as im:
        assert im.size==(1920,1080)
        return np.asarray(im.convert("RGB"),dtype=np.int16)


def check():
    if not __debug__:
        raise RuntimeError('measurement requires Python assertions')
    for a,b in ((0,5),(1,4)):
        assert Path(f"shift-{a}.png").read_bytes()==Path(f"shift-{b}.png").read_bytes()
    base=read("shift-0")
    x=np.arange(751,1775)
    centres=[]
    swatches=[]
    for i in range(1,4):
        im=read(f"shift-{i}")
        delta=np.abs(im[956:1005,x]-base[956:1005,x]).mean(axis=(0,2))
        weight=np.maximum(0,delta-2)
        assert (weight>0).sum()>100
        centres.append(float(np.average(x,weights=weight)))
        swatches.append(im[654:1046,612:1832])
    print("centres of image differences below the hull in pixels",centres)
    assert min(np.diff(centres))>35
    Image.fromarray(np.uint8(np.vstack(swatches))).resize((915,882)).save("travel.png")
    regions={"hull":(slice(820,953),slice(850,1590)),"post":(slice(925,1078),slice(602,769))}
    for target,rect in regions.items():
        active=[]
        for i in range(8):
            on,off=read(f"foam-{i}")[rect],read(f"without-{i}")[rect]
            mask=(on-off).mean(axis=-1)>6.
            active.append(mask)
        stack=np.stack(active)
        visible=stack.any(axis=0)
        common=stack.all(axis=0)
        print(target,"range of active pixels",stack.sum(axis=(1,2)).min(),stack.sum(axis=(1,2)).max(),
              "persistently lit",int(common.sum()),"of",int(visible.sum()),"ever lit")
        assert visible.sum()>30
        assert common.sum()<visible.sum()*.25
    print("PASS moving reflection, exact return, water picks and foam changes")


if __name__=="__main__":
    check()
