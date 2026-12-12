#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>
namespace arcidx {
struct ZipEntry {
 std::string name; uint16_t flags{},method{}; uint32_t crc32{};
 uint64_t compressed_size{},uncompressed_size{},local_header_offset{};
 uint32_t disk_start{}; uint16_t dos_time{},dos_date{};
 // Zero-based position in the central directory; used to disambiguate duplicate names.
 uint64_t central_directory_index{};
 uint16_t aes_version{},aes_vendor_id{},aes_method{}; uint8_t aes_strength{};
 uint16_t strong_format{},strong_algorithm{},strong_bit_length{},strong_flags{};
 bool aes{},encrypted{},strong_encryption{},zip64{};
};
struct ZipDirectory { uint64_t central_directory_offset{},central_directory_size{}; std::vector<ZipEntry> entries; };
ZipDirectory read_zip_directory(const std::filesystem::path&);
}
