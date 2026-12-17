#include "net/fetch.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <mutex>

#include <arpa/inet.h>
#include <curl/curl.h>
#include <netinet/in.h>
#include <sys/socket.h>

namespace vsg::net {

namespace {

void start_library() {
    static std::once_flag once;
    std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

struct Transfer {
    std::FILE *file = nullptr;
    int64_t offset = 0; // what was there before this go
    bool write_failed = false;
    const FetchRequest *request = nullptr;
    bool only_local = false;      // VSG_FETCH_ONLY_LOCAL: every connection goes to this machine or is not made
    bool refused_address = false; // a connection was not made for that
};

// Before every connection libcurl makes, a redirected one too: with only_local, one to an address that is not
// this machine's is not made. (The address asked for is held against the list before the fetch; where a server
// sends the request on is only known here.)
curl_socket_t open_socket(void *user, curlsocktype purpose, curl_sockaddr *address) {
    auto &transfer = *static_cast<Transfer *>(user);
    if (transfer.only_local && purpose == CURLSOCKTYPE_IPCXN) {
        bool local = false;
        if (address->family == AF_INET) {
            sockaddr_in in{};
            std::memcpy(&in, &address->addr, sizeof in);
            local = (ntohl(in.sin_addr.s_addr) >> 24) == 127;
        } else if (address->family == AF_INET6) {
            sockaddr_in6 in6{};
            std::memcpy(&in6, &address->addr, sizeof in6);
            local = IN6_IS_ADDR_LOOPBACK(&in6.sin6_addr);
        }
        if (!local) {
            transfer.refused_address = true;
            return CURL_SOCKET_BAD;
        }
    }
    return ::socket(address->family, address->socktype, address->protocol);
}

size_t on_body(char *data, size_t size, size_t count, void *user) {
    auto &transfer = *static_cast<Transfer *>(user);
    const size_t written = std::fwrite(data, size, count, transfer.file);
    if (written != count) transfer.write_failed = true;
    return written * size;
}

int on_progress(void *user, curl_off_t total, curl_off_t done, curl_off_t, curl_off_t) {
    const auto &transfer = *static_cast<Transfer *>(user);
    if (transfer.request->cancel && transfer.request->cancel->load()) return 1; // stops the transfer
    if (transfer.request->on_progress)
        transfer.request->on_progress(transfer.offset + done, total > 0 ? transfer.offset + total : 0);
    return 0;
}

bool is_https(const std::string &url) {
    return url.starts_with("https://");
}

// The host an http or https address names (what stands between "//" and
// the next "/", "?" or "#", without a port); empty when a user name stands
// before it, which no address of ours has.
std::string host_of(const std::string &url) {
    const size_t from = url.find("//") + 2;
    std::string host = url.substr(from, url.find_first_of("/?#", from) - from);
    if (host.find('@') != std::string::npos) return {};
    if (host.starts_with('[')) return host.substr(0, host.find(']') + 1);
    return host.substr(0, host.find(':'));
}

} // namespace

std::string ca_bundle() {
    std::error_code error;
    if (const char *named = std::getenv("SSL_CERT_FILE"); named && *named) return named;
    for (const char *path : {"/etc/ssl/certs/ca-certificates.crt",                // Debian, Ubuntu, Arch
                             "/etc/pki/tls/certs/ca-bundle.crt",                  // Fedora, RHEL
                             "/etc/ssl/ca-bundle.pem",                            // openSUSE
                             "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem", // CentOS
                             "/etc/ssl/cert.pem"})                                // Alpine
        if (std::filesystem::is_regular_file(path, error)) return path;
    return {};
}

std::string fetch_library() {
    start_library();
    const curl_version_info_data *info = curl_version_info(CURLVERSION_NOW);
    return std::format("libcurl/{} {}", info->version, info->ssl_version ? info->ssl_version : "no TLS");
}

namespace {

// One go at the file, from `from` bytes on (0: all of it). `range_refused`
// is set when the server could not send the rest alone.
Result<Fetched> fetch_once(const FetchRequest &request, const std::string &ca, int64_t from, bool *range_refused) {
    CURL *curl = curl_easy_init();
    if (!curl) return fail(Msg::FetchFailed, "the fetch could not be set up");

    const std::string part = request.to + ".part";
    Transfer transfer;
    transfer.request = &request;
    transfer.offset = from;
    transfer.file = std::fopen(part.c_str(), from > 0 ? "ab" : "wb");
    if (!transfer.file) {
        curl_easy_cleanup(curl);
        return fail(Msg::FetchFailed, std::format("{} cannot be written", part));
    }

    char reason[CURL_ERROR_SIZE] = "";
    curl_easy_setopt(curl, CURLOPT_URL, request.url.c_str());
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, reason);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "Video-Sync-GUI");
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
    // sent on from https, only to https
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, is_https(request.url) ? "https" : "http,https");
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, static_cast<long>(request.connect_timeout_s));
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 100L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, static_cast<long>(request.stall_timeout_s));
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    if (!ca.empty()) curl_easy_setopt(curl, CURLOPT_CAINFO, ca.c_str());
    if (from > 0) curl_easy_setopt(curl, CURLOPT_RESUME_FROM_LARGE, static_cast<curl_off_t>(from));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_body);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &transfer);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, on_progress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &transfer);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    if (const char *only_local = std::getenv("VSG_FETCH_ONLY_LOCAL"); only_local && *only_local) {
        transfer.only_local = true;
        curl_easy_setopt(curl, CURLOPT_OPENSOCKETFUNCTION, open_socket);
        curl_easy_setopt(curl, CURLOPT_OPENSOCKETDATA, &transfer);
    }

    const CURLcode code = curl_easy_perform(curl);
    Fetched fetched;
    long status = 0;
    curl_off_t bytes = 0;
    char *final_url = nullptr;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_getinfo(curl, CURLINFO_SIZE_DOWNLOAD_T, &bytes);
    curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &final_url);
    fetched.http_status = status;
    fetched.bytes = from + bytes;
    fetched.resumed_from = from;
    if (final_url) fetched.final_url = final_url;
    curl_easy_cleanup(curl);
    const bool closed = std::fclose(transfer.file) == 0;

    std::error_code error;
    // what arrived is thrown away, or kept for the next fetch to go on from
    const auto failed = [&](Msg number, std::string why, bool keep) -> Result<Fetched> {
        if (!keep || std::filesystem::file_size(part, error) == 0 || error) std::filesystem::remove(part, error);
        return fail(number, std::move(why));
    };
    if (code == CURLE_ABORTED_BY_CALLBACK && request.cancel && request.cancel->load())
        return failed(Msg::FetchCancelled, std::format("the fetch of {} was stopped", request.url), request.resume);
    if (transfer.write_failed || (code == CURLE_OK && !closed))
        return failed(Msg::FetchFailed, std::format("{} could not be written (is the disk full?)", part),
                      request.resume);
    if (transfer.refused_address)
        return failed(Msg::FetchRefused,
                      std::format("{} is not fetched: it was sent on to an address that is not this machine's, and "
                                  "this run may fetch only from this machine (VSG_FETCH_ONLY_LOCAL is set)",
                                  request.url),
                      false);
    if (code == CURLE_RANGE_ERROR && from > 0) {
        *range_refused = true;
        return failed(Msg::FetchFailed, std::format("{} cannot send the rest of the file alone", request.url), false);
    }
    if (code != CURLE_OK) {
        // libcurl's own words for what went wrong, and the fuller ones when it gave them
        std::string why = curl_easy_strerror(code);
        if (*reason && why != reason) why += std::format(" ({})", reason);
        return failed(Msg::FetchFailed, std::format("{} was not fetched: {}", request.url, why), request.resume);
    }
    std::filesystem::rename(part, request.to, error);
    if (error)
        return failed(Msg::FetchFailed,
                      std::format("{} could not be put in its place: {}", request.to, error.message()), false);
    return fetched;
}

} // namespace

