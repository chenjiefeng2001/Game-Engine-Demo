#include "Engine/Core/JsonValue.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <ostream>
#include <sstream>
#include <utility>

namespace Engine {

    namespace {
        const nlohmann::json& NullJson() {
            static const nlohmann::json kNull;
            return kNull;
        }

        // Replicates nlohmann::json's brace-list deduction: a list whose
        // elements are all [string, value] pairs becomes an object, otherwise
        // it becomes an array. Constructing nlohmann::json from an already
        // materialized std::initializer_list<json> would bypass that
        // deduction and always produce an array, so build it explicitly.
        nlohmann::json JsonFromInitializerList(
            std::initializer_list<nlohmann::json> init) {
            bool is_an_object = init.size() > 0 &&
                std::all_of(init.begin(), init.end(),
                            [](const nlohmann::json& element) {
                                return element.is_array() &&
                                       element.size() == 2 &&
                                       element[0].is_string();
                            });
            if (is_an_object) {
                nlohmann::json object = nlohmann::json::object();
                for (const nlohmann::json& element : init) {
                    object[element[0].get<std::string>()] = element[1];
                }
                return object;
            }
            return nlohmann::json(
                std::vector<nlohmann::json>(init.begin(), init.end()));
        }
    }

    JsonValue::JsonValue() = default;

    JsonValue JsonValue::Object() {
        JsonValue value;
        value.m_Value = std::make_unique<nlohmann::json>(nlohmann::json::object());
        return value;
    }

    JsonValue JsonValue::Array() {
        JsonValue value;
        value.m_Value = std::make_unique<nlohmann::json>(nlohmann::json::array());
        return value;
    }

    JsonValue JsonValue::Parse(const std::string& text) {
        return JsonValue(nlohmann::json::parse(text));
    }

    JsonValue::JsonValue(const nlohmann::json& value)
        : m_Value(std::make_unique<nlohmann::json>(value)) {}

    JsonValue::JsonValue(nlohmann::json&& value)
        : m_Value(std::make_unique<nlohmann::json>(std::move(value))) {}

    JsonValue::JsonValue(std::initializer_list<nlohmann::json> init)
        : m_Value(std::make_unique<nlohmann::json>(JsonFromInitializerList(init))) {}

    JsonValue::JsonValue(std::nullptr_t)
        : m_Value(std::make_unique<nlohmann::json>(nullptr)) {}
    JsonValue::JsonValue(bool value)
        : m_Value(std::make_unique<nlohmann::json>(value)) {}
    JsonValue::JsonValue(int value)
        : m_Value(std::make_unique<nlohmann::json>(value)) {}
    JsonValue::JsonValue(unsigned int value)
        : m_Value(std::make_unique<nlohmann::json>(value)) {}
    JsonValue::JsonValue(long value)
        : m_Value(std::make_unique<nlohmann::json>(value)) {}
    JsonValue::JsonValue(unsigned long value)
        : m_Value(std::make_unique<nlohmann::json>(value)) {}
    JsonValue::JsonValue(long long value)
        : m_Value(std::make_unique<nlohmann::json>(value)) {}
    JsonValue::JsonValue(unsigned long long value)
        : m_Value(std::make_unique<nlohmann::json>(value)) {}
    JsonValue::JsonValue(float value)
        : m_Value(std::make_unique<nlohmann::json>(value)) {}
    JsonValue::JsonValue(double value)
        : m_Value(std::make_unique<nlohmann::json>(value)) {}
    JsonValue::JsonValue(const char* value)
        : m_Value(std::make_unique<nlohmann::json>(value)) {}
    JsonValue::JsonValue(const std::string& value)
        : m_Value(std::make_unique<nlohmann::json>(value)) {}
    JsonValue::JsonValue(std::string&& value)
        : m_Value(std::make_unique<nlohmann::json>(std::move(value))) {}

