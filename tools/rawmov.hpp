// Frame reader for the clips the QNX file cameras play: a QuickTime .mov with
// one track of uncompressed 32-bit video, bytes B,G,R,A, fourcc "raw "
// (tools/make_mov.sh). No codec is involved, so bw-track can read these on the
// QNX target, whose OpenCV videoio would pull GStreamer and FFmpeg in with it.
//
// Reads the sample table (stsz, stco/co64, stts) and refuses anything it does
// not understand: another fourcc, a sample size that is not width x height x 4,
// or samples that are not stored back to back.
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace bw {

class RawMov {
public:
    ~RawMov() { if (f_) fclose(f_); }

    bool open(const std::string& path, std::string& err) {
        f_ = fopen(path.c_str(), "rb");
        if (!f_) return fail(err, "cannot open " + path);
        fseeko(f_, 0, SEEK_END);
        const int64_t end = ftello(f_);
        if (!walk(0, end, err)) return false;
        if (fourcc_ != "raw ") return fail(err, "fourcc '" + fourcc_ + "', want 'raw '");
        if (w_ <= 0 || h_ <= 0 || count_ == 0) return fail(err, "no video track");
        if (sample_size_ != static_cast<uint32_t>(w_ * h_ * 4)) return fail(err, "sample size is not width x height x 4");
        if (chunks_.empty()) return fail(err, "no chunk offsets");
        // Back to back: every chunk starts where the previous samples ended.
        // ffmpeg's muxer writes them so; anything else is refused, not guessed.
        int64_t want = chunks_[0];
        for (size_t i = 1; i < chunks_.size(); ++i) {
            if (chunks_[i] <= want || (chunks_[i] - chunks_[0]) % sample_size_) return fail(err, "samples not contiguous");
            want = chunks_[i];
        }
        if (chunks_[0] + static_cast<int64_t>(count_) * sample_size_ > end) return fail(err, "file shorter than its samples");
        if (timescale_ == 0 || delta_ == 0) return fail(err, "no sample timing");
        fseeko(f_, chunks_[0], SEEK_SET);
        bgra_.create(h_, w_, CV_8UC4);
        return true;
    }

    // Next frame as BGR, with its time in seconds from the clip start.
    bool read(cv::Mat& bgr, double& t) {
        if (next_ >= count_) return false;
        if (fread(bgra_.data, 1, sample_size_, f_) != sample_size_) return false;
        cv::cvtColor(bgra_, bgr, cv::COLOR_BGRA2BGR);
        t = static_cast<double>(next_) * delta_ / timescale_;
        ++next_;
        return true;
    }

    int width() const { return w_; }
    int height() const { return h_; }
    double fps() const { return delta_ ? static_cast<double>(timescale_) / delta_ : 0; }
    uint32_t frames() const { return count_; }

private:
    static bool fail(std::string& err, const std::string& why) { err = why; return false; }
    uint32_t be32(const unsigned char* p) const { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3]; }
    uint64_t be64(const unsigned char* p) const { return (uint64_t(be32(p)) << 32) | be32(p + 4); }

    bool body(int64_t at, int64_t n, std::vector<unsigned char>& b) {
        if (n < 0 || n > (1 << 24)) return false;  // table boxes only; mdat is never loaded
        b.resize(static_cast<size_t>(n));
        fseeko(f_, at, SEEK_SET);
        return fread(b.data(), 1, b.size(), f_) == b.size();
    }

    bool walk(int64_t from, int64_t to, std::string& err) {
        static const char* kInto[] = {"moov", "trak", "mdia", "minf", "stbl"};
        for (int64_t at = from; at + 8 <= to;) {
            unsigned char h[16];
            fseeko(f_, at, SEEK_SET);
            if (fread(h, 1, 8, f_) != 8) return fail(err, "truncated box header");
            int64_t size = be32(h), head = 8;
            const std::string type(reinterpret_cast<char*>(h + 4), 4);
            if (size == 1) {
                if (fread(h + 8, 1, 8, f_) != 8) return fail(err, "truncated box header");
                size = static_cast<int64_t>(be64(h + 8));
                head = 16;
            } else if (size == 0) {
                size = to - at;
            }
            if (size < head || at + size > to) return fail(err, "bad box size for " + type);
            bool into = false;
            for (const char* k : kInto) into |= type == k;
            if (into) {
                if (!walk(at + head, at + size, err)) return false;
            } else if (!leaf(type, at + head, size - head, err)) {
                return false;
            }
            at += size;
        }
        return true;
    }

    bool leaf(const std::string& type, int64_t at, int64_t n, std::string& err) {
        std::vector<unsigned char> b;
        if (type == "hdlr") {
            if (!body(at, n, b) || b.size() < 12) return fail(err, "bad hdlr");
            // QuickTime puts a second hdlr ("dhlr", data handler) in minf: only the
            // media handler says what the track is.
            if (std::string(reinterpret_cast<char*>(&b[4]), 4) == "dhlr") return true;
            in_video_ = std::string(reinterpret_cast<char*>(&b[8]), 4) == "vide";
            return true;
        }
        if (type == "mdhd") {
            if (!body(at, n, b) || b.size() < 24) return fail(err, "bad mdhd");
            pending_timescale_ = b[0] == 1 ? be32(&b[20]) : be32(&b[12]);
            return true;
        }
        if (!in_video_ || done_) return true;
        if (type == "stsd") {
            if (!body(at, n, b) || b.size() < 8 + 36) return fail(err, "bad stsd");
            fourcc_ = std::string(reinterpret_cast<char*>(&b[12]), 4);
            w_ = static_cast<int>((b[8 + 32] << 8) | b[8 + 33]);
            h_ = static_cast<int>((b[8 + 34] << 8) | b[8 + 35]);
            timescale_ = pending_timescale_;
        } else if (type == "stts") {
            if (!body(at, n, b) || b.size() < 16 || be32(&b[4]) < 1) return fail(err, "bad stts");
            if (be32(&b[4]) != 1) return fail(err, "variable frame timing");
            delta_ = be32(&b[12]);
        } else if (type == "stsz") {
            if (!body(at, n, b) || b.size() < 12) return fail(err, "bad stsz");
            sample_size_ = be32(&b[4]);
            count_ = be32(&b[8]);
            if (sample_size_ == 0) return fail(err, "per-sample sizes (not raw video)");
        } else if (type == "stco" || type == "co64") {
            if (!body(at, n, b) || b.size() < 8) return fail(err, "bad " + type);
            const uint32_t k = be32(&b[4]);
            const size_t step = type == "stco" ? 4 : 8;
            if (b.size() < 8 + k * step) return fail(err, "short " + type);
            for (uint32_t i = 0; i < k; ++i)
                chunks_.push_back(step == 4 ? be32(&b[8 + i * 4]) : static_cast<int64_t>(be64(&b[8 + i * 8])));
            done_ = true;  // the first video track is the one the camera plays
        }
        return true;
    }

    FILE* f_ = nullptr;
    std::string fourcc_;
    int w_ = 0, h_ = 0;
    uint32_t timescale_ = 0, pending_timescale_ = 0, delta_ = 0, sample_size_ = 0, count_ = 0, next_ = 0;
    std::vector<int64_t> chunks_;
    bool in_video_ = false, done_ = false;
    cv::Mat bgra_;
};

}  // namespace bw
