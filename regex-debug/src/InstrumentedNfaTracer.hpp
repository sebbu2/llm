#pragma once
#include <string>
#include <vector>
#include <utility>
#include <unordered_map>
#include <cstdint>
#include <cctype>
#include <algorithm>
#include "RegexEngineCatalog.hpp"

enum class NfaOpKind {
    CharLiteral,
    AnyChar,
    CharClass,
    AnchorStart,     // ^
    AnchorEnd,       // $
    AnchorEndAbs,    // \z / \Z
    WordBoundary,    // \b / \B
    Backref,         // \1..\9 or \k<name>
    Split,           // (targetA, targetB)
    SaveStart,       // capture group start
    SaveEnd,         // capture group end
    LookaheadPos,    // (?=...)
    LookaheadNeg,    // (?!...)
    LookbehindPos,   // (?<=...)
    LookbehindNeg,   // (?<!...)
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
    std::string classChars;
    bool shorthandDigit = false;
    bool shorthandWord = false;
    bool shorthandSpace = false;
    int targetA = -1;
    int targetB = -1;
    int groupIndex = 0;
    size_t patOffset = 0;
    size_t patLength = 1;
    std::string subPattern;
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
    std::string actionDesc;
    std::vector<int> activePcs;
    std::vector<std::pair<size_t, size_t>> captures; // index 0 = $0, 1..N = groups
};

struct MatchSpan {
    size_t start = 0;
    size_t end = 0;
    std::vector<std::pair<size_t, size_t>> groups; // index 0 = $0, 1..N = groups
};

struct TraceResult {
    bool ok = false;
    bool truncated = false;
    std::string error;
    std::vector<TraceFrame> frames;
    std::vector<MatchSpan> matches;
    std::unordered_map<std::string, int> groupNames;
};

class InstrumentedNfaTracer {
public:
    static TraceResult trace(
        const std::string& rawPattern,
        const std::string& rawSubject,
        const FlavorSpec& flavor,
        uint32_t modifiers,
        uint32_t maxSteps)
    {
        TraceResult res;
        std::string subject = rawSubject;
        if (flavor.nullTerminatesSubject) {
            size_t nul = subject.find('\0');
            if (nul != std::string::npos) subject.erase(nul);
        }

        uint32_t effectiveMods = modifiers;
        std::string pattern = normalizeModifiersAndSyntax(rawPattern, flavor, effectiveMods, res.error);
        if (!res.error.empty()) return res;

        std::vector<NfaInstr> prog;
        int nextGroup = 1;
        size_t pos = 0;
        std::vector<DanglingEdge> openEdges;

        int entry = compileAlternation(pattern, pos, flavor, effectiveMods, prog, nextGroup,
                                       res.groupNames, openEdges, res.error);
        if (!res.error.empty() || entry < 0) return res;

        if (pos < pattern.size()) {
            res.error = "Unexpected trailing character in pattern at offset " + std::to_string(pos);
            return res;
        }

        int matchPc = static_cast<int>(prog.size());
        prog.push_back(NfaInstr{
            NfaOpKind::Match, '\0', false, "", false, false, false,
            -1, -1, 0, pattern.size(), 0, ""
        });
        patchEdges(prog, openEdges, matchPc);

        res.ok = true;
        int totalGroups = std::max(1, nextGroup);

        bool global = (effectiveMods & MOD_GLOBAL) != 0;
        bool sticky = (effectiveMods & MOD_STICKY) != 0;
        bool anchored = (effectiveMods & MOD_ANCHORED) != 0;

        size_t searchStart = 0;
        while (searchStart <= subject.size()) {
            MatchSpan bestMatch;
            bestMatch.groups.assign(totalGroups, {std::string::npos, std::string::npos});
            bool foundAtPos = false;

            if (flavor.posixEreLongestLeftmost) {
                foundAtPos = runLongestLeftmost(prog, matchPc, subject, searchStart, effectiveMods,
                                              totalGroups, maxSteps, res, bestMatch);
            } else {
                foundAtPos = runBacktracking(prog, entry, matchPc, subject, searchStart, flavor,
                                             effectiveMods, totalGroups, maxSteps, res, bestMatch);
            }

            if (res.truncated) break;

            if (foundAtPos) {
                bestMatch.groups[0] = {bestMatch.start, bestMatch.end};
                res.matches.push_back(bestMatch);
                if (!global && !sticky) break;
                searchStart = (bestMatch.end > searchStart) ? bestMatch.end : searchStart + 1;
                if (sticky) break;
            } else {
                if (sticky || anchored) break;
                ++searchStart;
            }
        }

        return res;
    }

private:
    struct CompiledFragment {
        int entryPc = -1;
        std::vector<DanglingEdge> exits;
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
        if (mods & MOD_ASCII_ONLY) {
            return std::isalnum(uc) || ch == '_';
        }
        return std::isalnum(uc) || ch == '_';
    }

