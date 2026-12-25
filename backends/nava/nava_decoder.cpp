#include "nava_decoder.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <unistd.h>

#include "core/os_pread.h"
#include "nava/nava_c.h"

namespace ae {

namespace {
int envRate() {
    const char* e = std::getenv("NAVA_RATE");
    long r = e ? std::strtol(e, nullptr, 10) : 0;
    return (r >= 8000 && r <= 768000) ? (int)r : 96000;
}
} // namespace

NavaDecoder::~NavaDecoder() { close(); }

bool NavaDecoder::open(int fd, int64_t offset, int64_t length) {
    close();
    int dupFd = ::dup(fd);
    if (dupFd < 0) return false;
    // Whole file into memory: a .nava is text, small next to the audio it makes.
    std::string text;
    int64_t pos = offset < 0 ? 0 : offset;
    const int64_t end = length < 0 ? INT64_MAX : pos + length;
    char buf[65536];
    while (pos < end) {
        size_t want = (size_t)std::min<int64_t>(sizeof buf, end - pos);
        ssize_t got = osPread(dupFd, buf, want, pos);
        if (got <= 0) break;
        text.append(buf, (size_t)got);
        pos += got;
    }
    ::close(dupFd);

    char err[256] = {0};
    doc_ = nava_open(text.data(), text.size(), err, sizeof err);
    if (!doc_) return false;

    format_.sampleRate   = envRate();
    format_.channels     = 2;
    format_.bitDepth     = 24;
    format_.subslotBytes = 3;
    format_.isFloat      = false;
    format_.isDsd        = false;
    totalFrames_ = nava_duration_frames(doc_, (uint32_t)format_.sampleRate);
    pos_ = 0;
    return true;
}

void NavaDecoder::onOutputFormat(const AudioFormat& sinkFormat) {
    // The source has no native rate: take the device's, so nothing is resampled.
    if (!doc_ || sinkFormat.sampleRate <= 0) return;
    const double frac = totalFrames_ ? (double)pos_ / (double)totalFrames_ : 0.0;
    format_.sampleRate = sinkFormat.sampleRate;
    totalFrames_ = nava_duration_frames(doc_, (uint32_t)format_.sampleRate);
    pos_ = (uint64_t)(frac * (double)totalFrames_);
    // Depth stays 24 packed: the sink converts if the device wants 32.
}

int NavaDecoder::read(uint8_t* out, int maxLen) {
    if (!doc_) return -2;
    if (pos_ >= totalFrames_) return -1;
    const int frameBytes = format_.frameBytes();
    uint64_t frames = (uint64_t)(maxLen / frameBytes);
    if (frames > 4096) frames = 4096;
    frames = std::min<uint64_t>(frames, totalFrames_ - pos_);
    if (frames == 0) return 0;
    scratch_.resize((size_t)frames * 2);
    nava_render(doc_, (uint32_t)format_.sampleRate, pos_, frames, scratch_.data());
    for (size_t i = 0; i < scratch_.size(); i++) {
        double v = std::max(-1.0, std::min(1.0, scratch_[i]));
        int32_t q = (int32_t)std::lround(v * 8388607.0);
        out[i * 3 + 0] = (uint8_t)(q & 0xFF);
        out[i * 3 + 1] = (uint8_t)((q >> 8) & 0xFF);
        out[i * 3 + 2] = (uint8_t)((q >> 16) & 0xFF);
    }
    pos_ += frames;
    return (int)(frames * (uint64_t)frameBytes);
}

int64_t NavaDecoder::durationMs() const {
    if (!doc_ || format_.sampleRate <= 0) return -1;
    return (int64_t)(totalFrames_ * 1000 / (uint64_t)format_.sampleRate);
}

bool NavaDecoder::seekMs(int64_t positionMs) {
    if (!doc_) return false;
    if (positionMs < 0) positionMs = 0;
    pos_ = std::min<uint64_t>((uint64_t)positionMs * (uint64_t)format_.sampleRate / 1000, totalFrames_);
    return true;
}

void NavaDecoder::close() {
    if (doc_) { nava_close(doc_); doc_ = nullptr; }
    totalFrames_ = pos_ = 0;
    scratch_.clear();
}

} // namespace ae
