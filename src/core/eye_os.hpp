// What the eye asks of the operating system beyond messaging. Two
// implementations: src/qnx/eye_os_qnx.cpp and src/host/eye_os_host.cpp.
#pragma once

#include <cstdint>
#include <string>

namespace bw::eyeos {

// Called once models, config and the camera are open. After this the process
// cannot create, write, truncate or remove any file:
//   QNX:  secpol_transition_type() into the derived type bw_eye_sealed_t, which
//         the policy (system/secpol/bedwatch.secpol) gives no connection to any
//         filesystem, plus procmgr_ability() locking out spawn/fork.
//   host: a Landlock ruleset that handles every write-type right and allows none.
bool seal_storage(std::string& err);

// Liveness for the supervisor. QNX: ham_attach_self() + ham_heartbeat(), so a
// hung (not dead) eye is caught by HAM's CONDHBEATMISSEDHIGH. Host: no-op.
void heartbeat_attach(int bed, uint32_t period_ms);
void heartbeat();

}  // namespace bw::eyeos
