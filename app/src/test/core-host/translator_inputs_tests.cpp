// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// The on-disk SPIR-V is keyed by a hash of the translator's sources (shader/CMakeLists.txt). A header the translator uses that
// is missing from that list would keep serving old SPIR-V after a change.
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <set>
#include <string>

namespace fsx = std::filesystem;

namespace {
std::string read_text(const fsx::path &path) {
    std::ifstream file(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(file), {} };
}
} // namespace

TEST(TranslatorInputs, EveryCoreHeaderTheTranslatorIncludesIsHashed) {
    const fsx::path core(ECV_CORE_ROOT);
    const std::string cmake = read_text(core / "shader/CMakeLists.txt");
    ASSERT_NE(cmake.find("TRANSLATOR_IDENTITY_INPUTS"), std::string::npos);
    std::set<std::string> headers;
    const std::regex include(R"re(#include [<"]((?:gxm|renderer)/[^>"]+)[>"])re");
    const auto scan = [&](const std::string &text) {
        for (std::sregex_iterator it(text.begin(), text.end(), include), end; it != end; ++it)
            headers.insert((*it)[1].str());
    };
    for (const char *dir : { "shader/src", "shader/include" })
        for (const auto &entry : fsx::recursive_directory_iterator(core / dir))
            if (entry.is_regular_file())
                scan(read_text(entry.path()));
    ASSERT_TRUE(headers.contains("gxm/types.h"));
    // what those headers include in turn
    for (size_t known = 0; known != headers.size();) {
        known = headers.size();
        for (const std::string &header : std::set<std::string>(headers))
            scan(read_text(core / header.substr(0, header.find('/')) / "include" / header));
    }
    for (const std::string &header : headers)
        EXPECT_NE(cmake.find(header.substr(0, header.find('/')) + "/include/" + header), std::string::npos) << header;
}
