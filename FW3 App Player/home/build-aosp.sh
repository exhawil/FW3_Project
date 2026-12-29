#!/bin/bash
set -euo pipefail
home_src="$(cd "$(dirname "$0")" && pwd)"
aosp="${FW3_AOSP_SOURCE:-$HOME/android}"
keystore="${1:?Home keystore path required}"
output="${2:?Output APK path required}"
read -r password
export FW3_HOME_KEY="${password%$'\r'}"
unset password
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
host="$aosp/out/host/linux-x86"
java="$aosp/prebuilts/jdk/jdk21/linux-x86/bin"
toolchain="$aosp/prebuilts/clang/host/linux-x86/clang-r530567b"
cxx="$toolchain/android_libc++/ndk/x86_64"
crt="$aosp/out/soong/.intermediates/bionic/libc"
jar="$aosp/prebuilts/sdk/35/public/android.jar"
mkdir -p "$work/lib/x86_64" "$work/java" "$work/sign"
"$toolchain/bin/clang++" --target=x86_64-linux-android35 \
    --sysroot="$aosp/out/soong/ndk/sysroot" -isystem "$cxx/include/c++/v1" -isystem "$toolchain/include/c++/v1" \
    -std=c++20 -Os -fPIC -shared -fno-exceptions -fno-rtti -nostdlib++ -nostartfiles \
    -Wl,-s,-z,max-page-size=16384,--exclude-libs,ALL,--no-undefined \
    "$crt/crtbegin_so/android_x86_64_apex35/crtbegin_so.o" "$home_src/home.cpp" \
    "$cxx/lib/libc++_static.a" "$cxx/lib/libc++abi.a" -landroid \
    "$crt/crtend_so/android_x86_64_apex35/crtend_so.o" -o "$work/lib/x86_64/libhome.so"
"$host/bin/aapt2" compile --dir "$home_src/res" -o "$work/res.zip"
"$host/bin/aapt2" link --java "$work/java" -I "$jar" --manifest "$home_src/AndroidManifest.xml" \
    -o "$work/base.apk" "$work/res.zip"
"$java/javac" -encoding UTF-8 --release 8 -classpath "$jar" -d "$work/java" \
    "$home_src/"*.java "$work/java/com/fw3/home/R.java"
PATH="$java:$PATH" "$host/bin/d8" --lib "$jar" --min-api 35 \
    --output "$work" "$work/java/com/fw3/home/"*.class
(cd "$work" && zip -q base.apk lib/x86_64/libhome.so classes.dex)
"$host/bin/zipalign" -f 4 "$work/base.apk" "$work/aligned.apk"

source="$aosp/tools/apksig/src"
mapfile -t signing_sources < <(find "$source/main/java" "$source/apksigner/java" -name '*.java' \
    ! -path '*/kms/aws/*' ! -path '*/kms/gcp/*')
"$java/javac" --release 8 -classpath "$host/framework/signapk.jar" -d "$work/sign" "${signing_sources[@]}"
signer=("$java/java" -Djava.library.path="$host/lib64"
    -cp "$work/sign:$source/apksigner/java:$host/framework/signapk.jar" com.android.apksigner.ApkSignerTool)
"${signer[@]}" sign --ks "$keystore" --ks-key-alias home --ks-pass env:FW3_HOME_KEY \
    --v4-signing-enabled false --out "$output" "$work/aligned.apk"
"${signer[@]}" verify "$output"
