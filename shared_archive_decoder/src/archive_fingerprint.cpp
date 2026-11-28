#include "arcidx/archive_fingerprint.hpp"
#include "arcidx/types.hpp"
#include <openssl/evp.h>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace arcidx {
ArchiveFingerprint fingerprint_file(const std::filesystem::path& path) {
    if (!std::filesystem::is_regular_file(path))
        throw Error("archive is not a regular file: " + path.string());

    ArchiveFingerprint fp;
    fp.canonical_path = std::filesystem::weakly_canonical(path).string();
    fp.size = std::filesystem::file_size(path);
    const auto ft = std::filesystem::last_write_time(path).time_since_epoch();
    fp.mtime_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(ft).count();

    std::ifstream in(path, std::ios::binary);
    if (!in) throw Error("cannot open archive for fingerprinting");
    EVP_MD_CTX* raw = EVP_MD_CTX_new();
    if (!raw) throw Error("EVP_MD_CTX_new failed");
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(raw, EVP_MD_CTX_free);
    if (EVP_DigestInit_ex(ctx.get(), EVP_sha256(), nullptr) != 1)
        throw Error("SHA-256 init failed");

    char buffer[1024 * 1024];
    while (in) {
        in.read(buffer, sizeof(buffer));
        const auto n = in.gcount();
        if (n > 0 && EVP_DigestUpdate(ctx.get(), buffer, static_cast<std::size_t>(n)) != 1)
            throw Error("SHA-256 update failed");
    }
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digest_len = 0;
    if (EVP_DigestFinal_ex(ctx.get(), digest, &digest_len) != 1)
        throw Error("SHA-256 final failed");
    std::ostringstream hex;
    hex << std::hex << std::setfill('0');
    for (unsigned int i = 0; i < digest_len; ++i) hex << std::setw(2) << unsigned(digest[i]);
    fp.sha256 = hex.str();
    return fp;
}
}
