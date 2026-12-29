# FW3 TextView

fw3text CLI와 FW3 Document Edit에 통합된 문서 보기 기능입니다. 텍스트 문서는 미리보기에서 **편집** 또는 Ctrl+E를 누르면 같은 탭에서 편집할 수 있습니다. PDF와 EPUB은 읽기 전용 탭으로 열립니다.

Windows용 읽기 전용 텍스트·PDF 뷰어입니다. 텍스트 파일을 열거나 창으로 끌어 놓으면 왼쪽에 원본 줄 번호가 표시됩니다. `Ctrl+O`로 파일을 열고 `Ctrl+M`으로 미리보기와 원본 보기를 전환합니다. 툴바의 −·+로 원본과 미리보기의 본문 및 줄 번호 크기를 바꾸고 `Ctrl+0`으로 기본 크기를 복원합니다.

툴바의 전체 화면 버튼이나 `F11`로 문서만 넓게 표시하고, `Esc` 또는 `F11`로 돌아옵니다.

툴바의 **자동 줄바꿈** 스위치 또는 `Alt+Z`로 긴 줄을 화면 너비에 맞춰 표시할 수 있습니다. 원본 줄 번호는 각 줄의 첫 부분에만 표시되며, 선택한 상태는 다음 실행에도 적용됩니다.

- `Ctrl+G`로 원본 줄 번호를 입력해 이동합니다. 파일을 다시 열면 마지막으로 화면 위에 표시했던 원본 줄을 복원합니다. 외부에서 파일이 바뀌면 상태 표시줄에 알림이 표시되고 `F5`로 같은 위치에서 다시 읽을 수 있습니다.
- 설정 왼쪽의 **히스토리** 또는 `Ctrl+H`를 누르면 최근에 연 파일 최대 100개가 오른쪽에 표시됩니다. 파일명 아래에는 마지막 저장 날짜와 원본의 바로 위 폴더가 표시됩니다. 항목을 클릭하거나 선택 후 `Enter`를 누르면 다시 열립니다. 패널 왼쪽 경계를 끌어 폭을 조정할 수 있습니다. **보관**은 선택한 파일을 내 문서의 `FW3 Data\FW3 TextView\Archive`에 복사합니다. **보관 항목**으로 전환하면 복사본을 열 수 있고, 파일명 아래에는 보관 날짜와 원본의 바로 위 폴더가 표시됩니다.
- 툴바의 돋보기나 `Ctrl+F`로 현재 표시 중인 본문을 검색합니다. 일치 항목 수를 확인하고 `F3`·`Shift+F3` 또는 검색창에서 `Enter`·`Shift+Enter`로 이동합니다. **Aa** 버튼으로 대소문자 구분을 켜고, `Esc`로 검색을 닫습니다.
- 미리보기 본문을 드래그하면 문장 일부나 표의 한 셀을 선택할 수 있습니다. `Ctrl+C`로 선택한 범위를 복사합니다. 줄 번호 영역을 드래그하면 줄 단위로 선택할 수 있습니다.
- Markdown 제목은 툴바의 목차 버튼이나 `Ctrl+Shift+O`로 탐색합니다. JSON 미리보기는 줄 번호 옆 화살표로 객체·배열을 접고 펼치며, HTML/XML 원본은 접기 여백에서 태그 블록을 접고 펼칩니다.
- 텍스트를 선택하고 형광 강조 메뉴에서 색을 지정합니다. `Ctrl+Shift+H`는 현재 색을 적용합니다. 최근 색과 강조 범위는 파일별로 저장되며 원본과 미리보기는 각각의 표시 범위를 복원합니다.

