#include "canvas.hpp"
#include "canvas_navigation.hpp"
#include "connectors.hpp"
#include "console_edit.hpp"
#include "design_clipboard.hpp"
#include "icon_picker.hpp"
#include "icons.hpp"
#include "history.hpp"
#include "tools.hpp"
#include "layer_picker.hpp"
#include "library.hpp"
#include <atomic>
#include <thread>
#include "preview.hpp"
#include "shape_image.hpp"
#include "shortcuts.hpp"
#include "Fw3ColorPicker.hpp"
#include "Fw3Save.hpp"
#include "Fw3Tabs.hpp"
#include "resource.h"

#include <algorithm>
#include <charconv>
#include <commdlg.h>
#include <cmath>
#include <deque>
#include <iterator>
#include <numeric>
#include <sstream>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <gdiplus.h>
#include <imm.h>
#include <uxtheme.h>
#include <windowsx.h>
#include <winrt/base.h>
#include <oleacc.h>

namespace fw3::design { bool edit_nodes(HWND hwnd,ui::Theme theme,Shape& shape); }

namespace {
namespace design = fw3::design;
namespace ui = fw3::ui;
namespace fs = std::filesystem;
using design::Document;
using design::CoordinateMode;
using design::Kind;
using design::Point;
using design::Shape;
using design::BatchUndo;
using design::Edit;
using design::MoveUndo;
using design::ShapeAction;
using design::ShapeUndo;
using design::StackUndo;
using Icon = ui::ToolIcon;

constexpr wchar_t windowClass[] = L"FW3Design.Window";
constexpr wchar_t appName[] = L"FW3 Design";
constexpr wchar_t canvasClass[] = L"FW3Design.Canvas";
constexpr COMDLG_FILTERSPEC files[]{{L"FW3 Design 문서 (*.fw3design; *.json)", L"*.fw3design;*.json"}, {L"모든 파일", L"*.*"}};
constexpr COMDLG_FILTERSPEC imageFiles[]{{L"이미지 파일", L"*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff"}};
constexpr ui::SaveFormat saveFormats[]{{1, L"FW3 Design 문서", L"*.fw3design", L"fw3design"},
                                       {2, L"FW3 Design JSON", L"*.json", L"json"}};
constexpr DWORD previewBackground = 1, previewScale = 2, previewRange = 3;
constexpr ui::SaveChoice previewRanges[]{{1, L"객체에 맞추기"}, {0, L"아트보드 전체"}};
constexpr ui::SaveChoice previewBackgrounds[]{{0, L"현재 테마 배경"}, {1, L"투명 배경"}};
constexpr ui::SaveChoice previewScales[]{{1, L"1배"}, {2, L"2배"}, {3, L"3배"}, {4, L"4배"}};
constexpr ui::SaveOption previewOptions[]{
    {previewRange, L"출력 범위", previewRanges, 1},
    {previewBackground, L"배경", previewBackgrounds, 0},
    {previewScale, L"출력 배율 (최대 3072px)", previewScales, 2}
};
constexpr ui::SaveOption pdfOptions[]{{previewRange, L"출력 범위", previewRanges, 0}};
constexpr ui::SaveFormat pdfFormats[]{{1, L"벡터 PDF", L"*.pdf", L"pdf", pdfOptions}};
constexpr ui::SaveFormat previewFormats[]{{1, L"PNG 이미지", L"*.png", L"png", previewOptions}};

enum Command : WORD { open = 200, save, insertLine, insertTriangle, insertSquare, insertCircle,
               transform, roundCorners, setGuides, copyJson, settings,
               rightTriangle, rectangle, resetShape, light, dark, erase, newDoc, saveAs,
               absoluteCoordinates, normalizedCoordinates, selectFill, selectStroke,
               copyShape, cutShape, pasteShape, undo, taller, shorter, narrower, wider,
               zoomOutButton, zoomResetButton, zoomInButton, mergeSelection,
               toggleHorizontalGuides, toggleVerticalGuides, multiLime, multiCyan, multiYellow, multiPink,
               objects, editObject, editIntent, fitView, selectAll, selectNext, selectPrevious,
               nudgeLeft, nudgeRight, nudgeUp, nudgeDown, nudgeLeftFast, nudgeRightFast, nudgeUpFast, nudgeDownFast,
               insertButton, insertField, insertCard, insertBadge, insertHeading, insertDivider, insertIcon,
               handoffMenu, copyPrompt, savePreview, editArtboard, arrangeMenu,
               alignLeft, alignCenter, alignRight, alignTop, alignMiddle, alignBottom, distributeX, distributeY,
               boardLeft, boardCenter, boardRight, boardTop, boardMiddle, boardBottom,
               stackFront, stackForward, stackBackward, stackBack, layerList, showHistory, redo,
               componentMenu, ungroupComponent, guideTransparency, rotateMenu, rotateRight, rotateHalf, rotateLeft,
               strokeWidth, groupObjects, duplicateSelection, dismissFloating, freeRotate, rotateFineLeft,
               rotateFineRight, flipHorizontal, flipVertical, insertConnector, imageFillMenu, insertShapeImage,
               clearShapeImage, neonEffect, fullscreenView, toggleObjectLock, toggleLockIndicators, shortcutSettings,
               toggleConsole, editArtboardColor, showHelp, closeTab, nextTab, previousTab,
               printObjects, printBoard, savePdf, arrangeBearing, patternFill, arrangeTread, arrangeNotches,
               designLibrary, insertVectorText, designTools, toggleInspector, findCommand, insertComponent = 400 };

constexpr ACCEL defaultShortcuts[]{{FVIRTKEY | FCONTROL, 'N', newDoc}, {FVIRTKEY | FCONTROL, 'O', open},
    {FVIRTKEY | FCONTROL, 'W', closeTab}, {FVIRTKEY | FCONTROL, VK_TAB, nextTab},
    {FVIRTKEY | FCONTROL | FSHIFT, VK_TAB, previousTab},
    {FVIRTKEY | FCONTROL, 'P', printObjects},
    {FVIRTKEY | FCONTROL, 'S', save}, {FVIRTKEY | FCONTROL | FSHIFT, 'S', saveAs},
    {FVIRTKEY | FCONTROL | FSHIFT, 'C', copyJson}, {FVIRTKEY | FCONTROL, 'C', copyShape},
    {FVIRTKEY | FCONTROL | FSHIFT, 'L', copyPrompt}, {FVIRTKEY | FCONTROL | FSHIFT, 'B', editArtboard},
    {FVIRTKEY | FCONTROL | FSHIFT, 'A', arrangeMenu}, {FVIRTKEY | FCONTROL, 'X', cutShape},
    {FVIRTKEY | FCONTROL, 'V', pasteShape}, {FVIRTKEY | FCONTROL, 'Z', undo}, {FVIRTKEY | FCONTROL, 'Y', redo},
    {FVIRTKEY | FCONTROL | FSHIFT, 'Z', redo}, {FVIRTKEY, VK_DELETE, erase},
    {FVIRTKEY | FCONTROL, 'G', mergeSelection}, {FVIRTKEY | FCONTROL | FSHIFT, 'G', ungroupComponent},
    {FVIRTKEY | FCONTROL | FALT, 'G', groupObjects}, {FVIRTKEY | FALT | FSHIFT, 'I', componentMenu},
    {FVIRTKEY | FALT, 'I', objects}, {FVIRTKEY | FALT, 'C', insertConnector}, {FVIRTKEY, VK_F4, layerList},
    {FVIRTKEY | FCONTROL | FSHIFT, 'I', insertIcon}, {FVIRTKEY | FCONTROL, '0', fitView},
    {FVIRTKEY | FCONTROL, 'A', selectAll}, {FVIRTKEY, VK_NEXT, selectNext}, {FVIRTKEY, VK_PRIOR, selectPrevious},
    {FVIRTKEY, 'Z', toggleHorizontalGuides}, {FVIRTKEY, 'X', toggleVerticalGuides},
    {FVIRTKEY, VK_F11, fullscreenView}, {FVIRTKEY, VK_F2, editObject},
    {FVIRTKEY, VK_LEFT, nudgeLeft}, {FVIRTKEY, VK_RIGHT, nudgeRight},
    {FVIRTKEY, VK_UP, nudgeUp}, {FVIRTKEY, VK_DOWN, nudgeDown},
    {FVIRTKEY | FCONTROL, VK_LEFT, nudgeLeftFast}, {FVIRTKEY | FCONTROL, VK_RIGHT, nudgeRightFast},
    {FVIRTKEY | FCONTROL, VK_UP, nudgeUpFast}, {FVIRTKEY | FCONTROL, VK_DOWN, nudgeDownFast},
    {FVIRTKEY | FSHIFT, VK_LEFT, narrower}, {FVIRTKEY | FSHIFT, VK_RIGHT, wider},
    {FVIRTKEY | FSHIFT, VK_UP, taller}, {FVIRTKEY | FSHIFT, VK_DOWN, shorter},
    {FVIRTKEY|FCONTROL,'K',findCommand}, {FVIRTKEY,VK_F8,toggleInspector}, {FVIRTKEY,VK_F7,designTools}, {FVIRTKEY | FSHIFT, VK_OEM_3, toggleConsole}};

constexpr const wchar_t* objectNames[]{L"기본 버튼", L"입력란", L"카드", L"상태 배지", L"제목", L"구분선"};

constexpr ui::MenuSwatch multiSwatches[]{{multiLime, design::defaultMultiSelectionArgb},
    {multiCyan, 0xff00ffff}, {multiYellow, 0xfffff200}, {multiPink, 0xffff39b5}};
constexpr const wchar_t* multiNames[]{L"형광 라임", L"형광 시안", L"형광 노랑", L"형광 분홍"};
static_assert(std::size(multiSwatches) == std::size(multiNames));

struct Tool {
    Command command;
    const wchar_t* label;
    Icon icon;
    bool menu = false;
};

constexpr Tool tools[] = {
    {open, L"열기", Icon::folder}, {save, L"저장", Icon::save},
    {saveAs, L"다른 이름으로 저장", Icon::saveAs},
    {newDoc, L"새 문서", Icon::newFile},
    {insertLine, L"직선", Icon::shapeLine}, {insertTriangle, L"삼각형", Icon::shapeTriangle},
    {insertSquare, L"정사각형", Icon::shapeSquare}, {insertCircle, L"원", Icon::shapeCircle},
    {insertConnector, L"직각 화살표", Icon::elbowArrow},
    {insertVectorText, L"벡터 문자 삽입 및 선택 문구 변환", Icon::textTool},
    {findCommand,L"명령 검색",Icon::search},
    {designTools,L"설계 도구",Icon::dockPanel},
    {objects, L"UI 객체", Icon::tiles, true},
    {insertIcon, L"공용 아이콘", Icon::star},
    {editObject, L"객체 편집", Icon::edit},
    {transform, L"형태 변환", Icon::shapeTool, true},
    {rotateMenu, L"회전", Icon::rotateRight, true},
    {roundCorners, L"둥글기", Icon::angleGuide},
    {mergeSelection, L"도형 합치기 · 내부 도형 빼기", Icon::layerMerge},
    {setGuides, L"가이드 설정", Icon::grid},
    {selectFill, L"채우기 색", Icon::fillBucket},
    {selectStroke, L"외곽선 색", Icon::palette},
    {strokeWidth, L"외곽선 굵기 및 종류", Icon::outlineWidth},
    {imageFillMenu, L"패턴 및 이미지 채우기", Icon::imageInsert, true},
    {neonEffect, L"네온 효과", Icon::sparkles},
    {copyJson, L"JSON 복사", Icon::clipboard},
    {editIntent, L"배치 의도", Icon::textTool},
    {fullscreenView, L"전체 화면 보기 (F11)", Icon::fullscreen},
    {handoffMenu, L"LLM 전달 · PNG/PDF 저장 · 인쇄", Icon::exportFile, true},
    {editArtboard, L"아트보드", Icon::canvasResize},
    {editArtboardColor, L"아트보드 색상", Icon::palette},
    {toggleLockIndicators, L"자물쇠 보기", Icon::lock},
    {arrangeMenu, L"배치", Icon::alignObjects, true},
    {componentMenu, L"FW3 컴포넌트", Icon::layerAdd, true},
    {layerList, L"레이어 목록", Icon::hierarchy},
    {groupObjects, L"객체 묶기", Icon::groupObjects},
    {ungroupComponent, L"객체 묶기 해제", Icon::ungroupObjects},
    {settings, L"설정", Icon::settings},
    {showHelp, L"도움말", Icon::help},
    {showHistory, L"편집 기록", Icon::history},
    {zoomOutButton, L"화면 축소", Icon::zoomOut},
    {zoomResetButton, L"100%", Icon::none},
    {zoomInButton, L"화면 확대", Icon::zoomIn},
    {toggleConsole,L"콘솔 명령",Icon::terminal},
    {toggleInspector, L"속성 패널", Icon::dockPanel},
    {fitView, L"전체 보기", Icon::fitPage}
};

constexpr Tool floatingTools[] = {
    {editObject, L"객체 편집", Icon::edit},
    {selectFill, L"채우기 색", Icon::fillBucket},
    {selectStroke, L"외곽선 색", Icon::palette},
    {strokeWidth, L"외곽선 굵기 및 종류", Icon::outlineWidth},
    {roundCorners, L"둥글기", Icon::angleGuide},
    {neonEffect, L"네온 효과", Icon::sparkles},
    {rotateMenu, L"회전", Icon::rotateRight, true},
    {duplicateSelection, L"복제", Icon::files},
    {erase, L"삭제", Icon::remove},
    {toggleObjectLock, L"객체 잠그기", Icon::lock},
    {dismissFloating, L"플로팅 메뉴 닫기", Icon::close}
};
constexpr int floatingLeft = 82;
constexpr const wchar_t* arrowheadNames[]{L"없음", L"삼각형", L"열린 화살촉", L"스텔스형", L"마름모", L"타원"};
static_assert(std::size(arrowheadNames) == design::arrowheadKeys.size());

bool uses_floating_options(Command action) {
    return action == editObject || action == selectFill || action == selectStroke ||
           action == strokeWidth || action == roundCorners || action == neonEffect;
}

bool same_options(const Shape& a, const Shape& b) {
    return a.label == b.label && a.text == b.text && a.textSize == b.textSize && a.textPlacement == b.textPlacement && a.wrapText == b.wrapText &&
           a.points == b.points && a.icon == b.icon &&
           a.fillTransparency == b.fillTransparency && a.strokeTransparency == b.strokeTransparency &&
           a.radius == b.radius && a.fillColor == b.fillColor && a.strokeColor == b.strokeColor &&
           a.fillGradient == b.fillGradient && a.strokeGradient == b.strokeGradient && a.pattern == b.pattern &&
           a.strokeWidth == b.strokeWidth && a.strokeStyle == b.strokeStyle &&
           a.image == b.image && a.stretchImage == b.stretchImage &&
           a.neon == b.neon && (a.connector == b.connector ||
              (a.connector && b.connector && *a.connector == *b.connector));
}

std::uint32_t opaque_argb(COLORREF ink) {
    return 0xff000000u | (static_cast<unsigned>(GetRValue(ink)) << 16) |
        (static_cast<unsigned>(GetGValue(ink)) << 8) | GetBValue(ink);
}

constexpr double minZoom = .2, maxZoom = 32.0, wheelZoom = 1.15;

struct Options {
    ui::DialogAppearance appearance;
    bool guide, canSet, canClear;
    int first, second;
};

struct ColorOptions {
    ui::DialogAppearance appearance;
    ui::ColorPicker picker;
    const wchar_t* title;
    std::uint32_t initial;
    std::optional<std::uint32_t> result;
};

struct StrokeWidthOptions {
    ui::DialogAppearance appearance;
    design::StylePatch patch;
};

std::optional<design::StrokeStyle> common_stroke_style(const Document& doc, std::span<const int> indices) {
    const auto style = doc.shapes[indices.front()].strokeStyle;
    for (int i : indices) if (doc.shapes[i].strokeStyle != style) return {};
    return style;
}

void populate_stroke_styles(HWND combo, std::optional<design::StrokeStyle> style) {
    constexpr const wchar_t* labels[]{L"실선", L"점선", L"짧은 파선", L"파선", L"긴 파선", L"일점쇄선", L"이점쇄선"};
    static_assert(std::size(labels) == design::strokeKeys.size());
    for (auto label : labels) SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
    if (!style) SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"여러 종류"));
    SendMessageW(combo, CB_SETCURSEL, style ? static_cast<size_t>(*style) : std::size(labels), 0);
    ui::add_tooltip(combo, L"선 종류");
}

std::optional<design::StrokeStyle> read_stroke_style(HWND parent) {
    const auto index = SendDlgItemMessageW(parent, IDC_STROKE_STYLE, CB_GETCURSEL, 0, 0);
    if (static_cast<size_t>(index) >= design::strokeKeys.size()) return {};
    return static_cast<design::StrokeStyle>(index);
}

std::wstring control_text(HWND dialog, int id);

std::wstring stroke_text(double width) {
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), width, std::chars_format::fixed);
    return std::wstring(buffer, result.ptr);
}

INT_PTR CALLBACK help_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_INITDIALOG) {
        reinterpret_cast<ui::DialogAppearance*>(lp)->apply(hwnd, GetDpiForWindow(hwnd));
        return TRUE;
    }
    if (message == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)) {
        EndDialog(hwnd, LOWORD(wp));
        return TRUE;
    }
    return FALSE;
}

INT_PTR CALLBACK stroke_width_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    auto* input = reinterpret_cast<StrokeWidthOptions*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (message == WM_INITDIALOG) {
        input = reinterpret_cast<StrokeWidthOptions*>(lp);
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        input->appearance.apply(hwnd, GetDpiForWindow(hwnd));
        SendDlgItemMessageW(hwnd, IDC_STROKE_WIDTH, EM_SETLIMITTEXT, 32, 0);
        if (input->patch.strokeWidth)
            SetDlgItemTextW(hwnd, IDC_STROKE_WIDTH, stroke_text(**input->patch.strokeWidth).c_str());
        populate_stroke_styles(GetDlgItem(hwnd, IDC_STROKE_STYLE), input->patch.strokeStyle);
        return TRUE;
    }
    if (message != WM_COMMAND || !input) return FALSE;
    switch (LOWORD(wp)) {
    case IDOK: {
        const auto text = control_text(hwnd, IDC_STROKE_WIDTH);
        const auto width = design::parse_stroke_width(text);
        if (!width && !text.empty()) {
            SetDlgItemTextW(hwnd, IDC_ERROR, L"0~64 범위로 입력하세요. 1 = 0.25pt");
            SetFocus(GetDlgItem(hwnd, IDC_STROKE_WIDTH));
            return TRUE;
        }
        input->patch.strokeWidth.reset();
        if (width) input->patch.strokeWidth.emplace(*width);
        input->patch.strokeStyle = read_stroke_style(hwnd);
        EndDialog(hwnd, IDOK);
        return TRUE;
    }
    case IDC_CLEAR:
        input->patch.strokeWidth.emplace(std::nullopt);
        input->patch.strokeStyle = design::StrokeStyle::solid;
        EndDialog(hwnd, IDOK);
        return TRUE;
    case IDCANCEL:
        EndDialog(hwnd, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

struct Annotation {
    ui::DialogAppearance appearance;
    std::wstring value, text;
    bool intent, noText;
    std::optional<Shape> shape;
};

std::wstring control_text(HWND dialog, int id) {
    const auto edit = GetDlgItem(dialog, id);
    const int length = GetWindowTextLengthW(edit);
    std::wstring text(length + 1, L'\0');
    text.resize(GetWindowTextW(edit, text.data(), length + 1));
    return text;
}

void populate_text_options(HWND parent, const Shape& shape) {
    const auto text = GetDlgItem(parent, IDC_OBJECT_TEXT);
    SendMessageW(text, EM_SETLIMITTEXT, 2 * design::maxTextLength, 0);
    SetWindowTextW(text, design::with_line_breaks(shape.text, L"\r\n").c_str());
    const auto alignment = GetDlgItem(parent, IDC_TEXT_PLACEMENT);
    for (const auto title : {L"왼쪽 위", L"위 가운데", L"오른쪽 위", L"왼쪽", L"가운데", L"오른쪽",
                              L"왼쪽 아래", L"아래 가운데", L"오른쪽 아래"})
        SendMessageW(alignment, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(title));
    SendMessageW(alignment, CB_SETCURSEL, static_cast<WPARAM>(shape.textPlacement), 0);
    CheckDlgButton(parent, IDC_WRAP_TEXT, shape.wrapText ? BST_CHECKED : BST_UNCHECKED);
}

std::wstring read_display_text(HWND parent, const std::wstring& original) {
    auto text = design::with_line_breaks(control_text(parent, IDC_OBJECT_TEXT), L"\n");
    if (text == design::with_line_breaks(original, L"\n")) return original;
    return text;
}

void read_text_options(HWND parent, Shape& shape) {
    const auto alignment = SendDlgItemMessageW(parent, IDC_TEXT_PLACEMENT, CB_GETCURSEL, 0, 0);
    if (alignment >= 0 && alignment < static_cast<LRESULT>(design::textPlacementKeys.size()))
        shape.textPlacement = static_cast<design::TextPlacement>(alignment);
    shape.wrapText = IsDlgButtonChecked(parent, IDC_WRAP_TEXT) == BST_CHECKED;
}

constexpr int geometryFields[]{IDC_OBJECT_X, IDC_OBJECT_Y, IDC_OBJECT_WIDTH, IDC_OBJECT_HEIGHT};

std::optional<double> control_number(HWND dialog, int id) {
    const auto text = control_text(dialog, id);
    if (text.empty() || !std::ranges::all_of(text, [](wchar_t c) { return c >= 32 && c < 127; })) return {};
    const auto numeric = winrt::to_string(text);
    double value{};
    const auto result = std::from_chars(numeric.data(), numeric.data() + numeric.size(), value);
    if (result.ec != std::errc{} || result.ptr != numeric.data() + numeric.size() || !std::isfinite(value)) return {};
    return value;
}

double displayed_dip(double value) {
    constexpr double precision = 1000;
    const auto rounded = std::round(value * precision);
    return rounded == 0 ? 0 : rounded / precision;
}

constexpr size_t numberBufferSize = 64;

winrt::hstring dip_text(double value, bool coordinate = false) {
    char buffer[numberBufferSize]{};
    const auto result = coordinate
        ? std::to_chars(buffer, buffer + sizeof(buffer), design::round_dip(value), std::chars_format::fixed, 1)
        : std::to_chars(buffer, buffer + sizeof(buffer), displayed_dip(value), std::chars_format::fixed);
    return winrt::to_hstring(std::string_view(buffer, result.ptr));
}

void set_control_number(HWND dialog, int id, double value) {
    const auto field = GetDlgItem(dialog, id);
    SetWindowTextW(field, dip_text(value, true).c_str());
    SendMessageW(field, EM_SETLIMITTEXT, numberBufferSize - 1, 0);
}

struct ToolsDialog {
    ui::DialogAppearance appearance;
    Document& doc;
    std::vector<int> ids;
    BatchUndo before;
    std::array<std::wstring,7> initial;
    winrt::com_ptr<IAccPropServices> labels;
    void name(HWND dialog,int first,std::initializer_list<const wchar_t*> names) {
        if (!labels) return;
        for (auto text:names) {
            const HWND field=GetDlgItem(dialog,first++);
            for (auto object:{OBJID_CLIENT,OBJID_WINDOW})
                labels->SetHwndPropStr(field,static_cast<DWORD>(object),CHILDID_SELF,PROPID_ACC_NAME,text);
        }
    }
};

INT_PTR CALLBACK tools_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    auto state=reinterpret_cast<ToolsDialog*>(GetWindowLongPtrW(hwnd,DWLP_USER));
    if (msg==WM_INITDIALOG) {
        state=reinterpret_cast<ToolsDialog*>(lp);
        SetWindowLongPtrW(hwnd,DWLP_USER,lp);
        state->appearance.apply(hwnd,GetDpiForWindow(hwnd));
        CoCreateInstance(CLSID_AccPropServices,nullptr,CLSCTX_INPROC_SERVER,__uuidof(IAccPropServices),state->labels.put_void());
        state->name(hwnd,610,{L"가로 위치 X",L"세로 위치 Y",L"너비",L"높이",L"회전 각도",L"선 굵기",L"투명도 퍼센트"});
        state->name(hwnd,IDC_PIN_FIELDS,{L"가로 이동량",L"세로 이동량",L"상대 너비 퍼센트",L"상대 높이 퍼센트"});
        state->name(hwnd,IDC_ANCHOR_PIN_ANCHOR,{L"위치 고정 기준점"});
        state->name(hwnd,IDC_ARRAY_KIND,{L"반복 배치 방식"});
        state->name(hwnd,IDC_ARRAY_ARGS,{L"열 수",L"행 수",L"가로 간격",L"세로 간격"});
        state->name(hwnd,IDC_META_ID,{L"객체 ID",L"역할",L"부모 ID",L"동작"});
        const auto& shape=state->doc.shapes[state->ids.front()];
        const auto& f=shape.features;
        auto summary=std::to_wstring(state->ids.size())+L"개 선택   ·   첫 객체 #"+std::to_wstring(state->ids.front()+1);
        if (f && f->master) summary+=L"   ·   마스터";
        if (f && f->pin.parent) {
            summary+=L"   ·   위치 고정";
            SendDlgItemMessageW(hwnd,IDC_ANCHOR_PIN,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"다시 고정"));
        }
        if (f && state->ids.size()==1) {
            SetDlgItemTextW(hwnd,IDC_META_ID,f->name.c_str());
            SetDlgItemTextW(hwnd,IDC_META_ROLE,f->role.c_str());
            SetDlgItemTextW(hwnd,IDC_META_ACTION,f->action.c_str());
            if (f->parent) for (size_t i=0;i<state->doc.shapes.size();++i)
                if (const auto& parent=state->doc.shapes[i].features;parent && parent->id==f->parent)
                    SetDlgItemInt(hwnd,IDC_META_PARENT,static_cast<UINT>(i+1),FALSE);
        }
        ui::add_tooltip(GetDlgItem(hwnd,IDC_META_PARENT),L"부모 객체의 ID 또는 레이어 번호");
        ui::add_tooltip(GetDlgItem(hwnd,IDC_META_ID),L"문서에서 고유한 이름 · 예: login-button");
        if (f && f->source) summary+=L"   ·   인스턴스";
        SetDlgItemTextW(hwnd,IDC_TOOL_SUMMARY,summary.c_str());
        EnableWindow(GetDlgItem(hwnd,IDC_NODES),state->ids.size()==1 && design::has_fill(shape.kind) && !shape.locked);
        EnableWindow(GetDlgItem(hwnd,IDC_RESET_LINK),f && f->source);
        EnableWindow(GetDlgItem(hwnd,IDC_DETACH),f && (f->source || f->master));
        EnableWindow(GetDlgItem(hwnd,IDC_ANCHOR_PIN),state->ids.size()>1 || (f && f->pin.parent));
        EnableWindow(GetDlgItem(hwnd,IDC_UNPIN),std::ranges::any_of(state->ids,[&](int i){
            const auto& feature=state->doc.shapes[i].features;
            return feature && feature->pin.parent;
        }));
        for (int i=IDC_BOOL_UNION;i<=IDC_BOOL_XOR;++i) EnableWindow(GetDlgItem(hwnd,i),state->ids.size()>1);
        for (int i=IDC_META_ID;i<=IDC_META_SAVE;++i) EnableWindow(GetDlgItem(hwnd,i),state->ids.size()==1);
        auto members=state->ids;
        std::ranges::sort(members);
        members=design::expand_groups(state->doc,members);
        const auto box=design::selection_bounds(state->doc,members);
        const double values[]{box.left,box.top,box.right-box.left,box.bottom-box.top,
            members.size()==1?double(shape.rotationDegrees):0.,shape.strokeWidth.value_or(2),double(shape.transparency)};
        for (int i=0;i<7;++i) {
            state->initial[i]=dip_text(values[i],true).c_str();
            if (i>=5 && std::ranges::any_of(members,[&](int j) {
                auto& other=state->doc.shapes[j];
                return i==5?other.strokeWidth!=shape.strokeWidth:other.transparency!=shape.transparency;
            })) state->initial[i]=L"-";
            SetDlgItemTextW(hwnd,IDC_PROP_FIRST+i,state->initial[i].c_str());
        }
        ui::add_tooltip(GetDlgItem(hwnd,IDC_PROP_FIRST+4),L"단일 객체는 절대 각도, 여러 객체는 현재 상태에서 회전합니다.");
        for (auto name:{L"중심",L"왼쪽",L"오른쪽",L"위",L"아래",L"왼쪽 바깥",L"오른쪽 바깥",L"위 바깥",L"아래 바깥"})
            SendDlgItemMessageW(hwnd,IDC_ANCHOR_PIN_ANCHOR,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name));
        const auto pin=f?f->pin:design::Pin{};
        SendDlgItemMessageW(hwnd,IDC_ANCHOR_PIN_ANCHOR,CB_SETCURSEL,pin.anchor,0);
        const double pinValues[]{pin.dx,pin.dy,pin.width*100,pin.height*100};
        for (int i=0;i<4;++i) {
            auto field=GetDlgItem(hwnd,IDC_PIN_FIELDS+i);
            if (i<2 || pinValues[i]) SetWindowTextW(field,dip_text(pinValues[i],true).c_str());
            else SendMessageW(field,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"유지"));
            ui::add_tooltip(field,i<2?L"첫 객체 기준 간격 (DIP)":L"기준 객체 대비 비율 (%) · 비워 두면 크기 유지");
        }
        for (auto name:{L"격자",L"원형",L"경로 따라"})
            SendDlgItemMessageW(hwnd,IDC_ARRAY_KIND,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name));
        SendDlgItemMessageW(hwnd,IDC_ARRAY_KIND,CB_SETCURSEL,0,0);
        const int defaults[]{3,2,10,10};
        for (int i=0;i<4;++i) SetDlgItemInt(hwnd,IDC_ARRAY_ARGS+i,defaults[i],FALSE);
        auto turn=GetDlgItem(hwnd,IDC_ARRAY_TURN);
        (void)ui::style_tool_button(turn,state->appearance.core,Icon::none,ui::ToolLabel::toggle,true);
        CheckDlgButton(hwnd,IDC_ARRAY_TURN,BST_CHECKED);
        ShowWindow(turn,SW_HIDE);
        ui::add_tooltip(GetDlgItem(hwnd,IDC_BOOL_SUB),L"처음 선택한 도형에서 나머지를 뺍니다.");
        ui::add_tooltip(GetDlgItem(hwnd,IDC_ARRAY_KIND),L"경로를 따라 배치할 때는 경로를 마지막으로 선택하세요.");
        ui::add_tooltip(GetDlgItem(hwnd,IDC_INSTANCE),L"원본을 자동 지정하고 오른쪽에 연결된 사본을 만듭니다.");
        state->appearance.core.set_font(GetDlgItem(hwnd,IDC_TOOL_SUMMARY),ui::Type::strong);
        const auto first=GetDlgItem(hwnd,IDC_PROP_FIRST);
        SetFocus(first);
        SendMessageW(first,EM_SETSEL,0,-1);
        return FALSE;
    }
    if (state && msg==WM_DESTROY && state->labels) {
        const MSAAPROPID props[]={PROPID_ACC_NAME};
        for (int id:{610,611,612,613,614,615,616,650,651,652,653,665,666,667,668,
                    IDC_META_ID,IDC_META_ROLE,IDC_META_PARENT,IDC_META_ACTION,IDC_ARRAY_KIND,IDC_ANCHOR_PIN_ANCHOR})
            for (auto object:{OBJID_CLIENT,OBJID_WINDOW})
                state->labels->ClearHwndProps(GetDlgItem(hwnd,id),static_cast<DWORD>(object),CHILDID_SELF,props,1);
    }
    if (!state || msg!=WM_COMMAND) return FALSE;
    std::wstring line;
    if (HIWORD(wp)==EN_SETFOCUS) {
        const int field=LOWORD(wp);
        const int action=field>=IDC_META_ID && field<=IDC_META_ACTION ? IDC_META_SAVE :
            field>=IDC_PIN_FIELDS && field<IDC_PIN_FIELDS+4 ? IDC_ANCHOR_PIN :
            field>=IDC_ARRAY_ARGS && field<IDC_ARRAY_ARGS+4 ? IDC_ARRAY_APPLY : IDC_PROP_APPLY;
        SendMessageW(hwnd,DM_SETDEFID,action,0);
        return TRUE;
    }
    switch (LOWORD(wp)) {
    case IDCANCEL: EndDialog(hwnd,IDCANCEL); return TRUE;
    case IDC_MASTER: line=L"master"; break;
    case IDC_META_SAVE:
        line=L"meta";
        for (int field:{IDC_META_ID,IDC_META_ROLE,IDC_META_PARENT,IDC_META_ACTION}) {
            auto value=control_text(hwnd,field);
            if (field!=IDC_META_ACTION && value.find_first_of(L" \t,")!=value.npos) {
                SetDlgItemTextW(hwnd,IDC_ERROR,L"ID, 역할, 부모는 공백이나 쉼표 없이 입력하세요."); return TRUE;
            }
            line+=L" "+(value.empty()?std::wstring(L"-"):value);
        }
        break;
    case IDC_BOOL_UNION: line=L"bool union";break;
    case IDC_BOOL_SUB: line=L"bool sub";break;
    case IDC_BOOL_INTERSECT: line=L"bool intersect";break;
    case IDC_BOOL_XOR: line=L"bool xor";break;
    case IDC_NODES: {
        const int i=state->ids.front();
        auto& shape=state->doc.shapes[i];
        if (state->ids.size()!=1 || shape.locked || design::nodes(shape).empty()) {
            SetDlgItemTextW(hwnd,IDC_ERROR,L"잠기지 않은 닫힌 도형 하나를 선택하세요."); return TRUE;
        }
        auto copy=shape;
        if (edit_nodes(hwnd,state->appearance.theme,copy)) {
            state->before.insert.emplace_back(i,std::exchange(shape,std::move(copy)));
            state->before.erase.push_back(i);
            EndDialog(hwnd,IDOK);
        }
        return TRUE;
    }
    case IDC_ARRAY_KIND:
    case IDC_ARRAY_APPLY: {
        const auto n=SendDlgItemMessageW(hwnd,IDC_ARRAY_KIND,CB_GETCURSEL,0,0);
        if (n<0 || n>2) return TRUE;
        if (LOWORD(wp)==IDC_ARRAY_KIND) {
            if (HIWORD(wp)==CBN_SELCHANGE) {
                state->name(hwnd,IDC_ARRAY_ARGS,{n?L"개수":L"열 수",n?L"반경":L"행 수"});
                SetDlgItemTextW(hwnd,IDC_ARRAY_HINT,n==0?L"열":L"개수");
                SetDlgItemTextW(hwnd,IDC_ARRAY_HINT+1,n==0?L"행":L"반경");
                SetDlgItemInt(hwnd,IDC_ARRAY_ARGS,n==0?3:n==1?12:8,FALSE);
                SetDlgItemInt(hwnd,IDC_ARRAY_ARGS+1,n==0?2:100,FALSE);
                for (int i=1;i<4;++i) {
                    const int show=(!n || (n==1 && i==1))?SW_SHOW:SW_HIDE;
                    ShowWindow(GetDlgItem(hwnd,IDC_ARRAY_HINT+i),show);
                    ShowWindow(GetDlgItem(hwnd,IDC_ARRAY_ARGS+i),show);
                }
                ShowWindow(GetDlgItem(hwnd,IDC_ARRAY_TURN),n?SW_SHOW:SW_HIDE);
            }
            return TRUE;
        }
        line=n==0?L"array":n==1?L"ring":L"path";
        for (int i=0;i<(n==0?4:n==1?2:1);++i) line+=L" "+control_text(hwnd,IDC_ARRAY_ARGS+i);
        if (n && IsDlgButtonChecked(hwnd,IDC_ARRAY_TURN)==BST_CHECKED) line+=L" turn";
        break;
    }
    case IDC_PROP_APPLY:
        line=L"prop";
        for (int i=0;i<7;++i) {
            const auto value=control_text(hwnd,IDC_PROP_FIRST+i);
            if (value.find_first_of(L" ,\t")!=value.npos) {
                SetDlgItemTextW(hwnd,IDC_ERROR,L"각 칸에 숫자 하나만 입력하세요."); return TRUE;
            }
            line+=L" "+(value.empty() || value==state->initial[i]?std::wstring(L"-"):value);
        }
        break;
    case IDC_ANCHOR_PIN: {
        const auto n=SendDlgItemMessageW(hwnd,IDC_ANCHOR_PIN_ANCHOR,CB_GETCURSEL,0,0);
        if (n<0 || n>=std::ssize(design::anchors)) return TRUE;
        line=L"pin "+std::wstring(design::anchors[n]);
        for (int i=0;i<4;++i) {
            auto value=control_text(hwnd,IDC_PIN_FIELDS+i);
            if (value.empty()) value=i<2?L"0":L"-";
            if (i>=2 && value!=L"-" && !value.ends_with(L"%")) value+=L"%";
            line+=L" "+value;
        }
        break;
    }
    case IDC_UNPIN: line=L"unpin"; break;
    case IDC_INSTANCE: line=L"instance"; break;
    case IDC_RESET_LINK: line=L"reset"; break;
    case IDC_DETACH: line=L"detach"; break;
    default:return FALSE;
    }
    auto error=design::run_tool(state->doc,state->ids,line,state->before);
    if (!error.empty()) SetDlgItemTextW(hwnd,IDC_ERROR,error.c_str());
    else EndDialog(hwnd,IDOK);
    return TRUE;
}

struct VectorTextDialog {
    ui::DialogAppearance appearance;
    design::Bounds area;
    bool canConvert;
    Document preview;
    design::CanvasResources resources;

