# FW3 Transfer

## 같은 네트워크에서 보내기

1. 두 기기에 FW3 Transfer를 설치하고 실행합니다. Windows에서는 프로젝트 루트의 `FW3Transfer-Setup.msi`를 사용합니다. [Android 사용법](Android/README.md)
2. **주변 PC**에서 받는 기기를 선택한 뒤 **보내기 → 파일 보내기** 또는 **폴더 보내기**를 누릅니다. 탐색기에서 항목을 화면에 표시된 온라인 기기에 끌어 놓을 수도 있습니다. 중계로 연결된 기기에도 같은 방식으로 보낼 수 있습니다.
3. 받는 기기에서 전송을 확인합니다. Windows의 **받은 폴더**에서 전송된 항목을 열 수 있습니다.

기기가 목록에 없으면 같은 네트워크인지 확인하고 툴바의 **새로 고침**을 누릅니다. 기기가 실행되거나 종료되면 목록이 자동으로 갱신됩니다.

기기를 우클릭해 **기기 삭제…**를 선택하면 목록에서 제거하고 해당 기기의 즐겨찾기, 자동 승인, 외부망 등록, 원격 제어 승인을 해제합니다. 같은 네트워크에 있는 기기는 **새로 고침**을 누르거나 앱을 다시 시작하면 다시 검색됩니다.

- 아이콘 보기에서는 연결이 끊긴 것으로 확인된 PC를 회색 아이콘으로 표시합니다. 다시 연결되면 원래 색으로 표시합니다.
- **전송 기록**에서 최근 전송의 시간, 상대 PC, 파일, 용량, 소요 시간과 결과를 봅니다. 선택한 항목의 폴더를 열거나 실패한 발신 항목을 다시 보낼 수 있습니다.
- 보내는 중에 추가한 작업은 **대기열**에 들어갑니다. 대기 중인 작업은 위·아래로 옮기거나 취소할 수 있습니다.
- 양쪽 PC에 1.3 이상이 있으면 한 번에 보낸 항목 중 받을 항목을 골라 승인할 수 있습니다. 256개를 넘는 항목을 한 묶음으로 보내고 승인하려면 양쪽에 1.3.1 이상이 필요합니다. 묶음의 항목 목록은 최대 64 MiB이며 파일 내용은 별도로 전송됩니다. 연결이 끊겨도 최대 세 차례 재연결을 시도하고, 받는 PC에 저장된 구간부터 이어갑니다. 전송 전에 받는 PC의 여유 공간을 확인합니다.
- PC 아이콘 아래의 **자동 승인** 스위치를 켜면 저장한 공개키의 소유가 확인된 PC의 요청을 자동으로 받습니다. 목록 보기에서는 PC를 우클릭해 같은 설정을 바꿀 수 있습니다. PC를 우클릭해 즐겨찾기에 고정하면 아이콘을 둘러싼 타일 배경이 녹색으로 표시됩니다.
- 진행 영역에는 현재 파일, 처리한 용량, 현재·평균 속도와 예상 남은 시간이 표시됩니다. 속도는 이번 연결에서 새로 전송한 바이트를 기준으로 계산합니다. 발신 속도 제한은 설정에서 켜면 이후 작업부터 적용됩니다.
- 전송이 완료되면 전체 용량, 소요 시간, 평균 속도를 담은 알림을 5초간 표시합니다. **받기 완료** 알림을 누르면 받은 폴더가 열립니다. 여러 항목을 한 번에 보내면 결과를 한 알림에 표시합니다.
- 두 PC에 1.2 이상이 있으면 보내는 쪽과 받는 쪽 모두 일시 정지·재개·정지를 요청할 수 있습니다. 재부팅할 때는 정지한 뒤, 다시 켠 후 같은 원본 항목을 보내 저장된 구간부터 이어받습니다.
- 창을 닫아도 트레이에서 검색과 수신을 계속합니다. 트레이 아이콘의 우클릭 메뉴에서 **열기** 또는 **종료**를 선택할 수 있습니다.
- 기본 수신 폴더는 Windows 문서 폴더의 `FW3 Data\FW3 Transfer\Received`입니다. 기본 폴더와 테마는 사용자 계정별로 관리합니다.
- 폴더는 하위 폴더 및 빈 폴더와 함께 원래의 구조로 전송합니다. 폴더 전송은 일반 파일과 디렉터리를 대상으로 합니다. 심볼릭 링크, 연결점, 클라우드 자리 표시자 같은 Windows 재분석 지점이 들어 있는 폴더는 전송할 수 없습니다.
- 전송이 끊기면 같은 원본 파일이나 폴더를 다시 보냅니다. 기존 임시 데이터와 원본의 해당 구간을 SHA-256으로 확인한 뒤 나머지 바이트를 보냅니다. 임시 데이터가 다른 파일은 처음부터 다시 보냅니다. 같은 이름의 파일이 있으면 새 파일의 확장자 앞에 `_2`, `_3` 순으로 붙이고 완료 알림에 이름 변경을 안내합니다. 같은 이름의 폴더가 있으면 새 폴더에 번호를 붙입니다.
- 설치본은 Windows 방화벽 **개인** 프로필에 로컬 서브넷 전용 TCP/UDP 47639 규칙을 등록합니다. LAN 파일 전송은 암호화되지 않은 TCP를 사용하므로 신뢰하는 LAN에서 사용합니다.

## 외부 네트워크

1. 외부 접속을 받는 Windows PC에서 **연결 도구 → Cloudflare 도구 설치**를 누릅니다.
2. **외부 접속 설정 → 외부 접속 서버 동작**에서 Cloudflare 호스트 이름과 터널 토큰을 저장하고 툴바의 **외부 접속 허용**을 켭니다.
3. 두 기기가 같은 네트워크에 있으면 상대 기기에서 외부망 등록 요청을 한 번 승인합니다. 기기 목록에서 상대 기기를 우클릭한 뒤 **기기 설정 → 외부망 기기 등록 → 연결 파일 저장 후 등록**을 누르면 해당 기기용 `.fw3relay` 파일을 만들 수 있습니다. 상대가 목록에 없으면 서버 탭의 **서버 설정 파일 내보내기**에서 상대의 `.fw3device`를 엽니다.
4. 접속하는 Windows PC는 **외부 접속 클라이언트 동작 → 서버 설정 불러오기**에서 해당 파일을 선택하면 주소, 포트, 인증 키가 자동으로 적용됩니다. Android는 기존 연결 파일 열기에서 같은 파일을 사용할 수 있습니다.

