#version 450 core
// Build at the exact grid of the original HDR target, including odd sizes.
// The normal bloom reduction must see light after the smoke covers it.
layout(binding=0) uniform sampler2D opaque;
layout(binding=9) uniform sampler2D layer;
layout(location=0) out vec4 glow;

void main() {
    ivec2 p=ivec2(gl_FragCoord.xy);
    vec4 a=texelFetch(layer,p,0);
    glow=vec4(min(vec3(60000.),a.rgb*32.+texelFetch(opaque,p,0).rgb*(1.-a.a)),1.);
}
