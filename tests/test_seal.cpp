#include "doctest.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

#include <string>

#include "eye_os.hpp"

// In a child process (sealing is irreversible): after seal_storage(), creating,
// writing or deleting any file must fail, while already-open descriptors and
// reads keep working (the eye still reads its open video/camera handle).
TEST_CASE("a sealed eye cannot write to storage") {
    char dir[] = "/tmp/bw-seal.XXXXXX";
    REQUIRE(mkdtemp(dir) != nullptr);
    const std::string existing = std::string(dir) + "/existing";
    { FILE* f = fopen(existing.c_str(), "w"); REQUIRE(f); fputs("x", f); fclose(f); }
    const pid_t pid = fork();
    if (pid == 0) {
        std::string err;
        if (!bw::eyeos::seal_storage(err)) _exit(10);
        if (open((std::string(dir) + "/frame.ppm").c_str(), O_CREAT | O_WRONLY, 0600) >= 0) _exit(11);
        if (open(existing.c_str(), O_WRONLY) >= 0) _exit(12);
        if (unlink(existing.c_str()) == 0) _exit(13);
        if (open(existing.c_str(), O_RDONLY) < 0) _exit(14);
        _exit(0);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    REQUIRE(WIFEXITED(status));
    CHECK(WEXITSTATUS(status) == 0);
    unlink(existing.c_str());
    rmdir(dir);
}
