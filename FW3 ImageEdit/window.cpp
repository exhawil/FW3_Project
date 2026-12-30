#include "canvas.hpp"
#ifdef FW3_TIMING_TEST
#include "tests/canvas-timing.hpp"
#endif
#include "Fw3Tabs.hpp"
#include "Fw3Ipc.hpp"
#include "output_dialogs.hpp"
#include <bit>
#include "document.hpp"
#include "draw.hpp"
#include "workflow.hpp"
#include "live.hpp"
#include "clipboard.hpp"
#include "selection.hpp"
#include "Fw3DocumentUi.hpp"
#include "Fw3Dock.hpp"
#include "Fw3ColorPicker.hpp"
#include "Fw3Save.hpp"
#include "resource.h"
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <imm.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <chrono>
#include <deque>
#include <functional>
#include <optional>
#include <stdexcept>
#include <cstring>
#include <cwchar>
#include <utility>
#include <sstream>

namespace {
namespace ui = fw3::ui;
using namespace edit;
using Path = std::filesystem::path;
constexpr wchar_t profile[] = L"FW3 ImageEdit";
constexpr wchar_t windowClass[] = L"FW3ImageEdit.Window";
constexpr wchar_t canvasClass[] = L"FW3ImageEdit.Canvas";
constexpr UINT jobDone = WM_APP + 1, initialOpen = WM_APP + 2;
constexpr UINT droppedLayers = WM_APP + 3;
constexpr UINT showFrame=WM_APP+5;
constexpr UINT showZoom=WM_APP+6;
constexpr UINT layerPreviewQueued=WM_APP+7;
constexpr UINT_PTR recoveryTimer=0x3A7;
constexpr ULONGLONG recoveryDelay=12000;
constexpr ULONGLONG checkpointInterval=30000;
constexpr UINT_PTR optionTimer=0x3A8;
constexpr UINT_PTR layerDragTimer=0x3A9;
constexpr UINT_PTR liveTimer=0x3AA;
constexpr UINT_PTR zoomNameTimer=0x3AB;
constexpr UINT_PTR zoomFrameTimer=0x3AC;
constexpr UINT_PTR compositeReleaseTimer=0x3AD;
constexpr size_t undoBudget = 192u * 1024 * 1024;
constexpr size_t undoSteps = 128;
constexpr int canvasFitPadding=32;
constexpr double minZoom=1.0/64,maxZoom=32;
constexpr GUID openId{0x57c54b37,0x890a,0x40dd,{0x97,0x6a,0xa3,0xae,0xb1,0xe3,0x81,0xf9}};
constexpr DWORD jpegQualityOption=1,jpegBackgroundOption=2;
enum JpegBackground : DWORD { jpegWhite, jpegBlack, jpegInside, jpegOutside };
constexpr ui::SaveChoice jpegQualities[]{{100,L"100%"},{95,L"95%"},{defaultJpegQuality,L"92% (기본)"},
    {85,L"85%"},{75,L"75%"},{60,L"60%"},{40,L"40%"},{20,L"20%"}};
constexpr ui::SaveChoice jpegBackgrounds[]{{jpegWhite,L"흰색 (기본)"},{jpegBlack,L"검정"},
    {jpegInside,L"색상 선택기의 안 색"},{jpegOutside,L"색상 선택기의 밖 색"}};
constexpr ui::SaveOption jpegOptions[]{{jpegQualityOption,L"JPEG 화질",jpegQualities,defaultJpegQuality},
    {jpegBackgroundOption,L"투명 영역 배경",jpegBackgrounds,jpegWhite}};
constexpr ui::SaveFormat formats[] = {
    {DWORD(Format::png), L"PNG 이미지", L"*.png", L"png"},
    {DWORD(Format::jpeg), L"JPEG 이미지", L"*.jpg;*.jpeg", L"jpg", jpegOptions},
    {DWORD(Format::bmp), L"비트맵 이미지", L"*.bmp", L"bmp"},
    {DWORD(Format::tiff), L"TIFF 이미지", L"*.tif;*.tiff", L"tiff"},
};
constexpr ui::SaveFormat projects[] = {{DWORD(Format::project), L"FW3 ImageEdit 프로젝트", L"*.fw3edit", L"fw3edit"}};
constexpr ui::SaveFormat maskFormats[]{formats[0],formats[2],formats[3]};
constexpr ui::SaveDialogConfig projectConfig{projects,profile,L"레이어 프로젝트 저장"};
constexpr ui::SaveChoice showSpeeds[]{{60,L"60 ms"},{120,L"120 ms"},{180,L"180 ms"},{300,L"300 ms"},{500,L"500 ms"}};
constexpr ui::SaveOption showOptions[]{{1,L"재생 간격",showSpeeds,180}};
constexpr ui::SaveFormat showFormats[]{{0x5348,L"FW3 드로잉 쇼",L"*.fw3show",L"fw3show",showOptions}};
constexpr ui::SaveDialogConfig showConfig{showFormats,profile,L"드로잉 쇼 저장"};
constexpr ui::SaveDialogConfig exportConfig{formats,profile,L"합성 이미지 내보내기"};
constexpr ui::SaveDialogConfig maskExportConfig{maskFormats,profile,L"마스크 이미지 내보내기"};
constexpr ui::SaveDialogConfig selectionExportConfig{formats,profile,L"선택 영역 내보내기"};
constexpr ui::SaveDialogConfig layerSelectionExportConfig{formats,profile,L"활성 레이어의 선택 영역 내보내기"};
enum class SaveTarget {document,composite,selection,layerSelection,mask};
constexpr bool saves_selection(SaveTarget target) {
    return target==SaveTarget::selection||target==SaveTarget::layerSelection;
}
constexpr const ui::SaveDialogConfig& raster_save_config(SaveTarget target) {
    switch(target) {
    case SaveTarget::selection:return selectionExportConfig;
    case SaveTarget::layerSelection:return layerSelectionExportConfig;
    case SaveTarget::mask:return maskExportConfig;
    default:return exportConfig;
    }
}
constexpr const wchar_t* batchFormatLabels[]{L"PNG",L"JPEG",L"BMP",L"TIFF",L"FW3 프로젝트"};
static_assert(std::size(batchFormatLabels)==unsigned(Format::project));
constexpr const wchar_t* blendLabels[]={L"일반",L"곱하기",L"스크린",L"오버레이",L"어둡게",L"밝게",L"차이",L"제외",
    L"하드 라이트",L"더하기",L"색상 닷지",L"색상 번",L"소프트 라이트",L"빼기",L"나누기"};
constexpr RECT layerThumbnailDip{31,9,67,36};
static_assert(std::size(blendLabels)==unsigned(Blend::count));
constexpr const wchar_t* combineLabels[]={L"바꾸기",L"더하기",L"빼기",L"교차",L"대칭 차집합"};

enum Command : int {
    open = 200, saveFile, history, settings, makeNew, undo, redo, brush, eraser, selectTool,
    brushSize=211, imageMenu, zoomOut, zoomMode, zoomIn, recipeCopy, picker, ellipseTool, lassoTool, wandTool,
    selectionMenu, pickerMenu, moveTool, textTool, shapeTool, shapeMenu, smoothOption, textSizeMenu,
    bucketTool, gradientTool, gradientMode, gradientEnd, gridMenu, objectTool, transformTarget,
    insertObject, saveAsButton, importImage, toggleToolOptions, arrowTool, highlighterTool, cropTool, polygonTool,
    pencilTool, cloneTool, clonePick, cloneSampleMerged, clipboardMenu, adjustmentMenu, effectMenu, outputMenu,
    patternTypeMenu,patternSizeMenu,brushPresetMenu,count,
    rotate = 300, flipX, flipY, gray, invert, crop, resizeImage, trim, zoomFit, zoom100,
    themeLight, themeDark, saveAs, exportImage, selectAll, invertSelection, deselect, deletePixels, exportShow,
    listHistory = 400, listLayers, layerVisibility,
    layerAdd = 410, layerImport, layerDuplicate, layerRemove, layerUp, layerDown, layerMerge, layerProps,
    layerCommandEnd,
    combineFirst = 610, toleranceFirst = 620, toleranceLast = toleranceFirst + 10,
    sampleLayer = 640, sampleMerged, sampleOne, sampleThree, sampleFive,
    wandConnected, wandGlobal, toleranceExact, fillAll, gradientLinear, gradientRadial, gradientTransparent, gradientOut,
    showLayers=700, foldColors, resetDocks, layersPane=710, historyPane, colorsPane, colorControl,
    shapeLine=720, shapeRectangle, shapeEllipse, shapeFilledRectangle, shapeFilledEllipse, shapeArrow, shapeHighlighter,
    shapeRoundedRectangle, shapeFilledRoundedRectangle,
    textSizeFirst=800, swapInk=822, vectorEdit, vectorRasterize, smartEdit,
    gridDisplay, gridSnap, layerDetails, vectorPalette, transformPixels, transformBorder, freeTransform, gridSpacingFirst=840,
    layerStackView=850, layerGroupView, copyPixels, cutPixels, pastePixels, pasteLayer, copyMerged,
    photoAdjust, maskFromSelection, maskBrush, maskInvert, maskRemove, batchApply, recoverProject, qualityPixels, pasteObject,
    resizeCanvas, layerLock, layerFlipX, layerFlipY, layerRotate180, blurFilter, sharpenFilter, selectGrow, selectShrink,
    layerAlpha, layerAlphaQuick, maskApply, layerFlatten, layerStamp, layerMoveTo, layerCopySelection, layerBoundsSelect,
    layerShowOnly,layerShowAll,rotateCounterclockwise,rotateDocument180,zoomSelection,posterizeFilter,thresholdFilter,pixelateFilter,
    repeatEffect,sepiaFilter,rotateAngle,whiteBalanceFilter,exposureFilter,autoLevelFilter,shadowsHighlightsFilter,invertAlpha,
    selectBorder,selectRoundCorners,selectFillHoles,selectLuma,maskFeather,maskProperties,maskView,exportMask,
    importMaskLuma,importMaskAlpha,importImageObject,applyCrop,colorToAlphaFilter,layerCutSelection,vignetteFilter,
    layerAlignMenu,layerAlignFirst,layerAlignEnd=layerAlignFirst+int(LayerAlign::count),pixelGridDisplay,reselect,
    exportSelection,exportLayerSelection,importSourceFrame,layerTransformMenu,layerSelectionMenu,layerMaskMenu,pasteInPlace,
    selectionSave,selectionLoadMenu,selectionRemoveMenu,manualLevels,manualCurves,documentTabs=1380,closeTab,nextTab,
    previousTab,exportPreset,pasteNew,cycleSelection,selectionLoadFirst=1400,selectionRemoveFirst=1420
};

constexpr bool clipboard_paste(int id) {
    return id==pasteNew||id==pastePixels||id==pasteLayer||id==pasteObject||id==pasteInPlace;
}

Path data_folder(const wchar_t* name,bool create=true) {
    PWSTR documents{};
    if(FAILED(SHGetKnownFolderPath(FOLDERID_Documents,0,nullptr,&documents)))
        throw std::runtime_error("Open Documents folder");
    const Path path=Path(documents)/L"FW3 Data"/profile/name;
    CoTaskMemFree(documents);
    if(create) std::filesystem::create_directories(path);
    return path;
}

Path unique_asset(const wchar_t* folder,const wchar_t* extension,std::wstring_view prefix={}) {
    GUID id{};
    if(FAILED(CoCreateGuid(&id))) throw std::runtime_error("Create asset identifier");
    wchar_t name[40]{};
    StringFromGUID2(id,name,int(std::size(name)));
    return data_folder(folder)/(std::wstring(prefix)+name+extension);
}

Path recovery_asset(const Path& document={}) {
    auto name=document.filename().wstring();
    if(name.empty()) name=L"제목 없음";
    return unique_asset(L"복구",L".fw3edit",std::to_wstring(GetCurrentProcessId())+L"-"+name.substr(0,60)+L" ");
}

std::wstring save_error_reason(HRESULT result,const std::string& fallback) {
    const DWORD code=HRESULT_FACILITY(result)==FACILITY_WIN32?HRESULT_CODE(result):DWORD(result);
    switch(code) {
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION:
    case DWORD(STG_E_SHAREVIOLATION):
    case DWORD(STG_E_LOCKVIOLATION):
        return L"다른 프로그램에서 파일을 사용 중입니다. 파일을 닫고 다시 저장하세요.";
    case ERROR_ACCESS_DENIED:
    case DWORD(STG_E_ACCESSDENIED):
        return L"저장 위치의 쓰기 권한과 파일이 다른 프로그램에서 열려 있는지 확인하세요. "
               L"다른 이름이나 위치로 저장할 수도 있습니다.";
    case ERROR_DISK_FULL:
    case ERROR_HANDLE_DISK_FULL:
    case DWORD(STG_E_MEDIUMFULL):
        return L"저장할 공간이 부족합니다. 여유 공간을 확보하거나 다른 드라이브를 선택하세요.";
    case ERROR_FILE_EXISTS:
    case ERROR_ALREADY_EXISTS:
    case DWORD(STG_E_FILEALREADYEXISTS):
        return L"같은 이름의 파일이 생겼습니다. 다른 이름으로 저장하거나 덮어쓰기를 확인하세요.";
    default: break;
    }
    wchar_t description[512]{};
    const auto length=FAILED(result)?FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,code,0,description,DWORD(std::size(description)),nullptr):0;
    if(!length) return std::wstring(fallback.begin(),fallback.end());
    std::wstring reason(description,length);
    reason.erase(reason.find_last_not_of(L" \t\r\n")+1);
    return reason;
}
enum class Mode { brush, erase, select, picker, ellipse, lasso, wand, move, text, shape, bucket, gradient, object,crop,polygon,pencil,clone,pattern };
constexpr int toolButtons[]={brush,eraser,selectTool,picker,ellipseTool,lassoTool,wandTool,0,
                            textTool,shapeTool,bucketTool,gradientTool,objectTool,cropTool,polygonTool,pencilTool,cloneTool,0};
static_assert(std::size(toolButtons)==unsigned(Mode::pattern)+1);
struct BrushPreset {
    const wchar_t* name;
    int opacity,hardness,stabilize,speed,taper,pickup,grain;
    Operation::Tip tip{};
    int startWidth=100;
};
constexpr BrushPreset brushPresets[]{
    {L"원형",100,100,0,0,0,0,0},
    {L"잉크펜",100,100,32,45,58,0,0},
    {L"붓글씨",100,100,18,76,91,0,12,Operation::Tip::ink,20},
    {L"납작붓",100,100,10,0,0,0,6,Operation::Tip::flat},
    {L"에어브러시",32,0,0,0,0,0,0},
    {L"마른붓",88,88,12,20,29,0,95,Operation::Tip::flat},
    {L"혼색붓",84,26,8,0,0,68,14},
};
constexpr const wchar_t* patternLabels[]{L"격자무늬",L"사선 줄무늬",L"점무늬"};
constexpr int patternSizes[]{8,16,24,32,48,64};
constexpr UINT_PTR antsTimer=0x3A6;
constexpr int noHandle=-1,rotateHandle=8,moveHandle=9;

bool selection_tool(Mode tool) {
    return tool==Mode::select||tool==Mode::ellipse||tool==Mode::lasso||tool==Mode::wand||tool==Mode::polygon;
}

Combine selection_combine(Combine configured) {
    const bool add=(GetKeyState(VK_CONTROL)&0x8000)!=0,subtract=(GetKeyState(VK_MENU)&0x8000)!=0;
    return add?(subtract?Combine::intersect:Combine::add):subtract?Combine::subtract:configured;
}

struct TransformFrame {
    RECT bounds{};
    D2D1::Matrix3x2F basis=D2D1::Matrix3x2F::Identity();
    bool object{};
    bool crop{};
};
struct TransformDrag {
    TransformFrame frame;
    D2D1_POINT_2F start{};
    Affine result=identityAffine;
    int handle=noHandle;
    LPARAM lastPosition{};
    bool borderOnly{};
    std::shared_ptr<const Document> duplicate;
    std::optional<RECT> cropPreview{};
    std::optional<D2D1_POINT_2F> snapPoint{};
};

D2D1::Matrix3x2F matrix(const Affine& a) {return {a[0],a[1],a[2],a[3],a[4],a[5]};}
Affine affine(const D2D1::Matrix3x2F& m) {return {m._11,m._12,m._21,m._22,m._31,m._32};}

RECT crop_drag_bounds(const TransformDrag& drag,int width,int height) {
    if(drag.cropPreview) return *drag.cropPreview;
    auto area=drag.frame.bounds;
    if(drag.handle==moveHandle) {
        OffsetRect(&area,std::clamp(std::lround(drag.result[4]),-area.left,width-area.right),
                         std::clamp(std::lround(drag.result[5]),-area.top,height-area.bottom));
        return area;
    }
    const auto m=matrix(drag.result);
    const auto a=m.TransformPoint(D2D1::Point2F(float(area.left),float(area.top)));
    const auto b=m.TransformPoint(D2D1::Point2F(float(area.right),float(area.bottom)));
    const auto x=std::clamp(std::lround(std::min(a.x,b.x)),0L,LONG(width-1));
    const auto y=std::clamp(std::lround(std::min(a.y,b.y)),0L,LONG(height-1));
    return {x,y,std::clamp(std::lround(std::max(a.x,b.x)),x+1,LONG(width)),
                std::clamp(std::lround(std::max(a.y,b.y)),y+1,LONG(height))};
}

struct CropRatio { SIZE size; const wchar_t* label; };
constexpr CropRatio cropRatios[]{{{},L"자유 비율"},{{1,1},L"1:1"},{{4,5},L"4:5"},{{5,4},L"5:4"},
    {{3,2},L"3:2"},{{2,3},L"2:3"},{{16,9},L"16:9"},{{9,16},L"9:16"}};

RECT fit_crop_ratio(SIZE canvas,SIZE ratio,D2D1_POINT_2F anchor,POINT direction,float units) {
    const auto available=[](float at,LONG limit,LONG side) {
        return side<0?at:side>0?limit-at:2.f*std::min(at,limit-at);
    };
    const auto count=[&](float x,float y) {return LONG(std::floor(std::min(x/ratio.cx,y/ratio.cy)));};
    const LONG full=count(float(canvas.cx),float(canvas.cy));
    const LONG anchored=count(available(anchor.x,canvas.cx,direction.x),available(anchor.y,canvas.cy,direction.y));
    const LONG blocks=std::clamp(std::lround(units),1L,std::max(1L,std::min(full,anchored)));
    const LONG width=blocks*ratio.cx,height=blocks*ratio.cy;
    const auto start=[](float at,LONG side,LONG length,LONG limit) {
        return std::clamp(std::lround(at-(side<0?float(length):side==0?length*.5f:0.f)),0L,limit-length);
    };
    const LONG x=start(anchor.x,direction.x,width,canvas.cx),y=start(anchor.y,direction.y,height,canvas.cy);
    return {x,y,x+width,y+height};
}

WPARAM transform_modifiers() {
    return ((GetKeyState(VK_SHIFT)&0x8000)?MK_SHIFT:0)|((GetKeyState(VK_CONTROL)&0x8000)?MK_CONTROL:0);
}

std::array<D2D1_POINT_2F,4> corners(RECT b) {
    return {{{float(b.left),float(b.top)},{float(b.right),float(b.top)},
        {float(b.right),float(b.bottom)},{float(b.left),float(b.bottom)}}};
}
constexpr const wchar_t* shapeLabels[]{L"직선",L"사각형",L"타원",L"채운 사각형",L"채운 타원",L"화살표",L"강조 표시",
    L"둥근 사각형",L"채운 둥근 사각형"};
static_assert(std::size(shapeLabels)==unsigned(InkKind::text));
struct MenuItem {
    int command{};
    const wchar_t* label{};
    std::span<const MenuItem> children{};
};
constexpr auto shape_items(int first) {
    std::array<MenuItem,std::size(shapeLabels)> items{};
    for(size_t i=0;i<items.size();++i) items[i]={first+int(i),shapeLabels[i]};
    return items;
}
constexpr const wchar_t* weightLabels[]{L"보통",L"얇게",L"굵게"};
constexpr const wchar_t* effectLabels[]{L"효과 없음",L"그림자",L"네온 · 계단형",L"입체 음영",L"네온 · 연속형"};
constexpr const wchar_t* dashLabels[]{L"실선",L"파선",L"점선",L"일점쇄선",L"이점쇄선"};
constexpr const wchar_t* headLabels[]{L"없음",L"삼각형",L"열린 화살촉",L"오목 화살촉",L"마름모",L"타원"};
constexpr int commandGroupGap=5;
constexpr int minToolbarClientWidth=740;
constexpr int initialWindowWidth=1264;
constexpr int gridSizes[]={4,8,16,32,64,128,256};
bool available_while_editing(int id) {
    switch(id) {
    case foldColors:case swapInk:case history:case showLayers:case settings:
    case themeLight:case themeDark:case resetDocks:case zoomIn:case zoomOut:case zoomMode:case zoomFit:case zoom100:
    case gridMenu:case gridDisplay:case gridSnap:case pixelGridDisplay:
        return true;
    default:return id>=gridSpacingFirst&&id<gridSpacingFirst+int(std::size(gridSizes));
    }
}
constexpr int objectChoiceFirst=1200;
struct OptionField {int id,width;};
enum class OptionMode {resize,adjust,layer,tolerance,batch,canvas,blur,sharpen,grow,shrink,alpha,posterize,
                       threshold,pixelate,sepia,rotate,whiteBalance,exposure,autoLevel,shadowsHighlights,selectionBorder,
                       roundCorners,luma,selectionMask,maskFeather,maskProperties,colorToAlpha,vignette,levels,curves};
constexpr bool tone_option(OptionMode mode) {return mode==OptionMode::levels||mode==OptionMode::curves;}
constexpr bool mask_option(OptionMode mode) {
    return mode==OptionMode::selectionMask||mode==OptionMode::maskFeather||mode==OptionMode::maskProperties;
}
constexpr bool selection_option(OptionMode mode) {
    return mode==OptionMode::grow||mode==OptionMode::shrink||mode==OptionMode::alpha||
        mode==OptionMode::selectionBorder||mode==OptionMode::roundCorners||mode==OptionMode::luma;
}
constexpr bool compare_option(OptionMode mode) {
    return mode==OptionMode::adjust||mode==OptionMode::blur||mode==OptionMode::sharpen||
        mode==OptionMode::posterize||mode==OptionMode::threshold||mode==OptionMode::pixelate||mode==OptionMode::sepia||
        mode==OptionMode::whiteBalance||mode==OptionMode::exposure||mode==OptionMode::autoLevel||
        mode==OptionMode::shadowsHighlights||mode==OptionMode::colorToAlpha||mode==OptionMode::vignette||
        tone_option(mode)||mask_option(mode);
}
struct OptionRows {std::span<const OptionField> first,second;};
OptionRows option_rows(OptionMode mode) {
    static constexpr OptionField dimensions[]{{ID_WIDTH,98},{ID_HEIGHT,98},{ID_SIZE_PRESET,174}};
    static constexpr OptionField resize[]{{ID_SIZE_RATIO,116},{ID_SIZE_QUALITY,116}};
    static constexpr OptionField canvas[]{{ID_CANVAS_ANCHOR,136}};
    static constexpr OptionField color[]{{ID_ADJUST_VALUE,94},{ID_ADJUST_VALUE+1,94},{ID_ADJUST_VALUE+2,96}};
    static constexpr OptionField levels[]{{ID_ADJUST_VALUE+3,94},{ID_ADJUST_VALUE+4,94},{ID_ADJUST_VALUE+5,94},{ID_ADJUST_ORIGINAL,85}};
    static constexpr OptionField layer[]{{ID_LAYER_NAME,210},{ID_LAYER_BLEND,134}};
    static constexpr OptionField opacity[]{{ID_LAYER_OPACITY,118},{ID_LAYER_VISIBLE,92}};
    static constexpr OptionField wand[]{{ID_WAND_PRESET,124},{ID_WAND_TOLERANCE,100}};
    static constexpr OptionField wandSource[]{{ID_WAND_MERGED,115},{ID_WAND_GLOBAL,109}};
    static constexpr OptionField batch[]{{ID_BATCH_INPUT,132},{ID_BATCH_OUTPUT,132}};
    static constexpr OptionField browse[]{{ID_BATCH_PREVIOUS,28},{ID_BATCH_NEXT,28},{ID_BATCH_FORMAT,123},
        {ID_BATCH_JPEG_QUALITY,102}};
    static constexpr OptionField blur[]{{ID_FILTER_RADIUS,94}};
    static constexpr OptionField feather[]{{ID_MASK_FEATHER_RADIUS,111}};
    static constexpr OptionField selectionMask[]{{ID_MASK_FEATHER_RADIUS,111},{ID_MASK_INVERSE,96}};
    static constexpr OptionField maskSettings[]{{ID_MASK_DENSITY,101},{ID_MASK_ENABLED,112}};
    static constexpr OptionField sharpen[]{{ID_FILTER_RADIUS,94},{ID_FILTER_STRENGTH,94}};
    static constexpr OptionField compare[]{{ID_ADJUST_ORIGINAL,85}};
    static constexpr OptionField selectionRadius[]{{ID_SELECTION_RADIUS,112}};
    static constexpr OptionField selectionBorder[]{{ID_SELECTION_BORDER_WIDTH,112}};
    static constexpr OptionField roundCorners[]{{ID_SELECTION_ROUND_RADIUS,112}};
    static constexpr OptionField alpha[]{{ID_ALPHA_THRESHOLD,112},{ID_ALPHA_COMBINE,125}};
    static constexpr OptionField luma[]{{ID_LUMA_MIN,95},{ID_LUMA_MAX,95}};
    static constexpr OptionField lumaSource[]{{ID_LUMA_MERGED,117},{ID_ALPHA_COMBINE,103}};
    static constexpr OptionField posterize[]{{ID_POSTERIZE_LEVELS,120}};
    static constexpr OptionField threshold[]{{ID_THRESHOLD_MIN,94},{ID_THRESHOLD_MAX,94}};
    static constexpr OptionField pixelate[]{{ID_PIXELATE_BLOCK,102}};
    static constexpr OptionField sepia[]{{ID_SEPIA_STRENGTH,102}};
    static constexpr OptionField colorAlpha[]{{ID_COLOR_ALPHA_SOURCE,126},{ID_COLOR_ALPHA_STRENGTH,94}};
    static constexpr OptionField rotation[]{{ID_ROTATE_ANGLE,118},{ID_ROTATE_EXPAND,116},{ID_SIZE_QUALITY,116}};
    static constexpr OptionField whiteBalance[]{{ID_WB_TEMPERATURE,111},{ID_WB_TINT,96}};
    static constexpr OptionField exposure[]{{ID_EXPOSURE,120}};
    static constexpr OptionField tones[]{{ID_SHADOWS,96},{ID_HIGHLIGHTS,126}};
    static constexpr OptionField vignette[]{{ID_VIGNETTE_RADIUS,94},{ID_VIGNETTE_STRENGTH,94},{ID_ADJUST_ORIGINAL,85}};
    static constexpr OptionField vignetteCenter[]{{ID_VIGNETTE_CENTER_X,94},{ID_VIGNETTE_CENTER_Y,94}};
    static constexpr OptionField manualTone[]{{ID_TONE_CHANNEL,88},{ID_TONE_LOW,95},{ID_TONE_MID,102},{ID_TONE_HIGH,95}};
    switch(mode) {
    case OptionMode::resize:return {dimensions,resize};
    case OptionMode::adjust:return {color,levels};
    case OptionMode::layer:return {layer,opacity};
    case OptionMode::tolerance:return {wand,wandSource};
    case OptionMode::batch:return {batch,browse};
    case OptionMode::canvas:return {dimensions,canvas};
    case OptionMode::blur:return {blur,compare};
    case OptionMode::selectionMask:return {selectionMask,compare};
    case OptionMode::maskFeather:return {feather,compare};
    case OptionMode::maskProperties:return {maskSettings,compare};
    case OptionMode::sharpen:return {sharpen,compare};
    case OptionMode::grow:case OptionMode::shrink:return {selectionRadius,{}};
    case OptionMode::selectionBorder:return {selectionBorder,{}};
    case OptionMode::roundCorners:return {roundCorners,{}};
    case OptionMode::alpha:return {alpha,{}};
    case OptionMode::luma:return {luma,lumaSource};
    case OptionMode::posterize:return {posterize,compare};
    case OptionMode::threshold:return {threshold,compare};
    case OptionMode::pixelate:return {pixelate,compare};
    case OptionMode::sepia:return {sepia,compare};
    case OptionMode::colorToAlpha:return {colorAlpha,compare};
    case OptionMode::rotate:return {rotation,{}};
    case OptionMode::whiteBalance:return {whiteBalance,compare};
    case OptionMode::exposure:return {exposure,compare};
    case OptionMode::autoLevel:return {compare,{}};
    case OptionMode::shadowsHighlights:return {tones,compare};
    case OptionMode::vignette:return {vignette,vignetteCenter};
    case OptionMode::levels:case OptionMode::curves:return {manualTone,compare};
    }
    return {};
}
constexpr const wchar_t* optionTitles[]{L"크기 변경",L"사진 보정",L"레이어 속성",L"허용 오차",L"일괄 적용",L"캔버스 크기",
    L"부드러운 흐림",L"선명화",L"선택 넓히기",L"선택 줄이기",L"레이어 알파로 선택",L"포스터화",L"흑백 임계값",L"모자이크",L"세피아",
    L"각도 회전",L"색온도 및 색조",L"노출",L"자동 레벨",L"하이라이트·섀도",L"테두리 선택",L"선택 모서리 둥글게",
    L"밝기 범위 선택",L"선택으로 마스크 만들기",L"마스크 부드럽게",L"마스크 속성",L"색상을 알파로",L"비네트",L"수동 레벨",L"커브"};
static_assert(std::size(optionTitles)==unsigned(OptionMode::curves)+1);
constexpr const wchar_t* toneChannelLabels[]{L"RGB",L"빨강",L"초록",L"파랑"};
constexpr const wchar_t* anchorLabels[]{L"왼쪽 위",L"가운데 위",L"오른쪽 위",L"왼쪽 가운데",L"가운데",L"오른쪽 가운데",
    L"왼쪽 아래",L"가운데 아래",L"오른쪽 아래"};
constexpr auto colorToAlphaHint=L"캔버스 클릭으로 배경색 추출 · 견본 클릭으로 안 색 사용";
constexpr auto transformCancelled=L"이미지 처리 취소됨";
constexpr auto openCancelled=L"열기 취소됨";
constexpr auto saveCancelled=L"저장 취소됨";
constexpr auto exportCancelled=L"내보내기 취소됨";
constexpr auto savedDocument=L"저장했습니다";
constexpr auto savedShow=L"드로잉 쇼를 저장했습니다";
constexpr auto exportedMask=L"마스크를 내보냈습니다";
constexpr auto exportedSelection=L"선택 영역을 내보냈습니다";
constexpr auto exportedImage=L"합성 이미지를 내보냈습니다";
constexpr auto vignetteHint=L"캔버스 클릭으로 비네트 중심 지정";
struct OptionIssue {
    int field{};
    std::wstring message;
};

bool option_integer(HWND panel,int id,int low,int high,int& result,OptionIssue* issue=nullptr) {
    wchar_t text[32]{};
    const int length=GetDlgItemTextW(panel,id,text,int(std::size(text)));
    wchar_t* end{};
    const long value=std::wcstol(text,&end,10);
    if(length>0&&length<int(std::size(text))-1&&end==text+length&&value>=low&&value<=high) {
        result=int(value);
        return true;
    }
    if(issue) *issue={id,std::to_wstring(low)+L"~"+std::to_wstring(high)+L" 범위의 정수를 입력하세요."};
    return false;
}

struct OptionSession {
    OptionMode mode;
    OptionIssue issue;
    std::shared_ptr<Image> spareComposite;
    std::shared_ptr<LayerPreviewRows> previewRows;
    void recycle(std::shared_ptr<Image>& buffer) {
        // A partial frame is only scratch space. Never recycle a shared image.
        if(buffer.use_count()==1&&buffer->count()<=32u*1024*1024)
            spareComposite=std::move(buffer);
    }
    Blend blend{};
    std::optional<POINT> seed;
    Path input,output;
    std::vector<std::wstring> commands;
    size_t sample{};
    Anchor anchor=Anchor::center;
    Combine selectionCombine=Combine::replace;
    Pixel keyColor{};
    Format batchFormat=Format::png;
    ToneChannel toneChannel{};
    std::array<std::array<uint32_t,256>,4> histogram{};
};

bool read_tone_fields(HWND panel,const OptionSession& session,Operation& op,OptionIssue* issue=nullptr) {
    const bool levels=session.mode==OptionMode::levels;
    int low{},mid{},high{};
    if(!option_integer(panel,ID_TONE_LOW,0,levels?254:255,low,issue)||
       !option_integer(panel,ID_TONE_MID,levels?10:0,levels?500:255,mid,issue)||
       !option_integer(panel,ID_TONE_HIGH,levels?low+1:0,255,high,issue)) return false;
    op.toneChannel=session.toneChannel;
    if(levels) {
        op.kind=Kind::levels;
        op.black=low;op.white=high;op.gamma=mid;
    } else {
        op.kind=Kind::curves;
        op.curve={{0,0},{64,low},{128,mid},{192,high},{255,255}};
    }
    return true;
}
constexpr OptionField textFields[]{
    {ID_TEXT_SIZE,78},{ID_TEXT_FAMILY,118},{ID_TEXT_WEIGHT,75},{ID_TEXT_ITALIC,72},
    {ID_TEXT_OUTLINE,78},{ID_TEXT_AA,87},{ID_TEXT_X,82},{ID_TEXT_Y,82}
};
constexpr const wchar_t* textAlignLabels[]{L"왼쪽 정렬",L"가운데 정렬",L"오른쪽 정렬"};
constexpr OptionField effectFields[]{
    {ID_TEXT_EFFECT,123},{ID_EFFECT_COLOR,74},{ID_TEXT_STRENGTH,77},{ID_TEXT_OPACITY,86}
};
constexpr OptionField shapeFields[]{
    {ID_VECTOR_SIZE,78},{ID_VECTOR_MODE,108},{ID_VECTOR_AA,86},
    {ID_VECTOR_X1,82},{ID_VECTOR_Y1,82},{ID_VECTOR_X2,82},{ID_VECTOR_Y2,82}
};
constexpr int textSizes[]={12,16,24,32,48,64,96,128};
constexpr const wchar_t* layerGroupNames[]={L"텍스트",L"도형",L"래스터",L"이미지 객체"};
int layer_group(const Layer& layer) {
    if(!layer.vector) return 2;
    if(layer.vector->kind==InkKind::bitmap) return 3;
    return layer.vector->kind==InkKind::text?0:1;
}
constexpr int minPanelWidth=168,maxPanelWidth=520,splitterWidth=ui::metrics::paneDivider,minCanvasWidth=128;
struct WorkspaceLayout {
    int widths[2]{228,248};
    DWORD collapsed{};
    int gridSize=16;
    DWORD gridVisible{},gridSnap{};
};

struct ObjectProperties {
    Ink ink;
    bool editing{};
    Pixel fill{},stroke{};
    bool shapeOutline{};
    InkKind shape{};
};

bool read_text_fields(HWND window,HWND textInput,Ink& ink,bool allowEmpty) {
    wchar_t text[4097]{};
    const int length=GetWindowTextW(textInput,text,int(std::size(text)));
    BOOL sizeOk{},outlineOk{},xOk{},yOk{},strengthOk{},opacityOk{};
    const auto size=GetDlgItemInt(window,ID_TEXT_SIZE,&sizeOk,FALSE);
    const auto outline=GetDlgItemInt(window,ID_TEXT_OUTLINE,&outlineOk,FALSE);
    const int x=int(GetDlgItemInt(window,ID_TEXT_X,&xOk,TRUE));
    const int y=int(GetDlgItemInt(window,ID_TEXT_Y,&yOk,TRUE));
    const auto strength=GetDlgItemInt(window,ID_TEXT_STRENGTH,&strengthOk,FALSE);
    const auto opacity=GetDlgItemInt(window,ID_TEXT_OPACITY,&opacityOk,FALSE);
    BOOL spacingOk{},trackingOk{};
    const int spacing=int(GetDlgItemInt(window,ID_TEXT_LINE_SPACING,&spacingOk,FALSE));
    const int tracking=int(GetDlgItemInt(window,ID_TEXT_TRACKING,&trackingOk,TRUE));
    if((!length&&!allowEmpty)||!sizeOk||size<1||size>256||!outlineOk||outline>32||
       !strengthOk||strength>200||!opacityOk||opacity>100||
       !spacingOk||spacing<50||spacing>300||!trackingOk||tracking<-64||tracking>128||
       !xOk||!yOk||x<-maxSide||x>maxSide*2||y<-maxSide||y>maxSide*2) return false;
    ink.text.assign(text,length);
    ink.size=int(size);
    ink.start={x,y};
    ink.antialias=IsDlgButtonChecked(window,ID_TEXT_AA)==BST_CHECKED;
    ink.textStyle.italic=IsDlgButtonChecked(window,ID_TEXT_ITALIC)==BST_CHECKED;
    ink.textStyle.outline=int(outline);
    ink.textStyle.effectStrength=int(strength);
    ink.textStyle.effectOpacity=int(opacity);
    ink.textStyle.lineSpacing=spacing;
    ink.textStyle.tracking=tracking;
    return true;
}

Pixel highlight_color(Pixel color) {
    return (color>>24)==255?(color&0xffffffu)|0x60000000u:color;
}

bool read_object_fields(HWND window,HWND textInput,const ObjectProperties& data,Ink& ink,bool preview) {
    ink=data.ink;
    if(ink.kind==InkKind::text) return read_text_fields(window,textInput,ink,preview);
    const auto input=[&](int id,int min,int max,int& dest) {
        BOOL valid{};
        const int value=int(GetDlgItemInt(window,id,&valid,TRUE));
        if(!valid||value<min||value>max) return false;
        dest=value;
        return true;
    };
    int x1{},y1{},x2{},y2{};
    if(!input(ID_VECTOR_X1,-maxSide,2*maxSide,x1)||!input(ID_VECTOR_Y1,-maxSide,2*maxSide,y1)||
       !input(ID_VECTOR_X2,-maxSide,2*maxSide,x2)||!input(ID_VECTOR_Y2,-maxSide,2*maxSide,y2)||
       !input(ID_VECTOR_SIZE,1,256,ink.size)) return false;
    ink.kind=data.shape;
    if(rounded_shape(ink.kind)&&!input(ID_VECTOR_CORNER,0,maxCornerRadius,ink.cornerRadius)) return false;
    if(!input(ID_TEXT_STRENGTH,0,200,ink.textStyle.effectStrength)||
       !input(ID_TEXT_OPACITY,0,100,ink.textStyle.effectOpacity)) return false;
    if(!line_shape(ink.kind)) {ink.startHead.reset();ink.endHead.reset();}
    ink.start={x1,y1};ink.end={x2,y2};
    ink.antialias=IsDlgButtonChecked(window,ID_VECTOR_AA)==BST_CHECKED;
    const bool filled=filled_shape(ink.kind);
    ink.outline=filled&&data.shapeOutline;
    ink.color=filled||ink.kind==InkKind::highlighter?data.fill:data.stroke;
    ink.endColor=filled?data.stroke:0;
    ink.outlineColorSet=filled;
    return true;
}

struct TolerancePreset { int value; const wchar_t* label; };
constexpr TolerancePreset tolerancePresets[]={
    {0,L"정확히 일치 · 0%"},{10,L"좁게 · 10%"},{20,L"기본 · 20%"},
    {40,L"넓게 · 40%"},{100,L"모두 · 100%"}
};

struct NewImageDefaults { DWORD width=960,height=640,transparent=1; };
constexpr wchar_t newImageSetting[]=L"NewImage";

NewImageDefaults new_image_defaults() {
    NewImageDefaults value;
    if(!ui::read_setting_data(profile,newImageSetting,&value,sizeof(value)) || value.width>maxSide ||
       value.height>maxSide || !size_valid(int(value.width),int(value.height)) || value.transparent>1) return {};
    return value;
}

struct SizePreset { UINT width,height; const wchar_t* label; };
constexpr SizePreset sizePresets[]={
    {960,640,L"960 × 640 · 기본"},{1280,720,L"1280 × 720 · HD"},{1920,1080,L"1920 × 1080 · Full HD"},
    {2560,1440,L"2560 × 1440 · QHD"},{3840,2160,L"3840 × 2160 · 4K UHD"},
    {1080,1080,L"1080 × 1080 · 정사각형"},{1080,1920,L"1080 × 1920 · 세로형"}
};

struct NewImageDialog {
    ui::DialogAppearance appearance;
    NewImageDefaults values;
};

struct SelectionNameDialog {
    ui::DialogAppearance appearance;
    std::wstring name;
};

INT_PTR CALLBACK selection_name_dialog(HWND window,UINT msg,WPARAM wp,LPARAM lp) {
    auto* dialog=reinterpret_cast<SelectionNameDialog*>(GetWindowLongPtrW(window,DWLP_USER));
    if(msg==WM_INITDIALOG) {
        dialog=reinterpret_cast<SelectionNameDialog*>(lp);
        SetWindowLongPtrW(window,DWLP_USER,reinterpret_cast<LONG_PTR>(dialog));
        dialog->appearance.apply(window,GetDpiForWindow(window));
        const auto field=GetDlgItem(window,ID_LAYER_NAME);
        ui::style_dialog_field(field,dialog->appearance.core);
        SendMessageW(field,EM_SETLIMITTEXT,layerNameLimit,0);
        SetWindowTextW(field,dialog->name.c_str());
        SetFocus(field);
        SendMessageW(field,EM_SETSEL,0,-1);
        return FALSE;
    }
    if(!dialog||msg!=WM_COMMAND) return FALSE;
    if(LOWORD(wp)==IDCANCEL) {EndDialog(window,IDCANCEL);return TRUE;}
    if(LOWORD(wp)!=IDOK) return FALSE;
    wchar_t name[layerNameLimit+1]{};
    if(GetDlgItemTextW(window,ID_LAYER_NAME,name,int(std::size(name)))) {
        dialog->name=name;
        EndDialog(window,IDOK);
    }
    return TRUE;
}

INT_PTR CALLBACK new_image_dialog(HWND window,UINT message,WPARAM wp,LPARAM lp) {
    auto* dialog=reinterpret_cast<NewImageDialog*>(GetWindowLongPtrW(window,DWLP_USER));
    if(message==WM_INITDIALOG) {
        dialog=reinterpret_cast<NewImageDialog*>(lp);
        const auto& values=dialog->values;
        SetDlgItemInt(window,ID_WIDTH,values.width,FALSE);
        SetDlgItemInt(window,ID_HEIGHT,values.height,FALSE);
        CheckDlgButton(window,ID_TRANSPARENT,values.transparent?BST_CHECKED:BST_UNCHECKED);
        const auto preset=GetDlgItem(window,ID_SIZE_PRESET);
        SendMessageW(preset,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"사용자 지정"));
        for(const auto& item:sizePresets) SendMessageW(preset,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(item.label));
        SetWindowLongPtrW(window,DWLP_USER,reinterpret_cast<LONG_PTR>(dialog));
        dialog->appearance.apply(window,GetDpiForWindow(window));
        const auto& core=dialog->appearance.core;
        const auto width=GetDlgItem(window,ID_WIDTH),height=GetDlgItem(window,ID_HEIGHT);
        ui::style_dialog_number(width,core,L"px",1,maxSide);
        ui::style_dialog_number(height,core,L"px",1,maxSide);
        ui::match_dialog_combo_height(preset,width);
        ui::style_dialog_label(GetDlgItem(window,ID_NEW_PRESET_LABEL),core,ui::ToolIcon::tiles);
        ui::style_dialog_label(GetDlgItem(window,ID_NEW_WIDTH_LABEL),core,ui::ToolIcon::dimensionWidth);
        ui::style_dialog_label(GetDlgItem(window,ID_NEW_HEIGHT_LABEL),core,ui::ToolIcon::dimensionHeight);
        SetFocus(width);
        SendMessageW(width,EM_SETSEL,0,-1);
    }
    if(!dialog) return FALSE;
    const auto preset=GetDlgItem(window,ID_SIZE_PRESET);
    if(message==WM_COMMAND) {
        const auto id=LOWORD(wp), notice=HIWORD(wp);
        if(id==IDCANCEL) {EndDialog(window,IDCANCEL);return TRUE;}
        if(id==ID_SIZE_PRESET&&notice==CBN_SELCHANGE) {
            const auto index=SendMessageW(preset,CB_GETCURSEL,0,0);
            if(index>0&&index<=LRESULT(std::size(sizePresets))) {
                const auto& item=sizePresets[index-1];
                SetDlgItemInt(window,ID_WIDTH,item.width,FALSE);
                SetDlgItemInt(window,ID_HEIGHT,item.height,FALSE);
            }
            return TRUE;
        }
        if(id!=IDOK&&!(notice==EN_CHANGE&&(id==ID_WIDTH||id==ID_HEIGHT))) return FALSE;
    } else if(message!=WM_INITDIALOG) return FALSE;
    BOOL widthValid{},heightValid{};
    const auto width=GetDlgItemInt(window,ID_WIDTH,&widthValid,FALSE);
    const auto height=GetDlgItemInt(window,ID_HEIGHT,&heightValid,FALSE);
    if(message==WM_COMMAND&&LOWORD(wp)==IDOK) {
        if(widthValid&&heightValid&&width<=maxSide&&height<=maxSide&&size_valid(int(width),int(height))) {
            dialog->values={width,height,IsDlgButtonChecked(window,ID_TRANSPARENT)==BST_CHECKED?1u:0u};
            EndDialog(window,IDOK);
        } else {
            SetDlgItemTextW(window,ID_NEW_ERROR,L"너비, 높이와 전체 이미지 크기를 확인하세요.");
        }
        return TRUE;
    }
    size_t index=0;
    while(index<std::size(sizePresets)&&(sizePresets[index].width!=width||sizePresets[index].height!=height)) ++index;
    SendMessageW(preset,CB_SETCURSEL,index==std::size(sizePresets)?0:index+1,0);
    SetDlgItemTextW(window,ID_NEW_ERROR,L"");
    return message!=WM_INITDIALOG;
}

const wchar_t* label(Kind kind) {
    switch (kind) {
    case Kind::rotate: return L"오른쪽으로 90° 회전";
    case Kind::rotateCounterclockwise:return L"왼쪽으로 90° 회전";
    case Kind::rotate180:return L"180° 회전";
    case Kind::rotateAngle:return L"각도 회전";
    case Kind::flipX: return L"좌우 뒤집기";
    case Kind::flipY: return L"상하 뒤집기";
    case Kind::gray: return L"흑백";
    case Kind::invert: return L"색 반전";
    case Kind::invertAlpha:return L"알파 반전";
    case Kind::colorToAlpha:return L"색상을 알파로";
    case Kind::crop: return L"선택 영역으로 자르기";
    case Kind::resize: return L"크기 변경";
    case Kind::canvasSize:return L"캔버스 크기";
    case Kind::trim: return L"투명 여백 자르기";
    case Kind::stroke: return L"브러시";
    case Kind::pencil: return L"연필";
    case Kind::clone: return L"복제 도장";
    case Kind::erase: return L"지우개";
    case Kind::adjust: return L"사진 보정";
    case Kind::blur: return L"부드러운 흐림";
    case Kind::sharpen: return L"선명화";
    case Kind::posterize:return L"포스터화";
    case Kind::threshold:return L"흑백 임계값";
    case Kind::pixelate:return L"모자이크";
    case Kind::sepia:return L"세피아";
    case Kind::whiteBalance:return L"색온도 및 색조";
    case Kind::exposure:return L"노출";
    case Kind::autoLevel:return L"자동 레벨";
    case Kind::levels:return L"수동 레벨";
    case Kind::curves:return L"커브";
    case Kind::shadowsHighlights:return L"하이라이트·섀도";
    case Kind::vignette:return L"비네트";
    }
    return L"";
}

const wchar_t* label(LayerAction action) {
    switch(action) {
    case LayerAction::add:return L"레이어 추가";
    case LayerAction::import:return L"레이어 가져오기";
    case LayerAction::remove:return L"레이어 삭제";
    case LayerAction::duplicate:return L"레이어 복제";
    case LayerAction::copySelection:return L"선택 픽셀을 새 레이어로 복사";
    case LayerAction::cutSelection:return L"선택 픽셀을 잘라 새 레이어로";
    case LayerAction::align:return L"레이어 정렬";
    case LayerAction::up:case LayerAction::down:case LayerAction::moveTo:return L"레이어 순서 변경";
    case LayerAction::visible:return L"레이어 표시 전환";
    case LayerAction::showOnly:return L"활성 레이어만 표시";
    case LayerAction::showAll:return L"모든 레이어 표시";
    case LayerAction::merge:return L"아래 레이어와 병합";
    case LayerAction::rasterize:return L"벡터 래스터화";
    case LayerAction::lock:return L"레이어 잠금 변경";
    case LayerAction::flipX:return L"레이어 좌우 뒤집기";
    case LayerAction::flipY:return L"레이어 상하 뒤집기";
    case LayerAction::rotate180:return L"레이어 180° 회전";
    case LayerAction::flatten:return L"이미지 한 장으로 합치기";
    case LayerAction::stamp:return L"합성본 만들기";
    default:return L"레이어 속성 변경";
    }
}

const wchar_t* label(Shape shape) {
    constexpr const wchar_t* names[]={L"사각형 선택",L"타원 선택",L"올가미 선택",L"마술봉 선택",
        L"모두 선택",L"선택 반전",L"선택 해제",L"선택 넓히기",L"선택 줄이기",L"레이어 알파로 선택",L"레이어 외곽 선택",
        L"테두리 선택",L"선택 모서리 둥글게",L"선택 구멍 채우기",L"밝기 범위 선택"};
    static_assert(std::size(names)==unsigned(Shape::luma)+1);
    return names[unsigned(shape)];
}

struct PixelPatch {
    Patch pixels;
    size_t layer{};
    RECT content{};
    bool mask{};
    RECT swap(Document& doc) {
        auto& target=doc.layers[layer];
        if(mask) return pixels.swap(*target.mask);
        std::swap(content,target.content);
        return pixels.swap(*target.image);
    }
};

struct Entry {
    std::wstring title;
    std::optional<PixelPatch> pixels;
    std::optional<Document> other;
    SelectionPtr selection;
    std::optional<SelectionPtr> deselected;
    std::optional<size_t> selectionLayer;
    bool swapSelection{},keepComposite{},visibilityToggle{};
    std::optional<RECT> visibilityArea;
    size_t revision{}, retained{};
    size_t selection_bytes() const {
        const auto bytes=[](const SelectionPtr& value) {
            return value?value->mask.size()+value->edges.size()*sizeof(Edge):0;
        };
        return bytes(selection)+(deselected&&*deselected!=selection?bytes(*deselected):0);
    }
    size_t bytes() const {
        return retained+(pixels?pixels->pixels.bytes():0)+selection_bytes();
    }
};

size_t snapshot_bytes(const Document& before,const Document& after) {
    using Buffers=std::array<const Image*,4*layerLimit>;
    const std::less<const Image*> lower;
    const auto collect=[&](const Document& doc,Buffers& buffers) {
        auto end=buffers.begin();
        for(const auto& layer:doc.layers) {
            if(layer.image) *end++=layer.image.get();
            if(layer.mask) *end++=layer.mask.get();
            if(layer.maskSource) *end++=layer.maskSource.get();
            if(layer.vector&&layer.vector->bitmap) *end++=layer.vector->bitmap.get();
        }
        std::sort(buffers.begin(),end,lower);
        return std::unique(buffers.begin(),end);
    };
    Buffers prior,next;
    auto a=prior.begin(),b=next.begin();
    const auto aEnd=collect(before,prior),bEnd=collect(after,next);
    size_t oldBytes=0,newBytes=0;
    while(a!=aEnd||b!=bEnd) {
        if(b==bEnd||(a!=aEnd&&lower(*a,*b))) oldBytes+=(*a++)->count()*sizeof(Pixel);
        else if(a==aEnd||lower(*b,*a)) newBytes+=(*b++)->count()*sizeof(Pixel);
        else {++a;++b;}
    }
    return std::max(oldBytes,newBytes);
}

struct Playback {
    Path path;
    std::stop_source cancel;
    std::atomic<bool> paused{},skip{};
    std::atomic<std::shared_ptr<Image>> pending;
    RECT dirty{};
    ShowCamera camera{};
    double fromX{},fromY{},fromScale{};
    bool started{};
    size_t frame{},total{};
};

#ifdef FW3_EDIT_MEASURE
using PreviewClock=std::chrono::steady_clock;
thread_local PreviewClock::time_point applyMark;
void measure_apply(HWND hwnd,const wchar_t* key) {
    if(applyMark==PreviewClock::time_point{}) return;
    const auto now=PreviewClock::now();
    const auto us=std::chrono::duration_cast<std::chrono::microseconds>(now-applyMark).count();
    SetPropW(hwnd,key,HANDLE(UINT_PTR(us+1)));
    applyMark=PreviewClock::now();
}
#endif

struct Job {
    std::shared_ptr<Playback> playback;
    std::optional<DrawingShow> show;
    enum class Type { open, make, transform, save, layer, selection, clear, compose, move, draw, freeTransform,
                      copy, paste, mask, recovery, batch, vectorGroup } type;
    std::vector<size_t> groupResult;
    enum class Vector { none, create, edit } vector{};
    Path path;
    std::shared_ptr<Image> image;
    RECT compositeArea{};
    int previewScale{1};
    std::shared_ptr<Image> spareComposite;
    std::shared_ptr<LayerPreviewRows> previewRows;
    RECT previewArea{};
    Document doc;
    SelectionPtr selection;
    SelectionPtr bucketRegion;
    SelectionOp select;
    LayerChange layer;
    Ink ink;
    POINT delta{};
    Affine affine=identityAffine;
    bool objectTransform{},borderOnly{},duplicateObject{};
    Operation operation{};
    Pixel background{};
    JpegOptions jpeg;
    ui::SaveSelection output;
    std::string error;
    HRESULT errorResult{S_OK};
    HWND owner{};
    UINT frames{};
    SaveTarget saveTarget=SaveTarget::document;
    SIZE exportSize{};
    bool closeAfter{}, performed{}, recolor{},twoColors{};
    bool localVisibility{},directVisibility{};
    std::optional<RECT> visibilityArea;
    bool quality{},imageObject{},newDocumentFromPaste{},restoring{},batchPreview{},importObject{},pasteAtOrigin{};
    ClipboardVersion clipboardRevision;
    std::optional<ClipboardPayload> clipboardPayload;
    bool cutAfterCopy{};
    const wchar_t* pasteNotice{};
    size_t optionRevision{};
#ifdef FW3_EDIT_MEASURE
    PreviewClock::time_point blendStart{},blendEnd{};
    PreviewClock::duration retryDelay{};
#endif
    std::stop_token stop;
    std::wstring recipeCommand;
    std::vector<std::wstring> commands;
    std::vector<Path> imports;
    std::vector<Path> recoveryCandidates;
    BatchResult batch;
    std::shared_ptr<RecoveryRead> recovery;
    size_t checkpointRevision{};
    explicit Job(Type type_) : type(type_) {}
    void limit_composite(RECT area) {
        const auto pixels=size_t(area.right-area.left)*(area.bottom-area.top);
        // Bound the final copy. Layer previews stay separate until Apply.
        const size_t limit=(localVisibility||type==Type::compose)?12u*1024*1024:1024u*1024;
        if(pixels&&pixels<=limit&&pixels*2<=size_t(doc.width)*doc.height) compositeArea=area;
    }
    void refresh_composite() {
        if(!localVisibility&&IsRectEmpty(&compositeArea)) image=composite(doc,stop);
        else image=composite_area(doc,IsRectEmpty(&compositeArea)?doc.bounds():compositeArea,
                                  stop,&spareComposite,previewRows.get(),previewScale);
    }
    void publish_composite(std::shared_ptr<Image>& target) {
        if(IsRectEmpty(&compositeArea)) {
            target=std::move(image);
            return;
        }
        for(int y=0;y<image->height;++y)
            std::copy_n(image->row(y),image->width,target->row(y+compositeArea.top)+compositeArea.left);
    }
    bool neutral_option() const {
        return (type==Type::transform&&
            (neutral_adjustment(operation)||unchanged_geometry(operation,doc.width,doc.height)))||
            (type==Type::mask&&(recipeCommand==L"mask-feather:0"||
                recipeCommand==L"mask-properties:"+std::to_wstring(doc.current().maskDensity)+
                    L","+std::to_wstring(doc.current().maskEnabled)));
    }
};

void CALLBACK run_job(PTP_CALLBACK_INSTANCE, void* raw) {
    std::unique_ptr<Job> job(static_cast<Job*>(raw));
    try {
        switch (job->type) {
        case Job::Type::open: {
            Apartment com(COINIT_MULTITHREADED);
            if(auto player=job->playback) {
                const auto show=read_show(job->path);
                const auto stop=player->cancel.get_token();
                job->doc=render_show(show,[&](const Document& doc,size_t frame,size_t total,int delay,RECT dirty,const ShowCamera* camera) {
                    if(stop.stop_requested()||player->skip) return;
                    if(camera) {
                        player->camera=*camera;
                        auto start=GetTickCount64();
                        bool first=true;
                        while(!stop.stop_requested()&&!player->skip) {
                            if(player->paused) {
                                const auto now=GetTickCount64();
                                Sleep(20);
                                start+=GetTickCount64()-now;
                                continue;
                            }
                            const auto now=GetTickCount64();
                            const auto elapsed=std::min<ULONGLONG>(now-start,camera->ms);
                            if(!SendMessageW(job->owner,showZoom,elapsed,first)) throw std::runtime_error("Show zoom");
                            first=false;
                            if(elapsed==unsigned(camera->ms)) break;
                            const auto spent=GetTickCount64()-now;
                            if(spent<16) Sleep(DWORD(16-spent));
                        }
                        return;
                    }
                    player->dirty=dirty;
                    player->pending.store(composite(doc));
                    // The worker keeps the pixels stable until the UI has copied this frame.
                    if(!SendMessageW(job->owner,showFrame,frame,total)) throw std::runtime_error("Display drawing show");
                    auto until=GetTickCount64()+delay;
                    while(!stop.stop_requested()&&!player->skip&&(player->paused||GetTickCount64()<until)) {
                        const auto now=GetTickCount64();
                        if(player->paused) {Sleep(25);until+=GetTickCount64()-now;}
                        else if(now<until) Sleep(DWORD(std::min<ULONGLONG>(25,until-now)));
                    }
                },stop);
            } else job->doc=job->restoring?open_recovery(job->recoveryCandidates,job->path,job->stop):
                open_document(job->path,&job->frames,job->stop);
            job->image = composite(job->doc,job->stop);
            break;
        }
        case Job::Type::make:
            job->doc=make_document(job->operation.width,job->operation.height,job->background);
            job->image=composite(job->doc);
            break;
        case Job::Type::transform: {
            Apartment com(COINIT_MULTITHREADED);
            if(!IsRectEmpty(&job->previewArea)) {
                // Point effects need only the selected pixels. Use the already rendered
                // vector rasters and crop masks in the private preview document.
                Operation crop;
                crop.kind=Kind::crop;
                crop.area=job->previewArea;
                job->doc.savedSelections.clear();
                for(auto& layer:job->doc.layers) layer.vector.reset();
                if(!transform_document(job->doc,crop,nullptr,nullptr,job->stop)) break;
                job->selection=shift_selection(job->doc.bounds(),job->selection.get(),{-crop.area.left,-crop.area.top});
            }
            job->performed=transform_document(job->doc,job->operation,job->image.get(),job->selection.get(),job->stop);
            if(job->performed&&!job->stop.stop_requested()) job->refresh_composite();
            else job->previewArea={};
            break;
        }
        case Job::Type::layer: {
            Apartment com(COINIT_MULTITHREADED);
            if(!job->imports.empty()) {
                job->doc.require_capacity(size_t(job->doc.width)*job->doc.height*job->imports.size());
                for(const auto& path:job->imports) {
                    job->path=path;
                    const LayerChange change{LayerAction::import,path.wstring()};
                    change_layer(job->doc,change);
                    if(!job->recipeCommand.empty()) job->recipeCommand+=L"\r\n";
                    job->recipeCommand+=describe_layer(change);
                }
                job->path.clear();
                job->image=composite(job->doc);
            } else {
                if(!job->performed) job->performed=change_layer(job->doc,job->layer,job->selection.get());
                if(job->localVisibility) {
                    if(!job->visibilityArea) job->visibilityArea=visibility_bounds(job->doc);
                    if(IsRectEmpty(&*job->visibilityArea)) job->performed=false;
                    else job->limit_composite(*job->visibilityArea);
                    if(!job->performed||!IsRectEmpty(&job->compositeArea)) job->previewScale=1;
                }
#ifdef FW3_EDIT_MEASURE
                job->blendStart=PreviewClock::now();
#endif
                if(job->performed) job->refresh_composite();
                else job->compositeArea={};
#ifdef FW3_EDIT_MEASURE
                job->blendEnd=PreviewClock::now();
#endif
            }
            break;
        }
        case Job::Type::selection: {
            job->selection=select_document(job->doc,job->selection,job->select,job->image.get(),job->stop);
            break;
        }
        case Job::Type::clear:
            erase_selection(job->doc,job->selection.get());
            job->image=composite(job->doc);
            break;
        case Job::Type::move: {
            Apartment com(COINIT_MULTITHREADED);
            const bool raster=!job->doc.current().vector;
            move_pixels(job->doc,job->selection.get(),job->delta);
            if(raster&&job->doc.current().vector) job->selection.reset();
            if(!job->doc.current().vector)
                job->selection=shift_selection(job->doc.bounds(),job->selection.get(),job->delta);
            job->image=composite(job->doc);
            break;
        }
        case Job::Type::draw: {
            Apartment com(COINIT_MULTITHREADED);
            if(job->vector!=Job::Vector::none) {
                change_vector(job->doc,job->ink,job->vector==Job::Vector::create);
                job->performed=true;
            } else {
                job->performed=render_ink(job->doc,job->ink,job->selection.get(),job->image.get(),nullptr,
                                          job->stop,&job->bucketRegion);
                if(job->recolor) job->performed=true;
            }
            if(job->performed&&!job->stop.stop_requested()) job->refresh_composite();
            break;
        }
        case Job::Type::freeTransform: {
            if(job->objectTransform) {
                Apartment com(COINIT_MULTITHREADED);
                transform_vector(job->doc,job->affine);
            } else job->selection=transform_pixels(job->doc,*job->selection,job->affine,job->borderOnly,job->quality);
            if(!job->borderOnly) job->image=composite(job->doc);
            break;
        }
        case Job::Type::compose: job->refresh_composite(); break;
        case Job::Type::vectorGroup: {
            Apartment com(COINIT_MULTITHREADED);
            job->groupResult=change_vector_group(job->doc,std::wstring_view(job->recipeCommand).substr(13));
            job->image=composite(job->doc);
            break;
        }
        case Job::Type::copy:
            if(job->image) job->clipboardPayload.emplace(PixelExtraction{*job->image,job->selection.get()});
            else {
                const auto& layer=job->doc.current();
                job->clipboardPayload.emplace(PixelExtraction{*layer.image,job->selection.get(),&layer});
            }
            break;
        case Job::Type::paste: {
            Apartment com(COINIT_MULTITHREADED);
            if(job->importObject) {
                place_object(job->doc,load(job->path));
                job->recipeCommand=L"paste-file:object:center:"+job->path.wstring();
                job->image=composite(job->doc);
                break;
            }
            auto clipboard=read_clipboard(job->clipboardRevision,job->pasteAtOrigin);
            if(clipboard.changed) {
                job->pasteNotice=L"클립보드가 바뀌었습니다. 다시 붙여넣으세요.";
                break;
            }
            if(!clipboard.image) {
                job->pasteNotice=job->pasteAtOrigin?L"클립보드 이미지에 원래 위치가 없습니다.":L"클립보드에 이미지가 없습니다.";
                break;
            }
            job->image=std::move(clipboard.image);
            const bool newLayer=!job->newDocumentFromPaste;
            if(!newLayer) job->doc=make_document(job->image->width,job->image->height,0);
            else if(job->pasteAtOrigin) {
                job->delta=clipboard.origin;
                if(job->delta.x>=job->doc.width||job->delta.y>=job->doc.height) {
                    job->pasteNotice=L"원래 위치가 현재 캔버스 밖에 있습니다.";
                    break;
                }
            } else if(job->selection) job->delta={job->selection->bounds.left,job->selection->bounds.top};
            else job->delta={std::max(0,(job->doc.width-job->image->width)/2),
                            std::max(0,(job->doc.height-job->image->height)/2)};
            if(job->imageObject) {
                job->selection.reset();
                paste_object(job->doc,job->image,job->delta);
            } else {
                SelectionOp area;
                area.shape=Shape::rectangle;
                area.area=paste_pixels(job->doc,job->image,newLayer,job->delta);
                job->selection=select_region(job->doc.bounds(),nullptr,area,nullptr);
            }
            auto merged=composite(job->doc);
            job->path=unique_asset(L"레시피 에셋",L".fw3edit");
            job->recipeCommand=L"paste-file:"+std::wstring(job->imageObject?L"object:":newLayer?L"new:":L"active:")+
                std::to_wstring(job->delta.x)+L","+std::to_wstring(job->delta.y)+L":"+job->path.wstring();
            save_document(make_document(std::move(job->image)),job->path,false);
            job->image=std::move(merged);
            break;
        }
        case Job::Type::mask:
            edit_mask(job->doc,job->recipeCommand,job->selection.get(),job->stop);
            if(!job->stop.stop_requested()) job->image=composite(job->doc);
            break;
        case Job::Type::recovery: {
            Apartment com(COINIT_MULTITHREADED);
            save_document(job->doc,job->path,true,job->recovery.get());
            break;
        }
        case Job::Type::batch: {
            Apartment com(COINIT_MULTITHREADED);
            job->batch=batch_recipe(job->path,{job->output.path,Format(job->output.format),job->jpeg},
                job->commands,job->batchPreview,job->stop);
            break;
        }
        case Job::Type::save: {
            Apartment com(COINIT_MULTITHREADED);
            if(job->show) save_show(job->output.path,*job->show,job->output.replace,job->stop);
            else if(Format(job->output.format)==Format::project)
                save_document(job->doc,job->output.path,job->output.replace,nullptr,job->stop);
            else if(job->saveTarget==SaveTarget::mask)
                save_mask_image(*job->image,job->output.path,Format(job->output.format),job->output.replace,job->stop);
            else if(job->saveTarget==SaveTarget::layerSelection) {
                const auto& active=job->doc.current();
                save(PixelExtraction{*active.image,job->selection.get(),&active},job->output.path,
                    Format(job->output.format),job->output.replace,job->jpeg,job->stop);
            } else if(job->saveTarget==SaveTarget::selection)
                save(PixelExtraction{*job->image,job->selection.get()},job->output.path,
                    Format(job->output.format),job->output.replace,job->jpeg,job->stop);
            else {
                auto pixels=resize_export(job->image,job->exportSize,job->stop);
                if(!pixels) throw HResultError(E_ABORT,"Resize export");
                save(*pixels,job->output.path,Format(job->output.format),job->output.replace,job->jpeg,job->stop);
            }
            break;
        }
        }
    } catch (const HResultError& error) {
        job->errorResult=error.result;
        job->error=error.what();
    } catch (const std::exception& error) { job->error = error.what(); }
    if(job->type==Job::Type::open&&job->stop.stop_requested()) {
        job->image.reset();
        job->doc={};
    }
    auto* released = job.release();
    if (!PostMessageW(released->owner, jobDone, 0, reinterpret_cast<LPARAM>(released))) delete released;
}

std::wstring quote(std::wstring_view text) {
    std::wstring result(1, L'\'');
    for (const auto c : text) {
        result += c;
        if (c == L'\'') result += c;
    }
    return result + L"'";
}

class Window {
public:
    HWND handle{};
    Path startPath;
    HANDLE liveProcess{};
    void ipc_command(std::string_view cmd,fw3::ipc::Reply& reply);
    size_t notifiedRevision_{},notifiedTab_{};
    unsigned liveFrames{};
    std::shared_ptr<Playback> playback;
    bool show_key(const MSG& msg) {
        if(taskStop_&&msg.message==WM_KEYDOWN&&msg.wParam==VK_ESCAPE) {
            if(taskStop_->request_stop()) {
                note_=L"작업 취소 중…";
                update_canvas_name();
                invalidate_status();
            }
            return true;
        }
        if(!playback||msg.message!=WM_KEYDOWN||(msg.wParam!=VK_SPACE&&msg.wParam!=VK_END)) return false;
        if(msg.lParam&(1LL<<30)) return true;
        if(msg.wParam==VK_END) playback->skip=true;
        else playback->paused=!playback->paused;
        show_status();
        return true;
    }
    void show_status() {
        note_=playback->skip?L"완성 화면으로 이동 중":playback->paused?L"일시 정지":L"드로잉 쇼";
        note_+=L"  ·  "+std::to_wstring(playback->frame)+L" / "+std::to_wstring(playback->total);
        SetWindowTextW(view_,note_.c_str());
        invalidate_status();
    }
    void invalidate_status() const {
        RECT status{};
        GetClientRect(handle,&status);
        status.top=statusTop_;
        InvalidateRect(handle,&status,FALSE);
    }
    ~Window() {if(liveProcess) CloseHandle(liveProcess);}
    static LRESULT CALLBACK main_proc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK canvas_proc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK layers_proc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
    static LRESULT CALLBACK layers_drop_proc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
    bool text_target(HWND target) const;
    bool dispatch_object_keys(const MSG& message) const;
    bool dispatch_alt(const MSG& message) {
        if(message.wParam!=VK_MENU||editing_options()||text_target(message.hwnd)) return false;
        const bool down=message.message==WM_SYSKEYDOWN||message.message==WM_KEYDOWN;
        if(!down&&message.message!=WM_SYSKEYUP&&message.message!=WM_KEYUP) return false;
        if(!alt_picker_tool()) return false;
        if(altDown_!=down) SendMessageW(view_,down?WM_SYSKEYDOWN:WM_SYSKEYUP,VK_MENU,message.lParam);
        return true;
    }
    bool editing_object() const {return draftDocument_.has_value();}
    bool editing_options() const {return editing_object()||options_.has_value()||optionRunning_;}
private:
    struct Tab {
        Tab()=default;
        Tab(const Tab&)=delete;
        Tab& operator=(const Tab&)=delete;
        Tab(Tab&&)=default;
        Tab& operator=(Tab&&)=default;
        Document document;
        std::shared_ptr<Image> image;
        Path path,source,recoveryPath;
        // Stays with the tab when earlier tabs are removed or the vector grows.
        std::shared_ptr<RecoveryRead> writer;
        ULONGLONG checkpointAt{};
        std::deque<Path> recoveryVersions;
        UINT sourceFrames{};
        SIZE baseSize{};
        Pixel baseColor{};
        std::deque<Entry> history;
        std::vector<std::wstring> operations;
        SelectionPtr selection,deselected;
        std::optional<Operation> lastEffect;
        std::optional<size_t> saved=0,recoveryRevision;
        size_t dropped{},cursor{},revision{},serial{},historyBytes{};
        ULONGLONG changedAt{};
        POINT pan{};
        double zoom=1.;
        bool fit=true,sourceReplaced{},editingMask{},viewingMask{};
        std::wstring title;
    };
    std::vector<Tab> tabs_;
    size_t activeTab_{};
    bool closeAll_{};
    HWND view_{}, list_{}, layers_{};
    ui::Tabs tabsControl_;
    std::array<HWND, count-open> buttons_{};
    std::array<ui::ToolIcon,count-open> buttonIcons_{};
    ui::ToolIcon cursorIcon_{},cachedIcon_{};
    HCURSOR toolCursor_{},cursorBase_{};
    UINT cursorDpi_{};
    HCURSOR tool_cursor(HCURSOR base);
    std::array<HWND, layerCommandEnd-layerAdd> layerButtons_{};
    std::array<HWND,2> layerViews_{};
    std::vector<int> layerRows_;
    std::array<int,std::size(layerGroupNames)> groupCounts_{};
    unsigned collapsedGroups_{};
    bool groupedLayers_{};
    struct Thumb {
        std::array<Pixel,32*24> pixels{};
        bool ready{};
    };
    struct LayerDrag {
        POINT origin{},last{};
        int row=-1,slot=-1;
        bool moving{};
    } layerDrag_;
    std::vector<Thumb> thumbs_;
    ui::Context appearance_;
    ui::ToolbarLayout toolbar_,optionToolbar_;
    std::array<ui::DockPane,3> panes_;
    ui::ColorPicker colors_;
    std::unique_ptr<ui::ColorPicker> effectPicker_;
    bool effectColorOpen_{};
    ui::ColorSlot paintSlot_{};
    bool rightGesture_{};
    bool temporary_picker() const {return altDown_&&alt_picker_tool();}
    bool alt_picker_tool() const {
        return (tool_==Mode::brush||tool_==Mode::pencil||tool_==Mode::erase||
                          tool_==Mode::bucket||tool_==Mode::gradient);
    }
    bool paint_tool() const {
        return tool_==Mode::brush||tool_==Mode::pencil||tool_==Mode::bucket||
            tool_==Mode::gradient||tool_==Mode::pattern||tool_==Mode::clone||tool_==Mode::picker;
    }
    std::array<unsigned,2> paletteModes_{};
    PatternKind pattern_{};
    int patternSize_=16;
    ui::Theme theme_ = ui::Theme::light;
    Canvas canvas_;
    std::shared_ptr<Image> image_;
    Document doc_;
    HWND textInput_{},optionsPane_{};
    std::vector<HWND> visibleOptions_;
    int mainBarHeight_{},optionTitleWidth_{};
    bool optionsHidden_{};
    const wchar_t* optionTitle_=L"";
    std::shared_ptr<const Ink> inspectedObject_;
    std::optional<ObjectProperties> objectProperties_;
    TextArtwork caretText_;
    std::vector<DWRITE_HIT_TEST_METRICS> textSelection_;
    Ink caretInk_;
    RECT textDraftBounds_{};
    POINT inputPosition_{};
    DWORD textAnchor_{};
    bool textSelecting_{},textComposing_{},settingObjectFields_{},textCaretAtStart_{};
    HWND wheelOption_{};
    int wheelOptionDelta_{};
    std::optional<Document> draftDocument_;
    std::optional<OptionSession> options_;
    std::vector<std::pair<int,const wchar_t*>> optionLabels_;
    std::unique_ptr<Job> optionResult_,applyingLayer_;
    std::shared_ptr<Image> retiredComposite_;
    size_t retiredRevision_{};
    // A brief two-frame window for repeated layer edits and immediate undo.
    // Never keep a layer, a history image, or more than one private composite.
    void retire_composite(size_t revision,UINT lifetime=750) {
        if(image_.use_count()!=1||image_->count()<4u*1024*1024||image_->count()>32u*1024*1024) return;
        MEMORYSTATUSEX memory{sizeof(MEMORYSTATUSEX)};
        if(!GlobalMemoryStatusEx(&memory)||memory.dwMemoryLoad>=90||
           memory.ullAvailPhys<4*image_->count()*sizeof(Pixel)) return;
        if(!SetTimer(handle,compositeReleaseTimer,lifetime,nullptr)) return;
        retiredRevision_=revision;
        retiredComposite_=std::move(image_);
    }
    UINT comparison_lifetime() const {
        const auto elapsed=GetTickCount64()-changedAt_;
        return elapsed>250&&elapsed<=2000?UINT(elapsed)+500:750;
    }
    void compare_frames(size_t revision,const std::shared_ptr<Image>& next,UINT lifetime) {
        canvas_.switch_visibility(image_,next);
        retire_composite(revision,lifetime);
        if(!retiredComposite_&&!SetTimer(handle,compositeReleaseTimer,lifetime,nullptr))
            canvas_.drop_visibility();
    }
    void release_composite() {
        canvas_.drop_visibility();
        KillTimer(handle,compositeReleaseTimer);
        retiredComposite_.reset();
    }
    std::optional<std::stop_source> optionStop_;
    std::optional<std::stop_source> taskStop_;
    bool opening_{};
    size_t optionRevision_{};
#ifdef FW3_EDIT_MEASURE
    PreviewClock::time_point layerInput_{},retryStart_{},layerLaunch_{};
#endif
    bool optionRunning_{},optionQueued_{},closePending_{};
    bool draftDirty_{},draftSampled_{};
    Pixel draftPaletteIn_{},draftPaletteOut_{};
    SelectionPtr mask_,deselected_;
    SelectionOp gesture_;
    SelectionOp polygon_;
    LPARAM polygonPointer_{};
    Combine combine_ = Combine::replace;
    bool sampleMerged_{true}, globalWand_{};
    bool bucketMerged_{},bucketGlobal_{},gradientRadial_{},gradientUseOut_{};
    std::vector<GradientStop> gradientStops_;
    size_t gradientStop_{};
    int bucketTolerance_{};

    int sampleRadius_{}, tolerance_{20};
    Path path_, source_;
    UINT sourceFrameCount_{};
    SIZE baseSize_{};
    Pixel baseColor_{};
    std::deque<Entry> entries_;
    std::vector<std::wstring> operations_;
    size_t dropped_{}, cursor_{}, revision_{}, serial_{};
    size_t historyBytes_{},listedHistory_{},listedDropped_{};
    bool historyNeedsReset_=true;
    bool sourceReplaced_{};
    std::optional<size_t> saved_ = 0;
    std::optional<PixelPatch> painting_;
    std::optional<Document> beforeStroke_;
    bool editingMask_{},viewingMask_{},qualitySelection_{true};
    Path recoveryPath_;
    std::deque<Path> recoveryVersions_;
    std::optional<size_t> recoveryRevision_;
    ULONGLONG changedAt_{};
    ULONGLONG recoveryWake_{};
    std::shared_ptr<RecoveryRead> recovery_;
    bool recovering() const {
        return recovery_&&!recovery_->cancelled&&activeTab_<tabs_.size()&&tabs_[activeTab_].writer==recovery_;
    }
    bool foreground_busy() const {return busy_&&!recovering();}
    void yield_recovery(bool stroke=false) {
        if(!recovering()) return;
        if(!stroke||editingMask_||!recovery_->protectedLayer||
           recovery_->protectedLayer!=doc_.current().image.get()) recovery_->interrupt();
        busy_=false;
    }
    void mark_changed() {
        changedAt_=GetTickCount64();
        auto& due=tabs_[activeTab_].checkpointAt;
        if(!dirty()||recoveryRevision_==revision_) due=0;
        else if(!due) due=changedAt_+checkpointInterval;
        if(!recoveryWake_||!due) schedule_recovery();
    }
    bool copyPending_{};
    std::optional<ClipboardVersion> copiedClipboard_;
    int queuedPaste_{};
    Operation brushOp_;
    int brushDynamics_{},brushTaper_{};
    StrokeStart brushStart_;
    void repaint_brush(Patch* patch);
    DWORD brushTime_{};
    struct LastPaint {
        Mode mode;
        size_t layer;
        ui::ColorSlot slot;
        bool twoColors;
        std::optional<Ink> ink;
        SelectionPtr bucketRegion{};
        std::optional<Ink> preview{};
    };
    std::optional<LastPaint> lastPaint_;
    ULONGLONG lastColorFrame_{};
    void recolor_last();
    std::optional<StrokeStabilizer> strokeStabilizer_;
    int strokeStabilizerStrength_{};
    std::optional<POINT> cloneSource_;
    std::shared_ptr<Image> cloneMergedImage_;
    Patch cloneMergedOriginal_;
    StrokeCoverage brushCoverage_;
    void clear_stroke_sources() {
        cloneMergedImage_.reset();
        cloneMergedOriginal_=Patch{};
        brushCoverage_=StrokeCoverage{};
    }
    bool clonePicking_{},cloneSampleMerged_{};
    Mode tool_ = Mode::brush;
    HWND checkedTool_{};
    TransformDrag transforming_;
    std::optional<TransformDrag> pendingTransform_;
    std::optional<POINT> pendingMove_;
    std::deque<POINT> queuedNudges_;
    bool nudging_{};
    std::optional<Operation> lastEffect_;
    ULONGLONG lastTransformPaint_{};
    bool objectSelected_{},borderOnly_{},antsRunning_{},altDown_{};
    uint64_t objectGroup_{};
    bool groupMoving_{},groupChoosing_{},groupAdd_{},groupPending_{};
    POINT groupStart_{},groupDelta_{};
    RECT groupBox_{};
    int diameter_ = 12;
    int textSize_=32;
    int cornerRadius_=defaultCornerRadius;
    bool shapeOutlineDefault_=true;
    TextStyle textStyle_{};
    std::vector<TextFamily> textFamilies_;
    bool fontListStale_{true};
    InkKind shape_=InkKind::rectangle;
    Ink drawing_;
    std::optional<Ink> pendingGradient_;
    bool antialias_=true,drawingShape_{};
    bool smoothBrush_{true};
    unsigned brushPreset_{};
    LPARAM shapePointer_{};
    POINT anchor_{}, previous_{}, panStart_{}, panOffset_{}, moveDelta_{}, moveBase_{};
    RECT cropArea_{};
    size_t cropRatio_{};
    std::wstring note_,windowTitle_,canvasName_,sampleNotice_;
    bool choosing_{}, moving_{}, panning_{}, busy_{}, fit_{true}, panesReady_{};
    double zoom_{1.0};
    int barHeight_{}, statusTop_{}, viewControlsLeft_{};
    std::optional<POINT> cursorPosition_,pickerPoint_;
    std::wstring pickerPreview_;
    bool picker_key(WPARAM key);
    void clear_picker_point();
    void follow_picker();
    void clear_sample_notice() {
        if(note_==sampleNotice_) note_.clear();
        sampleNotice_.clear();
        invalidate_status();
    }
    void pick_color(POINT p,bool secondary,bool merged);
    bool trackingCursor_{};
    WorkspaceLayout workspace_;
    bool pixelGrid_{};
    std::array<RECT,2> splitters_{};
    std::array<HWND,2> dividers_{};
    int originalWidth_{},resizeStartWidth_{},resizeMaxWidth_{};
    void resize_panel(const ui::PaneResize& event);
    ui::DockPane& pane(int id) {return panes_[id-layersPane];}
    const ui::DockPane& pane(int id) const {return panes_[id-layersPane];}
    HWND button(int id) const { return id>=layerAdd ? layerButtons_[id-layerAdd] : buttons_[id-open]; }
    bool dirty() const { return !saved_ || revision_ != *saved_; }
    void init();
    void style();
    void layout();
    void layout_workspace(const ui::PaneLayoutPaint* frame=nullptr);
    void layout_options(bool resize=false);
    void sync_object_inspector();
    void load_object_fields(Ink ink,bool editing);
    void start_object_draft(bool focusText);
    static LRESULT CALLBACK options_pane_proc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
    void create_object_controls();
    void update_object_options();
    void object_option_command(int id,int notice);
    void create_option_controls();
    void begin_options(OptionMode mode);
    void end_options(bool apply);
    void option_command(int id,int notice);
    void paint_tone_graph(const DRAWITEMSTRUCT& item) const;
    bool set_alpha_source(Pixel color);
    void queue_option_preview();
    void launch_option_preview();
    RECT comparison_bounds() const {
        auto area=doc_.current().content;
        if(IsRectEmpty(&area)) return {};
        const auto mode=options_->mode;
        // Include the full range of both the previous and the next preview.
        if(mode==OptionMode::blur) InflateRect(&area,filterRadiusLimit,filterRadiusLimit);
        if(mode==OptionMode::pixelate) InflateRect(&area,pixelateBlockLimit-1,pixelateBlockLimit-1);
        const auto clip=mask_&&!mask_option(mode)?mask_->bounds:doc_.bounds();
        IntersectRect(&area,&area,&clip);
        return area;
    }
    std::unique_ptr<Job> option_job(bool preview,OptionIssue* issue=nullptr) const;
    void flag_option(OptionIssue issue);
    void update_text_cursor(Overlay& overlay,TextCursor& cursor);
    D2D1::Matrix3x2F text_projection() const;
    void select_canvas_text(LPARAM position,bool start);
    static LRESULT CALLBACK text_input_proc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
    static LRESULT CALLBACK numeric_button_proc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
    void update_options();
    void layout_pane(int id);
    void save_panes();
    void apply_panes(bool defaults);
    Pixel inside() const {return colors_.color(ui::ColorSlot::primary);}
    Pixel outside() const {return colors_.color(ui::ColorSlot::secondary);}
    Pixel paint_color() const {return colors_.color(paintSlot_);}
    Pixel opposite_paint_color() const {
        return colors_.color(paintSlot_==ui::ColorSlot::primary?ui::ColorSlot::secondary:ui::ColorSlot::primary);
    }
    void palette_menu(ui::ColorSlot slot,HWND anchor);
    void apply_palette(Ink& ink) const;
    void commit_ink(Ink ink,bool editVector=false);
    void edit_vector();
    void begin_object_edit(Ink ink,bool editing);
    void finish_object_edit(bool apply);
    void refresh_object_preview();
    void update_object_colors();
    size_t pick_object(LPARAM position,POINT* hit=nullptr) const;
    void select_object(size_t index,POINT hit);
    void select_layer_object(size_t index,std::optional<POINT> seed={});
    void clear_raster_object();
    bool begin_group_pointer(LPARAM lp);
    void select_group(uint64_t selection);
    RECT object_group_bounds() const;
    void group_command(std::wstring_view action);
    bool can_edit_pixels();
    bool can_edit_layer();
    void place_text(POINT position);
    void update(bool rebuild=false,bool rebuildLayers=true);
    void update_layers(bool rebuild,bool refreshThumbnails=true);
    void update_layer_drag(POINT point,bool scroll=false);
    void cancel_layer_drag();
    void thumbnail(size_t index);
    void update_thumbnail(size_t index);
    RECT thumbnail_rect(RECT row) const;
    void paint_layer_row(const DRAWITEMSTRUCT& row);
    void toggle_group(int row);
    void paint_history_row(const DRAWITEMSTRUCT& row);
    void refresh_pixels(RECT area,const Patch* patch=nullptr,const StrokeDamage* damage=nullptr);
    void selection_change(SelectionOp operation);
    bool record_selection(const wchar_t* title,std::wstring command,SelectionPtr next,bool remember=false);
    void move_by(POINT delta);
    void nudge(POINT delta);
    bool translate_selection(POINT delta);
    void layer_change(LayerChange change);
    void import_layers(std::vector<Path> paths);
    void handle_drop(HDROP drop,bool intoLayers);
    void layer_command(int id,int notice);
    void redraw(RECT dirtyPixels = {});
    bool stationary_selection() const {
        return image_&&mask_&&!editingMask_&&!viewingMask_&&!pickerPoint_&&
            (tool_==Mode::brush||tool_==Mode::pencil||tool_==Mode::erase);
    }
    RECT selection_dirty() const {
        return selection_damage(*image_,image_rect(),mask_->bounds,appearance_.px(1));
    }
    bool partial_stroke() const {
        return painting_&&(!mask_||stationary_selection())&&!editingMask_&&!viewingMask_&&tool_!=Mode::clone;
    }
    void render(HDC dc,RECT damage);
    RECT image_rect() const;
    RECT image_rect(const Image& image) const;
    POINT point(LPARAM lp) const;
    POINT snap(POINT p) const;
    void hide_canvas_options();
    void report_error(std::wstring text);
    void pointer_down(UINT msg, LPARAM lp);
    void pointer_move(LPARAM lp,WPARAM keys=0);
    void paint_stroke_point(POINT p);
    void pointer_up();
    void finish_stroke();
    TransformFrame transform_frame() const;
    bool polygon_close_point(LPARAM lp) const;
    POINT polygon_target(LPARAM lp) const;
    void polygon_click(LPARAM lp,bool complete=false);
    void finish_polygon();
    size_t crop_ratio() const;
    TransformBox screen_box(const TransformFrame& frame,const Affine& change) const;
    D2D1_POINT_2F pointer_position(LPARAM lp) const;
    int hit_handle(const TransformFrame& frame,LPARAM lp) const;
    bool begin_transform(LPARAM lp);
    void update_transform(LPARAM lp,WPARAM keys);
    void update_shape_drag(LPARAM lp);
    Combine selection_hint_mode() const;
    void commit_transform(TransformDrag drag);
    void selection_animation(bool visible);
    RECT cursor_status_bounds() const;
    void paint_cursor_status(HDC dc,RECT bounds) const;
    void zoom_at(double value, POINT around);
    void refresh_zoom();
    ULONGLONG lastZoomFrame_{};
    bool zoomPending_{};
    void update_canvas_name();
    RECT zoom_selection_bounds() const;
    void open_path(Path path);
    void save_to(bool choose, bool closeAfter = false, SaveTarget target=SaveTarget::document);
    void export_with_preview();
    void swap_tab(Tab& tab);
    void switch_tab(size_t index);
    void reset_tab_view();
    void close_document(bool all);
    void finish_close_document();
    void import_mask(bool alpha);
    void set_mask_view(bool shown);
    void start(std::unique_ptr<Job> job, const wchar_t* status);
    void completed(std::unique_ptr<Job> job,bool keepPreviewTiles=false);
    void reset_document(Document doc,std::shared_ptr<Image> image,Path path,Pixel background);
    void push(Entry entry,std::wstring command,bool content);
    std::wstring with_layer(std::wstring command) const;
    void travel(size_t goal);
    void copy_recipe();
    void clipboard_command(int id,std::optional<ClipboardVersion> expected={});
    void batch_command();
    void recovery_tick();
    void schedule_recovery(UINT overdueDelay=USER_TIMER_MINIMUM);
    void restore_latest(bool automatic=false);
    void clear_recovery();
    void append_menu_items(HMENU target,int id,std::span<const MenuItem> items,int selected);
    int menu(int id,std::span<const MenuItem> items,int selected);
    int menu(int id,std::initializer_list<MenuItem> items,int selected=0) {
        return menu(id,std::span(items.begin(),items.size()),selected);
    }
    void command(int id, int notice);
    LRESULT message(UINT msg, WPARAM wp, LPARAM lp);
    LRESULT canvas_message(UINT msg, WPARAM wp, LPARAM lp);
};

void Window::init() {
    for(auto& bar:dividers_) {
        bar=ui::create_pane_divider(handle,appearance_,ui::DividerDirection::vertical);
        if(!bar) throw std::runtime_error("Pane divider");
    }
    theme_ = ui::read_theme(profile);
    groupedLayers_=ui::read_setting(profile,L"LayerGroupView",0)!=0;
    pixelGrid_=ui::read_setting(profile,L"PixelGrid",0)!=0;
    cloneSampleMerged_=ui::read_setting(profile,L"CloneSampleMerged",0)!=0;
    if(!pane(layersPane).create(handle,layersPane,L"레이어",{210,210},{286,440}) ||
       !pane(historyPane).create(handle,historyPane,L"편집 히스토리",{184,162},{254,340}) ||
       !pane(colorsPane).create(handle,colorsPane,L"색상 선택기",{ui::ColorPicker::dualWidth,218},{288,380},false) ||
       !colors_.create(pane(colorsPane).window(),handle,pane(colorsPane).ui(),colorControl,L"안 색",L"밖 색",true))
        throw std::runtime_error("Could not create dock panels");
    view_ = CreateWindowExW(WS_EX_CONTROLPARENT, canvasClass, L"이미지 캔버스", WS_CHILD | WS_VISIBLE | WS_TABSTOP |
                            WS_CLIPSIBLINGS | WS_CLIPCHILDREN, 0,0,0,0,handle,nullptr,nullptr,this);
    if(!tabsControl_.create(handle,GetModuleHandleW(nullptr),documentTabs,appearance_))
        throw std::runtime_error("Create document tabs");
    optionsPane_=CreateWindowExW(WS_EX_CONTROLPARENT,L"STATIC",L"도구 옵션",
        WS_CHILD|WS_CLIPCHILDREN|WS_CLIPSIBLINGS|SS_NOTIFY,0,0,0,0,handle,nullptr,nullptr,nullptr);
    if(!optionsPane_||!SetWindowSubclass(optionsPane_,options_pane_proc,1,reinterpret_cast<DWORD_PTR>(this)))
        throw std::runtime_error("Create options toolbar");
    list_ = CreateWindowExW(0, L"LISTBOX", L"편집 히스토리", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL |
                            WS_CLIPSIBLINGS | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT |
                            LBS_OWNERDRAWFIXED | LBS_HASSTRINGS, 0,0,0,0,pane(historyPane).window(),
                            reinterpret_cast<HMENU>(listHistory),nullptr,nullptr);
    layers_=CreateWindowExW(0,L"LISTBOX",L"레이어",WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_VSCROLL|
        WS_CLIPSIBLINGS|LBS_NOTIFY|LBS_OWNERDRAWVARIABLE|LBS_HASSTRINGS|LBS_NOINTEGRALHEIGHT,0,0,0,0,pane(layersPane).window(),
        reinterpret_cast<HMENU>(listLayers),nullptr,nullptr);
    (void)ui::style_scrollbars(pane(historyPane).ui(),list_);
    (void)ui::style_scrollbars(pane(layersPane).ui(),layers_);
    SetWindowSubclass(layers_,layers_proc,1,reinterpret_cast<DWORD_PTR>(this));
    for(const auto target:{pane(layersPane).window(),layers_}) {
        if(!SetWindowSubclass(target,layers_drop_proc,1,reinterpret_cast<DWORD_PTR>(this)))
            throw std::runtime_error("Register layer file drops");
        DragAcceptFiles(target,TRUE);
    }
    struct Item { const wchar_t* text; ui::ToolIcon icon; ui::ToolLabel form; };
    using I = ui::ToolIcon;
    using F = ui::ToolLabel;
    constexpr Item items[] = {
        {L"열기 (Ctrl+O)", I::folder, F::iconOnly}, {L"저장 (Ctrl+S)", I::save, F::iconOnly},
        {L"히스토리 표시", I::history, F::iconOnly}, {L"설정", I::settings, F::iconMenu},
        {L"새 이미지 (Ctrl+N)", I::newFile, F::iconOnly},
        {L"실행 취소 (Ctrl+Z)", I::restore, F::iconOnly}, {L"다시 실행 (Ctrl+Y)", I::redo, F::iconOnly},
        {L"브러시 (B) · Alt 스포이드", I::brush, F::iconOnly}, {L"지우개 (E) · Alt 스포이드", I::eraser, F::iconOnly},
        {L"사각형 선택 (S) · Shift+S 다음 선택 도구", I::marquee, F::iconOnly}, {},
        {L"획 굵기", I::strokeWidth, F::menu}, {L"이미지 크기 및 방향", I::imageResize, F::iconMenu},
        {L"축소 (Ctrl+-)", I::zoomOut, F::iconOnly}, {L"보기 배율", I::fullscreen, F::iconMenu},
        {L"확대 (Ctrl++)", I::zoomIn, F::iconOnly}, {},
        {L"스포이드 (K) · 방향키 이동, Enter 왼쪽 색, Shift+Enter 오른쪽 색",I::eyedropper,F::iconOnly}, {L"타원 선택",I::ellipseSelect,F::iconOnly},
        {L"올가미 선택 (L)",I::lasso,F::iconOnly}, {L"마술봉 선택",I::wand,F::iconOnly},
        {L"선택 결합 방식 및 편집",I::selectionOptions,F::menu},
        {L"색상 샘플링 및 마술봉 옵션",I::filter,F::menu},
        {},
        {L"텍스트 (T)",I::textTool,F::iconOnly}, {L"도형 (O)",I::shapeTool,F::iconOnly},
        {L"도형 종류",I::shapeTool,F::menu}, {L"부드럽게",I::shapeTool,F::toggle},
        {L"텍스트 크기",I::textTool,F::menu},
        {L"채우기 (F) · Alt 스포이드",I::fillBucket,F::iconOnly}, {L"그라데이션 (G) · Alt 스포이드",I::gradient,F::iconOnly},
        {L"그라데이션 방식",I::gradient,F::menu}, {L"그라데이션 끝 색",I::palette,F::menu},
        {L"그리드 및 자석",I::grid,F::iconMenu},
        {L"객체 선택 (V) · Alt+드래그로 복제",I::objectPointer,F::iconOnly}, {L"선택 변형 대상",I::selectionOptions,F::menu},
        {L"객체 삽입",I::layerAdd,F::iconMenu}, {L"다른 이름으로 저장 (Ctrl+Shift+S)",I::saveAs,F::iconOnly},
        {L"이미지 파일 삽입",I::imageInsert,F::iconMenu},
        {L"옵션 툴바 표시 또는 숨기기",I::selectionOptions,F::iconOnly},
        {L"화살표",I::annotationArrow,F::iconOnly},{L"반투명 강조 표시",I::highlight,F::iconOnly},
        {L"자르기 (C)",I::crop,F::iconOnly},
        {L"다각형 올가미 (Shift+L)",I::polygonLasso,F::iconOnly},
        {L"연필 (P) · 1 px · Alt 스포이드",I::edit,F::iconOnly},
        {L"복제 도장 · Ctrl+클릭으로 원본 지정",I::cloneStamp,F::iconOnly},
        {L"원본 지정",I::eyedropper,F::toggle},
        {L"합성 기준",I::picture,F::toggle},
        {L"클립보드",I::clipboard,F::iconMenu},
        {L"색상 및 사진 보정",I::toneCurve,F::iconMenu},
        {L"이미지 효과",I::sparkles,F::iconMenu},
        {L"합성 및 내보내기",I::exportFile,F::iconMenu},
        {L"패턴 종류",I::grid,F::menu},{L"패턴 크기",I::dimensionWidth,F::menu},
        {L"브러시 종류",I::brush,F::menu},
    };
    constexpr Item layerItems[] = {
        {L"레이어 추가 (Ctrl+Shift+N)",I::layerAdd,F::iconOnly},
        {L"이미지를 레이어로 가져오기 · 파일을 이 패널에 끌어놓을 수 있습니다",I::folder,F::iconOnly},
        {L"레이어 복제",I::files,F::iconOnly}, {L"레이어 삭제",I::remove,F::iconOnly},
        {L"레이어 위로 이동",I::up,F::iconOnly}, {L"레이어 아래로 이동",I::down,F::iconOnly},
        {L"아래 레이어와 병합",I::layerMerge,F::iconOnly}, {L"레이어 속성과 마스크",I::settings,F::iconMenu},
    };
    style();
    const auto create_button=[&](int id,const Item& item) {
        const bool tool=(id>=brush && id<=selectTool)||(id>=picker && id<=wandTool)||
            id==textTool||id==shapeTool||id==bucketTool||id==gradientTool||id==objectTool||
            id==arrowTool||id==highlighterTool||id==cropTool||id==polygonTool||id==pencilTool||id==cloneTool;
        const DWORD kind = item.form==ui::ToolLabel::toggle?BS_CHECKBOX:tool?BS_RADIOBUTTON:BS_PUSHBUTTON;
        const bool local=id>=layerAdd && id<layerCommandEnd;
        const bool option=id==brushSize || id==selectionMenu || id==pickerMenu ||
            (id>=shapeMenu && id<=textSizeMenu) || id==gradientMode || id==gradientEnd || id==transformTarget||
            id==clonePick||id==cloneSampleMerged||id==patternTypeMenu||id==patternSizeMenu||id==brushPresetMenu;
        const auto parent=local?pane(layersPane).window():option?optionsPane_:handle;
        auto control = CreateWindowExW(0, L"BUTTON", item.text, WS_CHILD | (option?0:WS_VISIBLE) | WS_TABSTOP |
            WS_CLIPSIBLINGS | kind, 0,0,0,0,parent,reinterpret_cast<HMENU>(UINT_PTR(id)),nullptr,nullptr);
        (void)ui::style_tool_button(control,local?pane(layersPane).ui():appearance_,item.icon,item.form,option);
        ui::add_tooltip(control, item.text);
        return control;
    };
    static_assert(std::size(items)==count-open);
    for (size_t i=0;i<std::size(items);++i)
        if(items[i].text) {
            buttons_[i]=create_button(int(i)+open,items[i]);
            buttonIcons_[i]=items[i].icon;
        }
    for(const int id:{brushSize,textSizeMenu,pickerMenu})
        SetWindowSubclass(button(id),numeric_button_proc,1,reinterpret_cast<DWORD_PTR>(this));
    for (size_t i=0;i<std::size(layerItems);++i) layerButtons_[i]=create_button(int(i)+layerAdd,layerItems[i]);
    constexpr const wchar_t* views[]{L"레이어",L"그룹 보기"};
    for(int i=0;i<int(layerViews_.size());++i) {
        auto& panel=pane(layersPane);
        const auto control=CreateWindowExW(0,L"BUTTON",views[i],WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_CLIPSIBLINGS|
            BS_RADIOBUTTON,0,0,0,0,panel.window(),reinterpret_cast<HMENU>(INT_PTR(layerStackView+i)),nullptr,nullptr);
        layerViews_[i]=control;
        (void)ui::style_tool_button(control,panel.ui(),I::layerAdd,F::segment);
        ui::add_tooltip(control,views[i]);
    }
    apply_panes(false);
    panesReady_=true;
    toolbar_.attach(handle, appearance_, profile);
    optionToolbar_.attach_file(optionsPane_,appearance_,(data_folder(L"")/L"OptionsToolbar.dat").c_str(),0);
    DragAcceptFiles(handle, TRUE);
    layout();
    update(true);
    PostMessageW(handle,initialOpen,0,0);
}

void Window::style() {
    (void)appearance_.update_resources(GetDpiForWindow(handle), theme_);
    appearance_.apply_window_theme(handle);
    tabsControl_.appearance();
    for(auto& pane : panes_) pane.style(theme_);
    for (const auto b : buttons_) if (b) appearance_.set_font(b);
    if(optionsPane_) {
        for(auto control=GetWindow(optionsPane_,GW_CHILD);control;control=GetWindow(control,GW_HWNDNEXT))
            appearance_.set_font(control);
        InvalidateRect(optionsPane_,nullptr,FALSE);
    }
    appearance_.release_previous_fonts();
}

void Window::layout() {
    if(!button(open)) return;
    RECT client{};
    GetClientRect(handle,&client);
    const auto px=[&](int size){return appearance_.px(size);};
    constexpr int pad=ui::space::xs, width=ui::metrics::toolbarButton;
    constexpr int slot=width+pad, row=ui::metrics::toolbarRow;
    const int y=px((row-width)/2);
    const auto pin=[&](int id,int x,int buttonWidth=ui::metrics::toolbarButton) {
        ui::place(button(id),{x,y,x+px(buttonWidth),y+px(width)});
    };
    pin(open,px(pad));
    pin(makeNew,px(pad+slot));
    pin(insertObject,px(pad+2*slot),slot);
    pin(saveFile,px(pad+3*slot+pad));
    pin(saveAsButton,px(pad+4*slot+pad));

    const int pinnedLeft=client.right-px(pad)-px(width);
    pin(settings,pinnedLeft);
    pin(history,pinnedLeft-px(slot));
    pin(toggleToolOptions,pinnedLeft-px(2*slot));
    const int groupStart=px(2*pad+5*slot+commandGroupGap);
    const int groupEnd=pinnedLeft-px(2*slot+commandGroupGap);
    toolbar_.place({groupStart,y,groupEnd,y+px(width)},{
        {{button(undo),width},{button(redo),width}},
        {{button(brush),width},{button(pencilTool),width},{button(bucketTool),width},{button(gradientTool),width},
         {button(cloneTool),width},{button(picker),width},{button(eraser),width}},
        {{button(objectTool),width},{button(selectTool),width},{button(ellipseTool),width},{button(lassoTool),width},
         {button(polygonTool),width},{button(wandTool),width}},
        {{button(clipboardMenu),slot},{button(imageMenu),slot},{button(cropTool),width}},
        {{button(textTool),width},{button(shapeTool),width},{button(arrowTool),width},
         {button(highlighterTool),width},{button(importImage),slot}},
        {{button(adjustmentMenu),slot},{button(effectMenu),slot},{button(outputMenu),slot}},
    },px(pad),client.right-px(pad));
    mainBarHeight_=px(row*int(toolbar_.rows()));
    layout_options(true);
    const RECT bar{0,0,client.right,barHeight_};
    InvalidateRect(handle,&bar,FALSE);
}

void Window::layout_options(bool resize) {
    if(!optionsPane_) return;
    const auto px=[&](int dip){return appearance_.px(dip);};
    const bool draft=editing_object(), object=bool(inspectedObject_)&&!options_;
    const bool group=!options_&&!draft&&tool_==Mode::object&&std::popcount(objectGroup_)>1;
    const bool cropToolActive=image_&&tool_==Mode::crop;
    const bool cropping=cropToolActive&&!IsRectEmpty(&cropArea_);
    RECT client{};
    GetClientRect(handle,&client);
    const int width=client.right;
    const auto reserve=[&](int height) {
        const int next=mainBarHeight_+height;
        const bool changed=next!=barHeight_;
        barHeight_=next;
        if(height) {
            ui::place(optionsPane_,{0,mainBarHeight_,width,next});
            if(!(GetWindowLongPtrW(optionsPane_,GWL_STYLE)&WS_VISIBLE)) ShowWindow(optionsPane_,SW_SHOWNA);
        } else if(GetWindowLongPtrW(optionsPane_,GWL_STYLE)&WS_VISIBLE) ShowWindow(optionsPane_,SW_HIDE);
        ui::set_tool_button_active(button(toggleToolOptions),height!=0);
        if(changed||resize) layout_workspace();
    };
    if(!width||optionsHidden_||(!image_&&!options_)||viewingMask_) {reserve(0);return;}
    create_object_controls();
    constexpr OptionField defaultFields[]{{brushSize,80},{textSizeMenu,85},{shapeMenu,108},{smoothOption,94},
        {pickerMenu,87},{selectionMenu,115},{gradientMode,100},{gradientEnd,116},{transformTarget,83},
        {patternTypeMenu,114},{patternSizeMenu,84}};
    const bool shape=tool_==Mode::shape,text=tool_==Mode::text;
    const bool brushTool=tool_==Mode::brush||tool_==Mode::erase||tool_==Mode::clone;
    const bool defaults[]={brushTool||(shape&&shape_!=InkKind::highlighter),
        text,shape,shape||text||brushTool,tool_==Mode::picker||tool_==Mode::wand||tool_==Mode::bucket,
        selection_tool(tool_)||tool_==Mode::move,tool_==Mode::gradient,tool_==Mode::gradient,
        selection_tool(tool_)||tool_==Mode::move||tool_==Mode::object,tool_==Mode::pattern,tool_==Mode::pattern};
    std::vector<OptionField> fields;
    std::vector<size_t> groupEnds;
    size_t breakBefore=0;
    if(options_) {
        const auto rows=option_rows(options_->mode);
        fields.assign(rows.first.begin(),rows.first.end());
        breakBefore=fields.size();
        fields.insert(fields.end(),rows.second.begin(),rows.second.end());
        if(options_->mode==OptionMode::batch&&options_->batchFormat!=Format::jpeg) fields.pop_back();
    } else if(group) fields.push_back({ID_OBJECT_GROUP,126});
    else if(draft||object) {
        if(objectProperties_) {
            const bool isText=objectProperties_->ink.kind==InkKind::text;
            const std::span<const OptionField> source=isText?std::span<const OptionField>(textFields):
                std::span<const OptionField>(shapeFields);
            fields.assign(source.begin(),source.end());
            breakBefore=isText?4:3;
            if(!isText&&rounded_shape(objectProperties_->shape)) {
                fields[1].width=134;
                fields.insert(fields.begin()+breakBefore,{ID_VECTOR_CORNER,102});
                ++breakBefore;
            }
            else if(objectProperties_->shape==InkKind::highlighter) {
                fields.erase(fields.begin());
                --breakBefore;
            }
            if(isText) {
                groupEnds.push_back(fields.size());
                fields.insert(fields.end(),{{ID_TEXT_ALIGN,85},{ID_TEXT_LINE_SPACING,95},{ID_TEXT_TRACKING,78}});
            } else {
                groupEnds.push_back(fields.size());
                fields.push_back({ID_VECTOR_DASH,104});
                if(filled_shape(objectProperties_->shape)) fields.push_back({ID_VECTOR_OUTLINE,96});
                if(line_shape(objectProperties_->shape)) {
                    fields.push_back({ID_VECTOR_HEAD_START,137});
                    fields.push_back({ID_VECTOR_HEAD_END,137});
                }
            }
            groupEnds.push_back(fields.size());
            fields.insert(fields.end(),std::begin(effectFields),std::end(effectFields));
        }
    } else if(cropToolActive) {
        fields.push_back({ID_CROP_RATIO,126});
        SetDlgItemTextW(optionsPane_,ID_CROP_RATIO,cropRatios[crop_ratio()].label);
    } else {
        for(size_t i=0;i<std::size(defaultFields);++i) if(defaults[i]) {
            auto field=defaultFields[i];
            if(field.id==brushSize&&brushTool) field={ID_BRUSH_SIZE,99};
            if(field.id==shapeMenu&&rounded_shape(shape_)) field.width=134;
            fields.push_back(field);
        }
        if(shape&&filled_shape(shape_)) {
            fields.push_back({ID_VECTOR_OUTLINE,96});
            CheckDlgButton(optionsPane_,ID_VECTOR_OUTLINE,shapeOutlineDefault_?BST_CHECKED:BST_UNCHECKED);
        }
        if(tool_==Mode::brush||tool_==Mode::erase) {
            fields.push_back({ID_BRUSH_OPACITY,105});
            fields.push_back({ID_BRUSH_HARDNESS,98});
        }
        if(tool_==Mode::brush) {
            groupEnds.push_back(fields.size());
            if(!editingMask_) fields.push_back({brushPresetMenu,114});
            fields.push_back({ID_BRUSH_STABILIZE,118});
            if(!editingMask_) {
                groupEnds.push_back(fields.size());
                fields.push_back({ID_BRUSH_DYNAMICS,118});
                fields.push_back({ID_BRUSH_START_WIDTH,120});
                fields.push_back({ID_BRUSH_TAPER,124});
                groupEnds.push_back(fields.size());
                fields.push_back({ID_BRUSH_PICKUP,96});
                fields.push_back({ID_BRUSH_GRAIN,96});
            }
        }
        if(!editingMask_&&(tool_==Mode::brush||tool_==Mode::pencil))
            fields.push_back({ID_KEEP_ALPHA,108});
        if(tool_==Mode::gradient) {
            fields.push_back({ID_GRADIENT_STOPS,105});
            if(!gradientStops_.empty()) {
                groupEnds.push_back(fields.size());
                fields.push_back({ID_GRADIENT_POSITION,92});
                fields.push_back({ID_GRADIENT_COLOR,112});
            }
        }
        if(tool_==Mode::clone) {
            fields.push_back({clonePick,106});
            fields.push_back({cloneSampleMerged,106});
            fields.push_back({ID_CLONE_HEAL,106});
            breakBefore=fields.size();
            fields.push_back({ID_CLONE_STRENGTH,98});
            fields.push_back({ID_CLONE_HARDNESS,98});
            SendMessageW(button(clonePick),BM_SETCHECK,clonePicking_?BST_CHECKED:BST_UNCHECKED,0);
            SendMessageW(button(cloneSampleMerged),BM_SETCHECK,cloneSampleMerged_?BST_CHECKED:BST_UNCHECKED,0);
        }
    }

    std::vector<int> actions;
    const wchar_t* title=L"도구 옵션";
    if(options_||draft||cropping) actions={ID_OBJECT_APPLY,ID_OBJECT_CANCEL};
    else if(object) {
        if(objectProperties_&&objectProperties_->ink.kind==InkKind::text) actions.push_back(ID_FLOAT_EDIT);
        actions.insert(actions.end(),{ID_FLOAT_DUPLICATE,ID_FLOAT_DELETE,ID_OBJECT_CANCEL});
    }
    if(options_) title=optionTitles[unsigned(options_->mode)];
    else if(cropToolActive) title=L"자르기";
    else if(group) title=L"선택한 객체";
    else if(draft||object) title=objectProperties_?
        (objectProperties_->ink.kind==InkKind::text?L"텍스트":L"도형"):
        (inspectedObject_->kind==InkKind::bitmap?L"이미지 객체":L"잠긴 객체");

    const int pad=px(ui::space::xs),rowHeight=px(ui::metrics::toolbarRow);
    const int buttonSize=px(ui::metrics::toolbarButton);
    const int right=width-pad-int(actions.size())*(buttonSize+pad);
    if(optionTitle_!=title||resize) {
        optionTitle_=title;
        const auto dc=GetDC(optionsPane_);
        const auto old=SelectObject(dc,appearance_.font(ui::Type::caption));
        SIZE size{};
        GetTextExtentPoint32W(dc,title,lstrlenW(title),&size);
        SelectObject(dc,old);
        ReleaseDC(optionsPane_,dc);
        optionTitleWidth_=size.cx+3*pad;
    }

    using Button=ui::ToolbarLayout::Button;
    std::vector<Button> buttons;
    std::vector<std::span<const Button>> groups;
    std::vector<HWND> visible;
    buttons.reserve(fields.size());
    size_t first=0;
    for(size_t i=0;i<fields.size();++i) {
        const auto& field=fields[i];
        const auto control=GetDlgItem(optionsPane_,field.id);
        visible.push_back(control);
        buttons.push_back({control,field.width});
        const auto end=i+1;
        if(end==fields.size()||end==breakBefore||end-first==4||
           std::find(groupEnds.begin(),groupEnds.end(),end)!=groupEnds.end()) {
            groups.emplace_back(buttons.data()+first,end-first);
            first=end;
        }
    }
    optionToolbar_.place_dynamic({optionTitleWidth_,0,right,rowHeight},groups,pad,width-pad);
#ifdef FW3_EDIT_MEASURE
    measure_apply(handle,L"FW3.Measure.Place");
#endif
    int height=px(ui::metrics::toolbarRow*int(optionToolbar_.rows()));
    const auto place=[&](HWND control,RECT bounds) {
        visible.push_back(control);
        ui::place(control,bounds);
    };
    const int top=(rowHeight-buttonSize)/2;
    int x=right+pad;
    for(const auto id:actions) {
        place(GetDlgItem(optionsPane_,id),{x,top,x+buttonSize,top+buttonSize});
        x+=buttonSize+pad;
    }
    if(options_&&tone_option(options_->mode)) {
        const int graphHeight=px(94);
        place(GetDlgItem(optionsPane_,ID_TONE_GRAPH),{pad,height,std::min(width-pad,px(520)),height+graphHeight});
        height+=graphHeight+pad;
    }
    if((draft||object)&&objectProperties_&&effectColorOpen_&&effectPicker_) {
        const int pickerHeight=std::clamp(int(client.bottom)-mainBarHeight_-height-px(160),px(128),px(195));
        place(effectPicker_->window(),{pad,height,std::min(width-pad,px(420)),height+pickerHeight});
        height+=pickerHeight+pad;
    }
    for(const auto control:visibleOptions_)
        if(std::find(visible.begin(),visible.end(),control)==visible.end()) ShowWindow(control,SW_HIDE);
    for(const auto control:visible)
        if(!(GetWindowLongPtrW(control,GWL_STYLE)&WS_VISIBLE)) ShowWindow(control,SW_SHOWNA);
    visibleOptions_=std::move(visible);
#ifdef FW3_EDIT_MEASURE
    measure_apply(handle,L"FW3.Measure.Visibility");
#endif
    if(object&&!draft) {
        ui::set_tool_button_enabled(GetDlgItem(optionsPane_,ID_FLOAT_DUPLICATE),doc_.layers.size()<layerLimit);
        ui::set_tool_button_enabled(GetDlgItem(optionsPane_,ID_FLOAT_DELETE),doc_.layers.size()>1&&!doc_.current().locked);
    }
    reserve(height);
    InvalidateRect(optionsPane_,nullptr,FALSE);
}

LRESULT CALLBACK Window::options_pane_proc(HWND window,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR ref) {
    auto& self=*reinterpret_cast<Window*>(ref);
    switch(msg) {
    case WM_COMMAND:
        return SendMessageW(self.handle,msg,wp,lp);
    case WM_DRAWITEM:
        if(wp==ID_TONE_GRAPH) {self.paint_tone_graph(*reinterpret_cast<const DRAWITEMSTRUCT*>(lp));return TRUE;}
        break;
    case WM_ERASEBKGND:
        return 1;
    case ui::toolbar_rows_changed:
        self.layout_options();
        return 0;
    case WM_CTLCOLOREDIT:case WM_CTLCOLORSTATIC:
        return reinterpret_cast<LRESULT>(ui::toolbar_edit_colors(self.appearance_,reinterpret_cast<HDC>(wp),
                                                                 reinterpret_cast<HWND>(lp)));
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc=BeginPaint(window,&paint);
        RECT area{};
        GetClientRect(window,&area);
        ui::paint_toolbar(dc,area,self.appearance_,{});
        self.optionToolbar_.paint(dc);
        self.appearance_.text(dc,{self.appearance_.px(ui::space::xs),0,self.optionTitleWidth_,
            self.appearance_.px(ui::metrics::toolbarRow)},self.optionTitle_,ui::Type::caption,self.appearance_.colors().text);
        EndPaint(window,&paint);
        return 0;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(window,options_pane_proc,id);
        break;
    }
    return DefSubclassProc(window,msg,wp,lp);
}

void Window::sync_object_inspector() {
    if(editing_object()||options_) return;
    const bool selected=image_&&tool_==Mode::object&&objectSelected_&&doc_.current().visible&&
        std::popcount(objectGroup_)<=1;
    const auto object=selected?doc_.current().vector:nullptr;
    const bool fields=object&&object->kind!=InkKind::bitmap&&!doc_.current().locked;
    if(inspectedObject_==object&&fields==objectProperties_.has_value()) return;
    inspectedObject_=object;
    if(fields) {
        create_object_controls();
        load_object_fields(*object,true);
    } else objectProperties_.reset();
}

void Window::update_options() {
    const auto caption=[&](int id,const wchar_t* value) {
        const auto control=button(id);
        wchar_t current[96]{};
        GetWindowTextW(control,current,int(std::size(current)));
        if(std::wstring_view(current)!=value) SetWindowTextW(control,value);
    };
    const bool shape=tool_==Mode::shape, text=tool_==Mode::text;
    const bool brushTool=tool_==Mode::brush||tool_==Mode::erase||tool_==Mode::clone;
    if(shape)
        caption(brushSize,(std::to_wstring(diameter_)+L" px").c_str());
    if(tool_==Mode::brush) caption(brushPresetMenu,brushPresets[brushPreset_].name);
    if(brushTool) if(const auto size=GetDlgItem(optionsPane_,ID_BRUSH_SIZE);size&&GetFocus()!=size&&
        GetDlgItemInt(optionsPane_,ID_BRUSH_SIZE,nullptr,FALSE)!=UINT(diameter_))
        SetDlgItemInt(optionsPane_,ID_BRUSH_SIZE,diameter_,FALSE);
    if(shape) caption(shapeMenu,shapeLabels[unsigned(shape_)]);
    if(text) caption(textSizeMenu,(std::to_wstring(textSize_)+L" px").c_str());
    if(shape||text||brushTool)
        SendMessageW(button(smoothOption),BM_SETCHECK,(brushTool?smoothBrush_:antialias_)?BST_CHECKED:BST_UNCHECKED,0);
    const bool selecting=selection_tool(tool_), moving=tool_==Mode::move;
    if(selecting||moving) caption(selectionMenu,combineLabels[unsigned(combine_)]);
    if(selecting||moving||tool_==Mode::object) caption(transformTarget,borderOnly_?L"경계":L"픽셀");
    if(tool_==Mode::picker) {
        const auto extent=std::to_wstring(1+2*sampleRadius_);
        caption(pickerMenu,(extent+L"×"+extent).c_str());
    } else if(tool_==Mode::wand||tool_==Mode::bucket) {
        caption(pickerMenu,(std::to_wstring(tool_==Mode::bucket?bucketTolerance_:tolerance_)+L"%").c_str());
    } else if(tool_==Mode::gradient) {
        caption(gradientMode,gradientRadial_?L"방사형":L"선형");
        caption(gradientEnd,gradientUseOut_?L"반대쪽 색":L"투명 끝점");
    } else if(tool_==Mode::pattern) {
        caption(patternTypeMenu,patternLabels[unsigned(pattern_)]);
        caption(patternSizeMenu,(std::to_wstring(patternSize_)+L" px").c_str());
    }
    update_canvas_name();
}

void Window::layout_workspace(const ui::PaneLayoutPaint* frame) {
    RECT a{};
    GetClientRect(handle,&a);
    const auto px = [&](int size) { return appearance_.px(size); };
    const int tabHeight=tabs_.empty()?0:px(ui::tab_strip_height);
    const int workspaceTop=barHeight_+tabHeight;
    if(const auto tabWindow=tabsControl_.window()) {
        if(tabHeight) ui::place(tabWindow,{0,barHeight_,a.right,workspaceTop});
        if(bool(GetWindowLongPtrW(tabWindow,GWL_STYLE)&WS_VISIBLE)!=bool(tabHeight))
            ShowWindow(tabWindow,tabHeight?SW_SHOWNA:SW_HIDE);
    }
    statusTop_ = std::max(workspaceTop, int(a.bottom)-px(ui::metrics::toolbarButton));
    const int controlSize=px(ui::metrics::compactToolbarControl),pad=px(ui::space::xs);
    const int controlY=statusTop_+(a.bottom-statusTop_-controlSize)/2;
    int end=a.right-pad;
    for(const int id:{gridMenu,zoomIn,zoomMode,zoomOut}) {
        const int width=controlSize+((id==gridMenu||id==zoomMode)?pad:0);
        ui::place(button(id),{end-width,controlY,end,controlY+controlSize});
        end-=width+pad;
    }
    viewControlsLeft_=end;
    const auto has=[&](ui::DockSide side) {
        return std::any_of(panes_.begin(),panes_.end(),[&](const auto& p){return p.docked(side);});
    };
    const bool showLeft=has(ui::DockSide::left),showRight=has(ui::DockSide::right);
    const int gap=px(splitterWidth),sides=int(showLeft)+int(showRight);
    const int available=std::max(0,int(a.right)-px(minCanvasWidth)-gap*sides);
    const auto minimum=[&](ui::DockSide side) {
        return px(pane(colorsPane).docked(side)?ui::ColorPicker::dualWidth:minPanelWidth);
    };
    const int minLeft=showLeft?minimum(ui::DockSide::left):0;
    const int minRight=showRight?minimum(ui::DockSide::right):0;
    int left=showLeft?std::max(minLeft,px(workspace_.widths[0])):0;
    int right=showRight?std::max(minRight,px(workspace_.widths[1])):0;
    const int excess=std::max(0,left+right-available);
    if(excess) {
        const int leftCut=showLeft?std::min(left-minLeft,showRight?excess/2:excess):0;
        left-=leftCut;
        const int rightCut=showRight?std::min(right-minRight,excess-leftCut):0;
        right-=rightCut;
        left-=excess-leftCut-rightCut;
    }
    splitters_[0]=showLeft?RECT{left,workspaceTop,left+gap,statusTop_}:RECT{};
    splitters_[1]=showRight?RECT{a.right-right-gap,workspaceTop,a.right-right,statusTop_}:RECT{};
    const ui::WindowPlacement panes[]{
        {dividers_[0],splitters_[0]}, {dividers_[1],splitters_[1]},
        {view_,{left+(showLeft?gap:0),workspaceTop,a.right-right-(showRight?gap:0),statusTop_}}
    };
    ui::place_windows(panes);
    const auto stack=[&](ui::DockSide side,int x,int width) {
        if(!width) return;
        constexpr int weights[]{3,2,3};
        int headers=0,total=0;
        const auto dpi=GetDpiForWindow(handle);
        for(int i=0;i<int(panes_.size());++i) if(panes_[i].docked(side)) {
            headers+=panes_[i].header_height(dpi);
            if(!panes_[i].collapsed()) total+=weights[i];
        }
        int extra=std::max(0,statusTop_-workspaceTop-headers);
        int y=workspaceTop;
        for(int i=0;i<int(panes_.size());++i) if(panes_[i].docked(side)) {
            const int part=panes_[i].collapsed()?0:extra*weights[i]/total;
            if(!panes_[i].collapsed()) total-=weights[i];
            extra-=part;
            const int end=std::min(statusTop_,y+panes_[i].header_height(dpi)+part);
            panes_[i].place({x,y,x+width,end});
            y=end;
        }
    };
    stack(ui::DockSide::left,0,left);
    stack(ui::DockSide::right,a.right-right,right);
    if(frame) frame->repaint({0,workspaceTop,a.right,statusTop_});
    else {
        const RECT workspace{0,barHeight_,a.right,a.bottom};
        InvalidateRect(handle,&workspace,FALSE);
        InvalidateRect(view_,nullptr,FALSE);
    }
}

void Window::resize_panel(const ui::PaneResize& event) {
    const int side=event.header.hwndFrom==dividers_[0]?0:1;
    auto& width=workspace_.widths[side];
    const int minimum=pane(colorsPane).docked(side?ui::DockSide::right:ui::DockSide::left)?
        ui::ColorPicker::dualWidth:minPanelWidth;
    if(event.phase==ui::PaneDrag::begin) {
        RECT client{},canvas{};
        GetClientRect(handle,&client);
        GetClientRect(view_,&canvas);
        originalWidth_=width;
        resizeStartWidth_=appearance_.dip(side==0?splitters_[0].left:client.right-splitters_[1].right);
        resizeMaxWidth_=std::clamp(resizeStartWidth_+appearance_.dip(canvas.right)-minCanvasWidth,
                                   minimum,maxPanelWidth);
        return;
    }
    const int next=event.delta?std::clamp(resizeStartWidth_+(side?-event.delta:event.delta),
                                          minimum,resizeMaxWidth_):originalWidth_;
    if(next!=width) {
        width=next;
        const ui::PaneLayoutPaint paint(view_);
        layout_workspace(&paint);
    }
    if(event.phase==ui::PaneDrag::commit && width!=originalWidth_) save_panes();
}

void Window::layout_pane(int id) {
    auto& panel=pane(id);
    auto area=panel.body();
    const bool expanded=!panel.collapsed();
    const auto show=[&](HWND control) {
        if(control && bool(GetWindowLongPtrW(control,GWL_STYLE)&WS_VISIBLE)!=expanded)
            ShowWindow(control,expanded?SW_SHOWNA:SW_HIDE);
    };
    const auto& context=panel.ui();
    const auto px=[&](int v){return context.px(v);};
    if(id==colorsPane) {
        show(colors_.window());
        if(!expanded) return;
        colors_.place(area);
        colors_.refresh_style();
        return;
    }
    if(id==historyPane) {
        show(list_);
        if(!expanded) return;
        context.set_font(list_);
        SendMessageW(list_,LB_SETITEMHEIGHT,0,px(25));
        ui::place(list_,{px(8),area.top+px(4),area.right-px(8),area.bottom-px(4)});
        return;
    }
    show(layers_);
    for(auto control:layerButtons_) show(control);
    for(auto control:layerViews_) show(control);
    if(!expanded) return;
    context.set_font(layers_);
    for(size_t i=0;i<layerRows_.size();++i)
        SendMessageW(layers_,LB_SETITEMHEIGHT,i,px(layerRows_[i]<0?26:45));
    const int size=px(ui::metrics::toolbarButton);
    const int tabTop=area.top+px(5),tabBottom=tabTop+size,tabMiddle=area.right/2;
    const RECT tabRects[]={{px(8),tabTop,tabMiddle-px(2),tabBottom},
        {tabMiddle+px(2),tabTop,area.right-px(8),tabBottom}};
    for(size_t i=0;i<layerViews_.size();++i) {
        context.set_font(layerViews_[i]);
        ui::place(layerViews_[i],tabRects[i]);
    }
    const int cells=std::max(1,(int(area.right)-px(12))/std::max(1,size));
    const int rows=(int(layerButtons_.size())+cells-1)/cells;
    for(int i=0;i<int(layerButtons_.size());++i) {
        const int x=px(6)+(i%cells)*size,y=tabBottom+px(4)+(i/cells)*size;
        context.set_font(layerButtons_[i]);
        ui::place(layerButtons_[i],{x,y,x+size,y+size});
    }
    const int actionBottom=tabBottom+px(8)+rows*size;
    ui::place(layers_,{px(8),actionBottom+px(3),area.right-px(8),area.bottom-px(4)});
}

void Window::apply_panes(bool defaults) {
    const bool wasReady=std::exchange(panesReady_,false);
    std::array<ui::DockPlacement,3> settings{};
    settings[1].visible=defaults || ui::read_setting(profile,L"HistoryVisible",1)!=0;
    settings[2].side=settings[2].returnSide=ui::DockSide::left;
    workspace_.widths[0]=228;
    workspace_.widths[1]=248;
    workspace_.collapsed=0;
    if(!defaults) {
        auto saved=settings;
        if(ui::read_setting_data(profile,L"PanelLayout",saved.data(),sizeof(saved))) settings=saved;
        WorkspaceLayout savedWorkspace;
        if(ui::read_setting_data(profile,L"WorkspaceLayout", &savedWorkspace,sizeof(savedWorkspace))) {
            for(auto& width:savedWorkspace.widths) width=std::clamp(width,minPanelWidth,maxPanelWidth);
            savedWorkspace.gridSize=std::clamp(savedWorkspace.gridSize,4,256);
            workspace_=savedWorkspace;
        }
    }
    for(size_t i=0;i<panes_.size();++i) {
        panes_[i].restore(settings[i]);
        panes_[i].set_collapsed((workspace_.collapsed&(1u<<i))!=0);
    }
    panesReady_=wasReady;
}

void Window::save_panes() {
    std::array<ui::DockPlacement,3> settings{};
    workspace_.collapsed=0;
    for(size_t i=0;i<panes_.size();++i) {
        settings[i]=panes_[i].placement();
        if(panes_[i].collapsed()) workspace_.collapsed|=1u<<i;
    }
    (void)ui::write_setting_data(profile,L"PanelLayout",settings.data(),sizeof(settings));
    (void)ui::write_setting_data(profile,L"WorkspaceLayout",&workspace_,sizeof(workspace_));
}

static std::wstring mask_description(const Layer& layer) {
    if(!layer.mask) return {};
    auto result=std::wstring(layer.maskEnabled?L", 마스크 사용":L", 마스크 꺼짐");
    if(layer.maskDensity!=100) result+=L", 농도 "+std::to_wstring(layer.maskDensity)+L"%";
    return result;
}

void Window::update_canvas_name() {
    if(!view_||playback||liveProcess) return;
    pickerPreview_.clear();
    std::wstring name=L"이미지 캔버스";
    if(image_&&!doc_.layers.empty()) {
        const bool layerPreview=options_&&options_->mode==OptionMode::layer&&optionResult_&&
            optionResult_->error.empty();
        const auto& layer=layerPreview?optionResult_->doc.current():doc_.current();
        const auto r=image_rect();
        const int percent=int(std::round(100*(fit_?double(r.right-r.left)/image_->width:zoom_)));
        wchar_t title[96]{};
        if(checkedTool_) GetWindowTextW(checkedTool_,title,int(std::size(title)));
        std::wstring_view tool=title;
        const auto end=tool.find_first_of(L"(·");
        if(end!=tool.npos) tool=tool.substr(0,end);
        while(!tool.empty()&&tool.back()==L' ') tool.remove_suffix(1);
        name+=L", ";
        if(tool_==Mode::shape) name+=shapeLabels[unsigned(shape_)];
        else if(tool_==Mode::pattern) name+=patternLabels[unsigned(pattern_)];
        else if(!tool.empty()) name+=tool;
        else name+=L"이동";
        if(tool_==Mode::picker||temporary_picker()) {
            const auto span=std::to_wstring(sampleRadius_*2+1);
            name+=L", "+span+L" × "+span+L" 픽셀";
            const bool sampled=!sampleNotice_.empty()&&note_==sampleNotice_;
            if(sampled) name+=L", "+sampleNotice_;
            else name+=sampleMerged_?L", 합성 이미지 샘플":L", 활성 레이어 샘플";
            if(pickerPoint_) {
                const auto p=*pickerPoint_;
                name+=L", X "+std::to_wstring(p.x)+L", Y "+std::to_wstring(p.y);
                if(!sampled) {
                    const auto source=sampleMerged_?image_.get():doc_.current().image.get();
                    pickerPreview_=L"#"+color_text(sample(source,p,sampleRadius_));
                    name+=L", "+pickerPreview_;
                }
            }
        }
        if(!temporary_picker()) {
            if(tool_==Mode::brush&&!editingMask_) name+=std::wstring(L" ")+brushPresets[brushPreset_].name;
            if(tool_==Mode::brush||tool_==Mode::erase||tool_==Mode::clone)
                name+=L" "+std::to_wstring(diameter_)+L" 픽셀";
            if(tool_==Mode::gradient) name+=gradientRadial_?L" 방사형":L" 선형";
        }
        name+=L", 레이어 "+std::to_wstring(doc_.active+1)+L" "+layer.name;
        if(applyingLayer_) name+=L", 레이어 적용 중";
        else {
            name+=layerPreview?L", 미리보기 불투명도 ":L", 불투명도 ";
            name+=std::to_wstring(layer.opacity)+L"%, "+blendLabels[unsigned(layer.blend)];
        }
        if(!layer.visible) name+=L", 숨김";
        if(layer.locked) name+=L", 잠김";
        if(viewingMask_) name+=L", 마스크 보기";
        else if(editingMask_) name+=L", 마스크 편집";
        else if(layer.mask) name+=mask_description(layer);
        if(mask_) name+=L", 선택 "+std::to_wstring(mask_->bounds.right-mask_->bounds.left)+L" × "+
            std::to_wstring(mask_->bounds.bottom-mask_->bounds.top);
        if(mask_&&tool_==Mode::object&&objectSelected_&&!doc_.current().vector)
            name+=L", 선택 위치 X "+std::to_wstring(mask_->bounds.left)+L", Y "+std::to_wstring(mask_->bounds.top);
        name+=L", "+std::to_wstring(image_->width)+L" × "+std::to_wstring(image_->height)+L" 픽셀, ";
        if(fit_) name+=L"맞춤 ";
        name+=std::to_wstring(percent)+L"%";
    }
    constexpr std::wstring_view results[]{transformCancelled,openCancelled,saveCancelled,exportCancelled,
        savedDocument,savedShow,exportedMask,exportedSelection,exportedImage};
    if(taskStop_||(!note_.empty()&&std::find(std::begin(results),std::end(results),note_)!=std::end(results)))
        name+=L", "+note_;
    if(options_&&!options_->issue.message.empty()) name+=L", 입력 오류, "+options_->issue.message;
    if(name==canvasName_) return;
    canvasName_=std::move(name);
    SetWindowTextW(view_,canvasName_.c_str());
}

void Window::update(bool rebuild,bool rebuildLayers) {
#ifdef FW3_EDIT_MEASURE
    measure_apply(handle,L"FW3.Measure.Launch");
#endif
    if(notifiedRevision_!=revision_||notifiedTab_!=activeTab_) {
        notifiedRevision_=revision_;
        notifiedTab_=activeTab_;
        NotifyWinEvent(EVENT_OBJECT_VALUECHANGE,handle,OBJID_WINDOW,CHILDID_SELF);
    }
    if(lastPaint_&&(lastPaint_->mode!=tool_||lastPaint_->layer!=doc_.active||editingMask_||editing_options()))
        lastPaint_.reset();
    if(tool_!=Mode::object) objectGroup_=0;
    if(tool_!=Mode::crop) cropArea_={};
    if(tool_!=Mode::polygon) polygon_.points.clear();
    if(tool_!=Mode::clone) clonePicking_=false;
    if(tool_!=Mode::picker||!image_||viewingMask_||editing_options()||foreground_busy()||
       (pickerPoint_&&(pickerPoint_->x>=image_->width||pickerPoint_->y>=image_->height))) pickerPoint_.reset();
    const bool ready = image_ && !foreground_busy() && !editing_options();
    for (int id = open; id < count; ++id) {
        const bool fileAction = id==open||id==makeNew||id==saveFile||id==saveAsButton||id==insertObject||
            id==importImage||id==clipboardMenu;
        const bool requiresImage=id==saveFile||id==saveAsButton||id==importImage;
        if(!button(id)) continue;
        const bool canUse = id == history || id == settings || id==gridMenu ||
            (fileAction && !foreground_busy() && (!requiresImage||image_)) ||
            (image_ && !fileAction && (id != undo || cursor_ > dropped_) &&
             (id != redo || cursor_ < operations_.size()));
        ui::set_tool_button_enabled(button(id),canUse&&(!editing_options()||available_while_editing(id)));
    }
#ifdef FW3_EDIT_MEASURE
    measure_apply(handle,L"FW3.Measure.Buttons");
#endif
    const int toolButton=temporary_picker()?picker:tool_==Mode::shape&&shape_==InkKind::arrow?arrowTool:
        tool_==Mode::shape&&shape_==InkKind::highlighter?highlighterTool:toolButtons[unsigned(tool_)];
    cursorIcon_=toolButton?buttonIcons_[toolButton-open]:
        tool_==Mode::pattern?ui::ToolIcon::grid:ui::ToolIcon::objectPointer;
    POINT mouse{};
    if(GetCursorPos(&mouse)&&WindowFromPoint(mouse)==view_)
        SendMessageW(view_,WM_SETCURSOR,WPARAM(view_),MAKELPARAM(HTCLIENT,WM_MOUSEMOVE));
    const auto activeTool=toolButton?button(toolButton):nullptr;
    if(checkedTool_!=activeTool) {
        if(checkedTool_) SendMessageW(checkedTool_,BM_SETCHECK,BST_UNCHECKED,0);
        if(activeTool) SendMessageW(activeTool,BM_SETCHECK,BST_CHECKED,0);
        checkedTool_=activeTool;
    }
    ui::set_tool_button_active(button(history),pane(historyPane).placement().visible!=0);
    ui::set_tool_button_active(button(gridMenu),pixelGrid_||workspace_.gridVisible||workspace_.gridSnap);
    update_options();
    sync_object_inspector();
#ifdef FW3_EDIT_MEASURE
    measure_apply(handle,L"FW3.Measure.Tools");
#endif
    layout_options();
    EnableWindow(list_, ready);
#ifdef FW3_EDIT_MEASURE
    measure_apply(handle,L"FW3.Measure.Workspace");
#endif
    if(rebuild&&(historyNeedsReset_||listedDropped_!=dropped_||listedHistory_!=entries_.size())) {
        const bool visible=!pane(historyPane).collapsed();
        if(visible) SendMessageW(list_, WM_SETREDRAW, FALSE, 0);
        const size_t removed=dropped_-std::min(dropped_,listedDropped_);
        const bool append=image_&&!historyNeedsReset_&&listedDropped_<=dropped_&&removed<=listedHistory_&&
            listedHistory_-removed<=entries_.size();
        size_t firstEntry=0;
        if(append) {
            if(removed&&!listedDropped_) {
                SendMessageW(list_,LB_DELETESTRING,0,0);
                SendMessageW(list_,LB_INSERTSTRING,0,reinterpret_cast<LPARAM>(L"이전 편집"));
            }
            for(size_t i=0;i<removed;++i) SendMessageW(list_,LB_DELETESTRING,1,0);
            firstEntry=listedHistory_-removed;
        } else {
            SendMessageW(list_, LB_RESETCONTENT, 0, 0);
            if(image_) {
                const auto* first=dropped_?L"이전 편집":source_.empty()?L"새 이미지":L"이미지 열기";
                SendMessageW(list_,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(first));
            }
        }
        if (image_) {
            for(size_t i=firstEntry;i<entries_.size();++i)
                SendMessageW(list_,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(entries_[i].title.c_str()));
        }
        listedHistory_=image_?entries_.size():0;
        listedDropped_=dropped_;
        historyNeedsReset_=!image_||SendMessageW(list_,LB_GETCOUNT,0,0)!=LRESULT(listedHistory_+1);
        if(visible) {
            SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
            InvalidateRect(list_,nullptr,FALSE);
        }
    }
    if (image_ && SendMessageW(list_,LB_GETCURSEL,0,0)!=LRESULT(cursor_-dropped_))
        SendMessageW(list_,LB_SETCURSEL,WPARAM(cursor_-dropped_),0);
    update_layers(rebuild&&rebuildLayers);
#ifdef FW3_EDIT_MEASURE
    measure_apply(handle,L"FW3.Measure.Layers");
#endif
    const auto& filename = path_.empty() ? source_ : path_;
    auto name = image_ ? (filename.empty() ? std::wstring(L"제목 없음") : filename.filename().wstring()) : L"";
    if(liveProcess) name=startPath.filename().wstring()+L"  ·  LIVE";
    if(image_&&dirty()) name+=L" *";
    if(!tabs_.empty()&&tabs_[activeTab_].title!=name) {
        tabs_[activeTab_].title=name;
        const auto caption=dirty()?name.substr(0,name.size()-2):name;
        tabsControl_.update(int(activeTab_),caption.c_str(),dirty()?ui::TabStatus::modified:ui::TabStatus::saved);
    }
    if(image_) name+=L"  ·  ";
    name+=profile;
    if(name!=windowTitle_) {
        windowTitle_=std::move(name);
        SetWindowTextW(handle,windowTitle_.c_str());
    }
    invalidate_status();
}

void Window::thumbnail(size_t index) {
    const auto& layer=doc_.layers[index];
    auto& thumb=thumbs_[index];
    std::array<int,32> columns;
    for(int x=0;x<32;++x) columns[x]=(2*x+1)*doc_.width/64;
    for(int y=0;y<24;++y) {
        const int sy=(2*y+1)*doc_.height/48;
        const auto source=layer.image&&sy>=layer.content.top&&sy<layer.content.bottom?layer.image->row(sy):nullptr;
        const auto effective=layer.effective_mask();
        const auto mask=source&&effective?effective->row(sy):nullptr;
        for(int x=0;x<32;++x) {
            Pixel background=((x/4+y/4)&1)?0xb6c1c5u:0xe0e5e7u;
            const int sx=columns[x];
            if(source&&sx>=layer.content.left&&sx<layer.content.right) {
                const auto color=source[sx];
                const auto alpha=mask?((color>>24)*layer.mask_alpha(mask[sx])+127)/255:color>>24;
                if(alpha==255) background=color&0x00ffffff;
                else if(alpha) {
                    Pixel blended=0;
                    for(unsigned bit=0;bit<24;bit+=8)
                        blended|=((((color>>bit)&255)*alpha+((background>>bit)&255)*(255-alpha)+127)/255)<<bit;
                    background=blended;
                }
            }
            thumb.pixels[y*32+x]=background;
        }
    }
    thumb.ready=true;
}

void Window::update_thumbnail(size_t index) {
    thumbs_[index].ready=false;
    const auto row=std::find(layerRows_.begin(),layerRows_.end(),int(index));
    RECT client{};
    if(row!=layerRows_.end()&&SendMessageW(layers_,LB_GETITEMRECT,row-layerRows_.begin(),
        reinterpret_cast<LPARAM>(&client))!=LB_ERR)
        InvalidateRect(layers_,&client,FALSE);
}

void Window::update_layers(bool rebuild,bool refreshThumbnails) {
    const bool ready=image_&&!foreground_busy()&&!editing_options();
    EnableWindow(layers_,ready);
    for(size_t i=0;i<layerViews_.size();++i) {
        const auto check=i==size_t(groupedLayers_)?BST_CHECKED:BST_UNCHECKED;
        if(SendMessageW(layerViews_[i],BM_GETCHECK,0,0)!=check)
            SendMessageW(layerViews_[i],BM_SETCHECK,check,0);
    }
    for(int id=layerAdd;id<layerCommandEnd;++id) {
        const bool room=(id!=layerAdd && id!=layerImport && id!=layerDuplicate) || doc_.layers.size()<layerLimit;
        const bool allowed=image_&&room&&(id!=layerRemove||(doc_.layers.size()>1&&!doc_.current().locked))&&
            (id!=layerUp||doc_.active+1<doc_.layers.size())&&(id!=layerDown||doc_.active>0)&&
            (id!=layerMerge||can_attempt_merge(doc_));
        ui::set_tool_button_enabled(button(id),allowed&&!editing_options());
    }
    if(rebuild) {
        const auto oldTop=SendMessageW(layers_,LB_GETTOPINDEX,0,0);
        thumbs_.resize(doc_.layers.size());
        const bool visible=!pane(layersPane).collapsed();
        if(visible) SendMessageW(layers_,WM_SETREDRAW,FALSE,0);
        layerRows_.clear();
        SendMessageW(layers_,LB_RESETCONTENT,0,0);
        groupCounts_.fill(0);
        if(refreshThumbnails) for(auto& thumb:thumbs_) thumb.ready=false;
        if(groupedLayers_) for(const auto& layer:doc_.layers) ++groupCounts_[layer_group(layer)];
        const auto add=[&](int value,const std::wstring& label) {
            layerRows_.push_back(value);
            SendMessageW(layers_,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
        };
        const auto append_layer=[&](int index) {
            const auto& layer=doc_.layers[index];
            const auto accessible=layer.name+(layer.vector?L", 객체":L"")+L", "+(layer.visible?L"표시":L"숨김")+L", "+
                std::to_wstring(layer.opacity)+L"%, "+blendLabels[unsigned(layer.blend)]+mask_description(layer)+
                (layer.locked?L", 잠김":L"");
            add(index,accessible);
        };
        if(groupedLayers_) {
            for(size_t group=0;group<groupCounts_.size();++group) {
                if(!groupCounts_[group]) continue;
                const bool collapsed=(collapsedGroups_&(1u<<group))!=0;
                add(-int(group)-1,std::wstring(layerGroupNames[group])+L" "+std::to_wstring(groupCounts_[group])+
                    (collapsed?L"개, 접힘":L"개, 펼침"));
                if(!collapsed) for(int index=int(doc_.layers.size())-1;index>=0;--index)
                    if(layer_group(doc_.layers[index])==int(group)) append_layer(index);
            }
        } else {
            for(int index=int(doc_.layers.size())-1;index>=0;--index) append_layer(index);
        }
        if(oldTop>0) SendMessageW(layers_,LB_SETTOPINDEX,WPARAM(oldTop),0);
        if(visible) {
            SendMessageW(layers_,WM_SETREDRAW,TRUE,0);
            InvalidateRect(layers_,nullptr,FALSE);
        }
        pane(layersPane).set_detail(int(doc_.layers.size()));
    }
    if(image_) {
        const auto found=std::find(layerRows_.begin(),layerRows_.end(),int(doc_.active));
        const auto index=found==layerRows_.end()?-1:found-layerRows_.begin();
        if(SendMessageW(layers_,LB_GETCURSEL,0,0)!=LRESULT(index)) SendMessageW(layers_,LB_SETCURSEL,index,0);
    }
}

RECT Window::thumbnail_rect(RECT row) const {
    const auto& context=pane(layersPane).ui();
    const int left=context.px(layerThumbnailDip.left), top=context.px(layerThumbnailDip.top);
    const int width=std::max(1,context.px(layerThumbnailDip.right)-left);
    const int height=std::max(1,context.px(layerThumbnailDip.bottom)-top);
    const double scale=std::min(double(width)/doc_.width,double(height)/doc_.height);
    const int w=std::max(1,int(std::lround(doc_.width*scale))),h=std::max(1,int(std::lround(doc_.height*scale)));
    const LONG x=row.left+left+(width-w)/2,y=row.top+top+(height-h)/2;
    return {x,y,x+w,y+h};
}

void Window::paint_layer_row(const DRAWITEMSTRUCT& item) {
    const auto& context=pane(layersPane).ui();
    if(item.itemID>=layerRows_.size()) return;
    const int index=layerRows_[item.itemID];
    const auto& p=context.colors();
    const auto px=[&](int n){return context.px(n);};
    const auto r=item.rcItem;
    const auto contentRight=ui::scroll_content_right(context,item.hwndItem,r.right);
    const auto dc=item.hDC;
    const bool selected=(item.itemState&ODS_SELECTED)!=0;
    if(index<0) {
        const int group=-index-1;
        ui::fill(dc,r,selected?p.pressed:p.subtle);
        ui::draw_tool_icon(dc,context,collapsedGroups_&(1u<<group)?ui::ToolIcon::next:ui::ToolIcon::expandPane,
            {r.left+px(6),(r.top+r.bottom-px(16))/2},p.muted);
        const auto label=std::wstring(layerGroupNames[group])+L"  "+std::to_wstring(groupCounts_[group]);
        context.text(dc,{r.left+px(26),r.top,contentRight-px(5),r.bottom},label.c_str(),ui::Type::strong,p.text);
        if(item.itemState&ODS_FOCUS) DrawFocusRect(dc,&r);
        return;
    }
    if(size_t(index)>=doc_.layers.size()||size_t(index)>=thumbs_.size()) return;
    const auto& layer=doc_.layers[index];
    ui::fill(dc,r,selected?p.pressed:p.surface);
    ui::fill(dc,{r.left,r.bottom-px(1),r.right,r.bottom},p.line);
    if(selected) ui::fill(dc,{r.left,r.top,r.left+px(2),r.bottom-px(1)},p.accent);
    ui::draw_tool_icon(dc,context,layer.visible?ui::ToolIcon::visible:ui::ToolIcon::hide,
                       {r.left+px(7),r.top+px(14)},layer.visible?p.text:p.muted);
    if(!thumbs_[index].ready) thumbnail(index);
    const auto square=thumbnail_rect(r);
    BITMAPINFO bitmap{};
    bitmap.bmiHeader={sizeof(BITMAPINFOHEADER),32,-24,1,32,BI_RGB};
    StretchDIBits(dc,square.left,square.top,square.right-square.left,square.bottom-square.top,0,0,32,24,
        thumbs_[index].pixels.data(),&bitmap,DIB_RGB_COLORS,SRCCOPY);
    ui::frame(dc,square,p.border,px(1));
    if(layer.locked) ui::draw_tool_icon(dc,context,ui::ToolIcon::layerLock,{contentRight-px(23),r.top+px(6)},p.muted);
    context.text(dc,{r.left+px(76),r.top+px(5),contentRight-px(layer.locked?26:7),r.top+px(24)},
        layer.name.c_str(),selected?ui::Type::strong:ui::Type::body,layer.visible?p.text:p.muted);
    const auto meta=std::wstring(layer.vector?(layer.vector->kind==InkKind::bitmap?L"이미지 객체":
        layer.vector->kind==InkKind::text?L"텍스트 벡터":L"도형 벡터"):
        blendLabels[unsigned(layer.blend)])+L"  ·  "+
        std::to_wstring(layer.opacity)+L"%"+(layer.mask?L" · 마스크":L"");
    context.text(dc,{r.left+px(76),r.top+px(23),contentRight-px(7),r.bottom-px(4)},
        meta.c_str(),ui::Type::caption,p.muted);
    if(item.itemState&ODS_FOCUS) DrawFocusRect(dc,&r);
    if(layerDrag_.slot==int(item.itemID)||(
        layerDrag_.slot==int(layerRows_.size())&&item.itemID+1==layerRows_.size())) {
        const int stroke=px(2);
        const int line=layerDrag_.slot==int(item.itemID)?r.top:r.bottom-stroke;
        ui::fill(dc,{r.left+px(3),line,r.right-px(3),line+stroke},p.accent);
    }
}

void Window::toggle_group(int row) {
    if(row<0||size_t(row)>=layerRows_.size()||layerRows_[row]>=0) return;
    collapsedGroups_^=1u<<(-layerRows_[row]-1);
    update_layers(true,false);
}

void Window::paint_history_row(const DRAWITEMSTRUCT& item) {
    const auto& context=pane(historyPane).ui();
    if(item.itemID>entries_.size()) return;
    const auto& p=context.colors();
    const auto r=item.rcItem;
    const bool current=item.itemID==cursor_-dropped_;
    const auto px=[&](int n){return context.px(n);};
    ui::fill(item.hDC,r,current?p.pressed:p.surface);
    if(current) {
        const int mid=(r.top+r.bottom)/2;
        ui::fill(item.hDC,{r.left+px(6),mid-px(2),r.left+px(10),mid+px(2)},p.accent);
    }
    const auto text=item.itemID?entries_[item.itemID-1].title.c_str():
        dropped_?L"이전 편집":source_.empty()?L"새 이미지":L"이미지 열기";
    const auto contentRight=ui::scroll_content_right(context,item.hwndItem,r.right);
    context.text(item.hDC,{r.left+px(17),r.top,contentRight-px(8),r.bottom},text,ui::Type::body,
        item.itemID>cursor_-dropped_?p.muted:p.text);
    if(item.itemState&ODS_FOCUS) DrawFocusRect(item.hDC,&r);
}

RECT Window::image_rect() const {
    return image_?image_rect(*image_):RECT{};
}

RECT Window::image_rect(const Image& image) const {
    RECT area{};
    GetClientRect(view_,&area);
    const auto padding=appearance_.px(canvasFitPadding);
    const auto scale = fit_ ? std::min({1.0, double(std::max(1L,area.right-2*padding))/image.width,
        double(std::max(1L,area.bottom-2*padding))/image.height}) : zoom_;
    const int w = std::max(1,int(std::round(image.width*scale)));
    const int h = std::max(1,int(std::round(image.height*scale)));
    const LONG x = (area.right-w)/2 + panOffset_.x, y = (area.bottom-h)/2 + panOffset_.y;
    return {x,y,x+w,y+h};
}

POINT Window::point(LPARAM lp) const {
    const auto a = image_rect();
    if (IsRectEmpty(&a)) return {};
    const auto x = std::floor(double(GET_X_LPARAM(lp)-a.left)*image_->width/(a.right-a.left));
    const auto y = std::floor(double(GET_Y_LPARAM(lp)-a.top)*image_->height/(a.bottom-a.top));
    return {LONG(std::clamp(x,-double(maxSide),double(2*maxSide))),
            LONG(std::clamp(y,-double(maxSide),double(2*maxSide)))};
}

POINT Window::snap(POINT p) const {
    if(!workspace_.gridSnap) return p;
    const auto step=workspace_.gridSize;
    const auto nearest=[&](LONG n){return n<0?-((-n+step/2)/step)*step:((n+step/2)/step)*step;};
    return {nearest(p.x),nearest(p.y)};
}

void Window::redraw(RECT dirtyPixels) {
    if (!IsRectEmpty(&dirtyPixels)) canvas_.patch(dirtyPixels);
    InvalidateRect(view_,nullptr,FALSE);
}

TransformFrame Window::transform_frame() const {
    if(!image_||tool_==Mode::polygon) return {};
    if(tool_==Mode::object&&std::popcount(objectGroup_)>1) return {};
    if(tool_==Mode::crop) return {cropArea_,D2D1::Matrix3x2F::Identity(),false,true};
    const auto& layer=doc_.current();
    if(tool_==Mode::object && objectSelected_ && layer.visible && layer.vector)
        return {layer.vectorBounds,matrix(layer.vector->matrix),true};
    if(mask_ && (selection_tool(tool_)||
        ((tool_==Mode::move||tool_==Mode::object) && (!layer.vector||borderOnly_)))) return {mask_->bounds};
    return {};
}

bool Window::polygon_close_point(LPARAM lp) const {
    if(polygon_.points.size()<3) return false;
    const auto area=image_rect();
    const auto first=polygon_.points.front();
    const int x=area.left+MulDiv(first.x,area.right-area.left,image_->width);
    const int y=area.top+MulDiv(first.y,area.bottom-area.top,image_->height);
    return std::hypot(double(GET_X_LPARAM(lp)-x),double(GET_Y_LPARAM(lp)-y))<=appearance_.px(7);
}

POINT Window::polygon_target(LPARAM lp) const {
    if(polygon_close_point(lp)) return polygon_.points.front();
    auto p=snap(point(lp));
    p={std::clamp(p.x,-LONG(maxSide),2L*maxSide),std::clamp(p.y,-LONG(maxSide),2L*maxSide)};
    if(polygon_.points.empty()||!(GetKeyState(VK_SHIFT)&0x8000)) return p;
    const auto last=polygon_.points.back();
    const LONG dx=p.x-last.x,dy=p.y-last.y;
    const LONG x=std::abs(dx),y=std::abs(dy);
    constexpr float diagonal=.41421356f;
    if(y<=x*diagonal) return {p.x,last.y};
    if(x<=y*diagonal) return {last.x,p.y};
    const LONG availableX=dx<0?last.x+maxSide:2*maxSide-last.x;
    const LONG availableY=dy<0?last.y+maxSide:2*maxSide-last.y;
    const LONG length=std::min({(x+y+1)/2,availableX,availableY});
    return {last.x+(dx<0?-length:length),last.y+(dy<0?-length:length)};
}

void Window::polygon_click(LPARAM lp,bool complete) {
    if(polygon_close_point(lp)) {finish_polygon();return;}
    if(polygon_.points.empty()) {
        polygon_.shape=Shape::lasso;
        polygon_.combine=selection_combine(combine_);
    }
    polygonPointer_=lp;
    const auto vertex=polygon_target(lp);
    auto& points=polygon_.points;
    if(points.size()<8192&&(points.empty()||points.back().x!=vertex.x||points.back().y!=vertex.y))
        points.push_back(vertex);
    if(complete) finish_polygon();
    else redraw();
}

void Window::finish_polygon() {
    if(polygon_.points.size()<3) {redraw();return;}
    selection_change(std::exchange(polygon_,SelectionOp{}));
    redraw();
}

size_t Window::crop_ratio() const {
    const auto size=cropRatios[cropRatio_].size;
    return image_&&size.cx<=doc_.width&&size.cy<=doc_.height?cropRatio_:0;
}

TransformBox Window::screen_box(const TransformFrame& frame,const Affine& change) const {
    const auto area=image_rect();
    const auto toScreen=D2D1::Matrix3x2F(float(area.right-area.left)/image_->width,0,
        0,float(area.bottom-area.top)/image_->height,float(area.left),float(area.top));
    const auto projection=frame.basis*matrix(change)*toScreen;
    auto points=corners(frame.bounds);
    for(auto& p:points) p=projection.TransformPoint(p);
    return transform_box(points,float(appearance_.px(24)));
}

D2D1_POINT_2F Window::pointer_position(LPARAM lp) const {
    const auto r=image_rect();
    const auto coordinate=[](int value,int edge,int extent,int pixels) {
        return std::clamp(float(value-edge)*pixels/std::max(1,extent),-float(maxSide),float(maxSide*2));
    };
    return {coordinate(GET_X_LPARAM(lp),r.left,r.right-r.left,image_->width),
            coordinate(GET_Y_LPARAM(lp),r.top,r.bottom-r.top,image_->height)};
}

int Window::hit_handle(const TransformFrame& frame,LPARAM lp) const {
    if(IsRectEmpty(&frame.bounds)) return noHandle;
    const auto box=screen_box(frame,identityAffine);
    const float x=float(GET_X_LPARAM(lp)),y=float(GET_Y_LPARAM(lp));
    const float tolerance=float(appearance_.px(8));
    const auto distance=[&](auto p){return std::hypot(x-p.x,y-p.y);};
    if(!frame.crop&&distance(box.rotate)<=tolerance) return rotateHandle;
    int active=noHandle;
    float closest=tolerance;
    for(int i=0;i<int(box.handles.size());++i) {
        const float value=distance(box.handles[i]);
        if(value<=closest) {active=i;closest=value;}
    }
    return active;
}

size_t Window::pick_object(LPARAM lp,POINT* hit) const {
    const auto area=image_rect();
    const int radius=std::clamp(int(std::ceil(appearance_.px(3)/
        std::max(.1,double(area.right-area.left)/image_->width))),1,4);
    const auto p=point(lp);
    const auto bounds=doc_.bounds();
    const auto& layer=doc_.current();
    if(!PtInRect(&bounds,p)&&layer.visible&&layer.opacity&&layer.vector&&
       (objectSelected_||tool_==Mode::move)) {
        auto inverse=matrix(layer.vector->matrix);
        if(inverse.Invert()) {
            const auto local=inverse.TransformPoint(pointer_position(lp));
            const auto& box=layer.vectorBounds;
            if(local.x>=box.left&&local.x<box.right&&local.y>=box.top&&local.y<box.bottom) return doc_.active;
        }
    }
    return pick_object_layer(doc_,p,radius,tool_==Mode::object,hit);
}

void Window::clear_raster_object() {
    if(!objectSelected_||doc_.current().vector) return;
    objectSelected_=false;
    if(mask_&&record_selection(label(Shape::clear),L"select-clear",{},true))
        entries_.back().selectionLayer=doc_.active;
}

void Window::select_layer_object(size_t index,std::optional<POINT> seed) {
    objectGroup_=0;
    editingMask_=false;
    const auto previous=doc_.active;
    const bool same=previous==index&&objectSelected_;
    if(!same&&!raster_object(doc_,index)) clear_raster_object();
    doc_.active=index;
    const auto& layer=doc_.current();
    objectSelected_=layer.visible&&bool(layer.vector);
    if(!raster_object(doc_,index)) return;
    borderOnly_=false;
    if(!same||!mask_||!seed||!mask_->contains(seed->x,seed->y)) {
        auto pixels=select_raster_object(doc_,seed);
        if(!pixels) {
            if(same||mask_) record_selection(label(Shape::clear),L"select-clear",{},true);
            return;
        }
        SelectionOp op;
        op.shape=Shape::alpha;
        if(seed) op.points.push_back(*seed);
        if(record_selection(L"래스터 객체 선택",describe_selection(op),std::move(pixels)))
            entries_.back().selectionLayer=previous;
    }
    objectSelected_=true;
}

void Window::select_object(size_t index,POINT hit) {
    select_layer_object(index,hit);
    const unsigned group=1u<<layer_group(doc_.current());
    const bool reveal=groupedLayers_&&(collapsedGroups_&group);
    if(reveal) collapsedGroups_&=~group;
    update(reveal);
}

RECT Window::object_group_bounds() const {
    RECT bounds{};
    for(size_t i=0;i<doc_.layers.size();++i) if(objectGroup_&(uint64_t{1}<<i)) {
        const auto object=vector_selection_bounds(doc_,i);
        UnionRect(&bounds,&bounds,&object);
    }
    return bounds;
}

void Window::select_group(uint64_t selection) {
    clear_raster_object();
    objectGroup_=selection;
    objectSelected_=selection!=0;
    if(selection) {
        doc_.active=size_t(63-std::countl_zero(selection));
        editingMask_=false;
    }
    update();
    redraw();
}

bool Window::begin_group_pointer(LPARAM lp) {
    if(tool_!=Mode::object) return false;
    const auto picked=pick_object(lp);
    const bool add=(GetKeyState(VK_SHIFT)&0x8000)!=0;
    const auto position=point(lp);
    if(add&&picked<doc_.layers.size()&&doc_.layers[picked].vector) {
        if(!doc_.layers[picked].locked) {
            const auto previous=objectGroup_?objectGroup_:
                objectSelected_&&doc_.current().vector&&!doc_.current().locked?uint64_t{1}<<doc_.active:0;
            select_group(previous^(uint64_t{1}<<picked));
        }
        return true;
    }
    const auto bounds=object_group_bounds();
    if(std::popcount(objectGroup_)>1&&((picked<doc_.layers.size()&&(objectGroup_&(uint64_t{1}<<picked)))||
        (picked==doc_.layers.size()&&PtInRect(&bounds,position)))) {
        groupMoving_=true;
        groupStart_=position;
        groupDelta_={};
        canvas_.clear_transform();
        SetCapture(view_);
        layout_options();
        return true;
    }
    if(picked<doc_.layers.size()||mask_||hit_handle(transform_frame(),lp)!=noHandle) return false;
    groupChoosing_=true;
    groupAdd_=add;
    groupStart_=position;
    groupBox_={};
    if(!add) select_group(0);
    SetCapture(view_);
    return true;
}

void Window::group_command(std::wstring_view action) {
    if(std::popcount(objectGroup_)<2) return;
    auto job=std::make_unique<Job>(Job::Type::vectorGroup);
    job->doc=doc_;
    job->recipeCommand=L"vector-group:";
    for(size_t i=0;i<doc_.layers.size();++i) if(objectGroup_&(uint64_t{1}<<i))
        job->recipeCommand+=std::to_wstring(i+1)+L",";
    job->recipeCommand.back()=L':';
    job->recipeCommand+=action;
    start(std::move(job),L"선택한 객체 처리 중…");
}


bool Window::begin_transform(LPARAM lp) {
    if(tool_!=Mode::object && tool_!=Mode::move && tool_!=Mode::crop && !selection_tool(tool_)) return false;
    if(selection_tool(tool_)&&selection_combine(combine_)!=Combine::replace) return false;
    auto frame=transform_frame();
    int hit=hit_handle(frame,lp);
    if(frame.object&&hit>=0&&hit<rotateHandle&&(GetKeyState(VK_CONTROL)&0x8000)&&
       line_shape(doc_.current().vector->kind)) hit=moveHandle;
    const auto pixel=point(lp);
    const auto position=pointer_position(lp);
    if(frame.crop) {
        if(hit==noHandle&&PtInRect(&frame.bounds,pixel)) hit=moveHandle;
        if(hit==noHandle) return false;
        transforming_={frame,position,identityAffine,hit,lp,true,{}};
        SetCapture(view_);
        layout_options();
        redraw();
        return true;
    }
    if(hit==noHandle && tool_==Mode::object) {
        POINT seed{};
        const auto picked=pick_object(lp,&seed);
        if(picked!=doc_.layers.size()) {
            select_object(picked,seed);
            frame=transform_frame();
            hit=moveHandle;
        } else if(frame.object) {
            auto inverse=frame.basis;
            if(inverse.Invert()) {
                const auto p=inverse.TransformPoint(position);
                if(p.x>=frame.bounds.left && p.x<frame.bounds.right && p.y>=frame.bounds.top && p.y<frame.bounds.bottom)
                    hit=moveHandle;
            }
        }
    }
    if(hit==noHandle && mask_ && !IsRectEmpty(&frame.bounds) && mask_->contains(pixel.x,pixel.y)) hit=moveHandle;
    if(hit==noHandle && tool_==Mode::object) {
        if(objectSelected_) {select_group(0);}
        return true;
    }
    if(hit==noHandle || IsRectEmpty(&frame.bounds)) return false;
    if((frame.object||!borderOnly_)&&!can_edit_layer()) return true;
    if(!frame.object && !borderOnly_ && (!doc_.current().visible||doc_.current().vector)) {
        note_=L"래스터 레이어를 선택하거나 변형 대상을 경계로 바꾸세요.";
        update();
        return true;
    }
    std::shared_ptr<const Document> duplicate;
    if(frame.object&&hit==moveHandle&&(altDown_||(GetAsyncKeyState(VK_MENU)&0x8000))) {
        if(doc_.layers.size()>=layerLimit) {
            note_=L"레이어를 64개까지 만들 수 있습니다.";
            update();
            return true;
        }
        auto preview=std::make_shared<Document>(doc_);
        change_layer(*preview,{LayerAction::duplicate,{}});
        duplicate=std::move(preview);
    }
    transforming_={frame,position,identityAffine,hit,lp,!frame.object&&borderOnly_,std::move(duplicate)};
    canvas_.clear_transform();
    SetCapture(view_);
    layout_options();
    redraw();
    return true;
}

void Window::update_transform(LPARAM lp,WPARAM keys) {
    auto& drag=transforming_;
    drag.lastPosition=lp;
    drag.snapPoint.reset();
    auto p=pointer_position(lp);
    const auto show=[&] {
        redraw();
        if(GetTickCount64()-lastTransformPaint_>=16) UpdateWindow(view_);
    };
    if(p.x==drag.start.x && p.y==drag.start.y) {
        drag.result=identityAffine;
        drag.cropPreview.reset();
        show();
        return;
    }
    const auto b=drag.frame.bounds;
    const auto basis=drag.frame.basis;
    const auto middle=D2D1::Point2F((b.left+b.right)*.5f,(b.top+b.bottom)*.5f);
    const auto center=basis.TransformPoint(middle);
    const bool keep=(keys&MK_SHIFT)!=0;
    const bool centered=altDown_ || (GetAsyncKeyState(VK_MENU)&0x8000)!=0;
    const bool grid=workspace_.gridSnap && !(keys&MK_CONTROL);
    const auto snapped=[&](auto point) {
        const float step=float(workspace_.gridSize);
        return D2D1::Point2F(std::round(point.x/step)*step,std::round(point.y/step)*step);
    };
    if(drag.handle==moveHandle) {
        float dx=p.x-drag.start.x,dy=p.y-drag.start.y;
        if(keep) {
            if(std::abs(dx)>std::abs(dy)) dy=0;else dx=0;
        }
        if(grid) {
            const auto base=basis.TransformPoint(D2D1::Point2F(float(b.left),float(b.top)));
            const auto aligned=snapped(D2D1::Point2F(base.x+dx,base.y+dy));
            if(!keep||dx!=0) dx=aligned.x-base.x;
            if(!keep||dy!=0) dy=aligned.y-base.y;
        }
        if(drag.frame.object&&(keys&MK_CONTROL)) {
            const auto viewport=image_rect();
            const D2D1_SIZE_F scale{float(viewport.right-viewport.left)/doc_.width,
                float(viewport.bottom-viewport.top)/doc_.height};
            if(const auto snap=snap_shape_move(doc_,{dx,dy},scale,float(appearance_.px(10)))) {
                dx=snap->delta.x;
                dy=snap->delta.y;
                drag.snapPoint=snap->point;
            }
        }
        if(!drag.frame.object) {dx=std::round(dx);dy=std::round(dy);}
        drag.result={1,0,0,1,dx,dy};
    } else if(drag.handle==rotateHandle) {
        float angle=(std::atan2(p.y-center.y,p.x-center.x)-
            std::atan2(drag.start.y-center.y,drag.start.x-center.x))*180.f/3.141592654f;
        if(keep) angle=std::round(angle/15)*15;
        drag.result=affine(D2D1::Matrix3x2F::Rotation(angle,center));
    } else {
        const auto local=transform_box(corners(b),0).handles;
        const auto original=local[drag.handle];
        const auto pivot=centered?middle:local[(drag.handle+4)%8];
        const auto world=basis.TransformPoint(original);
        p={world.x+p.x-drag.start.x,world.y+p.y-drag.start.y};
        if(grid) p=snapped(p);
        if(drag.frame.crop) {
            const auto aspect=cropRatios[crop_ratio()].size;
            if(aspect.cx) {
                const bool horizontal=original.x!=middle.x,vertical=original.y!=middle.y;
                const auto fixed=D2D1::Point2F(horizontal?pivot.x:middle.x,vertical?pivot.y:middle.y);
                const auto side=[](float distance) {return distance<0?-1L:1L;};
                const float dx=p.x-fixed.x,dy=p.y-fixed.y;
                const float units=std::max(horizontal?std::abs(dx)/aspect.cx:0.f,
                                           vertical?std::abs(dy)/aspect.cy:0.f);
                const POINT direction{!centered&&horizontal?side(dx):0,!centered&&vertical?side(dy):0};
                drag.cropPreview=fit_crop_ratio({doc_.width,doc_.height},aspect,fixed,direction,
                                               centered?units*2:units);
                show();
                return;
            }
        }
        auto inverse=basis;
        if(!inverse.Invert()) return;
        const auto target=inverse.TransformPoint(p);
        const auto ratio=[](float now,float origin,float fixed) {
            if(std::abs(origin-fixed)<.001f) return 1.f;
            const float scale=(now-fixed)/(origin-fixed);
            return std::copysign(std::clamp(std::abs(scale),.01f,64.f),scale);
        };
        float sx=ratio(target.x,original.x,pivot.x),sy=ratio(target.y,original.y,pivot.y);
        if(keep) {
            const float scale=drag.handle%2?((drag.handle%4==1)?std::abs(sy):std::abs(sx)):
                (std::abs(sx-1)>std::abs(sy-1)?std::abs(sx):std::abs(sy));
            sx=std::copysign(scale,sx);sy=std::copysign(scale,sy);
        }
        drag.result=affine(inverse*D2D1::Matrix3x2F::Scale(sx,sy,pivot)*basis);
    }
    show();
}

void Window::commit_transform(TransformDrag drag) {
    if(drag.frame.crop) {
        cropArea_=crop_drag_bounds(drag,doc_.width,doc_.height);
        redraw();
        return;
    }
    if(drag.result==identityAffine) {redraw();return;}
    if(!drag.borderOnly&&!can_edit_layer()) return;
    if(!drag.frame.object&&!drag.borderOnly&&queuedNudges_.empty()) {
        if(const auto delta=integer_translation(drag.result);delta&&translate_selection(*delta)) return;
    }
    auto job=std::make_unique<Job>(Job::Type::freeTransform);
    job->doc=drag.duplicate?*drag.duplicate:doc_;
    job->image=image_;job->selection=mask_;
    job->affine=drag.result;job->objectTransform=drag.frame.object;job->borderOnly=drag.borderOnly;
    job->duplicateObject=bool(drag.duplicate);
    job->quality=qualitySelection_&&drag.handle!=rotateHandle;
    pendingTransform_=std::move(drag);
    const auto* status=job->duplicateObject?L"객체 복제 중…":L"선택 변형 중…";
    try {start(std::move(job),status);}
    catch(...) {pendingTransform_.reset();throw;}
}

void Window::selection_animation(bool visible) {
    const bool wanted=visible && IsWindowVisible(view_) && !IsIconic(handle) && GetForegroundWindow()==handle;
    if(wanted==antsRunning_) return;
    antsRunning_=wanted && SetTimer(view_,antsTimer,85,nullptr)!=0;
    if(!wanted) KillTimer(view_,antsTimer);
}

RECT Window::cursor_status_bounds() const {
    return {viewControlsLeft_-appearance_.px(326),statusTop_+appearance_.px(1),
        viewControlsLeft_-appearance_.px(202),statusTop_+appearance_.px(ui::metrics::toolbarButton)};
}

void Window::paint_cursor_status(HDC dc,RECT bounds) const {
    if(!image_||(!cursorPosition_&&!pickerPoint_)) return;
    RECT viewport{};
    GetClientRect(view_,&viewport);
    const auto cursor=cursorPosition_.value_or(POINT{});
    if(!pickerPoint_&&!PtInRect(&viewport,cursor)) return;
    const auto limits=image_->bounds();
    const auto pixel=pickerPoint_?*pickerPoint_:point(MAKELPARAM(cursor.x,cursor.y));
    if(!PtInRect(&limits,pixel)) return;
    wchar_t label[32]{};
    swprintf_s(label,L"X %ld  Y %ld",pixel.x,pixel.y);
    appearance_.text(dc,bounds,label,ui::Type::caption,appearance_.colors().muted,
                     DT_RIGHT|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
}

void Window::render(HDC dc,RECT damage) {
    RECT a{};
    GetClientRect(view_,&a);
    Overlay overlay;
    overlay.pixelGrid=pixelGrid_;
    if(tool_==Mode::clone&&cloneSource_) overlay.sourceMarker=&*cloneSource_;
    if(pickerPoint_) overlay.sourceMarker=&*pickerPoint_;
    if(viewingMask_) {
        const auto mask=doc_.current().mask.get();
        overlay.rawMask=true;
        if(mask&&canvas_.paint(view_,dc,appearance_,*mask,image_rect(*mask),overlay)) {
            selection_animation(false);
            return;
        }
        ui::fill(dc,a,appearance_.colors().canvas);
        return;
    }
    TextCursor textCursor;
    TransformBox box;
    std::optional<LiveTransform> live;
    overlay.grid=workspace_.gridVisible?workspace_.gridSize:0;
    if(applyingLayer_) {
        overlay.reducedPreview=applyingLayer_->image.get();
        overlay.previewScale=applyingLayer_->previewScale;
    }
    if(options_) {
        const auto mode=options_->mode;
        const auto* shown=image_.get();
        const Selection* selection=mask_.get();
        if(optionResult_&&optionResult_->error.empty()) {
            if(mode==OptionMode::batch&&!optionResult_->batch.previews.empty()) {
                shown=optionResult_->batch.previews[options_->sample].get();
                selection=nullptr;
            } else if(optionResult_->type==Job::Type::selection) selection=optionResult_->selection.get();
            else if(!compare_option(mode)||IsDlgButtonChecked(optionsPane_,ID_ADJUST_ORIGINAL)!=BST_CHECKED) {
                const auto& area=mode==OptionMode::layer?optionResult_->compositeArea:optionResult_->previewArea;
                if(optionResult_->previewScale>1) {
                    overlay.reducedPreview=optionResult_->image.get();
                    overlay.previewScale=optionResult_->previewScale;
                    // Keep the last valid frame visible while a zoom change is rendered.
                    if(!optionRunning_&&!optionQueued_&&optionResult_->optionRevision==optionRevision_&&
                       overlay.previewScale!=canvas_reduction(*image_,image_rect())) queue_option_preview();
                } else if(IsRectEmpty(&area)) shown=optionResult_->image.get();
                else {
                    overlay.adjustment=optionResult_->image.get();
                    overlay.adjustmentArea=area;
                }
            }
        }
        if(mode==OptionMode::resize||mode==OptionMode::canvas||mode==OptionMode::rotate)
            selection=nullptr;
        if(selection) {overlay.bounds=selection->bounds;overlay.edges=selection->edges;}
        overlay.ants=int((GetTickCount64()/85)%8);
        if(shown&&canvas_.paint(view_,dc,appearance_,*shown,image_rect(*shown),overlay)) {
            selection_animation(canvas_.animated_outline());
            return;
        }
    }
    if(draftDocument_) {
        refresh_object_preview();
        live.emplace(LiveTransform{*draftDocument_,nullptr,identityAffine,caretText_.layout.Get(),nullptr,panning_});
        overlay.live=&*live;
        const auto& layer=draftDocument_->current();
        if(!panning_&&layer.vector&&!IsRectEmpty(&layer.vectorBounds)) {
            box=screen_box({layer.vectorBounds,matrix(layer.vector->matrix),true},identityAffine);
            overlay.box=&box;
            overlay.object=true;
            overlay.outlineOnly=true;
        }
        if(!panning_) update_text_cursor(overlay,textCursor);
    } else if(lastPaint_&&lastPaint_->preview&&entries_.back().other) {
        const auto& last=*lastPaint_;
        const auto* region=last.bucketRegion?last.bucketRegion.get():mask_.get();
        live.emplace(LiveTransform{*entries_.back().other,region,identityAffine,nullptr,&*last.preview});
        overlay.live=&*live;
        if(mask_) {overlay.bounds=mask_->bounds;overlay.edges=mask_->edges;}
    } else if(drawingShape_||pendingGradient_) {
        const auto& ink=drawingShape_?drawing_:*pendingGradient_;
        if(drawingShape_) overlay.preview=&ink;
        if(mask_) {overlay.bounds=mask_->bounds;overlay.edges=mask_->edges;}
        if(ink.kind==InkKind::gradient&&(ink.start.x!=ink.end.x||ink.start.y!=ink.end.y)) {
            live.emplace(LiveTransform{doc_,mask_.get(),identityAffine,nullptr,&ink});
            overlay.live=&*live;
        }
    } else if(groupChoosing_) {
        overlay.bounds=groupBox_;
    } else if(tool_==Mode::object&&std::popcount(objectGroup_)>1) {
        overlay.bounds=object_group_bounds();
        if((groupMoving_||groupPending_)&&(groupDelta_.x||groupDelta_.y)) {
            OffsetRect(&overlay.bounds,groupDelta_.x,groupDelta_.y);
            live.emplace(LiveTransform{doc_,nullptr,{1,0,0,1,float(groupDelta_.x),float(groupDelta_.y)},
                nullptr,nullptr,false,objectGroup_});
            overlay.live=&*live;
        }
    } else if(moving_||pendingMove_) {
        const auto delta=moving_?moveDelta_:*pendingMove_;
        const bool vector=bool(doc_.current().vector);
        overlay.bounds=mask_&&!doc_.current().vector?mask_->bounds:doc_.current().content;
        OffsetRect(&overlay.bounds,delta.x,delta.y);
        if(delta.x||delta.y) {
            live.emplace(LiveTransform{doc_,vector?nullptr:mask_.get(),{1,0,0,1,float(delta.x),float(delta.y)}});
            overlay.live=&*live;
        }
    } else if(choosing_) {
        overlay.bounds=gesture_.area;
        if(gesture_.shape==Shape::lasso) overlay.polygon=gesture_.points;
        overlay.ellipse=gesture_.shape==Shape::ellipse;
    } else if(tool_==Mode::crop) {
        overlay.bounds=cropArea_;
    } else if(mask_) {
        overlay.bounds=mask_->bounds;
        overlay.edges=mask_->edges;
    }
    POINT polygonEnd{};
    if(!polygon_.points.empty()) {
        polygonEnd=polygon_target(polygonPointer_);
        overlay.polygon=polygon_.points;
        overlay.polygonEnd=&polygonEnd;
    }
    overlay.crop=tool_==Mode::crop;
    if(overlay.crop&&choosing_) {
        const auto canvas=image_->bounds();
        IntersectRect(&overlay.bounds,&overlay.bounds,&canvas);
    }
    if(!draftDocument_&&!choosing_&&!panning_&&!drawingShape_&&!pendingGradient_&&!moving_&&!pendingMove_) {
        const auto* drag=transforming_.handle!=noHandle?&transforming_:pendingTransform_?&*pendingTransform_:nullptr;
        const auto frame=drag?drag->frame:transform_frame();
        if(frame.crop&&!IsRectEmpty(&frame.bounds)) {
            if(drag) overlay.bounds=crop_drag_bounds(*drag,doc_.width,doc_.height);
            box=screen_box({overlay.bounds},identityAffine);
            overlay.box=&box;
        } else if(!IsRectEmpty(&frame.bounds)) {
            const auto change=drag?drag->result:identityAffine;
            box=screen_box(frame,change);
            overlay.box=&box;
            overlay.object=frame.object;
            if(!frame.object) overlay.outline=change;
            if(drag && !drag->borderOnly && change!=identityAffine) {
                live.emplace(LiveTransform{drag->duplicate?*drag->duplicate:doc_,
                    frame.object?nullptr:mask_.get(),change});
                overlay.live=&*live;
            }
            if(drag) overlay.snapPoint=drag->snapPoint;
        }
    }
    const auto* selectedInk=tool_==Mode::object&&objectSelected_&&doc_.current().visible?
        doc_.current().vector.get():nullptr;
    const auto* angleInk=drawingShape_?&drawing_:draftDocument_?draftDocument_->current().vector.get():selectedInk;
    if(angleInk&&line_shape(angleInk->kind)) {
        std::array<D2D1_POINT_2F,4> points;
        const auto anchors=shape_anchors(*angleInk,points);
        const auto* drag=transforming_.handle!=noHandle?&transforming_:pendingTransform_?&*pendingTransform_:nullptr;
        const auto change=matrix(drag&&drag->frame.object?drag->result:identityAffine);
        overlay.line=std::array{change.TransformPoint(anchors[0]),change.TransformPoint(anchors[1])};
    }
    if((overlay.live&&!overlay.live->fill&&!overlay.live->vectorGroup)||
       (tool_==Mode::object&&objectSelected_&&std::popcount(objectGroup_)<=1)||
       tool_==Mode::move) {
        if(image_&&(overlay.live||doc_.current().vector)) overlay.outside=&doc_;
    }
    const auto displayed=image_?image_rect():RECT{};
    if(cursorPosition_&&PtInRect(&a,*cursorPosition_)&&PtInRect(&displayed,*cursorPosition_)) {
        const auto combine=selection_hint_mode();
        if(combine!=Combine::replace) overlay.selectionHint=SelectionHint{*cursorPosition_,combine};
    }
    overlay.ants=int((GetTickCount64()/85)%8);
    if(live||transforming_.handle!=noHandle) lastTransformPaint_=GetTickCount64();
    bool partial=pickerPoint_||partial_stroke();
    if(stationary_selection()) {
        const auto dirty=selection_dirty();
        RECT visible{};
        partial=IntersectRect(&visible,&dirty,&a)&&damage.left<=visible.left&&damage.top<=visible.top&&
            damage.right>=visible.right&&damage.bottom>=visible.bottom;
    }
    if(image_&&canvas_.paint(view_,dc,appearance_,*image_,displayed,overlay,partial?damage:RECT{})) {
        selection_animation(canvas_.animated_outline());
        return;
    }
    selection_animation(false);
    ui::fill(dc,a,appearance_.colors().canvas);
    appearance_.text(dc,a,image_ ? L"캔버스를 표시할 수 없습니다" : busy_ ? L"이미지 여는 중…" :
        L"이미지 열기  ·  새 이미지  ·  파일 끌어놓기",ui::Type::body,appearance_.colors().muted,
        DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
}

// Keep the system hotspot and both cursor masks. The badge travels with the
// hardware cursor, so pointer motion never requires repainting the canvas.
HCURSOR Window::tool_cursor(HCURSOR base) {
    if(toolCursor_&&cursorBase_==base&&cachedIcon_==cursorIcon_&&cursorDpi_==appearance_.dpi())
        return toolCursor_;
    ICONINFO info{};
    if(!GetIconInfo(base,&info)) return base;
    const int side=GetSystemMetricsForDpi(SM_CXCURSOR,appearance_.dpi());
    const int badge=std::max(4,side/4),icon=appearance_.px(ui::metrics::commandIcon);
    const int x=side,y=std::clamp(int(info.yHotspot)-badge/2,1,side-badge-1);
    const int width=side+badge+2;
    const auto dc=CreateCompatibleDC(nullptr),source=CreateCompatibleDC(nullptr);
    BITMAPINFO format{};
    format.bmiHeader={sizeof(BITMAPINFOHEADER),width,-side,1,32,BI_RGB};
    DWORD* bits{};
    const auto bitmap=CreateDIBSection(dc,&format,DIB_RGB_COLORS,reinterpret_cast<void**>(&bits),nullptr,0);
    const auto mask=CreateBitmap(width,side,1,1,nullptr);
    const auto artwork=CreateBitmap(icon,icon,1,32,nullptr);
    HCURSOR result{};
    if(dc&&source&&bitmap&&mask&&artwork) {
        const auto old=SelectObject(dc,bitmap),oldSource=SelectObject(source,artwork);
        PatBlt(dc,0,0,width,side,BLACKNESS);
        DrawIconEx(dc,0,0,base,side,side,0,nullptr,DI_NORMAL);
        PatBlt(source,0,0,icon,icon,WHITENESS);
        ui::draw_tool_icon(source,appearance_,cursorIcon_,{0,0},RGB(0,0,0));
        PatBlt(dc,x,y-1,badge+2,badge+2,WHITENESS);
        SetStretchBltMode(dc,HALFTONE);
        SetBrushOrgEx(dc,0,0,nullptr);
        StretchBlt(dc,x+1,y,badge,badge,source,0,0,icon,icon,SRCCOPY);
        SelectObject(dc,mask);
        PatBlt(dc,0,0,width,side,WHITENESS);
        DrawIconEx(dc,0,0,base,side,side,0,nullptr,DI_MASK);
        PatBlt(dc,x,y-1,badge+2,badge+2,BLACKNESS);
        SelectObject(dc,old);
        SelectObject(source,oldSource);
        GdiFlush();
        // Use the AND mask for transparency even for alpha-based system cursors.
        for(int i=0;i<width*side;++i) bits[i]&=0xffffff;
        ICONINFO combined{FALSE,info.xHotspot,info.yHotspot,mask,bitmap};
        result=CreateIconIndirect(&combined);
    }
    DeleteDC(source);DeleteDC(dc);
    DeleteObject(bitmap);DeleteObject(mask);DeleteObject(artwork);
    DeleteObject(info.hbmMask);DeleteObject(info.hbmColor);
    if(!result) return base;
    if(toolCursor_) DestroyCursor(toolCursor_);
    cursorBase_=base;cachedIcon_=cursorIcon_;cursorDpi_=appearance_.dpi();
    return toolCursor_=result;
}

void Window::hide_canvas_options() {
    optionsHidden_=true;
    if(IsChild(optionsPane_,GetFocus())) {
        const bool text=editing_object()&&objectProperties_->ink.kind==InkKind::text;
        SetFocus(text?textInput_:view_);
    }
    layout_options();
}

void Window::report_error(std::wstring text) {
    note_=std::move(text);
    invalidate_status();
}

void Window::pick_color(POINT p,bool secondary,bool merged) {
    lastPaint_.reset();
    paintSlot_=secondary?ui::ColorSlot::secondary:ui::ColorSlot::primary;
    colors_.select_slot(paintSlot_);
    const auto source=merged?image_.get():doc_.current().image.get();
    const auto picked=sample(source,p,sampleRadius_);
    colors_.set_color(picked);
    sampleNotice_=merged?L"합성 이미지에서 추출":L"활성 레이어에서 추출";
    sampleNotice_+=secondary?L" · 오른쪽 색 #":L" · 왼쪽 색 #";
    sampleNotice_+=color_text(picked);
    note_=sampleNotice_;
    update();
}

void Window::clear_picker_point() {
    if(!pickerPoint_) return;
    pickerPoint_.reset();
    update_canvas_name();
    invalidate_status();
    redraw();
}

void Window::follow_picker() {
    if(!pickerPoint_||!image_) return;
    const auto p=*pickerPoint_;
    const auto area=image_rect(),bounds=image_->bounds();
    RECT view{};
    GetClientRect(view_,&view);
    // Follow the pixel center at high zoom without moving the system pointer.
    const auto follow=[pad=appearance_.px(10)](LONG index,LONG count,LONG from,LONG to,LONG extent) {
        const LONG center=from+LONG((index+.5)*(to-from)/count);
        const LONG margin=std::min<LONG>(pad,(extent-1)/2);
        return std::clamp(center,margin,extent-1-margin)-center;
    };
    if(!IsRectEmpty(&view)) {
        panOffset_.x+=follow(p.x,bounds.right,area.left,area.right,view.right);
        panOffset_.y+=follow(p.y,bounds.bottom,area.top,area.bottom,view.bottom);
    }
}

bool Window::picker_key(WPARAM key) {
    if(tool_!=Mode::picker||!image_||foreground_busy()||viewingMask_||GetCapture()||
       (GetKeyState(VK_CONTROL)&0x8000)) return false;
    if(key==VK_ESCAPE&&pickerPoint_) {clear_picker_point();return true;}
    if(key!=VK_RETURN&&key!=VK_HOME&&key!=VK_END&&(key<VK_LEFT||key>VK_DOWN)) return false;

    const auto area=image_rect(),bounds=image_->bounds();
    RECT view{},visible{};
    GetClientRect(view_,&view);
    POINT p{image_->width/2,image_->height/2};
    if(pickerPoint_) p=*pickerPoint_;
    else if(IntersectRect(&visible,&area,&view)) {
        POINT start{(visible.left+visible.right)/2,(visible.top+visible.bottom)/2};
        if(cursorPosition_&&PtInRect(&visible,*cursorPosition_)) start=*cursorPosition_;
        p=point(MAKELPARAM(start.x,start.y));
    }
    const bool shift=(GetKeyState(VK_SHIFT)&0x8000)!=0;
    const int step=shift?10:1;
    if(key==VK_HOME) p={};
    if(key==VK_END) p={bounds.right-1,bounds.bottom-1};
    p.x=std::clamp(p.x+(key==VK_RIGHT?step:key==VK_LEFT?-step:0),0L,bounds.right-1);
    p.y=std::clamp(p.y+(key==VK_DOWN?step:key==VK_UP?-step:0),0L,bounds.bottom-1);
    if(key!=VK_RETURN&&pickerPoint_&&p.x==pickerPoint_->x&&p.y==pickerPoint_->y) return true;
    const auto previous=pickerPoint_;
    const auto pan=panOffset_;
    pickerPoint_=p;
    follow_picker();
    if(key==VK_RETURN) pick_color(p,shift,sampleMerged_);
    else {
        const auto previousPreview=note_.empty()?pickerPreview_:std::wstring{};
        sampleNotice_.clear();
        note_.clear();
        update_canvas_name();
        // Moving the sampler changes text only. Color swatches are updated on commit.
        auto field=cursor_status_bounds();
        if(pickerPreview_!=previousPreview) field.left=0;
        if(field.right>0) InvalidateRect(handle,&field,FALSE);
    }
    // Reading the next source pixel must still update UIA and the status bar.
    // Repaint the image only if the visible marker or viewport has moved.
    if(previous&&pan.x==panOffset_.x&&pan.y==panOffset_.y) {
        const auto before=source_marker_center(*previous,*image_,area);
        const auto after=source_marker_center(p,*image_,area);
        if(before.x!=after.x||before.y!=after.y) {
            const auto damage=marker_damage(before,after);
            InvalidateRect(view_,&damage,FALSE);
        }
        return true;
    }
    redraw();
    return true;
}

void Window::pointer_down(UINT msg, LPARAM lp) {
    clear_picker_point();
    const bool pan=msg==WM_MBUTTONDOWN||(GetKeyState(VK_SPACE)&0x8000);
    if(!pan) yield_recovery(tool_==Mode::brush||tool_==Mode::pencil||tool_==Mode::erase||tool_==Mode::clone);
    if (!image_ || foreground_busy() || GetCapture() == view_) return;
    if(options_&&msg!=WM_MBUTTONDOWN) {
        const auto mode=options_->mode;
        if(mode==OptionMode::tolerance||mode==OptionMode::colorToAlpha||mode==OptionMode::vignette) {
            const auto p=point(lp);
            const auto bounds=doc_.bounds();
            if(PtInRect(&bounds,p)) {
                if(mode==OptionMode::tolerance) {
                    options_->seed=p;
                    queue_option_preview();
                } else if(mode==OptionMode::colorToAlpha) {
                    const auto pixel=doc_.current().image->row(p.y)[p.x];
                    if(pixel>>24&&set_alpha_source(pixel)) queue_option_preview();
                } else {
                    settingObjectFields_=true;
                    SetDlgItemInt(optionsPane_,ID_VIGNETTE_CENTER_X,doc_.width==1?50:MulDiv(p.x,100,doc_.width-1),FALSE);
                    SetDlgItemInt(optionsPane_,ID_VIGNETTE_CENTER_Y,doc_.height==1?50:MulDiv(p.y,100,doc_.height-1),FALSE);
                    settingObjectFields_=false;
                    queue_option_preview();
                }
            }
        }
        return;
    }
    if(optionRunning_&&!options_) return;
    if(editing_object()&&msg!=WM_MBUTTONDOWN) {
        if(objectProperties_->ink.kind==InkKind::text) select_canvas_text(lp,true);
        return;
    }
    if(!pan||GetFocus()!=textInput_) SetFocus(view_);
    if (pan) {
        panning_ = true;
        panStart_ = {GET_X_LPARAM(lp)-panOffset_.x, GET_Y_LPARAM(lp)-panOffset_.y};
        if(editing_object()) layout_options();
    } else {
        if(viewingMask_) return;
        if(tool_==Mode::polygon) {polygon_click(lp);return;}
        if(msg==WM_LBUTTONDOWN&&begin_group_pointer(lp)) return;
        if(begin_transform(lp)) return;
        const auto p = point(lp);
        const auto bounds = image_->bounds();
        const bool dragSelect=tool_==Mode::select||tool_==Mode::ellipse||tool_==Mode::lasso;
        if(!PtInRect(&bounds,p)&&!dragSelect&&!(tool_==Mode::move&&pick_object(lp)==doc_.active)) return;
        const bool ctrl=(GetKeyState(VK_CONTROL)&0x8000)!=0;
        if(tool_==Mode::clone) {
            if(!can_edit_pixels()||!doc_.current().visible) return;
            if(!cloneSampleMerged_&&!doc_.current().image) {
                note_=L"빈 레이어에 복제하려면 도구 옵션에서 합성 기준을 켜세요.";
                update();
                return;
            }
            if(ctrl||clonePicking_) {
                cloneSource_=p;
                clonePicking_=false;
                note_=L"복제 원본 지정 · 칠할 위치에서 드래그";
                update();
                redraw();
                return;
            }
            if(!cloneSource_||!PtInRect(&bounds,*cloneSource_)) {
                note_=L"Ctrl을 누른 채 클릭해 복제 원본을 지정하세요.";
                update();
                return;
            }
        }
        if(tool_==Mode::picker||temporary_picker()) {
            pick_color(p,msg==WM_RBUTTONDOWN,sampleMerged_!=(tool_==Mode::picker&&ctrl));
            return;
        }
        if(paint_tool()) {
            lastPaint_.reset();
            paintSlot_=msg==WM_RBUTTONDOWN?ui::ColorSlot::secondary:ui::ColorSlot::primary;
            colors_.select_slot(paintSlot_);
        }
        if(tool_==Mode::move) {
            if((!doc_.current().image && !doc_.current().vector) || !doc_.current().visible ||
                (!doc_.current().vector && mask_ && !mask_->contains(p.x,p.y))) return;
            moving_=true;
            canvas_.clear_transform();
            anchor_=p;
            moveDelta_={};
            const auto& layer=doc_.current();
            const auto r=mask_&&!layer.vector?mask_->bounds:layer.content;
            moveBase_={r.left,r.top};
            if(layer.vector) {
                const auto& ink=*layer.vector;
                const auto& m=ink.matrix;
                const auto position=[](float value){return LONG(std::round(std::clamp(value,-1.e8f,1.e8f)));};
                moveBase_={position(m[0]*ink.start.x+m[2]*ink.start.y+m[4]),
                           position(m[1]*ink.start.x+m[3]*ink.start.y+m[5])};
            }
            SetCapture(view_);
            return;
        }
        if(tool_==Mode::shape||tool_==Mode::text||tool_==Mode::bucket||tool_==Mode::gradient||tool_==Mode::pattern) {
            if((tool_==Mode::bucket||tool_==Mode::gradient||tool_==Mode::pattern) &&
                (!can_edit_pixels()||!doc_.current().visible)) return;
            if(tool_==Mode::text) {
                const auto aligned=snap(p);
                place_text({std::clamp(aligned.x,0L,bounds.right-1),std::clamp(aligned.y,0L,bounds.bottom-1)});
                return;
            }
            if(tool_==Mode::bucket) {
                Ink fill{InkKind::bucket,true,1,paint_color(),p,p,{}};
                fill.tolerance=bucketTolerance_;
                fill.global=bucketGlobal_||(GetKeyState(VK_SHIFT)&0x8000);
                fill.merged=bucketMerged_;
                commit_ink(std::move(fill));return;
            }
            if(tool_==Mode::pattern) {
                Ink fill{InkKind::pattern,true,patternSize_,paint_color(),p,p,{}};
                fill.pattern=pattern_;
                fill.endColor=opposite_paint_color();
                commit_ink(std::move(fill));
                return;
            }
            const auto kind=tool_==Mode::gradient?InkKind::gradient:shape_;
            const auto aligned=snap(p);
            drawing_={kind,antialias_,kind==InkKind::highlighter?1:diameter_,0,aligned,aligned,{}};
            if(rounded_shape(kind)) drawing_.cornerRadius=cornerRadius_;
            drawing_.outline=filled_shape(kind)&&shapeOutlineDefault_;
            apply_palette(drawing_);
            drawing_.radial=gradientRadial_;
            if(kind==InkKind::gradient) canvas_.clear_transform();
            drawingShape_=true;
            shapePointer_=lp;
            SetCapture(view_);
            redraw();
            return;
        }
        if (selection_tool(tool_)||tool_==Mode::crop) {
            gesture_={};
            gesture_.shape=tool_==Mode::ellipse?Shape::ellipse:tool_==Mode::lasso?Shape::lasso:
                tool_==Mode::wand?Shape::wand:Shape::rectangle;
            gesture_.combine=tool_==Mode::crop?Combine::replace:selection_combine(combine_);
            if(tool_==Mode::wand) {
                gesture_.points.push_back(p);
                gesture_.tolerance=tolerance_;
                gesture_.merged=sampleMerged_;
                gesture_.global=globalWand_||(GetKeyState(VK_SHIFT)&0x8000);
                selection_change(std::move(gesture_));
                return;
            }
            choosing_ = true;
            anchor_ = tool_==Mode::lasso?p:snap(p);
            anchor_.x=std::clamp(anchor_.x,-LONG(maxSide),2L*maxSide);
            anchor_.y=std::clamp(anchor_.y,-LONG(maxSide),2L*maxSide);
            if(tool_==Mode::crop) layout_options();
        } else {
            if(!(editingMask_?can_edit_layer():can_edit_pixels())) return;
            if(!doc_.current().visible) {
                note_=L"숨긴 레이어입니다. 레이어 패널에서 표시를 켜세요.";
                update();
                return;
            }
            const bool clone=tool_==Mode::clone;
            const bool pencil=tool_==Mode::pencil;
            const bool erasing=tool_==Mode::erase;
            UINT strength=100,hardness=100;
            // Before the options panel is opened the controls do not exist yet.
            if((clone||tool_==Mode::brush||erasing)&&GetDlgItem(optionsPane_,ID_BRUSH_OPACITY)) {
                BOOL valid{};
                strength=GetDlgItemInt(optionsPane_,clone?ID_CLONE_STRENGTH:ID_BRUSH_OPACITY,&valid,FALSE);
                if(!valid||strength>100||!strength) {
                    note_=valid&&strength==0?L"획의 강도가 0%입니다.":L"강도 또는 불투명도를 0–100%로 입력하세요.";
                    update();
                    return;
                }
                hardness=GetDlgItemInt(optionsPane_,clone?ID_CLONE_HARDNESS:ID_BRUSH_HARDNESS,&valid,FALSE);
                if(!valid||hardness>100) {
                    note_=L"경도를 0–100%로 입력하세요.";
                    update();
                    return;
                }
            }
            lastPaint_.reset();
            painting_.emplace();
            painting_->layer=doc_.active;
            painting_->content=doc_.current().content;
            painting_->mask=editingMask_;
            brushOp_ = {};
            brushOp_.kind = clone?Kind::clone:pencil?Kind::pencil:erasing?Kind::erase:Kind::stroke;
            brushOp_.strength=int(strength);
            brushOp_.hardness=int(hardness);
            brushOp_.smoothStroke=!pencil&&smoothBrush_;
            brushOp_.keepAlpha=!editingMask_&&(pencil||tool_==Mode::brush)&&
                IsDlgButtonChecked(optionsPane_,ID_KEEP_ALPHA)==BST_CHECKED;
            const auto setting=[&](int id) {
                return tool_==Mode::brush&&!editingMask_&&!erasing?
                    int(std::min(100u,GetDlgItemInt(optionsPane_,id,nullptr,FALSE))):0;
            };
            brushStart_={tool_==Mode::brush&&!editingMask_&&!erasing?setting(ID_BRUSH_START_WIDTH):100};
            brushDynamics_=setting(ID_BRUSH_DYNAMICS);
            brushTaper_=setting(ID_BRUSH_TAPER);
            brushOp_.pickup=setting(ID_BRUSH_PICKUP);
            brushOp_.grain=setting(ID_BRUSH_GRAIN);
            if(tool_==Mode::brush&&!editingMask_&&!erasing) brushOp_.tip=brushPresets[brushPreset_].tip;
            if(brushOp_.tip!=Operation::Tip::round||brushDynamics_||brushOp_.pickup||brushOp_.grain) brushOp_.smoothStroke=true;
            if(clone) {
                brushOp_.cloneSource=*cloneSource_;
                brushOp_.cloneMerged=cloneSampleMerged_;
                brushOp_.heal=IsDlgButtonChecked(optionsPane_,ID_CLONE_HEAL)==BST_CHECKED;
                if(cloneSampleMerged_) cloneMergedImage_=image_;
            }
            brushOp_.brush = pencil?1:diameter_;
            painting_->pixels=Patch(brushOp_.brush,recovering()?recovery_:nullptr);
            brushOp_.color = erasing?0:paint_color();
            if(editingMask_) {
                auto& layer=doc_.current();
                // History versions share buffers in chronological order. Only live sibling
                // layers must keep a separate mask when this layer is painted.
                const bool shared=layer.mask&&std::any_of(doc_.layers.begin(),doc_.layers.end(),
                    [&](const Layer& other){return &other!=&layer&&(other.mask==layer.mask||other.maskSource==layer.mask);});
                if(!layer.mask||shared||layer.maskSource) {
                    if(!layer.mask) doc_.require_capacity(size_t(doc_.width)*doc_.height);
                    auto cloned=create(doc_.width,doc_.height,layer.mask?0:0xffffffffu);
                    if(layer.mask) std::copy_n(layer.mask->row(0),cloned->count(),cloned->row(0));
                    beforeStroke_=doc_;
                    layer.maskSource.reset();
                    layer.mask=std::move(cloned);
                    if(image_==layer.image) image_=composite(doc_);
                }
                brushOp_.color=erasing?0:0xffffffffu;
            } else if(!erasing&&!doc_.current().image) beforeStroke_=doc_;
            previous_ = p;
            strokeStabilizerStrength_=tool_==Mode::brush?std::clamp(
                int(GetDlgItemInt(optionsPane_,ID_BRUSH_STABILIZE,nullptr,FALSE)),0,100):0;
            if(strokeStabilizerStrength_) strokeStabilizer_.emplace(p);
            else strokeStabilizer_.reset();
        }
    }
    SetCapture(view_);
    pointer_move(lp);
}

Combine Window::selection_hint_mode() const {
    if(!image_||viewingMask_||!selection_tool(tool_)||foreground_busy()||editing_options()||panning_||
       transforming_.handle!=noHandle)
        return Combine::replace;
    if(choosing_) return gesture_.combine;
    if(!polygon_.points.empty()) return polygon_.combine;
    return selection_combine(combine_);
}

void Window::update_shape_drag(LPARAM lp) {
    shapePointer_=lp;
    auto end=snap(point(lp));
    if(altDown_||(GetAsyncKeyState(VK_MENU)&0x8000)) end=constrained_shape_end(drawing_.kind,drawing_.start,end);
    if(drawing_.end.x==end.x&&drawing_.end.y==end.y) return;
    drawing_.end=end;
    redraw();
    if(drawing_.kind==InkKind::gradient&&GetTickCount64()-lastTransformPaint_>=16) UpdateWindow(view_);
}

void Window::pointer_move(LPARAM lp,WPARAM keys) {
    if(groupMoving_||groupChoosing_) {
        const auto to=point(lp);
        if(groupMoving_) groupDelta_={to.x-groupStart_.x,to.y-groupStart_.y};
        else groupBox_={std::min(groupStart_.x,to.x),std::min(groupStart_.y,to.y),
                        std::max(groupStart_.x,to.x),std::max(groupStart_.y,to.y)};
        redraw();
    } else if(transforming_.handle!=noHandle) update_transform(lp,keys);
    else if (panning_) {
        panOffset_ = {GET_X_LPARAM(lp)-panStart_.x, GET_Y_LPARAM(lp)-panStart_.y};
        redraw();
    } else if(!polygon_.points.empty()) {
        if(polygonPointer_!=lp) {polygonPointer_=lp;redraw();}
    } else if(drawingShape_) {
        update_shape_drag(lp);
    } else if(moving_) {
        const auto position=point(lp);
        const POINT delta{position.x-anchor_.x,position.y-anchor_.y};
        const auto aligned=snap({moveBase_.x+delta.x,moveBase_.y+delta.y});
        moveDelta_=delta.x||delta.y?POINT{aligned.x-moveBase_.x,aligned.y-moveBase_.y}:POINT{};
        redraw();
        if(GetTickCount64()-lastTransformPaint_>=16) UpdateWindow(view_);
    } else if (choosing_) {
        const auto raw = gesture_.shape==Shape::lasso?point(lp):snap(point(lp));
        const bool grid=workspace_.gridSnap && gesture_.shape!=Shape::lasso;
        // Preserve the drag geometry. Selection rasterization clips it to the document.
        POINT end{std::clamp(raw.x,-LONG(maxSide),2L*maxSide),std::clamp(raw.y,-LONG(maxSide),2L*maxSide)};
        if(tool_==Mode::crop) end={std::clamp(raw.x,0L,LONG(image_->width-!grid)),
                                  std::clamp(raw.y,0L,LONG(image_->height-!grid))};
        if(gesture_.shape==Shape::lasso) {
            if(gesture_.points.size()<8192 && (gesture_.points.empty() ||
                end.x!=gesture_.points.back().x || end.y!=gesture_.points.back().y)) gesture_.points.push_back(end);
        } else {
            const auto aspect=tool_==Mode::crop?cropRatios[crop_ratio()].size:SIZE{};
            if(aspect.cx) {
                const LONG dx=end.x-anchor_.x,dy=end.y-anchor_.y;
                const float units=std::max(float(std::abs(dx))/aspect.cx,float(std::abs(dy))/aspect.cy);
                gesture_.area=dx||dy?fit_crop_ratio({doc_.width,doc_.height},aspect,
                    D2D1::Point2F(float(anchor_.x),float(anchor_.y)),{dx<0?-1L:1L,dy<0?-1L:1L},units):RECT{};
                redraw();
                return;
            }
            if(GetKeyState(VK_SHIFT)&0x8000) {
                const LONG extent=std::min(std::abs(end.x-anchor_.x),std::abs(end.y-anchor_.y));
                end={anchor_.x+(end.x<anchor_.x?-extent:extent),anchor_.y+(end.y<anchor_.y?-extent:extent)};
            }
            gesture_.area={std::min(end.x,anchor_.x),std::min(end.y,anchor_.y),
                std::max(end.x,anchor_.x)+(!grid||end.x==anchor_.x),
                std::max(end.y,anchor_.y)+(!grid||end.y==anchor_.y)};
        }
        redraw();
    } else if (painting_) {
        const auto p=point(lp);
        paint_stroke_point(strokeStabilizer_?strokeStabilizer_->advance(p,strokeStabilizerStrength_):p);
    }
}

void Window::paint_stroke_point(POINT p) {
    if (!brushOp_.points.empty() && p.x == previous_.x && p.y == previous_.y) return;
    const size_t first=brushOp_.points.size();
    int width=brushOp_.brush;
    if(brushDynamics_) {
        const auto now=DWORD(GetMessageTime());
        const auto elapsed=std::clamp<DWORD>(now-brushTime_,1,100);
        const auto scale=double(image_rect().right-image_rect().left)/image_->width;
        const double speed=std::hypot(p.x-previous_.x,p.y-previous_.y)*scale/elapsed;
        const auto desired=brushOp_.brush*(1.-brushDynamics_*.01*std::min(1.,speed/1.5));
        const auto d=brushOp_.diameters.empty()?brushOp_.brush:
            std::lerp(double(brushStart_.previousWidth),desired,1.-std::exp(-double(elapsed)/18.));
        width=std::clamp(int(d+.5),1,brushOp_.brush);
        brushTime_=now;
    }
    if(brushDynamics_||brushStart_.percent<100) brushStart_.append(brushOp_,p,width);
    else brushOp_.points.push_back(p);
    for(size_t i=first;i<brushOp_.points.size();++i) {
        const auto sample=brushOp_.points[i];
        auto* patch=beforeStroke_?nullptr:&painting_->pixels;
        auto* coverage=feathered_brush(brushOp_)?&brushCoverage_:nullptr;
        // Track only long, thin diagonal moves. Keep short samples allocation-free.
        std::optional<StrokeDamage> bands;
        const auto dx=std::abs(sample.x-previous_.x),dy=std::abs(sample.y-previous_.y);
        if(std::min(dx,dy)>std::max(128,brushOp_.brush*3)&&int64_t(dx)*dy>=65536)
            bands.emplace();
        auto* damage=bands?&*bands:nullptr;
        const auto area=painting_->mask?stroke(*doc_.current().mask,previous_,sample,brushOp_,
            mask_?mask_->bounds:doc_.bounds(),patch,mask_.get(),
            {.coverage=coverage,.originalDestination=beforeStroke_?beforeStroke_->current().mask.get():nullptr,
             .initialDestination=0xffffffffu,.mask=true,.damage=damage}):
            draw_segment(doc_,brushOp_,previous_,sample,mask_.get(),patch,
                {.image=cloneMergedImage_.get(),.snapshot=&cloneMergedOriginal_,
                 .coverage=coverage,.sampleIndex=i,.damage=damage});
        previous_=sample;
        if (!IsRectEmpty(&area)) {
            // Preserve the old composite tiles before live recomposition overwrites them.
            if(cloneMergedImage_&&cloneMergedImage_==image_&&!direct_composite(doc_)) {
                if(damage) damage->for_each_area([&](RECT r){cloneMergedOriginal_.remember(*image_,r);});
                else cloneMergedOriginal_.remember(*image_,area);
            }
            refresh_pixels(area,nullptr,damage);
        }
    }
}

void Window::finish_stroke() {
    auto patch = std::move(*painting_);
    painting_.reset();
    const bool maskStroke=patch.mask;
    Entry entry;
    if(beforeStroke_) {
        const auto& layer=doc_.current();
        if(maskStroke||!IsRectEmpty(&layer.content)) {
            entry.retained=snapshot_bytes(*beforeStroke_,doc_);
            entry.other=std::exchange(beforeStroke_,std::nullopt);
            // A multilayer composite has its own buffer. Only the new pixels
            // need to be recomposed when the first raster stroke is undone.
            entry.keepComposite=!maskStroke&&doc_.layers.size()>1;
            if(entry.keepComposite) patch.content=layer.content;
        } else {
            doc_=std::move(*beforeStroke_);
            beforeStroke_.reset();
        }
    }
    if(entry.other||patch.pixels.bytes()) {
        const bool maskAdded=maskStroke&&entry.other&&!entry.other->current().mask;
        entry.pixels.emplace(std::move(patch));
        entry.title=maskStroke?L"마스크 브러시":brushOp_.heal?L"잡티 보정":label(brushOp_.kind);
        auto command=describe(brushOp_);
        if(maskStroke) command.insert(0,L"mask-");
        push(std::move(entry),with_layer(std::move(command)),true);
        if(!maskStroke&&(brushOp_.kind==Kind::stroke||brushOp_.kind==Kind::pencil))
            lastPaint_=LastPaint{tool_,doc_.active,paintSlot_,false,{}};
        if(!maskAdded) update_thumbnail(doc_.active);
        update(true,maskAdded);
        const auto due=tabs_[activeTab_].checkpointAt;
        if(due&&!recovery_&&GetTickCount64()>=due) PostMessageW(handle,WM_TIMER,recoveryTimer,0);
    }
}

void Window::ipc_command(std::string_view cmd,fw3::ipc::Reply& reply) {
    if(cmd=="undo"||cmd=="redo"||cmd.starts_with("brush ")) yield_recovery(cmd.starts_with("brush "));
    auto& result=reply.json;
    const bool blocked=foreground_busy()||playback||liveProcess||editing_options()||GetCapture()||painting_||
        editingMask_||viewingMask_||transforming_.handle!=noHandle||!polygon_.points.empty();
    if(cmd=="canvas info") {
        result="{\"width\":"+std::to_string(doc_.width)+",\"height\":"+std::to_string(doc_.height)+
            ",\"tab\":"+std::to_string(activeTab_+1)+",\"tabs\":"+std::to_string(tabs_.size())+
            ",\"layers\":"+std::to_string(doc_.layers.size())+",\"layer\":"+std::to_string(doc_.active+1)+
            ",\"revision\":"+std::to_string(revision_)+",\"dirty\":"+(dirty()?"true":"false")+
            ",\"busy\":"+(blocked?"true":"false")+"}";
        return;
    }
    if(blocked||!image_) {result="{\"error\":\"canvas busy or unavailable\"}";return;}
    if(cmd=="canvas snapshot") {
        release_composite(); // The shared mapping needs another full frame.
        GUID id{};
        wchar_t token[40]{};
        if(FAILED(CoCreateGuid(&id))||!StringFromGUID2(id,token,40)) throw std::runtime_error("GUID");
        const auto name=std::wstring(L"Local\\FW3.Canvas.")+token;
        const auto bytes=image_->count()*sizeof(Pixel);
        if(bytes>MAXDWORD-8) throw std::runtime_error("Snapshot size");
        reply.mapping.reset(CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,DWORD(bytes+8),name.c_str()));
        if(!reply.mapping||GetLastError()==ERROR_ALREADY_EXISTS) throw std::runtime_error("Mapping");
        auto data=static_cast<DWORD*>(MapViewOfFile(reply.mapping.get(),FILE_MAP_WRITE,0,0,bytes+8));
        if(!data) throw std::runtime_error("Map");
        data[0]=image_->width;
        data[1]=image_->height;
        std::memcpy(data+2,image_->row(0),bytes);
        UnmapViewOfFile(data);
        result="{\"mapping\":"+fw3::ipc::quote(token)+"}";
        return;
    }
    if(cmd=="undo"||cmd=="redo") {
        const bool back=cmd=="undo";
        if(back?cursor_<=dropped_:cursor_>=operations_.size()) {
            result="{\"error\":\"history boundary\"}";return;
        }
        travel(back?cursor_-1:cursor_+1);
    } else if(cmd.starts_with("brush ")) {
        cmd.remove_prefix(6);
        if(!(cmd.starts_with("stroke:")||cmd.starts_with("start-width:")||cmd.starts_with("taper:")||cmd.starts_with("stabilize:")||
             cmd.starts_with("pencil:")||cmd.starts_with("keep-alpha:"))) return;
        if(!doc_.current().visible||doc_.current().locked||doc_.current().vector) {
            result="{\"error\":\"select an unlocked visible pixel layer\"}";return;
        }
        auto op=parse_operation(std::wstring(cmd.begin(),cmd.end()));
        if((op.kind!=Kind::stroke&&op.kind!=Kind::pencil)||op.points.empty()) return;
        // Bound synchronous UI work, including repeated sweeps across the same region.
        double work=0;
        auto from=op.points.front();
        for(auto p:op.points) {
            work+=(std::hypot(p.x-from.x,p.y-from.y)+op.brush)*op.brush;
            from=p;
        }
        if(work>64000000) {result="{\"error\":\"split long brush strokes\"}";return;}
        PixelPatch patch;
        patch.pixels=Patch(op.brush,recovering()?recovery_:nullptr);
        patch.layer=doc_.active;
        patch.content=doc_.current().content;
        std::optional<Document> before;
        if(!doc_.current().image) before=doc_;
        StrokeCoverage coverage;
        RECT area{};
        from=op.points.front();
        size_t index=0;
        try {
            for(auto to:op.points) {
                const auto dirtyRect=draw_segment(doc_,op,from,to,mask_.get(),before?nullptr:&patch.pixels,
                    {.coverage=feathered_brush(op)?&coverage:nullptr,.sampleIndex=index++});
                UnionRect(&area,&area,&dirtyRect);
                from=to;
            }
        } catch(...) {
            if(before) doc_=std::move(*before);
            else patch.swap(doc_);
            throw;
        }
        if(IsRectEmpty(&area)) {
            if(before) doc_=std::move(*before);
            result="{\"error\":\"empty stroke\"}";return;
        }
        lastPaint_.reset();
        brushOp_=std::move(op);
        painting_=std::move(patch);
        beforeStroke_=std::move(before);
        refresh_pixels(area,beforeStroke_?nullptr:&painting_->pixels);
        finish_stroke();
        lastPaint_.reset();
    } else return;
    result="{\"ok\":true,\"revision\":"+std::to_string(revision_)+"}";
}

void Window::pointer_up() {
    if(std::exchange(groupChoosing_,false)) {
        if(GetCapture()==view_) ReleaseCapture();
        uint64_t chosen=groupAdd_?objectGroup_:0;
        if(!IsRectEmpty(&groupBox_)) for(size_t i=0;i<doc_.layers.size();++i) {
            const auto& layer=doc_.layers[i];
            if(!layer.visible||!layer.vector||layer.locked) continue;
            const auto area=vector_selection_bounds(doc_,i);
            RECT overlap{};
            if(IntersectRect(&overlap,&area,&groupBox_)) chosen|=uint64_t{1}<<i;
        }
        select_group(chosen);
        return;
    }
    if(std::exchange(groupMoving_,false)) {
        if(GetCapture()==view_) ReleaseCapture();
        if(groupDelta_.x||groupDelta_.y) {
            group_command(L"move:"+std::to_wstring(groupDelta_.x)+L","+std::to_wstring(groupDelta_.y));
            groupPending_=busy_;
        } else {layout_options();redraw();}
        return;
    }
    if(transforming_.handle!=noHandle) {
        auto drag=std::exchange(transforming_,TransformDrag{});
        if(GetCapture()==view_) ReleaseCapture();
        commit_transform(std::move(drag));
        layout_options();
        return;
    }
    if (painting_) {
        if(strokeStabilizer_) {
            const auto endpoint=strokeStabilizer_->endpoint;
            strokeStabilizer_.reset();
            paint_stroke_point(endpoint);
        }
        clear_stroke_sources();
        if(brushTaper_&&taper_end(brushOp_,brushTaper_))
            repaint_brush(beforeStroke_?nullptr:&painting_->pixels);
        finish_stroke();
    }
    const bool finalize=choosing_, move=moving_, shape=drawingShape_;
    const bool pan=panning_;
    panning_ = choosing_ = moving_ = drawingShape_ = false;
    if (GetCapture() == view_) ReleaseCapture();
    if(pan) {
        if(editing_object()) layout_options();
        const auto field=cursor_status_bounds();
        InvalidateRect(handle,&field,FALSE);
        redraw();
        return;
    }
    if(shape) {
        if(drawing_.start.x!=drawing_.end.x || drawing_.start.y!=drawing_.end.y)
            commit_ink(std::move(drawing_));
        else redraw();
        return;
    }
    if(move) {move_by(moveDelta_);return;}
    if(finalize) {
        if(tool_==Mode::crop) {
            const auto canvas=doc_.bounds();
            IntersectRect(&cropArea_,&gesture_.area,&canvas);
            if(!crop_ratio()&&cropArea_.right-cropArea_.left==1&&cropArea_.bottom-cropArea_.top==1) cropArea_={};
            optionsHidden_=false;
            note_=L"영역을 끌어 지정 · Enter로 자르기 · Esc로 취소";
            update(false,false);
            redraw();
            return;
        }
        if(gesture_.shape==Shape::lasso && gesture_.points.size()<3) {redraw();return;}
        const auto& a=gesture_.area;
        if(gesture_.shape!=Shape::lasso && a.right-a.left==1 && a.bottom-a.top==1 && gesture_.combine==Combine::replace)
            gesture_.shape=Shape::clear;
        selection_change(std::move(gesture_));
    }
}

bool Window::can_edit_layer() {
    if(!doc_.current().locked) return true;
    note_=L"레이어 잠금을 해제한 뒤 편집하세요.";
    update();
    return false;
}

bool Window::can_edit_pixels() {
    if(!can_edit_layer()) return false;
    if(!doc_.current().vector) return true;
    note_=L"새 레이어를 선택하거나 벡터를 래스터화하세요.";
    update();
    return false;
}

void Window::recolor_last() {
    if(!lastPaint_||busy_||painting_||drawingShape_||entries_.empty()||!can_edit_pixels()||
       cursor_!=operations_.size()||lastPaint_->layer!=doc_.active||lastPaint_->mode!=tool_) return;
    auto& last=*lastPaint_;
    const Pixel color=colors_.color(last.slot);
    auto& entry=entries_.back();
    const auto capture=GetCapture();
    const bool dragging=capture&&(capture==colors_.window()||IsChild(colors_.window(),capture));
    const auto show_frame=[&] {
        // A continuous stream of mouse input can starve queued WM_PAINT messages.
        const auto now=GetTickCount64();
        if(now-lastColorFrame_>=10) {
            lastColorFrame_=now;
            UpdateWindow(view_);
        }
    };
    if(last.ink) {
        const auto end=last.twoColors?colors_.color(last.slot==ui::ColorSlot::primary?
            ui::ColorSlot::secondary:ui::ColorSlot::primary):last.ink->endColor;
        if(!entry.other) return;
        if(color==last.ink->color&&end==last.ink->endColor) {
            if(last.preview) {last.preview.reset();redraw();}
            return;
        }
        // Sample only the visible area during a drag. Commit the full image once
        // capture ends, keeping the preview visible until the worker completes.
        if(!last.preview) {
            last.preview=last.ink;
            canvas_.clear_transform();
        }
        last.preview->color=color;
        last.preview->endColor=end;
        if(dragging) {
            redraw();
            show_frame();
            return;
        }
        // Work from the original pixels so tolerance and alpha never compound.
        auto job=std::make_unique<Job>(Job::Type::draw);
        job->doc=*entry.other;
        job->selection=mask_;
        job->ink=*last.preview;
        job->bucketRegion=last.bucketRegion;
        job->recolor=true;
        job->twoColors=last.twoColors;
        start(std::move(job),L"색상 변경 중…");
        return;
    }
    if(!entry.pixels||brushOp_.points.empty()||brushOp_.color==color) return;
    brushOp_.color=color;
    repaint_brush(entry.other?nullptr:&entry.pixels->pixels);
    operations_.back()=with_layer(describe(brushOp_));
    const bool wasDirty=dirty();
    revision_=++serial_;
    mark_changed();
    update_thumbnail(doc_.active);
    if(!wasDirty) update();
    if(dragging) show_frame();
}

void Window::repaint_brush(Patch* patch) {
    auto& layer=doc_.current();
    RECT area=layer.content;
    if(patch) area=patch->swap(*layer.image,true);
    else {
        // A first stroke on a blank layer has no undo tiles.
        for(int y=area.top;y<area.bottom;++y)
            std::fill(layer.image->row(y)+area.left,layer.image->row(y)+area.right,0u);
    }
    StrokeCoverage coverage;
    POINT from=brushOp_.points.front();
    size_t sampleIndex=0;
    for(const auto to:brushOp_.points) {
        draw_segment(doc_,brushOp_,from,to,mask_.get(),patch,
            {.coverage=feathered_brush(brushOp_)?&coverage:nullptr,.sampleIndex=sampleIndex++});
        from=to;
    }
    refresh_pixels(area,patch);
}

void Window::commit_ink(Ink ink,bool editVector) {
    const bool isVector=ink.kind<=InkKind::text;
    if(!isVector && !can_edit_pixels()) return;
    if(editVector&&!can_edit_layer()) return;
    if(isVector && !editVector && doc_.layers.size()==layerLimit) {
        note_=L"레이어를 64개까지 만들 수 있습니다.";
        update();return;
    }
    auto job=std::make_unique<Job>(Job::Type::draw);
    job->doc=doc_;job->selection=mask_;job->ink=std::move(ink);
    job->twoColors=job->ink.kind==InkKind::pattern||(job->ink.kind==InkKind::gradient&&gradientUseOut_);
    if(isVector) job->vector=editVector?Job::Vector::edit:Job::Vector::create;
    if(job->ink.merged) job->image=image_;
    if(job->ink.kind==InkKind::gradient) pendingGradient_=job->ink;
    try {start(std::move(job),isVector?L"벡터 그리는 중…":L"픽셀 그리는 중…");}
    catch(...) {pendingGradient_.reset();redraw();throw;}
}

void Window::apply_palette(Ink& ink) const {
    if(ink.kind==InkKind::gradient) {
        ink.color=paint_color();
        ink.endColor=gradientUseOut_?opposite_paint_color():0;
        ink.gradientStops=gradientStops_;
        std::sort(ink.gradientStops.begin(),ink.gradientStops.end(),
            [](const GradientStop& a,const GradientStop& b){return a.percent<b.percent;});
        return;
    }
    if(ink.kind==InkKind::text) {
        ink.color=inside();
        ink.textStyle.outlineColor=outside();
        return;
    }
    const bool filled=filled_shape(ink.kind);
    ink.color=ink.kind==InkKind::highlighter?highlight_color(inside()):
        filled||ink.kind>=InkKind::text?inside():outside();
    ink.endColor=filled?outside():0;
    ink.outlineColorSet=filled;
}

void Window::palette_menu(ui::ColorSlot slot,HWND anchor) {
    const auto popup=CreatePopupMenu();
    if(!popup) return;
    constexpr const wchar_t* labels[]{L"일반",L"채우기",L"그라데이션",L"패턴"};
    constexpr Mode modes[]{Mode::brush,Mode::bucket,Mode::gradient,Mode::pattern};
    auto& selected=paletteModes_[unsigned(slot)];
    const bool canPaint=image_&&!foreground_busy()&&!editing_options();
    for(unsigned i=0;i<std::size(labels);++i) {
        const UINT flags=MF_STRING|(i==selected?MF_CHECKED:0)|(i&&!canPaint?MF_GRAYED:0);
        AppendMenuW(popup,flags,i+1,labels[i]);
    }
    RECT area{};
    GetWindowRect(anchor,&area);
    using I=ui::ToolIcon;
    const auto result=ui::track_popup_menu(pane(colorsPane).ui(),popup,TPM_NONOTIFY|TPM_LEFTALIGN,
        area.left,area.bottom,handle,{{1,I::brush},{2,I::fillBucket},{3,I::gradient},{4,I::grid}},anchor);
    DestroyMenu(popup);
    if(!result||!canPaint) return;
    selected=result-1;
    paintSlot_=slot;
    tool_=modes[selected];
    if(tool_==Mode::gradient) gradientUseOut_=true;
    note_=tool_==Mode::pattern?L"클릭해 패턴 채우기 · Ctrl로 종류와 크기 선택":
        tool_==Mode::gradient?L"드래그해 두 색 사이 그라데이션 적용":
        tool_==Mode::bucket?L"클릭해 비슷한 색 영역 채우기":L"선택한 색으로 브러시 그리기";
    SetFocus(view_);
    update();
    redraw();
}

bool Window::dispatch_object_keys(const MSG& message) const {
    if(textComposing_||message.message!=WM_KEYDOWN) return false;
    if(message.wParam==VK_ESCAPE && ui::is_pane_divider(message.hwnd)) return false;
    if(!editing_object()&&!options_) {
        if(message.wParam!=VK_ESCAPE||!IsChild(optionsPane_,message.hwnd)) return false;
        SendMessageW(handle,WM_COMMAND,ID_OBJECT_CANCEL,0);
        return true;
    }
    const bool enter=message.wParam==VK_RETURN&&(GetKeyState(VK_CONTROL)&0x8000);
    if(!enter&&message.wParam!=VK_ESCAPE) return false;
    SendMessageW(handle,WM_COMMAND,enter?ID_OBJECT_APPLY:ID_OBJECT_CANCEL,0);
    return true;
}

bool Window::text_target(HWND target) const {
    if(colors_.is_text_field(target)||target==textInput_) return true;
    if(!IsChild(optionsPane_,target)) return false;
    wchar_t name[8]{};
    GetClassNameW(target,name,int(std::size(name)));
    return std::wstring_view(name)==L"Edit";
}

LRESULT CALLBACK Window::text_input_proc(HWND window,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR ref) {
    auto& self=*reinterpret_cast<Window*>(ref);
    if(msg==WM_NCDESTROY) {
        RemoveWindowSubclass(window,text_input_proc,id);
        return DefSubclassProc(window,msg,wp,lp);
    }
    if(msg==WM_IME_STARTCOMPOSITION) self.textComposing_=true;
    const auto result=DefSubclassProc(window,msg,wp,lp);
    if(msg==WM_IME_STARTCOMPOSITION) {
        if(const auto input=ImmGetContext(window)) {
            COMPOSITIONFORM form{CFS_POINT};
            ImmSetCompositionWindow(input,&form);
            ImmReleaseContext(window,input);
        }
    }
    if(msg==WM_IME_ENDCOMPOSITION||msg==WM_KILLFOCUS) self.textComposing_=false;
    if(msg==WM_KEYDOWN && (GetKeyState(VK_SHIFT)&0x8000)) {
        if(wp==VK_LEFT||wp==VK_UP||wp==VK_HOME||wp==VK_PRIOR) self.textCaretAtStart_=true;
        else if(wp==VK_RIGHT||wp==VK_DOWN||wp==VK_END||wp==VK_NEXT) self.textCaretAtStart_=false;
    }
    if(msg==WM_KEYDOWN||msg==EM_SETSEL||msg==WM_CHAR||msg==WM_SETFOCUS||msg==WM_KILLFOCUS||
       msg==WM_IME_STARTCOMPOSITION||msg==WM_IME_ENDCOMPOSITION) self.redraw();
    return result;
}

LRESULT CALLBACK Window::numeric_button_proc(HWND window,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR ref) {
    auto& self=*reinterpret_cast<Window*>(ref);
    if(msg==WM_NCDESTROY) RemoveWindowSubclass(window,numeric_button_proc,id);
    if(msg!=WM_MOUSEWHEEL||self.foreground_busy()||self.editing_options()||!IsWindowEnabled(window))
        return DefSubclassProc(window,msg,wp,lp);
    if(self.wheelOption_!=window) {
        self.wheelOption_=window;
        self.wheelOptionDelta_=0;
    }
    self.wheelOptionDelta_+=GET_WHEEL_DELTA_WPARAM(wp);
    const int delta=self.wheelOptionDelta_/WHEEL_DELTA;
    self.wheelOptionDelta_%=WHEEL_DELTA;
    if(delta) {
        switch(GetDlgCtrlID(window)) {
        case brushSize:self.diameter_=std::clamp(self.diameter_+delta,1,maxBrushSize);break;
        case textSizeMenu:self.textSize_=std::clamp(self.textSize_+delta,1,256);break;
        case pickerMenu:
            if(self.tool_==Mode::wand) self.tolerance_=std::clamp(self.tolerance_+delta,0,100);
            else if(self.tool_==Mode::bucket) self.bucketTolerance_=std::clamp(self.bucketTolerance_+delta,0,100);
            else {
                self.sampleRadius_=std::clamp(self.sampleRadius_+delta,0,2);
                self.clear_sample_notice();
            }
            break;
        }
        self.update();
    }
    return 0;
}

D2D1::Matrix3x2F Window::text_projection() const {
    const auto r=image_rect();
    const auto toView=D2D1::Matrix3x2F(float(r.right-r.left)/doc_.width,0,
        0,float(r.bottom-r.top)/doc_.height,float(r.left),float(r.top));
    return D2D1::Matrix3x2F::Translation(float(caretInk_.start.x),float(caretInk_.start.y))*
        matrix(caretInk_.matrix)*toView;
}

void Window::update_text_cursor(Overlay& overlay,TextCursor& cursor) {
    if(!caretText_.layout||GetFocus()!=textInput_) return;
    DWORD first{},last{};
    SendMessageW(textInput_,EM_GETSEL,reinterpret_cast<WPARAM>(&first),reinterpret_cast<LPARAM>(&last));
    const UINT32 length=UINT32(caretInk_.text.size());
    first=std::min<DWORD>(first,length);
    last=std::min<DWORD>(last,length);
    DWRITE_HIT_TEST_METRICS hit{};
    float x{},y{};
    if(FAILED(caretText_.layout->HitTestTextPosition(textCaretAtStart_?first:last,FALSE,&x,&y,&hit))) return;
    const auto projection=text_projection();
    cursor.projection=projection;
    cursor.top=projection.TransformPoint(D2D1::Point2F(x,y));
    cursor.bottom=projection.TransformPoint(D2D1::Point2F(x,y+hit.height));
    POINT caret{LONG(std::lround(cursor.bottom.x)),LONG(std::lround(cursor.bottom.y))};
    MapWindowPoints(view_,handle,&caret,1);
    if(caret.x!=inputPosition_.x||caret.y!=inputPosition_.y) {
        inputPosition_=caret;
        SetWindowPos(textInput_,nullptr,caret.x,caret.y,1,1,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW);
    }
    if(textComposing_) return;
    textSelection_.clear();
    if(last>first) {
        UINT32 boxes{};
        caretText_.layout->HitTestTextRange(first,last-first,0,0,nullptr,0,&boxes);
        textSelection_.resize(boxes);
        if(boxes&&FAILED(caretText_.layout->HitTestTextRange(first,last-first,0,0,textSelection_.data(),boxes,&boxes)))
            textSelection_.clear();
    }
    cursor.selection=textSelection_;
    overlay.textCursor=&cursor;
}

void Window::select_canvas_text(LPARAM position,bool start) {
    refresh_object_preview();
    if(!caretText_.layout) return;
    auto inverse=text_projection();
    if(!inverse.Invert()) return;
    const auto point=inverse.TransformPoint(D2D1::Point2F(float(GET_X_LPARAM(position)),float(GET_Y_LPARAM(position))));
    BOOL trailing{},inside{};
    DWRITE_HIT_TEST_METRICS hit{};
    if(FAILED(caretText_.layout->HitTestPoint(point.x,point.y,&trailing,&inside,&hit))) return;
    const auto index=std::min(DWORD(caretInk_.text.size()),DWORD(hit.textPosition+(trailing?hit.length:0)));
    if(start) {
        SetFocus(textInput_);
        textAnchor_=index;
        textSelecting_=true;
        SetCapture(view_);
    }
    textCaretAtStart_=index<textAnchor_;
    SendMessageW(textInput_,EM_SETSEL,textAnchor_,index);
    redraw();
}

void Window::create_object_controls() {
    if(textInput_) return;
    const auto make=[&](int id,const wchar_t* type,const wchar_t* title,DWORD style,HWND parent=nullptr) {
        const auto control=CreateWindowExW(0,type,title,WS_CHILD|WS_CLIPSIBLINGS|style,
            0,0,1,1,parent?parent:handle,reinterpret_cast<HMENU>(UINT_PTR(id)),nullptr,nullptr);
        if(!control) throw std::runtime_error("Create object toolbar option");
        return control;
    };
    textInput_=make(ID_TEXT_CONTENT,L"EDIT",L"",ES_MULTILINE|ES_WANTRETURN|ES_AUTOVSCROLL|ES_AUTOHSCROLL);
    SendMessageW(textInput_,EM_SETLIMITTEXT,4096,0);
    const auto empty=CreateRectRgn(0,0,0,0);
    if(empty&&!SetWindowRgn(textInput_,empty,FALSE)) DeleteObject(empty);
    SetWindowSubclass(textInput_,text_input_proc,1,reinterpret_cast<DWORD_PTR>(this));
    const auto number=[&](int id,const wchar_t* label,const wchar_t* tip,const wchar_t* unit,int min,int max) {
        const auto control=make(id,L"EDIT",L"",WS_TABSTOP|ES_RIGHT|ES_AUTOHSCROLL|(min>=0?ES_NUMBER:0),optionsPane_);
        SendMessageW(control,EM_SETLIMITTEXT,min<0?6:max>=1000?4:max>=100?3:2,0);
        ui::style_toolbar_number(control,appearance_,label,unit,min,max);
        ui::add_tooltip(control,tip);
    };
    number(ID_TEXT_SIZE,L"크기",L"텍스트 크기",L"px",1,256);
    number(ID_TEXT_OUTLINE,L"외곽",L"텍스트 외곽선 두께",L"px",0,32);
    number(ID_TEXT_LINE_SPACING,L"줄 간격",L"기본 줄 간격에 대한 비율",L"%",50,300);
    number(ID_TEXT_TRACKING,L"자간",L"글자 사이 추가 간격",L"px",-64,128);
    number(ID_TEXT_STRENGTH,L"강도",L"효과 강도",L"%",0,200);
    number(ID_TEXT_OPACITY,L"불투명",L"효과 불투명도",L"%",0,100);
    number(ID_TEXT_X,L"X",L"텍스트 위치 X",L"px",-maxSide,maxSide*2);
    number(ID_TEXT_Y,L"Y",L"텍스트 위치 Y",L"px",-maxSide,maxSide*2);
    number(ID_VECTOR_SIZE,L"두께",L"도형 외곽선 두께",L"px",1,256);
    number(ID_VECTOR_CORNER,L"반경",L"모서리 반경",L"px",0,maxCornerRadius);
    number(ID_CLONE_STRENGTH,L"강도",L"복제 강도",L"%",0,100);
    SetDlgItemInt(optionsPane_,ID_CLONE_STRENGTH,100,FALSE);
    number(ID_CLONE_HARDNESS,L"경도",L"복제 가장자리 경도",L"%",0,100);
    SetDlgItemInt(optionsPane_,ID_CLONE_HARDNESS,100,FALSE);
    number(ID_BRUSH_OPACITY,L"불투명도",L"브러시 불투명도 또는 지우개가 제거하는 양",L"%",0,100);
    SetDlgItemInt(optionsPane_,ID_BRUSH_OPACITY,100,FALSE);
    number(ID_BRUSH_HARDNESS,L"경도",L"낮을수록 브러시와 지우개 가장자리가 부드럽습니다",L"%",0,100);
    SetDlgItemInt(optionsPane_,ID_BRUSH_HARDNESS,100,FALSE);
    number(ID_BRUSH_SIZE,L"크기",L"브러시 크기 (1–1024 px) · 입력 또는 마우스 휠",L"px",1,maxBrushSize);
    number(ID_BRUSH_DYNAMICS,L"속도 감도",L"빠르게 그릴 때 붓이 가늘어지는 정도 · 0%에서 끔 · 외곽선 부드럽게 적용",L"%",0,100);
    SetDlgItemInt(optionsPane_,ID_BRUSH_DYNAMICS,0,FALSE);
    number(ID_BRUSH_START_WIDTH,L"시작 굵기",L"처음 닿는 붓의 굵기 · 0%는 1px, 100%는 원래 굵기 · 이동하면서 자연스럽게 굵어집니다",L"%",0,100);
    SetDlgItemInt(optionsPane_,ID_BRUSH_START_WIDTH,100,FALSE);
    number(ID_BRUSH_TAPER,L"끝 가늘게",L"손을 떼면 획 끝을 가늘게 마무리합니다. 값이 클수록 긴 구간에 적용됩니다. 0%에서 끔",L"%",0,100);
    number(ID_BRUSH_PICKUP,L"혼색",L"붓이 아래 색을 묻혀 섞는 정도",L"%",0,100);
    number(ID_BRUSH_GRAIN,L"붓결",L"붓의 진행 방향을 따라 남는 결의 강도",L"%",0,100);
    for(int id:{ID_BRUSH_TAPER,ID_BRUSH_PICKUP,ID_BRUSH_GRAIN}) SetDlgItemInt(optionsPane_,id,0,FALSE);
    SetDlgItemInt(optionsPane_,ID_BRUSH_SIZE,diameter_,FALSE);
    number(ID_BRUSH_STABILIZE,L"손떨림 보정",L"브러시 경로 보정 · 0%에서 끔",L"%",0,100);
    SetDlgItemInt(optionsPane_,ID_BRUSH_STABILIZE,0,FALSE);
    number(ID_GRADIENT_POSITION,L"위치",L"그라데이션 색상의 위치",L"%",1,99);
    number(ID_VECTOR_X1,L"X1",L"도형 시작 X",L"px",-maxSide,maxSide*2);
    number(ID_VECTOR_Y1,L"Y1",L"도형 시작 Y",L"px",-maxSide,maxSide*2);
    number(ID_VECTOR_X2,L"X2",L"도형 끝 X",L"px",-maxSide,maxSide*2);
    number(ID_VECTOR_Y2,L"Y2",L"도형 끝 Y",L"px",-maxSide,maxSide*2);
    const auto btn=[&](int id,const wchar_t* title,const wchar_t* tip,ui::ToolIcon icon,ui::ToolLabel form) {
        const auto control=make(id,L"BUTTON",title,WS_TABSTOP|(form==ui::ToolLabel::toggle?BS_AUTOCHECKBOX:BS_PUSHBUTTON),optionsPane_);
        (void)ui::style_tool_button(control,appearance_,icon,form,form!=ui::ToolLabel::iconOnly);
        ui::add_tooltip(control,tip);
        return control;
    };
    using I=ui::ToolIcon;
    using F=ui::ToolLabel;
    btn(ID_TEXT_WEIGHT,L"보통",L"글자 굵기",I::textTool,F::menu);
    btn(ID_TEXT_ALIGN,textAlignLabels[0],L"문단 정렬",I::textTool,F::menu);
    btn(ID_GRADIENT_STOPS,L"색상점",L"그라데이션 중간 색상점 추가·선택·삭제",I::gradient,F::menu);
    btn(ID_GRADIENT_COLOR,L"안 색 적용",L"색상 선택기의 안 색으로 현재 색상점 변경",I::palette,F::colorMenu);
    btn(ID_OBJECT_GROUP,L"정렬 및 복제",L"선택한 객체 정렬·균등 배치·복제",I::objectPointer,F::menu);
    btn(ID_TEXT_FAMILY,defaultTextFamily,L"글꼴",I::textTool,F::menu);
    btn(ID_TEXT_EFFECT,L"효과 없음",L"객체 효과",I::filter,F::menu);
    btn(ID_EFFECT_COLOR,L"효과 색",L"효과 색상",I::palette,F::colorMenu);
    btn(ID_VECTOR_DASH,L"실선",L"외곽선 패턴",I::strokeWidth,F::menu);
    btn(ID_VECTOR_HEAD_START,L"시작 · 없음",L"시작점 화살촉",I::annotationArrow,F::menu);
    btn(ID_VECTOR_HEAD_END,L"끝 · 없음",L"끝점 화살촉",I::annotationArrow,F::menu);
    btn(ID_TEXT_ITALIC,L"기울임",L"텍스트 기울임",I::textTool,F::toggle);
    btn(ID_TEXT_AA,L"부드럽게",L"텍스트 안티앨리어싱",I::textTool,F::toggle);
    btn(ID_VECTOR_MODE,L"사각형",L"도형 종류",I::shapeTool,F::menu);
    btn(ID_VECTOR_AA,L"부드럽게",L"도형 안티앨리어싱",I::shapeTool,F::toggle);
    btn(ID_VECTOR_OUTLINE,L"외곽선",L"밖 색으로 외곽선 그리기",I::shapeTool,F::toggle);
    btn(ID_CLONE_HEAL,L"잡티 보정",L"Ctrl+클릭으로 원본을 지정하고 주변 색에 맞춰 질감을 복사합니다",I::filter,F::toggle);
    btn(ID_KEEP_ALPHA,L"알파 유지",L"브러시와 연필로 기존 픽셀의 색만 바꾸고 투명도는 유지합니다",I::lock,F::toggle);
    btn(ID_CROP_RATIO,L"자유 비율",L"자르기 가로·세로 비율",I::crop,F::menu);
    btn(ID_OBJECT_APPLY,L"적용",L"적용 (Ctrl+Enter)",I::apply,F::iconOnly);
    btn(ID_OBJECT_CANCEL,L"취소",L"취소 (Esc)",I::close,F::iconOnly);
    btn(ID_FLOAT_EDIT,L"내용 편집",L"텍스트 내용 편집 (F2)",I::edit,F::iconOnly);
    btn(ID_FLOAT_DUPLICATE,L"복제",L"객체 복제",I::files,F::iconOnly);
    btn(ID_FLOAT_DELETE,L"삭제",L"객체 삭제 (Delete)",I::remove,F::iconOnly);
}

void Window::create_option_controls() {
    create_object_controls();
    if(GetDlgItem(optionsPane_,ID_WIDTH)) return;
    const auto control=[&](int id,const wchar_t* type,const wchar_t* title,DWORD style) {
        const auto hwnd=CreateWindowExW(0,type,title,WS_CHILD|WS_CLIPSIBLINGS|WS_TABSTOP|style,
            0,0,1,1,optionsPane_,reinterpret_cast<HMENU>(UINT_PTR(id)),nullptr,nullptr);
        if(!hwnd) throw std::runtime_error("Create editor option");
        return hwnd;
    };
    const auto number=[&](int id,const wchar_t* title,const wchar_t* unit,int low,int high,const wchar_t* decimalHint=nullptr) {
        const auto hwnd=control(id,L"EDIT",L"",ES_RIGHT|ES_AUTOHSCROLL|(low>=0&&!decimalHint?ES_NUMBER:0));
        if(decimalHint) SendMessageW(hwnd,EM_SETLIMITTEXT,6,0);
        ui::style_toolbar_number(hwnd,appearance_,title,unit,low,high,decimalHint!=nullptr);
        optionLabels_.emplace_back(id,title);
        ui::add_tooltip(hwnd,decimalHint?decimalHint:title);
    };
    const auto button=[&](int id,const wchar_t* title,ui::ToolIcon icon,ui::ToolLabel form,const wchar_t* tip=nullptr) {
        const auto hwnd=control(id,L"BUTTON",title,form==ui::ToolLabel::toggle?BS_CHECKBOX:BS_PUSHBUTTON);
        (void)ui::style_tool_button(hwnd,appearance_,icon,form,true);
        ui::add_tooltip(hwnd,tip?tip:title);
    };
    using I=ui::ToolIcon;
    using F=ui::ToolLabel;
    number(ID_WIDTH,L"너비",L"px",1,maxSide);
    number(ID_HEIGHT,L"높이",L"px",1,maxSide);
    button(ID_SIZE_PRESET,L"크기 프리셋",I::tiles,F::menu);
    button(ID_SIZE_RATIO,L"비율 유지",I::dimensionWidth,F::toggle);
    button(ID_SIZE_QUALITY,L"고품질 보간",I::filter,F::toggle);
    button(ID_CANVAS_ANCHOR,L"캔버스 기준점",I::objectPointer,F::menu);
    number(ID_ADJUST_VALUE,L"밝기",L"%",-100,100);
    number(ID_ADJUST_VALUE+1,L"대비",L"%",-100,100);
    number(ID_ADJUST_VALUE+2,L"색조",L"°",-180,180);
    number(ID_ADJUST_VALUE+3,L"채도",L"%",-100,100);
    number(ID_ADJUST_VALUE+4,L"검정점",nullptr,0,254);
    number(ID_ADJUST_VALUE+5,L"흰색점",nullptr,1,255);
    button(ID_ADJUST_ORIGINAL,L"원본",I::preview,F::toggle);
    button(ID_TONE_CHANNEL,L"RGB",I::histogram,F::menu,L"보정할 색상 채널");
    number(ID_TONE_LOW,L"어두운 톤",nullptr,0,255);
    number(ID_TONE_MID,L"중간 톤",nullptr,0,500);
    number(ID_TONE_HIGH,L"밝은 톤",nullptr,0,255);
    control(ID_TONE_GRAPH,L"STATIC",L"색상 분포와 입력·출력 곡선",SS_OWNERDRAW);
    number(ID_FILTER_RADIUS,L"반경",L"px",1,filterRadiusLimit);
    number(ID_MASK_FEATHER_RADIUS,L"반경",L"px",0,filterRadiusLimit);
    number(ID_MASK_DENSITY,L"농도",L"%",0,100);
    button(ID_MASK_ENABLED,L"마스크 켜기",I::visible,F::toggle);
    button(ID_MASK_INVERSE,L"반전",I::maskInvert,F::toggle);
    number(ID_POSTERIZE_LEVELS,L"채널당",L"단계",2,256);
    number(ID_THRESHOLD_MIN,L"최소",L"",0,255);
    number(ID_THRESHOLD_MAX,L"최대",L"",0,255);
    number(ID_PIXELATE_BLOCK,L"블록",L"px",2,pixelateBlockLimit);
    number(ID_SEPIA_STRENGTH,L"강도",L"%",0,100);
    button(ID_COLOR_ALPHA_SOURCE,L"#FFFFFF",I::palette,F::colorSegment,L"색상 선택기의 안 색 사용");
    number(ID_COLOR_ALPHA_STRENGTH,L"강도",L"%",0,100);
    number(ID_WB_TEMPERATURE,L"색온도",L"%",-100,100);
    number(ID_WB_TINT,L"색조",L"%",-100,100);
    number(ID_SHADOWS,L"섀도",L"%",-100,100);
    number(ID_HIGHLIGHTS,L"하이라이트",L"%",-100,100);
    number(ID_VIGNETTE_RADIUS,L"반경",L"%",0,vignetteRadiusLimit);
    number(ID_VIGNETTE_STRENGTH,L"강도",L"%",0,100);
    number(ID_VIGNETTE_CENTER_X,L"중심 X",L"%",0,100);
    number(ID_VIGNETTE_CENTER_Y,L"중심 Y",L"%",0,100);
    number(ID_FILTER_STRENGTH,L"강도",L"%",1,200);
    number(ID_EXPOSURE,L"노출",L"EV",-exposureLimitTenths,exposureLimitTenths,L"노출 · 휠 0.1 EV · Shift+휠 1 EV");
    number(ID_ROTATE_ANGLE,L"각도",L"°",-1800,1800,L"회전 각도 · 휠 0.1° · Shift+휠 1°");
    button(ID_ROTATE_EXPAND,L"캔버스 확장",I::dimensionWidth,F::toggle);
    number(ID_SELECTION_RADIUS,L"거리",L"px",1,selectionRadiusLimit);
    number(ID_SELECTION_BORDER_WIDTH,L"폭",L"px",1,selectionRadiusLimit);
    number(ID_SELECTION_ROUND_RADIUS,L"반경",L"px",1,selectionRadiusLimit);
    number(ID_ALPHA_THRESHOLD,L"최소 알파",L"/255",1,255);
    number(ID_LUMA_MIN,L"최소",L"/255",0,255);
    number(ID_LUMA_MAX,L"최대",L"/255",0,255);
    button(ID_LUMA_MERGED,L"합성 기준",I::picture,F::toggle);
    button(ID_ALPHA_COMBINE,combineLabels[0],I::selectionOptions,F::menu);
    const auto name=control(ID_LAYER_NAME,L"EDIT",L"",ES_AUTOHSCROLL);
    SendMessageW(name,EM_SETLIMITTEXT,layerNameLimit,0);
    ui::style_toolbar_edit(name,appearance_,L"이름");
    ui::add_tooltip(name,L"레이어 이름");
    number(ID_LAYER_OPACITY,L"불투명도",L"%",0,100);
    button(ID_LAYER_BLEND,L"혼합 모드",I::selectionOptions,F::menu);
    button(ID_LAYER_VISIBLE,L"표시",I::visible,F::toggle);
    button(ID_WAND_PRESET,L"프리셋",I::wand,F::menu);
    number(ID_WAND_TOLERANCE,L"허용 오차",L"%",0,100);
    button(ID_WAND_MERGED,L"합성 기준",I::picture,F::toggle);
    button(ID_WAND_GLOBAL,L"전체 일치",I::wand,F::toggle);
    button(ID_BATCH_INPUT,L"원본 폴더",I::folder,F::besideIcon);
    button(ID_BATCH_OUTPUT,L"출력 폴더",I::folder,F::besideIcon);
    button(ID_BATCH_PREVIOUS,L"이전 미리보기",I::previous,F::iconOnly);
    button(ID_BATCH_NEXT,L"다음 미리보기",I::next,F::iconOnly);
    button(ID_BATCH_FORMAT,L"PNG",I::exportFile,F::menu,L"일괄 출력 형식");
    number(ID_BATCH_JPEG_QUALITY,L"JPEG 화질",L"%",0,100);
}

void Window::begin_options(OptionMode mode) {
    if(mode!=OptionMode::layer) release_composite();
    create_option_controls();
    options_.emplace(OptionSession{mode});
    optionsHidden_=false;
    const auto rows=option_rows(mode);
    for(const auto row:{rows.first,rows.second})
        for(const auto field:row) appearance_.set_font(GetDlgItem(optionsPane_,field.id));
    settingObjectFields_=true;
    const auto value=[&](int id,int v){SetDlgItemInt(optionsPane_,id,UINT(v),TRUE);};
    const auto check=[&](int id,bool v){CheckDlgButton(optionsPane_,id,v?BST_CHECKED:BST_UNCHECKED);};
    switch(mode) {
    case OptionMode::resize:case OptionMode::canvas: {
        value(ID_WIDTH,image_->width);
        value(ID_HEIGHT,image_->height);
        check(ID_SIZE_RATIO,true);
        check(ID_SIZE_QUALITY,true);
        SetDlgItemTextW(optionsPane_,ID_CANVAS_ANCHOR,anchorLabels[unsigned(options_->anchor)]);
        break;
    }
    case OptionMode::adjust:
        for(int i=0;i<6;++i) value(ID_ADJUST_VALUE+i,i==5?255:0);
        break;
    case OptionMode::posterize:
        value(ID_POSTERIZE_LEVELS,Operation{}.levels);
        break;
    case OptionMode::threshold:
        value(ID_THRESHOLD_MIN,Operation{}.thresholdMin);
        value(ID_THRESHOLD_MAX,Operation{}.thresholdMax);
        break;
    case OptionMode::pixelate:
        value(ID_PIXELATE_BLOCK,Operation{}.blockSize);
        break;
    case OptionMode::sepia:
        value(ID_SEPIA_STRENGTH,Operation{}.strength);
        break;
    case OptionMode::colorToAlpha:
        set_alpha_source(0xffffffffu);
        value(ID_COLOR_ALPHA_STRENGTH,Operation{}.strength);
        break;
    case OptionMode::whiteBalance:
        value(ID_WB_TEMPERATURE,0);
        value(ID_WB_TINT,0);
        break;
    case OptionMode::exposure:
        SetDlgItemTextW(optionsPane_,ID_EXPOSURE,L"0.0");
        break;
    case OptionMode::autoLevel:break;
    case OptionMode::levels:case OptionMode::curves: {
        const bool levels=mode==OptionMode::levels;
        value(ID_TONE_LOW,levels?0:64);
        value(ID_TONE_MID,levels?100:128);
        value(ID_TONE_HIGH,levels?255:192);
        SetDlgItemTextW(optionsPane_,ID_TONE_CHANNEL,toneChannelLabels[0]);
        const auto& layer=doc_.current();
        RECT area=layer.content;
        if(mask_) IntersectRect(&area,&area,&mask_->bounds);
        if(layer.image&&!IsRectEmpty(&area)) {
            const auto areaSize=double(area.right-area.left)*(area.bottom-area.top);
            const int step=std::max(1,int(std::ceil(std::sqrt(areaSize/32768.))));
            for(int y=area.top;y<area.bottom;y+=step) for(int x=area.left;x<area.right;x+=step) {
                if(mask_&&!mask_->contains(x,y)) continue;
                const auto p=layer.image->row(y)[x],a=p>>24;
                options_->histogram[0][pixel_brightness(p)]+=a;
                options_->histogram[1][(p>>16)&255]+=a;
                options_->histogram[2][(p>>8)&255]+=a;
                options_->histogram[3][p&255]+=a;
            }
        }
        InvalidateRect(GetDlgItem(optionsPane_,ID_TONE_GRAPH),nullptr,FALSE);
        break;
    }
    case OptionMode::shadowsHighlights:
        value(ID_SHADOWS,0);
        value(ID_HIGHLIGHTS,0);
        break;
    case OptionMode::vignette:
        value(ID_VIGNETTE_RADIUS,55);
        value(ID_VIGNETTE_STRENGTH,50);
        value(ID_VIGNETTE_CENTER_X,Operation{}.centerX);
        value(ID_VIGNETTE_CENTER_Y,Operation{}.centerY);
        break;
    case OptionMode::rotate:
        SetDlgItemTextW(optionsPane_,ID_ROTATE_ANGLE,L"0.0");
        check(ID_ROTATE_EXPAND,false);
        check(ID_SIZE_QUALITY,false);
        break;
    case OptionMode::blur:case OptionMode::sharpen:
        value(ID_FILTER_RADIUS,mode==OptionMode::blur?5:2);
        value(ID_FILTER_STRENGTH,100);
        break;
    case OptionMode::selectionMask:
        value(ID_MASK_FEATHER_RADIUS,0);
        check(ID_MASK_INVERSE,false);
        break;
    case OptionMode::maskFeather:
        value(ID_MASK_FEATHER_RADIUS,4);
        break;
    case OptionMode::maskProperties:
        value(ID_MASK_DENSITY,doc_.current().maskDensity);
        check(ID_MASK_ENABLED,doc_.current().maskEnabled);
        break;
    case OptionMode::grow:case OptionMode::shrink:
        value(ID_SELECTION_RADIUS,4);
        break;
    case OptionMode::selectionBorder:
        value(ID_SELECTION_BORDER_WIDTH,8);
        break;
    case OptionMode::roundCorners:
        value(ID_SELECTION_ROUND_RADIUS,12);
        break;
    case OptionMode::alpha:
        value(ID_ALPHA_THRESHOLD,1);
        SetDlgItemTextW(optionsPane_,ID_ALPHA_COMBINE,combineLabels[0]);
        break;
    case OptionMode::luma:
        value(ID_LUMA_MIN,128);
        value(ID_LUMA_MAX,255);
        check(ID_LUMA_MERGED,true);
        SetDlgItemTextW(optionsPane_,ID_ALPHA_COMBINE,combineLabels[0]);
        break;
    case OptionMode::layer: {
        const auto& layer=doc_.current();
        SetDlgItemTextW(optionsPane_,ID_LAYER_NAME,layer.name.c_str());
        value(ID_LAYER_OPACITY,layer.opacity);
        options_->blend=layer.blend;
        SetDlgItemTextW(optionsPane_,ID_LAYER_BLEND,blendLabels[unsigned(layer.blend)]);
        check(ID_LAYER_VISIBLE,layer.visible);
        break;
    }
    case OptionMode::tolerance:
        value(ID_WAND_TOLERANCE,tool_==Mode::bucket?bucketTolerance_:tolerance_);
        check(ID_WAND_MERGED,tool_==Mode::bucket?bucketMerged_:sampleMerged_);
        check(ID_WAND_GLOBAL,tool_==Mode::bucket?bucketGlobal_:globalWand_);
        break;
    case OptionMode::batch:
        SetDlgItemTextW(optionsPane_,ID_BATCH_INPUT,L"원본 폴더");
        SetDlgItemTextW(optionsPane_,ID_BATCH_OUTPUT,L"출력 폴더");
        SetDlgItemTextW(optionsPane_,ID_BATCH_FORMAT,batchFormatLabels[0]);
        value(ID_BATCH_JPEG_QUALITY,defaultJpegQuality);
        for(size_t i=0;i<cursor_;++i) {
            std::wistringstream lines(operations_[i]);
            std::wstring line;
            while(std::getline(lines,line)) {
                if(line.ends_with(L'\r')) line.pop_back();
                if(!line.empty()) options_->commands.push_back(std::move(line));
            }
        }
        break;
    }
    if(compare_option(mode)) check(ID_ADJUST_ORIGINAL,false);
    settingObjectFields_=false;
    note_=mode==OptionMode::colorToAlpha?colorToAlphaHint:
        mode==OptionMode::vignette?vignetteHint:optionTitles[unsigned(mode)];
    if(mode==OptionMode::tolerance) note_+=L" · 캔버스를 클릭해 미리보기";
    else if(mode==OptionMode::batch) note_+=L" · 원본 폴더와 출력 폴더를 선택하세요.";
    else note_+=L" · Ctrl+Enter 적용 · Esc 취소";
    update();
    if(!rows.first.empty()) {
        const auto first=GetDlgItem(optionsPane_,rows.first.front().id);
        if(first&&IsWindowEnabled(first)) {
            SetFocus(first);
            if(text_target(first)) SendMessageW(first,EM_SETSEL,0,-1);
        }
    }
    queue_option_preview();
}

std::unique_ptr<Job> Window::option_job(bool preview,OptionIssue* issue) const {
    const auto mode=options_->mode;
    const auto check=[&](int id){return IsDlgButtonChecked(optionsPane_,id)==BST_CHECKED;};
    const auto number=[&](int id,int low,int high,int& dest) {
        return option_integer(optionsPane_,id,low,high,dest,issue);
    };
    const auto tenths=[&](int id,int limit,int& dest) {
        wchar_t text[16]{};
        const int n=GetDlgItemTextW(optionsPane_,id,text,int(std::size(text)));
        if(n<int(std::size(text))-1&&ui::parse_decimal_tenths(text,dest)&&dest>=-limit&&dest<=limit) return true;
        if(issue) {
            const auto bound=std::to_wstring(limit/10);
            *issue={id,L"-"+bound+L"~"+bound+L" 범위에서 소수 첫째 자리까지 입력하세요."};
        }
        return false;
    };
    using Type=Job::Type;
    const Type type=selection_option(mode)?Type::selection:mask_option(mode)?Type::mask:
        mode==OptionMode::layer?Type::layer:
        mode==OptionMode::batch?Type::batch:mode==OptionMode::tolerance?
        (tool_==Mode::bucket?Type::draw:Type::selection):Type::transform;
    auto job=std::make_unique<Job>(type);
    job->doc=doc_;
    job->selection=mask_;
    job->image=image_;
    if(mode==OptionMode::resize||mode==OptionMode::canvas) {
        auto& op=job->operation;
        if(!number(ID_WIDTH,1,maxSide,op.width)||!number(ID_HEIGHT,1,maxSide,op.height)) return {};
        if(!size_valid(op.width,op.height)) {
            if(issue) *issue={ID_HEIGHT,L"현재 너비에서 "+std::to_wstring(maxPixels/op.width)+L"픽셀 이하로 입력하세요."};
            return {};
        }
        op.kind=mode==OptionMode::canvas?Kind::canvasSize:Kind::resize;
        op.anchor=options_->anchor;
        op.quality=check(ID_SIZE_QUALITY);
    } else if(mode==OptionMode::rotate) {
        auto& op=job->operation;
        if(!tenths(ID_ROTATE_ANGLE,1800,op.angleTenths)) return {};
        op.kind=Kind::rotateAngle;
        op.quality=check(ID_SIZE_QUALITY);
        op.expandRotation=check(ID_ROTATE_EXPAND);
    } else if(mode==OptionMode::adjust) {
        auto& op=job->operation;
        op.kind=Kind::adjust;
        int* values[]{&op.brightness,&op.contrast,&op.hue,&op.saturation,&op.black,&op.white};
        constexpr int lo[]{-100,-100,-180,-100,0,1},hi[]{100,100,180,100,254,255};
        for(int i=0;i<6;++i) if(!number(ID_ADJUST_VALUE+i,lo[i],hi[i],*values[i])) return {};
        if(op.black>=op.white) {
            if(issue) *issue={ID_ADJUST_VALUE+5,L"검정점보다 큰 값을 입력하세요."};
            return {};
        }
    } else if(mode==OptionMode::posterize) {
        job->operation.kind=Kind::posterize;
        if(!number(ID_POSTERIZE_LEVELS,2,256,job->operation.levels)) return {};
    } else if(mode==OptionMode::threshold) {
        auto& op=job->operation;
        op.kind=Kind::threshold;
        if(!number(ID_THRESHOLD_MIN,0,255,op.thresholdMin)||
           !number(ID_THRESHOLD_MAX,op.thresholdMin,255,op.thresholdMax)) return {};
    } else if(mode==OptionMode::pixelate) {
        job->operation.kind=Kind::pixelate;
        if(!number(ID_PIXELATE_BLOCK,2,pixelateBlockLimit,job->operation.blockSize)) return {};
    } else if(mode==OptionMode::sepia) {
        job->operation.kind=Kind::sepia;
        if(!number(ID_SEPIA_STRENGTH,0,100,job->operation.strength)) return {};
    } else if(mode==OptionMode::colorToAlpha) {
        job->operation.kind=Kind::colorToAlpha;
        job->operation.color=options_->keyColor;
        if(!number(ID_COLOR_ALPHA_STRENGTH,0,100,job->operation.strength)) return {};
    } else if(mode==OptionMode::whiteBalance) {
        auto& op=job->operation;
        op.kind=Kind::whiteBalance;
        if(!number(ID_WB_TEMPERATURE,-100,100,op.temperature)||!number(ID_WB_TINT,-100,100,op.tint)) return {};
    } else if(mode==OptionMode::exposure) {
        job->operation.kind=Kind::exposure;
        if(!tenths(ID_EXPOSURE,exposureLimitTenths,job->operation.exposureTenths)) return {};
    } else if(mode==OptionMode::autoLevel) {
        job->operation.kind=Kind::autoLevel;
    } else if(tone_option(mode)) {
        if(!read_tone_fields(optionsPane_,*options_,job->operation,issue)) return {};
    } else if(mode==OptionMode::shadowsHighlights) {
        auto& op=job->operation;
        op.kind=Kind::shadowsHighlights;
        if(!number(ID_SHADOWS,-100,100,op.shadows)||!number(ID_HIGHLIGHTS,-100,100,op.highlights)) return {};
    } else if(mode==OptionMode::vignette) {
        auto& op=job->operation;
        op.kind=Kind::vignette;
        if(!number(ID_VIGNETTE_RADIUS,0,vignetteRadiusLimit,op.radius)||!number(ID_VIGNETTE_STRENGTH,0,100,op.strength)||
           !number(ID_VIGNETTE_CENTER_X,0,100,op.centerX)||!number(ID_VIGNETTE_CENTER_Y,0,100,op.centerY)) return {};
    } else if(mode==OptionMode::maskFeather||mode==OptionMode::selectionMask) {
        int radius{};
        if(!number(ID_MASK_FEATHER_RADIUS,0,filterRadiusLimit,radius)) return {};
        job->recipeCommand=(mode==OptionMode::selectionMask?L"mask-from-selection:":L"mask-feather:")+std::to_wstring(radius);
        if(mode==OptionMode::selectionMask&&check(ID_MASK_INVERSE)) job->recipeCommand+=L",invert";
    } else if(mode==OptionMode::maskProperties) {
        int density{};
        if(!number(ID_MASK_DENSITY,0,100,density)) return {};
        job->recipeCommand=L"mask-properties:"+std::to_wstring(density)+L","+std::to_wstring(check(ID_MASK_ENABLED));
    } else if(mode==OptionMode::blur||mode==OptionMode::sharpen) {
        auto& op=job->operation;
        op.kind=mode==OptionMode::blur?Kind::blur:Kind::sharpen;
        if(!number(ID_FILTER_RADIUS,1,filterRadiusLimit,op.radius)||
           (mode==OptionMode::sharpen&&!number(ID_FILTER_STRENGTH,1,200,op.strength))) return {};
    } else if(mode==OptionMode::alpha) {
        if(!number(ID_ALPHA_THRESHOLD,1,255,job->select.minimumAlpha)) return {};
        job->select.shape=Shape::alpha;
        job->select.combine=options_->selectionCombine;
    } else if(mode==OptionMode::luma) {
        auto& sel=job->select;
        if(!number(ID_LUMA_MIN,0,255,sel.minimumLuma)||!number(ID_LUMA_MAX,sel.minimumLuma,255,sel.maximumLuma)) return {};
        sel.shape=Shape::luma;
        sel.combine=options_->selectionCombine;
        sel.merged=check(ID_LUMA_MERGED);
    } else if(mode==OptionMode::roundCorners) {
        if(!mask_||!number(ID_SELECTION_ROUND_RADIUS,1,selectionRadiusLimit,job->select.radius)) return {};
        job->select.shape=Shape::roundCorners;
    } else if(selection_option(mode)) {
        const bool border=mode==OptionMode::selectionBorder;
        const int field=border?ID_SELECTION_BORDER_WIDTH:ID_SELECTION_RADIUS;
        if(!mask_||!number(field,1,selectionRadiusLimit,job->select.radius)) return {};
        job->select.shape=border?Shape::border:mode==OptionMode::grow?Shape::grow:Shape::shrink;
    } else if(mode==OptionMode::layer) {
        wchar_t name[layerNameLimit+1]{};
        auto& layer=job->layer;
        layer.action=LayerAction::properties;
        if(preview) layer.text=doc_.current().name;
        else {
            GetDlgItemTextW(optionsPane_,ID_LAYER_NAME,name,int(std::size(name)));
            if(!*name) {
                if(issue) *issue={ID_LAYER_NAME,L"레이어 이름을 입력하세요."};
                return {};
            }
            layer.text=name;
        }
        if(!number(ID_LAYER_OPACITY,0,100,layer.opacity)) return {};
        layer.visible=check(ID_LAYER_VISIBLE);
        layer.blend=options_->blend;
        try { job->performed=change_layer(job->doc,layer); }
        catch(const std::invalid_argument&) {return {};}
    } else if(mode==OptionMode::tolerance) {
        int tolerance{};
        if(!options_->seed||!number(ID_WAND_TOLERANCE,0,100,tolerance)) return {};
        if(type==Type::selection) {
            job->select.shape=Shape::wand;
            job->select.tolerance=tolerance;
            job->select.merged=check(ID_WAND_MERGED);
            job->select.global=check(ID_WAND_GLOBAL);
            job->select.combine=combine_;
            job->select.points.push_back(*options_->seed);
        } else {
            if(doc_.current().vector||!doc_.current().visible) return {};
            job->ink={InkKind::bucket,true,1,paint_color(),*options_->seed,*options_->seed};
            job->ink.tolerance=tolerance;
            job->ink.merged=check(ID_WAND_MERGED);
            job->ink.global=check(ID_WAND_GLOBAL);
        }
    } else {
        if(options_->input.empty()||(!preview&&options_->output.empty())) return {};
        job->path=options_->input;
        job->output.path=options_->output;
        job->output.format=DWORD(options_->batchFormat);
        if(!preview&&options_->batchFormat==Format::jpeg&&
           !number(ID_BATCH_JPEG_QUALITY,0,100,job->jpeg.quality)) return {};
        job->commands=options_->commands;
        job->batchPreview=preview;
    }
    return job;
}

void Window::queue_option_preview() {
#ifdef FW3_EDIT_MEASURE
    layerInput_=PreviewClock::now();
#endif
    if(optionStop_) optionStop_->request_stop();
    ++optionRevision_;
    // Coalesce input without postponing the first deadline.
    if(optionQueued_||optionRunning_) return;
    if(options_&&options_->mode==OptionMode::layer&&PostMessageW(handle,layerPreviewQueued,0,0)) {
        optionQueued_=true;
        return;
    }
    optionQueued_=SetTimer(handle,optionTimer,mask_?USER_TIMER_MINIMUM:24,nullptr)!=0;
}

void Window::launch_option_preview() {
    if(!options_||optionRunning_) return;
#ifdef FW3_EDIT_MEASURE
    layerLaunch_=PreviewClock::now();
#endif
    auto job=option_job(true);
    if(retiredComposite_&&image_&&canvas_reduction(*image_,image_rect())==1) release_composite();
    if(!job) return;
    job->optionRevision=optionRevision_;
#ifdef FW3_EDIT_MEASURE
    const auto retry=std::exchange(retryStart_,{});
    job->retryDelay=retry==PreviewClock::time_point{}?PreviewClock::duration{}:layerLaunch_-retry;
#endif
    if(job->type==Job::Type::layer&&doc_.layers.size()>1) {
        // The source content and mask are fixed for this options session.
        job->localVisibility=true;
        if(optionResult_) job->visibilityArea=optionResult_->visibilityArea;
        if(job->performed) {
            if(!options_->previewRows) options_->previewRows=std::make_shared<LayerPreviewRows>();
            job->previewRows=options_->previewRows;
            if(image_->count()>=4u*1024*1024)
                job->previewScale=canvas_reduction(*image_,image_rect());
            job->spareComposite=std::move(options_->spareComposite);
        }
    }
    if(job->neutral_option()||(job->type==Job::Type::layer&&!job->performed)) {
        completed(std::move(job));
        return;
    }
    const auto kind=job->operation.kind;
    if(job->type==Job::Type::transform&&job->selection&&
       (kind==Kind::exposure||kind==Kind::adjust||kind==Kind::whiteBalance||kind==Kind::shadowsHighlights||
        kind==Kind::levels||kind==Kind::curves)) {
        const auto area=job->selection->bounds;
        const auto pixels=size_t(area.right-area.left)*(area.bottom-area.top);
        if(pixels<=1024u*1024u&&pixels*(2*doc_.layers.size()+2)<image_->count()) job->previewArea=area;
    }
#ifdef FW3_EDIT_MEASURE
    if(GetPropW(handle,L"FW3.Measure.Full")) job->previewArea={};
#endif
    if(job->type==Job::Type::transform||job->type==Job::Type::layer||selection_option(options_->mode)||
       options_->mode==OptionMode::tolerance||
       options_->mode==OptionMode::batch||mask_option(options_->mode))
        job->stop=optionStop_.emplace().get_token();
    job->owner=handle;
    if(TrySubmitThreadpoolCallback(run_job,job.get(),nullptr)) {
        job.release();
        optionRunning_=true;
    } else optionStop_.reset();
}

void Window::flag_option(OptionIssue issue) {
    for(const auto& [id,label]:optionLabels_) if(id==issue.field) {
        issue.message=std::wstring(label)+L" · "+issue.message;
        break;
    }
    options_->issue=std::move(issue);
    if(optionsHidden_) {
        optionsHidden_=false;
        layout_options();
    }
    invalidate_status();
    update_canvas_name();
    if(const auto field=GetDlgItem(optionsPane_,options_->issue.field)) {
        SetFocus(field);
        if(text_target(field)) SendMessageW(field,EM_SETSEL,0,-1);
    }
}

void Window::end_options(bool apply) {
#ifdef FW3_EDIT_MEASURE
    struct TraceEnd {~TraceEnd(){applyMark={};}} traceEnd;
    if(apply&&options_&&options_->mode==OptionMode::layer) applyMark=PreviewClock::now();
#endif
    if(!options_) return;
    const auto mode=options_->mode;
    std::unique_ptr<Job> job;
    if(apply) {
        if(selection_option(mode)&&optionResult_&&optionResult_->optionRevision==optionRevision_&&
           !optionResult_->error.empty()) return;
        const bool settingsOnly=mode==OptionMode::tolerance&&!options_->seed;
        OptionIssue issue;
        int tolerance{};
        if(mode==OptionMode::tolerance&&!option_integer(optionsPane_,ID_WAND_TOLERANCE,0,100,tolerance,&issue)) {
            flag_option(std::move(issue));
            return;
        }
        if(!settingsOnly) job=option_job(false,&issue);
        if(!settingsOnly&&!job) {
            if(issue.message.empty()&&mode==OptionMode::batch)
                issue=options_->input.empty()?OptionIssue{ID_BATCH_INPUT,L"원본 폴더를 선택하세요."}:
                                              OptionIssue{ID_BATCH_OUTPUT,L"출력 폴더를 선택하세요."};
            if(issue.message.empty()) issue.message=L"입력값을 확인하세요.";
            flag_option(std::move(issue));
            return;
        }
        if(mode==OptionMode::batch) {
            std::error_code ec;
            if(std::filesystem::equivalent(job->path,job->output.path,ec)) {
                flag_option({ID_BATCH_OUTPUT,L"원본 폴더와 다른 출력 폴더를 선택하세요."});
                return;
            }
            if(ec) {
                flag_option({ID_BATCH_INPUT,L"원본 폴더와 출력 폴더에 접근할 수 있는지 확인하세요."});
                return;
            }
        }
        if(mode==OptionMode::layer) {
            const auto& layer=doc_.current();
            const auto& values=job->layer;
            if(layer.name==values.text&&layer.opacity==values.opacity&&layer.visible==values.visible&&
               layer.blend==values.blend) job.reset();
        }
        if(mode==OptionMode::tolerance) {
            (tool_==Mode::bucket?bucketTolerance_:tolerance_)=int(tolerance);
            (tool_==Mode::bucket?bucketMerged_:sampleMerged_)=IsDlgButtonChecked(optionsPane_,ID_WAND_MERGED)==BST_CHECKED;
            (tool_==Mode::bucket?bucketGlobal_:globalWand_)=IsDlgButtonChecked(optionsPane_,ID_WAND_GLOBAL)==BST_CHECKED;
        }
    }
    // Geometry previews already render the final document. A field edit
    // synchronously requests stop, so only the current preview can be reused.
    const bool reuseWorker=job&&optionRunning_&&optionStop_&&!optionStop_->stop_requested()&&
        (mode==OptionMode::resize||mode==OptionMode::rotate||mode==OptionMode::canvas);
    if(optionStop_&&!reuseWorker) optionStop_->request_stop();
    KillTimer(handle,optionTimer);
#ifdef FW3_EDIT_MEASURE
    retryStart_={};
#endif
    optionQueued_=false;
    // update() lays out the new toolbar and hides controls no longer in use.
    auto result=std::move(optionResult_);
    if(job&&job->neutral_option()) job.reset();
    // A reduced frame is display-only. Apply always composites the original
    // document, but can reuse the row classifications once the worker is idle.
    if(job&&job->performed&&result&&result->previewScale>1&&result->error.empty()&&
       !optionRunning_&&result->optionRevision==optionRevision_) {
        job->previewRows=std::move(result->previewRows);
        // Retain exactly the preview being applied. The old document must not
        // flash through during a repaint while the full composite is running.
        applyingLayer_=std::move(result);
    }
    const bool readyPreview=job&&result&&result->optionRevision==optionRevision_&&mode!=OptionMode::batch&&
        result->previewScale==1&&IsRectEmpty(&result->previewArea)&&
        (IsRectEmpty(&result->compositeArea)||(job->image==image_&&image_.use_count()==2));
    const bool compare=compare_option(mode);
    if(compare) {
        const bool validPreview=result&&result->error.empty();
        const auto* shown=validPreview&&IsDlgButtonChecked(optionsPane_,ID_ADJUST_ORIGINAL)!=BST_CHECKED?
            result->image.get():image_.get();
        const auto* next=readyPreview&&validPreview?result->image.get():image_.get();
        if(shown!=next) canvas_.patch(comparison_bounds());
    } else if(mode==OptionMode::layer&&result&&!IsRectEmpty(&result->compositeArea)) {
        if(!readyPreview) canvas_.patch(result->compositeArea);
    } else {
        const bool reuseCanvas=mode==OptionMode::layer||mode==OptionMode::resize||mode==OptionMode::canvas;
        if(!reuseCanvas||(result&&result->image!=image_)) canvas_.reset();
    }
    options_.reset();
    SetFocus(view_);
#ifdef FW3_EDIT_MEASURE
    measure_apply(handle,L"FW3.Measure.Focus");
#endif
    note_.clear();
    if(reuseWorker) {
        taskStop_=std::exchange(optionStop_,std::nullopt);
        busy_=true;
        note_=L"이미지 처리 중… · Esc 취소";
        update();
        redraw();
    } else if(readyPreview) {
        // The name can change without invalidating the rendered preview.
        if(mode==OptionMode::layer) {
            result->layer=std::move(job->layer);
            result->doc=std::move(job->doc);
        }
        result->optionRevision=0;
        const bool keepTiles=compare||(mode==OptionMode::layer&&!IsRectEmpty(&result->compositeArea));
        completed(std::move(result),keepTiles);
    } else if(job&&job->type==Job::Type::layer&&!job->performed) {
        yield_recovery();
        completed(std::move(job));
    } else if(job) start(std::move(job),L"이미지 처리 중…");
    else {
        update();
        redraw();
    }
}

bool Window::set_alpha_source(Pixel color) {
    color|=0xff000000u;
    if(options_->keyColor==color) return false;
    options_->keyColor=color;
    const auto swatch=GetDlgItem(optionsPane_,ID_COLOR_ALPHA_SOURCE);
    ui::set_tool_button_swatch(swatch,color);
    SetWindowTextW(swatch,(L"#"+color_text(color).substr(2)).c_str());
    return true;
}

void Window::paint_tone_graph(const DRAWITEMSTRUCT& item) const {
    const auto dc=item.hDC;
    auto area=item.rcItem;
    const auto& palette=appearance_.colors();
    ui::fill(dc,area,palette.canvas);
    if(!options_||!tone_option(options_->mode)) return;
    InflateRect(&area,-appearance_.px(6),-appearance_.px(5));
    if(IsRectEmpty(&area)) return;
    const auto x=[&](int value){return area.left+MulDiv(value,area.right-area.left-1,255);};
    const auto y=[&](int value){return area.bottom-1-MulDiv(value,area.bottom-area.top-1,255);};
    const auto oldPen=SelectObject(dc,GetStockObject(DC_PEN));
    const auto& histogram=options_->histogram[unsigned(options_->toneChannel)];
    const auto peak=*std::max_element(histogram.begin(),histogram.end());
    if(peak) {
        SetDCPenColor(dc,palette.line);
        for(int i=0;i<256;++i) if(histogram[i]) {
            const auto height=std::sqrt(float(histogram[i])/peak);
            MoveToEx(dc,x(i),area.bottom,nullptr);
            LineTo(dc,x(i),y(int(std::ceil(height*255))));
        }
    }
    SetDCPenColor(dc,palette.muted);
    MoveToEx(dc,x(0),y(0),nullptr);
    LineTo(dc,x(255),y(255));
    Operation op;
    if(read_tone_fields(optionsPane_,*options_,op)) {
        const auto lut=tone_lookup(op);
        POINT path[256];
        for(int i=0;i<256;++i) path[i]={x(i),y(int(lut[i]))};
        SetDCPenColor(dc,palette.accent);
        Polyline(dc,path,UINT(std::size(path)));
    }
    SelectObject(dc,oldPen);
}

void Window::option_command(int id,int notice) {
    if(settingObjectFields_||!options_) return;
    if(!options_->issue.message.empty()&&(notice==EN_CHANGE||
       (notice==BN_CLICKED&&id!=ID_OBJECT_APPLY&&id!=ID_OBJECT_CANCEL))) {
        options_->issue={};
        update_canvas_name();
        invalidate_status();
    }
    if(notice==EN_CHANGE) {
        if(tone_option(options_->mode)) InvalidateRect(GetDlgItem(optionsPane_,ID_TONE_GRAPH),nullptr,FALSE);
        if(id==ID_BATCH_JPEG_QUALITY||id==ID_LAYER_NAME) return;
        if((id==ID_WIDTH||id==ID_HEIGHT)&&options_->mode==OptionMode::resize&&
           IsDlgButtonChecked(optionsPane_,ID_SIZE_RATIO)==BST_CHECKED) {
            int value{};
            if(option_integer(optionsPane_,id,1,maxSide,value)) {
                const bool width=id==ID_WIDTH;
                settingObjectFields_=true;
                const auto linked=std::max(1,MulDiv(value,width?doc_.height:doc_.width,width?doc_.width:doc_.height));
                SetDlgItemInt(optionsPane_,width?ID_HEIGHT:ID_WIDTH,UINT(linked),FALSE);
                settingObjectFields_=false;
            }
        }
        queue_option_preview();
        return;
    }
    if(notice!=BN_CLICKED) return;
    if(id==ID_OBJECT_APPLY||id==ID_OBJECT_CANCEL) {end_options(id==ID_OBJECT_APPLY);return;}
    if(id==ID_TONE_CHANNEL&&tone_option(options_->mode)) {
        const auto choice=menu(id,{{1200,toneChannelLabels[0]},{1201,toneChannelLabels[1]},
            {1202,toneChannelLabels[2]},{1203,toneChannelLabels[3]}},objectChoiceFirst+int(options_->toneChannel));
        if(!choice) return;
        options_->toneChannel=ToneChannel(choice-objectChoiceFirst);
        SetDlgItemTextW(optionsPane_,id,toneChannelLabels[unsigned(options_->toneChannel)]);
        InvalidateRect(GetDlgItem(optionsPane_,ID_TONE_GRAPH),nullptr,FALSE);
    } else if(id==ID_COLOR_ALPHA_SOURCE) {
        if(!set_alpha_source(inside())) return;
    } else if(id==ID_SIZE_PRESET) {
        const auto chosen=menu(id,{{1200,sizePresets[0].label},{1201,sizePresets[1].label},{1202,sizePresets[2].label},
            {1203,sizePresets[3].label},{1204,sizePresets[4].label},{1205,sizePresets[5].label},{1206,sizePresets[6].label}});
        if(!chosen) return;
        const auto& size=sizePresets[chosen-objectChoiceFirst];
        settingObjectFields_=true;
        SetDlgItemInt(optionsPane_,ID_WIDTH,size.width,FALSE);
        SetDlgItemInt(optionsPane_,ID_HEIGHT,size.height,FALSE);
        if(options_->mode==OptionMode::resize&&size_t(size.width)*doc_.height!=size_t(size.height)*doc_.width)
            CheckDlgButton(optionsPane_,ID_SIZE_RATIO,BST_UNCHECKED);
        settingObjectFields_=false;
    } else if(id==ID_CANVAS_ANCHOR) {
        const auto chosen=menu(id,{{1200,anchorLabels[0]},{1201,anchorLabels[1]},{1202,anchorLabels[2]},
            {1203,anchorLabels[3]},{1204,anchorLabels[4]},{1205,anchorLabels[5]},
            {1206,anchorLabels[6]},{1207,anchorLabels[7]},{1208,anchorLabels[8]}},
            objectChoiceFirst+int(options_->anchor));
        if(!chosen) return;
        options_->anchor=Anchor(chosen-objectChoiceFirst);
        SetDlgItemTextW(optionsPane_,id,anchorLabels[unsigned(options_->anchor)]);
    } else if(id==ID_WAND_PRESET) {
        const auto chosen=menu(id,{{1200,tolerancePresets[0].label},{1201,tolerancePresets[1].label},
            {1202,tolerancePresets[2].label},{1203,tolerancePresets[3].label},{1204,tolerancePresets[4].label}});
        if(!chosen) return;
        SetDlgItemInt(optionsPane_,ID_WAND_TOLERANCE,tolerancePresets[chosen-objectChoiceFirst].value,FALSE);
        return;
    } else if(id==ID_LAYER_BLEND) {
        static constexpr auto choices=[] {
            using B=Blend;
            constexpr B divider=B::count;
            constexpr B order[]{B::normal,divider,B::darken,B::multiply,B::colorBurn,
                divider,B::lighten,B::screen,B::additive,B::colorDodge,
                divider,B::overlay,B::softLight,B::hardLight,divider,B::difference,B::exclusion,B::subtract,B::divide};
            std::array<MenuItem,std::size(order)> items{};
            for(size_t i=0;i<items.size();++i) {
                if(order[i]==divider) continue;
                const int mode=int(order[i]);
                items[i]={objectChoiceFirst+mode,blendLabels[mode]};
            }
            return items;
        }();
        const auto chosen=menu(id,choices,
            objectChoiceFirst+int(options_->blend));
        if(!chosen) return;
        options_->blend=Blend(chosen-objectChoiceFirst);
        SetDlgItemTextW(optionsPane_,id,blendLabels[unsigned(options_->blend)]);
    } else if(id==ID_ALPHA_COMBINE) {
        const auto chosen=menu(id,{{combineFirst,combineLabels[0]},{combineFirst+1,combineLabels[1]},
            {combineFirst+2,combineLabels[2]},{combineFirst+3,combineLabels[3]},{combineFirst+4,combineLabels[4]}},
            combineFirst+int(options_->selectionCombine));
        if(!chosen) return;
        options_->selectionCombine=Combine(chosen-combineFirst);
        SetDlgItemTextW(optionsPane_,id,combineLabels[unsigned(options_->selectionCombine)]);
    } else if(id==ID_BATCH_FORMAT) {
        std::vector<MenuItem> items;
        for(unsigned i=0;i<std::size(batchFormatLabels);++i)
            items.emplace_back(objectChoiceFirst+int(i),batchFormatLabels[i]);
        const auto choice=menu(id,items,objectChoiceFirst+int(options_->batchFormat)-1);
        if(choice) {
            options_->batchFormat=Format(choice-objectChoiceFirst+1);
            SetDlgItemTextW(optionsPane_,id,batchFormatLabels[unsigned(options_->batchFormat)-1]);
            layout_options();
        }
        return;
    } else if(id==ID_BATCH_INPUT||id==ID_BATCH_OUTPUT) {
        const bool input=id==ID_BATCH_INPUT;
        auto& path=input?options_->input:options_->output;
        Path chosen;
        if(ui::choose_folder(handle,input?L"원본 이미지 폴더":L"내보낼 폴더",
            path.empty()?source_.parent_path():path,chosen)!=S_OK) return;
        path=std::move(chosen);
        auto caption=path.filename().wstring();
        if(caption.empty()) caption=path.wstring();
        SetDlgItemTextW(optionsPane_,id,caption.c_str());
        if(!input) return;
        options_->sample=0;
        optionResult_.reset();
        canvas_.reset();
        redraw();
    } else if(id==ID_BATCH_PREVIOUS||id==ID_BATCH_NEXT) {
        if(optionResult_&&!optionResult_->batch.previews.empty()) {
            const auto count=optionResult_->batch.previews.size();
            options_->sample=(options_->sample+(id==ID_BATCH_NEXT?1:count-1))%count;
            note_=L"일괄 적용 미리보기 "+std::to_wstring(options_->sample+1)+L" / "+std::to_wstring(count);
            canvas_.reset();
            update();
            redraw();
        }
        return;
    } else if(id==ID_SIZE_RATIO||id==ID_SIZE_QUALITY||id==ID_ROTATE_EXPAND||id==ID_LUMA_MERGED||
              id==ID_WAND_MERGED||id==ID_WAND_GLOBAL||id==ID_MASK_ENABLED||id==ID_MASK_INVERSE||
              id==ID_ADJUST_ORIGINAL||id==ID_LAYER_VISIBLE) {
        CheckDlgButton(optionsPane_,id,IsDlgButtonChecked(optionsPane_,id)==BST_CHECKED?BST_UNCHECKED:BST_CHECKED);
        if(id==ID_ADJUST_ORIGINAL) {
            if(optionResult_&&optionResult_->image!=image_) {
                canvas_.patch(comparison_bounds());
                redraw();
            }
            return;
        }
    } else return;
    queue_option_preview();
}

void Window::update_object_options() {
    const auto& data=*objectProperties_;
    const auto& style=data.ink.textStyle;
    const bool hasEffect=style.effect!=TextEffect::none;
    SetDlgItemTextW(optionsPane_,ID_TEXT_EFFECT,effectLabels[unsigned(style.effect)]);
    ui::set_tool_button_swatch(GetDlgItem(optionsPane_,ID_EFFECT_COLOR),
        style.effectColor.value_or(default_effect_color(style.effect)));
    ui::set_tool_button_enabled(GetDlgItem(optionsPane_,ID_EFFECT_COLOR),hasEffect);
    for(const auto id:{ID_TEXT_STRENGTH,ID_TEXT_OPACITY}) EnableWindow(GetDlgItem(optionsPane_,id),hasEffect);
    if(data.ink.kind==InkKind::text) {
        const auto& family=data.ink.textStyle.family;
        const auto found=std::find_if(textFamilies_.begin(),textFamilies_.end(),[&](const TextFamily& entry){return entry.name==family;});
        SetDlgItemTextW(optionsPane_,ID_TEXT_FAMILY,found!=textFamilies_.end()?found->label.c_str():
            family.empty()?defaultTextFamily:family.c_str());
        SetDlgItemTextW(optionsPane_,ID_TEXT_WEIGHT,weightLabels[unsigned(data.ink.textStyle.weight)]);
        SetDlgItemTextW(optionsPane_,ID_TEXT_ALIGN,textAlignLabels[unsigned(data.ink.textStyle.align)]);
    } else {
        SetDlgItemTextW(optionsPane_,ID_VECTOR_MODE,shapeLabels[unsigned(data.shape)]);
        CheckDlgButton(optionsPane_,ID_VECTOR_OUTLINE,data.shapeOutline?BST_CHECKED:BST_UNCHECKED);
        EnableWindow(GetDlgItem(optionsPane_,ID_VECTOR_SIZE),!filled_shape(data.shape)||data.shapeOutline);
        ui::set_tool_button_enabled(GetDlgItem(optionsPane_,ID_VECTOR_DASH),
            data.shape!=InkKind::highlighter&&(!filled_shape(data.shape)||data.shapeOutline));
        SetDlgItemTextW(optionsPane_,ID_VECTOR_DASH,dashLabels[unsigned(data.ink.strokePattern)]);
        const auto start=data.ink.startHead.value_or(Arrowhead::none);
        const auto end=data.ink.endHead.value_or(data.shape==InkKind::arrow?Arrowhead::open:Arrowhead::none);
        SetDlgItemTextW(optionsPane_,ID_VECTOR_HEAD_START,(std::wstring(L"시작 · ")+headLabels[unsigned(start)]).c_str());
        SetDlgItemTextW(optionsPane_,ID_VECTOR_HEAD_END,(std::wstring(L"끝 · ")+headLabels[unsigned(end)]).c_str());
    }
}

void Window::object_option_command(int id,int notice) {
    if(settingObjectFields_||!objectProperties_) return;
    auto& data=*objectProperties_;
    if(notice==EN_CHANGE) {
        if(!editing_object()) start_object_draft(false);
        draftDirty_=true;
        redraw();
        return;
    }
    if(notice!=BN_CLICKED) return;
    if(id==ID_OBJECT_APPLY||id==ID_OBJECT_CANCEL) {finish_object_edit(id==ID_OBJECT_APPLY);return;}
    const bool previewToggle=id==ID_TEXT_AA||id==ID_TEXT_ITALIC||id==ID_VECTOR_AA;
    if(id==ID_TEXT_FAMILY) {
        if(fontListStale_) {
            textFamilies_=list_text_families();
            fontListStale_=false;
        }
        std::vector<MenuItem> fonts;
        fonts.reserve(textFamilies_.size());
        int selected=0;
        for(size_t i=0;i<textFamilies_.size();++i) {
            const int command=objectChoiceFirst+int(i);
            const auto& entry=textFamilies_[i];
            if(entry.name==data.ink.textStyle.family) selected=command;
            fonts.emplace_back(command,entry.label.c_str());
        }
        const auto chosen=menu(id,fonts,selected);
        if(!chosen) return;
        data.ink.textStyle.family=textFamilies_[chosen-objectChoiceFirst].name;
    } else if(id==ID_TEXT_ALIGN) {
        const auto chosen=menu(id,{{1200,textAlignLabels[0]},{1201,textAlignLabels[1]},{1202,textAlignLabels[2]}},
            objectChoiceFirst+int(data.ink.textStyle.align));
        if(!chosen) return;
        data.ink.textStyle.align=TextAlign(chosen-objectChoiceFirst);
    } else if(id==ID_TEXT_WEIGHT) {
        const auto chosen=menu(id,{{1200,weightLabels[0]},{1201,weightLabels[1]},{1202,weightLabels[2]}},
            objectChoiceFirst+int(data.ink.textStyle.weight));
        if(!chosen) return;
        data.ink.textStyle.weight=TextWeight(chosen-objectChoiceFirst);
    } else if(id==ID_TEXT_EFFECT) {
        const auto chosen=menu(id,{{1200,effectLabels[0]},{1201,effectLabels[1]},{1202,effectLabels[2]},
            {1203,effectLabels[3]},{1204,effectLabels[4]}},objectChoiceFirst+int(data.ink.textStyle.effect));
        if(!chosen) return;
        data.ink.textStyle.effect=TextEffect(chosen-objectChoiceFirst);
        effectColorOpen_=false;
        layout_options();
    } else if(id==ID_EFFECT_COLOR) {
        const auto chosen=menu(id,{{1200,effectColorOpen_?L"색상 선택기 닫기":L"색상 선택기 열기"},{1201,L"효과 기본색"}});
        if(!chosen) return;
        if(chosen==1200) {
            if(!effectPicker_) {
                auto picker=std::make_unique<ui::ColorPicker>();
                if(!picker->create(optionsPane_,handle,appearance_,ID_EFFECT_PICKER)) return;
                effectPicker_=std::move(picker);
            }
            effectColorOpen_=!effectColorOpen_;
            settingObjectFields_=true;
            effectPicker_->set_color(data.ink.textStyle.effectColor.value_or(default_effect_color(data.ink.textStyle.effect)));
            settingObjectFields_=false;
            layout_options();
            return;
        }
        effectColorOpen_=false;
        data.ink.textStyle.effectColor.reset();
        layout_options();
    } else if(id==ID_VECTOR_DASH||id==ID_VECTOR_HEAD_START||id==ID_VECTOR_HEAD_END) {
        const bool dash=id==ID_VECTOR_DASH,start=id==ID_VECTOR_HEAD_START;
        auto& head=start?data.ink.startHead:data.ink.endHead;
        const auto labels=dash?std::span<const wchar_t* const>(dashLabels):std::span<const wchar_t* const>(headLabels);
        std::vector<MenuItem> items;
        for(size_t i=0;i<labels.size();++i) items.emplace_back(objectChoiceFirst+int(i),labels[i]);
        const int selected=dash?int(data.ink.strokePattern):
            int(head.value_or(!start&&data.shape==InkKind::arrow?Arrowhead::open:Arrowhead::none));
        const auto chosen=menu(id,items,objectChoiceFirst+selected);
        if(!chosen||chosen==objectChoiceFirst+selected) return;
        if(dash) data.ink.strokePattern=StrokePattern(chosen-objectChoiceFirst);
        else head=Arrowhead(chosen-objectChoiceFirst);
    } else if(id==ID_VECTOR_MODE) {
        const auto chosen=menu(id,shape_items(objectChoiceFirst),objectChoiceFirst+int(data.shape));
        if(!chosen) return;
        const auto shape=InkKind(chosen-objectChoiceFirst);
        if(shape==data.shape) return;
        if(shape==InkKind::highlighter) data.fill=highlight_color(data.fill);
        data.shape=shape;
    } else if(id==ID_VECTOR_OUTLINE) {
        data.shapeOutline=IsDlgButtonChecked(optionsPane_,id)==BST_CHECKED;
    } else if(!previewToggle) return;
    if(!previewToggle) update_object_options();
    if(!editing_object()) start_object_draft(false);
    else if(id==ID_VECTOR_MODE) layout_options();
    draftDirty_=true;
    redraw();
}

void Window::begin_object_edit(Ink ink,bool editing) {
    if(editing_object()) return;
    if(!editing&&doc_.layers.size()==layerLimit) {
        note_=L"레이어를 64개까지 만들 수 있습니다.";
        update();
        return;
    }
    create_object_controls();
    load_object_fields(std::move(ink),editing);
    optionsHidden_=false;
    start_object_draft(true);
}

void Window::load_object_fields(Ink ink,bool editing) {
    effectColorOpen_=false;
    objectProperties_=ObjectProperties{std::move(ink),editing};
    auto& properties=*objectProperties_;
    const auto& source=properties.ink;
    const bool text=source.kind==InkKind::text,filled=filled_shape(source.kind);
    properties.shape=source.kind;
    properties.fill=filled||source.kind==InkKind::highlighter?source.color:inside();
    properties.stroke=filled?(source.outline||source.outlineColorSet?source.endColor:outside()):source.color;
    properties.shapeOutline=filled?source.outline:shapeOutlineDefault_;
    draftPaletteIn_=inside();
    draftPaletteOut_=outside();
    settingObjectFields_=true;
    const auto number=[&](int id,int value){SetDlgItemInt(optionsPane_,id,UINT(value),TRUE);};
    const auto check=[&](int id,bool value){CheckDlgButton(optionsPane_,id,value?BST_CHECKED:BST_UNCHECKED);};
    number(ID_TEXT_STRENGTH,source.textStyle.effectStrength);
    number(ID_TEXT_OPACITY,source.textStyle.effectOpacity);
    if(text) {
        SetWindowTextW(textInput_,source.text.c_str());
        SendMessageW(textInput_,EM_SETSEL,source.text.size(),source.text.size());
        number(ID_TEXT_SIZE,source.size);
        number(ID_TEXT_OUTLINE,source.textStyle.outline);
        number(ID_TEXT_LINE_SPACING,source.textStyle.lineSpacing);
        number(ID_TEXT_TRACKING,source.textStyle.tracking);
        number(ID_TEXT_X,source.start.x);number(ID_TEXT_Y,source.start.y);
        check(ID_TEXT_AA,source.antialias);check(ID_TEXT_ITALIC,source.textStyle.italic);
    } else {
        number(ID_VECTOR_SIZE,source.size);
        number(ID_VECTOR_CORNER,rounded_shape(source.kind)?source.cornerRadius:cornerRadius_);
        number(ID_VECTOR_X1,source.start.x);number(ID_VECTOR_Y1,source.start.y);
        number(ID_VECTOR_X2,source.end.x);number(ID_VECTOR_Y2,source.end.y);
        check(ID_VECTOR_AA,source.antialias);
    }
    settingObjectFields_=false;
    update_object_options();
}

void Window::start_object_draft(bool focusText) {
    const bool text=objectProperties_->ink.kind==InkKind::text;
    draftDocument_=doc_;
    if(!objectProperties_->editing) change_layer(*draftDocument_,{LayerAction::add,{}});
    draftSampled_=std::any_of(draftDocument_->layers.begin(),draftDocument_->layers.end(),[](const Layer& layer) {
        return layer.visible&&layer.opacity&&(layer.effective_mask()||layer.blend!=Blend::normal);
    });
    canvas_.clear_transform();
    draftDirty_=true;
    textCaretAtStart_=false;
    layout_options();
    if(text) {
        ShowWindow(textInput_,SW_SHOWNA);
        if(focusText) SetFocus(textInput_);
    }
    note_=text?L"캔버스에서 입력 · Ctrl+Enter 적용 · Esc 취소":L"도형 옵션 편집 · Ctrl+Enter 적용 · Esc 취소";
    update();
    redraw();
}

void Window::refresh_object_preview() {
    if(!std::exchange(draftDirty_,false)||!draftDocument_) return;
    Ink ink;
    if(!read_object_fields(optionsPane_,textInput_,*objectProperties_,ink,true)) return;
    auto& layer=draftDocument_->current();
    const bool text=ink.kind==InkKind::text;
    const bool textChanged=text&&(!caretText_.layout||caretInk_.text!=ink.text||caretInk_.size!=ink.size||
        caretInk_.textStyle.italic!=ink.textStyle.italic||caretInk_.textStyle.weight!=ink.textStyle.weight||
        caretInk_.textStyle.family!=ink.textStyle.family||caretInk_.textStyle.align!=ink.textStyle.align||
        caretInk_.textStyle.lineSpacing!=ink.textStyle.lineSpacing||caretInk_.textStyle.tracking!=ink.textStyle.tracking);
    if(text) {
        if(textChanged) caretText_.prepare(ink);
        caretInk_=ink;
    }
    layer.image.reset();
    layer.vector.reset();
    layer.content={};
    layer.vectorBounds={};
    if(!text||!ink.text.empty()) {
        layer.vector=std::make_shared<const Ink>(std::move(ink));
        auto* layout=text?caretText_.layout.Get():nullptr;
        if(draftSampled_&&layer.visible&&layer.opacity) {
            Apartment com(COINIT_APARTMENTTHREADED);
            refresh_vector(*draftDocument_,layout);
        } else layer.vectorBounds=ink_bounds(*layer.vector,layout);
    }
    if(text) textDraftBounds_=layer.vectorBounds;
    canvas_.refresh_vector_preview(textChanged);
}

void Window::update_object_colors() {
    if(!objectProperties_||options_||busy_) return;
    auto& data=*objectProperties_;
    const auto fill=inside(),stroke=outside();
    if(fill==draftPaletteIn_&&stroke==draftPaletteOut_) return;
    if(!editing_object()) start_object_draft(false);
    if(fill!=draftPaletteIn_) {
        data.fill=data.shape==InkKind::highlighter?highlight_color(fill):fill;
        if(data.ink.kind==InkKind::text) data.ink.color=fill;
    }
    if(stroke!=draftPaletteOut_) {
        data.stroke=stroke;
        if(data.ink.kind==InkKind::text) data.ink.textStyle.outlineColor=stroke;
    }
    draftPaletteIn_=fill;draftPaletteOut_=stroke;
    draftDirty_=true;
    redraw();
}

void Window::finish_object_edit(bool apply) {
    if(!editing_object()) return;
    Ink ink;
    const bool editing=objectProperties_->editing,text=objectProperties_->ink.kind==InkKind::text;
    if(apply&&!read_object_fields(optionsPane_,textInput_,*objectProperties_,ink,false)) {
        note_=text?L"텍스트 내용과 숫자의 범위를 확인하세요.":L"도형 옵션의 숫자 범위를 확인하세요.";
        update();
        return;
    }
    objectProperties_.reset();
    effectColorOpen_=false;
    inspectedObject_.reset();
    draftDocument_.reset();
    draftDirty_=false;
    textComposing_=textSelecting_=false;
    if(GetCapture()==view_&&!panning_) ReleaseCapture();
    caretText_={};
    caretInk_={};
    textDraftBounds_={};
    SetFocus(view_);
    ShowWindow(textInput_,SW_HIDE);
    sync_object_inspector();
    layout_options();
    canvas_.clear_transform();
    note_.clear();
    update();
    redraw();
    if(!apply) return;
    if(editing&&describe_vector(ink)==describe_vector(*doc_.current().vector)) return;
    if(text&&!editing) {
        textSize_=ink.size;textStyle_=ink.textStyle;antialias_=ink.antialias;
    }
    if(rounded_shape(ink.kind)) cornerRadius_=ink.cornerRadius;
    commit_ink(std::move(ink),editing);
}

void Window::edit_vector() {
    if(const auto& source=doc_.current().vector) {
        if(!can_edit_layer()) return;
        if(source->kind==InkKind::bitmap) {
            tool_=Mode::object;
            objectSelected_=true;
            note_=L"핸들을 끌어 이미지 객체의 크기와 각도를 변경하세요.";
            update();
            redraw();
            return;
        }
        if(editing_object()) {
            if(source->kind==InkKind::text) SetFocus(textInput_);
            return;
        }
        auto ink=*source;
        if(ink.kind==InkKind::text&&!ink.textStyle.outline&&!ink.textStyle.outlineColor)
            ink.textStyle.outlineColor=outside();
        begin_object_edit(std::move(ink),true);
    }
}

void Window::place_text(POINT position) {
    Ink ink{InkKind::text,antialias_,textSize_,inside(),position,{}, {}};
    ink.textStyle=textStyle_;
    apply_palette(ink);
    begin_object_edit(std::move(ink),false);
}

void Window::refresh_pixels(RECT area,const Patch* patch,const StrokeDamage* damage) {
    bool merge=false;
    if(auto direct=direct_composite(doc_)) image_=std::move(direct);
    else if(image_.use_count()>(cloneMergedImage_==image_?2:1)) {
        // A display source can still belong to a hidden layer or history.
        // Painting must not write the merged pixels into that source.
        if(auto source=display_source(doc_)) image_=std::move(source);
        else image_=composite(doc_);
    } else merge=true;

    // A thin diagonal spans most of the canvas but its undo tiles cover
    // only the stroke. Avoid a full composite and a full texture upload.
    const size_t count=size_t(area.right-area.left)*(area.bottom-area.top);
    if(damage||(patch&&count>=65536&&patch->bytes()&&patch->bytes()<count*sizeof(Pixel)/2)) {
        const auto refresh=[&](RECT tile) {
            if(merge) compose_region(doc_,*image_,tile);
            canvas_.patch(tile);
        };
        if(damage) damage->for_each_area(refresh);
        else patch->for_each_area(refresh);
    } else {
        if(merge) compose_region(doc_,*image_,area);
        canvas_.patch(area);
    }
    if(partial_stroke()&&!IsRectEmpty(&area)) {
        auto dirty=brush_damage(*image_,image_rect(),area);
        if(mask_) {
            const auto outline=selection_dirty();
            UnionRect(&dirty,&dirty,&outline);
        }
        InvalidateRect(view_,&dirty,FALSE);
    } else redraw();
}

void Window::selection_change(SelectionOp op) {
    if(auto simple=simple_selection(doc_.bounds(),mask_,op)) {
        if(record_selection(label(op.shape),describe_selection(op),std::move(*simple),op.shape==Shape::clear)) {
            redraw();
            update(true,false);
        }
        return;
    }
    auto job=std::make_unique<Job>(Job::Type::selection);
    job->doc=doc_;
    job->image=image_;
    job->selection=mask_;
    job->select=std::move(op);
    start(std::move(job),L"선택 영역 계산 중…");
}

bool Window::record_selection(const wchar_t* title,std::wstring command,SelectionPtr next,bool remember) {
    if(mask_==next||(mask_&&next&&mask_->mask.empty()&&next->mask.empty()&&
        EqualRect(&mask_->bounds,&next->bounds))) return false;
    Entry entry;
    entry.title=title;
    entry.selection=mask_;
    entry.swapSelection=true;
    if(remember) entry.deselected=deselected_;
    push(std::move(entry),with_layer(std::move(command)),false);
    if(remember) deselected_=mask_;
    mask_=std::move(next);
    return true;
}

void Window::move_by(POINT delta) {
    if((!delta.x && !delta.y) || (!doc_.current().image && !doc_.current().vector) ||
        !doc_.current().visible) {redraw();return;}
    if(!can_edit_layer()) return;
    auto job=std::make_unique<Job>(Job::Type::move);
    job->doc=doc_;
    job->selection=mask_;
    job->delta=delta;
    pendingMove_=delta;
    try {start(std::move(job),L"픽셀 이동 중…");}
    catch(...) {pendingMove_.reset();throw;}
}

void Window::nudge(POINT delta) {
    const auto frame=transform_frame();
    nudging_=true;
    try {
        if(!IsRectEmpty(&frame.bounds)&&(frame.object||borderOnly_||(!doc_.current().vector&&doc_.current().visible))) {
            TransformDrag drag;
            drag.frame=frame;
            drag.borderOnly=!frame.object&&borderOnly_;
            drag.result={1,0,0,1,float(delta.x),float(delta.y)};
            commit_transform(drag);
        } else if(tool_==Mode::move) move_by(delta);
    } catch(...) {
        nudging_=false;
        queuedNudges_.clear();
        throw;
    }
    nudging_=busy_;
    if(!nudging_) queuedNudges_.clear();
}

bool Window::translate_selection(POINT delta) {
    const auto& layer=doc_.current();
    if(!mask_||layer.vector||!layer.visible) return false;
    const auto bounds=mask_->bounds;
    auto moved=bounds;
    const auto canvas=doc_.bounds();
    OffsetRect(&moved,delta.x,delta.y);
    // A clipped move must retain the source in the document, beyond the undo patch.
    if(moved.left<0||moved.top<0||moved.right>canvas.right||moved.bottom>canvas.bottom) return false;
    RECT affected{};
    UnionRect(&affected,&bounds,&moved);
    if(size_t(affected.right-affected.left)*(affected.bottom-affected.top)>128u*1024u) return false;

    auto next=shift_selection(canvas,mask_.get(),delta);
    const Affine matrix{1,0,0,1,float(delta.x),float(delta.y)};
    auto command=with_layer((qualitySelection_?L"pixels-quality:":L"pixels-transform:")+describe_affine(matrix));
    Entry entry;
    entry.title=L"선택 픽셀 변형";
    entry.selection=mask_;
    entry.swapSelection=true;
    auto& patch=entry.pixels.emplace();
    patch.layer=doc_.active;
    patch.content=layer.content;
    const auto area=move_selection_pixels(doc_,*mask_,delta,patch.pixels);
    const bool changed=!IsRectEmpty(&area);
    if(!changed) entry.pixels.reset();
    push(std::move(entry),std::move(command),changed);
    mask_=std::move(next);
    if(changed) {
        refresh_pixels(area);
        update_thumbnail(doc_.active);
    } else redraw();
    update(true,false);
    return true;
}

void Window::layer_change(LayerChange change) {
    auto job=std::make_unique<Job>(Job::Type::layer);
    job->doc=doc_;
    job->layer=std::move(change);
    if(selection_layer_action(job->layer.action)||job->layer.action==LayerAction::align) job->selection=mask_;
    job->image=image_;
    // These changes only edit flags on the private document. Dispatch pixel work only.
    if(job->layer.action==LayerAction::visible||job->layer.action==LayerAction::lock) {
        job->performed=change_layer(job->doc,job->layer);
        if(job->performed&&job->layer.action==LayerAction::visible&&doc_.layers.size()>1) {
            const auto& layer=job->doc.current();
            const auto bounds=job->doc.bounds();
            if(!layer.visible&&!layer.effective_mask()&&EqualRect(&layer.content,&bounds)) {
                if(auto source=display_source(job->doc)) {
                    job->image=std::move(source);
                    job->visibilityArea=bounds;
                }
            }
            if(retiredComposite_&&cursor_>dropped_) {
                const auto& prior=entries_[cursor_-dropped_-1];
                if(prior.visibilityToggle&&prior.revision==retiredRevision_&&prior.other&&
                   prior.other->active==doc_.active&&prior.other->current().visible==layer.visible) {
                    KillTimer(handle,compositeReleaseTimer);
                    job->image=std::move(retiredComposite_);
                    job->visibilityArea=prior.visibilityArea;
                }
            }
            if(job->image!=image_) {
                job->localVisibility=job->directVisibility=true;
                yield_recovery();
                completed(std::move(job));
                return;
            }
        }
        if(!job->performed) {
            yield_recovery();
            completed(std::move(job));
            return;
        }
    }
    start(std::move(job),L"레이어 처리 중…");
}

void Window::import_layers(std::vector<Path> paths) {
    if(paths.empty()||!image_||busy_||editing_options()) return;
    if(paths.size()>layerLimit-doc_.layers.size()) {
        note_=L"레이어를 64개까지 만들 수 있습니다.";
        update();
        return;
    }
    pointer_up();
    if(busy_) return;
    auto job=std::make_unique<Job>(Job::Type::layer);
    job->doc=doc_;
    job->layer.action=LayerAction::import;
    job->imports=std::move(paths);
    start(std::move(job),L"이미지를 레이어로 가져오는 중…");
}

void Window::handle_drop(HDROP drop,bool intoLayers) {
    yield_recovery();
    struct DropGuard { HDROP value; ~DropGuard() {DragFinish(value);} } guard{drop};
    if(busy_||editing_options()) return;
    const UINT count=DragQueryFileW(drop,UINT(-1),nullptr,0);
    if(!count) return;
    const bool import=intoLayers&&image_;
    if(import&&count>layerLimit-doc_.layers.size()) {
        note_=L"레이어를 64개까지 만들 수 있습니다.";
        update();
        return;
    }
    const UINT wanted=import?count:1;
    std::vector<Path> paths;
    paths.reserve(wanted);
    for(UINT i=0;i<wanted;++i) {
        const UINT length=DragQueryFileW(drop,i,nullptr,0);
        if(!length) return;
        std::wstring name(size_t(length)+1,L'\0');
        if(DragQueryFileW(drop,i,name.data(),length+1)!=length) return;
        name.resize(length);
        paths.emplace_back(std::move(name));
    }
    if(import) import_layers(std::move(paths));
    else open_path(std::move(paths.front()));
}

void Window::refresh_zoom() {
    follow_picker();
    // Apply every wheel delta to the viewport, but submit at most one redraw
    // per clock tick during bursts. The first isolated input is immediate.
    const auto now=GetTickCount64();
    if(now==lastZoomFrame_&&(zoomPending_||
       (zoomPending_=SetTimer(handle,zoomFrameTimer,USER_TIMER_MINIMUM,nullptr)!=0))) return;
    if(zoomPending_) {
        KillTimer(handle,zoomFrameTimer);
        zoomPending_=false;
    }
    lastZoomFrame_=now;
    // Only panels attached to image coordinates move when zoom changes.
    if(tool_==Mode::crop||tool_==Mode::object||draftDocument_) layout_options();
    redraw();
    invalidate_status();
    SetTimer(handle,zoomNameTimer,100,nullptr);
}

void Window::zoom_at(double value, POINT position) {
    if (!image_) return;
    auto a = image_rect();
    const auto x = double(position.x-a.left)/(a.right-a.left);
    const auto y = double(position.y-a.top)/(a.bottom-a.top);
    fit_ = false;
    zoom_=std::clamp(value,minZoom,maxZoom);
    a = image_rect();
    panOffset_.x += position.x - (a.left+LONG(std::round(x*(a.right-a.left))));
    panOffset_.y += position.y - (a.top+LONG(std::round(y*(a.bottom-a.top))));
    refresh_zoom();
}

RECT Window::zoom_selection_bounds() const {
    if(!image_) return {};
    if(tool_==Mode::object&&objectSelected_&&doc_.current().vector&&doc_.current().visible)
        return layer_selection_bounds(doc_);
    return mask_?mask_->bounds:RECT{};
}

void Window::open_path(Path path) {
    if(editing_options()||busy_) return;
    pointer_up();
    if(busy_) return;
    path=std::filesystem::absolute(path).lexically_normal();
    for(size_t i=0;i<tabs_.size();++i) {
        const auto& current=i==activeTab_?path_:tabs_[i].path;
        if(!current.empty()&&CompareStringOrdinal(current.c_str(),-1,path.c_str(),-1,TRUE)==CSTR_EQUAL) {
            switch_tab(i);
            return;
        }
    }
    auto job=std::make_unique<Job>(Job::Type::open);
    job->path=std::move(path);
    if(is_show(job->path)) {
        job->playback=std::make_shared<Playback>();
        job->playback->path=job->path;
    }
    start(std::move(job),L"이미지 여는 중…");
}
void Window::save_to(bool choose,bool closeAfter,SaveTarget target) {
    if (!image_ || busy_) return;
    if(saves_selection(target)&&!mask_) return;
    const auto& active=doc_.current();
    if((target==SaveTarget::mask&&!active.mask)||(target==SaveTarget::layerSelection&&!active.image)) return;
    auto job = std::make_unique<Job>(Job::Type::save);
    job->saveTarget=target;
    const bool exportOnly=target!=SaveTarget::document;
    const bool project=!exportOnly && (choose || path_.empty() || is_project(path_) || needs_project(doc_));
    if (choose || exportOnly || path_.empty() || (project && !is_project(path_))) {
        Apartment com(COINIT_APARTMENTTHREADED);
        const auto parent = path_.empty() ? source_.parent_path() : path_.parent_path();
        auto name=path_.empty()?(source_.empty()?std::wstring(L"이미지"):source_.stem().wstring()):path_.stem().wstring();
        if(target==SaveTarget::mask) name+=L"-mask";
        else if(target==SaveTarget::layerSelection) name+=L"-layer-selection";
        else if(target==SaveTarget::selection) name+=L"-selection";
        else if(path_.empty()&&!source_.empty()) name+=L"-edited";
        const HRESULT hr = ui::choose_save_file(handle,project?projectConfig:raster_save_config(target),parent,name.c_str(),job->output);
        if (hr == S_FALSE) return;
        if (FAILED(hr)) throw std::runtime_error("Save dialog failed");
    } else {
        job->output = {path_,DWORD(project?Format::project:format_of(path_)),true,{}};
    }
    if(project) job->doc=doc_;
    else if(target==SaveTarget::layerSelection) job->doc={doc_.width,doc_.height,{active},0};
    else if(target==SaveTarget::mask) job->image=active.mask;
    else job->image=image_;
    if(saves_selection(target)) job->selection=mask_;
    if(Format(job->output.format)==Format::jpeg) {
        job->jpeg.quality=int(job->output.value(jpegQualityOption,defaultJpegQuality));
        switch(job->output.value(jpegBackgroundOption,jpegWhite)) {
        case jpegBlack: job->jpeg.background=0;break;
        case jpegInside: job->jpeg.background=inside()&0xffffffu;break;
        case jpegOutside: job->jpeg.background=outside()&0xffffffu;break;
        }
    }
    job->closeAfter = closeAfter;

    start(std::move(job),exportOnly?L"이미지 내보내는 중…":L"이미지 저장 중…");
}

void Window::set_mask_view(bool shown) {
    if(viewingMask_==shown) return;
    viewingMask_=shown;
    note_.clear();
    if(shown) SetFocus(view_);
    canvas_.reset();
    layout_options();
    update();
    redraw();
}

void Window::export_with_preview() {
    const auto preset=choose_export(handle,theme_,image_);
    if(!preset) return;
    Apartment com(COINIT_APARTMENTTHREADED);
    auto format=formats[unsigned(preset->format)-1];
    format.options={};
    const ui::SaveDialogConfig config{std::span(&format,1),profile,L"미리 본 이미지 내보내기"};
    const auto& path=path_.empty()?source_:path_;
    const auto name=path.empty()?std::wstring(L"이미지"):path.stem().wstring();
    auto job=std::make_unique<Job>(Job::Type::save);
    const auto result=ui::choose_save_file(handle,config,path.parent_path(),name.c_str(),job->output);
    if(result==S_FALSE) return;
    if(FAILED(result)) throw std::runtime_error("Export dialog failed");
    job->saveTarget=SaveTarget::composite;
    job->image=image_;
    job->exportSize={preset->width,preset->height};
    job->jpeg.quality=preset->quality;
    start(std::move(job),L"이미지 내보내는 중…");
}

void Window::import_mask(bool alpha) {
    if(busy_||!can_edit_layer()) return;
    Apartment com(COINIT_APARTMENTTHREADED);
    Path file;
    const auto title=alpha?L"알파로 마스크 가져오기":L"밝기로 마스크 가져오기";
    const auto status=ui::choose_open_file(handle,openId,file,title,L"이미지 파일",rasterPattern);
    if(status==S_FALSE) return;
    if(FAILED(status)) throw std::runtime_error("Mask open dialog failed");
    auto job=std::make_unique<Job>(Job::Type::mask);
    job->doc=doc_;
    job->recipeCommand=(alpha?L"mask-import:alpha:":L"mask-import:luma:")+file.wstring();
    set_mask_view(false);
    start(std::move(job),L"마스크 가져오는 중…");
}

void Window::start(std::unique_ptr<Job> job,const wchar_t* status) {
    yield_recovery();
    const bool localPaint=(job->type==Job::Type::draw&&job->vector==Job::Vector::none)||
        (job->type==Job::Type::transform&&is_layer_adjustment(job->operation.kind));
    // A private composite can receive a completed patch without changing any document layer.
    const bool visibility=job->type==Job::Type::layer&&doc_.layers.size()>1&&
        (job->layer.action==LayerAction::visible||job->layer.action==LayerAction::properties);
    if((visibility||(localPaint&&job->selection))&&image_&&
       image_.use_count()==(job->image==image_?2:1)&&!direct_composite(doc_)) {
        if(visibility) {
            job->localVisibility=true;
            // Reuse only the immediately preceding toggle of this layer.
            // Painting can mutate a mask in place between history entries.
            if(cursor_>dropped_) {
                const auto& previous=entries_[cursor_-dropped_-1];
                if(previous.visibilityArea&&previous.other&&
                   previous.other->layers[doc_.active].visible!=doc_.current().visible)
                    job->visibilityArea=previous.visibilityArea;
            }
        } else job->limit_composite(job->selection->bounds);
    }
    if(retiredComposite_) {
        if(job->localVisibility) {
            KillTimer(handle,compositeReleaseTimer);
            job->spareComposite=std::move(retiredComposite_);
        } else release_composite();
    }
    job->owner = handle;
    busy_ = true;
    note_ = status;
    opening_=job->type==Job::Type::open&&!job->playback;
    if(opening_||job->type==Job::Type::save||job->type==Job::Type::batch||job->type==Job::Type::transform) {
        job->stop=taskStop_.emplace().get_token();
        note_+=L" · Esc 취소";
    }
    playback=job->playback;
    const bool saving=job->type==Job::Type::save;
    auto* raw = job.release();
    if (!TrySubmitThreadpoolCallback(run_job,raw,nullptr)) {
        delete raw;
        if(applyingLayer_) {applyingLayer_.reset();canvas_.reset();redraw();}
        playback.reset();
        opening_=false;
        taskStop_.reset();
        busy_ = false;
        note_.clear();
        throw std::runtime_error("Could not start image task");
    }
    update();
    if(!saving) redraw();
#ifdef FW3_EDIT_MEASURE
    measure_apply(handle,L"FW3.Measure.Title");
#endif
}

void Window::clipboard_command(int id,std::optional<ClipboardVersion> expected) {
    if(clipboard_paste(id)) {
        const bool atOrigin=id==pasteInPlace;
        if(atOrigin&&!image_) return;
        auto job=std::make_unique<Job>(Job::Type::paste);
        job->clipboardRevision=expected?*expected:clipboard_version();
        job->newDocumentFromPaste=!image_||id==pasteNew;
        job->imageObject=id==pasteObject;
        job->pasteAtOrigin=atOrigin;
        job->selection=mask_;
        job->doc=doc_;
        start(std::move(job),L"이미지 붙여넣는 중…");
        return;
    }
    if(!image_||(id==cutPixels&&!can_edit_pixels())) return;
    if(id!=copyMerged&&!doc_.current().image) return;
    auto job=std::make_unique<Job>(Job::Type::copy);
    job->clipboardRevision=clipboard_version();
    job->cutAfterCopy=id==cutPixels;
    job->selection=mask_;
    if(id==copyMerged) job->image=image_;
    else job->doc=doc_;
    copyPending_=true;
    try {start(std::move(job),L"복사할 픽셀을 준비하는 중…");}
    catch(...) {copyPending_=false;throw;}
}

void Window::batch_command() {
    begin_options(OptionMode::batch);
}

static void remove_recovery_files(Path& current,std::deque<Path>& versions) {
    std::error_code ec;
    if(!current.empty()) std::filesystem::remove(current,ec);
    current.clear();
    for(const auto& path:versions) std::filesystem::remove(path,ec);
    versions.clear();
}

void Window::clear_recovery() {
    remove_recovery_files(recoveryPath_,recoveryVersions_);
    recoveryRevision_.reset();
    if(activeTab_<tabs_.size()) tabs_[activeTab_].checkpointAt=0;
}

void Window::schedule_recovery(UINT overdueDelay) {
    // A single timer covers all tabs. A running writer schedules the next
    // deadline on completion, including after cancellation.
    if(recovery_) return;
    const auto now=GetTickCount64();
    ULONGLONG next=0;
    for(size_t i=0;i<tabs_.size();++i) {
        const auto& tab=tabs_[i];
        const bool active=i==activeTab_;
        const auto revision=active?revision_:tab.revision;
        ULONGLONG due;
        if((active?saved_:tab.saved)==revision) {
            if((active?recoveryPath_:tab.recoveryPath).empty()) continue;
            due=now+1000; // Discard obsolete recovery files outside the undo handler.
        } else {
            if((active?recoveryRevision_:tab.recoveryRevision)==revision) continue;
            due=(active?changedAt_:tab.changedAt)+recoveryDelay;
            if(active&&tab.checkpointAt) due=std::min(due,tab.checkpointAt);
        }
        if(!next||due<next) next=due;
    }
    if(!next) {
        if(recoveryWake_) KillTimer(handle,recoveryTimer);
        recoveryWake_=0;
        return;
    }
    if(recoveryWake_&&recoveryWake_<=next) return;
    const auto delay=next>now?UINT(next-now):overdueDelay;
    recoveryWake_=SetTimer(handle,recoveryTimer,delay,nullptr)?now+delay:0;
}

void Window::recovery_tick() {
    if(!image_||busy_||recovery_||closePending_) return;
    if(!IsWindowEnabled(handle)) return;
    const auto now=GetTickCount64();
    const bool idle=!editing_options()&&!painting_&&!choosing_&&!drawingShape_&&!panning_&&!moving_&&
        !groupMoving_&&!groupChoosing_&&transforming_.handle==noHandle;
    if(idle&&!dirty()) clear_recovery();
    size_t target=tabs_.size();
    ULONGLONG oldest=now;
    const auto due=tabs_[activeTab_].checkpointAt;
    const bool checkpoint=due&&now>=due;
    if(idle&&dirty()&&recoveryRevision_!=revision_&&(checkpoint||now-changedAt_>=recoveryDelay)) {
        target=activeTab_;
        oldest=changedAt_;
    }
    for(size_t i=0;i<tabs_.size();++i) {
        if(i==activeTab_) continue;
        auto& tab=tabs_[i];
        if(tab.saved==tab.revision) {
            if(!tab.recoveryPath.empty()) remove_recovery_files(tab.recoveryPath,tab.recoveryVersions);
            tab.recoveryRevision.reset();
            continue;
        }
        if(tab.recoveryRevision==tab.revision||now-tab.changedAt<recoveryDelay) continue;
        if(tab.changedAt<oldest) {target=i;oldest=tab.changedAt;}
    }
    if(target==tabs_.size()) return;
    auto job=std::make_unique<Job>(Job::Type::recovery);
    auto gate=job->recovery=std::make_shared<RecoveryRead>();
    auto& tab=tabs_[target];
    if(target!=activeTab_) {
        job->path=recovery_asset(tab.path.empty()?tab.source:tab.path);
        job->doc=tab.document;
    } else {
        job->path=recovery_asset(path_.empty()?source_:path_);
        job->doc=doc_;
        job->checkpointRevision=revision_;
        if(checkpoint&&!editingMask_) gate->protectedLayer=doc_.current().image.get();
    }
    job->owner=handle;
    auto* raw=job.release();
    if(!TrySubmitThreadpoolCallback(run_job,raw,nullptr)) {delete raw;return;}
    tab.writer=recovery_=std::move(gate);
    if(target==activeTab_&&checkpoint) tab.checkpointAt=now+5000;
    busy_=target==activeTab_;
}

void Window::restore_latest(bool automatic) {
    auto candidates=recovery_candidates(data_folder(L"복구",false));
    if(candidates.empty()) {
        if(!automatic) {note_=L"열 수 있는 복구본이 없습니다.";update();}
        return;
    }
    if(automatic) {
        if(MessageBoxW(handle,L"저장되지 않은 편집의 복구본이 있습니다. 최신 복구본을 여시겠습니까?",
                       profile,MB_YESNO|MB_ICONQUESTION)!=IDYES) return;
    } else {
        const auto chosen=choose_recovery(handle,theme_,std::move(candidates));
        if(!chosen) return;
        candidates={*chosen};
    }
    auto job=std::make_unique<Job>(Job::Type::open);
    job->recoveryCandidates=std::move(candidates);
    job->restoring=true;
    start(std::move(job),L"복구본 여는 중…");
}

void Window::completed(std::unique_ptr<Job> job,bool keepPreviewTiles) {
    if(job->optionRevision&&taskStop_&&job->stop==taskStop_->get_token()) {
        job->optionRevision=0;
        optionRunning_=false;
    }
    if(job->optionRevision) {
        optionStop_.reset();
        optionRunning_=false;
        if(options_&&job->optionRevision==optionRevision_) {
            if(job->error.empty()) {
                if(options_->mode==OptionMode::batch) {
                    const auto count=job->batch.previews.size();
                    note_=count?L"일괄 적용 미리보기 1 / "+std::to_wstring(count):L"미리 볼 이미지가 없습니다.";
                    if(job->batch.failed) note_+=L" · "+job->batch.firstFailed.wstring()+L" 처리 실패";
                } else if(options_->mode==OptionMode::colorToAlpha) note_=colorToAlphaHint;
                else if(options_->mode==OptionMode::vignette) note_=vignetteHint;
                else note_=std::wstring(optionTitles[unsigned(options_->mode)])+L" · Ctrl+Enter 적용 · Esc 취소";
                if(job->type!=Job::Type::selection) {
                    const auto* previous=optionResult_?optionResult_->image.get():image_.get();
                    if(compare_option(options_->mode)) {
                        if(previous!=job->image.get()&&IsDlgButtonChecked(optionsPane_,ID_ADJUST_ORIGINAL)!=BST_CHECKED)
                            canvas_.patch(comparison_bounds());
                    } else if(options_->mode==OptionMode::layer) {
                        // Invalidate both extents, including the return to the original value.
                        for(const Job* value:{optionResult_.get(),job.get()}) {
                            if(!value||value->image==image_) continue;
                            canvas_.patch(IsRectEmpty(&value->compositeArea)?image_->bounds():value->compositeArea);
                        }
                        if(optionResult_) options_->recycle(optionResult_->image);
                    } else if(previous!=job->image.get()||options_->mode==OptionMode::batch) {
                        if(previous&&job->image&&options_->mode!=OptionMode::batch&&
                           previous->width==job->image->width&&previous->height==job->image->height)
                            canvas_.patch(job->image->bounds());
                        else canvas_.reset();
                    }
                }
#ifdef FW3_EDIT_MEASURE
                if(job->type==Job::Type::layer) {
                    const auto report=[&](const wchar_t* key,auto elapsed) {
                        const auto us=std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count();
                        SetPropW(handle,key,HANDLE(UINT_PTR(us+1)));
                    };
                    report(L"FW3.Measure.Queue",layerLaunch_-layerInput_);
                    report(L"FW3.Measure.Retry",job->retryDelay);
                    report(L"FW3.Measure.Blend",job->blendEnd-job->blendStart);
                }
#endif
                optionResult_=std::move(job);
                redraw();
                if(options_->mode==OptionMode::layer) {
                    // A preview changes neither the document nor the available commands.
                    update_canvas_name();
                    invalidate_status();
                    return;
                }
#ifdef FW3_EDIT_MEASURE
                const auto& preview=*optionResult_;
                if(preview.type==Job::Type::transform&&preview.image) {
                    const auto& img=*preview.image;
                    SetPropW(handle,L"FW3.Measure.Center",HANDLE(UINT_PTR(img.row(img.height/2)[img.width/2])));
                    SetPropW(handle,L"FW3.Measure.Width",HANDLE(UINT_PTR(img.width)));
                    SetPropW(handle,L"FW3.Measure.Ready",HANDLE(UINT_PTR(preview.optionRevision)));
                }
#endif
            } else if(selection_option(options_->mode)) {
                note_=job->error=="Selection would become empty"?
                    (options_->mode==OptionMode::alpha||options_->mode==OptionMode::luma?
                     L"선택할 픽셀이 없습니다. 범위나 결합 방식을 바꾸세요.":
                     L"선택 영역이 비게 됩니다. 입력값을 줄이세요."):std::wstring(job->error.begin(),job->error.end());
                optionResult_=std::move(job);
                redraw();
            } else note_=std::wstring(job->error.begin(),job->error.end());
        } else if(options_) {
            if(job->localVisibility&&options_->mode==OptionMode::layer) {
                options_->recycle(job->spareComposite?job->spareComposite:job->image);
#ifdef FW3_EDIT_MEASURE
                retryStart_=PreviewClock::now();
#endif
                optionQueued_=SetTimer(handle,optionTimer,USER_TIMER_MINIMUM,nullptr)!=0;
                if(optionQueued_) return; // Nothing visible changed for this discarded preview.
            }
            if(!optionQueued_) launch_option_preview();
        }
        update();
        return;
    }
    if(job->type==Job::Type::recovery) {
        const auto owner=std::find_if(tabs_.begin(),tabs_.end(),[&](const Tab& tab){return tab.writer==job->recovery;});
        if(owner!=tabs_.end()) owner->writer.reset();
        recovery_.reset();
        if(job->recovery->cancelled||owner==tabs_.end()) {
            // The tab may have gone away and busy_ may belong to a newer edit.
            std::error_code ec;
            std::filesystem::remove(job->path,ec);
            schedule_recovery(1000);
            return;
        }
        const auto publish=[&](Path& current,std::deque<Path>& versions) {
            if(!current.empty()) versions.push_back(std::move(current));
            current=std::move(job->path);
            if(versions.size()>2) {
                std::error_code ec;
                std::filesystem::remove(versions.front(),ec);
                versions.pop_front();
            }
        };
        if(&*owner!=&tabs_[activeTab_]) {
            auto& tab=*owner;
            if(job->error.empty()) {
                publish(tab.recoveryPath,tab.recoveryVersions);
                tab.recoveryRevision=tab.revision;
                tab.checkpointAt=0;
            }
            else tab.changedAt=GetTickCount64();
        } else {
            busy_=false;
            if(job->error.empty()) {
                publish(recoveryPath_,recoveryVersions_);
                recoveryRevision_=job->checkpointRevision;
                owner->checkpointAt=revision_==recoveryRevision_?0:GetTickCount64()+checkpointInterval;
            } else {
                changedAt_=GetTickCount64();
                owner->checkpointAt=changedAt_+checkpointInterval;
            }
        }
        schedule_recovery();
        return;
    }
    if(job->type==Job::Type::freeTransform) pendingTransform_.reset();
    if(job->type==Job::Type::vectorGroup) groupPending_=false;
    if(job->type==Job::Type::move) pendingMove_.reset();
    if(job->type==Job::Type::draw) pendingGradient_.reset();
    if(job->recolor&&lastPaint_) lastPaint_->preview.reset();
    if(applyingLayer_&&job->type==Job::Type::layer) {
#ifdef FW3_EDIT_MEASURE
        const auto us=std::chrono::duration_cast<std::chrono::microseconds>(job->blendEnd-job->blendStart).count();
        SetPropW(handle,L"FW3.Measure.CommitBlend",HANDLE(UINT_PTR(us+1)));
#endif
        applyingLayer_.reset();
        if(job->error.empty()) keepPreviewTiles=true;
        else {canvas_.reset();redraw();}
    }
    const bool finishedNudge=nudging_;
    opening_=false;
    taskStop_.reset();
    busy_ = false;
    note_.clear();
    // A late Esc cannot undo a successful file replacement.
    if(job->type==Job::Type::save&&job->errorResult==E_ABORT&&job->stop.stop_requested()) {
        closePending_=closeAll_=false;
        note_=job->saveTarget==SaveTarget::document?saveCancelled:exportCancelled;
        schedule_recovery();
        update();
        return;
    }
    // Esc can arrive after the worker has queued its result. Do not publish
    // the private document or create an undo entry in that case.
    if((job->type==Job::Type::transform||job->type==Job::Type::open)&&job->stop.stop_requested()) {
        note_=job->type==Job::Type::open?openCancelled:transformCancelled;
        update();
        redraw();
        return;
    }
    if(job->playback) {
        playback.reset();
        if(job->playback->started) {fit_=true;panOffset_={};}
        canvasName_.clear();
        update_canvas_name();
        if(job->playback->cancel.stop_requested()||!job->error.empty()) {
            if(job->playback->started) finish_close_document();
            note_=job->error.empty()?L"":L"드로잉 쇼를 읽을 수 없습니다.";
        } else {
            if(!job->playback->started)
                reset_document(std::move(job->doc),std::move(job->image),job->path,0);
            else {
                doc_=std::move(job->doc);
                image_=std::move(job->image);
                canvas_.reset();
            }
            path_.clear();
            note_=L"드로잉 쇼 완료";
        }
        update(true);
        redraw();
        return;
    }
    if (!job->error.empty()) {
        if(copyPending_) queuedPaste_=0;
        if(finishedNudge) {
            nudging_=false;
            queuedNudges_.clear();
        }
        if(job->type==Job::Type::save) {
            closePending_=false;
            note_=job->saveTarget!=SaveTarget::document?L"내보내기 실패":L"저장 실패";
            update();
            const auto message=note_+L"\n\n"+job->output.path.wstring()+L"\n\n"+
                save_error_reason(job->errorResult,job->error);
            ui::show_save_error(handle,message.c_str());
            return;
        }
        if(job->restoring) note_=L"열 수 있는 복구본이 없습니다.";
        else if(job->type==Job::Type::selection&&(job->select.shape==Shape::alpha||job->select.shape==Shape::luma)&&
           job->error=="Selection would become empty")
            note_=L"선택할 불투명 픽셀이 없습니다.";
        else if(job->type==Job::Type::selection&&job->select.shape==Shape::layerBounds&&
            job->error=="The active layer has no bounds on the canvas")
            note_=L"캔버스 안에 선택할 레이어 영역이 없습니다.";
        else if(job->type==Job::Type::layer&&selection_layer_action(job->layer.action)&&
            job->error=="The selection contains no pixels on the active layer")
            note_=L"선택 영역에 픽셀이 없습니다.";
        else if(job->type==Job::Type::layer&&job->layer.action==LayerAction::align&&
            job->error=="The active layer has no content to align")
            note_=L"정렬할 레이어 내용이 없습니다.";
        else {
            note_=std::wstring(job->error.begin(),job->error.end());
            if(!job->imports.empty()&&!job->path.empty())
                note_=L"가져오지 못한 파일  "+job->path.filename().wstring()+L"  ·  "+note_;
        }
        update();
        redraw();
        return;
    }
    if(job->type==Job::Type::transform&&!job->performed) {
        if(job->operation.kind==Kind::trim) note_=L"잘라낼 투명 여백이 없습니다.";
        update();
        redraw();
        return;
    }
    if(job->pasteNotice) {
        note_=job->pasteNotice;
        update();
        redraw();
        return;
    }
    if(job->type==Job::Type::copy) {
        // Keep the queued paste only if the new payload became clipboard data.
        const int nextPaste=std::exchange(queuedPaste_,0);
        try {
            copiedClipboard_=job->clipboardPayload->publish(handle,job->clipboardRevision);
            if(copiedClipboard_) {
                note_=L"이미지를 클립보드로 복사했습니다.";
                if(job->cutAfterCopy) command(deletePixels,0);
                queuedPaste_=nextPaste;
                if(busy_) return;
            } else note_=L"클립보드가 바뀌어 복사를 중단했습니다.";
        } catch(...) {
            copyPending_=false;
            copiedClipboard_.reset();
            throw;
        }
        update();
        redraw();
        return;
    }
    switch (job->type) {
    case Job::Type::open:
        reset_document(std::move(job->doc),std::move(job->image),job->restoring?Path{}:job->path,0);
        if(job->restoring) {
            saved_.reset();
            auto claimed=recovery_asset();
            if(MoveFileW(job->path.c_str(),claimed.c_str())) {
                recoveryPath_=std::move(claimed);
                recoveryRevision_=revision_;
            } else mark_changed();
            note_=L"복구본을 열었습니다. 새 프로젝트로 저장할 수 있습니다.";
        }
        if (job->frames > 1) {
            sourceFrameCount_=job->frames;
            path_.clear();
            note_=L"첫 번째 프레임을 열었습니다 · 이미지 파일 삽입에서 다른 프레임 가져오기";
        }
        break;
    case Job::Type::make: {
        const NewImageDefaults last{DWORD(job->doc.width),DWORD(job->doc.height),job->background?0u:1u};
        (void)ui::write_setting_data(profile,newImageSetting,&last,sizeof(last));
        reset_document(std::move(job->doc),std::move(job->image),{},job->background);
        break;
    }
    case Job::Type::transform: case Job::Type::layer: case Job::Type::clear: case Job::Type::move:
    case Job::Type::draw: case Job::Type::freeTransform: case Job::Type::paste: case Job::Type::mask:
    case Job::Type::vectorGroup: {
        Entry entry;
        std::wstring command;
        if(job->type==Job::Type::vectorGroup) {
            entry.title=L"선택한 객체 편집";
            command=job->recipeCommand;
            objectGroup_=0;
            for(const auto index:job->groupResult) objectGroup_|=uint64_t{1}<<index;
        } else if(job->type==Job::Type::paste) {
            objectGroup_=0;
            if(job->newDocumentFromPaste) {
                auto blank=make_document(job->doc.width,job->doc.height,0);
                reset_document(blank,composite(blank),{},0);
            }
            entry.title=job->importObject?L"파일을 이미지 객체로 배치":
                job->imageObject?L"객체로 붙여넣기":job->pasteAtOrigin?L"원래 위치에 붙여넣기":
                job->newDocumentFromPaste?L"이미지 붙여넣기":L"레이어로 붙여넣기";
            command=job->recipeCommand;
            entry.swapSelection=true;
            entry.selection=mask_;
            tool_=job->imageObject?Mode::object:Mode::move;
            objectSelected_=job->imageObject;
            if(job->importObject) optionsHidden_=false;
            editingMask_=false;
        } else if(job->type==Job::Type::mask) {
            command=job->recipeCommand;
            const bool apply=command==L"mask-apply";
            entry.title=apply?L"마스크를 픽셀에 적용":
                command.starts_with(L"mask-from-selection:")?L"선택으로 마스크 만들기":
                command.starts_with(L"mask-feather:")?L"마스크 가장자리 부드럽게":
                command.starts_with(L"mask-import:")?L"이미지에서 마스크 가져오기":
                command.starts_with(L"mask-properties:")?L"마스크 속성":L"레이어 마스크";
            if(apply||command==L"mask-remove") editingMask_=false;
        } else if(job->type==Job::Type::layer) {
            objectGroup_=0;
            if(job->layer.action==LayerAction::align&&!job->performed) {
                note_=L"이미 지정한 위치에 있습니다.";
                break;
            }
            entry.title=job->layer.action==LayerAction::import&&job->layer.value>0?
                L"프레임 "+std::to_wstring(job->layer.value)+L" 가져오기":
                job->imports.size()>1?L"레이어 "+std::to_wstring(job->imports.size())+L"개 가져오기":
                label(job->layer.action);
            command=job->imports.empty()?describe_layer(job->layer):std::move(job->recipeCommand);
            if(tool_==Mode::object&&objectSelected_&&!doc_.current().vector&&mask_&&
               (job->doc.active!=doc_.active||!raster_object(job->doc,job->doc.active))) {
                entry.swapSelection=true;
                entry.selection=mask_;
                command+=L"\r\nselect-clear";
                objectSelected_=false;
            }
            if(job->layer.action==LayerAction::remove) objectSelected_=false;
            if(job->layer.action==LayerAction::lock&&job->layer.value) editingMask_=false;
            if(job->layer.action==LayerAction::flatten||job->layer.action==LayerAction::stamp||
                selection_layer_action(job->layer.action)||job->layer.action==LayerAction::import)
                editingMask_=objectSelected_=false;
        } else if(job->type==Job::Type::clear) {
            entry.title=L"선택 픽셀 지우기";
            command=L"clear-pixels";
        } else if(job->type==Job::Type::draw) {
            if(!job->performed) {note_=L"선택 영역에 그릴 픽셀이 없습니다.";break;}
            switch(job->ink.kind) {
            case InkKind::bucket: entry.title=L"영역 채우기";break;
            case InkKind::fill: entry.title=L"안 색으로 채우기";break;
            case InkKind::gradient: entry.title=L"그라데이션";break;
            case InkKind::pattern: entry.title=L"패턴 채우기";break;
            case InkKind::text: entry.title=L"텍스트 그리기";break;
            default: entry.title=L"도형 그리기";break;
            }
            if(job->vector==Job::Vector::none) command=describe_ink(job->ink);
            else {
                if(job->vector==Job::Vector::edit) entry.title=L"벡터 객체 편집";
                command=(job->vector==Job::Vector::create?L"vector-add:":L"vector-edit:")+describe_vector(job->ink);
            }
        } else if(job->type==Job::Type::freeTransform) {
            entry.title=job->duplicateObject?L"객체 복제 및 이동":
                job->objectTransform?L"객체 변형":job->borderOnly?L"선택 경계 변형":L"선택 픽셀 변형";
            command=(job->duplicateObject?L"vector-duplicate:":job->objectTransform?L"vector-transform:":
                job->borderOnly?L"bounds-transform:":
                job->quality?L"pixels-quality:":L"pixels-transform:")+describe_affine(job->affine);
            entry.swapSelection=!job->objectTransform;
            if(entry.swapSelection) entry.selection=mask_;
        } else if(job->type==Job::Type::move) {
            entry.title=doc_.current().vector?L"벡터 이동":mask_?L"선택 픽셀 이동":L"레이어 픽셀 이동";
            command=L"move:"+std::to_wstring(job->delta.x)+L","+std::to_wstring(job->delta.y);
            entry.swapSelection=!doc_.current().vector;
            if(entry.swapSelection) entry.selection=mask_;
        } else {
            entry.title=label(job->operation.kind);
            command=describe(job->operation);
            if(is_layer_adjustment(job->operation.kind)) lastEffect_=job->operation;
            else {
                entry.swapSelection=true;
                entry.selection=mask_;
            }
        }
        if((job->type==Job::Type::move||job->type==Job::Type::freeTransform)&&
           !doc_.current().vector&&job->doc.current().vector) {
            objectGroup_=0;
            objectSelected_=true;
            tool_=Mode::object;
        }
        entry.retained=snapshot_bytes(job->recolor?*entries_.back().other:doc_,job->doc);
        command=with_layer(std::move(command));
        entry.other.emplace(std::move(doc_));
        const bool geometry=entry.swapSelection;
        const bool resetReselect=geometry&&job->type==Job::Type::transform;
        if(resetReselect&&deselected_) entry.deselected=deselected_;
        const auto previousRevision=revision_;
        const bool replacedImage=image_!=job->image;
        UINT frameLifetime=750;
        if(job->type==Job::Type::layer) {
            entry.visibilityArea=job->visibilityArea;
            entry.visibilityToggle=job->layer.action==LayerAction::visible;
            // Follow the user's comparison cadence only for consecutive toggles
            // of the same layer. One-off changes and fast edits keep the short timeout.
            if(entry.visibilityToggle&&job->localVisibility&&cursor_>dropped_) {
                const auto& prior=entries_[cursor_-dropped_-1];
                if(prior.visibilityToggle&&prior.other&&prior.other->active==job->doc.active)
                    frameLifetime=comparison_lifetime();
            }
            entry.keepComposite=!replacedImage||!IsRectEmpty(&job->compositeArea);
        }
        if(job->recolor) {
            auto& original=entries_.back();
            historyBytes_=historyBytes_-original.retained+entry.retained;
            original.retained=entry.retained;
            operations_.back()=std::move(command);
            revision_=++serial_;
            mark_changed();
        } else push(std::move(entry),std::move(command),!job->borderOnly);
        if(job->type==Job::Type::draw&&(job->ink.kind==InkKind::bucket||
            job->ink.kind==InkKind::gradient||job->ink.kind==InkKind::pattern)) {
            lastPaint_=LastPaint{tool_,job->doc.active,paintSlot_,job->twoColors,job->ink,std::move(job->bucketRegion)};
        }
        if(resetReselect) deselected_.reset();
        doc_=std::move(job->doc);
        if(job->directVisibility) compare_frames(previousRevision,job->image,frameLifetime);
        else if(job->localVisibility&&replacedImage&&IsRectEmpty(&job->compositeArea))
            retire_composite(previousRevision,frameLifetime);
        job->publish_composite(image_);
        if(geometry) {
            cropArea_={};
            polygon_.points.clear();
            mask_=job->type==Job::Type::move||job->type==Job::Type::freeTransform||job->type==Job::Type::paste?
                std::move(job->selection):nullptr;
            if(fit_ && job->type==Job::Type::transform) panOffset_={};
        }
        if(!job->directVisibility&&!keepPreviewTiles&&!job->borderOnly&&(job->type!=Job::Type::layer||replacedImage)) {
            if(!IsRectEmpty(&job->compositeArea)) canvas_.patch(job->compositeArea);
            else if(mask_&&((job->type==Job::Type::transform&&is_layer_adjustment(job->operation.kind))||
                (job->type==Job::Type::draw&&job->vector==Job::Vector::none)))
                canvas_.patch(mask_->bounds);
            else canvas_.reset();
        }
        break;
    }
    case Job::Type::selection:
        if(!record_selection(label(job->select.shape),describe_selection(job->select),std::move(job->selection))) note_.clear();
        break;
    case Job::Type::compose:
        job->publish_composite(image_);
        if(IsRectEmpty(&job->compositeArea)) canvas_.reset();
        else canvas_.patch(job->compositeArea);
        break;
    case Job::Type::save:
        if(job->show) {
            (void)ui::remember_save_file(showConfig,job->output);
            note_=savedShow;
            break;
        }
        if(job->saveTarget!=SaveTarget::document) {
            (void)ui::remember_save_file(raster_save_config(job->saveTarget),job->output);
            note_=job->saveTarget==SaveTarget::mask?exportedMask:
                saves_selection(job->saveTarget)?exportedSelection:exportedImage;
            break;
        }
        path_ = job->output.path;
        saved_ = revision_;
        clear_recovery();
        schedule_recovery();
        if (source_.empty() || source_ != path_)
            (void)ui::remember_save_file(Format(job->output.format)==Format::project?projectConfig:exportConfig,job->output);
        if (cursor_ && !source_.empty() && CompareStringOrdinal(
                source_.c_str(),-1,path_.c_str(),-1,TRUE) == CSTR_EQUAL) sourceReplaced_ = true;
        note_ = savedDocument;
        if(job->closeAfter) {finish_close_document();return;}

        break;
    case Job::Type::batch:
        note_=(job->stop.stop_requested()?L"취소됨 · 완료 ":L"완료 ")+std::to_wstring(job->batch.completed)+L"개 · 실패 "+std::to_wstring(job->batch.failed)+L"개";
        if(job->batch.failed) {
            const auto& error=job->batch.error;
            note_+=L" · "+job->batch.firstFailed.wstring()+L" — "+
                (error=="Output already exists"?L"출력 파일이 이미 있습니다.":std::wstring(error.begin(),error.end()));
        }
        break;
    case Job::Type::recovery: break;
    }
    const bool changedHistory=job->type!=Job::Type::save&&job->type!=Job::Type::batch&&job->type!=Job::Type::compose;
    if(finishedNudge) {
        nudging_=false;
        if(job->type==Job::Type::freeTransform&&!job->objectTransform&&!mask_) queuedNudges_.clear();
        if(!queuedNudges_.empty()) {
            const auto delta=queuedNudges_.front();
            queuedNudges_.pop_front();
            nudge(delta);
        }
    }
    if(job->type!=Job::Type::save) redraw();
    update(changedHistory,job->type!=Job::Type::selection);
    if(job->type==Job::Type::draw&&job->performed&&lastPaint_) recolor_last();
}

void Window::swap_tab(Tab& tab) {
    release_composite();
    // An inactive document is read-only until it returns to the editor.
    if(tab.writer&&!tab.writer->cancelled) tab.writer->interrupt();
    lastPaint_.reset();
    using std::swap;
    swap(doc_,tab.document);swap(image_,tab.image);
    swap(path_,tab.path);swap(source_,tab.source);swap(sourceFrameCount_,tab.sourceFrames);
    swap(baseSize_,tab.baseSize);swap(baseColor_,tab.baseColor);
    swap(entries_,tab.history);swap(operations_,tab.operations);
    swap(mask_,tab.selection);swap(deselected_,tab.deselected);swap(lastEffect_,tab.lastEffect);
    swap(saved_,tab.saved);swap(dropped_,tab.dropped);swap(cursor_,tab.cursor);
    swap(revision_,tab.revision);swap(serial_,tab.serial);swap(historyBytes_,tab.historyBytes);
    swap(changedAt_,tab.changedAt);swap(recoveryPath_,tab.recoveryPath);swap(recoveryRevision_,tab.recoveryRevision);
    swap(recoveryVersions_,tab.recoveryVersions);
    swap(panOffset_,tab.pan);swap(zoom_,tab.zoom);swap(fit_,tab.fit);
    swap(sourceReplaced_,tab.sourceReplaced);swap(editingMask_,tab.editingMask);swap(viewingMask_,tab.viewingMask);
}

void Window::reset_tab_view() {
    schedule_recovery();
    historyNeedsReset_=true;
    pickerPoint_.reset();
    cloneSource_.reset();
    clonePicking_=false;
    cropArea_={};
    polygon_.points.clear();
    objectSelected_=false;
    objectGroup_=0;
    optionsHidden_=false;
    canvas_.reset();
}

void Window::switch_tab(size_t index) {
    if(index!=activeTab_) yield_recovery();
    if(index>=tabs_.size()||index==activeTab_||busy_||editing_options()||GetCapture()==view_) {
        if(!tabs_.empty()) tabsControl_.select(int(activeTab_));
        return;
    }
    swap_tab(tabs_[activeTab_]);
    activeTab_=index;
    swap_tab(tabs_[activeTab_]);
    tabsControl_.select(int(activeTab_));
    InvalidateRect(tabsControl_.window(),nullptr,FALSE);
    reset_tab_view();
    note_.clear();
    update(true);
    redraw();
    SetFocus(view_);
}

void Window::close_document(bool all) {
    closeAll_=all;
    if(editing_object()) finish_object_edit(false);
    if(options_) end_options(false);
    if(!busy_&&!optionRunning_) pointer_up();
    if(busy_||optionRunning_||(all&&recovery_)) {
        if(all) closePending_=true;
        return;
    }
    if(!image_||!dirty()) {finish_close_document();return;}
    const auto name=L"‘"+tabs_[activeTab_].title+L"’의 편집 내용을 저장하시겠습니까?";
    const auto answer=MessageBoxW(handle,name.c_str(),profile,MB_YESNOCANCEL|MB_ICONQUESTION);
    if(answer==IDYES) save_to(false,true);
    if(answer==IDNO) finish_close_document();
}

void Window::finish_close_document() {
    if(tabs_.empty()) {
        if(closeAll_) DestroyWindow(handle);
        return;
    }
    clear_recovery();
    {
        Tab closing;
        swap_tab(closing);
    }
    tabsControl_.erase(int(activeTab_));
    tabs_.erase(tabs_.begin()+activeTab_);
    if(tabs_.empty()&&closeAll_) {DestroyWindow(handle);return;}
    if(!tabs_.empty()) {
        activeTab_=std::min(activeTab_,tabs_.size()-1);
        swap_tab(tabs_[activeTab_]);
        tabsControl_.select(int(activeTab_));
    } else activeTab_=0;
    reset_tab_view();
    note_.clear();
    layout_workspace();
    update(true);
    redraw();
    SetFocus(view_);
    if(closeAll_) PostMessageW(handle,WM_CLOSE,0,0);
}

void Window::reset_document(Document doc,std::shared_ptr<Image> image,Path path,Pixel background) {
    release_composite();
    lastPaint_.reset();
    tabs_.emplace_back();
    if(!tabsControl_.insert(int(tabs_.size()-1),L"제목 없음")) {
        tabs_.pop_back();
        throw std::runtime_error("Insert document tab");
    }
    if(image_) swap_tab(tabs_[activeTab_]);
    activeTab_=tabs_.size()-1;
    tabsControl_.select(int(activeTab_));
    clear_recovery();
    editingMask_=viewingMask_=false;
    pickerPoint_.reset();
    cloneSource_.reset();
    clonePicking_=false;
    changedAt_=GetTickCount64();
    doc_=std::move(doc);
    image_ = std::move(image);
    source_ = path;
    sourceFrameCount_=0;
    if (!path.empty()) {
        path_ = std::move(path);
        try { if(!is_project(path_)) (void)format_of(path_); }
        catch (const std::invalid_argument&) { path_.clear(); }
    } else path_.clear();
    baseSize_ = {image_->width,image_->height};
    baseColor_ = background;
    entries_.clear();
    historyBytes_=0;
    historyNeedsReset_=true;
    operations_.clear();
    cursor_ = dropped_ = revision_ = serial_ = 0;
    saved_ = 0;
    sourceReplaced_ = false;
    mask_.reset();
    deselected_.reset();
    panOffset_ = {};
    fit_ = true;
    reset_tab_view();
    layout_workspace();
}

std::wstring Window::with_layer(std::wstring command) const {
    if(doc_.layers.size()==1 && !is_project(source_)) return command;
    return L"layer-select:"+std::to_wstring(doc_.active+1)+L"\r\n"+command;
}

void Window::push(Entry entry,std::wstring command,bool content) {
    lastPaint_.reset();
    note_.clear();
    while(entries_.size()>cursor_-dropped_) {
        historyNeedsReset_=true;
        historyBytes_-=entries_.back().bytes();
        entries_.pop_back();
    }
    operations_.resize(cursor_);
    operations_.push_back(std::move(command));
    entry.revision=revision_;
    entries_.push_back(std::move(entry));
    historyBytes_+=entries_.back().bytes();
    if(content) {revision_=++serial_;mark_changed();}
    ++cursor_;
    while(entries_.size()>1&&(historyBytes_>undoBudget||entries_.size()>undoSteps)) {
        historyBytes_-=entries_.front().bytes();
        entries_.pop_front();
        ++dropped_;
    }
}

void Window::travel(size_t goal) {
    lastPaint_.reset();
    if (!image_ || busy_ || goal < dropped_ || goal > operations_.size() || goal == cursor_) return;
    objectGroup_=0;
    cropArea_={};
    polygon_.points.clear();
    RECT pixels{};
    bool recompose=false,rebuildLayers=false,visibilityChanged=false;
    std::array<bool,layerLimit> changedThumbnails{};
    const auto previousRevision=revision_;
    const auto previousLayer=doc_.active;
    // A longer history jump can modify pixels in place, even when the
    // destination has the same image pointer. Only compare one visibility step.
    const bool single=goal+1==cursor_||cursor_+1==goal;
    const Patch* patch=nullptr;
    const bool compare=single&&
        entries_[std::min(goal,cursor_)-dropped_].visibilityToggle;
    const UINT lifetime=compare?comparison_lifetime():750;
    while (cursor_ != goal) {
        auto& entry = entries_[(goal < cursor_ ? --cursor_ : cursor_++)-dropped_];
        std::swap(revision_,entry.revision);
        if(entry.swapSelection||entry.deselected) {
            const size_t previous=entry.selection_bytes();
            if(entry.swapSelection) mask_.swap(entry.selection);
            if(entry.selectionLayer) std::swap(doc_.active,*entry.selectionLayer);
            if(entry.deselected) deselected_.swap(*entry.deselected);
            historyBytes_=historyBytes_-previous+entry.selection_bytes();
        }
        if (entry.other) {
            std::swap(doc_,*entry.other);
            rebuildLayers=true;
            recompose|=!entry.keepComposite;
            if(entry.keepComposite&&entry.visibilityArea&&!IsRectEmpty(&*entry.visibilityArea)) {
                visibilityChanged=true;
                UnionRect(&pixels,&pixels,&*entry.visibilityArea);
            }
            if(entry.pixels) {
                doc_.active=entry.pixels->layer;
                if(entry.keepComposite) UnionRect(&pixels,&pixels,&entry.pixels->content);
            }
        } else if(entry.pixels) {
            doc_.active=entry.pixels->layer;
            changedThumbnails[doc_.active]=true;
            const auto part=entry.pixels->swap(doc_);
            if(single) patch=&entry.pixels->pixels;
            UnionRect(&pixels,&pixels,&part);
        }
    }
    mark_changed();
    if(doc_.active!=previousLayer||!doc_.current().mask||doc_.current().locked) editingMask_=false;
    if(tool_==Mode::object) objectSelected_=bool(doc_.current().vector)||(mask_&&raster_object(doc_,doc_.active));
    note_.clear();
    // A history jump may span many disjoint patches. Keep large recompositions off the UI thread.
    const bool backgroundPatch=visibilityChanged&&
        (image_.use_count()!=1||size_t(pixels.right-pixels.left)*(pixels.bottom-pixels.top)>1024u*1024u);
    // Revisions are unique within a tab. Cross-tab and document resets
    // discard the old buffer, and its timer bounds the idle working set.
    if(recompose) {
        std::shared_ptr<Image> restored;
        if(retiredComposite_&&retiredRevision_==revision_&&
           retiredComposite_->width==doc_.width&&retiredComposite_->height==doc_.height) {
            KillTimer(handle,compositeReleaseTimer);
            restored=std::move(retiredComposite_);
        } else if(doc_.layers.size()>1) restored=display_source(doc_);
        if(restored) {
            if(compare) compare_frames(previousRevision,restored,lifetime);
            else {
                retire_composite(previousRevision);
                canvas_.reset();
            }
            image_=std::move(restored);
            redraw();
            update(true);
            return;
        }
    }
    if((recompose||backgroundPatch)&&doc_.layers.size()>1) {
        auto job=std::make_unique<Job>(Job::Type::compose);
        job->doc=doc_;
        if(!recompose&&image_.use_count()==1) job->limit_composite(pixels);
        update_layers(true);
        start(std::move(job),L"레이어 합성 중…");
        return;
    }
    if(recompose) {
        image_=composite(doc_);
        canvas_.reset();
    } else if(!IsRectEmpty(&pixels)) refresh_pixels(pixels,patch);
    redraw();
    if(rebuildLayers) update_layers(true);
    else for(size_t i=0;i<doc_.layers.size();++i)
        if(changedThumbnails[i]) update_thumbnail(i);
    update();
}

void Window::copy_recipe() {
    if (!image_ || cursor_ == 0) return;
    wchar_t module[32768]{};
    const auto countRead = GetModuleFileNameW(nullptr,module,DWORD(std::size(module)));
    const Path cli = countRead && countRead < std::size(module) ?
        Path(module).parent_path()/L"fw3imgedit.exe" : Path(L"fw3imgedit.exe");
    const auto extension=needs_project(doc_)||is_project(source_)?L".fw3edit":L".png";
    const auto output = (source_.empty() ? Path(std::wstring(L"edited")+extension) :
        source_.parent_path()/(source_.stem().wstring()+L"-edited"+extension)).wstring();
    auto script = std::wstring(L"& {\r\n$OutputEncoding = [Text.UTF8Encoding]::new($false)\r\n");
    if(sourceReplaced_) script+=L"$inputImage = Read-Host 'Path to an unedited image'\r\n";
    script += L"@'\r\n";
    for (size_t i = 0; i < cursor_; ++i) script += operations_[i]+L"\r\n";
    script += L"'@ | & "+quote(cli.wstring());
    if (source_.empty()) script += L" new "+std::to_wstring(baseSize_.cx)+L" "+std::to_wstring(baseSize_.cy)+
                                   L" "+quote(color_text(baseColor_));
    else script += L" edit "+(sourceReplaced_ ? std::wstring(L"$inputImage") : quote(source_.wstring()));
    script += L" "+quote(output)+L" --recipe -\r\n}\r\n";
    const auto bytes = (script.size()+1)*sizeof(wchar_t);
    const auto data = GlobalAlloc(GMEM_MOVEABLE,bytes);
    if (!data) throw std::bad_alloc();
    auto mem = GlobalLock(data);
    if (!mem) { GlobalFree(data); throw std::runtime_error("Clipboard memory unavailable"); }
    std::memcpy(mem,script.c_str(),bytes);
    GlobalUnlock(data);
    if (!OpenClipboard(handle)) { GlobalFree(data); throw std::runtime_error("Clipboard unavailable"); }
    EmptyClipboard();
    const auto result = SetClipboardData(CF_UNICODETEXT,data);
    CloseClipboard();
    if (!result) { GlobalFree(data); throw std::runtime_error("Could not copy recipe"); }
    note_ = L"PowerShell용 CLI 레시피를 복사했습니다";
    update();
}

void Window::append_menu_items(HMENU target,int id,std::span<const MenuItem> items,int selected) {
    const Layer* layer=image_?&doc_.current():nullptr;
    for (const auto& [value,text,children] : items) {
        if(value==0) {AppendMenuW(target,MF_SEPARATOR,0,nullptr);continue;}
        const bool lockedEdit=layer&&layer->locked&&
            (value==vectorEdit||value==vectorPalette||value==vectorRasterize||
             value==maskApply||value==maskFeather||value==maskProperties||value==importMaskLuma||value==importMaskAlpha||
             value==layerAlignMenu||value==layerTransformMenu||
             (value>=maskFromSelection&&value<=maskRemove)||
             (value>=layerFlipX&&value<=layerRotate180));
        const bool cannotApplyMask=value==maskApply&&(!image_||!doc_.current().mask||doc_.current().vector);
        const bool noMask=(value==maskFeather||value==maskProperties||value==maskView||value==exportMask||
            value==maskInvert||value==maskRemove)&&(!layer||!layer->mask);
        const bool cannotCompose=(value==layerFlatten&&(!image_||!can_flatten(doc_)))||
            (value==layerStamp&&(!image_||doc_.layers.size()>=layerLimit));
        const bool cannotSplitSelection=(value==layerCopySelection||value==layerCutSelection)&&
            (!image_||!mask_||!doc_.current().image||doc_.current().vector||doc_.layers.size()>=layerLimit||
             (value==layerCutSelection&&doc_.current().locked));
        const bool sameVisibility=(value==layerShowOnly||value==layerShowAll)&&
            (!image_||!needs_layer_visibility_change(doc_,value==layerShowOnly));
        const auto zoomBounds=value==zoomSelection?zoom_selection_bounds():RECT{};
        if(!children.empty()) {
            const auto submenu=CreatePopupMenu();
            if(!submenu) continue;
            append_menu_items(submenu,id,children,selected);
            const bool empty=value==layerAlignMenu&&
                (!layer||(IsRectEmpty(&layer->content)&&IsRectEmpty(&layer->vectorBounds)));
            MENUITEMINFOW info{sizeof(info),MIIM_STRING|MIIM_ID|MIIM_SUBMENU|MIIM_STATE};
            info.wID=UINT(value);
            info.hSubMenu=submenu;
            info.fState=lockedEdit||empty?MFS_DISABLED:MFS_ENABLED;
            info.dwTypeData=const_cast<wchar_t*>(text);
            if(!InsertMenuItemW(target,UINT(GetMenuItemCount(target)),TRUE,&info))
                DestroyMenu(submenu);
            continue;
        }
        const bool cannotCopy=(value==copyMerged&&!image_)||
            ((value==copyPixels||value==cutPixels)&&(!image_||!doc_.current().image||
                (value==cutPixels&&doc_.current().locked)));
        const bool disabled=cannotCompose||cannotApplyMask||noMask||cannotSplitSelection||lockedEdit||
            sameVisibility||cannotCopy||
            (value==repeatEffect&&(!lastEffect_||!image_||(!doc_.current().image&&lastEffect_->kind!=Kind::invertAlpha)||
                doc_.current().vector||doc_.current().locked))||
            (value==zoomSelection&&(IsRectEmpty(&zoomBounds)||editing_options()))||
            ((value==crop||value==deselect||value==selectGrow||value==selectShrink||
              value==selectBorder||value==selectRoundCorners)&&!mask_)||
            (value==selectFillHoles&&(!mask_||mask_->mask.empty()))||
            (value==selectionSave&&!mask_)||((value==selectionLoadMenu||value==selectionRemoveMenu)&&
                doc_.savedSelections.empty())||
            (value==reselect&&(mask_||!deselected_))||
            ((value==exportSelection||value==exportLayerSelection)&&
                (!image_||!mask_||(value==exportLayerSelection&&!doc_.current().image)))||
            (value==importSourceFrame&&(sourceFrameCount_<=1||doc_.layers.size()>=layerLimit))||
            (value==pasteInPlace&&(!image_||doc_.layers.size()>=layerLimit||!clipboard_has_origin()))||
            (value==exportShow&&(!source_.empty()||!image_||!cursor_||busy_||editing_object()))||
            (value==recipeCopy&&(!image_||!cursor_||busy_||editing_object()));
        UINT flags=disabled?MF_STRING|MF_GRAYED:MF_STRING;
        if (value==selected || (id == brushSize && value == 500+diameter_) ||
            (value==maskBrush&&editingMask_) || (value==maskView&&viewingMask_) ||
            (id == zoomMode && ((value == zoomFit && fit_) || (value == zoom100 && !fit_ && zoom_ == 1.0))) ||
            (id == settings && value == (theme_ == ui::Theme::light ? themeLight : themeDark)) ||
            (id==settings && ((value==showLayers && pane(layersPane).placement().visible) ||
                (value==history && pane(historyPane).placement().visible))) ||
            (id==shapeMenu && value==shapeLine+int(shape_)) ||
            (id==textSizeMenu && value>=textSizeFirst && textSizes[value-textSizeFirst]==textSize_) ||
            (id==selectionMenu && value==combineFirst+int(combine_)) ||
            (id==transformTarget && (value==(borderOnly_?transformBorder:transformPixels)||
                (value==qualityPixels&&qualitySelection_))) ||
            (id==gradientMode && value==(gradientRadial_?gradientRadial:gradientLinear)) ||
            (id==gradientEnd && value==(gradientUseOut_?gradientOut:gradientTransparent)) ||
            (id==gridMenu && ((value==pixelGridDisplay&&pixelGrid_)||(value==gridDisplay && workspace_.gridVisible) ||
                (value==gridSnap && workspace_.gridSnap) || (value>=gridSpacingFirst &&
                 value<gridSpacingFirst+int(std::size(gridSizes)) && gridSizes[value-gridSpacingFirst]==workspace_.gridSize))) ||
            (id==pickerMenu && ((tool_!=Mode::picker && (tool_==Mode::bucket?bucketTolerance_:tolerance_)%10==0 &&
                 value==toleranceFirst+(tool_==Mode::bucket?bucketTolerance_:tolerance_)/10) ||
            value==((tool_==Mode::bucket?bucketMerged_:sampleMerged_)?sampleMerged:sampleLayer) ||
            value==sampleOne+sampleRadius_ ||
            value==((tool_==Mode::bucket?bucketGlobal_:globalWand_)?wandGlobal:wandConnected)))) flags |= MF_CHECKED;
        AppendMenuW(target,flags,UINT_PTR(value),text);
    }
}

int Window::menu(int id,std::span<const MenuItem> items,int selected) {
    const auto popup = CreatePopupMenu();
    if (!popup) return 0;
    append_menu_items(popup,id,items,selected);
    RECT anchor{};
    auto control=GetDlgItem(optionsPane_,id);
    if(!control) control=button(id);
    GetWindowRect(control,&anchor);
    const bool statusMenu=id==zoomMode||id==gridMenu;
    const bool alignRight=statusMenu||id==layerProps;
    const auto align=(alignRight?TPM_RIGHTALIGN:TPM_LEFTALIGN)|(statusMenu?TPM_BOTTOMALIGN:TPM_TOPALIGN);
    using I=ui::ToolIcon;
    const std::initializer_list<ui::MenuIcon> icons{
        {copyPixels,I::files},{cutPixels,I::scissors},{pastePixels,I::clipboard},{copyMerged,I::layerMerge},
        {pasteNew,I::newFile},{pasteLayer,I::layerAdd},{pasteObject,I::imageInsert},{pasteInPlace,I::alignObjects},
        {crop,I::crop},{trim,I::extractSelection},{resizeImage,I::imageResize},{resizeCanvas,I::canvasResize},
        {rotate,I::rotateRight},{rotateCounterclockwise,I::rotateLeft},{rotateDocument180,I::refresh},
        {rotateAngle,I::angleGuide},{flipX,I::flipHorizontal},{flipY,I::flipVertical},
        {photoAdjust,I::toneCurve},{autoLevelFilter,I::histogram},{exposureFilter,I::exposure},
        {whiteBalanceFilter,I::temperature},{shadowsHighlightsFilter,I::tonalSplit},{gray,I::tonalSplit},
        {invert,I::theme},{invertAlpha,I::opacity},{colorToAlphaFilter,I::eyedropper},
        {blurFilter,I::blur},{sharpenFilter,I::sharpen},{vignetteFilter,I::picture},
        {posterizeFilter,I::tiles},{thresholdFilter,I::histogram},{pixelateFilter,I::grid},
        {sepiaFilter,I::palette},{repeatEffect,I::redo},
        {layerFlatten,I::layerMerge},{layerStamp,I::files},{batchApply,I::archive},
        {saveAs,I::saveAs},{exportImage,I::exportFile},{exportSelection,I::marquee},{exportLayerSelection,I::extractSelection},
        {layerDetails,I::settings},{layerLock,I::layerLock},{layerShowOnly,I::visible},{layerShowAll,I::hierarchy},
        {vectorEdit,I::edit},{vectorPalette,I::palette},{vectorRasterize,I::rasterize},
        {layerTransformMenu,I::movePixels},{layerFlipX,I::flipHorizontal},{layerFlipY,I::flipVertical},
        {layerRotate180,I::rotateRight},{layerAlignMenu,I::alignObjects},
        {layerAlignFirst+int(LayerAlign::left),I::previous},{layerAlignFirst+int(LayerAlign::horizontalCenter),I::dimensionWidth},
        {layerAlignFirst+int(LayerAlign::right),I::next},{layerAlignFirst+int(LayerAlign::top),I::up},
        {layerAlignFirst+int(LayerAlign::verticalCenter),I::dimensionHeight},{layerAlignFirst+int(LayerAlign::bottom),I::down},
        {layerAlignFirst+int(LayerAlign::center),I::alignObjects},
        {layerSelectionMenu,I::selectionOptions},{layerAlpha,I::opacity},{layerBoundsSelect,I::marquee},
        {layerMaskMenu,I::layerMask},{maskFromSelection,I::layerAdd},{maskBrush,I::brush},
        {maskInvert,I::maskInvert},{maskFeather,I::blur},{maskProperties,I::settings},{maskView,I::preview},
        {exportMask,I::exportFile},{importMaskLuma,I::histogram},{importMaskAlpha,I::opacity},
        {maskApply,I::apply},{maskRemove,I::remove},
    };
    const std::initializer_list<ui::MenuIcon> blendIcons{
        {objectChoiceFirst+int(Blend::normal),I::layerAdd},{objectChoiceFirst+int(Blend::darken),I::down},
        {objectChoiceFirst+int(Blend::multiply),I::selectionOptions},{objectChoiceFirst+int(Blend::colorBurn),I::temperature},
        {objectChoiceFirst+int(Blend::lighten),I::up},{objectChoiceFirst+int(Blend::screen),I::picture},
        {objectChoiceFirst+int(Blend::additive),I::zoomIn},{objectChoiceFirst+int(Blend::colorDodge),I::exposure},
        {objectChoiceFirst+int(Blend::overlay),I::layerMerge},{objectChoiceFirst+int(Blend::hardLight),I::sparkles},
        {objectChoiceFirst+int(Blend::softLight),I::exposure},{objectChoiceFirst+int(Blend::subtract),I::zoomOut},
        {objectChoiceFirst+int(Blend::divide),I::tonalSplit},
        {objectChoiceFirst+int(Blend::difference),I::theme},{objectChoiceFirst+int(Blend::exclusion),I::tonalSplit},
    };
    const auto cmd = ui::track_popup_menu(appearance_,popup,TPM_RETURNCMD|TPM_NONOTIFY|align,
        alignRight?anchor.right:anchor.left,statusMenu?anchor.top:anchor.bottom,handle,
        id==ID_LAYER_BLEND?blendIcons:icons,control);
    DestroyMenu(popup);
    return int(cmd);
}

void Window::layer_command(int id,int notice) {
    if(id>=layerAlignFirst&&id<layerAlignEnd) {
        if(can_edit_layer()) layer_change({LayerAction::align,{},id-layerAlignFirst});
        return;
    }
    if(id==listLayers) {
        if(notice!=LBN_SELCHANGE && notice!=LBN_DBLCLK) return;
        const auto row=SendMessageW(layers_,LB_GETCURSEL,0,0);
        if(row==LB_ERR || size_t(row)>=layerRows_.size()) return;
        if(layerRows_[row]<0) {
            if(notice==LBN_DBLCLK) toggle_group(int(row));
            return;
        }
        const auto index=size_t(layerRows_[row]);
        if(index>=doc_.layers.size()) return;
        editingMask_=false;
        if(tool_==Mode::object) {
            select_layer_object(index);
            redraw();
        } else doc_.active=index;
        if(notice==LBN_DBLCLK) layer_command(smartEdit,0);
        else update();
        return;
    }
    if(id>=layerAdd && id<layerCommandEnd && !IsWindowEnabled(button(id))) return;
    LayerChange change;
    switch(id) {
    case smartEdit:
        if(doc_.current().vector) edit_vector();else layer_command(layerDetails,0);
        return;
    case vectorEdit: edit_vector();return;
    case vectorPalette:
        if(const auto& source=doc_.current().vector) {
            if(source->kind==InkKind::bitmap) return;
            auto ink=*source;
            apply_palette(ink);
            if(describe_vector(ink)!=describe_vector(*source)) commit_ink(std::move(ink),true);
        }
        return;
    case vectorRasterize:
        if(!doc_.current().vector||!can_edit_layer()) return;
        change.action=LayerAction::rasterize;
        break;
    case layerAdd: change.action=LayerAction::add;break;
    case layerImport: {
        std::vector<Path> paths;
        const auto hr=ui::choose_open_files(handle,openId,paths,L"레이어로 가져오기",L"이미지 파일",rasterPattern);
        if(hr==S_FALSE) return;
        if(FAILED(hr)) throw std::runtime_error("Layer import dialog failed");
        import_layers(std::move(paths));
        return;
    }
    case layerDuplicate:change.action=LayerAction::duplicate;break;
    case layerCutSelection:
        if(!mask_||doc_.layers.size()>=layerLimit||!can_edit_pixels()||!doc_.current().image) return;
        change.action=LayerAction::cutSelection;
        break;
    case layerCopySelection:
        if(!mask_) {
            layer_command(layerDuplicate,0);
            return;
        }
        if(doc_.layers.size()>=layerLimit) return;
        if(doc_.current().vector) {
            note_=L"선택 픽셀을 복사하려면 래스터 레이어를 선택하세요.";
            update();
            return;
        }
        change.action=LayerAction::copySelection;
        break;
    case layerRemove:change.action=LayerAction::remove;break;
    case layerUp:change.action=LayerAction::up;break;
    case layerDown:change.action=LayerAction::down;break;
    case layerMoveTo:
        if(notice<1||size_t(notice)>doc_.layers.size()||size_t(notice-1)==doc_.active) return;
        change.action=LayerAction::moveTo;
        change.value=notice;
        break;
    case layerMerge:change.action=LayerAction::merge;break;
    case layerFlatten:
        if(!can_flatten(doc_)) {
            note_=L"이미지를 합치려면 모든 레이어의 잠금을 해제하세요.";
            update();
            return;
        }
        change.action=LayerAction::flatten;
        break;
    case layerStamp:
        if(doc_.layers.size()>=layerLimit) return;
        change.action=LayerAction::stamp;
        break;
    case layerVisibility:
        change.action=LayerAction::visible;
        change.value=!doc_.current().visible;
        break;
    case layerShowOnly:case layerShowAll:
        if(!needs_layer_visibility_change(doc_,id==layerShowOnly)) return;
        change.action=id==layerShowOnly?LayerAction::showOnly:LayerAction::showAll;
        break;
    case layerLock:
        change.action=LayerAction::lock;
        change.value=!doc_.current().locked;
        break;
    case layerFlipX:case layerFlipY:case layerRotate180:
        if(!can_edit_layer()) return;
        change.action=id==layerFlipX?LayerAction::flipX:id==layerFlipY?LayerAction::flipY:LayerAction::rotate180;
        break;
    case layerProps: {
        const auto& layer=doc_.current();
        static constexpr MenuItem alignment[]{
            {layerAlignFirst+int(LayerAlign::left),L"왼쪽 맞춤"},
            {layerAlignFirst+int(LayerAlign::horizontalCenter),L"가로 가운데"},
            {layerAlignFirst+int(LayerAlign::right),L"오른쪽 맞춤"},
            {layerAlignFirst+int(LayerAlign::top),L"위쪽 맞춤"},
            {layerAlignFirst+int(LayerAlign::verticalCenter),L"세로 가운데"},
            {layerAlignFirst+int(LayerAlign::bottom),L"아래쪽 맞춤"},
            {layerAlignFirst+int(LayerAlign::center),L"정가운데"}};
        static_assert(std::size(alignment)==unsigned(LayerAlign::count));
        const MenuItem transforms[]{
            {layerFlipX,L"좌우 뒤집기"},{layerFlipY,L"상하 뒤집기"},{layerRotate180,L"180° 회전"},
            {0,nullptr},{layerAlignMenu,mask_?L"선택 영역에 정렬":L"캔버스에 정렬",alignment}};
        static constexpr MenuItem selections[]{
            {layerAlpha,L"알파로 선택…"},{layerBoundsSelect,L"레이어 외곽 선택"}};
        const MenuItem masks[]{
            {maskFromSelection,mask_?L"선택으로 마스크 만들기…":L"전체 표시 마스크 만들기"},{maskBrush,L"마스크 브러시 전환"},
            {maskView,L"마스크만 보기"},{maskProperties,L"마스크 속성…"},
            {maskInvert,L"마스크 반전"},{maskFeather,L"가장자리 부드럽게…"},{0,nullptr},
            {importMaskLuma,L"밝기로 가져오기…"},{importMaskAlpha,L"알파로 가져오기…"},
            {exportMask,L"마스크 내보내기…"},{0,nullptr},
            {maskApply,L"마스크를 픽셀에 적용"},{maskRemove,L"마스크 제거"}};
        std::vector<MenuItem> items;
        items.reserve(13);
        items.emplace_back(layerDetails,L"레이어 속성");
        items.emplace_back(layerLock,layer.locked?L"레이어 잠금 해제":L"레이어 잠금");
        if(layer.vector) {
            const auto kind=layer.vector->kind;
            items.emplace_back(0,nullptr);
            items.emplace_back(vectorEdit,kind==InkKind::bitmap?L"이미지 객체 변형 (F2)":
                kind==InkKind::text?L"텍스트 서식 및 효과 (F2)":L"도형 편집 (F2)");
            if(kind!=InkKind::bitmap) items.emplace_back(vectorPalette,L"현재 팔레트 색 적용");
            items.emplace_back(vectorRasterize,L"래스터화");
        }
        items.insert(items.end(),{{0,nullptr},{layerShowOnly,L"활성 레이어만 표시"},{layerShowAll,L"모든 레이어 표시"},
            {0,nullptr},{layerTransformMenu,L"변형 및 정렬",transforms},
            {layerSelectionMenu,L"선택 영역",selections},{layerMaskMenu,L"마스크",masks}});
        command(menu(layerProps,items,0),0);
        return;
    }
    case layerAlpha:
        begin_options(OptionMode::alpha);
        return;
    case layerAlphaQuick:case layerBoundsSelect: {
        SelectionOp op;
        op.shape=id==layerBoundsSelect?Shape::layerBounds:Shape::alpha;
        if(id==layerAlphaQuick) {
            const bool shift=(notice&MK_SHIFT)!=0, alt=(GetKeyState(VK_MENU)&0x8000)!=0;
            op.combine=alt?(shift?Combine::intersect:Combine::subtract):shift?Combine::add:Combine::replace;
        }
        selection_change(std::move(op));
        return;
    }
    case maskBrush:
        if(!can_edit_layer()) return;
        editingMask_=!editingMask_;
        if(editingMask_) tool_=Mode::brush;
        note_=editingMask_?L"마스크 편집 · B 표시 · E 숨김":L"레이어 편집";
        update();return;
    case maskFeather:case maskProperties:
        if(doc_.current().mask&&can_edit_layer())
            begin_options(id==maskFeather?OptionMode::maskFeather:OptionMode::maskProperties);
        return;
    case maskView:
        if(doc_.current().mask) set_mask_view(!viewingMask_);
        return;
    case exportMask:save_to(true,false,SaveTarget::mask);return;
    case importMaskLuma:case importMaskAlpha:import_mask(id==importMaskAlpha);return;
    case maskFromSelection:case maskInvert:case maskRemove:case maskApply: {
        if(!can_edit_layer()) return;
        if(id==maskFromSelection&&mask_) {begin_options(OptionMode::selectionMask);return;}
        if(id!=maskFromSelection&&!doc_.current().mask) return;
        if(id==maskApply&&doc_.current().vector) return;
        auto job=std::make_unique<Job>(Job::Type::mask);
        job->doc=doc_;job->selection=mask_;
        job->recipeCommand=id==maskFromSelection?L"mask-set":id==maskInvert?L"mask-invert":
            id==maskApply?L"mask-apply":L"mask-remove";
        start(std::move(job),L"레이어 마스크 처리 중…");
        return;
    }
    case layerDetails: begin_options(OptionMode::layer);return;
    default:return;
    }
    layer_change(std::move(change));
}

void Window::update_layer_drag(POINT point,bool scroll) {
    auto& drag=layerDrag_;
    drag.last=point;
    const auto& context=pane(layersPane).ui();
    if(!drag.moving) {
        const int threshold=context.px(ui::space::xs);
        if(std::abs(point.x-drag.origin.x)<threshold&&std::abs(point.y-drag.origin.y)<threshold) return;
        drag.moving=true;
        SetTimer(layers_,layerDragTimer,55,nullptr);
        SetCursor(LoadCursorW(nullptr,IDC_SIZENS));
    }
    RECT client{};
    GetClientRect(layers_,&client);
    int slot=-1;
    if(point.x>=client.left&&point.x<client.right&&client.bottom>0) {
        if(scroll) {
            const int margin=context.px(14);
            if(point.y<margin) SendMessageW(layers_,WM_VSCROLL,SB_LINEUP,0);
            else if(point.y>=client.bottom-margin) SendMessageW(layers_,WM_VSCROLL,SB_LINEDOWN,0);
        }
        const LONG y=std::clamp(point.y,0L,client.bottom-1);
        const int row=LOWORD(SendMessageW(layers_,LB_ITEMFROMPOINT,0,MAKELPARAM(point.x,y)));
        RECT item{};
        if(size_t(row)<layerRows_.size()&&SendMessageW(layers_,LB_GETITEMRECT,row,reinterpret_cast<LPARAM>(&item))!=LB_ERR) {
            slot=row+(y>=(item.top+item.bottom)/2);
            if(slot==drag.row||slot==drag.row+1) slot=-1;
        }
    }
    if(slot!=drag.slot) {
        drag.slot=slot;
        InvalidateRect(layers_,nullptr,FALSE);
    }
}

void Window::cancel_layer_drag() {
    if(layerDrag_.row<0) return;
    const bool moving=layerDrag_.moving;
    layerDrag_={};
    if(GetCapture()==layers_) ReleaseCapture();
    if(moving) {
        KillTimer(layers_,layerDragTimer);
        InvalidateRect(layers_,nullptr,FALSE);
        SetCursor(LoadCursorW(nullptr,IDC_ARROW));
    }
}

LRESULT CALLBACK Window::layers_drop_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data) {
    const auto& state=*reinterpret_cast<Window*>(data);
    if(msg==WM_DROPFILES) return SendMessageW(state.handle,droppedLayers,wp,0);
    if(msg==WM_NCDESTROY) RemoveWindowSubclass(hwnd,layers_drop_proc,id);
    return DefSubclassProc(hwnd,msg,wp,lp);
}

LRESULT CALLBACK Window::layers_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data) {
    auto* state=reinterpret_cast<Window*>(data);
    if(msg==WM_LBUTTONDOWN||msg==WM_KEYDOWN) state->yield_recovery();
    if(msg==WM_NCDESTROY) RemoveWindowSubclass(hwnd,layers_proc,id);
    auto& drag=state->layerDrag_;
    if(drag.row>=0) {
        switch(msg) {
        case WM_MOUSEMOVE:
            state->update_layer_drag({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
            return 0;
        case WM_TIMER:
            if(wp==layerDragTimer) {state->update_layer_drag(drag.last,true);return 0;}
            break;
        case WM_SETCURSOR:
            if(drag.moving) {SetCursor(LoadCursorW(nullptr,IDC_SIZENS));return TRUE;}
            break;
        case WM_LBUTTONUP: {
            RECT client{};
            GetClientRect(hwnd,&client);
            const POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            if(drag.moving) state->update_layer_drag(point);
            const int from=drag.row,slot=drag.slot;
            state->cancel_layer_drag();
            if(slot>=0&&PtInRect(&client,point)&&size_t(from)<state->layerRows_.size()&&
               state->layerRows_[from]==int(state->doc_.active)) {
                const int row=slot-(slot>from);
                const int position=int(state->doc_.layers.size())-row;
                SendMessageW(state->handle,WM_COMMAND,MAKEWPARAM(layerMoveTo,position),0);
            }
            return 0;
        }
        case WM_KEYDOWN:
            if(wp==VK_ESCAPE) state->cancel_layer_drag();
            return 0;
        case WM_CAPTURECHANGED:case WM_CANCELMODE:case WM_NCDESTROY:
            state->cancel_layer_drag();
            break;
        case WM_ENABLE:
            if(!wp) state->cancel_layer_drag();
            break;
        }
    }
    if(msg==WM_KEYDOWN && (wp==VK_SPACE||wp==VK_RETURN)) {
        const auto selected=SendMessageW(hwnd,LB_GETCURSEL,0,0);
        if(selected!=LB_ERR && size_t(selected)<state->layerRows_.size()) {
            if(state->layerRows_[selected]<0) state->toggle_group(int(selected));
            else SendMessageW(state->handle,WM_COMMAND,wp==VK_SPACE?layerVisibility:smartEdit,0);
            return 0;
        }
    }
    if(msg==WM_LBUTTONDOWN||msg==WM_LBUTTONDBLCLK) {
        const auto location=SendMessageW(hwnd,LB_ITEMFROMPOINT,0,lp);
        const auto index=LOWORD(location);
        RECT item{};
        if(!HIWORD(location) && size_t(index)<state->layerRows_.size() &&
           SendMessageW(hwnd,LB_GETITEMRECT,index,reinterpret_cast<LPARAM>(&item))!=LB_ERR &&
           GET_Y_LPARAM(lp)>=item.top && GET_Y_LPARAM(lp)<item.bottom) {
            if(state->layerRows_[index]<0) {state->toggle_group(index);return 0;}
            const auto& context=state->pane(layersPane).ui();
            const POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            const bool eye=point.x<context.px(28);
            bool alpha=false;
            if(wp&MK_CONTROL) {
                const auto preview=state->thumbnail_rect(item);
                alpha=PtInRect(&preview,point)!=FALSE;
            }
            if(eye||alpha) {
                SendMessageW(hwnd,LB_SETCURSEL,index,0);
                SendMessageW(state->handle,WM_COMMAND,MAKEWPARAM(listLayers,LBN_SELCHANGE),0);
                SendMessageW(state->handle,WM_COMMAND,eye?layerVisibility:
                    MAKEWPARAM(layerAlphaQuick,wp&MK_SHIFT),0);
                return 0;
            }
            if(!state->groupedLayers_&&state->layerRows_.size()>1) {
                SetFocus(hwnd);
                SendMessageW(hwnd,LB_SETCURSEL,index,0);
                SendMessageW(state->handle,WM_COMMAND,MAKEWPARAM(listLayers,
                    msg==WM_LBUTTONDBLCLK?LBN_DBLCLK:LBN_SELCHANGE),0);
                if(msg==WM_LBUTTONDOWN) {
                    drag.row=index;
                    drag.origin={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
                    drag.last=drag.origin;
                    SetCapture(hwnd);
                }
                return 0;
            }
        }
    }
    return DefSubclassProc(hwnd,msg,wp,lp);
}

void Window::command(int id,int notice) {
    yield_recovery();
    if(id==ID_OBJECT_GROUP) {
        if(notice!=BN_CLICKED||busy_||tool_!=Mode::object||std::popcount(objectGroup_)<2) return;
        constexpr const wchar_t* actions[]{L"left",L"horizontal-center",L"right",L"top",L"vertical-center",L"bottom",
            L"space-horizontal",L"space-vertical",L"duplicate"};
        const auto choice=menu(id,{{1200,L"왼쪽 정렬"},{1201,L"가로 가운데"},{1202,L"오른쪽 정렬"},
            {1203,L"위쪽 정렬"},{1204,L"세로 가운데"},{1205,L"아래쪽 정렬"},{0,nullptr},
            {1206,L"가로 균등 배치"},{1207,L"세로 균등 배치"},{0,nullptr},{1208,L"선택 객체 복제"}});
        if(choice) group_command(actions[choice-objectChoiceFirst]);
        return;
    }
    if(id>=ID_GRADIENT_STOPS&&id<=ID_GRADIENT_COLOR) {
        if(tool_!=Mode::gradient||busy_||editing_options()||drawingShape_) return;
        if(id==ID_GRADIENT_POSITION) {
            if(gradientStops_.empty()) return;
            auto& point=gradientStops_[gradientStop_];
            BOOL valid{};
            const int percent=int(GetDlgItemInt(optionsPane_,id,&valid,FALSE));
            if(valid&&percent>=1&&percent<=99&&std::none_of(gradientStops_.begin(),gradientStops_.end(),
                [&](const GradientStop& other){return &point!=&other&&other.percent==percent;})) point.percent=percent;
            else if(notice==EN_KILLFOCUS) SetDlgItemInt(optionsPane_,id,point.percent,FALSE);
            return;
        }
        if(notice!=BN_CLICKED) return;
        if(id==ID_GRADIENT_COLOR) {
            if(gradientStops_.empty()) return;
            gradientStops_[gradientStop_].color=inside();
        } else {
            std::vector<MenuItem> items;
            std::vector<std::wstring> captions;
            captions.reserve(gradientStops_.size());
            for(size_t i=0;i<gradientStops_.size();++i) {
                captions.push_back(std::to_wstring(gradientStops_[i].percent)+L"%");
                items.push_back({objectChoiceFirst+int(i),captions.back().c_str()});
            }
            if(!items.empty()) items.push_back({0,nullptr});
            constexpr int add=objectChoiceFirst+int(gradientStopLimit),remove=add+1;
            if(gradientStops_.size()<gradientStopLimit) items.push_back({add,L"안 색으로 색상점 추가"});
            if(!gradientStops_.empty()) items.push_back({remove,L"현재 색상점 삭제"});
            const int choice=menu(id,items,gradientStops_.empty()?0:objectChoiceFirst+int(gradientStop_));
            if(!choice) return;
            if(choice==add) {
                int position=50;
                while(std::any_of(gradientStops_.begin(),gradientStops_.end(),
                    [&](const GradientStop& point){return point.percent==position;})) position+=5;
                gradientStop_=gradientStops_.size();
                gradientStops_.push_back({position,inside()});
            } else if(choice==remove) {
                gradientStops_.erase(gradientStops_.begin()+gradientStop_);
                gradientStop_=std::min(gradientStop_,gradientStops_.empty()?0:gradientStops_.size()-1);
            } else gradientStop_=size_t(choice-objectChoiceFirst);
        }
        if(!gradientStops_.empty()) {
            const auto& point=gradientStops_[gradientStop_];
            SetDlgItemInt(optionsPane_,ID_GRADIENT_POSITION,point.percent,FALSE);
            ui::set_tool_button_swatch(GetDlgItem(optionsPane_,ID_GRADIENT_COLOR),point.color);
        }
        const auto label=L"색상점 "+std::to_wstring(gradientStops_.size());
        SetDlgItemTextW(optionsPane_,ID_GRADIENT_STOPS,label.c_str());
        layout_options();
        return;
    }
    if(id==ID_BRUSH_SIZE) {
        BOOL valid{};
        const auto size=GetDlgItemInt(optionsPane_,id,&valid,FALSE);
        if(valid&&size>=1&&size<=maxBrushSize) {
            if(diameter_!=int(size)) {
                diameter_=int(size);
                SetTimer(handle,zoomNameTimer,100,nullptr);
                const RECT status{viewControlsLeft_-appearance_.px(155),statusTop_,viewControlsLeft_,
                    statusTop_+appearance_.px(ui::metrics::toolbarButton)};
                InvalidateRect(handle,&status,FALSE);
            }
        } else if(notice==EN_KILLFOCUS) SetDlgItemInt(optionsPane_,id,diameter_,FALSE);
        return;
    }
    if(id==ID_CLONE_STRENGTH||id==ID_CLONE_HARDNESS||id==ID_BRUSH_OPACITY||id==ID_BRUSH_HARDNESS||
       id==ID_BRUSH_STABILIZE||id==ID_BRUSH_DYNAMICS||id==ID_BRUSH_START_WIDTH||id==ID_BRUSH_TAPER||
       id==ID_BRUSH_PICKUP||id==ID_BRUSH_GRAIN||id==ID_KEEP_ALPHA||id==ID_CLONE_HEAL) return;
    if(viewingMask_&&id&&!busy_&&id!=maskView&&id!=exportMask&&id!=importMaskLuma&&id!=importMaskAlpha&&id!=layerProps&&id!=zoomSelection&&
       !available_while_editing(id)) set_mask_view(false);
    if(id==ID_CROP_RATIO) {
        if(!image_||busy_||editing_options()||tool_!=Mode::crop||notice!=BN_CLICKED) return;
        std::vector<MenuItem> items;
        for(size_t i=0;i<std::size(cropRatios);++i) {
            const auto size=cropRatios[i].size;
            if(size.cx<=doc_.width&&size.cy<=doc_.height)
                items.emplace_back(objectChoiceFirst+int(i),cropRatios[i].label);
        }
        const auto chosen=menu(id,items,objectChoiceFirst+int(crop_ratio()));
        if(!chosen) return;
        cropRatio_=size_t(chosen-objectChoiceFirst);
        const auto aspect=cropRatios[cropRatio_].size;
        if(aspect.cx&&!IsRectEmpty(&cropArea_)) {
            const auto r=cropArea_;
            const auto units=std::min((r.right-r.left)/aspect.cx,(r.bottom-r.top)/aspect.cy);
            cropArea_=fit_crop_ratio({doc_.width,doc_.height},aspect,
                D2D1::Point2F((r.left+r.right)*.5f,(r.top+r.bottom)*.5f),{},float(units));
        }
        SetFocus(view_);
        layout_options();
        redraw();
        return;
    }
    if((id==ID_OBJECT_APPLY||id==ID_OBJECT_CANCEL)&&tool_==Mode::crop&&!editing_options()&&
       !IsRectEmpty(&cropArea_)) {
        if(id==ID_OBJECT_APPLY) command(applyCrop,0);
        else {
            cropArea_={};
            SetFocus(view_);
            layout_options();
            redraw();
        }
        return;
    }
    if(id==ID_OBJECT_CANCEL&&!options_&&!editing_object()) {
        clonePicking_=false;
        if(inspectedObject_) objectSelected_=false;
        SetFocus(view_);
        update();
        redraw();
        return;
    }
    if(id>=ID_FLOAT_EDIT&&id<=ID_FLOAT_DELETE) {
        if(!inspectedObject_||editing_options()||busy_||notice!=BN_CLICKED) return;
        if(id==ID_FLOAT_EDIT) edit_vector();
        else if(id==ID_FLOAT_DUPLICATE) layer_command(layerDuplicate,0);
        else command(deletePixels,0);
        return;
    }
    if(id==ID_VECTOR_OUTLINE&&!objectProperties_&&!options_) {
        if(notice==BN_CLICKED&&tool_==Mode::shape&&filled_shape(shape_)) {
            shapeOutlineDefault_=IsDlgButtonChecked(optionsPane_,id)==BST_CHECKED;
            layout_options();
        }
        return;
    }
    if(id==ID_MASK_INVERSE||(id>=ID_WIDTH&&id<=ID_MASK_ENABLED)||(id>=ID_COLOR_ALPHA_SOURCE&&id<=ID_VIGNETTE_CENTER_Y)||
       (id>=ID_EFFECT_COLOR&&id<=ID_VECTOR_HEAD_END)||(id>=ID_TEXT_ALIGN&&id<=ID_TEXT_TRACKING)||
       (id>=ID_TONE_CHANNEL&&id<=ID_TONE_HIGH)||id==ID_BATCH_FORMAT||id==ID_BATCH_JPEG_QUALITY) {
        if(options_) option_command(id,notice);
        else object_option_command(id,notice);
        return;
    }
    if(editing_options()&&!available_while_editing(id)) return;
    if(id==layerStackView||id==layerGroupView) {
        const bool grouped=id==layerGroupView;
        if(groupedLayers_!=grouped) {
            groupedLayers_=grouped;
            (void)ui::write_setting(profile,L"LayerGroupView",grouped);
            update_layers(true,false);
            SendMessageW(layers_,LB_SETTOPINDEX,0,0);
        }
        return;
    }
    if(id==gridMenu) {
        command(menu(gridMenu,{{pixelGridDisplay,L"픽셀 격자 · 400% 이상 (Ctrl+Shift+G)"},{0,nullptr},
            {gridDisplay,L"그리드 표시 (Ctrl+')"},
            {gridSnap,L"그리드에 스냅 (Ctrl+Shift+')"}, {0,nullptr},
            {gridSpacingFirst,L"4 px"},{gridSpacingFirst+1,L"8 px"},{gridSpacingFirst+2,L"16 px"},
            {gridSpacingFirst+3,L"32 px"},{gridSpacingFirst+4,L"64 px"},{gridSpacingFirst+5,L"128 px"},
            {gridSpacingFirst+6,L"256 px"}}),0);
        return;
    }
    if(id==pixelGridDisplay||id==gridDisplay||id==gridSnap||
       (id>=gridSpacingFirst&&id<gridSpacingFirst+int(std::size(gridSizes)))) {
        if(id==pixelGridDisplay) {
            pixelGrid_=!pixelGrid_;
            (void)ui::write_setting(profile,L"PixelGrid",pixelGrid_);
        } else {
            if(id==gridDisplay) workspace_.gridVisible=!workspace_.gridVisible;
            else if(id==gridSnap) workspace_.gridSnap=!workspace_.gridSnap;
            else workspace_.gridSize=gridSizes[id-gridSpacingFirst];
            save_panes();
        }
        ui::set_tool_button_active(button(gridMenu),pixelGrid_||workspace_.gridVisible||workspace_.gridSnap);
        redraw();
        return;
    }
    if(id==swapInk) {colors_.swap_colors();return;}
    if(id==foldColors) {
        auto& color=pane(colorsPane);
        color.set_collapsed(!color.collapsed());
        return;
    }
    if (id==history || id==showLayers) {
        const auto target=id==history?historyPane:layersPane;
        pane(target).set_visible(!pane(target).placement().visible);
        return;
    }
    if(id==resetDocks) {
        apply_panes(true);
        save_panes();
        layout();
        update();
        return;
    }
    if (id == settings) {
        command(menu(settings,{{showLayers,L"레이어 패널"},{history,L"편집 히스토리 패널"},
            {resetDocks,L"패널 배치 초기화"},{recoverProject,L"복구본 목록…"},{0,nullptr},
            {recipeCopy,L"CLI 레시피 복사 (Ctrl+Shift+C)"},{exportShow,L"드로잉 쇼 저장…"},{0,nullptr},
            {themeLight,L"밝은 테마"},{themeDark,L"어두운 테마"}}),0);
        return;
    }
    if (id == themeLight || id == themeDark) {
        theme_ = id == themeLight ? ui::Theme::light : ui::Theme::dark;
        (void)ui::write_theme(profile,theme_);
        style();
        layout();
        return;
    }
    if (busy_) {
        if(copyPending_&&clipboard_paste(id)) queuedPaste_=id;
        return;
    }
    if (painting_ || panning_ || choosing_ || moving_ || drawingShape_ || groupMoving_||groupChoosing_||
        transforming_.handle!=noHandle) pointer_up();
    if(busy_) return;
    if(id==closeTab) {close_document(false);return;}
    if(id==nextTab||id==previousTab) {
        if(tabs_.size()>1) switch_tab((activeTab_+(id==nextTab?1:tabs_.size()-1))%tabs_.size());
        return;
    }
    if(id>=selectionLoadFirst&&id<selectionLoadFirst+int(doc_.savedSelections.size())) {
        const auto& item=doc_.savedSelections[id-selectionLoadFirst];
        auto selection=load_selection(doc_,item.name);
        if(record_selection(L"저장한 선택 불러오기",L"select-load:"+item.name,std::move(selection))) {
            polygon_.points.clear();
            redraw();
            update(true,false);
        }
        return;
    }
    if(id>=selectionRemoveFirst&&id<selectionRemoveFirst+int(doc_.savedSelections.size())) {
        const auto& item=doc_.savedSelections[id-selectionRemoveFirst];
        Entry entry;
        entry.title=L"저장한 선택 삭제";
        entry.other=doc_;
        entry.retained=item.selection->mask.size()+item.selection->edges.size()*sizeof(Edge);
        const auto name=item.name;
        auto next=doc_;
        remove_selection(next,name);
        push(std::move(entry),L"select-remove:"+name,true);
        doc_=std::move(next);
        update(true,false);
        return;
    }
    if(id==recoverProject) {restore_latest();return;}
    if((id>=copyPixels&&id<=copyMerged)||clipboard_paste(id)) {clipboard_command(id);return;}
    if(id==insertObject) {
        command(menu(insertObject,{{pasteNew,L"새 이미지로 붙여넣기"},{pasteLayer,L"레이어로 붙여넣기"},{pasteObject,L"객체로 붙여넣기"}}),0);
        return;
    }
    if(id==clipboardMenu) {
        command(menu(id,{{copyPixels,L"복사\tCtrl+C"},{cutPixels,L"잘라내기\tCtrl+X"},
            {copyMerged,L"합성 이미지 복사\tCtrl+Alt+C"},{0,nullptr},
            {pastePixels,L"새 레이어로 붙여넣기\tCtrl+V"},{pasteInPlace,L"원래 위치에 붙여넣기\tCtrl+Alt+V"},
            {pasteObject,L"객체로 붙여넣기"}}),0);
        return;
    }
    if (id == open) {
        Apartment com(COINIT_APARTMENTTHREADED);
        Path file;
        const auto pattern=std::wstring(L"*.fw3edit;*.fw3show;")+rasterPattern;
        const auto hr = ui::choose_open_file(handle,openId,file,L"이미지 또는 프로젝트 열기",
            L"이미지, FW3 프로젝트 및 드로잉 쇼",pattern.c_str());
        if (hr == S_OK) open_path(std::move(file));
        else if (FAILED(hr)) throw std::runtime_error("Open dialog failed");
        return;
    }
    if(id==makeNew) {
        NewImageDialog dialog{ui::DialogAppearance(theme_,ID_NEW_ERROR),new_image_defaults()};
        const auto response=DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_NEW_IMAGE),handle,
            new_image_dialog,reinterpret_cast<LPARAM>(&dialog));
        if(response==-1) throw std::runtime_error("Create new image dialog");
        if(response!=IDOK) return;
        auto job=std::make_unique<Job>(Job::Type::make);
        job->operation.width=int(dialog.values.width);
        job->operation.height=int(dialog.values.height);
        job->background=dialog.values.transparent?0:0xffffffffu;
        start(std::move(job),L"새 이미지 만드는 중…");
        return;
    }
    if (!image_) return;
    if(tool_==Mode::object&&id!=objectTool&&id!=moveTool&&
       (std::find(std::begin(toolButtons),std::end(toolButtons),id)!=std::end(toolButtons)||
        (id>=shapeLine&&id<=shapeFilledRoundedRectangle)||id==arrowTool||id==highlighterTool))
        clear_raster_object();
    if(id>=shapeLine && id<=shapeFilledRoundedRectangle) {
        shape_=InkKind(id-shapeLine);tool_=Mode::shape;update();return;
    }
    if(id>=textSizeFirst && id<textSizeFirst+int(std::size(textSizes))) {
        textSize_=textSizes[id-textSizeFirst];update_options();return;
    }
    if(id==listLayers || id==layerVisibility || (id>=layerLock&&id<=layerRotate180) || (id>=layerAdd && id<layerCommandEnd) ||
        id==smartEdit || id==layerDetails || id==vectorEdit || id==vectorRasterize || id==vectorPalette ||
        (id>=maskFromSelection&&id<=maskRemove)||id==layerAlpha||id==layerAlphaQuick||id==layerBoundsSelect||id==maskApply||
        id==maskFeather||id==maskProperties||id==maskView||id==exportMask||id==importMaskLuma||id==importMaskAlpha||
        id==layerFlatten||id==layerStamp||id==layerMoveTo||id==layerCopySelection||id==layerCutSelection||
        id==layerShowOnly||id==layerShowAll||(id>=layerAlignFirst&&id<layerAlignEnd)) {
        layer_command(id,notice);
        return;
    }
    if(id>=combineFirst && id<combineFirst+int(std::size(combineLabels))) {
        combine_=Combine(id-combineFirst);
        note_=std::wstring(L"선택 방식  ·  ")+combineLabels[unsigned(combine_)];
        update();
        return;
    }
    if(id>=toleranceFirst && id<=toleranceLast) {
        auto& tolerance=tool_==Mode::bucket?bucketTolerance_:tolerance_;
        tolerance=(id-toleranceFirst)*10;
        note_=L"허용 오차  "+std::to_wstring(tolerance)+L"%";
        update();
        return;
    }
    switch (id) {
    case saveFile: save_to(false); return;
    case saveAsButton:
    case saveAs: save_to(true); return;
    case importImage:
        command(menu(importImage,{{layerImport,L"레이어로 가져오기…"},{importImageObject,L"이미지 객체로 배치…"},
            {importSourceFrame,L"원본 프레임을 레이어로 가져오기…"}}),0);
        return;
    case importSourceFrame: {
        if(sourceFrameCount_<=1||source_.empty()||doc_.layers.size()>=layerLimit) return;
        const auto page=ui::choose_number(handle,theme_,2,std::min<size_t>(sourceFrameCount_,INT_MAX),
            L"원본 프레임 가져오기",L"프레임 번호",L"가져오기");
        if(!page) return;
        auto job=std::make_unique<Job>(Job::Type::layer);
        job->doc=doc_;
        job->layer={LayerAction::import,source_.wstring(),int(*page)};
        start(std::move(job),L"프레임 가져오는 중…");
        return;
    }
    case importImageObject: {
        if(doc_.layers.size()>=layerLimit) {note_=L"레이어를 64개까지 만들 수 있습니다.";update();return;}
        auto job=std::make_unique<Job>(Job::Type::paste);
        const auto hr=ui::choose_open_file(handle,openId,job->path,L"이미지 객체로 배치",L"이미지 파일",rasterPattern);
        if(hr==S_FALSE) return;
        if(FAILED(hr)) throw std::runtime_error("Image placement dialog failed");
        job->importObject=job->imageObject=true;
        job->doc=doc_;
        start(std::move(job),L"이미지 객체 배치 중…");
        return;
    }
    case exportImage: save_to(true,false,SaveTarget::composite); return;
    case exportPreset:export_with_preview();return;
    case exportSelection: save_to(true,false,SaveTarget::selection); return;
    case exportLayerSelection: save_to(true,false,SaveTarget::layerSelection); return;
    case undo: if (cursor_ > dropped_) travel(cursor_-1); return;
    case redo: if (cursor_ < operations_.size()) travel(cursor_+1); return;
    case listHistory:
        if (notice == LBN_SELCHANGE) {
            const auto index = SendMessageW(list_,LB_GETCURSEL,0,0);
            if (index != LB_ERR) travel(dropped_+size_t(index));
        }
        return;
    case recipeCopy: copy_recipe(); return;
    case exportShow: {
        if(!image_||!source_.empty()||busy_||!cursor_||editing_object()) return;
        Apartment com(COINIT_APARTMENTTHREADED);
        auto job=std::make_unique<Job>(Job::Type::save);
        const auto result=ui::choose_save_file(handle,showConfig,{},L"Drawing.fw3show",job->output);
        if(result==S_FALSE) return;
        if(FAILED(result)) throw std::runtime_error("Drawing show dialog failed");
        auto& show=job->show.emplace();
        show.width=baseSize_.cx;
        show.height=baseSize_.cy;
        show.background=baseColor_;
        show.interval=int(job->output.value(1,180));
        for(size_t i=0;i<cursor_;++i) {
            std::wistringstream lines(operations_[i]);
            std::wstring op;
            while(std::getline(lines,op)) {
                if(op.ends_with(L'\r')) op.pop_back();
                if(!op.empty()) show.commands.push_back(std::move(op));
            }
        }
        start(std::move(job),L"드로잉 쇼 저장 중…");
        return;
    }
    case batchApply: batch_command();return;
    case toggleToolOptions:
        if(!optionsHidden_) {
            hide_canvas_options();
        } else {
            optionsHidden_=false;
            layout_options();
        }
        return;
    case cropTool:
        tool_=Mode::crop;
        optionsHidden_=false;
        note_=L"영역을 끌어 지정 · Enter로 자르기 · Esc로 취소";
        SetFocus(view_);
        update();redraw();return;
    case textTool: tool_=Mode::text;note_=L"캔버스를 클릭해 텍스트 위치를 지정하세요";update();redraw();return;
    case shapeTool:case arrowTool:case highlighterTool:
        tool_=Mode::shape;
        if(id==arrowTool) shape_=InkKind::arrow;
        else if(id==highlighterTool) shape_=InkKind::highlighter;
        else if(shape_==InkKind::arrow||shape_==InkKind::highlighter) shape_=InkKind::rectangle;
        note_=line_shape(shape_)?L"드래그로 그리기 · Alt로 수평 또는 수직":
            L"드래그로 그리기 · Alt로 가로·세로 1:1";
        update();redraw();return;
    case objectTool:
        tool_=Mode::object;
        objectSelected_=false;
        if(image_) select_layer_object(doc_.active);
        note_=L"객체를 클릭해 선택 · Ctrl+드래그로 도형 기준점에 붙이기";
        update();redraw();return;
    case freeTransform:
        if(tool_!=Mode::object || !objectSelected_) {
            if(mask_) tool_=Mode::move;
            else {tool_=Mode::object;select_layer_object(doc_.active);}
        }
        note_.clear();update();redraw();SetFocus(view_);
        return;
    case transformTarget:
        command(menu(transformTarget,{{transformPixels,L"선택 픽셀과 경계"},{transformBorder,L"선택 경계만"},
            {0,nullptr},{qualityPixels,L"크기 조절 시 고품질 픽셀 보간"}}),0);
        return;
    case qualityPixels:qualitySelection_=!qualitySelection_;return;
    case transformPixels:case transformBorder:
        borderOnly_=id==transformBorder;update_options();return;
    case bucketTool:case gradientTool:
        SetFocus(view_);
        paintSlot_=ui::ColorSlot::primary;
        tool_=id==bucketTool?Mode::bucket:Mode::gradient;note_.clear();update();redraw();return;
    case gradientMode:
        command(menu(gradientMode,{{gradientLinear,L"선형"},{gradientRadial,L"방사형"}}),0);return;
    case gradientEnd:
        command(menu(gradientEnd,{{gradientTransparent,L"투명 끝점"},{gradientOut,L"반대쪽 색"}}),0);return;
    case brushPresetMenu: {
        std::vector<MenuItem> items;
        for(unsigned i=0;i<std::size(brushPresets);++i) items.emplace_back(objectChoiceFirst+i,brushPresets[i].name);
        const auto choice=menu(id,items,objectChoiceFirst+brushPreset_);
        if(!choice) return;
        brushPreset_=choice-objectChoiceFirst;
        const auto& p=brushPresets[brushPreset_];
        smoothBrush_=true;
        SetDlgItemInt(optionsPane_,ID_BRUSH_OPACITY,p.opacity,FALSE);
        SetDlgItemInt(optionsPane_,ID_BRUSH_HARDNESS,p.hardness,FALSE);
        SetDlgItemInt(optionsPane_,ID_BRUSH_STABILIZE,p.stabilize,FALSE);
        SetDlgItemInt(optionsPane_,ID_BRUSH_DYNAMICS,p.speed,FALSE);
        SetDlgItemInt(optionsPane_,ID_BRUSH_START_WIDTH,p.startWidth,FALSE);
        SetDlgItemInt(optionsPane_,ID_BRUSH_TAPER,p.taper,FALSE);
        SetDlgItemInt(optionsPane_,ID_BRUSH_PICKUP,p.pickup,FALSE);
        SetDlgItemInt(optionsPane_,ID_BRUSH_GRAIN,p.grain,FALSE);
        update_options();
        return;
    }
    case patternTypeMenu: {
        std::vector<MenuItem> items;
        for(unsigned i=0;i<std::size(patternLabels);++i) items.emplace_back(objectChoiceFirst+i,patternLabels[i]);
        const auto choice=menu(id,items,objectChoiceFirst+int(pattern_));
        if(choice) {pattern_=PatternKind(choice-objectChoiceFirst);update_options();}
        return;
    }
    case patternSizeMenu: {
        std::array<std::wstring,std::size(patternSizes)> captions;
        std::array<MenuItem,std::size(patternSizes)> items{};
        for(unsigned i=0;i<std::size(patternSizes);++i) {
            captions[i]=std::to_wstring(patternSizes[i])+L" px";
            items[i]={objectChoiceFirst+patternSizes[i],captions[i].c_str()};
        }
        const auto choice=menu(id,items,objectChoiceFirst+patternSize_);
        if(choice) {patternSize_=choice-objectChoiceFirst;update_options();}
        return;
    }
    case gradientLinear:case gradientRadial: gradientRadial_=id==gradientRadial;update_options();return;
    case gradientTransparent:case gradientOut: gradientUseOut_=id==gradientOut;update_options();return;
    case fillAll: {
        if(doc_.current().visible) commit_ink({InkKind::fill,true,1,paint_color(),{},{},{}});
        return;
    }
    case shapeMenu:
        command(menu(shapeMenu,shape_items(shapeLine),shapeLine+int(shape_)),0);
        return;
    case textSizeMenu:
        command(menu(textSizeMenu,{{textSizeFirst,L"12 px"},{textSizeFirst+1,L"16 px"},{textSizeFirst+2,L"24 px"},
            {textSizeFirst+3,L"32 px"},{textSizeFirst+4,L"48 px"},{textSizeFirst+5,L"64 px"},
            {textSizeFirst+6,L"96 px"},{textSizeFirst+7,L"128 px"}}),0);
        return;
    case smoothOption: {
        auto& smooth=(tool_==Mode::brush||tool_==Mode::erase||tool_==Mode::clone)?smoothBrush_:antialias_;
        smooth=!smooth;
        note_=smooth?L"부드러운 외곽선":L"가장자리 안티앨리어싱 끔";
        update();return;
    }
    case polygonTool:
        tool_=Mode::polygon;
        note_=L"꼭짓점 클릭 · 시작점, 더블클릭 또는 Enter로 완료 · Backspace로 점 제거";
        SetFocus(view_);
        update();redraw();return;
    case cycleSelection:
        command(tool_==Mode::select?ellipseTool:tool_==Mode::ellipse?lassoTool:
            tool_==Mode::lasso?polygonTool:tool_==Mode::polygon?wandTool:selectTool,0);
        return;
    case pencilTool:
        tool_=Mode::pencil;
        paintSlot_=ui::ColorSlot::primary;
        note_=L"연필 1 px · Alt 스포이드";
        SetFocus(view_);
        update();redraw();return;
    case cloneTool:
        tool_=Mode::clone;
        editingMask_=false;
        note_=L"Ctrl+클릭으로 원본 지정 · 드래그로 복제";
        SetFocus(view_);
        update();redraw();return;
    case clonePick:
        if(tool_==Mode::clone) {
            clonePicking_=!clonePicking_;
            note_=clonePicking_?L"복제할 원본 위치를 클릭하세요.":L"Ctrl+클릭으로 원본 지정 · 드래그로 복제";
            SetFocus(view_);
            update();
        }
        return;
    case cloneSampleMerged:
        if(tool_==Mode::clone&&!painting_) {
            cloneSampleMerged_=!cloneSampleMerged_;
            (void)ui::write_setting(profile,L"CloneSampleMerged",cloneSampleMerged_);
            note_=cloneSampleMerged_?L"보이는 레이어의 합성 이미지에서 복제합니다.":L"활성 레이어에서 복제합니다.";
            update();
        }
        return;
    case brush: case eraser: case selectTool: case picker: case ellipseTool: case lassoTool: case wandTool: case moveTool:
        if(id==brush) paintSlot_=ui::ColorSlot::primary;
        tool_=id==brush?Mode::brush:id==eraser?Mode::erase:id==selectTool?Mode::select:
            id==picker?Mode::picker:id==ellipseTool?Mode::ellipse:id==lassoTool?Mode::lasso:id==wandTool?Mode::wand:Mode::move;
        note_.clear();
        SetFocus(view_);
        update();
        redraw();
        return;
    case selectionMenu: {
        std::vector<MenuItem> saved,remove;
        for(size_t i=0;i<doc_.savedSelections.size();++i) {
            saved.push_back({selectionLoadFirst+int(i),doc_.savedSelections[i].name.c_str()});
            remove.push_back({selectionRemoveFirst+int(i),doc_.savedSelections[i].name.c_str()});
        }
        command(menu(selectionMenu,{{combineFirst,L"바꾸기"},{combineFirst+1,L"더하기  ·  Ctrl"},
            {combineFirst+2,L"빼기  ·  Alt"},{combineFirst+3,L"교차  ·  Ctrl+Alt"},{combineFirst+4,L"대칭 차집합"},
            {0,nullptr},{selectAll,L"모두 선택 (Ctrl+A)"},{invertSelection,L"선택 반전 (Ctrl+I)"},
            {selectGrow,L"선택 넓히기…"},{selectShrink,L"선택 줄이기…"},{selectBorder,L"테두리 선택…"},
            {selectRoundCorners,L"선택 모서리 둥글게…"},{selectFillHoles,L"선택 구멍 채우기"},
            {selectLuma,L"밝기 범위 선택…"},
            {layerCopySelection,L"선택 픽셀을 새 레이어로 복사 (Ctrl+J)"},
            {layerCutSelection,L"선택 픽셀을 잘라 새 레이어로 (Ctrl+Shift+J)"},
            {deselect,L"선택 해제 (Ctrl+D)"},{reselect,L"이전 선택 다시 선택 (Ctrl+Shift+D)"},
            {deletePixels,L"픽셀 지우기 (Delete)"},{0,nullptr},{selectionSave,L"선택 영역 저장…"},
            {selectionLoadMenu,L"저장한 선택 불러오기",saved},{selectionRemoveMenu,L"저장한 선택 삭제",remove}}),0);
        return;
    }
    case selectionSave: {
        if(!mask_) return;
        SelectionNameDialog dialog{ui::DialogAppearance{theme_},L"선택 "+std::to_wstring(doc_.savedSelections.size()+1)};
        if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_SELECTION_NAME),handle,selection_name_dialog,
            reinterpret_cast<LPARAM>(&dialog))!=IDOK) return;
        auto next=doc_;
        save_selection(next,dialog.name,mask_);
        Entry entry;
        entry.title=L"선택 영역 저장";
        entry.other=doc_;
        entry.retained=mask_->mask.size()+mask_->edges.size()*sizeof(Edge);
        push(std::move(entry),L"select-save:"+dialog.name,true);
        doc_=std::move(next);
        update(true,false);
        return;
    }
    case selectionLoadMenu:case selectionRemoveMenu:return;
    case pickerMenu:
        if(tool_==Mode::bucket) {
            command(menu(pickerMenu,{{sampleLayer,L"활성 레이어 샘플"},{sampleMerged,L"합성 이미지 샘플"},
                {0,nullptr},{wandConnected,L"연결된 영역"},{wandGlobal,L"일치하는 색 전부"},{0,nullptr},
                {toleranceFirst,L"허용 오차 0%"},{toleranceFirst+1,L"허용 오차 10%"},
                {toleranceFirst+2,L"허용 오차 20%"},{toleranceFirst+4,L"허용 오차 40%"},
                {toleranceExact,L"허용 오차 직접 지정…"},{0,nullptr},{fillAll,L"안 색으로 채우기 (Shift+Backspace)"}}),0);
            return;
        }
        if(tool_==Mode::picker) {
            command(menu(pickerMenu,{{sampleLayer,L"활성 레이어 샘플"},{sampleMerged,L"합성 이미지 샘플"},
                {0,nullptr},{sampleOne,L"1×1"},{sampleThree,L"3×3"},{sampleFive,L"5×5"}}),0);
            return;
        }
        command(menu(pickerMenu,{{sampleLayer,L"활성 레이어 샘플"},{sampleMerged,L"합성 이미지 샘플"},
            {0,nullptr},{wandConnected,L"마술봉 · 연결된 영역"},{wandGlobal,L"마술봉 · 이미지 전체"},
            {0,nullptr},{toleranceFirst,L"허용 오차 0%"},{toleranceFirst+1,L"허용 오차 10%"},
            {toleranceFirst+2,L"허용 오차 20%"},{toleranceFirst+4,L"허용 오차 40%"},
            {toleranceFirst+6,L"허용 오차 60%"},{toleranceFirst+8,L"허용 오차 80%"},
            {toleranceLast,L"허용 오차 100%"},{toleranceExact,L"허용 오차 직접 지정…"}}),0);
        return;
    case sampleLayer:case sampleMerged:
        (tool_==Mode::bucket?bucketMerged_:sampleMerged_)=id==sampleMerged;
        if(tool_==Mode::picker) {clear_sample_notice();update_canvas_name();}
        return;
    case sampleOne:case sampleThree:case sampleFive:
        sampleRadius_=id-sampleOne;clear_sample_notice();update_options();return;
    case wandConnected:case wandGlobal:
        (tool_==Mode::bucket?bucketGlobal_:globalWand_)=id==wandGlobal;return;
    case toleranceExact: begin_options(OptionMode::tolerance);return;
    case selectGrow:case selectShrink:case selectBorder:
        if(mask_) begin_options(id==selectGrow?OptionMode::grow:id==selectShrink?OptionMode::shrink:OptionMode::selectionBorder);
        return;
    case selectRoundCorners:
        if(mask_) begin_options(OptionMode::roundCorners);
        return;
    case selectLuma:begin_options(OptionMode::luma);return;
    case selectFillHoles:
        if(mask_&&!mask_->mask.empty()) {
            SelectionOp op;
            op.shape=Shape::fillHoles;
            selection_change(std::move(op));
        }
        return;
    case reselect:
        if(!mask_&&record_selection(L"이전 선택 다시 선택",L"select-reselect",deselected_)) {
            polygon_.points.clear();
            redraw();
            update(true,false);
        }
        return;
    case selectAll:case invertSelection:case deselect: {
        polygon_.points.clear();
        if(id==deselect && tool_==Mode::object && objectSelected_) {select_group(0);return;}
        SelectionOp op;
        op.shape=id==selectAll?Shape::all:id==invertSelection?Shape::invert:Shape::clear;
        selection_change(std::move(op));
        return;
    }
    case deletePixels: {
        if(tool_==Mode::object) {
            if(objectSelected_&&doc_.current().vector) {
                if(can_edit_layer()) layer_command(layerRemove,0);
                return;
            }
            if(!mask_) return;
        }
        if(!can_edit_pixels()) return;
        auto& layer=doc_.current();
        if(!layer.image||!layer.visible) return;
        if(mask_) {
            RECT area{};
            if(!IntersectRect(&area,&layer.content,&mask_->bounds)) return;
            // Bound both the work on the UI thread and the size of its undo patch.
            if(size_t(area.right-area.left)*(area.bottom-area.top)<=1024u*1024u) {
                Entry entry;
                entry.title=L"선택 픽셀 지우기";
                auto command=with_layer(L"clear-pixels");
                auto& patch=entry.pixels.emplace();
                patch.layer=doc_.active;
                patch.content=layer.content;
                clear_pixels(*layer.image,*mask_,area,&patch.pixels);
                push(std::move(entry),std::move(command),true);
                refresh_pixels(area);
                update_thumbnail(doc_.active);
                update(true,false);
                return;
            }
        }
        auto job=std::make_unique<Job>(Job::Type::clear);
        job->doc=doc_;
        job->selection=mask_;
        start(std::move(job),L"픽셀 지우는 중…");
        return;
    }
    case brushSize: {
        const auto chosen = menu(brushSize,{{501,L"1 px"},{504,L"4 px"},{512,L"12 px"},{524,L"24 px"},{548,L"48 px"},{596,L"96 px"}});
        if (chosen) {
            diameter_ = chosen-500;
            update();
        }
        return;
    }
    case zoomMode: command(menu(zoomMode,{{zoomFit,L"창에 맞춤"},{zoom100,L"100%"},
        {zoomSelection,L"선택에 맞춤 (Ctrl+2)"}}),0); return;
    case zoomFit: case zoom100:
        fit_ = id == zoomFit; zoom_ = 1; panOffset_ = {};
        refresh_zoom(); return;
    case zoomSelection: {
        const auto bounds=zoom_selection_bounds();
        if(IsRectEmpty(&bounds)) return;
        RECT viewport{};
        GetClientRect(view_,&viewport);
        const int padding=appearance_.px(canvasFitPadding);
        const auto width=std::max(1L,viewport.right-2*padding);
        const auto height=std::max(1L,viewport.bottom-2*padding);
        fit_=false;
        zoom_=std::clamp(std::min(double(width)/(bounds.right-bounds.left),
                                  double(height)/(bounds.bottom-bounds.top)),minZoom,maxZoom);
        panOffset_={};
        const auto r=image_rect();
        const auto centerX=double(bounds.left+bounds.right)/(2*image_->width);
        const auto centerY=double(bounds.top+bounds.bottom)/(2*image_->height);
        panOffset_={viewport.right/2-r.left-LONG(std::lround(centerX*(r.right-r.left))),
                    viewport.bottom/2-r.top-LONG(std::lround(centerY*(r.bottom-r.top)))};
        refresh_zoom();
        return;
    }
    case zoomOut: case zoomIn: {
        RECT a{};
        GetClientRect(view_,&a);
        const auto r = image_rect();
        zoom_at((fit_ ? double(r.right-r.left)/image_->width : zoom_)*(id == zoomIn ? 1.25 : 0.8),
                {a.right/2,a.bottom/2});
        return;
    }
    case imageMenu:
        command(menu(id,{{crop,L"선택 영역으로 자르기"},{trim,L"투명 여백 자르기"},
            {resizeImage,L"이미지 크기 변경…"},{resizeCanvas,L"캔버스 크기 변경…"},{0,nullptr},
            {rotate,L"오른쪽으로 90° 회전"},{rotateCounterclockwise,L"왼쪽으로 90° 회전"},
            {rotateDocument180,L"180° 회전"},{rotateAngle,L"각도 회전…"},{0,nullptr},
            {flipX,L"좌우 뒤집기"},{flipY,L"상하 뒤집기"}}),0);
        return;
    case adjustmentMenu:
        command(menu(id,{{photoAdjust,L"사진 보정…"},{autoLevelFilter,L"자동 레벨…"},
            {manualLevels,L"수동 레벨…"},{manualCurves,L"커브…"},
            {exposureFilter,L"노출…"},{shadowsHighlightsFilter,L"하이라이트·섀도…"},{0,nullptr},
            {whiteBalanceFilter,L"색온도 및 색조…"},{gray,L"흑백"},{invert,L"색 반전"},{0,nullptr},
            {invertAlpha,L"알파 반전\tCtrl+Alt+I"},{colorToAlphaFilter,L"색상을 알파로…"}}),0);
        return;
    case manualLevels:case manualCurves:
        if(can_edit_pixels()&&doc_.current().image) begin_options(id==manualLevels?OptionMode::levels:OptionMode::curves);
        return;
    case effectMenu: {
        const std::wstring repeatLabel=lastEffect_?std::wstring(label(lastEffect_->kind))+L" 반복\tCtrl+F":
            L"마지막 효과 반복\tCtrl+F";
        command(menu(id,{{blurFilter,L"부드러운 흐림…"},{sharpenFilter,L"선명화…"},{0,nullptr},
            {vignetteFilter,L"비네트…"},{posterizeFilter,L"포스터화…"},{thresholdFilter,L"흑백 임계값…"},
            {pixelateFilter,L"모자이크…"},{sepiaFilter,L"세피아…\tCtrl+Shift+E"},{0,nullptr},
            {repeatEffect,repeatLabel.c_str()}}),0);
        return;
    }
    case outputMenu:
        command(menu(id,{{layerFlatten,L"이미지 한 장으로 합치기\tCtrl+Shift+F"},
            {layerStamp,L"합성본 만들고 원본 숨기기"},{0,nullptr},
            {saveAs,L"프로젝트 다른 이름으로 저장…\tCtrl+Shift+S"},
            {exportImage,L"합성 이미지 내보내기…\tCtrl+Alt+S"},
            {exportPreset,L"프리셋 및 미리보기…"},
            {exportSelection,L"선택 영역 내보내기…"},
            {exportLayerSelection,L"활성 레이어의 선택 영역 내보내기…"},{0,nullptr},
            {batchApply,L"현재 편집 일괄 적용…"}}),0);
        return;
    }
    Operation op;
    switch (id) {
    case repeatEffect:
        if(!lastEffect_||!can_edit_pixels()||(!doc_.current().image&&lastEffect_->kind!=Kind::invertAlpha)) return;
        op=*lastEffect_;
        break;
    case photoAdjust:
        if(can_edit_pixels()&&doc_.current().image) begin_options(OptionMode::adjust);
        return;
    case blurFilter:case sharpenFilter:
        if(can_edit_pixels()&&doc_.current().image) begin_options(id==blurFilter?OptionMode::blur:OptionMode::sharpen);
        return;
    case posterizeFilter:
        if(can_edit_pixels()&&doc_.current().image) begin_options(OptionMode::posterize);
        return;
    case thresholdFilter:
        if(can_edit_pixels()&&doc_.current().image) begin_options(OptionMode::threshold);
        return;
    case pixelateFilter:
        if(can_edit_pixels()&&doc_.current().image) begin_options(OptionMode::pixelate);
        return;
    case sepiaFilter:
        if(can_edit_pixels()&&doc_.current().image) begin_options(OptionMode::sepia);
        return;
    case colorToAlphaFilter:
        if(can_edit_pixels()&&doc_.current().image) begin_options(OptionMode::colorToAlpha);
        return;
    case whiteBalanceFilter:
        if(can_edit_pixels()&&doc_.current().image) begin_options(OptionMode::whiteBalance);
        return;
    case exposureFilter:
        if(can_edit_pixels()&&doc_.current().image) begin_options(OptionMode::exposure);
        return;
    case autoLevelFilter:
        if(can_edit_pixels()&&doc_.current().image) begin_options(OptionMode::autoLevel);
        return;
    case shadowsHighlightsFilter:
        if(can_edit_pixels()&&doc_.current().image) begin_options(OptionMode::shadowsHighlights);
        return;
    case vignetteFilter:
        if(can_edit_pixels()&&doc_.current().image) begin_options(OptionMode::vignette);
        return;
    case rotate: op.kind = Kind::rotate; break;
    case rotateCounterclockwise:op.kind=Kind::rotateCounterclockwise;break;
    case rotateDocument180:op.kind=Kind::rotate180;break;
    case rotateAngle: begin_options(OptionMode::rotate);return;
    case flipX: op.kind = Kind::flipX; break;
    case flipY: op.kind = Kind::flipY; break;
    case gray: case invert: case invertAlpha:
        if(!can_edit_pixels()) return;
        op.kind=id==gray?Kind::gray:id==invert?Kind::invert:Kind::invertAlpha;
        break;
    case trim: op.kind = Kind::trim; break;
    case crop:
        if (!mask_) return;
        op.kind = Kind::crop; op.area = mask_->bounds; break;
    case applyCrop:
        if(IsRectEmpty(&cropArea_)) return;
        {
            const auto bounds=doc_.bounds();
            if(EqualRect(&cropArea_,&bounds)) {
                cropArea_={};
                note_=L"선택한 자르기 영역이 전체 캔버스와 같습니다.";
                update();
                redraw();
                return;
            }
        }
        op.kind=Kind::crop;
        op.area=cropArea_;
        break;
    case resizeImage: begin_options(OptionMode::resize);return;
    case resizeCanvas: begin_options(OptionMode::canvas);return;
    default: return;
    }
    auto job=std::make_unique<Job>(Job::Type::transform);
    job->image=image_;
    job->doc=doc_;
    if(id!=applyCrop) job->selection=mask_;
    job->operation=std::move(op);
    start(std::move(job),L"이미지 처리 중…");
}

LRESULT Window::message(UINT msg,WPARAM wp,LPARAM lp) {
    switch (msg) {
    case WM_CREATE: init(); return 0;
    case WM_ACTIVATE:
        if(LOWORD(wp)==WA_INACTIVE) {
            if(altDown_) {altDown_=false;update();}
        }
        if(view_) {if(LOWORD(wp)==WA_INACTIVE) selection_animation(false);else redraw();}
        break;
    case WM_SIZE: layout(); return 0;
    case ui::dock_pane_layout: layout_pane(int(wp));return 0;
    case ui::dock_pane_changed:
        if(panesReady_) {save_panes();layout_workspace();update();}
        return 0;
    case ui::color_picker_drag_end:
        if(wp==colorControl&&lastPaint_&&lastPaint_->preview) recolor_last();
        return 0;
    case ui::color_picker_changed: {
        yield_recovery();
        if(wp==ID_EFFECT_PICKER) {
            if(!settingObjectFields_&&objectProperties_&&effectColorOpen_) {
                objectProperties_->ink.textStyle.effectColor=Pixel(lp);
                ui::set_tool_button_swatch(GetDlgItem(optionsPane_,ID_EFFECT_COLOR),Pixel(lp));
                if(!editing_object()) start_object_draft(false);
                draftDirty_=true;
                redraw();
            }
            return 0;
        }
        if(!image_) return 0;
        update_object_colors();
        if(lastPaint_) recolor_last();
        if(options_&&options_->mode==OptionMode::tolerance&&tool_==Mode::bucket&&options_->seed)
            queue_option_preview();
        const auto px=[&](int size){return appearance_.px(size);};
        const RECT swatches{viewControlsLeft_-px(190),statusTop_+px(7),
            viewControlsLeft_-px(176)+px(19),statusTop_+px(21)};
        InvalidateRect(handle,&swatches,FALSE);
        return 0;
    }
    case ui::color_picker_slot_menu:
        if(wp<paletteModes_.size()) palette_menu(ui::ColorSlot(wp),reinterpret_cast<HWND>(lp));
        return 0;
    case ui::toolbar_rows_changed: layout(); return 0;
    case WM_GETMINMAXINFO: {
        auto& m = *reinterpret_cast<MINMAXINFO*>(lp);
        const auto dpi=GetDpiForWindow(handle);
        RECT minimum{0,0,ui::scale(minToolbarClientWidth,dpi),ui::scale(355,dpi)};
        AdjustWindowRectExForDpi(&minimum,DWORD(GetWindowLongPtrW(handle,GWL_STYLE)),FALSE,
            DWORD(GetWindowLongPtrW(handle,GWL_EXSTYLE)),dpi);
        m.ptMinTrackSize={minimum.right-minimum.left,minimum.bottom-minimum.top};
        MONITORINFO monitor{sizeof(monitor)};
        if(GetMonitorInfoW(MonitorFromWindow(handle,MONITOR_DEFAULTTONEAREST),&monitor))
            m.ptMinTrackSize.x=std::min(m.ptMinTrackSize.x,monitor.rcWork.right-monitor.rcWork.left);
        return 0;
    }
    case WM_DISPLAYCHANGE:
        canvas_={};
        redraw();
        return 0;
    case WM_DPICHANGED:
        style();
        canvas_.clear_transform();
        canvas_ = {};
        ui::apply_dpi_rect(handle,*reinterpret_cast<const RECT*>(lp));
        layout();
        return 0;
    case WM_SETTINGCHANGE: style(); layout(); return 0;
    case WM_FONTCHANGE: fontListStale_=true; return 0;
    case WM_ERASEBKGND: return 1;
    case WM_MEASUREITEM:
        if(wp==listLayers) {
            auto& item=*reinterpret_cast<MEASUREITEMSTRUCT*>(lp);
            item.itemHeight=pane(layersPane).ui().px(item.itemID<layerRows_.size()&&layerRows_[item.itemID]<0?26:45);
            return TRUE;
        }
        if(wp==listHistory) {reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->itemHeight=pane(historyPane).ui().px(25);return TRUE;}
        break;
    case WM_DRAWITEM:
        if(wp==listLayers) {paint_layer_row(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));return TRUE;}
        if(wp==listHistory) {paint_history_row(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));return TRUE;}
        break;
    case WM_NOTIFY:
        if(lp && reinterpret_cast<const NMHDR*>(lp)->code==ui::pane_resize) {
            resize_panel(*reinterpret_cast<const ui::PaneResize*>(lp));
            return 0;
        }
        if(const auto* notify=reinterpret_cast<const NMHDR*>(lp);notify&&notify->hwndFrom==tabsControl_.window()) {
            if(notify->code==TCN_SELCHANGE) {
                const auto index=tabsControl_.selected();
                if(index>=0) switch_tab(size_t(index));
                return 0;
            }
            if(notify->code==ui::tab_close_requested) {
                yield_recovery();
                const auto index=reinterpret_cast<const ui::TabCloseNotification*>(notify)->index;
                if(index>=0&&!busy_&&!editing_options()) {
                    switch_tab(size_t(index));
                    if(activeTab_==size_t(index)) close_document(false);
                }
                return 0;
            }
        }
        break;
    case WM_CTLCOLORLISTBOX: {
        const auto dc = reinterpret_cast<HDC>(wp);
        SetTextColor(dc,appearance_.colors().text);
        SetBkColor(dc,appearance_.colors().surface);
        return reinterpret_cast<LRESULT>(appearance_.surface_brush());
    }
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        const auto dc = BeginPaint(handle,&ps);
        RECT a{};
        GetClientRect(handle,&a);
        const auto& c = appearance_.colors();
        const auto px = [&](int v) { return appearance_.px(v); };
        const auto cursorField=cursor_status_bounds();
        if(ps.rcPaint.top>=cursorField.top&&ps.rcPaint.bottom<=cursorField.bottom&&
           ps.rcPaint.left>=cursorField.left&&ps.rcPaint.right<=cursorField.right) {
            ui::fill(dc,ps.rcPaint,c.subtle);
            paint_cursor_status(dc,cursorField);
            EndPaint(handle,&ps);
            return 0;
        }
        if(ps.rcPaint.top<mainBarHeight_) {
            ui::paint_toolbar(dc,{0,0,a.right,mainBarHeight_},appearance_,{});
            toolbar_.paint(dc);
        }
        if(ps.rcPaint.top<statusTop_&&ps.rcPaint.bottom>barHeight_)
            ui::fill(dc,{0,barHeight_,a.right,statusTop_},c.canvas);
        if(ps.rcPaint.bottom<=statusTop_) {
            EndPaint(handle,&ps);
            return 0;
        }
        ui::paint_toolbar(dc,{0,statusTop_,a.right,a.bottom},appearance_,{viewControlsLeft_},true);
        const bool invalid=options_&&!options_->issue.message.empty();
        std::wstring left=invalid?options_->issue.message:note_;
        if(left.empty()&&pickerPoint_) left=pickerPreview_;
        if (left.empty() && image_) left = std::to_wstring(image_->width)+L" × "+std::to_wstring(image_->height)+L" px";
        if(note_.empty() && mask_) left+=L"  ·  선택 "+
            std::to_wstring(mask_->bounds.right-mask_->bounds.left)+L" × "+
            std::to_wstring(mask_->bounds.bottom-mask_->bounds.top)+L" px";
        if(note_.empty() && editingMask_) left+=L"  ·  마스크 편집";
        if(note_.empty()&&viewingMask_) left+=L"  ·  마스크만 보기 (Esc)";
        appearance_.text(dc,{px(12),statusTop_,image_?cursorField.left-px(8):viewControlsLeft_-px(8),a.bottom},
                         left.c_str(),ui::Type::caption,invalid?c.error:c.text,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
        if (image_) {
            paint_cursor_status(dc,cursorField);
            if(ps.rcPaint.right<=cursorField.right) {
                EndPaint(handle,&ps);
                return 0;
            }
            const auto r = image_rect();
            const auto ratio = int(std::round((fit_ ? double(r.right-r.left)/image_->width : zoom_)*100));
            const int toolSize=tool_==Mode::picker||temporary_picker()?2*sampleRadius_+1:
                tool_==Mode::pencil?1:tool_==Mode::pattern?patternSize_:diameter_;
            const auto tools = std::to_wstring(toolSize)+L" px  ·  "+
                (fit_ ? L"맞춤 "+std::to_wstring(ratio)+L"%" : std::to_wstring(ratio)+L"%")+
                (canvas_.hardware() ? L"  ·  GPU" : L"  ·  CPU");
            const RECT swatch{viewControlsLeft_-px(190),statusTop_+px(7),
                viewControlsLeft_-px(176),statusTop_+px(21)};
            ui::paint_color_swatch(dc,swatch,appearance_,inside());
            auto outline=swatch;OffsetRect(&outline,px(19),0);
            ui::paint_color_swatch(dc,outline,appearance_,outside());
            appearance_.text(dc,{outline.right+px(6),statusTop_,viewControlsLeft_-px(8),a.bottom},tools.c_str(),
                             ui::Type::caption,c.muted,DT_RIGHT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
        }
        EndPaint(handle,&ps);
        return 0;
    }
    case WM_COMMAND: if(!liveProcess&&!playback) command(LOWORD(wp),HIWORD(wp)); return 0;
    case showZoom: {
        if(!playback||!playback->started||!image_) return 0;
        const auto c=playback->camera;
        RECT client{};
        GetClientRect(view_,&client);
        const auto pad=appearance_.px(canvasFitPadding);
        const double w=std::max(1L,client.right-2*pad),h=std::max(1L,client.bottom-2*pad);
        const double fit=std::min({1.,w/image_->width,h/image_->height});
        if(lp) {
            playback->fromScale=fit_?fit:zoom_;
            playback->fromX=image_->width*.5-panOffset_.x/playback->fromScale;
            playback->fromY=image_->height*.5-panOffset_.y/playback->fromScale;
        }
        const double target=c.height?std::clamp(h/c.height,fit,maxZoom):fit;
        const double t=c.ms?std::min(1.,double(wp)/c.ms):1.;
        const auto k=t*t*(3.-2.*t);
        zoom_=playback->fromScale*std::pow(target/playback->fromScale,k);
        const double x=std::lerp(playback->fromX,c.height?double(c.x):image_->width*.5,k);
        const double y=std::lerp(playback->fromY,c.height?double(c.y):image_->height*.5,k);
        fit_=!c.height&&t==1.;
        panOffset_={LONG(std::round((image_->width*.5-x)*zoom_)),LONG(std::round((image_->height*.5-y)*zoom_))};
        redraw();
        UpdateWindow(view_);
        return 1;
    }
    case showFrame: {
        if(!playback) return 0;
        auto frame=playback->pending.exchange(nullptr);
        if(!frame) return 0;
        if(!playback->started) {
            auto preview=allocate(frame->width,frame->height);
            std::memcpy(preview->pixels.get(),frame->pixels.get(),frame->count()*sizeof(Pixel));
            reset_document(make_document(preview),preview,playback->path,0);
            playback->started=true;
            update(true);
        } else {
            if(!image_||frame->width!=image_->width||frame->height!=image_->height) return 0;
            RECT area=frame->bounds();
            if(IntersectRect(&area,&area,&playback->dirty))
                for(int y=area.top;y<area.bottom;++y)
                    std::memcpy(image_->row(y)+area.left,frame->row(y)+area.left,(area.right-area.left)*sizeof(Pixel));
        }
        playback->frame=wp;
        playback->total=size_t(lp);
        redraw(playback->dirty);
        UpdateWindow(view_);
        show_status();
        return 1;
    }
    case initialOpen:
        if(liveProcess) {
            busy_=true;
            update();
            if(!SetTimer(handle,liveTimer,80,nullptr)||!SetPropW(handle,live::ready,liveProcess))
                DestroyWindow(handle);
            return 0;
        }
        if(startPath.empty()) restore_latest(true);else open_path(std::move(startPath));
        return 0;
    case live::frame: {
        if(!liveProcess||wp>maxSide||lp<=0||lp>maxSide||!size_valid(int(wp),int(lp))) return 0;
        const auto bytes=size_t(wp)*lp*sizeof(Pixel);
        const auto name=live::mapping(GetProcessId(liveProcess),bytes);
        auto mapping=OpenFileMappingW(FILE_MAP_READ,FALSE,name.c_str());
        if(!mapping) return 0;
        auto data=MapViewOfFile(mapping,FILE_MAP_READ,0,0,bytes);
        CloseHandle(mapping);
        if(!data) return 0;
        const bool resize=!image_||image_->width!=int(wp)||image_->height!=int(lp);
        std::shared_ptr<Image> frame;
        try {frame=resize?allocate(int(wp),int(lp)):image_;}
        catch(...) {UnmapViewOfFile(data);return 0;}
        std::memcpy(frame->pixels.get(),data,bytes);
        UnmapViewOfFile(data);
        if(resize) {
            if(image_) finish_close_document();
            reset_document(make_document(frame),frame,{},0);
            update(true);
        }
        note_=std::to_wstring(wp)+L" × "+std::to_wstring(lp)+L" px  ·  CLI 실시간 미리보기  ·  "+std::to_wstring(liveFrames++);
        RECT status{};
        GetClientRect(handle,&status);
        status.top=statusTop_;
        InvalidateRect(handle,&status,FALSE);
        redraw(frame->bounds());
        UpdateWindow(view_);
        return 1;
    }
    case WM_TIMER:
        if(wp==liveTimer&&liveProcess) {
            if(WaitForSingleObject(liveProcess,0)==WAIT_TIMEOUT) return 0;
            DWORD code=1;
            GetExitCodeProcess(liveProcess,&code);
            CloseHandle(liveProcess);
            liveProcess=nullptr;
            RemovePropW(handle,live::ready);
            KillTimer(handle,liveTimer);
            busy_=false;
            if(code!=0) {DestroyWindow(handle);return 0;}
            if(image_) finish_close_document();
            open_path(std::move(startPath));
            return 0;
        }
        if(wp==recoveryTimer) {
            KillTimer(handle,recoveryTimer);
            recoveryWake_=0;
            try {recovery_tick();}
            catch(...) {schedule_recovery(5000);throw;}
            schedule_recovery(5000);
            return 0;
        }
        if(wp==zoomFrameTimer) {
            if(zoomPending_) {lastZoomFrame_=0;refresh_zoom();}
            return 0;
        }
        if(wp==compositeReleaseTimer) {release_composite();return 0;}
        if(wp==zoomNameTimer) {KillTimer(handle,zoomNameTimer);update_canvas_name();return 0;}
        if(wp==optionTimer) {KillTimer(handle,optionTimer);optionQueued_=false;launch_option_preview();return 0;}
        break;
    case layerPreviewQueued:
        if(optionQueued_&&options_&&options_->mode==OptionMode::layer) {
            KillTimer(handle,optionTimer);
            optionQueued_=false;
            launch_option_preview();
        }
        return 0;
    case jobDone: {
        completed(std::unique_ptr<Job>(reinterpret_cast<Job*>(lp)));
        if(!busy_&&std::exchange(copyPending_,false)) {
            const int paste=std::exchange(queuedPaste_,0);
            const auto expected=std::exchange(copiedClipboard_,std::nullopt);
            if(paste&&expected&&!closePending_&&IsWindow(handle)) {
                if(expected->owner==handle) clipboard_command(paste,expected);
                else {note_=L"클립보드가 바뀌었습니다. 다시 붙여넣으세요.";update();}
            }
        }
        if(!busy_&&!recovery_&&!optionRunning_&&std::exchange(closePending_,false)&&IsWindow(handle))
            PostMessageW(handle,WM_CLOSE,0,0);
        return 0;
    }
    case droppedLayers:
        handle_drop(reinterpret_cast<HDROP>(wp),true);
        return 0;
    case WM_DROPFILES: {
        const auto drop=reinterpret_cast<HDROP>(wp);
        const auto target=pane(layersPane).window();
        RECT bounds{};
        POINT point{};
        const bool intoLayers=IsWindowVisible(target)&&GetWindowRect(target,&bounds)&&
            DragQueryPoint(drop,&point)&&ClientToScreen(handle,&point)&&PtInRect(&bounds,point);
        handle_drop(drop,intoLayers);
        return 0;
    }
    case WM_CLOSE:
        if(playback) playback->cancel.request_stop();
        if(opening_&&taskStop_) taskStop_->request_stop();
        if(liveProcess) DestroyWindow(handle);else close_document(true);
        return 0;
    case WM_DESTROY:
        if(toolCursor_) DestroyCursor(toolCursor_);
        clear_recovery();
        PostQuitMessage(0);
        return 0;
    default: break;
    }
    return DefWindowProcW(handle,msg,wp,lp);
}

LRESULT Window::canvas_message(UINT msg,WPARAM wp,LPARAM lp) {
#ifdef FW3_TIMING_TEST
    CanvasTiming timing(msg,wp,lp);
#endif
    switch (msg) {
    case WM_SIZE:
        follow_picker();
        if(fit_&&image_) SetTimer(handle,zoomNameTimer,100,nullptr);
        redraw(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        const auto dc=BeginPaint(view_,&ps);
        const auto before = canvas_.hardware();
        try { render(dc,ps.rcPaint); }
        catch (...) { RECT a{}; GetClientRect(view_,&a); ui::fill(dc,a,appearance_.colors().canvas); }
        EndPaint(view_,&ps);
        if (before != canvas_.hardware()) {
            RECT area{};
            GetClientRect(handle,&area);
            area.top = statusTop_;
            InvalidateRect(handle,&area,FALSE);
        }
        return 0;
    }
    case WM_SETCURSOR: {
        LPCWSTR cursor=panning_?IDC_SIZEALL:IDC_ARROW;
        if(editing_object()&&!panning_) {
            SetCursor(LoadCursorW(nullptr,objectProperties_->ink.kind==InkKind::text?IDC_IBEAM:IDC_ARROW));
            return TRUE;
        }
        if(image_&&!foreground_busy()&&!panning_&&!viewingMask_) {
            cursor=tool_==Mode::object?IDC_ARROW:tool_==Mode::move?IDC_SIZEALL:IDC_CROSS;
            POINT p{};GetCursorPos(&p);ScreenToClient(view_,&p);
            const bool dragging=transforming_.handle!=noHandle;
            const auto frame=dragging?transforming_.frame:transform_frame();
            const bool combining=selection_tool(tool_)&&combine_!=Combine::replace;
            const auto at=MAKELPARAM(p.x,p.y);
            int hit=dragging?transforming_.handle:combining?noHandle:hit_handle(frame,at);
            if(hit==noHandle&&frame.crop&&PtInRect(&frame.bounds,point(at))) hit=moveHandle;
            if(hit==moveHandle) cursor=IDC_SIZEALL;
            else if(hit==rotateHandle) cursor=IDC_CROSS;
            else if(hit!=noHandle) {
                const LPCWSTR resize[]{IDC_SIZEWE,IDC_SIZENWSE,IDC_SIZENS,IDC_SIZENESW};
                const auto box=screen_box(frame,dragging?transforming_.result:identityAffine);
                const auto a=box.handles[hit],b=box.handles[(hit+4)%8];
                const int direction=int(std::lround(std::atan2(a.y-b.y,a.x-b.x)*4/3.141592654f));
                cursor=resize[(direction+4)%4];
            }
        }
        const auto base=LoadCursorW(nullptr,cursor);
        SetCursor(image_&&!foreground_busy()&&!panning_&&!viewingMask_?tool_cursor(base):base);
        return TRUE;
    }
    case WM_TIMER:
        if(wp==antsTimer && antsRunning_) {
            if(stationary_selection()) {
                const auto dirty=selection_dirty();
                InvalidateRect(view_,&dirty,FALSE);
            } else redraw();
            return 0;
        }
        break;
    case WM_LBUTTONDOWN: case WM_MBUTTONDOWN: pointer_down(msg,lp); return 0;
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK:
        if((paint_tool()||temporary_picker())&&!editing_options()&&!GetCapture()) {
            pointer_down(WM_RBUTTONDOWN,lp);
            rightGesture_=GetCapture()==view_;
        }
        return 0;
    case WM_LBUTTONDBLCLK:
        if(viewingMask_) return 0;
        if(tool_==Mode::polygon&&!editing_options()) {
            if(image_&&!busy_&&!panning_&&!polygon_.points.empty()) polygon_click(lp,true);
            return 0;
        }
        if(tool_!=Mode::object) {pointer_down(WM_LBUTTONDOWN,lp);return 0;}
        if(editing_options()) {pointer_down(WM_LBUTTONDOWN,lp);return 0;}
        if(image_&&!busy_&&transforming_.handle==noHandle) {
            POINT seed{};
            const auto index=pick_object(lp,&seed);
            if(index<doc_.layers.size()) {
                select_object(index,seed);
                if(doc_.current().vector) edit_vector();
                else redraw();
            }
        }
        return 0;
    case WM_MOUSEMOVE:
        clear_picker_point();
        if(!trackingCursor_) {
            TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,view_,0};
            trackingCursor_=TrackMouseEvent(&track)!=FALSE;
        }
        cursorPosition_=POINT{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        if(image_&&!panning_) {
            const auto field=cursor_status_bounds();
            InvalidateRect(handle,&field,FALSE);
        }
        if(textSelecting_) select_canvas_text(lp,false);
        else pointer_move(lp,wp);
        if(selection_hint_mode()!=Combine::replace) redraw();
        return 0;
    case WM_MOUSELEAVE:
        trackingCursor_=false;
        cursorPosition_.reset();
        if(image_) {
            const auto field=cursor_status_bounds();
            InvalidateRect(handle,&field,FALSE);
        }
        if(selection_tool(tool_)) redraw();
        return 0;
    case WM_RBUTTONUP: case WM_LBUTTONUP: case WM_MBUTTONUP:
        if((msg==WM_RBUTTONUP)!=rightGesture_) return 0;
        rightGesture_=false;
        if(textSelecting_) {
            select_canvas_text(lp,false);
            textSelecting_=false;
            ReleaseCapture();
        } else {pointer_move(lp,wp);pointer_up();}
        return 0;
    case WM_CAPTURECHANGED:
        rightGesture_=false;
        textSelecting_=false;
        if(transforming_.handle!=noHandle) {transforming_={};layout_options();redraw();}
        else pointer_up();
        return 0;
    case WM_MOUSEWHEEL:
        if (image_ && !foreground_busy() && !painting_ && !moving_ && !choosing_ && !drawingShape_ &&
            transforming_.handle==noHandle) {
            POINT a{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            ScreenToClient(view_,&a);
            const auto r = image_rect();
            zoom_at((fit_ ? double(r.right-r.left)/image_->width : zoom_)*
                std::pow(1.25,double(GET_WHEEL_DELTA_WPARAM(wp))/WHEEL_DELTA),a);
        }
        return 0;
    case WM_SYSKEYUP:case WM_SYSKEYDOWN:
        if(wp==VK_MENU) {
            altDown_=msg==WM_SYSKEYDOWN;
            if(alt_picker_tool()) {
                update();return 0;
            }
            if(drawingShape_) {update_shape_drag(shapePointer_);return 0;}
            if(transforming_.handle!=noHandle) {
                update_transform(transforming_.lastPosition,transform_modifiers());return 0;
            }
            if(selection_tool(tool_)&&cursorPosition_) redraw();
        }
        break;
    case WM_KILLFOCUS: if(altDown_) {altDown_=false;update();} break;
    case WM_KEYUP:
        if((wp==VK_CONTROL||wp==VK_MENU)&&selection_tool(tool_)&&cursorPosition_) redraw();
        if(wp==VK_SHIFT&&!polygon_.points.empty()) {redraw();return 0;}
        if((wp==VK_SHIFT||wp==VK_CONTROL) && transforming_.handle!=noHandle) {
            update_transform(transforming_.lastPosition,transform_modifiers());return 0;
        }
        break;
    case WM_KEYDOWN:
        if(wp!=VK_CONTROL&&wp!=VK_SHIFT&&wp!=VK_MENU) yield_recovery();
        if((wp==VK_CONTROL||wp==VK_MENU)&&selection_tool(tool_)&&cursorPosition_) redraw();
        if(viewingMask_&&wp==VK_ESCAPE) {set_mask_view(false);return 0;}
        if(editing_options()) return 0;
        if(picker_key(wp)) return 0;
        if(!busy_&&!polygon_.points.empty()) {
            if(wp==VK_RETURN) {finish_polygon();return 0;}
            if(wp==VK_ESCAPE) {polygon_.points.clear();redraw();return 0;}
            if(wp==VK_BACK) {polygon_.points.pop_back();redraw();return 0;}
            if(wp==VK_SHIFT) {redraw();return 0;}
        }
        if(tool_==Mode::crop&&!busy_&&(wp==VK_RETURN||wp==VK_ESCAPE)) {
            if(choosing_||transforming_.handle!=noHandle) {
                if(wp==VK_ESCAPE) {
                    choosing_=false;
                    transforming_={};
                    ReleaseCapture();
                    layout_options();
                    redraw();
                }
            } else command(wp==VK_RETURN?ID_OBJECT_APPLY:ID_OBJECT_CANCEL,0);
            return 0;
        }
        if(wp==VK_ESCAPE&&nudging_) {queuedNudges_.clear();return 0;}
        if(wp==VK_ESCAPE && !busy_) {
            if(groupMoving_||groupChoosing_) {
                groupMoving_=groupChoosing_=false;
                ReleaseCapture();layout_options();redraw();
                return 0;
            }
            if(clonePicking_) {
                clonePicking_=false;
                note_=L"Ctrl+클릭으로 원본 지정 · 드래그로 복제";
                update();
            } else if(choosing_ || moving_ || drawingShape_ || transforming_.handle!=noHandle) {
                choosing_=moving_=drawingShape_=false;transforming_={};ReleaseCapture();layout_options();redraw();
            }
            else if(mask_||objectSelected_) command(deselect,0);
            return 0;
        }
        if(transforming_.handle!=noHandle && (wp==VK_SHIFT||wp==VK_CONTROL)) {
            update_transform(transforming_.lastPosition,transform_modifiers());return 0;
        }
        if(image_&&(!busy_||nudging_)&&!moving_&&!choosing_&&!drawingShape_&&polygon_.points.empty()&&transforming_.handle==noHandle&&
            (tool_==Mode::move||tool_==Mode::object||selection_tool(tool_)) && wp>=VK_LEFT && wp<=VK_DOWN) {
            const int step=(GetKeyState(VK_SHIFT)&0x8000)?10:1;
            const POINT delta{wp==VK_LEFT?-step:wp==VK_RIGHT?step:0,wp==VK_UP?-step:wp==VK_DOWN?step:0};
            if(tool_==Mode::object&&std::popcount(objectGroup_)>1) {
                if(!busy_) group_command(L"move:"+std::to_wstring(delta.x)+L","+std::to_wstring(delta.y));
            } else if(nudging_) queuedNudges_.push_back(delta);
            else nudge(delta);
            return 0;
        }
        break;
    }
    return DefWindowProcW(view_,msg,wp,lp);
}

LRESULT CALLBACK Window::main_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    auto* owner = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        owner = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        owner->handle = hwnd;
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(owner));
    }
    if (!owner) return DefWindowProcW(hwnd,msg,wp,lp);
    try { return owner->message(msg,wp,lp); }
    catch (const std::exception& ex) {
        const auto* what = ex.what();
        std::wstring error(what,what+std::strlen(what));
        if(msg==WM_CREATE) {
            MessageBoxW(hwnd,error.c_str(),profile,MB_OK|MB_ICONERROR);
            return -1;
        }
        owner->report_error(std::move(error));
        return 0;
    }
}

LRESULT CALLBACK Window::canvas_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    auto* owner = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        owner = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        owner->view_ = hwnd;
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(owner));
    }
    if (!owner) return DefWindowProcW(hwnd,msg,wp,lp);
    try { return owner->canvas_message(msg,wp,lp); }
    catch (const std::exception&) {
        auto patch = std::exchange(owner->painting_,std::nullopt);
        // The exception path detaches painting_ before pointer_up can clear this stroke.
        owner->clear_stroke_sources();
        owner->strokeStabilizer_.reset();
        if(owner->beforeStroke_) {
            const bool direct=owner->image_==owner->doc_.current().image;
            owner->doc_=std::move(*owner->beforeStroke_);
            owner->beforeStroke_.reset();
            if(direct) {
                owner->image_=composite(owner->doc_);
                owner->canvas_.reset();
                owner->redraw();
            } else owner->refresh_pixels(owner->doc_.bounds());
        } else if(patch&&patch->pixels.bytes()) {
            owner->refresh_pixels(patch->swap(owner->doc_));
        }
        owner->pointer_up();
        owner->report_error(L"편집을 적용하지 못했습니다.");
        return 0;
    }
}
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show) {
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES|ICC_WIN95_CLASSES|ICC_TAB_CLASSES};
    InitCommonControlsEx(&controls);
    Window state;
    int argc{};
    if (auto argv = CommandLineToArgvW(GetCommandLineW(),&argc)) {
        if(argc==4&&std::wstring_view(argv[1])==L"--live-preview") {
            state.liveProcess=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,wcstoul(argv[2],nullptr,10));
            if(!state.liveProcess) {LocalFree(argv);return 1;}
            state.startPath=argv[3];
            show=SW_SHOWMAXIMIZED;
        } else if (argc > 1) state.startPath = argv[1];
        LocalFree(argv);
    }
    WNDCLASSW main{};
    main.lpfnWndProc = Window::main_proc;
    main.hInstance = instance;
    main.hIcon = LoadIconW(instance,MAKEINTRESOURCEW(1));
    main.hCursor = LoadCursorW(nullptr,IDC_ARROW);
    main.lpszClassName = windowClass;
    WNDCLASSW view = main;
    view.style=CS_DBLCLKS;
    view.hIcon = nullptr;
    view.lpfnWndProc = Window::canvas_proc;
    view.lpszClassName = canvasClass;
    if (!RegisterClassW(&main) || !RegisterClassW(&view)) return 1;
    const UINT dpi = GetDpiForSystem();
    const HWND hwnd = CreateWindowExW(0,windowClass,profile,WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
        CW_USEDEFAULT,CW_USEDEFAULT,ui::scale(initialWindowWidth,dpi),ui::scale(740,dpi),nullptr,nullptr,instance,&state);
    if (!hwnd) return 1;
    ui::show_window(hwnd, profile, show);
    fw3::ipc::extend(hwnd,&state,R"(,"canvas info","canvas snapshot","brush","undo","redo")",
        [](void* context,std::string_view cmd,fw3::ipc::Reply& reply) {
            static_cast<Window*>(context)->ipc_command(cmd,reply);
        });
    if(state.liveProcess) {ShowWindow(hwnd,SW_SHOWMAXIMIZED);SetForegroundWindow(hwnd);}
    UpdateWindow(hwnd);
    ACCEL keys[] = {
        {FVIRTKEY|FCONTROL,'O',open},{FVIRTKEY|FCONTROL,'S',saveFile},
        {FVIRTKEY|FCONTROL|FSHIFT,'S',saveAs},{FVIRTKEY|FCONTROL,'N',makeNew},
        {FVIRTKEY|FCONTROL,'W',closeTab},{FVIRTKEY|FCONTROL,VK_TAB,nextTab},
        {FVIRTKEY|FCONTROL|FSHIFT,VK_TAB,previousTab},
        {FVIRTKEY|FCONTROL,'Z',undo},{FVIRTKEY|FCONTROL,'Y',redo},
        {FVIRTKEY|FCONTROL,'C',copyPixels},{FVIRTKEY|FCONTROL,'X',cutPixels},
        {FVIRTKEY|FCONTROL,'V',pastePixels},{FVIRTKEY|FCONTROL|FSHIFT,'V',pasteLayer},
        {FVIRTKEY|FCONTROL|FALT,'V',pasteInPlace},
        {FVIRTKEY|FCONTROL|FALT,'C',copyMerged},{FVIRTKEY|FCONTROL,'J',layerCopySelection},
        {FVIRTKEY|FCONTROL|FSHIFT,'J',layerCutSelection},
        {FVIRTKEY|FCONTROL|FSHIFT,'Z',redo},{FVIRTKEY|FCONTROL|FSHIFT,'C',recipeCopy},
        {FVIRTKEY|FCONTROL|FSHIFT,'N',layerAdd},{FVIRTKEY,VK_F2,smartEdit},
        {FVIRTKEY|FCONTROL|FSHIFT,'F',layerFlatten},
        {FVIRTKEY|FCONTROL,'F',repeatEffect},
        {FVIRTKEY|FCONTROL|FSHIFT,'E',sepiaFilter},
        {FVIRTKEY|FCONTROL|FALT,'S',exportImage},{FVIRTKEY|FCONTROL,'A',selectAll},
        {FVIRTKEY|FCONTROL,'I',invertSelection},{FVIRTKEY|FCONTROL|FALT,'I',invertAlpha},
        {FVIRTKEY|FCONTROL,'D',deselect},{FVIRTKEY|FCONTROL|FSHIFT,'D',reselect},{FVIRTKEY,VK_DELETE,deletePixels},
        {FVIRTKEY,'K',picker},{FVIRTKEY,'B',brush},{FVIRTKEY,'P',pencilTool},{FVIRTKEY,'E',eraser},{FVIRTKEY,'M',moveTool},
        {FVIRTKEY,'S',selectTool},{FVIRTKEY|FSHIFT,'S',cycleSelection},
        {FVIRTKEY,'V',objectTool},{FVIRTKEY|FCONTROL,'T',freeTransform},
        {FVIRTKEY,'C',cropTool},
        {FVIRTKEY,'L',lassoTool},{FVIRTKEY|FSHIFT,'L',polygonTool},
        {FVIRTKEY,'T',textTool},{FVIRTKEY,'O',shapeTool},
        {FVIRTKEY,'F',bucketTool},{FVIRTKEY,'G',gradientTool},{FVIRTKEY,'X',swapInk},
        {FVIRTKEY|FSHIFT,VK_BACK,fillAll},
        {FVIRTKEY|FCONTROL,VK_OEM_7,gridDisplay},{FVIRTKEY|FCONTROL|FSHIFT,VK_OEM_7,gridSnap},
        {FVIRTKEY|FCONTROL|FSHIFT,'G',pixelGridDisplay},
        {FVIRTKEY,VK_F7,foldColors},{FVIRTKEY,VK_F8,showLayers},{FVIRTKEY,VK_F9,history},
        {FVIRTKEY|FCONTROL,VK_OEM_PLUS,zoomIn},{FVIRTKEY|FCONTROL|FSHIFT,VK_OEM_PLUS,zoomIn},
        {FVIRTKEY|FCONTROL,VK_OEM_MINUS,zoomOut},{FVIRTKEY|FCONTROL,VK_ADD,zoomIn},{FVIRTKEY|FCONTROL,VK_SUBTRACT,zoomOut},
        {FVIRTKEY|FCONTROL,'0',zoomFit},{FVIRTKEY|FCONTROL,'1',zoom100},{FVIRTKEY|FCONTROL,'2',zoomSelection},
    };
    const auto accel = CreateAcceleratorTableW(keys,int(std::size(keys)));
    MSG msg{};
    while (GetMessageW(&msg,nullptr,0,0)>0) {
        if(state.show_key(msg)) continue;
        if(state.dispatch_alt(msg)) continue;
        if(state.dispatch_object_keys(msg)) continue;
        if (!state.editing_options() && !state.text_target(msg.hwnd) && TranslateAcceleratorW(hwnd,accel,&msg)) continue;
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_TAB &&
            IsDialogMessageW(GetAncestor(msg.hwnd,GA_ROOT),&msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (accel) DestroyAcceleratorTable(accel);
    return int(msg.wParam);
}
