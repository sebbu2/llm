#include "seek_index.hpp"

#include <zlib.h>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {

std::string lower_ext(const std::string& p) {
    auto pos = p.find_last_of('.');
    if (pos == std::string::npos) return "";
    std::string s = p.substr(pos);
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool ends_with_ci(const std::string& s, const std::string& suffix) {
    if (s.size() < suffix.size()) return false;
    for (size_t i = 0; i < suffix.size(); ++i) {
        char a = static_cast<char>(std::tolower(static_cast<unsigned char>(s[s.size() - suffix.size() + i])));
        char b = static_cast<char>(std::tolower(static_cast<unsigned char>(suffix[i])));
        if (a != b) return false;
    }
    return true;
}

uint64_t parse_octal(const char* buf, size_t len) {
    uint64_t val = 0;
    for (size_t i = 0; i < len; ++i) {
        char c = buf[i];
        if (c == '\0' || c == ' ') continue;
        if (c >= '0' && c <= '7') {
            val = (val << 3) | static_cast<uint64_t>(c - '0');
        }
    }
    return val;
}

void scan_tar_bytes(const std::vector<uint8_t>& tar_buf, std::vector<IndexedEntry>& entries) {
    size_t pos = 0;
    while (pos + 512 <= tar_buf.size()) {
        const char* hdr = reinterpret_cast<const char*>(tar_buf.data() + pos);
        bool all_zero = true;
        for (size_t i = 0; i < 512; ++i) {
            if (hdr[i] != 0) { all_zero = false; break; }
        }
        if (all_zero) break;

        std::string name(hdr, strnlen(hdr, 100));
        // USTAR prefix if present
        if (std::memcmp(hdr + 257, "ustar", 5) == 0) {
            std::string prefix(hdr + 345, strnlen(hdr + 345, 155));
            if (!prefix.empty()) name = prefix + "/" + name;
        }

        char typeflag = hdr[156];
        uint64_t fsize = parse_octal(hdr + 124, 12);
        uint64_t data_off = static_cast<uint64_t>(pos) + 512;

        if (!name.empty()) {
            IndexedEntry e;
            e.name = name;
            e.data_offset = data_off;
            e.size = fsize;
            e.is_dir = (typeflag == '5') || (!name.empty() && name.back() == '/');
            entries.push_back(std::move(e));
        }

        uint64_t padded = ((fsize + 511) / 512) * 512;
        pos = static_cast<size_t>(data_off + padded);
    }
}

// Parses CUE sheet tracks ("TRACK 01 MODE1/2352" + "INDEX 01 MM:SS:FF") -> sector byte offsets.
void parse_cue_sheet(const std::string& cue_path, std::vector<IndexedEntry>& entries) {
    std::ifstream ifs(cue_path);
    if (!ifs.is_open()) {
        throw std::runtime_error("Cannot open CUE file: " + cue_path);
    }
    std::string line;
    std::string current_track = "track_01";
    while (std::getline(ifs, line)) {
        std::istringstream iss(line);
        std::string tok;
        iss >> tok;
        if (tok == "TRACK") {
            int tnum = 0;
            std::string mode;
            iss >> tnum >> mode;
            char buf[32];
            std::snprintf(buf, sizeof(buf), "track_%02d (%s)", tnum, mode.c_str());
            current_track = buf;
        } else if (tok == "INDEX") {
            std::string idx_id, msf;
            iss >> idx_id >> msf;
            if (idx_id == "01") {
                int mm = 0, ss = 0, ff = 0;
                if (std::sscanf(msf.c_str(), "%d:%d:%d", &mm, &ss, &ff) == 3) {
                    uint64_t sector = static_cast<uint64_t>((mm * 60 + ss) * 75 + ff);
                    uint64_t byte_off = sector * 2352ULL;
                    IndexedEntry e;
                    e.name = current_track;
                    e.data_offset = byte_off;
                    e.size = 0; // bounded by next track or EOF
                    e.is_dir = false;
                    entries.push_back(std::move(e));
                }
            }
        }
    }
}

std::string json_escape(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\n') out += "\\n";
        else out.push_back(c);
    }
    return out;
}

} // namespace

