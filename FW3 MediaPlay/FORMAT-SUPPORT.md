# FW3 MediaPlay 형식 및 재생 호환성

## 0.9.18 Windows 앱 간 GPU 보간

같은 NVIDIA GPU의 D3D11 장치를 사용하는 앱은 gpu_client.hpp의 fw3::media::gpu::Client를 사용한다. 세션마다 한 번 open으로 설치된 fw3media.exe를 실행하고 poll이 ready일 때만 next로 받은 렌더 타깃에 원본을 그린다. 첫 장은 그대로 표시하고 다음부터 submit(불연속 여부, 대기 한도 ms)을 호출한다. ready이면 picture(true)가 중간 프레임, picture(false)가 원본이다. busy이면 다음 poll이 ready가 될 때까지 공유 표면을 읽거나 쓰지 않는다. 기한 초과로 건너뛴 경우에는 새 원본 두 장으로 다시 시작한다. failed이면 세션을 폐기한다. 해상도 변경 시 새 세션을 만든다.

전용 CLI interpolate-d3d11-v1은 gpu_protocol.hpp 순서의 상속 핸들 9개를 받는다. BGRA8 원본 두 장과 출력 한 장, 완료·중지 이벤트, 부모 프로세스 동기화 핸들, 슬롯별 요청 이벤트 두 개와 이력 초기화 이벤트다. 소유권 키 0은 호출 앱, 1은 작업자가 쓴다. 이진 영상 스트림과 달리 프로세스 간에 픽셀을 전송하지 않는다. 중간 시점은 0.5로 고정된다. 일반 interpolate 명령은 기존 BGRA 파이프 규약을 유지한다.

## 0.9.16 다른 앱에서 프레임 보간 호출

```text
fw3media interpolate 1920 1080 2 --flow-scale auto
fw3media play "movie.mp4" --interpolation on --flow-scale 75
```

- `interpolate WIDTH HEIGHT FACTOR`는 창 없이 동작한다. NVIDIA Optical Flow와 D3D11을 지원하는 환경에서 가로 160~4096, 세로 96~4096의 짝수 크기를 받는다. 실제 가능 범위는 드라이버와 GPU에 따라 달라진다.
- 표준 입력과 표준 출력은 헤더 없는 불투명 BGRA8 이진 스트림이다. 왼쪽 위부터 한 줄에 가로 × 4바이트, 행 패딩 없이 보낸다. 프레임 크기는 실행 중 고정한다. 파이프 양쪽을 동시에 읽고 쓰고 마지막 입력 뒤 쓰기 핸들을 닫는다. 출력에는 중간 결과가 먼저 도착할 수 있으므로 종료 코드가 0일 때만 전체 결과를 확정한다.
- 배수 K는 2, 3, 4 중 하나다. 첫 원본 한 장을 출력하고 이후 매 원본마다 K−1장의 중간 영상과 해당 원본을 출력한다. N장 입력 시 (N−1)×K+1장이다. 원본은 그대로 통과한다. 장면 전환에서는 중간 영상이 가까운 원본과 같을 수 있다. 영상이 끊기거나 탐색하면 새 프로세스로 시작한다.
- 등간격 입력 기준으로 호출 앱에서 출력 간격을 입력의 1/K로 지정하고 마지막 프레임의 표시 시간과 오디오 동기화를 관리한다. 압축 영상 디코딩과 인코딩은 호출 앱이 맡는다. 프로세스 간 전송에는 CPU 메모리 복사가 필요하다.
- 오류는 표준 오류에 쓴다. 종료 코드 1은 메모리 등 내부 오류, 2는 인수 또는 리디렉션 오류, 3은 빈 입력·불완전한 프레임·읽기 실패, 4는 출력 실패, 5는 GPU 초기화 또는 처리 실패다.
- 두 명령에서 선택 옵션 `--flow-scale auto|50|75|100`은 움직임 분석 해상도를 지정한다. 출력 크기는 유지한다. `play`는 별도 창에서 재생하며 `--interpolation on|off`와 분석 배율 지정은 해당 실행에만 적용한다. 재생 창에서 보간이 불가능하면 원본을 재생할 수 있다. `play`의 성공은 창 실행 성공을 뜻한다.

## 0.9.32 결과물 인코딩

- 편집 화면에서 Ctrl+E를 누르면 활성 트랙 전체를 내보낸다. 트랙 오른쪽의 내보내기 버튼으로 한 트랙만 저장할 수도 있다. 영상은 설정 후 저장 위치 선택 창에서 MP4 또는 MKV를 고른다. 인코딩 중 Esc로 취소할 수 있다.
- H.264, HEVC, AV1에서 NVIDIA NVENC, Intel Quick Sync, CPU를 선택한다. 자동 선택은 요청한 크기와 코덱으로 NVIDIA와 Intel을 차례로 시험하고 두 장치를 모두 쓸 수 없으면 CPU를 사용한다. 실제 파일의 디코딩과 저장이 실패하는 경우에는 오류가 표시된다.
- 원본 크기 또는 짧은 변 기준 480, 720, 1080, 1440, 2160을 선택할 수 있다. 원본 비율을 유지하고 짝수 픽셀로 맞춘다. 프레임률을 바꾸면 출력 시점에 맞춰 프레임을 선택한다. 모션 보간은 적용하지 않는다. 오디오는 AAC 128~320kbps다.
- 최대 속도는 빠른 인코더 프리셋을 쓰며, 단일 원본을 그대로 재인코딩할 때 GPU 디코딩을 먼저 시도한다. 합성 출력에서는 같은 GPU의 D3D11 디코더 표면을 Direct2D로 합성하고 NV12로 변환해 NVENC 또는 Intel Quick Sync에 직접 전달한다. 완료 메시지의 Zero Copy는 앱이 원본 및 합성 영상 프레임을 시스템 메모리로 전송하지 않았음을 뜻한다. 압축된 영상과 오디오, 컨테이너 처리는 별도이며 오디오가 있으면 중간 영상 파일에 소리를 합친다.
- 역재생, 회전 메타데이터, 인터레이스 또는 GPU 디코더 미지원 소스는 일반 모드에서 해당 소스에 한해 FFmpeg 디코딩을 사용한다. 드라이버가 직접 인코딩을 지원하지 않으면 기존 메모리 전송 경로를 사용한다. 직접 인코딩은 SDR BT.709, 프레임 순서 변경 없이 동작한다.
- CLI에서 `--zero-copy`를 추가하면 GPU 전용 영상 경로를 강제한다. 인코더 생략 시 NVENC, Quick Sync 순서로 시도한다. CPU 및 원본 복사 옵션과 함께 사용할 수 없다. GPU 경로 실패 시 오류로 종료한다. 예시 `fw3media mix project.fw3mix output.mp4 --zero-copy --encoder=nvenc --codec=hevc --fast`.
- 빌드 전용 헤더는 nv-codec-headers n13.0.19.0과 Intel libvpl v2.15.0을 사용한다. 실행 시 시스템의 nvEncodeAPI64.dll 또는 libvpl.dll을 불러온다.
- 영상 복사는 원본 영상 하나를 처음부터 끝까지 그대로 사용하고 전체 작업이 그 영상보다 길지 않을 때만 제공한다. 영상 스트림은 재압축하지 않고 편집한 소리는 AAC로 저장한다. 대상 컨테이너에서 지원하는 영상 코덱이어야 한다.
- CLI 예시 `fw3media mix project.fw3mix output.mp4 --encoder=qsv --codec=av1 --size=1080 --fps=30 --fast`. 인코더는 auto, nvenc, qsv, cpu 중 선택한다. 기존 옵션 없는 MP4 명령은 CPU H.264를 사용한다. 원본 영상 복사는 `--copy-video`를 지정한다.

