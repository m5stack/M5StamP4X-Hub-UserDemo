#include "hub/custom_proto.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace hub {
namespace {

int hexNibble(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

std::string bytesToHex(const uint8_t* data, size_t len)
{
    static const char* kDigits = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(kDigits[data[i] >> 4]);
        out.push_back(kDigits[data[i] & 0x0F]);
    }
    return out;
}

uint32_t parseMask(const Json& maskVal)
{
    if (maskVal.isNumber()) return static_cast<uint32_t>(maskVal.asNumber(0));
    if (maskVal.isString()) {
        const std::string s = maskVal.asString();
        if (s.empty()) return 0;
        return static_cast<uint32_t>(std::strtoul(s.c_str(), nullptr, 0));
    }
    return 0;
}

std::string unescapeAscii(const std::string& raw)
{
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 1 < raw.size()) {
            const char next = raw[i + 1];
            if (next == 'r') {
                out.push_back('\r');
                ++i;
                continue;
            }
            if (next == 'n') {
                out.push_back('\n');
                ++i;
                continue;
            }
            if (next == 't') {
                out.push_back('\t');
                ++i;
                continue;
            }
            if (next == '\\') {
                out.push_back('\\');
                ++i;
                continue;
            }
        }
        out.push_back(raw[i]);
    }
    return out;
}

const Json* lookupParam(const Json& params, const std::string& name, const Json& spec)
{
    if (const Json* found = params.find(name)) return found;
    if (name == "value" && params.find("param") != nullptr) return params.find("param");
    if (spec.find("param_default") != nullptr && name == spec["param_key"].asString("value")) {
        return spec.find("param_default");
    }
    return nullptr;
}

bool appendPlaceholder(const std::string& token, const Json& spec, const Json& params, std::vector<uint8_t>& out,
                       std::string* error)
{
    const size_t colon    = token.find(':');
    const std::string key = colon == std::string::npos ? token : token.substr(0, colon);
    const std::string fmt = colon == std::string::npos ? "u8" : token.substr(colon + 1);
    const Json* val       = lookupParam(params, key, spec);
    if (fmt == "hex") {
        std::vector<uint8_t> sub;
        const std::string hexText = val != nullptr ? val->asString() : "";
        if (!parseProtoHex(hexText, sub)) {
            if (error != nullptr) *error = "参数 " + key + " 不是有效的 HEX";
            return false;
        }
        out.insert(out.end(), sub.begin(), sub.end());
        return true;
    }
    if (fmt == "ascii" || fmt == "text") {
        const std::string s = val != nullptr ? val->asString() : "";
        out.insert(out.end(), s.begin(), s.end());
        return true;
    }
    long long num = 0;
    if (val != nullptr) {
        if (val->isBool())
            num = val->asBool() ? 1 : 0;
        else if (val->isNumber())
            num = static_cast<long long>(std::llround(val->asNumber()));
        else if (val->isString())
            num = std::strtoll(val->asString().c_str(), nullptr, 0);
    }
    if (fmt == "u8" || fmt == "i8") {
        out.push_back(static_cast<uint8_t>(num & 0xFF));
    } else if (fmt == "u16be" || fmt == "i16be") {
        out.push_back(static_cast<uint8_t>((num >> 8) & 0xFF));
        out.push_back(static_cast<uint8_t>(num & 0xFF));
    } else if (fmt == "u16le" || fmt == "i16le") {
        out.push_back(static_cast<uint8_t>(num & 0xFF));
        out.push_back(static_cast<uint8_t>((num >> 8) & 0xFF));
    } else if (fmt == "u32be" || fmt == "i32be") {
        out.push_back(static_cast<uint8_t>((num >> 24) & 0xFF));
        out.push_back(static_cast<uint8_t>((num >> 16) & 0xFF));
        out.push_back(static_cast<uint8_t>((num >> 8) & 0xFF));
        out.push_back(static_cast<uint8_t>(num & 0xFF));
    } else if (fmt == "u32le" || fmt == "i32le") {
        out.push_back(static_cast<uint8_t>(num & 0xFF));
        out.push_back(static_cast<uint8_t>((num >> 8) & 0xFF));
        out.push_back(static_cast<uint8_t>((num >> 16) & 0xFF));
        out.push_back(static_cast<uint8_t>((num >> 24) & 0xFF));
    } else {
        if (error != nullptr) *error = "未知占位符格式: " + fmt;
        return false;
    }
    return true;
}

}  // namespace

bool parseProtoHex(const std::string& text, std::vector<uint8_t>& out)
{
    out.clear();
    std::string clean;
    clean.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        const char ch = text[i];
        if (std::isspace(static_cast<unsigned char>(ch)) || ch == ',' || ch == '-' || ch == ':') continue;
        if (ch == '0' && i + 1 < text.size() && (text[i + 1] == 'x' || text[i + 1] == 'X')) {
            ++i;
            continue;
        }
        clean.push_back(ch);
    }
    if (clean.empty()) return true;
    if (clean.size() % 2 != 0) return false;
    for (size_t i = 0; i < clean.size(); i += 2) {
        const int hi = hexNibble(clean[i]);
        const int lo = hexNibble(clean[i + 1]);
        if (hi < 0 || lo < 0) return false;
        out.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    return true;
}

