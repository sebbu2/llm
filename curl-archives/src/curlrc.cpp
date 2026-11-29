#include "curlrc.hpp"

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

#ifndef _WIN32
#include <pwd.h>
#include <unistd.h>
#endif

namespace {

std::string trim_left(const std::string& s) {
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r')) {
        ++i;
    }
    return s.substr(i);
}

std::string trim_right(const std::string& s) {
    size_t end = s.size();
    while (end > 0 && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r')) {
        --end;
    }
    return s.substr(0, end);
}

std::string strip_dashes(std::string name) {
    while (!name.empty() && name.front() == '-') {
        name.erase(name.begin());
    }
    return name;
}

// Parses a single argument token, supporting curlrc double-quote escapes.
std::string parse_value_token(const std::string& raw, size_t& pos) {
    while (pos < raw.size() && (raw[pos] == ' ' || raw[pos] == '\t')) {
        ++pos;
    }
    if (pos >= raw.size()) {
        return "";
    }

    std::string out;
    if (raw[pos] == '"') {
        ++pos; // skip opening '"'
        while (pos < raw.size()) {
            char c = raw[pos++];
            if (c == '"') {
                break;
            }
            if (c == '\\' && pos < raw.size()) {
                char esc = raw[pos++];
                switch (esc) {
                    case '\\': out.push_back('\\'); break;
                    case '"':  out.push_back('"');  break;
                    case 't':  out.push_back('\t'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 'v':  out.push_back('\v'); break;
                    default:   out.push_back(esc);  break; // curl ignores backslash before other chars
                }
            } else {
                out.push_back(c);
            }
        }
    } else {
        while (pos < raw.size() && raw[pos] != ' ' && raw[pos] != '\t' && raw[pos] != '\r') {
            out.push_back(raw[pos++]);
        }
    }
    return out;
}

void apply_option(const std::string& raw_opt, const std::string& val, CliConfig& cfg) {
    std::string opt = strip_dashes(raw_opt);

    if (opt == "url") {
        cfg.url = val;
    } else if (opt == "http1.0") {
        cfg.http_version = CURL_HTTP_VERSION_1_0;
    } else if (opt == "http1.1") {
        cfg.http_version = CURL_HTTP_VERSION_1_1;
    } else if (opt == "http2") {
        cfg.http_version = CURL_HTTP_VERSION_2TLS;
    } else if (opt == "http2-prior-knowledge") {
        cfg.http_version = CURL_HTTP_VERSION_2_PRIOR_KNOWLEDGE;
    } else if (opt == "http3") {
        cfg.http_version = CURL_HTTP_VERSION_3;
    } else if (opt == "http3-only") {
        cfg.http_version = CURL_HTTP_VERSION_3ONLY;
    } else if (opt == "b" || opt == "cookie") {
        cfg.cookie = val;
    } else if (opt == "c" || opt == "cookie-jar") {
        cfg.cookie_jar = val;
    } else if (opt == "ca-native") {
        cfg.ca_native = true;
    } else if (opt == "cacert") {
        cfg.cacert = val;
    } else if (opt == "capath") {
        cfg.capath = val;
    } else if (opt == "crlfile") {
        cfg.crlfile = val;
    } else if (opt == "k" || opt == "insecure") {
        cfg.insecure = true;
    } else if (opt == "proxy-ca-native") {
        cfg.proxy_ca_native = true;
    } else if (opt == "proxy-cacert") {
        cfg.proxy_cacert = val;
    } else if (opt == "proxy-capath") {
        cfg.proxy_capath = val;
    } else if (opt == "proxy-insecure") {
        cfg.proxy_insecure = true;
    } else if (opt == "ssl-no-revoke") {
        cfg.ssl_no_revoke = true;
    } else if (opt == "K" || opt == "config") {
        CurlRcLoader::load_config_file(val, cfg);
	} else if (opt == "v" || opt == "verbose") {
		cfg.verbose = true;
	} else if (opt == "A" || opt == "user-agent") {
		cfg.user_agent = val;
    }
}

std::string build_default_user_agent() {
    curl_version_info_data* ver = curl_version_info(CURLVERSION_NOW);
    std::string curl_ver = (ver && ver->version) ? ver->version : "unknown";
    return "curl/" + curl_ver + " curl-archives/" + CURL_ARCHIVES_VERSION;
}
} // namespace