- Markdown은 제목, 인용, 중첩 목록, 체크리스트, 코드, 표, 인라인 서식과 링크 텍스트를 표시합니다. 이미지에는 대체 텍스트를 표시하며 HTML은 본문에 그대로 표시합니다.
- CSV·TSV·PSV는 열이 정렬된 표로 표시합니다. 여러 줄이 포함된 레코드의 줄 번호는 레코드가 시작되는 원본 줄을 가리킵니다.
- JSON·JSONC·JSONL·NDJSON은 구조에 맞춰 들여쓰기와 색상을 적용합니다. SRT·WebVTT는 시간 구간과 자막을 나누어 읽을 수 있습니다.
- Python, PowerShell, C/C++, Rust, SQL, 셸, HTML/XML, CSS, YAML, TOML 등은 해당 문법으로 구문을 강조합니다. 렉서가 접기 정보를 제공하는 형식은 줄 번호 옆에서 블록을 접을 수 있습니다. Python의 여러 줄 문자열과 PowerShell의 here-string도 구분합니다.
- 자동 감지는 파일명, 확장자, 일부 스크립트의 shebang을 사용합니다. **설정 → 원본 문법**에서 직접 문법을 지정할 수 있습니다. 매칭되는 문법이 없는 파일도 일반 텍스트로 표시합니다.
- 인코딩은 Unicode BOM, UTF-8, 일부 BOM 없는 UTF-16/32, Windows ANSI를 자동 감지합니다. 설정이나 CLI에서 직접 지정할 수 있습니다.

## PDF

- 암호가 걸린 PDF는 열 때 문서 암호를 입력합니다. 암호가 틀리면 다시 입력할 수 있습니다.

- **한 페이지 보기**와 **두 페이지 보기**를 전환할 수 있습니다. 두 페이지 보기에서는 1–2쪽, 3–4쪽 순으로 표시합니다. **전체 맞춤**, **너비 맞춤**, **높이 맞춤**, **실제 크기 100%**는 각각 아이콘으로 선택합니다. 툴바의 −·+ 또는 `Ctrl`+휠로 확대·축소합니다.
- 툴바 화살표, 키보드 `←`·`→`, 또는 `Page Up`·`Page Down`으로 페이지를 넘깁니다. 페이지 번호 버튼이나 `Ctrl+G`로 원하는 페이지를 엽니다. PDF를 다시 열면 마지막 페이지를 복원합니다. 히스토리와 보관도 사용할 수 있습니다.
- PDF에 내장 목차가 있으면 툴바의 목차 버튼이나 `Ctrl+Shift+O`로 엽니다. 항목을 선택하면 연결된 페이지로 이동합니다.
- PDF와 Markdown 목차는 본문 사이의 경계선을 드래그해 폭을 조정합니다. 마지막으로 조정한 폭을 저장합니다.
- PDF에서 드래그로 본문을 선택하고 `Ctrl+C` 또는 우클릭 **복사**로 클립보드에 복사합니다. 이미지 페이지는 처음 드래그할 때 Windows에 설치된 언어로 OCR을 실행하며, 인식 결과를 선택과 복사에 사용합니다.
- `Ctrl+F`로 PDF 본문을 검색하고 `F3`·`Shift+F3`로 이동합니다. 문서 내부 링크, 목차, 검색 결과로 이동한 뒤 `Alt+←`로 읽던 위치로 돌아가고 `Alt+→`로 다시 이동합니다.
- **연속 스크롤 보기**를 켜면 한 페이지 또는 두 페이지 묶음을 세로로 이어 읽을 수 있습니다. 본문을 선택하고 형광 강조 메뉴나 `Ctrl+Shift+H`를 사용하면 위치와 색을 앱 Data에 파일별로 저장합니다.
- 네이티브 PDFium으로 읽기 전용 페이지를 렌더링하고 인접 페이지를 미리 준비합니다.

## CLI

설치 폴더에서 다음 명령을 실행할 수 있습니다.

