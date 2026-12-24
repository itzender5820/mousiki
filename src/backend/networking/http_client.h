#pragma once
#include <atomic>
#include <string>
#include <utility>
#include <vector>

namespace muisc {

// Builds a URL with RFC-3986 percent-encoded query parameters using libcurl.
// Pure URL construction — performs no network I/O.
std::string build_url(const std::string& base_url,
                      const std::vector<std::pair<std::string, std::string>>& params);

// Minimal libcurl-backed HTTP GET.
// Enforces HTTPS-only redirects when `base_url` uses https:// (prevents
// protocol downgrade). If `cancel_flag` is provided and becomes true, the
// transfer aborts promptly via CURLOPT_XFERINFOFUNCTION.
bool http_get(const std::string& base_url,
              const std::vector<std::pair<std::string, std::string>>& params,
              std::string& out_body, std::string& err, long timeout_sec = 10,
              const std::atomic<bool>* cancel_flag = nullptr);

void http_client_global_init();
void http_client_global_cleanup();

} // namespace muisc
