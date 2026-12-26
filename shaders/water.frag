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
#ifdef WEATHER
uniform mat4 worldFromMirror;
#endif
uniform vec3 body;
uniform float mirrorScale, slope, azimuth, speed, foam, fogDensity, nearZ, farZ;
layout(binding=6) uniform sampler2D reflectionColor;
layout(binding=7) uniform sampler2D reflectionDepth;
layout(binding=8) uniform sampler2D opaqueDepth;
uniform uint rippleCount;
uniform vec4 rings[16],waveshape[16];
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

// Local XZ slopes and visible foam from one compact wave packet.
vec3 sampleRing(vec2 delta,float d,vec4 shape,vec4 wave) {
    float gap=d-shape.z;
    if(abs(gap)>=shape.w) return vec3(0.);
    vec2 radial=delta/max(.00001,d);
    float q=gap/shape.w;
    float amplitude=(1.-q*q)*(1.-q*q);
    float phase=(2.*pi/wave.x)*gap+wave.z;
    float slope=-wave.y*amplitude*sin(phase)*smoothstep(0.,.125*wave.x,d);
    float white=wave.w*amplitude*smoothstep(-.32,1.,cos(phase));
    return vec3(radial*slope,white);
}

// Box integral of cos(phase) with a locally planar phase gradient.
// The first two components are radians per screen pixel.
float phaseMean(vec3 f) {
    vec2 x=max(abs(f.xy)*.5,vec2(.0001));
    vec2 transfer=sin(x)/x;
    return transfer.x*transfer.y*cos(f.z);
}

