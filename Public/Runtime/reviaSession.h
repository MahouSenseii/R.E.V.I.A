#pragma once

#include "Agents/answerObligation.h"
#include "Diagnostics/decisionJournal.h"
#include "Attachments/attachmentLibrary.h"
#include "Core/appSettings.h"
#include "Core/conversationMessage.h"
#include "Core/profile.h"
#include "LLM/endpointSettings.h"
#include "Memory/memoryTypes.h"
#include "Memory/memoryCorrection.h"
#include "Runtime/outputChannel.h"
#include "Runtime/agentProviderMode.h"
#include "Runtime/companion.h"
#include "Runtime/sessionIdentity.h"
#include "Runtime/testRunRuntime.h"
#include "Runtime/learningStudio.h"
#include "Learning/liveCapture.h"
#include "Learning/liveDatasetExport.h"
#include "Learning/qualityFeedback.h"
#include "Policy/companionAuthority.h"
#include "Agents/agentWorkflow.h"
#include "Actions/actionRuntime.h"
#include "Audit/runtimeEvidenceBridge.h"
#include "Agents/curiosityAgent.h"
#include "Agents/turnCoordinator.h"
#include "Agents/inputArbiter.h"
#include "Core/commandManager.h"
#include "Core/configManager.h"
#include "Core/conversationContext.h"
#include "Content/workingDocument.h"
#include "Agents/sandboxTools.h"
#include "Runtime/documentWorkshop.h"
#include "Runtime/turnContext.h"
#include "Core/preferenceStore.h"
#include "Core/logger.h"
#include "Diagnostics/issueLog.h"
#include "Core/messageRouter.h"
#include "Evaluation/conversationEvaluation.h"
#include "Memory/conversationArchive.h"
#include "Memory/conversationRecall.h"
#include "Computer/computerTaskCoordinator.h"
#include "Core/runtimePath.h"
#include "Goals/goalRunner.h"
#include "Goals/goalSandbox.h"
#include "Goals/goalStore.h"
#include "Autonomy/activityExecution.h"
#include "Autonomy/activityScheduler.h"
#include "Emotion/emotionRuntime.h"
#include "Identity/developmentEngine.h"
#include "Identity/preferenceEvidence.h"
#include "Identity/relationshipRegistry.h"
#include "LLM/LLamaCPP/llamaCppServerProcess.h"
#include "Initiative/initiativeController.h"
#include "Initiative/conversationStarter.h"
#include "Initiative/curiosityJournal.h"
#include "Learning/learningReview.h"
#include "Improvement/improvementAgent.h"
#include "Improvement/selfDevelopment.h"
#include "Learning/selfAssessment.h"
#include "Perception/activityHistory.h"
#include "Perception/savedFileObservation.h"
#include "Perception/screenAwarenessSchedule.h"
#include "Perception/clipboardText.h"
#include "Perception/windowEventMonitor.h"
#include "Planning/reminders.h"
#include "Performance/performanceRuntime.h"
#include "Presence/presenceRuntime.h"
#include "Presence/webGuestRuntime.h"
#include "Presence/localApiRuntime.h"
#include "Mcp/mcpManager.h"
#include "Presentation/avatarState.h"
#include "Presentation/debugPresentationSink.h"
#include "Presentation/presentationBus.h"
#include "Skills/skillManager.h"
#include "Runtime/affectController.h"
#include "Runtime/conversationRuntime.h"
#include "Runtime/outputChannelPolicy.h"
#include "Runtime/runtimeEvents.h"
#include "Speech/speechCoordinator.h"
#include "Runtime/sessionResult.h"
#include "Resources/loadGovernor.h"
#include "Resources/resourceMonitor.h"
#include "Resources/resourcePlanner.h"
#include "Resources/runtimeLease.h"
#include "Speech/speechService.h"
#include "Speech/speechRecognitionService.h"
#include "Speech/addresseeGate.h"
#include "Vision/cameraCaptureService.h"
#include "Vision/screenCaptureService.h"
#include "Vision/visionActionParser.h"
#include "Windows/desktopObserver.h"
#include "Windows/visionUiaResolver.h"
#include "Visual/imageGenerator.h"
#include "Visual/videoGenerator.h"
#include "Visual/svgCanvas.h"
#include "Windows/applicationControlDiscovery.h"
#include "Workspace/virtualMachineRuntime.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace revia::speech
{
class SpeakerEnrollmentDialogue;
struct SpeakerEnrollmentContext;
}

namespace revia::core
{
class SettingsFileEditor;
}

namespace revia::runtime
{

struct CapabilityUpdateResult
{
    bool succeeded = false;
    std::string message;
};

// Profile settings and assigned voice exposed to the desktop editor.
struct ProfileSummary
{
    std::string id;
    std::string displayName;
    std::string description;
    std::string systemPrompt;
    bool memoryEnabled = true;
    bool hasTemperatureOverride = false;
    float temperature = 0.7f;
    bool hasMaxTokensOverride = false;
    int maxTokens = 512;
    AnswerObligationMode answerObligation = AnswerObligationMode::Balanced;
    // Empty means this profile falls back to the Windows voice.
    std::string voicePresetId;
    std::string voicePresetName;
};

struct ProfileStudioSnapshot
{
    std::vector<ProfileSummary> profiles;
    // Read from the loaded profile.
    std::string activeProfileId;
    std::string activeDisplayName;
    std::vector<speech::VoicePreset> voices;
};

struct ProfileOperationResult
{
    bool succeeded = false;
    std::string message;
};

// Comfort and diagnostic preferences; capability authority stays with CapabilityEditor.
struct UserPreferenceSnapshot
{
    bool speechEnabled = true;
    bool bargeInEnabled = true;
    bool handsFreeEnabled = false;
    bool avatarBridgeEnabled = true;
    bool externalAdaptersEnabled = false;
    bool initiativeEnabled = false;
    bool curiosityEnabled = false;
    bool spontaneousSpeechEnabled = false;
    bool speakWhenUserAway = false;
    bool aiResponseReviewEnabled = false;
    int initiativeMaxPerHour = 0;
    int resourceSampleSeconds = 0;
    // conversation.delegation: "off", "on_request" or "auto".
    std::string delegation = "on_request";
    std::string initiativeMode = "normal";
};

// Where a task Revia delegated from chat is in its life. The workflow snapshot says what
// the workers are doing; this says what Revia has done with their work.
enum class DelegatedTaskStatus
{
    // Workers or the reviewer are running, or waiting for capacity.
    Working,
    // The reviewed deliverable is with her acceptance check.
    Reviewing,
    // An outcome exists and is waiting for the conversation to be free so she can report it.
    Reporting,
    // She reported reviewer-verified work and it was accepted.
    Reported,
    // She reported that the work did not establish an answer; Agent Studio can retry it.
    NotEstablished,
    Cancelled,
    // The person rejected it in Agent Studio before she reported it.
    Rejected,
    // Another workflow took the single workforce, so nothing more from this one is shown.
    Replaced,
    // An outcome exists but she could not report it; it stays inspectable in Agent Studio.
    ReportFailed
};

[[nodiscard]] std::string ToString(DelegatedTaskStatus status);

// One task Revia handed to her workers from chat, as the chat card and Agent Studio show it.
// Both read it beside AgentWorkflowSnapshot(), so they cannot disagree about what runs.
struct DelegatedTaskView
{
    std::string taskId;
    std::string objective;
    std::string reason;
    // The conversation turn that delegated, so the card sits under that reply.
    std::uint64_t originTurnId = 0;
    std::string conversationId;
    // What the workers may touch: read-only tools inside approved folders, or nothing.
    std::string access;
    DelegatedTaskStatus status = DelegatedTaskStatus::Working;
    // Raised when Agent Studio reopens the same task, e.g. a retry with changed evidence.
    std::uint32_t revision = 1;
    agents::WorkflowBudget budget;
    std::chrono::system_clock::time_point submittedAt{};
    std::chrono::steady_clock::time_point submittedSteady{};
    // The exact deliverable she reported, when she reported one.
    std::optional<agents::ArtifactReference> reportedArtifact;
    std::string detail;
};

// One switch of the desktop's Settings dialog. value is what is persisted (settings.json with
// the owner overlay, then the preference store, freshly loaded); running is what is in effect
// now. They differ for a setting that applies at the next start.
struct BooleanSettingState
{
    bool available = false;
    bool value = false;
    bool running = false;
    std::string unavailableReason;
};

struct ReviaSessionTestAccess;

enum class ConversationForgetOutcome { Empty, Completed, Partial, Failed };

struct ConversationForgetResult
{
    memory::ArchiveForgetResult archive;
    learning::CaptureWithdrawalResult captures;
    bool contextCleared = false;
    bool newSessionStarted = true;
    std::string sessionError;
    std::string retryTarget;

    [[nodiscard]] bool Succeeded() const;
    [[nodiscard]] ConversationForgetOutcome Outcome() const;
    [[nodiscard]] std::string Message() const;
};

class ReviaSession
{
    friend struct ReviaSessionTestAccess;

  public:
    using ConfirmationHandler = std::function<actions::ConfirmationChoice(const actions::ActionRequest&, const actions::PolicyDecision&)>;

    // Formats confirmed execution and audit results independently of personality.
    [[nodiscard]] static std::string FormatActionOutcome(const actions::ActionOutcome& outcome);

    ReviaSession();
    explicit ReviaSession(CompanionPaths paths, std::shared_ptr<policy::CompanionAuthority> authority = {});
    ~ReviaSession();

    ReviaSession(const ReviaSession&) = delete;
    ReviaSession& operator=(const ReviaSession&) = delete;

