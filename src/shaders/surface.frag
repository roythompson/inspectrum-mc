#version 440

layout(location = 0) in float colorIndex;
layout(location = 1) in vec3 normal;

layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Uniforms {
    mat4 mvp;
    vec2 texelSize;
    float powerMax;
    float powerRange;
    float heightScale;
    float lighting;
};

// 256 x 1 RGBA, entry 0 for Power max, as the spectrogram paints.
layout(binding = 2) uniform sampler2D colormap;

void main()
{
    int index = int(floor(clamp(colorIndex, 0.0, 1.0) * 255.0));
    vec3 base = texelFetch(colormap, ivec2(index, 0), 0).rgb;
    float shade = 1.0;
    if (lighting > 0.5)
        shade = 0.35 + 0.65 * max(dot(normalize(normal), normalize(vec3(-0.4, 1.0, -0.3))), 0.0);
    fragColor = vec4(base * shade, 1.0);
}
