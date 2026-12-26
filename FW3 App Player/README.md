# FW3 App Player

툴바에서 홈, 뒤로, 최근 앱, 앱 목록, 화면 회전, 음량을 조작합니다. F11로 전체 화면을 전환합니다. 창을 닫으면 Android가 별도 창으로 돌아갑니다. 기기까지 종료하려면 툴바에서 기기 끄기를 누르세요.

기기 설정의 기본 해상도는 시작 시 FW3 창이 있는 모니터의 해상도를 따릅니다. 창만 조절하면 화면 비율을 유지하면서 표시 크기가 바뀝니다. 모니터 변경이나 해상도, CPU, RAM, DPI, FPS 설정은 기기를 껐다가 다시 시작하면 적용됩니다. FPS는 가상 화면의 목표 주사율이며 실제 앱의 프레임 속도는 달라질 수 있습니다.

CLI에서 `config`로 다음 시작 설정을 확인합니다. `config auto`, `config fhd`, `config qhd` 또는 `config custom 1920 1080 240 4 4096 60`으로 변경할 수 있습니다. 예시의 숫자는 너비, 높이, DPI, CPU 코어, RAM(MB), FPS 순입니다.

Windows x64에서 WHPX와 호스트 GPU로 Google Play가 포함된 Android 15 가상 기기 한 대를 실행합니다. 시작 메뉴에서 FW3 App Player를 열고 Play 스토어에서 직접 로그인하거나 APK 한 개를 창에 끌어 놓으세요. 설치한 앱은 Android 앱 목록에서 실행합니다.

MSI는 런처와 CLI만 설치합니다. 처음 사용하는 PC에서는 [Android SDK 약관](https://developer.android.com/studio/terms)에 동의한 후 도구를 내려받습니다. SDK와 가상 기기는 문서의 `FW3 Data\FW3 App Player`에 저장하며 MSI 제거 후에도 유지됩니다. 부팅 시 RAM 스냅샷을 저장하지 않습니다. 기기 끄기로 종료해도 앱과 로그인 정보는 유지됩니다.

설치 폴더의 `fw3player.exe --help`에서 명령을 확인하세요. `start`, `play`, `install <file.apk>`, `run <package>`는 필요시 기기를 시작합니다. `list`는 사용자 앱 패키지를 출력하고 `status`, `accel`, `stop`은 상태 확인, 가속 확인, 종료에 사용합니다. `setup --accept-sdk-license`는 약관 동의 후에만 실행하세요.
