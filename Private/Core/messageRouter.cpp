#include "Core/conversationMessage.h"
#include "Core/profile.h"
#include "LLM/backendTypes.h"
#include "LLM/embeddingTypes.h"
#include "LLM/endpointSettings.h"
#include "LLM/responseTypes.h"
#include "Memory/memoryTypes.h"
#include "Core/messageRouter.h"
#include "Core/runtimePath.h"
#include "LLM/LLamaCPP/ggufModel.h"

#include <algorithm>
#include <cctype>
#include <utility>

namespace
{
std::uint64_t ArtifactMiB(const std::string& modelPath, const std::string& projectorPath = {})
{
    std::error_code error;
    std::uintmax_t bytes = revia::llm::InspectGgufModel(
        revia::core::ResolveRuntimePath(modelPath)).totalBytes;
    if (!projectorPath.empty())
    {
        error.clear();
        const std::uintmax_t projector = std::filesystem::file_size(
            revia::core::ResolveRuntimePath(projectorPath), error);
        if (!error) bytes += projector;
    }
    return static_cast<std::uint64_t>((bytes + 1024 * 1024 - 1) / (1024 * 1024));
}
}
messageRouter::messageRouter() = default;

messageRouter::messageRouter(std::string memoryDatabasePath)
    : llm(memoryDatabasePath), fastLlm(memoryDatabasePath), expertLlm(std::move(memoryDatabasePath))
{
}

messageRouter::~messageRouter() = default;

