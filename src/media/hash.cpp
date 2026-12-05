#include "media/hash.h"

#include <new>

extern "C" {
#include <libavutil/md5.h>
#include <libavutil/mem.h>
#include <libavutil/sha.h>
}

namespace vsg::media {

Sha256::Sha256() : context_(av_sha_alloc()) {
    if (!context_) throw std::bad_alloc();
    av_sha_init(context_, 256);
}

Sha256::~Sha256() {
    av_free(context_);
}

void Sha256::update(std::span<const uint8_t> data) {
    av_sha_update(context_, data.data(), data.size());
}

std::string Sha256::hex() {
    uint8_t sum[32];
    av_sha_final(context_, sum);
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (uint8_t byte : sum) {
        out += digits[byte >> 4];
        out += digits[byte & 15];
    }
    return out;
}

Md5::Md5() : context_(av_md5_alloc()) {
    if (!context_) throw std::bad_alloc();
    av_md5_init(context_);
}

Md5::~Md5() {
    av_free(context_);
}

void Md5::update(std::span<const uint8_t> data) {
    av_md5_update(context_, data.data(), data.size());
}

std::array<uint8_t, 16> Md5::digest() {
    std::array<uint8_t, 16> sum{};
    av_md5_final(context_, sum.data());
    return sum;
}

} // namespace vsg::media