**중계 인증 키**는 중계 서버가 각 기기에 발급하는 64자리 16진수 키입니다. 같은 Wi-Fi에서 등록을 승인하거나 `.fw3relay` 파일을 열면 자동으로 설정됩니다. 이 PC에서 중계를 시작할 때도 앱이 키를 생성합니다. 다른 중계 서버의 연결 파일을 열려면 이 PC의 중계를 먼저 중지합니다.

수동 등록에 쓰는 공개 식별 키는 기기를 우클릭한 뒤 **기기 설정 → 내 원격 접속 키**에서 복사할 수 있습니다. 상대 PC의 **외부망 기기 등록 → 상대 기기 식별 키**에 붙여 넣습니다. 같은 Wi-Fi에서 등록을 승인하거나 `.fw3device` 파일로 등록하면 앱이 식별 키를 읽습니다. 기기 파일은 **기기 설정 → 외부망 기기 등록 → 내 기기 파일 저장**에서 만들 수 있습니다.

별도로 운영하는 외부 접속 서버도 사용할 수 있습니다. TCP 서버를 직접 운영할 때는 `fw3lan relay-serve`를 사용합니다. [서버 설정](Relay/README.md)

같은 네트워크에 있으면 LAN을 우선합니다. 외부망에서는 등록한 상대 기기를 TLS로 확인하고, 직접 연결을 사용할 수 없으면 중계합니다.

외부망 원격 화면을 보다가 연결이 끊기면 열린 뷰어가 같은 기기에 다시 연결을 시도합니다. 뷰어를 닫으면 예약된 재접속도 취소됩니다.

두 기기에 최신 FW3 Transfer를 설치하세요. 기기 검색, 파일 전송, 원격 연결은 현재 프로토콜을 사용합니다.

## 원격 제어

- 제어받을 PC에서 확장 화면을 준비하려면 **설정 → 연결 도구 → 가상 모니터 설치**를 한 번 실행합니다. 드라이버 설치에는 Windows 관리자 승인이 필요합니다.
- 제어받을 PC에서 접속할 기기를 우클릭하고 **기기 설정 → 원격 제어 허용** 스위치를 켭니다. 처음 허용할 때는 상대 PC의 **기기 설정 → 내 원격 접속 키**에서 키를 복사해 대조할 수 있습니다.
- 접속하는 PC에서 상대 PC를 우클릭해 **원격 제어 · 현재 화면** 또는 **원격 제어 · 확장 화면**을 선택합니다. 현재 화면은 상대 PC에서 활성 창이 있는 모니터를 보여 줍니다. 양쪽이 1.4.11 이상이면 현재 화면을 확대할 때 원본 크기로 인코딩하고 뷰어에서 확대합니다. 축소할 때는 호스트에서 해상도를 먼저 줄입니다. 두 경우 모두 화면 비율을 유지합니다.
- 확장 화면은 독립된 가상 모니터를 임시 주 모니터로 사용합니다. 연결을 끊으면 가상 출력이 해제되고 물리 모니터가 주 화면으로 돌아갑니다. 호스트가 비정상 종료되면 Transfer가 저장된 배치 정보로 복구를 시도합니다. 기본 드라이버는 1920×1080, 2560×1440, 3840×2160의 60Hz 모드를 제공합니다.
- 가상 화면은 Windows의 확장 모니터입니다. 기존 화면에 열려 있던 창을 가상 화면으로 옮기려면 창을 활성화한 뒤 **Win+Shift+←/→**를 사용합니다.
- 화면은 NVIDIA GPU에서 최대 60fps까지 처리합니다. 영상은 H.264 4:2:0으로 전송합니다. 원격 제어 연결은 TCP 47640, TLS, 등록한 기기 키 인증을 사용합니다.
- 로컬 원격 연결에서는 양방향 UDP 경로가 확인되면 영상만 같은 서비스 번호의 UDP로 전송합니다. 영상 데이터그램은 세션별 AES-GCM 키로 보호하며, 조각 복구와 재전송에는 표시 마감이 있습니다. UDP가 통하지 않는 경로와 TCP 중계는 원격 연결에서 TLS 영상 전송을 사용합니다. 영상 규격이 변경되어 호스트와 뷰어를 함께 업데이트해야 합니다.
- 화면 오른쪽 위의 얇은 표시 위에 마우스를 올리면 툴바가 펼쳐집니다. 왼쪽 손잡이로 툴바를 옮길 수 있습니다. **최소화**는 연결을 유지한 채 창을 작업 표시줄로 내립니다. 툴바의 화면 모드, 코덱, 시스템 단축키, 프레임률, 소리, 전체 화면 설정은 접속하는 PC에 상대 기기별로 저장됩니다. 상대를 우클릭해 **원격 제어 · 현재 화면** 또는 **원격 제어 · 확장 화면**을 선택합니다. 시스템 단축키 전달이 꺼져 있으면 Alt+Tab은 접속 중인 PC에서 동작합니다.
- **연결 끊기** 또는 **Ctrl+Shift+F12**로 종료합니다. 제어받는 PC에서도 트레이 메뉴 **원격 제어 끊기**로 종료할 수 있습니다. 잠금이 풀린 Windows 세션에서 동작합니다.
- MSI는 Windows 시작 시 실행되는 **FW3 Transfer Service**를 등록합니다. Transfer 본체는 로그인 시 트레이에서 열립니다. 관리자 창도 제어할 기기는 원격 제어를 허용한 뒤 **관리자 창 제어 승인**에서 Windows 승인을 한 번 완료합니다. 두 승인이 있으면 서비스가 로그인 세션의 원격 입력 도우미를 시작합니다. 트레이 설명에서 현재 관리자 입력 상태를 확인할 수 있습니다.
- Windows용 1.4.60부터 설치된 서비스가 관리자 원격 세션의 UAC 도우미를 SYSTEM으로 직접 시작합니다. UAC 원격 제어에 별도의 인증서 신뢰 등록이 필요하지 않습니다.
- CMake의 `FW3_CONSENT_SIGNER`에 코드서명 인증서의 지문을 지정한 MSI는 서명된 도우미와 공개 인증서 `FW3Transfer-UIAccess.cer`를 설치 폴더에 포함합니다.
- 설치된 서비스가 임시 승인 기기의 원격 입력 도우미를 시작하고, 인증된 연결에서 보낸 F8을 관리자 권한의 테스트 창이 받는 것을 확인했습니다. 시험 후 임시 승인을 없애고 기존 기기 설정을 복원했습니다.
- 양쪽 PC가 1.4.9 이상이면 원격 Windows의 기본 포인터 모양이 뷰어에 표시됩니다. 예를 들어 창 모서리에 대면 크기 조절 화살표가 나타납니다.
- 호스트가 Windows 빌드 20348 이상이면 앱 재생음을 뷰어로 보냅니다. 원격 툴바의 **원격 소리 듣기**로 뷰어 재생을 끌 수 있습니다. 원격 연결 중 호스트 출력은 음소거되며 연결이 끝나면 원래 음소거 상태로 돌아갑니다.
- 원격 툴바의 **영상 비트레이트**에서 연결을 유지한 채 비트레이트를 바꿀 수 있습니다. 4K는 8·12·16·24·32·48·64·72·80 Mbps를 제공합니다. 1080p는 8·12·16·18·20 Mbps를 제공합니다. 선택값은 접속하는 PC에 상대 기기와 인코딩 해상도별로 저장되며 재접속의 첫 프레임부터 적용됩니다.
- 전송이 밀릴 때는 인코딩 대기 프레임을 건너뛰어 화면 지연이 쌓이는 것을 줄입니다. 이미 인코딩한 프레임은 순서대로 보냅니다.
- 1.4.19 뷰어는 짧은 수신 간격 변동을 줄이기 위해 일찍 디코딩된 프레임의 표시를 최대 6ms 뒤에 예약합니다. 첫 프레임과 이미 늦게 도착한 프레임에는 이 대기를 적용하지 않습니다.

