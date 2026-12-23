#include "Agents/toolRegistry.h"

#include "Actions/actionTypes.h"
#include "Agents/fileTools.h"
#include "Core/utf8.h"
#include "Evaluation/calculationVerifier.h"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <utility>

namespace revia::agents
{
namespace
{
using Json = nlohmann::json;

constexpr int MaximumArgumentDepth = 4;
constexpr std::size_t DescribedValueBytes = 80;

Json StringSchema(const std::size_t minimum, const std::size_t maximum, const std::string& description)
{
    return {{"type", "string"}, {"minLength", minimum}, {"maxLength", maximum}, {"description", description}};
}

Json IntegerSchema(const int minimum, const int maximum, const std::string& description)
{
    return {{"type", "integer"}, {"minimum", minimum}, {"maximum", maximum}, {"description", description}};
}

std::string ObjectSchema(Json properties, const std::vector<std::string>& required)
{
    return Json{{"type", "object"}, {"properties", std::move(properties)}, {"required", required}, {"additionalProperties", false}}.dump();
}

// For the activity line only: short, one line, valid UTF-8.
std::string Shown(const std::string& value)
{
    std::string line = utf8::Sanitize(value);
    std::replace(line.begin(), line.end(), '\n', ' ');
    std::replace(line.begin(), line.end(), '\r', ' ');
    return line.size() > DescribedValueBytes ? utf8::Prefix(line, DescribedValueBytes) + "..." : line;
}

std::string Text(const Json& arguments, const char* key)
{
    return arguments.contains(key) && arguments[key].is_string() ? arguments[key].get<std::string>() : std::string{};
}

std::size_t CodePoints(const std::string& text)
{
    return static_cast<std::size_t>(
        std::count_if(text.begin(), text.end(), [](const unsigned char byte) { return (byte & 0xC0) != 0x80; }));
}

// The approved roots, named in the file tools' descriptions so the model asks for paths
// that can succeed. Bounded: a long list would cost every request its room.
std::string DescribeRoots(const std::vector<std::filesystem::path>& roots)
{
    std::string listed;
    for (std::size_t index = 0; index < roots.size() && index < 6; ++index)
        listed += (index == 0 ? "" : "; ") + actions::PathToUtf8(roots[index]);
    if (roots.size() > 6)
        listed += "; and " + std::to_string(roots.size() - 6) + " more";
    return listed;
}

bool CheckValue(const Json& schema, const Json& value, const std::string& where, std::string& error)
{
    const std::string type = schema.value("type", "");
    if (schema.contains("enum") && schema["enum"].is_array() &&
        std::find(schema["enum"].begin(), schema["enum"].end(), value) == schema["enum"].end())
    {
        error = where + " is not one of the allowed values.";
        return false;
    }
    if (type == "object")
    {
        if (!value.is_object())
        {
            error = where + " must be an object.";
            return false;
        }
        const Json properties = schema.value("properties", Json::object());
        for (const auto& item : value.items())
        {
            if (!properties.contains(item.key()))
            {
                error = "Unknown argument \"" + Shown(item.key()) + "\".";
                return false;
            }
            if (!CheckValue(properties[item.key()], item.value(), "\"" + item.key() + "\"", error))
                return false;
        }
        for (const auto& required : schema.value("required", Json::array()))
        {
            if (!required.is_string() || !value.contains(required.get<std::string>()))
            {
                error = "Missing required argument " + required.dump() + ".";
                return false;
            }
        }
        return true;
    }
    if (type == "string")
    {
        if (!value.is_string())
        {
            error = where + " must be a string.";
            return false;
        }
        const auto& text = value.get_ref<const std::string&>();
        if (text.find('\0') != std::string::npos || !utf8::IsValid(text))
        {
            error = where + " is not valid text.";
            return false;
        }
        const std::size_t length = CodePoints(text);
        if (length < schema.value("minLength", std::size_t{0}) || length > schema.value("maxLength", MaximumToolArgumentBytes))
        {
            error = where + " is outside its allowed length.";
            return false;
        }
        return true;
    }
    if (type == "integer")
    {
        if (!value.is_number_integer())
        {
            error = where + " must be an integer.";
            return false;
        }
        const auto number = value.get<long long>();
        if ((schema.contains("minimum") && number < schema["minimum"].get<long long>()) ||
            (schema.contains("maximum") && number > schema["maximum"].get<long long>()))
        {
            error = where + " is outside its allowed range.";
            return false;
        }
        return true;
    }
    if (type == "boolean")
    {
        if (!value.is_boolean())
        {
            error = where + " must be true or false.";
            return false;
        }
        return true;
    }
    // Numbers and arrays come from MCP servers' schemas, rewritten into this subset with
    // explicit bounds before any of them is registered.
    if (type == "number")
    {
        if (!value.is_number())
        {
            error = where + " must be a number.";
            return false;
        }
        const auto number = value.get<double>();
        if ((schema.contains("minimum") && number < schema["minimum"].get<double>()) ||
            (schema.contains("maximum") && number > schema["maximum"].get<double>()))
        {
            error = where + " is outside its allowed range.";
            return false;
        }
        return true;
    }
    if (type == "array")
    {
        if (!value.is_array() || !schema.contains("items") || !schema.contains("maxItems"))
        {
            error = where + " must be a list.";
            return false;
        }
        if (value.size() < schema.value("minItems", std::size_t{0}) || value.size() > schema["maxItems"].get<std::size_t>())
        {
            error = where + " has too few or too many items.";
            return false;
        }
        for (const auto& item : value)
        {
            if (!CheckValue(schema["items"], item, where + " item", error))
                return false;
        }
        return true;
    }
    // A schema keyword this validator does not know is a schema it cannot vouch for.
    error = where + " has an unsupported schema type.";
    return false;
}

ChatTool WebSearchTool(const ToolExecutors& executors)
{
    ChatTool tool;
    tool.definition = {"web_search",
        "Search the web through the owner's approved read-only search provider. Use it for current events, recent releases, "
        "prices, or any fact you are not sure of. Returns page excerpts with their source URLs.",
        ObjectSchema({{"query", StringSchema(1, 256, "What to search for, as a short search-engine query.")}}, {"query"})};
    tool.parallelSafe = true;
    tool.describe = [](const Json& arguments) { return "Searching the web for \"" + Shown(Text(arguments, "query")) + "\""; };
    tool.execute = [search = executors.webSearch](const Json& arguments, const ToolCallContext& context)
    { return search(Text(arguments, "query"), context); };
    return tool;
}

ChatTool SearchMemoryTool(const ToolExecutors& executors)
{
    ChatTool tool;
    tool.definition = {"search_memory",
        "Search your saved long-term memories: facts about the person you are talking with and findings you kept.",
        ObjectSchema({{"query", StringSchema(1, 256, "What to look for.")}}, {"query"})};
    tool.parallelSafe = true;
    tool.describe = [](const Json& arguments) { return "Searching memories for \"" + Shown(Text(arguments, "query")) + "\""; };
    tool.execute = [search = executors.searchMemory](const Json& arguments, const ToolCallContext& context)
    { return search(Text(arguments, "query"), context); };
    return tool;
}

ChatTool RememberTool(const ToolExecutors& executors)
{
    ChatTool tool;
    tool.definition = {"remember",
        "Keep one lasting fact in your long-term memory. This is your decision: use it when something will still matter in a "
        "later conversation, and leave passing remarks alone. When the person asks you to remember something, always call it. Write one plain sentence. A fact about the person you are talking "
        "with begins \"The user\"; a lasting opinion or preference of your own begins with your own name.",
        ObjectSchema({{"about", StringSchema(4, 6, "\"person\" for a fact about them, \"self\" for one about you.")},
                         {"fact", StringSchema(8, 300, "The fact, as one sentence.")}},
            {"about", "fact"})};
    tool.effect = ToolEffect::Effect;
    tool.oncePerTurn = true;
    tool.describe = [](const Json& arguments) { return "Remembering: " + Shown(Text(arguments, "fact")); };
    tool.execute = [remember = executors.remember](const Json& arguments, const ToolCallContext& context)
    { return remember(Text(arguments, "about"), Text(arguments, "fact"), context); };
    return tool;
}

ChatTool RecallHistoryTool(const ToolExecutors& executors)
{
    ChatTool tool;
    tool.definition = {"recall_history", "Search the archive of earlier conversations with this person for what was actually said.",
        ObjectSchema({{"topic", StringSchema(0, 200, "The subject to find. May be empty when 'when' names the time.")},
                         {"when", StringSchema(0, 64, "Optional time in plain words, such as 'yesterday' or 'last week'.")},
                         {"earliest", {{"type", "boolean"}, {"description", "True to find when the topic first came up."}}}},
            {"topic"})};
    tool.parallelSafe = true;
    tool.describe = [](const Json& arguments)
    {
        const std::string topic = Text(arguments, "topic");
        const std::string when = Text(arguments, "when");
        return "Searching past conversations" + (topic.empty() ? std::string{} : " for \"" + Shown(topic) + "\"") +
               (when.empty() ? std::string{} : " (" + Shown(when) + ")");
    };
    tool.execute = [recall = executors.recallHistory](const Json& arguments, const ToolCallContext& context)
    {
        const bool earliest = arguments.contains("earliest") && arguments["earliest"].get<bool>();
        return recall(Text(arguments, "topic"), Text(arguments, "when"), earliest, context);
    };
    return tool;
}

ChatTool SearchDocumentsTool(const ToolExecutors& executors)
{
    ChatTool tool;
    tool.definition = {"search_documents",
        "Search the documents the user attached and kept (PDF, Word, text, code) for the passages that answer a question.",
        ObjectSchema({{"query", StringSchema(1, 256, "What to look for.")}}, {"query"})};
    tool.parallelSafe = true;
    tool.describe = [](const Json& arguments) { return "Searching your documents for \"" + Shown(Text(arguments, "query")) + "\""; };
    tool.execute = [search = executors.searchDocuments](const Json& arguments, const ToolCallContext& context)
    { return search(Text(arguments, "query"), context); };
    return tool;
}

std::string NamedInFolders(const std::string& path)
{
    const std::filesystem::path place = actions::Utf8ToPath(path);
    return Shown(place.has_filename() ? actions::PathToUtf8(place.filename()) : actions::PathToUtf8(place));
}

// A model that miscopies a long path was told only that it is outside every approved root,
// and concluded it had no file access at all. Naming the folders again lets its next call
// use one exactly.
ToolExecution WithRoots(ToolExecution outcome, const std::string& roots)
{
    if (!outcome.succeeded && outcome.error.find("outside every approved root") != std::string::npos)
        outcome.error += " The approved folders are: " + roots + ". If the person named a path inside one of them, use it "
                         "exactly as they wrote it and try again.";
    return outcome;
}

ChatTool ReadFileTool(const ToolExecutors& executors, const std::string& roots, const std::size_t resultBytes)
{
    ChatTool tool;
    tool.definition = {"read_file",
        "Read a text file. Only files inside these approved folders can be read: " + roots +
            ". A long file comes a part at a time and says how to read on. If you only know a file's name, use find_files first.",
        ObjectSchema({{"path", StringSchema(1, 2048, "The absolute path, or just the file's name.")},
                         {"start_line", IntegerSchema(1, 10000000, "Optional: the line to start from, to read on in a long file.")}},
            {"path"})};
    // Policy may ask the person before a read; prompts never overlap.
    tool.parallelSafe = false;
    tool.describe = [](const Json& arguments) { return "Reading " + NamedInFolders(Text(arguments, "path")); };
    // The loop adds its untrusted-data heading to every result; the page leaves room for it.
    const std::size_t page = resultBytes > 1000 ? resultBytes - 200 : resultBytes;
    tool.execute = [read = executors.readFile, roots, page](const Json& arguments, const ToolCallContext& context)
    {
        ToolExecution outcome = WithRoots(read(Text(arguments, "path"), context), roots);
        if (!outcome.succeeded)
            return outcome;
        const std::size_t first = arguments.contains("start_line") ? arguments["start_line"].get<std::size_t>() : 1;
        return TextPage(outcome.content, first, page);
    };
    return tool;
}

ChatTool ListDirectoryTool(const ToolExecutors& executors, const std::string& roots)
{
    ChatTool tool;
    tool.definition = {"list_dir",
        "List the files and folders in a folder. Only these approved folders and what is inside them can be listed: " + roots + ".",
        ObjectSchema({{"path", StringSchema(1, 2048, "The absolute path.")}}, {"path"})};
    tool.parallelSafe = false;
    tool.describe = [](const Json& arguments) { return "Listing " + NamedInFolders(Text(arguments, "path")); };
    tool.execute = [list = executors.listDirectory, roots](const Json& arguments, const ToolCallContext& context)
    { return WithRoots(list(Text(arguments, "path"), context), roots); };
    return tool;
}

ChatTool FindFilesTool(const ToolExecutors& executors, const std::string& roots)
{
    ChatTool tool;
    tool.definition = {"find_files",
        "Find files by name anywhere inside the approved folders, newest first. Use it when you do not know exactly where a file is.",
        ObjectSchema({{"name", StringSchema(1, 200, "Part of the file's name, or a pattern such as *.pdf.")},
                         {"folder", StringSchema(0, 2048, "Optional: the absolute path of the folder to look in.")}},
            {"name"})};
    tool.parallelSafe = false;
    tool.describe = [](const Json& arguments) { return "Looking for files named \"" + Shown(Text(arguments, "name")) + "\""; };
    tool.execute = [find = executors.findFiles, roots](const Json& arguments, const ToolCallContext& context)
    { return WithRoots(find(Text(arguments, "name"), Text(arguments, "folder"), context), roots); };
    return tool;
}

ChatTool SearchFilesTool(const ToolExecutors& executors, const std::string& roots)
{
    ChatTool tool;
    tool.definition = {"search_files",
        "Search inside the text files in the approved folders for a word or phrase. Returns the matching lines with their file and "
        "line number.",
        ObjectSchema({{"text", StringSchema(2, 200, "The exact word or phrase to look for; capitals do not matter.")},
                         {"folder", StringSchema(0, 2048, "Optional: the absolute path of the folder to look in.")}},
            {"text"})};
    tool.parallelSafe = false;
    tool.describe = [](const Json& arguments) { return "Searching files for \"" + Shown(Text(arguments, "text")) + "\""; };
    tool.execute = [search = executors.searchFiles, roots](const Json& arguments, const ToolCallContext& context)
    { return WithRoots(search(Text(arguments, "text"), Text(arguments, "folder"), context), roots); };
    return tool;
}

ChatTool CreateFileTool(const ToolExecutors& executors, const std::string& roots)
{
    ChatTool tool;
    tool.definition = {"create_file",
        "Save a new text file when the person asks for something to be written down, saved or made into a file. The person is asked to "
        "approve it. It never replaces a file that exists. Approved folders: " +
            roots + ".",
        ObjectSchema({{"path", StringSchema(1, 2048, "The new file's absolute path, or just its name, such as shopping.md.")},
                         {"content", StringSchema(1, MaximumCreatedFileCharacters, "The whole text of the file.")}},
            {"path", "content"})};
    tool.effect = ToolEffect::Effect;
    tool.oncePerTurn = true;
    tool.maxArgumentBytes = MaximumCreatedFileCharacters * 2;
    tool.describe = [](const Json& arguments) { return "Creating " + NamedInFolders(Text(arguments, "path")); };
    tool.execute = [create = executors.createFile, roots](const Json& arguments, const ToolCallContext& context)
    { return WithRoots(create(Text(arguments, "path"), Text(arguments, "content"), context), roots); };
    return tool;
}

ChatTool ListRemindersTool(const ToolExecutors& executors)
{
    ChatTool tool;
    tool.definition = {"list_reminders", "List the reminders and timers that are waiting, with when each is due.", ObjectSchema(Json::object(), {})};
    tool.parallelSafe = true;
    tool.describe = [](const Json&) { return std::string("Checking the reminders"); };
    tool.execute = [list = executors.listReminders](const Json&, const ToolCallContext& context) { return list(context); };
    return tool;
}

ChatTool CancelReminderTool(const ToolExecutors& executors)
{
    ChatTool tool;
    tool.definition = {"cancel_reminder",
        "Cancel one waiting reminder or timer when the person asks. Call list_reminders first to learn its number. When one fits what "
        "they said, cancel it without asking again; ask only when several could be meant.",
        ObjectSchema({{"number", IntegerSchema(1, 1000, "The reminder's number in list_reminders.")}}, {"number"})};
    tool.effect = ToolEffect::Effect;
    tool.oncePerTurn = true;
    tool.describe = [](const Json& arguments) { return "Cancelling reminder " + std::to_string(arguments["number"].get<int>()); };
    tool.execute = [cancel = executors.cancelReminder](const Json& arguments, const ToolCallContext& context)
    { return cancel(arguments["number"].get<int>(), context); };
    return tool;
}

ChatTool ReminderTool(const ToolExecutors& executors)
{
    ChatTool tool;
    tool.definition = {"set_reminder", "Set a reminder or timer that is announced when it is due.",
        ObjectSchema({{"text", StringSchema(1, 200, "What to remind about, for example 'stretch'.")},
                         {"when", StringSchema(1, 64, "When, in plain words: 'in 10 minutes', 'at 3pm', 'tomorrow at 9am'.")}},
            {"text", "when"})};
    tool.effect = ToolEffect::Effect;
    tool.oncePerTurn = true;
    tool.describe = [](const Json& arguments)
    { return "Setting a reminder: " + Shown(Text(arguments, "text")) + " (" + Shown(Text(arguments, "when")) + ")"; };
    tool.execute = [set = executors.setReminder](const Json& arguments, const ToolCallContext& context)
    { return set(Text(arguments, "text"), Text(arguments, "when"), context); };
    return tool;
}

ChatTool CalculatorTool()
{
    ChatTool tool;
    tool.definition = {"calculator",
        "Evaluate arithmetic exactly instead of estimating it: + - * / ** and parentheses on decimal numbers, with optional units "
        "s, min, h, mm, cm, m, km, g, kg. It checks only the arithmetic you give it.",
        ObjectSchema({{"expression", StringSchema(1, 512, "For example '(12.5 * 4) ** 2 / 3' or '2 h + 30 min'.")},
                         {"unit", StringSchema(0, 8, "Optional unit for the result, such as 'min'.")}},
            {"expression"})};
    tool.parallelSafe = true;
    tool.describe = [](const Json& arguments) { return "Calculating " + Shown(Text(arguments, "expression")); };
    tool.execute = [](const Json& arguments, const ToolCallContext& context)
    {
        Json input = {{"expression", Text(arguments, "expression")}};
        if (const std::string unit = Text(arguments, "unit"); !unit.empty())
            input["unit"] = unit;
        // The same native verifier that grounds arithmetic in ordinary replies.
        const auto result = evaluation::VerifyCalculation(input.dump(), context.stopToken);
        if (!result.succeeded)
            return ToolExecution::Fail("The calculator refused: " + result.refusal);
        return ToolExecution::Ok(Json{{"expression", result.expression}, {"value", result.value}, {"unit", result.unit}}.dump());
    };
    return tool;
}

ChatTool ImageTool(const ToolExecutors& executors)
{
    ChatTool tool;
    tool.definition = {"generate_image",
        "Generate a picture with the local image model and show it on the Canvas tab. Use it only when a picture was asked for.",
        ObjectSchema({{"prompt", StringSchema(1, 600, "A description of the picture.")}}, {"prompt"})};
    tool.effect = ToolEffect::Effect;
    tool.describe = [](const Json& arguments) { return "Generating a picture of " + Shown(Text(arguments, "prompt")); };
    tool.execute = [generate = executors.generateImage](const Json& arguments, const ToolCallContext& context)
    { return generate(Text(arguments, "prompt"), context); };
    return tool;
}

ChatTool DelegateTaskTool(const ToolExecutors& executors, const DelegationMode mode)
{
    ChatTool tool;
    const std::string when =
        mode == DelegationMode::OnRequest
            ? "The person asked you to use your agents. "
            : "Use it only when the request benefits from separate investigation, several independent outputs or an independent check, "
              "such as diagnosing a fault and verifying its cause. Never use it for conversation, opinions, or anything you can answer "
              "directly or with one search, memory lookup, file read or calculation; use those tools instead. ";
    tool.definition = {"delegate_task",
        "Hand one bounded investigation to your Agent Studio workers, who work in the background while you keep talking: two workers "
        "investigate separately and an independent reviewer checks their evidence before you see it. " +
            when +
            "The workers can only read inside approved folders and cannot change anything. It returns at once with a task id: "
            "nothing has been checked yet, so say briefly what you handed off and do not wait or poll. You will report what they found "
            "when they finish.",
        ObjectSchema({{"objective", StringSchema(1, MaximumDelegatedObjectiveCharacters,
                                        "The task for the workers, self-contained: what to find out or check and what would count as an "
                                        "answer. They do not see this conversation.")},
                         {"reason", StringSchema(1, MaximumDelegationReasonCharacters,
                                        "Why this needs separate investigation instead of a direct answer.")}},
            {"objective", "reason"})};
    tool.effect = ToolEffect::Effect;
    tool.describe = [](const Json& arguments) { return "Handing to the agents: " + Shown(Text(arguments, "objective")); };
    tool.execute = [delegate = executors.delegateTask](const Json& arguments, const ToolCallContext& context)
    {
        DelegationSubmission submission;
        submission.objective = Text(arguments, "objective");
        submission.reason = Text(arguments, "reason");
        return delegate(submission, context);
    };
    return tool;
}

ChatTool TaskStatusTool(const ToolExecutors& executors)
{
    ChatTool tool;
    tool.definition = {"task_status",
        "Check how a task you delegated to your agents is going: its state, which worker is active or waiting, elapsed time and the "
        "next handoff.",
        ObjectSchema({{"task_id", StringSchema(0, 64, "The task id delegate_task returned; empty for the most recent task.")}}, {})};
    tool.parallelSafe = true;
    tool.describe = [](const Json&) { return std::string("Checking on the delegated task"); };
    tool.execute = [status = executors.taskStatus](const Json& arguments, const ToolCallContext& context)
    { return status(Text(arguments, "task_id"), context); };
    return tool;
}

ChatTool CancelTaskTool(const ToolExecutors& executors)
{
    ChatTool tool;
    tool.definition = {"cancel_task",
        "Cancel a task you delegated to your agents, when the person asks you to stop it. Only the task with this id is cancelled.",
        ObjectSchema({{"task_id", StringSchema(1, 64, "The task id delegate_task returned.")}}, {"task_id"})};
    tool.effect = ToolEffect::Effect;
    tool.describe = [](const Json& arguments) { return "Cancelling delegated task " + Shown(Text(arguments, "task_id")); };
    tool.execute = [cancel = executors.cancelTask](const Json& arguments, const ToolCallContext& context)
    { return cancel(Text(arguments, "task_id"), context); };
    return tool;
}
}

bool ToolCallContext::Admitted() const
{
    if (stopToken.stop_requested())
        return false;
    try
    {
        return !admission || admission();
    }
    catch (...)
    {
        return false;
    }
}

ToolExecution ToolExecution::Ok(std::string content)
{
    ToolExecution execution;
    execution.succeeded = true;
    execution.content = std::move(content);
    return execution;
}

ToolExecution ToolExecution::Fail(std::string error)
{
    ToolExecution execution;
    execution.error = std::move(error);
    return execution;
}

ToolRegistry ToolRegistry::Project(const ToolPermissions& permissions, const ToolExecutors& executors)
{
    ToolRegistry registry;
    if (!permissions.privateAudience || !permissions.conversationReply)
        return registry;
    // Automatic lookup off still honours an explicit "search the web for", as the
    // deterministic lookup does; it never lets the model decide to search on its own.
    if (permissions.internetEnabled && (permissions.automaticLookup || permissions.explicitSearchRequest) && executors.webSearch)
        registry.Add(WebSearchTool(executors));
    if (permissions.memoryEnabled && executors.searchMemory)
        registry.Add(SearchMemoryTool(executors));
    if (permissions.memoryEnabled && executors.remember)
        registry.Add(RememberTool(executors));
    if (permissions.archiveEnabled && executors.recallHistory)
        registry.Add(RecallHistoryTool(executors));
    if (permissions.documentsAvailable && executors.searchDocuments)
        registry.Add(SearchDocumentsTool(executors));
    if (!permissions.approvedRoots.empty())
    {
        const std::string roots = DescribeRoots(permissions.approvedRoots);
        if (executors.readFile)
            registry.Add(ReadFileTool(executors, roots, permissions.resultBytes));
        if (executors.listDirectory)
            registry.Add(ListDirectoryTool(executors, roots));
        if (executors.findFiles)
            registry.Add(FindFilesTool(executors, roots));
        if (executors.searchFiles)
            registry.Add(SearchFilesTool(executors, roots));
        if (permissions.fileWritesAvailable && executors.createFile)
            registry.Add(CreateFileTool(executors, roots));
    }
    if (permissions.remindersAvailable && executors.setReminder)
        registry.Add(ReminderTool(executors));
    if (permissions.remindersPending && executors.listReminders)
        registry.Add(ListRemindersTool(executors));
    if (permissions.remindersPending && executors.cancelReminder)
        registry.Add(CancelReminderTool(executors));
    registry.Add(CalculatorTool());
    if (permissions.imageGenerationEnabled && executors.generateImage)
        registry.Add(ImageTool(executors));
    AddSandboxTools(registry, permissions.sandbox, executors.sandbox);
    if (OffersDelegation(permissions.delegationMode, permissions.delegationCue) && executors.delegateTask)
        registry.Add(DelegateTaskTool(executors, permissions.delegationMode));
    if (permissions.delegatedTaskKnown)
    {
        if (executors.taskStatus)
            registry.Add(TaskStatusTool(executors));
        if (executors.cancelTask)
            registry.Add(CancelTaskTool(executors));
    }
    return registry;
}

bool ToolRegistry::Empty() const
{
    return tools.empty();
}

const ChatTool* ToolRegistry::Find(const std::string& name) const
{
    const auto found = std::find_if(tools.begin(), tools.end(), [&name](const ChatTool& tool) { return tool.definition.name == name; });
    return found == tools.end() ? nullptr : &*found;
}

std::vector<llm::ToolDefinition> ToolRegistry::Definitions() const
{
    std::vector<llm::ToolDefinition> definitions;
    definitions.reserve(tools.size());
    for (const auto& tool : tools)
        definitions.push_back(tool.definition);
    return definitions;
}

const std::vector<ChatTool>& ToolRegistry::Tools() const
{
    return tools;
}

void ToolRegistry::Add(ChatTool tool)
{
    tools.push_back(std::move(tool));
}

std::string RepairToolArguments(const std::string& schemaJson, const std::string& arguments)
{
    const Json schema = Json::parse(schemaJson, nullptr, false);
    Json parsed = Json::parse(arguments, nullptr, false);
    if (!parsed.is_object() || !schema.is_object() || !schema.contains("properties") || !schema["properties"].is_object())
        return arguments;
    const Json& properties = schema["properties"];
    const auto required = [&schema](const std::string& key)
    {
        return schema.contains("required") && schema["required"].is_array() &&
               std::find(schema["required"].begin(), schema["required"].end(), Json(key)) != schema["required"].end();
    };
    bool changed = false;
    Json repaired = Json::object();
    for (const auto& [key, value] : parsed.items())
    {
        const std::string type = properties.contains(key) ? properties[key].value("type", "") : std::string{};
        if (value.is_null() && !type.empty() && !required(key))
        {
            changed = true;
            continue;
        }
        if (value.is_string() && (type == "integer" || type == "number" || type == "boolean"))
        {
            // Read as JSON, so only a whole, exact literal counts: "5" and "true", not "5 of them".
            const Json literal = Json::parse(value.get<std::string>(), nullptr, false);
            if ((type == "boolean" && literal.is_boolean()) || (type == "integer" && literal.is_number_integer()) ||
                (type == "number" && literal.is_number()))
            {
                repaired[key] = literal;
                changed = true;
                continue;
            }
        }
        if (type == "string" && (value.is_number() || value.is_boolean()))
        {
            repaired[key] = value.dump();
            changed = true;
            continue;
        }
        repaired[key] = value;
    }
    // A repeated key is lost by parsing, so text that needed no repair is passed on as written
    // and the strict check still sees it.
    return changed ? repaired.dump(-1, ' ', false, Json::error_handler_t::replace) : arguments;
}

bool ValidateToolArguments(
    const std::string& schemaJson, const std::string& arguments, Json& outArguments, std::string& outError, const std::size_t maximumBytes)
{
    outArguments = Json::object();
    outError.clear();
    const Json schema = Json::parse(schemaJson, nullptr, false);
    if (!schema.is_object())
    {
        outError = "The tool's own schema is invalid.";
        return false;
    }
    const std::string text = arguments.find_first_not_of(" \t\r\n") == std::string::npos ? std::string("{}") : arguments;
    if (text.size() > maximumBytes || text.find('\0') != std::string::npos || !utf8::IsValid(text))
    {
        outError = "The arguments are too long or not valid text.";
        return false;
    }
    try
    {
        // One key set per open object, so a repeated key is caught where it repeats.
        std::vector<std::set<std::string>> keys;
        outArguments = Json::parse(text,
            [&keys](const int depth, const Json::parse_event_t event, Json& parsed)
            {
                if (depth > MaximumArgumentDepth)
                    throw std::runtime_error("The arguments are nested too deeply.");
                if (event == Json::parse_event_t::object_start)
                    keys.emplace_back();
                else if (event == Json::parse_event_t::object_end && !keys.empty())
                    keys.pop_back();
                else if (event == Json::parse_event_t::key && (keys.empty() || !keys.back().insert(parsed.get<std::string>()).second))
                    throw std::runtime_error("The arguments repeat a key.");
                return true;
            });
    }
    catch (const std::runtime_error& error)
    {
        outError = error.what();
        outArguments = Json::object();
        return false;
    }
    catch (const Json::exception&)
    {
        outError = "The arguments are not valid JSON.";
        outArguments = Json::object();
        return false;
    }
    if (!CheckValue(schema, outArguments, "The arguments", outError))
    {
        outArguments = Json::object();
        return false;
    }
    return true;
}

} // namespace revia::agents
