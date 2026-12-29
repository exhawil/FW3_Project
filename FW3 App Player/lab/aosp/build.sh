#!/bin/bash
# Android 15 QPR2 emulator, on a dedicated case-sensitive Linux volume.
set -eo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
export PATH=/usr/local/bin:/usr/bin:/bin
export LANG=C.UTF-8 LC_ALL=C.UTF-8
export GOMAXPROCS=4 GOMEMLIMIT=8GiB
export BUILD_USERNAME=fw3 BUILD_HOSTNAME=fw3-aosp
cd "$HOME/android"
exec 8>"$HOME/build.lock"
flock -n 8 || exit 1
mkdir -p "$HOME/logs"
if [[ ! -f "$HOME/synced" ]]; then
    echo 'Waiting for source sync'
    flock "$HOME/sync.lock" true
    test -f "$HOME/synced" || { echo 'Sync did not finish'; exit 1; }
fi
echo "Applying FW3 mouse changes $(date -Is)"
if git -C frameworks/base apply --check "$here/mouse.patch" 2>/dev/null; then
    git -C frameworks/base apply "$here/mouse.patch"
else
    git -C frameworks/base apply --reverse --check "$here/mouse.patch"
fi
git -C frameworks/base diff --check
product=sdk_phone64_x86_64
if [[ ${1:-} == --slim || ${1:-} == --slim-minigbm ]]; then
    apk="${FW3_HOME_APK:-$here/../../../FW3HomeLauncher-Android.apk}"
    home=device/generic/goldfish/fw3-home
    test -s "$apk" && test ! -e "$home" || { echo 'Check FW3_HOME_APK and fw3-home'; exit 1; }
    mkdir "$home"
    cleanup_home(){ rm -f "$home/FW3Home.apk" "$home/libhome.so"; rmdir "$home"; }
    trap cleanup_home EXIT
    cp "$apk" "$home/FW3Home.apk"
    unzip -p "$apk" lib/x86_64/libhome.so > "$home/libhome.so"
    git -C build/make apply --check "$here/slim-make.patch"
    git -C device/generic/goldfish apply --check "$here/slim-device.patch"
    git -C build/make apply "$here/slim-make.patch"
    trap 'cleanup_home; git -C build/make apply -R "$here/slim-make.patch"' EXIT
    git -C device/generic/goldfish apply "$here/slim-device.patch"
    trap 'cleanup_home; git -C device/generic/goldfish apply -R "$here/slim-device.patch"; git -C build/make apply -R "$here/slim-make.patch"' EXIT
    suffix=-slim
    if [[ $1 == --slim-minigbm ]]; then
        product=sdk_phone64_x86_64_minigbm
        suffix=-slim-minigbm
        git -C build/make apply --check "$here/fw3-boot-make.patch"
        git -C device/generic/goldfish apply --check "$here/fw3-boot-device.patch"
        git -C packages/modules/Uwb apply --check "$here/fw3-boot-uwb.patch"
        git -C frameworks/native apply --check "$here/screen-capture-lifetime.patch"
        boot_patches=()
        restore_boot_patches(){
            local i repo patch
            for ((i=${#boot_patches[@]}-1;i>=0;i--)); do
                IFS=: read -r repo patch <<< "${boot_patches[$i]}"
                git -C "$repo" apply -R "$here/$patch"
            done
        }
        trap 'restore_boot_patches; cleanup_home; git -C device/generic/goldfish apply -R "$here/slim-device.patch"; git -C build/make apply -R "$here/slim-make.patch"' EXIT
        for spec in build/make:fw3-boot-make.patch device/generic/goldfish:fw3-boot-device.patch packages/modules/Uwb:fw3-boot-uwb.patch frameworks/native:screen-capture-lifetime.patch; do
            IFS=: read -r repo patch <<< "$spec"
            git -C "$repo" apply "$here/$patch"
            boot_patches+=("$spec")
        done
    fi
else
    suffix=
fi
# Limit the environment imported from Windows and use the checked-in JDK.
unset JAVA_HOME ANDROID_HOME ANDROID_SDK_ROOT ANDROID_BUILD_TOP OUT_DIR
set +e +o pipefail
source build/envsetup.sh || exit 1
lunch "$product-aosp_current-userdebug" || exit 1
set -eo pipefail
test "$TARGET_PRODUCT" = "$product"
test "$(get_build_var PLATFORM_SDK_VERSION)" = 35
if [[ ${1:-} == --slim-minigbm ]]; then
    # The variants share PRODUCT_OUT. Clear staging so packages removed
    # from the new manifest cannot survive from an earlier image build.
    m installclean
fi
echo "Building emu_img_zip $(date -Is)"
for jobs in 6 3 1; do
    log="$HOME/logs/build${suffix}-$jobs.log"
    if [[ -f "$log" ]]; then mv "$log" "$log.$(date +%s)"; fi
    if m -j"$jobs" emu_img_zip >"$log" 2>&1; then break; fi
    tail -40 "$log"
    if [[ $jobs == 1 ]] || ! grep -iEq 'killed|out of memory|cannot allocate memory' "$log"; then exit 1; fi
    export GOMAXPROCS=2 GOMEMLIMIT=6GiB
done
image="$ANDROID_PRODUCT_OUT/sdk-repo-linux-system-images.zip"
if [[ -n "$suffix" ]]; then
    # mk_combined_img can retain the previous disk length on incremental builds.
    tools="$ANDROID_BUILD_TOP/out/host/linux-x86/bin"
    temp=$(mktemp -d "$ANDROID_PRODUCT_OUT/fw3-repack.XXXXXX")
    SGDISK="$tools/sgdisk" SIMG2IMG="$tools/simg2img" "$tools/mk_combined_img" \
        -i "$ANDROID_PRODUCT_OUT/system-qemu-config.txt" -o "$temp/system.img"
    mv "$temp/system.img" "$ANDROID_PRODUCT_OUT/emulator/x86_64/system.img"
    "$tools/soong_zip" -o "$temp/image.zip" -C "$ANDROID_PRODUCT_OUT/emulator" -D "$ANDROID_PRODUCT_OUT/emulator/x86_64"
    mv "$temp/image.zip" "$image"
    rmdir "$temp"
fi
unzip -tq "$image"
for f in system.img vendor.img ramdisk.img kernel-ranchu source.properties; do
    unzip -Z1 "$image" | grep -Fx "x86_64/$f"
done
output="${FW3_AOSP_OUTPUT:-$here}"
mkdir -p "$output"
cp "$image" "$output/FW3-AOSP-15${suffix}.zip.part"
mv "$output/FW3-AOSP-15${suffix}.zip.part" "$output/FW3-AOSP-15${suffix}.zip"
(cd "$output" && sha256sum "FW3-AOSP-15${suffix}.zip" >"FW3-AOSP-15${suffix}.sha256")
echo "Image ready $(date -Is)"
