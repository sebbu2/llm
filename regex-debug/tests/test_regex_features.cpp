#include <iostream>
#include <string>
#include <vector>
#include <cassert>

#include "RegexEngineCatalog.hpp"
#include "RegexPolicyGuard.hpp"
#include "InstrumentedNfaTracer.hpp"

namespace {

struct TestCase {
    std::string name;
    RegexFlavor flavor;
    uint32_t modifiers;
    std::string pattern;
    std::string subject;
    bool expectMatch;
    size_t expectedMatchCount;
    bool expectBlockedByPolicy;
};

const FlavorSpec& findFlavor(RegexFlavor f) {
    for (const auto& spec : getAllFlavors()) {
        if (spec.flavor == f) return spec;
    }
    std::abort();
}

bool runSingleTest(const TestCase& tc) {
    const FlavorSpec& spec = findFlavor(tc.flavor);
    PolicySettings policy;
    policy.lookahead        = PolicyAction::Allow;
    policy.lookbehind       = PolicyAction::Allow;
    policy.recursion        = PolicyAction::Allow;
    policy.backreference    = PolicyAction::Allow;
    policy.nestedQuantifier = PolicyAction::Allow;
    policy.maxTraceSteps    = 25000;

    bool blocked = false;
    (void)RegexPolicyGuard::evaluate(tc.pattern, spec, policy, blocked);
    if (blocked != tc.expectBlockedByPolicy) {
        std::cerr << "[FAIL] " << tc.name << ": expected blocked=" << tc.expectBlockedByPolicy
                  << ", got " << blocked << "\n";
        return false;
    }
    if (blocked) {
        std::cout << "[PASS] " << tc.name << " (blocked as expected)\n";
        return true;
    }

    TraceResult res = InstrumentedNfaTracer::trace(
        tc.pattern, tc.subject, spec, tc.modifiers, policy.maxTraceSteps);

    if (!res.ok) {
        std::cerr << "[FAIL] " << tc.name << ": tracer error: " << res.error << "\n";
        return false;
    }

    bool matched = !res.matches.empty();
    if (matched != tc.expectMatch) {
        std::cerr << "[FAIL] " << tc.name << ": expected match=" << tc.expectMatch
                  << ", got " << matched << "\n";
        return false;
    }

    if (tc.expectedMatchCount > 0 && res.matches.size() != tc.expectedMatchCount) {
        std::cerr << "[FAIL] " << tc.name << ": expected matchCount=" << tc.expectedMatchCount
                  << ", got " << res.matches.size() << "\n";
        return false;
    }

    std::cout << "[PASS] " << tc.name << " (steps=" << res.frames.size()
              << ", matches=" << res.matches.size() << ")\n";
    return true;
}

} // namespace

int main() {
    std::vector<TestCase> suite = {
        // 1. PCRE2 & PCRE Legacy: lookahead, lookbehind, backreference, named group
        {
            "PCRE2 lookahead + backreference + named group",
            RegexFlavor::PCRE2, MOD_CASELESS,
            R"((?<tag>[a-z]+)-\1(?=\d))",
            "ID: foo-FOO3!",
            true, 1, false
        },
        {
            "PCRE Legacy positive lookbehind",
            RegexFlavor::PCRE_Legacy, 0,
            R"((?<=v)\d+)",
            "version v42",
            true, 1, false
        },

        // 2. JavaScript & Python: modifiers and groups
        {
            "JS global + case-insensitive + dotall",
            RegexFlavor::JavaScript, MOD_GLOBAL | MOD_CASELESS | MOD_DOTALL,
            R"(start.end)",
            "START\nEND and startXend",
            true, 2, false
        },
        {
            "Python multiline ^ and $ with global",
            RegexFlavor::Python, MOD_GLOBAL | MOD_MULTILINE,
            R"(^\d+$)",
            "100\nabc\n200",
            true, 2, false
        },

        // 3. Go (RE2) & Rust: standard quantifiers and counted {m,n}
        // "a aa aaa aaaa aaaaa" has 4 runs of 2..4 'a's: "aa", "aaa", "aaaa", and first 4 of "aaaaa"
        {
            "Go RE2 counted quantifier {2,4}",
            RegexFlavor::Go_RE2, MOD_GLOBAL,
            R"(a{2,4})",
            "a aa aaa aaaa aaaaa",
            true, 4, false
        },
        {
            "Rust word boundary and extended whitespace",
            RegexFlavor::Rust, MOD_EXTENDED | MOD_CASELESS,
            R"(\b error _ \d+ \b)",
            "prefix ERROR_99 suffix",
            true, 1, false
        },

        // 4. Java & .NET: lazy quantifier and group captures
        {
            "Java lazy quantifier vs greedy",
            RegexFlavor::Java, 0,
            R"(<.+?>)",
            "<a><b>",
            true, 1, false
        },
        {
            ".NET global matches with ungreedy modifier U",
            RegexFlavor::DotNet, MOD_GLOBAL | MOD_UNGREEDY,
            R"(\w+)",
            "alpha beta gamma",
            true, 3, false
        },

        // 5. POSIX ERE & POSIX BRE (grep -E / grep)
        {
            "POSIX ERE alternation and plus quantifier",
            RegexFlavor::POSIX_ERE, MOD_GLOBAL,
            R"((foo|bar)+)",
            "baz foobar qux",
            true, 1, false
        },
        {
            "POSIX BRE escaped parens and literal plus",
            RegexFlavor::POSIX_BRE, 0,
            R"(\(ab\)+c)",
            "abab+c",
            true, 1, false
        },

        // 6. PHP ereg: POSIX ERE + NUL byte truncation
        {
            "PHP ereg truncates subject at NUL byte",
            RegexFlavor::PHP_Ereg, 0,
            R"(hidden)",
            std::string("visible\0hidden", 14),
            false, 0, false
        },
        {
            "PHP ereg matches before NUL byte",
            RegexFlavor::PHP_Ereg, MOD_CASELESS,
            R"(val_[0-9]+)",
            std::string("prefix val_77\0val_88", 21),
            true, 1, false
        }
    };

    int failures = 0;
    for (const auto& tc : suite) {
        if (!runSingleTest(tc)) {
            ++failures;
        }
    }

    // Policy Guard test: Disable lookahead in policy
    {
        PolicySettings strictPolicy;
        strictPolicy.lookahead = PolicyAction::Disable;
        bool blocked = false;
        auto findings = RegexPolicyGuard::evaluate(
            R"(\w+(?=\d))", findFlavor(RegexFlavor::PCRE2), strictPolicy, blocked);
        if (!blocked || findings.empty()) {
            std::cerr << "[FAIL] Policy Guard disable lookahead test\n";
            ++failures;
        } else {
            std::cout << "[PASS] Policy Guard disable lookahead test\n";
        }
    }

    if (failures > 0) {
        std::cerr << "Total failures: " << failures << "\n";
        return 1;
    }
    std::cout << "All " << suite.size() + 1 << " tests passed.\n";
    return 0;
}
