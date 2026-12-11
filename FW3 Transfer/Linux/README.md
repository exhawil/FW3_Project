# FW3 Transfer Linux 원격 호스트

Linux의 현재 Wayland 모니터를 Windows용 FW3 Transfer로 보고 마우스와 키보드로 조작할 수 있습니다. Linux에서 실행하는 프로그램은 C++ CLI입니다. 데스크톱 포털이 화면 공유와 원격 제어 승인을 받습니다.

## 빌드

Ubuntu에서 필요한 빌드 도구와 개발 라이브러리를 설치합니다. FFmpeg 8 이상의 `libswscale`이 필요합니다. H.264는 사용할 수 있는 VA-API 인코더를 우선 사용합니다. VA-API를 초기화할 수 없으면 `libx264`를 사용합니다.

```sh
sudo apt install build-essential cmake pkg-config libssl-dev libglib2.0-dev \
  libpipewire-0.3-dev libspa-0.2-dev libavcodec-dev libavutil-dev libswscale-dev libva-dev
cmake -S "FW3 Transfer/Linux" -B build/fw3-transfer-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build/fw3-transfer-linux --parallel
cmake --install build/fw3-transfer-linux
```

## 연결

1. Windows에서 `fw3lan remote-id`를 실행해 접속을 허용할 뷰어 키를 확인합니다.
2. Linux에서 `./build/fw3-transfer-linux/fw3lan remote-id`를 실행해 Windows에 입력할 호스트 키를 확인합니다.
3. Linux의 잠금이 해제된 Wayland 세션에서 다음 명령을 실행합니다. 화면 공유 창에서 모니터를 선택하고 원격 제어를 허용합니다.

   ```sh
   ./build/fw3-transfer-linux/fw3lan remote-host <viewer-key> --bind <Linux-IPv4>
   ```

   SSH를 사용한다면 로컬 데스크톱과 같은 사용자로 접속합니다. 세션 버스 환경이 빠져 있으면 실행 전에 아래 변수를 설정합니다.

   ```sh
   export XDG_RUNTIME_DIR="/run/user/$(id -u)"
   export DBUS_SESSION_BUS_ADDRESS="unix:path=$XDG_RUNTIME_DIR/bus"
   ```

4. 호스트에 `Listening on` 메시지가 표시되면 Windows에서 접속합니다.

   ```powershell
   fw3lan remote-connect <Linux-IPv4> <host-key>
   fw3lan remote-probe <Linux-IPv4> <host-key> --details
   ```

호스트는 TCP 47640에서 지정된 뷰어를 인증합니다. Windows와 Android를 모두 허용하려면 명령에 각 기기의 키를 공백으로 구분해 넣습니다. 한 번에 한 기기에서 원격 화면을 제어할 수 있습니다. LAN의 기기 목록은 UDP 47639에서 갱신합니다. `--bind`를 생략하면 루프백 주소에서만 수신합니다.

## 로그인할 때 자동 실행

설치하면 `fw3-transfer-host.service` 사용자 서비스가 함께 제공됩니다. 사용자 권한으로 설치할 때는 빌드 설정에 `-DCMAKE_INSTALL_PREFIX="$HOME/.local"`을 추가합니다.

1. `~/.config/fw3-transfer/remote-host.conf`에 다음 설정을 저장합니다. 뷰어를 한 대만 허용할 때는 키를 하나만 적습니다.

   ```ini
   FW3_BIND_ADDRESS=192.168.1.153
   FW3_DEVICE_NAME="Linux PC"
   FW3_VIEWER_KEYS="<Windows-viewer-key> <Android-viewer-key>"
   ```

2. Linux에서 서비스를 활성화합니다.

   ```sh
   systemctl --user enable --now fw3-transfer-host.service
   journalctl --user -u fw3-transfer-host.service
   ```

재부팅 후 GNOME 사용자 세션이 시작될 때 서비스가 실행됩니다. 처음에는 화면 공유와 원격 제어를 승인해야 합니다. GNOME이 지속 권한을 부여하면 그 권한을 다음 실행에서 복원합니다. 지속 권한이 제공되지 않거나 철회된 경우 GNOME이 다시 승인을 요청할 수 있습니다. 잠금 상태에서는 호스트가 잠금 해제를 기다립니다.

