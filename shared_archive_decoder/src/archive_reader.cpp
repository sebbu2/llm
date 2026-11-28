#include "arcidx/archive_reader.hpp"
#include "arcidx/archive_fingerprint.hpp"
#include "arcidx/types.hpp"
#include <archive.h>
#include <archive_entry.h>
#include <algorithm>
#include <array>
#include <limits>
#include <memory>

namespace arcidx {
namespace {
struct ReaderDeleter { void operator()(archive* a) const { if(a) archive_read_free(a); } };
using ReaderPtr = std::unique_ptr<archive, ReaderDeleter>;

ReaderPtr open_reader(const std::filesystem::path& path,
                      const std::optional<std::string>& passphrase) {
    ReaderPtr a(archive_read_new());
    if(!a) throw Error("archive_read_new failed");
    archive_read_support_filter_all(a.get());
    archive_read_support_format_all(a.get());
    if(passphrase && !passphrase->empty()) {
        if(archive_read_add_passphrase(a.get(), passphrase->c_str()) != ARCHIVE_OK)
            throw Error("libarchive rejected passphrase configuration");
    }
    if(archive_read_open_filename(a.get(), path.string().c_str(), 1024*1024) != ARCHIVE_OK)
        throw Error(std::string("cannot open archive: ") + archive_error_string(a.get()));
    return a;
}
void check_status(archive* a, int status, const char* operation) {
    if(status < ARCHIVE_WARN)
        throw Error(std::string(operation) + ": " +
                    (archive_error_string(a) ? archive_error_string(a) : "libarchive error"));
}
EntryInfo entry_info(archive_entry* e, std::uint64_t idx) {
    EntryInfo out;
    out.index = idx;
    const char* p = archive_entry_pathname_utf8(e);
    if(!p) p = archive_entry_pathname(e);
    if(p) out.pathname = p;
    out.size_known = archive_entry_size_is_set(e) != 0;
    if(out.size_known && archive_entry_size(e) >= 0)
        out.size = static_cast<std::uint64_t>(archive_entry_size(e));
    out.encrypted = archive_entry_is_encrypted(e) == 1;
    out.directory = archive_entry_filetype(e) == AE_IFDIR;
    out.mtime = static_cast<std::int64_t>(archive_entry_mtime(e));
    return out;
}
}
ArchiveReader::ArchiveReader(std::filesystem::path p, std::optional<std::string> pass)
    : path_(std::move(p)), passphrase_(std::move(pass)),
      fingerprint_(fingerprint_file(path_)) {}

std::vector<EntryInfo> ArchiveReader::list() const {
    auto a = open_reader(path_, passphrase_);
    std::vector<EntryInfo> entries;
    archive_entry* e = nullptr;
    std::uint64_t idx = 0;
    int rc;
    while((rc = archive_read_next_header(a.get(), &e)) == ARCHIVE_OK ||
          rc == ARCHIVE_WARN) {
        entries.push_back(entry_info(e, idx++));
        archive_read_data_skip(a.get());
    }
    if(rc != ARCHIVE_EOF) check_status(a.get(), rc, "listing archive");
    return entries;
}

Bytes ArchiveReader::read_entry(std::uint64_t wanted) const {
    auto a = open_reader(path_, passphrase_);
    archive_entry* e = nullptr;
    std::uint64_t idx = 0;
    int rc;
    while((rc = archive_read_next_header(a.get(), &e)) == ARCHIVE_OK ||
          rc == ARCHIVE_WARN) {
        if(idx++ != wanted) { archive_read_data_skip(a.get()); continue; }
        Bytes out;
        std::array<std::uint8_t, 64*1024> buf{};
        for(;;) {
            const auto n = archive_read_data(a.get(), buf.data(), buf.size());
            if(n == 0) break;
            if(n < 0) check_status(a.get(), static_cast<int>(n), "reading entry");
            out.insert(out.end(), buf.begin(), buf.begin()+n);
        }
        return out;
    }
    if(rc != ARCHIVE_EOF) check_status(a.get(), rc, "finding entry");
    throw Error("entry index not found");
}

ReadResult ArchiveReader::read_at(std::uint64_t wanted, std::uint64_t offset,
                                  std::size_t length) const {
    auto a = open_reader(path_, passphrase_);
    archive_entry* e = nullptr;
    std::uint64_t idx = 0;
    int rc;
    while((rc = archive_read_next_header(a.get(), &e)) == ARCHIVE_OK ||
          rc == ARCHIVE_WARN) {
        if(idx++ != wanted) { archive_read_data_skip(a.get()); continue; }
        std::array<std::uint8_t, 64*1024> buf{};
        std::uint64_t skipped = 0;
        while(skipped < offset) {
            const auto want = static_cast<std::size_t>(
                std::min<std::uint64_t>(buf.size(), offset-skipped));
            const auto n = archive_read_data(a.get(), buf.data(), want);
            if(n == 0) return {{}, true};
            if(n < 0) check_status(a.get(), static_cast<int>(n), "seeking within entry");
            skipped += static_cast<std::uint64_t>(n);
        }
        ReadResult result;
        result.data.reserve(length);
        while(result.data.size() < length) {
            const auto want = std::min(buf.size(), length-result.data.size());
            const auto n = archive_read_data(a.get(), buf.data(), want);
            if(n == 0) { result.eof = true; break; }
            if(n < 0) check_status(a.get(), static_cast<int>(n), "reading range");
            result.data.insert(result.data.end(), buf.begin(), buf.begin()+n);
        }
        return result;
    }
    if(rc != ARCHIVE_EOF) check_status(a.get(), rc, "finding entry");
    throw Error("entry index not found");
}
}
