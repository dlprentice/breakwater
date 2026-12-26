#version 450 core
#include "common.glsl"
layout(binding=0) uniform sampler2D colorBuffer;
layout(binding=1) uniform sampler2D depthBuffer;
layout(binding=2) uniform sampler2D normalBuffer;
uniform mat4 worldFromClip;
uniform float exposure, fogDensity, nearZ, farZ;
uniform uint sampleScale;
in vec2 uv;
layout(location=0) out vec4 outputColor;

vec3 worldAt(vec2 p,float d) {
    vec4 q=worldFromClip*vec4(p*2.-1.,d,1.);
    return q.xyz/q.w;
}

float occlusion(vec2 at,vec3 n,vec3 p,float dist) {
    float sum=0.;
    vec2 size=textureSize(depthBuffer,0);
    float radius=clamp(.061*size.y/max(dist,.06),2.,70.*float(sampleScale));
    vec2 dir=vec2(.9063,.4226);
    for(int i=1;i<=12;++i) {
        vec2 st=at+dir*(radius*float(i)/12.)/size;
        dir=mat2(-.73737,.67549,-.67549,-.73737)*dir;
        float depth=textureLod(depthBuffer,st,0.).r;
        if(depth==0. || max(abs(st.x-.5),abs(st.y-.5))>.5) continue;
        vec3 v=worldAt(st,depth)-p;
        float len=length(v);
        sum+=saturate(dot(n,v)/max(len,.00001)-.065)*(1.-smoothstep(.035,.19,len));
    }
    return max(.38,1.-sum*.134);
}

vec3 displayRGB(vec3 c) {
    c=clamp(c,0.,1.);
    return mix(12.92*c,1.055*pow(c,vec3(1./2.4))-.055,step(.0031308,c));
}

vec3 tone(vec3 c) {
    c=max(c,vec3(0.));
    // A gentle shoulder with the hottest highlights tending toward white.
    c*=exposure*.88;
    vec3 mapped=(c*(2.51*c+.03))/(c*(2.43*c+.59)+.14);
    return mix(mapped,vec3(dot(mapped,vec3(.2126,.7152,.0722))),.06);
}

#ifdef PARTICLES
layout(binding=9) uniform sampler2D particleLayer;
layout(binding=12) uniform sampler2D particleGlow;
vec3 under(vec2 at) {
#else
vec3 shade(vec2 at) {
#endif
    ivec2 where=ivec2(at*vec2(textureSize(colorBuffer,0)));
    float d=texelFetch(depthBuffer,where,0).r;
    vec4 hdr=texelFetch(colorBuffer,where,0);
    if((style&16u)!=0u) return hdr.rgb;
    vec3 pos=worldAt(at,d);
    vec3 ray=safeUnit(pos-eye);
#ifdef WEATHER
    if(d==0.) return daylight(ray)+irradiance*11.*smoothstep(.99987,.99993,dot(ray,towardSun))*solarDisc;
    vec3 sky=airLight(ray);
#else
    vec3 sky=daylight(ray)+irradiance*11.*smoothstep(.99987,.99993,dot(ray,towardSun));
    if(d==0.) return sky;
#endif
    float distanceToSurface=length(pos-eye);
    vec3 n=texelFetch(normalBuffer,where,0).xyz;
    float ao=mix(occlusion(at,n,pos,distanceToSurface),1.,saturate(hdr.a));
#ifdef WEATHER
    if(airProfile.x>=0.)
        return mix(sky,hdr.rgb*ao,transmittance(fogDensity,distanceToSurface,0.,eye.y,pos.y));
#endif
    float density=fogDensity*exp(clamp(-.025*pos.y,-2.,2.));
    return mix(sky,hdr.rgb*ao,exp(-density*distanceToSurface));
}

#ifdef PARTICLES
vec3 shade(vec2 at) {
    ivec2 where=ivec2(at*vec2(textureSize(colorBuffer,0)));
    vec4 p=texelFetch(particleLayer,where,0);
    return min(vec3(60000.),32.*p.rgb+(1.-p.a)*under(at));
}
#endif

void main() {
    vec2 texel=float(sampleScale)/vec2(textureSize(colorBuffer,0));
    vec3 c;
    if(sampleScale==2u) {
        // Resolve in scene-linear light. Each sample has its own sky or surface,
        // depth, normal, fog and contact term. UI is composited once afterwards.
        vec2 d=texel*.25;
        c=.25*(shade(uv-d)+shade(uv+d)+shade(uv+vec2(-d.x,d.y))+shade(uv+vec2(d.x,-d.y)));
    } else {
        c=shade(uv);
    }
    if((style&16u)!=0u) {
        outputColor=vec4(displayRGB(c),1.);
        return;
    }
    vec3 bloom=vec3(0.);
    for(int j=1;j<=4;++j) {
        float r=exp2(float(j)+.45);
        vec2 off=texel*r;
        vec3 b=vec3(0.);
        for(int i=0;i<6;++i) {
            float angle=float(i)*1.04719755+float(j)*.37;
            vec2 st=uv+vec2(cos(angle),sin(angle))*off;
#ifdef PARTICLES
            b+=max(textureLod(particleGlow,st,float(j+int(sampleScale)-1)).rgb-1.5,vec3(0));
#else
            b+=max(textureLod(colorBuffer,st,float(j+int(sampleScale)-1)).rgb-1.5,vec3(0));
#endif
        }
        bloom+=b/24.;
    }
    c+=bloom*.14;
    float vignette=1.-.105*dot(uv*2.-1.,uv*2.-1.);
    c=tone(c*vignette);
    outputColor=vec4(displayRGB(c),1.);
}