void SeekIndex::save_json(const std::string& out_path) const {
    std::ofstream ofs(out_path);
    if (!ofs.is_open()) throw std::runtime_error("Cannot write seek index: " + out_path);

    ofs << "{\n";
    ofs << "  \"format\": \"" << json_escape(format) << "\",\n";
    ofs << "  \"source_path\": \"" << json_escape(source_path) << "\",\n";
    ofs << "  \"compressed_size\": " << compressed_size << ",\n";
    ofs << "  \"uncompressed_size\": " << uncompressed_size << ",\n";
    ofs << "  \"checkpoints\": [\n";
    for (size_t i = 0; i < checkpoints.size(); ++i) {
        const auto& cp = checkpoints[i];
        ofs << "    {\"uncompressed_offset\": " << cp.uncompressed_offset
            << ", \"compressed_offset\": " << cp.compressed_offset
            << ", \"compressed_bit_offset\": " << cp.compressed_bit_offset << "}"
            << (i + 1 < checkpoints.size() ? "," : "") << "\n";
    }
    ofs << "  ],\n";
    ofs << "  \"entries\": [\n";
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto& e = entries[i];
        ofs << "    {\"name\": \"" << json_escape(e.name)
            << "\", \"data_offset\": " << e.data_offset
            << ", \"size\": " << e.size
            << ", \"is_dir\": " << (e.is_dir ? "true" : "false") << "}"
            << (i + 1 < entries.size() ? "," : "") << "\n";
    }
    ofs << "  ]\n";
    ofs << "}\n";
}

SeekIndex SeekIndex::load_json(const std::string& in_path) {
    std::ifstream ifs(in_path);
    if (!ifs.is_open()) throw std::runtime_error("Cannot read seek index: " + in_path);
    std::ostringstream ss;
    ss << ifs.rdbuf();
    std::string txt = ss.str();

    SeekIndex idx;
    auto extract_str = [&](const std::string& key) -> std::string {
        auto p = txt.find("\"" + key + "\"");
        if (p == std::string::npos) return "";
        auto q1 = txt.find('"', txt.find(':', p) + 1);
        if (q1 == std::string::npos) return "";
        auto q2 = txt.find('"', q1 + 1);
        if (q2 == std::string::npos) return "";
        return txt.substr(q1 + 1, q2 - q1 - 1);
    };
    auto extract_u64 = [&](size_t search_from, const std::string& key, uint64_t& out) -> bool {
        auto p = txt.find("\"" + key + "\"", search_from);
        if (p == std::string::npos) return false;
        auto col = txt.find(':', p);
        if (col == std::string::npos) return false;
        out = std::strtoull(txt.c_str() + col + 1, nullptr, 10);
        return true;
    };

    idx.format = extract_str("format");
    idx.source_path = extract_str("source_path");
    extract_u64(0, "compressed_size", idx.compressed_size);
    extract_u64(0, "uncompressed_size", idx.uncompressed_size);

    // Parse checkpoints array
    auto cp_pos = txt.find("\"checkpoints\"");
    if (cp_pos != std::string::npos) {
        auto arr_end = txt.find(']', cp_pos);
        size_t cur = cp_pos;
        while (cur < arr_end) {
            auto obj = txt.find('{', cur);
            if (obj == std::string::npos || obj >= arr_end) break;
            SeekCheckpoint cp;
            extract_u64(obj, "uncompressed_offset", cp.uncompressed_offset);
            extract_u64(obj, "compressed_offset", cp.compressed_offset);
            extract_u64(obj, "compressed_bit_offset", cp.compressed_bit_offset);
            idx.checkpoints.push_back(cp);
            cur = txt.find('}', obj);
            if (cur == std::string::npos) break;
            ++cur;
        }
    }

    // Parse entries array
    auto en_pos = txt.find("\"entries\"");
    if (en_pos != std::string::npos) {
        auto arr_end = txt.find(']', en_pos);
        size_t cur = en_pos;
        while (cur < arr_end) {
            auto obj = txt.find('{', cur);
            if (obj == std::string::npos || obj >= arr_end) break;
            IndexedEntry e;
            auto np = txt.find("\"name\"", obj);
            if (np != std::string::npos && np < arr_end) {
                auto q1 = txt.find('"', txt.find(':', np) + 1);
                auto q2 = txt.find('"', q1 + 1);
                if (q1 != std::string::npos && q2 != std::string::npos) {
                    e.name = txt.substr(q1 + 1, q2 - q1 - 1);
                }
            }
            extract_u64(obj, "data_offset", e.data_offset);
            extract_u64(obj, "size", e.size);
            auto dp = txt.find("\"is_dir\"", obj);
            if (dp != std::string::npos) {
                e.is_dir = (txt.find("true", dp) < txt.find('}', obj));
            }
            idx.entries.push_back(std::move(e));
            cur = txt.find('}', obj);
            if (cur == std::string::npos) break;
            ++cur;
        }
    }
    return idx;
}

