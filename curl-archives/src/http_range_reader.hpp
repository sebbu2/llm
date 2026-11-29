#pragma once

#include "curlrc.hpp"
#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct RangeResult {
    std::vector<uint8_t> data;
    uint64_t total_size = 0;
    bool partial = false;
    bool full_body_returned = false;
};

class HttpRangeReader {
public:
    HttpRangeReader(const CliConfig& base_cfg,
                    std::string url,
                    size_t block_size = 131072,
                    int max_retries = 5);

    uint64_t size();
    RangeResult read_range(uint64_t offset, size_t length);
    std::vector<uint8_t> read_exact(uint64_t offset, size_t length);
	bool verbose() const { return base_cfg_.verbose; }
    const std::string& last_error() const { return last_error_; }

private:
    CliConfig base_cfg_;
    std::string url_;
    size_t block_size_;
    int max_retries_;
    bool known_size_ = false;
    uint64_t total_size_ = 0;
    std::map<uint64_t, std::vector<uint8_t>> block_cache_;
	std::string last_error_;
    long last_http_code_ = 0;

    RangeResult perform_range_request(const std::string& range_spec);
    std::vector<uint8_t> fetch_cached_block(uint64_t block_idx);
};