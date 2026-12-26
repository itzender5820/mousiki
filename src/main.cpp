// Modified by Salman Basheer M S, 2026: native Windows support.
#include <cstdlib>
#include <clocale>
#include <string>
#include "app.h"
#include "backend/networking/http_client.h"

int main() {
    auto try_utf8_fallback = []() {
        static const char* kUtf8Locales[] = {"C.UTF-8", "UTF-8", "en_US.UTF-8"};
        for (const char* loc : kUtf8Locales) {
            if (std::setlocale(LC_ALL, loc)) {
                return;
            }
        }
    };

    if (!std::setlocale(LC_ALL, "")) {
        try_utf8_fallback();
    } else {
        const char* cur = std::setlocale(LC_CTYPE, nullptr);
        if (cur && std::string(cur) == "C") {
            try_utf8_fallback();
        }
    }
    // Keep LC_NUMERIC on "C" so std::stod()/std::to_string() always use '.'
    // for config files, cache files, JSON snapshots, LRC/TTML timestamps, and
    // ffprobe output even on comma-decimal European locales.
#ifdef _WIN32
    // With an ANSI-code-page locale the C runtime re-encodes our UTF-8 output.
    if (!std::setlocale(LC_CTYPE, ".UTF-8")) std::setlocale(LC_CTYPE, "C");
#endif
    std::setlocale(LC_NUMERIC, "C");

    // Must happen before any thread could possibly make an HTTP call
    // (lyrics fetching runs on a background thread) -- libcurl's lazy
    // self-init on first use isn't documented as thread-safe, so this
    // does it explicitly, once, here on the main thread first.
    muisc::http_client_global_init();

#ifdef _WIN32
    // The app looks for $HOME; Windows calls it %USERPROFILE%.
    if (!std::getenv("HOME")) {
        if (const char* profile = std::getenv("USERPROFILE")) _putenv_s("HOME", profile);
    }
#endif

    muisc::App app;
    int rc = app.run();

    muisc::http_client_global_cleanup();
    return rc;
}
