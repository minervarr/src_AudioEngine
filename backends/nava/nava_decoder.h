#ifndef AE_BACKENDS_NAVA_DECODER_H
#define AE_BACKENDS_NAVA_DECODER_H

#include <cstdint>
#include <vector>

#include "core/decoder.hpp"

struct nava_doc;  // from musicAudioCreator's nava_c.h

namespace ae {

// .nava decode backend. A .nava file is a *source* (exact tones in exact time),
// not samples: this decoder renders it, on demand, at the rate the player asks
// for. Rendering lives in the separate musicAudioCreator library (C++23); this
// class is only the thin C++17 seam and links nothing but nava_c.h.
//
// Output: stereo, 24-bit packed little-endian, at NAVA_RATE Hz (env var,
// default 96000). Built only when CMake option AE_NAVA_DIR is set.
class NavaDecoder : public Decoder {
public:
    NavaDecoder() = default;
    ~NavaDecoder() override;

    bool open(int fd, int64_t offset, int64_t length) override;
    AudioFormat format() const override { return format_; }
    int read(uint8_t* out, int maxLen) override;
    int64_t durationMs() const override;
    bool seekMs(int64_t positionMs) override;
    void onOutputFormat(const AudioFormat& sinkFormat) override;
    void close() override;

private:
    nava_doc*    doc_ = nullptr;
    AudioFormat  format_{};
    uint64_t     totalFrames_ = 0;
    uint64_t     pos_ = 0;
    std::vector<double> scratch_;
};

} // namespace ae

#endif
