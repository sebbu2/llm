#pragma once
#include <string>
#include <vector>
#include <utility>
#include <cstdint>
#include <cctype>
#include <algorithm>
#include "RegexEngineCatalog.hpp"

enum class NfaOpKind {
    CharLiteral,
    AnyChar,
    CharClass,
    AnchorStart,
    AnchorEnd,
    Split,         // (pcA, pcB) alternation / quantifier branch
    SaveStart,     // capture group start slot
    SaveEnd,       // capture group end slot
    LookaheadPos,  // (?=...)
    LookaheadNeg,  // (?!...)
    LookbehindPos, // (?<=...)
    LookbehindNeg, // (?<!...)
    Match
};

struct NfaInstr {
    NfaOpKind kind = NfaOpKind::Match;
    char ch = '\0';
    bool negatedClass = false;
    std::string classChars;
    bool shorthandDigit = false;
    bool shorthandWord = false;
    bool shorthandSpace = false;
    int targetA = -1;
    int targetB = -1;
    int groupIndex = 0;
    size_t patOffset = 0;
    size_t patLength = 1;
    std::string subPattern; // for lookarounds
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
    std::vector<std::pair<size_t, size_t>> captures; // group -> [start, end)
};

struct MatchSpan {
    size_t start = 0;
    size_t end = 0;
    std::vector<std::pair<size_t, size_t>> groups;
};

struct TraceResult {
    bool ok = false;
    bool truncated = false;
    std::string error;
    std::vector<TraceFrame> frames;
    std::vector<MatchSpan> matches;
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

        std::string pattern = normalizeModifiersAndSyntax(rawPattern, flavor, modifiers, res.error);
        if (!res.error.empty()) return res;

        std::vector<NfaInstr> prog;
        int nextGroup = 1;
        size_t pos = 0;
        int entry = compileAlternation(pattern, pos, flavor, modifiers, prog, nextGroup, res.error);
        if (!res.error.empty() || entry < 0) return res;

        int matchPc = static_cast<int>(prog.size());
        prog.push_back(NfaInstr{NfaOpKind::Match, '\0', false, "", false, false, false, -1, -1, 0,
                                pattern.size(), 0, ""});

        // Connect loose ends to matchPc if needed (handled during compilation; ensure entry valid)
        res.ok = true;

        bool global = (modifiers & MOD_GLOBAL) != 0;
        bool sticky = (modifiers & MOD_STICKY) != 0;
        bool anchored = (modifiers & MOD_ANCHORED) != 0;

