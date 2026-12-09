#include "provider.hpp"
#include <curl/curl.h>
#include <curl/easy.h>
#include <optional>
#include <stdexcept>
#include <iostream>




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
    curl_easy_setopt(curl_, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl_, CURLOPT_WRITEFUNCTION, WriteCallback);
    curl_easy_setopt(curl_, CURLOPT_WRITEDATA, &response);

    CURLcode res = curl_easy_perform(curl_);
    if (res != CURLE_OK) {
        return std::nullopt;
    }

    return response;
}


std::vector<std::string> SearchProvider::fetch(const std::string& query) {
    std::vector<std::string> res{};

    auto response = curl_.query(query);
    if (!response.has_value()) {
        std::cout << "curl query failed.\n";
        return res;
    }

    

    return res;
}

}