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
layout(location = 4) in vec4 vParams; // x = gloss/reflect strength

void main() {
    vec3 n = normalize(vNrm);
    vec3 V = normalize(frame.camPos.xyz - vWorld);
    vec3 L = normalize(frame.lightDir.xyz);
    float ndl = max(dot(n, L), 0.0);

    // Neutral studio ambient, kept low so the ball reads near-black.
    vec3 amb = mix(vec3(0.10, 0.11, 0.14), vec3(0.26, 0.28, 0.34), n.y * 0.5 + 0.5);

    // Glossy plastic: tight sheen lobe + very tight key highlight.
    vec3 H = normalize(L + V);
    float ndh = max(dot(n, H), 0.0);
    float sheen = pow(ndh, 28.0) * 0.10;
    float gloss = pow(ndh, 160.0) * 2.2;

    // Two fixed accent lights (cool rim-left, warm-neutral right) so more
    // than one specular highlight pops, product-shot style.
    vec3 L2 = normalize(vec3(-0.55, 0.45, -0.70));
    vec3 L3 = normalize(vec3(0.65, 0.10, 0.75));
    float s2 = pow(max(dot(n, normalize(L2 + V)), 0.0), 120.0);
    float s3 = pow(max(dot(n, normalize(L3 + V)), 0.0), 90.0);

    // Fake environment: vertical gradient plus a soft light-side blob,
    // weighted by fresnel — this is what sells polished black plastic.
    vec3 R = reflect(-V, n);
    vec3 env = mix(vec3(0.07, 0.08, 0.11), vec3(0.34, 0.38, 0.46), smoothstep(-0.8, 0.9, R.y));
    env += vec3(0.85, 0.88, 0.94) * pow(max(dot(R, L), 0.0), 20.0) * 0.30;
    float F = 0.06 + 0.94 * pow(1.0 - max(dot(n, V), 0.0), 4.0);

    vec3 col = vTint.rgb * (amb + 0.75 * ndl)
             + env * F * (vParams.x * 1.6)
             + vec3((sheen + gloss) * vParams.x)
             + vParams.x * (vec3(0.55, 0.70, 1.00) * s2 * 1.3
                         + vec3(0.90, 0.88, 0.80) * s3 * 0.8);
    outColor = vec4(col, 1.0);
}