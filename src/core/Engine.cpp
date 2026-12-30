#include "core/Engine.h"
#include "core/AppPaths.h"
#include "math/QuantumSimulation.h"
#include "utils/ShaderLoader.h"
#include "QuantumAtomVersion.h"

#include <imgui.h>
#include <backends/imgui_impl_glfw.h>
#include <backends/imgui_impl_opengl3.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <random>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <utility>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include <stb_image.h>

#ifndef PI
#define PI 3.141592653589793238462643383279502884f
#endif

namespace {
    // Y is the polar axis. Face a real antinode toward +X, or show the
    // equator for sectoral states so all azimuthal lobes are visible.
    glm::mat4 canonicalPose(int realM, bool equatorial) {
        if (equatorial) return glm::rotate(glm::mat4(1), -PI / 2, glm::vec3(1, 0, 0));
        if (realM < 0) return glm::rotate(glm::mat4(1), PI / (2 * std::abs(realM)), glm::vec3(0, 1, 0));
        return glm::mat4(1);
    }

    constexpr int kSliceResolution = 769;
    constexpr float kSliceFieldScale = 1.5f;
    constexpr int kPresetTileSize = 96;
    constexpr int kPresetAtlasColumns = 6;
    constexpr int kPresetAtlasRows = (kOrbitalPresets.size() + kPresetAtlasColumns - 1) / kPresetAtlasColumns;
    constexpr float kWorkspaceGap = 10.0f;
    constexpr float kToolbarHeight = 50.0f;
    constexpr float kWorkspaceTop = kToolbarHeight + 2.0f * kWorkspaceGap;
    constexpr float kViewportHeader = 39.0f;
    constexpr float kStatusHeight = 29.0f;
    constexpr float kWorkspaceBottom = kStatusHeight + 2.0f * kWorkspaceGap;

    float densityPercentile(std::vector<float> &samples, float fraction) {
        const auto sample = samples.begin() + static_cast<size_t>(fraction * (samples.size() - 1));
        std::nth_element(samples.begin(), sample, samples.end());
        return *sample;
    }

    float colorExponent(float representative, float reference, float target, float minimum, float maximum) {
        const float ratio = std::clamp(representative / reference, 1e-7f, 0.999f);
        return std::clamp(std::log(target) / std::log(ratio), minimum, maximum);
    }

    glm::vec2 pointColorScale(std::vector<float> &densities, float peak) {
        if (densities.empty() || peak <= 0.0f) return {1.0f, 0.45f};
        const float reference = densityPercentile(densities, 0.98f);
        const float median = densityPercentile(densities, 0.50f);
        // Densities can cluster closely in a shell. Allow a steeper curve
        // there so the median stays distinct from the bright upper tail.
        return {std::max(reference / peak, 1e-7f), colorExponent(median, reference, 0.34f, 0.10f, 1.50f)};
    }

    glm::vec2 sliceColorScale(const std::vector<float> &texture, int resolution, bool equatorial, int realM) {
        // Match the texture's linear sampling and the shader's slice plane.
        const auto sample = [&](const glm::vec2 &position) {
            const float last = static_cast<float>(resolution - 1);
            const glm::vec2 texel = glm::clamp((position * 0.5f + 0.5f) * static_cast<float>(resolution) - 0.5f,
                                               glm::vec2(0.0f), glm::vec2(last));
            const int x = static_cast<int>(texel.x);
            const int y = static_cast<int>(texel.y);
            const int nextX = std::min(x + 1, resolution - 1);
            const int nextY = std::min(y + 1, resolution - 1);
            const float low = glm::mix(texture[y * resolution + x], texture[y * resolution + nextX],
                                       texel.x - x);
            const float high = glm::mix(texture[nextY * resolution + x],
                                        texture[nextY * resolution + nextX], texel.x - x);
            return glm::mix(low, high, texel.y - y);
        };
        constexpr int angularSamples = 128;
        constexpr int radialSamples = 129;
        std::vector<float> densities;
        densities.reserve(angularSamples * radialSamples);
        float peak = 0.0f;
        for (int i = 0; i < angularSamples; ++i) {
            const float angle = 2.0f * PI * i / angularSamples;
            const glm::vec2 meridian = equatorial
                ? glm::vec2(1.0f, 0.0f)
                : glm::vec2(std::abs(std::cos(angle)), std::sin(angle));
            float azimuthal = 1.0f;
            if (equatorial) {
                const float phase = std::abs(realM) * angle;
                azimuthal = realM > 0 ? std::cos(phase) : std::sin(phase);
            }
            for (int j = 0; j < radialSamples; ++j) {
                // Resolve the bright inner rings without sampling the screen fade.
                const float t = static_cast<float>(j) / (radialSamples - 1);
                const float amplitude = sample(meridian * (0.78f * t * t)) * azimuthal;
                const float density = amplitude * amplitude;
                densities.push_back(density);
                peak = std::max(peak, density);
            }
        }
        if (peak <= 0.0f) return {1.0f, 0.35f};

        // Ignore the black field when estimating the brightness of visible lobes.
        std::erase_if(densities, [peak](float density) { return density < peak * 1e-4f; });
        const float median = densityPercentile(densities, 0.50f);
        return {peak, colorExponent(median, peak, 0.26f, 0.18f, 0.55f)};
    }

    void sampleMeridian(const QuantumState &state, int resolution, std::vector<float> &amplitudes) {
        const float extent = kSliceFieldScale * 14.0f * static_cast<float>(state.n * state.n);
        const int center = resolution / 2;
        const float step = extent / center;
        amplitudes.resize(resolution * resolution);
        const bool oddAcrossEquator = (state.l + std::abs(state.m)) % 2 != 0;
        float peak = 0.0f;
        for (int row = 0; row <= center; ++row) {
            const float y = (row - center) * step;
            for (int col = 0; col <= center; ++col) {
                const float x = (col - center) * step;
                const float radius = std::hypot(x, y);
                const float theta = radius > 0.0f ? std::acos(std::clamp(y / radius, -1.0f, 1.0f)) : 0.0f;
                const float value = oddAcrossEquator && row == center
                    ? 0.0f : QuantumSimulation::computeMeridianAmplitude(radius, theta, state);
                const float reflected = oddAcrossEquator ? -value : value;
                const int oppositeRow = resolution - 1 - row;
                const int oppositeCol = resolution - 1 - col;
                amplitudes[row * resolution + col] = value;
                amplitudes[row * resolution + oppositeCol] = value;
                amplitudes[oppositeRow * resolution + col] = reflected;
                amplitudes[oppositeRow * resolution + oppositeCol] = reflected;
                peak = std::max(peak, std::abs(value));
            }
        }
        if (peak > 0.0f) {
            for (float &value : amplitudes) value /= peak;
        }
    }

    // DensityGrid is a compact importance-sampling table. The background worker
    // scans rho(r, theta) once, builds a cumulative distribution, then samples
    // points from that table instead of using slow rejection sampling.
    struct DensityGrid {
        int radialSamples = 0;
        int thetaSamples = 0;
        float maxR = 0.0f;
        std::vector<double> cdf;
        double totalWeight = 0.0;
    };

#if defined(__cpp_char8_t)
    const char *utf8Text(const char8_t *text) {
        return reinterpret_cast<const char *>(text);
    }
#else
    const char *utf8Text(const char *text) {
        return text;
    }
#endif

    auto assetCandidates(const std::filesystem::path &file) {
        const std::filesystem::path relative = "assets" / file;
        const auto resources = AppPaths::runtimeResources();
        return std::array{resources.empty() ? std::filesystem::path{} : resources / relative,
                          relative, "../" / relative, "../../" / relative};
    }

