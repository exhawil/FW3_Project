# FW3 App Player

## Windows에서 AOSP 앱 열기

시작 메뉴에서 앱 이름을 검색하거나 **FW3 Android** 폴더에서 선택하세요. App Player로 APK를 설치하거나 AOSP를 일반 모드로 시작하면 실행 가능한 사용자 앱을 등록합니다. Android 기본 앱과 Google Play 기기는 제외합니다.

전용 창 제목 표시줄을 우클릭하면 **바탕 화면에 바로가기 만들기**, **FW3 App Player로 전환**, **전체 화면 전환(F11)**을 선택할 수 있습니다. Alt + F10으로 홈에 돌아가면 일반 창으로 전환합니다. X는 AOSP 전체를 종료합니다. 한 번에 하나의 AOSP 창을 사용하며 다른 앱의 바로가기를 열면 해당 앱으로 전환합니다. minigbm 이미지에서는 앱 UI와 화면 합성에 Vulkan을 사용합니다. 구형 ranchu 이미지에서는 앱 UI를 Skia OpenGL로 그립니다. 새로 시작한 AOSP에서 창 관리자와 입력 포커스, 화면 합성 서비스가 준비됐는지 확인합니다. 화면이 계속 응답하지 않으면 Android를 한 번 재부팅하고 전용 앱을 다시 실행합니다. 이때 설치된 앱과 저장 데이터는 유지되며 저장하지 않은 작업은 사라질 수 있습니다. 복구 기록은 FW3 Data의 FW3 App Player\\Lab\\last-display-recovery.log에 남습니다.

| 명령 | 동작 |
|---|---|
| `fw3player --aosp shortcuts sync` | 실행 중인 기기와 시작 메뉴를 동기화하고 제거된 앱의 FW3 바로가기를 정리합니다. |
| `fw3player --aosp shortcuts desktop <package>` | 선택한 앱의 바탕 화면 바로가기를 만듭니다. |
| `fw3player --aosp run <package> --window` | 앱 전용 창을 엽니다. |

## 기기 시작

시작 메뉴의 **FW3 App Player**에서 Google Play 또는 AOSP를 선택합니다. **FW3 App Player - AOSP**와 **FW3 App Player - Google Play** 바로가기는 해당 기기를 바로 시작합니다. 같은 바로가기를 다시 열면 실행 중인 창으로 돌아갑니다. 두 기기는 동시에 실행할 수 있습니다. APK를 설치할 기기의 창에 파일을 놓으세요.

CLI는 기본으로 Google Play를 사용합니다. AOSP에는 `fw3player --aosp start`, `fw3player --aosp status`, `fw3player --aosp stop`을 사용하세요. 기존 `--lab`도 지원합니다. AOSP 바로가기는 별도로 준비된 FW3Lab 이미지가 필요합니다.

툴바의 앱 목록과 최근 앱은 Android의 FW3 Home Launcher 1.2에서 앱 아이콘과 함께 2×2로 표시됩니다. 작업 전환과 닫기에는 FW3 App Player 창이 열려 있어야 합니다. 홈과 목록은 상태 표시줄과 탐색 버튼을 숨깁니다. 태블릿에서 하단 제스처 막대가 남으면 Android 설정에서 3버튼 탐색을 선택하세요. 앱 이름이나 패키지를 검색하고 방향키와 Enter로 엽니다. 휠이나 Page Up·Page Down으로 페이지를 바꿉니다. 최근 앱에서는 × 또는 선택한 항목의 Delete로 해당 작업을 닫습니다. 저장하지 않은 내용은 잃을 수 있습니다. 홈, 시스템 개요, 여러 작업을 포함한 분할 화면은 닫기 대상에서 제외합니다.

최근 앱은 Android가 제공하는 마지막 화면을 표시합니다. 보호된 화면이나 미리보기가 없는 작업은 앱 아이콘으로 표시합니다. 홈 APK를 다시 빌드하면 `home/home_hash.hpp`가 갱신되므로 Windows CLI도 다시 빌드합니다. 두 빌드가 일치해야 미리보기가 동작합니다.

CLI의 `catalog`와 `tasks`는 작업 ID, 패키지, 이름을 탭으로 구분합니다. `focus-task --id <ID> <패키지>`, `close-task --id <ID> <패키지>`는 기기에서 ID와 패키지를 다시 확인합니다.

## FW3 Home Launcher