    bool Start();
    [[nodiscard]] const CompanionPaths& Paths() const;
    [[nodiscard]] RuntimeStamp Stamp() const;
    [[nodiscard]] std::shared_ptr<policy::CompanionAuthority> Authority() const;
    [[nodiscard]] bool Admits(const RuntimeStamp& stamp) const;
    bool StartAgentWorkflow(const std::string& objective, bool demonstration, std::string& outError);
    bool StartAgentWorkflow(const std::string& objective, AgentProviderMode mode, std::string& outError);
    bool ResumeAgentWorkflow(std::string& outError);
    bool RetryAgentNode(const std::string& nodeId, const std::string& changedInput, const std::string& evidence, std::string& outError);
    bool DecideAgentWorkflow(agents::ParentDecision decision, std::string& outError);
    void CancelAgentWorkflow();
    [[nodiscard]] agents::WorkflowSnapshot AgentWorkflowSnapshot() const;
    [[nodiscard]] std::string AgentWorkflowResult() const;
    // For a run that stopped before its work was verified (paused or out of budget): where it
    // stopped, and what each worker handed in, marked as unconfirmed. Empty for any other state.
    [[nodiscard]] std::string AgentWorkflowStoppedReport() const;
    // For a reviewed run that was not accepted automatically because a further check of its
    // checking worker's own failed: that check, and the report awaiting the owner's decision. Empty
    // otherwise.
    [[nodiscard]] std::string AgentWorkflowPendingReport() const;
    // Whether the checking worker of a run that may change files also runs a check of its own once
    // the test the owner named has passed. On unless turned off. Live on ten coding tasks with it
    // on, a 35B-A3B's two wrong fixes that passed their named test were both stopped and a 9B's 5
    // of 7 (without it: none of 4, and 3 of 5); a right fix was stopped by the check in 1 of 7 runs
    // that reached one for the 35B and none of 5 for the 9B. For this session only.
    void SetAgentOwnCheck(bool enabled);
    // The chat-delegated task the shared workflow belongs to, when it came from chat.
    [[nodiscard]] std::optional<DelegatedTaskView> DelegatedTask() const;
    // Cancels exactly the delegated task `taskId`. Any other id is refused, so "cancel that
    // investigation" can never stop a different piece of work.
    bool CancelDelegatedTask(const std::string& taskId, std::string& outError);
    [[nodiscard]] LearningStudioSnapshot LearningStudio();
    SessionResult RunInventorySkill(const std::filesystem::path& directory, std::stop_token stopToken = {});
    bool UpdateInventorySkill(std::string& outError);
    bool RollbackInventorySkill(std::string& outError);
    bool ExportInventorySkill(std::filesystem::path& outDirectory, std::string& outError);
    bool ReviewLearning(const std::string& recordId, learning::LearningDecision decision,
        const std::string& feedback, std::string& outSummary);
    bool RecordQualityFeedback(const learning::QualityFeedback& feedback, std::string& outTaskId, std::string& outRecordId,
        std::string& outError, std::stop_token stopToken = {});
    bool RetestQualityFeedback(const std::string& taskId, const learning::QualityFeedback& feedback, std::string& outError,
        bool ownerRequested = false, std::stop_token stopToken = {});
    // Keeps the exact exchange behind a displayed reply the owner just judged a failure, as a
    // dataset capture under RuntimeData/Learning/Captures. Only on the owner's request, in the
    // current private session, for a reply still held in memory. Nothing else is written, and
    // deleting the chat or forgetting the speaker withdraws it.
    bool CaptureJudgedTurn(const learning::QualityFeedback& feedback, std::string& outCaptureId, std::string& outError,
        std::stop_token stopToken = {});
    // The owner's training corrections for those captures, saved beside them as revisions. Like
    // past chats, both refuse outside a private audience.
    bool CorrectLiveCapture(const std::string& captureId, learning::LearningDecision decision, const std::string& correction,
        std::uint64_t& outRevision, std::string& outError, std::stop_token stopToken = {});
    // Deletes one capture with its correction and lists it as withdrawn.
    bool DiscardLiveCapture(const std::string& captureId, std::string& outError);
    // Exports the decided captures as the next numbered dataset of this companion's lineage
    // (RuntimeData/Learning/Datasets) into a new folder under `parent`. Private audience only.
    bool ExportLiveDataset(const std::filesystem::path& parent, learning::LiveDatasetExport& outExport, std::string& outError,
        std::stop_token stopToken = {});
    bool ReviseMemoryOwnerRequested(const memory::MemoryRevisionRequest& request, memory::MemoryRevisionReceipt& outReceipt,
        std::string& outError, std::stop_token stopToken = {});
    [[nodiscard]] std::vector<memory::MemoryCorrectionProposal> PendingMemoryCorrections();
    bool AcceptMemoryCorrectionProposal(const std::string& proposalId, memory::MemoryRevisionReceipt& outReceipt,
        std::string& outError, std::stop_token stopToken = {});
    bool RejectMemoryCorrectionProposal(const std::string& proposalId, std::string& outError, std::stop_token stopToken = {});
    // Owner-requested only (never reachable from model output): deletes the older versions behind a
    // fact's current value for the current private speaker. Refused while the fact is unresolved.
    bool DeleteOldFactVersionsOwnerRequested(const std::string& currentMemoryId, std::size_t& outDeleted, std::string& outError,
        std::stop_token stopToken = {});
    bool ProposePresentationChange(std::string& outId, std::string& outError, std::stop_token stopToken = {});
    bool ReviewPresentationChange(bool validate, std::string& outError, std::stop_token stopToken = {});
    [[nodiscard]] std::optional<improvement::DevelopmentSnapshot> DevelopmentStudio() const;
    SessionResult Submit(const std::string& input, agents::InputSource source = agents::InputSource::Typed);

    // Files the user hands over in a private conversation: dropped, pasted or picked.
    // Each is read once, checked, and copied into this companion's private store; it
    // waits there until it is sent with a message or removed. A shared or public
    // audience refuses them.
    attachments::IntakeResult AttachFile(const std::filesystem::path& path, std::stop_token stopToken = {});
    attachments::IntakeResult AttachImageData(const std::string& name, const std::string& bytes);
    bool RemoveAttachment(const std::string& id);
    // Submit with the staged files the ids name. With no ids this is Submit.
    SessionResult SubmitWithAttachments(const std::string& input, const std::vector<std::string>& attachmentIds);
    // The documents kept from earlier messages, newest first.
    [[nodiscard]] std::vector<attachments::StoredDocument> Documents();
    [[nodiscard]] std::optional<conversationImage> DocumentImagePreview(const std::string& id);
    [[nodiscard]] std::optional<attachments::VideoPlaybackSource> DocumentVideoPreview(const std::string& id, std::stop_token stopToken = {});
    [[nodiscard]] std::uint64_t MediaPresentationRevision();
    [[nodiscard]] std::string DocumentPreview(const std::string& id);
    bool ForgetDocument(const std::string& id, std::string& outError);
    // The search_documents tool body: cited passages from kept documents, or why none.
    // Refused for a shared or public audience.
    [[nodiscard]] std::string SearchDocuments(const std::string& query, std::stop_token stopToken = {});

    // Merges input bursts; the completed turn arrives as an AssistantMessage event.
    agents::InputVerdict OfferInput(const std::string& text, agents::InputSource source);
    [[nodiscard]] identity::AudienceContext Audience() const;
    bool SetAudience(identity::AudienceContext audience, std::string& outError);
    bool EnrollSpeaker(const std::string& entityId, const std::filesystem::path& wave, bool explicitConsent, std::string& outError);
    bool ForgetSpeaker(const std::string& entityId, std::string& outError);
    bool CorrectSpeakerEvidence(const std::string& evidenceId, const std::string& entityId, std::string& outError);
    [[nodiscard]] std::vector<identity::RelationshipEvidenceRecord> RelationshipEvidence() const;
    bool SetAudienceAlias(const std::string& entityId, const std::string& alias, std::string& outError);
    void PollBackgroundEvents();
    void RequestStop();
    void Stop();

    void SetConfirmationHandler(ConfirmationHandler handler);
    // An absent handler refuses steps requiring desktop approval.
    void SetDesktopApprovalHandler(revia::policy::DesktopApprovalGate::Handler handler);
    RuntimeEventBus& Events();
    RuntimeState State() const;
    bool IsStarted() const;
    bool IsBusy() const;
    [[nodiscard]] bool HasRunningTask() const;
    bool IsSpeechEnabled() const;
    void SetSpeechEnabled(bool enabled);
    void SetBargeInEnabled(bool enabled);
    [[nodiscard]] bool IsBargeInEnabled() const;
    void SetHandsFreeEnabled(bool enabled);
    [[nodiscard]] bool IsHandsFreeEnabled() const;
    [[nodiscard]] presence::PresenceSnapshot Presence() const;
    bool BeginListening();
    bool EndListening();
    [[nodiscard]] std::vector<speech::MicrophoneDevice> AvailableMicrophones() const;
    // Reports a missing selection and any fallback to the Windows default.
    [[nodiscard]] speech::MicrophoneSelection ResolvedMicrophone() const;
    void SetMicrophoneDevice(const std::string& deviceName);
    // Opens the selected device, records briefly, measures the signal, and optionally
    // transcribes. The transcript is returned for display and never submitted as a
    // conversation turn.
    speech::MicrophoneTestResult TestMicrophone(int seconds = 3, bool transcribe = true);
    [[nodiscard]] bool IsVisionAvailable() const;

    // Camera capture requires capability approval and remains rate-limited.
    [[nodiscard]] bool IsCameraAvailable() const;
    // Captures current screen context for an explicit request, without enabling continuous awareness.
    [[nodiscard]] std::string CaptureScreenContextNow();
    // Device enumeration does not capture pixels or activate a camera.
    [[nodiscard]] std::vector<vision::MonitorDescriptor> Monitors() const;
    [[nodiscard]] std::vector<vision::CameraDescriptor> Cameras() const;
    // Autonomous capture needs additional authority. An explicit selection never falls back to another camera.
    vision::CameraFrame CaptureCameraFrame(bool autonomous = false, const vision::CameraSelection& requested = {});
    // The model may locate a target, but it cannot click it. A successful request must
    // resolve to an exact UIA runtime id and then pass through ordinary action policy,
    // confirmation, dispatch, and audit.
    SessionResult ActOnScreen(const std::string& instruction);

    // Karaoke. She performs a song asset from the library folder; nothing here generates
    // singing, and a failure stays inside the performance owner.
    [[nodiscard]] bool StartSong(const std::string& songQuery, std::string& outError);
    void StopSong(const std::string& reason);
    [[nodiscard]] performance::PerformanceStatus SongStatus() const;
    [[nodiscard]] std::vector<performance::SongSummary> Songs() const;
    // Load and mix a song without playing it, to answer "will this one work?" before
    // committing to three minutes of audio.
    [[nodiscard]] performance::SongRehearsal RehearseSong(const std::string& songQuery) const;
    [[nodiscard]] std::string SongListingText() const;
    [[nodiscard]] std::string SongStatusText() const;

