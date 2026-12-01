#pragma once

#include <cctype>
#include <cstdint>
#include <string>
#include <vector>

namespace hub {

inline int hexValue(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

inline std::string toHex(const uint8_t* data, size_t size)
{
    static const char* digits = "0123456789abcdef";
    std::string out;
    out.resize(size * 2);
    for (size_t i = 0; i < size; ++i) {
        out[i * 2]     = digits[data[i] >> 4];
        out[i * 2 + 1] = digits[data[i] & 0x0F];
    }
    return out;
}

inline bool parseHex(const std::string& text, std::vector<uint8_t>& out)
{
    out.clear();
    std::string compact;
    for (char ch : text) {
        if (!std::isspace(static_cast<unsigned char>(ch))) compact.push_back(ch);
    }
    if (compact.size() % 2 != 0) return false;
    for (size_t i = 0; i < compact.size(); i += 2) {
        const int hi = hexValue(compact[i]);
        const int lo = hexValue(compact[i + 1]);
        if (hi < 0 || lo < 0) return false;
        out.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    return true;
}

inline bool parseColor(const std::string& text, uint8_t& red, uint8_t& green, uint8_t& blue)
{
    std::string value = text;
    if (!value.empty() && value[0] == '#') value.erase(value.begin());
    if (value.size() != 6) return false;
    std::vector<uint8_t> bytes;
    if (!parseHex(value, bytes) || bytes.size() != 3) return false;
    red   = bytes[0];
    green = bytes[1];
    blue  = bytes[2];
    return true;
}

inline uint8_t sensirionCrc(const uint8_t* data, size_t size)
{
    uint8_t crc = 0xFF;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc & 0x80) != 0 ? static_cast<uint8_t>((crc << 1) ^ 0x31) : static_cast<uint8_t>(crc << 1);
    }
    return crc;
}

}  // namespace hub
