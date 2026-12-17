#pragma once
// Big-endian binary encoding for protocol messages. Reader throws ProtocolError on malformed data.
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

#include "core/errors.h"

namespace et {

class Writer {
public:
    void U8(uint8_t v) { buf_.push_back((char)v); }
    void U16(uint16_t v) { Be(v, 2); }
    void U32(uint32_t v) { Be(v, 4); }
    void U64(uint64_t v) { Be(v, 8); }
    void Str(std::string_view s) {
        U32((uint32_t)s.size());
        buf_.append(s);
    }
    void Raw(const void* p, size_t n) { buf_.append(static_cast<const char*>(p), n); }
    const std::string& Data() const { return buf_; }
    std::string Take() { return std::move(buf_); }

private:
    void Be(uint64_t v, int n) {
        for (int i = n - 1; i >= 0; --i) buf_.push_back((char)((v >> (i * 8)) & 0xFF));
    }
    std::string buf_;
};

class Reader {
public:
    Reader(const void* p, size_t n) : p_(static_cast<const unsigned char*>(p)), n_(n) {}
    explicit Reader(std::string_view s) : Reader(s.data(), s.size()) {}

    uint8_t U8() { return (uint8_t)Be(1); }
    uint16_t U16() { return (uint16_t)Be(2); }
    uint32_t U32() { return (uint32_t)Be(4); }
    uint64_t U64() { return Be(8); }
    std::string Str(size_t maxLen = 64 * 1024) {
        const uint32_t len = U32();
        if (len > maxLen) throw ProtocolError("слишком длинная строка");
        Need(len);
        std::string s(reinterpret_cast<const char*>(p_ + pos_), len);
        pos_ += len;
        return s;
    }
    void Raw(void* out, size_t n) {
        Need(n);
        memcpy(out, p_ + pos_, n);
        pos_ += n;
    }
    size_t Left() const { return n_ - pos_; }

private:
    void Need(size_t k) const {
        if (n_ - pos_ < k) throw ProtocolError("сообщение обрезано");
    }
    uint64_t Be(int n) {
        Need((size_t)n);
        uint64_t v = 0;
        for (int i = 0; i < n; ++i) v = (v << 8) | p_[pos_++];
        return v;
    }
    const unsigned char* p_;
    size_t n_;
    size_t pos_ = 0;
};

}  // namespace et
