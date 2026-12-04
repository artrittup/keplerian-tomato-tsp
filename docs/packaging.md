# Packaging and final verification

## What belongs in the submission

Keep the optimizer and shared headers under `src/` and `include/`, the CUDA worker and kernels under `cuda/`, and the exporter, scene reader, timeline and viewer under `visualization/`. Keep experiments in `experiments/` and numerical generators, audits and timing drivers in `benchmarks/`. The ESA input, both distinct solution fixtures, transfer reference data, scripts, and historical measurement reports are part of the reproducible source tree. [Repository map](../README.md#repository-structure) · [Documentation index](README.md)

The tracked-file audit found no built binaries, scenes, binary traces, recordings, or logs. It found no source or evidence files that warranted deletion or relocation. The cleanup moved old command examples from the main README to the research guide and kept the original research code and measured results in place. `.gitignore` covers build trees, local dependency folders, traces, generated scenes, capture and recording formats, and logs. Keep any new generated material in `build/` or `results/`. [Research commands](research-tools.md)

After the owners approve the submission contents and applicable licenses, export the reviewed tracked revision. The archive command includes committed files from that revision. Package an optional exported scene, recording or viewer binary separately after review.

```powershell
New-Item -ItemType Directory -Force build/release | Out-Null
git archive --format=zip --prefix kttsp/ --output=build/release/kttsp-source.zip HEAD
Get-FileHash build/release/kttsp-source.zip -Algorithm SHA256
```

## Scene integrity

Keep the V2 scene format for the submission. The viewer checks magic, supported versions, record structure, sizes, chronology, classification, and nonfinite values. The strict exporter can independently reconstruct physical data, but the standalone parser cannot recognize every finite value change. A new embedded checksum would require changes to both the exporter and viewer and would still leave existing V1 and V2 scenes without a checksum. For a demonstration built from a verified export, a separately supplied SHA-256 value offers a useful packaging check and works with existing scenes.

In the PyKEP build, verify the scene against its original instance and solution before recording its digest. Share the expected digest independently of the scene and compare it before opening a copied file. Use a signed manifest only if a future distribution needs authenticated provenance.

```powershell
$exporter = './build/transfer-x64/visualization/kttsp_export_orbits.exe'
# Set $solution and $scene to the paths printed by the demo.
& $exporter verify-mission data/easy.kttsp $solution $scene
if ($LASTEXITCODE -ne 0) { throw 'Physical scene verification failed' }
(Get-FileHash -LiteralPath $scene -Algorithm SHA256).Hash
```

A deliberately altered finite trajectory sample was rejected by `verify-mission` in the end-to-end verification. The source snapshot and the production viewer use the existing scene readers. [Scene format](opengl-transfers.md#portable-scene-format) · [Completed verification](project-demo.md#final-verification)

## Clean-source verification

Fresh build directories were tested from a Git source export with the documented pinned dependency versions. Both demo modes reproduced the independent fixture byte for byte with 48 strict leg checks, five exceptions, and a final arrival of `177.19440349732923` days. Both generated the same V2 scene, and the exporter and standalone viewer also verified the alternate ESA-order schedule. The viewer suite ran with Windows-only PATH.

| Regression suite | Passed |
| --- | ---: |
| Dependency-free core | 17/17 |
| PyKEP-enabled optimizer and exporter, including three long parity replays | 130/130 |
| Standalone CUDA smoke, propagation, Lambert and combined evaluation | 6/6 |
| MSVC OpenGL build, including the core and timeline tests | 22/22 |
| Transfer reference, policy, and fixture checks with Boost and PyKEP rebuilt from the documented recipe | 3/3 |

The standalone propagation test used 163,239 CPU reference states regenerated from the fresh hybrid replay trace. The clean CPU and hybrid solution SHA-256 was `68d90c0dcaa7cd9c8aa4253fc44f21feb1b0a4ea407f6462364f40013060233c`. The V2 scene SHA-256 was `7c8c553905593aec75ccdb9e6ec49b25b22148cae0c6f7bff0f15d97a4a79af3`. These digests describe the verified toolchain and input. [Fresh build and demo procedure](project-demo.md)

## Submission decisions

The owners still need to select a license for the code they control and confirm the redistribution terms for the separately hosted ESA visit permutation. A PyKEP-linked binary distribution needs a GPL compliance review. A hybrid bundle also needs separate approval for how the CUDA runtime is obtained or redistributed. No binaries or third-party packages are needed in the source submission. [Licensing and attribution inventory](../THIRD_PARTY_NOTICES.md)

Phase 8H remains the optimizer performance reference. The final verification runs reproduce correctness. [Authoritative benchmark](cuda-optimizer-performance.md#ac-benchmark-results)
