// The eye's QNX hooks: give up storage for good, and prove liveness to HAM.
#include <errno.h>
#include <signal.h>
#include <ha/ham.h>
#include <secpol/secpol.h>
#include <stdio.h>
#include <string.h>
#include <sys/procmgr.h>
#include <unistd.h>

#include "eye_os.hpp"
#include "platform.hpp"

namespace bw::eyeos {

bool seal_storage(std::string& err) {
    // bedwatch.secpol: "derive_type bw_eye_t sealed bw_eye_sealed_t;". The
    // sealed type has channel connections to the aggregator, slogger2, the
    // sensor service and HAM, and to nothing that serves a filesystem, so no
    // open() of any path can succeed from here on, read or write.
    if (secpol_transition_type(nullptr, "sealed", 0) != 0) {
        err = std::string("secpol_transition_type(sealed): ") + strerror(errno);
        return false;
    }
    // And it can never start another program to do it on its behalf.
    const unsigned all = PROCMGR_ADN_ROOT | PROCMGR_ADN_NONROOT | PROCMGR_AOP_DENY | PROCMGR_AOP_LOCK;
    const int rc = procmgr_ability(0, all | PROCMGR_AID_SPAWN, all | PROCMGR_AID_FORK, PROCMGR_AID_EOL);
    if (rc != EOK) {  // procmgr_ability() returns the error code; errno is not set
        err = std::string("procmgr_ability: ") + strerror(rc);
        return false;
    }
    return true;
}

static ham_entity_t* g_hb = nullptr;

void heartbeat_attach(int bed, uint32_t period_ms) {
    char name[32];
    snprintf(name, sizeof name, "bw-eye%d-hb", bed);
    // One missed beat = low, two = high. hp is in nanoseconds.
    const uint64_t hp = static_cast<uint64_t>(period_ms) * 1000000ull;
    g_hb = ham_attach_self(name, hp, 1, 2, 0);
    if (!g_hb && errno == EEXIST) {
        // The entity of the eye this one replaces (HAM killed it, SLM started
        // us) may still be in HAM's context: entity names must be unique, so
        // without this every restarted eye would run with no hang detection.
        // ham_detach_self() takes a handle "obtained from ham_entity_handle()"
        // as well as one from ham_attach_self(); ham_detach_name() is for
        // entities that are not self-attached, so it is not used here.
        ham_entity_t* old = ham_entity_handle(0, name, 0);
        if (old) {
            if (ham_detach_self(old, 0) == -1)
                plat::logf(plat::LOG_WARN, "ham_detach_self(%s): %s", name, strerror(errno));
            ham_entity_handle_free(old);
        }
        g_hb = ham_attach_self(name, hp, 1, 2, 0);
        if (g_hb) plat::logf(plat::LOG_INFO, "ham: replaced the previous eye's entity %s", name);
    }
    if (!g_hb) {
        plat::logf(plat::LOG_WARN, "ham_attach_self: %s (is ham running?)", strerror(errno));
        return;
    }
    if (ham_connect(0) == -1) {  // required before ham_condition()
        plat::logf(plat::LOG_WARN, "ham_connect: %s", strerror(errno));
        return;
    }
    ham_condition_t* c = ham_condition(g_hb, CONDHBEATMISSEDHIGH, "hung", 0);
    // A hung eye is killed with SIGKILL straight from HAM (no helper program,
    // no path to get wrong). SLM sees the death and starts a fresh eye
    // (repair restart in slm.~70.custom.bedwatch); meanwhile the aggregator's
    // deadline has already called MONITOR SILENT for the bed.
    ham_action_t* a = c ? ham_action_notify_signal(c, "kill", 0, getpid(), SIGKILL, 0, 0, 0) : nullptr;
    if (!a) plat::logf(plat::LOG_WARN, "ham heartbeat condition: %s", strerror(errno));
    if (a) ham_action_handle_free(a);
    if (c) ham_condition_handle_free(c);
    ham_disconnect(0);
}

void heartbeat() {
    if (g_hb) ham_heartbeat();
}

}  // namespace bw::eyeos
