#version 450

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNrm;
layout(location = 2) in vec2 inUV;

layout(push_constant) uniform Push {
    mat4 model;
    vec4 tint;
    vec4 params;
} push;

layout(set = 0, binding = 0) uniform Frame {
    mat4 viewProj;
    vec4 camPos;
    vec4 lightDir;
    vec4 p0; // time, shakeWave, windowY, pad
    vec4 p1; // fluidY, 0,0,0
} frame;

layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec3 vNrm;
layout(location = 2) out vec2 vUV;
layout(location = 3) out vec4 vTint;
layout(location = 4) out vec4 vParams;

void main() {
    vec4 w = push.model * vec4(inPos, 1.0);
    vWorld = w.xyz;
    vNrm = normalize(mat3(push.model) * inNrm);
    vUV = inUV;
    vTint = push.tint;
    vParams = push.params;
    gl_Position = frame.viewProj * w;
}