    void refresh(HWND hwnd) {
        KillTimer(hwnd,1);
        const auto text = control_text(hwnd, IDC_ANNOTATION);
        const auto lines = 1 + std::ranges::count(text,L'\n');
        auto frame = area;
        frame.top -= 15 * (lines-1);
        frame.bottom += 15 * (lines-1);
        auto shape = design::vector_text(text, frame, IsDlgButtonChecked(hwnd,IDC_VECTOR_BOLD)==BST_CHECKED);
        preview.shapes.clear();
        if (shape) preview.shapes.push_back(std::move(*shape));
        SetDlgItemTextW(hwnd,IDC_ERROR,shape ? L"" : text.find_first_not_of(L" \t\r\n")==text.npos ?
            L"벡터로 만들 문구를 입력하세요." : L"문자 윤곽이 너무 복잡하거나 지원되지 않습니다. 문구를 나눠 주세요.");
        InvalidateRect(GetDlgItem(hwnd,IDC_VECTOR_PREVIEW),nullptr,FALSE);
    }
};

INT_PTR CALLBACK vector_text_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto state = reinterpret_cast<VectorTextDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        state = reinterpret_cast<VectorTextDialog*>(lp);
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        state->appearance.apply(hwnd, GetDpiForWindow(hwnd));
        const auto field = GetDlgItem(hwnd,IDC_ANNOTATION);
        SendMessageW(field, EM_SETLIMITTEXT, design::maxTextLength, 0);
        ui::add_tooltip(field,L"Enter로 삽입 · Ctrl+Enter로 줄바꿈");
        (void)ui::style_tool_button(GetDlgItem(hwnd,IDC_VECTOR_BOLD),state->appearance.core,Icon::none,ui::ToolLabel::toggle,true);
        EnableWindow(GetDlgItem(hwnd,IDC_VECTOR_CONVERT),state->canConvert);
        ui::add_tooltip(GetDlgItem(hwnd,IDC_VECTOR_CONVERT),L"선택한 도형의 표시 문구를 윤곽선으로 바꾸고 도형과 묶습니다.");
        SetFocus(field);
        return FALSE;
    }
    if (state && msg==WM_TIMER && wp==1) { state->refresh(hwnd); return TRUE; }
    if (state && msg==WM_DRAWITEM && wp==IDC_VECTOR_PREVIEW) {
        const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        const auto& context = state->appearance.core;
        const auto r = item.rcItem;
        ui::fill(item.hDC,r,context.colors().surface);
        if (state->preview.shapes.empty())
            context.text(item.hDC,r,L"벡터 미리보기",ui::Type::body,context.colors().muted,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
        else {
            const auto b=design::bounds(state->preview.shapes.front());
            const double pad=context.px(10);
            const double scale=std::min((r.right-2*pad)/(b.right-b.left),(r.bottom-2*pad)/(b.bottom-b.top));
            const Point offset{r.right/(2*scale)-(b.left+b.right)/2,r.bottom/(2*scale)-(b.top+b.bottom)/2};
            // The inserted object is black. Use theme ink only for the dialog preview.
            auto& fill=state->preview.shapes.front().fillColor;
            fill=opaque_argb(context.colors().text);
            design::paint_canvas(item.hDC,r,r,context,state->preview,state->resources,-1,-1,offset,
                scale*ui::baseDpi/context.dpi(),{},{},{},design::defaultMultiSelectionArgb,false,false);
            fill=0xff000000u;
        }
        ui::frame(item.hDC,r,context.colors().border,1);
        return TRUE;
    }
    if (!state || msg != WM_COMMAND) return FALSE;
    if (LOWORD(wp)==IDC_VECTOR_CONVERT && state->canConvert) { EndDialog(hwnd,IDC_VECTOR_CONVERT); return TRUE; }
    if ((LOWORD(wp)==IDC_ANNOTATION && HIWORD(wp)==EN_CHANGE) || LOWORD(wp)==IDC_VECTOR_BOLD) {
        if (!SetTimer(hwnd,1,100,nullptr)) state->refresh(hwnd);
        return TRUE;
    }
    if (LOWORD(wp) == IDCANCEL) {
        EndDialog(hwnd, IDCANCEL);
        return TRUE;
    }
    if (LOWORD(wp) != IDOK) return FALSE;
    state->refresh(hwnd);
    if (!state->preview.shapes.empty()) EndDialog(hwnd, IDOK);
    else SetFocus(GetDlgItem(hwnd, IDC_ANNOTATION));
    return TRUE;
}

struct PlacementDialog {
    ui::DialogAppearance appearance;
    design::ConsoleChanges& options;
    int row;
    std::vector<double> widths;
    std::optional<Shape> preview;

    void update_preview(HWND hwnd) {
        auto& path = *options.tread;
        const auto& choice = options.choices[row];
        path.gapFraction = choice.gap * choice.count / path.length;
        preview = design::make_tread(path, choice.count);
        if (preview && !design::valid(*preview)) preview.reset();
        EnableWindow(GetDlgItem(hwnd, IDOK), preview.has_value());
        const auto info = std::to_wstring(choice.count) + L"개 · 두께 " + dip_text(path.thickness).c_str() +
            L" DIP\n" + (path.notched ? L"홈 폭 " : L"틈 폭 ") + dip_text(choice.gap).c_str() + L" DIP";
        SetDlgItemTextW(hwnd, IDC_BEARING_INFO, info.c_str());
        InvalidateRect(GetDlgItem(hwnd, IDC_BEARING_VIEW), nullptr, FALSE);
    }

    bool set_width(HWND hwnd, int index) {
        if (index < 0 || static_cast<size_t>(index) >= widths.size()) return false;
        const double width = widths[index];
        const int previous = options.choices[row].count;
        const auto list = GetDlgItem(hwnd, IDC_BEARING_LIST);
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LB_RESETCONTENT, 0, 0);
        options.choices.clear();
        row = 0;
        // Only complete repeats fit around a closed track. Keep the gap in DIP
        // and let the remaining length determine the block size for each count.
        for (int count = 3; count <= 512; ++count) {
            const double pitch = options.tread->length / count;
            const double block = pitch - width;
            if (block < 1 || width > pitch * .99) break;
            if (count <= previous) row = static_cast<int>(options.choices.size());
            options.choices.push_back({count, 0, 0, block, width});
            const auto label = std::wstring(dip_text(block).c_str()) + L"\t" + std::to_wstring(count) + L"개";
            if (SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())) < 0) return false;
        }
        if (options.choices.empty()) return false;
        SendMessageW(list, LB_SETCURSEL, row, 0);
        SendMessageW(list, LB_SETTOPINDEX, std::max(0, row - 3), 0);
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);
        update_preview(hwnd);
        return true;
    }

    bool init_tread(HWND hwnd) {
        const auto& path = *options.tread;
        const double initial = options.choices[row].gap;
        const double limit = std::min(path.length/3 - 1, path.length/3 * .99);
        // Retain the original widths and offer round DIP values at each scale.
        for (const auto& choice : options.choices) widths.push_back(displayed_dip(choice.gap));
        for (double step = .05; step <= limit; step *= 10)
            for (int i = 1; i <= 20 && i*step <= limit; ++i) widths.push_back(displayed_dip(i*step));
        std::erase_if(widths, [&](double w) { return w > limit || w == displayed_dip(initial); });
        widths.push_back(initial);
        std::ranges::sort(widths);
        widths.erase(std::unique(widths.begin(), widths.end()), widths.end());
        const auto list = GetDlgItem(hwnd, IDC_TREAD_WIDTH);
        for (double width : widths) {
            const auto label = dip_text(width);
            if (SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())) < 0) return false;
        }
        const int tab = 90;
        SendDlgItemMessageW(hwnd, IDC_BEARING_LIST, LB_SETTABSTOPS, 1, reinterpret_cast<LPARAM>(&tab));
        const int index = static_cast<int>(std::ranges::find(widths, initial)-widths.begin());
        SendMessageW(list, LB_SETCURSEL, index, 0);
        SendMessageW(list, LB_SETTOPINDEX, std::max(0, index - 3), 0);
        return set_width(hwnd, index);
    }
};

INT_PTR CALLBACK placement_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* dialog = reinterpret_cast<PlacementDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        dialog = reinterpret_cast<PlacementDialog*>(lp);
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        const auto& tread = dialog->options.tread;
        if (tread && tread->notched) {
            SetWindowTextW(hwnd, L"외곽 홈 배치");
            SetDlgItemTextW(hwnd, IDC_TREAD_WIDTH_LABEL, L"1. 홈 폭 (DIP)");
            SetDlgItemTextW(hwnd, IDC_TREAD_LENGTH_LABEL, L"2. 홈 사이 길이 (DIP)");
        }
        dialog->appearance.apply(hwnd, GetDpiForWindow(hwnd));
        if (tread) {
            if (!dialog->init_tread(hwnd)) EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        const auto list = GetDlgItem(hwnd, IDC_BEARING_LIST);
        const int tabs[]{50, 120};
        SendMessageW(list, LB_SETTABSTOPS, 2, reinterpret_cast<LPARAM>(tabs));
        for (const auto& choice : dialog->options.choices) {
            const auto label = std::to_wstring(choice.count) + L"개\t" + dip_text(choice.ball).c_str()
                             + L"\t" + dip_text(choice.inner).c_str();
            if (SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())) < 0) {
                EndDialog(hwnd, IDCANCEL);
                return TRUE;
            }
        }
        SendMessageW(list, LB_SETCURSEL, dialog->row, 0);
        SendMessageW(list, LB_SETTOPINDEX, std::max(0, dialog->row - 3), 0);
        const auto& best = dialog->options.choices[dialog->row];
        const auto info = L"추천 " + std::to_wstring(best.count) + L"개\n현재 내원 크기에 가장 가깝습니다.";
        SetDlgItemTextW(hwnd, IDC_BEARING_INFO, info.c_str());
        return TRUE;
    }
    if (!dialog) return FALSE;
    if (msg == WM_DRAWITEM && wp == IDC_BEARING_VIEW) {
        const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        const auto& colors = dialog->appearance.core.colors();
        ui::fill(item.hDC, item.rcItem, colors.canvas);
        Gdiplus::Graphics g(item.hDC);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::Pen pen(Gdiplus::Color(GetRValue(colors.text), GetGValue(colors.text), GetBValue(colors.text)),
                         static_cast<float>(dialog->appearance.core.px(1)));
        const auto& choice = dialog->options.choices[dialog->row];
        const auto& r = item.rcItem;
        const Point center{(r.left+r.right)/2., (r.top+r.bottom)/2.};
        if (dialog->options.tread) {
            const auto& shape = dialog->preview;
            if (!shape) {
                dialog->appearance.core.text(item.hDC, r, L"다른 폭이나 길이를 선택하세요.", ui::Type::body,
                    colors.text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                return TRUE;
            }
            const auto b = design::bounds(*shape);
            const auto pad = dialog->appearance.core.px(10);
            const double scale = std::min((r.right-r.left-pad)/(b.right-b.left), (r.bottom-r.top-pad)/(b.bottom-b.top));
            Gdiplus::SolidBrush brush(Gdiplus::Color(GetRValue(colors.text), GetGValue(colors.text), GetBValue(colors.text)));
            std::vector<Gdiplus::PointF> vertices;
            Gdiplus::GraphicsPath outline(Gdiplus::FillModeAlternate);
            for (const auto& ring : *shape->contours) {
                vertices.clear();
                for (auto q : ring) {
                    const auto p = design::contour_point(*shape, q);
                    vertices.emplace_back(float(center.x + (p.x-(b.left+b.right)/2)*scale),
                                          float(center.y + (p.y-(b.top+b.bottom)/2)*scale));
                }
                outline.AddPolygon(vertices.data(), static_cast<int>(vertices.size()));
            }
            g.FillPath(&brush, &outline);
            return TRUE;
        }
        const double outer = choice.inner + 2*choice.ball;
        const double scale = (std::min(r.right-r.left, r.bottom-r.top) - dialog->appearance.core.px(10)) / outer;
        const auto circle = [&](Point p, double diameter) {
            const auto size = static_cast<float>(scale * diameter);
            g.DrawEllipse(&pen, float(p.x)-size/2, float(p.y)-size/2, size, size);
        };
        circle(center, outer);
        circle(center, choice.inner);
        for (int i = 0; i < choice.count; ++i) {
            const auto p = choice.ball_center({}, i);
            circle({center.x + scale*p.x, center.y + scale*p.y}, choice.ball);
        }
        return TRUE;
    }
    if (msg != WM_COMMAND) return FALSE;
    if (LOWORD(wp) == IDCANCEL) { EndDialog(hwnd, IDCANCEL); return TRUE; }
    if (dialog->options.tread) {
        const auto width = GetDlgItem(hwnd, IDC_TREAD_WIDTH);
        if (LOWORD(wp) == IDC_TREAD_WIDTH && HIWORD(wp) == LBN_SELCHANGE) {
            if (!dialog->set_width(hwnd, static_cast<int>(SendMessageW(width, LB_GETCURSEL, 0, 0))))
                EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        if ((LOWORD(wp) == IDC_TREAD_WIDTH && HIWORD(wp) == LBN_DBLCLK) ||
            (LOWORD(wp) == IDOK && !lp && GetFocus() == width)) {
            SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(GetDlgItem(hwnd, IDC_BEARING_LIST)), TRUE);
            return TRUE;
        }
    }
    if (LOWORD(wp) != IDC_BEARING_LIST && LOWORD(wp) != IDOK) return FALSE;
    const auto row = SendDlgItemMessageW(hwnd, IDC_BEARING_LIST, LB_GETCURSEL, 0, 0);
    if (row < 0 || static_cast<size_t>(row) >= dialog->options.choices.size()) return TRUE;
    if (dialog->row != row) {
        dialog->row = static_cast<int>(row);
        if (dialog->options.tread) dialog->update_preview(hwnd);
        else InvalidateRect(GetDlgItem(hwnd, IDC_BEARING_VIEW), nullptr, FALSE);
    }
    if ((LOWORD(wp) == IDOK || HIWORD(wp) == LBN_DBLCLK) && (!dialog->options.tread || dialog->preview))
        EndDialog(hwnd, IDOK);
    return TRUE;
}

using GeometryFields = std::array<double, 4>;

GeometryFields geometry_values(design::Bounds b) {
    return {b.left, b.top, b.right - b.left, b.bottom - b.top};
}

std::wstring geometry_status(design::Bounds bounds) {
    const auto [x, y, width, height] = geometry_values(bounds);
    std::wstring line = L"X ";
    line += dip_text(x, true).c_str();
    line += L"   Y ";
    line += dip_text(y, true).c_str();
    line += L"   W ";
    line += dip_text(width, true).c_str();
    line += L"   H ";
    line += dip_text(height, true).c_str();
    line += L" DIP";
    return line;
}

std::optional<GeometryFields> read_geometry_fields(HWND parent, const GeometryFields& previous) {
    std::array<double, 4> values{};
    for (std::size_t i = 0; i < values.size(); ++i) {
        const auto value = control_number(parent, geometryFields[i]);
        if (!value) return {};
        values[i] = *value == design::round_dip(previous[i]) ? previous[i] : design::round_dip(*value);
    }
    return values;
}

const wchar_t* read_object_geometry(HWND parent, Shape& shape) {
    const auto previous = geometry_values(design::frame_bounds(shape));
    const auto values = read_geometry_fields(parent, previous);
    if (!values) return L"위치와 크기를 숫자로 입력하세요.";
    const auto [x, y, width, height] = *values;
    if (*values != previous && !design::set_bounds(shape, {x, y}, {width, height}))
        return L"이 도형에 적용할 수 있는 위치와 크기를 입력하세요.";
    return nullptr;
}

struct ArtboardOptions {
    ui::DialogAppearance appearance;
    std::optional<design::Bounds> board;
};

struct GuideTransparencyOptions {
    ui::DialogAppearance appearance;
    unsigned value;
};

INT_PTR CALLBACK guide_transparency_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    auto* options = reinterpret_cast<GuideTransparencyOptions*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (message == WM_INITDIALOG) {
        options = reinterpret_cast<GuideTransparencyOptions*>(lp);
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        options->appearance.apply(hwnd, GetDpiForWindow(hwnd));
        SendDlgItemMessageW(hwnd, IDC_GUIDE_SLIDER, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
        SendDlgItemMessageW(hwnd, IDC_GUIDE_SLIDER, TBM_SETPOS, TRUE, options->value);
    } else if (!options) {
        return FALSE;
    }
    if (message == WM_INITDIALOG || message == WM_HSCROLL) {
        const auto value = SendDlgItemMessageW(hwnd, IDC_GUIDE_SLIDER, TBM_GETPOS, 0, 0);
        SetDlgItemTextW(hwnd, IDC_GUIDE_PERCENT, (std::to_wstring(value) + L"%").c_str());
        return TRUE;
    }
    if (message == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)) {
        options->value = static_cast<unsigned>(SendDlgItemMessageW(hwnd, IDC_GUIDE_SLIDER, TBM_GETPOS, 0, 0));
        EndDialog(hwnd, LOWORD(wp));
        return TRUE;
    }
    return FALSE;
}

constexpr double a4Width = 210.0 * ui::baseDpi / 25.4;
constexpr double a4Height = 297.0 * ui::baseDpi / 25.4;
constexpr struct { const wchar_t* label; double width, height; } boardPresets[]{
    {L"사용자 지정", 0, 0}, {L"모바일 390 × 844", 390, 844},
    {L"태블릿 768 × 1024", 768, 1024}, {L"PC 데스크톱 1920 × 1080", 1920, 1080},
    {L"A4 세로 210 × 297 mm", a4Width, a4Height}, {L"A4 가로 297 × 210 mm", a4Height, a4Width}
};
constexpr design::Bounds defaultBoard{0, 0, 1920, 1080};

INT_PTR CALLBACK artboard_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* options = reinterpret_cast<ArtboardOptions*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        options = reinterpret_cast<ArtboardOptions*>(lp);
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        options->appearance.apply(hwnd, GetDpiForWindow(hwnd));
        const auto b = options->board.value_or(defaultBoard);
        const double values[]{b.left, b.top, b.right - b.left, b.bottom - b.top};
        int selected = 0;
        for (int i = 0; i < static_cast<int>(std::size(boardPresets)); ++i) {
            const auto& preset = boardPresets[i];
            SendDlgItemMessageW(hwnd, IDC_BOARD_PRESET, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(preset.label));
            if (std::abs(values[2] - preset.width) < 1e-7 && std::abs(values[3] - preset.height) < 1e-7) selected = i;
        }
        for (std::size_t i = 0; i < std::size(values); ++i) set_control_number(hwnd, geometryFields[i], values[i]);
        SendDlgItemMessageW(hwnd, IDC_BOARD_PRESET, CB_SETCURSEL, selected, 0);
        EnableWindow(GetDlgItem(hwnd, IDC_CLEAR), options->board.has_value());
        return TRUE;
    }
    if (msg != WM_COMMAND || !options) return FALSE;
    switch (LOWORD(wp)) {
    case IDC_BOARD_PRESET:
        if (HIWORD(wp) == CBN_SELCHANGE) {
            const auto index = SendDlgItemMessageW(hwnd, IDC_BOARD_PRESET, CB_GETCURSEL, 0, 0);
            if (index > 0 && index < static_cast<LRESULT>(std::size(boardPresets))) {
                set_control_number(hwnd, IDC_OBJECT_WIDTH, boardPresets[index].width);
                set_control_number(hwnd, IDC_OBJECT_HEIGHT, boardPresets[index].height);
                SendDlgItemMessageW(hwnd, IDC_BOARD_PRESET, CB_SETCURSEL, index, 0);
            }
        }
        return TRUE;
    case IDC_OBJECT_WIDTH: case IDC_OBJECT_HEIGHT:
        if (HIWORD(wp) == EN_CHANGE) SendDlgItemMessageW(hwnd, IDC_BOARD_PRESET, CB_SETCURSEL, 0, 0);
        return TRUE;
    case IDC_CLEAR:
        options->board.reset();
        EndDialog(hwnd, IDOK);
        return TRUE;
    case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
    case IDOK: {
        const auto original = geometry_values(options->board.value_or(defaultBoard));
        auto values = read_geometry_fields(hwnd, original);
        // Keep the exact paper ratio during layout despite rounded input fields.
        const auto index = SendDlgItemMessageW(hwnd, IDC_BOARD_PRESET, CB_GETCURSEL, 0, 0);
        if (values && index > 0 && index < static_cast<LRESULT>(std::size(boardPresets))) {
            (*values)[2] = boardPresets[index].width;
            (*values)[3] = boardPresets[index].height;
        }
        Document candidate;
        if (options->board && values == original) {
            EndDialog(hwnd, IDOK);
            return TRUE;
        }
        if (!values || !design::set_artboard(candidate, {(*values)[0], (*values)[1]}, {(*values)[2], (*values)[3]})) {
            SetDlgItemTextW(hwnd, IDC_ERROR, L"좌표 범위 내에서 너비와 높이를 2 DIP 이상 입력하세요.");
            return TRUE;
        }
        options->board = candidate.artboard;
        EndDialog(hwnd, IDOK);
        return TRUE;
    }
    default: return FALSE;
    }
}

INT_PTR CALLBACK annotation_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* annotation = reinterpret_cast<Annotation*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        annotation = reinterpret_cast<Annotation*>(lp);
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        annotation->appearance.apply(hwnd, GetDpiForWindow(hwnd));
        const auto field = GetDlgItem(hwnd, IDC_ANNOTATION);
        SendMessageW(field, EM_SETLIMITTEXT, annotation->intent ? design::maxIntentLength : design::maxLabelLength, 0);
        SetWindowTextW(field, annotation->value.c_str());
        if (!annotation->intent) {
            const auto text = GetDlgItem(hwnd, IDC_OBJECT_TEXT);
            const auto change = GetDlgItem(hwnd, IDC_ICON_CHANGE);
            ShowWindow(change, annotation->shape->kind == Kind::icon ? SW_SHOW : SW_HIDE);
            populate_text_options(hwnd, *annotation->shape);
            ui::add_tooltip(GetDlgItem(hwnd, IDC_TEXT_PLACEMENT), L"문구 정렬");
            EnableWindow(text, !annotation->noText);
            EnableWindow(GetDlgItem(hwnd, IDC_OBJECT_TEXT_LABEL), !annotation->noText);
            EnableWindow(GetDlgItem(hwnd, IDC_TEXT_PLACEMENT), !annotation->noText);
            EnableWindow(GetDlgItem(hwnd, IDC_WRAP_TEXT), !annotation->noText);
            const auto b = design::frame_bounds(*annotation->shape);
            const double values[]{b.left, b.top, b.right - b.left, b.bottom - b.top};
            for (std::size_t i = 0; i < std::size(geometryFields); ++i) {
                const auto geometry = GetDlgItem(hwnd, geometryFields[i]);
                set_control_number(hwnd, geometryFields[i], values[i]);
                if (i >= 2 && values[i] == 0) EnableWindow(geometry, FALSE);
            }
            SetFocus(annotation->noText || annotation->text.empty() ? field : text);
            SendMessageW(GetFocus(), EM_SETSEL, 0, -1);
            return FALSE;
        }
        return TRUE;
    }
    if (msg != WM_COMMAND || !annotation) return FALSE;
    if (LOWORD(wp) == IDC_ICON_CHANGE && annotation->shape && annotation->shape->kind == Kind::icon) {
        const auto instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(hwnd, GWLP_HINSTANCE));
        if (const auto icon = design::pick_icon(instance, hwnd, annotation->appearance.theme, annotation->shape->icon))
            annotation->shape->icon = *icon;
        return TRUE;
    }
    if (LOWORD(wp) == IDOK) {
        auto value = control_text(hwnd, IDC_ANNOTATION);
        auto text = annotation->intent ? std::wstring{} : read_display_text(hwnd, annotation->text);
        if (!design::valid_annotation(value, annotation->intent ? design::maxIntentLength : design::maxLabelLength) ||
            !design::valid_annotation(text, design::maxTextLength)) {
            MessageBeep(MB_ICONWARNING);
            return TRUE;
        }
        if (annotation->shape) {
            if (const auto error = read_object_geometry(hwnd, *annotation->shape)) {
                SetDlgItemTextW(hwnd, IDC_ERROR, error);
                return TRUE;
            }
            read_text_options(hwnd, *annotation->shape);
        }
        annotation->value = std::move(value);
        annotation->text = std::move(text);
        EndDialog(hwnd, IDOK);
        return TRUE;
    }
    if (LOWORD(wp) == IDCANCEL) {
        EndDialog(hwnd, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

INT_PTR CALLBACK color_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* options = reinterpret_cast<ColorOptions*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        options = reinterpret_cast<ColorOptions*>(lp);
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        auto& appearance = options->appearance;
        appearance.apply(hwnd, GetDpiForWindow(hwnd));
        SetWindowTextW(hwnd, options->title);
        if (!options->picker.create(hwnd, hwnd, appearance.core, IDC_PICKER)) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        options->picker.add_quick_colors();
        options->picker.set_color(options->initial);
        RECT area{};
        GetClientRect(hwnd, &area);
        RECT footer{0, 219, 0, 219};
        MapDialogRect(hwnd, &footer);
        options->picker.place({0, 0, area.right, footer.top});
        const auto firstButton = GetDlgItem(hwnd, IDC_DEFAULT_COLOR);
        SetWindowPos(options->picker.window(), GetWindow(firstButton, GW_HWNDPREV), 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetFocus(options->picker.window());
        return FALSE;
    }
    if (msg != WM_COMMAND || !options) return FALSE;
    switch (LOWORD(wp)) {
    case IDOK:
        // Losing focus commits a typed HEX value in the shared picker.
        SetFocus(GetDlgItem(hwnd, IDOK));
        options->result = options->picker.color();
        EndDialog(hwnd, IDOK);
        return TRUE;
    case IDC_DEFAULT_COLOR:
        options->result.reset();
        EndDialog(hwnd, IDOK);
        return TRUE;
    case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
    default: return FALSE;
    }
}

std::optional<int> read_integer(HWND dialog, int id) {
    const auto edit = GetDlgItem(dialog, id);
    const int length = GetWindowTextLengthW(edit);
    wchar_t text[6]{};
    if (length <= 0 || length >= static_cast<int>(ARRAYSIZE(text)) ||
        GetWindowTextW(edit, text, ARRAYSIZE(text)) != length) return {};
    int value = 0;
    for (int i = 0; i < length; ++i) {
        if (text[i] < L'0' || text[i] > L'9') return {};
        value = value * 10 + (text[i] - L'0');
    }
    if (value > design::maxGap) return {};
    return value;
}

struct PatternDialog {
    ui::DialogAppearance appearance;
    ui::Theme theme;
    design::FillPattern pattern;
    std::uint32_t background;
};

INT_PTR CALLBACK pattern_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* dlg = reinterpret_cast<PatternDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        dlg = reinterpret_cast<PatternDialog*>(lp);
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        dlg->appearance.apply(hwnd, GetDpiForWindow(hwnd));
        constexpr const wchar_t* names[]{L"오른쪽 위 사선", L"오른쪽 아래 사선", L"점", L"가로선", L"세로선",
            L"격자", L"마름모 그물", L"체크", L"벽돌", L"지그재그", L"십자", L"고리"};
        static_assert(std::size(names) == design::patternKeys.size());
        for (auto name : names) SendDlgItemMessageW(hwnd, IDC_PATTERN_LIST, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
        SendDlgItemMessageW(hwnd, IDC_PATTERN_LIST, LB_SETCURSEL, static_cast<int>(dlg->pattern.kind), 0);
        SendDlgItemMessageW(hwnd, IDC_PATTERN_SPACE, EM_SETLIMITTEXT, 3, 0);
        SetDlgItemInt(hwnd, IDC_PATTERN_SPACE, dlg->pattern.spacing, FALSE);
        return TRUE;
    }
    if (!dlg) return FALSE;
    if (msg == WM_DRAWITEM && wp == IDC_PATTERN_VIEW) {
        const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        const auto& r = item.rcItem;
        ui::fill(item.hDC, r, dlg->appearance.core.colors().canvas);
        Gdiplus::Graphics g(item.hDC);
        const float scale = GetDpiForWindow(hwnd) / 96.f;
        g.ScaleTransform(scale, scale);
        const Gdiplus::RectF area(0,0,r.right/scale,r.bottom/scale);
        Gdiplus::GraphicsPath path;
        path.AddRectangle(area);
        Gdiplus::SolidBrush base(Gdiplus::Color(dlg->background));
        g.FillPath(&base, &path);
        design::paint_pattern(g, path, {0,0,area.Width,area.Height}, dlg->pattern, scale);
        return TRUE;
    }
    if (msg != WM_COMMAND) return FALSE;
    const int action = LOWORD(wp);
    if (action == IDCANCEL || action == IDC_CLEAR) { EndDialog(hwnd, action); return TRUE; }
    if (action == IDC_PATTERN_COLOR) {
        ColorOptions color{ui::DialogAppearance(dlg->theme), {}, L"패턴 색상", dlg->pattern.color, {}};
        if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_COLOR), hwnd, color_proc,
                            reinterpret_cast<LPARAM>(&color)) == IDOK)
            dlg->pattern.color = color.result.value_or(design::FillPattern{}.color);
    } else if (action == IDC_PATTERN_LIST || action == IDC_PATTERN_SPACE || action == IDOK) {
        const auto row = SendDlgItemMessageW(hwnd, IDC_PATTERN_LIST, LB_GETCURSEL, 0, 0);
        if (row < 0) return TRUE;
        dlg->pattern.kind = static_cast<design::PatternKind>(row);
        const auto spacing = read_integer(hwnd, IDC_PATTERN_SPACE).value_or(0);
        if (spacing < design::minPatternSpacing || spacing > 128) {
            SetDlgItemTextW(hwnd, IDC_ERROR, L"간격은 2~128 DIP로 입력하세요.");
            return TRUE;
        }
        SetDlgItemTextW(hwnd, IDC_ERROR, L"");
        dlg->pattern.spacing = spacing;
        if (action == IDOK || (action == IDC_PATTERN_LIST && HIWORD(wp) == LBN_DBLCLK)) {
            EndDialog(hwnd, IDOK);
            return TRUE;
        }
    } else return FALSE;
    InvalidateRect(GetDlgItem(hwnd, IDC_PATTERN_VIEW), nullptr, FALSE);
    return TRUE;
}

INT_PTR CALLBACK options_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* options = reinterpret_cast<Options*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        options = reinterpret_cast<Options*>(lp);
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        options->appearance.apply(hwnd, GetDpiForWindow(hwnd));
        if (options->guide) {
            SetDlgItemInt(hwnd, IDC_HORIZONTAL, options->first, FALSE);
            SetDlgItemInt(hwnd, IDC_VERTICAL, options->second, FALSE);
            EnableWindow(GetDlgItem(hwnd, IDC_CLEAR), options->canClear);
            if (!options->canSet) {
                EnableWindow(GetDlgItem(hwnd, IDOK), FALSE);
                EnableWindow(GetDlgItem(hwnd, IDC_HORIZONTAL), FALSE);
                EnableWindow(GetDlgItem(hwnd, IDC_VERTICAL), FALSE);
                SetDlgItemTextW(hwnd, IDC_ERROR, L"기준으로 쓸 사각형을 먼저 선택하세요.");
            }
        } else {
            SetDlgItemInt(hwnd, IDC_RADIUS, options->first, FALSE);
        }
        return TRUE;
    }
    if (msg != WM_COMMAND || !options) return FALSE;
    const int id = LOWORD(wp);
    if (id == IDCANCEL || (id == IDC_CLEAR && options->guide && options->canClear)) {
        EndDialog(hwnd, id);
        return TRUE;
    }
    if (id != IDOK || (options->guide && !options->canSet)) return FALSE;
    const auto a = read_integer(hwnd, options->guide ? IDC_HORIZONTAL : IDC_RADIUS);
    const auto b = options->guide ? read_integer(hwnd, IDC_VERTICAL) : std::optional{0};
    if (!a || !b) {
        SetDlgItemTextW(hwnd, IDC_ERROR, L"0부터 10000까지의 정수를 입력하세요.");
        return TRUE;
    }
    options->first = *a;
    options->second = *b;
    EndDialog(hwnd, IDOK);
    return TRUE;
}

fs::path pick_image_path(HWND owner, const wchar_t* title) {
    winrt::com_ptr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.put())))) return {};
    dialog->SetTitle(title);
    dialog->SetFileTypes(ARRAYSIZE(imageFiles), imageFiles);
    dialog->SetOptions(FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST);
    if (FAILED(dialog->Show(owner))) return {};
    winrt::com_ptr<IShellItem> item;
    PWSTR path{};
    if (FAILED(dialog->GetResult(item.put())) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) return {};
    const fs::path source(path);
    CoTaskMemFree(path);
    return source;
}

struct VectorJob {
    std::atomic_bool done{};
    ULONGLONG started = GetTickCount64(), displayedSeconds{};
    std::wstring name, error;
    Document result;
};

struct LibraryDialog {
    ui::DialogAppearance appearance;
    const Document& source;
    std::vector<int> selection;
    std::vector<std::wstring> names;
    Document preview;
    design::CanvasResources resources;
    std::shared_ptr<VectorJob> job;
    std::shared_ptr<const design::ShapeImage> reference;
    HWND hwnd{};

    void status(const std::wstring& text) {
        SetDlgItemTextW(hwnd, IDC_LIB_STATUS, text.c_str());
    }

    void buttons() {
        EnableWindow(GetDlgItem(hwnd, IDOK), !job && !preview.shapes.empty());
        EnableWindow(GetDlgItem(hwnd, IDC_LIB_REMOVE), !job && !names.empty());
        EnableWindow(GetDlgItem(hwnd, IDC_LIB_ADD), !job && !selection.empty());
        EnableWindow(GetDlgItem(hwnd,IDC_LIB_CLEAR), !job && reference);
        for (int id : {IDC_LIB_NAME,IDC_LIB_PROMPT,IDC_LIB_GENERATE,IDC_LIB_STYLE,IDC_LIB_PALETTE,
                       IDC_LIB_DETAIL,IDC_LIB_LETTERING,IDC_LIB_ATTACH,IDC_LIB_PASTE})
            EnableWindow(GetDlgItem(hwnd, id), !job);
    }

    void attach(std::shared_ptr<const design::ShapeImage> image, const std::wstring& label) {
        if (image && !resources.image(image)) {
            status(L"이미지를 읽을 수 없습니다. 다른 파일을 선택하세요.");
            return;
        }
        reference = std::move(image);
        SetDlgItemTextW(hwnd,IDC_LIB_FILE,label.c_str());
        SetDlgItemTextW(hwnd,IDC_LIB_ATTACH,reference ? L"이미지 교체" : L"이미지 첨부");
        SetDlgItemTextW(hwnd,IDC_LIB_NOTICE,reference
            ? L"생성 시 설명과 참조 이미지 1장을 OpenAI로 전송합니다. API 사용료가 발생합니다."
            : L"생성 시 설명을 OpenAI로 전송합니다. API 사용료가 발생합니다.");
        InvalidateRect(GetDlgItem(hwnd,IDC_LIB_THUMB),nullptr,FALSE);
        buttons();
        status(reference ? L"참조 이미지만으로도 생성할 수 있습니다." : L"참조 이미지를 제거했습니다.");
    }

    void paint_reference(const DRAWITEMSTRUCT& item) {
        const auto r = item.rcItem;
        const auto& core = appearance.core;
        ui::fill(item.hDC, r, core.colors().canvas);
        if (!reference) return;
        auto* bitmap = resources.image(reference);
        if (!bitmap || !bitmap->GetWidth() || !bitmap->GetHeight()) return;
        const float scale = std::min(float(r.right-r.left)/bitmap->GetWidth(),float(r.bottom-r.top)/bitmap->GetHeight());
        const auto w = scale*bitmap->GetWidth(), h = scale*bitmap->GetHeight();
        Gdiplus::Graphics graphics(item.hDC);
        graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        graphics.DrawImage(bitmap,(r.left+r.right-w)/2,(r.top+r.bottom-h)/2,w,h);
    }

    int row() const {
        return static_cast<int>(SendDlgItemMessageW(hwnd, IDC_LIB_ITEMS, LB_GETCURSEL,0,0));
    }

    void select() {
        preview = {};
        const int index = row();
        if (index>=0 && index<static_cast<int>(names.size())) {
            if (!design::library_read(names[index],preview))
                status(L"디자인 파일을 불러올 수 없습니다.");
            else if (!job)
                status(std::to_wstring(preview.shapes.size()) + L"개 객체");
        }
        buttons();
        InvalidateRect(GetDlgItem(hwnd,IDC_LIB_PREVIEW),nullptr,FALSE);
    }

    void refresh(std::wstring_view selected = {}) {
        auto list = GetDlgItem(hwnd, IDC_LIB_ITEMS);
        SendMessageW(list, LB_RESETCONTENT,0,0);
        names = design::library_names();
        int index = 0;
        for (int i=0; i<static_cast<int>(names.size()); ++i) {
            SendMessageW(list,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(names[i].c_str()));
            if (names[i]==selected) index=i;
        }
        if (!names.empty()) SendMessageW(list,LB_SETCURSEL,index,0);
        select();
    }

    void add(const std::wstring& name, const Document& item) {
        const auto error = design::library_add(name,item);
        if (!error.empty()) { status(error); return; }
        refresh(name);
        SetDlgItemTextW(hwnd,IDC_LIB_NAME,L"");
        status(L"‘" + name + L"’ 디자인을 저장했습니다.");
    }

    void generate(std::wstring name) {
        auto prompt = control_text(hwnd,IDC_LIB_PROMPT);
        if (!reference && prompt.find_first_not_of(L" \r\n\t")==prompt.npos) {
            status(L"그림 설명을 입력하거나 참조 이미지를 첨부하세요.");
            SetFocus(GetDlgItem(hwnd,IDC_LIB_PROMPT));
            return;
        }
        const design::VectorOptions options{
            SendDlgItemMessageW(hwnd,IDC_LIB_STYLE,CB_GETCURSEL,0,0)==1,
            SendDlgItemMessageW(hwnd,IDC_LIB_PALETTE,CB_GETCURSEL,0,0)==1, reference,
            SendDlgItemMessageW(hwnd,IDC_LIB_DETAIL,CB_GETCURSEL,0,0)==0,
            IsDlgButtonChecked(hwnd,IDC_LIB_LETTERING)==BST_CHECKED};
        job = std::make_shared<VectorJob>();
        job->name = std::move(name);
        if (!SetTimer(hwnd,1,120,nullptr)) {
            job.reset();
            status(L"생성 작업을 시작할 수 없습니다.");
            return;
        }
        try {
            // The worker never touches the dialog, document or library files.
            std::thread([task=job, prompt=std::move(prompt), options] {
                try {
                    winrt::init_apartment();
                    task->error = design::generate_vector(prompt, task->result, options);
                    winrt::uninit_apartment();
                } catch (...) { task->error = L"벡터 생성에 실패했습니다."; }
                task->done.store(true, std::memory_order_release);
            }).detach();
        } catch (...) {
            KillTimer(hwnd,1);
            job.reset();
            status(L"생성 작업을 시작할 수 없습니다.");
            return;
        }
        buttons();
        status(L"GPT-6.2 Sol이 벡터를 생성하고 있습니다…");
    }

