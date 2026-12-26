#version 450 core
layout(location=0) in vec3 position;
uniform mat4 clip;
uniform mat4 model;
void main() {
    gl_Position = clip * model * vec4(position,1.0);
}