responseOutput messageRouter::RouteMessage(const std::string& message, const std::vector<conversationMessage>& context,
    const std::stop_token stopToken, DeltaHandler onDelta, const revia::intelligence::IntelligenceDecision& decision,
    const revia::llm::PrivateMemoryAccess memoryAccess, const revia::llm::ToolExchange* tools) const
{
    responseOutput output;

    if (message.empty())
    {
        output.bSuccess = false;
        output.response = "I didn't hear anything.";
        output.reason = "Input message was empty.";
        return output;
    }

    // Taken once, here, so the cloud attempt and the local route share them and neither
    // is left behind for a later request.
    ReasoningHandler onReasoning;
    std::optional<revia::llm::cloud::CloudTurnRequest> cloudTurn;
    {
        std::lock_guard lock(reasoningMutex);
        // A tool loop asks several times for one answer, and every step may think. The
        // runtime clears the handler itself when that turn ends.
        onReasoning = tools != nullptr ? pendingReasoning : std::exchange(pendingReasoning, {});
        cloudTurn = std::exchange(pendingCloud, std::nullopt);
    }
    std::string cloudNote;
    if (cloudTurn)
    {
        responseOutput answered = cloud.GenerateResponse(context, *cloudTurn, stopToken, onDelta, onReasoning);
        // An explicit request is answered by the cloud or refused in plain words. A reply
        // that already streamed cannot be replaced either. Only an automatic attempt that
        // produced nothing falls through to the local route.
        if (answered.bSuccess || cloudTurn->bExplicit || answered.bWasStreamed || stopToken.stop_requested())
        {
            answered.requestedTier = revia::intelligence::ToString(decision.requestedTier);
            answered.selectedTier = "Cloud";
            answered.selectedModel = "cloud:" + cloud.Settings().model;
            answered.routingReason = decision.reason +
                (cloudTurn->bExplicit ? " The user asked the optional cloud model." : " This hard turn went to the optional cloud model.");
            answered.routingConfidence = decision.confidence;
            answered.reasoningMode = revia::intelligence::ToString(decision.mode);
            return answered;
        }
        cloudNote = "Cloud model not used: " + answered.reason;
    }

    const llmService* selected = &llm;
    // Declared here so it lives until the end of this call. A lease released at the end
    // of the switch would free the model while it is still generating.
    revia::intelligence::ModelLifetimeCoordinator::Lease expertLease;
    revia::intelligence::IntelligenceTier effectiveTier =
        revia::intelligence::IntelligenceTier::Main;
    std::string selectedTier = "Main";
    std::string fallbackReason;
    std::string routingNote;
    // Pictures attached to the message need a projector, which the Fast brain never has.
    const bool carriesImages =
        std::any_of(context.begin(), context.end(), [](const conversationMessage& entry) { return !entry.images.empty(); });
    switch (decision.selectedTier)
    {
        case revia::intelligence::IntelligenceTier::Fast:
            if (carriesImages)
            {
                routingNote = " The message carries pictures, which only Main's vision projector can read.";
            }
            else if (FastIsSlowerThanMain() && llm.IsBackendAvailable())
            {
                // Small is not fast when small is on the CPU. Every reply carries the
                // system prompt and her state -- about 2,500 tokens -- and the CPU
                // brain reads those at ~270 tokens/s: "how are you" waited 8-10 s for
                // its first word, where Main on the GPU starts in about half a second.
                // The reasoning mode stays Fast, so the answer is still a brief one.
                routingNote = " The Fast brain runs on the CPU, so Main on the GPU "
                    "answered this short turn sooner.";
            }
            else if (fastConfigured && fastLlm.IsBackendAvailable())
            {
                selected = &fastLlm;
                effectiveTier = revia::intelligence::IntelligenceTier::Fast;
                selectedTier = "Fast";
            }
            else fallbackReason = "Fast endpoint unavailable; used Main.";
            break;
        case revia::intelligence::IntelligenceTier::Expert:
        case revia::intelligence::IntelligenceTier::ExpertVision:
            // Cold is not unavailable. When a coordinator is managing this tier, being
            // unloaded is a reason to load it rather than a reason to give up on it --
            // and the lease it hands back is held for the whole generation below, so
            // the idle sweep cannot put the model away underneath the answer it is
            // producing. With no coordinator this is exactly the question it always
            // was, and the behaviour is unchanged.
            if (expertConfigured)
            {
                const bool managed = lifetime != nullptr &&
                    lifetime->IsManaged(revia::intelligence::IntelligenceTier::Expert);
                if (managed)
                {
                    expertLease = lifetime->Acquire(
                        revia::intelligence::IntelligenceTier::Expert, stopToken);
                }
                // A managed tier is usable exactly when it was acquired, because
                // acquiring it is what brings it back. An unmanaged one is usable when
                // its endpoint answers, which is the only question this ever asked.
                const bool usable = managed
                    ? static_cast<bool>(expertLease) : expertLlm.IsBackendAvailable();
                if (usable)
                {
                    selected = &expertLlm;
                    effectiveTier = revia::intelligence::IntelligenceTier::Expert;
                    selectedTier = decision.selectedTier ==
                        revia::intelligence::IntelligenceTier::ExpertVision
                            ? "ExpertVision" : "Expert";
                }
                else fallbackReason =
                    "Expert endpoint unavailable; used Main in Deep mode.";
            }
            else fallbackReason = "Expert endpoint unavailable; used Main in Deep mode.";
            break;
        case revia::intelligence::IntelligenceTier::Vision:
            selectedTier = "Vision";
            break;
        default:
            break;
    }

    if (fastConfigured && selected != &fastLlm && !carriesImages &&
        !selected->IsBackendAvailable(stopToken) && fastLlm.IsBackendAvailable(stopToken))
    {
        selected = &fastLlm;
        effectiveTier = revia::intelligence::IntelligenceTier::Fast;
        selectedTier = "Fast";
        fallbackReason = "Preferred endpoint unavailable; used the Fast brain.";
    }

    residency.BeginInference(effectiveTier, "interactive");
    DeltaHandler retryDelta = onDelta;
    // IntelligenceRouter owns the reasoning mode. In particular, a completed visible
    // self-inquiry changes the final-answer decision to Fast so the model does not spend
    // the same response allowance on a second, hidden deliberation.
    const bool deepReasoning =
        decision.mode == revia::intelligence::ReasoningMode::Deep;
    responseOutput routed = selected->GenerateResponse(
        context,
        stopToken,
        std::move(onDelta),
        deepReasoning,
        memoryAccess,
        onReasoning,
        tools);
    residency.EndInference(effectiveTier);
    const bool contextRejected = !routed.bSuccess &&
        routed.reason.find("HTTP status 400") != std::string::npos;
    if (contextRejected && selected != &llm && !stopToken.stop_requested() &&
        llm.IsBackendAvailable())
    {
        const std::string rejectedTier = selectedTier;
        residency.BeginInference(
            revia::intelligence::IntelligenceTier::Main, "fallback");
        routed = llm.GenerateResponse(
            context,
            stopToken,
            std::move(retryDelta),
            deepReasoning,
            memoryAccess,
            onReasoning,
            tools);
        residency.EndInference(revia::intelligence::IntelligenceTier::Main);
        selected = &llm;
        effectiveTier = revia::intelligence::IntelligenceTier::Main;
        selectedTier = "Main";
        fallbackReason = rejectedTier +
            " rejected the bounded request; used Main instead.";
    }
    routed.requestedTier = revia::intelligence::ToString(decision.requestedTier);
    routed.selectedTier = selectedTier;
    routed.selectedModel = ConfiguredModelName(*selected);
    routed.routingReason = decision.reason + routingNote;
    routed.routingConfidence = decision.confidence;
    if (!cloudNote.empty())
        fallbackReason = fallbackReason.empty() ? cloudNote : cloudNote + " " + fallbackReason;
    routed.bRoutingFallback = !fallbackReason.empty();
    routed.routingFallbackReason = std::move(fallbackReason);
    routed.reasoningMode = revia::intelligence::ToString(decision.mode);
    return routed;
}

