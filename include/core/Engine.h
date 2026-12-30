#pragma once

#include "core/AppConfig.h"
#include "utils/Camera.h"
#include "utils/OpenGLLoader.h"

#include <array>
#include <atomic>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

struct ImFont;

// Cache keys deliberately ignore purely visual settings. Color maps,
// clipping, and render mode are shader uniforms, so the same cloud can be reused.
struct CloudCacheKey {
    QuantumState state;
    int pointCount = QUANTUMATOM_DEFAULT_POINT_COUNT;

    bool realBasis = false;

    bool operator==(const CloudCacheKey &other) const {
        return realBasis == other.realBasis && state == other.state && pointCount == other.pointCount;
    }
};

struct CloudCacheEntry {
    CloudCacheKey key;
    std::vector<CloudPoint> points;
};

// UI-facing status for the background cloud generator.
enum class CloudBuildStage : int {
    Idle = 0,
    CacheHit,
    ScanningDensity,
    PreviewReady,
    Refining,
    Complete
};

/**
 * @class Engine
 * @brief Orchestrates windowing, simulation, rendering, UI, caching, and exports.
 */
class Engine {
private:
    // R restores the configuration read at launch.
    int m_width;
    int m_height;
    const AppConfig m_config;
    static constexpr bool kShowAxesAtLaunch = true;
    int m_framedPrincipalNumber = 1;

    // OpenGL program and object handles. These are created on the render thread
    // and destroyed in the Engine destructor.
    GLuint m_cloudProgram = 0;
    GLuint m_axesProgram = 0;

    GLuint m_sliceVao = 0;
    GLuint m_sliceTexture = 0;
    struct EquationArtwork {
        GLuint texture = 0;
        glm::vec2 pixels{};
    };
    std::array<EquationArtwork, 2> m_equationArtwork{};
    struct Preview {
        GLuint amplitude = 0;
        glm::vec2 complexScale{}, realScale{};
    };
    std::array<Preview, kOrbitalPresets.size()> m_previews{};
    GLuint m_atlas = 0, m_atlasFramebuffer = 0;
    bool m_atlasDirty = true;
    bool m_atlasReal = false, m_atlasSign = false;

    struct Rotation {
        bool playing = false;
        glm::vec3 rates{24, 0, 36};
        glm::vec3 angles{};
        glm::mat4 manual{1.0f};
        glm::mat4 matrix() const;
    } m_rotation;
    float m_particleTime = 0.0f;
    void renderRotationControls();
    bool m_showOrbitalEquation = false;
    QuantumState m_sliceState{0, 0, 0};
    bool m_sliceUsesRealBasis = false;
    std::vector<float> m_sliceAmplitude;
    glm::vec2 m_sliceColorScale{1.0f, 0.35f};

    GLuint m_cloudVao = 0;
    GLuint m_posVbo = 0;
    GLuint m_normVbo = 0;
    GLuint m_omegaVbo = 0;

    GLuint m_axesVao = 0;
    GLuint m_axesVbo = 0;

    GLint m_uCloudViewProjection = -1;
    GLint m_uCloudTime = -1;
    GLint m_uCloudM = -1;
    GLint m_uCloudColorIntensity = -1;
    GLint m_uColorScale = -1;
    GLint m_uCloudClipEnabled = -1;
    GLint m_uCloudClipPlane = -1;
    GLint m_uCloudClipMode = -1;
    GLint m_uCloudRenderMode = -1;
    GLint m_uCloudPointSize = -1;
    GLint m_uOrbitalAmplitude = -1;
    GLint m_uRealOrbitalM = -1;
    GLint m_uSignColors = -1;
    GLint m_uSliceLayout = -1;
    GLint m_uSliceToOrbital = -1;
    GLint m_uAxesViewProjection = -1;

    // CPU cloud data is uploaded lazily when m_vboDirty is true.
    bool m_vboDirty = true;
    QuantumState m_displayedCloudState{0, 0, 0};
    glm::vec2 m_pointColorScale{1.0f, 0.45f};

