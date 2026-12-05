// A file fetched from a web address (http or https), for what the app needs
// from outside: the Japanese dictionary the romaji list is made from, the
// models. Done with libcurl on OpenSSL, both built from libs/ (mk/curl.mk).
//
// What a fetch does and does not do:
//   - the file is written beside its place ("<file>.part") and put there
//     only when all of it has arrived: a fetch that fails or is stopped
//     leaves what was there before, and no half file (or, where the
//     caller asks to go on later, the part that arrived, kept as
//     "<file>.part" for the next fetch to go on from);
//   - an https address is checked against the machine's list of
//     certificate authorities (ca_bundle); without a list nothing is
//     fetched over https;
//   - a server may send the request on elsewhere (up to ten times), but
//     never from https to http;
//   - an answer that is an HTTP error (404, 500) is a failure, and its
//     body is not kept.
//
// A run can be held to this machine: with the environment variable
// VSG_FETCH_ONLY_LOCAL set (to anything but nothing), an address whose host
// is not 127.0.0.1, localhost or [::1] is refused (FetchRefused) before
// anything is sent. The tests run so: none of them can fetch from outside,
// whatever a mistake in one of them asks for.
//
// The only module that includes libcurl.

#ifndef VSG_NET_FETCH_H
#define VSG_NET_FETCH_H

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

#include "base/error.h"

namespace vsg::net {

struct FetchRequest {
    std::string url;
    std::string to; // the file to write
    // How far it is: the bytes that have arrived, and the file's size when
    // the server says it (0: not said).
    std::function<void(int64_t done, int64_t total)> on_progress;
    // Set from another thread to stop the fetch (FetchCancelled).
    const std::atomic<bool> *cancel = nullptr;
    int64_t connect_timeout_s = 30;
    // Given up when for this long fewer than 100 bytes a second arrive.
    int64_t stall_timeout_s = 60;
    // The certificate authorities for https, as one PEM file; empty: the machine's (ca_bundle).
    std::string ca_file;
    // For a large file: what an earlier fetch left ("<file>.part") is gone
    // on from, and a fetch that fails or is stopped keeps what arrived so
    // far. A server that cannot send the rest alone is asked for the whole
    // file again. The caller checks the finished file (its size, its
    // checksum): nothing here can tell that the part was of this file.
    bool resume = false;
};

struct Fetched {
    int64_t bytes = 0;        // the file's size
    int64_t resumed_from = 0; // how much of it was there already
    int64_t http_status = 0;
    std::string final_url; // where it came from in the end, when the server sent the request on
};

// Fails with FetchFailed and the reason in words (the server not found or
// not reached, an HTTP error with its number, the certificate not
// accepted, the connection lost, the file not writable), FetchRefused for
// an address that is neither http nor https, FetchCancelled when stopped.
Result<Fetched> fetch_file(const FetchRequest &request);

// The machine's list of certificate authorities: the file the environment
// variable SSL_CERT_FILE names, else the first of the usual places that is
// there (Debian and Ubuntu, Fedora, openSUSE, Alpine). Empty when none is.
std::string ca_bundle();

// "libcurl/8.23.0 OpenSSL/3.5.10": for the log.
std::string fetch_library();

} // namespace vsg::net

#endif
