#pragma once

#include "CpuOracleAbi.hpp"

#define NOMINMAX
#include <windows.h>

#include <filesystem>
#include <stdexcept>
#include <string>

namespace cuda_transfer
{
class OracleModule
{
public:
    explicit OracleModule(const std::filesystem::path &dll)
        : library_(LoadLibraryExW(std::filesystem::absolute(dll).make_preferred().c_str(), nullptr,
                                  LOAD_WITH_ALTERED_SEARCH_PATH))
    {
        if (!library_) { throw std::runtime_error("Could not load the UCRT64 CPU oracle, Windows error " +
                                                   std::to_string(GetLastError())); }
        open = reinterpret_cast<OpenOracle>(GetProcAddress(library_, "kttsp_open_v1"));
        close = reinterpret_cast<CloseOracle>(GetProcAddress(library_, "kttsp_close_v1"));
        evaluate = reinterpret_cast<EvaluateOracle>(GetProcAddress(library_, "kttsp_evaluate_v1"));
        if (!open || !close || !evaluate)
        {
            FreeLibrary(library_);
            throw std::runtime_error("CPU oracle DLL has incompatible ABI");
        }
    }
    ~OracleModule() { FreeLibrary(library_); }
    OracleModule(const OracleModule &) = delete;
    OracleModule &operator=(const OracleModule &) = delete;
    OpenOracle open;
    CloseOracle close;
    EvaluateOracle evaluate;
private:
    HMODULE library_;
};

class OracleClient
{
public:
    OracleClient(const OracleModule &module, const std::vector<orbit::Elements> &orbits, Limits limits)
        : module_(module)
    {
        if (orbits.size() > UINT32_MAX || module_.open(orbits.data(), static_cast<std::uint32_t>(orbits.size()),
                                                     &limits, &context_) != 0)
        {
            throw std::runtime_error("CPU oracle rejected the instance");
        }
    }
    ~OracleClient() { module_.close(context_); }
    OracleClient(const OracleClient &) = delete;
    OracleClient &operator=(const OracleClient &) = delete;

    void evaluate(const TransferBatchQuery *queries, Reference *answers, std::size_t count, bool audit = false) const
    {
        if (count > UINT32_MAX ||
            module_.evaluate(context_, queries, answers, static_cast<std::uint32_t>(count), audit ? 1u : 0u) != 0)
        {
            throw std::runtime_error("CPU oracle batch failed");
        }
    }
private:
    const OracleModule &module_;
    void *context_ = nullptr;
};
}
