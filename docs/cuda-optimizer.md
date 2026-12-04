# Hybrid CUDA optimizer

The default `cpu_baseline solve` command still runs the CPU implementation. On Windows x64, `--backend hybrid` loads an optional worker compiled separately with MSVC and CUDA. The CPU still assembles fragments, decodes timing labels, applies the strict ESA rules and independently recomputes all legs from the serialized solution before publishing it. [CPU configuration and provenance](cpu-baseline.md) · [Standalone CUDA qualification](cuda-transfer.md)

## Dispatch and numerical semantics

The worker exposes three versioned C functions to create a context, evaluate a batch synchronously, and release it. The GCC/UCRT64 optimizer loads one DLL once and keeps the same context and pinned/device buffers for the solve. Query, summary, orbit, and timing records have checked fixed binary layouts. Ownership, STL objects, and exceptions stay with the allocating toolchain. The optimizer makes the CPU retries directly with its pinned PyKEP build. There is one function call per GPU batch and no interprocess transport. [Worker ABI](../include/CudaOptimizerAbi.hpp) · [CPU host adapter](../src/HybridTransferBatch.cpp)

- **Matrix.** Each directed pair in a fresh pass has a separate key space and a fixed call quota. Enumerate only the fixed coarse queries that would miss the empty pair cache, using the same grid, binary64 timing calculations, duplicate removal and quota as the scalar explorer. Dispatch batches spanning several pairs, then replay results through the exact cache in the original pair order. Finish each pair's adaptive refinement on the CPU in that same order. Repeated sampling of an existing matrix uses the regular cache path.
- **Scheduling.** A broad pass within one departure band consumes the original RNG stream and generates query timings independently of previous Delta-V values. A chunk of at most the remaining call allowance is guaranteed to be visited because one proposal incurs at most one miss. Dispatch only when the exact keys are distinct and absent from the cache. A possible cache hit, duplicate, or exhausted budget keeps that chunk on the ordered scalar path. Consume results in their original order with the original strict comparison and first-minimum behavior. The best broad result determines the subsequent refinement bounds. Each adaptive cell score determines which cell can be split next. The final broad pass and the next band's RNG position depend on the work actually done by refinement. Those steps form a dependency chain across bands and prevent treating the whole scheduling table as one independent GPU batch.
- **Uncertainty.** The worker uses the existing FP64 kernels, both Lambert directions, the 20-revolution cap and the Phase 8F uncertainty flags. Every flagged status or cost is replaced with the pinned CPU result. The strict CPU check still decides feasibility of complete routes, including the exception count. Phase 8F observed tolerance and classification parity on the recorded workload. Small unflagged raw differences can still change an adaptive decision on an unseen workload, including a nearly tied choice between different timings.

One cache miss represents one logical query, regardless of where it ran. CPU reevaluations are extra physical calls. Cache hits use the existing result, position in the LRU, and budget rules. Internal verification of each completed schedule and export validation are ordinary CPU calls in the same logical budget. With tracing enabled, `KTTSPQ1` contains original requests at their ordered cache or CPU evaluation point, including repeats, and excludes physical retries. In hybrid mode the CPU profile meters the scalar path. Worker timings and elapsed CPU retry time appear separately.

For a matrix group of `B` coarse requests, staging uses O(B) host space and does linear batch work in addition to the existing exact cache and refinement. For a broad scheduling group, a hash set checks distinct keys in expected O(B) time, and the cache checks and inserts cost O(B log C) with the default tree index of capacity `C`. The host bounds live staging by batch capacity, plus at most one matrix pair's fixed grid. A 65,536-query device buffer set allocates about 11 MiB for the query, endpoint and summary arrays, plus the immutable orbits and runtime resources. The worker reuses those allocations until shutdown.

## Build and reproduce

