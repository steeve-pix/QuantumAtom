#version 330 core

// Render mode values:
// 0 = density points, 5 = density slice.
//
// Clip mode values:
// 0 = adjustable +X plane, 1 = positive XY quadrant, 2 = positive XYZ octant.

layout(location = 0) in vec3 aPos;
layout(location = 1) in float aNorm;
layout(location = 2) in float aOmega;

uniform mat4 uViewProjection;
uniform float uTime;
uniform float uMFloat;
uniform float uColorIntensity;
uniform vec2 uColorScale;
uniform int uClipEnabled;
uniform float uClipPlane;
uniform int uClipMode;
uniform float uPointSize;
uniform int uRenderMode;
uniform vec2 uSliceLayout;
uniform mat4 uSliceToOrbital;

out float vDiscard;
out float vHeat;
flat out float vSign;
out vec3 vSlicePosition;

void main() {
    if (uRenderMode == 5) {
        // Draw across the viewport and map into the slice's physical coordinates.
        // The fragment shader handles the far field instead of clipping a quad.
        vec2 corner = vec2(float(gl_VertexID % 2), float(gl_VertexID / 2));
        vec2 position = corner * 2.0 - 1.0;
        vec2 slicePosition = position / uSliceLayout;
        vSlicePosition = (uSliceToOrbital * vec4(slicePosition, 0.0, 0.0)).xyz;
        gl_Position = vec4(position, 0.0, 1.0);
        return;
    }

    vec3 pos = aPos;
    float mAbs = abs(uMFloat);

    // Rotate sampled points around the polar axis as a visual cue for m.
    if (mAbs > 0.001) {
        float speed = aOmega * mAbs;
        float angle = uTime * speed * sign(uMFloat);
        float s = sin(angle);
        float c = cos(angle);
        pos.xz = vec2(pos.x * c - pos.z * s,
                      pos.x * s + pos.z * c);
    }

    vSign = sign(aNorm);
    float signal = pow(clamp(abs(aNorm), 0.0, 1.0) / uColorScale.x, uColorScale.y);
    // Leave room above the 98th-percentile point density for rare highlights.
    vHeat = 1.0 - exp(-1.6 * uColorIntensity * signal);
    bool clipped = false;
    if (uClipEnabled == 1) {
        if (uClipMode == 0) {
            clipped = pos.x > uClipPlane;
        } else if (uClipMode == 1) {
            clipped = pos.x > 0.0 && pos.y > 0.0;
        } else {
            clipped = pos.x > 0.0 && pos.y > 0.0 && pos.z > 0.0;
        }
    }
    vDiscard = clipped ? 1.0 : 0.0;

    vec4 clipPosition = uViewProjection * vec4(pos, 1.0);

    // Point size follows perspective instead of staying fixed in screen pixels.
    // The launch camera distance is the visual reference for the size slider.
    float perspectiveScale = clamp(380.0 / max(clipPosition.w, 1.0), 0.15, 14.0);
    gl_PointSize = clamp(uPointSize * perspectiveScale, 1.0, 32.0);
    gl_Position = clipPosition;
}
