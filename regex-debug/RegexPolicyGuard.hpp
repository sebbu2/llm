#pragma once
#include <string>
#include <vector>
#include <cstdint>

enum class FeatureFlag : uint32_t {
    None               = 0,
    Lookahead          = 1 << 0, // (?=...) (?!...)
    Lookbehind         = 1 << 1, // (?<=...) (?<!...)
    Recursion          = 1 << 2, // (?R) (?0) (?1) (?&name)
    Backreference      = 1 << 3, // \1 \k<name> \g{1}
    NestedQuantifier   = 1 << 4, // (a+)+ (a*)* (a|aa)+
    BacktrackControl   = 1 << 5, // (*PRUNE) (*SKIP) (*FAIL) (*COMMIT)
    CalloutOrCode      = 1 << 6  // (?C...) (?{...})
};

inline FeatureFlag operator|(FeatureFlag a, FeatureFlag b) {
    return static_cast<FeatureFlag>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}
inline bool hasFlag(FeatureFlag mask, FeatureFlag f) {
    return (static_cast<uint32_t>(mask) & static_cast<uint32_t>(f)) != 0;
}

enum class PolicyAction { Allow, Warn, Disable };

struct PolicyConfig {
    PolicyAction lookahead        = PolicyAction::Warn;
    PolicyAction lookbehind       = PolicyAction::Warn;
    PolicyAction recursion        = PolicyAction::Disable;
    PolicyAction backreference    = PolicyAction::Allow;
    PolicyAction nestedQuantifier = PolicyAction::Warn;
    PolicyAction backtrackControl = PolicyAction::Warn;
    uint32_t     maxMatchSteps    = 10000; // Hard limit against catastrophic backtracking
};

struct PolicyDiagnostic {
    FeatureFlag flag;
    PolicyAction action;
    size_t offset;
    size_t length;
    std::string message;
};

class RegexPolicyGuard {
public:
    static std::vector<PolicyDiagnostic> analyze(const std::string& pattern, const PolicyConfig& cfg, bool& blocked) {
        std::vector<PolicyDiagnostic> diags;
        blocked = false;
        bool inCharClass = false;
        int groupDepth = 0;
        std::vector<bool> groupHasQuantifier;

        auto emit = [&](FeatureFlag f, PolicyAction act, size_t pos, size_t len, const std::string& msg) {
            if (act == PolicyAction::Allow) return;
            if (act == PolicyAction::Disable) blocked = true;
            diags.push_back({f, act, pos, len, msg});
        };

        for (size_t i = 0; i < pattern.size(); ++i) {
            char c = pattern[i];
            if (c == '\\') {
                if (i + 1 < pattern.size()) {
                    char next = pattern[i + 1];
                    if (next >= '1' && next <= '9') {
                        emit(FeatureFlag::Backreference, cfg.backreference, i, 2,
                             "Numeric backreference forces non-regular backtracking.");
                    } else if (next == 'k' || next == 'g') {
                        emit(FeatureFlag::Backreference, cfg.backreference, i, 2,
                             "Named/relative backreference or subroutine call.");
                    }
                    ++i;
                }
                continue;
            }
            if (c == '[' && !inCharClass) { inCharClass = true; continue; }
            if (c == ']' && inCharClass)  { inCharClass = false; continue; }
            if (inCharClass) continue;

            if (c == '(') {
                ++groupDepth;
                groupHasQuantifier.push_back(false);
                if (i + 1 < pattern.size() && pattern[i + 1] == '?') {
                    // Inspect group modifier
                    if (pattern.compare(i, 3, "(?=") == 0 || pattern.compare(i, 3, "(?!") == 0) {
                        emit(FeatureFlag::Lookahead, cfg.lookahead, i, 3, "Lookahead assertion.");
                    } else if (pattern.compare(i, 4, "(?<=") == 0 || pattern.compare(i, 4, "(?<!") == 0) {
                        emit(FeatureFlag::Lookbehind, cfg.lookbehind, i, 4, "Lookbehind assertion.");
                    } else if (pattern.compare(i, 3, "(?R") == 0 || pattern.compare(i, 3, "(?0") == 0 ||
                               (i + 2 < pattern.size() && (std::isdigit(static_cast<unsigned char>(pattern[i + 2])) || pattern[i + 2] == '&'))) {
                        emit(FeatureFlag::Recursion, cfg.recursion, i, 3, "Recursive pattern / subroutine call.");
                    }
                } else if (i + 1 < pattern.size() && pattern[i + 1] == '*') {
                    emit(FeatureFlag::BacktrackControl, cfg.backtrackControl, i, 2, "Backtracking control verb (*...).");
                }
            } else if (c == ')') {
                bool innerQuant = !groupHasQuantifier.empty() && groupHasQuantifier.back();
                if (!groupHasQuantifier.empty()) groupHasQuantifier.pop_back();
                if (groupDepth > 0) --groupDepth;

                // Check if closing group is immediately followed by an unbounded quantifier
                if (i + 1 < pattern.size() && (pattern[i + 1] == '+' || pattern[i + 1] == '*' || pattern[i + 1] == '{')) {
                    if (innerQuant) {
                        emit(FeatureFlag::NestedQuantifier, cfg.nestedQuantifier, i, 2,
                             "Nested quantifier on group (potential catastrophic backtracking / ReDoS).");
                    }
                    if (!groupHasQuantifier.empty()) groupHasQuantifier.back() = true;
                }
            } else if ((c == '+' || c == '*' || c == '?') && !groupHasQuantifier.empty()) {
                groupHasQuantifier.back() = true;
            }
        }
        return diags;
    }
};
