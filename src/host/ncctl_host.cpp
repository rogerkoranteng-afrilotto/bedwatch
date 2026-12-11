// bw-ncctl: read the host relay bank, like `cat /dev/nursecall/status` on QNX.
#include <stdio.h>

#include <cstdlib>
#include <cstring>
#include <string>

#include "ipc_host.hpp"
#include "platform.hpp"

using namespace bw;

int main(int argc, char** argv) {
    const std::string cmd = argc > 1 ? argv[1] : "status";
    if (cmd == "status") {
        const std::string p = host::rundir() + "/nursecall.status";
        FILE* f = fopen(p.c_str(), "r");
        if (!f) {
            fprintf(stderr, "bw-ncctl: %s: no relay running\n", p.c_str());
            return 1;
        }
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) fwrite(buf, 1, n, stdout);
        fclose(f);
        return 0;
    }
    if (cmd == "contacts") {  // one line: "1:0 2:1 ..." for scripts
        plat::RelayLink link{1000};
        std::string err;
        NcState st{};
        if (!link.open(err) || !link.get(st)) {
            fprintf(stderr, "bw-ncctl: %s\n", err.c_str());
            return 1;
        }
        for (int b = 0; b < st.nbeds; ++b) printf("%d:%d:%d ", b + 1, st.contact[b], st.kind[b]);
        printf("failsafe:%d\n", st.failsafe);
        return 0;
    }
    if (cmd == "board") {  // what the board sees, one line per bed: "bed:call:restarts:lost_latched:online"
        plat::CallmuxLink link{1000};
        std::string err;
        static BoardSnapshot snap;
        if (!link.open(err) || !link.board(snap)) {
            fprintf(stderr, "bw-ncctl: aggregator: %s\n", err.c_str());
            return 1;
        }
        for (int i = 0; i < snap.nbeds; ++i)
            printf("%d:%d:%u:%d:%d\n", snap.tiles[i].bed, snap.tiles[i].call, snap.tiles[i].restarts,
                   snap.tiles[i].lost_latched, snap.tiles[i].online);
        return 0;
    }
    if (cmd == "relayfault") {  // 1 if the board is showing "relay not answering"
        plat::CallmuxLink link{1000};
        std::string err;
        static BoardSnapshot snap;
        if (!link.open(err) || !link.board(snap)) {
            fprintf(stderr, "bw-ncctl: aggregator: %s\n", err.c_str());
            return 1;
        }
        printf("%d\n", snap.relay_fault);
        return 0;
    }
    if ((cmd == "reset" || cmd == "ack" || cmd == "pause" || cmd == "resume") && argc > 2) {  // as the board sends them
        plat::CallmuxLink link{1000};
        std::string err;
        if (!link.open(err)) {
            fprintf(stderr, "bw-ncctl: %s\n", err.c_str());
            return 1;
        }
        StaffMsg m{};
        init_header(m, MSG_STAFF_ACTION);
        m.bed = static_cast<uint8_t>(atoi(argv[2]));
        m.action = static_cast<uint8_t>(cmd == "reset"   ? StaffAction::Reset
                                        : cmd == "pause" ? StaffAction::Pause
                                        : cmd == "resume" ? StaffAction::Resume
                                                          : StaffAction::Ack);
        if (cmd == "pause") m.value = static_cast<uint8_t>(argc > 3 ? atoi(argv[3]) : 15);
        return link.staff(m) ? 0 : 1;
    }
    fprintf(stderr, "usage: bw-ncctl [status|contacts|board|relayfault|reset BED|ack BED|pause BED [MIN]|resume BED]\n");
    return 2;
}
