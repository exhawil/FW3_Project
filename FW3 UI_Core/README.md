# FW3 UI Core

FW3 Windows 유틸리티용 C++20 / Win32 UI 기반입니다. `Fw3Ui.lib`는 앱에 정적 링크합니다. UI Core는 Windows SDK API만 사용하며, 폰트·이미지·설정 파일을 배포하거나 읽고 쓸 필요가 없습니다.

## Windows 앱 간 통신

모든 주 창은 생성 후 UI 스레드에서 `prepare_window`를 거칩니다. `show_window`가 내부에서 호출하므로 일반 창은 기존 호출을 유지합니다. 창을 나중에 표시하거나 백그라운드에서만 쓰면 `prepare_window`를 직접 호출합니다. 배치를 저장하지 않을 때는 profile에 nullptr를 전달합니다. IPC 등록과 해제는 Core가 창 수명에 맞춰 처리합니다.

호출 측은 `Fw3IpcClient.hpp`를 포함해 `fw3::ipc::targets(pid)`로 대상 목록을 얻고 선택한 창에 `fw3::ipc::call(target,"capabilities")`를 보냅니다. 호출은 동기식이므로 작업 스레드에서 실행합니다. 앱이 지원할 명령은 창 초기화 후 `fw3::ipc::extend`로 연결합니다. 콜백은 해당 창의 UI 스레드에서 실행됩니다. 창을 소유하는 동안 유효한 context와 정적 명령 목록을 전달하고, 편집 가능 상태와 입력 범위를 검사합니다. 창 메시지 인자를 명령으로 해석하지 않습니다.

프로토콜 1은 한 연결에 UTF-8 명령 하나와 JSON 응답 하나를 Windows 로컬 메시지 파이프로 교환합니다. 각 메시지는 최대 65536바이트입니다. 클라이언트는 필요한 공유 메모리를 연 뒤 1바이트를 보내 응답 수신을 확인합니다. 서버는 같은 Windows 세션, 로그인, 사용자와 무결성 수준을 요구합니다. 같은 사용자 권한으로 실행되는 프로그램은 별도 승인 없이 명령을 보낼 수 있습니다. 시간 초과 시 작업이 이미 반영됐을 수 있으므로 상태부터 확인합니다.

사용 예시는 [fw3-control](../FW3%20CLI_Set/README.md)에 있습니다.

## 화면 원칙

- **색상**은 화면 배경, 작업 표면, 텍스트, 구분선, 강조색으로 구성합니다. 기본 테마는 옅은 회청색 `#F4F6FA`와 흰색 표면에 파란색 `#2452CD`를 사용합니다. 어두운 테마는 같은 역할에 어두운 회청색과 밝은 파란색을 적용합니다. Windows 고대비 모드에서는 시스템 색을 우선합니다.
- **글꼴**은 Windows의 Segoe UI와 시스템 글리프 대체를 사용합니다. 본문·열 제목·버튼·보조 정보는 12 DIP, 화면 제목은 18 DIP입니다. 중요도와 상태는 글자·굵기·모양으로도 전달합니다.
- **크기**는 탐색기 세부 정보 보기의 밀도를 기준으로 잡았습니다. 명령과 파일 아이콘은 16 DIP, 목록 행은 28 DIP, 열 머리글은 26 DIP, 트리 행과 표준 버튼은 32 DIP입니다. 화면 여백은 32 DIP, 주요 영역 간격은 24 DIP입니다. 테두리는 1 DIP부터 시작합니다. 데모는 Windows 기본 문서·압축 아이콘을 사용합니다.
- **조작**은 화면의 주요 동작에 강조색 버튼을 사용합니다. 입력, 목록, 트리, 진행 표시줄은 Windows 기본 컨트롤을 유지합니다. 포커스, 눌림, 마우스 오버, 비활성 상태를 표시하고 도구의 주요 기능을 키보드로 조작할 수 있게 합니다.

## 빌드와 실행

