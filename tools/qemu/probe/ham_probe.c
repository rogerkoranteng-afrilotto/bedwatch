/* On-target check: can this uid/gid attach itself to HAM? Prints each step. */
#include <errno.h>
#include <fcntl.h>
#include <ha/ham.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
int main(void) {
    printf("uid %d gid %d egid %d\n", (int)getuid(), (int)getgid(), (int)getegid());
    int fd = open("/proc/ham/.ctl", O_WRONLY);
    printf("open .ctl O_WRONLY: %s\n", fd >= 0 ? "ok" : strerror(errno));
    if (fd >= 0) close(fd);
    fd = open("/proc/ham/.ctl", O_RDWR);
    printf("open .ctl O_RDWR: %s\n", fd >= 0 ? "ok" : strerror(errno));
    if (fd >= 0) close(fd);
    fd = open("/proc/ham", O_RDONLY);
    printf("open /proc/ham: %s\n", fd >= 0 ? "ok" : strerror(errno));
    if (fd >= 0) close(fd);
    ham_entity_t* e = ham_attach_self("bw-probe-hb", 1000000000ull, 1, 2, 0);
    printf("ham_attach_self: %s\n", e ? "ok" : strerror(errno));
    if (e) ham_detach_self(e, 0);
    return 0;
}
