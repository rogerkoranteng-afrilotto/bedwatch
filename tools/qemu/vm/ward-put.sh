#!/bin/bash
# ward-put.sh <local files...> -> the login's home   (BW_VM_PORT, BW_VM_KEY; see ward-env.sh)
. "$(dirname "$0")/ward-env.sh"
exec scp -q -i "$BW_VM_KEY" -P "$BW_VM_PORT" "${BW_SSH_OPTS[@]}" "$@" qnxuser@127.0.0.1:
