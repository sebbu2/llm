#pragma once
#include <filesystem>
#include <vector>
#include <cstdint>
namespace arcidx {
struct ZstdFrame {uint64_t compressed_offset,compressed_size,logical_offset,logical_size;};
std::vector<ZstdFrame> scan_zstd_frames(const std::filesystem::path&);
std::vector<uint8_t> read_zstd_range(const std::filesystem::path&,const std::vector<ZstdFrame>&,uint64_t offset,uint64_t length);
}
