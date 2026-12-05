#version 430
// One flat ramp colour per world-locked pixel square (see cloud_pixel_world.vs).

in vec3 frag_color;
out vec4 finalColor;

void main() { finalColor = vec4(frag_color, 1.0); }