`Fw3MediaToolbar.hpp`의 `MediaToolbar`는 영상 아래에 재생 위치, 현재 시간과 전체 길이, 재생·일시 정지, 볼륨, 전체 화면, 설정을 배치합니다. 앱은 명령 ID와 재생 상태를 전달하고 Win32 버튼과 슬라이더의 알림을 처리합니다.

`Fw3Dock.hpp`의 `DockPane`은 Win32 자식 컨트롤을 유지하면서 왼쪽·오른쪽 도킹, 독립 도구 창, 접기와 펼치기를 처리합니다. `create()`에 `canHide=false`를 전달하면 패널을 접거나 분리할 수 있으며, 분리 창을 닫을 때 마지막 위치로 다시 도킹합니다. 앱은 `dock_pane_layout` 통지를 받고 `body()` 안에 컨트롤을 배치합니다. `dock_pane_changed`를 받으면 `placement()`와 `collapsed()`를 기록하고, 다음 실행에서 `restore()`와 `set_collapsed()`로 복원할 수 있습니다.

`Fw3ColorPicker.hpp`의 `ColorPicker`는 채도·명도 영역과 색조·알파 슬라이더, HEX 입력으로 ARGB 색을 선택합니다. `create()`에 두 견본 이름을 전달하면 두 색을 독립적으로 관리합니다. 앱은 `color(ColorSlot)`으로 각 색을 읽고, `set_color()`로 활성 견본에 스포이드 값을 지정할 수 있습니다. 값 변경은 `color_picker_changed`로 전달합니다. `ToolLabel::colorSegment`와 `set_tool_button_swatch()`를 사용하면 다른 버튼에도 색과 투명도를 표시할 수 있습니다.

Visual Studio의 **x64 Native Tools Command Prompt**에서 이 폴더로 이동해 실행합니다. Windows 10/11 x64를 대상으로 하며 현재 Windows SDK가 필요합니다.

```cmd
mkdir build
cl /nologo /std:c++20 /utf-8 /permissive- /EHsc /O2 /MT /W4 /WX /Gy /Gw /DUNICODE /D_UNICODE /c /Fobuild\ Fw3Ui.cpp Fw3Save.cpp Fw3Capture.cpp Fw3Preview.cpp Fw3Dock.cpp Fw3ColorPicker.cpp Fw3MediaToolbar.cpp Fw3Tabs.cpp
lib /nologo /out:build\Fw3Ui.lib build\Fw3Ui.obj build\Fw3Save.obj build\Fw3Capture.obj build\Fw3Preview.obj build\Fw3Dock.obj build\Fw3ColorPicker.obj build\Fw3MediaToolbar.obj build\Fw3Tabs.obj
cl /nologo /std:c++20 /utf-8 /permissive- /EHsc /O2 /MT /W4 /WX /Gy /Gw /DUNICODE /D_UNICODE /Fobuild\Preview.obj /Febuild\FW3UiPreview.exe Preview.cpp build\Fw3Ui.lib /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTINPUT:controls.manifest /OPT:REF /OPT:ICF
```

`build\FW3UiPreview.exe`를 열면 샘플 파일 검색, 열 정렬, 테마 전환, 작업 진행과 취소를 체험할 수 있습니다. `Ctrl+F`는 검색창에 포커스를 두고, 검색창에서 `Esc`는 검색어를 지웁니다. 작업 미리보기에는 실제 파일 I/O가 없습니다.

공용 툴바 버튼은 Win32 상태 변경을 처리한 뒤 버퍼에서 그립니다. `--verify-tool-paint`는 선택, 비활성화, 눌림, 캡션 변경 중에 기존 프레임이 유지되는지 실제 픽셀로 확인합니다.

```cmd
start /wait "" build\FW3UiPreview.exe --verify
echo %ERRORLEVEL%
start /wait "" build\FW3UiPreview.exe --verify-tool-paint
echo %ERRORLEVEL%
```

