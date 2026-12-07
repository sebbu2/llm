#pragma once
#include <string>
#include <vector>
#include <cstdint>
#include <cctype>
#include "RegexEngineCatalog.hpp"

enum class PolicyAction {
    Allow = 0,
    Warn = 1,
    Disable = 2
};

struct PolicySettings {
    PolicyAction lookahead = PolicyAction::Warn;
    PolicyAction lookbehind = PolicyAction::Warn;
    PolicyAction recursion = PolicyAction::Disable;
    PolicyAction backreference = PolicyAction::Allow;
    PolicyAction nestedQuantifier = PolicyAction::Warn;
    uint32_t maxTraceSteps = 25000;
};

struct PolicyFinding {
    PolicyAction action;
    size_t offset;
    size_t length;
    std::string category;
    std::string detail;
};

class RegexPolicyGuard {
public:
    static std::vector<PolicyFinding> evaluate(
        const std::string& pattern,
        const FlavorSpec& flavor,
        const PolicySettings& settings,
        bool& blocked)
    {
        std::vector<PolicyFinding> findings;
        blocked = false;

        auto record = [&](PolicyAction act, size_t off, size_t len, const char* cat, const char* msg) {
            if (act == PolicyAction::Allow) return;
            if (act == PolicyAction::Disable) blocked = true;
            findings.push_back({act, off, len, cat, msg});
        };

        bool inClass = false;
        std::vector<bool> groupQuantified;

        for (size_t i = 0; i < pattern.size(); ++i) {
            char c = pattern[i];

            if (c == '\\') {
                if (i + 1 < pattern.size()) {
                    char n = pattern[i + 1];
                    if (!flavor.posixBreSyntax && (n >= '1' && n <= '9')) {
                        PolicyAction act = flavor.supportsBackreferences ? settings.backreference : PolicyAction::Disable;
                        record(act, i, 2, "Backreference",
                               flavor.supportsBackreferences
                                   ? "Backreference requires backtracking beyond regular languages."
                                   : "Selected flavor does not support backreferences.");
                    } else if (!inClass && !groupQuantified.empty() &&
                               (n == 'd' || n == 'D' || n == 'w' || n == 'W' || n == 's' || n == 'S')) {
                        groupQuantified.back() = true;
                    }
                    ++i;
                }
                continue;
            }

            if (c == '[' && !inClass) {
                inClass = true;
                continue;
            }
            if (c == ']' && inClass) {
                inClass = false;
                if (!groupQuantified.empty()) groupQuantified.back() = true;
                continue;
            }
            if (inClass) continue;

            if (c == '(') {
                groupQuantified.push_back(false);
                if (i + 1 < pattern.size() && pattern[i + 1] == '?') {
                    if (pattern.compare(i, 3, "(?=") == 0 || pattern.compare(i, 3, "(?!") == 0) {
                        PolicyAction act = flavor.supportsLookahead ? settings.lookahead : PolicyAction::Disable;
                        record(act, i, 3, "Lookahead",
                               flavor.supportsLookahead
                                   ? "Lookahead assertion inspects ahead without consuming input."
                                   : "Selected flavor does not support lookahead assertions.");
                    } else if (pattern.compare(i, 4, "(?<=") == 0 || pattern.compare(i, 4, "(?<!") == 0) {
                        PolicyAction act = flavor.supportsLookbehind ? settings.lookbehind : PolicyAction::Disable;
                        record(act, i, 4, "Lookbehind",
                               flavor.supportsLookbehind
                                   ? "Lookbehind assertion scans backwards from cursor."
                                   : "Selected flavor does not support lookbehind assertions.");
                    } else if (pattern.compare(i, 3, "(?R") == 0 || pattern.compare(i, 3, "(?0") == 0 ||
                               (i + 2 < pattern.size() &&
                                (std::isdigit(static_cast<unsigned char>(pattern[i + 2])) || pattern[i + 2] == '&'))) {
                        PolicyAction act = flavor.supportsRecursion ? settings.recursion : PolicyAction::Disable;
                        record(act, i, 3, "Recursion",
                               flavor.supportsRecursion
                                   ? "Recursive/subroutine call can cause deep call stacks."
                                   : "Selected flavor does not support regex recursion.");
                    }
                }
            } else if (c == ')') {
                bool hadQuant = !groupQuantified.empty() && groupQuantified.back();
                if (!groupQuantified.empty()) groupQuantified.pop_back();

                if (i + 1 < pattern.size()) {
                    char next = pattern[i + 1];
                    if (next == '+' || next == '*' || next == '{') {
                        if (hadQuant) {
                            record(settings.nestedQuantifier, i, 2, "Nested Quantifier",
                                   "Quantified group contains a quantified subexpression (potential ReDoS).");
                        }
                        if (!groupQuantified.empty()) groupQuantified.back() = true;
                    }
                }
            } else if (c == '+' || c == '*' || c == '?' || c == '{') {
                if (!groupQuantified.empty()) groupQuantified.back() = true;
            } else if (c == '.') {
                if (!groupQuantified.empty()) groupQuantified.back() = true;
            }
        }

        return findings;
    }
};
