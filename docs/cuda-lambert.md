# Phase 8E standalone CUDA Lambert solver

The C++17 CUDA target solves independent transfers from Cartesian endpoint states. Each input carries two Moon-centered inertial positions in meters, the two orbital velocities in m/s, and the flight time in seconds. The UCRT64 reference generator obtains the states from pinned PyKEP v2.6 at departure and `departure + flightDays` in MJD2000 and converts the duration by multiplying by 86,400. The standalone MSVC/NVCC executable reads those same inputs to isolate Lambert from propagation. The result at each input index contains the status, finite candidate counts for both directions, winning branch and minimum raw Δv. [CPU transfer conventions](orbital-transfer-design.md) · [Phase 8D propagation](cuda-propagation.md)

## Solver and provenance

For radii `r₁, r₂`, chord `c`, and semiperimeter `s = (r₁ + r₂ + c)/2`, use the signed Izzo parameter `λ = ±√(1 − c/s)` and normalized flight time `T = Δt √(2μ/s³)`, with `μ = 4.9048695 × 10¹² m³/s²`. The angular-momentum orientation uses the sign of the z component of the endpoint cross product. The first direction chooses positive z (counterclockwise), and the second reverses the tangents and λ. Coincident endpoints or a zero normal z component have no usable direction under this convention. [Izzo's formulation](https://arxiv.org/abs/1403.2705) · [Pinned PyKEP solver](https://github.com/esa/pykep/blob/23060c3574fcccc178c1db86705c7c3eff2b83e7/src/lambert_problem.cpp)

Let `u = 1 − x²` and `y = √(1 − λ²u)`. The time-of-flight curve is `((ψ + Mπ)/√|u| − x + λy)/u`, with an elliptic angle for `|x| < 1` and a hyperbolic angle for `x > 1, M = 0`. The kernel evaluates the angle with `atan2` or `asinh` and uses Battin's convergent hypergeometric series near the parabolic point and for small chords where cancellation matters. Keeping `c/s` explicitly stabilizes `y − λx`. The derivative uses Izzo's analytic recurrence.

- Zero revolutions use a decreasing root bracket that includes the hyperbolic side when needed.
- For each positive revolution count up to 20 and no greater than `floor(T/π)`, bracket the unique elliptic minimum by the sign of the time derivative. If the requested `T` is below that minimum, the pair is unavailable, as are all higher revolutions. Otherwise solve on both sides of the minimum. At a double root the two branch identifiers share one value.
- Solve each available branch with a safeguarded Householder step and bisection if a proposed update leaves its bracket. The minimum, root, and series loops are bounded at 64, 72, and 96 iterations respectively. The usual root exit requires a residual within eight binary64 epsilons relative to the scaled time. If the bracket exhausts representable numbers, the endpoint check permits a relative residual up to `2e-12`. These are internal time-root criteria. The PyKEP output comparison retains the existing Phase 3 velocity and Δv gates.
- Reconstruct radial and tangential endpoint velocities with Izzo's equations. Select the smallest finite sum of the two burn norms in the existing order. Each direction owns 41 slots, starting with zero revolutions followed by left then right for each positive revolution count. Slot 41 starts the retrograde direction.

The velocity construction uses `γ = √(μs/2)`, `ρ = (r₁ − r₂)/c` and `σ = √(1 − ρ²)`. For `A = λy − x` and `B = λy + x`, the radial speeds are `γ(A − ρB)/r₁` and `−γ(A + ρB)/r₂`. The tangential speeds use `γσ(y + λx)` divided by the respective radius and applied to the signed tangent unit vectors. This yields `Δv = ||v₁,L − v₁,orbit|| + ||v₂,L − v₂,orbit||` for each candidate.

The device math is an independent implementation of the published equations with bracketed roots. The PyKEP v2.6 source inspection established the direction, order, cap, and reference iteration behavior. The pinned source has an ESA Advanced Concepts Team copyright notice and GPL-2.0-or-later source terms. Its repository includes the GPLv3 license text. The standalone device target carries no PyKEP source or binary. The separate UCRT64 oracle uses the existing PyKEP dependency and retains its upstream licensing. [Upstream source notice](https://github.com/esa/pykep/blob/23060c3574fcccc178c1db86705c7c3eff2b83e7/src/lambert_problem.cpp) · [Upstream license](https://github.com/esa/pykep/blob/23060c3574fcccc178c1db86705c7c3eff2b83e7/LICENSE.txt)

## Batch contract

The GPU evaluates one query per thread and writes results in input order. It allocates a stream, timing events, device buffers, and pinned host staging once per context. The compact path returns summaries. The diagnostic path also writes six velocity components, Δv, and availability per slot. Diagnostics accept at most 1,024 transfers per batch, using about 5.13 MiB of candidate storage each on the device and in pinned host memory. The compact path at capacity 65,536 uses about 8.5 MiB each for input and result buffers combined. Work is `O(B (M+1) I)` for `B` queries, at most `M = 20` revolutions per direction and bounded time/root work `I`. Persistent storage is linear in capacity, with a constant-size branch search per thread. Builds target native `sm_89` and disable contraction with `--fmad=false`. [Batch implementation](../cuda/lambert/CudaLambert.cu)

Nonfinite input fields and nonpositive times return `InvalidInput`. Undefined geometry returns `NoFiniteCandidate`. Range or branch convergence failures return `NumericalFailure`. If some branches succeeded, a provisional best remains visible beside that failure status. The caller must inspect status before using a minimum. Unavailable branches and numerical failures have distinct diagnostic values. CUDA runtime failures raise host errors. No query uses a CPU fallback.

## Numerical qualification

The workload contains 27 fixtures and synthetic cases and 81,365 trace transfers. It includes all 20 prior fixtures and seven added cases for the 20-revolution cap, a three-turn circular solution, a five-second hyperbolic solution, near-parabolic and almost-antipodal geometries, and undefined or coincident geometry. Trace selection takes every 64th record and all 48 final validation records, in order. The comparator checks every branch independently. Velocity components and Δv use `max(1e-6 m/s, 1e-11 × max(|CPU|, |GPU|))`. Classifications use exact existing comparisons under both policies, including the published scorer's existing exception-ceiling tolerance. [Phase 3 numerical gates](orbital-transfer-design.md) · [Trace format and provenance](cpu-benchmarking.md#exact-orbital-query-trace)

| Workload | Queries | Matched finite candidates | Matched multirevolution candidates | Max velocity component error (m/s) | Max candidate Δv error (m/s) | Minimum Δv median / p95 / p99 / max error (m/s) |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| Fixtures | 27 | 272 | 224 | 5.15e-8 | 1.03e-7 | 0 / 1.16e-10 / 1.03e-7 / 1.03e-7 |
| Trace | 81,365 | 2,780,180 | 2,617,450 | 5.65e-10 | 7.55e-10 | 3.91e-14 / 5.40e-13 / 1.82e-12 / 5.11e-10 |

All matched velocities and Δv values passed their gates. All query statuses and winning branches agreed. The cap case returned 41 finite candidates per direction. The largest fixture Δv difference was the 30-second near-collinear case. PyKEP returned about `1.03e-7 m/s` and CUDA returned `5.68e-13 m/s`. The trace produced zero GPU convergence failures and zero classification disagreements.

**Exact branch-list parity is still open.** Eleven trace queries had two extra PyKEP one-revolution slots each. Fifteen were nonfinite, and seven had finite velocities. For those directions, an 80-digit solve on the identical binary64 endpoints found the requested flight times were 7,359 to 44,742 seconds below the elliptic one-revolution minimum. Independent universal-variable propagation of the seven finite PyKEP departure velocities missed their destination by 390,792 to 771,895,743 meters. These slots did not win. The strict branch-list comparator returns code 2 and reports each mismatch for audit. [High-precision audit](../benchmarks/phase8e/audit_branch_minima.py) · [Universal-variable propagation reference](https://ntrs.nasa.gov/api/citations/19670018313/downloads/19670018313.pdf)

The blocker is PyKEP v2.6's unbracketed Halley step in its maximum-revolution calculation. Reconstructing its first step at `x = 0` put all 11 cases outside the elliptic domain `−1 < x < 1`. For example, the first retrograde mismatch in trace record 1,660,480 jumped to `x = 1.13005317`. The subsequent `x > 1` time evaluation takes the hyperbolic expression, which has no revolution term. The CUDA minimum search brackets the elliptic stationary point throughout. The regression compares the same endpoint pair below and above its verified one-revolution minimum. [Pinned Halley and time-of-flight implementation](https://github.com/esa/pykep/blob/23060c3574fcccc178c1db86705c7c3eff2b83e7/src/lambert_problem.cpp)

**One threshold label changed.** For `normal_adjacent_lo`, PyKEP returned `99.999999999999801 m/s` and CUDA returned `100.00000000000026 m/s`. That crosses the 100 m/s ceiling under both policies. The 600 m/s and published exception-ceiling fixtures agreed. The comparison prints both labels and retains the exact comparisons. Authoritative future feasibility checks need a policy for CPU confirmation near these boundaries.

## Reproduce

Use the existing UCRT64 x64 Release build and its PyKEP runtime PATH. From the repository root:

```powershell
$cpuBuild = 'build/transfer-x64'
$trace = 'build/phase7c/profile-tree.kttspq'
New-Item -ItemType Directory -Force build/phase8e | Out-Null
cmake --build $cpuBuild --target lambert_reference
$reference = "./$cpuBuild/lambert/lambert_reference.exe"
& $reference generate data/easy.kttsp tests/fixtures/transfer-reference.txt $trace build/phase8e/inputs.txt 64
& $reference reference build/phase8e/inputs.txt build/phase8e/reference.txt
```

The cross-process files use classic-locale round-trip decimal encoding. The oracle stores every populated candidate slot. The full reference text is about 374 MiB and belongs under an ignored build directory. Use the separate MSVC and CUDA shell from the propagation guide. Substitute `cuda/lambert` and `build/phase8e/cuda` for the source and build directories. The same generator, compiler paths, and `--use-local-env` flag apply. [CPU dependency setup](../README.md#windows-x64-build-with-transfersolver) · [Standalone CMake example](cuda-propagation.md#reproduce)

| Generated file | SHA-256 |
| --- | --- |
| `inputs.txt` | `f3d398fbda8f0fe6dcc28aac9e5bd1edddf87b4cc389c9f733f8c84cadc420d6` |
| `reference.txt` | `a5dabfcd26d19c50dac3df3444bad2b877a31868accde5f8884261dd59c21b33` |

```powershell
cmake --build build/phase8e/cuda
ctest --test-dir build/phase8e/cuda --output-on-failure
$gpu = './build/phase8e/cuda/cuda_lambert_benchmark.exe'
$inputs = 'build/phase8e/inputs.txt'
& $gpu compare $inputs build/phase8e/reference.txt > build/phase8e/compare.log
$LASTEXITCODE
python benchmarks/phase8e/audit_branch_minima.py $inputs build/phase8e/compare.log
```

The audit uses `mpmath` 1.3.0 from the Phase 3 environment. Setting `KTTSP_LAMBERT_INPUT` and `KTTSP_LAMBERT_REFERENCE` at CMake configure time registers the strict PyKEP comparison in CTest. It exposes the branch-list mismatch described above. The standard standalone test exercises analytic circular solutions, both directions, a case below and above the one-revolution minimum, the cap, invalid inputs, empty batches, and duplicate output.

For timing set both the CUDA runtime and UCRT64 runtime DLL directories on the measuring shell's PATH. Keep the machine on AC power and use the same input file for both executables. Start one fresh process for each capacity and mode. Each process warms with the same first 8,192 trace queries. Rotate capacity order between rounds and alternate CPU-first and GPU-first for five pairs per capacity. An initial same-process sweep changed CPU timings with the measurement order, so the reported runs use this separate-process design.

```powershell
$sizes = @(256, 4096, 65536)
for ($i = 0; $i -lt 5; ++$i) {
    $modes = if ($i % 2) { 'gpu','cpu' } else { 'cpu','gpu' }
    for ($j = 0; $j -lt $sizes.Count; ++$j) {
        $capacity = $sizes[($i+$j)%$sizes.Count]
        foreach ($mode in $modes) {
            if ($mode -eq 'cpu') { & $reference benchmark $inputs $capacity }
            else { & $gpu benchmark $inputs $capacity }
            if ($LASTEXITCODE -ne 0) { throw "Lambert benchmark failed for $mode" }
        }
    }
}
```

Each run replays the same 81,365 original trace transfers. Capacities of 256, 4,096, and 65,536 use 318, 20, and 2 chunks including the final partial chunk. CPU wall time measures serial PyKEP Lambert and minimum selection. GPU H2D, kernel and D2H times use events on the batch stream. GPU wall also includes host staging and synchronization. Setup is separate and includes GPU context and buffer allocation or the CPU results buffer. Both paths exclude parsing, file generation, and endpoint propagation from timed work. The compact GPU timing path computes all feasible branches and returns the same summary format as diagnostics. [CUDA timing reference](https://docs.nvidia.com/cuda/archive/13.3.1/cuda-c-best-practices-guide/index.html)

## Measured performance and tests

The CPU used UCRT64 GCC 16.1.0 Release with pinned PyKEP v2.6. The GPU used CUDA 13.3 Update 1 and MSVC 19.50.35740 on the RTX 4050 Laptop GPU, driver 610.60. Power was online before and after all controlled runs. Post-run GPU snapshots were 51–57 °C and 2,325–2,565 MHz. Times are medians in milliseconds over five runs per mode and capacity. The CPU and GPU wall ranges are shown in parentheses.

| Capacity | CPU wall ms | GPU H2D ms | GPU kernel ms | GPU D2H ms | GPU wall ms | CPU / GPU transfers per second | Wall speedup |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 256 | 486.30 (464.79–490.77) | 6.586 | 1554.578 | 28.829 | 1600.37 (1594.59–1609.38) | 167,315 / 50,842 | 0.30× |
| 4,096 | 489.48 (464.94–522.56) | 1.149 | 253.681 | 1.806 | 258.51 (257.97–259.03) | 166,229 / 314,750 | 1.89× |
| 65,536 | 490.32 (474.61–503.21) | 0.725 | 160.061 | 0.437 | 161.94 (158.53–165.82) | 165,944 / 502,449 | 3.03× |

CPU buffer allocation took 0.008, 0.036, and 0.341 ms respectively. GPU initialization took 526.39, 525.23, and 525.86 ms at the median. At 65,536, the two chunks averaged 80.97 ms of GPU wall time including the shorter tail, and the kernel-only comparison was 3.06×. A full 256-query chunk launches two blocks and leaves most of the GPU idle. The compact benchmark measures Lambert with shared inputs. The CPU performs its extra branch attempts and the GPU reports those branches unavailable.

The default standalone CUDA Lambert test passed **1/1**. The optional strict branch-list comparison reported the 22 diagnosed mismatches. A separate high-precision audit passed all 22. The existing CUDA propagation tests passed **2/2**, the PyKEP-enabled CPU tests passed **120/120**, and the dependency-free builds passed **17/17** each with MinGW and MSVC. The strict CPU validator recomputed all 48 legs and confirmed 177.19440349732923 mission days with five exceptions. [CPU baseline](cpu-baseline.md)

Before relying on combined GPU transfer evaluation, compare propagation plus Lambert together on the ordered trace and recheck the hard Δv thresholds. The measured endpoint and Lambert errors come from isolated stages. Branch coalescence and near-undefined directions can amplify perturbations and deserve targeted checks in the combined evaluator.
