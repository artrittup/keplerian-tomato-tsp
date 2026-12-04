# Spacecraft mission playback

The optional OpenGL 3.3 viewer plays the existing Phase 9C V2 export. Phase 9D adds no scene fields or runtime numerical dependencies. The optimizer, ESA data, reference schedule, and winning Lambert arcs are unchanged. Legacy V1 files still open in the orbit-only viewer. [OpenGL setup](opengl-setup.md) · [Transfer reconstruction and export](opengl-transfers.md)

## Timeline and physical state

The clock represents absolute MJD2000 days from the instance starting epoch through the last validated arrival. Tomato markers and spacecraft state use that same epoch. The timeline looks up the first arrival strictly after the current day. This immediately reconstructs the visited prefix and exceptions used, so forward stepping and backward seeking produce the same state at the same epoch. The lookup costs O(log L) time for L transfers. Reading one spacecraft state needs two adjacent samples and constant interpolation work.

| Epoch | Spacecraft state |
| --- | --- |
| Before the first departure | Docked to the moving first tomato. The first visit is counted at the mission start. |
| Between an arrival and the next departure | Docked to the moving destination. |
| Exact departure through the instant before arrival | In flight on the selected Lambert trajectory. An exceptional leg is charged on departure. |
| Exact arrival with a positive following wait | The destination becomes current. The spacecraft uses the destination's position and orbital velocity. |
| Arrival and next departure at the same epoch | The arrival counts as a visit and the new leg's departure state takes effect immediately. |
| Final arrival | Mission complete. The clock pauses at that exact epoch with the spacecraft docked to the final tomato. |

The timeline uses the exported position and physical velocity on either side of each sampled interval for cubic Hermite interpolation. Velocity is the analytic derivative of the same cubic, in m/s. In flight the sample index advances with total elapsed seconds across the transfer, including all complete revolutions. While docked the spacecraft uses the same periodic ephemeris as the tomato marker.

Positions join within the Phase 9B marker tolerance plus the measured Phase 9C arrival residual. There is no blend across a maneuver. Launch switches to the Lambert departure velocity and docking switches to the destination orbital velocity. These instantaneous velocity differences represent the two impulsive burns. At an exact shared arrival/departure epoch the position join is still checked and the next launch velocity applies. Coordinates remain binary64 in the Moon-centered inertial frame until display conversion.

The white-and-cyan diamond marks the spacecraft. Current tomato markers are bright cyan-white, visited markers cyan, and unvisited markers subdued gray-blue. An active arc is brightened when its visibility filter includes it. The status panel shows phase, active leg or docked tomato, source and destination where applicable, visit counts, used exceptions and percentage of mission time elapsed. The mission percentage measures time and the visit counter measures route progress.

## Controls

The Phase 9E graphical interface provides the same playback controls plus mission panels, filters and camera presets. [Mission interface setup and controls](opengl-interface.md)

| Control | Action |
| --- | --- |
| Space | Play or pause |
| Home | Restart the mission clock at its starting epoch |
| + / − | Double or halve the playback rate |
| Bottom timeline | Click or drag to seek and pause |
| G, then a number and Enter | Seek to an exact MJD2000 day. Escape closes the entry field. |
| Left / Right | Select the previous or next leg and pause at its departure |
| D / A | Jump to selected departure or arrival |
| F | Toggle follow camera |
| Left drag / right drag / wheel | Orbit, pan, and zoom in either camera mode |
| R | Reset the camera offsets |
| 1 / 2 / 3 | Show all transfers, exceptions only, or the selected transfer |
| Esc | Close the viewer |

Seeking clamps to the mission range. The follow camera adds the spacecraft position to the manual camera target, so rotation, zoom and pan still work. Arrival is an instant in the clock state. During continuous playback a frame may step across it, and the visit count still advances. Use **A** to inspect that exact instant.

## Numerical verification

The exporter verifies the serialized winning branch and then compares playback with direct pinned CPU PyKEP propagation from the original Cartesian launch state. It checks each sample interval at fractions 0.2113, 0.5 and 0.7887. These cover the midpoint, where interpolation position error typically peaks, and points near the extrema of the leading velocity error. It also compares docked states with direct tomato ephemerides at wait midpoints and arrivals. The in-flight playback gates are **0.05 m** and **0.0001 m/s**. The position limit is below the previously qualified 0.1 m physical arrival gate and far below one display pixel at this scale. The velocity limit retains the qualified arrival velocity gate. Docked checks use the Phase 9B **1 mm** position limit and the same velocity limit. These are verification thresholds for the tested scenes. ESA feasibility is still determined by the unchanged strict evaluator.

