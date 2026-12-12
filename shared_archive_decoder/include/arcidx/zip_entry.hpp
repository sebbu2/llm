#pragma once
#include "arcidx/zip_directory.hpp"
#include <filesystem>
#include <vector>
#include <cstdint>
namespace arcidx {
struct ZipReadOptions { bool verify_crc=true; std::string password; };
std::vector<uint8_t> read_zip_entry(const std::filesystem::path&,const ZipEntry&,ZipReadOptions={});
std::vector<uint8_t> read_zip_entry_range(const std::filesystem::path&,const ZipEntry&,uint64_t offset,uint64_t length,ZipReadOptions={});
}
