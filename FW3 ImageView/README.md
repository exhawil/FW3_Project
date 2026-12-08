# FW3 ImageView

Windows x64용 C++20 이미지 뷰어입니다. 화면은 FW3 UI Core와 Windows 테마 및 배율을 따릅니다. Windows WIC로 이미지를 읽고, 표시할 크기의 픽셀을 백그라운드에서 준비합니다. 보기 모드, 확대 보간 및 전체화면 상태는 현재 사용자 레지스트리에 저장합니다.

`FW3ImageView-Setup.msi`는 뷰어와 CLI를 `C:\Program Files\FW3 ImageView`에 설치합니다. 시작 메뉴에서 앱을 열고 Windows 설정의 설치된 앱 목록에서 제거할 수 있습니다. Search는 이 경로의 CLI를 사용합니다.

## 열기와 페이지 이동

- 하단 툴바의 **이미지 보기 → 폴더 보기** 또는 `G`로 현재 이미지의 폴더를 엽니다. **폴더 열기…**로 다른 폴더를 선택하거나 폴더를 창에 끌어 놓을 수 있습니다.
- 폴더 보기에서 **작게 / 크게** 버튼으로 정사각형 썸네일 크기를 바꿉니다. 긴 파일명은 말줄임으로 표시됩니다. 휠로 스크롤하고, 타일을 더블클릭하거나 선택한 뒤 Enter를 누르면 한 장 보기로 전환됩니다.
- 화면에 보이는 썸네일을 먼저 읽고 다음 줄을 미리 준비합니다. 최근 썸네일은 메모리에 보관합니다.

- 메인 화면의 **파일 열기** 또는 `Ctrl+O`로 이미지나 압축 파일을 선택합니다. 파일을 창에 끌어 놓아도 되고, 이미지를 보는 중에도 하단의 **파일 열기**를 사용할 수 있습니다.
- MSI로 설치하면 **연결 프로그램**과 Windows **기본 앱**의 후보에 ImageView가 자동으로 등록됩니다. **옵션 → Windows 파일 연결**에서 Windows 기본 앱 설정을 열고 더블클릭으로 열 확장자를 선택할 수 있습니다. 단독 실행본은 같은 메뉴에서 현재 사용자에게 등록하며, **사용자 파일 연결 등록 해제**로 그 등록을 지울 수 있습니다.
- Windows에서는 분할 압축의 마지막 확장자만 구별합니다. `.001`은 **연결 프로그램** 후보로 등록합니다. `.z01`과 `.z001`은 기본 앱 설정에도 표시됩니다.
- 파일을 열면 선택한 이미지가 먼저 표시됩니다. 목록은 같은 폴더의 이미지로 구성하고 파일명을 탐색기처럼 숫자 순서로 정렬합니다.
- ZIP, CBZ, 7z, RAR과 Compress가 읽을 수 있는 분할 압축을 열 수 있습니다. 설치된 FW3 Compress의 `fw3.exe`가 아카이브를 열고 선택한 이미지 바이트를 파이프로 전달합니다. 압축 해제용 파일을 쓰지 않습니다.
- 좌우 방향키, 마우스 휠, 하단 버튼으로 페이지를 넘깁니다. Home과 End는 첫 페이지와 끝 페이지로 이동합니다.
- 일반 이미지에서 `Del`을 누르면 확인 창이 열립니다. **예**를 선택하면 Windows 휴지통으로 이동하고 다음 이미지를 엽니다. 압축 파일 안의 이미지는 이 단축키로 이동할 수 없습니다.
- 연속해서 넘기면 최신 페이지 요청을 우선 처리합니다. 큰 로컬 이미지는 미리보기로 먼저 표시하고, 입력이 멈추면 선택한 페이지를 원래 화질과 보간 설정으로 표시합니다.
- JPG, PNG, BMP, GIF, TIFF, ICO, JPEG XR, WebP를 지원합니다. HEIF와 AVIF는 설치된 Windows 코덱에 따라 열립니다. 여러 프레임이 있는 파일은 첫 프레임을 표시합니다. 비밀번호가 필요한 압축 미리보기는 지원하지 않습니다.
- 큰 이미지를 열 때는 원본 가로·세로 크기를 유지하고 화면 표시용 비트맵만 필요한 크기로 줄입니다. 열 수 있는 형식과 실제 해상도 범위는 코덱의 지원 범위를 따릅니다.

## 다른 이름으로 저장