종료 코드 `0`이면 검색, 정렬, 테마 전환, 진행 상태와 96·120·144·168·192·240·288 DPI에서 컨트롤 배치, 글꼴, 목록 행·머리글, 파일 아이콘 크기 검사에 통과한 것입니다. 배율 검사는 숨겨진 Win32 창에 각 DPI 값을 적용해 확인합니다.

## 앱에 연결하기

1. `Fw3Ui.hpp`를 포함하고 같은 MSVC 도구 집합과 런타임 옵션으로 빌드한 `Fw3Ui.lib`를 링크합니다. Common Controls v6 매니페스트가 EXE에 내장되도록 `/MANIFEST:EMBED`를 사용합니다. 반투명 자식 창을 사용하려면 실행 파일에 Windows 10 지원 선언이 필요합니다. 기존 매니페스트에 선언이 없으면 Core의 `controls.manifest`를 함께 링크합니다.
2. 매니페스트에서 Per-Monitor V2를 선언하거나 최초 `HWND`를 만들기 전에 `fw3::ui::enable_per_monitor_dpi()`를 호출합니다. 사용하는 공용 컨트롤 클래스는 앱에서 `InitCommonControlsEx`로 등록합니다.
3. 최상위 창마다 `Context`를 두고 `GetDpiForWindow`와 테마를 전달해 초기화합니다. 버튼은 `BS_OWNERDRAW`를 지정하고 `WM_DRAWITEM`을 `draw_button`으로 전달합니다. 입력창 색은 `WM_CTLCOLOREDIT`에서 적용하고, 목록·트리·진행률은 해당 스타일 함수로 초기화합니다.
4. `WM_DPICHANGED`가 오면 새 DPI로 리소스를 갱신하고 컨트롤에 글꼴을 다시 적용합니다. 이후 `release_previous_fonts()`를 호출하고, Windows가 제안한 창 위치·크기를 반영한 뒤 DIP 좌표에서 다시 배치합니다. 팔레트는 테마와 시스템 색 변경 시 갱신합니다. 동일한 DIP 배치는 모니터에 맞게 픽셀 단위로 반올림됩니다.
5. 일반 최상위 창은 생성과 초기 배치를 마친 뒤 `fw3::ui::show_window(hwnd, profile, show)`로 표시합니다. 공통 표시 함수가 처음에 위치·크기와 최대화 상태를 복원하고, 숨김·종료·Windows 세션 종료 시 저장합니다. 앱에서 닫기 메시지에 저장 코드를 추가할 필요가 없습니다. 컨트롤을 먼저 파괴하고 `Context`를 해제합니다.

### 창 배치

- `profile`은 내 문서의 `FW3 Data` 아래에 있는 고정 앱 설정 경로입니다. 메일 읽기나 옵션처럼 별도로 배치를 기억할 창은 고유한 경로를 사용합니다. 창 제목에 포함되는 문서 이름은 경로에 넣지 않습니다.
- 트레이 시작이나 시작 시 전체 화면 전환으로 표시를 미뤄야 할 때는 `prepare_window`로 먼저 초기화하고 반환된 표시 상태를 사용합니다. 한 번도 표시하지 않은 창은 기존 배치를 덮어쓰지 않습니다. 전체 화면에서 종료하면 제목 표시줄을 없애기 직전의 배치를 사용합니다.
- 자식 컨트롤, 임시 팝업, 바탕화면, 측정용 창 등 별도 위치가 필요한 창은 Win32 표시 방법을 사용합니다. 다른 프로세스로 창을 즉시 넘겨야 하는 경우에만 `flush_window_placement`로 먼저 저장합니다.

Win32 상세 목록의 행 높이는 작은 이미지 목록의 높이를 따릅니다. `LVS_SHAREIMAGELISTS`를 지정한 목록에 `DetailImages::reset`으로 DPI와 행 높이를 적용하고, `DetailImages::add`로 파일 아이콘을 추가할 수 있습니다. `DetailImages`는 목록보다 오래 유지합니다.

