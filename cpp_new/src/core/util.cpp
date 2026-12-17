#include "core/util.h"

#include <windows.h>
#include <bcrypt.h>

#include <cstdio>
#include <stdexcept>

#pragma comment(lib, "bcrypt.lib")

namespace et {

std::string ToUtf8(std::wstring_view w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring FromUtf8(std::string_view s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0) throw std::invalid_argument("некорректная кодировка имени");
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), out.data(), n);
    return out;
}

std::wstring LowerW(std::wstring s) {
    if (!s.empty()) CharLowerBuffW(s.data(), (DWORD)s.size());
    return s;
}

std::string UpperFirst(std::string_view s) {
    if (s.empty()) return {};
    try {
        std::wstring w = FromUtf8(s);
        CharUpperBuffW(w.data(), 1);
        return ToUtf8(w);
    } catch (const std::invalid_argument&) {
        return std::string(s);
    }
}

double NowSeconds() {
    static const double freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return (double)f.QuadPart;
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / freq;
}

std::string FormatBytes(double n) {
    const char* units[] = {"Б", "КБ", "МБ", "ГБ", "ТБ"};
    int u = 0;
    while (n >= 1024 && u < 4) {
        n /= 1024;
        ++u;
    }
    char buf[32];
    snprintf(buf, sizeof(buf), u == 0 ? "%.0f %s" : "%.1f %s", n, units[u]);
    return buf;
}

std::string FormatRate(double bps) { return FormatBytes(bps) + "/с"; }

std::string FormatDuration(double seconds) {
    const long long s = seconds < 0 ? 0 : (long long)seconds;
    char buf[32];
    if (s >= 3600) snprintf(buf, sizeof(buf), "%lld:%02lld:%02lld", s / 3600, s % 3600 / 60, s % 60);
    else snprintf(buf, sizeof(buf), "%lld:%02lld", s / 60, s % 60);
    return buf;
}

std::string Plural(uint64_t n, const char* one, const char* few, const char* many) {
    const uint64_t n10 = n % 10, n100 = n % 100;
    const char* word = many;
    if (n10 == 1 && n100 != 11) word = one;
    else if (n10 >= 2 && n10 <= 4 && !(n100 >= 12 && n100 <= 14)) word = few;
    // Thousands separated by a space: "12 345".
    std::string digits = std::to_string(n), grouped;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0) grouped += ' ';
        grouped += digits[i];
    }
    return grouped + " " + word;
}

std::string FilesWord(uint64_t n) { return Plural(n, "файл", "файла", "файлов"); }
std::string ObjectsWord(uint64_t n) { return Plural(n, "объект", "объекта", "объектов"); }
std::string DevicesWord(uint64_t n) { return Plural(n, "устройство", "устройства", "устройств"); }

std::string ComputerName() {
    wchar_t buf[256];
    DWORD n = 256;
    if (GetComputerNameExW(ComputerNameDnsHostname, buf, &n) && n) return ToUtf8(std::wstring_view(buf, n));
    n = 256;
    if (GetComputerNameW(buf, &n)) return ToUtf8(std::wstring_view(buf, n));
    return "PC";
}

std::string NewId() {
    unsigned char b[16];
    BCryptGenRandom(nullptr, b, sizeof(b), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    char out[33];
    for (int i = 0; i < 16; ++i) snprintf(out + i * 2, 3, "%02x", b[i]);
    return out;
}

}  // namespace et
