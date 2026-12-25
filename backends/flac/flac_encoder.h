#ifndef AE_BACKENDS_FLAC_ENCODER_H
#define AE_BACKENDS_FLAC_ENCODER_H

#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "core/encoder.hpp"

namespace ae {

// Native FLAC encode via vendored libFLAC (BSD-3-Clause). Implements the Encoder
// seam: interleaved PCM in, a .flac stream out on a file descriptor. Used by the
// Recorder to capture mic audio to FLAC. The only includer of
// <FLAC/stream_encoder.h>.
//
// Input is interleaved little-endian integer PCM described by the AudioFormat
// given to open(): `subslotBytes` per sample (2, 3 or 4) carrying `bitDepth`
// significant bits, LEFT-aligned in the subslot the way UAC delivers them (24
// bits in a 4-byte subslot occupy the top three bytes). 16-bit in 2 bytes is the
// AAudio capture format. Float input is refused: convert before encoding. The
// encoder dup()s
// the fd and wraps it in a FILE* so libFLAC can seek back and patch STREAMINFO /
// the seektable at close().
class FlacEncoder : public Encoder {
public:
    FlacEncoder() = default;
    ~FlacEncoder() override;

    // Vorbis comments written into the header (DEVICE, CHANNEL_1, ...). Call
    // before open(). They stay set until replaced.
    void setTags(std::vector<std::pair<std::string, std::string>> tags) { tags_ = std::move(tags); }

    // Appends Vorbis comments to a finished file, in place. open() reserves
    // padding for this whenever tags were set, so nothing is rewritten.
    static bool appendTags(const std::string& path,
                           const std::vector<std::pair<std::string, std::string>>& tags);

    bool open(int fd, const AudioFormat& fmt) override;
    bool encode(const uint8_t* pcm, int len) override;
    void close() override;

private:
    void*                enc_ = nullptr;   // FLAC__StreamEncoder* (opaque)
    std::FILE*           file_ = nullptr;
    bool                 inited_ = false;  // libFLAC owns (and fcloses) file_ once true
    int                  channels_ = 0;
    int                  subslot_ = 2;   // bytes per sample on input
    int                  shift_ = 0;     // subslot*8 - bitDepth (left-aligned padding)
    std::vector<std::pair<std::string, std::string>> tags_;
    void*                meta_[2] = {nullptr, nullptr};   // FLAC__StreamMetadata* (opaque)
    std::vector<int32_t> scratch_;       // PCM -> right-justified int32 for libFLAC
};

} // namespace ae

#endif // AE_BACKENDS_FLAC_ENCODER_H
