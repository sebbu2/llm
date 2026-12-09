#pragma once
#include <string>
#include <vector>
#include <utility>
#include <unordered_map>
#include <cstdint>
#include <cctype>
#include <algorithm>
#include "RegexEngineCatalog.hpp"

#ifdef HAS_LIBPCRE2
#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#endif

enum class NfaOpKind {
    CharLiteral,
    AnyChar,
    CharClass,
    AnchorStart,        // ^
    AnchorEnd,          // $
    AnchorSubjectStart, // \A
    AnchorPrevMatch,    // \G
    ResetMatchStart,    // \K
    NewlineSeq,         // \R
    AnchorEndAbs,       // \z / \Z
    WordBoundary,       // \b / \B
    Backref,            // \1..\9, \k<name>, (?P=name), \g{...}
    SubroutineCall,     // (?R), (?0), (?1), (?&name), (?P>name)
    ConditionalBranch,  // (?(cond)yes|no)
    AtomicEnter,        // (?>...) or possessive quantifier enter
    AtomicExit,         // (?>...) or possessive quantifier commit
    VerbAction,         // (*PRUNE), (*SKIP), (*FAIL), (*F), (*THEN), (*COMMIT), (*ACCEPT), (*MARK:name)
    Split,              // (targetA, targetB)
    SaveStart,          // capture group start
    SaveEnd,            // capture group end
    LookaheadPos,       // (?=...)
    LookaheadNeg,       // (?!...)
    LookbehindPos,      // (?<=...)
    LookbehindNeg,      // (?<!...)
    Match
};

enum class EdgeSlot {
    TargetA,
    TargetB
};

struct DanglingEdge {
    int instrPc = -1;
    EdgeSlot slot = EdgeSlot::TargetA;
};

struct NfaInstr {
    NfaOpKind kind = NfaOpKind::CharLiteral;
    char ch = '\0';
    bool negated = false;
    std::string classChars = {};
    bool shorthandDigit = false;
    bool shorthandWord = false;
    bool shorthandSpace = false;
    std::vector<std::string> unicodeProps = {};
    std::vector<std::string> negUnicodeProps = {};
    int targetA = -1;
    int targetB = -1;
    int groupIndex = 0;
    uint32_t localMods = 0;
    size_t patOffset = 0;
    size_t patLength = 1;
    std::string subPattern = {};
    std::string verbName = {};
    int condType = 0; // 1=groupNum, 2=groupName, 3=recursion, 4=lookaheadPos, 5=lookaheadNeg, 6=lookbehindPos, 7=lookbehindNeg
};

struct TraceFrame {
    uint32_t step = 0;
    int pc = 0;
    size_t patOffset = 0;
    size_t patLength = 1;
    size_t subjStart = 0;
    size_t subjPos = 0;
    bool consumedChar = false;
    bool isBacktrack = false;
    bool matchedHere = false;
    int callDepth = 0;
    std::string markName;
    std::string actionDesc;
    std::vector<int> activePcs;
    std::vector<std::pair<size_t, size_t>> captures; // index 0 = $0, 1..N = groups
};

struct MatchSpan {
    size_t start = 0;
    size_t end = 0;
    std::string mark;
    std::vector<std::pair<size_t, size_t>> groups; // index 0 = $0, 1..N = groups
};

struct TraceResult {
    bool ok = false;
    bool truncated = false;
    bool usedNativePcre2 = false;
    std::string error;
    std::vector<TraceFrame> frames;
    std::vector<MatchSpan> matches;
    std::unordered_map<std::string, int> groupNames;
    std::unordered_map<std::string, std::vector<int>> allGroupNames;
};

[[maybe_unused]] static uint32_t applyInlineFlagDiff(uint32_t baseMods, uint32_t setMask, uint32_t clearMask) {
    return (baseMods | setMask) & ~clearMask;
}

class InstrumentedNfaTracer {
public:
    static TraceResult trace(
        const std::string& rawPattern,
        const std::string& rawSubject,
        const FlavorSpec& flavor,
        uint32_t modifiers,
        uint32_t maxSteps,
        bool traceAllAttempts = false)
    {
        TraceResult res;
        std::string subject = rawSubject;
        if (flavor.nullTerminatesSubject) {
            size_t nul = subject.find('\0');
            if (nul != std::string::npos) subject.erase(nul);
        }

        // Mask modifiers against those supported by this flavor (plus universal engine execution flags)
        uint32_t supportedMask = MOD_GLOBAL | MOD_STICKY | MOD_ANCHORED;
        for (const auto& m : flavor.modifiers) {
            supportedMask |= m.bit;
        }
        uint32_t filteredMods = modifiers & supportedMask;

#ifdef HAS_LIBPCRE2
        if (flavor.flavor == RegexFlavor::PCRE2) {
            return runNativePcre2CalloutTrace(rawPattern, subject, filteredMods, maxSteps, traceAllAttempts);
        }
#endif

        uint32_t effectiveMods = filteredMods;
        std::string pattern = normalizeModifiersAndSyntax(rawPattern, flavor, effectiveMods, res.error);
        if (!res.error.empty()) return res;

        std::vector<NfaInstr> prog;
        int nextGroup = 1;
        size_t pos = 0;
        std::vector<DanglingEdge> openEdges;
        std::unordered_map<int, int> groupEntryPc;

        int entry = compileAlternation(pattern, pos, flavor, effectiveMods, prog, nextGroup,
                                       res.groupNames, res.allGroupNames, groupEntryPc, openEdges, res.error);
        if (!res.error.empty() || entry < 0) return res;

        if (pos < pattern.size()) {
            res.error = "Unexpected trailing character in pattern at offset " + std::to_string(pos);
            return res;
        }

        groupEntryPc[0] = entry;
        for (auto& ins : prog) {
            if (ins.kind == NfaOpKind::SubroutineCall) {
                int targetGrp = ins.groupIndex;
                if (!ins.subPattern.empty() && ins.subPattern != "R" && ins.subPattern != "0") {
                    auto it = res.groupNames.find(ins.subPattern);
                    if (it != res.groupNames.end()) targetGrp = it->second;
                }
                auto pcIt = groupEntryPc.find(targetGrp);
                if (pcIt == groupEntryPc.end()) {
                    res.error = "Unknown subroutine/recursion target in pattern";
                    return res;
                }
                ins.groupIndex = targetGrp;
                ins.targetB = pcIt->second;
            } else if (ins.kind == NfaOpKind::Backref && ins.groupIndex == 0 && !ins.subPattern.empty()) {
                auto it = res.groupNames.find(ins.subPattern);
                if (it == res.groupNames.end()) {
                    res.error = "Unknown named backreference: " + ins.subPattern;
                    return res;
                }
                ins.groupIndex = it->second;
            } else if (ins.kind == NfaOpKind::ConditionalBranch && ins.condType == 2) {
                auto it = res.groupNames.find(ins.subPattern);
                if (it == res.groupNames.end()) {
                    res.error = "Unknown conditional group name: " + ins.subPattern;
                    return res;
                }
                ins.groupIndex = it->second;
            }
        }

        int matchPc = static_cast<int>(prog.size());
        prog.push_back(NfaInstr{
            NfaOpKind::Match, '\0', false, "", false, false, false, {}, {},
            -1, -1, 0, effectiveMods, pattern.size(), 0, "", "", 0
        });
        patchEdges(prog, openEdges, matchPc);

        res.ok = true;
        int totalGroups = std::max(1, nextGroup);

        bool global = (effectiveMods & MOD_GLOBAL) != 0;
        bool sticky = (effectiveMods & MOD_STICKY) != 0;
        bool anchored = (effectiveMods & MOD_ANCHORED) != 0;

        size_t searchStart = 0;
        size_t prevMatchEnd = std::string::npos;

        while (searchStart <= subject.size()) {
            MatchSpan bestMatch;
            bestMatch.groups.assign(totalGroups, {std::string::npos, std::string::npos});
            bool foundAtPos = false;
            bool commitTriggered = false;
            size_t skipToPos = std::string::npos;

            if (flavor.posixEreLongestLeftmost) {
                foundAtPos = runLongestLeftmost(prog, matchPc, subject, searchStart, effectiveMods,
                                              totalGroups, maxSteps, res, bestMatch);
            } else {
                foundAtPos = runBacktracking(prog, entry, matchPc, subject, searchStart, prevMatchEnd,
                                             flavor, effectiveMods, totalGroups, maxSteps,
                                             res, bestMatch, commitTriggered, skipToPos);
            }

            if (res.truncated) break;

            if (foundAtPos) {
                bestMatch.groups[0] = {bestMatch.start, bestMatch.end};
                res.matches.push_back(bestMatch);
                prevMatchEnd = bestMatch.end;
                if (!traceAllAttempts && !global && !sticky) break;
                if (traceAllAttempts) {
                    ++searchStart;
                } else {
                    searchStart = (bestMatch.end > searchStart) ? bestMatch.end : searchStart + 1;
                    if (sticky) break;
                }
            } else {
                if (!traceAllAttempts && (commitTriggered || sticky || anchored)) break;
                if (!traceAllAttempts && skipToPos != std::string::npos && skipToPos > searchStart) {
                    searchStart = skipToPos;
                } else {
                    ++searchStart;
                }
            }
        }

        return res;
    }

private:
#ifdef HAS_LIBPCRE2
    static TraceResult runNativePcre2CalloutTrace(
        const std::string& pattern,
        const std::string& subject,
        uint32_t modifiers,
        uint32_t maxSteps,
        bool traceAllAttempts)
    {
        TraceResult res;
        uint32_t compileOpts = PCRE2_AUTO_CALLOUT | PCRE2_NO_START_OPTIMIZE;
        if (modifiers & MOD_CASELESS)   compileOpts |= PCRE2_CASELESS;
        if (modifiers & MOD_MULTILINE)  compileOpts |= PCRE2_MULTILINE;
        if (modifiers & MOD_DOTALL)     compileOpts |= PCRE2_DOTALL;
        if (modifiers & MOD_EXTENDED)   compileOpts |= PCRE2_EXTENDED;
        if (modifiers & MOD_UNICODE)    compileOpts |= (PCRE2_UTF | PCRE2_UCP);
        if (modifiers & MOD_UNGREEDY)   compileOpts |= PCRE2_UNGREEDY;
        if (modifiers & MOD_DUPNAMES)   compileOpts |= PCRE2_DUPNAMES;
        if (modifiers & MOD_ANCHORED)   compileOpts |= PCRE2_ANCHORED;
        if (modifiers & MOD_DOLLAR_END) compileOpts |= PCRE2_DOLLAR_ENDONLY;

        pcre2_compile_context* cctx = pcre2_compile_context_create(nullptr);
        pcre2_set_newline(cctx, PCRE2_NEWLINE_ANYCRLF);
        pcre2_set_bsr(cctx, PCRE2_BSR_ANYCRLF);
        pcre2_set_compile_extra_options(cctx, PCRE2_EXTRA_ALT_BSUX | PCRE2_EXTRA_ALLOW_SURROGATE_ESCAPES);

        int errCode = 0;
        PCRE2_SIZE errOffset = 0;
        pcre2_code* re = pcre2_compile(
            reinterpret_cast<PCRE2_SPTR>(pattern.c_str()),
            pattern.size(),
            compileOpts,
            &errCode,
            &errOffset,
            cctx
        );
        pcre2_compile_context_free(cctx);

        if (!re) {
            PCRE2_UCHAR msgBuf[256];
            pcre2_get_error_message(errCode, msgBuf, sizeof(msgBuf));
            res.error = "PCRE2 compile error at offset " + std::to_string(errOffset) + ": " +
                        reinterpret_cast<const char*>(msgBuf);
            return res;
        }

        uint32_t capCount = 0;
        pcre2_pattern_info(re, PCRE2_INFO_CAPTURECOUNT, &capCount);
        int totalGroups = static_cast<int>(capCount) + 1;

        uint32_t nameCount = 0;
        uint32_t nameEntrySize = 0;
        PCRE2_SPTR nameTable = nullptr;
        pcre2_pattern_info(re, PCRE2_INFO_NAMECOUNT, &nameCount);
        pcre2_pattern_info(re, PCRE2_INFO_NAMEENTRYSIZE, &nameEntrySize);
        pcre2_pattern_info(re, PCRE2_INFO_NAMETABLE, &nameTable);
        if (nameTable && nameCount > 0 && nameEntrySize > 2) {
            for (uint32_t i = 0; i < nameCount; ++i) {
                PCRE2_SPTR entry = nameTable + i * nameEntrySize;
                int grpNum = (static_cast<int>(entry[0]) << 8) | static_cast<int>(entry[1]);
                std::string gName(reinterpret_cast<const char*>(entry + 2));
                res.groupNames[gName] = grpNum;
                res.allGroupNames[gName].push_back(grpNum);
            }
        }

        struct CalloutCtx {
            TraceResult* out;
            uint32_t limit;
            int groups;
            size_t lastPos = 0;
            size_t lastPatPos = 0;
        } ctx{&res, maxSteps, totalGroups, 0, 0};

        pcre2_match_context* mctx = pcre2_match_context_create(nullptr);
        pcre2_set_match_limit(mctx, std::max<uint32_t>(100000u, maxSteps * 16u));
        pcre2_set_depth_limit(mctx, 10000u);
        pcre2_set_heap_limit(mctx, 65536u);

        pcre2_set_callout(mctx, [](pcre2_callout_block* cb, void* uptr) -> int {
            auto* c = static_cast<CalloutCtx*>(uptr);
            if (c->out->frames.size() >= c->limit) {
                c->out->truncated = true;
                return PCRE2_ERROR_CALLOUT;
            }

            bool flagBacktrack = (cb->callout_flags & PCRE2_CALLOUT_BACKTRACK) != 0;
            bool flagStart = (cb->callout_flags & PCRE2_CALLOUT_STARTMATCH) != 0;
            bool posBacktrack = (cb->current_position < c->lastPos) ||
                                (cb->current_position == c->lastPos &&
                                 cb->pattern_position < c->lastPatPos && !flagStart);

            TraceFrame tf;
            tf.step = static_cast<uint32_t>(c->out->frames.size());
            tf.pc = static_cast<int>(cb->callout_number);
            tf.patOffset = cb->pattern_position;
            tf.patLength = cb->next_item_length;
            tf.subjStart = cb->start_match;
            tf.subjPos = cb->current_position;
            tf.isBacktrack = flagBacktrack || posBacktrack;
            tf.consumedChar = (cb->current_position > c->lastPos);
            c->lastPos = cb->current_position;
            c->lastPatPos = cb->pattern_position;

            if (cb->mark) {
                tf.markName = reinterpret_cast<const char*>(cb->mark);
            }

            if (cb->callout_string && cb->callout_string_length > 0) {
                std::string cstr(reinterpret_cast<const char*>(cb->callout_string), cb->callout_string_length);
                tf.actionDesc = "PCRE2 callout (?C\"" + cstr + "\")";
            } else if (flagStart) {
                tf.actionDesc = "PCRE2 start attempt at offset " + std::to_string(cb->start_match);
            } else if (tf.isBacktrack) {
                tf.actionDesc = "PCRE2 backtrack to offset " + std::to_string(cb->current_position);
            } else {
                tf.actionDesc = "PCRE2 step (callout #" + std::to_string(cb->callout_number) + ")";
            }

            tf.captures.assign(c->groups, {std::string::npos, std::string::npos});
            for (int g = 0; g < c->groups; ++g) {
                PCRE2_SIZE s = cb->offset_vector[2 * g];
                PCRE2_SIZE e = cb->offset_vector[2 * g + 1];
                if (s != PCRE2_UNSET && e != PCRE2_UNSET) {
                    tf.captures[g] = {s, e};
                }
            }
            c->out->frames.push_back(std::move(tf));
            return 0;
        }, &ctx);

        pcre2_match_data* mdata = pcre2_match_data_create_from_pattern(re, nullptr);
        bool global = (modifiers & MOD_GLOBAL) != 0;
        size_t offset = 0;

        while (offset <= subject.size() && !res.truncated) {
            uint32_t matchOpts = 0;
            if (traceAllAttempts) {
                matchOpts |= PCRE2_ANCHORED;
            }

            int rc = pcre2_match(
                re,
                reinterpret_cast<PCRE2_SPTR>(subject.c_str()),
                subject.size(),
                offset,
                matchOpts,
                mdata,
                mctx
            );

            if (rc >= 0) {
                PCRE2_SIZE* ov = pcre2_get_ovector_pointer(mdata);
                MatchSpan span;
                span.start = ov[0];
                span.end = ov[1];
                PCRE2_SPTR mptr = pcre2_get_mark(mdata);
                if (mptr) span.mark = reinterpret_cast<const char*>(mptr);

                span.groups.assign(totalGroups, {std::string::npos, std::string::npos});
                for (int g = 0; g < totalGroups; ++g) {
                    if (ov[2 * g] != PCRE2_UNSET && ov[2 * g + 1] != PCRE2_UNSET) {
                        span.groups[g] = {ov[2 * g], ov[2 * g + 1]};
                    }
                }
                res.matches.push_back(std::move(span));

                if (traceAllAttempts) {
                    ++offset;
                } else {
                    if (!global) break;
                    offset = (ov[1] > offset) ? ov[1] : offset + 1;
                }
            } else {
                if (rc != PCRE2_ERROR_NOMATCH && rc != PCRE2_ERROR_CALLOUT && rc != PCRE2_ERROR_PARTIAL) {
                    PCRE2_UCHAR msgBuf[256];
                    pcre2_get_error_message(rc, msgBuf, sizeof(msgBuf));
                    res.error = "PCRE2 match error: " + std::string(reinterpret_cast<const char*>(msgBuf));
                    break;
                }
                if (traceAllAttempts) {
                    ++offset;
                } else {
                    break;
                }
            }
        }

        pcre2_match_data_free(mdata);
        pcre2_match_context_free(mctx);
        pcre2_code_free(re);

        res.usedNativePcre2 = true;
        res.ok = res.error.empty();
        return res;
    }
#endif

