#version 450 core
#include "common.glsl"
in vec3 world;
in vec2 relativeXZ;
layout(location=0) out vec4 lit;
layout(location=1) out uvec4 ids;
layout(location=2) out vec4 geometric;
uniform uint material;
uniform uvec2 objectID;
uniform mat4 mirrorClip;
uniform vec3 body;
uniform float mirrorScale, slope, azimuth, speed, foam, fogDensity, nearZ, farZ;
layout(binding=6) uniform sampler2D reflectionColor;
layout(binding=7) uniform sampler2D reflectionDepth;
layout(binding=8) uniform sampler2D opaqueDepth;
uniform uint dryCount;
uniform int dryEnd[8];
uniform vec4 dryBounds[8],dryEdge[64];

bool insideDryRegion(vec2 p) {
    int start=0;
    for(uint i=0u;i<dryCount;++i) {
        vec4 box=dryBounds[i];
        if(all(greaterThanEqual(p,box.xy)) && all(lessThanEqual(p,box.zw))) {
            bool inside=true;
            for(int j=start;j<dryEnd[i];++j) {
                vec4 edge=dryEdge[j];
                if(dot(p-edge.xy,edge.zw)<0.) {
                    inside=false;
                    break;
                }
            }
            if(inside) return true;
        }
        start=dryEnd[i];
    }
    return false;
}

float depthMetres(float z) {
    return (nearZ*farZ)/(nearZ+z*(farZ-nearZ));
}

// A directional wave spectrum in world space. Fade unresolved bands smoothly
// with each pixel's footprint, including the heavily foreshortened horizon.
vec3 waves(vec2 p) {
    vec2 wind=vec2(cos(azimuth),-sin(azimuth));
    vec2 across=vec2(-wind.y,wind.x);
    vec2 drift=vec2(dot(p,wind),dot(p,across));
    float t=speed*seconds;
    float bend=.51*sin(dot(drift,vec2(.83,1.37))-t*.54)+.38*sin(dot(drift,vec2(-.63,.32))+t*.39);
    vec2 grad=vec2(0.);
    float k=2.75;
    float a=.49;
    for(int i=0;i<16;++i) {
        float idx=float(i);
        float offset=sin(5.371*idx+1.08)*(.64+.056*idx);
        vec2 d=cos(offset)*wind+sin(offset)*across;
        float phase=dot(p,d)*k;
        float band=1.-smoothstep(.48,2.65,length(vec2(dFdx(phase),dFdy(phase))));
        float x=phase-t*sqrt(9.81*k)+2.49*idx+bend*(1.26+.19*idx);
        grad+=band*a*d*(sin(x)+.14*sin(x*2.+.6));
        a*=.94;
        k*=1.327;
    }
    return normalize(vec3(-slope*grad.x,1.,-slope*grad.y));
}

// Colour and coverage must share a footprint at an edge. Clear texels
// contribute sky directly instead of darkening their opaque neighbours.
vec4 reflectedTap(ivec2 pixel, vec3 sky, float heightDepth, float rayFactor) {
    pixel=clamp(pixel,ivec2(0),textureSize(reflectionDepth,0)-1);
    float z=texelFetch(reflectionDepth,pixel,0).r;
    if(z==0.) return vec4(sky,0.);
    float extra=max(0.,depthMetres(z)-heightDepth)*rayFactor;
    vec3 light=texelFetch(reflectionColor,pixel,0).rgb;
    return vec4(mix(sky,light,exp(-fogDensity*extra)),1.);
}

float travelTap(ivec2 pixel,float axial) {
    pixel=clamp(pixel,ivec2(0),textureSize(reflectionDepth,0)-1);
    float z=texelFetch(reflectionDepth,pixel,0).r;
    // Interpolate bounded parallax, never raw distance to the far plane.
    return z>0. ? clamp(1.-axial/depthMetres(z),0.,.8) : .8;
}

