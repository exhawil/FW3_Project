# FW3 App Player AOSP 콜드 부팅 시퀀스

2026년 12월 27일 **콜드 부팅 1회**. 현재 사용 중인 기기는 켜 둔 채 동일한 FW3 이미지 fw3-03E1CF47B235로 별도 계측 기기를 시작했다. Android 15 BP1A.250505.005.D1, x86_64 4 vCPU, RAM 4 GiB, 3840×2160, Emulator 37.3.10, WHPX, RTX 5070 Ti, minigbm 및 Skia Vulkan 조합이다. 새 사용자 데이터, Quick Boot 비활성, 커널 로그 출력, Qt 창 숨김 조건이었다.

**Windows 실행 요청부터 Android 부팅 완료 확인까지 24.371초, FW3 홈 포커스 확인까지 25.628초**였다. 아래 수치에는 신규 사용자 데이터의 준비와 계측 비용이 포함될 수 있다.

- **호스트 시각**은 Windows에서 에뮬레이터 실행을 요청한 시점부터의 시간이다. 출력 버퍼와 ADB 확인 주기로 인해 로그가 찍힌 시각과 받은 시각에 차이가 있다.
- **게스트 시각**은 커널 로그와 Android 로그의 단조 시각이다. 호스트 표와 직접 빼지 않는다.
- **개별 소요 시간**은 로그에 표시된 값 또는 같은 게스트 시계로 기록된 시작과 완료의 차이다. PID 생성과 서비스 기능 준비를 구분했다. —는 완료 또는 소요 기록이 없는 항목이다.
- 여러 드라이버와 서비스가 병렬로 동작한다. 개별 소요 시간을 전체 부팅 시간으로 합산하지 않는다.
- 게스트 로그는 홈 포커스를 확인하고 약 2.5초 뒤까지 수집했다. 이 이후에 필요할 때만 시작되는 드라이버나 서비스는 표에 포함되지 않는다.

## 1. Windows와 QEMU 단계

| 호스트 관측 시각 | 단계 | 내용 |
|---|---|---|
| 0.000초 | 실행 요청 | 계측기가 Windows Android Emulator 실행 요청 |
| 0.005초 | 프로세스 생성 반환 | Windows가 런처 프로세스 핸들을 반환 |
| 0.038초 | 이미지 경로 찾음 | FW3 시스템 이미지 경로 확인 |
| 3.568초 | 가상 그래픽 구성 | 호스트 Vulkan 및 GLES 경로, minigbm 사용 |
| 3.821초 | Vulkan GPU 선택 | RTX 5070 Ti 및 OpaqueWin32 외부 메모리 경로 |
| 3.833초 | WHPX 감지 로그 | Windows 하이퍼바이저 기반 가상 CPU 경로 |
| 5.697초 | 첫 커널 로그 수신 | Linux 6.6.57의 버전 메시지, 게스트 시계 0.000초 |
| 16.817초 | ADB 셸 응답 관측 | 이 응답의 게스트 /proc/uptime은 10.34초 |
| 24.371초 | 부팅 완료 확인 | ADB가 sys.boot_completed=1 반환 |
| 24.497초 | 에뮬레이터 완료 로그 수신 | 에뮬레이터 자체 집계 24.410초. 함께 수신된 그래픽 로그의 개별 시각은 확정할 수 없음 |
| 25.628초 | FW3 홈 포커스 확인 | WindowManager가 FW3 NativeActivity에 포커스 보고 |

## 2. 게스트 Android 주요 시퀀스

| 게스트 시각 | 단계 | 소요 시간 또는 관측 |
|---|---|---|
| 0.000–0.884초 | Linux 커널 → /init | CPU·메모리·ACPI·PCI 초기화와 내장 드라이버 등록 포함 |
| 0.886–1.142초 | ramdisk 드라이버 로드 | 모듈 8개, init 집계 255ms |
| 1.154–1.163초 | 메타데이터·동적 파티션 | /metadata 마운트와 system·system_dlkm·system_ext·product·vendor 매핑 생성 |
| 3.210–3.246초 | 시스템 파티션 검증 매핑과 마운트 | dm-verity 테이블 기록. /system·/vendor·/product·/system_ext는 ext4, /system_dlkm은 EROFS |
| 3.319–3.369초 | SELinux → 2단계 init | 정책 열기부터 2단계 init 시작까지 약 50ms |
| 3.547–3.741초 | APEX 부트스트랩 | APEX 4개 활성화, init 대기 190ms |
| 4.172–6.620초 | late-fs와 /data 마운트 | mount_all --late 2,448ms. 벤더 모듈 로더와 시간 일부가 겹침 |
| 6.627–6.659초 | 체크포인트·파일 기반 암호화 초기화 | prepareCheckpoint 4ms, enablefilecrypto 19ms |
| 6.728–8.924초 | APEX 본 활성화 | APEX 44개 활성화, apexd.status 대기 2,092ms |
| 8.925–9.337초 | APEX 설정·ART 준비 | perform_apex_config 64ms, odsign 키 대기 206ms, 클래스패스 준비와 APEX 준비 신호 |
| 9.416–9.610초 | bpfloader | eBPF 로드 대기 192ms |
| 9.636초 | Zygote 서비스 시작 | PID 410 생성 |
| 9.672–9.721초 | 그래픽·입출력 HAL 시작 | 그래픽 할당기, 오디오, 센서, Wi‑Fi, hwcomposer 등. 개별 서비스는 아래 표 참조 |
| 10.535초 | Zygote 부팅 이벤트 | boot_progress_start |
| 11.200–11.751초 | Zygote 프리로드 | 클래스와 리소스 551ms |
| 12.145초 | SystemServer 진입 | boot_progress_system_run |
| 12.438–12.831초 | DisplayManager 시작 | 393ms |
| 12.840–13.509초 | PackageManager 시작 | 669ms. 시스템 패키지 스캔은 12.857–13.434초 |
| 13.802–13.859초 | 입력 서비스와 WindowManager | InputManagerService 8ms, WindowManagerService 시작 13ms, InputManager 시작 호출 0ms |
| 13.526–13.651초 | OverlayManager 시작 | 125ms |
| 13.946–15.305초 | 필요 패키지 갱신 | UpdatePackagesIfNeeded 1,359ms |
| 15.869초 | ActivityManager 준비 | boot_progress_ams_ready |
| 16.447초 | SystemUI 시작 요청 | 호출 소요 1ms. 첫 화면 그리기와 구분 |
| 17.272–17.763초 | 화면 활성화 | WMS 화면 활성화 이벤트에서 SurfaceFlinger와 WMS의 부팅 애니메이션 종료 신호까지 491ms. 표시 자체는 QEMU 옵션으로 비활성화 |
| 17.815초 | 부팅 완료 속성의 init 트리거 | sys.boot_completed=1에 등록된 init 작업 실행 시작 |
| 19.316초 | FW3 홈 첫 화면 | ActivityTaskManager Displayed. 홈 실행 요청에서 첫 표시까지 1,163ms |

### 시간이 큰 구간

late-fs 2.448초, 주 APEX 활성화 대기 2.092초, 패키지 갱신 1.359초가 눈에 띈다. 이는 신규 데이터로 계측한 한 번의 기록이다. 벤더 모듈 로더도 종료 로그에 2.830초로 찍혔지만, 개별 모듈 로드와 종료 보고가 다른 시점에 있고 /data 마운트와 병렬이므로 그 값을 부팅 지연으로 그대로 더할 수 없다.

논리 파티션 매핑 생성과 dm-verity 테이블 기록 사이에도 약 2.05초 간격이 있다. 현재 로그로는 그 구간의 시간을 한 구성 요소에 배정할 수 없다.

## 3. FW3 Windows 앱이 이어서 하는 작업

이 구간은 구현 코드를 확인했다. 이번 계측은 Qt 창을 숨긴 QEMU를 대상으로 했으므로 Windows 창 표시와 실제 FW3 직접 입력 준비 시각은 측정하지 않았다.

1. 기기와 포트 소유권을 확인하고 모니터 해상도와 저장된 AVD 설정을 반영한다. QEMU를 시작한다.
2. ADB 연결 이후에도 부팅 완료 속성과 AVD 이름을 확인한다. 일반 콜드 시작에서는 WindowManager 포커스, 입력 포커스, SurfaceFlinger 레이어를 점검한다.
3. 화면 키보드 설정을 적용한다. 입력 보조 JAR은 이미 있는 파일의 해시가 일치하면 다시 복사하지 않는다.
4. 홈 시작 경로는 HOME 입력과 Windows 바로가기 갱신을 요청한다. 전용 앱 창은 패키지의 시작 액티비티를 찾아 실행한다.
5. Windows 창에서 Qt 화면을 연결한 뒤 Android 화면 크기와 입력 보조 프로세스 준비를 확인한다. 이후 FW3 휠 전달을 시작하며, 직접 입력 연결은 별도로 준비된다.

관련 코드 [player.cpp](../../player.cpp), [window.cpp](../../window.cpp), [host.hpp](../../host.hpp), [wheel.hpp](../../wheel.hpp).

## 참고 자료

