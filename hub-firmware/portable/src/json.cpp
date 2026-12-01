#include "hub/json.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace hub {
namespace {

const Json& nullJson()
{
    static const Json value;
    return value;
}

void appendEscaped(std::string& out, const std::string& text)
{
    out.push_back('"');
    for (unsigned char ch : text) {
        switch (ch) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\b':
                out += "\\b";
                break;
            case '\f':
                out += "\\f";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                if (ch < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", ch);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    out.push_back('"');
}

class Parser {
public:
    explicit Parser(const std::string& text) : text_(text)
    {
    }

    Json parse(std::string* error)
    {
        if (error != nullptr) error->clear();
        skip();
        Json value = parseValue();
        if (!ok_) {
            if (error != nullptr) *error = error_;
            return {};
        }
        skip();
        if (index_ != text_.size()) {
            fail("trailing data");
            if (error != nullptr) *error = error_;
            return {};
        }
        return value;
    }

private:
    void fail(const std::string& message)
    {
        if (ok_) {
            ok_    = false;
            error_ = message;
        }
    }

    void skip()
    {
        while (index_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[index_]))) index_++;
    }

    char peek() const
    {
        return index_ < text_.size() ? text_[index_] : '\0';
    }

    char get()
    {
        return index_ < text_.size() ? text_[index_++] : '\0';
    }

    Json parseValue()
    {
        if (!ok_) return {};
        skip();
        const char ch = peek();
        if (ch == '{') return parseObject();
        if (ch == '[') return parseArray();
        if (ch == '"') return Json::string(parseString());
        if (ch == 't' || ch == 'f') return parseBool();
        if (ch == 'n') return parseNull();
        if (ch == '-' || std::isdigit(static_cast<unsigned char>(ch))) return parseNumber();
        fail("expected value");
        return {};
    }

    Json parseObject()
    {
        get();
        Json object = Json::object();
        skip();
        if (peek() == '}') {
            get();
            return object;
        }
        while (ok_) {
            skip();
            if (peek() != '"') {
                fail("expected object key");
                return {};
            }
            const std::string key = parseString();
            skip();
            if (get() != ':') {
                fail("expected colon");
                return {};
            }
            object[key] = parseValue();
            skip();
            const char sep = get();
            if (sep == '}') return object;
            if (sep != ',') {
                fail("expected comma or end of object");
                return {};
            }
        }
        return {};
    }

    Json parseArray()
    {
        get();
        Json array = Json::array();
        skip();
        if (peek() == ']') {
            get();
            return array;
        }
        while (ok_) {
            array.push(parseValue());
            skip();
            const char sep = get();
            if (sep == ']') return array;
            if (sep != ',') {
                fail("expected comma or end of array");
                return {};
            }
        }
        return {};
    }

    std::string parseString()
    {
        if (get() != '"') {
            fail("expected string");
            return {};
        }
        std::string out;
        while (ok_ && index_ < text_.size()) {
            const char ch = get();
            if (ch == '"') return out;
            if (ch == '\\') {
                const char esc = get();
                switch (esc) {
                    case '"':
                    case '\\':
                    case '/':
                        out.push_back(esc);
                        break;
                    case 'b':
                        out.push_back('\b');
                        break;
                    case 'f':
                        out.push_back('\f');
                        break;
                    case 'n':
                        out.push_back('\n');
                        break;
                    case 'r':
                        out.push_back('\r');
                        break;
                    case 't':
                        out.push_back('\t');
                        break;
                    case 'u': {
                        int code = 0;
                        for (int i = 0; i < 4; ++i) {
                            const char hex = get();
                            code <<= 4;
                            if (hex >= '0' && hex <= '9')
                                code += hex - '0';
                            else if (hex >= 'a' && hex <= 'f')
                                code += hex - 'a' + 10;
                            else if (hex >= 'A' && hex <= 'F')
                                code += hex - 'A' + 10;
                            else
                                fail("bad unicode escape");
                        }
                        if (code < 0x80)
                            out.push_back(static_cast<char>(code));
                        else if (code < 0x800) {
                            out.push_back(static_cast<char>(0xC0 | (code >> 6)));
                            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                        } else {
                            out.push_back(static_cast<char>(0xE0 | (code >> 12)));
                            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                        }
                        break;
                    }
                    default:
                        fail("bad escape");
                        break;
                }
            } else {
                out.push_back(ch);
            }
        }
        fail("unterminated string");
        return {};
    }

    Json parseBool()
    {
        if (text_.compare(index_, 4, "true") == 0) {
            index_ += 4;
            return Json::boolean(true);
        }
        if (text_.compare(index_, 5, "false") == 0) {
            index_ += 5;
            return Json::boolean(false);
        }
        fail("expected boolean");
        return {};
    }

    Json parseNull()
    {
        if (text_.compare(index_, 4, "null") == 0) {
            index_ += 4;
            return {};
        }
        fail("expected null");
        return {};
    }

    Json parseNumber()
    {
        const size_t start = index_;
        if (peek() == '-') get();
        if (!std::isdigit(static_cast<unsigned char>(peek()))) {
            fail("expected number");
            return {};
        }
        while (std::isdigit(static_cast<unsigned char>(peek()))) get();
        if (peek() == '.') {
            get();
            if (!std::isdigit(static_cast<unsigned char>(peek()))) {
                fail("expected fraction");
                return {};
            }
            while (std::isdigit(static_cast<unsigned char>(peek()))) get();
        }
        if (peek() == 'e' || peek() == 'E') {
            get();
            if (peek() == '+' || peek() == '-') get();
            if (!std::isdigit(static_cast<unsigned char>(peek()))) {
                fail("expected exponent");
                return {};
            }
            while (std::isdigit(static_cast<unsigned char>(peek()))) get();
        }
        const std::string token = text_.substr(start, index_ - start);
        char* end               = nullptr;
        const double value      = std::strtod(token.c_str(), &end);
        if (end == token.c_str()) {
            fail("bad number");
            return {};
        }
        return Json::number(value);
    }

    const std::string& text_;
    size_t index_ = 0;
    bool ok_      = true;
    std::string error_;
};

}  // namespace