    ImFont *loadUiFonts(ImGuiIO &io, float contentScale, ImFont *&titleFont) {
        static constexpr ImWchar kMathGlyphRanges[] = {
            0x00B1, 0x00B2, // Plus-minus and superscript two
            0x0370, 0x03FF,
            0x1D00, 0x1D7F,
            0x2070, 0x209F,
            0x2113, 0x2113,
            0x2212, 0x2212, // Mathematical minus
            0,
        };
        static constexpr ImWchar kInfoMathGlyphRanges[] = {
            0x0020, 0x007E,
            0x00B1, 0x00B2,
            0x0370, 0x03FF,
            0x1D00, 0x1D7F,
            0x2070, 0x209F,
            0x2113, 0x2113,
            0x2212, 0x2212,
            0x2248, 0x2248,
            0,
        };

        const float rasterScale = std::clamp(contentScale, 1.0f, 2.5f);
        io.FontGlobalScale = 1.0f / rasterScale;
        const float defaultFontSize = 13.0f * rasterScale;
        const float infoFontSize = 17.0f * rasterScale;
        const auto loadFirstFont = [&](const auto &paths, float size) -> ImFont * {
            for (const char *path : paths) {
                if (std::filesystem::exists(path)) {
                    if (ImFont *font = io.Fonts->AddFontFromFileTTF(path, size)) return font;
                }
            }
            return nullptr;
        };

        constexpr std::array regularFonts{
            "/System/Library/Fonts/Menlo.ttc",
            "C:/Windows/Fonts/consola.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        };
        std::string interfaceFontPath;
        for (const auto &path : assetCandidates("JetBrainsMono-Regular.ttf")) {
            if (!std::filesystem::is_regular_file(path)) continue;
            interfaceFontPath = path.string();
            io.FontDefault = io.Fonts->AddFontFromFileTTF(interfaceFontPath.c_str(), defaultFontSize);
            if (io.FontDefault) break;
            interfaceFontPath.clear();
        }
        if (!io.FontDefault) io.FontDefault = loadFirstFont(regularFonts, defaultFontSize);
        if (!io.FontDefault) {
            ImFontConfig fallback;
            fallback.SizePixels = defaultFontSize;
            io.FontDefault = io.Fonts->AddFontDefault(&fallback);
        }

        ImFontConfig mergeConfig;
        mergeConfig.MergeMode = true;
        mergeConfig.PixelSnapH = true;

        static constexpr std::array kFontCandidates = {
            "/System/Library/Fonts/Supplemental/STIXTwoMath.otf",
            "C:/Windows/Fonts/cambria.ttc",
            "/usr/share/fonts/truetype/stix/STIXGeneral-Regular.ttf",
            "C:/Windows/Fonts/segoeui.ttf",
            "C:/Windows/Fonts/arial.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf",
            "/usr/share/fonts/liberation/LiberationSans-Regular.ttf",
            "/Library/Fonts/Arial Unicode.ttf",
            "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
        };

        const char *mathFontPath = nullptr;
        for (const char *fontPath : kFontCandidates) {
            if (std::filesystem::exists(fontPath) &&
                io.Fonts->AddFontFromFileTTF(fontPath, defaultFontSize, &mergeConfig, kMathGlyphRanges) != nullptr) {
                mathFontPath = fontPath;
                break;
            }
        }

        if (!interfaceFontPath.empty()) {
            titleFont = io.Fonts->AddFontFromFileTTF(interfaceFontPath.c_str(), 17.0f * rasterScale);
        }

        ImFontConfig infoMathConfig;
        infoMathConfig.PixelSnapH = true;
        infoMathConfig.OversampleH = 2;
        infoMathConfig.OversampleV = 2;

        if (mathFontPath) {
            if (ImFont *font = io.Fonts->AddFontFromFileTTF(mathFontPath, infoFontSize, &infoMathConfig, kInfoMathGlyphRanges)) {
                return font;
            }
        }

        for (const char *fontPath : kFontCandidates) {
            if (std::filesystem::exists(fontPath)) {
                if (ImFont *font = io.Fonts->AddFontFromFileTTF(fontPath, infoFontSize, &infoMathConfig,
                                                                kInfoMathGlyphRanges)) {
                    return font;
                }
            }
        }

        return nullptr;
    }

    const char *stageName(CloudBuildStage stage) {
        switch (stage) {
            case CloudBuildStage::Idle: return "Idle";
            case CloudBuildStage::CacheHit: return "Cache hit";
            case CloudBuildStage::ScanningDensity:
                return "Scanning density";
            case CloudBuildStage::PreviewReady: return "Preview ready";
            case CloudBuildStage::Refining: return "Refining";
            case CloudBuildStage::Complete: return "Complete";
        }
        return "Unknown";
    }

    float sidebarWidth(float windowWidth) {
        return std::min(324.0f, windowWidth * 0.46f);
    }

    float stageLeft(float windowWidth) {
        return sidebarWidth(windowWidth) + 2.0f * kWorkspaceGap;
    }

    bool choiceButton(const char *label, bool selected, ImVec2 size) {
        if (selected) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_Header));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetStyleColorVec4(ImGuiCol_HeaderHovered));
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_CheckMark));
        }
        const bool pressed = ImGui::Button(label, size);
        if (selected) {
            ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                               IM_COL32(110, 166, 222, 115),
                                               ImGui::GetStyle().FrameRounding);
            ImGui::PopStyleColor(3);
        }
        return pressed;
    }

    void fieldLabel(const char *label) {
        ImGui::TextUnformatted(label);
        ImGui::SetNextItemWidth(-1.0f);
    }

    bool quantumSlider(const char *id, const char *label, const char *symbol, ImVec4 color,
                       int &value, int minimum, int maximum) {
        const float left = ImGui::GetCursorPosX();
        const float sliderX = left + ImGui::GetContentRegionAvail().x * 0.53f;
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(color, "%s", symbol);
        ImGui::SameLine(left + 23.0f);
        ImGui::TextUnformatted(label);
        ImGui::SameLine(std::max(sliderX, ImGui::GetCursorPosX()));
        ImGui::SetNextItemWidth(-1.0f);
        const bool fixed = minimum == maximum;
        ImGui::BeginDisabled(fixed);
        if (fixed) {
            ImGui::PushStyleColor(ImGuiCol_SliderGrab, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
        }
        ImGui::SliderInt(id, &value, minimum, maximum, "%d", ImGuiSliderFlags_AlwaysClamp);
        const bool changed = ImGui::IsItemDeactivatedAfterEdit();
        if (fixed) ImGui::PopStyleColor();
        ImGui::EndDisabled();
        return changed;
    }

    const char *clipModeName(ClipMode mode) {
        switch (mode) {
            case ClipMode::XPlane: return "X plane";
            case ClipMode::PositiveXY: return "+X +Y quadrant";
            case ClipMode::PositiveXYZ: return "+X +Y +Z octant";
        }
        return "Unknown";
    }

    bool clipModeCombo(const char *label, ClipMode &mode) {
        bool changed = false;
        if (ImGui::BeginCombo(label, clipModeName(mode))) {
            for (int i = 0; i <= static_cast<int>(ClipMode::PositiveXYZ); ++i) {
                const auto candidate = static_cast<ClipMode>(i);
                const bool selected = candidate == mode;
                if (ImGui::Selectable(clipModeName(candidate), selected)) {
                    mode = candidate;
                    changed = true;
                }
                if (selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        return changed;
    }

    float orbitalMaxRadius(const QuantumState &state) {
        return 9.5f * static_cast<float>(state.n * state.n);
    }

    constexpr float kMinimumViewDistance = 15.0f;

    float fittedViewDistance(int principalNumber) {
        return 45.0f * static_cast<float>(principalNumber * principalNumber);
    }

    float maximumViewDistance(int principalNumber) {
        return std::max(2200.0f, fittedViewDistance(principalNumber) * 2.0f);
    }

    int densityRadialSamples(const QuantumState &state, int pointCount) {
        // High-n orbitals are much larger and have more nodes. A capped
        // sample count keeps the UI responsive while preserving the broad shape.
        int base = 120 + state.n * 45;
        if (state.n >= 7) base = 560;
        if (pointCount > 250000) base += 80;
        if (pointCount > 450000) base += 80;
        return base;
    }

    int densityThetaSamples(const QuantumState &state, int pointCount) {
        // Angular sampling grows more slowly than radial sampling because phi is
        // sampled uniformly when individual points are generated.
        int base = 96 + state.n * 20;
        if (state.n >= 7) base = 288;
        if (pointCount > 250000) base += 48;
        return base;
    }

    float safeDensity(float r, float theta, const QuantumState &state) {
        // Bad floating-point values should not poison the CDF. Treat them as
        // zero density and let valid cells dominate the distribution.
        const float density = QuantumSimulation::computeProbability(r, theta, 0.0f, state);
        return std::isfinite(density) && density > 0.0f ? density : 0.0f;
    }

    std::tm localTime(std::time_t value) {
        std::tm result{};
#ifdef _WIN32
        localtime_s(&result, &value);
#else
        localtime_r(&value, &result);
#endif
        return result;
    }
}

Engine::Engine(AppConfig config)
    : m_width(config.windowWidth),
      m_height(config.windowHeight),
      m_config(std::move(config)) {
    applyRuntimeConfig(m_config);
    resetCameraToLaunchPose();

    initGlfwWindow();
    initOpenGL();
    initImGui();
    setupCallbacks();
    regenerateCloud();
}

Engine::~Engine() {
    m_buildCancelled.store(true);
    if (m_buildThread.joinable()) {
        m_buildThread.join();
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    for (const auto &artwork : m_equationArtwork) {
        if (artwork.texture) glDeleteTextures(1, &artwork.texture);
    }
    for (const auto &preview : m_previews) glDeleteTextures(1, &preview.amplitude);
    glDeleteTextures(1, &m_atlas);
    glDeleteFramebuffers(1, &m_atlasFramebuffer);
    if (m_sliceTexture) glDeleteTextures(1, &m_sliceTexture);
    if (m_sliceVao) glDeleteVertexArrays(1, &m_sliceVao);
    if (m_cloudVao) glDeleteVertexArrays(1, &m_cloudVao);
    if (m_axesVao) glDeleteVertexArrays(1, &m_axesVao);
    if (m_posVbo) glDeleteBuffers(1, &m_posVbo);
    if (m_normVbo) glDeleteBuffers(1, &m_normVbo);
    if (m_omegaVbo) glDeleteBuffers(1, &m_omegaVbo);
    if (m_axesVbo) glDeleteBuffers(1, &m_axesVbo);
    if (m_cloudProgram) glDeleteProgram(m_cloudProgram);
    if (m_axesProgram) glDeleteProgram(m_axesProgram);
    if (window) glfwDestroyWindow(window);
    glfwTerminate();
}

void Engine::applyInterfaceStyle() {
    ImGui::StyleColorsDark();

    ImGuiStyle &style = ImGui::GetStyle();
    style.WindowPadding = ImVec2(12.0f, 11.0f);
    style.FramePadding = ImVec2(6.0f, 6.0f);
    style.ItemSpacing = ImVec2(7.0f, 8.0f);
    style.ItemInnerSpacing = ImVec2(5.0f, 5.0f);
    style.WindowRounding = 5.0f;
    style.PopupRounding = 5.0f;
    style.FrameRounding = 4.0f;
    style.GrabRounding = 4.0f;
    style.ScrollbarSize = 8.0f;
    style.TabRounding = 4.0f;
    style.TabBarBorderSize = 1.0f;
    style.TabBarOverlineSize = 2.0f;
    style.WindowBorderSize = 1.0f;
    style.FrameBorderSize = 1.0f;
    style.SeparatorTextPadding = ImVec2(0.0f, 6.0f);
    style.SeparatorTextBorderSize = 1.0f;

    auto &colors = style.Colors;
    const ImVec4 accent(0.42f, 0.79f, 1.0f, 1.0f);
    colors[ImGuiCol_CheckMark] = accent;
    colors[ImGuiCol_SliderGrab] = accent;
    colors[ImGuiCol_SliderGrabActive] = ImVec4(1.0f, 0.79f, 0.35f, 1.0f);
    colors[ImGuiCol_TabSelectedOverline] = accent;
    colors[ImGuiCol_TabDimmedSelectedOverline] = accent;
    colors[ImGuiCol_PlotHistogram] = accent;
    colors[ImGuiCol_NavCursor] = accent;
    const ImVec4 panel(0.038f, 0.054f, 0.078f, 1.0f);
    const ImVec4 surface(0.052f, 0.082f, 0.119f, 1.0f);
    const ImVec4 hover(0.079f, 0.143f, 0.197f, 1.0f);
    const ImVec4 selected(0.082f, 0.178f, 0.260f, 1.0f);
    const ImVec4 selectedHover(0.138f, 0.229f, 0.310f, 1.0f);
    colors[ImGuiCol_Text] = ImVec4(0.93f, 0.94f, 0.96f, 1.0f);
    colors[ImGuiCol_TextDisabled] = ImVec4(0.64f, 0.67f, 0.72f, 1.0f);
    colors[ImGuiCol_WindowBg] = panel;
    colors[ImGuiCol_PopupBg] = panel;
    colors[ImGuiCol_Border] = ImVec4(0.16f, 0.27f, 0.38f, 1.0f);
    colors[ImGuiCol_Separator] = colors[ImGuiCol_Border];
    colors[ImGuiCol_FrameBg] = surface;
    colors[ImGuiCol_FrameBgHovered] = hover;
    colors[ImGuiCol_FrameBgActive] = hover;
    colors[ImGuiCol_Button] = surface;
    colors[ImGuiCol_ButtonHovered] = hover;
    colors[ImGuiCol_ButtonActive] = selectedHover;
    colors[ImGuiCol_Header] = selected;
    colors[ImGuiCol_HeaderHovered] = selectedHover;
    colors[ImGuiCol_HeaderActive] = selectedHover;
    colors[ImGuiCol_Tab] = panel;
    colors[ImGuiCol_TabHovered] = hover;
    colors[ImGuiCol_TabSelected] = surface;
    colors[ImGuiCol_TabDimmed] = panel;
    colors[ImGuiCol_TabDimmedSelected] = surface;
}

void Engine::applyRuntimeConfig(const AppConfig &config) {
    // This is shared by normal startup and full reset, so config-backed runtime
    // settings stay in one place.
    pointBudget = std::clamp(config.pointCount, kMinimumPointCount, kMaximumPointCount);
    m_automaticPointCount = config.automaticPointCount;
    m_manualPointBudget = m_automaticPointCount ? std::nullopt : std::optional{pointBudget};
    clipEnabled = config.clipEnabled;
    clipPlane = config.clipPlane;
    clipMode = config.clipMode;
    colorIntensity = config.colorIntensity;
    pointSize = std::clamp(config.pointSize, kMinimumPointSize, kMaximumPointSize);
    animationSpeed = config.animationSpeed;
    renderMode = config.renderMode;
}

void Engine::resetCameraToLaunchPose() {
    // Camera reset is separate from AppConfig because these values are view
    // ergonomics, not persisted user defaults.
    camera.yaw = -40.0f;
    camera.pitch = 25.0f;
    camera.distance = fittedViewDistance(state.n);
    m_framedPrincipalNumber = state.n;
    camera.targetPos = glm::vec3(0.0f);
    camera.targetYaw = camera.yaw;
    camera.targetPitch = camera.pitch;
    camera.targetDistance = camera.distance;
    camera.destinationTargetPos = camera.targetPos;
}

void Engine::cacheCloud(const CloudCacheKey &key) {
    std::erase_if(m_cloudCache, [&](const CloudCacheEntry &entry) { return entry.key == key; });
    m_cloudCache.push_front({key, cloudPoints});
    if (m_cloudCache.size() > kCacheLimit) m_cloudCache.pop_back();
}

const CloudCacheEntry *Engine::findCachedCloud(const CloudCacheKey &key) const {
    const auto found = std::find_if(m_cloudCache.begin(), m_cloudCache.end(),
                                    [&](const CloudCacheEntry &entry) { return entry.key == key; });
    return found == m_cloudCache.end() ? nullptr : &*found;
}

int Engine::previewPointCount(const QuantumState &targetState, int targetPointCount) const {
    // High-n full clouds can take noticeable time, so draw a smaller preview
    // first and refine asynchronously.
    if (targetPointCount <= 90000) return targetPointCount;
    if (targetState.n >= 7) return std::min(targetPointCount, std::max(65000, targetPointCount / 4));
    return std::min(targetPointCount, 120000);
}

void Engine::regenerateCloud() {
    // Sanitize UI/config values before they reach the math routines.
    state.n = std::clamp(state.n, 1, QUANTUMATOM_MAX_N);
    state.l = std::clamp(state.l, 0, state.n - 1);
    state.m = std::clamp(state.m, -state.l, state.l);
    const int baseCount = std::clamp(m_config.pointCount, kMinimumPointCount, kMaximumPointCount);
    pointBudget = m_automaticPointCount ? adaptivePointCount(state, baseCount)
        : std::clamp(m_manualPointBudget.value_or(baseCount), kMinimumPointCount, kMaximumPointCount);

    if (state.n != m_framedPrincipalNumber) {
        // Preserve the user's relative zoom and pan as the orbital scale changes.
        const float scale = fittedViewDistance(state.n) / fittedViewDistance(m_framedPrincipalNumber);
        const float maximum = maximumViewDistance(state.n);
        camera.distance = std::clamp(camera.distance * scale, kMinimumViewDistance, maximum);
        camera.targetDistance = std::clamp(camera.targetDistance * scale, kMinimumViewDistance, maximum);
        camera.targetPos *= scale;
        camera.destinationTargetPos *= scale;
        m_framedPrincipalNumber = state.n;
    }

    // Only one cloud build should own the pending buffers at a time.
    m_buildCancelled.store(true);
    if (m_buildThread.joinable()) {
        m_buildThread.join();
    }

    m_cloudReady.store(false);
    if (renderMode == RenderMode::DensitySlice) {
        m_buildProgress.store(0);
        m_buildStage.store(static_cast<int>(CloudBuildStage::Idle));
        return;
    }

    const CloudCacheKey key{state, pointBudget, m_realOrbital};
    if (const auto cached = findCachedCloud(key)) {
        // Cache hits still mark the VBO dirty so the cached CPU cloud is
        // uploaded to the GPU on the next draw.
        cloudPoints = cached->points;
        m_displayedCloudState = key.state;
        m_vboDirty = true;
        m_buildProgress.store(100);
        m_buildStage.store(static_cast<int>(CloudBuildStage::CacheHit));
        return;
    }

    cloudPoints.clear();
    m_buildCancelled.store(false);
    m_buildProgress.store(0);
    m_buildStage.store(static_cast<int>(CloudBuildStage::ScanningDensity));

    const QuantumState capturedState = state;
    const int targetPoints = pointBudget;
    const int previewPoints = previewPointCount(capturedState, targetPoints);

    m_buildThread = std::thread([this, capturedState, targetPoints, previewPoints, key]() {
        // Everything in this lambda runs off the render thread. It may prepare
        // CPU vectors, but it never touches OpenGL objects.
        std::mt19937 gen(std::random_device{}());
        std::uniform_real_distribution<float> dis(0.0f, 1.0f);

        DensityGrid grid;
        grid.radialSamples = densityRadialSamples(capturedState, targetPoints);
        grid.thetaSamples = densityThetaSamples(capturedState, targetPoints);
        grid.maxR = orbitalMaxRadius(capturedState);

        const size_t cellCount = static_cast<size_t>(grid.radialSamples) *
                                 static_cast<size_t>(grid.thetaSamples);
        std::vector<double> weights(cellCount, 0.0);

        // Parallelize the expensive density scan across radial rows. The worker
        // count is capped so the UI thread and OS still have breathing room.
        std::atomic<int> nextRow{0};
        std::atomic<int> rowsDone{0};
        const unsigned hardwareWorkers = std::max(1u, std::thread::hardware_concurrency());
        const unsigned availableWorkers = hardwareWorkers > 2u ? hardwareWorkers - 1u : 1u;
        const unsigned workerCount = std::min<unsigned>(availableWorkers, 4u);
        std::vector<std::thread> workers;
        workers.reserve(workerCount);

        for (unsigned worker = 0; worker < workerCount; ++worker) {
            workers.emplace_back([&, worker]() {
                (void) worker;
                while (!m_buildCancelled.load()) {
                    const int rIndex = nextRow.fetch_add(1);
                    if (rIndex >= grid.radialSamples) break;

                    const float r = grid.maxR *
                                    (static_cast<float>(rIndex) + 0.5f) /
                                    static_cast<float>(grid.radialSamples);
                    const double radialWeight = static_cast<double>(r) * static_cast<double>(r);

                    for (int thetaIndex = 0; thetaIndex < grid.thetaSamples; ++thetaIndex) {
                        const float cosTheta = -1.0f + 2.0f *
                            (static_cast<float>(thetaIndex) + 0.5f) /
                            static_cast<float>(grid.thetaSamples);
                        const float theta = acosf(std::clamp(cosTheta, -1.0f, 1.0f));
                        const float density = safeDensity(r, theta, capturedState);

                        // In spherical coordinates dV = r^2 sin(theta) dr dtheta dphi.
                        // Uniform cos(theta) sampling already accounts for sin(theta), so
                        // the table only needs the r^2 radial volume factor.
                        const size_t idx = static_cast<size_t>(rIndex) *
                                           static_cast<size_t>(grid.thetaSamples) +
                                           static_cast<size_t>(thetaIndex);
                        weights[idx] = static_cast<double>(density) * radialWeight;
                    }

                    const int done = rowsDone.fetch_add(1) + 1;
                    if ((done & 7) == 0) {
                        m_buildProgress.store(std::clamp(done * 52 / grid.radialSamples, 0, 52));
                    }
                }
            });
        }

        for (auto &worker: workers) {
            if (worker.joinable()) worker.join();
        }
        if (m_buildCancelled.load()) return;

        // Convert cell weights into a cumulative distribution so every point can
        // be sampled with one random number plus lower_bound().
        grid.cdf.resize(cellCount);
        double total = 0.0;
        for (size_t i = 0; i < weights.size(); ++i) {
            total += weights[i];
            grid.cdf[i] = total;
        }

        if (total <= std::numeric_limits<double>::min()) {
            // Extremely invalid or degenerate settings should still produce a
            // visible cloud instead of dividing by zero or hanging generation.
            total = 0.0;
            for (size_t i = 0; i < grid.cdf.size(); ++i) {
                total += 1.0;
                grid.cdf[i] = total;
            }
        }
        grid.totalWeight = total;

        auto generatePoints = [&](int count, int progressBegin, int progressEnd) {
            // Inverse-transform sample (r, theta) from the CDF, then choose phi
            // uniformly for complex states or weighted by the real harmonic squared.
            std::vector<CloudPoint> points;
            points.reserve(static_cast<size_t>(count));

            for (int i = 0; i < count && !m_buildCancelled.load(); ++i) {
                const double sample = static_cast<double>(dis(gen)) * grid.totalWeight;
                auto it = std::lower_bound(grid.cdf.begin(), grid.cdf.end(), sample);
                size_t idx = static_cast<size_t>(std::distance(grid.cdf.begin(), it));
                idx = std::min(idx, grid.cdf.size() - 1);

                const int rIndex = static_cast<int>(idx / static_cast<size_t>(grid.thetaSamples));
                const int thetaIndex = static_cast<int>(idx % static_cast<size_t>(grid.thetaSamples));

                const float r = grid.maxR *
                                (static_cast<float>(rIndex) + dis(gen)) /
                                static_cast<float>(grid.radialSamples);
                const float cosTheta = -1.0f + 2.0f *
                    (static_cast<float>(thetaIndex) + dis(gen)) /
                    static_cast<float>(grid.thetaSamples);
                const float theta = acosf(std::clamp(cosTheta, -1.0f, 1.0f));
                float phi = 2.0f * PI * dis(gen);
                float azimuth = 1.0f;
                if (key.realBasis && capturedState.m != 0) {
                    do {
                        phi = 2.0f * PI * dis(gen);
                        const float angle = std::abs(capturedState.m) * phi;
                        azimuth = capturedState.m > 0 ? cosf(angle) : sinf(angle);
                    } while (dis(gen) > azimuth * azimuth);
                    azimuth *= std::sqrt(2.0f);
                }
                const float amplitude = QuantumSimulation::computeMeridianAmplitude(r, theta, capturedState) * azimuth;
                const float density = amplitude * amplitude;
                const float sinTheta = sinf(theta);
                // The scene uses Y as the polar axis, matching theta measured
                // from the vertical axis.
                glm::vec3 pos(
                    r * sinTheta * cosf(phi),
                    r * cosf(theta),
                    r * sinTheta * sinf(phi)
                );

                const float rPerp2 = pos.x * pos.x + pos.z * pos.z;
                const float axisSoftening = 0.05f * grid.maxR;
                const float rawOmega = 1.0f / (rPerp2 + axisSoftening * axisSoftening);

                points.push_back({pos, density, amplitude < 0.0f, rawOmega});

                if ((i & 0x7FF) == 0) {
                    const int local = count > 0 ? i * (progressEnd - progressBegin) / count : 0;
                    m_buildProgress.store(std::clamp(progressBegin + local, 0, 99));
                }
            }

            if (!key.realBasis && !points.empty()) {
                std::vector<float> rawOmegas;
                rawOmegas.reserve(points.size());

                for (const auto &p : points) {
                    rawOmegas.push_back(p.omega);
                }

                auto median = rawOmegas.begin() + rawOmegas.size() / 2;
                std::nth_element(rawOmegas.begin(), median, rawOmegas.end());

                const float medianOmega = std::max(*median, 1e-8f);
                const float targetMedianOmega = 0.48f;
                const float scale = targetMedianOmega / medianOmega;

                for (auto &p : points) {
                    p.omega = std::clamp(p.omega * scale, 0.05f, 1.25f);
                }
            }

            return points;
        };

        auto publish = [&](std::vector<CloudPoint> &&points, bool finalCloud) {
            if (m_buildCancelled.load()) return;

            {
                // The render thread picks up m_pendingCloud in drawScene(). The
                // mutex protects the handoff, while the atomic flag avoids
                // locking every frame when no new cloud is ready.
                std::lock_guard<std::mutex> lock(m_swapMutex);
                m_pendingCloud = std::move(points);
                m_pendingKey = key;
                m_pendingIsFinal = finalCloud;
                m_cloudReady.store(true);
            }
            m_buildStage.store(static_cast<int>(finalCloud ? CloudBuildStage::Complete : CloudBuildStage::PreviewReady));
            if (finalCloud) {
                m_buildProgress.store(100);
            }
        };

        const bool progressive = previewPoints < targetPoints;
        // Show something quickly, then spend extra time on the final density if
        // the requested cloud is expensive.
        auto preview = generatePoints(previewPoints, 55, progressive ? 68 : 100);
        if (m_buildCancelled.load()) return;
        publish(std::move(preview), !progressive);

        if (!progressive) return;

        for (int spin = 0; spin < 60 && m_cloudReady.load() && !m_buildCancelled.load(); ++spin) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        m_buildStage.store(static_cast<int>(CloudBuildStage::Refining));
        auto refined = generatePoints(targetPoints, 68, 100);
        if (m_buildCancelled.load()) return;
        publish(std::move(refined), true);
    });
}

void Engine::resetSimulation() {
    // R means "exactly as launched": cancel background work, restore launch
    // config/state, clear transient caches, and rebuild from scratch.
    m_buildCancelled.store(true);
    if (m_buildThread.joinable()) {
        m_buildThread.join();
    }

    m_rotation = {};
    m_particleTime = 0.0f;
    m_atlasDirty = true;
    state = {};
    applyRuntimeConfig(m_config);
    m_realOrbital = false;
    m_signColors = false;
    resetCameraToLaunchPose();
    m_firstMouse = true;
    m_mouseButtonDown = -1;
    m_showAxes = kShowAxesAtLaunch;
    m_lastScreenshotPath.clear();
    m_cloudCache.clear();
    cloudPoints.clear();
    m_pendingCloud.clear();
    m_cloudReady.store(false);
    m_buildProgress.store(0);
    m_buildStage.store(static_cast<int>(CloudBuildStage::Idle));
    m_vboDirty = true;
    regenerateCloud();
}

void Engine::initShaders() {
    m_cloudProgram = ShaderLoader::createProgramFromFiles("cloud.vert.glsl", "cloud.frag.glsl");
    m_axesProgram = ShaderLoader::createProgramFromFiles("axes.vert.glsl", "axes.frag.glsl");

    m_uCloudViewProjection = glGetUniformLocation(m_cloudProgram, "uViewProjection");
    m_uCloudTime = glGetUniformLocation(m_cloudProgram, "uTime");
    m_uCloudM = glGetUniformLocation(m_cloudProgram, "uMFloat");
    m_uCloudColorIntensity = glGetUniformLocation(m_cloudProgram, "uColorIntensity");
    m_uColorScale = glGetUniformLocation(m_cloudProgram, "uColorScale");
    m_uCloudClipEnabled = glGetUniformLocation(m_cloudProgram, "uClipEnabled");
    m_uCloudClipPlane = glGetUniformLocation(m_cloudProgram, "uClipPlane");
    m_uCloudClipMode = glGetUniformLocation(m_cloudProgram, "uClipMode");
    m_uCloudRenderMode = glGetUniformLocation(m_cloudProgram, "uRenderMode");
    m_uCloudPointSize = glGetUniformLocation(m_cloudProgram, "uPointSize");
    m_uOrbitalAmplitude = glGetUniformLocation(m_cloudProgram, "uOrbitalAmplitude");
    m_uRealOrbitalM = glGetUniformLocation(m_cloudProgram, "uRealOrbitalM");
    m_uSignColors = glGetUniformLocation(m_cloudProgram, "uSignColors");
    m_uSliceLayout = glGetUniformLocation(m_cloudProgram, "uSliceLayout");
    m_uSliceToOrbital = glGetUniformLocation(m_cloudProgram, "uSliceToOrbital");

    m_uAxesViewProjection = glGetUniformLocation(m_axesProgram, "uViewProjection");
}

void Engine::initGlfwWindow() {
#ifdef __APPLE__
    glfwInitHint(GLFW_COCOA_CHDIR_RESOURCES, GLFW_FALSE);
#endif
    if (!glfwInit()) throw std::runtime_error("Failed to initialize GLFW.");

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#endif

    window = glfwCreateWindow(m_width, m_height, "QuantumAtom", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        throw std::runtime_error("Failed to create GLFW window.");
    }

    glfwMakeContextCurrent(window);
    glfwSwapInterval(m_config.vsync ? 1 : 0);
    glfwSetWindowUserPointer(window, this);
}

void Engine::initOpenGL() {
    if (!loadOpenGLFunctions()) {
        throw std::runtime_error("Failed to initialize GLAD.");
    }

    if (!GLAD_GL_VERSION_3_3) {
        throw std::runtime_error("QuantumAtom requires OpenGL 3.3 or newer.");
    }

    // The framebuffer can be larger than the window on a Retina display.
    glfwGetFramebufferSize(window, &m_width, &m_height);
    m_width = std::max(1, m_width);
    m_height = std::max(1, m_height);
    glViewport(0, 0, m_width, m_height);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_PROGRAM_POINT_SIZE);
    glEnable(GL_BLEND);

    initShaders();
    initStaticGeometry();
    initEquationTextures();
}

void Engine::initEquationTextures() {
    constexpr std::array files{"orbital-equations.png", "orbital-equations-compact.png"};
    for (size_t i = 0; i < files.size(); ++i) {
        auto &artwork = m_equationArtwork[i];
        for (const auto &path : assetCandidates(files[i])) {
            if (path.empty()) continue;
            int width = 0;
            int height = 0;
            auto *pixels = stbi_load(path.string().c_str(), &width, &height, nullptr, STBI_rgb_alpha);
            if (!pixels) continue;

            glGenTextures(1, &artwork.texture);
            glBindTexture(GL_TEXTURE_2D, artwork.texture);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
            glGenerateMipmap(GL_TEXTURE_2D);
            glBindTexture(GL_TEXTURE_2D, 0);
            stbi_image_free(pixels);
            artwork.pixels = glm::vec2(width, height);
            break;
        }
    }
}

void Engine::initStaticGeometry() {
    // The cloud and slice share a program. Keep its sampler complete even
    // before the first slice is calculated.
    glGenVertexArrays(1, &m_sliceVao);
    glGenTextures(1, &m_sliceTexture);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_sliceTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    const float emptyDensity = 0.0f;
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R32F, 1, 1, 0, GL_RED, GL_FLOAT, &emptyDensity);
    glBindTexture(GL_TEXTURE_2D, 0);

    const std::array<float, 36> axes = {
        0.0f, 0.0f, 0.0f, 1.0f, 0.18f, 0.18f,
        1.0f, 0.0f, 0.0f, 1.0f, 0.18f, 0.18f,
        0.0f, 0.0f, 0.0f, 0.25f, 0.95f, 0.35f,
        0.0f, 1.0f, 0.0f, 0.25f, 0.95f, 0.35f,
        0.0f, 0.0f, 0.0f, 0.3f, 0.55f, 1.0f,
        0.0f, 0.0f, 1.0f, 0.3f, 0.55f, 1.0f,
    };

    glGenVertexArrays(1, &m_axesVao);
    glGenBuffers(1, &m_axesVbo);
    glBindVertexArray(m_axesVao);
    glBindBuffer(GL_ARRAY_BUFFER, m_axesVbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(axes.size() * sizeof(float)), axes.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                          reinterpret_cast<void *>(3 * sizeof(float)));
    glBindVertexArray(0);

}

void Engine::initImGui() {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr; // Panel geometry is supplied by the workspace layout.
    float contentScale = 1.0f;
    glfwGetWindowContentScale(window, &contentScale, nullptr);
    m_infoMathFont = loadUiFonts(io, contentScale, m_titleFont);

    applyInterfaceStyle();
    ImGui_ImplGlfw_InitForOpenGL(window, false);
    ImGui_ImplOpenGL3_Init("#version 330");
}

void Engine::setupCallbacks() {
    glfwSetFramebufferSizeCallback(window, [](GLFWwindow *win, int w, int h) {
        auto *eng = static_cast<Engine *>(glfwGetWindowUserPointer(win));
        eng->m_width = std::max(1, w);
        eng->m_height = std::max(1, h);
        glViewport(0, 0, eng->m_width, eng->m_height);
    });

    glfwSetKeyCallback(window, [](GLFWwindow *win, int key, int scancode, int action, int mods) {
        ImGui_ImplGlfw_KeyCallback(win, key, scancode, action, mods);
        auto *eng = static_cast<Engine *>(glfwGetWindowUserPointer(win));

        if (ImGui::GetIO().WantCaptureKeyboard || !(action == GLFW_PRESS || action == GLFW_REPEAT)) {
            return;
        }

        bool changed = false;
        if ((key == GLFW_KEY_R || key == GLFW_KEY_SPACE) && action == GLFW_PRESS) {
            eng->resetSimulation();
            return;
        }
        if (key == GLFW_KEY_S && action == GLFW_PRESS) {
            eng->requestScreenshot();
            return;
        }
        if (key == GLFW_KEY_UP) {
            eng->state.n = std::min(eng->state.n + 1, QUANTUMATOM_MAX_N);
            changed = true;
        }
        if (key == GLFW_KEY_DOWN) {
            eng->state.n = std::max(eng->state.n - 1, 1);
            changed = true;
        }
        if (key == GLFW_KEY_C && action == GLFW_PRESS) {
            eng->clipEnabled = !eng->clipEnabled;
        }

        if (changed) {
            eng->state.l = std::clamp(eng->state.l, 0, eng->state.n - 1);
            eng->state.m = std::clamp(eng->state.m, -eng->state.l, eng->state.l);
            eng->regenerateCloud();
        }
    });

    glfwSetMouseButtonCallback(window, [](GLFWwindow *win, int button, int action, int mods) {
        ImGui_ImplGlfw_MouseButtonCallback(win, button, action, mods);
        auto *eng = static_cast<Engine *>(glfwGetWindowUserPointer(win));
        if (!ImGui::GetIO().WantCaptureMouse) {
            eng->m_mouseButtonDown = action == GLFW_PRESS ? button : -1;
        } else {
            eng->m_mouseButtonDown = -1;
        }
    });

    glfwSetCursorPosCallback(window, [](GLFWwindow *win, double xpos, double ypos) {
        ImGui_ImplGlfw_CursorPosCallback(win, xpos, ypos);
        auto *eng = static_cast<Engine *>(glfwGetWindowUserPointer(win));
        if (eng->m_firstMouse) {
            eng->m_lastMouseX = static_cast<float>(xpos);
            eng->m_lastMouseY = static_cast<float>(ypos);
            eng->m_firstMouse = false;
            return;
        }

        const float dx = static_cast<float>(xpos) - eng->m_lastMouseX;
        const float dy = eng->m_lastMouseY - static_cast<float>(ypos);
        eng->m_lastMouseX = static_cast<float>(xpos);
        eng->m_lastMouseY = static_cast<float>(ypos);

        if (eng->m_mouseButtonDown != -1 && !ImGui::GetIO().WantCaptureMouse) {
            const bool shift = glfwGetKey(win, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
                               glfwGetKey(win, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS;
            if (shift || eng->m_mouseButtonDown == GLFW_MOUSE_BUTTON_RIGHT) {
                if (eng->renderMode == RenderMode::DensityPoints) eng->camera.pan(dx, dy);
            } else if (eng->m_mouseButtonDown == GLFW_MOUSE_BUTTON_LEFT) {
                auto &rotation = eng->m_rotation;
                rotation.playing = false;
                // In a slice, yaw alone leaves every complex density unchanged.
                // Roll horizontally and tilt vertically so both gestures are visible.
                const bool slice = eng->renderMode == RenderMode::DensitySlice;
                const auto axis = slice ? glm::vec3(0, 0, -1) : glm::vec3(0, 1, 0);
                auto drag = glm::rotate(glm::mat4(1), glm::radians(dx * 0.35f), axis)
                                * glm::rotate(glm::mat4(1), glm::radians(-dy * 0.35f), glm::vec3(1, 0, 0));
                if (!slice) {
                    const glm::mat4 view = glm::mat4(glm::mat3(eng->camera.getViewMatrix()));
                    drag = glm::transpose(view) * drag * view;
                }
                rotation.manual = drag * rotation.matrix();
                rotation.angles = {};
                eng->m_atlasDirty = true;
            }
        }
    });

    glfwSetScrollCallback(window, [](GLFWwindow *win, double xoff, double yoff) {
        ImGui_ImplGlfw_ScrollCallback(win, xoff, yoff);
        (void) xoff;
        if (!ImGui::GetIO().WantCaptureMouse) {
            auto *eng = static_cast<Engine *>(glfwGetWindowUserPointer(win));
            if (eng->renderMode != RenderMode::DensityPoints) return;
            eng->camera.targetDistance *= std::exp(-0.10f * static_cast<float>(yoff));
            eng->camera.targetDistance = std::clamp(eng->camera.targetDistance, kMinimumViewDistance,
                                                    maximumViewDistance(eng->state.n));
        }
    });

    glfwSetCharCallback(window, [](GLFWwindow *win, unsigned int codepoint) {
        ImGui_ImplGlfw_CharCallback(win, codepoint);
    });
}

void Engine::renderUI() {
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();

    const auto &io = ImGui::GetIO();
    const double now = glfwGetTime();
    ++m_frameCount;
    if (now - m_lastFpsUpdateTime >= 0.5) {
        m_fps = static_cast<float>(m_frameCount) / static_cast<float>(now - m_lastFpsUpdateTime);
        m_frameTimeMs = m_fps > 0.0f ? 1000.0f / m_fps : 0.0f;
        m_frameCount = 0;
        m_lastFpsUpdateTime = now;
    }

    const float width = sidebarWidth(io.DisplaySize.x);
    const float viewportLeft = stageLeft(io.DisplaySize.x);
    const float viewportRight = io.DisplaySize.x - kWorkspaceGap;
    const float viewportBottom = io.DisplaySize.y - kWorkspaceBottom;
    bool rebuildCloud = false;
    constexpr ImGuiWindowFlags fixedPanelFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings;
    ImGui::SetNextWindowPos(ImVec2(kWorkspaceGap, kWorkspaceGap));
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x - 2.0f * kWorkspaceGap, kToolbarHeight));
    if (ImGui::Begin("##Toolbar", nullptr, fixedPanelFlags)) {
        auto *draw = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetWindowPos();
        const ImVec2 markCenter(origin.x + 25.0f, origin.y + kToolbarHeight * 0.5f);
        draw->AddRectFilled(ImVec2(markCenter.x - 12.5f, markCenter.y - 12.5f),
                            ImVec2(markCenter.x + 12.5f, markCenter.y + 12.5f),
                            ImGui::GetColorU32(ImGuiCol_Header), 4.0f);
        if (m_infoMathFont) ImGui::PushFont(m_infoMathFont);
        const char *mark = utf8Text(u8"ψ");
        const ImVec2 markSize = ImGui::CalcTextSize(mark);
        draw->AddText(ImVec2(markCenter.x - markSize.x * 0.5f, markCenter.y - markSize.y * 0.5f),
                      ImGui::GetColorU32(ImGuiCol_CheckMark), mark);
        if (m_infoMathFont) ImGui::PopFont();
        if (m_titleFont) ImGui::PushFont(m_titleFont);
        ImGui::SetCursorPos(ImVec2(47.0f, (kToolbarHeight - ImGui::GetFontSize()) * 0.5f));
        ImGui::TextUnformatted("QuantumAtom");
        if (m_titleFont) ImGui::PopFont();

        const char *points = "Density points";
        const char *slice = "Density slice";
        const float segmentWidth = std::max(ImGui::CalcTextSize(points).x, ImGui::CalcTextSize(slice).x) + 24.0f;
        const float switchLeft = ImGui::GetWindowWidth() - 2.0f * segmentWidth - 19.0f;
        ImGui::SetCursorPos(ImVec2(switchLeft, 10.0f));
        if (choiceButton(points, renderMode == RenderMode::DensityPoints, ImVec2(segmentWidth, 30.0f))) {
            rebuildCloud |= renderMode != RenderMode::DensityPoints;
            renderMode = RenderMode::DensityPoints;
        }
        ImGui::SameLine();
        if (choiceButton(slice, renderMode == RenderMode::DensitySlice, ImVec2(segmentWidth, 30.0f))) {
            renderMode = RenderMode::DensitySlice;
        }
    }
    ImGui::End();

    ImGui::SetNextWindowPos(ImVec2(kWorkspaceGap, kWorkspaceTop));
    ImGui::SetNextWindowSize(ImVec2(width, std::max(1.0f, viewportBottom - kWorkspaceTop)));
    if (ImGui::Begin("##OrbitalSidebar", nullptr, fixedPanelFlags & ~ImGuiWindowFlags_NoScrollbar)) {
        if (ImGui::BeginTabBar("##SidebarTabs", ImGuiTabBarFlags_FittingPolicyScroll)) {
            if (ImGui::BeginTabItem("Orbitals")) {
                rebuildCloud |= renderOrbitalControls();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Display")) {
                rebuildCloud |= renderAppearanceControls();
                ImGui::Spacing();
                if (renderMode == RenderMode::DensityPoints && ImGui::CollapsingHeader("Camera")) {
                    renderViewControls();
                }
                renderDiagnostics();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }

        const auto stage = static_cast<CloudBuildStage>(m_buildStage.load());
        const int percent = m_buildProgress.load();
        if (renderMode == RenderMode::DensityPoints && percent < 100 &&
            stage != CloudBuildStage::Idle && stage != CloudBuildStage::CacheHit) {
            ImGui::Spacing();
            ImGui::TextDisabled("%s", stageName(stage));
            ImGui::ProgressBar(static_cast<float>(percent) / 100.0f, ImVec2(-1.0f, 7.0f), "");
        }
    }
    ImGui::End();

    const auto outline = ImGui::GetColorU32(ImGuiCol_Border);
    ImGui::GetBackgroundDrawList()->AddRect(ImVec2(viewportLeft, kWorkspaceTop + kViewportHeader - 1.0f),
                                           ImVec2(viewportRight, viewportBottom), outline);
    ImGui::SetNextWindowPos(ImVec2(viewportLeft, kWorkspaceTop));
    ImGui::SetNextWindowSize(ImVec2(viewportRight - viewportLeft, kViewportHeader));
    constexpr ImGuiWindowFlags captionFlags = fixedPanelFlags | ImGuiWindowFlags_NoInputs;
    if (ImGui::Begin("##OrbitalCaption", nullptr, fixedPanelFlags)) {
        constexpr std::string_view orbitalLetters = "spdfghiklm";
        if (m_titleFont) ImGui::PushFont(m_titleFont);
        if (state.l >= 0 && static_cast<size_t>(state.l) < orbitalLetters.size()) {
            ImGui::Text("%d%c", state.n, orbitalLetters[state.l]);
        } else {
            ImGui::TextUnformatted("Orbital");
        }
        if (m_titleFont) ImGui::PopFont();
        if (ImGui::GetWindowWidth() >= 410.0f) {
            ImGui::SameLine(0.0f, 18.0f);
            if (m_infoMathFont) ImGui::PushFont(m_infoMathFont);
            ImGui::TextColored(ImVec4(0.45f, 0.82f, 1.0f, 1.0f), "n = %d", state.n);
            ImGui::SameLine(0.0f, 12.0f);
            ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.47f, 1.0f), "ℓ = %d", state.l);
            ImGui::SameLine(0.0f, 12.0f);
            ImGui::TextColored(ImVec4(0.56f, 0.88f, 0.63f, 1.0f), "m = %d", state.m);
            if (m_infoMathFont) ImGui::PopFont();
        }

        constexpr float actionHeight = 26.0f;
        const float equationsWidth = ImGui::CalcTextSize("Equations").x + 20.0f;
        const float saveWidth = ImGui::CalcTextSize("Saved PNG").x + 20.0f;
        const float actionsWidth = equationsWidth + saveWidth + ImGui::GetStyle().ItemSpacing.x;
        ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - actionsWidth - 8.0f,
                                   (kViewportHeader - actionHeight) * 0.5f));
        if (choiceButton("Equations", m_showOrbitalEquation, ImVec2(equationsWidth, actionHeight))) {
            m_showOrbitalEquation = !m_showOrbitalEquation;
        }
        ImGui::SameLine();
        const bool saved = !m_lastScreenshotPath.empty() && now - m_screenshotSavedAt < 2.5;
        if (ImGui::Button(saved ? "Saved PNG###SavePng" : "Save PNG###SavePng",
                          ImVec2(saveWidth, actionHeight))) requestScreenshot();
        if (ImGui::BeginItemTooltip()) {
            if (m_lastScreenshotPath.empty()) {
                ImGui::TextUnformatted("Save screenshot (S)");
            } else {
                ImGui::TextUnformatted("Last screenshot");
                ImGui::TextUnformatted(m_lastScreenshotPath.c_str());
            }
            ImGui::EndTooltip();
        }
    }
    ImGui::End();

    ImGui::SetNextWindowPos(ImVec2(kWorkspaceGap, io.DisplaySize.y - kStatusHeight - kWorkspaceGap));
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x - 2.0f * kWorkspaceGap, kStatusHeight));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 7.0f));
    if (ImGui::Begin("##OrbitalStatus", nullptr, captionFlags)) {
        if (renderMode == RenderMode::DensityPoints) {
            ImGui::TextDisabled("%zu points", cloudPoints.size());
        } else {
            ImGui::TextDisabled("%s", m_realOrbital
                ? "Real basis"
                : "Complex basis");
        }
        ImGui::SameLine();
        ImGui::TextDisabled("  |  %s", m_signColors
            ? "±ψ sign" : "Inferno");
    }
    ImGui::End();
    ImGui::PopStyleVar();

    if (m_showOrbitalEquation) renderEquationPanel(io.DisplaySize.x, io.DisplaySize.y);
    if (rebuildCloud) regenerateCloud();
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

