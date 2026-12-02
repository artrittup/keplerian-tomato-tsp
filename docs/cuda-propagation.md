# Phase 8D CUDA orbital propagation

The standalone CUDA target propagates requested orbital states on an Ada `sm_89` GPU. It accepts a fixed orbit table and a batch of `(orbitIndex, epochDays)` requests. The result at each input index contains a status and two three-component inertial vectors. For a transfer trace, the generator emits the source at departure and the destination at departure plus flight duration, exactly as the ESA-compatible CPU solver does. The CPU optimizer and its strict validator continue to use their scalar PyKEP paths. [CUDA batch design](orbital-batch.md) · [CPU solver conventions](orbital-transfer-design.md)

## Equations and implementation

Each orbit stores `(a, e, i, Ω, ω, M₀)` and the absolute MJD2000 reference epoch `t₀`. ESA's sixth field is mean anomaly in radians at `Problem::startTime`. The kernel uses lunar `μ = 4.9048695 × 10¹² m³/s²`, with the following time and anomaly relations:

```text
dt = (epochDays − t₀) × 86400
n  = sqrt(μ/a³)
M  = M₀ + n dt
E − e sin(E) = M modulo 2π
```

The Kepler equation is monotone for `0 ≤ e < 1` because its derivative is `1 − e cos(E) > 0`. Reduce the mean to the principal interval and use odd symmetry to bracket the positive root in `[|M|, π]`. Newton steps outside the bracket become bisections. The solve stops when the update or bracket reaches binary64 resolution, with at most 96 iterations. For high eccentricity near periapsis it evaluates the residual as `(1 − e) E + e (E − sin E) − M`, using a short series for `E − sin E` near zero. The derivative uses the cancellation-resistant identity `D = (1 − e) + 2e sin²(E/2)`. [Kepler equation and frame convention](https://ssd.jpl.nasa.gov/planets/approx_pos.html#formulae)

```text
b/a = sqrt((1 − e)(1 + e))
rPQ = (a[(1 − e) − 2 sin²(E/2)], a(b/a) sin(E), 0)
vPQ = sqrt(μ/a) / D × (−sin(E), (b/a) cos(E), 0)
```

These are the position in meters and its time derivative in m/s in the orbital plane. The first two columns of the active rotation `Rz(Ω) Rx(i) Rz(ω)` rotate both vectors into the shared Moon-centered inertial frame. The orbit-setup kernel computes those columns, mean motion, and scale factors once. PyKEP v2.6 uses its elements path for `e > 0.001` and `i > 0.001` and Lagrange propagation of a reference Cartesian state elsewhere. The GPU consistently uses the elliptic element equations, including circular and equatorial cases where the specified rotations remain well-defined. Phase 8D checks numerical equivalence to both PyKEP paths. The device implementation uses the mathematical equations independently. The CPU reference tool links to the existing PyKEP v2.6 package from ESA's Advanced Concepts Team under its upstream licensing terms. [Pinned PyKEP propagation](https://github.com/esa/pykep/blob/23060c3574fcccc178c1db86705c7c3eff2b83e7/src/planet/keplerian.cpp) · [PyKEP license](https://github.com/esa/pykep/blob/23060c3574fcccc178c1db86705c7c3eff2b83e7/LICENSE.txt) · [CUDA math](../cuda/propagation/PropagationMath.cuh)

## Batch behavior and costs

`CudaPropagator` owns one stream on the current device. It uploads the table once and keeps device query and result buffers, pinned host staging buffers, and timing events for a fixed maximum batch size. Each thread propagates one query and writes its own slot. Duplicates are processed independently. Work is `O(N + B I)` for initial preparation of `N` orbits and a batch of `B` queries needing at most `I = 96` root iterations. A subsequent batch costs `O(B I)` with `O(N + Bmax)` persistent space. Query and state payloads are 16 and 56 bytes respectively in the tested x64 build. The CUDA target uses C++17, FP64 math, and `--fmad=false`. [CUDA implementation](../cuda/propagation/CudaPropagator.cu)

Per-state `InvalidInput` covers bad indices, nonfinite elements or input epochs, and elements outside the elliptic domain. `NoConvergence` means the bounded solve exhausted its iterations. `NonFinite` covers computed overflow or nonfinite arithmetic. Failed slots contain zero vectors and keep their status. CUDA runtime or launch failures surface as host exceptions. The analytic CUDA test covers circular and rotated states, backward propagation, a very high-eccentricity periapsis, duplicates, partial and empty batches, invalid and overflow inputs, and a forced exhausted iteration budget.

## Numerical method and workload

The UCRT64 reference executable preconstructs PyKEP planets and directly calls `planet::keplerian::eph`. It exports an ignored `KTTSP_EPHEMERIS_V1` text workload with classic-locale, 17-digit binary64 round trips and explicit fields. The standalone MSVC/CUDA executable reads those fields in a separate process. The file includes 40 fixture endpoints, 392 easy-grid states (49 orbits at eight epochs), 77 difficult states, and 162,730 endpoints from the orbital-query trace. The trace sample takes every 64th transfer in original order, then all final 48 records for the independent validation segment. The difficult cases include both sides of PyKEP's eccentricity and inclination switch, backward and forward times up to 200 days from the reference epoch, retrograde and equatorial orbits, and eccentricity up to 0.999 near periapsis. [Trace provenance](cpu-benchmarking.md#exact-orbital-query-trace) · [Reference generator](../benchmarks/phase8d/PropagationReference.cpp)

The componentwise comparison gates are `max(1e-4 m, 1e-11 × scale)` for position and `max(1e-6 m/s, 1e-11 × scale)` for velocity, with `scale` the larger absolute component. These are the existing CPU reference gates. The absolute floors handle components close to zero, and the relative term controls error on large components. The benchmark reports state-vector absolute error `||gpu − ref||₂` and relative error `||gpu − ref||₂ / ||ref||₂`, with nearest-rank percentiles and the worst absolute row by group. The norms are diagnostics. Comparison gates do not alter ESA feasibility rules. [Prior numeric qualification](orbital-transfer-design.md)

## Numerical results

All **163,239 states** passed with zero status or tolerance mismatches. The 81,365 sampled transfers covered all 49 tomatoes and epochs from 0.023242072239611382 to 200 days. The sample included 18,816 matrix queries, 62,500 scheduler discovery queries, one scheduler validation query, and all 48 final validation queries. The trace SHA-256 is `11a9acc916fbd29f51dbdec6fd68f6e9cc99b84edeede704223b789d90afb8a4`. Two reference generation runs both produced endpoint workload SHA-256 `8a0f05e836778375d8cfa731b3b4446bb2a7897892b675e59bd2faaf95f4ec66`.

| Workload | Quantity | Absolute p50 | Absolute p95 | Absolute p99 | Absolute max | Relative p50 | Relative p95 | Relative p99 | Relative max |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Fixtures | Position (m) | 4.17e-9 | 2.68e-8 | 4.04e-8 | 4.04e-8 | 3.27e-16 | 1.78e-15 | 2.69e-15 | 2.69e-15 |
| Fixtures | Velocity (m/s) | 1.17e-13 | 1.18e-12 | 1.66e-12 | 1.66e-12 | 2.05e-16 | 1.85e-15 | 2.72e-15 | 2.72e-15 |
| Easy grid | Position (m) | 7.28e-9 | 1.29e-6 | 8.21e-6 | 1.36e-5 | 5.31e-16 | 1.31e-13 | 1.19e-12 | 3.62e-12 |
| Easy grid | Velocity (m/s) | 3.65e-13 | 8.30e-11 | 1.36e-9 | 4.14e-9 | 5.81e-16 | 1.31e-13 | 1.19e-12 | 3.62e-12 |
| Difficult | Position (m) | 3.73e-9 | 9.66e-6 | 1.32e-5 | 1.32e-5 | 4.17e-16 | 9.73e-13 | 1.32e-12 | 1.32e-12 |
| Difficult | Velocity (m/s) | 5.22e-13 | 8.41e-10 | 1.55e-9 | 1.55e-9 | 9.30e-16 | 9.65e-13 | 1.32e-12 | 1.32e-12 |
| Trace | Position (m) | 3.52e-7 | 3.99e-6 | 1.24e-5 | 2.58e-5 | 2.76e-14 | 4.39e-13 | 3.32e-12 | 6.88e-12 |
| Trace | Velocity (m/s) | 1.65e-11 | 4.10e-10 | 3.79e-9 | 7.86e-9 | 2.76e-14 | 4.39e-13 | 3.32e-12 | 6.88e-12 |

The worst absolute position difference was `2.58451014e-5 m` for tomato 16 at epoch `199.62894784196209`. Its negative inclination takes the reference Lagrange branch. The worst absolute velocity difference was `7.86083986e-9 m/s` for tomato 18 at epoch `197.41212231445311`. Its eccentricity is below the reference switch. These cases exercise a different arithmetic path from the GPU and stay inside the prior gates.

## Reproduce

First activate the existing UCRT64/PyKEP x64 environment and build the reference executable in that Release configuration. From the repository root, run:

```powershell
$cpuBuild = 'build/transfer-x64'
$trace = 'build/phase7c/profile-tree.kttspq'
New-Item -ItemType Directory -Force build/phase8d | Out-Null
cmake --build $cpuBuild --target orbital_propagation_reference
$reference = "./$cpuBuild/orbital-propagation/orbital_propagation_reference.exe"
& $reference generate data/easy.kttsp tests/fixtures/transfer-reference.txt $trace build/phase8d/endpoints.txt 64
Get-FileHash $trace, build/phase8d/endpoints.txt
```

Use the pinned MSVC x64 developer prompt and CUDA PATH from the smoke-test guide. With `NINJA`, `CL_DIR`, `CUDA_PATH`, and `NVCC_HOST_DIR` set as in that guide, run the standalone build from the repository root. The workload argument registers the numerical comparison in CTest. [UCRT64/PyKEP build](../README.md#windows-x64-build-with-transfersolver) · [MSVC/NVCC setup](cuda-smoke-test.md#configure-and-test-in-a-separate-shell)

```bat
cmake -S cuda/propagation -B build/phase8d/cuda -G Ninja ^
    "-DCMAKE_MAKE_PROGRAM:FILEPATH=%NINJA%" ^
    "-DCMAKE_CXX_COMPILER:FILEPATH=%CL_DIR%\cl.exe" ^
    "-DCMAKE_CUDA_COMPILER:FILEPATH=%CUDA_PATH%\bin\nvcc.exe" ^
    "-DCMAKE_CUDA_HOST_COMPILER:FILEPATH=%NVCC_HOST_DIR%\cl.exe" ^
    "-DKTTSP_PROPAGATION_WORKLOAD:FILEPATH=%CD%/build/phase8d/endpoints.txt" ^
    -DCMAKE_CUDA_FLAGS=--use-local-env -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build/phase8d/cuda
ctest --test-dir build/phase8d/cuda --output-on-failure -V
```

With the UCRT64 runtime and toolkit runtime directories on the measuring shell's PATH, alternate CPU-first and GPU-first for five pairs. Each process reads the same workload, prepares its own orbit table, warms each batch size once, then times the entire trace sample in original order. Sizes 256, 4,096, and 65,536 cover 636, 40, and 3 chunks respectively, including the final partial chunk. Run on AC power and check status at run boundaries. Capture output to compare medians and ranges.

```powershell
$gpu = './build/phase8d/cuda/cuda_propagation_benchmark.exe'
$workload = 'build/phase8d/endpoints.txt'
foreach ($i in 1..5) {
    $modes = if ($i % 2) { 'cpu','gpu' } else { 'gpu','cpu' }
    foreach ($mode in $modes) {
        if ($mode -eq 'cpu') { & $reference benchmark $workload }
        else { & $gpu $workload --benchmark }
        if ($LASTEXITCODE -ne 0) { throw "Propagation benchmark failed for $mode" }
    }
}
```

CPU timing is the serial prepared PyKEP ephemeris loop plus result stores. GPU wall time includes host staging, H2D and D2H, kernel, synchronization, and CUDA event instrumentation. CUDA events measure the three stream intervals separately. Cold context and orbit setup are measured separately. Both timed paths exclude file parsing and reference generation. The CPU and GPU summary lines report batch capacity, number of states, and summed milliseconds across all chunks. The GPU line adds H2D, kernel, and D2H milliseconds before the simple output checksum. Divide the matching CPU pass time by the GPU wall time for propagation speedup including transfers. [CUDA timing guidance](https://docs.nvidia.com/cuda/archive/13.3.1/cuda-c-best-practices-guide/index.html)

## Performance results

Release builds used UCRT64 GCC 16.1.0 with PyKEP v2.6 for the CPU and CUDA 13.3 Update 1 (NVCC 13.3.73) with MSVC 19.50.35740 for the RTX 4050 Laptop GPU. The GPU ran under driver 610.60. AC was online at both boundaries of each run. GPU snapshots taken after the runs showed 54–55 °C and 210–2,370 MHz. The snapshots describe conditions at those boundaries. Times below are medians over five alternating pairs, summed over all 162,730 trace endpoints per run. Throughput is in millions of states per second.

| Batch capacity | CPU ms | GPU H2D ms | GPU kernel ms | GPU D2H ms | GPU wall ms (range) | CPU / GPU throughput | CPU / GPU wall speedup |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 256 | 24.523 | 3.585 | 24.500 | 14.652 | 49.474 (48.001–51.692) | 6.64 / 3.29 | 0.50× |
| 4,096 | 24.386 | 0.473 | 2.308 | 1.544 | 5.337 (5.185–6.526) | 6.67 / 30.49 | 4.57× |
| 65,536 | 24.042 | 0.234 | 0.887 | 0.795 | 2.679 (2.667–2.761) | 6.77 / 60.74 | 8.97× |

At capacity 65,536, the three chunks averaged about 0.89 ms GPU wall time per chunk, including the shorter last chunk. The kernel-only comparison was 27.10× at that size. GPU initialization had a median of 58.62 ms (55.80–73.60 ms) versus 0.056 ms (0.052–0.061 ms) for the CPU orbit table. The 256-state chunks spent more on repeated launches, synchronization, and transfers. A future Lambert kernel can reuse the propagated states on the device to avoid the readback measured here.

The standalone CUDA tests passed **2/2**. The existing PyKEP-enabled CPU suite passed **120/120**, and the dependency-free suite passed **17/17** each in MinGW and MSVC x64. Separate strict CPU validation recomputed all 48 legs of the baseline fixture and confirmed 177.19440349732923 mission days with five exceptions. [Baseline](cpu-baseline.md)

## Scope of the numerical evidence

The comparison qualifies elliptic endpoint states across the tested regimes. Extreme finite epochs can lose phase precision during anomaly reduction, and very large or small semi-major axes can overflow intermediate products. The tested tolerances apply to the documented workload. Lambert-stage parity, threshold sensitivity, and pipeline-level speedup require separate measurements. [Next CUDA stages](cuda-development-plan.md#milestones-and-gates)
