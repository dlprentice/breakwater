#version 450 core
#include "common.glsl"
in vec3 world,objectPos,objectNormal,nrm;
in vec4 tanSign,linearColor;
in vec2 uv;
layout(location=0) out vec4 lit;
layout(location=1) out uvec4 ids;
layout(location=2) out vec4 geometric;

layout(binding=0) uniform sampler2DShadow shadowDepth;
layout(binding=1) uniform sampler2D baseMap;
layout(binding=2) uniform sampler2D normalMap;
layout(binding=3) uniform sampler2D packedMap;
layout(binding=4) uniform sampler2D glowMap;
uniform mat4 lightClip;
uniform vec3 base, emission, point, intensity;
uniform float roughness, metallic, normalScale, wear, shadowScale;
uniform uint maps, material, finish;
uniform uvec2 objectID;

float visibility(vec3 n) {
    float bias=1.0-max(dot(n,towardSun),0.0);
    vec3 pos=world+n*shadowScale*(.42+1.1*bias);
    vec3 q=(lightClip*vec4(pos,1.0)).xyz;
    vec2 p=q.xy*.5+.5;
    if(max(abs(q.x),abs(q.y))>=1.0 || q.z<=0.0 || q.z>=1.0) return 1.0;
    float v=0.0;
    vec2 scale=1.0/textureSize(shadowDepth,0);
    for(int i=-1;i<=1;i++) for(int j=-1;j<=1;j++) {
        float w=(i==0?2.:1.)*(j==0?2.:1.);
        v+=w*texture(shadowDepth,vec3(p+vec2(i,j)*scale*1.18,q.z-.000055));
    }
    float edge=smoothstep(.85,1.0,max(abs(q.x),abs(q.y)));
    return mix(v/16.0,1.0,edge);
}

vec3 brdf(vec3 N,vec3 V,vec3 L,vec3 color,float rough,float metal) {
    vec3 H=safeUnit(V+L);
    float nv=max(.001,dot(N,V)),nl=max(0.,dot(N,L));
    float nh=max(0.,dot(N,H)),vh=max(0.,dot(V,H));
    float a=rough*rough,a2=a*a;
    float x=nh*nh*(a2-1.)+1.;
    float D=a2/max(pi*x*x,1e-7);
    float vis=.5/max(nl*sqrt(nv*nv*(1.-a2)+a2)+nv*sqrt(nl*nl*(1.-a2)+a2),.00001);
    vec3 f0=mix(vec3(.04),color,metal);
    vec3 F=f0+(1.-f0)*pow(1.-saturate(vh),5.);
    return ((1.-F)*(1.-metal)*color/pi+D*vis*F)*nl;
}

#ifdef LOCAL_LIGHTS
layout(binding=5) uniform samplerCubeArray shadowCubes;
uniform uint lampCount;
uniform vec4 lampPosition[16], lampPower[16];
uniform int lampCube[16];

float largest(vec3 p) {
    vec3 a=abs(p);
    return max(a.x,max(a.y,a.z));
}

// Compare the receiver plane at each sampled texel centre. A single reference
// depth for the whole footprint can let tilted blockers vanish at cube seams.
float lampTap(int layer,vec3 ray,vec3 delta,vec3 plane,float reach,float size) {
    // Re-project border taps into the adjacent face before finding their centres.
    float major=largest(ray);
    vec3 p=ray/major;
    vec3 centre=(floor((p*.5+.5)*size)+.5)*(2./size)-1.;
    centre=clamp(centre,vec3(-1.+1./size),vec3(1.-1./size));
    if(abs(ray.x)==major) centre.x=sign(p.x);
    else if(abs(ray.y)==major) centre.y=sign(p.y);
    else centre.z=sign(p.z);
    float stored=textureLod(shadowCubes,vec4(centre,float(layer)),0.).r;
    if(stored<=0.) return 1.;
    float z=largest(delta);
    float denom=dot(plane,centre);
    float numer=dot(plane,delta);
    if(abs(denom)>1e-6 && numer*denom>0.) z=numer/denom;
    // Greater is closer in the reversed depth maps. Bias by a fraction of
    // a millimetre plus a small relative tolerance for transform roundoff.
    float test=.005/(reach-.005)*(reach/max(.005,z*.99995-.00018)-1.);
    return step(stored,test);
}

