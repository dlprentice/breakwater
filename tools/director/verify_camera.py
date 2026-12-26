"""Run with a freshly built panel camera on an assigned NVIDIA worker."""
from pathlib import Path
import sys
import shutil
from tempfile import TemporaryDirectory

from drive import Build, Camera, Session, Problem, fingerprint
from verify import verify


def profiles():
    base=dict(name="panel",version=1)
    for change in ({},dict(hit_schema=1),dict(hit_schema=2.0),dict(hit_schema=True),dict(hit_schema=3)):
        try:
            Camera.panel_profile(base|change)
        except Problem as problem:
            verify(problem.code=="incompatible_panel_camera" and
                   problem.detail["expected_hit_schema"]==2 and "camera.blood" in problem.detail["action"],problem)
        else:
            raise AssertionError(f"accepted incompatible camera {change}")
    verify(Camera.panel_profile(base|dict(hit_schema=2)),"matching panel")
    verify(not Camera.panel_profile(dict(name="other",version=1)),"other adapter needs panel fields")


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
    def step(op,**args):
        reply=session.respond(dict(op=op,**args))
        verify(reply["ok"],reply)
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
        step("mark",name="rest")
        # This same surface moves between material slots on the two exports.
        original=capture(hit=102,x=740,y=733)
        step("input",action="replace",ticks=1)
        step("step",ticks=1)
        other=capture(hit=102,x=740,y=733)
        for expected,row in enumerate((original,other),1):
            source="panel.glb" if expected==1 else "revision.glb"
            selected=row["selection"]
            verify(selected==dict(asset=2,revision=expected,source=source,sha256=camera.assets[source],
                                 prefix="Lid.",slot=4+expected,material="Brass"),selected)
        step("input",action="swing",ticks=70)
        step("step",ticks=70)
        marker=capture(hit=104)
        sight=marker["selection"]
        verify(marker["receipt"]["revision"]==2 and sight==dict(asset=4,revision=1,source="panel.glb",
               sha256=camera.assets["panel.glb"],prefix="Marker.",slot=11,material="Heat"),marker)
        for change in (lambda q,r:r.update(hit_revision=2,hit_source="revision.glb"),
                       lambda q,r:r.update(hit_asset=2),
                       lambda q,r:r.update(hit_revision=True),
                       lambda q,r:r.update(material=5),
                       lambda q,r:r.pop("hit_source")):
            alter(change)
            capture("wrong_render_receipt")
            restored=capture(same_as=marker["receipt"]["serial"],hit=104)
            verify(restored["selection"]==sight,"restarted camera changed its material")
            verify(restored["frame"]==marker["frame"],"restarted camera advanced time")
        step("restore",name="rest")
        back=capture(hit=102,x=740,y=733,same_as=original["receipt"]["serial"])
        verify(back["selection"]==original["selection"],"restore did not restore source")
        edge=capture(hit=101,x=0,y=0)
        verify(edge["selection"]["prefix"]=="Frame.","corner is part of the frame")
        # The panel fills the view. Test a miss separately at the receipt boundary.
        identify=session.renderer.panel.identify
        view=edge["frame"]["view"]
        none=dict(hit=0,hit_asset=0,hit_revision=0,hit_source="",material=0,depth=0.0)
        verify(identify(view,none) is None,"miss has a material")
        for fake in (dict(hit_asset=1),dict(hit_revision=1),dict(hit_source="panel.glb"),
                     dict(material=1),dict(depth=.1)):
            try:
                identify(view,none|fake)
            except Problem as problem:
                verify(problem.code=="wrong_render_receipt",problem)
            else:
                raise AssertionError(f"accepted malformed miss {fake}")
        print("PASS lid Brass 5 -> 6 -> 5, original Heat through revision 2, corner frame, synthetic misses and corrupted selection")
    finally:
        status=session.live.close()
        end=session.renderer.close()
    verify(status==0 and end==0,"unexpected close")
    print("PASS capture identity, rejected view, incomplete or stale receipts, truncated PNG and restart")


if __name__=="__main__":
    profiles()
    with TemporaryDirectory(prefix="bw-camera-") as tmp:
        check(Path(sys.argv[1]).resolve(),Path(tmp).resolve())
