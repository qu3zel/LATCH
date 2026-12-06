// LATCH — dependency-free UTF-8 JSON value, parser & serializer.
#pragma once
#include "common.h"
#include <cmath>
#include <utility>

namespace lch {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool b) : type_(Type::Bool), b_(b) {}
    Json(int v) : type_(Type::Number), n_(v) {}
    Json(double v) : type_(Type::Number), n_(v) {}
    Json(uint64_t v) : type_(Type::Number), n_((double)v) {}
    Json(const char* s) : type_(Type::String), s_(s) {}
    Json(const std::string& s) : type_(Type::String), s_(s) {}
    Json(const std::wstring& s) : type_(Type::String), s_(ToUtf8(s)) {}

    static Json Array() { Json j; j.type_ = Type::Array; return j; }
    static Json Object() { Json j; j.type_ = Type::Object; return j; }

    Type type() const { return type_; }
    bool IsNull() const { return type_ == Type::Null; }
    bool IsObject() const { return type_ == Type::Object; }
    bool IsArray() const { return type_ == Type::Array; }

    bool AsBool(bool def = false) const { return type_ == Type::Bool ? b_ : def; }
    double AsNumber(double def = 0) const { return (type_ == Type::Number && std::isfinite(n_)) ? n_ : def; }
    int AsInt(int def = 0) const {
        return (type_ == Type::Number && std::isfinite(n_) && n_ >= -2147483648.0 && n_ <= 2147483647.0) ? (int)n_ : def;
    }
    std::string AsString(const std::string& def = {}) const { return type_ == Type::String ? s_ : def; }
    std::wstring AsWString(const std::wstring& def = {}) const { return type_ == Type::String ? FromUtf8(s_) : def; }

    Json& operator[](const std::string& key);
    const Json& Get(const std::string& key) const;
    bool Has(const std::string& key) const;
    void Push(const Json& v) { if (type_ != Type::Array) { *this = Array(); } arr_.push_back(v); }
    size_t Size() const { return type_ == Type::Array ? arr_.size() : obj_.size(); }
    const Json& At(size_t i) const { return i < arr_.size() ? arr_[i] : Null(); }

    std::string Dump(bool pretty = true) const;
    static bool Parse(const std::string& text, Json& out, std::string* error = nullptr);
    static const Json& Null() { static Json n; return n; }

private:
    void DumpTo(std::string& out, bool pretty, int indent) const;
    Type type_ = Type::Null;
    bool b_ = false;
    double n_ = 0;
    std::string s_;
    std::vector<Json> arr_;
    std::vector<std::pair<std::string, Json>> obj_;
};

} // namespace lch
