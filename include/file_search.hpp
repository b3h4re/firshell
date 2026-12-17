#pragma once


#include <sentencepiece_processor.h>
#include <unordered_map>
#include <unordered_set>
#include <string>
#include <variant>
#include <vector>
#include <array>
#include <cstddef>


namespace firshell {

enum class SearchAlgorithms{
    Exact,
    SubString,
    ApproximateSubsequenceMatching,
    Levenshtein,
    Tokenizer,
    FirChoice,
    FuzzyvV1
};


struct FzfConstants {
    // trainable
    constexpr static double ALPHA  = 0.81351800621376880;
    constexpr static double BETA   = 0.12393919426443945;
    constexpr static double GAMMA  = 0.62856881159633740;
    constexpr static double LAMBDA = 0.27674958550759330;
    constexpr static double ETA    = 0.25190826536742150;
    constexpr static double RHO    = 0.06762786209619243;
    constexpr static double Q      = 1.68561363841166180;
    constexpr static double KAPPA  = 0.49393911857214980;
    constexpr static double SIGMA_PX = 83.21833944851159;
    constexpr static double TAU    = 2.88962580158974220;
    constexpr static double XI_EDIT = 1.2766606179685431;

    // fixed
    constexpr static double SAME_KEY_FACTOR = 0.8;
    constexpr static double CROSS_SCRIPT_FACTOR = 0.0;
    constexpr static std::size_t MIN_PREFIX_CHARS = 3;
    static_assert(Q > 0.0 && SIGMA_PX > 0.0);
};

constexpr std::array<char, 9> SEPARATOR_SYMBOLS = {' ', '_', '-', '/', '.', ',', ':', '\t', '\\'};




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
    using CompDist = float(*)(const std::string&, const std::string&, int flag);
    using CompScore = float(*)(const std::string&, const std::string&);

    struct FirChoiceField;
    using CompScoreToken = float (*)(const FirChoiceField&, const std::string&,  const std::unordered_set<int>&);
    struct IndexedSearch {};
    using CompVariant = std::variant<CompBool, CompDist, CompScoreToken, IndexedSearch, CompScore>;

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
    std::vector<std::vector<FirChoiceField>> firChoiceCache_;
    bool firChoiceReady_ = false;

    std::vector<int> tokenize(const std::string& text) const;
    void loadTokenizer();
    void cacheFirChoice();
    void indexTokens();

    std::vector<std::pair<float, int>> matchVar(const std::string& s, CompVariant comp);
    std::vector<std::pair<float, int>> match(const std::string& query, CompScoreToken score);
    std::vector<std::pair<float, int>> match(const std::string& query, IndexedSearch);
    std::vector<std::pair<float, int>> match(const std::string& s, CompBool matchFunc);
    std::vector<std::pair<float, int>> match(const std::string& s, CompDist distance);
    std::vector<std::pair<float, int>> match(const std::string& s, CompScore score);


    static bool exact(const std::string& s1, const std::string& s2);
    static bool substring(const std::string& s1, const std::string& s2);
    static bool subsequence(const std::string& s1, const std::string& s2);
    static float levenshtein(const std::string& s1, const std::string& s2, int flag=0);
    static float firchoice(const FirChoiceField& field, const std::string& query, const std::unordered_set<int>& queryTokens);
    static float scoreFuzzyV1(const std::string& s1, const std::string& s2);

};

}
