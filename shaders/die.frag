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
layout(location = 2) in vec2 vUV;
layout(location = 3) in vec4 vTint;
layout(location = 4) in vec4 vParams; // unused: die and lettering share one shader path

void main() {
    vec3 n = normalize(vNrm);
    vec3 V = normalize(frame.camPos.xyz - vWorld);
    vec3 L = normalize(frame.lightDir.xyz);
    float diff = max(dot(n, L), 0.0);
    float spec = pow(max(dot(n, normalize(L + V)), 0.0), 64.0);

    // White die (body and embossed lettering alike).
    vec3 lit = vTint.rgb * vec3(0.92, 0.93, 0.96) * (0.45 + 0.55 * diff)
             + vec3(spec * 0.35);

    // Extreme dye fog, calibrated against the real toy (127mm dia; here
    // 1.0 unit = 63.5mm). The whole die — body and lettering alike — is white
    // plastic; what you see is purely this fog over it. Optical depth grows on
    // a LOG scale from zero at the glass: opacity starts at 0 under the window,
    // passes through deep rich blue around ~1mm, and by ~4mm blocks effectively
    // all reflected light — nothing deeper is ever visible.
    // The fog keys ONLY on world depth below the window plane. Never on surface
    // orientation: two fragments at the same depth must get the same color,
    // whether they belong to the docked face or a tilted neighbour, body or
    // lettering. No pigment is applied per-face or per-part.
    float d = max(frame.p0.z - vWorld.y, 0.0);
    float T = pow(1.0 + d / 0.02, -2.8); // transmittance; opacity 0 at the glass
    vec3 fogc = mix(vec3(0.04, 0.13, 0.60) * (0.6 + 0.4 * diff), vec3(0.0),
                    smoothstep(0.015, 0.05, d));
    vec3 col = mix(fogc, lit, T);

    outColor = vec4(col, 1.0);
}