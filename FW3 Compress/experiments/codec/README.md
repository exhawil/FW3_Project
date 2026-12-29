# FW3 무손실 코덱 실험

앱과 독립적인 Windows x64 연구용 실행 파일이다. 제품 포맷, 셸 등록, MSI에는 연결하지 않는다.
외부 소스는 pins.txt의 커밋으로 별도 작업 폴더에 받는다. 각 프로젝트의 원본 고지와 라이선스를 유지한다.

## 재현

Visual Studio x64 Developer PowerShell에서 Git, CMake, Ninja, clang-cl이 PATH에 있어야 한다.
처음 빌드할 때 전용 빈 디렉터리를 지정한다. -IncludeReferences를 지정하면 조사 전용 저장소도 받는다.

```powershell
$root = Join-Path $env:TEMP fw3-codecs
./build.ps1 -Root $root
& "$root/out/probe.exe" sample.bin > run.csv
if ($LASTEXITCODE) { throw "probe failed" }
```

신뢰하는 로컬 원본 파일만 입력한다. 1바이트에서 256 MiB까지 허용하며 여러 파일은 각각 독립적으로 측정한다.
CSV 출력 때문에 경로에 쉼표를 피한다. 첫 회는 예열과 오류 검사에 쓰고 다음 3회는 순서를 바꾼다.
매회 원본 전체와 복원본을 대조한다. 예열 시 각 입력 첫 블록에서 잘못된 원본 CRC와 1바이트 절단은 실패해야 한다.
중간 비트 반전은 거부하거나 원본과 동일한 복원만 허용한다. CRC는 메모리에 따로 보관한다.
임의의 외부 압축 스트림을 읽지 않는다. 전체 손상 탐색, 퍼징, 디스크 고갈, 중단 복구는 이 실험의 범위 밖이다.

## 측정

i7-12700H, 1 MiB 독립 블록, 최대 8개 작업 스레드, Release. 입력과 버퍼 준비는 시간에서 제외한다.
스레드와 코덱 객체 생성, 원본 CRC 계산 및 복원 CRC 검사는 포함한다. 전체 바이트 대조는 시간에서 제외한다.
inputs.csv에 원본 SHA-256 및 실제 FW3 Compress 1.1.73 CLI 레벨 6 ZIP 크기를 담았다.
각 입력은 하나의 파일로 ZIP을 만든 후 별도 ZIP 리더로 복원 대조했다. 파일 시스템 처리 시간은 비교하지 않는다.

- small은 기존 합성 ZIP 12,000개 항목의 내용을 순서대로 붙인 데이터다. 파일명이나 디렉터리는 없다.
- source는 FW3 앱 최상위와 src의 C/C++ 파일을 이어 붙였다.
- binary는 Compress Release EXE들과 7z.dll을 이어 붙였다.
- large는 기존 합성 대형 입력 blob-0.bin의 첫 32 MiB다.
- packed는 프로젝트 루트 MSI를 정렬해 이어 붙였다.

총 111,343,588바이트. 실제 ZIP 5개 합계 59,352,246바이트. 후보 크기는 블록 출력의 합이며 자체 컨테이너 비용은 빠져 있다.
속도는 전체 원본 바이트를 각 입력별 소요 시간 중앙값의 합으로 나눴다. 단위는 십진 MB/s다.
실제 앱 속도나 일반 파일 전체의 분포로 해석할 수 없다.

| 구성 | ZIP 대비 크기 | 압축 | 복원 | 검토 사항 |
|---|---:|---:|---:|---|
| libdeflate 1.24 레벨 6 | 100.01% | 693 | 6578 | MIT. 기존 ZIP 엔진의 비교 기준 |
| libdeflate 1 | 101.82% | 1139 | 6678 | 원시 DEFLATE |
| zlib-ng 2.2.5 레벨 1 | 111.75% | 1011 | 3224 | zlib 계열. zng_compress2 래퍼 사용 |
| Zstd 1.5.7 레벨 1 | 102.39% | 4773 | 9785 | BSD 선택 가능. 빠른 압축 후보 |
| Zstd 3 | 100.09% | 2754 | 9126 | 크기를 맞춘 기준점 |
| LZ4 1.10 | 109.38% | 7015 | 12994 | 라이브러리 BSD. 복원 용량 제한 API 사용 |
| Lizard 1.0 레벨 10 | 109.24% | 5514 | 12881 | 라이브러리 BSD. 동일한 FSE/HUF 심볼 때문에 DLL 분리 |
| Snappy 1.2.2 | 111.62% | 6786 | 11655 | BSD. 출력 길이를 먼저 검증 |
| Brotli 1.2.0 품질 4 | 100.05% | 529 | 2476 | MIT. 소스에서 ZIP보다 1.4% 작음 |
| liblzma 5.8.1 XZ 1 | 98.08% | 64 | 684 | liblzma 0BSD. 디코더 메모리 한도 64 MiB |
| OpenZL 0.3.0 LZ 1 | 103.01% | 2703 | 4583 | BSD. ZL_GRAPH_LZ를 Compressor에 지정해 명시적으로 연결 |
| FW3 예측 + Zstd 1 | 119.39% | 3552 | 4078 | 직전 64비트 값으로 후속 값을 예측하고 XOR. 이 입력 구성에서는 제외 |

## 조사 전용 소스

- Google Highway의 HWY_DYNAMIC_DISPATCH는 SIMD 경로 선택에 쓸 수 있다. Apache 2.0 및 BSD 고지를 확인했다.
- TurboPFor는 bitpack과 Elias-Fano 등 정수용 코드다. GPLv2 조건을 검토하기 전에는 제품에 섞지 않는다.
- 7-Zip-Zstd는 ZstdEncoder.cpp의 스트리밍과 작업자 설정을 확인했다. LGPL과 일부 unRAR 제한이 있고 Zstd 엔진 측정과 중복된다.
- NVIDIA nvcomp 저장소는 보관 상태다. 현행 CUDALibrarySamples의 nvCOMP에는 LZ4, Zstd 등의 CUDA 벤치가 있다.
  예제와 SDK의 조건은 따로 확인해야 한다. 이 PC에서 nvcc를 찾지 못해 GPU는 미측정이다. GPU 비교 시 호스트 왕복 전송도 포함한다.

새 코덱 채택 전에는 실파일별 메타데이터, 선택 복원, 손상 격리, 순간 메모리, 독립 검증기와 장시간 퍼징을 추가로 검증한다.