화면 공유를 중지하고 자동 실행도 끄려면 다음 명령을 사용합니다.

```sh
systemctl --user disable --now fw3-transfer-host.service
```

사용자 서비스는 기기 검색, IPv4, 현재 화면의 H.264 4:2:0 영상, 마우스와 키보드, PipeWire의 기본 출력 소리를 지원합니다. 원격 로그인 연결은 GNOME 사용자 세션에 들어간 후 뷰어에서 소리를 켜면 기본 출력 소리를 보냅니다.

리눅스 방화벽을 사용하는 경우 사설망의 원격 뷰어에서 현재 화면 UDP 47640 및 원격 로그인 UDP 47648에 접근하도록 허용하면 영상 전용 경로를 사용할 수 있습니다. 입력과 세션 인증은 같은 서비스 번호의 TCP에서 처리합니다.

## 로그인 화면에서 원격으로 접속

Ubuntu GNOME/GDM 50 환경에서는 시스템 서비스가 로컬 로그인 전부터 FW3 접속을 받습니다. 인증된 뷰어에 독립된 GDM 로그인 화면을 제공합니다. TCP 포트는 47648입니다. 기기 검색은 UDP 47639를 먼저 연 서비스에서 응답합니다. 두 서비스를 함께 실행하면 다른 서비스도 해당 TCP 포트와 키로 직접 연결할 수 있습니다.

1. `sudo cmake --install build/fw3-transfer-linux`로 실행 파일과 시스템 유닛을 설치합니다. 설치 경로와 그 상위 디렉터리는 root가 소유해야 합니다.
2. `/etc/fw3-transfer/remote-login.conf`를 root 소유, 권한 0600으로 만들고 접속 설정과 기기 이름을 적습니다. `FW3_DEVICE_NAME`을 생략하면 시스템 호스트 이름을 사용합니다.

   ```ini
   FW3_BIND_ADDRESS=192.168.1.153
   FW3_VIEWER_KEYS="<Windows-viewer-key> <Android-viewer-key>"
   FW3_DEVICE_NAME="NL LinuxServer"
   FW3_SSH_ENROLL_USERS="<Linux-account>"
   ```

3. 서비스 유닛을 설치한 디렉터리가 systemd의 검색 경로에 포함되는지 확인한 뒤 서비스를 켭니다.

   ```sh
   sudo systemctl daemon-reload
   sudo systemctl enable --now fw3-transfer-login.service
   sudo env XDG_DATA_HOME=/var/lib/fw3-login /usr/local/bin/fw3lan remote-id
   ```

4. Windows 또는 Android 기기 목록에서 Linux 서버의 **원격 로그인**을 엽니다. 최초 등록 때 SSH 계정과 비밀번호를 입력하세요. 처음 보는 SSH 서버의 지문은 Linux 콘솔이나 관리자를 통해 확인합니다. Windows는 기본 OpenSSH 클라이언트를 사용합니다. FW3는 SSH에서 읽은 공개 지문을 기기 광고와 비교하고, 일치한 서버만 **인증됨**으로 저장합니다.
5. `FW3_SSH_ENROLL_USERS`에 지정된 계정으로 SSH 인증에 성공하면 같은 과정에서 접속 기기의 키를 Linux에 저장합니다. 이 설정에 없는 계정은 기기를 추가할 수 없습니다. `FW3_VIEWER_KEYS`에는 관리자가 직접 허용하는 기기 키를 지정합니다. 이후 접속에서는 광고에서 받은 주소와 저장된 지문을 사용하고, Ubuntu 계정 로그인은 GDM 화면에서 진행합니다.

Android에서는 로그인 화면 상단의 **키보드**를 눌러 휴대전화의 키보드를 엽니다. **입력 및 Enter**는 입력을 GNOME에 보내고 Enter를 누릅니다.
