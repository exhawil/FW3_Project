# FW3 Guard 설계 및 검증 기록

## v0.2.23 최근 차단 및 검사 실패의 요청 앱

최근 차단 및 검사 실패 목록에 FW3 Guard 프록시의 로컬 TCP 연결을 소유한 실행 파일 이름을 표시한다. Windows 연결 테이블에서 연결 양쪽의 주소와 포트를 대조하고, 확인할 수 없으면 **요청 앱 미확인**을 표시한다. 같은 호스트라도 실행 파일이 다르면 별도 항목이다. 요청 앱은 최근 내역과 함께 메모리에 보관한다. `fw3guard history --apps`는 기존 다섯 열 뒤에 실행 파일 이름을 추가한다. `fw3guard history`의 출력은 다섯 열을 유지한다.

`verify-history-apps.ps1`로 Windows 프록시에서 PowerShell과 curl의 요청을 동일 호스트에서 차단했다. 앱별 분리, PowerShell의 반복 차단 합산, CLI 출력 호환성을 확인했다.

## v0.2.4 앱 포트

**설정 → 앱 포트**에서 TCP 수신 대기와 UDP 로컬 바인딩을 조회한다. IPv4와 IPv6에 대해 앱 이름, 프로세스 이름, 로컬 주소와 포트, 선택한 실행 파일 경로를 표시한다. 루프백 전용 항목은 **이 PC에서만**으로 표시한다. Windows 디렉터리의 실행 파일과 실행 파일 정보상 Microsoft 제품은 기본 목록에서 제외한다. 경로를 읽을 수 없는 항목은 조회할 수 있는 이름과 PID만 표시하며, 여기서는 차단할 수 없다. 이 목록은 탭을 열거나 새로 고침할 때만 스캔한다.

**외부 수신 차단**은 Windows 방화벽에 실행 파일 경로, TCP 또는 UDP, 로컬 포트가 모두 일치하는 수신 차단 규칙을 모든 프로필에 등록한다. 발신 연결과 앱의 소켓은 계속 동작한다. 차단을 켜기 직전에 앱이 해당 수신 주소에 포트를 열고 있는지 다시 확인한다. 앱이 닫힌 뒤에도 등록한 규칙을 목록에서 해제할 수 있다. 스위치를 끄면 FW3 Guard가 만든 해당 규칙을 삭제한다. 프록시 보호와 독립적으로 동작하며 규칙은 Windows에 보관된다. 목록 조회는 일반 권한을 사용하고 방화벽 규칙 변경에는 관리자 승인이 필요하다.

`fw3guard ports list [--all]`은 프로토콜, 로컬 포트, PID 목록, 수신 범위, 주소 목록, FW3 Guard 규칙 상태, 앱 이름, 프로세스 이름, 실행 파일 경로를 UTF-8 TSV로 출력한다. `--all`은 Windows·Microsoft 항목도 포함한다. 관리자 터미널에서 `fw3guard ports block|unblock TCP|UDP PORT EXE_PATH`로 같은 규칙을 제어할 수 있다. 제거 전에 남은 규칙이 있으면 앱에서 모두 끄거나 관리자 터미널에서 `fw3guard ports clear`를 실행한다. 제거 작업도 FW3 Guard 규칙 정리를 시도한다.

`verify-app-ports.ps1`은 Node.js로 테스트 소켓을 열어 TCP·UDP 탐지, 주소와 프로세스 식별, 일반 권한에서 변경 거부를 검증한다. 관리자 터미널에서 `-TestFirewall`을 추가하면 테스트 앱의 규칙 생성, 범위, 앱 종료 후 규칙 표시 및 삭제를 확인한다.

Windows에서 IPv4의 TCP·UDP 및 IPv6 TCP 테스트 소켓 4개를 감지했다. 관리자 검증에서는 TCP·UDP별 수신 차단 규칙의 실행 파일·로컬 포트·프로필·동작과, 앱 종료 후 표시 및 삭제를 확인했다. `verify-ui.ps1`로 옵션 탭의 목록과 차단 스위치를 캡처했다.

## v0.2.3 최근 차단 내역과 호스트 예외

트레이 메뉴의 **최근 차단 내역**에서 FW3 Guard가 거부한 HTTP·HTTPS 요청의 호스트, 차단 이유, 필터 목록, 횟수와 시각을 확인한다. 최근 128개 항목을 메모리에 보관하고 보호를 중지하면 지운다. 같은 호스트를 같은 이유와 목록으로 연달아 차단하면 5초 이내의 요청을 합산한다. URL 경로와 쿼리는 기록하지 않는다. 요소 숨김처럼 요청을 거부하지 않는 처리는 내역에 포함되지 않는다.

목록에서 호스트를 선택해 **예외 추가**를 누르면 해당 호스트의 차단과 HTTPS 검사를 건너뛴다. 하위 도메인은 각각 별도로 처리한다. **내역에서 추가한 예외**에서 언제든 해제할 수 있으며 보호가 실행 중일 때도 예외 변경을 반영한다. CLI는 `fw3guard history`와 `fw3guard exceptions list|add HOST|remove HOST`를 제공한다. `history`는 시각(Windows FILETIME), 호스트, 차단 이유, 필터 목록, 횟수를 탭으로 구분해 출력한다.

