# Phase 8H CUDA optimizer performance

CPU remains the default backend. The Phase 8G hybrid mode remains available as `--backend hybrid --matrix-batching coarse`. Phase 8H adds opt-in `--matrix-batching adaptive` to dispatch refinement across independent directed pairs. Fragment assembly, fixed-order scheduling, strict solution validation and the ESA dataset use their existing rules. The CUDA kernels, pinned buffers, persistent DLL ABI and uncertainty criteria are shared with Phase 8G. [Phase 8G baseline](cuda-optimizer.md) · [Standalone evaluator qualification](cuda-transfer.md)

## Why only 131,072 queries reached CUDA in Phase 8G

The ESA easy matrix has 2,352 directed pairs at 512 evaluations each, for 1,204,224 logical calls. The independent coarse grid yields 73 unique evaluations per pair on this instance, or 171,696 total. Phase 8G precomputed those only. Two 65,536-query chunks crossed the GPU cutoff. Tails of 18, 18, and 40,588 went to PyKEP. The remaining **1,032,528 adaptive queries** were generated and evaluated serially on the CPU.

Across pairs, refinements are independent. Within one pair the existing best/shallowest agenda chooses one parent, then its four children can be evaluated together. The new mode processes a coarse wave followed by waves of one parent split per active pair. Every fourth split still uses the shallowest pending cell. Each pair resolves its children in the original order before choosing another parent. Exact time keys filter duplicates, and planning stops before a miss that exceeds the pair allowance. A recorded denial preserves the same budget accounting. No speculative queries are launched.

The mode records one ordered result tape per pair and commits those tapes through the existing LRU in the original directed-pair order. This preserves logical trace order, evictions and the budget even though the physical GPU order differs. An already sampled matrix uses the existing scalar path, where resident cache hits can affect the search. Input pairs are limited to 4,096 per cohort, with at most 1,250,000 budgeted calls in flight. A pair whose quota exceeds that cohort allowance uses the scalar explorer. At device capacity 65,536 the existing query, endpoint and summary arrays occupy **11 MiB** on device. The host reserves **4 MiB** for pinned queries and summaries, **2.5 MiB** for readable summaries, and **3 MiB** for CPU retry arrays. Per-pair tapes hold 40 bytes of payload per evaluated query before allocation slack, and the search queues and timing maps add host memory. [Adaptive explorer](../src/TransferWindowExplorer.cpp)

With a fixed coarse grid and four children per split, checking for duplicates within a single wave adds constant work per planned query. For a pair with `Q` samples, the score map and priority queues still give O(Q log Q) host search work and O(Q) storage. Replaying `Q` committed misses into the existing cache of capacity `C` takes O(Q log C) time for the tree index. Wave mode increases peak memory by keeping multiple pair searches live together.

## What limits scheduling and overlap

The CPU profile was collected in a separate battery-powered run using `--profile on`. Its 228.029-second total included 14.074 seconds for the matrix and 213.476 seconds for scheduling. Matrix Lambert time was 9.292 seconds. Scheduling Lambert time was 171.666 seconds, about 75% of total runtime. Even removing the entire matrix from that profile would give a ceiling of about **1.07×** if all other stage times held constant. The wall-time comparison below uses AC power and excludes this profiling run.

A band's initial broad proposals are independent of each other's results, but their best result sets the refinement bounds. Each split then depends on the prior scores. The number of calls consumed by refinement determines the size of the final broad pass, which determines the shared RNG position for the next band and subsequently the next leg. Cache hits and degenerate timing windows can also change the work. Precomputing later bands would either guess that RNG position or change the proposal stream. Shrinking or eliminating a pass to fit a GPU batch would change the search. The current 65,536 scheduling cutoff therefore keeps the roughly 1,300-query batches on the CPU. Phase 8G's 1,024 cutoff remains available for comparison.

The worker already uses asynchronous copies on a CUDA stream with reusable pinned buffers. CPU code waits once per dispatch because the next wave needs the returned costs, including any PyKEP replacements. An independent cohort could overlap with an outstanding wave, at the cost of additional staging or fewer active pairs in each batch. The observed wave timings favor keeping one wide cohort and the existing worker rather than adding streams or a second buffer set. Device synchronization overlaps device computation, so the wait interval should not be added to kernel or transfer durations.

## Correctness and reproducibility

The bounded ESA easy matrix audit matched the CPU evidence report and exact logical trace byte for byte. Both processed 1,204,224 matrix queries with zero hits, 2,352 budget denials and 1,171,456 evictions. The optimized mode issued 113 GPU batches. Batch sizes were `65,536 × 2`, `40,624 × 1`, `9,408 × 109` and `7,056 × 1`. There were 213,245 PyKEP reevaluations (**17.71%** of GPU matrix queries). All carried a geometry uncertainty flag, and four also carried the reference-compatibility flag. The uncertainty mechanism has the same qualification limits as in Phase 8F. The strict CPU validator is authoritative for complete solutions.