responseOutput messageRouter::ReviewCode(const std::string& instructions, const std::string& material, const std::string& schema,
    const std::stop_token stopToken, const revia::llm::CodeReviewPurpose purpose) const
{
    return OnReviewModel(purpose, stopToken, [&](const llmService& service)
        { return service.GenerateCodeReview(instructions, material, schema, stopToken, purpose); });
}

responseOutput messageRouter::WorkerToolStep(const std::string& instructions, const std::string& task,
    const revia::llm::ToolExchange& tools, const std::stop_token stopToken) const
{
    return OnReviewModel(revia::llm::CodeReviewPurpose::Development, stopToken,
        [&](const llmService& service) { return service.GenerateWorkerToolStep(instructions, task, tools, stopToken); });
}

responseOutput messageRouter::OnReviewModel(const revia::llm::CodeReviewPurpose purpose, const std::stop_token stopToken,
    const std::function<responseOutput(const llmService&)>& generate) const
{
    // Held for the whole review, so the idle sweep cannot unload Expert mid-answer.
    revia::intelligence::ModelLifetimeCoordinator::Lease expertLease;
    const llmService* selected = &llm;
    revia::intelligence::IntelligenceTier tier = revia::intelligence::IntelligenceTier::Main;
    bool loadedForThisReview = false;
    if (expertConfigured && purpose == revia::llm::CodeReviewPurpose::Development)
    {
        const bool managed = lifetime != nullptr &&
            lifetime->IsManaged(revia::intelligence::IntelligenceTier::Expert);
        if (managed)
        {
            loadedForThisReview =
                !residency.IsResident(revia::intelligence::IntelligenceTier::Expert);
            expertLease = lifetime->Acquire(revia::intelligence::IntelligenceTier::Expert, stopToken);
        }
        if (managed ? static_cast<bool>(expertLease) : expertLlm.IsBackendAvailable(stopToken))
        {
            selected = &expertLlm;
            tier = revia::intelligence::IntelligenceTier::Expert;
        }
    }
    residency.BeginInference(tier, "background");
    responseOutput output = generate(*selected);
    residency.EndInference(tier);
    // Brought up only for this review, so put straight back. Left to the idle grace, it
    // kept the GPU 95% full for five more minutes, and everything else she does on her
    // own waited for it. One she was already using stays where it was.
    if (loadedForThisReview && expertLease)
    {
        expertLease.Release();
        (void)lifetime->ReleaseNow(revia::intelligence::IntelligenceTier::Expert);
    }
    output.selectedTier = revia::intelligence::ToString(tier);
    output.selectedModel = ConfiguredModelName(*selected);
    return output;
}