툴바는 `metrics::toolbarRow`(36 DIP)와 `metrics::toolbarButton`(28 DIP)을 기준으로 배치합니다. 앱이 네이티브 버튼과 명령 그룹을 배치하면 `style_tool_button`이 아이콘, 라벨과 버튼 상태를 그리고 `paint_toolbar`가 배경과 점 구분선을 그립니다. 툴바 입력란은 `paint_toolbar_field`로 테두리와 검색 아이콘을 그립니다. 아이콘만 표시하는 버튼에도 접근 가능한 이름으로 버튼 텍스트를 지정합니다. 메뉴를 여는 버튼에는 `ToolLabel::menu`를 지정합니다.

관련 명령과 입력란은 현재 DPI와 글꼴로 한 줄에 들어가면 한 줄로 표시합니다. 폭이 부족하면 그룹 단위로 줄을 바꾸고, 공간이 생기면 앞줄로 복원합니다. 작업 영역의 높이는 실제 줄 수를 따릅니다. 설정과 대화상자에도 같은 원칙을 적용합니다.

아이콘 버튼의 툴팁은 표시 시점의 버튼 텍스트를 사용합니다. 추가 안내나 단축키가 필요하면 `add_tooltip`으로 지정합니다. 직접 지정한 문구는 아이콘을 바꿔도 유지되므로 동작이 달라지면 `update_tooltip`으로 갱신합니다. 화면에 반복되는 설명은 툴팁으로 옮기고, 필드 이름과 현재 상태, 오류, 필수 조건, 중요한 경고는 화면에 남깁니다.

공용 버튼의 클릭 처리에서 `track_popup_menu`를 호출하면 같은 버튼을 다시 눌렀을 때 메뉴가 닫힙니다. 앱에서 입력 큐를 따로 처리하지 않습니다. 버튼 명령 밖에서 열거나 임시 버튼이 원래 버튼을 가릴 때만 해당 버튼을 `trigger`로 전달합니다.

`Fw3Tabs.hpp`의 `Tabs`는 문서 탭, 섹션 탭과 `ToolLabel::segment` 선택 버튼에 같은 활성 표시를 사용합니다. 아래쪽에 3 DIP 간격을 두고 전체 너비에 2 DIP 두께의 강조선을 그립니다. 문서 탭은 오른쪽 위만 직각으로 그리고 다른 세 모서리는 둥글게 유지합니다. `update()`에 `TabStatus::modified`를 전달하면 오른쪽 위에 빨간 삼각형을, `TabStatus::saved`를 전달하면 초록 삼각형을 표시합니다. 고대비에서는 채움과 윤곽으로 구분합니다. 탭 선택과 키보드 포커스는 Win32 탭 컨트롤이 관리하고, 선택 탭의 닫기 버튼은 `tab_close_requested`를 보냅니다.

`ToolbarLayout`에 이동 가능한 그룹과 DIP 너비를 전달하면 Core가 컨트롤 배치와 이동을 처리합니다. 후속 줄의 좌우 경계를 지정하면 공간이 부족한 그룹을 다음 줄에 배치합니다. 앱은 `rows()`를 기준으로 작업 영역을 배치하고 `toolbar_rows_changed`에서 작업 영역의 위치를 갱신합니다. `item()`은 검색 입력 테두리와 같은 그룹 안의 그리기 영역을 반환합니다. 앱은 배경을 그린 후 `paint`를 호출합니다. 기본 손잡이는 13 DIP 영역 중앙에 2 DIP 점 세 개를 세로로 배치합니다. 손잡이에 마우스를 올리거나 드래그할 때만 그룹 테두리를 표시합니다. 고대비 모드는 테두리를 유지합니다. 떠 있는 툴바에서도 `ToolbarLayout::paint_grip`을 사용합니다. 그룹 순서와 위치는 앱별 설정 키에 저장됩니다. 일부 그룹이 잠시 빠졌다가 돌아와도 기존 배치가 유지됩니다. `track_popup_menu`는 네이티브 팝업과 하위 메뉴를 현재 팔레트로 그립니다.

