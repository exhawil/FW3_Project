# FW3 Transfer 게임패드 드라이버

기반 드라이버는 Apache-2.0으로 배포되는 [DuoController](https://github.com/DuoStream/DuoController/tree/5f54fd0d5041a635100747aacb261b437c5704a2)입니다. 이 커밋을 별도 빌드 폴더에 풀고 `DuoController-session.patch`를 적용합니다.

패치는 설치 대상 장치를 새로 생성한 인스턴스로 제한합니다. 장치마다 보관한 게임 세션 ID를 드라이버가 시작할 때 다시 적용합니다. 세션 지정에 실패하면 장치는 시작되지 않습니다. 공유 객체는 Windows 서비스와 관리자만 열 수 있습니다. FW3의 패드 보조 프로세스는 패치가 내보내는 버전을 확인한 뒤 드라이버를 사용합니다.

WDK로 UMDF 2.33을 대상으로 x64 DLL과 INF를 빌드합니다. 드라이버가 바뀌면 DLL과 INF의 드라이버 버전을 함께 올려 Windows가 이전 패키지를 재사용하지 않도록 합니다. DLL에 서명한 뒤 서명된 DLL과 INF로 카탈로그를 생성하고 같은 게시자 인증서로 서명합니다. DLL, INF, CAT 및 원본 Apache-2.0 라이선스(`LICENSE.txt`)가 있는 폴더를 `FW3_GAMEPAD_DIR`로 지정합니다. FW3 MSI 빌드는 서명과 카탈로그를 검증하고 파일 크기를 설치 제한에 포함합니다.