const std::string& messageRouter::ConfiguredModelName(const llmService& service) const
{
    if (&service == &fastLlm)
    {
        return fastConfiguration.modelName;
    }
    if (&service == &expertLlm)
    {
        return expertConfiguration.modelName;
    }
    return mainConfiguration.modelName;
}

bool messageRouter::FastIsSlowerThanMain() const
{
    const auto onCpu = [](const std::string& device)
    {
        return device == "none" || device == "cpu" || device == "CPU";
    };
    return fastConfigured && onCpu(fastConfiguration.device) &&
        !mainConfiguration.device.empty() && !onCpu(mainConfiguration.device);
}

void messageRouter::SetReasoningHandler(ReasoningHandler handler)
{
    std::lock_guard lock(reasoningMutex);
    pendingReasoning = std::move(handler);
}

void messageRouter::SetPosture(std::string posture, std::string standing)
{
    {
        std::lock_guard lock(reasoningMutex);
        pendingReasoning = {};
        pendingCloud.reset();
    }
    llm.SetPosture(posture, standing);
    if (fastConfigured) fastLlm.SetPosture(posture, standing);
    if (expertConfigured) expertLlm.SetPosture(std::move(posture), std::move(standing));
}

std::string messageRouter::RelatedMemories(
    const std::string& query, const std::stop_token stopToken, const revia::memory::MemoryScope& scope) const
{
    return llm.RelatedMemories(query, stopToken, scope);
}

void messageRouter::SetCloudTurn(revia::llm::cloud::CloudTurnRequest request)
{
    std::lock_guard lock(reasoningMutex);
    pendingCloud = std::move(request);
}

void messageRouter::SetReplyNote(std::string note)
{
    llm.SetReplyNote(note);
    if (fastConfigured) fastLlm.SetReplyNote(note);
    if (expertConfigured) expertLlm.SetReplyNote(std::move(note));
}

void messageRouter::SetSourceExplanation(const bool enabled)
{
    llm.SetSourceExplanation(enabled);
    if (fastConfigured)
        fastLlm.SetSourceExplanation(enabled);
    if (expertConfigured)
        expertLlm.SetSourceExplanation(enabled);
}

responseOutput messageRouter::PlanAction(const std::string& request) const
{
    if (request.empty())
    {
        responseOutput output;
        output.bSuccess = false;
        output.response = "I need a task to plan.";
        output.reason = "Action planning request was empty.";
        output.bShouldSpeak = false;
        return output;
    }
    return llm.GenerateActionProposal(request);
}

responseOutput messageRouter::ReviewConversationReply(const std::string& userInput, const std::string& candidateReply,
    const std::string& runtimeGroundTruth, const int maxReviewTokens, const std::stop_token stopToken,
    const std::string& conversationEvidence) const
{
    return llm.ReviewConversationReply(userInput, candidateReply, runtimeGroundTruth, maxReviewTokens, stopToken, conversationEvidence);
}

responseOutput messageRouter::GenerateActivityDraft(
    const std::string& topic, const std::string& context, const std::stop_token stopToken) const
{
    residency.BeginInference(revia::intelligence::IntelligenceTier::Main, "background");
    auto result = llm.GenerateActivityDraft(topic, context, stopToken);
    residency.EndInference(revia::intelligence::IntelligenceTier::Main);
    return result;
}