목록과 트리에는 `style_list`와 `style_tree`, 그 밖의 스크롤 창에는 `style_scrollbars`, 독립 세로 스크롤바에는 `style_vertical_scrollbar`를 적용합니다. 손잡이는 콘텐츠 위에 겹쳐 그리므로 일반 모드에서는 레이아웃에 스크롤바 공간을 따로 두지 않습니다. 평소에는 4 DIP와 불투명도 68%, 포인터가 올라오면 7 DIP와 92%를 사용하며 입력 폭은 16 DIP입니다. 고대비에서는 Windows 기본 스크롤바와 해당 공간을 유지합니다. 직접 스크롤 메시지를 처리할 때는 큰 범위의 위치가 잘리지 않도록 `scroll_track_position(hwnd, bar, info)`를 사용합니다.

`Context::apply_window_theme`는 자식 창까지 다시 그리도록 요청합니다. 즉시 전환할 때는 색상과 선택 상태를 모두 바꾼 후 보이는 창에서 `RedrawWindow`에 `RDW_UPDATENOW | RDW_ALLCHILDREN`을 지정합니다.

대화상자는 `DialogAppearance`에 테마를 전달하고 자식 컨트롤이 준비된 뒤 `apply(dialog, dpi)`를 호출합니다. DPI나 테마가 바뀌면 다시 호출합니다. 그룹 제목·테두리, 일반 텍스트 선택 상자와 펼친 목록, 레이블·입력란의 색을 UI Core에서 적용합니다. 네이티브 컨트롤이 선택, 키보드 입력, 접근성을 처리합니다. 오류 레이블의 컨트롤 ID를 생성자에 전달하면 팔레트의 오류색이 적용됩니다.

파일 저장은 `Fw3Save.hpp`의 `choose_save_file`을 UI 스레드에서 호출합니다. 앱은 포맷과 옵션의 고정 ID, 표시 이름, 확장자, 그리고 내 문서 `FW3 Data` 기준의 앱별 설정 폴더를 전달합니다. 원본 크기를 전달하면 배율별 가로 × 세로 크기와 보간 목록을 표시합니다. 앱은 `scaled_save_size`를 사용해 같은 해상도로 저장할 수 있습니다. `write_save_file`에 전달한 쓰기 함수가 성공하면 완성된 파일을 대상 경로에 반영합니다. 이후 `remember_save_file`을 호출하면 폴더, 포맷별 옵션, 배율, 보간을 다음 저장에 복원합니다. 대화상자는 덮어쓰기 확인과 확장자 검증을 처리하고 `S_FALSE`로 취소를 알립니다.

`Fw3Capture.hpp`의 `RegionCapture`는 50% 마스크, 사각 선택과 모서리 조절, 픽셀 격자, 완료 버튼을 제공합니다. 앱은 포인터 이벤트와 `CapturePlane`에 표시 영역, 이미지 픽셀 크기, 이미지 원점과 배율, 격자 표시 기준을 전달합니다. `choose_capture_grid`는 0~100% 설정 창을 엽니다. `selection`은 원본 좌표를 반환합니다. 저장 설정 화면은 `SaveDialogConfig::profileOnly`를 사용하고 실제 저장 시 `read_save_profile`로 폴더와 인코딩 옵션을 읽습니다.

`Fw3Preview.hpp`의 `PreviewPane`은 비율 맞춤 이미지와 압축 목록을 표시합니다. 이미지 CLI의 헤더는 `Fw3PreviewWire.hpp`를 참조하세요. `confirm_recycle`은 파일 이름을 보여 주고 **예**를 선택했을 때만 승인합니다.

`Preview.cpp`에 창 메시지 연결과 컨트롤 배치 예제가 있습니다.


## 패널 분할선

좌우 패널 경계는 `DividerDirection::vertical`, 상하 패널 경계는 `DividerDirection::horizontal`로 지정해 `create_pane_divider(parent, ui, direction)`로 만듭니다. 두께는 `ui.px(metrics::paneDivider)`로 계산하고 패널과 함께 배치합니다. Core가 손잡이 표시, 포인터 강조, 마우스 캡처와 프레임별 이동을 처리합니다. 앱은 `WM_NOTIFY`에서 `pane_resize`를 받아 `PaneResize`의 단계별로 너비와 레이아웃을 갱신합니다.

