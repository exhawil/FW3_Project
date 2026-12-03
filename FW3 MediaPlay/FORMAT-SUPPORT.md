# FW3 MediaPlay 형식 및 재생 호환성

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

