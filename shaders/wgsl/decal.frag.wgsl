// WGSL port of shaders/decal.frag (GLSL). Keep in sync manually.
// Bindings 2/3 = atlas texture + sampler (the Vulkan path bound one combined
// image sampler; gpuweb#5313 forbids combining them in a layout entry, so
// they are separate bindings here). GLSL texture() with implicit LOD becomes
// textureSample, which does the same derivative-based mip selection in
// fragment shaders.
@group(0) @binding(2) var atlasTex: texture_2d<f32>;
@group(0) @binding(3) var atlasSamp: sampler;

struct FragmentInput {
    @location(2) vUV: vec2<f32>,
    @location(3) vTint: vec4<f32>,
    @location(4) vParams: vec4<f32>,
};

@fragment
fn main(input: FragmentInput) -> @location(0) vec4<f32> {
    // Printed decal: unlit albedo from the atlas cell, alpha-baked edge.
    let t = textureSample(atlasTex, atlasSamp, input.vUV);
    return vec4<f32>(t.rgb * input.vTint.rgb, t.a * input.vParams.x);
}