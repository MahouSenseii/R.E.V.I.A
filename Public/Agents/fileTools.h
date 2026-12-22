#pragma once

#include "Agents/chatTools.h"
#include "Agents/toolRegistry.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace revia::agents
{

// Bounds for one walk of the approved folders, so a question about one file never becomes a
// scan of a whole disk.
struct FileSearchLimits
{
    std::size_t maxEntries = 20000;
    std::size_t maxFilesRead = 2000;
    std::uintmax_t maxFileBytes = 1024U * 1024U;
    std::size_t maxResults = 30;
    std::chrono::milliseconds budget{6000};
};

// Finding and searching files for the chat tools. Every starting folder is listed through the
// action port first, so policy, approval and the action audit apply as they do to list_dir.
// Below it each folder and each file is put to policy again and skipped unless policy allows
// it outright; links are never followed. Nothing here can see more than list_dir and
// read_file could, one call at a time.
class FileSearch
{
  public:
    // Gives a request the turn's task contract; false when the contract is no longer current.
    using Prepare = std::function<bool(actions::ActionRequest&)>;

    FileSearch(ChatActionPort port, std::vector<std::filesystem::path> roots, Prepare prepare = {}, FileSearchLimits limits = {});

    // By name: words that must all appear in it, or a pattern with * and ?. Newest first. When
    // no name fits, the closest names, or else the newest files, so the next call can be right.
    [[nodiscard]] ToolExecution FindByName(const std::string& name, const std::string& folder, const ToolCallContext& context) const;
    // By content: the lines that hold `text`, ignoring case, as path:line: text.
    // When nothing does, the closest: files named like it, and lines with other forms of its words.
    [[nodiscard]] ToolExecution FindByContent(const std::string& text, const std::string& folder, const ToolCallContext& context) const;

    // A bare or relative name as the one file it can mean, or unchanged when it is already
    // absolute, unknown, or shared by two files. Reading it still goes through the action port.
    [[nodiscard]] std::string Locate(const std::string& authored, const ToolCallContext& context) const;

  private:
    struct Entry
    {
        std::filesystem::path path;
        std::uintmax_t bytes = 0;
        std::filesystem::file_time_type modified;
    };
    // Calls `visit` for each regular file until it returns false. The note says what the walk
    // left out; the error says why it could not start.
    [[nodiscard]] bool Walk(const std::string& folder, const ToolCallContext& context, const std::function<bool(const Entry&)>& visit,
        std::string& note, std::string& error) const;
    [[nodiscard]] bool Allows(actions::ActionType type, const std::filesystem::path& path, std::filesystem::path& canonical) const;

    ChatActionPort port;
    std::vector<std::filesystem::path> roots;
    Prepare prepare;
    FileSearchLimits limits;
};

// True when `name` matches `pattern`, ignoring ASCII case. * is any run of characters and ?
// is one; without either, every word of the pattern has to appear in the name.
[[nodiscard]] bool FileNameMatches(const std::string& name, const std::string& pattern);

// Whole lines of `content` from `firstLine` (counted from 1) that fit in `maximumBytes`. When
// more follows, a last line says how much and which start_line continues. Content that fits
// from the first line is returned untouched.
[[nodiscard]] ToolExecution TextPage(const std::string& content, std::size_t firstLine, std::size_t maximumBytes);

// The write for create_file: a new text file and never a replacement, so a wrong path cannot
// cost the person anything. A bare name goes into the first approved folder. Returns an
// Unknown action with the reason in `error` when the file is not one this tool may make.
[[nodiscard]] actions::ActionRequest NewTextFileRequest(
    const std::string& path, const std::string& content, const std::vector<std::filesystem::path>& roots, std::string& error);

} // namespace revia::agents
