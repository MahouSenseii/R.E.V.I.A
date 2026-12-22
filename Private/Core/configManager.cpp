#include "Agents/answerObligation.h"
#include "Core/appSettings.h"
#include "Core/profile.h"
#include "Improvement/improvementSettings.h"
#include "Intelligence/intelligenceSettings.h"
#include "Core/configManager.h"
#include "Core/settingsFileEditor.h"

#include <algorithm>
#include <cctype>
#include <exception>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <regex>
#include <stdexcept>


using json = nlohmann::json;

namespace
{
    // Profile JSON is hand-edited, so an enum spelled "Balanced" or "BALANCED" is the
    // same intent as "balanced".
    std::string Lowercase(std::string value)
    {
        std::transform(value.begin(), value.end(), value.begin(),
            [](const unsigned char character)
            {
                return static_cast<char>(std::tolower(character));
            });
        return value;
    }

    bool IsDeviceSelector(const std::string& value, const bool cudaOnly)
    {
        static const std::regex Common(
            R"(^(auto|auto-primary|auto-secondary|cpu|none)$)");
        static const std::regex Cuda(
            R"(^cuda:[0-9]+$)",
            std::regex_constants::icase);
        static const std::regex Backend(
            R"(^[a-z][a-z0-9_-]*[0-9]+$)",
            std::regex_constants::icase);
        return std::regex_match(value, Common) || std::regex_match(value, Cuda) ||
            (!cudaOnly && std::regex_match(value, Backend));
    }

    // The cache types llama-server's --cache-type-k/--cache-type-v accept. Empty keeps
    // its f16 default.
    bool IsKvCacheType(const std::string& value)
    {
        static const std::regex Types(R"(^(|f32|f16|bf16|q8_0|q4_0|q4_1|iq4_nl|q5_0|q5_1)$)");
        return std::regex_match(value, Types);
    }

    void ReadImageMinimum(const json& data, int& output)
    {
        if (!data.contains("imageMinTokens"))
            return;
        const auto& value = data["imageMinTokens"];
        if (!value.is_number_integer() || value < 0 || value > 4096)
            throw std::invalid_argument("imageMinTokens must be an integer from 0 through 4096.");
        output = value.get<int>();
    }

    // Zero keeps llama.cpp's default. The bounds catch typos rather than encode a tuned
    // value; a measured setting comes from a benchmark on the device it will run on.
    void ReadPromptBatch(const json& data, llmSettings& output)
    {
        const auto read = [&data](const char* key, int& target)
        {
            if (!data.contains(key))
                return;
            const auto& value = data[key];
            if (!value.is_number_integer() || value < 0 || value > 65536 || (value > 0 && value < 32))
                throw std::invalid_argument(std::string(key) + " must be 0 or an integer from 32 through 65536.");
            target = value.get<int>();
        };
        read("batchSize", output.batchSize);
        read("microBatchSize", output.microBatchSize);
        // llama.cpp silently shrinks a micro-batch to the batch. Refusing the pair keeps the
        // value that was asked for the value that runs.
        if (output.microBatchSize > 0 && (output.batchSize == 0 || output.microBatchSize > output.batchSize))
            throw std::invalid_argument("microBatchSize requires a batchSize at least as large.");
    }

    void ReadModelTier(const json& data, modelTierSettings& output)
    {
        ReadImageMinimum(data, output.imageMinTokens);
        if (data.contains("enabled"))
            output.bEnabled = data["enabled"].get<bool>();
        if (data.contains("host"))
            output.host = data["host"].get<std::string>();
        if (data.contains("port"))
            output.port = data["port"].get<int>();
        if (data.contains("modelName"))
            output.modelName = data["modelName"].get<std::string>();
        if (data.contains("modelPath"))
            output.modelPath = data["modelPath"].get<std::string>();
        if (data.contains("visionEnabled"))
            output.bVisionEnabled = data["visionEnabled"].get<bool>();
        if (data.contains("multimodalProjectorPath"))
            output.multimodalProjectorPath = data["multimodalProjectorPath"].get<std::string>();
        if (data.contains("contextSize"))
            output.contextSize = data["contextSize"].get<int>();
        if (data.contains("maxTokens"))
            output.maxTokens = data["maxTokens"].get<int>();
        if (data.contains("temperature"))
            output.temperature = data["temperature"].get<float>();
        if (data.contains("startupTimeoutSeconds"))
            output.startupTimeoutSeconds = data["startupTimeoutSeconds"].get<int>();
        if (data.contains("warmAtStartup"))
            output.bWarmAtStartup = data["warmAtStartup"].get<bool>();
        // Absent in every settings file written before on-demand residency existed, and
        // absent means off. A setting that changes when a model is present must be
        // asked for, never inherited by upgrading.
        if (data.contains("onDemand"))
            output.bOnDemand = data["onDemand"].get<bool>();
        if (data.contains("idleGraceSeconds"))
            output.idleGraceSeconds = data["idleGraceSeconds"].get<int>();
        if (data.contains("minimumResidencySeconds"))
            output.minimumResidencySeconds = data["minimumResidencySeconds"].get<int>();
    }

    // A whisper language code: "auto" or letters with optional dashes ("en", "pt-BR").
    // It reaches the CLI's command line, so nothing else is accepted.
    bool IsLanguageCode(const std::string& code)
    {
        return !code.empty() && code.size() <= 16 && std::isalpha(static_cast<unsigned char>(code.front())) != 0 &&
               std::all_of(code.begin(), code.end(), [](const unsigned char c) { return std::isalpha(c) != 0 || c == '-'; });
    }

    // Revia binds a server it starts to this host, and every private prompt and the
    // session's key go to it over plain HTTP. One it starts must stay on this machine.
    bool IsLoopbackHost(const std::string& host)
    {
        return host == "127.0.0.1" || host == "localhost" || host == "::1" || host == "[::1]";
    }

    bool IsValidModelTier(const modelTierSettings& tier)
    {
        if (tier.imageMinTokens < 0 || tier.imageMinTokens > 4096)
            return false;
        if (!tier.bEnabled)
            return true;
        return tier.host == "127.0.0.1" && tier.port > 0 && tier.port <= 65535 && !tier.modelName.empty() && !tier.modelPath.empty() &&
               tier.contextSize >= 512 && tier.contextSize <= 1048576 && tier.maxTokens >= 1 && tier.maxTokens <= 32768 &&
               tier.temperature >= 0.0F && tier.temperature <= 2.0F && tier.startupTimeoutSeconds >= 1 &&
               tier.startupTimeoutSeconds <= 600 && (!tier.bVisionEnabled || !tier.multimodalProjectorPath.empty());
    }
    }

configManager::configManager() = default;

configManager::configManager(std::string settingsFile, std::string profileDirectory, std::string neutralProfileDirectory)
    : settingsPath(std::filesystem::absolute(settingsFile).lexically_normal().string()),
      profilePath(std::filesystem::absolute(profileDirectory).lexically_normal().string()),
      neutralProfilePath(
          neutralProfileDirectory.empty() ? std::string{} : std::filesystem::absolute(neutralProfileDirectory).lexically_normal().string())
{
}

configManager::~configManager() = default;

