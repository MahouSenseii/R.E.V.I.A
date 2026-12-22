#include "Agents/chatTools.h"
#include "Agents/fileTools.h"
#include "Agents/toolLoop.h"
#include "Agents/toolRegistry.h"
#include "Core/messageRouter.h"
#include "LLM/writtenToolCalls.h"
#include "testSupport.h"

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <deque>
#include <fstream>
#include <iostream>
#include <mutex>
#include <thread>

namespace
{
using namespace revia::agents;
using revia::tests::Check;
using Json = nlohmann::json;
namespace actions = revia::actions;

void Write(const std::filesystem::path& path, const std::string& text)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

bool Holds(const std::string& text, const std::string& part)
{
    return text.find(part) != std::string::npos;
}

// Policy as the owner set it: inside `root` is allowed, except one folder that needs approval
// and one that is blocked.
struct Policy
{
    std::filesystem::path root;
    int listed = 0;
    int prompts = 0;

    ChatActionPort Port()
    {
        ChatActionPort port;
        port.evaluate = [this](const actions::ActionRequest& request)
        {
            actions::PolicyDecision decision;
            const std::string path = request.source.generic_string();
            decision.canonicalSource = request.source;
            const bool inside = path.starts_with(root.generic_string()) && !Holds(path, "..");
            decision.verdict = !inside || Holds(path, "/blocked") ? actions::PolicyVerdict::Blocked
                               : Holds(path, "/ask")              ? actions::PolicyVerdict::RequiresConfirmation
                                                                  : actions::PolicyVerdict::Allowed;
            decision.reason = inside ? "By policy." : "The source path is outside every approved root.";
            return decision;
        };
        port.execute = [this, evaluate = port.evaluate](const actions::ActionRequest& request, bool)
        {
            ++listed;
            actions::ActionOutcome outcome;
            outcome.policy = evaluate(request);
            outcome.result.attempted = outcome.result.succeeded = outcome.policy.verdict != actions::PolicyVerdict::Blocked;
            return outcome;
        };
        port.confirm = [this](const actions::ActionRequest&, const actions::PolicyDecision&)
        {
            ++prompts;
            return actions::ConfirmationChoice::Decline;
        };
        return port;
    }
};

void TestSearchSeesOnlyWhatPolicyAllows()
{
    revia::tests::ScopedTestDirectory directory;
    const auto root = directory.root / "notes";
    Write(root / "recipes" / "Pancake Recipe.md", "Flour\nTwo eggs\nMilk\n");
    Write(root / "trip.txt", "Pack the EGGS timer\nBook the train\n");
    Write(root / "photo.bin", std::string("eggs\0eggs", 9));
    Write(root / "node_modules" / "pancake.js", "eggs");
    Write(root / "blocked" / "eggs.txt", "secret eggs");
    Write(root / "ask" / "eggs.txt", "private eggs");
    Write(directory.root / "outside" / "eggs.txt", "outside eggs");

    Policy policy{root};
    const FileSearch search(policy.Port(), {root});
    const ToolCallContext context;

    const auto named = search.FindByName("recipe pancake", "", context);
    Check(named.succeeded && Holds(named.content, "Pancake Recipe.md") && !Holds(named.content, "pancake.js"),
        "A file was not found by the words in its name, or a tool folder was searched: " + named.content);
    Check(policy.listed == 1, "The search did not list its starting folder through the action port, so nothing was audited.");

    const auto pattern = search.FindByName("*.txt", "", context);
    Check(Holds(pattern.content, "trip.txt") && !Holds(pattern.content, "eggs.txt"),
        "A pattern search named a file in a folder policy refuses or would ask about: " + pattern.content);

    const auto lines = search.FindByContent("eggs", "", context);
    Check(lines.succeeded && Holds(lines.content, "Pancake Recipe.md:2: Two eggs") && Holds(lines.content, "trip.txt:1: Pack the EGGS timer"),
        "A content search lost a line, its number or its file: " + lines.content);
    Check(!Holds(lines.content, "secret") && !Holds(lines.content, "private") && !Holds(lines.content, "photo.bin") &&
              !Holds(lines.content, "outside"),
        "A content search showed text policy refuses, text it would ask about, or a binary file: " + lines.content);
    Check(policy.prompts == 0, "Searching turned into a run of approval prompts.");

    const auto elsewhere = search.FindByContent("eggs", (directory.root / "outside").generic_string(), context);
    Check(!elsewhere.succeeded && Holds(elsewhere.error, "outside every approved root"), "A folder outside the approved roots was searched.");

    const auto nothing = search.FindByName("invoice", "", context);
    Check(nothing.succeeded && Holds(nothing.content, "No file here"), "An empty search did not say that nothing matched.");

    std::stop_source stopped;
    stopped.request_stop();
    ToolCallContext ended;
    ended.stopToken = stopped.get_token();
    Check(!search.FindByName("trip", "", ended).succeeded, "A search ran after its turn was stopped.");

    FileSearchLimits narrow;
    narrow.maxEntries = 1;
    Check(Holds(FileSearch(policy.Port(), {root}, {}, narrow).FindByName("zzz", "", context).content, "stopped early"),
        "A search cut short by its limits did not say so.");
}

void TestASearchThatMissesSaysWhatIsClose()
{
    revia::tests::ScopedTestDirectory directory;
    const auto root = directory.root / "notes";
    Write(root / "lists" / "Groceries.md", "Oat milk\n");
    Write(root / "meetings.txt", "We signed the contracts today\n");
    Write(root / "a" / "plan.md", "one");
    Write(root / "b" / "plan.md", "two");
    Policy policy{root};
    const FileSearch search(policy.Port(), {root});
    const ToolCallContext context;
    const auto named = search.FindByName("grocery list", "", context).content;
    Check(Holds(named, "Groceries.md") && Holds(named, "closest") && !Holds(named, "meetings.txt"), "Another form of a file's name was not offered: " + named);
    const auto unknown = search.FindByName("invoice", "", context).content;
    Check(Holds(unknown, "No file here") && Holds(unknown, "meetings.txt"), "A search that found nothing did not show what there is: " + unknown);
    const auto inside = search.FindByContent("grocery", "", context).content;
    Check(Holds(inside, "Groceries.md (its name)"), "A file named like the words was not offered: " + inside);
    const auto line = search.FindByContent("signed contract", "", context).content;
    Check(Holds(line, "meetings.txt:1: We signed the contracts"), "A line with the same words was not offered: " + line);
    Check(Holds(search.FindByContent("helicopter", "", context).content, "No text file"), "Unrelated text was called close.");

    Check(std::filesystem::path(search.Locate("groceries.md", context)).filename() == "Groceries.md" &&
              std::filesystem::path(search.Locate("groceries.md", context)).is_absolute(),
        "A bare file name was not turned into its path.");
    Check(search.Locate("plan.md", context) == "plan.md" && std::filesystem::path(search.Locate("a/plan.md", context)).is_absolute(),
        "One of two files with the same name was picked, or the folder given with it was ignored.");
    Check(search.Locate("absent.md", context) == "absent.md", "A name that is not there was changed.");
}

void TestLongFilesArePaged()
{
    Check(TextPage("one\ntwo\n", 1, 4000).content == "one\ntwo\n", "A short file was changed.");
    std::string content;
    for (int line = 1; line <= 500; ++line)
        content += "line " + std::to_string(line) + " of the long file\n";
    std::size_t next = 1;
    std::string read;
    int pages = 0;
    while (next <= 500 && pages < 50)
    {
        const auto page = TextPage(content, next, 1500);
        Check(page.succeeded && page.content.size() <= 1500, "A page is larger than its limit.");
        const std::size_t note = page.content.rfind("[Lines ");
        Check(note != std::string::npos, "A page did not say which lines it holds.");
        read += page.content.substr(0, note);
        const std::size_t at = page.content.find("start_line ", note);
        next = at == std::string::npos ? 501 : std::stoul(page.content.substr(at + 11));
        ++pages;
    }
    Check(read == content && pages > 3, "Reading page by page lost or repeated a line.");
    Check(!TextPage(content, 900, 1500).succeeded, "A line past the end was read.");
    Check(TextPage(std::string(9000, 'x'), 1, 1500).content.size() <= 1600, "One enormous line escaped the page limit.");
}

void TestNewFilesAreTextAndNeverReplaceOne()
{
    const std::vector<std::filesystem::path> roots = {std::filesystem::temp_directory_path()};
    std::string error;
    const auto note = NewTextFileRequest("shopping.md", "- milk", roots, error);
    Check(error.empty() && note.type == actions::ActionType::WriteTextFile && note.expectedDigest == "missing" &&
              note.source == roots.front() / "shopping.md" && note.value == "- milk",
        "A new note was not a create-only write in the approved folder: " + error);
    for (const char* refused : {"run.bat", "setup.ps1", "page.html", "tool.exe", "noextension", ""})
    {
        (void)NewTextFileRequest(refused, "text", roots, error);
        Check(!error.empty(), std::string("A file that is not plain text was accepted: ") + refused);
    }
    (void)NewTextFileRequest("empty.txt", "", roots, error);
    Check(!error.empty(), "An empty file was accepted.");
}

void TestRepairKeepsTheMeaning()
{
    const std::string schema = R"({"type":"object","properties":{"path":{"type":"string"},"line":{"type":"integer"},)"
                               R"("deep":{"type":"boolean"}},"required":["path"],"additionalProperties":false})";
    const auto repaired = [&schema](const std::string& arguments) { return Json::parse(RepairToolArguments(schema, arguments)); };
    Check(repaired(R"({"path":"a","line":"12","deep":"true"})") == Json({{"path", "a"}, {"line", 12}, {"deep", true}}),
        "A number or true written as text was not read as one.");
    Check(repaired(R"({"path":42,"line":null})") == Json({{"path", "42"}}), "A number for text or a null option was not put right.");
    Check(repaired(R"({"path":"a","line":"12 lines"})").at("line") == "12 lines", "Text that only begins with a number was changed.");
    Check(repaired(R"({"path":null})").at("path").is_null(), "A missing required value was hidden.");
    Check(RepairToolArguments(schema, "not json") == "not json", "Text that is not JSON was changed.");
}

// Answers each request with the next scripted reply and keeps what it was sent.
class Backend
{
  public:
    Backend()
    {
        server.Get("/health", [](const auto&, auto& response) { response.set_content(R"({"status":"ok"})", "application/json"); });
        server.Get("/v1/models", [](const auto&, auto& response)
        { response.set_content(R"({"data":[{"id":"assistant-tools-fixture"}]})", "application/json"); });
        server.Post("/v1/chat/completions", [this](const auto& request, auto& response)
        {
            std::lock_guard lock(mutex);
            requests.push_back(Json::parse(request.body));
            Json choice = {{"delta", {{"content", "Done."}}}, {"finish_reason", "stop"}};
            if (!replies.empty() && requests.back().value("tool_choice", "") != "none")
            {
                choice = replies.front();
                replies.pop_front();
            }
            response.set_content("data: " + Json{{"choices", Json::array({choice})}}.dump() + "\n\ndata: [DONE]\n\n", "text/event-stream");
        });
        port = server.bind_to_any_port("127.0.0.1");
        worker = std::jthread([this] { server.listen_after_bind(); });
        while (!server.is_running())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ~Backend()
    {
        server.stop();
        worker.join();
    }
    void Call(const std::string& name, const Json& arguments)
    {
        std::lock_guard lock(mutex);
        replies.push_back({{"delta", {{"tool_calls", Json::array({{{"index", 0}, {"id", "c" + std::to_string(++calls)}, {"type", "function"},
                                                         {"function", {{"name", name}, {"arguments", arguments.dump()}}}}})}}},
            {"finish_reason", "tool_calls"}});
    }
    void Say(const std::string& text)
    {
        std::lock_guard lock(mutex);
        replies.push_back({{"delta", {{"content", text}}}, {"finish_reason", "stop"}});
    }
    std::string LastResult(const std::size_t request)
    {
        std::lock_guard lock(mutex);
        return requests.at(request).at("messages").back().value("content", "");
    }
    std::vector<Json> Requests()
    {
        std::lock_guard lock(mutex);
        return requests;
    }
    int port = 0;

  private:
    httplib::Server server;
    std::jthread worker;
    std::mutex mutex;
    std::deque<Json> replies;
    std::vector<Json> requests;
    int calls = 0;
};

responseOutput Run(Backend& backend, const ToolLoop& loop, const messageRouter::DeltaHandler& onDelta = {})
{
    revia::tests::ScopedTestDirectory directory;
    llmSettings settings;
    settings.host = "127.0.0.1";
    settings.port = backend.port;
    settings.modelName = "assistant-tools-fixture";
    settings.contextSize = 32768;
    embeddingSettings embeddings;
    embeddings.bEnabled = false;
    messageRouter router((directory.root / "loop.db").string());
    router.ApplyLLMSettings(settings, embeddings, aiProfile{});
    return loop.Run(router, "Please help.", {{"user", "Please help."}}, {}, onDelta, {}, revia::llm::PrivateMemoryAccess::Denied);
}

ChatTool Counting(const std::string& name, const ToolEffect effect, int& count)
{
    ChatTool tool;
    tool.definition = {name, "A test tool.",
        R"({"type":"object","properties":{"q":{"type":"string"},"n":{"type":"integer"}},"required":["q"],"additionalProperties":false})"};
    tool.effect = effect;
    tool.execute = [&count](const Json&, const ToolCallContext&) { return ToolExecution::Ok("answer " + std::to_string(++count)); };
    return tool;
}

void TestRepeatedCallsAreNotRunAgain()
{
    int looked = 0;
    int reminded = 0;
    ToolRegistry registry;
    registry.Add(Counting("look", ToolEffect::ReadOnly, looked));
    auto remind = Counting("remind", ToolEffect::Effect, reminded);
    remind.oncePerTurn = true;
    registry.Add(remind);
    Backend backend;
    backend.Call("look", {{"q", "a"}, {"n", 1}});
    backend.Call("remind", {{"q", "stretch"}});
    backend.Call("remind", {{"q", "stretch"}});
    backend.Call("look", {{"n", 1}, {"q", "a"}});
    backend.Call("look", {{"q", "never reached"}});
    const auto output = Run(backend, ToolLoop(registry));
    Check(looked == 1 && reminded == 1, "The same call ran twice: look " + std::to_string(looked) + ", remind " + std::to_string(reminded));
    Check(Holds(backend.LastResult(3), "already made this exact call"), "A repeat was not explained to the model.");
    // Two steps that ran nothing new: the next request asks for the answer.
    Check(backend.Requests().size() == 5 && backend.Requests().back().value("tool_choice", "") == "none" && output.bSuccess &&
              output.response == "Done." && Holds(backend.LastResult(4), "No more tools can run") && !Holds(backend.LastResult(3), "No more tools"),
        "A model going in circles was not asked to answer.");
}

void TestAnEffectMakesReadingAgainWorthwhile()
{
    int looked = 0;
    int changed = 0;
    ToolRegistry registry;
    registry.Add(Counting("look", ToolEffect::ReadOnly, looked));
    registry.Add(Counting("change", ToolEffect::Effect, changed));
    Backend backend;
    backend.Call("look", {{"q", "a"}});
    backend.Call("change", {{"q", "b"}});
    backend.Call("look", {{"q", "a"}});
    (void)Run(backend, ToolLoop(registry));
    Check(looked == 2 && changed == 1, "A read after a change was refused as a repeat.");
}

void TestARefusedCallSaysHowToPutItRight()
{
    int looked = 0;
    ToolRegistry registry;
    registry.Add(Counting("look", ToolEffect::ReadOnly, looked));
    Backend backend;
    backend.Call("lookup", {{"q", "a"}});
    backend.Call("look", {{"q", "a"}, {"n", "3"}});
    backend.Call("look", {{"query", "a"}});
    (void)Run(backend, ToolLoop(registry));
    Check(Holds(backend.LastResult(1), "You have: look"), "An unknown tool was refused without naming the real ones: " + backend.LastResult(1));
    Check(looked == 1, "A number written as text was refused instead of read.");
    Check(Holds(backend.LastResult(3), "q (text, required)"), "A wrong argument was refused without naming the right ones: " + backend.LastResult(3));
}

void TestACallWrittenAsTextIsRunAndNeverSaid()
{
    const auto offered = [](const std::string& name) { return name == "look"; };
    std::string text = "Let me check.\n\n<tool_call>\n<function=look>\n<parameter=q>\nline one\nline two\n</parameter>\n</function>\n</tool_call>";
    auto calls = revia::llm::TakeWrittenToolCalls(text, offered);
    Check(text == "Let me check." && calls.size() == 1 && Json::parse(calls.front().arguments) == Json({{"q", "line one\nline two"}}),
        "A written call was not read, or was left in the reply: " + text);
    text = "<tool_call>{\"name\":\"look\",\"arguments\":{\"n\":3}}</tool_call>";
    calls = revia::llm::TakeWrittenToolCalls(text, offered);
    Check(text.empty() && calls.size() == 1 && calls.front().arguments == R"({"n":3})", "A written JSON call was not read.");
    text = "Hm.<tool_call>\n<function=look>\n<parameter=q>\nhalf";
    Check(revia::llm::TakeWrittenToolCalls(text, offered).empty() && text == "Hm.", "A call cut short was run or said.");
    for (const std::string example : {"Write <tool_call><function=other></function></tool_call> like this.", "The <tool_call> tag opens it.", "Plain."})
    {
        text = example;
        Check(revia::llm::TakeWrittenToolCalls(text, offered).empty() && text == example, "Text that is not a call was changed: " + text);
    }

    int looked = 0;
    ToolRegistry registry;
    registry.Add(Counting("look", ToolEffect::ReadOnly, looked));
    Backend backend;
    backend.Say("One moment.\n<tool_call>\n<function=look>\n<parameter=q>\na\n</parameter>\n</function>\n</tool_call>");
    std::string heard;
    const auto output = Run(backend, ToolLoop(registry), [&heard](const std::string& delta) { heard += delta; });
    Check(looked == 1 && output.bSuccess && output.response == "One moment.\n\nDone." && heard == output.response,
        "A written call was not run, or its markup was streamed: " + heard);
}

void TestAnEmptyAnswerAfterToolsIsAskedForOnce()
{
    int looked = 0;
    ToolRegistry registry;
    registry.Add(Counting("look", ToolEffect::ReadOnly, looked));
    Backend backend;
    backend.Call("look", {{"q", "a"}});
    backend.Say("");
    const auto output = Run(backend, ToolLoop(registry));
    Check(output.bSuccess && output.response == "Done." && looked == 1 && backend.Requests().size() == 3 &&
              backend.Requests().back().value("tool_choice", "") == "none",
        "A tool turn that came back empty was not asked for its answer: " + output.reason);
}

void TestTheToolNoteNamesOnlyWhatIsOffered()
{
    int count = 0;
    ToolRegistry registry;
    registry.Add(Counting("web_search", ToolEffect::ReadOnly, count));
    const auto note = ToolUseReplyNote(registry, true);
    Check(Holds(note, "web_search") && !Holds(note, "find_files") && !Holds(note, "list_reminders") && !Holds(note, "delegate_task") &&
              !Holds(note, "create_file"),
        "The note named a tool this turn does not have.");
}

void TestRemindersCanBeListedAndCancelled()
{
    revia::planning::ReminderBook book;
    const auto now = revia::planning::WallClock::now();
    Check(AddChatReminder(book, "stretch", "in 10 minutes", now).succeeded && AddChatReminder(book, "call Sam", "in 5 minutes", now).succeeded,
        "The fixture reminders could not be set.");
    const auto listed = ListChatReminders(book, now);
    Check(Holds(listed.content, "1. call Sam") && Holds(listed.content, "2. stretch"), "The reminders were not numbered by due time: " + listed.content);
    Check(!CancelChatReminder(book, 9).succeeded && !CancelChatReminder(book, 0).succeeded, "A reminder that is not there was cancelled.");
    Check(Holds(CancelChatReminder(book, 1).content, "call Sam") && book.Pending().size() == 1, "The wrong reminder was cancelled.");
}

void TestToolsAppearOnlyWithTheirPermission()
{
    ToolPermissions permissions;
    permissions.privateAudience = true;
    permissions.approvedRoots = {std::filesystem::temp_directory_path()};
    ToolExecutors executors;
    executors.readFile = [](const std::string&, const ToolCallContext&) { return ToolExecution::Ok(std::string(9000, 'x') + "\nsecond\n"); };
    executors.createFile = [](const std::string&, const std::string&, const ToolCallContext&) { return ToolExecution::Ok("Saved."); };
    executors.findFiles = executors.searchFiles = [](const std::string&, const std::string&, const ToolCallContext&) { return ToolExecution::Ok("x"); };
    executors.listReminders = [](const ToolCallContext&) { return ToolExecution::Ok("x"); };
    executors.cancelReminder = [](int, const ToolCallContext&) { return ToolExecution::Ok("x"); };
    auto registry = ToolRegistry::Project(permissions, executors);
    Check(registry.Find("find_files") && registry.Find("search_files") && !registry.Find("create_file") && !registry.Find("list_reminders"),
        "Finding files was not offered, or a tool was offered without its permission.");
    Check(Holds(registry.Find("read_file")->execute({{"path", "a"}, {"start_line", 2}}, {}).content, "second"), "start_line was ignored.");
    permissions.fileWritesAvailable = permissions.remindersPending = true;
    registry = ToolRegistry::Project(permissions, executors);
    Check(registry.Find("create_file") && registry.Find("list_reminders") && registry.Find("cancel_reminder"), "A permitted tool was not offered.");
    permissions.approvedRoots.clear();
    registry = ToolRegistry::Project(permissions, executors);
    Check(!registry.Find("find_files") && !registry.Find("create_file"), "File tools were offered with no approved folder.");
}
} // namespace

void RunAssistantToolsTests()
{
    TestSearchSeesOnlyWhatPolicyAllows();
    TestASearchThatMissesSaysWhatIsClose();
    TestLongFilesArePaged();
    TestNewFilesAreTextAndNeverReplaceOne();
    TestRepairKeepsTheMeaning();
    TestRepeatedCallsAreNotRunAgain();
    TestAnEffectMakesReadingAgainWorthwhile();
    TestARefusedCallSaysHowToPutItRight();
    TestACallWrittenAsTextIsRunAndNeverSaid();
    TestAnEmptyAnswerAfterToolsIsAskedForOnce();
    TestTheToolNoteNamesOnlyWhatIsOffered();
    TestRemindersCanBeListedAndCancelled();
    TestToolsAppearOnlyWithTheirPermission();
    std::cout << "Assistant tool checks passed: file search, paging, new files, repairs, repeats, refusals, reminders and permissions.\n";
}
