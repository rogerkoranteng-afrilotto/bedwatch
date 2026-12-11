// bw-contacts: a stand-in for the relay board's contact lines, until the
// Pi's GPIO lines are wired. One device per bed, /dev/bw-contacts/<bed>:
//
//   write "1" / "0"   close / open that bed's contact (what bw-nursecall -o does)
//   read              "1\n" or "0\n", the line's level now: cat /dev/bw-contacts/3
//
// Writes are taken from the given uid only (-u, bw-nursecall's); reads follow
// the 0644 mode and, under the policy, the types allowed to connect (root
// here). Each level change is logged with its time, so a test can check what
// the "wire" did, not only what bw-nursecall says it did.
//
//   bw-contacts [-n beds] [-u writer_uid]
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <unistd.h>

#include <algorithm>

#include "platform.hpp"

using namespace bw;

namespace {

constexpr int kMax = 32;
iofunc_attr_t g_line[kMax + 1];
char g_level[kMax + 1];
resmgr_connect_funcs_t g_connect;
resmgr_io_funcs_t g_io;

int line_of(const RESMGR_OCB_T* ocb) {
    for (int b = 1; b <= kMax; ++b)
        if (ocb->attr == &g_line[b]) return b;
    return 0;
}

int io_read(resmgr_context_t* ctp, io_read_t* msg, RESMGR_OCB_T* ocb) {
    int status = iofunc_read_verify(ctp, msg, ocb, nullptr);
    if (status != EOK) return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    static char text[kMax + 1][2];
    const int b = line_of(ocb);
    text[b][0] = g_level[b];
    text[b][1] = '\n';
    const size_t off = static_cast<size_t>(ocb->offset);
    const size_t n = off < 2 ? std::min<size_t>(2 - off, msg->i.nbytes) : 0;
    _IO_SET_READ_NBYTES(ctp, n);
    if (n == 0) return _RESMGR_NPARTS(0);
    SETIOV(ctp->iov, text[b] + off, n);
    ocb->offset += n;
    return _RESMGR_NPARTS(1);
}

int io_write(resmgr_context_t* ctp, io_write_t* msg, RESMGR_OCB_T* ocb) {
    int status = iofunc_write_verify(ctp, msg, ocb, nullptr);
    if (status != EOK) return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    const size_t n = _IO_WRITE_GET_NBYTES(msg);
    if (n == 0) return EINVAL;
    char c;
    if (resmgr_msgget(ctp, &c, 1, sizeof msg->i) != 1) return EFAULT;
    if (c != '0' && c != '1') return EINVAL;
    const int b = line_of(ocb);
    if (g_level[b] != c) plat::logf(plat::LOG_INFO, "line %d -> %s", b, c == '1' ? "CLOSED" : "open");
    g_level[b] = c;
    _IO_SET_WRITE_NBYTES(ctp, n);
    return EOK;
}

}  // namespace

int main(int argc, char** argv) {
    int nbeds = 4, writer = 0;
    int c;
    while ((c = getopt(argc, argv, "n:u:")) != -1) {
        if (c == 'n') nbeds = atoi(optarg);
        else if (c == 'u') writer = atoi(optarg);
        else return 2;
    }
    if (nbeds < 1 || nbeds > kMax) return 2;
    plat::log_init("bw-contacts");

    dispatch_t* dpp = dispatch_create();
    if (!dpp) {
        plat::logf(plat::LOG_ERROR, "dispatch_create: %s", strerror(errno));
        return 1;
    }
    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof rattr);
    rattr.nparts_max = 1;
    rattr.msg_max_size = 512;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &g_connect, _RESMGR_IO_NFUNCS, &g_io);
    g_io.read = io_read;
    g_io.write = io_write;
    for (int b = 1; b <= nbeds; ++b) {
        g_level[b] = '1';  // a line nobody has driven yet reads as a call
        iofunc_attr_init(&g_line[b], S_IFCHR | 0644, nullptr, nullptr);
        g_line[b].uid = static_cast<uid_t>(writer);
        char path[64];
        snprintf(path, sizeof path, "/dev/bw-contacts/%d", b);
        if (resmgr_attach(dpp, &rattr, path, _FTYPE_ANY, 0, &g_connect, &g_io, &g_line[b]) == -1) {
            plat::logf(plat::LOG_ERROR, "resmgr_attach %s: %s", path, strerror(errno));
            return 1;
        }
    }
    plat::logf(plat::LOG_INFO, "%d contact lines on /dev/bw-contacts, writer uid %d", nbeds, writer);
    dispatch_context_t* ctp = dispatch_context_alloc(dpp);
    if (!ctp) return 1;
    for (;;) {
        if (dispatch_block(ctp) == nullptr) continue;
        dispatch_handler(ctp);
    }
}
