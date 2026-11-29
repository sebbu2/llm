#pragma once

#include "http_range_reader.hpp"
#include "seek_index.hpp"
#include <string>
#include <vector>

struct ArchiveEntryInfo {
    std::string path;
    uint64_t size = 0;
    bool is_dir = false;
};

class ArchiveEngine {
public:
    ArchiveEngine(HttpRangeReader& reader, const SeekIndex* index = nullptr);

    std::vector<ArchiveEntryInfo> list_entries();
    std::vector<uint8_t> extract_entry(const std::string& entry_path);
    void extract_entries_to_dir(const std::vector<std::string>& entry_paths,
                                const std::string& out_dir);
	std::string last_step_error() const { return last_error_; }

private:
    HttpRangeReader& reader_;
    const SeekIndex* index_;
	std::string last_error_;
};