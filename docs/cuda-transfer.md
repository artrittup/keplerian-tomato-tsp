# Phase 8F combined CUDA transfer evaluation

The standalone `cuda/transfer` target consumes the same `TransferBatchQuery` records as the CPU batch reader. It uploads the immutable orbit table once, then uses one propagation thread and one Lambert thread per query. The first kernel writes the two inertial endpoint states and flight seconds to a reusable device array. The second reads that array in the same CUDA stream, evaluates both directions and all available branches through 20 revolutions, and reduces them to a minimum raw Δv. Only 24-byte queries and 40-byte summaries cross PCIe. The 112-byte intermediate endpoint records stay on the device. The build uses FP64, `sm_89`, and `--fmad=false`. [Propagation conventions](cuda-propagation.md) · [Lambert conventions and license review](cuda-lambert.md)

The source is evaluated at the absolute departure epoch and the destination at `departureDays + flightDays`. Mean anomaly is referenced to the problem start, durations are converted using 86,400 seconds/day, and the two-body lunar parameter is `4.9048695e12 m³/s²`. Queries keep their binary64 values, order, and duplicates. The batch returns the admitted prefix and charges each GPU attempt, including failed or invalid inputs, once. Feasibility remains a separate decision using the instance limits, and the existing CPU solution validator remains authoritative.

## Uncertainty and CPU reevaluation

The summary includes raw status, finite candidate counts by direction, winning slot, failed branch count, and a mask of reasons for CPU reevaluation. The flags are operational screening criteria. They use the existing validated scales and local conditioning to choose which queries need confirmation. They provide neither a global error bound nor a proof about unseen trajectories.

| Flag | Criterion |
| --- | --- |
| Endpoint or Lambert failure | A valid query returns a failed propagation, a numerical Lambert error, or no usable candidate. Definite input errors retain `InvalidInput` and require no retry. |
| Geometry | An endpoint error envelope intersects a zero chord, a radial configuration, or the sign boundary for the plane normal. A second check estimates whether normalization of the plane or sensitivity of the radial/tangential coefficients could generate a Δv error larger than the existing comparison gate. |
| Branch birth | A multi-revolution minimum lies within the estimated normalized-time and chord-ratio perturbation window. |
| Reference risk | The bounded predictor of PyKEP's unbracketed Halley iteration for its maximum revolution count leaves the relevant half interval, fails to converge, or stalls with a substantial slope. The predictor uses the device time curve as a warning and never supplies a branch root. |
| Close winner | The runner-up Δv lies within twice the decision uncertainty window, so the branch identity needs confirmation. |
| Near normal or exception limits | The window overlaps the exact normal ceiling, strict exception ceiling, or published exception ceiling. |
| Outside qualification | An endpoint is over 200 days from the reference epoch, or an orbit exceeds eccentricity 0.999, the tested comparison domain. |