    void paint(const DRAWITEMSTRUCT& item) {
        const auto& uiContext = appearance.core;
        const auto r = item.rcItem;
        const auto b = design::content_bounds(preview,false);
        if (!b) {
            ui::fill(item.hDC,r,uiContext.colors().canvas);
            uiContext.text(item.hDC,r,L"저장한 디자인을 선택하세요.",ui::Type::body,
                           uiContext.colors().muted,DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            return;
        }
        const auto pad = uiContext.px(12);
        const auto scale = std::min((r.right-r.left-2*pad)/std::max(1.,b->right-b->left),
                                    (r.bottom-r.top-2*pad)/std::max(1.,b->bottom-b->top));
        const Point offset{(r.right+r.left)/(2*scale)-(b->right+b->left)/2,
                           (r.bottom+r.top)/(2*scale)-(b->bottom+b->top)/2};
        design::paint_canvas(item.hDC,r,r,uiContext,preview,resources,-1,-1,offset,
            scale*ui::baseDpi/uiContext.dpi(),{},{},{},design::defaultMultiSelectionArgb,false,false);
    }
};

INT_PTR CALLBACK library_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* d = reinterpret_cast<LibraryDialog*>(GetWindowLongPtrW(hwnd,DWLP_USER));
    if (msg == WM_INITDIALOG) {
        d = reinterpret_cast<LibraryDialog*>(lp);
        d->hwnd = hwnd;
        SetWindowLongPtrW(hwnd,DWLP_USER,lp);
        d->appearance.apply(hwnd,GetDpiForWindow(hwnd));
        SendDlgItemMessageW(hwnd,IDC_LIB_NAME,EM_SETLIMITTEXT,64,0);
        SendDlgItemMessageW(hwnd,IDC_LIB_PROMPT,EM_SETLIMITTEXT,2000,0);
        SendDlgItemMessageW(hwnd,IDC_LIB_NAME,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"예: 볼 베어링"));
        const auto init_choice = [&](int id, const wchar_t* first, const wchar_t* second) {
            for (auto text : {first,second})
                SendDlgItemMessageW(hwnd,id,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text));
            SendDlgItemMessageW(hwnd,id,CB_SETCURSEL,0,0);
        };
        init_choice(IDC_LIB_STYLE,L"일반",L"외곽선만 · 굵기 1");
        init_choice(IDC_LIB_PALETTE,L"색상 사용",L"모노크롬");
        init_choice(IDC_LIB_DETAIL,L"섬세한 조형",L"단순한 조형");
        const auto lettering = GetDlgItem(hwnd,IDC_LIB_LETTERING);
        (void)ui::style_tool_button(lettering, d->appearance.core, Icon::none, ui::ToolLabel::toggle, true);
        ui::add_tooltip(lettering, L"설명과 참조 이미지의 문자를 벡터 윤곽선으로 포함");
        d->refresh();
        if (d->names.empty()) SetFocus(GetDlgItem(hwnd,IDC_LIB_NAME));
        return d->names.empty() ? FALSE : TRUE;
    }
    if (!d) return FALSE;
    if (msg==WM_DRAWITEM && wp==IDC_LIB_THUMB) {
        d->paint_reference(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));
        return TRUE;
    }
    if (msg==WM_DRAWITEM && wp==IDC_LIB_PREVIEW) {
        d->paint(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));
        return TRUE;
    }
    if (msg==WM_TIMER && wp==1 && d->job) {
        if (!d->job->done.load(std::memory_order_acquire)) {
            const auto seconds = (GetTickCount64()-d->job->started)/1000;
            if (seconds != d->job->displayedSeconds) {
                d->job->displayedSeconds = seconds;
                d->status(L"GPT-6.2 Sol이 벡터를 생성하고 있습니다…  " + std::to_wstring(seconds) + L"초 경과");
            }
            return TRUE;
        }
        KillTimer(hwnd,1);
        const auto job = std::move(d->job);
        d->buttons();
        if (job->error.empty()) d->add(job->name,job->result);
        else d->status(job->error);
        return TRUE;
    }
    if (msg==WM_CLOSE || (msg==WM_COMMAND && LOWORD(wp)==IDCANCEL)) {
        if (d->job && MessageBoxW(hwnd,L"닫으면 생성 결과가 저장되지 않습니다. 이미 전송된 요청은 과금될 수 있습니다. 닫을까요?",
            L"디자인 라이브러리",MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING)!=IDYES) return TRUE;
        KillTimer(hwnd,1);
        EndDialog(hwnd,IDCANCEL);
        return TRUE;
    }
    if (msg!=WM_COMMAND) return FALSE;
    const auto id = LOWORD(wp);
    if (id==IDC_LIB_ITEMS && HIWORD(wp)==LBN_SELCHANGE) { d->select(); return TRUE; }
    if (d->job) return FALSE;
    if (id==IDC_LIB_ATTACH) {
        const auto file = pick_image_path(hwnd,L"벡터 생성용 참조 이미지 선택");
        if (file.empty()) return TRUE;
        auto image = design::load_shape_image(file);
        if (image) d->attach(std::move(image),file.filename().wstring());
        else d->status(L"24 MiB 이하의 PNG, JPEG, BMP, GIF 또는 TIFF 파일을 선택하세요.");
        return TRUE;
    }
    if (id==IDC_LIB_PASTE) {
        bool raster{};
        auto doc = design::read_design_clipboard(hwnd,raster,nullptr,1,true);
        if (raster && doc.shapes.size()==1 && doc.shapes.front().image)
            d->attach(doc.shapes.front().image,L"클립보드 이미지");
        else d->status(L"이미지 또는 이미지 파일 한 개를 복사한 뒤 다시 붙여넣으세요.");
        return TRUE;
    }
    if (id==IDC_LIB_CLEAR) {
        d->attach({},L"첨부 없음");
        return TRUE;
    }
    if (id==IDOK || (id==IDC_LIB_ITEMS && HIWORD(wp)==LBN_DBLCLK)) {
        if (!d->preview.shapes.empty()) EndDialog(hwnd,IDOK);
        return TRUE;
    }
    if (id==IDC_LIB_REMOVE) {
        const int row = d->row();
        if (row<0 || row>=static_cast<int>(d->names.size())) return TRUE;
        const auto name = d->names[row];
        if (MessageBoxW(hwnd,(L"라이브러리에서 ‘"+name+L"’ 파일을 삭제할까요? 이미 삽입한 객체는 유지됩니다.").c_str(),
            L"디자인 삭제",MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2)==IDYES) {
            if (design::library_remove(name)) { d->refresh(); d->status(L"디자인을 삭제했습니다."); }
            else d->status(L"파일을 삭제할 수 없습니다.");
        }
        return TRUE;
    }
    if (id==IDC_LIB_ADD || id==IDC_LIB_GENERATE) {
        auto name = control_text(hwnd,IDC_LIB_NAME);
        if (auto error=design::library_check(name); !error.empty()) {
            d->status(error);
            SetFocus(GetDlgItem(hwnd,IDC_LIB_NAME));
        } else if (id==IDC_LIB_GENERATE) d->generate(std::move(name));
        else d->add(name,design::selection_fragment(d->source,design::expand_groups(d->source,d->selection)));
        return TRUE;
    }
    return FALSE;
}

struct DocumentTab {
    fs::path docPath;
    std::optional<design::FileRevision> docRevision;
    std::wstring untitled;
    Document doc;
    design::History history;
    int selected = -1;
    std::vector<int> additional;
    int horizontalGap = 24, verticalGap = 32;
    Point offset{};
    double zoom = 1.0;
    bool boardFitted{};
    bool floatingDismissed{};

    std::wstring title() const { return docPath.empty() ? untitled : docPath.filename().wstring(); }
};

// Use exact neighbour coordinates so neither edge inherits a slight tilt.
std::optional<Point> square_corner(const design::Shape& shape, int index) {
    const int count = design::anchor_count(shape.kind);
    const auto tip = shape.points[index];
    const auto prev = shape.points[(index + count - 1) % count];
    const auto next = shape.points[(index + 1) % count];
    Point first{prev.x, next.y}, second{next.x, prev.y};
    const auto distance = [&](Point p) { return std::hypot(p.x - tip.x, p.y - tip.y); };
    if (distance(second) < distance(first)) std::swap(first, second);
    auto adjusted = shape;
    adjusted.points[index] = first;
    if (design::valid(adjusted)) return first;
    return {};
}

class Window : private DocumentTab {
public:
    explicit Window(HINSTANCE instance) : instance(instance) {}
    bool create(int show, std::span<const fs::path> initial);
    bool floating_key(const MSG& msg);
    bool fullscreen_key(const MSG& msg);
    bool geometry_key(const MSG& msg);
    bool inspector_key(MSG& msg);
    void shift_hover(bool down);
    bool console_key(MSG& msg);
    bool translate_shortcut(MSG& msg) const { return shortcuts.translate(hwnd, msg); }
    bool floating_focus() const;
    void scroll_to_floating_focus();
    HWND hwnd{};

private:
    enum class Drag { none, shape, handle, edge, symmetricEdge, centerScale, pan, group, groupScale, marquee, rotate, connector };
    enum class KeyPress { none, initial, repeat };
    std::optional<Command> heldGeometryEdit;
    std::optional<WINDOWPLACEMENT> windowedPlacement;
    LONG_PTR windowedStyle{};

    HINSTANCE instance;
    HWND canvas{}, status{};
    HWND inspector{};
    bool inspectorWanted=true, inspectorVisible{}, refreshingPanel{};
    winrt::com_ptr<IAccPropServices> panelLabels;
    std::array<std::wstring,7> panelValues;
    std::wstring panelTitle,panelDetail;
    static LRESULT CALLBACK inspector_proc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
    void setup_inspector();
    void sync_inspector();
    void apply_inspector(int index);
    void paint_inspector(HDC dc);
    std::wstring lastStatus;
    void set_status(const wchar_t* text) {
        if (lastStatus==text) return;
        lastStatus=text;
        SetWindowTextW(status,text);
    }
    ui::Context appearance;
    ui::ToolbarLayout toolbar;
    ui::Tabs tabs;
    // The active state lives in Window. Only inactive slots hold a document.
    std::deque<DocumentTab> documents;
    int activeTab = -1;
    unsigned nextUntitled = 1;
    ui::Theme theme{};
    design::GuideVisibility guideVisibility;
    bool showLockIndicators = true;
    unsigned multiSelectionColor{};
    std::array<HWND, std::size(tools)> buttons{};
    HWND floatingPane{};
    HWND floatingBody{};
    HWND consoleEdit{};
    bool consoleOpen{};
    std::vector<std::wstring> consoleHistory;
    std::wstring consoleDraft;
    size_t consolePosition{};
    std::array<HWND, std::size(floatingTools)> floatingButtons{};
    std::unique_ptr<ui::ColorPicker> floatingPicker;
    std::optional<Command> floatingOption;
    std::optional<Command> suspendedFloatingOption;
    BatchUndo floatingBefore;
    bool floatingChanged{};
    int floatingInvalidField{};
    std::shared_ptr<const design::ShapeImage> floatingImage;
    bool floatingNeonAuto{}, updatingNeonPicker{};
    Icon floatingIcon = Icon::none;
    std::array<design::Arrowhead, 2> editedHeads{};
    std::optional<Point> rotationPivot;
    std::vector<std::pair<int, Shape>> transformStart;
    int rotationDelta{};
    bool scaleCentered{};
    double groupFactor = 1;
    RECT floatingBounds{};
    int floatingActionsWidth{};
    fs::path settingsFolder;
    design::Shortcuts shortcuts;
    std::wstring toolbarPath;
    design::CanvasResources canvasResources;
    design::CanvasNavigation navigation;
    design::CanvasNavigation::ViewChange viewChange = design::CanvasNavigation::ViewChange::immediate;
    bool lastIconSelection{};
    int toolbarHeight{}, handle = -1, hovered = -1;
    int copySource = -1;
    int preCopySelection = -1;
    std::optional<std::pair<int, int>> shiftRange;
    bool copyMoved{};
    bool integerResize{};
    LPARAM lastResizePosition{};
    std::optional<Shape> resizeBase;
    bool shiftHeld{};
    std::vector<int> preCopyAdditional;
    bool trackingMouse{};
    bool connectorTool{}, connectorDragMoved{};
    int connectorDraft = -1, magnetPreview = -1;
    design::ConnectorRoute connectorDragRoute;
    struct BendSelection {
        int index;
        std::size_t vertex;
        Point position;
        std::shared_ptr<const design::Connector> connector;
    };
    std::optional<BendSelection> selectedBend;
    Point start{}, panOrigin{};
    Drag drag = Drag::none;
    design::DragAxis dragAxis = design::DragAxis::free;
    Shape original;
    MoveUndo groupOrigin;
    std::optional<design::EdgeTargets> edgeTargets;
    design::SpatialIndex spatial;
    design::SpatialIndex* drag_index() {
        return doc.shapes.size()>=128 && drag!=Drag::rotate && drag!=Drag::group &&
            drag!=Drag::marquee && drag!=Drag::connector && drag!=Drag::pan ? &spatial : nullptr;
    }
    std::optional<Point> squareCorner;
    design::Bounds groupBounds{};
    Point marqueeEnd{};
    std::optional<Point> snapped;

    static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK canvas_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK floating_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref);
    LRESULT window_message(UINT msg, WPARAM wp, LPARAM lp);
    LRESULT canvas_message(UINT msg, WPARAM wp, LPARAM lp);
    HWND button(Command command) const;
    int width(Command command) const;
    void controls();
    void apply_theme(UINT dpi);
    void layout();
    void layout_floating();
    void toggle_floating_option(Command action);
    void focus_floating_option();
    void close_floating_option(bool commit = true);
    void suspend_floating_option();
    void resume_floating_option();
    bool floating_option_available(Command action) const;
    void layout_floating_body();
    void scroll_floating_body(int position);
    int floating_body_height() const;
    LRESULT floating_body_message(UINT msg, WPARAM wp, LPARAM lp);
    void apply_floating_option(int action);
    void preview_floating_option(int action);
    void choose_arrowhead(int end);
    void update_arrowhead_button(int end);
    void update(const wchar_t* notice = nullptr, bool sceneChanged = true);
    design::Bounds status_bounds() const;
    void update_zoom_controls();
    void remember(Edit before, int selectionBefore, std::span<const int> additionalBefore = {});
    void step_history(bool redoEdit);
    void choose_history();
    void new_document();
    void add_tab(DocumentTab tab);
    void activate_tab(int index);
    void close_tab(int index);
    bool confirm_all();
    int find_tab(const fs::path& path) const;
    void command(Command action, HWND source = nullptr, KeyPress key = KeyPress::none);
    void insert(Kind kind);
    Point insertion_point() const;
    void append_shape(Shape shape);
    void append_shapes(std::vector<Shape> shapes);
    void choose_object();
    void choose_component();
    void insert_component(design::Component component);
    void ungroup_components();
    void group_objects();
    void choose_handoff();
    void choose_artboard();
    void choose_artboard_color();
    void choose_arrangement(HWND trigger);
    void choose_layer();
    void arrange_selection(Command action);
    void stack_selection(Command action);
    void save_preview_file(bool pdf);
    void print_document(bool fitObjects);
    void annotate(bool intent);
    bool nudge(Command action, bool extend);
    void select_shapes(Command action);
    bool selected_locked() const;
    void toggle_selection_lock(int badge = -1);
    bool transform_selection(Command action, bool extend);
    void orient_selection(Command action);
    RECT rotation_handle(Point viewOffset) const;
    void paint_rotation_handle(HDC dc, Point viewOffset) const;
    void paint_magnets(HDC dc, Point viewOffset) const;
    void place_connector_end(Shape& arrow, int end, Point point);
    void replace_selection(std::span<const int> indices, std::vector<Shape> shapes, std::vector<Shape> additions = {});
    void convert(Command action);
    void choose_transform();
    void choose_rotation(HWND source);
    void choose_stroke_width();
    void choose_settings();
    std::vector<design::ShortcutCommand> commands_catalog();
    void choose_shortcuts();
    void choose_command();
    void toggle_console();
    void close_console();
    bool focus_console();
    void run_console(const wchar_t* menuCommand = nullptr);
    std::wstring shortcut_label(const wchar_t* label, Command action) const;
    void choose_guide_transparency();
    void apply_style(std::span<const int> indices, const design::StylePatch& patch);
    void options(bool guide);
    bool choose_color(Command action);
    std::uint32_t selection_color(std::span<const int> indices, bool fill) const;
    const Shape& primary_neon_shape(std::span<const int> indices) const;
    std::uint32_t selection_neon_color(std::span<const int> indices);
    void apply_object(Shape shape);
    bool copy_selection();
    bool paste_selection();
    void duplicate_selection();
    void remove_selection();
    void track_group_drag();
    std::vector<int> selection_order() const;
    std::vector<int> selection_indices() const;
    void toggle_selection(int index);
    void merge_selected();
    bool confirm_changes();
    void open_file(const fs::path& path);
    void drop_file(HDROP drop);
    void choose_file();
    std::shared_ptr<const design::ShapeImage> pick_shape_image();
    void choose_image_fill();
    bool choose_pattern();
    void change_image_fill(bool clear);
    bool save_file(bool as, bool saveCopy = false);
    double view_scale() const;
    Point at(LPARAM lp) const;
    void wheel(WPARAM wp, LPARAM lp);
    void zoom_to(double factor, POINT pivot);
    void fit_view(bool sceneChanged = false);
    bool fit_geometry();
    void toggle_fullscreen();
    void size_fullscreen();
    void invalidate_canvas(const RECT* rect = nullptr);
    void invalidate_bounds(design::Bounds b, double margin, bool sceneChanged);
    void invalidate_shape(const Shape& shape, bool sceneChanged = true);
    int hit_at(Point point, int ignored = -1, bool insideOnly = false, bool includeLocked = false);
    int hit_handle(const Shape& shape, Point point) const;
    bool group_selected() const;
    int group_handle(Point p, bool center) const;
    void set_hover(int index);
    void hover_at(LPARAM lp);
    void begin_drag(LPARAM lp, bool pan, WPARAM keys = 0);
    void move_drag(LPARAM lp, WPARAM keys);
    bool resizing() const {
        return drag == Drag::handle || drag == Drag::edge || drag == Drag::symmetricEdge || drag == Drag::centerScale;
    }
    void end_drag(bool cancel);
};

bool Window::create(int show, std::span<const fs::path> initial) {
    const HICON icon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_DESIGN));
    const HCURSOR arrow = LoadCursorW(nullptr, IDC_ARROW);
    WNDCLASSEXW frame{sizeof(frame)};
    frame.lpfnWndProc = window_proc;
    frame.hInstance = instance;
    frame.hIcon = icon;
    frame.hCursor = arrow;
    frame.lpszClassName = windowClass;
    auto drawing = frame;
    drawing.lpfnWndProc = canvas_proc;
    drawing.hIcon = nullptr;
    drawing.lpszClassName = canvasClass;
    drawing.style = CS_DBLCLKS;
    if (!RegisterClassExW(&frame) || !RegisterClassExW(&drawing)) return false;
    settingsFolder = design::settings_folder();
    shortcuts.load(settingsFolder.empty() ? fs::path{} : settingsFolder / L"settings.ini", defaultShortcuts);
    if (!settingsFolder.empty()) {
        toolbarPath = (settingsFolder / L"toolbar.bin").native();
        const auto settingsPath = settingsFolder / L"settings.ini";
        if (GetPrivateProfileIntW(L"Window", L"Dark", 0, settingsPath.c_str()))
            theme = ui::Theme::dark;
        guideVisibility.horizontal = GetPrivateProfileIntW(L"View", L"HorizontalGuides", 1, settingsPath.c_str()) != 0;
        guideVisibility.vertical = GetPrivateProfileIntW(L"View", L"VerticalGuides", 1, settingsPath.c_str()) != 0;
        inspectorWanted = GetPrivateProfileIntW(L"View",L"Inspector",1,settingsPath.c_str())!=0;
        showLockIndicators = GetPrivateProfileIntW(L"View", L"LockIndicators", 1, settingsPath.c_str()) != 0;
        guideVisibility.transparency = std::min(100u, GetPrivateProfileIntW(L"View", L"GuideTransparency", 50,
                                                                            settingsPath.c_str()));
        const auto savedColor = GetPrivateProfileIntW(L"View", L"MultiSelectionColor", 0, settingsPath.c_str());
        if (savedColor < std::size(multiSwatches)) multiSelectionColor = savedColor;
    }
    const auto dpi = GetDpiForSystem();
    hwnd = CreateWindowExW(0, windowClass, appName, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                           CW_USEDEFAULT, CW_USEDEFAULT, ui::scale(1050, dpi), ui::scale(710, dpi),
                           nullptr, nullptr, instance, this);
    if (!hwnd) return false;
    DragAcceptFiles(hwnd, TRUE);
    ui::show_window(hwnd, appName, show);
    for (const auto& path : initial) open_file(path);
    if (activeTab < 0) new_document();
    return true;
}

LRESULT CALLBACK Window::window_proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        self = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->hwnd = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->window_message(msg, wp, lp) : DefWindowProcW(window, msg, wp, lp);
}

LRESULT CALLBACK Window::canvas_proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        self = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->canvas = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->canvas_message(msg, wp, lp) : DefWindowProcW(window, msg, wp, lp);
}

LRESULT CALLBACK Window::floating_proc(HWND window, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref) {
    auto& self = *reinterpret_cast<Window*>(ref);
    if (window == self.floatingBody && msg != WM_NCDESTROY)
        return self.floating_body_message(msg, wp, lp);
    switch (msg) {
    case WM_COMMAND:
        if (HIWORD(wp) == BN_CLICKED) {
            const auto action = static_cast<Command>(LOWORD(wp));
            if (uses_floating_options(action) || action == rotateMenu)
                self.toggle_floating_option(action);
            else self.command(action, reinterpret_cast<HWND>(lp));
        }
        return 0;
    case WM_DRAWITEM:
        if (ui::draw_button(self.appearance, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp))) return TRUE;
        break;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window, &paint);
        RECT area{};
        GetClientRect(window, &area);
        ui::paint_floating_toolbar(dc, area, self.appearance, L"선택 개체", self.floatingActionsWidth);
        EndPaint(window, &paint);
        return 0;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(window, floating_proc, id);
        if (window == self.floatingBody) self.floatingBody = nullptr;
        else self.floatingPane = nullptr;
        break;
    }
    return DefSubclassProc(window, msg, wp, lp);
}

HWND Window::button(Command action) const {
    const auto tool = std::ranges::find(tools, action, &Tool::command);
    return buttons[tool - std::begin(tools)];
}

int Window::width(Command action) const {
    const auto& tool = *std::ranges::find(tools, action, &Tool::command);
    if (tool.icon == Icon::none) return 58;
    return ui::metrics::toolbarButton + (tool.menu ? ui::space::sm : 0);
}

#include "inspector.inl"

void Window::controls() {
    for (std::size_t i = 0; i < std::size(tools); ++i) {
        const auto& tool = tools[i];
        const DWORD style = WS_VISIBLE | WS_CHILD | WS_TABSTOP |
            ((tool.command == toggleLockIndicators || tool.command == toggleInspector || tool.command==toggleConsole) ? BS_CHECKBOX : BS_PUSHBUTTON);
        buttons[i] = CreateWindowExW(0, L"BUTTON", tool.label, style,
                                     0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(tool.command)),
                                     instance, nullptr);
        const auto hint=shortcut_label(tool.label,tool.command);
        ui::add_tooltip(buttons[i],tool.command==zoomResetButton?L"배율을 100%로 재설정":hint.c_str());
    }
    canvas = CreateWindowExW(WS_EX_CONTROLPARENT, canvasClass, L"도형 캔버스",
                             WS_VISIBLE | WS_CHILD | WS_TABSTOP | WS_CLIPCHILDREN,
                             0, 0, 0, 0, hwnd, nullptr, instance, this);
    floatingPane = CreateWindowExW(WS_EX_CONTROLPARENT, L"STATIC", L"선택 개체 메뉴",
        WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, canvas, nullptr, instance, nullptr);
    if (floatingPane && !SetWindowSubclass(floatingPane, floating_proc, 1, reinterpret_cast<DWORD_PTR>(this))) {
        DestroyWindow(floatingPane);
        floatingPane = nullptr;
    }
    if (floatingPane) {
        for (std::size_t i = 0; i < std::size(floatingTools); ++i) {
            const auto& tool = floatingTools[i];
            floatingButtons[i] = CreateWindowExW(0, L"BUTTON", tool.label, WS_VISIBLE | WS_CHILD | WS_TABSTOP,
                0, 0, 0, 0, floatingPane, reinterpret_cast<HMENU>(static_cast<INT_PTR>(tool.command)), instance, nullptr);
            ui::add_tooltip(floatingButtons[i], tool.label);
        }
    }
    status = CreateWindowExW(0, L"STATIC", L"", WS_VISIBLE | WS_CHILD | SS_CENTERIMAGE | SS_NOPREFIX,
                             0, 0, 0, 0, hwnd, nullptr, instance, nullptr);
    toolbar.attach_file(hwnd, appearance, toolbarPath.empty() ? nullptr : toolbarPath.c_str());
    apply_theme(GetDpiForWindow(hwnd));
    update();
}