namespace
{
// Reads one parsed settings document into outSettings and validates the result. A value of
// the wrong type, or a combination the runtime cannot use, fails the whole read.
bool ReadSettings(json& data, appSettings& outSettings)
{
    try
    {
        if (data.contains("activeProfile"))
        {
            outSettings.activeProfile = data["activeProfile"].get<std::string>();
        }

        if (data.contains("llm"))
        {
            const json& llmData = data["llm"];

            if (llmData.contains("backend"))
            {
                outSettings.llm.backend = llmData["backend"].get<std::string>();
            }

            if (llmData.contains("host"))
            {
                outSettings.llm.host = llmData["host"].get<std::string>();
            }

            if (llmData.contains("port"))
            {
                outSettings.llm.port = llmData["port"].get<int>();
            }

            if (llmData.contains("modelName"))
            {
                outSettings.llm.modelName = llmData["modelName"].get<std::string>();
            }
            if (llmData.contains("apiKey"))
            {
                outSettings.llm.apiKey = llmData["apiKey"].get<std::string>();
            }

            if (llmData.contains("autoStartServer"))
            {
                outSettings.llm.bAutoStartServer = llmData["autoStartServer"].get<bool>();
            }

            if (llmData.contains("serverExecutable"))
            {
                outSettings.llm.serverExecutable = llmData["serverExecutable"].get<std::string>();
            }

            if (llmData.contains("modelPath"))
            {
                outSettings.llm.modelPath = llmData["modelPath"].get<std::string>();
            }

            if (llmData.contains("autoTune"))
            {
                outSettings.llm.bAutoTune = llmData["autoTune"].get<bool>();
            }

            if (llmData.contains("autoFitTargetMiB"))
            {
                outSettings.llm.autoFitTargetMiB = llmData["autoFitTargetMiB"].get<int>();
            }

            if (llmData.contains("contextSize"))
            {
                outSettings.llm.contextSize = llmData["contextSize"].get<int>();
            }

            if (llmData.contains("kvCacheType"))
            {
                outSettings.llm.kvCacheType = llmData["kvCacheType"].get<std::string>();
            }
            if (llmData.contains("expertCache"))
            {
                outSettings.llm.bExpertCache = llmData["expertCache"].get<bool>();
            }
            ReadPromptBatch(llmData, outSettings.llm);

            if (llmData.contains("parallelRequests"))
            {
                outSettings.llm.parallelRequests = llmData["parallelRequests"].get<int>();
            }

            if (llmData.contains("startupTimeoutSeconds"))
            {
                outSettings.llm.startupTimeoutSeconds = llmData["startupTimeoutSeconds"].get<int>();
            }

            if (llmData.contains("shutdownServerOnExit"))
            {
                outSettings.llm.bShutdownServerOnExit = llmData["shutdownServerOnExit"].get<bool>();
            }
            if (llmData.contains("visionEnabled"))
            {
                outSettings.llm.bVisionEnabled = llmData["visionEnabled"].get<bool>();
            }
            ReadImageMinimum(llmData, outSettings.llm.imageMinTokens);
            if (llmData.contains("multimodalProjectorPath"))
            {
                outSettings.llm.multimodalProjectorPath = llmData["multimodalProjectorPath"].get<std::string>();
            }
            if (llmData.contains("mediaPath"))
            {
                outSettings.llm.mediaPath = llmData["mediaPath"].get<std::string>();
            }

            if (llmData.contains("temperature"))
            {
                outSettings.llm.temperature = llmData["temperature"].get<float>();
            }

            if (llmData.contains("autoMaxTokens"))
            {
                outSettings.llm.bAutoMaxTokens = llmData["autoMaxTokens"].get<bool>();
            }

            if (llmData.contains("maxTokens"))
            {
                outSettings.llm.maxTokens = llmData["maxTokens"].get<int>();
            }

            if (llmData.contains("thinkingTokens"))
            {
                outSettings.llm.thinkingTokens = llmData["thinkingTokens"].get<int>();
            }

            if (llmData.contains("stablePromptPrefix"))
            {
                outSettings.llm.bStablePromptPrefix = llmData["stablePromptPrefix"].get<bool>();
            }

            if (llmData.contains("cloud") && llmData["cloud"].is_object())
            {
                // There is deliberately no key field: the key is read from the named
                // environment variable when a request is made, and an "apiKey" written
                // here is ignored.
                const json& cloudData = llmData["cloud"];
                auto& cloud = outSettings.llm.cloud;
                cloud.bEnabled = cloudData.value("enabled", cloud.bEnabled);
                cloud.provider = cloudData.value("provider", cloud.provider);
                cloud.baseUrl = cloudData.value("baseUrl", cloud.baseUrl);
                cloud.model = cloudData.value("model", cloud.model);
                cloud.apiKeyEnvironmentVariable = cloudData.value("apiKeyEnvironmentVariable", cloud.apiKeyEnvironmentVariable);
                cloud.useFor = cloudData.value("useFor", cloud.useFor);
                cloud.maxTokens = cloudData.value("maxTokens", cloud.maxTokens);
                cloud.timeoutSeconds = cloudData.value("timeoutSeconds", cloud.timeoutSeconds);
            }
        }

        if (data.contains("intelligence"))
        {
            const json& intelligenceData = data["intelligence"];
            if (intelligenceData.contains("enabled"))
            {
                outSettings.intelligence.bEnabled =
                    intelligenceData["enabled"].get<bool>();
            }
            if (intelligenceData.contains("fast"))
                ReadModelTier(intelligenceData["fast"], outSettings.intelligence.fast);
            if (intelligenceData.contains("expert"))
                ReadModelTier(intelligenceData["expert"], outSettings.intelligence.expert);
        }

        if (data.contains("embedding"))
        {
            const json& embeddingData = data["embedding"];
            if (embeddingData.contains("enabled"))
            {
                outSettings.embedding.bEnabled = embeddingData["enabled"].get<bool>();
            }
            if (embeddingData.contains("host"))
            {
                outSettings.embedding.host = embeddingData["host"].get<std::string>();
            }
            if (embeddingData.contains("port"))
            {
                outSettings.embedding.port = embeddingData["port"].get<int>();
            }
            if (embeddingData.contains("modelName"))
            {
                outSettings.embedding.modelName = embeddingData["modelName"].get<std::string>();
            }
            if (embeddingData.contains("apiKey"))
            {
                outSettings.embedding.apiKey = embeddingData["apiKey"].get<std::string>();
            }
            if (embeddingData.contains("autoStartServer"))
            {
                outSettings.embedding.bAutoStartServer = embeddingData["autoStartServer"].get<bool>();
            }
            if (embeddingData.contains("serverExecutable"))
            {
                outSettings.embedding.serverExecutable = embeddingData["serverExecutable"].get<std::string>();
            }
            if (embeddingData.contains("modelPath"))
            {
                outSettings.embedding.modelPath = embeddingData["modelPath"].get<std::string>();
            }
            if (embeddingData.contains("contextSize"))
            {
                outSettings.embedding.contextSize = embeddingData["contextSize"].get<int>();
            }
            if (embeddingData.contains("parallelRequests"))
            {
                outSettings.embedding.parallelRequests = embeddingData["parallelRequests"].get<int>();
            }
            if (embeddingData.contains("startupTimeoutSeconds"))
            {
                outSettings.embedding.startupTimeoutSeconds =
                    embeddingData["startupTimeoutSeconds"].get<int>();
            }
            if (embeddingData.contains("shutdownServerOnExit"))
            {
                outSettings.embedding.bShutdownServerOnExit =
                    embeddingData["shutdownServerOnExit"].get<bool>();
            }
            if (embeddingData.contains("pooling"))
            {
                outSettings.embedding.pooling = embeddingData["pooling"].get<std::string>();
            }
            if (embeddingData.contains("device"))
            {
                outSettings.embedding.device = embeddingData["device"].get<std::string>();
            }
            if (embeddingData.contains("queryPrefix"))
            {
                outSettings.embedding.queryPrefix = embeddingData["queryPrefix"].get<std::string>();
            }
            if (embeddingData.contains("documentPrefix"))
            {
                outSettings.embedding.documentPrefix =
                    embeddingData["documentPrefix"].get<std::string>();
            }
        }

        // A missing optional block disables this worker on reload as well as first startup.
        outSettings.memoryReranker = {};
        if (data.contains("memoryReranker"))
        {
            const json& reranker = data["memoryReranker"];
            const auto validInteger = [&](const char* field, int maximum)
            {
                const auto value = reranker.find(field);
                return value == reranker.end() ||
                       (value->is_number_integer() && *value >= 1 && *value <= maximum);
            };
            // Validate before conversion: JSON numbers can otherwise truncate or wrap into range.
            if (!validInteger("cpuThreads", 16) || !validInteger("timeoutMs", 10000) ||
                !validInteger("startupTimeoutMs", 120000))
                return false;
            outSettings.memoryReranker.enabled = reranker.value("enabled", false);
            outSettings.memoryReranker.pythonExecutable = reranker.value("pythonExecutable", "ThirdParty/MemoryReranker/.venv/Scripts/python.exe");
            outSettings.memoryReranker.workerScript = reranker.value("workerScript", "Tools/Workers/memory_reranker.py");
            outSettings.memoryReranker.modelDirectory = reranker.value("modelDirectory", "Models/MemoryReranker/ms-marco-MiniLM-L6-v2");
            outSettings.memoryReranker.cpuThreads = reranker.value("cpuThreads", 4);
            outSettings.memoryReranker.timeoutMs = reranker.value("timeoutMs", 1000);
            outSettings.memoryReranker.startupTimeoutMs = reranker.value("startupTimeoutMs", 30000);
        }

        outSettings.memoryNli = {};
        if (data.contains("memoryNli"))
        {
            const json& nli = data["memoryNli"];
            if (!nli.is_object())
                return false;
            const auto validInteger = [&](const char* field, int maximum)
            {
                const auto value = nli.find(field);
                return value == nli.end() ||
                       (value->is_number_integer() && *value >= 1 && *value <= maximum);
            };
            if (!validInteger("cpuThreads", 8) || !validInteger("timeoutMs", 10000) ||
                !validInteger("startupTimeoutMs", 120000))
                return false;
            outSettings.memoryNli.enabled = nli.value("enabled", false);
            outSettings.memoryNli.pythonExecutable = nli.value("pythonExecutable", "ThirdParty/MemoryReranker/.venv/Scripts/python.exe");
            outSettings.memoryNli.workerScript = nli.value("workerScript", "Tools/Workers/memory_nli.py");
            outSettings.memoryNli.modelDirectory = nli.value("modelDirectory", "Models/MemoryNli/nli-deberta-v3-small");
            outSettings.memoryNli.cpuThreads = nli.value("cpuThreads", 2);
            outSettings.memoryNli.timeoutMs = nli.value("timeoutMs", 2000);
            outSettings.memoryNli.startupTimeoutMs = nli.value("startupTimeoutMs", 30000);
            if (outSettings.memoryNli.enabled && (outSettings.memoryNli.pythonExecutable.empty() ||
                outSettings.memoryNli.workerScript.empty() || outSettings.memoryNli.modelDirectory.empty()))
                return false;
        }

        if (data.contains("speech"))
        {
            const json& speechData = data["speech"];
            if (speechData.contains("enabled"))
            {
                outSettings.speech.bEnabled = speechData["enabled"].get<bool>();
            }
            if (speechData.contains("speakGreeting"))
            {
                outSettings.speech.bSpeakGreeting = speechData["speakGreeting"].get<bool>();
            }
            if (speechData.contains("backend"))
            {
                outSettings.speech.backend = speechData["backend"].get<std::string>();
            }
            if (speechData.contains("pythonExecutable"))
            {
                outSettings.speech.pythonExecutable =
                    speechData["pythonExecutable"].get<std::string>();
            }
            if (speechData.contains("qwenServiceScript"))
            {
                outSettings.speech.qwenServiceScript =
                    speechData["qwenServiceScript"].get<std::string>();
            }
            if (speechData.contains("qwenHost"))
            {
                outSettings.speech.qwenHost = speechData["qwenHost"].get<std::string>();
            }
            if (speechData.contains("qwenPort"))
            {
                outSettings.speech.qwenPort = speechData["qwenPort"].get<int>();
            }
            if (speechData.contains("qwenStartupTimeoutSeconds"))
            {
                outSettings.speech.qwenStartupTimeoutSeconds =
                    speechData["qwenStartupTimeoutSeconds"].get<int>();
            }
            if (speechData.contains("qwenRequestTimeoutSeconds"))
            {
                outSettings.speech.qwenRequestTimeoutSeconds =
                    speechData["qwenRequestTimeoutSeconds"].get<int>();
            }
            if (speechData.contains("qwenDevice"))
            {
                outSettings.speech.qwenDevice = speechData["qwenDevice"].get<std::string>();
            }
            if (speechData.contains("qwenDevices") && speechData["qwenDevices"].is_array())
            {
                outSettings.speech.qwenDevices.clear();
                for (const auto& device : speechData["qwenDevices"])
                {
                    if (device.is_string())
                    {
                        outSettings.speech.qwenDevices.push_back(device.get<std::string>());
                    }
                }
            }
            if (speechData.contains("qwenMaxWorkers"))
            {
                outSettings.speech.qwenMaxWorkers = speechData["qwenMaxWorkers"].get<int>();
            }
            if (speechData.contains("qwenPrefetchFragments"))
            {
                outSettings.speech.qwenPrefetchFragments =
                    speechData["qwenPrefetchFragments"].get<int>();
            }
            if (speechData.contains("qwenPhraseCharacters"))
            {
                outSettings.speech.qwenPhraseCharacters =
                    speechData["qwenPhraseCharacters"].get<int>();
            }
            if (speechData.contains("qwenFirstPhraseCharacters"))
            {
                outSettings.speech.qwenFirstPhraseCharacters =
                    speechData["qwenFirstPhraseCharacters"].get<int>();
            }
            if (speechData.contains("qwenParallelLongReplies"))
            {
                outSettings.speech.bQwenParallelLongReplies =
                    speechData["qwenParallelLongReplies"].get<bool>();
            }
            if (speechData.contains("qwenLowLatencyPhrase"))
            {
                outSettings.speech.bQwenLowLatencyPhrase =
                    speechData["qwenLowLatencyPhrase"].get<bool>();
            }
            if (speechData.contains("qwenCudaGraph"))
            {
                outSettings.speech.bQwenCudaGraph =
                    speechData["qwenCudaGraph"].get<bool>();
            }
            if (speechData.contains("qwenTalkerGraph"))
            {
                outSettings.speech.bQwenTalkerGraph =
                    speechData["qwenTalkerGraph"].get<bool>();
            }
            if (speechData.contains("qwenBatchReplyPhrases"))
            {
                outSettings.speech.bQwenBatchReplyPhrases =
                    speechData["qwenBatchReplyPhrases"].get<bool>();
            }
            if (speechData.contains("qwenMaxBatchPhrases"))
            {
                outSettings.speech.qwenMaxBatchPhrases =
                    speechData["qwenMaxBatchPhrases"].get<int>();
            }
            if (speechData.contains("qwenMaxBatchCharacters"))
            {
                outSettings.speech.qwenMaxBatchCharacters =
                    speechData["qwenMaxBatchCharacters"].get<int>();
            }
            if (speechData.contains("qwenDirectPcm"))
            {
                outSettings.speech.bQwenDirectPcm =
                    speechData["qwenDirectPcm"].get<bool>();
            }
            if (speechData.contains("qwenPrecomputeVoicePrompt"))
            {
                outSettings.speech.bQwenPrecomputeVoicePrompt =
                    speechData["qwenPrecomputeVoicePrompt"].get<bool>();
            }
            if (speechData.contains("qwenAttentionBackend"))
            {
                outSettings.speech.qwenAttentionBackend =
                    speechData["qwenAttentionBackend"].get<std::string>();
            }
            if (speechData.contains("qwenInputMode"))
            {
                outSettings.speech.qwenInputMode =
                    speechData["qwenInputMode"].get<std::string>();
            }
            if (speechData.contains("qwenMaxBufferedAudioMiB"))
            {
                outSettings.speech.qwenMaxBufferedAudioMiB =
                    speechData["qwenMaxBufferedAudioMiB"].get<int>();
            }
            if (speechData.contains("qwenMinimumFreeVramMiB"))
            {
                outSettings.speech.qwenMinimumFreeVramMiB =
                    speechData["qwenMinimumFreeVramMiB"].get<int>();
            }
            if (speechData.contains("qwenVoiceDesignModel"))
            {
                outSettings.speech.qwenVoiceDesignModel =
                    speechData["qwenVoiceDesignModel"].get<std::string>();
            }
            if (speechData.contains("qwenCloneModel"))
            {
                outSettings.speech.qwenCloneModel =
                    speechData["qwenCloneModel"].get<std::string>();
            }
            if (speechData.contains("voiceDataPath"))
            {
                outSettings.speech.voiceDataPath =
                    speechData["voiceDataPath"].get<std::string>();
            }
            if (speechData.contains("volume"))
            {
                outSettings.speech.volume = speechData["volume"].get<int>();
            }
            if (speechData.contains("rate"))
            {
                outSettings.speech.rate = speechData["rate"].get<int>();
            }
            if (speechData.contains("maxCharacters"))
            {
                outSettings.speech.maxCharacters = speechData["maxCharacters"].get<int>();
            }
            if (speechData.contains("maxQueuedUtterances"))
            {
                outSettings.speech.maxQueuedUtterances =
                    speechData["maxQueuedUtterances"].get<int>();
            }
        }

        if (data.contains("speechRecognition"))
        {
            const json& recognitionData = data["speechRecognition"];
            if (recognitionData.contains("enabled"))
            {
                outSettings.speechRecognition.bEnabled = recognitionData["enabled"].get<bool>();
            }
            if (recognitionData.contains("executable"))
            {
                outSettings.speechRecognition.executable =
                    recognitionData["executable"].get<std::string>();
            }
            if (recognitionData.contains("useServer"))
            {
                outSettings.speechRecognition.bUseServer =
                    recognitionData["useServer"].get<bool>();
            }
            if (recognitionData.contains("serverExecutable"))
            {
                outSettings.speechRecognition.serverExecutable =
                    recognitionData["serverExecutable"].get<std::string>();
            }
            if (recognitionData.contains("serverHost"))
            {
                outSettings.speechRecognition.serverHost =
                    recognitionData["serverHost"].get<std::string>();
            }
            if (recognitionData.contains("serverPort"))
            {
                outSettings.speechRecognition.serverPort =
                    recognitionData["serverPort"].get<int>();
            }
            if (recognitionData.contains("serverStartupTimeoutSeconds"))
            {
                outSettings.speechRecognition.serverStartupTimeoutSeconds =
                    recognitionData["serverStartupTimeoutSeconds"].get<int>();
            }
            if (recognitionData.contains("requestTimeoutSeconds"))
            {
                outSettings.speechRecognition.requestTimeoutSeconds =
                    recognitionData["requestTimeoutSeconds"].get<int>();
            }
            if (recognitionData.contains("modelPath"))
            {
                outSettings.speechRecognition.modelPath =
                    recognitionData["modelPath"].get<std::string>();
            }
            if (recognitionData.contains("language"))
            {
                outSettings.speechRecognition.language =
                    recognitionData["language"].get<std::string>();
            }
            if (recognitionData.contains("sampleRate"))
            {
                outSettings.speechRecognition.sampleRate = recognitionData["sampleRate"].get<int>();
            }
            if (recognitionData.contains("threads"))
            {
                outSettings.speechRecognition.threads = recognitionData["threads"].get<int>();
            }
            if (recognitionData.contains("useGpu"))
            {
                outSettings.speechRecognition.bUseGpu = recognitionData["useGpu"].get<bool>();
            }
            if (recognitionData.contains("device"))
            {
                outSettings.speechRecognition.device =
                    recognitionData["device"].get<std::string>();
            }
            if (recognitionData.contains("handsFree"))
            {
                outSettings.speechRecognition.bHandsFree =
                    recognitionData["handsFree"].get<bool>();
            }
            if (recognitionData.contains("microphoneDevice"))
            {
                outSettings.speechRecognition.microphoneDevice =
                    recognitionData["microphoneDevice"].get<std::string>();
            }
            if (recognitionData.contains("vadEnergyThreshold"))
            {
                outSettings.speechRecognition.vadEnergyThreshold =
                    recognitionData["vadEnergyThreshold"].get<int>();
            }
            if (recognitionData.contains("vadSpeechFrames"))
            {
                outSettings.speechRecognition.vadSpeechFrames =
                    recognitionData["vadSpeechFrames"].get<int>();
            }
            if (recognitionData.contains("vadSilenceMs"))
            {
                outSettings.speechRecognition.vadSilenceMs =
                    recognitionData["vadSilenceMs"].get<int>();
            }
            if (recognitionData.contains("minimumUtteranceMs"))
            {
                outSettings.speechRecognition.minimumUtteranceMs =
                    recognitionData["minimumUtteranceMs"].get<int>();
            }
            if (recognitionData.contains("maximumUtteranceSeconds"))
            {
                outSettings.speechRecognition.maximumUtteranceSeconds =
                    recognitionData["maximumUtteranceSeconds"].get<int>();
            }
            if (recognitionData.contains("requireWakeWord"))
            {
                outSettings.speechRecognition.bRequireWakeWord =
                    recognitionData["requireWakeWord"].get<bool>();
            }
            if (recognitionData.contains("wakeWords"))
            {
                outSettings.speechRecognition.wakeWords =
                    recognitionData["wakeWords"].get<std::vector<std::string>>();
            }
            if (recognitionData.contains("followUpSeconds"))
            {
                outSettings.speechRecognition.followUpSeconds =
                    recognitionData["followUpSeconds"].get<int>();
            }
        }

        if (data.contains("performance"))
        {
            const json& performanceData = data["performance"];
            if (performanceData.contains("enabled"))
                outSettings.performance.bEnabled = performanceData["enabled"].get<bool>();
            if (performanceData.contains("songLibraryPath"))
                outSettings.performance.songLibraryPath =
                    performanceData["songLibraryPath"].get<std::string>();
            if (performanceData.contains("interruptSongToSpeak"))
                outSettings.performance.bInterruptSongToSpeak =
                    performanceData["interruptSongToSpeak"].get<bool>();
            if (performanceData.contains("maxSongSeconds"))
                outSettings.performance.maxSongSeconds =
                    performanceData["maxSongSeconds"].get<int>();
            if (performanceData.contains("outputBufferMs"))
                outSettings.performance.outputBufferMs =
                    performanceData["outputBufferMs"].get<int>();
            if (performanceData.contains("instrumentalGain"))
                outSettings.performance.instrumentalGain =
                    performanceData["instrumentalGain"].get<double>();
            if (performanceData.contains("vocalGain"))
                outSettings.performance.vocalGain =
                    performanceData["vocalGain"].get<double>();
        }

        if (data.contains("improvement"))
        {
            const json& improvementData = data["improvement"];
            improvementSettings& improvement = outSettings.improvement;
            const auto flag = [&improvementData](const char* key, bool& target)
            {
                if (improvementData.contains(key)) target = improvementData[key].get<bool>();
            };
            const auto number = [&improvementData](const char* key, double& target)
            {
                if (improvementData.contains(key)) target = improvementData[key].get<double>();
            };
            const auto count = [&improvementData](const char* key, int& target)
            {
                if (improvementData.contains(key)) target = improvementData[key].get<int>();
            };
            flag("enabled", improvement.bEnabled);
            flag("explore", improvement.bExplore);
            flag("verify", improvement.bVerify);
            number("minimumBenefit", improvement.minimumBenefit);
            number("evidenceMinimumBenefit", improvement.evidenceMinimumBenefit);
            number("maximumRisk", improvement.maximumRisk);
            count("explorationIntervalMinutes", improvement.explorationIntervalMinutes);
            count("idleMinutesBeforeBuilding", improvement.idleMinutesBeforeBuilding);
            count("maximumAwaitingDecision", improvement.maximumAwaitingDecision);
            count("windowLines", improvement.windowLines);
            count("buildJobs", improvement.buildJobs);
            count("buildTimeoutMinutes", improvement.buildTimeoutMinutes);
            if (improvementData.contains("workbenchPath"))
                improvement.workbenchPath = improvementData["workbenchPath"].get<std::string>();
            if (improvementData.contains("proposalsPath"))
                improvement.proposalsPath = improvementData["proposalsPath"].get<std::string>();
        }

        if (data.contains("presence"))
        {
            const json& presenceData = data["presence"];
            const auto text = [&presenceData](const char* key, std::string& target)
            {
                if (presenceData.contains(key)) target = presenceData[key].get<std::string>();
            };
            const auto number = [&presenceData](const char* key, int& target)
            {
                if (presenceData.contains(key)) target = presenceData[key].get<int>();
            };
            if (presenceData.contains("enabled"))
                outSettings.presence.bEnabled = presenceData["enabled"].get<bool>();
            if (presenceData.contains("avatarBridgeEnabled"))
                outSettings.presence.bAvatarBridgeEnabled =
                    presenceData["avatarBridgeEnabled"].get<bool>();
            if (presenceData.contains("externalAdaptersEnabled"))
                outSettings.presence.bExternalAdaptersEnabled =
                    presenceData["externalAdaptersEnabled"].get<bool>();
            if (presenceData.contains("requireAddressedStreamMessages"))
                outSettings.presence.bRequireAddressedStreamMessages =
                    presenceData["requireAddressedStreamMessages"].get<bool>();
            if (presenceData.contains("speakStreamReplies"))
                outSettings.presence.bSpeakStreamReplies =
                    presenceData["speakStreamReplies"].get<bool>();
            text("statePath", outSettings.presence.statePath);
            text("eventPath", outSettings.presence.eventPath);
            text("inboxPath", outSettings.presence.inboxPath);
            text("outboxPath", outSettings.presence.outboxPath);
            number("adapterPollMs", outSettings.presence.adapterPollMs);
            number("maxAdapterEventsPerMinute",
                outSettings.presence.maxAdapterEventsPerMinute);
            number("maxAdapterTextCharacters",
                outSettings.presence.maxAdapterTextCharacters);
            number("maxAvatarEventBytes", outSettings.presence.maxAvatarEventBytes);
            number("rememberedAdapterIds", outSettings.presence.rememberedAdapterIds);
            number("publicContextTurns", outSettings.presence.publicContextTurns);
            number("maxPublicConversationContexts",
                outSettings.presence.maxPublicConversationContexts);
            number("adapterArchiveMaximumFiles",
                outSettings.presence.adapterArchiveMaximumFiles);
            number("adapterArchiveMaximumAgeDays",
                outSettings.presence.adapterArchiveMaximumAgeDays);
            number("streamReplyCooldownSeconds",
                outSettings.presence.streamReplyCooldownSeconds);
            if (presenceData.contains("allowedAdapters") &&
                presenceData["allowedAdapters"].is_array())
            {
                outSettings.presence.allowedAdapters.clear();
                for (const auto& adapter : presenceData["allowedAdapters"])
                {
                    if (adapter.is_string())
                        outSettings.presence.allowedAdapters.push_back(adapter.get<std::string>());
                }
            }
        }

        if (data.contains("resources"))
        {
            const json& resourceData = data["resources"];
            if (resourceData.contains("autoPlan"))
            {
                outSettings.resources.bAutoPlan = resourceData["autoPlan"].get<bool>();
            }
            if (resourceData.contains("reserveLogicalCores"))
            {
                outSettings.resources.reserveLogicalCores =
                    resourceData["reserveLogicalCores"].get<int>();
            }
            if (resourceData.contains("minimumFreeRamMiB"))
            {
                outSettings.resources.minimumFreeRamMiB =
                    resourceData["minimumFreeRamMiB"].get<int>();
            }
            if (resourceData.contains("llamaPromptCacheMiB"))
            {
                outSettings.resources.llamaPromptCacheMiB =
                    resourceData["llamaPromptCacheMiB"].get<int>();
            }
            if (resourceData.contains("sqliteCacheMiB"))
            {
                outSettings.resources.sqliteCacheMiB =
                    resourceData["sqliteCacheMiB"].get<int>();
            }
            if (resourceData.contains("gpuReserveMiB"))
            {
                outSettings.resources.gpuReserveMiB =
                    resourceData["gpuReserveMiB"].get<int>();
            }
            if (resourceData.contains("usageSampleSeconds"))
            {
                outSettings.resources.usageSampleSeconds =
                    resourceData["usageSampleSeconds"].get<int>();
            }
            if (resourceData.contains("allowChatModelSplit"))
            {
                outSettings.resources.bAllowChatModelSplit =
                    resourceData["allowChatModelSplit"].get<bool>();
            }
            if (resourceData.contains("assignments"))
            {
                const json& assignments = resourceData["assignments"];
                if (assignments.contains("chat"))
                {
                    outSettings.resources.chat = assignments["chat"].get<std::string>();
                }
                if (assignments.contains("voice"))
                {
                    outSettings.resources.voice = assignments["voice"].get<std::string>();
                }
                if (assignments.contains("speechRecognition"))
                {
                    outSettings.resources.speechRecognition =
                        assignments["speechRecognition"].get<std::string>();
                }
                if (assignments.contains("embeddings"))
                {
                    outSettings.resources.embeddings =
                        assignments["embeddings"].get<std::string>();
                }
            }
        }
        else
        {
            // Backward-compatible migration for configurations written before the
            // cross-pipeline planner existed. Explicit service choices remain effective.
            outSettings.resources.voice = outSettings.speech.qwenDevice == "auto"
                ? "auto-secondary"
                : (outSettings.speech.qwenDevice == "cuda"
                    ? "cuda:0"
                    : outSettings.speech.qwenDevice);
            outSettings.resources.embeddings = outSettings.embedding.device == "none"
                ? "cpu"
                : outSettings.embedding.device;
            outSettings.resources.speechRecognition = !outSettings.speechRecognition.bUseGpu
                ? "cpu"
                : (outSettings.speechRecognition.device == "auto"
                    ? "auto-secondary"
                    : (outSettings.speechRecognition.device == "cuda"
                        ? "cuda:0"
                        : outSettings.speechRecognition.device));
        }

        if (data.contains("vision"))
        {
            const json& visionData = data["vision"];
            if (visionData.contains("enabled"))
            {
                outSettings.vision.bEnabled = visionData["enabled"].get<bool>();
            }
            if (visionData.contains("requireConfirmation"))
            {
                outSettings.vision.bRequireConfirmation =
                    visionData["requireConfirmation"].get<bool>();
            }
            if (visionData.contains("maxResponseTokens"))
            {
                outSettings.vision.maxResponseTokens = visionData["maxResponseTokens"].get<int>();
            }
            if (visionData.contains("continuousAwareness"))
            {
                outSettings.vision.bContinuousAwareness =
                    visionData["continuousAwareness"].get<bool>();
            }
            if (visionData.contains("awarenessDebounceMs"))
            {
                outSettings.vision.awarenessDebounceMs =
                    visionData["awarenessDebounceMs"].get<int>();
            }
            if (visionData.contains("awarenessMinimumIntervalMs"))
            {
                outSettings.vision.awarenessMinimumIntervalMs =
                    visionData["awarenessMinimumIntervalMs"].get<int>();
            }
            if (visionData.contains("awarenessRefreshSeconds"))
            {
                outSettings.vision.awarenessRefreshSeconds =
                    visionData["awarenessRefreshSeconds"].get<int>();
            }
            if (visionData.contains("awarenessMaxResponseTokens"))
            {
                outSettings.vision.awarenessMaxResponseTokens =
                    visionData["awarenessMaxResponseTokens"].get<int>();
            }
            if (visionData.contains("resolutionConfidence"))
            {
                outSettings.vision.resolutionConfidence =
                    visionData["resolutionConfidence"].get<double>();
            }
            if (visionData.contains("minimumNameAgreement"))
            {
                outSettings.vision.minimumNameAgreement =
                    visionData["minimumNameAgreement"].get<double>();
            }
            if (visionData.contains("ambiguityMargin"))
            {
                outSettings.vision.ambiguityMargin =
                    visionData["ambiguityMargin"].get<double>();
            }
            if (visionData.contains("maxResolverElements"))
            {
                outSettings.vision.maxResolverElements =
                    visionData["maxResolverElements"].get<int>();
            }
        }

        if (data.contains("initiative"))
        {
            const json& initiativeData = data["initiative"];
            if (initiativeData.contains("mode") && initiativeData["mode"].is_string())
            {
                const std::string mode = Lowercase(initiativeData["mode"].get<std::string>());
                outSettings.initiative.mode = mode == "talkative" || mode == "focus" ? mode : "normal";
            }
            if (initiativeData.contains("enabled"))
            {
                outSettings.initiative.bEnabled = initiativeData["enabled"].get<bool>();
            }
            if (initiativeData.contains("curiosityEnabled"))
            {
                outSettings.initiative.bCuriosityEnabled =
                    initiativeData["curiosityEnabled"].get<bool>();
            }
            if (initiativeData.contains("spontaneousSpeechEnabled"))
            {
                outSettings.initiative.bSpontaneousSpeechEnabled =
                    initiativeData["spontaneousSpeechEnabled"].get<bool>();
            }
            if (initiativeData.contains("speakWhenUserAway"))
            {
                outSettings.initiative.bSpeakWhenUserAway =
                    initiativeData["speakWhenUserAway"].get<bool>();
            }
            if (initiativeData.contains("autonomousLearningEnabled"))
            {
                outSettings.initiative.bAutonomousLearningEnabled =
                    initiativeData["autonomousLearningEnabled"].get<bool>();
            }
            if (initiativeData.contains("curiosityCheckSeconds"))
            {
                outSettings.initiative.curiosityCheckSeconds =
                    initiativeData["curiosityCheckSeconds"].get<int>();
            }
            if (initiativeData.contains("autonomousQuietSeconds"))
            {
                outSettings.initiative.autonomousQuietSeconds =
                    initiativeData["autonomousQuietSeconds"].get<int>();
            }
            if (initiativeData.contains("curiosityTopicCooldownMinutes"))
            {
                outSettings.initiative.curiosityTopicCooldownMinutes =
                    initiativeData["curiosityTopicCooldownMinutes"].get<int>();
            }
            if (initiativeData.contains("minimumConfidence"))
            {
                outSettings.initiative.minimumConfidence =
                    initiativeData["minimumConfidence"].get<float>();
            }
            if (initiativeData.contains("maxUtterancesPerHour"))
            {
                outSettings.initiative.maxUtterancesPerHour =
                    initiativeData["maxUtterancesPerHour"].get<int>();
            }
            if (initiativeData.contains("cooldownSeconds"))
            {
                outSettings.initiative.cooldownSeconds =
                    initiativeData["cooldownSeconds"].get<int>();
            }
            if (initiativeData.contains("dismissalCooldownSeconds"))
            {
                outSettings.initiative.dismissalCooldownSeconds =
                    initiativeData["dismissalCooldownSeconds"].get<int>();
            }
            if (initiativeData.contains("quietInputSeconds"))
            {
                outSettings.initiative.quietInputSeconds =
                    initiativeData["quietInputSeconds"].get<int>();
            }
            if (initiativeData.contains("minimumPrecision"))
            {
                outSettings.initiative.minimumPrecision =
                    initiativeData["minimumPrecision"].get<float>();
            }
            if (initiativeData.contains("suppressWhenFullScreen"))
            {
                outSettings.initiative.bSuppressWhenFullScreen =
                    initiativeData["suppressWhenFullScreen"].get<bool>();
            }
            if (initiativeData.contains("focusSessionMinutes"))
            {
                outSettings.initiative.focusSessionMinutes =
                    initiativeData["focusSessionMinutes"].get<int>();
            }
            if (initiativeData.contains("returnAfterMinutes"))
            {
                outSettings.initiative.returnAfterMinutes =
                    initiativeData["returnAfterMinutes"].get<int>();
            }
            if (initiativeData.contains("contextSwitchWindowSeconds"))
            {
                outSettings.initiative.contextSwitchWindowSeconds =
                    initiativeData["contextSwitchWindowSeconds"].get<int>();
            }
            if (initiativeData.contains("contextSwitchCount"))
            {
                outSettings.initiative.contextSwitchCount =
                    initiativeData["contextSwitchCount"].get<int>();
            }
            if (initiativeData.contains("cueMaxAgeMinutes"))
            {
                outSettings.initiative.cueMaxAgeMinutes =
                    initiativeData["cueMaxAgeMinutes"].get<int>();
            }
        }

        if (data.contains("bargeIn"))
        {
            const json& bargeInData = data["bargeIn"];
            if (bargeInData.contains("enabled"))
            {
                outSettings.bargeIn.bEnabled = bargeInData["enabled"].get<bool>();
            }
            if (bargeInData.contains("energyThreshold"))
            {
                outSettings.bargeIn.energyThreshold =
                    bargeInData["energyThreshold"].get<int>();
            }
            if (bargeInData.contains("echoMarginMultiplier"))
            {
                outSettings.bargeIn.echoMarginMultiplier =
                    bargeInData["echoMarginMultiplier"].get<float>();
            }
            if (bargeInData.contains("consecutiveFramesRequired"))
            {
                outSettings.bargeIn.consecutiveFramesRequired =
                    bargeInData["consecutiveFramesRequired"].get<int>();
            }
            if (bargeInData.contains("startupGraceMs"))
            {
                outSettings.bargeIn.startupGraceMs =
                    bargeInData["startupGraceMs"].get<int>();
            }
        }

        if (data.contains("computerControl"))
        {
            const json& controlData = data["computerControl"];
            // Read, never widened. Nothing in this block touches a capability: the mode
            // says who decides the next step, and the recorder says whether anything is
            // kept. An unrecognised mode string is left at its default by
            // ComputerProviderModeFromString rather than being guessed at here.
            if (controlData.contains("providerMode") &&
                controlData["providerMode"].is_string())
            {
                outSettings.computerControl.providerMode =
                    controlData["providerMode"].get<std::string>();
            }
            if (controlData.contains("escalationBudget") &&
                controlData["escalationBudget"].is_number_integer())
            {
                outSettings.computerControl.escalationBudget =
                    controlData["escalationBudget"].get<int>();
            }
            if (controlData.contains("recordingEnabled") &&
                controlData["recordingEnabled"].is_boolean())
            {
                outSettings.computerControl.bRecordingEnabled =
                    controlData["recordingEnabled"].get<bool>();
            }
            if (controlData.contains("datasetDirectory") &&
                controlData["datasetDirectory"].is_string())
            {
                outSettings.computerControl.datasetDirectory =
                    controlData["datasetDirectory"].get<std::string>();
            }
            if (controlData.contains("captureDepth") &&
                controlData["captureDepth"].is_string())
            {
                outSettings.computerControl.captureDepth =
                    controlData["captureDepth"].get<std::string>();
            }
            if (controlData.contains("learnedArtifactPath") &&
                controlData["learnedArtifactPath"].is_string())
            {
                outSettings.computerControl.learnedArtifactPath =
                    controlData["learnedArtifactPath"].get<std::string>();
            }
        }

        if (data.contains("perception"))
        {
            const json& perceptionData = data["perception"];
            if (perceptionData.contains("enabled"))
            {
                outSettings.perception.bEnabled = perceptionData["enabled"].get<bool>();
            }
            if (perceptionData.contains("minimumEventIntervalMs"))
            {
                outSettings.perception.minimumEventIntervalMs =
                    perceptionData["minimumEventIntervalMs"].get<int>();
            }
            if (perceptionData.contains("maxObservationsPerMinute"))
            {
                outSettings.perception.maxObservationsPerMinute =
                    perceptionData["maxObservationsPerMinute"].get<int>();
            }
            // Configured lists extend the defaults rather than replacing them. A config
            // that names one more password manager must not silently drop the rest of the
            // deny list, which is what assignment would do.
            if (perceptionData.contains("excludedApplications") &&
                perceptionData["excludedApplications"].is_array())
            {
                for (const auto& entry : perceptionData["excludedApplications"])
                {
                    if (entry.is_string())
                    {
                        outSettings.perception.excludedApplications.push_back(
                            entry.get<std::string>());
                    }
                }
            }
            if (perceptionData.contains("excludedTitleFragments") &&
                perceptionData["excludedTitleFragments"].is_array())
            {
                for (const auto& entry : perceptionData["excludedTitleFragments"])
                {
                    if (entry.is_string())
                    {
                        outSettings.perception.excludedTitleFragments.push_back(
                            entry.get<std::string>());
                    }
                }
            }
        }

        if (data.contains("image"))
        {
            const json& imageData = data["image"];
            const auto text = [&imageData](const char* key, std::string& target)
            {
                if (imageData.contains(key)) target = imageData[key].get<std::string>();
            };
            const auto number = [&imageData](const char* key, int& target)
            {
                if (imageData.contains(key)) target = imageData[key].get<int>();
            };
            if (imageData.contains("enabled"))
            {
                outSettings.image.bEnabled = imageData["enabled"].get<bool>();
            }
            text("pythonExecutable", outSettings.image.pythonExecutable);
            text("serviceScript", outSettings.image.serviceScript);
            text("cacheDirectory", outSettings.image.cacheDirectory);
            text("outputPath", outSettings.image.outputPath);
            text("host", outSettings.image.host);
            text("model", outSettings.image.model);
            text("variant", outSettings.image.variant);
            text("device", outSettings.image.device);
            number("port", outSettings.image.port);
            number("minimumFreeVramMiB", outSettings.image.minimumFreeVramMiB);
            number("gpuReserveMiB", outSettings.image.gpuReserveMiB);
            number("cpuThreads", outSettings.image.cpuThreads);
            number("seed", outSettings.image.seed);
            number("steps", outSettings.image.steps);
            number("width", outSettings.image.width);
            number("height", outSettings.image.height);
            number("startupTimeoutSeconds", outSettings.image.startupTimeoutSeconds);
            number("requestTimeoutSeconds", outSettings.image.requestTimeoutSeconds);
            if (imageData.contains("guidance"))
            {
                outSettings.image.guidance = imageData["guidance"].get<float>();
            }
            if (imageData.contains("shutdownOnExit"))
            {
                outSettings.image.bShutdownOnExit = imageData["shutdownOnExit"].get<bool>();
            }
            if (imageData.contains("keepLoaded")) outSettings.image.bKeepLoaded = imageData["keepLoaded"].get<bool>();
            if (imageData.contains("offline")) outSettings.image.bOffline = imageData["offline"].get<bool>();
        }
        if (data.contains("video"))
        {
            const auto& video = data.at("video");
            outSettings.video.bEnabled = video.value("enabled", outSettings.video.bEnabled);
            outSettings.video.pythonExecutable = video.value("pythonExecutable", outSettings.video.pythonExecutable);
            outSettings.video.workerScript = video.value("workerScript", outSettings.video.workerScript);
            outSettings.video.modelDirectory = video.value("modelDirectory", outSettings.video.modelDirectory);
            outSettings.video.runtimeOverlayDirectory = video.value("runtimeOverlayDirectory", outSettings.video.runtimeOverlayDirectory);
            outSettings.video.outputPath = video.value("outputPath", outSettings.video.outputPath);
            outSettings.video.ffmpegPath = video.value("ffmpegPath", outSettings.video.ffmpegPath);
            outSettings.video.ffprobePath = video.value("ffprobePath", outSettings.video.ffprobePath);
            outSettings.video.requestTimeoutSeconds = video.value("requestTimeoutSeconds", outSettings.video.requestTimeoutSeconds);
            outSettings.video.width = video.value("width", outSettings.video.width);
            outSettings.video.height = video.value("height", outSettings.video.height);
            outSettings.video.frameCount = video.value("frameCount", outSettings.video.frameCount);
            outSettings.video.fps = video.value("fps", outSettings.video.fps);
            outSettings.video.steps = video.value("steps", outSettings.video.steps);
            outSettings.video.gpuIndex = video.value("gpuIndex", outSettings.video.gpuIndex);
            outSettings.video.cpuThreads = video.value("cpuThreads", outSettings.video.cpuThreads);
        }
        if (data.contains("conversation"))
        {
            const json& conversationData = data["conversation"];
            if (conversationData.contains("archiveEnabled"))
            {
                outSettings.conversation.bArchiveEnabled =
                    conversationData["archiveEnabled"].get<bool>();
            }
            if (conversationData.contains("maxSessions"))
            {
                outSettings.conversation.maxSessions =
                    conversationData["maxSessions"].get<int>();
            }
            if (conversationData.contains("maxTurnsPerSession"))
            {
                outSettings.conversation.maxTurnsPerSession =
                    conversationData["maxTurnsPerSession"].get<int>();
            }
            if (conversationData.contains("maxTurnCharacters"))
            {
                outSettings.conversation.maxTurnCharacters =
                    conversationData["maxTurnCharacters"].get<int>();
            }
            if (conversationData.contains("restoreTurns"))
            {
                outSettings.conversation.restoreTurns =
                    conversationData["restoreTurns"].get<int>();
            }
            if (conversationData.contains("selfInquiryEnabled"))
            {
                outSettings.conversation.bSelfInquiryEnabled =
                    conversationData["selfInquiryEnabled"].get<bool>();
            }
            if (conversationData.contains("iterativeInvestigationEnabled"))
            {
                outSettings.conversation.bIterativeInvestigationEnabled =
                    conversationData["iterativeInvestigationEnabled"].get<bool>();
            }
            if (conversationData.contains("investigationMaximumRounds"))
            {
                outSettings.conversation.investigationMaximumRounds =
                    conversationData["investigationMaximumRounds"].get<int>();
            }
            if (conversationData.contains("investigationQuestionsPerRound"))
            {
                outSettings.conversation.investigationQuestionsPerRound =
                    conversationData["investigationQuestionsPerRound"].get<int>();
            }
            if (conversationData.contains("investigationBudgetMilliseconds"))
            {
                outSettings.conversation.investigationBudgetMilliseconds =
                    conversationData["investigationBudgetMilliseconds"].get<int>();
            }
            if (conversationData.contains("selfInquiryScope") &&
                conversationData["selfInquiryScope"].is_string())
            {
                outSettings.conversation.selfInquiryScope =
                    conversationData["selfInquiryScope"].get<std::string>();
            }
            if (conversationData.contains("deliberation") && conversationData["deliberation"].is_string())
            {
                outSettings.conversation.deliberation = conversationData["deliberation"].get<std::string>();
            }
            if (conversationData.contains("delegation") && conversationData["delegation"].is_string())
            {
                outSettings.conversation.delegation = conversationData["delegation"].get<std::string>();
            }
            if (conversationData.contains("selfInquiryCooldownTurns"))
            {
                outSettings.conversation.selfInquiryCooldownTurns =
                    conversationData["selfInquiryCooldownTurns"].get<int>();
            }
        }
        if (data.contains("responseFilter"))
        {
            const json& filterData = data["responseFilter"];
            if (filterData.contains("aiReviewEnabled"))
            {
                outSettings.responseFilter.bAiReviewEnabled =
                    filterData["aiReviewEnabled"].get<bool>();
            }
            if (filterData.contains("aiMaxReviewTokens"))
            {
                outSettings.responseFilter.aiMaxReviewTokens =
                    filterData["aiMaxReviewTokens"].get<int>();
            }
            if (filterData.contains("maxReplyCharacters"))
            {
                outSettings.responseFilter.maxReplyCharacters =
                    filterData["maxReplyCharacters"].get<int>();
            }
        }
        if (data.contains("inputArbiter"))
        {
            const json& arbiterData = data["inputArbiter"];
            if (arbiterData.contains("mergeWindowMs"))
            {
                outSettings.inputArbiter.mergeWindowMs =
                    arbiterData["mergeWindowMs"].get<int>();
            }
            if (arbiterData.contains("punctuatedMergeWindowMs"))
            {
                outSettings.inputArbiter.punctuatedMergeWindowMs =
                    arbiterData["punctuatedMergeWindowMs"].get<int>();
            }
            if (arbiterData.contains("minimumMeaningfulCharacters"))
            {
                outSettings.inputArbiter.minimumMeaningfulCharacters =
                    arbiterData["minimumMeaningfulCharacters"].get<int>();
            }
            if (arbiterData.contains("maxQueuedInputs"))
            {
                outSettings.inputArbiter.maxQueuedInputs =
                    arbiterData["maxQueuedInputs"].get<int>();
            }
            if (arbiterData.contains("ignoredFragments") &&
                arbiterData["ignoredFragments"].is_array())
            {
                for (const auto& entry : arbiterData["ignoredFragments"])
                {
                    if (entry.is_string())
                    {
                        outSettings.inputArbiter.ignoredFragments.push_back(
                            entry.get<std::string>());
                    }
                }
            }
        }
        if (data.contains("mcp"))
        {
            // Every server starts disabled, confirmed and offering nothing; the owner turns
            // each part on by name. A malformed entry fails the whole load, like any other
            // setting, rather than being skipped into a half-configured server.
            const json& mcpData = data["mcp"];
            outSettings.mcp.servers.clear();
            const json servers = mcpData.value("servers", json::array());
            if (!servers.is_array() || servers.size() > 16)
                return false;
            const auto texts = [](const json& value)
            {
                std::vector<std::string> list;
                for (const auto& entry : value)
                    list.push_back(entry.get<std::string>());
                return list;
            };
            for (const auto& entry : servers)
            {
                mcpServerSettings server;
                server.id = entry.at("id").get<std::string>();
                server.bEnabled = entry.value("enabled", server.bEnabled);
                server.transport = entry.value("transport", server.transport);
                server.command = entry.value("command", server.command);
                server.args = texts(entry.value("args", json::array()));
                server.envAllowlist = texts(entry.value("envAllowlist", json::array()));
                server.url = entry.value("url", server.url);
                server.timeoutSeconds = entry.value("timeoutSeconds", server.timeoutSeconds);
                server.allowedTools = texts(entry.value("allowedTools", json::array()));
                server.bRequireConfirmation = entry.value("requireConfirmation", server.bRequireConfirmation);
                if (!ValidateMcpServerSettings(server).empty() ||
                    std::any_of(outSettings.mcp.servers.begin(), outSettings.mcp.servers.end(),
                        [&server](const mcpServerSettings& existing) { return existing.id == server.id; }))
                    return false;
                outSettings.mcp.servers.push_back(std::move(server));
            }
        }
        if (data.contains("localApi"))
        {
            const json& apiData = data["localApi"];
            outSettings.localApi.bEnabled = apiData.value("enabled", outSettings.localApi.bEnabled);
            outSettings.localApi.port = apiData.value("port", outSettings.localApi.port);
            outSettings.localApi.bTrustedPrivate = apiData.value("trustedPrivate", outSettings.localApi.bTrustedPrivate);
        }
    }
    catch (const std::exception&)
    {
        return false;
    }

    const bool intelligencePortsConflict = outSettings.intelligence.bEnabled &&
        ((outSettings.intelligence.fast.bEnabled &&
            (outSettings.intelligence.fast.port == outSettings.llm.port ||
             outSettings.intelligence.fast.port == outSettings.embedding.port ||
             outSettings.intelligence.fast.port == outSettings.speech.qwenPort ||
             outSettings.intelligence.fast.port == outSettings.speechRecognition.serverPort)) ||
         (outSettings.intelligence.expert.bEnabled &&
            (outSettings.intelligence.expert.port == outSettings.llm.port ||
             outSettings.intelligence.expert.port == outSettings.embedding.port ||
             outSettings.intelligence.expert.port == outSettings.speech.qwenPort ||
             outSettings.intelligence.expert.port ==
                outSettings.speechRecognition.serverPort)) ||
         (outSettings.intelligence.fast.bEnabled &&
          outSettings.intelligence.expert.bEnabled &&
          outSettings.intelligence.fast.port == outSettings.intelligence.expert.port));

    if (outSettings.activeProfile.empty() || outSettings.llm.host.empty() || outSettings.llm.modelName.empty() ||
        outSettings.llm.port < 1 || outSettings.llm.port > 65535 || outSettings.llm.temperature < 0.0f ||
        outSettings.llm.temperature > 2.0f || outSettings.llm.maxTokens < 1 || outSettings.llm.maxTokens > 32768 ||
        outSettings.llm.thinkingTokens < 0 || outSettings.llm.thinkingTokens > 32768 ||
        (outSettings.llm.cloud.provider != "openai-compatible" && outSettings.llm.cloud.provider != "anthropic") ||
        (outSettings.llm.cloud.useFor != "never" && outSettings.llm.cloud.useFor != "ask" && outSettings.llm.cloud.useFor != "hardTurns") ||
        outSettings.llm.cloud.maxTokens < 1 || outSettings.llm.cloud.maxTokens > 128000 || outSettings.llm.cloud.timeoutSeconds < 1 ||
        outSettings.llm.cloud.timeoutSeconds > 600 || outSettings.llm.contextSize < 512 || outSettings.llm.contextSize > 1048576 ||
        outSettings.llm.imageMinTokens < 0 || outSettings.llm.imageMinTokens > 4096 || !IsKvCacheType(outSettings.llm.kvCacheType) ||
        outSettings.llm.parallelRequests < 1 || outSettings.llm.parallelRequests > 16 || outSettings.llm.autoFitTargetMiB < 256 ||
        outSettings.llm.autoFitTargetMiB > 32768 || outSettings.llm.startupTimeoutSeconds < 1 ||
        outSettings.llm.startupTimeoutSeconds > 600 ||
        // The local API never shares a port with a model server it would then shadow.
        outSettings.localApi.port < 1024 || outSettings.localApi.port > 65535 || outSettings.localApi.port == outSettings.llm.port ||
        outSettings.localApi.port == outSettings.embedding.port ||
        (outSettings.llm.backend == "LLamaCpp" && outSettings.llm.bAutoStartServer &&
            (outSettings.llm.serverExecutable.empty() || outSettings.llm.modelPath.empty() || !IsLoopbackHost(outSettings.llm.host))) ||
        (outSettings.llm.bVisionEnabled && (outSettings.llm.multimodalProjectorPath.empty() || outSettings.llm.mediaPath.empty())) ||
        (outSettings.intelligence.bEnabled && (!IsValidModelTier(outSettings.intelligence.fast) ||
                                                  !IsValidModelTier(outSettings.intelligence.expert) || intelligencePortsConflict)) ||
        (outSettings.memoryReranker.enabled &&
            (outSettings.memoryReranker.pythonExecutable.empty() || outSettings.memoryReranker.workerScript.empty() ||
                outSettings.memoryReranker.modelDirectory.empty() || outSettings.memoryReranker.cpuThreads < 1 ||
                outSettings.memoryReranker.cpuThreads > 16 || outSettings.memoryReranker.timeoutMs < 1 ||
                outSettings.memoryReranker.timeoutMs > 10000 || outSettings.memoryReranker.startupTimeoutMs < 1 ||
                outSettings.memoryReranker.startupTimeoutMs > 120000)) ||
        (outSettings.embedding.bEnabled &&
            (outSettings.embedding.host.empty() || outSettings.embedding.modelName.empty() || outSettings.embedding.port < 1 ||
                outSettings.embedding.port > 65535 || outSettings.embedding.port == outSettings.llm.port ||
                outSettings.embedding.contextSize < 128 || outSettings.embedding.contextSize > 1048576 ||
                outSettings.embedding.parallelRequests < 1 || outSettings.embedding.parallelRequests > 16 ||
                outSettings.embedding.startupTimeoutSeconds < 1 || outSettings.embedding.startupTimeoutSeconds > 600 ||
                outSettings.embedding.pooling != "mean" || outSettings.embedding.device.empty() ||
                outSettings.embedding.queryPrefix.empty() || outSettings.embedding.documentPrefix.empty() ||
                (outSettings.embedding.bAutoStartServer &&
                    (outSettings.embedding.serverExecutable.empty() || outSettings.embedding.modelPath.empty() ||
                        !IsLoopbackHost(outSettings.embedding.host))))) ||
        outSettings.speech.volume < 0 || outSettings.speech.volume > 100 ||
        (outSettings.speech.backend != "Auto" && outSettings.speech.backend != "WindowsSapi" && outSettings.speech.backend != "Qwen3TTS") ||
        outSettings.speech.pythonExecutable.empty() || outSettings.speech.qwenServiceScript.empty() ||
        outSettings.speech.qwenHost != "127.0.0.1" || outSettings.speech.qwenPort < 1 || outSettings.speech.qwenPort > 65535 ||
        outSettings.speech.qwenPort == outSettings.llm.port || outSettings.speech.qwenPort == outSettings.embedding.port ||
        outSettings.speech.qwenStartupTimeoutSeconds < 1 || outSettings.speech.qwenStartupTimeoutSeconds > 300 ||
        outSettings.speech.qwenRequestTimeoutSeconds < 30 || outSettings.speech.qwenRequestTimeoutSeconds > 3600 ||
        outSettings.speech.qwenMinimumFreeVramMiB < 512 || outSettings.speech.qwenMinimumFreeVramMiB > 65536 ||
        // A batch of one is the unbatched path with extra bookkeeping, and an unbounded
        // batch is an allocation failure on the first long reply. Both ceilings are
        // required to be sane whether or not batching is currently enabled, so turning
        // it on later cannot activate a configuration that was never checked.
        outSettings.speech.qwenMaxBatchPhrases < 2 || outSettings.speech.qwenMaxBatchPhrases > 32 ||
        outSettings.speech.qwenMaxBatchCharacters < 64 || outSettings.speech.qwenMaxBatchCharacters > 4096 ||
        outSettings.speech.qwenDevices.empty() ||
        std::any_of(outSettings.speech.qwenDevices.begin(), outSettings.speech.qwenDevices.end(),
            [](const std::string& device) { return !IsDeviceSelector(device, true); }) ||
        outSettings.speech.qwenMaxWorkers < 1 || outSettings.speech.qwenMaxWorkers > 8 || outSettings.speech.qwenPrefetchFragments < 1 ||
        outSettings.speech.qwenPrefetchFragments > 16 || outSettings.speech.qwenFirstPhraseCharacters < 16 ||
        outSettings.speech.qwenFirstPhraseCharacters > 128 || outSettings.speech.qwenPhraseCharacters < 32 ||
        outSettings.speech.qwenPhraseCharacters > 512 ||
        outSettings.speech.qwenFirstPhraseCharacters > outSettings.speech.qwenPhraseCharacters ||
        (outSettings.speech.qwenAttentionBackend != "adaptive" && outSettings.speech.qwenAttentionBackend != "auto" &&
            outSettings.speech.qwenAttentionBackend != "eager" && outSettings.speech.qwenAttentionBackend != "sdpa" &&
            outSettings.speech.qwenAttentionBackend != "flash_attention_2") ||
        (outSettings.speech.qwenInputMode != "complete" && outSettings.speech.qwenInputMode != "simulated-stream") ||
        outSettings.speech.qwenMaxBufferedAudioMiB < 16 || outSettings.speech.qwenMaxBufferedAudioMiB > 2048 ||
        outSettings.speech.qwenVoiceDesignModel.empty() || outSettings.speech.qwenCloneModel.empty() ||
        outSettings.speech.voiceDataPath.empty() || outSettings.speech.rate < -10 || outSettings.speech.rate > 10 ||
        outSettings.speech.maxCharacters < 64 || outSettings.speech.maxCharacters > 10000 || outSettings.speech.maxQueuedUtterances < 1 ||
        outSettings.speech.maxQueuedUtterances > 16 ||
        (outSettings.speechRecognition.bEnabled &&
            (outSettings.speechRecognition.executable.empty() || outSettings.speechRecognition.modelPath.empty() ||
                !IsLanguageCode(outSettings.speechRecognition.language) ||
                (outSettings.speechRecognition.bUseServer &&
                    (outSettings.speechRecognition.serverExecutable.empty() || outSettings.speechRecognition.serverHost != "127.0.0.1" ||
                        outSettings.speechRecognition.serverPort < 1 || outSettings.speechRecognition.serverPort > 65535 ||
                        outSettings.speechRecognition.serverPort == outSettings.llm.port ||
                        outSettings.speechRecognition.serverPort == outSettings.embedding.port ||
                        outSettings.speechRecognition.serverPort == outSettings.speech.qwenPort ||
                        outSettings.speechRecognition.serverStartupTimeoutSeconds < 1 ||
                        outSettings.speechRecognition.serverStartupTimeoutSeconds > 300 ||
                        outSettings.speechRecognition.requestTimeoutSeconds < 10 ||
                        outSettings.speechRecognition.requestTimeoutSeconds > 1800)) ||
                outSettings.speechRecognition.sampleRate != 16000 || outSettings.speechRecognition.threads < 1 ||
                outSettings.speechRecognition.threads > 64 || outSettings.speechRecognition.device.empty() ||
                outSettings.speechRecognition.vadEnergyThreshold < 100 || outSettings.speechRecognition.vadEnergyThreshold > 30000 ||
                outSettings.speechRecognition.vadSpeechFrames < 1 || outSettings.speechRecognition.vadSpeechFrames > 50 ||
                outSettings.speechRecognition.vadSilenceMs < 200 || outSettings.speechRecognition.vadSilenceMs > 5000 ||
                outSettings.speechRecognition.minimumUtteranceMs < 100 || outSettings.speechRecognition.minimumUtteranceMs > 5000 ||
                outSettings.speechRecognition.maximumUtteranceSeconds < 2 || outSettings.speechRecognition.maximumUtteranceSeconds > 120 ||
                outSettings.speechRecognition.followUpSeconds < 0 || outSettings.speechRecognition.followUpSeconds > 600 ||
                (outSettings.speechRecognition.bRequireWakeWord && outSettings.speechRecognition.wakeWords.empty()))) ||
        outSettings.presence.statePath.empty() || outSettings.presence.eventPath.empty() || outSettings.presence.inboxPath.empty() ||
        outSettings.presence.outboxPath.empty() || outSettings.presence.adapterPollMs < 50 || outSettings.presence.adapterPollMs > 10000 ||
        outSettings.presence.maxAdapterEventsPerMinute < 1 || outSettings.presence.maxAdapterEventsPerMinute > 600 ||
        outSettings.presence.maxAdapterTextCharacters < 64 || outSettings.presence.maxAdapterTextCharacters > 20000 ||
        outSettings.presence.maxAvatarEventBytes < 65536 || outSettings.presence.maxAvatarEventBytes > 1073741824 ||
        outSettings.presence.rememberedAdapterIds < 16 || outSettings.presence.rememberedAdapterIds > 100000 ||
        outSettings.presence.publicContextTurns < 0 || outSettings.presence.publicContextTurns > 40 ||
        outSettings.presence.streamReplyCooldownSeconds < 0 || outSettings.presence.streamReplyCooldownSeconds > 3600 ||
        outSettings.presence.allowedAdapters.empty() || outSettings.resources.reserveLogicalCores < 0 ||
        outSettings.resources.reserveLogicalCores > 64 || outSettings.resources.minimumFreeRamMiB < 1024 ||
        outSettings.resources.minimumFreeRamMiB > 262144 || outSettings.resources.llamaPromptCacheMiB < 0 ||
        outSettings.resources.llamaPromptCacheMiB > 65536 || outSettings.resources.sqliteCacheMiB < 0 ||
        outSettings.resources.sqliteCacheMiB > 2048 || outSettings.resources.gpuReserveMiB < 256 ||
        outSettings.resources.gpuReserveMiB > 32768 || outSettings.resources.usageSampleSeconds < 0 ||
        outSettings.resources.usageSampleSeconds > 3600 || outSettings.conversation.maxSessions < 1 ||
        outSettings.conversation.maxSessions > 10000 || outSettings.conversation.maxTurnsPerSession < 1 ||
        outSettings.conversation.maxTurnsPerSession > 100000 || outSettings.conversation.maxTurnCharacters < 256 ||
        outSettings.conversation.maxTurnCharacters > 1000000 || outSettings.conversation.restoreTurns < 0 ||
        outSettings.conversation.restoreTurns > 40 || outSettings.conversation.selfInquiryCooldownTurns < 0 ||
        outSettings.conversation.selfInquiryCooldownTurns > 200 ||
        (outSettings.conversation.selfInquiryScope != "hard" && outSettings.conversation.selfInquiryScope != "questions") ||
        (outSettings.conversation.deliberation != "native" && outSettings.conversation.deliberation != "selfInquiry") ||
        (outSettings.conversation.delegation != "off" && outSettings.conversation.delegation != "on_request" &&
            outSettings.conversation.delegation != "auto") ||
        outSettings.responseFilter.aiMaxReviewTokens < 64 || outSettings.responseFilter.aiMaxReviewTokens > 512 ||
        outSettings.responseFilter.maxReplyCharacters < 256 || outSettings.responseFilter.maxReplyCharacters > 100000 ||
        outSettings.image.port < 1 || outSettings.image.port > 65535 || outSettings.image.steps < 1 || outSettings.image.steps > 100 ||
        outSettings.image.width < 256 || outSettings.image.width > 1024 || outSettings.image.height < 256 ||
        outSettings.image.height > 1024 || outSettings.image.minimumFreeVramMiB < 0 || outSettings.image.minimumFreeVramMiB > 131072 ||
        outSettings.image.gpuReserveMiB < 0 || outSettings.image.gpuReserveMiB > 131072 || outSettings.image.cpuThreads < 1 ||
        outSettings.image.cpuThreads > 256 || outSettings.image.seed < -1 || outSettings.image.host.empty() ||
        outSettings.image.model.empty() || !IsDeviceSelector(outSettings.image.device, true) || outSettings.resources.chat.empty() ||
        outSettings.resources.voice.empty() || outSettings.resources.speechRecognition.empty() ||
        outSettings.resources.embeddings.empty() || !IsDeviceSelector(outSettings.resources.chat, false) ||
        !IsDeviceSelector(outSettings.resources.voice, true) || !IsDeviceSelector(outSettings.resources.speechRecognition, true) ||
        !IsDeviceSelector(outSettings.resources.embeddings, false) || !IsDeviceSelector(outSettings.speechRecognition.device, true) ||
        outSettings.vision.maxResponseTokens < 64 || outSettings.vision.maxResponseTokens > 4096 ||
        outSettings.vision.awarenessDebounceMs < 250 || outSettings.vision.awarenessDebounceMs > 60000 ||
        outSettings.vision.awarenessMinimumIntervalMs < 1000 || outSettings.vision.awarenessMinimumIntervalMs > 3600000 ||
        outSettings.vision.awarenessRefreshSeconds < 10 || outSettings.vision.awarenessRefreshSeconds > 3600 ||
        outSettings.vision.awarenessMaxResponseTokens < 64 || outSettings.vision.awarenessMaxResponseTokens > 512 ||
        outSettings.vision.resolutionConfidence < 0.5 || outSettings.vision.resolutionConfidence > 1.0 ||
        outSettings.vision.minimumNameAgreement < 0.1 || outSettings.vision.minimumNameAgreement > 1.0 ||
        outSettings.vision.ambiguityMargin < 0.0 || outSettings.vision.ambiguityMargin > 0.5 ||
        outSettings.vision.maxResolverElements < 25 || outSettings.vision.maxResolverElements > 5000 ||
        outSettings.inputArbiter.mergeWindowMs < 0 || outSettings.inputArbiter.mergeWindowMs > 10000 ||
        outSettings.inputArbiter.punctuatedMergeWindowMs < 0 || outSettings.inputArbiter.punctuatedMergeWindowMs > 10000 ||
        outSettings.inputArbiter.minimumMeaningfulCharacters < 1 || outSettings.inputArbiter.minimumMeaningfulCharacters > 64 ||
        outSettings.inputArbiter.maxQueuedInputs < 1 || outSettings.inputArbiter.maxQueuedInputs > 64 ||
        // Fails closed like every other section: a config that would observe faster than
        // a human can switch windows is rejected rather than quietly clamped into
        // something reasonable.
        outSettings.perception.minimumEventIntervalMs < 100 || outSettings.perception.minimumEventIntervalMs > 60000 ||
        outSettings.perception.maxObservationsPerMinute < 1 || outSettings.perception.maxObservationsPerMinute > 600 ||
        // Config can only extend the deny lists, never shorten them, so this cannot fire
        // from a settings file. It guards the built-in defaults themselves: if those are
        // ever emptied in code, perception must refuse to start rather than watch
        // everything.
        (outSettings.perception.bEnabled &&
            (outSettings.perception.excludedApplications.empty() || outSettings.perception.excludedTitleFragments.empty())) ||
        // Speaking first fails closed too. A confidence floor at zero or an unbounded
        // hourly rate would turn "may occasionally offer something" into a nuisance, and
        // a config typo should not be the thing that decides that.
        outSettings.initiative.minimumConfidence < 0.1f || outSettings.initiative.minimumConfidence > 1.0f ||
        outSettings.initiative.maxUtterancesPerHour < 1 || outSettings.initiative.maxUtterancesPerHour > 30 ||
        outSettings.initiative.cooldownSeconds < 30 || outSettings.initiative.quietInputSeconds < 1 ||
        outSettings.initiative.curiosityCheckSeconds < 5 || outSettings.initiative.curiosityCheckSeconds > 3600 ||
        outSettings.initiative.autonomousQuietSeconds < 5 || outSettings.initiative.autonomousQuietSeconds > 3600 ||
        outSettings.initiative.curiosityTopicCooldownMinutes < 10 || outSettings.initiative.curiosityTopicCooldownMinutes > 10080 ||
        outSettings.initiative.focusSessionMinutes < 2 || outSettings.initiative.focusSessionMinutes > 240 ||
        outSettings.initiative.returnAfterMinutes < 2 || outSettings.initiative.returnAfterMinutes > 1440 ||
        outSettings.initiative.contextSwitchWindowSeconds < 60 || outSettings.initiative.contextSwitchWindowSeconds > 3600 ||
        outSettings.initiative.contextSwitchCount < 4 || outSettings.initiative.contextSwitchCount > 30 ||
        outSettings.initiative.cueMaxAgeMinutes < 1 || outSettings.initiative.cueMaxAgeMinutes > 60 ||
        outSettings.initiative.minimumPrecision < 0.0f || outSettings.initiative.minimumPrecision > 1.0f ||
        outSettings.bargeIn.energyThreshold < 100 || outSettings.bargeIn.energyThreshold > 30000 ||
        outSettings.bargeIn.consecutiveFramesRequired < 1 || outSettings.bargeIn.consecutiveFramesRequired > 200 ||
        // Below 1.0 the adaptive threshold would sit under the measured echo, which is
        // the configuration that makes Revia interrupt herself.
        outSettings.bargeIn.echoMarginMultiplier < 1.2f || outSettings.bargeIn.echoMarginMultiplier > 20.0f ||
        outSettings.bargeIn.startupGraceMs < 200 || outSettings.bargeIn.startupGraceMs > 10000)
    {
        return false;
    }

    return true;
}
}

