#!/bin/sh
# Installed at /customer/app, the UI override supported by S99start_app.
root=/customer/g11-groundstation
if [ -e "$root/use-factory-ui" ] || [ ! -x "$root/app" ] || [ ! -r "$root/run.sh" ]; then
    exec /bin/app "$@"
fi

boot_dir=$(mktemp -d /tmp/g11-start.XXXXXX) || exec /bin/app "$@"
export GCS_AUTOSTART=1
export GCS_BOOT_READY_FILE="$boot_dir/ready"
app_pid=$$
# The intermediate shell exits before exec, so init reaps the monitor.
(
    (
        trap '' HUP
        elapsed=0
        while [ "$elapsed" -lt 35 ] && [ ! -f "$GCS_BOOT_READY_FILE" ]; do
            kill -0 "$app_pid" 2>/dev/null || break
            sleep 1
            elapsed=$((elapsed + 1))
        done
        if [ -f "$GCS_BOOT_READY_FILE" ]; then
            echo "Ground station UI ready (PID $app_pid)"
        elif [ "$(readlink "/proc/$app_pid/exe")" = "$root/app" ]; then
            echo "Ground station UI timed out. Returning control to the factory watchdog."
            kill -TERM "$app_pid"
            sleep 2
            if [ "$(readlink "/proc/$app_pid/exe")" = "$root/app" ]; then
                kill -KILL "$app_pid"
            fi
        else
            echo "Ground station exited before reporting readiness."
        fi
        rm -f "$GCS_BOOT_READY_FILE"
        rmdir "$boot_dir"
    ) </dev/null >/tmp/g11-groundstation-boot.log 2>&1 &
)

exec /bin/sh "$root/run.sh" --offline
