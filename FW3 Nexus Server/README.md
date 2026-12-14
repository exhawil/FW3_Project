# FW3 Nexus Server

Android에서 실행 중인 Nexus Launcher Server를 Windows에서 관리하는 C++20 앱입니다. Win32와 정적 링크된 FW3 UI Core로 실행합니다.

- 서비스 시작, 중지, 재시작, HTTPS 상태와 로그
- Android와 서버 프로세스의 CPU, RAM, 저장 장치, GPU, 가동 시간 등 시스템 상태
- 계정, 활성 세션, 인증 감사 기록과 문서 발행 기기 관리
- Continuity·STUN·TURN 연결, 번역 설정, HTTPS 수신 범위 및 포트
- 로컬 백업 생성·검증 및 별도 경로 복원
- 최초 관리자 생성, 서버에 마운트된 공유 폴더의 백업·복원, HTTPS 백업 예약·즉시 실행 및 복원
- Android 코드 릴리스 전송·검증, 적용 및 이전 코드 복원

저장된 서비스 설정 조회에는 비밀값이 표시되지 않습니다. 같은 HTTPS 주소의 Continuity 설정이나 기존 TURN 설정을 수정할 때 비밀 입력란을 비워두면 현재 값을 유지합니다.

접속·서비스 설정 화면은 저장된 주소와 옵션을 먼저 불러옵니다. 서버 번역 탭에서는 OpenAI 또는 DeepSeek를 선택하고 공급자별 API 키를 등록하거나 삭제할 수 있습니다. 번역 서비스의 상태를 확인하고 시작하거나 중지할 수 있습니다.

PC는 Windows OpenSSH Client를 사용합니다. ADB USB 연결을 쓰는 경우 PC의 로컬 포트를 폰의 SSH 포트에 포워딩합니다. SSH 개인 키와 미리 검증한 `known_hosts` 파일을 지정합니다. 관리자 비밀번호는 설정 파일에 저장되지 않습니다. 관리자 비밀번호 입력란이 비어 있으면 이 접속 정보에 해당하는 Windows 자격 증명을 사용합니다.

고정된 SSH 키 이름을 쓰려면 검증한 호스트 공개키를 `known_hosts`에 `nexus-poco ssh-ed25519 <공개키>` 형식으로 등록하고, 같은 이름을 **SSH 키 이름**에 입력합니다. IP가 바뀌면 **SSH 주소**만 변경합니다. SSH 키 이름을 비우면 OpenSSH가 주소와 포트에 해당하는 키를 확인합니다. 두 방식 모두 엄격한 호스트 키 검증을 사용합니다.

Windows 앱과 CLI의 소스 및 빌드는 FW3 Project가 관리합니다. 시스템 상태 탭은 기존 Termux SSH를 통해 통계를 읽으며 Android 권한에 따라 일부 센서 항목의 조회가 제한됩니다.

`fw3nexusctl --help`에서 자동화 명령을 확인할 수 있습니다. 관리 명령의 표준 입력 형식은 `{"username":"admin","password":"…","value":{}}`입니다.