Json Json::boolean(bool value)
{
    Json json;
    json.type_ = Type::Bool;
    json.bool_ = value;
    return json;
}

Json Json::number(double value)
{
    Json json;
    json.type_   = Type::Number;
    json.number_ = value;
    return json;
}

Json Json::string(std::string value)
{
    Json json;
    json.type_   = Type::String;
    json.string_ = std::move(value);
    return json;
}

Json Json::array()
{
    Json json;
    json.type_ = Type::Array;
    return json;
}

Json Json::object()
{
    Json json;
    json.type_ = Type::Object;
    return json;
}

Json Json::parse(const std::string& text, std::string* error)
{
    return Parser(text).parse(error);
}

bool Json::asBool(bool fallback) const
{
    return type_ == Type::Bool ? bool_ : fallback;
}

double Json::asNumber(double fallback) const
{
    return type_ == Type::Number ? number_ : fallback;
}

int Json::asInt(int fallback) const
{
    return type_ == Type::Number ? static_cast<int>(std::lround(number_)) : fallback;
}

std::string Json::asString(const std::string& fallback) const
{
    return type_ == Type::String ? string_ : fallback;
}

const Json* Json::find(const std::string& key) const
{
    if (type_ != Type::Object) return nullptr;
    const auto it = object_.find(key);
    return it == object_.end() ? nullptr : &it->second;
}

Json& Json::operator[](const std::string& key)
{
    if (type_ != Type::Object) {
        type_ = Type::Object;
        object_.clear();
    }
    return object_[key];
}

const Json& Json::operator[](const std::string& key) const
{
    const Json* value = find(key);
    return value != nullptr ? *value : nullJson();
}

void Json::push(Json value)
{
    if (type_ != Type::Array) {
        type_ = Type::Array;
        array_.clear();
    }
    array_.push_back(std::move(value));
}

std::string Json::dump() const
{
    std::string out;
    switch (type_) {
        case Type::Null:
            return "null";
        case Type::Bool:
            return bool_ ? "true" : "false";
        case Type::Number: {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%.8g", number_);
            return buf;
        }
        case Type::String:
            appendEscaped(out, string_);
            return out;
        case Type::Array: {
            out.push_back('[');
            for (size_t i = 0; i < array_.size(); ++i) {
                if (i != 0) out.push_back(',');
                out += array_[i].dump();
            }
            out.push_back(']');
            return out;
        }
        case Type::Object: {
            out.push_back('{');
            bool first = true;
            for (const auto& field : object_) {
                if (!first) out.push_back(',');
                first = false;
                appendEscaped(out, field.first);
                out.push_back(':');
                out += field.second.dump();
            }
            out.push_back('}');
            return out;
        }
    }
    return "null";
}

}  // namespace hub
