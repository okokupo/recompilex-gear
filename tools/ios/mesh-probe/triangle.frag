#version 450
layout(location=0) in vec4 color;
#if WIDE
layout(location=1) in vec4 extra[5];
#endif
layout(location=0) out vec4 result;
void main() {
    result = color;
#if WIDE
    for (int j=0;j<5;++j) result += extra[j];
    result *= .0625;
#endif
}
