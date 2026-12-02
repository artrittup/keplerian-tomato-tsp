# Phase 8B CUDA toolchain and smoke test

The CUDA smoke test lives in `cuda/smoke`. It has its own CMake project and uses MSVC and NVCC in a Windows x64 developer shell. The repository's root CMake project and CPU toolchain have separate build directories. [Phase 8A compatibility and design](cuda-development-plan.md)

## Install the pinned prerequisites

Use Visual Studio Build Tools 2026, MSVC v14.50 for x64, Windows 11 SDK 10.0.26100, and CUDA Toolkit 13.3 Update 1. NVIDIA's table lists MSVC 19.5x, Windows 11 25H2, and C++17. Driver 610.60 already exposes CUDA 13.3 on the RTX 4050 Laptop GPU. Reuse the existing CMake and Ninja. [NVIDIA Windows compiler support](https://docs.nvidia.com/cuda/archive/13.3.1/cuda-installation-guide-microsoft-windows/index.html#system-requirements) · [MSVC version mapping](https://learn.microsoft.com/en-us/cpp/overview/compiler-versions)

Save the Microsoft 18.12.1 Build Tools bootstrapper and NVIDIA 13.3.1 Windows network installer in an ignored directory such as `build/phase8b/installers/`. Verify their Authenticode signatures in PowerShell. Expected publishers are Microsoft Corporation and NVIDIA Corporation respectively. The Microsoft workload command adds the two explicit components and the workload's mandatory dependencies. [Microsoft Build Tools downloads](https://learn.microsoft.com/en-us/visualstudio/releases/2026/release-history) · [Build Tools component IDs](https://learn.microsoft.com/en-us/visualstudio/install/workload-component-id-vs-build-tools?view=visualstudio) · [NVIDIA installer archive](https://developer.nvidia.com/cuda-13-3-1-download-archive)

```powershell
$installers = 'build/phase8b/installers'
Get-AuthenticodeSignature "$installers/vs_BuildTools.exe", "$installers/cuda_13.3.1_windows_network.exe" |
    Select-Object Status, @{n='Publisher';e={$_.SignerCertificate.Subject}}
$buildTools = (Resolve-Path "$installers/vs_BuildTools.exe").Path
$msvc = Start-Process -FilePath $buildTools -Verb RunAs -Wait -PassThru -ArgumentList @(
    '--wait', '--passive', '--norestart',
    '--add', 'Microsoft.VisualStudio.Workload.VCTools',
    '--add', 'Microsoft.VisualStudio.Component.VC.14.50.18.0.x86.x64',
    '--add', 'Microsoft.VisualStudio.Component.Windows11SDK.26100'
)
$msvc.ExitCode
```

