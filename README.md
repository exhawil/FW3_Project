# FW3 Project

FW3는 Windows x64용 C++ 데스크톱 앱 모음입니다. 각 앱은 독립적으로 빌드하고 설치할 수 있습니다. 앱은 공용 UI Core를 사용하며, 주요 작업은 CLI에서도 실행할 수 있습니다.

## 앱

| 앱 | 주요 기능 | CLI |
| --- | --- | --- |
| [FW3 App Player](FW3%20App%20Player/README.md) | Android 가상 기기와 APK 관리 | `fw3player` |
| [FW3 Compress](FW3%20Compress/README.md) | ZIP·7z 압축과 압축 풀기, RAR 열기, 탐색기 메뉴 연동 | `fw3` |
| [FW3 Design](FW3%20Design/README.md) | 도형과 간격 가이드로 LLM에 전달할 레이아웃 만들기 | `fw3design-cli` |
| [FW3 DocEdit](FW3%20DocEdit/README.md) | 문서와 메일 편집, MailClient 연동 | `fw3docedit` |
| [FW3 Guard](FW3%20Guard/DESIGN.md) | Windows 프록시를 통한 HTTPS 광고·추적 요청 차단 | `fw3guard` |
| [FW3 ImageEdit](FW3%20ImageEdit/README.md) | 이미지 편집, 레이어와 선택 영역 작업 | `fw3imgedit` |
| [FW3 ImageView](FW3%20ImageView/README.md) | 이미지 보기, 확대, 압축 파일 안의 이미지 열기 | `fw3image` |
| [FW3 MailClient](FW3%20MailClient/README.md) | 로컬 사서함, Gmail·IMAP·POP3·SMTP, 메일 가져오기 | `fw3mail` |
| [FW3 MediaPlay](FW3%20MediaPlay/FORMAT-SUPPORT.md) | 오디오·동영상 재생, 자막, 재생 목록 | `fw3media` |
| [FW3 Nexus Server](FW3%20Nexus%20Server/README.md) | Nexus 서버 상태 조회와 관리 | `fw3nexusctl` |
| [FW3 Search](FW3%20Search/README.md) | NTFS 파일 검색, 미리보기, 열린 파일 확인 | `fw3search-cli` |
| [FW3 SystemInfo](FW3%20SystemInfo/README.md) | 시스템 정보와 설치 프로그램, 서비스, 시작 항목 확인 | `fw3sysinfo` |
| [FW3 TextView](FW3%20TextView/README.md) | 텍스트·소스 코드·PDF 보기와 검색 | `fw3text` |
| [FW3 Transfer](FW3%20Transfer/README.md) | 같은 사설 네트워크의 Windows PC 간 파일과 폴더 전송 | `fw3lan` |
| [FW3 Wallpaper](FW3%20Wallpaper/) | 바탕 화면 시계와 위젯 제어 | `fw3wall` |
| [FW3 WSL2](FW3%20WSL2/README.md) | WSL 환경과 배포판 관리 | `fw3wsl` |

[FW3 CLI_Set](FW3%20CLI_Set/README.md)에서 `fw3-control apps`로 설치된 명령을 확인하고 `fw3-control run imageview info "사진.png"`처럼 실행할 수 있습니다. TextView는 Document Edit에 함께 설치됩니다.

[FW3 UI Core](FW3%20UI_Core/README.md)는 툴바, 테마, DPI 처리, 공용 컨트롤과 대화상자를 제공합니다. 앱 폴더와 UI Core는 같은 저장소 아래에 유지하세요. 공통 개발·CLI·패키징 규칙은 [AGENTS.md](AGENTS.md)에 있습니다.

## 빌드와 설치

Visual Studio 2022의 **Desktop development with C++**, Windows SDK, CMake 3.24 이상이 필요합니다. MSI를 만들려면 WiX 4를 준비하세요. Microsoft의 **x64 Native Tools Command Prompt**나 해당 도구가 PATH에 있는 PowerShell에서 실행합니다. 아래는 저장소 루트에서 SystemInfo를 빌드하는 예입니다.

```powershell
cmake -S "FW3 SystemInfo" -B "FW3 SystemInfo/build" -G "Visual Studio 17 2022" -A x64
cmake --build "FW3 SystemInfo/build" --config Release
cmake --build "FW3 SystemInfo/build" --config Release --target FW3SystemInfoMsi
```

- 지원 도구와 패키징 명령은 앱별 문서를 따르세요. Search는 `build.cmd`와 `build-installer.cmd`를 사용합니다. MediaPlay는 먼저 [의존성 빌드 스크립트](FW3%20MediaPlay/dependencies/build.ps1)를 실행합니다. Transfer MSI는 앱 문서의 WiX Firewall 확장이 필요합니다.
- Release 패키징이 끝나면 `FW3SystemInfo-Setup.msi`처럼 버전 번호 없는 MSI가 프로젝트 루트에 생성됩니다. MSI를 실행해 해당 앱을 설치하세요. 앱별 MSI와 실제 설치 파일 합계는 각각 10 MB(10,000,000바이트) 이하로 관리합니다.
- PST 변환기는 MailClient의 별도 빌드 대상입니다. 구성할 때 `-DFW3_BUILD_PST_CONVERTER=ON`을 추가하고 Release에서 `FW3PstConverterZip`을 빌드하세요. 사용법은 [MailClient 문서](FW3%20MailClient/README.md#pst-변환)에 있습니다.

## 데이터와 개발 변경

앱 설정과 사용자 데이터는 Windows의 **문서** 폴더 아래 `FW3 Data\<앱 이름>`에 보관합니다. 다른 PC로 옮길 때 필요한 앱 데이터는 별도로 복사하세요. 빌드 디렉터리, 로컬 MSI, 사서함과 개인 샘플은 Git에서 제외합니다.

커밋은 앱이나 작업 단위로 나누고 제목에 영향을 받은 앱을 적어 주세요. 공용 UI 및 CLI 계약을 함께 바꿀 때는 관련 앱의 변경도 같은 커밋에 포함하고, 영향을 받은 앱의 Release 빌드와 주요 사용 경로를 확인하세요.

## 라이선스

저장소의 라이선스는 [GNU GPL v3](LICENSE)입니다. 외부 라이브러리와 모델에는 각 공급자의 라이선스와 고지가 적용됩니다.
