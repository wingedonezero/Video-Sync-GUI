// SHA-256 and MD5 over data that arrives in pieces (FFmpeg's libavutil). Used
// to prove that decoded audio is what a plan says it must be, and for the MD5
// a FLAC file carries of its own samples.

#ifndef VSG_MEDIA_HASH_H
#define VSG_MEDIA_HASH_H

#include <array>
#include <cstdint>
#include <span>
#include <string>

struct AVSHA;
struct AVMD5;

namespace vsg::media {

class Sha256 {
  public:
    Sha256();
    ~Sha256();
    Sha256(const Sha256 &) = delete;
    Sha256 &operator=(const Sha256 &) = delete;

    void update(std::span<const uint8_t> data);
    // The sum as 64 hex digits. Ends the sum: nothing may be added after.
    std::string hex();

  private:
    AVSHA *context_;
};

class Md5 {
  public:
    Md5();
    ~Md5();
    Md5(const Md5 &) = delete;
    Md5 &operator=(const Md5 &) = delete;

    void update(std::span<const uint8_t> data);
    // Ends the sum.
    std::array<uint8_t, 16> digest();

  private:
    AVMD5 *context_;
};

} // namespace vsg::media

#endif
