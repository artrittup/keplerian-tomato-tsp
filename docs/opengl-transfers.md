# Visualizing the validated spacecraft transfers

Phase 9C adds static spacecraft transfer arcs to the existing OpenGL scene. The CPU exporter reads the same schedule format as the optimizer CLI and runs `SolutionEvaluator` under the **strict** policy before reconstructing any trajectory. The OpenGL 3.3 viewer loads the exported data independently of PyKEP and CUDA. The tomato markers still follow the Phase 9B ephemeris playback. [Orbit viewer architecture](opengl-orbits.md)

## Branch selection and propagation

The scalar solver and the detailed exporter share the same Lambert candidate-selection code. For each leg, pinned PyKEP propagates the source tomato to the absolute departure epoch and the destination to the absolute arrival epoch. Both Lambert directions are tried in their existing order, with the existing 20-revolution cap and increasing branch-slot index. Each candidate cost is

```text
Δv = ‖Lambert departure velocity − source tomato velocity‖
   + ‖Lambert arrival velocity − destination tomato velocity‖
```

The first finite minimum wins, using a strict less-than comparison. The exported cost, the summed endpoint burn magnitudes, and the authoritative strict evaluator cost must agree exactly. The branch detail includes PyKEP's direction flag and zero-based slot. Slot 0 has zero revolutions. Slots `2n−1` and `2n` are the left and right branches for `n` revolutions. [Shared solver](../src/TransferSolver.cpp) · [PyKEP Lambert branch layout](https://github.com/esa/pykep/blob/v2.6/src/lambert_problem.cpp)

The launch state starts at that source position with the winning Lambert velocity. Every sample propagates from the same launch state with pinned PyKEP's Cartesian two-body Lagrangian routine. It uses the existing lunar `μ = 4.9048695 × 10¹² m³/s²` and `86,400 s/day`. Reusing the initial state avoids accumulated step-by-step integration error. The endpoint check compares the propagated arrival position to the destination tomato position and its velocity to the Lambert arrival velocity. The velocity difference relative to the tomato itself is the arrival burn. The departure position matches the source exactly by construction. No endpoint is snapped to a tomato. [PyKEP Lagrangian propagation](https://github.com/esa/pykep/blob/v2.6/include/keplerian_toolbox/core_functions/propagate_lagrangian.hpp) · [Prior closure gates and difficult cases](orbital-transfer-design.md)

## Sampling and numerical checks

The sampling interval is chosen from the conic's periapsis. With `h = r × v` and eccentricity magnitude `e`, the two-body periapsis is `‖h‖²/(μ(1+e))`. The exporter uses 99% of this radius when bounding acceleration by `μ/r²`. For a sample interval `Δt`, linear interpolation has an error bounded in the two-body model by the maximum acceleration times `Δt²/8`. The target chord error is **100 m**. The exporter also directly propagates and checks the temporal midpoint of every interval. It bounds angle steps by **0.25 radians** using `‖h‖/r²`, measures signed angular increments around the actual orbital-plane normal, and checks that the observed complete revolutions match the winning branch. Samples include elapsed time zero and the exact flight duration in seconds. The leg header stores departure and arrival as the original binary64 MJD2000 values. Repeated traversals of the same conic can overlap on screen, and their distinct elapsed sample times remain available for Phase 9D.

The arrival limits are **0.1 m** for position and **0.0001 m/s** for velocity, reusing the established CPU closure gates. The exporter fails on a reconstruction error, failed closure, nonfinite result, or exceeded sample capacity. These checks apply to the visualization export and preserve ESA feasibility. Phase 9B's 1 mm marker interpolation gate also checks agreement between the rendered tomato marker and the transfer endpoint, allowing the measured physical arrival residual at the destination. The transferable workload is bounded at 65,537 samples per leg and one million per scene.

| Reference mission measurement | Observed |
| --- | ---: |
| Completion epoch, MJD2000 days | 177.19440349732923 |
| Normal / exceptional transfers | 43 / 5 |
| Multi-revolution winners | 32 of 48 |
| Maximum complete revolutions on one leg | 7 |
| Trajectory samples | 88,600 |
| Maximum arrival position closure error | 5.33414 × 10⁻⁷ m |
| Maximum arrival velocity closure error | 5.07200 × 10⁻¹¹ m/s |
| Maximum tomato-marker-to-arc endpoint error, before display conversion | 5.85243 × 10⁻⁵ m |
| Maximum observed midpoint chord error | 98.00676 m |