void Window::apply_theme(UINT dpi) {
    (void)appearance.update_resources(dpi, theme);
    appearance.apply_window_theme(hwnd);
    tabs.appearance();
    if (status) setup_inspector();
    for (std::size_t i = 0; i < std::size(tools); ++i) {
        const auto& tool = tools[i];
        const auto form = tool.command == editArtboardColor ? ui::ToolLabel::colorIcon :
            tool.menu ? ui::ToolLabel::iconMenu :
            tool.icon == Icon::none ? ui::ToolLabel::besideIcon : ui::ToolLabel::iconOnly;
        (void)ui::style_tool_button(buttons[i], appearance, tool.icon, form);
    }
    const int side = appearance.px(ui::metrics::compactToolbarControl);
    const int gap = appearance.px(ui::metrics::floatingToolbarGap);
    const int top = (appearance.px(ui::metrics::floatingToolbarHeader) - side) / 2;
    const int pad = appearance.px(ui::space::xs);
    floatingActionsWidth = pad;
    for (std::size_t i = 0; i < std::size(floatingTools); ++i)
        floatingActionsWidth += side + gap + (floatingTools[i].menu ? pad : 0);
    int left = appearance.px(floatingLeft) + gap;
    for (std::size_t i = 0; i < std::size(floatingTools); ++i) {
        if (!floatingButtons[i]) continue;
        const auto& tool = floatingTools[i];
        const int width = side + (tool.menu ? pad : 0);
        (void)ui::style_tool_button(floatingButtons[i], appearance, tool.icon,
            tool.menu ? ui::ToolLabel::iconMenu : ui::ToolLabel::iconOnly, true);
        ui::place(floatingButtons[i], {left, top, left + width, top + side});
        left += width + gap;
    }
    appearance.set_font(status);
    if (consoleEdit) {
        appearance.set_font(consoleEdit);
        ui::style_toolbar_edit(consoleEdit, appearance, L"콘솔 명령");
    }
    if (floatingBody) {
        for (HWND child = GetWindow(floatingBody, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
            appearance.set_font(child);
        if (floatingPicker) floatingPicker->refresh_style();
        SetScrollPos(floatingBody, SB_VERT, 0, FALSE);
    }
    appearance.release_previous_fonts();
    layout();
    InvalidateRect(hwnd, nullptr, FALSE);
    invalidate_canvas();
}

void Window::layout() {
    if (!status) return;
    RECT r{};
    GetClientRect(hwnd, &r);
    if (windowedPlacement) {
        if (consoleEdit) ShowWindow(consoleEdit, SW_HIDE);
        ui::place(canvas, r);
        return;
    }
    const auto px = [this](int dip) { return appearance.px(dip); };
    const int top = px(ui::space::xs), margin = px(ui::space::sm);
    const int row = px(ui::metrics::toolbarRow), side = px(ui::metrics::toolbarButton);
    ui::place(button(open), {margin, top, margin + side, top + side});
    ui::place(button(save), {margin + side, top, margin + 2 * side, top + side});
    ui::place(button(saveAs), {margin + 2 * side, top, margin + 3 * side, top + side});
    ui::place(button(newDoc), {margin + 3 * side, top, margin + 4 * side, top + side});
    ui::place(button(showHelp), {r.right - margin - side, top, r.right - margin, top + side});
    ui::place(button(settings), {r.right - margin - 2 * side, top, r.right - margin - side, top + side});
    ui::place(button(showHistory), {r.right - margin - 3 * side, top, r.right - margin - 2 * side, top + side});
    const auto item = [this](Command id) { return ui::ToolbarLayout::Button{button(id), width(id)}; };
    toolbar.place({margin + 4 * side + top, top, r.right - margin - 3 * side - top, top + side},
                  {{item(insertLine), item(insertTriangle), item(insertSquare), item(insertCircle), item(insertConnector), item(insertVectorText)},
                   {item(findCommand),item(designTools),item(transform), item(rotateMenu), item(roundCorners), item(mergeSelection)},
                   {item(selectFill), item(selectStroke), item(strokeWidth), item(imageFillMenu), item(neonEffect)},
                   {item(editArtboard), item(editArtboardColor), item(setGuides), item(toggleLockIndicators)},
                   {item(fullscreenView), item(handoffMenu), item(copyJson), item(editIntent)},
                   {item(objects), item(editObject), item(arrangeMenu), item(componentMenu)},
                   {item(insertIcon), item(layerList)}, {item(groupObjects), item(ungroupComponent)}},
                  margin, r.right - margin);
    toolbarHeight = static_cast<int>(toolbar.rows()) * row;
    const LONG canvasTop = toolbarHeight + tabs.height();
    ui::place(tabs.window(), {0, toolbarHeight, r.right, canvasTop});
    const LONG statusBottom = consoleOpen ? std::max<LONG>(canvasTop, r.bottom - row) : r.bottom;
    const LONG statusTop = std::max<LONG>(canvasTop, statusBottom - row);
    const LONG statusRight = r.right - margin - 3 * side - px(width(zoomResetButton));
    const bool room=r.right>=px(980) && statusTop-canvasTop>=px(476);
    inspectorVisible=room && inspectorWanted && inspector;
    const LONG right=r.right-(inspectorVisible?px(288):0);
    if (inspector) {
        if (inspectorVisible) ui::place(inspector,{right,canvasTop,r.right,statusTop});
        else if (IsChild(inspector,GetFocus())) SetFocus(canvas);
        ShowWindow(inspector,inspectorVisible?SW_SHOWNA:SW_HIDE);
    }
    ui::set_tool_button_active(button(toggleInspector),inspectorVisible);
    ui::set_tool_button_enabled(button(toggleInspector),room);
    ui::set_tool_button_active(button(toggleConsole),consoleOpen);
    ui::place(button(toggleConsole),{statusRight-2*side,statusTop+(row-side)/2,statusRight-side,statusTop+(row-side)/2+side});
    ui::place(button(toggleInspector),{statusRight-side,statusTop+(row-side)/2,statusRight,statusTop+(row-side)/2+side});
    ui::place(canvas, {0, canvasTop, right, statusTop});
    if (boardFitted && drag==Drag::none && fit_geometry()) update_zoom_controls();
    sync_inspector();
    if (consoleEdit) {
        const LONG fieldTop = statusBottom + std::max<LONG>(0, (r.bottom - statusBottom - side) / 2);
        ui::place(consoleEdit, {margin, fieldTop, r.right - margin, std::min<LONG>(r.bottom, fieldTop + side)});
        ShowWindow(consoleEdit, consoleOpen && r.bottom > statusBottom ? SW_SHOWNA : SW_HIDE);
    }
    ui::place(status, {margin, statusTop + 1, statusRight - margin - 2*side, statusBottom - 1});
    const LONG controlsTop = statusTop + (row - side) / 2;
    const auto zoomRect = [&](LONG left, int width) { return RECT{left, controlsTop, left + width, controlsTop + side}; };
    ui::place(button(fitView), zoomRect(statusRight, side));
    ui::place(button(zoomOutButton), zoomRect(statusRight + side, side));
    ui::place(button(zoomResetButton), zoomRect(statusRight + 2 * side, px(width(zoomResetButton))));
    ui::place(button(zoomInButton), zoomRect(r.right - margin - side, side));
    layout_floating();
    InvalidateRect(hwnd, nullptr, FALSE);
    invalidate_canvas();
}

void Window::layout_floating() {
    if (!floatingPane) return;
    RECT placement{};
    if (selected >= 0 && drag == Drag::none && !floatingDismissed && (!inspectorVisible || floatingOption)) {
        RECT viewport{};
        GetClientRect(canvas, &viewport);
        const auto b = design::selection_bounds(doc, selection_indices());
        const auto scale = view_scale();
        RECT object{
            static_cast<LONG>(std::floor((b.left + offset.x) * scale)),
            static_cast<LONG>(std::floor((b.top + offset.y) * scale)),
            static_cast<LONG>(std::ceil((b.right + offset.x) * scale)),
            static_cast<LONG>(std::ceil((b.bottom + offset.y) * scale))
        };
        InflateRect(&object, appearance.px(ui::space::xs), appearance.px(ui::space::xs));
        RECT visible{};
        const bool onScreen = IntersectRect(&visible, &viewport, &object);
        if (onScreen || floatingOption) {
            const auto header = appearance.px(ui::metrics::floatingToolbarHeader + 1);
            const auto margin = appearance.px(ui::space::xs);
            const auto gap = appearance.px(ui::space::md);
            SIZE size{appearance.px(floatingLeft) + floatingActionsWidth,
                std::min(viewport.bottom - 2L * margin,
                         static_cast<LONG>(header + appearance.px(floating_body_height())))};
            POINT anchor{viewport.left, viewport.top};
            if (onScreen) {
                const auto below = viewport.bottom - margin - visible.bottom - gap;
                const auto above = visible.top - gap - viewport.top - margin;
                const bool placeAbove = below < size.cy && above > below;
                const auto available = placeAbove ? above : below;
                if (available >= header + appearance.px(64)) size.cy = std::min(size.cy, available);
                anchor = {visible.left, placeAbove ? visible.top - gap - size.cy : visible.bottom + gap};
            }
            if (size.cy >= header)
                placement = ui::floating_toolbar_bounds(viewport, anchor, size, appearance, false);
        }
    }
    if (EqualRect(&floatingBounds, &placement)) {
        if (!IsRectEmpty(&placement)) layout_floating_body();
        return;
    }
    const bool hidden = IsRectEmpty(&floatingBounds);
    floatingBounds = placement;
    if (IsRectEmpty(&placement)) {
        if (IsChild(floatingPane, GetFocus())) SetFocus(canvas);
        ShowWindow(floatingPane, SW_HIDE);
    } else {
        ui::place(floatingPane, placement);
        layout_floating_body();
        if (hidden) ShowWindow(floatingPane, SW_SHOWNA);
    }
}

constexpr int floatingNeonPickerTop = 30;
constexpr int floatingFooterHeight = 32;
constexpr auto floatingHexError = L"색상은 #RRGGBB 또는 #AARRGGBB로 입력하세요.";

int Window::floating_body_height() const {
    if (!floatingOption) return 0;
    if (*floatingOption == selectFill || *floatingOption == selectStroke)
        return ui::ColorPicker::compactHeight + 16 + floatingFooterHeight;
    if (*floatingOption == neonEffect)
        return floatingNeonPickerTop + ui::ColorPicker::compactHeight + 16 + floatingFooterHeight;
    if (*floatingOption == editObject) {
        if (doc.shapes[selected].connector) return 136;
        return design::has_fill(doc.shapes[selected].kind) ? 250 : 164;
    }
    return *floatingOption == rotateMenu ? 104 : 82;
}

void Window::close_floating_option(bool commit) {
    if (!floatingOption) return;
    if (floating_focus()) SetFocus(canvas);
    if (floatingChanged) {
        if (commit) remember(std::move(floatingBefore), selected, additional);
        else for (auto& [index, shape] : floatingBefore.insert) doc.shapes[index] = std::move(shape);
    }
    floatingBefore = {};
    floatingChanged = false;
    floatingInvalidField = 0;
    const auto tool = std::ranges::find(floatingTools, *floatingOption, &Tool::command);
    ui::set_tool_button_active(floatingButtons[tool - std::begin(floatingTools)], false);
    floatingPicker.reset();
    floatingImage.reset();
    if (floatingBody) DestroyWindow(floatingBody);
    floatingBody = nullptr;
    floatingOption.reset();
    rotationPivot.reset();
    invalidate_canvas();
}

void Window::suspend_floating_option() {
    if (!floatingOption) return;
    suspendedFloatingOption = floatingOption;
    close_floating_option();
}

void Window::resume_floating_option() {
    if (suspendedFloatingOption && floating_option_available(*suspendedFloatingOption))
        toggle_floating_option(*suspendedFloatingOption);
}

bool Window::floating_option_available(Command action) const {
    if (selected < 0 || selected_locked()) return false;
    if (action == editObject) return additional.empty();
    if (action != selectFill && action != roundCorners && action != neonEffect && action != imageFillMenu) return true;
    const auto supports = action == roundCorners ? design::has_rounding :
        action == neonEffect ? design::supports_neon : design::has_fill;
    return supports(doc.shapes[selected].kind) || std::ranges::any_of(additional, [&](int i) {
        return supports(doc.shapes[i].kind);
    });
}

void Window::toggle_floating_option(Command action) {
    if (!floating_option_available(action)) return;
    suspendedFloatingOption.reset();
    const bool same = floatingOption == action;
    close_floating_option();
    if (same) {
        layout_floating();
        return;
    }
    floatingBody = CreateWindowExW(WS_EX_CONTROLPARENT, L"STATIC", L"선택 개체 옵션",
        WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_VSCROLL, 0, 0, 0, 0,
        floatingPane, nullptr, instance, nullptr);
    if (!floatingBody) { layout_floating(); return; }
    (void)ui::style_scrollbars(appearance,floatingBody);
    floatingOption = action;
    if (!SetWindowSubclass(floatingBody, floating_proc, 1, reinterpret_cast<DWORD_PTR>(this))) {
        close_floating_option();
        layout_floating();
        return;
    }
    const auto make = [&](const wchar_t* klass, const wchar_t* label, DWORD style, int id) {
        const auto control = CreateWindowExW(0, klass, label, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0,
            floatingBody, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
        appearance.set_font(control);
        if (!_wcsicmp(klass,L"EDIT") && (style & ES_MULTILINE))
            (void)ui::style_scrollbars(appearance,control);
        return control;
    };
    const auto button = [&](int id, const wchar_t* label, Icon icon = Icon::none) {
        const auto control = make(L"BUTTON", label, WS_TABSTOP | BS_NOTIFY, id);
        (void)ui::style_tool_button(control, appearance, icon, ui::ToolLabel::besideIcon, true);
    };
    const auto edit = [&](int id, const wchar_t* label, DWORD extra = 0) {
        const auto field = make(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL | extra, id);
        ui::style_toolbar_edit(field, appearance, label);
        ui::add_tooltip(field, label);
        return field;
    };
    if (action == rotateMenu) {
        const auto b = design::selection_bounds(doc, selection_indices());
        rotationPivot = Point{(b.left + b.right) / 2, (b.top + b.bottom) / 2};
        button(rotateFineLeft, L"왼쪽 15°", Icon::rotateLeft);
        button(rotateFineRight, L"오른쪽 15°", Icon::rotateRight);
        button(rotateHalf, L"180°");
        button(rotateLeft, L"왼쪽 90°", Icon::rotateLeft);
        button(rotateRight, L"오른쪽 90°", Icon::rotateRight);
        button(flipHorizontal, L"좌우 반전", Icon::flipHorizontal);
        button(flipVertical, L"상하 반전", Icon::flipVertical);
    } else {
        const auto& shape = doc.shapes[selected];
        if (action == selectFill || action == selectStroke || action == neonEffect) {
            if (action == neonEffect) {
                const auto indices = selection_indices();
                const auto& target = primary_neon_shape(indices);
                const auto effect = target.neon.value_or(design::NeonEffect{});
                floatingNeonAuto = !effect.color;
                const auto enable = make(L"BUTTON", L"네온", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_NEON_ENABLE);
                (void)ui::style_tool_button(enable, appearance, Icon::none, ui::ToolLabel::toggle, true);
                SendMessageW(enable, BM_SETCHECK, target.neon ? BST_CHECKED : BST_UNCHECKED, 0);
                const auto radius = edit(IDC_NEON_RADIUS, L"반경 (DIP)", ES_NUMBER);
                const auto strength = edit(IDC_NEON_INTENSITY, L"강도 (%)", ES_NUMBER);
                SendMessageW(radius, EM_SETLIMITTEXT, 3, 0);
                SendMessageW(strength, EM_SETLIMITTEXT, 3, 0);
                SetDlgItemInt(floatingBody, IDC_NEON_RADIUS, effect.radius, FALSE);
                SetDlgItemInt(floatingBody, IDC_NEON_INTENSITY, effect.intensity, FALSE);
            }
            floatingPicker = std::make_unique<ui::ColorPicker>();
            if (!floatingPicker->create(floatingBody, floatingBody, appearance, IDC_PICKER)) {
                close_floating_option();
                layout_floating();
                return;
            }
            floatingPicker->set_compact(true);
            floatingPicker->add_quick_colors();
            const auto color = selection_color(selection_indices(), action != selectStroke);
            if (action == neonEffect) {
                const auto indices = selection_indices();
                floatingPicker->set_color(selection_neon_color(indices));
                button(IDC_DEFAULT_COLOR, L"자동 색상");
                ui::set_tool_button_active(GetDlgItem(floatingBody, IDC_DEFAULT_COLOR), floatingNeonAuto);
            } else {
                floatingPicker->set_color(color);
                button(IDC_DEFAULT_COLOR, L"기본값");
            }
            floatingPicker->set_live_input(true);
        } else if (action == editObject) {
            const auto name = edit(IDC_ANNOTATION, L"이름");
            SendMessageW(name, EM_SETLIMITTEXT, design::maxLabelLength, 0);
            SetWindowTextW(name, shape.label.c_str());
            floatingIcon = shape.icon;
            floatingImage = shape.image;
            if (shape.connector) {
                editedHeads = shape.connector->heads;
                for (int end = 0; end < 2; ++end) {
                    const auto control = make(L"BUTTON", L"", WS_TABSTOP | BS_NOTIFY, end ? IDC_ARROW_END : IDC_ARROW_START);
                    (void)ui::style_tool_button(control, appearance, Icon::none, ui::ToolLabel::menu, true);
                    update_arrowhead_button(end);
                }
                const auto bends = edit(IDC_ARROW_BENDS, L"꺾임 횟수 (자동 또는 0~32)");
                SendMessageW(bends, EM_SETLIMITTEXT, 4, 0);
                const auto value = shape.connector->bends < 0 ? std::wstring(L"자동") : std::to_wstring(shape.connector->bends);
                SetWindowTextW(bends, value.c_str());
            } else {
                if (shape.kind == Kind::icon) button(IDC_ICON_CHANGE, L"아이콘 바꾸기", Icon::star);
                else if (design::has_fill(shape.kind)) {
                    make(L"STATIC", L"표시 문구", SS_CENTERIMAGE, IDC_OBJECT_TEXT_LABEL);
                    const auto alignment = make(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                        IDC_TEXT_PLACEMENT);
                    ui::add_tooltip(alignment, L"문구 정렬");
                    const auto wrap = make(L"BUTTON", L"자동 줄바꿈", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_WRAP_TEXT);
                    (void)ui::style_tool_button(wrap, appearance, Icon::none, ui::ToolLabel::toggle, true);
                    make(L"EDIT", L"", WS_TABSTOP | WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL |
                        ES_WANTRETURN, IDC_OBJECT_TEXT);
                    populate_text_options(floatingBody, shape);
                }
                const auto b = design::frame_bounds(shape);
                constexpr const wchar_t* labels[]{L"X (DIP)", L"Y (DIP)", L"너비 (DIP)", L"높이 (DIP)"};
                const double values[]{b.left, b.top, b.right - b.left, b.bottom - b.top};
                for (std::size_t i = 0; i < std::size(geometryFields); ++i) {
                    const auto field = edit(geometryFields[i], labels[i]);
                    set_control_number(floatingBody, geometryFields[i], values[i]);
                    EnableWindow(field, i < 2 || values[i] != 0);
                }
                if (design::has_fill(shape.kind)) {
                    button(IDC_SHAPE_IMAGE, floatingImage ? L"이미지 바꾸기" : L"이미지 넣기", Icon::imageInsert);
                    button(IDC_CLEAR_IMAGE, L"이미지 제거", Icon::remove);
                    EnableWindow(GetDlgItem(floatingBody, IDC_CLEAR_IMAGE), bool(floatingImage));
                }
            }
        } else {
            const bool radius = action == roundCorners;
            const auto field = edit(radius ? IDC_RADIUS : IDC_STROKE_WIDTH,
                radius ? L"둥글기 (0~10000 DIP)" : L"외곽선 굵기 (1 = 0.25pt)", radius ? ES_NUMBER : ES_AUTOHSCROLL);
            SendMessageW(field, EM_SETLIMITTEXT, radius ? 5 : 32, 0);
            auto indices = selection_indices();
            if (radius) std::erase_if(indices, [&](int i) { return !design::has_rounding(doc.shapes[i].kind); });
            if (!indices.empty()) {
                const auto value = [&](int i) { return radius ? doc.shapes[i].radius : doc.shapes[i].strokeWidth.value_or(2); };
                if (std::ranges::all_of(indices, [&](int i) { return value(i) == value(indices.front()); }))
                    SetWindowTextW(field, stroke_text(value(indices.front())).c_str());
            }
            if (!radius) {
                const auto combo = make(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, IDC_STROKE_STYLE);
                populate_stroke_styles(combo, common_stroke_style(doc, indices));
                button(IDC_CLEAR, L"기본값");
            }
        }
        make(L"STATIC", L"", SS_CENTERIMAGE | SS_NOPREFIX, IDC_ERROR);
        button(IDOK, L"완료");
        button(IDCANCEL, L"취소");
        floatingBefore.erase = selection_indices();
        floatingBefore.insert.reserve(floatingBefore.erase.size());
        for (const int i : floatingBefore.erase) floatingBefore.insert.emplace_back(i, doc.shapes[i]);
    }
    const auto tool = std::ranges::find(floatingTools, action, &Tool::command);
    ui::set_tool_button_active(floatingButtons[tool - std::begin(floatingTools)], true);
    layout_floating();
    if (action == rotateMenu)
        update(L"가운데 회전 아이콘을 좌우로 끌면 15°씩 회전합니다. Alt를 누르면 1°씩 조절합니다.");
}

void Window::layout_floating_body() {
    if (!floatingBody) return;
    RECT area{};
    GetClientRect(floatingPane, &area);
    const auto px = [this](int dip) { return appearance.px(dip); };
    const auto header = px(ui::metrics::floatingToolbarHeader);
    ui::place(floatingBody, {px(1), header, area.right - px(1), area.bottom - px(1)});
    GetClientRect(floatingBody, &area);
    SCROLLINFO scroll{sizeof(scroll), SIF_RANGE | SIF_PAGE, 0, px(floating_body_height()) - 1,
                      static_cast<UINT>(area.bottom)};
    const auto scrollY = SetScrollInfo(floatingBody, SB_VERT, &scroll, TRUE);
    GetClientRect(floatingBody, &area);
    const int left = px(8), right = ui::scroll_content_right(appearance,floatingBody,area.right) - left, gap = px(5);
    const auto place = [&](int id, int x, int width, int top, int height = 24) {
        if (const auto control = GetDlgItem(floatingBody, id))
            ui::place(control, {x, px(top) - scrollY, x + width, px(top + height) - scrollY});
    };
    if (*floatingOption == rotateMenu) {
        const int cell = (right - left - 2 * gap) / 3;
        place(rotateFineLeft, left, cell, 8, 26);
        place(rotateFineRight, left + cell + gap, cell, 8, 26);
        place(rotateHalf, left + 2 * (cell + gap), right - left - 2 * (cell + gap), 8, 26);
        const int column = (right - left - gap) / 2;
        place(rotateLeft, left, column, 39, 26);
        place(rotateRight, left + column + gap, right - left - column - gap, 39, 26);
        place(flipHorizontal, left, column, 70, 26);
        place(flipVertical, left + column + gap, right - left - column - gap, 70, 26);
        return;
    }
    const auto footer = floating_body_height() - floatingFooterHeight;
    if (floatingPicker) {
        const bool neon = *floatingOption == neonEffect;
        const int pickerTop = neon ? floatingNeonPickerTop : 0;
        if (neon) {
            const int enableWidth = px(76), radiusLeft = left + enableWidth + gap;
            const int radiusWidth = (right - radiusLeft - gap) / 2;
            const int intensityLeft = radiusLeft + radiusWidth + gap;
            place(IDC_NEON_ENABLE, left, enableWidth, 4);
            place(IDC_NEON_RADIUS, radiusLeft, radiusWidth, 4);
            place(IDC_NEON_INTENSITY, intensityLeft, right - intensityLeft, 4);
        }
        floatingPicker->place({0, px(pickerTop) - scrollY, area.right,
            px(pickerTop + ui::ColorPicker::compactHeight) - scrollY});
        place(IDC_DEFAULT_COLOR, left, px(neon ? 85 : 62), footer);
    } else if (*floatingOption == editObject) {
        const auto mid = left + (right - left - gap) / 2;
        place(IDC_ANNOTATION, left, right - left, 8);
        place(IDC_ARROW_START, left, mid - left, 36);
        place(IDC_ARROW_END, mid + gap, right - mid - gap, 36);
        place(IDC_ARROW_BENDS, left, right - left, 64);
        const bool hasText = design::has_fill(doc.shapes[selected].kind);
        const int geometryTop = hasText ? 122 : 64;
        const int wrapLeft = right - px(108), alignmentLeft = wrapLeft - gap - px(100);
        place(IDC_OBJECT_TEXT_LABEL, left, alignmentLeft - left - gap, 36);
        place(IDC_TEXT_PLACEMENT, alignmentLeft, px(100), 36, 106);
        place(IDC_WRAP_TEXT, wrapLeft, px(108), 36);
        place(IDC_OBJECT_TEXT, left, right - left, 64, 52);
        place(IDC_ICON_CHANGE, left, px(124), 36);
        place(IDC_OBJECT_X, left, mid - left, geometryTop);
        place(IDC_OBJECT_Y, mid + gap, right - mid - gap, geometryTop);
        place(IDC_OBJECT_WIDTH, left, mid - left, geometryTop + 28);
        place(IDC_OBJECT_HEIGHT, mid + gap, right - mid - gap, geometryTop + 28);
        place(IDC_SHAPE_IMAGE, left, mid - left, geometryTop + 56);
        place(IDC_CLEAR_IMAGE, mid + gap, right - mid - gap, geometryTop + 56);
    } else {
        place(IDC_RADIUS, left, right - left, 8);
        place(IDC_STROKE_WIDTH, left, right - left - px(112) - gap, 8);
        place(IDC_STROKE_STYLE, right - px(112), px(112), 8, 192);
        place(IDC_CLEAR, left, px(62), 50);
    }
    place(IDC_ERROR, left, right - left, footer - 16, 16);
    place(IDOK, right - px(112) - gap, px(56), footer);
    place(IDCANCEL, right - px(56), px(56), footer);
}

void Window::scroll_floating_body(int position) {
    SCROLLINFO info{sizeof(info), SIF_POS};
    info.nPos = position;
    SetScrollInfo(floatingBody, SB_VERT, &info, TRUE);
    layout_floating_body();
}

LRESULT Window::floating_body_message(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_COMMAND:
        if (HIWORD(wp) == BN_CLICKED) apply_floating_option(LOWORD(wp));
        if (HIWORD(wp) == EN_CHANGE) preview_floating_option(IDOK);
        if ((LOWORD(wp) == IDC_TEXT_PLACEMENT || LOWORD(wp) == IDC_STROKE_STYLE) &&
            (HIWORD(wp) == CBN_SELCHANGE || HIWORD(wp) == CBN_CLOSEUP))
            preview_floating_option(IDOK);
        return 0;
    case ui::color_picker_changed:
        if (wp == IDC_PICKER && !updatingNeonPicker && !floatingBefore.insert.empty()) {
            if (floatingOption == neonEffect) {
                floatingNeonAuto = false;
                CheckDlgButton(floatingBody, IDC_NEON_ENABLE, BST_CHECKED);
                ui::set_tool_button_active(GetDlgItem(floatingBody, IDC_DEFAULT_COLOR), false);
            }
            preview_floating_option(IDOK);
        }
        return 0;
    case WM_DRAWITEM:
        if (ui::draw_button(appearance, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp))) return TRUE;
        break;
    case WM_CTLCOLOREDIT:
        return reinterpret_cast<LRESULT>(ui::toolbar_edit_colors(appearance, reinterpret_cast<HDC>(wp),
                                                                reinterpret_cast<HWND>(lp)));
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLORSTATIC:
        SetTextColor(reinterpret_cast<HDC>(wp), appearance.colors().text);
        SetBkColor(reinterpret_cast<HDC>(wp), appearance.colors().surface);
        return reinterpret_cast<LRESULT>(appearance.surface_brush());
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(floatingBody, &paint);
        RECT area{};
        GetClientRect(floatingBody, &area);
        FillRect(dc, &area, appearance.surface_brush());
        EndPaint(floatingBody, &paint);
        return 0;
    }
    case WM_MOUSEWHEEL:
        scroll_floating_body(GetScrollPos(floatingBody, SB_VERT) -
                            GET_WHEEL_DELTA_WPARAM(wp) * appearance.px(42) / WHEEL_DELTA);
        return 0;
    case WM_VSCROLL: {
        SCROLLINFO info{sizeof(info), SIF_ALL};
        if (!GetScrollInfo(floatingBody, SB_VERT, &info)) return 0;
        switch (LOWORD(wp)) {
        case SB_LINEUP: info.nPos -= appearance.px(24); break;
        case SB_LINEDOWN: info.nPos += appearance.px(24); break;
        case SB_PAGEUP: info.nPos -= static_cast<int>(info.nPage); break;
        case SB_PAGEDOWN: info.nPos += static_cast<int>(info.nPage); break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: info.nPos = ui::scroll_track_position(floatingBody,SB_VERT,info); break;
        case SB_TOP: info.nPos = info.nMin; break;
        case SB_BOTTOM: info.nPos = info.nMax; break;
        default: return 0;
        }
        scroll_floating_body(info.nPos);
        return 0;
    }
    }
    return DefSubclassProc(floatingBody, msg, wp, lp);
}

bool Window::floating_focus() const {
    return floatingBody && IsChild(floatingBody, GetFocus());
}

void Window::scroll_to_floating_focus() {
    if (!floating_focus()) return;
    RECT target{}, area{};
    GetClientRect(floatingBody, &area);
    GetWindowRect(GetFocus(), &target);
    MapWindowPoints(nullptr, floatingBody, reinterpret_cast<POINT*>(&target), 2);
    const int scrollY = GetScrollPos(floatingBody, SB_VERT);
    if (target.top < 0) scroll_floating_body(scrollY + target.top);
    else if (target.bottom > area.bottom) scroll_floating_body(scrollY + target.bottom - area.bottom);
}

void Window::focus_floating_option() {
    if (!floatingBody || !IsWindowVisible(floatingBody)) return;
    const auto field = floatingPicker && floatingOption != neonEffect ? floatingPicker->window()
        : GetNextDlgTabItem(floatingBody, nullptr, FALSE);
    if (!field) return;
    SetFocus(field);
    wchar_t type[16]{};
    GetClassNameW(field, type, ARRAYSIZE(type));
    if (lstrcmpiW(type, L"Edit") == 0) SendMessageW(field, EM_SETSEL, 0, -1);
    scroll_to_floating_focus();
}

bool Window::floating_key(const MSG& msg) {
    if (msg.message != WM_KEYDOWN || drag != Drag::none) return false;
    const auto focus = GetFocus();
    const bool onFloating = floatingPane && IsChild(floatingPane, focus);
    const bool onHeader = onFloating && !floating_focus();
    const bool plain = GetKeyState(VK_CONTROL) >= 0 && GetKeyState(VK_MENU) >= 0;
    if (msg.wParam == VK_F6 && plain) {
        const HWND regions[]{canvas, inspectorVisible ? GetNextDlgTabItem(inspector,nullptr,FALSE) : nullptr,
            floatingPane && IsWindowVisible(floatingPane)
            ? GetNextDlgTabItem(floatingPane, nullptr, FALSE) : nullptr, button(open)};
        const int current = onFloating ? 2 : focus == canvas ? 0 : inspector && IsChild(inspector,focus) ? 1 : 3;
        const int direction = GetKeyState(VK_SHIFT) < 0 ? -1 : 1;
        for (int step = 1; step <= 4; ++step) {
            const auto target = regions[(current + direction * step + 4) % 4];
            if (!target || !IsWindowVisible(target) || !IsWindowEnabled(target)) continue;
            SetFocus(target);
            break;
        }
        return true;
    }
    if (msg.wParam == VK_F2 && plain && GetKeyState(VK_SHIFT) >= 0) {
        if (floating_option_available(editObject)) {
            if (floatingOption != editObject) command(editObject);
            focus_floating_option();
        }
        return true;
    }
    if (focus && msg.wParam == VK_RETURN && plain && (onHeader || std::ranges::find(buttons, focus) != buttons.end())) {
        SendMessageW(focus, BM_CLICK, 0, 0);
        focus_floating_option();
        return true;
    }
    if (msg.wParam == VK_ESCAPE && ((floatingOption && focus == canvas) || onFloating)) {
        if (SendDlgItemMessageW(floatingBody, IDC_TEXT_PLACEMENT, CB_GETDROPPEDSTATE, 0, 0) ||
            SendDlgItemMessageW(floatingBody, IDC_STROKE_STYLE, CB_GETDROPPEDSTATE, 0, 0)) return false;
        if (floatingOption) {
            close_floating_option(false);
            update();
        }
        SetFocus(canvas);
        return true;
    }
    if (!floatingOption) return false;
    if (floating_focus() && msg.wParam == VK_RETURN && GetKeyState(VK_CONTROL) < 0 &&
        GetDlgItem(floatingBody, IDOK) &&
        !SendDlgItemMessageW(floatingBody, IDC_TEXT_PLACEMENT, CB_GETDROPPEDSTATE, 0, 0) &&
        !SendDlgItemMessageW(floatingBody, IDC_STROKE_STYLE, CB_GETDROPPEDSTATE, 0, 0)) {
        apply_floating_option(IDOK);
        return true;
    }
    if (floating_focus() && (msg.wParam == VK_RETURN || msg.wParam == 'A')) {
        wchar_t type[16]{};
        GetClassNameW(GetFocus(), type, ARRAYSIZE(type));
        if (msg.wParam == 'A') {
            if (lstrcmpiW(type, L"Edit") != 0 || GetKeyState(VK_CONTROL) >= 0) return false;
            SendMessageW(GetFocus(), EM_SETSEL, 0, -1);
            return true;
        }
        if (lstrcmpiW(type, L"Edit") == 0) {
            if (GetDlgCtrlID(GetFocus()) == IDC_OBJECT_TEXT && GetKeyState(VK_CONTROL) >= 0) return false;
            apply_floating_option(IDOK);
            return true;
        }
        if (lstrcmpiW(type, L"Button") == 0) {
            SendMessageW(GetFocus(), BM_CLICK, 0, 0);
            return true;
        }
    }
    return false;
}

bool Window::geometry_key(const MSG& msg) {
    // A held Delete must not delete the whole connector after removing one bend.
    if (msg.message == WM_KEYDOWN && msg.wParam == VK_DELETE && msg.hwnd == canvas &&
        (msg.lParam & (1L << 30)) && selected >= 0 && doc.shapes[selected].connector) return true;
    if (msg.message != WM_KEYDOWN && msg.message != WM_KEYUP && msg.message != WM_SYSKEYDOWN &&
        msg.message != WM_SYSKEYUP) return false;
    const bool control = GetKeyState(VK_CONTROL) < 0;
    const bool shift = GetKeyState(VK_SHIFT) < 0;
    if (msg.message != WM_KEYDOWN || msg.wParam < VK_LEFT || msg.wParam > VK_DOWN ||
        floating_focus() || GetKeyState(VK_MENU) < 0 || (control && shift)) {
        heldGeometryEdit.reset();
        return false;
    }
    // Virtual-key order is left, up, right, down.
    constexpr Command moves[]{nudgeLeft, nudgeUp, nudgeRight, nudgeDown};
    constexpr Command fastMoves[]{nudgeLeftFast, nudgeUpFast, nudgeRightFast, nudgeDownFast};
    constexpr Command sizes[]{narrower, taller, wider, shorter};
    const auto index = msg.wParam - VK_LEFT;
    const auto action = shift ? sizes[index] : control ? fastMoves[index] : moves[index];
    const bool repeat = (msg.lParam & (1L << 30)) != 0;
    command(action, nullptr, repeat ? KeyPress::repeat : KeyPress::initial);
    return true;
}

void Window::apply_floating_option(int action) {
    if (!floatingOption || selected < 0) return;
    const auto option = *floatingOption;
    if (action == IDCANCEL) {
        close_floating_option(false);
        update();
        return;
    }
    if (option == rotateMenu) {
        if ((action >= rotateRight && action <= rotateLeft) ||
            (action >= rotateFineLeft && action <= flipVertical))
            orient_selection(static_cast<Command>(action));
        return;
    }
    if (action == IDC_ICON_CHANGE) {
        if (const auto icon = design::pick_icon(instance, hwnd, theme, floatingIcon)) {
            floatingIcon = *icon;
            preview_floating_option(IDOK);
        }
        return;
    }
    if (action == IDC_SHAPE_IMAGE || action == IDC_CLEAR_IMAGE) {
        auto image = action == IDC_SHAPE_IMAGE ? pick_shape_image() : nullptr;
        if (action == IDC_SHAPE_IMAGE && !image) return;
        if (!design::image_fill_fits(doc, floatingBefore.erase, image)) {
            SetDlgItemTextW(floatingBody, IDC_ERROR, L"문서에 더 넣을 이미지 공간이 부족합니다.");
            return;
        }
        floatingImage = std::move(image);
        SetDlgItemTextW(floatingBody, IDC_SHAPE_IMAGE, floatingImage ? L"이미지 바꾸기" : L"이미지 넣기");
        EnableWindow(GetDlgItem(floatingBody, IDC_CLEAR_IMAGE), bool(floatingImage));
        preview_floating_option(IDOK);
        return;
    }
    if (option == neonEffect && (action == IDC_NEON_ENABLE || action == IDC_DEFAULT_COLOR)) {
        if (action == IDC_DEFAULT_COLOR) {
            floatingNeonAuto = true;
            updatingNeonPicker = true;
            const auto& shape = primary_neon_shape(floatingBefore.erase);
            floatingPicker->set_color(canvasResources.neon_color(shape, opaque_argb(appearance.colors().text)));
            updatingNeonPicker = false;
            ui::set_tool_button_active(GetDlgItem(floatingBody, IDC_DEFAULT_COLOR), true);
        }
        preview_floating_option(IDOK);
        return;
    }
    if (action == IDC_ARROW_START || action == IDC_ARROW_END) {
        choose_arrowhead(action == IDC_ARROW_END ? 1 : 0);
        return;
    }
    if (action == IDC_WRAP_TEXT) {
        preview_floating_option(IDOK);
        return;
    }
    if (action == IDOK) {
        if (floatingPicker) {
            if (!floatingPicker->has_valid_hex()) {
                SetDlgItemTextW(floatingBody, IDC_ERROR, floatingHexError);
                SetFocus(floatingPicker->text_field());
                scroll_to_floating_focus();
                return;
            }
            if (control_text(floatingBody, IDC_ERROR) == floatingHexError)
                preview_floating_option(IDOK);
        }
        if (floatingInvalidField) {
            SetFocus(GetDlgItem(floatingBody, floatingInvalidField));
            scroll_to_floating_focus();
            return;
        }
        close_floating_option();
        update();
    } else if (action == IDC_CLEAR || action == IDC_DEFAULT_COLOR) {
        preview_floating_option(action);
        if (action == IDC_CLEAR) SetDlgItemTextW(floatingBody, IDC_STROKE_WIDTH, L"");
    }
}

void Window::preview_floating_option(int action) {
    if (!floatingOption || floatingBefore.insert.empty()) return;
    const auto option = *floatingOption;
    floatingInvalidField = 0;
    const auto invalid = [&](int field, const wchar_t* message) {
        floatingInvalidField = field;
        SetDlgItemTextW(floatingBody, IDC_ERROR, message);
    };
    SetDlgItemTextW(floatingBody, IDC_ERROR, L"");
    if (option == editObject) {
        auto shape = floatingBefore.insert.front().second;
        shape.label = control_text(floatingBody, IDC_ANNOTATION);
        if (design::has_fill(shape.kind)) {
            shape.text = read_display_text(floatingBody, shape.text);
            read_text_options(floatingBody, shape);
        }
        shape.icon = floatingIcon;
        if (shape.image != floatingImage) {
            shape.stretchImage = false;
            shape.fillTransparency = 0;
        }
        shape.image = floatingImage;
        if (!design::valid_annotation(shape.label, design::maxLabelLength)) {
            invalid(IDC_ANNOTATION, L"이름을 확인하세요.");
            return;
        }
        if (!design::valid_annotation(shape.text, design::maxTextLength)) {
            invalid(IDC_OBJECT_TEXT, L"표시 문구를 확인하세요.");
            return;
        }
        if (shape.connector) {
            auto options = *shape.connector;
            options.heads = editedHeads;
            const auto bends = control_text(floatingBody, IDC_ARROW_BENDS);
            if (bends.empty() || bends == L"자동") design::set_connector_bends(options, -1);
            else {
                const auto count = read_integer(floatingBody, IDC_ARROW_BENDS);
                if (!count || *count > design::maxConnectorBends) {
                    invalid(IDC_ARROW_BENDS, L"자동 또는 0~32 사이의 정수를 입력하세요.");
                    return;
                }
                design::set_connector_bends(options, *count);
            }
            shape.connector = std::make_shared<const design::Connector>(std::move(options));
        } else if (const auto error = read_object_geometry(floatingBody, shape)) {
            const auto field = std::ranges::find_if(geometryFields, [&](int id) {
                return !control_number(floatingBody, id);
            });
            invalid(field == std::end(geometryFields) ? IDC_OBJECT_WIDTH : *field, error);
            return;
        }
        doc.shapes[selected] = std::move(shape);
    } else {
        design::StylePatch patch;
        if (option == neonEffect) {
            if (IsDlgButtonChecked(floatingBody, IDC_NEON_ENABLE) != BST_CHECKED) patch.neon.emplace(std::nullopt);
            else {
                const auto radius = read_integer(floatingBody, IDC_NEON_RADIUS);
                const auto intensity = read_integer(floatingBody, IDC_NEON_INTENSITY);
                if (!radius || *radius < 1 || *radius > design::maxNeonRadius) {
                    invalid(IDC_NEON_RADIUS, L"반경은 1~128 DIP로 입력하세요.");
                    return;
                }
                if (!intensity || *intensity < 1 || *intensity > 100) {
                    invalid(IDC_NEON_INTENSITY, L"강도는 1~100%로 입력하세요.");
                    return;
                }
                patch.neon.emplace(design::NeonEffect{*radius, *intensity,
                    floatingNeonAuto ? std::nullopt : std::optional{floatingPicker->color()}});
            }
        } else if (floatingPicker) {
            auto& color = option == selectFill ? patch.fill : patch.stroke;
            if (action == IDC_DEFAULT_COLOR) color.emplace(std::nullopt);
            else color.emplace(floatingPicker->color());
        } else if (action == IDC_CLEAR) {
            patch.strokeWidth.emplace(std::nullopt);
            patch.strokeStyle = design::StrokeStyle::solid;
            SendDlgItemMessageW(floatingBody, IDC_STROKE_STYLE, CB_SETCURSEL, 0, 0);
        } else {
            const bool radius = option == roundCorners;
            const auto field = radius ? IDC_RADIUS : IDC_STROKE_WIDTH;
            const bool empty = !GetWindowTextLengthW(GetDlgItem(floatingBody, field));
            if (!radius) patch.strokeStyle = read_stroke_style(floatingBody);
            if (radius) {
                if (empty) return;
                const auto amount = read_integer(floatingBody, field);
                if (!amount) { invalid(field, L"0~10000 사이의 정수를 입력하세요."); return; }
                patch.radius = *amount;
            } else if (!empty) {
                const auto width = design::parse_stroke_width(control_text(floatingBody, field));
                if (!width) { invalid(field, L"0~64 범위로 입력하세요. 1 = 0.25pt"); return; }
                patch.strokeWidth.emplace(*width);
            }
        }
        for (const int i : floatingBefore.erase) design::apply_style(doc.shapes[i], patch);
    }
    floatingChanged = std::ranges::any_of(floatingBefore.insert, [&](const auto& entry) {
        return !same_options(doc.shapes[entry.first], entry.second);
    });
    const auto& shape = doc.shapes[selected];
    if (option == editObject && shape.connector && shape.connector->bends >= 0) {
        const auto route = design::route_connector(shape, design::ConnectorTargets(doc));
        if (static_cast<int>(route.points.size()) - 2 != shape.connector->bends) {
            update(L"현재 끝점에서 가능한 꺾임을 표시합니다.");
            return;
        }
    }
    update();
}

void Window::update_arrowhead_button(int end) {
    const auto control = GetDlgItem(floatingBody, end ? IDC_ARROW_END : IDC_ARROW_START);
    const auto label = std::wstring(end ? L"끝 · " : L"시작 · ") + arrowheadNames[static_cast<int>(editedHeads[end])];
    SetWindowTextW(control, label.c_str());
    InvalidateRect(control, nullptr, FALSE);
}

void Window::choose_arrowhead(int end) {
    const auto menu = CreatePopupMenu();
    if (!menu) return;
    for (UINT i = 0; i < std::size(arrowheadNames); ++i)
        AppendMenuW(menu, MF_STRING, i + 1, arrowheadNames[i]);
    CheckMenuRadioItem(menu, 1, static_cast<UINT>(std::size(arrowheadNames)), static_cast<UINT>(editedHeads[end]) + 1,
                       MF_BYCOMMAND);
    const auto control = GetDlgItem(floatingBody, end ? IDC_ARROW_END : IDC_ARROW_START);
    RECT anchor{};
    GetWindowRect(control, &anchor);
    const auto choice = ui::track_popup_menu(appearance, menu, TPM_RETURNCMD | TPM_LEFTALIGN,
                                             anchor.left, anchor.bottom, hwnd, {}, control);
    DestroyMenu(menu);
    if (choice) {
        editedHeads[end] = static_cast<design::Arrowhead>(choice - 1);
        update_arrowhead_button(end);
        preview_floating_option(IDOK);
    }
}

design::Bounds Window::status_bounds() const {
    if (connectorDraft >= 0) return design::selection_bounds(doc, std::span{&connectorDraft, 1});
    if (additional.empty()) return design::selection_bounds(doc, std::span{&selected, 1});
    return design::selection_bounds(doc, selection_order());
}

void Window::update(const wchar_t* notice, bool sceneChanged) {
    const auto failure=history.finish(doc,selected,additional);
    if (!failure.empty()) notice=failure.c_str();
    if (selectedBend && (selected != selectedBend->index || !additional.empty() ||
        doc.shapes[selected].connector != selectedBend->connector || doc.shapes[selected].locked))
        selectedBend.reset();
    if (selectedBend && sceneChanged) {
        const auto route = design::route_connector(doc.shapes[selected], design::ConnectorTargets(doc));
        if (selectedBend->vertex + 1 >= route.points.size() ||
            route.points[selectedBend->vertex] != selectedBend->position) selectedBend.reset();
    }
    const auto filename = title();
    const bool dirty = history.dirty() || floatingChanged;
    if (activeTab >= 0) tabs.update(activeTab, filename.c_str(), dirty ? ui::TabStatus::modified :
                                  docPath.empty() ? ui::TabStatus::none : ui::TabStatus::saved);
    SetWindowTextW(hwnd, (filename + (dirty ? L" *" : L"") + L" — FW3 Design").c_str());
    const auto kind = selected >= 0 ? std::optional{doc.shapes[selected].kind} : std::nullopt;
    const bool locked = selected_locked();
    ui::set_tool_button_enabled(button(editObject), floating_option_available(editObject));
    ui::set_tool_button_enabled(button(arrangeMenu), selected >= 0 && !locked);
    ui::set_tool_button_enabled(button(layerList), !doc.shapes.empty());
    ui::set_tool_button_enabled(button(showHistory), history.can_undo() || history.can_redo());
    ui::set_tool_button_enabled(button(fitView), !doc.shapes.empty() || doc.guides || doc.artboard);
    ui::set_tool_button_enabled(button(editArtboardColor), doc.artboard.has_value());
    ui::set_tool_button_swatch(button(editArtboardColor), doc.artboardColor.value_or(opaque_argb(appearance.colors().canvas)));
    ui::set_tool_button_enabled(button(handoffMenu), !doc.shapes.empty() || doc.artboard);
    ui::set_tool_button_enabled(button(transform), !locked && additional.empty() && kind &&
                               *kind != Kind::line && *kind != Kind::compound && *kind != Kind::icon && *kind != Kind::connector);
    ui::set_tool_button_active(button(insertConnector), connectorTool);
    ui::set_tool_button_enabled(button(roundCorners), floating_option_available(roundCorners));
    ui::set_tool_button_enabled(button(setGuides), !locked && additional.empty() && (doc.guides || kind == Kind::quadrilateral));
    const auto lockIndicatorButton = button(toggleLockIndicators);
    SendMessageW(lockIndicatorButton, BM_SETCHECK, showLockIndicators ? BST_CHECKED : BST_UNCHECKED, 0);
    ui::set_tool_button_active(lockIndicatorButton, showLockIndicators);
    ui::set_tool_button_enabled(button(selectFill), floating_option_available(selectFill));
    ui::set_tool_button_enabled(button(imageFillMenu), floating_option_available(imageFillMenu));
    ui::set_tool_button_enabled(button(neonEffect), floating_option_available(neonEffect));
    const bool iconsOnly = kind == Kind::icon && std::ranges::all_of(additional, [&](int index) {
        return doc.shapes[index].kind == Kind::icon;
    });
    if (iconsOnly != lastIconSelection) {
        lastIconSelection = iconsOnly;
        const auto label = lastIconSelection ? L"아이콘 색" : L"외곽선 색";
        SetWindowTextW(button(selectStroke), label);
        ui::update_tooltip(button(selectStroke), label);
        if (const auto outline = GetDlgItem(floatingPane, selectStroke)) {
            SetWindowTextW(outline, label);
            ui::update_tooltip(outline, label);
        }
    }
    ui::set_tool_button_enabled(button(selectStroke), kind.has_value() && !locked);
    ui::set_tool_button_enabled(button(strokeWidth), kind.has_value() && !locked);
    ui::set_tool_button_enabled(button(rotateMenu), kind.has_value() && !locked);
    const auto selectedGroup = selected >= 0 ? doc.shapes[selected].component.get() : nullptr;
    ui::set_tool_button_enabled(button(groupObjects), !locked && !additional.empty() &&
        (!selectedGroup || std::ranges::any_of(additional, [&](int i) { return doc.shapes[i].component.get() != selectedGroup; })));
    ui::set_tool_button_enabled(button(ungroupComponent), !locked && (selectedGroup ||
        std::ranges::any_of(additional, [&](int i) { return bool(doc.shapes[i].component); })));
    ui::set_tool_button_enabled(button(mergeSelection), !locked && !additional.empty() &&
                               design::can_merge(doc.shapes[selected]) && std::ranges::all_of(additional, [&](int index) {
                                   return design::can_merge(doc.shapes[index]);
                               }));
    if (floatingPane) {
        for (std::size_t i = 0; i < std::size(floatingTools); ++i) {
            const auto action = floatingTools[i].command;
            const bool enabled = action == toggleObjectLock ? selected >= 0 : action == dismissFloating ||
                (!locked && (action == duplicateSelection ? doc.shapes.size() < design::maxShapes
                 : action == erase || IsWindowEnabled(button(action))));
            ui::set_tool_button_enabled(floatingButtons[i], enabled);
            if (action == toggleObjectLock) {
                const auto control = floatingButtons[i];
                const auto label = locked ? L"객체 잠금 풀기" : L"객체 잠그기";
                wchar_t current[32]{};
                GetWindowTextW(control, current, ARRAYSIZE(current));
                if (std::wstring_view(current) != label) {
                    SetWindowTextW(control, label);
                    ui::update_tooltip(control, label);
                }
                ui::set_tool_button_active(control, locked);
            }
        }
        layout_floating();
    }
    sync_inspector();
    update_zoom_controls();
    if (notice && !consoleOpen) {
        set_status(notice);
    } else {
        std::wstring line;
        if (notice) line = std::wstring(notice) + L"   ·   ";
        if (kind) line += geometry_status(status_bounds()) + L"   ·   ";
        line += L"도형 " + std::to_wstring(doc.shapes.size());
        if (doc.guides) {
            line += L"   ·   가로선 " + std::to_wstring(doc.guides->horizontalGap);
            line += L"   /   세로선 " + std::to_wstring(doc.guides->verticalGap);
        }
        if (!additional.empty()) {
            const auto group = doc.shapes[selected].component;
            if (group && std::ranges::all_of(additional, [&](int index) { return doc.shapes[index].component == group; })) {
                line += L"   ·   ";
                line += design::component_info(*group).title;
            }
            line += L"   ·   " + std::to_wstring(additional.size() + 1) + L"개 선택";
        }
        else if (kind) {
            line += L"   ·   ";
            line += design::layer_title(doc.shapes[selected]);
            line += locked ? L"   ·   잠김" : L"   ·   F2 편집";
        }
        set_status(line.c_str());
    }
    if (sceneChanged) invalidate_canvas();
    else InvalidateRect(canvas, nullptr, FALSE);
}