Android 15 x86_64용 별도 설치본 `FW3HomeLauncher-Android.apk`을 APK 설치로 추가하고 Android 기본 홈 앱으로 선택합니다. 기존 Pixel 홈은 Android 설정에서 다시 선택할 수 있습니다. FW3 홈은 검은 단색 위에 앱 아이콘과 이름을 표시합니다. 홈이 열릴 때 앱 이름을 Windows에 제공하기 위해 가상 기기 내 앱 전용 폴더의 labels.tsv를 갱신합니다.

빌드에는 PowerShell 7, JDK 17, Android 플랫폼 35, Build Tools 35.0.0과 NDK 28.2.13676358을 사용합니다. `home/build.ps1 -Sdk <SDK 경로> -Jdk <JDK 경로>`로 빌드합니다. 업데이트 서명에 필요한 home.p12와 home.dpapi는 Windows 사용자별 FW3 App Player 데이터 폴더에 보관하고 배포하지 않습니다.

툴바에서 홈, 뒤로, 최근 앱, 앱 목록, 화면 회전, 음량을 조작합니다. F11로 전체 화면을 전환하고 Alt + F10으로 홈에 돌아갑니다. AOSP는 창을 닫으면 진행 중인 명령을 마친 뒤 가상 기기까지 종료합니다. Google Play는 창을 닫으면 Android가 별도 창으로 돌아갑니다. 두 기기 모두 툴바의 기기 끄기로 가상 기기만 종료할 수 있습니다.

기기 설정의 **화면 키보드**는 기본으로 꺼져 있습니다. 원격 접속 시 켜고 저장하면 물리 키보드가 연결된 상태에서도 입력란에 화면 키보드가 표시됩니다. AOSP와 Google Play는 별도로 저장합니다. CLI에서는 `fw3player --aosp keyboard`로 저장값을 확인하고, 뒤에 `on` 또는 `off`를 붙여 변경합니다. Google Play는 `--aosp`를 생략합니다.

기기 설정의 기본 해상도는 시작 시 FW3 창이 있는 모니터의 해상도를 따릅니다. 창만 조절하면 화면 비율을 유지하면서 표시 크기가 바뀝니다. 모니터 변경이나 해상도, CPU, RAM, DPI, FPS 설정은 기기를 껐다가 다시 시작하면 적용됩니다. FPS는 가상 화면의 목표 주사율이며 실제 앱의 프레임 속도는 달라질 수 있습니다.

CLI에서 `config`로 다음 시작 설정을 확인합니다. `config auto`, `config fhd`, `config qhd` 또는 `config custom 1920 1080 240 4 4096 60`으로 변경할 수 있습니다. 예시의 숫자는 너비, 높이, DPI, CPU 코어, RAM(MB), FPS 순입니다.

Windows x64에서 WHPX와 호스트 GPU로 Google Play가 포함된 Android 15 가상 기기 한 대를 실행합니다. 시작 메뉴에서 FW3 App Player를 열고 Play 스토어에서 직접 로그인하거나 APK 한 개를 창에 끌어 놓으세요. 설치한 앱은 Android 앱 목록에서 실행합니다.