### 원격 클립보드

Windows PC 간 원격 화면 연결에서는 복사한 항목을 양쪽에서 붙여넣을 수 있습니다. 유니코드 텍스트, HTML·RTF 서식, 비트맵과 메타파일, PNG 등 등록된 메모리 형식, 일반 파일과 폴더를 전송합니다. 앱이 파일 이름과 내용 스트림을 제공하는 가상 첨부 파일도 붙여넣을 수 있습니다.

원격 화면에서 Ctrl+V 또는 Shift+Insert를 누르면 로컬 클립보드 데이터를 먼저 전송합니다. 받는 PC에 파일과 폴더 전체가 저장되면 탐색기에서 붙여넣을 수 있습니다. 받은 복사본은 문서 폴더의 `FW3 Data\FW3 Transfer\Clipboard`에 저장됩니다. 파일을 잘라낸 경우에도 원본을 삭제하지 않고 복사합니다.

메모리 형식은 클립보드 항목당 최대 128 MiB를 처리합니다. 앱 내부 핸들, 로컬 OLE 링크, 보호된 클립보드와 Android 클립보드는 동기화하지 않습니다.

## Wi-Fi Direct 그룹 열기

같은 LAN이나 Wi-Fi Direct에서 기기를 검색하면 Windows와 Android가 서로의 FW3 Transfer 버전을 공유합니다. Windows에서는 기기 툴팁과 기기 설정에서, Android에서는 기기 행에서 버전을 확인할 수 있습니다.

Windows 앱의 툴바에서 **Wi-Fi Direct** 스위치를 켭니다. 그룹이 열리면 작업 표시줄에 쓰이는 창 제목에 Wi-Fi Direct 검색용 PC 이름이 표시됩니다. 트레이에서는 그룹을 유지하고 앱을 종료하면 그룹이 닫힙니다. 마지막으로 선택한 스위치 설정은 다음 실행 때 복원됩니다.

CLI에서도 같은 그룹을 열 수 있습니다.

```powershell
fw3lan wifi-direct host
```

`started` 줄에는 Windows 기기 이름과 공개 접속 키가 표시됩니다. 연결된 기기는 `connected` 줄로 표시됩니다. `Ctrl+C`를 누르면 그룹을 닫습니다. 파일을 주고받을 때는 Windows의 Transfer 앱을 실행해 두세요.

주변 기기 상태는 앱 시작, 새로 고침, 연결·해제, 광고 정보 변경, 정상 종료 이벤트로 갱신합니다. 새로 고침을 받으면 현재 상태를 요청 기기에 응답합니다. 강제 종료나 전원 차단으로 종료 정보를 전송할 수 없으면 다음 새로 고침에서 기기 상태를 확인합니다.

그룹을 연 PC는 같은 LAN에 있는 Transfer에 Wi-Fi Direct 기기 이름을 전달합니다. Android에서는 승인된 PC가 그룹을 광고하면 기기 행에 **Wi-Fi Direct**를 표시합니다. 화면 보기는 Direct 경로로 연결하고 연결이 열리지 않으면 안내를 표시합니다. PC 리모컨과 파일 또는 폴더 보내기도 Direct를 우선 시도합니다. Android의 가까운 기기 권한이 필요하며, 운영체제가 첫 페어링 확인을 표시하면 승인합니다.

