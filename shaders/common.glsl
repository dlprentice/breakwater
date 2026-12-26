const float pi = 3.14159265359;
uniform vec3 eye, towardSun, irradiance, skyLight;
uniform float seconds;
uniform uint style;
#ifdef WEATHER
layout(binding=10) uniform sampler2D skyImage;
uniform vec3 panorama; // yaw in turns, linear energy, angular texel footprint or -1
layout(binding=11) uniform sampler2D skyNext;
uniform vec3 northPole, southPole;
uniform float solarDisc, skyMix, polarRadius;
uniform vec3 airColor, airProfile;
uniform float airGlow;
#endif

float saturate(float x) { return clamp(x,0.0,1.0); }
vec3 safeUnit(vec3 x) { return x*inversesqrt(max(dot(x,x),1e-14)); }
float hash31(vec3 p) {
    p = fract(p*vec3(.1031,.1030,.0973));
    p += dot(p,p.yzx + 33.33);
    return fract((p.x+p.y)*p.z);
}
float noise3(vec3 p) {
    vec3 c=floor(p), f=fract(p);
    f=f*f*(3.0-2.0*f);
    vec3 o=vec3(1,0,0);
    return mix(mix(mix(hash31(c),hash31(c+o),f.x),
                   mix(hash31(c+o.yxz),hash31(c+o+o.yxz),f.x),f.y),
               mix(mix(hash31(c+o.zyx),hash31(c+o+o.zyx),f.x),
                   mix(hash31(c+o.yxz+o.zyx),hash31(c+1),f.x),f.y),f.z);
}
float fbm(vec3 p) {
    return .55*noise3(p) + .28*noise3(p*2.11+7.3) + .12*noise3(p*4.37) + .05*noise3(p*8.82);
}
#ifdef WEATHER
vec3 skyGradient(vec3 r) {
#else
vec3 daylight(vec3 r) {
#endif
    float h = pow(saturate(r.y),.48);
    float mu = max(dot(r,towardSun),0.0);
    vec3 high=skyLight*vec3(.32,.62,1.05);
    vec3 pale=vec3(.87,.9,.92)*skyLight.b+irradiance*.055;
    vec3 sky=mix(pale,high,h);
    sky += irradiance*(.085*pow(mu,7.0)+.09*pow(mu,85.0));
    return mix(vec3(.105,.099,.092),sky,smoothstep(-.38,.035,r.y));
}

#ifdef WEATHER
vec3 daylight(vec3 r) {
    if(panorama.z>=0.) {
        // Use the direction itself. A projected sky dome would occlude the
        // far plane and change both depth and picking. Explicit LOD avoids
        // a derivative spike where the wrapped longitude crosses the seam.
        float radius=length(r.xz);
        float azimuth=radius>1e-7 ? (r.z==0. ? sign(r.x)*(.5*pi) : atan(r.x,-r.z)) : 0.;
        vec2 uv=vec2(.5+panorama.x+azimuth/(2.*pi),(r.y==0. ? .5 : atan(radius,r.y)/pi));
        float lod=log2(max(1.,panorama.z/max(radius,.125)));
        vec3 radiance=textureLod(skyImage,uv,lod).rgb;
        if(skyMix>0.) radiance=mix(radiance,textureLod(skyNext,uv,lod).rgb,skyMix);
        vec3 pole=r.y>0. ? northPole : southPole;
        radiance=mix(pole,radiance,smoothstep(0.,polarRadius,radius));
        return min(radiance*panorama.y,vec3(60000.));
    }
    return skyGradient(r);
}

// The source of light scattered into air is broad. Sampling the distant
// image here would print a cloud or a bright disc on an opaque mountain.
vec3 airLight(vec3 r) {
    if(airProfile.x<0.) return skyGradient(r);
    return airColor+irradiance*(airGlow*pow(saturate(dot(r,towardSun)),8.));
}

// Mean of exp(-k * max(y-base,0)) on one straight segment. Integrate
// the constant-density portion separately. Avoid subtraction at small k*dy.
float meanDensity(float a,float b) {
    float lo=min(a,b)-airProfile.y;
    float hi=max(a,b)-airProfile.y;
    if(hi<=0. || airProfile.z==0.) return 1.;
    float upper=lo>=0. ? 1. : hi/(hi-lo);
    float base=max(0.,lo);
    float x=(hi-base)*airProfile.z;
    float avg=x<.003 ? 1.-.5*x+x*x/6. : (1.-exp(-x))/x;
    return mix(1.,exp(-base*airProfile.z)*avg,upper);
}

float transmittance(float density,float path,float prior,float y0,float y1) {
    float skip=max(0.,airProfile.x-prior);
    if(path<=skip || density==0.) return 1.;
    float begin=mix(y0,y1,skip/path);
    return exp(-density*(path-skip)*meanDensity(begin,y1));
}
#endif