    JsonValue::JsonValue(const JsonValue& other) {
        if (other.m_Value) {
            m_Value = std::make_unique<nlohmann::json>(*other.m_Value);
        }
    }

    JsonValue::JsonValue(JsonValue&& other) noexcept = default;

    JsonValue::~JsonValue() = default;

    JsonValue& JsonValue::operator=(const JsonValue& other) {
        if (this != &other) {
            if (other.m_Value) {
                if (m_Value) {
                    *m_Value = *other.m_Value;
                } else {
                    m_Value = std::make_unique<nlohmann::json>(*other.m_Value);
                }
            } else {
                m_Value.reset();
            }
        }
        return *this;
    }

    JsonValue& JsonValue::operator=(JsonValue&& other) noexcept = default;

    JsonValue& JsonValue::operator=(const nlohmann::json& value) {
        Raw() = value;
        return *this;
    }

    JsonValue& JsonValue::operator=(nlohmann::json&& value) {
        Raw() = std::move(value);
        return *this;
    }

    JsonValue& JsonValue::operator=(std::initializer_list<nlohmann::json> init) {
        Raw() = JsonFromInitializerList(init);
        return *this;
    }
    JsonValue& JsonValue::operator=(std::nullptr_t) {
        Raw() = nullptr;
        return *this;
    }
    JsonValue& JsonValue::operator=(bool value) { Raw() = value; return *this; }
    JsonValue& JsonValue::operator=(int value) { Raw() = value; return *this; }
    JsonValue& JsonValue::operator=(unsigned int value) { Raw() = value; return *this; }
    JsonValue& JsonValue::operator=(long value) { Raw() = value; return *this; }
    JsonValue& JsonValue::operator=(unsigned long value) { Raw() = value; return *this; }
    JsonValue& JsonValue::operator=(long long value) { Raw() = value; return *this; }
    JsonValue& JsonValue::operator=(unsigned long long value) { Raw() = value; return *this; }
    JsonValue& JsonValue::operator=(float value) { Raw() = value; return *this; }
    JsonValue& JsonValue::operator=(double value) { Raw() = value; return *this; }
    JsonValue& JsonValue::operator=(const char* value) { Raw() = value; return *this; }
    JsonValue& JsonValue::operator=(const std::string& value) { Raw() = value; return *this; }
    JsonValue& JsonValue::operator=(std::string&& value) { Raw() = std::move(value); return *this; }

    nlohmann::json& JsonValue::Raw() {
        if (!m_Value) {
            m_Value = std::make_unique<nlohmann::json>();
        }
        return *m_Value;
    }

    const nlohmann::json& JsonValue::Raw() const {
        return m_Value ? *m_Value : NullJson();
    }

    JsonValue::operator nlohmann::json&() {
        return Raw();
    }

    JsonValue::operator const nlohmann::json&() const {
        return Raw();
    }

    bool JsonValue::is_null() const { return Raw().is_null(); }
    bool JsonValue::is_object() const { return Raw().is_object(); }
    bool JsonValue::is_array() const { return Raw().is_array(); }
    bool JsonValue::is_string() const { return Raw().is_string(); }
    bool JsonValue::is_boolean() const { return Raw().is_boolean(); }
    bool JsonValue::is_number() const { return Raw().is_number(); }
    bool JsonValue::is_number_integer() const { return Raw().is_number_integer(); }
    bool JsonValue::is_number_unsigned() const { return Raw().is_number_unsigned(); }
    bool JsonValue::is_number_float() const { return Raw().is_number_float(); }
    bool JsonValue::empty() const { return Raw().empty(); }
    std::size_t JsonValue::size() const { return Raw().size(); }

    bool JsonValue::contains(const char* key) const {
        return Raw().contains(key);
    }

    bool JsonValue::contains(const std::string& key) const {
        return Raw().contains(key);
    }

    void JsonValue::clear() {
        Raw().clear();
    }

    std::string JsonValue::dump(int indent) const {
        return Raw().dump(indent);
    }

