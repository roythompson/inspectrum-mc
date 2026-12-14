#version 440

// One vertex per grid cell: x = frequency, y = time, both texel centres in [0, 1].
layout(location = 0) in vec2 cell;

layout(location = 0) out float colorIndex;
layout(location = 1) out vec3 normal;

layout(std140, binding = 0) uniform Uniforms {
    mat4 mvp;
    vec2 texelSize;
    float powerMax;
    float powerRange;
    float heightScale;
    float lighting;
};

layout(binding = 1) uniform sampler2D heights;

// The spectrogram's own normalisation: 0 at Power max, 1 at Power min.
float normalizedAt(vec2 uv)
{
    float dB = textureLod(heights, uv, 0.0).r;
    return clamp((powerMax - dB) / powerRange, 0.0, 1.0);
}

void main()
{
    float normalized = normalizedAt(cell);
    float height = (1.0 - normalized) * heightScale;

    float left = (1.0 - normalizedAt(cell - vec2(texelSize.x, 0.0))) * heightScale;
    float right = (1.0 - normalizedAt(cell + vec2(texelSize.x, 0.0))) * heightScale;
    float earlier = (1.0 - normalizedAt(cell - vec2(0.0, texelSize.y))) * heightScale;
    float later = (1.0 - normalizedAt(cell + vec2(0.0, texelSize.y))) * heightScale;
    normal = normalize(vec3((left - right) / (2.0 * texelSize.x), 1.0,
                            (earlier - later) / (2.0 * texelSize.y)));

    colorIndex = normalized;
    gl_Position = mvp * vec4(cell.x, height, cell.y, 1.0);
}
