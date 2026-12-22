#include "Agents/fileTools.h"

#include "Core/utf8.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <string_view>
#include <system_error>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

namespace revia::agents
{

namespace
{
std::string Lower(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(), [](const unsigned char character)
    { return static_cast<char>(std::tolower(character)); });
    return value;
}

// Folders that hold tools' own files, never the person's: walking them spends the whole
// budget on names nobody asked about.
bool IsMachineFolder(const std::string& name)
{
    static constexpr std::array<std::string_view, 9> Skipped = {
        ".git", ".svn", "node_modules", "__pycache__", ".venv", ".vs", ".idea", "$recycle.bin", "system volume information"};
    return std::find(Skipped.begin(), Skipped.end(), Lower(name)) != Skipped.end();
}

// A file kept only in the cloud (OneDrive and the like) downloads the moment it is opened.
// Searching a folder must not pull the whole of it onto the disk.
bool OnlyInTheCloud([[maybe_unused]] const std::filesystem::path& path)
{
#ifdef _WIN32
    constexpr DWORD RecallOnOpen = 0x00040000;
    constexpr DWORD RecallOnRead = 0x00400000;
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES &&
           (attributes & (RecallOnOpen | RecallOnRead | FILE_ATTRIBUTE_OFFLINE)) != 0;
#else
    return false;
#endif
}

bool WildcardMatches(const std::string_view name, const std::string_view pattern)
{
    std::size_t at = 0;
    std::size_t wanted = 0;
    std::size_t star = std::string_view::npos;
    std::size_t resume = 0;
    while (at < name.size())
    {
        if (wanted < pattern.size() && (pattern[wanted] == '?' || pattern[wanted] == name[at]))
        {
            ++at;
            ++wanted;
        }
        else if (wanted < pattern.size() && pattern[wanted] == '*')
        {
            star = wanted++;
            resume = at;
        }
        else if (star != std::string_view::npos)
        {
            wanted = star + 1;
            at = ++resume;
        }
        else
        {
            return false;
        }
    }
    while (wanted < pattern.size() && pattern[wanted] == '*')
        ++wanted;
    return wanted == pattern.size();
}

std::string Size(const std::uintmax_t bytes)
{
    if (bytes < 1024)
        return std::to_string(bytes) + " bytes";
    if (bytes < 1024U * 1024U)
        return std::to_string(bytes / 1024) + " KB";
    return std::to_string(bytes / (1024U * 1024U)) + " MB";
}

std::string Trimmed(const std::string_view text)
{
    const std::size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos)
        return {};
    return std::string(text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1));
}

// The words of `text` with their endings taken off, so "grocery list" also finds
// "Groceries". Only used when the exact words found nothing.
std::vector<std::string> Stems(const std::string& text)
{
    std::vector<std::string> stems;
    std::string word;
    const auto finish = [&]()
    {
        if (word.size() >= 6)
            word.resize(word.size() - 2);
        else if (word.size() >= 4 && word.back() == 's')
            word.pop_back();
        if (word.size() >= 3)
            stems.push_back(word);
        word.clear();
    };
    for (const char character : Lower(text))
    {
        if (std::isalnum(static_cast<unsigned char>(character)) || static_cast<unsigned char>(character) >= 0x80)
            word += character;
        else
            finish();
    }
    finish();
    return stems;
}

// A path as text to compare: lower case, with one kind of separator.
std::string PathText(const std::filesystem::path& path)
{
    std::string text = Lower(actions::PathToUtf8(path));
    std::replace(text.begin(), text.end(), '\\', '/');
    return text;
}

// How many of `stems` appear in `lowered`.
std::size_t Hits(const std::string& lowered, const std::vector<std::string>& stems)
{
    return static_cast<std::size_t>(std::count_if(stems.begin(), stems.end(), [&lowered](const std::string& stem) { return lowered.find(stem) != std::string::npos; }));
}
}