## 0.9.29 레이어 편집

- 새 트랙은 맨 위에 생긴다. 빈 트랙 오른쪽 T 또는 … → 텍스트 추가로 원본 영상 없이 글자나 도형을 만든다. 선택 구간이 없으면 현재 위치부터 5초간 표시한다. 양끝 손잡이로 길이를 바꿀 수 있다.
- 위쪽 트랙이 앞에 보인다. … → 트랙 관리에서 트랙을 위아래로 옮길 수 있다. 오디오 전용 트랙은 아래에 모인다. 왼쪽 화살표로 접거나 펼쳐도 재생과 내보내기는 유지된다.
- 미리보기와 전체화면에서 텍스트와 도형을 클릭하면 편집을 위해 재생이 멈춘다. 안쪽을 끌어 이동하고 모서리를 끌어 중심 기준으로 확대하거나 축소한다. 텍스트 크기는 글자 비율을 유지한다. Esc는 드래그를 취소한다. 한 번의 드래그는 실행 취소 한 단계다.
- 작업 형식 6부터 텍스트 레이어와 접힘 상태를 저장한다. 활성 원본 영상이 없을 때 텍스트 레이어를 MP4로 내보내면 검정 배경의 1920×1080, 30fps 영상이 된다.

## 0.9.27 영상 합성 및 효과

- F7로 편집을 열고 영상 클립을 선택한다. 반짝이 아이콘 또는 트랙의 … → 영상 합성 및 효과에서 숫자와 글자를 입력하면 미리보기가 갱신된다. 적용은 실행 취소 한 단계로 기록된다. 취소하면 기존 설정으로 돌아간다. 원본 구간과 배속은 … → 재생 및 효과에서 조절한다.
- 불투명도는 0~100%, 크기는 1~400%, 가로와 세로 이동은 화면 크기의 −100~100%, 회전은 −180~180도다. 밝기, 대비, 채도와 함께 흑백, 세피아, 따뜻하게, 차갑게, 반전, 흐리게, 선명하게, 좌우 반전 중 하나를 적용할 수 있다.
- 한 클립에 텍스트 한 줄과 도형 하나를 표시한다. 도형은 사각형, 둥근 상자, 타원, 테두리를 지원한다. 좌표는 왼쪽 위가 0%, 중앙이 50%다. 영상 배치와 전환은 텍스트와 도형까지 함께 움직인다. 특정 구간에만 표시하려면 먼저 클립을 분할한다.
- 트랙 번호가 작을수록 앞에 표시된다. 아래 트랙과 겹치는 구간에서 위 클립의 시작 또는 종료 전환을 페이드로 설정하면 두 영상이 교차한다. 겹치는 영상이 없으면 검정 배경이 보인다. 이동 세 방향과 확대·축소, 닦아내기도 지원한다. 전환 시간은 밀리초 단위이고 클립 길이에 맞춰 제한된다.
- 합성 미리보기는 최대 1280×720, 초당 30회다. MP4는 첫 활성 영상의 크기(짝수 정렬)와 프레임률을 사용한다. GPU 합성에는 Direct2D, 글자에는 DirectWrite, 표시에는 DirectComposition을 사용한다. 디코더 및 H.264 인코더와의 데이터 이동에는 시스템 메모리를 사용한다. 합성할 때 오디오가 있으면 임시 영상 파일을 먼저 만들고 오디오를 합친다.
- 작업 파일 형식 5에 합성 설정을 저장한다. 형식 1~4도 열 수 있다. 구버전 앱으로 돌아갈 계획이면 기존 파일을 별도로 보관한다.

## 0.9.26 멀티트랙 편집

- 선택한 클립 양끝의 손잡이로 원본 범위 안에서 길이를 줄이거나 복원한다. 이동 및 다듬기 중에는 재생 커서, 포인트와 주변 클립 경계에 자동으로 맞춘다. Alt를 누르면 자동 맞춤을 잠시 끄고 Esc를 누르면 드래그를 취소한다.
- 트랙의 … 메뉴에서 재생 위치나 선택 구간으로 다듬기, 역방향, 오디오 페이드, 트랙 간격 정리를 선택한다. 빈 간격을 우클릭하면 그 간격만 닫을 수 있다.
- Ctrl+K는 선택한 클립을, Ctrl+Shift+K는 비활성 트랙을 포함해 현재 위치에 걸친 모든 클립을 분할한다. Ctrl+D로 복제하고 Shift+Del로 삭제하면서 해당 트랙의 간격을 닫는다.
- 영상 미리보기 아래에서 볼륨과 배속을 바꾼다. [ 또는 ] 키로 이전 또는 다음 프레임으로 이동한다. 트랙 오른쪽 내보내기 버튼에서 개별 트랙 또는 전체 작업을 선택한다.

- 클립 속성 및 효과 오른쪽의 작업 열기와 저장 버튼으로 `.fw3mix` 파일을 선택한다. 단일 파형과 스펙트로그램은 클립 속성 및 효과 옆에 있으며 영상 트랙이 있으면 비활성화된다. 영상 미리보기 영역이 없는 경우 트랙 아래 왼쪽에 작업 버튼이 표시된다. 작업 파일은 원본 경로와 편집 정보를 저장하므로 원본도 보관해야 한다.

- 설정 또는 화면 우클릭 메뉴의 ‘편집하기’와 F7은 영상과 음악 모두 멀티트랙으로 연다. 같은 작업에서는 다른 트랙을 클릭하거나 Ctrl로 임시 구간을 선택해도 시작·종료 포인트가 유지된다. 트랙 우클릭 메뉴의 ‘포인트 해제’로 지운다.
- 설정 → 음향 효과에서 ReplayGain과 이퀄라이저를 조절한다. 음악 폴더와 녹음은 설정 → 음악 및 녹음에 있다.

- 상단 손잡이를 드래그하면 트랙 영역 전체 높이가 바뀐다. 트랙 사이 경계로 개별 높이를 조절한다.
- 왼쪽 눈 아이콘으로 트랙을 끄면 미리보기와 전체 내보내기에서 제외된다. 오른쪽에서 해당 트랙만 따로 내보낼 수 있다.
- 시작 포인트가 있으면 스페이스로 해당 위치부터 재생한다. 종료 포인트도 지정하면 구간을 반복한다. 종료 포인트만 있으면 처음부터 반복한다.
- 프레임 단위로 확대하면 원본 시간 정보를 읽어 경계선을 표시한다. 선 가까이를 클릭하면 해당 프레임 시작점에 맞춘다.