    nlohmann::json& JsonValue::operator[](const char* key) { return Raw()[key]; }
    const nlohmann::json& JsonValue::operator[](const char* key) const { return Raw()[key]; }
    nlohmann::json& JsonValue::operator[](const std::string& key) { return Raw()[key]; }
    const nlohmann::json& JsonValue::operator[](const std::string& key) const { return Raw()[key]; }
    nlohmann::json& JsonValue::operator[](std::size_t index) { return Raw()[index]; }
    const nlohmann::json& JsonValue::operator[](std::size_t index) const { return Raw()[index]; }
    nlohmann::json& JsonValue::operator[](int index) { return Raw()[static_cast<std::size_t>(index)]; }
    const nlohmann::json& JsonValue::operator[](int index) const { return Raw()[static_cast<std::size_t>(index)]; }

    nlohmann::json& JsonValue::at(const char* key) { return Raw().at(key); }
    const nlohmann::json& JsonValue::at(const char* key) const { return Raw().at(key); }
    nlohmann::json& JsonValue::at(const std::string& key) { return Raw().at(key); }
    const nlohmann::json& JsonValue::at(const std::string& key) const { return Raw().at(key); }

    template<typename T>
    T JsonValue::get() const {
        return Raw().get<T>();
    }

    bool JsonValue::operator==(const nlohmann::json& other) const {
        return Raw() == other;
    }

    bool JsonValue::operator!=(const nlohmann::json& other) const {
        return Raw() != other;
    }

    bool JsonValue::operator==(const JsonValue& other) const {
        return Raw() == other.Raw();
    }

    bool JsonValue::operator!=(const JsonValue& other) const {
        return Raw() != other.Raw();
    }

    bool JsonValue::operator==(bool value) const { return Raw() == value; }
    bool JsonValue::operator!=(bool value) const { return Raw() != value; }
    bool JsonValue::operator==(int value) const { return Raw() == value; }
    bool JsonValue::operator!=(int value) const { return Raw() != value; }
    bool JsonValue::operator==(unsigned int value) const { return Raw() == value; }
    bool JsonValue::operator!=(unsigned int value) const { return Raw() != value; }
    bool JsonValue::operator==(long value) const { return Raw() == value; }
    bool JsonValue::operator!=(long value) const { return Raw() != value; }
    bool JsonValue::operator==(unsigned long value) const { return Raw() == value; }
    bool JsonValue::operator!=(unsigned long value) const { return Raw() != value; }
    bool JsonValue::operator==(long long value) const { return Raw() == value; }
    bool JsonValue::operator!=(long long value) const { return Raw() != value; }
    bool JsonValue::operator==(unsigned long long value) const { return Raw() == value; }
    bool JsonValue::operator!=(unsigned long long value) const { return Raw() != value; }
    bool JsonValue::operator==(float value) const { return Raw() == value; }
    bool JsonValue::operator!=(float value) const { return Raw() != value; }
    bool JsonValue::operator==(double value) const { return Raw() == value; }
    bool JsonValue::operator!=(double value) const { return Raw() != value; }
    bool JsonValue::operator==(const char* value) const { return Raw() == value; }
    bool JsonValue::operator!=(const char* value) const { return Raw() != value; }
    bool JsonValue::operator==(const std::string& value) const {
        return Raw() == nlohmann::json(value);
    }
    bool JsonValue::operator!=(const std::string& value) const {
        return Raw() != nlohmann::json(value);
    }

    bool JsonValue::operator==(std::nullptr_t) const {
        return Raw().is_null();
    }

    bool JsonValue::operator!=(std::nullptr_t) const {
        return !Raw().is_null();
    }

    std::ostream& operator<<(std::ostream& os, const JsonValue& value) {
        os << value.Raw();
        return os;
    }

    bool operator==(const nlohmann::json& lhs, const JsonValue& rhs) {
        return nlohmann::json(lhs) == rhs.Raw();
    }

