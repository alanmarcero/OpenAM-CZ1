// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace cz1_test {

inline std::string toLowerAscii(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

inline std::string findDumpArchiveEndingWith(const std::string& suffixLower) {
    if (const char* env = std::getenv("OPENAM_CZ1_DUMP_DIR")) {
        if (*env != '\0' && std::filesystem::exists(env)) {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(env)) {
                if (!entry.is_regular_file())
                    continue;
                const std::string fn = toLowerAscii(entry.path().filename().string());
                if (fn.size() >= suffixLower.size()
                    && fn.compare(fn.size() - suffixLower.size(), suffixLower.size(), suffixLower) == 0) {
                    return entry.path().string();
                }
            }
        }
    }

    const char* roots[] = {
        "synthesizer-dumps/Synthesizers",
        "../synthesizer-dumps/Synthesizers",
        "../../synthesizer-dumps/Synthesizers",
        "../../../synthesizer-dumps/Synthesizers"
    };
    for (const char* r : roots) {
        std::error_code ec;
        if (!std::filesystem::exists(r, ec))
            continue;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(r, ec)) {
            if (ec || !entry.is_regular_file(ec))
                continue;
            const std::string fn = toLowerAscii(entry.path().filename().string());
            if (fn.size() >= suffixLower.size()
                && fn.compare(fn.size() - suffixLower.size(), suffixLower.size(), suffixLower) == 0) {
                return entry.path().string();
            }
        }
    }
    return {};
}

inline std::string findCz1MainRomZip() {
    return findDumpArchiveEndingWith("cz-1.zip");
}

inline std::string findCz1CartridgesZip() {
    return findDumpArchiveEndingWith("rc-10-rc-30.zip");
}

} // namespace cz1_test