void appendProtoChecksum(const std::string& kind, std::vector<uint8_t>& bytes)
{
    if (bytes.empty() || kind.empty() || kind == "none") return;
    if (kind == "sum8") {
        uint8_t sum = 0;
        for (uint8_t b : bytes) sum = static_cast<uint8_t>(sum + b);
        bytes.push_back(sum);
    } else if (kind == "xor8") {
        uint8_t x = 0;
        for (uint8_t b : bytes) x ^= b;
        bytes.push_back(x);
    } else if (kind == "modbus16") {
        uint16_t crc = 0xFFFF;
        for (uint8_t b : bytes) {
            crc ^= b;
            for (int bit = 0; bit < 8; ++bit) {
                if ((crc & 1U) != 0)
                    crc = static_cast<uint16_t>((crc >> 1) ^ 0xA001U);
                else
                    crc >>= 1;
            }
        }
        bytes.push_back(static_cast<uint8_t>(crc & 0xFF));
        bytes.push_back(static_cast<uint8_t>((crc >> 8) & 0xFF));
    }
}

bool buildProtoPayload(const Json& spec, const Json& params, std::vector<uint8_t>& out, std::string* error)
{
    out.clear();
    const std::string txText = spec["tx_text"].asString();
    if (!txText.empty()) {
        std::string expanded;
        for (size_t i = 0; i < txText.size(); ++i) {
            if (txText[i] == '{') {
                const size_t close = txText.find('}', i + 1);
                if (close != std::string::npos) {
                    const std::string key = txText.substr(i + 1, close - i - 1);
                    const Json* val       = lookupParam(params, key, spec);
                    if (val != nullptr) {
                        if (val->isString())
                            expanded += val->asString();
                        else if (val->isBool())
                            expanded += val->asBool() ? "1" : "0";
                        else if (val->isNumber()) {
                            const double d = val->asNumber();
                            if (std::floor(d) == d)
                                expanded += std::to_string(static_cast<long long>(d));
                            else
                                expanded += val->dump();
                        }
                    }
                    i = close;
                    continue;
                }
            }
            expanded.push_back(txText[i]);
        }
        const std::string raw = unescapeAscii(expanded);
        out.assign(raw.begin(), raw.end());
        appendProtoChecksum(spec["append_crc"].asString(), out);
        return true;
    }

    const std::string tpl = spec["write_hex"].asString(spec["hex"].asString());
    std::string hexChunk;
    auto flushHex = [&]() -> bool {
        if (hexChunk.empty()) return true;
        std::vector<uint8_t> part;
        if (!parseProtoHex(hexChunk, part)) {
            if (error != nullptr) *error = "HEX 模板格式错误: " + hexChunk;
            return false;
        }
        out.insert(out.end(), part.begin(), part.end());
        hexChunk.clear();
        return true;
    };

    for (size_t i = 0; i < tpl.size(); ++i) {
        if (tpl[i] == '{') {
            if (!flushHex()) return false;
            const size_t close = tpl.find('}', i + 1);
            if (close == std::string::npos) {
                if (error != nullptr) *error = "占位符缺少 '}'";
                return false;
            }
            const std::string token = tpl.substr(i + 1, close - i - 1);
            if (!appendPlaceholder(token, spec, params, out, error)) return false;
            i = close;
        } else {
            hexChunk.push_back(tpl[i]);
        }
    }
    if (!flushHex()) return false;
    appendProtoChecksum(spec["append_crc"].asString(), out);
    return true;
}

int parseProtoAddress(const Json& value, int fallback)
{
    if (value.isNumber()) return value.asInt(fallback);
    if (value.isString()) {
        const std::string s = value.asString();
        if (s.empty()) return fallback;
        char* end         = nullptr;
        const long parsed = std::strtol(s.c_str(), &end, 0);
        if (end != s.c_str()) return static_cast<int>(parsed);
    }
    return fallback;
}

