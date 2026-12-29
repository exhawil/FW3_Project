# FW3 SystemInfo

Windows 부팅과 로그온 시 자동으로 실행되도록 등록된 항목을 확인하는 FW3 앱입니다. **Run** 화면은 사용자, 컴퓨터, 32비트 섹션으로 나뉘며 각 섹션에 RunOnce가 포함됩니다. **서비스** 화면은 Windows 리소스 보호 대상 파일을 OS 서비스, 파일의 회사 정보가 Microsoft인 제품을 MS 서비스로 분류합니다. 확인할 수 없는 항목은 기타 서비스에 표시합니다. 열 제목을 클릭하면 섹션 안에서 정렬 방향이 바뀝니다.

앱을 열면 Run 항목을 먼저 조회합니다. 서비스, 시작프로그램 폴더, 예약 작업은 처음 열 때 각각 조회합니다. 시작 항목을 변경하거나 새로 고침하면 다른 보기의 조회 내용을 무효화합니다.

**내부망 네트워크 맵**에서 스캔 범위를 IPv4 주소, CIDR 또는 시작·끝 IP로 지정한 뒤 **새로 고침**을 누르면 최대 4,096개 주소에서 응답한 장비를 확인합니다. 목록은 IP, 장비 종류, 제조사, MAC 주소, 연결 방식, 표시 이름과 열린 포트를 보여줍니다. IP가 기본 정렬 기준입니다. **이름 수정**으로 저장한 표시 이름과 스캔 범위는 다시 실행해도 유지됩니다.