bool Engine::renderOrbitalControls() {
    ImGui::Spacing();
    ImGui::SeparatorText("Quantum numbers");
    bool changed = quantumSlider("##Principal", "Principal", "n", ImVec4(0.45f, 0.82f, 1.0f, 1.0f),
                                 state.n, 1, QUANTUMATOM_MAX_N);
    state.l = std::clamp(state.l, 0, state.n - 1);
    state.m = std::clamp(state.m, -state.l, state.l);
    changed |= quantumSlider("##Angular", "Angular", "ℓ",
                             ImVec4(1.0f, 0.65f, 0.47f, 1.0f), state.l, 0, state.n - 1);
    state.m = std::clamp(state.m, -state.l, state.l);
    changed |= quantumSlider("##Magnetic", "Magnetic", "m",
                             ImVec4(0.56f, 0.88f, 0.63f, 1.0f), state.m, -state.l, state.l);

    ImGui::Spacing();
    ImGui::SeparatorText("Orbital presets");
    const bool realBasis = m_realOrbital;
    const GLuint previews = presetPreviewTexture(realBasis, realBasis && m_signColors);
    const float progressSpace = renderMode == RenderMode::DensityPoints ? 36.0f : 0.0f;
    const float galleryHeight = std::max(96.0f, ImGui::GetContentRegionAvail().y - progressSpace);
    if (ImGui::BeginChild("##PresetGallery", ImVec2(0.0f, galleryHeight))) {
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        const float available = ImGui::GetContentRegionAvail().x;
        const int columns = std::clamp(static_cast<int>((available + gap) / (63.0f + gap)), 1, 4);
        const float buttonWidth = std::max(1.0f, std::floor((available - (columns - 1) * gap) / columns));
        const float imageSize = std::min(66.0f, std::max(1.0f, buttonWidth - 8.0f));
        int column = 0;
        for (size_t index = 0; index < kOrbitalPresets.size(); ++index) {
            const auto &preset = kOrbitalPresets[index];
            if (preset.n > QUANTUMATOM_MAX_N) continue;
            if (column > 0) ImGui::SameLine();
            const QuantumState selected{preset.n, preset.l, preset.m};
            ImGui::PushID(static_cast<int>(index));
            const bool active = state == selected;
            const bool pressed = previews
                ? choiceButton("##Preview", active, ImVec2(buttonWidth, imageSize + 25.0f))
                : choiceButton(preset.label.data(), active, ImVec2(buttonWidth, 32.0f));
            if (previews && ImGui::IsItemVisible()) {
                const ImVec2 tile = ImGui::GetItemRectMin();
                const ImVec2 image(std::floor(tile.x + (buttonWidth - imageSize) * 0.5f), tile.y + 4.0f);
                const float u = static_cast<float>(index % kPresetAtlasColumns);
                const float v = static_cast<float>(index / kPresetAtlasColumns);
                constexpr float inset = 0.5f / kPresetTileSize;
                auto *draw = ImGui::GetWindowDrawList();
                draw->AddImageRounded(static_cast<ImTextureID>(previews), image,
                                      ImVec2(image.x + imageSize, image.y + imageSize),
                                      ImVec2((u + inset) / kPresetAtlasColumns, (v + 1.0f - inset) / kPresetAtlasRows),
                                      ImVec2((u + 1.0f - inset) / kPresetAtlasColumns, (v + inset) / kPresetAtlasRows),
                                      IM_COL32_WHITE, 3.0f);
                const float labelWidth = ImGui::CalcTextSize(preset.label.data()).x;
                draw->AddText(ImVec2(tile.x + (buttonWidth - labelWidth) * 0.5f, image.y + imageSize + 3.0f),
                              ImGui::GetColorU32(active ? ImGuiCol_CheckMark : ImGuiCol_Text), preset.label.data());
            }
            ImGui::SetItemTooltip("n = %d    ℓ = %d    m = %d", preset.n, preset.l, preset.m);
            ImGui::PopID();
            if (pressed) {
                state = selected;
                changed = true;
            }
            column = (column + 1) % columns;
        }
    }
    ImGui::EndChild();

    return changed;
}