void configManager::SetOwnerOverlay(std::string path)
{
    ownerOverlayPath = std::move(path);
}

bool configManager::LoadSettings(appSettings& outSettings) const
{
    std::vector<std::string> warnings;
    return LoadSettings(outSettings, warnings);
}

bool configManager::LoadSettings(appSettings& outSettings, std::vector<std::string>& outWarnings) const
{
    std::ifstream file(settingsPath);

    if (!file.is_open())
    {
        return false;
    }

    json data;
    try
    {
        file >> data;
    }
    catch (const std::exception&)
    {
        return false;
    }

    if (ownerOverlayPath.empty())
    {
        return ReadSettings(data, outSettings);
    }
    json overlay;
    switch (revia::core::ReadOwnerOverlay(ownerOverlayPath, overlay, &outWarnings))
    {
    case revia::core::OwnerOverlayRead::Missing:
        return ReadSettings(data, outSettings);
    case revia::core::OwnerOverlayRead::Usable:
        break;
    case revia::core::OwnerOverlayRead::Unopenable:
    case revia::core::OwnerOverlayRead::Unusable:
        // Several shipped defaults are the risky side of their switch, so ignoring the file
        // would quietly bring back what the owner turned off. Every such setting is held on its
        // safe side instead until the file is readable again or Settings replaces it.
        outWarnings.push_back(std::string(revia::core::kOwnerOverlayUnusableWarning) + " (" + ownerOverlayPath +
                              "), so screen vision, app awareness, the cloud model, the trusted local API and building suggested "
                              "code are off, and every tool server asks first, until it is fixed or Settings starts a new one.");
        overlay = revia::core::FailClosedOwnerOverlay(data);
        break;
    }

    // The owner's choices are laid over the file before any field is read, so they pass the
    // same validation a value written in settings.json does.
    const appSettings initial = outSettings;
    json merged = data;
    if (!revia::core::ApplyOwnerOverrides(merged, overlay, outWarnings))
    {
        return ReadSettings(data, outSettings);
    }
    if (ReadSettings(merged, outSettings))
    {
        return true;
    }

    // Settings.json may have changed under a stale choice. Rather than drop every owner
    // choice, which could quietly bring back something the owner turned off, each one is
    // kept unless adding it is what makes the settings unusable.
    json accepted = data;
    for (const auto& [key, value] : overlay["values"].items())
    {
        // An entry the overlay pass above ignored (and warned about) is never copied: only a
        // boolean or a choice can be applied, and a hand-written value nested deep enough would
        // exhaust the stack in the copy.
        if (!revia::core::IsAcceptedOwnerValue(key, value))
            continue;
        json trial = accepted;
        std::vector<std::string> ignored;
        revia::core::ApplyOwnerOverrides(trial, {{"schemaVersion", 1}, {"values", {{key, value}}}}, ignored);
        appSettings probe = initial;
        if (ReadSettings(trial, probe))
        {
            accepted = std::move(trial);
        }
        else
        {
            outWarnings.push_back("Owner setting \"" + key + "\" was set aside because Config/settings.json does not accept it.");
        }
    }
    outSettings = initial;
    return ReadSettings(accepted, outSettings);
}

