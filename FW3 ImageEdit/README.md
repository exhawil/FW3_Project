# FW3 ImageEdit 1.0.26

[fw3-control](../FW3%20CLI_Set/README.md)에서 실행 중인 편집기의 활성 캔버스 조회, PNG 스냅샷, 브러시 획, 실행 취소와 다시 실행을 지원합니다.

앱을 닫기 전의 창 위치·크기와 최대화 상태를 다음 실행에서 복원합니다.

## 1.0 편집 기능

- **문서 탭**은 FW3 UI Core의 공용 Tabs를 사용합니다. 열린 문서마다 레이어, 선택, 편집 히스토리, 확대율, 저장 상태를 유지합니다. Ctrl+Tab으로 이동하고, 탭의 닫기 버튼이나 Ctrl+W로 현재 문서를 닫습니다.
- **객체 다중 선택**은 객체 도구에서 Shift+클릭하거나 빈 캔버스를 끌어 시작합니다. 선택한 객체를 함께 끌거나, **정렬 및 복제**에서 가로·세로 정렬, 균등 배치, 복제를 실행할 수 있습니다. CLI 예시는 `vector-group:2,3,4:space-horizontal`입니다. 한 번에 실행 취소할 수 있습니다.
- **텍스트 문단**은 왼쪽·가운데·오른쪽 정렬, 줄 간격 50–300%, 자간 −64~128 px를 캔버스에서 미리 보여줍니다. `.fw3edit`가 설정을 보관합니다. CLI는 `paragraph:center,140,2:text:aa:36:FFFFFFFF:15,20:First\nSecond`를 사용합니다.
- **브러시 손떨림 보정**은 Ctrl 옵션에서 0–100%로 조절합니다. 0%에서 끄며, 획은 포인터를 놓은 지점에서 끝납니다. CLI에서 `stabilize:60:stroke:12:FF167B72:10,10;80,20`처럼 지정합니다.
- **선택 영역 저장**은 선택 도구 메뉴에서 이름을 붙여 프로젝트에 넣습니다. 기존 이름으로 저장하면 교체하며, 불러오기와 삭제를 제공합니다. 최대 16개이며 선택의 캔버스 좌표를 보관합니다. CLI는 `selections INPUT`과 `select-save:NAME`, `select-load:NAME`, `select-remove:NAME`을 사용합니다.
- **수동 레벨과 커브**는 히스토그램과 함께 RGB 전체 또는 개별 채널을 보정합니다. 레벨은 검정점·감마·흰색점을, 커브는 어두운 톤·중간 톤·밝은 톤의 출력값을 조절합니다. CLI는 `levels:rgb:12,120,245`, `curves:red:0,0;64,48;128,152;255,255`를 사용합니다.
- **다중 색상 그라데이션**은 선형·방사형 모두 최대 8개의 중간 색상점을 받습니다. 색상점에 색상 선택기의 안 색과 알파를 적용하고 위치를 1–99% 사이에서 바꿉니다. CLI는 `gradient:linear:FFFF0000:FF0000FF:0,0,200,0:25=FF00FF00,60=80FFFF00`처럼 지정합니다.
- **내보내기 프리셋 및 미리보기**는 3개 슬롯에 크기·형식·JPEG 화질을 저장합니다. JPEG는 실제 인코딩 결과와 바이트 수를 표시합니다. CLI는 `export INPUT OUTPUT 1200x800 --jpeg-quality 85`, `export-preset 1 jpeg 1200x800 85`, `export INPUT OUTPUT preset:1`을 사용합니다.
- **기본 색상 관리**는 WIC가 읽을 수 있는 내장 ICC 프로필을 sRGB로 변환하고 PNG·JPEG·TIFF 출력에 시스템 sRGB 프로필을 포함합니다.
- **복구본 목록**은 설정 메뉴에서 문서 이름과 수정 시간, 선택한 복구본의 썸네일을 보여줍니다. 문서마다 최근 자동 복구본을 최대 3개 보관합니다. CLI는 `recover-list FOLDER`와 `recover FOLDER NEW_OUTPUT.fw3edit INDEX`를 사용합니다.

높은 배율에서 네온 텍스트를 편집하며 가운데 버튼으로 화면을 끌면, 직접 렌더링 경로에서는 드래그 중 네온 텍스트를 미리 그린 비트맵으로 표시합니다. 버튼을 놓으면 벡터 표시와 입력 커서를 복원합니다.

캔버스에서 텍스트를 편집할 때 옵션 팝업은 입력 영역 아래에 표시됩니다. 글을 입력해 영역이 커지면 함께 이동하며, 아래쪽에 공간이 부족하면 위나 옆의 여유 공간을 사용합니다.

픽셀 가장자리 모드에서 굵은 브러시 획이 한 행이나 열을 따라 움직이는 구간은 한 번에 계산합니다. 큰 대각선 획을 그리거나 CLI에서 같은 획을 재생할 때 중복 계산을 줄이면서 기존 픽셀 결과를 유지합니다.

클립보드로 붙여넣은 픽셀의 CLI 재현 파일을 무손실 `.fw3edit`로 빠르게 저장합니다. `paste-file`에 일반 이미지나 `.fw3edit`를 지정할 수 있으며, 여러 레이어가 있는 프로젝트는 보이는 합성 결과를 사용합니다.

붙여넣을 이미지는 백그라운드에서 읽습니다. PNG는 클립보드에서 바이트를 복사한 뒤 클립보드를 닫고 디코딩합니다. 읽기 전에 클립보드 내용이 바뀌면 붙여넣기를 중단하고 상태 표시줄에 안내합니다.

복사할 픽셀도 백그라운드에서 준비합니다. 잘라내기는 클립보드 복사가 성공한 뒤에 픽셀을 지웁니다. 복사나 잘라내기 중 붙여넣기를 누르면 해당 작업이 끝난 뒤 결과를 붙여넣습니다.

