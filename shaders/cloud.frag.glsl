#version 330 core

in float vDiscard;
in float vHeat;
in vec3 vSlicePosition;

uniform int uRenderMode;
uniform sampler2D uOrbitalAmplitude;
flat in float vSign;
uniform int uRealOrbitalM;
uniform int uSignColors;
uniform float uColorIntensity;
uniform vec2 uColorScale;

out vec4 FragColor;

// Interpolate between six Inferno anchor colors.
vec3 ramp6(float x, vec3 c0, vec3 c1, vec3 c2, vec3 c3, vec3 c4, vec3 c5) {
    float scaled = clamp(x, 0.0, 1.0) * 5.0;
    int band = int(min(scaled, 4.0));
    float t = scaled - float(band);
    if (band == 0) return mix(c0, c1, t);
    if (band == 1) return mix(c1, c2, t);
    if (band == 2) return mix(c2, c3, t);
    if (band == 3) return mix(c3, c4, t);
    return mix(c4, c5, t);
}

vec3 inferno(float x) {
    return ramp6(x,
        vec3(0.015, 0.000, 0.060),
        vec3(0.260, 0.020, 0.520),
        vec3(0.640, 0.030, 0.360),
        vec3(0.940, 0.210, 0.080),
        vec3(1.000, 0.600, 0.050),
        vec3(1.000, 0.900, 0.420));
}

vec3 signColor(float amplitude, float heat) {
    vec3 base = amplitude < 0.0 ? vec3(0.05, 0.32, 0.94) : vec3(0.95, 0.20, 0.05);
    vec3 bright = amplitude < 0.0 ? vec3(0.52, 0.88, 1.0) : vec3(1.0, 0.77, 0.28);
    return heat * mix(base, bright, heat);
}

vec3 orbitalColor(float amplitude) {
    float density = amplitude * amplitude;
    float signal = pow(density / uColorScale.x, uColorScale.y);
    float heat = 1.0 - exp(-3.0 * uColorIntensity * signal);
    if (uSignColors == 0) return inferno(heat) * smoothstep(0.0, 0.08, heat);

    return signColor(amplitude, heat);
}

void main() {
    if (uRenderMode == 5) {
        vec2 meridian = vec2(length(vSlicePosition.xz), vSlicePosition.y);
        float amplitude = texture(uOrbitalAmplitude, meridian * 0.5 + 0.5).r;
        if (uRealOrbitalM != 0) {
            float phi = atan(vSlicePosition.z, max(abs(vSlicePosition.x), 1e-8));
            if (vSlicePosition.x < 0.0) phi = 3.14159265 - phi;
            float angle = float(abs(uRealOrbitalM)) * phi;
            amplitude *= uRealOrbitalM > 0 ? cos(angle) : sin(angle);
        }
        // A radial falloff reaches black before the texture's clamped edges.
        float radius = length(vSlicePosition);
        float tail = 1.0 - smoothstep(0.78, 1.0, radius);
        FragColor = vec4(orbitalColor(amplitude) * tail, 1.0);
        return;
    }

    if (vDiscard > 0.5) discard;

    vec2 offset = gl_PointCoord - vec2(0.5);
    if (dot(offset, offset) > 0.25) discard;
    FragColor = vec4(uSignColors == 0 ? inferno(vHeat) : signColor(vSign, vHeat), 1.0);
}
