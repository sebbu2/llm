#pragma once
#include <string>
#include <vector>
#include <cstdint>
#include <sstream>
#include <algorithm>

struct QspAction {
    std::u16string image;
    std::u16string name;
    std::u16string code;
};

struct QspLocation {
    std::u16string name;
    std::u16string desc;
    std::u16string code;
    std::vector<QspAction> actions;
};

enum class QspFileType {
    Unknown,
    QspModern,      // QSPGAME (.qsp)
    QspOldGam,      // Ancien format (.gam)
    QspSavedGame,   // QSPSAVEDGAME (.sav)
    QspsScript      // Format texte TXT2GAM (.qsps)
};

class QspParser {
public:
    static constexpr int QSP_CODREMOV = 5;

    QspFileType fileType = QspFileType::Unknown;
    bool isEncrypted = false;
    std::u16string password;
    std::u16string generatorInfo;
    std::vector<QspLocation> locations;
    std::vector<std::u16string> rawDecodedLines; // Utile pour .sav et .qsps

    // Conversion UTF-16 <-> UTF-8
    static std::string U16ToUtf8(const std::u16string& u16) {
        std::string out;
        out.reserve(u16.size() * 2);
        for (size_t i = 0; i < u16.size(); ++i) {
            uint32_t cp = u16[i];
            if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < u16.size()) {
                uint32_t low = u16[++i];
                cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
            }
            if (cp < 0x80) {
                out.push_back(static_cast<char>(cp));
            } else if (cp < 0x800) {
                out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else if (cp < 0x10000) {
                out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else {
                out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
        }
        return out;
    }

    static std::u16string Utf8ToU16(const std::string& utf8) {
        std::u16string out;
        size_t i = 0;
        while (i < utf8.size()) {
            uint32_t cp = 0;
            uint8_t c = static_cast<uint8_t>(utf8[i]);
            if (c < 0x80) { cp = c; i += 1; }
            else if ((c & 0xE0) == 0xC0 && i + 1 < utf8.size()) {
                cp = ((c & 0x1F) << 6) | (static_cast<uint8_t>(utf8[i + 1]) & 0x3F); i += 2;
            } else if ((c & 0xF0) == 0xE0 && i + 2 < utf8.size()) {
                cp = ((c & 0x0F) << 12) | ((static_cast<uint8_t>(utf8[i + 1]) & 0x3F) << 6) | (static_cast<uint8_t>(utf8[i + 2]) & 0x3F); i += 3;
            } else if ((c & 0xF8) == 0xF0 && i + 3 < utf8.size()) {
                cp = ((c & 0x07) << 18) | ((static_cast<uint8_t>(utf8[i + 1]) & 0x3F) << 12) | ((static_cast<uint8_t>(utf8[i + 2]) & 0x3F) << 6) | (static_cast<uint8_t>(utf8[i + 3]) & 0x3F); i += 4;
            } else { cp = '?'; i += 1; }
            if (cp <= 0xFFFF) out.push_back(static_cast<char16_t>(cp));
            else {
                cp -= 0x10000;
                out.push_back(static_cast<char16_t>(0xD800 + (cp >> 10)));
                out.push_back(static_cast<char16_t>(0xDC00 + (cp & 0x3FF)));
            }
        }
        return out;
    }

    static std::u16string Cp1251ToU16(const uint8_t* data, size_t len, bool decodeShift) {
        static const uint16_t cp1251_80_FF[128] = {
            0x0402,0x0403,0x201A,0x0453,0x201E,0x2026,0x2020,0x2021,0x20AC,0x2030,0x0409,0x2039,0x040A,0x040C,0x040B,0x040F,
            0x0452,0x2018,0x2019,0x201C,0x201D,0x2022,0x2013,0x2014,0x0020,0x2122,0x0459,0x203A,0x045A,0x045C,0x045B,0x045F,
            0x00A0,0x040E,0x045E,0x0408,0x00A4,0x0490,0x00A6,0x00A7,0x0401,0x00A9,0x0404,0x00AB,0x00AC,0x00AD,0x00AE,0x0407,
            0x00B0,0x00B1,0x0406,0x0456,0x0491,0x00B5,0x00B6,0x00B7,0x0451,0x2116,0x0454,0x00BB,0x0458,0x0405,0x0455,0x0457,
            0x0410,0x0411,0x0412,0x0413,0x0414,0x0415,0x0416,0x0417,0x0418,0x0419,0x041A,0x041B,0x041C,0x041D,0x041E,0x041F,
            0x0420,0x0421,0x0422,0x0423,0x0424,0x0425,0x0426,0x0427,0x0428,0x0429,0x042A,0x042B,0x042C,0x042D,0x042E,0x042F,
            0x0430,0x0431,0x0432,0x0433,0x0434,0x0435,0x0436,0x0437,0x0438,0x0439,0x043A,0x043B,0x043C,0x043D,0x043E,0x043F,
            0x0440,0x0441,0x0442,0x0443,0x0444,0x0445,0x0446,0x0447,0x0448,0x0449,0x044A,0x044B,0x044C,0x044D,0x044E,0x044F
        };
        std::u16string res;
        res.reserve(len);
        for (size_t i = 0; i < len; ++i) {
            uint8_t b = data[i];
            if (decodeShift) {
                if (b == static_cast<uint8_t>(-QSP_CODREMOV)) {
                    res.push_back(static_cast<char16_t>(QSP_CODREMOV));
                    continue;
                }
                b = static_cast<uint8_t>(b + QSP_CODREMOV);
            }
            if (b < 0x80) res.push_back(static_cast<char16_t>(b));
            else res.push_back(static_cast<char16_t>(cp1251_80_FF[b - 0x80]));
        }
        return res;
    }

    static std::u16string DecodeShiftU16(const std::u16string& line) {
        std::u16string res;
        res.reserve(line.size());
        for (char16_t ch : line) {
            res.push_back(static_cast<char16_t>(ch + QSP_CODREMOV));
        }
        return res;
    }

    static std::u16string NormalizeNewlines(const std::u16string& s) {
        std::u16string out;
        out.reserve(s.size());
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == u'\r') {
                if (i + 1 < s.size() && s[i + 1] == u'\n') ++i;
                out.push_back(u'\n');
            } else {
                out.push_back(s[i]);
            }
        }
        return out;
    }