    [[nodiscard]] actions::CapabilitySettings Capabilities() const;
    [[nodiscard]] actions::windows::ApplicationControlInventory DiscoverForegroundApplicationControls() const;
    CapabilityUpdateResult AddApprovedApplication(const std::string& executable);
    CapabilityUpdateResult RemoveApprovedApplication(const std::string& executable);
    CapabilityUpdateResult AddApprovedControl(const std::string& executable, const std::string& control);
    CapabilityUpdateResult RemoveApprovedControl(const std::string& executable, const std::string& control);
    CapabilityUpdateResult SetInternetAccess(bool enabled, bool automaticLookup);
    CapabilityUpdateResult SetInternetBrowser(bool visibleBrowser, bool autonomousResearch);
    CapabilityUpdateResult SetCameraAccess(bool enabled, bool autonomousCapture);
    CapabilityUpdateResult SetProcessSettings(const process::ProcessSettings& settings);
    CapabilityUpdateResult SetInteractiveBrowser(const browser::BrowserSettings& settings);
    // Revia's hands: pointer, keyboard, and starting an approved application. Each is
    // off until the owner turns it on; rawCoordinates and autonomous are narrower
    // authorities that are dropped when the one they sit inside is withdrawn.
    CapabilityUpdateResult SetDesktopControl(bool pointer, bool keyboard, bool applicationLaunch, bool rawCoordinates, bool visualTargeting,
        bool autonomous, actions::CapabilitySettings::DesktopControl::InputScope scope, bool allowCommandSurfaces);
    // The Ubuntu workspace's switches, through the same capability editor, validation and
    // reload as every other permission. Limits and approved executables are left as written.
    CapabilityUpdateResult SetGuestCapabilities(const policy::GuestCapabilitySettings& settings);
    // How much of Revia's in-scope work stops to ask. It never widens which roots,
    // applications, or controls are in scope.
    CapabilityUpdateResult SetExecutionMode(actions::ExecutionMode mode);

    // The emergency stop for synthesized input. It latches, so it is not a pause, and
    // it does not travel through the model, the turn queue, or the action mutex.
    void StopDesktopControl(const std::string& reason);
    CapabilityUpdateResult ResumeDesktopControl();
    [[nodiscard]] bool DesktopControlStopped() const;
    [[nodiscard]] std::string DesktopControlStatus() const;

    // Stage 4. The runner itself adds no authority: every step goes through the same
    // dispatcher, policy, and audit path as an interactive action, and has to prove it
    // happened before the goal advances.
    goals::Goal RunGoal(goals::Goal goal);
    goals::Goal ResumeGoal(const std::string& goalId);
    [[nodiscard]] std::vector<goals::Goal> RecentGoals(std::size_t maxGoals = 25) const;
    [[nodiscard]] std::vector<goals::Goal> ResumableGoals() const;

    // Live usage measured against the immutable plan. Reading only: the planner decides
    // placement once at startup and is never re-run from a sample, because moving a
    // worker because a number moved turns a reproducible plan into a feedback loop.
    [[nodiscard]] resources::UsageSnapshot ResourceUsage() const;
    [[nodiscard]] std::string ResourceUsageStatus() const;
    // What the machine can currently afford. Advisory: it changes what optional work is
    // attempted, never where a model lives.
    [[nodiscard]] resources::LoadAdjustment CurrentLoad() const;

    // Read-only; relationships change through evidence.
    [[nodiscard]] std::vector<identity::RelationshipState> Relationships() const;
    [[nodiscard]] identity::RelationshipState CurrentRelationship() const;
    [[nodiscard]] emotion::EmotionVector CurrentEmotion() const;
    [[nodiscard]] emotion::MoodState CurrentMood() const;
    [[nodiscard]] identity::DevelopmentState CurrentDevelopment() const;
    // What she currently likes and dislikes. Read-only: opinions move from evidence, not
    // by being set from outside.
    [[nodiscard]] std::vector<identity::Preference> CurrentPreferences() const;
    // What is currently pulling at her, and what the scheduler last decided about it.
    // Read-only: drives move from stimuli and time, never by being set.
    [[nodiscard]] autonomy::DriveState Drives() const;
    [[nodiscard]] autonomy::ActivityDecision LastAutonomyDecision() const;
    [[nodiscard]] std::optional<autonomy::Activity> CurrentActivity() const;
    // Every applied personality change, with the evidence behind it.
    [[nodiscard]] std::vector<identity::DevelopmentChange> DevelopmentHistory() const;

    [[nodiscard]] std::vector<memoryEntry> Memories() const;
    [[nodiscard]] std::vector<memoryEntry> SearchMemories(const std::string& query, std::size_t maxEntries = 50) const;
    [[nodiscard]] std::string MemoryStatus() const;
    // What was remembered, skipped, refused or failed, newest first, for the owner to review.
    [[nodiscard]] std::vector<diagnostics::DecisionRecord> ReviewDecisions(const diagnostics::DecisionQuery& query = {}) const;
    // Keeps a decision in the current view for the whole archive period.
    bool FlagDecision(const std::string& decisionId, bool flagged);

    // Durable conversation history. Separate from longTermMemory, which keeps curated
    // facts: this keeps what was actually said, bounded and forgettable.
    [[nodiscard]] std::string ConversationHistoryStatus() const;
    [[nodiscard]] std::vector<memory::ArchivedTurn> SearchConversations(const std::string& query, std::size_t maxTurns = 12) const;
    // Everything said in a window of epoch seconds, oldest first. Backs /history with a
    // date or a phrase like "yesterday" instead of words to match.
    [[nodiscard]] std::vector<memory::ArchivedTurn> ConversationsInRange(
        std::int64_t startEpoch, std::int64_t endEpoch, std::size_t maxTurns = 40) const;
    // Answers one typed recall request from the conversational path and renders the
    // bounded block that grounds the reply. Returns empty when archiving is off, when
    // nothing matches, or when the only match was the question being asked.
    [[nodiscard]] std::string RecallConversation(
        const memory::RecallRequest& request, const std::string& currentInput, const memory::MemoryScope& scope) const;
    [[nodiscard]] std::vector<memory::ArchivedSession> RecentConversations(std::size_t maxSessions = 20) const;
    [[nodiscard]] ConversationForgetResult ForgetConversations();

    // The desktop chat list. Every call refuses outside a private audience, the same
    // boundary /history sits behind, so past chats never appear on a shared screen. The
    // calls that change the working context never wait for a running turn: they refuse
    // and say so, because they are made from the window's own thread.
    [[nodiscard]] bool ConversationBrowsingAdmitted(std::string& outReason) const;
    [[nodiscard]] std::string CurrentConversationId() const;
    // A non-empty query keeps the conversations with a matching turn, newest first.
    [[nodiscard]] std::vector<memory::ArchivedSession> BrowseConversations(
        const std::string& query, std::size_t maxSessions, std::string& outError) const;
    [[nodiscard]] std::vector<memory::ArchivedTurn> ConversationTranscript(const std::string& sessionId, std::string& outError) const;
    bool ExportConversation(const std::string& sessionId, bool json, std::string& outText, std::string& outError) const;
    // A fresh working context and archive session. Long-term memory is not touched.
    bool StartNewConversation(std::string& outError);
    // Puts the speaker's own turns from an older chat back into the working context and
    // archives later turns there. Only an attributed private speaker can continue.
    bool ContinueConversation(const std::string& sessionId, std::string& outError);
    bool RenameConversation(const std::string& sessionId, const std::string& title, std::string& outError);
    [[nodiscard]] ConversationForgetResult DeleteConversation(const std::string& sessionId);
    // Retract the latest conversational exchange from the working context and the
    // archive, then run the same or the edited text through Submit, so the new turn
    // passes every admission check a typed message does. outRetracted is false when
    // nothing was removed: no eligible exchange, the audience changed, or the
    // conversation has moved on. Facts the memory agent already took from the first
    // reply are not undone here.
    SessionResult RegenerateLast(bool& outRetracted);
    SessionResult ReplaceLastUserTurn(const std::string& replacement, bool& outRetracted);

    // Durable non-authority settings. The store cannot reach a capability, so nothing
    // here can widen what Revia is permitted to do.
    core::PreferenceResult SetPreference(const std::string& name, const std::string& value);
    // Back to the configured value, as /unset does.
    core::PreferenceResult ResetPreference(const std::string& name);
    [[nodiscard]] std::string DescribePreferences() const;
    [[nodiscard]] std::string VoiceDevicePreference() const;
    [[nodiscard]] UserPreferenceSnapshot UserPreferences() const;

    // The owner's choices for Config/settings.json values, kept in the install-wide overlay
    // RuntimeData/Settings/owner-settings.json and shared by every companion. Only the keys in
    // core::kOwnerKeys are accepted; an MCP server is addressed as "mcp.servers[<id>].enabled"
    // or ".requireConfirmation". Live keys change the running session too; app awareness, the
    // local API and its trust, and self-improvement and its building stop at once when turned
    // off; the rest, and turning those on, wait for the next start. These are for the owner's
    // desktop and are reachable from no command.
    core::PreferenceResult SetOwnerSetting(const std::string& key, bool value);
    core::PreferenceResult SetOwnerChoice(const std::string& key, const std::string& value);
    // Removes the overlay key, so settings.json decides again.
    core::PreferenceResult ResetOwnerSetting(const std::string& key);
    [[nodiscard]] std::string OwnerChoice(const std::string& key) const;
    // The ids of the MCP servers in the persisted settings.
    [[nodiscard]] std::vector<std::string> McpServerNames() const;
    // The words that address her in hands-free listening, from settings.json.
    [[nodiscard]] std::vector<std::string> WakeWords() const;

    // Every Boolean the Settings dialog reads from a preference, the owner overlay, the session
    // or the virtual machine file, keyed by its catalog key: preference and overlay keys as
    // written, MCP keys as above, "perception.paused", "cloud.session" and
    // "virtualMachine.enabled". It never waits for a writer.
    [[nodiscard]] std::map<std::string, BooleanSettingState> BooleanSettings() const;
    // A problem every Settings row kept in settings.json or its overlay shares, worded for the
    // owner: settings.json cannot be read, or the owner settings file cannot be used and its
    // privacy and risky settings are held on their safe side. Empty when there is none.
    [[nodiscard]] std::string SettingsNotice() const;

    // Whether this companion starts its Ubuntu workspace. Persisted, and applied at the next start.
    core::PreferenceResult SetVirtualMachineEnabled(bool enabled);
    [[nodiscard]] bool IsVirtualMachineEnabled() const;

    // The /cloud on|off session switch. It can stop cloud use at once but cannot enable what
    // llm.cloud.enabled leaves off.
    void SetCloudSessionEnabled(bool enabled);
    [[nodiscard]] bool IsCloudSessionEnabled() const;
    // Provider, host, model, and whether the key's environment variable is set. Never the key.
    [[nodiscard]] std::string CloudStatusText() const;

    // A copy taken under the settings lock, for readers on worker threads.
    [[nodiscard]] conversationSettings ConversationSnapshot() const;

