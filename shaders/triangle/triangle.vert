#version 440

layout(location = 0) in vec2 position;
layout(location = 1) in vec3 color;

layout(location = 0) out vec3 vColor;

layout(std140, binding = 0) uniform Params {
    mat4 clipCorrection;
};

void main()
{
    vColor = color;
    gl_Position = clipCorrection * vec4(position, 0.0, 1.0);
}
