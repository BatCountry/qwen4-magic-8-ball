// WGSL port of shaders/inner.frag (GLSL). Keep in sync manually.
struct FragmentInput {
    @location(3) vTint: vec4<f32>,
};

@fragment
fn main(input: FragmentInput) -> @location(0) vec4<f32> {
    // Inky backdrop: the shell's inner surface, drawn front-face-culled so
    // anything seen through the window/bore lands on near-black instead of
    // the scene background. Strictly unlit — no sheen, fresnel or ambient,
    // which is what made the lit inner pass read grey at grazing angles.
    return vec4<f32>(input.vTint.rgb, 1.0);
}