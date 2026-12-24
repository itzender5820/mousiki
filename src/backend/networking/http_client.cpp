#include "http_client.h"
#include "common/error_codes.h"
#include <curl/curl.h>

namespace muisc {

void http_client_global_init() {
    curl_global_init(CURL_GLOBAL_DEFAULT);
}

void http_client_global_cleanup() {
    curl_global_cleanup();
}

static size_t write_cb(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* out = static_cast<std::string*>(userdata);
    out->append(ptr, size * nmemb);
    return size * nmemb;
}

static int xfer_cancel_cb(void* clientp, curl_off_t /*dltotal*/, curl_off_t /*dlnow*/,
                          curl_off_t /*ultotal*/, curl_off_t /*ulnow*/) {
    auto* cancel_flag = static_cast<const std::atomic<bool>*>(clientp);
    return (cancel_flag && cancel_flag->load(std::memory_order_acquire)) ? 1 : 0;
}

static std::string url_encode(CURL* curl, const std::string& s) {
    char* escaped = curl_easy_escape(curl, s.c_str(), static_cast<int>(s.size()));
    std::string result = escaped ? escaped : "";
    if (escaped) curl_free(escaped);
    return result;
}

static std::string build_url_with_curl(CURL* curl, const std::string& base_url,
                                       const std::vector<std::pair<std::string, std::string>>& params) {
    std::string url = base_url;
    if (!params.empty()) {
        url += "?";
        for (size_t i = 0; i < params.size(); ++i) {
            if (i) url += "&";
            url += url_encode(curl, params[i].first) + "=" + url_encode(curl, params[i].second);
        }
    }
    return url;
}

std::string build_url(const std::string& base_url,
                      const std::vector<std::pair<std::string, std::string>>& params) {
    CURL* curl = curl_easy_init();
    if (!curl) return base_url;
    std::string url = build_url_with_curl(curl, base_url, params);
    curl_easy_cleanup(curl);
    return url;
}

bool http_get(const std::string& base_url,
              const std::vector<std::pair<std::string, std::string>>& params,
              std::string& out_body, std::string& err, long timeout_sec,
              const std::atomic<bool>* cancel_flag) {
    if (cancel_flag && cancel_flag->load(std::memory_order_acquire)) {
        err = format_error(ErrorCode::NET003, "request cancelled");
        return false;
    }

    CURL* curl = curl_easy_init();
    if (!curl) {
        err = format_error(ErrorCode::SYS900, "curl_easy_init failed");
        return false;
    }

    std::string url = build_url_with_curl(curl, base_url, params);
    out_body.clear();
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, static_cast<void*>(&out_body));
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout_sec);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    if (base_url.rfind("https://", 0) == 0) {
#if defined(LIBCURL_VERSION_NUM) && LIBCURL_VERSION_NUM >= 0x075500
        curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
        curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
        curl_easy_setopt(curl, CURLOPT_PROTOCOLS, CURLPROTO_HTTPS);
        curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTPS);
#endif
    }
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "mousiki/1.0 (+https://github.com/)");
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

    if (cancel_flag) {
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, xfer_cancel_cb);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, const_cast<std::atomic<bool>*>(cancel_flag));
    }

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
        if (res == CURLE_OPERATION_TIMEDOUT || res == CURLE_ABORTED_BY_CALLBACK) {
            err = format_error(ErrorCode::NET003, curl_easy_strerror(res));
        } else {
            err = format_error(ErrorCode::NET001, curl_easy_strerror(res));
        }
        curl_easy_cleanup(curl);
        return false;
    }

    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);

    if (http_code != 200) {
        err = format_error(ErrorCode::STR201, "HTTP " + std::to_string(http_code));
        return false;
    }
    return true;
}

} // namespace muisc
