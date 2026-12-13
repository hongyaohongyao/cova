#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace covac {
struct Token {
    std::string text;
    std::size_t begin, end; // half-open byte offsets in the original source
    int line;               // one-based physical line at begin
};

std::vector<Token> lex(const std::string& source, const std::string& filename);
std::string lexer_backend();
} // namespace covac
