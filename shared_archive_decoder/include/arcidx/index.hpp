#pragma once
#include <cstdint>
#include <filesystem>
#include <vector>
#include <string>
namespace arcidx {
struct Fingerprint { uint64_t size=0; int64_t mtime=0; std::string sha256; };
struct Checkpoint { uint64_t logical=0, compressed=0; std::vector<uint8_t> state; };
struct Index { uint32_t version=1; Fingerprint fingerprint; std::vector<Checkpoint> points; };
Fingerprint fingerprint(const std::filesystem::path&);
void save(const std::filesystem::path&, const Index&);
Index load(const std::filesystem::path&, const Fingerprint&);
}
