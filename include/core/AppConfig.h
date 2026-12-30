#pragma once

#include "utils/QuantumTypes.h"

// AppConfig holds the startup defaults read from the configuration file. It is
// intentionally plain data so startup, reset, and shutdown can copy it around
// without side effects.
struct AppConfig {
    // Window and render workload defaults.
    int windowWidth = 1280;
    int windowHeight = 720;
    int pointCount = QUANTUMATOM_DEFAULT_POINT_COUNT;
    bool automaticPointCount = true;

    // Visual controls mirrored by the Display tab.
    float pointSize = kMaximumPointSize;
    float colorIntensity = 1.0f;
    float animationSpeed = 1.0f;

    // Clipping defaults. ClipMode::PositiveXYZ matches the original octant-cut
    // behavior the project used before adjustable modes were added.
    float clipPlane = 0.0f;
    bool clipEnabled = false;
    ClipMode clipMode = ClipMode::PositiveXYZ;

    // Presentation defaults. Runtime changes last for the current session.
    bool vsync = true;
    RenderMode renderMode = RenderMode::DensityPoints;
    // Look for config files relative to build, install, and release layouts.
    static AppConfig loadDefaultLocations();
};
