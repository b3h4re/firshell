#pragma once


#include <functional>
#include <sentencepiece_processor.h>
#include <unordered_map>
#include <unordered_set>
#include <string>
#include <variant>
#include <vector>


namespace firshell {

enum class SearchAlgorithms{
    Exact,
    SubString,
    ApproximateSubsequenceMatching,
    Levenshtein,
    Tokenizer,
    FirChoice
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


    inline static const std::unordered_map<
        std::string, std::string ApplicationMetadata::*
    > mapping = {
        {"id", &ApplicationMetadata::id},
        {"desktopFilePath", &ApplicationMetadata::desktopFilePath},

        {"name", &ApplicationMetadata::name},
        {"genericName", &ApplicationMetadata::genericName},
        {"description", &ApplicationMetadata::description},
        {"icon", &ApplicationMetadata::icon},

        {"executable", &ApplicationMetadata::executable},
        {"commandLine", &ApplicationMetadata::commandLine}
    };

};


class AppSearcher {
public:
    AppSearcher();

    std::vector<std::pair<float, int>> searchApp(const std::string& query, SearchAlgorithms alg = SearchAlgorithms::Exact);

    const std::vector<ApplicationMetadata>& apps() const { return apps_; }

private:
    using CompBool = bool(*)(const std::string&, const std::string&);
    using CompFloat = float(*)(const std::string&, const std::string&);

    using CompVariant = std::variant<CompBool, CompFloat>;

    void getApplications();

    static std::string safeString(const char* str);
    static std::string safeString(const std::string& str);

    std::vector<ApplicationMetadata> apps_;
    sentencepiece::SentencePieceProcessor tokenizer_;
    bool tokenizerReady_ = false;
    bool tokenizerModelReady_ = false;
    std::unordered_map<int, std::vector<std::pair<float, int>>> tokenPostings_;

    struct FirChoiceField {
        std::string text;
        std::unordered_set<int> tokens;
        float weight = 0.0f;
    };
    struct FirChoiceApplication {
        std::vector<FirChoiceField> fields;
        std::vector<FirChoiceField> keywords;
        std::vector<FirChoiceField> categories;
    };
    std::vector<FirChoiceApplication> firChoiceCache_;
    bool firChoiceReady_ = false;

    std::vector<int> tokenize(const std::string& text) const;
    void loadTokenizer();
    void cacheFirChoice();
    std::vector<std::pair<float, int>> firChoiceSearch(const std::string& query);
    void indexTokens();
    std::vector<std::pair<float, int>> tokenizerSearch(const std::string& query);

    std::vector<std::pair<float, int>> matchVar(const std::string& s, CompVariant comp);

    std::vector<std::pair<float, int>> match(const std::string& s, CompBool matchFunc);
    std::vector<std::pair<float, int>> match(const std::string& s, CompFloat matchFunc);

    std::vector<std::pair<float, int>> matchScores(
        const std::string& s, const std::function<float(const std::string&, const std::string&)>& score,
        bool similarity);

    static bool exact(const std::string& s1, const std::string& s2);
    static bool substring(const std::string& s1, const std::string& s2);
    static bool subsequence(const std::string& s1, const std::string& s2);
    static float levenshtein(const std::string& s1, const std::string& s2);
    float firchoice(const FirChoiceField& field, const std::string& query,
                    const std::unordered_set<int>& queryTokens);

};

}
