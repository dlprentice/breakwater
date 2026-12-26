"""A paused Blood rehearsal. Use from the workspace of a trusted game.

This authoring tool owns its child processes. The installed player needs neither
Python nor this protocol. No renderer, network listener or game clock lives here.
"""
import argparse
from dataclasses import dataclass
import hashlib
import json
import operator
import os
from pathlib import Path
import re
import select
import shutil
import subprocess
import struct
import sys
from tempfile import TemporaryDirectory
import time

LIMIT = 8 << 20
TEST = {"==":operator.eq, "!=":operator.ne, ">":operator.gt,
        ">=":operator.ge, "<":operator.lt, "<=":operator.le}


class Problem(Exception):
    def __init__(self, code, detail=None):
        super().__init__(code)
        self.code, self.detail = code, detail


def require(value, code, detail=None):
    if not value:
        raise Problem(code, detail)


def encode(obj):
    try:
        return json.dumps(obj, sort_keys=True, separators=(",",":"), allow_nan=False,
                          ensure_ascii=False).encode("utf-8")
    except (TypeError,ValueError,UnicodeError,RecursionError) as exc:
        raise Problem("invalid_json", str(exc)) from exc


def decode(raw):
    def distinct(items):
        obj = dict(items)
        require(len(obj) == len(items), "duplicate_key")
        return obj
    try:
        value = json.loads(raw, object_pairs_hook=distinct)
        encode(value)  # reject infinities, non-UTF8 text and non-JSON number extensions
        return value
    except (ValueError,UnicodeError,RecursionError) as exc:
        raise Problem("invalid_json",str(exc)) from exc


def digest(value):
    return hashlib.sha256(encode(value)).hexdigest()


def integer(n, lo=0, hi=100000):
    return type(n) is int and lo <= n <= hi


def field(obj, path):
    require(isinstance(path,str) and path, "expected_field")
    for key in path.split("."):
        require(isinstance(obj,dict) and key in obj, "unknown_field",path)
        obj=obj[key]
    return obj


def matches(obj, command):
    value=field(obj,command["path"])
    op=command.get("cmp","==")
    require(isinstance(op,str) and op in TEST, "unknown_comparison")
    wanted=command["value"]
    numbers=type(value) in (int,float) and type(wanted) in (int,float)
    require(numbers or (type(value) is type(wanted) and op in ("==","!=")),
            "incompatible_values",{"actual":value,"expected":wanted})
    if isinstance(value,(dict,list)):
        return TEST[op](encode(value),encode(wanted))
    return TEST[op](value,wanted)


def fingerprint(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f,"sha256").hexdigest()


@dataclass(frozen=True)
class Image:
    path: Path
    sha: str


class Build:
    """Every build has its own output. Existing processes keep their old executable."""
    def __init__(self, directory, entry):
        require(re.fullmatch(r"[A-Za-z_]\w*(\.[A-Za-z_]\w*)+",entry), "bad_entry")
        self.directory=Path(directory)
        self.entry=entry
        self.serial=0

    def compile(self):
        self.serial+=1
        exe=self.directory/f"build-{self.serial}"
        env=dict(os.environ, BLOOD_CACHE_DIR=str(self.directory/"cache"))
        try:
            result=subprocess.run(["blood","build",self.entry,"--release","-o",str(exe)],
                    env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=180)
        except (OSError,subprocess.TimeoutExpired) as exc:
            raise Problem("build_failed",str(exc)) from exc
        require(result.returncode==0 and exe.is_file(),"build_failed",
                result.stdout.decode("utf-8","replace")[-2400:])
        return Image(exe,fingerprint(exe))

    def discard(self, image):
        if image and image.path.parent==self.directory:
            image.path.unlink(missing_ok=True)