- 정지 중 타임라인을 클릭하면 그 위치의 프레임을 표시하고 믹스의 소리를 약 0.2초간 들려준다. 재생 중에는 클릭한 위치부터 이어진다. 클립을 가로로 드래그하면 위치를 옮기며 Ctrl을 누르고 드래그하면 선택 구간의 색상이 반전된다.
- 트랙 추가는 빈 트랙을 만든다. 클립 추가나 Ctrl+V로 채울 수 있다. 마지막 클립을 지워도 빈 트랙은 남는다.
- 영상과 소리가 있는 파일은 영상과 선택한 오디오를 같은 시각에 별도 트랙으로 배치한다. 한쪽을 옮기거나 잘라도 다른 쪽은 유지된다. 작업은 최대 8트랙이며, 이전 작업은 공간이 허용될 때 분리한다. 저장 형식 4부터 트랙 활성 상태도 보존한다.
- 트랙 오른쪽의 내보내기 버튼으로 한 트랙 전체를 내보낸다. 다른 트랙의 음소거·솔로 상태에 영향을 받지 않으며, 선택한 트랙이 음소거 상태여도 소리를 저장한다. 타임라인 시작부터의 공백과 클립 사이 간격, 편집 효과가 유지된다. 분리한 영상 트랙은 오디오 없는 MP4, 오디오 트랙은 FLAC·WAV·MP3·M4A로 저장할 수 있다. 영상과 소리를 함께 저장하려면 영상 트랙 오른쪽의 영상 내보내기를 사용한다.

## 0.9.9 영상 화질 개선

영상 재생 중 설정이나 우클릭 메뉴에서 **화질 개선**을 연다. 초기값은 모두 끄기다. J로 같은 장면의 원본과 처리 결과를 전환하고 Tab에서 적용 상태를 확인한다. 선택은 다음 실행에도 유지되며 원본 비교는 임시로만 적용된다.

- 실사는 EWA LanczosSharp와 Spline36 색차 확대를 사용한다. 양쪽 축 모두 1.05배를 넘게 확대하면 선명도를 방향별로 조절한다. 평탄한 영역과 대비가 강한 경계에서는 보정 강도를 줄인다.
- Anime4K는 밝은 윤곽을 제한하고 CNN Soft M으로 복원한다. 가로와 세로가 모두 1.2배를 넘을 때 CNN x2 M 확대도 실행한다.
- CuNNy Fast Soft는 두 축 모두 1.3배를 넘을 때 밝기 채널을 2배 확대한다. 두 CNN 모드의 최종 크기 조정에는 EWA Lanczos를 사용한다.
- AMD FSR 1.1은 영상의 경계 방향에 맞춰 최대 2배까지 확대하고 주변 대비에 따라 선명도를 조절한다. YCbCr 영상은 밝기 채널을, RGB 영상은 RGB를 처리한다. 추가 확대는 플레이어가 맡는다.
- **화질 개선 → 보간 · 움직임 분석 해상도**에서 자동, 50%, 75%, 100%를 선택한다. 자동은 가로·세로 비율을 유지하면서 약 207만 픽셀을 상한 목표로 삼고 각 축은 50% 아래로 내리지 않는다. 이 설정은 보간을 따로 켰을 때만 적용하며 영상 출력 크기는 유지한다.
- Tab에서 분석 해상도와 양방향 신뢰도 지원 여부를 확인할 수 있다. 구형 드라이버 등에서 신뢰도 출력이 불가능하면 왕복 검증을 유지한다.
- 노이즈·잡티 제거는 약하게, 보통, 강하게 중에서 고른다. 어두운 그라데이션에는 색상 띠 제거를 따로 켤 수 있다. 미세한 질감을 유지하려면 약하게부터 시작한다.
- HDR PQ·HLG와 앨범 표지는 기본 출력을 사용한다. 효과는 재생 전용이며 편집 결과물에 기록되지 않는다.

CLI에서 `fw3media play "movie.mp4" --quality fsr`처럼 이번 재생의 모드를 지정할 수 있다. 값은 `off`, `natural`, `anime4k`, `cunny`, `fsr` 중 하나다.

## 0.9.6 재생 정보와 NVIDIA 프레임 보간

- Tab으로 재생 정보와 통계를 함께 표시한다. F4 단축키와 별도 통계 창은 제거했다. 원본 → 보간 행에는 원본 프레임률, 변경한 배속, 최근 화면 제출 속도가 표시된다. 실제 모니터 스캔아웃 속도와 다를 수 있다.
- 영상 재생 중 하단 구간 측정과 측정 종료를 클릭하면 경과 시간, 추정 프레임 차이, 출력·디코더 누락을 확인할 수 있다. 정보 복사는 현재 표시된 정보와 나머지 페이지의 항목도 복사한다. 측정 중 위치를 이동하면 프레임 차이에 이동량이 포함될 수 있다.

- 재생 막대의 그래프 버튼이나 F7로 멀티트랙 편집 화면을 연다. 아이콘에 포인터를 올리면 명령 이름이 보인다. 눈금 왼쪽에서 빈 트랙 추가, 실행 취소, 다시 실행을 할 수 있다. 작업 버튼 줄 오른쪽의 돌아가기 또는 F7로 편집을 닫는다.
- 편집 중에는 미리보기 아래에서 볼륨과 재생 속도(0.5~2배), 재생·일시정지, 전체 화면을 조절한다. 멀티트랙에서는 `[`와 `]`로 이전·다음 프레임으로 이동한다. 미리보기 배속은 클립 속성과 내보내기 속도를 바꾸지 않는다.
- 설정의 NVIDIA 프레임 보간 항목으로 NVIDIA 프레임 보간을 전환한다. 기본은 꺼짐이며 선택은 저장된다. SDR, D3D11VA와 NVIDIA Optical Flow를 지원하는 환경에서 컨테이너 프레임률에 배속을 곱한 값이 현재 모니터 주사율보다 낮으면 보간한다. 60fps 원본은 1배속에서 60Hz 화면에 그대로 표시하고, 120Hz에서는 보간한다. 영상 프레임률이나 주사율을 확인하지 못하면 원본을 출력한다. 재생 전용이며 내보내는 파일에는 적용되지 않는다.
- Tab에 표시되는 fps는 앱의 화면 제출 속도다. GPU 시간은 움직임 계산부터 첫 합성 그리기까지의 GPU 타임스탬프 차이다. 중간 출력에는 컷 경계에서 가까운 원본으로 대체한 경우도 포함된다. 지연은 한 화면 주기보다 늦게 합성을 시작해 원본으로 대체한 횟수다.
- 시작 및 탐색 직후 원본을 표시한다. 보간을 켜 두면 파일을 열 때 출력 장치 설정을 마친 다음 재생을 시작한다. 정상 구간에는 다음 프레임을 참조하기 위해 원본 한 프레임에 해당하는 음성 지연을 적용한다. 실시간 기준 10fps 미만에서는 전환과 추가 음성 지연을 최대 100ms로 줄이고 다음 프레임까지 원본을 유지한다. 자막이 포함된 렌더링 결과를 사용하므로 자막 전환과 빠른 물체 경계에서 왜곡이 생길 수 있다.