bool FileNameMatches(const std::string& name, const std::string& pattern)
{
    const std::string lowered = Lower(name);
    const std::string wanted = Lower(Trimmed(pattern));
    if (wanted.empty())
        return false;
    if (wanted.find_first_of("*?") != std::string::npos)
        return WildcardMatches(lowered, wanted);
    std::istringstream words(wanted);
    std::string word;
    while (words >> word)
    {
        if (lowered.find(word) == std::string::npos)
            return false;
    }
    return true;
}

ToolExecution TextPage(const std::string& content, const std::size_t firstLine, const std::size_t maximumBytes)
{
    const std::size_t first = std::max<std::size_t>(firstLine, 1);
    if (first == 1 && content.size() <= maximumBytes)
        return ToolExecution::Ok(content);
    const std::size_t total = static_cast<std::size_t>(std::count(content.begin(), content.end(), '\n')) +
                              (content.empty() || content.back() == '\n' ? 0 : 1);
    if (first > total)
        return ToolExecution::Fail("The file has " + std::to_string(total) + " lines, so there is no line " + std::to_string(first) + ".");

    std::size_t begin = 0;
    for (std::size_t line = 1; line < first; ++line)
        begin = content.find('\n', begin) + 1;
    // Room for the closing note, which is what tells the model that it has not seen everything.
    constexpr std::size_t NoteBytes = 120;
    const std::size_t room = maximumBytes > NoteBytes * 2 ? maximumBytes - NoteBytes : maximumBytes;
    std::size_t end = begin;
    std::size_t last = first - 1;
    while (end < content.size())
    {
        const std::size_t newline = content.find('\n', end);
        const std::size_t next = newline == std::string::npos ? content.size() : newline + 1;
        if (next - begin > room)
            break;
        end = next;
        ++last;
    }
    if (last < first)
    {
        // One line longer than the page. Its start is worth more than nothing.
        return ToolExecution::Ok(utf8::Prefix(content.substr(begin, room), room) + "\n[Line " + std::to_string(first) + " of " +
                                 std::to_string(total) + " is too long to show whole.]");
    }
    std::string page = content.substr(begin, end - begin);
    if (last < total)
    {
        page += "[Lines " + std::to_string(first) + "-" + std::to_string(last) + " of " + std::to_string(total) +
                ". To read on, call read_file again with start_line " + std::to_string(last + 1) + ".]";
    }
    else
    {
        page += "[Lines " + std::to_string(first) + "-" + std::to_string(last) + " of " + std::to_string(total) + ": the end of the file.]";
    }
    return ToolExecution::Ok(std::move(page));
}

actions::ActionRequest NewTextFileRequest(
    const std::string& path, const std::string& content, const std::vector<std::filesystem::path>& roots, std::string& error)
{
    error.clear();
    actions::ActionRequest request;
    const std::string authored = Trimmed(path);
    std::filesystem::path place = actions::Utf8ToPath(authored);
    if (authored.empty() || !place.has_filename())
    {
        error = "Give the new file a name, such as notes.md.";
        return request;
    }
    // Text a person reads. Anything Windows would run, or a program would load as its own
    // settings, is not a note and has no place here.
    static constexpr std::array<std::string_view, 7> Kinds = {".txt", ".md", ".csv", ".json", ".yaml", ".yml", ".log"};
    if (std::find(Kinds.begin(), Kinds.end(), Lower(actions::PathToUtf8(place.extension()))) == Kinds.end())
    {
        error = "Only text files can be made this way: .txt, .md, .csv, .json, .yaml, .yml or .log.";
        return request;
    }
    if (content.empty())
    {
        error = "The file would be empty. Give its whole text in content.";
        return request;
    }
    if (place.is_relative())
    {
        if (roots.empty())
        {
            error = "There is no approved folder to put it in.";
            return request;
        }
        place = roots.front() / place;
    }
    request.id = actions::NewActionId();
    request.type = actions::ActionType::WriteTextFile;
    request.source = place;
    request.value = content;
    request.expectedDigest = "missing";
    return request;
}