제조사는 [Wireshark MAC 등록 조직 데이터](https://www.wireshark.org/download/automated/data/manuf)를 앱에 포함해 조회합니다. 네트워크 어댑터의 등록 조직이 장비 본체의 제조사와 다를 수 있습니다. 장비 종류는 이 PC, 기본 게이트웨이 또는 호스트명과 포트에서 추정한 유형을 표시합니다. 연결 방식은 이 PC의 물리 네트워크 인터페이스에서 확인합니다. 원격 장비의 연결 방식은 미확인으로 표시합니다.

**상세 스캔**은 선택한 장비에 같은 포트 범위를 적용합니다. 기본값 `common`은 자주 쓰는 TCP 포트와 UDP 53, 123, 1900을 확인합니다. `tcp:80,443;udp:53` 또는 `tcp:1-1024`처럼 범위를 지정할 수 있습니다. UDP 결과에는 응답을 받은 포트가 표시됩니다.

최근 장비 검색 결과와 상세 스캔의 포트 범위, 확인 시각, 열린 포트는 `내 문서\FW3 Data\FW3 SystemInfo\NetworkResults.bin`에 저장합니다. 앱에서 목록을 열거나 CLI에서 `network results`를 실행하면 같은 저장 데이터를 조회합니다. 새로 고침에서 IP와 MAC이 모두 일치한 장비는 상세 스캔 결과를 유지합니다.

~~~powershell
fw3sysinfo network range 192.168.1.0/24
fw3sysinfo network scan --details
fw3sysinfo network name 192.168.1.20 '사무실 프린터'
fw3sysinfo network detail 'tcp:80,443;udp:53' 192.168.1.20 192.168.1.21
fw3sysinfo network results --json
fw3sysinfo network results 192.168.1.20 --json
~~~

시작 항목 화면에서 **Ctrl+F**로 이름, 등록 이름, 명령 또는 대상 경로를 검색하고 **대상 전체** 메뉴에서 누락이나 판정 보류만 볼 수 있습니다. 검색과 필터는 현재 조회 결과에 적용합니다.

**파일 검사** 메뉴에서 선택한 로컬 파일의 내장 서명 또는 Windows 카탈로그 서명, 서명자, SHA-256과 파일 버전을 확인할 수 있습니다. 파일이 자체적으로 기록한 회사 이름도 표시합니다. 목록 전체 검사에서는 같은 경로를 한 번만 확인하고 관련 등록을 함께 보여줍니다. Windows의 로컬 신뢰 정책을 사용하며 인증서 해지 여부는 조회하지 않습니다. 파일·해시 전송이나 파일 실행 없이 확인합니다. 같은 메뉴에서 등록 위치를 복사하거나 로컬 대상 파일을 탐색기에서 선택할 수 있습니다.

**변경 비교 → 현재 항목을 기준으로 저장**으로 기준을 기록해 두면 앱 설치 전후의 Run·RunOnce, 시작프로그램 폴더, 자동 시작 서비스, 부팅·로그온 예약 작업을 비교할 수 있습니다. **저장된 기준과 비교**는 추가·변경·목록에서 사라진 항목의 이전과 현재 값을 표시합니다. 서비스 실행 상태와 PID는 비교 대상에서 제외합니다. 예를 들어 서비스를 수동 시작으로 바꾸면 자동 시작 목록에서 사라진 항목으로 표시됩니다. 수집이 일부 실패한 출처는 실패 시점에 보이지 않았던 항목을 새로 생기거나 사라진 것으로 단정하지 않습니다. 앱의 기준 파일은 `내 문서\FW3 Data\FW3 SystemInfo\StartupBaseline.bin`에 저장합니다.

~~~powershell
fw3sysinfo file-audit 'C:\Windows\System32\kernel32.dll' --sha256 --json
fw3sysinfo startup-audit capture '.\before-install.fw3startup' --json
fw3sysinfo startup-audit compare '.\before-install.fw3startup' --json
fw3sysinfo startup-audit signatures --source run-user --attention --json
fw3sysinfo startup-audit location 'run-machine32:Example' --json
~~~

서비스에 두 가지 정보를 제공합니다. **중지 영향**은 서비스의 기능과 해당 기능을 쓰는 상황을 바탕으로 낮음, 기능 의존, 높음, 시스템 핵심, 근거 부족으로 표시합니다. **SCM 상태**는 현재 중지 요청 수락 여부와 확인된 활성 직접 종속 서비스를 표시합니다. **전체 서비스**를 켜면 수동 시작 및 사용 안 함 서비스도 볼 수 있습니다. 항목을 선택하면 등록 설명과 평가 이유를 볼 수 있고, 공개 문서가 있는 경우 **출처 열기**로 근거를 확인할 수 있습니다. Windows IoT Enterprise 안내는 서비스의 기능과 잠재적 영향을 파악하는 참고 자료입니다. 개별 서비스의 Windows 데스크톱 평가에는 기능의 사용 여부와 중지 시 영향을 반영합니다.

서비스의 **종속 관계**에는 먼저 필요한 서비스와 서비스 그룹, 선택한 서비스에 의존하는 서비스가 표시됩니다. 확인할 수 있는 경우 현재 실행 상태도 함께 표시합니다. CLI는 `fw3sysinfo services dependencies Spooler --json`처럼 사용합니다.

**대상 누락** 열에서 파일 있음, 누락, 판정 보류를 확인합니다. Run, 서비스, 기록 화면에서는 섹션 제목을 클릭해 접거나 펼 수 있습니다. 설정 왼쪽의 **히스토리**에서 **정지 항목**, **삭제 항목**, **백업 기록**을 엽니다. 정지 항목에서는 자동 시작을 복원하거나 관리자 권한으로 삭제할 수 있습니다. 삭제 항목에서는 삭제 등록을 복원하고, 백업 기록에서는 수정 이력도 복원할 수 있습니다. 세 기록 화면은 출처별로 묶이며 작업 날짜 등 열 정렬은 각 섹션 안에서 적용됩니다.

| 출처 | 조회 | 수정 | 삭제·복원 |
| --- | --- | --- | --- |
| Run·RunOnce | 현재 사용자, 컴퓨터 64비트·32비트 등록 | 명령과 인수 | 등록 값 |
| 시작프로그램 폴더 | 현재 사용자와 공용 폴더의 일반 파일 | .lnk 대상 경로 | 일반 파일 |
| 자동 시작 서비스 | 시작 유형, 서비스 상태, PID, 확인 가능한 서비스 DLL | 시작 유형과 전용 프로세스 서비스의 실행 명령 | 중지 상태이며 복원 가능한 구성의 전용 서비스 |
| 예약 작업 | 부팅·로그온 트리거, 사용 상태, 실행 동작 | 사용 상태 또는 단일 실행 동작의 대상 경로 | 실행 중인 인스턴스가 없고 복원 가능한 부팅·로그온 작업 |

정지하면 Run·RunOnce 등록이나 시작 폴더 파일이 복원용 백업으로 이동합니다. 서비스와 예약 작업은 자동 시작을 끄고 실행 중인 인스턴스에 정지를 요청합니다. 복원하면 이전 시작 설정이 돌아오며 다음 시작 조건부터 적용됩니다.

서비스에서 **수정 → 시작 유형 변경**을 열면 자동, 자동 (지연), 수동, 사용 안 함을 선택할 수 있습니다. 시작 유형 변경은 백업 기록에 남고 이전 시작 유형을 복원할 수 있습니다. 시작 유형을 바꾼 서비스는 변경 기록이 적용되는 동안 서비스 화면에서 계속 확인할 수 있습니다.

앱을 열거나 새로 고침하면 각 항목에 마지막으로 적용한 시작 유형 변경, 정지 또는 삭제를 현재 상태와 비교합니다. 차이가 있는 항목은 배경색과 **상태 다름**으로 표시됩니다. 기록을 선택하면 기록된 상태와 현재 상태를 볼 수 있습니다. **정지 항목**, **삭제 항목**, **백업 기록**의 작업 날짜는 Windows의 현지 시간을 사용합니다.

서비스 삭제는 SCM을 통해 등록을 제거합니다. 드라이버, 공유 호스트 서비스, 종속성이 있는 서비스, 별도 자격 증명이나 지원 범위 밖의 설정이 있는 서비스는 삭제에서 제외됩니다. 예약 작업 재등록은 대화형 사용자, 서비스 계정, 그룹 및 S4U 로그온을 지원합니다. 다시 등록할 때 계정 암호가 필요한 작업은 정지할 수 있으며 삭제에서는 제외됩니다. 대상 변경 시 기존 인수와 작업 디렉터리를 유지합니다.

판정 보류에는 상대 경로, 다른 사용자로 실행될 때 달라지는 환경 변수, 네트워크 경로, 접합점·심볼릭 링크·오프라인 파일, COM 동작 등이 포함됩니다. 시작 목록에서는 실행기나 인터프리터가 실행하는 스크립트와 인수의 파일을 별도로 검사하지 않습니다. MSI 관리 바로가기는 대상이 자동 복구될 수 있어 판정을 보류합니다. 프로세스 PID는 서비스의 SCM 보고값이나 현재 실행 파일 경로 일치로 표시합니다. 경로 일치만으로 해당 시작 등록이 프로세스를 실행했는지 확인할 수 없습니다.

## 프로그램 설치/제거

보기 메뉴의 **프로그램 설치/제거**에서 Windows에 제거 항목으로 등록된 데스크톱 프로그램의 게시자, 버전, 설치 날짜, 설치 범위, 등록 용량과 설치 위치를 볼 수 있습니다. 등록 용량은 설치 관리자가 제공한 추정치입니다. MSI의 등록 날짜는 패치나 수리 이후 변경될 수 있습니다.

프로그램을 선택하고 **연결 스캔**을 누르면 설치 폴더의 파일과 Windows 설치·실행 등록에서 확인한 연결을 조회합니다. 연결 정보 창에서 유형과 확인 근거를 보고 경로를 복사할 수 있습니다. **일괄 스캔**은 표시 중인 모든 프로그램의 스캔 용량과 연결 수를 채웁니다. 스캔 중 취소하면 완료한 프로그램의 결과가 유지됩니다. 스캔 용량은 확인한 파일의 논리적 크기 합계입니다. 설치 폴더 밖의 파일은 등록 정보에서 연결을 확인할 수 있을 때만 집계합니다. 네트워크 경로와 링크·정션은 따라가지 않습니다.

**상세 검색**은 MSI 파일 테이블, 제품 GUID, 레지스트리 값에 들어 있는 절대 경로, COM·파일 연결과 기본 앱 등록, 시작 메뉴와 바탕 화면 바로가기, 연결된 데이터 폴더를 검색합니다. 파일과 레지스트리 결과에 발견 근거가 표시됩니다. 검색 범위에는 현재 사용자의 `SOFTWARE`와 컴퓨터의 32·64비트 `SOFTWARE` 보기가 포함됩니다. 다른 계정의 사용자 하이브와 오프라인 디스크는 검색 범위 밖입니다.

**설치 추적**에서 MSI 또는 EXE를 고르면 Windows ETW 기록을 시작한 뒤 설치기를 실행합니다. 직접 실행한 설치기와 그 하위 프로세스의 파일·레지스트리 이벤트를 실시간으로 `내 문서\FW3 Data\FW3 SystemInfo\InstallTraces\Events`에 TSV로 저장합니다. 설치 도중 생성됐다가 제거된 항목도 이벤트 로그에 남습니다. 로그에는 시각, PID, 작업, 상태, 경로와 레지스트리 값 이름이 들어갑니다. 설치 종료 후에도 자식 프로세스가 작업 중이면 기록이 계속됩니다. **기록 완료**를 누르면 그때까지의 로그를 저장하며 설치는 계속 진행됩니다.

연결을 확인한 프로그램은 목록에 `[설치 추적]`으로 표시되고, 확인된 변경 경로가 상세 검색과 제거 미리보기에 사용됩니다. 독립적으로 실행 중인 Windows Installer 서비스나 다른 프로세스의 작업은 설치기 계보에 속하지 않습니다. Windows가 누락을 보고하거나 로그 한도에 도달하면 결과에 표시됩니다. CLI의 `--trace --json`은 `event_log`와 `finished_early`도 제공합니다.

**설치**는 선택한 로컬 MSI 또는 EXE 파일을 실행합니다. **제거**는 연결을 먼저 스캔하고 Windows에 등록된 제거 도구를 실행합니다. 제거가 끝나면 이전 스캔에 나온 경로를 다시 확인합니다. Windows에서 종료를 확인할 수 없는 제거 도구는 끝난 시점을 사용자에게 묻습니다. 비교 결과에서 **전체 삭제**, **선택 삭제**, **남겨두기**를 선택할 수 있습니다. 설치 등록이 남아 있으면 결과를 조회할 수 있습니다.

**강제 제거**는 선택한 프로그램을 다시 스캔해 파일과 레지스트리를 두 섹션으로 보여줍니다. **전체 삭제**는 삭제 가능으로 표시된 항목 모두에 적용됩니다. **선택 삭제**는 각 섹션에서 Ctrl 또는 Shift로 선택한 삭제 가능 항목에 적용됩니다. 삭제할 수 있는 범위는 전용 설치 폴더의 파일, 현재 사용자 AppData에서 이름이 일치하고 다른 설치 프로그램과 공유되지 않는 데이터 폴더의 파일, 해당 제거 등록, 전용 설치 폴더를 가리키는 App Paths입니다. 서비스, 자동 시작, 파일 연결, COM 및 확인된 MSI 레지스트리 연결은 조회용입니다. Windows Installer가 관리 중인 제품은 등록된 제거 도구로 제거합니다.

강제 제거와 일반 제거 후 정리에서 선택한 파일과 레지스트리 키는 영구 삭제합니다. 삭제 확인 창에 적용 건수가 표시됩니다.

~~~powershell
fw3sysinfo programs list --json
fw3sysinfo programs inspect 'machine64:Example' --json
fw3sysinfo programs scan 'machine64:Example' --json
fw3sysinfo programs scan 'machine64:Example' --detailed --json
fw3sysinfo programs scan-all --json
fw3sysinfo programs install 'C:\Downloads\Example.msi' --interactive
fw3sysinfo programs install 'C:\Downloads\Example.msi' --interactive --trace --json
fw3sysinfo programs uninstall 'machine64:Example' --interactive
fw3sysinfo programs force-remove 'machine64:Example' --json
fw3sysinfo programs force-remove 'machine64:Example' --file 'C:\Example\Example.exe' --yes
fw3sysinfo programs force-remove 'machine64:Example' --all --yes
~~~

프로그램 ID는 목록에서 확인합니다. `scan-all`은 설치된 프로그램마다 집계 결과를 출력합니다. 개별 스캔에서 발견한 파일이 100,000개를 넘으면 경로 목록을 제한하고 집계는 계속합니다. 설치와 제거 CLI 명령은 상호작용형 도구를 실행한 뒤 시작 성공 여부를 반환합니다.
강제 제거의 미리보기에서 경로와 삭제 가능 여부를 확인할 수 있습니다. 선택 삭제에는 미리보기의 경로를 `--file` 또는 `--registry`로 넘기며 옵션을 반복할 수 있습니다.

## 벤치마크

**보기 → 벤치마크**에서 쓰기 가능한 로컬 폴더와 테스트 파일 크기(64, 256, 1024 MiB)를 선택합니다. 디스크에 동시에 요청을 한 건씩 보내며 1 MiB 순차와 4 KiB 순차·랜덤 읽기 및 쓰기를 표시합니다. 4 KiB는 프로필별 방향마다 4,096회(16 MiB)를 측정합니다. 랜덤 주소는 선택한 파일 크기 전체에 걸쳐 분포합니다.

Windows 파일 데이터 캐시를 우회하고 쓰기 시간에 마지막 플러시를 포함합니다. 컨트롤러 캐시와 현재 디스크 부하는 결과에 영향을 줄 수 있습니다. 전송률의 MB는 1,000,000바이트입니다. 선택한 폴더의 임시 파일은 성공, 취소 또는 오류로 닫힐 때 삭제됩니다.

~~~powershell
fw3sysinfo benchmark disk --folder 'D:\Benchmarks' --size-mib 256 --json
~~~

## 시스템 정리

정리 창의 **다시 검사**는 현재 상태를 다시 조회합니다. **상세 보기**에서 조회 경고와 최근 작업의 실패 이유를 복사할 수 있습니다. 셸 확장과 예약 작업 진단은 처음에 확인된 문제를 표시하고 **판정 보류 포함**을 켜면 확인하지 못한 항목을 함께 보여줍니다. 예약 작업의 혼합 선택에서는 비활성화할 수 있는 항목 수와 제외할 항목 수를 확인 창에 표시합니다.

**보기 → 시스템 정리**에서 **파일 연결 정리** 아이콘을 누르면 정리 후보를 확인할 수 있습니다. 현재 사용자 또는 컴퓨터에 등록된 열기 명령이 로컬 고정 디스크에서 사라진 실행 파일을 가리키면 관련 확장자, 발견 근거, ProgID 또는 앱 등록, 원래 명령과 레지스트리 경로를 표시합니다. 발견 근거는 확장자의 기본 등록, 연결 프로그램 후보, 사용자 선택 등록 등을 구분합니다. 상대 경로, 네트워크 경로, COM·DDE를 사용하는 연결 등 실행 파일 누락을 확정하기 어려운 명령은 건너뜁니다.

검토한 항목을 선택하고 **선택 정리…**를 누릅니다. 삭제 직전에 등록 값과 실행 파일을 다시 확인하고, `내 문서\FW3 Data\FW3 SystemInfo\SystemBackups`에 항목별 백업과 `file-associations-*.reg` 내보내기 파일을 저장한 뒤 열기 명령의 기본값을 제거합니다. 다음에 파일을 열 때 Windows에서 기본 앱을 다시 선택해야 할 수 있습니다.

**정리 기록…**에서 복원 가능한 항목 하나를 선택하고 **선택 복원…**을 누르면 원래 명령을 되돌립니다. 삭제가 확인된 항목 중 같은 등록 키에 원래 명령이 있던 자리가 비어 있고 키가 변경되지 않은 경우에만 복원합니다. 앱 재설치 등으로 명령이 다시 생겼다면 **변경 충돌**로 표시되고 CLI는 종료 코드 `4`를 반환합니다. 이전 버전의 `.reg` 백업은 Windows 레지스트리 편집기에서 확인하고 가져올 수 있습니다.

~~~powershell
fw3sysinfo associations scan --json
fw3sysinfo associations clean --registry 'HKCU\Software\Classes\Example.File\shell\open\command' --yes --json
fw3sysinfo associations history --json
fw3sysinfo associations restore 'm-01234567-89AB-CDEF-0123-456789ABCDEF' --json
~~~

**App Paths 정리**는 현재 사용자와 컴퓨터에 등록된 App Paths에서 기본값이 가리키는 로컬 실행 파일이 사라진 항목을 찾습니다. 등록 이름, 원래 기본값, 확인한 실행 파일 경로와 레지스트리 위치를 표시합니다. 컴퓨터의 App Paths는 32비트·64비트 앱이 공유하므로 한 번만 검사합니다. 네트워크·이동식 드라이브 경로와 사용자마다 달라질 수 있는 컴퓨터 범위의 환경 변수 경로는 건너뜁니다.

**선택 정리…**는 기본값을 백업하고 제거합니다. 같은 등록의 `Path` 등 다른 값은 유지됩니다. **정리 기록… → 선택 복원…**으로 항목 하나를 되돌릴 수 있습니다. 정리 후 재설치 등으로 등록 값이나 키가 바뀌면 변경 충돌로 표시하며 CLI는 종료 코드 `4`를 반환합니다.

~~~powershell
fw3sysinfo app-paths scan --json
fw3sysinfo app-paths clean --registry 'HKCU\Software\Microsoft\Windows\CurrentVersion\App Paths\Example.exe' --yes --json
fw3sysinfo app-paths history --json
fw3sysinfo app-paths restore 'm-01234567-89AB-CDEF-0123-456789ABCDEF' --json
~~~

**탐색기 셸 확장 진단**은 탐색기 우클릭 메뉴의 레거시 COM 등록을 조회합니다. 파일 유형 또는 위치, 핸들러 이름, CLSID, 네이티브 COM 서버 키와 DLL 경로를 표시합니다. 로컬 DLL 누락과 네이티브 인프로세스 등록 없음은 구분해서 보여줍니다. 상대 경로, 확인이 어려운 경로 또는 COM 리디렉션은 판정을 보류합니다. 이 도구는 핸들러를 실행하거나 레지스트리를 변경하지 않습니다.

~~~powershell
fw3sysinfo shell-extensions scan --missing --json
fw3sysinfo services list --json
fw3sysinfo services inspect RpcSs --json
~~~

**끊어진 예약 작업 진단**은 모든 예약 작업 폴더에서 로컬 고정 디스크의 실행 대상이 사라진 항목을 찾습니다. 작업 이름, 실행 조건, 원래 명령, 대상 경로와 발견 근거를 표시합니다. PowerShell의 첫 옵션이 `-File`인 명령과 Windows Script Host·Python의 첫 인수가 스크립트인 명령도 확인합니다. 상대·네트워크·환경 변수 경로, 해석이 어려운 실행기 인수, 여러 동작을 가진 작업은 **판정 보류**로 표시합니다.

**선택 비활성화…**는 단일 동작의 누락과 등록 상태를 다시 확인하고, 관리자용 SystemBackups에 기록을 저장한 뒤 작업의 사용 상태를 끕니다. 실행 중인 인스턴스는 계속 실행됩니다. **정리 기록… → 선택 복원…**은 그대로 남아 있는 작업의 사용 상태를 복원합니다. 파일 식별자·수정 시간 또는 작업 정의가 바뀌면 **변경 충돌**로 표시하고 CLI는 종료 코드 `4`를 반환합니다. 작업 등록 파일을 확인할 수 없는 항목은 진단에 표시되며 비활성화할 수 없습니다.

~~~powershell
fw3sysinfo task-cleanup scan --missing --json
fw3sysinfo task-cleanup disable '\Vendor\ExampleUpdate' --yes --json
fw3sysinfo task-cleanup history --json
fw3sysinfo task-cleanup restore 'm-01234567-89AB-CDEF-0123-456789ABCDEF' --yes --json
~~~

**시작 메뉴 바로가기 정리**는 현재 사용자와 모든 사용자용 시작 메뉴 폴더에서 로컬 대상이 사라진 Windows 바로가기(.lnk)를 찾습니다. 시작프로그램 폴더, 인터넷 바로가기, Windows Installer가 관리하는 바로가기와 네트워크 등 판정이 어려운 연결은 건너뜁니다.

**선택 정리…**는 대상과 바로가기를 다시 확인한 뒤 백업하고 선택한 바로가기만 삭제합니다. 백업은 `내 문서\FW3 Data\FW3 SystemInfo\SystemBackups\start-menu-*`에 저장합니다. 복원하려면 `CurrentUser` 또는 `AllUsers` 아래의 바로가기를 해당 범위의 시작 메뉴 폴더에 같은 상대 경로로 복사합니다.

~~~powershell
fw3sysinfo start-menu scan --json
fw3sysinfo start-menu clean --shortcut 'C:\Path\Example.lnk' --yes --json
~~~

**저장 공간 정리**에서는 임시 파일, 오류 보고서 및 덤프, 휴지통 항목을 개별 선택할 수 있습니다. 사용자와 Windows의 Temp 폴더에 있는 7일 이상 된 `.tmp`·`.temp`와 14일 이상 된 WER 보관 보고서 및 기본 위치의 크래시 덤프를 찾아 표시합니다. 휴지통에는 원래 위치와 삭제일을 표시합니다. 범주별 합계와 선택 용량은 크기를 확인할 수 있는 항목을 기준으로 합니다.

처음에는 모든 항목의 선택이 비어 있습니다. 삭제 직전에 파일과 휴지통 항목을 다시 확인합니다. 선택한 항목은 영구 삭제합니다.

~~~powershell
fw3sysinfo storage scan --json
fw3sysinfo storage clean --item 'ID_FROM_SCAN' --yes --json
~~~

## CLI

시작 항목과 설치 프로그램은 툴바의 **숨기기**로 화면에서 숨길 수 있습니다. **히스토리 → 숨긴 항목**에서 숨긴 날짜를 확인하고 **다시 표시**할 수 있습니다. 숨김 설정은 앱을 다시 실행해도 유지됩니다. CLI의 인벤토리 조회는 설치 및 등록 상태를 그대로 출력합니다.

관리자 권한으로 연 터미널에서 실행합니다. GUI를 열면 Windows가 관리자 권한을 요청합니다.

```powershell
fw3sysinfo --help
fw3sysinfo list --json
fw3sysinfo list --source service --missing --json
fw3sysinfo list --service-group ms --json
fw3sysinfo list --processes --json
fw3sysinfo inspect 'run-user:Example' --json
fw3sysinfo edit 'run-user:Example' --command '"C:\Program Files\Example\App.exe" --quiet'
fw3sysinfo edit 'startup-user:Example.lnk' --target 'C:\Program Files\Example\App.exe'
fw3sysinfo edit 'task:\Example' --target 'C:\Program Files\Example\App.exe'
fw3sysinfo edit 'task:\Example' --enabled off
fw3sysinfo edit 'service:Example' --start delayed
fw3sysinfo stop 'run-user:Example'
fw3sysinfo history --stopped --json
fw3sysinfo delete 'run-user:Example' --yes
fw3sysinfo delete --backup 'u-01234567-89AB-CDEF-0123-456789ABCDEF' --yes
fw3sysinfo history --deleted --json
fw3sysinfo history --details --json
fw3sysinfo history --json
fw3sysinfo hide 'run-user:Example'
fw3sysinfo hidden --json
fw3sysinfo unhide 'run-user:Example'
fw3sysinfo restore 'u-01234567-89AB-CDEF-0123-456789ABCDEF'
fw3sysinfo migrate-backups
```

`list`에서 반환된 ID를 그대로 전달합니다. `--json`이 없는 조회의 기본 출력은 탭 구분 텍스트입니다. 명령이 변경을 적용하면 백업 ID를 표준 출력에 기록합니다. 오류와 경고는 표준 오류에 기록합니다. 종료 코드는 성공 `0`, 작업 실패 `1`, 잘못된 인수 `2`, 일부 조회 실패 `3`, 변경 충돌 `4`, 권한 부족 `5`입니다.

이전 버전의 표준 권한 세션에서 만든 예약 작업 백업은 조회할 수 있습니다. 해당 예약 작업을 변경하려면 Windows 작업 스케줄러를 사용합니다.

사용자 백업은 내 문서의 `FW3 Data\FW3 SystemInfo\Backups`, 관리자 전용 시스템 백업은 같은 앱 폴더의 `SystemBackups`에 저장됩니다. `SystemBackups`에만 Administrators와 SYSTEM 쓰기 권한을 적용합니다. 압축 파일에서 복구할 때는 관리자 터미널에서 `fw3sysinfo migrate-backups`로 폴더를 만든 후 그 안에 백업 파일을 복사합니다. 이 명령은 이전 버전의 Program Files 백업도 새 위치에 옮기고 기존 폴더를 정리합니다.

시작프로그램 폴더 항목을 정지하거나 삭제하면 원본을 백업 폴더로 이동합니다. 스캔만 실행하면 백업이 만들어지지 않습니다. 복원 전에 현재 등록을 확인하며, 다른 변경이 감지되면 충돌을 반환합니다. 앱을 제거한 뒤에도 복구에 쓸 백업이 남습니다.

## 빌드

Visual Studio 2022 Build Tools, Windows SDK, CMake, WiX를 사용합니다.

```powershell
cmake -S 'FW3 SystemInfo' -B 'FW3 SystemInfo/build' -A x64
cmake --build 'FW3 SystemInfo/build' --config Release --target FW3SystemInfoMsi
```

설치본과 설치 파일의 합계를 각각 검사한 뒤 프로젝트 루트의 `FW3SystemInfo-Setup.msi`를 교체합니다.


## MSI 업데이트

설치해서 사용할 새 MSI를 빌드할 때는 [공통 MSI 업데이트 규칙](../AGENTS.md#배포)을 따릅니다. installer.wxs, CMakeLists.txt, systeminfo.rc와 CLI의 버전 표기를 맞춥니다.

## WiFi Map

보기 메뉴에서 WiFi Map을 열고 새로 고침(F5)을 누르면 Windows 무선 어댑터를 통해 주변 AP를 검색합니다. Windows에서 위치 액세스를 허용해야 할 수 있습니다. 화면을 다시 열면 내 문서의 `FW3 Data\FW3 SystemInfo\WiFiMap.bin`에서 마지막 검색 결과를 읽습니다. SSID와 BSSID가 로컬에 저장됩니다.

- 그래프의 가로축은 채널, 높이는 신호 강도(dBm), 밑변은 명목 채널 폭입니다. 행을 선택하면 해당 AP는 굵은 선, 같은 대역에서 주파수 범위가 겹치는 AP는 강조색으로 표시됩니다.
- 겹침 수는 다른 BSSID의 주파수 범위와 비교한 값입니다. 실제 트래픽, 잡음 또는 간섭량은 측정하지 않습니다. 폭을 모르면 20 MHz로 가정하며 비연속 채널 및 일부 채널만 비워 둔 구성은 정확히 표현하지 못합니다.
- 제조사는 BSSID 등록 기관 기준이며 실제 공유기 브랜드와 다를 수 있습니다. 보안 방식은 AP가 알린 정보로 분류합니다. 연결 표시와 신호 품질은 검색 시점 기준입니다.
- `fw3sysinfo wifi scan`은 새로 검색하고 저장합니다. `fw3sysinfo wifi results`는 저장된 결과를 TSV로 읽습니다. width_mhz가 0이면 폭을 확인하지 못한 경우입니다.
- 겹침 열은 상대 AP를 최대 두 개까지 요약합니다. 행을 선택하면 상대별 공유 구간과 선택한 AP 폭 기준 비율을 표시합니다. `fw3sysinfo wifi overlaps`는 저장된 겹침 쌍을 한 번씩 TSV로 출력합니다. estimated가 1이면 폭을 추정한 결과입니다.
- 폭 열에 중심 주파수와 명목 점유 구간을 함께 표시합니다. 연결된 AP의 상세 정보와 CLI details에는 검색 시 해당 어댑터의 기본 게이트웨이 IPv4가 표시됩니다. AP 관리 IP와 다를 수 있으며 이전 기록은 새로 고침 후 주소가 반영됩니다.
- 사용 채널 열은 20 MHz 단위 채널을 낮은 주파수부터 표시합니다. 굵은 대괄호 안 숫자는 묶음의 중심 채널이고, 단일 채널은 번호 자체를 굵게 표시합니다. 다른 AP와 일부라도 겹치는 20 MHz 채널은 빨간색으로 표시하며 고대비 모드에서는 밑줄을 사용합니다. 기본 채널과 점유 주파수는 행 선택 시 상세 정보에 표시됩니다.

## 프로그램 잔여물 정리

**시스템 정리 → 프로그램 잔여물 정리**에서 이전에 SystemInfo로 제거하지 않은 제품도 검색할 수 있습니다. 빈 이름은 Software 바로 아래의 사라진 설치 경로와 실행 파일 이름을 쓰는 WebView 데이터 폴더를 출발점으로 삼습니다. 이름을 입력하면 사용자 AppData, ProgramData, 시스템 프로필, 설치 폴더, Software 키와 시작 항목·서비스·예약 작업 참조를 대조합니다. 이름이 같은 다른 제품도 있으므로 원래 위치와 판단 근거를 확인하세요. 읽기 제한은 상세 정보에서 확인합니다.

- 정리 전에는 선택이 비어 있습니다. 설치·실행 흔적, 부분 일치, 설치 폴더, 하위 키가 있는 등록, 실행 파일이나 연결 지점을 포함한 폴더 등은 확인 전용입니다. 폴더당 5만 항목, 하위 깊이 60을 넘으면 정리하지 않습니다. 사용자 데이터 폴더는 정확한 이름만으로도 후보가 될 수 있습니다. 검사 결과가 앱 제거를 보증하지는 않습니다.
- 선택 격리는 다시 검색하여 ID를 확인합니다. 폴더는 내 문서의 FW3 Data\FW3 SystemInfo\SystemBackups로 같은 볼륨에서만 이동합니다. 레지스트리 단일 키는 같은 Software 아래 FW3.Isolated.{GUID}로 이름을 바꿉니다. 원래 경로 기록은 관리자 백업 폴더에 저장합니다. 격리 기록에서 복원하거나 영구 삭제할 수 있습니다. 복원은 기존 항목을 덮어쓰지 않습니다. 영구 삭제는 취소할 수 없고 잠긴 파일 등으로 일부만 처리될 수 있습니다.
- CLI에서 --help 및 leftovers scan은 일반 권한으로도 실행됩니다. 읽지 못한 위치가 있으면 결과와 함께 표준 오류 및 종료 코드 3을 반환합니다. 변경 및 기록 조회는 관리자 터미널이 필요합니다. 격리 후 출력되는 복원 ID는 검색 ID와 다릅니다. 여러 항목은 순서대로 처리되며 도중 실패하면 history로 확인합니다.

~~~text
fw3sysinfo leftovers scan [NAME] [--json]
fw3sysinfo leftovers isolate [NAME] --id ID [--id ID ...] --yes
fw3sysinfo leftovers history [--json]
fw3sysinfo leftovers restore BACKUP_ID --yes
fw3sysinfo leftovers purge BACKUP_ID --yes
~~~

시스템 프로필의 AppData에서는 설치 키가 없어도 게시자 이름에 제품명이 포함된 폴더 아래의 빈 버전 폴더를 찾습니다. 제품 폴더에 빈 버전 폴더만 있으면 제품 단위로, 게시자 폴더에도 그 제품만 있으면 게시자 단위로 격리할 수 있습니다. 다른 데이터가 섞여 있으면 빈 버전 폴더만 후보에 올립니다. 이 위치의 확인에는 관리자 권한이 필요합니다.
