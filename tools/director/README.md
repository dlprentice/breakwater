# Ask a running scene a question

Director is an optional development tool. A Blood process owns a paused simulation. A second Blood process can show a chosen state using the offline SDK. The Python 3.11+ driver starts both processes, checks their answers and handles rebuilds. Nothing here is required by the shipped player.

Use the pinned Blood 0.0.23 compiler and Clang 18 on PATH. Start in this directory. Use a disposable working copy for edits. Only run trusted client code.

```sh
blood check
blood test
python3 drive.py < checks.jsonl
python3 verify.py
```

A session reads one JSON object per line on stdin and replies to stdout. Start with `{"op":"describe"}`. The example has a moving lid, a marker behind it and a stationary rail. This example stops at the first tick that reaches −45 degrees, asks which actor crossed that threshold and verifies the next sample.

```jsonl
{"op":"mark","name":"closed"}
{"op":"record"}
{"op":"input","action":"swing","ticks":60}
{"op":"until","path":"view.angle","cmp":"<=","value":-45,"max":35}
{"op":"expect_event","event":"clearance","actor":104,"sample":23999}
{"op":"expect","path":"sample","value":24000}
{"op":"replay"}
{"op":"restore","name":"closed"}
```

### Inspect the picture

This optional camera uses NVIDIA EGL and Python Pillow. The command-only tests above work without graphics. In the [source build](../../README.md#optional-baku-panel) shell generate the panel assets first, then run these commands from `tools/director`. The camera uses a disposable SDK copy.

```sh
camera=$(mktemp -d)
cp -r "$work/out/sdk"/{workspace.blood,breakwater,first,probe,viewer} "$camera/"
mkdir "$camera/run"
cp "$work/panel"/{panel,revision}.glb "$camera/run/"
cp camera.blood "$camera/viewer/main.blood"
unset DISPLAY WAYLAND_DISPLAY LIBGL_ALWAYS_SOFTWARE
(cd "$camera" && blood build viewer.main --release -o run/camera)
python3 drive.py --renderer "$camera/run/camera" --asset panel.glb --asset revision.glb \
  --pictures "$camera/pictures" < pictures.jsonl
python3 verify_camera.py "$camera/run/camera"
```

The host freezes the executable and each named asset in a private copy before starting the camera. Finish a session and start a new one to take new files from disk. The panel switches between two loaded revisions. The camera worker draws only on request. Simulation time, pending inputs and the mixer stay put. Its 60 Hz state uses the viewer's 30 Hz lighting tick, rounded down. The sample stamps here are logical markers. No sound file is produced by Director.

A `picture` command accepts a zero-based camera and a top-left pixel in the requested frame. The default is the centre of camera 0. Add `"hit":102` to require a specific instance, or `"same_as":1` or `"different_from":1` to compare to a successful capture by its one-based serial. Exact bytes are useful with a fixed device and driver. The reply includes the observation, camera profile, sample, selected pixel, stable instance ID, material, depth, current lid revision, GPU description and hashes of the simulation, renderer, inputs and verified PNG.

Build `camera.blood` from the same Director revision as `drive.py`. The panel uses simulation version 1 and `hit_schema` 2. An older panel camera without per-hit asset information fails at startup with `incompatible_panel_camera`. Rebuild the camera and choose a fresh output directory. Other adapters can define their own results.

The panel camera's `receipt.revision` follows the simulated lid. Read `receipt.hit_asset`, `hit_revision` and `hit_source` for the surface under the selected pixel. A GLB material number is one-based within that source file. The panel adapter checks the mapping against the staged bytes and returns `selection` with the asset, revision, source file, SHA-256, part prefix, material slot and name. A miss has zero IDs, depth and slot, an empty source and a null selection. This adapter verifies membership in the selected group. It cannot identify an individual triangle or distinguish two plausible slots inside the same group. New camera profiles need their own asset mapping.

On the pinned panel, `{"op":"picture","x":740,"y":733,"hit":102}` selects Brass, slot 5 in the original or 6 in the closed replacement. After opening and replacing the lid, the centre sees Heat on the original marker, asset 4 at revision 1, even though the lid is now revision 2. A failed request leaves no usable receipt. The next request can restart the camera from the same inputs. Use an empty output directory name that does not exist yet.

### Make an adapter

- Use [the generic package](director/session.blood) and [panel example](panel/main.blood). Own the checkpoint type, compact view, action names, editable fields, semantic markers, game validation and pure update. Use a new version for an incompatible state change. The observation should be small, since even `get` sends the view across the local pipe.
- `input` replaces an action's remaining duration. Zero releases it on the next tick. `step` advances exactly the requested ticks. The first tick has index 0. Its first sample frame is 0. At tick `t` the cursor is `floor(t × 48000 × hz_den / hz_num)`, independent of display cadence. `expect_event` checks the most recent input, step or until interval. `until` can leave time advanced if its limit is reached. The example's clearance event is a logical threshold. Use `picture` to ask whether an object is actually visible.
- `view`, `get` and `expect` read a stable state. `edit` accepts only a field the game declares and the same JSON type. It validates in a fresh process. `mark` and `restore` include held keys and remaining durations. `record` starts a trace. `replay` checks each response digest and the final state in a new process. Restore, edit and successful reload clear the trace and event list.
- `reload` builds a new native program. Only switch after contract, checkpoint and observation match. `undo_build` uses the last accepted executable with the current state. A failed step can be recovered from the last checkpoint and up to 256 accepted orders. Recovery reports an error, leaving the failed command unapplied. A failure to retire the old program reports whether the new one is already active. Stop on failed recovery. Supply game-specific camera code following [camera.blood](camera.blood) and list every file beside it that it opens.
- Batches fail on the first error by default. `--keep-going` returns a failing exit even when subsequent commands work. A failed startup or close returns 2. The 8 MiB message ceiling, 10 s per worker request, 64 marks and 65,536 recorded orders bound this prototype. It has no live desktop attachment, general asset hot swap, save conversion or arbitrary memory inspection.
