#include "provider.hpp"
#include <curl/curl.h>
#include <curl/easy.h>
#include <optional>
#include <stdexcept>
#include <nlohmann/json.hpp>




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


std::vector<std::string> DuckParser::parse(const std::string& response) {
    const auto json = nlohmann::json::parse(response, nullptr, false);
    std::vector<std::string> suggestions;
    if (json.is_array()) {
        for (const auto& item : json) {
            const auto phrase = item.find("phrase");
            if (phrase != item.end() && phrase->is_string()) {
                suggestions.push_back(phrase->get<std::string>());
            }
        }
    }
    return suggestions;
}

std::vector<std::string> SearchProvider::fetch(const std::string& query) {
    if (query.empty()) {
        return {};
    }

    char* encoded = curl_easy_escape(nullptr, query.c_str(), 0);
    if (!encoded) {
        return {};
    }
    const std::string url = std::string("https://duckduckgo.com/ac/?q=") + encoded;
    curl_free(encoded);

    const auto response = curl_.query(url);
    if (!response) {
        return {};
    }
    return DuckParser::parse(*response);
}

}
