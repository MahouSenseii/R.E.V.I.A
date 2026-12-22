#include "LLM/endpointSettings.h"
#include "LLM/LLamaCPP/llamaCppServerProcess.h"
#include "Core/logger.h"

#include <filesystem>
#include <algorithm>
#include <cstdint>
#include <fstream>
#include <initializer_list>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <dxgi1_2.h>
#include <windows.h>
#endif

namespace
{

#ifdef _WIN32
std::wstring Utf8ToWide(const std::string& value)
{
    if (value.empty())
    {
        return {};
    }

    const int requiredLength = MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        value.data(),
        static_cast<int>(value.size()),
        nullptr,
        0);
    if (requiredLength <= 0)
    {
        return {};
    }

    std::wstring converted(static_cast<std::size_t>(requiredLength), L'\0');
    const int convertedLength = MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        value.data(),
        static_cast<int>(value.size()),
        converted.data(),
        requiredLength);
    if (convertedLength != requiredLength)
    {
        return {};
    }
    return converted;
}

std::wstring QuoteWindowsArgument(const std::wstring& argument)
{
    if (argument.find_first_of(L" \t\n\v\"") == std::wstring::npos)
    {
        return argument;
    }

    std::wstring quoted = L"\"";
    std::size_t backslashCount = 0;
    for (const wchar_t character : argument)
    {
        if (character == L'\\')
        {
            ++backslashCount;
            continue;
        }

        if (character == L'\"')
        {
            quoted.append(backslashCount * 2 + 1, L'\\');
            quoted.push_back(character);
            backslashCount = 0;
            continue;
        }

        quoted.append(backslashCount, L'\\');
        backslashCount = 0;
        quoted.push_back(character);
    }

    quoted.append(backslashCount * 2, L'\\');
    quoted.push_back(L'\"');
    return quoted;
}

std::string WindowsError(const std::string& operation)
{
    return operation + " failed with Windows error " + std::to_string(GetLastError()) + ".";
}

std::filesystem::path ResolveRuntimePath(const std::string& configured)
{
    const std::filesystem::path value(configured);
    if (value.is_absolute())
    {
        return value.lexically_normal();
    }
    std::error_code error;
    const std::filesystem::path current = std::filesystem::absolute(value, error).lexically_normal();
    if (!error && std::filesystem::exists(current))
    {
        return current;
    }
    std::vector<wchar_t> module(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size()));
    if (length > 0 && length < module.size())
    {
        const std::filesystem::path executableDirectory =
            std::filesystem::path(std::wstring(module.data(), length)).parent_path();
        for (const std::filesystem::path& root : {
            executableDirectory,
            executableDirectory.parent_path(),
            executableDirectory.parent_path().parent_path()})
        {
            const std::filesystem::path candidate = (root / value).lexically_normal();
            if (std::filesystem::exists(candidate))
            {
                return candidate;
            }
        }
    }
    return current;
}

std::uint64_t DedicatedVideoMemoryMiB()
{
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1),
        reinterpret_cast<void**>(&factory))))
    {
        return 0;
    }

    std::uint64_t largestBytes = 0;
    for (UINT index = 0;; ++index)
    {
        IDXGIAdapter1* adapter = nullptr;
        const HRESULT result = factory->EnumAdapters1(index, &adapter);
        if (result == DXGI_ERROR_NOT_FOUND)
        {
            break;
        }
        if (FAILED(result) || !adapter)
        {
            break;
        }

        DXGI_ADAPTER_DESC1 description{};
        if (SUCCEEDED(adapter->GetDesc1(&description)) &&
            (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0)
        {
            largestBytes = std::max<std::uint64_t>(
                largestBytes,
                description.DedicatedVideoMemory);
        }
        adapter->Release();
    }
    factory->Release();
    return largestBytes / (1024ull * 1024ull);
}

std::uint64_t SystemMemoryMiB()
{
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    return GlobalMemoryStatusEx(&status)
        ? status.ullTotalPhys / (1024ull * 1024ull)
        : 0;
}

