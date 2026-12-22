#include "LLM/LLamaCPP/ggufModel.h"

#include <algorithm>
#include <fstream>
#include <optional>
#include <regex>
#include <string>

namespace revia::llm
{
namespace
{
// Far above any real model, and low enough that a damaged header cannot keep the reader busy.
constexpr std::uint64_t MaximumEntries = 4'000'000;
constexpr std::uint64_t MaximumNameBytes = 1024;
constexpr std::uint32_t StringType = 8;
constexpr std::uint32_t ArrayType = 9;

class Header
{
public:
    explicit Header(const std::filesystem::path& path, const std::uint64_t inputSize) : file(path, std::ios::binary), size(inputSize) {}

    template <typename Number>
    Number Read()
    {
        Number value{};
        file.read(reinterpret_cast<char*>(&value), sizeof(value));
        at += sizeof(value);
        return value;
    }
    void Skip(const std::uint64_t bytes)
    {
        if (at > size || bytes > size - at)
        {
            file.setstate(std::ios::failbit);
            return;
        }
        // Most skips are a token's few bytes; staying in the buffer is far quicker than a seek.
        if (bytes <= 4096)
            file.ignore(static_cast<std::streamsize>(bytes));
        else
            file.seekg(static_cast<std::streamoff>(bytes), std::ios::cur);
        at += bytes;
    }
    std::string Name()
    {
        const auto length = Read<std::uint64_t>();
        if (!Good() || length > MaximumNameBytes)
        {
            file.setstate(std::ios::failbit);
            return {};
        }
        std::string text(static_cast<std::size_t>(length), '\0');
        file.read(text.data(), static_cast<std::streamsize>(length));
        at += length;
        return text;
    }
    void SkipValue(const std::uint32_t type)
    {
        if (type == StringType)
            Skip(Read<std::uint64_t>());
        else if (type == ArrayType)
        {
            const auto element = Read<std::uint32_t>();
            const auto count = Read<std::uint64_t>();
            if (element == ArrayType || count > MaximumEntries)
                file.setstate(std::ios::failbit);
            else if (element == StringType)
                for (std::uint64_t index = 0; index < count && Good(); ++index)
                    Skip(Read<std::uint64_t>());
            else
                Skip(count * Width(element));
        }
        else
            Skip(Width(type));
    }
    [[nodiscard]] bool Good() const { return file.good(); }
    [[nodiscard]] std::uint64_t Position() const { return at; }

private:
    std::uint64_t Width(const std::uint32_t type)
    {
        switch (type)
        {
        case 0: case 1: case 7: return 1;
        case 2: case 3: return 2;
        case 4: case 5: case 6: return 4;
        case 10: case 11: case 12: return 8;
        default: file.setstate(std::ios::failbit); return 0;
        }
    }

    std::ifstream file;
    std::uint64_t size = 0;
    std::uint64_t at = 0;
};

struct Tensor
{
    std::uint64_t offset = 0;
    std::string name;
};

// Adds one file's experts and lookup tables to `model`. A tensor's size is the distance to
// the next one, so no table of quantization formats has to be kept up to date here.
bool AddPart(const std::filesystem::path& path, const std::uint64_t bytes, GgufModel& model)
{
    Header header(path, bytes);
    if (header.Read<std::uint32_t>() != 0x46554747u || header.Read<std::uint32_t>() < 2)
        return false;
    const auto tensorCount = header.Read<std::uint64_t>();
    const auto valueCount = header.Read<std::uint64_t>();
    if (!header.Good() || tensorCount > MaximumEntries || valueCount > MaximumEntries)
        return false;
    for (std::uint64_t index = 0; index < valueCount && header.Good(); ++index)
    {
        (void)header.Name();
        header.SkipValue(header.Read<std::uint32_t>());
    }
    std::vector<Tensor> tensors;
    for (std::uint64_t index = 0; index < tensorCount && header.Good(); ++index)
    {
        Tensor tensor;
        tensor.name = header.Name();
        const auto dimensions = header.Read<std::uint32_t>();
        if (dimensions > 8)
            return false;
        header.Skip(dimensions * sizeof(std::uint64_t) + sizeof(std::uint32_t));
        tensor.offset = header.Read<std::uint64_t>();
        tensors.push_back(std::move(tensor));
    }
    if (!header.Good())
        return false;
    const std::uint64_t dataBytes = bytes - std::min(bytes, header.Position());
    std::sort(tensors.begin(), tensors.end(), [](const Tensor& left, const Tensor& right) { return left.offset < right.offset; });
    std::uint64_t experts = 0, onDemand = 0;
    for (std::size_t index = 0; index < tensors.size(); ++index)
    {
        const std::uint64_t end = index + 1 < tensors.size() ? tensors[index + 1].offset : dataBytes;
        if (end > dataBytes || tensors[index].offset > end)
            return false;
        const std::string& name = tensors[index].name;
        if (name.find("_exps") != std::string::npos)
            experts += end - tensors[index].offset;
        else if (name == "per_layer_token_embd.weight")
            onDemand += end - tensors[index].offset;
    }
    model.expertBytes += experts;
    model.onDemandBytes += onDemand;
    return true;
}

// Every part of the model `first` belongs to, in order; just `first` when it is not split.
std::vector<std::filesystem::path> PartsOf(const std::filesystem::path& first)
{
    static const std::regex split(R"(^(.+)-(\d{5})-of-(\d{5})\.gguf$)", std::regex::icase);
    const auto encoded = first.filename().u8string();
    const std::string name(encoded.begin(), encoded.end());
    std::smatch match;
    if (!std::regex_match(name, match, split))
        return {first};
    const int count = std::stoi(match[3].str());
    if (count < 1 || count > 999)
        return {first};
    std::vector<std::filesystem::path> parts;
    for (int part = 1; part <= count; ++part)
    {
        std::string number = std::to_string(part);
        number.insert(0, 5 - number.size(), '0');
        const std::string file = match[1].str() + "-" + number + "-of-" + match[3].str() + ".gguf";
        parts.push_back(first.parent_path() / std::filesystem::path(std::u8string(file.begin(), file.end())));
    }
    return parts;
}
}

GgufModel InspectGgufModel(const std::filesystem::path& first)
{
    GgufModel model;
    model.parts = PartsOf(first);
    bool complete = true;
    for (const auto& part : model.parts)
    {
        std::error_code error;
        const std::uint64_t bytes = std::filesystem::file_size(part, error);
        if (error)
        {
            complete = false;
            continue;
        }
        model.totalBytes += bytes;
        complete = complete && AddPart(part, bytes, model);
    }
    model.described = complete;
    if (!complete)
        model.expertBytes = model.onDemandBytes = 0;
    return model;
}

}
