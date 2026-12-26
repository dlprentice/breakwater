#pragma once
#include <stddef.h>
#include <stdint.h>

// Internal Linux x86-64 device ABI. Blood owns every incoming slice.
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { float x,y,z; } BwVec3;
typedef struct { float x,y,z,w; } BwQuat;
typedef struct { BwVec3 position; BwQuat rotation; BwVec3 pivot; float scale; } BwPose;
typedef struct { BwVec3 eye,target,up; float vertical_fov,near_z,far_z; } BwCamera;
typedef struct {
    BwCamera camera;
    BwVec3 sun_direction,sunlight,sky;
    float exposure,time_seconds,fog,shadow_extent;
    uint32_t style;
    BwVec3 point,intensity;
} BwView;
typedef struct {
    BwVec3 position,normal;
    float u,v;
    BwVec3 tangent;
    float sign;
    BwVec3 color;
    float alpha;
} BwVertex;
typedef struct {
    BwVec3 color;
    float roughness;
    BwVec3 emission;
    float metallic;
    uint32_t double_sided,finish;
} BwSurface;
typedef struct {
    uint64_t id,asset;
    BwPose pose;
    BwVec3 tint;
    float emission_scale,wear;
} BwInstance;
typedef struct { uint64_t keys[8]; uint32_t mouse,pad; } BwButtons;
typedef struct {
    BwButtons held,pressed,released;
    float x,y,dx,dy,wheel,axes[6];
    uint32_t focused,quit,focus_lost;
} BwInput;
typedef struct { uint64_t instance; float depth; uint32_t material; BwVec3 normal; } BwHit;
typedef struct { float x,y; BwVec3 color; float alpha; } BwOverlay;
typedef struct {
    BwVec3 position;
    float half_width,half_height,rotation;
    BwVec3 color;
    float alpha,softness,feather,turbulence,phase;
} BwParticle;
typedef struct { BwVec3 position,intensity; float radius,range; uint32_t shadow; } BwLamp;
typedef struct {
    uint64_t instance;
    float level, slope, azimuth, speed;
    BwVec3 body;
    float foam;
} BwWater;
typedef struct { BwVec3 point; uint32_t group; } BwWaterCorner;
typedef struct { float x,z,radius,half_width,wavelength,slope,phase,foam; } BwRipple;
typedef struct { float yaw,energy,sun_disc,blend; } BwSkyView;
typedef struct {
    BwVec3 color;
    float sun_glow,start_distance,base_height,falloff;
    uint32_t enabled;
} BwHaze;
typedef struct { uint64_t now_ns; int32_t swap_interval; uint32_t queued_frames; } BwStatus;
uint32_t bw_abi(void);
uint64_t bw_message(uint8_t*,size_t);
uint64_t bw_open(uint32_t,uint32_t,uint32_t,uint32_t);
uint64_t bw_info(uint64_t,uint8_t*,size_t);
int32_t bw_close(uint64_t);
int32_t bw_clear(uint64_t);
int32_t bw_seal_assets(uint64_t);
int32_t bw_rewind(uint64_t);
int32_t bw_glb(uint64_t,uint64_t,const uint8_t*,size_t,const uint8_t*,size_t);
int32_t bw_mesh(uint64_t,uint64_t,const BwVertex*,size_t,const uint32_t*,size_t,const BwSurface*);
int32_t bw_drop_asset(uint64_t,uint64_t);
int32_t bw_overlay(uint64_t,const BwOverlay*,size_t,const uint32_t*,size_t);
int32_t bw_ripples(uint64_t,const BwRipple*,size_t);
int32_t bw_particles(uint64_t,const BwParticle*,size_t);
int32_t bw_lights(uint64_t,const BwLamp*,size_t);
int32_t bw_sky_image(uint64_t,uint32_t,uint32_t,const BwVec3*,size_t);
int32_t bw_sky_next(uint64_t,uint32_t,uint32_t,const BwVec3*,size_t);
int32_t bw_haze(uint64_t,const BwHaze*);
int32_t bw_sky_view(uint64_t,const BwSkyView*);
int32_t bw_status(uint64_t,BwStatus*);
int32_t bw_draw(uint64_t,const BwView*,const BwInstance*,size_t);
int32_t bw_draw_water(uint64_t,const BwView*,const BwInstance*,size_t,const BwWater*);
int32_t bw_draw_water_masked(uint64_t,const BwView*,const BwInstance*,size_t,const BwWater*,const BwWaterCorner*,size_t);
int32_t bw_capture(uint64_t,const uint8_t*,size_t);
// Synchronous, top row first. Supply exactly 4 * target width * height RGBA8 bytes.
int32_t bw_pixels(uint64_t,uint8_t*,size_t);
int32_t bw_pick(uint64_t,uint32_t,uint32_t,BwHit*);
int32_t bw_poll(uint64_t,BwInput*);
int32_t bw_wait(uint64_t,uint32_t,BwInput*);
int32_t bw_queue(uint64_t,const float*,size_t);
#ifdef __cplusplus
}
static_assert(sizeof(BwHaze)==32 && offsetof(BwHaze,enabled)==28);
static_assert(sizeof(BwSkyView)==16 && offsetof(BwSkyView,blend)==12 && sizeof(BwVec3)==12);
static_assert(sizeof(BwView)==128 && sizeof(BwVertex)==64 && sizeof(BwSurface)==40);
static_assert(sizeof(BwOverlay)==24 && sizeof(BwStatus)==16);
static_assert(sizeof(BwWater)==40 && offsetof(BwWater,body)==24);
static_assert(sizeof(BwWaterCorner)==16 && offsetof(BwWaterCorner,group)==12);
static_assert(sizeof(BwRipple)==32 && offsetof(BwRipple,wavelength)==16);
static_assert(sizeof(BwParticle)==56 && offsetof(BwParticle,color)==24 && offsetof(BwParticle,softness)==40);
static_assert(sizeof(BwLamp)==36 && offsetof(BwLamp,shadow)==32);
static_assert(sizeof(BwInstance)==80 && sizeof(BwPose)==44 && sizeof(BwInput)==272 && sizeof(BwHit)==32);
#endif
