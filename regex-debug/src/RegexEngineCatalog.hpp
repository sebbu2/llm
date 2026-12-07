#pragma once
#include <string>
#include <vector>
#include <cstdint>

enum class RegexFlavor {
    PCRE2,
    PCRE_Legacy,
    JavaScript,
    Python,
    Go_RE2,
    Java,
    DotNet,
    Rust,
    POSIX_ERE,
    POSIX_BRE,
    PHP_Ereg
};

struct ModifierDef {
    char flag;
    const char* name;
    const char* description;
    uint32_t bit;
};

enum ModifierBit : uint32_t {
    MOD_GLOBAL      = 1u << 0,  // g: all matches
    MOD_CASELESS    = 1u << 1,  // i: case-insensitive
    MOD_MULTILINE   = 1u << 2,  // m: ^/$ per line
    MOD_DOTALL      = 1u << 3,  // s: . matches \n
    MOD_EXTENDED    = 1u << 4,  // x / verbose whitespace & # comments
    MOD_UNICODE     = 1u << 5,  // u / U / Unicode property support
    MOD_STICKY      = 1u << 6,  // y: sticky at lastIndex (JS)
    MOD_INDICES     = 1u << 7,  // d: match indices / capture spans (JS)
    MOD_UNGREEDY    = 1u << 8,  // U: invert greedy/lazy (PCRE)
    MOD_DUPNAMES    = 1u << 9,  // J: allow duplicate named groups (PCRE)
    MOD_ANCHORED    = 1u << 10, // A: anchor to start (PCRE)
    MOD_DOLLAR_END  = 1u << 11, // D: $ only at very end (PCRE)
    MOD_ASCII_ONLY  = 1u << 12  // a: ASCII-only \w,\d,\s (Python/Rust)
};

struct FlavorSpec {
    RegexFlavor flavor;
    const char* id;
    const char* displayName;
    bool supportsLookahead;
    bool supportsLookbehind;
    bool supportsBackreferences;
    bool supportsRecursion;
    bool posixBreSyntax;
    bool posixEreLongestLeftmost;
    bool nullTerminatesSubject;
    std::vector<ModifierDef> modifiers;
};

