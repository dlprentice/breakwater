#version 450 core
// A single-frame estimate of coverage along a locally straight contrast edge.
// Work in display luma for classification and approximate linear light for the blend.
layout(binding=0) uniform sampler2D encoded;
layout(location=0) out vec4 resolved;
const ivec2 X=ivec2(1,0),Y=ivec2(0,1);
vec3 pixel(ivec2 p) {
    return texelFetch(encoded,clamp(p,ivec2(0),textureSize(encoded,0)-1),0).rgb;
}
float luma(vec3 c) { return dot(c,vec3(.2126,.7152,.0722)); }
float at(ivec2 p) { return luma(pixel(p)); }
vec2 endpoint(ivec2 p,ivec2 normal,ivec2 along,float mid,float contrast) {
    // Stop at a break in the two rows straddling this edge.
    for(int i=1;i<=10;++i) {
        ivec2 q=p+i*along;
        float center=.5*(at(q)+at(q+normal));
        float offset=center-mid;
        if(abs(offset)>.24*contrast) return vec2(float(i)-.5,offset);
    }
    return vec2(10.5,0.);
}
void main() {
    ivec2 p=ivec2(gl_FragCoord.xy);
    vec3 original=pixel(p);
    resolved=vec4(original,1.);
    float c=luma(original);
    float a=at(p-X),b=at(p+X),d=at(p-Y),e=at(p+Y);
    float low=min(c,min(min(a,b),min(d,e)));
    float high=max(c,max(max(a,b),max(d,e)));
    float contrast=high-low;
    if(contrast<max(.037,.13*high)) return;
    float ad=at(p-X-Y),ae=at(p-X+Y),bd=at(p+X-Y),be=at(p+X+Y);
    // Prefer the axis along which three parallel differences agree.
    float horizontal=abs((b-a)*2.+bd-ad+be-ae);
    float vertical=abs((e-d)*2.+ae-ad+be-bd);
    ivec2 n=horizontal>vertical ? (abs(c-a)>abs(c-b)?-X:X) : (abs(c-d)>abs(c-e)?-Y:Y);
    vec3 neighbor=pixel(p+n);
    float other=luma(neighbor);
    float jump=abs(c-other);
    if(jump<.42*contrast) return;
    float mid=.5*(c+other);
    ivec2 t=ivec2(-n.y,n.x);
    vec2 left=endpoint(p,n,-t,mid,jump);
    vec2 right=endpoint(p,n,t,mid,jump);
    vec2 nearEnd=left.x<right.x?left:right;
    // Only blend the end where the opposite side crosses the current row.
    float weight=nearEnd.y*(other-c)>0. ? .5-nearEnd.x/(left.x+right.x) : 0.;
    float isolation=abs(c-.25*(a+b+d+e))/contrast;
    weight=max(weight,.16*smoothstep(.36,.8,isolation));
    resolved=vec4(sqrt(mix(original*original,neighbor*neighbor,weight)),1.);
}
