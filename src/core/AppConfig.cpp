#include "core/AppConfig.h"
#include "core/AppPaths.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>

namespace {
    std::string trim(std::string_view input) {
        auto begin = input.begin();
        auto end = input.end();
        while (begin != end && std::isspace(static_cast<unsigned char>(*begin))) ++begin;
        while (begin != end && std::isspace(static_cast<unsigned char>(*(end - 1)))) --end;
        return std::string(begin, end);
    }

    template <typename T>
    T parseNumber(const std::unordered_map<std::string, std::string> &values,
                  std::string_view key,
                  T fallback) {
        const auto it = values.find(std::string(key));
        if (it == values.end()) return fallback;

        T result{};
        const std::string &raw = it->second;
        const auto *begin = raw.data();
        const auto *end = raw.data() + raw.size();
        if constexpr (std::is_floating_point_v<T>) {
            // std::from_chars for floating point is still uneven across some
            // Windows compiler/STL combinations, so streams are the safer path.
            std::istringstream stream(raw);
            stream >> result;
            return stream ? result : fallback;
        } else {
            auto [ptr, ec] = std::from_chars(begin, end, result);
            return ec == std::errc{} ? result : fallback;
        }
    }

    bool parseBool(const std::unordered_map<std::string, std::string> &values,
                   std::string_view key,
                   bool fallback) {
        const auto it = values.find(std::string(key));
        if (it == values.end()) return fallback;

        std::string value = it->second;
        std::ranges::transform(value, value.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });

        if (value == "1" || value == "true" || value == "yes" || value == "on") return true;
        if (value == "0" || value == "false" || value == "no" || value == "off") return false;
        return fallback;
    }

    std::unordered_map<std::string, std::string> readIni(const std::filesystem::path &path) {
        std::unordered_map<std::string, std::string> values;
        std::ifstream file(path);
        if (!file) return values;

        // Minimal INI format: key=value pairs, with # or ; comments. Sections
        // are intentionally not supported because the config is small and flat.
        std::string line;
        while (std::getline(file, line)) {
            const auto comment = line.find_first_of("#;");
            if (comment != std::string::npos) line.erase(comment);

            const auto equals = line.find('=');
            if (equals == std::string::npos) continue;

            std::string key = trim(std::string_view(line).substr(0, equals));
            std::string value = trim(std::string_view(line).substr(equals + 1));
            if (!key.empty()) values[key] = value;
        }

        return values;
    }

    AppConfig fromIni(const std::filesystem::path &path) {
        AppConfig config;

        const auto values = readIni(path);
        // Older versions overwrote this file with session tweaks. Only load
        // explicitly marked startup defaults; legacy snapshots start fresh.
        if (parseNumber(values, "configVersion", 0) != 1) return config;
        // Clamp every user-editable value at the boundary. A bad config file
        // should never create an invalid quantum state or an enormous GPU load.
        config.windowWidth = std::clamp(parseNumber(values, "windowWidth", config.windowWidth), 800, 7680);
        config.windowHeight = std::clamp(parseNumber(values, "windowHeight", config.windowHeight), 600, 4320);
        config.pointCount = std::clamp(parseNumber(values, "pointCount", config.pointCount),
                                       kMinimumPointCount, kMaximumPointCount);
        // Older files with an explicit count retain their fixed point budget.
        config.automaticPointCount = parseBool(values, "automaticPointCount", !values.contains("pointCount"));
        config.pointSize = std::clamp(parseNumber(values, "pointSize", config.pointSize),
                                      kMinimumPointSize, kMaximumPointSize);
        config.colorIntensity = std::clamp(parseNumber(values, "colorIntensity", config.colorIntensity),
                                           0.1f, 10.0f);
        config.animationSpeed = std::clamp(parseNumber(values, "animationSpeed", config.animationSpeed),
                                           0.0f, 4.0f);
        config.clipPlane = std::clamp(parseNumber(values, "clipPlane", config.clipPlane), -600.0f, 600.0f);
        config.clipEnabled = parseBool(values, "clipEnabled", config.clipEnabled);
        config.clipMode = static_cast<ClipMode>(std::clamp(parseNumber(values, "clipMode", 2), 0, 2));
        config.vsync = parseBool(values, "vsync", config.vsync);

        const int mode = parseNumber(values, "renderMode", 0);
        constexpr int legacyDensityVolume = 6;
        if (mode == static_cast<int>(RenderMode::DensitySlice) || mode == legacyDensityVolume) {
            config.renderMode = RenderMode::DensitySlice;
        }
        return config;
    }
}

AppConfig AppConfig::loadDefaultLocations() {
    const auto userData = AppPaths::userData();
    if (!userData.empty()) {
        const auto userConfig = userData / "QuantumAtom.ini";
        if (std::filesystem::exists(userConfig)) return fromIni(userConfig);
    }
    const auto resources = AppPaths::runtimeResources();
    if (!resources.empty()) {
        const auto bundledConfig = resources / "config" / "QuantumAtom.ini";
        if (std::filesystem::exists(bundledConfig)) return fromIni(bundledConfig);
    }

    // The same executable is used from the build tree, an installed directory,
    // and GitHub release archives. Check the common relative config locations.
    const std::array<std::filesystem::path, 4> candidates = {
        "config/QuantumAtom.ini",
        "../config/QuantumAtom.ini",
        "../../config/QuantumAtom.ini",
        "QuantumAtom.ini"
    };

    for (const auto &candidate: candidates) {
        if (std::filesystem::exists(candidate)) {
            return fromIni(candidate);
        }
    }

    return {};
}