int AutomaticContextSize(const std::uint64_t videoMemory, const std::uint64_t systemMemory)
{
    int gpuLimit = 4096;
    if (videoMemory >= 23500)
    {
        gpuLimit = 65536;
    }
    else if (videoMemory >= 15500)
    {
        gpuLimit = 32768;
    }
    else if (videoMemory >= 11500)
    {
        gpuLimit = 16384;
    }
    // An 8-GiB adapter can run the 8B Q4 model well, but an 8192-token KV cache plus
    // normal desktop VRAM growth left too little transient allocation room. Keep this
    // tier latency-first; larger adapters still scale their context automatically.

    int memoryLimit = 4096;
    if (systemMemory >= 60000)
    {
        memoryLimit = 65536;
    }
    else if (systemMemory >= 30000)
    {
        memoryLimit = 32768;
    }
    else if (systemMemory >= 15000)
    {
        memoryLimit = 8192;
    }
    return std::min(gpuLimit, memoryLimit);
}
#endif

} // namespace

bool IsQuantizedKvCacheType(const std::string& type)
{
    return type.size() > 1 && (type[0] == 'q' || type.starts_with("iq"));
}

std::vector<std::string> BuildLlamaServerArguments(
    const llmSettings& settings, const bool embeddingMode, const std::string& pooling, const std::string& device)
{
    // Context is an explicit budget, not a prize to maximize. The resource plan still
    // decides fitting and placement, while each role keeps the bounded context selected
    // for it.
    std::vector<std::string> arguments = {"--host", settings.host, "--port", std::to_string(settings.port), "--ctx-size",
        std::to_string(settings.contextSize), "--parallel", std::to_string(settings.parallelRequests)};
    const auto add = [&arguments](std::initializer_list<std::string> values)
    { arguments.insert(arguments.end(), values.begin(), values.end()); };
    if (settings.cpuThreads > 0)
        add({"--threads", std::to_string(settings.cpuThreads)});
    if (settings.cpuBatchThreads > 0)
        add({"--threads-batch", std::to_string(settings.cpuBatchThreads)});
    if (settings.ramCacheMiB >= 0)
        add({"--cache-ram", std::to_string(settings.ramCacheMiB)});
    if (!settings.modelLoadMode.empty() && settings.modelLoadMode != "auto")
        add({"--load-mode", settings.modelLoadMode});
    if (!settings.apiKey.empty())
        add({"--api-key", settings.apiKey});
    // /slots shows every slot's prompt text to any caller that holds the key. Revia
    // never reads it.
    add({"--no-slots"});
    if (embeddingMode)
    {
        add({"--embedding", "--pooling", pooling, "--device", device});
        // An embedding input must fit one physical batch. The 512-token default refused
        // long recall queries (up to about 4,000 characters), so the batch matches the
        // embedding context instead.
        const std::string batch = std::to_string(std::max(512, settings.contextSize));
        add({"--batch-size", batch, "--ubatch-size", batch});
        return arguments;
    }
    // The model's own Jinja chat template. Native tool calling and enable_thinking both
    // depend on it; recent llama.cpp builds default to it, and saying so keeps a build
    // with the older default from silently dropping tools.
    add({"--jinja"});
    // For a hybrid model such as Qwen3.5 the server can resume a prompt only from a saved
    // checkpoint, and by default it keeps them at least 8,192 tokens apart, which is more
    // than a whole conversation here. The turn after a tool use then found none close and
    // re-read the chat from its start: about 2,600 tokens and 0.78 s on the 9B, against
    // about 1,330 tokens and 0.44 s with checkpoints 512 tokens apart. Ordinary turns read
    // about 50 ms less. No spacing at all was faster still after a tool, but saving that
    // many checkpoints added about 40 ms to every turn.
    add({"--checkpoint-min-step", "512"});
    if (settings.bVisionEnabled && settings.imageMinTokens > 0)
        add({"--image-min-tokens", std::to_string(std::min(settings.imageMinTokens, 4096))});
    if (settings.batchSize > 0)
        add({"--batch-size", std::to_string(settings.batchSize)});
    if (settings.microBatchSize > 0)
        add({"--ubatch-size", std::to_string(settings.microBatchSize)});
    if (!settings.device.empty() && settings.device != "auto")
    {
        add({"--device", settings.device, "--split-mode", settings.splitMode});
        if (!settings.tensorSplit.empty())
            add({"--tensor-split", settings.tensorSplit});
    }
    if (settings.bAutoTune)
    {
        // Anything still waiting to load into VRAM is added to the fit target so
        // llama.cpp leaves room for it rather than claiming it first.
        const int fitTarget = settings.autoFitTargetMiB + (settings.reservedVramMiB > 0 ? settings.reservedVramMiB : 0);
        add({"--n-gpu-layers", "auto", "--fit", "on", "--fit-target",
            settings.fitTargetMiB.empty() ? std::to_string(fitTarget) : settings.fitTargetMiB});
    }
    else
    {
        add({"--fit", "off"});
    }
    if (settings.bExpertCache)
        add({"--moe-cache-fit"});
    // A quantized V cache cannot run without flash attention, and "auto" may resolve to
    // off on a device without support, which fails the context outright. Ask for it.
    const bool quantizedCache = IsQuantizedKvCacheType(settings.kvCacheType);
    add({"--flash-attn", quantizedCache ? "on" : "auto"});
    if (!settings.kvCacheType.empty())
        add({"--cache-type-k", settings.kvCacheType, "--cache-type-v", settings.kvCacheType});
    return arguments;
}