responseOutput messageRouter::GenerateCuriosityPlan(const std::string& boundedContextPrompt,
    const std::vector<std::string>& availableActions, const std::stop_token stopToken) const
{
    if (boundedContextPrompt.empty())
    {
        responseOutput output;
        output.reason = "Curiosity planning context was empty.";
        return output;
    }
    // Topic selection needs more judgment than a cheap classifier. On the installed
    // hardware Main also completes this bounded job faster than the CPU Fast model.
    // It remains background inference, preemptible by an actual user turn.
    if (llm.IsBackendAvailable())
    {
        residency.BeginInference(revia::intelligence::IntelligenceTier::Main, "background");
        responseOutput output = llm.GenerateCuriosityPlan(boundedContextPrompt, availableActions, stopToken);
        residency.EndInference(revia::intelligence::IntelligenceTier::Main);
        output.requestedTier = output.selectedTier = "Main";
        output.selectedModel = ConfiguredModelName(llm);
        output.routingReason = "Bounded self-directed topic selection uses the resident Main model.";
        return output;
    }
    if (fastConfigured && fastLlm.IsBackendAvailable())
    {
        residency.BeginInference(
            revia::intelligence::IntelligenceTier::Fast, "background");
        responseOutput output = fastLlm.GenerateCuriosityPlan(
            boundedContextPrompt, availableActions, stopToken);
        residency.EndInference(revia::intelligence::IntelligenceTier::Fast);
        output.requestedTier = "Main";
        output.selectedTier = "Fast";
        output.selectedModel = ConfiguredModelName(fastLlm);
        output.bRoutingFallback = true;
        output.routingFallbackReason = "Main was unavailable; Fast can still nominate a bounded topic.";
        return output;
    }
    responseOutput output = llm.GenerateCuriosityPlan(boundedContextPrompt, availableActions, stopToken);
    output.requestedTier = "Main";
    output.selectedTier = "Main";
    output.selectedModel = ConfiguredModelName(llm);
    output.routingReason = "No alternate background brain was available.";
    return output;
}

responseOutput messageRouter::Deliberate(const std::string& boundedInquiryPrompt, const std::stop_token stopToken) const
{
    if (boundedInquiryPrompt.empty())
    {
        responseOutput output;
        output.reason = "The self-inquiry envelope was empty.";
        return output;
    }
    // Main, not Expert, even though the Expert brain is what makes a turn qualify for an
    // inquiry. Expert is about to generate the answer this inquiry exists to improve, and
    // queueing both on it would double the wait on exactly the turns that are already the
    // slowest. The state packet travels in the envelope, so she is the same Revia either
    // way -- only the effort spent on the questions differs.
    if (llm.IsBackendAvailable())
    {
        residency.BeginInference(
            revia::intelligence::IntelligenceTier::Main, "interactive");
        responseOutput output = llm.Deliberate(boundedInquiryPrompt, stopToken);
        residency.EndInference(revia::intelligence::IntelligenceTier::Main);
        output.requestedTier = "Main";
        output.selectedTier = "Main";
        output.selectedModel = ConfiguredModelName(llm);
        output.routingReason = "One bounded self-inquiry runs on the balanced Main brain.";
        return output;
    }
    if (fastConfigured && fastLlm.IsBackendAvailable())
    {
        residency.BeginInference(
            revia::intelligence::IntelligenceTier::Fast, "interactive");
        responseOutput output = fastLlm.Deliberate(boundedInquiryPrompt, stopToken);
        residency.EndInference(revia::intelligence::IntelligenceTier::Fast);
        output.requestedTier = "Main";
        output.selectedTier = "Fast";
        output.selectedModel = ConfiguredModelName(fastLlm);
        output.bRoutingFallback = true;
        output.routingFallbackReason = "The Main brain was unavailable for self-inquiry.";
        return output;
    }
    responseOutput output;
    output.reason = "No local brain was available for self-inquiry.";
    return output;
}