    bool Parse(const std::vector<uint8_t>& buffer) {
        if (buffer.size() < 4) return false;

        // 1. Détection UTF-16LE (standard QSP moderne : "QSPGAME" -> 'Q' 0x00 'S' 0x00...)
        bool isUtf16LE = false;
        size_t offset = 0;
        if (buffer.size() >= 2 && buffer[0] == 0xFF && buffer[1] == 0xFE) {
            isUtf16LE = true;
            offset = 2;
        } else if (buffer.size() >= 14 &&
                   buffer[0] == 'Q' && buffer[1] == 0 &&
                   buffer[2] == 'S' && buffer[3] == 0 &&
                   buffer[4] == 'P' && buffer[5] == 0) {
            isUtf16LE = true;
        }

        // Vérification alternative pour fichier .qsps en UTF-16LE commençant par "# "
        if (!isUtf16LE && buffer.size() >= 4 && buffer[0] == '#' && buffer[1] == 0 && buffer[2] == ' ' && buffer[3] == 0) {
            isUtf16LE = true;
        }

        if (isUtf16LE) {
            return ParseUtf16(buffer, offset);
        }
        return ParseSingleByteOrUtf8(buffer);
    }

    // Génère le contenu du fichier .qsps (compatible txt2gam)
    std::string GenerateQsps() const {
        std::u16string out;
        out += u"QSP-Game\n";
        out += u"Locations: " + Utf8ToU16(std::to_string(locations.size())) + u"\n\n";

        for (const auto& loc : locations) {
            out += u"# " + loc.name + u"\n";
            if (!loc.desc.empty() || !loc.actions.empty()) {
                out += u"! BASE\n";
                if (!loc.desc.empty()) {
                    out += u"*P '" + EscapeQuotes(NormalizeNewlines(loc.desc)) + u"'\n";
                }
                for (const auto& act : loc.actions) {
                    out += u"ACT '" + EscapeQuotes(act.name) + u"'";
                    if (!act.image.empty()) {
                        out += u", '" + EscapeQuotes(act.image) + u"'";
                    }
                    out += u":\n";
                    std::u16string actCode = NormalizeNewlines(act.code);
                    std::istringstream iss(U16ToUtf8(actCode));
                    std::string line;
                    while (std::getline(iss, line)) {
                        out += u"\t" + Utf8ToU16(line) + u"\n";
                    }
                    out += u"END\n";
                }
                out += u"! END BASE\n";
            }
            if (!loc.code.empty()) {
                out += NormalizeNewlines(loc.code) + u"\n";
            }
            out += u"-- " + loc.name + u" ---------------------------------\n\n";
        }
        return U16ToUtf8(out);
    }

