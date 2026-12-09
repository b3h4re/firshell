#include "provider.hpp"
#include "parser/archwiki.hpp"
#include "parser/bing.hpp"
#include "parser/duck.hpp"
#include "parser/github.hpp"
#include "parser/google.hpp"
#include "parser/nix_packages.hpp"
#include "parser/wikipedia.hpp"
#include "parser/youtube.hpp"

#include <curl/curl.h>
#include <curl/easy.h>
#include <optional>
#include <stdexcept>

namespace bthistle {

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


std::optional<std::string> CurlProvider::query(const std::string& url) {
    std::string response;

    curl_easy_setopt(curl_, CURLOPT_URL, url.data());
    curl_easy_setopt(curl_, CURLOPT_USERAGENT, "thistle-web-search");
    curl_easy_setopt(curl_, CURLOPT_TIMEOUT_MS, 5000L);
    curl_easy_setopt(curl_, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl_, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl_, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl_, CURLOPT_WRITEFUNCTION, WriteCallback);
    curl_easy_setopt(curl_, CURLOPT_WRITEDATA, &response);

    CURLcode res = curl_easy_perform(curl_);
    if (res != CURLE_OK) {
        return std::nullopt;
    }

    return response;
}


std::vector<std::string> SearchProvider::fetch(const SearchQuery& query) {
    if (query.text.empty()) {
        return {};
    }

    char* encoded = curl_easy_escape(nullptr, query.text.c_str(), 0);
    if (!encoded) {
        return {};
    }
    const std::string text(encoded);
    curl_free(encoded);

    auto fetchSuggestions = [&](const std::string& endpoint, auto parse) {
        const auto response = curl_.query(endpoint + text);
        return response ? parse(*response) : std::vector<std::string>{};
    };

    switch (query.type) {
    case SearchType::DuckDuckGo:
        return fetchSuggestions("https://duckduckgo.com/ac/?q=", DuckParser::parse);
    case SearchType::Google:
        return fetchSuggestions("https://suggestqueries.google.com/complete/search?client=firefox&q=", GoogleParser::parse);
    case SearchType::Bing:
        return fetchSuggestions("https://api.bing.com/osjson.aspx?query=", BingParser::parse);
    case SearchType::YouTube:
        return fetchSuggestions("https://suggestqueries.google.com/complete/search?client=firefox&ds=yt&q=", YouTubeParser::parse);
    case SearchType::Wikipedia:
        return fetchSuggestions("https://en.wikipedia.org/w/api.php?action=opensearch&format=json&search=", WikipediaParser::parse);
    case SearchType::ArchWiki:
        return fetchSuggestions("https://wiki.archlinux.org/api.php?action=opensearch&format=json&search=", ArchWikiParser::parse);
    case SearchType::GitHub:
        return fetchSuggestions("https://api.github.com/search/repositories?q=", GitHubParser::parse);
    case SearchType::NixPackages:
        // The NixOS search frontend publishes these read-only index credentials.
        return fetchSuggestions("https://aWVSALXpZv:X8gPHnzL52wFEekuxsfQ9cSh@search.nixos.org/backend/"
                "latest-*-nixos-unstable/_search?df=package_attr_name&_source=package_attr_name&q=", NixPackagesParser::parse);
    }
    return {};
}

}