MSI는 런처와 CLI만 설치합니다. 처음 사용하는 PC에서는 [Android SDK 약관](https://developer.android.com/studio/terms)에 동의한 후 도구를 내려받습니다. SDK와 가상 기기는 문서의 `FW3 Data\FW3 App Player`에 저장하며 MSI 제거 후에도 유지됩니다. 부팅 시 RAM 스냅샷을 저장하지 않습니다. 기기 끄기로 종료해도 앱과 로그인 정보는 유지됩니다.

설치 폴더의 `fw3player.exe --help`에서 명령을 확인하세요. `start`, `play`, `install <file.apk>`, `run <package>`는 필요시 기기를 시작합니다. `list`는 사용자 앱 패키지를 출력하고 `status`, `accel`, `stop`은 상태 확인, 가속 확인, 종료에 사용합니다. `setup --accept-sdk-license`는 약관 동의 후에만 실행하세요.

## AOSP Lab

기존 Google Play 기기와 분리된 Android 15 x86_64 실험 환경입니다. FW3Lab AVD가 준비된 PC에서 `FW3AppPlayer.exe --lab`으로 엽니다. 기본 기기는 5576, Lab은 5578을 사용하며 둘 다 전용 ADB 서버 5047을 씁니다. Play 서비스와 ARM 전용 APK는 지원하지 않습니다.

- `fw3player --lab start`는 시작 또는 일시 정지 해제 후 홈을 엽니다. `suspend`는 메모리를 유지하고 `resume`은 현재 앱으로 돌아갑니다. `stop`은 종료합니다. Vulkan 가상 큐와 Quick Boot 스냅샷은 사용하지 않습니다.
- `fw3player --lab trim`은 기본 앱과 부가 기능을 비활성화합니다. `restore-services`로 복원합니다. 시스템 이미지 크기는 그대로입니다.
- Lab 창이 연결되면 `fw3player --lab direct apps`, `fw3player --lab direct key esc`, `fw3player --lab direct wheel 400 300 -1`처럼 명령을 전송합니다. `sent`는 전송 성공을 뜻합니다. 초기 연결, 패키지 관리, 최근 작업 조회에는 ADB가 필요합니다. 일반 키 입력은 에뮬레이터의 물리 키보드 경로를 유지합니다.
- Android 입력 어댑터를 변경하면 Android 35 SDK와 JDK 17로 `lab/build.ps1`을 실행한 다음 Windows 앱과 CLI를 빌드합니다.

### 시스템 이미지 빌드

Linux의 ~/android에서 repo init -u https://android.googlesource.com/platform/manifest -b refs/tags/android-15.0.0_r36 --depth=1 --no-clone-bundle --no-use-superproject 실행 후 lab/aosp의 sync.sh와 build.sh를 차례로 bash에서 실행합니다. 빌드 스크립트와 mouse.patch를 같은 폴더에 두세요. 로그는 ~/logs에 기록됩니다. WSL에서 스왑을 추가한 경우 재시작 후 활성화 여부를 확인하세요.

완성된 FW3-AOSP-15.zip과 SHA256 파일을 lab/aosp/stage.ps1로 확인하고 SDK 경로에 풉니다. -Activate는 종료된 FW3Lab의 기존 디렉터리를 백업하고 빈 데이터로 전환합니다. 새 기기에 FW3HomeLauncher-Android.apk를 설치하고 com.fw3.home/android.app.NativeActivity를 홈으로 지정해야 합니다.

### 한국어 경량판

`bash lab/aosp/build.sh --slim`은 빌드 중에만 두 경량 패치를 적용하고 FW3 Home을 제품 파티션에 넣습니다. 저장소 외부에서 실행할 때는 FW3_HOME_APK에 서명된 FW3HomeLauncher-Android.apk 경로를 지정하세요. 기본 언어는 ko-KR이며 언어 중립 리소스와 외부 APK는 유지됩니다. Launcher3와 Quickstep, UWB 가상 장치, 기본 앱 22개를 제외합니다. 키보드와 마우스, 게임패드 입력을 위해 Android 입력 계층을 유지합니다.

`lab/aosp/build.sh --slim-minigbm`은 FW3 경량판에 minigbm 그래픽 버퍼 할당기를 포함합니다. `lab/aosp/stage.ps1 -Minigbm -Activate`로 종료한 Lab을 백업하고 기존 Android 15 앱 데이터를 복사해 전환합니다. App Player는 이미지의 minigbm 설정을 읽고 앱 UI와 화면 합성에 Vulkan을 사용합니다. 경량판에는 FW3 홈이 포함됩니다.

신규 AVD를 활성화하면 `fw3player --aosp prepare`가 해당 기기의 사용자 볼륨을 처음 시작해 준비하고 종료합니다. 이미 앱 데이터가 있는 기기는 이 작업을 건너뜁니다. 준비가 중단되면 같은 명령으로 다시 실행할 수 있습니다. FW3 홈은 첫 화면을 표시한 뒤 앱 목록을 갱신하고, Windows 앱 목록용 라벨 파일은 내용이 바뀔 때만 별도로 저장합니다.

FW3 경량 minigbm 빌드는 사용하지 않는 테스트 모듈과 물리 MediaTek USB Wi‑Fi 모듈을 제외합니다. 가상 네트워크, GPU, 오디오와 입력 드라이버는 유지합니다. UWB 및 거리 측정 API는 앱 호환성을 위해 두고, UWB 가상 장치와 SystemServer 백엔드 리소스는 포함하지 않습니다.

AOSP에서 앱 위의 상태 표시줄과 그 여백을 없애려면 `lab/statusbar/build.sh <출력 APK 경로>`로 리소스 오버레이를 빌드합니다. 같은 FW3 AOSP 기기에 APK를 설치한 뒤 `cmd overlay enable --user 0 com.fw3.statusbar.overlay`로 활성화합니다. 설정은 AOSP 사용자 데이터에 저장됩니다. 표시줄을 되돌리려면 같은 명령에서 `enable`을 `disable`로 바꿉니다.
