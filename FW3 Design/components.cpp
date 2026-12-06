#include "design.hpp"

#include <algorithm>

namespace fw3::design {
namespace {
using Icon = ui::ToolIcon;

constexpr ComponentInfo catalog[]{
    {L"search-toolbar", L"Search 검색 툴바", ComponentCategory::app},
    {L"search-results", L"Search 검색 결과 목록", ComponentCategory::app},
    {L"mail-sidebar", L"MailClient 메일함 사이드바", ComponentCategory::app},
    {L"image-toolbar", L"ImageView 이미지 툴바", ComponentCategory::app},
    {L"confirmation", L"확인 대화상자", ComponentCategory::feedback},
    {L"status-bar", L"상태 표시줄", ComponentCategory::feedback},
    {L"toggle", L"전환 스위치", ComponentCategory::input},
    {L"scrollbar-vertical", L"세로 스크롤바", ComponentCategory::navigation},
    {L"scrollbar-horizontal", L"가로 스크롤바", ComponentCategory::navigation},
    {L"scroll-view", L"스크롤 영역 (가로·세로)", ComponentCategory::navigation},
    {L"tabs", L"문서 탭", ComponentCategory::navigation},
    {L"folder-tree", L"폴더 트리", ComponentCategory::navigation},
    {L"pane-divider", L"창 분할선", ComponentCategory::navigation},
    {L"context-menu", L"컨텍스트 메뉴", ComponentCategory::navigation},
    {L"dropdown", L"드롭다운 선택", ComponentCategory::input},
    {L"checkbox", L"체크박스 (선택·미선택)", ComponentCategory::input},
    {L"radio", L"라디오 버튼 (선택·미선택)", ComponentCategory::input},
    {L"segmented", L"보기 전환 선택", ComponentCategory::input},
    {L"slider", L"슬라이더", ComponentCategory::input},
    {L"progress", L"진행 표시줄", ComponentCategory::feedback},
    {L"tooltip", L"툴팁", ComponentCategory::feedback},
    {L"text-area", L"여러 줄 입력란", ComponentCategory::input},
    {L"search-field", L"검색 입력란", ComponentCategory::input}
};
static_assert(std::size(catalog) == static_cast<std::size_t>(Component::count));

// Colors sampled from the FW3 UI_Core light palette for editable mockup shapes.
constexpr std::uint32_t canvas = 0xfff4f6fa, surface = 0xffffffff, subtle = 0xfff7f8fc,
                        line = 0xffdce2ed, ink = 0xff182337, accent = 0xff2452cd, selected = 0xffeaf0fc,
                        border = 0xff78869d, muted = 0xff526078;

struct Parts {
    std::vector<Shape> shapes;

    void box(int x, int y, int w, int h, const wchar_t* label, std::uint32_t fill,
             int radius = 0, std::optional<std::uint32_t> outline = {}) {
        auto shape = make_shape(Kind::quadrilateral, {static_cast<double>(x), static_cast<double>(y)}, w);
        shape.points[2].y = shape.points[3].y = y + h;
        shape.label = label;
        shape.radius = radius;
        shape.fillColor = fill;
        shape.strokeColor = outline;
        shapes.push_back(std::move(shape));
    }

    void text(int x, int y, int w, int h, const wchar_t* value, std::uint32_t fill = 0,
              bool center = false, int radius = 0) {
        box(x, y, w, h, value, fill, radius);
        shapes.back().text = value;
        shapes.back().textPlacement = center ? TextPlacement::center : TextPlacement::left;
    }

    void icon(int x, int y, Icon kind, const wchar_t* label, std::uint32_t color = ink) {
        auto shape = make_icon(kind, {static_cast<double>(x), static_cast<double>(y)}, 16);
        shape.strokeColor = color;
        shape.label = label;
        shapes.push_back(std::move(shape));
    }