void Window::update_zoom_controls() {
    ui::set_tool_button_enabled(button(zoomOutButton), zoom > minZoom);
    ui::set_tool_button_enabled(button(zoomInButton), zoom < maxZoom);
    SetWindowTextW(button(zoomResetButton), zoom < .01 ? L"<1%" : (std::to_wstring(std::lround(zoom * 100)) + L"%").c_str());
}

void Window::remember(Edit before, int selectionBefore, std::span<const int> additionalBefore) {
    heldGeometryEdit.reset();
    history.remember(std::move(before), selectionBefore, additionalBefore);
}

void Window::step_history(bool redoEdit) {
    if (!history.step(doc, redoEdit, selected, additional)) return;
    hovered = -1;
    update();
}

void Window::choose_history() {
    if (!history.can_undo() && !history.can_redo()) return;
    const auto menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING | (history.can_undo() ? 0 : MF_GRAYED), undo, L"실행 취소\tCtrl+Z");
    AppendMenuW(menu, MF_STRING | (history.can_redo() ? 0 : MF_GRAYED), redo, L"다시 실행\tCtrl+Y");
    RECT anchor{};
    GetWindowRect(button(showHistory), &anchor);
    const auto action = ui::track_popup_menu(appearance, menu, TPM_RETURNCMD | TPM_RIGHTALIGN,
        anchor.right, anchor.bottom, hwnd, {{redo, Icon::redo}}, button(showHistory));
    DestroyMenu(menu);
    if (action) command(static_cast<Command>(action));
}

void Window::new_document() {
    DocumentTab tab;
    tab.untitled = L"제목 없음 " + std::to_wstring(nextUntitled++);
    tab.doc.artboard = defaultBoard;
    add_tab(std::move(tab));
}

void Window::add_tab(DocumentTab tab) {
    const int index = static_cast<int>(documents.size());
    if (!tabs.insert(index, tab.title().c_str())) {
        ui::show_save_error(hwnd, L"문서 탭을 만들 수 없습니다.");
        return;
    }
    documents.push_back(std::move(tab));
    activate_tab(index);
    fit_view(true);
}

void Window::activate_tab(int index) {
    if (index < 0 || index >= static_cast<int>(documents.size()) || index == activeTab) return;
    if (inspector && IsChild(inspector,GetFocus())) SetFocus(canvas);
    end_drag(false);
    close_floating_option();
    if (consoleOpen) close_console();
    if (consoleEdit) SetWindowTextW(consoleEdit, L"");
    auto& current = static_cast<DocumentTab&>(*this);
    if (activeTab >= 0) documents[activeTab] = std::move(current);
    current = std::move(documents[index]);
    activeTab = index;
    if (boardFitted) fit_geometry();
    tabs.select(index);
    heldGeometryEdit.reset();
    suspendedFloatingOption.reset();
    selectedBend.reset();
    snapped.reset();
    connectorTool = false;
    magnetPreview = -1;
    floatingBounds = {};
    hovered = -1;
    update();
    SetFocus(canvas);
}

void Window::close_tab(int index) {
    const int count = static_cast<int>(documents.size());
    if (index < 0 || index >= count) return;
    const int previous = activeTab;
    if (index == activeTab || documents[index].history.dirty()) {
        activate_tab(index);
        end_drag(false);
        close_floating_option();
        if (!confirm_changes()) return;
    }
    if (count == 1) {
        new_document();
        if (activeTab == index) return;
    } else if (activeTab == index) {
        activate_tab(previous != index ? previous : index + 1 < count ? index + 1 : index - 1);
    }
    documents.erase(documents.begin() + index);
    tabs.erase(index);
    if (index < activeTab) --activeTab;
    tabs.select(activeTab);
    SetFocus(canvas);
}

bool Window::confirm_all() {
    // Keep all tabs alive until every prompt succeeds, including discarded edits.
    if (!confirm_changes()) return false;
    const int first = activeTab;
    for (int i = 0; i < static_cast<int>(documents.size()); ++i) {
        if (i == first || !documents[i].history.dirty()) continue;
        activate_tab(i);
        if (!confirm_changes()) return false;
    }
    return true;
}

Point Window::insertion_point() const {
    RECT r{};
    GetClientRect(canvas, &r);
    const double width = r.right / view_scale(), height = r.bottom / view_scale();
    const double stagger = static_cast<double>(doc.shapes.size() % 6) * 19;
    return {std::clamp(width / 2 - 83 + stagger - offset.x, -999700.0, 999700.0),
            std::clamp(height / 2 - 83 + stagger - offset.y, -999700.0, 999700.0)};
}

void Window::insert(Kind kind) {
    RECT area{};
    GetClientRect(canvas, &area);
    constexpr double size = 30;
    const Point p{area.right / (2 * view_scale()) - offset.x - size / 2,
                  area.bottom / (2 * view_scale()) - offset.y - size / 2};
    auto shape = design::make_primitive(kind, p, size);
    if (kind == Kind::line) shape.points[1].y = p.y + size;
    else {
        shape.fillColor = 0u;
        if (kind == Kind::triangle) shape.points[1].y = shape.points[2].y = p.y + size;
    }
    append_shape(std::move(shape));
}

void Window::append_shape(Shape shape) {
    if (doc.shapes.size() >= design::maxShapes) {
        update(L"도형을 더 추가할 수 없습니다.");
        return;
    }
    if (!design::valid(shape)) return;
    remember(ShapeUndo{ShapeAction::inserted, static_cast<int>(doc.shapes.size()), {}}, selected, additional);
    doc.shapes.push_back(std::move(shape));
    selected = static_cast<int>(doc.shapes.size()) - 1;
    additional.clear();
    SetFocus(canvas);
    update();
}

void Window::append_shapes(std::vector<Shape> shapes) {
    if (shapes.empty()) return;
    design::unique_names(doc,shapes);
    if (shapes.size() > design::maxShapes - doc.shapes.size()) {
        update(L"추가할 도형이 문서의 도형 수 제한을 넘습니다.");
        return;
    }
    const auto first = static_cast<int>(doc.shapes.size());
    std::vector<int> inserted(shapes.size());
    std::iota(inserted.begin(), inserted.end(), first);
    remember(BatchUndo{{}, std::move(inserted)}, selected, additional);
    doc.shapes.insert(doc.shapes.end(), std::make_move_iterator(shapes.begin()), std::make_move_iterator(shapes.end()));
    selected = static_cast<int>(doc.shapes.size()) - 1;
    additional.clear();
    for (int i = first; i < selected; ++i) additional.push_back(i);
    SetFocus(canvas);
    update();
}

void Window::choose_component() {
    const auto menu = CreatePopupMenu();
    if (!menu) return;
    const auto components = design::component_catalog();
    AppendMenuW(menu, MF_STRING, designLibrary, shortcut_label(L"디자인 라이브러리 · GPT 생성…", designLibrary).c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    const wchar_t* categories[]{L"스크롤바·탐색", L"입력·선택", L"상태·알림", L"FW3 앱 화면"};
    for (UINT category = 0; category < std::size(categories); ++category) {
        const auto submenu = CreatePopupMenu();
        if (!submenu) continue;
        for (UINT i = 0; i < components.size(); ++i) {
            if (components[i].category == static_cast<design::ComponentCategory>(category))
                AppendMenuW(submenu, MF_STRING, insertComponent + i, components[i].title);
        }
        if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(submenu), categories[category]))
            DestroyMenu(submenu);
    }
    RECT anchor{};
    GetWindowRect(button(componentMenu), &anchor);
    const auto action = ui::track_popup_menu(appearance, menu, TPM_RETURNCMD | TPM_LEFTALIGN,
        anchor.left, anchor.bottom, hwnd, {}, button(componentMenu));
    DestroyMenu(menu);
    if (action) command(static_cast<Command>(action));
}

void Window::insert_component(design::Component component) {
    auto shapes = design::make_component(component, {});
    if (shapes.empty()) return;
    RECT area{};
    GetClientRect(canvas, &area);
    const auto frame = design::bounds(shapes.front());
    const Point origin{area.right / (2 * view_scale()) - offset.x - (frame.right - frame.left) / 2,
                       area.bottom / (2 * view_scale()) - offset.y - (frame.bottom - frame.top) / 2};
    for (auto& shape : shapes) design::move(shape, origin);
    if (!std::ranges::all_of(shapes, design::valid)) {
        update(L"이 위치에 컴포넌트를 삽입할 수 없습니다.");
        return;
    }
    append_shapes(std::move(shapes));
}

void Window::ungroup_components() {
    std::vector<std::shared_ptr<const design::Component>> groups;
    for (const int index : selection_indices()) {
        const auto& group = doc.shapes[index].component;
        if (group && std::ranges::find(groups, group) == groups.end()) groups.push_back(group);
    }
    if (groups.empty()) return;
    if (std::ranges::any_of(doc.shapes, [&](const Shape& shape) {
        return shape.locked && std::ranges::find(groups, shape.component) != groups.end();
    })) return;
    BatchUndo before;
    for (int i = 0; i < static_cast<int>(doc.shapes.size()); ++i) {
        if (std::ranges::find(groups, doc.shapes[i].component) == groups.end()) continue;
        before.insert.emplace_back(i, doc.shapes[i]);
        before.erase.push_back(i);
        doc.shapes[i].component.reset();
    }
    remember(std::move(before), selected, additional);
    update(L"선택한 객체 묶음을 해제했습니다.");
}

void Window::group_objects() {
    const auto members = design::group_members(doc, selection_indices());
    if (members.empty() || std::ranges::any_of(members, [&](int i) { return doc.shapes[i].locked; })) return;
    const auto group = std::make_shared<const design::Component>(design::Component::custom);
    std::vector<Shape> shapes;
    shapes.reserve(members.size());
    for (const int i : members) {
        auto& shape = shapes.emplace_back(doc.shapes[i]);
        shape.component = group;
    }
    replace_selection(members, std::move(shapes));
    additional = members;
    std::erase(additional, selected);
    update(L"선택한 객체를 묶었습니다.");
}

void Window::choose_object() {
    const auto menu = CreatePopupMenu();
    if (!menu) return;
    for (UINT i = 0; i < std::size(objectNames); ++i)
        AppendMenuW(menu, MF_STRING, insertButton + i, objectNames[i]);
    const std::initializer_list<ui::MenuIcon> icons{{insertButton, Icon::shapeSquare}, {insertField, Icon::edit},
        {insertCard, Icon::dockPanel}, {insertBadge, Icon::shapeCircle}, {insertHeading, Icon::textTool},
        {insertDivider, Icon::shapeLine}};
    RECT r{};
    GetWindowRect(button(objects), &r);
    const auto action = ui::track_popup_menu(appearance, menu, TPM_RETURNCMD | TPM_LEFTALIGN,
                                             r.left, r.bottom, hwnd, icons, button(objects));
    DestroyMenu(menu);
    if (action) command(static_cast<Command>(action));
}

void Window::choose_handoff() {
    if (doc.shapes.empty() && !doc.artboard) return;
    const auto menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, copyPrompt, shortcut_label(L"LLM 프롬프트 복사", copyPrompt).c_str());
    AppendMenuW(menu, MF_STRING, savePreview, shortcut_label(L"미리보기 PNG 저장", savePreview).c_str());
    AppendMenuW(menu, MF_STRING, savePdf, shortcut_label(L"벡터 PDF 저장…", savePdf).c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, doc.shapes.empty() ? MF_GRAYED : MF_STRING, printObjects,
                shortcut_label(L"객체에 맞춰 인쇄…", printObjects).c_str());
    AppendMenuW(menu, doc.artboard ? MF_STRING : MF_GRAYED, printBoard,
                shortcut_label(L"아트보드 전체 인쇄…", printBoard).c_str());
    RECT anchor{};
    GetWindowRect(button(handoffMenu), &anchor);
    const auto action = ui::track_popup_menu(appearance, menu, TPM_RETURNCMD | TPM_LEFTALIGN,
        anchor.left, anchor.bottom, hwnd, {{copyPrompt, Icon::clipboard}, {savePreview, Icon::picture}}, button(handoffMenu));
    DestroyMenu(menu);
    if (action) command(static_cast<Command>(action));
}

void Window::choose_artboard() {
    ArtboardOptions options{ui::DialogAppearance(theme, IDC_ERROR), doc.artboard};
    if (DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_ARTBOARD), hwnd, artboard_proc,
                        reinterpret_cast<LPARAM>(&options)) != IDOK || options.board == doc.artboard) return;
    remember(design::ArtboardUndo{doc.artboard, doc.artboardColor}, selected, additional);
    doc.artboard = options.board;
    if (!doc.artboard) doc.artboardColor.reset();
    if (doc.artboard) fit_view(true);
    else update();
}

void Window::choose_artboard_color() {
    if (!doc.artboard) return;
    ColorOptions options{ui::DialogAppearance(theme), {}, L"아트보드 색상",
                         doc.artboardColor.value_or(opaque_argb(appearance.colors().canvas)), {}};
    if (DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_COLOR), hwnd, color_proc,
                        reinterpret_cast<LPARAM>(&options)) != IDOK || options.result == doc.artboardColor) return;
    remember(design::ArtboardUndo{doc.artboard, doc.artboardColor}, selected, additional);
    doc.artboardColor = options.result;
    update(L"아트보드 색상을 변경했습니다.");
    if (GetFocus() == canvas || GetFocus() == button(editArtboardColor)) focus_console();
}

void Window::choose_arrangement(HWND trigger) {
    if (!trigger) trigger=button(arrangeMenu);
    if (selected < 0) return;
    const auto menu = CreatePopupMenu();
    if (!menu) return;
    constexpr const wchar_t* labels[]{L"왼쪽", L"가로 가운데", L"오른쪽", L"위쪽", L"세로 가운데", L"아래쪽"};
    const auto add_alignment = [&](UINT first, const wchar_t* label, bool enabled) {
        const auto submenu = CreatePopupMenu();
        if (!submenu) return;
        for (UINT i = 0; i < std::size(labels); ++i) AppendMenuW(submenu, MF_STRING, first + i, labels[i]);
        if (!AppendMenuW(menu, MF_POPUP | (enabled ? 0 : MF_GRAYED), reinterpret_cast<UINT_PTR>(submenu), label))
            DestroyMenu(submenu);
    };
    const auto indices = selection_indices();
    const auto units = design::arrangement_unit_count(doc, indices);
    add_alignment(alignLeft, L"선택 영역에 정렬", units >= 2);
    add_alignment(boardLeft, L"아트보드에 정렬", design::arrangement_unit_count(doc, indices, true) != 0);
    const auto spacingFlags = MF_STRING | (units >= 3 ? 0 : MF_GRAYED);
    AppendMenuW(menu, spacingFlags, distributeX, L"가로 간격 균등 배치");
    AppendMenuW(menu, spacingFlags, distributeY, L"세로 간격 균등 배치");
    const bool circles = indices.size() == 2 && std::ranges::all_of(indices, [&](int i) {
        return doc.shapes[i].kind == Kind::ellipse;
    });
    AppendMenuW(menu, circles ? MF_STRING : MF_GRAYED, arrangeBearing,
                shortcut_label(L"베어링 배치…", arrangeBearing).c_str());
    const bool tread = indices.size() == 1 && design::can_merge(doc.shapes[indices.front()]);
    AppendMenuW(menu, tread ? MF_STRING : MF_GRAYED, arrangeTread,
                shortcut_label(L"외곽 트레드 배치…", arrangeTread).c_str());
    AppendMenuW(menu, tread ? MF_STRING : MF_GRAYED, arrangeNotches,
                shortcut_label(L"외곽 홈 배치…", arrangeNotches).c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    const auto stackingFlags = MF_STRING | (additional.size() + 1 < doc.shapes.size() ? 0 : MF_GRAYED);
    AppendMenuW(menu, stackingFlags, stackFront, L"맨 앞으로");
    AppendMenuW(menu, stackingFlags, stackForward, L"한 단계 앞으로");
    AppendMenuW(menu, stackingFlags, stackBackward, L"한 단계 뒤로");
    AppendMenuW(menu, stackingFlags, stackBack, L"맨 뒤로");
    RECT anchor{};
    GetWindowRect(trigger, &anchor);
    const auto action = ui::track_popup_menu(appearance, menu, TPM_RETURNCMD | TPM_LEFTALIGN,
        anchor.left, anchor.bottom, hwnd, {{distributeX, Icon::dimensionWidth}, {distributeY, Icon::dimensionHeight},
        {stackFront, Icon::up}, {stackForward, Icon::up}, {stackBackward, Icon::down}, {stackBack, Icon::down}},
        trigger);
    DestroyMenu(menu);
    if (action) command(static_cast<Command>(action));
}

void Window::choose_layer() {
    if (doc.shapes.empty()) return;
    auto choice = design::pick_layers(instance, hwnd, theme, doc, selected, selection_order());
    if (!choice) {
        resume_floating_option();
        return;
    }
    selected = choice->primary;
    additional = std::move(choice->additional);
    if (selected >= 0 && doc.shapes[selected].locked) additional.clear();
    else std::erase_if(additional, [&](int i) { return doc.shapes[i].locked; });
    hovered = -1;
    if (selected < 0) {
        SetFocus(canvas);
        update();
        return;
    }
    const auto& shape = doc.shapes[selected];
    const auto b = design::bounds(shape);
    Point center{(b.left + b.right) / 2, (b.top + b.bottom) / 2};
    if (shape.connector) {
        const auto route = design::route_connector(shape, design::ConnectorTargets(doc));
        double longest = -1;
        for (std::size_t i = 1; i < route.points.size(); ++i) {
            const auto from = route.points[i - 1], to = route.points[i];
            const auto length = std::abs(to.x - from.x) + std::abs(to.y - from.y);
            if (length <= longest) continue;
            longest = length;
            center = {(from.x + to.x) / 2, (from.y + to.y) / 2};
        }
    }
    const double scale = view_scale();
    RECT area{};
    GetClientRect(canvas, &area);
    if ((center.x + offset.x) * scale < 0 || (center.x + offset.x) * scale >= area.right ||
        (center.y + offset.y) * scale < 0 || (center.y + offset.y) * scale >= area.bottom)
        boardFitted=false;
        offset = {area.right / (2 * scale) - center.x, area.bottom / (2 * scale) - center.y};
    SetFocus(canvas);
    update();
    if (choice->edit) command(editObject);
    else resume_floating_option();
}

void Window::arrange_selection(Command action) {
    const bool onBoard = action >= boardLeft && action <= boardBottom;
    const auto arrangement = static_cast<design::Arrangement>(action - (onBoard ? boardLeft : alignLeft));
    const auto indices = selection_indices();
    MoveUndo previous;
    previous.points.reserve(indices.size());
    for (const int index : indices) previous.points.emplace_back(index, doc.shapes[index].points);
    switch (design::arrange_shapes(doc, indices, arrangement, onBoard)) {
    case design::ArrangeResult::changed:
        remember(std::move(previous), selected, additional);
        hovered = -1;
        update(onBoard ? L"선택 영역을 아트보드에 정렬했습니다." : L"선택 영역의 배치를 변경했습니다.");
        break;
    case design::ArrangeResult::unchanged: update(L"이미 같은 배치입니다."); break;
    case design::ArrangeResult::invalidSelection: update(L"정렬할 도형이나 묶음 수와 아트보드 설정을 확인하세요."); break;
    case design::ArrangeResult::tooCrowded: update(L"겹치지 않게 간격을 맞출 공간이 부족합니다."); break;
    case design::ArrangeResult::outsideCanvas: update(L"정렬 후 위치가 캔버스 좌표 범위를 벗어납니다."); break;
    }
}

void Window::stack_selection(Command action) {
    const auto order = design::stack_order(doc, selection_indices(), static_cast<design::StackMove>(action - stackFront));
    if (order.empty()) return;
    auto inverse = design::inverse_stack_order(order);
    const int nextSelection = inverse[selected];
    auto nextAdditional = additional;
    for (int& index : nextAdditional) index = inverse[index];
    design::apply_stack_order(doc, order);
    remember(StackUndo{std::move(inverse)}, selected, additional);
    selected = nextSelection;
    additional = std::move(nextAdditional);
    hovered = -1;
    update(L"선택한 객체의 앞뒤 순서를 변경했습니다.");
}

void Window::save_preview_file(bool pdf) {
    if (doc.shapes.empty() && !doc.artboard) return;
    ui::SaveSelection selection;
    const ui::SaveDialogConfig config = pdf ? ui::SaveDialogConfig{pdfFormats, nullptr, L"벡터 PDF 저장"} :
                                            ui::SaveDialogConfig{previewFormats, nullptr, L"레이아웃 미리보기 저장"};
    const auto name = (docPath.empty() ? std::wstring(L"디자인") : docPath.stem().wstring()) + (pdf ? L"" : L" 미리보기");
    const auto result = ui::choose_save_file(hwnd, config, docPath.parent_path(), name.c_str(), selection);
    if (result == S_FALSE) return;
    const design::PreviewOptions options{pdf ? ui::Theme::light : theme, selection.value(previewScale, 2),
                                        selection.value(previewBackground) == 1, selection.value(previewRange, pdf ? 0 : 1) == 1};
    const auto outputStatus = FAILED(result) ? result : pdf ? design::save_pdf(selection, doc, canvasResources, options) :
                                                              design::save_preview(selection, doc, canvasResources, options);
    if (outputStatus == HRESULT_FROM_WIN32(ERROR_NO_DATA)) {
        ui::show_save_error(hwnd, L"출력할 객체가 보이지 않습니다. 투명도와 출력 범위를 확인하세요.");
        return;
    }
    if (FAILED(outputStatus)) {
        ui::show_save_error(hwnd, pdf ? L"벡터 PDF를 저장할 수 없습니다." : L"레이아웃 미리보기를 저장할 수 없습니다.");
        return;
    }
    update(pdf ? L"벡터 PDF를 저장했습니다." : L"레이아웃 미리보기 PNG를 저장했습니다.");
}

void Window::print_document(bool fitObjects) {
    if (fitObjects ? doc.shapes.empty() : !doc.artboard) {
        update(fitObjects ? L"인쇄할 객체가 없습니다." : L"인쇄할 아트보드가 없습니다.");
        return;
    }
    PRINTDLGW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = hwnd;
    dialog.Flags = PD_RETURNDEFAULT;
    if (PrintDlgW(&dialog) && dialog.hDevMode) {
        if (auto* mode = static_cast<DEVMODEW*>(GlobalLock(dialog.hDevMode))) {
            if (mode->dmFields & DM_ORIENTATION)
                mode->dmOrientation = design::page_orientation(doc, fitObjects);
            GlobalUnlock(dialog.hDevMode);
        }
    }
    dialog.Flags = PD_RETURNDC | PD_NOPAGENUMS | PD_NOSELECTION | PD_USEDEVMODECOPIESANDCOLLATE | PD_HIDEPRINTTOFILE;
    dialog.nMinPage = dialog.nMaxPage = dialog.nFromPage = dialog.nToPage = dialog.nCopies = 1;
    const auto accepted = PrintDlgW(&dialog);
    const auto error = accepted ? 0 : CommDlgExtendedError();
    if (dialog.hDevMode) GlobalFree(dialog.hDevMode);
    if (dialog.hDevNames) GlobalFree(dialog.hDevNames);
    if (!accepted) {
        if (error) ui::show_save_error(hwnd, L"인쇄 창을 열 수 없습니다. 프린터 설정을 확인하세요.");
        return;
    }
    const auto name = docPath.empty() ? std::wstring(appName) : docPath.stem().wstring();
    const auto outputStatus = design::print_page(dialog.hDC, name.c_str(), doc, canvasResources, fitObjects);
    DeleteDC(dialog.hDC);
    if (outputStatus == HRESULT_FROM_WIN32(ERROR_NO_DATA)) update(L"인쇄할 객체가 보이지 않습니다. 투명도를 확인하세요.");
    else if (outputStatus == HRESULT_FROM_WIN32(ERROR_CANCELLED)) update(L"인쇄를 취소했습니다.");
    else if (FAILED(outputStatus)) ui::show_save_error(hwnd, L"인쇄할 수 없습니다. 프린터 상태를 확인하세요.");
    else update(L"프린터에 한 페이지를 보냈습니다.");
}

void Window::annotate(bool intent) {
    if (!intent && (selected < 0 || !additional.empty())) return;
    auto* shape = intent ? nullptr : &doc.shapes[selected];
    Annotation annotation{ui::DialogAppearance(theme, intent ? 0 : IDC_ERROR), intent ? doc.intent : shape->label,
                          intent ? std::wstring{} : shape->text, intent,
                          shape && !design::has_fill(shape->kind),
                          shape ? std::optional{*shape} : std::nullopt};
    if (DialogBoxParamW(instance, MAKEINTRESOURCEW(intent ? IDD_INTENT : IDD_LABEL), hwnd, annotation_proc,
                        reinterpret_cast<LPARAM>(&annotation)) != IDOK) return;
    if (intent) {
        if (annotation.value == doc.intent) return;
        remember(std::move(doc.intent), selected, additional);
        doc.intent = std::move(annotation.value);
    } else {
        annotation.shape->label = std::move(annotation.value);
        annotation.shape->text = std::move(annotation.text);
        apply_object(std::move(*annotation.shape));
        return;
    }
    update();
}

void Window::apply_object(Shape shape) {
    auto& current = doc.shapes[selected];
    if (same_options(current, shape)) return;
    remember(ShapeUndo{ShapeAction::edited, selected, std::exchange(current, std::move(shape))}, selected);
    if (current.connector && current.connector->bends >= 0) {
        const auto route = design::route_connector(current, design::ConnectorTargets(doc));
        if (static_cast<int>(route.points.size()) - 2 != current.connector->bends) {
            update(L"두 끝점의 정렬을 유지하는 경로를 표시했습니다. 끝점 위치를 바꾸면 지정한 꺾임을 적용합니다.");
            return;
        }
    }
    update();
}

void Window::replace_selection(std::span<const int> indices, std::vector<Shape> shapes, std::vector<Shape> additions) {
    BatchUndo before;
    before.erase.reserve(indices.size() + additions.size());
    before.erase.assign(indices.begin(), indices.end());
    before.insert.reserve(indices.size());
    doc.shapes.reserve(doc.shapes.size() + additions.size());
    for (std::size_t i = 0; i < indices.size(); ++i) {
        auto& shape = doc.shapes[indices[i]];
        before.insert.emplace_back(indices[i], std::exchange(shape, std::move(shapes[i])));
    }
    for (auto& shape : additions) {
        before.erase.push_back(static_cast<int>(doc.shapes.size()));
        doc.shapes.push_back(std::move(shape));
    }
    remember(std::move(before), selected, additional);
}

bool Window::transform_selection(Command action, bool extend) {
    if (selected < 0) return false;
    auto indices = selection_indices();
    const bool uniform = design::has_group(doc, indices);
    if (uniform) indices = design::expand_groups(doc, indices);
    const auto b = design::selection_bounds(doc, indices);
    const Point center{(b.left + b.right) / 2, (b.top + b.bottom) / 2};
    const bool vertical = action == taller || action == shorter;
    const double factor = action == taller || action == wider ? 1.1 : .9;
    if (vertical ? b.top == b.bottom : b.left == b.right) return false;
    std::vector<Shape> shapes;
    shapes.reserve(indices.size());
    for (const int i : indices) {
        auto& next = shapes.emplace_back(doc.shapes[i]);
        if (!(uniform ? design::scale_uniform(next, center, factor)
                      : design::scale_about(next, vertical, vertical ? center.y : center.x, factor))) {
            update(L"선택 영역이 편집 가능한 크기 또는 좌표 범위를 벗어납니다.");
            return false;
        }
    }
    if (extend && history.extend_last()) {
        for (std::size_t i = 0; i < indices.size(); ++i)
            doc.shapes[indices[i]] = std::move(shapes[i]);
    } else replace_selection(indices, std::move(shapes));
    update();
    return true;
}

void Window::orient_selection(Command action) {
    if (selected < 0) return;
    const auto indices = selection_indices();
    const auto b = design::selection_bounds(doc, indices);
    const auto center = rotationPivot.value_or(Point{(b.left + b.right) / 2, (b.top + b.bottom) / 2});
    const bool flip = action == flipHorizontal || action == flipVertical;
    const int degrees = action == rotateFineLeft ? -15 : action == rotateFineRight ? 15 :
                        action == rotateLeft ? -90 : action == rotateRight ? 90 : 180;
    std::vector<Shape> shapes;
    shapes.reserve(indices.size());
    for (const int i : indices) {
        auto& shape = shapes.emplace_back(doc.shapes[i]);
        const bool valid = flip ? design::flip_about(shape, center, action == flipHorizontal)
                                : design::rotate_about(shape, center, degrees);
        if (!valid) {
            update(L"변환한 개체가 편집 가능한 좌표 범위를 벗어납니다.");
            return;
        }
    }
    replace_selection(indices, std::move(shapes));
    update();
}

void Window::choose_rotation(HWND source) {
    if (selected < 0) return;
    const auto menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, rotateRight, L"오른쪽으로 90°");
    AppendMenuW(menu, MF_STRING, rotateLeft, L"왼쪽으로 90°");
    AppendMenuW(menu, MF_STRING, rotateHalf, L"180° 회전");
    AppendMenuW(menu, MF_STRING, freeRotate, L"자유 회전");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, flipHorizontal, L"좌우 반전");
    AppendMenuW(menu, MF_STRING, flipVertical, L"상하 반전");
    RECT anchor{};
    if (!source) source = button(rotateMenu);
    GetWindowRect(source, &anchor);
    const auto action = ui::track_popup_menu(appearance, menu, TPM_RETURNCMD | TPM_LEFTALIGN,
        anchor.left, anchor.bottom, hwnd, {{rotateRight, Icon::rotateRight}, {rotateLeft, Icon::rotateLeft},
        {freeRotate, Icon::rotateRight}, {flipHorizontal, Icon::flipHorizontal}, {flipVertical, Icon::flipVertical}},
        source);
    DestroyMenu(menu);
    if (action) command(static_cast<Command>(action));
}

void Window::choose_stroke_width() {
    if (selected < 0) return;
    const auto indices = selection_indices();
    const auto width = doc.shapes[selected].strokeWidth;
    const bool same = std::ranges::all_of(indices, [&](int i) { return doc.shapes[i].strokeWidth == width; });
    StrokeWidthOptions input{ui::DialogAppearance(theme, IDC_ERROR), {}};
    if (same) input.patch.strokeWidth.emplace(width.value_or(2));
    input.patch.strokeStyle = common_stroke_style(doc, indices);
    if (DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_STROKE_WIDTH), hwnd, stroke_width_proc,
                        reinterpret_cast<LPARAM>(&input)) != IDOK) return;
    apply_style(indices, input.patch);
}

void Window::convert(Command action) {
    if (selected < 0) return;
    auto& s = doc.shapes[selected];
    const auto b = design::bounds(s);
    const auto width = std::max(2.0, b.right - b.left), height = std::max(2.0, b.bottom - b.top);
    Shape result = s;
    if (action == resetShape) {
        result.points = design::make_shape(s.kind, {b.left, b.top}, width).points;
    } else if (action == rightTriangle && s.kind == Kind::triangle) {
        result.points = {Point{b.left, b.top}, Point{b.left + width, b.top + height}, Point{b.left, b.top + height}};
    } else if (action == rectangle && s.kind == Kind::quadrilateral) {
        const auto h = std::abs(width - height) < 1 ? height * .62 : height;
        result.points = {Point{b.left, b.top}, Point{b.left + width, b.top},
                         Point{b.left + width, b.top + h}, Point{b.left, b.top + h}};
    }
    if (!design::valid(result) || result.points == s.points) return;
    remember(ShapeUndo{ShapeAction::edited, selected, s}, selected);
    s = result;
    update();
}

void Window::choose_transform() {
    if (selected < 0) return;
    const auto kind = doc.shapes[selected].kind;
    if (kind == Kind::line || kind == Kind::compound || kind == Kind::icon) return;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    if (kind == Kind::triangle) AppendMenuW(menu, MF_STRING, rightTriangle, L"직삼각형으로");
    if (kind == Kind::quadrilateral) AppendMenuW(menu, MF_STRING, rectangle, L"직사각형으로");
    const wchar_t* reset = kind == Kind::triangle ? L"정삼각형으로" : kind == Kind::quadrilateral ? L"정사각형으로" : L"원으로";
    AppendMenuW(menu, MF_STRING, resetShape, reset);
    RECT r{};
    GetWindowRect(button(transform), &r);
    const auto action = ui::track_popup_menu(appearance, menu, TPM_RETURNCMD | TPM_LEFTALIGN, r.left, r.bottom, hwnd, {}, button(transform));
    DestroyMenu(menu);
    if (action) command(static_cast<Command>(action));
}

void Window::choose_settings() {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, newDoc, L"새 문서\tCtrl+N");
    AppendMenuW(menu, MF_STRING, saveAs, L"다른 이름으로 저장\tCtrl+Shift+S");
    AppendMenuW(menu, MF_STRING, shortcutSettings, shortcut_label(L"키보드 단축키…", shortcutSettings).c_str());
    AppendMenuW(menu, MF_STRING | (consoleOpen ? MF_CHECKED : 0), toggleConsole,
                shortcut_label(L"콘솔 명령 입력", toggleConsole).c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, absoluteCoordinates, L"JSON 절대 좌표 (DIP)");
    AppendMenuW(menu, MF_STRING, normalizedCoordinates, L"JSON 비율 좌표 (0~1)");
    CheckMenuRadioItem(menu, absoluteCoordinates, normalizedCoordinates,
                       doc.coordinates == CoordinateMode::absolute ? absoluteCoordinates : normalizedCoordinates,
                       MF_BYCOMMAND);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (guideVisibility.horizontal ? MF_CHECKED : 0), toggleHorizontalGuides,
                shortcut_label(L"가로 가이드 표시", toggleHorizontalGuides).c_str());
    AppendMenuW(menu, MF_STRING | (guideVisibility.vertical ? MF_CHECKED : 0), toggleVerticalGuides,
                shortcut_label(L"세로 가이드 표시", toggleVerticalGuides).c_str());
    const auto transparency = L"가이드 투명도 (" + std::to_wstring(guideVisibility.transparency) + L"%)…";
    AppendMenuW(menu, MF_STRING, guideTransparency, transparency.c_str());
    if (const auto palette = CreatePopupMenu()) {
        for (std::size_t i = 0; i < std::size(multiSwatches); ++i)
            AppendMenuW(palette, MF_STRING, multiSwatches[i].command, multiNames[i]);
        CheckMenuRadioItem(palette, multiLime, multiPink, multiSwatches[multiSelectionColor].command, MF_BYCOMMAND);
        if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(palette), L"다중 선택 강조색"))
            DestroyMenu(palette);
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (theme == ui::Theme::light ? MF_CHECKED : 0), light, L"밝은 테마");
    AppendMenuW(menu, MF_STRING | (theme == ui::Theme::dark ? MF_CHECKED : 0), dark, L"어두운 테마");
    RECT r{};
    GetWindowRect(button(settings), &r);
    const auto action = ui::track_popup_menu_swatches(appearance, menu, TPM_RETURNCMD | TPM_RIGHTALIGN,
                                                      r.right, r.bottom, hwnd, multiSwatches, button(settings));
    DestroyMenu(menu);
    if (action) command(static_cast<Command>(action));
}

