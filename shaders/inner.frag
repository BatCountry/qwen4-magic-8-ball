#version 450

layout(location = 0) out vec4 outColor;

layout(location = 3) in vec4 vTint;

void main() {
    // Inky backdrop: the shell's inner surface, drawn front-face-culled so
    // anything seen through the window/bore lands on near-black instead of
    // the scene background. Strictly unlit — no sheen, fresnel or ambient,
    // which is what made the lit inner pass read grey at grazing angles.
    outColor = vec4(vTint.rgb, 1.0);
}