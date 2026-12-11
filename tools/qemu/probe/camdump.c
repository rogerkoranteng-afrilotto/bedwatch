/* camdump: write the raw bytes of N viewfinder buffers from one camapi unit, as the eye gets them.
 *   camdump <unit> <frames> <out.raw>      (ward stopped; run as root or a sensor-group user)
 * Each frame is written tightly packed (width*4 bytes per row, stride dropped). Prints frametype,
 * size and the first pixel's bytes, so a byte-order mistake shows directly (BGR8888: alpha last).
 * Used to prove the target's pixels equal the host decode (tools/qemu/frame_parity.py). */
#include <camera/camera_api.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>

int main(int argc, char** argv) {
    if (argc < 4) { fprintf(stderr, "usage: camdump unit frames out.raw\n"); return 2; }
    camera_unit_t unit = (camera_unit_t)atoi(argv[1]);
    int n = atoi(argv[2]);
    FILE* out = fopen(argv[3], "wb");
    camera_handle_t h = CAMERA_HANDLE_INVALID;
    if (!out || camera_open(unit, CAMERA_MODE_DREAD | CAMERA_MODE_PREAD | CAMERA_MODE_PWRITE, &h) != CAMERA_EOK) {
        fprintf(stderr, "open failed\n"); return 1;
    }
    camera_set_vf_property(h, CAMERA_IMGPROP_FORMAT, CAMERA_FRAMETYPE_BGR8888);
    int chid = ChannelCreate(_NTO_CHF_PRIVATE);
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (camera_start_viewfinder(h, NULL, NULL, NULL) != CAMERA_EOK) { fprintf(stderr, "vf failed\n"); return 1; }
    struct sigevent ev; int key = -1;
    SIGEV_PULSE_INIT(&ev, coid, SIGEV_PULSE_PRIO_INHERIT, _PULSE_CODE_MINAVAIL + 1, NULL);
    if (camera_enable_viewfinder_event(h, CAMERA_EVENTMODE_READONLY, &key, &ev) != CAMERA_EOK) {
        fprintf(stderr, "event failed\n"); return 1;
    }
    for (int got = 0; got < n;) {
        struct _pulse p;
        if (MsgReceivePulse(chid, &p, sizeof p, NULL) == -1) break;
        camera_buffer_t b;
        if (camera_get_viewfinder_buffers(h, key, &b, NULL) != CAMERA_EOK) continue;
        if (b.frametype == CAMERA_FRAMETYPE_BGR8888) {
            const camera_frame_rgb8888_t* d = &b.framedesc.bgr8888;
            const unsigned char* px = (const unsigned char*)b.framebuf;
            printf("frame %d type=%d %ux%u stride=%u ts=%lld px0: %u %u %u %u\n", got, (int)b.frametype,
                   d->width, d->height, d->stride, (long long)b.frametimestamp, px[0], px[1], px[2], px[3]);
            for (uint32_t y = 0; y < d->height; y++) fwrite(px + (size_t)y * d->stride, 4, d->width, out);
            got++;
        } else {
            printf("frametype %d, not BGR8888\n", (int)b.frametype);
        }
        camera_return_buffer(h, &b);
    }
    camera_stop_viewfinder(h);
    camera_close(h);
    fclose(out);
    return 0;
}
