#pragma once
#include "types.hpp"
#include <filesystem>

namespace arcidx {
ArchiveFingerprint fingerprint_file(const std::filesystem::path& path);
}
