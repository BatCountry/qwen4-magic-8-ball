// WGSL port of shaders/glass.frag (GLSL). Keep in sync manually.
struct Frame {
    viewProj: mat4x4<f32>,
    camPos: vec4<f32>,
    lightDir: vec4<f32>,
    p0: vec4<f32>,
    p1: vec4<f32>,
};

@group(0) @binding(0) var<uniform> frame: Frame;

struct FragmentInput {
    @location(0) vWorld: vec3<f32>,
    @location(1) vNrm: vec3<f32>,
    @location(3) vTint: vec4<f32>,
    @location(4) vParams: vec4<f32>, // x = base alpha
};

@fragment
fn main(input: FragmentInput) -> @location(0) vec4<f32> {
    var n = normalize(input.vNrm);
    let V = normalize(frame.camPos.xyz - input.vWorld);
    if (dot(n, V) < 0.0) { n = -n; } // two-sided glass
    let fres = pow(1.0 - max(dot(n, V), 0.0), 3.0);
    let L = normalize(frame.lightDir.xyz);
    let H = normalize(L + V);
    let spec = pow(max(dot(n, H), 0.0), 120.0);
    let col = input.vTint.rgb * (0.10 + 0.90 * fres) + vec3<f32>(spec * 0.8);
    let a = clamp(input.vParams.x + fres * 0.40 + spec * 0.6, 0.0, 1.0);
    return vec4<f32>(col, a);
}