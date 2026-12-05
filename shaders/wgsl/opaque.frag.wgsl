// WGSL port of shaders/opaque.frag (GLSL). Keep in sync manually.
struct Frame {
    viewProj: mat4x4<f32>,
    camPos: vec4<f32>,
    lightDir: vec4<f32>,
    p0: vec4<f32>,
    p1: vec4<f32>,
};

@group(0) @binding(0) var<uniform> frame: Frame;

// Only the locations this shader reads (subset of VertexOutput is legal).
struct FragmentInput {
    @location(0) vWorld: vec3<f32>,
    @location(1) vNrm: vec3<f32>,
    @location(3) vTint: vec4<f32>,
    @location(4) vParams: vec4<f32>, // x = gloss/reflect strength
};

@fragment
fn main(input: FragmentInput) -> @location(0) vec4<f32> {
    let n = normalize(input.vNrm);
    let V = normalize(frame.camPos.xyz - input.vWorld);
    let L = normalize(frame.lightDir.xyz);
    let ndl = max(dot(n, L), 0.0);

    // Neutral studio ambient, kept low so the ball reads near-black.
    let amb = mix(vec3<f32>(0.10, 0.11, 0.14), vec3<f32>(0.26, 0.28, 0.34), n.y * 0.5 + 0.5);

    // Glossy plastic: tight sheen lobe + very tight key highlight.
    let H = normalize(L + V);
    let ndh = max(dot(n, H), 0.0);
    let sheen = pow(ndh, 28.0) * 0.10;
    let gloss = pow(ndh, 160.0) * 2.2;

    // Two fixed accent lights (cool rim-left, warm-neutral right) so more
    // than one specular highlight pops, product-shot style.
    let L2 = normalize(vec3<f32>(-0.55, 0.45, -0.70));
    let L3 = normalize(vec3<f32>(0.65, 0.10, 0.75));
    let s2 = pow(max(dot(n, normalize(L2 + V)), 0.0), 120.0);
    let s3 = pow(max(dot(n, normalize(L3 + V)), 0.0), 90.0);

    // Fake environment: vertical gradient plus a soft light-side blob,
    // weighted by fresnel — this is what sells polished black plastic.
    let R = reflect(-V, n);
    var env = mix(vec3<f32>(0.07, 0.08, 0.11), vec3<f32>(0.34, 0.38, 0.46), smoothstep(-0.8, 0.9, R.y));
    env = env + vec3<f32>(0.85, 0.88, 0.94) * pow(max(dot(R, L), 0.0), 20.0) * 0.30;
    let F = 0.06 + 0.94 * pow(1.0 - max(dot(n, V), 0.0), 4.0);

    let col = input.vTint.rgb * (amb + 0.75 * ndl)
            + env * F * (input.vParams.x * 1.6)
            + vec3<f32>((sheen + gloss) * input.vParams.x)
            + input.vParams.x * (vec3<f32>(0.55, 0.70, 1.00) * s2 * 1.3
                               + vec3<f32>(0.90, 0.88, 0.80) * s3 * 0.8);
    return vec4<f32>(col, 1.0);
}