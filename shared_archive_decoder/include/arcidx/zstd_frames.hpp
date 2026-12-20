#pragma once
#include <filesystem>
#include <vector>
#include <cstdint>
namespace arcidx {
struct ZstdFrame {uint64_t compressed_offset,compressed_size,logical_offset,logical_size;};
std::vector<ZstdFrame> scan_zstd_frames(const std::filesystem::path&);
std::vector<uint8_t> read_zstd_range(const std::filesystem::path&,const std::vector<ZstdFrame>&,uint64_t offset,uint64_t length);
// ZIP-member variants: offsets are relative to the member's compressed payload.
// Both operations use bounded input/output buffers and support unknown frame sizes.
std::vector<ZstdFrame> scan_zstd_frames_file(const std::filesystem::path&,uint64_t file_offset,uint64_t compressed_size);
std::vector<uint8_t> read_zstd_range_file(const std::filesystem::path&,uint64_t file_offset,
 const std::vector<ZstdFrame>&,uint64_t expected_size,uint32_t expected_crc,
 uint64_t offset,uint64_t length,bool verify_crc=true);
}