For the geometry and branch tests, the position envelope at each endpoint is `eᵢ = √3 × max(1e-4 m, 1e-11 rᵢ)`. This lifts the Phase 3 componentwise gate to a conservative norm scale. The same lifting is used for the velocity gate. With `E = e₁ + e₂`, the chord and semiperimeter each change by at most `E` **if** the endpoint errors are within that assumed envelope. Then the perturbation of `q = c/s` is bounded by `(1+q)E/(s−E)`. Since normalized time scales as `s⁻³ᐟ²`, the implementation uses `3TE/s` for small relative position perturbations. The signed Izzo relation `∂T/∂q = λ/y` bounds the shape effect by `δq/√(q−δq)` while the geometry retains its sign and `q > δq`. A timing residual margin also covers rounding in the minimum search. [Numerical gates](orbital-transfer-design.md) · [Izzo time-of-flight formulation](https://arxiv.org/abs/1403.2705)

The geometry estimate accounts for conditioning of the unit plane normal and `ρ = |r₁−r₂|/c`, `σ = √(1−ρ²)`. Angular change grows as the cross-product norm approaches zero. The `σ` derivative grows as `ρ` approaches one. The norm estimate is scaled by the sum of the orbital speeds and the selected Δv, which bounds the sum of the reconstructed transfer speeds at the nominal state. The screening window adds this geometry estimate, two endpoint velocity envelopes, a term `4E/Δt` for the short-arc displacement-to-velocity scale, and the Phase 3 Lambert gate. The factor four is an engineering margin for two burns and short-arc conditioning. It does not change either limit or establish a general bound on the Lambert solution map. The full trace and the fixtures test the resulting decisions directly.

Reevaluation copies only flagged original queries into a caller-owned sparse array, invokes the pinned production CPU `TransferSolver` through a versioned Windows x64 C ABI, and replaces the result status and raw Δv in their original slots. GPU branch metadata stays available as diagnostics. The DLL owns its opaque context and all C++ objects it creates. Only fixed-width records and caller-owned arrays cross the ABI. The MSVC executable does not link a MinGW C++ library. [ABI](../benchmarks/phase8f/CpuOracleAbi.hpp) · [Windows DLL loading](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-loadlibraryexw)

The GPU logical allowance and the CPU physical retry allowance are separate. A retry never adds a logical query. If the retry allowance runs out, the verified prefix stops before the first unresolved flag and the remaining raw results stay provisional. A caller that enforces a shared physical limit must reserve both allowances before dispatch. Full auditing performs additional CPU calls explicitly outside replay performance measurement. It uses one authoritative production call per query and a second branch metadata evaluation per successful CPU result. It independently checks that this second evaluation reproduces the authoritative minimum.

## Branch anomalies and threshold decisions

The 11 Phase 8E witnesses correspond to original zero-based trace rows `1660480, 2083072, 2652480, 3189056, 3199040, 4095168, 4153408, 4163776, 4249088, 4787968, 4943936`. Replaying these with the original PyKEP endpoint states reproduced 22 extra CPU slots. All were below the one-revolution minimum. The winning CPU branches on this set remained valid. [Phase 8E high-precision audit](cuda-lambert.md#numerical-qualification)

The broader combined replay also contains rows where a spurious CPU branch wins. At trace row 3,002,160 the CPU returned 1,171.620278 m/s from retrograde slot 43, whereas CUDA returned 1,282.335966 m/s from prograde slot 1. Evaluating Lambert alone on identical CPU endpoints reproduced the same discrepancy. The 80-digit time audit places the requested time 4,473.072 seconds below the relevant one-revolution minimum. Propagating the finite CPU winner independently misses the destination by about 991,501 m. Both raw minima are infeasible for ESA easy. The hybrid compatibility result uses the CPU value and retains the flag. [High-precision reproduction tool](../benchmarks/phase8e/audit_branch_minima.py)

The combined threshold fixture `normal_adjacent_lo` returned 99.999999999999801 m/s on CPU and 100.00000000000023 m/s on GPU. Exact classification changed under both policies. The normal-threshold flag requested the CPU value and the original decision was recovered. The fixture tests also exercise both sides of 600 and `600 + 1e-6` m/s.

## Complete trace validation

The original 5,204,320 records and 20 stored fixtures were compared against the pinned CPU solver. The initial full pass found 38 differences outside the first set of flags. The audit led to two additions: the multi-step reference-risk predictor and the geometry-to-velocity screening estimate. Repeating the complete trace with the refined criteria covered every observed discrepancy. This is a replay of the same corpus used to refine the checks. The deterministic branch-birth, near-collinear, failure, and threshold tests add independent cases.

| Comparison | Full trace, raw | Full trace, after reevaluation | 20 fixtures, raw | 20 fixtures, after reevaluation |
| --- | ---: | ---: | ---: | ---: |
| Status differences | 0 | 0 | 0 | 0 |
| Δv gate failures | 44 | 0 | 0 | 0 |
| Strict classification differences | 0 | 0 | 1 | 0 |
| Published classification differences | 0 | 0 | 1 | 0 |
| Finite candidate-count differences | 121 | GPU diagnostics retained | 0 | GPU diagnostics retained |
| Winning branch differences | 19 | GPU diagnostics retained | 0 | GPU diagnostics retained |

All trace query statuses were `Ok`. CPU and GPU produced 195,894,039 and 195,893,878 finite candidates, respectively. PyKEP emitted 461 nonfinite slots across 271 queries. The GPU had zero branch convergence failures on this corpus. The independent CPU metadata pass reproduced the production CPU minimum for all 5,204,320 inputs. Nineteen raw Δv gate failures coincided with a different winning branch and a candidate-count disagreement. The other 25 had the same winning slot. The raw Δv absolute error was `5.00e-12`, `5.16e-10`, and `3.15e-9 m/s` at p50, p95, and p99. The maximum was 149.67654 m/s at row 1,615,977, where PyKEP's winning slot was 43 and the GPU selected slot 41. The maximum error divided by `max(1 m/s, |CPU Δv|)` was 0.46477. Both of these maxima are from branch-list differences.

Replaying all 44 gate failures with identical CPU endpoint states isolated their causes. The 25 same-winner failures disappeared, including the largest same-winner difference of `2.95245e-6 m/s` in the combined replay. All 19 winner changes remained. The 80-digit audit found that all 38 extra PyKEP slots were associated with requests below the relevant multi-revolution minimum, by 6.46 to 46,856 seconds. The 27 finite extras missed the destination by 885 m to 155 million m when independently propagated. These are reference-compatibility differences, while the other 25 expose the effect of perturbed endpoints on the combined calculation.

The refined screening sent **750,798 of 5,204,320** queries to PyKEP, or **14.426%**, with zero unflagged observed differences. Geometry triggered on 750,797, reference risk on 633, and a close winner on one. These counts overlap. The 20 fixtures triggered 15 retries, including all 12 threshold fixtures. The actual hybrid computation on the full trace used 5,204,320 GPU queries and 750,798 additional physical CPU evaluations. The separate audit also made 5,204,320 authoritative CPU calls and 5,204,320 metadata evaluations. Its total was 16,363,758 physical calls, including GPU and retries. No warm-up calls were made during validation.

## Reproduction

Build the oracle in the established PyKEP-enabled UCRT64 Release build. Configure the GPU target separately in the same MSVC/NVCC environment as Phase 8D. Use `cuda/transfer` as the source directory and `build/phase8f/cuda` as the build directory. Add `-DKTTSP_TRANSFER_ORACLE:FILEPATH=<absolute DLL path>` to enable the combined fixture test, then put both the CUDA and UCRT64 runtime DLL directories on the testing shell's PATH. [CPU dependency setup](../README.md#windows-x64-build-with-transfersolver) · [MSVC/NVCC configuration command](cuda-propagation.md#reproduce)

```powershell
$cpuBuild = 'build/transfer-x64'
cmake --build $cpuBuild --target kttsp_cpu_oracle
$oracle = (Resolve-Path "$cpuBuild/cuda-oracle/kttsp_cpu_oracle.dll").Path
cmake --build build/phase8f/cuda
ctest --test-dir build/phase8f/cuda --output-on-failure

$replay = './build/phase8f/cuda/cuda_transfer_replay.exe'
$trace = 'build/phase7c/profile-tree.kttspq'
Get-FileHash $trace
& $replay fixtures data/easy.kttsp tests/fixtures/transfer-reference.txt $oracle
& $replay validate data/easy.kttsp $trace 65536 $oracle
& $replay raw data/easy.kttsp $trace 65536
& $replay hybrid data/easy.kttsp $trace 65536 $oracle
& $replay cpu data/easy.kttsp $trace 65536 $oracle
```

The validated Phase 7C trace SHA-256 is `11a9acc916fbd29f51dbdec6fd68f6e9cc99b84edeede704223b789d90afb8a4`. To benchmark capacities on identical mixed workloads, create a trace with every 16th query before the last 48 and append all final 48. This preserves every selected binary64 record and covers both discovery stages and validation. The measured subset has 325,315 queries and SHA-256 `1981eb67b0182b811eabd02a25d7c02a1eab24016a2b7e083212088b5729d174`.

```powershell
@'
from pathlib import Path
data = Path("build/phase7c/profile-tree.kttspq").read_bytes()
assert data[:8] == b"KTTSPQ1\n" and (len(data) - 8) % 24 == 0
n = (len(data) - 8) // 24
with Path("build/phase8f/trace-stride16.kttspq").open("wb") as f:
    f.write(data[:8])
    for i in range(0, n - 48, 16):
        f.write(data[8 + 24*i : 8 + 24*(i+1)])
    f.write(data[-24*48:])
'@ | python -
```

Use fresh processes for each mode and capacity. Replay reports initialization, file reading, elapsed GPU batch time, H2D, propagation, Lambert, D2H, host synchronization, CPU callback, and fallback processing. The host synchronization interval overlaps the device work and must not be added to it. Replay wall includes reading, staging, kernel launches, waiting, and any fallback. Total process time also includes loading, initialization and the separately reported warm-up work. Timed unbounded modes warm up the same 8,192-query prefix. Explicit call caps and validation bypass warm-up. Raw GPU timing includes all uncertainty diagnostics to match hybrid work. Report GPU-only speedup and hybrid speedup against the CPU production solver on the identical query sequence. [CUDA event timing](https://docs.nvidia.com/cuda/archive/13.3.1/cuda-c-best-practices-guide/index.html)

```powershell
$sample = 'build/phase8f/trace-stride16.kttspq'
$capacities = @(256, 4096, 65536, 131072)
$modes = @('cpu', 'raw', 'hybrid')
for ($round = 0; $round -lt 3; ++$round) {
    for ($j = 0; $j -lt $capacities.Count; ++$j) {
        $cap = $capacities[($j + $round) % $capacities.Count]
        for ($k = 0; $k -lt $modes.Count; ++$k) {
            $mode = $modes[($k + $round) % $modes.Count]
            $extra = @()
            if ($mode -ne 'raw') { $extra += $oracle }
            & $replay $mode data/easy.kttsp $sample $cap @extra
            if ($LASTEXITCODE -ne 0) { throw "Replay failed for $mode $cap" }
        }
    }
}
```

The device buffers are 176 bytes per slot, plus 112 bytes per prepared orbit. The pinned staging buffers are 64 bytes per slot. At 65,536 slots those batch buffers are 11 MiB on the device and 4 MiB pinned. At 131,072 slots those numbers double. The benchmark and sparse verifier use bounded host scratch proportional to capacity. Full numerical auditing additionally retains one binary64 absolute error per successful comparison to compute exact percentiles. Operation count is linear in query count for fixed branch and iteration caps.

## Measured performance

The CPU oracle used UCRT64 GCC 16.1.0 Release and pinned PyKEP v2.6. The device used CUDA 13.3 Update 1 and MSVC 19.50.35740 on the RTX 4050 Laptop GPU with driver 610.60. AC power was online at all measured boundaries for the three repeated subset runs per mode and capacity. Post-run GPU snapshots ranged from 2,370 to 2,565 MHz and 55 to 61 °C.

| Capacity | CPU replay ms | Raw GPU replay ms | Hybrid replay ms | CPU / raw / hybrid queries/s | Raw / hybrid speedup |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 256 | 2103.00 | 5089.86 | 5479.07 | 154,691 / 63,914 / 59,374 | 0.41× / 0.38× |
| 4,096 | 2135.93 | 880.89 | 1132.30 | 152,306 / 369,304 / 287,305 | 2.42× / 1.89× |
| 65,536 | 2140.11 | 431.94 | 681.95 | 152,008 / 753,144 / 477,035 | 4.95× / 3.14× |
| 131,072 | 2130.17 | 419.11 | 678.62 | 152,718 / 776,214 / 479,376 | 5.08× / 3.14× |

Each hybrid run replayed all 325,315 queries and made 46,531 additional CPU calls (14.30%). This excludes 8,192 warm-up GPU calls and 1,205 warm-up retries. Raw used only GPU calls. At capacity 65,536, the replay ranges were 2,107.67–2,243.99 ms on CPU, 431.76–434.73 ms raw, and 666.51–685.76 ms hybrid. Capacity 131,072 improved raw throughput by about 3.1% and left hybrid throughput within about 0.5% of capacity 65,536. The latter uses half the staging and device memory.

The following medians are in milliseconds. CPU retry wall includes sparse selection, the CPU callback, and result replacement. CPU and GPU initialization are reported separately from replay. Total includes initialization and warm-up.

| Capacity | Mode | GPU init | H2D | Propagation | Lambert | D2H | Host sync | CPU retry wall | Total |
| ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 256 | Raw | 61.52 | 31.121 | 59.461 | 4832.944 | 98.592 | 4942.203 | 0 | 5242.70 |
| 256 | Hybrid | 65.13 | 32.354 | 63.504 | 4823.550 | 89.823 | 4926.771 | 406.461 | 5628.71 |
| 4,096 | Raw | 65.99 | 2.034 | 7.104 | 848.215 | 10.943 | 862.173 | 0 | 955.17 |
| 4,096 | Hybrid | 58.32 | 2.300 | 7.644 | 833.941 | 10.740 | 849.385 | 263.261 | 1218.26 |
| 65,536 | Raw | 63.18 | 0.724 | 3.204 | 417.279 | 1.535 | 422.507 | 0 | 506.43 |
| 65,536 | Hybrid | 63.27 | 0.674 | 3.216 | 402.640 | 1.545 | 407.860 | 254.084 | 759.65 |
| 131,072 | Raw | 63.26 | 0.686 | 3.193 | 405.341 | 1.410 | 410.425 | 0 | 500.62 |
| 131,072 | Hybrid | 67.32 | 0.647 | 3.030 | 389.978 | 1.430 | 394.930 | 274.075 | 768.58 |

The CPU oracle context initialized in about 1.8–3.2 ms at the median across the CPU and hybrid sample runs. At capacity 65,536, total CPU time including warm-up was 2,179.18 ms. The hybrid callback itself took 252.684 ms of the 254.084 ms retry wall. With 256 slots, one batch exposes two thread blocks per kernel and the workflow spends more time iterating launches and synchronizations. Lambert dominates device execution time at every measured capacity.

One separate pass per mode at capacity 65,536 timed the **full** trace. CPU replay was 61.402 s, raw GPU replay was 9.320 s (**6.59×**), and hybrid replay was 17.869 s (**3.44×**). These are replay speedups against the CPU transfer solver. The warmed searches of the optimizer and its route validation are outside this measurement.

| Full-trace metric | CPU | Raw GPU | Hybrid |
| --- | ---: | ---: | ---: |
| Throughput, queries/s | 84,758 | 558,376 | 291,252 |
| CPU init, ms | 2.727 | 0 | 3.306 |
| GPU init, ms | 0 | 59.525 | 60.736 |
| H2D, ms | 0 | 12.924 | 11.443 |
| Propagation, ms | 0 | 50.254 | 52.070 |
| Lambert, ms | 0 | 8971.670 | 8924.028 |
| D2H, ms | 0 | 27.268 | 27.889 |
| Host sync, ms (overlapping) | 0 | 9053.470 | 9010.212 |
| CPU solver calls (replay) | 5,204,320 | 0 | 750,798 |
| CPU solver time, ms | 61232.532 | 0 | 8537.643 |
| CPU retry wall, ms | 0 | 0 | 8570.872 |
| Total process wall, s | 61.440 | 9.391 | 17.947 |

The full hybrid warm-up used 8,192 GPU queries and 1,012 CPU retries. The CPU-only warm-up used 8,192 CPU calls, and the raw warm-up used 8,192 GPU calls. The explicit retry-budget regression admitted eight raw queries and zero verified slots when the first slot needed a CPU call and the CPU allowance was zero. It incurred exactly eight physical GPU calls and zero CPU calls.

## Regression and integration boundary

The combined CUDA tests passed 2/2. The preceding CUDA smoke, propagation, and standalone Lambert suites passed 1/1, 2/2, and 1/1. The optional Phase 8E exact branch-list audit retained its known 22 PyKEP slot discrepancies. The existing PyKEP CPU suite passed 120/120 and the dependency-free suite passed 17/17 each with GCC and MSVC. A full CPU solve reproduced the tracked solution byte for byte, with 5,204,320 solver calls. Independent strict validation confirmed all 48 legs, 177.19440349732923 days, and five exceptions. [CPU baseline](cpu-baseline.md)

The qualification covers the stored fixtures and ESA easy trace, including explicit threshold checks and both raw and compatibility results. A future integration must preserve logical order and physical retry accounting, keep strict CPU validation for final routes, and test fresh workload shapes. The uncertainty flags do not prove exact PyKEP compatibility for unseen inputs. Raw branch metadata and CPU-authoritative scalar results can differ on flagged queries, so an integration that consumes branch identities would need a CPU metadata path too.