    // Draws an explanatory diagram or interface mockup. The model produces SVG, the
    // sanitizer refuses anything that would run or fetch, and the result is a file.
    SessionResult DrawDiagram(const std::string& request);
    [[nodiscard]] std::vector<visual::Diagram> RecentDiagrams(std::size_t maxDiagrams = 20) const;
    // Puts an existing picture on the canvas. Read-only and bounded by the same approved
    // roots that govern reading a file, because displaying one is reading one.
    SessionResult ShowPicture(const std::string& path);
    // A generated picture, not a diagram. Separate capability because the two cannot
    // substitute for each other: a language model emitting SVG draws boxes and arrows and
    // cannot draw a scene, and an image model draws a scene and cannot lay out a panel.
    SessionResult GenerateImage(const std::string& prompt, std::stop_token stopToken = {}, std::function<bool()> admission = {});
    [[nodiscard]] std::uint64_t ConversationMediaEpoch() const { return conversationEpoch.load(); }
    [[nodiscard]] visual::VideoJobSnapshot VideoGenerationSnapshot() const { return videoGenerator.Snapshot(); }

    // The working document. Generation is wholesale and says so; an edit reaches exactly
    // one block, because ReplaceBlock is the only mutation the edit path can express.
    SessionResult ComposeDocument(const std::string& request);
    SessionResult ReviseDocumentBlock(const std::string& reference, const std::string& instruction);
    [[nodiscard]] const content::WorkingDocument& Document() const;

    // Stage 6. Tier 0 window/focus events optionally wake a bounded local visual summary;
    // neither observation path grants action authority.
    [[nodiscard]] bool IsPerceptionEnabled() const;
    [[nodiscard]] bool IsPerceptionPaused() const;
    void SetPerceptionPaused(bool paused);
    [[nodiscard]] perception::PerceptionCounters PerceptionCounters() const;
    [[nodiscard]] std::string PerceptionStatus() const;
    // Stage 6's exit criterion: describe what the last stretch of time was spent on from
    // Tier 0 evidence alone, with no model and no capture.
    [[nodiscard]] std::string RecentActivity(std::chrono::minutes window) const;
    void ForgetActivity();
    // A trusted local adapter reports a saved revision; policy still owns every file read.
    [[nodiscard]] presence::EditorObservationResult ObserveEditorFile(const presence::EditorObservationRequest& observation);

    // Where Revia is talking. Composing into another application is text; only the local
    // channel is read aloud, unless that executable is explicitly opted in.
    void SetOutputChannel(outputChannel channel, const std::string& applicationName = {});
    // The resolved policy for wherever output is going right now.
    [[nodiscard]] runtime::ChannelPolicy CurrentChannelPolicy() const;
    [[nodiscard]] bool ShouldSpeakOnCurrentChannel() const;
    [[nodiscard]] std::string OutputChannelStatus() const;

    // Stage 7. Revia offers, the user disposes. A proposal executes nothing on its own.
    [[nodiscard]] std::string InitiativeStatus() const;
    [[nodiscard]] std::vector<initiative::Proposal> PendingProposals() const;
    SessionResult AcceptProposal(const std::string& proposalId);

    // Runs real inference against the conversation contract corpus.
    [[nodiscard]] evaluation::EvaluationReport RunConversationEvaluation(
        const std::vector<evaluation::EvaluationCase>& cases, std::stop_token stopToken = {});
    [[nodiscard]] evaluation::EvaluationReport LastConversationEvaluation() const;

    // Lessons require approval before being saved as memory.
    [[nodiscard]] std::vector<learning::Lesson> DrawLessons() const;
    bool ApproveLesson(const std::string& lessonId, std::string& outSummary);
    void DismissProposal(const std::string& proposalId);
    std::string DisplayName() const;
    std::string Greeting() const;
    speech::VoiceStudioSnapshot VoiceStudio() const;
    speech::VoiceOperationResult CreateVoicePreset(
        const std::string& name, const std::string& description, const std::string& referenceText, const std::string& language);
    speech::VoiceOperationResult RenderVoiceBank(const std::string& presetId);
    speech::VoiceOperationResult PreviewVoice(const std::string& presetId, const std::string& text);
    // Refuses at once while a manual voice operation holds the studio; never queues a retry.
    speech::VoiceOperationResult AssignVoice(const std::string& profileId, const std::string& presetId);

    // Profile edits cannot change capabilities.
    [[nodiscard]] ProfileStudioSnapshot ProfileStudio() const;
    // The running profile as saved, without waiting for a turn. Voice fields are left empty.
    [[nodiscard]] std::optional<ProfileSummary> ActiveProfileSummary() const;
    ProfileOperationResult SaveProfile(const ProfileSummary& definition);
    // SaveProfile that refuses at once, instead of waiting, while a turn holds the session.
    // For a caller whose queue must not stall behind a reply.
    ProfileOperationResult TrySaveProfile(const ProfileSummary& definition);
    ProfileOperationResult ActivateProfile(const std::string& profileId);

  private:
    bool TryHandleTestInput(const std::string& input, agents::InputSource source, SessionResult& result, bool hasAttachments = false);
    void OpenTestCommands();
    void StopTestCommands();

