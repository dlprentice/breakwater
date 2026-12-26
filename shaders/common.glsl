const float pi = 3.14159265359;
uniform vec3 eye, towardSun, irradiance, skyLight;
uniform float seconds;
uniform uint style;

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
vec3 daylight(vec3 r) {
    float h = pow(saturate(r.y),.48);
    float mu = max(dot(r,towardSun),0.0);
    vec3 high=skyLight*vec3(.32,.62,1.05);
    vec3 pale=vec3(.87,.9,.92)*skyLight.b+irradiance*.055;
    vec3 sky=mix(pale,high,h);
    sky += irradiance*(.085*pow(mu,7.0)+.09*pow(mu,85.0));
    return mix(vec3(.105,.099,.092),sky,smoothstep(-.38,.035,r.y));
}
