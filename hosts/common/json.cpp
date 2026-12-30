#include "json.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace fes::host::json {

namespace {

// The length of the UTF-8 sequence at the start of `text`, or 0 if it is not a valid one: overlong
// forms, surrogates, and code points above U+10FFFF are not.
std::size_t utf8_length(std::string_view text) {
    const auto byte = [text](std::size_t i) {
        return i < text.size() ? static_cast<unsigned char>(text[i]) : 0U;
    };
    const auto continues = [&byte](std::size_t i) { return (byte(i) & 0xC0U) == 0x80U; };
    const unsigned lead = byte(0);
    if (text.empty()) {
        return 0;
    }
    if (lead < 0x80U) {
        return 1;
    }
    if (lead >= 0xC2U && lead <= 0xDFU) {
        return continues(1) ? 2 : 0;
    }
    if (lead >= 0xE0U && lead <= 0xEFU) {
        const bool valid = continues(1) && continues(2) && (lead != 0xE0U || byte(1) >= 0xA0U) &&
                           (lead != 0xEDU || byte(1) <= 0x9FU);
        return valid ? 3 : 0;
    }
    if (lead >= 0xF0U && lead <= 0xF4U) {
        const bool valid = continues(1) && continues(2) && continues(3) &&
                           (lead != 0xF0U || byte(1) >= 0x90U) &&
                           (lead != 0xF4U || byte(1) <= 0x8FU);
        return valid ? 4 : 0;
    }
    return 0;
}

void append_utf8(std::string& out, std::uint32_t code) {
    const auto add = [&out](std::uint32_t byte) { out += static_cast<char>(byte); };
    if (code < 0x80U) {
        add(code);
    } else if (code < 0x800U) {
        add(0xC0U | (code >> 6U));
        add(0x80U | (code & 0x3FU));
    } else if (code < 0x10000U) {
        add(0xE0U | (code >> 12U));
        add(0x80U | ((code >> 6U) & 0x3FU));
        add(0x80U | (code & 0x3FU));
    } else {
        add(0xF0U | (code >> 18U));
        add(0x80U | ((code >> 12U) & 0x3FU));
        add(0x80U | ((code >> 6U) & 0x3FU));
        add(0x80U | (code & 0x3FU));
    }
}

bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    ParseResult run() {
        Value value;
        skip_space();
        if (parse_value(value, 0)) {
            skip_space();
            if (pos_ == text_.size()) {
                return {std::move(value), {}};
            }
            fail("unexpected text after the end");
        }
        return {std::nullopt, describe_error()};
    }

private:
    // Always returns false. Only the first error counts.
    bool fail(const char* message) {
        if (error_ == nullptr) {
            error_ = message;
            error_pos_ = pos_;
        }
        return false;
    }

    [[nodiscard]] std::string describe_error() const {
        const std::string_view before = text_.substr(0, error_pos_);
        const auto line = std::ranges::count(before, '\n') + 1;
        const std::size_t line_start = before.rfind('\n') + 1U; // 0 on the first line.
        // Characters, not bytes.
        const auto column =
            std::ranges::count_if(
                before.substr(line_start),
                [](char c) { return (static_cast<unsigned char>(c) & 0xC0U) != 0x80U; }
            ) + 1;
        return "line " + std::to_string(line) + ", column " + std::to_string(column) + ": " +
               error_;
    }

    [[nodiscard]] char peek() const { return pos_ < text_.size() ? text_[pos_] : '\0'; }

    bool accept(char c) {
        if (pos_ < text_.size() && text_[pos_] == c) {
            ++pos_;
            return true;
        }
        return false;
    }

    void skip_space() {
        while (pos_ < text_.size() &&
               std::string_view(" \t\r\n").find(text_[pos_]) != std::string_view::npos) {
            ++pos_;
        }
    }

    bool parse_literal(std::string_view word, Value value, Value& out) {
        if (!text_.substr(pos_).starts_with(word)) {
            return fail("unknown word");
        }
        pos_ += word.size();
        out = std::move(value);
        return true;
    }

    bool parse_value(Value& out, std::size_t depth) {
        if (pos_ == text_.size()) {
            return fail("unexpected end");
        }
        switch (peek()) {
        case '{':
            return parse_object(out, depth);
        case '[':
            return parse_array(out, depth);
        case '"': {
            std::string text;
            if (!parse_string(text)) {
                return false;
            }
            out = std::move(text);
            return true;
        }
        case 't':
            return parse_literal("true", true, out);
        case 'f':
            return parse_literal("false", false, out);
        case 'n':
            return parse_literal("null", nullptr, out);
        default:
            return peek() == '-' || is_digit(peek()) ? parse_number(out)
                                                     : fail("expected a value");
        }
    }

