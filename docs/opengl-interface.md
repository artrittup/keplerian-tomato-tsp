# KTTSP mission viewer

The optional Dear ImGui interface adds mission status, timeline controls, transfer inspection and scene controls around the OpenGL 3.3 viewport. The exporter and viewer use the existing V2 scene format. Mission totals and transfer metadata come from the loaded scene, so the same application opens solutions with different visit orders and schedules. [Scene format and strict export](opengl-transfers.md) · [Playback model and numerical verification](opengl-playback.md)

## Dependencies

| Component | Verified version | License or platform |
| --- | --- | --- |
| OpenGL and GLSL | 3.3 core and 3.30 | Graphics driver |
| GLFW | 3.5.1 | [zlib/libpng](https://github.com/glfw/glfw/blob/3.5.1/LICENSE.md) |
| GLAD | 2.0.8, generated OpenGL 3.3 core C loader | [GLAD licenses](https://github.com/Dav1dde/glad/tree/v2.0.8/LICENSE) |
| Dear ImGui | 1.92.9b, core and the upstream GLFW and OpenGL 3 backends | [MIT](https://github.com/ocornut/imgui/blob/v1.92.9b/LICENSE.txt) |
| Embedded ProggyForever font | Subset supplied by Dear ImGui 1.92.9b | [MIT](https://github.com/ocornut/proggyforever) |

The verified Windows Release toolchains use UCRT64 GCC 16.1.0 or MSVC 19.50.35740 with Windows SDK 10.0.26100.0, plus CMake 4.4.4 and Ninja 1.13.2. Build GLFW with the same compiler as the viewer. ImGui is built from a pinned local source directory, with no install step, and no font or texture downloads at runtime. Retain the upstream license notices when distributing a viewer binary. Without the ImGui source directory the graphics build uses the Phase 9D HUD. The viewer build can leave both the transfer solver and exporter disabled. [Base OpenGL setup](opengl-setup.md)

## Build and run

Run from the repository root in PowerShell. First configure the GLFW/GLAD graphics build using the base setup. Set `$glBuild` to that build directory and `$cpuBuild` to the separate UCRT64 build configured with `KTTSP_ENABLE_ORBIT_EXPORTER=ON`. The latter uses the pinned PyKEP solver to validate and export either schedule.

```powershell
$root = Join-Path $PWD 'build/mission-interface'
$glBuild = 'build/phase9a/viz-ucrt64'
$cpuBuild = 'build/transfer-x64'
New-Item -ItemType Directory -Force $root | Out-Null
$archive = Join-Path $root 'imgui-1.92.9b.zip'
curl.exe --fail --location 'https://codeload.github.com/ocornut/imgui/zip/refs/tags/v1.92.9b' --output $archive
if ($LASTEXITCODE -or (Get-FileHash $archive -Algorithm SHA256).Hash -ne
    'E1C46D676C2BCB7CED847BA27F50553E33A19DB97B3CADAEC7F8BE64449139F8') {
    throw 'Dear ImGui archive checksum mismatch'
}
Expand-Archive -LiteralPath $archive -DestinationPath $root -Force

$scene = Join-Path $root 'reference.orbits'
$alternate = Join-Path $root 'alternate.orbits'
cmake --build $cpuBuild --target kttsp_export_orbits
$export = Join-Path $cpuBuild 'visualization/kttsp_export_orbits.exe'
& $export export-mission data/easy.kttsp tests/fixtures/cpu-easy-fragment-seed7-earliest.sol $scene
& $export export-mission data/easy.kttsp tests/fixtures/esa-easy-fixed-order-seed0-earliest.sol $alternate

$imgui = Join-Path $root 'imgui-1.92.9b'
cmake -S . -B $glBuild -DKTTSP_ENABLE_OPENGL_VISUALIZATION=ON -DKTTSP_ENABLE_TRANSFER_SOLVER=OFF `
    -DKTTSP_ENABLE_ORBIT_EXPORTER=OFF "-DKTTSP_IMGUI_SOURCE_DIR:PATH=$imgui" `
    "-DKTTSP_MISSION_TEST_SCENE:FILEPATH=$scene"
cmake --build $glBuild --target kttsp_orbit_viewer kttsp_visualization_smoke mission_timeline_tests
ctest --test-dir $glBuild -R 'mission_timeline|opengl_' --output-on-failure
$viewer = Join-Path $glBuild 'visualization/kttsp_orbit_viewer.exe'
& $viewer $scene
& $viewer $alternate --verify-interface
```

For an MSVC build, use the same exported scene and ImGui source with the MSVC graphics build directory in x64 Developer PowerShell. The UCRT64 viewer needs its existing runtime directory on PATH. The graphics tests need an interactive desktop.

## Controls and layout

At widths of 1,220 logical pixels or more, the status and summary tabs are on the left, transfer inspection and scene controls on the right, and the timeline below. At narrower widths, **Status**, **Leg**, **View** and **Route** share one scrollable rail so the viewport stays usable. The minimum window size is 820 × 560 logical pixels.

| Action | Graphical control | Shortcut |
| --- | --- | --- |
| Play or pause | **Play** / **Pause** | Space |
| Return to the mission start | **Restart** | Home |
| Change speed in days per second | Playback speed menu | + / − |
| Seek and pause | Timeline slider or **Exact day** field and Enter | G focuses exact-day entry |
| Choose a leg to inspect | Transfer inspection menu | |
| Step between legs in the current filter | **Previous** / **Next** | Left / Right |
| Seek the selected leg's exact epochs | **Departure** / **Arrival** | D / A |
| Show or hide geometry | **Tomato orbits**, **Transfer trajectories**, and the all/normal/exceptional/selected filter | 1 / 4 / 2 / 3 select the corresponding filter |
| Toggle markers and labels | **Visit status colors** and **Object identifiers** | |
| Orbit, pan or zoom | Left drag, right drag or mouse wheel inside the viewport | |
| Change camera view | **Follow spacecraft**, **Reset camera** and the Overview, Polar and Equatorial presets | F / R |

Esc closes the viewer when a widget does not own keyboard input. In the exact-day field, Esc cancels the edit. The timestep and day entry use binary64, and seeking is clamped to the validated scene range. The UI captures widget input while the viewport handles camera motion. ImGui uses GLFW window coordinates for layout and scales its OpenGL viewport to framebuffer pixels. UI preferences are kept in memory.

## Drawing and physical accuracy

The GUI and scene renderer use the same `Playback` clock and `MissionTimeline`. The renderer reuses the uploaded orbital strips and highlights the active transfer if its filter permits. Green traces are normal transfers, orange traces are exceptions, and subdued blue lines are the tomato orbits. The spacecraft is a cyan diamond. Visit status changes the tomato marker color. Labels are projected from sampled coordinates, clipped to the viewport and culled when the Moon occludes the object or another label overlaps.

The Moon radius, orbit geometry, trajectories and interpolation retain their established physical scale. Tomato dots, transfer endpoints and spacecraft markers are deliberately enlarged in screen pixels to remain visible. The mission percentage measures elapsed time. Visited and remaining counts track the actual route. An exceptional leg uses its exception when it departs.

## Capture and benchmark

```powershell
& $viewer $scene --day 0.10 --leg 1 --zoom 0.88 --capture "$root/waiting.ppm"
& $viewer $scene --day 96.03 --leg 29 --transfers selected --zoom 0.63 --ids on --capture "$root/in-flight.ppm"
& $viewer $scene --day 177.19440349732923 --leg 48 --zoom 0.90 --capture "$root/completed.ppm"
& $viewer $scene --day 96.03 --benchmark 240
```

Screenshots capture the OpenGL framebuffer with the GUI composited over the scene. The benchmark records 240 uncapped frames after 30 warm-up frames and includes input polling, timeline advancement, 3D and GUI rendering, GPU synchronization and buffer swap. It excludes parsing and context initialization. Interactive operation uses vsync. Keep the window visible and use the reported OpenGL renderer when comparing trials.

Three alternating trials per GPU used the reference mission with all 48 transfers, the GUI at 1440 × 900, and battery power. Each reported cell is the median of the three trial summaries.

| OpenGL 3.3 renderer | Median frame | p95 frame | Throughput | Range of trial medians |
| --- | ---: | ---: | ---: | ---: |
| Intel RaptorLake-S Mobile Graphics Controller, 32.0.101.7088 | 15.581 ms | 20.912 ms | 62.3 FPS | 7.764–15.597 ms |
| NVIDIA GeForce RTX 4050 Laptop GPU, 610.60 | 5.967 ms | 7.042 ms | 199.2 FPS | 5.646–6.015 ms |

The standard viewer selected Intel. The NVIDIA measurements used a local rebuild with the same GUI and the application-level `NvOptimusEnablement` symbol. Drivers and Windows graphics settings were unchanged. The frame rates describe this laptop, scene, resolution and power state. [NVIDIA adapter selection](opengl-orbits.md)

## Validation

| Scene | Duration | Normal and exceptional legs | Multi-revolution legs | Maximum sampled in-flight position error |
| --- | ---: | ---: | ---: | ---: |
| Independent CPU solution | 177.19440349732923 d | 43 and 5 | 32 | 1.218 mm |
| Phase 6A alternate schedule | 176.88137704611736 d | 43 and 5 | 30 | 1.221 mm |

Strict export and physical playback checks passed for both scenes. The interface regression renders both wide and compact layouts, checks OpenGL errors, and operates the real Follow, Arrival, timeline and Restart widgets. The separate scene regression verifies the orbit geometry, trajectory filters, selected transfer color, camera controls, reverse seek and exact completion. The flat text scene format and the interpolation tolerances are unchanged.

The Windows checks passed 129/129 PyKEP-enabled tests including both hybrid optimizer replays, 17/17 dependency-free tests, 6/6 standalone CUDA tests, 22/22 UCRT64 visualization-build tests, and 4/4 MSVC graphics tests. A fresh graphics build without ImGui also passed the mission rendering regression. The reference interface regression ran on both the Intel and NVIDIA adapters.

Reference captures are available in the local ignored `build/phase9e/screenshots/` directory as `waiting.png`, `in-flight.png` and `completed.png`. The scene picker remains command-line based. At very wide fields of view, the labels intentionally omit overlapping objects, and the sidebar may need scrolling in compact mode.