```powershell
.\fw3text.exe --help
.\fw3text.exe open '회의록.md'
.\fw3text.exe open --line 120 '스크립트.ps1'
.\fw3text.exe open --page 3 '문서.pdf'
.\fw3text.exe info '문서.pdf'
.\fw3text.exe cat --encoding 949 '기록.log'
.\fw3text.exe render --numbers '내용.md'
.\fw3text.exe render '데이터.csv' > '데이터.tsv'
.\fw3text.exe info '데이터.json'
.\fw3text.exe info --syntax '스크립트.ps1'
.\fw3text.exe find --query 'TODO' --match-case '스크립트.ps1'
.\fw3text.exe history
.\fw3text.exe history --archived
.\fw3text.exe archive '회의록.md'
.\fw3text.exe formats
```

암호가 걸린 PDF의 페이지 수는 `fw3text info --password-stdin '문서.pdf'`로 조회합니다. 표준 입력으로 UTF-8 암호 한 줄을 전달합니다.

`cat`은 원본 줄바꿈을 유지합니다. `render`는 Markdown의 읽기용 텍스트, 정렬된 JSON, TSV 레코드 또는 자막 큐를 출력합니다. 리디렉션 시 텍스트는 UTF-8이며, `info`는 JSON을 반환합니다. `formats`는 자동 감지에 사용되는 파일명 패턴과 렉서를 TSV로 출력합니다.

`find`는 원본에서 찾은 일반 문자열의 줄과 열을 TSV로 출력합니다. 줄과 열은 1부터 시작하며 열은 UTF-16 코드 단위로 셉니다. 대소문자는 기본적으로 구분하지 않습니다. 일치 항목이 없으면 빈 출력을 반환합니다.

`history`는 최근에 연 파일의 전체 경로를 최근순으로 한 줄씩 출력합니다. `--archived`를 추가하면 보관한 복사본의 전체 경로를 출력합니다. `archive`는 새 복사본의 전체 경로를 출력합니다. GUI와 CLI에서 보관하면 앱 Data 폴더의 `ArchiveLog.tsv`에 저장 시각(UTC), 원본 경로, 복사본 경로를 기록합니다.

## Release 빌드

Visual Studio 2022 C++ Build Tools, Windows SDK, CMake 3.21 이상과 WiX 4가 필요합니다. 이 폴더에서 다음을 실행합니다.

```powershell
cmake -S . -B build -G 'Visual Studio 17 2022' -A x64
cmake --build build --config Release --target FW3TextViewMsi
```

설치 파일 합계와 MSI가 각각 10,000,000바이트 이하일 때 프로젝트 루트의 `FW3DocEdit-Setup.msi`를 교체합니다.

Markdown 파서는 MIT 라이선스의 MD4C 0.5.3을 정적 링크합니다. 포함된 소스의 UTF-16 문자열 리터럴을 수정하고 수평 구분선과 코드 블록의 원본 줄 번호에 필요한 오프셋을 추가했습니다. [MD4C 0.5.3](https://github.com/mity/md4c/releases/tag/release-0.5.3)

원본 구문 보기는 Scintilla 5.6.9와 Lexilla 5.5.5를 정적 링크합니다. SciTE의 파일 패턴과 키워드에서 생성한 `syntax_catalog.inc`를 사용합니다. 카탈로그는 `py make-syntax-catalog.py <SciTE src 폴더> syntax_catalog.inc`로 다시 생성할 수 있습니다. [Scintilla·SciTE](https://www.scintilla.org/SciTEDownload.html) · [Lexilla](https://www.scintilla.org/Lexilla.html)

## MSI 업데이트

설치해서 사용할 새 MSI를 빌드할 때는 [공통 MSI 업데이트 규칙](../AGENTS.md#배포)을 따릅니다. `FW3TextViewMsi`는 [Document Edit](../FW3%20DocEdit/README.md)의 `FW3DocEditMsi`를 빌드합니다. 버전과 설치 파일은 Document Edit의 `CMakeLists.txt`, `docedit.rc`, `installer.wxs`에서 관리합니다. 기존 단독 설치본의 UpgradeCode는 통합 MSI의 `OLDTEXTVIEW` 검색에 유지합니다.
