#pragma once

/**
 * @file JsonValue.h
 * @brief Owning JSON value wrapper with an out-of-line nlohmann/json implementation.
 *
 * Value models that own JSON payloads (prefab overrides/components, scene
 * serializer snapshots, undo commands) store JsonValue by value so their
 * public headers only need the lightweight json_fwd.hpp. Translation units
 * that actually inspect JSON include <nlohmann/json.hpp> (and may use the
 * nlohmann-compatible accessors below or Raw() for iterators/templates).
 */

#include <nlohmann/json_fwd.hpp>

#include <cstddef>
#include <initializer_list>
#include <iosfwd>
#include <memory>
#include <string>

namespace Engine {

    class JsonValue {
    public:
        /// Null JSON value (matches nlohmann::json's default constructor).
        JsonValue();
        static JsonValue Object();
        static JsonValue Array();
        static JsonValue Parse(const std::string& text);

        JsonValue(const nlohmann::json& value);
        JsonValue(nlohmann::json&& value);
        JsonValue(std::initializer_list<nlohmann::json> init);

        // Scalar/string/null constructors mirror nlohmann::json's implicit
        // conversions so aggregate initialization such as
        // PrefabOverrideRecord{..., 2.0} keeps working without json.hpp.
        JsonValue(std::nullptr_t);
        JsonValue(bool value);
        JsonValue(int value);
        JsonValue(unsigned int value);
        JsonValue(long value);
        JsonValue(unsigned long value);
        JsonValue(long long value);
        JsonValue(unsigned long long value);
        JsonValue(float value);
        JsonValue(double value);
        JsonValue(const char* value);
        JsonValue(const std::string& value);
        JsonValue(std::string&& value);

        JsonValue(const JsonValue& other);
        JsonValue(JsonValue&& other) noexcept;
        ~JsonValue();

        JsonValue& operator=(const JsonValue& other);
        JsonValue& operator=(JsonValue&& other) noexcept;
        JsonValue& operator=(const nlohmann::json& value);
        JsonValue& operator=(nlohmann::json&& value);
        JsonValue& operator=(std::initializer_list<nlohmann::json> init);
        JsonValue& operator=(std::nullptr_t);
        JsonValue& operator=(bool value);
        JsonValue& operator=(int value);
        JsonValue& operator=(unsigned int value);
        JsonValue& operator=(long value);
        JsonValue& operator=(unsigned long value);
        JsonValue& operator=(long long value);
        JsonValue& operator=(unsigned long long value);
        JsonValue& operator=(float value);
        JsonValue& operator=(double value);
        JsonValue& operator=(const char* value);
        JsonValue& operator=(const std::string& value);
        JsonValue& operator=(std::string&& value);

        operator nlohmann::json&();
        operator const nlohmann::json&() const;

        // nlohmann-compatible read surface.
        bool is_null() const;
        bool is_object() const;
        bool is_array() const;
        bool is_string() const;
        bool is_boolean() const;
        bool is_number() const;
        bool is_number_integer() const;
        bool is_number_unsigned() const;
        bool is_number_float() const;
        bool empty() const;
        std::size_t size() const;
        bool contains(const char* key) const;
        bool contains(const std::string& key) const;
        void clear();
        std::string dump(int indent = -1) const;

        // Element access returns references into the underlying nlohmann value.
        // Callers that use the reference for JSON operations include json.hpp.
        nlohmann::json& operator[](const char* key);
        const nlohmann::json& operator[](const char* key) const;
        nlohmann::json& operator[](const std::string& key);
        const nlohmann::json& operator[](const std::string& key) const;
        nlohmann::json& operator[](std::size_t index);
        const nlohmann::json& operator[](std::size_t index) const;
        nlohmann::json& operator[](int index);
        const nlohmann::json& operator[](int index) const;
        nlohmann::json& at(const char* key);
        const nlohmann::json& at(const char* key) const;
        nlohmann::json& at(const std::string& key);
        const nlohmann::json& at(const std::string& key) const;

        /// Escape hatch for nlohmann APIs not wrapped here (iterators, etc.).
        nlohmann::json& Raw();
        const nlohmann::json& Raw() const;

        /// Scalar conversions used by the value model (explicit instantiations
        /// for all fundamental numeric types + bool + std::string live in
        /// JsonValue.cpp).
        template<typename T> T get() const;

        bool operator==(bool value) const;
        bool operator!=(bool value) const;
        bool operator==(int value) const;
        bool operator!=(int value) const;
        bool operator==(unsigned int value) const;
        bool operator!=(unsigned int value) const;
        bool operator==(long value) const;
        bool operator!=(long value) const;
        bool operator==(unsigned long value) const;
        bool operator!=(unsigned long value) const;
        bool operator==(long long value) const;
        bool operator!=(long long value) const;
        bool operator==(unsigned long long value) const;
        bool operator!=(unsigned long long value) const;
        bool operator==(float value) const;
        bool operator!=(float value) const;
        bool operator==(double value) const;
        bool operator!=(double value) const;
        bool operator==(const char* value) const;
        bool operator!=(const char* value) const;
        bool operator==(const std::string& value) const;
        bool operator!=(const std::string& value) const;
        bool operator==(const nlohmann::json& other) const;
        bool operator!=(const nlohmann::json& other) const;
        bool operator==(const JsonValue& other) const;
        bool operator!=(const JsonValue& other) const;
        bool operator==(std::nullptr_t) const;
        bool operator!=(std::nullptr_t) const;

    private:
        std::unique_ptr<nlohmann::json> m_Value;
    };

    std::ostream& operator<<(std::ostream& os, const JsonValue& value);
    bool operator==(const nlohmann::json& lhs, const JsonValue& rhs);
    bool operator!=(const nlohmann::json& lhs, const JsonValue& rhs);
    bool operator==(bool lhs, const JsonValue& rhs);
    bool operator!=(bool lhs, const JsonValue& rhs);
    bool operator==(int lhs, const JsonValue& rhs);
    bool operator!=(int lhs, const JsonValue& rhs);
    bool operator==(unsigned int lhs, const JsonValue& rhs);
    bool operator!=(unsigned int lhs, const JsonValue& rhs);
    bool operator==(long lhs, const JsonValue& rhs);
    bool operator!=(long lhs, const JsonValue& rhs);
    bool operator==(unsigned long lhs, const JsonValue& rhs);
    bool operator!=(unsigned long lhs, const JsonValue& rhs);
    bool operator==(long long lhs, const JsonValue& rhs);
    bool operator!=(long long lhs, const JsonValue& rhs);
    bool operator==(unsigned long long lhs, const JsonValue& rhs);
    bool operator!=(unsigned long long lhs, const JsonValue& rhs);
    bool operator==(float lhs, const JsonValue& rhs);
    bool operator!=(float lhs, const JsonValue& rhs);
    bool operator==(double lhs, const JsonValue& rhs);
    bool operator!=(double lhs, const JsonValue& rhs);
    bool operator==(const char* lhs, const JsonValue& rhs);
    bool operator!=(const char* lhs, const JsonValue& rhs);
    bool operator==(const std::string& lhs, const JsonValue& rhs);
    bool operator!=(const std::string& lhs, const JsonValue& rhs);
    bool operator==(std::nullptr_t, const JsonValue& rhs);
    bool operator!=(std::nullptr_t, const JsonValue& rhs);

} // namespace Engine