float travel(vec2 st,float axial) {
    vec2 px=st*vec2(textureSize(reflectionDepth,0))-.5;
    ivec2 q=ivec2(floor(px));
    vec2 f=fract(px);
    float a=travelTap(q,axial), b=travelTap(q+ivec2(1,0),axial);
    float c=travelTap(q+ivec2(0,1),axial), d=travelTap(q+ivec2(1,1),axial);
    float factor=mix(mix(a,b,f.x),mix(c,d,f.x),f.y);
    return factor/(1.-factor);
}

vec4 reflectedLight(vec2 st,vec3 sky,float dist) {
    vec2 uv=st*vec2(textureSize(reflectionDepth,0))-.5;
    ivec2 q=ivec2(floor(uv));
    vec2 f=fract(uv);
    float axial=depthMetres(gl_FragCoord.z);
    vec4 a=reflectedTap(q,sky,axial,dist/axial);
    vec4 b=reflectedTap(q+ivec2(1,0),sky,axial,dist/axial);
    vec4 c=reflectedTap(q+ivec2(0,1),sky,axial,dist/axial);
    vec4 d=reflectedTap(q+ivec2(1,1),sky,axial,dist/axial);
    return mix(mix(a,b,f.x),mix(c,d,f.x),f.y);
}

void main() {
    vec3 N=waves(world.xz);
    // Take all derivatives before discarding. Preserve the complete opaque
    // result in the opening, including its depth, material, normal and ID.
    if(insideDryRegion(relativeXZ)) discard;
    vec3 V=safeUnit(eye-world);
    vec3 R=reflect(-V,N);
    float dist=length(eye-world);
    float nv=saturate(dot(N,V));
    float mu=saturate(dot(R,towardSun));
    ivec2 pixel=ivec2(gl_FragCoord.xy);
    float behind=texelFetch(opaqueDepth,pixel,0).r;
    float shore=max(0.,depthMetres(behind)/depthMetres(gl_FragCoord.z)-1.)*(eye.y-world.y);
    float shallow=behind>0. ? 1.-smoothstep(.0,.83,shore) : 0.;

    // A flat normal projects exactly onto the reflected pixel. For ripples,
    // estimate the remaining ray length from the undisturbed reflected depth.
    vec2 pos=gl_FragCoord.xy/vec2(textureSize(opaqueDepth,0));
    float path=travel(.5+mirrorScale*(pos-.5),depthMetres(gl_FragCoord.z));
    vec4 projected=mirrorClip*vec4(world+R*dist*path,1.);
    vec2 st=.5+.5*projected.xy/max(.001,projected.w);
    float edge=min(min(st.x,st.y),min(1.-st.x,1.-st.y));
    float inFrame=smoothstep(0.,.023,edge)*step(.001,projected.w);
    vec3 sky=daylight(R);
    vec4 lookup=reflectedLight(clamp(st,0.,1.),sky,dist);
    float valid=lookup.a*inFrame;
    vec3 light=mix(sky,lookup.rgb,inFrame);
    float f=.022+.978*pow(1.-nv,5.);
    vec3 deep=body*(.33+skyLight*.87+irradiance*.049);
    deep*=.82+.18*noise3(vec3(world.xz*.79,0.));
    // Opaque depth can be the side of a submerged object. Avoid painting
    // a continuous bright band on every hull and post.
    deep*=1.-.18*shallow;
    vec3 c=mix(deep,light,f);
    float sunDisc=pow(mu,30000.)*4.2+pow(mu,1400.)*.92+pow(mu,168.)*.074;
    c+=irradiance*sunDisc*f*(1.-valid)*smoothstep(-.02,.1,towardSun.y);
    if(foam>0. && shallow>0.) {
        float streaks=noise3(vec3(world.xz*13.,seconds*speed*.56));
        float bubbles=noise3(vec3(world.xz*48.,seconds*speed*.88));
        float fringe=1.-smoothstep(.003,.024+.052*streaks,shore);
        float crest=fringe*smoothstep(.44,.8,.55*streaks+.45*bubbles);
        c=mix(c,.8*skyLight+.063*irradiance,foam*crest);
    }
    lit=vec4(min(c,vec3(60000.)),1.);
    geometric=vec4(N,0.);
    ids=uvec4(objectID,material,0);
}
