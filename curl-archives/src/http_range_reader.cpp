#include "http_range_reader.hpp"

#include <iostream>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <thread>

namespace {

struct TransferState {
    std::vector<uint8_t> body;
    std::string retry_after_raw;
    std::string content_range_raw;
};

size_t write_cb(void* ptr, size_t size, size_t nmemb, void* userdata) {
    size_t n = size * nmemb;
    auto* st = static_cast<TransferState*>(userdata);
    const auto* b = static_cast<const uint8_t*>(ptr);
    st->body.insert(st->body.end(), b, b + n);
    return n;
}

std::string to_lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

size_t header_cb(char* buffer, size_t size, size_t nitems, void* userdata) {
    size_t total = size * nitems;
    auto* st = static_cast<TransferState*>(userdata);
    std::string line(buffer, total);
    auto colon = line.find(':');
    if (colon != std::string::npos) {
        std::string name = to_lower(line.substr(0, colon));
        std::string val = line.substr(colon + 1);
        while (!val.empty() && (val.front() == ' ' || val.front() == '\t')) val.erase(val.begin());
        while (!val.empty() && (val.back() == '\r' || val.back() == '\n' || val.back() == ' ')) val.pop_back();
        if (name == "retry-after") st->retry_after_raw = val;
        else if (name == "content-range") st->content_range_raw = val;
    }
    return total;
}

bool parse_content_range_total(const std::string& cr, uint64_t& total_out) {
    // Expected form: "bytes start-end/total" or "bytes */total"
    auto slash = cr.rfind('/');
    if (slash == std::string::npos) return false;
    std::string tail = cr.substr(slash + 1);
    if (tail.empty() || tail == "*") return false;
    char* endp = nullptr;
    unsigned long long v = std::strtoull(tail.c_str(), &endp, 10);
    if (endp == tail.c_str() || *endp != '\0') return false;
    total_out = static_cast<uint64_t>(v);
    return true;
}

int parse_retry_after_seconds(const std::string& raw, int attempt) {
    if (!raw.empty()) {
        char* endp = nullptr;
        long sec = std::strtol(raw.c_str(), &endp, 10);
        if (endp != raw.c_str() && *endp == '\0' && sec > 0 && sec <= 60) {
            return static_cast<int>(sec);
        }
    }
    int backoff = 1 << std::min(attempt, 4); // 1s, 2s, 4s, 8s, 16s
    return backoff;
}

} // namespace

HttpRangeReader::HttpRangeReader(const CliConfig& base_cfg,
                                   std::string url,
                                   size_t block_size,
                                   int max_retries)
    : base_cfg_(base_cfg),
      url_(std::move(url)),
      block_size_(block_size ? block_size : 65536),
      max_retries_(std::max(1, max_retries)) {}

RangeResult HttpRangeReader::perform_range_request(const std::string& range_spec) {
    for (int attempt = 0; attempt < max_retries_; ++attempt) {
        CURL* curl = curl_easy_init();
        if (!curl) throw std::runtime_error("curl_easy_init failed");

        CliConfig cfg = base_cfg_;
        cfg.url = url_;
        CurlRcLoader::apply_to_handle(curl, cfg);

        struct curl_slist* headers = nullptr;
        headers = curl_slist_append(headers, "Accept-Encoding: identity");
        headers = curl_slist_append(headers, "Connection: keep-alive");

        TransferState st;
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_RANGE, range_spec.c_str());
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &st);
        curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, header_cb);
        curl_easy_setopt(curl, CURLOPT_HEADERDATA, &st);

		if (base_cfg_.verbose) {
			std::cerr << "[http_range] attempt=" << (attempt + 1) << "/" << max_retries_
					  << " url=" << url_ << " range=" << range_spec << "\n";
		}

        CURLcode res = curl_easy_perform(curl);
        long http_code = 0;
        curl_off_t cl = -1;
        if (res == CURLE_OK) {
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
            curl_easy_getinfo(curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &cl);
        }
        curl_slist_free_all(headers);
        curl_easy_cleanup(curl);

		last_http_code_ = http_code;
		if (base_cfg_.verbose) {
			std::cerr << "[http_range] curl_code=" << static_cast<int>(res)
					  << " (" << curl_easy_strerror(res) << ")"
					  << " http_status=" << http_code
					  << " content_range=\"" << st.content_range_raw << "\""
					  << " retry_after=\"" << st.retry_after_raw << "\""
					  << " body_bytes=" << st.body.size() << "\n";
		}
		
        if (res != CURLE_OK) {
            throw std::runtime_error("libcurl error: " + std::string(curl_easy_strerror(res)));
        }

        if (http_code == 429) {
            if (attempt + 1 >= max_retries_) {
                throw std::runtime_error("HTTP 429 Too Many Requests after retries");
            }
            int wait_s = parse_retry_after_seconds(st.retry_after_raw, attempt);
            std::this_thread::sleep_for(std::chrono::seconds(wait_s));
            continue;
        }

        RangeResult out;
        uint64_t parsed_total = 0;
        if (parse_content_range_total(st.content_range_raw, parsed_total)) {
            total_size_ = parsed_total;
            known_size_ = true;
            out.total_size = parsed_total;
        } else if (http_code == 200 && cl >= 0) {
            total_size_ = static_cast<uint64_t>(cl);
            known_size_ = true;
            out.total_size = total_size_;
        }

        if (http_code == 206) {
            out.partial = true;
            out.data = std::move(st.body);
            return out;
        }
        if (http_code == 200) {
            out.partial = false;
            out.full_body_returned = true;
            out.data = std::move(st.body);
            if (!known_size_) {
                total_size_ = out.data.size();
                known_size_ = true;
                out.total_size = total_size_;
            }
            return out;
        }

        throw std::runtime_error("Unexpected HTTP status for range request: " + std::to_string(http_code));
    }

    throw std::runtime_error("Exhausted range request retries");
}