std::optional<llamaPromptBatch> ParseLlamaContextBatch(const std::string_view log)
{
    // The value after "<key> =" on a context line, or -1. "n_ubatch" does not contain
    // "n_batch", so the two keys cannot be confused.
    const auto valueOf = [](const std::string_view line, const std::string_view key) -> long long
    {
        const auto found = line.find(key);
        if (found == std::string_view::npos)
            return -1;
        auto position = line.find_first_not_of(' ', found + key.size());
        if (position == std::string_view::npos || line[position] != '=')
            return -1;
        position = line.find_first_not_of(' ', position + 1);
        long long value = 0;
        std::size_t digits = 0;
        for (; position < line.size() && line[position] >= '0' && line[position] <= '9'; ++position)
        {
            if (++digits > 7)
                return -1;
            value = value * 10 + (line[position] - '0');
        }
        return digits == 0 ? -1 : value;
    };

    std::optional<int> logical;
    std::size_t start = 0;
    while (start < log.size())
    {
        const auto end = std::min(log.find('\n', start), log.size());
        const auto line = log.substr(start, end - start);
        start = end + 1;
        // Current builds print "llama_context:", builds before the 2025 context rewrite
        // printed "llama_new_context_with_model:". Other lines are not the context's.
        if (line.find("llama_context:") == std::string_view::npos &&
            line.find("llama_new_context_with_model:") == std::string_view::npos)
            continue;
        if (const auto value = valueOf(line, "n_batch"); value > 0 && value <= 1'000'000)
            logical = static_cast<int>(value);
        else if (const auto physical = valueOf(line, "n_ubatch"); physical > 0 && physical <= 1'000'000 && logical)
            return llamaPromptBatch{*logical, static_cast<int>(physical)};
    }
    return std::nullopt;
}

llamaHardwareMemory DetectLlamaHardwareMemory()
{
#ifdef _WIN32
    return {DedicatedVideoMemoryMiB(), SystemMemoryMiB()};
#else
    return {};
#endif
}

llamaHardwarePlan PlanLlamaHardware(const std::uint64_t dedicatedVideoMemoryMiB,
    const std::uint64_t systemMemoryMiB, const int reservedVramMiB)
{
    llamaHardwarePlan plan;
#ifdef _WIN32
    plan.contextTokens = AutomaticContextSize(
        dedicatedVideoMemoryMiB,
        systemMemoryMiB);
#else
    (void)dedicatedVideoMemoryMiB;
    (void)systemMemoryMiB;
#endif

    const std::uint64_t reservation = reservedVramMiB > 0
        ? static_cast<std::uint64_t>(reservedVramMiB)
        : 0;
    const std::uint64_t usableVideoMemory = dedicatedVideoMemoryMiB > reservation
        ? dedicatedVideoMemoryMiB - reservation
        : 0;
    if (usableVideoMemory >= 43000 && systemMemoryMiB >= 60000)
    {
        plan.parallelRequests = 3;
    }
    else if (usableVideoMemory >= 19000 && systemMemoryMiB >= 30000)
    {
        plan.parallelRequests = 2;
    }
    return plan;
}

