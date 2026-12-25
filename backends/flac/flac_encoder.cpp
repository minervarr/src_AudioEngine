#include "flac_encoder.h"

#include <unistd.h>

#include <FLAC/metadata.h>
#include <FLAC/stream_encoder.h>

namespace ae {

// enc_ is held as void* in the header (libFLAC's handle is an anonymous-struct
// typedef and can't be forward-declared). Cast back here.
static inline FLAC__StreamEncoder* E(void* p) {
    return static_cast<FLAC__StreamEncoder*>(p);
}

FlacEncoder::~FlacEncoder() { close(); }

bool FlacEncoder::open(int fd, const AudioFormat& fmt) {
    close();
    if (fmt.channels <= 0 || fmt.sampleRate <= 0 || fmt.isFloat) return false;
    int bits = fmt.bitDepth > 0 ? fmt.bitDepth : 16;
    int sub = fmt.subslotBytes > 0 ? fmt.subslotBytes : (bits + 7) / 8;
    if (sub < 2 || sub > 4 || bits < 4 || bits > sub * 8) return false;
    channels_ = fmt.channels;
    subslot_ = sub;
    shift_ = sub * 8 - bits;

    int dupFd = ::dup(fd);
    if (dupFd < 0) return false;
    file_ = ::fdopen(dupFd, "wb");
    if (!file_) { ::close(dupFd); return false; }

    enc_ = FLAC__stream_encoder_new();
    if (!enc_) { std::fclose(file_); file_ = nullptr; return false; }

    FLAC__stream_encoder_set_channels(E(enc_), (unsigned)channels_);
    FLAC__stream_encoder_set_bits_per_sample(E(enc_), (unsigned)bits);
    FLAC__stream_encoder_set_sample_rate(E(enc_), (unsigned)fmt.sampleRate);
    FLAC__stream_encoder_set_compression_level(E(enc_), 5);
    FLAC__stream_encoder_set_total_samples_estimate(E(enc_), 0);   // streaming capture
    // 32-bit samples and rates above 192 kHz are valid FLAC but outside the
    // streamable subset, which libFLAC enforces by default.
    FLAC__stream_encoder_set_streamable_subset(E(enc_), false);

    if (!tags_.empty()) {
        FLAC__StreamMetadata* vc = FLAC__metadata_object_new(FLAC__METADATA_TYPE_VORBIS_COMMENT);
        if (vc) {
            for (const auto& kv : tags_) {
                FLAC__StreamMetadata_VorbisComment_Entry e;
                if (FLAC__metadata_object_vorbiscomment_entry_from_name_value_pair(
                        &e, kv.first.c_str(), kv.second.c_str()))
                    FLAC__metadata_object_vorbiscomment_append_comment(vc, e, /*copy=*/false);
            }
            meta_[0] = vc;
            // Room for the numbers only known at the end (drift, loss).
            FLAC__StreamMetadata* pad = FLAC__metadata_object_new(FLAC__METADATA_TYPE_PADDING);
            int count = 1;
            if (pad) {
                pad->length = 2048;
                meta_[1] = pad;
                count = 2;
            }
            FLAC__stream_encoder_set_metadata(E(enc_), reinterpret_cast<FLAC__StreamMetadata**>(meta_), count);
        }
    }

    // init_FILE seeks the FILE to patch STREAMINFO/seektable on finish().
    if (FLAC__stream_encoder_init_FILE(E(enc_), file_, nullptr, nullptr)
            != FLAC__STREAM_ENCODER_INIT_STATUS_OK) {
        close();
        return false;
    }
    inited_ = true;
    return true;
}

bool FlacEncoder::appendTags(const std::string& path,
                             const std::vector<std::pair<std::string, std::string>>& tags) {
    FLAC__Metadata_Chain* chain = FLAC__metadata_chain_new();
    if (!chain) return false;
    bool ok = false;
    if (FLAC__metadata_chain_read(chain, path.c_str())) {
        FLAC__Metadata_Iterator* it = FLAC__metadata_iterator_new();
        if (it) {
            FLAC__metadata_iterator_init(it, chain);
            do {
                FLAC__StreamMetadata* blk = FLAC__metadata_iterator_get_block(it);
                if (!blk || blk->type != FLAC__METADATA_TYPE_VORBIS_COMMENT) continue;
                ok = true;
                for (const auto& kv : tags) {
                    FLAC__StreamMetadata_VorbisComment_Entry e;
                    if (FLAC__metadata_object_vorbiscomment_entry_from_name_value_pair(
                            &e, kv.first.c_str(), kv.second.c_str()))
                        ok = FLAC__metadata_object_vorbiscomment_append_comment(blk, e, false) && ok;
                }
                break;
            } while (FLAC__metadata_iterator_next(it));
            FLAC__metadata_iterator_delete(it);
        }
        if (ok) {
            FLAC__metadata_chain_sort_padding(chain);
            ok = FLAC__metadata_chain_write(chain, /*use_padding=*/true, /*preserve_file_stats=*/false);
        }
    }
    FLAC__metadata_chain_delete(chain);
    return ok;
}

bool FlacEncoder::encode(const uint8_t* pcm, int len) {
    if (!enc_ || channels_ <= 0) return false;
    const int frames = len / (subslot_ * channels_);
    if (frames <= 0) return true;
    const int samples = frames * channels_;

    // Each sample: read `subslot_` bytes little-endian into the top of a
    // uint32, reinterpret as signed (sign comes from the subslot's MSB), then
    // arithmetic-shift down to its bitDepth significant bits. Exact for every
    // supported layout: no rounding, no dither, nothing dropped but padding.
    if ((int)scratch_.size() < samples) scratch_.resize(samples);
    const int topShift = (4 - subslot_) * 8;
    const int down = topShift + shift_;
    for (int i = 0; i < samples; i++) {
        const uint8_t* p = pcm + (size_t)i * subslot_;
        uint32_t v = 0;
        for (int b = 0; b < subslot_; b++) v |= (uint32_t)p[b] << (8 * b);
        scratch_[i] = (int32_t)(v << topShift) >> down;
    }

    return FLAC__stream_encoder_process_interleaved(
        E(enc_), reinterpret_cast<const FLAC__int32*>(scratch_.data()),
        (unsigned)frames) != 0;
}

void FlacEncoder::close() {
    if (enc_) {
        FLAC__stream_encoder_finish(E(enc_));     // flush + patch headers
        FLAC__stream_encoder_delete(E(enc_));
        enc_ = nullptr;
        // After a successful init_FILE, finish() fcloses the FILE itself.
        if (inited_) file_ = nullptr;
        inited_ = false;
    }
    for (void*& m : meta_) {
        if (m) FLAC__metadata_object_delete(static_cast<FLAC__StreamMetadata*>(m));
        m = nullptr;
    }
    if (file_) { std::fclose(file_); file_ = nullptr; }   // also closes the dup fd
    channels_ = 0;
    subslot_ = 2;
    shift_ = 0;
}

} // namespace ae