FileSearch::FileSearch(
    ChatActionPort inputPort, std::vector<std::filesystem::path> inputRoots, Prepare inputPrepare, const FileSearchLimits inputLimits)
    : port(std::move(inputPort)), roots(std::move(inputRoots)), prepare(std::move(inputPrepare)), limits(inputLimits)
{
}

bool FileSearch::Allows(const actions::ActionType type, const std::filesystem::path& path, std::filesystem::path& canonical) const
{
    actions::ActionRequest request;
    request.id = actions::NewActionId();
    request.type = type;
    request.source = path;
    request.requestedBy = "conversation_tool";
    if (!port.evaluate || (prepare && !prepare(request)))
        return false;
    const actions::PolicyDecision decision = port.evaluate(request);
    // What needs approval is left out rather than asked about: a search must not become a
    // run of prompts.
    if (decision.verdict != actions::PolicyVerdict::Allowed)
        return false;
    canonical = decision.canonicalSource.empty() ? path : decision.canonicalSource;
    return true;
}

bool FileSearch::Walk(const std::string& folder, const ToolCallContext& context, const std::function<bool(const Entry&)>& visit,
    std::string& note, std::string& error) const
{
    std::vector<std::filesystem::path> starts;
    if (const std::string named = Trimmed(folder); !named.empty())
        starts.push_back(actions::Utf8ToPath(named));
    else
        starts = roots;
    if (starts.empty())
    {
        error = "There is no approved folder to search.";
        return false;
    }

    std::vector<std::filesystem::path> pending;
    for (const auto& start : starts)
    {
        actions::ActionRequest request = ChatFileRequest(actions::ActionType::ListDirectory, actions::PathToUtf8(start));
        if (prepare && !prepare(request))
        {
            error = "The turn's task contract is no longer current.";
            return false;
        }
        const ToolExecution listed = RunChatAction(port, std::move(request), context);
        if (listed.succeeded)
            pending.push_back(start);
        else
            error = listed.error;
    }
    if (pending.empty())
        return false;
    error.clear();

    const auto deadline = std::chrono::steady_clock::now() + limits.budget;
    std::set<std::filesystem::path> visited;
    std::size_t entries = 0;
    while (!pending.empty())
    {
        const std::filesystem::path place = std::move(pending.back());
        pending.pop_back();
        std::filesystem::path canonical;
        if (!Allows(actions::ActionType::ListDirectory, place, canonical) || !visited.insert(canonical).second)
            continue;
        std::error_code failed;
        std::filesystem::directory_iterator iterator(canonical, std::filesystem::directory_options::skip_permission_denied, failed);
        for (const std::filesystem::directory_iterator end; !failed && iterator != end; iterator.increment(failed))
        {
            if (!context.Admitted())
            {
                error = "The turn ended before the search finished.";
                return false;
            }
            if (++entries > limits.maxEntries || std::chrono::steady_clock::now() >= deadline)
            {
                note = "The search stopped early because there are too many files here. Name a folder to narrow it.";
                return true;
            }
            std::error_code ignored;
            const auto status = iterator->symlink_status(ignored);
            if (ignored || std::filesystem::is_symlink(status))
                continue;
            if (std::filesystem::is_directory(status))
            {
                if (!IsMachineFolder(actions::PathToUtf8(iterator->path().filename())))
                    pending.push_back(iterator->path());
                continue;
            }
            if (!std::filesystem::is_regular_file(status))
                continue;
            Entry entry;
            entry.path = iterator->path();
            entry.bytes = iterator->file_size(ignored);
            if (ignored)
                continue;
            entry.modified = iterator->last_write_time(ignored);
            if (!visit(entry))
                return true;
        }
    }
    return true;
}