    SessionResult GenerateImageRequest(const visual::ImageRequest& request, std::optional<conversationMediaReference> source,
        std::stop_token stopToken, std::function<bool()> admission, bool publishTurnStates = true);
    void DiscardGeneratedMedia(const std::vector<conversationMediaReference>& references);
    bool PublishGeneratedMedia(const std::vector<conversationMediaReference>& references, const std::function<bool()>& admission,
        std::uint64_t mediaEpoch);
    SessionResult StartVideoGeneration(const std::string& input, const std::vector<conversationMediaReference>& references,
        const agents::InputContext& captured);
    bool InitializeLearningStudio(std::string& outError);
    bool InitializeDevelopmentStudio(std::string& outError);
    bool CollectLearningCandidates(std::string& outError);
    bool HandleSkillCommand(const std::string& input, SessionResult& result);
    // Callers hold operationMutex. Startup and active-file edits share application;
    // UI and CLI selection additionally require the preference write to succeed first.
    void ApplyProfileLocked(const std::string& profileId, aiProfile loaded);
    ProfileOperationResult ActivateProfileLocked(const std::string& profileId);
    ProfileOperationResult SaveProfileLocked(const ProfileSummary& definition);
    // Apply authored baselines while preserving earned trait drift and learned preferences.
    void ApplyProfilePersonality();
    core::PreferenceResult ClearPreference(const std::string& name);
    // Callers hold preferenceUpdateMutex. Copies only the named preference's field from
    // updated into the running settings when it applies now, and words the result. A setting
    // that waits for a restart is not committed, so the running settings describe what runs.
    // Returns whether ApplyPreference has live work to do.
    bool CommitPreferenceLocked(const std::string& lowered, const appSettings& updated, core::PreferenceResult& result);
    // The live work for a committed preference, run by DrainLiveAppliers. It may join workers
    // or restart services, and reads the committed value when it starts, so a newer write
    // simply runs it again with the newer value.
    void ApplyPreference(const std::string& lowered);
    // Callers hold preferenceUpdateMutex. Commits a live owner key's persisted value, or a grant
    // that stops when turned off (perception, local API, self-improvement), into the running
    // session; returns whether ApplyOwnerSetting has work to do.
    bool CommitOwnerSettingLocked(const std::string& key, const appSettings& persisted);
    // Callers hold preferenceUpdateMutex. Start's last look at the overlay: commits every live
    // owner key as saved, because a choice saved while Start ran was not committed, and stops
    // each grant turned off meanwhile (its applier is marked due). Returns whether an MCP server
    // changed.
    bool CommitLiveOwnerSettingsLocked();
    // The live work for a committed owner key, run like ApplyPreference.
    void ApplyOwnerSetting(const std::string& key);
    // Marks a committed key's applier as due and runs whatever is due, unless another thread
    // is already doing so; that thread then runs this one too. So a caller never waits for an
    // applier on another thread: a turn changing a preference holds operationMutex, and an
    // applier may be joining a worker.
    void RunLiveApplier(const std::string& key, bool owner);
    void DrainLiveAppliers();
    // One owner overlay change: the shared admission checks, then write, which edits the
    // overlay, then the commit and the applier. description words the new value for the log.
    core::PreferenceResult WriteOwnerSetting(const std::string& key,
        const std::function<bool(core::SettingsFileEditor&, std::string&)>& write, const std::string& description);
    // Once key is off as saved, the settings that only mean something inside it go back to their
    // safe values (continuous screen awareness, local API trust, a server's per-call question).
    void SecureInnerOwnerSettings(const std::string& key, core::PreferenceResult& result);
    [[nodiscard]] visionSettings VisionSnapshot() const;
    [[nodiscard]] performanceSettings PerformanceSnapshot() const;
    [[nodiscard]] bool SpeechRecognitionEnabledNow() const;
    // The running app awareness switch: Settings turns it off while Revia runs.
    [[nodiscard]] bool PerceptionEnabledNow() const;
    void PublishVisionStatus();
    bool EnsureLLMAvailable(std::stop_token stopToken);
    bool EnsureFastBrainAvailable(std::stop_token stopToken);
    bool EnsureExpertBrainAvailable(std::stop_token stopToken);
    void PrepareBrain(intelligence::IntelligenceTier tier, std::stop_token stopToken, bool enabled);
    bool EnsureEmbeddingAvailable(std::stop_token stopToken);
    bool TryHandleActionInput(const std::string& input, SessionResult& result);
    SessionResult ExecuteAction(actions::ActionRequest request);
    // Evicts the least recently used public context, preserving the current key.
    void EvictStalePublicContexts(const std::string& keepKey);
    [[nodiscard]] bool IsCompositionAction(const actions::ActionRequest& request) const;
    void BeginExternalComposition(const std::string& application);
    void EndExternalComposition();
    // Command callers already hold operationMutex.
    goals::Goal RunGoalUnlocked(goals::Goal goal);
    goals::Goal ResumeGoalUnlocked(const std::string& goalId);
    // Background tasks use reportState=false to preserve foreground conversation state.
    goals::Goal ExecuteGoal(goals::Goal goal, std::stop_token stopToken, bool reportState);
    goals::Goal ExecuteResume(const std::string& goalId, std::stop_token stopToken, bool reportState);
    goals::Goal ExecuteOperate(goals::Goal goal, const std::string& request, bool messaging, std::stop_token stopToken, bool reportState);
    goals::Goal FinishGoalRun(goals::Goal finished, std::chrono::steady_clock::time_point startedAt, bool reportState = true);
    void PublishGoalProgress(const goals::GoalProgress& progress);
    static std::string FormatGoalSummary(const goals::Goal& goal);
    static std::string FormatGoalList(const std::vector<goals::Goal>& goalList);
    static std::string FormatGoalPlan(const goals::Goal& goal);
    // Rehearses against a disposable copy before approval.
    goals::Goal RehearseGoal(const goals::Goal& goal, std::string& outSummary);
    // Narrow scope from configured policy; the plan cannot grant itself authority.
    [[nodiscard]] actions::CapabilitySettings DeriveGoalScope() const;
    void ConfigureOperatorCallbacks();
    [[nodiscard]] bool OperatorAdmitted(std::stop_token stopToken) const;
    void EnrichOperatorObservation(computer::ComputerTaskContext& context, std::stop_token stopToken);
    // Try UIA first; ambiguous matches forbid fallback. Stamp evidence from runtime observations.
    void ResolveVisualTarget(actions::ActionRequest& request, const actions::windows::DesktopObservation& observation);
    bool TryHandleGoalInput(const std::string& input, SessionResult& result);
    bool TryHandleOperateInput(const std::string& input, SessionResult& result);
    bool RunOperateGoal(const std::string& request, SessionResult& result);
    // Centralizes archive enablement and sensitive-content refusal.
    void ArchiveTurn(const std::string& role, const std::string& content, const memory::MemoryScope& scope = {},
        std::function<bool()> admission = {}, const std::vector<conversationMediaReference>& mediaReferences = {});
    // Applies bounded subject evidence and reports changed preferences.
    void RecordPreferenceEvidence(const std::vector<identity::PreferenceObservation>& observations);
    std::string ResolveLocalSpeaker(const std::string& input, agents::InputContext& captured);
    void RecordRelationshipEvidence(const std::string& entityId, const std::string& userInput, const std::string& reply, bool succeeded);
    void PersistIdentity();
    void StartStateMaintenance();
    void StopStateMaintenance();
    // Called under operationMutex; preparation itself runs on the VM owner's worker.
    void StartVirtualMachine();
    void StopVirtualMachine();
    void RefreshMemoryBackfill();
    void RefreshSemanticDuplicateScope(const memory::MemoryScope& scope, std::function<bool()> admission);
    // Requires consistent evidence before changing development.
    void RecordDevelopmentEvidence(const identity::TurnObservation& observation);
    // Feeds drives the same confirmed stimulus used by appraisal.
    void ObserveDrives(const emotion::Stimulus& stimulus);
    // Asks whether there is any reason to act. Called from the initiative loop rather
    // than from a timer of its own: a timer may permit an activity, never motivate one.
    void ConsiderAutonomousActivity(const std::string& triggerReason);
    void RunAutonomousActivity(
        const autonomy::ActivityDecision& decision, const std::string& triggerReason, std::stop_token stopToken = {});
    [[nodiscard]] autonomy::ActivityOutcome ExecuteComputer(
        const autonomy::Activity& activity, const autonomy::ActivityDecision& decision, std::stop_token stopToken);
    [[nodiscard]] autonomy::AutonomyEvidence GatherAutonomyEvidence() const;
    [[nodiscard]] autonomy::AutonomyCost GatherAutonomyCost() const;
    // Samples attention and input-clock reliability.
    [[nodiscard]] initiative::AttentionContext SampleAttention() const;
    // Waits for an input pause, timeout, or a new user interaction.
    [[nodiscard]] initiative::AttentionContext AwaitInputPause(std::stop_token stopToken, std::uint64_t inputGeneration) const;
    // Interrupts whatever she chose to do because the user needs attention. Interrupted
    // is not cancelled: what was cut off stays resumable.
    void PreemptAutonomousActivity(const std::string& because);
    // Carries out one decided activity. The scheduler decides; this is the only place
    // that acts, and every externally meaningful step inside it still goes through the
    // ordinary capability, policy, and initiative systems.
    [[nodiscard]] autonomy::ActivityOutcome ExecuteActivity(
        const autonomy::Activity& activity, const autonomy::ActivityDecision& decision, std::stop_token stopToken = {});
    [[nodiscard]] autonomy::ActivityOutcome ExecuteThink(
        const autonomy::Activity& activity, const autonomy::ActivityDecision& decision, std::stop_token stopToken = {});
    [[nodiscard]] autonomy::ActivityOutcome ExecuteObserve(
        const autonomy::Activity& activity, const autonomy::ActivityDecision& decision, std::stop_token stopToken = {});
    [[nodiscard]] autonomy::ActivityOutcome ExecuteResearch(const autonomy::Activity& activity, const autonomy::ActivityDecision& decision);
    [[nodiscard]] autonomy::ActivityOutcome ExecuteOrganizeMemory(
        const autonomy::Activity& activity, const autonomy::ActivityDecision& decision);
    [[nodiscard]] autonomy::ActivityOutcome ExecuteCreate(
        const autonomy::Activity& activity, const autonomy::ActivityDecision& decision, std::stop_token stopToken = {});
    [[nodiscard]] autonomy::ActivityOutcome ExecuteSpeak(const autonomy::Activity& activity, const autonomy::ActivityDecision& decision);
    // Whether the activity this worker is running is still the current one. Polled
    // between steps so a long activity yields to the user promptly rather than only at
    // its own boundaries.
    [[nodiscard]] bool ActivityWasInterrupted(const std::string& activityId) const;
    // Replays the tail of the previous session into context, so a restart continues a
    // conversation rather than starting one that has forgotten yesterday.
    void RestoreConversationContext(const memory::MemoryScope& scope, const std::function<bool()>& admission);
    [[nodiscard]] memory::MemoryScope CapturePrivateMemoryScope() const;
    // Caller holds speakerMutex and audienceMutex through the dependent operation.
    [[nodiscard]] memory::MemoryScope CapturePrivateMemoryScopeLocked() const;
    void QueueMemoryCorrectionProposals(const std::vector<memory::MemoryCorrectionProposal>& proposals, const RuntimeStamp& origin);
    void PruneMemoryCorrectionsLocked(const memory::MemoryScope& scope, const RuntimeStamp& origin);
    bool ReviseMemoryOwnerRequestedLocked(const memory::MemoryRevisionRequest& request, memory::MemoryRevisionReceipt& outReceipt,
        std::string& outError, std::stop_token stopToken, std::optional<memory::MemoryScope> proposalScope = std::nullopt);
    struct PendingMemoryCorrection
    {
        memory::MemoryCorrectionProposal proposal;
        RuntimeStamp origin;
    };
    // Transient review state only. No proposal grants persistence authority.
    mutable std::mutex memoryCorrectionMutex;
    std::vector<PendingMemoryCorrection> memoryCorrections;
    std::string privateContextParticipant;
    // The latest speaker change came from the speaker naming themselves (see NamesThemselves).
    bool speakerNamedThemselves = false;
    std::string privateContextAudience;
    // The newest typed or merged exchange as each store holds it, kept so a regenerate
    // or edit retracts exactly that exchange and nothing older. Cleared at the start of
    // every turn; guarded by operationMutex.
    struct RetractableExchange
    {
        bool privateContext = false;
        std::uint64_t audienceRevision = 0;
        std::string participantId;
        std::string input;
        std::string contextUser;
        std::string contextAssistant;
        std::string archivedAssistant;
        std::vector<conversationMediaReference> mediaReferences;
        std::vector<conversationMediaReference> generatedMediaReferences;
        bool hasAssistant = true;
        std::uint64_t conversationEpoch = 0;
    };
    std::optional<RetractableExchange> lastExchange;
    void RememberExchange(const agents::InputBatch& batch, const SessionResult& result, bool privateContext);
    SessionResult RetryLastExchange(const std::string& replacement, bool& outRetracted);
    // Submit already holds operationMutex when /eval arrives; the public entry point locks.
    evaluation::EvaluationReport RunConversationEvaluationUnlocked(
        const std::vector<evaluation::EvaluationCase>& cases, std::stop_token stopToken);
    // The checked-in corpus unless RuntimeData supplies one, so cases can be added
    // without a rebuild and an edited corpus cannot be silently restored by one.
    [[nodiscard]] std::vector<evaluation::EvaluationCase> LoadEvaluationCorpus(std::string& outSource);
    void StartVoiceWarmup();
    void StopVoiceWarmup();
    // Logs which inference path the voice actually loaded on, once the clone model is
    // resident and the answer is a fact rather than a configuration value.
    void ReportVoiceBackend(const speech::VoiceOperationResult& prepared);
    // Shared by the immediate typed path and the merged voice path. Callers hold
    // operationMutex; the arbiter has already decided what the turn's text is.
    SessionResult SubmitTurn(const std::string& input, agents::InputSource source, std::vector<attachments::StagedAttachment> files = {},
        std::vector<conversationMediaReference> replayMedia = {}, std::function<bool()> originAdmission = {});
    SessionResult RunTurnLocked(const agents::InputBatch& batch, std::vector<attachments::StagedAttachment> files = {},
        std::vector<conversationMediaReference> replayMedia = {}, std::function<bool()> originAdmission = {});
    void InitializeTaskContracts();
    [[nodiscard]] std::shared_ptr<const core::TaskContract> BuildTurnTaskContract(const agents::InputBatch& batch);
    [[nodiscard]] std::shared_ptr<const core::TaskContract> CaptureOwnedTaskContract(
        const RuntimeStamp& stamp, const std::string& goal, const std::string& parentTaskId = {});
    [[nodiscard]] bool TaskContextCurrent(const core::TaskContract& task) const;
    [[nodiscard]] std::shared_ptr<const core::TaskContract> BuildActionTaskContract(
        const actions::ActionRequest& request, const RuntimeStamp& stamp, std::stop_token stopToken);
    [[nodiscard]] std::string TaskContractRefusal(const core::TaskContract& task, std::stop_token stopToken) const;
    // The owner's allowlisted MCP tools for one private turn, behind the confirmation
    // handler and the action audit. Empty when no server is enabled or the audit is down.
    [[nodiscard]] std::vector<agents::ChatTool> McpChatTools(const ConfirmationHandler& handler, std::stop_token stopToken);