bool Engine::renderAppearanceControls() {
    ImGui::Spacing();
    bool rebuild = false;
    fieldLabel("Color intensity");
    ImGui::SliderFloat("##Intensity", &colorIntensity, 0.1f, 10.0f, "%.2fx",
                       ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);

    const bool previousBasis = m_realOrbital;
    {
        const float halfWidth = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        ImGui::SeparatorText("Basis");
        if (choiceButton(utf8Text(u8"Complex |ψ|²"), !m_realOrbital, ImVec2(halfWidth, 34.0f))) {
            m_realOrbital = false;
            m_signColors = false;
        }
        ImGui::SameLine();
        if (choiceButton("Real", m_realOrbital, ImVec2(halfWidth, 34.0f))) {
            m_realOrbital = true;
        }

        ImGui::SeparatorText("Color");
        if (choiceButton("Inferno", !m_signColors, ImVec2(halfWidth, 34.0f))) m_signColors = false;
        ImGui::SameLine();
        if (choiceButton(utf8Text(u8"±ψ sign"),
                         m_signColors, ImVec2(halfWidth, 34.0f))) {
            m_realOrbital = true;
            m_signColors = true;
        }
        if (m_signColors) {
            if (m_infoMathFont) ImGui::PushFont(m_infoMathFont);
            const char *negativeLabel = ImGui::GetFont()->FindGlyphNoFallback(0x2212)
                ? utf8Text(u8"−ψ") : utf8Text(u8"-ψ");
            ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.25f, 1.0f), "%s", utf8Text(u8"+ψ"));
            ImGui::SameLine(0.0f, 12.0f);
            ImGui::TextColored(ImVec4(0.32f, 0.72f, 1.0f, 1.0f), "%s", negativeLabel);
            if (m_infoMathFont) ImGui::PopFont();
        }
    }
    renderRotationControls();
    if (renderMode == RenderMode::DensityPoints) {
        rebuild |= previousBasis != m_realOrbital;
        ImGui::SeparatorText("Point cloud");
        if (ImGui::Checkbox("Automatic point count", &m_automaticPointCount)) {
            if (!m_automaticPointCount && !m_manualPointBudget) m_manualPointBudget = pointBudget;
            rebuild = true;
        }
        if (m_automaticPointCount) {
            ImGui::TextDisabled("%d points", pointBudget);
        } else {
            fieldLabel("Point count");
            ImGui::SliderInt("##Count", &*m_manualPointBudget, kMinimumPointCount, kMaximumPointCount, "%d",
                             ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
            rebuild |= ImGui::IsItemDeactivatedAfterEdit();
        }

        fieldLabel("Point size");
        ImGui::SliderFloat("##Size", &pointSize, kMinimumPointSize, kMaximumPointSize, "%.1f",
                           ImGuiSliderFlags_AlwaysClamp);

        ImGui::Spacing();
        ImGui::Checkbox("Show XYZ axes", &m_showAxes);
        ImGui::SetItemTooltip("X is red, Y is green, and Z is blue.");
        ImGui::Checkbox("Clipping", &clipEnabled);
        if (clipEnabled) {
            fieldLabel("Clip mode");
            (void) clipModeCombo("##ClipMode", clipMode);
            if (clipMode == ClipMode::XPlane) {
                fieldLabel("Clip X");
                ImGui::SliderFloat("##ClipX", &clipPlane, -600.0f, 600.0f, "%.1f");
            }
        }

        if (!m_realOrbital && state.m != 0 && ImGui::CollapsingHeader("Advanced###RenderingAdvanced")) {
            fieldLabel("Particle drift during rotation");
            ImGui::SliderFloat("##Speed", &animationSpeed, 0.0f, 4.0f, "%.2f");
        }
    }

    return rebuild;
}