std::wstring Window::shortcut_label(const wchar_t* label, Command action) const {
    const auto key = shortcuts.label(action);
    return key.empty() ? std::wstring(label) : std::wstring(label) + L'\t' + key;
}

std::vector<design::ShortcutCommand> Window::commands_catalog() {
    std::vector<design::ShortcutCommand> commands;
    const auto add = [&](WORD id, std::wstring label) {
        if (std::ranges::find(commands, id, &design::ShortcutCommand::id) == commands.end())
            commands.push_back({id, std::move(label)});
    };
    for (const auto& tool : tools) add(tool.command, tool.label);
    for (const auto& tool : floatingTools) add(tool.command, tool.label);
    constexpr std::pair<Command, const wchar_t*> other[]{
        {closeTab,L"문서 탭 닫기"}, {nextTab,L"다음 문서 탭"}, {previousTab,L"이전 문서 탭"},
        {copyShape,L"객체 복사"},
        {cutShape,L"객체 잘라내기"}, {pasteShape,L"붙여넣기"}, {undo,L"실행 취소"}, {redo,L"다시 실행"},
        {selectAll,L"모든 객체 선택"}, {selectNext,L"다음 객체 선택"}, {selectPrevious,L"이전 객체 선택"},
        {rightTriangle,L"직각 삼각형으로 변환"}, {rectangle,L"직사각형으로 변환"}, {resetShape,L"기본 도형 복원"},
        {light,L"밝은 테마"}, {dark,L"어두운 테마"}, {absoluteCoordinates,L"JSON 절대 좌표"},
        {normalizedCoordinates,L"JSON 비율 좌표"}, {taller,L"높이 늘리기"}, {shorter,L"높이 줄이기"},
        {narrower,L"너비 줄이기"}, {wider,L"너비 늘리기"},
        {nudgeLeft,L"왼쪽으로 1 DIP 이동"}, {nudgeRight,L"오른쪽으로 1 DIP 이동"},
        {nudgeUp,L"위로 1 DIP 이동"}, {nudgeDown,L"아래로 1 DIP 이동"},
        {nudgeLeftFast,L"왼쪽으로 크게 이동"}, {nudgeRightFast,L"오른쪽으로 크게 이동"},
        {nudgeUpFast,L"위로 크게 이동"}, {nudgeDownFast,L"아래로 크게 이동"},
        {toggleHorizontalGuides,L"가로 가이드 표시 전환"}, {toggleVerticalGuides,L"세로 가이드 표시 전환"},
        {guideTransparency,L"가이드 투명도"}, {multiLime,L"강조색: 형광 라임"}, {multiCyan,L"강조색: 형광 시안"},
        {multiYellow,L"강조색: 형광 노랑"}, {multiPink,L"강조색: 형광 분홍"},
        {copyPrompt,L"LLM 프롬프트 복사"}, {savePreview,L"PNG 미리보기 저장"},
        {savePdf,L"벡터 PDF 저장"},
        {printObjects,L"객체에 맞춰 인쇄"}, {printBoard,L"아트보드 전체 인쇄"},
        {alignLeft,L"왼쪽 정렬"}, {alignCenter,L"가로 중앙 정렬"}, {alignRight,L"오른쪽 정렬"},
        {alignTop,L"위쪽 정렬"}, {alignMiddle,L"세로 중앙 정렬"}, {alignBottom,L"아래쪽 정렬"},
        {distributeX,L"가로 간격 정렬"}, {distributeY,L"세로 간격 정렬"},
        {arrangeBearing,L"베어링 배치"},
        {arrangeTread,L"외곽 트레드 배치"},
        {arrangeNotches,L"외곽 홈 배치"},
        {designLibrary,L"디자인 라이브러리 · GPT 생성"},
        {patternFill,L"패턴 채우기"},
        {boardLeft,L"아트보드 왼쪽 정렬"}, {boardCenter,L"아트보드 가로 중앙 정렬"},
        {boardRight,L"아트보드 오른쪽 정렬"}, {boardTop,L"아트보드 위쪽 정렬"},
        {boardMiddle,L"아트보드 세로 중앙 정렬"}, {boardBottom,L"아트보드 아래쪽 정렬"},
        {stackFront,L"맨 앞으로"}, {stackForward,L"한 단계 앞으로"}, {stackBackward,L"한 단계 뒤로"}, {stackBack,L"맨 뒤로"},
        {rotateRight,L"오른쪽으로 90° 회전"}, {rotateHalf,L"180° 회전"}, {rotateLeft,L"왼쪽으로 90° 회전"},
        {rotateFineLeft,L"왼쪽으로 미세 회전"}, {rotateFineRight,L"오른쪽으로 미세 회전"},
        {flipHorizontal,L"좌우 뒤집기"}, {flipVertical,L"상하 뒤집기"}, {freeRotate,L"자유 회전"},
        {insertShapeImage,L"도형 이미지 선택"}, {clearShapeImage,L"도형 이미지 제거"}, {shortcutSettings,L"키보드 단축키 설정"},
        {toggleConsole,L"콘솔 명령 입력란 표시 전환"}
    };
    for (const auto& [id, label] : other) add(id, label);
    for (std::size_t i = 0; i < std::size(objectNames); ++i)
        add(static_cast<WORD>(insertButton + i), std::wstring(L"UI 객체 삽입: ") + objectNames[i]);
    const auto components = design::component_catalog();
    for (std::size_t i = 0; i < components.size(); ++i)
        add(static_cast<WORD>(insertComponent + i), std::wstring(L"컴포넌트 삽입: ") + components[i].title);
    std::ranges::sort(commands, [](const auto& a, const auto& b) {
        return CompareStringEx(LOCALE_NAME_USER_DEFAULT, SORT_DIGITSASNUMBERS, a.label.c_str(), -1,
                               b.label.c_str(), -1, nullptr, nullptr, 0) == CSTR_LESS_THAN;
    });
    return commands;
}

#include "command_search.inl"

void Window::choose_shortcuts() {
    const auto commands=commands_catalog();
    shortcuts.edit(hwnd, instance, theme, commands);
    for (const auto& tool:tools) if (tool.command!=zoomResetButton)
        ui::update_tooltip(button(tool.command),shortcut_label(tool.label,tool.command).c_str());
}

void Window::toggle_console() {
    if (consoleOpen) {
        close_console();
        update(nullptr, false);
        return;
    }
    if (!consoleEdit) {
        consoleEdit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
                                      0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_CONSOLE)),
                                      instance, nullptr);
        if (!consoleEdit) return;
        SendMessageW(consoleEdit, EM_SETLIMITTEXT, 4096, 0);
        SendMessageW(consoleEdit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(
            L"크기  s 100 100     ·     채우기  f rg     ·     회전  rr 90"));
        appearance.set_font(consoleEdit);
        ui::style_toolbar_edit(consoleEdit, appearance, L"콘솔 명령");
        ui::add_tooltip(consoleEdit, L"↑↓ 이전 명령 탐색 · Enter 실행 · Esc 닫기");
    }
    consolePosition=consoleHistory.size();
    consoleOpen = true;
    layout();
    SetFocus(consoleEdit);
    update(nullptr, false);
}

void Window::close_console() {
    consoleOpen = false;
    layout();
    SetFocus(canvas);
}

bool Window::focus_console() {
    if (!consoleOpen || windowedPlacement || !consoleEdit || !IsWindowVisible(consoleEdit)) return false;
    if (GetFocus() != consoleEdit) SetFocus(consoleEdit);
    return true;
}

void Window::run_console(const wchar_t* menuCommand) {
    const auto line = menuCommand ? std::wstring(menuCommand) : control_text(hwnd, IDC_CONSOLE);
    const auto first = line.find_first_not_of(L" \t,");
    if (first == line.npos) return;
    if (design::tool_command(line)) {
        close_floating_option();
        suspendedFloatingOption.reset();
        auto indices=selection_order();
        BatchUndo before;
        auto error=design::run_tool(doc,indices,line,before);
        if (!error.empty()) { update(error.c_str(),false); focus_console(); return; }
        remember(std::move(before),selected,additional);
        selected=indices.back();
        indices.pop_back();
        additional=std::move(indices);
        hovered=-1;
        selectedBend.reset();
        if (!menuCommand) { SetWindowTextW(consoleEdit,L""); close_console(); }
        update(L"선택한 객체에 적용했습니다.");
        return;
    }
    if (std::wstring_view(line).substr(first,line.find_last_not_of(L" \t,")-first+1)==L"tv") {
        close_floating_option();
        suspendedFloatingOption.reset();
        auto indices=selection_indices();
        BatchUndo before;
        const auto error=design::outline_selection(doc,indices,appearance,canvasResources,before);
        if (!error.empty()) { update(error.c_str(),false); focus_console(); return; }
        const auto count=before.insert.size();
        remember(std::move(before),selected,additional);
        selected=indices.back();
        indices.pop_back();
        additional=std::move(indices);
        hovered=-1;
        selectedBend.reset();
        if (!menuCommand) { SetWindowTextW(consoleEdit,L""); close_console(); }
        update((std::to_wstring(count)+L"개 문구를 벡터로 변환했습니다.").c_str());
        return;
    }
    if (line.find_last_not_of(L" \t,") == first && std::wstring_view(L"finp").find(line[first]) != line.npos) {
        const auto key = line[first];
        if (key == L'p' ? choose_pattern() :
            choose_color(key == L'f' ? selectFill : key == L'i' ? selectStroke : neonEffect)) {
            SetWindowTextW(consoleEdit, L"");
            close_console();
        } else focus_console();
        return;
    }
    auto changes = design::prepare_console_edit(doc, selection_order(), line);
    using Status = design::ConsoleStatus;
    if (changes.status == Status::placementChoices) {
        PlacementDialog dialog{ui::DialogAppearance(theme), changes, changes.recommended};
        if (DialogBoxParamW(instance, MAKEINTRESOURCEW(changes.tread ? IDD_TREAD : IDD_BEARING), hwnd, placement_proc,
                            reinterpret_cast<LPARAM>(&dialog)) != IDOK) {
            if (consoleOpen) focus_console();
            return;
        }
        const auto count = changes.choices[dialog.row].count;
        if (changes.tread) {
            changes.choices = {changes.choices[dialog.row]};
            changes.additions.push_back(std::move(*dialog.preview));
            changes.status = Status::ready;
        } else {
            changes = design::prepare_console_edit(doc, selection_order(), L"br " + std::to_wstring(count));
        }
    }
    if (changes.status != Status::ready && changes.status != Status::unchanged) {
        update(design::console_status_text(changes.status), false);
        return;
    }
    if (!menuCommand) SetWindowTextW(consoleEdit, L"");
    if (changes.status == Status::unchanged) {
        close_console();
        update(design::console_status_text(changes.status), false);
        return;
    }
    close_floating_option();
    suspendedFloatingOption.reset();
    const auto count = changes.indices.size();
    const auto added = changes.additions.size();
    replace_selection(changes.indices, std::move(changes.shapes), std::move(changes.additions));
    if (changes.tread) {
        selected = static_cast<int>(doc.shapes.size()) - 1;
        additional.clear();
    }
    if (!menuCommand) close_console();
    const auto notice = changes.tread ? (changes.tread->notched ? L"외곽에 홈 " : L"외곽에 트레드 블록 ") +
                            std::to_wstring(changes.choices.front().count) + L"개를 배치했습니다."
                        : !changes.choices.empty() ? L"베어링에 작은 원 " + std::to_wstring(added) + L"개를 배치했습니다."
                        : added ? L"화살표 " + std::to_wstring(added) + L"개를 연결했습니다."
                                   : std::to_wstring(count) + L"개 객체에 콘솔 명령을 적용했습니다.";
    update(notice.c_str());
}

bool Window::console_key(MSG& msg) {
    if (msg.message == WM_KEYDOWN && msg.wParam == VK_OEM_3 && GetKeyState(VK_SHIFT) < 0 &&
        GetKeyState(VK_CONTROL) >= 0 && GetKeyState(VK_MENU) >= 0) {
        if ((msg.lParam & (1L << 30)) == 0) command(toggleConsole);
        return true;
    }
    if (!consoleOpen || windowedPlacement || msg.message < WM_KEYFIRST || msg.message > WM_KEYLAST) return false;
    if (msg.hwnd != consoleEdit) {
        // A deliberate focus change to an object editor or dialog keeps its own keyboard input.
        const bool canvasInput = msg.hwnd == canvas || msg.hwnd == hwnd;
        const bool toolbarInput = std::ranges::find(buttons, msg.hwnd) != buttons.end();
        if (!canvasInput && !toolbarInput) return false;
        const auto key = msg.wParam;
        const bool textKey = (key >= '0' && key <= '9') || (key >= 'A' && key <= 'Z') ||
            (key >= VK_NUMPAD0 && key <= VK_DIVIDE) || (key >= VK_OEM_1 && key <= VK_OEM_3) ||
            (key >= VK_OEM_4 && key <= VK_OEM_8) || key == VK_OEM_102 ||
            key == VK_SPACE || key == VK_BACK || key == VK_PROCESSKEY || key == VK_PACKET;
        const bool commandKey = canvasInput && (key == VK_RETURN || key == VK_ESCAPE);
        const bool ordinaryPress = msg.message == WM_KEYDOWN && GetKeyState(VK_CONTROL) >= 0 &&
            GetKeyState(VK_MENU) >= 0 && (textKey || commandKey);
        if ((msg.message != WM_CHAR || key < L' ') && !ordinaryPress) return false;
        if (drag != Drag::none || !focus_console()) return false;
        msg.hwnd = consoleEdit;
    }
    if (msg.message == WM_KEYDOWN) {
        const bool browse=(msg.wParam==VK_UP || msg.wParam==VK_DOWN) &&
            GetKeyState(VK_CONTROL)>=0 && GetKeyState(VK_SHIFT)>=0;
        if (msg.wParam == VK_RETURN || msg.wParam == VK_ESCAPE || browse) {
            const HIMC ime = ImmGetContext(consoleEdit);
            const bool composing = ime && ImmGetCompositionStringW(ime, GCS_COMPSTR, nullptr, 0) > 0;
            if (ime) ImmReleaseContext(consoleEdit, ime);
            if (!composing) {
                if ((msg.lParam & (1L << 30)) == 0) {
                    if (browse) {
                        if (consolePosition==consoleHistory.size()) consoleDraft=control_text(hwnd,IDC_CONSOLE);
                        if (msg.wParam==VK_UP && consolePosition>0) --consolePosition;
                        if (msg.wParam==VK_DOWN && consolePosition<consoleHistory.size()) ++consolePosition;
                        const auto& text=consolePosition==consoleHistory.size()?consoleDraft:consoleHistory[consolePosition];
                        SetWindowTextW(consoleEdit,text.c_str());
                        SendMessageW(consoleEdit,EM_SETSEL,text.size(),text.size());
                    } else if (msg.wParam == VK_RETURN) {
                        auto text=control_text(hwnd,IDC_CONSOLE);
                        run_console();
                        if (!consoleOpen && !text.empty()) {
                            std::erase(consoleHistory,text);
                            if (consoleHistory.size()>=40) consoleHistory.erase(consoleHistory.begin());
                            consoleHistory.push_back(std::move(text));
                        }
                    } else toggle_console();
                }
                return true;
            }
        }
        if (msg.wParam == VK_TAB && GetKeyState(VK_CONTROL) >= 0 && IsDialogMessageW(hwnd, &msg)) return true;
        if (GetKeyState(VK_CONTROL) < 0) {
            const bool documentKey = msg.wParam == 'K' || msg.wParam == 'N' || msg.wParam == 'O' || msg.wParam == 'S' ||
                                     msg.wParam == 'P' || msg.wParam == 'W' || msg.wParam == VK_TAB;
            const bool empty = GetWindowTextLengthW(consoleEdit) == 0;
            const bool objectKey = empty && (msg.wParam == 'Z' || msg.wParam == 'Y' || msg.wParam == 'C' ||
                msg.wParam == 'X' || (msg.wParam == 'V' && (IsClipboardFormatAvailable(CF_HDROP) ||
                    !IsClipboardFormatAvailable(CF_UNICODETEXT))));
            if ((documentKey || objectKey) && shortcuts.translate(hwnd, msg)) return true;
        }
    }
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
    return true;
}

void Window::choose_guide_transparency() {
    GuideTransparencyOptions options{ui::DialogAppearance(theme), guideVisibility.transparency};
    if (DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_GUIDE_TRANSPARENCY), hwnd, guide_transparency_proc,
                        reinterpret_cast<LPARAM>(&options)) != IDOK) return;
    guideVisibility.transparency = options.value;
    if (!settingsFolder.empty())
        WritePrivateProfileStringW(L"View", L"GuideTransparency", std::to_wstring(options.value).c_str(),
                                   (settingsFolder / L"settings.ini").c_str());
    update();
}

void Window::options(bool guide) {
    Shape* shape = selected < 0 ? nullptr : &doc.shapes[selected];
    auto indices = guide ? std::vector<int>{} : selection_indices();
    if (!guide) {
        std::erase_if(indices, [&](int index) { return !design::has_rounding(doc.shapes[index].kind); });
        if (indices.empty()) return;
        if (!shape || !design::has_rounding(shape->kind)) shape = &doc.shapes[indices.front()];
    }
    Options input{ui::DialogAppearance(theme, IDC_ERROR), guide, shape && shape->kind == Kind::quadrilateral,
                  doc.guides.has_value(), guide ? horizontalGap : shape->radius, verticalGap};
    const auto result = DialogBoxParamW(instance, MAKEINTRESOURCEW(guide ? IDD_GUIDES : IDD_ROUND), hwnd,
                                        options_proc, reinterpret_cast<LPARAM>(&input));
    const auto oldGuides = doc.guides;
    if (result == IDC_CLEAR) {
        doc.guides.reset();
    } else if (result == IDOK) {
        if (guide) {
            if (!shape || !design::set_guides(doc, *shape, input.first, input.second)) {
                update(L"가이드의 기준 사각형은 너비와 높이가 각각 2 DIP 이상이어야 합니다.");
                return;
            }
            horizontalGap = input.first;
            verticalGap = input.second;
        } else {
            apply_style(indices, {.radius = input.first});
            return;
        }
    } else {
        return;
    }
    if (guide) remember(oldGuides, selected);
    update();
}

bool Window::choose_color(Command action) {
    const bool fill = action == selectFill, neon = action == neonEffect;
    if (selected < 0 || selected_locked()) {
        update(design::console_status_text(selected < 0 ? design::ConsoleStatus::noSelection : design::ConsoleStatus::locked), false);
        return false;
    }
    auto indices = selection_indices();
    std::erase_if(indices, [&](int index) {
        const auto kind = doc.shapes[index].kind;
        return (fill && !design::has_fill(kind)) || (neon && !design::supports_neon(kind));
    });
    if (indices.empty()) {
        update(design::console_status_text(design::ConsoleStatus::unsupported), false);
        return false;
    }
    const auto title = neon ? L"네온 색" : fill ? L"채우기 색" : lastIconSelection ? L"아이콘 색" : L"외곽선 색";
    const auto initial = neon ? selection_neon_color(indices) : selection_color(indices, fill);
    ColorOptions options{ui::DialogAppearance(theme), {}, title, initial, {}};
    if (DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_COLOR), hwnd, color_proc,
                        reinterpret_cast<LPARAM>(&options)) != IDOK) return false;
    if (neon) {
        std::vector<Shape> shapes;
        shapes.reserve(indices.size());
        std::vector<int> changed;
        for (const int i : indices) {
            const auto& shape = doc.shapes[i];
            auto effect = shape.neon.value_or(design::NeonEffect{});
            effect.color = options.result;
            effect.autoTransparency = 0;
            if (shape.neon == effect) continue;
            changed.push_back(i);
            shapes.emplace_back(shape).neon = effect;
        }
        if (!changed.empty()) {
            replace_selection(changed, std::move(shapes));
            update();
        }
        return true;
    }
    design::StylePatch patch;
    (fill ? patch.fill : patch.stroke).emplace(options.result);
    apply_style(indices, patch);
    return true;
}

std::uint32_t Window::selection_color(std::span<const int> indices, bool fill) const {
    const auto accepts = [&](int index) {
        const auto kind = doc.shapes[index].kind;
        return !fill || design::has_fill(kind);
    };
    const auto eligible = std::ranges::find_if(indices, accepts);
    const int index = accepts(selected) || eligible == indices.end() ? selected : *eligible;
    const auto& shape = doc.shapes[index];
    const auto& current = fill ? shape.fillColor : shape.strokeColor;
    if (current) return *current;
    const auto ink = shape.kind == Kind::icon ? design::default_icon_color(doc, index, appearance) :
                                               appearance.colors().text;
    return opaque_argb(ink);
}

std::uint32_t Window::selection_neon_color(std::span<const int> indices) {
    const auto& target = primary_neon_shape(indices);
    if (target.neon && target.neon->color) return *target.neon->color;
    return canvasResources.neon_color(target, opaque_argb(appearance.colors().text));
}

const Shape& Window::primary_neon_shape(std::span<const int> indices) const {
    const auto& shape = doc.shapes[selected];
    if (design::supports_neon(shape.kind)) return shape;
    const auto found = std::ranges::find_if(indices, [&](int i) { return design::supports_neon(doc.shapes[i].kind); });
    return doc.shapes[*found];
}

void Window::apply_style(std::span<const int> indices, const design::StylePatch& patch) {
    BatchUndo before;
    for (const int index : indices) {
        auto& shape = doc.shapes[index];
        auto updated = shape;
        if (!design::apply_style(updated, patch)) continue;
        before.insert.emplace_back(index, std::move(shape));
        before.erase.push_back(index);
        shape = std::move(updated);
    }
    if (before.erase.empty()) return;
    remember(std::move(before), selected, additional);
    update();
}

bool Window::copy_selection() {
    if (selected < 0) return false;
    const auto indices = design::expand_groups(doc, selection_indices());
    auto fragment = design::selection_fragment(doc, indices);
    fragment.coordinates = doc.coordinates;
    const auto json = design::json(fragment);
    if (json.size() > design::maxFileBytes) {
        update(L"선택한 도형의 JSON이 너무 큽니다.");
        return false;
    }
    const bool copied = design::copy_design_selection(hwnd, doc, indices, json, canvasResources, theme);
    update(copied ? L"선택한 도형을 복사했습니다." : L"클립보드를 사용할 수 없습니다.");
    return copied;
}

bool Window::paste_selection() {
    if (doc.shapes.size() >= design::maxShapes) {
        update(L"붙여넣을 도형이 문서의 도형 수 제한을 넘습니다.");
        return false;
    }
    bool raster{};
    design::ClipboardImageLimit limit{};
    auto fragment = design::read_design_clipboard(hwnd, raster, &limit, design::maxShapes - doc.shapes.size());
    if (fragment.shapes.empty()) {
        update(limit == design::ClipboardImageLimit::count ? L"복사한 파일 수가 붙여넣기 제한을 넘습니다." :
               limit == design::ClipboardImageLimit::size ? L"복사한 이미지 파일의 합계가 문서 용량 제한을 넘습니다." :
               L"클립보드에 붙여넣을 FW3 Design 도형이나 지원되는 이미지가 없습니다.");
        return false;
    }
    if (fragment.shapes.size() > design::maxShapes - doc.shapes.size()) {
        update(L"붙여넣을 도형이 문서의 도형 수 제한을 넘습니다.");
        return false;
    }
    if (!design::image_fill_fits(doc, {}, {}, fragment.shapes)) {
        update(L"붙여넣을 이미지가 문서의 용량 제한을 넘습니다.");
        return false;
    }
    if (raster) {
        RECT area{};
        GetClientRect(canvas, &area);
        const auto s = view_scale();
        const auto availableW = std::max(2., area.right / s * .8);
        const auto availableH = std::max(2., area.bottom / s * .8);
        const auto count = fragment.shapes.size();
        const auto columns = static_cast<std::size_t>(std::ceil(std::sqrt(static_cast<double>(count))));
        const auto rows = (count + columns - 1) / columns;
        const auto cellW = availableW / static_cast<double>(columns), cellH = availableH / static_cast<double>(rows);
        const auto padding = count > 1 ? .9 : 1.;
        const Point origin{area.right / (2 * s) - offset.x - availableW / 2,
                           area.bottom / (2 * s) - offset.y - availableH / 2};
        for (std::size_t i = 0; i < count; ++i) {
            auto& shape = fragment.shapes[i];
            const auto b = design::bounds(shape);
            const auto factor = std::min({1., cellW * padding / b.right, cellH * padding / b.bottom});
            const Point size{std::max(1., b.right * factor), std::max(1., b.bottom * factor)};
            const Point center{origin.x + (static_cast<double>(i % columns) + .5) * cellW,
                               origin.y + (static_cast<double>(i / columns) + .5) * cellH};
            if (!design::set_bounds(shape, {center.x - size.x / 2, center.y - size.y / 2}, size)) {
                update(L"이미지를 배치할 위치가 편집 가능한 범위를 벗어납니다.");
                return false;
            }
        }
    } else {
        auto shifted = fragment.shapes;
        for (auto& shape : shifted) design::move(shape, {16, 16});
        if (std::ranges::all_of(shifted, design::valid)) fragment.shapes.swap(shifted);
    }
    append_shapes(std::move(fragment.shapes));
    return true;
}

void Window::duplicate_selection() {
    if (selected < 0) return;
    const auto indices = design::expand_groups(doc, selection_indices());
    if (std::ranges::any_of(indices, [&](int i) { return doc.shapes[i].locked; })) return;
    if (indices.size() > design::maxShapes - doc.shapes.size()) {
        update(L"복제할 도형이 문서의 도형 수 제한을 넘습니다.");
        return;
    }
    auto copies = design::duplicate_shapes(doc, indices, {16, 16});
    if (copies.empty()) copies = design::duplicate_shapes(doc, indices, {});
    append_shapes(std::move(copies));
}

void Window::remove_selection() {
    if (selected < 0) return;
    const auto indices = design::expand_groups(doc, selection_indices());
    if (std::ranges::any_of(indices, [&](int i) { return doc.shapes[i].locked; })) return;
    design::sync_connector_positions(doc);
    if (indices.size() == 1) {
        remember(ShapeUndo{ShapeAction::removed, selected, doc.shapes[selected]}, selected);
        doc.shapes.erase(doc.shapes.begin() + selected);
    } else {
        BatchUndo previous;
        previous.insert.reserve(indices.size());
        for (const int index : indices) previous.insert.emplace_back(index, doc.shapes[index]);
        remember(std::move(previous), selected, additional);
        for (auto i = indices.rbegin(); i != indices.rend(); ++i) doc.shapes.erase(doc.shapes.begin() + *i);
    }
    selected = -1;
    additional.clear();
    hovered = -1;
    update();
}

std::vector<int> Window::selection_order() const {
    auto indices = additional;
    if (selected >= 0) indices.push_back(selected);
    return indices;
}

std::vector<int> Window::selection_indices() const {
    auto indices = selection_order();
    std::ranges::sort(indices);
    return indices;
}

void Window::select_shapes(Command action) {
    if (doc.shapes.empty()) return;
    floatingDismissed = false;
    const int count = static_cast<int>(doc.shapes.size());
    additional.clear();
    if (action == selectAll) {
        selected = -1;
        for (int i = 0; i < count; ++i) {
            if (doc.shapes[i].locked) continue;
            if (selected >= 0) additional.push_back(selected);
            selected = i;
        }
    } else {
        const int step = action == selectNext ? -1 : 1;
        int candidate = selected < 0 ? (step < 0 ? 0 : count - 1) : selected;
        selected = -1;
        for (int i = 0; i < count; ++i) {
            candidate = (candidate + count + step) % count;
            if (!doc.shapes[candidate].locked) { selected = candidate; break; }
        }
    }
    SetFocus(canvas);
    update();
    resume_floating_option();
}

bool Window::selected_locked() const {
    return selected >= 0 && (doc.shapes[selected].locked ||
        std::ranges::any_of(additional, [&](int i) { return doc.shapes[i].locked; }));
}

void Window::toggle_selection_lock(int badge) {
    if (badge < 0 && selected < 0) return;
    const bool lock = badge < 0 && !selected_locked();
    auto indices = badge >= 0 ? design::expand_groups(doc, std::span{&badge, 1})
                              : design::expand_groups(doc, selection_indices());
    std::vector<Shape> shapes;
    shapes.reserve(indices.size());
    for (const int index : indices) shapes.emplace_back(doc.shapes[index]).locked = lock;
    replace_selection(indices, std::move(shapes));
    if (lock) {
        selected = -1;
        additional.clear();
    } else if (badge >= 0) {
        selected = badge;
        std::erase(indices, badge);
        additional = std::move(indices);
    }
    hovered = -1;
    SetFocus(canvas);
    update(lock ? L"객체를 잠갔습니다. 자물쇠를 클릭하거나 객체를 오른쪽 클릭해 잠금을 풀 수 있습니다." : L"객체 잠금을 풀었습니다.");
}

bool Window::nudge(Command action, bool extend) {
    if (selected < 0) return false;
    constexpr Point directions[]{{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    const auto delta = directions[(action - nudgeLeft) % 4];
    const double step = action >= nudgeLeftFast ? 10 : 1;
    const auto indices = selection_indices();
    const Point displacement{delta.x * step, delta.y * step};
    for (const int index : indices) {
        auto moved = doc.shapes[index];
        design::move(moved, displacement);
        if (!design::valid(moved)) return false;
    }
    if (!extend || !history.extend_last()) {
        MoveUndo previous;
        previous.points.reserve(indices.size());
        for (const int index : indices) previous.points.emplace_back(index, doc.shapes[index].points);
        remember(std::move(previous), selected, additional);
    }
    for (const int index : indices) design::move(doc.shapes[index], displacement);
    update();
    return true;
}

void Window::toggle_selection(int index) {
    if (index == selected) {
        selected = additional.empty() ? -1 : additional.back();
        if (!additional.empty()) additional.pop_back();
    } else if (const auto old = std::ranges::find(additional, index); old != additional.end()) {
        additional.erase(old);
    } else {
        if (selected >= 0) additional.push_back(selected);
        selected = index;
    }
}

void Window::merge_selected() {
    const auto indices = selection_indices();
    if (indices.size() < 2) return;
    BatchUndo previous;
    for (const int index : indices) previous.insert.emplace_back(index, doc.shapes[index]);
    const int merged = indices.back() - static_cast<int>(indices.size()) + 1;
    previous.erase.push_back(merged);
    switch (design::merge_shapes(doc, indices)) {
    case design::MergeResult::unsupported:
        update(L"잠기지 않은 삼각형, 사각형, 원·타원 또는 이미 합친 도형을 선택하세요.");
        return;
    case design::MergeResult::disconnected:
        update(L"서로 겹치거나 꼭짓점이 맞닿아 이어진 도형을 선택하세요. 구멍을 내려면 내부 도형이 바깥 도형 안에 들어가야 합니다.");
        return;
    case design::MergeResult::geometryError:
        update(L"선택한 도형의 외곽선을 만들 수 없습니다.");
        return;
    case design::MergeResult::success: break;
    }
    remember(std::move(previous), selected, additional);
    selected = merged;
    additional.clear();
    hovered = -1;
    SetFocus(canvas);
    update(L"선택한 도형을 하나로 합쳤습니다.");
}

bool Window::confirm_changes() {
    if (!history.dirty()) return true;
    const auto answer = MessageBoxW(hwnd, (L"‘" + title() + L"’의 변경 내용을 저장할까요?").c_str(), L"FW3 Design",
                                    MB_YESNOCANCEL | MB_ICONQUESTION);
    return answer == IDNO || (answer == IDYES && save_file(false));
}

int Window::find_tab(const fs::path& path) const {
    for (int i = 0; i < static_cast<int>(documents.size()); ++i) {
        const auto& existing = i == activeTab ? docPath : documents[i].docPath;
        std::error_code error;
        if (!existing.empty() && (existing == path || fs::equivalent(existing, path, error))) return i;
    }
    return -1;
}

void Window::open_file(const fs::path& source) {
    std::error_code error;
    const auto path = fs::absolute(source, error);
    if (const int existing = find_tab(path); existing >= 0) {
        activate_tab(existing);
        return;
    }
    DocumentTab tab;
    design::FileRevision revision;
    if (error || !design::load(path, tab.doc, &revision)) {
        ui::show_save_error(hwnd, (L"FW3 Design 문서를 열 수 없습니다.\n" + source.wstring()).c_str());
        return;
    }
    tab.docPath = path;
    tab.docRevision = revision;
    if (tab.doc.guides) {
        tab.horizontalGap = tab.doc.guides->horizontalGap;
        tab.verticalGap = tab.doc.guides->verticalGap;
    }
    add_tab(std::move(tab));
}

void Window::drop_file(HDROP drop) {
    const auto count = DragQueryFileW(drop, UINT_MAX, nullptr, 0);
    for (UINT i = 0; i < count; ++i) {
        const auto length = DragQueryFileW(drop, i, nullptr, 0);
        std::wstring path(length + 1, L'\0');
        path.resize(DragQueryFileW(drop, i, path.data(), length + 1));
        if (!path.empty()) open_file(path);
    }
    DragFinish(drop);
}

void Window::choose_file() {
    winrt::com_ptr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(dialog.put())))) return;
    dialog->SetFileTypes(ARRAYSIZE(files), files);
    dialog->SetOptions(FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_FILEMUSTEXIST | FOS_NOCHANGEDIR | FOS_ALLOWMULTISELECT);
    if (FAILED(dialog->Show(hwnd))) return;
    winrt::com_ptr<IShellItemArray> items;
    DWORD count{};
    if (FAILED(dialog->GetResults(items.put())) || FAILED(items->GetCount(&count))) return;
    for (DWORD i = 0; i < count; ++i) {
        winrt::com_ptr<IShellItem> item;
        PWSTR path = nullptr;
        if (FAILED(items->GetItemAt(i, item.put())) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) continue;
        const fs::path file(path);
        CoTaskMemFree(path);
        open_file(file);
    }
}

std::shared_ptr<const design::ShapeImage> Window::pick_shape_image() {
    const auto source = pick_image_path(hwnd,L"도형에 넣을 이미지 선택");
    if (source.empty()) return {};
    auto image = design::load_shape_image(source);
    if (!image) {
        constexpr auto message = L"24 MiB 이하의 PNG, JPEG, BMP, GIF 또는 TIFF 이미지를 선택하세요.";
        if (floatingBody) SetDlgItemTextW(floatingBody, IDC_ERROR, message);
        else update(message);
    }
    return image;
}

bool Window::choose_pattern() {
    auto indices = selection_indices();
    std::erase_if(indices, [&](int i) { return !design::has_fill(doc.shapes[i].kind); });
    if (indices.empty() || selected_locked()) {
        update(L"패턴을 채울 수 있는 잠기지 않은 도형을 선택하세요.", false);
        return false;
    }
    const auto& shape = doc.shapes[design::has_fill(doc.shapes[selected].kind) ? selected : indices.front()];
    const auto base = selection_color(indices, true);
    auto pattern = shape.pattern.value_or(design::FillPattern{});
    if (!shape.pattern && ((base >> 8) & 255) < 100 && (base >> 24) > 128) pattern.color = 0xffeeeeee;
    PatternDialog dlg{ui::DialogAppearance(theme, IDC_ERROR), theme, pattern, base};
    const auto action = DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_PATTERN), hwnd, pattern_proc,
                                        reinterpret_cast<LPARAM>(&dlg));
    design::StylePatch patch;
    if (action == IDOK) patch.pattern.emplace(dlg.pattern);
    else if (action == IDC_CLEAR) patch.pattern.emplace(std::nullopt);
    else return false;
    apply_style(indices, patch);
    return true;
}

void Window::choose_image_fill() {
    if (!floating_option_available(imageFillMenu)) return;
    const auto menu = CreatePopupMenu();
    if (!menu) return;
    const auto indices = selection_indices();
    const bool hasImage = std::ranges::any_of(indices, [&](int i) { return bool(doc.shapes[i].image); });
    AppendMenuW(menu, MF_STRING, patternFill, shortcut_label(L"패턴 채우기…", patternFill).c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, insertShapeImage, L"이미지 넣기 또는 바꾸기");
    AppendMenuW(menu, MF_STRING | (hasImage ? 0 : MF_GRAYED), clearShapeImage, L"이미지 제거");
    const auto control = button(imageFillMenu);
    RECT anchor{};
    GetWindowRect(control, &anchor);
    const auto choice = ui::track_popup_menu(appearance, menu, TPM_RETURNCMD | TPM_LEFTALIGN, anchor.left, anchor.bottom,
        hwnd, {{insertShapeImage, Icon::imageInsert}, {clearShapeImage, Icon::remove}}, control);
    DestroyMenu(menu);
    if (choice == patternFill) choose_pattern();
    else if (choice) change_image_fill(choice == clearShapeImage);
}

void Window::change_image_fill(bool clear) {
    auto indices = selection_indices();
    std::erase_if(indices, [&](int i) { return !design::has_fill(doc.shapes[i].kind); });
    if (indices.empty()) return;
    auto image = clear ? nullptr : pick_shape_image();
    if (!clear && !image) return;
    if (!design::image_fill_fits(doc, indices, image)) {
        update(L"문서에 더 넣을 이미지 공간이 부족합니다.");
        return;
    }
    design::StylePatch patch;
    patch.image.emplace(std::move(image));
    apply_style(indices, patch);
}

