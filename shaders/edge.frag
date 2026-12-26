#version 450 core
// Estimate coverage in a single frame. A soft choice at each ambiguous
// boundary keeps tiny luma changes from flipping an entire edge span.
layout(binding=0) uniform sampler2D encoded;
layout(location=0) out vec4 resolved;
const ivec2 X=ivec2(1,0),Y=ivec2(0,1);
vec3 pixel(ivec2 p) {
    return texelFetch(encoded,clamp(p,ivec2(0),textureSize(encoded,0)-1),0).rgb;
}
float luma(vec3 c) { return dot(c,vec3(.2126,.7152,.0722)); }
float at(ivec2 p) { return luma(pixel(p)); }

vec2 endpoint(ivec2 p,ivec2 n,ivec2 t,float mid,float inverseStep) {
    float span=.5, reach=1., crossing=0.;
    for(int i=1;i<=10;++i) {
        ivec2 q=p+i*t;
        if(any(lessThan(q,ivec2(0))) || any(greaterThanEqual(q,textureSize(encoded,0)))) {
            span+=reach*float(11-i);
            break;
        }
        float nearSide=at(q),farSide=at(q+n);
        float offset=(.5*(nearSide+farSide)-mid)*inverseStep;
        // A change in illumination that moves both sides equally is not
        // evidence of an endpoint. Require loss of contrast across the step.
        float loss=1.-(farSide-nearSide)*inverseStep;
        float stop=smoothstep(.10,.38,abs(offset))*smoothstep(.18,.67,loss);
        if(offset>0.) crossing+=reach*stop;
        reach*=1.-stop;
        span+=reach;
        if(reach<.0005) break;
    }
    return vec2(span,crossing);
}

void main() {
    ivec2 p=ivec2(gl_FragCoord.xy);
    vec3 original=pixel(p);
    resolved=vec4(original,1.);
    float c=luma(original);
    vec3 west=pixel(p-X),east=pixel(p+X),south=pixel(p-Y),north=pixel(p+Y);
    float a=luma(west),b=luma(east),d=luma(south),e=luma(north);
    float low=min(c,min(min(a,b),min(d,e)));
    float high=max(c,max(max(a,b),max(d,e)));
    float contrast=high-low;
    float strength=smoothstep(.70,1.3,contrast/max(.037,.13*high));
    if(strength<=0.) return;
    float ad=at(p-X-Y),ae=at(p-X+Y),bd=at(p+X-Y),be=at(p+X+Y);
    float horizontal=abs((b-a)*2.+bd-ad+be-ae);
    float vertical=abs((e-d)*2.+ae-ad+be-bd);
    // Soft directional weights for the immediate four neighbours. Keep
    // colour contributions continuous even when their lumas tie.
    float axis=.35*contrast+.034;
    float side=.18*contrast+.016;
    float x=smoothstep(-axis,axis,horizontal-vertical);
    float left=smoothstep(-side,side,abs(c-a)-abs(c-b));
    float down=smoothstep(-side,side,abs(c-d)-abs(c-e));
    vec4 w=vec4(x*left,x*(1.-left),(1.-x)*down,(1.-x)*(1.-down));
    vec4 steps=vec4(a,b,d,e)-c;
    w*=smoothstep(.22,.60,abs(steps)/contrast);
    float isolation=abs(c-.25*(a+b+d+e))/contrast;
    float floorWeight=.16*smoothstep(.36,.8,isolation);
    vec3 color=original*original;
    vec3 a0=west*west-color,a1=east*east-color;
    vec3 b0=south*south-color,b1=north*north-color;
    vec3 change=floorWeight*(w.x*a0+w.y*a1+w.z*b0+w.w*b1);
    // Search along one edge. The extra weight vanishes at a tie so the
    // other side can take over without a hard switch.
    vec2 best=max(w.xz,w.yw);
    vec2 next=min(w.xz,w.yw);
    float first=max(best.x,best.y);
    float second=max(min(best.x,best.y),max(next.x,next.y));
    float confidence=first-second;
    if(confidence>0.) {
        bool useX=best.x>best.y;
        ivec2 n=useX?(w.x>w.y?-X:X):(w.z>w.w?-Y:Y);
        ivec2 t=ivec2(-n.y,n.x);
        vec3 difference=useX?(w.x>w.y?a0:a1):(w.z>w.w?b0:b1);
        float jump=useX?(w.x>w.y?steps.x:steps.y):(w.z>w.w?steps.z:steps.w);
        float mid=c+.5*jump;
        vec2 start=endpoint(p,n,-t,mid,1./jump);
        vec2 end=endpoint(p,n,t,mid,1./jump);
        float delta=.5*(end.x-start.x)/(start.x+end.x);
        float coverage=max(delta*start.y,-delta*end.y);
        change+=confidence*max(coverage-floorWeight,0.)*difference;
    }
    resolved=vec4(sqrt(max(color+strength*change,vec3(0.))),1.);
}