    agents::InputContext CaptureInputContext(agents::InputSource source, const identity::SpeakerObservation& speaker = {});
    [[nodiscard]] bool InputContextCurrent(const agents::InputContext& captured) const;
    void InitializeSpeakerEnrollment();
    void ConfigureSpeakerResolver();
    void CancelSpeakerEnrollment();
    [[nodiscard]] bool SpeakerEnrollmentAdmitted(const speech::SpeakerEnrollmentContext& context) const;
    bool TryHandleSpeakerEnrollment(const agents::InputBatch& input, SessionResult& result);
    bool CaptureSpeakerEnrollmentSample(const std::filesystem::path& wave, std::stop_token stopToken, std::string& outMessage);
    void InvalidateAudience();
    [[nodiscard]] std::function<bool()> CaptureSpeechAdmission(const identity::AudienceContext& audience, const RuntimeStamp& origin) const;
    // What the microphone reports: status, and hands-free transcripts meant for her.
    void OnRecognitionEvent(const speech::RecognitionEvent& recognitionEvent);
    // Runs one turn so that a throw is a failed turn rather than a lost session: the
    // voice drain and adapter loops have no one above them to catch it, and every caller
    // would otherwise be left with busy set and nothing ever clearing it.
    SessionResult GuardTurn(const std::function<SessionResult()>& turn);
    SessionResult RunTurnUnguarded(const agents::InputBatch& batch, std::vector<attachments::StagedAttachment> turnFiles = {},
        std::vector<conversationMediaReference> replayMedia = {}, std::function<bool()> originAdmission = {});
    SessionResult ActOnScreenLocked(const std::string& instruction);
    // Runs a background worker's loop until stop is requested. Nothing thrown may leave
    // a worker thread -- an exception escaping a std::jthread ends the process -- so a
    // loop that throws is logged and started again after a short pause.
    void RunBackgroundLoop(const char* worker, std::stop_token stopToken, const std::function<void()>& loop);
    // Runs merged voice turns once their window closes. Its own thread rather than the
    // shell's timer, so listening does not depend on a debug window being open.
    void StartInputDrain();
    void StopInputDrain();
    void StartScreenAwareness();
    void StopScreenAwareness();
    void SignalScreenAwareness(const std::string& reason);
    void CancelScreenAwarenessAttempt();
    [[nodiscard]] std::string CurrentScreenContext() const;
    // Its own thread, not the shell's poll timer. A companion that only considers speaking
    // while a debug window happens to be open is not a companion.
    void StartInitiativeLoop();
    void StopInitiativeLoop();
    void SignalInitiative(const std::string& reason);
    struct EditorObservationRecord
    {
        perception::SavedFileObservation source;
        agents::InputContext input;
        std::uint64_t epoch = 0;
        std::uint64_t inputGeneration = 0;
    };
    [[nodiscard]] bool EditorObservationCurrent(const EditorObservationRecord& observation) const;
    [[nodiscard]] std::string CurrentEditorContext() const;
    [[nodiscard]] perception::SavedFileReference CurrentSavedFileContext() const;
    void ClearEditorObservation();
    void ExpireEditorObservation(std::chrono::system_clock::time_point now = std::chrono::system_clock::now());
    // Called with operationMutex held before private history is read or extended.
    [[nodiscard]] bool PreparePrivateContext(const memory::MemoryScope& scope, const std::function<bool()>& admission);
    // Called with operationMutex held after an optional opening has finished.
    void RetireOptionalOpeningLocked(std::stop_token token, const RuntimeStamp& origin, const identity::AudienceContext& audience);
    [[nodiscard]] std::function<bool()> CaptureInitiativeAdmission(const initiative::Proposal& proposal,
        const RuntimeStamp& origin, const identity::AudienceContext& audience, std::uint64_t inputGeneration,
        std::uint64_t awarenessEpoch, bool requireSpareResources = true,
        std::function<initiative::AttentionContext()> sampleAttention = {}) const;
    void StartCuriosityLoop();
    void StopCuriosityLoop();
    // Her review of her own code. Off without a source tree beside the build.
    void StartSelfImprovement();
    void StopSelfImprovement();
    bool HandleImprovementCommand(const std::string& input, SessionResult& result);
    void SignalCuriosity(const std::string& reason);
    void StartExternalAdapterLoop();
    // The local OpenAI-compatible API, when the owner enabled it; and what /api says.
    void StartLocalApi();
    [[nodiscard]] std::string LocalApiStatusText() const;
    void StopExternalAdapterLoop();
    void QueueExternalAdapterEvent(const presence::ExternalAdapterEvent& event);
    std::stop_token BeginOperation();
    // The token for the operation already in flight. BeginOperation replaces the stop
    // source, so a nested run must not call it: doing so would discard a stop the user
    // requested while the outer operation was still dispatching.
    [[nodiscard]] std::stop_token CurrentOperationToken() const;

    // Background tasks. One runs at a time on its own thread with its own stop source,
    // so she can keep talking while she works and a new message never cancels it.
    bool LaunchTask(const std::string& title, std::function<goals::Goal(std::stop_token)> execute, std::string& outMessage,
        bool videoGeneration = false);
    struct TaskContext
    {
        identity::AudienceContext audience;
        std::string participantId;
    };
    [[nodiscard]] TaskContext CaptureTaskContext() const;
    [[nodiscard]] bool CanDiscloseTask(const TaskContext& captured, const RuntimeStamp& origin, const TaskContext& current) const;
    void FinishTask(const goals::Goal& finished, const RuntimeStamp& origin, const TaskContext& context);
    // Returns false when no task was running.
    bool CancelTask(const std::string& because);
    void StopTaskWorker();
    // Empty when no task is running.
    [[nodiscard]] std::string RunningTaskTitle() const;

    // Reminders and timers: set in plain words, listed and cancelled with /reminders,
    // delivered from PollBackgroundEvents.
    bool TryHandleReminderInput(const std::string& input, SessionResult& result);
    void DeliverDueReminders(planning::WallClock::time_point now);
    // "'stretch' at 3:05 PM (in 12 min); ..." for the state packet. Empty if none.
    [[nodiscard]] std::string DescribeReminders() const;

    // What the user copied, for a turn that asks about it; empty for any other turn.
    // Bounded, marked as untrusted, never saved, and withheld if it holds a credential.
    [[nodiscard]] std::string ClipboardReference(const std::string& input);
    // The attachment library, created on first use. AttachmentsIfPresent does not create
    // one: a turn only searches documents when the user has attached some.
    attachments::AttachmentLibrary& Attachments();
    attachments::AttachmentLibrary* AttachmentsIfPresent();
    void DrainForgottenMedia();
    [[nodiscard]] std::optional<std::string> AttachmentRefusal() const;
    // This turn's attached files and any passages from earlier ones, as the turn
    // reference and the pictures for the newest message.
    attachments::TurnAttachments PrepareTurnAttachments(const std::string& input, std::vector<attachments::StagedAttachment> files,
        std::stop_token stopToken, const std::vector<conversationMediaReference>& references = {});
    // The goal runner serves one goal at a time: work that needs it while a task holds
    // it is refused here, with a way out. Returns true when it refused.
    bool RefuseWhileTaskRuns(SessionResult& result);
    // The token of the goal executing now: the task's own, or the operation's.
    [[nodiscard]] std::stop_token GoalToken() const;
    // "Working on X (latest: ...)" or a recent result, for the state packet. Empty if none.
    [[nodiscard]] std::string DescribeRunningTask() const;
    [[nodiscard]] std::string DescribeFinishedTask() const;
    // Applies returned turn events; subsystems cannot mutate session state directly.
    SessionResult ApplyTurn(TurnOutcome outcome);

    void HandleSpeechEvent(const speech::SpeechEvent& speechEvent);
    void HandleSynthesisObservation(const speech::SynthesisObservation& observation);
    void LoadSpeechFaultHistory();
    void RestoreSelectedSpeechFault();
    void PublishVoiceHealth() const;
    void ReportSpeechHistoryFailure();
    void SetState(
        RuntimeState newState, const std::string& activity = "", std::uint64_t audienceRevision = 0, const RuntimeStamp& origin = {});
    void PublishAffect();
    void Publish(RuntimeEventKind kind, const std::string& message, std::uint64_t turnId = 0, std::uint64_t audienceRevision = 0,
        const RuntimeStamp& origin = {}) const;
    void PublishComponent(const std::string& component, const std::string& phase, const std::string& message,
        double elapsedMilliseconds = -1.0, int queueDepth = 0, std::uint64_t turnId = 0, const std::string& resource = {},
        std::uint64_t audienceRevision = 0, const RuntimeStamp& origin = {}) const;
    void PublishResourcePlan() const;
    void PublishResourceUsage(const resources::UsageSnapshot& snapshot) const;
    void StartResourceMonitor();
    void UpdateResourceLoad(const resources::UsageSnapshot& snapshot);

