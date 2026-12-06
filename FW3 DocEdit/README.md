# FW3 Document Edit

## 메일 문서

FW3 MailClient 0.2 이상을 설치하면 **확장자 선택 → FW3 Mail**, **새 문서 유형 → 메일** 또는 **Ctrl+Shift+N**으로 메일을 작성할 수 있습니다. 받는 사람, 참조, 숨은 참조, 제목, 본문과 첨부를 작성한 뒤 **초안 저장**을 누르면 MailClient 초안으로 저장됩니다. **MailClient에서 보내기**는 해당 초안을 MailClient에서 열고, **초안 보내기**에서 발송을 확인합니다.

MailClient에서 받은 메일을 열면 Document Edit에서 본문, HTML 원본과 첨부 파일을 볼 수 있습니다. **편집용 초안**으로 받은 메일을 바탕으로 작성하거나, MailClient에서 회신과 전달을 시작할 수 있습니다.

FW3 TextView와 함께 사용하는 Windows 텍스트 편집기입니다. 실행하려면 FW3 TextView가 설치되어 있어야 합니다.

- TextView가 텍스트로 읽을 수 있는 파일을 열어 원본을 편집합니다. 확장자가 없는 텍스트 파일도 열 수 있습니다.
- 편집 화면은 TextView와 같은 파일명·확장자 감지, 구문 렉서와 테마별 색상을 사용합니다.
- 툴바의 **−**·**+**로 글자 크기를 조정합니다. 편집 화면과 미리보기에 함께 적용하며 다음 실행에도 유지합니다. `Ctrl+0`으로 기본값을 복원합니다.
- Markdown 편집 화면의 **굵게**, **기울임**, **밑줄**, **취소선** 그룹에서 한 줄 안의 선택에 서식을 적용하거나 해제합니다. 선택 없이 누르면 서식 안에 커서를 놓습니다. 굵게는 `Ctrl+B`, 기울임은 `Ctrl+I`로도 전환합니다. 밑줄은 HTML의 `<u>…</u>`로 저장합니다.
- 편집 중 Enter를 누르면 현재 줄의 앞쪽 탭과 공백을 새 줄에 그대로 이어 씁니다.
- 설정의 **라인에 줄 표시**를 켜면 각 원본 줄 아래에 구분선을 표시합니다. 자동 줄바꿈된 원본 줄은 마지막 화면 행 아래에만 선을 표시합니다.
- **미리보기** 또는 `Ctrl+M`으로 수정 중인 Markdown, JSON, 구분자 표, 자막 등을 TextView CLI의 텍스트 출력으로 확인합니다. **TextView에서 열기**는 저장된 파일을 TextView 창에서 엽니다.
- 툴바 왼쪽의 **새 파일** 아이콘이나 `Ctrl+N`으로 새 문서를 만듭니다. 확장자가 없으면 오른쪽 **확장자 선택**에 최근 사용 항목 최대 5개와 형식별 메뉴가 표시됩니다. 선택한 확장자를 구문 강조, 미리보기, 저장 이름에 적용합니다.
- 문서마다 탭을 사용합니다. 열려 있는 문서를 다시 열면 기존 탭으로 이동합니다. `Ctrl+Tab`과 `Ctrl+Shift+Tab`으로 탭을 전환하고, 활성 탭의 닫기 버튼이나 `Ctrl+W`로 닫습니다. 편집 내용, 커서, 실행 취소 기록과 자동 저장은 탭마다 유지됩니다. 탭 모서리는 미저장 변경 시 빨간색, 저장 상태일 때 초록색으로 표시합니다. 다시 실행하면 종료 당시의 탭 순서와 활성 탭을 복원합니다. 미저장 문서는 복구본에서 엽니다.
- **히스토리** 또는 `Ctrl+H`를 누르면 오른쪽에 **최근 파일**과 **복구본**이 표시됩니다. **최근 파일**은 원본을 열고, **복구본**은 별도로 저장된 내용을 편집할 수 있는 새 문서로 엽니다. 복구본 오른쪽의 휴지통이나 `Delete`를 누르고 확인하면 복구본을 삭제합니다.
- 파일마다 첫 복구본을 만들고 편집이 3초 동안 멈추면 같은 복구본을 갱신합니다. 기존 복구본을 열어 편집할 때도 같은 항목에 저장합니다. 앱을 종료하면 저장 확인 없이 모든 문서의 미저장 변경을 복구본에 기록한 뒤 종료합니다. 복구본은 내 문서의 `FW3 Data\FW3 Document Edit\History`에 저장합니다.
- `Ctrl+O` 열기, `Ctrl+S` 저장, `Ctrl+Shift+S` 다른 이름으로 저장을 지원합니다. 여러 파일을 선택하거나 창에 끌어 놓으면 각각 탭에서 열립니다.
- 기존 파일에 저장할 때 원본 인코딩, BOM과 수정하지 않은 줄바꿈을 유지합니다. 새 파일은 UTF-8로 저장합니다. 원본이 외부에서 바뀌었다면 다른 이름으로 저장할 수 있습니다.
- PDF는 TextView로 엽니다. Word와 Excel 편집은 후속 범위입니다.

## CLI

```powershell
.\fw3docedit.exe --help
.\fw3docedit.exe open '회의록.md'
.\fw3docedit.exe cat '회의록.md'
.\fw3docedit.exe render '회의록.md'
.\fw3docedit.exe info '회의록.md'
.\fw3docedit.exe formats
'새 내용' | .\fw3docedit.exe write '회의록.md'  # UTF-8 출력을 사용하는 PowerShell 7
```

`write`는 UTF-8 표준 입력으로 파일 전체를 기록합니다. 편집 화면과 `write`는 UTF-8 기준 최대 256 MiB까지 처리합니다. `cat`은 TextView의 출력을 스트리밍합니다.

## Release 빌드

Visual Studio 2022 C++ Build Tools, Windows SDK, CMake 3.21 이상, WiX 4와 같은 프로젝트의 FW3 UI_Core 및 FW3 TextView 소스가 필요합니다.

```powershell
cmake -S . -B build -G 'Visual Studio 17 2022' -A x64
cmake --build build --config Release --target FW3DocEditMsi
```

설치 파일 및 MSI 용량을 검사한 뒤 프로젝트 루트의 `FW3DocEdit-Setup.msi`를 교체합니다. 소스 편집 컨트롤은 TextView와 같은 Scintilla 소스를 사용합니다.

## MSI 업데이트

설치해서 사용할 새 MSI를 빌드할 때는 [공통 MSI 업데이트 규칙](../AGENTS.md#배포)을 따릅니다. installer.wxs와 CMakeLists.txt의 버전을 함께 올립니다.
