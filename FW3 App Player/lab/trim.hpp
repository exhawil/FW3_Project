#pragma once
// Only on the dedicated FW3 AOSP device. Keep the Android permission, network,
// file picker, input method and credential providers available for APKs.
void configureLab(bool restore){
    if(!lab||!owned()||!booted())fail("FW3Lab 기기를 먼저 시작하세요.");
    auto identity=device(L"shell getprop ro.build.flavor");
    if(identity.code||!identity.text.starts_with("sdk_phone64_x86_64-"))
        fail("FW3Lab AOSP 이미지가 아닙니다.");
    constexpr auto packages=
        L"com.android.DeviceAsWebcam com.android.apps.tag com.android.bips "
        L"com.android.bluetoothmidiservice com.android.calendar com.android.calllogbackup "
        L"com.android.camera2 com.android.contacts com.android.deskclock com.android.dialer "
        L"com.android.dreams.basic com.android.dreams.phototable com.android.egg "
        L"com.android.emulator.multidisplay com.android.gallery3d "
        L"com.android.imsserviceentitlement com.android.localtransport "
        L"com.android.messaging com.android.music com.android.musicfx "
        L"com.android.printservice.recommendation com.android.printspooler "
        L"com.android.quicksearchbox com.android.sharedstoragebackup com.android.stk "
        L"com.android.traceur com.android.wallpaper.livepicker com.android.wallpaperbackup "
        L"com.android.health.connect.backuprestore com.android.healthconnect.controller "
        L"com.android.ondevicepersonalization.services com.android.federatedcompute.services "
        L"com.android.adservices.api com.android.ons com.android.simappdialog "
        L"org.chromium.webview_shell";
    // Use fixed names and numeric values only. Store original state in the
    // AVD, so a freshly created device never inherits a previous backup.
    const S dir=L"/data/local/tmp/fw3-lab-before";
    S cmd=L"shell \"set -e; mkdir -p "+dir+L"; cd "+dir+L"; ";
    if(!restore)cmd+=L"pm list packages -e -s --user 0 > enabled; ";
    cmd+=S(L"for p in ")+packages+L"; do ";
    if(!restore)cmd+=
        L"if grep -Fxq package:$p enabled; then "
        L"if ! test -f $p; then dumpsys package $p | sed -n 's/.*User 0: .* enabled=\\([01]\\) .*/\\1/p' | head -1 > $p; fi; "
        L"if grep -q '^[01]$' $p; then pm disable-user --user 0 $p || echo skipped:$p; else echo unknown:$p; fi; fi; ";
    else cmd+=
        L"if test -f $p; then if grep -qx 1 $p; then pm enable --user 0 $p; else pm default-state --user 0 $p; fi; rm -f $p; fi; ";
    cmd+=L"done; ";
    auto setting=[&](S ns,S key,S off=L"0"){
        S file=ns+L"_"+key;
        if(restore){
            cmd+=L"if test -f "+file+L"; then v=$(cat "+file+L"); case $v in null) settings delete "+ns+L" "+key+
                 L";; 0|1|2|3) settings put "+ns+L" "+key+L" $v;; *) exit 1;; esac; rm -f "+file+L"; fi; ";
        }else{
            cmd+=L"test -f "+file+L" || settings get "+ns+L" "+key+L" > "+file+L"; settings put "+ns+L" "+key+L" "+off+L"; ";
        }
    };
    for(auto key:{L"ble_scan_always_enabled",L"wifi_scan_always_enabled",L"mobile_data_always_on",L"heads_up_notifications_enabled"})
        setting(L"global",key);
    for(auto key:{L"screensaver_enabled",L"notification_badging",L"doze_enabled",L"doze_always_on"})
        setting(L"secure",key);
    if(!restore)cmd+=
        L"if test $(settings get global bluetooth_on) = 1; then touch bt; cmd bluetooth_manager disable; fi; "
        L"if test $(cmd location is-location-enabled) = true; then touch location; cmd location set-location-enabled false; fi; "
        L"if dumpsys connectivity | grep 'WIFI CONNECTED' >/dev/null && test $(settings get global mobile_data) = 1; then touch cellular; svc data disable; fi; ";
    else cmd+=
        L"if test -f bt; then cmd bluetooth_manager enable; rm -f bt; fi; "
        L"if test -f location; then cmd location set-location-enabled true; rm -f location; fi; "
        L"if test -f cellular; then svc data enable; rm -f cellular; fi; ";
    check(device(cmd+L"echo ok\"",120000));
}
