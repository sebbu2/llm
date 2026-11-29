#include "archive_engine.hpp"

#include <zlib.h>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

#ifdef HAVE_LIBZIP
#include <zip.h>
#endif

#ifdef HAVE_LIBARCHIVE
#include <archive.h>
#include <archive_entry.h>
#endif

#ifdef HAVE_7ZIP_SDK
extern "C" {
#include "7z.h"
#include "7zAlloc.h"
#include "7zBuf.h"
#include "7zCrc.h"
#include "7zFile.h"
}
#endif

namespace fs = std::filesystem;

namespace {

bool is_zip_like_ext(const std::string& url) {
    auto q = url.find('?');
    std::string clean = (q == std::string::npos) ? url : url.substr(0, q);
    auto dot = clean.find_last_of('.');
    if (dot == std::string::npos) return false;
    std::string ext = clean.substr(dot);
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext == ".zip" || ext == ".zipx" || ext == ".apk" ||
           ext == ".appx" || ext == ".appxbundle" || ext == ".ipa" ||
           ext == ".jar" || ext == ".msix";
}

#ifdef HAVE_LIBZIP
struct ZipHttpCtx {
    HttpRangeReader* reader = nullptr;
    uint64_t cursor = 0;
    zip_error_t err{};
};

zip_int64_t zip_http_cb(void* userdata, void* data, zip_uint64_t len, zip_source_cmd_t cmd) {
    auto* ctx = static_cast<ZipHttpCtx*>(userdata);
    try {
        switch (cmd) {
            case ZIP_SOURCE_OPEN:
                ctx->cursor = 0;
                return 0;

            case ZIP_SOURCE_READ: {
                if (len == 0) return 0;
                RangeResult rr = ctx->reader->read_range(ctx->cursor, static_cast<size_t>(len));
                if (rr.data.empty()) return 0;
                std::memcpy(data, rr.data.data(), rr.data.size());
                ctx->cursor += rr.data.size();
                return static_cast<zip_int64_t>(rr.data.size());
            }

            case ZIP_SOURCE_CLOSE:
                return 0;

            case ZIP_SOURCE_STAT: {
                if (len < sizeof(zip_stat_t)) return -1;
                auto* st = static_cast<zip_stat_t*>(data);
                zip_stat_init(st);
                st->size = ctx->reader->size();
                st->valid |= ZIP_STAT_SIZE;
                return sizeof(zip_stat_t);
            }

            case ZIP_SOURCE_SEEK: {
                auto* args = ZIP_SOURCE_GET_ARGS(zip_source_args_seek_t, data, len, &ctx->err);
                if (!args) return -1;
                uint64_t sz = ctx->reader->size();
                int64_t new_pos = 0;
                if (args->whence == SEEK_SET) new_pos = args->offset;
                else if (args->whence == SEEK_CUR) new_pos = static_cast<int64_t>(ctx->cursor) + args->offset;
                else if (args->whence == SEEK_END) new_pos = static_cast<int64_t>(sz) + args->offset;
                else return -1;

                if (new_pos < 0 || static_cast<uint64_t>(new_pos) > sz) return -1;
                ctx->cursor = static_cast<uint64_t>(new_pos);
                return 0;
            }

            case ZIP_SOURCE_TELL:
                return static_cast<zip_int64_t>(ctx->cursor);

            case ZIP_SOURCE_SUPPORTS:
                return zip_source_make_command_bitmap(
                    ZIP_SOURCE_OPEN, ZIP_SOURCE_READ, ZIP_SOURCE_CLOSE,
                    ZIP_SOURCE_STAT, ZIP_SOURCE_SEEK, ZIP_SOURCE_TELL, ZIP_SOURCE_SUPPORTS, -1);

            case ZIP_SOURCE_FREE:
                delete ctx;
                return 0;

            default:
                return -1;
        }
    } catch (...) {
        zip_error_set(&ctx->err, ZIP_ER_READ, 0);
        return -1;
    }
}
#endif

#ifdef HAVE_LIBARCHIVE
struct ArchiveHttpCtx {
    HttpRangeReader* reader = nullptr;
    uint64_t cursor = 0;
    std::vector<uint8_t> buf;
	bool verbose = false;
    bool failed = false;
    std::string error_msg;
};

la_ssize_t la_read_cb(struct archive*, void* client_data, const void** buffer) {
    auto* ctx = static_cast<ArchiveHttpCtx*>(client_data);
    try {
        RangeResult rr = ctx->reader->read_range(ctx->cursor, 65536);
        ctx->buf = std::move(rr.data);
        ctx->cursor += ctx->buf.size();
        *buffer = ctx->buf.empty() ? nullptr : ctx->buf.data();
        return static_cast<la_ssize_t>(ctx->buf.size());
    }
	catch (const std::exception& ex) {
		ctx->failed = true;
		ctx->error_msg = ex.what();
		if (ctx->verbose) {
			std::cerr << "[libarchive_cb] error: " << ex.what() << "\n";
		}
		return ARCHIVE_FATAL;
	}
	catch (...) {
        return -1;
    }
}

la_int64_t la_seek_cb(struct archive*, void* client_data, la_int64_t offset, int whence) {
    auto* ctx = static_cast<ArchiveHttpCtx*>(client_data);
    try {
        uint64_t sz = ctx->reader->size();
        int64_t target = 0;
        if (whence == SEEK_SET) target = offset;
        else if (whence == SEEK_CUR) target = static_cast<int64_t>(ctx->cursor) + offset;
        else if (whence == SEEK_END) target = static_cast<int64_t>(sz) + offset;
        else return ARCHIVE_FATAL;

        if (target < 0 || static_cast<uint64_t>(target) > sz) return ARCHIVE_FATAL;
        ctx->cursor = static_cast<uint64_t>(target);
        return static_cast<la_int64_t>(ctx->cursor);
    }
	catch (const std::exception& ex) {
		ctx->failed = true;
		ctx->error_msg = ex.what();
		if (ctx->verbose) {
			std::cerr << "[libarchive_cb] error: " << ex.what() << "\n";
		}
		return ARCHIVE_FATAL;
	}
	catch (...) {
        return ARCHIVE_FATAL;
    }
}

la_int64_t la_skip_cb(struct archive*, void* client_data, la_int64_t request) {
    auto* ctx = static_cast<ArchiveHttpCtx*>(client_data);
    try {
        if (request <= 0) return 0;
        uint64_t sz = ctx->reader->size();
        uint64_t req_u = static_cast<uint64_t>(request);
        if (ctx->cursor >= sz) return 0;
        uint64_t actual = std::min(req_u, sz - ctx->cursor);
        ctx->cursor += actual;
        return static_cast<la_int64_t>(actual);
    }
	catch (const std::exception& ex) {
		ctx->failed = true;
		ctx->error_msg = ex.what();
		if (ctx->verbose) {
			std::cerr << "[libarchive_cb] error: " << ex.what() << "\n";
		}
		return ARCHIVE_FATAL;
	}
	catch (...) {
        return ARCHIVE_FATAL;
    }
}
#endif

} // namespace