llamaCppServerProcess::~llamaCppServerProcess()
{
#ifdef _WIN32
    if (processHandle == nullptr)
    {
        return;
    }

    if (bShutdownOnExit)
    {
        Stop();
    }
    else
    {
        if (jobHandle != nullptr)
        {
            CloseHandle(static_cast<HANDLE>(jobHandle));
            jobHandle = nullptr;
        }
        CloseHandle(static_cast<HANDLE>(processHandle));
        processHandle = nullptr;
    }
#endif
}

std::optional<llamaPromptBatch> llamaCppServerProcess::LaunchedPromptBatch() const
{
    if (stderrLog.empty())
        return std::nullopt;
    std::ifstream stream(stderrLog, std::ios::binary);
    if (!stream.seekg(static_cast<std::streamoff>(stderrLaunchOffset)))
        return std::nullopt;
    // The context is built right after the model loads. The bound keeps a long-running
    // server's request lines out of the read.
    std::string text(std::size_t{1} << 20, '\0');
    stream.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<std::size_t>(stream.gcount()));
    return ParseLlamaContextBatch(text);
}

bool llamaCppServerProcess::Start(const llmSettings& settings, std::string& outError)
{
    return StartInternal(settings, false, "", "", outError);
}

bool llamaCppServerProcess::StartEmbedding(const embeddingSettings& settings, std::string& outError)
{
    llmSettings launchSettings;
    launchSettings.host = settings.host;
    launchSettings.port = settings.port;
    launchSettings.modelName = settings.modelName;
    launchSettings.logDirectory = settings.logDirectory;
    launchSettings.apiKey = settings.apiKey;
    launchSettings.serverExecutable = settings.serverExecutable;
    launchSettings.modelPath = settings.modelPath;
    launchSettings.contextSize = settings.contextSize;
    launchSettings.parallelRequests = settings.parallelRequests;
    launchSettings.cpuThreads = settings.cpuThreads;
    launchSettings.cpuBatchThreads = settings.cpuBatchThreads;
    launchSettings.ramCacheMiB = settings.ramCacheMiB;
    launchSettings.modelLoadMode = settings.modelLoadMode;
    launchSettings.bAutoTune = false;
    launchSettings.bShutdownServerOnExit = settings.bShutdownServerOnExit;
    return StartInternal(
        launchSettings,
        true,
        settings.pooling,
        settings.device,
        outError);
}

