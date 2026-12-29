#!/bin/bash
set -euo pipefail
source_dir="$(cd "$(dirname "$0")" && pwd)"
aosp="${FW3_AOSP_SOURCE:-$HOME/android}"
host="$aosp/out/host/linux-x86"
keys="$aosp/build/make/target/product/security"
work="$(mktemp -d)"
trap 'rm -f "$work/resources.zip" "$work/unsigned.apk"; rmdir "$work"' EXIT
output="${1:?Output APK path required}"

"$host/bin/aapt2" compile --dir "$source_dir/res" -o "$work/resources.zip"
"$host/bin/aapt2" link --manifest "$source_dir/AndroidManifest.xml" \
    -I "$aosp/out/target/product/emu64x/system/framework/framework-res.apk" \
    --auto-add-overlay --no-resource-deduping --no-resource-removal \
    -R "$work/resources.zip" -o "$work/unsigned.apk"
"${JAVA_HOME:-$aosp/prebuilts/jdk/jdk21/linux-x86}/bin/java" -Djava.library.path="$host/lib64" \
    -jar "$host/framework/signapk.jar" "$keys/platform.x509.pem" "$keys/platform.pk8" \
    "$work/unsigned.apk" "$output"