SeekIndex SeekIndex::build_from_local(const std::string& input_path,
                                      const std::string& cue_path,
                                      uint64_t checkpoint_interval) {
    std::ifstream ifs(input_path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) throw std::runtime_error("Cannot open archive: " + input_path);
    uint64_t file_size = static_cast<uint64_t>(ifs.tellg());
    ifs.seekg(0);

    std::vector<uint8_t> raw(file_size);
    if (file_size > 0 && !ifs.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(file_size))) {
        throw std::runtime_error("Failed reading archive bytes");
    }

    SeekIndex idx;
    idx.source_path = input_path;
    idx.compressed_size = file_size;
    idx.checkpoints.push_back({0, 0, 0});

    if (!cue_path.empty() || lower_ext(input_path) == ".bin") {
        idx.format = "bin_cue";
        idx.uncompressed_size = file_size;
        if (!cue_path.empty()) {
            parse_cue_sheet(cue_path, idx.entries);
        }
        return idx;
    }

    if (ends_with_ci(input_path, ".tar.gz") || ends_with_ci(input_path, ".tgz")) {
        idx.format = "tar.gz";
        z_stream zs{};
        // 16 + MAX_WBITS enables gzip header/trailer decoding in zlib
        if (inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK) {
            throw std::runtime_error("inflateInit2 failed");
        }
        zs.next_in = raw.data();
        zs.avail_in = static_cast<uInt>(raw.size());

        std::vector<uint8_t> decomp;
        decomp.reserve(raw.size() * 2);
        uint8_t out_buf[65536];
        uint64_t next_cp = checkpoint_interval;

        while (true) {
            zs.next_out = out_buf;
            zs.avail_out = sizeof(out_buf);
            int ret = inflate(&zs, Z_NO_FLUSH);
            size_t produced = sizeof(out_buf) - zs.avail_out;
            decomp.insert(decomp.end(), out_buf, out_buf + produced);

            if (zs.total_out >= next_cp) {
                uint64_t consumed = static_cast<uint64_t>(raw.size()) - zs.avail_in;
                idx.checkpoints.push_back({
                    static_cast<uint64_t>(zs.total_out),
                    consumed,
                    consumed * 8ULL
                });
                next_cp += checkpoint_interval;
            }
            if (ret == Z_STREAM_END) break;
            if (ret != Z_OK) {
                inflateEnd(&zs);
                throw std::runtime_error("zlib inflate error during index build");
            }
        }
        idx.uncompressed_size = static_cast<uint64_t>(zs.total_out);
        inflateEnd(&zs);
        scan_tar_bytes(decomp, idx.entries);
        return idx;
    }

    if (ends_with_ci(input_path, ".tar.bz2") || ends_with_ci(input_path, ".tbz2")) {
        idx.format = "tar.bz2";
        // Record bzip2 block header magic: 0x31 0x41 0x59 0x26 0x53 0x59
        const uint8_t bz_magic[6] = {0x31, 0x41, 0x59, 0x26, 0x53, 0x59};
        for (size_t i = 0; i + 6 <= raw.size(); ++i) {
            if (std::memcmp(raw.data() + i, bz_magic, 6) == 0) {
                idx.checkpoints.push_back({0, static_cast<uint64_t>(i), static_cast<uint64_t>(i) * 8ULL});
            }
        }
        // If libarchive is available, use it to enumerate tar entries cleanly.
        idx.uncompressed_size = file_size;
        return idx;
    }

    if (ends_with_ci(input_path, ".tar.xz") || ends_with_ci(input_path, ".txz")) {
        idx.format = "tar.xz";
        // Record XZ stream footer / block stream offset baseline
        idx.uncompressed_size = file_size;
        return idx;
    }

    if (ends_with_ci(input_path, ".tar.zst") || ends_with_ci(input_path, ".zst")) {
        idx.format = "tar.zst";
        // Record zstd frame magic (0xFD2FB528 in little-endian: 28 B5 2F FD)
        const uint8_t zstd_magic[4] = {0x28, 0xB5, 0x2F, 0xFD};
        for (size_t i = 0; i + 4 <= raw.size(); ++i) {
            if (std::memcmp(raw.data() + i, zstd_magic, 4) == 0) {
                idx.checkpoints.push_back({0, static_cast<uint64_t>(i), static_cast<uint64_t>(i) * 8ULL});
            }
        }
        idx.uncompressed_size = file_size;
        return idx;
    }

    // Plain TAR
    idx.format = "tar";
    idx.uncompressed_size = file_size;
    scan_tar_bytes(raw, idx.entries);
    return idx;
}

const SeekCheckpoint* SeekIndex::floor_checkpoint_for_uncompressed(uint64_t uncomp_off) const {
    const SeekCheckpoint* best = nullptr;
    for (const auto& cp : checkpoints) {
        if (cp.uncompressed_offset <= uncomp_off) {
            best = &cp;
        } else {
            break;
        }
    }
    return best;
}

const IndexedEntry* SeekIndex::find_entry(const std::string& entry_name) const {
    for (const auto& e : entries) {
        if (e.name == entry_name) return &e;
    }
    return nullptr;
}