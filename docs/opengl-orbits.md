# Moon and tomato orbit viewer

Phase 9B renders the Moon and every orbit from the 49-tomato ESA easy instance. `kttsp_export_orbits` uses the existing `Problem` parser and pinned CPU PyKEP. It writes a scene file for `kttsp_orbit_viewer`, which needs only GLFW, GLAD, and an OpenGL 3.3 core driver. The same scene file works with UCRT64 or MSVC. The exporter and viewer are independently opt-in and add no GPU or graphics requirements to the optimizer. [ESA instance](../data/easy.kttsp) · [OpenGL dependency setup](opengl-setup.md)

## Coordinates and motion

PyKEP samples in the Moon-centered inertial frame. Epochs are absolute MJD2000 days, positions are meters, and velocities are meters per second. The sixth ESA field is mean anomaly at `Problem::startTime`. The exporter uses the qualified lunar parameter `4.9048695e12 m³/s²` and `86,400 s/day`. It samples each orbit at 1,024 evenly spaced times over its own Kepler period, starting at the mission epoch. The file retains zero-based tomato order, the mission display interval from day 0 through day 200, and one full cycle of XYZ positions and velocities for each orbit. [PyKEP-compatible conventions](cuda-propagation.md)

Playback folds elapsed time into each orbit's own period. In each interval it uses cubic Hermite interpolation of the two sampled positions and physical velocity derivatives, including from the last sample back to the first. This gives continuous motion with finite precision and changing angular speed where the orbit requires it. The scene stores double-precision values using classic-locale decimal round trips. The reader checks the format version, bounded counts, sequential IDs, periods, finite samples, and trailing data. The visualizer's state sampling takes O(1) time per tomato. Curve geometry is uploaded once and drawn as closed line loops. Markers and the in-window readout update each frame.

One rendering unit equals **1,000,000 meters** along all three inertial axes. Conversion to float happens only when handing vertices to OpenGL. All paths and the Moon use the same scale. The Moon is a procedural sphere of **1,737.4 km radius** at the origin. Its shading is illustrative. Tomato markers are 10-pixel screen-space symbols, so their size is exaggerated for readability. Their centers are rendered at the interpolated physical positions, with depth testing against the Moon. Orbit colors distinguish distance bands for readability. [NASA lunar mean radius](https://nssdc.gsfc.nasa.gov/planetary/factsheet/moonfact.html)

## Build and run

Start with the existing UCRT64 Release build configured for pinned PyKEP, and the separate graphics build from Phase 9A. Replace the build paths below with the corresponding local directories. Use the existing UCRT64 runtime PATH for the exporter and UCRT64 viewer.

```powershell
$cpuBuild = 'build/transfer-x64'
$glBuild = 'build/opengl-ucrt64'
New-Item -ItemType Directory -Force build/phase9b | Out-Null
$scene = Join-Path $PWD 'build/phase9b/easy.orbits'

cmake -S . -B $cpuBuild -DKTTSP_ENABLE_TRANSFER_SOLVER=ON -DKTTSP_ENABLE_ORBIT_EXPORTER=ON
cmake --build $cpuBuild --target kttsp_export_orbits
$exporter = Join-Path $cpuBuild 'visualization/kttsp_export_orbits.exe'
& $exporter export data/easy.kttsp $scene
& $exporter verify data/easy.kttsp $scene

cmake -S . -B $glBuild -DKTTSP_ENABLE_OPENGL_VISUALIZATION=ON `
    "-DKTTSP_ORBIT_TEST_SCENE:FILEPATH=$scene"
cmake --build $glBuild --target kttsp_orbit_viewer
$viewer = Join-Path $glBuild 'visualization/kttsp_orbit_viewer.exe'
& $viewer $scene
```

Use a fresh output filename for exports and captures. The generated scene is about 5.85 MB. Keep scenes and screenshots under ignored `build/` directories.

| Control | Action |
| --- | --- |
| Left drag | Orbit the camera |
| Right drag | Pan |
| Scroll | Zoom |
| R | Reset the camera |
| Space | Play or pause |
| Home | Return to the mission start epoch |
| + / − | Double or halve playback speed |
| Esc | Close |

The initial speed is 0.025 simulated days per real second. The readout displays the simulation day, tomato count, speed and playback status. At the deadline playback pauses at the final epoch. The orbit-only file remains supported. Phase 9C adds a versioned mission export and static spacecraft transfer arcs. [Mission transfers and controls](opengl-transfers.md)

## Verification and captures

The exporter reopens the scene and compares every stored position and velocity with direct pinned PyKEP ephemerides. All **50,176** states matched their direct results exactly. The playback test compared **50,568** positions, covering each interval midpoint, the period seam, and representative mission epochs through day 200. The largest position error was **5.98584 × 10⁻⁵ m** before converting to display floats, below the **1 mm** regression gate. That gate applies to the documented ESA easy playback checks and does not change any trajectory or ESA feasibility rule.

The graphics regression checks the Moon's depth, all 49 loaded orbit loops, actual framebuffer changes during playback and camera movement, time and camera resets, and resizing from 1200×800 to 840×680 with a changed aspect ratio. It drives the same camera and playback methods that the interactive controls use. Both UCRT64 and MSVC passed, reading the same export. The existing PyKEP build passed 127 tests including both full hybrid replays and the export regression. The backend-off build passed 17 tests. Six standalone CUDA tests passed.

```powershell
ctest --test-dir $cpuBuild -R orbit_scene_reference --output-on-failure
ctest --test-dir $glBuild -R opengl_orbit_viewer --output-on-failure
& $viewer $scene --capture build/phase9b/esa-easy-overview.ppm --day 42.125
& $viewer $scene --capture build/phase9b/esa-easy-inner-orbits.ppm --day 87.625 --zoom 0.57
& $viewer $scene --day 42.125 --benchmark 240
```

Capture writes lossless RGB framebuffer pixels in portable PPM from the rendered window. The review screenshots were encoded to PNG from those pixels. The overview shows all orbit loops. The closer view shows the Moon and the inner paths with the outer paths cropped by the camera.

## Measured rendering performance

Three alternating pairs ran on AC power at 1200×800. Each trial warmed up for 30 frames, then timed 240 frames with vsync disabled, including CPU sampling, drawing, `glFinish` and buffer swap. Normal playback enables vsync. These timings describe the benchmark workload and do not measure monitor refresh rate.

| OpenGL 3.3 renderer | Median frame | p95 frame | Throughput |
| --- | ---: | ---: | ---: |
| Intel RaptorLake-S Mobile Graphics Controller, driver 32.0.101.7088 | 2.539 ms | 4.143 ms | 347 FPS |
| NVIDIA GeForce RTX 4050 Laptop GPU, driver 610.60 | 0.500 ms | 0.819 ms | 1,821 FPS |

Each column reports the median of the three trials. Median frame time ranged from 2.490 to 2.662 ms on Intel and 0.483 to 0.522 ms on NVIDIA. The standard Windows executable selected Intel. A temporary executable built from the same sources with NVIDIA's `NvOptimusEnablement` preference selected the RTX 4050 and passed the same viewer regression. The preference is absent from project sources. This comparison left Windows GPU settings and drivers as they were. [NVIDIA Optimus application preference](https://developer.download.nvidia.com/devzone/devcenter/gamegraphics/files/OptimusRenderingPolicies.pdf)