        size_t searchStart = 0;
        while (searchStart <= subject.size()) {
            MatchSpan bestMatch;
            bool foundAtPos = false;

            if (flavor.posixEreLongestLeftmost) {
                foundAtPos = runLongestLeftmost(prog, matchPc, subject, searchStart, modifiers, res, bestMatch);
            } else {
                foundAtPos = runBacktracking(prog, matchPc, subject, searchStart, modifiers, res, bestMatch);
            }

            if (res.truncated) break;

            if (foundAtPos) {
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
    static std::string normalizeModifiersAndSyntax(
        const std::string& pat,
        const FlavorSpec& flavor,
        uint32_t& mods,
        std::string& err)
    {
        // Strip leading inline flags like (?ims)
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

        // Convert POSIX BRE \( \), \{m,n\}, and literal +, ?, | into standard NFA tokens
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
            return (mods & MOD_CASELESS) ? static_cast<char>(std::tolower(static_cast<unsigned char>(a))) : a;
        };
        char c = fold(ch);

        if (ins.kind == NfaOpKind::CharLiteral) {
            return c == fold(ins.ch);
        }
        if (ins.kind == NfaOpKind::AnyChar) {
            if (mods & MOD_DOTALL) return true;
            return ch != '\n' && ch != '\r';
        }
        if (ins.kind == NfaOpKind::CharClass) {
            bool hit = false;
            if (ins.shorthandDigit && std::isdigit(static_cast<unsigned char>(ch))) hit = true;
            if (ins.shorthandWord && (std::isalnum(static_cast<unsigned char>(ch)) || ch == '_')) hit = true;
            if (ins.shorthandSpace && std::isspace(static_cast<unsigned char>(ch))) hit = true;

            for (size_t i = 0; i < ins.classChars.size(); ++i) {
                if (i + 2 < ins.classChars.size() && ins.classChars[i + 1] == '-') {
                    char lo = fold(ins.classChars[i]);
                    char hi = fold(ins.classChars[i + 2]);
                    if (c >= lo && c <= hi) hit = true;
                    i += 2;
                } else {
                    if (c == fold(ins.classChars[i])) hit = true;
                }
            }
            return ins.negatedClass ? !hit : hit;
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
        return false;
    }

    // Recursive descent NFA compiler emitting instructions with pattern offsets
    static int compileAlternation(
        const std::string& p, size_t& pos, const FlavorSpec& flavor, uint32_t mods,
        std::vector<NfaInstr>& prog, int& nextGroup, std::string& err)
    {
        std::vector<int> branches;
        branches.push_back(compileConcat(p, pos, flavor, mods, prog, nextGroup, err));
        if (!err.empty()) return -1;

        while (pos < p.size() && p[pos] == '|') {
            size_t barOff = pos;
            ++pos;
            int rhs = compileConcat(p, pos, flavor, mods, prog, nextGroup, err);
            if (!err.empty()) return -1;
            branches.push_back(rhs);
            (void)barOff;
        }

        if (branches.size() == 1) return branches[0];

        // Chain branches via Split nodes
        int curr = branches.back();
        for (int i = static_cast<int>(branches.size()) - 2; i >= 0; --i) {
            NfaInstr sp;
            sp.kind = NfaOpKind::Split;
            sp.targetA = branches[i];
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
        std::vector<NfaInstr>& prog, int& nextGroup, std::string& err)
    {
        // Compile sequence of quantified atoms; link each atom's tail to next atom
        std::vector<std::pair<int, int>> items; // (entryPc, exitPlaceholderOwnerPc)
        while (pos < p.size() && p[pos] != ')' && p[pos] != '|') {
            if ((mods & MOD_EXTENDED) && std::isspace(static_cast<unsigned char>(p[pos]))) {
                ++pos;
                continue;
            }
            if ((mods & MOD_EXTENDED) && p[pos] == '#') {
                while (pos < p.size() && p[pos] != '\n') ++pos;
                continue;
            }
            int atomPc = compileQuantifiedAtom(p, pos, flavor, mods, prog, nextGroup, err);
            if (!err.empty()) return -1;
            items.emplace_back(atomPc, -1);
        }

        if (items.empty()) {
            // Empty epsilon node
            NfaInstr eps;
            eps.kind = NfaOpKind::Split;
            eps.patOffset = pos;
            eps.patLength = 0;
            int idx = static_cast<int>(prog.size());
            prog.push_back(eps);
            return idx;
        }

        // Link dangling -1 targets sequentially
        for (size_t i = 0; i + 1 < items.size(); ++i) {
            linkDangling(prog, items[i].first, items[i + 1].first);
        }
        return items.front().first;
    }

    static void linkDangling(std::vector<NfaInstr>& prog, int pc, int target) {
        if (pc < 0 || pc >= static_cast<int>(prog.size())) return;
        NfaInstr& ins = prog[pc];
        if (ins.kind == NfaOpKind::Match) return;
        if (ins.kind == NfaOpKind::Split) {
            if (ins.targetA < 0) ins.targetA = target;
            else linkDangling(prog, ins.targetA, target);
            if (ins.targetB < 0) ins.targetB = target;
            else linkDangling(prog, ins.targetB, target);
        } else {
            if (ins.targetA < 0) ins.targetA = target;
            else linkDangling(prog, ins.targetA, target);
        }
    }

    static int compileQuantifiedAtom(
        const std::string& p, size_t& pos, const FlavorSpec& flavor, uint32_t mods,
        std::vector<NfaInstr>& prog, int& nextGroup, std::string& err)
    {
        size_t startOff = pos;
        int atomPc = -1;

        if (p[pos] == '(') {
            ++pos;
            bool capturing = true;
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
                    // Named group (?<name>...)
                    size_t gt = p.find('>', pos + 2);
                    if (gt != std::string::npos) pos = gt + 1;
                } else if (p[pos + 1] == 'P' && pos + 2 < p.size() && p[pos + 2] == '<') {
                    // Python (?P<name>...)
                    size_t gt = p.find('>', pos + 3);
                    if (gt != std::string::npos) pos = gt + 1;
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
            } else {
                int grp = capturing ? nextGroup++ : 0;
                int inner = compileAlternation(p, pos, flavor, mods, prog, nextGroup, err);
                if (!err.empty()) return -1;
                if (pos < p.size() && p[pos] == ')') ++pos;

                if (capturing) {
                    NfaInstr endIns;
                    endIns.kind = NfaOpKind::SaveEnd;
                    endIns.groupIndex = grp;
                    endIns.patOffset = pos - 1;
                    endIns.patLength = 1;
                    int endPc = static_cast<int>(prog.size());
                    prog.push_back(endIns);

                    linkDangling(prog, inner, endPc);

                    NfaInstr startIns;
                    startIns.kind = NfaOpKind::SaveStart;
                    startIns.groupIndex = grp;
                    startIns.targetA = inner;
                    startIns.patOffset = startOff;
                    startIns.patLength = pos - startOff;
                    atomPc = static_cast<int>(prog.size());
                    prog.push_back(startIns);
                } else {
                    atomPc = inner;
                }
            }
        } else if (p[pos] == '[') {
            ++pos;
            NfaInstr cls;
            cls.kind = NfaOpKind::CharClass;
            if (pos < p.size() && p[pos] == '^') {
                cls.negatedClass = true;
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
        } else if (p[pos] == '.') {
            NfaInstr dot;
            dot.kind = NfaOpKind::AnyChar;
            dot.patOffset = startOff;
            dot.patLength = 1;
            ++pos;
            atomPc = static_cast<int>(prog.size());
            prog.push_back(dot);
        } else if (p[pos] == '^') {
            NfaInstr anc;
            anc.kind = NfaOpKind::AnchorStart;
            anc.patOffset = startOff;
            anc.patLength = 1;
            ++pos;
            atomPc = static_cast<int>(prog.size());
            prog.push_back(anc);
        } else if (p[pos] == '$') {
            NfaInstr anc;
            anc.kind = NfaOpKind::AnchorEnd;
            anc.patOffset = startOff;
            anc.patLength = 1;
            ++pos;
            atomPc = static_cast<int>(prog.size());
            prog.push_back(anc);
        } else if (p[pos] == '\\' && pos + 1 < p.size()) {
            char n = p[pos + 1];
            NfaInstr ins;
            if (n == 'd' || n == 'D') {
                ins.kind = NfaOpKind::CharClass;
                ins.shorthandDigit = true;
                ins.negatedClass = (n == 'D');
            } else if (n == 'w' || n == 'W') {
                ins.kind = NfaOpKind::CharClass;
                ins.shorthandWord = true;
                ins.negatedClass = (n == 'W');
            } else if (n == 's' || n == 'S') {
                ins.kind = NfaOpKind::CharClass;
                ins.shorthandSpace = true;
                ins.negatedClass = (n == 'S');
            } else {
                ins.kind = NfaOpKind::CharLiteral;
                ins.ch = n;
            }
            ins.patOffset = startOff;
            ins.patLength = 2;
            pos += 2;
            atomPc = static_cast<int>(prog.size());
            prog.push_back(ins);
        } else {
            NfaInstr lit;
            lit.kind = NfaOpKind::CharLiteral;
            lit.ch = p[pos];
            lit.patOffset = startOff;
            lit.patLength = 1;
            ++pos;
            atomPc = static_cast<int>(prog.size());
            prog.push_back(lit);
        }

        // Quantifiers: *, +, ? with optional lazy '?' or ungreedy 'U' modifier
        if (pos < p.size() && (p[pos] == '*' || p[pos] == '+' || p[pos] == '?')) {
            char q = p[pos];
            size_t qOff = pos;
            ++pos;
            bool lazy = false;
            if (pos < p.size() && p[pos] == '?') {
                lazy = true;
                ++pos;
            }
            if (mods & MOD_UNGREEDY) lazy = !lazy;

            size_t totalLen = pos - startOff;
            if (q == '*') {
                NfaInstr sp;
                sp.kind = NfaOpKind::Split;
                sp.patOffset = qOff;
                sp.patLength = totalLen;
                int spPc = static_cast<int>(prog.size());
                prog.push_back(sp);

                linkDangling(prog, atomPc, spPc);
                if (!lazy) {
                    prog[spPc].targetA = atomPc;
                    prog[spPc].targetB = -1; // exit
                } else {
                    prog[spPc].targetA = -1; // exit first
                    prog[spPc].targetB = atomPc;
                }
                atomPc = spPc;
            } else if (q == '+') {
                NfaInstr sp;
                sp.kind = NfaOpKind::Split;
                sp.patOffset = qOff;
                sp.patLength = totalLen;
                int spPc = static_cast<int>(prog.size());
                prog.push_back(sp);

                linkDangling(prog, atomPc, spPc);
                if (!lazy) {
                    prog[spPc].targetA = atomPc;
                    prog[spPc].targetB = -1;
                } else {
                    prog[spPc].targetA = -1;
                    prog[spPc].targetB = atomPc;
                }
            } else if (q == '?') {
                NfaInstr sp;
                sp.kind = NfaOpKind::Split;
                sp.patOffset = qOff;
                sp.patLength = totalLen;
                int spPc = static_cast<int>(prog.size());
                prog.push_back(sp);

                if (!lazy) {
                    prog[spPc].targetA = atomPc;
                    prog[spPc].targetB = -1;
                } else {
                    prog[spPc].targetA = -1;
                    prog[spPc].targetB = atomPc;
                }
                atomPc = spPc;
            }
        }

        return atomPc;
    }

    static bool runBacktracking(
        const std::vector<NfaInstr>& prog, int matchPc,
        const std::string& subj, size_t startPos, uint32_t mods,
        TraceResult& res, MatchSpan& outBest)
    {
        struct State {
            int pc;
            size_t pos;
            bool isBacktrack;
            std::vector<std::pair<size_t, size_t>> caps;
        };

        std::vector<State> stack;
        stack.push_back({prog[0].kind == NfaOpKind::Match ? matchPc : 0, startPos, false,
                         std::vector<std::pair<size_t, size_t>>(8, {std::string::npos, std::string::npos})});

        size_t maxReachedPos = startPos;

        while (!stack.empty()) {
            if (res.frames.size() >= 25000) {
                res.truncated = true;
                return false;
            }

            State st = std::move(stack.back());
            stack.pop_back();

            bool backtracked = st.isBacktrack || (st.pos < maxReachedPos);
            if (st.pos > maxReachedPos) maxReachedPos = st.pos;

            if (st.pc < 0 || st.pc >= static_cast<int>(prog.size())) continue;
            const NfaInstr& ins = prog[st.pc];

            TraceFrame tf;
            tf.step = static_cast<uint32_t>(res.frames.size());
            tf.pc = st.pc;
            tf.patOffset = ins.patOffset;
            tf.patLength = ins.patLength;
            tf.subjStart = startPos;
            tf.subjPos = st.pos;
            tf.isBacktrack = backtracked;
            tf.captures = st.caps;
            tf.activePcs.push_back(st.pc);

            if (st.pc == matchPc) {
                tf.matchedHere = true;
                tf.actionDesc = "Match succeeded";
                res.frames.push_back(std::move(tf));
                outBest.start = startPos;
                outBest.end = st.pos;
                outBest.groups = st.caps;
                return true;
            }

            if (ins.kind == NfaOpKind::Split) {
                tf.actionDesc = backtracked ? "Backtrack to alternate branch" : "Split NFA branch";
                res.frames.push_back(std::move(tf));
                int b = (ins.targetB >= 0) ? ins.targetB : matchPc;
                int a = (ins.targetA >= 0) ? ins.targetA : matchPc;
                // Push fallback branch B first so A is explored first
                stack.push_back({b, st.pos, true, st.caps});
                stack.push_back({a, st.pos, false, st.caps});
            } else if (ins.kind == NfaOpKind::SaveStart) {
                tf.actionDesc = "Capture group start";
                res.frames.push_back(std::move(tf));
                auto nextCaps = st.caps;
                if (ins.groupIndex < static_cast<int>(nextCaps.size())) {
                    nextCaps[ins.groupIndex].first = st.pos;
                }
                int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                stack.push_back({nxt, st.pos, false, std::move(nextCaps)});
            } else if (ins.kind == NfaOpKind::SaveEnd) {
                tf.actionDesc = "Capture group end";
                res.frames.push_back(std::move(tf));
                auto nextCaps = st.caps;
                if (ins.groupIndex < static_cast<int>(nextCaps.size())) {
                    nextCaps[ins.groupIndex].second = st.pos;
                }
                int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                stack.push_back({nxt, st.pos, false, std::move(nextCaps)});
            } else if (ins.kind == NfaOpKind::AnchorStart || ins.kind == NfaOpKind::AnchorEnd) {
                bool ok = anchorMatches(ins, subj, st.pos, mods);
                tf.actionDesc = ok ? "Anchor satisfied" : "Anchor failed";
                res.frames.push_back(std::move(tf));
                if (ok) {
                    int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                    stack.push_back({nxt, st.pos, false, st.caps});
                }
            } else if (ins.kind == NfaOpKind::LookaheadPos || ins.kind == NfaOpKind::LookaheadNeg) {
                FlavorSpec subFlavor = getAllFlavors()[0];
                MatchSpan dummy;
                TraceResult subRes;
                std::string subPat = ins.subPattern;
                size_t p = 0; int g = 1; std::string e;
                std::vector<NfaInstr> subProg;
                compileAlternation(subPat, p, subFlavor, mods, subProg, g, e);
                int subMatch = static_cast<int>(subProg.size());
                subProg.push_back(NfaInstr{NfaOpKind::Match});
                bool subHit = runBacktracking(subProg, subMatch, subj.substr(st.pos), 0, mods, subRes, dummy);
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
                    MatchSpan dummy;
                    TraceResult subRes;
                    size_t p = 0; int g = 1; std::string e;
                    std::vector<NfaInstr> subProg;
                    FlavorSpec subFlavor = getAllFlavors()[0];
                    compileAlternation(ins.subPattern, p, subFlavor, mods, subProg, g, e);
                    int subMatch = static_cast<int>(subProg.size());
                    subProg.push_back(NfaInstr{NfaOpKind::Match});
                    if (runBacktracking(subProg, subMatch, subj.substr(backStart, st.pos - backStart), 0, mods, subRes, dummy) &&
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
                // Character-consuming atom
                bool hit = (st.pos < subj.size()) && charMatches(ins, subj[st.pos], mods);
                tf.consumedChar = hit;
                tf.actionDesc = hit ? "Consumed character" : "Character mismatch";
                res.frames.push_back(std::move(tf));
                if (hit) {
                    int nxt = (ins.targetA >= 0) ? ins.targetA : matchPc;
                    stack.push_back({nxt, st.pos + 1, false, st.caps});
                }
            }
        }
        return false;
    }

    // POSIX ERE / BRE / PHP ereg longest-leftmost NFA step tracer
    static bool runLongestLeftmost(
        const std::vector<NfaInstr>& prog, int matchPc,
        const std::string& subj, size_t startPos, uint32_t mods,
        TraceResult& res, MatchSpan& outBest)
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
            } else if (ins.kind == NfaOpKind::AnchorStart || ins.kind == NfaOpKind::AnchorEnd) {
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
            if (res.frames.size() >= 25000) {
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
            tf.actionDesc = atMatch ? "POSIX candidate match (seeking longest)" : "NFA frontier step";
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
                if (ins.kind == NfaOpKind::CharLiteral || ins.kind == NfaOpKind::AnyChar || ins.kind == NfaOpKind::CharClass) {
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
            return true;
        }
        return false;
    }
};