The Phase 6A schedule `tests/fixtures/esa-easy-fixed-order-seed0-earliest.sol` also exported, verified, and rendered. It uses a different visit order and timing, finishes at 176.88137704611736 days, and has 30 multi-revolution winners. The exporter takes the supplied dataset and solution. It has no special-case route initialization.

## Portable scene format

`KTTSP_ORBIT_SCENE_V2` keeps the V1 header fields and the same 49 orbit records, with classic-locale decimal round trips. The viewer still reads V1 files. The V2 suffix is:

```text
MISSION normal_limit_mps exception_limit_mps exception_budget
visit_id_0 visit_id_1 ... visit_id_N_minus_1
LEG source destination departure_day arrival_day flight_days wait_days delta_v_mps
    exceptional clockwise branch_slot closure_m closure_mps max_midpoint_chord_m sample_count
    x_m y_m z_m vx_mps vy_mps vz_mps  [one row per sample]
```

The leg metadata occupies one line in the file and repeats for all `N−1` legs, with its sample rows immediately after it. Booleans are stored as 0 or 1. Tomato IDs are zero-based and leg numbers in the viewer are one-based. Waiting is departure minus the preceding arrival, or minus the mission start on the first leg. Sample times are implicit as evenly spaced elapsed seconds from zero to `flight_days × 86400`. The reader checks visit order, chronology, classification against the stored strict limits, the exception budget and bounded sample counts.

## Controls and reproduction

Keys **1**, **2**, and **3** show all transfers, exceptional transfers, or the selected transfer. **Left/Right** browse legs, restricted to exceptional legs in the exception-only view. **D/A** pause the tomatoes at the selected departure or arrival epoch. The panel shows source, destination, departure, arrival, duration, Delta-V and classification. Normal arcs are green, exceptional arcs orange, and tomato orbits subdued blue. In the individual view, white and class-colored dots mark the two endpoints when visible. These are static endpoint markers.

Use the pinned PyKEP UCRT64 and separate graphics builds from the setup guides. Below, the graphics build directory already has GLFW and GLAD configured. The output file path must be fresh.

```powershell
$cpuBuild = 'build/transfer-x64'
$glBuild = 'build/opengl-ucrt64'
New-Item -ItemType Directory -Force build/phase9c | Out-Null
$solution = 'tests/fixtures/cpu-easy-fragment-seed7-earliest.sol'
$scene = Join-Path $PWD 'build/phase9c/easy-mission.orbits'

cmake -S . -B $cpuBuild -DKTTSP_ENABLE_TRANSFER_SOLVER=ON -DKTTSP_ENABLE_ORBIT_EXPORTER=ON
cmake --build $cpuBuild --target kttsp_export_orbits
$exporter = Join-Path $cpuBuild 'visualization/kttsp_export_orbits.exe'
& $exporter export-mission data/easy.kttsp $solution $scene
& $exporter verify-mission data/easy.kttsp $solution $scene
ctest --test-dir $cpuBuild -R mission_scene_reference --output-on-failure

cmake -S . -B $glBuild -DKTTSP_ENABLE_OPENGL_VISUALIZATION=ON "-DKTTSP_MISSION_TEST_SCENE:FILEPATH=$scene"
cmake --build $glBuild --target kttsp_orbit_viewer
ctest --test-dir $glBuild -R opengl_mission_transfers --output-on-failure
$viewer = Join-Path $glBuild 'visualization/kttsp_orbit_viewer.exe'
& $viewer $scene
```

The captured views use these commands. PPM is a lossless dump of the real OpenGL framebuffer. The review screenshots use PNG encoding of the same pixels.

```powershell
& $viewer $scene --capture build/phase9c/mission-all.ppm --day 42.125
& $viewer $scene --capture build/phase9c/mission-normal.ppm --transfers selected --leg 29 --day 95.062878901015637 --zoom 0.44
& $viewer $scene --capture build/phase9c/mission-exception.ppm --transfers selected --leg 15 --day 42.60681795265242 --zoom 0.83
```

The reference regression checked all closure gates, branch counts, exact serialization round trips, repeat export hashes, invalid schedules and corrupted classifications. The UCRT64 graphics configuration passed all 20 tests. MSVC passed the three graphics tests. The mission framebuffer checks also passed on both Intel integrated graphics and the RTX 4050, using a temporary NVIDIA-preference build for the latter. The 128 PyKEP-build tests included both long optimizer/CUDA trace replays. All 17 backend-off and six standalone CUDA tests passed.

Phase 9D plays these same V2 scenes on the verified mission timeline. [Playback controls and numerical checks](opengl-playback.md)
