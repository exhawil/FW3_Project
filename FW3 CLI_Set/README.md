# FW3 CLI_Set

FW3 Windows 앱의 목록 키보드 탐색을 반복 측정하는 C++ 명령 모음입니다.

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
