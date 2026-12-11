// bw-track: run the eye's vision (view check + detector + pose) over a video
// file and write one CSV row of 17 keypoints per frame. No pixels are written:
// the output is the same information a BedReport carries, in image pixels, so
// the decision layer can be evaluated and re-tuned without re-running models.
//
//   bw-track [-m models] [-z x0,y0,x1,y1 | -z auto] [-s step] video.mp4|clip.mov out.csv
//
// A .mov is read with tools/rawmov.hpp: the raw B,G,R,A clips the QNX file
// cameras play. That is the only input on the QNX target, where bw-track is
// built without OpenCV videoio.
#include <getopt.h>
#include <stdio.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#ifdef BW_TRACK_VIDEOIO
#include <opencv2/videoio.hpp>
#endif

#include "pose_engine.hpp"
#include "rawmov.hpp"
#include "view_check.hpp"

using namespace bw;

static float median(std::vector<float> v) {
    std::sort(v.begin(), v.end());
    return v.empty() ? 0 : v[v.size() / 2];
}

int main(int argc, char** argv) {
    std::string models = "models", zone_arg = "auto";
    int step = 1;
    int c;
    while ((c = getopt(argc, argv, "m:z:s:")) != -1) {
        if (c == 'm') models = optarg;
        else if (c == 'z') zone_arg = optarg;
        else if (c == 's') step = std::max(1, atoi(optarg));
        else return 2;
    }
    if (argc - optind != 2) {
        fprintf(stderr, "usage: bw-track [-m models] [-z x0,y0,x1,y1|auto] [-s step] video out.csv\n");
        return 2;
    }
    const std::string video = argv[optind], out_path = argv[optind + 1];
    PoseEngine engine;
    std::string err;
    if (!engine.load(models, 4, err)) {
        fprintf(stderr, "bw-track: %s\n", err.c_str());
        return 1;
    }
    // One frame source: a raw .mov (any build) or, with videoio, anything OpenCV opens.
    const bool raw = video.size() > 4 && video.compare(video.size() - 4, 4, ".mov") == 0;
    RawMov mov;
#ifdef BW_TRACK_VIDEOIO
    cv::VideoCapture cap;
#endif
    double fps = 30;
    if (raw) {
        if (!mov.open(video, err)) {
            fprintf(stderr, "bw-track: %s: %s\n", video.c_str(), err.c_str());
            return 1;
        }
        fps = mov.fps();
    } else {
#ifdef BW_TRACK_VIDEOIO
        if (!cap.open(video)) {
            fprintf(stderr, "bw-track: cannot open %s\n", video.c_str());
            return 1;
        }
        fps = cap.get(cv::CAP_PROP_FPS);
#else
        fprintf(stderr, "bw-track: %s: this build reads raw .mov clips only\n", video.c_str());
        return 2;
#endif
    }
    if (!(fps > 1 && fps < 240)) fps = 30;
    auto grab = [&](cv::Mat& f, double& t) {
        if (raw) return mov.read(f, t);
#ifdef BW_TRACK_VIDEOIO
        if (!cap.read(f)) return false;
        t = cap.get(cv::CAP_PROP_POS_MSEC) / 1000.0;  // phone clips are variable frame rate
        return true;
#else
        return false;
#endif
    };

    // Bed zone: from the command line, or the detector's COCO "bed" over the first second.
    BedZone bed;
    std::string bed_source = "none";
    std::vector<cv::Mat> head;
    cv::Mat frame;
    int w = 0, h = 0;
    std::vector<double> head_t;
    double ft = 0;
    for (int i = 0; i < static_cast<int>(fps) && grab(frame, ft); ++i) {
        head.push_back(frame.clone());
        head_t.push_back(ft);
    }
    if (head.empty()) {
        fprintf(stderr, "bw-track: no frames in %s\n", video.c_str());
        return 1;
    }
    w = head[0].cols;
    h = head[0].rows;
    if (zone_arg == "auto") {
        std::vector<float> x0, y0, x1, y1;
        for (size_t i = 0; i < head.size(); i += 3) {
            Box b;
            if (engine.find_bed(head[i], b)) {
                x0.push_back(b.x0); y0.push_back(b.y0); x1.push_back(b.x1); y1.push_back(b.y1);
            }
        }
        if (!x0.empty()) {
            bed = {median(x0), median(y0), median(x1), median(y1)};
            bed_source = "auto";
        }
    } else {
        float z[4];
        if (sscanf(zone_arg.c_str(), "%f,%f,%f,%f", &z[0], &z[1], &z[2], &z[3]) != 4) {
            fprintf(stderr, "bw-track: -z wants x0,y0,x1,y1 as fractions of the frame\n");
            return 2;
        }
        bed = {z[0] * w, z[1] * h, z[2] * w, z[3] * h};
        bed_source = "given";
    }

    FILE* out = fopen(out_path.c_str(), "w");
    if (!out) {
        fprintf(stderr, "bw-track: cannot write %s\n", out_path.c_str());
        return 1;
    }
    fprintf(out, "# source: %s\n# nominal_fps: %.3f\n# size: %d %d\n# bed_px: %.1f %.1f %.1f %.1f\n# bed_source: %s\n",
            video.c_str(), fps / step, w, h, bed.x0, bed.y0, bed.x1, bed.y1, bed_source.c_str());
    fprintf(out, "# models: yolox_tiny.onnx rtmpose-t-body7.onnx (onnxruntime)\n");
    fprintf(out, "t,present,view,mean,dark,detail,shift");
    for (int j = 0; j < kKeypoints; ++j) fprintf(out, ",x%d,y%d,s%d", j, j, j);
    fprintf(out, "\n");

    ViewCheck view;
    int index = 0, rows = 0;
    size_t hi = 0;
    for (;;) {
        cv::Mat f;
        double t;
        if (hi < head.size()) {
            t = head_t[hi];
            f = head[hi++];
        } else {
            if (!grab(f, t)) break;
        }
        if (index++ % step) continue;
        const View v = view.assess(f, t);
        Pose p;
        if (v == View::Ok) p = engine.estimate(f, bed, true);
        const ViewStats& s = view.stats();
        fprintf(out, "%.3f,%d,%d,%.1f,%.3f,%.2f,%.2f", t, p.present ? 1 : 0, static_cast<int>(v), s.mean,
                s.dark_fraction, s.detail, s.shift);
        for (const Kp& k : p.k) fprintf(out, ",%.1f,%.1f,%.2f", k.x, k.y, k.s);
        fprintf(out, "\n");
        ++rows;
    }
    head.clear();
    fclose(out);
    fprintf(stderr, "bw-track: %s -> %s (%d rows, bed %s)\n", video.c_str(), out_path.c_str(), rows, bed_source.c_str());
    return 0;
}
