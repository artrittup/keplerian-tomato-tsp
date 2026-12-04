# Windows build and dependency setup

The verified Release build uses CMake/CTest 4.4.4, Ninja 1.13.2 and C++17. The optimizer and exporter use MSYS2 UCRT64 GCC 16.1.0 with the PyKEP v2.6 C++ toolbox and Boost 1.74.0. The standalone CUDA worker uses x64 MSVC 19.50.35740, Windows SDK 10.0.26100.0 and CUDA Toolkit 13.3 Update 1. Keep separate CMake directories and use a GLFW package built with the viewer's compiler. [Demo and build commands](project-demo.md) · [Dependency notices](../THIRD_PARTY_NOTICES.md)

## Optimizer and scene exporter

Run in PowerShell from the repository root. The four paths are local configuration values. Prepare the packages using the next section if they are missing. The directory for Boost headers must contain the `boost` folder. Use the static Date_Time and Serialization libraries from the matching x64 UCRT64 toolchain. The PyKEP install prefix contains its CMake package. On Windows the build copies the matching PyKEP DLL next to executables that use it. UCRT64 runtime DLLs still need to be on PATH.

```powershell
$ucrt64 = '<MSYS2 UCRT64 directory>'
$pykepPrefix = '<PyKEP v2.6 install prefix>'
$boostInclude = '<directory containing Boost 1.74.0 headers>'
$boostLib = '<directory containing the x64 static Boost libraries>'
$env:Path = "$ucrt64/bin;$env:Path"

$ucrtToolchain = @(
    '-G', 'Ninja'
    "-DCMAKE_CXX_COMPILER:FILEPATH=$ucrt64/bin/g++.exe"
    '-DCMAKE_BUILD_TYPE=Release'
)
$boostOptions = @(
    '-DCMAKE_POLICY_DEFAULT_CMP0167=OLD'
    '-DBoost_NO_BOOST_CMAKE=ON'
    '-DBoost_NO_SYSTEM_PATHS=ON'
    '-DBoost_USE_STATIC_LIBS=ON'
    "-DBOOST_INCLUDEDIR:PATH=$boostInclude"
    "-DBOOST_LIBRARYDIR:PATH=$boostLib"
)

cmake -S . -B build/transfer-x64 @ucrtToolchain @boostOptions `
    "-DCMAKE_PREFIX_PATH:PATH=$pykepPrefix" -DKTTSP_ENABLE_TRANSFER_SOLVER=ON `
    -DKTTSP_ENABLE_ORBIT_EXPORTER=ON -DBUILD_TESTING=ON
cmake --build build/transfer-x64
ctest --test-dir build/transfer-x64 -LE long --output-on-failure
```

