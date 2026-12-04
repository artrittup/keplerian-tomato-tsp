# Research tool commands

These optional Windows PowerShell commands retain the earlier README examples. Use the PyKEP-enabled C++17 Release build and matching UCRT64 runtime as for the production optimizer. The linked phase reports contain the original measurements and fuller reproduction procedures. [Windows dependency setup](build-windows.md) · [Documentation index](README.md)

## Orbital batch benchmark

Build `orbital_batch_benchmark` explicitly in the PyKEP-enabled build to replay a `KTTSPQ1` trace using the CPU batch interface. Use `--verify` to compare every result against a direct scalar call, or run paired `--scalar` and default batch measurements at the same size and call limit. [Batch interface, commands, and measurements](orbital-batch.md)

## Bounded beam-search experiment

From the repository root, run the backend-enabled executable with the same UCRT64 `PATH` as the build. Without `--beam-search`, the executable continues to parse and summarize the instance.

```powershell
./build/transfer-x64/keplerian_tsp.exe --beam-search --seed 0 --beam-width 4 --destinations 8 --samples 6 --max-evaluations 10000 --restarts 2
```

These are the defaults. The input defaults to `data/easy.kttsp` and can be set with `--input FILE`. Use `--policy strict` (default) or `--policy published` to select the existing Delta-V rules. The evaluation limit counts failed orbital calls and full validation. `--restarts` requests additional attempts when the budget permits. The report includes seed, starts, counters, runtime and the verified route if one is found. A run that finds no route within its limits still exits successfully. [CPU optimization design](cpu-optimization-design.md#phase-5c-beam-search)

Use `--timing stratified` to spread the short-window proposals across flight-duration bands. The original sampler remains the default (`--timing baseline`). Add `--diagnostics` for per-depth rejection and pruning counts and timing histograms. [Phase 5D comparison](cpu-optimization-design.md#phase-5d-timing-diagnostics)

Use `--timing hybrid` to combine broad sampling with deterministic refinement around low-Delta-V proposals. Set `--hybrid-refinement-percent` (default 25, range 0–99), `--hybrid-refinement-regions` (default 4 per prefix), and `--hybrid-exploration-percent` (default 25, range 0–100) to control the split. The latter sets the full-window share of the broad phase. The existing `--destinations` and `--samples` bound work per prefix, and `--hybrid-cache-capacity` caps exact cache entries (default 16,384). Add `--transfer-stats` to show the normal and exception split for either existing timing mode. Hybrid prints those counts automatically. [Phase 5K comparison and commands](cpu-optimization-design.md#phase-5k-hybrid-beam-timing)

Use `--selection temporal` to try arrival-bin selection and `--arrival-bin-days DAYS` to set the maximum bin width. The original ranking remains the default. `--diagnostics` includes the retained arrival distribution per depth. [Diversity benchmark](cpu-optimization-design.md#diversity-aware-beam-selection)

Use `--selection lookahead` for exact one-step continuation probes. Set `--lookahead-probes N` to cap probes per shortlisted prefix. All calls share the same orbital budget. [Lookahead experiment](cpu-optimization-design.md#constraint-guided-one-step-lookahead)

The `transfer_graph` library provides an exact, capacity-limited transfer cache and sparse graph storage. It can reconstruct a supplied path. [Graph and cache design](cpu-optimization-design.md#phase-5g-graph-and-cache-foundations)

## Bounded graph search

Graph search is opt-in and uses the same backend-enabled build and UCRT64 runtime. It can undo an earlier visit or timing decision, then try another stored edge. The parser remains the default when you pass no search flag.

```powershell
./build/transfer-x64/keplerian_tsp.exe --graph-search --input data/easy.kttsp --seed 7 --policy strict --max-evaluations 48048 --max-states 10000 --max-backtracks 10000 --max-edges 60048 --max-nodes 120145 --cache-capacity 60048 --destinations 24 --samples 16 --alternatives 12
```

The orbital cap includes independent validation of every reported complete route. The state and backtrack caps limit work on stored edges, which takes no orbital calls. Use `--policy published` for the existing published evaluator tolerance, `--start-tomato N` to fix a zero-based starting index, or `--graph-search --help` for all options.

At 48,000 matched actual calls on ESA easy, graph search reached 11, 16, and 16 tomatoes for seeds 0, 1, and 7. The stratified beam baseline reached 12 on each seed. Neither mode found a complete route. [Matched runs and reproduction commands](cpu-optimization-design.md#matched-esa-easy-experiment)

## Fixed-order scheduling experiment

The backend-enabled build includes `fixed_order_schedule`. It accepts an instance and an integer-only visit permutation. `data/easy.order` is the order from ESA's public easy example, with all timing fields withheld. The two schedulers share one discovery table and independently validate complete schedules with the strict policy.

```powershell
cmake --build build/transfer-x64 --target fixed_order_schedule
New-Item -ItemType Directory -Force build/phase6a | Out-Null
./build/transfer-x64/fixed-order/fixed_order_schedule.exe data/easy.kttsp data/easy.order --max-evaluations 4000000 --seed 0 --bands 32 --refinement-percent 50 --flight-scale 2 --cache-capacity 32768 --output-prefix build/phase6a/seed0
```

The verified seed-0 run produced complete schedules in **188.757 days** with normal-first greedy and **176.881 days** with earliest-arrival labels. Each method used 4,000,000 actual calls including independent validation. The executable reports per-pair coverage and exceptions used at every scheduled depth. [Phase 6A design and full results](optimization-literature-review.md#phase-6a-fixed-order-scheduling-experiment)

The seed-0 earliest-arrival fixture uses ESA's published visit order and timings independently generated by our scheduler. Only the regression test reads the stored schedule. It checks all 48 legs with the strict evaluator and verifies the completion time and five exceptions. [Fixture provenance and replay instructions](optimization-literature-review.md#seed-0-schedule-regression)

```powershell
cmake --build build/transfer-x64 --target fixed_order_tests
ctest --test-dir build/transfer-x64 -R '^fixed_order_seed0_reference$' --output-on-failure
```

## Permutation screening experiment

`permutation_screen` builds a shared table of strict transfer evidence from the instance. It scores ESA's reference order, one-move swap, insertion, and reversal neighbors, and randomly shuffled orders. The example uses seed `0`, a shared cap of `150528` orbital calls, `1000` trials per comparison group, and an eight-day sampled flight cap. Scores compare witnessed connections and local timing. Full feasibility and mission duration require a timed solution and strict evaluation. [Method and results](optimization-literature-review.md#phase-6b-permutation-screening)

```powershell
cmake --build build/transfer-x64 --target permutation_screen permutation_screen_tests
./build/transfer-x64/permutation-screen/permutation_screen.exe data/easy.kttsp data/easy.order 0 150528 1000 8
ctest --test-dir build/transfer-x64 -R '^permutation_screen_' --output-on-failure
```

## Directed fragment assembly experiment

`fragment_assemble` constructs complete orders from directed pair evidence. Its assembler starts with singleton fragments and can merge, insert, or split them within a fixed attempt and repair budget. Pass `-` in place of the reference order to omit the ESA-derived comparison groups. In this example, `16` caps repair splits per attempt, `0` disables unknown joins, `8` is the sampling flight cap in days, and `5` prints up to five unique shortlisted orders for separate scheduling. [Phase 6C design, results, and scheduling commands](optimization-literature-review.md#phase-6c-directed-fragment-assembly)

```powershell
cmake --build build/transfer-x64 --target fragment_assemble fragment_assembly_tests
./build/transfer-x64/fragment-assembly/fragment_assemble.exe data/easy.kttsp data/easy.order 0 1204224 1000 16 0 8 5
ctest --test-dir build/transfer-x64 -R '^fragment_assembly_' --output-on-failure
```
