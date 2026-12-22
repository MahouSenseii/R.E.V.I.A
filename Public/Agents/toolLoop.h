#pragma once

#include "Agents/toolRegistry.h"
#include "Core/conversationMessage.h"
#include "Core/messageRouter.h"
#include "Intelligence/intelligenceTypes.h"
#include "LLM/privateMemoryAccess.h"
#include "LLM/responseTypes.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <vector>

namespace revia::agents
{

struct ToolLoopLimits
{
    // Model requests per turn, the final answer included.
    std::size_t maxSteps = 8;
    // Wall-clock budget for the whole loop. Past it the next request asks for text.
    std::chrono::milliseconds budget{90000};
    std::size_t maxCallsPerStep = 4;
    // Each result, and all results of the turn together, as the model will read them.
    std::size_t maxResultBytes = 4000;
    std::size_t maxTranscriptBytes = 12000;
    // Steps in a row that ran nothing new (repeats, refused or malformed calls) before the
    // model is asked to answer with what it has.
    std::size_t maxStalledSteps = 2;
};

// What a turn that offers tools is told about using them, after the person's message.
// Names only what `offered` holds.
[[nodiscard]] std::string ToolUseReplyNote(const ToolRegistry& offered, bool agentsRequested);

// Room for results that suits a model's context. The defaults were sized for 8K; a 32K model
// was being shown the first 4,000 bytes of a file it had space to read properly.
[[nodiscard]] ToolLoopLimits ToolLoopLimitsFor(int contextTokens);

// One line for the chat's activity view: "Searching the web for X", then its outcome.
struct ToolActivity
{
    // "Running", "Ready" or "Error".
    std::string phase;
    std::string tool;
    std::string message;
    double elapsedMilliseconds = -1.0;
};

// What the loop records about every call it was asked to make, whether or not it ran.
// The action runtime keeps its own audit for actions; this covers every tool.
struct ToolAuditRecord
{
    std::uint64_t turnId = 0;
    std::string tool;
    std::string callId;
    // SHA-256 of the raw arguments, so the record proves what was asked without copying it.
    std::string argumentsDigest;
    bool executed = false;
    bool succeeded = false;
    std::string outcome;
};

// Runs one conversational answer with tools: generate, and while the model asks for
// tools, validate each call against its schema, execute it through its owner, append the
// call and its bounded, untrusted result, and generate again. Up to maxSteps requests,
// under a time and transcript budget. Text arrives through onDelta exactly as one reply
// would, so the caller's ReplyStreamGate governs every word shown, including text the
// model writes beside its calls.
class ToolLoop
{
  public:
    using ActivityHandler = std::function<void(const ToolActivity&)>;
    using AuditHandler = std::function<void(const ToolAuditRecord&)>;
    // Called once when the backend cannot take tools at all, before the loop answers
    // without them. The runtime uses it to restore its deterministic routers.
    using UnavailableHandler = std::function<void()>;
    using GeneratedMediaHandler = std::function<void(const std::vector<conversationMediaReference>&)>;

    explicit ToolLoop(ToolRegistry registry, ToolLoopLimits limits = {});

    void SetActivityHandler(ActivityHandler handler);
    void SetAuditHandler(AuditHandler handler);
    void SetUnavailableHandler(UnavailableHandler handler);
    // Receipts also reach the owner after revocation so it can retire unpublished artifacts.
    void SetGeneratedMediaHandler(GeneratedMediaHandler handler);
    // The turn's admission; checked before every request and every call.
    void SetAdmission(std::function<bool()> admission);
    void SetTurnId(std::uint64_t turnId);
    // Calls the runtime makes itself, from the person's own words, before the model's
    // first step. They are validated, executed, audited and budgeted exactly as a call the
    // model asks for, and the first request already carries their results.
    void SetOpeningCalls(std::vector<llm::ToolCall> calls);
    // A call this turn has to make, because the person's own words asked for it. A model
    // that ends its answer without asking for that tool has the call made for it, through
    // the same validation, executor and audit, and one more step to say what came of it.
    // A call the model does make for that tool, accepted or refused, settles it.
    void SetRequiredCall(llm::ToolCall call);

    [[nodiscard]] bool Active() const;
    [[nodiscard]] const ToolRegistry& Registry() const;

    [[nodiscard]] responseOutput Run(const messageRouter& router, const std::string& input, const std::vector<conversationMessage>& context,
        std::stop_token stopToken, const messageRouter::DeltaHandler& onDelta, const intelligence::IntelligenceDecision& decision,
        llm::PrivateMemoryAccess memoryAccess) const;

    // A result as the model reads it: labelled as untrusted data, runtime markers
    // neutralized, and cut to `maximumBytes` on a character boundary.
    [[nodiscard]] static std::string FormatResult(const std::string& tool, const ToolExecution& execution, std::size_t maximumBytes);

  private:
    // What one turn has used and already learned.
    struct TurnState
    {
        std::size_t transcriptBytes = 0;
        std::size_t executed = 0;
        std::size_t ranThisStep = 0;
        // Calls that succeeded, by tool and arguments.
        std::set<std::string> answered;
    };
    [[nodiscard]] std::vector<llm::ToolResult> Execute(
        const std::vector<llm::ToolCall>& calls, const ToolCallContext& context, TurnState& state) const;
    [[nodiscard]] std::string ToolNames() const;

    ToolRegistry registry;
    ToolLoopLimits limits;
    ActivityHandler activity;
    AuditHandler audit;
    UnavailableHandler unavailable;
    GeneratedMediaHandler generatedMedia;
    std::function<bool()> admission;
    std::uint64_t turnId = 0;
    std::vector<llm::ToolCall> openingCalls;
    std::optional<llm::ToolCall> requiredCall;
};

} // namespace revia::agents
