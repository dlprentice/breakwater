#version 450 core
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec2 texcoord;
layout(location=3) in vec4 tangent;
layout(location=4) in vec4 vertexColor;

uniform mat4 model;
uniform mat4 clip;
out vec3 world;
out vec3 objectPos;
out vec3 objectNormal;
out vec3 nrm;
out vec4 tanSign;
out vec2 uv;
out vec4 linearColor;
void main() {
    objectPos = position;
    objectNormal = normal;
    world = (model * vec4(position,1)).xyz;
    gl_Position = clip * vec4(world,1.0);
    nrm = normalize(mat3(model) * normal);
    tanSign = vec4(normalize(mat3(model) * tangent.xyz), tangent.w);
    uv = texcoord;
    linearColor = vertexColor;
}