```powershell
$cpu = './build/transfer-x64/cpu-baseline/cpu_baseline.exe'
$worker = './build/cuda-transfer/kttsp_cuda_optimizer.dll'
New-Item -ItemType Directory -Force build/phase8h | Out-Null
& $cpu solve data/easy.kttsp build/phase8h/easy-adaptive.sol --backend hybrid --cuda-worker $worker `
    --matrix-batching adaptive --matrix-gpu-min-batch 4096
& $cpu validate data/easy.kttsp build/phase8h/easy-adaptive.sol

& benchmarks/phase8g/Compare-Optimizer.ps1 -Optimizer $cpu -Worker $worker `
    -OutputDirectory build/phase8h/paired -Repetitions 3 -MatrixBatching adaptive -MatrixMinimumGpuBatch 4096
```

Use fresh output paths. The comparison launches each run in a fresh process and alternates the backend order under the same power plan. Tracing and profiling are disabled for the timing series. The optimizer reopens each exported schedule for strict CPU validation and includes that validation in its measured wall time. For the opt-in full correctness runs, set `KTTSP_CUDA_OPTIMIZER_WORKER` to the built worker DLL and run `ctest -R 'cuda_optimizer_.*replay$' --output-on-failure` in the PyKEP build. Both regressions verify the exact query and solution hashes.

## AC benchmark results

Both backends used the same Release builds, ESA easy input, budgets, seeds and strict policy. The i7-13650HX and RTX 4050 Laptop stayed on AC and the Windows Balanced power plan for all six timed runs. CPU frequency samples ranged from 2,106 to 2,545 MHz. An interrupted battery series crossed to AC and was excluded from this comparison.

| Trial order | CPU wall seconds | Adaptive hybrid wall seconds |
| --- | ---: | ---: |
| CPU then hybrid | 39.268 | 39.987 |
| Hybrid then CPU | 38.962 | 38.634 |
| CPU then hybrid | 38.950 | 37.980 |
| Median | **38.962** | **38.634** |

| Stage, median seconds | CPU | Adaptive hybrid |
| --- | ---: | ---: |
| Parse | 0.00093 | 0.00094 |
| Matrix | 5.002 | 3.593 |
| Assembly and ranking | 0.305 | 0.300 |
| Fixed-order scheduling and internal validations | 33.662 | 34.463 |
| Final strict validation | 0.00143 | 0.00136 |
| CUDA initialization | — | 0.237 |

The full-run matrix stage improved **1.39×**, but the overall median ratio of **1.008×** stayed within trial variability. The CPU range was 38.950–39.268 seconds. The hybrid range was 37.980–39.987 seconds. CUDA initialization ranged from 0.073 to 1.593 seconds, enough to offset most of the matrix saving in the first pair. The measured data do not establish a reliable end-to-end speedup.

A separate matrix comparison used three rotating trials of CPU, Phase 8G coarse hybrid, and Phase 8H adaptive hybrid on AC. These commands set `--attempts 1 --schedule-calls 0`, using the same 1,204,224-query matrix budget. Exit status 2 is expected because scheduling is disabled. Run the CPU command without a backend flag. For the other two, use `--backend hybrid --cuda-worker DLL --matrix-batching coarse` and `--backend hybrid --cuda-worker DLL --matrix-batching adaptive --matrix-gpu-min-batch 4096`. Matrix-stage time excluded worker initialization, while process wall time included it.

| Matrix-only mode | Median matrix seconds | Matrix range, seconds | Median process seconds |
| --- | ---: | ---: | ---: |
| CPU | 4.971 | 4.965–4.986 | 5.001 |
| Phase 8G coarse hybrid | 4.843 | 4.832–4.857 | 5.441 |
| Phase 8H adaptive hybrid | 3.622 | 3.609–3.658 | 3.765 |

| Adaptive matrix worker component | Median time across a full solve |
| --- | ---: |
| Worker wall, including device wait | 1.388 s |
| H2D event intervals | 3.64 ms |
| Propagation event intervals | 18.94 ms |
| Lambert event intervals | 1,330.88 ms |
| D2H event intervals | 15.55 ms |
| Host synchronization, overlapping device work | 1.370 s |
| CPU retries and result replacement | 1.085 s |

Sampled optimizer peak working sets reached **374.51 MiB** in hybrid and **167.56 MiB** in CPU mode. These are process peaks observed during polling. Device memory figures above cover the allocated query/endpoint/summary arrays and exclude driver overhead.

Every timed solve retained 5,204,320 logical evaluations, 419 scheduling cache hits, and the tracked solution bytes. The GPU evaluated 1,204,224 queries (**23.14%** of the whole optimizer). With 213,245 CPU retries, the hybrid totals were **4,213,341 CPU calls** and **5,417,565 physical operations**. The strict CPU export check validated all 48 legs in each solve, with **177.19440349732923 days** and **five exceptions**.

All 126 PyKEP-build tests passed, including the Phase 8G and adaptive full CUDA replays. Both reproduced the reference query SHA-256 `11a9acc916fbd29f51dbdec6fd68f6e9cc99b84edeede704223b789d90afb8a4` and the solution SHA-256 `68d90c0dcaa7cd9c8aa4253fc44f21feb1b0a4ea407f6462364f40013060233c`. The separate full CPU replay, all 17 backend-off tests, and all six standalone CUDA regressions passed.