bool configManager::IsSafeProfileId(const std::string& profileId)
{
    // M2: profileId comes from user input (/profile <name>, and now the desktop profile
    // editor). Reject anything that could escape the Config/Profiles directory.
    return !profileId.empty() &&
        profileId.find('/') == std::string::npos &&
        profileId.find('\\') == std::string::npos &&
        profileId.find("..") == std::string::npos;
}

bool configManager::LoadProfile(const std::string& profileId, aiProfile& outProfile) const
{
    if (!IsSafeProfileId(profileId))
    {
        return false;
    }

    const std::string profileFile = profilePath + "/" + profileId + ".json";

    std::ifstream file(profileFile);

    if (!file.is_open())
    {
        std::error_code error;
        if (neutralProfilePath.empty() || std::filesystem::exists(profileFile, error) || error)
            return false;
        file.open(std::filesystem::path(neutralProfilePath) / (profileId + ".json"));
        if (!file.is_open())
            return false;
    }

    // H1: Guard against malformed JSON / wrongly-typed values.
    try
    {
        json data;
        file >> data;

        if (data.contains("id"))
        {
            outProfile.id = data["id"].get<std::string>();
        }

        if (data.contains("displayName"))
        {
            outProfile.displayName = data["displayName"].get<std::string>();
        }

        if (data.contains("description"))
        {
            outProfile.description = data["description"].get<std::string>();
        }

        if (data.contains("systemPrompt"))
        {
            outProfile.systemPrompt = data["systemPrompt"].get<std::string>();
        }

        // H3: memoryEnabled was previously ignored, so profiles that disable
        // memory had no effect. Parse it into the profile.
        if (data.contains("memoryEnabled"))
        {
            outProfile.bMemoryEnabled = data["memoryEnabled"].get<bool>();
        }

        // Absent, non-integer, or negative leaves the age undeclared, which Identity treats
        // as not adult. A typo therefore closes romance; it can never open it.
        if (data.contains("age") && data["age"].is_number_integer() && data["age"].get<int>() >= 0)
        {
            outProfile.age = data["age"].get<int>();
        }

        if (data.contains("presentsAsChild") && data["presentsAsChild"].is_boolean())
        {
            outProfile.bPresentsAsChild = data["presentsAsChild"].get<bool>();
        }

        if (data.contains("reviewerAllowances") && data["reviewerAllowances"].is_string())
        {
            outProfile.reviewerAllowances = data["reviewerAllowances"].get<std::string>();
        }

        if (data.contains("temperature"))
        {
            outProfile.temperature = data["temperature"].get<float>();
            outProfile.bHasTemperatureOverride = true;
        }

        if (data.contains("maxTokens"))
        {
            outProfile.maxTokens = data["maxTokens"].get<int>();
            outProfile.bHasMaxTokensOverride = true;
        }

        // Absent, misspelled, or a value from a newer build all land on Balanced. A
        // profile written before this field existed must keep working, and an
        // unreadable value must not silently grant the most permissive posture --
        // failing open to CharacterFirst would let a typo decide that Revia no longer
        // owes anyone an answer.
        if (data.contains("answerObligation") && data["answerObligation"].is_string())
        {
            const std::string obligation =
                Lowercase(data["answerObligation"].get<std::string>());
            if (obligation == "reliable")
            {
                outProfile.answerObligation = AnswerObligationMode::Reliable;
            }
            else if (obligation == "characterfirst" || obligation == "character_first" ||
                obligation == "character-first")
            {
                outProfile.answerObligation = AnswerObligationMode::CharacterFirst;
            }
            else if (obligation == "balanced")
            {
                outProfile.answerObligation = AnswerObligationMode::Balanced;
            }
            else
            {
                // Unrecognised. Same destination as an explicit "balanced", listed
                // separately so the recognised spellings stay readable and so this
                // branch is obviously the fallback rather than a fourth mode.
                outProfile.answerObligation = AnswerObligationMode::Balanced;
            }
        }

        // Optional declared opinions. Order is preserved but not meaningful; a subject
        // that repeats is applied twice and the second seed is refused as already held.
        if (data.contains("preferences") && data["preferences"].is_array())
        {
            for (const auto& entry : data["preferences"])
            {
                if (!entry.is_object() || !entry.contains("subject") ||
                    !entry["subject"].is_string())
                {
                    continue;
                }
                float strength = 0.0F;
                if (entry.contains("strength") && entry["strength"].is_number())
                {
                    strength = entry["strength"].get<float>();
                }
                outProfile.preferences.emplace_back(
                    entry["subject"].get<std::string>(), strength);
            }
        }

        // Optional starting personality. Only numbers are carried through; which names
        // are real traits, and what happens to one that is not, belongs to Identity.
        if (data.contains("personalityBaseline") &&
            data["personalityBaseline"].is_object())
        {
            for (const auto& entry : data["personalityBaseline"].items())
            {
                if (entry.value().is_number())
                {
                    outProfile.personalityBaseline[entry.key()] =
                        entry.value().get<float>();
                }
            }
        }
    }
    catch (const std::exception&)
    {
        return false;
    }

    if (outProfile.id.empty() || outProfile.displayName.empty() ||
        outProfile.systemPrompt.empty() ||
        (outProfile.bHasTemperatureOverride &&
            (outProfile.temperature < 0.0f || outProfile.temperature > 2.0f)) ||
        (outProfile.bHasMaxTokensOverride &&
            (outProfile.maxTokens < 1 || outProfile.maxTokens > 32768)))
    {
        return false;
    }

    return true;
}

