# FW3 MailClient

Windows x64용 C++ 메일 클라이언트입니다. GUI와 `fw3mail` CLI는 같은 사서함을 사용합니다. 초기 사서함은 Windows 문서 폴더의 `FW3 Data\FW3 MailClient\mail.fw3mail`에 저장됩니다.

## 화면과 사서함 파일

- 메인 프레임의 두 분할선을 드래그해 폴더, 메일 목록, 읽기 영역의 폭을 조절합니다. 툴바의 **이 폴더 검색** 오른쪽 아래 삼각형을 드래그하면 검색란 폭을 바꿀 수 있습니다. 조절한 폭은 다음 실행 때 복원됩니다.
- 오른쪽에서 메일 본문을 미리 읽거나 **메일 열기**, **초안 편집**, **새 메일**로 Document Edit를 열 수 있습니다. 초안과 보낸 편지함에는 받는 사람이 표시됩니다.
- **설정 → 사서함 파일 관리**에서 기존 `.fw3mail`을 연결하거나 새 파일을 생성합니다. 연결된 파일은 다음 실행에서도 기본 사서함이 됩니다. **삭제**는 연결된 파일과 메일을 영구 삭제하고 빈 사서함으로 전환합니다. 사용 중인 파일은 삭제할 수 없습니다.

## Gmail 연결과 송수신

1. Google Cloud 프로젝트에서 **데스크톱 앱** 유형의 OAuth 클라이언트를 만들고 사용자 인증 정보 JSON을 내려받습니다. 앱이 테스트 상태라면 연결할 Google 계정을 테스트 사용자로 등록합니다.
2. FW3 MailClient의 **설정 → Google로 로그인**을 누릅니다. 첫 연결 때 OAuth JSON을 가져오면 기본 브라우저가 열립니다. 가져온 OAuth 정보는 다음 연결에도 사용합니다. 변경하려면 **설정 → Google OAuth 인증 정보 가져오기**를 선택합니다.
3. Gmail 폴더를 선택하고 **새로 고침**을 누르면 최근 100개 메일을 동기화합니다. 해당 폴더의 이전 메일도 받으려면 **설정 → 메일 폴더 전체 동기화**를 사용합니다.

