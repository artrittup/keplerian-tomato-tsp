cmake_minimum_required(VERSION 3.20)

set(CMAKE_CUDA_ARCHITECTURES 89-real)
project(KttspCudaSmoke LANGUAGES CXX CUDA)

add_executable(cuda_smoke smoke.cu)
set_target_properties(cuda_smoke PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    CUDA_STANDARD 17
    CUDA_STANDARD_REQUIRED ON
    CUDA_EXTENSIONS OFF
    CUDA_RUNTIME_LIBRARY Shared
)
target_compile_options(cuda_smoke PRIVATE $<$<COMPILE_LANGUAGE:CUDA>:--fmad=false>)

include(CTest)
if(BUILD_TESTING)
    add_test(NAME cuda_smoke_fp64 COMMAND cuda_smoke)
endif()