| Playback measurement | Reference route | Phase 6A alternate |
| --- | ---: | ---: |
| In-flight comparisons | 265,656 | 256,470 |
| Maximum in-flight position difference | 1.218 mm | 1.221 mm |
| Maximum in-flight velocity difference | 7.931 × 10⁻⁵ m/s | 8.061 × 10⁻⁵ m/s |
| Docked comparisons | 96 | 96 |
| Maximum docked position difference | 0.0585 mm | 0.0581 mm |
| Maximum docked velocity difference | 2.217 × 10⁻⁶ m/s | 2.109 × 10⁻⁶ m/s |
| Largest position join | 0.0585 mm | 0.0587 mm |
| Final arrival | 177.19440349732923 d | 176.88137704611736 d |

Both V2 scenes passed the viewer regression. Synthetic timeline tests also cover exact starts and arrivals, initial and moving waits, adjacent legs with zero wait, impulsive velocity changes, an expired clock step, forward and backward seeks, and a mission with one tomato and zero transfers. The graphics test reads the followed spacecraft marker from the framebuffer, checks capture-time state changes, resizes the window and checks final-arrival and reverse-seek behavior.

## Build, play and verify

Reuse the CMake configurations from the [transfer export instructions](opengl-transfers.md). Use the existing graphics build directory with GLFW and GLAD configured. An exported V2 scene from Phase 9C can be used directly.

```powershell
$cpuBuild = 'build/transfer-x64'
$glBuild = 'build/opengl-ucrt64'
$scene = Join-Path $PWD 'build/phase9c/easy-mission.orbits'
cmake --build $cpuBuild --target kttsp_export_orbits mission_timeline_tests
& (Join-Path $cpuBuild 'visualization/kttsp_export_orbits.exe') verify-mission `
    data/easy.kttsp tests/fixtures/cpu-easy-fragment-seed7-earliest.sol $scene

cmake -S . -B $glBuild "-DKTTSP_MISSION_TEST_SCENE:FILEPATH=$scene"
cmake --build $glBuild --target kttsp_orbit_viewer mission_timeline_tests
ctest --test-dir $glBuild -R 'mission_timeline|opengl_mission_transfers' --output-on-failure
$viewer = Join-Path $glBuild 'visualization/kttsp_orbit_viewer.exe'
& $viewer $scene
```

Capture or benchmark a chosen scene epoch with the same viewer. Screenshots are lossless framebuffer captures. The four-second animated PNG uses 48 rendered frames at 12 frames per second, covering days 0.15–0.83 around the first departure and arrival.

```powershell
New-Item -ItemType Directory -Force build/phase9d | Out-Null
& $viewer $scene --day 0.1 --leg 1 --zoom 0.65 --capture build/phase9d/waiting.ppm
& $viewer $scene --day 96.03 --leg 29 --zoom 0.52 --capture build/phase9d/in-flight.ppm
& $viewer $scene --day 96.03 --leg 29 --transfers selected --zoom 0.52 --capture build/phase9d/in-flight-selected.ppm
& $viewer $scene --day 0.800533250863944 --leg 1 --zoom 0.65 --capture build/phase9d/arrived.ppm
& $viewer $scene --day 177.19440349732923 --leg 48 --capture build/phase9d/complete.ppm
& $viewer $scene --day 96.03 --benchmark 240
```

## Rendering measurements

Three alternating runs per renderer used the full 48-arc scene at 1200×800 on battery power. Measurements include rendering, a device synchronization and buffer swap for 240 frames after a 30-frame warm-up. Vsync is disabled for the benchmark and enabled for interactive playback.

| OpenGL 3.3 renderer | Median frame | p95 frame | Throughput |
| --- | ---: | ---: | ---: |
| Intel RaptorLake-S Mobile Graphics Controller, driver 32.0.101.7088 | 10.509 ms | 14.813 ms | 91 FPS |
| NVIDIA RTX 4050 Laptop GPU, driver 610.60 | 2.483 ms | 4.063 ms | 370 FPS |

Each column takes the median of the three trial summaries. Trial median frame time ranged from 8.374 to 13.924 ms on Intel and 2.155 to 5.893 ms on NVIDIA. The stock viewer used Intel. An ignored test executable with the same renderer and the existing app-level NVIDIA preference verified the RTX 4050, without a driver or system settings change.

All 129 PyKEP-build tests passed, including the two full hybrid replays. The graphics-enabled UCRT64 build passed all 21 tests. The three MSVC OpenGL regressions, the RTX 4050 mission regression, 17 backend-off tests and six standalone CUDA tests also passed.