    static std::string normalizeModifiersAndSyntax(
        const std::string& pat,
        const FlavorSpec& flavor,
        uint32_t& mods,
        std::string& err)
    {
        std::string out = pat;
        if (out.size() >= 3 && out[0] == '(' && out[1] == '?') {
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
                    else { allFlags = false; break; }
                }
                if (allFlags) out.erase(0, close + 1);
            }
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
        auto fold = [&](char a) -> char {
            return (mods & MOD_CASELESS)
                ? static_cast<char>(std::tolower(static_cast<unsigned char>(a)))
                : a;
        };
        char c = fold(ch);
        unsigned char uc = static_cast<unsigned char>(ch);

        if (ins.kind == NfaOpKind::CharLiteral) {
            return c == fold(ins.ch);
        }
        if (ins.kind == NfaOpKind::AnyChar) {
            if (mods & MOD_DOTALL) return true;
            return ch != '\n' && ch != '\r';
        }
        if (ins.kind == NfaOpKind::CharClass) {
            bool hit = false;
            if (ins.shorthandDigit && std::isdigit(uc)) hit = true;
            if (ins.shorthandWord && isWordChar(ch, mods)) hit = true;
            if (ins.shorthandSpace && std::isspace(uc)) hit = true;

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

    static bool anchorMatches(const NfaInstr& ins, const std::string& subj, size_t pos, uint32_t mods) {
        if (ins.kind == NfaOpKind::AnchorStart) {
            if (pos == 0) return true;
            if ((mods & MOD_MULTILINE) && pos > 0 && subj[pos - 1] == '\n') return true;
            return false;
        }
        if (ins.kind == NfaOpKind::AnchorEnd) {
            if (pos == subj.size()) return true;
            if ((mods & MOD_DOLLAR_END) && !(mods & MOD_MULTILINE)) return false;
            if (pos + 1 == subj.size() && subj[pos] == '\n') return true;
            if ((mods & MOD_MULTILINE) && pos < subj.size() && subj[pos] == '\n') return true;
            return false;
        }
        if (ins.kind == NfaOpKind::AnchorEndAbs) {
            if (pos == subj.size()) return true;
            if (ins.ch == 'Z' && pos + 1 == subj.size() && subj[pos] == '\n') return true;
            return false;
        }
        if (ins.kind == NfaOpKind::WordBoundary) {
            bool prevW = (pos > 0) && isWordChar(subj[pos - 1], mods);
            bool currW = (pos < subj.size()) && isWordChar(subj[pos], mods);
            bool isBoundary = (prevW != currW);
            return ins.negated ? !isBoundary : isBoundary;
        }
        return false;
    }

    static int compileAlternation(
        const std::string& p, size_t& pos, const FlavorSpec& flavor, uint32_t mods,
        std::vector<NfaInstr>& prog, int& nextGroup,
        std::unordered_map<std::string, int>& groupNames,
        std::vector<DanglingEdge>& outExits, std::string& err)
    {
        std::vector<CompiledFragment> branches;
        std::vector<DanglingEdge> bExits;
        int firstEntry = compileConcat(p, pos, flavor, mods, prog, nextGroup, groupNames, bExits, err);
        if (!err.empty() || firstEntry < 0) return -1;
        branches.push_back({firstEntry, std::move(bExits)});

        while (pos < p.size() && p[pos] == '|') {
            ++pos;
            std::vector<DanglingEdge> rExits;
            int rhsEntry = compileConcat(p, pos, flavor, mods, prog, nextGroup, groupNames, rExits, err);
            if (!err.empty() || rhsEntry < 0) return -1;
            branches.push_back({rhsEntry, std::move(rExits)});
        }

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
                                               groupNames, itemExits, err);
            if (!err.empty() || atomPc < 0) return -1;
            items.push_back({atomPc, std::move(itemExits)});
        }

