#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <fstream>

#include "check.h"
#include "core/util.h"
#include "transfer/paths.h"

namespace fs = std::filesystem;
using namespace et;

namespace {

struct TempDir {
    fs::path path;
    TempDir() {
        path = fs::temp_directory_path() / FromUtf8("et-test-" + NewId());
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void WriteFile(const fs::path& p, const std::string& data) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << data;
}

std::vector<std::string> V(std::initializer_list<const char*> l) { return {l.begin(), l.end()}; }

}  // namespace

TEST(clean_parts_normal) { CHECK(CleanParts("Фото/2024/a.jpg") == V({"Фото", "2024", "a.jpg"})); }

TEST(clean_parts_rejects_traversal_and_absolute) {
    for (const char* bad : {"../x", "a/../../x", "/abs", "", "a//b", ".", "a/./b", "...", "a/"}) CHECK_THROWS(CleanParts(bad));
    CHECK_THROWS(CleanParts("\xff\xfe"));  // invalid UTF-8
}

TEST(clean_parts_sanitizes_windows_specials) {
    CHECK(CleanParts("C:/Windows/x.txt") == V({"C_", "Windows", "x.txt"}));
    CHECK(CleanParts("a<b>|\"?*.txt") == V({"a_b_____.txt"}));
    CHECK(CleanParts("CON.txt") == V({"_CON.txt"}));
    CHECK(CleanParts("name. ") == V({"name"}));
    CHECK(CleanParts("a\\b") == V({"a", "b"}));
}

TEST(plan_tops) {
    Hello h;
    h.files = {{"dir/a", 5}, {"dir/b/c", 7}, {"solo.txt", 1}};
    h.dirs = {"dir", "dir/empty"};
    const Plan p = MakePlan(h);
    CHECK_EQ(p.tops.size(), 2u);
    CHECK(p.tops[0].name == "dir" && p.tops[0].isDir);
    CHECK_EQ(p.tops[0].count, 2u);
    CHECK_EQ(p.tops[0].size, 12u);
    CHECK(p.tops[1].name == "solo.txt" && !p.tops[1].isDir);
    CHECK_EQ(p.Total(), 13u);
    CHECK(p.IsFolder());
}

TEST(plan_rejects_bad_lists) {
    auto plan = [](std::vector<HelloFile> files) {
        Hello h;
        h.files = std::move(files);
        return MakePlan(h);
    };
    CHECK_THROWS(plan({}));
    CHECK_THROWS(plan({{"a", 1}, {"A", 1}}));         // same name, different case
    CHECK_THROWS(plan({{"a", 1}, {"a/b", 1}}));       // file and folder with one name
    CHECK_THROWS(plan({{"../a", 1}}));
}

TEST(unique_name) {
    TempDir d;
    WriteFile(d.path / L"a.txt", "1");
    WriteFile(d.path / L"a (1).txt.part", "1");
    CHECK_EQ(UniqueName(d.path, "a.txt", false), std::string("a (2).txt"));
    CHECK_EQ(UniqueName(d.path, "new", true), std::string("new"));
    fs::create_directory(d.path / L"my.dir");
    CHECK_EQ(UniqueName(d.path, "my.dir", true), std::string("my.dir (1)"));
}

TEST(collect_folder_and_file) {
    TempDir d;
    const fs::path root = d.path / L"R";
    fs::create_directories(root / L"sub" / L"empty");
    WriteFile(root / L"x.txt", "12");
    WriteFile(root / L"sub" / L"y.bin", "123");
    WriteFile(d.path / L"solo.txt", "1");
    const SourceSet s = Collect({root, d.path / L"solo.txt"});
    std::vector<std::string> rels;
    for (const SourceFile& f : s.files) rels.push_back(f.rel);
    std::sort(rels.begin(), rels.end());
    CHECK(rels == V({"R/sub/y.bin", "R/x.txt", "solo.txt"}));
    std::vector<std::string> dirs = s.dirs;
    std::sort(dirs.begin(), dirs.end());
    CHECK(dirs == V({"R", "R/sub", "R/sub/empty"}));
    CHECK_EQ(s.Total(), 6u);
}

TEST(format_helpers) {
    CHECK_EQ(FilesWord(1), std::string("1 файл"));
    CHECK_EQ(FilesWord(3), std::string("3 файла"));
    CHECK_EQ(FilesWord(11), std::string("11 файлов"));
    CHECK_EQ(FilesWord(21), std::string("21 файл"));
    CHECK_EQ(FilesWord(12345), std::string("12 345 файлов"));
    CHECK_EQ(FormatBytes(512), std::string("512 Б"));
    CHECK_EQ(FormatBytes(1536), std::string("1.5 КБ"));
    CHECK_EQ(FormatDuration(80), std::string("1:20"));
    CHECK_EQ(FormatDuration(3723), std::string("1:02:03"));
    CHECK_EQ(UpperFirst("отклонено"), std::string("Отклонено"));
}