bool Window::save_file(bool as, bool saveCopy) {
    auto path = docPath;
    design::SaveOptions options;
    if (as || path.empty()) {
        ui::SaveSelection selection;
        const ui::SaveDialogConfig config{saveFormats, nullptr};
        const auto folder = path.empty() ? fs::path{} : path.parent_path();
        auto filename = path.empty() ? std::wstring(L"디자인") : path.stem().wstring();
        if (saveCopy) filename += L" - 복사본";
        const auto result = ui::choose_save_file(hwnd, config, folder, filename.c_str(), selection);
        if (result == S_FALSE) return false;
        if (FAILED(result)) {
            ui::show_save_error(hwnd, L"저장할 파일을 선택할 수 없습니다.");
            return false;
        }
        path = selection.path;
        if (const int existing = find_tab(path); existing >= 0 && existing != activeTab) {
            ui::show_save_error(hwnd, L"다른 탭에서 열린 파일입니다. 다른 이름을 선택하세요.");
            return false;
        }
        options.replace = selection.replace;
    } else options.expected = docRevision;
    design::FileRevision revision;
    switch (design::save_with_options(path, doc, options, &revision)) {
    case design::SaveResult::saved: break;
    case design::SaveResult::conflict:
        if (MessageBoxW(hwnd, L"파일이 다른 곳에서 변경되었거나 이동되었습니다. 현재 편집 내용을 다른 이름으로 저장할까요?",
                        L"FW3 Design", MB_YESNO | MB_ICONWARNING) == IDYES)
            return save_file(true, true);
        return false;
    case design::SaveResult::busy:
        ui::show_save_error(hwnd, L"다른 창에서 이 파일을 저장 중입니다. 잠시 뒤 다시 저장하세요.");
        return false;
    case design::SaveResult::failed:
        ui::show_save_error(hwnd, L"디자인 파일을 저장할 수 없습니다.");
        return false;
    }
    docPath = std::move(path);
    docRevision = revision;
    history.mark_saved();
    update(L"FW3 Design 문서를 저장했습니다.");
    return true;
}

void Window::command(Command action, HWND source, KeyPress key) {
    if (windowedPlacement && action != fullscreenView) return;
    if (selected_locked() &&
        (uses_floating_options(action) || (action >= alignLeft && action <= boardBottom) ||
         (action >= nudgeLeft && action <= nudgeDownFast) || (action >= taller && action <= wider) ||
         (action >= rotateFineLeft && action <= flipVertical) || (action >= rotateRight && action <= rotateLeft) ||
         (action >= stackFront && action <= stackBack) || action == erase || action == duplicateSelection ||
         action == cutShape || action == transform || action == rightTriangle || action == rectangle ||
         action == resetShape || action == mergeSelection || action == setGuides || action == arrangeMenu ||
         action == freeRotate || action == rotateMenu || action == groupObjects || action == ungroupComponent ||
         action == imageFillMenu || action == insertShapeImage || action == clearShapeImage)) return;
    const bool extend = key == KeyPress::repeat && heldGeometryEdit == action && drag == Drag::none && !floatingOption;
    heldGeometryEdit.reset();
    if (drag != Drag::none) end_drag(false);
    if (floatingPane && uses_floating_options(action)) {
        if (floating_option_available(action)) {
            floatingDismissed = false;
            toggle_floating_option(action);
        }
        return;
    }
    if (action == selectAll || action == selectNext || action == selectPrevious || action == layerList) {
        suspend_floating_option();
        layout_floating();
    } else {
        suspendedFloatingOption.reset();
    }
    if (floatingOption) {
        close_floating_option();
        layout_floating();
    }
    if (action == toggleHorizontalGuides || action == toggleVerticalGuides) {
        const bool horizontal = action == toggleHorizontalGuides;
        auto& visible = horizontal ? guideVisibility.horizontal : guideVisibility.vertical;
        visible = !visible;
        if (!settingsFolder.empty())
            WritePrivateProfileStringW(L"View", horizontal ? L"HorizontalGuides" : L"VerticalGuides",
                                       visible ? L"1" : L"0", (settingsFolder / L"settings.ini").c_str());
        update(horizontal ? (visible ? L"가로 가이드 표시" : L"가로 가이드 숨김")
                          : (visible ? L"세로 가이드 표시" : L"세로 가이드 숨김"));
        return;
    }
    if (action >= insertComponent && static_cast<std::size_t>(action - insertComponent) < design::component_catalog().size()) {
        insert_component(static_cast<design::Component>(action - insertComponent));
        return;
    }
    switch (action) {
    case findCommand: choose_command(); break;
    case toggleInspector:
        inspectorWanted=!inspectorWanted;
        if (!settingsFolder.empty()) WritePrivateProfileStringW(L"View",L"Inspector",inspectorWanted?L"1":L"0",
            (settingsFolder/L"settings.ini").c_str());
        layout();
        update(inspectorWanted && !inspectorVisible?L"창을 넓히면 속성 패널이 표시됩니다.":nullptr,false);
        break;
    case toggleLockIndicators:
        showLockIndicators = !showLockIndicators;
        if (!settingsFolder.empty())
            WritePrivateProfileStringW(L"View", L"LockIndicators", showLockIndicators ? L"1" : L"0",
                                       (settingsFolder / L"settings.ini").c_str());
        update(showLockIndicators ? L"자물쇠 표시" : L"자물쇠 숨김", false);
        break;
    case open: choose_file(); break;
    case save: case saveAs: (void)save_file(action == saveAs); break;
    case insertLine: case insertTriangle: case insertSquare: case insertCircle:
        connectorTool = false;
        magnetPreview = -1;
        insert(static_cast<Kind>(action - insertLine)); break;
    case designTools: {
        if (selected<0) { update(L"도형을 먼저 선택하세요.",false); break; }
        close_floating_option();
        ToolsDialog panel{ui::DialogAppearance(theme,IDC_ERROR),doc,selection_order()};
        if (DialogBoxParamW(instance,MAKEINTRESOURCEW(IDD_TOOLS),hwnd,tools_proc,reinterpret_cast<LPARAM>(&panel))==IDOK) {
            remember(std::move(panel.before),selected,additional);
            selected=panel.ids.back(); panel.ids.pop_back();
            additional=std::move(panel.ids);
            hovered=-1;
            selectedBend.reset();
            update();
        }
        break;
    }
    case insertVectorText: {
        RECT area{};
        GetClientRect(canvas, &area);
        const double cx = area.right / (2 * view_scale()) - offset.x;
        const double cy = area.bottom / (2 * view_scale()) - offset.y;
        const double halfWidth = area.right * .4 / view_scale();
        const auto members = design::expand_groups(doc, selection_indices());
        const bool convert = !selected_locked() && std::ranges::any_of(members,[&](int i){return !doc.shapes[i].text.empty();});
        VectorTextDialog dialog{ui::DialogAppearance(theme,IDC_ERROR), {cx-halfWidth, cy-15, cx+halfWidth, cy+15}, convert};
        const auto result = DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_VECTOR_TEXT), hwnd, vector_text_proc,
                                            reinterpret_cast<LPARAM>(&dialog));
        if (result == IDC_VECTOR_CONVERT) run_console(L"tv");
        else if (result == IDOK && !dialog.preview.shapes.empty()) {
            connectorTool = false;
            magnetPreview = -1;
            append_shape(std::move(dialog.preview.shapes.front()));
        }
        break;
    }
    case insertConnector:
        connectorTool = !connectorTool;
        magnetPreview = -1;
        SetFocus(canvas);
        update(connectorTool ? L"화살표를 그리려면 캔버스에서 끄세요. 표시된 자석점에 끝을 놓으면 연결됩니다." : nullptr);
        break;
    case objects: choose_object(); break;
    case componentMenu: choose_component(); break;
    case designLibrary: {
        LibraryDialog library{ui::DialogAppearance(theme), doc, selection_indices()};
        if (DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_DESIGN_LIBRARY), hwnd, library_proc,
                            reinterpret_cast<LPARAM>(&library)) != IDOK) break;
        auto& item = library.preview;
        RECT area{};
        GetClientRect(canvas, &area);
        const Point center{area.right / (2*view_scale()) - offset.x, area.bottom / (2*view_scale()) - offset.y};
        if (!design::position_item(item, center) || !design::image_fill_fits(doc, {}, {}, item.shapes)) {
            update(L"삽입 위치 또는 이미지 용량이 문서 제한을 벗어납니다.");
            break;
        }
        append_shapes(std::move(item.shapes));
        break;
    }
    case ungroupComponent: ungroup_components(); break;
    case groupObjects: group_objects(); break;
    case fullscreenView: toggle_fullscreen(); break;
    case handoffMenu: choose_handoff(); break;
    case editArtboard: choose_artboard(); break;
    case editArtboardColor: choose_artboard_color(); break;
    case arrangeMenu: choose_arrangement(source); break;
    case arrangeBearing: run_console(L"br"); break;
    case arrangeTread: run_console(L"bt"); break;
    case arrangeNotches: run_console(L"bt n"); break;
    case layerList: choose_layer(); break;
    case alignLeft: case alignCenter: case alignRight: case alignTop: case alignMiddle: case alignBottom:
    case distributeX: case distributeY: case boardLeft: case boardCenter: case boardRight:
    case boardTop: case boardMiddle: case boardBottom: arrange_selection(action); break;
    case stackFront: case stackForward: case stackBackward: case stackBack: stack_selection(action); break;
    case savePreview: case savePdf: save_preview_file(action == savePdf); break;
    case printObjects: case printBoard: print_document(action == printObjects); break;
    case insertIcon:
        if (const auto icon = design::pick_icon(instance, hwnd, theme))
            append_shape(design::make_icon(*icon, insertion_point()));
        break;
    case insertButton: case insertField: case insertCard: case insertBadge: case insertHeading: case insertDivider:
        append_shape(design::make_ui_object(static_cast<design::UiObject>(action - insertButton), insertion_point())); break;
    case editObject:
        if (selected >= 0 && additional.empty() && doc.shapes[selected].connector) {
            floatingDismissed = false;
            toggle_floating_option(editObject);
        } else annotate(false);
        break;
    case editIntent: annotate(true); break;
    case fitView: fit_view(); break;
    case selectAll: case selectNext: case selectPrevious: select_shapes(action); break;
    case nudgeLeft: case nudgeRight: case nudgeUp: case nudgeDown:
    case nudgeLeftFast: case nudgeRightFast: case nudgeUpFast: case nudgeDownFast:
        if (nudge(action, extend) && key != KeyPress::none) heldGeometryEdit = action;
        break;
    case transform: choose_transform(); break;
    case rotateMenu: choose_rotation(source); break;
    case freeRotate:
        if (selected >= 0) {
            floatingDismissed = false;
            toggle_floating_option(rotateMenu);
        }
        break;
    case rotateRight: case rotateHalf: case rotateLeft: case flipHorizontal: case flipVertical:
    case rotateFineLeft: case rotateFineRight:
        orient_selection(action);
        break;
    case strokeWidth: choose_stroke_width(); break;
    case rightTriangle: case rectangle: case resetShape: convert(action); break;
    case roundCorners: options(false); break;
    case setGuides: options(true); break;
    case mergeSelection: merge_selected(); break;
    case selectFill: case selectStroke: choose_color(action); break;
    case imageFillMenu: choose_image_fill(); break;
    case patternFill: choose_pattern(); break;
    case insertShapeImage: case clearShapeImage: change_image_fill(action == clearShapeImage); break;
    case copyJson: case copyPrompt: {
        if (action == copyPrompt && doc.shapes.empty() && !doc.artboard) {
            update(L"먼저 전달할 객체를 배치하거나 아트보드를 설정하세요.");
            break;
        }
        const auto contents = action == copyPrompt ? design::handoff_prompt(doc) : design::json(doc);
        const auto copied = ui::copy_text(hwnd, winrt::to_hstring(contents));
        update(!copied ? L"클립보드를 사용할 수 없습니다." : action == copyPrompt
            ? L"LLM 프롬프트를 클립보드에 복사했습니다." : L"디자인 JSON을 클립보드에 복사했습니다.");
        break;
    }
    case settings: choose_settings(); break;
    case showHelp: {
        ui::DialogAppearance dialog(theme);
        DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_HELP), hwnd, help_proc, reinterpret_cast<LPARAM>(&dialog));
        focus_console();
        break;
    }
    case shortcutSettings: choose_shortcuts(); break;
    case toggleConsole: toggle_console(); break;
    case guideTransparency: choose_guide_transparency(); break;
    case multiLime: case multiCyan: case multiYellow: case multiPink:
        multiSelectionColor = static_cast<unsigned>(action - multiLime);
        if (!settingsFolder.empty())
            WritePrivateProfileStringW(L"View", L"MultiSelectionColor", std::to_wstring(multiSelectionColor).c_str(),
                                       (settingsFolder / L"settings.ini").c_str());
        update();
        break;
    case absoluteCoordinates: case normalizedCoordinates: {
        const auto mode = action == absoluteCoordinates ? CoordinateMode::absolute : CoordinateMode::normalized;
        if (mode != doc.coordinates) {
            remember(doc.coordinates, selected, additional);
            doc.coordinates = mode;
            update(mode == CoordinateMode::normalized ? L"JSON 좌표: 비율 (0~1)" : L"JSON 좌표: 절대 (DIP)");
        }
        break;
    }
    case light: case dark:
        theme = action == dark ? ui::Theme::dark : ui::Theme::light;
        if (!settingsFolder.empty())
            WritePrivateProfileStringW(L"Window", L"Dark", action == dark ? L"1" : L"0", (settingsFolder / L"settings.ini").c_str());
        apply_theme(appearance.dpi());
        break;
    case erase:
        if (selectedBend) {
            auto& arrow = doc.shapes[selected];
            const auto before = arrow;
            if (!design::remove_connector_bend(arrow, design::ConnectorTargets(doc), selectedBend->vertex)) {
                update(L"두 연결점을 직각으로 이으려면 꺾임이 하나 이상 필요합니다.", false);
                break;
            }
            remember(ShapeUndo{ShapeAction::edited, selected, before}, selected);
            update(L"선택한 꺾임점을 삭제했습니다.");
        } else remove_selection();
        break;
    case duplicateSelection: duplicate_selection(); break;
    case toggleObjectLock: toggle_selection_lock(); break;
    case dismissFloating:
        floatingDismissed = true;
        layout_floating();
        break;
    case copyShape: (void)copy_selection(); break;
    case cutShape: if (copy_selection()) remove_selection(); break;
    case pasteShape: paste_selection(); break;
    case showHistory: choose_history(); break;
    case undo: case redo: step_history(action == redo); break;
    case taller: case shorter: case narrower: case wider:
        if (transform_selection(action, extend) && key != KeyPress::none) heldGeometryEdit = action;
        break;
    case zoomOutButton: case zoomResetButton: case zoomInButton: {
        RECT area{};
        GetClientRect(canvas, &area);
        const double factor = action == zoomResetButton ? 1.0
                            : action == zoomOutButton ? zoom / wheelZoom : zoom * wheelZoom;
        zoom_to(factor, {area.right / 2, area.bottom / 2});
        break;
    }
    case newDoc: new_document(); break;
    case closeTab: close_tab(activeTab); break;
    case nextTab: case previousTab: {
        const int count = static_cast<int>(documents.size());
        if (count > 1) activate_tab((activeTab + (action == nextTab ? 1 : count - 1)) % count);
        break;
    }
    default: break;
    }
}

double Window::view_scale() const { return appearance.dpi() * zoom / ui::baseDpi; }

void Window::size_fullscreen() {
    MONITORINFO monitor{sizeof(monitor)};
    if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) return;
    const auto& rect = monitor.rcMonitor;
    SetWindowPos(hwnd, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                 SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
}

void Window::toggle_fullscreen() {
    if (!windowedPlacement) {
        WINDOWPLACEMENT placement{sizeof(placement)};
        if (!GetWindowPlacement(hwnd, &placement)) return;
        windowedStyle = GetWindowLongPtrW(hwnd, GWL_STYLE);
        windowedPlacement = placement;
        SetFocus(canvas);
        toolbar.place({}, {});
        ShowWindow(floatingPane, SW_HIDE);
        for (const auto control : buttons) ShowWindow(control, SW_HIDE);
        if (inspector) ShowWindow(inspector,SW_HIDE);
        ShowWindow(status, SW_HIDE);
        ShowWindow(tabs.window(), SW_HIDE);
        SetWindowLongPtrW(hwnd, GWL_STYLE, windowedStyle & ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW | WS_MAXIMIZE));
        size_fullscreen();
    } else {
        const auto placement = *windowedPlacement;
        windowedPlacement.reset();
        SetWindowLongPtrW(hwnd, GWL_STYLE, windowedStyle);
        SetWindowPlacement(hwnd, &placement);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        for (const auto control : buttons) ShowWindow(control, SW_SHOWNA);
        ShowWindow(status, SW_SHOWNA);
        ShowWindow(tabs.window(), SW_SHOWNA);
        floatingBounds = {};
        SetFocus(canvas);
    }
    layout();
    InvalidateRect(hwnd, nullptr, FALSE);
    invalidate_canvas();
}

bool Window::fullscreen_key(const MSG& msg) {
    if (msg.message == WM_KEYDOWN &&
        (msg.wParam == VK_F11 || (windowedPlacement && msg.wParam == VK_ESCAPE))) {
        if ((msg.lParam & (1L << 30)) == 0)
            command(fullscreenView);
        return true;
    }
    if (!windowedPlacement || (msg.message != WM_KEYDOWN && msg.message != WM_SYSKEYDOWN)) return false;
    if ((msg.lParam & (1L << 30)) == 0) {
        auto key = msg;
        shortcuts.translate(hwnd, key);
    }
    return true;
}

Point Window::at(LPARAM lp) const {
    const double scale = view_scale();
    return {GET_X_LPARAM(lp) / scale - offset.x, GET_Y_LPARAM(lp) / scale - offset.y};
}

void Window::wheel(WPARAM wp, LPARAM lp) {
    if (drag != Drag::none) return;
    POINT pivot{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    ScreenToClient(canvas, &pivot);
    RECT area{};
    GetClientRect(canvas, &area);
    if (!PtInRect(&area, pivot)) return;
    const double steps = static_cast<double>(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA;
    zoom_to(zoom * std::pow(wheelZoom, steps), pivot);
}

void Window::zoom_to(double factor, POINT pivot) {
    const double next = std::clamp(factor, std::min(minZoom, zoom), maxZoom);
    if (next == zoom) return;
    boardFitted=false;
    const double before = view_scale();
    zoom = next;
    const double after = view_scale();
    offset.x += pivot.x / after - pivot.x / before;
    offset.y += pivot.y / after - pivot.y / before;
    viewChange = design::CanvasNavigation::ViewChange::zoom;
    update_zoom_controls();
    layout_floating();
    InvalidateRect(canvas, nullptr, FALSE);
}

void Window::fit_view(bool sceneChanged) {
    if (!fit_geometry()) return;
    if (!sceneChanged) viewChange = design::CanvasNavigation::ViewChange::zoom;
    update(nullptr, sceneChanged);
}
bool Window::fit_geometry() {
    const auto b = doc.artboard ? doc.artboard : design::content_bounds(doc);
    boardFitted=doc.artboard.has_value();
    if (!b) return false;
    RECT area{};
    GetClientRect(canvas, &area);
    if (area.right <= 0 || area.bottom <= 0) return false;
    const auto dpiScale = appearance.dpi() / static_cast<double>(ui::baseDpi);
    const double padding = appearance.px(24);
    const double width = std::max(1.0, area.right - 2 * padding) / dpiScale;
    const double height = std::max(1.0, area.bottom - 2 * padding) / dpiScale;
    zoom = std::min({1.0, width / std::max(1.0, b->right - b->left), height / std::max(1.0, b->bottom - b->top)});
    offset = {area.right / (2 * view_scale()) - (b->left + b->right) / 2,
              area.bottom / (2 * view_scale()) - (b->top + b->bottom) / 2};
    hovered = -1;
    return true;
}

void Window::invalidate_canvas(const RECT* rect) {
    if (drag==Drag::none) spatial.clear();
    navigation.invalidate();
    viewChange = design::CanvasNavigation::ViewChange::immediate;
    InvalidateRect(canvas, rect, FALSE);
}

void Window::invalidate_shape(const Shape& shape, bool sceneChanged) {
    if (shape.connector || shape.connectionTarget) {
        if (sceneChanged) invalidate_canvas();
        else InvalidateRect(canvas, nullptr, FALSE);
        return;
    }
    const auto outlineAndGlow = shape.neon
        ? shape.neon->radius + design::visible_outline_width(shape) * (shape.strokeWidth ? .5 : 5.)
        : shape.stroke_dip(0) / 2.0;
    invalidate_bounds(design::bounds(shape), outlineAndGlow, sceneChanged);
}

void Window::invalidate_bounds(design::Bounds b, double margin, bool sceneChanged) {
    const auto scale = view_scale();
    const int bleed = appearance.px(10) + static_cast<int>(std::ceil(margin * scale));
    const RECT rect{static_cast<LONG>(std::floor((b.left + offset.x) * scale)) - bleed,
                    static_cast<LONG>(std::floor((b.top + offset.y) * scale)) - bleed,
                    static_cast<LONG>(std::ceil((b.right + offset.x) * scale)) + bleed,
                    static_cast<LONG>(std::ceil((b.bottom + offset.y) * scale)) + bleed};
    if (sceneChanged) invalidate_canvas(&rect);
    else InvalidateRect(canvas, &rect, FALSE);
}

int Window::hit_at(Point point, int ignored, bool insideOnly, bool includeLocked) {
    std::shared_ptr<const std::vector<design::ConnectorDrawing>> drawings;
    int nearbyConnector = -1;
    auto index=(ignored>=0 || drag==Drag::none)?drag_index():nullptr;
    const auto candidates=index?index->near_layers(doc.shapes,point,insideOnly?0:5/zoom+design::maxStrokeWidth/6.):std::span<const int>{};
    for (size_t n=index?candidates.size():doc.shapes.size();n>0;--n) {
        const int i=index?candidates[n-1]:static_cast<int>(n-1);
        if (i == ignored) continue;
        const auto& shape = doc.shapes[i];
        if (drag == Drag::groupScale && shape.component == doc.shapes[selected].component) continue;
        if (shape.locked && !includeLocked) continue;
        if (shape.connector) {
            if (insideOnly) continue;
            if (!drawings) drawings = canvasResources.connector_drawings(doc);
            const auto hit = design::hit_connector(shape, (*drawings)[i], point, zoom, nearbyConnector < 0);
            if (hit == design::ConnectorHit::stroke) return i;
            if (hit == design::ConnectorHit::nearby) nearbyConnector = i;
        } else if (design::hit_shape(shape, point, zoom, insideOnly)) return i;
    }
    return nearbyConnector;
}

bool Window::group_selected() const {
    if (selected < 0 || additional.empty() || selected_locked()) return false;
    const auto& group = doc.shapes[selected].component;
    return group && std::ranges::all_of(additional, [&](int i) { return doc.shapes[i].component == group; });
}

int Window::group_handle(Point p, bool center) const {
    if (connectorTool || !group_selected()) return -1;
    const auto grips = design::group_grips(status_bounds());
    int hit = -1;
    double radius = 6 / zoom;
    for (int i = 0; i < (center ? 9 : 8); ++i) {
        const double distance = std::hypot(p.x - grips[i].x, p.y - grips[i].y);
        if (distance <= radius) { hit = i; radius = distance; }
    }
    return hit;
}

int Window::hit_handle(const Shape& shape, Point point) const {
    int closest = -1;
    double best = HUGE_VAL;
    const auto consider = [&](int i, Point p) {
        const double dx = p.x - point.x, dy = p.y - point.y;
        const double distance = dx * dx + dy * dy;
        if (std::abs(dx) <= 6 / zoom && std::abs(dy) <= 6 / zoom && distance < best) {
            closest = i;
            best = distance;
        }
    };
    const auto route = shape.connector ? design::route_connector(shape, design::ConnectorTargets(doc)) : design::ConnectorRoute{};
    const auto count = shape.connector ? static_cast<int>(route.points.size()) : design::anchor_count(shape.kind);
    for (int i = 0; i < count; ++i) {
        consider(i, shape.connector ? (i == 0 ? route.points.front() : i == 1 ? route.points.back() : route.points[i - 1])
                                   : design::anchor(shape, i));
    }
    for (int i = 0; i < design::edge_grip_count(shape.kind); ++i)
        if (const auto grip = design::edge_grip(shape, i)) consider(count + i, grip->middle);
    return closest;
}

void Window::set_hover(int index) {
    if (index == hovered) return;
    if (hovered >= 0) invalidate_shape(doc.shapes[hovered], false);
    hovered = index;
    if (hovered >= 0) invalidate_shape(doc.shapes[hovered], false);
}

void Window::shift_hover(bool down) {
    if (shiftHeld == down) return;
    shiftHeld = down;
    if (drag != Drag::none || !canvas) return;
    if (group_selected()) InvalidateRect(canvas, nullptr, FALSE);
    if (hovered >= 0) invalidate_shape(doc.shapes[hovered], false);
    POINT cursor{};
    if (GetCursorPos(&cursor) && ScreenToClient(canvas, &cursor))
        hover_at(MAKELPARAM(cursor.x, cursor.y));
}

void Window::hover_at(LPARAM lp) {
    RECT area{};
    GetClientRect(canvas, &area);
    if (drag == Drag::groupScale) return; // The constrained grip, not the pointer, determines the hovered shape.
    if (drag == Drag::pan || drag == Drag::group || drag == Drag::marquee || drag == Drag::rotate ||
        !PtInRect(&area, {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)})) {
        set_hover(-1);
        return;
    }
    if (!trackingMouse) {
        TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, canvas, 0};
        trackingMouse = TrackMouseEvent(&tracking) != FALSE;
    }
    const auto point = at(lp);
    const bool showCenter = shiftHeld && drag == Drag::none && !connectorTool;
    const int hit = hit_at(point, drag == Drag::none ? -1 : selected, !showCenter);
    if (connectorTool || (drag == Drag::connector && handle < 2)) {
        const auto snap = design::nearest_magnet(doc, point, 10 / zoom);
        const int preview = snap ? snap->index : hit;
        if (preview != magnetPreview) {
            magnetPreview = preview;
            invalidate_canvas();
        }
    }
    set_hover(hit);
}

void Window::paint_magnets(HDC dc, Point viewOffset) const {
    const bool centerOnly = shiftHeld && drag == Drag::none && !connectorTool;
    if (!centerOnly && !connectorTool && drag != Drag::connector) return;
    const int index = centerOnly ? hovered : magnetPreview;
    if (centerOnly && group_selected()) {
        const auto p = design::group_grips(status_bounds()).back();
        const int x = static_cast<int>(std::lround((p.x + viewOffset.x) * view_scale()));
        const int y = static_cast<int>(std::lround((p.y + viewOffset.y) * view_scale()));
        const int r = appearance.px(4);
        ui::fill(dc, {x-r,y-r,x+r+1,y+r+1}, appearance.colors().focus);
        ui::fill(dc, {x-r+1,y-r+1,x+r,y+r}, appearance.colors().canvas);
        return;
    }
    if (index < 0 || static_cast<std::size_t>(index) >= doc.shapes.size()) return;
    const auto& shape = doc.shapes[index];
    if (!design::can_attach(shape.kind) || (centerOnly && shape.locked)) return;
    const auto scale = view_scale();
    const int radius = appearance.px(4);
    const auto brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    const auto previous = SetDCBrushColor(dc, appearance.colors().canvas);
    for (std::size_t i = 0; i < design::magnetKeys.size(); ++i) {
        if (centerOnly && static_cast<design::Magnet>(i) != design::Magnet::center) continue;
        const auto point = design::magnet_point(shape, static_cast<design::Magnet>(i));
        const auto x = static_cast<LONG>(std::lround((point.x + viewOffset.x) * scale));
        const auto y = static_cast<LONG>(std::lround((point.y + viewOffset.y) * scale));
        const RECT rect{x - radius, y - radius, x + radius + 1, y + radius + 1};
        SetDCBrushColor(dc, appearance.colors().canvas);
        FillRect(dc, &rect, brush);
        SetDCBrushColor(dc, appearance.colors().focus);
        FrameRect(dc, &rect, brush);
    }
    SetDCBrushColor(dc, previous);
}

void Window::place_connector_end(Shape& arrow, int end, Point point) {
    const auto magnet = design::nearest_magnet(doc, point, 10 / zoom);
    const auto guide = magnet ? std::nullopt : design::snap_to_guides(doc.guides, {}, point,
        design::DragAxis::free, 10 / zoom, doc.artboard);
    auto next = arrow;
    if (magnet) design::set_connector_end(next, end, point, &doc.shapes[magnet->index], magnet->magnet);
    else design::set_connector_end(next, end, guide.value_or(point));
    if (!design::valid(next)) return;
    arrow = std::move(next);
    snapped = magnet ? std::optional{magnet->point} : guide;
}

RECT Window::rotation_handle(Point viewOffset) const {
    if (!rotationPivot) return {};
    const auto scale = view_scale();
    const auto x = static_cast<LONG>(std::lround((rotationPivot->x + viewOffset.x) * scale));
    const auto y = static_cast<LONG>(std::lround((rotationPivot->y + viewOffset.y) * scale));
    const int radius = appearance.px(ui::metrics::toolbarButton) / 2;
    return {x - radius, y - radius, x + radius, y + radius};
}

void Window::paint_rotation_handle(HDC dc, Point viewOffset) const {
    if (!rotationPivot) return;
    const auto rect = rotation_handle(viewOffset);
    const auto brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    const auto previous = SetDCBrushColor(dc, appearance.colors().surface);
    FillRect(dc, &rect, brush);
    SetDCBrushColor(dc, appearance.colors().accent);
    FrameRect(dc, &rect, brush);
    const int icon = appearance.px(ui::metrics::commandIcon);
    ui::draw_tool_icon(dc, appearance, Icon::rotateRight, {(rect.left + rect.right - icon) / 2,
                        (rect.top + rect.bottom - icon) / 2}, appearance.colors().text);
    SetDCBrushColor(dc, previous);
}

void Window::begin_drag(LPARAM lp, bool pan, WPARAM keys) {
    spatial.clear();
    heldGeometryEdit.reset();
    if (drag != Drag::none) return;
    edgeTargets.reset();
    squareCorner.reset();
    if (selectedBend && !pan) {
        selectedBend.reset();
        invalidate_canvas();
    }
    SetFocus(canvas);
    start = at(lp);
    if (pan) {
        drag = Drag::pan;
        panOrigin = offset;
        set_hover(-1);
        layout_floating();
        SetCapture(canvas);
        InvalidateRect(canvas, nullptr, FALSE);
        return;
    }
    integerResize = (keys & (MK_SHIFT | MK_CONTROL)) == (MK_SHIFT | MK_CONTROL);
    lastResizePosition = lp;
    const int grip = group_handle(start, (keys & MK_SHIFT) != 0);
    if (grip >= 0) {
        suspend_floating_option();
        groupBounds = status_bounds();
        transformStart.clear();
        for (const int i : selection_indices()) transformStart.emplace_back(i, doc.shapes[i]);
        groupFactor = 1;
        scaleCentered = (keys & MK_SHIFT) != 0;
        handle = grip;
        drag = Drag::groupScale;
        set_hover(-1);
        layout_floating();
        SetCapture(canvas);
        return;
    }
    const int centerHit = (keys & MK_SHIFT) && !connectorTool && !group_selected() ? hit_at(start) : -1;
    const int centerIndex = centerHit >= 0 ? centerHit : (additional.empty() ? selected : -1);
    if ((keys & MK_SHIFT) && !connectorTool && centerIndex >= 0 &&
        !doc.shapes[centerIndex].locked && !doc.shapes[centerIndex].connector) {
        const auto b = design::bounds(doc.shapes[centerIndex]);
        const Point center{(b.left + b.right) / 2, (b.top + b.bottom) / 2};
        const double distance = std::hypot(start.x - center.x, start.y - center.y);
        const double narrow = std::min(b.right - b.left, b.bottom - b.top);
        const double span = narrow > 0 ? narrow : std::max(b.right - b.left, b.bottom - b.top);
        if (distance <= 6 / zoom && distance <= span / 4) {
            suspend_floating_option();
            selected = centerIndex;
            additional.clear();
            floatingDismissed = false;
            set_hover(-1);
            update();
            original = doc.shapes[selected];
            handle = -1;
            drag = Drag::centerScale;
            dragAxis = design::DragAxis::undecided;
            layout_floating();
            SetCapture(canvas);
            if (integerResize) move_drag(lp, keys);
            return;
        }
    }
    const auto rotationHandle = rotation_handle(offset);
    if (!(keys & MK_CONTROL) && PtInRect(&rotationHandle, {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)})) {
        transformStart.clear();
        for (const int i : selection_indices()) transformStart.emplace_back(i, doc.shapes[i]);
        rotationDelta = 0;
        drag = Drag::rotate;
        layout_floating();
        SetCapture(canvas);
        return;
    }
    suspend_floating_option();
    floatingDismissed = false;
    if (selected_locked()) {
        selected = -1;
        additional.clear();
        update();
    }
    if (connectorTool) {
        if (doc.shapes.size() >= design::maxShapes) {
            update(L"화살표를 더 추가할 수 없습니다.");
            return;
        }
        connectorDraft = static_cast<int>(doc.shapes.size());
        auto& arrow = doc.shapes.emplace_back(design::make_connector(start, start));
        place_connector_end(arrow, 0, start);
        arrow.points[1] = arrow.points[0];
        connectorDragMoved = false;
        handle = 1;
        drag = Drag::connector;
        layout_floating();
        SetCapture(canvas);
        invalidate_canvas();
        return;
    }
    handle = selected < 0 || !additional.empty() ? -1 : hit_handle(doc.shapes[selected], start);
    const bool symmetricEdge = (keys & MK_SHIFT) && handle >= 0 && !doc.shapes[selected].connector &&
        (handle >= design::anchor_count(doc.shapes[selected].kind) ||
         (handle < 4 && (doc.shapes[selected].kind == Kind::ellipse || doc.shapes[selected].kind == Kind::icon)));
    const bool duplicate = (keys & MK_CONTROL) && !symmetricEdge;
    const bool individual = GetKeyState(VK_MENU) < 0;
    const int hit = handle >= 0 ? selected : hit_at(start);
    if (!duplicate && handle >= 0 && doc.shapes[selected].connector) {
        original = doc.shapes[selected];
        if (handle >= 2) {
            connectorDragRoute = design::route_connector(original, design::ConnectorTargets(doc));
            const auto& points = connectorDragRoute.points;
            const auto vertex = static_cast<std::size_t>(handle - 1);
            dragAxis = design::DragAxis::free;
            // Slide the inner run without adding a short leg at a fixed endpoint.
            if (points.size() >= 4 && (vertex == 1 || vertex + 2 == points.size())) {
                const auto& lanes = original.connector->lanes;
                const bool firstHorizontal = lanes ? lanes->startsHorizontal : points[0].y == points[1].y;
                const auto segment = vertex == 1 ? 0 : vertex;
                dragAxis = firstHorizontal != (segment % 2 != 0)
                    ? design::DragAxis::horizontal : design::DragAxis::vertical;
            }
        }
        connectorDragMoved = false;
        drag = Drag::connector;
        layout_floating();
        SetCapture(canvas);
        return;
    }
    if (!duplicate && !individual && (keys & MK_SHIFT) && selected >= 0 && hit >= 0 && hit != selected)
        shiftRange.emplace(selected, hit);
    if (duplicate) {
        if (hit < 0) {
            resume_floating_option();
            return;
        }
        copySource = hit;
        copyMoved = false;
        preCopySelection = selected;
        preCopyAdditional = additional;
    } else {
        if (hit < 0) {
            marqueeEnd = start;
            drag = Drag::marquee;
            layout_floating();
            SetCapture(canvas);
            return;
        }
        const bool withinSelection = hit == selected || std::ranges::find(additional, hit) != additional.end();
        if (!individual && !withinSelection && doc.shapes[hit].component) {
            selected = hit;
            additional.clear();
            const auto& group = doc.shapes[hit].component;
            for (int i = 0; i < static_cast<int>(doc.shapes.size()); ++i)
                if (i != hit && doc.shapes[i].component == group && !doc.shapes[i].locked) additional.push_back(i);
            update();
        }
        if (!individual && !additional.empty() && (hit == selected || std::ranges::find(additional, hit) != additional.end())) {
            track_group_drag();
            layout_floating();
            SetCapture(canvas);
            return;
        }
        selected = hit;
        additional.clear();
        update();
        if (selected < 0) return;
    }
    original = doc.shapes[hit];
    drag = handle >= 0 && !duplicate && !(keys & MK_SHIFT) ? Drag::handle : Drag::shape;
    if (symmetricEdge) drag = Drag::symmetricEdge;
    else if (drag == Drag::handle && handle >= design::anchor_count(original.kind)) drag = Drag::edge;
    dragAxis = design::DragAxis::free;
    if (drag == Drag::handle && GetKeyState(VK_MENU) < 0) {
        const bool cardinal = original.kind == Kind::ellipse ||
                             (original.kind == Kind::icon && handle < design::iconFirstCorner);
        dragAxis = !cardinal ? design::DragAxis::undecided
                 : handle % 2 == 0 ? design::DragAxis::horizontal : design::DragAxis::vertical;
    }
    layout_floating();
    SetCapture(canvas);
    if (drag == Drag::symmetricEdge && integerResize) move_drag(lp, keys);
}

void Window::track_group_drag() {
    const auto indices = selection_indices();
    groupBounds = design::selection_bounds(doc, indices);
    edgeTargets.emplace(doc.shapes, indices);
    groupOrigin.points.clear();
    groupOrigin.points.reserve(indices.size());
    for (const int i : indices) groupOrigin.points.emplace_back(i, doc.shapes[i].points);
    drag = Drag::group;
}

