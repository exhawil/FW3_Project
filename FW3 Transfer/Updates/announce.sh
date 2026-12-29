#!/bin/bash
set -euo pipefail
cd /opt/fw3-updates
digest=$(sha256sum "${1:-public/catalog.p7m}" | cut -d' ' -f1)
if [[ $# -gt 0 ]]; then digest=$(echo "pilot $digest" | sha256sum | cut -d' ' -f1); fi
message="FW3UP1 $(date +%s) $digest"
{
    printf '%s' "$message"
    printf '%s' "$message" | openssl dgst -sha256 -sign keys/release.key
} | ./announce
echo "Announced catalog $digest"
