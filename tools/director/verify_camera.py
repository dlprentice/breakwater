"""Run with a freshly built panel camera on an assigned NVIDIA worker."""
from pathlib import Path
import sys
import shutil
from tempfile import TemporaryDirectory

from drive import Build, Camera, Session, fingerprint
from verify import verify


def check(camera_path,tmp):
    source=tmp/"working"
    source.mkdir()
    for n in (camera_path.name,"panel.glb","revision.glb"):
        shutil.copyfile(camera_path.parent/n,source/n)
    camera=Camera.stage(tmp,source/camera_path.name,["panel.glb","revision.glb"])
    verify(camera.exe.path!=camera_path and camera.assets=={
        n:fingerprint(camera_path.parent/n) for n in ("panel.glb","revision.glb")
    },"input identity")
    session=Session(Build(tmp,"panel.main"),camera,tmp)
    def capture(want=None,**args):
        reply=session.respond(dict(op="picture",**args))
        verify(reply["ok"]==(want is None) and reply.get("error")==want,reply)
        return reply.get("data")
    def alter(change):
        original=session.renderer.ask
        def reply(q):
            result=original(q)
            if q["op"]=="picture":
                change(q,result)
            return result
        session.renderer.ask=reply
    try:
        one=capture(hit=102)
        # The working copy may change once the isolated camera has started.
        shutil.copyfile(source/"revision.glb",source/"panel.glb")
        verify(fingerprint(source/"panel.glb")!=camera.assets["panel.glb"],"unchanged trial input")
        capture("rejected",camera=2)
        verify(camera.closed,"failed renderer stayed active")
        two=capture(same_as=1)
        verify(one["assets"]==two["assets"] and session.renderer is not camera,"new worker drifted")
        for change in (lambda q,r:r.pop("material"),lambda q,r:r.update(tick=False),
                       lambda q,r:r.update(serial=q["serial"]-1)):
            alter(change)
            capture("wrong_render_receipt")
            capture(same_as=1)
        def cut(q,_):
            # Fault injection on this test's output only. Retain no damaged pictures.
            with open(q["file"],"r+b") as f:
                f.seek(-4,2)
                f.truncate()
        alter(cut)
        capture("invalid_picture")
        capture(same_as=1)
        verify(session.live.view["sample"]==0 and session.live.view["tick"]==0,"time advanced")
    finally:
        status=session.live.close()
        end=session.renderer.close()
    verify(status==0 and end==0,"unexpected close")
    print("PASS capture identity, rejected view, incomplete or stale receipts, truncated PNG and restart")


if __name__=="__main__":
    with TemporaryDirectory(prefix="bw-camera-") as tmp:
        check(Path(sys.argv[1]).resolve(),Path(tmp).resolve())
