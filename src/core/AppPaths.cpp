#include "core/AppPaths.h"

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <cstdlib>
#include <limits.h>
#include <mach-o/dyld.h>
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

std::filesystem::path AppPaths::runtimeResources() {
#ifdef __APPLE__
    const CFBundleRef bundle = CFBundleGetMainBundle();
    if (bundle && CFBundleGetIdentifier(bundle)) {
        const CFURLRef url = CFBundleCopyResourcesDirectoryURL(bundle);
        if (url) {
            UInt8 path[PATH_MAX];
            const bool found = CFURLGetFileSystemRepresentation(url, true, path, sizeof(path));
            CFRelease(url);
            if (found) return reinterpret_cast<const char *>(path);
        }
    }
    char executable[PATH_MAX];
    uint32_t size = sizeof(executable);
    if (_NSGetExecutablePath(executable, &size) == 0)
        return std::filesystem::canonical(executable).parent_path();
#elif defined(_WIN32)
    wchar_t executable[32768];
    const DWORD size = GetModuleFileNameW(nullptr, executable, 32768);
    if (size && size < 32768) return std::filesystem::path(executable).parent_path();
#elif defined(__linux__)
    std::error_code error;
    return std::filesystem::read_symlink("/proc/self/exe", error).parent_path();
#endif
    return {};
}

std::filesystem::path AppPaths::userData() {
#ifdef __APPLE__
    if (const char *home = std::getenv("HOME"); home && *home) {
        return std::filesystem::path(home) / "Library" / "Application Support" / "QuantumAtom";
    }
#endif
    return {};
}