        outExits.clear();
        if (items.empty()) {
            NfaInstr eps;
            eps.kind = NfaOpKind::Split;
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
                bounded = false; // {m,} unbounded upper bound
                n = -1;
            }
        } else {
            bounded = true; // {m} exact count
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
        const std::vector<NfaInstr>& src, int srcEntry, int srcExitPlaceholder,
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

            if (orig.kind == NfaOpKind::Split) {
                if (orig.targetB < 0) {
                    outExits.push_back({newPc, EdgeSlot::TargetB});
                } else if (pcMap.count(orig.targetB)) {
                    dst[newPc].targetB = pcMap[orig.targetB];
                }
            }
        }
        (void)srcExitPlaceholder;
        return pcMap[srcEntry];
    }

    static int compileQuantifiedAtom(
        const std::string& p, size_t& pos, const FlavorSpec& flavor, uint32_t mods,
        std::vector<NfaInstr>& prog, int& nextGroup,
        std::unordered_map<std::string, int>& groupNames,
        std::vector<DanglingEdge>& outExits, std::string& err)
    {
        size_t startOff = pos;
        int atomPc = -1;
        std::vector<DanglingEdge> atomExits;

        if (p[pos] == '(') {
            ++pos;
            bool capturing = true;
            std::string grpName;
            NfaOpKind lookKind = NfaOpKind::CharLiteral;
            bool isLookaround = false;
            std::string lookSub;

            if (pos + 1 < p.size() && p[pos] == '?') {
                if (p[pos + 1] == ':') {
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
                } else if (p[pos + 1] == 'P' && pos + 2 < p.size() && p[pos + 2] == '<') {
                    size_t gt = p.find('>', pos + 3);
                    if (gt != std::string::npos) {
                        grpName = p.substr(pos + 3, gt - (pos + 3));
                        pos = gt + 1;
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
                lk.patOffset = startOff;
                lk.patLength = pos - startOff;
                atomPc = static_cast<int>(prog.size());
                prog.push_back(lk);
                atomExits.push_back({atomPc, EdgeSlot::TargetA});
            } else {
                int grp = capturing ? nextGroup++ : 0;
                if (capturing && !grpName.empty()) {
                    groupNames[grpName] = grp;
                }

                std::vector<DanglingEdge> innerExits;
                int inner = compileAlternation(p, pos, flavor, mods, prog, nextGroup,
                                               groupNames, innerExits, err);
                if (!err.empty() || inner < 0) return -1;

                size_t closeOff = pos;
                if (pos < p.size() && p[pos] == ')') ++pos;

                if (capturing) {
                    NfaInstr endIns;
                    endIns.kind = NfaOpKind::SaveEnd;
                    endIns.groupIndex = grp;
                    endIns.patOffset = closeOff;
                    endIns.patLength = 1;
                    int endPc = static_cast<int>(prog.size());
                    prog.push_back(endIns);

                    patchEdges(prog, innerExits, endPc);

                    NfaInstr startIns;
                    startIns.kind = NfaOpKind::SaveStart;
                    startIns.groupIndex = grp;
                    startIns.targetA = inner;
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
            if (pos < p.size() && p[pos] == '^') {
                cls.negated = true;
                ++pos;
            }
            bool first = true;
            while (pos < p.size() && !(p[pos] == ']' && !first)) {
                first = false;
                if (p[pos] == '\\' && pos + 1 < p.size()) {
                    char n = p[pos + 1];
                    if (n == 'd') cls.shorthandDigit = true;
                    else if (n == 'w') cls.shorthandWord = true;
                    else if (n == 's') cls.shorthandSpace = true;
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
            dot.patOffset = startOff;
            dot.patLength = 1;
            ++pos;
            atomPc = static_cast<int>(prog.size());
            prog.push_back(dot);
            atomExits.push_back({atomPc, EdgeSlot::TargetA});
        } else if (p[pos] == '^') {
            NfaInstr anc;
            anc.kind = NfaOpKind::AnchorStart;
            anc.patOffset = startOff;
            anc.patLength = 1;
            ++pos;
            atomPc = static_cast<int>(prog.size());
            prog.push_back(anc);
            atomExits.push_back({atomPc, EdgeSlot::TargetA});
        } else if (p[pos] == '$') {
            NfaInstr anc;
            anc.kind = NfaOpKind::AnchorEnd;
            anc.patOffset = startOff;
            anc.patLength = 1;
            ++pos;
            atomPc = static_cast<int>(prog.size());
            prog.push_back(anc);
            atomExits.push_back({atomPc, EdgeSlot::TargetA});
        } else if (p[pos] == '\\' && pos + 1 < p.size()) {
            char n = p[pos + 1];
            NfaInstr ins;
            if (!flavor.posixBreSyntax && (n >= '1' && n <= '9')) {
                ins.kind = NfaOpKind::Backref;
                ins.groupIndex = n - '0';
            } else if (n == 'b' || n == 'B') {
                ins.kind = NfaOpKind::WordBoundary;
                ins.negated = (n == 'B');
            } else if (n == 'z' || n == 'Z') {
                ins.kind = NfaOpKind::AnchorEndAbs;
                ins.ch = n;
            } else if (n == 'd' || n == 'D') {
                ins.kind = NfaOpKind::CharClass;
                ins.shorthandDigit = true;
                ins.negated = (n == 'D');
            } else if (n == 'w' || n == 'W') {
                ins.kind = NfaOpKind::CharClass;
                ins.shorthandWord = true;
                ins.negated = (n == 'W');
            } else if (n == 's' || n == 'S') {
                ins.kind = NfaOpKind::CharClass;
                ins.shorthandSpace = true;
                ins.negated = (n == 'S');
            } else {
                ins.kind = NfaOpKind::CharLiteral;
                ins.ch = n;
            }
            ins.patOffset = startOff;
            ins.patLength = 2;
            pos += 2;
            atomPc = static_cast<int>(prog.size());
            prog.push_back(ins);
            atomExits.push_back({atomPc, EdgeSlot::TargetA});
        } else {
            NfaInstr lit;
            lit.kind = NfaOpKind::CharLiteral;
            lit.ch = p[pos];
            lit.patOffset = startOff;
            lit.patLength = 1;
            ++pos;
            atomPc = static_cast<int>(prog.size());
            prog.push_back(lit);
            atomExits.push_back({atomPc, EdgeSlot::TargetA});
        }

        // Quantifiers: *, +, ?, and {m[,n]}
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
            if (pos < p.size() && p[pos] == '?') {
                lazy = true;
                ++pos;
            }
            if (mods & MOD_UNGREEDY) lazy = !lazy;

            size_t totalLen = pos - startOff;
            outExits.clear();

            if (qKind == '*') {
                NfaInstr sp;
                sp.kind = NfaOpKind::Split;
                sp.patOffset = qOff;
                sp.patLength = totalLen;
                sp.subPattern = "*";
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
                sp.patOffset = qOff;
                sp.patLength = totalLen;
                sp.subPattern = "+";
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
                sp.patOffset = qOff;
                sp.patLength = totalLen;
                sp.subPattern = "?";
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
                // Build required minC copies, then optional/unbounded tail
                std::vector<int> copyEntries;
                std::vector<std::vector<DanglingEdge>> copyExits;

                // First copy uses existing atomPc / atomExits
                copyEntries.push_back(atomPc);
                copyExits.push_back(std::move(atomExits));

                for (int c = 1; c < minC; ++c) {
                    std::vector<DanglingEdge> cEx;
                    int cEntry = cloneSubgraph(prog, atomPc, -1, prog, cEx);
                    copyEntries.push_back(cEntry);
                    copyExits.push_back(std::move(cEx));
                }

                std::vector<DanglingEdge> tailExits;
                int tailEntry = -1;

                if (!hasMax) {
                    // {m,} -> optional repeated copies after minC
                    NfaInstr sp;
                    sp.kind = NfaOpKind::Split;
                    sp.patOffset = qOff;
                    sp.patLength = totalLen;
                    sp.subPattern = "{m,}";
                    int spPc = static_cast<int>(prog.size());
                    prog.push_back(sp);

                    std::vector<DanglingEdge> repEx;
                    int repEntry = cloneSubgraph(prog, atomPc, -1, prog, repEx);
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
                    // {m,n} -> (maxC - minC) optional clones
                    int optCount = maxC - minC;
                    int nextOptEntry = -1;
                    std::vector<DanglingEdge> mergedOptExits;

                    for (int k = optCount - 1; k >= 0; --k) {
                        std::vector<DanglingEdge> oneEx;
                        int oneEntry = cloneSubgraph(prog, atomPc, -1, prog, oneEx);
                        if (nextOptEntry >= 0) {
                            patchEdges(prog, oneEx, nextOptEntry);
                        } else {
                            mergedOptExits.insert(mergedOptExits.end(), oneEx.begin(), oneEx.end());
                        }

                        NfaInstr sp;
                        sp.kind = NfaOpKind::Split;
                        sp.patOffset = qOff;
                        sp.patLength = totalLen;
                        sp.subPattern = "{m,n}";
                        int spPc = static_cast<int>(prog.size());
                        prog.push_back(sp);

                        if (!lazy) {
                            sp.targetA = oneEntry;
                            sp.targetB = nextOptEntry; // -1 if last, patched later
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
        } else {
            outExits = std::move(atomExits);
        }

        return atomPc;
    }

    static bool runBacktracking(
        const std::vector<NfaInstr>& prog, int entryPc, int matchPc,
        const std::string& subj, size_t startPos, const FlavorSpec& flavor,
        uint32_t mods, int totalGroups, uint32_t maxSteps,
        TraceResult& res, MatchSpan& outBest)
    {
        struct State {
            int pc;
            size_t pos;
            bool isBacktrack;
            std::vector<std::pair<size_t, size_t>> caps;
        };

        std::vector<std::pair<size_t, size_t>> initCaps(totalGroups, {std::string::npos, std::string::npos});
        initCaps[0] = {startPos, startPos};

        std::vector<State> stack;
        stack.push_back({entryPc, startPos, false, std::move(initCaps)});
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
            capsWith0[0] = {startPos, st.pos};

            TraceFrame tf;
            tf.step = static_cast<uint32_t>(res.frames.size());
            tf.pc = st.pc;
            tf.patOffset = ins.patOffset;
            tf.patLength = ins.patLength;
            tf.subjStart = startPos;
            tf.subjPos = st.pos;
            tf.isBacktrack = backtracked;
            tf.captures = capsWith0;
            tf.activePcs.push_back(st.pc);

            if (st.pc == matchPc) {
                tf.matchedHere = true;
                tf.actionDesc = "Match succeeded";
                res.frames.push_back(std::move(tf));
                outBest.start = startPos;
                outBest.end = st.pos;
                outBest.groups = capsWith0;
                return true;
            }

            if (ins.kind == NfaOpKind::Split) {
                tf.actionDesc = backtracked ? "Backtrack to branch" : "NFA split";
                res.frames.push_back(std::move(tf));
                int b = (ins.targetB >= 0) ? ins.targetB : matchPc;
                int a = (ins.targetA >= 0) ? ins.targetA : matchPc;
                stack.push_back({b, st.pos, true, st.caps});
                stack.push_back({a, st.pos, false, st.caps});
            } else if (ins.kind == NfaOpKind::SaveStart) {
                tf.actionDesc = "Capture group start";
                res.frames.push_back(std::move(tf));
                auto nextCaps = st.caps;
                if (ins.groupIndex >= 0 && ins.groupIndex < static_cast<int>(nextCaps.size())) {
                    nextCaps[ins.groupIndex].first = st.pos;
                }
                int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                stack.push_back({nxt, st.pos, false, std::move(nextCaps)});
            } else if (ins.kind == NfaOpKind::SaveEnd) {
                tf.actionDesc = "Capture group end";
                res.frames.push_back(std::move(tf));
                auto nextCaps = st.caps;
                if (ins.groupIndex >= 0 && ins.groupIndex < static_cast<int>(nextCaps.size())) {
                    nextCaps[ins.groupIndex].second = st.pos;
                }
                int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                stack.push_back({nxt, st.pos, false, std::move(nextCaps)});
            } else if (ins.kind == NfaOpKind::AnchorStart ||
                       ins.kind == NfaOpKind::AnchorEnd ||
                       ins.kind == NfaOpKind::AnchorEndAbs ||
                       ins.kind == NfaOpKind::WordBoundary) {
                bool ok = anchorMatches(ins, subj, st.pos, mods);
                tf.actionDesc = ok ? "Assertion matched" : "Assertion failed";
                res.frames.push_back(std::move(tf));
                if (ok) {
                    int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                    stack.push_back({nxt, st.pos, false, st.caps});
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
                                char c1 = (mods & MOD_CASELESS)
                                    ? static_cast<char>(std::tolower(static_cast<unsigned char>(subj[gs + k])))
                                    : subj[gs + k];
                                char c2 = (mods & MOD_CASELESS)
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
                    stack.push_back({nxt, st.pos + advance, false, st.caps});
                }
            } else if (ins.kind == NfaOpKind::LookaheadPos || ins.kind == NfaOpKind::LookaheadNeg) {
                std::vector<DanglingEdge> subEx;
                size_t p = 0; int g = 1; std::string e;
                std::unordered_map<std::string, int> subNames;
                std::vector<NfaInstr> subProg;
                int subEntry = compileAlternation(ins.subPattern, p, flavor, mods, subProg, g, subNames, subEx, e);
                int subMatch = static_cast<int>(subProg.size());
                subProg.push_back(NfaInstr{NfaOpKind::Match});
                patchEdges(subProg, subEx, subMatch);

                MatchSpan dummy;
                TraceResult subRes;
                bool subHit = (e.empty() && subEntry >= 0) &&
                    runBacktracking(subProg, subEntry, subMatch, subj.substr(st.pos), 0,
                                    flavor, mods, std::max(1, g), maxSteps, subRes, dummy);
                bool pass = (ins.kind == NfaOpKind::LookaheadPos) ? subHit : !subHit;
                tf.actionDesc = pass ? "Lookahead passed" : "Lookahead failed";
                res.frames.push_back(std::move(tf));
                if (pass) {
                    int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                    stack.push_back({nxt, st.pos, false, st.caps});
                }
            } else if (ins.kind == NfaOpKind::LookbehindPos || ins.kind == NfaOpKind::LookbehindNeg) {
                bool hit = false;
                for (size_t backStart = 0; backStart <= st.pos; ++backStart) {
                    std::vector<DanglingEdge> subEx;
                    size_t p = 0; int g = 1; std::string e;
                    std::unordered_map<std::string, int> subNames;
                    std::vector<NfaInstr> subProg;
                    int subEntry = compileAlternation(ins.subPattern, p, flavor, mods, subProg, g, subNames, subEx, e);
                    int subMatch = static_cast<int>(subProg.size());
                    subProg.push_back(NfaInstr{NfaOpKind::Match});
                    patchEdges(subProg, subEx, subMatch);

                    MatchSpan dummy;
                    TraceResult subRes;
                    if (e.empty() && subEntry >= 0 &&
                        runBacktracking(subProg, subEntry, subMatch, subj.substr(backStart, st.pos - backStart),
                                        0, flavor, mods, std::max(1, g), maxSteps, subRes, dummy) &&
                        dummy.end == st.pos - backStart) {
                        hit = true;
                        break;
                    }
                }
                bool pass = (ins.kind == NfaOpKind::LookbehindPos) ? hit : !hit;
                tf.actionDesc = pass ? "Lookbehind passed" : "Lookbehind failed";
                res.frames.push_back(std::move(tf));
                if (pass) {
                    int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                    stack.push_back({nxt, st.pos, false, st.caps});
                }
            } else {
                bool hit = (st.pos < subj.size()) && charMatches(ins, subj[st.pos], mods);
                tf.consumedChar = hit;
                tf.actionDesc = hit ? "Consumed char" : "Char mismatch";
                res.frames.push_back(std::move(tf));
                if (hit) {
                    int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                    stack.push_back({nxt, st.pos + 1, false, st.caps});
                }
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
                       ins.kind == NfaOpKind::AnchorEndAbs ||
                       ins.kind == NfaOpKind::WordBoundary) {
                if (anchorMatches(ins, subj, pos, mods)) {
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
