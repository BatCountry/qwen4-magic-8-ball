#version 450

layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform Frame {
    mat4 viewProj;
    vec4 camPos;
    vec4 lightDir;
    vec4 p0; // time, shakeWave, windowY, pad
    vec4 p1;
} frame;

layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNrm;

void main() {
    vec3 V = normalize(frame.camPos.xyz - vWorld);
    vec3 L = normalize(frame.lightDir.xyz);

    // Dye fog: a faint blue veil near the window (the die must read white
    // through the glass), closing to opaque black with depth.
    float depth = frame.p0.z - vWorld.y;
    float f = smoothstep(0.0, 0.40, depth);
    vec3 col = mix(vec3(0.10, 0.30, 0.90), vec3(0.0), f);
    float alpha = mix(0.12, 1.0, smoothstep(0.03, 0.35, depth));
    vec3 n = normalize(vNrm);
    vec3 H = normalize(L + V);
    col += vec3(pow(max(dot(n, H), 0.0), 40.0)) * 0.15 * (1.0 - f);
    outColor = vec4(col, alpha);
}