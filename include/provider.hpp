#pragma once

#include <curl/curl.h>

#include <string>
#include <vector>
#include <optional>
#include <functional>
#include <mutex>



namespace firshell {

enum class SearchType {
    OpenSearch, DuckDuckGo, YouTube, NixPackages, GitHub
};

struct SearchQuery {
    SearchType type;
    std::string text;
    std::string suggestionsUrl;
};

struct SearchEngine {
    SearchType type;
    std::string prefix;
    std::string name;
    std::string url;
    std::string suggestionsUrl;
};


class CurlProvider {
public:
    CurlProvider();
    ~CurlProvider();
    CurlProvider(const CurlProvider&) = delete;
    CurlProvider& operator=(const CurlProvider&) = delete;

    std::optional<std::string> query(const std::string& url,
                                    const std::function<bool()>& cancelled = {});

private:
    static size_t WriteCallback(void* contents, size_t size, size_t nmemb, void* userp);

    CURL* curl_;
};


class SearchProvider {
public:

    std::vector<std::string> fetch(const SearchQuery& query,
                                   const std::function<bool()>& cancelled = {});


private:
    CurlProvider curl_{};
    std::mutex mutex_;

};




}
