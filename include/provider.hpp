#pragma once

#include "parser/duck.hpp"
#include <curl/curl.h>

#include <memory>
#include <string>
#include <vector>
#include <array>
#include <optional>



namespace bthistle {

struct SearchEngine {
    std::string prefix;
    std::string name;
    std::string url;
};


class CurlProvider {
public:
    CurlProvider();
    ~CurlProvider();

    std::optional<std::string> query(const std::string& url);

private:
    static size_t WriteCallback(void* contents, size_t size, size_t nmemb, void* userp);

    CURL* curl_;
};


class SearchProvider {
public:

    std::vector<std::string> fetch(const std::string& query);


private:
    std::unique_ptr<DuckParser> duck_ = nullptr;

    CurlProvider curl_;

};




}