#version 450

layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform Frame {
    mat4 viewProj;
    vec4 camPos;
    vec4 lightDir;
    vec4 p0;
    vec4 p1;
} frame;

layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNrm;
layout(location = 2) in vec2 vUV;
layout(location = 3) in vec4 vTint;
layout(location = 4) in vec4 vParams; // x = base alpha

void main() {
    vec3 n = normalize(vNrm);
    vec3 V = normalize(frame.camPos.xyz - vWorld);
    if (dot(n, V) < 0.0) n = -n; // two-sided glass
    float fres = pow(1.0 - max(dot(n, V), 0.0), 3.0);
    vec3 L = normalize(frame.lightDir.xyz);
    vec3 H = normalize(L + V);
    float spec = pow(max(dot(n, H), 0.0), 120.0);
    vec3 col = vTint.rgb * (0.10 + 0.90 * fres) + vec3(spec * 0.8);
    float a = clamp(vParams.x + fres * 0.40 + spec * 0.6, 0.0, 1.0);
    outColor = vec4(col, a);
}