    struct CompiledFragment {
        int entryPc = -1;
        std::vector<DanglingEdge> exits;
    };

    struct CallFrame {
        int returnPc = 0;
        int depth = 0;
    };

    struct State {
        int pc = 0;
        size_t pos = 0;
        size_t effStart = 0;
        bool isBacktrack = false;
        int scopeTag = 0;
        int verbScopeTag = 0;
        std::string mark = {};
        std::vector<CallFrame> callStack = {};
        std::vector<std::pair<size_t, size_t>> caps = {};
        uint32_t frameMods = 0;

        State(int p, size_t sPos, size_t eStart, bool bt, int sTag, int vTag,
              std::string m, std::vector<CallFrame> cs,
              std::vector<std::pair<size_t, size_t>> c, uint32_t fMods = 0)
            : pc(p), pos(sPos), effStart(eStart), isBacktrack(bt),
              scopeTag(sTag), verbScopeTag(vTag), mark(std::move(m)),
              callStack(std::move(cs)), caps(std::move(c)), frameMods(fMods) {}
    };

    static void patchEdges(std::vector<NfaInstr>& prog, const std::vector<DanglingEdge>& edges, int targetPc) {
        for (const auto& e : edges) {
            if (e.instrPc < 0 || e.instrPc >= static_cast<int>(prog.size())) continue;
            if (e.slot == EdgeSlot::TargetA) prog[e.instrPc].targetA = targetPc;
            else prog[e.instrPc].targetB = targetPc;
        }
    }

    static bool isWordChar(char ch, uint32_t mods) {
        unsigned char uc = static_cast<unsigned char>(ch);
        (void)mods;
        return std::isalnum(uc) || ch == '_';
    }

    static bool matchUnicodeProp(const std::string& prop, char ch) {
        unsigned char uc = static_cast<unsigned char>(ch);
        if (prop == "L" || prop == "Letter") return std::isalpha(uc) != 0;
        if (prop == "Lu" || prop == "Uppercase_Letter") return std::isupper(uc) != 0;
        if (prop == "Ll" || prop == "Lowercase_Letter") return std::islower(uc) != 0;
        if (prop == "N" || prop == "Nd" || prop == "Number" || prop == "Decimal_Number") return std::isdigit(uc) != 0;
        if (prop == "Z" || prop == "Zs" || prop == "Separator" || prop == "Space_Separator") return std::isspace(uc) != 0;
        if (prop == "P" || prop == "Punctuation") return std::ispunct(uc) != 0;
        if (prop == "C" || prop == "Cc" || prop == "Control") return std::iscntrl(uc) != 0;
        if (prop == "S" || prop == "Symbol") return (ch == '$' || ch == '+' || ch == '<' || ch == '=' || ch == '>' || ch == '^' || ch == '`' || ch == '|' || ch == '~');
        if (prop == "ASCII") return uc <= 0x7F;
        if (prop == "Xan") return std::isalnum(uc) != 0;
        if (prop == "Xwd") return std::isalnum(uc) != 0 || ch == '_';
        if (prop == "Xsp") return std::isspace(uc) != 0;
        return false;
    }

    static void applyPosixClass(const std::string& name, NfaInstr& cls) {
        if (name == "digit") cls.shorthandDigit = true;
        else if (name == "space") cls.shorthandSpace = true;
        else if (name == "word") cls.shorthandWord = true;
        else if (name == "alpha") cls.classChars += "A-Za-z";
        else if (name == "alnum") cls.classChars += "0-9A-Za-z";
        else if (name == "upper") cls.classChars += "A-Z";
        else if (name == "lower") cls.classChars += "a-z";
        else if (name == "xdigit") cls.classChars += "0-9A-Fa-f";
        else if (name == "blank") cls.classChars += " \t";
        else if (name == "punct") cls.classChars += "!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~";
        else if (name == "graph") cls.classChars += "!-~";
        else if (name == "print") cls.classChars += " -~";
        else if (name == "cntrl") {
            for (int c = 0; c <= 31; ++c) cls.classChars.push_back(static_cast<char>(c));
            cls.classChars.push_back(static_cast<char>(127));
        }
    }

