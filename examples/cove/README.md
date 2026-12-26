# Inspect water and a moving boat

The [Baku example](author/shore.blood) constructs the shore, water mesh,
timber launch, lamp and pier. The [Blood caller](launch.blood) uses the
standard SDK. One view moves from the waterline to overhead and back. A
second camera checks the same boat with water, an opening and no plane.

## Run from the source root

Complete the [development setup](../../README.md#set-up-a-development-workspace)
first. Keep the generated scene and compiler cache outside Git. For a short
Mesa correctness check in that shell use a new work directory.

```sh
trial=$(mktemp -d)
examples/cove/run "$trial/boat" sdk "$BREAKWATER_SDK" --launch --check
```

This starts a fresh Baku process, checks the complete SDK manifest, builds a
separate Blood workspace, and runs at 320 × 180 on llvmpipe. The line for tick
60 should include `water 102 deck 104 material 4` and `sample 96000`. Look in
`$trial/boat/run` for `flood-60.png`, `deck-60.png` and `view-60.png`. All
three views at tick 120 must reproduce tick zero. Each simulation step advances
1,600 silent stereo frames. Extra draws do not advance the mixer.

For a motion check in an NVIDIA EGL development environment, omit `--check`.
Use `--film` for 120 frames at 1920 × 1080. The optional `--quality` replaces
the single-frame edge filter with four ordered samples. A separate tracking
check uses a stationary camera. Tracking requires Python 3, Pillow and NumPy.

```sh
trial=$(mktemp -d)
examples/cove/run "$trial/move" sdk "$BREAKWATER_SDK" --launch --quality --film
examples/cove/run "$trial/track" sdk "$BREAKWATER_SDK" --track
ffmpeg -framerate 30 -i "$trial/move/run/view-%d.png" -frames:v 120 -c:v libx264 -pix_fmt yuv420p "$trial/boat.mp4"
```

Use the PNGs for quantitative comparisons. For an opaque view of the moored
boat, run in a new directory with `--opaque` instead of `--launch`. For
a reflected view of that boat, leave both flags off. A preview 3 control
SDK can run the opaque comparison only.

## Draw one plane

```blood
e.draw_water(view,breakwater.Water { instance:102, level:0.0, slope:0.046, foam:0.43 })?
```

The mesh defines the coverage. Supply a flat surface with its transformed bounds within 1 mm of the specified level. The camera must be above it. Normals come from waves driven by `view.time_seconds`. Picks return the real water instance and its plane depth instead of a reflected object. Albedo inspection uses the original opaque surface. No input, scene time or samples advance during a draw.

| Input | Units and limits |
| --- | --- |
| level | World Y in metres, magnitude ≤ 100,000 |
| slope | Normal perturbation from 0 to 0.4. Zero makes a flat mirror. |
| azimuth | Radians from +X toward −Z, magnitude ≤ 1,000 |
| speed | Wave and foam time multiplier from 0 to 20 |
| body | Linear RGB in [0,1] |
| foam | Strength from 0 to 1, default 0. Use a low value for moored boats. |

A mirrored camera clips submerged triangles. Only opaque casters enter shadow maps. The mirror has half linear density with a 25% margin. Paired colour and depth taps at each edge keep the sky from acquiring a dark halo. The extra depth copy estimates shallow contact in the camera view. All three additional textures are allocated on demand and kept for reuse until close. At 1920 × 1080 their formats imply 17.18 MiB with native sampling and 40.91 MiB with four samples, excluding alignment, driver and program storage.

This is an above-water approximation. It has a single layer, no refraction, shore simulation, wave displacement or automatic wake. An open hull needs the caller-supplied exclusion below. At a steep reflection a sample may leave the overscan and fade to sky. The approximate reflected distance and foam can shift with the camera. Limit the reflected geometry and measure on target hardware before choosing a budget.

## Dry interiors

```blood
let dry=[
    breakwater.WaterCorner {point:breakwater.v3(-0.6,0.0,-1.5)},
    breakwater.WaterCorner {point:breakwater.v3( 0.6,0.0,-1.5)},
    breakwater.WaterCorner {point:breakwater.v3( 0.6,0.0, 1.0)},
    breakwater.WaterCorner {point:breakwater.v3( 0.0,0.0, 1.6)},
    breakwater.WaterCorner {point:breakwater.v3(-0.6,0.0, 1.0)}
]
e.draw_water_masked(view,breakwater.Water { instance:102 },dry)?
```

Supply the intersection of the posed hull with the horizontal water plane.
The [moving example](launch.blood) cuts the middle of each side
plank after rotation and translation. It assumes all stations cross the plane.
For launching, beaching or a raised bow, clip the actual current section first.
Omit any group that has disappeared. Never project the full width of a tilted
hull from above. It can cut a dry patch on the wrong side. Use **unit**
quaternions. The CPU helper `Pose.point` assumes unit length while the native
device normalizes rotations. Keep local coordinates near the working area.

- A `WaterCorner` has a world-space `point` in metres and a `group` number
  (u32, default zero). Coordinates must be finite. X and Z must be within
  ±100,000. Y is ignored for the polygon. The game and renderer share
  exactly `Water.level` for surface height at every X, Z and tick. Wave
  slopes only affect the displayed normal, lighting and reflection.
- Send at most 64 corners in at most eight contiguous groups. A group
  has a unique number and three or more ordered points in either winding.
  Use strictly convex polygons. Remove collinear and duplicate points,
  including the repeated closing point. Edges shorter than one micrometre
  and self-intersections are errors. Split concave outlines into convex
  groups. Overlaps form a union. Empty input is valid.
- Inclusion uses the closed half-planes in eye-relative XZ at each
  sample, without extra dilation. The world-space positions and shader
  operations have single-precision limits. Keep the cut inside the solid
  thickness instead of relying on equality with the rendered edge.
- Each draw replaces the complete list for that view. An empty list,
  `draw_water` or an ordinary draw cannot inherit an old hole. An invalid
  list invalidates the frame for picking and capture. Retry with a valid
  list without advancing the simulation or the audio clock.
- In the opening, the water fragment is discarded. Opaque depth, ID,
  material and normal survive. Bloom and display filtering can still mix
  neighbouring colours. The albedo diagnostic deliberately shows the
  original opaque water mesh with no exclusions. Drawing, reset semantics
  and nearest-sample picking otherwise follow the ordinary engine rules.