    CompanionPaths companionPaths;
    SessionIdentity sessionIdentity;
    std::mutex testCommandMutex;
    TestRunRuntime testRunRuntime;
    bool testCommandsOpen = true;
    bool testRunConfigured = false;
    std::string testRunConfigurationError;
    resources::RuntimeLease foregroundLease;
    std::shared_ptr<policy::CompanionAuthority> companionAuthority;
    agents::AgentWorkflow agentWorkflow;
    std::atomic<AgentProviderMode> workflowProviderMode = AgentProviderMode::Local;
    mutable std::mutex workflowPersistenceMutex;
    agents::AgentWorkflow::Provider AgentProvider(AgentProviderMode mode);
    void ObserveAgentWorkflow(const agents::WorkflowSnapshot& snapshot, AgentProviderMode mode);
    void AdvanceAgentWorkflow();
    struct AgentLaunchOptions
    {
        // Narrows the captured tool scope to reading inside approved folders, whatever else
        // the owner has granted.
        bool readOnlyTools = false;
        // A question to investigate rather than a plan to draft: findings tied to receipts,
        // what they do not cover, and what would confirm them.
        bool investigation = false;
        agents::WorkflowBudget budget;
    };
    // One workflow start for Agent Studio and chat alike.
    bool LaunchAgentWorkflow(
        const std::string& id, const std::string& objective, AgentProviderMode mode, const AgentLaunchOptions& options, std::string& outError);
    // Chat delegation (sessionDelegation.cpp). The executors run on the conversation turn.
    agents::ToolExecution DelegateFromChat(const agents::DelegationSubmission& submission, const agents::ToolCallContext& call);
    agents::ToolExecution DelegatedTaskStatusForChat(const std::string& taskId, const agents::ToolCallContext& call) const;
    agents::ToolExecution CancelDelegatedTaskForChat(const std::string& taskId, const agents::ToolCallContext& call);
    [[nodiscard]] bool DelegatedTaskKnown() const;
    // Called from AdvanceAgentWorkflow. True when the workflow is a chat task, which then
    // follows its own acceptance path instead of Agent Studio's automatic one.
    bool AdvanceDelegatedWorkflow(const agents::WorkflowSnapshot& snapshot);
    // Agent Studio started a different workflow, so a chat task can never report later.
    void RetireDelegationFor(const std::string& newWorkflowId);
    // Agent Studio deliberately restarted this same task (a retry with changed evidence, or a
    // resume): its next outcome is a new revision, reported afresh. Only an explicit restart
    // reopens a task; a workflow merely seen running again never does.
    void ReopenDelegationFor(const std::string& workflowId);
    // Whether the person in the conversation now is the one the task was delegated for.
    [[nodiscard]] bool DelegationDisclosed() const;
    // Stop and companion retirement: no delegated outcome may be reported afterwards.
    void CancelDelegation(const std::string& because);
    [[nodiscard]] std::string DescribeDelegatedRunning() const;
    [[nodiscard]] std::string DescribeDelegatedFinished() const;
    void PersistDelegation();
    void PublishDelegation(const std::string& phase, const std::string& message) const;
    void StartDelegationWorker();
    void StopDelegationWorker();
    void RunDelegationReport(std::stop_token stopToken);
    RuntimeEventBus eventBus;
    logger appLogger;
    messageRouter router;
    configManager config;
    commandManager commands;
    conversationContext context;
    appSettings settings;
    aiProfile profile;
    resources::ResourcePlan resourcePlan;
    resources::ResourceMonitor resourceMonitor;
    actions::ActionRuntime actionRuntime;
    audit::RuntimeEvidenceBridge runtimeEvidenceBridge;
    // Declared after actionRuntime: GoalRunner holds references to both of these.
    goals::GoalStore goalStore;
    goals::GoalRunner goalRunner;
    AffectController affectController;
    // Primary emotion path. AffectController remains as the deterministic fallback and
    // baseline; this is what reaches the prompt, the badge, and speech.
    emotion::EmotionRuntime emotionRuntime;
    identity::DevelopmentEngine developmentEngine;
    autonomy::DriveController driveController;
    autonomy::ActivityScheduler activityScheduler;
    mutable std::mutex autonomyMutex;
    autonomy::DriveState drives;
    autonomy::ActivityDecision lastAutonomyDecision;
    // What was last written to the log, so a repeated identical decision is published as
    // an event but not logged again. Logging every idle evaluation would bury the log;
    // logging none of them makes a silent Revia impossible to diagnose.
    std::string lastLoggedAutonomy;
    mutable std::mutex loadMutex;
    resources::LoadAdjustment currentLoad;
    // Require several consistent samples before adopting a changed load policy.
    resources::LoadAdjustment candidateLoad;
    int candidateLoadSamples = 0;
    static constexpr int loadSamplesBeforeAdopting = 3;
    std::optional<autonomy::Activity> runningActivity;
    bool autonomousExecutionActive = false;
    std::stop_source autonomousAttemptStopSource;
    // Rolling counters the scheduler charges against. Kept here rather than in the
    // scheduler so it stays a pure function of its inputs.
    std::deque<std::chrono::steady_clock::time_point> recentActivities;
    std::chrono::steady_clock::time_point lastActivityAt{};
    speech::SpeechService speechService;
    diagnostics::IssueLog speechIssues;
    std::mutex speechObservationMutex;
    std::uint64_t lastSpeechObservationId = 0;
    bool speechIssuesLoaded = false;
    std::atomic<bool> speechHistoryWarningReported{false};
    std::atomic<bool> agentOwnCheck{true};
    // Arbitrates audio ownership; synthesis and song playback keep their own owners.
    speech::SpeechCoordinator speechCoordinator;
    // Which coordinated intent currently owns the speech backend, so the floor is
    // released by the utterance that actually held it rather than by whatever happens to
    // be active when a late event arrives. Zero when the coordinator started nothing.
    std::atomic<std::uint64_t> speakingIntentId{0};
    speech::SpeechRecognitionService speechRecognitionService;
    std::unique_ptr<speech::SpeakerEnrollmentDialogue> speakerEnrollment;
    mutable std::mutex speakerEnrollmentMutationMutex;
    std::atomic<std::uint64_t> speakerEnrollmentEpoch{1};
    mutable std::mutex audienceMutex;
    identity::AudienceContext configuredAudience{identity::AudienceKind::Private, "local-desktop", 1, {}};
    bool audienceExplicit = false;
    identity::AudienceKind lastInputAudience = identity::AudienceKind::Private;
    std::string lastInputParticipant;
    std::vector<conversationMessage> audienceHistory;
    // Whether hands-free speech was meant for her: her name, or a follow-up in time.
    speech::AddresseeGate addresseeGate;
    // A separate audio owner with its own device and its own thread. Nothing in here
    // touches the speech queue, so a song that fails to load cannot cost Revia her voice.
    performance::PerformanceRuntime performanceRuntime;
    presence::PresenceRuntime presenceRuntime;
    std::atomic<std::shared_ptr<presence::WebGuestRuntime>> webGuestRuntime;
    // Connections to the owner's MCP servers. Nothing connects until a private turn or
    // /mcp asks, and only enabled servers with allowlisted tools are ever offered.
    mcp::McpManager mcpManager;
    std::atomic<std::shared_ptr<presence::LocalApiRuntime>> localApiRuntime;
    // Written once before localApiRuntime is published, and read only after it is.
    std::string localApiToken;
    // The boundary an avatar will eventually sit behind. Her core publishes what she is
    // doing; a renderer decides what that looks like. The debug sink is the proof the
    // boundary carries enough to draw from, before there is anything to draw.
    presentation::PresentationBus presentationBus;
    std::shared_ptr<presentation::PresentationController> avatar;
    std::shared_ptr<presentation::DebugPresentationSink> presentationDebug;
    // Integrations. They observe and propose; they never execute and never hold
    // authority of their own.
    skills::SkillManager skillManager;
    std::mutex learningStudioMutex;
    std::unique_ptr<skills::SkillPackageStore> skillPackages;
    std::unique_ptr<learning::LearningRecordStore> learningRecords;
    // The last few private replies with their exact exchanges, in memory only, newest last.
    std::mutex deliveredRepliesMutex;
    std::deque<learning::DeliveredReply> deliveredReplies;
    void HoldDeliveredReply(const responseOutput& reply, std::uint64_t audienceRevision, const std::string& participantId);
    // Drops held replies and kept captures that name `source`, or every one when it is empty.
    // Returns why kept captures could not be withdrawn, or nothing.
    learning::CaptureWithdrawalResult WithdrawLiveCaptures(const std::string& source);
    [[nodiscard]] learning::LiveCaptureStore CaptureStore() const;
    // The kept captures as last listed, read again only when the store's revision changes or
    // this session changes the store. The Learning panel asks for them every second.
    std::mutex liveCaptureIndexMutex;
    std::string liveCaptureIndexRevision;
    std::vector<learning::LiveCaptureSummary> liveCaptureIndex;
    std::string liveCaptureIndexError;
    void ListLiveCaptures(LearningStudioSnapshot& snapshot, bool privateAudience);
    void InvalidateLiveCaptureIndex();
    mutable std::mutex developmentStudioMutex;
    std::shared_ptr<improvement::SelfDevelopment> selfDevelopment;
    std::string presentationCandidateId;
    perception::WindowEventMonitor windowEventMonitor;
    perception::ActivityHistory activityHistory;
    initiative::InitiativeController initiativeController;
    initiative::InputRhythm inputRhythm;
    initiative::ConversationStarter conversationStarter;
    mutable std::mutex editorObservationMutex;
    std::shared_ptr<const EditorObservationRecord> editorObservation;
    std::deque<std::string> editorSeenRevisions;
    std::atomic<std::uint64_t> editorObservationEpoch{0};
    std::atomic<std::shared_ptr<std::stop_source>> editorOpeningStop;
    initiative::CuriosityJournal curiosityJournal;
    agents::CuriosityAgent curiosityAgent;
    vision::ScreenCaptureService screenCaptureService;
    vision::CameraCaptureService cameraCaptureService;
    mutable std::mutex cameraMutex;
    std::chrono::steady_clock::time_point lastCameraCaptureAt{};
    std::deque<std::chrono::steady_clock::time_point> recentCameraCaptures;
    vision::VisionActionParser visionActionParser;
    actions::windows::VisionUiaResolver visionUiaResolver;
    // Eyes for the operator loop. It performs no action and holds no capability: what it
    // sees still reaches the machine only as a typed action through the same policy,
    // confirmation and audit path as everything else.
    actions::windows::DesktopObserver desktopObserver;
    // Borrows desktopObserver, so it must be declared after it.
    computer::ComputerTaskCoordinator computerTasks;
    // Borrows router residency; model processes remain session-owned.
    intelligence::ModelLifetimeCoordinator modelLifetime{router.Residency()};
    actions::windows::ApplicationControlDiscovery applicationControlDiscovery;
    llamaCppServerProcess llamaServerProcess;
    llamaCppServerProcess fastServerProcess;
    llamaCppServerProcess expertServerProcess;
    llamaCppServerProcess embeddingServerProcess;
    llmSettings fastLlmSettings;
    llmSettings expertLlmSettings;
    bool fastBrainConfigured = false;
    bool expertBrainConfigured = false;
    struct BrainPreparation
    {
        std::atomic<bool> attempted{false};
        std::atomic<bool> succeeded{false};
        void Reset()
        {
            succeeded.store(false);
            attempted.store(false);
        }
    };
    // Optional graph preparation is attempted once per observed backend lifetime.
    // Cancellation leaves the attempt retryable; ordinary failure keeps it Cold.
    BrainPreparation mainPreparation;
    BrainPreparation fastPreparation;
    BrainPreparation expertPreparation;
    agents::TurnCoordinator turnCoordinator;
    ConversationRuntime conversationRuntime;
    agents::InputArbiter inputArbiter;