부팅 구조와 로그 해석은 [Android ramdisk와 init 단계](https://source.android.com/docs/core/architecture/partitions/ramdisk-partitions), [Android 부팅 최적화](https://source.android.com/docs/core/perf/boot-times), [Emulator 명령줄 옵션](https://developer.android.com/studio/run/emulator-commandline), [WHPX 가속](https://developer.android.com/studio/run/emulator-acceleration)을 참고했다.

아래 표는 이 한 번의 실측 로그에서 추출한 항목이다.



## 4. 개별 커널 모듈 로드 (53개)

| 모듈 | 장치 계층 | 시작(초) | 완료(초) | 소요(ms) |
| --- | --- | --- | --- | --- |
| `virtio_dma_buf.ko` | VirtIO 메모리·디스크·콘솔·PCI | 0.887 | 0.889 | 2.1 |
| `virtio-rng.ko` | VirtIO 메모리·디스크·콘솔·PCI | 0.889 | 0.890 | 1.1 |
| `virtio_blk.ko` | VirtIO 메모리·디스크·콘솔·PCI | 0.891 | 0.892 | 1.2 |
| `virtio_console.ko` | VirtIO 메모리·디스크·콘솔·PCI | 0.893 | 0.894 | 1.3 |
| `virtio_pci_modern_dev.ko` | VirtIO 메모리·디스크·콘솔·PCI | 0.895 | 0.896 | 1.3 |
| `virtio_pci_legacy_dev.ko` | VirtIO 메모리·디스크·콘솔·PCI | 0.897 | 0.899 | 1.5 |
| `virtio_pci.ko` | VirtIO 메모리·디스크·콘솔·PCI | 0.900 | 1.134 | 234.9 |
| `vmw_vsock_virtio_transport.ko` | VirtIO 메모리·디스크·콘솔·PCI | 1.135 | 1.141 | 5.8 |
| `rfkill.ko` | 무선 LAN | 3.801 | 3.804 | 2.7 |
| `bluetooth.ko` | Bluetooth | 3.805 | 3.827 | 22.6 |
| `btintel.ko` | Bluetooth | 3.828 | 3.832 | 4.1 |
| `btrtl.ko` | Bluetooth | 3.833 | 3.835 | 1.9 |
| `btbcm.ko` | Bluetooth | 3.836 | 3.839 | 2.7 |
| `btusb.ko` | Bluetooth | 3.840 | 3.843 | 3.5 |
| `cfg80211.ko` | 무선 LAN | 3.844 | 3.942 | 97.9 |
| `dummy-cpufreq.ko` | CPU 주파수 인터페이스 | 3.943 | 3.953 | 10.2 |
| `dummy_hcd.ko` | USB 가상화 | 3.953 | 3.967 | 13.3 |
| `failover.ko` | 가상 네트워크 | 3.971 | 3.980 | 8.6 |
| `goldfish_address_space.ko` | 공유 메모리·GPU | 3.982 | 3.994 | 12.0 |
| `goldfish_battery.ko` | 가상 배터리 | 3.996 | 3.999 | 3.0 |
| `goldfish_pipe.ko` | 게스트 통신 | 4.000 | 4.004 | 4.0 |
| `goldfish_sync.ko` | 공유 메모리·GPU | 4.007 | 4.011 | 4.4 |
| `can-dev.ko` | CAN 버스 | 4.013 | 4.018 | 5.7 |
| `gs_usb.ko` | CAN 버스 | 4.019 | 4.022 | 2.4 |
| `hci_vhci.ko` | Bluetooth | 4.024 | 4.026 | 1.8 |
| `libarc4.ko` | 무선 LAN | 4.027 | 4.028 | 1.5 |
| `mac80211.ko` | 무선 LAN | 4.029 | 4.116 | 87.0 |
| `mac80211_hwsim.ko` | 무선 LAN | 4.118 | 4.128 | 10.0 |
| `mt76.ko` | 무선 LAN | 4.131 | 4.148 | 17.0 |
| `mt76-usb.ko` | 무선 LAN | 4.149 | 4.156 | 7.2 |
| `mt76x02-lib.ko` | 무선 LAN | 4.158 | 4.167 | 9.1 |
| `mt76x0-common.ko` | 무선 LAN | 4.170 | 4.173 | 3.8 |
| `mt76x02-usb.ko` | 무선 LAN | 4.176 | 4.183 | 6.7 |
| `mt76x0u.ko` | 무선 LAN | 4.184 | 4.191 | 6.6 |
| `mt76x2-common.ko` | 무선 LAN | 4.194 | 4.200 | 6.2 |
| `mt76x2u.ko` | 무선 LAN | 4.204 | 4.211 | 7.1 |
| `nd_virtio.ko` | 가상 영구 메모리 | 4.211 | 4.215 | 3.6 |
| `net_failover.ko` | 가상 네트워크 | 4.216 | 4.218 | 2.1 |
| `pulse8-cec.ko` | HDMI CEC | 4.220 | 4.222 | 2.5 |
| `rtc-test.ko` | RTC 테스트 | 4.224 | 4.229 | 5.0 |
| `snd-aloop.ko` | 가상 오디오 | 4.231 | 4.236 | 5.2 |
| `system_heap.ko` | 공유 메모리·GPU | 4.237 | 4.240 | 3.3 |
| `test_meminit.ko` | 메모리 초기화 테스트 | 4.244 | 4.314 | 69.5 |
| `usbip-core.ko` | USB 가상화 | 4.316 | 4.321 | 4.4 |
| `v4l2loopback.ko` | 가상 미디어 | 4.322 | 4.327 | 5.2 |
| `vhci-hcd.ko` | USB 가상화 | 4.328 | 4.348 | 19.8 |
| `virt_wifi.ko` | 무선 LAN | 4.349 | 4.353 | 4.0 |
| `virtio-gpu.ko` | 공유 메모리·GPU | 4.355 | 4.369 | 14.8 |
| `virtio-media.ko` | 가상 미디어 | 4.370 | 4.373 | 2.5 |
| `virtio_input.ko` | 가상 입력 | 4.374 | 4.419 | 44.9 |
| `virtio_net.ko` | 가상 네트워크 | 4.420 | 4.425 | 5.2 |
| `virtio_pmem.ko` | 가상 영구 메모리 | 4.426 | 4.428 | 1.5 |
| `virtio_snd.ko` | 가상 오디오 | 4.429 | 4.432 | 3.5 |

zram.ko는 별도 modprobe 명령으로 실행됐으며 init의 대기 기록은 14ms다. 모듈 로드는 장치가 실제로 사용됐거나 제거해도 된다는 뜻이 아니다.


## 5. 내장 드라이버·장치 등록 (52건)

커널 로그에 찍힌 등록 또는 탐색 시각이다. 대응하는 시작·완료 로그가 없어 개별 소요 시간은 계산하지 않았다.

| 게스트 시각(초) | 등록 이벤트 |
| --- | --- |
| 0.302 | `smp: Brought up 1 node, 4 CPUs` |
| 0.316 | `NET: Registered PF_NETLINK/PF_ROUTE protocol family` |
| 0.326 | `PCI: Using configuration type 1 for base access` |
| 0.342 | `ACPI: Interpreter enabled` |
| 0.704 | `iommu: Default domain type: Translated` |
| 0.706 | `SCSI subsystem initialized` |
| 0.706 | `usbcore: registered new interface driver usbfs` |
| 0.706 | `usbcore: registered new interface driver hub` |
| 0.706 | `usbcore: registered new device driver usb` |
| 0.727 | `NET: Registered PF_INET protocol family` |
| 0.744 | `NET: Registered PF_UNIX/PF_LOCAL protocol family` |
| 0.745 | `NET: Registered PF_XDP protocol family` |
| 0.790 | `input: Power Button` |
| 0.795 | `Serial: 8250/16550 driver, 1 ports, IRQ sharing disabled` |
| 0.814 | `usbcore: registered new interface driver uas` |
| 0.815 | `usbcore: registered new interface driver usb-storage` |
| 0.820 | `usbcore: registered new interface driver xpad` |
| 0.823 | `input: AT Translated Set 2 keyboard` |
| 0.828 | `usbcore: registered new interface driver uvcvideo` |
| 0.830 | `device-mapper: ioctl: 4.48.0-ioctl (2023-03-01) initialised: dm-devel@redhat.com` |
| 0.835 | `hid: raw HID events driver (C) Jiri Kosina` |
| 0.836 | `usbcore: registered new interface driver usbhid` |
| 0.839 | `usbcore: registered new interface driver snd-usb-audio` |
| 0.858 | `NET: Registered PF_INET6 protocol family` |
| 0.863 | `NET: Registered PF_PACKET protocol family` |
| 0.864 | `NET: Registered PF_KEY protocol family` |
| 0.865 | `NET: Registered PF_VSOCK protocol family` |
| 0.880 | `ALSA device list:` |
| 0.919 | `virtio_blk virtio1: [vda] 3708928 512-byte logical blocks (1.90 GB/1.77 GiB)` |
| 0.932 | `virtio_blk virtio2: [vdb] 135168 512-byte logical blocks (69.2 MB/66.0 MiB)` |
| 0.943 | `virtio_blk virtio3: [vdc] 16777216 512-byte logical blocks (8.59 GB/8.00 GiB)` |
| 0.953 | `virtio_blk virtio4: [vdd] 36864 512-byte logical blocks (18.9 MB/18.0 MiB)` |
| 0.966 | `virtio_blk virtio5: [vde] 212992 512-byte logical blocks (109 MB/104 MiB)` |
| 3.809 | `zram: Added device: zram0` |
| 3.821 | `NET: Registered PF_BLUETOOTH protocol family` |
| 3.842 | `usbcore: registered new interface driver btusb` |
| 4.021 | `usbcore: registered new interface driver gs_usb` |
| 4.188 | `usbcore: registered new interface driver mt76x0u` |
| 4.207 | `usbcore: registered new interface driver mt76x2u` |
| 4.366 | `[drm] Initialized virtio_gpu 0.1.0 0 for 0000:00:0d.0 on minor 0` |
| 4.378 | `input: virtio_input_multi_touch_1` |
| 4.382 | `input: virtio_input_multi_touch_2` |
| 4.385 | `input: virtio_input_multi_touch_3` |
| 4.389 | `input: virtio_input_multi_touch_4` |
| 4.393 | `input: virtio_input_multi_touch_5` |
| 4.396 | `input: virtio_input_multi_touch_6` |
| 4.400 | `input: virtio_input_multi_touch_7` |
| 4.404 | `input: virtio_input_multi_touch_8` |
| 4.407 | `input: virtio_input_multi_touch_9` |
| 4.411 | `input: virtio_input_multi_touch_10` |
| 4.415 | `input: virtio_input_multi_touch_11` |
| 18.088 | `zram0: detected capacity change from 0 to 6020736` |


## 6. init 서비스별 시작 및 종료 (123건)

PID는 프로세스 생성 시각이다. 종료 경과에 init이 명시한 값이 있으면 우선 표기했다. 장기 실행 서비스의 기능 준비 시각은 이 표의 PID나 종료 시각과 구분한다. 17.815초 이후에는 부팅 완료 신호 이후 시작한 작업도 포함된다.

| 서비스·명령 | 시작(초) | PID 생성(초) | 시작→PID(ms) | 종료(초) | 종료 경과(ms) | 종료 결과 |
| --- | --- | --- | --- | --- | --- | --- |
| `ueventd` | 3.540 | 3.546 | 6.4 | — | — | — |
| `apexd-bootstrap` | 3.547 | 3.551 | 4.2 | 3.741 | 190 (init) | exited with status 0 |
| `vendor.dlkm_loader` | 3.788 | 3.792 | 3.3 | 6.621 | 2830 (init) | exited with status 0 |
| `exec 1 (/system/bin/modprobe -a -d /system/lib/modules zram.ko)` | 3.793 | 3.796 | 3.5 | 3.810 | 14 (init) | exited with status 0 |
| `prng_seeder` | 3.816 | 3.822 | 5.2 | — | — | — |
| `boringssl_self_test64_vendor` | 3.825 | 3.829 | 4.0 | 3.850 | 22 (init) | exited with status 0 |
| `logd` | 3.904 | 3.916 | 12.0 | — | — | — |
| `lmkd` | 3.917 | 3.926 | 8.6 | — | — | — |
| `servicemanager` | 3.927 | 3.934 | 7.3 | — | — | — |
| `hwservicemanager` | 3.935 | 3.939 | 4.1 | — | — | — |
| `console` | 3.947 | 3.953 | 5.1 | — | — | — |
| `qemu-props` | 3.955 | 3.960 | 5.4 | — | — | — |
| `boringssl_self_test64` | 3.960 | 3.967 | 7.1 | 3.980 | 18 (init) | exited with status 0 |
| `vold` | 3.997 | 4.001 | 4.3 | — | — | — |
| `exec 2 (/system/bin/vdc checkpoint markBootAttempt)` | 4.010 | 4.014 | 3.4 | 4.047 | 33 (init) | exited with status 0 |
| `system_aconfigd_platform_init` | 4.076 | 4.084 | 8.1 | 4.098 | 16 (init) | exited with status 0 |
| `exec 3 (/system/bin/recovery-refresh)` | 4.108 | 4.114 | 5.7 | 4.141 | 27 (init) | exited with status 254 |
| `system_suspend` | 4.116 | 4.120 | 3.9 | — | — | — |
| `keystore2` | 4.121 | 4.125 | 3.7 | — | — | — |
| `vendor.keymint-default` | 4.126 | 4.130 | 3.7 | — | — | — |
| `vendor.gatekeeper_nonsecure` | 4.132 | 4.137 | 5.0 | — | — | — |
| `exec 4 (/system/bin/fsverity_init --load-verified-keys)` | 4.147 | 4.151 | 4.4 | 4.160 | 9 (init) | exited with status 0 |
| `exec 5 (/system/bin/vdc checkpoint prepareCheckpoint)` | 6.627 | 6.629 | 1.8 | 6.633 | 4 (init) | exited with status 0 |
| `exec 6 (/system/bin/vdc --wait cryptfs enablefilecrypto)` | 6.638 | 6.640 | 1.6 | 6.659 | 19 (init) | exited with status 0 |
| `tombstoned` | 6.672 | 6.676 | 4.3 | — | — | — |
| `exec 7 (/system/bin/vdc keymaster earlyBootEnded)` | 6.679 | 6.681 | 1.5 | 6.707 | 26 (init) | exited with status 0 |
| `logd-reinit` | 6.716 | 6.718 | 1.8 | 6.724 | 6 (init) | exited with status 0 |
| `apexd` | 6.728 | 6.730 | 1.7 | 19.550 | 12820 (init) | exited with status 0 |
| `exec 8 (/bin/rm -rf /data/misc/virtualizationservice)` | 6.741 | 6.743 | 2.7 | 6.752 | 9 (init) | exited with status 0 |
| `exec 9 (/system/bin/chattr +F /data/media)` | 6.803 | 6.807 | 4.1 | 6.811 | 5 (init) | exited with status 0 |
| `system_aconfigd_mainline_init` | 8.990 | 8.992 | 1.8 | 8.995 | 3 (init) | exited with status 0 |
| `system_aconfigd_socket_service` | 8.998 | 9.000 | 2.5 | 9.004 | 4 (init) | exited with status 0 |
| `mainline_aconfigd_init` | 9.001 | 9.003 | 1.3 | 9.009 | 6 (init) | exited with status 0 |
| `mainline_aconfigd_socket_service` | 9.011 | 9.014 | 2.4 | 9.018 | 5 (init) | exited with status 0 |
| `derive_sdk` | 9.015 | 9.016 | 1.3 | 9.025 | 9 (init) | exited with status 0 |
| `exec 10 (/system/bin/vdc --wait cryptfs init_user0)` | 9.028 | 9.029 | 1.3 | 9.060 | 31 (init) | exited with status 0 |
| `derive_classpath` | 9.088 | 9.089 | 1.8 | 9.103 | 13 (init) | exited with status 0 |
| `art_boot` | 9.105 | 9.107 | 1.6 | 9.111 | 4 (init) | exited with status 0 |
| `odsign` | 9.114 | 9.116 | 2.0 | 9.330 | 216.6 | received signal 9 |
| `apexd-snapshotde` | 9.324 | 9.326 | 1.7 | 9.337 | 12 (init) | exited with status 0 |
| `qemu-device-state` | 9.346 | 9.348 | 1.8 | 9.356 | 8 (init) | exited with status 0 |
| `ranchu-adb-setup` | 9.349 | 9.351 | 1.7 | 9.359 | 9 (init) | exited with status 0 |
| `ranchu-net` | 9.353 | 9.355 | 2.0 | 9.389 | 35 (init) | exited with status 0 |
| `exec 11 (/system/bin/clean_scratch_files)` | 9.365 | 9.367 | 1.7 | 9.387 | 20 (init) | exited with status 0 |
| `exec 12 (/system/bin/otapreopt_slot)` | 9.373 | 9.375 | 1.7 | 9.392 | 17 (init) | exited with status 1 |
| `dhcpclient_wifi` | 9.379 | 9.381 | 2.2 | — | — | — |
| `exec 13 (/system/bin/recovery-persist)` | 9.404 | 9.406 | 1.8 | 9.412 | 6 (init) | exited with status 0 |
| `bpfloader` | 9.416 | 9.418 | 1.9 | 9.610 | 192 (init) | exited with status 0 |
| `netd` | 9.615 | 9.619 | 4.4 | — | — | — |
| `update_verifier` | 9.622 | 9.624 | 2.3 | 9.628 | 5 (init) | exited with status 0 |
| `statsd` | 9.632 | 9.636 | 3.7 | — | — | — |
| `zygote` | 9.636 | 9.640 | 4.2 | — | — | — |
| `exec 14 (/system/bin/kcmdlinectrl update-props)` | 9.651 | 9.653 | 1.8 | 9.658 | 5 (init) | exited with status 1 |
| `hidl_memory` | 9.669 | 9.671 | 2.6 | — | — | — |
| `vendor.graphics.allocator` | 9.672 | 9.675 | 3.1 | — | — | — |
| `vendor.audio-hal` | 9.676 | 9.679 | 2.6 | — | — | — |
| `vendor.camera-provider-ranchu` | 9.679 | 9.681 | 1.8 | — | — | — |
| `vendor.camera-provider-2-7-google` | 9.682 | 9.685 | 2.9 | — | — | — |
| `vendor.health-default` | 9.686 | 9.690 | 3.4 | — | — | — |
| `android-hardware-media-c2-goldfish-hal-1-0` | 9.691 | 9.693 | 2.6 | — | — | — |
| `vendor.sensors-hal-multihal` | 9.695 | 9.698 | 3.1 | — | — | — |
| `vendor.usb_default` | 9.699 | 9.701 | 2.5 | — | — | — |
| `vendor.wifi_hal_legacy` | 9.702 | 9.705 | 2.7 | — | — | — |
| `vendor.bluetooth-default` | 9.706 | 9.713 | 7.1 | — | — | — |
| `vendor.hwcomposer-3` | 9.715 | 9.721 | 6.6 | — | — | — |
| `vendor.identity-default` | 9.722 | 9.737 | 14.5 | — | — | — |
| `vendor.light-default` | 9.739 | 9.742 | 3.9 | — | — | — |
| `vendor.authsecret_default` | 9.776 | 9.785 | 9.6 | — | — | — |
| `vendor.cas-default` | 9.788 | 9.793 | 4.8 | — | — | — |
| `vendor.contexthub-default` | 9.796 | 9.802 | 5.4 | — | — | — |
| `neuralnetworks_hal_service_aidl_sample_all` | 9.811 | 9.823 | 11.6 | — | — | — |
| `neuralnetworks_hal_service_aidl_sample_limited` | 9.824 | 9.838 | 14.1 | — | — | — |
| `neuralnetworks_hal_service_shim_sample` | 9.840 | 9.848 | 8.5 | — | — | — |
| `vendor.power-default` | 9.850 | 9.860 | 10.2 | — | — | — |
| `vendor.power.stats-default` | 9.861 | 9.867 | 5.5 | — | — | — |
| `vendor.rebootescrow-default` | 9.873 | 9.884 | 11.2 | — | — | — |
| `vendor.thermal-example` | 9.888 | 9.894 | 6.3 | — | — | — |
| `vendor.threadnetwork_hal` | 9.897 | 9.902 | 5.0 | — | — | — |
| `vendor.vibrator-default` | 9.906 | 9.911 | 4.6 | — | — | — |
| `audioserver` | 9.922 | 9.925 | 2.5 | — | — | — |
| `credstore` | 9.926 | 9.931 | 4.6 | — | — | — |
| `gpu` | 9.934 | 9.937 | 3.3 | — | — | — |
| `misctrl` | 9.943 | 9.947 | 3.8 | 9.985 | 35 (init) | exited with status 1 |
| `surfaceflinger` | 9.949 | 9.955 | 5.5 | — | — | — |
| `exec 15 (/system/bin/gsid run-startup-tasks)` | 9.974 | 9.979 | 5.2 | 10.036 | 59 (init) | exited with status 0 |
| `exec 16 (/system/bin/profcollectctl reset)` | 9.994 | 9.997 | 2.4 | 10.122 | 125 (init) | exited with status 0 |
| `adbd` | 10.024 | 10.029 | 5.1 | — | — | — |
| `boringssl_self_test_apex64` | 10.043 | 10.047 | 4.0 | 10.088 | 42 (init) | exited with status 0 |
| `mdnsd` | 10.073 | 10.085 | 11.8 | — | — | — |
| `exec 17 (/system/bin/bootstat --set_system_boot_reason)` | 10.111 | 10.113 | 2.5 | 10.155 | 42 (init) | exited with status 0 |
| `traced_probes` | 10.134 | 10.139 | 5.2 | — | — | — |
| `traced` | 10.141 | 10.154 | 13.0 | — | — | — |
| `goldfish-logcat` | 10.170 | 10.173 | 3.5 | — | — | — |
| `bt_vhci_forwarder` | 10.176 | 10.182 | 5.7 | — | — | — |
| `cameraserver` | 10.184 | 10.191 | 6.8 | — | — | — |
| `idmap2d` | 10.191 | 10.195 | 3.3 | — | — | — |
| `incidentd` | 10.199 | 10.207 | 8.0 | — | — | — |
| `installd` | 10.208 | 10.215 | 6.3 | — | — | — |
| `mediaextractor` | 10.218 | 10.225 | 7.0 | — | — | — |
| `mediametrics` | 10.226 | 10.249 | 23.0 | — | — | — |
| `media` | 10.250 | 10.258 | 8.0 | — | — | — |
| `storaged` | 10.260 | 10.273 | 12.6 | — | — | — |
| `wificond` | 10.274 | 10.277 | 3.3 | — | — | — |
| `media.swcodec` | 10.278 | 10.290 | 11.5 | — | — | — |
| `gatekeeperd` | 10.294 | 10.309 | 15.2 | — | — | — |
| `usbd` | 10.322 | 10.332 | 10.6 | 10.399 | 75 (init) | exited with status 0 |
| `exec 18 (/system/bin/flags_health_check BOOT_FAILURE)` | 10.347 | 10.359 | 12.3 | 10.377 | 20 (init) | exited with status 0 |
| `bootanim` | 12.813 | 12.817 | 3.2 | 12.874 | 58 (init) | exited with status 0 |
| `exec 19 (/system/bin/extra_free_kbytes.sh 97200)` | 13.914 | 13.917 | 2.5 | 13.995 | 79 (init) | exited with status 0 |
| `artd` | 13.938 | 13.941 | 2.8 | — | — | — |
| `vendor.biometrics.fingerprint-service.ranchu` | 15.555 | 15.560 | 4.6 | — | — | — |
| `ot-daemon` | 15.741 | 15.747 | 6.2 | — | — | — |
| `vendor.gnss.ranchu` | 16.011 | 16.016 | 5.0 | — | — | — |
| `wpa_supplicant` | 16.573 | 16.581 | 7.8 | — | — | — |
| `exec 20 (/bin/rm -rf /data/per_boot)` | 17.817 | 17.828 | 10.4 | 17.847 | 21 (init) | exited with status 0 |
| `vendor.ril-daemon` | 17.869 | 17.882 | 12.3 | — | — | — |
| `exec 21 (/system/bin/bootstat --record_boot_complete --record_boot_reason --record_time_since_factory_reset -l)` | 17.890 | 17.894 | 4.5 | 17.957 | 62 (init) | exited with status 0 |
| `exec 22 (/system/bin/lmkd --boot_completed)` | 17.932 | 17.940 | 7.4 | 17.966 | 27 (init) | exited with status 0 |
| `logd-auditctl` | 17.950 | 17.955 | 5.2 | 17.970 | 17 (init) | exited with status 0 |
| `qemu-props-bootcomplete` | 18.021 | 18.023 | 2.6 | 18.027 | 5 (init) | exited with status 0 |
| `ranchu-setup` | 18.024 | 18.026 | 2.1 | 18.125 | 99 (init) | exited with status 0 |
| `ranchu-adb-setup` | 18.034 | 18.037 | 2.6 | 18.138 | 101 (init) | exited with status 0 |
| `dmesgd` | 18.156 | 18.163 | 7.2 | 18.260 | 98 (init) | exited with status 0 |


## 7. init 작업 및 속성 대기 (7건)

로그 소요 시간이 10ms 이상인 항목이다. 시작은 완료 시각에서 로그 소요 시간을 뺀 값이다.

| 시작(초) | 완료(초) | 소요(ms) | 작업 | 결과 |
| --- | --- | --- | --- | --- |
| 4.172 | 6.620 | 2448 | `Command 'mount_all /vendor/etc/fstab.ranchu --late' action=late-fs (/vendor/etc/init/hw/init.ranchu.rc:9)` | and succeeded |
| 6.832 | 8.924 | 2092 | `Wait for property 'apexd.status=activated'` | — |
| 8.925 | 8.989 | 64 | `Command 'perform_apex_config' action=post-fs-data (/system/etc/init/hw/init.rc:1002)` | and succeeded |
| 9.117 | 9.323 | 206 | `Wait for property 'odsign.key.done=1'` | — |
| 9.669 | 9.914 | 245 | `Command 'class_start hal' action=boot (/system/etc/init/hw/init.rc:1212)` | and succeeded |
| 10.170 | 10.292 | 122 | `Command 'class_start main' action=nonencrypted (/system/etc/init/hw/init.rc:1217)` | and succeeded |
| 18.045 | 18.120 | 75 | `Command 'swapon_all /vendor/etc/fstab.${ro.hardware}' action=persist.sys.zram_enabled=1 && sys-boot-completed-set (/vendor/etc/init/hw/init.ranchu.rc:205)` | and succeeded |


## 8. Android 프레임워크 개별 타이머 (1813건)

Android 자체 타이머가 완료와 소요 시간을 출력한 항목이다. 시작은 완료에서 소요 시간을 뺀 값이다. 스레드와 상위·하위 타이머가 겹칠 수 있다.

| 시작(초) | 완료(초) | 소요(ms) | TID | 로거 | 작업 |
| --- | --- | --- | --- | --- | --- |
| 12.144 | 12.294 | 150 | 611 | `SystemServerTiming` | `InitBeforeStartServices` |
| 12.294 | 12.294 | 0 | 611 | `SystemServerTiming` | `ArtModuleServiceInitializer` |
| 12.294 | 12.297 | 3 | 611 | `SystemServerTiming` | `StartWatchdog` |
| 12.297 | 12.297 | 0 | 611 | `SystemServerTiming` | `ReadingSystemConfig` |
| 12.297 | 12.300 | 3 | 611 | `SystemServerTiming` | `InitializeProtoLog` |
| 12.300 | 12.341 | 41 | 611 | `SystemServerTiming` | `PlatformCompat` |
| 12.341 | 12.343 | 2 | 611 | `SystemServerTiming` | `StartFileIntegrityService` |
| 12.343 | 12.344 | 1 | 611 | `SystemServerTiming` | `StartInstaller` |
| 12.344 | 12.345 | 1 | 611 | `SystemServerTiming` | `DeviceIdentifiersPolicyService` |
| 12.345 | 12.348 | 3 | 611 | `SystemServerTiming` | `StartFeatureFlagsService` |
| 12.348 | 12.349 | 1 | 611 | `SystemServerTiming` | `UriGrantsManagerService` |
| 12.350 | 12.352 | 2 | 611 | `SystemServerTiming` | `StartPowerStatsService` |
| 12.352 | 12.354 | 2 | 611 | `SystemServerTiming` | `StartIStatsService` |
| 12.354 | 12.357 | 3 | 611 | `SystemServerTiming` | `MemtrackProxyService` |
| 12.357 | 12.358 | 1 | 611 | `SystemServerTiming` | `StartAccessCheckingService` |
| 12.298 | 12.398 | 100 | 648 | `SystemServerTimingAsync` | `InitThreadPoolExec:ReadingSystemConfig` |
| 12.358 | 12.420 | 62 | 611 | `SystemServerTiming` | `StartActivityManager` |
| 12.420 | 12.423 | 3 | 611 | `SystemServerTiming` | `StartDataLoaderManagerService` |
| 12.423 | 12.426 | 3 | 611 | `SystemServerTiming` | `StartIncrementalService` |
| 12.426 | 12.434 | 8 | 611 | `SystemServerTiming` | `StartPowerManager` |
| 12.434 | 12.434 | 0 | 611 | `SystemServerTiming` | `StartThermalManager` |
| 12.434 | 12.435 | 1 | 611 | `SystemServerTiming` | `InitPowerManagement` |
| 12.435 | 12.436 | 1 | 611 | `SystemServerTiming` | `StartRecoverySystemService` |
| 12.436 | 12.438 | 2 | 611 | `SystemServerTiming` | `StartLightsService` |
| 12.438 | 12.438 | 0 | 611 | `SystemServerTiming` | `StartDisplayOffloadService` |
| 12.438 | 12.831 | 393 | 611 | `SystemServerTiming` | `StartDisplayManager` |
| 12.831 | 12.831 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_100_com.android.server.security.FileIntegrityService` |
| 12.831 | 12.831 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_100_com.android.server.pm.Installer` |
| 12.831 | 12.831 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_100_com.android.server.os.DeviceIdentifiersPolicyService` |
| 12.831 | 12.831 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_100_com.android.server.flags.FeatureFlagsService` |
| 12.831 | 12.831 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_100_com.android.server.uri.UriGrantsManagerService$Lifecycle` |
| 12.831 | 12.831 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_100_com.android.server.powerstats.PowerStatsService` |
| 12.831 | 12.831 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_100_com.android.server.permission.access.AccessCheckingService` |
| 12.831 | 12.831 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_100_com.android.server.wm.ActivityTaskManagerService$Lifecycle` |
| 12.831 | 12.831 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_100_com.android.server.am.ActivityManagerService$Lifecycle` |
| 12.831 | 12.831 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_100_com.android.server.pm.DataLoaderManagerService` |
| 12.831 | 12.831 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_100_com.android.server.power.PowerManagerService` |
| 12.831 | 12.831 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_100_com.android.server.power.ThermalManagerService` |
| 12.831 | 12.831 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_100_com.android.server.recoverysystem.RecoverySystemService$Lifecycle` |
| 12.831 | 12.831 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_100_com.android.server.lights.LightsService` |
| 12.831 | 12.839 | 8 | 611 | `SystemServerTiming` | `OnBootPhase_100_com.android.server.display.DisplayManagerService` |
| 12.831 | 12.839 | 8 | 611 | `SystemServerTiming` | `OnBootPhase_100` |
| 12.831 | 12.839 | 8 | 611 | `SystemServerTiming` | `WaitForDisplay` |
| 12.839 | 12.840 | 1 | 611 | `SystemServerTiming` | `StartDomainVerificationService` |
| 13.484 | 13.485 | 1 | 704 | `SystemServerTimingAsync` | `AppDataFixup` |
| 12.840 | 13.509 | 669 | 611 | `SystemServerTiming` | `StartPackageManagerService` |
| 13.509 | 13.510 | 1 | 611 | `SystemServerTiming` | `DexUseManagerLocal` |
| 13.510 | 13.511 | 1 | 611 | `SystemServerTiming` | `StartOtaDexOptService` |
| 13.511 | 13.511 | 0 | 611 | `SystemServerTiming` | `StartUserManagerService` |
| 13.512 | 13.512 | 0 | 611 | `SystemServerTiming` | `InitAttributerCache` |
| 13.512 | 13.525 | 13 | 611 | `SystemServerTiming` | `SetSystemProcess` |
| 13.525 | 13.525 | 0 | 611 | `SystemServerTiming` | `InitWatchdog` |
| 13.485 | 13.589 | 104 | 704 | `SystemServerTimingAsync` | `AppDataPrepare` |
| 13.484 | 13.589 | 105 | 704 | `SystemServerTimingAsync` | `InitThreadPoolExec:prepareAppData` |
| 13.526 | 13.651 | 125 | 611 | `SystemServerTiming` | `StartOverlayManagerService` |
| 13.651 | 13.652 | 1 | 611 | `SystemServerTiming` | `StartResourcesManagerService` |
| 13.652 | 13.653 | 1 | 611 | `SystemServerTiming` | `StartSensorPrivacyService` |
| 13.653 | 13.653 | 0 | 611 | `SystemServerTiming` | `StartSensorService` |
| 12.294 | 13.653 | 1359 | 611 | `SystemServerTiming` | `startBootstrapServices` |
| 13.653 | 13.654 | 1 | 611 | `SystemServerTiming` | `StartSystemConfigService` |
| 13.654 | 13.661 | 7 | 724 | `SystemServerTimingAsync` | `StartNativeSensorService` |
| 13.654 | 13.661 | 7 | 724 | `SystemServerTimingAsync` | `InitThreadPoolExec:StartNativeSensorService` |
| 13.654 | 13.663 | 9 | 611 | `SystemServerTiming` | `StartBatteryService` |
| 13.663 | 13.667 | 4 | 611 | `SystemServerTiming` | `StartUsageService` |
| 13.667 | 13.668 | 1 | 611 | `SystemServerTiming` | `StartWebViewUpdateService` |
| 13.668 | 13.668 | 0 | 611 | `SystemServerTiming` | `StartCachedDeviceStateService` |
| 13.668 | 13.668 | 0 | 611 | `SystemServerTiming` | `StartBinderCallsStatsService` |
| 13.668 | 13.669 | 1 | 611 | `SystemServerTiming` | `StartLooperStatsService` |
| 13.669 | 13.672 | 3 | 611 | `SystemServerTiming` | `StartRollbackManagerService` |
| 13.673 | 13.673 | 0 | 611 | `SystemServerTiming` | `StartNativeTombstoneManagerService` |
| 13.673 | 13.673 | 0 | 611 | `SystemServerTiming` | `StartBugreportManagerService` |
| 13.673 | 13.673 | 0 | 611 | `SystemServerTiming` | `GpuService` |
| 13.673 | 13.674 | 1 | 611 | `SystemServerTiming` | `StartRemoteProvisioningService` |
| 13.674 | 13.678 | 4 | 611 | `SystemServerTiming` | `CpuMonitorService` |
| 13.653 | 13.678 | 25 | 611 | `SystemServerTiming` | `startCoreServices` |
| 13.679 | 13.679 | 0 | 736 | `SystemServerTimingAsync` | `SecondaryZygotePreload` |
| 13.678 | 13.679 | 1 | 736 | `SystemServerTimingAsync` | `InitThreadPoolExec:SecondaryZygotePreload` |
| 13.678 | 13.679 | 1 | 611 | `SystemServerTiming` | `StartKeyAttestationApplicationIdProviderService` |
| 13.679 | 13.679 | 0 | 611 | `SystemServerTiming` | `StartKeyChainSystemService` |
| 13.679 | 13.679 | 0 | 611 | `SystemServerTiming` | `StartBinaryTransparencyService` |
| 13.679 | 13.681 | 2 | 611 | `SystemServerTiming` | `StartSchedulingPolicyService` |
| 13.681 | 13.681 | 0 | 611 | `SystemServerTiming` | `StartTelecomLoaderService` |
| 13.680 | 13.682 | 2 | 648 | `SystemServerTimingAsync` | `InitThreadPoolExec:SchedulingPolicyService.<init>` |
| 13.681 | 13.682 | 1 | 611 | `SystemServerTiming` | `StartTelephonyRegistry` |
| 13.683 | 13.684 | 1 | 611 | `SystemServerTiming` | `StartEntropyMixer` |
| 13.684 | 13.686 | 2 | 611 | `SystemServerTiming` | `StartAccountManagerService` |
| 13.686 | 13.687 | 1 | 611 | `SystemServerTiming` | `StartContentService` |
| 13.687 | 13.781 | 94 | 611 | `SystemServerTiming` | `InstallSystemProviders` |
| 13.781 | 13.782 | 1 | 611 | `SystemServerTiming` | `StartDropBoxManager` |
| 13.782 | 13.783 | 1 | 611 | `SystemServerTiming` | `StartEnhancedConfirmationService` |
| 13.783 | 13.786 | 3 | 611 | `SystemServerTiming` | `StartHintManager` |
| 13.786 | 13.787 | 1 | 611 | `SystemServerTiming` | `StartRoleManagerService` |
| 13.787 | 13.798 | 11 | 611 | `SystemServerTiming` | `StartVibratorManagerService` |
| 13.798 | 13.799 | 1 | 611 | `SystemServerTiming` | `StartDynamicSystemService` |
| 13.799 | 13.802 | 3 | 611 | `SystemServerTiming` | `StartAlarmManagerService` |
| 13.802 | 13.810 | 8 | 611 | `SystemServerTiming` | `StartInputManagerService` |
| 13.810 | 13.814 | 4 | 611 | `SystemServerTiming` | `DeviceStateManagerService` |
| 13.815 | 13.816 | 1 | 611 | `SystemServerTiming` | `StartCameraServiceProxy` |
| 13.816 | 13.816 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.security.FileIntegrityService` |
| 13.816 | 13.816 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.pm.Installer` |
| 13.816 | 13.816 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.os.DeviceIdentifiersPolicyService` |
| 13.816 | 13.816 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.flags.FeatureFlagsService` |
| 13.816 | 13.816 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.uri.UriGrantsManagerService$Lifecycle` |
| 13.816 | 13.816 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.powerstats.PowerStatsService` |
| 13.816 | 13.816 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.permission.access.AccessCheckingService` |
| 13.816 | 13.816 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.wm.ActivityTaskManagerService$Lifecycle` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.am.ActivityManagerService$Lifecycle` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.pm.DataLoaderManagerService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.power.PowerManagerService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.power.ThermalManagerService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.recoverysystem.RecoverySystemService$Lifecycle` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.lights.LightsService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.display.DisplayManagerService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.pm.verify.domain.DomainVerificationService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.pm.PackageInstallerService$Lifecycle` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.pm.UserManagerService$LifeCycle` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.om.OverlayManagerService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.resources.ResourcesManagerService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.sensorprivacy.SensorPrivacyService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.sensors.SensorService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.SystemConfigService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.BatteryService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.usage.UsageStatsService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.webkit.WebViewUpdateService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.CachedDeviceStateService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.BinderCallsStatsService$LifeCycle` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.LooperStatsService$Lifecycle` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.rollback.RollbackManagerService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.os.NativeTombstoneManagerService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.os.BugreportManagerService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.gpu.GpuService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.security.rkp.RemoteProvisioningService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.cpu.CpuMonitorService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.security.KeyChainSystemService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.BinaryTransparencyService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.telecom.TelecomLoaderService` |
| 13.817 | 13.817 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.accounts.AccountManagerService$Lifecycle` |
| 13.818 | 13.818 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.content.ContentService$Lifecycle` |
| 13.818 | 13.818 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.deviceconfig.DeviceConfigInit$Lifecycle` |
| 13.818 | 13.818 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.DropBoxManagerService` |
| 13.818 | 13.818 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.ecm.EnhancedConfirmationService` |
| 13.818 | 13.818 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.power.hint.HintManagerService` |
| 13.818 | 13.818 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.role.RoleService` |
| 13.818 | 13.818 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.vibrator.VibratorManagerService$Lifecycle` |
| 13.818 | 13.818 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.alarm.AlarmManagerService` |
| 13.818 | 13.818 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.devicestate.DeviceStateManagerService` |
| 13.818 | 13.818 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_200_com.android.server.camera.CameraServiceProxy` |
| 13.816 | 13.818 | 2 | 611 | `SystemServerTiming` | `OnBootPhase_200` |
| 13.816 | 13.829 | 13 | 611 | `SystemServerTiming` | `StartWindowManagerService` |
| 13.829 | 13.854 | 25 | 611 | `SystemServerTiming` | `SetWindowManagerService` |
| 13.854 | 13.859 | 5 | 611 | `SystemServerTiming` | `WindowManagerServiceOnInitReady` |
| 13.859 | 13.859 | 0 | 611 | `SystemServerTiming` | `StartInputManager` |
| 13.859 | 13.860 | 1 | 611 | `SystemServerTiming` | `DisplayManagerWindowManagerAndInputReady` |
| 13.860 | 13.862 | 2 | 724 | `SystemServerTimingAsync` | `StartHidlServices` |
| 13.860 | 13.862 | 2 | 724 | `SystemServerTimingAsync` | `InitThreadPoolExec:StartHidlServices` |
| 13.860 | 13.864 | 4 | 704 | `SystemServerTimingAsync` | `StartISensorManagerService` |
| 13.859 | 13.864 | 5 | 704 | `SystemServerTimingAsync` | `InitThreadPoolExec:StartISensorManagerService` |
| 13.860 | 13.867 | 7 | 611 | `SystemServerTiming` | `StartBluetoothService` |
| 13.867 | 13.868 | 1 | 611 | `SystemServerTiming` | `IpConnectivityMetrics` |
| 13.868 | 13.871 | 3 | 611 | `SystemServerTiming` | `NetworkWatchlistService` |
| 13.872 | 13.873 | 1 | 611 | `SystemServerTiming` | `PinnerService` |
| 13.873 | 13.873 | 0 | 611 | `SystemServerTiming` | `SignedConfigService` |
| 13.873 | 13.875 | 2 | 611 | `SystemServerTiming` | `AppIntegrityService` |
| 13.875 | 13.877 | 2 | 611 | `SystemServerTiming` | `StartLogcatManager` |
| 13.916 | 13.919 | 3 | 611 | `SystemServerTiming` | `StartInputMethodManagerLifecycle` |
| 13.919 | 13.923 | 4 | 611 | `SystemServerTiming` | `StartAccessibilityManagerService` |
| 13.923 | 13.926 | 3 | 611 | `SystemServerTiming` | `MakeDisplayReady` |
| 13.926 | 13.937 | 11 | 611 | `SystemServerTiming` | `StartStorageManagerService` |
| 13.937 | 13.940 | 3 | 611 | `SystemServerTiming` | `StartStorageStatsService` |
| 13.940 | 13.942 | 2 | 611 | `SystemServerTiming` | `StartUiModeManager` |
| 13.942 | 13.943 | 1 | 611 | `SystemServerTiming` | `StartLocaleManagerService` |
| 13.943 | 13.944 | 1 | 611 | `SystemServerTiming` | `StartGrammarInflectionService` |
| 13.944 | 13.945 | 1 | 611 | `SystemServerTiming` | `StartAppHibernationService` |
| 13.945 | 13.946 | 1 | 611 | `SystemServerTiming` | `ArtManagerLocal` |
| 13.942 | 13.952 | 10 | 736 | `SystemServerTimingAsync` | `InitThreadPoolExec:UiModeManager.onStart` |
| 13.946 | 15.305 | 1359 | 611 | `SystemServerTiming` | `UpdatePackagesIfNeeded` |
| 15.305 | 15.306 | 1 | 611 | `SystemServerTiming` | `PerformFstrimIfNeeded` |
| 15.306 | 15.322 | 16 | 611 | `SystemServerTiming` | `StartLockSettingsService` |
| 15.322 | 15.323 | 1 | 611 | `SystemServerTiming` | `StartTestHarnessMode` |
| 15.327 | 15.329 | 2 | 611 | `SystemServerTiming` | `StartDeviceIdleController` |
| 15.329 | 15.337 | 8 | 611 | `SystemServerTiming` | `StartDevicePolicyManager` |
| 15.337 | 15.338 | 1 | 611 | `SystemServerTiming` | `StartStatusBarManagerService` |
| 15.338 | 15.339 | 1 | 611 | `SystemServerTiming` | `StartTextToSpeechManagerService` |
| 15.339 | 15.340 | 1 | 611 | `SystemServerTiming` | `startWearableSensingService` |
| 15.340 | 15.340 | 0 | 611 | `SystemServerTiming` | `startOnDeviceIntelligenceManagerService` |
| 15.340 | 15.341 | 1 | 611 | `SystemServerTiming` | `StartSpeechRecognitionManagerService` |
| 15.341 | 15.341 | 0 | 611 | `SystemServerTiming` | `InitConnectivityModuleConnector` |
| 15.341 | 15.341 | 0 | 611 | `SystemServerTiming` | `InitNetworkStackClient` |
| 15.341 | 15.342 | 1 | 611 | `SystemServerTiming` | `StartNetworkManagementService` |
| 15.342 | 15.343 | 1 | 611 | `SystemServerTiming` | `StartFontManagerService` |
| 15.343 | 15.343 | 0 | 611 | `SystemServerTiming` | `StartTextServicesManager` |
| 15.343 | 15.344 | 1 | 611 | `SystemServerTiming` | `StartTextClassificationManagerService` |
| 15.345 | 15.346 | 1 | 611 | `SystemServerTiming` | `StartNetworkScoreService` |
| 15.346 | 15.363 | 17 | 611 | `SystemServerTiming` | `StartNetworkStatsService` |
| 15.363 | 15.365 | 2 | 611 | `SystemServerTiming` | `StartNetworkPolicyManagerService` |
| 15.365 | 15.393 | 28 | 611 | `SystemServerTiming` | `StartWifi` |
| 15.393 | 15.395 | 2 | 611 | `SystemServerTiming` | `StartWifiScanning` |
| 15.396 | 15.399 | 3 | 611 | `SystemServerTiming` | `StartWifiP2P` |
| 15.399 | 15.400 | 1 | 611 | `SystemServerTiming` | `StartPacProxyService` |
| 15.401 | 15.417 | 16 | 611 | `SystemServerTiming` | `StartConnectivityService` |
| 15.417 | 15.418 | 1 | 611 | `SystemServerTiming` | `StartSecurityStateManagerService` |
| 15.418 | 15.419 | 1 | 611 | `SystemServerTiming` | `StartVpnManagerService` |
| 15.419 | 15.421 | 2 | 611 | `SystemServerTiming` | `StartVcnManagementService` |
| 15.421 | 15.421 | 0 | 611 | `SystemServerTiming` | `StartSystemUpdateManagerService` |
| 15.421 | 15.422 | 1 | 611 | `SystemServerTiming` | `StartUpdateLockService` |
| 15.422 | 15.439 | 17 | 611 | `SystemServerTiming` | `StartNotificationManager` |
| 15.439 | 15.440 | 1 | 611 | `SystemServerTiming` | `StartDeviceMonitor` |
| 15.440 | 15.443 | 3 | 611 | `SystemServerTiming` | `StartTimeDetectorService` |
| 15.443 | 15.446 | 3 | 611 | `SystemServerTiming` | `StartLocationManagerService` |
| 15.446 | 15.446 | 0 | 611 | `SystemServerTiming` | `StartCountryDetectorService` |
| 15.447 | 15.448 | 1 | 611 | `SystemServerTiming` | `StartTimeZoneDetectorService` |
| 15.448 | 15.450 | 2 | 611 | `SystemServerTiming` | `StartAltitudeService` |
| 15.450 | 15.451 | 1 | 611 | `SystemServerTiming` | `StartLocationTimeZoneManagerService` |
| 15.451 | 15.452 | 1 | 611 | `SystemServerTiming` | `StartSearchManagerService` |
| 15.452 | 15.453 | 1 | 611 | `SystemServerTiming` | `StartWallpaperManagerService` |
| 15.453 | 15.475 | 22 | 611 | `SystemServerTiming` | `StartAudioService` |
| 15.475 | 15.487 | 12 | 611 | `SystemServerTiming` | `StartSoundTriggerMiddlewareService` |
| 15.487 | 15.489 | 2 | 611 | `SystemServerTiming` | `StartDockObserver` |
| 15.489 | 15.489 | 0 | 611 | `SystemServerTiming` | `StartWiredAccessoryManager` |
| 15.489 | 15.490 | 1 | 611 | `SystemServerTiming` | `StartMidiManager` |
| 15.490 | 15.492 | 2 | 611 | `SystemServerTiming` | `StartAdbService` |
| 15.492 | 15.492 | 0 | 611 | `SystemServerTiming` | `StartUsbService` |
| 15.492 | 15.493 | 1 | 611 | `SystemServerTiming` | `StartSerialService` |
| 15.493 | 15.500 | 7 | 611 | `SystemServerTiming` | `StartHardwarePropertiesManagerService` |
| 15.500 | 15.500 | 0 | 611 | `SystemServerTiming` | `StartTwilightService` |
| 15.500 | 15.502 | 2 | 611 | `SystemServerTiming` | `StartColorDisplay` |
| 15.502 | 15.514 | 12 | 611 | `SystemServerTiming` | `StartJobScheduler` |
| 15.492 | 15.514 | 22 | 724 | `SystemServerTimingAsync` | `InitThreadPoolExec:UsbService$Lifecycle#onStart` |
| 15.514 | 15.515 | 1 | 611 | `SystemServerTiming` | `StartSoundTrigger` |
| 15.515 | 15.516 | 1 | 611 | `SystemServerTiming` | `StartTrustManager` |
| 15.517 | 15.518 | 1 | 611 | `SystemServerTiming` | `StartBackupManager` |
| 15.518 | 15.520 | 2 | 611 | `SystemServerTiming` | `StartAppWidgetService` |
| 15.520 | 15.521 | 1 | 611 | `SystemServerTiming` | `StartVoiceRecognitionManager` |
| 15.521 | 15.521 | 0 | 611 | `SystemServerTiming` | `StartGestureLauncher` |
| 15.521 | 15.522 | 1 | 611 | `SystemServerTiming` | `StartSensorNotification` |
| 15.522 | 15.526 | 4 | 611 | `SystemServerTiming` | `StartDiskStatsService` |
| 15.526 | 15.526 | 0 | 611 | `SystemServerTiming` | `RuntimeService` |
| 15.526 | 15.527 | 1 | 611 | `SystemServerTiming` | `StartNetworkTimeUpdateService` |
| 15.527 | 15.527 | 0 | 611 | `SystemServerTiming` | `CertBlocklister` |
| 15.527 | 15.528 | 1 | 611 | `SystemServerTiming` | `StartEmergencyAffordanceService` |
| 15.528 | 15.529 | 1 | 611 | `SystemServerTiming` | `startBlobStoreManagerService` |
| 15.529 | 15.530 | 1 | 611 | `SystemServerTiming` | `StartDreamManager` |
| 15.530 | 15.533 | 3 | 611 | `SystemServerTiming` | `AddGraphicsStatsService` |
| 15.533 | 15.534 | 1 | 611 | `SystemServerTiming` | `StartPrintManager` |
| 15.534 | 15.535 | 1 | 611 | `SystemServerTiming` | `StartAttestationVerificationService` |
| 15.535 | 15.539 | 4 | 611 | `SystemServerTiming` | `StartCompanionDeviceManager` |
| 15.539 | 15.541 | 2 | 611 | `SystemServerTiming` | `StartVirtualDeviceManager` |
| 15.541 | 15.542 | 1 | 611 | `SystemServerTiming` | `StartRestrictionManager` |
| 15.542 | 15.544 | 2 | 611 | `SystemServerTiming` | `StartMediaSessionService` |
| 15.544 | 15.545 | 1 | 611 | `SystemServerTiming` | `StartMediaResourceMonitor` |
| 15.545 | 15.549 | 4 | 611 | `SystemServerTiming` | `StartMediaRouterService` |
| 15.549 | 15.551 | 2 | 611 | `SystemServerTiming` | `StartFingerprintSensor` |
| 15.551 | 15.559 | 8 | 611 | `SystemServerTiming` | `StartBiometricService` |
| 15.343 | 15.561 | 218 | 648 | `SystemServerTimingAsync` | `InitThreadPoolExec:FontManagerService_create` |
| 15.559 | 15.568 | 9 | 611 | `SystemServerTiming` | `StartAuthService` |
| 15.568 | 15.571 | 3 | 611 | `SystemServerTiming` | `StartAuthenticationPolicyService` |
| 15.571 | 15.571 | 0 | 611 | `SystemServerTiming` | `StartDynamicCodeLoggingService` |
| 15.572 | 15.572 | 0 | 611 | `SystemServerTiming` | `StartPruneInstantAppsJobService` |
| 15.572 | 15.578 | 6 | 611 | `SystemServerTiming` | `StartSelinuxAuditLogsService` |
| 15.578 | 15.581 | 3 | 611 | `SystemServerTiming` | `StartShortcutServiceLifecycle` |
| 15.582 | 15.584 | 2 | 611 | `SystemServerTiming` | `StartLauncherAppsService` |
| 15.584 | 15.585 | 1 | 611 | `SystemServerTiming` | `StartCrossProfileAppsService` |
| 15.585 | 15.585 | 0 | 611 | `SystemServerTiming` | `StartPeopleService` |
| 15.585 | 15.587 | 2 | 611 | `SystemServerTiming` | `StartMediaMetricsManager` |
| 15.587 | 15.592 | 5 | 611 | `SystemServerTiming` | `StartBackgroundInstallControlService` |
| 15.593 | 15.596 | 3 | 611 | `SystemServerTiming` | `StartMediaProjectionManager` |
| 15.596 | 15.600 | 4 | 611 | `SystemServerTiming` | `StartSliceManagerService` |
| 15.602 | 15.627 | 25 | 611 | `SystemServerTiming` | `StartStatsCompanion` |
| 15.627 | 15.633 | 6 | 611 | `SystemServerTiming` | `StartRebootReadinessManagerService` |
| 15.633 | 15.633 | 0 | 611 | `SystemServerTiming` | `StartStatsPullAtomService` |
| 15.633 | 15.634 | 1 | 611 | `SystemServerTiming` | `StatsBootstrapAtomService` |
| 15.634 | 15.634 | 0 | 611 | `SystemServerTiming` | `StartIncidentCompanionService` |
| 15.634 | 15.639 | 5 | 611 | `SystemServerTiming` | `StarSdkSandboxManagerService` |
| 15.639 | 15.641 | 2 | 611 | `SystemServerTiming` | `StartAdServicesManagerService` |
| 15.641 | 15.642 | 1 | 611 | `SystemServerTiming` | `StartOnDevicePersonalizationSystemService` |
| 15.642 | 15.644 | 2 | 611 | `SystemServerTiming` | `StartProfilingCompanion` |
| 15.644 | 15.645 | 1 | 611 | `SystemServerTiming` | `StartMmsService` |
| 15.645 | 15.647 | 2 | 611 | `SystemServerTiming` | `StartAutoFillService` |
| 15.647 | 15.648 | 1 | 611 | `SystemServerTiming` | `StartCredentialManagerService` |
| 15.648 | 15.649 | 1 | 611 | `SystemServerTiming` | `StartClipboardService` |
| 15.649 | 15.650 | 1 | 611 | `SystemServerTiming` | `AppServiceManager` |
| 15.650 | 15.650 | 0 | 611 | `SystemServerTiming` | `startTracingServiceProxy` |
| 15.650 | 15.667 | 17 | 611 | `SystemServerTiming` | `MakeLockSettingsServiceReady` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.security.FileIntegrityService` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.pm.Installer` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.os.DeviceIdentifiersPolicyService` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.flags.FeatureFlagsService` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.uri.UriGrantsManagerService$Lifecycle` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.powerstats.PowerStatsService` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.permission.access.AccessCheckingService` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.wm.ActivityTaskManagerService$Lifecycle` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.am.ActivityManagerService$Lifecycle` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.pm.DataLoaderManagerService` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.power.PowerManagerService` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.power.ThermalManagerService` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.recoverysystem.RecoverySystemService$Lifecycle` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.lights.LightsService` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.display.DisplayManagerService` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.pm.verify.domain.DomainVerificationService` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.pm.PackageInstallerService$Lifecycle` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.pm.UserManagerService$LifeCycle` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.om.OverlayManagerService` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.resources.ResourcesManagerService` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.sensorprivacy.SensorPrivacyService` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.sensors.SensorService` |
| 15.667 | 15.667 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.SystemConfigService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.BatteryService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.usage.UsageStatsService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.webkit.WebViewUpdateService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.CachedDeviceStateService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.BinderCallsStatsService$LifeCycle` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.LooperStatsService$Lifecycle` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.rollback.RollbackManagerService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.os.NativeTombstoneManagerService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.os.BugreportManagerService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.gpu.GpuService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.security.rkp.RemoteProvisioningService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.cpu.CpuMonitorService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.security.KeyChainSystemService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.BinaryTransparencyService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.telecom.TelecomLoaderService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.accounts.AccountManagerService$Lifecycle` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.content.ContentService$Lifecycle` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.deviceconfig.DeviceConfigInit$Lifecycle` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.DropBoxManagerService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.ecm.EnhancedConfirmationService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.power.hint.HintManagerService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.role.RoleService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.vibrator.VibratorManagerService$Lifecycle` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.alarm.AlarmManagerService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.devicestate.DeviceStateManagerService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.camera.CameraServiceProxy` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.bluetooth.BluetoothService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.connectivity.IpConnectivityMetrics` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.net.watchlist.NetworkWatchlistService$Lifecycle` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.pinner.PinnerService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.integrity.AppIntegrityManagerService` |
| 15.668 | 15.668 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.logcat.LogcatManagerService` |
| 15.670 | 15.670 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.inputmethod.InputMethodManagerService$Lifecycle` |
| 15.671 | 15.671 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.accessibility.AccessibilityManagerService$Lifecycle` |
| 15.671 | 15.671 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.StorageManagerService$Lifecycle` |
| 15.673 | 15.673 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.usage.StorageStatsService$Lifecycle` |
| 15.673 | 15.673 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.UiModeManagerService` |
| 15.673 | 15.673 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.locales.LocaleManagerService` |
| 15.673 | 15.673 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.grammaticalinflection.GrammaticalInflectionService` |
| 15.673 | 15.673 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.apphibernation.AppHibernationService` |
| 15.673 | 15.673 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.locksettings.LockSettingsService$Lifecycle` |
| 15.673 | 15.673 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.testharness.TestHarnessModeService` |
| 15.673 | 15.673 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.DeviceIdleController` |
| 15.674 | 15.675 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.devicepolicy.DevicePolicyManagerService$Lifecycle` |
| 15.675 | 15.675 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.texttospeech.TextToSpeechManagerService` |
| 15.675 | 15.675 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.wearable.WearableSensingManagerService` |
| 15.675 | 15.675 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.ondeviceintelligence.OnDeviceIntelligenceManagerService` |
| 15.676 | 15.676 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.speech.SpeechRecognitionManagerService` |
| 15.675 | 15.676 | 1 | 704 | `SystemServerTimingAsync` | `InitThreadPoolExec:DevicePolicyManager` |
| 15.676 | 15.676 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.graphics.fonts.FontManagerService$Lifecycle` |
| 15.676 | 15.676 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.textservices.TextServicesManagerService$Lifecycle` |
| 15.676 | 15.676 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.textclassifier.TextClassificationManagerService$Lifecycle` |
| 15.676 | 15.676 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.NetworkScoreService$Lifecycle` |
| 15.677 | 15.677 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.NetworkStatsServiceInitializer` |
| 15.677 | 15.677 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.wifi.WifiService` |
| 15.677 | 15.677 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.wifi.scanner.WifiScanningService` |
| 15.677 | 15.677 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.wifi.p2p.WifiP2pService` |
| 15.677 | 15.677 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.ConnectivityServiceInitializer` |
| 15.677 | 15.677 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.ConnectivityServiceInitializerB` |
| 15.677 | 15.677 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.notification.NotificationManagerService` |
| 15.677 | 15.677 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.storage.DeviceStorageMonitorService` |
| 15.678 | 15.678 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.timedetector.TimeDetectorService$Lifecycle` |
| 15.678 | 15.678 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.location.LocationManagerService$Lifecycle` |
| 15.678 | 15.678 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.timezonedetector.TimeZoneDetectorService$Lifecycle` |
| 15.678 | 15.678 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.location.altitude.AltitudeService$Lifecycle` |
| 15.678 | 15.678 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.timezonedetector.location.LocationTimeZoneManagerService$Lifecycle` |
| 15.678 | 15.678 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.search.SearchManagerService$Lifecycle` |
| 15.678 | 15.679 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.wallpaper.WallpaperManagerService$Lifecycle` |
| 15.679 | 15.679 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.audio.AudioService$Lifecycle` |
| 15.679 | 15.679 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.soundtrigger_middleware.SoundTriggerMiddlewareService$Lifecycle` |
| 15.679 | 15.679 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.DockObserver` |
| 15.679 | 15.679 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.midi.MidiService$Lifecycle` |
| 15.679 | 15.679 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.adb.AdbService$Lifecycle` |
| 15.679 | 15.679 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.usb.UsbService$Lifecycle` |
| 15.679 | 15.679 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.SerialService$Lifecycle` |
| 15.679 | 15.679 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.twilight.TwilightService` |
| 15.679 | 15.679 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.display.color.ColorDisplayService` |
| 15.679 | 15.679 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.job.JobSchedulerService` |
| 15.679 | 15.680 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.soundtrigger.SoundTriggerService` |
| 15.680 | 15.680 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.trust.TrustManagerService` |
| 15.680 | 15.680 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.backup.BackupManagerService$Lifecycle` |
| 15.680 | 15.680 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.appwidget.AppWidgetService` |
| 15.680 | 15.680 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.voiceinteraction.VoiceInteractionManagerService` |
| 15.680 | 15.680 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.GestureLauncherService` |
| 15.680 | 15.680 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.SensorNotificationService` |
| 15.680 | 15.680 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.emergency.EmergencyAffordanceService` |
| 15.680 | 15.680 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.blob.BlobStoreManagerService` |
| 15.680 | 15.680 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.dreams.DreamManagerService` |
| 15.680 | 15.680 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.print.PrintManagerService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.security.AttestationVerificationManagerService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.companion.CompanionDeviceManagerService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.companion.virtual.VirtualDeviceManagerService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.restrictions.RestrictionsManagerService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.media.MediaSessionService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.media.MediaResourceMonitorService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.biometrics.sensors.fingerprint.FingerprintService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.biometrics.BiometricService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.biometrics.AuthService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.security.authenticationpolicy.AuthenticationPolicyService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.pm.ShortcutService$Lifecycle` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.pm.LauncherAppsService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.pm.CrossProfileAppsService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.people.PeopleService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.media.metrics.MediaMetricsManagerService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.pm.BackgroundInstallControlService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.media.projection.MediaProjectionManagerService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.slice.SliceManagerService$Lifecycle` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.stats.StatsCompanion$Lifecycle` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.scheduling.RebootReadinessManagerService$Lifecycle` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.stats.pull.StatsPullAtomService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.stats.bootstrap.StatsBootstrapAtomService$Lifecycle` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.incident.IncidentCompanionService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.sdksandbox.SdkSandboxManagerService$Lifecycle` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.adservices.AdServicesManagerService$Lifecycle` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.ondevicepersonalization.OnDevicePersonalizationSystemService$Lifecycle` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_android.os.profiling.ProfilingService$Lifecycle` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.MmsServiceBroker` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.autofill.AutofillManagerService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.credentials.CredentialManagerService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.clipboard.ClipboardService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.appbinding.AppBindingService$Lifecycle` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_480_com.android.server.tracing.TracingServiceProxy` |
| 15.667 | 15.681 | 14 | 611 | `SystemServerTiming` | `OnBootPhase_480` |
| 15.667 | 15.681 | 14 | 611 | `SystemServerTiming` | `StartBootPhaseLockSettingsReady` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `CommunalProfileInitializer.removeCommunalProfileIfPresent` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.security.FileIntegrityService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.pm.Installer` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.os.DeviceIdentifiersPolicyService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.flags.FeatureFlagsService` |
| 15.681 | 15.681 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.uri.UriGrantsManagerService$Lifecycle` |
| 15.681 | 15.683 | 2 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.powerstats.PowerStatsService` |
| 15.686 | 15.686 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.permission.access.AccessCheckingService` |
| 15.686 | 15.686 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.wm.ActivityTaskManagerService$Lifecycle` |
| 15.686 | 15.689 | 3 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.am.ActivityManagerService$Lifecycle` |
| 15.690 | 15.690 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.pm.DataLoaderManagerService` |
| 15.690 | 15.701 | 11 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.power.PowerManagerService` |
| 15.701 | 15.701 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.power.ThermalManagerService` |
| 15.701 | 15.701 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.recoverysystem.RecoverySystemService$Lifecycle` |
| 15.701 | 15.701 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.lights.LightsService` |
| 15.701 | 15.701 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.display.DisplayManagerService` |
| 15.701 | 15.701 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.pm.verify.domain.DomainVerificationService` |
| 15.701 | 15.701 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.pm.PackageInstallerService$Lifecycle` |
| 15.701 | 15.701 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.pm.UserManagerService$LifeCycle` |
| 15.701 | 15.701 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.om.OverlayManagerService` |
| 15.701 | 15.701 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.resources.ResourcesManagerService` |
| 15.701 | 15.704 | 3 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.sensorprivacy.SensorPrivacyService` |
| 15.704 | 15.704 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.sensors.SensorService` |
| 15.704 | 15.704 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.SystemConfigService` |
| 15.704 | 15.704 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.BatteryService` |
| 15.704 | 15.718 | 14 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.usage.UsageStatsService` |
| 15.718 | 15.718 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.webkit.WebViewUpdateService` |
| 15.718 | 15.718 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.CachedDeviceStateService` |
| 15.718 | 15.719 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.BinderCallsStatsService$LifeCycle` |
| 15.719 | 15.719 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.LooperStatsService$Lifecycle` |
| 15.719 | 15.719 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.rollback.RollbackManagerService` |
| 15.719 | 15.719 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.os.NativeTombstoneManagerService` |
| 15.719 | 15.719 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.os.BugreportManagerService` |
| 15.719 | 15.719 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.gpu.GpuService` |
| 15.719 | 15.719 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.security.rkp.RemoteProvisioningService` |
| 15.719 | 15.719 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.cpu.CpuMonitorService` |
| 15.719 | 15.719 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.security.KeyChainSystemService` |
| 15.719 | 15.719 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.BinaryTransparencyService` |
| 15.719 | 15.719 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.telecom.TelecomLoaderService` |
| 15.719 | 15.719 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.accounts.AccountManagerService$Lifecycle` |
| 15.719 | 15.719 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.content.ContentService$Lifecycle` |
| 15.719 | 15.719 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.deviceconfig.DeviceConfigInit$Lifecycle` |
| 15.719 | 15.719 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.DropBoxManagerService` |
| 15.719 | 15.719 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.ecm.EnhancedConfirmationService` |
| 15.719 | 15.719 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.power.hint.HintManagerService` |
| 15.719 | 15.719 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.role.RoleService` |
| 15.719 | 15.720 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.vibrator.VibratorManagerService$Lifecycle` |
| 15.720 | 15.724 | 4 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.alarm.AlarmManagerService` |
| 15.725 | 15.725 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.devicestate.DeviceStateManagerService` |
| 15.725 | 15.725 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.camera.CameraServiceProxy` |
| 15.725 | 15.727 | 2 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.bluetooth.BluetoothService` |
| 15.727 | 15.728 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.connectivity.IpConnectivityMetrics` |
| 15.728 | 15.728 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.net.watchlist.NetworkWatchlistService$Lifecycle` |
| 15.728 | 15.728 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.pinner.PinnerService` |
| 15.728 | 15.728 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.integrity.AppIntegrityManagerService` |
| 15.728 | 15.728 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.logcat.LogcatManagerService` |
| 15.728 | 15.728 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.inputmethod.InputMethodManagerService$Lifecycle` |
| 15.728 | 15.728 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.accessibility.AccessibilityManagerService$Lifecycle` |
| 15.728 | 15.728 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.StorageManagerService$Lifecycle` |
| 15.728 | 15.728 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.usage.StorageStatsService$Lifecycle` |
| 15.728 | 15.732 | 4 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.UiModeManagerService` |
| 15.732 | 15.732 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.locales.LocaleManagerService` |
| 15.732 | 15.732 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.grammaticalinflection.GrammaticalInflectionService` |
| 15.732 | 15.732 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.apphibernation.AppHibernationService` |
| 15.732 | 15.732 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.locksettings.LockSettingsService$Lifecycle` |
| 15.732 | 15.732 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.testharness.TestHarnessModeService` |
| 15.732 | 15.735 | 3 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.DeviceIdleController` |
| 15.735 | 15.735 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.devicepolicy.DevicePolicyManagerService$Lifecycle` |
| 15.735 | 15.735 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.texttospeech.TextToSpeechManagerService` |
| 15.735 | 15.735 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.wearable.WearableSensingManagerService` |
| 15.735 | 15.735 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.ondeviceintelligence.OnDeviceIntelligenceManagerService` |
| 15.735 | 15.735 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.speech.SpeechRecognitionManagerService` |
| 15.735 | 15.735 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.graphics.fonts.FontManagerService$Lifecycle` |
| 15.736 | 15.736 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.textservices.TextServicesManagerService$Lifecycle` |
| 15.736 | 15.736 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.textclassifier.TextClassificationManagerService$Lifecycle` |
| 15.736 | 15.736 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.NetworkScoreService$Lifecycle` |
| 15.736 | 15.736 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.NetworkStatsServiceInitializer` |
| 15.736 | 15.736 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.wifi.WifiService` |
| 15.736 | 15.736 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.wifi.scanner.WifiScanningService` |
| 15.736 | 15.738 | 2 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.wifi.p2p.WifiP2pService` |
| 15.738 | 15.748 | 10 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.ConnectivityServiceInitializer` |
| 15.748 | 15.748 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.ConnectivityServiceInitializerB` |
| 15.752 | 15.754 | 2 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.notification.NotificationManagerService` |
| 15.754 | 15.754 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.storage.DeviceStorageMonitorService` |
| 15.754 | 15.754 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.timedetector.TimeDetectorService$Lifecycle` |
| 15.754 | 15.757 | 3 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.location.LocationManagerService$Lifecycle` |
| 15.757 | 15.757 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.timezonedetector.TimeZoneDetectorService$Lifecycle` |
| 15.757 | 15.757 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.location.altitude.AltitudeService$Lifecycle` |
| 15.757 | 15.757 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.timezonedetector.location.LocationTimeZoneManagerService$Lifecycle` |
| 15.757 | 15.757 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.search.SearchManagerService$Lifecycle` |
| 15.757 | 15.758 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.wallpaper.WallpaperManagerService$Lifecycle` |
| 15.758 | 15.758 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.audio.AudioService$Lifecycle` |
| 15.758 | 15.758 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.soundtrigger_middleware.SoundTriggerMiddlewareService$Lifecycle` |
| 15.758 | 15.758 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.DockObserver` |
| 15.758 | 15.758 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.midi.MidiService$Lifecycle` |
| 15.758 | 15.758 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.adb.AdbService$Lifecycle` |
| 15.758 | 15.758 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.usb.UsbService$Lifecycle` |
| 15.758 | 15.758 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.SerialService$Lifecycle` |
| 15.758 | 15.758 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.twilight.TwilightService` |
| 15.758 | 15.758 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.display.color.ColorDisplayService` |
| 15.758 | 15.761 | 3 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.job.JobSchedulerService` |
| 15.761 | 15.761 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.soundtrigger.SoundTriggerService` |
| 15.761 | 15.768 | 7 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.trust.TrustManagerService` |
| 15.768 | 15.768 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.backup.BackupManagerService$Lifecycle` |
| 15.768 | 15.768 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.appwidget.AppWidgetService` |
| 15.768 | 15.768 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.voiceinteraction.VoiceInteractionManagerService` |
| 15.768 | 15.768 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.GestureLauncherService` |
| 15.768 | 15.768 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.SensorNotificationService` |
| 15.768 | 15.768 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.emergency.EmergencyAffordanceService` |
| 15.768 | 15.768 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.blob.BlobStoreManagerService` |
| 15.768 | 15.768 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.dreams.DreamManagerService` |
| 15.768 | 15.768 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.print.PrintManagerService` |
| 15.768 | 15.768 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.security.AttestationVerificationManagerService` |
| 15.768 | 15.768 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.companion.CompanionDeviceManagerService` |
| 15.768 | 15.768 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.companion.virtual.VirtualDeviceManagerService` |
| 15.768 | 15.768 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.restrictions.RestrictionsManagerService` |
| 15.768 | 15.768 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.media.MediaSessionService` |
| 15.768 | 15.768 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.media.MediaResourceMonitorService` |
| 15.768 | 15.768 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.biometrics.sensors.fingerprint.FingerprintService` |
| 15.768 | 15.768 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.biometrics.BiometricService` |
| 15.768 | 15.768 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.biometrics.AuthService` |
| 15.768 | 15.770 | 2 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.security.authenticationpolicy.AuthenticationPolicyService` |
| 15.770 | 15.770 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.pm.ShortcutService$Lifecycle` |
| 15.770 | 15.770 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.pm.LauncherAppsService` |
| 15.770 | 15.770 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.pm.CrossProfileAppsService` |
| 15.770 | 15.770 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.people.PeopleService` |
| 15.770 | 15.770 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.media.metrics.MediaMetricsManagerService` |
| 15.770 | 15.770 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.pm.BackgroundInstallControlService` |
| 15.770 | 15.770 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.media.projection.MediaProjectionManagerService` |
| 15.770 | 15.770 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.slice.SliceManagerService$Lifecycle` |
| 15.770 | 15.770 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.stats.StatsCompanion$Lifecycle` |
| 15.770 | 15.770 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.scheduling.RebootReadinessManagerService$Lifecycle` |
| 15.770 | 15.771 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.stats.pull.StatsPullAtomService` |
| 15.771 | 15.771 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.stats.bootstrap.StatsBootstrapAtomService$Lifecycle` |
| 15.771 | 15.771 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.incident.IncidentCompanionService` |
| 15.771 | 15.771 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.sdksandbox.SdkSandboxManagerService$Lifecycle` |
| 15.771 | 15.771 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.adservices.AdServicesManagerService$Lifecycle` |
| 15.771 | 15.771 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.ondevicepersonalization.OnDevicePersonalizationSystemService$Lifecycle` |
| 15.771 | 15.771 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_android.os.profiling.ProfilingService$Lifecycle` |
| 15.771 | 15.771 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.MmsServiceBroker` |
| 15.771 | 15.771 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.autofill.AutofillManagerService` |
| 15.771 | 15.771 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.credentials.CredentialManagerService` |
| 15.771 | 15.771 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.clipboard.ClipboardService` |
| 15.771 | 15.771 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.appbinding.AppBindingService$Lifecycle` |
| 15.771 | 15.771 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_500_com.android.server.tracing.TracingServiceProxy` |
| 15.681 | 15.771 | 90 | 611 | `SystemServerTiming` | `OnBootPhase_500` |
| 15.681 | 15.771 | 90 | 611 | `SystemServerTiming` | `StartBootPhaseSystemServicesReady` |
| 15.771 | 15.775 | 4 | 611 | `SystemServerTiming` | `MakeWindowManagerServiceReady` |
| 15.775 | 15.775 | 0 | 611 | `SystemServerTiming` | `RegisterLogMteState` |
| 15.775 | 15.780 | 5 | 611 | `SystemServerTiming` | `StartPermissionPolicyService` |
| 15.780 | 15.825 | 45 | 611 | `SystemServerTiming` | `MakePackageManagerServiceReady` |
| 15.825 | 15.826 | 1 | 611 | `SystemServerTiming` | `StartCrashRecoveryModule` |
| 15.826 | 15.834 | 8 | 611 | `SystemServerTiming` | `MakeDisplayManagerServiceReady` |
| 15.834 | 15.834 | 0 | 611 | `SystemServerTiming` | `StartDeviceSpecificServices` |
| 15.834 | 15.835 | 1 | 611 | `SystemServerTiming` | `GameManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.security.FileIntegrityService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.pm.Installer` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.os.DeviceIdentifiersPolicyService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.flags.FeatureFlagsService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.uri.UriGrantsManagerService$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.powerstats.PowerStatsService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.permission.access.AccessCheckingService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.wm.ActivityTaskManagerService$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.am.ActivityManagerService$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.pm.DataLoaderManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.power.PowerManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.power.ThermalManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.recoverysystem.RecoverySystemService$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.lights.LightsService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.display.DisplayManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.pm.verify.domain.DomainVerificationService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.pm.PackageInstallerService$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.pm.UserManagerService$LifeCycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.om.OverlayManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.resources.ResourcesManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.sensorprivacy.SensorPrivacyService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.sensors.SensorService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.SystemConfigService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.BatteryService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.usage.UsageStatsService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.webkit.WebViewUpdateService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.CachedDeviceStateService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.BinderCallsStatsService$LifeCycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.LooperStatsService$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.rollback.RollbackManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.os.NativeTombstoneManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.os.BugreportManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.gpu.GpuService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.security.rkp.RemoteProvisioningService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.cpu.CpuMonitorService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.security.KeyChainSystemService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.BinaryTransparencyService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.telecom.TelecomLoaderService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.accounts.AccountManagerService$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.content.ContentService$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.deviceconfig.DeviceConfigInit$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.DropBoxManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.ecm.EnhancedConfirmationService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.power.hint.HintManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.role.RoleService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.vibrator.VibratorManagerService$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.alarm.AlarmManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.devicestate.DeviceStateManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.camera.CameraServiceProxy` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.bluetooth.BluetoothService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.connectivity.IpConnectivityMetrics` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.net.watchlist.NetworkWatchlistService$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.pinner.PinnerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.integrity.AppIntegrityManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.logcat.LogcatManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.inputmethod.InputMethodManagerService$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.accessibility.AccessibilityManagerService$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.StorageManagerService$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.usage.StorageStatsService$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.UiModeManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.locales.LocaleManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.grammaticalinflection.GrammaticalInflectionService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.apphibernation.AppHibernationService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.locksettings.LockSettingsService$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.testharness.TestHarnessModeService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.DeviceIdleController` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.devicepolicy.DevicePolicyManagerService$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.texttospeech.TextToSpeechManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.wearable.WearableSensingManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.ondeviceintelligence.OnDeviceIntelligenceManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.speech.SpeechRecognitionManagerService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.graphics.fonts.FontManagerService$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.textservices.TextServicesManagerService$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.textclassifier.TextClassificationManagerService$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.NetworkScoreService$Lifecycle` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.NetworkStatsServiceInitializer` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.wifi.WifiService` |
| 15.836 | 15.836 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.wifi.scanner.WifiScanningService` |
| 15.837 | 15.837 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.wifi.p2p.WifiP2pService` |
| 15.837 | 15.837 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.ConnectivityServiceInitializer` |
| 15.837 | 15.837 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.ConnectivityServiceInitializerB` |
| 15.837 | 15.839 | 2 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.notification.NotificationManagerService` |
| 15.839 | 15.839 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.storage.DeviceStorageMonitorService` |
| 15.839 | 15.839 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.timedetector.TimeDetectorService$Lifecycle` |
| 15.839 | 15.839 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.location.LocationManagerService$Lifecycle` |
| 15.839 | 15.839 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.timezonedetector.TimeZoneDetectorService$Lifecycle` |
| 15.839 | 15.839 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.location.altitude.AltitudeService$Lifecycle` |
| 15.839 | 15.839 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.timezonedetector.location.LocationTimeZoneManagerService$Lifecycle` |
| 15.839 | 15.839 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.search.SearchManagerService$Lifecycle` |
| 15.839 | 15.839 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.wallpaper.WallpaperManagerService$Lifecycle` |
| 15.839 | 15.839 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.audio.AudioService$Lifecycle` |
| 15.839 | 15.839 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.soundtrigger_middleware.SoundTriggerMiddlewareService$Lifecycle` |
| 15.839 | 15.839 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.DockObserver` |
| 15.839 | 15.839 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.midi.MidiService$Lifecycle` |
| 15.839 | 15.839 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.adb.AdbService$Lifecycle` |
| 15.839 | 15.839 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.usb.UsbService$Lifecycle` |
| 15.839 | 15.839 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.SerialService$Lifecycle` |
| 15.839 | 15.839 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.twilight.TwilightService` |
| 15.839 | 15.839 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.display.color.ColorDisplayService` |
| 15.839 | 15.839 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.job.JobSchedulerService` |
| 15.839 | 15.840 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.soundtrigger.SoundTriggerService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.trust.TrustManagerService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.backup.BackupManagerService$Lifecycle` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.appwidget.AppWidgetService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.voiceinteraction.VoiceInteractionManagerService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.GestureLauncherService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.SensorNotificationService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.emergency.EmergencyAffordanceService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.blob.BlobStoreManagerService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.dreams.DreamManagerService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.print.PrintManagerService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.security.AttestationVerificationManagerService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.companion.CompanionDeviceManagerService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.companion.virtual.VirtualDeviceManagerService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.restrictions.RestrictionsManagerService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.media.MediaSessionService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.media.MediaResourceMonitorService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.biometrics.sensors.fingerprint.FingerprintService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.biometrics.BiometricService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.biometrics.AuthService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.security.authenticationpolicy.AuthenticationPolicyService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.pm.ShortcutService$Lifecycle` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.pm.LauncherAppsService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.pm.CrossProfileAppsService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.people.PeopleService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.media.metrics.MediaMetricsManagerService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.pm.BackgroundInstallControlService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.media.projection.MediaProjectionManagerService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.slice.SliceManagerService$Lifecycle` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.stats.StatsCompanion$Lifecycle` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.scheduling.RebootReadinessManagerService$Lifecycle` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.stats.pull.StatsPullAtomService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.stats.bootstrap.StatsBootstrapAtomService$Lifecycle` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.incident.IncidentCompanionService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.sdksandbox.SdkSandboxManagerService$Lifecycle` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.adservices.AdServicesManagerService$Lifecycle` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.ondevicepersonalization.OnDevicePersonalizationSystemService$Lifecycle` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_android.os.profiling.ProfilingService$Lifecycle` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.MmsServiceBroker` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.autofill.AutofillManagerService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.credentials.CredentialManagerService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.clipboard.ClipboardService` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.appbinding.AppBindingService$Lifecycle` |
| 15.840 | 15.840 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.tracing.TracingServiceProxy` |
| 15.840 | 15.841 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.policy.PermissionPolicyService` |
| 15.841 | 15.841 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.pm.StagingManager$Lifecycle` |
| 15.841 | 15.841 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.crashrecovery.CrashRecoveryModule$Lifecycle` |
| 15.841 | 15.841 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_520_com.android.server.app.GameManagerService$Lifecycle` |
| 15.836 | 15.841 | 5 | 611 | `SystemServerTiming` | `OnBootPhase_520` |
| 15.836 | 15.841 | 5 | 611 | `SystemServerTiming` | `StartBootPhaseDeviceSpecificServicesReady` |
| 15.841 | 15.845 | 4 | 611 | `SystemServerTiming` | `StartSafetyCenterService` |
| 15.845 | 15.848 | 3 | 611 | `SystemServerTiming` | `AppSearchModule` |
| 15.848 | 15.849 | 1 | 611 | `SystemServerTiming` | `StartMediaCommunicationService` |
| 15.849 | 15.850 | 1 | 611 | `SystemServerTiming` | `AppCompatOverridesService` |
| 15.850 | 15.855 | 5 | 611 | `SystemServerTiming` | `HealthConnectManagerService` |
| 15.855 | 15.856 | 1 | 611 | `SystemServerTiming` | `DeviceLockService` |
| 15.856 | 15.856 | 0 | 611 | `SystemServerTiming` | `StartSensitiveContentProtectionManager` |
| 15.856 | 15.866 | 10 | 611 | `SystemServerTiming` | `controllersReady` |
| 15.869 | 15.869 | 0 | 611 | `SystemServerTiming` | `killProcesses` |
| 15.869 | 15.869 | 0 | 611 | `SystemServerTiming` | `updateTopComponentForFactoryTest` |
| 15.869 | 15.869 | 0 | 611 | `SystemServerTiming` | `registerActivityLaunchObserver` |
| 15.869 | 15.870 | 1 | 611 | `SystemServerTiming` | `watchDeviceProvisioning` |
| 15.870 | 15.872 | 2 | 611 | `SystemServerTiming` | `retrieveSettings` |
| 15.872 | 15.872 | 0 | 611 | `SystemServerTiming` | `Ugm.onSystemReady` |
| 15.872 | 15.872 | 0 | 611 | `SystemServerTiming` | `updateForceBackgroundCheck` |
| 15.872 | 15.872 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.security.FileIntegrityService` |
| 15.873 | 15.873 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.pm.Installer` |
| 15.873 | 15.873 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.os.DeviceIdentifiersPolicyService` |
| 15.873 | 15.873 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.flags.FeatureFlagsService` |
| 15.873 | 15.873 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.uri.UriGrantsManagerService$Lifecycle` |
| 15.873 | 15.873 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.powerstats.PowerStatsService` |
| 15.873 | 15.873 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.permission.access.AccessCheckingService` |
| 15.873 | 15.873 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.wm.ActivityTaskManagerService$Lifecycle` |
| 15.873 | 15.873 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.am.ActivityManagerService$Lifecycle` |
| 15.873 | 15.873 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.pm.DataLoaderManagerService` |
| 15.873 | 15.873 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.power.PowerManagerService` |
| 15.873 | 15.878 | 5 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.power.ThermalManagerService` |
| 15.878 | 15.878 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.recoverysystem.RecoverySystemService$Lifecycle` |
| 15.878 | 15.878 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.lights.LightsService` |
| 15.878 | 15.878 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.display.DisplayManagerService` |
| 15.878 | 15.878 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.pm.verify.domain.DomainVerificationService` |
| 15.878 | 15.878 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.pm.PackageInstallerService$Lifecycle` |
| 15.878 | 15.878 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.pm.UserManagerService$LifeCycle` |
| 15.878 | 15.878 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.om.OverlayManagerService` |
| 15.878 | 15.878 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.resources.ResourcesManagerService` |
| 15.878 | 15.878 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.sensorprivacy.SensorPrivacyService` |
| 15.878 | 15.878 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.sensors.SensorService` |
| 15.878 | 15.878 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.SystemConfigService` |
| 15.878 | 15.878 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.BatteryService` |
| 15.878 | 15.878 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.usage.UsageStatsService` |
| 15.878 | 15.878 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.webkit.WebViewUpdateService` |
| 15.878 | 15.878 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.CachedDeviceStateService` |
| 15.878 | 15.878 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.BinderCallsStatsService$LifeCycle` |
| 15.878 | 15.878 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.LooperStatsService$Lifecycle` |
| 15.878 | 15.878 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.rollback.RollbackManagerService` |
| 15.878 | 15.879 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.os.NativeTombstoneManagerService` |
| 15.879 | 15.879 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.os.BugreportManagerService` |
| 15.879 | 15.879 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.gpu.GpuService` |
| 15.879 | 15.879 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.security.rkp.RemoteProvisioningService` |
| 15.879 | 15.879 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.cpu.CpuMonitorService` |
| 15.879 | 15.879 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.security.KeyChainSystemService` |
| 15.879 | 15.879 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.BinaryTransparencyService` |
| 15.879 | 15.880 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.telecom.TelecomLoaderService` |
| 15.880 | 15.880 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.accounts.AccountManagerService$Lifecycle` |
| 15.880 | 15.880 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.content.ContentService$Lifecycle` |
| 15.880 | 15.880 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.deviceconfig.DeviceConfigInit$Lifecycle` |
| 15.880 | 15.880 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.DropBoxManagerService` |
| 15.880 | 15.880 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.ecm.EnhancedConfirmationService` |
| 15.880 | 15.880 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.power.hint.HintManagerService` |
| 15.880 | 15.880 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.role.RoleService` |
| 15.880 | 15.880 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.vibrator.VibratorManagerService$Lifecycle` |
| 15.880 | 15.880 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.alarm.AlarmManagerService` |
| 15.880 | 15.880 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.devicestate.DeviceStateManagerService` |
| 15.880 | 15.880 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.camera.CameraServiceProxy` |
| 15.880 | 15.880 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.bluetooth.BluetoothService` |
| 15.880 | 15.880 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.connectivity.IpConnectivityMetrics` |
| 15.880 | 15.881 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.net.watchlist.NetworkWatchlistService$Lifecycle` |
| 15.881 | 15.881 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.pinner.PinnerService` |
| 15.881 | 15.881 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.integrity.AppIntegrityManagerService` |
| 15.881 | 15.881 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.logcat.LogcatManagerService` |
| 15.881 | 15.907 | 26 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.inputmethod.InputMethodManagerService$Lifecycle` |
| 15.907 | 15.907 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.accessibility.AccessibilityManagerService$Lifecycle` |
| 15.907 | 15.907 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.StorageManagerService$Lifecycle` |
| 15.907 | 15.907 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.usage.StorageStatsService$Lifecycle` |
| 15.907 | 15.907 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.UiModeManagerService` |
| 15.907 | 15.907 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.locales.LocaleManagerService` |
| 15.907 | 15.907 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.grammaticalinflection.GrammaticalInflectionService` |
| 15.907 | 15.907 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.apphibernation.AppHibernationService` |
| 15.907 | 15.910 | 3 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.locksettings.LockSettingsService$Lifecycle` |
| 15.910 | 15.910 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.testharness.TestHarnessModeService` |
| 15.910 | 15.910 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.DeviceIdleController` |
| 15.910 | 15.916 | 6 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.devicepolicy.DevicePolicyManagerService$Lifecycle` |
| 15.916 | 15.916 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.texttospeech.TextToSpeechManagerService` |
| 15.917 | 15.917 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.wearable.WearableSensingManagerService` |
| 15.917 | 15.917 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.ondeviceintelligence.OnDeviceIntelligenceManagerService` |
| 15.917 | 15.917 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.speech.SpeechRecognitionManagerService` |
| 15.917 | 15.917 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.graphics.fonts.FontManagerService$Lifecycle` |
| 15.917 | 15.917 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.textservices.TextServicesManagerService$Lifecycle` |
| 15.917 | 15.917 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.textclassifier.TextClassificationManagerService$Lifecycle` |
| 15.917 | 15.917 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.NetworkScoreService$Lifecycle` |
| 15.917 | 15.935 | 18 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.NetworkStatsServiceInitializer` |
| 15.935 | 15.935 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.wifi.WifiService` |
| 15.935 | 15.935 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.wifi.scanner.WifiScanningService` |
| 15.935 | 15.935 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.wifi.p2p.WifiP2pService` |
| 15.935 | 15.935 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.ConnectivityServiceInitializer` |
| 15.935 | 15.937 | 2 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.ConnectivityServiceInitializerB` |
| 15.937 | 15.937 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.notification.NotificationManagerService` |
| 15.937 | 15.937 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.storage.DeviceStorageMonitorService` |
| 15.937 | 15.937 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.timedetector.TimeDetectorService$Lifecycle` |
| 15.937 | 15.937 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.location.LocationManagerService$Lifecycle` |
| 15.937 | 15.937 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.timezonedetector.TimeZoneDetectorService$Lifecycle` |
| 15.937 | 15.937 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.location.altitude.AltitudeService$Lifecycle` |
| 15.937 | 15.937 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.timezonedetector.location.LocationTimeZoneManagerService$Lifecycle` |
| 15.937 | 15.937 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.search.SearchManagerService$Lifecycle` |
| 15.937 | 15.939 | 2 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.wallpaper.WallpaperManagerService$Lifecycle` |
| 15.940 | 15.940 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.audio.AudioService$Lifecycle` |
| 15.940 | 15.940 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.soundtrigger_middleware.SoundTriggerMiddlewareService$Lifecycle` |
| 15.940 | 15.940 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.DockObserver` |
| 15.940 | 15.940 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.midi.MidiService$Lifecycle` |
| 15.940 | 15.941 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.adb.AdbService$Lifecycle` |
| 15.941 | 15.941 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.usb.UsbService$Lifecycle` |
| 15.941 | 15.941 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.SerialService$Lifecycle` |
| 15.941 | 15.941 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.twilight.TwilightService` |
| 15.941 | 15.941 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.display.color.ColorDisplayService` |
| 15.941 | 15.941 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.job.JobSchedulerService` |
| 15.941 | 15.941 | 0 | 736 | `SystemServerTimingAsync` | `InitThreadPoolExec:UsbService$Lifecycle#onBootPhase` |
| 15.941 | 15.942 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.soundtrigger.SoundTriggerService` |
| 15.942 | 15.942 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.trust.TrustManagerService` |
| 15.942 | 15.942 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.backup.BackupManagerService$Lifecycle` |
| 15.942 | 15.942 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.appwidget.AppWidgetService` |
| 15.942 | 15.942 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.voiceinteraction.VoiceInteractionManagerService` |
| 15.942 | 15.942 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.GestureLauncherService` |
| 15.942 | 15.942 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.SensorNotificationService` |
| 15.942 | 15.942 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.emergency.EmergencyAffordanceService` |
| 15.942 | 15.943 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.blob.BlobStoreManagerService` |
| 15.946 | 15.946 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.dreams.DreamManagerService` |
| 15.946 | 15.946 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.print.PrintManagerService` |
| 15.946 | 15.946 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.security.AttestationVerificationManagerService` |
| 15.946 | 15.946 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.companion.CompanionDeviceManagerService` |
| 15.946 | 15.946 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.companion.virtual.VirtualDeviceManagerService` |
| 15.946 | 15.946 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.restrictions.RestrictionsManagerService` |
| 15.946 | 15.946 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.media.MediaSessionService` |
| 15.946 | 15.946 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.media.MediaResourceMonitorService` |
| 15.946 | 15.946 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.biometrics.sensors.fingerprint.FingerprintService` |
| 15.946 | 15.946 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.biometrics.BiometricService` |
| 15.946 | 15.946 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.biometrics.AuthService` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.security.authenticationpolicy.AuthenticationPolicyService` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.pm.ShortcutService$Lifecycle` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.pm.LauncherAppsService` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.pm.CrossProfileAppsService` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.people.PeopleService` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.media.metrics.MediaMetricsManagerService` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.pm.BackgroundInstallControlService` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.media.projection.MediaProjectionManagerService` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.slice.SliceManagerService$Lifecycle` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.stats.StatsCompanion$Lifecycle` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.scheduling.RebootReadinessManagerService$Lifecycle` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.stats.pull.StatsPullAtomService` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.stats.bootstrap.StatsBootstrapAtomService$Lifecycle` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.incident.IncidentCompanionService` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.sdksandbox.SdkSandboxManagerService$Lifecycle` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.adservices.AdServicesManagerService$Lifecycle` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.ondevicepersonalization.OnDevicePersonalizationSystemService$Lifecycle` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_android.os.profiling.ProfilingService$Lifecycle` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.MmsServiceBroker` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.autofill.AutofillManagerService` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.credentials.CredentialManagerService` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.clipboard.ClipboardService` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.appbinding.AppBindingService$Lifecycle` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.tracing.TracingServiceProxy` |
| 15.947 | 15.947 | 0 | 611 | `SystemServerTiming` | `Permission_grant_default_permissions-0` |
| 15.948 | 15.954 | 6 | 611 | `SystemServerTiming` | `Permission_synchronize_addPackages-0` |
| 15.954 | 15.957 | 3 | 611 | `SystemServerTiming` | `Permission_syncPackages-0` |
| 15.947 | 15.957 | 10 | 611 | `SystemServerTiming` | `Permission_synchronize_permissions-0` |
| 15.947 | 15.957 | 10 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.policy.PermissionPolicyService` |
| 15.957 | 15.957 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.pm.StagingManager$Lifecycle` |
| 15.957 | 15.957 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.crashrecovery.CrashRecoveryModule$Lifecycle` |
| 15.957 | 15.957 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.app.GameManagerService$Lifecycle` |
| 15.957 | 15.957 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.safetycenter.SafetyCenterService` |
| 15.957 | 15.957 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.appsearch.AppSearchModule$Lifecycle` |
| 15.957 | 15.957 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.media.MediaCommunicationService` |
| 15.957 | 15.957 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.compat.overrides.AppCompatOverridesService$Lifecycle` |
| 15.957 | 15.957 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.healthconnect.HealthConnectManagerService` |
| 15.957 | 15.957 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.devicelock.DeviceLockService` |
| 15.957 | 15.957 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_550_com.android.server.SensitiveContentProtectionManagerService` |
| 15.872 | 15.957 | 85 | 611 | `SystemServerTiming` | `OnBootPhase_550` |
| 15.872 | 15.957 | 85 | 611 | `SystemServerTiming` | `StartActivityManagerReadyPhase` |
| 15.957 | 15.957 | 0 | 611 | `SystemServerTiming` | `StartObservingNativeCrashes` |
| 15.957 | 15.958 | 1 | 611 | `SystemServerTiming` | `RegisterAppOpsPolicy` |
| 15.958 | 15.958 | 0 | 611 | `SystemServerTiming` | `MakeNetworkManagementServiceReady` |
| 15.958 | 15.968 | 10 | 611 | `SystemServerTiming` | `MakeConnectivityServiceReady` |
| 15.958 | 15.973 | 15 | 724 | `SystemServerTimingAsync` | `WebViewFactoryPreparation` |
| 15.958 | 15.973 | 15 | 724 | `SystemServerTimingAsync` | `InitThreadPoolExec:WebViewFactoryPreparation` |
| 15.968 | 15.976 | 8 | 611 | `SystemServerTiming` | `MakeVpnManagerServiceReady` |
| 15.976 | 15.997 | 21 | 611 | `SystemServerTiming` | `MakeNetworkPolicyServiceReady` |
| 15.997 | 15.997 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.security.FileIntegrityService` |
| 15.997 | 15.997 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.pm.Installer` |
| 15.997 | 15.997 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.os.DeviceIdentifiersPolicyService` |
| 15.997 | 15.997 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.flags.FeatureFlagsService` |
| 15.997 | 15.997 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.uri.UriGrantsManagerService$Lifecycle` |
| 15.998 | 15.998 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.powerstats.PowerStatsService` |
| 15.998 | 15.998 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.permission.access.AccessCheckingService` |
| 15.998 | 15.998 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.wm.ActivityTaskManagerService$Lifecycle` |
| 15.998 | 15.998 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.am.ActivityManagerService$Lifecycle` |
| 15.998 | 15.998 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.pm.DataLoaderManagerService` |
| 15.998 | 16.001 | 3 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.power.PowerManagerService` |
| 16.002 | 16.002 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.power.ThermalManagerService` |
| 16.003 | 16.003 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.recoverysystem.RecoverySystemService$Lifecycle` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.lights.LightsService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.display.DisplayManagerService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.pm.verify.domain.DomainVerificationService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.pm.PackageInstallerService$Lifecycle` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.pm.UserManagerService$LifeCycle` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.om.OverlayManagerService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.resources.ResourcesManagerService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.sensorprivacy.SensorPrivacyService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.sensors.SensorService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.SystemConfigService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.BatteryService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.usage.UsageStatsService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.webkit.WebViewUpdateService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.CachedDeviceStateService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.BinderCallsStatsService$LifeCycle` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.LooperStatsService$Lifecycle` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.rollback.RollbackManagerService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.os.NativeTombstoneManagerService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.os.BugreportManagerService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.gpu.GpuService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.security.rkp.RemoteProvisioningService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.cpu.CpuMonitorService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.security.KeyChainSystemService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.BinaryTransparencyService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.telecom.TelecomLoaderService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.accounts.AccountManagerService$Lifecycle` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.content.ContentService$Lifecycle` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.deviceconfig.DeviceConfigInit$Lifecycle` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.DropBoxManagerService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.ecm.EnhancedConfirmationService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.power.hint.HintManagerService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.role.RoleService` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.vibrator.VibratorManagerService$Lifecycle` |
| 16.004 | 16.004 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.alarm.AlarmManagerService` |
| 16.005 | 16.005 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.devicestate.DeviceStateManagerService` |
| 16.005 | 16.005 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.camera.CameraServiceProxy` |
| 16.005 | 16.005 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.bluetooth.BluetoothService` |
| 16.005 | 16.005 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.connectivity.IpConnectivityMetrics` |
| 16.005 | 16.005 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.net.watchlist.NetworkWatchlistService$Lifecycle` |
| 16.005 | 16.005 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.pinner.PinnerService` |
| 16.005 | 16.005 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.integrity.AppIntegrityManagerService` |
| 16.005 | 16.005 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.logcat.LogcatManagerService` |
| 16.005 | 16.005 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.inputmethod.InputMethodManagerService$Lifecycle` |
| 16.005 | 16.006 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.accessibility.AccessibilityManagerService$Lifecycle` |
| 16.007 | 16.007 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.StorageManagerService$Lifecycle` |
| 16.007 | 16.007 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.usage.StorageStatsService$Lifecycle` |
| 16.007 | 16.007 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.UiModeManagerService` |
| 16.007 | 16.007 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.locales.LocaleManagerService` |
| 16.007 | 16.007 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.grammaticalinflection.GrammaticalInflectionService` |
| 16.007 | 16.007 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.apphibernation.AppHibernationService` |
| 16.007 | 16.007 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.locksettings.LockSettingsService$Lifecycle` |
| 16.007 | 16.007 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.testharness.TestHarnessModeService` |
| 16.007 | 16.007 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.DeviceIdleController` |
| 16.007 | 16.007 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.devicepolicy.DevicePolicyManagerService$Lifecycle` |
| 16.007 | 16.008 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.texttospeech.TextToSpeechManagerService` |
| 16.008 | 16.008 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.wearable.WearableSensingManagerService` |
| 16.008 | 16.008 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.ondeviceintelligence.OnDeviceIntelligenceManagerService` |
| 16.008 | 16.008 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.speech.SpeechRecognitionManagerService` |
| 16.009 | 16.009 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.graphics.fonts.FontManagerService$Lifecycle` |
| 16.009 | 16.009 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.textservices.TextServicesManagerService$Lifecycle` |
| 16.009 | 16.009 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.textclassifier.TextClassificationManagerService$Lifecycle` |
| 16.009 | 16.009 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.NetworkScoreService$Lifecycle` |
| 16.009 | 16.009 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.NetworkStatsServiceInitializer` |
| 16.009 | 16.009 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.wifi.WifiService` |
| 16.009 | 16.009 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.wifi.scanner.WifiScanningService` |
| 16.009 | 16.009 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.wifi.p2p.WifiP2pService` |
| 16.009 | 16.009 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.ConnectivityServiceInitializer` |
| 16.009 | 16.009 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.ConnectivityServiceInitializerB` |
| 16.009 | 16.015 | 6 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.notification.NotificationManagerService` |
| 16.015 | 16.015 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.storage.DeviceStorageMonitorService` |
| 16.015 | 16.015 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.timedetector.TimeDetectorService$Lifecycle` |
| 16.015 | 16.079 | 64 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.location.LocationManagerService$Lifecycle` |
| 16.079 | 16.079 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.timezonedetector.TimeZoneDetectorService$Lifecycle` |
| 16.079 | 16.079 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.location.altitude.AltitudeService$Lifecycle` |
| 16.079 | 16.079 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.timezonedetector.location.LocationTimeZoneManagerService$Lifecycle` |
| 16.079 | 16.079 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.search.SearchManagerService$Lifecycle` |
| 16.079 | 16.080 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.wallpaper.WallpaperManagerService$Lifecycle` |
| 16.080 | 16.080 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.audio.AudioService$Lifecycle` |
| 16.080 | 16.080 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.soundtrigger_middleware.SoundTriggerMiddlewareService$Lifecycle` |
| 16.080 | 16.080 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.DockObserver` |
| 16.080 | 16.080 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.midi.MidiService$Lifecycle` |
| 16.080 | 16.080 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.adb.AdbService$Lifecycle` |
| 16.080 | 16.080 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.usb.UsbService$Lifecycle` |
| 16.080 | 16.080 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.SerialService$Lifecycle` |
| 16.080 | 16.080 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.twilight.TwilightService` |
| 16.080 | 16.080 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.display.color.ColorDisplayService` |
| 16.080 | 16.081 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.job.JobSchedulerService` |
| 16.081 | 16.083 | 2 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.soundtrigger.SoundTriggerService` |
| 16.083 | 16.085 | 2 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.trust.TrustManagerService` |
| 16.085 | 16.085 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.backup.BackupManagerService$Lifecycle` |
| 16.085 | 16.085 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.appwidget.AppWidgetService` |
| 16.085 | 16.085 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.voiceinteraction.VoiceInteractionManagerService` |
| 16.085 | 16.085 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.GestureLauncherService` |
| 16.085 | 16.085 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.SensorNotificationService` |
| 16.085 | 16.087 | 2 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.emergency.EmergencyAffordanceService` |
| 16.087 | 16.090 | 3 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.blob.BlobStoreManagerService` |
| 16.090 | 16.090 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.dreams.DreamManagerService` |
| 16.090 | 16.090 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.print.PrintManagerService` |
| 16.090 | 16.090 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.security.AttestationVerificationManagerService` |
| 16.090 | 16.090 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.companion.CompanionDeviceManagerService` |
| 16.090 | 16.090 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.companion.virtual.VirtualDeviceManagerService` |
| 16.090 | 16.090 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.restrictions.RestrictionsManagerService` |
| 16.090 | 16.090 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.media.MediaSessionService` |
| 16.090 | 16.090 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.media.MediaResourceMonitorService` |
| 16.090 | 16.090 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.biometrics.sensors.fingerprint.FingerprintService` |
| 16.090 | 16.090 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.biometrics.BiometricService` |
| 16.090 | 16.090 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.biometrics.AuthService` |
| 16.090 | 16.090 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.security.authenticationpolicy.AuthenticationPolicyService` |
| 16.090 | 16.090 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.pm.ShortcutService$Lifecycle` |
| 16.090 | 16.090 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.pm.LauncherAppsService` |
| 16.090 | 16.090 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.pm.CrossProfileAppsService` |
| 16.090 | 16.090 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.people.PeopleService` |
| 16.090 | 16.090 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.media.metrics.MediaMetricsManagerService` |
| 16.090 | 16.090 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.pm.BackgroundInstallControlService` |
| 16.090 | 16.090 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.media.projection.MediaProjectionManagerService` |
| 16.090 | 16.090 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.slice.SliceManagerService$Lifecycle` |
| 16.090 | 16.096 | 6 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.stats.StatsCompanion$Lifecycle` |
| 16.096 | 16.096 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.scheduling.RebootReadinessManagerService$Lifecycle` |
| 16.096 | 16.097 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.stats.pull.StatsPullAtomService` |
| 16.097 | 16.097 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.stats.bootstrap.StatsBootstrapAtomService$Lifecycle` |
| 16.097 | 16.097 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.incident.IncidentCompanionService` |
| 16.097 | 16.097 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.sdksandbox.SdkSandboxManagerService$Lifecycle` |
| 16.097 | 16.097 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.adservices.AdServicesManagerService$Lifecycle` |
| 16.097 | 16.097 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.ondevicepersonalization.OnDevicePersonalizationSystemService$Lifecycle` |
| 16.097 | 16.097 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_android.os.profiling.ProfilingService$Lifecycle` |
| 16.097 | 16.097 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.MmsServiceBroker` |
| 16.097 | 16.098 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.autofill.AutofillManagerService` |
| 16.098 | 16.098 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.credentials.CredentialManagerService` |
| 16.098 | 16.098 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.clipboard.ClipboardService` |
| 16.098 | 16.098 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.appbinding.AppBindingService$Lifecycle` |
| 16.098 | 16.098 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.tracing.TracingServiceProxy` |
| 16.099 | 16.099 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.policy.PermissionPolicyService` |
| 16.099 | 16.099 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.pm.StagingManager$Lifecycle` |
| 16.099 | 16.100 | 1 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.crashrecovery.CrashRecoveryModule$Lifecycle` |
| 16.100 | 16.100 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.app.GameManagerService$Lifecycle` |
| 16.100 | 16.100 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.safetycenter.SafetyCenterService` |
| 16.100 | 16.100 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.appsearch.AppSearchModule$Lifecycle` |
| 16.100 | 16.100 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.media.MediaCommunicationService` |
| 16.100 | 16.100 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.compat.overrides.AppCompatOverridesService$Lifecycle` |
| 16.100 | 16.100 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.healthconnect.HealthConnectManagerService` |
| 16.100 | 16.100 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.devicelock.DeviceLockService` |
| 16.100 | 16.100 | 0 | 611 | `SystemServerTiming` | `OnBootPhase_600_com.android.server.SensitiveContentProtectionManagerService` |
| 15.997 | 16.100 | 103 | 611 | `SystemServerTiming` | `OnBootPhase_600` |
| 15.997 | 16.100 | 103 | 611 | `SystemServerTiming` | `PhaseThirdPartyAppsCanStart` |
| 16.100 | 16.104 | 4 | 611 | `SystemServerTiming` | `StartNetworkStack` |
| 16.104 | 16.104 | 0 | 611 | `SystemServerTiming` | `StartTethering` |
| 16.105 | 16.105 | 0 | 611 | `SystemServerTiming` | `MakeCountryDetectionServiceReady` |
| 16.105 | 16.105 | 0 | 611 | `SystemServerTiming` | `MakeNetworkTimeUpdateReady` |
| 16.105 | 16.113 | 8 | 611 | `SystemServerTiming` | `MakeInputManagerServiceReady` |
| 16.113 | 16.113 | 0 | 611 | `SystemServerTiming` | `MakeTelephonyRegistryReady` |
| 16.114 | 16.114 | 0 | 611 | `SystemServerTiming` | `MakeMediaRouterServiceReady` |
| 16.114 | 16.114 | 0 | 611 | `SystemServerTiming` | `MakeMmsServiceReady` |
| 16.114 | 16.116 | 2 | 611 | `SystemServerTiming` | `IncidentDaemonReady` |
| 16.116 | 16.116 | 0 | 611 | `SystemServerTiming` | `MakeIncrementalServiceReady` |
| 16.116 | 16.116 | 0 | 611 | `SystemServerTiming` | `OdsignStatsLogger` |
| 16.116 | 16.116 | 0 | 611 | `SystemServerTiming` | `getCurrentUser` |
| 16.121 | 16.121 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.security.FileIntegrityService` |
| 16.121 | 16.121 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.pm.Installer` |
| 16.121 | 16.121 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.os.DeviceIdentifiersPolicyService` |
| 16.121 | 16.121 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.flags.FeatureFlagsService` |
| 16.121 | 16.121 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.uri.UriGrantsManagerService$Lifecycle` |
| 16.121 | 16.121 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.powerstats.PowerStatsService` |
| 16.121 | 16.121 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.permission.access.AccessCheckingService` |
| 16.121 | 16.121 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.wm.ActivityTaskManagerService$Lifecycle` |
| 16.121 | 16.121 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.am.ActivityManagerService$Lifecycle` |
| 16.121 | 16.121 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.pm.DataLoaderManagerService` |
| 16.121 | 16.121 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.power.PowerManagerService` |
| 16.121 | 16.121 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.power.ThermalManagerService` |
| 16.121 | 16.121 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.recoverysystem.RecoverySystemService$Lifecycle` |
| 16.121 | 16.121 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.lights.LightsService` |
| 16.121 | 16.121 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.display.DisplayManagerService` |
| 16.121 | 16.121 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.pm.verify.domain.DomainVerificationService` |
| 16.121 | 16.121 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.pm.PackageInstallerService$Lifecycle` |
| 16.121 | 16.121 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.pm.UserManagerService$LifeCycle` |
| 16.121 | 16.121 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.om.OverlayManagerService` |
| 16.121 | 16.121 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.resources.ResourcesManagerService` |
| 16.121 | 16.122 | 1 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.sensorprivacy.SensorPrivacyService` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.sensors.SensorService` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.SystemConfigService` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.BatteryService` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.usage.UsageStatsService` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.webkit.WebViewUpdateService` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.CachedDeviceStateService` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.BinderCallsStatsService$LifeCycle` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.LooperStatsService$Lifecycle` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.rollback.RollbackManagerService` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.os.NativeTombstoneManagerService` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.os.BugreportManagerService` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.gpu.GpuService` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.security.rkp.RemoteProvisioningService` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.cpu.CpuMonitorService` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.security.KeyChainSystemService` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.BinaryTransparencyService` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.telecom.TelecomLoaderService` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.accounts.AccountManagerService$Lifecycle` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.content.ContentService$Lifecycle` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.deviceconfig.DeviceConfigInit$Lifecycle` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.DropBoxManagerService` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.ecm.EnhancedConfirmationService` |
| 16.122 | 16.122 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.power.hint.HintManagerService` |
| 16.122 | 16.229 | 107 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.role.RoleService` |
| 16.229 | 16.229 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.vibrator.VibratorManagerService$Lifecycle` |
| 16.229 | 16.230 | 1 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.alarm.AlarmManagerService` |
| 16.230 | 16.230 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.devicestate.DeviceStateManagerService` |
| 16.230 | 16.230 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.camera.CameraServiceProxy` |
| 16.230 | 16.230 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.bluetooth.BluetoothService` |
| 16.230 | 16.230 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.connectivity.IpConnectivityMetrics` |
| 16.230 | 16.230 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.net.watchlist.NetworkWatchlistService$Lifecycle` |
| 16.230 | 16.230 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.pinner.PinnerService` |
| 16.230 | 16.230 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.integrity.AppIntegrityManagerService` |
| 16.230 | 16.230 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.logcat.LogcatManagerService` |
| 16.230 | 16.230 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.inputmethod.InputMethodManagerService$Lifecycle` |
| 16.230 | 16.230 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.accessibility.AccessibilityManagerService$Lifecycle` |
| 16.230 | 16.248 | 18 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.StorageManagerService$Lifecycle` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.usage.StorageStatsService$Lifecycle` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.UiModeManagerService` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.locales.LocaleManagerService` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.grammaticalinflection.GrammaticalInflectionService` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.apphibernation.AppHibernationService` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.locksettings.LockSettingsService$Lifecycle` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.testharness.TestHarnessModeService` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.DeviceIdleController` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.devicepolicy.DevicePolicyManagerService$Lifecycle` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.texttospeech.TextToSpeechManagerService` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.wearable.WearableSensingManagerService` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.ondeviceintelligence.OnDeviceIntelligenceManagerService` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.speech.SpeechRecognitionManagerService` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.graphics.fonts.FontManagerService$Lifecycle` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.textservices.TextServicesManagerService$Lifecycle` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.textclassifier.TextClassificationManagerService$Lifecycle` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.NetworkScoreService$Lifecycle` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.NetworkStatsServiceInitializer` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.wifi.WifiService` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.wifi.scanner.WifiScanningService` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.wifi.p2p.WifiP2pService` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.ConnectivityServiceInitializer` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.ConnectivityServiceInitializerB` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.notification.NotificationManagerService` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.storage.DeviceStorageMonitorService` |
| 16.248 | 16.248 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.timedetector.TimeDetectorService$Lifecycle` |
| 16.249 | 16.256 | 7 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.location.LocationManagerService$Lifecycle` |
| 16.256 | 16.256 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.timezonedetector.TimeZoneDetectorService$Lifecycle` |
| 16.256 | 16.256 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.location.altitude.AltitudeService$Lifecycle` |
| 16.256 | 16.256 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.timezonedetector.location.LocationTimeZoneManagerService$Lifecycle` |
| 16.256 | 16.256 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.search.SearchManagerService$Lifecycle` |
| 16.256 | 16.256 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.wallpaper.WallpaperManagerService$Lifecycle` |
| 16.257 | 16.257 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.audio.AudioService$Lifecycle` |
| 16.257 | 16.257 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.soundtrigger_middleware.SoundTriggerMiddlewareService$Lifecycle` |
| 16.257 | 16.257 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.DockObserver` |
| 16.257 | 16.258 | 1 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.midi.MidiService$Lifecycle` |
| 16.258 | 16.258 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.adb.AdbService$Lifecycle` |
| 16.258 | 16.258 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.usb.UsbService$Lifecycle` |
| 16.258 | 16.258 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.SerialService$Lifecycle` |
| 16.258 | 16.258 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.twilight.TwilightService` |
| 16.258 | 16.260 | 2 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.display.color.ColorDisplayService` |
| 16.260 | 16.260 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.job.JobSchedulerService` |
| 16.260 | 16.260 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.soundtrigger.SoundTriggerService` |
| 16.260 | 16.260 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.trust.TrustManagerService` |
| 16.260 | 16.260 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.backup.BackupManagerService$Lifecycle` |
| 16.260 | 16.260 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.appwidget.AppWidgetService` |
| 16.260 | 16.266 | 6 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.voiceinteraction.VoiceInteractionManagerService` |
| 16.266 | 16.266 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.GestureLauncherService` |
| 16.266 | 16.266 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.SensorNotificationService` |
| 16.266 | 16.266 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.emergency.EmergencyAffordanceService` |
| 16.266 | 16.266 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.blob.BlobStoreManagerService` |
| 16.266 | 16.267 | 1 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.dreams.DreamManagerService` |
| 16.267 | 16.267 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.print.PrintManagerService` |
| 16.267 | 16.267 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.security.AttestationVerificationManagerService` |
| 16.268 | 16.268 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.companion.CompanionDeviceManagerService` |
| 16.268 | 16.268 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.companion.virtual.VirtualDeviceManagerService` |
| 16.268 | 16.268 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.restrictions.RestrictionsManagerService` |
| 16.268 | 16.268 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.media.MediaSessionService` |
| 16.268 | 16.268 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.media.MediaResourceMonitorService` |
| 16.268 | 16.268 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.biometrics.sensors.fingerprint.FingerprintService` |
| 16.268 | 16.268 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.biometrics.BiometricService` |
| 16.268 | 16.268 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.biometrics.AuthService` |
| 16.269 | 16.269 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.security.authenticationpolicy.AuthenticationPolicyService` |
| 16.269 | 16.269 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.pm.ShortcutService$Lifecycle` |
| 16.269 | 16.269 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.pm.LauncherAppsService` |
| 16.269 | 16.269 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.pm.CrossProfileAppsService` |
| 16.269 | 16.269 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.people.PeopleService` |
| 16.269 | 16.270 | 1 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.media.metrics.MediaMetricsManagerService` |
| 16.270 | 16.270 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.pm.BackgroundInstallControlService` |
| 16.270 | 16.270 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.media.projection.MediaProjectionManagerService` |
| 16.270 | 16.270 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.slice.SliceManagerService$Lifecycle` |
| 16.270 | 16.270 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.stats.StatsCompanion$Lifecycle` |
| 16.270 | 16.270 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.scheduling.RebootReadinessManagerService$Lifecycle` |
| 16.270 | 16.270 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.stats.pull.StatsPullAtomService` |
| 16.270 | 16.270 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.stats.bootstrap.StatsBootstrapAtomService$Lifecycle` |
| 16.270 | 16.270 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.incident.IncidentCompanionService` |
| 16.270 | 16.270 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.sdksandbox.SdkSandboxManagerService$Lifecycle` |
| 16.270 | 16.270 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.adservices.AdServicesManagerService$Lifecycle` |
| 16.270 | 16.270 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.ondevicepersonalization.OnDevicePersonalizationSystemService$Lifecycle` |
| 16.270 | 16.270 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_android.os.profiling.ProfilingService$Lifecycle` |
| 16.270 | 16.270 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.MmsServiceBroker` |
| 16.270 | 16.270 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.autofill.AutofillManagerService` |
| 16.270 | 16.270 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.credentials.CredentialManagerService` |
| 16.270 | 16.270 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.clipboard.ClipboardService` |
| 16.270 | 16.271 | 1 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.appbinding.AppBindingService$Lifecycle` |
| 16.271 | 16.271 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.tracing.TracingServiceProxy` |
| 16.272 | 16.272 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.policy.PermissionPolicyService` |
| 16.272 | 16.272 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.pm.StagingManager$Lifecycle` |
| 16.272 | 16.272 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.crashrecovery.CrashRecoveryModule$Lifecycle` |
| 16.272 | 16.277 | 5 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.app.GameManagerService$Lifecycle` |
| 16.277 | 16.277 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.safetycenter.SafetyCenterService` |
| 16.277 | 16.277 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.appsearch.AppSearchModule$Lifecycle` |
| 16.277 | 16.277 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.media.MediaCommunicationService` |
| 16.277 | 16.277 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.compat.overrides.AppCompatOverridesService$Lifecycle` |
| 16.277 | 16.277 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.healthconnect.HealthConnectManagerService` |
| 16.277 | 16.277 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.devicelock.DeviceLockService` |
| 16.277 | 16.277 | 0 | 611 | `SystemServerTimingAsync` | `ssm.onStartUser-0_com.android.server.SensitiveContentProtectionManagerService` |
| 16.121 | 16.277 | 156 | 611 | `SystemServerTimingAsync` | `ssm.StartUser-0` |
| 16.279 | 16.283 | 4 | 611 | `SystemServerTiming` | `startPersistentApps` |
| 16.283 | 16.311 | 28 | 611 | `SystemServerTiming` | `startHomeOnAllDisplays` |
| 16.312 | 16.312 | 0 | 611 | `SystemServerTiming` | `broadcastIntent-0-android.intent.action.USER_STARTED` |
| 16.313 | 16.313 | 0 | 611 | `SystemServerTiming` | `broadcastIntent--1-android.intent.action.USER_STARTING` |
| 16.311 | 16.313 | 2 | 611 | `SystemServerTiming` | `sendUserStartBroadcast` |
| 16.313 | 16.314 | 1 | 611 | `SystemServerTiming` | `resumeTopActivities` |
| 16.314 | 16.315 | 1 | 611 | `SystemServerTiming` | `broadcastIntent-0-android.intent.action.USER_FOREGROUND` |
| 16.315 | 16.317 | 2 | 611 | `SystemServerTiming` | `broadcastIntent--1-android.intent.action.USER_SWITCHED` |
| 16.314 | 16.317 | 3 | 611 | `SystemServerTiming` | `sendUserSwitchBroadcasts` |
| 16.317 | 16.317 | 0 | 611 | `SystemServerTiming` | `setBinderProxies` |
| 16.116 | 16.318 | 202 | 611 | `SystemServerTiming` | `ActivityManagerStartApps` |
| 16.318 | 16.318 | 0 | 611 | `SystemServerTiming` | `componentAlias` |
| 15.856 | 16.318 | 462 | 611 | `SystemServerTiming` | `PhaseActivityManagerReady` |
| 16.318 | 16.447 | 129 | 611 | `SystemServerTiming` | `LockSettingsThirdPartyAppsStarted` |
| 16.447 | 16.448 | 1 | 611 | `SystemServerTiming` | `StartSystemUI` |
| 13.678 | 16.448 | 2770 | 611 | `SystemServerTiming` | `startOtherServices` |
| 16.448 | 16.449 | 1 | 611 | `SystemServerTiming` | `starting com.android.server.scheduling.RebootReadinessManagerService$Lifecycle` |
| 16.448 | 16.449 | 1 | 611 | `SystemServerTiming` | `startApexServices` |
| 16.449 | 16.450 | 1 | 611 | `SystemServerTiming` | `UpdateWatchdogTimeout` |
| 12.294 | 16.450 | 4156 | 611 | `SystemServerTiming` | `StartServices` |
| 16.681 | 16.681 | 0 | 611 | `SystemServerTiming` | `ManagedServices.unbindOtherUserServices_current0` |
| 16.682 | 16.682 | 0 | 611 | `SystemServerTiming` | `ManagedServices.unbindOtherUserServices_current0` |
| 16.682 | 16.682 | 0 | 611 | `SystemServerTiming` | `ManagedServices.unbindOtherUserServices_current0` |
| 16.868 | 16.868 | 0 | 636 | `SystemServerTiming` | `TM.isInCall` |
| 16.868 | 16.868 | 0 | 636 | `SystemServerTiming` | `hasUserRestriction-DISALLOW_USER_SWITCH` |
| 16.868 | 16.868 | 0 | 636 | `SystemServerTiming` | `getInt-ALLOW_USER_SWITCHING_WHEN_SYSTEM_USER_LOCKED` |
| 16.868 | 16.868 | 0 | 636 | `SystemServerTiming` | `isUserUnlocked-USER_SYSTEM` |
| 16.868 | 16.868 | 0 | 636 | `SystemServerTiming` | `getUserSwitchability-0` |
| 17.765 | 17.765 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.security.FileIntegrityService` |
| 17.766 | 17.766 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.pm.Installer` |
| 17.766 | 17.766 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.os.DeviceIdentifiersPolicyService` |
| 17.766 | 17.766 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.flags.FeatureFlagsService` |
| 17.766 | 17.766 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.uri.UriGrantsManagerService$Lifecycle` |
| 17.766 | 17.776 | 10 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.powerstats.PowerStatsService` |
| 17.776 | 17.776 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.permission.access.AccessCheckingService` |
| 17.776 | 17.776 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.wm.ActivityTaskManagerService$Lifecycle` |
| 17.776 | 17.776 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.am.ActivityManagerService$Lifecycle` |
| 17.776 | 17.776 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.pm.DataLoaderManagerService` |
| 17.777 | 17.778 | 1 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.power.PowerManagerService` |
| 17.778 | 17.778 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.power.ThermalManagerService` |
| 17.778 | 17.778 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.recoverysystem.RecoverySystemService$Lifecycle` |
| 17.778 | 17.778 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.lights.LightsService` |
| 17.778 | 17.780 | 2 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.display.DisplayManagerService` |
| 17.780 | 17.780 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.pm.verify.domain.DomainVerificationService` |
| 17.780 | 17.780 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.pm.PackageInstallerService$Lifecycle` |
| 17.780 | 17.780 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.pm.UserManagerService$LifeCycle` |
| 17.780 | 17.780 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.om.OverlayManagerService` |
| 17.780 | 17.780 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.resources.ResourcesManagerService` |
| 17.780 | 17.780 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.sensorprivacy.SensorPrivacyService` |
| 17.780 | 17.780 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.sensors.SensorService` |
| 17.780 | 17.780 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.SystemConfigService` |
| 17.781 | 17.781 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.BatteryService` |
| 17.781 | 17.781 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.usage.UsageStatsService` |
| 17.781 | 17.781 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.webkit.WebViewUpdateService` |
| 17.781 | 17.781 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.CachedDeviceStateService` |
| 17.781 | 17.781 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.BinderCallsStatsService$LifeCycle` |
| 17.781 | 17.781 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.LooperStatsService$Lifecycle` |
| 17.781 | 17.781 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.rollback.RollbackManagerService` |
| 17.781 | 17.781 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.os.NativeTombstoneManagerService` |
| 17.781 | 17.781 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.os.BugreportManagerService` |
| 17.781 | 17.781 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.gpu.GpuService` |
| 17.781 | 17.781 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.security.rkp.RemoteProvisioningService` |
| 17.781 | 17.782 | 1 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.cpu.CpuMonitorService` |
| 17.782 | 17.782 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.security.KeyChainSystemService` |
| 17.782 | 17.784 | 2 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.BinaryTransparencyService` |
| 17.784 | 17.784 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.telecom.TelecomLoaderService` |
| 17.784 | 17.784 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.accounts.AccountManagerService$Lifecycle` |
| 17.784 | 17.784 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.content.ContentService$Lifecycle` |
| 17.784 | 17.784 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.deviceconfig.DeviceConfigInit$Lifecycle` |
| 17.784 | 17.784 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.DropBoxManagerService` |
| 17.784 | 17.784 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.ecm.EnhancedConfirmationService` |
| 17.784 | 17.784 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.power.hint.HintManagerService` |
| 17.784 | 17.784 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.role.RoleService` |
| 17.784 | 17.784 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.vibrator.VibratorManagerService$Lifecycle` |
| 17.784 | 17.784 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.alarm.AlarmManagerService` |
| 17.784 | 17.784 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.devicestate.DeviceStateManagerService` |
| 17.784 | 17.785 | 1 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.camera.CameraServiceProxy` |
| 17.785 | 17.785 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.bluetooth.BluetoothService` |
| 17.785 | 17.785 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.connectivity.IpConnectivityMetrics` |
| 17.785 | 17.785 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.net.watchlist.NetworkWatchlistService$Lifecycle` |
| 17.785 | 17.785 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.pinner.PinnerService` |
| 17.785 | 17.785 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.integrity.AppIntegrityManagerService` |
| 17.785 | 17.785 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.logcat.LogcatManagerService` |
| 17.785 | 17.785 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.inputmethod.InputMethodManagerService$Lifecycle` |
| 17.785 | 17.785 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.accessibility.AccessibilityManagerService$Lifecycle` |
| 17.785 | 17.785 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.StorageManagerService$Lifecycle` |
| 17.785 | 17.785 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.usage.StorageStatsService$Lifecycle` |
| 17.785 | 17.785 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.UiModeManagerService` |
| 17.785 | 17.785 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.locales.LocaleManagerService` |
| 17.785 | 17.785 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.grammaticalinflection.GrammaticalInflectionService` |
| 17.785 | 17.785 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.apphibernation.AppHibernationService` |
| 17.786 | 17.787 | 1 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.locksettings.LockSettingsService$Lifecycle` |
| 17.787 | 17.787 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.testharness.TestHarnessModeService` |
| 17.787 | 17.787 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.DeviceIdleController` |
| 17.787 | 17.787 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.devicepolicy.DevicePolicyManagerService$Lifecycle` |
| 17.787 | 17.787 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.texttospeech.TextToSpeechManagerService` |
| 17.787 | 17.787 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.wearable.WearableSensingManagerService` |
| 17.787 | 17.787 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.ondeviceintelligence.OnDeviceIntelligenceManagerService` |
| 17.787 | 17.787 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.speech.SpeechRecognitionManagerService` |
| 17.787 | 17.787 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.graphics.fonts.FontManagerService$Lifecycle` |
| 17.787 | 17.787 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.textservices.TextServicesManagerService$Lifecycle` |
| 17.787 | 17.787 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.textclassifier.TextClassificationManagerService$Lifecycle` |
| 17.787 | 17.787 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.NetworkScoreService$Lifecycle` |
| 17.787 | 17.787 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.NetworkStatsServiceInitializer` |
| 17.787 | 17.787 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.wifi.WifiService` |
| 17.787 | 17.787 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.wifi.scanner.WifiScanningService` |
| 17.787 | 17.787 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.wifi.p2p.WifiP2pService` |
| 17.787 | 17.790 | 3 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.ConnectivityServiceInitializer` |
| 17.790 | 17.790 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.ConnectivityServiceInitializerB` |
| 17.790 | 17.791 | 1 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.notification.NotificationManagerService` |
| 17.791 | 17.791 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.storage.DeviceStorageMonitorService` |
| 17.791 | 17.791 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.timedetector.TimeDetectorService$Lifecycle` |
| 17.791 | 17.791 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.location.LocationManagerService$Lifecycle` |
| 17.791 | 17.791 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.timezonedetector.TimeZoneDetectorService$Lifecycle` |
| 17.791 | 17.791 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.location.altitude.AltitudeService$Lifecycle` |
| 17.791 | 17.791 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.timezonedetector.location.LocationTimeZoneManagerService$Lifecycle` |
| 17.791 | 17.791 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.search.SearchManagerService$Lifecycle` |
| 17.791 | 17.792 | 1 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.wallpaper.WallpaperManagerService$Lifecycle` |
| 17.792 | 17.792 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.audio.AudioService$Lifecycle` |
| 17.792 | 17.792 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.soundtrigger_middleware.SoundTriggerMiddlewareService$Lifecycle` |
| 17.792 | 17.792 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.DockObserver` |
| 17.792 | 17.792 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.midi.MidiService$Lifecycle` |
| 17.792 | 17.792 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.adb.AdbService$Lifecycle` |
| 17.792 | 17.793 | 1 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.usb.UsbService$Lifecycle` |
| 17.793 | 17.793 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.SerialService$Lifecycle` |
| 17.793 | 17.793 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.twilight.TwilightService` |
| 17.793 | 17.793 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.display.color.ColorDisplayService` |
| 17.793 | 17.793 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.job.JobSchedulerService` |
| 17.793 | 17.794 | 1 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.soundtrigger.SoundTriggerService` |
| 17.794 | 17.794 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.trust.TrustManagerService` |
| 17.794 | 17.794 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.backup.BackupManagerService$Lifecycle` |
| 17.794 | 17.794 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.appwidget.AppWidgetService` |
| 17.794 | 17.794 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.voiceinteraction.VoiceInteractionManagerService` |
| 17.794 | 17.794 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.GestureLauncherService` |
| 17.794 | 17.807 | 13 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.SensorNotificationService` |
| 17.808 | 17.808 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.emergency.EmergencyAffordanceService` |
| 17.808 | 17.810 | 2 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.blob.BlobStoreManagerService` |
| 17.810 | 17.810 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.dreams.DreamManagerService` |
| 17.810 | 17.810 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.print.PrintManagerService` |
| 17.810 | 17.810 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.security.AttestationVerificationManagerService` |
| 17.810 | 17.812 | 2 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.companion.CompanionDeviceManagerService` |
| 17.812 | 17.812 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.companion.virtual.VirtualDeviceManagerService` |
| 17.812 | 17.812 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.restrictions.RestrictionsManagerService` |
| 17.812 | 17.813 | 1 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.media.MediaSessionService` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.media.MediaResourceMonitorService` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.biometrics.sensors.fingerprint.FingerprintService` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.biometrics.BiometricService` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.biometrics.AuthService` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.security.authenticationpolicy.AuthenticationPolicyService` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.pm.ShortcutService$Lifecycle` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.pm.LauncherAppsService` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.pm.CrossProfileAppsService` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.people.PeopleService` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.media.metrics.MediaMetricsManagerService` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.pm.BackgroundInstallControlService` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.media.projection.MediaProjectionManagerService` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.slice.SliceManagerService$Lifecycle` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.stats.StatsCompanion$Lifecycle` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.scheduling.RebootReadinessManagerService$Lifecycle` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.stats.pull.StatsPullAtomService` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.stats.bootstrap.StatsBootstrapAtomService$Lifecycle` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.incident.IncidentCompanionService` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.sdksandbox.SdkSandboxManagerService$Lifecycle` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.adservices.AdServicesManagerService$Lifecycle` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.ondevicepersonalization.OnDevicePersonalizationSystemService$Lifecycle` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_android.os.profiling.ProfilingService$Lifecycle` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.MmsServiceBroker` |
| 17.813 | 17.813 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.autofill.AutofillManagerService` |
| 17.814 | 17.814 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.credentials.CredentialManagerService` |
| 17.814 | 17.814 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.clipboard.ClipboardService` |
| 17.814 | 17.814 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.appbinding.AppBindingService$Lifecycle` |
| 17.814 | 17.814 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.tracing.TracingServiceProxy` |
| 17.814 | 17.814 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.policy.PermissionPolicyService` |
| 17.814 | 17.818 | 4 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.pm.StagingManager$Lifecycle` |
| 17.818 | 17.818 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.crashrecovery.CrashRecoveryModule$Lifecycle` |
| 17.818 | 17.820 | 2 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.app.GameManagerService$Lifecycle` |
| 17.822 | 17.823 | 1 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.safetycenter.SafetyCenterService` |
| 17.823 | 17.823 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.appsearch.AppSearchModule$Lifecycle` |
| 17.823 | 17.823 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.media.MediaCommunicationService` |
| 17.823 | 17.823 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.compat.overrides.AppCompatOverridesService$Lifecycle` |
| 17.823 | 17.823 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.healthconnect.HealthConnectManagerService` |
| 17.823 | 17.823 | 0 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.devicelock.DeviceLockService` |
| 17.823 | 17.826 | 3 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000_com.android.server.SensitiveContentProtectionManagerService` |
| 17.765 | 17.826 | 61 | 644 | `ActivityManagerTiming` | `OnBootPhase_1000` |
| 12.144 | 17.826 | 5682 | 644 | `ActivityManagerTiming` | `TotalBootTime` |
| 17.826 | 17.826 | 0 | 644 | `SystemServerTiming` | `WaitInitThreadPoolShutdown` |
| 17.830 | 17.830 | 0 | 644 | `SystemServerTiming` | `broadcastIntent-0-android.intent.action.LOCKED_BOOT_COMPLETED` |
| 17.830 | 17.831 | 1 | 644 | `SystemServerTiming` | `finishUserUnlocking-0` |
| 17.763 | 17.832 | 69 | 644 | `ActivityManagerTiming` | `FinishBooting` |
| 17.831 | 17.867 | 36 | 641 | `SystemServerTiming` | `prepareUserData-0` |
| 17.867 | 18.043 | 176 | 641 | `SystemServerTiming` | `reconcileAppsData-0` |
| 17.831 | 18.043 | 212 | 641 | `SystemServerTiming` | `UM.onBeforeUnlockUser-0` |
| 18.043 | 18.043 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.security.FileIntegrityService` |
| 18.043 | 18.043 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.pm.Installer` |
| 18.043 | 18.043 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.os.DeviceIdentifiersPolicyService` |
| 18.043 | 18.043 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.flags.FeatureFlagsService` |
| 18.043 | 18.043 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.uri.UriGrantsManagerService$Lifecycle` |
| 18.043 | 18.043 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.powerstats.PowerStatsService` |
| 18.043 | 18.043 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.permission.access.AccessCheckingService` |
| 18.043 | 18.043 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.wm.ActivityTaskManagerService$Lifecycle` |
| 18.043 | 18.043 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.am.ActivityManagerService$Lifecycle` |
| 18.043 | 18.043 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.pm.DataLoaderManagerService` |
| 18.043 | 18.043 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.power.PowerManagerService` |
| 18.043 | 18.043 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.power.ThermalManagerService` |
| 18.043 | 18.043 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.recoverysystem.RecoverySystemService$Lifecycle` |
| 18.043 | 18.043 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.lights.LightsService` |
| 18.043 | 18.043 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.display.DisplayManagerService` |
| 18.043 | 18.043 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.pm.verify.domain.DomainVerificationService` |
| 18.043 | 18.043 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.pm.PackageInstallerService$Lifecycle` |
| 18.043 | 18.043 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.pm.UserManagerService$LifeCycle` |
| 18.043 | 18.043 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.om.OverlayManagerService` |
| 18.043 | 18.043 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.resources.ResourcesManagerService` |
| 18.044 | 18.044 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.sensorprivacy.SensorPrivacyService` |
| 18.044 | 18.044 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.sensors.SensorService` |
| 18.044 | 18.044 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.SystemConfigService` |
| 18.044 | 18.044 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.BatteryService` |
| 18.044 | 18.044 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.usage.UsageStatsService` |
| 18.044 | 18.044 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.webkit.WebViewUpdateService` |
| 18.044 | 18.044 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.CachedDeviceStateService` |
| 18.044 | 18.044 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.BinderCallsStatsService$LifeCycle` |
| 18.044 | 18.044 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.LooperStatsService$Lifecycle` |
| 18.044 | 18.044 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.rollback.RollbackManagerService` |
| 18.044 | 18.044 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.os.NativeTombstoneManagerService` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.os.BugreportManagerService` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.gpu.GpuService` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.security.rkp.RemoteProvisioningService` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.cpu.CpuMonitorService` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.security.KeyChainSystemService` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.BinaryTransparencyService` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.telecom.TelecomLoaderService` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.accounts.AccountManagerService$Lifecycle` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.content.ContentService$Lifecycle` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.deviceconfig.DeviceConfigInit$Lifecycle` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.DropBoxManagerService` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.ecm.EnhancedConfirmationService` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.power.hint.HintManagerService` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.role.RoleService` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.vibrator.VibratorManagerService$Lifecycle` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.alarm.AlarmManagerService` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.devicestate.DeviceStateManagerService` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.camera.CameraServiceProxy` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.bluetooth.BluetoothService` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.connectivity.IpConnectivityMetrics` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.net.watchlist.NetworkWatchlistService$Lifecycle` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.pinner.PinnerService` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.integrity.AppIntegrityManagerService` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.logcat.LogcatManagerService` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.inputmethod.InputMethodManagerService$Lifecycle` |
| 18.047 | 18.047 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.accessibility.AccessibilityManagerService$Lifecycle` |
| 18.047 | 18.051 | 4 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.StorageManagerService$Lifecycle` |
| 18.052 | 18.052 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.usage.StorageStatsService$Lifecycle` |
| 18.052 | 18.052 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.UiModeManagerService` |
| 18.052 | 18.052 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.locales.LocaleManagerService` |
| 18.052 | 18.052 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.grammaticalinflection.GrammaticalInflectionService` |
| 18.052 | 18.052 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.apphibernation.AppHibernationService` |
| 18.052 | 18.052 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.locksettings.LockSettingsService$Lifecycle` |
| 18.052 | 18.052 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.testharness.TestHarnessModeService` |
| 18.052 | 18.052 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.DeviceIdleController` |
| 18.052 | 18.052 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.devicepolicy.DevicePolicyManagerService$Lifecycle` |
| 18.052 | 18.052 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.texttospeech.TextToSpeechManagerService` |
| 18.052 | 18.052 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.wearable.WearableSensingManagerService` |
| 18.052 | 18.052 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.ondeviceintelligence.OnDeviceIntelligenceManagerService` |
| 18.052 | 18.052 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.speech.SpeechRecognitionManagerService` |
| 18.052 | 18.052 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.graphics.fonts.FontManagerService$Lifecycle` |
| 18.052 | 18.053 | 1 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.textservices.TextServicesManagerService$Lifecycle` |
| 18.053 | 18.053 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.textclassifier.TextClassificationManagerService$Lifecycle` |
| 18.053 | 18.053 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.NetworkScoreService$Lifecycle` |
| 18.053 | 18.054 | 1 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.NetworkStatsServiceInitializer` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.wifi.WifiService` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.wifi.scanner.WifiScanningService` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.wifi.p2p.WifiP2pService` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.ConnectivityServiceInitializer` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.ConnectivityServiceInitializerB` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.notification.NotificationManagerService` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.storage.DeviceStorageMonitorService` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.timedetector.TimeDetectorService$Lifecycle` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.location.LocationManagerService$Lifecycle` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.timezonedetector.TimeZoneDetectorService$Lifecycle` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.location.altitude.AltitudeService$Lifecycle` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.timezonedetector.location.LocationTimeZoneManagerService$Lifecycle` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.search.SearchManagerService$Lifecycle` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.wallpaper.WallpaperManagerService$Lifecycle` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.audio.AudioService$Lifecycle` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.soundtrigger_middleware.SoundTriggerMiddlewareService$Lifecycle` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.DockObserver` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.midi.MidiService$Lifecycle` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.adb.AdbService$Lifecycle` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.usb.UsbService$Lifecycle` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.SerialService$Lifecycle` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.twilight.TwilightService` |
| 18.054 | 18.054 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.display.color.ColorDisplayService` |
| 18.055 | 18.055 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.job.JobSchedulerService` |
| 18.055 | 18.055 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.soundtrigger.SoundTriggerService` |
| 18.055 | 18.055 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.trust.TrustManagerService` |
| 18.055 | 18.055 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.backup.BackupManagerService$Lifecycle` |
| 18.055 | 18.055 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.appwidget.AppWidgetService` |
| 18.055 | 18.055 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.voiceinteraction.VoiceInteractionManagerService` |
| 18.055 | 18.055 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.GestureLauncherService` |
| 18.055 | 18.055 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.SensorNotificationService` |
| 18.055 | 18.055 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.emergency.EmergencyAffordanceService` |
| 18.055 | 18.055 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.blob.BlobStoreManagerService` |
| 18.055 | 18.055 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.dreams.DreamManagerService` |
| 18.055 | 18.055 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.print.PrintManagerService` |
| 18.055 | 18.055 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.security.AttestationVerificationManagerService` |
| 18.055 | 18.055 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.companion.CompanionDeviceManagerService` |
| 18.055 | 18.055 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.companion.virtual.VirtualDeviceManagerService` |
| 18.055 | 18.055 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.restrictions.RestrictionsManagerService` |
| 18.055 | 18.055 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.media.MediaSessionService` |
| 18.055 | 18.055 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.media.MediaResourceMonitorService` |
| 18.055 | 18.055 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.biometrics.sensors.fingerprint.FingerprintService` |
| 18.055 | 18.055 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.biometrics.BiometricService` |
| 18.056 | 18.056 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.biometrics.AuthService` |
| 18.056 | 18.056 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.security.authenticationpolicy.AuthenticationPolicyService` |
| 18.056 | 18.057 | 1 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.pm.ShortcutService$Lifecycle` |
| 18.057 | 18.057 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.pm.LauncherAppsService` |
| 18.057 | 18.057 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.pm.CrossProfileAppsService` |
| 18.057 | 18.057 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.people.PeopleService` |
| 18.057 | 18.057 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.media.metrics.MediaMetricsManagerService` |
| 18.057 | 18.057 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.pm.BackgroundInstallControlService` |
| 18.057 | 18.057 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.media.projection.MediaProjectionManagerService` |
| 18.057 | 18.057 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.slice.SliceManagerService$Lifecycle` |
| 18.057 | 18.057 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.stats.StatsCompanion$Lifecycle` |
| 18.057 | 18.057 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.scheduling.RebootReadinessManagerService$Lifecycle` |
| 18.057 | 18.057 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.stats.pull.StatsPullAtomService` |
| 18.057 | 18.057 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.stats.bootstrap.StatsBootstrapAtomService$Lifecycle` |
| 18.063 | 18.063 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.incident.IncidentCompanionService` |
| 18.063 | 18.063 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.sdksandbox.SdkSandboxManagerService$Lifecycle` |
| 18.064 | 18.064 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.adservices.AdServicesManagerService$Lifecycle` |
| 18.064 | 18.064 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.ondevicepersonalization.OnDevicePersonalizationSystemService$Lifecycle` |
| 18.064 | 18.064 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_android.os.profiling.ProfilingService$Lifecycle` |
| 18.064 | 18.064 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.MmsServiceBroker` |
| 18.064 | 18.070 | 6 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.autofill.AutofillManagerService` |
| 18.070 | 18.070 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.credentials.CredentialManagerService` |
| 18.070 | 18.070 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.clipboard.ClipboardService` |
| 18.071 | 18.071 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.appbinding.AppBindingService$Lifecycle` |
| 18.071 | 18.072 | 1 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.tracing.TracingServiceProxy` |
| 18.072 | 18.072 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.policy.PermissionPolicyService` |
| 18.072 | 18.072 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.pm.StagingManager$Lifecycle` |
| 18.072 | 18.072 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.crashrecovery.CrashRecoveryModule$Lifecycle` |
| 18.072 | 18.072 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.app.GameManagerService$Lifecycle` |
| 18.072 | 18.072 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.safetycenter.SafetyCenterService` |
| 18.073 | 18.077 | 4 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.appsearch.AppSearchModule$Lifecycle` |
| 18.077 | 18.077 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.media.MediaCommunicationService` |
| 18.077 | 18.077 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.compat.overrides.AppCompatOverridesService$Lifecycle` |
| 18.077 | 18.077 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.healthconnect.HealthConnectManagerService` |
| 18.077 | 18.078 | 1 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.devicelock.DeviceLockService` |
| 18.078 | 18.078 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockingUser-0_com.android.server.SensitiveContentProtectionManagerService` |
| 18.043 | 18.078 | 35 | 655 | `SystemServerTimingAsync` | `ssm.UnlockingUser-0` |
| 17.836 | 18.114 | 278 | 655 | `SystemServerTiming` | `SystemUserUnlock` |
| 18.120 | 18.121 | 1 | 655 | `SystemServerTiming` | `broadcastIntent-0-android.intent.action.USER_UNLOCKED` |
| 18.080 | 18.131 | 51 | 655 | `SystemServerTiming` | `finishUserUnlocked-0` |
| 18.374 | 18.374 | 0 | 1192 | `SystemServerTiming` | `TM.isInCall` |
| 18.375 | 18.375 | 0 | 1192 | `SystemServerTiming` | `hasUserRestriction-DISALLOW_USER_SWITCH` |
| 18.375 | 18.375 | 0 | 1192 | `SystemServerTiming` | `getInt-ALLOW_USER_SWITCHING_WHEN_SYSTEM_USER_LOCKED` |
| 18.375 | 18.375 | 0 | 1192 | `SystemServerTiming` | `isUserUnlocked-USER_SYSTEM` |
| 18.374 | 18.375 | 1 | 1192 | `SystemServerTiming` | `getUserSwitchability-0` |
| 18.641 | 18.642 | 1 | 1239 | `SystemServerTiming` | `TM.isInCall` |
| 18.642 | 18.642 | 0 | 1239 | `SystemServerTiming` | `hasUserRestriction-DISALLOW_USER_SWITCH` |
| 18.642 | 18.642 | 0 | 1239 | `SystemServerTiming` | `getInt-ALLOW_USER_SWITCHING_WHEN_SYSTEM_USER_LOCKED` |
| 18.642 | 18.642 | 0 | 1239 | `SystemServerTiming` | `isUserUnlocked-USER_SYSTEM` |
| 18.641 | 18.642 | 1 | 1239 | `SystemServerTiming` | `getUserSwitchability-0` |
| 18.673 | 18.673 | 0 | 1226 | `SystemServerTiming` | `TM.isInCall` |
| 18.673 | 18.673 | 0 | 1226 | `SystemServerTiming` | `hasUserRestriction-DISALLOW_USER_SWITCH` |
| 18.673 | 18.673 | 0 | 1226 | `SystemServerTiming` | `getInt-ALLOW_USER_SWITCHING_WHEN_SYSTEM_USER_LOCKED` |
| 18.673 | 18.673 | 0 | 1226 | `SystemServerTiming` | `isUserUnlocked-USER_SYSTEM` |
| 18.673 | 18.673 | 0 | 1226 | `SystemServerTiming` | `getUserSwitchability-0` |
| 18.675 | 18.675 | 0 | 1174 | `SystemServerTiming` | `TM.isInCall` |
| 18.675 | 18.675 | 0 | 1174 | `SystemServerTiming` | `hasUserRestriction-DISALLOW_USER_SWITCH` |
| 18.675 | 18.675 | 0 | 1174 | `SystemServerTiming` | `getInt-ALLOW_USER_SWITCHING_WHEN_SYSTEM_USER_LOCKED` |
| 18.675 | 18.675 | 0 | 1174 | `SystemServerTiming` | `isUserUnlocked-USER_SYSTEM` |
| 18.675 | 18.675 | 0 | 1174 | `SystemServerTiming` | `getUserSwitchability-0` |
| 18.833 | 18.833 | 0 | 707 | `SystemServerTiming` | `TM.isInCall` |
| 18.833 | 18.833 | 0 | 707 | `SystemServerTiming` | `hasUserRestriction-DISALLOW_USER_SWITCH` |
| 18.833 | 18.833 | 0 | 707 | `SystemServerTiming` | `getInt-ALLOW_USER_SWITCHING_WHEN_SYSTEM_USER_LOCKED` |
| 18.833 | 18.833 | 0 | 707 | `SystemServerTiming` | `isUserUnlocked-USER_SYSTEM` |
| 18.833 | 18.833 | 0 | 707 | `SystemServerTiming` | `getUserSwitchability-0` |
| 19.070 | 19.070 | 0 | 708 | `SystemServerTiming` | `TM.isInCall` |
| 19.070 | 19.070 | 0 | 708 | `SystemServerTiming` | `hasUserRestriction-DISALLOW_USER_SWITCH` |
| 19.070 | 19.070 | 0 | 708 | `SystemServerTiming` | `getInt-ALLOW_USER_SWITCHING_WHEN_SYSTEM_USER_LOCKED` |
| 19.070 | 19.070 | 0 | 708 | `SystemServerTiming` | `isUserUnlocked-USER_SYSTEM` |
| 19.070 | 19.070 | 0 | 708 | `SystemServerTiming` | `getUserSwitchability-0` |
| 19.152 | 19.152 | 0 | 1239 | `SystemServerTiming` | `TM.isInCall` |
| 19.152 | 19.152 | 0 | 1239 | `SystemServerTiming` | `hasUserRestriction-DISALLOW_USER_SWITCH` |
| 19.152 | 19.152 | 0 | 1239 | `SystemServerTiming` | `getInt-ALLOW_USER_SWITCHING_WHEN_SYSTEM_USER_LOCKED` |
| 19.152 | 19.152 | 0 | 1239 | `SystemServerTiming` | `isUserUnlocked-USER_SYSTEM` |
| 19.151 | 19.152 | 1 | 1239 | `SystemServerTiming` | `getUserSwitchability-0` |
| 19.152 | 19.152 | 0 | 1239 | `SystemServerTiming` | `TM.isInCall` |
| 19.152 | 19.152 | 0 | 1239 | `SystemServerTiming` | `hasUserRestriction-DISALLOW_USER_SWITCH` |
| 19.152 | 19.152 | 0 | 1239 | `SystemServerTiming` | `getInt-ALLOW_USER_SWITCHING_WHEN_SYSTEM_USER_LOCKED` |
| 19.152 | 19.152 | 0 | 1239 | `SystemServerTiming` | `isUserUnlocked-USER_SYSTEM` |
| 19.152 | 19.152 | 0 | 1239 | `SystemServerTiming` | `getUserSwitchability-0` |
| 19.163 | 19.164 | 1 | 708 | `SystemServerTiming` | `TM.isInCall` |
| 19.164 | 19.164 | 0 | 708 | `SystemServerTiming` | `hasUserRestriction-DISALLOW_USER_SWITCH` |
| 19.164 | 19.164 | 0 | 708 | `SystemServerTiming` | `getInt-ALLOW_USER_SWITCHING_WHEN_SYSTEM_USER_LOCKED` |
| 19.164 | 19.164 | 0 | 708 | `SystemServerTiming` | `isUserUnlocked-USER_SYSTEM` |
| 19.163 | 19.164 | 1 | 708 | `SystemServerTiming` | `getUserSwitchability-0` |
| 19.185 | 19.186 | 1 | 1226 | `SystemServerTiming` | `TM.isInCall` |
| 19.186 | 19.186 | 0 | 1226 | `SystemServerTiming` | `hasUserRestriction-DISALLOW_USER_SWITCH` |
| 19.186 | 19.186 | 0 | 1226 | `SystemServerTiming` | `getInt-ALLOW_USER_SWITCHING_WHEN_SYSTEM_USER_LOCKED` |
| 19.186 | 19.186 | 0 | 1226 | `SystemServerTiming` | `isUserUnlocked-USER_SYSTEM` |
| 19.185 | 19.186 | 1 | 1226 | `SystemServerTiming` | `getUserSwitchability-0` |
| 19.192 | 19.192 | 0 | 1642 | `SystemServerTiming` | `TM.isInCall` |
| 19.192 | 19.192 | 0 | 1642 | `SystemServerTiming` | `hasUserRestriction-DISALLOW_USER_SWITCH` |
| 19.192 | 19.192 | 0 | 1642 | `SystemServerTiming` | `getInt-ALLOW_USER_SWITCHING_WHEN_SYSTEM_USER_LOCKED` |
| 19.192 | 19.192 | 0 | 1642 | `SystemServerTiming` | `isUserUnlocked-USER_SYSTEM` |
| 19.192 | 19.192 | 0 | 1642 | `SystemServerTiming` | `getUserSwitchability-0` |
| 19.215 | 19.215 | 0 | 708 | `SystemServerTiming` | `TM.isInCall` |
| 19.215 | 19.215 | 0 | 708 | `SystemServerTiming` | `hasUserRestriction-DISALLOW_USER_SWITCH` |
| 19.215 | 19.215 | 0 | 708 | `SystemServerTiming` | `getInt-ALLOW_USER_SWITCHING_WHEN_SYSTEM_USER_LOCKED` |
| 19.215 | 19.215 | 0 | 708 | `SystemServerTiming` | `isUserUnlocked-USER_SYSTEM` |
| 19.215 | 19.215 | 0 | 708 | `SystemServerTiming` | `getUserSwitchability-0` |
| 19.343 | 19.343 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.security.FileIntegrityService` |
| 19.343 | 19.343 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.pm.Installer` |
| 19.343 | 19.343 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.os.DeviceIdentifiersPolicyService` |
| 19.343 | 19.343 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.flags.FeatureFlagsService` |
| 19.343 | 19.343 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.uri.UriGrantsManagerService$Lifecycle` |
| 19.343 | 19.343 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.powerstats.PowerStatsService` |
| 19.343 | 19.343 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.permission.access.AccessCheckingService` |
| 19.345 | 19.347 | 2 | 641 | `SystemServerTiming` | `broadcastIntent-0-android.intent.action.BOOT_COMPLETED` |
| 19.343 | 19.373 | 30 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.wm.ActivityTaskManagerService$Lifecycle` |
| 19.373 | 19.373 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.am.ActivityManagerService$Lifecycle` |
| 19.373 | 19.373 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.pm.DataLoaderManagerService` |
| 19.373 | 19.373 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.power.PowerManagerService` |
| 19.373 | 19.373 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.power.ThermalManagerService` |
| 19.373 | 19.373 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.recoverysystem.RecoverySystemService$Lifecycle` |
| 19.373 | 19.373 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.lights.LightsService` |
| 19.373 | 19.373 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.display.DisplayManagerService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.pm.verify.domain.DomainVerificationService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.pm.PackageInstallerService$Lifecycle` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.pm.UserManagerService$LifeCycle` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.om.OverlayManagerService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.resources.ResourcesManagerService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.sensorprivacy.SensorPrivacyService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.sensors.SensorService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.SystemConfigService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.BatteryService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.usage.UsageStatsService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.webkit.WebViewUpdateService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.CachedDeviceStateService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.BinderCallsStatsService$LifeCycle` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.LooperStatsService$Lifecycle` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.rollback.RollbackManagerService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.os.NativeTombstoneManagerService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.os.BugreportManagerService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.gpu.GpuService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.security.rkp.RemoteProvisioningService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.cpu.CpuMonitorService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.security.KeyChainSystemService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.BinaryTransparencyService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.telecom.TelecomLoaderService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.accounts.AccountManagerService$Lifecycle` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.content.ContentService$Lifecycle` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.deviceconfig.DeviceConfigInit$Lifecycle` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.DropBoxManagerService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.ecm.EnhancedConfirmationService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.power.hint.HintManagerService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.role.RoleService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.vibrator.VibratorManagerService$Lifecycle` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.alarm.AlarmManagerService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.devicestate.DeviceStateManagerService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.camera.CameraServiceProxy` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.bluetooth.BluetoothService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.connectivity.IpConnectivityMetrics` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.net.watchlist.NetworkWatchlistService$Lifecycle` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.pinner.PinnerService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.integrity.AppIntegrityManagerService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.logcat.LogcatManagerService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.inputmethod.InputMethodManagerService$Lifecycle` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.accessibility.AccessibilityManagerService$Lifecycle` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.StorageManagerService$Lifecycle` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.usage.StorageStatsService$Lifecycle` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.UiModeManagerService` |
| 19.375 | 19.375 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.locales.LocaleManagerService` |
| 19.376 | 19.376 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.grammaticalinflection.GrammaticalInflectionService` |
| 19.376 | 19.376 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.apphibernation.AppHibernationService` |
| 19.376 | 19.376 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.locksettings.LockSettingsService$Lifecycle` |
| 19.376 | 19.376 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.testharness.TestHarnessModeService` |
| 19.376 | 19.376 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.DeviceIdleController` |
| 19.376 | 19.376 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.devicepolicy.DevicePolicyManagerService$Lifecycle` |
| 19.376 | 19.376 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.texttospeech.TextToSpeechManagerService` |
| 19.376 | 19.376 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.wearable.WearableSensingManagerService` |
| 19.376 | 19.376 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.ondeviceintelligence.OnDeviceIntelligenceManagerService` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.speech.SpeechRecognitionManagerService` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.graphics.fonts.FontManagerService$Lifecycle` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.textservices.TextServicesManagerService$Lifecycle` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.textclassifier.TextClassificationManagerService$Lifecycle` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.NetworkScoreService$Lifecycle` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.NetworkStatsServiceInitializer` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.wifi.WifiService` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.wifi.scanner.WifiScanningService` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.wifi.p2p.WifiP2pService` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.ConnectivityServiceInitializer` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.ConnectivityServiceInitializerB` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.notification.NotificationManagerService` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.storage.DeviceStorageMonitorService` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.timedetector.TimeDetectorService$Lifecycle` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.location.LocationManagerService$Lifecycle` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.timezonedetector.TimeZoneDetectorService$Lifecycle` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.location.altitude.AltitudeService$Lifecycle` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.timezonedetector.location.LocationTimeZoneManagerService$Lifecycle` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.search.SearchManagerService$Lifecycle` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.wallpaper.WallpaperManagerService$Lifecycle` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.audio.AudioService$Lifecycle` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.soundtrigger_middleware.SoundTriggerMiddlewareService$Lifecycle` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.DockObserver` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.midi.MidiService$Lifecycle` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.adb.AdbService$Lifecycle` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.usb.UsbService$Lifecycle` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.SerialService$Lifecycle` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.twilight.TwilightService` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.display.color.ColorDisplayService` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.job.JobSchedulerService` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.soundtrigger.SoundTriggerService` |
| 19.378 | 19.378 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.trust.TrustManagerService` |
| 19.379 | 19.379 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.backup.BackupManagerService$Lifecycle` |
| 19.379 | 19.379 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.appwidget.AppWidgetService` |
| 19.379 | 19.379 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.voiceinteraction.VoiceInteractionManagerService` |
| 19.379 | 19.379 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.GestureLauncherService` |
| 19.379 | 19.379 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.SensorNotificationService` |
| 19.379 | 19.379 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.emergency.EmergencyAffordanceService` |
| 19.379 | 19.379 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.blob.BlobStoreManagerService` |
| 19.379 | 19.379 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.dreams.DreamManagerService` |
| 19.379 | 19.379 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.print.PrintManagerService` |
| 19.379 | 19.379 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.security.AttestationVerificationManagerService` |
| 19.379 | 19.380 | 1 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.companion.CompanionDeviceManagerService` |
| 19.380 | 19.380 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.companion.virtual.VirtualDeviceManagerService` |
| 19.380 | 19.380 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.restrictions.RestrictionsManagerService` |
| 19.380 | 19.380 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.media.MediaSessionService` |
| 19.380 | 19.380 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.media.MediaResourceMonitorService` |
| 19.380 | 19.380 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.biometrics.sensors.fingerprint.FingerprintService` |
| 19.380 | 19.380 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.biometrics.BiometricService` |
| 19.380 | 19.380 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.biometrics.AuthService` |
| 19.380 | 19.380 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.security.authenticationpolicy.AuthenticationPolicyService` |
| 19.380 | 19.380 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.pm.ShortcutService$Lifecycle` |
| 19.380 | 19.380 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.pm.LauncherAppsService` |
| 19.380 | 19.380 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.pm.CrossProfileAppsService` |
| 19.380 | 19.381 | 1 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.people.PeopleService` |
| 19.381 | 19.381 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.media.metrics.MediaMetricsManagerService` |
| 19.381 | 19.381 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.pm.BackgroundInstallControlService` |
| 19.381 | 19.381 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.media.projection.MediaProjectionManagerService` |
| 19.381 | 19.381 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.slice.SliceManagerService$Lifecycle` |
| 19.381 | 19.381 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.stats.StatsCompanion$Lifecycle` |
| 19.381 | 19.381 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.scheduling.RebootReadinessManagerService$Lifecycle` |
| 19.381 | 19.381 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.stats.pull.StatsPullAtomService` |
| 19.381 | 19.381 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.stats.bootstrap.StatsBootstrapAtomService$Lifecycle` |
| 19.381 | 19.381 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.incident.IncidentCompanionService` |
| 19.381 | 19.381 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.sdksandbox.SdkSandboxManagerService$Lifecycle` |
| 19.381 | 19.381 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.adservices.AdServicesManagerService$Lifecycle` |
| 19.381 | 19.381 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.ondevicepersonalization.OnDevicePersonalizationSystemService$Lifecycle` |
| 19.381 | 19.381 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_android.os.profiling.ProfilingService$Lifecycle` |
| 19.381 | 19.381 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.MmsServiceBroker` |
| 19.381 | 19.381 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.autofill.AutofillManagerService` |
| 19.381 | 19.381 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.credentials.CredentialManagerService` |
| 19.381 | 19.381 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.clipboard.ClipboardService` |
| 19.382 | 19.382 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.appbinding.AppBindingService$Lifecycle` |
| 19.382 | 19.382 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.tracing.TracingServiceProxy` |
| 19.382 | 19.382 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.policy.PermissionPolicyService` |
| 19.382 | 19.382 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.pm.StagingManager$Lifecycle` |
| 19.382 | 19.382 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.crashrecovery.CrashRecoveryModule$Lifecycle` |
| 19.382 | 19.382 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.app.GameManagerService$Lifecycle` |
| 19.382 | 19.382 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.safetycenter.SafetyCenterService` |
| 19.382 | 19.382 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.appsearch.AppSearchModule$Lifecycle` |
| 19.382 | 19.382 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.media.MediaCommunicationService` |
| 19.382 | 19.382 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.compat.overrides.AppCompatOverridesService$Lifecycle` |
| 19.382 | 19.386 | 4 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.healthconnect.HealthConnectManagerService` |
| 19.386 | 19.386 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.devicelock.DeviceLockService` |
| 19.387 | 19.387 | 0 | 655 | `SystemServerTimingAsync` | `ssm.onUnlockedUser-0_com.android.server.SensitiveContentProtectionManagerService` |
| 19.343 | 19.387 | 44 | 655 | `SystemServerTimingAsync` | `ssm.UnlockedUser-0` |
