#pragma once

#include <filesystem>

namespace AppPaths {
    // Bundle resources or the directory containing the standalone executable.
    std::filesystem::path runtimeResources();
    std::filesystem::path userData();
}