ArchiveEngine::ArchiveEngine(HttpRangeReader& reader, const SeekIndex* index)
    : reader_(reader), index_(index) {}

std::vector<ArchiveEntryInfo> ArchiveEngine::list_entries() {
    std::vector<ArchiveEntryInfo> out;

    if (index_ && !index_->entries.empty()) {
        for (const auto& e : index_->entries) {
            out.push_back({e.name, e.size, e.is_dir});
        }
        return out;
    }

#ifdef HAVE_LIBZIP
    auto* zctx = new ZipHttpCtx{&reader_, 0, {}};
    zip_error_init(&zctx->err);
    zip_source_t* src = zip_source_function_create(zip_http_cb, zctx, &zctx->err);
    if (src) {
        zip_t* za = zip_open_from_source(src, ZIP_RDONLY, &zctx->err);
        if (za) {
            zip_int64_t n = zip_get_num_entries(za, 0);
            for (zip_int64_t i = 0; i < n; ++i) {
                zip_stat_t st{};
                if (zip_stat_index(za, static_cast<zip_uint64_t>(i), 0, &st) == 0 && st.name) {
                    bool is_dir = (!std::string(st.name).empty() && std::string(st.name).back() == '/');
                    out.push_back({st.name, st.size, is_dir});
                }
            }
            zip_close(za);
            return out;
        }
        zip_source_free(src);
    }
#endif

#ifdef HAVE_LIBARCHIVE
    last_error_.clear();
    ArchiveHttpCtx actx{&reader_, 0, {}, reader_.verbose(), false, {}};
    struct archive* a = archive_read_new();
    archive_read_support_format_all(a);
    archive_read_support_filter_all(a);
    archive_read_set_read_callback(a, la_read_cb);
    archive_read_set_seek_callback(a, la_seek_cb);
    archive_read_set_skip_callback(a, la_skip_cb);
    archive_read_set_callback_data(a, &actx);

    int la_status = archive_read_open1(a);
    if (la_status == ARCHIVE_OK) {
        struct archive_entry* entry = nullptr;
        while ((la_status = archive_read_next_header(a, &entry)) == ARCHIVE_OK) {
            const char* p = archive_entry_pathname(entry);
            if (p) {
                out.push_back({
                    p,
                    static_cast<uint64_t>(archive_entry_size(entry)),
                    archive_entry_filetype(entry) == AE_IFDIR
                });
            }
            archive_read_data_skip(a);
        }
    }

    if (actx.failed) {
        last_error_ = "libarchive I/O failed at step list_entries: " + actx.error_msg;
        if (reader_.verbose()) {
            std::cerr << "[engine] " << last_error_ << "\n";
        }
    } else if (la_status != ARCHIVE_OK && la_status != ARCHIVE_EOF) {
        const char* err_c = archive_error_string(a);
        last_error_ = std::string("libarchive read error: ") + (err_c ? err_c : "unknown error");
        if (reader_.verbose()) {
            std::cerr << "[engine] " << last_error_ << "\n";
        }
    }

    archive_read_free(a);

    if (out.empty() && !last_error_.empty()) {
        throw std::runtime_error(last_error_);
    }
#endif

    return out;
}

