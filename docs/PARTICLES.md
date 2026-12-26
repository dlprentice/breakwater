# Smoke, spray and sparks

Submit the world positions and sizes from your simulation. The renderer sorts camera-facing ellipses for each view, checks the scene depth and blends in linear light before bloom and the HUD. This is a visual effect. It leaves shadows, surface IDs, depth, normals, collision, time and the sound mix alone. A pick through smoke reaches the physical object behind it.

## Draw a puff and a hot streak

```blood
let smoke=breakwater.Particle {
    position:breakwater.v3(0.0,1.4,-3.0),
    half_width:0.46, half_height:0.35,
    color:breakwater.v3(0.12,0.105,0.09).times(0.6), alpha:0.6,
    softness:0.16, feather:0.92, turbulence:0.8, phase:1.5
}
let spark=breakwater.Particle {
    position:breakwater.v3(0.11,1.2,-2.65),
    half_width:0.055, half_height:0.008, rotation:0.45,
    color:breakwater.v3(5.0,0.64,0.098), alpha:0.0, feather:0.97
}
e.particles([smoke,spark])?
e.draw(view)?
```

`particles` replaces the entire list. Call it once per simulated state. Draw as many views as needed. Read the image and picks before changing the batch. Send `e.particles([])?` to clear it. Rewind and reset clear it too. Rejected input preserves the last valid list and the previous frame. The empty path avoids the particle pass. Prepare the first nonempty list during loading to allow for shader compilation and target allocation.

| Field | Meaning and range |
| --- | --- |
| `position` | Centre in world metres. Each axis within ±1,000,000. |
| `half_width`, `half_height` | Positive radii in metres up to 100,000. |
| `rotation` | Radians in ±1,000. Positive rotates local +X toward screen up. Defaults to zero. |
| `color` | Premultiplied scene-linear RGB plus any emitted light. Each component in [0,64]. |
| `alpha` | Opacity in [0,1], default 1. Use zero with a nonzero colour for additive light. |
| `softness` | Fade distance against geometry in metres, from 0 to 100,000. Zero keeps a hard intersection. |
| `feather` | Fraction of the ellipse fading toward the edge, from 0 to 1, default 1. |
| `turbulence` | Procedural density and shape variation from 0 to 1, default 0. |
| `phase` | Caller-controlled position in the density field within ±10,000. Defaults to zero. |

All fields must be finite. Submit at most 8,192 elements. To fade ordinary smoke, multiply both RGB and opacity by the fade. To dim a glowing ember, fade the RGB itself. An additive effect contributes to a reflection and to bloom. To illuminate nearby solid objects, provide a separate lamp.

## Placement and cost

- The engine blends far to near in camera depth. Ties preserve submission order. A later opaque puff can hide an earlier spark. The mirror uses its own camera order. One ellipse has one axial depth. Break long trails into short pieces when they point into the scene. Fade or shrink effects as they approach the camera to avoid cutting off at the near plane.
- Keep the same event seed, birth time and order when replaying. Drive motion and noise from the same game clock. Skipping a draw, switching lenses or adding a view should never create another event.
- Count covered screen area including overlaps. A few broad billows can cost more than hundreds of sparks. At 1920 × 1080 the additional layer and bloom images use about 37 MiB at native resolution and 148 MiB with `SUPERSAMPLE_2X`, plus about 3.3 MiB for density. Storage remains reusable until close.
- At a projected radius below two raster samples, the renderer gradually suppresses noise and integrates coverage on a 4 × 4 grid. It widens radii below 0.36 samples and attenuates colour and opacity to preserve energy. The original ellipse determines water clipping. Scene depth and soft distance are still evaluated per raster sample. Fine partially hidden edges remain approximate.
- Reflections use the water view's resolution and visibility. With custom haze, each particle gets its own initial transmittance. The correction for displaced rays uses a shared, weighted reversed depth. It is capped at 8× and skipped at initial transmission of 0.0001 or less. Widely separated layers under dense haze can diverge from a full per-ray solution. The dry region keeps its original depth.

Start with a frozen tick, a second camera, a foreground blocker and a repeated capture. Check colour separately from the physical pick and mixed sample cursor. An occluded spark should disappear from the image even when its world position remains in the caller's list.
