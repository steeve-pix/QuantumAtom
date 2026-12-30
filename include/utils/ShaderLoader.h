#pragma once

#include "utils/OpenGLLoader.h"
#include <string_view>

namespace ShaderLoader {
    // Load, compile, link, and return a complete vertex+fragment shader program.
    GLuint createProgramFromFiles(std::string_view vertexPath, std::string_view fragmentPath);
}