inline const std::vector<FlavorSpec>& getAllFlavors() {
    static const std::vector<FlavorSpec> specs = {
        {
            RegexFlavor::PCRE2, "pcre2", "PCRE2",
            true, true, true, true, false, false, false,
            {
                {'g', "Global", "Find all matches", MOD_GLOBAL},
                {'i', "Case-insensitive", "Ignore case", MOD_CASELESS},
                {'m', "Multiline", "^ and $ match line boundaries", MOD_MULTILINE},
                {'s', "Dot-all", ". matches newline", MOD_DOTALL},
                {'x', "Extended", "Ignore unescaped whitespace and # comments", MOD_EXTENDED},
                {'u', "UTF/UCP", "Unicode mode and properties", MOD_UNICODE},
                {'U', "Ungreedy", "Swap greedy and lazy quantifiers", MOD_UNGREEDY},
                {'J', "Dup names", "Allow duplicate group names", MOD_DUPNAMES},
                {'A', "Anchored", "Anchor match to start position", MOD_ANCHORED},
                {'D', "Dollar endonly", "$ matches only end of subject", MOD_DOLLAR_END}
            }
        },
        {
            RegexFlavor::PCRE_Legacy, "pcre", "PCRE (Legacy)",
            true, true, true, true, false, false, false,
            {
                {'g', "Global", "Find all matches", MOD_GLOBAL},
                {'i', "Case-insensitive", "Ignore case", MOD_CASELESS},
                {'m', "Multiline", "^ and $ match line boundaries", MOD_MULTILINE},
                {'s', "Dot-all", ". matches newline", MOD_DOTALL},
                {'x', "Extended", "Extended whitespace/comments", MOD_EXTENDED},
                {'U', "Ungreedy", "Swap greedy and lazy quantifiers", MOD_UNGREEDY}
            }
        },
        {
            RegexFlavor::JavaScript, "js", "JavaScript (ECMAScript)",
            true, true, true, false, false, false, false,
            {
                {'g', "Global", "Find all matches", MOD_GLOBAL},
                {'i', "Ignore case", "Case-insensitive matching", MOD_CASELESS},
                {'m', "Multiline", "^ and $ match line start/end", MOD_MULTILINE},
                {'s', "DotAll", ". matches any character including line terminators", MOD_DOTALL},
                {'u', "Unicode", "Full Unicode code point mode", MOD_UNICODE},
                {'y', "Sticky", "Match only from target index", MOD_STICKY},
                {'d', "HasIndices", "Track start/end indices for captures", MOD_INDICES}
            }
        },
        {
            RegexFlavor::Python, "python", "Python (re)",
            true, true, true, false, false, false, false,
            {
                {'g', "Global (finditer)", "Find all non-overlapping matches", MOD_GLOBAL},
                {'i', "IGNORECASE", "Case-insensitive matching", MOD_CASELESS},
                {'m', "MULTILINE", "^ and $ match each line", MOD_MULTILINE},
                {'s', "DOTALL", ". matches any character including \\n", MOD_DOTALL},
                {'x', "VERBOSE", "Ignore whitespace and # comments", MOD_EXTENDED},
                {'a', "ASCII", "ASCII-only \\w, \\W, \\b, \\B, \\d, \\D, \\s, \\S", MOD_ASCII_ONLY}
            }
        },
        {
            RegexFlavor::Go_RE2, "go", "Go (RE2)",
            false, false, false, false, false, false, false,
            {
                {'g', "All matches", "Find all matches", MOD_GLOBAL},
                {'i', "Case-insensitive (?i)", "Case-insensitive matching", MOD_CASELESS},
                {'m', "Multiline (?m)", "^/$ match line boundaries", MOD_MULTILINE},
                {'s', "Dot-all (?s)", ". matches \\n", MOD_DOTALL}
            }
        },
        {
            RegexFlavor::Java, "java", "Java (java.util.regex)",
            true, true, true, false, false, false, false,
            {
                {'g', "Global (find loop)", "Find subsequent matches", MOD_GLOBAL},
                {'i', "CASE_INSENSITIVE", "ASCII/Unicode case folding", MOD_CASELESS},
                {'m', "MULTILINE", "^/$ line boundaries", MOD_MULTILINE},
                {'s', "DOTALL", ". matches line terminators", MOD_DOTALL},
                {'x', "COMMENTS", "Whitespace and # comments", MOD_EXTENDED},
                {'u', "UNICODE_CASE", "Unicode-aware case folding", MOD_UNICODE}
            }
        },
        {
            RegexFlavor::DotNet, "dotnet", ".NET (System.Text.RegularExpressions)",
            true, true, true, false, false, false, false,
            {
                {'g', "Global (Matches)", "Find all matches", MOD_GLOBAL},
                {'i', "IgnoreCase", "Case-insensitive matching", MOD_CASELESS},
                {'m', "Multiline", "^/$ match line boundaries", MOD_MULTILINE},
                {'s', "Singleline", ". matches every character including \\n", MOD_DOTALL},
                {'x', "IgnorePatternWhitespace", "Unescaped whitespace and # comments", MOD_EXTENDED}
            }
        },
        {
            RegexFlavor::Rust, "rust", "Rust (regex)",
            false, false, false, false, false, false, false,
            {
                {'g', "Global (find_iter)", "Find all non-overlapping matches", MOD_GLOBAL},
                {'i', "Case-insensitive (?i)", "Case-insensitive matching", MOD_CASELESS},
                {'m', "Multi-line (?m)", "^/$ match line boundaries", MOD_MULTILINE},
                {'s', "Dot matches new line (?s)", ". matches \\n", MOD_DOTALL},
                {'x', "Ignore whitespace (?x)", "Ignore whitespace and # comments", MOD_EXTENDED},
                {'U', "Swap greed (?U)", "Swap greedy and lazy quantifiers", MOD_UNGREEDY}
            }
        },
        {
            RegexFlavor::POSIX_ERE, "posix_ere", "POSIX ERE (grep -E)",
            false, false, false, false, false, true, false,
            {
                {'g', "Global", "Find all matches", MOD_GLOBAL},
                {'i', "Ignore case (-i)", "Case-insensitive matching", MOD_CASELESS},
                {'m', "Multiline", "^/$ per line", MOD_MULTILINE}
            }
        },
        {
            RegexFlavor::POSIX_BRE, "posix_bre", "POSIX BRE (grep)",
            false, false, false, false, true, true, false,
            {
                {'g', "Global", "Find all matches", MOD_GLOBAL},
                {'i', "Ignore case (-i)", "Case-insensitive matching", MOD_CASELESS},
                {'m', "Multiline", "^/$ per line", MOD_MULTILINE}
            }
        },
        {
            RegexFlavor::PHP_Ereg, "php_ereg", "PHP ereg (Legacy POSIX ERE)",
            false, false, false, false, false, true, true,
            {
                {'g', "Global", "Find all matches", MOD_GLOBAL},
                {'i', "eregi (case-insensitive)", "Case-insensitive matching", MOD_CASELESS},
                {'m', "Multiline", "^/$ per line", MOD_MULTILINE}
            }
        }
    };
    return specs;
}