    // Génère le contenu du fichier .txt (format lisible normal)
    std::string GenerateNormalTxt() const {
        if (fileType == QspFileType::QspSavedGame) {
            std::u16string out = u"=== QSP SAVED GAME ===\n\n";
            for (size_t i = 0; i < rawDecodedLines.size(); ++i) {
                out += u"[" + Utf8ToU16(std::to_string(i)) + u"] " + NormalizeNewlines(rawDecodedLines[i]) + u"\n";
            }
            return U16ToUtf8(out);
        }

        if (fileType == QspFileType::QspsScript) {
            std::u16string out = u"=== QSP SCRIPT (NORMALIZED TEXT) ===\n\n";
            for (const auto& line : rawDecodedLines) {
                out += line + u"\n";
            }
            return U16ToUtf8(out);
        }

        std::u16string out;
        out += u"Format: " + std::u16string(fileType == QspFileType::QspOldGam ? u"QSP Legacy (.gam)" : u"QSP Modern (.qsp)") + u"\n";
        if (!generatorInfo.empty()) out += u"Generator: " + generatorInfo + u"\n";
        out += u"Locations: " + Utf8ToU16(std::to_string(locations.size())) + u"\n";
        out += u"========================================\n\n";

        for (size_t idx = 0; idx < locations.size(); ++idx) {
            const auto& loc = locations[idx];
            out += u"[" + Utf8ToU16(std::to_string(idx + 1)) + u"] LOCATION: " + loc.name + u"\n";
            out += u"----------------------------------------\n";
            if (!loc.desc.empty()) {
                out += u"--- Description ---\n" + NormalizeNewlines(loc.desc) + u"\n\n";
            }
            if (!loc.actions.empty()) {
                out += u"--- Actions (" + Utf8ToU16(std::to_string(loc.actions.size())) + u") ---\n";
                for (const auto& act : loc.actions) {
                    out += u"  * " + act.name;
                    if (!act.image.empty()) out += u" [Image: " + act.image + u"]";
                    out += u"\n";
                    if (!act.code.empty()) {
                        out += NormalizeNewlines(act.code) + u"\n";
                    }
                }
                out += u"\n";
            }
            if (!loc.code.empty()) {
                out += u"--- Code ---\n" + NormalizeNewlines(loc.code) + u"\n";
            }
            out += u"\n";
        }
        return U16ToUtf8(out);
    }

private:
    static std::u16string EscapeQuotes(const std::u16string& s) {
        std::u16string out;
        out.reserve(s.size());
        for (char16_t c : s) {
            if (c == u'\'') out += u"''";
            else out.push_back(c);
        }
        return out;
    }