    void circle(int x, int y, int diameter, const wchar_t* label, std::uint32_t fill,
                std::optional<std::uint32_t> stroke = {}) {
        auto dot = make_shape(Kind::ellipse, {static_cast<double>(x), static_cast<double>(y)}, diameter);
        dot.label = label;
        dot.fillColor = fill;
        dot.strokeColor = stroke;
        shapes.push_back(std::move(dot));
    }

    void segment(int x1, int y1, int x2, int y2, const wchar_t* label, std::uint32_t color = muted) {
        Shape shape{Kind::line, {Point{static_cast<double>(x1), static_cast<double>(y1)},
                                 Point{static_cast<double>(x2), static_cast<double>(y2)}}};
        shape.label = label;
        shape.strokeColor = color;
        shapes.push_back(std::move(shape));
    }

    void toggle(int x, int y) {
        box(x, y, 32, 18, L"스위치 켜짐", accent, 9);
        circle(x + 16, y + 2, 14, L"스위치 손잡이", surface);
    }

    void scrollbar(int x, int y, int length, bool vertical) {
        box(x, y, vertical ? 16 : length, vertical ? length : 16, L"스크롤 트랙", canvas);
        const int start = length / 4;
        const int thumb = length / 3;
        if (vertical) box(x + 5, y + start, 6, thumb, L"세로 스크롤 손잡이", border, 3);
        else box(x + start, y + 5, thumb, 6, L"가로 스크롤 손잡이", border, 3);
        for (const bool forward : {false, true}) {
            const int rise = forward ? 2 : -2;
            const auto label = forward ? (vertical ? L"아래로 스크롤" : L"오른쪽으로 스크롤")
                                       : (vertical ? L"위로 스크롤" : L"왼쪽으로 스크롤");
            const int cx = x + (!vertical && forward ? length - 8 : 8);
            const int cy = y + (vertical && forward ? length - 8 : 8);
            if (vertical) {
                segment(cx - 3, cy - rise, cx, cy + rise, label);
                segment(cx, cy + rise, cx + 3, cy - rise, label);
            } else {
                segment(cx - rise, cy - 3, cx + rise, cy, label);
                segment(cx + rise, cy, cx - rise, cy + 3, label);
            }
        }
    }
};
} // namespace

std::span<const ComponentInfo> component_catalog() { return catalog; }

const ComponentInfo& component_info(Component component) {
    static constexpr ComponentInfo custom{L"custom", L"객체 묶음", ComponentCategory::app};
    return component == Component::custom ? custom : catalog[static_cast<std::size_t>(component)];
}

std::optional<Component> parse_component(std::wstring_view key) {
    const auto found = std::ranges::find(catalog, key, &ComponentInfo::key);
    if (found == std::end(catalog)) return {};
    return static_cast<Component>(found - std::begin(catalog));
}

std::vector<Shape> make_component(Component component, Point origin) {
    Parts p;
    switch (component) {
    case Component::searchToolbar:
        p.box(0, 0, 642, 36, L"검색 툴바 배경", canvas, 5, line);
        p.icon(14, 10, Icon::folder, L"폴더 선택");
        p.toggle(47, 9);
        p.text(82, 4, 136, 28, L"하위 폴더 포함");
        p.box(224, 4, 208, 28, L"파일 검색 입력란", surface, 5, line);
        p.icon(232, 10, Icon::search, L"검색");
        p.text(250, 4, 178, 28, L"이름·경로 검색");
        p.box(440, 4, 120, 28, L"확장자 필터 입력란", surface, 5, line);
        p.text(442, 4, 116, 28, L"확장자");
        p.icon(579, 10, Icon::refresh, L"새로 고침");
        p.icon(612, 10, Icon::settings, L"설정");
        break;
    case Component::searchResults:
        p.box(0, 0, 900, 120, L"검색 결과 목록 배경", surface, 5, line);
        p.box(0, 0, 900, 30, L"열 제목 배경", subtle);
        p.box(1, 30, 898, 29, L"선택된 결과 행", selected);
        p.text(19, 1, 200, 27, L"이름");
        p.text(235, 1, 78, 27, L"확장자");
        p.text(320, 1, 83, 27, L"크기");
        p.text(414, 1, 205, 27, L"위치");
        p.text(650, 1, 112, 27, L"생성 날짜");
        p.text(770, 1, 112, 27, L"수정 날짜");
        p.icon(15, 37, Icon::files, L"파일");
        p.text(34, 31, 186, 27, L"기획서.pdf");
        p.text(235, 31, 76, 27, L"pdf");
        p.text(320, 31, 80, 27, L"820 KB");
        p.text(414, 31, 222, 27, L"문서 / 프로젝트");
        p.text(650, 31, 112, 27, L"2026-06-10");
        p.text(770, 31, 112, 27, L"2026-06-12");
        p.icon(15, 66, Icon::picture, L"이미지 파일");
        p.text(34, 60, 186, 27, L"시안.png");
        p.text(235, 60, 76, 27, L"png");
        p.text(320, 60, 80, 27, L"1.2 MB");
        p.text(414, 60, 222, 27, L"문서 / 프로젝트");
        p.text(650, 60, 112, 27, L"2026-06-11");
        p.text(770, 60, 112, 27, L"2026-06-12");
        p.scrollbar(883, 30, 89, true);
        break;
    case Component::mailSidebar:
        p.box(0, 0, 210, 198, L"메일함 사이드바 배경", surface, 6, line);
        p.icon(12, 11, Icon::chevronDown, L"메일 계정 펼침");
        p.text(30, 4, 158, 30, L"메일 계정");
        p.box(6, 36, 198, 29, L"선택된 받은 편지함 행", selected, 5);
        p.icon(21, 42, Icon::mailInbox, L"받은 메일");
        p.text(39, 36, 128, 28, L"받은 편지함");
        p.text(167, 41, 24, 19, L"3", selected, true, 8);
        p.icon(21, 73, Icon::mailDraft, L"초안 아이콘");
        p.text(39, 67, 155, 28, L"초안");
        p.icon(21, 104, Icon::mailSend, L"보낸 메일 아이콘");
        p.text(39, 98, 155, 28, L"보낸 편지함");
        p.icon(21, 135, Icon::archive, L"보관함 아이콘");
        p.text(39, 129, 155, 28, L"보관함");
        p.icon(21, 166, Icon::remove, L"휴지통 아이콘");
        p.text(39, 160, 155, 28, L"휴지통");
        p.scrollbar(193, 34, 163, true);
        break;
    case Component::imageToolbar:
        p.box(0, 0, 460, 36, L"이미지 툴바 배경", canvas, 5, line);
        p.icon(14, 10, Icon::folder, L"파일 열기");
        p.icon(44, 10, Icon::save, L"다른 이름으로 저장");
        p.icon(87, 10, Icon::previous, L"이전 이미지");
        p.icon(117, 10, Icon::next, L"다음 이미지");
        p.box(149, 4, 150, 28, L"현재 보기 선택", selected, 5);
        p.icon(156, 10, Icon::tiles, L"보기 아이콘");
        p.text(175, 4, 106, 28, L"이미지 보기");
        p.icon(281, 10, Icon::chevronDown, L"보기 메뉴 열기");
        p.icon(316, 10, Icon::zoomOut, L"작게");
        p.icon(347, 10, Icon::zoomIn, L"크게");
        p.icon(431, 10, Icon::settings, L"설정");
        break;
    case Component::confirmation:
        p.box(0, 0, 362, 162, L"확인 대화상자 배경", surface, 8, line);
        p.text(12, 7, 278, 28, L"변경 내용 저장");
        p.icon(332, 13, Icon::close, L"대화상자 닫기");
        p.icon(24, 68, Icon::help, L"확인 질문", accent);
        p.text(49, 61, 279, 30, L"현재 변경 내용을 저장할까요?");
        p.text(74, 113, 74, 29, L"저장", accent, true, 5);
        p.box(156, 113, 105, 29, L"저장 안 함 버튼", subtle, 5, line);
        p.text(156, 113, 105, 29, L"저장 안 함", 0, true);
        p.box(270, 113, 74, 29, L"취소 버튼", subtle, 5, line);
        p.text(270, 113, 74, 29, L"취소", 0, true);
        break;
    case Component::statusBar:
        p.box(0, 0, 500, 36, L"상태 표시줄 배경", canvas, 4, line);
        p.text(7, 4, 222, 28, L"24개 항목 · 1개 선택");
        p.icon(387, 10, Icon::zoomOut, L"축소");
        p.text(408, 4, 57, 28, L"100%", 0, true);
        p.icon(472, 10, Icon::zoomIn, L"확대");
        break;
    case Component::toggle:
        p.box(0, 0, 181, 36, L"전환 컨트롤 배경", canvas, 5);
        p.toggle(10, 9);
        p.text(46, 4, 132, 28, L"하위 폴더 포함");
        break;
    case Component::verticalScrollbar: p.scrollbar(0, 0, 186, true); break;
    case Component::horizontalScrollbar: p.scrollbar(0, 0, 220, false); break;
    case Component::scrollView:
        p.box(0, 0, 320, 186, L"스크롤 영역", surface, 4, line);
        p.text(14, 12, 247, 28, L"문서 보기");
        for (int i = 0; i < 4; ++i)
            p.box(26, 54 + i * 23, 244 - (i % 2) * 36, 3, L"본문 줄", line, 1);
        p.scrollbar(303, 1, 168, true);
        p.scrollbar(1, 169, 302, false);
        p.box(303, 169, 16, 16, L"스크롤 모서리", canvas);
        break;
    case Component::tabs:
        p.box(0, 0, 334, 34, L"문서 탭 표시줄", canvas);
        p.box(4, 3, 150, 28, L"활성 문서 탭", surface, 4, line);
        p.text(8, 3, 120, 28, L"기획서");
        p.icon(133, 9, Icon::close, L"활성 탭 닫기");
        p.text(162, 3, 119, 28, L"검토 문서");
        p.icon(283, 9, Icon::close, L"탭 닫기");
        p.icon(313, 9, Icon::add, L"새 문서 탭");
        break;
    case Component::folderTree:
        p.box(0, 0, 220, 139, L"폴더 트리 영역", surface, 4, line);
        p.icon(11, 11, Icon::chevronDown, L"폴더 펼침");
        p.icon(33, 11, Icon::folder, L"상위 폴더 아이콘");
        p.text(51, 5, 150, 28, L"프로젝트");
        p.segment(19, 29, 19, 81, L"트리 연결선", line);
        p.box(24, 35, 189, 26, L"선택 폴더 행", selected, 4);
        p.icon(34, 40, Icon::folder, L"선택 폴더 아이콘", accent);
        p.text(52, 34, 144, 28, L"문서");
        p.icon(34, 68, Icon::folder, L"하위 폴더 아이콘");
        p.text(52, 61, 144, 28, L"이미지");
        break;
    case Component::paneDivider:
        p.box(0, 0, 8, 186, L"분할선 배경", canvas);
        p.box(3, 0, 1, 186, L"창 분할선", line);
        p.box(3, 87, 1, 12, L"분할선 손잡이", muted);
        break;
    case Component::contextMenu:
        p.box(0, 0, 233, 123, L"컨텍스트 메뉴 배경", surface, 5, line);
        p.box(4, 5, 224, 30, L"가리킨 메뉴 항목", selected, 4);
        p.icon(12, 12, Icon::folder, L"폴더 열기 아이콘");
        p.text(32, 6, 165, 29, L"폴더 열기");
        p.icon(12, 46, Icon::clipboard, L"경로 복사 아이콘");
        p.text(32, 40, 165, 29, L"경로 복사");
        p.box(8, 76, 217, 1, L"메뉴 구분선", line);
        p.icon(12, 90, Icon::settings, L"속성 아이콘");
        p.text(32, 84, 165, 29, L"속성");
        break;
    case Component::dropdown:
        p.box(0, 0, 198, 35, L"선택 입력란", surface, 4, line);
        p.text(1, 2, 157, 30, L"본문 형식");
        p.icon(171, 9, Icon::chevronDown, L"선택 목록 펼치기");
        break;
    case Component::checkbox:
        p.box(0, 0, 192, 66, L"체크박스 영역", canvas, 5);
        p.box(10, 8, 16, 16, L"선택된 체크박스", accent, 3);
        p.icon(10, 8, Icon::apply, L"체크 표시", surface);
        p.text(30, 2, 154, 28, L"선택됨");
        p.box(10, 40, 16, 16, L"빈 체크박스", surface, 3, border);
        p.text(30, 34, 154, 28, L"선택 안 함");
        break;
    case Component::radio:
        p.box(0, 0, 192, 66, L"라디오 버튼 영역", canvas, 5);
        p.circle(10, 8, 16, L"선택 라디오 테두리", surface, accent);
        p.circle(14, 12, 8, L"선택 표시", accent);
        p.text(30, 2, 154, 28, L"텍스트");
        p.circle(10, 40, 16, L"미선택 라디오", surface, border);
        p.text(30, 34, 154, 28, L"HTML");
        break;
    case Component::segmented:
        p.box(0, 0, 242, 36, L"보기 선택 배경", canvas, 5, line);
        p.box(4, 4, 114, 28, L"선택된 보기", selected, 4);
        p.icon(12, 10, Icon::columns, L"파일 목록 아이콘");
        p.text(22, 4, 100, 28, L"파일 목록");
        p.icon(130, 10, Icon::tree, L"폴더 트리 아이콘");
        p.text(149, 4, 89, 28, L"폴더 트리");
        break;
    case Component::slider:
        p.box(0, 0, 218, 37, L"슬라이더 영역", surface, 5);
        p.box(12, 17, 193, 3, L"슬라이더 트랙", border);
        p.box(12, 17, 122, 3, L"슬라이더 값", accent);
        p.circle(128, 13, 11, L"슬라이더 손잡이", accent);
        break;
    case Component::progress:
        p.box(0, 0, 260, 57, L"진행 표시 영역", surface, 5);
        p.text(5, 2, 180, 28, L"압축 중");
        p.text(192, 2, 56, 28, L"64%", 0, true);
        p.box(12, 36, 236, 10, L"진행 트랙", line, 4);
        p.box(12, 36, 151, 10, L"완료된 범위", accent, 4);
        break;
    case Component::tooltip:
        p.box(0, 0, 166, 29, L"툴팁 배경", surface, 4, border);
        p.text(0, 0, 166, 29, L"파일 열기 (Ctrl+O)", 0, true);
        break;
    case Component::textArea:
        p.box(0, 0, 278, 114, L"여러 줄 입력란 배경", surface, 4, line);
        p.text(7, 8, 238, 24, L"첫 번째 문장");
        p.text(7, 36, 238, 24, L"두 번째 문장");
        p.scrollbar(261, 1, 112, true);
        break;
    case Component::searchField:
        p.box(0, 0, 241, 32, L"검색 입력란 배경", surface, 5, line);
        p.icon(9, 8, Icon::search, L"검색 아이콘");
        p.text(26, 1, 179, 30, L"이름·경로 검색");
        p.icon(215, 8, Icon::close, L"검색어 지우기");
        break;
    case Component::count: case Component::custom: return {};
    }
    const auto group = std::make_shared<const Component>(component);
    for (auto& part : p.shapes) {
        move(part, origin);
        if (!valid(part)) return {};
        part.component = group;
    }
    return std::move(p.shapes);
}
} // namespace fw3::design
