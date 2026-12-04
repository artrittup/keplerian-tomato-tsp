# OpenGL setup and mission viewer plan

The Phase 9A application draws a colored cube in an OpenGL 3.3 core window. It is a separate C++17 target behind `KTTSP_ENABLE_OPENGL_VISUALIZATION`, which defaults to `OFF`. The target has no optimizer, PyKEP, or CUDA dependency. An OpenGL-capable driver and an interactive graphics session are required to run its window test.

This guide retains the initial graphics setup and smoke test. For the current mission exporter, playback, and Dear ImGui viewer, use the demo and interface guides. [End-to-end demo](project-demo.md) · [Current mission interface](opengl-interface.md)

## Dependencies and toolchains

| Component | Decision |
| --- | --- |
| OpenGL | Request a desktop 3.3 core context and use GLSL 330. On Windows the installed display driver supplies the rendering implementation through WGL. |
| GLFW 3.5.1 | Build the pinned source locally as a static library. It handles window creation, the WGL context, input, buffer swaps and pixel-size queries. Retain its zlib/libpng license notice when redistributing. |
| GLAD 2.0.8 | Generate only the OpenGL 3.3 core C loader with no extensions. GLFW resolves the entry points. Python is used only to generate the source. The generated files retain their SPDX notices and the Khronos header notice. |
| GLM | Header-only math library suitable for camera matrices, transforms and quaternions in the mission viewer. The cube uses a small projection directly in GLSL, so Phase 9A does not require GLM. Upstream offers MIT or Modified MIT terms. |
| Dear ImGui | Suitable for the playback controls, timeline scrubber and leg details using its GLFW and OpenGL3 backends. Add it when those controls are needed. The smoke test has no GUI toolkit dependency. Upstream uses MIT. |