    bool ParseUtf16(const std::vector<uint8_t>& buffer, size_t offset) {
        std::vector<std::u16string> lines;
        std::u16string current;
        for (size_t i = offset; i + 1 < buffer.size(); i += 2) {
            char16_t ch = static_cast<char16_t>(buffer[i] | (buffer[i + 1] << 8));
            if (ch == u'\r') {
                if (i + 3 < buffer.size() && (buffer[i + 2] | (buffer[i + 3] << 8)) == u'\n') {
                    i += 2;
                }
                lines.push_back(std::move(current));
                current.clear();
            } else if (ch == u'\n') {
                lines.push_back(std::move(current));
                current.clear();
            } else {
                current.push_back(ch);
            }
        }
        if (!current.empty()) lines.push_back(std::move(current));
        if (lines.empty()) return false;

        if (lines[0] == u"QSPGAME") {
            fileType = QspFileType::QspModern;
            return ParseModernQspLines(lines, true, false);
        }
        if (lines[0] == u"QSPSAVEDGAME") {
            fileType = QspFileType::QspSavedGame;
            rawDecodedLines.push_back(lines[0]);
            for (size_t i = 1; i < lines.size(); ++i) {
                rawDecodedLines.push_back(DecodeShiftU16(lines[i]));
            }
            return true;
        }
        if (IsQspsHeader(lines)) {
            fileType = QspFileType::QspsScript;
            rawDecodedLines = std::move(lines);
            return true;
        }
        return false;
    }

    bool ParseSingleByteOrUtf8(const std::vector<uint8_t>& buffer) {
        // Découpage brut en lignes octets
        std::vector<std::vector<uint8_t>> rawLines;
        std::vector<uint8_t> cur;
        size_t offset = 0;
        bool hasUtf8Bom = false;
        if (buffer.size() >= 3 && buffer[0] == 0xEF && buffer[1] == 0xBB && buffer[2] == 0xBF) {
            hasUtf8Bom = true;
            offset = 3;
        }

        for (size_t i = offset; i < buffer.size(); ++i) {
            if (buffer[i] == '\r') {
                if (i + 1 < buffer.size() && buffer[i + 1] == '\n') ++i;
                rawLines.push_back(std::move(cur));
                cur.clear();
            } else if (buffer[i] == '\n') {
                rawLines.push_back(std::move(cur));
                cur.clear();
            } else {
                cur.push_back(buffer[i]);
            }
        }
        if (!cur.empty()) rawLines.push_back(std::move(cur));
        if (rawLines.empty()) return false;

        std::string firstLine(rawLines[0].begin(), rawLines[0].end());

        // Format QSPGAME en CP1251 (anciens jeux QSP 5.x)
        if (firstLine == "QSPGAME") {
            fileType = QspFileType::QspModern;
            std::vector<std::u16string> u16Lines;
            u16Lines.push_back(u"QSPGAME");
            for (size_t i = 1; i < rawLines.size(); ++i) {
                u16Lines.push_back(Cp1251ToU16(rawLines[i].data(), rawLines[i].size(), true));
            }
            return ParseModernQspLines(u16Lines, false, true);
        }

        // Format QSPSAVEDGAME en CP1251
        if (firstLine == "QSPSAVEDGAME") {
            fileType = QspFileType::QspSavedGame;
            rawDecodedLines.push_back(u"QSPSAVEDGAME");
            for (size_t i = 1; i < rawLines.size(); ++i) {
                rawDecodedLines.push_back(Cp1251ToU16(rawLines[i].data(), rawLines[i].size(), true));
            }
            return true;
        }

        // Ancien format .gam : la ligne 0 est le nombre entier de locations
        if (!hasUtf8Bom && rawLines.size() > 30 && !firstLine.empty() &&
            std::all_of(firstLine.begin(), firstLine.end(), ::isdigit)) {
            int locCount = std::stoi(firstLine);
            if (locCount > 0 && static_cast<size_t>(30 + locCount * 43) <= rawLines.size()) {
                fileType = QspFileType::QspOldGam;
                return ParseOldGamLines(rawLines, locCount);
            }
        }

        // Format script texte .qsps (UTF-8)
        std::vector<std::u16string> u16Lines;
        for (const auto& rl : rawLines) {
            u16Lines.push_back(Utf8ToU16(std::string(rl.begin(), rl.end())));
        }
        if (IsQspsHeader(u16Lines)) {
            fileType = QspFileType::QspsScript;
            rawDecodedLines = std::move(u16Lines);
            return true;
        }

        return false;
    }

