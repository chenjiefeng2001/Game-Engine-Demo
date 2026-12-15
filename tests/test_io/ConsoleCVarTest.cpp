// Console CVar set/get: typed parsing must consume the whole value
// string (prefix parses like "3.5" into an int or "2.75x" into a
// float were silently accepted), floats must be finite, bools are
// case-insensitive, failed parses leave the value untouched, and a
// successful console set fires change callbacks exactly on change.

#include <gtest/gtest.h>

#include <string>

#include "Engine/ConsoleCommandRegistry.h"
#include "Engine/ConsoleVariable.h"

using namespace Engine;

namespace {

CVar<float32>& TestFloat() {
    static CVar<float32> var("test_cvar_float", "test float", 1.5f);
    return var;
}
CVar<int32>& TestInt() {
    static CVar<int32> var("test_cvar_int", "test int", 42);
    return var;
}
CVar<bool>& TestBool() {
    static CVar<bool> var("test_cvar_bool", "test bool", false);
    return var;
}
CVar<std::string>& TestString() {
    static CVar<std::string> var("test_cvar_string", "test string", "hello");
    return var;
}

// Function-local statics register on first access; touch them all at
// namespace-init so console `set` finds them even when a test's first
// interaction is Execute("set ...") before any direct accessor call.
struct TouchAllCvars {
    TouchAllCvars() {
        (void)TestFloat();
        (void)TestInt();
        (void)TestBool();
        (void)TestString();
    }
};
TouchAllCvars g_touchAllCvars;

bool Execute(const char* input, std::string& out) {
    return ConsoleCommandRegistry::Instance().Execute(input, out);
}

} // namespace

TEST(ConsoleCVar, SetGetRoundTrip) {
    EXPECT_FLOAT_EQ(TestFloat().Get(), 1.5f);
    std::string out;
    ASSERT_TRUE(Execute("get test_cvar_float", out));
    EXPECT_NE(out.find("1.500000"), std::string::npos) << out;

    ASSERT_TRUE(Execute("set test_cvar_float 2.75", out));
    EXPECT_FLOAT_EQ(TestFloat().Get(), 2.75f);
    EXPECT_NE(out.find("2.750000"), std::string::npos) << out;

    ASSERT_TRUE(Execute("set test_cvar_float 1.5", out));
    EXPECT_FLOAT_EQ(TestFloat().Get(), 1.5f);
}

TEST(ConsoleCVar, PrefixParsesRejectedAndValueUnchanged) {
    std::string out;
    ASSERT_TRUE(Execute("set test_cvar_float 2.75x", out));
    EXPECT_NE(out.find("Failed to set"), std::string::npos) << out;
    EXPECT_FLOAT_EQ(TestFloat().Get(), 1.5f);

    ASSERT_TRUE(Execute("set test_cvar_int 3.5", out));
    EXPECT_NE(out.find("Failed to set"), std::string::npos) << out;
    EXPECT_EQ(TestInt().Get(), 42);

    ASSERT_TRUE(Execute("set test_cvar_int 12abc", out));
    EXPECT_EQ(TestInt().Get(), 42);

    ASSERT_TRUE(Execute("set test_cvar_int 99999999999999999999", out));
    EXPECT_EQ(TestInt().Get(), 42);

    ASSERT_TRUE(Execute("set test_cvar_float nan", out));
    EXPECT_FLOAT_EQ(TestFloat().Get(), 1.5f);
    ASSERT_TRUE(Execute("set test_cvar_float inf", out));
    EXPECT_FLOAT_EQ(TestFloat().Get(), 1.5f);
}

TEST(ConsoleCVar, BoolFormsCaseInsensitive) {
    std::string out;
    ASSERT_TRUE(Execute("set test_cvar_bool on", out));
    EXPECT_TRUE(TestBool().Get());
    ASSERT_TRUE(Execute("set test_cvar_bool OFF", out));
    EXPECT_FALSE(TestBool().Get());
    ASSERT_TRUE(Execute("set test_cvar_bool True", out));
    EXPECT_TRUE(TestBool().Get());
    ASSERT_TRUE(Execute("set test_cvar_bool bogus", out));
    EXPECT_NE(out.find("Failed to set"), std::string::npos) << out;
    EXPECT_TRUE(TestBool().Get());
    ASSERT_TRUE(Execute("set test_cvar_bool false", out));
    EXPECT_FALSE(TestBool().Get());
}

TEST(ConsoleCVar, StringValueJoinsRemainingArgs) {
    std::string out;
    ASSERT_TRUE(Execute("set test_cvar_string hello world", out));
    EXPECT_EQ(TestString().Get(), "hello world");
    ASSERT_TRUE(Execute("set test_cvar_string hello", out));
    EXPECT_EQ(TestString().Get(), "hello");
}

TEST(ConsoleCVar, ChangeCallbackFiresOnlyOnChange) {
    int calls = 0;
    TestInt().AddCallback([&calls] { ++calls; });

    std::string out;
    ASSERT_TRUE(Execute("set test_cvar_int 42", out)); // same value: no fire
    EXPECT_EQ(calls, 0);
    ASSERT_TRUE(Execute("set test_cvar_int 43", out));
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(TestInt().Get(), 43);
    ASSERT_TRUE(Execute("set test_cvar_int 42", out)); // restore for others
    EXPECT_EQ(calls, 2);
}

TEST(ConsoleCVar, UnknownVariableReported) {
    std::string out;
    ASSERT_TRUE(Execute("get nope_missing_var", out));
    EXPECT_NE(out.find("Unknown variable"), std::string::npos) << out;
    ASSERT_TRUE(Execute("set nope_missing_var 1", out));
    EXPECT_NE(out.find("Unknown variable"), std::string::npos) << out;
}
