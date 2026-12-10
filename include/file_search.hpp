#pragma once


#include <string>
#include <vector>


namespace firshell {

enum class SearchAlgorithms{
    Exact,
    SubString,
    ApproximateSubsequenceMatching,
    Levenshtein
};



struct ApplicationMetadata {
    // Identification
    std::string id;
    std::string desktopFilePath; //

    // Display
    std::string name;
    std::string genericName;
    std::string description;
    std::string icon;

    // Execution
    std::string executable;
    std::string commandLine;
    bool terminal = false; //

    // Search
    std::vector<std::string> keywords{};
    std::vector<std::string> categories{};
};


class AppSearcher {
public:
    AppSearcher();

    std::vector<ApplicationMetadata> searchApp(const std::string& query, SearchAlgorithms alg = SearchAlgorithms::Exact);


private:
    void getApplications();

    static std::string safeString(const char* str) { return str? str : ""; }

    std::vector<ApplicationMetadata> apps_;

    bool exact(const std::string& s1, const std::string& s2);
    std::vector<ApplicationMetadata> exactMatch(const std::string& s);
    std::vector<ApplicationMetadata> subStringMatch(const std::string& s);
    std::vector<ApplicationMetadata> subSequenceMatch(const std::string& s);
    std::vector<ApplicationMetadata> levenshteinMatch(const std::string& s);

};

}