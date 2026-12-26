#version 450 core
#define WEATHER
#include "common.glsl"
layout(binding=8) uniform sampler2D opaqueDepth;
layout(binding=9) uniform sampler2D physicalDepth;
layout(binding=13) uniform sampler3D densityField;
uniform float nearZ,farZ,fogDensity,waterLevel;
uniform uint mirrored,wet;
in vec2 disc;
in vec3 world;
flat in vec4 tint;  // scene-linear premultiplied colour plus emission, opacity
flat in vec4 shape; // soft distance, rim fraction, turbulence, phase
flat in float integrate;
flat in vec3 discHeight;
layout(location=0) out vec4 layer;
layout(location=1) out vec4 pathData;

float metres(float d) {
    return (nearZ*farZ)/(nearZ+d*(farZ-nearZ));
}

float lattice(vec3 p) {
    vec3 f=fract(p);
    vec3 uv=floor(p)+f*f*(3.-2.*f)+.5;
    return textureLod(densityField,uv/vec3(textureSize(densityField,0))+vec3(.5,.5,0.),0.).r;
}

void main() {
    float r=length(disc);
    float halfPixel=min(.49,.5*fwidth(r));
    vec2 dx=dFdx(disc),dy=dFdy(disc);
    if((integrate<=0. && r>=1.) || (mirrored!=0u && world.y<=waterLevel)) discard;
    float z=texelFetch(physicalDepth,ivec2(gl_FragCoord.xy),0).r;
    // Reversed Z. Empty sky never limits a particle inside the frustum.
    if(z>0. && gl_FragCoord.z<=z) discard;
    // Clip the original footprint at the surface, including subpixel taps.
    // In the direct view water exists only where it won the depth test.
    bool waterClip=mirrored!=0u;
    if(!waterClip && wet!=0u && integrate>0. && z>0.)
        waterClip=texelFetch(opaqueDepth,ivec2(gl_FragCoord.xy),0).r<z;
    if(waterClip && discHeight.z+length(discHeight.xy)<=waterLevel) discard;
    float dist=length(world-eye);
    float visible=1.;
    if(shape.x>0. && z>0.) {
        float front=metres(gl_FragCoord.z);
        float gap=(metres(z)-front)*(dist/front);
        visible=smoothstep(0.,shape.x,gap);
    }
    float rim=max(max(2.*halfPixel,shape.y),.0001);
    if(shape.z>0.) {
        // A continuous field tied to the sprite. Only the caller moves its phase.
        vec3 seed=vec3(disc*2.7,shape.w);
        float billow=.55*lattice(seed)+.28*lattice(seed*2.11+7.3)
                    +.12*lattice(seed*4.37)+.05*lattice(seed*8.82);
        float strength=1.-smoothstep(.65,1.,r);
        r+=shape.z*strength*max(-r*.33,(.53-billow)*.82);
        visible*=mix(1.,smoothstep(.12,.78,billow),shape.z);
    }
    float coverage=1.-smoothstep(1.-rim,1.,r);
    if(integrate>0.) {
        float sum=0.;
        for(int j=0;j<4;++j) for(int i=0;i<4;++i) {
            vec2 q=disc+.25*((float(i)-1.5)*dx+(float(j)-1.5)*dy);
            if(waterClip && dot(discHeight.xy,q)+discHeight.z<=waterLevel) continue;
            sum+=1.-smoothstep(1.-max(.0001,shape.y),1.,length(q));
        }
        coverage=mix(coverage,sum/16.,integrate);
    }
    visible*=coverage;
    if(visible<=0.) discard;

    float path=dist,prior=0.,startY=eye.y;
    if(mirrored!=0u) {
        // The final water sample accounts for the near leg in the main pass.
        prior=dist*clamp((waterLevel-eye.y)/(world.y-eye.y),0.,1.);
        path=dist-prior;
        startY=waterLevel;
    }
    float density=fogDensity;
    if(mirrored==0u) density*=exp(clamp(-.025*world.y,-2.,2.));
    float t=airProfile.x<0. ? exp(-density*path) :
            transmittance(fogDensity,path,prior,startY,world.y);
    vec3 color=tint.rgb*t;
    pathData=vec4(0.);
    if(mirrored!=0u && airProfile.x>=0.) {
        // Retain per-particle extinction. Postpone the scattered light
        // and the change in path length until the displaced tap is known.
        float weight=visible*max(tint.a,min(1.,max(tint.r,max(tint.g,tint.b))));
        pathData=vec4(t*tint.a*visible,4.*gl_FragCoord.z*weight,weight,tint.a*visible);
    } else {
        vec3 haze=min(vec3(60000.),airLight(safeUnit(world-eye)));
        color+=haze*(tint.a*(1.-t));
    }
    // Headroom for overlapping additive contributions in a half-float layer.
    layer=vec4(color*(visible/32.),tint.a*visible);
}
