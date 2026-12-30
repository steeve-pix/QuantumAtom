# QuantumAtom

![Build](https://github.com/steeve-pix/Atom/actions/workflows/build.yml/badge.svg)

Real-time C++23 and OpenGL visualizer for hydrogen-like atomic orbitals.

QuantumAtom renders analytical hydrogen-like wavefunctions as interactive 3D probability clouds. It is built for fast educational exploration: choose quantum numbers, watch the cloud regenerate in the background, switch rendering modes, clip into the orbital, and export screenshots.

## Features

- Hydrogen-like orbital visualization up to `n = 10`.
- Responsive high-`n` generation with background workers, preview clouds, progressive refinement, and cache reuse.
- OpenGL point-cloud renderer with shader-side clipping and Inferno coloring.
- Density points and smooth 2D slices.
- Orbital and display controls, a hydrogen equation reference, and direct PNG export.
- Orbital presets from `1s` through high angular-momentum `n=10` states.
- PNG screenshot export using `stb_image_write`.
- Runtime configuration through `config/QuantumAtom.ini`.
- CMake install rules, CPack packages, and GitHub Actions builds for Windows, Linux, and macOS.

## Quick Start

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
```

On macOS, open `build/QuantumAtom.app` in Finder, or run:

```bash
open build/QuantumAtom.app
```

On Linux, run:

```bash
./build/QuantumAtom
```

On Windows, the executable is usually:

```powershell
.\build\QuantumAtom.exe
```

The macOS app includes its shaders, default configuration, and equation artwork in the bundle. On Linux and Windows, distribute the `shaders/`, `config/`, and `assets/` directories alongside the executable.

## Controls

| Input | Action |
| --- | --- |
| Left mouse drag | Pause playback and rotate the orbital |
| Right mouse drag | Pan camera |
| Shift + left mouse drag | Pan camera |
| Mouse wheel | Zoom |
| Up / Down | Change `n` |
| `C` | Toggle clipping |
| `S` | Save PNG screenshot |
| `R` or Space | Reset the app to launch state |
| ImGui tabs | Edit quantum numbers, rendering, camera, export, and info settings |

## UI Overview

The top bar switches between **Density points** and **Density slice**. The sidebar contains the orbital and display controls.

| Tab | Purpose |
| --- | --- |
| Orbitals | Browse density previews or edit `n`, `l`, and `m` |
| Display | Adjust the basis, color, point cloud, camera, and diagnostics |

**Equations** opens a scrollable reference beneath the orbital with the wavefunction, probability distributions, hydrogen energy, and node counts. **Save PNG** captures the workspace.

Select **Density slice** in the top bar to view the selected orbital's probability density on a plane through the nucleus. The Inferno scale is normalized to each orbital so its lobes and nodes are visible across quantum states.

Both views offer **Complex |ψ|²** and **Real**. The real basis uses cosine for positive `m` and sine for negative `m`. **Inferno** shows probability density in either basis. **±ψ sign** selects the real basis and uses amber for positive amplitudes and blue for negative amplitudes.

Slices use an upright plane through the polar axis so the shapes can be compared across `m`. Real orbitals where `|m| = l > 0` use an equatorial cut to show all of their azimuthal lobes.

Color adapts to each orbital and the active slice basis. **Color intensity** is a manual multiplier on top of that automatic scale, with `1.00x` as the default.

**Display → Rotation** starts paused. Play turns the orbital about X, then Y, then Z at 24, 0, and 36 degrees per second by default. Negative rates reverse direction. The gallery follows the same pose. **Reset pose** stops playback and restores the initial orientation without changing the rates. In Density slice, drag horizontally to roll and vertically to tilt the orbital through the fixed plane. In Density points, drag to turn the cloud and its axes together.

**Automatic point count** starts at 10,000 for 1s and adds samples for larger shells and finer nodal structure. Turn it off in **Display** to set a fixed count.

In **Density points**, the axes extend from the nucleus in red (X), green (Y), and blue (Z). Toggle them with **Show XYZ axes** in **Display**.

## Physics Model

QuantumAtom visualizes a single-electron hydrogen-like orbital:

```text
psi_nlm(r, theta, phi) = R_nl(r) Y_l^m(theta, phi)
rho(r, theta, phi) = |psi_nlm(r, theta, phi)|^2
```

The radial component uses associated Laguerre polynomials. The angular component uses normalized associated Legendre polynomials for the spherical harmonic probability.

For rendering, QuantumAtom samples `rho * r^2` on a radial/theta density grid, then samples `phi` uniformly. This avoids the worst stalls of raw rejection sampling and keeps high-`n` orbitals usable.

This is an educational visualization of analytical orbitals, not a many-electron chemistry solver.

## Build Requirements

- CMake 3.24 or newer
- C++23 compiler
- OpenGL 3.3 capable GPU/driver
- Git, if CMake needs to fetch dependencies
- Ninja is recommended but not required

### Linux

Ubuntu runners and common desktop installs need X11/OpenGL development packages:

```bash
sudo apt-get update
sudo apt-get install -y ninja-build pkg-config xorg-dev libglu1-mesa-dev
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

When GLFW is fetched by CMake on Linux, QuantumAtom builds GLFW's X11 backend and disables Wayland in that fallback path. This keeps CI and clean Ubuntu builds from requiring `wayland-scanner`.

### Windows Release Packages

Windows Release builds made with MSVC statically link the Visual C++ runtime by default (`QUANTUMATOM_STATIC_MSVC_RUNTIME=ON`). This avoids missing `VCRUNTIME140.dll`, `VCRUNTIME140_1.dll`, or `MSVCP140.dll` errors on computers without Visual Studio. Distribute the CPack `.zip` or the `dist/QuantumAtom` folder with the runtime resources it includes.

### Windows with MSYS2 UCRT

```powershell
$env:PATH = "C:\msys64\ucrt64\bin;$env:PATH"
cmake -S . -B build -G Ninja `
  -DCMAKE_C_COMPILER=C:/msys64/ucrt64/bin/gcc.exe `
  -DCMAKE_CXX_COMPILER=C:/msys64/ucrt64/bin/g++.exe `
  -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

### macOS

```bash
brew install cmake ninja
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
open build/QuantumAtom.app
```

The universal app runs on Apple Silicon and Intel Macs. For the separate Intel executable, configure with `-DCMAKE_OSX_ARCHITECTURES=x86_64 -DQUANTUMATOM_MACOS_BUNDLE=OFF`. Keep `assets/`, `config/`, and `shaders/` alongside the executable. macOS release builds use ad hoc signatures and are not notarized.

## Dependencies

CMake first tries installed packages, including packages provided by a vcpkg toolchain. If they are not available, the project falls back to bundled or fetched dependencies.

| Dependency | Use |
| --- | --- |
| GLFW | Windowing and input |
| GLAD | OpenGL function loading |
| GLM | Vector and matrix math |
| Dear ImGui | Runtime UI |
| stb_image_write | PNG screenshot export |

The tracked `third_party/glad` loader keeps OpenGL setup predictable even without a package manager.

## CMake Options

| Option | Default | Description |
| --- | --- | --- |
| `QUANTUMATOM_MAX_N` | `10` | Maximum principal quantum number |
| `QUANTUMATOM_DEFAULT_POINTS` | `10000` | Startup point-cloud budget |
| `QUANTUMATOM_WITH_DEBUG_SYMBOLS` | `ON` | Emit symbols for optimized builds |
| `QUANTUMATOM_FETCH_DEPS` | `ON` | Fetch missing dependencies |
| `QUANTUMATOM_STATIC_MSVC_RUNTIME` | `ON` | Statically link the Visual C++ runtime for MSVC builds |
| `QUANTUMATOM_STATIC_MINGW_RUNTIME` | `ON` | Statically link MinGW runtime libraries |
| `QUANTUMATOM_WINDOWS_GUI` | `ON` | Build the Windows executable without an attached console window |

Example:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DQUANTUMATOM_MAX_N=10 -DQUANTUMATOM_DEFAULT_POINTS=250000
```

## Install and Package

```bash
cmake --install build --config Release --prefix dist/QuantumAtom
cmake --build build --target package --config Release
```

CPack creates `.zip` and `.tar.gz` packages. On macOS, the package contains `QuantumAtom.app`. On Linux and Windows, it contains the executable and its runtime directories.

## Runtime Configuration

Defaults live in `config/QuantumAtom.ini`. The app reads this file from common build/install locations at startup. Rendering changes made in the UI last for the current session. Edit the file directly to choose different startup defaults.

On macOS, the build copies these defaults into the app bundle. To override them for an installed copy, create `~/Library/Application Support/QuantumAtom/QuantumAtom.ini` with `configVersion=1` and your settings.

Older config files without `configVersion=1` are treated as saved session snapshots and ignored. To set custom startup defaults, use the current config format and keep that marker.

Common fields:

```ini
configVersion=1
pointCount=10000
automaticPointCount=true
pointSize=32.0
clipEnabled=false
clipMode=2
renderMode=0
```

Clip modes:

| Value | Mode |
| --- | --- |
| `0` | Adjustable X plane |
| `1` | Positive X/Y quadrant |
| `2` | Positive X/Y/Z octant |

## Performance Notes

High principal quantum numbers are expensive because the orbital radius and node count grow quickly. QuantumAtom keeps the interface responsive by:

- generating clouds on a background thread;
- limiting density-grid work for high `n`;
- showing a lower-resolution preview before full refinement;
- caching finished `(n, l, m, pointCount, basis)` clouds;
- keeping clipping, Inferno coloring, and render modes on the GPU.

For older integrated GPUs, start around `100000` to `200000` points. Increase the point count after the target orbital is cached. The UI limit is `600000` points.

## Gallery and Screenshots

Select **Save PNG** above the orbital or press `S`. On macOS, screenshots go to `~/Library/Application Support/QuantumAtom/screenshots/`. On Linux and Windows, they go to `screenshots/` in the working directory.

Tracked README media lives in `docs/media/`. The gallery below was captured from the native app in a maximized desktop window.

<img src="docs/media/quantumatom-1s-density.png" alt="1s density point cloud" width="420">

## Repository Layout

```text
include/core/          Engine and runtime configuration
include/math/          Quantum probability calculations
include/utils/         Camera, shared types, shader loading, OpenGL loader include
src/core/              Engine and config implementations
shaders/               GLSL 330 renderer programs
config/                Default runtime settings
samples/               Small educational/sample data files
docs/media/            README and release screenshots
.github/workflows/     CI and packaging workflow
```

The math engine evaluates the radial and polar amplitudes. The cloud worker samples that density to produce a preview and, for larger budgets, a refined cloud. The render thread uploads those results, draws the active density mode, and displays the preset gallery and equation reference.

## Releases

The GitHub Actions workflow builds Release packages for Windows, Linux, and macOS. Pull requests and pushes produce build artifacts. Tags matching `v*` publish a GitHub Release after all four packages build successfully. Choose the universal macOS app, Intel Mac executable, Windows x64 ZIP, or Linux x64 tarball.

## Project Metadata

Suggested GitHub topics:

```text
cpp23, opengl, glfw, imgui, glm, cmake, scientific-visualization,
quantum-mechanics, hydrogen-atom, atomic-orbitals, wavefunction
```

Short description:

```text
Real-time C++23/OpenGL hydrogen-like atomic orbital visualizer.
```

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Useful contributions include performance profiles for high-`n` orbitals, new rendering modes, educational examples, screenshots/GIFs, and clean portability fixes.

## License

QuantumAtom is released under the MIT License. See [LICENSE](LICENSE).
