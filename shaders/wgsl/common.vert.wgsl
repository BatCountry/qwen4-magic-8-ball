// WGSL port of shaders/common.vert (GLSL). Keep in sync manually.
// Bindings per docs/wasm-port.md: binding 0 = Frame UBO, binding 1 = push
// constants (WebGPU has no push-constant range; a dynamic-offset uniform ring
// plays that role). Struct layouts mirror the C++ byte layouts exactly:
// PushConstants {float model[16]; float tint[4]; float params[4]} = 96 B,
// FrameData    {float viewProj[16]; camPos[4]; lightDir[4]; p0[4]; p1[4]} = 128 B.
struct Push {
    model: mat4x4<f32>, // column-major mat4
    tint: vec4<f32>,    // base color rgb, alpha base
    params: vec4<f32>,  // per-material: x=mode/spec, y=shininess/fogLen, z=bump, w=unused
};

struct Frame {
    viewProj: mat4x4<f32>,
    camPos: vec4<f32>,   // xyz (w = pad; declared vec4 to match C++ float[4])
    lightDir: vec4<f32>, // xyz = direction TO the light
    p0: vec4<f32>,       // time, shakeWave, windowY, pad
    p1: vec4<f32>,       // fluidY, 0,0,0
};

@group(0) @binding(0) var<uniform> frame: Frame;
@group(0) @binding(1) var<uniform> push: Push;

struct VertexInput {
    @location(0) inPos: vec3<f32>,
    @location(1) inNrm: vec3<f32>,
    @location(2) inUV: vec2<f32>,
};

struct VertexOutput {
    @builtin(position) clipPos: vec4<f32>,
    @location(0) vWorld: vec3<f32>,
    @location(1) vNrm: vec3<f32>,
    @location(2) vUV: vec2<f32>,
    @location(3) vTint: vec4<f32>,
    @location(4) vParams: vec4<f32>,
};

@vertex
fn main(input: VertexInput) -> VertexOutput {
    var out: VertexOutput;
    let w = push.model * vec4<f32>(input.inPos, 1.0);
    out.clipPos = frame.viewProj * w;
    out.vWorld = w.xyz;
    // GLSL: normalize(mat3(push.model) * inNrm). WGSL has NO mat3x3(mat4x4)
    // constructor, so take the upper-left 3x3 explicitly by column.
    out.vNrm = normalize(mat3x3<f32>(push.model[0].xyz, push.model[1].xyz,
                                     push.model[2].xyz) * input.inNrm);
    out.vUV = input.inUV;
    out.vTint = push.tint;
    out.vParams = push.params;
    return out;
}