uint64_t HttpRangeReader::size() {
    if (known_size_) return total_size_;
    RangeResult r = perform_range_request("0-0");
    if (!known_size_) {
        total_size_ = r.data.size();
        known_size_ = true;
    }
    return total_size_;
}

std::vector<uint8_t> HttpRangeReader::fetch_cached_block(uint64_t block_idx) {
    auto it = block_cache_.find(block_idx);
    if (it != block_cache_.end()) {
        return it->second;
    }

    uint64_t start = block_idx * block_size_;
    uint64_t end = start + block_size_ - 1;
    if (known_size_ && total_size_ > 0 && start >= total_size_) {
        return {};
    }
    if (known_size_ && total_size_ > 0 && end >= total_size_) {
        end = total_size_ - 1;
    }

    std::string spec = std::to_string(start) + "-" + std::to_string(end);
    RangeResult rr = perform_range_request(spec);

    if (rr.full_body_returned) {
        // Server ignored Range and returned the entire archive once; slice and cache blocks.
        const auto& full = rr.data;
        total_size_ = full.size();
        known_size_ = true;
        uint64_t num_blocks = (full.size() + block_size_ - 1) / block_size_;
        for (uint64_t b = 0; b < num_blocks; ++b) {
            uint64_t b_start = b * block_size_;
            uint64_t b_end = std::min<uint64_t>(full.size(), b_start + block_size_);
            block_cache_[b] = std::vector<uint8_t>(full.begin() + b_start, full.begin() + b_end);
        }
        auto found = block_cache_.find(block_idx);
        return (found != block_cache_.end()) ? found->second : std::vector<uint8_t>{};
    }

    block_cache_[block_idx] = rr.data;
    return rr.data;
}

RangeResult HttpRangeReader::read_range(uint64_t offset, size_t length) {
    RangeResult res;
    if (length == 0) return res;

    uint64_t total = size();
    if (offset >= total) return res;

    size_t to_read = static_cast<size_t>(std::min<uint64_t>(length, total - offset));
    res.data.reserve(to_read);
    res.total_size = total;
    res.partial = true;

    uint64_t cur = offset;
    size_t remaining = to_read;
    while (remaining > 0) {
        uint64_t b_idx = cur / block_size_;
        size_t b_off = static_cast<size_t>(cur % block_size_);
        std::vector<uint8_t> blk = fetch_cached_block(b_idx);
        if (b_off >= blk.size()) break;
        size_t take = std::min(remaining, blk.size() - b_off);
        res.data.insert(res.data.end(), blk.begin() + b_off, blk.begin() + b_off + take);
        cur += take;
        remaining -= take;
    }
    return res;
}

std::vector<uint8_t> HttpRangeReader::read_exact(uint64_t offset, size_t length) {
    return read_range(offset, length).data;
}