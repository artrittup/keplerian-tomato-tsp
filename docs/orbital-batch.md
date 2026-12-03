# Phase 8C orbital batch evaluation

The batch benchmark replays the Phase 7C orbital queries with the same PyKEP v2.6 solver as the CPU pipeline. The transfer-evidence matrix and fixed-order scheduler still run their established scalar paths through the exact cache. Keeping replay separate makes it possible to compare CPU and GPU backends on identical work before batching any adaptive search decisions. [CPU trace provenance](cpu-benchmarking.md#exact-orbital-query-trace) · [CUDA development plan](cuda-development-plan.md#batch-interface-and-integration)

## C++17 interface and budget

`TransferBatchQuery` holds zero-based 32-bit unsigned tomato indices, the absolute departure epoch in MJD2000 days, and flight duration in days. Times are IEEE binary64. `TransferBatchEvaluator::evaluate` receives caller-owned query and result buffers, their record count, and the remaining orbital-call allowance. Each completed slot holds the existing `TransferResult` with its solver status and raw Δv in m/s. The solver returns positive infinity on unsuccessful legs. An `Ok` leg can exceed the ESA ceilings. Route feasibility remains the responsibility of the existing evaluator. [Batch interface](../include/TransferBatch.hpp) · [Scalar solver contract](../include/TransferSolver.hpp)

`CpuTransferBatch` owns a const copy of the problem and calls `TransferSolver::evaluate` serially for the first `min(count, callAllowance)` requests. Results stay in input order. Every admitted request costs one call, including a duplicate, invalid input, or failed Lambert solve, matching the CPU trace entry accounting. The caller can resume at the first untouched slot and subtract `orbitalCalls` from its allowance. A zero-count or zero-allowance call leaves both buffers untouched. Exceptions such as allocation failure abort the replay. [CPU adapter](../src/CpuTransferBatch.cpp) · [Budget tests](../tests/TransferBatchTests.cpp)

For a batch of size B, adapter work beyond the B scalar solves is O(B) for dispatch and result stores, with O(1) auxiliary space per call. Preparing the immutable snapshot costs O(N) for N tomatoes. The replay runner holds O(B) decoded queries and results. Its streaming reader uses a fixed 24 KiB byte buffer regardless of trace length.

## Trace replay and verification

The reader checks the eight-byte `KTTSPQ1` header and decodes each 24-byte record field by field. Explicit little-endian integer decoding and a binary64 bit copy preserve signed zeros, subnormals, and non-finite payloads. The reader keeps duplicates, returns the last short batch at a record boundary, and rejects malformed headers, truncated records, and reported I/O failures. A budget-limited prefix replay only checks records it reads. The reader and its tests build with the transfer backend off. [Byte-level trace specification](cpu-benchmarking.md#exact-orbital-query-trace) · [Reader](../src/TransferTraceReader.cpp)

Reproduce in a PowerShell session configured for the existing UCRT64 x64 Release build. CMake needs the PyKEP and Boost paths from the README. The benchmark has an explicit build target and stays outside standard CTest runs. Use the Phase 7C trace or regenerate it with the documented `cpu_baseline solve --trace` procedure. [CPU build instructions](../README.md#windows-x64-build-with-transfersolver) · [Trace capture command and checksums](cpu-benchmarking.md#exact-orbital-query-trace)

```powershell
$build = 'build/transfer-x64'
$trace = 'build/phase7c/profile-tree.kttspq'
cmake --build $build --target orbital_batch_benchmark
$benchmark = "./$build/orbital-batch/orbital_batch_benchmark.exe"
Get-FileHash $trace, data/easy.kttsp
& $benchmark data/easy.kttsp $trace --batch-size 4096 --verify

foreach ($size in 256, 4096, 65536) {
    & $benchmark data/easy.kttsp $trace --batch-size $size --max-calls 524288
    & $benchmark data/easy.kttsp $trace --batch-size $size --max-calls 524288 --scalar
    & $benchmark data/easy.kttsp $trace --batch-size $size --max-calls 524288 --scalar
    & $benchmark data/easy.kttsp $trace --batch-size $size --max-calls 524288
}
```

The default batch size is 4,096. `--scalar` uses the same reader and result buffers and calls `TransferSolver::evaluate` directly in the replay loop. `--verify` also invokes the scalar solver once per record, checks the status and every binary64 result bit, and stops at the first difference. `--max-calls` caps total solver entries, so verification evaluates at most half that many records and leaves any odd final call unused. Without the cap, replay runs to EOF. The result digest is FNV-1a over an ordered stream of one byte per solver status (0 through 3 in enum order) followed by eight little-endian Δv bytes per result. It is a quick identity check. Verification compares the individual results directly.

`evaluate.seconds` covers the primary solver loop and result writes. `read.seconds` covers file reading and trace decoding. `verify.seconds` measures the optional scalar comparisons. `wall.seconds` includes those intervals plus result digest, counters, and the loop. It starts after instance parsing, header validation, allocation, and snapshot setup. The replay throughput field divides primary records by wall time with the verification interval excluded. Run timings without `--verify` and compare paired batch and scalar timings with the same batch size and query prefix. The difference estimates CPU dispatch overhead within host timing variability.

## Results on 2 December 2026

UCRT64 GCC 16.1.0 Release (`-O3 -DNDEBUG`), PyKEP v2.6, Boost 1.74.0, CMake/CTest 4.4.4, and Ninja 1.13.2 processed the Phase 7C trace. The stored trace matched the published Phase 7C SHA-256. A separate MSVC x64 check decoded and re-encoded all records field by field and reproduced that same hash. At size 4,096, all **5,204,320** batch results matched direct scalar calls bit for bit across **1,271 batches**, for **10,408,640 total solver calls** and zero mismatches. All records had status `Ok` and the ordered result digest was `26a21c392ed98bb1`. The batch solver loop took 56.356 s, the scalar verification took 57.044 s, and trace decoding took 0.075 s. The full verify run took 113.541 s wall time. [Trace checksum and workload](cpu-benchmarking.md#exact-orbital-query-trace)

Each paired timing replay used the same **524,288-query prefix**, from matrix discovery. The four runs at each size were batch, scalar, scalar, batch. AC power was online at both boundaries of all 12 runs. Every replay made exactly 524,288 calls and returned digest `e198c8302e5e013f`. The table gives the median and range of the two evaluation-loop measurements per mode. Throughput uses median replay wall time, including decode and digest.

| Batch size | Batch evaluation s, median (range) | Scalar evaluation s, median (range) | Batch / scalar replay queries per second |
| ---: | ---: | ---: | ---: |
| 256 | 1.866 (1.865–1.867) | 1.859 (1.855–1.862) | 279,222 / 280,324 |
| 4,096 | 1.886 (1.871–1.900) | 1.931 (1.898–1.964) | 276,701 / 270,291 |
| 65,536 | 1.889 (1.861–1.916) | 1.864 (1.850–1.877) | 276,435 / 280,144 |

The batch loop took about 7 ms more, 45 ms less, and 25 ms more across the three sizes. The sign changed with batch size, and paired runs varied too. The experiment found no consistent adapter overhead or throughput gain. Median read and decode time for the batch runs was 3.6–7.8 ms, and median time outside reading and evaluation was about 4 ms. The matrix prefix and full trace exercise different transfer workloads, so the prefix rates apply to the matched dispatch comparison.

CTest passed 120 tests with PyKEP and 17 tests each in the MinGW and MSVC x64 backend-off builds. A fresh CUDA 13.3.1 standalone build passed the `sm_89` FP64 smoke test after the Windows restart. Driver 610.60 reported one RTX 4050 Laptop GPU, and all 513 exact GPU outputs passed. [CUDA setup](cuda-smoke-test.md)

The full default CPU solve reproduced the fixture SHA-256 with 5,204,320 orbital calls. Separate strict validation of the exported solution recomputed all 48 legs and confirmed 177.19440349732923 mission days and five exceptions. [CPU baseline reproduction](cpu-baseline.md)

## Future CUDA adapter

Build the CUDA replay program in the independent MSVC x64/NVCC environment. It can compile the shared query/result declarations and the trace reader from source. Keep PyKEP linked to the UCRT64 oracle. The process boundary exchanges field-encoded files using the original trace and an explicitly versioned result format with fixed-width statuses and binary64 Δv. [Windows toolchain](cuda-smoke-test.md) · [Toolchain and CPU oracle boundaries](cuda-development-plan.md#minimum-installation-and-smoke-test)

Keep array-of-structures at the C++ call boundary for simple indexing and scalar replay. For the first device experiment, upload the immutable per-problem orbit table once and allocate reusable query and result buffers. Compare copying packed AoS records against packing SoA columns for the two indices and two binary64 times. SoA gives neighboring lanes contiguous reads for each field. AoS avoids transposition and is the simpler initial measurement. At 65,536 queries, 24-byte query records and 16-byte in-memory results require about 2.5 MiB combined before solver scratch space. Verify sizes, alignment, and field offsets in each build before any direct host/device struct copy. Disk records remain explicitly encoded fields. [CUDA memory guidance](https://docs.nvidia.com/cuda/archive/13.3.1/cuda-c-best-practices-guide/index.html)

```text
Device AoS input   [u32 source, u32 destination, f64 departureDays, f64 flightDays]
Device SoA input   source[B], destination[B], departureDays[B], flightDays[B]
Device output slot [u32 status, u32 diagnosticBits, f64 deltaVMps]
```

The device should write each result to its original index. Plan one bounded transfer computation per query, one result status and raw Δv per completed slot, and separate diagnostics for uncertain branches that need CPU verification. A device-wide execution or copy error aborts the batch. Track CPU retries in the same call allowance before returning authoritative results. Time packing, H2D, kernel, D2H, and host synchronization separately and compare on the identical ordered trace. Before optimizer integration, qualify propagation, both Lambert directions and revolution branches, and thresholds against PyKEP. Integrate only batches whose proposals are already independent and preserve strict CPU validation of final routes. [CUDA validation stages](cuda-development-plan.md#numerical-qualification-and-benchmarking)