[GLFW releases and build options](https://www.glfw.org/download.html) · [GLFW license](https://github.com/glfw/glfw/blob/3.5.1/LICENSE.md) · [GLAD release and license](https://github.com/Dav1dde/glad/blob/v2.0.8/LICENSE) · [GLM](https://github.com/g-truc/glm) · [Dear ImGui](https://github.com/ocornut/imgui)

The exporter uses UCRT64 x64 and pinned PyKEP. The renderer can use UCRT64 or MSVC x64 and consumes the same versioned mission file. Build GLFW with the matching renderer toolchain and keep the build directories separate. [Verified build combinations](project-demo.md#build-in-fresh-directories)

## Reproduce on Windows

Run these PowerShell commands from the project root. Use Python 3.13, CMake 3.16 or newer for the GLFW source build, Ninja and the x64 UCRT64 compiler already installed for the CPU project. Replace the two path placeholders with the actual locations. This setup stores downloaded, generated and compiled files under ignored `build/` directories.

```powershell
$toolchain = 'C:/path/to/ucrt64/bin'
$ninja = 'C:/path/to/ninja.exe'
$env:Path = "$toolchain;$env:Path"
$root = Join-Path $PWD 'build/phase9a'
New-Item -ItemType Directory -Force "$root/deps" | Out-Null

curl.exe -fL 'https://codeload.github.com/glfw/glfw/zip/refs/tags/3.5.1' -o "$root/deps/glfw-3.5.1.zip"
Get-FileHash "$root/deps/glfw-3.5.1.zip" -Algorithm SHA256
Expand-Archive -LiteralPath "$root/deps/glfw-3.5.1.zip" -DestinationPath "$root/deps"

python -m pip --disable-pip-version-check --no-cache-dir install --target "$root/deps/python" glad2==2.0.8 Jinja2==3.1.6 MarkupSafe==3.0.3
$previousPythonPath = $env:PYTHONPATH
$env:PYTHONPATH = "$root/deps/python"
python -m glad --api 'gl:core=3.3' '--extensions=' --reproducible --out-path "$root/deps/glad" c
$env:PYTHONPATH = $previousPythonPath

cmake -S "$root/deps/glfw-3.5.1" -B "$root/obj-glfw-ucrt64" -G Ninja `
    "-DCMAKE_MAKE_PROGRAM=$ninja" "-DCMAKE_C_COMPILER=$toolchain/gcc.exe" `
    -DCMAKE_BUILD_TYPE=Release "-DCMAKE_INSTALL_PREFIX=$root/glfw-ucrt64" `
    -DGLFW_BUILD_DOCS=OFF -DGLFW_BUILD_TESTS=OFF -DGLFW_BUILD_EXAMPLES=OFF `
    -DGLFW_INSTALL=ON -DBUILD_SHARED_LIBS=OFF
cmake --build "$root/obj-glfw-ucrt64"
cmake --install "$root/obj-glfw-ucrt64"

cmake -S . -B "$root/viz-ucrt64" -G Ninja "-DCMAKE_MAKE_PROGRAM=$ninja" `
    "-DCMAKE_C_COMPILER=$toolchain/gcc.exe" "-DCMAKE_CXX_COMPILER=$toolchain/g++.exe" `
    -DCMAKE_BUILD_TYPE=Release -DKTTSP_ENABLE_OPENGL_VISUALIZATION=ON `
    -DKTTSP_ENABLE_TRANSFER_SOLVER=OFF "-Dglfw3_DIR=$root/glfw-ucrt64/lib/cmake/glfw3" `
    "-DKTTSP_GLAD_SOURCE_DIR=$root/deps/glad"
cmake --build "$root/viz-ucrt64" --target kttsp_visualization_smoke
ctest --test-dir "$root/viz-ucrt64" -R opengl_visualization_smoke -V
& "$root/viz-ucrt64/visualization/kttsp_visualization_smoke.exe"
```

The downloaded GLFW source archive had SHA-256 `E9A80355E8A0C59B15AE8576C2C3AEAE792C2B1082EC426DC93BDE70D5017FDA`. For MSVC, run the GLFW and application CMake commands in an x64 Visual Studio Developer PowerShell, specify `cl.exe` for each compiler, and use separate build and install directories and the corresponding `glfw3_DIR`. The generated GLAD sources can be reused because they are compiled independently in each build. Only the UCRT64 executable needs the UCRT64 runtime directory on PATH.

Arrow keys orbit the cube, W/S adjust camera distance, and Esc closes the window. The bounded `--verify` mode reads object and background color and depth from the actual framebuffer, applies a camera change, verifies a resize to a different aspect ratio, and exits. Run CTest on an interactive desktop. On a headless worker, leave visualization disabled or exclude tests labeled `graphics`.

## Measured Windows environment

| Item | Observed |
| --- | --- |
| Build tools | UCRT64 GCC 16.1.0 and MSVC 19.50.35740 with Windows SDK 10.0.26100.0. CMake 4.4.4 and Ninja 1.13.2. |
| Smoke context | OpenGL 3.3.0 core, GLSL 3.30, Intel driver build 32.0.101.7088. Both builds reported the same context and renderer. |
| Higher-version probe | Successfully rendered with a separately requested OpenGL 4.6.0 core context and GLSL 4.60 on the same renderer. |
| Actual rendering device | Vendor `Intel`, renderer `Intel(R) RaptorLake-S Mobile Graphics Controller`. Windows lists this adapter as `Intel(R) UHD Graphics`. |
| Other installed GPU | NVIDIA GeForce RTX 4050 Laptop GPU, NVIDIA driver 610.60 and Windows driver 32.0.16.1060. The smoke-test window selected Intel. NVIDIA-specific OpenGL rendering was not measured. |

`GL_VENDOR`, `GL_RENDERER`, and `GL_VERSION` come from the current rendering context. The presence of the RTX 4050 in `nvidia-smi` identifies CUDA hardware, while the OpenGL strings identify which adapter rendered the window. [Khronos OpenGL registry](https://github.com/KhronosGroup/OpenGL-Registry)

Both graphics builds passed the framebuffer test with a resize from 800×600 to 640×400. The UCRT64 graphics-enabled build passed 18 tests in total. With graphics disabled, all 17 backend-off tests, 126 PyKEP-build tests including both long hybrid replays, and six standalone CUDA tests passed.

## Architecture for rendering the mission

1. **Validate and export.** An optional offline UCRT64/PyKEP tool should reuse `Problem::loadFromFile` and the current schedule format. The ESA instance preserves input order. The `.sol` format stores `N-1` absolute MJD2000 departures, `N-1` flight durations in days, then `N` zero-based tomato IDs. The file reader currently lives in the CLI's `validateFile`. Extract or share that reader when adding the exporter. Run the existing strict `SolutionEvaluator` before producing a versioned scene file with the instance and solution hashes, orbital states, route times, branch metadata and per-leg Delta-V classifications. Use the independently assembled easy fixture for the first integration test.
2. **Moon and tomatoes.** Keep Moon-centered inertial state, epoch arithmetic and propagation in binary64 SI units. Use `Problem::startTime` as the elements' reference epoch, the sixth element as mean anomaly, and the existing lunar gravitational parameter and day conversion. Prepare orbit lines and sample states for all 49 bodies with pinned CPU PyKEP. The renderer should scale positions only at the display boundary and use the same coordinate transform for the Moon, orbit lines, tomato markers and spacecraft. A generated sphere is enough for the Moon in the first viewer.
3. **Recover the winning Lambert branch.** For each of the 48 legs, compute source and destination ephemerides at departure and arrival using the pinned PyKEP setup. Reuse or extract the reviewed CPU candidate selection for both directions and through 20 revolutions. Preserve the original iteration order and first finite strict minimum of the sum of the departure and arrival velocity mismatches. Retain direction, branch slot, and the selected Cartesian endpoint velocities. Check that the recovered raw Delta-V and strict classification agree with `SolutionEvaluator`. The scalar solver currently returns only status and Delta-V. The CPU oracle shows how to audit branch identity. [Scalar solver](../src/TransferSolver.cpp) · [CPU branch audit](../benchmarks/phase8f/CpuOracle.cpp)
4. **Propagate the actual transfer.** Start from the source position and selected Lambert departure velocity. Propagate the two-body initial state for each elapsed sample time with the existing lunar `mu` and a closure-tested implementation, such as pinned PyKEP's Cartesian Lagrangian propagator for well-conditioned cases. Check propagated arrival position and velocity against the destination position and winning Lambert arrival velocity. Use the existing independent high-precision closure method as a reference for difficult geometries. Surface failed or nonfinite closure explicitly before export. Never replace a failed leg with a decorative curve. The drawn polyline is a visualization of verified sample positions, and animation between samples should have a measured interpolation error. [Closure investigation](orbital-transfer-design.md) · [Propagation conventions](cuda-propagation.md)
5. **Playback and controls.** Use a single mission clock for all 49 markers, the spacecraft and the timeline. During a wait the spacecraft marker follows the current tomato. During a transfer it follows the propagated arc. The first tomato is the initial visit with no preceding transfer. Timeline events should show departure, arrival, raw Delta-V and exception use. Use distinguishable colors and labels for normal and exception legs. Add orbit/pan/zoom and playback pause, speed, scrubbing and leg navigation in the renderer.

The first mission-viewer regression should recover the same 48 strict classifications and the five exceptions of `tests/fixtures/cpu-easy-fragment-seed7-earliest.sol`, preserve the **177.19440349732923-day** completion time, and check body and spacecraft positions at every event boundary. The graphics target can load exported data without any SDK or numerical backend at runtime.
