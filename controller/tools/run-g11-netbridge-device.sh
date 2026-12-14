#!/bin/sh
# Run from the transfer folder on the G11 or an NFS mount.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$root"
case "$(uname -m)" in
    armv7l|armv7*|armhf) ;;
    *) echo 'This build requires a G11 ARMv7 hard-float device.' >&2; exit 1 ;;
esac

export GCS_CLOUD_PATH="${GCS_CLOUD_PATH:-$root/maps/cloud.gcp}"
export LD_LIBRARY_PATH="$root/netbridge${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
if [ -z "${GCS_STICK_LAYOUT:-}" ] && [ -r "$root/stick-map.conf" ]; then
    IFS= read -r GCS_STICK_LAYOUT < "$root/stick-map.conf"
    export GCS_STICK_LAYOUT
fi
if [ "${1:-}" = "--offline" ]; then
    unset GCS_NETBRIDGE_LIBRARY GCS_NETBRIDGE_CONFIG
elif [ "$#" -eq 1 ] && [ -r "$1" ]; then
    case "$1" in /*) ;; *) echo 'Use an absolute path to transport.json.' >&2; exit 2 ;; esac
    export GCS_NETBRIDGE_LIBRARY="$root/netbridge/libgcs_netbridge.so"
    export GCS_NETBRIDGE_CONFIG="$1"
    test -r "$GCS_NETBRIDGE_LIBRARY"
else
    echo 'Usage: sh run.sh --offline | /path/to/ground-reader/transport.json' >&2
    exit 2
fi

# Leave original startup scripts, settings and flash unchanged during the trial.
exec "$root/app"
