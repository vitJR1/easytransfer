#pragma once
// Paths: collecting files on the sender, safe layout on the receiver.
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "net/protocol.h"

namespace et {

// --- sender ---

struct SourceFile {
    std::filesystem::path path;  // where it is on the sender
    std::string rel;             // relative path for the receiver, '/'-separated, UTF-8
    uint64_t size = 0;
};

struct SourceSet {
    std::vector<SourceFile> files;
    std::vector<std::string> dirs;  // folders, so that empty ones are recreated too
    int skipped = 0;                // unreadable files
    uint64_t Total() const;
};

// Expands the selected files and folders into a flat list. Folder symlinks/junctions
// are not followed. Throws std::filesystem::filesystem_error for a missing top item.
SourceSet Collect(const std::vector<std::filesystem::path>& paths);

// --- receiver ---

// A relative path from the sender -> safe list of names. Rejects "..", absolute paths,
// empty names; replaces characters invalid on Windows; prefixes reserved names (CON...).
// Throws std::invalid_argument.
std::vector<std::string> CleanParts(std::string_view path);

// name, name (1), name (2)... - the first free one in folder (".part" files count as taken).
std::string UniqueName(const std::filesystem::path& folder, const std::string& name, bool isDir);

struct PlannedFile {
    std::vector<std::string> parts;
    uint64_t size = 0;
};

struct TopItem {
    std::string name;
    bool isDir = false;
    uint64_t count = 0;
    uint64_t size = 0;
};

struct Plan {
    std::vector<PlannedFile> files;
    std::vector<std::vector<std::string>> dirs;
    std::vector<TopItem> tops;  // in order of appearance
    uint64_t Total() const;
    bool IsFolder() const;
};

// Validates the list from the sender. Creates nothing on disk. Throws std::invalid_argument.
Plan MakePlan(const Hello& hello);

std::filesystem::path JoinParts(const std::filesystem::path& base, const std::vector<std::string>& parts, size_t from = 0);

}  // namespace et