    static uint32_t parseHexCodepoint(const std::string& p, size_t& pos) {
        uint32_t val = 0;
        if (pos < p.size() && p[pos] == '{') {
            ++pos;
            while (pos < p.size() && p[pos] != '}') {
                char c = p[pos++];
                if (std::isdigit(static_cast<unsigned char>(c))) val = (val << 4) | (c - '0');
                else if (c >= 'a' && c <= 'f') val = (val << 4) | (c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') val = (val << 4) | (c - 'A' + 10);
            }
            if (pos < p.size() && p[pos] == '}') ++pos;
        } else {
            for (int k = 0; k < 2 && pos < p.size(); ++k) {
                char c = p[pos];
                if (std::isdigit(static_cast<unsigned char>(c))) { val = (val << 4) | (c - '0'); ++pos; }
                else if (c >= 'a' && c <= 'f') { val = (val << 4) | (c - 'a' + 10); ++pos; }
                else if (c >= 'A' && c <= 'F') { val = (val << 4) | (c - 'A' + 10); ++pos; }
                else break;
            }
        }
        return val;
    }

    static void appendUtf8(std::string& dst, uint32_t cp) {
        if (cp <= 0x7F) {
            dst.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            dst.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            dst.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            dst.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            dst.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            dst.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            dst.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    static std::string expandQuoteBlocks(const std::string& pat) {
        std::string out;
        out.reserve(pat.size());
        for (size_t i = 0; i < pat.size(); ++i) {
            if (pat[i] == '\\' && i + 1 < pat.size() && pat[i + 1] == 'Q') {
                i += 2;
                while (i < pat.size()) {
                    if (pat[i] == '\\' && i + 1 < pat.size() && pat[i + 1] == 'E') {
                        ++i;
                        break;
                    }
                    out.push_back('\\');
                    out.push_back(pat[i]);
                    ++i;
                }
            } else {
                out.push_back(pat[i]);
            }
        }
        return out;
    }

    static std::string normalizeModifiersAndSyntax(
        const std::string& pat,
        const FlavorSpec& flavor,
        uint32_t& mods,
        std::string& err)
    {
        std::string out = expandQuoteBlocks(pat);

        while (out.size() >= 3 && out[0] == '(' && out[1] == '?') {
            size_t close = out.find(')');
            if (close != std::string::npos && close > 2) {
                bool allFlags = true;
                for (size_t i = 2; i < close; ++i) {
                    char f = out[i];
                    if (f == 'i') mods |= MOD_CASELESS;
                    else if (f == 'm') mods |= MOD_MULTILINE;
                    else if (f == 's') mods |= MOD_DOTALL;
                    else if (f == 'x') mods |= MOD_EXTENDED;
                    else if (f == 'U') mods |= MOD_UNGREEDY;
                    else if (f == 'J') mods |= MOD_DUPNAMES;
                    else { allFlags = false; break; }
                }
                if (allFlags) {
                    out.erase(0, close + 1);
                    continue;
                }
            }
            break;
        }

        if (!flavor.posixBreSyntax) return out;

        std::string bre;
        bre.reserve(out.size() * 2);
        for (size_t i = 0; i < out.size(); ++i) {
            char c = out[i];
            if (c == '\\' && i + 1 < out.size()) {
                char n = out[i + 1];
                if (n == '(' || n == ')' || n == '{' || n == '}') {
                    bre.push_back(n);
                    ++i;
                    continue;
                }
            }
            if (c == '(' || c == ')' || c == '+' || c == '?' || c == '|') {
                bre.push_back('\\');
                bre.push_back(c);
            } else {
                bre.push_back(c);
            }
        }
        (void)err;
        return bre;
    }

    static bool charMatches(const NfaInstr& ins, char ch, uint32_t mods) {
        uint32_t effMods = mods | ins.localMods;
        auto fold = [&](char a) -> char {
            return (effMods & MOD_CASELESS)
                ? static_cast<char>(std::tolower(static_cast<unsigned char>(a)))
                : a;
        };
        char c = fold(ch);
        unsigned char uc = static_cast<unsigned char>(ch);

        if (ins.kind == NfaOpKind::CharLiteral) {
            return c == fold(ins.ch);
        }
        if (ins.kind == NfaOpKind::AnyChar) {
            if (effMods & MOD_DOTALL) return true;
            return ch != '\n' && ch != '\r';
        }
        if (ins.kind == NfaOpKind::CharClass) {
            bool hit = false;
            if (ins.shorthandDigit && std::isdigit(uc)) hit = true;
            if (ins.shorthandWord && isWordChar(ch, effMods)) hit = true;
            if (ins.shorthandSpace && std::isspace(uc)) hit = true;
            for (const auto& up : ins.unicodeProps) {
                if (matchUnicodeProp(up, ch)) hit = true;
            }
            for (const auto& nup : ins.negUnicodeProps) {
                if (!matchUnicodeProp(nup, ch)) hit = true;
            }

            for (size_t i = 0; i < ins.classChars.size(); ++i) {
                if (i + 2 < ins.classChars.size() && ins.classChars[i + 1] == '-') {
                    char lo = fold(ins.classChars[i]);
                    char hi = fold(ins.classChars[i + 2]);
                    if (c >= lo && c <= hi) {
                        hit = true;
                        i += 2;
                        continue;
                    }
                }
                if (c == fold(ins.classChars[i])) hit = true;
            }
            return ins.negated ? !hit : hit;
        }
        return false;
    }

    static bool matchNewlineSeq(const std::string& subj, size_t pos, size_t& consumed) {
        if (pos >= subj.size()) return false;
        if (subj[pos] == '\r') {
            consumed = (pos + 1 < subj.size() && subj[pos + 1] == '\n') ? 2 : 1;
            return true;
        }
        if (subj[pos] == '\n' || subj[pos] == '\v' || subj[pos] == '\f') {
            consumed = 1;
            return true;
        }
        return false;
    }

    static bool anchorMatches(const NfaInstr& ins, const std::string& subj,
                              size_t pos, size_t startPos, size_t prevMatchEnd, uint32_t mods) {
        uint32_t effMods = mods | ins.localMods;
        if (ins.kind == NfaOpKind::AnchorStart) {
            if (pos == 0) return true;
            if ((effMods & MOD_MULTILINE) && pos > 0 && subj[pos - 1] == '\n') return true;
            return false;
        }
        if (ins.kind == NfaOpKind::AnchorSubjectStart) {
            return pos == 0;
        }
        if (ins.kind == NfaOpKind::AnchorPrevMatch) {
            return (prevMatchEnd != std::string::npos) ? (pos == prevMatchEnd) : (pos == startPos);
        }
        if (ins.kind == NfaOpKind::AnchorEnd) {
            if (pos == subj.size()) return true;
            if ((effMods & MOD_DOLLAR_END) && !(effMods & MOD_MULTILINE)) return false;
            if (pos + 1 == subj.size() && subj[pos] == '\n') return true;
            if ((effMods & MOD_MULTILINE) && pos < subj.size() && subj[pos] == '\n') return true;
            return false;
        }
        if (ins.kind == NfaOpKind::AnchorEndAbs) {
            if (pos == subj.size()) return true;
            if (ins.ch == 'Z' && pos + 1 == subj.size() && subj[pos] == '\n') return true;
            return false;
        }
        if (ins.kind == NfaOpKind::WordBoundary) {
            bool prevW = (pos > 0) && isWordChar(subj[pos - 1], effMods);
            bool currW = (pos < subj.size()) && isWordChar(subj[pos], effMods);
            bool isBoundary = (prevW != currW);
            return ins.negated ? !isBoundary : isBoundary;
        }
        return false;
    }

    static int compileAlternation(
        const std::string& p, size_t& pos, const FlavorSpec& flavor, uint32_t mods,
        std::vector<NfaInstr>& prog, int& nextGroup,
        std::unordered_map<std::string, int>& groupNames,
        std::unordered_map<std::string, std::vector<int>>& allGroupNames,
        std::unordered_map<int, int>& groupEntryPc,
        std::vector<DanglingEdge>& outExits, std::string& err,
        bool branchReset = false)
    {
        int baseGroup = nextGroup;
        int maxGroupSeen = nextGroup;

        std::vector<CompiledFragment> branches;
        std::vector<DanglingEdge> bExits;
        int firstEntry = compileConcat(p, pos, flavor, mods, prog, nextGroup,
                                       groupNames, allGroupNames, groupEntryPc, bExits, err);
        if (!err.empty() || firstEntry < 0) return -1;
        maxGroupSeen = std::max(maxGroupSeen, nextGroup);
        branches.push_back({firstEntry, std::move(bExits)});

        while (pos < p.size() && p[pos] == '|') {
            ++pos;
            if (branchReset) nextGroup = baseGroup;
            std::vector<DanglingEdge> rExits;
            int rhsEntry = compileConcat(p, pos, flavor, mods, prog, nextGroup,
                                         groupNames, allGroupNames, groupEntryPc, rExits, err);
            if (!err.empty() || rhsEntry < 0) return -1;
            maxGroupSeen = std::max(maxGroupSeen, nextGroup);
            branches.push_back({rhsEntry, std::move(rExits)});
        }

        if (branchReset) nextGroup = maxGroupSeen;

        outExits.clear();
        for (auto& br : branches) {
            outExits.insert(outExits.end(), br.exits.begin(), br.exits.end());
        }

        if (branches.size() == 1) return branches[0].entryPc;

        int curr = branches.back().entryPc;
        for (int i = static_cast<int>(branches.size()) - 2; i >= 0; --i) {
            NfaInstr sp;
            sp.kind = NfaOpKind::Split;
            sp.targetA = branches[i].entryPc;
            sp.targetB = curr;
            sp.localMods = mods;
            sp.patOffset = pos;
            sp.patLength = 1;
            sp.subPattern = "|";
            int idx = static_cast<int>(prog.size());
            prog.push_back(sp);
            curr = idx;
        }
        return curr;
    }

    static int compileConcat(
        const std::string& p, size_t& pos, const FlavorSpec& flavor, uint32_t mods,
        std::vector<NfaInstr>& prog, int& nextGroup,
        std::unordered_map<std::string, int>& groupNames,
        std::unordered_map<std::string, std::vector<int>>& allGroupNames,
        std::unordered_map<int, int>& groupEntryPc,
        std::vector<DanglingEdge>& outExits, std::string& err)
    {
        std::vector<CompiledFragment> items;
        while (pos < p.size() && p[pos] != ')' && p[pos] != '|') {
            if ((mods & MOD_EXTENDED) && std::isspace(static_cast<unsigned char>(p[pos]))) {
                ++pos;
                continue;
            }
            if ((mods & MOD_EXTENDED) && p[pos] == '#') {
                while (pos < p.size() && p[pos] != '\n') ++pos;
                continue;
            }
            std::vector<DanglingEdge> itemExits;
            int atomPc = compileQuantifiedAtom(p, pos, flavor, mods, prog, nextGroup,
                                               groupNames, allGroupNames, groupEntryPc, itemExits, err);
            if (!err.empty() || atomPc < 0) return -1;
            items.push_back({atomPc, std::move(itemExits)});
        }

        outExits.clear();
        if (items.empty()) {
            NfaInstr eps;
            eps.kind = NfaOpKind::Split;
            eps.localMods = mods;
            eps.patOffset = pos;
            eps.patLength = 0;
            int idx = static_cast<int>(prog.size());
            prog.push_back(eps);
            outExits.push_back({idx, EdgeSlot::TargetA});
            outExits.push_back({idx, EdgeSlot::TargetB});
            return idx;
        }

        for (size_t i = 0; i + 1 < items.size(); ++i) {
            patchEdges(prog, items[i].exits, items[i + 1].entryPc);
        }
        outExits = std::move(items.back().exits);
        return items.front().entryPc;
    }

    static bool parseBraceQuantifier(const std::string& p, size_t& pos, int& minCount, int& maxCount, bool& hasMax) {
        if (pos >= p.size() || p[pos] != '{') return false;
        size_t i = pos + 1;
        if (i >= p.size() || !std::isdigit(static_cast<unsigned char>(p[i]))) return false;

        int m = 0;
        while (i < p.size() && std::isdigit(static_cast<unsigned char>(p[i]))) {
            m = m * 10 + (p[i] - '0');
            ++i;
        }

        int n = m;
        bool bounded = false;
        if (i < p.size() && p[i] == ',') {
            ++i;
            if (i < p.size() && std::isdigit(static_cast<unsigned char>(p[i]))) {
                n = 0;
                while (i < p.size() && std::isdigit(static_cast<unsigned char>(p[i]))) {
                    n = n * 10 + (p[i] - '0');
                    ++i;
                }
                bounded = true;
            } else {
                bounded = false;
                n = -1;
            }
        } else {
            bounded = true;
            n = m;
        }

        if (i >= p.size() || p[i] != '}') return false;
        minCount = m;
        maxCount = n;
        hasMax = bounded;
        pos = i + 1;
        return true;
    }

    static int cloneSubgraph(
        const std::vector<NfaInstr>& src, int srcEntry,
        std::vector<NfaInstr>& dst, std::vector<DanglingEdge>& outExits)
    {
        if (srcEntry < 0 || srcEntry >= static_cast<int>(src.size())) return -1;
        std::unordered_map<int, int> pcMap;
        std::vector<int> worklist = {srcEntry};

        while (!worklist.empty()) {
            int oldPc = worklist.back();
            worklist.pop_back();
            if (oldPc < 0 || oldPc >= static_cast<int>(src.size())) continue;
            if (pcMap.count(oldPc)) continue;

            int newPc = static_cast<int>(dst.size());
            pcMap[oldPc] = newPc;
            dst.push_back(src[oldPc]);

            if (src[oldPc].targetA >= 0) worklist.push_back(src[oldPc].targetA);
            if (src[oldPc].targetB >= 0) worklist.push_back(src[oldPc].targetB);
        }

        outExits.clear();
        for (const auto& [oldPc, newPc] : pcMap) {
            const NfaInstr& orig = src[oldPc];
            if (orig.targetA < 0) {
                outExits.push_back({newPc, EdgeSlot::TargetA});
            } else if (pcMap.count(orig.targetA)) {
                dst[newPc].targetA = pcMap[orig.targetA];
            }

            if (orig.kind == NfaOpKind::Split || orig.kind == NfaOpKind::ConditionalBranch) {
                if (orig.targetB < 0) {
                    outExits.push_back({newPc, EdgeSlot::TargetB});
                } else if (pcMap.count(orig.targetB)) {
                    dst[newPc].targetB = pcMap[orig.targetB];
                }
            }
        }
        return pcMap[srcEntry];
    }

    static int compileQuantifiedAtom(
        const std::string& p, size_t& pos, const FlavorSpec& flavor, uint32_t mods,
        std::vector<NfaInstr>& prog, int& nextGroup,
        std::unordered_map<std::string, int>& groupNames,
        std::unordered_map<std::string, std::vector<int>>& allGroupNames,
        std::unordered_map<int, int>& groupEntryPc,
        std::vector<DanglingEdge>& outExits, std::string& err)
    {
        size_t startOff = pos;
        int atomPc = -1;
        std::vector<DanglingEdge> atomExits;

        if (p[pos] == '(') {
            ++pos;
            bool capturing = true;
            bool atomic = false;
            bool branchReset = false;
            std::string grpName;
            NfaOpKind lookKind = NfaOpKind::CharLiteral;
            bool isLookaround = false;
            std::string lookSub;
            uint32_t scopedMods = mods;

            // Backtracking control verbs: (*PRUNE), (*SKIP), (*FAIL), (*F), (*THEN), (*COMMIT), (*ACCEPT), (*MARK:name)
            if (pos < p.size() && p[pos] == '*') {
                size_t close = p.find(')', pos);
                if (close != std::string::npos) {
                    std::string verbFull = p.substr(pos + 1, close - (pos + 1));
                    pos = close + 1;
                    NfaInstr vb;
                    vb.kind = NfaOpKind::VerbAction;
                    vb.localMods = scopedMods;
                    vb.patOffset = startOff;
                    vb.patLength = pos - startOff;
                    size_t colon = verbFull.find(':');
                    if (colon != std::string::npos) {
                        vb.verbName = verbFull.substr(0, colon);
                        vb.subPattern = verbFull.substr(colon + 1);
                    } else {
                        vb.verbName = (verbFull == "F") ? "FAIL" : verbFull;
                    }
                    int idx = static_cast<int>(prog.size());
                    prog.push_back(vb);
                    outExits.push_back({idx, EdgeSlot::TargetA});
                    return idx;
                }
            }

            // Conditional groups: (?(cond)yes|no)
            if (pos + 1 < p.size() && p[pos] == '?' && p[pos + 1] == '(') {
                pos += 2; // skip "?("
                NfaInstr condIns;
                condIns.kind = NfaOpKind::ConditionalBranch;
                condIns.localMods = scopedMods;
                condIns.patOffset = startOff;

                if (pos < p.size() && p[pos] == '<' && pos + 1 < p.size() &&
                    p[pos + 1] != '=' && p[pos + 1] != '!') {
                    size_t gt = p.find('>', pos + 1);
                    condIns.condType = 2;
                    condIns.subPattern = p.substr(pos + 1, gt - (pos + 1));
                    pos = gt + 2; // skip ">)"
                } else if (pos < p.size() && p[pos] == '\'') {
                    size_t sq = p.find('\'', pos + 1);
                    condIns.condType = 2;
                    condIns.subPattern = p.substr(pos + 1, sq - (pos + 1));
                    pos = sq + 2; // skip "')"
                } else if (pos < p.size() && p[pos] == 'R') {
                    ++pos;
                    condIns.condType = 3;
                    int rNum = 0;
                    while (pos < p.size() && std::isdigit(static_cast<unsigned char>(p[pos]))) {
                        rNum = rNum * 10 + (p[pos++] - '0');
                    }
                    condIns.groupIndex = rNum;
                    if (pos < p.size() && p[pos] == ')') ++pos;
                } else if (pos < p.size() && p[pos] == '?') {
                    ++pos;
                    if (pos < p.size() && p[pos] == '=') { condIns.condType = 4; ++pos; }
                    else if (pos < p.size() && p[pos] == '!') { condIns.condType = 5; ++pos; }
                    else if (pos + 1 < p.size() && p[pos] == '<' && p[pos + 1] == '=') { condIns.condType = 6; pos += 2; }
                    else if (pos + 1 < p.size() && p[pos] == '<' && p[pos + 1] == '!') { condIns.condType = 7; pos += 2; }
                    int d = 1;
                    size_t cStart = pos;
                    while (pos < p.size() && d > 0) {
                        if (p[pos] == '\\') { pos += 2; continue; }
                        if (p[pos] == '(') ++d;
                        else if (p[pos] == ')') { --d; if (d == 0) break; }
                        ++pos;
                    }
                    condIns.subPattern = p.substr(cStart, pos - cStart);
                    if (pos < p.size() && p[pos] == ')') ++pos;
                } else {
                    condIns.condType = 1;
                    int gNum = 0;
                    while (pos < p.size() && std::isdigit(static_cast<unsigned char>(p[pos]))) {
                        gNum = gNum * 10 + (p[pos++] - '0');
                    }
                    condIns.groupIndex = gNum;
                    if (pos < p.size() && p[pos] == ')') ++pos;
                }

                std::vector<DanglingEdge> yesExits;
                int yesEntry = compileConcat(p, pos, flavor, scopedMods, prog, nextGroup,
                                             groupNames, allGroupNames, groupEntryPc, yesExits, err);
                if (!err.empty() || yesEntry < 0) return -1;

                std::vector<DanglingEdge> noExits;
                int noEntry = -1;
                if (pos < p.size() && p[pos] == '|') {
                    ++pos;
                    noEntry = compileConcat(p, pos, flavor, scopedMods, prog, nextGroup,
                                            groupNames, allGroupNames, groupEntryPc, noExits, err);
                    if (!err.empty() || noEntry < 0) return -1;
                }
                if (pos < p.size() && p[pos] == ')') ++pos;

                condIns.targetA = yesEntry;
                condIns.targetB = noEntry;
                condIns.patLength = pos - startOff;
                int cPc = static_cast<int>(prog.size());
                prog.push_back(condIns);

                atomPc = cPc;
                atomExits.insert(atomExits.end(), yesExits.begin(), yesExits.end());
                if (noEntry >= 0) {
                    atomExits.insert(atomExits.end(), noExits.begin(), noExits.end());
                } else {
                    atomExits.push_back({cPc, EdgeSlot::TargetB});
                }
                goto parse_quantifier;
            }

            // Recursion / subroutine / named backref calls: (?R), (?0), (?1), (?&name), (?P>name), (?P=name)
            if (pos + 1 < p.size() && p[pos] == '?') {
                if (p[pos + 1] == 'R' || p[pos + 1] == '0') {
                    size_t close = p.find(')', pos + 2);
                    if (close != std::string::npos) {
                        NfaInstr sub;
                        sub.kind = NfaOpKind::SubroutineCall;
                        sub.groupIndex = 0;
                        sub.subPattern = "0";
                        sub.localMods = scopedMods;
                        sub.patOffset = startOff;
                        sub.patLength = (close + 1) - startOff;
                        pos = close + 1;
                        int idx = static_cast<int>(prog.size());
                        prog.push_back(sub);
                        outExits.push_back({idx, EdgeSlot::TargetA});
                        return idx;
                    }
                } else if (std::isdigit(static_cast<unsigned char>(p[pos + 1]))) {
                    size_t i = pos + 1;
                    int num = 0;
                    while (i < p.size() && std::isdigit(static_cast<unsigned char>(p[i]))) {
                        num = num * 10 + (p[i] - '0');
                        ++i;
                    }
                    if (i < p.size() && p[i] == ')') {
                        NfaInstr sub;
                        sub.kind = NfaOpKind::SubroutineCall;
                        sub.groupIndex = num;
                        sub.localMods = scopedMods;
                        sub.patOffset = startOff;
                        sub.patLength = (i + 1) - startOff;
                        pos = i + 1;
                        int idx = static_cast<int>(prog.size());
                        prog.push_back(sub);
                        outExits.push_back({idx, EdgeSlot::TargetA});
                        return idx;
                    }
                } else if (p[pos + 1] == '&' || (p[pos + 1] == 'P' && pos + 2 < p.size() && p[pos + 2] == '>')) {
                    size_t nameStart = (p[pos + 1] == '&') ? (pos + 2) : (pos + 3);
                    size_t close = p.find(')', nameStart);
                    if (close != std::string::npos) {
                        NfaInstr sub;
                        sub.kind = NfaOpKind::SubroutineCall;
                        sub.subPattern = p.substr(nameStart, close - nameStart);
                        sub.localMods = scopedMods;
                        sub.patOffset = startOff;
                        sub.patLength = (close + 1) - startOff;
                        pos = close + 1;
                        int idx = static_cast<int>(prog.size());
                        prog.push_back(sub);
                        outExits.push_back({idx, EdgeSlot::TargetA});
                        return idx;
                    }
                } else if (p[pos + 1] == 'P' && pos + 2 < p.size() && p[pos + 2] == '=') {
                    size_t close = p.find(')', pos + 3);
                    if (close != std::string::npos) {
                        NfaInstr br;
                        br.kind = NfaOpKind::Backref;
                        br.subPattern = p.substr(pos + 3, close - (pos + 3));
                        br.localMods = scopedMods;
                        br.patOffset = startOff;
                        br.patLength = (close + 1) - startOff;
                        pos = close + 1;
                        int idx = static_cast<int>(prog.size());
                        prog.push_back(br);
                        outExits.push_back({idx, EdgeSlot::TargetA});
                        return idx;
                    }
                }
            }

            if (pos + 1 < p.size() && p[pos] == '?') {
                if (p[pos + 1] == '>') {
                    capturing = false;
                    atomic = true;
                    pos += 2;
                } else if (p[pos + 1] == '|') {
                    capturing = false;
                    branchReset = true;
                    pos += 2;
                } else if (p[pos + 1] == ':') {
                    capturing = false;
                    pos += 2;
                } else if (p[pos + 1] == '=') {
                    capturing = false; isLookaround = true; lookKind = NfaOpKind::LookaheadPos; pos += 2;
                } else if (p[pos + 1] == '!') {
                    capturing = false; isLookaround = true; lookKind = NfaOpKind::LookaheadNeg; pos += 2;
                } else if (pos + 2 < p.size() && p[pos + 1] == '<' && p[pos + 2] == '=') {
                    capturing = false; isLookaround = true; lookKind = NfaOpKind::LookbehindPos; pos += 3;
                } else if (pos + 2 < p.size() && p[pos + 1] == '<' && p[pos + 2] == '!') {
                    capturing = false; isLookaround = true; lookKind = NfaOpKind::LookbehindNeg; pos += 3;
                } else if (p[pos + 1] == '<') {
                    size_t gt = p.find('>', pos + 2);
                    if (gt != std::string::npos) {
                        grpName = p.substr(pos + 2, gt - (pos + 2));
                        pos = gt + 1;
                    }
                } else if (p[pos + 1] == '\'') {
                    size_t sq = p.find('\'', pos + 2);
                    if (sq != std::string::npos) {
                        grpName = p.substr(pos + 2, sq - (pos + 2));
                        pos = sq + 1;
                    }
                } else if (p[pos + 1] == 'P' && pos + 2 < p.size() && p[pos + 2] == '<') {
                    size_t gt = p.find('>', pos + 3);
                    if (gt != std::string::npos) {
                        grpName = p.substr(pos + 3, gt - (pos + 3));
                        pos = gt + 1;
                    }
                } else {
                    size_t i = pos + 1;
                    bool negate = false;
                    while (i < p.size() && p[i] != ':' && p[i] != ')') {
                        if (p[i] == '-') negate = true;
                        else {
                            uint32_t bit = 0;
                            if (p[i] == 'i') bit = MOD_CASELESS;
                            else if (p[i] == 'm') bit = MOD_MULTILINE;
                            else if (p[i] == 's') bit = MOD_DOTALL;
                            else if (p[i] == 'x') bit = MOD_EXTENDED;
                            else if (p[i] == 'U') bit = MOD_UNGREEDY;
                            if (bit != 0) {
                                if (negate) scopedMods &= ~bit;
                                else scopedMods |= bit;
                            }
                        }
                        ++i;
                    }
                    if (i < p.size() && p[i] == ':') {
                        capturing = false;
                        pos = i + 1;
                    }
                }
            }

            if (isLookaround) {
                int depth = 1;
                size_t subStart = pos;
                while (pos < p.size() && depth > 0) {
                    if (p[pos] == '\\') { ++pos; if (pos < p.size()) ++pos; continue; }
                    if (p[pos] == '(') ++depth;
                    else if (p[pos] == ')') { --depth; if (depth == 0) break; }
                    ++pos;
                }
                lookSub = p.substr(subStart, pos - subStart);
                if (pos < p.size() && p[pos] == ')') ++pos;

                NfaInstr lk;
                lk.kind = lookKind;
                lk.subPattern = lookSub;
                lk.localMods = scopedMods;
                lk.patOffset = startOff;
                lk.patLength = pos - startOff;
                atomPc = static_cast<int>(prog.size());
                prog.push_back(lk);
                atomExits.push_back({atomPc, EdgeSlot::TargetA});
            } else {
                int grp = capturing ? nextGroup++ : 0;
                if (capturing && !grpName.empty()) {
                    groupNames[grpName] = grp;
                    allGroupNames[grpName].push_back(grp);
                }

                std::vector<DanglingEdge> innerExits;
                int inner = compileAlternation(p, pos, flavor, scopedMods, prog, nextGroup,
                                               groupNames, allGroupNames, groupEntryPc, innerExits, err, branchReset);
                if (!err.empty() || inner < 0) return -1;

                if (capturing) {
                    groupEntryPc[grp] = inner;
                }

                size_t closeOff = pos;
                if (pos < p.size() && p[pos] == ')') ++pos;

                if (atomic) {
                    NfaInstr exitIns;
                    exitIns.kind = NfaOpKind::AtomicExit;
                    exitIns.localMods = scopedMods;
                    exitIns.patOffset = closeOff;
                    exitIns.patLength = 1;
                    int exitPc = static_cast<int>(prog.size());
                    prog.push_back(exitIns);

                    patchEdges(prog, innerExits, exitPc);

                    NfaInstr enterIns;
                    enterIns.kind = NfaOpKind::AtomicEnter;
                    enterIns.targetA = inner;
                    enterIns.localMods = scopedMods;
                    enterIns.patOffset = startOff;
                    enterIns.patLength = pos - startOff;
                    atomPc = static_cast<int>(prog.size());
                    prog.push_back(enterIns);

                    atomExits.push_back({exitPc, EdgeSlot::TargetA});
                } else if (capturing) {
                    NfaInstr endIns;
                    endIns.kind = NfaOpKind::SaveEnd;
                    endIns.groupIndex = grp;
                    endIns.localMods = scopedMods;
                    endIns.patOffset = closeOff;
                    endIns.patLength = 1;
                    int endPc = static_cast<int>(prog.size());
                    prog.push_back(endIns);

                    patchEdges(prog, innerExits, endPc);

                    NfaInstr startIns;
                    startIns.kind = NfaOpKind::SaveStart;
                    startIns.groupIndex = grp;
                    startIns.targetA = inner;
                    startIns.localMods = scopedMods;
                    startIns.patOffset = startOff;
                    startIns.patLength = pos - startOff;
                    atomPc = static_cast<int>(prog.size());
                    prog.push_back(startIns);

                    atomExits.push_back({endPc, EdgeSlot::TargetA});
                } else {
                    atomPc = inner;
                    atomExits = std::move(innerExits);
                }
            }
        } else if (p[pos] == '[') {
            ++pos;
            NfaInstr cls;
            cls.kind = NfaOpKind::CharClass;
            cls.localMods = mods;
            if (pos < p.size() && p[pos] == '^') {
                cls.negated = true;
                ++pos;
            }
            bool first = true;
            while (pos < p.size() && !(p[pos] == ']' && !first)) {
                first = false;
                if (p[pos] == '[' && pos + 1 < p.size() && p[pos + 1] == ':') {
                    size_t endPosix = p.find(":]", pos + 2);
                    if (endPosix != std::string::npos) {
                        std::string pName = p.substr(pos + 2, endPosix - (pos + 2));
                        if (!pName.empty() && pName[0] == '^') {
                            applyPosixClass(pName.substr(1), cls);
                        } else {
                            applyPosixClass(pName, cls);
                        }
                        pos = endPosix + 2;
                        continue;
                    }
                }
                if (p[pos] == '\\' && pos + 1 < p.size()) {
                    char n = p[pos + 1];
                    if (n == 'd') cls.shorthandDigit = true;
                    else if (n == 'w') cls.shorthandWord = true;
                    else if (n == 's') cls.shorthandSpace = true;
                    else if (n == 'p' || n == 'P') {
                        pos += 2;
                        std::string propName;
                        if (pos < p.size() && p[pos] == '{') {
                            size_t cb = p.find('}', pos + 1);
                            if (cb != std::string::npos) {
                                propName = p.substr(pos + 1, cb - (pos + 1));
                                pos = cb + 1;
                            }
                        } else if (pos < p.size()) {
                            propName.push_back(p[pos++]);
                        }
                        if (n == 'p') cls.unicodeProps.push_back(propName);
                        else cls.negUnicodeProps.push_back(propName);
                        continue;
                    } else if (n == 'x' || n == 'u') {
                        pos += 2;
                        uint32_t cp = parseHexCodepoint(p, pos);
                        appendUtf8(cls.classChars, cp);
                        continue;
                    } else if (n == 'n') { cls.classChars.push_back('\n'); pos += 2; continue; }
                    else if (n == 'r') { cls.classChars.push_back('\r'); pos += 2; continue; }
                    else if (n == 't') { cls.classChars.push_back('\t'); pos += 2; continue; }
                    else cls.classChars.push_back(n);
                    pos += 2;
                } else {
                    cls.classChars.push_back(p[pos++]);
                }
            }
            if (pos < p.size() && p[pos] == ']') ++pos;
            cls.patOffset = startOff;
            cls.patLength = pos - startOff;
            atomPc = static_cast<int>(prog.size());
            prog.push_back(cls);
            atomExits.push_back({atomPc, EdgeSlot::TargetA});
        } else if (p[pos] == '.') {
            NfaInstr dot;
            dot.kind = NfaOpKind::AnyChar;
            dot.localMods = mods;
            dot.patOffset = startOff;
            dot.patLength = 1;
            ++pos;
            atomPc = static_cast<int>(prog.size());
            prog.push_back(dot);
            atomExits.push_back({atomPc, EdgeSlot::TargetA});
        } else if (p[pos] == '^') {
            NfaInstr anc;
            anc.kind = NfaOpKind::AnchorStart;
            anc.localMods = mods;
            anc.patOffset = startOff;
            anc.patLength = 1;
            ++pos;
            atomPc = static_cast<int>(prog.size());
            prog.push_back(anc);
            atomExits.push_back({atomPc, EdgeSlot::TargetA});
        } else if (p[pos] == '$') {
            NfaInstr anc;
            anc.kind = NfaOpKind::AnchorEnd;
            anc.localMods = mods;
            anc.patOffset = startOff;
            anc.patLength = 1;
            ++pos;
            atomPc = static_cast<int>(prog.size());
            prog.push_back(anc);
            atomExits.push_back({atomPc, EdgeSlot::TargetA});
        } else if (p[pos] == '\\' && pos + 1 < p.size()) {
            char n = p[pos + 1];
            NfaInstr ins;
            ins.localMods = mods;
            if (!flavor.posixBreSyntax && (n >= '1' && n <= '9')) {
                ins.kind = NfaOpKind::Backref;
                ins.groupIndex = n - '0';
                pos += 2;
            } else if (n == 'k' && pos + 2 < p.size() && (p[pos + 2] == '<' || p[pos + 2] == '\'')) {
                char delim = (p[pos + 2] == '<') ? '>' : '\'';
                size_t endDelim = p.find(delim, pos + 3);
                if (endDelim != std::string::npos) {
                    ins.kind = NfaOpKind::Backref;
                    ins.subPattern = p.substr(pos + 3, endDelim - (pos + 3));
                    pos = endDelim + 1;
                } else {
                    ins.kind = NfaOpKind::CharLiteral;
                    ins.ch = 'k';
                    pos += 2;
                }
            } else if (n == 'g' && pos + 2 < p.size() && p[pos + 2] == '{') {
                size_t cb = p.find('}', pos + 3);
                if (cb != std::string::npos) {
                    std::string ref = p.substr(pos + 3, cb - (pos + 3));
                    ins.kind = NfaOpKind::Backref;
                    if (!ref.empty() && (std::isdigit(static_cast<unsigned char>(ref[0])) || ref[0] == '-')) {
                        int val = std::stoi(ref);
                        ins.groupIndex = (val < 0) ? (nextGroup + val) : val;
                    } else {
                        ins.subPattern = ref;
                    }
                    pos = cb + 1;
                } else {
                    ins.kind = NfaOpKind::CharLiteral;
                    ins.ch = 'g';
                    pos += 2;
                }
            } else if (n == 'p' || n == 'P') {
                pos += 2;
                std::string propName;
                if (pos < p.size() && p[pos] == '{') {
                    size_t cb = p.find('}', pos + 1);
                    if (cb != std::string::npos) {
                        propName = p.substr(pos + 1, cb - (pos + 1));
                        pos = cb + 1;
                    }
                } else if (pos < p.size()) {
                    propName.push_back(p[pos++]);
                }
                ins.kind = NfaOpKind::CharClass;
                if (n == 'p') ins.unicodeProps.push_back(propName);
                else ins.negUnicodeProps.push_back(propName);
            } else if (n == 'x' || n == 'u') {
                pos += 2;
                uint32_t cp = parseHexCodepoint(p, pos);
                ins.kind = NfaOpKind::CharLiteral;
                ins.ch = static_cast<char>(cp & 0xFF);
            } else if (n == 'N' && pos + 2 < p.size() && p[pos + 2] == '{') {
                size_t cb = p.find('}', pos + 3);
                if (cb != std::string::npos) {
                    std::string desc = p.substr(pos + 3, cb - (pos + 3));
                    uint32_t cp = 0;
                    if (desc.rfind("U+", 0) == 0 || desc.rfind("u+", 0) == 0) {
                        cp = static_cast<uint32_t>(std::stoul(desc.substr(2), nullptr, 16));
                    }
                    ins.kind = NfaOpKind::CharLiteral;
                    ins.ch = static_cast<char>(cp & 0xFF);
                    pos = cb + 1;
                } else {
                    ins.kind = NfaOpKind::CharLiteral;
                    ins.ch = 'N';
                    pos += 2;
                }
            } else if (n == 'A') {
                ins.kind = NfaOpKind::AnchorSubjectStart;
                pos += 2;
            } else if (n == 'G') {
                ins.kind = NfaOpKind::AnchorPrevMatch;
                pos += 2;
            } else if (n == 'K') {
                ins.kind = NfaOpKind::ResetMatchStart;
                pos += 2;
            } else if (n == 'R') {
                ins.kind = NfaOpKind::NewlineSeq;
                pos += 2;
            } else if (n == 'b' || n == 'B') {
                ins.kind = NfaOpKind::WordBoundary;
                ins.negated = (n == 'B');
                pos += 2;
            } else if (n == 'z' || n == 'Z') {
                ins.kind = NfaOpKind::AnchorEndAbs;
                ins.ch = n;
                pos += 2;
            } else if (n == 'd' || n == 'D') {
                ins.kind = NfaOpKind::CharClass;
                ins.shorthandDigit = true;
                ins.negated = (n == 'D');
                pos += 2;
            } else if (n == 'w' || n == 'W') {
                ins.kind = NfaOpKind::CharClass;
                ins.shorthandWord = true;
                ins.negated = (n == 'W');
                pos += 2;
            } else if (n == 's' || n == 'S') {
                ins.kind = NfaOpKind::CharClass;
                ins.shorthandSpace = true;
                ins.negated = (n == 'S');
                pos += 2;
            } else if (n == 'n') {
                ins.kind = NfaOpKind::CharLiteral;
                ins.ch = '\n';
                pos += 2;
            } else if (n == 'r') {
                ins.kind = NfaOpKind::CharLiteral;
                ins.ch = '\r';
                pos += 2;
            } else if (n == 't') {
                ins.kind = NfaOpKind::CharLiteral;
                ins.ch = '\t';
                pos += 2;
            } else {
                ins.kind = NfaOpKind::CharLiteral;
                ins.ch = n;
                pos += 2;
            }
            ins.patOffset = startOff;
            ins.patLength = pos - startOff;
            atomPc = static_cast<int>(prog.size());
            prog.push_back(ins);
            atomExits.push_back({atomPc, EdgeSlot::TargetA});
        } else {
            NfaInstr lit;
            lit.kind = NfaOpKind::CharLiteral;
            lit.ch = p[pos];
            lit.localMods = mods;
            lit.patOffset = startOff;
            lit.patLength = 1;
            ++pos;
            atomPc = static_cast<int>(prog.size());
            prog.push_back(lit);
            atomExits.push_back({atomPc, EdgeSlot::TargetA});
        }

    parse_quantifier:
        int minC = 0, maxC = 0;
        bool hasMax = false;
        char qKind = '\0';
        size_t qOff = pos;
        bool hasQuant = false;

        if (pos < p.size() && (p[pos] == '*' || p[pos] == '+' || p[pos] == '?')) {
            qKind = p[pos];
            hasQuant = true;
            ++pos;
        } else if (parseBraceQuantifier(p, pos, minC, maxC, hasMax)) {
            qKind = '{';
            hasQuant = true;
        }

        if (hasQuant) {
            bool lazy = false;
            bool possessive = false;
            if (pos < p.size() && p[pos] == '?') {
                lazy = true;
                ++pos;
            } else if (pos < p.size() && p[pos] == '+') {
                possessive = true;
                ++pos;
            }
            if (!possessive && (mods & MOD_UNGREEDY)) lazy = !lazy;

            size_t totalLen = pos - startOff;
            outExits.clear();

            if (qKind == '*') {
                NfaInstr sp;
                sp.kind = NfaOpKind::Split;
                sp.localMods = mods;
                sp.patOffset = qOff;
                sp.patLength = totalLen;
                sp.subPattern = possessive ? "*+" : "*";
                int spPc = static_cast<int>(prog.size());
                prog.push_back(sp);

                patchEdges(prog, atomExits, spPc);
                if (!lazy) {
                    prog[spPc].targetA = atomPc;
                    outExits.push_back({spPc, EdgeSlot::TargetB});
                } else {
                    prog[spPc].targetB = atomPc;
                    outExits.push_back({spPc, EdgeSlot::TargetA});
                }
                atomPc = spPc;
            } else if (qKind == '+') {
                NfaInstr sp;
                sp.kind = NfaOpKind::Split;
                sp.localMods = mods;
                sp.patOffset = qOff;
                sp.patLength = totalLen;
                sp.subPattern = possessive ? "++" : "+";
                int spPc = static_cast<int>(prog.size());
                prog.push_back(sp);

                patchEdges(prog, atomExits, spPc);
                if (!lazy) {
                    prog[spPc].targetA = atomPc;
                    outExits.push_back({spPc, EdgeSlot::TargetB});
                } else {
                    prog[spPc].targetB = atomPc;
                    outExits.push_back({spPc, EdgeSlot::TargetA});
                }
            } else if (qKind == '?') {
                NfaInstr sp;
                sp.kind = NfaOpKind::Split;
                sp.localMods = mods;
                sp.patOffset = qOff;
                sp.patLength = totalLen;
                sp.subPattern = possessive ? "?+" : "?";
                int spPc = static_cast<int>(prog.size());
                prog.push_back(sp);

                if (!lazy) {
                    prog[spPc].targetA = atomPc;
                    outExits.push_back({spPc, EdgeSlot::TargetB});
                } else {
                    prog[spPc].targetB = atomPc;
                    outExits.push_back({spPc, EdgeSlot::TargetA});
                }
                outExits.insert(outExits.end(), atomExits.begin(), atomExits.end());
                atomPc = spPc;
            } else if (qKind == '{') {
                std::vector<int> copyEntries;
                std::vector<std::vector<DanglingEdge>> copyExits;

                copyEntries.push_back(atomPc);
                copyExits.push_back(std::move(atomExits));

                for (int c = 1; c < minC; ++c) {
                    std::vector<DanglingEdge> cEx;
                    int cEntry = cloneSubgraph(prog, atomPc, prog, cEx);
                    copyEntries.push_back(cEntry);
                    copyExits.push_back(std::move(cEx));
                }

                std::vector<DanglingEdge> tailExits;
                int tailEntry = -1;

                if (!hasMax) {
                    NfaInstr sp;
                    sp.kind = NfaOpKind::Split;
                    sp.localMods = mods;
                    sp.patOffset = qOff;
                    sp.patLength = totalLen;
                    sp.subPattern = possessive ? "{m,}+" : "{m,}";
                    int spPc = static_cast<int>(prog.size());
                    prog.push_back(sp);

                    std::vector<DanglingEdge> repEx;
                    int repEntry = cloneSubgraph(prog, atomPc, prog, repEx);
                    patchEdges(prog, repEx, spPc);

                    if (!lazy) {
                        prog[spPc].targetA = repEntry;
                        tailExits.push_back({spPc, EdgeSlot::TargetB});
                    } else {
                        prog[spPc].targetB = repEntry;
                        tailExits.push_back({spPc, EdgeSlot::TargetA});
                    }
                    tailEntry = spPc;
                } else if (maxC > minC) {
                    int optCount = maxC - minC;
                    int nextOptEntry = -1;
                    std::vector<DanglingEdge> mergedOptExits;

                    for (int k = optCount - 1; k >= 0; --k) {
                        std::vector<DanglingEdge> oneEx;
                        int oneEntry = cloneSubgraph(prog, atomPc, prog, oneEx);
                        if (nextOptEntry >= 0) {
                            patchEdges(prog, oneEx, nextOptEntry);
                        } else {
                            mergedOptExits.insert(mergedOptExits.end(), oneEx.begin(), oneEx.end());
                        }

                        NfaInstr sp;
                        sp.kind = NfaOpKind::Split;
                        sp.localMods = mods;
                        sp.patOffset = qOff;
                        sp.patLength = totalLen;
                        sp.subPattern = possessive ? "{m,n}+" : "{m,n}";
                        int spPc = static_cast<int>(prog.size());
                        prog.push_back(sp);

                        if (!lazy) {
                            sp.targetA = oneEntry;
                            sp.targetB = nextOptEntry;
                            prog[spPc] = sp;
                            mergedOptExits.push_back({spPc, EdgeSlot::TargetB});
                        } else {
                            sp.targetA = nextOptEntry;
                            sp.targetB = oneEntry;
                            prog[spPc] = sp;
                            mergedOptExits.push_back({spPc, EdgeSlot::TargetA});
                        }
                        nextOptEntry = spPc;
                    }
                    tailEntry = nextOptEntry;
                    tailExits = std::move(mergedOptExits);
                }

                for (size_t i = 0; i + 1 < copyEntries.size(); ++i) {
                    patchEdges(prog, copyExits[i], copyEntries[i + 1]);
                }

                if (tailEntry >= 0) {
                    patchEdges(prog, copyExits.back(), tailEntry);
                    outExits = std::move(tailExits);
                } else {
                    outExits = std::move(copyExits.back());
                }
                atomPc = copyEntries.front();
            }

            if (possessive) {
                NfaInstr exitIns;
                exitIns.kind = NfaOpKind::AtomicExit;
                exitIns.localMods = mods;
                exitIns.patOffset = pos;
                exitIns.patLength = 0;
                int exitPc = static_cast<int>(prog.size());
                prog.push_back(exitIns);
                patchEdges(prog, outExits, exitPc);

                NfaInstr enterIns;
                enterIns.kind = NfaOpKind::AtomicEnter;
                enterIns.targetA = atomPc;
                enterIns.localMods = mods;
                enterIns.patOffset = startOff;
                enterIns.patLength = totalLen;
                int enterPc = static_cast<int>(prog.size());
                prog.push_back(enterIns);

                atomPc = enterPc;
                outExits.clear();
                outExits.push_back({exitPc, EdgeSlot::TargetA});
            }
        } else {
            outExits = std::move(atomExits);
        }

        return atomPc;
    }

    static bool runBacktracking(
        const std::vector<NfaInstr>& prog, int entryPc, int matchPc,
        const std::string& subj, size_t startPos, size_t prevMatchEnd,
        const FlavorSpec& flavor, uint32_t mods, int totalGroups, uint32_t maxSteps,
        TraceResult& res, MatchSpan& outBest, bool& outCommit, size_t& outSkipTo)
    {
        (void)flavor;
        std::vector<std::pair<size_t, size_t>> initCaps(totalGroups, {std::string::npos, std::string::npos});
        initCaps[0] = {startPos, startPos};

        int nextScope = 1;
        std::vector<State> stack;
        stack.emplace_back(entryPc, startPos, startPos, false, 0, 0, std::string{},
                           std::vector<CallFrame>{}, std::move(initCaps), mods);
        size_t maxReachedPos = startPos;

        while (!stack.empty()) {
            if (res.frames.size() >= maxSteps) {
                res.truncated = true;
                return false;
            }

            State st = std::move(stack.back());
            stack.pop_back();

            bool backtracked = st.isBacktrack || (st.pos < maxReachedPos);
            if (st.pos > maxReachedPos) maxReachedPos = st.pos;

            if (st.pc < 0 || st.pc >= static_cast<int>(prog.size())) continue;
            const NfaInstr& ins = prog[st.pc];

            auto capsWith0 = st.caps;
            capsWith0[0] = {st.effStart, st.pos};

            TraceFrame tf;
            tf.step = static_cast<uint32_t>(res.frames.size());
            tf.pc = st.pc;
            tf.patOffset = ins.patOffset;
            tf.patLength = ins.patLength;
            tf.subjStart = st.effStart;
            tf.subjPos = st.pos;
            tf.isBacktrack = backtracked;
            tf.callDepth = static_cast<int>(st.callStack.size());
            tf.markName = st.mark;
            tf.captures = capsWith0;
            tf.activePcs.push_back(st.pc);

            uint32_t effMods = st.frameMods | ins.localMods;

            if (st.pc == matchPc) {
                if (!st.callStack.empty()) {
                    CallFrame ret = st.callStack.back();
                    auto retStack = st.callStack;
                    retStack.pop_back();
                    tf.actionDesc = "Subroutine return";
                    res.frames.push_back(std::move(tf));
                    stack.emplace_back(ret.returnPc, st.pos, st.effStart, false,
                                       st.scopeTag, st.verbScopeTag, st.mark, std::move(retStack), st.caps, effMods);
                    continue;
                }

                tf.matchedHere = true;
                tf.actionDesc = "Match succeeded";
                res.frames.push_back(std::move(tf));
                outBest.start = st.effStart;
                outBest.end = st.pos;
                outBest.mark = st.mark;
                outBest.groups = capsWith0;
                return true;
            }

            if (ins.kind == NfaOpKind::Split) {
                tf.actionDesc = backtracked ? "Backtrack to branch" : "NFA split";
                res.frames.push_back(std::move(tf));
                int b = (ins.targetB >= 0) ? ins.targetB : matchPc;
                int a = (ins.targetA >= 0) ? ins.targetA : matchPc;
                int vTag = (ins.subPattern == "|") ? nextScope++ : st.verbScopeTag;
                stack.emplace_back(b, st.pos, st.effStart, true, st.scopeTag, vTag, st.mark, st.callStack, st.caps, effMods);
                stack.emplace_back(a, st.pos, st.effStart, false, st.scopeTag, vTag, st.mark, st.callStack, st.caps, effMods);
            } else if (ins.kind == NfaOpKind::AtomicEnter) {
                int cutTag = nextScope++;
                tf.actionDesc = "Enter atomic / possessive scope";
                res.frames.push_back(std::move(tf));
                int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                stack.emplace_back(nxt, st.pos, st.effStart, false, cutTag, st.verbScopeTag, st.mark, st.callStack, st.caps, effMods);
            } else if (ins.kind == NfaOpKind::AtomicExit) {
                int cutTag = st.scopeTag;
                stack.erase(
                    std::remove_if(stack.begin(), stack.end(),
                                   [cutTag](const State& s) { return s.scopeTag == cutTag; }),
                    stack.end());
                tf.actionDesc = "Commit atomic / possessive scope";
                res.frames.push_back(std::move(tf));
                int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                stack.emplace_back(nxt, st.pos, st.effStart, false, 0, st.verbScopeTag, st.mark, st.callStack, st.caps, effMods);
            } else if (ins.kind == NfaOpKind::ConditionalBranch) {
                bool condMet = false;
                if (ins.condType == 1 || ins.condType == 2) {
                    int gIdx = ins.groupIndex;
                    if (gIdx > 0 && gIdx < static_cast<int>(st.caps.size())) {
                        condMet = (st.caps[gIdx].first != std::string::npos &&
                                   st.caps[gIdx].second != std::string::npos);
                    }
                } else if (ins.condType == 3) {
                    condMet = !st.callStack.empty();
                } else if (ins.condType >= 4 && ins.condType <= 7) {
                    NfaInstr subLk;
                    subLk.subPattern = ins.subPattern;
                    subLk.localMods = effMods;
                    if (ins.condType == 4 || ins.condType == 5) {
                        bool subHit = evalLookahead(ins.subPattern, subj, st.pos, prevMatchEnd, flavor, effMods, maxSteps);
                        condMet = (ins.condType == 4) ? subHit : !subHit;
                    } else {
                        bool subHit = evalLookbehind(ins.subPattern, subj, st.pos, prevMatchEnd, flavor, effMods, maxSteps);
                        condMet = (ins.condType == 6) ? subHit : !subHit;
                    }
                }
                tf.actionDesc = condMet ? "Conditional true branch" : "Conditional false branch";
                res.frames.push_back(std::move(tf));
                int chosen = condMet ? ins.targetA : ins.targetB;
                int nxt = (chosen >= 0) ? chosen : matchPc;
                stack.emplace_back(nxt, st.pos, st.effStart, false, st.scopeTag, st.verbScopeTag, st.mark, st.callStack, st.caps, effMods);
            } else if (ins.kind == NfaOpKind::SubroutineCall) {
                if (st.callStack.size() >= 64) {
                    res.error = "Recursion call stack limit exceeded";
                    res.truncated = true;
                    return false;
                }
                int retPc = (ins.targetA >= 0) ? ins.targetA : matchPc;
                int subEntry = ins.targetB;
                tf.actionDesc = "Subroutine call";
                res.frames.push_back(std::move(tf));

                auto nextCalls = st.callStack;
                nextCalls.push_back(CallFrame{retPc, static_cast<int>(nextCalls.size()) + 1});
                stack.emplace_back(subEntry, st.pos, st.effStart, false, st.scopeTag, st.verbScopeTag,
                                   st.mark, std::move(nextCalls), st.caps, effMods);
            } else if (ins.kind == NfaOpKind::VerbAction) {
                std::string nextMark = ins.subPattern.empty() ? st.mark : ins.subPattern;
                if (ins.verbName == "MARK") {
                    tf.actionDesc = "Set (*MARK)";
                    res.frames.push_back(std::move(tf));
                    int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                    stack.emplace_back(nxt, st.pos, st.effStart, false, st.scopeTag, st.verbScopeTag, nextMark, st.callStack, st.caps, effMods);
                } else if (ins.verbName == "FAIL") {
                    tf.actionDesc = "(*FAIL) forced backtrack";
                    res.frames.push_back(std::move(tf));
                } else if (ins.verbName == "THEN") {
                    int vTag = st.verbScopeTag;
                    stack.erase(
                        std::remove_if(stack.begin(), stack.end(),
                                       [vTag](const State& s) { return s.verbScopeTag == vTag && s.isBacktrack; }),
                        stack.end());
                    tf.actionDesc = "(*THEN) advance to next alternation";
                    res.frames.push_back(std::move(tf));
                    int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                    stack.emplace_back(nxt, st.pos, st.effStart, false, st.scopeTag, st.verbScopeTag, nextMark, st.callStack, st.caps, effMods);
                } else if (ins.verbName == "ACCEPT") {
                    tf.actionDesc = "(*ACCEPT) immediate match";
                    res.frames.push_back(std::move(tf));
                    outBest.start = st.effStart;
                    outBest.end = st.pos;
                    outBest.mark = nextMark;
                    outBest.groups = capsWith0;
                    return true;
                } else if (ins.verbName == "PRUNE") {
                    stack.erase(
                        std::remove_if(stack.begin(), stack.end(),
                                       [&](const State& s) { return s.scopeTag == st.scopeTag; }),
                        stack.end());
                    tf.actionDesc = "(*PRUNE) backtrack control";
                    res.frames.push_back(std::move(tf));
                    int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                    stack.emplace_back(nxt, st.pos, st.effStart, false, st.scopeTag, st.verbScopeTag, nextMark, st.callStack, st.caps, effMods);
                } else if (ins.verbName == "SKIP") {
                    outSkipTo = st.pos;
                    stack.clear();
                    tf.actionDesc = "(*SKIP) advance search cursor";
                    res.frames.push_back(std::move(tf));
                    return false;
                } else if (ins.verbName == "COMMIT") {
                    outCommit = true;
                    stack.clear();
                    tf.actionDesc = "(*COMMIT) abort remaining starts";
                    res.frames.push_back(std::move(tf));
                    return false;
                } else {
                    tf.actionDesc = "Control verb (*" + ins.verbName + ")";
                    res.frames.push_back(std::move(tf));
                    int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                    stack.emplace_back(nxt, st.pos, st.effStart, false, st.scopeTag, st.verbScopeTag, nextMark, st.callStack, st.caps, effMods);
                }
            } else if (ins.kind == NfaOpKind::ResetMatchStart) {
                tf.actionDesc = "(\\K) reset match start";
                res.frames.push_back(std::move(tf));
                int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                stack.emplace_back(nxt, st.pos, st.pos, false, st.scopeTag, st.verbScopeTag, st.mark, st.callStack, st.caps, effMods);
            } else if (ins.kind == NfaOpKind::NewlineSeq) {
                size_t nlLen = 0;
                bool hit = matchNewlineSeq(subj, st.pos, nlLen);
                tf.consumedChar = hit;
                tf.actionDesc = hit ? "(\\R) matched newline sequence" : "(\\R) newline mismatch";
                res.frames.push_back(std::move(tf));
                if (hit) {
                    int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                    stack.emplace_back(nxt, st.pos + nlLen, st.effStart, false, st.scopeTag, st.verbScopeTag, st.mark, st.callStack, st.caps, effMods);
                }
            } else if (ins.kind == NfaOpKind::SaveStart) {
                tf.actionDesc = "Capture group start";
                res.frames.push_back(std::move(tf));
                auto nextCaps = st.caps;
                if (ins.groupIndex >= 0 && ins.groupIndex < static_cast<int>(nextCaps.size())) {
                    nextCaps[ins.groupIndex].first = st.pos;
                }
                int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                stack.emplace_back(nxt, st.pos, st.effStart, false, st.scopeTag, st.verbScopeTag, st.mark, st.callStack, std::move(nextCaps), effMods);
            } else if (ins.kind == NfaOpKind::SaveEnd) {
                tf.actionDesc = "Capture group end";
                res.frames.push_back(std::move(tf));
                auto nextCaps = st.caps;
                if (ins.groupIndex >= 0 && ins.groupIndex < static_cast<int>(nextCaps.size())) {
                    nextCaps[ins.groupIndex].second = st.pos;
                }
                int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                stack.emplace_back(nxt, st.pos, st.effStart, false, st.scopeTag, st.verbScopeTag, st.mark, st.callStack, std::move(nextCaps), effMods);
            } else if (ins.kind == NfaOpKind::AnchorStart ||
                       ins.kind == NfaOpKind::AnchorEnd ||
                       ins.kind == NfaOpKind::AnchorSubjectStart ||
                       ins.kind == NfaOpKind::AnchorPrevMatch ||
                       ins.kind == NfaOpKind::AnchorEndAbs ||
                       ins.kind == NfaOpKind::WordBoundary) {
                bool ok = anchorMatches(ins, subj, st.pos, startPos, prevMatchEnd, effMods);
                tf.actionDesc = ok ? "Assertion matched" : "Assertion failed";
                res.frames.push_back(std::move(tf));
                if (ok) {
                    int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                    stack.emplace_back(nxt, st.pos, st.effStart, false, st.scopeTag, st.verbScopeTag, st.mark, st.callStack, st.caps, effMods);
                }
            } else if (ins.kind == NfaOpKind::Backref) {
                bool ok = false;
                size_t advance = 0;
                if (ins.groupIndex > 0 && ins.groupIndex < static_cast<int>(st.caps.size())) {
                    auto [gs, ge] = st.caps[ins.groupIndex];
                    if (gs != std::string::npos && ge != std::string::npos && ge >= gs) {
                        size_t len = ge - gs;
                        if (st.pos + len <= subj.size()) {
                            ok = true;
                            for (size_t k = 0; k < len; ++k) {
                                char c1 = (effMods & MOD_CASELESS)
                                    ? static_cast<char>(std::tolower(static_cast<unsigned char>(subj[gs + k])))
                                    : subj[gs + k];
                                char c2 = (effMods & MOD_CASELESS)
                                    ? static_cast<char>(std::tolower(static_cast<unsigned char>(subj[st.pos + k])))
                                    : subj[st.pos + k];
                                if (c1 != c2) { ok = false; break; }
                            }
                            if (ok) advance = len;
                        }
                    }
                }
                tf.consumedChar = ok && advance > 0;
                tf.actionDesc = ok ? "Backreference matched" : "Backreference mismatch";
                res.frames.push_back(std::move(tf));
                if (ok) {
                    int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                    stack.emplace_back(nxt, st.pos + advance, st.effStart, false, st.scopeTag, st.verbScopeTag, st.mark, st.callStack, st.caps, effMods);
                }
            } else if (ins.kind == NfaOpKind::LookaheadPos || ins.kind == NfaOpKind::LookaheadNeg) {
                bool subHit = evalLookahead(ins.subPattern, subj, st.pos, prevMatchEnd, flavor, effMods, maxSteps);
                bool pass = (ins.kind == NfaOpKind::LookaheadPos) ? subHit : !subHit;
                tf.actionDesc = pass ? "Lookahead passed" : "Lookahead failed";
                res.frames.push_back(std::move(tf));
                if (pass) {
                    int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                    stack.emplace_back(nxt, st.pos, st.effStart, false, st.scopeTag, st.verbScopeTag, st.mark, st.callStack, st.caps, effMods);
                }
            } else if (ins.kind == NfaOpKind::LookbehindPos || ins.kind == NfaOpKind::LookbehindNeg) {
                bool hit = evalLookbehind(ins.subPattern, subj, st.pos, prevMatchEnd, flavor, effMods, maxSteps);
                bool pass = (ins.kind == NfaOpKind::LookbehindPos) ? hit : !hit;
                tf.actionDesc = pass ? "Lookbehind passed" : "Lookbehind failed";
                res.frames.push_back(std::move(tf));
                if (pass) {
                    int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                    stack.emplace_back(nxt, st.pos, st.effStart, false, st.scopeTag, st.verbScopeTag, st.mark, st.callStack, st.caps, effMods);
                }
            } else {
                bool hit = (st.pos < subj.size()) && charMatches(ins, subj[st.pos], effMods);
                tf.consumedChar = hit;
                tf.actionDesc = hit ? "Consumed char" : "Char mismatch";
                res.frames.push_back(std::move(tf));
                if (hit) {
                    int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                    stack.emplace_back(nxt, st.pos + 1, st.effStart, false, st.scopeTag, st.verbScopeTag, st.mark, st.callStack, st.caps, effMods);
                }
            }
        }
        return false;
    }

    static bool evalLookahead(
        const std::string& subPat, const std::string& subj, size_t pos, size_t prevMatchEnd,
        const FlavorSpec& flavor, uint32_t mods, uint32_t maxSteps)
    {
        std::vector<DanglingEdge> subEx;
        size_t p = 0; int g = 1; std::string e;
        std::unordered_map<std::string, int> subNames;
        std::unordered_map<std::string, std::vector<int>> subAllNames;
        std::unordered_map<int, int> subEntries;
        std::vector<NfaInstr> subProg;
        int subEntry = compileAlternation(subPat, p, flavor, mods, subProg, g,
                                          subNames, subAllNames, subEntries, subEx, e);
        int subMatch = static_cast<int>(subProg.size());
        subProg.push_back(NfaInstr{NfaOpKind::Match});
        patchEdges(subProg, subEx, subMatch);

        MatchSpan dummy;
        TraceResult subRes;
        bool subCommit = false;
        size_t subSkip = std::string::npos;
        return (e.empty() && subEntry >= 0) &&
            runBacktracking(subProg, subEntry, subMatch, subj.substr(pos), 0, prevMatchEnd,
                            flavor, mods, std::max(1, g), maxSteps, subRes, dummy,
                            subCommit, subSkip);
    }

    static bool evalLookbehind(
        const std::string& subPat, const std::string& subj, size_t pos, size_t prevMatchEnd,
        const FlavorSpec& flavor, uint32_t mods, uint32_t maxSteps)
    {
        for (size_t backStart = 0; backStart <= pos; ++backStart) {
            std::vector<DanglingEdge> subEx;
            size_t p = 0; int g = 1; std::string e;
            std::unordered_map<std::string, int> subNames;
            std::unordered_map<std::string, std::vector<int>> subAllNames;
            std::unordered_map<int, int> subEntries;
            std::vector<NfaInstr> subProg;
            int subEntry = compileAlternation(subPat, p, flavor, mods, subProg, g,
                                              subNames, subAllNames, subEntries, subEx, e);
            int subMatch = static_cast<int>(subProg.size());
            subProg.push_back(NfaInstr{NfaOpKind::Match});
            patchEdges(subProg, subEx, subMatch);

            MatchSpan dummy;
            TraceResult subRes;
            bool subCommit = false;
            size_t subSkip = std::string::npos;
            if (e.empty() && subEntry >= 0 &&
                runBacktracking(subProg, subEntry, subMatch, subj.substr(backStart, pos - backStart),
                                0, prevMatchEnd, flavor, mods, std::max(1, g), maxSteps,
                                subRes, dummy, subCommit, subSkip) &&
                dummy.end == pos - backStart) {
                return true;
            }
        }
        return false;
    }

    static bool runLongestLeftmost(
        const std::vector<NfaInstr>& prog, int matchPc,
        const std::string& subj, size_t startPos, uint32_t mods,
        int totalGroups, uint32_t maxSteps, TraceResult& res, MatchSpan& outBest)
    {
        std::vector<int> currentSet;
        auto addEpsilon = [&](auto& self, int pc, size_t pos, std::vector<int>& set) -> void {
            if (pc < 0 || pc >= static_cast<int>(prog.size())) return;
            if (std::find(set.begin(), set.end(), pc) != set.end()) return;
            set.push_back(pc);
            const NfaInstr& ins = prog[pc];
            if (ins.kind == NfaOpKind::Split) {
                int a = (ins.targetA >= 0) ? ins.targetA : matchPc;
                int b = (ins.targetB >= 0) ? ins.targetB : matchPc;
                self(self, a, pos, set);
                self(self, b, pos, set);
            } else if (ins.kind == NfaOpKind::SaveStart || ins.kind == NfaOpKind::SaveEnd) {
                int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                self(self, nxt, pos, set);
            } else if (ins.kind == NfaOpKind::AnchorStart ||
                       ins.kind == NfaOpKind::AnchorEnd ||
                       ins.kind == NfaOpKind::AnchorSubjectStart ||
                       ins.kind == NfaOpKind::AnchorPrevMatch ||
                       ins.kind == NfaOpKind::AnchorEndAbs ||
                       ins.kind == NfaOpKind::WordBoundary) {
                if (anchorMatches(ins, subj, pos, startPos, std::string::npos, mods)) {
                    int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                    self(self, nxt, pos, set);
                }
            }
        };

        addEpsilon(addEpsilon, 0, startPos, currentSet);

        bool matchedAny = false;
        size_t longestEnd = startPos;

        for (size_t pos = startPos; pos <= subj.size(); ++pos) {
            if (res.frames.size() >= maxSteps) {
                res.truncated = true;
                break;
            }

            bool atMatch = std::find(currentSet.begin(), currentSet.end(), matchPc) != currentSet.end();
            TraceFrame tf;
            tf.step = static_cast<uint32_t>(res.frames.size());
            tf.pc = atMatch ? matchPc : (currentSet.empty() ? -1 : currentSet.front());
            tf.patOffset = (tf.pc >= 0 && tf.pc < static_cast<int>(prog.size())) ? prog[tf.pc].patOffset : 0;
            tf.patLength = (tf.pc >= 0 && tf.pc < static_cast<int>(prog.size())) ? prog[tf.pc].patLength : 1;
            tf.subjStart = startPos;
            tf.subjPos = pos;
            tf.activePcs = currentSet;
            tf.matchedHere = atMatch;
            tf.captures.assign(totalGroups, {std::string::npos, std::string::npos});
            tf.captures[0] = {startPos, pos};
            tf.actionDesc = atMatch ? "POSIX candidate match" : "NFA frontier step";
            res.frames.push_back(std::move(tf));

            if (atMatch) {
                matchedAny = true;
                longestEnd = pos;
            }

            if (pos == subj.size()) break;

            std::vector<int> nextSet;
            char ch = subj[pos];
            for (int pc : currentSet) {
                if (pc < 0 || pc >= static_cast<int>(prog.size())) continue;
                const NfaInstr& ins = prog[pc];
                if (ins.kind == NfaOpKind::CharLiteral ||
                    ins.kind == NfaOpKind::AnyChar ||
                    ins.kind == NfaOpKind::CharClass) {
                    if (charMatches(ins, ch, mods)) {
                        int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                        addEpsilon(addEpsilon, nxt, pos + 1, nextSet);
                    }
                }
            }

            if (nextSet.empty()) break;
            currentSet = std::move(nextSet);
        }

        if (matchedAny) {
            outBest.start = startPos;
            outBest.end = longestEnd;
            outBest.groups.assign(totalGroups, {std::string::npos, std::string::npos});
            outBest.groups[0] = {startPos, longestEnd};
            return true;
        }
        return false;
    }
};