ImageEdit에서 복사한 픽셀은 클립보드 메뉴의 **원래 위치에 붙여넣기**(Ctrl+Alt+V)로 같은 캔버스 좌표에 새 레이어로 넣을 수 있습니다. 다른 문서로 붙여넣을 때는 캔버스 안에 겹치는 부분만 들어갑니다. CLI에서 `extract … --origin`이 반환한 `x`, `y`를 `paste-file:new:X,Y:PATH`에 전달하면 같은 위치에 배치할 수 있습니다. [Photoshop의 제자리에 붙여넣기](https://helpx.adobe.com/photoshop/desktop/create-manage-layers/create-layers-and-groups/copy-and-paste-layers.html)

레이어에 **더하기**, **색상 닷지**, **색상 번**을 추가했습니다. 혼합 모드 메뉴는 어둡게 하는 모드, 밝게 하는 모드, 대비를 바꾸는 모드 등을 구분합니다. CLI 명령은 `layer-mode:additive`, `layer-mode:color-dodge`, `layer-mode:color-burn`입니다. [Paint.NET 혼합 모드](https://paint.net/doc/latest/BlendModes.html) · [W3C 합성 및 혼합](https://www.w3.org/TR/compositing-1/#blendingseparable)

일반·곱하기·스크린·오버레이 등 9개 혼합 모드에서 아래 레이어가 불투명하거나 반투명할 때 모두 네 픽셀씩 계산합니다. 혼합 모드와 마스크 농도·불투명도를 함께 사용해도 기존 색상과 반올림 결과를 유지합니다.

일반 혼합 모드에서 레이어 불투명도와 마스크 농도를 네 픽셀씩 계산합니다. 기존 반올림 순서를 유지하며, 아래가 완전히 투명한 구간은 색상 혼합 없이 합성합니다.

**마스크를 픽셀에 적용**할 때 알파와 레이어의 새 경계를 함께 계산합니다. 완전히 가려진 픽셀 묶음은 원본 색을 읽지 않고 건너뜁니다.

큰 비정형 선택의 확장·축소·테두리·모서리 정리에서 지정 반경 안에 드는 구간을 행 단위로 계산합니다. 반경 254px 이하는 거리 버퍼에 픽셀당 1바이트를 사용하며, 255–256px도 지원합니다.

브러시와 지우개의 캔버스 Ctrl 옵션에서 **불투명도**와 **경도**를 각각 0–100%로 조정합니다. 경도가 낮을수록 가장자리가 부드럽습니다. 브러시·지우개·복제 도장의 크기는 1–1024 px 사이로 직접 입력하거나 마우스 휠로 조절합니다. **부드럽게** 스위치를 켜면 경도 100%에서도 가장자리에 안티앨리어싱을 적용합니다. 마우스를 누른 채 같은 곳을 여러 번 지나도 한 획의 불투명도는 누적되지 않습니다. 마스크 브러시에도 적용됩니다. CLI 예시는 `stroke:32,50,100,smooth:FF167B72:10,10;80,10`과 `erase:32,40,25:10,10;80,10`입니다. 불투명도와 경도의 기본값은 100%이며 **부드럽게**는 기본적으로 켜져 있습니다. [Paint.NET 브러시 설정](https://www.getpaint.net/doc/latest/Paintbrush.html)

선택 영역의 더하기·빼기·교차·대칭 차집합을 겹치는 행 구간 단위로 처리합니다. 사각형을 빼도 기존 선택과 겹치지 않거나, 사각형과 교차해도 기존 선택이 그대로라면 마스크를 다시 만들지 않습니다.

레이어 톱니바퀴에서 **변형 및 정렬**, **선택 영역**, **마스크**를 각각 열 수 있습니다. 각 명령에는 기능을 나타내는 아이콘을 표시합니다. 툴바에서 메뉴를 연 버튼을 한 번 더 누르면 해당 메뉴를 닫습니다.

GIF를 열거나 일괄 변환하면 전체 GIF 캔버스에 첫 프레임을 원래 좌표로 배치합니다. 투명 GIF의 프레임 바깥은 투명하게 유지하고, 불투명 GIF는 전역 색상표의 배경색을 사용합니다.

여러 프레임을 담은 GIF나 TIFF를 열면 **이미지 파일 삽입 → 원본 프레임을 레이어로 가져오기…**에서 번호를 지정할 수 있습니다. CLI에서 `fw3imgedit frame INPUT NUMBER OUTPUT`으로 추출하거나 `layer-import-frame:NUMBER:PATH` 레시피로 가져옵니다. 프레임 번호는 1부터 시작합니다.

**합성 및 내보내기** 메뉴에서 **선택 영역 내보내기** 또는 **활성 레이어의 선택 영역 내보내기**를 선택할 수 있습니다. 저장 파일은 선택의 경계 상자로 잘립니다. 불규칙한 선택의 바깥 픽셀은 투명해지며, JPEG에서는 지정한 배경색으로 합성됩니다. CLI에서는 `extract`의 `merged`와 `active`에 해당합니다.

CLI의 `info`와 `layers`는 프로젝트의 구조와 데이터 블록을 검사하면서 레이어 픽셀 버퍼와 벡터 미리보기 생성은 생략합니다.

Windows x64용 C++20 이미지 편집기입니다. 파일을 끌어 놓아 열 수 있으며, 새 작업은 Ctrl+N으로 시작합니다. 툴바 아이콘의 이름과 단축키는 툴팁에 표시됩니다. 휠로 확대·축소하고 가운데 버튼이나 Space+드래그로 이동합니다.

JPEG와 TIFF를 열거나 가져올 때 EXIF 방향에 맞춰 회전하고 뒤집습니다. CLI의 `info` 치수와 `sample`·편집 좌표도 열린 이미지 기준입니다. 저장할 때 방향이 픽셀에 반영됩니다. [Windows 이미지 방향 메타데이터](https://learn.microsoft.com/en-us/windows/win32/wic/-wic-photoprop-system-photo-orientation)

확대 메뉴의 **선택에 맞춤**(Ctrl+2)은 선택 영역이나 선택한 벡터 객체를 캔버스 창 가운데로 가져와 표시합니다.

방향키 입력이 연달아 들어오면 순서대로 이동합니다. Shift+방향키는 10픽셀씩 이동하며, 처리 중 Esc를 누르면 대기 중인 이동을 취소합니다.

상단 툴바의 왼쪽에는 열기, 새 이미지, 객체 삽입, 저장, 다른 이름으로 저장이 있고 오른쪽에는 도구 옵션, 히스토리, 설정이 있습니다. 가운데의 명령 그룹은 손잡이를 끌어 재배치할 수 있으며, 창이 좁아지면 그룹 단위로 다음 줄에 배치됩니다. 클립보드, 이미지 크기 및 방향, 색상 및 사진 보정, 이미지 효과, 합성 및 내보내기는 각각 아이콘 메뉴에서 엽니다.

상태 표시줄 오른쪽에 축소, 보기 배율, 확대, 그리드 및 자석을 배치했습니다. 보기 배율과 그리드 메뉴는 버튼 위쪽으로 열립니다.

같은 메뉴의 **픽셀 격자**(Ctrl+Shift+G)는 400% 이상 확대했을 때 이미지의 1px 경계를 표시합니다. 표시 설정은 재실행 후에도 유지되며 작업용 그리드와 자석은 별도로 조절할 수 있습니다. [Paint.NET 픽셀 격자](https://paint.net/doc/latest/ViewMenu.html)

포인터를 이미지 위에 두면 상태 표시줄 오른쪽에 픽셀 좌표 **X·Y**가 표시됩니다. 이미지 왼쪽 위 픽셀이 `X 0, Y 0`이며 확대와 이동 후에도 이미지 기준으로 표시됩니다. CLI의 `sample INPUT X Y`에도 같은 좌표를 사용합니다. [Paint.NET 상태 표시줄](https://paint.net/doc/latest/StatusBar.html)

캔버스에서 Ctrl을 누르고 있는 동안 포인터 옆에 현재 도구의 옵션이 열립니다. Ctrl을 놓으면 임시 패널이 닫힙니다. 공간이 부족하면 패널이 포인터 위로 이동합니다. 패널 제목을 끌어 옮기거나 툴바의 **도구 옵션** 아이콘으로 열 수도 있습니다. 숫자는 단위 옆에 오른쪽 정렬하며 마우스 휠로 조절할 수 있습니다. 새 이미지를 만들 때는 별도 창에서 크기와 배경을 확정합니다. [Photoshop의 캔버스 상황별 작업 표시줄](https://helpx.adobe.com/uk/photoshop/desktop/get-started/learn-the-basics/boost-workflows-with-the-contextual-task-bar.html) · [Affinity의 상황별 툴바](https://www.affinity.studio/help/workspace-interface/)

크기 변경, 사진 보정, 레이어 속성, 허용 오차, 일괄 적용도 캔버스 옵션 패널에서 편집합니다. 값이 바뀌면 메인 캔버스가 갱신되며 Ctrl+Enter로 적용하고 Esc로 취소합니다. 마술봉과 채우기는 허용 오차 편집 중 캔버스를 클릭해 적용 지점을 미리 볼 수 있습니다. 일괄 적용 미리보기의 이전·다음 화살표로 결과를 넘겨 봅니다.

이미지 작업 메뉴의 **부드러운 흐림**과 **선명화**는 활성 래스터 레이어에 적용됩니다. 반경 1–64px과 선명화 강도 1–200%를 조절하면 캔버스에 미리 표시됩니다. `원본`을 켜서 비교할 수 있으며 선택 영역이 있으면 결과가 그 안에만 적용됩니다. CLI에서는 `blur:8` 또는 `sharpen:3,120`처럼 지정합니다. [Paint.NET 흐림 효과](https://paint.net/doc/latest/EffectsBlursMenu.html) · [Paint.NET 선명화](https://paint.net/doc/latest/EffectsPhotoMenu.html)

**포스터화**는 RGB 채널마다 색을 2–256단계로 줄입니다. 투명도를 유지하며 선택 영역이 있으면 그 안에만 적용합니다. 옵션에서 단계를 바꾸고 **원본**으로 비교할 수 있습니다. CLI에서는 `posterize:6`처럼 실행합니다. [GIMP 포스터화](https://docs.gimp.org/3.0/en/gimp-filter-posterize.html)

**흑백 임계값**은 지정한 밝기 범위 안을 흰색, 밖을 검정으로 바꿉니다. 옵션에서 최소·최대(0–255)를 조절하고 **원본**으로 비교할 수 있습니다. 선택 영역과 알파를 유지합니다. CLI에서는 `threshold:128` 또는 `threshold:80,200`으로 실행합니다. [GIMP 임계값](https://docs.gimp.org/3.0/en/gimp-tool-threshold.html)

**모자이크**는 캔버스의 왼쪽 위를 기준으로 2–128px 크기의 정사각형 블록을 만듭니다. 블록의 색은 알파로 가중 평균을 내며, 선택 영역이 있으면 블록 안의 선택된 픽셀만 계산하고 바꿉니다. 옵션의 **원본**으로 비교하고, CLI에서는 `pixelate:12`처럼 실행합니다. [GIMP 모자이크](https://docs.gimp.org/3.0/en/gimp-filter-pixelize.html)

**세피아**(Ctrl+Shift+E)는 따뜻한 갈색 톤을 입힙니다. 옵션에서 강도 0–100%를 조절하고 **원본**으로 비교할 수 있습니다. 알파를 보존하며 선택 영역이 있으면 그 안에만 적용합니다. CLI에서는 `sepia:60`처럼 실행합니다. [Paint.NET 세피아](https://paint.net/doc/latest/AdjustmentsMenu.html) · [W3C 색상 행렬](https://www.w3.org/TR/filter-effects-1/#sepiaEquivalent)

**색온도 및 색조**는 이미지 작업 메뉴에서 열고 캔버스에서 원본과 비교할 수 있습니다. 색온도를 올리면 따뜻해지고, 색조를 올리면 자홍색으로, 내리면 녹색으로 움직입니다. 두 값은 −100~100% 사이이며 활성 레이어의 선택 영역에 적용하고 투명도를 보존합니다. CLI 예시는 `white-balance:35,-12`입니다. [Paint.NET 색온도와 색조](https://paint.net/doc/latest/AdjustmentsMenu.html)

**노출**은 이미지 작업 메뉴에서 −4.0~+4.0 EV를 0.1 EV 단위로 조절합니다. 1 EV를 올리면 선형 밝기가 두 배가 됩니다. 메인 캔버스에서 원본과 비교하고, 선택 영역에만 적용할 수 있습니다. CLI 예시는 `exposure:-0.7`입니다.

**자동 레벨**은 활성 레이어의 명도 분포에서 양끝 1%를 제외해 검정점과 흰색점을 정합니다. 완전히 투명한 픽셀은 계산에서 제외하고 반투명 픽셀은 불투명도에 비례해 반영합니다. 선택 영역이 있으면 그 안에서 계산하고 적용합니다. 이미지 작업 메뉴에서 미리 본 뒤 적용하거나 CLI에서 `auto-level`로 실행할 수 있습니다.

**하이라이트·섀도**는 사진의 밝은 부분과 어두운 부분을 각각 −100~100%로 조절합니다. 양수는 밝게, 음수는 어둡게 하며 중간톤에 가까울수록 효과가 줄어듭니다. 이미지 작업 메뉴에서 원본과 비교하고 선택 영역에만 적용할 수 있습니다. CLI 예시는 `shadows-highlights:35,-20`입니다.

**비네트**는 사진 가장자리를 부드럽게 어둡게 합니다. 이미지 작업 메뉴에서 열고 캔버스를 클릭해 중심을 지정합니다. 두 중심 좌표는 왼쪽 위를 0%로 하는 캔버스 기준이며, 반경(0–99%)은 원래 밝기를 유지할 범위입니다. 강도는 0–100%로 조정하고 **원본**과 비교할 수 있습니다. 알파를 유지하며 선택 영역이 있으면 그 안에만 적용합니다. CLI 예시는 `vignette:50,45,55,40`입니다. [Paint.NET 비네트](https://paint.net/doc/latest/EffectsPhotoMenu.html) · [GIMP 비네트](https://docs.gimp.org/3.0/en/gimp-filter-vignette.html)

**알파 반전**(Ctrl+Alt+I)은 활성 레이어의 RGB를 유지하면서 알파를 `255 − 알파`로 바꿉니다. 선택 영역이 있으면 그 안에서만 반전합니다. RGB가 없는 빈 픽셀은 반전하면 불투명한 검정이 됩니다. CLI 명령은 `invert-alpha`입니다.

**색상을 알파로**는 활성 래스터 레이어에서 지정한 배경색을 투명하게 만들고, 가장자리 픽셀의 색과 투명도도 함께 보정합니다. 캔버스를 클릭해 레이어에서 배경색을 추출하거나, 견본을 클릭해 색상 선택기의 안 색을 사용합니다. 기본값은 흰색이며, 강도(0–100%)를 조절하고 **원본**과 비교할 수 있습니다. 선택 영역이 있으면 그 안에만 적용합니다. CLI에서는 `color-to-alpha:FFFFFF,80`처럼 실행합니다. [GIMP 색상을 알파로](https://docs.gimp.org/3.0/en/gimp-filter-color-to-alpha.html)

**Ctrl+F**는 마지막으로 적용한 래스터 효과를 같은 설정으로 현재 활성 레이어와 선택 영역에 반복합니다. 이미지 작업 메뉴에 효과 이름이 표시되며, 복사한 CLI 레시피에는 효과 명령과 값이 기록됩니다. CLI에서도 한 편집 명령이나 레시피 안에서 효과를 적용한 뒤 `repeat-effect`로 반복할 수 있습니다. [Paint.NET 마지막 효과 반복](https://paint.net/doc/latest/EffectsMenu.html)

선택 도구 메뉴의 **선택 픽셀을 잘라 새 레이어로**(Ctrl+Shift+J)는 활성 래스터 레이어의 선택 픽셀을 같은 위치의 새 레이어로 옮깁니다. 새 레이어는 원본 바로 위에 생기며, 마스크·혼합 모드·불투명도를 이어받습니다. 한 번에 실행 취소할 수 있습니다. CLI에서는 영역을 선택한 뒤 `layer-cut-selection:부분 이미지`로 실행합니다. [Photoshop의 Layer Via Cut](https://helpx.adobe.com/photoshop/desktop/create-manage-layers/create-layers-and-groups/create-layers-and-layer-groups.html)

선택 도구 메뉴의 **선택 넓히기**와 **선택 줄이기**는 1–256px 거리만큼 경계를 움직입니다. 바깥쪽 모서리는 둥글게 넓어지며 줄일 때는 캔버스 경계에서도 같은 거리를 뗍니다. 결과 경계는 캔버스에서 미리 보이고, 줄인 결과가 비게 되면 기존 선택을 유지합니다. CLI에서는 `select-grow:12`와 `select-shrink:4`로 실행합니다. [GIMP 선택 넓히기](https://testing.docs.gimp.org/en_GB/gimp-selection-grow.html) · [GIMP 선택 줄이기](https://docs.gimp.org/3.2/en/gimp-selection-shrink.html)

**테두리 선택**은 기존 선택의 경계에 1–256px 폭의 띠를 만듭니다. 짝수 폭은 경계 양쪽에 같은 폭으로 놓이고, 홀수 폭은 안쪽이 1px 더 넓습니다. 폭을 바꾸면 캔버스에 미리 보이며, 적용 후 채우기나 지우기로 가장자리만 편집할 수 있습니다. CLI 예시는 `select-border:8`입니다. [GIMP 테두리 선택](https://docs.gimp.org/3.2/en/gimp-selection-border.html)

**선택 모서리 둥글게**는 사각형의 가로와 세로를 유지하면서 반경 1–256px로 모서리를 다듬습니다. 사각형의 반경은 짧은 변의 절반까지 적용됩니다. 자유형 선택은 바깥쪽 모서리가 둥글어지고 가느다란 돌출부가 사라질 수 있습니다. 캔버스에서 미리 보고 적용할 수 있으며 CLI 예시는 `select-round:12`입니다.

**선택 구멍 채우기**는 닫힌 구멍을 선택에 포함합니다. 빈 픽셀이 상하좌우로 바깥과 이어져 있으면 그대로 남습니다. 선택 도구 메뉴에서 실행하거나 CLI에서 `select-fill-holes`를 사용합니다. [GIMP 선택 구멍 제거](https://docs.gimp.org/3.0/en/gimp-selection-flood.html)

**밝기 범위 선택**은 0–255 사이에서 최솟값과 최댓값을 포함한 범위를 실시간으로 표시합니다. 활성 레이어 또는 합성 이미지를 기준으로 삼고 완전히 투명한 픽셀은 제외합니다. 결합 방식으로 기존 선택과 더하거나 교차할 수 있습니다. CLI 예시 `select-luma:intersect:192,255,1`은 합성 이미지의 밝은 영역과 교차합니다.

마술봉과 채우기의 **허용 오차 직접 지정**에서 합성 기준과 전체 일치 스위치를 바로 바꿀 수 있습니다. 캔버스를 클릭해 샘플을 잡은 뒤 값이나 스위치를 바꾸면 미리보기가 갱신됩니다. 전체 일치를 켜면 떨어져 있는 같은 색도 포함됩니다.

레이어 썸네일을 Ctrl+클릭하면 유효 알파가 1 이상인 픽셀을 선택합니다. Ctrl+Shift는 추가, Ctrl+Alt는 빼기, Ctrl+Shift+Alt는 교차입니다. 레이어 톱니바퀴의 **선택 영역 → 알파로 선택**에서는 최소 알파 1–255와 결합 방식을 조절하며 결과를 미리 볼 수 있습니다. 레이어 마스크와 불투명도를 반영하고 숨긴 레이어에서도 쓸 수 있습니다. CLI에서는 `select-alpha:add:1` 또는 `select-alpha:replace:128`처럼 실행합니다. [Photoshop 레이어 썸네일 단축키](https://helpx.adobe.com/ph_en/photoshop/using/load-selections-layer-mask-boundaries.html)

레이어 톱니바퀴의 **선택 영역 → 레이어 외곽 선택**은 레이어를 감싸는 사각형을 선택합니다. 래스터는 원본 픽셀의 경계를, 벡터는 변형이 적용된 객체의 경계를 사용합니다. 마스크와 불투명도를 적용하기 전의 범위를 사용하므로 숨긴 레이어에서도 동작합니다. CLI에서는 `select-layer-bounds`로 실행합니다.

객체 선택 커서는 마스크와 불투명도가 적용된 픽셀을 기준으로 객체를 찾습니다. 윤곽선만 있는 도형의 빈 내부나 마스크로 가려진 위치에서는 아래 객체를 선택할 수 있습니다. CLI의 `pick-object INPUT X Y [RADIUS]`는 아래에서부터 센 레이어 번호를 반환합니다. 객체가 없으면 `null`입니다.

사각형·타원·올가미·마술봉으로 영역을 잡은 뒤 **V**를 눌러도 선택을 유지합니다. 같은 도구에서 선택 픽셀 또는 경계를 이동·확대·회전할 수 있습니다. 픽셀 변형에는 활성 래스터 레이어를 사용합니다. CLI에서는 선택 명령 뒤에 `pixels-transform`이나 `bounds-transform`을 실행합니다.

같은 메뉴의 **활성 레이어만 표시**와 **모든 레이어 표시**는 각 레이어의 표시 상태를 한 번에 바꿉니다. 실행 취소하면 변경 전의 표시 상태를 복원합니다. CLI에는 `layer-show-only`와 `layer-show-all`을 사용합니다.

선택 도구 메뉴의 **선택 픽셀을 새 레이어로 복사**(Ctrl+J)는 활성 래스터 레이어에서 선택한 픽셀을 같은 위치에 복사하고 바로 위에 새 레이어를 만듭니다. 레이어 마스크를 복사본의 알파에 반영합니다. Ctrl+J를 선택 영역 없이 누르면 활성 레이어를 복제합니다. CLI에서는 영역을 선택한 뒤 `layer-copy-selection:복사본`으로 실행합니다. [Photoshop의 선택 영역을 새 레이어로 복사](https://helpx.adobe.com/photoshop/desktop/create-manage-layers/create-layer-compositions/create-layers-and-groups.html)

레이어 톱니바퀴의 **마스크 → 마스크를 픽셀에 적용**은 활성 래스터 레이어의 마스크를 투명도로 확정합니다. 실행 취소하면 편집 가능한 마스크가 복원됩니다. CLI에서는 `mask-apply`로 실행합니다. 기존 프로젝트를 열 수 있으며, 새로 저장한 마스크 프로젝트는 0.7.15 이상에서 엽니다. [GIMP 마스크 적용](https://docs.gimp.org/fi/gimp-layer-mask-apply.html)

이미지 작업 메뉴의 **이미지 한 장으로 합치기**(Ctrl+Shift+F)는 현재 보이는 결과를 래스터 레이어 하나로 확정합니다. **합성본 만들고 원본 숨기기**는 같은 결과를 맨 위 레이어에 만들고, 원본 레이어와 객체를 숨긴 상태로 보존합니다. 두 작업 모두 실행 취소할 수 있습니다. CLI에서는 `layer-flatten`, `layer-stamp:합성본`으로 실행합니다. [Paint.NET 이미지 메뉴](https://paint.net/doc/latest/ImageMenu.html)

이미지 작업 메뉴에서 문서를 오른쪽 90°, 왼쪽 90°, 180° 회전할 수 있습니다. 모든 레이어와 마스크에 같은 회전을 적용하며 벡터 객체는 편집 가능한 상태로 유지합니다. CLI 명령은 `rotate90`, `rotate90-ccw`, `rotate180`입니다. [Paint.NET 이미지 회전](https://paint.net/doc/latest/ImageMenu.html)

같은 메뉴의 **각도 회전**에서는 캔버스 중심을 기준으로 −180°부터 180°까지 0.1° 단위로 회전합니다. 양수는 시계 방향입니다. 마우스 휠은 0.1°, Shift+휠은 1°씩 조절합니다. **캔버스 확장**을 켜면 회전한 전체 영역을 보존하고, 기본 회전은 최근접 픽셀을 사용합니다. 사진의 경계를 부드럽게 하려면 **고품질 보간**을 켭니다. 선택 영역의 회전 손잡이와 원래 크기의 이미지 객체 회전은 인접한 픽셀 색을 섞지 않습니다. 투명 여백은 그대로 미리 볼 수 있습니다. CLI에서는 `rotate:-2.5:clip:quality` 또는 `rotate:35:expand:nearest`처럼 실행합니다. [GIMP 회전과 캔버스 경계 처리](https://docs.gimp.org/3.2/en_GB/gimp-tools-transform.html)

레이어 패널의 **레이어** 탭에서 행을 끌면 삽입 위치가 표시됩니다. 목록 위아래에 머무르면 자동으로 스크롤되며 Esc로 끌기를 취소할 수 있습니다. **그룹 보기**에서는 위·아래 이동 버튼을 사용합니다. CLI의 `layer-move-to:3`은 활성 레이어를 아래에서 세 번째로 옮깁니다. [Paint.NET 레이어 순서 변경](https://paint.net/doc/latest/WorkingWithLayers.html)

## 패널과 색상 선택기

**S**로 사각형 선택을 시작합니다. **Shift+S**를 누를 때마다 사각형 선택 → 타원 선택 → 올가미 → 다각형 올가미 → 마술봉 순으로 순환합니다. **객체 삽입 → 새 이미지로 붙여넣기**는 클립보드 크기에 맞춰 새 탭을 만듭니다.

브러시(B), 연필(P), 지우개(E), 채우기(F), 그라데이션(G)에서 Alt를 누르고 있는 동안 스포이드로 전환합니다. 커서 오른쪽에는 현재 도구가 표시됩니다. 캔버스를 왼쪽 또는 오른쪽 버튼으로 클릭하면 같은 쪽 견본을 사용합니다. 복제 도장은 원본 픽셀을 복사하고 지우개는 투명도를 조절합니다. 브러시·연필·채우기·그라데이션·패턴 사용 직후 해당 견본의 색을 바꾸면 마지막 작업의 색이 바뀝니다. 색상판이나 색조·알파 막대를 드래그하면 캔버스에 색이 바로 표시됩니다. 채우기는 처음 찾은 영역을 그대로 사용합니다. 그라데이션·패턴·채우기는 마우스를 놓을 때 원본 해상도로 적용합니다. 실행 취소 한 번으로 작업 전 상태로 돌아갑니다.

색상 선택기 위쪽의 왼쪽 견본은 안 색, 오른쪽 견본은 밖 색입니다. 견본을 클릭하면 해당 색을 편집 대상으로 선택하고 **일반**, **채우기**, **그라데이션**, **패턴** 메뉴를 엽니다. 일반은 해당 색으로 브러시를 사용하고, 채우기는 클릭한 색 영역에 적용합니다. 그라데이션은 선택한 견본의 색에서 반대쪽 색으로 드래그합니다. 패턴은 선택 영역에 두 색을 반복하며, 선택 영역이 없으면 활성 래스터 레이어의 캔버스 전체에 적용합니다. Ctrl을 눌러 격자·사선·점무늬와 크기를 조절합니다. CLI 예시는 `pattern:checker:16:FF167B72:FF24384C:0,0`입니다.

**연필**(P)은 드래그한 경로를 따라 1px씩 그립니다. 왼쪽 클릭은 안 색, 오른쪽 클릭은 밖 색을 사용합니다. 선택 영역 안에서 픽셀의 색과 알파를 지정한 값으로 바꿉니다. CLI에서는 `pencil:80AAFFCC:2,2;10,9`처럼 실행합니다. [Paint.NET 연필](https://paint.net/doc/latest/Pencil.html)

**복제 도장**은 활성 래스터 레이어의 다른 위치에서 픽셀을 복사합니다. Ctrl+클릭하거나 도구 옵션의 **원본 지정**을 누르고 캔버스에서 원본을 찍은 뒤, 칠할 위치에서 드래그합니다. 획을 시작할 때의 원본 색과 투명도를 복사하며, 선택 영역이 있으면 대상 픽셀은 그 안에서만 바뀝니다. CLI 예시는 `clone:12:40,30:80,50;90,55`입니다. [Paint.NET 복제 도장](https://paint.net/doc/latest/CloneStamp.html)

복구하는 부분을 별도 레이어에 두려면 빈 래스터 레이어를 추가하고 복제 도장 옵션의 **합성 기준**을 켭니다. 보이는 레이어를 합성한 픽셀을 원본으로 읽고 활성 레이어에만 칠합니다. CLI에서는 `clone-merged:12:40,30:80,50;90,55`를 사용합니다. [Photoshop 복제 도장 샘플링](https://helpx.adobe.com/photoshop/desktop/repair-retouch/heal-clone/retouch-images-with-the-clone-stamp-tool.html)

**강도**는 0–100%로 조절합니다. 100%는 복제 원본의 색과 알파를 그대로 복사하고, 중간값에서는 원본과 획 시작 시점의 대상 픽셀을 섞습니다. 같은 획에서 한 픽셀을 여러 번 지나가도 강도는 한 번만 적용됩니다. CLI에서는 크기 뒤에 쉼표로 값을 붙입니다. `clone-merged:12,40:40,30:80,50;90,55`는 12px, 강도 40%로 복제합니다.

**경도**를 낮추면 복제 획의 중앙에서 가장자리로 갈수록 효과가 부드럽게 줄어듭니다. 한 획에서 경로가 겹치면 각 픽셀에 가장 강하게 닿은 값을 적용합니다. 기본값은 100%이며, CLI에서는 크기와 강도 뒤에 경도를 적습니다. `clone:40,75,25:40,30:80,50;90,55`는 40px, 강도 75%, 경도 25%입니다. [Paint.NET 복제 도장 경도](https://paint.net/doc/latest/CloneStamp.html)

레이어, 편집 히스토리, 색상 선택기는 각각 접거나 펼칠 수 있습니다. 캔버스 양옆의 구분선을 끌어 도킹 열의 폭을 조절합니다. 패널 제목을 끌거나 더블 클릭하면 분리됩니다. 떠 있는 창을 가장자리에 놓거나 패널 메뉴에서 방향을 고르면 다시 도킹됩니다. 패널 상태와 폭은 재실행 후 복원됩니다.

탐색기에서 이미지 파일을 레이어 패널에 끌어놓거나 **이미지를 레이어로 가져오기**에서 여러 파일을 선택할 수 있습니다. 현재 레이어 위에 각각 추가되며 한 번에 실행 취소할 수 있습니다. CLI에서는 한 `edit` 명령에 `layer-import:파일경로`를 파일마다 지정합니다. [Krita의 레이어 가져오기](https://docs.krita.org/en/reference_manual/main_menu/layers_menu.html)

색상 선택기는 상시 표시되며 F7로 접고 펼칩니다. F8은 레이어, F9는 히스토리의 표시를 전환합니다. **안 (In)**은 브러시·채우기·텍스트·도형 내부에, **밖 (Out)**은 선과 도형 외곽에 적용합니다. 색상판과 색조 막대에서 왼쪽 클릭은 항상 안 색, 오른쪽 클릭은 항상 밖 색을 바꿉니다. 각 견본 오른쪽의 알파 버튼을 누르면 세로 막대가 열립니다. 위쪽은 불투명(255), 아래쪽은 투명(0)입니다. 하단의 HEX, Red, Green, Blue, Alpha 입력란은 같은 줄에 있으며 선택된 견본을 편집합니다. 각 채널 범위는 0–255입니다. HEX에는 `#RRGGBB` 또는 `#AARRGGBB`를 입력합니다. 스포이드(K)는 클릭한 버튼에 해당하는 견본에 기록하고 X는 두 색을 맞바꿉니다. [Krita 도킹 패널](https://docs.krita.org/en/user_manual/getting_started/navigation.html) · [Affinity 색상 패널](https://www.affinity.studio/help/panels-clr-panel/)

## 텍스트와 도형

도형을 그리면서 Alt를 누르면 가로·세로가 1:1이 되며, 직선과 화살표는 드래그 방향에 따라 수평이나 수직으로 맞춰집니다. 직선과 화살표를 그리거나 선택하면 오른쪽 방향을 0°로 한 시계 방향 각도가 표시됩니다. 객체 선택 도구에서 Ctrl을 누르고 벡터 도형을 끌면 가까운 다른 도형의 기준점에 붙습니다. 직선과 화살표는 끝점, 사각형은 모서리, 타원과 둥근 사각형은 각 변의 중앙 방향에 있는 외곽점을 사용합니다. 맞물린 지점에 작은 고리가 표시됩니다.

CLI 예시는 `vector-add:constrain:shape:ellipse:aa:4:FF35AA99:20,20,84,55`와 `vector-snap-move:64,12,10`입니다. 붙이기 허용 거리는 문서 픽셀로 지정합니다.

**화살표**는 시작점에서 화살촉 위치까지 끌어 그리며 밖 색과 획 두께를 사용합니다. **강조 표시**는 지정한 사각형에 안 색을 입힙니다. 안 색이 완전히 불투명하면 약 38%의 불투명도로 표시하며, 그 외에는 색상 선택기에 지정한 알파를 씁니다. 두 도구 모두 편집 가능한 벡터 레이어를 만듭니다. CLI에서는 `vector-add:shape:arrow:aa:8:FF145462:40,80,280,80` 또는 `vector-add:shape:highlight:aa:1:60FFE050:40,80,280,120`으로 실행합니다. [Snagit 주석 도구](https://www.techsmith.com/snagit/features/)

**이미지 파일 삽입 → 이미지 객체로 배치**는 원본 픽셀을 프로젝트에 포함하고 캔버스 가운데에 놓습니다. 큰 이미지는 캔버스 안에 들도록 표시 크기만 줄입니다. 객체를 배치하면 이동·회전·크기 조절 핸들이 나타납니다. CLI에서는 `paste-file:object:center:사진.png`를 사용합니다. [Photoshop 이미지 배치](https://helpx.adobe.com/photoshop/desktop/create-open-import-images/import-files/place-a-file-in-photoshop.html)

텍스트를 편집할 때 첫 줄의 **글꼴** 메뉴에서 Windows에 설치된 글꼴을 고를 수 있습니다. 선택은 즉시 캔버스에 반영되고 텍스트 객체와 함께 저장됩니다. 저장한 글꼴이 없는 PC에서는 이름을 보존한 채 Segoe UI로 표시합니다. CLI의 `fw3imgedit fonts`로 이름을 확인하고 `vector-add:font:Consolas:text:aa:32:FFFFFFFF:20,30:Sample`처럼 사용합니다. [DirectWrite 글꼴 열거](https://learn.microsoft.com/en-us/windows/win32/directwrite/font-enumeration)

T를 누른 뒤 캔버스를 클릭하고 커서에 한글이나 여러 줄 텍스트를 바로 입력합니다. 적용·취소 버튼은 플로팅 옵션 패널의 오른쪽 위에 있습니다. Enter는 줄바꿈, Ctrl+Enter는 적용, Esc는 취소입니다. 서식과 좌표는 패널에서 바꾸며 편집 중에도 색상 선택기의 안·밖 색을 바꿀 수 있습니다. 숫자 입력란은 휠 한 칸마다 값이 1씩 바뀝니다. 그림자·네온·입체 음영은 강도 0–200%, 불투명도 0–100%를 지원합니다. 외곽선은 밖 색을 사용하며 두께 0px에서 꺼집니다. [DirectWrite 커서 배치](https://learn.microsoft.com/en-us/windows/win32/api/dwrite/nf-dwrite-idwritetextlayout-hittesttextposition)

O로 도형을 선택한 뒤 직선, 사각형, 타원, 둥근 사각형을 그립니다. 사각형, 타원, 둥근 사각형은 채운 형태도 고를 수 있습니다. V로 객체를 클릭하면 그 객체의 옵션이 즉시 열립니다. 텍스트 내용을 수정하려면 더블클릭하거나 패널의 편집 버튼을 누릅니다. 도형은 가로·세로 배율이 달라도 설정한 획 두께를 문서 픽셀 기준으로 유지합니다. Delete로 객체를 삭제하고 Ctrl+Z로 되돌릴 수 있습니다. [Direct2D 도형 변형](https://learn.microsoft.com/en-us/windows/win32/direct2d/how-to-transform-a-geometry)

**둥근 사각형**의 반경은 캔버스 옵션에서 휠이나 숫자 입력으로 조절합니다. 실제 모서리는 짧은 변의 절반까지 둥글어집니다. 반경은 벡터 속성으로 저장되며, 채운 형태는 안 색을 내부에, 밖 색을 외곽에 사용합니다. CLI 예시는 `vector-add:shape:round-rect-fill:aa:4:FF22AA99:8,8,80,48,12:FF144455`입니다. [Paint.NET 도형 모서리 반경](https://paint.net/doc/latest/ShapeTools.html)

도형을 선택하고 캔버스 옵션의 **실선** 메뉴에서 파선, 점선, 일점쇄선, 이점쇄선으로 바꿀 수 있습니다. 직선과 화살표는 시작점과 끝점에 삼각형, 열린 화살촉, 오목 화살촉, 마름모, 타원을 각각 지정합니다. 아래 CLI 예시는 일점쇄선의 시작점에 마름모, 끝점에 삼각형을 붙입니다. [Microsoft PowerPoint 선 끝점 옵션](https://learn.microsoft.com/en-us/office/vba/api/powerpoint.lineformat)

```text
vector-add:ink-style:0,100,100,default,3,4,1:shape:line:aa:6:FF145462:40,80,280,80
```

텍스트와 도형의 **효과** 메뉴에서 계단형 네온과 연속형 네온을 선택합니다. 색상 견본을 눌러 독립 색상 선택기를 열거나 효과 기본색으로 되돌릴 수 있습니다. 효과 강도는 번짐 폭이나 음영 거리, 효과 불투명도는 합성할 때 사용하는 알파를 조절합니다.

채운 도형의 **외곽선** 스위치는 그리기 전 도구 옵션과 기존 객체의 캔버스 옵션에 있습니다. 끈 상태에서도 외곽선 색이 저장되어 다시 켜면 복원됩니다. CLI에서 외곽선 색을 적고 끝에 `,0`을 붙이면 같은 상태로 저장합니다. [Paint.NET 도형 채우기 모드](https://paint.net/doc/latest/ShapeTools.html)

새 텍스트 레이어에는 `텍스트 : Oh, My God`처럼 내용을 표시합니다. 내용이 15자를 넘으면 앞 12자와 `...`를 표시합니다. 도형은 `사각형 1`, `원 1`, `직선 1`처럼 종류마다 번호를 붙입니다. 레이어 이름을 직접 바꾼 경우 편집 후에도 그 이름을 사용합니다.

텍스트와 도형은 객체마다 별도의 벡터 레이어에 저장합니다. 레이어를 더블 클릭하거나 F2를 누르면 텍스트 내용, 크기, 좌표, 외곽선 설정을 수정할 수 있습니다. 기존 객체에 안·밖 색을 쓰려면 색상 선택기에서 색을 고른 뒤 레이어 톱니바퀴의 **현재 팔레트 색 적용**을 선택합니다. 이동·회전·반전·크기 변경 후에도 벡터 속성이 남습니다. 브러시나 지우개로 직접 편집하려면 벡터 메뉴에서 **래스터화**를 선택합니다. 레이어 병합과 비직사각형 선택으로 자르기를 하려면 해당 벡터를 먼저 래스터화합니다. [Krita 벡터 레이어](https://docs.krita.org/en/reference_manual/layers_and_masks/vector_layers.html) · [DirectWrite와 Direct2D 텍스트](https://learn.microsoft.com/en-us/windows/win32/direct2d/direct2d-and-directwrite)

## 채우기, 그라디언트, 그리드

그라디언트를 끄는 동안 캔버스에서 결과를 볼 수 있습니다. 미리보기에는 선택의 모양, 활성 레이어의 마스크와 불투명도, 다른 레이어와의 합성이 반영됩니다. 마우스를 놓으면 미리보기를 유지한 채 전체 해상도로 적용합니다.

- **F**는 채우기입니다. 연결된 영역과 일치하는 색 전체, 활성 레이어 또는 합성 이미지 샘플, 허용 오차를 선택할 수 있습니다. Shift+클릭은 일치하는 색 전체에 적용합니다. **Shift+Backspace**는 선택 영역을 안 색으로 채웁니다. 선택이 없으면 활성 레이어 전체에 적용합니다. [Paint.NET 채우기](https://paint.net/doc/latest/PaintBucket.html)
- **G**는 그라데이션입니다. 안 색에서 밖 색 또는 투명까지 선형·방사형으로 채웁니다. 드래그한 시작점과 끝점이 길이 또는 반경을 정합니다. [Paint.NET 도구 옵션](https://paint.net/doc/latest/Toolbar.html)
- 상태 표시줄의 **그리드** 아이콘에서 표시와 스냅을 각각 전환하고 4–256px 간격을 고릅니다. 스냅은 도형, 텍스트 배치, 사각형·타원 선택 및 드래그 이동에 적용됩니다. 그리드는 작업 화면에만 표시됩니다. [Affinity 그리드](https://www.affinity.studio/help/design-aids-grids/) · [Affinity 스냅](https://www.affinity.studio/help/design-aids-snapping/)

## 새 이미지와 크기 변경

**자르기**(C)에서 캔버스를 끌어 영역을 잡습니다. 바깥이 어두워지고, 영역 안쪽을 끌어 이동하거나 모서리와 변의 핸들로 크기를 바꿀 수 있습니다. 자르기 패널에서 **자유 비율**, 1:1, 4:5, 5:4, 3:2, 2:3, 16:9, 9:16을 고를 수 있습니다. 고정 비율은 새 영역을 그리거나 크기를 바꿀 때도 유지됩니다. Enter 또는 적용 버튼으로 자르고 Esc로 미리보기를 취소합니다. CLI에서는 `crop:X,Y,WIDTH,HEIGHT`를 사용합니다. [Photoshop 자르기 비율](https://helpx.adobe.com/in/photoshop/desktop/crop-resize-transform/crop-straighten/crop-tool-options.html)

**투명 여백 자르기**는 합성 이미지에서 보이는 픽셀의 경계를 사용합니다. 벡터는 편집 가능한 상태로 유지됩니다. 여백이 없으면 현재 문서와 선택이 유지됩니다. CLI 명령은 `trim`입니다.

첫째 줄 왼쪽에 너비·높이 입력란과 프리셋을 배치합니다. 새 이미지는 마지막으로 만든 캔버스 크기와 배경 설정을 불러옵니다. 크기 변경에서 **비율 유지**를 켜면 한쪽 치수에 맞춰 다른 쪽을 계산합니다. 원본과 비율이 다른 프리셋을 고르면 비율 고정을 풉니다.

**캔버스 크기 변경**에서 치수와 기준점을 바꾸면 캔버스의 경계가 이동합니다. 픽셀의 크기를 유지하며, 넓힌 여백은 투명하게 표시합니다. 줄인 범위 밖의 래스터 픽셀은 잘립니다. 텍스트·도형·이미지 객체는 편집 가능한 상태를 유지합니다. CLI 예시는 `canvas:1920x1080:bottom-right`입니다. [Paint.NET 이미지 메뉴](https://paint.net/doc/latest/ImageMenu.html)

## 레이어와 프로젝트

단색으로 채워진 래스터 블록은 색상과 알파를 한 번만 저장합니다. 기존 `.fw3edit` 프로젝트를 열 수 있으며, 픽셀을 포함해 새로 저장한 프로젝트는 0.8.16 이상에서 엽니다.

레이어 속성을 열면 첫째 줄에서 이름과 혼합 모드를, 둘째 줄에서 불투명도와 표시 여부를 조절할 수 있습니다.

레이어 톱니바퀴의 **변형 및 정렬**에서 선택한 레이어를 캔버스 중심 기준으로 좌우·상하 뒤집거나 180° 회전할 수 있습니다. 마스크도 함께 움직이며 텍스트·도형·이미지 객체는 계속 편집할 수 있습니다. CLI에서는 `layer-flip-x`, `layer-flip-y`, `layer-rotate-180`으로 실행합니다. [Paint.NET 레이어 메뉴](https://paint.net/doc/latest/LayersMenu.html)

같은 메뉴의 **캔버스에 정렬**에서 활성 레이어를 각 가장자리와 가로·세로 가운데에 맞춥니다. 영역을 선택하면 메뉴가 **선택 영역에 정렬**로 바뀌고 선택 경계의 사각형을 기준으로 삼습니다. 마스크도 함께 이동하며, 벡터는 변형 핸들의 외곽을 기준으로 정렬하고 계속 편집할 수 있습니다. CLI 예시는 `layer-align:bottom`과 `layer-align:center`입니다. [GIMP 정렬 기준](https://docs.gimp.org/3.0/en/gimp-tool-align.html) · [Photoshop 가장자리 및 가운데 정렬](https://helpx.adobe.com/photoshop/desktop/create-manage-layers/create-layer-compositions/align-content-of-layers-and-groups.html)

오른쪽 **레이어** 패널에서 레이어를 추가하거나 다른 이미지를 가져옵니다. 이미지 가져오기는 원본 비율을 유지해 중앙에 놓고 캔버스 밖 픽셀을 잘라냅니다. 행의 눈 아이콘으로 표시를 전환하고, 레이어 톱니바퀴에서 이름·불투명도·혼합 모드를 바꿉니다. 일반, 곱하기, 스크린, 오버레이, 어둡게, 밝게, 차이, 제외, 하드 라이트, 더하기, 색상 닷지, 색상 번을 지원합니다. 캔버스에서 합성 결과를 보면서 모드를 고를 수 있습니다. 히스토리에서 레이어·픽셀 작업과 선택을 되돌리거나 다시 실행할 수 있습니다. [Paint.NET 혼합 모드](https://paint.net/doc/latest/BlendModes.html) · [W3C 합성 및 혼합](https://www.w3.org/TR/compositing-1/)

**그룹 보기** 탭은 텍스트 벡터, 도형 벡터, 래스터를 자동으로 모아 표시합니다. 그룹 제목을 클릭하거나 키보드에서 Space를 눌러 접고 펼칩니다. 화상 합성에는 기존 레이어 순서를 사용합니다.

프로젝트 형식은 **.fw3edit**입니다. 레이어 순서와 픽셀, 이름, 표시, 불투명도, 혼합 모드, 잠금, 활성 레이어를 무손실로 저장합니다. 레이어 패널의 설정 메뉴에서 잠그거나 풀 수 있습니다. 잠금은 픽셀·객체·마스크 편집, 삭제, 병합을 막습니다. 복제한 레이어는 편집할 수 있습니다. CLI에서 `layer-lock:1`로 잠그고 `layer-lock:0`으로 풉니다. 메뉴의 **합성 이미지 내보내기** 또는 Ctrl+Alt+S는 보이는 레이어를 합쳐 PNG·JPEG·BMP·TIFF로 저장합니다. 일반 이미지에서 단일 배경만 편집한 경우 Ctrl+S로 원본 형식을 저장할 수 있습니다. 레이어 작업은 Ctrl+Shift+S에서 별도 프로젝트로 저장할 수도 있습니다.

아래 레이어와 병합은 표시 중이고 잠금이 풀린 래스터 레이어 두 장에 적용합니다. 곱하기·스크린 등 혼합 모드도 더 아래의 보이는 레이어가 병합에 영향을 주지 않으면 사용할 수 있습니다. 바로 아래의 일반 레이어가 혼합이 일어나는 픽셀에서 배경을 완전히 가리는 경우도 포함하며, 레이어 마스크가 만든 투명 영역을 반영합니다. 캔버스는 최대 한 변 16,384px 및 전체 64 Mi픽셀입니다. 프로젝트는 최대 64개 레이어와 래스터·마스크 데이터 합계 1 GiB를 지원합니다.

## 선택과 색상

선택 도구에서 Ctrl은 포인터 옆에 `+`, Alt는 `−`, 둘을 함께 누르면 `∩`로 표시됩니다. 영역을 그리는 동안에는 시작할 때 정한 결합 방식이 표시됩니다.

**이전 선택 다시 선택**(Ctrl+Shift+D)은 마지막으로 해제한 픽셀 선택을 복원합니다. 불규칙한 모양과 내부 구멍도 그대로 돌아오며, 그 사이에 칠하거나 적용한 효과는 유지됩니다. 문서 자체를 회전·자르기·크기 변경하면 저장된 선택이 초기화됩니다. CLI에서는 같은 편집 작업이나 레시피 안에서 `select-clear`로 해제하고 `select-reselect`로 복원합니다. [Photoshop 선택 다시 불러오기](https://helpx.adobe.com/vn_vi/photoshop/using/making-selections.html)

- **다각형 올가미**(Shift+L)는 클릭한 꼭짓점을 직선으로 연결합니다. Shift를 누르면 다음 변이 45° 단위로 맞춰집니다. 시작점을 클릭하거나 더블클릭 또는 Enter로 닫고, Backspace로 마지막 점을 지우거나 Esc로 취소합니다. 첫 점을 찍을 때 Ctrl·Alt로 선택 결합 방식을 지정할 수 있습니다. CLI 예시는 `select-lasso:replace:10,10;200,20;140,150;40,90`입니다. [Photoshop 다각형 올가미](https://helpx.adobe.com/uk/photoshop/desktop/make-selections/freehand-selections/draw-straight-edged-segments-of-a-selection-border.html)

- **사각형, 타원, 올가미, 마술봉**을 사용할 수 있습니다. 선택 아이콘 메뉴에서 바꾸기·더하기·빼기·교차·대칭 차집합을 고를 수 있습니다. Ctrl은 더하기, Alt는 빼기, Ctrl+Alt는 교차입니다. Shift로 정사각형·정원을 만들 수 있습니다.
- 마술봉은 연결된 픽셀 또는 이미지 전체에서 비슷한 색을 찾습니다. 마술봉 옵션에서 허용 오차와 샘플 대상을 고르거나 Shift를 누른 채 클릭해 전체를 검색할 수 있습니다. 비교에는 픽셀의 알파를 반영합니다.
- 브러시·지우개·흑백·반전·Delete는 선택 안에서만 작동합니다. 비직사각형으로 자르면 사각형 경계 안에서 선택 밖 픽셀은 투명해집니다. **M**을 누르고 드래그하거나 방향키로 선택 픽셀과 선택 경계를 함께 이동합니다. 선택이 없으면 활성 레이어를 이동합니다. Shift+방향키는 10픽셀씩 이동합니다.
- **K**는 스포이드입니다. 활성 레이어와 합성 이미지 중 선택할 수 있고 1×1, 3×3, 5×5를 샘플링합니다. 브러시를 쓸 때 Ctrl을 누른 채 클릭하면 도구를 전환하지 않고 색을 뽑습니다. 상태 표시줄에 색상과 알파가 있는 8자리 ARGB 값이 표시됩니다.

## 객체와 선택 영역 변형

- **V**를 누른 뒤 캔버스의 벡터 객체를 클릭합니다. 겹친 위치에서는 클릭 지점의 가장 위에 보이는 객체를 선택합니다. 안쪽을 끌어 이동하고, 사각 핸들로 크기를 바꾸며, 원형 핸들로 회전합니다. **Ctrl+T**로 활성 벡터 또는 현재 픽셀 선택의 변형 핸들을 열 수 있습니다.
- 선택 도구로 영역을 잡으면 같은 핸들이 나타납니다. 옵션 막대에서 **픽셀** 또는 **경계**를 고릅니다. 드래그하는 동안 객체나 선택 픽셀이 핸들과 함께 움직이며 레이어 순서도 유지됩니다. 경계 모드에서는 선택 마스크만 움직입니다. 마우스를 놓으면 변형을 확정합니다. 벡터는 편집 가능한 상태를 유지합니다. 크기 조절에는 기본으로 투명도를 고려한 보간을 적용합니다. 픽셀 아트에는 변형 메뉴에서 **크기 조절 시 고품질 픽셀 보간**을 끌 수 있습니다.
- **Shift**로 이동 축을 고정하거나, 비율을 유지하며 크기를 조절하거나, 15° 단위로 회전합니다. **Alt**는 크기를 중심 기준으로 바꾸고 **Ctrl**은 드래그하는 동안 그리드 스냅을 해제합니다. **Esc**는 진행 중인 변형을 취소합니다. 선택 테두리는 검은 실선 위로 흰 점선이 움직이며, 창이 비활성화되면 멈춥니다. [Affinity 이동 도구](https://www.affinity.studio/help/tools-tools-move/) · [Photoshop 회전](https://helpx.adobe.com/photoshop/desktop/create-manage-layers/transform-manipulate-reshape/rotate-a-layer.html) · [Photoshop 스냅](https://helpx.adobe.com/photoshop/desktop/create-masks/layer-masks/position-elements-with-snapping.html)

## 클립보드, 사진 보정, 마스크

- **Ctrl+C / Ctrl+X**로 활성 레이어의 픽셀을 복사하거나 잘라냅니다. **Ctrl+V**와 **Ctrl+Shift+V**는 열린 문서의 새 래스터 레이어에 붙여넣어 아래의 픽셀을 보존합니다. 선택이 있으면 해당 영역과 투명도를 사용하며, **Ctrl+Alt+C**는 보이는 레이어를 합성해 복사합니다. [Windows 비트맵 클립보드 형식](https://learn.microsoft.com/en-us/windows/win32/dataxchg/standard-clipboard-formats)
- **객체 삽입**에서 **레이어로 붙여넣기** 또는 **객체로 붙여넣기**를 고릅니다. 이미지 객체는 원본 픽셀과 변형을 프로젝트에 포함하고, 객체 선택 도구에서 다시 이동·회전·크기 조절할 수 있습니다. 픽셀을 브러시로 수정하려면 레이어 메뉴에서 **래스터화**합니다. CLI에서는 `paste-file:object:X,Y:PATH`로 같은 객체를 삽입합니다.
- 이미지 메뉴의 **사진 보정**에서 밝기, 대비, 색조, 채도, 검정점, 흰색점을 조절합니다. 선택 영역 또는 활성 래스터 레이어에 적용하며 **원본** 스위치로 캔버스에서 결과와 비교할 수 있습니다. **크기 변경**에서 고품질 보간을 끄면 최근접 보간을 사용합니다.
- 레이어 톱니바퀴의 **마스크 → 선택으로 마스크 만들기**는 선택 밖을 숨기고, 선택이 없으면 모두 표시하는 마스크를 추가합니다. **마스크 브러시 전환**을 켜면 **B**로 드러내고 **E**로 숨깁니다. 마스크 반전·제거와 실행 취소를 지원하며 마스크는 프로젝트에 저장됩니다. 도형과 텍스트는 마스크를 씌운 상태에서도 벡터로 편집할 수 있습니다.
- **가장자리 부드럽게**는 마스크 전체의 경계에 반경 0–64px로 투명도 전환을 만듭니다. 옵션에서 원본과 비교하고 적용하며, 레이어 픽셀과 벡터 객체는 유지됩니다. CLI 예시는 `mask-feather:12`입니다.
- **마스크 속성**에서 마스크 농도를 0–100%로 조절하거나 마스크를 잠시 끌 수 있습니다. 마스크 픽셀과 설정은 프로젝트에 저장됩니다. CLI 예시 `mask-properties:50,1`은 농도 50%로 켜고, `mask-properties:50,0`은 농도를 저장한 채 끕니다.
- **마스크만 보기**는 레이어 마스크의 저장된 값을 불투명한 회색조로 표시합니다. Esc로 합성 화면에 돌아옵니다. **마스크 내보내기**는 동일한 값을 PNG·BMP·TIFF로 저장합니다. CLI 예시는 `fw3imgedit extract 작업.fw3edit 마스크.png mask`이며, 뒤에 선택 명령을 붙이면 영역을 지정할 수 있습니다.
- **밝기로 가져오기**는 흰색을 표시하고 검은색을 숨기며 입력의 투명도도 반영합니다. **알파로 가져오기**는 입력의 알파 채널을 그대로 사용합니다. 크기가 다르면 문서의 가로·세로에 맞추며 새 마스크는 농도 100%로 켭니다. CLI 명령은 `mask-import:luma:파일`과 `mask-import:alpha:파일`입니다.
- 저장되지 않은 변경이 12초 이상 유휴 상태에 들어가면 백그라운드에서 내 문서의 `FW3 Data\FW3 ImageEdit\복구`에 스냅숏을 작성합니다. 재실행하거나 설정 메뉴의 **복구본 목록**을 선택해 이어서 작업할 수 있습니다.
- 최근 복구본이 손상되었으면 그 이전의 복구본을 최신순으로 확인합니다. CLI에서 `fw3imgedit recover "복구 폴더" "되살린 이미지.fw3edit"`로 사용 가능한 복구본을 새 파일에 복사할 수 있습니다. 다른 실행 중인 인스턴스가 관리하는 복구본은 건너뜁니다.

## CLI와 편집 레시피

### 드로잉 쇼 파일

B로 브러시를 선택하고 Ctrl 옵션의 원형 메뉴에서 원형, 잉크펜, 붓글씨, 납작붓, 에어브러시, 마른붓, 혼색붓 중 하나를 고릅니다. 종류를 바꾸면 크기와 색은 유지하고 나머지 붓 설정은 해당 종류의 기본값으로 바뀝니다. 붓글씨와 납작붓은 기울어진 타원형 붓촉을 사용합니다. 에어브러시는 부드럽고 옅게 칠하며 제자리에서 색을 누적하지 않습니다.

**끝 가늘게**는 마우스를 놓을 때 마지막 구간을 줄입니다. 0%에서 끄며 값이 높을수록 긴 구간에 적용됩니다. 점 찍기에는 적용하지 않습니다. **혼색**은 획을 시작하기 전 활성 레이어의 색을 묻혀 섞고 **붓결**은 진행 방향에 가는 결을 남깁니다. 세 항목 모두 0–100%입니다. CLI 예시 `taper:91:stroke:32,100,100,ink,0,12:232832:30,30;100,90;230,125`에서 ink는 붓글씨, flat은 납작붓, smooth는 원형이며 뒤의 두 수가 혼색과 붓결입니다.

브러시는 1~1024px를 지원합니다. 브러시 옵션의 **속도 감도**를 높이면 빠르게 움직일 때 획이 가늘어집니다. 0%에서 고정 크기로 돌아갑니다. 굵기가 변하는 획에는 외곽선 부드럽게 처리를 적용합니다. 레시피에 위치별 지름을 기록하면 같은 굵기로 재생할 수 있습니다.

드로잉 쇼에서 `camera:2160,1450,1050,800`은 800ms 동안 중심을 (2160,1450)으로 이동하면서 원본 세로 1050px가 보이도록 확대합니다. `camera:fit,900`은 900ms에 걸쳐 화면에 맞춥니다. 카메라는 재생 화면에만 적용되며 내보낸 이미지의 픽셀과 획 수는 유지됩니다.

```text
camera:2160,1450,1050,800
stroke:82,100,95,smooth:232047:1960,1430,2;2100,1360,82;2370,1450,4
camera:fit,900
```

`fw3imgedit preview INPUT WIDTH HEIGHT`는 창을 띄우지 않고 프로젝트의 합성 결과 또는 드로잉 쇼의 완성 화면을 출력합니다. 두 변의 상한은 각각 1~2048픽셀입니다. 가로세로 비율을 유지하고 원본보다 확대하지 않습니다. 표준 출력은 ImageView와 같은 FWP1 바이너리 형식이며, Search가 이 결과를 바로 표시합니다. [픽셀 형식과 헤더](../FW3%20UI_Core/Fw3PreviewWire.hpp)

탐색기에서 **.fw3show** 파일을 더블클릭하거나 ImageEdit에서 열면 그리기 순서대로 자동 재생합니다. 스페이스바로 일시 정지와 재개를 전환하고 End로 완성 화면으로 이동합니다. 재생 후에는 완성된 그림을 편집할 수 있습니다. 그림을 저장할 때는 원본 쇼와 별개의 파일을 선택합니다.

새 캔버스에서 그린 후 **설정 → 드로잉 쇼 저장**을 선택하면 현재 단계까지의 작업과 재생 간격을 함께 저장합니다. 버전 1은 단일 캔버스의 브러시, 연필, 복제, 지우개, 선택, 채우기, 그라데이션, 래스터 도형과 텍스트를 지원합니다. 외부 파일 참조, 레이어 조작, 벡터 객체 및 필터 명령은 지원하지 않습니다.

UTF-8 첫 줄은 `FW3SHOW 1 WIDTH HEIGHT AARRGGBB INTERVAL_MS`입니다. 그 뒤에는 한 줄에 그리기 명령을 하나씩 기록합니다. 간격은 0~5000ms이며 선택만 바꾸는 명령에는 대기하지 않습니다. 파일당 최대 16MiB, 100,000개 명령까지 지원합니다.

```powershell
.\fw3imgedit.exe show-create 2400 2400 FFFFFF Stella.fw3show Stella.recipe 180
.\fw3imgedit.exe info Stella.fw3show
.\fw3imgedit.exe preview Stella.fw3show 640 480
.\fw3imgedit.exe export Stella.fw3show Stella.png
```

**실시간 드로잉**은 `new`와 `edit`에서 출력 파일명 바로 뒤에 `--live 180`을 지정합니다. 별도 ImageEdit 창에 합성 결과가 표시되고 저장이 끝나면 같은 창에서 결과 파일을 엽니다. 미리보기 창을 닫아도 CLI는 계속 작업합니다. 간격은 0~5000밀리초이며 0이면 추가 대기 없이 진행합니다. 선택 영역만 바꾸는 `select-` 명령은 건너뛰고 그 다음 그리기 결과를 표시합니다. 이 옵션을 생략하면 창을 띄우지 않습니다.

```powershell
.\fw3imgedit.exe new 2400 2400 FFFFFF Stella.png --live 180 --recipe Stella.recipe
```

**합성 이미지 내보내기**의 JPEG 옵션은 **화질**과 **투명 영역 배경**을 제공합니다. 배경은 흰색, 검정 또는 색상 선택기의 안·밖 색을 사용할 수 있습니다. 기본값은 화질 92%와 흰색이며, 마지막으로 성공한 JPEG 내보내기 설정을 기억합니다. CLI의 `edit`, `new`, `extract`는 JPEG 출력 시 `--jpeg-quality 75 --jpeg-background 224466`처럼 화질과 RGB 배경색을 받습니다. [Windows JPEG 인코더 옵션](https://learn.microsoft.com/en-us/windows/win32/wic/jpeg-format-overview)

설정 메뉴의 **CLI 레시피 복사** 또는 Ctrl+Shift+C로 현재 편집을 PowerShell 스크립트로 복사합니다. 실행 취소한 단계는 제외됩니다. 레이어 전환과 선택도 함께 기록되어 작업을 다른 이미지에서 다시 실행할 수 있습니다. 픽셀 위치를 기록한 작업은 원본 픽셀 좌표를 사용합니다. 가져온 레이어에는 해당 파일이 재생 시 필요합니다.

**합성 및 내보내기** 메뉴의 **현재 편집 일괄 적용**에서 원본 폴더, 출력 폴더와 형식을 고릅니다. 평소 열 수 있는 이미지와 프로젝트를 처리하며 최대 세 장을 미리 볼 수 있습니다. PNG가 기본이고 JPEG, BMP, TIFF, FW3 프로젝트도 선택할 수 있습니다. FW3 프로젝트 출력은 레이어와 벡터를 보존합니다. 편집 이력이 비어 있으면 파일 형식만 변환합니다. 출력명은 `사진.jpg.png`처럼 원본 확장자를 포함합니다. 같은 이름의 출력은 보존하고 다른 파일은 계속 처리합니다.

```powershell
.\fw3imgedit.exe --help
.\fw3imgedit.exe new 960 640 00000000 '.\작업.fw3edit' 'layer-add:스케치' 'stroke:16:FF167B72:40,40;600,360'
.\fw3imgedit.exe layers '.\작업.fw3edit'
.\fw3imgedit.exe preview '.\작업.fw3edit' 640 480
.\fw3imgedit.exe sample '.\작업.fw3edit' 40 40 1 2
.\fw3imgedit.exe edit '.\작업.fw3edit' '.\결과.png' 'layer-opacity:80'
.\fw3imgedit.exe edit '.\작업.fw3edit' '.\이동.fw3edit' 'select-ellipse:replace:10,10,360,280' 'move:24,0'
.\fw3imgedit.exe edit '.\작업.fw3edit' '.\타이틀.fw3edit' 'shape:ellipse-fill:aa:1:80EDAD65:30,40,260,240' 'text:aa:36:FFF2F8F7:280,64:한글\nFW3'
.\fw3imgedit.exe edit '.\작업.fw3edit' '.\벡터.fw3edit' 'vector-add:shape:rect-fill:aa:4:FFFFB722:30,40,260,240:FF274568' 'vector-add:text:aa:36:FFF2F8F7:280,64:한글'
.\fw3imgedit.exe edit '.\벡터.fw3edit' '.\편집.fw3edit' 'vector-edit:text:aa:48:FFF2F8F7:280,64:편집된 제목'
.\fw3imgedit.exe edit '.\벡터.fw3edit' '.\이동.fw3edit' 'vector-transform:1,0,0,1,32,24'
.\fw3imgedit.exe edit '.\벡터.fw3edit' '.\네온.fw3edit' 'vector-edit:styled-text:aa:52:FFD7FFF1:280,64:2,1,2,FFFF2462,2,140,65:빛나는 제목'
.\fw3imgedit.exe edit '.\작업.fw3edit' '.\마스크.fw3edit' 'select-rect:replace:10,10,120,80' 'mask-set'
.\fw3imgedit.exe edit '.\사진.png' '.\보정.png' 'adjust:10,8,0,-5,6,250' 'resize:1280x720:quality'
.\fw3imgedit.exe extract '.\작업.fw3edit' '.\선택.png' merged 'select-ellipse:replace:10,10,360,280'
.\fw3imgedit.exe batch '.\원본' '.\출력' '.\레시피.txt' --format jpeg --jpeg-quality 90
```

`vector-transform`, `pixels-transform`, `bounds-transform`의 여섯 값은 `A,B,C,D,X,Y` 순서입니다. 좌표 `(x,y)`는 `(A*x+C*y+X, B*x+D*y+Y)`로 이동합니다. 픽셀이나 경계 변형 전에는 `select-rect` 등으로 영역을 지정합니다.

객체 선택 도구(V)에서 **Alt**를 누른 채 텍스트·도형·이미지 객체의 본체를 끌면 원본 위에 복제본이 만들어집니다. 끄는 동안 원본과 복제본을 동시에 확인할 수 있고, 복제와 이동을 한 번에 실행 취소할 수 있습니다. CLI에서는 `vector-duplicate:1,0,0,1,32,24`처럼 실행합니다. [Illustrator의 객체 복제 동작](https://helpx.adobe.com/illustrator/desktop/manage-objects/edit-objects/duplicate-objects.html)

레이어 번호는 아래에서 위로 1부터 셉니다. 레시피는 UTF-8에서 한 줄당 한 명령으로 읽습니다. 결과는 표준 출력의 JSON입니다. 처리 실패는 종료 코드 1, 인자 오류는 2입니다. 출력은 임시 파일에 쓴 뒤 성공하면 교체합니다.

## 조사와 구현

| 참고 프로젝트 | 확인하고 반영한 설계 |
| --- | --- |
| Paint.NET | 캔버스와 레이어·히스토리를 분리하고 도구별 모드를 제공합니다. 네 가지 선택 도구, 선택 방식, 레이어 또는 합성 이미지 샘플링을 확인했습니다. [메인 창](https://paint.net/doc/latest/MainWindow.html) · [레이어](https://paint.net/doc/latest/WorkingWithLayers.html) · [선택 도구](https://paint.net/doc/latest/SelectionTools.html) · [마술봉](https://paint.net/doc/latest/MagicWand.html) |
| Pinta | 공개 코드에서 마술봉·스포이드·선택 도구가 각각 설정과 문서 상태를 어떻게 다루는지 살펴봤습니다. GUI와 CLI가 동일한 C++ 선택·샘플링 엔진을 사용하도록 했습니다. [마술봉 소스](https://github.com/PintaProject/Pinta/blob/master/Pinta.Tools/Tools/MagicWandTool.cs) · [스포이드 소스](https://github.com/PintaProject/Pinta/blob/master/Pinta.Tools/Tools/ColorPickerTool.cs) · [선택 소스](https://github.com/PintaProject/Pinta/blob/master/Pinta.Tools/Tools/SelectTool.cs) |
| Krita | 캔버스의 변경 영역을 추적하는 코드와 Alt 임시 스포이드·샘플 반경을 확인했습니다. 바뀐 픽셀 영역만 다시 합성·업로드하고 브러시 도구에서 Alt 샘플링을 제공합니다. [캔버스 소스](https://github.com/KDE/krita/blob/master/libs/ui/opengl/kis_opengl_canvas2.cpp) · [색상 샘플러](https://docs.krita.org/en/reference_manual/tools/color_sampler.html) |
| GIMP | 연결 영역 색상 선택과 인접하지 않은 같은 색 선택의 용도, 엣지 근처의 허용 오차 편집, 보이는 레이어를 참조하는 스포이드를 확인했습니다. [퍼지 선택](https://docs.gimp.org/3.2/en/gimp-tool-fuzzy-select.html) · [색상 선택기](https://docs.gimp.org/3.2/en/gimp-tool-color-picker.html) |

WIC가 일반 이미지를 처리합니다. Direct2D 하드웨어 타깃을 먼저 사용하며 생성에 실패하면 소프트웨어 타깃을 시도합니다. 빈 레이어의 래스터 할당은 첫 그리기까지 지연하고, 브러시 실행 취소 데이터는 건드린 64×64 타일만 기록합니다. 전체 변환·프로젝트 I/O·마술봉은 Windows 스레드 풀에서 처리합니다. 프로젝트는 Windows XPRESS Huffman으로 픽셀 블록을 압축합니다. [Direct2D API](https://learn.microsoft.com/en-us/windows/win32/direct2d/the-direct2d-api) · [합성 공식](https://www.w3.org/TR/compositing-1/) · [Windows 압축 API](https://learn.microsoft.com/en-us/windows/win32/cmpapi/using-the-compression-api-in-buffer-mode)

## 0.2 Release 측정

Core Ultra 7 265K, 216 DPI, Direct2D 하드웨어 타깃에서 6,000×4,000 픽셀 배경, 반투명 획 레이어, 편집 레이어로 측정했습니다.

| 경로 | 표본 | 중앙값 | 95백분위 |
| --- | ---: | ---: | ---: |
| 실행 → 3레이어 프로젝트 열기·표시 | 7 | 338.60 ms | 357.59 ms |
| 3레이어 브러시 이동 메시지 → 캔버스 갱신 호출 | 420 | 0.21 ms | 0.83 ms |
| 합성 이미지 연결형 마술봉 → 선택 테두리 갱신 | 7 | 53.23 ms | 55.53 ms |

브러시 수치는 입력 메시지 처리와 캔버스 갱신 호출 시간을 포함합니다. 디스플레이 스캔아웃 지연은 측정하지 않았습니다. 연결형 마술봉의 중앙값은 동일한 테스트에서 선택 윤곽을 행 단위로 처리하기 전 287.13 ms였습니다.

## 빌드와 배포

Visual Studio 2022의 MSVC, Windows SDK, CMake 3.20 이상, MSI 빌드용 WiX 4가 필요합니다. WiX가 PATH에 없다면 구성 시 -DFW3_WIX=C:/path/to/wix.exe를 지정합니다. 인접한 FW3 Compress 빌드의 WiX 설치도 자동 검색합니다.

```powershell
cmake -S . -B build -G 'Visual Studio 17 2022' -A x64
cmake --build build --config Release --target ImageEditRelease --parallel
pwsh -NoProfile -File .\tests\layers-cli.ps1
```

ImageEditRelease는 설치 파일 합계와 MSI가 각각 10,000,000바이트 이하인지 확인한 뒤 프로젝트 루트의 FW3ImageEdit-Setup.msi를 교체합니다.

## MSI 업데이트

설치해서 사용할 새 MSI를 빌드할 때는 [공통 MSI 업데이트 규칙](../AGENTS.md#배포)을 따릅니다. installer.wxs의 버전을 올리고 CLI 도움말과 이 문서 첫 줄의 버전 표기를 맞춥니다.
