#include "Core/appSettings.h"
#include "LLM/LLamaCPP/ggufModel.h"
#include "LLM/LLamaCPP/llamaCppServerProcess.h"
#include "Resources/resourcePlanner.h"
#include "testSupport.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace
{
using revia::llm::InspectGgufModel;
using revia::tests::Check;

constexpr std::uint64_t MiB = 1024ull * 1024ull;

struct Tensor
{
    std::string name;
    std::uint64_t bytes = 0;
};

template <typename Number>
void Put(std::string& out, const Number value)
{
    out.append(reinterpret_cast<const char*>(&value), sizeof(value));
}

void PutText(std::string& out, const std::string& text)
{
    Put<std::uint64_t>(out, text.size());
    out += text;
}

// A header with every kind of value a real one holds, then room for the tensors. The file is
// extended rather than written, so the sizes can be a model's without the disk space.
std::string Header(const std::vector<Tensor>& tensors)
{
    std::string out = "GGUF";
    Put<std::uint32_t>(out, 3);
    Put<std::uint64_t>(out, tensors.size());
    Put<std::uint64_t>(out, 4);
    PutText(out, "general.architecture");
    Put<std::uint32_t>(out, 8);
    PutText(out, "example");
    PutText(out, "example.expert_count");
    Put<std::uint32_t>(out, 4);
    Put<std::uint32_t>(out, 256);
    PutText(out, "tokenizer.ggml.tokens");
    Put<std::uint32_t>(out, 9);
    Put<std::uint32_t>(out, 8);
    Put<std::uint64_t>(out, 3);
    for (const std::string token : {"a", "bc", "def"})
        PutText(out, token);
    PutText(out, "tokenizer.ggml.token_type");
    Put<std::uint32_t>(out, 9);
    Put<std::uint32_t>(out, 5);
    Put<std::uint64_t>(out, 3);
    for (int index = 0; index < 3; ++index)
        Put<std::int32_t>(out, 1);
    std::uint64_t offset = 0;
    for (const auto& tensor : tensors)
    {
        PutText(out, tensor.name);
        Put<std::uint32_t>(out, 2);
        Put<std::uint64_t>(out, 8);
        Put<std::uint64_t>(out, 8);
        Put<std::uint32_t>(out, 0);
        Put<std::uint64_t>(out, offset);
        offset += tensor.bytes;
    }
    return out;
}

std::filesystem::path Model(const std::filesystem::path& path, const std::vector<Tensor>& tensors)
{
    const std::string header = Header(tensors);
    std::uint64_t bytes = header.size();
    for (const auto& tensor : tensors)
        bytes += tensor.bytes;
    std::ofstream(path, std::ios::binary) << header;
    std::filesystem::resize_file(path, bytes);
    return path;
}

void TestAModelIsMeasuredByWhereItsWeightsCanLive(const std::filesystem::path& root)
{
    const auto plain = InspectGgufModel(Model(root / "plain.gguf", {{"token_embd.weight", MiB}, {"blk.0.attn_q.weight", 2 * MiB}}));
    Check(plain.described && !plain.MixtureOfExperts() && plain.GpuBytes() == plain.totalBytes, "An ordinary model was given experts.");

    const auto first = Model(root / "big-00001-of-00002.gguf",
        {{"token_embd.weight", 3 * MiB}, {"blk.0.ffn_up_exps.weight", 20 * MiB}, {"blk.0.ffn_gate_inp.weight", MiB}});
    const auto alone = InspectGgufModel(first);
    Check(!alone.described && alone.expertBytes == 0 && alone.totalBytes > 24 * MiB, "A split model with a part missing was reported as whole.");
    Model(root / "big-00002-of-00002.gguf", {{"per_layer_token_embd.weight", 11 * MiB}});
    const auto split = InspectGgufModel(first);
    Check(split.described && split.parts.size() == 2 && split.expertBytes == 20 * MiB && split.onDemandBytes == 11 * MiB,
        "A split model's experts or lookup table were miscounted.");
    Check(split.GpuBytes() >= 4 * MiB && split.GpuBytes() < 5 * MiB, "The part that needs the GPU is wrong.");
}

void TestADamagedHeaderIsNotBelieved(const std::filesystem::path& root)
{
    Check(!InspectGgufModel(root / "absent.gguf").described && InspectGgufModel(root / "absent.gguf").totalBytes == 0, "A missing model had a size.");
    const std::string good = Header({{"blk.0.ffn_up_exps.weight", MiB}});
    for (std::size_t length = 0; length < good.size(); length += 7)
    {
        std::ofstream(root / "cut.gguf", std::ios::binary) << good.substr(0, length);
        const auto cut = InspectGgufModel(root / "cut.gguf");
        Check(!cut.described && cut.totalBytes == length && cut.expertBytes == 0, "A header cut short was believed.");
    }
    // Lengths and counts far past the end of the file.
    std::string wild = good;
    for (std::size_t at = 8; at < 24; ++at)
        wild[at] = static_cast<char>(0xff);
    std::ofstream(root / "wild.gguf", std::ios::binary) << wild;
    Check(!InspectGgufModel(root / "wild.gguf").described, "An impossible tensor count was believed.");
}

void TestExpertsDoNotPushTheChatModelOntoTheVoiceCard(const std::filesystem::path& root)
{
    appSettings settings;
    settings.llm.contextSize = 8192;
    settings.llm.bVisionEnabled = false;
    settings.llm.modelPath = Model(root / "moe.gguf", {{"output.weight", 26 * MiB}, {"blk.0.ffn_up_exps.weight", 400 * MiB}}).string();
    const auto need = revia::resources::EstimateResourceRequirements(settings, true);
    Check(need.chatWorkingSetMiB >= 1050 && need.chatWorkingSetMiB <= 1051, "The experts were counted as GPU memory.");

    // Scaled down, so the test needs no disk space: after the reserve each card has about
    // 1,200 MiB, which holds the model but not the model and its experts.
    revia::resources::HardwareInventory hardware;
    hardware.exactBackendDevices = true;
    hardware.logicalProcessors = 24;
    hardware.totalSystemMemoryMiB = hardware.availableSystemMemoryMiB = 96000;
    for (const int ordinal : {0, 1})
    {
        revia::resources::GpuDevice device;
        device.backendId = "CUDA" + std::to_string(ordinal);
        device.ordinal = ordinal;
        device.totalMemoryMiB = device.freeMemoryMiB = need.baseGpuReserveMiB + (ordinal == 0 ? 1250 : 1150);
        hardware.gpus.push_back(device);
    }
    const auto plan = revia::resources::PlanResources(hardware, settings.resources, need);
    Check(plan.chatDevice == "CUDA0" && plan.chatSplitMode == "none", "A mixture-of-experts model was spread over both cards.");

    settings.llm.bExpertCache = true;
    revia::resources::ApplyResourcePlan(plan, settings);
    auto arguments = BuildLlamaServerArguments(settings.llm, false, "", "");
    const auto given = [&arguments](const char* option) { return std::find(arguments.begin(), arguments.end(), option) != arguments.end(); };
    Check(given("--moe-cache-fit") && !given("--load-mode"), "The expert cache was not asked for, or its load mode was fixed for it.");
    settings.llm.bExpertCache = false;
    revia::resources::ApplyResourcePlan(plan, settings);
    arguments = BuildLlamaServerArguments(settings.llm, false, "", "");
    Check(!given("--moe-cache-fit") && given("--load-mode"), "A server that may not know the option was given it.");
}
}

void RunModelFileTests()
{
    const auto root = std::filesystem::temp_directory_path() / "revia-model-file-tests";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    TestAModelIsMeasuredByWhereItsWeightsCanLive(root);
    TestADamagedHeaderIsNotBelieved(root);
    TestExpertsDoNotPushTheChatModelOntoTheVoiceCard(root);
    std::filesystem::remove_all(root);
    std::cout << "Model file checks passed: split models, experts, damaged headers and placement.\n";
}