// Radii and phase come from the caller. Camera motion affects sampling only.
float contact(inout vec3 normal) {
    // Invert the perspective interpolation at each subpixel. The
    // derivative of relativeXZ alone gives the adjacent pixel's interval.
    float w=gl_FragCoord.w;
    vec2 dw=vec2(dFdx(w),dFdy(w))/w;
    vec2 dx=dFdx(relativeXZ*w)/w-relativeXZ*dw.x;
    vec2 dy=dFdy(relativeXZ*w)/w-relativeXZ*dw.y;
    float corner2=.25*(dot(dx,dx)+dot(dy,dy)+2.*abs(dot(dx,dy)));
    float corner=sqrt(corner2);
    // A projected corner can reach past the linearised footprint,
    // particularly where this pixel straddles the horizon.
    float reach=corner/max(.01,1.-.5*(abs(dw.x)+abs(dw.y)));
    float dry=1.;
    vec4 openTap[4]=vec4[4](vec4(1.),vec4(1.),vec4(1.),vec4(1.));
    vec2 grad=vec2(0.);
    // Unresolved carriers at this pixel. The fourth value scales the
    // first harmonic relative to the mean dry fraction.
    vec4 packets[16];
    int activePackets=0;
    float correction=0.;
    float uniformDry=1.;
    for(uint i=0u;i<rippleCount;++i) {
        vec4 shape=rings[i];
        vec2 delta=relativeXZ-shape.xy;
        float d=length(delta);
        if(abs(d-shape.z)>=shape.w+reach) continue;
        vec4 wave=waveshape[i];
        // Include curvature across a long grazing footprint. The radial
        // derivative alone vanishes tangentially and at the centre.
        vec2 radial=delta/max(.00001,d);
        float curve=2.*corner2/max(1e-8,d+sqrt(d*d+corner2));
        vec2 along=vec2(dot(radial,dx),dot(radial,dy));
        float footprint=max(curve,length(along));
        float envelope=footprint/(2.*shape.w);
        if(envelope>=2.5) continue;
        float carrier=footprint/wave.x;
        float cycles=max(carrier,envelope);
        vec3 value=sampleRing(delta,d,shape,wave);
        if(cycles<=.10) {
            dry*=1.-value.z;
        } else {
            // Resolve only the affected patch. Avoid losing the entire
            // bright crest when its width is less than one screen pixel.
            float weight=smoothstep(.10,.35,cycles);
            float fade=1.-smoothstep(1.75,2.5,envelope);
            float average=smoothstep(1.40,2.25,carrier);
            if(average==1. && wave.w==0.) continue;
            // Antialias short waves independently of the spatial envelope.
            // The periodic smoothstep(-.32,1,cos(t)) has mean .382132 and
            // first cosine amplitude .560974. Include the sum and difference
            // phases: a pixel may span many cycles of each individual wave
            // but less than one cycle of the beat between them.
            float mean=.382132;
            if(average>0. && wave.w>0.) {
                vec3 f=vec3(along,d-shape.z)*(2.*pi/wave.x);
                f.z+=wave.z;
                float linear=smoothstep(curve,2.*curve+.00001,length(along));
                float scale=linear*.560974;
                float c=phaseMean(f);
                mean+=scale*c;
                float q=(d-shape.z)/shape.w;
                float a=max(0.,1.-q*q);
                float power=wave.w*fade*average*a*a;
                float openFraction=1.-mean*power;
                float weightF=scale*power/openFraction;
                // Second-order expansion of the product of dry fractions.
                // Count each contributing pair once. Choosing a single
                // dominant packet made the result jump when strengths crossed.
                if(weightF>0.) {
                    for(int k=0;k<activePackets;++k) {
                        vec4 other=packets[k];
                        float joint=.5*(phaseMean(f-other.xyz)+phaseMean(f+other.xyz));
                        correction+=weightF*other.w*(joint-c*phaseMean(other.xyz));
                    }
                    packets[activePackets++]=vec4(f,weightF);
                }
                // Several crests per pixel and less than one percent of
                // the envelope width. Tilt has already averaged to zero,
                // so skip the 16 spatial taps over this nearly flat patch.
                if(average==1. && envelope<=.01) {
                    uniformDry*=openFraction;
                    continue;
                }
            }
            vec2 sum=vec2(0.);
            for(int j=0;j<4;++j) {
                vec4 cover;
                for(int k=0;k<4;++k) {
                    // Rotated grid with sixteen distinct X and Y phases.
                    vec2 uv=(vec2(4*j+k,4*k+3-j)-7.5)/16.;
                    vec2 p=delta+(uv.x*dx+uv.y*dy)/max(.01,1.+dot(uv,dw));
                    float distance=length(p);
                    vec3 tap=sampleRing(p,distance,shape,wave);
                    sum+=tap.xy;
                    // Unresolved crests have zero mean tilt but retain
                    // their average whiteness within a visible packet.
                    float q=(distance-shape.z)/shape.w;
                    float a=max(0.,1.-q*q);
                    float white=wave.w*a*a*mean;
                    cover[k]=mix(tap.z,white,average);
                }
                // Composite overlapping rings on the same rays. Taking
                // the union of the separately averaged areas leaks foam.
                openTap[j]*=1.-fade*mix(vec4(value.z),cover,weight);
            }
            value.xy=mix(value.xy,sum/16.,weight)*fade*(1.-average);
        }
        grad+=value.xy;
    }
    if(any(notEqual(grad,vec2(0.)))) {
        normal.xz-=normal.y*grad;
        normal=normalize(normal);
    }
    float openArea=dot(openTap[0]+openTap[1]+openTap[2]+openTap[3],vec4(.0625));
    return 1.-dry*clamp(openArea*uniformDry*(1.+correction),0.,1.);
}

