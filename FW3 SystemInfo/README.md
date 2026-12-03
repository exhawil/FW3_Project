# FW3 SystemInfo

Windows 부팅과 로그온 시 자동으로 실행되도록 등록된 항목을 확인하는 FW3 앱입니다. **Run** 화면은 사용자, 컴퓨터, 32비트 섹션으로 나뉘며 각 섹션에 RunOnce가 포함됩니다. **서비스** 화면은 Windows 리소스 보호 대상 파일을 OS 서비스, 파일의 회사 정보가 Microsoft인 제품을 MS 서비스로 분류합니다. 확인할 수 없는 항목은 기타 서비스에 표시합니다. 열 제목을 클릭하면 섹션 안에서 정렬 방향이 바뀝니다.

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

판정 보류에는 상대 경로, 다른 사용자로 실행될 때 달라지는 환경 변수, 확인할 수 없는 네트워크 경로, COM 동작 등이 포함됩니다. 실행기나 인터프리터가 실행하는 스크립트와 인수의 파일은 별도로 검사하지 않습니다. MSI 관리 바로가기는 대상이 자동 복구될 수 있어 판정을 보류합니다. 프로세스 PID는 서비스의 SCM 보고값이나 현재 실행 파일 경로 일치로 표시합니다. 경로 일치만으로 해당 시작 등록이 프로세스를 실행했는지 확인할 수 없습니다.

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

