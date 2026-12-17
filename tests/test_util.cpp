#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "process_util.h"
#include "terminal_ui.h"
#include <string>
#include <algorithm>

using namespace muisc;

TEST_CASE("shell_quote escapes correctly on POSIX", "[process_util]") {
#ifndef _WIN32
    REQUIRE(shell_quote("simple") == "'simple'");
    REQUIRE(shell_quote("with spaces") == "'with spaces'");
    REQUIRE(shell_quote("with'quote") == "'with'\\''quote'");
    REQUIRE(shell_quote("") == "''");
#else
    REQUIRE(shell_quote("simple") == "\"simple\"");
    REQUIRE(shell_quote("with spaces") == "\"with spaces\"");
#endif
}

TEST_CASE("ytdlp_binary returns something valid", "[process_util]") {
    std::string result = ytdlp_binary();
    REQUIRE(!result.empty());
    bool is_yt_dlp = (result == "yt-dlp");
    bool is_double_quoted = (result.front() == '"' && result.back() == '"');
    bool is_single_quoted = (result.front() == '\'' && result.back() == '\'');
    bool valid = is_yt_dlp || is_double_quoted || is_single_quoted;
    REQUIRE(valid);
}

TEST_CASE("TerminalIO display_width ASCII", "[terminal_ui]") {
    REQUIRE(display_width("") == 0);
    REQUIRE(display_width("hello") == 5);
    REQUIRE(display_width("a b c") == 5);
}

TEST_CASE("TerminalIO utf8_take ASCII", "[terminal_ui]") {
    REQUIRE(utf8_take("hello", 3) == "hel");
    REQUIRE(utf8_take("hello world", 5) == "hello");
    REQUIRE(utf8_take("hi", 10) == "hi");
}

TEST_CASE("TerminalIO truncation", "[terminal_ui]") {
    REQUIRE(truncate_str("hello world", 8) == "hello...");
    REQUIRE(truncate_str("hi", 10) == "hi");
    REQUIRE(truncate_str("hello", 3) == "hel");
}

TEST_CASE("TerminalIO padding", "[terminal_ui]") {
    REQUIRE(pad_right("hi", 5) == "hi   ");
    REQUIRE(pad_left("hi", 5) == "   hi");
    REQUIRE(pad_right("hello", 3) == "hel");
    REQUIRE(pad_left("hello", 3) == "hel");
}

TEST_CASE("Levenshtein distance", "[util]") {
    auto levenshtein = [](const std::string& a, const std::string& b) -> int {
        size_t n = a.size(), m = b.size();
        std::vector<std::vector<int>> dp(n + 1, std::vector<int>(m + 1, 0));
        for (size_t i = 0; i <= n; ++i) dp[i][0] = static_cast<int>(i);
        for (size_t j = 0; j <= m; ++j) dp[0][j] = static_cast<int>(j);
        for (size_t i = 1; i <= n; ++i) {
            for (size_t j = 1; j <= m; ++j) {
                int cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
                int del = dp[i - 1][j] + 1;
                int ins = dp[i][j - 1] + 1;
                int sub = dp[i - 1][j - 1] + cost;
                dp[i][j] = std::min(del, std::min(ins, sub));
            }
        }
        return dp[n][m];
    };
    
    REQUIRE(levenshtein("", "") == 0);
    REQUIRE(levenshtein("a", "") == 1);
    REQUIRE(levenshtein("", "a") == 1);
    REQUIRE(levenshtein("a", "a") == 0);
    REQUIRE(levenshtein("kitten", "sitting") == 3);
    REQUIRE(levenshtein("saturday", "sunday") == 3);
}

TEST_CASE("Color parsing #RRGGBB", "[settings]") {
    auto parse_color = [](const std::string& s) -> std::string {
        std::string v = s;
        if (!v.empty() && v[0] == '#') {
            if (v.size() == 7) { // #RRGGBB
                try { return std::to_string(std::stoi(v.substr(1, 2), nullptr, 16)); } catch (...) {}
            } else if (v.size() == 4) { // #RGB
                try { return std::to_string(std::stoi(v.substr(1, 1), nullptr, 16) * 17); } catch (...) {}
            }
        }
        return v;
    };
    
    REQUIRE(parse_color("255") == "255");
    REQUIRE(parse_color("#ff0000") == "255");  // R component of red
    REQUIRE(parse_color("#f00") == "255");     // R component of #f00 (15 * 17 = 255)
    REQUIRE(parse_color("#0f0") == "0");       // R component of #0f0 (0 * 17 = 0)
    REQUIRE(parse_color("#00f") == "0");       // R component of #00f (0 * 17 = 0)
    REQUIRE(parse_color("#00ff00") == "0");    // R component of green
    REQUIRE(parse_color("#0000ff") == "0");    // R component of blue
}