class Peer:
    def __init__(self, exe, cwd=None):
        self.exe=exe
        self.build=exe.sha
        require(fingerprint(exe.path)==exe.sha,"wrong_build",exe.sha)
        self.closed=False
        self.p=subprocess.Popen([str(exe.path)],stdin=subprocess.PIPE,stdout=subprocess.PIPE,
                                cwd=cwd,bufsize=0)
        try:
            os.set_blocking(self.p.stdin.fileno(), False)
            os.set_blocking(self.p.stdout.fileno(), False)
            self.start()
        except BaseException:
            self.close()
            raise

    def close(self):
        if self.closed:
            return self.exit
        self.closed=True
        try:
            acknowledged=(self.p.poll() is None and
                          self.ask({"op":"close"})=={"ok":True,"closing":True})
        except Problem:
            acknowledged=False
        self.p.stdin.close()
        try:
            self.p.wait(timeout=1)
        except subprocess.TimeoutExpired:
            self.p.terminate()
            try:
                self.p.wait(timeout=1)
            except subprocess.TimeoutExpired:
                self.p.kill()
                self.p.wait()
        self.p.stdout.close()
        self.exit=self.p.returncode or (0 if acknowledged else "missing_close_reply")
        return self.exit

    def ask(self,request):
        data=encode(request)+b"\n"
        require(len(data)<=LIMIT,"request_too_large")
        deadline=time.monotonic()+10
        def left():
            return max(0,deadline-time.monotonic())
        try:
            out=memoryview(data)
            while out:
                require(select.select([],[self.p.stdin],[],left())[1],"child_timeout")
                written=os.write(self.p.stdin.fileno(),out)
                require(written>0,"child_closed")
                out=out[written:]
            buf=bytearray()
            while True:
                require(select.select([self.p.stdout],[],[],left())[0],"child_timeout")
                block=os.read(self.p.stdout.fileno(),65536)
                require(block,"child_closed")
                buf.extend(block)
                require(len(buf)<=LIMIT,"reply_too_large")
                if b"\n" in block:
                    require(buf.endswith(b"\n") and buf.count(10)==1,"extra_reply")
                    payload=decode(buf)
                    require(isinstance(payload,dict),"bad_response")
                    if payload.get("ok") is False:
                        raise Problem("rejected",payload)
                    return payload
        except (OSError,ValueError) as exc:
            raise Problem("child_closed",str(exc)) from exc

class Child(Peer):
    def start(self):
        self.spec=self.ask({"op":"describe"})
        s=self.spec
        require(s.get("protocol")==1 and isinstance(s.get("name"),str) and s["name"]
                and integer(s.get("version"),1,2**32-1)
                and integer(s.get("hz_num"),1,1000000)
                and integer(s.get("hz_den"),1,s["hz_num"])
                and s["hz_num"]<=48000*s["hz_den"]
                and all(isinstance(s.get(k),list) and all(type(x) is str for x in s[k])
                        for k in ("edits","actions")), "bad_schema")
        self.apply({"op":"view"})

    def confirm(self):
        require(self.p.poll() is None,"early_exit",self.p.returncode)
        before=self.view
        self.apply({"op":"view"})
        require(digest(self.view)==digest(before),"drifting_view")

    def stamp(self,tick):
        return tick*48000*self.spec["hz_den"]//self.spec["hz_num"]

    def apply(self,req):
        result=self.ask(req)
        tick=result.get("tick")
        require(result.get("ok") is True and integer(tick,0,10**12)
                and type(result.get("sample")) is int and result["sample"]==self.stamp(tick)
                and isinstance(result.get("view"),dict)
                and isinstance(result.get("events"),list),"bad_response")
        previous=self.view["tick"] if hasattr(self,"view") else 0
        if req["op"]!="restore":
            require(tick==previous+req.get("ticks",0)*(req["op"]=="step"),"wrong_tick")
        for event in result["events"]:
            require(isinstance(event,dict) and isinstance(event.get("event"),str)
                    and event["event"] and integer(event.get("actor"),1,2**64-1)
                    and req["op"]=="step" and integer(event.get("tick"),previous,tick-1)
                    and integer(event.get("sample"),self.stamp(event["tick"]),
                                self.stamp(event["tick"]+1)-1),"wrong_event")
        if req["op"]=="snapshot":
            require(isinstance(result.get("state"),str),"no_checkpoint")
        else:
            require("state" not in result,"unexpected_checkpoint")
        self.view={k:result[k] for k in ("tick","sample","view")}
        return result

    def snapshot(self):
        before=self.view
        state=decode(self.apply({"op":"snapshot"})["state"])
        require(isinstance(state,dict) and isinstance(state.get("game"),dict)
                and state.get("spec")==self.spec
                and state.get("tick")==before["tick"] and before==self.view,
                "bad_checkpoint")
        require(len(encode({"op":"restore","state":encode(state).decode()}))<LIMIT,
                "checkpoint_too_large")
        return state

    def load(self, state):
        self.apply({"op":"restore","state":encode(state).decode()})
        require(digest(self.snapshot())==digest(state),"restore_changed_state")