    // Background generation handoff. The worker fills m_pendingCloud, then the
    // render thread swaps it into cloudPoints at the start of drawScene().
    std::thread m_buildThread;
    std::mutex m_swapMutex;
    std::vector<CloudPoint> m_pendingCloud;
    CloudCacheKey m_pendingKey;
    bool m_pendingIsFinal = false;
    std::atomic<bool> m_cloudReady{false};
    std::atomic<bool> m_buildCancelled{false};
    std::atomic<int> m_buildProgress{0};
    std::atomic<int> m_buildStage{static_cast<int>(CloudBuildStage::Idle)};

    std::deque<CloudCacheEntry> m_cloudCache;
    static constexpr size_t kCacheLimit = 6;

    // Input/UI telemetry.
    float m_lastMouseX = 600.0f;
    float m_lastMouseY = 500.0f;
    bool m_firstMouse = true;
    int m_mouseButtonDown = -1;

    float m_fps = 0.0f;
    float m_frameTimeMs = 0.0f;
    double m_lastFpsUpdateTime = 0.0;
    int m_frameCount = 0;

    bool m_screenshotRequested = false;
    std::string m_lastScreenshotPath;
    double m_screenshotSavedAt = 0.0;
    ImFont *m_infoMathFont = nullptr;
    ImFont *m_titleFont = nullptr;
    bool m_showAxes = kShowAxesAtLaunch;

    // Initialization and utility helpers are private so the frame loop remains
    // small and main.cpp does not need to know OpenGL details.
    void initGlfwWindow();
    void initOpenGL();
    void initImGui();
    void setupCallbacks();
    void initStaticGeometry();
    void initEquationTextures();

    void applyInterfaceStyle();
    void applyRuntimeConfig(const AppConfig &config);
    void resetCameraToLaunchPose();
    void cacheCloud(const CloudCacheKey &key);
    const CloudCacheEntry *findCachedCloud(const CloudCacheKey &key) const;
    int previewPointCount(const QuantumState &state, int targetPointCount) const;
    void requestScreenshot();
    bool saveScreenshotPng();
    bool renderOrbitalControls();
    GLuint presetPreviewTexture(bool realBasis, bool signColors);
    bool renderAppearanceControls();
    void renderViewControls();
    void renderDiagnostics();
    struct EquationLayout {
        GLuint texture = 0;
        glm::vec2 imageSize{};
        glm::vec2 panelSize{};
    };
    EquationLayout equationLayout(float windowWidth, float windowHeight) const;
    void renderEquationPanel(float windowWidth, float windowHeight);
    void drawSliceTexture(GLuint texture, glm::vec2 layout, int realM, bool equatorial,
                          bool signColors, float intensity, const glm::vec2 &colorScale);
    bool m_automaticPointCount = true;
    std::optional<int> m_manualPointBudget;

    Camera camera;
    QuantumState state;
    std::vector<CloudPoint> cloudPoints;

    int pointBudget = QUANTUMATOM_DEFAULT_POINT_COUNT;
    bool clipEnabled = false;
    float clipPlane = 0.0f;
    ClipMode clipMode = ClipMode::PositiveXYZ;
    float colorIntensity = 1.0f;
    float pointSize = kMaximumPointSize;
    float animationSpeed = 1.0f;
    RenderMode renderMode = RenderMode::DensityPoints;
    bool m_realOrbital = false;
    bool m_signColors = false;
    void regenerateCloud();
    void resetSimulation();
    void initShaders();
    void renderUI();
    void drawDensitySlice(int viewportWidth, int viewportHeight);
    void drawAxes(const glm::mat4 &viewProjection);
    void drawCloud(float timeVal, const glm::mat4 &viewProjection);

public:
    GLFWwindow *window = nullptr;

    explicit Engine(AppConfig config);
    ~Engine();

    void drawScene(float deltaTime);
};
