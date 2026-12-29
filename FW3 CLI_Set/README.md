# FW3 CLI_Set

FW3 Windows 앱의 실행 중인 창을 제어하고 목록 키보드 탐색을 반복 측정하는 C++ 명령 모음입니다.

## 설치된 앱 간 연동

`apps`는 Windows용 CLI 16개의 `id`, `executable`, `windowExecutable`, `path`를 JSON 배열로 반환합니다. 이 중 TextView는 Document Edit에 포함됩니다. 설치 경로를 찾지 못한 명령의 `path`는 `null`입니다. `run`은 목록에 있는 ID만 받으며 현재 디렉터리나 PATH에서 실행 파일을 찾지 않습니다.

```powershell
$control = ".\FW3 CLI_Set\build\release\Release\fw3-control.exe"
& $control apps | ConvertFrom-Json | Format-Table
& $control run docedit --help
& $control run docedit find --query "결정 사항" -- "회의록.md"
& $control run imageview list "그림 모음.zip" | ConvertFrom-Json
& $control run imageview info "그림 모음.zip" --page 1
& $control run wallpaper status
& $control run wallpaper layout
& $control run mediaplay info-list "영상 1.mp4" "영상 2.mp4" | ForEach-Object { $_ | ConvertFrom-Json }
& $control run transfer history --json | ConvertFrom-Json
& $control run wsl2 settings --json | ConvertFrom-Json
```

`run APP COMMAND [ARG ...]`은 호출한 작업 디렉터리, 표준 입출력과 오류 스트림, 대상 명령의 종료 코드를 유지합니다. 바이너리 미리보기는 텍스트 변환 없이 읽으세요. 실행기에서 앱을 찾지 못하면 표준 오류와 코드 1을 반환합니다. SystemInfo처럼 관리자 권한이 필요한 명령을 일반 터미널에서 호출하면 자동으로 승격하지 않고 코드 5를 반환합니다. 관리자 터미널에서 다시 실행하세요.

새 명령은 해당 앱의 새 CLI가 설치되어 있어야 합니다. MediaPlay의 `info-list`는 입력 순서대로 한 줄에 JSON 객체 하나를 출력합니다. 성공하면 `path`와 단건 `info` 결과를, 열기에 실패하면 `path`, `info: null`, HRESULT 문자열 `error`를 반환합니다. 한 건이라도 실패하면 나머지 파일도 처리한 뒤 코드 1로 종료합니다. Wallpaper의 `layout` 조회는 실행 중인 앱이 없으면 저장된 설정을 읽습니다.

PowerShell 7.2 이상에서 `.\FW3 CLI_Set\test-apps.ps1`을 실행하면 설치된 CLI와 공용 실행기의 도움말, 파일 입출력, 오류, 미리보기 데이터를 비교합니다. 앱이 없으면 해당 경로를 건너뜁니다. 빌드한 DocEdit이 있으면 한글 경로와 따옴표가 들어간 검색어로 TextView의 결과와 비교합니다.

공용 프로세스 실행 함수와 IPC를 별도로 검증하려면 프로젝트 루트에서 다음 명령을 실행하세요. IPC 테스트에는 ImageEdit의 Release 빌드가 필요합니다.

```powershell
cmake --build "FW3 CLI_Set/build/release" --config Release --target fw3-test-launch fw3-test-preview
& ".\FW3 CLI_Set\build\release\Release\fw3-test-launch.exe"
& ".\FW3 CLI_Set\build\release\Release\fw3-test-preview.exe"
& ".\FW3 CLI_Set\test-ipc.ps1"
```

## 실행 중인 앱

`--app`은 등록된 GUI 실행 파일 이름으로 현재 세션의 FW3 창을 필터링합니다. 같은 앱 창이 여럿이면 `sessions --app APP`의 `hwnd`를 확인하고 `attach --app APP --hwnd HWND`로 지정하세요. TextView와 DocEdit은 통합 창을 공유합니다. 앱 ID는 창을 찾는 필터입니다. 기존 파이프 권한 검사와 PID 확인은 그대로 적용됩니다.