// Colour and coverage must share a footprint at an edge. Clear texels
// contribute sky directly instead of darkening their opaque neighbours.
#ifdef PARTICLES
layout(binding=9) uniform sampler2D mirroredLayer;
#ifdef WEATHER
layout(binding=12) uniform sampler2D particlePath;
#endif
vec4 reflectedBase(ivec2 pixel, vec3 sky, float heightDepth, float rayFactor) {
#else
vec4 reflectedTap(ivec2 pixel, vec3 sky, float heightDepth, float rayFactor) {
#endif
    pixel=clamp(pixel,ivec2(0),textureSize(reflectionDepth,0)-1);
    float z=texelFetch(reflectionDepth,pixel,0).r;
    if(z==0.) return vec4(sky,0.);
    float extra=max(0.,depthMetres(z)-heightDepth)*rayFactor;
    vec3 light=texelFetch(reflectionColor,pixel,0).rgb;
#ifdef WEATHER
    vec2 st=(vec2(pixel)+.5)/vec2(textureSize(reflectionDepth,0));
    vec4 point=worldFromMirror*vec4(2.*st-1.,z,1.);
    vec3 end=point.xyz/point.w;
    // Each displaced tap can hit a different surface. Only the first
    // segment is shared. Start the second at this water sample.
    vec3 segment=end-world;
    float transmission=airProfile.x<0. ? exp(-fogDensity*extra) :
            transmittance(fogDensity,length(segment),length(world-eye),world.y,end.y);
    return vec4(mix(airLight(safeUnit(segment)),light,transmission),1.);
#else
    return vec4(mix(sky,light,exp(-fogDensity*extra)),1.);
#endif
}

#ifdef PARTICLES
vec4 reflectedTap(ivec2 pixel,vec3 sky,float heightDepth,float rayFactor) {
    pixel=clamp(pixel,ivec2(0),textureSize(reflectionDepth,0)-1);
    vec4 base=reflectedBase(pixel,sky,heightDepth,rayFactor);
    vec4 p=texelFetch(mirroredLayer,pixel,0);
    vec3 spray=32.*p.rgb;
#ifdef WEATHER
    if(airProfile.x>=0. && (p.a>0. || any(greaterThan(spray,vec3(0.))))) {
        vec3 optical=texelFetch(particlePath,pixel,0).rgb;
        // Use the contributing particles' mean reversed depth for the
        // correction only. Their own attenuation and order remain separate.
        float z=clamp(.25*optical.y/max(optical.z,1e-8),0.,1.);
        vec2 uv=(vec2(pixel)+.5)/vec2(textureSize(reflectionDepth,0));
        vec4 q=worldFromMirror*vec4(2.*uv-1.,z,1.);
        vec3 end=q.xyz/q.w;
        end.y=max(end.y,world.y);
        vec3 virtualEye=vec3(eye.x,2.*world.y-eye.y,eye.z);
        float total=length(end-virtualEye);
        float first=total*(world.y-virtualEye.y)/max(1e-6,end.y-virtualEye.y);
        float initial=transmittance(fogDensity,total-first,first,world.y,end.y);
        float actual=transmittance(fogDensity,length(end-world),length(world-eye),world.y,end.y);
        // Avoid amplifying half-float residuals when almost no light remains.
        float correction=initial>1e-4 ? min(8.,actual/initial) : 1.;
        vec3 light=airLight(safeUnit(end-world));
        spray=spray*correction+light*max(0.,p.a-optical.x*correction);
    }
#endif
    return vec4(min(vec3(60000.),spray+(1.-p.a)*base.rgb),
                p.a+(1.-p.a)*base.a);
}
#endif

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
    float froth=0.;
    if(rippleCount!=0u) froth=contact(N);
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
#ifdef WEATHER
    sunDisc*=solarDisc;
#endif
    c+=irradiance*sunDisc*f*(1.-valid)*smoothstep(-.02,.1,towardSun.y);
    if(foam>0. && shallow>0.) {
        float streaks=noise3(vec3(world.xz*13.,seconds*speed*.56));
        float bubbles=noise3(vec3(world.xz*48.,seconds*speed*.88));
        float fringe=1.-smoothstep(.003,.024+.052*streaks,shore);
        float crest=fringe*smoothstep(.44,.8,.55*streaks+.45*bubbles);
        c=mix(c,.8*skyLight+.063*irradiance,foam*crest);
    }
    if(froth>0.) c=mix(c,.8*skyLight+.063*irradiance,froth);
    lit=vec4(min(c,vec3(60000.)),1.);
    geometric=vec4(N,0.);
    ids=uvec4(objectID,material,0);
}
