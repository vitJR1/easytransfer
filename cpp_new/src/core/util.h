#pragma once
// Strings, time and formatting for the UI.
#include <cstdint>
#include <string>
#include <string_view>

namespace et {

std::string ToUtf8(std::wstring_view w);
// Throws std::invalid_argument on invalid UTF-8.
std::wstring FromUtf8(std::string_view s);
std::wstring LowerW(std::wstring s);
std::string UpperFirst(std::string_view s);  // "отклонено" -> "Отклонено"

// Monotonic seconds.
double NowSeconds();

std::string FormatBytes(double bytes);     // "512 Б", "1.2 МБ"
std::string FormatRate(double bytesPerSec);  // "3.4 МБ/с"
std::string FormatDuration(double seconds);  // "1:20", "1:02:03"
// Russian plural forms: Plural(3, "файл", "файла", "файлов") -> "3 файла".
std::string Plural(uint64_t n, const char* one, const char* few, const char* many);
std::string FilesWord(uint64_t n);
std::string ObjectsWord(uint64_t n);
std::string DevicesWord(uint64_t n);

std::string ComputerName();
std::string NewId();  // random 128-bit hex

}  // namespace et
