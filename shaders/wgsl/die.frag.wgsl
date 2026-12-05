// WGSL port of shaders/die.frag (GLSL). Keep in sync manually.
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
    @location(3) vTint: vec4<f32>,
};

@fragment
fn main(input: FragmentInput) -> @location(0) vec4<f32> {
    let n = normalize(input.vNrm);
    let V = normalize(frame.camPos.xyz - input.vWorld);
    let L = normalize(frame.lightDir.xyz);
    let diff = max(dot(n, L), 0.0);
    let spec = pow(max(dot(n, normalize(L + V)), 0.0), 64.0);

    // White die (body and embossed lettering alike).
    let lit = input.vTint.rgb * vec3<f32>(0.92, 0.93, 0.96) * (0.45 + 0.55 * diff)
            + vec3<f32>(spec * 0.35);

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
    let d = max(frame.p0.z - input.vWorld.y, 0.0);
    let T = pow(1.0 + d / 0.02, -2.8); // transmittance; opacity 0 at the glass
    let fogc = mix(vec3<f32>(0.04, 0.13, 0.60) * (0.6 + 0.4 * diff), vec3<f32>(0.0),
                   smoothstep(0.015, 0.05, d));
    let col = mix(fogc, lit, T);

    return vec4<f32>(col, 1.0);
}