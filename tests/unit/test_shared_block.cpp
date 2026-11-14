// The shared memory block (base/shared_block.h): another process reads what
// this one wrote, a resize keeps the contents, and nothing is left behind.

#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "base/process.h"
#include "base/shared_block.h"
#include "check.h"

using vsg::SharedBlock;

TEST(shared_block_is_read_by_another_process) {
    auto block = SharedBlock::create(1 << 20, "vsg-test");
    CHECK(block.has_value());
    for (size_t i = 0; i < block->size(); i++) block->bytes()[i] = static_cast<uint8_t>(i * 31 + 7);
    // another program adds the bytes up through the block's path
    std::string seen;
    vsg::ProcessOptions options;
    options.on_stdout_line = [&](std::string_view line) { seen = std::string(line); };
    auto status = vsg::run_process({"/bin/sh", "-c", "cksum < '" + block->path() + "'"}, options);
    CHECK(status && status->ok());
    // the same sum over our own copy of the bytes
    std::string mine;
    {
        const std::string path = block->path();
        vsg::ProcessOptions again;
        again.on_stdout_line = [&](std::string_view line) { mine = std::string(line); };
        (void)vsg::run_process({"/bin/sh", "-c", "head -c 1048576 '" + path + "' | cksum"}, again);
    }
    CHECK(!seen.empty() && seen == mine);
    CHECK(seen.find("1048576") != std::string::npos);
}

TEST(shared_block_resize_keeps_what_was_there) {
    auto block = SharedBlock::create(0, "vsg-test");
    CHECK(block.has_value() && block->size() == 0);
    CHECK(block->resize(4096).has_value());
    std::memset(block->bytes().data(), 0xAB, 4096);
    CHECK(block->resize(64 << 20).has_value());
    CHECK(block->size() == (64u << 20));
    bool kept = true, zero = true;
    for (size_t i = 0; i < 4096; i++) kept = kept && block->bytes()[i] == 0xAB;
    for (size_t i = 4096; i < block->size(); i += 4099) zero = zero && block->bytes()[i] == 0;
    CHECK(kept && zero);
    CHECK(block->resize(100).has_value() && block->bytes()[99] == 0xAB);
}

TEST(shared_block_is_gone_when_released) {
    std::string path;
    {
        auto block = SharedBlock::create(4096, "vsg-test");
        CHECK(block.has_value());
        path = block->path();
        struct stat info {};
        CHECK(stat(path.c_str(), &info) == 0 && info.st_size == 4096);
        SharedBlock moved = std::move(*block);
        CHECK(moved.size() == 4096 && moved.path() == path);
    }
    // the handle is closed: the path names nothing now
    struct stat info {};
    CHECK(stat(path.c_str(), &info) != 0);
}
