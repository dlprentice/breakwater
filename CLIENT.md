# Build a game against Breakwater

Use the [development setup](README.md#set-up-a-development-workspace) or [source build](README.md#from-source-to-two-pictures) to create an SDK. Its `breakwater` directory contains the API and the matching `lib/libbreakwater.a` with embedded shaders. Keep both together. The package version in `package.blood` is 0.1.0. Pin the full preview identifier from `VERSION`, a source revision and the SDK checksums to distinguish builds of ABI 1.

## An independent workspace

In the shell from the build instructions, run the following to build the two-sail scene outside the SDK. All inputs come from that SDK. The game workspace needs the Blood 0.0.23 compiler on PATH, Clang and linkable libepoxy, SDL2, libpng16, json-c, libstdc++ and libm. The setup supplies the link paths. In a new Bash shell run `source /absolute/path/to/bw5/env.sh` and `work="$BREAKWATER_ROOT"` first. With the engine-only route, install the development packages for those names.

```sh
set -eu
sdk="$work/out/sdk"
(cd "$sdk" && sha256sum --check --quiet SHA256SUMS)
game=$(mktemp -d)
mkdir "$game/run"
cp -r "$sdk"/{breakwater,first,notices,LICENSE,VERSION} "$game/"
printf '%s\n' 'Workspace { members: ["breakwater", "first"] }' > "$game/workspace.blood"
export BLOOD_CACHE_DIR="$game-cache"
(cd "$game" && blood check && blood build first.main --release -o run/player)
(cd "$game/run" && unset DISPLAY WAYLAND_DISPLAY && LIBGL_ALWAYS_SOFTWARE=1 EGL_PLATFORM=surfaceless ./player --check)
```

Use a new output directory for each run. The player refuses to overwrite an existing PNG. After linking, the executable needs its OS libraries, graphics driver and the assets it actually reads. The example has no external assets. There is no need to install the compiler, Baku or this repository on a player's machine.

To start your own game, replace `first` in the workspace list with the name of your package. Keep both packages in the same workspace. An example `harbor/package.blood` would be

```blood
Package {
    name: "harbor"
    version: "0.1.0"
    entry: "harbor.main"
    deps: [Dep { name: "breakwater", source: .Path { path: "../breakwater" }, allow_ffi: true }]
}
```

Start `harbor/main.blood` with `namespace harbor`. Adapt [first/main.blood](first/main.blood) and build `blood build harbor.main --release -o run/player`. The dependency permits the engine to call its native library. Open one engine on one owner thread under `provide { breakwater.Device }`. Use `errdefer breakwater.abandon(move e)` to preserve the first failure and `breakwater.close(move e)?` for normal shutdown.

## Find an operation and its callers

From the top of your Blood workspace, use the pinned compiler. Put
`BLOOD_CACHE_DIR` outside all Git checkouts. The following example runs
inside the independent workspace above. It includes only the two packages
listed in its `workspace.blood`.

```sh
(
    cd "$game"
    blood check
    blood show --sig breakwater.Engine.pick breakwater.Mixer.start
    blood show --callers breakwater.Engine.pick
    blood show --callers breakwater.Mixer.start
    blood show --json --sig breakwater.Engine.pick
)
```

Use dots between the package, type and method. A signature includes its
effect requirements and possible failure. Caller lists describe the current
workspace and may include tests. For structured discovery require success
and `ok: true`. In Blood 0.0.23, `blood show --json --sig breakwater.Engine.pik`
exits 2, with `ok: false` and `error: "not_found"`. Treat spelling suggestions
as hints. Check a corrected name before using it.

## Pick a device explicitly

- CPU checks use `breakwater.open(640,360,breakwater.SOFTWARE_TEST)?`, `LIBGL_ALWAYS_SOFTWARE=1`, `EGL_PLATFORM=surfaceless` and no display variables. Require a Mesa llvmpipe desktop GL 4.5 context in `e.info()?`. Zero flags request hardware. Use the offline mixer without an output device.
- NVIDIA offscreen uses `breakwater.REQUIRE_NVIDIA` and no display variables. Unset `LIBGL_ALWAYS_SOFTWARE`. For a desktop window add `breakwater.WINDOW`. Optionally add `breakwater.AUDIO` and `breakwater.RELATIVE_MOUSE` if supported by the desktop.
- Combine flags with `|`. Choose at most one quality option. `breakwater.SMOOTH_EDGES` applies a single-frame filter. `breakwater.SUPERSAMPLE_2X` draws twice the width and height and resolves in linear light. Both leave overlay edges to the caller. Output size is fixed at open.
- [Fault](breakwater/device.blood) records a code, operation, ID and message. A failed draw invalidates the previous capture. Use `e.info()?`, the selected driver, input hashes and the specific tick with any image comparison. Match exact pixels only across identical render configurations.

## A frame in the game

1. Poll independently with `e.poll()?`. Consume `e.input.consume()` once per update. Held state, edges and relative motion are separate. Keys use SDL2 scancodes. Mouse X increases right, Y down. Loss of focus clears held controls. Pause a window loop with `e.wait(80)?` instead of busy polling.
2. Register indexed triangles with `e.mesh` or select rigid parts from an embedded GLB with `e.glb`. An empty selector uses the whole scene. `Lid.` selects a prefix, `=Lid.Plate` selects all exact matches and `#key` requires one `extras.breakwater_id`. Selections include descendants. Reusing one asset for many instances shares it. Loading the file under different asset IDs makes separate resources.
3. Set poses with `e.place`. Distinct nonzero 64-bit IDs identify assets and instances. Use right-handed metres, +Y up, −Z forward, unit quaternions in x y z w order, uniform positive scale and vertical FOV in radians. Near and far are positive distances. A pose maps a local pivot to the supplied world position. Use `parent.hinged(pivot,rotation)` to articulate a part. [Viewer](viewer/main.blood) shows the complete replacement and reset sequence.
4. Draw `e.draw(view)?` and read `e.pick(x,y)?` in top-left output pixels. Reversed depth is 1 at the near plane and 0 at the far plane. Zero instance means empty. An overlay uses indexed triangles in output pixels with straight linear RGBA. It leaves the world pick intact. Call `e.capture` after drawing a fresh frame.
5. Choose a rational cadence with `breakwater.cadence(30,1)?`. Advance once per tick with `e.audio.mix(e.clock.next(),listener)?`. At 30 Hz a tick is 1,600 interleaved stereo frames at 48 kHz. Drawing a second view advances neither clock. Schedule voices at absolute sample frames. Mono emitters accept spatial position, gain, filter and pitch updates. Stereo clips retain channel order and support gain and stop. See [audio.blood](breakwater/audio.blood).
6. A higher revision replaces geometry on the same asset ID. Failed uploads preserve the previous accepted revision. `e.detach` removes a single instance. `e.reset()?` clears resources, instances, lights, overlays, controls, voices and clocks. Rebuild the requested state, including any lower revision, and draw before picking.

## Water and motion

The [two-camera launch](examples/cove/README.md) shows how to draw reflections on an existing flat mesh, use moving convex openings and preserve the real depth and ID of the floor beneath a boat. The ordinary draw path stays opaque. Rebuild with matching preview 5 Blood files and native archive before using either water call.

## Content limits

Use opaque metallic-roughness triangles, normals, UV0 and embedded PNGs. The importer accepts signed tangents and linear vertex colour. The base map in linear light multiplies the base factor and vertex colour once each. Inspect the authored file and the player separately.

- The pinned Baku dev-117 `albedo_map` exported a white base factor even when the script supplied a coloured one. Setting `set_base_color` afterwards failed because the socket was already linked. Independently, a Baku camera reload can lose the appearance of a valid textured factor that is present on disk.
- For new textured parts in that authoring path, use a white factor and apply linear tint once through `COLOR_0`. A solid part can keep its factor without a texture. For a correctly assembled GLB keep the existing factor, map and any genuine vertex variation. Applying the same tint twice darkens it twice.
- The [chart test](tests/chart.py) checks the embedded PNG, all four UV corners, linear vertex colours and material binding. It preserves the source file, writes a separate GLB with an explicit factor and [checks the rendered result](tests/chart.cpp). In `control.png` the first two panels should match. The third shows the doubled tint. The last shows the unmodified texture. An invalid replacement must leave `retained.png` identical to `control.png`. The caller retries the same revision with a valid selector. In `turn.png` only the first panel rotates around its local pivot.

The sun vector points towards the sun. Up to sixteen local lights can be supplied with `e.lights`, four with shadows. The engine does not animate nodes or infer collision, acoustic occlusion, transparency or game state. Record those decisions and the local pivot in the caller.

## Replay without reloading

Load one immutable set of meshes, clips and weather for multiple runs in
a single process. [The signal example](examples/cove/signal.blood) uses
this to jump back to the wake. The [longer test](tests/rewind.blood) also
checks temporary geometry and a rejected mixer replacement.

1. Load only the immutable registrations with `e.glb`, `e.mesh`, `e.audio.clip` and `e.audio.stereo_clip`. Two versions of the same component can use different asset IDs.
2. Call `e.seal_assets()?` once. All resident registrations at this moment become read-only. Instances, lights, input, audio cursors, event queues and clocks are never part of this bank. Do not replace or drop the sealed IDs.
3. Place instances, register any temporary clips and build mutable meshes and effects. Use the normal input, drawing, picking and sample clock.
4. Call `e.rewind()?` to re-enter. Re-place the scene, replay held input and queue new sounds. It starts at sample 0 with the same cadence ratio, clears the hardware queue, clears input and drops all mutable assets and clips. A new draw is required before a pick or capture. **Discard old transient IDs and references.** The next epoch can reuse their numbers at lower revisions. Retain clip numbers only for the sealed prefix.
5. A real `e.reset()?` or device close releases both sets. A hard reset permits a new seal, potentially with entirely different data at the same IDs. A direct `e.audio.reset()` or replacement of the mixer invalidates fast rewind. The engine rejects missing, stale or foreign mixer ownership before changing its scene. Use full reset to recover.

SDL retains its physical focus and quit state. Reset drains events. A held key may need a new press and pad axes are sampled again. A deterministic caller should replay its recorded actions. Reset preserves the device, render targets, driver queue limits and graphics context. A full reset here is **not** a cold player or OS start.

The sky images, blend and haze at seal time are saved. The particle and
ripple lists are transient. Set both from the caller's simulation after
rewind. Draw the state before picking or [reading the pixels](docs/STREAM.md).
For an example that changes light and covers a surface without changing
its physical ID, see the [moving signal](examples/cove/README.md#signal-over-the-harbour).

### Compare reset and rewind

Use the [panel setup](README.md#optional-baku-panel) first. The optional
rewind test runs in a disposable SDK copy. In Bash from the source root,
keep `work` set to the development prefix.

```bash
(
set -eu
bank=$(mktemp -d)
mkdir "$bank/run"
cp -r "$work/out/sdk"/{workspace.blood,breakwater,first,probe,viewer} "$bank/"
cp "$work/panel"/{panel,revision}.glb "$bank/run/"
cp tests/rewind.blood "$bank/viewer/main.blood"
export BLOOD_CACHE_DIR="$bank-cache"
cd "$bank"
blood build viewer.main --release -o run/bank
cd run
unset DISPLAY WAYLAND_DISPLAY
LIBGL_ALWAYS_SOFTWARE=1 EGL_PLATFORM=surfaceless ./bank --check
for k in first night
do
  for j in 2 3 5
  do
    cmp "$k.png" "$k-$j.png"
  done
done
)
```

For NVIDIA EGL, unset `LIBGL_ALWAYS_SOFTWARE` and run `./bank` without
`--check`. Both versions check six passes, including audio, an attempted
edit to the sealed set and a rejected pick after rewind.