std::vector<std::string> CurlRcLoader::default_config_paths(bool) {
    std::vector<std::string> paths;
    const char* curl_home = std::getenv("CURL_HOME");
    const char* xdg_cfg = std::getenv("XDG_CONFIG_HOME");
    const char* home = std::getenv("HOME");

    if (curl_home && *curl_home) {
        paths.push_back(std::string(curl_home) + "/.curlrc");
    }
    if (xdg_cfg && *xdg_cfg) {
        paths.push_back(std::string(xdg_cfg) + "/curlrc");
    }
    if (home && *home) {
        paths.push_back(std::string(home) + "/.curlrc");
    }

#ifndef _WIN32
    if (!curl_home && !home) {
        if (struct passwd* pw = getpwuid(getuid())) {
            if (pw->pw_dir && *pw->pw_dir) {
                paths.push_back(std::string(pw->pw_dir) + "/.curlrc");
            }
        }
    }
#else
    if (const char* userprof = std::getenv("USERPROFILE")) {
        paths.push_back(std::string(userprof) + "\\.curlrc");
        paths.push_back(std::string(userprof) + "\\_curlrc");
        paths.push_back(std::string(userprof) + "\\Application Data\\.curlrc");
    }
    if (const char* appdata = std::getenv("APPDATA")) {
        paths.push_back(std::string(appdata) + "\\.curlrc");
        paths.push_back(std::string(appdata) + "\\_curlrc");
    }
#endif
    return paths;
}

void CurlRcLoader::load_config_file(const std::string& path, CliConfig& cfg) {
    std::string content;
    if (path == "-") {
        std::ostringstream ss;
        ss << std::cin.rdbuf();
        content = ss.str();
    } else {
        std::ifstream ifs(path);
        if (!ifs.is_open()) {
            throw std::runtime_error("Cannot open config file: " + path);
        }
        std::ostringstream ss;
        ss << ifs.rdbuf();
        content = ss.str();
    }

    std::istringstream lines(content);
    std::string line;
    size_t line_no = 0;

    while (std::getline(lines, line)) {
        ++line_no;
        std::string s = trim_right(trim_left(line));
        if (s.empty() || s[0] == '#') {
            continue;
        }

        // Extract option name up to whitespace, '=', or ':'
        size_t i = 0;
        while (i < s.size() && s[i] != ' ' && s[i] != '\t' && s[i] != '=' && s[i] != ':') {
            ++i;
        }
        std::string opt_name = s.substr(0, i);

        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '=' || s[i] == ':')) {
            ++i;
        }
        std::string val = parse_value_token(s, i);
        apply_option(opt_name, val, cfg);
    }
}

void CurlRcLoader::parse_args(int argc, char** argv, CliConfig& cfg) {
    if (argc > 1 && (std::string(argv[1]) == "-q" || std::string(argv[1]) == "--disable")) {
        cfg.disable_default_rc = true;
    }

    if (!cfg.disable_default_rc) {
        for (const auto& candidate : default_config_paths(true)) {
            std::ifstream test(candidate);
            if (test.good()) {
                load_config_file(candidate, cfg);
                break; // curl uses the first default config file found
            }
        }
    }

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-q" || arg == "--disable") {
            continue;
        }
        auto take_next = [&](const std::string& flag) -> std::string {
            if (i + 1 >= argc) {
                throw std::runtime_error("Missing argument for " + flag);
            }
            return argv[++i];
        };

        if (arg == "--config" || arg == "-K") {
            load_config_file(take_next(arg), cfg);
        } else if (arg == "--ca-native") {
            cfg.ca_native = true;
        } else if (arg == "--cacert") {
            cfg.cacert = take_next(arg);
        } else if (arg == "--capath") {
            cfg.capath = take_next(arg);
        } else if (arg == "--crlfile") {
            cfg.crlfile = take_next(arg);
        } else if (arg == "--insecure" || arg == "-k") {
            cfg.insecure = true;
        } else if (arg == "--proxy-ca-native") {
            cfg.proxy_ca_native = true;
        } else if (arg == "--proxy-cacert") {
            cfg.proxy_cacert = take_next(arg);
        } else if (arg == "--proxy-capath") {
            cfg.proxy_capath = take_next(arg);
        } else if (arg == "--proxy-insecure") {
            cfg.proxy_insecure = true;
        } else if (arg == "--ssl-no-revoke") {
            cfg.ssl_no_revoke = true;
		} else if (arg == "--verbose" || arg == "-v") {
			cfg.verbose = true;
		} else if (arg == "--user-agent" || arg == "-A") {
			cfg.user_agent = take_next(arg);
        } else if (!arg.empty() && arg[0] != '-') {
            cfg.url = arg;
        }
    }
}