```powershell
$control = ".\FW3 CLI_Set\build\release\Release\fw3-control.exe"
& $control sessions
& $control sessions --app imageedit
& $control attach --app imageedit status
& $control attach --app imageedit --hwnd 5678 capabilities
& $control attach 1234 windows
& $control attach 1234 --hwnd 5678 capabilities
& $control attach 1234 status
& $control attach 1234 activate
& $control attach 1234 subscribe
```

`sessions`가 반환한 PID와 창 번호로 예시의 숫자를 대체합니다. 같은 PID에 등록된 창이 여러 개면 명령 앞에 `--hwnd HWND`를 지정합니다. `info`와 `status`는 현재 창의 프로토콜 버전, 프로세스, 제목, 표시 및 활성 상태를 반환합니다. `activate`는 표시된 창에만 요청할 수 있고 Windows 전경 전환 정책을 따릅니다. `subscribe`는 최초 상태와 이후 제목, 표시, 위치, 값, 닫힘 이벤트를 JSON으로 한 줄씩 출력합니다. 창을 닫거나 Ctrl+C를 누르면 끝납니다.

IPC를 포함해 빌드한 앱을 다시 실행해야 합니다. 관리자 권한 앱은 동일한 권한의 CLI에서 호출합니다. 같은 로그인과 권한을 가진 다른 로컬 프로세스도 호출할 수 있습니다.

## ImageEdit

```powershell
& $control attach 1234 canvas info
& $control attach 1234 brush 'stroke:21,100,100,smooth:167B72:20,50;270,50'
& $control attach 1234 canvas snapshot ".\preview.png"
& $control attach 1234 undo
& $control attach 1234 redo
```

현재 탭의 선택 영역과 활성 레이어를 따릅니다. `brush`는 ImageEdit의 stroke, taper 또는 stabilize 획 한 개를 받습니다. GUI 실행 취소 한 단계로 기록되며 자동 저장 명령을 보내지 않습니다. `canvas snapshot`은 합성된 원본 해상도 픽셀을 공유 메모리로 받아 CLI가 새 PNG 파일로 저장합니다. 기존 파일은 덮어쓰지 않습니다. 편집 중이거나 대상을 사용할 수 없으면 오류를 반환합니다.

두 프로그램의 Release 빌드 후 `pwsh -NoProfile -File ".\FW3 CLI_Set\test-ipc.ps1"`로 별도 테스트 창 두 개에서 확인할 수 있습니다.

## 목록 입력 측정

```powershell
cmake -S "FW3 CLI_Set" -B "FW3 CLI_Set/build/release" -A x64
cmake --build "FW3 CLI_Set/build/release" --config Release
$control = ".\FW3 CLI_Set\build\release\Release\fw3-control.exe"
& $control --help
& $control list-keys --pid $app.Id --control-id 742 --keys down,down,up,page-down,page-up --count 100 --interval-ms 35
```

`--pid`와 `--control-id`로 표시된 컨트롤 하나를 찾습니다. 컨트롤 ID가 없거나 중복되면 `--hwnd 0x1234`로 컨트롤의 HWND를 직접 지정합니다. `--keys`의 순서를 반복하며, `--count`는 전체 입력 횟수입니다.

- `--mode post`는 기본값입니다. 지정 컨트롤의 Windows 메시지 큐에 누름과 뗌을 보냅니다. 앱의 목록과 메시지 처리를 반복 검증할 때 사용합니다.
- `--mode input`은 Windows 입력 경로로 누름과 뗌을 보냅니다. 대상 컨트롤이 포그라운드에서 포커스된 동안 실행하며, 포커스가 바뀌면 오류로 종료합니다.

표준 출력의 CSV에 키 번호와 발송 마감·실제 발송 시간을 마이크로초로 기록합니다. 앱에서 기록한 목록 처리 CSV와 비교할 수 있습니다. 잘못된 대상, 포커스 변경, 메시지 발송 실패는 표준 오류와 비정상 종료 코드로 전달합니다.

FW3 MailClient의 주소록은 컨트롤 ID `742`, 파일 이력은 `106`을 사용합니다. 두 화면을 여는 명령과 앱 쪽 기록 방법은 [FW3 MailClient](../FW3%20MailClient/README.md#키보드-탐색-지연-측정)에 있습니다.
