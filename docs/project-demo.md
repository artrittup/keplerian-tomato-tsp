# KTTSP project demonstration

The demo takes ESA's easy instance through directed transfer-evidence construction, fragment assembly, fixed-order scheduling, strict CPU validation, physical scene export, and interactive playback. The solver generates its own visit order from the dataset. The checked-in schedules are used for verification and for the separate alternate-scene example. [CPU baseline](cpu-baseline.md) · [ESA instance and attribution](cpu-baseline.md#reference-and-expected-accounting)

## Build in fresh directories

Use 64-bit Windows and a C++17 Release build. Keep UCRT64/PyKEP and MSVC/CUDA in separate CMake build directories. The optimizer loads the optional CUDA worker through its C ABI. The viewer consumes a scene file built by the exporter.

If Ninja is outside PATH, add `"-DCMAKE_MAKE_PROGRAM:FILEPATH=<path-to-ninja.exe>"` to each configure command.

| Component | Verified setup |
| --- | --- |
| Build | CMake/CTest 4.4.4 and Ninja 1.13.2 |
| Optimizer and exporter | MSYS2 UCRT64 GCC 16.1.0, PyKEP v2.6 C++ core, Boost 1.74.0 Date_Time and Serialization |
| Optional CUDA worker | MSVC x64 19.50.35740, Windows SDK 10.0.26100.0, CUDA Toolkit 13.3 Update 1 with NVCC 13.3.73, RTX 4050 Laptop GPU with driver 610.60 and compute capability 8.9 |
| Standalone viewer | MSVC x64 or UCRT64, OpenGL 3.3 core, GLFW 3.5.1, GLAD 2.0.8, and Dear ImGui 1.92.9b |