void Engine::renderRotationControls() {
    ImGui::SeparatorText("Rotation");
    const float width = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    if (choiceButton(m_rotation.playing ? "Pause" : "Play", m_rotation.playing, ImVec2(width, 32)))
        m_rotation.playing = !m_rotation.playing;
    ImGui::SameLine();
    if (ImGui::Button("Reset pose", ImVec2(width, 32))) {
        m_rotation.playing = false;
        m_rotation.manual = glm::mat4(1);
        m_rotation.angles = {};
        m_particleTime = 0;
        m_atlasDirty = true;
    }
    for (int i = 0; i < 3; ++i) {
        ImGui::PushID(i);
        ImGui::Text("%c", 'X' + i);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1);
        ImGui::SliderFloat("##Rate", &m_rotation.rates[i], -120, 120, "%.0f deg/s", ImGuiSliderFlags_AlwaysClamp);
        ImGui::PopID();
    }
    ImGui::TextDisabled("Drag the orbital to pause and rotate.");
}

void Engine::renderViewControls() {
    ImGui::Spacing();

    if (ImGui::Button("Reset view",
                      ImVec2(-1.0f, 36.0f))) resetCameraToLaunchPose();

    ImGui::TextWrapped("Right-drag to pan. Scroll to zoom.");

    if (ImGui::CollapsingHeader("Fine adjustments###FineAdjustments")) {
        fieldLabel("Yaw");
        ImGui::SliderFloat("##Yaw", &camera.targetYaw, -180.0f, 180.0f, "%.1f");
        fieldLabel("Pitch");
        ImGui::SliderFloat("##Pitch", &camera.targetPitch, -89.0f, 89.0f, "%.1f");
        fieldLabel("Distance");
        ImGui::SliderFloat("##Distance", &camera.targetDistance, kMinimumViewDistance, maximumViewDistance(state.n),
                           "%.1f", ImGuiSliderFlags_Logarithmic);
        fieldLabel("Smoothing");
        ImGui::SliderFloat("##Smoothing", &camera.smoothness, 0.1f, 12.0f, "%.2f");
    }
}