## 0.9.3 방향키 빠른 탐색

- 일반 좌우 방향키는 mpv의 기본 키 동작과 같이 ±5초 상대 이동을 요청한다. 실제 위치는 키프레임에 따라 달라진다. 자동 반복을 멈출 때 별도 정밀 탐색을 실행하지 않는다.
- 앞으로 이동해도 현재 위치보다 진행되지 않으면 정밀 탐색으로 한 번 보정한다. Shift+방향키와 툴바의 5초 이동은 항상 정밀 탐색을 사용한다. 멀티트랙 편집은 기존 타임라인 기준을 유지한다.

## 0.9.2 탐색 및 재생 정보 (이전 버전)

- 방향키 한 번은 현재 위치 기준 5초를 정확히 탐색한다. 자동 반복 중에는 키프레임을 미리 보여주고 키를 놓으면 마지막 목표 시각에 맞춘다. 긴 키프레임 구간에서는 정확한 위치까지 디코딩하는 데 시간이 들 수 있다.
- Tab으로 재생 정보를 켜고 끈다. 누락 프레임은 영상 출력 단계와 디코더 단계의 누적값을 구분한다. 두 수치는 단순 합산하지 않는다.
- 시계 지터는 앱이 최근 최대 120개 재생 시각 알림을 받은 시간 간격과 배속을 반영한 미디어 시각 간격 간 차이의 표준편차(ms)다. UI 스레드 지연도 포함되며 모니터의 실제 프레임 표시 간격과 다르다. 탐색 시 표본을 초기화한다.
- VSync 지터는 재생 엔진이 추정한 수직 동기 간격의 편차율(%)이다. [mpv 속성 설명](https://mpv.io/manual/master/#command-interface-vsync-jitter)에 따라 측정 불가 시 대시로 표시한다. 디스플레이 동기화가 활성화된 경우 지연과 시점 오류도 표시한다. 다른 모드에서는 동기화 방식과 원본 프레임당 기준 시간을 표시한다.

## 0.9.0 영상 편집

- F7을 누르면 멀티트랙이 열린다. 기존 작업이 남아 있다면 멀티트랙에서 작업 저장 옆의 ‘현재 파일로 새 믹스’을 사용한다.
- 트랙에서 휠로 가로 이동, Shift+휠로 포인터 중심 확대·축소, Ctrl+0으로 전체 보기를 한다. Ctrl과 더하기·빼기 키로도 확대·축소할 수 있다.
- Ctrl+드래그로 클립 내부의 구간을 선택한다. Ctrl+C와 Ctrl+X는 선택한 구간을 복사하거나 잘라낸다. 선택 구간이 없으면 클립 단위다. 눈금에서 삽입 시각을 클릭한 뒤 Ctrl+V로 붙여넣는다. 삽입할 때 해당 트랙의 뒤쪽 클립만 밀려나고, 잘라내면 뒤쪽 클립만 앞으로 당겨진다. Del은 빈 공간을 남긴다.
- Space를 누르면 편집한 영상과 믹스를 함께 재생한다. 다른 원본으로 전환하거나 탐색하는 동안 디코더 준비 시간이 생길 수 있다. 영상이 겹치면 위쪽 트랙이 우선하며, 같은 트랙에서는 목록에서 뒤에 있는 클립이 우선한다. 빈 구간은 검은 화면이다. 음소거와 솔로는 소리에만 적용된다.
- 기본 CLI 설정에서는 `fw3media mix project.fw3mix output.mp4`로 H.264/AAC MP4를 만든다. CLI에서 작업 파일을 생략하면 마지막으로 저장한 파일의 경로를 사용한다. 첫 영상의 해상도와 프레임 속도를 기준으로 화면 비율을 유지해 맞춘다. 자막·별도 음성 트랙은 포함하지 않는다. 길게 역재생하는 구간은 내보내기에 메모리가 많이 필요하며, 입력 경로와 편집 구간이 많아 Windows 명령 길이를 넘으면 내보낼 수 없다.

## 0.8.0 멀티트랙

- F7 → 멀티트랙에서 최대 8개 트랙, 전체 512개 클립을 편집할 수 있다. 트랙 오른쪽의 +로 끝에 파일을 추가하고 왼쪽 버튼으로 클립을 복제한다. 클립을 드래그하면 시작 시각이 이동한다. 겹친 클립은 합산하며 Shift를 누르고 클릭하면 아래 클립을 선택한다.
- 클립을 선택하고 위쪽 눈금에서 분할 위치를 클릭한 뒤 Ctrl+K를 누른다. Del은 선택 클립만 지운다. 음소거·솔로는 해당 트랙 전체에 적용된다.
- Space로 믹스를 재생한다. 클립을 우클릭해 클립 구간 및 실시간 효과를 열면 재생 중 숫자를 바꿔 들어볼 수 있다. 취소하면 편집 전 값으로 복원된다. 미리 듣기와 내보내기 모두 48 kHz 스테레오 믹서를 사용한다. 멀티트랙의 잡음 감소는 낮은 레벨의 소리를 줄이는 게이트 방식이다.
- 파형 스캔 시 문서의 FW3 Data\\FW3 MediaPlay\\Cache에 원본별 임시 PCM을 만든다. 분당 약 23 MB가 필요하며 작업 기록 등에서 더 이상 참조하지 않으면 자동 삭제한다. 복제·분할한 클립은 원본 캐시를 공유한다.
- CLI에서 `fw3media mix project.fw3mix output.flac`으로 선택한 작업을 내보낼 수 있다.

## 0.7.0 멀티트랙 (이전 버전)

1. 음원을 열고 F7을 누른다. 현재 오디오 트랙이 첫 번째 행에 들어간다. 트랙 추가로 파일을 한 번에 하나씩 총 8개까지 넣는다.
2. 파형을 좌우로 끌어 배치한다. 이름을 누르면 원본 시작·끝, 배치 시각, 음량, 좌우 균형, 속도, 음높이, 페이드, 저음·고음, 에코, 압축, 잡음 감소, 역방향을 조절한다. 각 행은 클립 하나다. 표시 파형은 효과 적용 전의 모노 피크다.
3. 트랙 왼쪽에서 음소거, 솔로, 복제, 제거를 선택하고 하단에서 실행 취소·다시 실행을 선택한다. 스페이스로 믹스를 미리 듣는다.
4. 내보내기는 켜진 트랙을 합치며 피크 리미터가 적용된다. 작업 저장 시 파일 이름과 위치를 지정한다.
5. 단일 파형에서는 시작·끝 시각 입력, Ctrl+X 잘라내기, 무음 삽입 및 구간 효과 조합을 사용할 수 있다.

## 0.6.0 음악과 오디오 편집

- Ctrl+Shift+L로 하위 폴더까지 열고 재생 목록에서 Windows가 제공하는 제목, 아티스트, 앨범, 장르를 검색한다. 음악 및 녹음 메뉴에서 최근 폴더를 다시 읽거나 다음 곡들을 섞는다. ReplayGain과 EQ는 재생에만 적용한다.
- 음원에서 F7을 누르고 단일 파형을 선택한다. 단일 파형과 스펙트로그램에서 가위 버튼이나 그래프 우클릭으로 편집 및 효과 메뉴를 연다. 클릭하면 이동하고 드래그하면 선택한다. 스펙트로그램은 모노 합산, Hann 창, FFT 1024, −110~0 dB 기준이다. 구간을 확대하면 해당 범위를 다시 분석한다.
- 편집은 현재 오디오 트랙을 별도 FLAC으로 만들어 연다. 영상은 수정하지 않는다. 실행 취소와 다시 실행은 다른 파일을 열기 전까지 가능하다. 내보내기는 선택 구간 또는 전체를 WAV, FLAC, MP3, M4A로 저장한다.
- 설정의 음악 및 녹음에서 Windows 기본 마이크나 기본 출력 소리를 녹음한다. Ctrl+Shift+R로 마이크 녹음을 시작하거나 현재 녹음을 종료한다. WAV 한 파일은 최대 약 4 GiB다.
- 문서의 `FW3 Data\FW3 MediaPlay` 아래에 편집본은 Edits, 녹음은 Recordings, 최초 분석 시 내려받는 [FFmpeg 9.1 Essentials](https://github.com/GyanD/codexffmpeg/releases/tag/9.1)는 Modules에 저장한다. 편집 파일은 앱 종료 후에도 남는다.

## 0.5.0 libmpv 재생

첫 파일을 열면 [Windows x64용 libmpv](https://github.com/shinchiro/mpv-winbuild-cmake/releases/tag/20261210)를 내려받아 문서의 `FW3 Data\FW3 MediaPlay\Modules\libmpv-2.dll`에 설치한다. 압축 파일과 DLL의 SHA-256을 확인하며 이후 실행은 로컬 DLL을 검증해 재사용한다. 수동 설치도 같은 릴리스의 `mpv-dev-x86_64-20261210-git-afd386480c.7z`에서 해당 DLL을 이 폴더로 추출하면 된다.

GUI와 CLI의 재생 명령은 libmpv로 파일을 열고 D3D11로 출력한다. `fw3media info`는 기존 JSON 호환성을 위해 Windows Media Foundation을 사용한다. 아래 0.4.x 지원표와 성능 측정은 이전 엔진의 기록이다.

## 0.4.77 로컬 재생 목록

UTF-8 `.m3u8` 파일 목록을 열거나 현재 목록을 저장할 수 있다. 상대 경로는 목록 파일의 폴더를 기준으로 해석한다. FW3에서 저장할 때는 목록 폴더 안의 파일을 상대 경로로 기록하며, 직접 연결한 외부 자막도 함께 기록한다. [mpv의 로컬 목록 형식](https://mpv.io/manual/stable/#options-playlist)

## 0.4.49 텍스트 자막 중복 처리

외부 SRT·SMI·WebVTT를 읽을 때 시작 시각, 종료 시각, 표시 내용이 모두 같은 항목은 한 번만 전달한다. 같은 시각의 서로 다른 문장과 다른 시각에 나오는 동일 문장을 별도 자막으로 유지한다.

## 0.4.48 외부 텍스트 자막 갱신

외부 SRT·SMI·WebVTT는 표시 중인 문장의 시작·종료 시각에 맞춰 갱신한다. 겹치는 SRT 문장이 시작하고 끝나는 시점, SMI의 예약 시각, 움직이는 ASS의 33ms 갱신을 확인했다.

## 0.4.46 자막 공백 처리

다음 자막의 시작 시각에 맞춰 표시 타이머를 예약한다. 약 5초의 SRT 자막 공백에서 1초 간격 확인이 사라졌고, 배속을 2배로 바꾸면 다음 표시 시각이 다시 계산됐다. 마지막 자막이 끝나면 타이머가 멈추며, 일시 정지 중 이전 자막 구간으로 이동하면 해당 자막이 다시 표시된다.

## 0.4.41 타임라인에서 챕터 이동

챕터 표시 위에 제목과 시작 시각을 보여 준다. 표시를 클릭하면 해당 챕터의 시작 시각으로 이동하고, 표시에서 드래그하면 놓은 위치로 탐색한다.

## 0.4.39 MP4·MOV 챕터

MP4와 MOV의 내장 챕터가 타임라인과 영상 우클릭·설정 메뉴에 표시된다. 메뉴에서 시각을 고르거나 `Page Up`과 `Page Down`으로 이동한다. 챕터는 재생이 시작된 뒤 작업 스레드에서 읽는다.

내장 챕터 목록이 있는 MP4와 QuickTime 챕터 트랙이 있는 MOV에서 6.750초 이동을 확인했다. MP4의 14.000초 이동과 챕터가 없는 파일로 바꿨을 때 메뉴 목록 초기화도 확인했다.

## 0.4.28 자막 끌어놓기

재생 중인 영상에 ASS·SSA·SMI·SAMI·SRT·WebVTT 파일을 놓으면 외부 자막을 교체한다. 영상과 자막을 함께 놓으면 첫 영상에 자막을 붙인다. 자막이 여러 개일 때는 영상과 파일명이 같은 자막을 선택한다.

## 0.4.22 방향키 빠른 탐색

확장자 대신 Windows Source Reader가 실제로 제공하는 영상 프레임으로 빠른 탐색 가능 여부를 판단한다. 로컬 영상의 SDR 순차주사 NV12 표면을 준비할 수 있으면 방향키로 키프레임을 바꾸고 같은 GPU 표면에서 다음 프레임을 이어서 표시한다. BT.601과 BT.709, 제한 범위와 전체 범위를 처리한다. GPU 디코더가 1080줄 화면에 1088줄 버퍼를 내는 경우 표시 영역 1080줄을 사용한다.

GPU 탐색 준비와 위치 변경은 MP4·M4V·MOV·MKV·WebM·AVI·WMV·TS·M2TS·VOB·3GP·OGV 샘플에서 확인했다. 이 확인은 파일의 일반 재생 지원을 추가하는 작업과 별개다. GPU 표면을 얻기 어렵거나 소스가 해당 위치를 탐색할 수 없으면 일반 재생 경로가 처리한다. HDR, 인터레이스 프레임, 오디오 전용 파일, 정확한 탐색을 요청하는 Shift+방향키와 재생 막대도 일반 경로를 사용한다.

## 0.3.0 업데이트

- MKV에 들어 있는 ASS/SSA와 UTF-8/SRT 자막 트랙을 지원한다. 트랙 제목과 언어 메타데이터로 구분하며, 외부 자막이 열리지 않은 경우 MKV 기본 트랙을 우선한다. ASS 스타일과 MKV에 첨부된 글꼴을 적용한다.
- **자막 트랙**과 **자막 싱크**는 기존 설정 또는 영상 우클릭 메뉴에 있다. `Ctrl+←`로 100ms 앞당기고, `Ctrl+→`로 100ms 늦춘다. `Ctrl+0`은 싱크를 초기화한다. 싱크 값은 같은 영상의 트랙을 바꿔도 유지되며 새 영상을 열면 초기화된다.
- VobSub와 PGS 같은 이미지 자막은 선택 목록에서 제외된다.

## 0.2.0 업데이트

- MKV의 AC-3·E-AC-3·DTS 코어를 앱에 포함된 오디오 디코더로 재생한다. 48kHz 5.1채널 샘플에서 비무음 PCM 출력을 확인했다. 아래 0.1.0 표의 실패 기록은 이전 빌드에 해당한다.
- 영상과 음악에서 외부 ASS·SSA·SMI·SAMI·SRT·WebVTT 자막을 지원한다. 같은 폴더에 이름이 같은 자막을 두면 자동으로 열리고, 다른 파일은 자막 메뉴나 `Ctrl+L`로 선택한다. CLI에서 `fw3media play <미디어> --subtitle <자막>`으로 지정할 수 있다.
- MKV 내장 ASS, 이미지 기반 자막, AC-3/DTS 비트스트림 패스스루는 이번 변경의 검증 범위 밖이다.

## 0.1.0 기준 결과

2026-11-30 · FW3 MediaPlay 0.1.0 x64 · Windows 11 Pro 빌드 26300.9974

이 빌드는 Windows Media Foundation으로 로컬 미디어를 재생한다. 외부 코덱 DLL을 동봉하지 않는다. 컨테이너는 파일 안의 영상·오디오를 꺼내는 방식이고, 코덱은 각 트랙을 해독하는 방식이다. 같은 `.mp4`·`.mkv`도 트랙 조합에 따라 재생 결과가 달라진다.

**57개 샘플에서 영상 프레임이 표시된 영상 조합 21개, 재생이 진행된 오디오 전용 조합 16개, 일부 트랙만 확인된 조합 2개, 재생 실패 18개를 확인했다.** 영상과 오디오 재생 가능 여부는 이 PC와 아래에 표시된 샘플 조합을 기준으로 한다.

## 현재 지원 범위 요약

| 판정 | 대표 파일과 트랙 조합 |
|---|---|
| Windows 기본 구성의 우선 지원 후보 | MP4·M4V·MOV·MKV·3GP의 H.264 8비트 + AAC-LC, TS의 H.264 + AAC-LC, AVI의 MJPEG + PCM 및 MPEG-4 Part 2 + MP3, WMV + WMA, MP3·MP2·FLAC·WAV PCM·AAC·M4A(AAC/ALAC)·WMA |
| 현재 PC 재생 확인, Windows 구성에 따라 조건부 | MP4·MKV의 HEVC + AAC, MP4의 HEVC Main 10 + AAC, MP4의 AV1 + AAC, MKV의 AV1/VP9 + Opus, WebM의 VP8 + Vorbis 및 VP9 + Opus, Ogg의 Vorbis·Opus·Theora, MPG/VOB의 MPEG-2 + MP2 |
| 일부만 확인 | MKV의 FFV1 + FLAC은 영상 프레임이 표시되지 않았고 재생 시간은 진행했다. M2TS의 H.264 영상은 표시됐으며 AAC는 이 검사에서 확인하지 못했다. |
| 현재 앱에서 실패 | FLV의 H.264 + AAC, MOV의 ProRes 422 + PCM, MXF의 DNxHD + PCM, MP4의 H.264 High 10 + AAC와 H.264 + PCM, MKV의 H.264 + AC-3/E-AC-3/DTS/TrueHD, AIFF·CAF·Wave64·AU·WavPack 등 |
| 미검증 | H.266/VVC, AVS3, JPEG XS, ProRes RAW, DNxHR, DSD, AC-4, DTS-HD, WMA Lossless, HE-AAC, HDR·4K 고프레임률 등. 개별 샘플 판정이 있는 계열도 다른 프로필·컨테이너 조합에는 그대로 적용하지 않는다. |

테스트 PC에는 Microsoft **HEVC, AV1, VP9, MPEG-2, Web Media** 확장이 설치되어 있었다. 확장을 제거한 깨끗한 환경과 Windows N에서는 검증하지 않았다. 따라서 기본 구성 후보는 Microsoft 지원 문서와 현재 PC 결과를 함께 참고했으며, Windows N에는 Media Feature Pack이 필요하다. AC-3는 Windows 11 24H2부터 새 설치에 기본 제공되지 않으며, OEM 설치나 이전 버전에서의 업그레이드에 따라 남아 있을 수 있다. [Windows 지원 코덱](https://learn.microsoft.com/en-us/windows/apps/develop/media-authoring-processing/supported-codecs) · [Microsoft 코덱 확장과 AC-3 안내](https://support.microsoft.com/en-us/windows/apps/windowsmediaplayer/troubleshoot-windows-media-player-errors) · [Windows N 미디어 기능 팩](https://support.microsoft.com/en-au/windows/experience/platform-variants/media-feature-pack-for-windows-10-11-n-february-2023)

GUI는 `IMFMediaEngine`으로 영상 프레임과 재생 시간 진행을 확인했다. 오디오 전용 판정은 재생 시간 진행 기준이며, 스피커 출력·멀티채널·비트스트림 패스스루는 검증 범위 밖이다. `fw3media info`는 Source Reader로 컨테이너와 트랙을 조회한다. **Ogg Vorbis·Ogg Opus·Ogg Theora는 GUI에서 재생됐고 CLI 정보 조회는 실패했다.** AV1·VP8·VP9도 Source Reader에서 NV12 프레임을 얻지 못한 샘플이 실제 GUI에서는 표시됐다. [Media Engine 렌더링 모드](https://learn.microsoft.com/en-us/windows/win32/api/mfmediaengine/nf-mfmediaengine-imfmediaengineclassfactory-createinstance) · [Media Foundation의 MKV 지원](https://learn.microsoft.com/en-us/windows/win32/medfound/mkv-support)

## 파일 컨테이너 목록

확장자는 대표 예시다. MP4·MOV·MKV·AVI 같은 범용 컨테이너의 판정은 내부 코덱 조합에 적용한다. MPEG-TS의 `.ts`와 BDAV의 `.m2ts`는 따로 확인했다. MP3, ADTS AAC, AC-3처럼 압축 스트림을 파일로 직접 저장하는 형식도 재생 목록에 포함했다. [FFmpeg 포맷 목록](https://ffmpeg.org/general.html#File-Formats) · [FFmpeg 컨테이너 문서](https://ffmpeg.org/ffmpeg-formats.html)

| 종류 | 파일 컨테이너·포맷과 대표 확장자 |
|---|---|
| 범용 영상·음악 | ISO Base Media/MP4 (`.mp4 .m4v .m4a .m4b`), fragmented MP4 (`.mp4 .m4s`), QuickTime MOV (`.mov .qt`), Matroska (`.mkv .mka .mk3d`), WebM (`.webm`), AVI/OpenDML (`.avi`), ASF (`.asf .wmv .wma`), 3GPP/3GPP2 (`.3gp .3g2`) |
| 방송·광디스크·제작 | MPEG-PS (`.mpg .mpeg .vob .vro`), MPEG-TS (`.ts .mts`), BDAV/M2TS (`.m2ts .mts`), MXF (`.mxf`), GXF (`.gxf`), DV/DIF (`.dv .dif`), Matroska/AVI의 무손실 보존 파일, JPEG 2000 동영상 (`.mj2`), IMF/DCP의 MXF 및 구성 파일 |
| 웹·구형 영상 | Ogg (`.ogg .ogv .oga .opus .spx`), FLV (`.flv`), F4V (`.f4v`), RealMedia (`.rm .rmvb .ra`), NUT (`.nut`), IVF (`.ivf`), Windows 방송 녹화 (`.wtv .dvr-ms`), Ogg Media (`.ogm`), Bink (`.bik .bk2`), Smacker (`.smk`), RoQ (`.roq`) |
| 음악·음성 | RIFF/WAVE 및 BWF (`.wav`), RF64/BW64 (`.wav .rf64 .bw64`), Wave64 (`.w64`), AIFF/AIFF-C (`.aif .aiff .aifc`), CAF (`.caf`), AU/SND (`.au .snd`), FLAC (`.flac`), WavPack (`.wv`), Monkey’s Audio (`.ape`), Musepack (`.mpc`), TAK (`.tak`), TTA (`.tta`), Shorten (`.shn`), DSD 컨테이너 (`.dsf .dff`), AMR 저장 형식 (`.amr .awb`), Audible (`.aa .aax`) |
| 단일 압축 스트림·원시 데이터 | MPEG Audio (`.mp1 .mp2 .mp3`), ADTS AAC (`.aac .adts`), LOAS/LATM (`.latm .loas`), Dolby (`.ac3 .eac3 .ac4 .thd`), DTS (`.dts .dtshd`), MPEG 영상·H.26x·AV1 (`.m1v .m2v .h264 .264 .hevc .h265 .obu`), 무헤더 PCM/YUV (`.pcm .raw .yuv`) |

## 영상 코덱 목록

| 계열 | 코덱과 대표 변형 |
|---|---|
| MPEG·ITU-T | MPEG-1 Video, MPEG-2/H.262, H.261, H.263, MPEG-4 Part 2 (DivX/Xvid), H.264/AVC (Baseline/Main/High/High 10/4:2:2/4:4:4), H.265/HEVC (Main/Main 10/Range Extensions), H.266/VVC, MPEG-5 EVC, LCEVC |
| 웹·개방형 | VP3, VP4, VP5, VP6, VP7, VP8, VP9, AV1, Theora, Dirac/VC-2, AVS/AVS2/AVS3 |
| Windows·레거시 | WMV7/8/9, VC-1, Microsoft MPEG-4 v1/v2/v3, Motion JPEG/MJPEG, DV, Cinepak, Indeo, Sorenson Spark/Sorenson Video 3, RealVideo, Bink, Smacker, RoQ |
| 제작·보존 | Apple ProRes 422/4444/RAW, Avid DNxHD/DNxHR, GoPro CineForm, JPEG 2000, JPEG XS, CinemaDNG, REDCODE RAW, Blackmagic RAW, Canon Cinema RAW Light, FFV1, HuffYUV, Lagarith, UT Video, MagicYUV, PNG, 비압축 RGB/YUV |

영상의 프로필, 비트 깊이, 크로마 서브샘플링, 해상도 및 GPU에 따라 재생 범위가 달라진다. HEVC Main 10의 샘플 재생 판정에는 HDR 출력 검증이 포함되지 않는다. [FFmpeg 영상·오디오 코덱 목록](https://ffmpeg.org/general.html#Video-Codecs) · [Microsoft H.264 디코더](https://learn.microsoft.com/en-us/windows/win32/medfound/h-264-video-decoder) · [Microsoft HEVC 디코더](https://learn.microsoft.com/en-us/windows/win32/medfound/h-265---hevc-video-decoder)

## 오디오 코덱 목록

| 계열 | 코덱과 대표 변형 |
|---|---|
| 비압축·전화 음성 | Linear PCM (16/24/32비트 정수, 32/64비트 부동소수점), DSD, G.711 A-law/μ-law, G.722, G.723.1, G.726, G.729, GSM, IMA/MS ADPCM, AMR-NB/WB, EVS, iLBC |
| MPEG·웹 | MPEG Audio Layer I/II/III (MP1/MP2/MP3), AAC-LC, HE-AAC v1/v2, AAC-LD/ELD, xHE-AAC/USAC, Opus, Vorbis, Speex, MP3Pro |
| 멀티채널·시네마 | Dolby AC-3, E-AC-3, AC-4, TrueHD/MLP, DTS Core, DTS-HD HRA/Master Audio, DTS:X, MPEG-H 3D Audio, MPEG-I immersive audio, IAMF에 담긴 오디오. Dolby Atmos와 DTS:X는 기반 코덱 및 객체 메타데이터 처리 범위에 따라 달라진다. |
| 무손실·기타 | FLAC, ALAC, WavPack, Monkey’s Audio, TAK, TTA, Shorten, OptimFROG, Musepack, HD Radio HDC, WMA Standard/Pro/Lossless/Voice, ATRAC/ATRAC3/ATRAC3plus/ATRAC9, RealAudio, QDesign |

IAMF는 오디오 코덱과 공간음향 메타데이터를 함께 정의하는 형식이다. MIDI 및 MOD/XM/S3M/IT는 연주·패턴 데이터이므로 별도 합성 또는 모듈 재생기가 필요하다. [FFmpeg 오디오 코덱 목록](https://ffmpeg.org/general.html#Audio-Codecs) · [FFmpeg 컨테이너 문서](https://ffmpeg.org/ffmpeg-formats.html)

## 샘플별 실측 결과

### 영상 프레임 표시 21개

| 컨테이너와 파일 확장자 | 영상 코덱 | 오디오 코덱 | 확인 사항 |
|---|---|---|---|
| MP4 (`.mp4`) | AV1 Main | AAC LC | — |
| Matroska (`.mkv`) | AV1 Main | Opus | — |
| fragmented MP4 (`.mp4`) | H.264 High | AAC LC | — |
| 3GPP (`.3gp`) | H.264 Constrained Baseline | AAC LC | — |
| MP4/M4V (`.m4v`) | H.264 High | AAC LC | — |
| Matroska (`.mkv`) | H.264 High | AAC LC | — |
| QuickTime MOV (`.mov`) | H.264 High | AAC LC | — |
| MP4 (`.mp4`) | H.264 High | AAC LC | — |
| MPEG-TS (`.ts`) | H.264 High | AAC LC | — |
| MPEG-PS (`.vob`) | MPEG-2 Video | MP2 | — |
| Matroska (`.mkv`) | HEVC Main | AAC LC | — |
| MP4 (`.mp4`) | HEVC Main | AAC LC | — |
| MP4 (`.mp4`) | HEVC Main 10 | AAC LC | — |
| AVI (`.avi`) | MJPEG | PCM 16비트 LE | — |
| MPEG-PS (`.mpg`) | MPEG-2 Video | MP2 | — |
| AVI (`.avi`) | MPEG-4 Part 2 (Xvid FourCC) | MP3 | — |
| Ogg (`.ogv`) | Theora | Vorbis | 영상 표시 및 재생 진행, CLI `info` 실패 |
| WebM (`.webm`) | VP8 | Vorbis | — |
| Matroska (`.mkv`) | VP9 Profile 0 | Opus | — |
| WebM (`.webm`) | VP9 Profile 0 | Opus | — |
| ASF (`.wmv`) | WMV v8 | WMA v2 | — |

### 오디오 전용 재생 진행 16개

| 컨테이너와 파일 확장자 | 영상 코덱 | 오디오 코덱 | 확인 사항 |
|---|---|---|---|
| MPEG-4 Audio (`.m4a`) | — | AAC LC | — |
| MPEG-4 Audio (`.m4a`) | — | ALAC | — |
| ADTS (`.aac`) | — | AAC LC | — |
| AMR (`.amr`) | — | AMR-NB | — |
| FLAC (`.flac`) | — | FLAC | — |
| MPEG Audio Layer II (`.mp2`) | — | MP2 | — |
| MPEG Audio Layer III (`.mp3`) | — | MP3 | — |
| Ogg (`.opus`) | — | Opus | 플레이어에서 재생, CLI `info` 실패 |
| RF64/WAVE (`.wav`) | — | PCM 16비트 LE | — |
| RIFF/WAVE (`.wav`) | — | PCM 16비트 LE | — |
| ASF (`.wma`) | — | WMA v2 | — |
| RIFF/WAVE (`.wav`) | — | PCM 24비트 LE | — |
| RIFF/WAVE (`.wav`) | — | PCM 32비트 float LE | — |
| Ogg (`.ogg`) | — | Vorbis | 플레이어에서 재생, CLI `info` 실패 |
| Ogg (`.opus`) | — | Opus | 플레이어에서 재생, CLI `info` 실패 |
| Ogg (`.ogg`) | — | Vorbis | 플레이어에서 재생, CLI `info` 실패 |

### 일부 트랙만 확인 2개

| 컨테이너와 파일 확장자 | 영상 코덱 | 오디오 코덱 | 확인 사항 |
|---|---|---|---|
| Matroska (`.mkv`) | FFV1 | FLAC | FLAC 재생 시간 진행, FFV1 영상 프레임 미표시 |
| BDAV/M2TS (`.m2ts`) | H.264 High | AAC LC | 영상 표시, AAC 출력 미확인. CLI에는 영상 트랙만 표시 |

### 현재 앱에서 재생 실패 18개

| 컨테이너와 파일 확장자 | 영상 코덱 | 오디오 코덱 | 확인 사항 |
|---|---|---|---|
| RIFF/WAVE (`.wav`) | — | IMA ADPCM | WAVE 열림, IMA ADPCM 디코딩 실패 |
| AC-3 스트림 (`.ac3`) | — | AC-3 | 스트림 열림, AC-3 디코딩 실패 |
| AMR (`.amrwb`) | — | AMR-WB | AMR 열림, AMR-WB 디코딩 실패 |
| AU (`.au`) | — | PCM μ-law | Source Reader에서도 파일 열기 실패 |
| CAF (`.caf`) | — | PCM 16비트 LE | Source Reader에서도 파일 열기 실패 |
| E-AC-3 스트림 (`.eac3`) | — | E-AC-3 | 스트림 열림, E-AC-3 디코딩 실패 |
| Wave64 (`.w64`) | — | PCM 16비트 LE | Source Reader에서도 파일 열기 실패 |
| WavPack (`.wv`) | — | WavPack | Source Reader에서도 파일 열기 실패 |
| MXF (`.mxf`) | DNxHD | PCM 16비트 LE | 파일은 열렸으나 Source Reader에 PCM만 노출, 디코딩 실패 |
| FLV (`.flv`) | H.264 High | AAC LC | Source Reader에서도 파일 열기 실패 |
| Matroska (`.mkv`) | H.264 High | AC-3 | AC-3 디코딩 실패로 앱에서 파일 전체 재생 실패 |
| Matroska (`.mkv`) | H.264 High | DTS | DTS 디코딩 실패로 앱에서 파일 전체 재생 실패 |
| Matroska (`.mkv`) | H.264 High | E-AC-3 | E-AC-3 디코딩 실패로 앱에서 파일 전체 재생 실패 |
| MP4 (`.mp4`) | H.264 High 10 | AAC LC | H.264 High 10 디코딩 실패 |
| MP4 (`.mp4`) | H.264 High | PCM 16비트 LE | MP4의 PCM 트랙 디코딩 실패 |
| Matroska (`.mkv`) | H.264 High | TrueHD | TrueHD 디코딩 실패로 앱에서 파일 전체 재생 실패 |
| AIFF (`.aiff`) | — | PCM 16비트 BE | Source Reader에서도 파일 열기 실패 |
| QuickTime MOV (`.mov`) | ProRes 422 | PCM 16비트 LE | ProRes 422 영상 디코딩 실패 |

## 이 빌드의 재생 기능 범위

- 로컬 파일을 열어 영상·오디오를 재생한다. 파일 열기 대화상자의 기본 필터에 빠진 `.ogg`·`.opus`·`.ogv` 등은 **모든 파일** 또는 끌어 놓기로 열 수 있다.
- HLS/DASH 재생목록, URL 스트리밍, DVD·Blu-ray 메뉴, DRM 콘텐츠, 외부 자막 및 수동 트랙 선택은 현 초안에 해당 기능을 구현하지 않았다. 단일 비보호 `.vob` 샘플의 재생은 디스크 메뉴 지원과 별개다.
- 검사 대상은 일반 소비자, 방송·제작, 보관용으로 접할 수 있는 대표 파일이다. 게임·장비 전용 파일과 희귀 변형까지 포함한 개별 형식은 [FFmpeg 파일 형식 색인](https://ffmpeg.org/general.html#File-Formats)에서 찾을 수 있다.

