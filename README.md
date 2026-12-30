# QuantumAtom

[![Build](https://github.com/steeve-pix/QuantumAtom/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/steeve-pix/QuantumAtom/actions/workflows/build.yml) · [Downloads](https://github.com/steeve-pix/QuantumAtom/releases) · [Startup settings](#runtime-configuration) · [Build from source](#build-from-source)

Explore hydrogen-like orbitals through a plane that passes through the nucleus. Rotate the orbital, follow the dark gaps between lobes, and compare states from **1s through n = 10**.

![QuantumAtom showing a tilted 5f density slice in Inferno next to the orbital gallery](docs/media/5f-slice.png)

*5f · n = 5, ℓ = 3, m = 1. The dark ring marks a radial node. The dark lines through the center show where angular nodes intersect the slice.*

## Explore a density slice

1. Select **Density slice** in the top bar. In **Orbitals**, choose **4f** or set **n = 4, ℓ = 3, m = 0**.
2. Open **Display → Rotation** and press **Play**. The orbital turns through a fixed plane. The preview gallery follows the same rotation.
3. Drag horizontally to roll the slice or vertically to tilt the orbital. Dragging pauses playback. **Reset pose** restores the starting angle and keeps your speed settings.

| 4f at the starting angle | The same 4f after 1⅓ seconds |
| --- | --- |
| ![Upright 4f cross-section with six lobes](docs/media/4f-upright.png) | ![4f tilted 32 degrees about X and rolled 48 degrees about Z](docs/media/4f-tilted.png) |

Playback starts paused. The default rates are **X 24°/s, Y 0°/s, Z 36°/s**, applied in that order. Each slider runs from −120°/s to +120°/s. Set a rate to zero to hold that axis still. Switching views preserves the orbital pose.

### Compare magnetic quantum numbers

Select **Complex |ψ|²** and **Inferno**, then hold n and ℓ fixed while changing m. Opposite values of m have the same complex probability density. The upright starting cut passes through the polar axis so you can compare the lobes at each step.

![7h density slice with a ring of outer lobes and a smaller ring inside it](docs/media/7h-slice.png)

*7h · n = 7, ℓ = 5, m = 2. Color intensity adapts to the orbital and stays fixed through rotation. Compare shapes across images, since the same color can represent different absolute densities.*

### See the sign of the wavefunction

Choose **4f+**, reset the pose, and select **±ψ sign** in **Display**. This selects the **Real** basis. Amber shows positive amplitude and blue shows negative amplitude. Open **Equations** to see how the radial and angular factors combine.

![Real 4f orbital showing six alternating amber and blue lobes above the hydrogen equations panel](docs/media/4f-sign.png)

For real orbitals, positive m uses a cosine and negative m uses a sine. When |m| = ℓ > 0, the initial slice passes through the equator to reveal all the azimuthal lobes. **Inferno** shows squared amplitude in either basis.

<details>
<summary><strong>Density points · inspect the 3D cloud</strong></summary>

Switch to **Density points** to see samples from the same probability distribution. The axes rotate with the cloud. X is red, Y is green, and Z is blue. Use **Display → Clipping** to look inside.

![Rotated 4f cloud with red, green and blue axes](docs/media/4f-cloud.png)

This 4f example uses 52,000 automatic points, point size 3, and intensity 1.45×. Automatic sampling starts at 10,000 points for 1s and increases with orbital complexity. Larger clouds show a preview while the background worker finishes sampling.

</details>

## Downloads

Choose a package from [GitHub Releases](https://github.com/steeve-pix/QuantumAtom/releases). Extract the archive before launching.

| Platform | Package suffix | Launch |
| --- | --- | --- |
| macOS 12+ on Apple Silicon or Intel | `macos-universal.zip` | Open `QuantumAtom.app` |
| Intel Mac, standalone executable | `macos-intel-exec.zip` | Run `./QuantumAtom` |
| Windows x64 | `windows-x64.zip` | Open `QuantumAtom.exe` |
| Linux x64 with X11 | `linux-x64.tar.gz` | Run `./QuantumAtom` |

The macOS app contains its resources. For standalone builds, keep `assets/`, `config/`, and `shaders/` alongside the executable. Mac packages use ad hoc signatures and are not notarized.

## Runtime configuration

**Start in Density slice** by setting `renderMode=5`. The shipped default is Density points (`0`). Keep `configVersion=1` so the loader recognizes the file. Changes made in the interface last for the current session.

- **macOS** — create `~/Library/Application Support/QuantumAtom/QuantumAtom.ini`. This file takes precedence over the packaged defaults.
- **Windows and Linux** — edit `config/QuantumAtom.ini` beside the executable.
- **Source builds** — edit [config/QuantumAtom.ini](config/QuantumAtom.ini) and rebuild.

A minimal slice-first configuration looks like this.

```ini
configVersion=1
renderMode=5
colorIntensity=1.0
```

<details>
<summary><strong>All shipped defaults and supported ranges</strong></summary>

```ini
configVersion=1
windowWidth=1280
windowHeight=720
pointCount=10000
automaticPointCount=true
pointSize=32.0
colorIntensity=1.0
animationSpeed=1.0
clipEnabled=false
clipPlane=0.0
clipMode=2
vsync=true
renderMode=0
```

| Setting | Behavior |
| --- | --- |
| `windowWidth`, `windowHeight` | 800–7680 and 600–4320 pixels |
| `vsync` | Synchronize drawing with the display refresh |
| `colorIntensity` | 0.1–10 multiplier on automatic brightness |
| `pointCount`, `automaticPointCount` | 10,000–600,000 points. Set automatic mode explicitly to `true` to scale the count from the configured base. Supplying only a count fixes the budget. |
| `pointSize` | 1.5–32, scaled by perspective |
| `animationSpeed` | 0–4 multiplier for particle drift during playback in complex clouds with nonzero m. XYZ rotation speeds are session controls. |
| `clipEnabled`, `clipMode` | Enable clipping in Density points. Choose `0` for an X plane, `1` for the positive XY quadrant, or `2` for the positive XYZ octant. |
| `clipPlane` | X position from −600 to 600 in mode `0` |

</details>

## Controls and export

| Input | Action |
| --- | --- |
| Left drag | Pause and rotate |
| Right drag or Shift + left drag | Pan in Density points |
| Scroll wheel | Zoom in Density points |
| ↑ / ↓ | Change n |
| `C` | Toggle point cloud clipping |
| `S` or **Save PNG** | Capture the workspace |
| `R` or Space | Restore launch settings and reset the orbital |

PNG files go to `~/Library/Application Support/QuantumAtom/screenshots/` on macOS and `screenshots/` in the working directory on Windows and Linux.

## Physics model

$$
\psi_{n\ell m}(r,\theta,\phi) = R_{n\ell}(r)Y_{\ell}^{m}(\theta,\phi)
\qquad
P(r,\theta,\phi) = |\psi_{n\ell m}(r,\theta,\phi)|^2
$$

The radial factor uses associated Laguerre polynomials. The polar factor uses associated Legendre polynomials. The slice shader samples the rotated coordinates in a cached amplitude texture. The cloud generator samples radius and cos θ with the radial volume factor r². It samples φ uniformly for complex states and weights it by the squared angular factor for real states.

## Build from source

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

### Windows with Visual Studio

Run these commands in a Developer PowerShell with the C++ tools installed.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
.\build\Release\QuantumAtom.exe
```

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

For a universal app, add `-DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"` to the configure command. For the separate Intel executable, configure with `-DCMAKE_OSX_ARCHITECTURES=x86_64 -DQUANTUMATOM_MACOS_BUNDLE=OFF`.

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
| `QUANTUMATOM_MACOS_BUNDLE` | `ON` | Build a macOS app bundle. Switch off for a standalone executable. |
| `QUANTUMATOM_WINDOWS_GUI` | `ON` | Build the Windows executable without an attached console window |

The runtime `pointCount` setting takes precedence over the compiled fallback.

## Install and Package

```bash
cmake --install build --config Release --prefix dist/QuantumAtom
cmake --build build --target package --config Release
```

CPack creates `.zip` and `.tar.gz` packages. By default the macOS package contains `QuantumAtom.app`. On Linux and Windows, it contains the executable and its runtime directories.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Useful contributions include performance profiles for high-`n` orbitals, new rendering modes, educational examples, screenshots/GIFs, and clean portability fixes.

## License

QuantumAtom is released under the MIT License. See [LICENSE](LICENSE).
