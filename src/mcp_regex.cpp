
#include <regex>

// Keep C++ regex implementation details out of the C editor and never propagate exceptions across the C boundary.
extern "C" void* mcp_regex_compile(const char* pattern, bool exact_case) {
    try {
        auto flags = std::regex_constants::ECMAScript | std::regex_constants::optimize | std::regex_constants::nosubs;
        if (!exact_case) flags |= std::regex_constants::icase;
        return new std::regex(pattern, flags);
    } catch (...) {
        return nullptr;
    }
}

extern "C" int mcp_regex_matches(const void* regex, const char* text, size_t length) {
    try {
        return std::regex_search(text, text + length, *static_cast<const std::regex*>(regex)) ? 1 : 0;
    } catch (...) {
        return -1;
    }
}

extern "C" void mcp_regex_free(void* regex) {
    delete static_cast<std::regex*>(regex);
}