**Optimizer and exporter.** Set the dependency locations and define `$ucrtToolchain`, `$boostOptions`, and `$pykepPrefix` using the Windows dependency instructions. Keep UCRT64 `bin` on PATH to run this build. The combination below builds both required executables. [Windows x64 PyKEP and Boost setup](../README.md#windows-x64-build-with-transfersolver)

```powershell
$cpuBuild = 'build/transfer-x64'
cmake -S . -B $cpuBuild @ucrtToolchain @boostOptions `
    "-DCMAKE_PREFIX_PATH:PATH=$pykepPrefix" -DKTTSP_ENABLE_TRANSFER_SOLVER=ON `
    -DKTTSP_ENABLE_ORBIT_EXPORTER=ON -DBUILD_TESTING=ON
cmake --build $cpuBuild
```

**Viewer.** The following uses an x64 Visual Studio Developer PowerShell and the MSVC-built static GLFW package. The three dependency paths can point to any local directories set up using the pinned dependency instructions. Use UCRT64-built GLFW and the matching compilers if building the viewer with UCRT64. [GLFW and GLAD preparation](opengl-setup.md) · [ImGui source archive and checksum](opengl-interface.md#build-and-run)

```powershell
$viewerBuild = 'build/mission-viewer'
$glfw = '<directory-containing-glfw3Config.cmake>'
$glad = '<generated-GLAD-2.0.8-directory>'
$imgui = '<extracted-imgui-1.92.9b-directory>'
cmake -S . -B $viewerBuild -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON `
    -DCMAKE_C_COMPILER=cl.exe -DCMAKE_CXX_COMPILER=cl.exe `
    -DKTTSP_ENABLE_TRANSFER_SOLVER=OFF -DKTTSP_ENABLE_ORBIT_EXPORTER=OFF `
    -DKTTSP_ENABLE_OPENGL_VISUALIZATION=ON "-Dglfw3_DIR:PATH=$glfw" `
    "-DKTTSP_GLAD_SOURCE_DIR:PATH=$glad" "-DKTTSP_IMGUI_SOURCE_DIR:PATH=$imgui"
cmake --build $viewerBuild
```

**Optional CUDA worker.** Build in an initialized x64 MSVC shell with `nvcc` and Ninja available. The current CUDA target builds for `sm_89`. If NVCC reports `Host compiler targets unsupported OS` on the verified minimal Build Tools install, use the documented build-local MSVC layout and pass its `cl.exe` to `CMAKE_CUDA_HOST_COMPILER`. Use the pinned compiler from the same Developer PowerShell. [CUDA compiler setup and host discovery workaround](cuda-smoke-test.md#configure-and-test-in-a-separate-shell)

```powershell
$cpuBuild = 'build/transfer-x64'
$cudaBuild = 'build/cuda-transfer'
cmake --build $cpuBuild --target kttsp_cpu_oracle
$oracle = (Resolve-Path "$cpuBuild/cuda-oracle/kttsp_cpu_oracle.dll").Path
cmake -S cuda/transfer -B $cudaBuild -G Ninja -DCMAKE_BUILD_TYPE=Release `
    -DCMAKE_CUDA_FLAGS=--use-local-env -DBUILD_TESTING=ON "-DKTTSP_TRANSFER_ORACLE:FILEPATH=$oracle"
cmake --build $cudaBuild
```

The explicitly built CPU oracle is used by the standalone CUDA fixture test. For the hybrid demo, add the CUDA runtime DLL directory (`bin/x64` for the verified toolkit) to PATH in the UCRT64 shell. Each package and compiler path belongs in the local shell or CMake cache.

## Run the demonstration

Run the PowerShell script from the repository root. Build directory arguments may be absolute or repository-relative. Every run writes a new directory under `build/project-demo/` with the solution, exported scene, per-step logs, and a printed SHA-256 and launch command. A failed solve, strict validation, or export stops the pipeline. Use `-NoLaunch` to keep generation and playback separate.

```powershell
# CPU is the default.
& ./scripts/Invoke-MissionDemo.ps1 -OptimizerBuild build/transfer-x64 -ViewerBuild build/mission-viewer

# Optional hybrid. CUDA accelerates the adaptive evidence matrix.
& ./scripts/Invoke-MissionDemo.ps1 -Backend hybrid -OptimizerBuild build/transfer-x64 `
    -ViewerBuild build/mission-viewer -CudaWorker build/cuda-transfer/kttsp_cuda_optimizer.dll
```

The demo uses assembly seed 7, scheduling seed 0, and the standard easy-instance budgets. The expected result is **177.19440349732923 days**, **49 visits**, **48 transfers** (43 normal and five exceptional), and **5,204,320 logical evaluations** in the solve. The separate `validate` step independently recomputes all 48 published legs on the CPU. The exporter revalidates and reconstructs the winning physical Lambert trajectories. [Baseline configuration and fixture hash](cpu-baseline.md#reference-and-expected-accounting)

In the window, choose **8 days/s** in the speed menu for a full playback of about 22 seconds. Use **Summary** for the loaded solution, **Departure** or **Arrival** to show an exact maneuver epoch, and **Selected transfer** plus **Object identifiers** to make one trajectory easy to see. Drag within the scene to rotate or pan, use the wheel to zoom, or toggle **Follow spacecraft**. Compact windows expose the same controls in sidebar tabs. [Full controls](opengl-interface.md#controls-and-layout)

The exported `.orbits` file and standalone MSVC viewer can be copied to a separate folder. Playback needs a compatible OpenGL driver and the normal x64 MSVC runtime. PyKEP and CUDA are required only by the upstream stages that use them.

## Alternate scene and automated checks

The alternate schedule is the Phase 6A run using ESA's published visit order and independently generated timings. It finishes in **176.88137704611736 days** with five exceptions. Export it to a new path and use the same viewer.

```powershell
$exporter = './build/transfer-x64/visualization/kttsp_export_orbits.exe'
$viewer = './build/mission-viewer/visualization/kttsp_orbit_viewer.exe'
New-Item -ItemType Directory -Force build/project-demo/alternate | Out-Null
$alternate = 'build/project-demo/alternate/easy.orbits'
$schedule = 'tests/fixtures/esa-easy-fixed-order-seed0-earliest.sol'
& $exporter export-mission data/easy.kttsp $schedule $alternate
& $exporter verify-mission data/easy.kttsp $schedule $alternate
& $viewer $alternate --verify-interface
& $viewer $alternate
```

For CTest, set `KTTSP_MISSION_TEST_SCENE` to the newly exported reference scene. To register the orbit-only graphics test, export a V1 scene with `kttsp_export_orbits export data/easy.kttsp <new-path>` and set `KTTSP_ORBIT_TEST_SCENE` to it. Then run the viewer suite on an interactive desktop. The CUDA worker and oracle settings register the optional long parity replays and standalone combined fixture tests. [CPU/CUDA parity commands](cuda-optimizer.md#build-and-reproduce) · [Standalone CUDA regressions](cuda-transfer.md#reproduction)

```powershell
# $scene is the path printed by the demo and $orbitOnly is the V1 export.
cmake -S . -B $viewerBuild "-DKTTSP_MISSION_TEST_SCENE:FILEPATH=$scene" `
    "-DKTTSP_ORBIT_TEST_SCENE:FILEPATH=$orbitOnly"
ctest --test-dir $viewerBuild --output-on-failure
ctest --test-dir $cpuBuild -LE long --output-on-failure

# Build the optional worker and set $worker to the full DLL path first.
cmake -S . -B $cpuBuild -DKTTSP_ENABLE_CPU_BASELINE_REPLAY=ON "-DKTTSP_CUDA_OPTIMIZER_WORKER:FILEPATH=$worker"
ctest --test-dir $cpuBuild -L long --output-on-failure
ctest --test-dir $cudaBuild --output-on-failure
```

## Final verification

Fresh CPU, CUDA worker and MSVC viewer build directories were configured on Windows x64. The solver runs used the pinned dependency packages and no prior optimizer executable, schedule, trace, or scene as input. The default CPU solve and the adaptive hybrid solve each independently reproduced the tracked fixture byte for byte.

| Verified result | CPU | Hybrid CUDA |
| --- | ---: | ---: |
| Mission duration | 177.19440349732923 d | 177.19440349732923 d |
| Tomato visits | 49 | 49 |
| Strictly validated transfers | 48 | 48 |
| Exceptions used | 5 | 5 |
| Logical evaluations during solve | 5,204,320 | 5,204,320 |
| GPU evaluations during solve | 0 | 1,204,224 |
| CPU reevaluations requested by CUDA | 0 | 213,245 |
| Scheduling cache hits | 419 | 419 |

- Schedule SHA-256 for both exports and the tracked fixture is `68d90c0dcaa7cd9c8aa4253fc44f21feb1b0a4ea407f6462364f40013060233c`.
- The two V2 scenes are byte-identical. Their file SHA-256 in the verified build is `7c8c553905593aec75ccdb9e6ec49b25b22148cae0c6f7bff0f15d97a4a79af3`.
- Each scene passed direct reconstruction and playback checks. The reference scene's maximum endpoint closure was **0.534 μm** and the maximum sampled in-flight playback difference was **1.218 mm**. The alternate reached **1.221 mm** for the same playback comparison.
- Both generated missions played through final arrival at eight mission days per second. The Intel OpenGL 3.3 viewer reached 100% with 49 visits and five exceptions, and closed cleanly. It ran from a separate directory with only the viewer and scene data on a Windows-only PATH. Its loaded modules included the standard MSVC runtime and OpenGL. The viewer did not load PyKEP or CUDA. The desktop still had both toolchains installed.
- Live checks covered the summary, reverse timeline seek, exceptional transfer filter and inspection, labels, camera rotation, and spacecraft follow. Graphics regressions also exercised exact-arrival seeking, restart, pan and zoom, aspect-ratio changes, and the compact layout. The alternate passed both graphics verification modes, and its final frame displayed the alternate's own completion day.
- The demo script resolved the project paths and launched the viewer successfully when invoked from a different working directory. The default launch mode returned exit code 0 after closing the window.
- The fresh PyKEP build passed **127 regular tests and three long replays**. The MSVC graphics build with PyKEP disabled passed **22 tests**. The standalone CUDA smoke, propagation, Lambert and combined suites passed **six tests**.
- The viewer rejected missing scene files, unsupported versions, truncated transfers, nonfinite orbital samples, trailing data and out-of-range launch days. The validator and exporter rejected missing, malformed, structurally invalid and physically infeasible schedules. Invalid schedules produced no scene. The offline physical check detected a deliberate finite change to an interior transfer sample.

This was a correctness run. The hybrid mode dispatches the adaptive evidence matrix while the dependent scheduler remains on the CPU. Phase 8H's paired measurements did not establish a reliable full-optimizer speedup. [Phase 8H measurements](cuda-optimizer-performance.md#ac-benchmark-results)

## Presentation media

Use a fresh output path with each `--capture` invocation. In the commands below, `$scene` is the generated V2 file printed by the demo.

```powershell
$media = 'build/project-demo/media'
New-Item -ItemType Directory -Force $media | Out-Null
& $viewer $scene --day 0.10 --leg 1 --zoom 0.88 --capture "$media/waiting.ppm"
& $viewer $scene --day 96.03 --leg 29 --transfers selected --ids on --zoom 0.70 --capture "$media/in-flight.ppm"
& $viewer $scene --day 1.32 --leg 3 --transfers selected --zoom 0.75 --capture "$media/exceptional.ppm"
& $viewer $scene --day 177.19440349732923 --leg 48 --zoom 0.90 --capture "$media/completed.ppm"
```

The local verification saved 1440 × 900 PNG captures for waiting, normal flight, exceptional flight, completion and alternate completion under `build/phase9f/media/`. The same folder contains `mission-demo.mp4`, a 25.17-second 1440 × 900 H.264 recording at 24 fps. The recording uses the production framebuffer and playback clock from day zero through final arrival. Its build-local capture helper encoded the frames with Windows Media Foundation. [Windows Media Foundation sink writer](https://learn.microsoft.com/en-us/windows/win32/medfound/tutorial--using-the-sink-writer-to-encode-video)

## Remaining limitations

- The scene format checks structure and numeric ranges. It has no integrity checksum or signature. Use the exporter’s `verify-mission` command with the source instance and schedule to detect finite edits to scene values.
- The viewer opens a scene supplied on the command line. The demo script prints a launch command and can open the viewer immediately after a successful export.
- The verified CUDA worker targets NVIDIA `sm_89`. The CPU demo and the OpenGL viewer remain available on systems without that CUDA target.

## Licenses and packaging

Keep generated builds, schedules, scenes, images, and recordings under ignored `build/` or `results/`. Preserve the tracked schedule fixtures and upstream attribution. Before distributing a binary bundle, include the relevant notices and review the PyKEP GPLv3 distribution obligations and NVIDIA runtime redistribution terms. The standalone viewer uses GLFW (zlib/libpng) and Dear ImGui with its embedded ProggyForever font (MIT). The generated GLAD loader identifies its license as `(WTFPL OR CC0-1.0) AND Apache-2.0`. Boost uses the Boost Software License 1.0. [PyKEP and its license](orbital-transfer-design.md#c-backend-options) · [Boost license](https://www.boost.org/LICENSE_1_0.txt) · [Graphics notices](opengl-interface.md#dependencies) · [NVIDIA CUDA EULA](https://docs.nvidia.com/cuda/archive/13.3.1/eula/index.html)

The repository currently has no top-level project license or consolidated third-party notices file. Settle those when preparing a distributable project archive.