- 이미지가 보일 때 **옵션 → 다른 이름으로 저장** 또는 `Ctrl+S`를 누릅니다. 압축 파일 안에서 보고 있는 이미지도 저장할 수 있습니다.
- PNG의 인터레이스와 필터, JPEG의 품질과 색차 서브샘플링, TIFF의 압축 방식, BMP의 픽셀 형식, WebP의 손실 품질과 무손실 모드를 선택할 수 있습니다.
- 저장 배율을 선택하면 원본 비율을 유지해 계산한 가로 × 세로 크기를 표시합니다. 자동 보간은 축소 시 영역 평균, 확대 시 고품질 큐빅을 사용합니다. 최근접, 선형, 고품질 큐빅, 영역 평균도 직접 고를 수 있습니다.
- AMD FSR 1, ArtCNN 2배, SPANV2 4배는 100%보다 큰 배율에서 이미지 전체에 적용합니다. ArtCNN과 SPANV2는 각각 모델의 2배·4배 결과를 선택한 저장 크기에 맞춥니다. 모델 파일과 Windows ML을 지원하는 GPU가 필요합니다.
- 저장에 성공하면 폴더, 포맷별 옵션, 배율, 보간 방식을 내 문서의 `FW3 Data\FW3 ImageView\Save`에 저장합니다. JPEG와 TIFF의 EXIF 방향을 적용하고 여러 프레임이 있는 파일은 첫 프레임을 저장합니다.

## Immich

- **옵션 → Immich 로그인**에서 서버의 HTTPS 주소, Immich 계정 이메일, 비밀번호를 입력합니다. API 키를 쓰는 계정은 **옵션 → Immich API 키 설정**에서 연결합니다. ImageView는 연결 한 개를 기억합니다. 비밀번호는 로그인 요청에만 쓰이며, 발급받은 세션 토큰 또는 API 키는 Windows DPAPI로 암호화해 내 문서의 `FW3 Data\FW3 ImageView\Immich`에 저장합니다.
- 하단 툴바의 **로컬 / Immich** 탭으로 전환합니다. **Immich** 탭의 **사진 / 앨범** 버튼으로 탐색하고, **로컬**로 돌아오면 이전에 열었던 파일이나 폴더를 다시 표시합니다. 필터 버튼에서 파일명 또는 자연어, 촬영 기간, 즐겨찾기, 도시, 인물 이름으로 찾을 수 있습니다. 자연어 검색은 서버의 Machine Learning 설정을 따릅니다. 날짜 필터는 Immich API의 UTC 경계를 사용합니다.
- 사진을 열면 미리보기가 먼저 표시됩니다. 100% 보기, 확대, 다른 이름으로 저장, 영역 캡처에 원본이 필요하면 서버에서 읽습니다. 사진 목록으로 돌아갈 때는 `Esc` 또는 `G`를 누릅니다.
- **옵션**에서 원본 다운로드, 즐겨찾기 변경, 기존 앨범에 추가, 로컬 사진 업로드를 실행할 수 있습니다. 원본 다운로드는 서버 파일을 그대로 저장하고, `Ctrl+S`는 출력 형식과 배율을 선택합니다. 업로드 후 로컬 파일은 그대로 남습니다.
- API 키를 사용하는 경우 조회·앨범·미리보기에 `asset.read`, `album.read`, `asset.view` 권한을 부여합니다. 원본은 `asset.download`, 인물 검색은 `person.read`, 즐겨찾기 변경은 `asset.update`, 앨범에 추가는 `albumAsset.create`, 업로드는 `asset.upload`가 필요합니다. 앨범에 있는 사진의 페이지 조회는 Immich 3.2부터 제공되는 검색 필터와 커서를 사용합니다.

```powershell
.\fw3image.exe immich login https://photos.example.org
.\fw3image.exe immich check
.\fw3image.exe immich albums
.\fw3image.exe immich list --from 2026-01-01 --favorites
.\fw3image.exe immich list --album ALBUM_ID --cursor NEXT_CURSOR
.\fw3image.exe immich info PHOTO_ID
.\fw3image.exe immich open PHOTO_ID
.\fw3image.exe immich download PHOTO_ID 'D:\사진\원본.jpg'
```

- `immich login`과 `immich open`은 GUI를 엽니다. 조회 명령은 UTF-8 JSON을 출력합니다. 다음 목록을 보려면 사진 검색은 응답의 `nextPage`, 앨범 검색은 `nextCursor`를 전달합니다. 앨범의 자연어 검색은 Immich가 반환하는 상위 결과를 표시합니다.
- `immich download PHOTO_ID -`는 원본을 표준 출력으로 스트리밍합니다. 파일을 덮어쓰려면 `--overwrite`를 지정합니다. 전체 명령 목록은 `immich --help`에서 확인할 수 있습니다.
- 자동화에서는 두 환경 변수 `IMMICH_INSTANCE_URL`과 `IMMICH_API_KEY`를 함께 설정해 저장된 연결 대신 사용할 수 있습니다. `immich configure URL`은 `IMMICH_API_KEY`를 읽어 현재 사용자의 연결로 저장합니다.