std::vector<uint8_t> ArchiveEngine::extract_entry(const std::string& entry_path) {
    if (index_) {
        const IndexedEntry* ie = index_->find_entry(entry_path);
        if (ie && !ie->is_dir) {
            if (index_->format == "tar") {
                return reader_.read_exact(ie->data_offset, static_cast<size_t>(ie->size));
            }
            if (index_->format == "tar.gz") {
                const SeekCheckpoint* cp = index_->floor_checkpoint_for_uncompressed(ie->data_offset);
                if (cp && cp->compressed_offset == 0) {
                    // Inflate stream up to ie->data_offset + ie->size via range reads
                    z_stream zs{};
                    if (inflateInit2(&zs, 16 + MAX_WBITS) == Z_OK) {
                        std::vector<uint8_t> uncomp;
                        uint64_t comp_pos = 0;
                        uint64_t target_end = ie->data_offset + ie->size;
                        while (uncomp.size() < target_end && comp_pos < reader_.size()) {
                            auto chunk = reader_.read_exact(comp_pos, 65536);
                            if (chunk.empty()) break;
                            comp_pos += chunk.size();
                            zs.next_in = chunk.data();
                            zs.avail_in = static_cast<uInt>(chunk.size());
                            while (zs.avail_in > 0 && uncomp.size() < target_end) {
                                uint8_t out_buf[65536];
                                zs.next_out = out_buf;
                                zs.avail_out = sizeof(out_buf);
                                int ret = inflate(&zs, Z_NO_FLUSH);
                                size_t got = sizeof(out_buf) - zs.avail_out;
                                uncomp.insert(uncomp.end(), out_buf, out_buf + got);
                                if (ret == Z_STREAM_END) break;
                            }
                        }
                        inflateEnd(&zs);
                        if (uncomp.size() >= target_end) {
                            return std::vector<uint8_t>(
                                uncomp.begin() + static_cast<size_t>(ie->data_offset),
                                uncomp.begin() + static_cast<size_t>(target_end));
                        }
                    }
                }
            }
        }
    }

#ifdef HAVE_LIBZIP
    auto* zctx = new ZipHttpCtx{&reader_, 0, {}};
    zip_error_init(&zctx->err);
    zip_source_t* src = zip_source_function_create(zip_http_cb, zctx, &zctx->err);
    if (src) {
        zip_t* za = zip_open_from_source(src, ZIP_RDONLY, &zctx->err);
        if (za) {
            zip_int64_t idx = zip_name_locate(za, entry_path.c_str(), 0);
            if (idx >= 0) {
                zip_stat_t st{};
                zip_stat_index(za, static_cast<zip_uint64_t>(idx), 0, &st);
                zip_file_t* zf = zip_fopen_index(za, static_cast<zip_uint64_t>(idx), 0);
                if (zf) {
                    std::vector<uint8_t> data(st.size);
                    zip_int64_t r = zip_fread(zf, data.data(), data.size());
                    zip_fclose(zf);
                    zip_close(za);
                    if (r >= 0) {
                        data.resize(static_cast<size_t>(r));
                        return data;
                    }
                }
            }
            zip_close(za);
            throw std::runtime_error("Entry not found in ZIP: " + entry_path);
        }
        zip_source_free(src);
    }
#endif

#ifdef HAVE_LIBARCHIVE
    ArchiveHttpCtx actx{&reader_, 0, {}};
    struct archive* a = archive_read_new();
    archive_read_support_format_all(a);
    archive_read_support_filter_all(a);
    archive_read_set_read_callback(a, la_read_cb);
    archive_read_set_seek_callback(a, la_seek_cb);
    archive_read_set_callback_data(a, &actx);
	
	archive_read_set_skip_callback(a, la_skip_cb);
	if (archive_read_open1(a) == ARCHIVE_OK) {
        struct archive_entry* entry = nullptr;
        while (archive_read_next_header(a, &entry) == ARCHIVE_OK) {
            const char* p = archive_entry_pathname(entry);
            if (p && entry_path == p) {
                std::vector<uint8_t> data;
                uint8_t buf[65536];
                la_ssize_t n;
                while ((n = archive_read_data(a, buf, sizeof(buf))) > 0) {
                    data.insert(data.end(), buf, buf + n);
                }
                archive_read_free(a);
                return data;
            }
            archive_read_data_skip(a);
        }
    }
    archive_read_free(a);
#endif

    throw std::runtime_error("Could not extract entry: " + entry_path);
}

void ArchiveEngine::extract_entries_to_dir(const std::vector<std::string>& entry_paths,
                                           const std::string& out_dir) {
    fs::create_directories(out_dir);
    for (const auto& name : entry_paths) {
        std::vector<uint8_t> bytes = extract_entry(name);
        fs::path dest = fs::path(out_dir) / name;
        fs::create_directories(dest.parent_path());
        std::ofstream ofs(dest, std::ios::binary);
        if (!ofs.is_open()) {
            throw std::runtime_error("Failed writing output file: " + dest.string());
        }
        if (!bytes.empty()) {
            ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        }
    }
}