class PanelMaterials:
    """Neutral panel adapter. An index is local to one original GLB."""
    groups = {101:(1,"Frame."),102:(2,"Lid."),103:(3,"Cover."),104:(4,"Marker.")}

    def __init__(self,folder,assets):
        self.slots={}
        self.assets=assets
        for name in ("panel.glb","revision.glb"):
            require(name in assets, "bad_asset_list", name)
            data=(folder/name).read_bytes()
            require(hashlib.sha256(data).hexdigest()==assets[name] and len(data)>=20,
                    "changed_renderer_inputs",name)
            magic,version,total,length,kind=struct.unpack_from("<4sIII4s",data)
            require((magic,version,total,kind)==(b"glTF",2,len(data),b"JSON")
                    and 0<length<=total-20,"bad_panel_glb",name)
            glb=decode(data[20:20+length])
            try:
                for key,prefix in self.groups.values():
                    if name=="revision.glb" and key!=2:
                        continue
                    slots={}
                    for node in glb["nodes"]:
                        if not node["name"].startswith(prefix):
                            continue
                        index=node["mesh"]
                        require(integer(index,0,len(glb["meshes"])-1),"bad_panel_mesh",name)
                        for primitive in glb["meshes"][index]["primitives"]:
                            i=primitive["material"]
                            require(integer(i,0,len(glb["materials"])-1),"bad_panel_slot",name)
                            title=glb["materials"][i]["name"]
                            require(type(title) is str and title,"bad_panel_material",name)
                            slots[i+1]=title
                    require(slots,"missing_panel_group",prefix)
                    self.slots[name,key]=slots
            except (TypeError,KeyError,AttributeError,IndexError) as exc:
                raise Problem("bad_panel_glb",name) from exc

    def identify(self,view,row):
        # The simulation tracks the lid. A pick can hit the original marker
        # through a different lid revision, even at the very same screen point.
        hit=row["hit"]
        asset,rev,source=row.get("hit_asset"),row.get("hit_revision"),row.get("hit_source")
        require(integer(asset,0,4) and integer(rev,0,2),"wrong_render_receipt",row)
        if not hit:
            require((asset,rev,source,row["material"],row["depth"])==(0,0,"",0,0),
                    "wrong_render_receipt",row)
            return None
        require(hit in self.groups and (hit!=102 or view.get("attached") is True),
                "wrong_render_receipt",row)
        expected,prefix=self.groups[hit]
        version=view.get("revision") if expected==2 else 1
        name="revision.glb" if expected==2 and version==2 else "panel.glb"
        materials=self.slots[name,expected]
        require((asset,rev,source)==(expected,version,name) and row["depth"]>0
                and row["material"] in materials,"wrong_render_receipt",row)
        return dict(asset=asset,revision=rev,source=name,sha256=self.assets[name],prefix=prefix,
                    slot=row["material"],material=materials[row["material"]])