## 영역 캡처

- 이미지가 보일 때 `S`를 누르면 50% 검은 마스크가 표시됩니다. 드래그한 영역의 마스크가 열리며 네 모서리를 잡아 범위를 조정할 수 있습니다.
- 휠 버튼을 누른 채 드래그하면 이미지와 선택 영역이 함께 이동합니다.
- 휠을 움직이면 포인터 위치를 기준으로 확대·축소합니다. 선택 영역은 원본 좌표에 고정됩니다. 원본 1픽셀이 캡처 화면 너비의 기본 5% 이상으로 커지면 반투명 픽셀 격자가 표시됩니다. **옵션 → 캡처 픽셀 격자**에서 기준을 0.1~100%로 0.1% 단위로 바꾸거나 0으로 끌 수 있습니다. 설정은 앱을 다시 실행해도 유지됩니다.
- 우측 상단의 **캡처 완료** 또는 `Enter`로 저장합니다. 원본 해상도로 선택한 영역을 잘라내며 마스크와 격자는 파일에 들어가지 않습니다. 캡처를 끝내면 이전 확대 상태로 돌아갑니다. `Esc`나 `S`를 누르면 캡처를 취소합니다.
- **옵션 → 캡처 저장 설정**에서 폴더, 포맷, 포맷별 옵션을 지정합니다. 별도 설정이 없으면 일반 저장에서 기억한 폴더와 포맷을 사용하고, 저장 기록이 없으면 Windows 사진 폴더에 PNG로 저장합니다. 파일 이름은 자동으로 정해집니다.

## 화면 채우기와 확대


