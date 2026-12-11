// devctl() commands for /dev/nursecall/ctl. Class _DCMD_MISC; the command
// field of a devctl code is 8 bits, so our numbers are 0x41..0x43.
#pragma once

#include <devctl.h>

#include "protocol.hpp"

union nc_devctl_u {
    bw::NcSet set;      // in:  which bed, which call
    bw::NcState state;  // out: every contact after the change
};

#define DCMD_NC_SET  __DIOTF(_DCMD_MISC, bw::kNcCmdSet, union nc_devctl_u)
#define DCMD_NC_KICK __DION(_DCMD_MISC, bw::kNcCmdKick)
#define DCMD_NC_GET  __DIOF(_DCMD_MISC, bw::kNcCmdGet, bw::NcState)
