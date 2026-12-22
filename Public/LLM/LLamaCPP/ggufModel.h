#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

namespace revia::llm
{

// What a GGUF model weighs, and which of that weight a GPU has to hold.
struct GgufModel
{
    // The model's files: one, or every part of a split model.
    std::vector<std::filesystem::path> parts;
    std::uint64_t totalBytes = 0;
    // Mixture-of-experts weights. A token uses a few of the experts in each layer, so
    // llama.cpp can keep them in system memory at a modest cost in speed.
    std::uint64_t expertBytes = 0;
    // Lookup tables llama.cpp reads from disk a row at a time.
    std::uint64_t onDemandBytes = 0;
    // The tensor lists were read. When false only totalBytes and parts are known.
    bool described = false;

    [[nodiscard]] bool MixtureOfExperts() const { return expertBytes > 0; }
    // The part that is slow anywhere but on the GPU.
    [[nodiscard]] std::uint64_t GpuBytes() const { return totalBytes - expertBytes - onDemandBytes; }
};

// Reads the headers only. `first` is the file the settings name; for a split model that is
// the -00001-of-0000N part, and the others are looked for beside it. A missing part, or a
// header that does not add up, leaves `described` false.
[[nodiscard]] GgufModel InspectGgufModel(const std::filesystem::path& first);

}