If Ninja is outside PATH, append `"-DCMAKE_MAKE_PROGRAM:FILEPATH=<path to ninja.exe>"` to `$ucrtToolchain`. For the parser and solution tests alone, configure a separate build with `KTTSP_ENABLE_TRANSFER_SOLVER=OFF` and both visualization options off. [Minimal build](../README.md#core-build)

## Prepare the pinned packages locally

The verified PyKEP source is tag `v2.6`, commit `23060c3574fcccc178c1db86705c7c3eff2b83e7`. Place its extracted source and the Boost 1.74.0 source under an ignored local directory. Prefer matching existing packages when available. The commands below reproduce the reduced installation used by the optimizer. The two-body and Lambert sources keep their upstream contents. [PyKEP source](https://github.com/esa/pykep/tree/v2.6) · [Boost 1.74.0 release](https://www.boost.org/releases/1.74.0/)

The pinned Boost package can be built with Boost.Build. The verified reduced build used the following CMake project because the original Boost bootstrap failed in an earlier Windows toolchain. Save the block as `build/deps/boost-build-source/CMakeLists.txt`. It reads the original Serialization source list and builds the Date_Time component required by this project.

```cmake
cmake_minimum_required(VERSION 3.10)
project(kttsp_boost_dependencies LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

file(READ "${BOOST_SOURCE}/libs/serialization/build/Jamfile.v2" serialization_jam)
string(REGEX MATCH "SOURCES[ \t]*=[^;]*" serialization_sources "${serialization_jam}")
string(REGEX REPLACE "^SOURCES[ \t]*=" "" serialization_sources "${serialization_sources}")
string(REGEX MATCHALL "[A-Za-z_0-9]+" serialization_names "${serialization_sources}")
list(LENGTH serialization_names serialization_count)
if(NOT serialization_count EQUAL 35)
    message(FATAL_ERROR "Unexpected Boost 1.74 Serialization source list")
endif()
foreach(name IN LISTS serialization_names)
    list(APPEND serialization_files "${BOOST_SOURCE}/libs/serialization/src/${name}.cpp")
endforeach()
add_library(boost_serialization STATIC ${serialization_files})
target_include_directories(boost_serialization PRIVATE "${BOOST_SOURCE}")
target_compile_options(boost_serialization PRIVATE -fvisibility=hidden -fvisibility-inlines-hidden -ftemplate-depth-255)

add_library(boost_date_time STATIC "${BOOST_SOURCE}/libs/date_time/src/gregorian/greg_month.cpp")
target_include_directories(boost_date_time PRIVATE "${BOOST_SOURCE}")
target_compile_definitions(boost_date_time PRIVATE DATE_TIME_INLINE)
```

```powershell
# Use the UCRT64 variables from the optimizer instructions above.
$boostInclude = (Resolve-Path build/deps/boost_1_74_0).Path
cmake -S build/deps/boost-build-source -B build/deps/boost-build @ucrtToolchain "-DBOOST_SOURCE:PATH=$boostInclude"
cmake --build build/deps/boost-build
$boostLib = (Resolve-Path build/deps/boost-build/lib).Path
# Recreate $boostOptions with the local $boostInclude and $boostLib values.
```

Use a separate copy of the PyKEP sources. In the pinned upstream `CMakeLists.txt`, remove the quoted `"${LIBSGP4_SRC_FILES}"` argument from the `add_library(keplerian_toolbox SHARED ...)` statement. The list holds `src/planet/tle.cpp` and seven bundled SGP4 sources. The KTTSP adapter uses the two-body and Lambert APIs and does not need those files. Keep a record of this build change if the resulting library is redistributed. [Upstream build file](https://github.com/esa/pykep/blob/23060c3574fcccc178c1db86705c7c3eff2b83e7/CMakeLists.txt)

```powershell
$pykepSource = '<local PyKEP v2.6 source copy>'
$pykepPrefix = Join-Path $PWD 'build/deps/pykep-prefix'
cmake -S $pykepSource -B build/deps/pykep-build @ucrtToolchain @boostOptions `
    "-DCMAKE_C_COMPILER:FILEPATH=$ucrt64/bin/gcc.exe" "-DCMAKE_INSTALL_PREFIX:PATH=$pykepPrefix" `
    "-DCMAKE_POLICY_VERSION_MINIMUM=3.5" -DPYKEP_BUILD_KEP_TOOLBOX=ON `
    -DPYKEP_BUILD_PYKEP=OFF -DPYKEP_BUILD_SPICE=OFF -DPYKEP_BUILD_TESTS=OFF
cmake --build build/deps/pykep-build
cmake --install build/deps/pykep-build
```

Use the resulting `$pykepPrefix` and Boost locations in the optimizer configure command. CMake 4's policy options support these older dependency projects. [Orbital numerical parity and pinned toolchain](orbital-transfer-design.md#verified-windows-environment)

## Optional builds

- **Hybrid CUDA.** Build `cuda/transfer` in an initialized MSVC x64 shell. Use the pinned NVIDIA toolkit and `sm_89` GPU for this reproduction. If the minimal Build Tools installation lacks `vcvarsall.bat`, the smoke-test guide describes the verified local host compiler layout. Build `kttsp_cpu_oracle` explicitly before enabling the standalone combined fixture test. [CUDA environment](cuda-smoke-test.md#configure-and-test-in-a-separate-shell) · [Worker and demo configuration](project-demo.md#build-in-fresh-directories)
- **OpenGL viewer.** Build with `KTTSP_ENABLE_OPENGL_VISUALIZATION=ON` and point CMake at GLFW 3.5.1, the GLAD 2.0.8 OpenGL 3.3 core loader, and optionally Dear ImGui 1.92.9b. The exporter belongs to the PyKEP build. The viewer can run with the optimizer, exporter, and CUDA absent. [GLFW and GLAD](opengl-setup.md#reproduce-on-windows) · [ImGui and scene playback](opengl-interface.md#build-and-run)
