// Host test for the version itself. Build and run with tests/run_tests.sh.
//
// The version lives in two places that have to say the same thing: EMU_VERSION
// in src/version.h, which the title bar and Help > About show, and the Windows
// resource in src/snes.rc, which is what Explorer and the file properties of
// the shipped .exe report. The resource sat at 0.6.25 while the emulator
// reached 0.6.64, so every binary released in between claimed to be a 0.6.25
// build. This suite fails when the two drift apart, and when the newest
// changelog entry is not the current version.
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "version.h"

namespace {

int g_failures = 0;
int g_checks = 0;

void Check(bool ok, const char* expression, int line, const std::string& detail = "") {
    ++g_checks;
    if (ok) return;
    ++g_failures;
    std::printf("FAIL tests/version_tests.cpp:%d  %s%s%s\n", line, expression,
                detail.empty() ? "" : "  -> ", detail.c_str());
}

std::string ReadFile(const char* path) {
    std::string text;
    if (FILE* file = std::fopen(path, "rb")) {
        char buffer[4096];
        size_t got;
        while ((got = std::fread(buffer, 1, sizeof buffer, file)) > 0) text.append(buffer, got);
        std::fclose(file);
    }
    return text;
}

bool Has(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

// Returns -1 when a < b, 0 when equal and 1 when a > b, comparing the numeric
// components so 0.6.9 sorts before 0.6.10.
int CompareVersions(const std::string& a, const std::string& b) {
    size_t pa = 0, pb = 0;
    while (pa < a.size() || pb < b.size()) {
        const size_t ea = a.find('.', pa);
        const size_t eb = b.find('.', pb);
        const int va = std::atoi(a.substr(pa, ea == std::string::npos ? std::string::npos : ea - pa).c_str());
        const int vb = std::atoi(b.substr(pb, eb == std::string::npos ? std::string::npos : eb - pb).c_str());
        if (va != vb) return va < vb ? -1 : 1;
        if (ea == std::string::npos || eb == std::string::npos) break;
        pa = ea + 1;
        pb = eb + 1;
    }
    return 0;
}

}  // namespace

int main() {
    const std::string current = EMU_VERSION;

    // Help > About is the change log, so its first entry is the current version.
    Check(std::strcmp(version::kChangelog[0].version, EMU_VERSION) == 0,
          "kChangelog[0].version == EMU_VERSION", __LINE__,
          std::string("entry says ") + version::kChangelog[0].version);
    Check(version::kChangelog[0].text != nullptr && version::kChangelog[0].text[0] != '\0',
          "kChangelog[0].text is not empty", __LINE__);

    // Newest first, and every entry names a version the About dialog can sort.
    for (size_t i = 0; i < sizeof version::kChangelog / sizeof version::kChangelog[0]; ++i) {
        const std::string entry = version::kChangelog[i].version;
        Check(!entry.empty() && std::isdigit(static_cast<unsigned char>(entry[0])),
              "changelog entry starts with a digit", __LINE__, entry);
        if (i == 0) continue;
        // A version may carry several entries; it must never come back later.
        const int order = CompareVersions(version::kChangelog[i - 1].version, entry);
        Check(order >= 0, "changelog is newest first", __LINE__,
              std::string(version::kChangelog[i - 1].version) + " before " + entry);
    }

    // The Windows resource, which is what the shipped exe reports.
    const std::string resource = ReadFile("src/snes.rc");
    Check(!resource.empty(), "src/snes.rc is readable", __LINE__);
    std::string dotted;
    int major = 0, minor = 0, patch = 0;
    if (std::sscanf(current.c_str(), "%d.%d.%d", &major, &minor, &patch) != 3) {
        Check(false, "EMU_VERSION is major.minor.patch", __LINE__, current);
    }
    char expected[64];
    std::snprintf(expected, sizeof expected, "FILEVERSION %d, %d, %d, 0", major, minor, patch);
    Check(Has(resource, expected), "snes.rc FILEVERSION matches EMU_VERSION", __LINE__, expected);
    std::snprintf(expected, sizeof expected, "PRODUCTVERSION %d, %d, %d, 0", major, minor, patch);
    Check(Has(resource, expected), "snes.rc PRODUCTVERSION matches EMU_VERSION", __LINE__, expected);
    std::snprintf(expected, sizeof expected, "VALUE \"FileVersion\", \"%s\"", current.c_str());
    Check(Has(resource, expected), "snes.rc FileVersion matches EMU_VERSION", __LINE__, expected);
    std::snprintf(expected, sizeof expected, "VALUE \"ProductVersion\", \"%s\"", current.c_str());
    Check(Has(resource, expected), "snes.rc ProductVersion matches EMU_VERSION", __LINE__, expected);

    std::printf("version_tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
