#pragma once

#include <curl/curl.h>
#include <string>
#include <vector>

#define CURL_ARCHIVES_VERSION "0.1.0"

struct CliConfig {
    bool disable_default_rc = false;
    bool insecure = false;
    bool proxy_insecure = false;
    bool ca_native = false;
    bool proxy_ca_native = false;
    bool ssl_no_revoke = false;
	bool verbose = false;

    long http_version = CURL_HTTP_VERSION_NONE;
    std::string url;
	std::string user_agent;
    std::string cookie;
    std::string cookie_jar;
    std::string cacert;
    std::string capath;
    std::string crlfile;
    std::string proxy_cacert;
    std::string proxy_capath;
    std::vector<std::string> config_files;
};

class CurlRcLoader {
public:
    static std::vector<std::string> default_config_paths(bool include_exe_dir = false);
    static void parse_args(int argc, char** argv, CliConfig& cfg);
    static void load_config_file(const std::string& path, CliConfig& cfg);
    static void apply_to_handle(CURL* curl, const CliConfig& cfg);
};