    bool parse_array(Value& out, std::size_t depth) {
        if (depth >= kMaxDepth) {
            return fail("too many levels");
        }
        ++pos_;
        Array array;
        skip_space();
        if (!accept(']')) {
            do {
                skip_space();
                if (!parse_value(array.emplace_back(), depth + 1U)) {
                    return false;
                }
                skip_space();
            } while (accept(','));
            if (!accept(']')) {
                return fail("expected ',' or ']'");
            }
        }
        out = std::move(array);
        return true;
    }

    bool parse_object(Value& out, std::size_t depth) {
        if (depth >= kMaxDepth) {
            return fail("too many levels");
        }
        ++pos_;
        Object object;
        std::vector<std::pair<std::string, std::size_t>> keys;
        skip_space();
        if (!accept('}')) {
            do {
                skip_space();
                const std::size_t key_pos = pos_;
                Member& member = object.emplace_back();
                if (peek() != '"') {
                    return fail("expected a key in quotes");
                }
                if (!parse_string(member.key)) {
                    return false;
                }
                keys.emplace_back(member.key, key_pos);
                skip_space();
                if (!accept(':')) {
                    return fail("expected ':'");
                }
                skip_space();
                if (!parse_value(member.value, depth + 1U)) {
                    return false;
                }
                skip_space();
            } while (accept(','));
            if (!accept('}')) {
                return fail("expected ',' or '}'");
            }
        }
        // Sorting keeps this fast for any number of keys.
        std::ranges::sort(keys);
        const auto same = std::ranges::adjacent_find(keys, {}, [](const auto& key) -> const auto& {
            return key.first;
        });
        if (same != keys.end()) {
            pos_ = std::next(same)->second;
            return fail("this key is there already");
        }
        out = std::move(object);
        return true;
    }

    bool parse_hex(std::uint32_t& out) {
        const std::string_view digits = text_.substr(pos_, 4U);
        if (digits.size() < 4U) {
            return fail("expected four hexadecimal digits");
        }
        const auto [end, error] =
            std::from_chars(digits.data(), digits.data() + digits.size(), out, 16);
        // from_chars() does not accept a sign for unsigned numbers.
        if (error != std::errc{} || end != digits.data() + 4) {
            return fail("expected four hexadecimal digits");
        }
        pos_ += 4U;
        return true;
    }

    bool parse_escape(std::string& out) {
        static constexpr std::string_view kNames = "\"\\/bfnrt";
        static constexpr std::string_view kValues = "\"\\/\b\f\n\r\t";
        if (accept('u')) {
            std::uint32_t code = 0;
            if (!parse_hex(code)) {
                return false;
            }
            if (code >= 0xD800U && code <= 0xDFFFU) {
                std::uint32_t low = 0;
                if (code >= 0xDC00U || !accept('\\') || !accept('u')) {
                    return fail("unpaired surrogate");
                }
                if (!parse_hex(low)) {
                    return false;
                }
                if (low < 0xDC00U || low > 0xDFFFU) {
                    return fail("unpaired surrogate");
                }
                code = 0x10000U + ((code - 0xD800U) << 10U) + (low - 0xDC00U);
            }
            append_utf8(out, code);
            return true;
        }
        const std::size_t index =
            pos_ < text_.size() ? kNames.find(text_[pos_]) : std::string_view::npos;
        if (index == std::string_view::npos) {
            return fail("unknown escape sequence");
        }
        ++pos_;
        out += kValues[index];
        return true;
    }

    bool parse_string(std::string& out) {
        ++pos_;
        while (true) {
            if (pos_ == text_.size()) {
                return fail("the string does not end");
            }
            if (accept('"')) {
                return true;
            }
            if (accept('\\')) {
                if (!parse_escape(out)) {
                    return false;
                }
                continue;
            }
            if (static_cast<unsigned char>(peek()) < 0x20U) {
                return fail("control character in a string");
            }
            const std::size_t length = utf8_length(text_.substr(pos_));
            if (length == 0U) {
                return fail("invalid UTF-8");
            }
            out.append(text_, pos_, length);
            pos_ += length;
        }
    }

    bool skip_digits() {
        if (!is_digit(peek())) {
            return fail("expected a digit");
        }
        while (is_digit(peek())) {
            ++pos_;
        }
        return true;
    }

    bool parse_number(Value& out) {
        const std::size_t start = pos_;
        (void)accept('-');
        if (accept('0')) {
            if (is_digit(peek())) {
                return fail("a number cannot start with 0");
            }
        } else if (!skip_digits()) {
            return false;
        }
        bool whole = true;
        if (accept('.')) {
            whole = false;
            if (!skip_digits()) {
                return false;
            }
        }
        if (accept('e') || accept('E')) {
            whole = false;
            (void)(accept('+') || accept('-'));
            if (!skip_digits()) {
                return false;
            }
        }
        const std::string text(text_.substr(start, pos_ - start));
        if (whole) {
            std::int64_t value = 0;
            const char* const end = text.data() + text.size();
            if (std::from_chars(text.data(), end, value).ec == std::errc{}) {
                out = value;
                return true;
            }
        }
        // Not std::from_chars(), which some standard libraries lack for double. Like all of FES, this
        // relies on the "C" locale, which nothing changes.
        const double value = std::strtod(text.c_str(), nullptr);
        if (!std::isfinite(value)) {
            pos_ = start;
            return fail("the number is too large");
        }
        out = value;
        return true;
    }