responseOutput messageRouter::ProposeCalculation(const std::string& envelope, const std::stop_token stopToken) const
{
    if (envelope.empty() || stopToken.stop_requested())
        return {};
    if (!llm.IsBackendAvailable(stopToken))
    {
        responseOutput output;
        output.reason = "The balanced local model is unavailable for arithmetic interpretation.";
        return output;
    }
    residency.BeginInference(revia::intelligence::IntelligenceTier::Main, "interactive");
    const auto output = llm.GenerateCalculationProposal(envelope, stopToken);
    residency.EndInference(revia::intelligence::IntelligenceTier::Main);
    return output;
}

responseOutput messageRouter::PlanGoal(const std::string& request) const
{
    if (request.empty())
    {
        responseOutput output;
        output.bSuccess = false;
        output.response = "I need a task to plan.";
        output.reason = "Goal planning request was empty.";
        output.bShouldSpeak = false;
        return output;
    }
    return llm.GenerateGoalPlan(request);
}

responseOutput messageRouter::PlanComputerSubgoal(const std::string& instruction,
    const std::string& situation, const std::string& schema, const std::stop_token stopToken) const
{
    if (instruction.empty() || situation.empty())
    {
        responseOutput output;
        output.bSuccess = false;
        output.response = "I need to know what the task is before I can narrow it.";
        output.reason = "Computer subgoal context was empty.";
        output.bShouldSpeak = false;
        return output;
    }
    return llm.GenerateComputerSubgoal(instruction, situation, schema, stopToken);
}

responseOutput messageRouter::PlanNextGoalStep(const std::string& goalContext, const std::stop_token stopToken) const
{
    if (goalContext.empty())
    {
        responseOutput output;
        output.bSuccess = false;
        output.response = "I need the run so far to decide a next step.";
        output.reason = "Iterative goal context was empty.";
        output.bShouldSpeak = false;
        return output;
    }
    return llm.GenerateNextGoalStep(goalContext, stopToken);
}

responseOutput messageRouter::DrawDiagram(const std::string& request) const
{
    if (request.empty())
    {
        responseOutput output;
        output.bSuccess = false;
        output.response = "I need to know what to draw.";
        output.reason = "Diagram request was empty.";
        output.bShouldSpeak = false;
        return output;
    }
    return llm.GenerateDiagram(request);
}

responseOutput messageRouter::ComposeContent(const std::string& request, const std::string& context) const
{
    return llm.ComposeContent(request, context);
}

responseOutput messageRouter::ReviseBlock(const std::string& instruction, const std::string& neighbourhood, const std::string& target) const
{
    return llm.ReviseBlock(instruction, neighbourhood, target);
}

responseOutput messageRouter::AnalyzeImage(const std::filesystem::path& imagePath, const std::string& prompt, const int maxResponseTokens,
    const std::stop_token stopToken, const bool backgroundAwareness) const
{
    std::string lowered = prompt;
    std::transform(lowered.begin(), lowered.end(), lowered.begin(),
        [](const unsigned char character)
        {
            return static_cast<char>(std::tolower(character));
        });
    const bool expertRequested =
        lowered.find("blueprint") != std::string::npos ||
        lowered.find("architecture") != std::string::npos ||
        lowered.find("difficult") != std::string::npos ||
        lowered.find("expert") != std::string::npos;
    const bool expertAvailable = expertRequested && expertConfigured &&
        expertLlm.IsBackendAvailable();
    responseOutput output = (expertAvailable ? expertLlm : llm).AnalyzeImage(
        imagePath, prompt, maxResponseTokens, stopToken, backgroundAwareness);
    output.requestedTier = expertRequested ? "ExpertVision" : "Vision";
    output.selectedTier = expertAvailable ? "ExpertVision" : "Vision";
    output.selectedModel = ConfiguredModelName(expertAvailable ? expertLlm : llm);
    output.reasoningMode = expertRequested ? "Deep" : "Fast";
    output.routingReason = expertRequested
        ? "The visual prompt contains difficult architecture or Blueprint signals."
        : "Normal desktop perception uses the Main model and matching projector.";
    if (expertRequested && !expertAvailable)
    {
        output.bRoutingFallback = true;
        output.routingFallbackReason =
            "Expert vision was unavailable; used normal Main vision.";
    }
    return output;
}

