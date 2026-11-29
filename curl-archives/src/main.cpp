#include "curlrc.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

size_t write_to_vector(void* ptr, size_t size, size_t nmemb, void* userdata) {
    size_t total = size * nmemb;
    auto* buf = static_cast<std::vector<uint8_t>*>(userdata);
    const auto* bytes = static_cast<const uint8_t*>(ptr);
    buf->insert(buf->end(), bytes, bytes + total);
    return total;
}

uint64_t fetch_remote_size(const CliConfig& base_cfg, const std::string& url) {
    CURL* curl = curl_easy_init();
    if (!curl) throw std::runtime_error("curl_easy_init failed");

    CliConfig cfg = base_cfg;
    cfg.url = url;
    CurlRcLoader::apply_to_handle(curl, cfg);
    curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);

    CURLcode res = curl_easy_perform(curl);
    curl_off_t cl = -1;
    if (res == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &cl);
    }
    curl_easy_cleanup(curl);

    if (res != CURLE_OK || cl < 0) {
        throw std::runtime_error("Failed to determine remote size: " + std::string(curl_easy_strerror(res)));
    }
    return static_cast<uint64_t>(cl);
}

std::vector<uint8_t> fetch_range(const CliConfig& base_cfg,
                                 const std::string& url,
                                 uint64_t start,
                                 uint64_t end_inclusive) {
    CURL* curl = curl_easy_init();
    if (!curl) throw std::runtime_error("curl_easy_init failed");

    CliConfig cfg = base_cfg;
    cfg.url = url;
    CurlRcLoader::apply_to_handle(curl, cfg);

    std::string range_str = std::to_string(start) + "-" + std::to_string(end_inclusive);
    std::vector<uint8_t> out;
    curl_easy_setopt(curl, CURLOPT_RANGE, range_str.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_to_vector);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &out);

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        throw std::runtime_error("Range request failed: " + std::string(curl_easy_strerror(res)));
    }
    if (http_code != 206 && http_code != 200) {
        throw std::runtime_error("Unexpected HTTP status for range request: " + std::to_string(http_code));
    }
    return out;
}

// Example: Inspect ZIP End of Central Directory (EOCD) from the tail of a remote ZIP/APK/JAR/IPA.
void inspect_remote_zip_tail(const CliConfig& base_cfg, const std::string& url) {
    uint64_t total_size = fetch_remote_size(base_cfg, url);
    uint64_t tail_len = std::min<uint64_t>(total_size, 65536 + 22);
    uint64_t start = total_size - tail_len;

    auto tail = fetch_range(base_cfg, url, start, total_size - 1);
    // Search backwards for ZIP EOCD signature 0x06054b50 ('P','K',5,6)
    for (size_t i = tail.size(); i >= 22; --i) {
        size_t idx = i - 22;
        if (tail[idx] == 0x50 && tail[idx + 1] == 0x4b &&
            tail[idx + 2] == 0x05 && tail[idx + 3] == 0x06) {
            uint16_t entries = static_cast<uint16_t>(tail[idx + 10]) |
                               (static_cast<uint16_t>(tail[idx + 11]) << 8);
            uint32_t cd_size = static_cast<uint32_t>(tail[idx + 12]) |
                               (static_cast<uint32_t>(tail[idx + 13]) << 8) |
                               (static_cast<uint32_t>(tail[idx + 14]) << 16) |
                               (static_cast<uint32_t>(tail[idx + 15]) << 24);
            uint32_t cd_offset = static_cast<uint32_t>(tail[idx + 16]) |
                                 (static_cast<uint32_t>(tail[idx + 17]) << 8) |
                                 (static_cast<uint32_t>(tail[idx + 18]) << 16) |
                                 (static_cast<uint32_t>(tail[idx + 19]) << 24);
            std::cout << "Found ZIP EOCD: entries=" << entries
                      << ", central_dir_offset=" << cd_offset
                      << ", central_dir_size=" << cd_size << "\n";
            if (cd_size > 0 && static_cast<uint64_t>(cd_offset) + cd_size <= total_size) {
                auto cd = fetch_range(base_cfg, url, cd_offset, cd_offset + cd_size - 1);
                std::cout << "Fetched central directory (" << cd.size() << " bytes)\n";
            }
            return;
        }
        if (idx == 0) break;
    }
    std::cout << "EOCD not found in last " << tail_len << " bytes (may be ZIP64 or non-ZIP).\n";
}

} // namespace

int main(int argc, char** argv) {
    curl_global_init(CURL_GLOBAL_DEFAULT);
    try {
        CliConfig cfg;
        CurlRcLoader::parse_args(argc, argv, cfg);

        if (cfg.url.empty()) {
            std::cerr << "Usage: curl_client [--config file] [curl-options] <url>\n";
            curl_global_cleanup();
            return 1;
        }

        inspect_remote_zip_tail(cfg, cfg.url);
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        curl_global_cleanup();
        return 1;
    }

    curl_global_cleanup();
    return 0;
}