#version 450 core
layout(location=0) in vec2 pixel;
layout(location=1) in vec4 color;
uniform vec2 extent;
out vec4 tint;
void main() {
    gl_Position=vec4(pixel/extent*vec2(2,-2)+vec2(-1,1),0,1);
    tint=color;
}
