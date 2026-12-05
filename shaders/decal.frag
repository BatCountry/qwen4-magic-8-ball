#version 450

layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 1) uniform sampler2D atlas;

layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNrm;
layout(location = 2) in vec2 vUV;
layout(location = 3) in vec4 vTint;
layout(location = 4) in vec4 vParams;

void main() {
    // Printed decal: unlit albedo from the atlas cell, alpha-baked edge.
    vec4 t = texture(atlas, vUV);
    outColor = vec4(t.rgb * vTint.rgb, t.a * vParams.x);
}