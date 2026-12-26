# Capturing frames directly

Call `e.pixels(mut image)?` after a successful draw. Allocate exactly
`width × height × 4` bytes for the output size used at open. This remains
the output size when supersampling. Reuse the same buffer between draws.

```blood
let image:Vec<u8>=Vec.filled(width.to_u64()*height.to_u64()*4,0)
e.draw(view)?
e.pixels(mut image)?
std.sys.Stdio.write_out_no_sigpipe(image)?
```

Use `breakwater.Device` for the draw and read. Writing to the process output
also requires `std.sys.Stdio` and can fail with `std.sys.IoError`. Keep
diagnostics on stderr. The read is synchronous. A slow consumer can stall
the producer. Check the return status of both programs.

Each row begins at the left. The top row comes first. Each pixel occupies
four bytes, sRGB R, G, B, then linear alpha. The image includes the HUD.
There is no header, stride padding, embedded time or sound. The caller
chooses the frame cadence. Picks and mixed sample time are unchanged.
Consume the buffer only after a successful read. Draw again after a scene
change, rewind, reset or failed draw. `e.capture(path)?` still creates a
new PNG and refuses existing paths.

## Four-second panel example

Build `viewer.main` from the matching SDK. Run it as `./viewer` in
a fresh directory with `panel.glb` and `revision.glb` on an NVIDIA
machine. This Bash command needs FFmpeg with libx264.

```bash
set -e -o pipefail
./viewer --rgba --lamps --smooth 2>frames.log |
  ffmpeg -nostdin -n -v error -f rawvideo -framerate 30 -video_size 1920x1080 \
    -pix_fmt rgba -i - -c:v libx264 -pix_fmt yuv420p -crf 18 film.mp4
```

Frames 0 through 119 make a silent film. Tick 120 checks reset outside the
stream. Inspect `frames.log` and the separate `mix.wav` after both processes
finish. That WAV contains a numerical meter. Keep it off speakers. Add
`--check` on a CPU worker with Mesa, export `LIBGL_ALWAYS_SOFTWARE=1`
for the direct command and change the size to `320x180`.
`--rgba` cannot be combined with `--second`, `--sequence` or `--live`.
The viewer refuses a terminal as the binary output.

From the development source, run `python3 -IB tests/stream.py /path/to/viewer NEW_DIR`
with the GLBs next to the executable. Use `--software` for the CPU check.
The test uses Pillow to compare all 120 raw frames against the PNG sequence,
checks picks, device, reset, sample count and WAV bytes, and exercises an
early reader close and invalid output combinations. It deliberately writes
the reference PNGs. Use it on a disposable worker with sufficient free space.