void Engine::renderDiagnostics() {
    if (ImGui::CollapsingHeader("Diagnostics")) {
        ImGui::Text("QuantumAtom %s", QUANTUMATOM_VERSION_STRING);
        ImGui::Text("%.1f FPS  ·  %.2f ms", m_fps, m_frameTimeMs);
        ImGui::Text("Points  %zu / %d", cloudPoints.size(), pointBudget);
        ImGui::Text("Cached orbitals  %zu / %zu", m_cloudCache.size(), kCacheLimit);
        if (ImGui::Button("Clear cache")) {
            m_cloudCache.clear();
        }
    }
}

Engine::EquationLayout Engine::equationLayout(float windowWidth, float windowHeight) const {
    const float stageWidth = windowWidth - stageLeft(windowWidth) - 3.0f * kWorkspaceGap;
    const float stageHeight = windowHeight - kWorkspaceTop - kViewportHeader - kWorkspaceBottom;
    const float panelWidth = std::clamp(stageWidth, 1.0f, 900.0f);
    const float panelHeight = std::max(90.0f, stageHeight * 0.52f);
    const float available = std::max(1.0f, panelWidth - 59.0f);

    // The compact sheet stacks related formulas to retain a useful text size.
    const bool compact = available < 520.0f;
    const auto &preferred = m_equationArtwork[compact ? 1 : 0];
    const auto &fallback = m_equationArtwork[compact ? 0 : 1];
    const auto &artwork = preferred.texture ? preferred : fallback;
    if (!artwork.texture) return {0, {}, glm::vec2(panelWidth, panelHeight)};
    const float targetScale = compact ? 0.39f : std::max(0.23f, (panelHeight - 55.0f) / artwork.pixels.y);
    const float scale = std::min(available / artwork.pixels.x, targetScale);
    const glm::vec2 imageSize = artwork.pixels * scale;
    return {artwork.texture, imageSize, glm::vec2(panelWidth, panelHeight)};
}