std::vector<std::string> configManager::ListProfiles() const
{
    std::vector<std::string> profiles;
    for (const std::string& directory : {profilePath, neutralProfilePath})
    {
        std::error_code error;
        if (directory.empty() || !std::filesystem::is_directory(directory, error))
            continue;
        for (const auto& entry : std::filesystem::directory_iterator(directory, error))
        {
            if (entry.is_regular_file(error) && entry.path().extension() == ".json")
            {
                const std::string id = entry.path().stem().string();
                if (IsSafeProfileId(id))
                    profiles.push_back(id);
            }
        }
    }
    std::sort(profiles.begin(), profiles.end());
    profiles.erase(std::unique(profiles.begin(), profiles.end()), profiles.end());
    return profiles;
}

bool configManager::SaveProfile(const aiProfile& profile, std::string& outError) const
{
    if (!IsSafeProfileId(profile.id))
    {
        outError = "A profile id cannot be empty or contain a path separator.";
        return false;
    }
    // Stricter than the load-time containment rule on purpose: this creates a file name,
    // and a hand-authored profile with an unusual name must still keep loading.
    static const std::regex CreatableId(R"(^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$)");
    if (!std::regex_match(profile.id, CreatableId))
    {
        outError = "A profile id may use letters, numbers, dot, dash, and underscore, "
            "must start with a letter or number, and may be at most 64 characters.";
        return false;
    }
    if (profile.displayName.empty())
    {
        outError = "A profile needs a display name.";
        return false;
    }
    if (profile.systemPrompt.empty())
    {
        outError = "A profile needs a system prompt.";
        return false;
    }
    if (profile.bHasTemperatureOverride &&
        (profile.temperature < 0.0f || profile.temperature > 2.0f))
    {
        outError = "Temperature must be between 0.0 and 2.0.";
        return false;
    }
    if (profile.bHasMaxTokensOverride &&
        (profile.maxTokens < 1 || profile.maxTokens > 32768))
    {
        outError = "Reply limit must be between 1 and 32768 tokens.";
        return false;
    }

    const std::filesystem::path root(profilePath);
    std::error_code error;
    std::filesystem::create_directories(root, error);
    if (error)
    {
        outError = "The profile folder could not be created: " + error.message();
        return false;
    }
    const std::filesystem::path profileFile = root / (profile.id + ".json");

    // Read first so keys this loader does not understand survive the edit. A profile file
    // is hand-editable, and a desktop save must not silently drop what someone wrote.
    json document = json::object();
    {
        std::ifstream existing(profileFile);
        if (existing.is_open())
        {
            try
            {
                json parsed;
                existing >> parsed;
                if (parsed.is_object())
                {
                    document = std::move(parsed);
                }
            }
            catch (const std::exception&)
            {
                // A corrupt file is replaced rather than merged: there is nothing to keep.
                document = json::object();
            }
        }
    }

    document["id"] = profile.id;
    document["displayName"] = profile.displayName;
    document["description"] = profile.description;
    document["systemPrompt"] = profile.systemPrompt;
    document["memoryEnabled"] = profile.bMemoryEnabled;
    document["answerObligation"] =
        profile.answerObligation == AnswerObligationMode::Reliable ? "reliable"
        : profile.answerObligation == AnswerObligationMode::CharacterFirst
            ? "characterFirst"
            : "balanced";
    // The persona fields have no editor yet, so a save from the desktop carries their
    // defaults. A default must never erase what an author wrote by hand: a declared age and
    // reviewer allowances are only ever written, and a child flag is only ever set.
    if (profile.age >= 0)
    {
        document["age"] = profile.age;
    }
    if (profile.bPresentsAsChild)
    {
        document["presentsAsChild"] = true;
    }
    if (!profile.reviewerAllowances.empty())
    {
        document["reviewerAllowances"] = profile.reviewerAllowances;
    }
    if (profile.bHasTemperatureOverride)
    {
        document["temperature"] = profile.temperature;
    }
    else
    {
        document.erase("temperature");
    }
    if (profile.bHasMaxTokensOverride)
    {
        document["maxTokens"] = profile.maxTokens;
    }
    else
    {
        document.erase("maxTokens");
    }

    // Written beside the target and moved into place, so an interrupted save cannot leave
    // a half-written profile that the next startup refuses to load.
    const std::filesystem::path temporaryFile = profileFile.string() + ".tmp";
    {
        std::ofstream output(temporaryFile, std::ios::binary | std::ios::trunc);
        if (!output.is_open())
        {
            outError = "The profile file could not be opened for writing.";
            return false;
        }
        output << document.dump(2) << "\n";
        if (!output.good())
        {
            outError = "The profile file could not be written.";
            return false;
        }
    }
    std::filesystem::rename(temporaryFile, profileFile, error);
    if (error)
    {
        std::filesystem::remove(temporaryFile, error);
        outError = "The profile file could not be replaced.";
        return false;
    }
    return true;
}
