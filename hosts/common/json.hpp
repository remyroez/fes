#pragma once

// A small, strict JSON reader and writer (RFC 8259) without dependencies.

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace fes::host::json {

class Value;
struct Member;

using Array = std::vector<Value>;
using Object = std::vector<Member>; // Keeps the order of the text.

// Arrays and objects inside each other. Reading fails beyond this, so recursion is bounded.
inline constexpr std::size_t kMaxDepth = 64;

class Value {
public:
    // Defined where Member is complete.
    Value() noexcept; // null
    Value(const Value& other);
    Value(Value&& other) noexcept;
    Value& operator=(const Value& other);
    Value& operator=(Value&& other) noexcept;
    ~Value();

    Value(std::nullptr_t) : Value() {}
    Value(bool value);
    // Whole numbers keep all their digits; `double` is for the others.
    template <std::integral T>
        requires(!std::same_as<T, bool> && (sizeof(T) < 8 || std::signed_integral<T>))
    Value(T value) : Value(Integer{value}) {}
    Value(double value);
    Value(std::string value);
    Value(std::string_view value) : Value(std::string(value)) {}
    Value(const char* value) : Value(std::string(value)) {}
    Value(Array value);
    Value(Object value);

    [[nodiscard]] bool is_null() const { return std::holds_alternative<std::monostate>(data_); }
    // nullptr if the value has another type.
    [[nodiscard]] const bool* boolean() const { return std::get_if<bool>(&data_); }
    // Only numbers written without a fraction and an exponent, and within 64 bits.
    [[nodiscard]] const std::int64_t* integer() const { return std::get_if<std::int64_t>(&data_); }
    // Any number.
    [[nodiscard]] std::optional<double> number() const;
    [[nodiscard]] const std::string* string() const { return std::get_if<std::string>(&data_); }
    [[nodiscard]] const Array* array() const { return std::get_if<Array>(&data_); }
    [[nodiscard]] const Object* object() const { return std::get_if<Object>(&data_); }

    // A member of an object, or nullptr.
    [[nodiscard]] const Value* find(std::string_view key) const;

    bool operator==(const Value& other) const;

private:
    struct Integer {
        std::int64_t value;
    };
    explicit Value(Integer integer);

    std::variant<std::monostate, bool, std::int64_t, double, std::string, Array, Object> data_;
};

struct Member {
    std::string key;
    Value value;

    bool operator==(const Member&) const = default;
};

struct ParseResult {
    std::optional<Value> value;
    std::string error; // Without a value: "line 3, column 7: ..."
};

/*
 * Accepts exactly one JSON text. Beyond the grammar, it refuses what readers disagree about or
 * cannot represent: invalid UTF-8, a byte order mark, unpaired surrogates, repeated keys, numbers
 * beyond the range of double, and more than kMaxDepth levels. Throws only std::bad_alloc.
 */
[[nodiscard]] ParseResult parse(std::string_view text);

/*
 * Indents by two spaces and ends with a line break. Arrays that contain neither arrays nor objects
 * stay on one line, which keeps rows of tiles together. Invalid UTF-8 becomes U+FFFD, and numbers
 * that JSON does not have become null.
 */
[[nodiscard]] std::string write(const Value& value);

// Whether `text` is well-formed UTF-8.
[[nodiscard]] bool is_utf8(std::string_view text);

} // namespace fes::host::json