void Engine::renderEquationPanel(float windowWidth, float windowHeight) {
    const auto layout = equationLayout(windowWidth, windowHeight);
    const float center = (stageLeft(windowWidth) + windowWidth - kWorkspaceGap) * 0.5f;
    ImGui::SetNextWindowPos(ImVec2(center, windowHeight - kWorkspaceBottom - kWorkspaceGap),
                            ImGuiCond_Always, ImVec2(0.5f, 1.0f));
    ImGui::SetNextWindowSize(ImVec2(layout.panelSize.x, layout.panelSize.y));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24.0f, 12.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f, 8.0f));
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                       ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("##EquationDrawer", nullptr, flags)) {
        if (m_infoMathFont) ImGui::PushFont(m_infoMathFont);
        ImGui::TextUnformatted("Hydrogen equations");
        if (m_infoMathFont) ImGui::PopFont();
        if (layout.panelSize.x >= 640.0f) {
            ImGui::SameLine(0.0f, 24.0f);
            const int radialNodes = state.n - state.l - 1;
            const int polarNodes = state.l - std::abs(state.m);
            ImGui::TextDisabled("%.2f eV  /  %d radial node%s  /  %d polar node%s",
                                -13.6f / (state.n * state.n), radialNodes, radialNodes == 1 ? "" : "s",
                                polarNodes, polarNodes == 1 ? "" : "s");
        }
        ImGui::Separator();
        if (ImGui::BeginChild("##EquationSheet", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None,
                              ImGuiWindowFlags_AlwaysVerticalScrollbar)) {
            if (layout.texture) {
                const float spareWidth = ImGui::GetContentRegionAvail().x - layout.imageSize.x;
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, spareWidth) * 0.5f);
                ImGui::Image(static_cast<ImTextureID>(layout.texture),
                             ImVec2(layout.imageSize.x, layout.imageSize.y));
            } else {
                if (m_infoMathFont) ImGui::PushFont(m_infoMathFont);
                ImGui::TextUnformatted(utf8Text(u8"ψ(r, θ, φ) = R(r) Y(θ, φ)"));
                ImGui::TextUnformatted(utf8Text(u8"p(r, θ, φ) = |ψ(r, θ, φ)|²"));
                ImGui::TextUnformatted(utf8Text(u8"Eₙ ≈ −13.6 eV / n²"));
                if (m_infoMathFont) ImGui::PopFont();
            }
        }
        ImGui::EndChild();
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

glm::mat4 Engine::Rotation::matrix() const {
    auto pose = glm::rotate(manual, glm::radians(angles.z), glm::vec3(0, 0, 1));
    pose = glm::rotate(pose, glm::radians(angles.y), glm::vec3(0, 1, 0));
    return glm::rotate(pose, glm::radians(angles.x), glm::vec3(1, 0, 0));
}

void Engine::drawScene(float deltaTime) {
    if (m_rotation.playing) {
        m_rotation.angles = glm::mod(m_rotation.angles + deltaTime * m_rotation.rates, 360.0f);
        m_particleTime += deltaTime * animationSpeed;
        m_atlasDirty = true;
    }
    if (m_cloudReady.load()) {
        std::optional<CloudCacheKey> completedKey;
        {
            std::lock_guard<std::mutex> lock(m_swapMutex);
            cloudPoints = std::move(m_pendingCloud);
            m_displayedCloudState = m_pendingKey.state;
            if (m_pendingIsFinal) completedKey = m_pendingKey;
            m_cloudReady.store(false);
        }
        if (completedKey) cacheCloud(*completedKey);
        m_vboDirty = true;
    }

    const bool showDensitySlice = renderMode == RenderMode::DensitySlice;
    glClearColor(0.016f, 0.023f, 0.037f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    int windowWidth = 0;
    int windowHeight = 0;
    glfwGetWindowSize(window, &windowWidth, &windowHeight);
    const float pixelScaleX = windowWidth > 0 ? static_cast<float>(m_width) / windowWidth : 1.0f;
    const float pixelScaleY = windowHeight > 0 ? static_cast<float>(m_height) / windowHeight : 1.0f;
    const int viewportX = std::clamp(static_cast<int>(std::round((stageLeft(windowWidth) + 1.0f) * pixelScaleX)),
                                     0, m_width - 1);
    const int rightInset = static_cast<int>(std::round((kWorkspaceGap + 1.0f) * pixelScaleX));
    const int viewportWidth = std::max(1, m_width - viewportX - rightInset);
    const float equationInset = m_showOrbitalEquation
        ? equationLayout(windowWidth, windowHeight).panelSize.y + kWorkspaceGap : 0.0f;
    const int viewportY = std::clamp(static_cast<int>(std::round((kWorkspaceBottom + equationInset + 1.0f) * pixelScaleY)),
                                     0, m_height - 1);
    const int topInset = static_cast<int>(std::round((kWorkspaceTop + kViewportHeader) * pixelScaleY));
    const int viewportHeight = std::max(1, m_height - viewportY - topInset);
    glViewport(viewportX, viewportY, viewportWidth, viewportHeight);
    glEnable(GL_SCISSOR_TEST);
    glScissor(viewportX, viewportY, viewportWidth, viewportHeight);

    camera.update(deltaTime);
    if (showDensitySlice) {
        drawDensitySlice(viewportWidth, viewportHeight);
    } else {
        glClearColor(0.022f, 0.032f, 0.050f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        const int realM = m_realOrbital ? state.m : 0;
        const auto pose = m_rotation.matrix() * canonicalPose(realM, realM && std::abs(realM) == state.l);
        const auto viewProjection = camera.getViewProjectionMatrix(viewportWidth, viewportHeight) * pose;
        drawCloud(m_particleTime, viewProjection);
        drawAxes(viewProjection);
    }

    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, m_width, m_height);
    renderUI();

    if (m_screenshotRequested) {
        if (!saveScreenshotPng()) {
            std::cerr << "[Export] Failed to write screenshot." << std::endl;
        }

        m_screenshotRequested = false;
    }
}

GLuint Engine::presetPreviewTexture(bool realBasis, bool signColors) {
    if (!m_atlasDirty && realBasis == m_atlasReal && signColors == m_atlasSign) return m_atlas;
    GLint previousFramebuffer = 0;
    std::array<GLint, 4> viewport{};
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previousFramebuffer);
    glGetIntegerv(GL_VIEWPORT, viewport.data());
    glActiveTexture(GL_TEXTURE0);
    if (!m_atlas) {
        glGenTextures(1, &m_atlas);
        glBindTexture(GL_TEXTURE_2D, m_atlas);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kPresetTileSize * kPresetAtlasColumns,
                     kPresetTileSize * kPresetAtlasRows, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glGenFramebuffers(1, &m_atlasFramebuffer);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_atlasFramebuffer);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_atlas, 0);
        if (glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, previousFramebuffer);
            glDeleteFramebuffers(1, &m_atlasFramebuffer);
            glDeleteTextures(1, &m_atlas);
            m_atlas = m_atlasFramebuffer = 0;
            return 0;
        }
    }

    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_atlasFramebuffer);
    constexpr int resolution = 193;
    std::vector<float> amplitudes;
    for (size_t index = 0; index < kOrbitalPresets.size(); ++index) {
        const auto &preset = kOrbitalPresets[index];
        if (preset.n > QUANTUMATOM_MAX_N) continue;
        auto &preview = m_previews[index];
        const bool equatorial = preset.m != 0 && std::abs(preset.m) == preset.l;
        if (!preview.amplitude) {
            sampleMeridian({preset.n, preset.l, preset.m}, resolution, amplitudes);
            preview.complexScale = sliceColorScale(amplitudes, resolution, false, 0);
            preview.realScale = equatorial ? sliceColorScale(amplitudes, resolution, true, preset.m)
                                           : preview.complexScale;
            glGenTextures(1, &preview.amplitude);
            glBindTexture(GL_TEXTURE_2D, preview.amplitude);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_R32F, resolution, resolution, 0, GL_RED, GL_FLOAT, amplitudes.data());
        }
        glViewport(static_cast<GLint>(index % kPresetAtlasColumns) * kPresetTileSize,
                   static_cast<GLint>(index / kPresetAtlasColumns) * kPresetTileSize,
                   kPresetTileSize, kPresetTileSize);
        drawSliceTexture(preview.amplitude, glm::vec2(kSliceFieldScale * 0.88f), realBasis ? preset.m : 0,
                         realBasis && equatorial, signColors, 1.0f, realBasis ? preview.realScale : preview.complexScale);
    }
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, previousFramebuffer);
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    m_atlasDirty = false;
    m_atlasReal = realBasis;
    m_atlasSign = signColors;
    return m_atlas;
}

