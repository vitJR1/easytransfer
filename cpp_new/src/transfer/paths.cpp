#include "transfer/paths.h"

#include <algorithm>
#include <set>
#include <stdexcept>

#include "core/util.h"

namespace fs = std::filesystem;

namespace et {
namespace {

bool IsReserved(const std::string& name) {
    std::string base = name.substr(0, name.find('.'));
    for (char& c : base) c = (char)toupper((unsigned char)c);
    static const std::set<std::string> kReserved = {"CON",  "PRN",  "AUX",  "NUL",  "COM1", "COM2", "COM3", "COM4",
                                                    "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3",
                                                    "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    return kReserved.count(base) > 0;
}

std::string Utf8Name(const fs::path& p) { return ToUtf8(p.filename().wstring()); }

void Walk(const fs::path& dir, const std::string& prefix, SourceSet& out) {
    std::vector<fs::directory_entry> entries;
    std::error_code ec;
    for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
         it.increment(ec))
        entries.push_back(*it);
    if (ec) {
        ++out.skipped;
        return;
    }
    std::sort(entries.begin(), entries.end(),
              [](const fs::directory_entry& a, const fs::directory_entry& b) { return a.path().filename() < b.path().filename(); });
    for (const fs::directory_entry& e : entries) {
        const std::string rel = prefix + "/" + Utf8Name(e.path());
        std::error_code sec;
        const fs::file_status link = e.symlink_status(sec);
        if (sec) {
            ++out.skipped;
            continue;
        }
        if (fs::is_directory(link)) {
            out.dirs.push_back(rel);
            Walk(e.path(), rel, out);
        } else if (fs::is_symlink(link) && fs::is_directory(e.status(sec))) {
            continue;  // folder symlink / junction: not followed (loops)
        } else {
            const uint64_t size = e.file_size(sec);
            if (sec || !e.is_regular_file(sec)) {
                ++out.skipped;
                continue;
            }
            out.files.push_back({e.path(), rel, size});
        }
    }
}

}  // namespace

uint64_t SourceSet::Total() const {
    uint64_t t = 0;
    for (const SourceFile& f : files) t += f.size;
    return t;
}

SourceSet Collect(const std::vector<fs::path>& paths) {
    SourceSet out;
    for (const fs::path& p : paths) {
        if (fs::is_directory(p)) {
            std::string root = Utf8Name(p);
            if (root.empty()) root = ToUtf8(p.root_name().wstring());  // "D:\" -> "D:"
            while (!root.empty() && (root.back() == ':' || root.back() == '\\' || root.back() == '/')) root.pop_back();
            if (root.empty()) root = "folder";
            out.dirs.push_back(root);
            Walk(p, root, out);
        } else {
            out.files.push_back({p, Utf8Name(p), fs::file_size(p)});
        }
    }
    return out;
}

std::vector<std::string> CleanParts(std::string_view path) {
    std::string s(path);
    std::replace(s.begin(), s.end(), '\\', '/');
    FromUtf8(s);  // throws on invalid UTF-8
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        const size_t slash = s.find('/', start);
        std::string p = s.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        for (char& c : p)
            if ((unsigned char)c < 32 || strchr("<>:\"|?*", c)) c = '_';
        while (!p.empty() && p.front() == ' ') p.erase(p.begin());
        while (!p.empty() && (p.back() == ' ' || p.back() == '.')) p.pop_back();
        if (p.empty()) throw std::invalid_argument("недопустимый путь «" + std::string(path) + "»");
        if (IsReserved(p)) p = "_" + p;
        if (p.size() > 200) p.resize(200);  // may cut a UTF-8 sequence: re-check below
        out.push_back(std::move(p));
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    if (out.size() > 100) throw std::invalid_argument("слишком глубокая вложенность");
    for (std::string& p : out) {
        while (!p.empty()) {
            try {
                FromUtf8(p);
                break;
            } catch (const std::invalid_argument&) {
                p.pop_back();
            }
        }
    }
    return out;
}

std::string UniqueName(const fs::path& folder, const std::string& name, bool isDir) {
    const fs::path n = FromUtf8(name);
    const std::wstring stem = isDir ? n.wstring() : n.stem().wstring();
    const std::wstring ext = isDir ? L"" : n.extension().wstring();
    std::wstring candidate = n.wstring();
    for (int i = 1;; ++i) {
        std::error_code ec;
        if (!fs::exists(folder / candidate, ec) && !fs::exists(folder / (candidate + L".part"), ec)) break;
        candidate = stem + L" (" + std::to_wstring(i) + L")" + ext;
    }
    return ToUtf8(candidate);
}

uint64_t Plan::Total() const {
    uint64_t t = 0;
    for (const PlannedFile& f : files) t += f.size;
    return t;
}

bool Plan::IsFolder() const {
    return std::any_of(tops.begin(), tops.end(), [](const TopItem& t) { return t.isDir; });
}

Plan MakePlan(const Hello& hello) {
    Plan plan;
    std::set<std::wstring> seen;
    auto top = [&](const std::string& name, bool isDir) -> TopItem& {
        for (TopItem& t : plan.tops)
            if (t.name == name) {
                if (t.isDir != isDir) throw std::invalid_argument("файл и папка с одинаковым именем");
                return t;
            }
        plan.tops.push_back({name, isDir, 0, 0});
        return plan.tops.back();
    };
    for (const HelloFile& f : hello.files) {
        PlannedFile pf{CleanParts(f.path), f.size};
        std::wstring key;
        for (const std::string& p : pf.parts) key += FromUtf8(p) + L"/";
        if (!seen.insert(LowerW(key)).second) throw std::invalid_argument("повторяющиеся имена");
        TopItem& t = top(pf.parts[0], pf.parts.size() > 1);
        ++t.count;
        t.size += pf.size;
        plan.files.push_back(std::move(pf));
    }
    for (const std::string& d : hello.dirs) {
        std::vector<std::string> parts = CleanParts(d);
        top(parts[0], true);
        plan.dirs.push_back(std::move(parts));
    }
    if (plan.files.empty() && plan.dirs.empty()) throw std::invalid_argument("пустой список");
    return plan;
}

fs::path JoinParts(const fs::path& base, const std::vector<std::string>& parts, size_t from) {
    fs::path p = base;
    for (size_t i = from; i < parts.size(); ++i) p /= FromUtf8(parts[i]);
    return p;
}

}  // namespace et
