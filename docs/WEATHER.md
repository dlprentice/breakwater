# Sky and haze

Use the sky as a field of directions. It contributes to background rays, the directional term on metal and the water reflection. It never occupies the depth buffer, casts shadows or wins a pick. Supply the ambient colour, light direction and direct irradiance separately. Rough specular lighting still uses a directional sample faded toward the ambient approximation. The mip chain controls sampling footprint, not physical roughness.

## Install during loading

```blood
// Each slice contains width * height scene-linear RGB triples in row order.
e.sky_image(2048,1024,clear)?
e.sky_next(2048,1024,storm)?
e.sky_view(breakwater.SkyView {yaw:0.2, energy:1.0, sun_disc:1.0, blend:0.25})?
e.haze(breakwater.Haze {
    color:breakwater.v3(0.44,0.53,0.68), sun_glow:0.055,
    start_distance:14.0, base_height:0.0, falloff:0.025
})?
```

- A 2:1 latitude-longitude image has a maximum size of 4096 × 2048. Use the top row for +Y, the centre for −Z, 75% of the width for +X and the wrap seam for +Z. Channels must be finite in [0,60000]. Decode sRGB first when necessary. The device copies the pixels into a mipmapped RGBA16F texture and applies longitude-independent polar caps. Radiance after sky gain is capped at 60,000 per channel.
- The second image must match the primary dimensions. Installing or clearing the first image resets the view and removes the second. Installing or clearing the second resets the blend to zero. Use `e.sky_next(0,0,[])?` to clear the second while a primary exists. Use `e.sky_image(0,0,[])?` to return to the built-in sky.
- A 4096 × 2048 input takes 96 MiB at three float32 channels. Its texture with mips takes about 85.3 MiB before driver costs. Allow room for old and new images during replacement and any references held by an asset bank. The first sky or enabled haze also prepares the weather shaders. Avoid uploads during play.

## Per view

Set a new `SkyView` on an installed primary, then draw. Defaults are yaw 0 radians, energy 1, disc weight 1 and blend 0. Positive yaw rotates the image about +Y, moving a feature at −Z toward −X. The absolute yaw limit is 1,000 radians. Energy is a linear multiplier in [0,64]. Blend is a linear radiance weight in [0,1]. Positive weights require a second image. Neither changing these controls nor drawing another view advances time.

`sun_disc` weights only the synthetic disc and its water glint, from 0 to 1. Use zero when the texture contains its own bright sun. For a sky without a baked disc, leave this at 1 if the direct `View.sunlight` has already been attenuated by cloud transmission. Applying transmission to both multiplies it twice. Rotate `View.sun_direction` with a moving panorama if they represent the same light. Aim the vector toward the light.

## Air along the viewing ray

`View.fog` supplies extinction per metre at and below `base_height`. Beyond `start_distance` metres the extinction above that height is multiplied by `exp(−falloff × height_above_base)`. The integral follows the viewing segment. For water the camera-to-plane segment consumes its share of the protected foreground distance before the reflected segment. The sky itself is already distant. Detailed cloud patterns are excluded from haze on opaque surfaces.

For example, setting the near distance to 14 m and extinction to `−ln(0.06) / 875 ≈ 0.0032153` gives 94% attenuation at 889 m on a level ray below the base. This is an exponential model. To remove height dependence set falloff to 0.

| Haze input | Accepted values |
| --- | --- |
| `color` | Linear scattered RGB, each in [0,64] |
| `sun_glow` | Forward contribution from direct sunlight, [0,64] |
| `start_distance` | Metres, [0,1000000] |
| `base_height` | World Y in metres, magnitude up to 1000000 |
| `falloff` | Inverse metres, [0,10] |
| `enabled` | 1 uses the profile, 0 restores automatic haze |

Haze is independent of image installation. `e.haze(breakwater.Haze {enabled:0})?` restores automatic haze. Clearing the sky as well restores the ordinary renderer. Successful changes invalidate the previous frame. Rejected inputs leave the last valid settings and frame available. `seal_assets` preserves both textures, view and haze. `rewind` restores them. `reset` clears them and keeps compiled programs for reuse until close.
