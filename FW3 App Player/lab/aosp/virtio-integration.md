# FW3 AOSP의 VirtIO 통합과 ADB 제거

조사 대상은 현재 쓰는 Android 15 minigbm 이미지 `fw3-19A251DE5073`, FW3 App Player 0.2.30, Windows Android Emulator 37.3.10.0 (빌드 16970787), WHPX다. 설치된 QEMU는 `2.12.0-19097-g85fa07f04ef`라고 표시한다. 실행 중인 기기와 로컬 빌드 산출물은 읽기만 했다. 이 조사에서 새 채널의 왕복이나 성능은 실측하지 않았다.

## 1. VirtIO 통합과 ADB 완전 제거

### 현재 구성과 제거 경계

- 실행 중인 기기에 바인딩된 드라이버는 블록 5개, 입력 12개, 콘솔 2개, GPU·오디오·네트워크·가상 Wi-Fi·난수·vsock 각 1개다. 게스트에 `/dev/vsock`가 있다. `ro.boot.hardware.gltransport=virtio-gpu-pipe`, 앱과 합성 렌더러는 모두 `skiavk`다. 기존 장치들은 통합의 출발점이다.
- 현재 호스트의 ADB 서버는 5047에서, FW3Lab의 QEMU는 콘솔 5578과 ADB 연결 5579에서 각각 로컬 연결을 수신한다. 게스트의 `init.svc.adbd`는 `running`이다. QEMU 소스에서도 콘솔과 ADB 포트를 초기화하고 ADB 서버에 알리는 경로가 확인된다. 게스트에서 `adbd`만 없애면 호스트의 ADB 수신 경로가 남을 수 있다. [설치 QEMU가 표시한 리비전의 포트 설정](https://android.googlesource.com/platform/external/qemu/+/85fa07f04ef/android/android-emu/android/qemu-setup.cpp)
- FW3의 현재 `direct`는 ADB 셸을 통해 초기 접속 정보를 넘긴 뒤 Windows 루프백 TCP로 입력을 보낸다. 앱 목록·전경 이벤트, 파일 설치와 기기 제어에는 여전히 ADB를 사용한다. [채널 구현](../channel.hpp) · [입력 감시](../../wheel.hpp) · [CLI](../../player.cpp)
- **완전 제거의 경계는 FW3 AOSP 운영판 전체**로 잡는다. Windows 앱과 CLI, 에뮬레이터의 ADB 수신·등록, 게스트 정상 부팅과 복구 산출물, 신규 기기 준비·업데이트·진단이 범위다. 별도로 운영하는 Google Play 제품에서 ADB를 계속 사용하는 경우, 그 도구는 해당 제품에만 설치하고 FW3 AOSP 패키지 및 실행 경로와 분리한다.

### 전송 방식 판정

| 방식 | 확인한 근거 | 적용 판단 |
| --- | --- | --- |
| **VirtIO vsock** | 게스트의 transport가 현재 동작한다. 표시 리비전의 QEMU는 `virtio-vsock-pci`를 구성한다. 공개 Emulator 분기의 호스트 코드에는 vsock 스트림을 여는 내부 API가 있다. Windows 외부 앱에서 FW3용 스트림을 열 수 있는 범용 진입점은 현재 배포본에서 확인하지 못했다. [설치 QEMU 표시 리비전](https://android.googlesource.com/platform/external/qemu/+/85fa07f04ef/android-qemu2-glue/main.cpp) · [공개 Emulator 호스트 구현](https://android.googlesource.com/platform/external/qemu/+/emu-main-dev/android/android-emu/android/emulation/AdbVsockPipe.cpp) | **최종 우선안.** 기존 가상 장치를 재사용하는 FW3용 호스트 브리지와 게스트 리스너를 추가한다. 공개 분기의 내부 API를 설치본과 동일하다고 가정하지 않고, 빌드 가능한 리비전에서 호스트 브리지와 ADB 제거를 함께 검증한다. |
| **VirtIO serial** | 현재 게스트에 콘솔 드라이버가 바인딩되어 있고 설치 QEMU 바이너리에서 `virtserialport` 이름을 확인했다. 표시 리비전의 소스에 VirtIO 포트 등록과 Windows named pipe 구현이 있다. 현 배포 바이너리에서 두 기능을 FW3용 포트로 조합해 연결하는 실험은 완료하지 않았다. [포트 등록 소스](https://android.googlesource.com/platform/external/qemu/+/85fa07f04ef/android-qemu2-glue/main.cpp) · [Windows 파이프 코드](https://android.googlesource.com/platform/external/qemu/+/85fa07f04ef/qemu-char.c) | vsock 브리지 유지비가 높을 때 채택 가능한 최종 경로다. 이름 있는 포트로 장치를 찾아야 하며, 게스트의 생성 순서에 따라 달라지는 `/dev/vportXpY`는 고정하지 않는다. 별도 포트를 연결해도 호스트 ADB 수신 기능 제거는 별도 작업이다. |
| **Windows AF_HYPERV·에뮬레이터 gRPC** | Hyper-V 소켓과 Emulator의 가상 장치 제어 API는 각각 별도 인터페이스다. 게스트의 `AF_VSOCK`와 WHPX 사용 사실만으로 Win32 앱이 Hyper-V 소켓에서 이 VM에 바로 접속할 수 있다는 근거는 없다. [Microsoft Hyper-V 소켓](https://learn.microsoft.com/en-us/windows-server/virtualization/hyper-v/make-integration-service) · [Emulator 제어 API](https://developer.android.com/studio/run/emulator-console.html) | VM 수명 주기나 제한된 에뮬레이터 기능에는 검토할 수 있다. 게스트 앱 관리용 VirtIO 채널을 대신하는 경로로 채택할 근거는 부족하다. |

권장 데이터 경로는 `FW3 GUI / CLI → Win32 브로커 → 로컬 IPC → QEMU FW3 브리지 → VirtIO vsock → Android FW3 서비스 → Android 시스템 API`다. 키보드, 포인터, 게임패드의 일반 입력은 기존 에뮬레이터 입력 장치 경로를 사용한다. QEMU의 VM 제어와 게스트 앱 관리는 각각 독립적으로 처리하면, Android 서비스가 멈춰도 해당 VM만 종료하거나 복구할 수 있다.

### Windows·QEMU·Android 작업 범위

| 현재 기능 | ADB 없는 경로 | 확인할 동작 |
| --- | --- | --- |
| `start/status/prepare`, 소유 기기 판정 | QEMU 프로세스 핸들과 런별 식별자, 버전 협상, 준비 이벤트 | 시스템 초기화와 입력 채널 준비, Home 카탈로그 첫 프레임을 구분한다. 이전 VM의 이벤트를 새 부팅에 적용하지 않는다. 신규 볼륨만 사전 준비한다. |
| `stop/suspend/resume`, 화면 장애 복구, 회전 | 에뮬레이터 내부 VM 제어를 로컬 브로커의 한정된 명령으로 노출 | X는 완전 종료다. 정상 종료는 게스트 저장 완료와 호스트 프로세스 종료를 확인한다. 게스트 불응 시 같은 QEMU 프로세스만 대상으로 복구한다. 회전·해상도와 전환 합성 회귀를 확인한다. |
| `run/list/catalog`, 홈과 시작 메뉴 | Android의 LauncherApps·패키지·활동 상태를 구조화한 이벤트 | 한 번 초기 목록을 받고 이후 설치·제거·라벨·아이콘 변경분을 전달한다. 전용 창 실행 시 요청 수신과 대상 앱의 첫 윈도우 표시를 구분한다. 상태 이벤트 재연결 후 전체 목록을 재동기화한다. |
| 최근 앱·닫기·포커스·미리보기 | Android 내부의 권한 있는 작업 서비스와 기존 FW3 Home UI | 작업 ID와 사용자·패키지를 함께 검사한다. 앱은 task 단위로 닫는다. 미리보기는 Android 안에서 렌더링하고 캡처 제한을 유지한다. 기존 앱 실행 이력은 유지한다. |
| APK 설치·업데이트 | FW3 서비스가 Android PackageInstaller 세션에 제한된 버퍼로 스트리밍 | 설치 요청·세션 커밋·최종 결과를 구분한다. 서명·대상 ABI·권한·사용자 승인과 업데이트 정책을 Android가 적용한다. 전송 중 종료·취소·저장 공간 부족을 처리하고 중복 커밋을 막는다. 현재 단일 APK 지원 범위를 먼저 보존한다. [PackageInstaller 세션](https://developer.android.com/reference/android/content/pm/PackageInstaller.Session) |
| 휠·뒤로가기·홈·화면 키보드·음량 | FW3가 제공하는 입력 이벤트 또는 권한이 한정된 Android 인터페이스 | 휠은 입력 준비 확인 뒤에만 가로채고 표준 입력 의미를 유지한다. 상태 응답을 받기 전에는 휠을 유실시키지 않는다. 화면 키보드 설정은 원격 사용 때 다시 켤 수 있게 유지한다. |
| 서비스 조정·진단·부팅 계측 | FW3 제품 설정과 구조화된 상태·진단 이벤트, QEMU 호스트 로그 | `trim/restore-services`가 담당하는 범위를 검토해 빌드 설정 또는 이름이 정해진 설정으로 이관한다. 빌드·시험 스크립트 역시 운영 부팅에서 ADB를 전제하지 않는다. 부팅 실패 때 호스트에서 장애 시점을 읽을 수 있어야 한다. |

Windows의 로컬 IPC는 사용자·세션에 한정한 ACL과 원격 접속 거부를 적용하는 named pipe가 후보이다. QEMU 쪽 IPC와 게스트 채널도 해당 VM 수명에 바인딩한다. Android에서는 새 서비스에 전용 SELinux 도메인을 부여하고 트랜스포트와 시스템 권한을 분리한다. 패키지 관리·태스크 관리·입력 주입은 필요한 권한만 호출별로 부여한다. 버전·최대 메시지 길이·타임아웃·취소를 정의하고, 일반 셸·임의 파일 읽기·무제한 포트 전달은 운영 프로토콜의 기능에 포함하지 않는다. [Windows named pipe](https://learn.microsoft.com/en-us/windows/win32/api/namedpipeapi/nf-namedpipeapi-createnamedpipew) · [AOSP SELinux 서비스 정책](https://source.android.com/docs/security/features/selinux/customize)

### ADB 제거를 완료로 볼 기준

1. **Windows**에서 FW3 AOSP의 설치·시작·앱 관리가 platform-tools 없이 동작한다. AOSP 실행 중 `adb.exe` 프로세스·서버·에뮬레이터 탐색·셸·파일 전송을 호출하지 않는다. `configured()`의 ADB 파일 요구, 사용자 설정 환경 변수, 초기 설치 패키지 의존성과 테스트 스크립트도 포함한다.
2. **FW3용 QEMU**에서 ADB 포트의 bind, 서버 등록, 게스트 ADB 준비 폴링과 해당 진단 경로를 제거한다. 순정 실행기가 제공하는 `-no-direct-adb`는 도움말상 외부 ADB를 사용하는 선택이다. FW3용 런타임에는 실제로 ADB 구동 경로가 빠져 있어야 한다. 공개 리비전 소스와 설치본의 일치 범위를 확인한 뒤 변경한다. GUI 내부 스크린샷·앱 설치 등 ADB를 쓰는 항목도 FW3 경로로 연결하거나 해당 UI 도달 경로에서 제거한다. [초기화·포트 소스](https://android.googlesource.com/platform/external/qemu/+/85fa07f04ef/android/android-emu/android/qemu-setup.cpp)
3. **Android 산출물**에서 `adbd`, ADB APEX와 실행 트리거, ranchu ADB 키 준비, ADB용 USB 구성·무선 디버깅·복구 sideload를 의존성까지 확인해 제거한다. 현재 산출물의 `com.android.adbd.capex`는 3,125,248바이트이며 `libadbd_auth.so`와 `libadbd_fs.so`도 있다. ART의 `libadbconnection_client` 링크와 복구의 `minadbd`는 별도 추적 대상이다. ADB 소스 디렉터리를 제품 트리에서 일괄 삭제하면 참조가 먼저 깨질 수 있다. 목표는 배포 산출물과 실제 실행 경로를 모두 비우는 것이다. 복구는 Windows 쪽 이미지 보존·교체와 게스트 정상 종료를 검증한 뒤 전환한다. [ADB APEX 구성](https://android.googlesource.com/platform/packages/modules/adb/+/refs/tags/android-15.0.0_r36/apex/Android.bp) · [AOSP 복구 구성](https://android.googlesource.com/platform/bootable/recovery/+/refs/tags/android-15.0.0_r36/Android.bp)
4. **실제 사용 검증**은 새 기기와 기존 데이터 기기 각각에서 수행한다. 홈·전용 창·APK 설치/업데이트·최근 앱·페이지 이동·휠·게임패드·오디오·네트워크·캡처·완전 종료를 확인한다. 호스트 ADB 포트와 게스트 ADB 아티팩트 부재, ADB 없이 기동 로그 확보, 채널 강제 끊김 후 회복, 앱 설치 중 취소를 확인한다. 커스텀 에뮬레이터 런타임은 앱 MSI의 10 MB 제약에 맞춰 FW3 Data의 시스템 런타임으로 관리하는 기존 배치 구조를 검토한다.

## 2. VirtIO에서 더 개선할 수 있는 부분

| 우선순위 | 최적화 | 현재 근거와 판단 | 확인할 지표 |
| --- | --- | --- | --- |
| **1** | **부팅 준비 신호와 실행 경로** | Windows 앱이 장치·부팅·화면·입력 상태를 따로 조회하고 입력 JAR를 확인한 뒤 화면을 드러낸다. 한 연결에서 준비 상태를 전달하고, 시작 메뉴와 아이콘 동기화는 홈 표시 뒤로 넘긴다. 부팅 준비 이벤트에는 카탈로그가 반영된 홈 프레임과 입력 포커스를 포함한다. | 시작 클릭 → 조작 가능한 홈, 각 준비 이벤트 → 실제 Windows 프레임, 호스트 프로세스 생성 수·데이터 왕복 수. |
| **2** | **입력 장치 수와 마우스 경로** | 현재 입력 인스턴스 12개와 앞선 부팅 로그의 다중 터치 장치를 확인했다. 표시 리비전에서 VirtIO 마우스와 다중 터치 장치 분기가 존재한다. PC 프로필에서 필요 없는 터치 인스턴스를 줄일 수 있는지 검증한다. 앱의 터치 에뮬레이션 호환성, 절대 좌표, 마우스 버튼·휠, 게임패드 기능을 보존한다. [에뮬레이터 입력 장치 구성](https://android.googlesource.com/platform/external/qemu/+/85fa07f04ef/android-qemu2-glue/main.cpp#637) | 최초 휠 이벤트 누락, Windows 입력부터 앱 화면 반응까지의 중앙값·p95, 해상도 전환 중 좌표 오차, 120/240단위 휠과 고해상도 휠. |
| **3** | **명령·설치·진단 트래픽 분리** | 부팅·입력 명령이 APK 스트림이나 로그 전송 뒤에 쌓이면 입력이 밀린다. 독립된 연결에 크기·대기열 한도를 두고 APK는 세션 스트림으로 직접 전달한다. 아이콘은 크기와 변경 여부를 기준으로 캐시한다. 목격한 트래픽에서 이득이 있을 때만 배치 크기를 조정한다. [VirtIO 표준의 큐와 알림](https://docs.oasis-open.org/virtio/virtio/v1.3/virtio-v1.3.html) | 큰 APK 설치 중 휠 p95, 처리량과 CPU, 최고 메모리, 재접속 시간과 중복 설치 발생 여부. |
| **4** | **VirtIO 블록·NVMe** | 5개 블록 장치는 시스템·vendor·data 등의 파티션과 연결되므로 계약을 확인한 뒤에만 바꾼다. 이미지 읽기, QCOW2 메타데이터, Windows I/O, 첫 마운트를 분리 측정한다. 지원되는 I/O 스레드와 큐 수는 현재 포크에서 조회해 비교한다. 업스트림 QEMU 9.0의 큐별 I/O 스레드 기능은 설치 포크에서 확인되지 않았다. 파일시스템 동기화·검증·복구를 보존한다. [QEMU 9.0 변경 사항](https://www.qemu.org/2024/04/23/qemu-9-0-0/) | 시작 구간의 디스크 지연·읽기량, 큐별 사용량, Android 앱 설치, 호스트 CPU와 종료 후 데이터 일치. |
| **5** | **VirtIO GPU 버퍼와 화면 경로** | minigbm·gfxstream·Vulkan·VirtIO GPU가 이미 동작한다. 프레임을 별도 IPC에 복제하지 않고, 화면 전환·앱 캡처·리사이즈에서 버퍼 수명, 펜스 대기와 읽기 복사를 추적한다. 일반 QEMU의 Venus/virgl 옵션은 현 gfxstream 경로에서 검증된 옵션으로 취급하지 않는다. [QEMU VirtIO GPU 구현별 조건](https://www.qemu.org/docs/master/system/devices/virtio/virtio-gpu.html) | 첫 합성 프레임, 리사이즈 p95, 긴 이미지 페이지 이동 중 QEMU private commit·게스트 그래픽 메모리·GPU 전용/공유 메모리, 앱 종료 후 회수. |
| **6** | **가상 네트워크·오디오와 큐 미세 조정** | 실측으로 CPU나 드롭이 높은 장치부터 큐와 버퍼를 조정한다. 가상 Wi-Fi는 앱의 연결 유형과 권한 판단에 관여할 수 있다. 적은 오디오 버퍼는 드롭을 늘릴 수 있다. packed ring, 이벤트 억제, 멀티큐, vhost 계열은 기기별 협상과 Windows 백엔드 지원을 확인한 뒤 A/B 한다. [OASIS VirtIO 기능 협상](https://docs.oasis-open.org/virtio/virtio/v1.3/virtio-v1.3.html) · [QEMU VirtIO 백엔드](https://www.qemu.org/docs/master/system/devices/virtio/) | 네트워크 전송 중 입력 지연과 DNS, 재생·유휴 CPU, 오디오 끊김·동기, vCPU 인터럽트 수. |

**실행 순서**는 Windows에서 FW3용 로컬 브리지와 게스트 채널이 양방향으로 연결되는 증명, ADB 호출 전수 이관, ADB 없는 에뮬레이터와 이미지 산출물 검증, 장치별 성능 최적화다. 첫 통신 실험은 현재 사용자 볼륨과 별도인 기기에서 실시한다. 이후 기존 사용자 볼륨으로 같은 실제 경로를 확인한다.

**비교 기준**은 현재 기기의 `AOSP 시작 버튼 → FW3 홈 앱 타일이 표시되고 실제 실행 가능` **21.26초**다. 기존 상세 추적의 시작→첫 커널 로그 5.697초는 다른 초기 데이터·창 조건에서 나온 단계별 기록이다. 두 수치를 빼서 ADB 절감량을 계산할 수 없다. 다음 계측에는 Windows 고해상도 시계 기준으로 버튼 입력, QEMU 생성, 커널 첫 로그, 채널 연결, 홈 프레임·첫 앱 프레임을 기록한다. 전용 연결을 도입한 효과와 ADB 구성 요소까지 제거한 효과를 각각 측정한다. 단일 부팅은 단일 관측값으로 표기하고, p95는 충분한 반복이나 입력 이벤트 표본이 확보된 구간에만 제시한다. [기존 상세 계측](boot-sequence.md) · [최적화 전후 비교](boot-optimization-result.md)
