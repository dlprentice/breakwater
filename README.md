# Breakwater

Breakwater is a small 3D game engine for native [Blood](https://github.com/anomalyco/blood) programs. A caller owns the world, the clock and the meaning of input. Breakwater renders that world, reports what a pixel hit, mixes stereo sound and talks to the display and controllers.

**0.1.0-preview.5 · ABI 1 · Linux x86-64**. This is an early development build. The renderer uses desktop OpenGL 4.5. The examples run without a window, editor, game assets, online account or model service. The first scene is made entirely of triangles.

[Build your own caller](CLIENT.md) · [First scene](first/main.blood) · [Record and replay](tools/director/README.md) · [Public API](breakwater/engine.blood) · [Moving water](examples/cove/README.md)

## In this preview

Try the [harbour signal](examples/cove/README.md#signal-over-the-harbour).
A Blood program builds two skies, moves a light across the pier and
checks the splash against the sound clock. The ordinary renderer keeps
its original defaults. Use the complete matching SDK for the new calls.

| For this task | Start here |
| --- | --- |
| Blend directional panoramas and vary distance haze | [Sky and haze](docs/WEATHER.md) |
| Draw smoke, sparks or spray without covering the physical pick | [World particles](docs/PARTICLES.md) |
| Add local wave rings to open water | [Contact rings](examples/cove/README.md#local-contact-rings) |
| Reuse static meshes and audio across a replay | [Seal and rewind](CLIENT.md#replay-without-reloading) |
| Send the final frame directly to an encoder | [RGBA capture](docs/STREAM.md) |

## Set up a development workspace

For a complete development environment, including [Baku dev-117](https://github.com/anomalyco/baku/tree/712cdaf399f969a4a1236fa31b5181d15f86d53c), start in the source root with Bash. Choose a location outside **every Git checkout**. When the workspace itself is a repository, put the toolchain under a separate directory such as your home. Blood rejects caches inside a checkout. The script creates the final directory. Use a short absolute path with an existing parent. Do not use spaces or a colon. Keep different installations separate. Use at most 62 characters for the resolved path. Allow 3–5 GiB for the workspace, including temporary downloads.

```sh
work="$HOME/bw5"
tools/setup "$work" --debian
tools/setup "$work" --check
source "$work/env.sh"
```

- **Debian 13 x86-64** with Mesa can use the command above without root. Start with Bash, GNU coreutils, curl, CA certificates, GNU tar, gzip, zstd, GCC/G++, binutils, pkg-config, Python 3.11+ with lzma, sqv, the Debian archive keyring and dpkg-deb. The base image needs working EGL and desktop GL 4.5 llvmpipe, SDL2, libepoxy, libpng16, json-c, libstdc++, libz3.so.4 (the libz3-4 package for LLVM 18) and the ordinary C++ build toolchain. This is an overlay for development files on that base image. It does not install a graphics driver.
- **Preinstalled development libraries** on Ubuntu 24.04 use `tools/setup "$work"`. The packages in the next section plus zstd supply the dependencies. **NVIDIA** uses `tools/setup "$work" --nvidia` on a system with working NVIDIA EGL. Choose the mode at installation. The recheck uses the same device.
- `--debian` authenticates the Debian main package index using the system archive keyring, checks package hashes and unpacks selected development files and Clang 18 under `$work/pkgs`. The exact versions and hashes are recorded in `$work/debs/versions.json`. The links under `$work/links` resolve to installed versioned libraries. System packages and shell profiles stay untouched. Blood, Baku and cgltf use fixed checksums. The system packages and the current signed Debian index can change between installations.
- Setup verifies the Blood and Baku downloads and the paired Baku bindings. It runs [tools/try](tools/try), then generates a [colour chart](tests/paint.blood), verifies the GLB contents, builds a separate caller and checks the actual pixels, picks and rotation about an offset pivot. A completed run prints `PASS Breakwater setup` and the directory containing `original.png`, `control.png` and `turn.png`. See [working with textures](CLIENT.md#content-limits).
- `--check` runs offline against the same build and test sources. It compares `SOURCE.sha256` and the installed file and link inventories, checks the SDK and builds a fresh chart client. A failed replacement must preserve the full image and allow retrying the same revision. This recheck uses the existing native library. It checks that the runtime links resolve, without pinning the system libraries or driver. A missing dependency, moved prefix or changed installation needs investigation. Use a fresh prefix for another build. `env.sh` sets compiler, tool, library, temporary and cache paths for the current shell. Use a clean shell per project. Activation replaces inherited Blood and Baku settings except the GPU choice. `BREAKWATER_SDK` points to the ready package.

For an engine-only build, use the shorter route below. For a game, continue with the [independent caller](CLIENT.md).

## From source to two pictures

Use Bash from the source root. The reference build uses Ubuntu 24.04, GCC 13, Clang 18 and Blood 0.0.23. Install these distribution packages or their equivalents first.

```sh
sudo apt-get install build-essential clang-18 pkg-config python3 curl ca-certificates \
    libepoxy-dev libsdl2-dev libglm-dev libpng-dev libjson-c-dev \
    libegl1 libegl-mesa0 libgl1 libgl1-mesa-dri
```

Use a fresh work directory outside all Git checkouts. The first command below creates one. Keep the same shell for the remaining steps. If your distribution stores the installed GLM licence elsewhere, set `GLM_COPYRIGHT` to its path.

```sh
work=$(mktemp -d)
tools/fetch-blood "$work/compiler"
export PATH="$work/compiler:$PATH" BLOOD_CC=clang-18
tools/try software "$work/out"
```

The two downloads are the pinned [Blood release](https://github.com/anomalyco/blood/releases/tag/v0.0.23) and [cgltf](https://github.com/jkuhlmann/cgltf/tree/360db1a95480fe102ae9c69b27c5d101167ff5ba). The scripts check their SHA-256 values. With the release already on `PATH`, omit the compiler download and use `tools/try software "$work/out" /absolute/path/to/codec` to build offline. The codec directory must contain the matching `cgltf.h` and `LICENSE` from `tools/fetch-codec`.

The build checks the native device, generates the SDK in `$work/out/sdk`, runs Blood tests and executes the standalone [first client](first/main.blood). A successful run prints the device and `PASS ABI 1`. Open `$work/out/run/sails.png` and `one.png`. The centre pick changes from instance 102 to 104 when the front sail disappears. Both draws leave the audio clock alone. An impulse lands at sample frame 400 in a 1,600-frame stereo block. The client checks the remaining samples, resets the engine and closes. Treat `pulse.wav` and the viewer’s synthetic `mix.wav` as test data. Check them numerically and keep them off speakers.

- **CPU** uses Mesa llvmpipe, surfaceless EGL and dummy sound for the SDL tests. Run on a machine with no pre-existing SDL game controllers. The input test expects its virtual controller to be the first device. Use this path to check behaviour.
- **NVIDIA** uses `tools/try nvidia "$work/gpu"` with working NVIDIA EGL and desktop GL. Each mode checks its renderer explicitly. Use actual hardware to evaluate image quality and performance.
- **No other renderer is qualified here.** Use the [caller guide](CLIENT.md) for the exact software flag, link dependencies and error checks.

## Explore the engine

| Start here | What to try |
| --- | --- |
| [Blood runtime](breakwater/engine.blood) | Replace a mesh while keeping its ID. Remove one instance, draw again and ask what lies behind it. |
| [Spatial audio](breakwater/audio.blood) | Schedule a mono emitter or a stereo bed against the sample cursor. Draw any number of views between mixes. |
| [Director](tools/director/README.md) | Hold an input across ticks, assert a marker, rebuild the client and replay from a checkpoint. The basic exercise runs without graphics. |
| [Hinged panel](viewer/main.blood) | Generate two rigid GLBs with Baku. Swing a lid on its local pivot. Swap its geometry, detach and reset. |
| [Moving launch](examples/cove/README.md) | Inspect a reflected shore, rotate a boat, pick through an opening and verify the result across a reset. |
| [Native tests](tests/device.cpp) | Check colour multiplication, mirrored geometry, rejected revisions, picking, light and overlay behaviour. |

Blood implements the client API, scene ownership, input accumulation, sample clock and mixing. [Native code](native/bw.h) handles graphics, platform calls and asset decoding. [Shaders](shaders) are embedded at build time. This preview supports perspective views, rigid opaque meshes, embedded PNG materials, sun and local shadows, one optional horizontal water pass, edge filtering and indexed colour overlays. Skinned animation, general transparent meshes, orthographic cameras and other operating systems are outside this preview.

## Optional Baku panel

Use a separate installation of [Baku dev-117](https://github.com/anomalyco/baku/tree/712cdaf399f969a4a1236fa31b5181d15f86d53c) including its matching Blood bindings. Put `ba` on `PATH` and keep the compiler selected above. Baku runs only at authoring time. From the source root after the software build, generate the two assets and run the viewer.

```sh
export BA_BLOOD_BIN="$(command -v blood)" BAKU_NO_UPDATE=1
export BAKU_RUNTIME_DIR="$(mktemp -d)" BLOOD_CACHE_DIR="$work/panel-cache"
python3 tools/author-panel.py "$work/panel"
(cd "$work/out/sdk" && blood build viewer.main --release -o "$work/panel/viewer")
(cd "$work/panel" && LIBGL_ALWAYS_SOFTWARE=1 EGL_PLATFORM=surfaceless ./viewer --check --second --lamps --smooth)
cmp "$work/panel/panel-0.png" "$work/panel/panel-120.png"
```

The checked route uses two views of one simulation. It rejects an invalid replacement at tick 74, accepts revision 2 at 75, detaches the lid at 90 and restores the original scene at 120.

Copy `viewer`, `panel.glb` and `revision.glb` to a fresh directory for each further offscreen run. The player refuses to overwrite a PNG. For NVIDIA offscreen, omit `--check` and unset `LIBGL_ALWAYS_SOFTWARE`. For an interactive NVIDIA desktop, run `./viewer --live` in the asset directory. Space or click opens the lid, D detaches, V replaces, R resets and Escape exits.

## Check an authoring change

Use the panel shell above with a fresh short path and Baku on PATH. An
optional comparison runs two source edits in fresh processes and then in
a retained authoring session. Compare the evaluated parts rather than file
order. These commands exercise development tools only.

```sh
edits=$(mktemp -d)
python3 tools/author-panel.py "$edits/fresh" --exercise --edits 2
python3 tools/author-panel.py "$edits/live" --exercise --edits 2 --reuse-source-session
python3 tools/compare-edits.py "$edits/fresh" "$edits/live" 2
python3 tests/author-edits.py "$edits/fresh" "$edits/live" 2
```

The comparison checks the plate roughness, handle radius and span, both
end rings, neighbouring parts, source and export receipts. A retained
session can take longer for a series of source changes. Measure a typical
edit in your own project before choosing a workflow.

## Licence and dependencies

The original engine, shaders, tests and procedural examples use the [MIT licence](LICENSE). Upstream notices remain separate. The [Blood licence](notices/LICENSE), [third-party notices](notices/THIRD-PARTY-NOTICES.md) and [Unicode notice](notices/UNICODE-LICENSE.txt) cover the selected toolchain. The static device uses [cgltf](notices/cgltf.txt) and [GLM](notices/glm.txt). The build copies the decoder and installed GLM notices into the SDK. Preserve the applicable notices with derived packages. Baku and system libraries are installed separately.