float localVisibility(int layer,vec3 delta,vec3 plane,float reach) {
    float z=largest(delta);
    if(z<=.005) return 1.;
    vec3 p=delta/z;
    vec3 u=vec3(1,0,0), v=vec3(0,1,0);
    if(abs(delta.x)==z) u=vec3(0,0,1);
    else if(abs(delta.y)==z) v=vec3(0,0,1);
    float size=float(textureSize(shadowCubes,0).x);
    vec2 at=vec2(dot(p,u),dot(p,v));
    vec2 f=fract((at*.5+.5)*size-.5);
    vec3 du=u*(2./size),dv=v*(2./size);
    vec3 q=p-du*f.x-dv*f.y;
    float a=lampTap(layer,q,delta,plane,reach,size);
    float b=lampTap(layer,q+du,delta,plane,reach,size);
    float c=lampTap(layer,q+dv,delta,plane,reach,size);
    float d=lampTap(layer,q+du+dv,delta,plane,reach,size);
    // A cube corner shares three face texels. A fourth, diagonal lookup has
    // no unique face. Using the mean prevents a jump on a change of major axis.
    if(all(greaterThan(abs(at),vec2(1.-1./size)))) {
        if(at.y<0.) {
            if(at.x<0.) a=(b+c+d)/3.;
            else b=(a+c+d)/3.;
        } else {
            if(at.x<0.) c=(a+b+d)/3.;
            else d=(a+b+c)/3.;
        }
    }
    return mix(mix(a,b,f.x),mix(c,d,f.x),f.y);
}

vec3 localLighting(vec3 N,vec3 V,vec3 albedo,float r,float m) {
    vec3 plane=safeUnit(cross(dFdx(world),dFdy(world)));
    vec3 value=vec3(0.);
    for(uint i=0u;i<lampCount;++i) {
        vec3 d=lampPosition[i].xyz-world;
        float reach=lampPosition[i].w;
        float d2=dot(d,d);
        if(d2>=reach*reach || dot(N,d)<=0.) continue;
        float t=d2/(reach*reach);
        float window=1.-t*t;
        float radius=lampPower[i].w;
        float gain=window*window/max(d2,radius*radius);
        int layer=lampCube[i];
        if(layer>=0) gain*=localVisibility(layer,-d,plane,reach);
        value+=brdf(N,V,safeUnit(d),albedo,r,m)*lampPower[i].rgb*gain;
    }
    return value;
}
#endif

void main() {
    vec3 N=safeUnit(nrm);
    vec3 T=safeUnit(tanSign.xyz-N*dot(N,tanSign.xyz));
    vec3 B=cross(N,T)*tanSign.w;
    vec3 albedo=base*linearColor.rgb;
    if((maps&1u)!=0u) albedo*=texture(baseMap,uv).rgb;
    if((maps&2u)!=0u) {
        vec3 nm=texture(normalMap,uv).xyz*2.-1.;
        N=safeUnit(mat3(T,B,N)*vec3(nm.xy*normalScale,nm.z));
    }
    if(!gl_FrontFacing) N=-N;
    float r=roughness, m=metallic;
    if((maps&4u)!=0u) {
        vec3 data=texture(packedMap,uv).rgb;
        r*=data.g;
        m*=data.b;
    }
    vec3 glow=emission;
    if((maps&8u)!=0u) glow*=texture(glowMap,uv).rgb;
    vec3 V=safeUnit(eye-world);
    if(wear>0. && (style&16u)==0u) {
        vec3 p=objectPos;
        float dirt=fbm(p*vec3(7.,1.9,6.)+vec3(.2,0.,.44));
        float grain=noise3(p*178.);
        vec3 an=abs(safeUnit(objectNormal));
        float edge=saturate((1.-max(max(an.x,an.y),an.z))*5.);
        float scrape=fbm(p*vec3(38.,86.,37.)+5.*dirt);
        float chipped=wear*smoothstep(.68,.85,scrape+.22*edge+.15*(grain-.5));
        albedo*=1.+wear*(.38*(dirt-.5)+.115*(grain-.5));
        albedo=mix(albedo,mix(vec3(.32,.31,.25),vec3(.12,.053,.018),smoothstep(.42,.64,dirt)),chipped);
        r=mix(r+.21*wear*(grain-.42)+.17*wear*(.5-dirt),.48,chipped);
        m=mix(m,.83,chipped);
        N=safeUnit(N+(T*(grain-.5)+B*(noise3(p*220.+13.)-.5))*.055*wear);
    }
    r=clamp(r,.055,1.);
    m=saturate(m);
    float nv=saturate(dot(N,V));
    vec3 f0=mix(vec3(.04),albedo,m);
    vec3 fresnel=f0+(max(vec3(1.-r),f0)-f0)*pow(1.-nv,5.);
    vec3 R=reflect(-V,N);
    vec3 hemi=mix(vec3(.112,.091,.075),skyLight*1.25,.5+.5*N.y);
    vec3 reflection=mix(daylight(R),hemi,r*r);
    vec3 ambient=albedo*(1.-m)*hemi*.71+fresnel*reflection*(1.-.38*r);
    vec3 sun=brdf(N,V,towardSun,albedo,r,m)*irradiance*visibility(N);
    vec3 d=point-world;
    vec3 lamp=brdf(N,V,safeUnit(d),albedo,r,m)*intensity/max(dot(d,d),.0064);
    vec3 value=sun+ambient+lamp+glow;
#ifdef LOCAL_LIGHTS
    value+=localLighting(N,V,albedo,r,m);
#endif
    if((style&16u)!=0u) value=albedo;
    lit=vec4(min(value,vec3(60000.0)),max(max(glow.r,glow.g),glow.b));
    ids=uvec4(objectID,material,0);
    geometric=vec4(N,0.);
}
