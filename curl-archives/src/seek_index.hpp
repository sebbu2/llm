#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct SeekCheckpoint {
    uint64_t uncompressed_offset = 0;
    uint64_t compressed_offset = 0;
    uint64_t compressed_bit_offset = 0;
};

struct IndexedEntry {
    std::string name;
    uint64_t data_offset = 0; // uncompressed byte offset inside archive/track
    uint64_t size = 0;
    bool is_dir = false;
};

struct SeekIndex {
    std::string format; // "tar", "bin_cue", "tar.gz", "tar.bz2", "tar.xz", "tar.zst"
    std::string source_path;
    uint64_t compressed_size = 0;
    uint64_t uncompressed_size = 0;
    std::vector<SeekCheckpoint> checkpoints;
    std::vector<IndexedEntry> entries;

    void save_json(const std::string& out_path) const;
    static SeekIndex load_json(const std::string& in_path);
    static SeekIndex build_from_local(const std::string& input_path,
                                      const std::string& cue_path = "",
                                      uint64_t checkpoint_interval = 1048576);
    const SeekCheckpoint* floor_checkpoint_for_uncompressed(uint64_t uncomp_off) const;
    const IndexedEntry* find_entry(const std::string& entry_name) const;
};