memoryDecision messageRouter::EvaluateMemory(const std::string& userMessage, const std::string& assistantMessage,
    const revia::agents::ResponseProvenance provenance, const std::stop_token stopToken, const revia::memory::MemoryScope& scope,
    const previousExchange& previous) const
{
    // Main first, like every other judgement that outlives the turn. The CPU-resident
    // 0.8B model took ~10 s of nearly every core per exchange, and what it decided was
    // wrong often enough to matter: replayed on a plain "I got back from the store, it
    // was raining" it saved an invented Revia preference copied from the prompt's own
    // example, and it filed the user's stated preference as Revia's. Those decisions
    // become durable memory that every later prompt carries. Main answers both correctly
    // in about a second of GPU time, at background priority, so a turn still preempts it.
    if (llm.IsBackendAvailable())
    {
        residency.BeginInference(revia::intelligence::IntelligenceTier::Main, "background");
        memoryDecision decision = llm.EvaluateMemory(userMessage, assistantMessage, provenance, stopToken, scope, previous);
        residency.EndInference(revia::intelligence::IntelligenceTier::Main);
        return decision;
    }
    if (fastConfigured && fastLlm.IsBackendAvailable())
    {
        residency.BeginInference(
            revia::intelligence::IntelligenceTier::Fast, "background");
        memoryDecision decision = fastLlm.EvaluateMemory(userMessage, assistantMessage, provenance, stopToken, scope, previous);
        residency.EndInference(revia::intelligence::IntelligenceTier::Fast);
        return decision;
    }
    return llm.EvaluateMemory(userMessage, assistantMessage, provenance, stopToken, scope, previous);
}

bool messageRouter::IsLLMAvailable() const
{
    return llm.IsBackendAvailable();
}

bool messageRouter::WarmUpLLM(const std::stop_token stopToken, std::string& outError) const
{
    return llm.WarmUp(stopToken, outError);
}

bool messageRouter::WarmUpFast(const std::stop_token stopToken, std::string& outError) const
{
    if (!fastConfigured)
    {
        outError = "The Fast brain is not configured.";
        return false;
    }
    return fastLlm.WarmUp(stopToken, outError);
}

bool messageRouter::WarmUpExpert(const std::stop_token stopToken, std::string& outError) const
{
    if (!expertConfigured)
    {
        outError = "The Expert brain is not configured.";
        return false;
    }
    return expertLlm.WarmUp(stopToken, outError);
}

healthOutput messageRouter::CheckLLMHealth(const std::stop_token stopToken) const
{
    return llm.CheckBackendHealth(stopToken);
}

healthOutput messageRouter::CheckFastHealth() const
{
    return fastConfigured ? fastLlm.CheckBackendHealth() : healthOutput{};
}

healthOutput messageRouter::CheckExpertHealth() const
{
    return expertConfigured ? expertLlm.CheckBackendHealth() : healthOutput{};
}

void messageRouter::SetLifetimeCoordinator(revia::intelligence::ModelLifetimeCoordinator* coordinator)
{
    lifetime = coordinator;
}

void messageRouter::SetTierResidency(const revia::intelligence::IntelligenceTier tier, const bool available, const bool warm,
    const double loadMilliseconds, const std::string& detail)
{
    if (available) residency.MarkReady(tier, loadMilliseconds, warm);
    else residency.MarkFailed(tier, detail.empty() ? "The model is unavailable." : detail);
}

std::vector<revia::intelligence::ModelResidency> messageRouter::ModelResidencySnapshot() const
{
    return residency.Snapshot();
}

