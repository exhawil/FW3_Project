# FW3 Design 벡터 문자 개선 계획

## 조사와 기준선

0.2.119의 벡터 문자 버튼과 `vector-text` 명령은 영문·숫자·공백 80자만 허용한다. 실제로 `한글 A-08`은 실패했다. AI 문자 생성은 이미 한글을 윤곽선으로 만들지만 일반 입력과 제약이 다르다. 기존 도형의 표시 문구는 화면에서는 그려지고 PDF에서는 경로로 출력되지만 편집 화면에서 경로로 변환할 수 없다.

기존 파일은 글자 구멍에 맞는 짝홀 채움 규칙과 복합 도형을 지원한다. Windows [GraphicsPath::Flatten](https://learn.microsoft.com/en-us/windows/win32/api/gdipluspath/nf-gdipluspath-graphicspath-flatten)으로 곡선을 근사하고 [Direct2D 도형 교차](https://learn.microsoft.com/en-us/windows/win32/api/d2d1/nf-d2d1-id2d1geometry-combinewithgeometry%28id2d1geometry_d2d1_combine_mode_constd2d1_matrix_3x2_f_float_id2d1simplifiedgeometrysink%29)로 도형 바깥 글자를 자른다. 생성된 문서는 글꼴과 네트워크에 의존하지 않는다.

Release에서 문서당 한 번 예열하고 11회 실행한 중앙값이다. 파일 쓰기와 읽기의 공통 경로인 `json`과 `read`를 측정해 디스크 속도와 프로세스 시작 시간을 제외했다.

| 도면 | 윤곽점 | JSON 생성(ms) | 읽기(ms) |
|---|---:|---:|---:|
| PORT 08 벡터 180개 | 61,740 | 13.75 | 211.36 |
| Statement of Requirements | 10,699 | 2.71 | 41.45 |
| 장력측정기 | 1,265 | 0.40 | 5.14 |

## 구현 순서와 통과 기준

1. 직접 입력과 AI 생성에서 윤곽 추출을 공유한다. 직접 입력은 한글·영문·숫자·기호와 줄바꿈, 굵게, 삽입 전 미리보기를 제공한다. 공백뿐인 입력과 과도한 복잡도는 문서를 변경하지 않고 안내한다. 기존 영문 CLI 사용법을 유지한다.
2. 이미 입력된 표시 문구를 변환하는 명령을 버튼과 콘솔, CLI에서 제공한다. 정렬·줄바꿈·회전·반전·대비색을 그리기 코드와 공유한다. 원래 도형은 유지하고 바로 위에 글자 도형을 묶는다. 잠금과 무효 입력을 확인하고 여러 객체의 변환도 한 번에 실행 취소할 수 있게 한다.
3. 가장 느린 윤곽점 읽기에서 숫자 쌍마다 발생하는 Windows JSON 객체 생성을 줄인다. 파일 형식과 0.1 DIP 출력 규칙을 유지하고 잘못된 배열과 범위 초과를 거부한다. 동일 파일에서 이전보다 빨라지고 재저장 결과가 같은지 확인한다.
4. 자동 검증으로 한글·구멍·빈 문구·잠금·다중 선택·회전·저장·재열기를 확인한다. 실제 창에서 삽입과 변환, 실행 취소를 확인하고 PNG와 PDF를 검사한다. Release 앱과 CLI, 설치본 크기를 확인한다.

## 0.2.120 검증 결과

직접 입력과 AI 문자 생성에서 같은 윤곽 추출기를 사용한다. 선택 문구 변환과 `tv`는 화면에 보이는 글자만 남긴다. 원문 일부가 레이어 이름으로 남을 수 있으며 편집 가능한 표시 문구는 비운다. 30도 회전한 사각형에서 오른쪽 아래 정렬 문구가 사라지는 사례도 재현했다. 회전을 풀 때 경계 상자 대신 실제 경로를 변환해 화면과 벡터 변환에서 같은 위치를 쓰도록 수정했다.

기본 저장 형식의 윤곽점은 숫자 쌍을 직접 읽고, 다른 서식은 Windows JSON 리더로 읽는다. 절대 좌표를 출력할 때 윤곽 단위로 버퍼를 재사용한다. 기존 도면 4개의 CLI 읽기 결과가 0.2.119와 일치했다. 사용자 원본은 변경하지 않았다.

| 도면 | JSON 생성 전 → 후(ms) | 읽기 전 → 후(ms) |
|---|---:|---:|
| PORT 08 벡터 180개 | 13.75 → 3.35 | 211.36 → 12.52 |
| Statement of Requirements | 2.71 → 1.14 | 41.45 → 7.20 |
| 장력측정기 | 0.40 → 0.22 | 5.14 → 1.77 |

별도로 프로세스 시작, 파일 읽기, JSON 출력까지 포함해 두 버전의 CLI `read`를 번갈아 9회 실행했다. PowerShell에서 표준 출력을 버리고 측정한 중앙값은 Statement of Requirements에서 135.35 → 57.26 ms, 장력측정기에서 66.18 → 54.76 ms였다. 첫 화면 그리기 시간은 포함하지 않는다.

* 실제 창에서 도형 문구 변환 → 저장 → 실행 취소 → 저장 → 다시 실행 → 저장을 검증했다. 콘솔 `tv`, 굵은 한글 두 줄 삽입, 취소 후 객체 수도 확인했다.
* 정리안 문구 23개를 복사본에서 변환해 PNG로 배치를 확인했다. 벡터 문자 PDF의 짝홀 채움 경로와 이미지 부재를 확인했다.
* 설치본 3,039,232바이트, 배포 앱과 CLI 합계 3,036,672바이트다. 측정 도구는 배포 대상에서 제외한다.

### 재현 방법

FW3 Design 폴더에서 Release를 구성한 다음 PowerShell 7로 실행한다. 측정 도구는 복합 도형 하나뿐인 문서를 메모리에서 180개로 복제한다. 두 버전은 동일한 입력 파일로 비교한다.

```powershell
cmake --build build --config Release --target DesignRelease FW3DesignMeasure
./tests/vector-text.ps1
$cli = './build/Release/fw3design-cli.exe'
& $cli new | & $cli vector-text - 'PORT 08' 120 50 200 60 | & $cli write - build/probe.fw3design > $null
./build/Release/FW3DesignMeasure.exe build/probe.fw3design
```
