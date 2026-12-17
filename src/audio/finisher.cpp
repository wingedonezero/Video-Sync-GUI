#include "audio/finisher.h"

#include <filesystem>
#include <format>

namespace vsg::audio {

namespace {

std::unexpected<Error> failed(std::string text) {
    return fail(Msg::AudioFinishFailed, std::move(text));
}

void remove_file(const std::string &path) {
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

// An error from a stage, with what the stage was; a cancelled run stays what it is.
std::unexpected<Error> stage_failed(std::string_view what, const Error &error) {
    if (error.code == Msg::ToolCancelled) return std::unexpected(error);
    return failed(std::format("{}: {}", what, error.text));
}

} // namespace

bool FinishResult::native_layout() const {
    const auto layout = output_layout(format);
    return layout && is_native_layout(*layout, format.channels);
}

Result<FinishResult> finish(const std::string &source, int stream_index, const EditPlan &plan, const std::string &out,
                            const TagsFor &tags, const FlacTools &tools) {
    // (an encode that fails removes what it wrote: were that the source, the source would be gone)
    std::error_code ec;
    if (std::filesystem::exists(out, ec) && std::filesystem::equivalent(source, out, ec))
        return std::unexpected(
            Error{Msg::AudioOutputIsInput, std::format("{} is the file read: the FLAC is not written over it", out)});
    const auto format = probe_source_format(source, stream_index, tools);
    if (!format) return stage_failed("cannot read the source format", format.error());
    if (const int bits = format->out_bits(); bits != 16 && bits != 20 && bits != 24)
        return failed(std::format("{}-bit {} audio cannot be stored in FLAC here (16/20/24-bit only)",
                                  format->bits ? std::to_string(format->bits) : std::string("unknown"),
                                  format->sample_fmt));
    const auto expected = scan_expected(source, stream_index, *format, plan, tools);
    if (!expected) return stage_failed("source does not decode cleanly", expected.error());
    auto tag_values = tags(*expected);
    if (!tag_values) return std::unexpected(tag_values.error());

    FinishResult result{*format, *expected, std::move(*tag_values), std::nullopt, out};
    if (expected->output_samples.value == 0) {
        // The delay or the trim removes the whole track: an empty file is never handed over.
        result.check = OutputCheck{Samples(0),
                                   {std::format("the plan leaves no audio (source has {} samples per channel)",
                                                expected->source_samples.value)}};
        return result;
    }
    const auto encoded = encode(source, stream_index, *format, plan, result.tags, out, tools);
    if (!encoded) return std::unexpected(encoded.error());
    if (!*encoded) {
        remove_file(out);
        return result;
    }
    auto check = check_output(out, *expected, *format, tools);
    if (!check) {
        remove_file(out);
        return stage_failed("the FLAC output does not decode cleanly", check.error());
    }
    if (!check->ok()) remove_file(out);
    result.check = std::move(*check);
    return result;
}

} // namespace vsg::audio
