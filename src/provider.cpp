#include "provider.hpp"
#include "parser/duck.hpp"
#include "parser/github.hpp"
#include "parser/open_search.hpp"
#include "parser/nix_packages.hpp"
#include "parser/youtube.hpp"

#include <curl/curl.h>
#include <curl/easy.h>
#include <optional>
#include <stdexcept>

namespace firshell {

CurlProvider::CurlProvider() {
    curl_ = curl_easy_init();
    if (!curl_) {
        throw std::runtime_error("Failed to init curl.");
    }
}

CurlProvider::~CurlProvider() {
    curl_easy_cleanup(curl_);
}


size_t CurlProvider::WriteCallback(void* contents, size_t size, size_t nmemb, void* userp) {
    size_t totalSize = size * nmemb;
    auto* out = static_cast<std::string*>(userp);
    out->append(static_cast<const char*>(contents), totalSize);
    return totalSize;
}


std::optional<std::string> CurlProvider::query(const std::string& url,
                                             const std::function<bool()>& cancelled) {
    std::string response;

    curl_easy_setopt(curl_, CURLOPT_URL, url.data());
    curl_easy_setopt(curl_, CURLOPT_USERAGENT, "firshell");
    curl_easy_setopt(curl_, CURLOPT_TIMEOUT_MS, 5000L);
    curl_easy_setopt(curl_, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl_, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl_, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl_, CURLOPT_WRITEFUNCTION, WriteCallback);
    curl_easy_setopt(curl_, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl_, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl_, CURLOPT_XFERINFOFUNCTION,
        +[](void* data, curl_off_t, curl_off_t, curl_off_t, curl_off_t) -> int {
            const auto& cancelled = *static_cast<const std::function<bool()>*>(data);
            return cancelled && cancelled() ? 1 : 0;
        });
    curl_easy_setopt(curl_, CURLOPT_XFERINFODATA, &cancelled);

    CURLcode res = curl_easy_perform(curl_);
    curl_easy_setopt(curl_, CURLOPT_XFERINFODATA, nullptr);
    curl_easy_setopt(curl_, CURLOPT_WRITEDATA, nullptr);
    if (res != CURLE_OK) {
        return std::nullopt;
    }

    return response;
}


std::vector<std::string> SearchProvider::fetch(const SearchQuery& query,
                                             const std::function<bool()>& cancelled) {
    // A persistent easy handle retains connections and DNS/TLS caches. Only one
    // worker may use it at a time; superseded queued requests skip the network.
    std::lock_guard<std::mutex> lock(mutex_);
    if (query.text.empty() || (cancelled && cancelled())) {
        return {};
    }

    char* encoded = curl_easy_escape(nullptr, query.text.c_str(), 0);
    if (!encoded) {
        return {};
    }
    const std::string text(encoded);
    curl_free(encoded);

    const auto response = curl_.query(query.suggestionsUrl + text, cancelled);
    if (!response || (cancelled && cancelled())) {
        return {};
    }
    switch (query.type) {
    case SearchType::DuckDuckGo:
        return DuckParser::parse(*response);
    case SearchType::YouTube:
        return YouTubeParser::parse(*response);
    case SearchType::GitHub:
        return GitHubParser::parse(*response);
    case SearchType::NixPackages:
        return NixPackagesParser::parse(*response);
    default:
        return OpenSearchParser::parse(*response);
    }
}

}
