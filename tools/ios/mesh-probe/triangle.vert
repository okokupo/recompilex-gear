#version 450
const vec2 pos[3] = vec2[3](vec2(-.75,-.75),vec2(.75,-.75),vec2(0,.75));
layout(location=0) out vec4 color;
void main() {
    gl_Position = vec4(pos[gl_VertexIndex], .375, 1);
    color = vec4(.25,.5,.75,1);
}