- `begin`에서 원래 설정과 화면에 표시된 너비를 기록합니다.
- `move`와 `commit`에서 시작점 기준 DIP 이동량인 `delta`를 사용합니다. 왼쪽·위 패널은 더하고 오른쪽·아래 패널은 뺍니다. 마지막 입력은 `commit`에 직접 전달되므로 이때 최종 배치를 적용하고 저장합니다.
- `cancel`에서는 원래 설정으로 복구합니다. 드래그를 중단하려면 분할선에 `WM_CANCELMODE`를 보냅니다.

## 문서 탭

`Fw3Tabs.hpp`와 `Fw3Tabs.cpp`의 `fw3::ui::Tabs`는 Windows 기본 탭 컨트롤에 공용 테마, DPI 크기, 닫기 버튼을 적용합니다. 앱은 탭 제목과 선택 상태를 넘기고 `TCN_SELCHANGE` 및 `ui::tab_close_requested`를 처리합니다. 탭의 그리기와 활성 탭의 닫기 버튼은 컨트롤에서 처리합니다. 같은 줄에서 탭을 전환하면 문서 탭, 섹션 탭, 선택 버튼의 밑줄이 같은 150ms 곡선으로 이동합니다. 이동 중 다시 선택하면 현재 표시 위치에서 이어집니다. 고대비이거나 Windows 애니메이션이 꺼져 있으면 즉시 이동합니다. 문서 데이터와 닫기 확인은 앱이 관리합니다.

## 애니메이션과 프레임 요청

버튼 등장, 활성 표시줄, 툴바 그룹 이동과 분할선의 `PaneFrameRequest`는 프로세스 안에서 Windows 바탕 화면 합성기(DWM)의 갱신 대기를 공유합니다. 정적 링크된 Core를 다시 빌드하면 기존 호출에 적용됩니다. 앱에서 별도 타이머나 프레임 옵션을 설정할 필요가 없습니다.

첫 요청이 Windows 스레드 풀에서 `DwmFlush`를 기다립니다. 대기가 끝나면 각 창의 UI 스레드에 메시지를 보내고, 아직 움직이는 객체만 다음 프레임을 요청합니다. 취소한 요청의 토큰은 무시합니다. 애니메이션 진행률은 `QueryPerformanceCounter`로 측정한 실제 경과 시간을 따릅니다. 입력이 밀려도 지나간 프레임을 재생하지 않습니다. 이 방식은 DWM 합성 주기를 따르며 모니터마다 별도의 수직 동기 신호를 구독하지 않습니다.

WebView2를 쓰는 앱은 `Fw3WebView.hpp`의 `create_webview_environment`로 환경을 만듭니다. 가로와 세로 모두 WebView2가 제공하는 Fluent 오버레이를 사용합니다. 본문 영역을 줄이는 스크롤바 여백을 따로 잡지 않습니다.

## 공통 디자인 검증

- 빌드 전 Core 폴더에서 `cmake -P VerifySharedUi.cmake`를 실행합니다. 앱이 탭과 WebView2를 직접 생성하거나 분할선과 스크롤바를 따로 그리는 알려진 패턴을 검사합니다.

- `FW3UiPreview.exe --verify-scrollbars`로 배율별 가로·세로 스크롤 입력, 손잡이 위치, 표시 전환과 콘텐츠 폭을 확인합니다.
- `FW3UiPreview.exe --verify-frames`로 동시에 요청한 분할선 32개의 최신 좌표, 취소와 재요청, UI 지연 중 활성 표시줄의 대상 변경, 마지막 프레임의 색상과 종료 후 추가 알림 여부를 확인합니다. 가로 및 세로 분할선 각각에서 연속 입력 120건과 마지막 좌표, 취소를 검사하고 문서 탭과 섹션 탭의 이동 중 위치와 재선택 결과를 확인합니다.