Use the normal Windows administrator approval flow. Exit code `3010` means Build Tools succeeded and requested a restart. The CUDA command selects the packages below and their installer dependencies. This release packages the Windows display driver separately. [Build Tools installer codes](https://learn.microsoft.com/en-us/visualstudio/install/use-command-line-parameters-to-install-visual-studio#error-codes) · [NVIDIA installer component list](https://docs.nvidia.com/cuda/archive/13.3.1/cuda-installation-guide-microsoft-windows/index.html#install-the-cuda-software)

```powershell
$cudaSetup = (Resolve-Path "$installers/cuda_13.3.1_windows_network.exe").Path
$cuda = Start-Process -FilePath $cudaSetup -Verb RunAs -Wait -PassThru -ArgumentList @(
    '-s', 'nvcc_13.3', 'nvvm_13.3', 'crt_13.3', 'cudart_13.3'
)
$cuda.ExitCode
```

| Installer | Verified SHA-256 |
| --- | --- |
| Microsoft Build Tools 18.12.1 | `6a3058c089e2564cac188178cf918d4cca106ea007f04c9f8bc52d7f5d7fe20f` |
| NVIDIA CUDA 13.3.1 Windows network installer | `0a4964db02d01a80f897605b0cb2c18fddaf277c44940a0f3436301a577b3c57` |

## Configure and test in a separate shell

On the verified Build Tools 18.12.1 install, `VsDevCmd.bat` initializes MSVC successfully, but the installed `VC\Auxiliary\Build` has no `vcvarsall.bat`. The pinned compiler compiled, linked and ran a Windows x64 C++17 probe. NVCC failed during host detection with `Host compiler targets unsupported OS`, both under CMake and when run directly with `--use-local-env`. In a controlled comparison, the same compiler path through a build-local directory junction failed until a `vcvarsall.bat` entry was present in that local layout.

For this missing-script case, create the following layout from PowerShell at the repository root. Use the same real toolset as the developer prompt. The local batch file exits with an error if run. `--use-local-env` uses the already initialized developer prompt, so NVCC only checks for the entry. This is a verified local workaround for the observed installation. It leaves the vendor files intact and uses NVCC's standard compiler checks. If your installation supplies a working script, skip this step and use the real compiler directory for `NVCC_HOST_DIR` below. [NVCC use-local-env](https://docs.nvidia.com/cuda/archive/13.3.1/cuda-compiler-driver-nvcc/index.html#use-local-env-use-local-env)

```powershell
$vs = '<Build Tools install>'
$toolsetVersion = '14.50.35717'
$toolset = Join-Path $vs "VC\Tools\MSVC\$toolsetVersion"
if (-not (Test-Path "$toolset\bin\Hostx64\x64\cl.exe" -PathType Leaf)) {
    throw "Pinned MSVC x64 compiler is missing: $toolset"
}
$hostLayout = Join-Path (Get-Location).Path 'build\phase8b\msvc-host'
$tools = Join-Path $hostLayout 'VC\Tools\MSVC'
$aux = Join-Path $hostLayout 'VC\Auxiliary\Build'
New-Item -ItemType Directory -Force $tools, $aux | Out-Null
New-Item -ItemType Junction -Path "$tools\$toolsetVersion" -Target $toolset -ErrorAction Stop | Out-Null
@'
@echo off
echo This layout requires an initialized x64 shell and NVCC --use-local-env. 1>&2
exit /b 87
'@ | Set-Content -Encoding ascii "$aux\vcvarsall.bat"
```

Open a separate Command Prompt at the repository root. Substitute the Build Tools installation, toolkit directory, and Ninja executable path. The host compiler and CUDA PATH changes apply to this shell only. The verified installation puts NVCC in `bin` and the CUDA runtime DLL in `bin\x64`.

```bat
call "<Build Tools install>\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 -winsdk=10.0.26100.0 -vcvars_ver=14.50
set "CUDA_PATH=<CUDA v13.3 install>"
set "NINJA=<path-to-existing-ninja.exe>"
set "CL_DIR=%VCToolsInstallDir%bin\Hostx64\x64"
set "NVCC_HOST_DIR=%CD%\build\phase8b\msvc-host\VC\Tools\MSVC\%VCToolsVersion%\bin\Hostx64\x64"
set "PATH=%NVCC_HOST_DIR%;%CUDA_PATH%\bin;%CUDA_PATH%\bin\x64;%PATH%"
where cl.exe
where nvcc.exe
set VCToolsVersion
set WindowsSDKVersion
nvcc --version
nvcc --list-gpu-code | findstr /x sm_89
cmake --version
"%NINJA%" --version
nvidia-smi --query-gpu=name,driver_version,compute_cap,memory.total --format=csv

cmake -S cuda/smoke -B build/phase8b/smoke -G Ninja ^
    "-DCMAKE_MAKE_PROGRAM:FILEPATH=%NINJA%" ^
    "-DCMAKE_CXX_COMPILER:FILEPATH=%CL_DIR%\cl.exe" ^
    "-DCMAKE_CUDA_COMPILER:FILEPATH=%CUDA_PATH%\bin\nvcc.exe" ^
    "-DCMAKE_CUDA_HOST_COMPILER:FILEPATH=%NVCC_HOST_DIR%\cl.exe" ^
    -DCMAKE_CUDA_FLAGS=--use-local-env ^
    -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build/phase8b/smoke
ctest --test-dir build/phase8b/smoke --output-on-failure -V
```

The smoke test selects an 8.9 device, checks two device allocations, copies inputs to the GPU, launches and synchronizes an affine kernel, and copies the outputs back. It checks all 513 FP64 outputs exactly. The inputs `1 + j × 2⁻⁴⁰` and expected outputs `0.5 + 3j × 2⁻⁴¹` are binary fractions. Rounding the inputs to FP32 would erase the increments and fail the comparison. [Smoke test source](../cuda/smoke/smoke.cu)

## Verified results on 24 November 2026

| Item | Result |
| --- | --- |
| Windows | Windows 11 Home 25H2 x64, build 26200.9974 |
| Visual Studio Build Tools | 2026 18.12.1 (installation version 18.12.12412.261), installer exit 3010. Testing completed before rebooting. |
| Host compiler and SDK | MSVC 14.50.35717, x64 `cl` 19.50.35740, Windows SDK 10.0.26100.0 |
| CUDA Toolkit | 13.3.1, installer exit 0. NVCC 13.3.73, CUDA runtime package 13.3.29. The driver and runtime API both reported `13030`. |
| Build tools | CMake and CTest 4.4.4, Ninja 1.13.2 |
| GPU | One RTX 4050 Laptop GPU, capability 8.9, 6,141 MiB, driver 610.60 before and after installation |
| Standalone Release build | CMake identified NVIDIA 13.3.73 with MSVC 19.50.35740. Ninja compiled native `sm_89` code and linked the executable. |
| GPU test | `cuda_smoke_fp64` passed, 1/1 CTest. Detection, allocation, transfers, launch, synchronization, and all 513 exact FP64 comparisons succeeded. |

## Verify the CPU baseline

Return to the original UCRT64 and MinGW CPU build environments. With the existing Phase 7C build directories and CPU DLLs on PATH as described in the README, run the following from the repository root. [CPU dependency setup](../README.md#windows-x64-build-with-transfersolver) · [CPU baseline and fixture provenance](cpu-baseline.md)

```powershell
ctest --test-dir build/phase7c/x64 --output-on-failure
ctest --test-dir build/phase7c/core --output-on-failure
.\build\phase7c\x64\cpu-baseline\cpu_baseline.exe validate data/easy.kttsp tests/fixtures/cpu-easy-fragment-seed7-earliest.sol
```

After installation, the PyKEP build passed **112/112** tests and the backend-off build passed **12/12**. The validator independently recomputed all 48 legs under the strict policy and returned five exceptions and **177.19440349732923 mission days**. The CPU executables, PyKEP DLL, ESA input and regression fixture matched their pre-install SHA-256 hashes.
