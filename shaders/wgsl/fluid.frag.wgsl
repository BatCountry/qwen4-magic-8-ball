// WGSL port of shaders/fluid.frag (GLSL). Keep in sync manually.
struct Frame {
    viewProj: mat4x4<f32>,
    camPos: vec4<f32>,
    lightDir: vec4<f32>,
    p0: vec4<f32>, // time, shakeWave, windowY, pad
    p1: vec4<f32>,
};

@group(0) @binding(0) var<uniform> frame: Frame;

struct FragmentInput {
    @location(0) vWorld: vec3<f32>,
    @location(1) vNrm: vec3<f32>,
};

@fragment
fn main(input: FragmentInput) -> @location(0) vec4<f32> {
    let V = normalize(frame.camPos.xyz - input.vWorld);
    let L = normalize(frame.lightDir.xyz);

    // Dye fog: a faint blue veil near the window (the die must read white
    // through the glass), closing to opaque black with depth.
    let depth = frame.p0.z - input.vWorld.y;
    let f = smoothstep(0.0, 0.40, depth);
    var col = mix(vec3<f32>(0.10, 0.30, 0.90), vec3<f32>(0.0), f);
    let alpha = mix(0.12, 1.0, smoothstep(0.03, 0.35, depth));
    let n = normalize(input.vNrm);
    let H = normalize(L + V);
    col = col + vec3<f32>(pow(max(dot(n, H), 0.0), 40.0)) * 0.15 * (1.0 - f);
    return vec4<f32>(col, alpha);
}