Windows에서 Wi-Fi Direct를 광고하는 PC의 원격 화면을 열면 그룹 연결을 먼저 기다린 후, 광고된 링크 로컬 IPv6 주소로 연결합니다. 원격 연결을 시작하기 전에 Direct 경로를 열 수 없으면 일반 연결을 시도합니다. Windows 기기 목록에는 상대 Transfer 버전과 Wi-Fi Direct 상태가 표시됩니다. Android 원격 화면도 PC가 광고한 Wi-Fi Direct 링크 로컬 IPv6 주소를 우선 사용합니다.

PC에서 Android 화면을 보려면 폰에서 해당 PC를 선택하고 **이 폰 화면 공유**를 승인합니다. 폰이 그 PC의 Wi-Fi Direct 그룹에 참가하면 자신의 링크 로컬 주소를 그룹을 연 PC에만 알립니다. PC에서 폰의 원격 화면을 열면 이 주소를 우선 사용하고, Direct 연결을 열 수 없으면 사용할 수 있는 LAN 주소로 연결합니다.

CLI에서는 `fw3lan remote-probe <IPv4> <key> --direct --details`로 그룹 연결과 원격 화면 디코딩을 확인할 수 있습니다.
`--details`는 광고 확인, Windows 기기 탐색, 페어링, 그룹 참가, 주소 확보에 걸린 시간을 밀리초로 출력합니다. 이미 페어링된 기기는 페어링 시간이 생략되고, 광고에 Direct 주소가 있을 때는 광고를 다시 요청하지 않습니다.

## 폴더 동기화

두 Windows PC에서 각각 상대 PC를 우클릭하고 **이 PC와 동기화할 폴더 선택…**을 누릅니다. 처음에는 양쪽에 있는 파일과 하위 폴더를 합칩니다. 이후 어느 쪽에서든 추가, 수정, 삭제하면 상대 PC에 반영합니다. 같은 파일을 양쪽에서 동시에 다르게 수정하면 한 버전은 원래 이름으로 두고 다른 버전은 `(FW3 충돌 1)` 같은 이름으로 보존합니다.

툴바의 **폴더 동기화** 스위치로 중지하거나 다시 시작할 수 있습니다. 파일·폴더 전송 또는 원격 연결 중에는 일시 정지하고 작업이 끝나면 재개합니다. 받는 데이터는 앱 데이터 폴더에 임시 저장하고 SHA-256이 일치하는지 확인합니다. 하위 폴더는 내부 파일을 모두 확인한 뒤 반영합니다.

폴더 동기화에는 양쪽 PC에 같은 최신 버전을 설치하세요. 완료 알림은 양쪽 반영과 동기화 기준 저장이 끝난 뒤 표시됩니다.

상대 PC가 다른 작업으로 바쁘거나 연결이 일시적으로 끊기면 다시 시도합니다. 시작한 동기화가 반복해서 중단되거나 설정이 거절되면 오류를 표시하고 폴더 변경, 상대 PC의 재접속 또는 새로 고침을 기다립니다.

CLI에서도 양쪽 PC에서 `fw3lan sync <상대-IPv4> <상대-기기-키> <폴더>`를 실행할 수 있습니다. 종료는 `Ctrl+C`입니다.

## CLI

### 게임

### 게임 전용 세션

#### 일반 Windows 세션에서 게임 송출

같은 LAN에서 앱이 등록된 Windows 기기를 선택하면 **앱 실행** 메뉴가 표시됩니다. 등록된 기기의 주소와 접속 키로 목록을 불러옵니다. 별도 Windows 계정의 키로 실행하는 호스트에는 `fw3lan game-connect <IPv4> <host-key>`로 연결할 수 있습니다.

앱을 실행할 PC의 툴바에서 **앱 관리**를 열어 실행 파일을 추가하고 표시 이름을 저장합니다. Fold8에서도 기기 메뉴의 **앱 실행**에서 목록을 불러올 수 있습니다. 다음 명령으로도 현재 Windows 계정에 앱을 등록할 수 있습니다.

```powershell
fw3lan game-register ff7-remake "FINAL FANTASY VII REMAKE" "D:\game\FINAL FANTASY VII REMAKE\End\Binaries\Win64\ff7remake_.exe"
fw3lan game-register second-game "두 번째 게임" "D:\Games\SecondGame\SecondGame.exe"
fw3lan games
fw3lan game-host-local <viewer-key>
```

별도 호스트에 연결할 때는 `listening` 줄의 호스트 키와 PC의 IPv4 주소를 `fw3lan game-connect`에 사용합니다. 목록에서 앱을 선택하면 물리 모니터를 유지한 채 앱 창을 60Hz 가상 모니터로 옮깁니다. 기본 해상도는 1920×1080이며, Fold8의 **연결 설정 → 폰 화면에 맞춤**에서 펼친 화면용 2448×1848 또는 접은 화면용 1972×1248을 사용할 수 있습니다. 목록에서 앱을 빼려면 `fw3lan game-remove <id>`를 실행합니다. 호스트를 종료하려면 `Ctrl+C`를 누릅니다.

Windows 게스트는 GameInput으로, Android 게스트는 Android 입력 API로 게임패드를 읽습니다. 두 게스트 모두 키보드와 마우스를 보낼 수 있습니다. 호스트는 실행한 앱이 포커스를 가진 동안 Windows 키보드·마우스 입력과 가상 게임패드를 사용합니다. 입력을 중단하면 눌린 키와 버튼을 해제합니다. 일반 세션은 호스트의 활성 데스크톱을 사용하므로 로컬 작업에서 다른 창에 포커스를 주면 원격 입력이 일시 중지됩니다. 일반 HID 게임패드의 버튼과 축 배치는 장치가 Windows에 제공한 매핑과 HID 정보에 따라 달라집니다.

