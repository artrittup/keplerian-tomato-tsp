#include <cuda_runtime.h>

#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>

namespace
{
void checkCuda(cudaError_t result, const char *operation)
{
    if (result != cudaSuccess)
    {
        throw std::runtime_error(std::string(operation) + " failed with " + cudaGetErrorString(result));
    }
}

class DeviceBuffer
{
public:
    explicit DeviceBuffer(std::size_t bytes) { checkCuda(cudaMalloc(&address_, bytes), "cudaMalloc"); }
    ~DeviceBuffer() { cudaFree(address_); }
    DeviceBuffer(const DeviceBuffer &) = delete;
    DeviceBuffer &operator=(const DeviceBuffer &) = delete;

    double *get() const { return static_cast<double *>(address_); }

private:
    void *address_ = nullptr;
};

int selectAdaDevice()
{
    int count = 0;
    checkCuda(cudaGetDeviceCount(&count), "cudaGetDeviceCount");
    std::cout << "CUDA devices " << count << '\n';
    for (int device = 0; device < count; ++device)
    {
        cudaDeviceProp properties{};
        checkCuda(cudaGetDeviceProperties(&properties, device), "cudaGetDeviceProperties");
        if (properties.major == 8 && properties.minor == 9)
        {
            std::cout << "Selected " << properties.name << " (compute capability 8.9)\n";
            return device;
        }
    }
    throw std::runtime_error("No device with compute capability 8.9 found");
}

__global__ void affine(const double *input, double *output, int count)
{
    const int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i < count) { output[i] = 1.5 * input[i] - 1.0; }
}
}

int main()
{
    try
    {
        checkCuda(cudaSetDevice(selectAdaDevice()), "cudaSetDevice");
        int driver = 0;
        int runtime = 0;
        checkCuda(cudaDriverGetVersion(&driver), "cudaDriverGetVersion");
        checkCuda(cudaRuntimeGetVersion(&runtime), "cudaRuntimeGetVersion");
        std::cout << "CUDA driver API " << driver << ", runtime " << runtime << '\n';

        constexpr int count = 513;
        constexpr int blockSize = 128;
        constexpr int blocks = (count + blockSize - 1) / blockSize;
        constexpr auto bytes = count * sizeof(double);
        std::array<double, count> input{}, output{};
        for (int i = 0; i < count; ++i)
        {
            // These increments are exactly representable in binary64 and disappear in binary32.
            input[i] = 1.0 + std::ldexp(static_cast<double>(i + 1), -40);
        }

        const DeviceBuffer inputDevice(bytes), outputDevice(bytes);
        checkCuda(cudaMemcpy(inputDevice.get(), input.data(), bytes, cudaMemcpyHostToDevice), "host-to-device transfer");
        affine<<<blocks, blockSize>>>(inputDevice.get(), outputDevice.get(), count);
        checkCuda(cudaGetLastError(), "kernel launch");
        checkCuda(cudaDeviceSynchronize(), "kernel execution");
        checkCuda(cudaMemcpy(output.data(), outputDevice.get(), bytes, cudaMemcpyDeviceToHost), "device-to-host transfer");

        for (int i = 0; i < count; ++i)
        {
            const double expected = 0.5 + std::ldexp(3.0 * (i + 1), -41);
            if (output[i] != expected)
            {
                std::cerr << std::setprecision(17) << "Mismatch at element " << i
                          << ", expected " << expected << ", got " << output[i] << '\n';
                return 1;
            }
        }
        std::cout << "PASS " << count << " exact FP64 results after allocation, both transfers, and kernel execution\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << "CUDA smoke test failed. " << error.what() << '\n';
        return 1;
    }
}