- **비율 채우기**는 기본 보기입니다. 이미지의 전체가 들어오는 최대 크기로 표시하며, 남는 영역은 여백으로 둡니다.
- **원래 크기**(`1`)는 100%, **세로 채우기**(`2`)는 창의 높이, **가로 채우기**(`3`)는 창의 너비에 맞춥니다. 창을 넘는 부분은 마우스로 끌어서 볼 수 있습니다.
- `0`을 누를 때마다 원래 크기 → 세로 채우기 → 가로 채우기 → 비율 채우기 순으로 전환됩니다. 선택 결과는 오른쪽 위에 잠깐 표시됩니다.
- `F`로 전체화면을 전환하거나 이전 창 크기와 위치로 돌아갑니다. 확대·축소하거나 이동한 상태에서 `Esc`를 누르면 현재 보기 모드의 기본 화면으로 돌아갑니다. 기본 화면에서 `Esc`를 누르면 종료합니다.
- `Ctrl+휠`은 포인터 기준으로, `+`와 `-`는 창 중앙 기준으로 확대·축소합니다. 휠만 움직이면 페이지가 바뀝니다.
- 확대된 이미지는 휠 버튼을 누른 채 드래그해 이동할 수 있습니다.
- `Q`는 반시계 방향, `W`는 시계 방향으로 5°씩 회전합니다. `Shift`와 함께 누르면 1°, `Ctrl`과 함께 누르면 0.5°씩 회전합니다. 회전은 현재 이미지 표시에만 적용됩니다.
- `R`은 현재 확대 배율과 보기 모드를 유지하면서 회전 각도를 0°로 초기화합니다.
- `[`는 좌우, `]`는 상하 반전을 켜거나 끕니다. 캡처에는 화면의 반전이 반영됩니다.
- **옵션 → 확대 보간** 또는 `I`로 AMD FSR 1, 고품질 큐빅, 선형, 최근접, SPANV2 4배, ArtCNN 2배를 순환합니다. 선택 결과는 오른쪽 위에 표시됩니다.
- **ArtCNN 2배**는 밝기 디테일을 복원하며 일러스트와 선화에 적합합니다. **SPANV2 4배**는 RGB 세 채널을 확대합니다. 두 모델은 Windows 내장 ML 런타임에서 GPU로 실행됩니다. 뷰어는 먼저 FSR 1로 표시하고, 백그라운드에서 준비된 신경망 결과로 바꿉니다. 확대 중 보이는 영역을 겹치는 타일로 처리하며, 큰 영역은 화면에 쓰는 결과의 보관 크기를 제한합니다. 신경망 처리가 지원되지 않으면 FSR 1을 표시합니다.
- 기본값인 FSR 1은 확대할 때 GPU에서 EASU로 가장자리를 보간하고 RCAS로 선명도를 보정합니다. FSR 처리가 불가능하면 고품질 큐빅을 사용하고, GPU 경로를 초기화할 수 없으면 기본 Windows 그리기로 표시합니다.
- Direct3D 11과 Direct2D는 확대나 자르기가 필요할 때 초기화합니다. FSR 셰이더는 빌드 시 컴파일합니다. [AMD GPUOpen의 FSR 1](https://gpuopen.com/fidelityfx-superresolution/)

## 다른 FW3 앱에서 호출하기

```powershell
.\FW3ImageView.exe 'D:\사진\image.jpg'
.\FW3ImageView.exe 'D:\사진\album.zip' --page 12
.\fw3image.exe open 'D:\사진\album.zip' --entry '내지/12.png'
.\fw3image.exe list 'D:\사진\album.zip'
.\fw3image.exe info 'D:\사진\album.zip' --page 12
.\fw3image.exe info 'D:\사진\image.jpg'
.\fw3image.exe preview 'D:\사진\image.jpg' 800 600
.\fw3image.exe save 'D:\사진\image.jpg' --output 'D:\사진\small.webp' --scale 50 --quality 85
.\fw3image.exe save 'D:\사진\album.zip' --page 12 --output 'D:\사진\page12.png' --scale 400 --interpolation spanv2
.\fw3image.exe register
.\fw3image.exe unregister
```

- `FW3ImageView.exe`를 경로와 함께 직접 실행하면 GUI를 즉시 띄웁니다. `fw3image.exe open`도 같은 코드로 창을 열며, 프로세스는 창을 닫으면 종료됩니다.
- `fw3image.exe open <폴더>`는 폴더 보기로 창을 엽니다.
- `list`와 `info`는 창을 만들지 않고 UTF-8 JSON을 표준 출력에 기록합니다. `list`는 픽셀을 읽지 않습니다. `info`는 픽셀 디코딩 없이 크기와 프레임 수를 읽습니다.
- `preview`는 창 없이 표시 영역에 맞춘 BGRA 이미지를 바이너리 표준 출력으로 씁니다. FW3 앱 간 미리 보기용 헤더는 UI Core의 `Fw3PreviewWire.hpp`에 있습니다.
- `save`는 창을 만들지 않고 출력 확장자로 포맷을 고릅니다. `--scale`은 1~1000%이며 기본값은 100%입니다. `--interpolation`은 `auto`, `nearest`, `linear`, `cubic`, `area`, `fsr`, `artcnn`, `spanv2` 중 하나를 받습니다. 명령별 설정을 사용하며 기존 출력 파일을 덮어쓰려면 `--overwrite`를 지정합니다. 포맷별 옵션은 `--help`에 있습니다.
- `list`의 `pages`는 `page`와 `entry` 객체의 배열입니다. `info`는 `name`, `page`, `pages`, `width`, `height`, `frames`를 반환합니다. 두 명령의 JSON 스키마 버전은 `version: 1`입니다.
- 압축 페이지는 1부터 시작합니다. `--entry`에는 `list`의 `entry` 문자열을 그대로 전달합니다. 종료 코드는 성공 시 0, 작업 실패 시 1, 인수 오류 시 2입니다.
- `register`와 `unregister`는 현재 사용자의 ImageView 파일 연결만 관리합니다. 기본 앱 선택은 Windows가 처리합니다.

## 빌드

Visual Studio C++ 도구와 `fxc.exe`가 포함된 Windows SDK가 설치된 x64 환경에서 빌드합니다.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
.\build-installer.cmd
```

WiX 4 CLI가 PATH에 있으면 `build-installer.cmd`가 상위 `FW3 Project` 폴더의 `FW3ImageView-Setup.msi`를 최신 설치본으로 교체합니다.

배포 파일은 `build/dist/Release`에 생성됩니다. 빌드 마지막에 전체 배포 크기를 출력합니다. 두 실행 파일은 FP16 ONNX 모델 파일을 한 벌만 공유합니다. WebP 읽기와 저장에는 `vendor/libwebp`의 libwebp 1.6.0을 정적 링크합니다. 압축 이미지는 기본적으로 `Program Files\FW3 Compress`에 설치된 FW3 Compress를 사용합니다. 개발 중에는 프로세스 환경 변수 `FW3_COMPRESS_CLI`에 호환되는 `fw3.exe`의 절대 경로를 지정할 수 있습니다.

## MSI 업데이트

설치해서 사용할 새 MSI를 빌드할 때는 [공통 MSI 업데이트 규칙](../AGENTS.md#배포)을 따릅니다. installer.wxs와 imageview.rc의 버전을 함께 올립니다.