일반 세션의 게임패드는 호스트에 [서명된 ViGEmBus 1.22](https://github.com/nefarius/ViGEmBus/releases/tag/v1.22.0)가 설치되어 있으면 가상 Xbox 패드로 표시됩니다. ViGEmBus의 upstream 유지보수는 종료됐으며, 호스트의 드라이버 설치는 FW3 Transfer MSI와 별도입니다. 앱 실행의 새 입력 규격을 사용하려면 호스트와 게스트를 함께 업데이트하세요.

#### 별도 Windows 세션에서 게임 송출

호스트의 관리자 터미널에서 `fw3lan game-child-setting enable`을 실행한 뒤 게임 전용 Windows 계정에 로그인합니다. 이 계정의 일반 터미널에서 게임을 등록하고 영상 호스트를 시작합니다.

```powershell
fw3lan game-register racing "Racing" "C:\Games\Racing\Racing.exe"
fw3lan game-child <viewer-key>
```

Xbox 앱이나 Microsoft Store로 설치한 게임은 시작 메뉴의 앱 ID와 게임 실행 파일 이름을 등록합니다. 게임 전용 Windows 계정에 그 게임이 등록되어 있어야 합니다.

```powershell
fw3lan game-register-app forza-horizon-6 "Forza Horizon 6" "Microsoft.ForteBaseGame_8wekyb3d8bbwe!Forzahorizon6" Forzahorizon6.exe
```

`game-child`가 출력하는 `listening` 줄에 호스트 접속 키가 표시됩니다. 사용자 전환으로 원래 계정에 돌아와도 게임 계정과 `game-child` 명령을 계속 실행해 두면 송출을 유지할 수 있습니다. `Ctrl+C`를 누르면 FW3 게임 호스트와 자식 세션의 연결이 종료됩니다. Windows 자식 세션 설정을 다시 끄려면 관리자 터미널에서 `fw3lan game-child-setting disable`을 실행합니다.

이미 호스트의 로컬 콘솔과 별도로 활성화된 RDP 세션이 있다면 그 세션의 일반 터미널에서 다음 명령을 실행할 수 있습니다.

```powershell
fw3lan game-session
fw3lan game-host <viewer-key> --gamepad
```

등록된 앱이 있는 PC는 기기 목록에 앱 아이콘을 표시합니다. 해당 기기의 **앱 실행** 메뉴를 열면 저장된 기기 키로 앱 목록을 요청합니다. Transfer가 실행 중인 PC는 원격 제어를 승인한 기기에 앱 목록을 제공합니다. 별도 Windows 세션 호스트는 CLI에서 시작합니다. Windows CLI에서는 `fw3lan game-list <IPv4> <host-key>`로 목록을 확인하고, `fw3lan game-connect <IPv4> <host-key> [<id>]`로 실행할 수 있습니다. ID를 생략하면 선택 창을 엽니다. 등록된 앱의 실행 경로는 호스트에 보관하며, `fw3lan games`와 `fw3lan game-remove <id>`로 등록을 관리할 수 있습니다.

자식 세션에서 패드를 사용하려면 관리자 터미널에서 `fw3lan gamepad-approval allow <local-user>`를 한 번 실행하고 게임 계정에서 `fw3lan game-child <viewer-key> --gamepad`로 시작합니다. `gamepad-approval revoke <local-user>`로 다음 시작부터의 승인을 해제할 수 있습니다. 기존 RDP 세션에서 `game-host --gamepad`를 실행하면 그 세션에서 관리자 승인을 받습니다. 게임 실행과 화면 송출은 게임 계정의 일반 권한으로 동작합니다. 가상 Xbox 패드는 뷰어가 게임을 선택할 때 연결되고, 연결이 끝나면 제거됩니다. [드라이버 빌드](Gamepad/README.md)

별도 Windows 세션의 게임패드는 `--gamepad`로 세션 전용 드라이버를 선택했을 때 제공됩니다. 게임 소리는 게임 창을 소유한 프로세스와 그 자식 프로세스에서 캡처합니다.

### 파일 전송과 원격 제어

```powershell
fw3lan --help
fw3lan peers
fw3lan peers --versions
fw3lan name "작업실 PC"
fw3lan receive
fw3lan receive "D:\받은 파일" --once --progress
fw3lan receive "D:\받은 파일" --items 1,3
fw3lan send 192.168.1.25 "C:\파일\보고서.pdf"
fw3lan send --progress 192.168.1.25 "C:\파일\프로젝트"
fw3lan send --retry --limit-kib 2048 192.168.1.25 "C:\파일\프로젝트"
fw3lan history
fw3lan remote-id
fw3lan remote-display status
fw3lan remote-display layout
fw3lan remote-display install
fw3lan remote-recover
fw3lan remote-host <viewer-key>
fw3lan remote-login [IPv4]
fw3lan remote-connect <IPv4> <host-key> [--extend]
fw3lan remote-probe <IPv4> <host-key> [--login] [--4k] [--extend] [--fps 30|60] [--mbps <rate>] [--show] [--interpolate] [--enhance] [--details] [--trace <tsv>]
```

`receive`는 실행한 동안 요청을 자동으로 받습니다. `--items`로 받을 항목의 번호를 지정할 수 있으며, 번호는 1부터 시작합니다. `name`은 다음 실행에 사용할 이름을 설정하며, `name --reset`은 Windows 컴퓨터 이름을 복원합니다. `--progress`는 파일별 진행 상황과 속도를 표준 오류에 출력합니다. 같은 PC에서 GUI와 CLI 수신을 전환하려면 트레이 메뉴에서 GUI를 종료합니다. `--once`는 승인한 파일이나 폴더 하나를 받으면 종료합니다. `send`는 선택한 파일과 폴더를 순서대로 전송합니다. `--retry`를 주면 1.3 이상의 상대 PC와 끊긴 연결을 최대 세 차례 재시도합니다. `--limit-kib`는 발신 상한을 KiB/s 단위로 지정합니다.

표준 출력의 각 줄은 탭으로 구분됩니다. `peers`의 열은 IPv4 주소와 PC 이름입니다. `send`와 `receive`의 열은 동작, 총 바이트, 이어받은 바이트, 경로입니다. `history`의 열은 시간, 방향, 결과, 상대 PC, 바이트, 소요 초, 경로, 상태 메시지입니다. 리디렉션 시 UTF-8을 사용하며 오류는 표준 오류에 출력합니다.

`remote-recover`는 남아 있는 가상 화면과 호스트 소리 복구를 다시 시도합니다. 복구가 필요 없는 항목이나 복구된 항목은 `ready`로 표시합니다. 활성 원격 세션이 사용 중이거나 장치 연결이 필요해 남은 항목은 `pending`으로 표시하고 종료 코드 1을 반환합니다.

**원격 로그인**은 FW3 Transfer에서 Linux의 GNOME 로그인 화면을 엽니다. Windows와 Android의 기기 목록에서 Linux 서버를 선택합니다. 첫 연결에서는 SSH로 서버의 FW3 공개 지문을 확인합니다. 이후에는 기기 광고의 주소와 저장된 지문으로 연결합니다. 접속 기기를 FW3 키로 인증한 후 Ubuntu 로그인 화면에서 Linux 계정으로 로그인합니다. [Linux 원격 로그인 호스트 설정](Linux/README.md)

Windows 원격 창의 **프레임 보간 · 2배 (NVIDIA)**는 모든 송신 해상도에서 Optical Flow SDK 5.0.7의 NvOFFRUC를 사용합니다. 수신 모니터에 원본과 보간 프레임을 모두 표시할 시간이 있을 때 중간 프레임을 만듭니다. GPU나 런타임이 보간을 지원하지 않으면 메뉴에 **사용할 수 없음**이 표시됩니다.

플로팅 메뉴의 **원본 프레임률**에서 30 FPS 또는 60 FPS를 선택합니다. Linux로 원격 로그인할 때는 연결 중에 적용되며, Windows 호스트에서는 선택한 프레임률로 다시 연결합니다. 다음 원본이 늦으면 마지막 화면을 유지합니다. `remote-probe --fps 30 --interpolate`는 보간 프레임을 별도로 집계합니다.

**NVIDIA 화질 개선**은 RTX Video 1.1로 압축 흔적을 완화하고, 수신 화면이 원본보다 크면 업스케일합니다. 두 기능을 켜면 수신기에서 영상만 후처리합니다. 런타임은 MSI와 별도로 `내 문서\FW3 Data\FW3 Transfer\Nvidia Tools`의 `Optical Flow 5.0.7`과 `RTX Video 1.1` 폴더에서 읽습니다. 빌드 시 SDK 경로가 다르면 CMake의 `FW3_NVIDIA_SDK_DIR`을 지정합니다. `remote-probe --interpolate --enhance`에서 NVIDIA 생성 프레임과 화질 개선이 적용된 원본 프레임 수를 확인할 수 있습니다.

관리자 권한 터미널에서 `remote-host`를 실행하려면 **기기 설정 → 관리자 창 제어 승인**에서 상대 기기를 승인해야 합니다. 승인 철회는 실행 중인 관리자 원격 제어에도 적용됩니다.

`remote-display layout`은 현재 Windows 세션의 화면 배치를 읽습니다. TSV 열은 화면 대상 ID, Windows 화면 이름, FW3 가상 화면 여부, 주 화면 여부, X, Y, 너비, 높이입니다. 대상 ID는 같은 Windows 부팅에서 비교하는 값입니다. 화면을 복제하면 해당 출력들은 위치와 주 화면 상태를 공유할 수 있습니다. [Windows DisplayConfig 화면 배치](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/desktop-layout)

`remote-probe`는 등록된 PC의 현재 화면에 1080p로 접속해 10초 동안 영상을 디코딩합니다. 다른 원격 연결과 마찬가지로, 접속 중 호스트 소리는 음소거될 수 있습니다. `--4k`는 최대 4K를 요청하고, `--extend`는 호스트에 가상 화면을 엽니다. `--mbps`는 협상된 인코딩 해상도에서 지원하는 비트레이트를 지정합니다. `--show`를 지정하면 GUI와 같은 표시 경로를 사용하는 측정 창을 엽니다. `--details`는 양쪽이 1.4.18 이상일 때 호스트 캡처 간격 수, 송신 대기로 건너뛴 수, 스케일링·인코딩, 송신 대기, TLS 소켓 쓰기를 함께 기록합니다.

출력은 항목 이름과 값으로 이루어진 TSV입니다. `auth_ms`와 `first_decoded_ms`는 접속 시작부터 인증 완료 및 첫 디코딩까지의 시간입니다. `sample_ms`는 뷰어 측정 길이이고 `host_sample_us`는 첫 측정 프레임부터 마지막 측정 프레임까지 호스트 캡처 시각의 차이입니다. `receive_body_p95_us`는 영상 메시지 헤더를 읽은 뒤 본문 수신까지, `receive_gap_p95_us`는 완료된 수신 사이의 간격입니다. `present_p95_us`와 `present_gap_p95_us`는 표시 API 경로를 측정합니다. 호스트 송신·수신 시계는 별개이며 입력 왕복과 실제 패널 표시 시각은 계산 범위 밖입니다.

`decode_fps_at_p95_gap`과 `present_fps_at_p95_gap`은 각각 연속 디코딩 완료와 표시 API 성공 사이의 95백분위 간격을 초당 프레임으로 환산한 값입니다. 59fps의 간격 기준은 약 16.95ms입니다. 각 단계의 `_gap_max_us`는 중간에 발생한 가장 긴 공백, `_tail_us`는 마지막 프레임부터 측정 종료까지의 공백입니다. 표시 지표는 `--show`에서 출력합니다.

`--show --details`는 디코딩 시작 전에 표시 기한이 지나 참조용으로만 처리한 프레임 수(`present_expired_before_decode`), 기한이 남아 있는데도 DXGI 슬롯 대기나 표시 호출에서 건너뛴 수(`present_swap_drops`), 성공한 표시 호출이 예정 시각을 넘긴 시간의 95백분위(`present_after_due_p95_us`)를 추가로 표시합니다.

프로브는 Windows 뷰어와 동일한 수신 큐와 기본 표시 지연을 사용합니다. `present_late_drops`는 표시 시한을 넘긴 프레임 수입니다. 디코딩 시간 비교를 위해 프로브는 늦은 프레임도 표시용 텍스처까지 준비합니다.

Windows 뷰어는 NVIDIA 드라이버가 지원할 때 3840×2160 H.264를 등록된 CUDA 배열로 디코딩합니다. `--details`의 `decode_output`은 등록된 배열을 사용하면 `opaque`, 일반 디코딩 표면을 사용하면 `linear`로 표시합니다.

해상도를 비교할 때는 호스트에서 같은 60fps 영상을 재생합니다. `width`와 `height`로 실제 인코딩 해상도를 확인합니다. `host_captured_steps`는 60Hz 제한을 거쳐 캡처 경로에서 전달된 프레임 간격 수이고, `host_skipped_steps`는 그 구간에서 송신 대기가 차 있어 인코딩을 생략한 횟수입니다. `host_send_p95_us`는 송신 호출이 끝날 때까지 걸린 시간으로 반대편에 도착하기까지의 시간은 포함하지 않습니다.

`--trace <tsv>`는 프레임별 호스트 캡처 시각, 인코딩과 송신 대기 시간, 뷰어의 수신·디코딩·표시 시각을 저장합니다. 파일은 측정이 끝난 다음 한 번에 기록합니다. 호스트와 뷰어의 시계는 각각 같은 PC에서 연속 프레임 간격을 비교할 때 사용합니다.

## 원격 전송 구조

- RustDesk는 오디오·영상·입력·클립보드를 각각 서비스로 구성하며, Windows 서비스가 사용자 세션의 프로세스도 실행합니다. FW3는 트레이와 파일 드롭을 일반 권한 GUI에서 처리하고, 관리자 창 제어에 별도의 승인된 호스트 프로세스를 사용합니다. [RustDesk 서버](https://github.com/rustdesk/rustdesk/blob/master/src/server.rs), [Windows 프로세스 구현](https://github.com/rustdesk/rustdesk/blob/master/src/platform/windows.rs)
- Sunshine은 영상·오디오·제어를 분리합니다. Moonlight의 UDP 영상 수신은 패킷 순서와 손실을 추적하고, 복구가 끝나지 않은 프레임을 버리며, 수신 및 디코딩 대기 시각을 분리합니다. FW3는 기기 인증된 TLS 연결에서 인코딩 전 프레임 건너뛰기와 송신 시간 한도를 적용합니다. 전송 정체의 원인을 볼 때 `remote-probe`로 수신과 디코딩 수치를 나눠 확인할 수 있습니다. [Sunshine 전송 코드](https://github.com/LizardByte/Sunshine/blob/master/src/stream.cpp), [Moonlight 영상 큐](https://github.com/moonlight-stream/moonlight-common-c/blob/master/src/RtpVideoQueue.c), [Moonlight 프레임 시각](https://github.com/moonlight-stream/moonlight-common-c/blob/master/src/Limelight.h)

## 관리자 승인 후 검증

| 확인할 상황 | 통과 기준 |
| --- | --- |
| 양쪽 PC에서 MSI 업데이트 후 개인 네트워크로 연결 | 기존 기기 키와 승인 설정이 유지되고 파일 전송과 원격 연결이 동작합니다. 종료 후 제거까지 검증하는 테스트 PC에서는 MSI가 등록한 방화벽 규칙도 정리됩니다. |
| 일반 탐색기에서 Transfer로 끌어놓고, 등록된 PC에서 관리자 작업 관리자 조작 | 일반 탐색기의 파일 드롭이 수락되고 승인받은 원격 제어에서 클릭, 제목 표시줄 이동, 모서리 크기 조절이 동작합니다. |
| 설정에서 가상 모니터 설치, 4K 확장 접속, 정상 종료와 강제 종료 | 임시 주 화면에서 앱을 열 수 있고, 뷰어 종료·네트워크 단절·호스트 종료 후 물리 주 화면과 작업 표시줄이 돌아옵니다. 다음 시작 시 `fw3lan remote-recover`의 `display`가 `ready`입니다. |
| 관리자 호스트에서 재생 장치를 바꾼 뒤 강제 종료 | 연결 중 호스트에 소리가 나지 않고 뷰어에서만 재생됩니다. 복구 후 연결 전의 호스트 음소거 상태가 돌아옵니다. 장치가 분리된 상태에서 `audio`가 `pending`이면 다시 꽂고 복구를 실행할 때 `ready`가 됩니다. |

4K 복구 검증에서는 호스트에서 연결 전·중·후에 각각 `fw3lan remote-display layout`을 실행합니다. 연결 중에는 `virtual` 행에 `primary`와 `3840 × 2160`이 표시되어야 합니다. 연결 후에는 `virtual` 행이 사라지고, 연결 전의 물리 화면 대상 ID·주 화면·좌표·해상도가 돌아와야 합니다. 작업 표시줄이 원래 화면으로 돌아오는지도 함께 확인합니다. 자동 복구를 판정할 때는 이 비교를 먼저 하고, 복구가 남으면 `fw3lan remote-recover`로 수동 복구를 확인합니다.

## Android PC 리모컨

Android 0.1.13과 Windows 1.4.29부터 폰에서 승인된 PC를 누르고 **PC 리모컨 · 멀티미디어**를 열 수 있습니다. Windows에서 폰을 우클릭하고 **기기 설정 → 원격 제어 허용**을 켜면 미디어 재생·이전·다음·정지와 PC 볼륨·음소거를 제어할 수 있습니다. 리모컨 연결은 영상과 음성을 전송하지 않습니다. 명령줄에서는 `fw3lan remote-media`를 사용합니다.

## Android ADB 연결 도구

Windows 앱의 **설정 → 연결 도구 → ADB 도구 설치**에서 설치합니다. 도구가 없는 PC에서 USB 또는 무선 ADB 연결을 시작해도 다운로드 여부를 묻습니다. 설치가 완료되면 요청한 연결을 이어갑니다.

`Install-AndroidTools.ps1`을 PowerShell에서 직접 실행할 수도 있습니다. 공식 scrcpy Windows x64 패키지의 SHA-256을 확인하고, 번들 ADB와 함께 Windows 문서의 `FW3 Data\FW3 Transfer\Android Tools`에 설치합니다. 스마트폰의 ADB 승인 절차는 계속 필요합니다.

폰에서 **무선 디버깅 → 페어링 코드로 기기 페어링**을 연 다음, Windows에서 **설정 → 연결 도구 → 무선 ADB 설정**을 선택하세요. 폰의 페어링 팝업에 나온 주소와 코드를 넣습니다. 자동 검색이 되지 않으면 무선 디버깅 메인 화면의 연결 주소를 같은 창에 입력할 수 있습니다. 화면을 보려면 안드로이드 기기를 우클릭하고 **USB · 무선 ADB**에서 연결 방식을 선택합니다.

## 빌드

Visual Studio 2022 C++ Build Tools, Windows SDK, CMake, WiX 4.0.6이 필요합니다. 1.4 설치본을 빌드하려면 [nv-codec-headers 13.0.19.0](https://github.com/FFmpeg/nv-codec-headers/tree/n13.0.19.0/include/ffnvcodec)과 [Virtual Display Driver 26.12.3의 서명된 x64 드라이버 패키지](https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/tag/26.12.3)를 준비합니다. 드라이버 폴더에는 릴리스와 같은 태그의 [라이선스](https://github.com/VirtualDrivers/Virtual-Display-Driver/blob/26.12.3/LICENSE)를 `Virtual-Display-Driver-LICENSE.txt` 이름으로 둡니다.

4K NVDEC 배열 출력을 포함하려면 [nv-codec-headers 13.1.15.0](https://github.com/FFmpeg/nv-codec-headers/tree/n13.1.15.0/include/ffnvcodec)의 `ffnvcodec` 폴더를 `FW3_NVDEC_INCLUDE_DIR`로 지정합니다. NVENC는 별도로 지정한 13.0 헤더를 계속 사용합니다.

```powershell
wix extension add -g WixToolset.Firewall.wixext/4.0.6
cmake -S "FW3 Transfer" -B "FW3 Transfer/build" -A x64 -DFW3_NVENC_INCLUDE_DIR="<13.0의 ffnvcodec 폴더>" -DFW3_NVDEC_INCLUDE_DIR="<13.1의 ffnvcodec 폴더>" -DFW3_VDD_DIR="<압축을 푼 드라이버 폴더>"
cmake --build "FW3 Transfer/build" --config Release --target FW3TransferMsi
```

패키징 단계에서 MSI와 설치되는 실행 파일의 합계를 각각 확인한 뒤 루트의 최신 MSI를 교체합니다.
## Cloudflare 터널

Windows 중계 호스트에서 Cloudflare의 고정 호스트를 사용할 수 있습니다. Transfer 전용 서브도메인과 터널을 만들고, 공개 애플리케이션의 원본 주소를 `http://127.0.0.1:47643`, 경로를 `^/fw3-relay$`로 설정합니다. Cloudflare Tunnel은 무료 요금제에서도 쓸 수 있으며 공개 호스트의 동영상 및 대용량 파일 사용에는 서비스 조건이 적용됩니다.

**연결 도구 → Cloudflare 도구 설치** 또는 `fw3lan cloudflare-install`은 공식 Windows 실행 파일을 다운로드하고 SHA-256을 확인한 뒤 내 문서의 `FW3 Data\FW3 Transfer`에 저장합니다. Windows 앱에서는 **외부 접속 설정 → 외부 접속 서버 동작**에 주소와 토큰을 입력합니다. 명령줄에서는 아래 세 줄을 UTF-8 `.fw3tunnel`로 저장하고 `fw3lan cloudflare-configure <파일>`을 실행하면 다음 앱 시작 때 적용됩니다.

```text
FW3-CLOUDFLARE/1
transfer.example.com
Cloudflare 대시보드에 표시된 해당 터널 토큰
```

Windows에서 터널이 연결되면 같은 Wi-Fi의 Transfer가 외부망 등록을 요청합니다. 상대 기기에서 한 번 승인하면 주소와 기기별 중계 키가 전달됩니다. Windows 앱은 트레이에서 중계와 터널을 유지하고 다음 시작 때 다시 연결합니다. 원격 제어 권한은 설정에서 해당 기기에 따로 부여합니다. Android에는 추가 터널 앱이 필요 없습니다.

Cloudflare 토큰은 저장한 Windows 사용자 계정으로 암호화됩니다. 평문으로 저장했던 토큰은 **외부 접속 서버 동작**에서 다시 입력해 저장하면 교체됩니다. 명령줄에 사용한 `.fw3tunnel` 원본 파일에는 입력한 토큰이 들어 있습니다.

트레이 메뉴에서 **종료**를 선택하면 앱이 시작한 중계와 Cloudflare 터널, Wi-Fi Direct, 폴더 동기화, 파일 전송과 원격 세션을 중지하고 앱에서 연 ADB 화면도 닫습니다. Windows 서비스로 설치된 `FW3TransferService`는 별도로 유지되며, 별도 터미널에서 실행한 `fw3lan wifi-direct host`는 해당 터미널에서 종료합니다.

외부 접속을 받는 PC를 교체할 때는 기존 PC의 외부 접속을 중지하고 새 PC에 같은 Cloudflare 주소와 토큰을 저장합니다. 새 PC는 별도의 Transfer 인증 키를 사용하므로 같은 Wi-Fi에서 기기를 다시 한 번 승인하면 중계 키가 갱신됩니다. 원격 제어 허용도 새 PC에서 지정합니다.

## MSI 업데이트

설치해서 사용할 새 MSI를 빌드할 때는 [공통 MSI 업데이트 규칙](../AGENTS.md#배포)을 따릅니다. Windows용 installer.wxs, CMakeLists.txt와 transfer.rc의 버전을 맞춥니다.