void CurlRcLoader::apply_to_handle(CURL* curl, const CliConfig& cfg) {
    if (!cfg.url.empty()) {
        curl_easy_setopt(curl, CURLOPT_URL, cfg.url.c_str());
    }
    if (cfg.http_version != CURL_HTTP_VERSION_NONE) {
        curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, cfg.http_version);
    }

    // Cookies: setting CURLOPT_COOKIEFILE activates the cookie parser/engine.
    if (!cfg.cookie.empty()) {
        // If val contains '=', treat as raw cookie header string; otherwise as cookie file path.
        if (cfg.cookie.find('=') != std::string::npos && cfg.cookie.find('/') == std::string::npos) {
            curl_easy_setopt(curl, CURLOPT_COOKIE, cfg.cookie.c_str());
        } else {
            curl_easy_setopt(curl, CURLOPT_COOKIEFILE, cfg.cookie.c_str());
        }
    } else if (!cfg.cookie_jar.empty()) {
        curl_easy_setopt(curl, CURLOPT_COOKIEFILE, "");
    }

    if (!cfg.cookie_jar.empty()) {
        curl_easy_setopt(curl, CURLOPT_COOKIEJAR, cfg.cookie_jar.c_str());
    }

    // CA / CRL / SSL verification
    if (!cfg.cacert.empty()) {
        curl_easy_setopt(curl, CURLOPT_CAINFO, cfg.cacert.c_str());
    }
    if (!cfg.capath.empty()) {
        curl_easy_setopt(curl, CURLOPT_CAPATH, cfg.capath.c_str());
    }
    if (!cfg.crlfile.empty()) {
        curl_easy_setopt(curl, CURLOPT_CRLFILE, cfg.crlfile.c_str());
    }

    long ssl_opts = 0;
#ifdef CURLSSLOPT_NATIVE_CA
    if (cfg.ca_native) ssl_opts |= CURLSSLOPT_NATIVE_CA;
#endif
#ifdef CURLSSLOPT_NO_REVOKE
    if (cfg.ssl_no_revoke) ssl_opts |= CURLSSLOPT_NO_REVOKE;
#endif
    if (ssl_opts != 0) {
        curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, ssl_opts);
    }

    if (cfg.insecure) {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    } else {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    }

    // Proxy TLS options
    if (!cfg.proxy_cacert.empty()) {
        curl_easy_setopt(curl, CURLOPT_PROXY_CAINFO, cfg.proxy_cacert.c_str());
    }
    if (!cfg.proxy_capath.empty()) {
        curl_easy_setopt(curl, CURLOPT_PROXY_CAPATH, cfg.proxy_capath.c_str());
    }

    long proxy_ssl_opts = 0;
#ifdef CURLSSLOPT_NATIVE_CA
    if (cfg.proxy_ca_native) proxy_ssl_opts |= CURLSSLOPT_NATIVE_CA;
#endif
    if (proxy_ssl_opts != 0) {
        curl_easy_setopt(curl, CURLOPT_PROXY_SSL_OPTIONS, proxy_ssl_opts);
    }

    if (cfg.proxy_insecure) {
        curl_easy_setopt(curl, CURLOPT_PROXY_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(curl, CURLOPT_PROXY_SSL_VERIFYHOST, 0L);
    }

	if (cfg.verbose) {
		curl_easy_setopt(curl, CURLOPT_VERBOSE, 1L);
	}

	std::string ua = cfg.user_agent.empty() ? build_default_user_agent() : cfg.user_agent;
	curl_easy_setopt(curl, CURLOPT_USERAGENT, ua.c_str());

    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
}
