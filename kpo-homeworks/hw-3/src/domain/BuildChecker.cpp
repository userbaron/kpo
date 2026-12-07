#include "domain/BuildChecker.hpp"
#include "application/BuildLimits.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <vector>

namespace {

struct CodeText {
    std::string code;
    bool valid = true;
};

CodeText stripLiterals(const std::string& source) {
    CodeText result{std::string(source.size(), ' '), true};
    std::size_t i = 0;
    while (i < source.size()) {
        if (source[i] == 'R' && i + 1 < source.size() && source[i + 1] == '"') {
            const auto open = source.find('(', i + 2);
            if (open == std::string::npos || open - i > 18) {
                result.valid = false;
                break;
            }
            const std::string delimiter = source.substr(i + 2, open - i - 2);
            const auto close = source.find(")" + delimiter + "\"", open + 1);
            if (close == std::string::npos) {
                result.valid = false;
                break;
            }
            i = close + delimiter.size() + 2;
        } else if (source[i] == '"' || source[i] == '\'') {
            const char quote = source[i++];
            bool closed = false;
            while (i < source.size()) {
                if (source[i] == '\\') {
                    i += 2;
                } else if (source[i] == quote) {
                    ++i;
                    closed = true;
                    break;
                } else if (source[i] == '\n' || source[i] == '\r') {
                    break;
                } else {
                    ++i;
                }
            }
            if (!closed) {
                result.valid = false;
                break;
            }
        } else if (source[i] == '/' && i + 1 < source.size() && source[i + 1] == '/') {
            const auto end = source.find('\n', i + 2);
            i = end == std::string::npos ? source.size() : end;
        } else if (source[i] == '/' && i + 1 < source.size() && source[i + 1] == '*') {
            const auto end = source.find("*/", i + 2);
            if (end == std::string::npos) {
                result.valid = false;
                break;
            }
            i = end + 2;
        } else {
            result.code[i] = source[i];
            ++i;
        }
    }
    return result;
}

bool identifierCharacter(unsigned char symbol) {
    return std::isalnum(symbol) != 0 || symbol == '_';
}

bool hasMain(const std::string& code) {
    std::size_t position = code.find("main");
    while (position != std::string::npos) {
        const std::size_t afterName = position + 4;
        if ((position == 0 || !identifierCharacter(code[position - 1])) &&
            (afterName == code.size() || !identifierCharacter(code[afterName]))) {
            std::size_t before = position;
            while (before > 0 && std::isspace(static_cast<unsigned char>(code[before - 1]))) {
                --before;
            }
            const std::size_t typeEnd = before;
            while (before > 0 && identifierCharacter(code[before - 1])) {
                --before;
            }
            const std::string type = code.substr(before, typeEnd - before);
            std::size_t after = afterName;
            while (after < code.size() && std::isspace(static_cast<unsigned char>(code[after]))) {
                ++after;
            }
            if ((type == "int" || type == "auto" || type == "signed") &&
                after < code.size() && code[after] == '(') {
                int depth = 1;
                while (++after < code.size() && depth > 0) {
                    if (code[after] == '(') {
                        ++depth;
                    } else if (code[after] == ')') {
                        --depth;
                    }
                }
                if (depth == 0) {
                    const auto body = code.find_first_of("{;}", after);
                    if (body != std::string::npos && code[body] == '{') {
                        return true;
                    }
                }
            }
        }
        position = code.find("main", position + 4);
    }
    return false;
}

bool balanced(const std::string& code) {
    std::vector<char> stack;
    for (char symbol : code) {
        if (symbol == '(' || symbol == '[' || symbol == '{') {
            stack.push_back(symbol);
        } else if (symbol == ')' || symbol == ']' || symbol == '}') {
            const char expected = symbol == ')' ? '(' : symbol == ']' ? '[' : '{';
            if (stack.empty() || stack.back() != expected) {
                return false;
            }
            stack.pop_back();
        }
    }
    return stack.empty();
}

}

nlohmann::json BuildChecker::check(const std::string& filename, const std::string& content) const {
    std::string extension = std::filesystem::path(filename).extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char symbol) {
        return static_cast<char>(std::tolower(symbol));
    });
    const bool supported = extension == ".cpp" || extension == ".cc" || extension == ".cxx";
    const bool nonempty = !content.empty() && content.size() <= MaxArtifactSize;
    const bool text = content.find('\0') == std::string::npos;
    const auto stripped = stripLiterals(content);
    const bool entryPoint = hasMain(stripped.code);
    const bool braces = stripped.valid && balanced(stripped.code);
    const bool success = supported && nonempty && text && entryPoint && braces;
    return {{"status", success ? "PASSED" : "FAILED"}, {"success", success},
            {"checks", nlohmann::json::array({
                {{"name", "extension"}, {"success", supported}, {"message", supported ? "C++ source extension accepted" : "Expected a .cpp, .cc or .cxx file"}},
                {{"name", "nonempty"}, {"success", nonempty}, {"message", nonempty ? "Source size is valid" : "Source must contain 1 byte to 1 MiB"}},
                {{"name", "text"}, {"success", text}, {"message", text ? "Source contains no NUL bytes" : "Source contains NUL bytes"}},
                {{"name", "entry_point"}, {"success", entryPoint}, {"message", entryPoint ? "A main function was found" : "A main function definition was not found"}},
                {{"name", "braces"}, {"success", braces}, {"message", braces ? "Brackets and literals are balanced" : "Brackets or literals are not balanced"}}
            })}};
}
