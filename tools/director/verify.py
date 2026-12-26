"""Probe a disposable source copy. Never edit the working game's files."""
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory
import time
import sys
import os

from drive import Build, Session, encode, decode

ROOT=Path(__file__).resolve().parent


def verify(ok,note):
    if not ok:
        raise RuntimeError(note)


def exercise(temp):
    for rel in ("workspace.blood","director/package.blood","director/session.blood",
                "panel/package.blood","panel/main.blood"):
        dest=temp/rel
        dest.parent.mkdir(exist_ok=True)
        shutil.copyfile(ROOT/rel,dest)
    os.chdir(temp)
    src=temp/"panel/main.blood"
    source=src.read_text()
    session=Session(Build(temp.parent,"panel.main"))
    def check(op,want=None,**kwargs):
        start=time.monotonic()
        reply=session.respond({"op":op,**kwargs})
        ms=round((time.monotonic()-start)*1000,3)
        verify(reply["ok"]==(want is None) and reply.get("error")==want,reply)
        print(op,"tick",reply["tick"],"sample",reply["sample"],ms,"ms",want or "accepted",flush=True)
        return reply.get("data")
    def change(a,b):
        verify(source.count(a)==1,"test source drift")
        src.write_text(source.replace(a,b))
    try:
        rest=check("mark",name="rest")
        wrong_type={**check("view")["view"],"attached":1}
        check("expect",path="view",value=wrong_type,want="expectation_failed")
        check("record")
        check("input",action="swing",ticks=60)
        check("until",path="view.angle",value=-45,cmp="<=",max=35)
        check("expect",want="expectation_failed",path="view.angle",value=-44)
        check("expect_event",event="clearance",actor=104,tick=29,sample=23999)
        check("expect_event",want="missing_event",event="motor",actor=103)
        check("get",want="unknown_field",path="view.missing")
        check("step",want="bad_count",ticks=True)
        check("input",want="unknown_action",action="swoop",ticks=6)
        check("input",want="wrong_fields",action="swing",tick=0)
        check("edit",want="rejected",path="lid.rate",value=120)
        check("edit",want="read_only",path="rail_mm",value=3)
        check("edit",want="different_type",path="lid.rate",value=True)
        before=check("hash")
        first=session.live
        change("s.lid.rate.to_i32()/30","s.lid.missing.to_i32()/30")
        check("reload",want="build_failed")
        verify(first is session.live and check("hash")==before,"bad build changed the worker")
        check("step",ticks=2)
        check("expect",path="view.angle",value=-48)
        change('name:"panel",version:1','name:"panel",version:2')
        check("reload",want="different_contract")
        change("s.lid.half_degrees.to_f64()*0.5","s.lid.half_degrees.to_f64()*0.4")
        check("reload",want="different_observation")
        verify(first is session.live,"wrong build swap")
        check("replay")
        # A clean, unexpected end of the owned child is enough to test recovery.
        verify(first.close()==0,"child did not close normally")
        check("get",want="restored_previous",path="view.angle")
        check("expect",path="view.angle",value=-48)
        check("replay")
        change("s.lid.rate.to_i32()/30","s.lid.rate.to_i32()/15")
        check("reload")
        verify(session.live.build!=first.build,"missing changed binary")
        check("step",ticks=2)
        check("expect",path="view.angle",value=-54)
        check("expect",path="view.rail_mm",value=900)
        check("undo_build")
        verify(session.live.build==first.build,"did not resume original executable")
        check("step",ticks=1)
        check("expect",path="view.angle",value=-55.5)
        check("restore",name="rest")
        verify(rest==check("hash"),"restore drift")
        check("input",action="swing",ticks=2)
        check("step",ticks=1)
        check("expect_event",event="motor",actor=102,sample=0)
        check("until",path="tick",value=1,max=1)
        check("expect_event",want="missing_event",event="motor")
        check("step",ticks=1)
        check("expect_event",want="missing_event",event="motor")
        check("step",ticks=1)
        check("expect",path="view.angle",value=-3)
        check("until",want="expectation_failed",path="view.angle",value=-5,max=2)
        check("expect",path="tick",value=5)
        check("record")
        for _ in range(300):
            verify(session.respond({"op":"step","ticks":1})["ok"],"long trace")
        check("replay")
        verify(session.live.close()==0,"normal exit")
        check("step",want="restored_previous",ticks=1)
        check("expect",path="tick",value=305)
        check("replay")
        check("restore",name="rest")
        for bad in ('if at.index==3 { s.rail_mm=1 } else { s.rail_mm=900 }',
                    'if at.index==3 { events.mark(at,"late",102,at.length) }'):
            anchor='if !s.lid.attached { return }'
            change(anchor,anchor+"\n    "+bad)
            check("reload")
            check("record")
            check("input",action="swing",ticks=20)
            check("step",ticks=2)
            safe=check("hash")
            check("step",ticks=4,want="restored_previous")
            verify(safe==check("hash"),"bad tick was committed")
            check("replay")
            check("undo_build")
            check("step",ticks=2)
            check("expect",path="view.angle",value=-6)
            check("restore",name="rest")
        src.write_text(source)
        service=temp/"director/session.blood"
        original=service.read_text()
        sign='if req.op=="close" {'
        # A worker that exits after restoring the correct state must not replace a live one.
        service.write_text(original.replace('if result==error("bad_event")',
                          'if req.op=="snapshot" { return }\n                if result==error("bad_event")'))
        early=session.respond({"op":"reload"})
        verify(early.get("error") in ("early_exit","child_closed"),early)
        verify(session.live.build==first.build,"accepted terminated candidate")
        # A missing close receipt must be visible even if the worker returns success.
        service.write_text(original.replace(sign,'if req.op=="close" { return }\n                '+sign))
        check("reload")
        check("undo_build",want="retirement_failed")
        verify(session.live.build==first.build and check("hash")==rest,"retirement lost live state")
        verify(len(list(temp.parent.glob("build-*")))<=2,"unbounded build storage")
        print("PASS source, checkpoint, edges, replay and worker recovery",flush=True)
    finally:
        session.live.close()
        os.chdir(ROOT)


def cli():
    commands=[{"op":"step","ticks":1},{"op":"expect_event","event":"absent"},{"op":"view"}]
    for more,lines in (([],2),(["--keep-going"],3)):
        p=subprocess.run([sys.executable,str(ROOT/"drive.py"),*more],cwd=ROOT,
                         input=b"".join(encode(q)+b"\n" for q in commands),
                         stdout=subprocess.PIPE,timeout=220)
        out=[decode(line) for line in p.stdout.splitlines()]
        verify(p.returncode==1 and len(out)==lines and out[1]["error"]=="missing_event",
               ("exit or missing marker",p.returncode,out))
    print("PASS missing marker exits nonzero for a successful game process")


if __name__=="__main__":
    with TemporaryDirectory(prefix="director-check-") as td:
        checkout=Path(td).resolve()/"checkout"
        checkout.mkdir()
        exercise(checkout)
    cli()