bool llamaCppServerProcess::StartInternal(const llmSettings& settings,
    const bool embeddingMode, const std::string& pooling, const std::string& device, std::string& outError)
{
    outError.clear();
    stderrLog.clear();

#ifndef _WIN32
    (void)settings;
    outError = "Automatic llama.cpp startup is currently supported on Windows only.";
    return false;
#else
    if (processHandle != nullptr)
    {
        if (IsRunning())
        {
            outError = "Revia already owns a llama.cpp server process.";
            return false;
        }

        // A crashed child still leaves a valid Windows process handle. Release that
        // stale handle so the same owner can relaunch the server on the next turn.
        Stop();
    }

    const std::filesystem::path executable = ResolveRuntimePath(settings.serverExecutable);
    const std::filesystem::path model = ResolveRuntimePath(settings.modelPath);
    std::error_code pathError;
    if (!std::filesystem::is_regular_file(executable, pathError))
    {
        outError = "llama.cpp server executable was not found: " + settings.serverExecutable;
        return false;
    }
    pathError.clear();
    if (!std::filesystem::is_regular_file(model, pathError))
    {
        outError = "llama.cpp model was not found: " + settings.modelPath;
        return false;
    }

    const std::wstring executableWide = executable.wstring();
    const std::wstring modelWide = model.wstring();
    const std::wstring hostWide = Utf8ToWide(settings.host);
    if (executableWide.empty() || modelWide.empty() || hostWide.empty())
    {
        outError = "llama.cpp startup settings contain a path or host that Windows could not encode.";
        return false;
    }

    std::wstring commandLine = QuoteWindowsArgument(executableWide) + L" --model " + QuoteWindowsArgument(modelWide);
    std::string option;
    for (const std::string& argument : BuildLlamaServerArguments(settings, embeddingMode, pooling, device))
    {
        const std::wstring wide = Utf8ToWide(argument);
        if (wide.empty() && !argument.empty())
        {
            // Names the option, never the value: one of them is the API key.
            outError = "The llama.cpp startup value for " + option + " could not be encoded by Windows.";
            return false;
        }
        if (argument.starts_with("--"))
            option = argument;
        commandLine += L" " + QuoteWindowsArgument(wide);
    }
    if (!embeddingMode && settings.bVisionEnabled)
    {
        const std::filesystem::path projector = ResolveRuntimePath(settings.multimodalProjectorPath);
        if (!std::filesystem::is_regular_file(projector, pathError))
        {
            outError = "The configured multimodal projector was not found: " + settings.multimodalProjectorPath;
            return false;
        }
        // No --media-path: Revia sends every image inline as a base64 data URL, and the
        // flag would let any request read local files from that directory by name.
        commandLine += L" --mmproj " + QuoteWindowsArgument(projector.wstring());
    }
    std::vector<wchar_t> mutableCommandLine(commandLine.begin(), commandLine.end());
    mutableCommandLine.push_back(L'\0');

    std::filesystem::create_directories((settings.logDirectory.empty() ? ReviaLogDirectory() : settings.logDirectory), pathError);
    if (pathError)
    {
        outError = "Could not create the llama.cpp log directory: " + pathError.message();
        return false;
    }

    SECURITY_ATTRIBUTES securityAttributes{};
    securityAttributes.nLength = sizeof(securityAttributes);
    securityAttributes.bInheritHandle = TRUE;

    // One log pair per chat worker. Main, Fast, and Expert used to append to the same
    // file, so their load and placement lines interleaved and none of them could be
    // read on its own. The port is the worker's identity (8080 Main, 8082 Fast, 8083
    // Expert by default), matching the qwen-tts-<port> convention.
    const std::wstring logStem = embeddingMode
        ? (std::filesystem::path((settings.logDirectory.empty() ? ReviaLogDirectory() : settings.logDirectory)) / L"embedding-server").wstring()
        : (std::filesystem::path((settings.logDirectory.empty() ? ReviaLogDirectory() : settings.logDirectory)) / L"llama-server-").wstring() + std::to_wstring(settings.port);
    const std::wstring stdoutPath = logStem + L".stdout.log";
    const std::wstring stderrPath = logStem + L".stderr.log";

    const HANDLE standardOutput = CreateFileW(
        stdoutPath.c_str(),
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        &securityAttributes,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (standardOutput == INVALID_HANDLE_VALUE)
    {
        outError = WindowsError("Opening the llama.cpp stdout log");
        return false;
    }

    const HANDLE standardError = CreateFileW(
        stderrPath.c_str(),
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        &securityAttributes,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (standardError == INVALID_HANDLE_VALUE)
    {
        outError = WindowsError("Opening the llama.cpp stderr log");
        CloseHandle(standardOutput);
        return false;
    }
    // The append-only handle cannot report the length, so ask the file system. Without a
    // length, the earlier launches' lines could not be told apart, and none are read.
    std::error_code lengthError;
    const auto existingLength = std::filesystem::file_size(std::filesystem::path(stderrPath), lengthError);
    if (!lengthError)
    {
        stderrLog = std::filesystem::path(stderrPath);
        stderrLaunchOffset = existingLength;
    }

    const HANDLE standardInput = CreateFileW(
        L"NUL",
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        &securityAttributes,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (standardInput == INVALID_HANDLE_VALUE)
    {
        outError = WindowsError("Opening the llama.cpp null input");
        CloseHandle(standardError);
        CloseHandle(standardOutput);
        return false;
    }

    STARTUPINFOW startupInfo{};
    startupInfo.cb = sizeof(startupInfo);
    startupInfo.dwFlags = STARTF_USESTDHANDLES;
    startupInfo.hStdInput = standardInput;
    startupInfo.hStdOutput = standardOutput;
    startupInfo.hStdError = standardError;

    PROCESS_INFORMATION processInformation{};
    const std::wstring workingDirectory = executable.parent_path().wstring();
    const DWORD creationFlags = CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT |
        (settings.bShutdownServerOnExit ? CREATE_SUSPENDED : 0);
    const BOOL created = CreateProcessW(
        executableWide.c_str(),
        mutableCommandLine.data(),
        nullptr,
        nullptr,
        TRUE,
        creationFlags,
        nullptr,
        workingDirectory.empty() ? nullptr : workingDirectory.c_str(),
        &startupInfo,
        &processInformation);
    const DWORD createError = created ? ERROR_SUCCESS : GetLastError();

    CloseHandle(standardInput);
    CloseHandle(standardError);
    CloseHandle(standardOutput);

    if (!created)
    {
        SetLastError(createError);
        outError = WindowsError("Starting llama.cpp");
        return false;
    }

    if (settings.bShutdownServerOnExit)
    {
        const HANDLE job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (job != nullptr &&
            SetInformationJobObject(
                job,
                JobObjectExtendedLimitInformation,
                &limits,
                sizeof(limits)) &&
            AssignProcessToJobObject(job, processInformation.hProcess))
        {
            jobHandle = job;
        }
        else if (job != nullptr)
        {
            CloseHandle(job);
        }

        if (ResumeThread(processInformation.hThread) == static_cast<DWORD>(-1))
        {
            const DWORD resumeError = GetLastError();
            if (jobHandle != nullptr)
            {
                CloseHandle(static_cast<HANDLE>(jobHandle));
                jobHandle = nullptr;
            }
            TerminateProcess(processInformation.hProcess, 1);
            CloseHandle(processInformation.hThread);
            CloseHandle(processInformation.hProcess);
            SetLastError(resumeError);
            outError = WindowsError("Resuming llama.cpp");
            return false;
        }
    }

    CloseHandle(processInformation.hThread);
    processHandle = processInformation.hProcess;
    bShutdownOnExit = settings.bShutdownServerOnExit;
    return true;
#endif
}

bool llamaCppServerProcess::IsRunning() const
{
#ifndef _WIN32
    return false;
#else
    if (processHandle == nullptr)
    {
        return false;
    }

    DWORD exitCode = 0;
    return GetExitCodeProcess(static_cast<HANDLE>(processHandle), &exitCode) &&
        exitCode == STILL_ACTIVE;
#endif
}

bool llamaCppServerProcess::WasStartedByRevia() const
{
#ifdef _WIN32
    return processHandle != nullptr;
#else
    return false;
#endif
}

void llamaCppServerProcess::Stop()
{
#ifdef _WIN32
    if (processHandle == nullptr)
    {
        return;
    }

    const HANDLE handle = static_cast<HANDLE>(processHandle);
    DWORD exitCode = 0;
    if (GetExitCodeProcess(handle, &exitCode) && exitCode == STILL_ACTIVE)
    {
        if (jobHandle != nullptr)
        {
            CloseHandle(static_cast<HANDLE>(jobHandle));
            jobHandle = nullptr;
        }
        else
        {
            TerminateProcess(handle, 0);
        }
        WaitForSingleObject(handle, 1000);
    }
    else if (jobHandle != nullptr)
    {
        CloseHandle(static_cast<HANDLE>(jobHandle));
        jobHandle = nullptr;
    }

    CloseHandle(handle);
    processHandle = nullptr;
#endif
}