healthOutput messageRouter::CheckEmbeddingHealth(std::stop_token stopToken) const
{
    return llm.CheckEmbeddingHealth(stopToken);
}

embeddingOutput messageRouter::EmbedMemory(const std::string& summary, const std::stop_token stopToken) const
{
    return llm.EmbedMemory(summary, stopToken);
}

bool messageRouter::IsExitCommand(const std::string& input) const
{
    return input == "exit" || input == "quit" || input == "bye";
}

void messageRouter::ApplyLLMSettings(const llmSettings& settings, const llmSettings& fastSettings, const llmSettings& expertSettings,
    const embeddingSettings& embeddingSettings, const aiProfile& profile, const bool fastEnabled, const bool expertEnabled)
{
    mainConfiguration = settings;
    fastConfiguration = fastSettings;
    expertConfiguration = expertSettings;
    embeddingConfiguration = embeddingSettings;
    // Main's cloud block is the only one read; the persona is what a cloud reply keeps.
    cloud.ApplySettings(settings.cloud);
    cloud.SetPersona(profile.systemPrompt);
    llm.ApplySettings(settings, embeddingSettings, profile);
    fastConfigured = fastEnabled;
    expertConfigured = expertEnabled;
    if (fastConfigured) fastLlm.ApplySettings(fastSettings, embeddingSettings, profile);
    if (expertConfigured) expertLlm.ApplySettings(expertSettings, embeddingSettings, profile);
    revia::intelligence::ModelResidency mainResidency;
    mainResidency.tier = revia::intelligence::IntelligenceTier::Main;
    mainResidency.role = "Main";
    mainResidency.model = settings.modelName;
    mainResidency.projector = settings.bVisionEnabled
        ? settings.multimodalProjectorPath : "";
    mainResidency.device = settings.device;
    mainResidency.artifactMiB = ArtifactMiB(
        settings.modelPath, mainResidency.projector);
    residency.Register(std::move(mainResidency));

    revia::intelligence::ModelResidency fastResidency;
    fastResidency.tier = revia::intelligence::IntelligenceTier::Fast;
    fastResidency.role = "Fast";
    fastResidency.model = fastSettings.modelName;
    fastResidency.device = fastSettings.device;
    fastResidency.artifactMiB = ArtifactMiB(fastSettings.modelPath);
    fastResidency.state = fastConfigured
        ? revia::intelligence::ResidencyState::Cold
        : revia::intelligence::ResidencyState::Disabled;
    residency.Register(std::move(fastResidency));

    revia::intelligence::ModelResidency expertResidency;
    expertResidency.tier = revia::intelligence::IntelligenceTier::Expert;
    expertResidency.role = "Expert";
    expertResidency.model = expertSettings.modelName;
    expertResidency.projector = expertSettings.bVisionEnabled
        ? expertSettings.multimodalProjectorPath : "";
    expertResidency.device = expertSettings.device;
    expertResidency.artifactMiB = ArtifactMiB(
        expertSettings.modelPath, expertResidency.projector);
    expertResidency.state = expertConfigured
        ? revia::intelligence::ResidencyState::Cold
        : revia::intelligence::ResidencyState::Disabled;
    residency.Register(std::move(expertResidency));
}

void messageRouter::ApplyProfile(const aiProfile& profile)
{
    // Profile changes do not reconfigure transports read by the memory worker.
    llm.ApplyProfile(mainConfiguration, profile);
    cloud.SetPersona(profile.systemPrompt);
    if (fastConfigured) fastLlm.ApplyProfile(fastConfiguration, profile);
    if (expertConfigured) expertLlm.ApplyProfile(expertConfiguration, profile);
}

void messageRouter::ApplyLLMSettings(const llmSettings& settings, const embeddingSettings& embeddingSettings, const aiProfile& profile)
{
    ApplyLLMSettings(settings, {}, {}, embeddingSettings, profile, false, false);
}
