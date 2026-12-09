#pragma once

#include <string_view>

namespace nexus {
// Fixed read-only probe run by Termux through the existing pinned SSH connection.
inline constexpr std::string_view systemStatusScript=R"sh(
export LC_ALL=C
printf 'nexus-system=1\n'

pid=$(sv status "$PREFIX/var/service/nexus-server" 2>/dev/null |
      sed -n 's/^run: [^:]*: (pid \([0-9][0-9]*\)).*/\1/p')
if [ -n "$pid" ] && [ -r "/proc/$pid/stat" ]; then
    printf 'pid=%s\n' "$pid"
else
    pid=
fi

device_cpu() {
    awk '/^cpu / {
        for (i=2; i<=9; i++) total+=$i
        printf "%.0f %.0f", total-$5-$6, total
        exit
    }' /proc/stat 2>/dev/null
}
process_cpu() {
    if [ -n "$pid" ]; then
        awk 'NF>=3 {sum+=$1} END {if(NR) printf "%.0f", sum}' /proc/"$pid"/task/*/schedstat 2>/dev/null
    fi
}
process_start() {
    if [ -n "$pid" ]; then
        awk '{sub(/^.*\) /,""); print $20}' "/proc/$pid/stat" 2>/dev/null
    fi
}
sample_cpu() {
device_before=$(device_cpu)
start_id=$(process_start)
start=$(date +%s%N)
process_before=$(process_cpu)
sleep 0.4
process_after=$(process_cpu)
finish=$(date +%s%N)
device_after=$(device_cpu)
if [ -n "$device_before" ] && [ -n "$device_after" ]; then
    printf '%s\n%s\n' "$device_before" "$device_after" |
        awk 'NR==1 {busy=$1; total=$2} NR==2 && $1>=busy && $2>total {
            printf "device_cpu=%.1f\n", 100*($1-busy)/($2-total)
        }'
fi
if [ -n "$start_id" ] && [ "$start_id" = "$(process_start)" ] &&
   [ -n "$process_before" ] && [ -n "$process_after" ]; then
    awk -v before="$process_before" -v after="$process_after" -v a="$start" -v b="$finish" \
        'BEGIN {if(b>a && after>=before) printf "process_cpu=%.1f\n",100*(after-before)/(b-a)}'
fi
}
sample_cpu &
sample_pid=$!

if [ -n "$pid" ]; then
    awk '/^VmRSS:/ {print "process_rss_kib=" $2} /^VmHWM:/ {print "process_peak_kib=" $2}
         /^Threads:/ {print "process_threads=" $2}' "/proc/$pid/status" 2>/dev/null
fi

printf 'cpu_count=%s\n' "$(getconf _NPROCESSORS_ONLN 2>/dev/null || nproc 2>/dev/null)"
printf 'silicon=%s\n' "$(getprop ro.soc.model)"
printf 'device=%s\n' "$(getprop ro.product.marketname)"
printf 'android=%s\n' "$(getprop ro.build.version.release)"
printf 'kernel=%s\n' "$(uname -r)"
printf 'gpu_driver=%s\n' "$(getprop ro.hardware.vulkan)"

boot=$(uptime -s 2>/dev/null)
if [ -n "$boot" ]; then
    boot_epoch=$(date -d "$boot" +%s 2>/dev/null)
    now=$(date +%s)
    if [ -n "$boot_epoch" ] && [ "$now" -ge "$boot_epoch" ]; then
        printf 'uptime_seconds=%s\n' "$((now-boot_epoch))"
    fi
fi
uptime 2>/dev/null | awk -F 'load average: ' 'NF==2 {print "load_average=" $2}'
awk '/^MemTotal:/ {print "memory_total_kib=" $2} /^MemAvailable:/ {print "memory_available_kib=" $2}
     /^SwapTotal:/ {print "swap_total_kib=" $2} /^SwapFree:/ {print "swap_free_kib=" $2}' /proc/meminfo 2>/dev/null
df -Pk "$HOME/nexus-server/data" 2>/dev/null | awk 'NR==2 && NF>=6 {
    print "disk_device=" $1 "\ndisk_total_kib=" $2 "\ndisk_used_kib=" $3 "\ndisk_available_kib=" $4
}'
df -Pi "$HOME/nexus-server/data" 2>/dev/null | awk 'NR==2 && $2 ~ /^[0-9]+$/ && $2>0 {
    print "inode_total=" $2 "\ninode_used=" $3
}'

if [ -r /sys/class/kgsl/kgsl-3d0/gpu_model ]; then
    printf 'gpu_model=%s\n' "$(cat /sys/class/kgsl/kgsl-3d0/gpu_model)"
fi
if [ -r /sys/class/kgsl/kgsl-3d0/gpubusy ]; then
    awk 'NF>=2 && $2>0 {printf "gpu_busy=%.1f\n",100*$1/$2}' /sys/class/kgsl/kgsl-3d0/gpubusy
fi
for zone in /sys/class/thermal/thermal_zone*; do
    if [ -r "$zone/type" ] && [ -r "$zone/temp" ]; then
        awk -v name="$(cat "$zone/type")" '$1 ~ /^-?[0-9]+$/ && $1>=-40000 && $1<=150000 {
            printf "temperature_%s=%.1f\n",name,$1/1000
        }' "$zone/temp" 2>/dev/null
    fi
done
wait "$sample_pid"
exit 0
)sh";
}