    std::string_view text_;
    std::size_t pos_ = 0;
    const char* error_ = nullptr;
    std::size_t error_pos_ = 0;
};

void write_string(std::string& out, std::string_view text) {
    out += '"';
    while (!text.empty()) {
        const std::size_t length = utf8_length(text);
        const char c = text.front();
        if (length == 0U) {
            out += "\xEF\xBF\xBD"; // U+FFFD
        } else if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\t') {
            out += "\\t";
        } else if (static_cast<unsigned char>(c) < 0x20U || c == 0x7F) {
            std::array<char, 8> escape{};
            (void)std::snprintf(
                escape.data(), escape.size(), "\\u%04x", unsigned{static_cast<unsigned char>(c)}
            );
            out += escape.data();
        } else {
            out += text.substr(0, length);
        }
        text.remove_prefix(std::max<std::size_t>(length, 1U));
    }
    out += '"';
}

void write_double(std::string& out, double value) {
    if (!std::isfinite(value)) {
        out += "null";
        return;
    }
    std::array<char, 40> digits{};
    (void)std::snprintf(digits.data(), digits.size(), "%.17g", value);
    std::string_view text = digits.data();
    out += text;
    if (text.find_first_of(".e") == std::string_view::npos) {
        out += ".0"; // Stays a double when it is read again.
    }
}

void write_value(std::string& out, const Value& value, std::size_t indent) {
    const auto new_line = [&out](std::size_t depth) {
        out += '\n';
        out.append(2U * depth, ' ');
    };
    if (const bool* boolean = value.boolean()) {
        out += *boolean ? "true" : "false";
    } else if (const std::int64_t* integer = value.integer()) {
        out += std::to_string(*integer);
    } else if (const std::optional<double> number = value.number()) {
        write_double(out, *number);
    } else if (const std::string* string = value.string()) {
        write_string(out, *string);
    } else if (const Array* array = value.array()) {
        const bool one_line = std::ranges::none_of(*array, [](const Value& element) {
            return element.array() != nullptr || element.object() != nullptr;
        });
        out += '[';
        for (std::size_t i = 0; i < array->size(); ++i) {
            out += i == 0U ? "" : one_line ? ", " : ",";
            if (!one_line) {
                new_line(indent + 1U);
            }
            write_value(out, (*array)[i], indent + 1U);
        }
        if (!one_line) {
            new_line(indent);
        }
        out += ']';
    } else if (const Object* object = value.object()) {
        out += '{';
        for (std::size_t i = 0; i < object->size(); ++i) {
            out += i == 0U ? "" : ",";
            new_line(indent + 1U);
            write_string(out, (*object)[i].key);
            out += ": ";
            write_value(out, (*object)[i].value, indent + 1U);
        }
        if (!object->empty()) {
            new_line(indent);
        }
        out += '}';
    } else {
        out += "null";
    }
}

} // namespace

Value::Value() noexcept = default;
Value::Value(const Value& other) = default;
Value::Value(Value&& other) noexcept = default;
Value& Value::operator=(const Value& other) = default;
Value& Value::operator=(Value&& other) noexcept = default;
Value::~Value() = default;
Value::Value(bool value) : data_(value) {}
Value::Value(Integer integer) : data_(integer.value) {}
Value::Value(double value) : data_(value) {}
Value::Value(std::string value) : data_(std::move(value)) {}
Value::Value(Array value) : data_(std::move(value)) {}
Value::Value(Object value) : data_(std::move(value)) {}

bool Value::operator==(const Value& other) const = default;

std::optional<double> Value::number() const {
    if (const std::int64_t* value = integer()) {
        return static_cast<double>(*value);
    }
    const double* value = std::get_if<double>(&data_);
    return value == nullptr ? std::nullopt : std::optional(*value);
}

const Value* Value::find(std::string_view key) const {
    const Object* members = object();
    if (members == nullptr) {
        return nullptr;
    }
    const auto found = std::ranges::find(*members, key, &Member::key);
    return found == members->end() ? nullptr : &found->value;
}

ParseResult parse(std::string_view text) {
    return Parser(text).run();
}

std::string write(const Value& value) {
    std::string out;
    write_value(out, value, 0);
    out += '\n';
    return out;
}

bool is_utf8(std::string_view text) {
    while (!text.empty()) {
        const std::size_t length = utf8_length(text);
        if (length == 0U) {
            return false;
        }
        text.remove_prefix(length);
    }
    return true;
}

} // namespace fes::host::json
