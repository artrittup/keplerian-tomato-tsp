# Documentation index

## Start here

| Guide | Use it for |
| --- | --- |
| [Project overview](../README.md) | ESA objective, solver architecture, verified solutions, and benchmark summary |
| [Windows builds and dependencies](build-windows.md) | Pinned tools, Boost and PyKEP setup, and optional build choices |
| [End-to-end demonstration](project-demo.md) | Generate, strictly validate, export, play, and test a mission |
| [OpenGL interface](opengl-interface.md) | Viewer setup, controls, captures, and rendering measurements |
| [Packaging and verification](packaging.md) | Submission contents, scene checks, and owner decisions |
| [Third-party notices](../THIRD_PARTY_NOTICES.md) | Attribution, external terms, and redistribution scope |

## Algorithms and numerical evidence

| Topic | Documents |
| --- | --- |
| ESA orbital conventions and CPU correctness | [Orbital transfer design and parity](orbital-transfer-design.md) |
| Production CPU pipeline and fixture | [CPU baseline](cpu-baseline.md) · [Tracing and performance methodology](cpu-benchmarking.md) |
| GPU integration and optimizer performance | [Hybrid CUDA optimizer](cuda-optimizer.md) · [Phase 8H authoritative comparison](cuda-optimizer-performance.md) |
| CUDA toolchain, kernels and replay qualification | [Toolchain setup](cuda-smoke-test.md) · [Batch interface](orbital-batch.md) · [Propagation](cuda-propagation.md) · [Lambert](cuda-lambert.md) · [Combined transfer evaluation](cuda-transfer.md) |
| Physical export and playback | [OpenGL dependency setup](opengl-setup.md) · [Orbit export](opengl-orbits.md) · [Transfer reconstruction and scene format](opengl-transfers.md) · [Mission timeline and interpolation](opengl-playback.md) |

## Development history and research

- [CPU search and optimization design](cpu-optimization-design.md) records beam search, graph search, and transfer-window investigations.
- [Literature review and fixed-order experiments](optimization-literature-review.md) covers the published methods, ESA-order scheduling comparison, and route assembly work that led to the CPU baseline.
- [Research commands](research-tools.md) keeps the executable examples for the experiments and batch tools.
- [Original CUDA development plan](cuda-development-plan.md) records the initial design and toolchain decisions.

The phase reports preserve the build names, measurements, and generated artifact paths used at the time. For a fresh setup, start with the current Windows and demo guides. Recreate historical traces, endpoint data, and captures under ignored paths using the report's generation steps.
