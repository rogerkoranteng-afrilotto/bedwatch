// bw-ward: start the whole ward on a Linux machine.
//
// This is the host's stand-in for what the QNX image does with SLM (start-up
// order, and restart of every process that dies, eyes included). On QNX, HAM
// additionally kills an eye that stops heartbeating (src/qnx/eye_os_qnx.cpp);
// see system/slm/bedwatch.slm.xml. It is a test harness, not part of the product.
#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <map>
#include <string>
#include <vector>

#include "clock.hpp"
#include "config.hpp"
#include "ipc_host.hpp"
#include "platform.hpp"

using namespace bw;

static volatile sig_atomic_t g_stop = 0;
static void on_signal(int) { g_stop = 1; }

struct Child {
    std::string name;
    std::vector<std::string> argv;
    pid_t pid = -1;
    int starts = 0;
    bool restart = true;
};

static std::string g_bin;

static pid_t spawn(Child& c) {
    std::vector<std::string> args = c.argv;
    std::vector<char*> av;
    for (auto& a : args) av.push_back(a.data());
    av.push_back(nullptr);
    const pid_t pid = fork();
    if (pid == 0) {
        execv(av[0], av.data());
        perror(av[0]);
        _exit(127);
    }
    c.pid = pid;
    ++c.starts;
    const std::string dir = host::rundir() + "/pids";
    mkdir(dir.c_str(), 0700);
    FILE* f = fopen((dir + "/" + c.name).c_str(), "w");
    if (f) {
        fprintf(f, "%d\n", pid);
        fclose(f);
    }
    plat::logf(plat::LOG_INFO, "started %s (pid %d, start %d)", c.name.c_str(), pid, c.starts);
    return pid;
}

static bool wait_for(const std::string& sock, int ms) {
    struct stat st;
    for (int i = 0; i < ms / 20; ++i) {
        if (stat(sock.c_str(), &st) == 0) return true;
        usleep(20000);
    }
    return false;
}

int main(int argc, char** argv) {
    std::string ward_path = "config/ward.conf";
    std::string models = "models";
    bool board = false, loop = false;
    int c;
    while ((c = getopt(argc, argv, "w:m:bl")) != -1) {
        if (c == 'w') ward_path = optarg;
        else if (c == 'm') models = optarg;
        else if (c == 'b') board = true;
        else if (c == 'l') loop = true;
        else {
            fprintf(stderr, "usage: bw-ward [-w ward.conf] [-m models] [-b board] [-l loop clips]\n");
            return 2;
        }
    }
    plat::log_init("bw-ward");
    WardConfig ward;
    std::string err;
    if (!load_ward(ward_path, ward, err)) {
        plat::logf(plat::LOG_ERROR, "%s: %s", ward_path.c_str(), err.c_str());
        return 1;
    }
    char self[4096];
    const ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    self[n > 0 ? n : 0] = 0;
    g_bin = std::string(self).substr(0, std::string(self).rfind('/'));

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    int maxbed = 0;
    for (auto& b : ward.beds) maxbed = std::max(maxbed, b.bed);

    std::vector<Child> kids;
    kids.push_back({"nursecall", {g_bin + "/bw-nursecall", "-n", std::to_string(maxbed), "-w",
                                  std::to_string(ward.watchdog_ms)}});
    kids.push_back({"callmux", {g_bin + "/bw-callmux", "-w", ward_path}});
    for (auto& b : ward.beds) {
        Child e{"eye" + std::to_string(b.bed),
                {g_bin + "/bw-eye", "-w", ward_path, "-b", std::to_string(b.bed), "-m", models}};
        if (loop) e.argv.push_back("-l");
        kids.push_back(e);
    }
    if (board) kids.push_back({"board", {g_bin + "/bw-board"}, -1, 0, false});

    spawn(kids[0]);
    if (!wait_for(host::sock_path("nursecall"), 3000)) plat::logf(plat::LOG_WARN, "relay socket slow to appear");
    spawn(kids[1]);
    if (!wait_for(host::sock_path(plat::kCallmuxName), 3000)) plat::logf(plat::LOG_WARN, "aggregator slow to appear");
    for (size_t i = 2; i < kids.size(); ++i) spawn(kids[i]);

    while (!g_stop) {
        int status;
        const pid_t pid = waitpid(-1, &status, WNOHANG);
        if (pid > 0) {
            for (auto& k : kids) {
                if (k.pid != pid) continue;
                plat::logf(plat::LOG_WARN, "%s (pid %d) %s %d", k.name.c_str(), pid,
                           WIFSIGNALED(status) ? "killed by signal" : "exited", WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status));
                k.pid = -1;
                if (k.restart && !g_stop) {
                    usleep(200000);
                    spawn(k);
                }
            }
            continue;
        }
        usleep(50000);
    }
    for (auto it = kids.rbegin(); it != kids.rend(); ++it)
        if (it->pid > 0) kill(it->pid, SIGTERM);
    usleep(300000);
    while (waitpid(-1, nullptr, WNOHANG) > 0) {
    }
    return 0;
}