void Window::move_drag(LPARAM lp, WPARAM keys) {
    if (drag == Drag::none) return;
    const auto point = at(lp);
    if (drag == Drag::connector) {
        if (!connectorDragMoved && std::hypot(point.x - start.x, point.y - start.y) * zoom < 3) return;
        connectorDragMoved = true;
        auto& arrow = doc.shapes[connectorDraft >= 0 ? connectorDraft : selected];
        if (handle < 2) {
            place_connector_end(arrow, handle, point);
        } else {
            const auto vertex = static_cast<std::size_t>(handle - 1);
            const auto bend = connectorDragRoute.points[vertex];
            auto axis = (keys & MK_SHIFT) ? design::DragAxis::free : dragAxis;
            const auto delta = design::constrain_drag({point.x - start.x, point.y - start.y}, axis);
            const Point target{bend.x + delta.x, bend.y + delta.y};
            const auto guide = design::snap_to_guides(doc.guides, {}, target, axis, 8 / zoom, doc.artboard);
            auto next = original;
            snapped = design::move_connector_bend(next, connectorDragRoute, vertex, guide.value_or(target)) ? guide : std::nullopt;
            arrow = std::move(next);
        }
        set_status(geometry_status(status_bounds()).c_str());
        invalidate_canvas();
        return;
    }
    if (drag == Drag::groupScale) {
        lastResizePosition = lp;
        const auto grips = design::group_grips(groupBounds);
        const auto pivot = scaleCentered ? grips[8] : grips[(handle + 4) % 8];
        const double w = groupBounds.right - groupBounds.left, h = groupBounds.bottom - groupBounds.top;
        const double dx = point.x - start.x, dy = point.y - start.y;
        const double vx = grips[handle].x - pivot.x, vy = grips[handle].y - pivot.y;
        const bool horizontal = handle == 8 ? std::abs(dx) >= std::abs(dy) : std::abs(vx) >= std::abs(vy);
        const double extent = horizontal ? w : h;
        if (!extent || (handle != 8 && !vx && !vy)) return;
        // Project the pointer onto the line from the fixed pivot through the grip.
        double factor = 1 + (handle == 8 ? 2 * (horizontal ? dx : dy) / extent
                                         : (vx*dx + vy*dy) / (vx*vx + vy*vy));
        std::optional<Point> marker;
        if (keys & MK_CONTROL) {
            factor = std::round(extent * factor) / extent;
            set_hover(-1);
        } else if (factor > 0 && (dx || dy)) {
            // A uniform resize has one degree of freedom. Convert each reachable
            // target to a scale about the same pivot, never adjust X and Y separately.
            const auto grip = grips[handle == 8 ? (horizontal ? 3 : 5) : handle];
            const Point v{grip.x - pivot.x, grip.y - pivot.y};
            const auto length = std::hypot(v.x, v.y);
            const Point unit{v.x / length, v.y / length};
            const auto position = [&](double f) { return Point{pivot.x + v.x*f, pivot.y + v.y*f}; };
            const auto moved = position(factor);
            set_hover(hit_at(moved, selected, true));
            const auto internal = hovered >= 0 ? std::optional{design::bounds(doc.shapes[hovered])} : std::nullopt;
            const double tolerance = 10 / zoom;
            const auto anchor = design::snap_to_anchor(doc.shapes, selected, moved, design::DragAxis::free,
                tolerance, unit, doc.shapes[selected].component.get(),drag_index());
            const double raw = factor;
            double nearest = tolerance;
            const auto consider = [&](double candidate) {
                const double travel = std::abs(candidate - raw) * length;
                if (candidate <= 0 || travel > nearest || (marker && travel == nearest)) return;
                nearest = travel;
                factor = candidate;
                marker = position(candidate);
            };
            if (anchor) consider(((anchor->x - pivot.x)*unit.x + (anchor->y - pivot.y)*unit.y) / length);
            if (!marker) {
                const auto guide = [&](design::DragAxis axis, double Point::*coord) {
                    if (v.*coord == 0) return;
                    if (const auto target = design::snap_to_guides(doc.guides, internal, moved, axis, tolerance, doc.artboard))
                        consider(((*target).*coord - pivot.*coord) / (v.*coord));
                };
                guide(design::DragAxis::horizontal, &Point::x);
                guide(design::DragAxis::vertical, &Point::y);
            }
        } else set_hover(-1);
        if (factor <= 0) return;
        if (factor == groupFactor) {
            if (snapped != marker) {
                snapped = marker;
                InvalidateRect(canvas, nullptr, FALSE);
            }
            return;
        }
        std::vector<Shape> shapes;
        shapes.reserve(transformStart.size());
        for (const auto& [index, shape] : transformStart)
            if (!design::scale_uniform(shapes.emplace_back(shape), pivot, factor)) return;
        for (std::size_t i = 0; i < shapes.size(); ++i)
            doc.shapes[transformStart[i].first] = std::move(shapes[i]);
        groupFactor = factor;
        snapped = marker;
        set_status(geometry_status(status_bounds()).c_str());
        invalidate_canvas();
        return;
    }
    if (drag == Drag::rotate) {
        const double distance = (point.x - start.x) * zoom;
        const int step = GetKeyState(VK_MENU) < 0 ? 1 : 15;
        const int angle = static_cast<int>(std::lround(distance * 15 / (16 * step))) * step % 360;
        if (angle == rotationDelta) return;
        std::vector<Shape> shapes;
        shapes.reserve(transformStart.size());
        for (const auto& [index, shape] : transformStart)
            if (!design::rotate_about(shapes.emplace_back(shape), *rotationPivot, angle)) return;
        for (std::size_t i = 0; i < shapes.size(); ++i)
            doc.shapes[transformStart[i].first] = std::move(shapes[i]);
        rotationDelta = angle;
        const auto line = geometry_status(status_bounds()) + L"   ·   회전 " + std::to_wstring(angle) + L"°";
        set_status(line.c_str());
        invalidate_canvas();
        return;
    }
    if (shiftRange) {
        if (std::hypot(point.x - start.x, point.y - start.y) * zoom < 4) return;
        shiftRange.reset();
    }
    if (drag == Drag::marquee) {
        marqueeEnd = point;
        invalidate_canvas();
        return;
    }
    if (copySource >= 0 && !copyMoved) {
        if (std::hypot(point.x - start.x, point.y - start.y) * zoom < 4) return;
        copyMoved = true;
        const bool copySelection = !preCopyAdditional.empty() &&
            (copySource == preCopySelection || std::ranges::find(preCopyAdditional, copySource) != preCopyAdditional.end());
        if (copySelection || doc.shapes[copySource].features || doc.shapes[copySource].component ||
            doc.shapes[copySource].connector || doc.shapes[copySource].connectionTarget) {
            const auto indices = copySelection ? design::expand_groups(doc, selection_indices())
                : design::expand_groups(doc, std::span{&copySource, 1});
            if (std::ranges::any_of(indices, [&](int i) { return doc.shapes[i].locked; })) {
                copyMoved = false;
                end_drag(true);
                return;
            }
            auto copies = design::duplicate_shapes(doc, indices, {});
            if (copies.empty()) {
                copyMoved = false;
                end_drag(true);
                update(L"복제할 도형이 문서의 도형 수 제한을 넘습니다.");
                return;
            }
            const auto first = static_cast<int>(doc.shapes.size());
            doc.shapes.insert(doc.shapes.end(), std::make_move_iterator(copies.begin()),
                              std::make_move_iterator(copies.end()));
            selected = static_cast<int>(doc.shapes.size()) - 1;
            additional.resize(copies.size() - 1);
            std::iota(additional.begin(), additional.end(), first);
            track_group_drag();
            update();
        } else {
            if (doc.shapes.size() >= design::maxShapes) {
                copyMoved = false;
                end_drag(true);
                update(L"도형을 더 추가할 수 없습니다.");
                return;
            }
            selected = copySource;
            additional.clear();
            update();
        }
    }
    if (drag == Drag::group) {
        Point delta{point.x - start.x, point.y - start.y};
        std::optional<Point> nextSnap;
        if (delta.x || delta.y) {
            design::Shape frame;
            frame.kind = design::Kind::quadrilateral;
            const auto& r = groupBounds;
            frame.points = {{{r.left, r.top}, {r.right, r.top}, {r.right, r.bottom}, {r.left, r.bottom}}};
            auto snap = edgeTargets->match(frame, delta, 10 / zoom);
            if (!snap) snap = design::snap_move(groupBounds, delta, doc.guides, {}, 10 / zoom, doc.artboard);
            if (snap) {
                delta = snap->offset;
                nextSnap = snap->marker;
            }
        }
        const auto moved = [&](int index, const std::array<Point, 4>& points) {
            auto shape = doc.shapes[index];
            shape.points = points;
            design::move(shape, delta);
            return shape;
        };
        double margin = 0;
        bool routed = false;
        for (const auto& [index, points] : groupOrigin.points) {
            const auto shape = moved(index, points);
            if (!design::valid(shape)) return;
            routed |= shape.connector || shape.connectionTarget || shape.kind == Kind::icon;
            margin = std::max(margin, shape.stroke_dip() * (shape.strokeWidth ? .5 : 5.) +
                              (shape.neon ? shape.neon->radius : 0));
        }
        if (!routed) invalidate_bounds(status_bounds(), margin, false);
        for (const auto& [index, points] : groupOrigin.points) doc.shapes[index].points = moved(index, points).points;
        snapped = nextSnap;
        const auto bounds = status_bounds();
        set_status(geometry_status(bounds).c_str());
        if (routed) InvalidateRect(canvas, nullptr, FALSE);
        else invalidate_bounds(bounds, margin, false);
        return;
    }
    if (drag == Drag::pan) {
        const auto scale = view_scale();
        const Point next{std::clamp(GET_X_LPARAM(lp) / scale - start.x, -1000000.0, 1000000.0),
                         std::clamp(GET_Y_LPARAM(lp) / scale - start.y, -1000000.0, 1000000.0)};
        if (next != offset) {
            boardFitted=false;
            offset = next;
            InvalidateRect(canvas, nullptr, FALSE);
        }
    } else {
        if (resizing()) {
            const bool ctrl = (keys & MK_CONTROL) != 0;
            if (ctrl != integerResize) {
                // Start the new sensitivity at the last rendered size. Keep original for undo and Escape.
                resizeBase = doc.shapes[selected];
                start = at(lastResizePosition);
                integerResize = ctrl;
            }
            lastResizePosition = lp;
        }
        const auto& base = resizeBase ? *resizeBase : original;
        const Point raw{point.x - start.x, point.y - start.y};
        if (drag == Drag::centerScale && dragAxis == design::DragAxis::undecided && (raw.x || raw.y))
            dragAxis = std::abs(raw.x) >= std::abs(raw.y) ? design::DragAxis::horizontal : design::DragAxis::vertical;
        const auto delta = design::constrain_drag(raw, dragAxis);
        const auto b = design::bounds(base);
        const int edgeIndex = drag == Drag::symmetricEdge && !design::edge_grip_count(original.kind)
            ? handle : handle - design::anchor_count(original.kind);
        const auto edge = edgeIndex >= 0 ? design::edge_grip(base, edgeIndex) : std::nullopt;
        if (edgeIndex >= 0 && !edge) return;
        const auto a = edge ? edge->middle : handle >= 0 ? design::anchor(base, handle) :
            Point{(b.left + b.right) / 2, (b.top + b.bottom) / 2};
        const Point target{a.x + delta.x, a.y + delta.y};
        const auto internal = hovered >= 0 ? std::optional{design::bounds(doc.shapes[hovered])} : std::nullopt;
        const bool moving = delta.x || delta.y;
        const bool canSnap = moving && (doc.guides || internal || doc.artboard);
        if (moving && !edgeTargets && (drag == Drag::shape || drag == Drag::edge || drag == Drag::symmetricEdge))
            edgeTargets.emplace(doc.shapes, std::span{&selected, 1});
        auto next = base;
        std::optional<Point> nextSnap;
        if (drag == Drag::centerScale) {
            const double change = dragAxis == design::DragAxis::horizontal ? delta.x : -delta.y;
            design::scale_from_center(next, integerResize ? change : 2 * change);
        } else if (drag == Drag::edge || drag == Drag::symmetricEdge) {
            const bool symmetric = drag == Drag::symmetricEdge;
            const auto n = edge->normal;
            const double projected = delta.x * n.x + delta.y * n.y;
            const double distance = integerResize && symmetric ? projected / 2 : projected;
            design::move_edge(next, edgeIndex, distance, symmetric);
            const auto movedGrip = design::edge_grip(next, edgeIndex);
            if (!movedGrip) return;
            if (distance && !integerResize) {
                const auto contact = edgeTargets->match(next, {}, 10 / zoom, edgeIndex);
                const auto moved = movedGrip->middle;
                const double movedDistance = (moved.x - a.x) * n.x + (moved.y - a.y) * n.y;
                double nearest = 10 / zoom;
                const auto try_axis = [&](design::DragAxis axis, double Point::*coord) {
                    if (std::abs(n.*coord) < 1e-7) return;
                    const auto guide = design::snap_to_guides(doc.guides, internal, moved, axis, nearest, doc.artboard);
                    if (!guide) return;
                    const double correction = ((*guide).*coord - moved.*coord) / (n.*coord);
                    if (std::abs(correction) >= nearest) return;
                    auto adjusted = base;
                    design::move_edge(adjusted, edgeIndex, movedDistance + correction, symmetric);
                    const auto grip = design::edge_grip(adjusted, edgeIndex);
                    if (!grip || std::abs(grip->middle.*coord - (*guide).*coord) > 1e-7 || !design::valid(adjusted)) return;
                    nearest = std::abs(correction);
                    next = std::move(adjusted);
                    nextSnap = grip->middle;
                };
                try_axis(design::DragAxis::horizontal, &Point::x);
                try_axis(design::DragAxis::vertical, &Point::y);
                if (contact) {
                    auto adjusted = base;
                    const auto correction = contact->offset;
                    design::move_edge(adjusted, edgeIndex, movedDistance + correction.x * n.x + correction.y * n.y, symmetric);
                    if (design::valid(adjusted)) {
                        next = std::move(adjusted);
                        nextSnap = contact->marker;
                    }
                }
                const auto targetPoint = design::snap_to_anchor(doc.shapes, selected, moved,
                    design::DragAxis::free, 10 / zoom, n,nullptr,drag_index());
                if (targetPoint) {
                    auto adjusted = base;
                    const double travel = (targetPoint->x - a.x) * n.x + (targetPoint->y - a.y) * n.y;
                    design::move_edge(adjusted, edgeIndex, travel, symmetric);
                    const auto grip = design::edge_grip(adjusted, edgeIndex);
                    if (grip && std::hypot(grip->middle.x - targetPoint->x, grip->middle.y - targetPoint->y)
                        <= design::vertexTolerance && design::valid(adjusted)) {
                        next = std::move(adjusted);
                        nextSnap = grip->middle;
                    }
                }
            }
        } else if (drag == Drag::handle && squareCorner && !integerResize) {
            nextSnap = squareCorner;
            design::move_handle(next, handle, *squareCorner);
        } else if (drag == Drag::handle) {
            design::move_handle(next, handle, target);
            const auto free = next;
            const auto p = design::anchor(free, handle);
            if (canSnap && !integerResize)
                nextSnap = design::snap_handle(next, handle, doc.guides, dragAxis, 10 / zoom, internal, doc.artboard);
            if (moving && !integerResize) {
                const auto vertex = design::snap_to_anchor(doc.shapes, selected, p, dragAxis, 10 / zoom,{},nullptr,drag_index());
                if (vertex) {
                    auto adjusted = free;
                    design::move_handle(adjusted, handle, *vertex);
                    if (design::anchor(adjusted, handle) == *vertex) {
                        next = std::move(adjusted);
                        nextSnap = vertex;
                    }
                }
            }
        } else {
            Point displacement = delta;
            if (canSnap) {
                const auto reference = handle >= 0 ? design::Bounds{a.x, a.y, a.x, a.y} : b;
                if (const auto snap = design::snap_move(reference, delta, doc.guides, internal, 10 / zoom, doc.artboard)) {
                    displacement = snap->offset;
                    nextSnap = snap->marker;
                }
            }
            if (moving) {
                if (const auto contact = edgeTargets->match(base, delta, 10 / zoom)) {
                    displacement = contact->offset;
                    nextSnap = contact->marker;
                }
                const auto test_vertex = [&](Point anchor) {
                    const Point movedAnchor{anchor.x + delta.x, anchor.y + delta.y};
                    const auto vertex = design::snap_to_anchor(doc.shapes, selected, movedAnchor, dragAxis, 10 / zoom,{},nullptr,drag_index());
                    if (vertex) {
                        displacement = {vertex->x - anchor.x, vertex->y - anchor.y};
                        nextSnap = vertex;
                    }
                };
                Point nearest = a;
                if (handle < 0) {
                    double distance = HUGE_VAL;
                    const auto consider = [&](Point p) {
                        const double nextDistance = std::hypot(p.x - start.x, p.y - start.y);
                        if (nextDistance < distance) { distance = nextDistance; nearest = p; }
                    };
                    for (int i = 0; i < design::anchor_count(original.kind); ++i)
                        consider(design::anchor(original, i));
                    for (int i = 0; i < design::side_count(original.kind); ++i)
                        consider(design::side_midpoint(original, i));
                }
                test_vertex(nearest);
            }
            design::move(next, displacement);
        }
        if (integerResize && resizing() && design::valid(next)) {
            const bool centered = drag == Drag::centerScale || drag == Drag::symmetricEdge;
            const auto grip = drag == Drag::handle ? design::anchor(next, handle)
                : drag == Drag::edge ? design::side_midpoint(next, edgeIndex) : a;
            design::round_resize(next, grip, centered);
        }
        auto& current = doc.shapes[selected];
        if (!design::valid(next)) {
            next = current;
            nextSnap.reset();
        }
        if (copySource >= 0) next.component.reset();
        if (copySource >= 0 && selected == copySource && next.points != original.points) {
            invalidate_shape(current);
            doc.shapes.push_back(next);
            selected = static_cast<int>(doc.shapes.size()) - 1;
            snapped = nextSnap;
            invalidate_shape(next);
            set_status(geometry_status(design::bounds(next)).c_str());
        } else if (next.points != current.points || snapped != nextSnap) {
            invalidate_shape(current, drag != Drag::shape);
            current = next;
            snapped = nextSnap;
            invalidate_shape(current, drag != Drag::shape);
            set_status(geometry_status(status_bounds()).c_str());
        }
    }
}

void Window::end_drag(bool cancel) {
    spatial.clear();
    if (drag == Drag::none) return;
    const bool wasPanning = drag == Drag::pan;
    if (drag == Drag::connector) {
        if (connectorDraft >= 0) {
            const auto& draft = doc.shapes[connectorDraft];
            if (cancel || !connectorDragMoved || draft.points[0] == draft.points[1]) {
                doc.shapes.pop_back();
            } else {
                remember(ShapeUndo{ShapeAction::inserted, connectorDraft, {}}, selected, additional);
                selected = connectorDraft;
                additional.clear();
                connectorTool = false;
            }
            connectorDraft = -1;
        } else {
            auto& arrow = doc.shapes[selected];
            if (cancel) arrow = original;
            else if (handle >= 2 && !connectorDragMoved) {
                const auto vertex = static_cast<std::size_t>(handle - 1);
                selectedBend = BendSelection{selected, vertex, connectorDragRoute.points[vertex], arrow.connector};
            }
            else if (arrow.points != original.points || *arrow.connector != *original.connector)
                remember(ShapeUndo{ShapeAction::edited, selected, original}, selected);
        }
        magnetPreview = -1;
        connectorDragRoute.points.clear();
    } else if (drag == Drag::rotate || drag == Drag::groupScale) {
        if (cancel) {
            for (auto& [index, shape] : transformStart) doc.shapes[index] = std::move(shape);
        } else if (drag == Drag::rotate ? rotationDelta != 0 : groupFactor != 1) {
            remember(BatchUndo{std::move(transformStart), selection_indices()}, selected, additional);
        }
        transformStart.clear();
    } else if (drag == Drag::pan) {
        if (cancel) offset = panOrigin;
        viewChange = design::CanvasNavigation::ViewChange::settledPan;
    } else if (drag == Drag::marquee) {
        if (!cancel) {
            const double left = std::min(start.x, marqueeEnd.x), right = std::max(start.x, marqueeEnd.x);
            const double top = std::min(start.y, marqueeEnd.y), bottom = std::max(start.y, marqueeEnd.y);
            selected = -1;
            additional.clear();
            if ((right - left) * zoom >= 3 && (bottom - top) * zoom >= 3) {
                additional = design::marquee_selection(doc, {left, top, right, bottom});
                if (!additional.empty()) {
                    selected = additional.back();
                    additional.pop_back();
                }
            }
        }
    } else if (drag == Drag::group) {
        const bool changed = std::ranges::any_of(groupOrigin.points, [&](const auto& entry) {
            return doc.shapes[entry.first].points != entry.second;
        });
        if (copySource >= 0) {
            if (cancel || !changed) {
                const auto first = groupOrigin.points.front().first;
                doc.shapes.resize(first);
                if (hovered >= first) hovered = -1;
                selected = preCopySelection;
                additional = std::move(preCopyAdditional);
            } else {
                remember(BatchUndo{{}, selection_indices()}, preCopySelection, preCopyAdditional);
            }
            copySource = -1;
            preCopyAdditional.clear();
        } else if (cancel) {
            for (const auto& [index, points] : groupOrigin.points) doc.shapes[index].points = points;
        } else if (changed) {
            remember(std::move(groupOrigin), selected, additional);
        }
        groupOrigin.points.clear();
    } else if (copySource >= 0) {
        if (!copyMoved) {
            if (!cancel) toggle_selection(copySource);
        } else if (selected != copySource && selected >= 0) {
            if (cancel || doc.shapes[selected].points == original.points) {
                if (hovered == selected) hovered = -1;
                doc.shapes.pop_back();
                selected = preCopySelection;
                additional = std::move(preCopyAdditional);
            } else {
                remember(ShapeUndo{ShapeAction::inserted, selected, {}}, preCopySelection, preCopyAdditional);
            }
        } else {
            selected = preCopySelection;
            additional = std::move(preCopyAdditional);
        }
        copySource = -1;
        preCopyAdditional.clear();
    } else if (cancel) {
        doc.shapes[selected] = original;
    } else if (doc.shapes[selected].points != original.points) {
        remember(ShapeUndo{ShapeAction::edited, selected, original}, selected);
    }
    if (shiftRange && !cancel) {
        selected = shiftRange->second;
        additional.clear();
        const int step = shiftRange->first < selected ? 1 : -1;
        for (int i = shiftRange->first; i != selected; i += step)
            if (!doc.shapes[i].locked) additional.push_back(i);
    }
    shiftRange.reset();
    resizeBase.reset();
    drag = Drag::none;
    snapped.reset();
    if (GetCapture() == canvas) ReleaseCapture();
    update(nullptr, !wasPanning);
    resume_floating_option();
}

LRESULT Window::window_message(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        if (!tabs.create(hwnd, instance, 600, appearance)) return -1;
        controls();
        return 0;
    case WM_NOTIFY: {
        const auto& notice = *reinterpret_cast<const NMHDR*>(lp);
        if (notice.hwndFrom != tabs.window()) break;
        if (notice.code == TCN_SELCHANGE) activate_tab(tabs.selected());
        if (notice.code == ui::tab_close_requested)
            close_tab(reinterpret_cast<const ui::TabCloseNotification*>(lp)->index);
        return 0;
    }
    case WM_ACTIVATE:
        shift_hover(LOWORD(wp) != WA_INACTIVE && GetKeyState(VK_SHIFT) < 0);
        if (LOWORD(wp) == WA_INACTIVE) heldGeometryEdit.reset();
        break;
    case WM_SIZE: case ui::toolbar_rows_changed: layout(); return 0;
    case WM_GETMINMAXINFO: {
        auto& info = *reinterpret_cast<MINMAXINFO*>(lp);
        const auto dpi = GetDpiForWindow(hwnd);
        info.ptMinTrackSize = {ui::scale(420, dpi), ui::scale(270, dpi)};
        return 0;
    }
    case WM_DPICHANGED:
        apply_theme(HIWORD(wp));
        if (windowedPlacement) size_fullscreen();
        else ui::apply_dpi_rect(hwnd, *reinterpret_cast<const RECT*>(lp));
        return 0;
    case WM_DISPLAYCHANGE:
        if (windowedPlacement) size_fullscreen();
        break;
    case WM_SETTINGCHANGE: case WM_THEMECHANGED:
        apply_theme(GetDpiForWindow(hwnd));
        return 0;
    case WM_COMMAND:
        if (!HIWORD(wp) || HIWORD(wp) == 1) command(static_cast<Command>(LOWORD(wp)));
        return 0;
    case WM_DROPFILES:
        if (windowedPlacement) DragFinish(reinterpret_cast<HDROP>(wp));
        else drop_file(reinterpret_cast<HDROP>(wp));
        return 0;
    case WM_MOUSEWHEEL: if (!windowedPlacement) wheel(wp, lp); return 0;
    case WM_DRAWITEM:
        if (ui::draw_button(appearance, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp))) return TRUE;
        break;
    case WM_CTLCOLOREDIT:
        if (reinterpret_cast<HWND>(lp) == consoleEdit)
            return reinterpret_cast<LRESULT>(ui::toolbar_edit_colors(appearance, reinterpret_cast<HDC>(wp), consoleEdit));
        break;
    case WM_CTLCOLORSTATIC:
        SetTextColor(reinterpret_cast<HDC>(wp), appearance.colors().muted);
        SetBkColor(reinterpret_cast<HDC>(wp), appearance.colors().surface);
        return reinterpret_cast<LRESULT>(appearance.surface_brush());
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT p{};
        const auto dc = BeginPaint(hwnd, &p);
        RECT r{};
        GetClientRect(hwnd, &r);
        ui::paint_toolbar(dc, {0, 0, r.right, toolbarHeight}, appearance, {});
        if (!windowedPlacement) {
            toolbar.paint(dc);
            const int footerRows = consoleOpen ? 2 : 1;
            ui::paint_toolbar(dc, {0, r.bottom - footerRows * appearance.px(ui::metrics::toolbarRow), r.right, r.bottom},
                              appearance, {}, true);
        }
        EndPaint(hwnd, &p);
        return 0;
    }
    case WM_CLOSE:
        if (inspector && IsChild(inspector,GetFocus())) SetFocus(canvas);
        end_drag(false);
        close_floating_option();
        update();
        if (confirm_all()) DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT Window::canvas_message(UINT msg, WPARAM wp, LPARAM lp) {
    if (windowedPlacement && msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) return 0;
    if (windowedPlacement && msg == WM_SETCURSOR) {
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        return TRUE;
    }
    switch (msg) {
    case design::CanvasNavigation::frameReady: InvalidateRect(canvas, nullptr, FALSE); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT p{};
        const HDC dc = BeginPaint(canvas, &p);
        RECT area{};
        GetClientRect(canvas, &area);
        if (IsRectEmpty(&p.rcPaint)) {
            EndPaint(canvas, &p);
            return 0;
        }
        const bool locked = selected_locked();
        const auto selection = locked ? std::span<const int>{} : std::span<const int>{additional};
        const int active = locked ? -1 : selected;
        const auto marker = selectedBend ? std::optional{selectedBend->position} : snapped;
        const auto selectionColor = multiSwatches[multiSelectionColor].argb;
        HDC bufferDc = nullptr;
        const auto buffer = BeginBufferedPaint(dc, &p.rcPaint, BPBF_TOPDOWNDIB, nullptr, &bufferDc);
        const auto target = buffer ? bufferDc : dc;
        const bool translating = active >= 0 && (drag == Drag::group || drag == Drag::shape) &&
                                 (copySource < 0 || copyMoved);
        if (!windowedPlacement && (drag == Drag::none || drag == Drag::pan || translating) &&
            (!doc.shapes.empty() || doc.guides || doc.artboard)) {
            using Result = design::CanvasNavigation::PaintResult;
            const auto result = translating
                ? navigation.paint_drag(target, area, p.rcPaint, appearance, doc, canvasResources, offset, zoom, selection_indices())
                : navigation.paint(canvas, target, area, p.rcPaint, appearance, doc,
                canvasResources, offset, zoom, drag == Drag::pan ? design::CanvasNavigation::ViewChange::pan : viewChange);
            if (result != Result::fallback) {
                if (result == Result::painted) {
                    design::paint_canvas_annotations(target, area, p.rcPaint, appearance, doc, canvasResources,
                        active, hovered, offset, zoom, marker, selection, guideVisibility, selectionColor);
                    if (showLockIndicators)
                        design::paint_lock_indicators(target, p.rcPaint, appearance, doc, canvasResources, offset, zoom);
                    paint_rotation_handle(target, offset);
                    paint_magnets(target, offset);
                }
                if (buffer) EndBufferedPaint(buffer, result == Result::painted);
                EndPaint(canvas, &p);
                return 0;
            }
        }
        if (windowedPlacement) {
            const auto frame = doc.artboard ? doc.artboard : design::content_bounds(doc, false);
            if (frame && area.right > 0 && area.bottom > 0) {
                const auto margin = doc.artboard ? 0 : appearance.px(24);
                const double scale = std::min(std::max(1, int(area.right) - 2 * margin) / std::max(1., frame->right - frame->left),
                    std::max(1, int(area.bottom) - 2 * margin) / std::max(1., frame->bottom - frame->top));
                const Point origin{area.right / (2 * scale) - (frame->left + frame->right) / 2,
                                   area.bottom / (2 * scale) - (frame->top + frame->bottom) / 2};
                design::paint_canvas(target, area, p.rcPaint, appearance, doc, canvasResources, -1, -1, origin,
                    scale * ui::baseDpi / appearance.dpi(), {}, {}, {false, false}, design::defaultMultiSelectionArgb, false);
            } else ui::fill(target, p.rcPaint, appearance.colors().canvas);
            if (buffer) EndBufferedPaint(buffer, TRUE);
            EndPaint(canvas, &p);
            return 0;
        }
        design::paint_canvas(target, area, p.rcPaint, appearance, doc, canvasResources, active,
                             hovered, offset, zoom, marker, selection, guideVisibility, selectionColor);
        if (showLockIndicators)
            design::paint_lock_indicators(target, p.rcPaint, appearance, doc, canvasResources, offset, zoom);
        paint_rotation_handle(target, offset);
        paint_magnets(target, offset);
        if (drag == Drag::marquee) {
            const auto x = [&](double v) { return static_cast<LONG>(std::lround((v + offset.x) * view_scale())); };
            const auto y = [&](double v) { return static_cast<LONG>(std::lround((v + offset.y) * view_scale())); };
            const RECT marquee{x(std::min(start.x, marqueeEnd.x)), y(std::min(start.y, marqueeEnd.y)),
                                 x(std::max(start.x, marqueeEnd.x)), y(std::max(start.y, marqueeEnd.y))};
            const auto old = SetDCBrushColor(target, appearance.colors().accent);
            FrameRect(target, &marquee, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
            SetDCBrushColor(target, old);
        }
        if (buffer) EndBufferedPaint(buffer, TRUE);
        EndPaint(canvas, &p);
        return 0;
    }
    case WM_LBUTTONDOWN:
        if (showLockIndicators && drag == Drag::none) {
            const POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            const int hit = design::hit_lock_indicator(point, appearance, doc, canvasResources, offset, zoom);
            if (hit >= 0) {
                close_floating_option();
                suspendedFloatingOption.reset();
                heldGeometryEdit.reset();
                selectedBend.reset();
                floatingDismissed = false;
                toggle_selection_lock(hit);
                return 0;
            }
        }
        begin_drag(lp, false, wp);
        return 0;
    case WM_RBUTTONUP: {
        if (drag != Drag::none) return 0;
        const int hit = hit_at(at(lp), -1, false, true);
        if (hit < 0 || !doc.shapes[hit].locked) return 0;
        close_floating_option();
        suspendedFloatingOption.reset();
        selected = hit;
        additional.clear();
        hovered = -1;
        floatingDismissed = false;
        if (!focus_console()) SetFocus(canvas);
        update(L"잠긴 객체입니다. 자물쇠를 누르면 잠금이 풀립니다.");
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && (connectorTool || drag == Drag::connector)) {
            SetCursor(LoadCursorW(nullptr, IDC_CROSS));
            return TRUE;
        }
        if (LOWORD(lp) == HTCLIENT && (rotationPivot || !additional.empty())) {
            POINT point{};
            GetCursorPos(&point);
            ScreenToClient(canvas, &point);
            const int grip = drag == Drag::groupScale ? handle : group_handle(at(MAKELPARAM(point.x, point.y)), shiftHeld);
            if (grip >= 0) {
                const LPCWSTR cursors[]{IDC_SIZENWSE, IDC_SIZENS, IDC_SIZENESW, IDC_SIZEWE};
                SetCursor(LoadCursorW(nullptr, grip == 8 ? IDC_SIZEALL : cursors[grip % 4]));
                return TRUE;
            }
            const auto rect = rotation_handle(offset);
            if (drag == Drag::rotate || PtInRect(&rect, point)) {
                SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                return TRUE;
            }
        }
        break;
    case WM_LBUTTONDBLCLK: {
        if (connectorTool || (wp & MK_SHIFT)) { begin_drag(lp, false, wp); return 0; }
        if (selected >= 0 && additional.empty() && !doc.shapes[selected].locked) {
            const auto& shape = doc.shapes[selected];
            if ((shape.connector || design::edge_grip_count(shape.kind)) &&
                hit_handle(shape, at(lp)) >= design::anchor_count(shape.kind)) {
                begin_drag(lp, false, wp);
                return 0;
            }
        }
        const int hit = hit_at(at(lp));
        if (!(wp & MK_CONTROL) && hit >= 0 && (doc.shapes[hit].component || (additional.empty() && hit == selected))) {
            if (hit != selected || !additional.empty()) suspend_floating_option();
            selected = hit;
            additional.clear();
            update();
            if (floatingOption != editObject) command(editObject);
        } else begin_drag(lp, false, wp);
        return 0;
    }
    case WM_MBUTTONDOWN: begin_drag(lp, true); return 0;
    case WM_MOUSEWHEEL: wheel(wp, lp); return 0;
    case WM_MOUSEMOVE:
        shift_hover((wp & MK_SHIFT) != 0);
        if (drag != Drag::pan) hover_at(lp);
        move_drag(lp, wp);
        return 0;
    case WM_MOUSELEAVE:
        trackingMouse = false;
        set_hover(-1);
        if (magnetPreview >= 0) {
            magnetPreview = -1;
            invalidate_canvas();
        }
        return 0;
    case WM_LBUTTONUP: case WM_MBUTTONUP:
        if ((msg == WM_MBUTTONUP && drag == Drag::pan) ||
            (msg == WM_LBUTTONUP && drag != Drag::none && drag != Drag::pan)) {
            hover_at(lp);
            move_drag(lp, wp);
            end_drag(false);
            hover_at(lp);
        }
        if (drag == Drag::none && GetFocus() == canvas) focus_console();
        return 0;
    case WM_CAPTURECHANGED:
        end_drag(false);
        if (GetFocus() == canvas && GetActiveWindow() == hwnd) focus_console();
        return 0;
    case WM_KEYUP:
    case WM_KEYDOWN:
        if (wp == VK_SHIFT && msg == WM_KEYDOWN && drag == Drag::handle && !integerResize &&
            dragAxis == design::DragAxis::free && !squareCorner &&
            (original.kind == Kind::triangle || original.kind == Kind::quadrilateral)) {
            squareCorner = square_corner(doc.shapes[selected], handle);
            if (squareCorner) move_drag(lastResizePosition, MK_SHIFT);
            return 0;
        }
        if (wp == VK_CONTROL && (resizing() || drag == Drag::groupScale)) {
            move_drag(lastResizePosition, msg == WM_KEYDOWN ? MK_CONTROL : 0);
            return 0;
        }
        if (msg == WM_KEYUP) break;
        if (wp == VK_ESCAPE && drag != Drag::none) { end_drag(true); return 0; }
        if (wp == VK_ESCAPE && selectedBend) {
            selectedBend.reset();
            invalidate_canvas();
            return 0;
        }
        if (wp == VK_ESCAPE && connectorTool) { command(insertConnector); return 0; }
        if (wp == VK_ESCAPE && selected >= 0) {
            suspendedFloatingOption.reset();
            selected = -1;
            additional.clear();
            update();
            return 0;
        }
        break;
    }
    return DefWindowProcW(canvas, msg, wp, lp);
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    INITCOMMONCONTROLSEX common{sizeof(common), ICC_STANDARD_CLASSES | ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES | ICC_HOTKEY_CLASS | ICC_TAB_CLASSES};
    InitCommonControlsEx(&common);
    BufferedPaintInit();
    Gdiplus::GdiplusStartupInput startup;
    ULONG_PTR graphics = 0;
    if (Gdiplus::GdiplusStartup(&graphics, &startup, nullptr) != Gdiplus::Ok) {
        BufferedPaintUnInit();
        winrt::uninit_apartment();
        return 1;
    }
    int count = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    std::vector<fs::path> initial;
    for (int i = 1; args && i < count; ++i) initial.emplace_back(args[i]);
    LocalFree(args);
    int exit = 1;
    {
        Window window(instance);
        if (window.create(show, initial)) {
            MSG msg{};
            BOOL result;
            while ((result = GetMessageW(&msg, nullptr, 0, 0)) > 0) {
                if (msg.wParam == VK_SHIFT && (msg.message == WM_KEYDOWN || msg.message == WM_KEYUP ||
                    msg.message == WM_SYSKEYDOWN || msg.message == WM_SYSKEYUP))
                    window.shift_hover(GetKeyState(VK_SHIFT) < 0);
                if (window.fullscreen_key(msg)) continue;
                if (window.console_key(msg)) continue;
                if (window.inspector_key(msg)) continue;
                if (window.geometry_key(msg)) continue;
                if (window.floating_key(msg)) continue;
                const bool floatingFocus = window.floating_focus();
                bool documentShortcut = false;
                if (floatingFocus && msg.message == WM_KEYDOWN && GetKeyState(VK_CONTROL) < 0) {
                    documentShortcut = msg.wParam == 'S' || msg.wParam == 'O' || msg.wParam == 'N' ||
                                       msg.wParam == 'P' || msg.wParam == 'W' || msg.wParam == VK_TAB;
                    if (msg.wParam == 'Z' || msg.wParam == 'Y') {
                        wchar_t type[16]{};
                        GetClassNameW(GetFocus(), type, ARRAYSIZE(type));
                        documentShortcut = lstrcmpiW(type, L"Edit") != 0;
                    }
                }
                if ((!floatingFocus || documentShortcut) && window.translate_shortcut(msg)) continue;
                if (msg.message == WM_KEYDOWN && msg.wParam == VK_TAB && IsDialogMessageW(window.hwnd, &msg)) {
                    window.scroll_to_floating_focus();
                    continue;
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            exit = result < 0 ? 1 : static_cast<int>(msg.wParam);
        }
    }
    Gdiplus::GdiplusShutdown(graphics);
    BufferedPaintUnInit();
    winrt::uninit_apartment();
    return exit;
}