ToolExecution FileSearch::FindByName(const std::string& name, const std::string& folder, const ToolCallContext& context) const
{
    if (Trimmed(name).empty())
        return ToolExecution::Fail("Say what the file's name contains, or give a pattern such as *.pdf.");
    std::vector<Entry> found;
    // What to show when no name fits: the names that come closest, or else the newest files.
    std::vector<std::pair<std::size_t, Entry>> closest;
    const std::vector<std::string> stems = Stems(name);
    std::string note;
    std::string error;
    const bool walked = Walk(folder, context, [&](const Entry& entry)
    {
        const std::string file = actions::PathToUtf8(entry.path.filename());
        if (FileNameMatches(file, name))
            found.push_back(entry);
        else if (found.empty())
            closest.emplace_back(Hits(PathText(entry.path), stems), entry);
        return true;
    }, note, error);
    if (!walked)
        return ToolExecution::Fail(error);
    std::sort(found.begin(), found.end(), [](const Entry& left, const Entry& right) { return left.modified > right.modified; });
    std::string content;
    if (found.empty() && !closest.empty())
    {
        std::sort(closest.begin(), closest.end(), [](const auto& left, const auto& right)
        { return left.first != right.first ? left.first > right.first : left.second.modified > right.second.modified; });
        const std::size_t best = closest.front().first;
        constexpr std::size_t MaximumNear = 12;
        content = best > 0 ? "No file has exactly that in its name. The closest:\n" : "No file here has a name like that. The newest files here:\n";
        for (std::size_t index = 0; index < closest.size() && index < MaximumNear && closest[index].first == best; ++index)
            content += actions::PathToUtf8(closest[index].second.path) + " (" + Size(closest[index].second.bytes) + ")\n";
        if (!note.empty())
            content += "\n[" + note + "]";
        return ToolExecution::Ok(std::move(content));
    }
    for (std::size_t index = 0; index < found.size() && index < limits.maxResults; ++index)
        content += actions::PathToUtf8(found[index].path) + " (" + Size(found[index].bytes) + ")\n";
    if (found.empty())
        content = "No file here has a name like that.";
    else if (found.size() > limits.maxResults)
        content += "[" + std::to_string(found.size() - limits.maxResults) + " more, older ones, not shown.]\n";
    else
        content += "[" + std::to_string(found.size()) + (found.size() == 1 ? " file" : " files, newest first") + ".]\n";
    if (!note.empty())
        content += "\n[" + note + "]";
    return ToolExecution::Ok(std::move(content));
}

std::string FileSearch::Locate(const std::string& authored, const ToolCallContext& context) const
{
    const std::string path = Trimmed(authored);
    const std::filesystem::path named = actions::Utf8ToPath(path);
    if (path.empty() || named.is_absolute())
        return path;
    std::vector<std::filesystem::path> found;
    std::string note;
    std::string error;
    const std::string tail = "/" + PathText(named.lexically_normal());
    (void)Walk({}, context, [&](const Entry& entry)
    {
        const std::string whole = PathText(entry.path);
        if (whole.size() >= tail.size() && whole.compare(whole.size() - tail.size(), tail.size(), tail) == 0)
            found.push_back(entry.path);
        return found.size() < 2;
    }, note, error);
    // Two files with one name: which was meant is not the host's to choose.
    return found.size() == 1 ? actions::PathToUtf8(found.front()) : path;
}