설치된 Windows 프록시에서 테스트 호스트의 HTTP 및 HTTPS 연결이 403으로 차단되고 내역에 List-KR로 표시되는 것을 확인했다. 예외를 추가한 뒤 같은 보호 프로세스가 PAC를 갱신했고, 해당 호스트만 직접 연결로 분류했다. 예외 해제 후 다시 차단됐다. `verify-ui.ps1`로 트레이 명령에서 차단 내역을 열고 별도 예외 관리 화면을 확인했다. MSI 업그레이드 후 기존 HTTPS 검사 인증서를 재사용했다.

## v0.2.2 트레이와 프록시 복구

메인 창을 닫으면 FW3 Guard가 알림 영역에 남는다. 아이콘에서 앱을 열거나 보호를 전환하고, **보호 끄고 종료**를 선택하면 Windows 프록시가 복구된 뒤 앱이 끝난다. 보호 작업과 감시 작업이 둘 다 종료되면 트레이 앱이 다음 상태 점검에서 남은 프록시 설정을 복구한다. Explorer가 다시 시작되면 알림 영역 아이콘을 재등록한다. [Windows 알림 영역](https://learn.microsoft.com/en-us/windows/win32/shell/notification-area)

일반 검사 연결의 PAC는 로컬 프록시에 연결할 수 없을 때 직접 연결의 선택지를 제공한다. 도메인 차단 대상으로 판정된 주소는 직접 연결로 넘어가지 않는다. 장애 시 직접 연결로 넘어간 요청에는 경로 차단·요소 숨김이 적용되지 않는다. FW3 Guard의 보호 켜기·끄기, 실패 시 스위치 복원, 트레이로 숨김·열기·종료와 두 보호 프로세스 강제 종료 후 Windows PAC 복구를 검증했다.

## v0.2.1 광고 차단 감지 스크립트 대응

필터 목록의 **광고 차단 감지 스크립트 대응** 스위치를 켜면, 검사 경로에 들어온 알려진 FuckAdBlock·BlockAdBlock 스크립트 요청에 로컬 호환 스크립트를 응답한다. 일반 스크립트, CORS로 요청하는 스크립트, 페이지 안에 포함된 별도 감지 코드는 그대로 전달한다. 기본값은 꺼짐이며 새 인증서가 필요하지 않다. [검출기 API](https://github.com/sitexw/FuckAdBlock) · [uBlock Origin 대체 리소스](https://github.com/gorhill/uBlock/wiki/Resources-Library)

## v0.2.0 보호 화면과 옵션

메인 화면은 보호 스위치, 실제 보호 상태, 필터와 DNS 바로가기로 구성한다. 옵션은 별도 창에서 보호와 예외, 필터 목록, 위험 사이트, DNS 서버, 화면 테마를 관리한다. 스위치의 체크 상태는 Windows PAC 적용과 보호 작업 결과로 갱신한다. 켜기·끄기와 유효하지 않은 인증서가 설정된 시작 실패를 CLI UI 검증에서 확인한다.

필터 목록에서 게시자가 배포하는 EasyList, EasyPrivacy, List-KR, EasyList Cookie List, Fanboy Social 및 Annoyance, AdGuard Base 경량판을 고르거나 사용자 HTTPS 주소를 추가할 수 있다. 기본 구독은 첫 세 목록이다. 목록 변경은 내려받은 규칙과 PAC 용량을 검증한 뒤 저장한다. 갱신 실패 시 마지막 정상 규칙을 유지한다. [EasyList](https://easylist.to/) · [AdGuard 필터 형식과 경량판](https://adguard.com/kb/general/ad-filtering/create-own-filters/) · [List-KR](https://github.com/List-KR/List-KR/blob/master/README.md)

위험 사이트 탭은 URLhaus Online 도메인 목록과 OpenPhish Community 주소 목록을 선택 구독으로 제공한다. 브라우저의 차단 목록에 더해 동작하며, 도메인 형식은 HTTP와 HTTPS 연결에서 차단하고 URL 형식은 검사 대상에서 정확한 호스트와 요청 경로·쿼리를 비교한다. 차단할 주소에 접속하지 않고 목록을 다운로드해 검증과 캐시 생성을 수행한다. 자동 갱신은 보호 중 24시간 간격이며 수동 갱신도 가능하다. [Malware Filter URLhaus](https://gitlab.com/malware-filter/urlhaus-filter) · [OpenPhish Community](https://openphish.com/phishing_feeds.html)

DNS는 Cloudflare를 기본으로 사용하며 Google Public DNS와 Quad9를 기본 목록에 제공한다. 사용자 HTTPS DNS 서버 추가·제거, 연결 확인, 사용 서버 전환이 가능하다. 선택 시 DNS 조회가 성공한 항목만 저장한다. 이 설정은 FW3 Guard가 검사하는 요청에 적용하며 Windows 어댑터의 DNS 설정은 변경하지 않는다.

HTTP는 광고·위험 도메인 차단을 지원한다. 검사 정책에 포함된 호스트의 기본 포트 HTTP에서도 URL 규칙과 HTML 요소 숨김을 적용할 수 있다. HTTP에는 TLS 인증서가 필요하지 않고, 전체 사이트 검사 설정의 HTTPS 보호에는 기존 FW3 Guard 인증서가 필요하다. LAN, IP 주소 및 직접 연결 예외는 기존 PAC 정책을 따른다.

`verify-ui.ps1`은 실제 Windows 창 경계로 메인 화면과 별도 옵션의 PNG를 캡처한다. `-TestSwitch`는 개발 환경에서 보호 시작·중지 및 시작 실패를 검증한다. `verify-http.mjs`는 별도의 로컬 PAC에서 평문 광고의 403 응답과 일반 사이트의 200 응답을 확인한다.

## v0.1.7 유튜브 프리롤 사전 로드 처리

시청·다음 영상·링크 해석 응답에 포함되는 플레이어 데이터에도 광고 항목 제거를 적용한다. `get_watch`, `next`, `resolve_url` 및 JSON 형식의 재생목록·시청 응답을 기존 `player`와 함께 처리한다. 확인된 중첩 플레이어 경로와 배열 응답만 검사하며, 재생 정보와 다른 응답의 동명 필드는 보존한다. 기존 루트 인증서를 재사용한다. [uBlock Origin의 유튜브 사전 로드 규칙](https://github.com/uBlockOrigin/uAssetsCDN/blob/main/filters/quick-fixes.txt)

고정 샘플에서 사전 로드 프리롤 데이터 제거와 본편 정보 보존을 확인한다. 실제 Chrome에서는 일반 영상 재생과 탐색을 확인한다. 계정에 따라 제공되는 실제 프리롤 및 본편에 합쳐진 광고의 차단 여부는 이 검증에 포함되지 않는다.

## v0.1.6 검사 인증서 재사용

MSI 업그레이드는 보호 프로세스를 중지하고 기존 검사 인증서와 키를 보존한다. 전 사이트 설정을 다시 선택하거나 `fw3guard cert issue-root`를 호출하면 이미 신뢰된 유효한 FW3 Guard 루트를 우선 사용한다. Windows 신뢰 승인을 기다리는 유효한 루트가 있으면 그 인증서를 사용한다. 유효한 인증서를 찾을 수 있을 때 설정을 반복해도 새 인증서를 발급하지 않는다. CLI를 연속 두 번 실행해 현재 보호 프로세스와 동일한 지문을 반환하고 인증서 저장소의 항목이 바뀌지 않는 것을 확인했다.

## v0.1.5 유튜브 차단

유튜브 시청 페이지의 초기 플레이어 데이터와 지정된 `/youtubei/v1/player` 응답에서 확인된 최상위 광고 항목 `adPlacements`, `playerAds`, `adSlots`를 제거한다. 파서가 응답 형식을 검증하고 재생 정보와 영상·자막 URL을 원문 그대로 유지한다. 형식이 다르거나 불완전한 응답, 무결성 서명이 있는 응답은 원본 그대로 전달한다. 영상 CDN `googlevideo.com`은 전 사이트 검사에서 직접 연결한다. [uBlock Origin 필터에서 사용하는 유튜브 항목](https://github.com/uBlockOrigin/uAssetsCDN/blob/main/filters/filters.txt)

유튜브처럼 문서 head가 큰 페이지도 구독 요소 숨김 규칙을 적용한다. 전 사이트 모드의 기존 인증서를 사용한다. 서버에서 본편과 함께 끼워 제공하는 광고, 별도 형식의 광고 데이터, 플레이어의 차단 감지 화면은 여기서 처리하는 범위에 포함되지 않는다.

`node verify-youtube.mjs [영상 ID]`는 임시 Chrome에서 CSS 적용, 영상 데이터 응답, 실제 재생 시간 증가와 탐색 후 재생을 확인한다. 시스템 PAC를 따르며, 테스트 전용 PAC를 쓰려면 현재 사용자에게 신뢰된 FW3 Guard 검사 루트 지문을 `FW3_TEST_YOUTUBE_ROOT` 환경 변수로 준다.

Chrome에서 테스트 PAC로 `dQw4w9WgXcQ`를, 설치된 Windows PAC로 `jNQXAC9IVRw`를 재생했다. 두 영상 모두 미디어 응답이 들어왔고 탐색 후 재생이 이어졌다. 두 테스트에서 DoubleClick 광고 호스트의 요청이 차단됐다. 플레이어 데이터의 광고 필드 제거와 재생 정보 보존은 별도 고정 샘플로 확인했다.

## v0.1.4 전 사이트 요소 숨김

EasyList, EasyPrivacy, List-KR의 공용 및 도메인별 CSS 요소 숨김 규칙을 구독 캐시에 함께 저장한다. CSS는 선택자만 받아들여 숨김 선언을 앱에서 작성하고, 선택자 예외와 지원하는 사이트별 요소 숨김 예외를 반영한다. 스크립트, 선언이 들어 있는 규칙, 절차형 필터 및 복합 옵션은 지원 범위에서 제외한다. `fw3guard filters elements HOST`로 해당 호스트에 계산된 CSS를 출력할 수 있다.

**모든 사이트 광고칸 숨기기 설정**은 사용자가 현재 사용자 저장소에서 앱의 루트 인증서를 직접 신뢰한 후 켜는 모드다. 루트 자체의 키는 발급에만 사용하고, TLS에서는 별도 키와 호스트별 단기 인증서를 사용한다. Windows PAC가 일반 HTTPS 호스트를 프록시로 보내며 사용자 예외, 루프백, IP 주소, 로컬 이름은 직접 연결한다. HTTPS 기본 포트의 지원되는 UTF-8 HTML 문서에만 CSS를 삽입한다. 헤더 CSP가 있을 때 필요한 경우 앱이 추가한 CSS의 해시를 스타일 정책에 넣는다. 문서의 CSP 메타 태그, 서명된 HTTP 응답, 처리할 수 없는 HTML을 발견하면 응답을 그대로 전달한다.

**광고 차단 끄기 → 설정 → 테마 · 필터 · 인증서 → 모든 사이트 광고칸 숨기기 설정 → 검사 인증서 신뢰… → 광고 차단 켜기**로 적용한다. 기존 도메인 차단과 호스트 예외는 전 사이트 모드에서도 적용한다. 설정 UI의 `*`는 전 사이트 모드다. CLI에서는 `fw3guard cert issue-root`로 인증서를 만들고, 해당 공개 인증서를 직접 신뢰한 후 `fw3guard start - "*" - ROOT_THUMBPRINT`으로 시작한다. 검사 모드에서 제외할 호스트는 첫 인수에 쉼표로 구분해 지정한다.

`node verify-global.mjs`는 보호를 끈 개발 환경에서 정상 TLS 검증을 유지하면서 임시 루트를 테스트 클라이언트 한 개에만 적용한다. 실제 호스트에 대해 호스트별 인증서와 구독 CSS가 전달되는지 확인하고, 임시 Chrome으로 PAC를 통한 페이지 로드도 점검한다.

Release 0.1.4에서 요소 숨김 규칙 31,058개를 가져왔다. 네이버, 다음, IANA, Example Domain에서 각 호스트의 인증서와 스타일이 전달됐고, 임시 Chrome에서도 Windows 검사 엔진을 경유해 다음 페이지와 스타일을 로드했다. 네이버 전용 설정의 기존 레이아웃 테스트도 통과했다.

## v0.1.3 네이버 메인 광고 영역 정리

uBlock Origin은 네트워크 규칙에 더해 CSS로 페이지 요소를 숨긴다. AdGuard Windows도 HTTPS 검사와 페이지 요소 필터링을 함께 사용한다. List-KR의 네이버 규칙과 실제 Chrome DOM을 대조해, 광고 전용 컨테이너가 배치에서 차지하는 높이까지 없애도록 했다. [uBlock Origin](https://github.com/gorhill/uBlock/wiki/Per-site-switches) · [AdGuard](https://adguard.com/kb/general/ad-filtering/create-own-filters/) · [List-KR](https://github.com/List-KR/List-KR/blob/master/README.md)

`www.naver.com`의 검사 인증서를 신뢰한 경우에만 메인 문서에 내장 CSS를 추가한다. 상단 광고, 광고 전용 사이드바와 추천 영역, 웨일 설치 홍보를 숨긴다. 쇼핑 프레임은 해당 호스트가 현재 정책으로 차단될 때만 바깥 영역을 함께 숨긴다. CSS 삽입은 압축되지 않은 UTF-8 HTML 응답의 첫 부분에서 확인된 문서 head에 한정하고, CSP가 있거나 응답 서명이 있으면 원본을 전달한다. 목록에서 받은 CSS나 스크립트는 실행하지 않는다.

앱에서 **광고 차단 끄기 → 설정 → 테마 · 필터 · 인증서 → 네이버 메인 광고칸 숨기기 설정 → 검사 인증서 신뢰… → 광고 차단 켜기**로 적용한다. 신뢰는 Windows 가져오기 화면에서 사용자가 승인한다. 이미 열린 페이지는 새로고침한다. HTTPS 검사 대상을 다른 호스트로 바꾸면 네이버의 페이지 요소 숨김은 해제된다.

`node verify-native.mjs --naver-cosmetic`은 보호가 꺼진 개발 환경에서 임시 Chrome 프로필과 해당 브라우저 테스트에만 인정되는 인증서 키를 사용한다. 레이아웃에서 광고 영역의 높이가 0이 되었는지, 검색·바로가기·뉴스스탠드·로그인 영역이 남았는지 확인한다. `FW3_GUARD_NAVER_SCREENSHOT`에 PNG 경로를 주면 테스트 페이지를 캡처한다.

Chrome 158에서 상단 배너와 깨진 프레임이 사라지고 뉴스스탠드·로그인·날씨 영역이 유지되는 것을 캡처로 확인했다. 추천 피드 카드에 포함된 일부 스폰서 콘텐츠는 여전히 표시된다.

## v0.1.2 공용 차단 목록 자동 갱신

보호를 켤 때 저장된 규칙을 바로 사용한다. 목록이 없거나 24시간이 지났으면 백그라운드에서 EasyList, EasyPrivacy, 한국 사이트용 List-KR을 HTTPS로 받는다. 보호가 켜져 있는 동안 24시간마다 갱신하고 실패하면 한 시간 뒤에 다시 시도한다. 세 목록을 모두 검증한 뒤에만 문서 폴더의 `FW3 Data\FW3 Guard\subscriptions.rules`를 교체한다. 새 규칙은 실행 중인 보호에 반영되며 프록시를 따르는 Chrome은 변경된 PAC를 다시 읽는다.

구독에서 가져오는 규칙은 도메인 차단과 단순 URL 경로 접두사다. 옵션이 붙은 차단 규칙, 페이지 요소 숨김, 스크립트 규칙은 적용 범위에서 제외한다. 요청 유형이나 페이지 문맥을 구분할 수 없는 구독 예외는 적용 가능한 범위에서 넓게 허용한다. 도메인 차단은 인증서 설정 없이 적용한다. 공유 CDN의 HTTPS 경로는 사용자가 검사 호스트를 지정하고 해당 인증서를 신뢰한 경우에 적용한다. 검사 설정에서 경로를 비우면 선택한 호스트의 구독 경로 규칙을 사용한다.

설정의 **테마 · 필터 · 인증서** 메뉴에서 **구독 필터 지금 업데이트**를 실행하거나 CLI를 사용할 수 있다.

```powershell
fw3guard filters status
fw3guard filters update
fw3guard check recoshopping.naver.com
fw3guard filters check-path ssl.pstatic.net /melona/libs/example.jpg
```

`check-path`는 호스트가 HTTPS 검사 대상으로 설정됐을 때의 판정이다. 구독 원본은 설치본에 포함하지 않고 발행처에서 직접 다운로드한다.

설치된 0.1.2의 첫 실행에서 자동 다운로드와 Windows PAC 갱신을 확인했다. 구독 차단 항목은 도메인 90,299개와 경로 5,532개였으며, 제공된 PAC는 949,815바이트였다. `node verify-native.mjs --naver-filters <설치된 CLI 경로>`로 Windows 프록시를 따르는 임시 Chrome에서 네이버 검색과 뉴스스탠드가 열리고 `recoshopping.naver.com`과 `searchad-phinf.pstatic.net` 연결이 차단되는 것을 확인했다. 갱신 완료 후 30초 동안 보호 프로세스와 복구 프로세스의 누적 CPU 시간 증가가 관측되지 않았고, 전용 메모리 합계는 14,278,656바이트였다.

[EasyList 및 EasyPrivacy](https://easylist.to/) · [EasyList 라이선스](https://easylist.to/pages/licence.html) · [List-KR](https://github.com/List-KR/List-KR/blob/master/README.md)

## v0.1.1 네이버 메인과 UI 보완

로그인하지 않은 Chrome 158에서 네이버 메인의 광고 입찰과 소재 요청을 관찰했다. 네이버 광고 전용 호스트 5개를 기본 차단에 추가했다. 네이버 메인, 공유 정적 리소스 호스트, 검색창과 뉴스스탠드는 계속 사용할 수 있다. 실사이트 비교에서 광고 전송 요청이 프록시에서 차단되고 관찰한 광고 iframe 수가 2개에서 0개로 줄었다.

기본 화면에서는 보호 상태와 광고 차단 스위치를 표시한다. 새로 고침과 설정은 툴바 오른쪽에 고정한다. 도메인 예외, HTTPS 경로 검사, 테마와 인증서 관리는 설정을 열면 표시한다. 설정을 저장해도 현재 보호 작업은 유지되며 다음에 보호를 켤 때 변경값을 읽는다.

`node verify-native.mjs --naver-baseline`은 임시 Chrome에서 직접 연결 기준을, `node verify-native.mjs --naver`는 새 로컬 PAC 적용 상태를 확인한다. 두 명령 모두 기존 Chrome 프로필과 현재 사용자의 프록시 설정을 변경하지 않는다.

## Windows 제품 방향

FW3 Guard는 Chrome 확장 설치 없이 동작하는 Windows용 C++ 앱으로 개발한다. 광고 차단은 사용자 세션의 루프백 프록시에서 처리한다. Windows hosts 파일과 DNS 어댑터 설정은 변경하지 않는다. 아래 Chrome 시제품과 측정 결과는 초기 동작을 검증한 기록이다.

- **연결 단계**에서 광고 전용 호스트를 차단한다. 사용자 PAC로 차단 대상과 선택한 검사 호스트의 HTTPS만 로컬 프록시에 보낸다. 다른 요청은 브라우저가 직접 연결한다. 쉼표로 지정하는 예외 호스트와 그 하위 도메인은 직접 연결한다.
- **HTTPS URL 판정**은 사용자가 지정한 정확한 호스트와 경로에 적용한다. 발급하는 인증서에는 해당 호스트만 DNS SAN으로 들어가며, 만료 기간은 30일이다. 키는 현재 사용자의 Windows 키 저장소에 둔다. 사용자가 Windows 가져오기 마법사를 완료하면 해당 인증서에 대한 신뢰가 등록된다. 원격 서버의 인증서는 WinHTTP가 정상 검증한다. HTTP/1.1의 일반 메서드와 길이가 명시된 요청 본문을 전달한다. 검사 호스트의 WebSocket 업그레이드와 청크 전송 요청은 현재 지원 범위에서 제외한다.
- **DNS**는 검사 호스트의 원격 서버 연결에 Cloudflare 공개 DoH `https://cloudflare-dns.com/dns-query`를 사용한다. 브라우저가 직접 연결하는 요청은 브라우저와 Windows의 기존 DNS 설정을 사용한다. [Cloudflare 공개 리졸버](https://developers.cloudflare.com/1.1.1.1/infrastructure/network-operators/)
- **Windows 통합**은 사용자가 보호를 켰을 때 현재 사용자 PAC로 적용한다. 기존 수동 프록시 또는 명시적으로 설정된 PAC가 활성화되어 있으면 시작을 중단한다. 중지·충돌·제거 시 설정 기록을 사용해 FW3 Guard가 소유한 변경을 복구한다. GUI를 닫아도 보호는 이어지고, 보호를 끄면 프록시와 복구 프로세스가 종료된다. [Windows 프록시 설정 API](https://learn.microsoft.com/en-us/windows/win32/wininet/setting-and-retrieving-internet-options)

확장 없이 실행한 Chrome에서 같은 HTTPS 호스트의 광고 경로와 정상 경로를 각각 차단·통과시키는 통합 테스트가 제품 합격 기준이다. 기존 연결 유지, 원격 인증서 오류, 프록시 설정 복구, DNS 장애, 유휴 CPU와 메모리도 검증한다. FW3 UI Core GUI, 비대화형 C++ CLI, 루트의 Release MSI까지 배포 범위에 포함한다.

### Windows 엔진 검증

Windows x64 Release로 빌드한 `fw3guard` CLI에서 Cloudflare DoH의 A와 AAAA 응답을 확인했다. `node verify-native.mjs`는 임시 Chrome 프로필에 로컬 PAC를 지정하고 Chrome 확장을 끈 상태에서 광고 호스트로의 CONNECT 차단과 같은 HTTPS 호스트의 정상 경로 통과 및 지정 경로 차단을 확인한다. 이 테스트는 현재 사용자의 개인 인증서 저장소에 생성한 임시 테스트 인증서의 공개 키만 테스트 Chrome에서 신뢰하고, 종료 시 인증서와 키를 제거한다. Windows 신뢰 루트나 시스템 프록시에는 등록하지 않는다.

현재 사용자 프록시를 실제 적용한 뒤 일반 중지와 프록시 작업 프로세스 강제 종료에서 자동 검색을 포함한 이전 상태로 복구되는 것을 확인했다. MSI 설치 후 GUI 메시지 루프, 설치된 CLI의 보호 시작, 보호가 켜진 상태에서의 제거, 프록시 및 설치 항목의 정리, FW3 Guard 인증서 제거도 확인했다. Windows의 신뢰 추가 마법사는 사용자가 직접 승인하는 화면으로 제공한다.

Chrome 158.0.8127.89에 프록시 실행 인수를 따로 주지 않은 상태에서 Windows PAC로 광고 전용 호스트의 연결이 차단됐고, 일반 HTTPS 페이지는 열렸다. 별도의 `.test` 호스트에만 유효한 테스트 인증서를 현재 사용자 저장소에 잠깐 등록한 검증에서는 Chrome의 인증서 무시 옵션 없이 TLS와 URL 경로 차단이 동작했다. 테스트가 끝난 뒤 보호를 중지하고 인증서와 신뢰 등록을 제거했다. 같은 호스트의 일반 GET·HEAD와 차단 경로의 POST는 별도의 임시 프로필에서도 확인했다.

원격 서버의 인증서 이름 불일치와 Cloudflare DoH에서 해석되지 않는 호스트는 검사 경로에서 각각 502로 처리됨을 확인했다. [badssl.com 인증서 테스트](https://badssl.com/)

| Windows x64 측정 항목 | 결과 |
| --- | --- |
| 네이티브 유휴 CPU | 600.19초 동안 프록시와 복구 프로세스의 누적 CPU 시간 증가 0초. 보호를 끄면 두 프로세스가 종료된다. |
| 네이티브 유휴 쓰기 I/O | 두 프로세스 모두 쓰기 호출 0건, 쓰기 전송 0바이트. |
| 네이티브 유휴 전용 메모리 | 프록시 2,433,024바이트, 복구 프로세스 1,679,360바이트. 합계 4,112,384바이트. |
| GUI 웜 스타트 | 20회 숨김 실행에서 보호 스위치가 활성화되기까지 중앙값 31.2ms, p95 52.4ms. |
| Release 크기 | 설치본 430,080바이트, 설치 실행 파일 합계 865,280바이트. |

유휴 지표는 프로세스 누적 카운터로 기록했다. 커널 전체 스레드 깨우기와 실제 사이트에서의 탐색 지연은 이 수치에 포함되지 않는다.

### 설치와 실행

프로젝트 루트의 `FW3Guard-Setup.msi`를 설치한 뒤 시작 메뉴에서 **FW3 Guard**를 연다. **광고 차단** 스위치로 기본 차단을 켜고 끌 수 있다. 시스템 프록시를 따르는 Chrome의 경우 별도 확장 설치가 필요 없다.

같은 호스트의 URL 경로를 검사하려면 보호를 끈 상태에서 검사 호스트와 경로를 입력한다. 설정 메뉴에서 **검사 호스트 인증서 만들기**를 선택한 뒤 **검사 인증서 신뢰…**로 Windows의 가져오기 마법사를 연다. 보호를 다시 켜면 선택한 호스트의 경로 규칙이 적용된다. 만료 시 인증서를 다시 발급할 수 있고, 보호를 끈 상태에서 설정 메뉴로 발급한 인증서를 제거할 수 있다.

```powershell
fw3guard --help
fw3guard status --json
fw3guard settings --json
fw3guard start
fw3guard stop
fw3guard resolve example.com A
```

Windows x64 Release를 빌드하려면 Visual Studio 2022 C++ 도구와 WiX 4가 설치된 셸에서 다음을 실행한다.

```powershell
cmake -S . -B build -G 'Visual Studio 17 2022' -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
node verify-native.mjs
cmake --build build --config Release --target FW3GuardMsi
```

`node verify-native.mjs --system-proxy`는 현재 사용자의 Windows 설정을 잠깐 적용했다가 복구한다. 이 테스트는 기존 수동 프록시나 명시적인 PAC가 활성화되어 있으면 실행을 중단한다. `--invalid-upstream`과 `--dns-failure`는 각각 원격 TLS 이름 불일치와 이름 해석 실패를 확인한다.

## Chrome 시제품 기록

FW3 Guard는 광고·추적 요청을 차단하고 작업이 없을 때 추가 CPU 사용을 최소화한다. 첫 시제품은 Chrome용 확장이다. 브라우저가 요청을 판정하고, 팝업에서 사이트 예외와 일시 중지를 제어한다. Windows용 C++ 앱과 CLI는 시제품의 차단 범위와 성능을 확인한 뒤 연결한다.

이전 관찰에서 131개 샘플의 평균 CPU 점유율은 Chrome 0.100%, AdguardSvc 1.507%였다. 브라우저 확장의 비용은 Chrome 프로세스에 포함되므로, FW3 Guard의 유휴 측정은 동일한 Chrome과 페이지에서 확장 활성화 전후의 전체 Chrome CPU 시간을 비교한다.

### Chrome 확장 시제품

- **기본 차단**은 소수의 광고·추적 도메인을 대상으로 한다. Chrome의 Manifest V3 `declarativeNetRequest`에 정적 규칙을 등록하고 최상위 페이지 이동은 허용한다. 필터 목록의 범위와 오탐은 실제 사이트에서 따로 검증한다.
- **사이트 예외**는 현재 페이지의 호스트와 그 하위 도메인에 적용한다. 최상위 탭의 호스트를 기준으로 해당 페이지 안의 외부 요청에도 적용한다. Chrome 145부터 지원하는 `topDomains`를 사용한다.
- **일시 중지**는 현재 브라우저 프로필의 차단을 해제한다. 재개하면 기존 사이트 예외가 다시 적용된다. 상태는 Chrome의 동적 규칙으로 저장하고, 변경 사항은 이후 요청부터 적용한다. 이미 실패한 요청을 다시 보내려면 페이지를 새로 고친다.
- **유휴 동작**에는 서비스 워커, 타이머, 콘텐츠 스크립트, 요청별 로그를 두지 않는다. 팝업은 사용자 조작에 필요한 시점에 실행된다. 현재 탭 정보는 사용자가 팝업을 열 때 `activeTab` 권한으로 읽는다.

[Chrome 선언적 요청 차단 API](https://developer.chrome.com/docs/extensions/reference/api/declarativeNetRequest) · [activeTab 권한](https://developer.chrome.com/docs/extensions/develop/concepts/activeTab)

### 시제품 설치와 확인

Chrome 145 이상에서 `chrome://extensions`를 열고 **개발자 모드**를 켠다. **압축해제된 확장 프로그램을 로드합니다**를 선택하고 이 문서 옆의 `extension` 폴더를 지정한다. Chrome의 확장 버튼에서 **FW3 Guard**를 열어 현재 사이트 허용과 광고 및 추적 차단 스위치를 조작할 수 있다.

Windows의 Chrome과 Node.js가 설치된 개발 환경에서 아래 명령을 실행하면 임시 브라우저 프로필에서 기능과 유휴 CPU를 확인한다. 마지막 숫자는 측정 구간 하나의 초 단위 길이다.

```powershell
node verify-chrome.mjs 'C:/Program Files/Google/Chrome/Application/chrome.exe' 150
```

### 시제품 당시의 Windows 연동 구상

- **C++ GUI**는 FW3 UI Core를 사용한다. 보호 상태, 사이트 예외 목록, 규칙 버전을 표시한다. 브라우저 확인을 기다리는 동안에도 첫 화면과 설정을 조작할 수 있게 한다.
- **C++ Native Messaging 호스트**는 허용된 확장 ID의 설정 교환 요청이 있을 때 실행하고 응답 후 종료한다. 방문 URL과 요청별 차단 기록은 기본 저장 항목에서 제외한다.
- `fw3guard settings --json`은 네트워크 설정을 한 번 읽어 `dpi`, `detection`, `compatibility`, `allowlist`, `youtube.ads`, `youtube.hideShorts`를 불리언으로 출력한다. 기존 개별 status 명령과 같은 기본값을 사용한다. 실행 중인 보호 및 프록시 상태는 `fw3guard status --json`으로 확인한다.
- **설정 적용**은 GUI와 CLI의 원자적 파일 저장으로 시작한다. 확장은 프로필 시작이나 팝업을 여는 시점에 저장된 설정을 읽는다. 브라우저 확인이 돌아올 때까지 GUI와 CLI에는 적용 대기 상태를 표시하고, 적용에 실패하면 마지막 정상 규칙을 유지한다.
- **설정과 배포**는 Windows 문서 폴더 아래 `FW3 Data\FW3 Guard`와 프로젝트 루트의 `FW3Guard-Setup.msi`를 사용한다. MSI와 설치되는 파일 합계는 각각 10,000,000바이트 이하로 확인한다. MSI 제거 시 설치 파일과 Native Messaging 등록을 정리한다. 일반 사용자용 Chrome 확장은 Chrome Web Store를 배포 경로로 삼는다.

[Chrome Native Messaging](https://developer.chrome.com/docs/extensions/develop/concepts/native-messaging) · [Chrome 확장 배포](https://developer.chrome.com/docs/extensions/how-to/distribute)

### 시제품 당시의 성능 목표

| 항목 | 개발 목표와 검증 방법 |
| --- | --- |
| 유휴 CPU | 안정화 후 10분 동안 확장 활성화에 따른 추가 평균 CPU 0.1%p 이하를 목표로 한다. Chrome 자식 프로세스까지 합산하고 시간과 논리 CPU 수로 정규화한다. |
| 깨우기와 디스크 I/O | 유휴 시 FW3 Guard의 주기적 스레드 깨우기와 디스크 쓰기 0건을 목표로 한다. Windows Performance Recorder와 Analyzer로 별도 검증한다. |
| 네이티브 GUI 시작 | 기준 PC에서 웜 스타트 p95 200ms 이내에 첫 조작 가능 화면을 표시한다. 콜드 스타트도 별도로 기록한다. |
| 탐색 중 비용 | 고정 로컬 요청에서 요청당 CPU, 허용 요청의 p99 지연, Private Commit을 측정한다. 실제 사이트에서는 차단 요청 수, 로딩 전체 CPU, 로그인·결제·영상 재생을 검증한다. |
| 시스템 통합 | 브라우저를 종료한 상태에서 차단을 위한 FW3 Guard 프로세스와 Windows 서비스는 0개다. |

YouTube 인스트림 광고는 영상 재생과 탐색, 자막, 전체 화면이 정상 동작하는지 확인한 후 지원 범위를 정한다. 광고 빈 공간을 숨기는 작업은 네트워크 차단 검증 이후에 검토한다. 앱 단위 Windows 필터링은 브라우저 외 차단 수요가 확인되면 별도 설계로 다룬다.

### 시제품 검증 결과

2026-12-04에 Windows에서 Chrome 158.0.8127.89와 논리 CPU 20개를 사용했다. 임시 프로필과 로컬 페이지에서 기본 차단, 일반 요청 통과, 사이트 및 하위 도메인 예외, 일시 중지·재개, 확장 비활성화 후 재활성화 시 설정 유지를 확인했다.

각 상태 전환 후 15초를 기다린 뒤 동일한 정지 페이지에서 150초씩 측정했다. 5초마다 Chrome 프로세스의 누적 CPU를 읽어 차이를 합산했다. 평균 CPU는 합산 CPU 시간을 측정 시간과 논리 CPU 20개로 나눈 비율이다.

| 구간 | 확장 | CPU 시간 | 평균 CPU | 프로세스 생성 / 종료 |
| --- | --- | --- | --- | --- |
| 1 | 비활성 | 2.419초 | 0.0806% | 1 / 3 |
| 2 | 활성 | 1.387초 | 0.0462% | 0 / 1 |
| 3 | 활성 | 0.689초 | 0.0230% | 0 / 0 |
| 4 | 비활성 | 0.925초 | 0.0308% | 0 / 0 |
| 합계 | 비활성 | 3.344초 | **0.0557%** | 1 / 3 |
| 합계 | 활성 | 2.076초 | **0.0346%** | 0 / 1 |

활성 상태의 평균은 비활성보다 0.0211%p 낮았다. 두 상태의 프로세스 종료 횟수가 다르고, 표본 사이에서 종료된 프로세스의 마지막 CPU 시간은 빠질 수 있다. 이 실행에서는 유휴 CPU 증가가 관측되지 않았다. 확장에 의한 CPU 절감 효과, 스레드 깨우기와 디스크 I/O, 실제 사이트의 차단 성능은 별도 측정이 필요하다.