void evaluateProtoFields(const Json& protocol, const uint8_t* data, size_t len, Json& metricsOut)
{
    const Json* fields = protocol.find("fields");
    if (fields == nullptr || !fields->isArray()) return;
    for (const Json& f : fields->items()) {
        const std::string key = f["key"].asString();
        if (key.empty()) continue;
        const int offset = f["offset"].asInt(0);
        if (offset < 0 || static_cast<size_t>(offset) >= len) continue;
        const size_t pos       = static_cast<size_t>(offset);
        const std::string type = f["type"].asString("u8");

        if (type == "hex") {
            const int sliceLen = f["length"].asInt(static_cast<int>(len - pos));
            const size_t n  = std::min<size_t>(len - pos, sliceLen > 0 ? static_cast<size_t>(sliceLen) : (len - pos));
            metricsOut[key] = Json::string(bytesToHex(data + pos, n));
            continue;
        }
        if (type == "ascii") {
            const int sliceLen = f["length"].asInt(static_cast<int>(len - pos));
            const size_t n = std::min<size_t>(len - pos, sliceLen > 0 ? static_cast<size_t>(sliceLen) : (len - pos));
            std::string s;
            for (size_t i = 0; i < n; ++i) {
                const char c = static_cast<char>(data[pos + i]);
                if (c == '\0') break;
                if (c >= 32 && c < 127) s.push_back(c);
            }
            while (!s.empty() && (s.back() == ' ' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
            if (f["as_number"].asBool(false)) {
                char* end           = nullptr;
                const double parsed = std::strtod(s.c_str(), &end);
                if (end != s.c_str()) {
                    metricsOut[key] = Json::number(parsed * f["scale"].asNumber(1.0) + f["add"].asNumber(0.0));
                    continue;
                }
            }
            metricsOut[key] = Json::string(s);
            continue;
        }

        double raw = 0;
        bool ok    = true;
        if (type == "bit") {
            const int bit   = std::clamp(f["bit"].asInt(0), 0, 7);
            metricsOut[key] = Json::number((data[pos] >> bit) & 1);
            continue;
        } else if (type == "u8") {
            raw = data[pos];
        } else if (type == "i8") {
            raw = static_cast<int8_t>(data[pos]);
        } else if (type == "u16be") {
            if (pos + 2 > len)
                ok = false;
            else
                raw = static_cast<uint16_t>((data[pos] << 8) | data[pos + 1]);
        } else if (type == "u16le") {
            if (pos + 2 > len)
                ok = false;
            else
                raw = static_cast<uint16_t>(data[pos] | (data[pos + 1] << 8));
        } else if (type == "i16be") {
            if (pos + 2 > len)
                ok = false;
            else
                raw = static_cast<int16_t>((data[pos] << 8) | data[pos + 1]);
        } else if (type == "i16le") {
            if (pos + 2 > len)
                ok = false;
            else
                raw = static_cast<int16_t>(data[pos] | (data[pos + 1] << 8));
        } else if (type == "u24be") {
            if (pos + 3 > len)
                ok = false;
            else
                raw = static_cast<uint32_t>((static_cast<uint32_t>(data[pos]) << 16) |
                                            (static_cast<uint32_t>(data[pos + 1]) << 8) | data[pos + 2]);
        } else if (type == "u32be") {
            if (pos + 4 > len)
                ok = false;
            else
                raw = static_cast<uint32_t>((static_cast<uint32_t>(data[pos]) << 24) |
                                            (static_cast<uint32_t>(data[pos + 1]) << 16) |
                                            (static_cast<uint32_t>(data[pos + 2]) << 8) | data[pos + 3]);
        } else if (type == "u32le") {
            if (pos + 4 > len)
                ok = false;
            else
                raw = static_cast<uint32_t>(data[pos] | (static_cast<uint32_t>(data[pos + 1]) << 8) |
                                            (static_cast<uint32_t>(data[pos + 2]) << 16) |
                                            (static_cast<uint32_t>(data[pos + 3]) << 24));
        } else if (type == "i32be") {
            if (pos + 4 > len)
                ok = false;
            else
                raw = static_cast<int32_t>((static_cast<uint32_t>(data[pos]) << 24) |
                                           (static_cast<uint32_t>(data[pos + 1]) << 16) |
                                           (static_cast<uint32_t>(data[pos + 2]) << 8) | data[pos + 3]);
        } else if (type == "i32le") {
            if (pos + 4 > len)
                ok = false;
            else
                raw = static_cast<int32_t>(data[pos] | (static_cast<uint32_t>(data[pos + 1]) << 8) |
                                           (static_cast<uint32_t>(data[pos + 2]) << 16) |
                                           (static_cast<uint32_t>(data[pos + 3]) << 24));
        } else {
            ok = false;
        }
        if (!ok) continue;

        if (f.find("mask") != nullptr) {
            const uint32_t mask = parseMask(f["mask"]);
            if (mask != 0) raw = static_cast<double>(static_cast<uint32_t>(raw) & mask);
        }
        const int shift = f["shift"].asInt(0);
        if (shift > 0 && shift < 32) {
            raw = static_cast<double>(static_cast<uint32_t>(raw) >> shift);
        }
        const double scale = f.find("scale") != nullptr ? f["scale"].asNumber(1.0) : 1.0;
        const double add   = f.find("add") != nullptr ? f["add"].asNumber(0.0) : 0.0;
        double val         = raw * scale + add;
        if (f.find("decimals") != nullptr) {
            const int dec  = std::clamp(f["decimals"].asInt(2), 0, 6);
            const double p = std::pow(10.0, dec);
            val            = std::round(val * p) / p;
        }
        metricsOut[key] = Json::number(val);
    }
}

}  // namespace hub