void Engine::drawDensitySlice(int viewportWidth, int viewportHeight) {
    const bool basisChanged = m_realOrbital != m_sliceUsesRealBasis;
    const bool stateChanged = state != m_sliceState;
    m_sliceUsesRealBasis = m_realOrbital;
    const int realM = m_realOrbital ? state.m : 0;
    // An upright meridian shows the polar nodes consistently across m. The
    // equator reveals all azimuthal lobes for real sectoral orbitals.
    const bool equatorial = realM != 0 && std::abs(realM) == state.l;
    if (stateChanged) {
        sampleMeridian(state, kSliceResolution, m_sliceAmplitude);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, m_sliceTexture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R32F, kSliceResolution, kSliceResolution, 0, GL_RED, GL_FLOAT,
                     m_sliceAmplitude.data());
        m_sliceState = state;
    }
    if (stateChanged || basisChanged) {
        m_sliceColorScale = sliceColorScale(m_sliceAmplitude, kSliceResolution, equatorial, realM);
    }

    const float span = kSliceFieldScale * 0.94f * static_cast<float>(std::min(viewportWidth, viewportHeight));
    const glm::vec2 layout(span / viewportWidth, span / viewportHeight);
    drawSliceTexture(m_sliceTexture, layout, realM, equatorial, m_signColors, colorIntensity, m_sliceColorScale);
}

void Engine::drawSliceTexture(GLuint texture, glm::vec2 layout, int realM, bool equatorial,
                              bool signColors, float intensity, const glm::vec2 &colorScale) {
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glUseProgram(m_cloudProgram);
    glUniform1i(m_uCloudRenderMode, static_cast<int>(RenderMode::DensitySlice));
    glUniform1i(m_uOrbitalAmplitude, 0);
    glUniform1i(m_uRealOrbitalM, realM);
    glUniform1i(m_uSignColors, signColors ? 1 : 0);
    glUniform2fv(m_uSliceLayout, 1, glm::value_ptr(layout));
    const auto inversePose = glm::transpose(m_rotation.matrix() * canonicalPose(realM, equatorial));
    glUniformMatrix4fv(m_uSliceToOrbital, 1, GL_FALSE, glm::value_ptr(inversePose));
    glUniform1f(m_uCloudColorIntensity, intensity);
    glUniform2fv(m_uColorScale, 1, glm::value_ptr(colorScale));
    glBindVertexArray(m_sliceVao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
}

void Engine::drawAxes(const glm::mat4 &viewProjection) {
    if (!m_showAxes || !m_axesProgram || !m_axesVao) return;

    // Start at the nucleus and extend past the sampling radius for the cloud
    // currently on screen, including while another state is being generated.
    const auto &cloudState = cloudPoints.empty() ? state : m_displayedCloudState;
    const float length = 1.35f * orbitalMaxRadius(cloudState);
    const glm::mat4 transform = glm::scale(viewProjection, glm::vec3(length));
    // The guide remains readable when a dense cloud covers the nucleus.
    glDisable(GL_DEPTH_TEST);
    glUseProgram(m_axesProgram);
    glUniformMatrix4fv(m_uAxesViewProjection, 1, GL_FALSE, glm::value_ptr(transform));
    glBindVertexArray(m_axesVao);
    glDrawArrays(GL_LINES, 0, 6);
    glBindVertexArray(0);
    glUseProgram(0);
    glEnable(GL_DEPTH_TEST);
}

void Engine::drawCloud(float timeVal, const glm::mat4 &viewProjection) {
    if (cloudPoints.empty()) return;

    if (m_vboDirty) {
        // Keep static attributes in separate buffers. The shader reads position,
        // normalized density, and per-point animation speed independently.
        const size_t n = cloudPoints.size();

        std::vector<float> densities;
        densities.reserve(n);
        float maxD = 0.0f;
        for (const auto &point: cloudPoints) {
            if (std::isfinite(point.brightness) && point.brightness > 0.0f) {
                densities.push_back(point.brightness);
                maxD = std::max(maxD, point.brightness);
            }
        }
        m_pointColorScale = pointColorScale(densities, maxD);

        std::vector<float> positions(n * 3);
        std::vector<float> norms(n);
        std::vector<float> omegas(n);

        for (size_t i = 0; i < n; ++i) {
            const auto &point = cloudPoints[i];
            positions[i * 3 + 0] = point.pos.x;
            positions[i * 3 + 1] = point.pos.y;
            positions[i * 3 + 2] = point.pos.z;
            norms[i] = maxD > 0.0f && std::isfinite(point.brightness)
                ? std::clamp(point.brightness / maxD, 0.0f, 1.0f) : 0.0f;
            if (point.negative) norms[i] = -norms[i];
            omegas[i] = point.omega;
        }

        if (!m_cloudVao) glGenVertexArrays(1, &m_cloudVao);
        if (!m_posVbo) glGenBuffers(1, &m_posVbo);
        if (!m_normVbo) glGenBuffers(1, &m_normVbo);
        if (!m_omegaVbo) glGenBuffers(1, &m_omegaVbo);

        glBindVertexArray(m_cloudVao);

        glBindBuffer(GL_ARRAY_BUFFER, m_posVbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(positions.size() * sizeof(float)),
                     positions.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, nullptr);

        glBindBuffer(GL_ARRAY_BUFFER, m_normVbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(norms.size() * sizeof(float)),
                     norms.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 0, nullptr);

        glBindBuffer(GL_ARRAY_BUFFER, m_omegaVbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(omegas.size() * sizeof(float)),
                     omegas.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, 0, nullptr);

        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        m_vboDirty = false;
    }

    glDisable(GL_BLEND);
    glUseProgram(m_cloudProgram);
    // Most visual controls are uniforms, so changing color, clipping,
    // or render mode does not require regenerating or re-uploading the cloud.
    glUniformMatrix4fv(m_uCloudViewProjection, 1, GL_FALSE, glm::value_ptr(viewProjection));
    glUniform1f(m_uCloudTime, timeVal);
    glUniform1f(m_uCloudM, m_realOrbital ? 0.0f : static_cast<float>(state.m));
    glUniform1f(m_uCloudColorIntensity, colorIntensity);
    glUniform2fv(m_uColorScale, 1, glm::value_ptr(m_pointColorScale));
    glUniform1i(m_uCloudClipEnabled, clipEnabled ? 1 : 0);
    glUniform1f(m_uCloudClipPlane, clipPlane);
    glUniform1i(m_uCloudClipMode, static_cast<int>(clipMode));
    glUniform1i(m_uCloudRenderMode, static_cast<int>(renderMode));
    glUniform1f(m_uCloudPointSize, pointSize);
    glUniform1i(m_uSignColors, m_signColors);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_sliceTexture);
    glBindVertexArray(m_cloudVao);
    glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(cloudPoints.size()));
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);

    glUseProgram(0);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

void Engine::requestScreenshot() {
    m_screenshotRequested = true;
}

bool Engine::saveScreenshotPng() {
    std::vector<unsigned char> pixels(static_cast<size_t>(m_width) * static_cast<size_t>(m_height) * 3);
    std::vector<unsigned char> flipped(pixels.size());

    // OpenGL returns pixels bottom-up; PNG files expect the first row to be the
    // top of the image, so the rows are flipped before writing.
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadBuffer(GL_BACK);
    glReadPixels(0, 0, m_width, m_height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());

    const size_t rowBytes = static_cast<size_t>(m_width) * 3;
    for (int y = 0; y < m_height; ++y) {
        const auto src = pixels.begin() + static_cast<std::ptrdiff_t>(y) * static_cast<std::ptrdiff_t>(rowBytes);
        const auto dst = flipped.begin() +
                         static_cast<std::ptrdiff_t>(m_height - 1 - y) *
                         static_cast<std::ptrdiff_t>(rowBytes);
        std::copy(src, src + static_cast<std::ptrdiff_t>(rowBytes), dst);
    }

    const auto screenshotDirectory = AppPaths::userData() / "screenshots";
    std::error_code ec;
    std::filesystem::create_directories(screenshotDirectory, ec);
    if (ec) return false;

    const auto now = std::chrono::system_clock::now();
    const std::time_t nowTime = std::chrono::system_clock::to_time_t(now);
    const std::tm tm = localTime(nowTime);

    std::ostringstream name;
    name << "QuantumAtom_" << std::put_time(&tm, "%Y%m%d_%H%M%S") << ".png";
    const auto path = (screenshotDirectory / name.str()).string();
    if (!stbi_write_png(path.c_str(), m_width, m_height, 3, flipped.data(), static_cast<int>(rowBytes))) return false;
    m_lastScreenshotPath = path;
    m_screenshotSavedAt = glfwGetTime();
    return true;
}
