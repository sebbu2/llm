#include "archive_engine.hpp"
#include "curlrc.hpp"
#include "http_range_reader.hpp"
#include "seek_index.hpp"

#include <iostream>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    curl_global_init(CURL_GLOBAL_DEFAULT);
    try {
        CliConfig cfg;
        CurlRcLoader::parse_args(argc, argv, cfg);

        bool list_mode = false;
        std::string index_path;
        std::string build_index_input;
        std::string build_index_cue;
        std::string build_index_out = "archive.seekindex.json";
        std::string out_dir = "./extracted";
        std::vector<std::string> targets;

        for (int i = 1; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--list") {
                list_mode = true;
            } else if (a == "--index" && i + 1 < argc) {
                index_path = argv[++i];
            } else if (a == "--build-index" && i + 1 < argc) {
                build_index_input = argv[++i];
            } else if (a == "--cue" && i + 1 < argc) {
                build_index_cue = argv[++i];
            } else if (a == "--index-out" && i + 1 < argc) {
                build_index_out = argv[++i];
            } else if (a == "--extract" && i + 1 < argc) {
                targets.emplace_back(argv[++i]);
            } else if (a == "-o" && i + 1 < argc) {
                out_dir = argv[++i];
            }
        }

        if (!build_index_input.empty()) {
            SeekIndex idx = SeekIndex::build_from_local(build_index_input, build_index_cue);
            idx.save_json(build_index_out);
            std::cout << "Wrote seek index (" << idx.format << ", "
                      << idx.entries.size() << " entries, "
                      << idx.checkpoints.size() << " checkpoints) to "
                      << build_index_out << "\n";
            curl_global_cleanup();
            return 0;
        }

        if (cfg.url.empty()) {
            std::cerr << "Usage:\n"
                      << "  curl_archive [--config file] [curl-options] <url> [--list | --extract <entry>...] [--index <file.json>] [-o <dir>]\n"
                      << "  curl_archive --build-index <local_archive> [--cue <file.cue>] [--index-out <file.json>]\n";
            curl_global_cleanup();
            return 1;
        }

        SeekIndex loaded_idx;
        const SeekIndex* idx_ptr = nullptr;
        if (!index_path.empty()) {
            loaded_idx = SeekIndex::load_json(index_path);
            idx_ptr = &loaded_idx;
        }

        if (cfg.verbose) {
			std::cerr << "[step 1/4] config loaded: url=\"" << cfg.url
					  << "\" index=\"" << index_path << "\"\n";
		}

		HttpRangeReader reader(cfg, cfg.url);
		if (cfg.verbose) {
			std::cerr << "[step 2/4] querying remote size...\n";
		}
		uint64_t remote_sz = reader.size();
		if (cfg.verbose) {
			std::cerr << "[step 2/4] remote size=" << remote_sz << " bytes\n";
		}

		ArchiveEngine engine(reader, idx_ptr);
		if (list_mode || targets.empty()) {
			if (cfg.verbose) {
				std::cerr << "[step 3/4] listing archive entries...\n";
			}
			auto entries = engine.list_entries();
			if (cfg.verbose) {
				std::cerr << "[step 3/4] found " << entries.size() << " entries\n";
			}
			for (const auto& e : entries) {
				std::cout << (e.is_dir ? "[DIR]  " : "[FILE] ")
						  << e.path << " (" << e.size << " bytes)\n";
			}
		}

        if (!targets.empty()) {
            engine.extract_entries_to_dir(targets, out_dir);
            std::cout << "Extracted " << targets.size() << " entry/entries to " << out_dir << "\n";
        }
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        curl_global_cleanup();
        return 1;
    }

    curl_global_cleanup();
    return 0;
}