- 공용 객체의 개선 사항은 기본 동작으로 구현합니다. 앱은 기존 호출을 유지하고 다시 빌드해서 적용합니다. MSVC에서 `Fw3Ui.cpp`와 `Fw3Tabs.cpp`는 디버그 빌드를 제외하고 코드 크기를 우선합니다. 앱의 다른 번역 단위에는 영향을 주지 않습니다.
- `FW3UiPreview.exe --verify-menu`로 같은 버튼의 재클릭과 더블클릭, 다른 버튼으로의 입력 전달, 기본 툴팁과 명시한 툴팁의 우선순위를 확인합니다. `--verify`는 입력란 외곽선 대칭, 문서 탭 상태와 닫기 표시, 캡처 취소도 검사합니다. `--verify-tool-paint`는 콤보박스 선택 변경 중 잘못된 중간 화면이 드러나는지 검사합니다.
- `FW3UiPreview.exe --verify-placement`로 별도 테스트 창에서 위치·크기, 트레이 숨김, 전체 화면, 최대화, 최소화 및 숨김 시작을 검증합니다. 보이는 창은 메시지 루프에 들어가기 전에 부모와 자식 창의 첫 그리기가 끝났는지도 확인합니다.
- 일반 시작은 `ui::show_window`를 사용합니다. 첫 표시 동안에만 Windows 창 전환 효과를 생략하고, 표시 직후 그릴 영역이 남은 컨트롤을 함께 갱신합니다. 트레이로 시작해 표시를 미루는 경우에만 `prepare_window`로 배치를 먼저 복원합니다.
- 시작 성능은 동일한 배치와 데이터로 변경 전후 Release를 번갈아 실행해 확인합니다. 프로세스 실행부터 창 표시, 메시지 응답, 자식 창 그리기, 화면에 표시된 최종 픽셀까지의 시간을 구분합니다. 파일 열기나 세션 복구가 있는 앱은 실제 내용이 준비되는 시점도 별도로 측정합니다.

- 공통 UI의 기본값을 변경할 때는 공개 헤더, 직접 그리는 함수와 앱 호출부를 함께 조사합니다. 공용 버튼에는 `ToolIcon`을 사용합니다. 아이콘 추가 시 Design의 `icon_catalog`와 `fw3design-cli icons` 출력도 대조합니다.
- `FW3UiPreview.exe --verify`로 96·120·144·168·192·240·288 DPI에서 손잡이, 밝은 테마와 어두운 테마의 테두리, 줄 바꿈, 하단 정렬과 배치 복원을 검사합니다. `--verify-tool-paint`로 버튼 다시 그리기를 확인합니다. 실제 앱 창에서 손잡이 강조와 해제, 드래그 후 순서를 확인합니다.
- 이동 그룹은 Compress, Design, DocEdit과 통합 TextView, Guard, ImageEdit, ImageView, MailClient, MediaPlay, Nexus Server, Search, SystemInfo, Transfer에서 사용합니다. 메일 작성·서식과 파일 이력, 미디어 편집·재생, Transfer의 원격 화면과 Android 제어용 Windows 툴바도 포함합니다. Wallpaper와 WSL2의 고정 툴바에는 이동 손잡이를 추가하지 않습니다.
- 기능별 표현은 용도에 맞춰 유지합니다. ImageView와 Guard의 활성 탭 밑줄, 일반 선택 버튼, MediaPlay 전용 팔레트, Design의 실시간 색상 입력, Transfer의 장치 상태와 MailClient의 경고 표시를 구분합니다. 공통 색상, 모서리, 목록·입력 테두리와 스크롤바는 Core에서 관리합니다.
- 정적 링크를 사용하는 모든 Windows 앱의 Release 설치본을 갱신합니다. TextView는 DocEdit에 포함됩니다. 기존 MSI와 ProductVersion 및 UpgradeCode를 비교하고 MSI와 설치 파일 합계를 각각 확인합니다.