class Camera(Peer):
    """Optional persistent drawing client, fed the current observation on demand."""
    @staticmethod
    def panel_profile(info):
        # The camera's result can change without changing simulation checkpoints.
        if (info["name"],info["version"])!=("panel",1):
            return False
        require(integer(info.get("hit_schema"),2,2),"incompatible_panel_camera",
                {"expected_hit_schema":2,"received":info.get("hit_schema"),
                 "action":"Rebuild camera.blood from the same Director source as drive.py."})
        return True

    @classmethod
    def stage(cls,tmp,exe,names):
        # Load only the declared files from this frozen copy. Hashing the live
        # asset paths after the renderer has read them could mislabel a picture.
        root=Path(tmp)/"camera"
        root.mkdir()
        for name in names:
            require(name and name==Path(name).name and name not in ("..",exe.name)
                    and not (root/name).exists(),"bad_asset",name)
            shutil.copyfile(exe.parent/name,root/name)
            (root/name).chmod(0o400)
        target=root/exe.name
        shutil.copyfile(exe,target)
        target.chmod(0o500)
        staged={name:fingerprint(root/name) for name in names}
        camera=cls(Image(target,fingerprint(target)),cwd=root)
        if camera.assets!=staged:
            camera.close()
            raise Problem("wrong_asset_list",camera.info["inputs"])
        return camera

    def start(self):
        self.info=self.ask({"op":"describe"})
        require(integer(self.info.get("protocol"),1,1) and self.info.get("ok") is True and
                integer(self.info.get("version"),1,2**32-1) and
                isinstance(self.info.get("name"),str) and self.info["name"] and
                integer(self.info.get("width"),1,16384) and integer(self.info.get("height"),1,16384)
                and type(self.info.get("device")) is str and self.info["device"]
                and isinstance(self.info.get("inputs"),list), "bad_renderer")
        panel=self.panel_profile(self.info)
        self.assets={}
        for filename in self.info["inputs"]:
            require(isinstance(filename,str) and filename and filename==Path(filename).name and
                    filename not in self.assets, "bad_asset")
            self.assets[filename]=fingerprint(self.exe.path.parent/filename)
        self.panel=None
        if panel:
            self.panel=PanelMaterials(self.exe.path.parent,self.assets)

    def draw(self,worker,cmd,path,serial):
        frame=worker.view
        require(self.info.get("name")==worker.spec["name"] and
                self.info.get("version")==worker.spec["version"],"incompatible_renderer")
        w,h=self.info["width"],self.info["height"]
        x,y=cmd.get("x",w//2),cmd.get("y",h//2)
        camera=cmd.get("camera",0)
        require(integer(x,0,w-1) and integer(y,0,h-1) and integer(camera,0,255),
                "invalid_viewport")
        body=dict(op="picture",serial=serial,file=str(path),camera=camera,x=x,y=y,**frame)
        require(not path.exists(),"occupied_output",str(path))
        response=self.ask(body)
        same_fields={k:body[k] for k in ("serial","tick","sample","camera","x","y")}
        if "revision" in frame["view"]:
            same_fields["revision"]=frame["view"]["revision"]
        require(response.get("ok") is True
                and all(type(response.get(k)) is type(v) and response[k]==v for k,v in same_fields.items())
                and integer(response.get("hit"),0,2**64-1)
                and integer(response.get("material"),0,2**32-1)
                and type(response.get("depth")) in (int,float) and 0<=response["depth"]<=1,
                "wrong_render_receipt",response)
        if self.panel:
            selection=self.panel.identify(frame["view"],response)
        require(path.is_file(),"missing_picture",str(path))
        try:
            from PIL import Image as Png
            # Pillow can finish decoding the IDAT stream without the final chunk.
            with path.open("rb") as f:
                f.seek(-12,os.SEEK_END)
                require(f.read()==b"\0\0\0\0IEND\xaeB\x60\x82","invalid_picture",str(path))
            with Png.open(path) as image:
                require(image.format=="PNG" and image.size==(w,h),"wrong_picture",str(path))
                image.verify()
            with Png.open(path) as image:
                image.load()
        except (OSError,ValueError,ImportError,SyntaxError,EOFError) as exc:
            raise Problem("invalid_picture",str(exc)) from exc
        proof=dict(frame=frame,image=str(path),sha256=fingerprint(path),camera=self.info,
                   renderer=self.build,assets=self.assets,receipt=response)
        if self.panel:
            proof["selection"]=selection
        require("hit" not in cmd or response["hit"]==cmd["hit"],"unexpected_pick",proof)
        return proof


# Required and optional fields for the JSONL command surface.
COMMANDS={
    "picture": ("","camera x y hit same_as different_from"), "describe": ("", ""), "view": ("", ""), "get": ("path",""),
    "input": ("action ticks",""), "step": ("ticks",""),
    "expect": ("path value","cmp"), "until": ("path value max","cmp"),
    "expect_event": ("event","actor tick sample"), "hash": ("",""),
    "mark": ("name",""), "restore": ("name",""), "edit": ("path value",""),
    "record": ("",""), "replay": ("",""), "reload": ("",""), "undo_build": ("","")
}


def validate(cmd):
    require(isinstance(cmd,dict) and isinstance(cmd.get("op"),str),"expected_command")
    op=cmd["op"]
    require(op in COMMANDS,"unknown_operation",op)
    required,optional=(set(names.split()) for names in COMMANDS[op])
    require(required<=cmd.keys() and cmd.keys()<=required|optional|{"op"},
            "wrong_fields",COMMANDS[op])
    for key in ("name","path","event","action"):
        if key in cmd:
            require(isinstance(cmd[key],str) and 0<len(cmd[key])<=256,"bad_"+key)
    if "ticks" in cmd:
        require(integer(cmd["ticks"],0 if op=="input" else 1),"bad_count")
    if "max" in cmd:
        require(integer(cmd["max"],1,10000),"bad_limit")
    for key in ("tick","sample","actor","hit"):
        if key in cmd:
            require(integer(cmd[key],int(key=="actor"),2**64-1),"bad_"+key)
    return op


class Session:
    """A checkpoint and bounded journal recover a failed child without replaying the bad command."""
    def __init__(self, compiler, renderer=None, pictures=None):
        self.renderer=renderer
        self.pictures=pictures
        self.sequence=0
        self.image_hashes={}
        self.compiler=compiler
        self.live=Child(compiler.compile())
        self.previous=None
        self.journal=[]
        self.recording=None
        self.marks={}
        self.events=[]
        self.broken=False
        try:
            self.base=self.live.snapshot()
        except BaseException:
            self.live.close()
            raise

    def candidate(self, exe, state, orders=()):
        try:
            worker=Child(exe)
        except OSError as exc:
            raise Problem("start_failed",str(exc)) from exc
        try:
            require(worker.spec==self.live.spec,"different_contract")
            worker.load(state)
            for i,(command,expected) in enumerate(orders):
                actual=digest(worker.apply(command))
                require(actual==expected,"replay_diverged",
                        {"order":i,"expected":expected,"actual":actual,"build":exe.sha})
            worker.confirm()
            return worker
        except BaseException:
            worker.close()
            raise

    def replace(self,exe,state,match):
        worker=self.candidate(exe,state)
        if match and digest(worker.view)!=digest(self.live.view):
            worker.close()
            raise Problem("different_observation",{"candidate":exe.sha,"actual":worker.view,
                                                   "expected":self.live.view})
        old,self.live=self.live,worker
        self.base=state
        self.journal=[]
        self.recording=None
        self.events=[]
        prior=self.previous
        if match:
            self.previous=old.exe
        status=old.close()
        failure={"status":status,"applied":True,"active":worker.build,"retired":old.build}
        if match and prior and prior not in (exe,self.previous):
            try:
                self.compiler.discard(prior)
            except OSError as exc:
                raise Problem("cleanup_failed",{**failure,"detail":str(exc)}) from exc
        require(status==0,"retirement_failed",failure)

    def recover(self,problem):
        try:
            worker=self.candidate(self.live.exe,self.base,self.journal)
        except (Problem,OSError) as exc:
            self.broken=True
            raise Problem("recovery_failed",{"cause":str(exc),"detail":getattr(exc,"detail",None),
                                             "build":self.live.build}) from problem
        old,self.live=self.live,worker
        status=old.close()
        raise Problem("restored_previous",{"cause":problem.code,"detail":problem.detail,
                                           "retired_status":status}) from problem

    def state(self):
        try:
            return self.live.snapshot()
        except Problem as exc:
            self.recover(exc)

    def run(self,cmd):
        # Save only compact inputs and response digests between checkpoints.
        if len(self.journal)>=256:
            self.base=self.state()
            self.journal=[]
        if self.recording is not None:
            require(len(self.recording[1])<65536,"recording_full")
        try:
            result=self.live.apply(cmd)
        except Problem as exc:
            self.recover(exc)
        record=cmd.copy(),digest(result)
        self.journal.append(record)
        if self.recording is not None:
            self.recording[1].append(record)
        self.events=result["events"]
        return result

    def execute(self,cmd):
        require(not self.broken,"recovery_failed")
        op=validate(cmd)
        try:
            if op in ("get","view","picture","describe","expect","expect_event","until"):
                self.live.confirm()
            else:
                require(self.live.p.poll() is None,"early_exit",self.live.p.returncode)
        except Problem as exc:
            self.recover(exc)
        if op=="describe":
            return dict(spec=self.live.spec,commands=COMMANDS,
                        renderer=self.renderer.info if self.renderer else None)
        if op=="picture":
            require(self.renderer is not None,"no_renderer")
            for key in ("same_as","different_from"):
                if key in cmd:
                    require(type(cmd[key]) is int and cmd[key] in self.image_hashes,
                            "unknown_picture",cmd[key])
            if self.renderer.closed:
                exe=self.renderer.exe
                new=Camera(exe,cwd=exe.path.parent)
                if new.info!=self.renderer.info or new.assets!=self.renderer.assets:
                    new.close()
                    raise Problem("changed_renderer_inputs")
                self.renderer=new
            self.sequence+=1
            path=self.pictures/f"capture-{self.sequence:04d}.png"
            try:
                proof=self.renderer.draw(self.live,cmd,path,self.sequence)
            except (Problem,OSError):
                self.renderer.close()
                raise
            sha=proof["sha256"]
            if "same_as" in cmd:
                require(sha==self.image_hashes[cmd["same_as"]],"picture_changed",proof)
            if "different_from" in cmd:
                require(sha!=self.image_hashes[cmd["different_from"]],"picture_unchanged",proof)
            self.image_hashes[self.sequence]=sha
            return proof
        if op=="view":
            return self.live.view
        if op=="get":
            return field(self.live.view,cmd["path"])
        if op=="input":
            require(cmd["action"] in self.live.spec["actions"],"unknown_action",cmd["action"])
            return self.run(cmd)
        if op=="step":
            return self.run(cmd)
        if op in ("expect","until"):
            count=0
            observed=[]
            if op=="until":
                self.events=[]
            while not matches(self.live.view,cmd):
                require(count<cmd.get("max",0),"expectation_failed",
                        dict(actual=field(self.live.view,cmd["path"]),steps=count))
                observed.extend(self.run(dict(op="step",ticks=1))["events"])
                self.events=observed
                count+=1
                if len(observed)>4096:
                    self.events=[]
                    raise Problem("too_many_events")
            return dict(steps=count,actual=field(self.live.view,cmd["path"]),events=observed)
        if op=="expect_event":
            for event in self.events:
                if all(event.get(k)==v for k,v in cmd.items() if k!="op"):
                    return event
            raise Problem("missing_event",cmd)
        if op=="hash":
            return digest(self.state())
        if op=="mark":
            name=cmd["name"]
            require(name not in self.marks,"existing_mark",name)
            require(len(self.marks)<64,"too_many_marks")
            self.marks[name]=self.state()
            return digest(self.marks[name])
        if op=="restore":
            require(cmd["name"] in self.marks,"missing_mark")
            self.replace(self.live.exe,self.marks[cmd["name"]],False)
            return self.live.view
        if op=="edit":
            key=cmd["path"]
            require(key in self.live.spec["edits"],"read_only",key)
            state=self.state()
            current=field(state["game"],key)
            require(type(current) is type(cmd["value"]),"different_type")
            prefix,_,name=key.rpartition(".")
            obj=field(state["game"],prefix) if prefix else state["game"]
            obj[name]=cmd["value"]
            self.replace(self.live.exe,state,False)
            return self.live.view
        if op=="record":
            self.recording=(self.state(),[])
            return digest(self.recording[0])
        if op=="replay":
            require(self.recording is not None and self.recording[1],"no_recording")
            origin,trace=self.recording
            expected=digest(self.state())
            worker=self.candidate(self.live.exe,origin,trace)
            try:
                require(digest(worker.snapshot())==expected,"different_final_state")
            finally:
                exit_code=worker.close()
            require(exit_code==0,"replay_exit",exit_code)
            return dict(state=expected,orders=len(trace))
        if op in ("reload","undo_build"):
            if op=="undo_build":
                require(self.previous is not None,"no_previous_build")
                exe=self.previous
            else:
                exe=self.compiler.compile()
            try:
                self.replace(exe,self.state(),True)
            finally:
                if exe not in (self.live.exe,self.previous):
                    try:
                        self.compiler.discard(exe)
                    except OSError as exc:
                        raise Problem("cleanup_failed",{"applied":False,"detail":str(exc)}) from exc
            return self.live.view
        raise Problem("unknown_operation",op)

    def respond(self,cmd):
        try:
            result={"ok":True,"data":self.execute(cmd)}
        except Problem as exc:
            result={"ok":False,"error":exc.code,"detail":exc.detail}
        except OSError as exc:
            result={"ok":False,"error":"io_failure","detail":str(exc)}
        return {**result,"tick":self.live.view["tick"],"sample":self.live.view["sample"],
                "build":self.live.build}


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--entry",default="panel.main",help="Blood package entry in the working directory")
    parser.add_argument("--keep-going",action="store_true",help="continue reporting after errors, still exit nonzero")
    parser.add_argument("--renderer",type=Path,help="trusted companion executable in its asset directory")
    parser.add_argument("--asset",action="append",default=[],help="input beside renderer, repeat per file")
    parser.add_argument("--pictures",type=Path,help="new output folder for --renderer")
    args=parser.parse_args()
    if bool(args.renderer)!=bool(args.pictures):
        parser.error("--renderer and --pictures belong together")
    if args.asset and not args.renderer:
        parser.error("--asset needs --renderer")
    failed=False
    with TemporaryDirectory(prefix="bw-rehearse-") as tmp:
        renderer=None
        pictures=None
        try:
            if args.renderer:
                pictures=args.pictures.resolve()
                pictures.mkdir(parents=True)
                exe=args.renderer.resolve()
                renderer=Camera.stage(tmp,exe,args.asset)
            session=Session(Build(Path(tmp).resolve(),args.entry),renderer,pictures)
        except (Problem,OSError) as exc:
            if renderer: renderer.close()
            print(encode({"ok":False,"error":str(exc),"detail":getattr(exc,"detail",None)}).decode(),flush=True)
            return 2
        try:
            for i,line in enumerate(sys.stdin.buffer,1):
                try:
                    require(len(line)<=LIMIT,"request_too_large")
                    reply=session.respond(decode(line))
                except Problem as exc:
                    reply={"ok":False,"error":exc.code,"detail":exc.detail}
                print(encode({"line":i,**reply}).decode(),flush=True)
                if not reply["ok"]:
                    failed=True
                    if (not args.keep_going and not sys.stdin.isatty()) or session.broken:
                        break
        finally:
            status=session.live.close()
            if session.renderer:
                rendered=session.renderer.close()
                status=status or rendered
        if status:
            print(encode({"ok":False,"error":"abnormal_close","status":status}).decode(),flush=True)
            return 2
    return int(failed)


if __name__=="__main__":
    raise SystemExit(main())