Build the host using the same Windows x64 UCRT64 compiler, Boost and PyKEP v2.6 configuration as the CPU baseline. Build the worker in an x64 Visual Studio Build Tools environment with the supported Windows SDK and CUDA Toolkit. The verified combination is MSVC 14.50, SDK 10.0.26100.0 and CUDA 13.3 Update 1 on an RTX 4050 Laptop GPU, driver 610.60. Use the CUDA 13.3 Windows runtime directory containing `cudart64_13.dll` on PATH when starting the optimizer. Keep the UCRT64 runtime directory on PATH for PyKEP. If NVCC needs the build-local host layout, pass the documented `CMAKE_CUDA_HOST_COMPILER` path on the first configure. [Fresh checkout CPU setup](build-windows.md#optimizer-and-scene-exporter) · [CUDA host compiler setup](cuda-smoke-test.md#configure-and-test-in-a-separate-shell)

```powershell
# In the MSVC x64 developer environment, with Ninja and the CUDA toolkit on PATH.
cmake -S cuda/transfer -B build/cuda-transfer -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CUDA_FLAGS=--use-local-env
cmake --build build/cuda-transfer --target kttsp_cuda_optimizer

# In the optimizer shell with the UCRT64 and CUDA runtime directories on PATH.
cmake --build build/transfer-x64 --target cpu_baseline
New-Item -ItemType Directory -Force build/optimizer | Out-Null
$cpu = './build/transfer-x64/cpu-baseline/cpu_baseline.exe'
$worker = './build/cuda-transfer/kttsp_cuda_optimizer.dll'
& $cpu solve data/easy.kttsp build/optimizer/easy.sol --backend hybrid --cuda-worker $worker `
    --batch-capacity 65536 --gpu-min-batch 65536
& $cpu validate data/easy.kttsp build/optimizer/easy.sol
```

Use a fresh output path. The default capacity and dispatch cutoff are both 65,536, and the upper capacity is 262,144. When setting a smaller capacity, also set a cutoff within that capacity. The verified small-batch sweep below informed the default. Set `--gpu-min-batch 1024` to exercise CUDA scheduling on ESA easy. Use `--cuda-stages matrix` to explicitly restrict CUDA to the matrix. To compare only the matrix, add `--schedule-calls 0 --attempts 1 --matrix-report FILE --trace FILE` to each mode, using separate paths. Exit code 2 is expected from a bounded solve that has no complete feasible schedule. For full logical-query and solution parity, omit the matrix-only limits and use `Get-FileHash` on the two solutions and traces.

Standard CTest includes small checks of matrix evidence, cache ordering and budgets, and fixed-order scheduling using an exact CPU batch oracle. To make the full CUDA reproduction an opt-in CTest on Windows, configure the existing PyKEP build with the worker path. The replay checks the strict final validation, reference byte hash, and orbital counts.

```powershell
cmake -S . -B build/transfer-x64 "-DKTTSP_CUDA_OPTIMIZER_WORKER:FILEPATH=$((Resolve-Path $worker).Path)"
ctest --test-dir build/transfer-x64 -R '^cuda_optimizer_easy_replay$' --output-on-failure
```

## Correctness and measured work

The ESA easy matrix produced byte-identical evidence reports for all 2,352 directed pairs, including accepted and rejected counts and the extremal arrival and departure times. Both modes issued the same 1,204,224 logical orbital requests, with zero cache hits and 2,352 budget denials. Assembly returned the same independently generated order and scheduling had 419 exact cache hits. The whole hybrid logical trace matched the CPU reference at SHA-256 `11a9acc916fbd29f51dbdec6fd68f6e9cc99b84edeede704223b789d90afb8a4`. The exported solution matched the tracked CPU fixture at SHA-256 `68d90c0dcaa7cd9c8aa4253fc44f21feb1b0a4ea407f6462364f40013060233c`. The separate strict CPU validation checked all 48 legs and confirmed **177.19440349732923 days and five exceptions**.

The following work counts use a cutoff of 1,024 to exercise GPU scheduling on ESA easy. Both modes started with assembly seed 7, timing seed 0, 32 departure bands, the tree cache index, and a one-order shortlist. One complete order came out of 1,000 assembly attempts, and both existing decoders independently verified their completed schedules.

| Stage | Logical queries | GPU queries | CPU retries | GPU batch sizes at 65,536 capacity |
| --- | ---: | ---: | ---: | --- |
| Matrix | 1,204,224 | 171,660 | 38,852 | 2 × 65,536 and 1 × 40,588 |
| Schedule discovery | 3,999,952 | 2,000,080 | 381,767 | 1,328 × 1,302 and 208 × 1,303 |
| Internal and export validation | 144 | 0 | 0 | All on PyKEP |
| Total | 5,204,320 | 2,171,740 | 420,619 | 1,539 batches |

There were 3,453,199 physical CPU evaluations and 5,624,939 physical operations across both devices. The CPU retried 19.37% of the GPU requests. Geometry was flagged for every retry, and 628 schedule queries also carried the reference-compatibility flag. Thirty-six matrix proposals in undersized batch tails were handled by the batch adapter on the CPU. Adaptive matrix and scheduling work remained scalar. The initial broad scheduling pass accounted for about half of all schedule discovery queries.

## Paired benchmarking

Run the measured comparison with tracing and profiling disabled. Each trial starts a fresh process. This includes DLL loading, context creation and shutdown, device transfers, CPU fallback, assembly, scheduling, strict validation, and export. The script alternates the order of CPU and hybrid runs and exports stage timings, counts, and output hashes. Keep the power plan and runtime toolchains fixed and avoid running other workloads concurrently.

```powershell
& benchmarks/phase8g/Compare-Optimizer.ps1 -Optimizer $cpu -Worker $worker `
    -OutputDirectory build/optimizer/paired -Repetitions 3 -BatchCapacity 65536 -MinimumGpuBatch 1024
```

The RTX 4050 Laptop GPU and Intel Core i7-13650HX ran with the Windows Balanced power plan. Both builds used Release, with UCRT64 GCC 16.1.0 at `-O3 -DNDEBUG` and MSVC 19.50.35740 at `/O2 /Ob2 /DNDEBUG`. The CUDA device code retained FP64, `sm_89`, and `--fmad=false`. The benchmark ran each trial sequentially, tracing and profiling disabled.

| Pair order | CPU wall seconds | Hybrid wall seconds at cutoff 1,024 |
| --- | ---: | ---: |
| CPU then hybrid | 70.058 | 48.598 |
| Hybrid then CPU | 39.413 | 47.147 |
| CPU then hybrid | 38.820 | 48.594 |
| Median | **39.413** | **48.594** |

| Stage, median seconds | CPU | Hybrid at cutoff 1,024 |
| --- | ---: | ---: |
| Parse | 0.00091 | 0.00094 |
| Matrix | 5.146 | 4.769 |
| Fragment assembly and ranking | 0.323 | 0.318 |
| Scheduling and its internal validations | 33.933 | 41.881 |
| Final independent validation | 0.00147 | 0.00245 |
| CUDA initialization | — | 1.591 |

Initialization ranged from 0.067 to 1.603 seconds. In the matrix, median worker wall time was 0.148 seconds, including 0.41 ms H2D, 1.92 ms propagation, 142.88 ms Lambert, and 1.11 ms D2H. Median estimated host work outside device event intervals was 1.11 ms. CPU retries added 0.154 seconds. In scheduling, median worker wall time was 15.197 seconds, including 16.11 ms H2D, 159.77 ms propagation, 14.666 seconds Lambert, and 181.96 ms D2H. Median estimated host work outside device event intervals was 174 ms across all 1,536 batches. CPU retries added 2.066 seconds. Host synchronization overlapped device work, at medians of 0.146 seconds for the matrix and 15.058 seconds for scheduling.

The hybrid run with scheduling offload used 23.3% more wall time at the median and was slower in two of three pairs, despite reducing matrix time. Nearly all worker time for the scheduling batches went to Lambert work and synchronization while it ran. The standalone replay's 3.44× result describes large groups of already known queries. In the optimizer the next broad group may depend on the previous group's refinement results and cache activity. Larger speculative batches would change the work and can change the schedule.

### Small-batch dispatch

The sweep extracted 333,347 original broad proposals from eight spread-out schedule legs of the verified trace. It replayed exactly the same bytes with each capacity in both modes. Each cell is the median of three fresh processes with mode order alternated. Replay time includes staging, copying, kernels, synchronization and hybrid retries. The separately reported replay setup and warm-up are excluded. The sweep concatenates queried bands, so it measures throughput at each dispatch size and does not reproduce the optimizer's exact kernel grouping. The latter is measured by the full pairs above.

| Batch capacity | Scalar CPU replay, seconds | Hybrid replay, seconds |
| ---: | ---: | ---: |
| 256 | 1.852 | 13.909 |
| 1,024 | 1.834 | 4.255 |
| 1,302 | 1.862 | 3.446 |
| 4,096 | 1.855 | 2.323 |
| 8,192 | 1.854 | 2.201 |
| 16,384 | 1.884 | 1.996 |
| 32,768 | 1.826 | 1.877 |
| 65,536 | 1.873 | 1.826 |

The 65,536 cutoff keeps the baseline's 1,302–1,303-query scheduling groups on the scalar path and still sends full matrix batches to the worker. Capacity affected throughput enough that neither a standalone speedup nor a cutoff can be generalized to a different device or dataset. The scripts and worker leave these settings explicit for further measurements.

```powershell
# First produce the default full trace with --trace, using a fresh output path.
python benchmarks/phase8g/ExtractBroadTrace.py build/optimizer/full.kttspq build/optimizer/broad.kttspq
cmake --build build/cuda-transfer --target cuda_transfer_replay
cmake --build build/transfer-x64 --target kttsp_cpu_oracle
$replay = './build/cuda-transfer/cuda_transfer_replay.exe'
$oracle = './build/transfer-x64/cuda-oracle/kttsp_cpu_oracle.dll'
foreach ($capacity in 256, 1024, 1302, 4096, 8192, 16384, 32768, 65536) {
    & $replay cpu data/easy.kttsp build/optimizer/broad.kttspq $capacity $oracle
    & $replay hybrid data/easy.kttsp build/optimizer/broad.kttspq $capacity $oracle
}
```

### Calibrated default cutoff

Three further pairs compared the CPU to hybrid at cutoff 65,536. The first CPU trial was materially faster than the subsequent trials. Compare only within this series, since host performance also differed from the earlier series. Every trial preserved the complete solution hash, the 5,204,320 logical requests and the 419 scheduling cache hits.

| Pair order | CPU wall seconds | Hybrid wall seconds at cutoff 65,536 |
| --- | ---: | ---: |
| CPU then hybrid | 104.527 | 215.868 |
| Hybrid then CPU | 216.462 | 208.538 |
| CPU then hybrid | 215.728 | 220.497 |
| Median | **215.728** | **215.868** |

| Stage, median seconds | CPU | Hybrid at cutoff 65,536 |
| --- | ---: | ---: |
| Parse | 0.00274 | 0.00205 |
| Matrix | 22.179 | 22.279 |
| Fragment assembly and ranking | 1.455 | 1.439 |
| Scheduling and its internal validations | 191.776 | 189.603 |
| Final independent validation | 0.00353 | 0.00519 |
| CUDA initialization | — | 1.737 |

Hybrid dispatched two 65,536-query matrix batches, for 131,072 GPU queries. The short matrix tails used 40,624 CPU calls across three batches. The geometry flag prompted 29,716 CPU retries (22.67% of GPU work). The total was 5,102,964 physical CPU calls and 5,234,036 physical operations. Median matrix worker wall time was 0.111 seconds, including 0.36 ms H2D, 1.59 ms propagation, 106.30 ms Lambert, and 0.86 ms D2H. Estimated worker host overhead outside the device intervals was 2.35 ms. CPU retries took 0.462 seconds and CPU-dispatched batch tails took 0.748 seconds.

The calibrated hybrid mode and CPU had comparable median wall times. These measurements do not establish a reliable end-to-end gain. The CPU remains the reference default. Future performance work can focus on coordinating genuinely independent matrix refinements across pairs. The fixed-order scheduler's serial refinement and shared RNG dependencies limit GPU batch sizes under the current algorithm.