ToolExecution FileSearch::FindByContent(const std::string& text, const std::string& folder, const ToolCallContext& context) const
{
    const std::string wanted = Lower(Trimmed(text));
    if (wanted.size() < 2)
        return ToolExecution::Fail("Give at least two characters to look for.");
    constexpr std::size_t MaximumLineBytes = 200;
    constexpr std::size_t LinesPerFile = 5;
    std::string content;
    std::size_t shown = 0;
    std::size_t files = 0;
    std::size_t read = 0;
    std::size_t inTheCloud = 0;
    std::string note;
    std::string error;
    // Kept in case no line holds the exact text: files named like it, and lines that hold
    // every word of it in some form.
    const std::vector<std::string> stems = Stems(text);
    constexpr std::size_t MaximumNear = 12;
    std::vector<std::string> closest;
    const bool walked = Walk(folder, context, [&](const Entry& entry)
    {
        std::filesystem::path canonical;
        if (!stems.empty() && closest.size() < MaximumNear && Hits(PathText(entry.path), stems) == stems.size())
            closest.push_back(actions::PathToUtf8(entry.path) + " (its name)");
        if (entry.bytes == 0 || entry.bytes > limits.maxFileBytes || !Allows(actions::ActionType::ReadTextFile, entry.path, canonical))
            return true;
        if (++read > limits.maxFilesRead)
        {
            note = "The search stopped early because there are too many files here. Name a folder to narrow it.";
            return false;
        }
        if (OnlyInTheCloud(canonical))
        {
            ++inTheCloud;
            return true;
        }
        std::ifstream file(canonical, std::ios::binary);
        std::string body;
        body.resize(static_cast<std::size_t>(entry.bytes));
        file.read(body.data(), static_cast<std::streamsize>(body.size()));
        body.resize(static_cast<std::size_t>(std::max<std::streamsize>(file.gcount(), 0)));
        // A NUL byte near the start means it is not text, whatever its name says.
        if (body.substr(0, 4096).find('\0') != std::string::npos)
            return true;
        const std::string lowered = Lower(body);
        std::size_t at = lowered.find(wanted);
        if (at == std::string::npos)
        {
            if (stems.empty() || closest.size() >= MaximumNear || Hits(lowered, stems) != stems.size())
                return true;
            std::istringstream lines(body);
            std::string one;
            for (std::size_t number = 1; closest.size() < MaximumNear && std::getline(lines, one); ++number)
            {
                if (Hits(Lower(one), stems) == stems.size())
                    closest.push_back(actions::PathToUtf8(entry.path) + ":" + std::to_string(number) + ": " +
                                   utf8::Prefix(utf8::Sanitize(Trimmed(one)), MaximumLineBytes));
            }
            return true;
        }
        ++files;
        std::size_t line = 1;
        std::size_t counted = 0;
        for (std::size_t matches = 0; at != std::string::npos && matches < LinesPerFile && shown < limits.maxResults; ++matches)
        {
            line += static_cast<std::size_t>(std::count(body.begin() + static_cast<std::ptrdiff_t>(counted),
                body.begin() + static_cast<std::ptrdiff_t>(at), '\n'));
            counted = at;
            const std::size_t before = body.rfind('\n', at);
            const std::size_t begin = before == std::string::npos ? 0 : before + 1;
            const std::size_t end = std::min(body.find('\n', at), body.size());
            const std::string whole = Trimmed(std::string_view(body).substr(begin, end - begin));
            content += actions::PathToUtf8(entry.path) + ":" + std::to_string(line) + ": " +
                       utf8::Prefix(utf8::Sanitize(whole), MaximumLineBytes) + "\n";
            ++shown;
            at = end >= body.size() ? std::string::npos : lowered.find(wanted, end);
        }
        return shown < limits.maxResults;
    }, note, error);
    if (!walked)
        return ToolExecution::Fail(error);
    if (content.empty() && !closest.empty())
    {
        content = "Nothing holds exactly that. The closest:\n";
        for (const auto& line : closest)
            content += line + "\n";
    }
    else if (content.empty())
        content = "No text file here contains that. Try one shorter word, or find_files to see what files there are. Only plain text is "
                  "searched, not PDF or Word files.";
    else
        content += "[" + std::to_string(shown) + (shown == 1 ? " line in " : " lines in ") + std::to_string(files) +
                   (files == 1 ? " file" : " files") + (shown >= limits.maxResults ? "; there may be more" : "") + ".]\n";
    if (inTheCloud > 0)
        content += "\n[" + std::to_string(inTheCloud) + " not searched because they are only in the cloud, not on this computer.]";
    if (!note.empty())
        content += "\n[" + note + "]";
    return ToolExecution::Ok(std::move(content));
}

} // namespace revia::agents
