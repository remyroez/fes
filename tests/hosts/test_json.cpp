#include "host_test.hpp"

#include "json.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

using namespace fes::host;
using json::Value;

namespace {

Value parsed(std::string_view text) {
    json::ParseResult result = json::parse(text);
    if (!result.value) {
        (void)std::fprintf(stderr, "%s\n", result.error.c_str());
    }
    REQUIRE(result.value.has_value());
    CHECK(result.error.empty());
    return *std::move(result.value);
}

bool rejected(std::string_view text) {
    const json::ParseResult result = json::parse(text);
    if (result.value || result.error.empty()) {
        (void)std::fprintf(stderr, "accepted: %.80s\n", std::string(text).c_str());
        return false;
    }
    return true;
}

void test_values() {
    CHECK(parsed("null").is_null());
    CHECK(*parsed(" true\r\n").boolean());
    CHECK(!*parsed("\tfalse ").boolean());
    CHECK_INT(*parsed("0").integer(), 0);
    CHECK_INT(*parsed("-0").integer(), 0);
    CHECK_INT(*parsed("-120").integer(), -120);
    CHECK_INT(*parsed("9223372036854775807").integer(), INT64_MAX);
    CHECK_INT(*parsed("-9223372036854775808").integer(), INT64_MIN);
    CHECK(parsed("9223372036854775808").integer() == nullptr); // Beyond 64 bits.
    CHECK(*parsed("9223372036854775808").number() == 9223372036854775808.0);
    CHECK(*parsed("1.5").number() == 1.5);
    CHECK(parsed("1.0").integer() == nullptr);
    CHECK(*parsed("-2.5e-1").number() == -0.25);
    CHECK(*parsed("1E+2").number() == 100.0);
    CHECK(*parsed("1e-400").number() == 0.0);
    CHECK(*parsed("7").number() == 7.0);
    CHECK(parsed("\"\"").string()->empty());

    const Value value = parsed(R"( { "a" : [ 1 , [ ] , { } ] , "b" : { "c" : null } } )");
    CHECK_INT(value.object()->size(), 2);
    CHECK_INT(value.find("a")->array()->size(), 3);
    CHECK(value.find("b")->find("c")->is_null());
    CHECK(value.find("c") == nullptr);
    CHECK(value.array() == nullptr && value.string() == nullptr && value.boolean() == nullptr);
    CHECK(!value.number());
    CHECK(parsed("[]").find("a") == nullptr);
}

void test_strings() {
    CHECK(*parsed(R"("\"\\\/\b\f\n\r\t")").string() == "\"\\/\b\f\n\r\t");
    CHECK(*parsed(R"("\u0041\u00e9\u3042\uD83D\uDE00")").string() == "A\xC3\xA9\xE3\x81\x82\xF0\x9F\x98\x80");
    CHECK(*parsed(R"("\u0000x")").string() == std::string("\0x", 2));
    CHECK(*parsed("\"\xE3\x81\x82\xF0\x9F\x98\x80\x7F\"").string() == "\xE3\x81\x82\xF0\x9F\x98\x80\x7F");
    for (const char* text : {
             "\"", "\"abc", "\"\\\"", "\"\\x41\"", "\"\\", "\"\\u12\"", "\"\\u12G4\"", "\"\\u-123\"",
             "\"\\u+123\"", "\"\\u 123\"", "\"\\uD800\"", "\"\\uDC00\"", "\"\\uD800\\u0041\"",
             "\"\\uD800x\"", "\"\\uD800\\n\"", "\"a\nb\"", "\"a\tb\"", "'a'",
             // Invalid UTF-8: a lone continuation, truncated, overlong, surrogate, too large.
             "\"\x80\"", "\"\xC3\"", "\"\xE3\x81\"", "\"\xC0\x80\"", "\"\xC1\xBF\"",
             "\"\xE0\x9F\xBF\"", "\"\xF0\x8F\xBF\xBF\"", "\"\xED\xA0\x80\"",
             "\"\xF4\x90\x80\x80\"", "\"\xF5\x80\x80\x80\"", "\"\xFF\"",
         }) {
        CHECK(rejected(text));
    }
    CHECK(rejected(std::string_view("\"a\0b\"", 5)));
    CHECK(json::is_utf8("") && json::is_utf8("\xED\x9F\xBF\xF4\x8F\xBF\xBF"));
    CHECK(!json::is_utf8("ok\xE3\x81"));
}

void test_grammar() {
    for (const char* text : {
             "", " ", "tru", "True", "nul", "nan", "NaN", "Infinity", "-", "+1", "01", "-01", "00",
             "1.", ".5", "1.e5", "1e", "1e+", "0x10", "1e999", "-1e999", "1 2", "null null", "[1]]",
             "[", "]", "[1", "[1,", "[1,]", "[,1]", "[1 2]", "{", "}", "{\"a\"", "{\"a\":",
             "{\"a\":1", "{\"a\":1,", "{\"a\":1,}", "{,}", "{a:1}", "{1:1}", "{\"a\" 1}",
             "{\"a\":1 \"b\":2}", "[1] x", "// c\n1", "/* c */ 1", "\xEF\xBB\xBF{}", "\v1",
             "truefalse", "{\"a\":1,\"a\":2}", "{\"b\":0,\"a\":1,\"c\":2,\"\\u0061\":3}",
         }) {
        CHECK(rejected(text));
    }
    CHECK(rejected(std::string_view("1\0", 2)));
    // Every prefix of a valid text is invalid.
    const std::string_view text = R"({"a":[1.5e3,true,null,"x\u00e9"],"b":{}})";
    CHECK(parsed(text).object() != nullptr);
    for (std::size_t size = 0; size < text.size(); ++size) {
        CHECK(rejected(text.substr(0, size)));
    }
}

void test_depth() {
    const auto nested = [](std::size_t depth) {
        return std::string(depth, '[') + std::string(depth, ']');
    };
    CHECK(json::parse(nested(json::kMaxDepth)).value.has_value());
    CHECK(rejected(nested(json::kMaxDepth + 1U)));
    CHECK(rejected(std::string(10'000'000, '['))); // Neither slow nor a stack overflow.
    std::string objects;
    for (int i = 0; i < 65; ++i) {
        objects += "{\"a\":";
    }
    CHECK(rejected(objects));
}

void test_error_position() {
    CHECK(json::parse("{\n  \"a\": 01\n}").error == "line 2, column 9: a number cannot start with 0");
    CHECK(json::parse("[\"\xE3\x81\x82\", x]").error == "line 1, column 7: expected a value");
    CHECK(json::parse("[1] 2").error == "line 1, column 5: unexpected text after the end");
    CHECK(json::parse("{\"k\":1,\n\"k\":2}").error == "line 2, column 1: this key is there already");
}

void test_writing() {
    const Value value = json::Object{
        {"text", "a\"\\\n\t\x01\x7F\xE3\x81\x82"},
        {"rows", json::Array{json::Array{1, 2}, json::Array{}}},
        {"empty", json::Object{}},
        {"numbers", json::Array{0.1, 2.0, -1e300, true, nullptr}},
    };
    const std::string text = json::write(value);
    CHECK(
        text ==
        "{\n"
        "  \"text\": \"a\\\"\\\\\\n\\t\\u0001\\u007f\xE3\x81\x82\",\n"
        "  \"rows\": [\n"
        "    [1, 2],\n"
        "    []\n"
        "  ],\n"
        "  \"empty\": {},\n"
        "  \"numbers\": [0.10000000000000001, 2.0, -1.0000000000000001e+300, true, null]\n"
        "}\n"
    );
    CHECK(parsed(text) == value);
    // What JSON cannot express must still give valid JSON.
    CHECK(json::write(Value("a\xFFz")) == "\"a\xEF\xBF\xBDz\"\n");
    CHECK(json::write(Value(1e300 * 1e300)) == "null\n");
}

// Random edits must never crash; what is accepted must survive a round trip.
void test_damaged_text() {
    const std::string text = json::write(parsed(
        R"({"a":[1,-2.5e3,true,false,null,"\u00e9\uD83D\uDE00\\"],"b":{"c":[[],{}],"d":"xyz"}})"
    ));
    std::uint32_t random = 7;
    int accepted = 0;
    for (int i = 0; i < 20000; ++i) {
        std::string damaged = text;
        for (std::uint32_t edits = 1U + test_random(&random) % 3U; edits > 0U; --edits) {
            const std::size_t at = test_random(&random) % damaged.size();
            if (test_random(&random) % 3U == 0U) {
                damaged.erase(at, 1U + test_random(&random) % 4U);
            } else {
                damaged[at] = static_cast<char>(test_random(&random));
            }
        }
        if (const json::ParseResult result = json::parse(damaged); result.value) {
            ++accepted;
            CHECK(parsed(json::write(*result.value)) == *result.value);
        }
    }
    CHECK(accepted > 0 && accepted < 20000);
}

// The text ends inside of an escape, and so does the memory.
void test_short_escapes() {
    for (const std::string_view text :
         {"\"\\u", "\"\\u1", "\"\\u12", "\"\\u123", "\"\\u1234", "\"\\uD83D\\u", "\"\\uD83D\\uDE0"}) {
        const std::vector<char> exact(text.begin(), text.end());
        CHECK(rejected(std::string_view(exact.data(), exact.size())));
    }
    CHECK(json::parse("\"\\u12").error.find("four hexadecimal digits") != std::string::npos);
}

} // namespace

int main() {
    RUN(test_values);
    RUN(test_strings);
    RUN(test_grammar);
    RUN(test_depth);
    RUN(test_error_position);
    RUN(test_writing);
    RUN(test_damaged_text);
    RUN(test_short_escapes);
    return test_finish();
}
