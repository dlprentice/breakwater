"""Compare the viewer's streamed RGBA frames with decoded PNGs."""
import argparse
from hashlib import sha256
from pathlib import Path
import os
import select
import shutil
import subprocess
import wave

from PIL import Image


def require(ok, message):
    if not ok:
        raise SystemExit(message)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("player", type=Path, help="standalone viewer executable next to the two GLBs")
    parser.add_argument("output", type=Path, help="new output directory")
    parser.add_argument("--software",action="store_true")
    args=parser.parse_args()
    player=args.player.resolve(strict=True)
    command=[str(player),"--lamps","--smooth"]
    for name in ("DISPLAY","WAYLAND_DISPLAY","LIBGL_ALWAYS_SOFTWARE"):
        os.environ.pop(name,None)
    if args.software:
        os.environ["LIBGL_ALWAYS_SOFTWARE"]="1"
        command.append("--check")
    width,height=(320,180) if args.software else (1920,1080)
    size=width*height*4
    args.output.mkdir()

    def fresh(name):
        work=args.output/name
        work.mkdir()
        for asset in ("panel.glb","revision.glb"):
            shutil.copyfile(player.parent/asset,work/asset)
        return work

    def run(name, flags):
        work=fresh(name)
        out=subprocess.run(command+flags, cwd=work, check=True,
                           stdout=subprocess.PIPE,stderr=subprocess.PIPE)
        require(not out.stderr,"unexpected diagnostic in file mode")
        return work,out.stdout

    print("viewer",sha256(player.read_bytes()).hexdigest(),flush=True)
    classic,events=run("images",["--sequence"])
    require((b"llvmpipe" if args.software else b"NVIDIA Corporation") in events,
            "unexpected renderer")
    require(b"tick=120 sample=0 instance=102" in events, "missing reset")
    require((classic/"panel-0.png").read_bytes()==(classic/"panel-120.png").read_bytes(),
            "reset changed the control")
    with wave.open(str(classic/"mix.wav"),"rb") as pcm:
        require((pcm.getnframes(),pcm.getnchannels(),pcm.getframerate(),pcm.getsampwidth())==
                (192000,2,48000,2),"wrong audio format or duration")
    raw=fresh("stream")
    with (raw/"events.log").open("xb") as log, (raw/"frames.sha256").open("x") as sums:
        with subprocess.Popen(command+["--rgba"],cwd=raw,stdout=subprocess.PIPE,stderr=log) as reader:
            for tick in range(120):
                block=reader.stdout.read(size)
                require(len(block)==size,f"truncated frame {tick}")
                with Image.open(classic/f"panel-{tick}.png") as image:
                    require(image.size==(width,height) and block==image.convert("RGBA").tobytes(),
                            f"first pixel mismatch at frame {tick}")
                print(sha256(block).hexdigest(),tick,file=sums)
            require(reader.stdout.read(1)==b"","extra output after video")
            require(reader.wait()==0,"producer failed after the final frame")
    require((raw/"events.log").read_bytes()==events,"different device, picks or timestamps")
    require((raw/"mix.wav").read_bytes()==(classic/"mix.wav").read_bytes(),"different mix")
    require(not list(raw.glob("*.png")),"unexpected image in stream mode")
    print("display",width,height,"120 frames",size*120,"bytes, 192000 stereo frames, seven picks, reset")
    for name in ("frames.sha256","mix.wav","events.log"):
        print(sha256((raw/name).read_bytes()).hexdigest(),name)

    early=fresh("early")
    with subprocess.Popen(command+["--rgba"],cwd=early,stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE) as reader:
        require(len(reader.stdout.read(4096))==4096,"missing film start")
        reader.stdout.close()
        error=reader.stderr.read()
        code=reader.wait()
    require(code>0 and b"IoError" in error and not (early/"mix.wav").exists() and b"tick=120" not in error,
            f"expected a clean error after early consumer close, got {code}")
    print("early consumer close",code,error.decode(errors="replace").splitlines()[-1][:160])
    for flag in ("--live","--second","--sequence"):
        work=fresh(flag[2:])
        out=subprocess.run(command+["--rgba",flag],cwd=work,stdout=subprocess.PIPE,stderr=subprocess.PIPE)
        require(out.returncode>0 and not out.stdout and b"--rgba" in out.stderr and flag.encode() in out.stderr,
                f"ambiguous flags accepted or missing diagnostic for {flag}")
    master,terminal=os.openpty()
    try:
        out=subprocess.run(command+["--rgba"],cwd=fresh("terminal"),stdout=terminal,
                           stderr=subprocess.PIPE,timeout=15)
        require(out.returncode>0 and b"binary output stream" in out.stderr,
                "missing terminal refusal")
        require(not select.select([master],[],[],0)[0],"wrote binary data to terminal")
    finally:
        os.close(terminal)
        os.close(master)
    print("incompatible output modes and terminal correctly refused")


if __name__=="__main__":
    main()