Google OAuth 2.0의 PKCE 및 루프백 콜백으로 인증하고, Windows DPAPI로 저장한 갱신 토큰을 보호합니다. Gmail에 IMAP과 SMTP로 직접 연결합니다. 메일 목록과 원문은 로컬에 저장되어 오프라인에서도 열 수 있습니다. 읽음 상태, 플래그, 보관과 휴지통 변경을 Gmail에 적용할 때는 인터넷 연결이 필요합니다. [Google 데스크톱 OAuth](https://developers.google.com/identity/protocols/oauth2/native-app) · [Gmail IMAP/SMTP](https://developers.google.com/workspace/gmail/imap/imap-smtp)

## 네이버와 일반 메일 서버

- **네이버 메일**은 **설정 → 네이버 메일 연결**에서 IMAP 또는 POP3를 선택합니다. 네이버 메일 환경설정에서 해당 외부 접속을 켜고, 2단계 인증으로 발급한 애플리케이션 비밀번호를 입력합니다. 네이버 IMAP은 `imap.naver.com:993`과 SMTP `smtp.naver.com:587`(STARTTLS), POP3는 `pop.naver.com:995`와 SMTP `smtp.naver.com:465`(SSL/TLS)를 기본값으로 사용합니다. [네이버 IMAP 안내](https://help.naver.com/service/30029/contents/21351?osType=COMMONOS) · [네이버 POP3 안내](https://help.naver.com/service/21991/contents/21341?lang=ko&osType=PC) · [네이버 비밀번호 정책](https://help.naver.com/notice/noticeView.help?lang=ko&noticeNo=22533&serviceNo=30029)
- **다른 메일 서버**는 **설정 → IMAP / POP3 / SMTP 직접 설정**에서 메일 주소, 로그인 이름, 비밀번호, 서버 주소, 포트와 암호화 방식을 입력합니다. 수신과 발신 모두 SSL/TLS 또는 STARTTLS가 필요합니다. 비밀번호는 Windows DPAPI로 보호합니다. 첫 계정은 기본 발신 계정으로 지정되며, 여러 계정을 연결한 후에는 **설정 → 기본 발신 계정**에서 선택할 수 있습니다.
- IMAP은 폴더와 읽음·플래그를 동기화합니다. 서버가 특수 폴더와 UID MOVE를 지원하면 보관과 휴지통 이동을 적용합니다. POP3는 받은 편지함만 가져오며, 읽음·플래그·이동은 로컬에 적용합니다. 서버의 POP3 원본은 삭제하지 않습니다.
- CLI의 `server-account-add`는 표준 입력으로 비밀번호를 받고, `mail-sync`는 연결된 계정을 동기화합니다.

## PST 변환

`FW3PstConverter.zip`을 풀고 `fw3pstconvert.exe`와 `libpff.dll`이 있는 폴더에서 실행합니다. 변환된 아카이브의 폴더는 `PST/<원본 이름>/…` 아래에 들어갑니다. 원본 PST는 읽기 전용으로 열립니다.

```powershell
.\fw3pstconvert.exe .\mail.pst .\mail.fw3mail
fw3mail import .\mail.fw3mail
```

GUI의 **가져오기**도 `.fw3mail`, `.msg`, `.eml`을 엽니다. 변환 결과에는 메일, 하위 폴더, 본문, 파일 첨부, 읽음·플래그 상태가 들어갑니다. 일정·연락처 같은 메일 외 항목은 변환 결과의 `nonMailItemsSkipped`에 집계합니다. 파일 데이터가 PST에 없는 참조 첨부는 경로 정보를 담은 텍스트로 보존합니다.

메일의 문자열 속성을 읽을 수 없으면 PST의 기본 코드 페이지로 다시 시도합니다. 제목은 메일 헤더에서도 가져올 수 있습니다. UTF-16 메일 속성을 직접 읽을 수 있으면 잘못된 문자를 대체 문자(�)로 바꿔 나머지 텍스트를 보존합니다. 값을 읽을 수 없는 속성은 건너뛰고 메일을 변환합니다. 관련 경고와 PST 메시지 ID, 속성 번호는 표준 오류에 출력됩니다. 본문이나 첨부 데이터 읽기에 실패하면 변환을 중단합니다.

0.9.39부터 새 사서함과 PST 변환본은 메일 원문을 무손실 압축합니다. 기존 사서함은 다음 명령으로 압축 사본을 만들 수 있습니다. 작업 중에는 출력 폴더에 임시 공간이 필요합니다. 압축 사서함을 열려면 FW3 MailClient 0.9.39 이상이 필요합니다.

```powershell
fw3mail --store .\mail.fw3mail compact .\mail-compact.fw3mail
```

## Document Edit 연동

MailClient에서 메일을 더블 클릭하거나 **Document Edit에서 열기**를 누르면 본문과 첨부 파일을 볼 수 있습니다. 받은 메일을 수정하려면 **편집용 초안**을 선택합니다. 기존 초안은 열어서 그대로 수정할 수 있습니다. 새 메일, 회신, 전체 회신, 전달도 Document Edit에서 작성합니다.

Document Edit의 **새 문서 유형 → 메일**에서 바로 작성할 수 있습니다. **초안 저장**은 MailClient의 초안 폴더에 저장합니다. **MailClient에서 보내기**는 저장한 초안을 MailClient에서 선택합니다. 실제 발송은 MailClient의 **초안 보내기**에서 확인합니다. 발신 계정은 MailClient 설정에서 지정합니다.

Document Edit는 본문과 HTML 원본을 표시합니다. 기존 HTML과 첨부는 받는 사람이나 제목만 바꾸면 보존됩니다. 일반 본문만 수정하면 기존 HTML 대신 수정된 본문을 사용합니다. HTML을 수정하려면 **HTML 원본**을 선택합니다.

## CLI 연동

```powershell
fw3mail --help
fw3mail inspect .\test.msg
fw3mail list Inbox
fw3mail show 42
fw3mail body 42 html
fw3mail raw 42 .\message.eml
fw3mail draft "recipient@example.com" "제목" .\body.txt --html .\body.html
fw3mail draft-eml .\message.eml
fw3mail send 43
```

`inspect`, `list`, `show`는 UTF-8 JSON을 반환합니다. `body`는 본문을 UTF-8로, `raw`와 `extract`는 파일 바이트를 반환합니다. `draft`와 `draft-eml`은 메일 ID를 반환하고 기존 로컬 초안 ID를 지정하면 해당 초안을 갱신합니다. `send`는 설정에 저장한 기본 발신 계정을 사용합니다. 스크립트는 표준 오류와 종료 코드로 실패를 처리할 수 있습니다.

## Release 빌드

Visual Studio 2022 C++ Build Tools, Windows SDK, CMake와 WiX를 사용합니다. 프로젝트 루트에서 실행합니다.

```powershell
cmake -S "FW3 MailClient" -B "FW3 MailClient/build/release" -A x64 -DFW3_BUILD_PST_CONVERTER=ON
cmake --build "FW3 MailClient/build/release" --config Release --target FW3MailClientMsi FW3PstConverterZip
```

메일 클라이언트 MSI는 프로젝트 루트의 `FW3MailClient-Setup.msi`로 생성됩니다. PST 변환기는 `FW3 MailClient/build/release/FW3PstConverter.zip`에 별도로 생성됩니다.