Result<Fetched> fetch_file(const FetchRequest &request) {
    if (!request.url.starts_with("http://") && !is_https(request.url))
        return fail(Msg::FetchRefused, std::format("{} is no http or https address", request.url));
    if (const char *only_local = std::getenv("VSG_FETCH_ONLY_LOCAL"); only_local && *only_local) {
        const std::string host = host_of(request.url);
        if (host != "127.0.0.1" && host != "localhost" && host != "[::1]")
            return fail(Msg::FetchRefused, std::format("{} is not fetched: this run may fetch only from this machine "
                                                       "(VSG_FETCH_ONLY_LOCAL is set)",
                                                       request.url));
    }
    std::string ca = request.ca_file;
    if (is_https(request.url) && ca.empty()) {
        ca = ca_bundle();
        if (ca.empty())
            return fail(Msg::FetchFailed,
                        std::format("{} is not fetched: the machine's list of certificate authorities was not found "
                                    "(the environment variable SSL_CERT_FILE can name it)",
                                    request.url));
    }
    start_library();
    // what an earlier fetch left of the file
    std::error_code error;
    int64_t have = 0;
    if (request.resume) {
        const auto size = std::filesystem::file_size(request.to + ".part", error);
        if (!error) have = static_cast<int64_t>(size);
    }
    bool range_refused = false;
    Result<Fetched> fetched = fetch_once(request, ca, have, &range_refused);
    // a server that cannot send the rest alone: the whole file, once
    if (!fetched && range_refused) fetched = fetch_once(request, ca, 0, &range_refused);
    return fetched;
}

} // namespace vsg::net
