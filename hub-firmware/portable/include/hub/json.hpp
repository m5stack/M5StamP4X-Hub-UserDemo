#pragma once

#include <map>
#include <string>
#include <vector>

namespace hub {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json() = default;
    static Json boolean(bool value);
    static Json number(double value);
    static Json string(std::string value);
    static Json array();
    static Json object();
    static Json parse(const std::string& text, std::string* error = nullptr);

    Type type() const
    {
        return type_;
    }
    bool isNull() const
    {
        return type_ == Type::Null;
    }
    bool isBool() const
    {
        return type_ == Type::Bool;
    }
    bool isNumber() const
    {
        return type_ == Type::Number;
    }
    bool isString() const
    {
        return type_ == Type::String;
    }
    bool isArray() const
    {
        return type_ == Type::Array;
    }
    bool isObject() const
    {
        return type_ == Type::Object;
    }

    bool asBool(bool fallback = false) const;
    double asNumber(double fallback = 0) const;
    int asInt(int fallback = 0) const;
    std::string asString(const std::string& fallback = {}) const;

    const Json* find(const std::string& key) const;
    Json& operator[](const std::string& key);
    const Json& operator[](const std::string& key) const;
    void push(Json value);
    const std::vector<Json>& items() const
    {
        return array_;
    }
    std::vector<Json>& items()
    {
        return array_;
    }
    const std::map<std::string, Json>& fields() const
    {
        return object_;
    }

    std::string dump() const;

private:
    Type type_     = Type::Null;
    bool bool_     = false;
    double number_ = 0;
    std::string string_;
    std::vector<Json> array_;
    std::map<std::string, Json> object_;
};

}  // namespace hub
