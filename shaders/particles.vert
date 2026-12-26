#version 450 core
layout(location=0) in vec3 centre;
layout(location=1) in vec3 radiiTurn;
layout(location=2) in vec4 color;
layout(location=3) in vec4 settings;
uniform mat4 clip;
uniform vec3 axisX,axisY,halfGrid;
out vec2 disc;
out vec3 world;
flat out vec4 tint;
flat out vec4 shape;
flat out float integrate;
flat out vec3 discHeight;

void main() {
    disc=2.*vec2(gl_VertexID&1,(gl_VertexID>>1)&1)-1.;
    float s=sin(radiiTurn.z),c=cos(radiiTurn.z);
    vec2 radii=radiiTurn.xy;
    // Original world heights at local ellipse coordinates. The coverage
    // filter can grow raster support but cannot lift a spark out of water.
    discHeight=vec3(radii*vec2(axisX.y*c+axisY.y*s,axisY.y*c-axisX.y*s),centre.y);
    integrate=0.;
    tint=color;
    shape=settings;
    // Coverage depends on projected size only. Changing alpha, feather or
    // turbulence cannot switch the filter on and off between frames.
    vec4 at=clip*vec4(centre,1.);
    if(at.w>0.) {
        vec2 pixels=vec2(abs((clip*vec4(axisX,0.)).x),abs((clip*vec4(axisY,0.)).y))*halfGrid.xy;
        vec2 size=radii*pixels/at.w;
        integrate=1.-smoothstep(1.,2.,min(size.x,size.y));
        if(integrate>0.) {
            // Preserve integrated energy and opacity on the smallest quads,
            // then expand their support by the projected pixel box.
            vec2 resolved=max(size,vec2(.36));
            tint*=(size.x/resolved.x)*(size.y/resolved.y);
            radii=resolved*at.w/pixels;
            disc*=1.+.5*(abs(c)+abs(s))/resolved;
            shape.z*=1.-integrate;
        }
    }
    vec2 offset=mat2(c,s,-s,c)*(radii*disc);
    world=centre+axisX*offset.x+axisY*offset.y;
    gl_Position=clip*vec4(world,1.);
}