    static bool IsQspsHeader(const std::vector<std::u16string>& lines) {
        // Un fichier .qsps valide contient au moins une déclaration de location "# ..." et une fermeture "--"
        bool hasLocStart = false;
        bool hasLocEnd = false;
        for (const auto& l : lines) {
            if (l.size() >= 2 && l[0] == u'#' && l[1] == u' ') hasLocStart = true;
            if (l.size() >= 2 && l[0] == u'-' && l[1] == u'-') hasLocEnd = true;
            if (hasLocStart && hasLocEnd) return true;
        }
        return false;
    }

    bool ParseModernQspLines(const std::vector<std::u16string>& lines, bool needShiftDecode, bool alreadyDecoded) {
        if (lines.size() < 4) return false;
        auto getLine = [&](size_t idx) -> std::u16string {
            if (alreadyDecoded) return lines[idx];
            return needShiftDecode ? DecodeShiftU16(lines[idx]) : lines[idx];
        };

        generatorInfo = getLine(1);
        password = getLine(2);
        if (!password.empty() && password != u"No" && password != u"NO") {
            isEncrypted = true;
        }

        int locCount = 0;
        try {
            locCount = std::stoi(U16ToUtf8(getLine(3)));
        } catch (...) {
            return false;
        }
        if (locCount <= 0) return false;

        size_t idx = 4;
        for (int i = 0; i < locCount && idx + 3 < lines.size(); ++i) {
            QspLocation loc;
            loc.name = getLine(idx++);
            loc.desc = getLine(idx++);
            loc.code = getLine(idx++);
            int actCount = 0;
            try {
                actCount = std::stoi(U16ToUtf8(getLine(idx++)));
            } catch (...) {
                return false;
            }
            for (int a = 0; a < actCount && idx + 2 < lines.size(); ++a) {
                QspAction act;
                act.image = getLine(idx++);
                act.name = getLine(idx++);
                act.code = getLine(idx++);
                loc.actions.push_back(std::move(act));
            }
            locations.push_back(std::move(loc));
        }
        return !locations.empty();
    }

    bool ParseOldGamLines(const std::vector<std::vector<uint8_t>>& rawLines, int locCount) {
        size_t idx = 30;
        for (int i = 0; i < locCount && idx + 42 < rawLines.size(); ++i) {
            QspLocation loc;
            loc.name = Cp1251ToU16(rawLines[idx].data(), rawLines[idx].size(), true); idx++;
            loc.desc = Cp1251ToU16(rawLines[idx].data(), rawLines[idx].size(), true); idx++;
            loc.code = Cp1251ToU16(rawLines[idx].data(), rawLines[idx].size(), true); idx++;
            for (int a = 0; a < 20; ++a) {
                QspAction act;
                act.name = Cp1251ToU16(rawLines[idx].data(), rawLines[idx].size(), true); idx++;
                act.code = Cp1251ToU16(rawLines[idx].data(), rawLines[idx].size(), true); idx++;
                if (!act.name.empty() || !act.code.empty()) {
                    loc.actions.push_back(std::move(act));
                }
            }
            locations.push_back(std::move(loc));
        }
        return !locations.empty();
    }
};