    bool operator!=(const nlohmann::json& lhs, const JsonValue& rhs) {
        return nlohmann::json(lhs) != rhs.Raw();
    }

    bool operator==(bool lhs, const JsonValue& rhs) { return nlohmann::json(lhs) == rhs.Raw(); }
    bool operator!=(bool lhs, const JsonValue& rhs) { return nlohmann::json(lhs) != rhs.Raw(); }
    bool operator==(int lhs, const JsonValue& rhs) { return nlohmann::json(lhs) == rhs.Raw(); }
    bool operator!=(int lhs, const JsonValue& rhs) { return nlohmann::json(lhs) != rhs.Raw(); }
    bool operator==(unsigned int lhs, const JsonValue& rhs) { return nlohmann::json(lhs) == rhs.Raw(); }
    bool operator!=(unsigned int lhs, const JsonValue& rhs) { return nlohmann::json(lhs) != rhs.Raw(); }
    bool operator==(long lhs, const JsonValue& rhs) { return nlohmann::json(lhs) == rhs.Raw(); }
    bool operator!=(long lhs, const JsonValue& rhs) { return nlohmann::json(lhs) != rhs.Raw(); }
    bool operator==(unsigned long lhs, const JsonValue& rhs) { return nlohmann::json(lhs) == rhs.Raw(); }
    bool operator!=(unsigned long lhs, const JsonValue& rhs) { return nlohmann::json(lhs) != rhs.Raw(); }
    bool operator==(long long lhs, const JsonValue& rhs) { return nlohmann::json(lhs) == rhs.Raw(); }
    bool operator!=(long long lhs, const JsonValue& rhs) { return nlohmann::json(lhs) != rhs.Raw(); }
    bool operator==(unsigned long long lhs, const JsonValue& rhs) { return nlohmann::json(lhs) == rhs.Raw(); }
    bool operator!=(unsigned long long lhs, const JsonValue& rhs) { return nlohmann::json(lhs) != rhs.Raw(); }
    bool operator==(float lhs, const JsonValue& rhs) { return nlohmann::json(lhs) == rhs.Raw(); }
    bool operator!=(float lhs, const JsonValue& rhs) { return nlohmann::json(lhs) != rhs.Raw(); }
    bool operator==(double lhs, const JsonValue& rhs) { return nlohmann::json(lhs) == rhs.Raw(); }
    bool operator!=(double lhs, const JsonValue& rhs) { return nlohmann::json(lhs) != rhs.Raw(); }
    bool operator==(const char* lhs, const JsonValue& rhs) { return nlohmann::json(lhs) == rhs.Raw(); }
    bool operator!=(const char* lhs, const JsonValue& rhs) { return nlohmann::json(lhs) != rhs.Raw(); }
    bool operator==(const std::string& lhs, const JsonValue& rhs) { return nlohmann::json(lhs) == rhs.Raw(); }
    bool operator!=(const std::string& lhs, const JsonValue& rhs) { return nlohmann::json(lhs) != rhs.Raw(); }
    bool operator==(std::nullptr_t, const JsonValue& rhs) { return rhs.is_null(); }
    bool operator!=(std::nullptr_t, const JsonValue& rhs) { return !rhs.is_null(); }

    // Explicit instantiations for scalar conversions (all fundamental numeric
    // types cover platform typedef aliases such as int32/int64/uint32/uint64).
    template bool JsonValue::get<bool>() const;
    template int JsonValue::get<int>() const;
    template unsigned int JsonValue::get<unsigned int>() const;
    template long JsonValue::get<long>() const;
    template unsigned long JsonValue::get<unsigned long>() const;
    template long long JsonValue::get<long long>() const;
    template unsigned long long JsonValue::get<unsigned long long>() const;
    template float JsonValue::get<float>() const;
    template double JsonValue::get<double>() const;
    template std::string JsonValue::get<std::string>() const;

} // namespace Engine
