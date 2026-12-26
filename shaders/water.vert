#version 450 core
layout(location=0) in vec3 position;
uniform mat4 model, clip;
uniform vec3 eye;
out vec3 world;
out vec2 relativeXZ;
void main() {
    world=(model*vec4(position,1.)).xyz;
    // Keep the outline test close to the eye through interpolation.
    relativeXZ=(mat3(model)*position).xz+(model[3].xz-eye.xz);
    gl_Position=clip*vec4(world,1.);
}