    evaluation::EvaluationReport lastEvaluation;
    memory::ConversationArchive conversationArchive;
    std::shared_ptr<memory::MemoryReranker> memoryReranker = std::make_shared<memory::MemoryReranker>();
    std::shared_ptr<memory::MemoryNliWorker> memoryNli = std::make_shared<memory::MemoryNliWorker>();
    core::PreferenceStore preferenceStore;
    identity::RelationshipRegistry relationships;
    // Set by startup before the save worker runs. Failed loads must never turn
    // a fresh baseline into a replacement for an unreadable identity.
    bool identityPersistenceReady = false;
    std::chrono::milliseconds identitySaveInterval = std::chrono::seconds(30);
    std::chrono::milliseconds emotionSettleInterval = std::chrono::minutes(1);
    std::chrono::milliseconds relationshipQuietInterval = std::chrono::minutes(5);
    std::chrono::milliseconds quietConversationInterval = std::chrono::minutes(20);
    std::jthread stateMaintenanceWorker;
    // Protects attribution for the turn currently being handled.
    mutable std::mutex speakerMutex;
    // Local session attribution only. Adapter authors never replace this selection.
    std::string currentSpeakerId = identity::LocalUserEntityId();
    learning::SelfAssessmentEngine selfAssessment;
    // Workers must be destroyed before the router, bus, logger, and assessment they borrow.
    std::shared_ptr<improvement::ProposalStore> improvementStore = std::make_shared<improvement::ProposalStore>();
    improvement::ImprovementAgent improvementAgent;
    visual::DiagramStore diagramStore;
    visual::ImageGenerator imageGenerator;
    visual::VideoGenerator videoGenerator;
    // Declared after borrowed collaborators so it is destroyed first.
    DocumentWorkshop documentWorkshop;
    // The guest code tools' projects and generated files. Outlives every turn's tool executors.
    agents::SandboxWorkspace sandboxWorkspace;
    // The owner's local record of gate decisions; see ReviewDecisions.
    diagnostics::DecisionJournal decisionJournal;
    std::string conversationSessionId;
    // Writers also hold operationMutex; this lets the window read the id without it.
    mutable std::mutex conversationIdMutex;
    // Advanced whenever the chat on screen stops being the one it was: a new chat, continuing
    // or deleting one, forgetting them all. Even with archiving off, so a delegated task can
    // tell that the conversation it came from has gone.
    std::atomic<std::uint64_t> conversationEpoch{0};

    mutable std::mutex operationMutex;
    // Preference commands already run under operationMutex, while UI setters do not.
    // Synchronous status observers may read preferences during a live update.
    mutable std::recursive_mutex preferenceUpdateMutex;
    // Held only for preference snapshots and assignments, never worker joins/events.
    mutable std::mutex preferenceSnapshotMutex;
    // Held by the one thread running live appliers, which run outside preferenceUpdateMutex,
    // by Start while it launches the workers they start and stop, and by Stop while it closes
    // them off. Recursive because Start publishes status while holding it, and a synchronous
    // observer may change a preference from inside.
    mutable std::recursive_mutex preferenceApplyMutex;
    // Guarded by preferenceApplyMutex. Whether appliers may start, stop or reconfigure workers
    // and services: set once Start launches them, cleared when Stop begins.
    bool liveWorkersOpen = false;
    struct DueApplier
    {
        std::string key;
        bool owner = false;
    };
    // Appliers marked due and not yet run, and whether a thread is running them.
    mutable std::mutex dueAppliersMutex;
    std::vector<DueApplier> dueAppliers;
    std::atomic<bool> drainingAppliers{false};
    // The overlay's Booleans as Start loaded them, before startup derived anything from them.
    // A setting that applies at the next start reports this as running.
    std::map<std::string, bool> startupOwnerSettings;
    // The partly live preferences (performance.*) as Start read them; reported as running.
    std::map<std::string, bool> startupPartlyLivePreferences;
    std::optional<bool> virtualMachineEnabledAtStart;
    // The active profile's name as DisplayName() returns it. The window reads it on its own thread
    // while a Settings write on the settings worker may be replacing profile, so it is copied here
    // whenever a profile is applied.
    mutable std::mutex displayNameMutex;
    std::string displayNameSnapshot;
    mutable std::mutex cancellationMutex;
    mutable std::mutex confirmationMutex;
    mutable std::mutex voiceStudioMutex;
    mutable std::mutex channelMutex;
    mutable std::mutex initiativeSignalMutex;
    mutable std::mutex curiositySignalMutex;
    mutable std::mutex externalAdapterMutex;
    std::condition_variable_any externalAdapterCondition;
    std::deque<presence::ExternalAdapterEvent> externalAdapterQueue;
    // Public history is deliberately channel-scoped and memory-only. It never enters
    // the local user's conversationContext or durable conversation archive.
    std::unordered_map<std::string, std::deque<conversationMessage>> publicConversationContexts;
    // Monotonic ordinals keep LRU ordering independent of the clock.
    std::unordered_map<std::string, std::uint64_t> publicContextLastUsed;
    std::uint64_t publicContextClock = 0;
    std::condition_variable_any initiativeCondition;
    std::condition_variable_any curiosityCondition;
    std::uint64_t initiativeSignalVersion = 0;
    std::string initiativeSignalReason;
    std::uint64_t curiositySignalVersion = 0;
    std::string curiositySignalReason;
    std::stop_source curiosityAttemptStopSource;
    outputChannel outputTarget = outputChannel::LocalVoice;
    // Restore output only after nested composition actions finish.
    outputChannel previousOutputTarget = outputChannel::LocalVoice;
    std::string previousOutputApplication;
    int compositionDepth = 0;
    std::string outputApplication;
    std::stop_source activeStopSource;
    ConfirmationHandler confirmationHandler;
    // Loads the assigned Qwen3-TTS voice alongside the remaining startup stages.
    std::jthread voiceWarmupWorker;
    std::atomic<bool> voiceWarmupFinished = true;
    // Failed client attempts may leave remote preparation running; only verified
    // preparation success admits additional startup allocations.
    std::atomic<bool> voiceWarmupSucceeded = true;
    // Warmup starts before started=true; this flag tracks whether loading is still wanted.
    std::atomic<bool> voiceWarmupWanted = false;
    // The session owns the worker; this object owns its schedule and last observation.
    perception::ScreenAwarenessSchedule screenAwareness;
    std::jthread screenAwarenessWorker;
    std::jthread initiativeWorker;
    std::jthread curiosityWorker;
    std::jthread inputDrainWorker;
    std::jthread externalAdapterWorker;
    RuntimeEventBus::SubscriptionId presenceSubscriptionId = 0;
    RuntimeEventBus::SubscriptionId selfAssessmentSubscriptionId = 0;
    std::atomic<RuntimeState> state = RuntimeState::Offline;
    std::atomic<bool> started = false;
    std::atomic<bool> busy = false;
    struct BackgroundTask
    {
        std::string title;
        std::chrono::steady_clock::time_point startedAt;
        std::string progress;
        RuntimeStamp stamp;
        TaskContext context;
        bool videoGeneration = false;
        std::optional<conversationMediaReference> generatedMedia;
        std::uint64_t mediaEpoch = 0;
    };
    struct TaskReport
    {
        std::string summary;
        goals::GoalStatus status = goals::GoalStatus::Planned;
        std::chrono::steady_clock::time_point finishedAt;
        RuntimeStamp stamp;
        TaskContext context;
    };
    planning::ReminderBook reminders;
    std::function<std::optional<perception::ClipboardText>()> clipboardReader = [] { return perception::ReadClipboardText(6000); };
    std::mutex attachmentMutex;
    // Before the library: its embedding worker calls this, so it must be destroyed after.
    llamaCppEmbeddingService documentEmbeddings;
    std::unique_ptr<attachments::AttachmentLibrary> attachmentLibrary;
    std::vector<std::string> forgottenMedia;
    // Documents attached a turn or two ago, which a short follow-up is probably about.
    std::vector<std::string> recentDocumentIds;
    int recentDocumentTurns = 0;
    // Serialises launching against launching and stopping. The worker never takes it.
    std::mutex taskLaunchMutex;
    mutable std::mutex taskMutex;
    std::optional<BackgroundTask> activeTask;
    std::optional<TaskReport> lastTaskReport;
    std::stop_source taskStopSource;
    // Set while a goal executes, so its callbacks honour that goal's stop.
    std::optional<std::stop_token> executingGoalToken;
    std::optional<RuntimeStamp> executingGoalStamp;
    identity::AudienceContext executingGoalAudience;
    bool operatorNeedsVision = false;
    std::shared_ptr<browser::BrowserSession> interactiveBrowser;
    std::jthread taskWorker;
    std::shared_ptr<workspace::VirtualMachineRuntime> virtualMachine;
    // Counts launches, so a caller can tell whether its request started a task.
    std::atomic<std::uint64_t> tasksLaunched{0};
    struct GoalTokenScope
    {
        GoalTokenScope(ReviaSession& session, std::stop_token token);
        ~GoalTokenScope();
        GoalTokenScope(const GoalTokenScope&) = delete;
        GoalTokenScope& operator=(const GoalTokenScope&) = delete;
        ReviaSession& session;
        RuntimeStamp stamp;
        bool admitted = false;
    };
    std::atomic<bool> llmAvailable = false;
    std::atomic<std::uint64_t> userInteractionGeneration = 0;
    std::atomic<std::uint64_t> curiosityRunCounter = 0;
    std::atomic<std::int64_t> lastUserInteractionSteadyMs = 0;
    // Live response-filter controls are read by the conversation worker while the UI may
    // change the preference. Keep that handoff atomic instead of reading appSettings
    // concurrently; token/length ceilings are immutable after startup.
    std::atomic<bool> responseAiReviewEnabled = true;
    int responseAiMaxReviewTokens = 192;
    int responseMaxReplyCharacters = 12000;
    mutable std::mutex taskContractMutex;
    std::shared_ptr<const core::TaskContract> foregroundTaskContract;
    std::map<std::string, std::shared_ptr<const core::TaskContract>> ownedTaskContracts;
    std::optional<agents::InputContext> admittedTaskInputContext;
    // conversation.delegation, read by every chat turn's tool grant while the UI may change it.
    std::atomic<agents::DelegationMode> delegationMode = agents::DelegationMode::OnRequest;
    struct DelegationRecord
    {
        DelegatedTaskView view;
        // The person's own words on the delegating turn; the report answers these.
        std::string userRequest;
        // The workflow's stamp, and who the outcome may be reported to.
        RuntimeStamp origin;
        TaskContext context;
        memory::MemoryScope memoryScope;
        std::shared_ptr<const core::TaskContract> taskContract;
        // The chat it came from. Its outcome is reported there or not in chat at all.
        std::uint64_t conversationEpoch = 0;
        // Set by AdvanceDelegatedWorkflow, claimed by the report worker.
        bool reportDue = false;
        bool verifiedOutcome = false;
        // The deliverable she is about to examine, bound to its exact identity.
        std::optional<agents::WorkflowArtifact> candidate;
        // For an outcome without a verified deliverable: which stage stopped and why.
        std::string outcomeEvidence;
        unsigned reportAttempts = 0;
    };
    // Serialises chat launches against each other; never held across a model call.
    std::mutex delegationLaunchMutex;
    mutable std::mutex delegationMutex;
    std::condition_variable_any delegationCondition;
    std::optional<DelegationRecord> delegation;
    // Declared last: it borrows nearly everything above and must be joined before any of it
    // is destroyed. Stop() joins it before taking operationMutex.
    std::jthread delegationWorker;
};

} // namespace revia::runtime
