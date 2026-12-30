#include "mail_document.hpp"
#include "Fw3AddressBook.hpp"
#include "Fw3Cli.hpp"
#include "Fw3DocumentUi.hpp"
#include "Fw3MailDocument.hpp"
#include "Fw3MailAttachment.hpp"
#include "Fw3MailPreview.hpp"
#include "Fw3MailRecipients.hpp"
#include "Fw3ColorPicker.hpp"
#include "Fw3Data.hpp"
#include "Fw3Save.hpp"
#include <commdlg.h>
#include <imm.h>
#include <objbase.h>
#include <richole.h>
#include <tom.h>
#include <wrl/client.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <spellcheck.h>
#include <windowsx.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cwctype>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <thread>
#include <tuple>

namespace docedit {
namespace {
namespace ui = fw3::ui;
namespace wire = fw3::maildoc;
constexpr auto className = L"FW3DocEditMailDocument";
constexpr auto windowTitle = L"메일 작성";
constexpr UINT finished = WM_APP + 41;
constexpr UINT fontWheel = WM_APP + 42;
constexpr UINT confirmPendingSend = WM_APP + 43;
constexpr UINT suggestionsReady = WM_APP + 44;
constexpr UINT fitComposeBody = WM_APP + 45;
constexpr UINT resizeReplyBody = WM_APP + 46;
constexpr UINT_PTR suggestionTimer = 51;
constexpr UINT_PTR draftTimer = 52;
constexpr UINT draftInterval = 3*60*1000;
constexpr GUID attachDialog{0x80c797e1,0x7b92,0x4fd4,{0xb0,0xe9,0x98,0x71,0x73,0x40,0x2b,0xfd}};
constexpr GUID inlineImageDialog{0xe115ff5d,0xab79,0x4e04,{0x9c,0xe1,0x8b,0xee,0x9a,0xce,0x62,0x0f}};
enum Command { saveDraft = 301, sendMail, attach, removeFile, extract, format, body, files,
    to, cc, bcc, subject, pickTo, insertImage, contactSuggestions, undoEdit, redoEdit,
    cutText, copyText, pasteText, selectText, boldText, italicText, underlineText, strikeText, superscriptText, subscriptText,
    alignLeft, alignCenter, alignRight, insertTable, insertRule, insertSymbol, sizeField = insertSymbol + 2, textColor = sizeField + 2,
    cellBackground, cellPadding, highlightText, bulletParagraph, numberedParagraph, fontFamily, insertLink,
    decreaseIndent, increaseIndent, lineSpacing, lineSpacingSingle, lineSpacing115, lineSpacing125,
    lineSpacing150, lineSpacing200, textColorPalette, highlightPalette, copyTextFormat, resizeInlineImage,
    openAttachment, clearTextFormat, restoreInlineImage, pastePlainText, insertSignature = pastePlainText + 2,
    findBody = insertSignature + 2, replaceBody, searchBody, composeSettings, rememberComposeFormat, resetComposeFormat, tableBorder,
    checkSpelling, chooseSender, pasteTableData, recoverDraft, editImageDescription, spellingOptions,
    rememberReplyFormat, resetReplyFormat, composeStatus, pickCc, pickBcc };
HACCEL create_compose_accelerators() {
    ACCEL keys[]{{FVIRTKEY|FCONTROL,'S',saveDraft},{FVIRTKEY|FCONTROL,VK_RETURN,sendMail}};
    return CreateAcceleratorTableW(keys,static_cast<int>(std::size(keys)));
}
constexpr std::wstring_view richOpen = L"<!doctype html><html><body><!--FW3 Document Edit-->";
constexpr std::wstring_view richClose = L"</body></html>";
using wire::editableBegin;
using wire::editableEnd;
constexpr DWORD textStyles = CFM_BOLD | CFM_ITALIC | CFM_UNDERLINE | CFM_STRIKEOUT | CFM_SUBSCRIPT;
constexpr DWORD copiedTextFormats = textStyles | CFM_FACE | CFM_SIZE | CFM_COLOR | CFM_BACKCOLOR;
constexpr auto formatCopyHint = L"서식을 적용할 텍스트를 선택하세요. Esc로 취소할 수 있습니다.";
constexpr std::array styleEffects{CFE_BOLD,CFE_ITALIC,CFE_UNDERLINE,CFE_STRIKEOUT,CFE_SUPERSCRIPT,CFE_SUBSCRIPT};
constexpr std::wstring_view styleTags[]{L"b",L"i",L"u",L"s",L"sup",L"sub"};
constexpr std::array<WORD,3> alignments{PFA_LEFT,PFA_CENTER,PFA_RIGHT};
constexpr std::array<std::wstring_view,3> alignmentHtml{L"left",L"center",L"right"};
enum CellAlignment : unsigned { cellTop, cellMiddle, cellBottom };
constexpr std::array<std::wstring_view,3> cellAlignmentHtml{L"top",L"middle",L"bottom"};
constexpr const char* cellAlignmentRtf[]{"\\clvertalt","\\clvertalc","\\clvertalb"};
constexpr std::array spacingPercents{100,115,125,150,200};
constexpr int indentStep = 18, maximumIndent = 216;
constexpr LONG listStartIndent = 455, listHangingIndent = 280;
constexpr float listLeftIndent = (listStartIndent-listHangingIndent)/20.0f;
constexpr DWORD ruleTag = MAXDWORD;
// Keep display width on each OLE occurrence so copies of the same CID can have different widths.
constexpr unsigned maxLayoutSide = 16384;
constexpr unsigned imageWidthShift = 20;
constexpr DWORD sizedImageFlag = 1u << (imageWidthShift-1);
constexpr DWORD imageIndexMask = sizedImageFlag-1;
constexpr DWORD image_index(DWORD tag) { return tag == ruleTag ? 0 : tag & imageIndexMask; }
constexpr unsigned image_width(DWORD tag) { return tag >> imageWidthShift; }
constexpr DWORD image_tag(size_t index,unsigned width) { return static_cast<DWORD>(index+1) | (width << imageWidthShift); }
using ImageDescription = std::shared_ptr<const std::wstring>;
struct SizedImage { size_t index; unsigned width, height; ImageDescription description; };
SizedImage image_size(DWORD tag,std::span<const SizedImage> sizes) {
    const auto index = image_index(tag);
    if (index && (tag & sizedImageFlag)) return index <= sizes.size() ? sizes[index-1] : SizedImage{};
    return {index,image_width(tag),0};
}
unsigned parse_image_width(std::wstring_view digits) {
    if (digits.empty() || digits.size() > 5) return 0;
    unsigned width{};
    for (auto digit : digits) {
        if (digit < L'0' || digit > L'9') return 0;
        width = width*10+digit-L'0';
    }
    return width <= maxLayoutSide ? width : 0;
}
constexpr int minimumFontSize = 8, maximumFontSize = 72;
constexpr int fontPresets[]{8,9,10,11,12,14,16,18,20,22,24,26,28,36,48,72};
constexpr wchar_t richMarker = 0xe123;
constexpr int twipsPerPixel = 15;
constexpr int maximumBorderWidth = 12*twipsPerPixel;
struct CellBorder { int width = twipsPerPixel; COLORREF color = CLR_INVALID; };
struct CellBorderSide {
    SHORT TABLECELLPARMS::*width;
    COLORREF TABLECELLPARMS::*color;
    std::wstring_view css;
    std::string_view rtf;
};
constexpr CellBorderSide cellBorderSides[]{
    {&TABLECELLPARMS::dxBrdrLeft,&TABLECELLPARMS::crBrdrLeft,L";border-left:","\\clbrdrl"},
    {&TABLECELLPARMS::dyBrdrTop,&TABLECELLPARMS::crBrdrTop,L";border-top:","\\clbrdrt"},
    {&TABLECELLPARMS::dxBrdrRight,&TABLECELLPARMS::crBrdrRight,L";border-right:","\\clbrdrr"},
    {&TABLECELLPARMS::dyBrdrBottom,&TABLECELLPARMS::crBrdrBottom,L";border-bottom:","\\clbrdrb"},
};
constexpr std::wstring_view legacyTable = L"<table border=\"1\" cellpadding=\"4\" cellspacing=\"0\">";
constexpr std::wstring_view styledTable = L"<table border=\"0\" cellpadding=\"4\" cellspacing=\"0\" style=\"border-collapse:collapse\">";
constexpr LONG minimumCellWidth = 315, maximumCellWidth = 28800;
constexpr LONG maximumStoredCellWidth = 9999*twipsPerPixel;
constexpr LONG maximumRowHeight = 21600, maximumCellMargin = 450;

std::wstring rgb_hex(COLORREF color) {
    wchar_t buffer[7]{};
    swprintf_s(buffer,L"%02X%02X%02X",GetRValue(color),GetGValue(color),GetBValue(color));
    return buffer;
}

bool new_attachment(const wire::Attachment& item) {
    return item.index == wire::newFile || item.index == wire::newInlineImage;
}

std::string_view attachment_path(const wire::Attachment& item) {
    const std::string_view value(item.value);
    return item.index == wire::newInlineImage ? value.substr(value.find('\n') + 1) : value;
}

std::wstring html_text(std::wstring_view text,bool body = false,wchar_t previous = L'\r') {
    std::wstring result;
    for (size_t i = 0; i < text.size(); ++i) {
        switch (text[i]) {
        case L'&': result += L"&amp;"; break;
        case L'<': result += L"&lt;"; break;
        case L'>': result += L"&gt;"; break;
        case L'"': result += L"&quot;"; break;
        case L'\t':
            if (body) result += L"&nbsp;&nbsp;&nbsp;&nbsp;";
            else result += L'\t';
            break;
        case L' ':
            if (body && std::wstring_view(L" \r\n\v\t").find(previous) != std::wstring_view::npos)
                result += L"&nbsp;";
            else result += L' ';
            break;
        case L'\r': if (i + 1 < text.size() && text[i + 1] == L'\n') ++i; [[fallthrough]];
        // RichEdit keeps a manual line break (Shift+Enter) as U+000B.
        case L'\v':
        case L'\n': result += L"<br>\r\n"; break;
        default: result += text[i]; break;
        }
        previous = text[i];
    }
    return result;
}

struct TextRun {
    std::wstring content;
    DWORD effects{};
    std::wstring imageId;
    enum Kind { text, paragraph, endParagraph, row, startCell, cell, endRow, rule, listItem, endListItem } kind = text;
    int value{}, points{};
    COLORREF color = CLR_INVALID, highlight = CLR_INVALID;
    std::wstring face, href;
    int indent{}, spacing = 100;
    int verticalMerge{};
    unsigned imageWidth{}, imageHeight{};
    ImageDescription imageDescription;
    CellAlignment cellAlignment = cellTop;
    std::array<CellBorder,std::size(cellBorderSides)> borders{};
};
constexpr std::wstring_view coveredCell = L"<!--FW3 covered cell ";

bool read_paragraph_style(std::wstring_view style,TextRun& run,WORD& alignment) {
    while (!style.empty()) {
        const auto split = style.find(L';');
        auto property = style.substr(0,split);
        if (property.starts_with(L"text-align:")) {
            const auto found = std::ranges::find(alignmentHtml,property.substr(11));
            if (found == alignmentHtml.end()) return false;
            alignment = alignments[found-alignmentHtml.begin()];
        } else if (property.starts_with(L"margin-left:") && property.ends_with(L"pt")) {
            const auto value = property.substr(12,property.size()-14);
            if (value.empty() || value.size() > 3 ||
                !std::ranges::all_of(value,[](wchar_t ch) { return ch >= L'0' && ch <= L'9'; })) return false;
            run.indent = 0;
            for (const auto digit : value) run.indent = run.indent*10 + digit-L'0';
            if (run.indent > maximumIndent) return false;
        } else if (property.starts_with(L"line-height:") && property.ends_with(L"%")) {
            const auto value = property.substr(12,property.size()-13);
            const auto found = std::ranges::find_if(spacingPercents,[&](int percent) {
                return std::to_wstring(percent) == value;
            });
            if (found == spacingPercents.end()) return false;
            run.spacing = *found;
        } else if (property != L"margin-top:0" && property != L"margin-bottom:0") return false;
        if (split == style.npos) break;
        style.remove_prefix(split+1);
    }
    return true;
}

bool valid_face(std::wstring_view face) {
    return !face.empty() && face.size() < LF_FACESIZE && face.find_first_of(L"\"'\\;{}<>") == face.npos &&
        std::ranges::all_of(face,[](wchar_t ch) { return ch >= 32; });
}

bool valid_link(std::wstring_view link) {
    const auto scheme = link.find(L':');
    if (scheme == link.npos || scheme > 6 || link.size() > 2048) return false;
    const auto is = [&](std::wstring_view value) {
        return scheme == value.size() && CompareStringOrdinal(link.data(),static_cast<int>(scheme),
            value.data(),static_cast<int>(value.size()),TRUE) == CSTR_EQUAL;
    };
    const auto address = link.substr(scheme+1);
    if (is(L"http") || is(L"https")) {
        if (!address.starts_with(L"//") || address.size() <= 2 || address[2] == L'/' ||
            address[2] == L'?' || address[2] == L'#') return false;
    } else if (!is(L"mailto") || address.find(L'@') == address.npos) return false;
    return link.find_first_of(L"\"<>\\") == link.npos &&
        std::ranges::none_of(link,[](wchar_t ch) { return ch <= 32 || ch == 127 || iswspace(ch); });
}

std::optional<std::wstring> html_attribute(std::wstring_view input) {
    std::wstring value;
    while (!input.empty()) {
        if (!input.starts_with(L"&")) {
            value += input.front();
            input.remove_prefix(1);
            continue;
        }
        constexpr std::pair<std::wstring_view,wchar_t> entities[]{
            {L"&amp;",L'&'},{L"&quot;",L'"'},{L"&lt;",L'<'},{L"&gt;",L'>'}};
        const auto found = std::ranges::find_if(entities,[&](const auto& item) { return input.starts_with(item.first); });
        if (found == std::end(entities)) return std::nullopt;
        value += found->second;
        input.remove_prefix(found->first.size());
    }
    return value;
}

std::optional<COLORREF> read_rgb(std::wstring_view text) {
    if (text.size() != 6) return std::nullopt;
    COLORREF parsed{};
    for (size_t i = 0; i < text.size(); ++i) {
        const auto ch = towupper(text[i]);
        const int digit = ch >= L'0' && ch <= L'9' ? ch-L'0' : ch >= L'A' && ch <= L'F' ? ch-L'A'+10 : -1;
        if (digit < 0) return std::nullopt;
        parsed |= static_cast<DWORD>(digit) << (8*(i/2)+(i%2 == 0 ? 4 : 0));
    }
    return parsed;
}

bool take_pixels(std::wstring_view& input,std::wstring_view prefix,LONG maximum,int& twips) {
    if (!input.starts_with(prefix)) return false;
    const auto end = input.find(L"px",prefix.size());
    if (end == input.npos || end <= prefix.size() || end-prefix.size() > 4) return false;
    int pixels{};
    for (auto digit : input.substr(prefix.size(),end-prefix.size())) {
        if (digit < L'0' || digit > L'9') return false;
        pixels = pixels*10 + digit-L'0';
    }
    twips = pixels*twipsPerPixel;
    if (twips > maximum) return false;
    input.remove_prefix(end+2);
    return true;
}

struct TableRow {
    TABLEROWPARMS row{sizeof(TABLEROWPARMS),sizeof(TABLECELLPARMS),63,1};
    std::array<TABLECELLPARMS,63> cells{};

    bool read(HWND edit,LONG start) {
        row.cCell = static_cast<BYTE>(cells.size());
        row.cpStartRow = start;
        return SendMessageW(edit,EM_GETTABLEPARMS,reinterpret_cast<WPARAM>(&row),
            reinterpret_cast<LPARAM>(cells.data())) == S_OK;
    }
    bool write(HWND edit) {
        row.cRow = 1;
        row.fIdentCells = 0;
        return SendMessageW(edit,EM_SETTABLEPARMS,reinterpret_cast<WPARAM>(&row),
            reinterpret_cast<LPARAM>(cells.data())) == S_OK;
    }
    bool insert_cell(HWND edit,unsigned index,TABLECELLPARMS cell) {
        if (row.cCell == cells.size() || index > row.cCell) return false;
        std::move_backward(cells.begin()+index,cells.begin()+row.cCell,cells.begin()+row.cCell+1);
        cells[index] = cell;
        row.iCell = static_cast<BYTE>(index);
        ++row.cCell;
        return write(edit);
    }
    bool delete_cell(HWND edit,unsigned index) {
        if (row.cCell <= 1 || index >= row.cCell) return false;
        std::move(cells.begin()+index+1,cells.begin()+row.cCell,cells.begin()+index);
        row.iCell = static_cast<BYTE>(index);
        --row.cCell;
        return write(edit);
    }
    bool insert_row(HWND edit,LONG position) {
        row.cpStartRow = position;
        row.cRow = 1;
        row.fIdentCells = 0;
        for (auto& cell : std::span(cells).first(row.cCell))
            cell.fMergeTop = cell.fMergePrev = 0;
        return SendMessageW(edit,EM_INSERTTABLE,reinterpret_cast<WPARAM>(&row),
            reinterpret_cast<LPARAM>(cells.data())) == S_OK;
    }
};

using Microsoft::WRL::ComPtr;

ComPtr<ISpellChecker> compose_spell_checker(std::wstring& language) {
    ComPtr<ISpellCheckerFactory> factory;
    if (FAILED(CoCreateInstance(__uuidof(SpellCheckerFactory),nullptr,CLSCTX_INPROC_SERVER | CLSCTX_LOCAL_SERVER,
        IID_PPV_ARGS(factory.GetAddressOf())))) return {};
    wchar_t keyboard[LOCALE_NAME_MAX_LENGTH]{}, system[LOCALE_NAME_MAX_LENGTH]{};
    LCIDToLocaleName(MAKELCID(LOWORD(reinterpret_cast<ULONG_PTR>(GetKeyboardLayout(0))),SORT_DEFAULT),
        keyboard,LOCALE_NAME_MAX_LENGTH,0);
    GetUserDefaultLocaleName(system,LOCALE_NAME_MAX_LENGTH);
    for (const wchar_t* candidate : {static_cast<const wchar_t*>(keyboard),
                                    static_cast<const wchar_t*>(system),L"en-US"}) {
        ComPtr<ISpellChecker> checker;
        if (*candidate && SUCCEEDED(factory->CreateSpellChecker(candidate,&checker)) && checker) {
            language = candidate;
            return checker;
        }
    }
    return {};
}

struct SpellingIssue {
    LONG start, end;
    std::wstring word;
    CORRECTIVE_ACTION action;
    std::wstring replacement;
};

std::optional<SpellingIssue> next_spelling_issue(std::wstring text,ISpellChecker& checker,LONG start,LONG end) {
    const auto length = static_cast<LONG>(text.size());
    start = std::clamp(start,0L,length);
    end = std::clamp(end,start,length);
    if (start == end) return {};
    // Keep character positions aligned with RichEdit's embedded objects and table marks.
    for (auto& ch : text)
        if (ch == 0xfffc || (ch < L' ' && ch != L'\r' && ch != L'\n')) ch = L' ';
    ComPtr<IEnumSpellingError> errors;
    if (FAILED(checker.Check(text.c_str(),&errors)) || !errors) throw Error(L"맞춤법을 검사하지 못했습니다.");
    ComPtr<ISpellingError> error;
    while (errors->Next(error.ReleaseAndGetAddressOf()) == S_OK && error) {
        ULONG first{}, count{};
        CORRECTIVE_ACTION action{};
        if (FAILED(error->get_StartIndex(&first)) || FAILED(error->get_Length(&count)) ||
            FAILED(error->get_CorrectiveAction(&action)) || action == CORRECTIVE_ACTION_NONE ||
            first < static_cast<ULONG>(start) || first >= static_cast<ULONG>(end) || !count ||
            count > static_cast<ULONG>(length)-first) continue;
        LPWSTR replacement{};
        if (action == CORRECTIVE_ACTION_REPLACE && FAILED(error->get_Replacement(&replacement))) continue;
        const std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> owned(replacement,CoTaskMemFree);
        return SpellingIssue{static_cast<LONG>(first),static_cast<LONG>(first+count),
            text.substr(first,count),action,replacement ? replacement : L""};
    }
    return {};
}

ComPtr<ITextDocument> rich_document(HWND edit) {
    ComPtr<IRichEditOle> ole;
    SendMessageW(edit,EM_GETOLEINTERFACE,0,reinterpret_cast<LPARAM>(ole.GetAddressOf()));
    ComPtr<ITextDocument> document;
    if (ole) ole.As(&document);
    return document;
}

std::optional<CHARRANGE> expanded_range(ITextRange& range,LONG position,LONG unit) {
    long moved{};
    CHARRANGE bounds{};
    if (FAILED(range.SetRange(position,position)) || FAILED(range.Expand(unit,&moved)) ||
        FAILED(range.GetStart(&bounds.cpMin)) || FAILED(range.GetEnd(&bounds.cpMax)) ||
        bounds.cpMin >= bounds.cpMax) return std::nullopt;
    return bounds;
}

std::vector<CHARRANGE> table_rows(ITextRange& range,LONG position) {
    std::vector<CHARRANGE> rows;
    if (const auto table = expanded_range(range,position,tomTable)) {
        for (auto cp = table->cpMin; cp < table->cpMax;) {
            const auto row = expanded_range(range,cp,tomRow);
            if (!row || row->cpMin != cp) break;
            rows.push_back(*row);
            cp = row->cpMax;
        }
    }
    return rows;
}

std::vector<CHARRANGE> table_cells(ITextRange& range,const CHARRANGE& row,unsigned count) {
    std::vector<CHARRANGE> cells;
    for (LONG cp = row.cpMin+2; cells.size() < count;) {
        const auto cell = expanded_range(range,cp,tomCell);
        if (!cell || cell->cpMin != cp || cell->cpMax > row.cpMax) break;
        cells.push_back(*cell);
        cp = cell->cpMax;
    }
    return cells;
}

using CellEdges = std::pair<LONG,LONG>;

CellEdges cell_edges(const TableRow& row,unsigned column) {
    LONG left = row.row.dxIndent;
    for (unsigned i = 0; i < column; ++i) left += row.cells[i].dxWidth;
    return {left,left+row.cells[column].dxWidth};
}

std::optional<unsigned> cell_at_edges(const TableRow& row,CellEdges edges) {
    LONG left = row.row.dxIndent;
    for (unsigned i = 0; i < row.row.cCell; ++i) {
        const LONG right = left + row.cells[i].dxWidth;
        if (CellEdges{left,right} == edges) return i;
        left = right;
    }
    return std::nullopt;
}

bool has_vertical_merge(const TableRow& row) {
    return std::any_of(row.cells.begin(),row.cells.begin()+row.row.cCell,
        [](const auto& cell) { return cell.fMergeTop || cell.fMergePrev; });
}

bool continues_vertical_merge(const TableRow& row) {
    return std::any_of(row.cells.begin(),row.cells.begin()+row.row.cCell,
        [](const auto& cell) { return cell.fMergePrev; });
}

bool set_vertical_merge(ITextRange& range,LONG rowStart,unsigned column,long flags) {
    ComPtr<ITextRange2> rich;
    ComPtr<ITextRow> row;
    long count{};
    return SUCCEEDED(range.SetRange(rowStart,rowStart)) && SUCCEEDED(range.QueryInterface(IID_PPV_ARGS(&rich))) &&
        SUCCEEDED(rich->GetRow(&row)) && row && SUCCEEDED(row->GetCellCount(&count)) &&
        column < static_cast<unsigned>(count) && SUCCEEDED(row->SetCellIndex(column)) &&
        SUCCEEDED(row->SetCellMergeFlags(flags)) && row->Apply(1,tomRowApplyDefault) == S_OK;
}

enum class TableCommand : UINT {
    rowAbove = 1, rowBelow, columnLeft, columnRight, deleteRow, deleteColumn, deleteTable,
    merge, split, equalColumns, equalRows, mergeBelow, splitVertical, alignTop, alignMiddle, alignBottom,
};

std::optional<POINT> rich_point(ITextRange& range,LONG position,LONG align) {
    POINT point{};
    if (FAILED(range.SetRange(position,position)) ||
        range.GetPoint(tomStart|tomClientCoord|tomAllowOffClient|align,&point.x,&point.y) != S_OK) return std::nullopt;
    return point;
}

std::optional<std::vector<TextRun>> read_rich_body(std::wstring_view html) {
    constexpr std::wstring_view olderBody = L"<html><body>";
    if (!html.ends_with(richClose)) return std::nullopt;
    if (html.starts_with(richOpen)) html.remove_prefix(richOpen.size());
    else if (html.starts_with(olderBody)) html.remove_prefix(olderBody.size());
    else return std::nullopt;
    html.remove_suffix(richClose.size());
    std::vector<TextRun> runs;
    DWORD effects{};
    int points = 0;
    int list = 0;
    COLORREF color = CLR_INVALID, highlight = CLR_INVALID;
    std::wstring face, href;
    std::vector<std::tuple<int,COLORREF,COLORREF,std::wstring>> spans;
    const auto append = [&](wchar_t ch) {
        if (runs.empty() || runs.back().effects != effects || !runs.back().imageId.empty() ||
            runs.back().kind != TextRun::text || runs.back().points != points || runs.back().color != color ||
            runs.back().highlight != highlight || runs.back().face != face || runs.back().href != href)
            runs.push_back({{},effects,{},TextRun::text,0,points,color,highlight,face,href});
        runs.back().content += ch;
    };
    while (!html.empty()) {
        constexpr std::wstring_view linkStart = L"<a href=\"";
        constexpr std::wstring_view faceStart = L"<span style=\"font-family:'";
        if (html.starts_with(linkStart) || html.starts_with(faceStart)) {
            const bool link = html.starts_with(linkStart);
            const auto start = link ? linkStart : faceStart;
            const std::wstring_view terminator = link ? L"\">" : L"'\">";
            const auto end = html.find(terminator,start.size());
            if (end == html.npos || end-start.size() > 12288) return std::nullopt;
            auto value = html_attribute(html.substr(start.size(),end-start.size()));
            if (!value) return std::nullopt;
            if (link) {
                if (!href.empty() || !valid_link(*value)) return std::nullopt;
                href = std::move(*value);
            } else {
                if (!valid_face(*value)) return std::nullopt;
                spans.emplace_back(points,color,highlight,face);
                face = std::move(*value);
            }
            html.remove_prefix(end+terminator.size());
            continue;
        }
        if (html.starts_with(L"</a>")) {
            if (href.empty()) return std::nullopt;
            href.clear();
            html.remove_prefix(4);
            continue;
        }
        if (html.starts_with(L"<br>\r\n")) { append(L'\r'); html.remove_prefix(6); continue; }
        if (html.starts_with(L"<br>")) { append(L'\r'); html.remove_prefix(4); continue; }
        if (html.starts_with(L"<ul>") || html.starts_with(L"<ol>")) {
            list = html[1] == L'u' ? PFN_BULLET : PFN_ARABIC;
            html.remove_prefix(4);
            continue;
        }
        if (html.starts_with(L"</ul>") || html.starts_with(L"</ol>")) {
            list = 0;
            html.remove_prefix(5);
            continue;
        }
        const bool listEntry = list && (html.starts_with(L"<li>") || html.starts_with(L"<li style=\""));
        if (listEntry || html.starts_with(L"<p style=\"")) {
            WORD alignment = PFA_LEFT;
            TextRun run{{},0,{},listEntry ? TextRun::listItem : TextRun::paragraph};
            size_t length = 4; // Bare list item.
            if (!html.starts_with(L"<li>")) {
                const size_t prefix = listEntry ? 11 : 10;
                const auto end = html.find(L"\">",prefix);
                if (end == html.npos || end-prefix > 128 ||
                    !read_paragraph_style(html.substr(prefix,end-prefix),run,alignment)) return std::nullopt;
                length = end+2;
            }
            run.value = listEntry ? list : alignment;
            if (listEntry) run.points = alignment;
            runs.push_back(std::move(run));
            html.remove_prefix(length);
            continue;
        }
        if (list && html.starts_with(L"</li>")) {
            runs.push_back({{},0,{},TextRun::endListItem});
            html.remove_prefix(5);
            continue;
        }
        constexpr std::wstring_view size = L"<span style=\"font-size:";
        if (html.starts_with(size)) {
            const auto close = html.find(L"pt\">",size.size());
            if (close == html.npos || close-size.size() > 2) return std::nullopt;
            spans.emplace_back(points,color,highlight,face);
            points = 0;
            for (const auto digit : html.substr(size.size(),close-size.size())) {
                if (digit < L'0' || digit > L'9') return std::nullopt;
                points = points*10 + digit-L'0';
            }
            if (points < minimumFontSize || points > maximumFontSize) return std::nullopt;
            html.remove_prefix(close+4);
            continue;
        }
        constexpr std::wstring_view colorStart = L"<span style=\"color:#";
        constexpr std::wstring_view highlightStart = L"<span style=\"background-color:#";
        const bool background = html.starts_with(highlightStart);
        if (background || html.starts_with(colorStart)) {
            const auto length = background ? highlightStart.size() : colorStart.size();
            if (html.size() < length+8 || html.substr(length+6,2) != L"\">")
                return std::nullopt;
            const auto parsed = read_rgb(html.substr(length,6));
            if (!parsed) return std::nullopt;
            spans.emplace_back(points,color,highlight,face);
            (background ? highlight : color) = *parsed;
            html.remove_prefix(length+8);
            continue;
        }
        if (html.starts_with(L"</span>")) {
            if (spans.empty()) return std::nullopt;
            std::tie(points,color,highlight,face) = std::move(spans.back());
            spans.pop_back();
            html.remove_prefix(7);
            continue;
        }
        if (html.starts_with(legacyTable) || html.starts_with(styledTable)) {
            html.remove_prefix(html.starts_with(legacyTable) ? legacyTable.size() : styledTable.size());
            continue;
        }
        if (html.starts_with(L"</table>")) { html.remove_prefix(8); continue; }
        if (html.starts_with(L"<td>")) {
            runs.push_back({{},0,{},TextRun::startCell,0,-1});
            html.remove_prefix(4);
            continue;
        }
        if (html.starts_with(L"<tr style=\"height:")) {
            TextRun rowRun{{},0,{},TextRun::row};
            if (!take_pixels(html,L"<tr style=\"height:",maximumRowHeight,rowRun.value) ||
                !html.starts_with(L"\">")) return std::nullopt;
            runs.push_back(std::move(rowRun));
            html.remove_prefix(2);
            continue;
        }
        const bool covered = html.starts_with(coveredCell);
        if (covered) html.remove_prefix(coveredCell.size());
        if (covered || html.starts_with(L"<td style=\"width:") ||
            html.starts_with(L"<td colspan=\"") || html.starts_with(L"<td rowspan=\"")) {
            if (!html.starts_with(L"<td ")) return std::nullopt;
            html.remove_prefix(4);
            TextRun cellRun{{},0,{},TextRun::startCell};
            cellRun.verticalMerge = covered ? tomVLowCell : 0;
            for (const std::wstring_view span : {L"colspan=\"",L"rowspan=\""}) {
                if (!html.starts_with(span)) continue;
                const auto end = html.find(L"\" ",span.size());
                if (end == html.npos || end <= span.size() || end-span.size() > 4 ||
                    html.substr(span.size(),end-span.size()).find_first_not_of(L"0123456789") != html.npos)
                    return std::nullopt;
                if (span.front() == L'r') {
                    if (covered || (end-span.size() == 1 && html[span.size()] < L'2')) return std::nullopt;
                    cellRun.verticalMerge = tomVTopCell;
                }
                html.remove_prefix(end+2);
            }
            if (!take_pixels(html,L"style=\"width:",maximumStoredCellWidth,cellRun.value) ||
                !take_pixels(html,L";padding:4px ",maximumCellMargin,cellRun.points)) return std::nullopt;
            constexpr std::wstring_view cellBackgroundStyle = L";background-color:#";
            if (html.starts_with(cellBackgroundStyle)) {
                const auto parsed = read_rgb(html.substr(cellBackgroundStyle.size(),6));
                if (!parsed) return std::nullopt;
                cellRun.color = *parsed;
                html.remove_prefix(cellBackgroundStyle.size()+6);
            }
            for (size_t i = 0; i < std::size(cellBorderSides); ++i) {
                const auto property = cellBorderSides[i].css;
                if (!html.starts_with(property)) continue;
                auto& border = cellRun.borders[i];
                constexpr std::wstring_view solid = L" solid #";
                if (!take_pixels(html,property,maximumBorderWidth,border.width) || !html.starts_with(solid))
                    return std::nullopt;
                const auto borderColor = read_rgb(html.substr(solid.size(),6));
                if (!borderColor) return std::nullopt;
                border.color = *borderColor;
                html.remove_prefix(solid.size()+6);
            }
            constexpr std::wstring_view verticalAlignment = L";vertical-align:";
            if (html.starts_with(verticalAlignment)) {
                const auto end = html.find(L'"',verticalAlignment.size());
                if (end == html.npos) return std::nullopt;
                const auto value = html.substr(verticalAlignment.size(),end-verticalAlignment.size());
                const auto found = std::ranges::find(cellAlignmentHtml,value);
                if (found == cellAlignmentHtml.end()) return std::nullopt;
                cellRun.cellAlignment = static_cast<CellAlignment>(found-cellAlignmentHtml.begin());
                html.remove_prefix(end);
            }
            if (!html.starts_with(L"\">")) return std::nullopt;
            runs.push_back(std::move(cellRun));
            html.remove_prefix(2);
            if (covered) {
                if (!html.starts_with(L"</td>-->")) return std::nullopt;
                runs.push_back({{},0,{},TextRun::cell});
                html.remove_prefix(8);
            }
            continue;
        }
        constexpr std::pair<std::wstring_view,TextRun::Kind> structure[]{
            {L"</p>",TextRun::endParagraph},{L"<tr>",TextRun::row},{L"</td>",TextRun::cell},
            {L"</tr>",TextRun::endRow},{L"<hr>",TextRun::rule}};
        const auto node = std::ranges::find_if(structure,[&](const auto& entry) { return html.starts_with(entry.first); });
        if (node != std::end(structure)) {
            runs.push_back({{},0,{},node->second});
            html.remove_prefix(node->first.size());
            continue;
        }
        constexpr std::wstring_view inlineTag = L"<img src=\"cid:";
        if (html.starts_with(inlineTag)) {
            const auto quote = html.find(L'"',inlineTag.size());
            const auto end = html.find(L'>',quote);
            if (quote == html.npos || end == html.npos) return std::nullopt;
            const auto cid = html.substr(inlineTag.size(),quote-inlineTag.size());
            if (cid.empty() || cid.size() > 255 ||
                cid.find_first_of(L"<>\"&\r\n") != cid.npos) return std::nullopt;
            TextRun run{{},effects,std::wstring(cid)};
            const auto attributes = html.substr(quote+1,end-quote-1);
            constexpr std::wstring_view alt = L" alt=\"";
            if (const auto at = attributes.find(alt); at != attributes.npos) {
                const auto value = attributes.substr(at+alt.size());
                const auto close = value.find(L'"');
                if (close != value.npos && close <= 4096) {
                    auto label = html_attribute(value.substr(0,close));
                    if (label && label->find_first_of(L"\r\n") == label->npos)
                        run.imageDescription = std::make_shared<const std::wstring>(std::move(*label));
                }
            }
            for (const auto& [attribute,value] : {std::pair{L" width=\"", &run.imageWidth},
                                                  std::pair{L" height=\"", &run.imageHeight}}) {
                if (const auto position = attributes.find(attribute); position != attributes.npos) {
                    const auto digits = attributes.substr(position+std::wstring_view(attribute).size());
                    const auto close = digits.find(L'"');
                    if (close == digits.npos || !(*value = parse_image_width(digits.substr(0,close)))) return std::nullopt;
                }
            }
            runs.push_back(std::move(run));
            html.remove_prefix(end+1);
            continue;
        }
        if (html.front() == L'<') {
            const bool end = html.size() >= 2 && html[1] == L'/';
            const size_t first = end ? 2 : 1;
            const auto last = html.find(L'>',first);
            if (last == html.npos) return std::nullopt;
            const auto tag = std::ranges::find(styleTags,html.substr(first,last-first));
            if (tag == std::end(styleTags)) return std::nullopt;
            const auto effect = styleEffects[tag-std::begin(styleTags)];
            if (end) effects &= ~effect;
            else {
                if (effect & CFM_SUBSCRIPT) effects &= ~CFM_SUBSCRIPT;
                effects |= effect;
            }
            html.remove_prefix(last+1);
            continue;
        }
        if (html.front() == L'&') {
            const auto semicolon = html.find(L';');
            if (semicolon == html.npos || semicolon > 6) return std::nullopt;
            const auto entity = html.substr(0,semicolon+1);
            constexpr std::pair<std::wstring_view,wchar_t> entities[]{
                {L"&amp;",L'&'},{L"&lt;",L'<'},{L"&gt;",L'>'},{L"&quot;",L'"'},{L"&nbsp;",L' '}};
            const auto pair = std::ranges::find(entities,entity,&std::pair<std::wstring_view,wchar_t>::first);
            if (pair == std::end(entities)) return std::nullopt;
            append(pair->second);
            html.remove_prefix(entity.size());
            continue;
        }
        append(html.front());
        html.remove_prefix(1);
    }
    return href.empty() ? std::optional(std::move(runs)) : std::nullopt;
}

void set_body_styles(HWND edit,DWORD effects,DWORD mask = textStyles) {
    CHARFORMAT2W format{sizeof(format)};
    format.dwMask = mask;
    format.dwEffects = effects;
    SendMessageW(edit,EM_SETCHARFORMAT,SCF_SELECTION,reinterpret_cast<LPARAM>(&format));
}

bool clear_body_formatting(HWND edit) {
    CHARFORMAT2W format{sizeof(format)};
    SendMessageW(edit,EM_GETCHARFORMAT,SCF_DEFAULT,reinterpret_cast<LPARAM>(&format));
    // Keep paragraph formatting, embedded objects and the actual hyperlink target.
    format.dwMask = copiedTextFormats | CFM_CHARSET;
    format.dwEffects = (format.dwEffects & CFE_AUTOCOLOR) | CFE_AUTOBACKCOLOR;
    SendMessageW(edit,EM_STOPGROUPTYPING,0,0);
    return SendMessageW(edit,EM_SETCHARFORMAT,SCF_SELECTION,reinterpret_cast<LPARAM>(&format)) != 0;
}

void set_list_style(HWND edit,WORD style,int indent = 0) {
    PARAFORMAT2 format{sizeof(format)};
    format.dwMask = PFM_NUMBERING | PFM_NUMBERINGSTART | PFM_NUMBERINGSTYLE |
        PFM_NUMBERINGTAB | PFM_STARTINDENT | PFM_OFFSET;
    format.wNumbering = style;
    if (style) {
        format.wNumberingStart = 1;
        format.wNumberingStyle = style == PFN_ARABIC ? PFNS_PERIOD : 0;
        format.wNumberingTab = listHangingIndent;
        format.dxStartIndent = listStartIndent;
        format.dxOffset = -listHangingIndent;
    }
    format.dxStartIndent += indent*20;
    SendMessageW(edit,EM_SETPARAFORMAT,0,reinterpret_cast<LPARAM>(&format));
}

bool adjust_paragraph_indent(HWND edit,int delta) {
    CHARRANGE selection{};
    SendMessageW(edit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
    const auto document = rich_document(edit);
    ComPtr<ITextRange> range;
    if (!document || FAILED(document->Range(0,0,&range)) || FAILED(document->BeginEditCollection())) return false;
    bool changed = false;
    for (LONG cp = selection.cpMin;;) {
        const auto bounds = expanded_range(*range.Get(),cp,tomParagraph);
        if (FAILED(range->SetRange(cp,cp))) break;
        ComPtr<ITextPara> para;
        if (FAILED(range->GetPara(&para))) break;
        long list{};
        float left{}, first{}, right{};
        if (SUCCEEDED(para->GetListType(&list)) && SUCCEEDED(para->GetLeftIndent(&left)) &&
            SUCCEEDED(para->GetFirstLineIndent(&first)) && SUCCEEDED(para->GetRightIndent(&right))) {
            const auto floor = (list & 0xffff) ? listLeftIndent : 0.0f;
            const auto adjusted = std::clamp(left+delta,floor,floor+maximumIndent);
            if (adjusted != left && SUCCEEDED(para->SetIndents(first,adjusted,right))) changed = true;
        }
        if (!bounds || bounds->cpMax <= cp || bounds->cpMax >= selection.cpMax) break;
        cp = bounds->cpMax;
    }
    document->EndEditCollection();
    return changed;
}

void set_line_spacing(HWND edit,int percent) {
    PARAFORMAT2 format{sizeof(format)};
    format.dwMask = PFM_LINESPACING;
    if (percent != 100) {
        format.bLineSpacingRule = tomLineSpaceMultiple;
        format.dyLineSpacing = percent/5;
    }
    SendMessageW(edit,EM_SETPARAFORMAT,0,reinterpret_cast<LPARAM>(&format));
}

int paragraph_line_spacing(long rule,float multiple) {
    if (rule == tomLineSpace1pt5) return 150;
    if (rule == tomLineSpaceDouble) return 200;
    if (rule == tomLineSpaceMultiple) {
        const auto percent = static_cast<int>(std::lround(multiple*100));
        if (std::ranges::find(spacingPercents,percent) != spacingPercents.end()) return percent;
    }
    return 100;
}

DWORD CALLBACK stream_rich_text(DWORD_PTR cookie,LPBYTE buffer,LONG capacity,LONG* count) {
    auto& remaining = *reinterpret_cast<std::string_view*>(cookie);
    const auto bytes = std::min(remaining.size(),static_cast<size_t>(capacity));
    std::memcpy(buffer,remaining.data(),bytes);
    remaining.remove_prefix(bytes);
    *count = static_cast<LONG>(bytes);
    return 0;
}

DWORD CALLBACK collect_rich_text(DWORD_PTR cookie,LPBYTE buffer,LONG count,LONG* written) {
    auto& content = *reinterpret_cast<std::string*>(cookie);
    if (count < 0 || static_cast<size_t>(count) > wire::limit-content.size()) return ERROR_FILE_TOO_LARGE;
    try {
        content.append(reinterpret_cast<const char*>(buffer),count);
    } catch (const std::bad_alloc&) {
        return ERROR_OUTOFMEMORY;
    }
    *written = count;
    return 0;
}

struct ClipboardObject {
    DWORD tag;
    SIZEL extent;
};
struct RichClipboard {
    std::string rtf;
    std::vector<ClipboardObject> objects;
    wchar_t marker = richMarker;
    DWORD sequence{};
};

std::optional<RichClipboard> rich_selection(HWND edit,size_t imageCount,bool requireImage = true) {
    CHARRANGE selection{};
    SendMessageW(edit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
    if (selection.cpMin >= selection.cpMax) return std::nullopt;
    ComPtr<IRichEditOle> ole;
    SendMessageW(edit,EM_GETOLEINTERFACE,0,reinterpret_cast<LPARAM>(ole.GetAddressOf()));
    if (!ole) return std::nullopt;
    RichClipboard clipboard;
    bool hasImage = false;
    const auto count = ole->GetObjectCount();
    for (long i = 0; i < count; ++i) {
        REOBJECT object{sizeof(object)};
        if (FAILED(ole->GetObject(i,&object,REO_GETOBJ_NO_INTERFACES))) return std::nullopt;
        if (object.cp < selection.cpMin) continue;
        if (object.cp >= selection.cpMax) break;
        if (const auto index = image_index(object.dwUser); index && (index <= imageCount || (object.dwUser & sizedImageFlag)))
            hasImage = true;
        clipboard.objects.push_back({object.dwUser,object.sizel});
    }
    if (requireImage && !hasImage) return std::nullopt;
    ComPtr<ITextDocument> document;
    ComPtr<ITextRange> range;
    BSTR selected{};
    if (FAILED(ole.As(&document)) || FAILED(document->Range(selection.cpMin,selection.cpMax,&range)) ||
        FAILED(range->GetText(&selected))) return std::nullopt;
    const std::wstring_view text(selected,SysStringLen(selected));
    while (clipboard.marker <= 0xf8ff && text.find(clipboard.marker) != text.npos) ++clipboard.marker;
    SysFreeString(selected);
    if (clipboard.marker > 0xf8ff) return std::nullopt;

    std::string rtf;
    EDITSTREAM stream{reinterpret_cast<DWORD_PTR>(&rtf),0,collect_rich_text};
    SendMessageW(edit,EM_STREAMOUT,SF_RTFNOOBJS | SFF_SELECTION,reinterpret_cast<LPARAM>(&stream));
    if (stream.dwError) return std::nullopt;
    const auto replacement = "\\u" + std::to_string(static_cast<short>(clipboard.marker)) + "?";
    constexpr std::string_view object = "\\objattph";
    constexpr std::string_view objectPadding = "\\'20";
    size_t start{}, objects{};
    for (auto at = rtf.find('\\'); at != rtf.npos; at = rtf.find('\\',at+2)) {
        if (std::string_view(rtf).substr(at,object.size()) != object) continue;
        auto end = at+object.size();
        if (end < rtf.size() && std::isalpha(static_cast<unsigned char>(rtf[end]))) continue;
        if (end < rtf.size() && rtf[end] == ' ') ++end;
        // SF_RTFNOOBJS writes a fallback space after the object placeholder.
        if (std::string_view(rtf).substr(end,objectPadding.size()) == objectPadding) end += objectPadding.size();
        clipboard.rtf.append(rtf,start,at-start);
        clipboard.rtf += replacement;
        start = end;
        ++objects;
    }
    if (objects != clipboard.objects.size()) return std::nullopt;
    clipboard.rtf.append(rtf,start);
    return clipboard;
}

template<class Insert>
bool paste_rich_selection(HWND edit,const RichClipboard& clipboard,Insert insert) {
    CHARRANGE selection{};
    SendMessageW(edit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
    std::string_view source(clipboard.rtf);
    EDITSTREAM stream{reinterpret_cast<DWORD_PTR>(&source),0,stream_rich_text};
    SendMessageW(edit,EM_STREAMIN,SF_RTF | SFF_SELECTION,reinterpret_cast<LPARAM>(&stream));
    CHARRANGE end{};
    SendMessageW(edit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&end));
    const wchar_t marker[]{clipboard.marker,0};
    FINDTEXTEXW match{{selection.cpMin,end.cpMax},marker,{}};
    bool restored = !stream.dwError;
    for (const auto& object : clipboard.objects) {
        if (!restored || SendMessageW(edit,EM_FINDTEXTEXW,FR_DOWN,reinterpret_cast<LPARAM>(&match)) < 0) {
            restored = false;
            break;
        }
        SendMessageW(edit,EM_EXSETSEL,0,reinterpret_cast<LPARAM>(&match.chrgText));
        match.chrg.cpMin = match.chrgText.cpMax;
        if (!insert(object)) {
            restored = false;
            break;
        }
    }
    if (restored) {
        SendMessageW(edit,EM_SETSEL,end.cpMax,end.cpMax);
        SendMessageW(edit,EM_SCROLLCARET,0,0);
    }
    return restored;
}

UINT clipboard_shortcut(const MSG& msg) noexcept {
    if (msg.message != WM_KEYDOWN || (GetKeyState(VK_MENU) & 0x8000)) return 0;
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    if (ctrl && shift && msg.wParam == 'V') return EM_PASTESPECIAL;
    if (ctrl && !shift) {
        if (msg.wParam == 'X') return WM_CUT;
        if (msg.wParam == 'C' || msg.wParam == VK_INSERT) return WM_COPY;
        if (msg.wParam == 'V') return WM_PASTE;
    }
    if (shift && !ctrl) {
        if (msg.wParam == VK_DELETE) return WM_CUT;
        if (msg.wParam == VK_INSERT) return WM_PASTE;
    }
    return 0;
}

std::string rich_rtf(std::span<const TextRun> runs,int fontSize,int cellWidth,wchar_t marker,
                     std::wstring_view defaultFace = L"Segoe UI") {
    std::map<COLORREF,int> colors;
    std::map<std::wstring,int> faces;
    std::string result = "{\\rtf1\\ansi\\deff0\\uc1{\\fonttbl";
    const auto append = [&](wchar_t value) {
        if (value == L'\r') result += "\\par ";
        else if (value == L'\t') result += "\\tab ";
        else if (value >= 32 && value < 127) {
            if (value == L'\\' || value == L'{' || value == L'}') result += '\\';
            result += static_cast<char>(value);
        } else result += "\\u" + std::to_string(static_cast<short>(value)) + "?";
    };
    const auto font = [&](int id,std::wstring_view name) {
        result += "{\\f" + std::to_string(id) + "\\fnil\\cpg65001 ";
        constexpr char hex[] = "0123456789abcdef";
        for (const unsigned char byte : to_utf8(name)) {
            if (byte < 127) result += static_cast<char>(byte);
            else {
                result += "\\'";
                result += hex[byte >> 4];
                result += hex[byte & 15];
            }
        }
        result += ";}";
    };
    font(0,valid_face(defaultFace) ? defaultFace : L"Segoe UI");
    for (const auto& run : runs) {
        if (run.face.empty() || faces.contains(run.face)) continue;
        const int id = static_cast<int>(faces.size())+1;
        faces.emplace(run.face,id);
        font(id,run.face);
    }
    result += "}{\\colortbl;";
    const auto addColor = [&](COLORREF color) {
        if (color == CLR_INVALID || colors.contains(color)) return;
        colors.emplace(color,static_cast<int>(colors.size())+1);
        result += "\\red" + std::to_string(GetRValue(color)) + "\\green" +
            std::to_string(GetGValue(color)) + "\\blue" + std::to_string(GetBValue(color)) + ";";
    };
    for (const auto& run : runs) {
        addColor(run.color);
        addColor(run.highlight);
        if (run.kind == TextRun::startCell)
            for (const auto& border : run.borders) if (border.width) addColor(border.color);
    }
    result += "}\\f0\\fs" + std::to_string(fontSize) + " ";
    std::wstring_view link;
    const auto paragraph_format = [&](int alignment,int indent,int spacing) {
        result += alignment == PFA_CENTER ? "\\qc" : alignment == PFA_RIGHT ? "\\qr" : "\\ql";
        result += "\\li" + std::to_string(indent*20);
        result += "\\sl" + std::to_string(MulDiv(spacing,240,100)) + "\\slmult1 ";
    };
    const auto end_paragraph = [&](size_t i) {
        if (i+1 == runs.size() || runs[i+1].kind != TextRun::cell) {
            result += "\\par";
            paragraph_format(PFA_LEFT,0,100);
        }
    };
    for (size_t i = 0; i < runs.size(); ++i) {
        const auto& run = runs[i];
        const auto href = run.kind == TextRun::text && run.imageId.empty() ? std::wstring_view(run.href) : L"";
        if (href != link) {
            if (!link.empty()) result += "}}";
            link = href;
            if (!href.empty()) {
                result += "{\\field{\\*\\fldinst HYPERLINK \"";
                for (const auto ch : href) append(ch);
                result += "\"}{\\fldrslt ";
            }
        }
        switch (run.kind) {
        case TextRun::paragraph:
            paragraph_format(run.value,run.indent,run.spacing);
            break;
        case TextRun::endParagraph:
            end_paragraph(i);
            break;
        case TextRun::listItem:
            paragraph_format(run.points,0,run.spacing);
            append(marker);
            break;
        case TextRun::endListItem:
            end_paragraph(i);
            break;
        case TextRun::row: {
            std::vector<const TextRun*> cells;
            for (size_t next = i+1; next < runs.size() && runs[next].kind != TextRun::endRow; ++next)
                if (runs[next].kind == TextRun::startCell) cells.push_back(&runs[next]);
            const auto margin = cells.empty() || cells.front()->points < 0 ? 65 : cells.front()->points;
            result += "\\trowd\\trgaph" + std::to_string(margin);
            if (run.value) result += "\\trrh" + std::to_string(run.value);
            const int width = std::clamp(cellWidth/std::max(1,static_cast<int>(cells.size())),315,1900);
            int x{};
            for (const auto cell : cells) {
                x += cell->value ? cell->value : width;
                for (size_t side = 0; side < std::size(cellBorderSides); ++side) {
                    const auto& border = cell->borders[side];
                    result += cellBorderSides[side].rtf;
                    if (!border.width) result += "\\brdrnil";
                    else {
                        result += "\\brdrs\\brdrw" + std::to_string(border.width);
                        if (border.color != CLR_INVALID) result += "\\brdrcf" + std::to_string(colors.at(border.color));
                    }
                }
                if (cell->color != CLR_INVALID) result += "\\clcbpat" + std::to_string(colors.at(cell->color));
                result += cellAlignmentRtf[cell->cellAlignment];
                result += "\\cellx" + std::to_string(x);
            }
            result += "\\pard\\intbl ";
            break;
        }
        case TextRun::startCell:
            if (run.verticalMerge) append(marker);
            break;
        case TextRun::cell: result += "\\cell"; paragraph_format(PFA_LEFT,0,100); break;
        case TextRun::endRow: result += "\\row\\pard "; break;
        case TextRun::rule: append(marker); result += "\\par "; break;
        case TextRun::text:
            if (!run.imageId.empty()) { append(marker); break; }
            result += "{\\fs" + std::to_string(run.points ? run.points*2 : fontSize);
            if (!run.face.empty()) result += "\\f" + std::to_string(faces.at(run.face));
            if (run.effects & CFE_BOLD) result += "\\b";
            if (run.effects & CFE_ITALIC) result += "\\i";
            if (run.effects & CFE_UNDERLINE) result += "\\ul";
            if (run.effects & CFE_STRIKEOUT) result += "\\strike";
            if (run.effects & CFE_SUPERSCRIPT) result += "\\super";
            if (run.effects & CFE_SUBSCRIPT) result += "\\sub";
            if (run.color != CLR_INVALID) result += "\\cf" + std::to_string(colors.at(run.color));
            if (run.highlight != CLR_INVALID) result += "\\highlight" + std::to_string(colors.at(run.highlight));
            result += ' ';
            for (const auto value : run.content) append(value);
            result += '}';
            break;
        }
    }
    if (!link.empty()) result += "}}";
    // RichEdit consumes the last RTF paragraph mark as its implicit document terminator.
    if (!runs.empty() && runs.back().kind == TextRun::text && runs.back().content.ends_with(L'\r'))
        result += "\\par ";
    result += '}';
    return result;
}

struct TemporaryFile {
    fs::path directory, file;
    ~TemporaryFile() {
        std::error_code error;
        fs::remove(file,error);
        fs::remove(directory,error);
    }
};

struct ClipboardPicture {
    std::string png;
    std::unique_ptr<std::remove_pointer_t<HBITMAP>,decltype(&DeleteObject)> bitmap{nullptr,DeleteObject};
};

UINT clipboard_png_format() {
    static const auto png = RegisterClipboardFormatW(L"PNG");
    return png;
}

bool clipboard_has_picture() {
    const auto png = clipboard_png_format();
    return !IsClipboardFormatAvailable(CF_UNICODETEXT) &&
        ((png && IsClipboardFormatAvailable(png)) || IsClipboardFormatAvailable(CF_BITMAP));
}

ClipboardPicture read_clipboard_picture(HWND owner) {
    ClipboardPicture picture;
    if (!OpenClipboard(owner)) return picture;
    struct Close { ~Close() { CloseClipboard(); } } close;
    if (const auto png = clipboard_png_format()) {
        if (const auto data = GetClipboardData(png)) {
            const auto size = GlobalSize(data);
            constexpr std::string_view signature("\x89PNG\r\n\x1a\n",8);
            if (size >= signature.size() && size <= 32*1024*1024) {
                if (const auto bytes = static_cast<const char*>(GlobalLock(data))) {
                    struct Unlock { HGLOBAL value; ~Unlock() { GlobalUnlock(value); } } unlock{data};
                    if (std::string_view(bytes,signature.size()) == signature) picture.png.assign(bytes,size);
                }
            }
        }
    }
    if (picture.png.empty()) {
        const auto bitmap = static_cast<HBITMAP>(GetClipboardData(CF_BITMAP));
        BITMAP info{};
        if (bitmap && GetObjectW(bitmap,sizeof(info),&info) && info.bmWidth > 0 && info.bmHeight > 0 &&
            uint64_t(info.bmWidth)*info.bmHeight <= 32*1024*1024)
            picture.bitmap.reset(static_cast<HBITMAP>(CopyImage(bitmap,IMAGE_BITMAP,0,0,LR_CREATEDIBSECTION)));
    }
    return picture;
}

void save_clipboard_picture(const ClipboardPicture& picture,const fs::path& path) {
    struct Apartment {
        HRESULT status = CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        ~Apartment() { if (SUCCEEDED(status)) CoUninitialize(); }
    } apartment;
    ComPtr<IStream> stream;
    if (FAILED(apartment.status) || FAILED(SHCreateStreamOnFileEx(path.c_str(),
        STGM_CREATE | STGM_WRITE | STGM_SHARE_EXCLUSIVE,FILE_ATTRIBUTE_TEMPORARY,TRUE,nullptr,&stream)))
        throw Error(L"클립보드 그림 파일을 만들 수 없습니다.");
    if (!picture.png.empty()) {
        const auto size = static_cast<ULONG>(picture.png.size());
        ULONG written{};
        if (FAILED(stream->Write(picture.png.data(),size,&written)) || written != size)
            throw Error(L"클립보드 그림 파일을 저장하지 못했습니다.");
    } else {
        ComPtr<IWICImagingFactory> factory;
        ComPtr<IWICBitmap> image;
        ComPtr<IWICBitmapEncoder> encoder;
        ComPtr<IWICBitmapFrameEncode> frame;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory2,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))) ||
            FAILED(factory->CreateBitmapFromHBITMAP(picture.bitmap.get(),nullptr,WICBitmapIgnoreAlpha,&image)) ||
            FAILED(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder)) ||
            FAILED(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache)) ||
            FAILED(encoder->CreateNewFrame(&frame,nullptr)) || FAILED(frame->Initialize(nullptr)) ||
            FAILED(frame->WriteSource(image.Get(),nullptr)) || FAILED(frame->Commit()) || FAILED(encoder->Commit()))
            throw Error(L"클립보드 그림을 PNG로 저장하지 못했습니다.");
    }
    if (FAILED(stream->Commit(STGC_DEFAULT))) throw Error(L"클립보드 그림 파일을 저장하지 못했습니다.");
}

struct BodyImage {
    std::wstring id, name;
    fw3::mailimage::Bitmap bitmap;
    fs::path source;
    std::shared_ptr<TemporaryFile> temporary;
};

std::wstring image_markup(std::wstring_view cid,std::wstring_view name,unsigned width = 0,unsigned height = 0) {
    auto tag = L"<img src=\"cid:" + html_text(cid) + L"\" alt=\"" + html_text(name) + L"\"";
    if (width) tag += L" width=\"" + std::to_wstring(width) + L"\"";
    if (height) tag += L" height=\"" + std::to_wstring(height) + L"\"";
    return tag + L">";
}

std::wstring image_placeholder(std::wstring_view cid,unsigned width = 0,unsigned height = 0) {
    auto placeholder = L"[본문 이미지: " + std::wstring(cid);
    if (width) {
        placeholder += L" · " + std::to_wstring(width);
        if (height) placeholder += L"×" + std::to_wstring(height);
        placeholder += L" px";
    }
    return placeholder + L"]";
}

struct QuotedHtml {
    std::string original, prefix;
    std::wstring plain;
};

std::wstring crlf_text(std::wstring_view text) {
    std::wstring normalized;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\r' || text[i] == L'\n') {
            if (text[i] == L'\r' && i+1 < text.size() && text[i+1] == L'\n') ++i;
            normalized += L"\r\n";
        } else normalized += text[i];
    }
    return normalized;
}

void prepare_original_quote(wire::Document& document) {
    if (document.html.starts_with("<!doctype html><html><body><!--FW3 Document Edit-->") ||
        document.html.starts_with("<html><body>")) {
        document.html.insert(wire::html_body_start(document.html),"<!--FW3 original message-->");
    } else if (document.html.empty()) {
        const auto first = document.text.find_first_not_of("\r\n");
        if (first == document.text.npos) return;
        document.text.erase(0,first);
        document.html = "<html><body><blockquote>" + to_utf8(html_text(from_utf8(document.text))) +
            "</blockquote></body></html>";
    }
}

std::optional<QuotedHtml> quoted_html(const wire::Document& document) {
    if (document.html.empty() || read_rich_body(from_utf8(document.html))) return std::nullopt;
    QuotedHtml quote{document.html,{},crlf_text(from_utf8(document.text))};
    const auto begin = quote.original.find(editableBegin);
    if (begin == quote.original.npos) return quote;
    const auto start = begin + editableBegin.size();
    const auto end = quote.original.find(editableEnd,start);
    if (end == quote.original.npos) return quote;
    auto prefix = quote.original.substr(start,end-start);
    if (!prefix.ends_with("<br><br>")) return quote;
    prefix.resize(prefix.size()-8);
    const auto runs = read_rich_body(std::wstring(richOpen) + from_utf8(prefix) + std::wstring(richClose));
    if (!runs) return quote;
    quote.prefix = prefix;
    quote.original.erase(begin,end-begin+editableEnd.size());
    std::wstring visible;
    for (size_t i = 0; i < runs->size(); ++i) {
        const auto& run = (*runs)[i];
        const auto next = i+1 < runs->size() ? (*runs)[i+1].kind : TextRun::endRow;
        switch (run.kind) {
        case TextRun::text: visible += run.imageId.empty() ? crlf_text(run.content) : L" "; break;
        case TextRun::endParagraph:
        case TextRun::endListItem:
            if (i+1 < runs->size() && next != TextRun::cell) visible += L"\r\n";
            break;
        case TextRun::cell: if (next != TextRun::endRow) visible += L'\t'; break;
        case TextRun::endRow: visible += L"\r\n"; break;
        case TextRun::rule: visible += L" \r\n"; break;
        default: break;
        }
    }
    if (quote.plain.starts_with(visible + L"\r\n\r\n")) quote.plain.erase(0,visible.size()+4);
    return quote;
}

std::string merge_quoted_html(const QuotedHtml& quote) {
    if (quote.prefix.empty()) return quote.original;
    auto combined = quote.original;
    combined.insert(wire::html_body_start(combined),
        std::string(editableBegin) + quote.prefix + "<br><br>" + std::string(editableEnd));
    return combined;
}

std::wstring read_link(ITextRange2& range) {
    BSTR value{};
    if (range.GetURL(&value) != S_OK) return {};
    std::wstring_view url(value,SysStringLen(value));
    if (url.starts_with(L'\ufddf')) url.remove_prefix(1);
    if (url.size() >= 2 && url.front() == L'"' && url.back() == L'"')
        url = url.substr(1,url.size()-2);
    auto result = valid_link(url) ? std::wstring(url) : std::wstring{};
    SysFreeString(value);
    return result;
}

std::wstring visible_body_text(HWND edit) {
    GETTEXTLENGTHEX length{GTL_NUMCHARS | GTL_USECRLF,1200};
    const auto capacity = SendMessageW(edit,EM_GETTEXTLENGTHEX,reinterpret_cast<WPARAM>(&length),0);
    if (capacity <= 0) return {};
    std::wstring value(static_cast<size_t>(capacity)+1,L'\0');
    GETTEXTEX request{static_cast<DWORD>(value.size()*sizeof(wchar_t)),GT_NOHIDDENTEXT | GT_USECRLF,1200};
    const auto size = SendMessageW(edit,EM_GETTEXTEX,reinterpret_cast<WPARAM>(&request),reinterpret_cast<LPARAM>(value.data()));
    value.resize(static_cast<size_t>(std::clamp<LRESULT>(size,0,capacity)));
    return value;
}

std::wstring write_rich_body(HWND edit,std::span<const BodyImage> images,std::span<const SizedImage> sizes = {}) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IRichEditOle> ole;
    SendMessageW(edit,EM_GETOLEINTERFACE,0,reinterpret_cast<LPARAM>(ole.GetAddressOf()));
    ComPtr<ITextDocument> document;
    ComPtr<ITextRange> range;
    if (!ole || FAILED(ole.As(&document)) || FAILED(document->Range(0,0,&range))) return {};
    if (FAILED(range->SetRange(0,LONG_MAX))) return {};
    BSTR text{};
    if (FAILED(range->GetText(&text))) return {};
    std::wstring contents(text,SysStringLen(text));
    SysFreeString(text);
    if (contents.ends_with(L'\r')) contents.pop_back(); // The final paragraph mark is implicit.
    const std::wstring_view plain(contents);
    struct EmbeddedImage { const BodyImage* image; long length; unsigned width{}, height{}; ImageDescription description; };
    std::map<long,EmbeddedImage> embedded;
    const auto count = ole->GetObjectCount();
    for (long index = 0; index < count; ++index) {
        REOBJECT object{sizeof(object)};
        if (FAILED(ole->GetObject(index,&object,REO_GETOBJ_NO_INTERFACES))) continue;
        if (object.dwUser == ruleTag) embedded.emplace(object.cp,EmbeddedImage{nullptr,1});
        else if (const auto size = image_size(object.dwUser,sizes); size.index && size.index <= images.size())
            embedded.emplace(object.cp,EmbeddedImage{&images[size.index-1],1,size.width,size.height,size.description});
    }
    if (!images.empty()) {
        for (const auto& image : images) {
            if (image.bitmap.width) continue;
            auto placeholder = image_placeholder(image.id);
            placeholder.pop_back();
            for (auto found = plain.find(placeholder); found != plain.npos;
                 found = plain.find(placeholder,found+placeholder.size())) {
                const auto suffix = plain.substr(found+placeholder.size(),17);
                if (suffix.starts_with(L']')) {
                    embedded.emplace(static_cast<long>(found),EmbeddedImage{&image,static_cast<long>(placeholder.size()+1)});
                    continue;
                }
                const auto end = suffix.find(L" px]");
                if (!suffix.starts_with(L" · ") || end == suffix.npos || end <= 3) continue;
                const auto dimensions = suffix.substr(3,end-3);
                const auto separator = dimensions.find(L'×');
                const auto height = separator != dimensions.npos ? parse_image_width(dimensions.substr(separator+1)) : 0;
                if (const auto width = parse_image_width(dimensions.substr(0,separator)))
                    embedded.emplace(static_cast<long>(found),EmbeddedImage{&image,
                        static_cast<long>(placeholder.size()+end+4),width,height});
            }
        }
    }
    std::wstring html;
    long first = 0;
    long linkEnd{};
    ComPtr<ITextRange2> linkRange;
    range.As(&linkRange);
    bool formatted = false, table = false, paragraph = false, paragraphStart = true;
    bool listItemOpen{};
    int listKind{};
    TableRow tableRow;
    std::vector<int> tableEdges;
    std::map<std::pair<size_t,size_t>,int> verticalSpans;
    size_t tableRowIndex{};
    size_t column{};
    int cellLeft{};
    bool covered{};
    const auto widthInPixels = [](const TABLECELLPARMS& cell) {
        return MulDiv(std::clamp(cell.dxWidth,minimumCellWidth,maximumStoredCellWidth),1,twipsPerPixel);
    };
    const auto openCell = [&] {
        const auto spanAt = verticalSpans.find({tableRowIndex,column});
        const int vertical = spanAt == verticalSpans.end() ? 0 : spanAt->second;
        covered = vertical < 0;
        if (column >= tableRow.row.cCell) {
            html += L"<td>";
            return;
        }
        const auto& cell = tableRow.cells[column];
        const auto width = widthInPixels(cell);
        const auto span = std::ranges::upper_bound(tableEdges,cellLeft+width) -
            std::ranges::upper_bound(tableEdges,cellLeft);
        cellLeft += width;
        if (covered) html += coveredCell;
        html += L"<td";
        if (span > 1 && span <= 1000) html += L" colspan=\"" + std::to_wstring(span) + L"\"";
        if (vertical > 1) html += L" rowspan=\"" + std::to_wstring(vertical) + L"\"";
        html += L" style=\"width:" + std::to_wstring(width) +
            L"px;padding:4px " + std::to_wstring(MulDiv(
                std::clamp(tableRow.row.dxCellMargin,0L,maximumCellMargin),1,twipsPerPixel)) + L"px";
        if (cell.crBackPat <= 0xffffff)
            html += L";background-color:#" + rgb_hex(cell.crBackPat);
        for (const auto& side : cellBorderSides) {
            const auto borderWidth = MulDiv(std::clamp<int>(cell.*side.width,0,maximumBorderWidth),1,twipsPerPixel);
            const auto color = cell.*side.color;
            html += side.css;
            html += std::to_wstring(borderWidth) + L"px solid #" + rgb_hex(color <= 0xffffff ? color : RGB(0,0,0));
        }
        const auto align = std::min<unsigned>(cell.nVertAlign,cellBottom);
        html += L";vertical-align:";
        html += cellAlignmentHtml[align];
        html += L"\">";
    };
    const auto closeLink = [&] {
        if (!linkEnd) return;
        html += L"</a>";
        linkEnd = 0;
    };
    const auto closeParagraph = [&] {
        closeLink();
        if (paragraph) html += L"</p>";
        if (listItemOpen) html += L"</li>";
        listItemOpen = false;
        paragraph = false;
        paragraphStart = true;
    };
    const auto closeList = [&] {
        if (listKind) html += listKind == PFN_BULLET ? L"</ul>" : L"</ol>";
        listKind = 0;
    };
    const auto openParagraph = [&] {
        paragraphStart = false;
        ComPtr<ITextPara> para;
        long alignment{}, nativeList{};
        float left{}, nativeSpacing{};
        long rule{};
        if (SUCCEEDED(range->SetRange(first,first)) && SUCCEEDED(range->GetPara(&para))) {
            para->GetAlignment(&alignment);
            para->GetListType(&nativeList);
            para->GetLeftIndent(&left);
            para->GetLineSpacingRule(&rule);
            para->GetLineSpacing(&nativeSpacing);
        }
        nativeList &= 0xffff;
        const auto kind = nativeList == tomListBullet ? PFN_BULLET :
            nativeList == tomListNumberAsArabic ? PFN_ARABIC : 0;
        const int indent = std::clamp(static_cast<int>(std::lround(left-(kind ? listLeftIndent : 0))),0,maximumIndent);
        const auto spacing = paragraph_line_spacing(rule,nativeSpacing);
        if (kind != listKind) {
            closeList();
            if (kind) html += kind == PFN_BULLET ? L"<ul>" : L"<ol>";
            listKind = kind;
        }
        if (kind || indent || spacing != 100 || alignment == tomAlignCenter || alignment == tomAlignRight) {
            html += kind ? L"<li" : L"<p";
            std::wstring style;
            if (!kind && (indent || spacing != 100)) style += L"margin-top:0;margin-bottom:0;";
            if (alignment == tomAlignCenter || alignment == tomAlignRight)
                style += L"text-align:" + std::wstring(alignmentHtml[alignment]) + L";";
            if (indent) style += L"margin-left:" + std::to_wstring(indent) + L"pt;";
            if (spacing != 100) style += L"line-height:" + std::to_wstring(spacing) + L"%;";
            if (!style.empty()) {
                style.pop_back();
                html += L" style=\"" + style + L"\"";
            }
            html += L">";
            formatted = true;
            listItemOpen = kind != 0;
            paragraph = !listItemOpen;
        }
    };
    while (static_cast<size_t>(first) < plain.size()) {
        if (linkEnd && first >= linkEnd) closeLink();
        long moved{}, last{};
        const auto ch = plain[first];
        if (ch == L'\ufff9') {
            closeParagraph();
            closeList();
            if (!table) {
                html += styledTable;
                tableEdges.clear();
                verticalSpans.clear();
                tableRowIndex = 0;
                struct Vertical { size_t top, last; unsigned column; };
                std::map<CellEdges,Vertical> spans;
                size_t index{};
                for (const auto& span : table_rows(*range.Get(),first)) {
                    if (!tableRow.read(edit,span.cpMin)) break;
                    const auto cells = has_vertical_merge(tableRow) ?
                        table_cells(*range.Get(),span,tableRow.row.cCell) : std::vector<CHARRANGE>{};
                    int edge{};
                    for (unsigned i = 0; i < tableRow.row.cCell; ++i) {
                        const auto& cell = tableRow.cells[i];
                        edge += widthInPixels(cell);
                        tableEdges.push_back(edge);
                        if (cell.fMergeTop) spans.insert_or_assign(cell_edges(tableRow,i),Vertical{index,index,i});
                        if (!cell.fMergePrev || cells.size() <= i) continue;
                        const auto owner = spans.find(cell_edges(tableRow,i));
                        if (owner == spans.end() || owner->second.last+1 != index ||
                            index-owner->second.top >= 9999) continue;
                        const auto& bounds = cells[i];
                        const auto value = plain.substr(bounds.cpMin,bounds.cpMax-bounds.cpMin-1);
                        if (!value.empty() && value != L"\uffff") continue;
                        auto& run = owner->second;
                        run.last = index;
                        verticalSpans[{run.top,run.column}] = static_cast<int>(index-run.top+1);
                        verticalSpans[{index,i}] = -1;
                    }
                    ++index;
                }
                std::ranges::sort(tableEdges);
                tableEdges.erase(std::unique(tableEdges.begin(),tableEdges.end()),tableEdges.end());
            }
            if (!tableRow.read(edit,first)) tableRow.row.cCell = 0;
            const auto height = MulDiv(std::clamp(tableRow.row.cCell ? tableRow.row.dyHeight : 0L,
                0L,maximumRowHeight),1,twipsPerPixel);
            html += height ? L"<tr style=\"height:" + std::to_wstring(height) + L"px\">" : L"<tr>";
            column = 0;
            cellLeft = 0;
            openCell();
            first += 2; // Native row start and its paragraph delimiter.
            table = formatted = true;
            continue;
        }
        if (table && ch == L'\a') {
            closeParagraph();
            closeList();
            html += L"</td>";
            if (covered) html += L"-->";
            covered = false;
            ++column;
            if (static_cast<size_t>(first+1) < plain.size() && plain[first+1] != L'\ufffb') openCell();
            ++first;
            continue;
        }
        if (table && ch == L'\ufffb') {
            html += L"</tr>";
            ++tableRowIndex;
            first += 2;
            if (static_cast<size_t>(first) >= plain.size() || plain[first] != L'\ufff9') {
                html += L"</table>";
                table = false;
            }
            continue;
        }
        if (table && ch == L'\uffff') { ++first; continue; }
        if (ch == L'\r') {
            if (paragraphStart) openParagraph();
            if (!paragraph && !listItemOpen) html += L"<br>\r\n";
            closeParagraph();
            ++first;
            continue;
        }
        if (const auto mark = embedded.find(first); mark != embedded.end() && !mark->second.image) {
            closeParagraph();
            closeList();
            html += L"<hr>";
            formatted = true;
            ++first;
            if (static_cast<size_t>(first) < plain.size() && plain[first] == L'\r') ++first;
            continue;
        }
        if (paragraphStart) openParagraph();
        if (const auto image = embedded.find(first); image != embedded.end()) {
            const auto& item = image->second;
            html += image_markup(item.image->id,item.description ? *item.description : item.image->name,item.width,item.height);
            formatted = true;
            first += image->second.length;
            continue;
        }
        if (FAILED(range->SetRange(first,first)) || FAILED(range->MoveEnd(tomCharFormat,1,&moved)) ||
            FAILED(range->GetEnd(&last)) || last <= first) return {};
        last = static_cast<long>(std::min<size_t>(last,plain.size()));
        const auto runText = plain.substr(first,last-first);
        if (const auto boundary = runText.find_first_of(L"\r\a\ufff9\ufffb",1); boundary != runText.npos)
            last = first+static_cast<long>(boundary);
        if (const auto nextImage = embedded.upper_bound(first); nextImage != embedded.end()) {
            last = std::min(last,nextImage->first);
        }
        if (FAILED(range->SetRange(first,last))) return {};
        ComPtr<ITextFont> font;
        if (FAILED(range->GetFont(&font))) return {};
        long hidden{};
        font->GetHidden(&hidden);
        if (hidden == tomTrue) {
            first = last;
            continue;
        }
        if (!linkEnd && linkRange && SUCCEEDED(linkRange->SetRange(first,first+1))) {
            const auto href = read_link(*linkRange.Get());
            if (!href.empty() && SUCCEEDED(linkRange->GetEnd(&linkEnd)) && linkEnd > first) {
                html += L"<a href=\"" + html_text(href) + L"\">";
                formatted = true;
            } else linkEnd = 0;
        }
        if (linkEnd) last = std::min(last,linkEnd);
        if (FAILED(range->SetRange(first,last))) return {};
        std::array<long,styleEffects.size()> styles{};
        font->GetBold(&styles[0]);
        font->GetItalic(&styles[1]);
        font->GetUnderline(&styles[2]);
        font->GetStrikeThrough(&styles[3]);
        font->GetSuperscript(&styles[4]);
        font->GetSubscript(&styles[5]);
        float size{};
        long color = tomAutoColor, highlight = tomAutoColor;
        font->GetSize(&size);
        font->GetForeColor(&color);
        font->GetBackColor(&highlight);
        BSTR name{};
        font->GetName(&name);
        const std::wstring face(name ? name : L"",SysStringLen(name));
        SysFreeString(name);
        // The receiving client and the quoted document have their own defaults.
        const bool fontFamily = valid_face(face);
        const auto points = static_cast<int>(size + 0.5f);
        const bool sized = points >= minimumFontSize && points <= maximumFontSize;
        const bool colored = color >= 0 && color <= 0xffffff;
        const bool highlighted = highlight >= 0 && highlight <= 0xffffff;
        if (fontFamily) html += L"<span style=\"font-family:'" + html_text(face) + L"'\">";
        if (sized) html += L"<span style=\"font-size:" + std::to_wstring(points) + L"pt\">";
        if (colored) html += L"<span style=\"color:#" + rgb_hex(static_cast<COLORREF>(color)) + L"\">";
        if (highlighted) html += L"<span style=\"background-color:#" + rgb_hex(static_cast<COLORREF>(highlight)) + L"\">";
        formatted = formatted || fontFamily || sized || colored || highlighted;
        const auto active = [&](size_t i) { return styles[i] != tomFalse && styles[i] != tomUndefined; };
        for (size_t i = 0; i < styles.size(); ++i) {
            if (!active(i)) continue;
            formatted = true;
            html += L'<'; html += styleTags[i]; html += L'>';
        }
        html += html_text(plain.substr(first,last-first),true,first ? plain[first-1] : L'\r');
        for (size_t i = styles.size(); i-- > 0;) {
            if (!active(i)) continue;
            html += L"</"; html += styleTags[i]; html += L'>';
        }
        if (highlighted) html += L"</span>";
        if (colored) html += L"</span>";
        if (sized) html += L"</span>";
        if (fontFamily) html += L"</span>";
        first = last;
    }
    closeParagraph();
    closeList();
    if (!formatted) return {};
    return std::wstring(richOpen) + html + std::wstring(richClose);
}

std::string command(const fs::path& cli, const fs::path& store, std::span<const std::wstring> arguments,
                    size_t limit, std::string_view input = {}) {
    std::vector<std::wstring> args;
    if (!store.empty()) { args.push_back(L"--store"); args.push_back(store.native()); }
    args.insert(args.end(),arguments.begin(),arguments.end());
    std::string out, errors;
    if (run_command(cli, args, [&](std::string_view chunk) {
            if (chunk.size() > limit - out.size()) throw Error(L"메일 문서가 크기 제한을 초과합니다.");
            out.append(chunk);
        }, errors, input))
        throw Error(errors.empty() ? L"MailClient가 메일 문서를 처리하지 못했습니다." : from_utf8(errors));
    return out;
}

std::string command(const fs::path& cli,const fs::path& store,std::initializer_list<std::wstring> arguments,
                    size_t limit,std::string_view input = {}) {
    return command(cli,store,std::span(arguments.begin(),arguments.size()),limit,input);
}

struct SenderAccounts {
    std::string preferred;
    std::vector<std::string> addresses;
};

SenderAccounts sender_accounts(const fs::path& cli) {
    const auto response = command(cli,{}, {L"accounts",L"--senders"},65536);
    const auto first = response.find('\n');
    if (first == response.npos) throw Error(L"발신 계정 목록을 읽을 수 없습니다.");
    SenderAccounts result{response.substr(0,first)};
    for (auto start=first+1; start<response.size();) {
        const auto end = response.find('\n',start);
        if (end == response.npos || end == start) throw Error(L"발신 계정 목록을 읽을 수 없습니다.");
        result.addresses.emplace_back(response.substr(start,end-start));
        start = end+1;
    }
    return result;
}

enum class DeliveryState { draft, pending, acknowledged, sent, unknown };

DeliveryState read_delivery_state(const fs::path& cli,const fs::path& store,const std::wstring& id) {
    try {
        const auto json = command(cli,store,{L"send-status",id},8192);
        constexpr std::string_view prefix = "{\"status\":\"";
        if (!json.starts_with(prefix)) return DeliveryState::unknown;
        const auto name = std::string_view(json).substr(prefix.size());
        const auto state = name.substr(0,name.find('"'));
        if (state == "draft") return DeliveryState::draft;
        if (state == "pending") return DeliveryState::pending;
        if (state == "acknowledged") return DeliveryState::acknowledged;
        if (state == "sent") return DeliveryState::sent;
    } catch (const Error&) {}
    catch (const std::exception&) {}
    return DeliveryState::unknown;
}

std::wstring attachment_name(const wire::Attachment& part) {
    auto name = fs::path(from_utf8(attachment_path(part))).filename().wstring();
    for (auto& c : name) if (c < 32 || wcschr(L"<>:\"/\\|?*",c)) c = L'_';
    while (!name.empty() && (name.back() == L'.' || name.back() == L' ')) name.pop_back();
    return name.empty() ? L"attachment" : name;
}

void stage_attachment(TemporaryFile& staged,const fs::path& cli,const fs::path& store,
                      const std::wstring& id,const wire::Attachment& part) {
    GUID guid{};
    wchar_t name[39]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid,name,static_cast<int>(std::size(name))))
        throw Error(L"첨부 파일 임시 폴더를 준비하지 못했습니다.");
    const auto directory = fs::temp_directory_path() / L"FW3 MailClient Attachments" / name;
    if (!fs::create_directories(directory)) throw Error(L"첨부 파일 임시 폴더를 만들 수 없습니다.");
    staged.directory = directory;
    staged.file = directory / (L"attachment-" + attachment_name(part));
    (void)command(cli,store,{L"extract",id,std::to_wstring(part.index),staged.file.native()},64);
}

HRESULT copy_attachment(IStream* target,void* context) {
    const auto& source = *static_cast<const fs::path*>(context);
    Microsoft::WRL::ComPtr<IStream> stream;
    const auto opened = SHCreateStreamOnFileEx(source.c_str(),STGM_READ | STGM_SHARE_DENY_WRITE,
                                             FILE_ATTRIBUTE_NORMAL,FALSE,nullptr,&stream);
    if (FAILED(opened)) return opened;
    STATSTG info{};
    const auto size = stream->Stat(&info,STATFLAG_NONAME);
    if (FAILED(size)) return size;
    ULARGE_INTEGER written{};
    const auto copied = stream->CopyTo(target,info.cbSize,nullptr,&written);
    if (FAILED(copied)) return copied;
    return written.QuadPart == info.cbSize.QuadPart ? S_OK : STG_E_WRITEFAULT;
}
wire::Document load_mail(const fs::path& cli, const fs::path& store, const std::wstring& id, const std::wstring& mode) {
    try {
        return wire::decode(command(cli,store,{L"document-open",id,mode,L"--inline-info"},wire::limit),true,true);
    } catch (const Error&) {}
    try {
        return wire::decode(command(cli,store,{L"document-open",id,mode,L"--attachment-sizes"},wire::limit),true);
    } catch (const Error&) {
        // Older MailClient releases understand the original document format.
    }
    return wire::decode(command(cli, store, {L"document-open", id, mode}, wire::limit));
}

std::wstring read_reply_excerpt(std::wstring_view value) {
    const std::wstring handleText(value);
    wchar_t* end{};
    if (value.empty() || value.find_first_not_of(L"0123456789") != value.npos)
        throw Error(L"인용할 내용을 읽을 수 없습니다.");
    const auto handle = _wcstoui64(handleText.c_str(),&end,10);
    if (!handle || handle > UINTPTR_MAX || *end) throw Error(L"인용할 내용을 읽을 수 없습니다.");
    const std::unique_ptr<void,decltype(&CloseHandle)> input(
        reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(handle)),CloseHandle);
    const std::unique_ptr<void,decltype(&UnmapViewOfFile)> view(
        MapViewOfFile(input.get(),FILE_MAP_READ,0,0,sizeof(wire::ReplyExcerpt)),UnmapViewOfFile);
    if (!view) throw Error(L"인용할 내용을 읽을 수 없습니다.");
    const auto& data = *static_cast<const wire::ReplyExcerpt*>(view.get());
    const auto length = data.length;
    if (!length || length > wire::ReplyExcerpt::capacity) throw Error(L"인용할 내용의 길이가 올바르지 않습니다.");
    std::wstring result(data.text,length);
    if (result.find(L'\0') != result.npos) throw Error(L"인용할 내용에 잘못된 문자가 있습니다.");
    return result;
}

void keep_reply_excerpt(wire::Document& document,std::wstring_view selected) {
    auto original = std::string_view(document.text);
    const auto first = original.find_first_not_of("\r\n");
    original = first == original.npos ? std::string_view{} : original.substr(first);
    auto length = original.find("\r\n\r\n");
    if (length == original.npos) length = original.find_first_of("\r\n");
    const auto header = original.starts_with("> ") ? std::string{} : std::string(original.substr(0,length));
    const auto lines = crlf_text(selected);
    document.text = "\r\n\r\n";
    if (!header.empty()) document.text += header + "\r\n\r\n";
    document.text += "> ";
    auto text = to_utf8(lines);
    for (size_t start=0; start<text.size();) {
        const auto end = text.find("\r\n",start);
        document.text.append(text,start,end-start);
        if (end == text.npos) break;
        document.text += "\r\n> ";
        start = end+2;
    }
    document.html = "<html><body><hr>";
    if (!header.empty()) document.html += "<div>" + to_utf8(html_text(from_utf8(header))) + "</div>";
    document.html += "<blockquote>" + to_utf8(html_text(lines)) + "</blockquote></body></html>";
    document.attachments.clear();
}

fw3::mailimage::Bitmap decode_image(const fs::path& cli,const fs::path& path,int bounds) {
    if (bounds <= 0) throw Error(L"그림 미리 보기를 만들 수 없습니다.");
    fw3::mailimage::Bitmap bitmap;
    {
        const auto initialized = CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE)
            throw Error(L"Windows 그림 디코더를 초기화할 수 없습니다.");
        struct Com { HRESULT status; ~Com() { if (SUCCEEDED(status)) CoUninitialize(); } } com{initialized};
        bitmap = fw3::mailimage::decode_file(path.c_str(),static_cast<unsigned>(bounds));
    }
    if (!bitmap.width && !cli.empty()) {
        bitmap = fw3::mailimage::preview(cli,path,{},static_cast<unsigned>(bounds)).bitmap;
    }
    if (!bitmap.width) throw Error(L"그림 미리 보기를 만들 수 없습니다.");
    if (!bitmap.sourceWidth || !bitmap.sourceHeight) {
        bitmap.sourceWidth = bitmap.width;
        bitmap.sourceHeight = bitmap.height;
    }
    return bitmap;
}
fw3::mailimage::Bitmap decode_image(const fs::path& path) {
    return decode_image(fw3::cli::companion(fw3::cli::imageView),path,fw3::mailimage::maxImageSide);
}

std::vector<BodyImage> load_body_images(const fs::path& cli,const fs::path& store,const std::wstring& id,
                                       const wire::Document& document) {
    auto runs = read_rich_body(from_utf8(document.html));
    if (!runs) {
        if (const auto quote = quoted_html(document); quote && !quote->prefix.empty())
            runs = read_rich_body(std::wstring(richOpen) + from_utf8(quote->prefix) + std::wstring(richClose));
    }
    if (!runs) return {};
    std::map<std::wstring,const wire::Attachment*,std::less<>> referenced;
    for (const auto& run : *runs)
        if (!run.imageId.empty()) referenced.try_emplace(run.imageId,nullptr);
    for (const auto& attachment : document.attachments) {
        if (attachment.contentId.empty()) continue;
        const auto found = referenced.find(from_utf8(attachment.contentId));
        if (found != referenced.end() && !found->second) found->second = &attachment;
    }
    std::erase_if(referenced,[](const auto& item) { return !item.second; });
    if (referenced.empty()) return {};
    const auto decoder = fw3::cli::companion(fw3::cli::imageView);
    GUID guid{};
    wchar_t name[40]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid,name,40)) return {};
    std::error_code error;
    const auto temporary = fs::temp_directory_path(error);
    if (error) return {};
    const auto directory = temporary/(std::wstring(L"fw3-mail-compose-")+name);
    if (!fs::create_directory(directory,error)) return {};
    struct StagedImages {
        fs::path directory;
        std::vector<fs::path> files;
        ~StagedImages() {
            std::error_code error;
            for (const auto& path : files) fs::remove(path,error);
            fs::remove(directory,error);
        }
    } staged{directory};
    std::string indices;
    for (const auto& [cid,attachment] : referenced) {
        indices += std::to_string(attachment->index) + '\n';
        staged.files.push_back(directory/(std::to_wstring(attachment->index)+L".part"));
    }
    try {
        (void)command(cli,store,{L"extract-parts",id,directory.native()},64,indices);
    } catch (const Error&) {
        // Compatibility with releases that expose only single-part extraction.
        for (const auto& [cid,attachment] : referenced) {
            const auto index = attachment->index;
            const auto file = directory/(std::to_wstring(index)+L".part");
            try { (void)command(cli,store,{L"extract",id,std::to_wstring(index),file.native()},64); }
            catch (const Error&) {}
        }
    }
    constexpr size_t rasterBudget = 64*1024*1024;
    const auto bounds = std::min(static_cast<int>(fw3::mailimage::maxImageSide),static_cast<int>(std::sqrt(rasterBudget/(4*referenced.size()))));
    std::vector<BodyImage> images;
    images.reserve(referenced.size());
    for (const auto& [cid,attachment] : referenced) {
        try {
            auto bitmap = decode_image(decoder,directory/(std::to_wstring(attachment->index)+L".part"),bounds);
            images.push_back({cid,from_utf8(attachment->value),std::move(bitmap)});
        } catch (const std::exception&) {}
    }
    return images;
}
std::wstring text(HWND control) {
    std::wstring value(GetWindowTextLengthW(control) + size_t(1), L'\0');
    value.resize(GetWindowTextW(control, value.data(), static_cast<int>(value.size())));
    return value;
}
void fill_text(HWND control, std::string_view value) {
    auto wide = from_utf8(value);
    std::wstring display;
    display.reserve(wide.size());
    for (size_t i = 0; i < wide.size(); ++i) {
        if (wide[i] == L'\r' || wide[i] == L'\n') {
            if (wide[i] == L'\r' && i + 1 < wide.size() && wide[i + 1] == L'\n') ++i;
            display += L"\r\n";
        } else display += wide[i] ? wide[i] : L'\ufffd';
    }
    SetWindowTextW(control, display.c_str());
}
HWND control(HWND parent, const wchar_t* kind, const wchar_t* name, DWORD flags, int id = 0) {
    const auto handle = CreateWindowExW(0, kind, name, WS_CHILD | WS_VISIBLE | flags, 0, 0, 0, 0, parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    if (!handle) throw Error(L"메일 문서 컨트롤을 만들 수 없습니다.");
    return handle;
}

struct Signature { std::wstring body; bool newMail{}, replies{}; };
constexpr auto mailSettings = L"FW3 MailClient";
constexpr auto colorSettings = L"FW3 MailClient\\MailColors";

constexpr auto formattingSettings = L"FW3 MailClient\\MailFormattingToolbar";
constexpr size_t signatureLimit = 4096;

struct ComposeFormat {
    wchar_t face[LF_FACESIZE]{};
    LONG height{};
    COLORREF color{CLR_INVALID};
    BYTE charset{DEFAULT_CHARSET};
    BYTE pitch{};

    bool valid() const {
        const auto end = std::ranges::find(face,L'\0');
        return end != std::end(face) && valid_face(std::wstring_view(face,end)) &&
            height >= minimumFontSize*20 && height <= maximumFontSize*20 &&
            (color == CLR_INVALID || color <= 0xffffff);
    }
    CHARFORMAT2W rich_format() const {
        CHARFORMAT2W format{sizeof(format)};
        format.dwMask = CFM_FACE | CFM_CHARSET | CFM_SIZE | CFM_COLOR;
        format.dwEffects = color == CLR_INVALID ? CFE_AUTOCOLOR : 0;
        format.crTextColor = color == CLR_INVALID ? 0 : color;
        format.yHeight = height;
        format.bCharSet = charset;
        format.bPitchAndFamily = pitch;
        wcscpy_s(format.szFaceName,face);
        return format;
    }
};
constexpr auto composeFormatKey = L"MailComposeFormat";
constexpr auto newComposeFormatKey = L"MailNewComposeFormat";
constexpr auto replyComposeFormatKey = L"MailReplyComposeFormat";
constexpr auto composeSpellingKey = L"MailCheckSpellingBeforeSend";

void migrate_mail_settings() {
    const auto copy = [](const wchar_t* oldGroup,const wchar_t* group,std::initializer_list<const wchar_t*> names) {
        const auto source = fw3::data::directory(oldGroup);
        const auto target = fw3::data::directory(group);
        if (source.empty() || target.empty()) return;
        std::error_code error;
        if (!fs::is_directory(source,error)) return;
        for (const auto name : names) {
            const auto file = std::wstring(name) + L".bin";
            const auto from = source / file;
            const auto to = target / file;
            if (fs::exists(to,error) || !fs::is_regular_file(from,error)) continue;
            fs::create_directories(target,error);
            if (!error) CopyFileW(from.c_str(),to.c_str(),TRUE);
        }
    };
    copy(L"FW3 Document Edit",mailSettings,
         {L"MailSignature",composeFormatKey,newComposeFormatKey,replyComposeFormatKey,composeSpellingKey});
    copy(L"FW3 Document Edit\\MailColors",colorSettings,{L"Text",L"Highlight",L"Recent"});

    copy(L"FW3 Document Edit\\MailFormattingToolbar",formattingSettings,{L"ToolbarLayout"});
}

bool check_spelling_before_send() {
    DWORD enabled{};
    return ui::read_setting_data(mailSettings,composeSpellingKey,&enabled,sizeof(enabled)) && enabled == 1;
}

std::optional<bool> choose_spelling_options(HWND owner,ui::Theme theme) {
    struct Dialog {
        ui::DialogAppearance appearance;
        HWND toggle{}, apply{}, cancel{};
        bool enabled{};
        void place(HWND window,UINT dpi) {
            appearance.apply(window,dpi);
            auto& core = appearance.core;
            ui::place(toggle,core.rect(12,10,308,38));
            ui::layout_dialog_actions(core,core.rect(12,46,308,74),{},std::array{apply,cancel});
            (void)ui::style_tool_button(toggle,core,ui::ToolIcon::none,ui::ToolLabel::toggle);
            (void)ui::style_tool_button(apply,core,ui::ToolIcon::save,ui::ToolLabel::besideIcon);
            (void)ui::style_tool_button(cancel,core,ui::ToolIcon::close,ui::ToolLabel::besideIcon);
            core.release_previous_fonts();
        }
        static INT_PTR CALLBACK procedure(HWND window,UINT message,WPARAM wp,LPARAM lp) {
            auto* state = reinterpret_cast<Dialog*>(GetWindowLongPtrW(window,DWLP_USER));
            if (message == WM_INITDIALOG) {
                state = reinterpret_cast<Dialog*>(lp);
                SetWindowLongPtrW(window,DWLP_USER,lp);
                SetWindowTextW(window,L"맞춤법 옵션");
                SetDialogDpiChangeBehavior(window,DDC_DISABLE_ALL,DDC_DISABLE_ALL);
                try {
                    state->toggle = control(window,WC_BUTTONW,L"보내기 전 맞춤법 검사",WS_TABSTOP | BS_AUTOCHECKBOX,550);
                    state->apply = control(window,WC_BUTTONW,L"저장",WS_TABSTOP | BS_DEFPUSHBUTTON,IDOK);
                    state->cancel = control(window,WC_BUTTONW,L"취소",WS_TABSTOP,IDCANCEL);
                } catch (const Error&) { EndDialog(window,IDCANCEL); return TRUE; }
                SendMessageW(state->toggle,BM_SETCHECK,state->enabled ? BST_CHECKED : BST_UNCHECKED,0);
                SendMessageW(window,DM_SETDEFID,IDOK,0);
                const auto dpi = GetDpiForWindow(window);
                const auto size = ui::window_size(window,dpi,320,86);
                RECT bounds{};
                GetWindowRect(GetWindow(window,GW_OWNER),&bounds);
                SetWindowPos(window,nullptr,(bounds.left+bounds.right-size.cx)/2,(bounds.top+bounds.bottom-size.cy)/2,
                    size.cx,size.cy,SWP_NOACTIVATE | SWP_NOZORDER);
                state->place(window,dpi);
                SetFocus(state->toggle);
                return FALSE;
            }
            if (!state) return FALSE;
            if (message == WM_DPICHANGED) {
                ui::apply_dpi_rect(window,*reinterpret_cast<const RECT*>(lp));
                state->place(window,HIWORD(wp));
                return TRUE;
            }
            if (message == WM_COMMAND && LOWORD(wp) == IDOK) {
                state->enabled = SendMessageW(state->toggle,BM_GETCHECK,0,0) == BST_CHECKED;
                EndDialog(window,IDOK);
                return TRUE;
            }
            if (message == WM_CLOSE || (message == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
                EndDialog(window,IDCANCEL);
                return TRUE;
            }
            return FALSE;
        }
    };
    struct Template { DLGTEMPLATE style; WORD menu{}, type{}, title{}; };
    alignas(DWORD) Template data{{WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER,
        0,0,0,0,1,1}};
    Dialog state{ui::DialogAppearance(theme)};
    state.enabled = check_spelling_before_send();
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&data.style,owner,Dialog::procedure,
        reinterpret_cast<LPARAM>(&state)) != IDOK) return {};
    return state.enabled;
}

ComposeFormat saved_compose_format(bool reply = false) {
    ComposeFormat value;
    if (ui::read_setting_data(mailSettings,reply ? replyComposeFormatKey : newComposeFormatKey,&value,sizeof(value)))
        return value;
    if (!ui::read_setting_data(mailSettings,composeFormatKey,&value,sizeof(value))) return {};
    return value;
}

ComposeFormat read_compose_format(bool reply = false) {
    auto value = saved_compose_format(reply);
    if (value.valid()) return value;
    // Outlook stores its simple stationery as an ANSI CHARFORMAT, including
    // the code page of the face name. Ignore incomplete or unknown records.
    CHARFORMATA font{};
    DWORD bytes = sizeof(font);
    if (RegGetValueW(HKEY_CURRENT_USER,LR"(Software\Microsoft\Office\16.0\Common\MailSettings)",
            reply ? L"ReplyFontSimple" : L"ComposeFontSimple",RRF_RT_REG_BINARY,nullptr,&font,&bytes) == ERROR_SUCCESS &&
        bytes == sizeof(font) && font.cbSize == sizeof(font) &&
        (font.dwMask & (CFM_FACE|CFM_SIZE)) == (CFM_FACE|CFM_SIZE) &&
        std::ranges::find(font.szFaceName,'\0') != std::end(font.szFaceName)) {
        CHARSETINFO info{};
        const auto codepage = TranslateCharsetInfo(reinterpret_cast<DWORD*>(static_cast<ULONG_PTR>(font.bCharSet)),
            &info,TCI_SRCCHARSET) ? info.ciACP : CP_ACP;
        value = {};
        value.height = font.yHeight;
        value.charset = font.bCharSet;
        value.pitch = font.bPitchAndFamily;
        if ((font.dwMask & CFM_COLOR) && !(font.dwEffects & CFE_AUTOCOLOR)) value.color = font.crTextColor;
        if (MultiByteToWideChar(codepage,MB_ERR_INVALID_CHARS,font.szFaceName,-1,value.face,LF_FACESIZE) &&
            value.valid()) return value;
    }
    return ComposeFormat{L"맑은 고딕",220,CLR_INVALID,HANGEUL_CHARSET,DEFAULT_PITCH | FF_SWISS};
}

bool write_compose_format(bool reply,const ComposeFormat& value) {
    return ui::write_setting_data(mailSettings,reply ? replyComposeFormatKey : newComposeFormatKey,
        &value,sizeof(value));
}

Signature read_signature() {
    std::array<wchar_t,signatureLimit+4> saved{};
    if (!ui::read_setting_text(mailSettings,L"MailSignature",saved.data(),sizeof(saved)) ||
        saved[2] != L'\n') return {};
    return {std::wstring(saved.data()+3),saved[0] == L'1',saved[1] == L'1'};
}

std::optional<Signature> choose_signature(HWND owner,ui::Theme theme,Signature current) {
    struct Dialog {
        ui::DialogAppearance appearance;
        Signature value;
        HWND body{}, newMail{}, replies{}, apply{}, cancel{};
        static INT_PTR CALLBACK procedure(HWND window,UINT message,WPARAM wp,LPARAM lp) {
            auto* state = reinterpret_cast<Dialog*>(GetWindowLongPtrW(window,DWLP_USER));
            if (message == WM_INITDIALOG) {
                state = reinterpret_cast<Dialog*>(lp);
                SetWindowLongPtrW(window,DWLP_USER,reinterpret_cast<LONG_PTR>(state));
                SetWindowTextW(window,L"메일 서명");
                SetDialogDpiChangeBehavior(window,DDC_DISABLE_ALL,DDC_DISABLE_ALL);
                try {
                    state->body = control(window,WC_EDITW,state->value.body.c_str(),
                        WS_BORDER | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL,550);
                    state->newMail = control(window,WC_BUTTONW,L"새 메일에 자동 삽입",WS_TABSTOP | BS_AUTOCHECKBOX,551);
                    state->replies = control(window,WC_BUTTONW,L"회신 및 전달에 자동 삽입",WS_TABSTOP | BS_AUTOCHECKBOX,552);
                    state->apply = control(window,WC_BUTTONW,L"저장",WS_TABSTOP | BS_DEFPUSHBUTTON,IDOK);
                    state->cancel = control(window,WC_BUTTONW,L"취소",WS_TABSTOP,IDCANCEL);
                } catch (const Error&) { EndDialog(window,IDCANCEL); return TRUE; }
                SendMessageW(state->body,EM_SETLIMITTEXT,signatureLimit,0);
                SendMessageW(state->newMail,BM_SETCHECK,state->value.newMail ? BST_CHECKED : BST_UNCHECKED,0);
                SendMessageW(state->replies,BM_SETCHECK,state->value.replies ? BST_CHECKED : BST_UNCHECKED,0);
                SendMessageW(window,DM_SETDEFID,IDOK,0);
                state->place(window,GetDpiForWindow(window),true);
                SetFocus(state->body);
                return FALSE;
            }
            if (!state) return FALSE;
            if (message == WM_DPICHANGED) {
                ui::apply_dpi_rect(window,*reinterpret_cast<const RECT*>(lp));
                state->place(window,HIWORD(wp),false);
                return TRUE;
            }
            if (message == WM_COMMAND && LOWORD(wp) == IDOK) {
                state->value = {text(state->body),SendMessageW(state->newMail,BM_GETCHECK,0,0) == BST_CHECKED,
                    SendMessageW(state->replies,BM_GETCHECK,0,0) == BST_CHECKED};
                EndDialog(window,IDOK);
                return TRUE;
            }
            if (message == WM_CLOSE || (message == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
                EndDialog(window,IDCANCEL);
                return TRUE;
            }
            return FALSE;
        }
        void place(HWND window,UINT dpi,bool center) {
            appearance.apply(window,dpi);
            auto& core = appearance.core;
            const auto size = ui::window_size(window,dpi,420,225);
            RECT bounds{};
            GetWindowRect(center ? GetWindow(window,GW_OWNER) : window,&bounds);
            auto x = center ? (bounds.left+bounds.right-size.cx)/2 : bounds.left;
            auto y = center ? (bounds.top+bounds.bottom-size.cy)/2 : bounds.top;
            MONITORINFO monitor{sizeof(monitor)};
            if (center && GetMonitorInfoW(MonitorFromRect(&bounds,MONITOR_DEFAULTTONEAREST),&monitor)) {
                const auto& work = monitor.rcWork;
                x = std::clamp(x,work.left,std::max(work.left,work.right-size.cx));
                y = std::clamp(y,work.top,std::max(work.top,work.bottom-size.cy));
            }
            SetWindowPos(window,nullptr,x,y,size.cx,size.cy,SWP_NOACTIVATE | SWP_NOZORDER);
            ui::place(body,core.rect(12,12,408,116));
            ui::place(newMail,core.rect(12,123,408,149));
            ui::place(replies,core.rect(12,153,408,179));
            core.set_font(body);
            (void)ui::style_scrollbars(core,body);
            SendMessageW(body,EM_SETMARGINS,EC_LEFTMARGIN | EC_RIGHTMARGIN,MAKELPARAM(core.px(6),core.px(6)));
            (void)ui::style_tool_button(newMail,core,ui::ToolIcon::none,ui::ToolLabel::toggle);
            (void)ui::style_tool_button(replies,core,ui::ToolIcon::none,ui::ToolLabel::toggle);
            const std::array actions{apply,cancel};
            ui::layout_dialog_actions(core,core.rect(12,188,408,216),{},actions);
            (void)ui::style_tool_button(apply,core,ui::ToolIcon::save,ui::ToolLabel::besideIcon);
            (void)ui::style_tool_button(cancel,core,ui::ToolIcon::close,ui::ToolLabel::besideIcon);
            core.release_previous_fonts();
        }
    };
    struct Template { DLGTEMPLATE style; WORD menu{}, type{}, title{}; };
    alignas(DWORD) Template data{{WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME,0,0,0,0,1,1}};
    Dialog state{ui::DialogAppearance(theme),std::move(current)};
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&data.style,owner,Dialog::procedure,
        reinterpret_cast<LPARAM>(&state)) != IDOK) return std::nullopt;
    return std::move(state.value);
}

struct LinkValue { std::wstring label, url; };

bool mentions_attachment(std::wstring_view body) {
    constexpr std::wstring_view phrases[]{
        L"첨부했습니다",L"첨부하였습니다",L"첨부합니다",L"첨부드립니다",L"첨부 드립니다",L"첨부하여 보냅니다",
        L"첨부 파일을 보냅니다",L"첨부 파일을 참고",L"첨부 파일 참고",L"첨부 파일 참조",
        L"find attached",L"see attached",L"i have attached",L"i've attached",L"i attached",
        L"attached is",L"attached are",L"see the attached",L"find enclosed"
    };
    while (!body.empty()) {
        const auto end = body.find_first_of(L"\r\n");
        auto line = body.substr(0,end);
        const auto start = line.find_first_not_of(L" \t");
        if (start != line.npos) {
            line.remove_prefix(start);
            if (line == L"--" || line == L"-- " || line == L"-----Original Message-----") break;
            if (!line.starts_with(L'>')) {
                std::wstring folded(line);
                std::ranges::transform(folded,folded.begin(),[](wchar_t ch) {
                    return ch >= L'A' && ch <= L'Z' ? static_cast<wchar_t>(ch+L'a'-L'A') : ch;
                });
                if (std::ranges::any_of(phrases,[&](auto phrase) { return folded.find(phrase) != folded.npos; }))
                    return true;
            }
        }
        if (end == body.npos) break;
        body.remove_prefix(end+1);
    }
    return false;
}

std::wstring send_confirmation(const wire::Document& message,std::wstring_view visibleBody) {
    const bool blankSubject = message.subject.find_first_not_of(" \t\r\n") == std::string::npos;
    const bool hasAttachment = std::ranges::any_of(message.attachments,[](const wire::Attachment& part) {
        return part.index != wire::newInlineImage && part.contentId.empty();
    });
    std::wstring prompt = L"이 메일을 보내시겠습니까?\r\n\r\n";
    prompt += blankSubject ? L"제목이 비어 있습니다." : from_utf8(message.subject);
    if (!hasAttachment && mentions_attachment(visibleBody)) prompt += L"\r\n본문에 첨부를 언급했지만 첨부 파일이 없습니다.";
    if (!message.to.empty()) prompt += L"\r\n받는 사람  " + from_utf8(message.to);
    if (!message.cc.empty()) prompt += L"\r\n참조  " + from_utf8(message.cc);
    if (!message.bcc.empty()) prompt += L"\r\n숨은 참조  " + from_utf8(message.bcc);
    return prompt;
}

struct LinkSelection { CHARRANGE range; LinkValue value; };

std::wstring pasted_link_target(std::wstring_view value) {
    if (valid_link(value)) return std::wstring(value);
    if (value.size() <= 2048 && value.size() > 4 &&
        CompareStringOrdinal(value.data(),4,L"www.",4,TRUE) == CSTR_EQUAL) {
        auto url = L"https://" + std::wstring(value);
        if (valid_link(url)) return url;
    }
    return {};
}

std::wstring clipboard_text(HWND owner,size_t maximum,bool* overLimit = nullptr) {
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(owner)) return {};
    struct Clipboard { ~Clipboard() { CloseClipboard(); } } clipboard;
    const auto data = GetClipboardData(CF_UNICODETEXT);
    if (!data) return {};
    const auto chars = static_cast<const wchar_t*>(GlobalLock(data));
    if (!chars) return {};
    struct Lock { HGLOBAL handle; ~Lock() { GlobalUnlock(handle); } } lock{data};
    const auto capacity = std::min(maximum+1,GlobalSize(data)/sizeof(wchar_t));
    const auto length = wcsnlen_s(chars,capacity);
    if (overLimit) *overLimit = length > maximum;
    return length < capacity ? std::wstring(chars,length) : std::wstring{};
}

std::wstring_view trim_css(std::wstring_view text) {
    constexpr std::wstring_view whitespace = L" \t\r\n";
    const auto first = text.find_first_not_of(whitespace);
    return first == text.npos ? std::wstring_view{} : text.substr(first,text.find_last_not_of(whitespace)-first+1);
}

std::wstring ascii_lower(std::wstring_view text) {
    std::wstring result(text);
    for (auto& ch : result) if (ch >= L'A' && ch <= L'Z') ch += L'a'-L'A';
    return result;
}

std::optional<COLORREF> clipboard_css_color(std::wstring_view text) {
    const auto lower = ascii_lower(trim_css(text));
    text = lower;
    if (text.starts_with(L'#')) {
        text.remove_prefix(1);
        if (text.size() == 6) return read_rgb(text);
        if (text.size() == 3) {
            const wchar_t hex[]{text[0],text[0],text[1],text[1],text[2],text[2]};
            return read_rgb(std::wstring_view(hex,6));
        }
    }
    constexpr std::pair<std::wstring_view,COLORREF> named[]{
        {L"black",RGB(0,0,0)},{L"silver",RGB(192,192,192)},{L"gray",RGB(128,128,128)},{L"white",RGB(255,255,255)},
        {L"maroon",RGB(128,0,0)},{L"red",RGB(255,0,0)},{L"purple",RGB(128,0,128)},{L"fuchsia",RGB(255,0,255)},
        {L"green",RGB(0,128,0)},{L"lime",RGB(0,255,0)},{L"olive",RGB(128,128,0)},{L"yellow",RGB(255,255,0)},
        {L"navy",RGB(0,0,128)},{L"blue",RGB(0,0,255)},{L"teal",RGB(0,128,128)},{L"aqua",RGB(0,255,255)},
        {L"orange",RGB(255,165,0)}};
    if (const auto found = std::ranges::find(named,text,&std::pair<std::wstring_view,COLORREF>::first);
        found != std::end(named)) return found->second;
    if (!text.starts_with(L"rgb(") || !text.ends_with(L')')) return {};
    text = text.substr(4,text.size()-5);
    const auto separator = text.find(L',') != text.npos ? L"," : L" \t\r\n";
    std::array<unsigned,3> channels{};
    for (size_t i=0; i<channels.size(); ++i) {
        text = trim_css(text);
        const auto end = text.find_first_of(separator);
        if ((end == text.npos) != (i == channels.size()-1)) return {};
        auto channel = trim_css(text.substr(0,end));
        const bool percent = channel.ends_with(L'%');
        if (percent) channel.remove_suffix(1);
        if (channel.empty() || channel.size() > 3) return {};
        for (const auto c : channel) {
            if (c < L'0' || c > L'9') return {};
            channels[i] = channels[i]*10 + c-L'0';
        }
        if (channels[i] > (percent ? 100u : 255u)) return {};
        if (percent) channels[i] = MulDiv(channels[i],255,100);
        if (end != text.npos) text.remove_prefix(end+1);
    }
    return RGB(channels[0],channels[1],channels[2]);
}

struct ClipboardTagAttributes {
    std::wstring_view style, color, href;
};
bool read_clipboard_tag_attributes(std::wstring_view& remaining,ClipboardTagAttributes& attributes) {
    const auto skip_whitespace = [&] {
        const auto first = remaining.find_first_not_of(L" \t\r\n");
        remaining.remove_prefix(first == remaining.npos ? remaining.size() : first);
    };
    for (;;) {
        skip_whitespace();
        if (remaining.starts_with(L'>')) {
            remaining.remove_prefix(1);
            return true;
        }
        const auto end = remaining.find_first_of(L"\t\r\n =/>");
        if (!end || end == remaining.npos) return false;
        const auto name = ascii_lower(remaining.substr(0,end));
        remaining.remove_prefix(end);
        skip_whitespace();
        if (!remaining.starts_with(L'=')) continue;
        remaining.remove_prefix(1);
        skip_whitespace();
        if (remaining.empty()) return false;
        const auto quote = remaining.front();
        const bool quoted = quote == L'"' || quote == L'\'';
        if (quoted) remaining.remove_prefix(1);
        const auto stop = quoted ? remaining.find(quote) : remaining.find_first_of(L" \t\r\n>");
        if (stop == remaining.npos || (!quoted && !stop)) return false;
        if (name == L"style") attributes.style = remaining.substr(0,stop);
        if (name == L"color") attributes.color = remaining.substr(0,stop);
        if (name == L"href") attributes.href = remaining.substr(0,stop);
        remaining.remove_prefix(stop+quoted);
    }
}

std::optional<std::vector<TextRun>> clipboard_html_runs(std::wstring_view fragment,unsigned paragraphBreaks = 1,
                                                       unsigned lastBreaks = 0) {
    std::wstring markup(richOpen);
    enum class Tag { span, font, mark, division, paragraph, link };
    struct Span { Tag tag; unsigned count; bool linked; };
    std::vector<Span> spans;
    unsigned pendingBreaks = 0, trailingBreaks = 0;
    bool hasContent = false;
    const auto append_break = [&] {
        markup += L"<br>";
        ++trailingBreaks;
        hasContent = true;
    };
    const auto before_content = [&] {
        while (trailingBreaks < pendingBreaks) append_break();
        pendingBreaks = 0;
    };
    for (size_t i=0; i<fragment.size();) {
        const auto current = fragment.substr(i);
        if (current.starts_with(L"&nbsp;")) {
            before_content();
            markup += L' ';
            hasContent = true;
            trailingBreaks = 0;
            i += 6;
        } else {
            if (current.starts_with(L'<')) {
                auto tagText = current.substr(1);
                const bool closing = tagText.starts_with(L'/');
                if (closing) tagText.remove_prefix(1);
                const auto end = tagText.find_first_of(L" \t\r\n/>");
                if (end == tagText.npos) return {};
                const auto name = ascii_lower(tagText.substr(0,end));
                constexpr std::pair<std::wstring_view,Tag> tags[]{
                    {L"span",Tag::span},{L"font",Tag::font},{L"mark",Tag::mark},
                    {L"div",Tag::division},{L"p",Tag::paragraph},{L"a",Tag::link}};
                const auto known = std::ranges::find(tags,name,&std::pair<std::wstring_view,Tag>::first);
                if (name == L"br" && !closing) {
                    const auto endTag = current.find(L'>');
                    if (endTag == current.npos) return {};
                    const auto attributes = trim_css(current.substr(end+1,endTag-end-1));
                    if (!attributes.empty() && attributes != L"/") return {};
                    before_content();
                    append_break();
                    i += endTag+1;
                    continue;
                }
                if (known != std::end(tags)) {
                    const auto tag = known->second;
                    if (hasContent && (tag == Tag::division || tag == Tag::paragraph))
                        pendingBreaks = std::max(pendingBreaks,tag == Tag::paragraph ? paragraphBreaks : 1u);
                    tagText.remove_prefix(end);
                    if (closing) {
                        if (spans.empty() || spans.back().tag != tag || !trim_css(tagText).starts_with(L'>')) return {};
                        for (unsigned n=0; n<spans.back().count; ++n) markup += L"</span>";
                        if (spans.back().linked) markup += L"</a>";
                        spans.pop_back();
                        i += current.find(L'>')+1;
                        continue;
                    }
                    ClipboardTagAttributes attributes;
                    if (spans.size() == 64 || !read_clipboard_tag_attributes(tagText,attributes)) return {};
                    bool linked = false;
                    if (tag == Tag::link && !attributes.href.empty() && attributes.href.size() <= 12288) {
                        if (const auto href = html_attribute(attributes.href); href && valid_link(*href)) {
                            before_content();
                            markup += L"<a href=\"" + html_text(*href) + L"\">";
                            linked = true;
                        }
                    }
                    auto style = attributes.style;
                    auto color = tag == Tag::font ? clipboard_css_color(attributes.color) : std::nullopt;
                    auto fill = tag == Tag::mark ? std::optional(RGB(255,255,0)) : std::nullopt;
                    while (!style.empty()) {
                        const auto semicolon = style.find(L';');
                        const auto declaration = style.substr(0,semicolon);
                        const auto colon = declaration.find(L':');
                        if (colon != declaration.npos) {
                            const auto property = ascii_lower(trim_css(declaration.substr(0,colon)));
                            if (property == L"color" || property == L"background-color")
                                if (const auto value = clipboard_css_color(declaration.substr(colon+1)))
                                    (property == L"color" ? color : fill) = value;
                        }
                        if (semicolon == style.npos) break;
                        style.remove_prefix(semicolon+1);
                    }
                    if (color) markup += L"<span style=\"color:#" + rgb_hex(*color) + L"\">";
                    if (fill) markup += L"<span style=\"background-color:#" + rgb_hex(*fill) + L"\">";
                    spans.push_back({tag,static_cast<unsigned>(color.has_value())+fill.has_value(),linked});
                    i += current.size()-tagText.size();
                    continue;
                }
            }
            if (current.front() != L'<') {
                if (pendingBreaks && (current.front() == L'\r' || current.front() == L'\n')) {
                    const auto nonspace = current.find_first_not_of(L" \t\r\n");
                    if (nonspace == current.npos || current[nonspace] == L'<') {
                        i += nonspace == current.npos ? current.size() : nonspace;
                        continue;
                    }
                }
                before_content();
                hasContent = true;
                trailingBreaks = 0;
            }
            markup += fragment[i++];
        }
    }
    if (!spans.empty()) return {};
    if (pendingBreaks) {
        pendingBreaks = std::min(pendingBreaks,lastBreaks);
        before_content();
    }
    markup += richClose;
    auto runs = read_rich_body(markup);
    if (!runs || runs->size() > 256 || std::ranges::any_of(*runs,[](const auto& run) {
            return run.kind != TextRun::text || !run.imageId.empty();
        }) || std::ranges::none_of(*runs,[](const auto& run) {
            return run.color != CLR_INVALID || run.highlight != CLR_INVALID || !run.href.empty();
        })) return {};
    return runs;
}

std::wstring clipboard_html_fragment(HWND owner,UINT format) {
    constexpr size_t limit = 256*1024;
    if (!OpenClipboard(owner)) return {};
    struct Clipboard { ~Clipboard() { CloseClipboard(); } } clipboard;
    const auto data = GetClipboardData(format);
    if (!data) return {};
    const auto raw = static_cast<const char*>(GlobalLock(data));
    if (!raw) return {};
    struct Lock { HGLOBAL handle; ~Lock() { GlobalUnlock(handle); } } lock{data};
    const auto capacity = std::min(GlobalSize(data),limit+1);
    const std::string_view bytes(raw,strnlen_s(raw,capacity));
    if (bytes.size() > limit) return {};
    const auto offset = [&](std::string_view field) -> std::optional<size_t> {
        const auto header = bytes.substr(0,1024);
        const auto at = header.find(field);
        if (at == header.npos) return {};
        const auto start = header.data()+at+field.size();
        size_t result{};
        const auto parsed = std::from_chars(start,header.data()+header.size(),result);
        return parsed.ec == std::errc{} && parsed.ptr < bytes.data()+bytes.size() &&
            (*parsed.ptr == '\r' || *parsed.ptr == '\n') ? std::optional(result) : std::nullopt;
    };
    const auto start = offset("StartFragment:");
    const auto end = offset("EndFragment:");
    if (!start || !end || *start >= *end || *end > bytes.size()) return {};
    return from_utf8(bytes.substr(*start,*end-*start));
}

using ClipboardTable = std::vector<std::vector<std::wstring>>;

std::optional<ClipboardTable> read_clipboard_table(std::wstring_view value) {
    if (value.empty() || value.find_first_of(L"\a\ufff9\ufffa\ufffb\ufffc\uffff") != value.npos) return {};
    ClipboardTable rows(1);
    rows.back().emplace_back();
    bool quoted = false, closed = false;
    for (size_t i=0; i<value.size(); ++i) {
        auto& field = rows.back().back();
        const auto ch = value[i];
        if (quoted && ch == L'"') {
            if (i+1 < value.size() && value[i+1] == L'"') { field += ch; ++i; }
            else { quoted = false; closed = true; }
        } else if (!quoted && ch == L'\t') {
            if (rows.back().size() == 63) return {};
            rows.back().emplace_back();
            closed = false;
        } else if (ch == L'\r' || ch == L'\n') {
            if (ch == L'\r' && i+1 < value.size() && value[i+1] == L'\n') ++i;
            if (quoted) field += L'\r';
            else if (i+1 < value.size()) {
                if (rows.size() == 63) return {};
                rows.emplace_back(1);
                closed = false;
            }
        } else if (closed) return {};
        else if (!quoted && field.empty() && ch == L'"') quoted = true;
        else field += ch;
    }
    const auto columns = rows.front().size();
    if (quoted || (rows.size() == 1 && columns == 1) ||
        std::ranges::any_of(rows,[&](const auto& row) { return row.size() != columns; })) return {};
    return rows;
}

std::vector<fs::path> file_drop_paths(HDROP drop) {
    std::vector<fs::path> paths;
    const auto count = DragQueryFileW(drop,UINT_MAX,nullptr,0);
    for (UINT i=0; i<count; ++i) {
        const auto length = DragQueryFileW(drop,i,nullptr,0);
        if (!length) continue;
        std::wstring path(length+1,L'\0');
        if (DragQueryFileW(drop,i,path.data(),length+1) == length) {
            path.resize(length);
            paths.emplace_back(std::move(path));
        }
    }
    return paths;
}

FORMATETC file_drop_format() noexcept {
    return {CF_HDROP,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
}

std::optional<LinkValue> clipboard_link(HWND owner) {
    if (IsClipboardFormatAvailable(RegisterClipboardFormatW(L"Rich Text Format")) ||
        IsClipboardFormatAvailable(RegisterClipboardFormatW(L"HTML Format"))) return {};
    auto label = clipboard_text(owner,2048);
    auto url = pasted_link_target(label);
    if (url.empty()) return {};
    return LinkValue{std::move(label),std::move(url)};
}

std::optional<LinkSelection> link_selection(HWND edit,ITextRange2& target) {
    CHARRANGE selection{};
    SendMessageW(edit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
    const auto first = selection.cpMin, last = selection.cpMax;
    if (FAILED(target.SetRange(first,std::max(first+1,last)))) return std::nullopt;
    auto url = read_link(target);
    if (!url.empty()) {
        if (FAILED(target.GetStart(&selection.cpMin)) || FAILED(target.GetEnd(&selection.cpMax))) return std::nullopt;
        if (selection.cpMin > first || selection.cpMax < last) return std::nullopt;
    } else if (FAILED(target.SetRange(first,last))) return std::nullopt;
    BSTR value{};
    if (FAILED(target.GetText2(tomNoHidden,&value))) return std::nullopt;
    std::wstring label(value ? value : L"",SysStringLen(value));
    SysFreeString(value);
    if (label.size() > 8192 || label.find_first_of(L"\r\n\a\ufffc\ufff9\ufffb") != label.npos) return std::nullopt;
    return LinkSelection{selection,{std::move(label),std::move(url)}};
}

bool apply_link(ITextDocument& document,ITextRange2& target,const LinkSelection& original,const LinkValue& change) {
    if (change.label.empty() || (!change.url.empty() && !valid_link(change.url))) return false;
    if (original.value.label == change.label && original.value.url == change.url) return true;
    const auto& range = original.range;
    if (FAILED(target.SetRange(range.cpMin,range.cpMax))) return false;
    const bool replaceLabel = original.value.label != change.label || change.url.empty();
    const auto quoted = change.url.empty() ? std::wstring{} : L"\"" + change.url + L"\"";
    const std::unique_ptr<wchar_t,decltype(&SysFreeString)> label(
        replaceLabel ? SysAllocString(change.label.c_str()) : nullptr,SysFreeString);
    const std::unique_ptr<wchar_t,decltype(&SysFreeString)> url(
        quoted.empty() ? nullptr : SysAllocString(quoted.c_str()),SysFreeString);
    if ((replaceLabel && !label) || (!quoted.empty() && !url) || FAILED(document.BeginEditCollection())) return false;
    HRESULT result = S_OK;
    if (replaceLabel) {
        result = target.SetText2(original.value.url.empty() ? 0 : tomUnlink,label.get());
        if (SUCCEEDED(result))
            result = target.SetRange(range.cpMin,range.cpMin+static_cast<LONG>(change.label.size()));
    }
    if (SUCCEEDED(result) && url) result = target.SetURL(url.get());
    document.EndEditCollection();
    return SUCCEEDED(result);
}

std::optional<LinkValue> choose_link(HWND owner,ui::Theme theme,LinkValue value,bool descriptionOnly = false) {
    constexpr int labelId = 520, urlId = 521, removeId = 522, errorId = 523;
    struct Dialog {
        ui::DialogAppearance appearance;
        LinkValue value;
        bool descriptionOnly;
        HWND label{}, url{}, labelCaption{}, urlCaption{}, error{}, remove{}, ok{}, cancel{};

        static INT_PTR CALLBACK procedure(HWND window,UINT message,WPARAM wp,LPARAM lp) {
            auto* state = reinterpret_cast<Dialog*>(GetWindowLongPtrW(window,DWLP_USER));
            if (message == WM_INITDIALOG) {
                state = reinterpret_cast<Dialog*>(lp);
                SetWindowLongPtrW(window,DWLP_USER,reinterpret_cast<LONG_PTR>(state));
                SetWindowTextW(window,state->descriptionOnly ? L"그림 대체 텍스트" :
                    state->value.url.empty() ? L"링크 삽입" : L"링크 편집");
                SetDialogDpiChangeBehavior(window,DDC_DISABLE_ALL,DDC_DISABLE_ALL);
                try {
                    state->labelCaption = control(window,WC_STATICW,state->descriptionOnly ? L"대체 텍스트" : L"표시할 텍스트",SS_CENTERIMAGE);
                    state->label = control(window,WC_EDITW,state->value.label.c_str(),WS_TABSTOP | ES_AUTOHSCROLL,labelId);
                    if (!state->descriptionOnly) {
                        state->urlCaption = control(window,WC_STATICW,L"주소",SS_CENTERIMAGE);
                        state->url = control(window,WC_EDITW,state->value.url.c_str(),WS_TABSTOP | ES_AUTOHSCROLL,urlId);
                        state->error = control(window,WC_STATICW,L"",SS_CENTERIMAGE,errorId);
                        if (!state->value.url.empty())
                            state->remove = control(window,WC_BUTTONW,L"링크 제거",WS_TABSTOP,removeId);
                    }
                    state->ok = control(window,WC_BUTTONW,L"확인",WS_TABSTOP | BS_DEFPUSHBUTTON,IDOK);
                    state->cancel = control(window,WC_BUTTONW,L"취소",WS_TABSTOP,IDCANCEL);
                } catch (const Error&) { EndDialog(window,IDCANCEL); return TRUE; }
                SendMessageW(state->label,EM_SETLIMITTEXT,state->descriptionOnly ? 512 : 8192,0);
                SendMessageW(state->url,EM_SETLIMITTEXT,2048,0);
                SendMessageW(state->url,EM_SETCUEBANNER,0,reinterpret_cast<LPARAM>(L"https://"));
                SendMessageW(window,DM_SETDEFID,IDOK,0);
                state->place(window,GetDpiForWindow(window));
                const auto field = state->descriptionOnly ? state->label : state->url;
                SetFocus(field);
                SendMessageW(field,EM_SETSEL,0,-1);
                return FALSE;
            }
            if (!state) return FALSE;
            if (message == WM_DPICHANGED) {
                ui::apply_dpi_rect(window,*reinterpret_cast<const RECT*>(lp));
                state->place(window,HIWORD(wp));
                return TRUE;
            }
            if (message == WM_COMMAND) {
                switch (LOWORD(wp)) {
                case IDOK: {
                    if (state->descriptionOnly) {
                        state->value.label = text(state->label);
                        EndDialog(window,IDOK);
                        return TRUE;
                    }
                    auto url = text(state->url);
                    const auto first = url.find_first_not_of(L" \t");
                    if (first != url.npos) url = url.substr(first,url.find_last_not_of(L" \t")-first+1);
                    if (!valid_link(url)) {
                        SetWindowTextW(state->error,L"http://, https:// 또는 mailto: 주소를 입력하세요.");
                        SetFocus(state->url);
                        return TRUE;
                    }
                    auto label = text(state->label);
                    if (label.find_first_not_of(L" \t") == label.npos) label = url;
                    state->value = {std::move(label),std::move(url)};
                    EndDialog(window,IDOK);
                    return TRUE;
                }
                case removeId:
                    state->value.url.clear();
                    EndDialog(window,IDOK);
                    return TRUE;
                case IDCANCEL: EndDialog(window,IDCANCEL); return TRUE;
                }
            }
            if (message == WM_CLOSE) { EndDialog(window,IDCANCEL); return TRUE; }
            return FALSE;
        }

        void place(HWND window,UINT dpi) {
            appearance.apply(window,dpi);
            const auto& ui = appearance.core;
            const auto size = fw3::ui::window_size(window,dpi,464,descriptionOnly ? 91 : 150);
            RECT bounds{}, owner{};
            GetWindowRect(window,&bounds);
            GetWindowRect(GetWindow(window,GW_OWNER),&owner);
            MONITORINFO monitor{sizeof(monitor)};
            if (GetMonitorInfoW(MonitorFromRect(&owner,MONITOR_DEFAULTTONEAREST),&monitor)) {
                bounds.left = std::max(monitor.rcWork.left,
                    std::min((owner.left+owner.right-size.cx)/2,monitor.rcWork.right-size.cx));
                bounds.top = std::max(monitor.rcWork.top,
                    std::min((owner.top+owner.bottom-size.cy)/2,monitor.rcWork.bottom-size.cy));
            }
            SetWindowPos(window,nullptr,bounds.left,bounds.top,size.cx,size.cy,SWP_NOACTIVATE | SWP_NOZORDER);
            fw3::ui::place(labelCaption,ui.rect(12,12,116,39));
            fw3::ui::place(label,ui.rect(116,12,452,39));
            fw3::ui::place(urlCaption,ui.rect(12,46,116,73));
            fw3::ui::place(url,ui.rect(116,46,452,73));
            fw3::ui::place(error,ui.rect(12,77,452,104));
            fw3::ui::style_dialog_field(label,ui);
            fw3::ui::style_dialog_field(url,ui);
            const std::array leading{remove};
            const std::array trailing{ok,cancel};
            const int actions = descriptionOnly ? 51 : 110;
            fw3::ui::layout_dialog_actions(ui,ui.rect(12,actions,452,actions+28),
                remove ? std::span<const HWND>(leading) : std::span<const HWND>{},trailing);
            if (remove) (void)fw3::ui::style_tool_button(remove,ui,fw3::ui::ToolIcon::remove,fw3::ui::ToolLabel::besideIcon);
            (void)fw3::ui::style_tool_button(ok,ui,fw3::ui::ToolIcon::apply,fw3::ui::ToolLabel::besideIcon);
            (void)fw3::ui::style_tool_button(cancel,ui,fw3::ui::ToolIcon::close,fw3::ui::ToolLabel::besideIcon);
        }
    };
    struct Template { DLGTEMPLATE style; WORD menu{}, type{}, title{}; };
    alignas(DWORD) Template data{{WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER,0,0,0,0,1,1}};
    Dialog state{ui::DialogAppearance(theme,errorId),std::move(value),descriptionOnly};
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&data.style,owner,Dialog::procedure,
        reinterpret_cast<LPARAM>(&state)) != IDOK) return std::nullopt;
    return std::move(state.value);
}

LRESULT CALLBACK font_size_proc(HWND edit,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR) {
    if (message == WM_NCDESTROY) RemoveWindowSubclass(edit,font_size_proc,id);
    if (message == WM_MOUSEWHEEL) return SendMessageW(GetParent(GetParent(edit)),fontWheel,wp,0);
    return DefSubclassProc(edit,message,wp,lp);
}

struct TextColorDialog {
    ui::Context theme;
    ui::ColorPicker picker;
    HWND owner;
    const wchar_t* title;
    const wchar_t* automatic;
    ui::Theme selectedTheme;
    COLORREF value;
    std::array<std::uint32_t,7> recent{};
};
constexpr int automaticColorButton = 503;

COLORREF argb_color(DWORD argb) {
    return argb >> 24 == 255 ? RGB((argb >> 16)&255,(argb >> 8)&255,argb&255) : CLR_INVALID;
}

using RecentColors = std::array<std::uint32_t,7>;

RecentColors recent_colors() {
    RecentColors result{};
    (void)ui::read_setting_data(colorSettings,L"Recent",&result,sizeof(result));
    return result;
}

void remember_color(COLORREF color) {
    const auto argb = color_argb(color);
    if (!argb) return;
    auto recent = recent_colors();
    if (recent.front() == argb) return;
    const auto found = std::find(recent.begin(),recent.end()-1,argb);
    std::move_backward(recent.begin(),found,found+1);
    recent.front() = argb;
    (void)ui::write_setting_data(colorSettings,L"Recent",&recent,sizeof(recent));
}

void apply_body_color(HWND edit,bool highlight,COLORREF color) {
    CHARFORMAT2W format{sizeof(format)};
    format.dwMask = highlight ? CFM_BACKCOLOR : CFM_COLOR;
    format.dwEffects = color == CLR_INVALID ? (highlight ? CFE_AUTOBACKCOLOR : CFE_AUTOCOLOR) : 0;
    if (highlight) format.crBackColor = color;
    else format.crTextColor = color;
    SendMessageW(edit,EM_SETCHARFORMAT,SCF_SELECTION,reinterpret_cast<LPARAM>(&format));
}

void layout_text_color(HWND dialog,TextColorDialog& state,const RECT& anchor,HMONITOR monitor) {
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(monitor,&info)) info.rcWork = anchor;
    const auto size = ui::window_size(dialog,state.theme.dpi(),386,state.recent[0] ? 391 : 365);
    const auto& work = info.rcWork;
    const LONG width = std::min(size.cx,work.right-work.left);
    const LONG height = std::min(size.cy,work.bottom-work.top);
    const LONG x = std::clamp((anchor.left+anchor.right-width)/2,work.left,work.right-width);
    const LONG y = std::clamp((anchor.top+anchor.bottom-height)/2,work.top,work.bottom-height);
    SetWindowPos(dialog,nullptr,x,y,width,height,SWP_NOZORDER|SWP_NOACTIVATE);
    RECT area{};
    GetClientRect(dialog,&area);
    const int margin = state.theme.px(ui::space::md);
    const int bottom = area.bottom-state.theme.px(42);
    state.picker.place({margin,margin,area.right-margin,bottom});
    state.picker.refresh_style();
    for (const auto id : {IDOK,IDCANCEL}) {
        const auto button = GetDlgItem(dialog,id);
        const int right = area.right-margin-(id == IDOK ? state.theme.px(77) : 0);
        ui::place(button,{right-state.theme.px(70),bottom+state.theme.px(4),right,area.bottom-margin});
        state.theme.set_font(button);
    }
    if (const auto button = GetDlgItem(dialog,automaticColorButton)) {
        ui::place(button,{margin,bottom+state.theme.px(4),margin+state.theme.px(105),area.bottom-margin});
        state.theme.set_font(button);
    }
    state.theme.release_previous_fonts();
    InvalidateRect(dialog,nullptr,TRUE);
}

INT_PTR CALLBACK text_color_dialog(HWND dialog,UINT message,WPARAM wp,LPARAM lp) {
    auto* state = reinterpret_cast<TextColorDialog*>(GetWindowLongPtrW(dialog,DWLP_USER));
    if (message == WM_INITDIALOG) {
        state = reinterpret_cast<TextColorDialog*>(lp);
        SetWindowLongPtrW(dialog,DWLP_USER,reinterpret_cast<LONG_PTR>(state));
        SetWindowTextW(dialog,state->title);
        SetDialogDpiChangeBehavior(dialog,DDC_DISABLE_ALL,DDC_DISABLE_ALL);
        if (!state->theme.update_resources(GetDpiForWindow(dialog),state->selectedTheme)) {
            EndDialog(dialog,IDCANCEL);
            return TRUE;
        }
        state->theme.apply_window_theme(dialog);
        if (!state->picker.create(dialog,dialog,state->theme,500,nullptr,nullptr,false,false)) {
            EndDialog(dialog,IDCANCEL);
            return TRUE;
        }
        state->picker.set_color(color_argb(state->value));
        state->picker.add_quick_colors(state->recent);
        for (const auto id : {IDOK,IDCANCEL}) {
            const auto ok = id == IDOK;
            const auto button = CreateWindowExW(0,WC_BUTTONW,ok ? L"적용" : L"취소",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | (ok ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON),
                0,0,0,0,dialog,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
            (void)ui::style_tool_button(button,state->theme,ok ? ui::ToolIcon::apply : ui::ToolIcon::close);
        }
        if (state->automatic) {
            const auto button = CreateWindowExW(0,WC_BUTTONW,state->automatic,WS_CHILD|WS_VISIBLE|WS_TABSTOP,
                0,0,0,0,dialog,reinterpret_cast<HMENU>(INT_PTR(automaticColorButton)),GetModuleHandleW(nullptr),nullptr);
            (void)ui::style_tool_button(button,state->theme,ui::ToolIcon::restore);
        }
        RECT ownerBounds{};
        GetWindowRect(state->owner,&ownerBounds);
        layout_text_color(dialog,*state,ownerBounds,MonitorFromWindow(state->owner,MONITOR_DEFAULTTONEAREST));
        return TRUE;
    }
    if (message == WM_DPICHANGED && state) {
        if (state->theme.update_resources(HIWORD(wp),state->selectedTheme)) {
            const auto& target = *reinterpret_cast<const RECT*>(lp);
            layout_text_color(dialog,*state,target,MonitorFromRect(&target,MONITOR_DEFAULTTONEAREST));
        }
        return TRUE;
    }
    if (message == WM_COMMAND && state) {
        switch (LOWORD(wp)) {
        case IDOK: {
            const auto value = state->picker.color();
            state->value = argb_color(value);
            EndDialog(dialog,IDOK);
            return TRUE;
        }
        case automaticColorButton:
            state->value = CLR_INVALID;
            EndDialog(dialog,IDOK);
            return TRUE;
        case IDCANCEL: EndDialog(dialog,IDCANCEL); return TRUE;
        }
    }
    if (message == WM_CLOSE) { EndDialog(dialog,IDCANCEL); return TRUE; }
    if (message == WM_ERASEBKGND && state) {
        RECT area{};
        GetClientRect(dialog,&area);
        ui::fill(reinterpret_cast<HDC>(wp),area,state->theme.colors().canvas);
        return TRUE;
    }
    return FALSE;
}

std::optional<COLORREF> choose_text_color(HWND owner,const ui::Context& theme,COLORREF current,
                                         const wchar_t* title = L"글자 색상",const wchar_t* automatic = L"자동") {
    struct Template { DLGTEMPLATE style; WORD menu{}, type{}, title{}; };
    alignas(DWORD) Template data{{WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER,
        0,0,0,0,1,1}};
    TextColorDialog state{{},{},owner,title,automatic,theme.theme(),current,recent_colors()};
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&data.style,owner,text_color_dialog,
        reinterpret_cast<LPARAM>(&state)) != IDOK) return std::nullopt;
    return state.value;
}

struct RecipientToken { size_t first{}, last{}; };
constexpr size_t recipientFieldLimit = 32768;

std::wstring fold_recipient_lines(std::wstring_view lines) {
    constexpr std::wstring_view space = L" \t\r\n";
    const auto first = lines.find_first_not_of(space);
    if (first == lines.npos) return {};
    lines = lines.substr(first,lines.find_last_not_of(space)-first+1);
    std::wstring result;
    result.reserve(lines.size());
    size_t tokenStart{};
    bool quote = false, angle = false, escaped = false;
    for (size_t i=0; i<lines.size(); ++i) {
        const auto ch = lines[i];
        if (ch == L'\r' || ch == L'\n') {
            const auto next = lines.find_first_not_of(space,i);
            while (!result.empty() && (result.back() == L' ' || result.back() == L'\t')) result.pop_back();
            if (next == lines.npos) break;
            if (!result.empty()) {
                const auto last = result.back();
                const auto following = lines[next];
                if (!quote && !angle && last != L',' && last != L';' && following != L',' && following != L';') {
                    bool hasAddress = false;
                    if (following == L'<')
                        (void)fw3::mail::visit_recipients(std::wstring_view(result).substr(tokenStart),
                            [&](std::wstring_view,std::wstring_view) { hasAddress = true; });
                    if (following != L'<' || hasAddress) {
                        result += L';';
                        tokenStart = result.size();
                    }
                }
                if (quote || angle || (following != L',' && following != L';')) result += L' ';
            }
            i = next-1;
            escaped = false;
            continue;
        }
        if (escaped) escaped = false;
        else if (quote && ch == L'\\') escaped = true;
        else if (!angle && ch == L'"') quote = !quote;
        else if (!quote && ch == L'<') angle = true;
        else if (!quote && ch == L'>') angle = false;
        result += ch;
        if (!quote && !angle && (ch == L',' || ch == L';')) tokenStart = result.size();
    }
    return result;
}

RecipientToken current_token(std::wstring_view value,size_t caret) {
    RecipientToken token{0,value.size()};
    bool quote = false, angle = false, escaped = false;
    for (size_t i = 0; i < value.size(); ++i) {
        const auto ch = value[i];
        if (escaped) { escaped = false; continue; }
        if (quote && ch == L'\\') { escaped = true; continue; }
        if (ch == L'"') quote = !quote;
        if (quote) continue;
        if (ch == L'<') angle = true;
        if (ch == L'>') angle = false;
        if (angle || (ch != L',' && ch != L';')) continue;
        if (i >= caret) { token.last = i; break; }
        token.first = i + 1;
    }
    while (token.first < token.last && (value[token.first] == L' ' || value[token.first] == L'\t')) ++token.first;
    return token;
}

std::wstring suggestion_label(const fw3::contacts::Contact& contact) {
    auto label = contact.name.empty() ? fw3::contacts::label(contact) : contact.name;
    if (!contact.organization.empty()) label += L" (" + contact.organization + L")";
    return label + L" · " + contact.email;
}

std::wstring append_mailboxes(std::wstring value,std::span<const fw3::contacts::Contact> recipients) {
    auto existing = fw3::contacts::parse(value);
    for (const auto& contact : recipients) {
        if (std::ranges::any_of(existing,[&](const auto& known) {
            return fw3::contacts::same_address(known.email,contact.email);
        })) continue;
        const auto end = value.find_last_not_of(L" \t\r\n");
        if (end == value.npos) value.clear();
        else if (value[end] != L',' && value[end] != L';') value += L", ";
        else if (end+1 == value.size()) value += L' ';
        value += fw3::contacts::mailbox(contact);
        existing.push_back(contact);
    }
    return value;
}

struct Editor {
    struct FileDropCallback final : IRichEditOleCallback {
        Editor& editor;
        LONG refs{1};
        bool fileDrag{};

        explicit FileDropCallback(Editor& owner) : editor(owner) {}
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** result) override {
            if (!result) return E_POINTER;
            *result = nullptr;
            if (iid != IID_IUnknown && iid != IID_IRichEditOleCallback) return E_NOINTERFACE;
            *result = static_cast<IRichEditOleCallback*>(this);
            AddRef();
            return S_OK;
        }
        ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
        ULONG STDMETHODCALLTYPE Release() override {
            const auto remaining = InterlockedDecrement(&refs);
            if (!remaining) delete this;
            return remaining;
        }
        HRESULT STDMETHODCALLTYPE GetNewStorage(IStorage** result) override {
            ComPtr<ILockBytes> memory;
            const auto hr = CreateILockBytesOnHGlobal(nullptr,TRUE,&memory);
            return FAILED(hr) ? hr : StgCreateDocfileOnILockBytes(memory.Get(),
                STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE,0,result);
        }
        HRESULT STDMETHODCALLTYPE GetInPlaceContext(IOleInPlaceFrame**,IOleInPlaceUIWindow**,OLEINPLACEFRAMEINFO*) override {
            return E_NOTIMPL;
        }
        HRESULT STDMETHODCALLTYPE ShowContainerUI(BOOL) override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE QueryInsertObject(CLSID*,IStorage*,LONG) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE DeleteObject(IOleObject*) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE QueryAcceptData(IDataObject* data,CLIPFORMAT* format,DWORD operation,
                                                   BOOL commit,HGLOBAL) override {
            auto files = file_drop_format();
            const bool acceptsFiles = data && (operation == RECO_DROP || operation == RECO_PASTE) &&
                (!format || !*format || *format == CF_HDROP) && data->QueryGetData(&files) == S_OK;
            if (operation == RECO_DROP) fileDrag = acceptsFiles;
            if (!acceptsFiles) return S_OK;
            if (!editor.can_attach_files()) return E_ACCESSDENIED;
            if (format) *format = CF_HDROP;
            if (!commit) return S_FALSE;
            try {
                return editor.attach_data_object(*data) ? S_FALSE : E_FAIL;
            } catch (const std::exception&) {
                SetWindowTextW(editor.status,L"파일을 첨부하지 못했습니다.");
                return E_FAIL;
            }
        }
        HRESULT STDMETHODCALLTYPE ContextSensitiveHelp(BOOL) override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE GetClipboardData(CHARRANGE*,DWORD,IDataObject**) override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE GetDragDropEffect(BOOL,DWORD,DWORD* effect) override {
            if (!fileDrag) return E_NOTIMPL;
            *effect = editor.can_attach_files() ? DROPEFFECT_COPY : DROPEFFECT_NONE;
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE GetContextMenu(WORD,IOleObject*,CHARRANGE*,HMENU*) override { return E_NOTIMPL; }
    };
    struct AttachmentTile {
        std::wstring name, detail;
        HICON icon{};
        size_t part{};
    };
    fs::path cli, store, sourceStore;
    std::wstring id = L"0", mode = L"new";
    wire::Document document;
    HWND window{}, sendButton{}, attachButton{}, removeButton{}, extractButton{}, imageButton{};
    HWND bodyEdit{}, attachments{}, attachmentLabel{}, status{}, undoButton{}, redoButton{}, quoteEdit{};
    QuotePreview* originalView{};
    HIMAGELIST sendImages{};
    std::wstring replyExcerpt;
    HWND senderButton{};
    HWND searchButton{};
    HWND composeSettingsButton{};
    HWND focusedTextEdit{};
    ui::FindReplaceDialog findDialog;
    ComposeFormat initialBodyFormat;
    std::array<HWND,styleEffects.size()> styleButtons{};
    std::array<HWND,3> alignmentButtons{};
    HWND bulletsButton{}, numberingButton{};
    HWND tableButton{}, ruleButton{}, symbolButton{}, sizeCombo{}, fontSize{}, colorButton{}, highlightButton{};
    HWND colorMenuButton{}, highlightMenuButton{};
    HWND formatCopyButton{}, clearFormatButton{};
    HWND imageResizeButton{};
    struct FormatCopy { CHARFORMAT2W style; CHARRANGE source; };
    std::optional<FormatCopy> copiedFormat;
    COLORREF lastTextColor = CLR_INVALID, lastHighlightColor = RGB(255,255,0);
    HWND familyCombo{}, linkButton{};
    HWND spellingField{};
    HWND outdentButton{}, indentButton{}, spacingButton{};
    HWND cellBackgroundButton{}, cellPaddingButton{}, tableBorderButton{};
    RECT formattingBand{}, statusBand{}, subjectRule{};
    RECT replyBounds{};
    int contentHeight{}, placedHeight{};
    bool resizePending{};
    bool syncingSize{}, sizeEdited{}, tableToolsVisible{}, rulePresent{};
    enum class TableEdge { column, row };
    struct WidthTarget { LONG row; unsigned column; bool balance; };
    struct TableResize {
        TableEdge edge;
        LONG start, column, origin, base;
        int dpi;
        LONG applied{}, minDelta = -maximumCellWidth, maxDelta = maximumCellWidth;
        std::vector<WidthTarget> targets;
    };
    std::optional<TableResize> tableResize;
    ComPtr<ITextDocument> resizeDocument;
    int wheelRemainder{};
    HWND suggestions{};
    std::array<HWND,4> labels{}, fields{};
    int headingWidth{82};
    ui::Context core, paper;
    ui::ToolbarLayout formatting;
    bool loading{}, dirty{}, html{}, bodyChanged{}, plainEdited{}, htmlEdited{};
    static constexpr int sendWidth = 2*ui::metrics::toolbarRow;
    static constexpr int attachWidth = 94;
    static constexpr int fixedToolsWidth = attachWidth + ui::metrics::toolbarButton + ui::space::xs;
    size_t recipientField{};
    HWND suggestionEdit{};
    int pressedSuggestion{-1};
    RecipientToken suggestionToken{};
    std::wstring suggestionValue;
    DWORD suggestionCaret{};
    std::vector<fw3::contacts::Contact> matches;
    struct SuggestionRequest {
        HWND edit{};
        RecipientToken token{};
        size_t sequence{};
        DWORD caret{};
        std::wstring value;
        std::vector<fw3::contacts::Contact> excluded;
    };
    std::optional<SuggestionRequest> queuedSuggestions;
    std::pair<SuggestionRequest,std::vector<fw3::contacts::Contact>> receivedSuggestions;
    size_t suggestionSequence{};
    std::jthread suggestionWorker;
    std::vector<AttachmentTile> tiles;
    std::map<std::wstring,std::shared_ptr<std::remove_pointer_t<HICON>>,std::less<>> fileIcons;
    std::wstring completedId, failure;
    std::optional<QuotedHtml> quote;
    std::optional<wire::Document> savedDocument;
    std::vector<BodyImage> bodyImages, openedImages;
    std::vector<SizedImage> sizedImages;
    struct DragSurface {
        HDC dc{};
        HBITMAP bitmap{};
        HGDIOBJ previous{};
        DragSurface() = default;
        DragSurface(const DragSurface&) = delete;
        DragSurface& operator=(const DragSurface&) = delete;
        ~DragSurface() {
            if (previous && previous != HGDI_ERROR) SelectObject(dc,previous);
            if (bitmap) DeleteObject(bitmap);
            if (dc) DeleteDC(dc);
        }
        bool create(HDC source,const RECT& area) {
            dc = CreateCompatibleDC(source);
            bitmap = dc ? CreateCompatibleBitmap(source,area.right,area.bottom) : nullptr;
            previous = bitmap ? SelectObject(dc,bitmap) : nullptr;
            return previous && previous != HGDI_ERROR;
        }
    };
    struct ImageDrag { REOBJECT image; RECT bounds, outline; POINT start, pointer; int corner; };
    std::optional<ImageDrag> imageDrag;
    std::unique_ptr<DragSurface> imageBackground, imageFrame;
    bool capturingImageBackground{};
    std::optional<LONG> framedImage;
    std::optional<BodyImage> decodedImage;
    std::optional<RichClipboard> imageClipboard;
    CHARRANGE imageSelection{};
    bool insertingImage{};
    bool sending{}, sent{}, opening{}, preparingBody{}, sourceChanged{}, closingAfterSave{};
    bool autoSaving{}, editedWhileSaving{}, closeRequested{};
    bool manualDraftSave{}, draftSaveRequested{}, draftConflict{}, sendRequested{};
    DeliveryState deliveryState{DeliveryState::draft}, receivedDeliveryState{DeliveryState::draft};
    std::vector<std::optional<size_t>> savingAttachmentOrder;
    std::vector<std::wstring> savingAttachmentNames;
    std::vector<bool> removedWhileSaving;
    std::string preparedText;
    std::jthread worker;

    void mark_dirty(bool changedBody = false) {
        if (deliveryState != DeliveryState::draft) return;
        if (window && !dirty) {
            SetTimer(window,draftTimer,draftInterval,nullptr);
            if (status) {
                const auto notice = text(status);
                if (notice == L"초안에 저장했습니다." || notice == L"초안에 자동 저장했습니다.")
                    SetWindowTextW(status,L"저장되지 않은 변경 사항이 있습니다.");
            }
        }
        dirty = true;
        bodyChanged |= changedBody;
        editedWhileSaving |= autoSaving;
    }

    void hide_suggestions() {
        KillTimer(window,suggestionTimer);
        ++suggestionSequence;
        if (suggestionWorker.joinable()) suggestionWorker.request_stop();
        queuedSuggestions.reset();
        pressedSuggestion = -1;
        if (suggestions && GetCapture() == suggestions) ReleaseCapture();
        ShowWindow(suggestions,SW_HIDE);
        suggestionEdit = nullptr;
        suggestionValue.clear();
        matches.clear();
    }
    void start_suggestion_lookup() {
        if (suggestionWorker.joinable() || !queuedSuggestions) return;
        auto request = std::move(*queuedSuggestions);
        queuedSuggestions.reset();
        suggestionWorker = std::jthread([this,request=std::move(request)](std::stop_token stop) mutable {
            SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
            std::vector<fw3::contacts::Contact> result;
            try {
                const auto prefix = std::wstring_view(request.value).substr(request.token.first,
                    request.caret - request.token.first);
                result = fw3::contacts::suggest(prefix,8,request.excluded,stop);
            } catch (const std::exception&) {}
            receivedSuggestions = {std::move(request),std::move(result)};
            PostMessageW(window,suggestionsReady,0,0);
        });
    }
    void suggest_addresses() {
        hide_suggestions();
        const auto edit = fields[recipientField];
        if (worker.joinable() || GetFocus() != edit) return;
        DWORD first{}, last{};
        SendMessageW(edit,EM_GETSEL,reinterpret_cast<WPARAM>(&first),reinterpret_cast<LPARAM>(&last));
        const auto value = text(edit);
        if (first != last || last > value.size()) return;
        const auto token = current_token(value,last);
        if (last <= token.first) return;
        const auto prefix = std::wstring_view(value).substr(token.first,last - token.first);
        if (prefix.find_first_of(L"<>\"") != prefix.npos) return;
        SuggestionRequest request{edit,token,suggestionSequence,last,value};
        for (size_t i = 0; i < 3; ++i) {
            const auto list = i == recipientField ? value.substr(0,token.first)+value.substr(token.last) : text(fields[i]);
            auto existing = fw3::contacts::parse(list);
            request.excluded.insert(request.excluded.end(),std::make_move_iterator(existing.begin()),
                std::make_move_iterator(existing.end()));
        }
        queuedSuggestions = std::move(request);
        start_suggestion_lookup();
    }
    void finish_suggestion_lookup() {
        if (!suggestionWorker.joinable()) return;
        suggestionWorker.join();
        auto [request,results] = std::move(receivedSuggestions);
        const auto edit = request.edit;
        if (request.sequence == suggestionSequence) {
            DWORD first{},last{};
            if (GetFocus() == edit && !worker.joinable() && !results.empty() && text(edit) == request.value) {
                SendMessageW(edit,EM_GETSEL,reinterpret_cast<WPARAM>(&first),reinterpret_cast<LPARAM>(&last));
                if (first == last && last == request.caret)
                    show_suggestions(edit,request.token,request.caret,std::move(request.value),std::move(results));
            }
        }
        start_suggestion_lookup();
    }
    void show_suggestions(HWND edit,RecipientToken token,DWORD caretIndex,std::wstring value,
                          std::vector<fw3::contacts::Contact> results) {
        suggestionEdit = edit;
        suggestionToken = token;
        suggestionCaret = caretIndex;
        suggestionValue = std::move(value);
        matches = std::move(results);
        SendMessageW(suggestions,LB_RESETCONTENT,0,0);
        int width = paper.px(148);
        const auto dc = GetDC(edit);
        const auto oldFont = dc ? SelectObject(dc,paper.font()) : nullptr;
        for (const auto& contact : matches) {
            const auto entry = suggestion_label(contact);
            SendMessageW(suggestions,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(entry.c_str()));
            SIZE extent{};
            if (dc && GetTextExtentPoint32W(dc,entry.c_str(),static_cast<int>(entry.size()),&extent))
                width = std::max<int>(width,extent.cx + paper.px(20));
        }
        if (dc) {
            if (oldFont) SelectObject(dc,oldFont);
            ReleaseDC(edit,dc);
        }
        SendMessageW(suggestions,LB_SETCURSEL,0,0);
        RECT field{};
        GetWindowRect(edit,&field);
        MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&field),2);
        POINT caret{};
        if (GetCaretPos(&caret)) MapWindowPoints(edit,window,&caret,1);
        else caret = {field.left,field.bottom - paper.px(paper.body_text_size() + 4)};
        const int margin = paper.px(ui::space::sm);
        RECT client{};
        GetClientRect(window,&client);
        width = std::min<int>(width,std::max<int>(1,client.right - 2 * margin));
        const int left = std::clamp<int>(caret.x,margin,std::max<int>(margin,client.right - width - margin));
        const int top = std::max<int>(field.bottom,caret.y + paper.px(paper.body_text_size() + 7));
        const auto height = static_cast<int>(SendMessageW(suggestions,LB_GETITEMHEIGHT,0,0)) *
            static_cast<int>(matches.size()) + core.px(3);
        SetWindowPos(suggestions,HWND_TOP,left,top,width,height,SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    void draw_suggestion(const DRAWITEMSTRUCT& item) const {
        if (item.itemID >= matches.size()) return;
        const bool selected = (item.itemState & ODS_SELECTED) != 0;
        const auto& colors = paper.colors();
        auto area = item.rcItem;
        ui::fill(item.hDC,area,selected ? colors.accent : colors.surface);
        area.left += paper.px(ui::space::sm);
        area.right = ui::scroll_content_right(paper,item.hwndItem,area.right) - paper.px(ui::space::sm);
        const auto label = suggestion_label(matches[item.itemID]);
        paper.text(item.hDC,area,label.c_str(),ui::Type::body,selected ? colors.onAccent : colors.text,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    void accept_suggestion() {
        const auto index = SendMessageW(suggestions,LB_GETCURSEL,0,0);
        if (!suggestionEdit || index < 0 || static_cast<size_t>(index) >= matches.size()) return;
        const auto edit = suggestionEdit;
        DWORD first{},last{};
        SendMessageW(edit,EM_GETSEL,reinterpret_cast<WPARAM>(&first),reinterpret_cast<LPARAM>(&last));
        if (first != last || last != suggestionCaret || text(edit) != suggestionValue) {
            hide_suggestions();
            return;
        }
        auto token = suggestionToken;
        auto address = fw3::contacts::mailbox(matches[index]);
        hide_suggestions();
        SetFocus(edit);
        if (const auto ime = ImmGetContext(edit)) {
            if (ImmGetCompositionStringW(ime,GCS_COMPSTR,nullptr,0) > 0 &&
                ImmNotifyIME(ime,NI_COMPOSITIONSTR,CPS_COMPLETE,0)) {
                DWORD caret{};
                SendMessageW(edit,EM_GETSEL,0,reinterpret_cast<LPARAM>(&caret));
                const auto value = text(edit);
                token = current_token(value,caret);
            }
            ImmReleaseContext(edit,ime);
        }
        const auto length = text(edit).size();
        if (token.first > token.last || token.last > length) return;
        const auto remaining = length-(token.last-token.first);
        if (remaining+address.size() > recipientFieldLimit) {
            SetWindowTextW(status,L"받는 사람 입력란의 길이 제한을 초과했습니다.");
            return;
        }
        if (token.last == length && remaining+address.size()+2 <= recipientFieldLimit) address += L"; ";
        SendMessageW(edit,EM_SETSEL,token.first,token.last);
        SendMessageW(edit,EM_STOPGROUPTYPING,0,0);
        SendMessageW(edit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(address.c_str()));
        SendMessageW(edit,EM_STOPGROUPTYPING,0,0);
        hide_suggestions();
    }
    bool paste_recipients(HWND edit) {
        bool overLimit = false;
        const auto clipboard = clipboard_text(window,2*recipientFieldLimit,&overLimit);
        if (!overLimit && clipboard.find_first_of(L"\r\n") == clipboard.npos) return false;
        const auto list = fold_recipient_lines(clipboard);
        CHARRANGE selection{};
        SendMessageW(edit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
        const auto length = text(edit).size();
        const auto replaced = static_cast<size_t>(selection.cpMax-selection.cpMin);
        if (overLimit || replaced > length || list.size()+length-replaced > recipientFieldLimit) {
            SetWindowTextW(status,L"붙여넣을 주소가 입력란의 길이 제한을 초과했습니다.");
            return true;
        }
        if (list.empty()) return true;
        SendMessageW(edit,EM_STOPGROUPTYPING,0,0);
        SendMessageW(edit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(list.c_str()));
        hide_suggestions();
        return true;
    }
    static LRESULT CALLBACK recipients_proc(HWND edit,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data) {
        if ((message == WM_PASTE || (message == EM_PASTESPECIAL && (wp == CF_UNICODETEXT || wp == CF_TEXT))) &&
            !(GetWindowLongPtrW(edit,GWL_STYLE) & ES_READONLY)) {
            auto& editor = *reinterpret_cast<Editor*>(data);
            if (editor.paste_recipients(edit)) return 0;
        }
        if (message == WM_NCDESTROY) RemoveWindowSubclass(edit,recipients_proc,id);
        return DefSubclassProc(edit,message,wp,lp);
    }
    bool suggestion_key(const MSG& message) {
        if (!suggestionEdit || !IsWindowVisible(suggestions)) return false;
        if (message.message == WM_LBUTTONDOWN && message.hwnd != suggestions && !IsChild(suggestions,message.hwnd)) {
            hide_suggestions();
            return false;
        }
        if ((message.message == WM_LBUTTONDOWN || message.message == WM_LBUTTONUP) && message.hwnd == suggestions) {
            const auto hit = SendMessageW(suggestions,LB_ITEMFROMPOINT,0,message.lParam);
            const int row = !HIWORD(hit) && LOWORD(hit) < matches.size() ? LOWORD(hit) : -1;
            if (message.message == WM_LBUTTONDOWN) {
                pressedSuggestion = row;
                if (row >= 0) {
                    SendMessageW(suggestions,LB_SETCURSEL,row,0);
                    SetCapture(suggestions);
                }
            } else if (GetCapture() == suggestions) {
                ReleaseCapture();
                if (row >= 0 && row == pressedSuggestion) accept_suggestion();
                pressedSuggestion = -1;
            }
            return true;
        }
        if (message.message != WM_KEYDOWN || (message.hwnd != suggestionEdit && message.hwnd != suggestions)) return false;
        const auto selected = SendMessageW(suggestions,LB_GETCURSEL,0,0);
        switch (message.wParam) {
        case VK_DOWN: case VK_UP:
            SendMessageW(suggestions,LB_SETCURSEL,
                std::clamp<LRESULT>(selected + (message.wParam == VK_DOWN ? 1 : -1),0,
                    static_cast<LRESULT>(matches.size()) - 1),0);
            return true;
        case VK_RETURN: accept_suggestion(); return true;
        case VK_ESCAPE: hide_suggestions(); return true;
        case VK_TAB: case VK_LEFT: case VK_RIGHT: case VK_HOME: case VK_END: hide_suggestions(); break;
        }
        return false;
    }

    void sheet() {
        loading = true;
        html = false;
        quote = quoted_html(document);
        const std::string* values[]{&document.to,&document.cc,&document.bcc,&document.subject};
        for (size_t i = 0; i < fields.size(); ++i) fill_text(fields[i],*values[i]);
        update_sender_caption();

        show_body();
        bodyChanged = false;
        loading = false;
        rebuild_attachments();
    }
    void rebuild_attachments() {
        const auto selected = SendMessageW(attachments,LB_GETCURSEL,0,0);
        SendMessageW(attachments, LB_RESETCONTENT, 0, 0);
        tiles.clear();
        tiles.reserve(document.attachments.size());
        for (size_t index = 0; index < document.attachments.size(); ++index) {
            const auto& part = document.attachments[index];
            if (part.index == wire::newInlineImage || !part.contentId.empty()) continue;
            const bool local = new_attachment(part);
            const auto path = local ? fs::path(from_utf8(attachment_path(part))) : fs::path(from_utf8(part.value));
            auto name = path.filename().wstring();
            if (name.empty()) name = L"첨부 파일";
            auto extension = path.extension().wstring();
            std::ranges::transform(extension,extension.begin(),[](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
            auto [icon,inserted] = fileIcons.try_emplace(extension);
            if (inserted) {
                SHFILEINFOW info{};
                const auto sample = L"attachment" + extension;
                if (SHGetFileInfoW(sample.c_str(),FILE_ATTRIBUTE_NORMAL,&info,sizeof(info),
                    SHGFI_USEFILEATTRIBUTES | SHGFI_ICON | SHGFI_LARGEICON) && info.hIcon)
                    icon->second.reset(info.hIcon,DestroyIcon);
            }
            std::error_code error;
            const auto bytes = local ? fs::file_size(path,error) : part.bytes;
            auto detail = error ? L"파일을 찾을 수 없음" : !local && bytes == UINT32_MAX ?
                L"크기 정보 없음" : ui::attachment_size(static_cast<size_t>(bytes));
            const auto caption = name + L", " + detail;
            tiles.push_back({std::move(name),std::move(detail),icon->second.get(),index});
            SendMessageW(attachments, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(caption.c_str()));
        }
        if (!tiles.empty()) SendMessageW(attachments,LB_SETCURSEL,
            std::clamp<LRESULT>(selected,0,static_cast<LRESULT>(tiles.size()-1)),0);
        update();
        layout();
    }
    void draw_file(const DRAWITEMSTRUCT& item) const {
        if (item.itemID >= tiles.size()) {
            ui::fill(item.hDC,item.rcItem,paper.colors().surface);
            return;
        }
        const auto& tile = tiles[item.itemID];
        ui::draw_attachment(paper,item,tile.name,tile.detail,tile.icon,item.itemID + 1 < tiles.size());
    }
    void keep_body() {
        if (!bodyChanged) return;
        auto value = to_utf8(html ? text(bodyEdit) : visible_body_text(bodyEdit));
        if (html) {
            document.html = std::move(value);
            document.text.clear();
            sourceChanged = true;
            plainEdited = false;
            htmlEdited = true;
        } else {
            const auto formatted = write_rich_body(bodyEdit,bodyImages,sizedImages);
            if (quote) {
                const auto markup = formatted.empty() ? html_text(from_utf8(value),true) :
                    formatted.substr(richOpen.size(),formatted.size()-richOpen.size()-richClose.size());
                quote->prefix = to_utf8(markup);
                document.html = merge_quoted_html(*quote);
            } else {
                document.html = to_utf8(formatted);
            }
            std::wstring fallback = from_utf8(value);
            std::erase(fallback,L'\ufffc');
            std::erase(fallback,L'\uffff');
            if (quote) {
                if (!fallback.empty() && !quote->plain.empty()) fallback += L"\r\n\r\n";
                fallback += quote->plain;
            }
            document.text = to_utf8(fallback);
            plainEdited = htmlEdited = true;
        }
        for (const auto& image : bodyImages) {
            if (image.source.empty()) continue;
            const auto cid = to_utf8(image.id);
            if (document.html.find("cid:" + cid + "\"") == std::string::npos ||
                std::ranges::find(document.attachments,cid,&wire::Attachment::contentId) != document.attachments.end())
                continue;
            document.attachments.push_back({wire::newInlineImage,cid + "\n" + to_utf8(image.source.native()),
                UINT32_MAX,cid});
        }
        bodyChanged = false;
    }
    struct ImageCell {
        LONG row;
        unsigned column;
        LONG width;
        int dpi, padding, height;
        COLORREF background;
    };
    std::optional<ImageCell> image_cell(ITextRange& range,LONG position) const {
        const auto cell = expanded_range(range,position,tomCell);
        const auto span = expanded_range(range,position,tomRow);
        if (!cell || !span) return {};
        TableRow properties;
        if (!properties.read(bodyEdit,span->cpMin)) return {};
        const auto cells = table_cells(range,*span,properties.row.cCell);
        const auto active = std::ranges::find(cells,cell->cpMin,&CHARRANGE::cpMin);
        if (active == cells.end()) return {};
        const auto column = static_cast<unsigned>(active-cells.begin());
        const auto top = rich_point(range,span->cpMin,TA_LEFT | TA_TOP);
        const auto bottom = rich_point(range,span->cpMax,TA_LEFT | TA_TOP);
        const auto trailing = rich_point(range,span->cpMax-2,TA_LEFT | TA_TOP);
        LONG width{};
        for (unsigned i=0; i<properties.row.cCell; ++i) width += properties.cells[i].dxWidth;
        const int dpi = top && trailing && width > properties.row.dxCellMargin ?
            MulDiv(trailing->x-top->x,1440,width-properties.row.dxCellMargin) : 0;
        const auto& activeCell = properties.cells[column];
        return ImageCell{span->cpMin,column,activeCell.dxWidth,
            dpi > 0 ? dpi : static_cast<int>(paper.dpi()),std::max<int>(0,properties.row.dxCellMargin),
            top && bottom ? static_cast<int>(bottom->y-top->y) : 0,
            activeCell.crBackPat <= 0xffffff ? activeCell.crBackPat : ui::documentPaper};
    }
    DWORD image_object_tag(size_t index,unsigned width,unsigned height,const ImageDescription& description = {}) {
        if (!height && !description && width <= image_width(UINT_MAX)) return image_tag(index,width);
        if (sizedImages.size() == imageIndexMask) return 0;
        sizedImages.push_back({index+1,width,height,description});
        return sizedImageFlag | static_cast<DWORD>(sizedImages.size());
    }
    static SIZE natural_size(const fw3::mailimage::Bitmap& bitmap) {
        const auto longest = std::max(bitmap.sourceWidth,bitmap.sourceHeight);
        const auto fit = [longest](unsigned side) {
            return static_cast<LONG>(std::max<std::uint64_t>(1,
                std::uint64_t(side)*maxLayoutSide/std::max(longest,maxLayoutSide)));
        };
        return {fit(bitmap.sourceWidth),fit(bitmap.sourceHeight)};
    }
    bool put_image(size_t index,unsigned displayWidth = 0,unsigned displayHeight = 0,bool fitHeight = true,
                   bool preserveDimensions = false,const ImageDescription& description = {}) {
        if (index >= bodyImages.size() || index >= imageIndexMask || displayWidth > maxLayoutSide ||
            displayHeight > maxLayoutSide || (displayHeight && !displayWidth)) return false;
        const auto& bitmap = bodyImages[index].bitmap;
        const unsigned originalWidth = displayWidth, originalHeight = displayHeight;
        if (!bitmap.width || !bitmap.height) return false;
        // Layout uses source pixels, independently of viewport and preview raster size.
        const auto natural = natural_size(bitmap);
        int width = paper.px(displayWidth ? displayWidth : natural.cx);
        int height = paper.px(displayHeight ? displayHeight : natural.cy);
        if (displayWidth && !displayHeight)
            height = std::clamp(MulDiv(width,natural.cy,natural.cx),1,paper.px(maxLayoutSide));
        CHARRANGE selection{};
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
        const auto doc = rich_document(bodyEdit);
        ComPtr<ITextRange> range;
        if (doc && SUCCEEDED(doc->Range(0,0,&range))) {
            if (const auto cell = image_cell(*range.Get(),selection.cpMin)) {
                const int previous = width;
                const auto innerWidth = static_cast<int>(
                    static_cast<long long>(cell->width-2*cell->padding)*cell->dpi/1440);
                width = std::clamp(innerWidth,1,std::max(1,previous));
                height = std::max(1,MulDiv(height,width,previous));
                if (fitHeight && cell->height > 0) {
                    const int limit = std::max(1,cell->height-paper.px(ui::space::xs));
                    if (height > limit) {
                        width = std::max(1,MulDiv(width,limit,height));
                        height = limit;
                    }
                }
            }
        }
        if (!preserveDimensions) {
            displayWidth = std::max(1,paper.dip(width));
            displayHeight = std::max(1,paper.dip(height));
        }
        const auto tag = image_object_tag(index,preserveDimensions ? originalWidth : displayWidth,
            preserveDimensions ? originalHeight : displayHeight,description);
        return tag && fw3::mailimage::insert(bodyEdit,bitmap.dib,bitmap.width,bitmap.height,width,paper.dpi(),
            tag,height,true);
    }
    bool put_unavailable_image(size_t index,unsigned displayWidth,unsigned displayHeight,const ImageDescription& description = {}) {
        if (index >= imageIndexMask) return false;
        constexpr int side = 12;
        const auto header = fw3::mailimage::dib_header(side,side);
        std::string dib(sizeof(header)+header.biSizeImage,'\0');
        std::memcpy(dib.data(),&header,sizeof(header));
        const auto stride = header.biSizeImage/side;
        for (int y=0; y<side; ++y) for (int x=0; x<side; ++x) {
            const auto pixel = sizeof(header)+y*stride+3*x;
            const auto shade = x==0 || y==0 || x==side-1 || y==side-1 || x==y || x==side-y-1 ? '\x80' : '\xf4';
            std::fill_n(dib.begin()+pixel,3,shade);
        }
        const auto tag = image_object_tag(index,displayWidth,displayHeight,description);
        return tag && fw3::mailimage::insert(bodyEdit,dib,side,side,paper.px(24),paper.dpi(),tag);
    }
    ComPtr<IRichEditOle> body_ole() const {
        ComPtr<IRichEditOle> ole;
        SendMessageW(bodyEdit,EM_GETOLEINTERFACE,0,reinterpret_cast<LPARAM>(ole.GetAddressOf()));
        return ole;
    }
    std::optional<REOBJECT> selected_image(bool includeUnavailable = false) const {
        CHARRANGE selection{};
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
        if (selection.cpMax-selection.cpMin != 1) return std::nullopt;
        const auto ole = body_ole();
        REOBJECT image{sizeof(image)};
        if (!ole || FAILED(ole->GetObject(REO_IOB_SELECTION,&image,REO_GETOBJ_NO_INTERFACES))) return std::nullopt;
        const auto index = image_size(image.dwUser,sizedImages).index;
        if (!index || index > bodyImages.size() || (!includeUnavailable && bodyImages[index-1].bitmap.dib.empty()))
            return std::nullopt;
        return image;
    }
    bool resize_image_column(ITextRange& range,LONG character,unsigned width) {
        auto cell = image_cell(range,character);
        if (!cell) return false;
        const LONG target = static_cast<LONG>(
            (static_cast<long long>(paper.px(width))*1440+cell->dpi-1)/cell->dpi)+2*cell->padding;
        const auto change = [&](LONG column,LONG delta,bool balance) {
            TableResize resize{TableEdge::column,cell->row,column,0,cell->width,cell->dpi};
            constrain_table_width(range,resize,balance,character);
            return apply_table_width(resize,std::clamp(delta,resize.minDelta,resize.maxDelta));
        };
        bool changed = change(static_cast<LONG>(cell->column),target-cell->width,false);
        if (target <= cell->width) return changed;
        cell = image_cell(range,character);
        if (!cell || target <= cell->width) return changed;
        // Keep the table inside the editor by taking spare width from an adjacent column.
        changed |= change(static_cast<LONG>(cell->column),target-cell->width,true);
        cell = image_cell(range,character);
        if (cell && cell->column > 0 && target > cell->width)
            changed |= change(static_cast<LONG>(cell->column)-1,cell->width-target,true);
        return changed;
    }
    bool resize_body_image(const REOBJECT& image,unsigned width,unsigned height = 0) {
        const auto info = image_size(image.dwUser,sizedImages);
        const auto index = info.index;
        if (!index || index > bodyImages.size() || !width) return false;
        SetFocus(bodyEdit);
        SendMessageW(bodyEdit,EM_SETSEL,image.cp,image.cp+1);
        SendMessageW(bodyEdit,EM_STOPGROUPTYPING,0,0);
        const auto doc = rich_document(bodyEdit);
        ComPtr<ITextRange> range;
        const bool grouped = doc && SUCCEEDED(doc->BeginEditCollection());
        const bool changedTable = grouped && SUCCEEDED(doc->Range(0,0,&range)) &&
            resize_image_column(*range.Get(),image.cp,width);
        SendMessageW(bodyEdit,EM_SETSEL,image.cp,image.cp+1);
        const bool inserted = put_image(index-1,width,height,false,false,info.description);
        if (grouped) doc->EndEditCollection();
        if (!inserted) {
            if (changedTable) SendMessageW(bodyEdit,EM_UNDO,0,0);
            return false;
        }
        frame_image(image.cp);
        mark_dirty(true);
        update_edit_buttons();
        return true;
    }
    void resize_selected_image() {
        const auto image = selected_image();
        if (!image) return;
        const auto size = image_size(image->dwUser,sizedImages);
        const auto maximum = maxLayoutSide;
        const unsigned shown = size.width ? size.width :
            static_cast<unsigned>(std::max(1,MulDiv(image->sizel.cx,96,2540)));
        const auto width = ui::choose_number(window,core.theme(),std::clamp(shown,1u,maximum),maximum,
            L"본문 이미지 크기",L"너비 (px)",L"적용");
        const auto height = width && size.height ? std::clamp(MulDiv(static_cast<int>(*width),size.height,size.width),1,
            static_cast<int>(maxLayoutSide)) : 0;
        if (width && *width != size.width && !resize_body_image(*image,static_cast<unsigned>(*width),height))
            throw Error(L"본문 이미지 크기를 조정하지 못했습니다.");
    }
    bool set_image_description(const REOBJECT& image,std::wstring description) {
        const auto info = image_size(image.dwUser,sizedImages);
        if (!info.index || info.index > bodyImages.size()) return false;
        const auto& item = bodyImages[info.index-1];
        if (description == (info.description ? *info.description : item.name)) return true;
        const auto label = std::make_shared<const std::wstring>(std::move(description));
        const auto doc = rich_document(bodyEdit);
        if (!doc) return false;
        SetFocus(bodyEdit);
        SendMessageW(bodyEdit,EM_SETSEL,image.cp,image.cp+1);
        SendMessageW(bodyEdit,EM_STOPGROUPTYPING,0,0);
        if (FAILED(doc->BeginEditCollection())) return false;
        const auto& bitmap = item.bitmap;
        bool inserted{};
        if (bitmap.dib.empty()) inserted = put_unavailable_image(info.index-1,info.width,info.height,label);
        else if (const auto tag = image_object_tag(info.index-1,info.width,info.height,label)) {
            const auto width = std::max(1,MulDiv(image.sizel.cx,paper.dpi(),2540));
            const auto height = std::max(1,MulDiv(image.sizel.cy,paper.dpi(),2540));
            inserted = fw3::mailimage::insert(bodyEdit,bitmap.dib,bitmap.width,bitmap.height,
                width,paper.dpi(),tag,height,true);
        }
        doc->EndEditCollection();
        if (inserted) {
            frame_image(image.cp);
            mark_dirty(true);
            update_edit_buttons();
        }
        return inserted;
    }
    void edit_image_description() {
        const auto image = selected_image(true);
        if (!image) return;
        const auto info = image_size(image->dwUser,sizedImages);
        const auto& current = info.description ? *info.description : bodyImages[info.index-1].name;
        const auto selected = choose_link(window,core.theme(),{current,{}},true);
        if (selected && !set_image_description(*image,selected->label)) throw Error(L"그림 대체 텍스트를 저장하지 못했습니다.");
    }
    void restore_selected_image() {
        const auto image = selected_image();
        if (!image) return;
        const auto original = natural_size(bodyImages[image_size(image->dwUser,sizedImages).index-1].bitmap);
        if (!resize_body_image(*image,original.cx,original.cy))
            throw Error(L"본문 이미지 크기를 복원하지 못했습니다.");
    }
    RECT image_bounds(const REOBJECT& image) const {
        const auto doc = rich_document(bodyEdit);
        ComPtr<ITextRange> range;
        if (!doc || FAILED(doc->Range(image.cp,image.cp,&range))) return {};
        const auto baseline = rich_point(*range.Get(),image.cp,TA_BASELINE | TA_LEFT);
        if (!baseline) return {};
        const auto width = MulDiv(image.sizel.cx,paper.dpi(),2540);
        const auto height = MulDiv(image.sizel.cy,paper.dpi(),2540);
        return {baseline->x,baseline->y-height,baseline->x+width,baseline->y};
    }
    std::optional<REOBJECT> image_at(POINT point) const {
        const auto ole = body_ole();
        if (!ole) return {};
        const auto character = static_cast<LONG>(SendMessageW(bodyEdit,EM_CHARFROMPOS,0,reinterpret_cast<LPARAM>(&point)));
        const auto count = ole->GetObjectCount();
        long first = 0, last = count;
        while (first < last) {
            const auto middle = first+(last-first)/2;
            REOBJECT image{sizeof(image)};
            if (FAILED(ole->GetObject(middle,&image,REO_GETOBJ_NO_INTERFACES))) return {};
            if (image.cp < character) first = middle+1;
            else last = middle;
        }
        for (long index = std::max(0L,first-1); index < count && index <= first; ++index) {
            REOBJECT image{sizeof(image)};
            if (FAILED(ole->GetObject(index,&image,REO_GETOBJ_NO_INTERFACES))) continue;
            const auto part = image_size(image.dwUser,sizedImages).index;
            if (!part || part > bodyImages.size()) continue;
            const auto bounds = image_bounds(image);
            if (PtInRect(&bounds,point)) return image;
        }
        return {};
    }
    void frame_image(std::optional<LONG> position) {
        framedImage = position;
        SendMessageW(bodyEdit,EM_HIDESELECTION,position.has_value(),0);
        if (position) SendMessageW(bodyEdit,EM_SETSEL,*position,*position+1);
        InvalidateRect(bodyEdit,nullptr,FALSE);
    }
    void sync_image_frame() {
        if (!framedImage) return;
        CHARRANGE range{};
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&range));
        if (range.cpMin != *framedImage || range.cpMax != *framedImage+1) frame_image({});
    }
    static POINT image_corner(RECT bounds,int corner) {
        return {corner & 1 ? bounds.right : bounds.left,corner & 2 ? bounds.bottom : bounds.top};
    }
    int image_handle(RECT bounds,POINT point) const {
        if (IsRectEmpty(&bounds)) return -1;
        const int radius = paper.px(5);
        for (int corner = 0; corner < 4; ++corner) {
            const auto center = image_corner(bounds,corner);
            if (std::abs(point.x-center.x) <= radius && std::abs(point.y-center.y) <= radius) return corner;
        }
        return -1;
    }
    void paint_image_handles(HDC dc,RECT bounds) const {
        if (IsRectEmpty(&bounds)) return;
        InflateRect(&bounds,paper.px(2),paper.px(2));
        const auto pen = CreatePen(PS_DOT,1,paper.colors().muted);
        if (!pen) return;
        const auto previousPen = SelectObject(dc,pen);
        const auto previousBrush = SelectObject(dc,GetStockObject(NULL_BRUSH));
        Rectangle(dc,bounds.left,bounds.top,bounds.right+1,bounds.bottom+1);
        SelectObject(dc,previousBrush);
        SelectObject(dc,previousPen);
        DeleteObject(pen);
        const int radius = paper.px(2);
        for (int corner = 0; corner < 4; ++corner) {
            const auto point = image_corner(bounds,corner);
            ui::fill(dc,{point.x-radius,point.y-radius,point.x+radius+1,point.y+radius+1},paper.colors().text);
        }
    }
    void draw_image_frame(HDC dc) const {
        if (!capturingImageBackground && framedImage)
            if (const auto image = selected_image()) paint_image_handles(dc,image_bounds(*image));
    }
    bool begin_image_drag(const REOBJECT& image,RECT bounds,POINT point,int corner) {
        RECT area{};
        if (!GetClientRect(bodyEdit,&area) || IsRectEmpty(&area)) return false;
        auto background = std::make_unique<DragSurface>();
        auto frame = std::make_unique<DragSurface>();
        const auto dc = GetDC(bodyEdit);
        if (!dc) return false;
        const bool allocated = background->create(dc,area) && frame->create(dc,area);
        ReleaseDC(bodyEdit,dc);
        if (!allocated) return false;
        SetFocus(bodyEdit);
        ui::fill(background->dc,area,ui::documentPaper);
        capturingImageBackground = true;
        SendMessageW(bodyEdit,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(background->dc),PRF_CLIENT | PRF_ERASEBKGND);
        capturingImageBackground = false;
        COLORREF fill = ui::documentPaper;
        const auto doc = rich_document(bodyEdit);
        ComPtr<ITextRange> range;
        if (doc && SUCCEEDED(doc->Range(image.cp,image.cp,&range)))
            if (const auto cell = image_cell(*range.Get(),image.cp)) fill = cell->background;
        ui::fill(background->dc,bounds,fill);
        imageBackground = std::move(background);
        imageFrame = std::move(frame);
        imageDrag = ImageDrag{image,bounds,bounds,point,point,corner};
        SetCapture(bodyEdit);
        return true;
    }
    void end_image_drag() {
        imageDrag.reset();
        imageFrame.reset();
        imageBackground.reset();
        if (GetCapture() == bodyEdit) ReleaseCapture();
        InvalidateRect(bodyEdit,nullptr,FALSE);
    }
    void paint_image_drag(HDC target,RECT area) const {
        if (!target || IsRectEmpty(&area)) return;
        const auto& drag = *imageDrag;
        const auto index = image_size(drag.image.dwUser,sizedImages).index;
        const auto& bitmap = bodyImages[index-1].bitmap;
        BITMAPINFO info{};
        std::memcpy(&info.bmiHeader,bitmap.dib.data(),sizeof(info.bmiHeader));
        const auto dc = imageFrame->dc;
        const auto saved = SaveDC(dc);
        if (!saved) return;
        IntersectClipRect(dc,area.left,area.top,area.right,area.bottom);
        const auto width = area.right-area.left;
        const auto height = area.bottom-area.top;
        BitBlt(dc,area.left,area.top,width,height,imageBackground->dc,area.left,area.top,SRCCOPY);
        SetStretchBltMode(dc,HALFTONE);
        SetBrushOrgEx(dc,0,0,nullptr);
        const auto& box = drag.outline;
        StretchDIBits(dc,box.left,box.top,box.right-box.left,box.bottom-box.top,
            0,0,bitmap.width,bitmap.height,bitmap.dib.data()+sizeof(info.bmiHeader),&info,DIB_RGB_COLORS,SRCCOPY);
        paint_image_handles(dc,box);
        RestoreDC(dc,saved);
        BitBlt(target,area.left,area.top,width,height,dc,area.left,area.top,SRCCOPY);
    }
    void move_image_handle(POINT point,bool proportional) {
        auto& drag = *imageDrag;
        drag.pointer = point;
        const auto width = drag.bounds.right-drag.bounds.left;
        const auto height = drag.bounds.bottom-drag.bounds.top;
        const long limit = paper.px(maxLayoutSide);
        const int x = drag.corner & 1 ? 1 : -1;
        const int y = drag.corner & 2 ? 1 : -1;
        auto newWidth = std::clamp(width+x*(point.x-drag.start.x),1L,limit);
        auto newHeight = std::clamp(height+y*(point.y-drag.start.y),1L,limit);
        if (proportional) {
            const auto hScale = static_cast<double>(newWidth)/width;
            const auto vScale = static_cast<double>(newHeight)/height;
            const auto scale = std::min({
                std::abs(hScale-1) >= std::abs(vScale-1) ? hScale : vScale,
                static_cast<double>(limit)/width,static_cast<double>(limit)/height});
            newWidth = std::max(1L,std::lround(width*scale));
            newHeight = std::max(1L,std::lround(height*scale));
        }
        const auto fixed = image_corner(drag.bounds,drag.corner ^ 3);
        const RECT outline{x > 0 ? fixed.x : fixed.x-newWidth,y > 0 ? fixed.y : fixed.y-newHeight,
                           x > 0 ? fixed.x+newWidth : fixed.x,y > 0 ? fixed.y+newHeight : fixed.y};
        if (EqualRect(&outline,&drag.outline)) return;
        RECT invalid{};
        UnionRect(&invalid,&outline,&drag.outline);
        InflateRect(&invalid,paper.px(5),paper.px(5));
        drag.outline = outline;
        RedrawWindow(bodyEdit,&invalid,nullptr,RDW_INVALIDATE | RDW_NOERASE | RDW_UPDATENOW);
    }
    bool put_rule() {
        const auto header = fw3::mailimage::dib_header(1,1);
        std::string dib(sizeof(header)+header.biSizeImage,static_cast<char>(0xff));
        std::memcpy(dib.data(),&header,sizeof(header));
        const bool inserted = fw3::mailimage::insert(bodyEdit,dib,1,1,paper.px(1),paper.dpi(),ruleTag);
        rulePresent = rulePresent || inserted;
        if (inserted) InvalidateRect(bodyEdit,nullptr,FALSE);
        return inserted;
    }
    std::optional<CellEdges> rule_edges(ITextRange& range,LONG position,RECT bodyRect) const {
        const auto cell = expanded_range(range,position,tomCell);
        if (!cell) return CellEdges{bodyRect.left,bodyRect.right};
        const auto row = expanded_range(range,position,tomRow);
        TableRow properties;
        if (!row || !properties.read(bodyEdit,row->cpMin)) return {};
        const auto cells = table_cells(range,*row,properties.row.cCell);
        const auto active = std::ranges::find(cells,cell->cpMin,&CHARRANGE::cpMin);
        if (active == cells.end()) return {};
        const auto [start,end] = cell_edges(properties,static_cast<unsigned>(active-cells.begin()));
        const auto rowStart = rich_point(range,row->cpMin,TA_LEFT | TA_TOP);
        const auto rowEnd = rich_point(range,row->cpMax-2,TA_LEFT | TA_TOP);
        const auto totalWidth = cell_edges(properties,properties.row.cCell-1).second-properties.row.dxIndent;
        const auto padding = std::max(0L,static_cast<LONG>(properties.row.dxCellMargin));
        if (!rowStart || !rowEnd || totalWidth <= padding || rowEnd->x <= rowStart->x) return {};
        const auto dpi = MulDiv(rowEnd->x-rowStart->x,1440,totalWidth-padding);
        const auto leading = rowEnd->x-MulDiv(totalWidth,dpi,1440);
        const auto gutter = std::max<LONG>(paper.px(1),MulDiv(padding,dpi,1440));
        const auto left = leading+MulDiv(start-properties.row.dxIndent,dpi,1440)+gutter;
        const auto right = leading+MulDiv(end-properties.row.dxIndent,dpi,1440)-gutter;
        if (dpi <= 0 || left >= right) return {};
        return CellEdges{left,right};
    }
    void draw_rules(HDC dc,RECT paint) const {
        if (!rulePresent || html || IsRectEmpty(&paint)) return;
        ComPtr<IRichEditOle> ole;
        SendMessageW(bodyEdit,EM_GETOLEINTERFACE,0,reinterpret_cast<LPARAM>(ole.GetAddressOf()));
        ComPtr<ITextDocument> rich;
        ComPtr<ITextRange> range;
        if (!ole || FAILED(ole.As(&rich)) || FAILED(rich->Range(0,0,&range))) return;
        RECT bodyRect{};
        SendMessageW(bodyEdit,EM_GETRECT,0,reinterpret_cast<LPARAM>(&bodyRect));
        if (!IntersectRect(&paint,&paint,&bodyRect)) return;
        const auto count = ole->GetObjectCount();
        for (long i = 0; i < count; ++i) {
            REOBJECT object{sizeof(object)};
            if (FAILED(ole->GetObject(i,&object,REO_GETOBJ_NO_INTERFACES)) || object.dwUser != ruleTag) continue;
            const auto at = rich_point(*range.Get(),object.cp,TA_LEFT|TA_BASELINE);
            if (!at || at->y < paint.top || at->y >= paint.bottom) continue;
            const auto edges = rule_edges(*range.Get(),object.cp,bodyRect);
            if (!edges) continue;
            const auto left = std::max(paint.left,edges->first);
            const auto right = std::min(paint.right,edges->second);
            if (left < right)
                ui::fill(dc,{left,at->y,right,std::min(paint.bottom,at->y+paper.px(1))},paper.colors().muted);
        }
    }
    void restore_rich(std::span<const TextRun> rich) {
        SendMessageW(bodyEdit,EM_SETREADONLY,FALSE,0);
        auto marker = richMarker;
        while (marker < 0xf8ff && std::ranges::any_of(rich,[&](const auto& run) {
            return run.content.find(marker) != run.content.npos;
        })) ++marker;
        RECT area{};
        SendMessageW(bodyEdit,EM_GETRECT,0,reinterpret_cast<LPARAM>(&area));
        CHARFORMAT2W base{sizeof(base)};
        SendMessageW(bodyEdit,EM_GETCHARFORMAT,SCF_DEFAULT,reinterpret_cast<LPARAM>(&base));
        const auto body = rich_rtf(rich,base.yHeight > 0 ? MulDiv(base.yHeight,1,10) : MulDiv(paper.body_text_size(),3,2),
            MulDiv(std::max(1L,area.right-area.left),1440,paper.dpi()),marker,base.szFaceName);
        std::string_view remaining(body);
        EDITSTREAM stream{reinterpret_cast<DWORD_PTR>(&remaining),0,stream_rich_text};
        SendMessageW(bodyEdit,EM_STREAMIN,SF_RTF,reinterpret_cast<LPARAM>(&stream));
        const wchar_t search[]{marker,0};
        FINDTEXTEXW found{{0,-1},search,{}};
        ComPtr<ITextRange> geometry;
        for (const auto& run : rich) {
            const bool merge = run.kind == TextRun::startCell && run.verticalMerge;
            if (!merge && run.imageId.empty() && run.kind != TextRun::rule && run.kind != TextRun::listItem) continue;
            if (SendMessageW(bodyEdit,EM_FINDTEXTEXW,FR_DOWN,reinterpret_cast<LPARAM>(&found)) < 0) break;
            SendMessageW(bodyEdit,EM_EXSETSEL,0,reinterpret_cast<LPARAM>(&found.chrgText));
            found.chrg.cpMin = found.chrgText.cpMin + 1;
            if (merge) {
                const auto position = found.chrgText.cpMin;
                if (!geometry) {
                    const auto doc = rich_document(bodyEdit);
                    if (doc) doc->Range(0,0,&geometry);
                }
                // RichEdit can ignore vertical merge flags in the streamed RTF.
                SendMessageW(bodyEdit,EM_REPLACESEL,FALSE,reinterpret_cast<LPARAM>(L""));
                if (geometry) {
                    const auto row = expanded_range(*geometry.Get(),position,tomRow);
                    const auto cell = expanded_range(*geometry.Get(),position,tomCell);
                    TableRow properties;
                    if (row && cell && properties.read(bodyEdit,row->cpMin)) {
                        const auto cells = table_cells(*geometry.Get(),*row,properties.row.cCell);
                        const auto active = std::ranges::find(cells,cell->cpMin,&CHARRANGE::cpMin);
                        if (active != cells.end())
                            (void)set_vertical_merge(*geometry.Get(),row->cpMin,static_cast<unsigned>(active-cells.begin()),
                                run.verticalMerge);
                    }
                }
                found.chrg.cpMin = position;
                continue;
            }
            if (run.kind == TextRun::listItem) {
                SendMessageW(bodyEdit,EM_REPLACESEL,FALSE,reinterpret_cast<LPARAM>(L""));
                set_list_style(bodyEdit,static_cast<WORD>(run.value),run.indent);
                found.chrg.cpMin = found.chrgText.cpMin;
                continue;
            }
            if (run.kind == TextRun::rule) {
                if (!put_rule()) SendMessageW(bodyEdit,EM_REPLACESEL,FALSE,reinterpret_cast<LPARAM>(L"─"));
                continue;
            }
            auto image = std::ranges::find(bodyImages,run.imageId,&BodyImage::id);
            if (image == bodyImages.end()) {
                bodyImages.push_back({run.imageId,L"본문 이미지",{}});
                image = std::prev(bodyImages.end());
            }
            const auto index = static_cast<size_t>(image-bodyImages.begin());
            if (!put_image(index,run.imageWidth,run.imageHeight,false,true,run.imageDescription) &&
                !put_unavailable_image(index,run.imageWidth,run.imageHeight,run.imageDescription)) {
                image->bitmap = {};
                const auto label = image_placeholder(run.imageId,run.imageWidth,run.imageHeight);
                SendMessageW(bodyEdit,EM_REPLACESEL,FALSE,reinterpret_cast<LPARAM>(label.c_str()));
                found.chrg.cpMin = found.chrgText.cpMin + static_cast<LONG>(label.size());
            }
        }
        SendMessageW(bodyEdit,EM_SETSEL,0,0);
    }
    void show_body() {
        cancel_format_copy();
        frame_image({});
        rulePresent = false;
        if (html) {
            fill_text(bodyEdit,document.html);
        } else if (auto rich = read_rich_body(quote ? std::wstring(richOpen) + from_utf8(quote->prefix) +
            std::wstring(richClose) : from_utf8(document.html))) {
            restore_rich(*rich);
        } else {
            fill_text(bodyEdit,document.text);
        }
        SendMessageW(bodyEdit,EM_EMPTYUNDOBUFFER,0,0);
        SendMessageW(bodyEdit,EM_SETEVENTMASK,0,ENM_CHANGE | ENM_SELCHANGE |
            (quote && !html ? ENM_REQUESTRESIZE : 0));
        if (quote && !html) {
            SendMessageW(bodyEdit,EM_REQUESTRESIZE,0,0);
            SetWindowTextW(quoteEdit,quote->plain.c_str());
            if (originalView) originalView->load(window,quoteEdit,sourceStore.empty() ? store : sourceStore,id,quote->original);
        }
        update_edit_buttons();
    }
    void change_format() {
        keep_body();
        const bool source = !html;
        if (!source && sourceChanged && !read_rich_body(from_utf8(document.html))) {
            preparingBody = true;
            failure.clear();
            worker = std::jthread([this] {
                try {
                    preparedText = command(cli,store,{L"document-html-text"},wire::limit,document.html);
                } catch (const Error& e) { failure = e.message; }
                catch (const std::exception& e) { failure = from_utf8(e.what()); }
                PostMessageW(window,finished,0,0);
            });
            SetWindowTextW(status,L"본문을 표시하는 중…");
            update();
            return;
        }
        display_format(source);
    }
    void display_format(bool source) {
        html = source;
        if (!html) quote = quoted_html(document);
        loading = true;
        show_body();
        loading = false;
        layout();
    }
    void update() {
        const auto index = static_cast<int>(SendMessageW(attachments,LB_GETCURSEL,0,0));
        const bool selected = index >= 0 && static_cast<size_t>(index) < tiles.size();
        const bool review = deliveryState != DeliveryState::draft;
        const bool editable = !worker.joinable() && !review;
        update_edit_buttons();
        ui::set_tool_button_enabled(sendButton,(editable || autoSaving || review) && !sendRequested);
        ui::set_tool_button_enabled(senderButton,editable);
        for (size_t i=0; i<3; ++i) EnableWindow(labels[i],editable || autoSaving);
        ui::set_tool_button_enabled(attachButton,can_attach_files());
        ui::set_tool_button_enabled(imageButton,editable);
        ui::set_tool_button_enabled(composeSettingsButton,editable);
        ui::set_tool_button_enabled(removeButton,can_attach_files() && selected);
        ui::set_tool_button_enabled(extractButton,can_use_attachment(index));
        for (auto field : fields) SendMessageW(field, EM_SETREADONLY, !editable && !autoSaving, 0);
        SendMessageW(bodyEdit, EM_SETREADONLY, !editable && !autoSaving, 0);

    }
    void update_history_buttons() {
        const auto target = focusedTextEdit ? focusedTextEdit : bodyEdit;
        const bool editable = deliveryState == DeliveryState::draft && (!worker.joinable() || autoSaving);
        ui::set_tool_button_enabled(undoButton,editable && SendMessageW(target,EM_CANUNDO,0,0));
        ui::set_tool_button_enabled(redoButton,editable && SendMessageW(target,EM_CANREDO,0,0));
    }
    void edit_history(HWND edit,bool redo) {
        if (worker.joinable() && !autoSaving) return;
        SetFocus(edit);
        SendMessageW(edit,redo ? EM_REDO : EM_UNDO,0,0);
        hide_suggestions();
        update_history_buttons();
    }
    void update_edit_buttons() {
        const bool editable = !worker.joinable() && deliveryState == DeliveryState::draft;
        if (!editable || html) cancel_format_copy();
        update_history_buttons();
        CHARFORMAT2W selection{sizeof(selection)};
        SendMessageW(bodyEdit,EM_GETCHARFORMAT,SCF_SELECTION,reinterpret_cast<LPARAM>(&selection));
        for (size_t i = 0; i < styleButtons.size(); ++i) {
            ui::set_tool_button_enabled(styleButtons[i],editable && !html);
            ui::set_tool_button_active(styleButtons[i],(selection.dwMask & selection.dwEffects & styleEffects[i]) != 0);
        }
        PARAFORMAT2 paragraph{sizeof(paragraph)};
        SendMessageW(bodyEdit,EM_GETPARAFORMAT,0,reinterpret_cast<LPARAM>(&paragraph));
        const bool showTable = editable && !html && (paragraph.dwMask & PFM_TABLE) &&
            (paragraph.wEffects & PFE_TABLE);
        if (showTable != tableToolsVisible) {
            tableToolsVisible = showTable;
            ShowWindow(cellBackgroundButton,showTable ? SW_SHOWNA : SW_HIDE);
            ShowWindow(cellPaddingButton,showTable ? SW_SHOWNA : SW_HIDE);
            ShowWindow(tableBorderButton,showTable ? SW_SHOWNA : SW_HIDE);
            layout();
        }
        for (size_t i = 0; i < alignmentButtons.size(); ++i) {
            ui::set_tool_button_enabled(alignmentButtons[i],editable && !html);
            ui::set_tool_button_active(alignmentButtons[i],(paragraph.dwMask & PFM_ALIGNMENT) &&
                paragraph.wAlignment == alignments[i]);
        }
        for (const auto button : {bulletsButton,numberingButton}) ui::set_tool_button_enabled(button,editable && !html);
        ui::set_tool_button_active(bulletsButton,(paragraph.dwMask & PFM_NUMBERING) && paragraph.wNumbering == PFN_BULLET);
        ui::set_tool_button_active(numberingButton,(paragraph.dwMask & PFM_NUMBERING) && paragraph.wNumbering == PFN_ARABIC);
        for (const auto button : {tableButton,ruleButton,colorButton,highlightButton,
                                  colorMenuButton,highlightMenuButton,familyCombo,linkButton,formatCopyButton,
                                  clearFormatButton})
            ui::set_tool_button_enabled(button,editable && !html);
        for (const auto button : {outdentButton,indentButton,spacingButton})
            ui::set_tool_button_enabled(button,editable && !html);
        const std::wstring_view family = (selection.dwMask & CFM_FACE) && *selection.szFaceName ?
            selection.szFaceName : L"글꼴";
        if (text(familyCombo) != family && !SendMessageW(familyCombo,CB_GETDROPPEDSTATE,0,0)) {
            auto index = SendMessageW(familyCombo,CB_FINDSTRINGEXACT,static_cast<WPARAM>(-1),reinterpret_cast<LPARAM>(family.data()));
            if (index == CB_ERR) index = SendMessageW(familyCombo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(family.data()));
            SendMessageW(familyCombo,CB_SETCURSEL,index,0);
        }
        ui::set_tool_button_enabled(symbolButton,editable);
        ui::set_tool_button_enabled(imageResizeButton,editable && !html && selected_image().has_value());
        EnableWindow(sizeCombo,editable && !html);
        if (!syncingSize && GetFocus() != fontSize) {
            const auto points = (selection.dwMask & CFM_SIZE) ? std::clamp<int>(MulDiv(selection.yHeight,1,20),
                minimumFontSize,maximumFontSize) : 0;
            const auto display = points ? std::to_wstring(points) : std::wstring{};
            if (text(fontSize) != display) SetWindowTextW(fontSize,display.c_str());
            SendMessageW(fontSize,EM_SETSEL,0,0);
        }
    }
    void cancel_format_copy() {
        if (!copiedFormat) return;
        copiedFormat.reset();
        ui::set_tool_button_active(formatCopyButton,false);
        if (text(status) == formatCopyHint) SetWindowTextW(status,L"");
    }
    void arm_format_copy() {
        if (copiedFormat) {
            cancel_format_copy();
            SetFocus(bodyEdit);
            return;
        }
        FormatCopy copy{{sizeof(CHARFORMAT2W)},{}};
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&copy.source));
        SendMessageW(bodyEdit,EM_GETCHARFORMAT,SCF_SELECTION,reinterpret_cast<LPARAM>(&copy.style));
        const DWORD charset = (copy.style.dwMask & CFM_FACE) ? CFM_CHARSET : 0;
        copy.style.dwMask &= copiedTextFormats | charset;
        if (!copy.style.dwMask) {
            SetWindowTextW(status,L"복사할 공통 글자 서식이 없습니다.");
            return;
        }
        copiedFormat = copy;
        ui::set_tool_button_active(formatCopyButton,true);
        SetWindowTextW(status,formatCopyHint);
        SetFocus(bodyEdit);
    }
    void apply_format_copy() {
        if (!copiedFormat) return;
        CHARRANGE target{};
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&target));
        const auto& source = copiedFormat->source;
        if (target.cpMin == target.cpMax || (target.cpMin == source.cpMin && target.cpMax == source.cpMax)) return;
        const auto style = copiedFormat->style;
        cancel_format_copy();
        SendMessageW(bodyEdit,EM_STOPGROUPTYPING,0,0);
        if (SendMessageW(bodyEdit,EM_SETCHARFORMAT,SCF_SELECTION,reinterpret_cast<LPARAM>(&style))) {
            mark_dirty(true);
            SetWindowTextW(status,L"글자 서식을 적용했습니다.");
        }
        update_edit_buttons();
    }
    int font_points() const {
        const auto value = text(fontSize);
        if (!value.empty()) return std::clamp<int>(_wtoi(value.c_str()),minimumFontSize,maximumFontSize);
        return std::clamp(MulDiv(paper.body_text_size(),3,4),minimumFontSize,maximumFontSize);
    }
    void apply_font_size(int points) {
        if (worker.joinable() || html || loading) return;
        points = std::clamp(points,minimumFontSize,maximumFontSize);
        CHARFORMAT2W value{sizeof(value)};
        value.dwMask = CFM_SIZE;
        value.yHeight = points*20;
        CHARFORMAT2W old{sizeof(old)};
        SendMessageW(bodyEdit,EM_GETCHARFORMAT,SCF_SELECTION,reinterpret_cast<LPARAM>(&old));
        syncingSize = true;
        if (!(old.dwMask & CFM_SIZE) || old.yHeight != value.yHeight) {
            SendMessageW(bodyEdit,EM_SETCHARFORMAT,SCF_SELECTION,reinterpret_cast<LPARAM>(&value));
            mark_dirty(true);
        }
        SetWindowTextW(fontSize,std::to_wstring(points).c_str());
        syncingSize = false;
        sizeEdited = false;
    }
    void adjust_font_size(int delta,bool preset = false) {
        if (!delta || worker.joinable() || html || loading) return;
        const auto next_size = [&](int points) {
            if (!preset) return std::clamp(points+delta,minimumFontSize,maximumFontSize);
            constexpr auto& sizes = fontPresets;
            if (delta > 0) {
                const auto next = std::ranges::upper_bound(sizes,points);
                return next == std::end(sizes) ? maximumFontSize : *next;
            }
            const auto next = std::ranges::lower_bound(sizes,points);
            return next == std::begin(sizes) ? minimumFontSize : *std::prev(next);
        };
        CHARRANGE selection{};
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
        if ((sizeEdited && GetWindowTextLengthW(fontSize)) || selection.cpMin == selection.cpMax) {
            apply_font_size(next_size(font_points()));
            return;
        }
        const auto doc = rich_document(bodyEdit);
        ComPtr<ITextRange> range;
        if (!doc || FAILED(doc->Range(0,0,&range))) return;
        SendMessageW(bodyEdit,EM_STOPGROUPTYPING,0,0);
        if (FAILED(doc->BeginEditCollection())) return;
        bool changed = false;
        for (LONG start=selection.cpMin; start<selection.cpMax;) {
            LONG moved{}, end{};
            if (FAILED(range->SetRange(start,start)) || FAILED(range->MoveEnd(tomCharFormat,1,&moved)) ||
                FAILED(range->GetEnd(&end)) || end <= start) break;
            end = std::min(end,selection.cpMax);
            ComPtr<ITextFont> font;
            float size{};
            if (SUCCEEDED(range->SetRange(start,end)) && SUCCEEDED(range->GetFont(&font)) &&
                SUCCEEDED(font->GetSize(&size)) && size > 0) {
                const auto next = next_size(static_cast<int>(std::lround(size)));
                if (size != static_cast<float>(next) && font->SetSize(static_cast<float>(next)) == S_OK) changed = true;
            }
            start = end;
        }
        doc->EndEditCollection();
        if (changed) mark_dirty(true);
        sizeEdited = false;
        if (GetFocus() == fontSize) {
            CHARFORMAT2W format{sizeof(format)};
            SendMessageW(bodyEdit,EM_GETCHARFORMAT,SCF_SELECTION,reinterpret_cast<LPARAM>(&format));
            syncingSize = true;
            SetWindowTextW(fontSize,(format.dwMask & CFM_SIZE) ?
                std::to_wstring(MulDiv(format.yHeight,1,20)).c_str() : L"");
            syncingSize = false;
        }
        update_edit_buttons();
    }
    void apply_alignment(WORD alignment) {
        PARAFORMAT format{sizeof(format)};
        format.dwMask = PFM_ALIGNMENT;
        format.wAlignment = alignment;
        SendMessageW(bodyEdit,EM_SETPARAFORMAT,0,reinterpret_cast<LPARAM>(&format));
        mark_dirty(true);
        update_edit_buttons();
    }
    void choose_line_spacing() {
        const auto menu = CreatePopupMenu();
        if (!menu) return;
        PARAFORMAT2 paragraph{sizeof(paragraph)};
        SendMessageW(bodyEdit,EM_GETPARAFORMAT,0,reinterpret_cast<LPARAM>(&paragraph));
        const auto selected = paragraph_line_spacing(paragraph.bLineSpacingRule,paragraph.dyLineSpacing/20.0f);
        constexpr const wchar_t* options[]{L"1.0",L"1.15",L"1.25",L"1.5",L"2.0"};
        for (size_t i = 0; i < spacingPercents.size(); ++i)
            AppendMenuW(menu,MF_STRING | ((paragraph.dwMask & PFM_LINESPACING) && selected == spacingPercents[i] ?
                MF_CHECKED : 0),lineSpacingSingle + i,options[i]);
        RECT anchor{};
        GetWindowRect(spacingButton,&anchor);
        const auto command = ui::track_popup_menu(core,menu,TPM_LEFTALIGN | TPM_RIGHTBUTTON,
            anchor.left,anchor.bottom,window,{},spacingButton);
        DestroyMenu(menu);
        if (command < lineSpacingSingle || command > lineSpacing200) return;
        SetFocus(bodyEdit);
        set_line_spacing(bodyEdit,spacingPercents[command-lineSpacingSingle]);
        mark_dirty(true);
        update_edit_buttons();
    }
    void toggle_list(WORD style) {
        PARAFORMAT2 paragraph{sizeof(paragraph)};
        SendMessageW(bodyEdit,EM_GETPARAFORMAT,0,reinterpret_cast<LPARAM>(&paragraph));
        SetFocus(bodyEdit);
        set_list_style(bodyEdit,(paragraph.dwMask & PFM_NUMBERING) && paragraph.wNumbering == style ? 0 : style);
        mark_dirty(true);
        update_edit_buttons();
    }
    bool in_table() const {
        PARAFORMAT2 para{sizeof(para)};
        SendMessageW(bodyEdit,EM_GETPARAFORMAT,0,reinterpret_cast<LPARAM>(&para));
        return (para.dwMask & PFM_TABLE) && (para.wEffects & PFE_TABLE);
    }
    bool navigate_table(bool backward) {
        if (html || (worker.joinable() && !autoSaving)) return false;
        CHARRANGE selection{};
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
        const auto doc = rich_document(bodyEdit);
        ComPtr<ITextRange> range;
        if (!doc || FAILED(doc->Range(0,0,&range))) return false;
        const auto active = expanded_range(*range.Get(),selection.cpMin,tomCell);
        if (!active || selection.cpMax >= active->cpMax) return false;
        auto bounds = expanded_range(*range.Get(),selection.cpMin,tomRow);
        const auto table = expanded_range(*range.Get(),selection.cpMin,tomTable);
        if (!bounds || !table) return false;
        TableRow row;
        if (!row.read(bodyEdit,bounds->cpMin)) return false;
        auto cells = table_cells(*range.Get(),*bounds,row.row.cCell);
        if (cells.size() != row.row.cCell) return false;
        const auto current = std::ranges::find(cells,active->cpMin,&CHARRANGE::cpMin);
        if (current == cells.end()) return false;
        const int step = backward ? -1 : 1;
        int column = static_cast<int>(current-cells.begin())+step;
        for (;;) {
            while (column >= 0 && column < static_cast<int>(cells.size())) {
                if (!row.cells[column].fMergePrev) {
                    const auto at = cells[column].cpMin;
                    SendMessageW(bodyEdit,EM_SETSEL,at,at);
                    SendMessageW(bodyEdit,EM_SCROLLCARET,0,0);
                    return true;
                }
                column += step;
            }
            if (backward ? bounds->cpMin <= table->cpMin : bounds->cpMax >= table->cpMax) break;
            const auto edge = backward ? bounds->cpMin : bounds->cpMax;
            const auto adjacent = expanded_range(*range.Get(),edge+(backward ? -1 : 2),tomRow);
            if (!adjacent || (backward ? adjacent->cpMax != edge : adjacent->cpMin != edge) ||
                !row.read(bodyEdit,adjacent->cpMin)) return false;
            bounds = adjacent;
            cells = table_cells(*range.Get(),*bounds,row.row.cCell);
            if (cells.size() != row.row.cCell) return false;
            column = backward ? static_cast<int>(cells.size())-1 : 0;
        }
        if (backward) return false;
        SendMessageW(bodyEdit,EM_STOPGROUPTYPING,0,0);
        if (FAILED(doc->BeginEditCollection())) return true;
        const auto start = bounds->cpMax;
        row.row.dyHeight = 0;
        const bool inserted = row.insert_row(bodyEdit,start);
        if (inserted) {
            SendMessageW(bodyEdit,EM_SETSEL,start+2,start+2);
            SendMessageW(bodyEdit,EM_SCROLLCARET,0,0);
        }
        doc->EndEditCollection();
        if (inserted) mark_dirty(true);
        else SetWindowTextW(status,L"표에 새 행을 추가하지 못했습니다.");
        update_edit_buttons();
        return true;
    }
    template <class EditRow>
    bool change_table(ITextRange& range,LONG position,EditRow editRow) {
        const auto table = expanded_range(range,position,tomTable);
        if (!table) return false;
        bool changed = false;
        for (LONG cp = table->cpMin; cp < table->cpMax;) {
            const auto bounds = expanded_range(range,cp,tomRow);
            if (!bounds || bounds->cpMin != cp) break;
            TableRow row;
            if (row.read(bodyEdit,cp) && editRow(row,*bounds) && row.write(bodyEdit)) changed = true;
            cp = bounds->cpMax;
        }
        if (changed) mark_dirty(true);
        return changed;
    }
    void set_table_appearance(bool background) {
        if (!in_table()) return;
        CHARRANGE selection{};
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
        const auto doc = rich_document(bodyEdit);
        ComPtr<ITextRange> range;
        if (!doc || FAILED(doc->Range(0,0,&range))) return;
        const auto position = selection.cpMin;
        const auto bounds = expanded_range(*range.Get(),position,tomRow);
        if (!bounds) return;
        TableRow current;
        if (!current.read(bodyEdit,bounds->cpMin)) return;
        std::optional<COLORREF> color;
        LONG spacing{};
        if (background) {
            const auto currentCell = expanded_range(*range.Get(),position,tomCell);
            if (!currentCell) return;
            const auto cells = table_cells(*range.Get(),*bounds,current.row.cCell);
            const auto found = std::ranges::find(cells,currentCell->cpMin,&CHARRANGE::cpMin);
            const auto active = found == cells.end() ? CLR_INVALID : current.cells[found-cells.begin()].crBackPat;
            color = choose_document_color(window,cellBackgroundButton,core,
                active <= 0xffffff ? active : CLR_INVALID,
                ui::documentPaper,L"셀 배경색",L"채우기 없음");
            if (!color) return;
        } else {
            const auto menu = CreatePopupMenu();
            if (!menu) return;
            constexpr LONG choices[]{0,2,4,6,8,12,16,20,24,30};
            for (size_t i = 0; i < std::size(choices); ++i) {
                const auto label = std::to_wstring(choices[i]) + L" px";
                AppendMenuW(menu,MF_STRING | (MulDiv(current.row.dxCellMargin,1,twipsPerPixel) == choices[i]
                    ? MF_CHECKED : 0),i+1,label.c_str());
            }
            const auto picked = formatting_menu(cellPaddingButton,menu);
            DestroyMenu(menu);
            if (picked < 1 || picked > std::size(choices)) return;
            spacing = choices[picked-1]*twipsPerPixel;
        }
        SetFocus(bodyEdit);
        if (FAILED(doc->BeginEditCollection())) return;
        if (color) apply_cell_background(*range.Get(),selection,*color);
        else change_table(*range.Get(),position,[&](TableRow& row,const CHARRANGE&) {
            LONG padding = spacing;
            for (unsigned i = 0; i < row.row.cCell; ++i) padding = std::min(padding,
                std::max(0L,(row.cells[i].dxWidth-minimumCellWidth)/2));
            if (row.row.dxCellMargin == padding) return false;
            row.row.dxCellMargin = padding;
            return true;
        });
        doc->EndEditCollection();
        update_edit_buttons();
    }
    void apply_table_borders(LONG position,std::optional<SHORT> width,std::optional<COLORREF> color) {
        const auto doc = rich_document(bodyEdit);
        ComPtr<ITextRange> range;
        if (!doc || FAILED(doc->Range(0,0,&range)) || FAILED(doc->BeginEditCollection())) return;
        change_table(*range.Get(),position,[&](TableRow& row,const CHARRANGE&) {
            bool changed = false;
            for (auto& cell : std::span(row.cells).first(row.row.cCell)) {
                for (const auto& side : cellBorderSides) {
                    auto& currentWidth = cell.*side.width;
                    auto& currentColor = cell.*side.color;
                    const auto desiredWidth = width.value_or(color && !currentWidth ?
                        static_cast<SHORT>(twipsPerPixel) : currentWidth);
                    if (currentWidth != desiredWidth) {
                        currentWidth = desiredWidth;
                        changed = true;
                    }
                    if (color && currentColor != *color) {
                        currentColor = *color;
                        changed = true;
                    }
                }
            }
            return changed;
        });
        doc->EndEditCollection();
        update_edit_buttons();
    }
    void table_border_menu() {
        CHARRANGE selection{};
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
        const auto doc = rich_document(bodyEdit);
        ComPtr<ITextRange> range;
        if (!doc || FAILED(doc->Range(0,0,&range))) return;
        const auto cell = image_cell(*range.Get(),selection.cpMin);
        TableRow row;
        if (!cell || !row.read(bodyEdit,cell->row)) return;
        const auto& active = row.cells[cell->column];
        const auto menu = CreatePopupMenu();
        if (!menu) return;
        constexpr SHORT widths[]{0,15,30,45,60,90};
        constexpr UINT pickColor = 20;
        for (size_t i = 0; i < std::size(widths); ++i) {
            const auto label = i ? std::to_wstring(widths[i]/twipsPerPixel) + L" px" : L"테두리 없음";
            AppendMenuW(menu,MF_STRING | (active.dxBrdrLeft == widths[i] ? MF_CHECKED : 0),i+1,label.c_str());
        }
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING,pickColor,L"테두리 색상…");
        const auto selected = formatting_menu(tableBorderButton,menu);
        DestroyMenu(menu);
        if (!selected || worker.joinable()) return;
        if (selected == pickColor) {
            const auto automatic = paper.colors().border;
            const auto chosen = choose_document_color(window,tableBorderButton,core,
                active.crBrdrLeft <= 0xffffff ? active.crBrdrLeft : automatic,automatic,L"테두리 색상",L"기본 색상");
            if (!chosen || worker.joinable()) return;
            SetFocus(bodyEdit);
            apply_table_borders(selection.cpMin,std::nullopt,*chosen == CLR_INVALID ? automatic : *chosen);
        } else if (selected <= std::size(widths)) {
            SetFocus(bodyEdit);
            apply_table_borders(selection.cpMin,widths[selected-1],std::nullopt);
        }
    }
    std::optional<TableResize> table_edge(POINT point,ITextRange& range) const {
        if (html || worker.joinable() || loading) return std::nullopt;
        RECT visible{};
        GetClientRect(bodyEdit,&visible);
        if (!PtInRect(&visible,point)) return std::nullopt;
        const auto findRow = [&](POINT hit) {
            const auto position = static_cast<LONG>(SendMessageW(bodyEdit,EM_CHARFROMPOS,0,reinterpret_cast<LPARAM>(&hit)));
            return expanded_range(range,position,tomRow);
        };
        const int tolerance = paper.px(5);
        auto row = findRow(point);
        if (const auto above = findRow({point.x,point.y-tolerance}); above &&
            (!row || above->cpMin != row->cpMin)) {
            const auto boundary = rich_point(range,above->cpMax,TA_LEFT|TA_TOP);
            if (!row || (boundary && std::abs(point.y-boundary->y) <= tolerance)) row = above;
        }
        if (!row) row = findRow({point.x-tolerance,point.y});
        if (!row) return std::nullopt;
        TableRow properties;
        if (!properties.read(bodyEdit,row->cpMin)) return std::nullopt;
        const auto top = rich_point(range,row->cpMin,TA_LEFT|TA_TOP);
        const auto trailing = rich_point(range,row->cpMax-2,TA_LEFT|TA_TOP);
        const auto bottom = rich_point(range,row->cpMax,TA_LEFT|TA_TOP);
        if (!top || !trailing || !bottom || bottom->y <= top->y) return std::nullopt;
        LONG width{};
        for (LONG i = 0; i < properties.row.cCell; ++i) width += properties.cells[i].dxWidth;
        if (width <= properties.row.dxCellMargin || trailing->x <= top->x) return std::nullopt;
        // RichEdit's table coordinates can use a different effective DPI from the host window.
        const auto dpi = MulDiv(trailing->x-top->x,1440,width-properties.row.dxCellMargin);
        if (dpi <= 0) return std::nullopt;
        const auto right = trailing->x;
        const auto left = right-MulDiv(width,dpi,1440);
        const auto visibleRight = std::min(right,visible.right-1);
        if (point.x < left-tolerance || point.x > visibleRight+tolerance ||
            point.y < top->y-tolerance || point.y > bottom->y+tolerance) return std::nullopt;
        if (std::abs(point.y-bottom->y) <= tolerance)
            return TableResize{TableEdge::row,row->cpMin,0,point.y,
                MulDiv(bottom->y-top->y,1440,dpi),dpi};
        LONG columnEnd{};
        for (LONG i = 0; i < properties.row.cCell; ++i) {
            columnEnd += properties.cells[i].dxWidth;
            const auto boundary = i+1 == properties.row.cCell ? visibleRight : left+MulDiv(columnEnd,dpi,1440);
            if (std::abs(point.x-boundary) <= tolerance)
                return TableResize{TableEdge::column,row->cpMin,i,point.x,properties.cells[i].dxWidth,dpi};
        }
        return std::nullopt;
    }
    void resize_table(POINT point) {
        if (!tableResize || !resizeDocument) return;
        auto& drag = *tableResize;
        const bool column = drag.edge == TableEdge::column;
        const auto delta = MulDiv((column ? point.x : point.y)-drag.origin,1440,drag.dpi);
        if (delta == drag.applied) return;
        const auto base = drag.base;
        if (column) {
            const auto applied = std::clamp<LONG>(delta,drag.minDelta,drag.maxDelta);
            if (applied == drag.applied) return;
            if (apply_table_width(drag,applied-drag.applied)) drag.applied = applied;
        } else {
            TableRow row;
            const auto height = std::clamp<LONG>(base+delta,0,maximumRowHeight);
            if (row.read(bodyEdit,drag.start) && row.row.dyHeight != height) {
                row.row.dyHeight = height;
                if (row.write(bodyEdit)) mark_dirty(true);
            }
            drag.applied = delta;
        }
    }
    LONG minimum_cell_extent(ITextRange& range,const CHARRANGE& cell,LONG margin,
                             const std::vector<REOBJECT>& images,int dpi) const {
        LONG content{};
        for (const auto& image : images)
            if (image.cp >= cell.cpMin && image.cp < cell.cpMax)
                content = std::max<LONG>(content,static_cast<LONG>(
                    (static_cast<long long>(image.sizel.cx)*1440+2539)/2540));
        BSTR raw{};
        if (SUCCEEDED(range.SetRange(cell.cpMin,std::max(cell.cpMin,cell.cpMax-1))) &&
            SUCCEEDED(range.GetText(&raw))) {
            const std::unique_ptr<wchar_t,decltype(&SysFreeString)> text(raw,SysFreeString);
            const std::wstring_view value(raw ? raw : L"",SysStringLen(raw));
            const auto fragment = [](wchar_t c) {
                return c >= L'!' && c <= L'~' && c != L'-';
            };
            for (size_t first=0; first<value.size();) {
                if (!fragment(value[first])) { ++first; continue; }
                auto last = first+1;
                while (last < value.size() && fragment(value[last])) ++last;
                const auto left = rich_point(range,cell.cpMin+static_cast<LONG>(first),TA_LEFT | TA_BASELINE);
                const auto right = rich_point(range,cell.cpMin+static_cast<LONG>(last),TA_LEFT | TA_BASELINE);
                if (left && right && left->y == right->y && right->x > left->x)
                    content = std::max<LONG>(content,MulDiv(right->x-left->x,1440,dpi));
                first = last;
            }
        }
        return std::max(minimumCellWidth,content)+2*margin;
    }
    bool apply_table_width(const TableResize& drag,LONG delta) {
        if (!delta) return false;
        bool changed = false;
        for (const auto& target : drag.targets) {
            TableRow row;
            if (!row.read(bodyEdit,target.row) || target.column >= row.row.cCell ||
                (target.balance && target.column+1 >= row.row.cCell)) continue;
            row.cells[target.column].dxWidth += delta;
            if (target.balance) row.cells[target.column+1].dxWidth -= delta;
            changed |= row.write(bodyEdit);
        }
        if (changed) mark_dirty(true);
        return changed;
    }
    void constrain_table_width(ITextRange& range,TableResize& drag,bool balanceInterior = true,LONG ignoredImage = -1) {
        RECT area{};
        SendMessageW(bodyEdit,EM_GETRECT,0,reinterpret_cast<LPARAM>(&area));
        const auto pageWidth = MulDiv(area.right-area.left,1440,drag.dpi);
        TableRow active;
        if (!active.read(bodyEdit,drag.start) || drag.column >= active.row.cCell) return;
        const auto boundary = cell_edges(active,static_cast<unsigned>(drag.column)).second;
        const bool balance = balanceInterior && drag.column+1 < active.row.cCell;
        std::vector<REOBJECT> images;
        if (const auto ole = body_ole()) {
            for (long i=0,count=ole->GetObjectCount(); i<count; ++i) {
                REOBJECT object{sizeof(object)};
                if (SUCCEEDED(ole->GetObject(i,&object,REO_GETOBJ_NO_INTERFACES)) && object.dwUser != ruleTag &&
                    object.cp != ignoredImage) images.push_back(object);
            }
        }
        drag.targets.clear();
        // A row marker at an internal boundary can expand to the preceding RichEdit table range.
        for (const auto& span : table_rows(range,drag.start+2)) {
            TableRow row;
            if (!row.read(bodyEdit,span.cpMin)) continue;
            const auto cells = table_cells(range,span,row.row.cCell);
            LONG right = row.row.dxIndent;
            unsigned target = row.row.cCell;
            for (unsigned i=0; i<row.row.cCell; ++i) {
                right += row.cells[i].dxWidth;
                if (target == row.row.cCell && (right == boundary || (!balance && right > boundary))) target = i;
            }
            if (target >= cells.size() || (balance && target+1 >= cells.size())) continue;
            const auto margin = std::max<LONG>(0,row.row.dxCellMargin);
            const auto leftWidth = row.cells[target].dxWidth;
            const auto leftMin = minimum_cell_extent(range,cells[target],margin,images,drag.dpi);
            LONG minimum = leftMin-leftWidth;
            LONG maximum = maximumCellWidth-leftWidth;
            if (balance) {
                const auto rightWidth = row.cells[target+1].dxWidth;
                const auto rightMin = minimum_cell_extent(range,cells[target+1],margin,images,drag.dpi);
                minimum = std::max(minimum,rightWidth-maximumCellWidth);
                maximum = std::min(maximum,rightWidth-rightMin);
            } else maximum = std::min(maximum,pageWidth-right);
            drag.minDelta = std::max(drag.minDelta,std::min(0L,minimum));
            drag.maxDelta = std::min(drag.maxDelta,std::max(0L,maximum));
            drag.targets.push_back({span.cpMin,target,balance});
        }
        if (drag.targets.empty()) drag.minDelta = drag.maxDelta = 0;
    }
    void end_table_resize() {
        if (!tableResize) return;
        tableResize.reset();
        if (resizeDocument) resizeDocument->EndEditCollection();
        resizeDocument.Reset();
        if (GetCapture() == bodyEdit) ReleaseCapture();
        update_edit_buttons();
    }
    bool can_paste_images() const {
        return imageClipboard && imageClipboard->sequence && imageClipboard->sequence == GetClipboardSequenceNumber();
    }
    bool insert_clipboard_object(const ClipboardObject& object) {
        if (object.tag == ruleTag) return put_rule();
        const auto size = image_size(object.tag,sizedImages);
        if (size.index && size.index <= bodyImages.size()) {
            if (bodyImages[size.index-1].bitmap.dib.empty())
                return put_unavailable_image(size.index-1,size.width,size.height,size.description);
            const auto width = MulDiv(object.extent.cx,96,2540);
            const auto height = MulDiv(object.extent.cy,96,2540);
            return width > 0 && height > 0 ?
                put_image(size.index-1,width,height,false,false,size.description) :
                put_image(size.index-1,size.width,size.height,false,false,size.description);
        }
        SendMessageW(bodyEdit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(L" "));
        return true;
    }
    bool paste_images() {
        if (!can_paste_images()) return false;
        const auto doc = rich_document(bodyEdit);
        bool pasted = false;
        if (doc && SUCCEEDED(doc->BeginEditCollection())) {
            pasted = paste_rich_selection(bodyEdit,*imageClipboard,[&](const ClipboardObject& object) {
                return insert_clipboard_object(object);
            });
            doc->EndEditCollection();
            if (!pasted) SendMessageW(bodyEdit,EM_UNDO,0,0);
        }
        if (pasted) mark_dirty(true);
        else SetWindowTextW(status,L"본문 이미지를 붙여넣지 못했습니다.");
        return true;
    }
    bool paste_link() {
        const auto value = clipboard_link(window);
        if (!value) return false;
        const auto doc = rich_document(bodyEdit);
        ComPtr<ITextRange> range;
        ComPtr<ITextRange2> target;
        if (!doc || FAILED(doc->Range(0,0,&range)) || FAILED(range.As(&target))) return false;
        const auto selection = link_selection(bodyEdit,*target.Get());
        if (!selection || !selection->value.url.empty()) return false;
        const std::unique_ptr<wchar_t,decltype(&SysFreeString)> url(
            SysAllocString((L"\"" + value->url + L"\"").c_str()),SysFreeString);
        if (!url) return false;
        SendMessageW(bodyEdit,EM_STOPGROUPTYPING,0,0);
        if (FAILED(doc->BeginEditCollection())) return false;
        SendMessageW(bodyEdit,EM_PASTESPECIAL,CF_UNICODETEXT,0);
        LONG start = selection->range.cpMin, end{};
        CHARRANGE caret{};
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&caret));
        if (caret.cpMin == caret.cpMax && caret.cpMax-start == static_cast<LONG>(value->label.size()) &&
            SUCCEEDED(target->SetRange(start,caret.cpMax))) {
            BSTR pasted{};
            if (SUCCEEDED(target->GetText2(tomNoHidden,&pasted))) {
                const std::unique_ptr<wchar_t,decltype(&SysFreeString)> owned(pasted,SysFreeString);
                if (std::wstring_view(pasted ? pasted : L"",SysStringLen(pasted)) == value->label &&
                    SUCCEEDED(target->SetURL(url.get())) && SUCCEEDED(target->GetEnd(&end)))
                    SendMessageW(bodyEdit,EM_SETSEL,end,end);
            }
        }
        doc->EndEditCollection();
        update_edit_buttons();
        return true;
    }
    bool paste_html_text() {
        const auto format = RegisterClipboardFormatW(L"HTML Format");
        if (!format || !IsClipboardFormatAvailable(format) ||
            IsClipboardFormatAvailable(RegisterClipboardFormatW(L"Rich Text Format")) ||
            IsClipboardFormatAvailable(RegisterClipboardFormatW(L"RichEdit Text and Objects"))) return false;
        const auto sequence = GetClipboardSequenceNumber();
        const auto fragment = clipboard_html_fragment(window,format);
        if (fragment.empty()) return false;
        const auto plain = crlf_text(clipboard_text(window,256*1024));
        if (plain.empty() || sequence != GetClipboardSequenceNumber()) return false;
        const unsigned lastBreaks = plain.ends_with(L"\r\n\r\n") ? 2 : plain.ends_with(L"\r\n") ? 1 : 0;
        std::wstring rendered;
        const auto matching_runs = [&](unsigned paragraphBreaks) {
            auto result = clipboard_html_runs(fragment,paragraphBreaks,lastBreaks);
            rendered.clear();
            if (result) for (const auto& run : *result) rendered += run.content;
            return result;
        };
        auto runs = matching_runs(1);
        if (!runs) return false;
        if (plain != crlf_text(rendered)) {
            runs = matching_runs(2);
            if (!runs || plain != crlf_text(rendered)) return false;
        }
        if (sequence != GetClipboardSequenceNumber()) return false;
        const auto doc = rich_document(bodyEdit);
        if (!doc) return false;
        CHARRANGE selection{};
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
        SendMessageW(bodyEdit,EM_STOPGROUPTYPING,0,0);
        if (FAILED(doc->BeginEditCollection())) return false;
        SendMessageW(bodyEdit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(rendered.c_str()));
        CHARRANGE caret{};
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&caret));
        if (caret.cpMin == caret.cpMax && caret.cpMax-selection.cpMin == static_cast<LONG>(rendered.size())) {
            struct PastedLink { LONG start, end; const std::wstring* url; };
            std::vector<PastedLink> links;
            LONG start = selection.cpMin;
            for (const auto& run : *runs) {
                const auto end = start+static_cast<LONG>(run.content.size());
                if (run.color != CLR_INVALID || run.highlight != CLR_INVALID || run.effects) {
                    SendMessageW(bodyEdit,EM_SETSEL,start,end);
                    if (run.effects) set_body_styles(bodyEdit,run.effects,
                        run.effects | ((run.effects & CFM_SUBSCRIPT) ? CFM_SUBSCRIPT : 0));
                    if (run.color != CLR_INVALID) apply_body_color(bodyEdit,false,run.color);
                    if (run.highlight != CLR_INVALID) apply_body_color(bodyEdit,true,run.highlight);
                }
                if (!run.href.empty()) {
                    if (!links.empty() && links.back().end == start && *links.back().url == run.href)
                        links.back().end = end;
                    else links.push_back({start,end,&run.href});
                }
                start = end;
            }
            LONG end = caret.cpMax;
            if (!links.empty()) {
                ComPtr<ITextRange2> linkRange;
                ComPtr<ITextRange> range, after;
                if (SUCCEEDED(doc->Range(end,end,&after)) && SUCCEEDED(doc->Range(0,0,&range)) &&
                    SUCCEEDED(range.As(&linkRange))) {
                    for (auto link = links.rbegin(); link != links.rend(); ++link) {
                        const std::unique_ptr<wchar_t,decltype(&SysFreeString)> url(
                            SysAllocString((L"\"" + *link->url + L"\"").c_str()),SysFreeString);
                        if (url && SUCCEEDED(linkRange->SetRange(link->start,link->end)))
                            (void)linkRange->SetURL(url.get());
                    }
                    after->GetEnd(&end);
                }
            }
            SendMessageW(bodyEdit,EM_SETSEL,end,end);
        }
        doc->EndEditCollection();
        mark_dirty(true);
        update_edit_buttons();
        return true;
    }
    static LRESULT CALLBACK body_proc(HWND edit,UINT message,WPARAM wp,LPARAM lp,
                                      UINT_PTR id,DWORD_PTR data) {
        auto& editor = *reinterpret_cast<Editor*>(data);
        if (editor.imageDrag && (message == WM_PASTE || message == EM_PASTESPECIAL ||
                                 message == WM_CUT || message == WM_CLEAR))
            editor.end_image_drag();
        if (editor.copiedFormat) {
            if (message == WM_KEYDOWN && wp == VK_ESCAPE) {
                editor.cancel_format_copy();
                return 0;
            }
            if (message == WM_CHAR || message == WM_PASTE || message == EM_PASTESPECIAL ||
                message == WM_CUT || message == WM_CLEAR ||
                (message == WM_KILLFOCUS && reinterpret_cast<HWND>(wp) != editor.formatCopyButton))
                editor.cancel_format_copy();
        }
        if (message == WM_PASTE && editor.paste_file_list()) return 0;
        if (!editor.html && (!editor.worker.joinable() || editor.autoSaving)) {
            if (message == WM_PASTE) {
                try {
                    if (editor.paste_images() || editor.paste_external_picture()) return 0;
                } catch (const std::exception&) {
                    SetWindowTextW(editor.status,L"클립보드 그림을 붙여넣지 못했습니다.");
                    return 0;
                }
                if (editor.paste_html_text() || editor.paste_link()) return 0;
            }
            if (message == WM_CUT || message == WM_COPY) {
                const auto previous = GetClipboardSequenceNumber();
                auto snapshot = rich_selection(edit,editor.bodyImages.size());
                const auto result = DefSubclassProc(edit,message,wp,lp);
                const auto sequence = GetClipboardSequenceNumber();
                if (sequence != previous) {
                    if (snapshot) snapshot->sequence = sequence;
                    editor.imageClipboard = std::move(snapshot);
                }
                return result;
            }
        }
        if (message == WM_NCDESTROY) {
            RemoveWindowSubclass(edit,body_proc,id);
            editor.tableResize.reset();
            editor.resizeDocument.Reset();
            if (editor.imageDrag) editor.end_image_drag();
        }
        if (editor.imageDrag) {
            if (message == WM_PAINT) {
                PAINTSTRUCT paint{};
                const auto dc = BeginPaint(edit,&paint);
                editor.paint_image_drag(dc,paint.rcPaint);
                EndPaint(edit,&paint);
                return 0;
            } else if (message == WM_PRINTCLIENT) {
                RECT area{};
                GetClientRect(edit,&area);
                editor.paint_image_drag(reinterpret_cast<HDC>(wp),area);
                return 0;
            } else if (message == WM_ERASEBKGND) {
                return 1;
            } else if ((message == WM_KEYDOWN || message == WM_KEYUP) && wp == VK_SHIFT) {
                editor.move_image_handle(editor.imageDrag->pointer,message == WM_KEYDOWN);
                return 0;
            } else if (message == WM_CANCELMODE || message == WM_CAPTURECHANGED || message == WM_SIZE ||
                message == WM_DPICHANGED_AFTERPARENT || message == WM_KILLFOCUS ||
                message == WM_MOUSEWHEEL || message == WM_VSCROLL || message == EM_SETSCROLLPOS ||
                message == WM_KEYDOWN) {
                editor.end_image_drag();
                if (message == WM_KEYDOWN && wp == VK_ESCAPE) return 0;
            } else if (message == WM_SETCURSOR) {
                SetCursor(LoadCursorW(nullptr,editor.imageDrag->corner == 0 || editor.imageDrag->corner == 3 ?
                    IDC_SIZENWSE : IDC_SIZENESW));
                return TRUE;
            } else if (message == WM_MOUSEMOVE || message == WM_LBUTTONUP) {
                editor.move_image_handle({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)},(wp & MK_SHIFT) != 0);
                if (message == WM_LBUTTONUP) {
                    const auto drag = *editor.imageDrag;
                    editor.end_image_drag();
                    const auto width = drag.outline.right-drag.outline.left;
                    const auto height = drag.outline.bottom-drag.outline.top;
                    try {
                        if ((width != drag.bounds.right-drag.bounds.left || height != drag.bounds.bottom-drag.bounds.top) &&
                            !editor.resize_body_image(drag.image,std::max(1,editor.paper.dip(width)),
                                std::max(1,editor.paper.dip(height))))
                            SetWindowTextW(editor.status,L"본문 이미지 크기를 조정하지 못했습니다.");
                    } catch (...) {
                        SetWindowTextW(editor.status,L"본문 이미지 크기를 조정하지 못했습니다.");
                    }
                }
                return 0;
            }
        }
        if (message == WM_LBUTTONUP && editor.framedImage) return 0;
        if (!editor.html && !editor.worker.joinable() && !editor.copiedFormat && !editor.tableResize &&
            ((message == WM_SETCURSOR && LOWORD(lp) == HTCLIENT) || message == WM_LBUTTONDOWN ||
             message == WM_LBUTTONDBLCLK)) {
            POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            if (message == WM_SETCURSOR) {
                GetCursorPos(&point);
                ScreenToClient(edit,&point);
            }
            if (editor.framedImage) {
                if (const auto image = editor.selected_image()) {
                    const auto bounds = editor.image_bounds(*image);
                    if (const auto corner = editor.image_handle(bounds,point); corner >= 0) {
                        if (message == WM_SETCURSOR) {
                            SetCursor(LoadCursorW(nullptr,corner == 0 || corner == 3 ? IDC_SIZENWSE : IDC_SIZENESW));
                            return TRUE;
                        }
                        if (message == WM_LBUTTONDOWN) {
                            try {
                                if (!editor.begin_image_drag(*image,bounds,point,corner))
                                    SetWindowTextW(editor.status,L"이미지 크기 조정을 시작하지 못했습니다.");
                            } catch (const std::exception&) {
                                SetWindowTextW(editor.status,L"이미지 크기 조정을 시작하지 못했습니다.");
                            }
                        }
                        return 0;
                    }
                }
            }
        }
        if (message == WM_CANCELMODE || message == WM_CAPTURECHANGED) editor.end_table_resize();
        if (editor.tableResize) {
            if (message == WM_SETCURSOR) {
                SetCursor(LoadCursorW(nullptr,editor.tableResize->edge == TableEdge::column ? IDC_SIZEWE : IDC_SIZENS));
                return TRUE;
            }
            if (message == WM_MOUSEMOVE || message == WM_LBUTTONUP) {
                editor.resize_table({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
                if (message == WM_LBUTTONUP) editor.end_table_resize();
                return 0;
            }
        }
        if (!editor.copiedFormat && ((message == WM_SETCURSOR && LOWORD(lp) == HTCLIENT) || message == WM_LBUTTONDOWN)) {
            POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            if (message == WM_SETCURSOR) {
                GetCursorPos(&point);
                ScreenToClient(edit,&point);
            }
            const auto doc = rich_document(edit);
            ComPtr<ITextRange> range;
            if (doc && SUCCEEDED(doc->Range(0,0,&range))) {
                if (auto edge = editor.table_edge(point,*range.Get())) {
                    if (message == WM_SETCURSOR) {
                        SetCursor(LoadCursorW(nullptr,edge->edge == TableEdge::column ? IDC_SIZEWE : IDC_SIZENS));
                        return TRUE;
                    }
                    SetFocus(edit);
                    if (edge->edge == TableEdge::column) editor.constrain_table_width(*range.Get(),*edge);
                    editor.tableResize = edge;
                    editor.resizeDocument = doc;
                    doc->BeginEditCollection();
                    SetCapture(edit);
                    return 0;
                }
            }
        }
        if (!editor.html && !editor.worker.joinable() && !editor.loading && !editor.copiedFormat &&
            (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK)) {
            if (const auto image = editor.image_at({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)})) {
                SetFocus(edit);
                editor.frame_image(image->cp);
                editor.update_edit_buttons();
                return 0;
            }
            if (editor.framedImage) editor.frame_image({});
        }
        RECT paint{};
        const bool rules = editor.rulePresent && !editor.html;
        const bool overlays = rules || editor.framedImage.has_value();
        if (overlays && message == WM_PAINT) GetUpdateRect(edit,&paint,FALSE);
        const auto result = DefSubclassProc(edit,message,wp,lp);
        if (editor.copiedFormat && (message == WM_LBUTTONUP || (message == WM_KEYUP && wp == VK_SHIFT)))
            editor.apply_format_copy();
        if (overlays && message == WM_PAINT && !IsRectEmpty(&paint)) {
            const auto dc = GetDC(edit);
            if (dc) {
                IntersectClipRect(dc,paint.left,paint.top,paint.right,paint.bottom);
                if (rules) editor.draw_rules(dc,paint);
                editor.draw_image_frame(dc);
                ReleaseDC(edit,dc);
            }
        } else if (overlays && message == WM_PRINTCLIENT) {
            GetClientRect(edit,&paint);
            if (rules) editor.draw_rules(reinterpret_cast<HDC>(wp),paint);
            editor.draw_image_frame(reinterpret_cast<HDC>(wp));
        } else if (overlays && (message == WM_SIZE || message == WM_VSCROLL || message == WM_MOUSEWHEEL ||
                             message == EM_SETSCROLLPOS)) {
            InvalidateRect(edit,nullptr,FALSE);
        }
        return result;
    }
    UINT formatting_menu(HWND button,HMENU menu) const {
        RECT bounds{};
        GetWindowRect(button,&bounds);
        return ui::track_popup_menu(core,menu,TPM_LEFTALIGN | TPM_TOPALIGN,
            bounds.left,bounds.bottom,window,{},button);
    }
    bool merge_table_cells(ITextRange& range,const CHARRANGE& bounds,TableRow row,
                           std::span<const CHARRANGE> cells,unsigned first,unsigned last,bool* mutated = nullptr) {
        CHARRANGE selection{};
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
        std::vector<RichClipboard> pieces;
        for (auto index = first+1; index <= last; ++index) {
            const CHARRANGE content{cells[index].cpMin,cells[index].cpMax-1};
            if (content.cpMin >= content.cpMax) continue;
            SendMessageW(bodyEdit,EM_EXSETSEL,0,reinterpret_cast<LPARAM>(&content));
            auto copy = rich_selection(bodyEdit,bodyImages.size(),false);
            if (!copy) {
                SendMessageW(bodyEdit,EM_EXSETSEL,0,reinterpret_cast<LPARAM>(&selection));
                return false;
            }
            pieces.push_back(std::move(*copy));
        }
        const LONG firstEnd = cells[first].cpMax-1;
        SendMessageW(bodyEdit,EM_SETSEL,firstEnd,firstEnd);
        bool needsBreak = firstEnd != cells[first].cpMin;
        for (const auto& piece : pieces) {
            if (mutated) *mutated = true;
            if (needsBreak) SendMessageW(bodyEdit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(L"\r"));
            if (!paste_rich_selection(bodyEdit,piece,[&](const ClipboardObject& object) { return insert_clipboard_object(object); }))
                return false;
            needsBreak = true;
        }
        for (auto index = last; index > first; --index) {
            if (!row.read(bodyEdit,bounds.cpMin)) return false;
            row.cells[first].dxWidth += row.cells[index].dxWidth;
            if (!row.delete_cell(bodyEdit,index)) return false;
            if (mutated) *mutated = true;
        }
        if (const auto cell = expanded_range(range,cells[first].cpMin,tomCell))
            SendMessageW(bodyEdit,EM_SETSEL,cell->cpMin,cell->cpMin);
        return true;
    }
    struct VerticalCell { size_t row; unsigned column; CHARRANGE text; };

    std::optional<VerticalCell> vertical_cell(ITextRange& range,std::span<const CHARRANGE> rows,
                                              size_t rowIndex,CellEdges edges,TableRow& row) const {
        if (rowIndex >= rows.size() || !row.read(bodyEdit,rows[rowIndex].cpMin)) return std::nullopt;
        const auto column = cell_at_edges(row,edges);
        if (!column) return std::nullopt;
        const auto cells = table_cells(range,rows[rowIndex],row.row.cCell);
        if (*column >= cells.size()) return std::nullopt;
        return VerticalCell{rowIndex,*column,cells[*column]};
    }

    std::vector<VerticalCell> vertical_group(ITextRange& range,std::span<const CHARRANGE> rows,
                                              VerticalCell active,CellEdges edges) const {
        TableRow row;
        auto head = vertical_cell(range,rows,active.row,edges,row);
        while (head && row.cells[head->column].fMergePrev && head->row)
            head = vertical_cell(range,rows,head->row-1,edges,row);
        if (!head || row.cells[head->column].fMergePrev) return {};
        const bool merged = row.cells[head->column].fMergeTop;
        std::vector<VerticalCell> group{*head};
        if (!merged) return group;
        while (const auto next = vertical_cell(range,rows,group.back().row+1,edges,row)) {
            if (!row.cells[next->column].fMergePrev) break;
            group.push_back(*next);
        }
        return group;
    }
    bool apply_cell_background(ITextRange& range,CHARRANGE selection,COLORREF color) {
        const auto fill = color == CLR_INVALID ? static_cast<COLORREF>(tomAutoColor) : color;
        const auto rows = table_rows(range,selection.cpMin);
        std::vector<std::uint64_t> selected(rows.size());
        for (size_t index=0; index<rows.size(); ++index) {
            const auto& span = rows[index];
            if (selection.cpMax < span.cpMin || selection.cpMin >= span.cpMax) continue;
            TableRow row;
            if (!row.read(bodyEdit,span.cpMin)) continue;
            const auto cells = table_cells(range,span,row.row.cCell);
            for (unsigned column=0; column<cells.size(); ++column) {
                const auto& cell = cells[column];
                const auto bit = std::uint64_t{1} << column;
                if ((selected[index] & bit) || selection.cpMin >= cell.cpMax ||
                    (selection.cpMin == selection.cpMax ? selection.cpMax < cell.cpMin : selection.cpMax <= cell.cpMin))
                    continue;
                selected[index] |= bit;
                if (row.cells[column].fMergeTop || row.cells[column].fMergePrev) {
                    for (const auto& member : vertical_group(range,rows,{index,column,cell},cell_edges(row,column)))
                        selected[member.row] |= std::uint64_t{1} << member.column;
                }
            }
        }
        bool changed = false;
        for (size_t index=0; index<rows.size(); ++index) {
            if (!selected[index]) continue;
            TableRow row;
            if (!row.read(bodyEdit,rows[index].cpMin)) continue;
            bool changedRow = false;
            for (unsigned column=0; column<row.row.cCell; ++column) {
                auto& cell = row.cells[column];
                if (!(selected[index] & (std::uint64_t{1} << column)) ||
                    (cell.crBackPat == fill && !cell.wShading)) continue;
                cell.crBackPat = fill;
                cell.wShading = 0;
                changedRow = true;
            }
            if (changedRow) changed |= row.write(bodyEdit);
        }
        if (changed) mark_dirty(true);
        return changed;
    }

    bool merge_below(ITextRange& range,std::span<const CHARRANGE> rows,VerticalCell top,
                     VerticalCell bottom,bool& mutated) {
        const CHARRANGE source{bottom.text.cpMin,bottom.text.cpMax-1};
        std::optional<RichClipboard> copy;
        if (source.cpMin < source.cpMax) {
            SendMessageW(bodyEdit,EM_EXSETSEL,0,reinterpret_cast<LPARAM>(&source));
            copy = rich_selection(bodyEdit,bodyImages.size(),false);
            if (!copy) return false;
            SendMessageW(bodyEdit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(L""));
            mutated = true;
        }
        if (!set_vertical_merge(range,rows[top.row].cpMin,top.column,tomVTopCell)) return false;
        mutated = true;
        if (!set_vertical_merge(range,rows[bottom.row].cpMin,bottom.column,tomVLowCell)) return false;
        TableRow state;
        if (!state.read(bodyEdit,rows[bottom.row].cpMin) || !state.cells[bottom.column].fMergePrev) return false;
        const auto end = top.text.cpMax-1;
        SendMessageW(bodyEdit,EM_SETSEL,end,end);
        if (copy) {
            if (end != top.text.cpMin)
                SendMessageW(bodyEdit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(L"\r"));
            if (!paste_rich_selection(bodyEdit,*copy,[&](const ClipboardObject& object) { return insert_clipboard_object(object); }))
                return false;
        }
        SendMessageW(bodyEdit,EM_SETSEL,top.text.cpMin,top.text.cpMin);
        return true;
    }

    bool split_vertical(ITextRange& range,std::span<const CHARRANGE> rows,
                        std::span<const VerticalCell> group,bool& mutated) {
        for (auto cell = group.rbegin(); cell != group.rend(); ++cell) {
            if (!set_vertical_merge(range,rows[cell->row].cpMin,cell->column,0)) return false;
            mutated = true;
            long ch{};
            if (SUCCEEDED(range.SetRange(cell->text.cpMin,cell->text.cpMin)) &&
                SUCCEEDED(range.GetChar(&ch)) && ch == 0xffff) {
                long removed{};
                if (FAILED(range.Delete(tomCharacter,1,&removed)) || removed != 1) return false;
            }
        }
        SendMessageW(bodyEdit,EM_SETSEL,group.front().text.cpMin,group.front().text.cpMin);
        return true;
    }
    bool edit_table_columns(ITextRange& range,const CHARRANGE& active,TableRow row,unsigned column,
                            TableCommand action) {
        LONG left{};
        for (unsigned i = 0; i < column; ++i) left += row.cells[i].dxWidth;
        const auto width = row.cells[column].dxWidth;
        const auto target = left+(action == TableCommand::columnRight ? width :
            action == TableCommand::deleteColumn ? width/2 : 0);
        const auto rows = table_rows(range,active.cpMin);
        bool changed = false;
        // Work upward so edits to a row cannot invalidate positions for the remaining rows.
        for (auto at = rows.rbegin(); at != rows.rend(); ++at) {
            if (!row.read(bodyEdit,at->cpMin) || !row.row.cCell) continue;
            unsigned index{};
            LONG edge{};
            if (action == TableCommand::deleteColumn) {
                while (index+1 < row.row.cCell && edge+row.cells[index].dxWidth <= target)
                    edge += row.cells[index++].dxWidth;
                if (row.row.cCell == 1) {
                    long deleted{};
                    changed = (SUCCEEDED(range.SetRange(at->cpMin,at->cpMax)) &&
                        SUCCEEDED(range.Delete(tomCharacter,0,&deleted)) && deleted != 0) || changed;
                } else changed = row.delete_cell(bodyEdit,index) || changed;
                continue;
            }
            while (index < row.row.cCell && edge+row.cells[index].dxWidth/2 < target)
                edge += row.cells[index++].dxWidth;
            const unsigned adjacent = action == TableCommand::columnRight && index ? index-1 :
                std::min<unsigned>(index,row.row.cCell-1);
            auto blank = row.cells[adjacent];
            blank.dxWidth = std::max(minimumCellWidth,blank.dxWidth/2);
            row.cells[adjacent].dxWidth = std::max(minimumCellWidth,row.cells[adjacent].dxWidth-blank.dxWidth);
            changed = row.insert_cell(bodyEdit,index,blank) || changed;
        }
        return changed;
    }
    bool balance_table(ITextRange& range,LONG position,bool heights) {
        LONG equalHeight{};
        if (heights) {
            for (const auto& bounds : table_rows(range,position)) {
                TableRow row;
                if (!row.read(bodyEdit,bounds.cpMin)) continue;
                const auto start = rich_point(range,bounds.cpMin,TA_LEFT|TA_TOP);
                const auto end = rich_point(range,bounds.cpMax,TA_LEFT|TA_TOP);
                const auto right = rich_point(range,bounds.cpMax-2,TA_LEFT|TA_TOP);
                LONG width{};
                for (unsigned i = 0; i < row.row.cCell; ++i) width += row.cells[i].dxWidth;
                if (!start || !end || !right || right->x <= start->x || end->y <= start->y) continue;
                equalHeight = std::max<LONG>(equalHeight,MulDiv(end->y-start->y,
                    width-row.row.dxCellMargin,right->x-start->x));
            }
            if (!equalHeight) return false;
            equalHeight = std::min(equalHeight,maximumRowHeight);
        }
        return change_table(range,position,[&](TableRow& row,const CHARRANGE&) {
            if (heights) {
                row.row.dyHeight = equalHeight;
            } else {
                if (!row.row.cCell) return false;
                LONG width{};
                for (unsigned i = 0; i < row.row.cCell; ++i) width += row.cells[i].dxWidth;
                for (unsigned i = 0; i < row.row.cCell; ++i)
                    row.cells[i].dxWidth = width/row.row.cCell + (static_cast<LONG>(i) < width%row.row.cCell);
            }
            return true;
        });
    }
    bool align_selected_cells(ITextRange& range,const CHARRANGE& selection,CellAlignment align) {
        return change_table(range,selection.cpMin,[&](TableRow& row,const CHARRANGE& bounds) {
            if (selection.cpMin >= bounds.cpMax || selection.cpMax < bounds.cpMin) return false;
            const auto cells = table_cells(range,bounds,row.row.cCell);
            bool changed{};
            for (size_t index = 0; index < cells.size(); ++index) {
                const auto& cell = cells[index];
                const auto selected = selection.cpMin == selection.cpMax ?
                    selection.cpMin >= cell.cpMin && selection.cpMin < cell.cpMax :
                    selection.cpMin < cell.cpMax && selection.cpMax > cell.cpMin;
                if (selected && row.cells[index].nVertAlign != align) {
                    row.cells[index].nVertAlign = static_cast<WORD>(align);
                    changed = true;
                }
            }
            return changed;
        });
    }
    void edit_table() {
        CHARRANGE selection{};
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
        const auto doc = rich_document(bodyEdit);
        ComPtr<ITextRange> range;
        if (!doc || FAILED(doc->Range(0,0,&range))) return;
        const auto bounds = expanded_range(*range.Get(),selection.cpMin,tomRow);
        if (!bounds) return;
        TableRow row;
        if (!row.read(bodyEdit,bounds->cpMin)) return;
        const auto cells = table_cells(*range.Get(),*bounds,row.row.cCell);
        if (cells.size() != row.row.cCell) return;
        const auto current = std::ranges::find_if(cells,[&](const auto& cell) {
            return selection.cpMin >= cell.cpMin && selection.cpMin < cell.cpMax;
        });
        if (current == cells.end()) return;
        const auto column = static_cast<unsigned>(current-cells.begin());
        auto last = column;
        while (last+1 < cells.size() && selection.cpMax > cells[last+1].cpMin) ++last;
        const auto rows = table_rows(*range.Get(),selection.cpMin);
        const auto active = std::ranges::find(rows,bounds->cpMin,&CHARRANGE::cpMin);
        if (active == rows.end()) return;
        const auto rowIndex = static_cast<size_t>(active-rows.begin());
        const bool mergedRow = has_vertical_merge(row);
        const auto edges = cell_edges(row,column);
        const auto group = vertical_group(*range.Get(),rows,{rowIndex,column,*current},edges);
        TableRow other;
        auto nextCell = group.empty() ? std::nullopt :
            vertical_cell(*range.Get(),rows,group.back().row+1,edges,other);
        if (nextCell && (other.cells[nextCell->column].fMergeTop || other.cells[nextCell->column].fMergePrev))
            nextCell.reset();
        const bool oneCell = selection.cpMax <= current->cpMax;
        const bool merge = !mergedRow && last > column && selection.cpMax <= cells.back().cpMax;
        const bool touchesNextRow = rowIndex+1 < rows.size() &&
            other.read(bodyEdit,rows[rowIndex+1].cpMin) && continues_vertical_merge(other);
        const bool mergedTable = std::ranges::any_of(rows,[&](const auto& span) {
            return other.read(bodyEdit,span.cpMin) && has_vertical_merge(other);
        });
        const auto menu = CreatePopupMenu();
        if (!menu) return;
        const auto add = [&](TableCommand action,const wchar_t* label,bool enabled = true,bool checked = false) {
            AppendMenuW(menu,MF_STRING | (enabled ? 0 : MF_GRAYED) | (checked ? MF_CHECKED : 0),
                static_cast<UINT>(action),label);
        };
        add(TableCommand::rowAbove,L"위에 행 삽입",!continues_vertical_merge(row));
        add(TableCommand::rowBelow,L"아래에 행 삽입",!touchesNextRow);
        add(TableCommand::columnLeft,L"왼쪽에 열 삽입",!mergedTable && row.row.cCell < row.cells.size());
        add(TableCommand::columnRight,L"오른쪽에 열 삽입",!mergedTable && row.row.cCell < row.cells.size());
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        add(TableCommand::merge,L"가로로 셀 병합",merge);
        add(TableCommand::split,L"셀을 가로로 2개로 분할",!mergedRow && row.row.cCell < row.cells.size());
        add(TableCommand::mergeBelow,L"아래 셀과 세로로 병합",oneCell && nextCell.has_value());
        add(TableCommand::splitVertical,L"세로 병합 해제",oneCell && group.size() > 1);
        add(TableCommand::equalColumns,L"열 너비 균등하게",!mergedTable);
        add(TableCommand::equalRows,L"행 높이 균등하게",rows.size() > 1);
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        add(TableCommand::alignTop,L"셀 위쪽 정렬",true,oneCell && row.cells[column].nVertAlign == cellTop);
        add(TableCommand::alignMiddle,L"셀 세로 가운데 정렬",true,oneCell && row.cells[column].nVertAlign == cellMiddle);
        add(TableCommand::alignBottom,L"셀 아래쪽 정렬",true,oneCell && row.cells[column].nVertAlign == cellBottom);
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        add(TableCommand::deleteRow,L"행 삭제",!mergedRow);
        add(TableCommand::deleteColumn,L"열 삭제",!mergedTable && row.row.cCell > 1);
        add(TableCommand::deleteTable,L"표 삭제");
        const auto action = static_cast<TableCommand>(formatting_menu(tableButton,menu));
        DestroyMenu(menu);
        if (action == TableCommand{}) return;
        SetFocus(bodyEdit);
        if (FAILED(doc->BeginEditCollection())) return;
        bool changed = false;
        bool mergeMutated = false;
        switch (action) {
        case TableCommand::rowAbove: case TableCommand::rowBelow: {
            const auto start = action == TableCommand::rowAbove ? bounds->cpMin : bounds->cpMax;
            changed = row.insert_row(bodyEdit,start);
            if (changed) SendMessageW(bodyEdit,EM_SETSEL,start+2,start+2);
            break;
        }
        case TableCommand::columnLeft: case TableCommand::columnRight: case TableCommand::deleteColumn:
            changed = edit_table_columns(*range.Get(),*bounds,row,column,action);
            break;
        case TableCommand::merge:
            if (merge) changed = merge_table_cells(*range.Get(),*bounds,row,cells,column,last,&mergeMutated);
            break;
        case TableCommand::mergeBelow:
            if (nextCell && !group.empty()) changed = merge_below(*range.Get(),rows,group.front(),*nextCell,mergeMutated);
            break;
        case TableCommand::splitVertical:
            if (group.size() > 1) changed = split_vertical(*range.Get(),rows,group,mergeMutated);
            break;
        case TableCommand::split: {
            auto next = row.cells[column];
            next.dxWidth = std::max(minimumCellWidth,next.dxWidth/2);
            row.cells[column].dxWidth = std::max(minimumCellWidth,row.cells[column].dxWidth-next.dxWidth);
            changed = row.insert_cell(bodyEdit,column+1,next);
            break;
        }
        case TableCommand::equalColumns: case TableCommand::equalRows:
            changed = balance_table(*range.Get(),selection.cpMin,action == TableCommand::equalRows);
            break;
        case TableCommand::alignTop: case TableCommand::alignMiddle: case TableCommand::alignBottom:
            changed = align_selected_cells(*range.Get(),selection,
                static_cast<CellAlignment>(static_cast<UINT>(action)-static_cast<UINT>(TableCommand::alignTop)));
            break;
        case TableCommand::deleteRow: case TableCommand::deleteTable: {
            const auto target = action == TableCommand::deleteRow ? bounds :
                expanded_range(*range.Get(),selection.cpMin,tomTable);
            long deleted{};
            if (target && SUCCEEDED(range->SetRange(target->cpMin,target->cpMax)) &&
                SUCCEEDED(range->Delete(tomCharacter,0,&deleted))) changed = deleted != 0;
            break;
        }
        }
        doc->EndEditCollection();
        if (changed) mark_dirty(true);
        else if (action == TableCommand::merge || action == TableCommand::mergeBelow ||
                 action == TableCommand::splitVertical) {
            if (mergeMutated) SendMessageW(bodyEdit,EM_UNDO,0,0);
            SendMessageW(bodyEdit,EM_EXSETSEL,0,reinterpret_cast<LPARAM>(&selection));
            SetWindowTextW(status,action == TableCommand::splitVertical ?
                L"세로 병합을 해제하지 못했습니다." : L"셀을 병합하지 못했습니다.");
        }
        update_edit_buttons();
    }
    void add_table() {
        if (in_table()) {
            edit_table();
            return;
        }
        const auto size = ui::choose_table_size(window,tableButton,core.theme());
        if (!size) return;
        insert_table(*size);
    }
    std::vector<CHARRANGE> table_paste_targets(ITextRange& range,LONG position,ui::TableSize size) const {
        const auto active = expanded_range(range,position,tomCell);
        const auto table = expanded_range(range,position,tomTable);
        auto bounds = expanded_range(range,position,tomRow);
        if (!active || !table || !bounds) return {};
        TableRow row;
        if (!row.read(bodyEdit,bounds->cpMin)) return {};
        auto cells = table_cells(range,*bounds,row.row.cCell);
        const auto start = std::ranges::find(cells,active->cpMin,&CHARRANGE::cpMin);
        if (start == cells.end()) return {};
        const auto column = static_cast<size_t>(start-cells.begin());
        std::vector<CHARRANGE> targets;
        targets.reserve(static_cast<size_t>(size.rows)*size.columns);
        for (unsigned y=0; y<size.rows; ++y) {
            if (y) {
                const auto edge = bounds->cpMax;
                if (edge >= table->cpMax) return {};
                bounds = expanded_range(range,edge+2,tomRow);
                if (!bounds || bounds->cpMin != edge || !row.read(bodyEdit,edge)) return {};
                cells = table_cells(range,*bounds,row.row.cCell);
            }
            if (column+size.columns > cells.size()) return {};
            for (size_t x=column; x<column+size.columns; ++x) {
                if (row.cells[x].fMergeTop || row.cells[x].fMergePrev) return {};
                targets.push_back({cells[x].cpMin,cells[x].cpMax-1});
            }
        }
        return targets;
    }
    void paste_table_data() {
        if (html || worker.joinable()) return;
        const auto values = read_clipboard_table(clipboard_text(window,1024*1024));
        if (!values) {
            SetWindowTextW(status,L"행마다 열 수가 같은 표 데이터를 복사하세요.");
            return;
        }
        const ui::TableSize size{static_cast<unsigned>(values->front().size()),static_cast<unsigned>(values->size())};
        const auto doc = rich_document(bodyEdit);
        ComPtr<ITextRange> range;
        if (!doc || FAILED(doc->Range(0,0,&range))) return;
        CHARRANGE selection{};
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
        const bool existing = in_table();
        auto targets = existing ? table_paste_targets(*range.Get(),selection.cpMin,size) : std::vector<CHARRANGE>{};
        if (existing && targets.empty()) {
            SetWindowTextW(status,L"표의 남은 행·열이 부족하거나 붙여넣을 범위에 세로 병합된 셀이 있습니다.");
            return;
        }
        SendMessageW(bodyEdit,EM_STOPGROUPTYPING,0,0);
        if (FAILED(doc->BeginEditCollection())) return;
        if (!existing) {
            try { insert_table(size); }
            catch (...) { doc->EndEditCollection(); throw; }
            CHARRANGE inserted{};
            SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&inserted));
            targets = table_paste_targets(*range.Get(),inserted.cpMin,size);
            if (targets.empty()) {
                doc->EndEditCollection();
                SendMessageW(bodyEdit,EM_UNDO,0,0);
                SetWindowTextW(status,L"붙여넣을 표의 셀을 찾지 못했습니다.");
                return;
            }
        }
        // The first changed cell keeps its position when later cells are edited first.
        for (size_t i=targets.size(); i-- > 0;) {
            SendMessageW(bodyEdit,EM_EXSETSEL,0,reinterpret_cast<LPARAM>(&targets[i]));
            SendMessageW(bodyEdit,EM_REPLACESEL,TRUE,
                reinterpret_cast<LPARAM>((*values)[i/size.columns][i%size.columns].c_str()));
        }
        const auto start = targets.front().cpMin;
        SendMessageW(bodyEdit,EM_SETSEL,start,start);
        SendMessageW(bodyEdit,EM_SCROLLCARET,0,0);
        doc->EndEditCollection();
        mark_dirty(true);
        update_edit_buttons();
    }
    void insert_table(ui::TableSize size) {
        SetFocus(bodyEdit);
        CHARRANGE selection{};
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
        // Insert at the selection start so an existing selection is kept intact.
        selection.cpMax = selection.cpMin;
        SendMessageW(bodyEdit,EM_EXSETSEL,0,reinterpret_cast<LPARAM>(&selection));
        RECT area{};
        SendMessageW(bodyEdit,EM_GETRECT,0,reinterpret_cast<LPARAM>(&area));
        const auto cols = static_cast<BYTE>(size.columns);
        TABLEROWPARMS rows{sizeof(rows),sizeof(TABLECELLPARMS),cols,static_cast<BYTE>(size.rows)};
        rows.cpStartRow = -1;
        rows.nAlignment = PFA_LEFT;
        rows.dxCellMargin = 65;
        rows.fIdentCells = 1;
        TABLECELLPARMS cell{};
        cell.dxWidth = std::clamp<int>(MulDiv(area.right-area.left,1440,paper.dpi())/cols,315,1900);
        cell.dxBrdrLeft = cell.dxBrdrRight = cell.dyBrdrTop = cell.dyBrdrBottom = 15;
        cell.crBrdrLeft = cell.crBrdrRight = cell.crBrdrTop = cell.crBrdrBottom = paper.colors().border;
        cell.crBackPat = static_cast<COLORREF>(tomAutoColor);
        if (FAILED(static_cast<HRESULT>(SendMessageW(bodyEdit,EM_INSERTTABLE,reinterpret_cast<WPARAM>(&rows),
            reinterpret_cast<LPARAM>(&cell))))) throw Error(L"본문에 표를 삽입할 수 없습니다.");
        Microsoft::WRL::ComPtr<IRichEditOle> ole;
        SendMessageW(bodyEdit,EM_GETOLEINTERFACE,0,reinterpret_cast<LPARAM>(ole.GetAddressOf()));
        Microsoft::WRL::ComPtr<ITextDocument> doc;
        Microsoft::WRL::ComPtr<ITextRange> range;
        if (ole && SUCCEEDED(ole.As(&doc)) && SUCCEEDED(doc->Range(selection.cpMin,selection.cpMin,&range))) {
            for (LONG at = selection.cpMin; at <= selection.cpMin+2; ++at) {
                range->SetRange(at,at);
                long value{};
                if (SUCCEEDED(range->GetChar(&value)) && value == 0xfff9) {
                    SendMessageW(bodyEdit,EM_SETSEL,at+2,at+2);
                    break;
                }
            }
        }
        mark_dirty(true);
        update_edit_buttons();
    }
    void add_rule() {
        SetFocus(bodyEdit);
        CHARRANGE selection{};
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
        const auto richDocument = rich_document(bodyEdit);
        ComPtr<ITextRange> geometry;
        std::optional<CHARRANGE> cell;
        if (richDocument && SUCCEEDED(richDocument->Range(0,0,&geometry)))
            cell = expanded_range(*geometry.Get(),selection.cpMin,tomCell);
        if (cell && selection.cpMax >= cell->cpMax)
            SendMessageW(bodyEdit,EM_SETSEL,selection.cpMin,selection.cpMin);
        wchar_t previous[2]{};
        if (selection.cpMin > (cell ? cell->cpMin : 0)) {
            TEXTRANGEW range{{selection.cpMin-1,selection.cpMin},previous};
            SendMessageW(bodyEdit,EM_GETTEXTRANGE,0,reinterpret_cast<LPARAM>(&range));
        }
        if (richDocument) richDocument->BeginEditCollection();
        if (previous[0] && previous[0] != L'\r' && previous[0] != L'\n')
            SendMessageW(bodyEdit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(L"\r"));
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
        const auto inserted = put_rule();
        if (inserted) {
            SendMessageW(bodyEdit,EM_SETSEL,selection.cpMin+1,selection.cpMin+1);
            SendMessageW(bodyEdit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(L"\r"));
        }
        if (richDocument) richDocument->EndEditCollection();
        if (!inserted) throw Error(L"본문에 수평선을 삽입할 수 없습니다.");
        mark_dirty(true);
        update_edit_buttons();
    }
    void add_symbol() {
        struct Category { const wchar_t* name; std::wstring_view symbols; };
        constexpr Category categories[]{
            {L"화살표",L"←↑→↓↔↕⇐⇒↗↘↖↙"},
            {L"수학",L"±×÷≠≈≤≥∞√∑π°"},
            {L"통화",L"₩$€£¥₫₹"},
            {L"구두점",L"·•…–—‘’“”«»※"},
            {L"체크 및 기호",L"✓✔✕☐☑☒★☆◆◇©®™"}
        };
        const auto menu = CreatePopupMenu();
        if (!menu) return;
        std::wstring values;
        for (const auto& category : categories) {
            const auto child = CreatePopupMenu();
            if (!child) continue;
            for (const auto symbol : category.symbols) {
                values += symbol;
                const wchar_t label[]{symbol,0};
                AppendMenuW(child,MF_STRING,values.size(),label);
            }
            if (!AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(child),category.name)) DestroyMenu(child);
        }
        const auto selected = formatting_menu(symbolButton,menu);
        DestroyMenu(menu);
        if (selected && selected <= values.size()) {
            const wchar_t symbol[]{values[selected-1],0};
            SetFocus(bodyEdit);
            SendMessageW(bodyEdit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(symbol));
        }
    }
    void refresh_color_button(bool highlight) {
        const auto button = highlight ? highlightButton : colorButton;
        const auto color = highlight ? lastHighlightColor : lastTextColor;
        const auto description = color == CLR_INVALID ? (highlight ? L"강조 없음" : L"자동") :
            L"#" + rgb_hex(color);
        const auto caption = (highlight ? L"강조색 적용 · " : L"글자색 적용 · ") + description;
        SetWindowTextW(button,caption.c_str());
        ui::update_tooltip(button,caption.c_str());
        ui::set_tool_button_swatch(button,color_argb(color));
    }
    void set_text_color(bool highlight,bool openPalette) {
        auto& color = highlight ? lastHighlightColor : lastTextColor;
        if (openPalette) {
            CHARFORMAT2W format{sizeof(format)};
            SendMessageW(bodyEdit,EM_GETCHARFORMAT,SCF_SELECTION,reinterpret_cast<LPARAM>(&format));
            const auto autoEffect = highlight ? CFE_AUTOBACKCOLOR : CFE_AUTOCOLOR;
            std::optional<COLORREF> current;
            if (format.dwMask & (highlight ? CFM_BACKCOLOR : CFM_COLOR))
                current = (format.dwEffects & autoEffect) ? CLR_INVALID :
                    (highlight ? format.crBackColor : format.crTextColor);
            const auto seed = color != CLR_INVALID ? color : highlight ? RGB(255,255,0) : paper.colors().text;
            const auto choice = choose_document_color(window,highlight ? highlightMenuButton : colorMenuButton,
                core,current,seed,highlight ? L"텍스트 강조 색상" : L"글자 색상",highlight ? L"강조 없음" : L"자동");
            if (!choice) return;
            color = *choice;
            (void)ui::write_setting(colorSettings,highlight ? L"Highlight" : L"Text",color_argb(color));
            refresh_color_button(highlight);
        }
        SetFocus(bodyEdit);
        apply_body_color(bodyEdit,highlight,color);
        mark_dirty(true);
        update_edit_buttons();
    }
    bool familiesLoaded{};
    void load_families() {
        if (familiesLoaded) return;
        const auto dc = GetDC(window);
        if (!dc) return;
        LOGFONTW query{};
        query.lfCharSet = DEFAULT_CHARSET;
        SendMessageW(familyCombo,WM_SETREDRAW,FALSE,0);
        EnumFontFamiliesExW(dc,&query,[](const LOGFONTW* font,const TEXTMETRICW*,DWORD,LPARAM data) -> int {
            auto combo = reinterpret_cast<HWND>(data);
            auto face = reinterpret_cast<LPARAM>(font->lfFaceName);
            if (font->lfFaceName[0] != L'@' && valid_face(font->lfFaceName) &&
                SendMessageW(combo,CB_FINDSTRINGEXACT,static_cast<WPARAM>(-1),face) == CB_ERR)
                SendMessageW(combo,CB_ADDSTRING,0,face);
            return 1;
        },reinterpret_cast<LPARAM>(familyCombo),0);
        ReleaseDC(window,dc);
        SendMessageW(familyCombo,WM_SETREDRAW,TRUE,0);
        familiesLoaded = true;
    }
    void select_font_family() {
        const auto index = SendMessageW(familyCombo,CB_GETCURSEL,0,0);
        CHARFORMAT2W selection{sizeof(selection)};
        if (index == CB_ERR || SendMessageW(familyCombo,CB_GETLBTEXTLEN,index,0) >= LF_FACESIZE ||
            SendMessageW(familyCombo,CB_GETLBTEXT,index,reinterpret_cast<LPARAM>(selection.szFaceName)) == CB_ERR ||
            !valid_face(selection.szFaceName) || !wcscmp(selection.szFaceName,L"글꼴")) return;
        selection.dwMask = CFM_FACE | CFM_CHARSET;
        selection.bCharSet = DEFAULT_CHARSET;
        SetFocus(bodyEdit);
        SendMessageW(bodyEdit,EM_SETCHARFORMAT,SCF_SELECTION,reinterpret_cast<LPARAM>(&selection));
        mark_dirty(true);
        update_edit_buttons();
    }
    void edit_link() {
        const auto rich = rich_document(bodyEdit);
        ComPtr<ITextRange> range;
        ComPtr<ITextRange2> target;
        if (!rich || FAILED(rich->Range(0,0,&range)) || FAILED(range.As(&target))) return;
        const auto original = link_selection(bodyEdit,*target.Get());
        if (!original) {
            MessageBoxW(window,L"한 줄의 텍스트를 선택한 다음 링크를 삽입하세요.",L"링크",MB_OK | MB_ICONINFORMATION);
            return;
        }
        auto initial = original->value;
        if (initial.url.empty()) initial.url = pasted_link_target(initial.label);
        const auto change = choose_link(window,core.theme(),std::move(initial));
        SetFocus(bodyEdit);
        if (!change) return;
        if (!apply_link(*rich.Get(),*target.Get(),*original,*change))
            throw Error(L"본문 링크를 적용하지 못했습니다.");
        LONG end{};
        if (SUCCEEDED(target->GetEnd(&end))) SendMessageW(bodyEdit,EM_SETSEL,end,end);
        mark_dirty(true);
        update_edit_buttons();
    }
    static constexpr int composePadding = ui::space::md, fieldPitch = 30, statusHeight = 31;
    static constexpr int bodyGap = 3, bodyMargin = 5, minimumBodyHeight = 96, minimumQuoteHeight = 72;

    int attachment_room(int width) const {
        return std::max(1,core.px(width-2*composePadding-sendWidth-headingWidth-3*ui::space::xs-2*ui::metrics::toolbarButton));
    }

    int attachment_height(int room,int tileWidth) const {
        const bool scrolling = tiles.size() > static_cast<size_t>(room/tileWidth);
        return ui::mailAttachmentTileHeight +
            (scrolling && core.high_contrast() ? core.dip(GetSystemMetricsForDpi(SM_CYHSCROLL,core.dpi())) : 0);
    }

    int minimum_window_height(int proposedWidth) const {
        RECT frame{};
        AdjustWindowRectExForDpi(&frame,static_cast<DWORD>(GetWindowLongPtrW(window,GWL_STYLE)),FALSE,
            static_cast<DWORD>(GetWindowLongPtrW(window,GWL_EXSTYLE)),core.dpi());
        const int width = core.dip(std::max(1,proposedWidth-static_cast<int>(frame.right-frame.left)));
        const int formattingWidth = core.px(width-composePadding-fixedToolsWidth)-core.px(composePadding);
        const auto toolRows = formatting.rows_for_width(formattingWidth,formattingWidth);
        const auto room = attachment_room(width);
        const int attach = tiles.empty() ? 0 : attachment_height(room,std::min(room,core.px(ui::mailAttachmentTileWidth))) + bodyMargin;
        const int quoteSpace = quote && !html ? minimumQuoteHeight + bodyMargin : 0;
        const int clientHeight = core.px(composePadding + static_cast<int>(toolRows)*ui::metrics::toolbarRow +
            static_cast<int>(fields.size())*fieldPitch + attach + bodyGap + minimumBodyHeight + quoteSpace + bodyMargin + statusHeight);
        const int required = std::max(core.px(470),clientHeight+static_cast<int>(frame.bottom-frame.top)+1);
        MONITORINFO monitor{sizeof(monitor)};
        return GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor)
            ? std::min(required,static_cast<int>(monitor.rcWork.bottom-monitor.rcWork.top)) : required;
    }

    void give_body_room() const {
        if (IsIconic(window) || IsZoomed(window)) return;
        RECT bounds{};
        if (!GetWindowRect(window,&bounds)) return;
        const int width = bounds.right-bounds.left;
        const int height = minimum_window_height(width);
        if (height <= bounds.bottom-bounds.top) return;
        MONITORINFO monitor{sizeof(monitor)};
        const int top = GetMonitorInfoW(MonitorFromRect(&bounds,MONITOR_DEFAULTTONEAREST),&monitor)
            ? std::clamp(bounds.top,monitor.rcWork.top,std::max(monitor.rcWork.top,monitor.rcWork.bottom-height)) : bounds.top;
        SetWindowPos(window,nullptr,bounds.left,top,width,height,SWP_NOZORDER | SWP_NOACTIVATE);
    }

    void layout() {
        if (!status) return;
        RECT area{};
        GetClientRect(window, &area);
        const int width = core.dip(area.right);
        constexpr int pad = composePadding, row = ui::metrics::toolbarRow, button = ui::metrics::toolbarButton;
        const int y = (row - button) / 2;
        const int movableRight = width-pad-fixedToolsWidth;
        const int settingsLeft = width-pad-button;
        ui::place(attachButton,core.rect(settingsLeft-attachWidth,y,settingsLeft,y+button));
        ui::place(composeSettingsButton,core.rect(settingsLeft,y,width-pad,y+button));
        formatting.place(core.rect(pad,y,movableRight,y+button),
            {{{familyCombo,158,{0,1,0,0}},{sizeCombo,60,{0,1,0,0}}},
             {{colorButton,button},{colorMenuButton,18},{highlightButton,button},{highlightMenuButton,18}},
             {{styleButtons[0],button},{styleButtons[1],button},{styleButtons[2],button},{styleButtons[3],button},
              {styleButtons[4],button},{styleButtons[5],button},
              {formatCopyButton,button},{clearFormatButton,button}},
             {{alignmentButtons[0],button},{alignmentButtons[1],button},{alignmentButtons[2],button},
              {bulletsButton,button},{numberingButton,button}},
             {{imageButton,button},{linkButton,button},{tableButton,button},{ruleButton,button},{symbolButton,button},
              {cellBackgroundButton,tableToolsVisible ? button : 0},{cellPaddingButton,tableToolsVisible ? button : 0},
              {imageResizeButton,button}},
             {{outdentButton,button},{indentButton,button},{spacingButton,button},
              {tableBorderButton,tableToolsVisible ? button : 0}},
             {{undoButton,button},{redoButton,button},{searchButton,button}}},
            core.px(pad),core.px(movableRight));
        // Resizing a native editable combo selects its entire edit field.
        if (GetFocus() != fontSize) SendMessageW(fontSize,EM_SETSEL,static_cast<WPARAM>(-1),0);
        int top = static_cast<int>(formatting.rows())*row;
        formattingBand = core.rect(0,0,width,top);
        top += pad;
        constexpr int fieldHeight = 25;
        const int labelLeft = pad + sendWidth + ui::space::xs;
        const int labelRight = labelLeft + headingWidth;
        ui::place(sendButton,core.rect(pad,top,pad+sendWidth,top+2*fieldPitch+fieldHeight));
        const int fieldLeft = labelRight + ui::space::xs;
        std::array<ui::WindowPlacement,2 * std::tuple_size_v<decltype(fields)> + 5> headings{};
        auto* nextHeading = headings.data();
        for (size_t i = 0; i < fields.size(); ++i) {
            if (i == 3) {
                const int available = attachment_room(width);
                const int tileWidth = std::min(core.px(ui::mailAttachmentTileWidth),available);
                const int attachmentHeight = attachment_height(available,tileWidth);
                SendMessageW(attachments,LB_SETCOLUMNWIDTH,tileWidth,0);
                const int show = tiles.empty() ? -1 : 1;
                *nextHeading++ = {attachmentLabel,core.rect(labelLeft,top,labelRight,top+ui::mailAttachmentTileHeight),show};
                const int tools = width-pad-2*button;
                *nextHeading++ = {attachments,core.rect(fieldLeft,top,tools-ui::space::xs,top+attachmentHeight),show};
                *nextHeading++ = {extractButton,core.rect(tools,top,tools+button,top+button),show};
                *nextHeading++ = {removeButton,core.rect(tools+button,top,width-pad,top+button),show};
                if (show > 0) top += attachmentHeight + bodyMargin;
            }
            if (i == 3) *nextHeading++ = {senderButton,core.rect(pad,top,pad+sendWidth,top+fieldHeight)};
            *nextHeading++ = {labels[i],core.rect(labelLeft,top,labelRight,top+fieldHeight)};
            *nextHeading++ = {fields[i],core.rect(fieldLeft,top,width-pad,top+fieldHeight)};
            top += fieldPitch;
        }
        ui::place_windows(headings);
        statusBand = {0,std::max(0L,area.bottom-core.px(statusHeight)),area.right,area.bottom};
        const int bottom = core.dip(statusBand.top);
        const int bodyTop = std::min(top+bodyGap,bottom);
        const int ruleY = core.px((top-fieldPitch+fieldHeight+bodyTop)/2);
        subjectRule = {core.px(pad),ruleY,area.right-core.px(pad),ruleY+core.px(1)};
        const int bodyLimit = std::max(bodyTop,bottom-bodyMargin);
        const int availableHeight = bodyLimit-bodyTop;
        replyBounds = core.rect(pad,bodyTop,width-pad,bodyLimit);
        place_body(true);
        const auto inset = core.px(pad);
        ui::place(status,{inset,statusBand.top+core.px(1),area.right-inset,statusBand.bottom});
        if (availableHeight < minimumBodyHeight + (quote && !html ? minimumQuoteHeight + bodyMargin : 0) &&
            !IsIconic(window) && !IsZoomed(window))
            PostMessageW(window,fitComposeBody,0,0);
        InvalidateRect(window,nullptr,FALSE);
    }
    void place_body(bool force) {
        const int available = replyBounds.bottom-replyBounds.top;
        const int gap = core.px(bodyMargin);
        const bool hasQuote = quote && !html && available >= core.px(minimumBodyHeight+minimumQuoteHeight)+gap;
        // Let RichEdit measure wrapped lines, font changes and inline objects.
        // Leave room for typing and keep the original reachable on long replies.
        const int height = hasQuote ? std::min(available-gap-core.px(minimumQuoteHeight),
            std::max(core.px(18),contentHeight)+core.px(36)) : available;
        if (!force && height == placedHeight) return;
        placedHeight = height;
        RECT bodyArea = replyBounds, quoteArea = replyBounds;
        bodyArea.bottom = bodyArea.top+height;
        quoteArea.top = bodyArea.bottom+(hasQuote ? gap : 0);
        ui::place_windows(std::array{
            ui::WindowPlacement{bodyEdit,bodyArea},
            ui::WindowPlacement{quoteEdit,quoteArea,hasQuote && !(originalView && originalView->rendered()) ? 1 : -1}
        });
        if (originalView) originalView->layout(quoteArea,hasQuote);
        if (!force) InvalidateRect(window,&replyBounds,FALSE);
    }
    void appearance(UINT dpi) {
        if (!core.update_resources(dpi, ui::read_theme(L"FW3 MailClient")) ||
            !paper.update_resources(dpi,ui::Theme::light)) return;
        core.apply_window_theme(window);
        for (const auto item : {attachments,familyCombo,status,suggestions,sizeCombo}) core.set_font(item);
        ui::style_dialog_combo(familyCombo,core);
        ui::style_dialog_combo(sizeCombo,core);
        SendMessageW(familyCombo,CB_SETDROPPEDWIDTH,core.px(275),0);
        for (auto combo : {familyCombo,sizeCombo}) {
            SendMessageW(combo,CB_SETITEMHEIGHT,static_cast<WPARAM>(-1),core.px(ui::metrics::toolbarButton-7));
            SendMessageW(combo,CB_SETMINVISIBLE,14,0);
        }
        SendMessageW(suggestions,LB_SETITEMHEIGHT,0,paper.px(paper.body_text_size() + 7));
        SendMessageW(attachments,LB_SETITEMHEIGHT,0,paper.px(ui::mailAttachmentTileHeight));
        if (const auto dc = GetDC(window)) {
            const auto font = SelectObject(dc,paper.font(ui::Type::strong));
            int textWidth = 0;
            const auto measure = [&](HWND label) {
                const auto caption = text(label);
                SIZE size{};
                if (GetTextExtentPoint32W(dc,caption.c_str(),static_cast<int>(caption.size()),&size))
                    textWidth = std::max(textWidth,static_cast<int>(size.cx));
            };
            for (const auto label : labels) measure(label);
            measure(attachmentLabel);
            headingWidth = std::max(96,core.dip(textWidth)+ui::metrics::commandIcon+2*ui::space::sm+ui::space::xs+2);
            SelectObject(dc,font);
            ReleaseDC(window,dc);
        }
        for (const auto label : labels) paper.set_font(label);
        paper.set_font(attachmentLabel);
        for (const auto field : fields) paper.set_font(field);
        paper.set_font(bodyEdit);
        if (!html && initialBodyFormat.valid()) {
            const auto format = initialBodyFormat.rich_format();
            SendMessageW(bodyEdit,EM_SETCHARFORMAT,SCF_DEFAULT,reinterpret_cast<LPARAM>(&format));
        }
        paper.set_font(quoteEdit);
        SendMessageW(bodyEdit,EM_SETMARGINS,EC_LEFTMARGIN | EC_RIGHTMARGIN,
            MAKELPARAM(paper.px(ui::space::sm),paper.px(ui::space::sm)));
        for (size_t i = 0; i < 3; ++i)
            (void)ui::style_tool_button(labels[i],paper,ui::ToolIcon::addressBook,ui::ToolLabel::flatOutlined);
        paper.set_font(senderButton);
        (void)ui::style_tool_button(senderButton,paper,ui::ToolIcon::mailAccount,ui::ToolLabel::flatOutlined);
        ui::style_dialog_label(labels[3],paper,ui::ToolIcon::edit);
        paper.set_font(sendButton);
        constexpr std::array icons{ui::ToolIcon::mailSend};
        ui::Context sendIcon;
        if (sendIcon.update_resources(MulDiv(paper.dpi(),3,2),paper.theme())) {
            const auto images = ui::make_tool_images(window,sendIcon,icons,ui::metrics::commandIcon);
            if (images) {
                BUTTON_IMAGELIST list{images,{0,paper.px(14),0,paper.px(4)},BUTTON_IMAGELIST_ALIGN_TOP};
                Button_SetImageList(sendButton,&list);
                if (sendImages) ImageList_Destroy(sendImages);
                sendImages = images;
            }
        }
        ui::style_dialog_label(attachmentLabel,paper,ui::ToolIcon::files);
        for (const auto& [item, icon, label] :
             {std::tuple{searchButton,ui::ToolIcon::search,ui::ToolLabel::iconMenu},
              std::tuple{composeSettingsButton,ui::ToolIcon::settings,ui::ToolLabel::iconMenu},
              std::tuple{attachButton,ui::ToolIcon::files,ui::ToolLabel::besideIcon},
              std::tuple{imageButton,ui::ToolIcon::imageInsert,ui::ToolLabel::iconOnly},
              std::tuple{imageResizeButton,ui::ToolIcon::imageResize,ui::ToolLabel::iconOnly},
              std::tuple{linkButton,ui::ToolIcon::hyperlink,ui::ToolLabel::iconOnly},
              std::tuple{outdentButton,ui::ToolIcon::indentDecrease,ui::ToolLabel::iconOnly},
              std::tuple{indentButton,ui::ToolIcon::indentIncrease,ui::ToolLabel::iconOnly},
              std::tuple{spacingButton,ui::ToolIcon::lineSpacing,ui::ToolLabel::iconMenu},
              std::tuple{formatCopyButton,ui::ToolIcon::brush,ui::ToolLabel::iconOnly},
              std::tuple{clearFormatButton,ui::ToolIcon::eraser,ui::ToolLabel::iconOnly},
              std::tuple{colorButton,ui::ToolIcon::textTool,ui::ToolLabel::colorIcon},
              std::tuple{colorMenuButton,ui::ToolIcon::chevronDown,ui::ToolLabel::iconOnly},
              std::tuple{highlightButton,ui::ToolIcon::highlight,ui::ToolLabel::colorIcon},
              std::tuple{highlightMenuButton,ui::ToolIcon::chevronDown,ui::ToolLabel::iconOnly},
              std::tuple{bulletsButton,ui::ToolIcon::bulletList,ui::ToolLabel::iconOnly},
              std::tuple{numberingButton,ui::ToolIcon::numberedList,ui::ToolLabel::iconOnly},
              std::tuple{tableButton,ui::ToolIcon::grid,ui::ToolLabel::iconOnly},
              std::tuple{ruleButton,ui::ToolIcon::horizontalRule,ui::ToolLabel::iconOnly},
              std::tuple{symbolButton,ui::ToolIcon::unicodeSymbol,ui::ToolLabel::iconOnly},
              std::tuple{cellBackgroundButton,ui::ToolIcon::fillBucket,ui::ToolLabel::iconMenu},
              std::tuple{cellPaddingButton,ui::ToolIcon::strokeWidth,ui::ToolLabel::iconMenu},
              std::tuple{tableBorderButton,ui::ToolIcon::grid,ui::ToolLabel::iconMenu},
              std::tuple{undoButton,ui::ToolIcon::restore,ui::ToolLabel::iconOnly},
              std::tuple{redoButton,ui::ToolIcon::redo,ui::ToolLabel::iconOnly},
              std::tuple{removeButton,ui::ToolIcon::remove,ui::ToolLabel::iconOnly},
              std::tuple{extractButton,ui::ToolIcon::saveAs,ui::ToolLabel::iconOnly}})
            (void)ui::style_tool_button(item,core,icon,label);
        constexpr ui::ToolIcon styleIcons[]{ui::ToolIcon::textBold,ui::ToolIcon::textItalic,ui::ToolIcon::textUnderline,
            ui::ToolIcon::textStrikethrough,ui::ToolIcon::textSuperscript,ui::ToolIcon::textSubscript};
        for (size_t i = 0; i < styleButtons.size(); ++i)
            (void)ui::style_tool_button(styleButtons[i],core,styleIcons[i],ui::ToolLabel::iconOnly);
        constexpr ui::ToolIcon alignmentIcons[]{ui::ToolIcon::textAlignLeft,ui::ToolIcon::textAlignCenter,
            ui::ToolIcon::textAlignRight};
        for (size_t i = 0; i < alignmentButtons.size(); ++i)
            (void)ui::style_tool_button(alignmentButtons[i],core,alignmentIcons[i],ui::ToolLabel::iconOnly);
        (void)ui::style_scrollbars(paper,bodyEdit);
        (void)ui::style_scrollbars(paper,quoteEdit);
        (void)ui::style_scrollbars(paper,attachments);
        (void)ui::style_scrollbars(paper,suggestions);
        core.release_previous_fonts();
        paper.release_previous_fonts();
        layout();
    }
    void create() {
        loading = true;
        const auto button = [&](int id,const wchar_t* name,const wchar_t* tooltip = nullptr) {
            auto item = control(window, WC_BUTTONW, name, WS_TABSTOP, id);
            ui::add_tooltip(item,tooltip ? tooltip : name);
            return item;
        };
        sendButton = button(sendMail,L"보내기(&S)",L"보내기 (Ctrl+Enter)");
        senderButton = button(chooseSender,L"계정",L"발신 계정 선택");

        searchButton = button(searchBody,L"본문 찾기 및 바꾸기");
        composeSettingsButton = button(composeSettings,L"메일 작성 설정");
        attachButton = button(attach,L"파일 첨부",L"파일 첨부…");
        imageButton = button(insertImage,L"이미지 삽입");
        imageResizeButton = button(resizeInlineImage,L"선택한 본문 이미지 크기");
        removeButton = button(removeFile,L"첨부 제거");
        extractButton = button(extract,L"첨부 저장");
        undoButton = button(undoEdit,L"실행 취소 (Ctrl+Z)");
        redoButton = button(redoEdit,L"다시 실행 (Ctrl+Y)");
        styleButtons = {button(boldText,L"굵게 (Ctrl+B)"),button(italicText,L"기울임 (Ctrl+I)"),
            button(underlineText,L"밑줄 (Ctrl+U)"),button(strikeText,L"취소선"),
            button(superscriptText,L"위 첨자 (Ctrl+Shift+=)"),button(subscriptText,L"아래 첨자 (Ctrl+=)")};
        alignmentButtons = {button(alignLeft,L"왼쪽 정렬"),button(alignCenter,L"가운데 정렬"),
            button(alignRight,L"오른쪽 정렬")};

        linkButton = button(insertLink,L"링크 삽입 또는 편집 (Ctrl+K)");
        outdentButton = button(decreaseIndent,L"들여쓰기 줄이기");
        indentButton = button(increaseIndent,L"들여쓰기 늘리기");
        spacingButton = button(lineSpacing,L"줄 간격");
        formatCopyButton = button(copyTextFormat,L"글자 서식 복사");
        clearFormatButton = button(clearTextFormat,L"글자 서식 지우기 (Ctrl+Space)");
        colorButton = button(textColor,L"글자 색상");
        highlightButton = button(highlightText,L"텍스트 강조 색상");
        colorMenuButton = button(textColorPalette,L"글자색 선택");
        highlightMenuButton = button(highlightPalette,L"강조색 선택");
        lastTextColor = argb_color(ui::read_setting(colorSettings,L"Text",0));
        lastHighlightColor = argb_color(ui::read_setting(colorSettings,L"Highlight",color_argb(lastHighlightColor)));
        refresh_color_button(false);
        refresh_color_button(true);
        bulletsButton = button(bulletParagraph,L"글머리 기호");
        numberingButton = button(numberedParagraph,L"번호 매기기");
        tableButton = button(insertTable,L"표 삽입");
        cellBackgroundButton = button(cellBackground,L"셀 배경색");
        cellPaddingButton = button(cellPadding,L"표 셀 여백");
        tableBorderButton = button(tableBorder,L"표 테두리");
        ShowWindow(cellBackgroundButton,SW_HIDE);
        ShowWindow(cellPaddingButton,SW_HIDE);
        ShowWindow(tableBorderButton,SW_HIDE);
        ruleButton = button(insertRule,L"수평선 삽입");
        symbolButton = button(insertSymbol,L"유니코드 삽입");
        familyCombo = control(window,WC_COMBOBOXW,L"글꼴",WS_TABSTOP|CBS_DROPDOWNLIST|CBS_SORT|WS_VSCROLL,fontFamily);
        sizeCombo = control(window,WC_COMBOBOXW,L"글자 크기",WS_TABSTOP|CBS_DROPDOWN|WS_VSCROLL,sizeField);
        COMBOBOXINFO info{sizeof(info)};
        if (!GetComboBoxInfo(sizeCombo,&info)) throw Error(L"글자 크기 입력란을 만들 수 없습니다.");
        fontSize = info.hwndItem;
        SetWindowLongPtrW(fontSize,GWL_STYLE,(GetWindowLongPtrW(fontSize,GWL_STYLE)&~LONG_PTR(ES_NOHIDESEL))|ES_NUMBER);
        SendMessageW(sizeCombo,CB_LIMITTEXT,2,0);
        for (auto points : fontPresets)
            SendMessageW(sizeCombo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(std::to_wstring(points).c_str()));
        ui::add_tooltip(familyCombo,L"글꼴");
        ui::add_tooltip(sizeCombo,L"글자 크기 (Ctrl+[ / ], Ctrl+Shift+< / >)");
        SetWindowSubclass(fontSize,font_size_proc,1,0);
        const wchar_t* names[]{L"받는 사람",L"참조",L"숨은 참조",L"제목"};
        for (size_t i = 0; i < fields.size(); ++i) {
            constexpr int pickCommands[]{pickTo,pickCc,pickBcc};
            labels[i] = i < 3 ? button(pickCommands[i],names[i],L"주소록에서 선택")
                              : control(window,WC_STATICW,names[i],SS_NOPREFIX | SS_CENTERIMAGE);
            fields[i] = control(window,MSFTEDIT_CLASS,L"",
                WS_BORDER|WS_TABSTOP|ES_AUTOHSCROLL,to+static_cast<int>(i));
            SendMessageW(fields[i],EM_SETEVENTMASK,0,ENM_CHANGE);
            SendMessageW(fields[i],EM_SETBKGNDCOLOR,0,ui::documentPaper);
            SendMessageW(fields[i],EM_EXLIMITTEXT,0,recipientFieldLimit);
            SendMessageW(fields[i],EM_SETTEXTMODE,(i < 3 ? TM_RICHTEXT : TM_PLAINTEXT) | TM_MULTILEVELUNDO,0);
            if (i < 3) SetWindowSubclass(fields[i],recipients_proc,1,reinterpret_cast<DWORD_PTR>(this));
        }
        bodyEdit = control(window,MSFTEDIT_CLASS,L"",
            WS_TABSTOP | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE |
                ES_AUTOVSCROLL | ES_WANTRETURN | ES_NOHIDESEL,body);
        SetWindowSubclass(bodyEdit,body_proc,1,reinterpret_cast<DWORD_PTR>(this));
        SendMessageW(bodyEdit,EM_SETTEXTMODE,TM_RICHTEXT | TM_MULTILEVELUNDO,0);
        SendMessageW(bodyEdit,EM_SETTARGETDEVICE,0,0);
        SendMessageW(bodyEdit,EM_EXLIMITTEXT,0,wire::limit);
        SendMessageW(bodyEdit,EM_SETEVENTMASK,0,ENM_CHANGE | ENM_SELCHANGE);
        SendMessageW(bodyEdit,EM_SETBKGNDCOLOR,0,ui::documentPaper);
        quoteEdit = control(window,MSFTEDIT_CLASS,L"",
            WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY);
        SendMessageW(quoteEdit,EM_EXLIMITTEXT,0,wire::limit);
        SendMessageW(quoteEdit,EM_SETBKGNDCOLOR,0,ui::documentPaper);
        attachmentLabel = control(window,WC_STATICW,L"첨부 파일",SS_NOPREFIX | SS_CENTERIMAGE);
        attachments = control(window,WC_LISTBOXW,L"첨부 파일",
            WS_TABSTOP | WS_HSCROLL | LBS_MULTICOLUMN | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT |
            LBS_HASSTRINGS | LBS_OWNERDRAWFIXED,files);
        status = control(window,WC_STATICW,L"",SS_NOPREFIX|SS_ENDELLIPSIS|SS_CENTERIMAGE,composeStatus);
        suggestions = control(window,WC_LISTBOXW,L"주소록 추천",
            WS_BORDER | WS_CLIPSIBLINGS | LBS_HASSTRINGS | LBS_OWNERDRAWFIXED | LBS_NOINTEGRALHEIGHT | WS_VSCROLL,
            contactSuggestions);
        ShowWindow(suggestions,SW_HIDE);

        formatting.attach(window,core,formattingSettings);
        DragAcceptFiles(window,TRUE);
        for (const auto edit : {bodyEdit,fields[0],fields[1],fields[2],fields[3]}) {
            ComPtr<FileDropCallback> callback;
            callback.Attach(new FileDropCallback(*this));
            SendMessageW(edit,EM_SETOLECALLBACK,0,reinterpret_cast<LPARAM>(callback.Get()));
        }
        appearance(GetDpiForWindow(window));
        for (const auto field : fields) ui::style_dialog_field(field,paper);
        sheet();
    }
    void set_initial_compose_format(const ComposeFormat& profile) {
        if (!profile.valid()) return;
        const auto format = profile.rich_format();
        const auto wasLoading = std::exchange(loading,true);
        if (!GetWindowTextLengthW(bodyEdit)) {
            initialBodyFormat = profile;
            SendMessageW(bodyEdit,EM_SETCHARFORMAT,SCF_DEFAULT,reinterpret_cast<LPARAM>(&format));
        }
        SendMessageW(bodyEdit,EM_SETSEL,0,0);
        SendMessageW(bodyEdit,EM_SETCHARFORMAT,SCF_SELECTION,reinterpret_cast<LPARAM>(&format));
        loading = wasLoading;
        update_edit_buttons();
    }
    std::optional<ComposeFormat> current_compose_format() const {
        CHARFORMAT2W current{sizeof(current)};
        SendMessageW(bodyEdit,EM_GETCHARFORMAT,SCF_SELECTION,reinterpret_cast<LPARAM>(&current));
        constexpr DWORD required = CFM_FACE | CFM_SIZE | CFM_COLOR;
        if ((current.dwMask & required) != required) return {};
        ComposeFormat profile;
        wcscpy_s(profile.face,current.szFaceName);
        profile.height = MulDiv(current.yHeight,1,20)*20;
        profile.color = current.dwEffects & CFE_AUTOCOLOR ? CLR_INVALID : current.crTextColor;
        profile.charset = current.bCharSet;
        profile.pitch = current.bPitchAndFamily;
        return profile.valid() ? std::optional(profile) : std::nullopt;
    }
    static std::optional<SpellingIssue> spelling_issue(HWND field,ISpellChecker& checker,LONG start = 0,LONG end = LONG_MAX) {
        const auto doc = rich_document(field);
        ComPtr<ITextRange> full;
        if (!doc || FAILED(doc->Range(0,LONG_MAX,&full))) return {};
        BSTR raw{};
        if (FAILED(full->GetText(&raw))) return {};
        const std::unique_ptr<wchar_t,decltype(&SysFreeString)> owned(raw,SysFreeString);
        return next_spelling_issue(std::wstring(raw ? raw : L"",SysStringLen(raw)),checker,start,end);
    }
    std::optional<SpellingIssue> source_spelling_issue(ISpellChecker& checker) const {
        const auto source = text(bodyEdit);
        if (source.empty()) return {};
        return next_spelling_issue(from_utf8(command(cli,store,{L"document-html-text"},wire::limit,to_utf8(source))),
            checker,0,LONG_MAX);
    }
    void select_spelling_issue(HWND field,const SpellingIssue& issue) {
        spellingField = field;
        SetFocus(field);
        SendMessageW(field,EM_SETSEL,issue.start,issue.end);
        SendMessageW(field,EM_SCROLLCARET,0,0);
    }
    void check_spelling() {
        std::wstring language;
        const auto checker = compose_spell_checker(language);
        if (!checker) {
            SetWindowTextW(status,L"Windows 맞춤법 사전을 사용할 수 없습니다.");
            return;
        }
        const auto subjectEdit = fields.back();
        if (html) {
            auto issue = spelling_issue(subjectEdit,*checker.Get());
            if (issue) select_spelling_issue(subjectEdit,*issue);
            else issue = source_spelling_issue(*checker.Get());
            const auto notice = issue ? L"맞춤법 검사 (" + language + L") · " + issue->word :
                L"맞춤법 검사에서 오류를 찾지 못했습니다. (" + language + L")";
            SetWindowTextW(status,notice.c_str());
            return;
        }
        const auto first = spellingField == bodyEdit ? bodyEdit : subjectEdit;
        const auto second = first == subjectEdit ? bodyEdit : subjectEdit;
        CHARRANGE selection{};
        if (spellingField == first)
            SendMessageW(first,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
        HWND field = first;
        auto issue = spelling_issue(first,*checker.Get(),selection.cpMax);
        if (!issue) {
            field = second;
            issue = spelling_issue(second,*checker.Get());
        }
        if (!issue && selection.cpMax) {
            field = first;
            issue = spelling_issue(first,*checker.Get(),0,selection.cpMax);
        }
        if (!issue) {
            SetWindowTextW(status,(L"맞춤법 검사에서 오류를 찾지 못했습니다. (" + language + L")").c_str());
            return;
        }
        select_spelling_issue(field,*issue);
        const auto description = L"맞춤법 검사 (" + language + L") · " + issue->word;
        SetWindowTextW(status,description.c_str());

        std::vector<std::wstring> corrections;
        if (issue->action == CORRECTIVE_ACTION_REPLACE) corrections.push_back(issue->replacement);
        if (issue->action == CORRECTIVE_ACTION_DELETE) corrections.emplace_back();
        if (issue->action == CORRECTIVE_ACTION_GET_SUGGESTIONS) {
            ComPtr<IEnumString> alternatives;
            if (SUCCEEDED(checker->Suggest(issue->word.c_str(),&alternatives)) && alternatives) {
                LPWSTR value{};
                while (corrections.size() < 8 && alternatives->Next(1,&value,nullptr) == S_OK) {
                    const std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> owned(value,CoTaskMemFree);
                    if (value && *value) corrections.emplace_back(value);
                }
            }
        }
        if (corrections.empty()) return;
        const auto menu = CreatePopupMenu();
        if (!menu) return;
        for (size_t i=0; i<corrections.size(); ++i)
            AppendMenuW(menu,MF_STRING,i+1,corrections[i].empty() ? L"선택된 단어 삭제" : corrections[i].c_str());
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING,9,L"건너뛰기");
        const auto command = formatting_menu(composeSettingsButton,menu);
        DestroyMenu(menu);
        if (!command || command > corrections.size() || worker.joinable()) return;
        const auto doc = rich_document(field);
        ComPtr<ITextRange> selected;
        ComPtr<ITextRange2> visible;
        BSTR value{};
        if (!doc || FAILED(doc->Range(issue->start,issue->end,&selected)) ||
            FAILED(selected.As(&visible)) || FAILED(visible->GetText2(tomNoHidden,&value))) return;
        const std::unique_ptr<wchar_t,decltype(&SysFreeString)> owned(value,SysFreeString);
        if (std::wstring_view(value ? value : L"",SysStringLen(value)) != issue->word) return;
        SendMessageW(field,EM_SETSEL,issue->start,issue->end);
        SendMessageW(field,EM_STOPGROUPTYPING,0,0);
        SendMessageW(field,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(corrections[command-1].c_str()));
    }
    void compose_settings_menu() {
        const auto menu = CreatePopupMenu();
        if (!menu) return;
        AppendMenuW(menu,MF_STRING,saveDraft,L"초안 저장\tCtrl+S");
        AppendMenuW(menu,MF_STRING,format,html ? L"본문 편집으로 전환" : L"HTML 원본 편집");
        const auto signature = read_signature();
        AppendMenuW(menu,MF_STRING | (html || signature.body.find_first_not_of(L" \t\r\n") == std::wstring::npos ?
            MF_GRAYED : 0),insertSignature,L"서명 삽입");
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        const auto current = html ? std::nullopt : current_compose_format();
        AppendMenuW(menu,MF_STRING | (current ? 0 : MF_GRAYED),rememberComposeFormat,L"새 메일 기본 서식으로 저장");
        AppendMenuW(menu,MF_STRING | (current ? 0 : MF_GRAYED),rememberReplyFormat,L"회신·전달 기본 서식으로 저장");
        AppendMenuW(menu,MF_STRING | (saved_compose_format().valid() ? 0 : MF_GRAYED),
            resetComposeFormat,L"새 메일 기본 서식 초기화");
        AppendMenuW(menu,MF_STRING | (saved_compose_format(true).valid() ? 0 : MF_GRAYED),
            resetReplyFormat,L"회신·전달 기본 서식 초기화");
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING,checkSpelling,L"맞춤법 검사…");
        AppendMenuW(menu,MF_STRING,spellingOptions,L"맞춤법 옵션…");
        if (draftConflict) AppendMenuW(menu,MF_STRING,recoverDraft,L"충돌 내용을 새 초안에 저장");
        const auto selected = formatting_menu(composeSettingsButton,menu);
        DestroyMenu(menu);
        if (!selected) return;
        if (selected == saveDraft || selected == format) {
            click(selected,0);
            return;
        }
        if (selected == insertSignature) {
            SetFocus(bodyEdit);
            SendMessageW(bodyEdit,EM_STOPGROUPTYPING,0,0);
            SendMessageW(bodyEdit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(signature.body.c_str()));
            return;
        }
        if (selected == checkSpelling) {
            check_spelling();
            return;
        }
        if (selected == spellingOptions) {
            click(spellingOptions,0);
            return;
        }
        if (selected == recoverDraft) {
            click(recoverDraft,0);
            return;
        }
        const bool remember = selected == rememberComposeFormat || selected == rememberReplyFormat;
        const bool reply = selected == rememberReplyFormat || selected == resetReplyFormat;
        const auto value = remember && current ? *current : ComposeFormat{};
        if (!write_compose_format(reply,value))
            throw Error(L"기본 글자 서식을 저장하지 못했습니다.");
        const std::wstring notice = std::wstring(reply ? L"회신·전달" : L"새 메일") +
            (remember ? L" 기본 서식을 저장했습니다." : L" 기본 서식을 초기화했습니다.");
        SetWindowTextW(status,notice.c_str());
        SetFocus(bodyEdit);
    }
    void show_body_search(bool replace) {
        if (!findDialog.show(window,replace)) throw Error(L"본문 검색 창을 열 수 없습니다.");
    }
    void body_search_menu() {
        const auto menu = CreatePopupMenu();
        if (!menu) return;
        AppendMenuW(menu,MF_STRING,findBody,L"찾기\tCtrl+F");
        AppendMenuW(menu,MF_STRING,replaceBody,L"바꾸기\tCtrl+H");
        const auto command = formatting_menu(searchButton,menu);
        DestroyMenu(menu);
        if (command) show_body_search(command == replaceBody);
    }
    std::optional<CHARRANGE> find_body_text(const wchar_t* query,DWORD flags,LONG first,LONG last) const {
        if (first == last) return {};
        FINDTEXTEXW match{{first,last},query,{}};
        if (SendMessageW(bodyEdit,EM_FINDTEXTEXW,FR_DOWN | (flags & (FR_MATCHCASE | FR_WHOLEWORD)),
                         reinterpret_cast<LPARAM>(&match)) < 0 || match.chrgText.cpMax <= match.chrgText.cpMin) return {};
        return match.chrgText;
    }
    void body_search(const FINDREPLACEW& request) {
        const auto query = request.lpstrFindWhat;
        if (!query || !*query || std::wstring_view(query).find_first_of(L"\ufffc\ufff9\ufffb") != std::wstring_view::npos)
            return;
        const auto flags = request.Flags;
        const bool replacing = (flags & (FR_REPLACE | FR_REPLACEALL)) != 0;
        if (replacing && worker.joinable() && !autoSaving) {
            SetWindowTextW(status,L"현재 작업이 끝난 뒤 다시 바꾸세요.");
            return;
        }
        frame_image({});
        if (flags & FR_REPLACEALL) {
            const auto doc = rich_document(bodyEdit);
            if (!doc || FAILED(doc->BeginEditCollection())) return;
            SendMessageW(bodyEdit,EM_STOPGROUPTYPING,0,0);
            SendMessageW(bodyEdit,WM_SETREDRAW,FALSE,0);
            loading = true;
            LONG start = 0;
            size_t count = 0;
            while (const auto match = find_body_text(query,flags,start,-1)) {
                SendMessageW(bodyEdit,EM_EXSETSEL,0,reinterpret_cast<LPARAM>(&*match));
                SendMessageW(bodyEdit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(request.lpstrReplaceWith));
                CHARRANGE after{};
                SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&after));
                if (after.cpMax < match->cpMin ||
                    (after.cpMax == match->cpMin && GetWindowLongPtrW(bodyEdit,GWL_STYLE) & ES_READONLY)) break;
                start = after.cpMax;
                ++count;
            }
            loading = false;
            doc->EndEditCollection();
            SendMessageW(bodyEdit,WM_SETREDRAW,TRUE,0);
            RedrawWindow(bodyEdit,nullptr,nullptr,RDW_INVALIDATE | RDW_FRAME);
            if (count) mark_dirty(true);
            update_edit_buttons();
            SetWindowTextW(status,count ? (std::to_wstring(count)+L"개를 바꿨습니다.").c_str() : L"찾는 내용이 없습니다.");
            return;
        }
        CHARRANGE selection{};
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
        if (flags & FR_REPLACE) {
            const auto match = find_body_text(query,flags,selection.cpMin,selection.cpMax);
            if (match && match->cpMin == selection.cpMin && match->cpMax == selection.cpMax) {
                SendMessageW(bodyEdit,EM_STOPGROUPTYPING,0,0);
                SendMessageW(bodyEdit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(request.lpstrReplaceWith));
                SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
            }
        }
        auto match = find_body_text(query,flags,selection.cpMax,-1);
        if (!match && selection.cpMax) match = find_body_text(query,flags,0,selection.cpMax);
        if (match) {
            SendMessageW(bodyEdit,EM_EXSETSEL,0,reinterpret_cast<LPARAM>(&*match));
            SendMessageW(bodyEdit,EM_SCROLLCARET,0,0);
        }
        SetWindowTextW(status,match ? L"" : L"찾는 내용이 없습니다.");
    }
    void insert_default_signature(const Signature& signature) {
        const bool reply = mode == L"reply" || mode == L"all" || mode == L"forward";
        if (!(mode == L"new" ? signature.newMail : reply && signature.replies) ||
            signature.body.find_first_not_of(L" \t\r\n") == std::wstring::npos) return;
        auto value = L"\r\n\r\n" + signature.body;
        if (reply && !quote && !text(bodyEdit).starts_with(L'\r')) value += L"\r\n\r\n";
        loading = true;
        SendMessageW(bodyEdit,EM_SETSEL,0,0);
        SendMessageW(bodyEdit,EM_REPLACESEL,FALSE,reinterpret_cast<LPARAM>(value.c_str()));
        SendMessageW(bodyEdit,EM_SETSEL,0,0);
        loading = false;
        bodyChanged = true;
    }
    void open_existing() {
        if (mode == L"new") {
            set_initial_compose_format(read_compose_format());
            insert_default_signature(read_signature());
            return;
        }
        opening = true;
        worker = std::jthread([this] {
            try {
                const auto& source = sourceStore.empty() ? store : sourceStore;
                savedDocument = load_mail(cli,source,id,mode);
                if (mode == L"edit") {
                    const auto state = read_delivery_state(cli,store,id);
                    if (state == DeliveryState::pending || state == DeliveryState::acknowledged)
                        receivedDeliveryState = state;
                }
                if (!replyExcerpt.empty()) keep_reply_excerpt(*savedDocument,replyExcerpt);
                if (mode == L"reply" || mode == L"all" || mode == L"forward")
                    prepare_original_quote(*savedDocument);
                openedImages = load_body_images(cli,source,id,*savedDocument);
            }
            catch (const Error& e) { failure=e.message; }
            catch (const std::exception& e) { failure=from_utf8(e.what()); }
            PostMessageW(window,finished,0,0);
        });
        SetWindowTextW(status,L"메일을 여는 중…");
        update();
    }
    bool validate_recipients() {
        bool hasRecipient = false;
        constexpr const wchar_t* errors[]{L"받는 사람의 메일 주소를 확인하세요.",
            L"참조의 메일 주소를 확인하세요.",L"숨은 참조의 메일 주소를 확인하세요."};
        for (size_t i = 0; i < std::size(errors); ++i) {
            const auto value = text(fields[i]);
            const auto invalid = fw3::mail::visit_recipients(std::wstring_view(value),
                [&](std::wstring_view,std::wstring_view) { hasRecipient = true; });
            if (!invalid) continue;
            hide_suggestions();
            SetFocus(fields[i]);
            SendMessageW(fields[i],EM_SETSEL,invalid->first,invalid->last);
            SendMessageW(fields[i],EM_SCROLLCARET,0,0);
            SetWindowTextW(status,errors[i]);
            return false;
        }
        if (hasRecipient) return true;
        SetFocus(fields[0]);
        SetWindowTextW(status,L"받는 사람을 한 명 이상 입력하세요.");
        return false;
    }
    void update_sender_caption() {
        const auto address = from_utf8(document.from);
        ui::update_tooltip(senderButton,address.empty() ? L"발신 계정 선택" : address.c_str());
    }
    void choose_sender() {
        const auto accounts = sender_accounts(cli);
        if (accounts.addresses.empty()) {
            SetWindowTextW(status,L"MailClient에서 발신 계정을 먼저 연결하세요.");
            return;
        }
        const auto menu = CreatePopupMenu();
        if (!menu) return;
        const auto& active = document.from.empty() ? accounts.preferred : document.from;
        for (size_t i=0; i<accounts.addresses.size(); ++i) {
            const auto& account = accounts.addresses[i];
            auto label = from_utf8(account);
            for (size_t pos=0; (pos=label.find(L'&',pos)) != label.npos; pos+=2) label.insert(pos,1,L'&');
            if (account == accounts.preferred) label += L" (기본)";
            AppendMenuW(menu,MF_STRING | (account == active ? MF_CHECKED : 0),i+1,label.c_str());
        }
        const auto selected = formatting_menu(senderButton,menu);
        DestroyMenu(menu);
        if (selected && selected <= accounts.addresses.size() && document.from != accounts.addresses[selected-1]) {
            document.from = accounts.addresses[selected-1];
            update_sender_caption();
            mark_dirty();
            layout();
        }
    }
    void persist(bool sendAfter,bool closeAfter = false,bool automatic = false,bool recover = false) {
        if (worker.joinable() || deliveryState != DeliveryState::draft) return;
        if (draftConflict && !recover) {
            SetWindowTextW(status,L"다른 창에서 초안이 변경되었습니다. 옵션에서 새 초안에 저장할 수 있습니다.");
            return;
        }
        if (sendAfter && !validate_recipients()) return;
        const bool needsSave = mode != L"edit" || dirty;
        if (!needsSave && !sendAfter) return;
        keep_body();
        std::string* values[]{&document.to,&document.cc,&document.bcc,&document.subject};
        for (size_t i = 0; i < fields.size(); ++i) *values[i] = to_utf8(text(fields[i]));
        std::string sender;
        if (sendAfter) {
            const auto accounts = sender_accounts(cli);
            sender = document.from.empty() ? accounts.preferred : document.from;
            if (sender.empty() || std::ranges::find(accounts.addresses,sender) == accounts.addresses.end()) {
                SetWindowTextW(status,accounts.addresses.empty() ? L"MailClient에서 발신 계정을 먼저 연결하세요." : L"보낸 사람에서 발신 계정을 선택하세요.");
                SetFocus(senderButton);
                return;
            }
            auto prompt = send_confirmation(document,html ? std::wstring{} : visible_body_text(bodyEdit));
            prompt += L"\r\n보낸 사람  " + from_utf8(sender);
            HWND spellingTarget = fields.back();
            std::optional<SpellingIssue> issue;
            if (check_spelling_before_send()) {
                std::wstring language;
                const auto checker = compose_spell_checker(language);
                if (!checker) {
                    prompt = L"Windows 맞춤법 사전을 사용할 수 없습니다.\r\n\r\n" + prompt;
                } else {
                    try {
                        issue = spelling_issue(spellingTarget,*checker.Get());
                        if (!issue) {
                            spellingTarget = html ? nullptr : bodyEdit;
                            issue = html ? source_spelling_issue(*checker.Get()) :
                                spelling_issue(spellingTarget,*checker.Get());
                        }
                        if (issue)
                            prompt = L"맞춤법 확인이 필요한 단어 (" + language + L") · " + issue->word +
                                (spellingTarget ? L"\r\n검토하려면 ‘아니요’를 선택하세요.\r\n\r\n" :
                                    L"\r\n‘아니요’를 선택하면 작성창으로 돌아갑니다.\r\n\r\n") + prompt;
                    } catch (const Error& e) {
                        prompt = e.message + L"\r\n\r\n" + prompt;
                    }
                }
            }
            if (MessageBoxW(window,prompt.c_str(),windowTitle,MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES) {
                if (issue && spellingTarget) select_spelling_issue(spellingTarget,*issue);
                return;
            }
        }
        auto payload = document;
        if (automatic) {
            savingAttachmentOrder.clear();
            savingAttachmentOrder.reserve(payload.attachments.size());
            savingAttachmentNames.clear();
            for (const auto& part : payload.attachments) {
                if (part.index == wire::newInlineImage || !part.contentId.empty())
                    savingAttachmentOrder.push_back(std::nullopt);
                else {
                    savingAttachmentOrder.push_back(savingAttachmentNames.size());
                    savingAttachmentNames.push_back(attachment_name(part));
                }
            }
            removedWhileSaving.assign(savingAttachmentNames.size(),false);
        }
        if (sendAfter) payload.from = sender;
        if (plainEdited && !htmlEdited) payload.html.clear();
        if (htmlEdited && !plainEdited && !payload.html.empty()) payload.text.clear();
        failure.clear();
        completedId.clear();
        savedDocument.reset();
        sending = sendAfter;
        sent = false;
        receivedDeliveryState = DeliveryState::draft;
        worker = std::jthread([this, needsSave, sendAfter, closeAfter, saveMode=recover ? L"recover" : mode,
                              sender=std::move(sender),payload=std::move(payload)] {
            auto draftId = id;
            bool attempted = false;
            try {
                auto revision = payload.revision;
                if (needsSave) {
                    const auto bytes = wire::encode(payload);
                    std::vector<std::wstring> args{L"document-save",id,saveMode};
                    if (!closeAfter) args.push_back(L"--document");
                    if (!sourceStore.empty()) args.insert(args.end(),{L"--source-store",sourceStore.native()});
                    if (!closeAfter) {
                        const auto response = command(cli,store,args,wire::limit+32,bytes);
                        const auto end = response.find('\n');
                        const auto savedId = std::string_view(response).substr(0,end);
                        if (end == response.npos || savedId.empty() || savedId.find_first_not_of("0123456789") != savedId.npos)
                            throw Error(L"저장된 메일 ID를 받지 못했습니다.");
                        savedDocument = wire::decode(std::string_view(response).substr(end+1),true,true);
                        draftId = completedId = from_utf8(savedId);
                        revision = savedDocument->revision;
                    } else {
                        auto value = command(cli,store,args,64,bytes);
                        if (const auto end = value.find_first_of("\r\n"); end != value.npos) value.resize(end);
                        if (value.empty() || value.find_first_not_of("0123456789") != value.npos)
                            throw Error(L"저장된 메일 ID를 받지 못했습니다.");
                        completedId = from_utf8(value);
                    }
                }
                if (sendAfter) {
                    attempted = true;
                    (void)command(cli,store,{L"send",draftId,from_utf8(sender),L"--revision",from_utf8(revision)},64);
                    sent = true;
                }
            } catch (const Error& e) { failure=e.message; }
            catch (const std::exception& e) { failure=from_utf8(e.what()); }
            if (attempted && !sent) {
                receivedDeliveryState = read_delivery_state(cli,store,draftId);
                sent = receivedDeliveryState == DeliveryState::sent;
                if (receivedDeliveryState != DeliveryState::draft && !sent) completedId = draftId;
            }
            if (sendAfter && !sent && !savedDocument && !completedId.empty()) {
                try { savedDocument = load_mail(cli,store,completedId,L"edit"); }
                catch (const std::exception&) {}
            }
            PostMessageW(window,finished,0,0);
        });
        closingAfterSave = closeAfter;
        autoSaving = automatic;
        editedWhileSaving = false;
        SetWindowTextW(status,sending ? L"메일을 보내는 중…" : L"초안을 저장하는 중…");
        update();
    }
    void auto_save() {
        if (!dirty || draftConflict) {
            KillTimer(window,draftTimer);
            return;
        }
        if (worker.joinable() || sendRequested || !IsWindowEnabled(window) || imageDrag || tableResize) return;
        const auto focus = GetFocus();
        if (const auto ime = ImmGetContext(focus)) {
            const bool composing = ImmGetCompositionStringW(ime,GCS_COMPSTR,nullptr,0) > 0;
            ImmReleaseContext(focus,ime);
            if (composing) return;
        }
        try { persist(false,false,true); }
        catch (const std::exception&) { SetWindowTextW(status,L"초안을 자동 저장하지 못했습니다."); }
    }
    void offer_conflict_recovery() {
        if (MessageBoxW(window,L"다른 창에서 이 초안이 변경되었습니다.\r\n현재 작성 내용을 새 초안으로 저장할까요?",
                        windowTitle,MB_YESNO | MB_DEFBUTTON1 | MB_ICONQUESTION) != IDYES) return;
        persist(false,false,true,true);
        manualDraftSave = autoSaving;
    }
    void save_draft_now() {
        if (worker.joinable()) {
            if (autoSaving) draftSaveRequested = true;
            return;
        }
        if (draftConflict) {
            offer_conflict_recovery();
            return;
        }
        if (mode == L"edit" && !dirty) {
            SetWindowTextW(status,L"초안에 저장했습니다.");
            return;
        }
        persist(false,false,true);
        manualDraftSave = autoSaving;
    }
    void request_send() {
        if (closeRequested || !IsWindowEnabled(window)) return;
        if (deliveryState != DeliveryState::draft) {
            open_delivery_review();
            return;
        }
        if (autoSaving) {
            if (sendRequested) return;
            sendRequested = true;
            ui::set_tool_button_enabled(sendButton,false);
            SetWindowTextW(status,L"초안 저장이 끝나면 전송을 확인합니다.");
            return;
        }
        if (worker.joinable()) return;
        if (std::exchange(sendRequested,false)) update();
        if (draftConflict) {
            offer_conflict_recovery();
            return;
        }
        persist(true);
    }
    void show_delivery_review() {
        SetWindowTextW(sendButton,L"발송 확인");
        ui::update_tooltip(sendButton,L"MailClient에서 발송 확인 (Ctrl+Enter)");
        SetWindowTextW(status,deliveryState == DeliveryState::acknowledged ?
            L"발송 완료 · MailClient에서 보낸 편지함 복구" : L"발송 확인 대기 · MailClient에서 확인");
        hide_suggestions();
        layout();
        update();
    }
    void open_delivery_review() {
        std::wstring prompt = deliveryState == DeliveryState::acknowledged ?
            L"서버가 메일을 받았습니다. MailClient에서 보낸 편지함을 복구할 수 있습니다." :
            L"이 메일의 발송 결과를 확인해야 합니다. MailClient에서 보낸 편지함을 확인할 수 있습니다.";
        prompt += L"\r\n\r\nMailClient에서 이 초안을 여시겠습니까?";
        if (MessageBoxW(window,prompt.c_str(),L"메일 발송 확인",MB_YESNO | MB_DEFBUTTON2 | MB_ICONINFORMATION) != IDYES)
            return;
        std::vector<std::wstring> args;
        if (!store.empty()) args = {L"--store",store.native()};
        args.insert(args.end(),{L"--draft",id});
        if (!fw3::app::launch(fw3::cli::companion(fw3::cli::mailWindow),args))
            throw Error(L"MailClient를 열지 못했습니다. 초안 폴더에서 이 메일을 확인하세요.");
        DestroyWindow(window);
    }
    bool merge_saved_attachments() {
        bool matched = true;
        if (std::ranges::any_of(removedWhileSaving,[](bool removed) { return removed; })) {
            std::vector<std::wstring> names;
            for (const auto& part : savedDocument->attachments)
                if (part.contentId.empty()) names.push_back(attachment_name(part));
            matched = names == savingAttachmentNames;
            if (matched) {
                size_t regular{};
                std::erase_if(savedDocument->attachments,[&](const auto& part) {
                    return part.contentId.empty() && removedWhileSaving[regular++];
                });
            }
        }
        // The remaining snapshot parts occupy the prefix. Later additions still use local paths.
        for (auto i = savingAttachmentOrder.size(); i < document.attachments.size(); ++i)
            savedDocument->attachments.push_back(std::move(document.attachments[i]));
        document.attachments = std::move(savedDocument->attachments);
        return matched;
    }
    void completed() {
        worker.join();
        if (failure.starts_with(L"FW3_DRAFT_CONFLICT:")) {
            const bool closing = closeRequested || closingAfterSave;
            const bool interactive = manualDraftSave || draftSaveRequested || sending || sendRequested;
            draftConflict = true;
            autoSaving = manualDraftSave = draftSaveRequested = editedWhileSaving = closeRequested =
                closingAfterSave = sendRequested = false;
            KillTimer(window,draftTimer);
            SetWindowTextW(status,L"다른 창에서 초안이 변경되었습니다. Ctrl+S로 새 초안에 저장할 수 있습니다.");
            update();
            if (closing) PostMessageW(window,WM_CLOSE,0,0);
            else if (interactive) offer_conflict_recovery();
            return;
        }
        if (std::exchange(autoSaving,false)) {
            const bool manual = std::exchange(manualDraftSave,false);
            const bool requested = std::exchange(draftSaveRequested,false);
            const bool newerEdits = std::exchange(editedWhileSaving,false);
            const bool saved = savedDocument && !completedId.empty();
            bool attachmentsMatched = true;
            if (saved) {
                draftConflict = false;
                id = completedId;
                mode = L"edit";
                sourceStore.clear();
                if (newerEdits) {
                    document.date = std::move(savedDocument->date);
                    document.revision = std::move(savedDocument->revision);
                    attachmentsMatched = merge_saved_attachments();
                } else {
                    document = std::move(*savedDocument);
                    dirty = plainEdited = htmlEdited = sourceChanged = false;
                }
                savedDocument.reset();
                rebuild_attachments();
                if (dirty) SetWindowTextW(status,L"초안 저장 이후 변경 사항이 있습니다.");
                else {
                    SetWindowTextW(status,manual || requested ? L"초안에 저장했습니다." : L"초안에 자동 저장했습니다.");
                    KillTimer(window,draftTimer);
                }
            } else {
                SetWindowTextW(status,manual ? L"초안을 저장하지 못했습니다." : L"초안을 자동 저장하지 못했습니다.");
                update();
            }
            if (!attachmentsMatched) {
                sendRequested = false;
                update();
                SetWindowTextW(status,L"저장 중 첨부 구성이 바뀌었습니다. 목록에서 제거할 파일을 다시 선택하세요.");
            }
            if (attachmentsMatched && requested && ((saved && dirty) || (!saved && !manual))) {
                save_draft_now();
                if (autoSaving) return;
            }
            if (std::exchange(closeRequested,false)) PostMessageW(window,WM_CLOSE,0,0);
            else {
                if (sendRequested) PostMessageW(window,confirmPendingSend,0,0);
                if (manual && !saved && !failure.empty()) throw Error(failure);
            }
            return;
        }
        if (std::exchange(closingAfterSave,false) && !completedId.empty() && failure.empty()) {
            dirty = false;
            DestroyWindow(window);
            return;
        }
        if (preparingBody) {
            preparingBody = false;
            update();
            if (!failure.empty()) {

                SetWindowTextW(status,L"HTML 원본을 유지했습니다.");
                throw Error(failure);
            }
            document.text = std::move(preparedText);
            sourceChanged = false;
            display_format(false);
            SetWindowTextW(status,L"");
            return;
        }
        if (insertingImage) {
            finish_image_insert();
            return;
        }
        if (opening) {
            opening = false;
            if (!savedDocument) {
                MessageBoxW(window,failure.c_str(),windowTitle,MB_OK | MB_ICONERROR);
                DestroyWindow(window);
                return;
            }
            document = std::move(*savedDocument);
            bodyImages = std::move(openedImages);
            savedDocument.reset();
            deliveryState = receivedDeliveryState;
            sheet();
            if (mode == L"reply" || mode == L"all" || mode == L"forward") insert_default_signature(read_signature());
            SetWindowTextW(status,L"");
            SetFocus(mode == L"reply" || mode == L"all" ? bodyEdit : fields[0]);
            if (mode == L"reply" || mode == L"all") SendMessageW(bodyEdit,EM_SETSEL,0,0);
            if (mode == L"reply" || mode == L"all" || mode == L"forward")
                set_initial_compose_format(read_compose_format(true));
            if (deliveryState != DeliveryState::draft) show_delivery_review();
            return;
        }
        if (sent) { dirty = false; DestroyWindow(window); return; }
        if (!completedId.empty()) {
            id = completedId;
            mode = L"edit";
            sourceStore.clear();
            dirty = plainEdited = htmlEdited = false;
            sourceChanged = false;
            KillTimer(window,draftTimer);
        }
        if (sending && receivedDeliveryState != DeliveryState::draft) {
            deliveryState = receivedDeliveryState;
            if (savedDocument) {
                document = std::move(*savedDocument);
                savedDocument.reset();
                rebuild_attachments();
            }
            show_delivery_review();
            open_delivery_review();
            return;
        }
        if (!savedDocument) {
            if (!completedId.empty()) {
                mode = L"view";
                SetWindowTextW(status,L"초안을 저장했습니다. MailClient에서 다시 여세요.");
                sheet();
            } else SetWindowTextW(status,sending ? L"메일을 보내지 못했습니다." : L"초안을 저장하지 못했습니다.");
            update();
            throw Error(failure);
        }
        document = std::move(*savedDocument);
        savedDocument.reset();
        rebuild_attachments();
        SetWindowTextW(status,sending ? L"메일을 보내지 못했습니다. 초안에 저장했습니다." : L"초안에 저장했습니다.");
        if (!failure.empty()) throw Error(failure);
    }
    bool can_attach_files() const { return deliveryState == DeliveryState::draft && (!worker.joinable() || autoSaving); }
    bool can_use_attachment(int index) const {
        return index >= 0 && static_cast<size_t>(index) < tiles.size() &&
            (!worker.joinable() || new_attachment(document.attachments[tiles[index].part]));
    }
    void remove_selected_file() {
        if (!can_attach_files()) return;
        const auto i = SendMessageW(attachments,LB_GETCURSEL,0,0);
        if (i < 0 || static_cast<size_t>(i) >= tiles.size()) return;
        const auto part = tiles[i].part;
        if (autoSaving && part < savingAttachmentOrder.size()) {
            if (const auto ordinal = savingAttachmentOrder[part]) removedWhileSaving[*ordinal] = true;
            savingAttachmentOrder.erase(savingAttachmentOrder.begin()+part);
        }
        document.attachments.erase(document.attachments.begin()+part);
        mark_dirty();
        rebuild_attachments();
    }
    void add_files() {
        std::vector<fs::path> paths;
        const auto result=ui::choose_open_files(window,attachDialog,paths,L"첨부 파일 선택",L"모든 파일",L"*.*");
        if (FAILED(result)) throw Error(L"첨부 파일 선택 창을 열 수 없습니다.");
        append_files(paths);
    }
    void append_files(std::span<const fs::path> paths) {
        if (paths.empty() || !can_attach_files()) return;
        const auto first = document.attachments.size();
        const auto firstTile = tiles.size();
        for (const auto& path : paths) {
            std::error_code error;
            if (fs::is_regular_file(path,error))
                document.attachments.push_back({wire::newFile,to_utf8(fs::absolute(path).native())});
        }
        if (first == document.attachments.size()) return;
        mark_dirty();
        rebuild_attachments();
        SendMessageW(attachments,LB_SETCURSEL,firstTile,0);
        update();
    }
    void drop_files(HDROP drop) {
        struct FinishDrop { HDROP value; ~FinishDrop() { DragFinish(value); } } finish{drop};
        attach_dropped_paths(file_drop_paths(drop));
    }
    void attach_dropped_paths(std::span<const fs::path> paths) {
        if (!can_attach_files()) return;
        const auto start = document.attachments.size();
        append_files(paths);
        if (start == document.attachments.size())
            SetWindowTextW(status,L"첨부할 수 있는 파일이 없습니다.");
    }
    bool attach_data_object(IDataObject& data) {
        auto request = file_drop_format();
        STGMEDIUM medium{};
        if (FAILED(data.GetData(&request,&medium))) return false;
        struct Medium { STGMEDIUM& value; ~Medium() { ReleaseStgMedium(&value); } } release{medium};
        if (medium.tymed != TYMED_HGLOBAL || !medium.hGlobal) return false;
        attach_dropped_paths(file_drop_paths(reinterpret_cast<HDROP>(medium.hGlobal)));
        return true;
    }
    bool paste_file_list() {
        if (!IsClipboardFormatAvailable(CF_HDROP)) return false;
        if (!can_attach_files()) return true;
        try {
            std::vector<fs::path> paths;
            if (OpenClipboard(window)) {
                struct Clipboard { ~Clipboard() { CloseClipboard(); } } clipboard;
                if (const auto drop = GetClipboardData(CF_HDROP))
                    paths = file_drop_paths(reinterpret_cast<HDROP>(drop));
            }
            attach_dropped_paths(paths);
        } catch (const std::exception&) {
            SetWindowTextW(status,L"파일을 첨부하지 못했습니다.");
        }
        return true;
    }
    void use_attachment(bool open) {
        const auto i = static_cast<int>(SendMessageW(attachments,LB_GETCURSEL,0,0));
        if (!can_use_attachment(i)) return;
        const auto part = document.attachments[tiles[i].part];
        const bool local = new_attachment(part);
        auto source = local ? fs::path(from_utf8(attachment_path(part))) : fs::path{};
        TemporaryFile staged;
        if (open) {
            if (local) {
                if (!fs::is_regular_file(source) ||
                    reinterpret_cast<INT_PTR>(ShellExecuteW(window,L"open",source.c_str(),nullptr,nullptr,SW_SHOWNORMAL)) <= 32)
                    throw Error(L"연결된 앱으로 첨부 파일을 열 수 없습니다.");
                return;
            }
            stage_attachment(staged,cli,store,id,part);
            Microsoft::WRL::ComPtr<IAttachmentExecute> service;
            auto result = CoCreateInstance(CLSID_AttachmentServices,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&service));
            if (SUCCEEDED(result)) result = service->SetLocalPath(staged.file.c_str());
            if (SUCCEEDED(result)) result = service->Execute(window,nullptr,nullptr);
            if (result == S_OK) {
                // The associated app may open the file after Execute returns.
                staged.file.clear();
                staged.directory.clear();
            } else if (result != S_FALSE && result != HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
                throw Error(L"연결된 앱으로 첨부 파일을 열 수 없습니다.");
            }
            return;
        }
        const ui::SaveFormat format{1,L"첨부 파일",L"*.*",L""};
        const ui::SaveDialogConfig config{std::span(&format,1),L"FW3 DocEdit\\MailAttachment",L"첨부 파일 저장"};
        ui::SaveSelection destination;
        const auto name = attachment_name(part);
        const auto chosen = ui::choose_save_file(window,config,{},name.c_str(),destination);
        if (chosen == S_FALSE) return;
        if (FAILED(chosen)) throw Error(L"첨부 파일 저장 창을 열 수 없습니다.");
        if (!local) {
            stage_attachment(staged,cli,store,id,part);
            source = staged.file;
        }
        std::error_code error;
        if (!fs::equivalent(source,destination.path,error) &&
            FAILED(ui::write_save_file(destination,copy_attachment,&source)))
            throw Error(L"첨부 파일을 저장할 수 없습니다.");
        (void)ui::remember_save_file(config,destination);
        SetWindowTextW(status,L"첨부 파일을 저장했습니다.");
    }
    HMENU attachment_commands() const {
        const auto menu = CreatePopupMenu();
        if (!menu) return nullptr;
        const auto i = static_cast<int>(SendMessageW(attachments,LB_GETCURSEL,0,0));
        const auto useFlags = MF_STRING | (can_use_attachment(i) ? 0 : MF_GRAYED);
        AppendMenuW(menu,useFlags,openAttachment,L"열기");
        AppendMenuW(menu,useFlags,extract,L"저장");
        AppendMenuW(menu,MF_STRING | (can_attach_files() ? 0 : MF_GRAYED),removeFile,L"첨부 제거\tDelete");
        return menu;
    }
    void attachment_menu(LPARAM coordinates) {
        POINT at{GET_X_LPARAM(coordinates),GET_Y_LPARAM(coordinates)};
        RECT bounds{};
        if (coordinates == -1) {
            const auto item = SendMessageW(attachments,LB_GETCURSEL,0,0);
            if (item == LB_ERR || SendMessageW(attachments,LB_GETITEMRECT,item,reinterpret_cast<LPARAM>(&bounds)) == LB_ERR) return;
            at = {bounds.left,bounds.bottom};
            ClientToScreen(attachments,&at);
        } else {
            auto local = at;
            ScreenToClient(attachments,&local);
            const auto hit = SendMessageW(attachments,LB_ITEMFROMPOINT,0,MAKELPARAM(local.x,local.y));
            const auto item = LOWORD(hit);
            if (HIWORD(hit) || SendMessageW(attachments,LB_GETITEMRECT,item,reinterpret_cast<LPARAM>(&bounds)) == LB_ERR ||
                !PtInRect(&bounds,local)) return;
            SendMessageW(attachments,LB_SETCURSEL,item,0);
            update();
        }
        const auto menu = attachment_commands();
        if (!menu) return;
        const auto selected = ui::track_popup_menu(paper,menu,TPM_RIGHTBUTTON,at.x,at.y,window,
            {{openAttachment,ui::ToolIcon::folder},{extract,ui::ToolIcon::save},
             {removeFile,ui::ToolIcon::remove}},attachments);
        DestroyMenu(menu);
        if (selected) click(selected,0);
    }
    static std::wstring new_image_id() {
        GUID guid{};
        if (FAILED(CoCreateGuid(&guid))) throw Error(L"이미지 식별자를 생성할 수 없습니다.");
        wchar_t generated[40]{};
        StringFromGUID2(guid,generated,static_cast<int>(std::size(generated)));
        return L"image-" + std::wstring(generated + 1,36) + L"@fw3";
    }
    bool paste_external_picture() {
        if (!clipboard_has_picture()) return false;
        if (worker.joinable()) {
            SetWindowTextW(status,L"작업이 끝난 뒤 다시 붙여넣으세요.");
            return true;
        }
        auto picture = read_clipboard_picture(window);
        if (picture.png.empty() && !picture.bitmap) throw Error(L"클립보드 그림을 읽을 수 없습니다.");
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&imageSelection));
        start_image_insert(new_image_id(),{},std::move(picture));
        return true;
    }
    void insert_image() {
        SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&imageSelection));
        fs::path path;
        if (ui::choose_open_file(window,inlineImageDialog,path,L"본문에 이미지 삽입",L"이미지 파일",
            L"*.png;*.jpg;*.jpeg;*.gif;*.webp;*.bmp;*.tif;*.tiff") != S_OK) return;
        auto contentId = new_image_id();
        if (html) {
            const auto image = image_markup(contentId,path.filename().wstring());
            SendMessageW(bodyEdit,EM_EXSETSEL,0,reinterpret_cast<LPARAM>(&imageSelection));
            SendMessageW(bodyEdit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(image.c_str()));
            document.attachments.push_back({wire::newInlineImage,to_utf8(contentId + L"\n" + fs::absolute(path).native())});
            rebuild_attachments();
            SetFocus(bodyEdit);
            return;
        }
        start_image_insert(std::move(contentId),fs::absolute(path),{});
    }
    void start_image_insert(std::wstring contentId,fs::path path,ClipboardPicture picture) {
        failure.clear();
        decodedImage.reset();
        worker = std::jthread([this,contentId=std::move(contentId),path=std::move(path),picture=std::move(picture)]() mutable {
            try {
                std::shared_ptr<TemporaryFile> temporary;
                if (path.empty()) {
                    const auto directory = fs::temp_directory_path() / (L"fw3-mail-" + contentId);
                    temporary = std::make_shared<TemporaryFile>();
                    if (!fs::create_directory(directory)) throw Error(L"클립보드 그림 임시 폴더를 만들 수 없습니다.");
                    temporary->directory = directory;
                    temporary->file = path = directory / L"clipboard.png";
                    save_clipboard_picture(picture,path);
                }
                decodedImage = BodyImage{contentId,path.filename().wstring(),decode_image(path),path,std::move(temporary)};
            }
            catch (const Error& e) { failure = e.message; }
            catch (const std::exception& e) { failure = from_utf8(e.what()); }
            PostMessageW(window,finished,0,0);
        });
        insertingImage = true;
        SetWindowTextW(status,L"본문 그림을 준비하는 중…");
        update();
    }
    void finish_image_insert() {
        insertingImage = false;
        update();
        if (!decodedImage) {
            SetWindowTextW(status,L"본문 그림을 삽입하지 못했습니다.");
            throw Error(failure);
        }
        const auto index = bodyImages.size();
        bodyImages.push_back(std::move(*decodedImage));
        decodedImage.reset();
        SendMessageW(bodyEdit,EM_EXSETSEL,0,reinterpret_cast<LPARAM>(&imageSelection));
        if (!put_image(index)) {
            bodyImages.pop_back();
            SetWindowTextW(status,L"본문 그림을 삽입하지 못했습니다.");
            throw Error(L"본문에 그림을 삽입할 수 없습니다.");
        }
        const auto& image = bodyImages.back();
        const auto cid = to_utf8(image.id);
        document.attachments.push_back({wire::newInlineImage,cid + "\n" + to_utf8(image.source.native()),UINT32_MAX,cid});
        mark_dirty(true);
        rebuild_attachments();
        SetFocus(bodyEdit);
        SendMessageW(bodyEdit,EM_SETSEL,imageSelection.cpMin+1,imageSelection.cpMin+1);
        SendMessageW(bodyEdit,EM_SCROLLCARET,0,0);
        SetWindowTextW(status,L"본문에 이미지를 삽입했습니다.");
    }
    void click(int action, int state) {
        if (deliveryState != DeliveryState::draft && action != sendMail && action != extract &&
            action != openAttachment && action != files && action != searchBody && action != findBody &&
            action != copyText && action != selectText) return;
        if (action == sizeField) {
            if (state == CBN_EDITCHANGE && !syncingSize) sizeEdited = true;
            if (state == CBN_SELENDOK && !html) {
                const auto index = SendMessageW(sizeCombo,CB_GETCURSEL,0,0);
                if (index >= 0 && static_cast<size_t>(index) < std::size(fontPresets)) {
                    apply_font_size(fontPresets[index]);
                    SetFocus(bodyEdit);
                }
            }
            if (state == CBN_KILLFOCUS && sizeEdited) {
                if (GetWindowTextLengthW(fontSize)) apply_font_size(font_points());
                else {
                    sizeEdited = false;
                    update_edit_buttons();
                }
            }
            if (state == CBN_KILLFOCUS) SendMessageW(fontSize,EM_SETSEL,static_cast<WPARAM>(-1),0);
            return;
        }
        if (!loading && state == EN_CHANGE && (action == body || (action >= to && action <= subject))) {
            mark_dirty(action == body);
            if (action == body) {
                if (rulePresent) InvalidateRect(bodyEdit,nullptr,FALSE);
                update_edit_buttons();
            } else update_history_buttons();
            if (action >= to && action <= bcc && GetFocus() == fields[action - to]) {
                hide_suggestions();
                SetTimer(window,suggestionTimer,110,nullptr);
            }
        }
        if (state == EN_SETFOCUS && (action == body || (action >= to && action <= subject))) {
            focusedTextEdit = action == body ? bodyEdit : fields[action - to];
            update_history_buttons();
        }
        if (action == format) change_format();
        if (action >= to && action <= bcc && state == EN_SETFOCUS) recipientField = action - to;
        if (action >= to && action <= bcc && state == EN_KILLFOCUS && GetFocus() != suggestions) hide_suggestions();
        if (action == pickTo || action == pickCc || action == pickBcc) {
            hide_suggestions();
            const size_t initial = action == pickTo ? 0 : action == pickCc ? 1 : 2;
            if (!worker.joinable() || autoSaving) {
                const auto picked = ui::pick_mail_recipients(window,core.theme(),initial);
                std::array<std::wstring,3> results;
                for (size_t i=0; i<picked.size(); ++i) {
                    if (picked[i].empty()) continue;
                    const auto value = text(fields[i]);
                    results[i] = append_mailboxes(value,picked[i]);
                    if (results[i] == value) results[i].clear();
                    if (results[i].size() > recipientFieldLimit) throw Error(L"수신인 입력란의 길이 제한을 초과했습니다.");
                }
                std::optional<size_t> focus;
                for (size_t i=0; i<picked.size(); ++i) {
                    if (results[i].empty()) continue;
                    const auto edit = fields[i];
                    const auto value = text(edit);
                    const auto start = results[i].starts_with(value) ? value.size() : 0;
                    SendMessageW(edit,EM_SETSEL,start,value.size());
                    SendMessageW(edit,EM_STOPGROUPTYPING,0,0);
                    SendMessageW(edit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(results[i].c_str()+start));
                    SendMessageW(edit,EM_STOPGROUPTYPING,0,0);
                    if (!focus || i == initial) focus = i;
                }
                if (focus) {
                    SetFocus(fields[*focus]);
                    SendMessageW(fields[*focus],EM_SETSEL,results[*focus].size(),results[*focus].size());
                }
                hide_suggestions();
                update_history_buttons();
            }
        }
        if (action == files && state == LBN_SELCHANGE) update();
        if (action == extract) use_attachment(false);
        if (action == openAttachment || (action == files && state == LBN_DBLCLK)) use_attachment(true);
        if (action == searchBody) body_search_menu();
        if (action == pasteTableData) paste_table_data();
        if (action == chooseSender && !worker.joinable()) choose_sender();
        if (action == findBody || action == replaceBody) show_body_search(action == replaceBody);
        if (action == pastePlainText) {
            if ((!worker.joinable() || autoSaving) && SendMessageW(bodyEdit,EM_CANPASTE,CF_UNICODETEXT,0)) {
                SetFocus(bodyEdit);
                SendMessageW(bodyEdit,EM_STOPGROUPTYPING,0,0);
                SendMessageW(bodyEdit,EM_PASTESPECIAL,CF_UNICODETEXT,0);
            }
            return;
        }
        if (action == saveDraft) {
            save_draft_now();
            return;
        }
        if (action == sendMail) {
            request_send();
            return;
        }
        if (action == undoEdit || action == redoEdit) {
            edit_history(focusedTextEdit ? focusedTextEdit : bodyEdit,action == redoEdit);
            return;
        }
        if (action == attach) {
            if (can_attach_files()) add_files();
            return;
        }
        if (action == removeFile) {
            remove_selected_file();
            return;
        }
        if (action == pasteText && autoSaving && paste_file_list()) return;
        if (worker.joinable()) return;

        if (action == recoverDraft && draftConflict) {
            persist(false,false,true,true);
            manualDraftSave = autoSaving;
        }
        if (action == composeSettings) compose_settings_menu();
        if (action == spellingOptions) {
            if (const auto enabled = choose_spelling_options(window,core.theme())) {
                const DWORD value = *enabled;
                if (!ui::write_setting_data(mailSettings,composeSpellingKey,&value,sizeof(value)))
                    throw Error(L"맞춤법 옵션을 저장하지 못했습니다.");
            }
            return;
        }
        if (action >= alignLeft && action <= alignRight && !html) {
            SetFocus(bodyEdit);
            apply_alignment(alignments[action-alignLeft]);
        }
        if (action == insertTable && !html) add_table();
        if (action == resizeInlineImage && !html) resize_selected_image();
        if (action == restoreInlineImage && !html) restore_selected_image();
        if (action == editImageDescription && !html) edit_image_description();
        if (action == copyTextFormat && !html) arm_format_copy();
        if (action == clearTextFormat && !html) {
            cancel_format_copy();
            SetFocus(bodyEdit);
            CHARRANGE selection{};
            SendMessageW(bodyEdit,EM_EXGETSEL,0,reinterpret_cast<LPARAM>(&selection));
            if (clear_body_formatting(bodyEdit) && selection.cpMin != selection.cpMax) mark_dirty(true);
            update_edit_buttons();
        }
        if (action == fontFamily && !html) {
            if (state == CBN_DROPDOWN) load_families();
            if (state == CBN_SELENDOK) select_font_family();
        }
        if (action == insertLink && !html) edit_link();
        if ((action == decreaseIndent || action == increaseIndent) && !html) {
            SetFocus(bodyEdit);
            if (adjust_paragraph_indent(bodyEdit,action == increaseIndent ? indentStep : -indentStep))
                mark_dirty(true);
            update_edit_buttons();
        }
        if (action == lineSpacing && !html) choose_line_spacing();
        if (action == insertRule && !html) add_rule();
        if ((action == cellBackground || action == cellPadding) && tableToolsVisible)
            set_table_appearance(action == cellBackground);
        if (action == tableBorder && tableToolsVisible) table_border_menu();
        if (action == insertSymbol) add_symbol();
        if ((action == textColor || action == highlightText || action == textColorPalette || action == highlightPalette) && !html)
            set_text_color(action == highlightText || action == highlightPalette,
                action == textColorPalette || action == highlightPalette);
        if ((action == bulletParagraph || action == numberedParagraph) && !html)
            toggle_list(action == bulletParagraph ? PFN_BULLET : PFN_ARABIC);
        if (action >= boldText && action <= subscriptText && !html) {
            SetFocus(bodyEdit);
            const auto effect = styleEffects[action-boldText];
            const DWORD mask = effect & CFM_SUBSCRIPT ? CFM_SUBSCRIPT : effect;
            CHARFORMAT2W selection{sizeof(selection)};
            SendMessageW(bodyEdit,EM_GETCHARFORMAT,SCF_SELECTION,reinterpret_cast<LPARAM>(&selection));
            set_body_styles(bodyEdit,(selection.dwMask & selection.dwEffects & effect) ? 0 : effect,mask);
            mark_dirty(true);
            update_edit_buttons();
        }
        if (action >= cutText && action <= selectText) {
            if (action == selectText) SendMessageW(bodyEdit,EM_SETSEL,0,-1);
            else {
                constexpr UINT messages[]{WM_CUT,WM_COPY,WM_PASTE};
                SendMessageW(bodyEdit,messages[action-cutText],0,0);
            }
        }
        if (action == insertImage) insert_image();
    }
};

LRESULT CALLBACK procedure(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    auto* editor = reinterpret_cast<Editor*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        editor=static_cast<Editor*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        editor->window=hwnd;
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(editor));
    }
    if (!editor) return DefWindowProcW(hwnd,message,wp,lp);
    try {
        if (message >= WM_APP && editor->originalView && editor->originalView->handle(message,wp,editor->paper))
            return 0;
        if (message >= 0xc000 && message == ui::FindReplaceDialog::notification()) {
            if (const auto* request = editor->findDialog.receive(lp)) editor->body_search(*request);
            return 0;
        }
        switch (message) {
        case WM_CREATE: editor->create(); return 0;
        case WM_SIZE:
            if (wp == SIZE_MINIMIZED) return 0;
            [[fallthrough]];
        case ui::toolbar_rows_changed: editor->hide_suggestions(); editor->layout(); return 0;
        case fitComposeBody: editor->give_body_room(); return 0;
        case resizeReplyBody:
            editor->resizePending = false;
            if (editor->quote && !editor->html) editor->place_body(false);
            return 0;
        case WM_SIZING:
            if (editor->status) {
                auto& bounds = *reinterpret_cast<RECT*>(lp);
                const auto height = editor->minimum_window_height(bounds.right-bounds.left);
                if (bounds.bottom-bounds.top < height) {
                    if (wp == WMSZ_TOP || wp == WMSZ_TOPLEFT || wp == WMSZ_TOPRIGHT) bounds.top = bounds.bottom-height;
                    else bounds.bottom = bounds.top+height;
                }
                return TRUE;
            }
            break;
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize={editor->core.px(490),editor->core.px(470)};
            return 0;
        case WM_DPICHANGED:
            ui::apply_dpi_rect(hwnd,*reinterpret_cast<const RECT*>(lp));
            editor->appearance(HIWORD(wp)); return 0;
        case WM_SETTINGCHANGE: if (editor->status) editor->appearance(GetDpiForWindow(hwnd)); return 0;
        case WM_COMMAND: editor->click(LOWORD(wp),HIWORD(wp)); return 0;
        case confirmPendingSend:
            if (editor->sendRequested && !editor->worker.joinable()) editor->request_send();
            return 0;
        case WM_ENABLE:
            if (wp && editor->sendRequested && !editor->worker.joinable()) PostMessageW(hwnd,confirmPendingSend,0,0);
            break;
        case WM_DROPFILES: editor->drop_files(reinterpret_cast<HDROP>(wp)); return 0;
        case fontWheel:
            editor->wheelRemainder += GET_WHEEL_DELTA_WPARAM(wp);
            if (const auto step = editor->wheelRemainder/WHEEL_DELTA) {
                editor->wheelRemainder %= WHEEL_DELTA;
                editor->adjust_font_size(step);
            }
            return 0;
        case WM_NOTIFY:
            if (const auto* note = reinterpret_cast<const NMHDR*>(lp);
                note->hwndFrom == editor->bodyEdit && note->code == EN_REQUESTRESIZE) {
                const auto& rc = reinterpret_cast<const REQRESIZE*>(lp)->rc;
                editor->contentHeight = std::max(0L,rc.bottom-rc.top);
                if (!editor->resizePending)
                    editor->resizePending = PostMessageW(hwnd,resizeReplyBody,0,0) != FALSE;
                return 0;
            }
            if (const auto* note = reinterpret_cast<const NMHDR*>(lp);
                note->hwndFrom == editor->bodyEdit && note->code == EN_SELCHANGE && !editor->loading) {
                editor->sync_image_frame();
                editor->update_edit_buttons();
            }
            break;
        case WM_CONTEXTMENU:
            if (reinterpret_cast<HWND>(wp) == editor->attachments) {
                editor->attachment_menu(lp);
                return 0;
            }
            if (const auto edit = reinterpret_cast<HWND>(wp); edit == editor->bodyEdit ||
                    std::ranges::find(editor->fields,edit) != editor->fields.end()) {
                const bool body = edit == editor->bodyEdit;
                POINT at{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
                if (lp == -1) {
                    if (!GetCaretPos(&at)) at = {};
                    ClientToScreen(edit,&at);
                } else if (body && !editor->html && !editor->worker.joinable()) {
                    auto local = at;
                    ScreenToClient(edit,&local);
                    if (const auto image = editor->image_at(local)) editor->frame_image(image->cp);
                }
                auto menu = CreatePopupMenu();
                if (!menu) return 0;
                DWORD first{}, last{};
                SendMessageW(edit,EM_GETSEL,reinterpret_cast<WPARAM>(&first),reinterpret_cast<LPARAM>(&last));
                const bool selected = first != last;
                const bool editable = !editor->worker.joinable() && editor->deliveryState == DeliveryState::draft &&
                    !(GetWindowLongPtrW(edit,GWL_STYLE) & ES_READONLY);
                const auto flags = [](bool enabled) { return enabled ? MF_STRING : MF_STRING | MF_GRAYED; };
                AppendMenuW(menu,flags(selected),copyText,L"복사");
                if (editable) {
                    AppendMenuW(menu,flags(selected),cutText,L"잘라내기");
                    const bool canPaste = body ?
                        ((editor->can_attach_files() && IsClipboardFormatAvailable(CF_HDROP)) || editor->can_paste_images() ||
                         (!editor->html && clipboard_has_picture()) || SendMessageW(edit,EM_CANPASTE,0,0)) :
                        (IsClipboardFormatAvailable(CF_UNICODETEXT) || IsClipboardFormatAvailable(CF_TEXT));
                    AppendMenuW(menu,flags(canPaste),pasteText,L"붙여넣기");
                }
                const auto result = ui::track_popup_menu(body ? editor->paper : editor->core,menu,TPM_RIGHTBUTTON,at.x,at.y,hwnd,
                    {{copyText,ui::ToolIcon::files},{cutText,ui::ToolIcon::scissors},{pasteText,ui::ToolIcon::clipboard}},edit);
                DestroyMenu(menu);
                if (result) {
                    if (body) editor->click(result,0);
                    else SendMessageW(edit,result == copyText ? WM_COPY : result == cutText ? WM_CUT : WM_PASTE,0,0);
                }
                return 0;
            }
            break;
        case WM_DRAWITEM:
            if (wp == files) {
                editor->draw_file(*reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
                return TRUE;
            }
            if (wp == contactSuggestions) {
                editor->draw_suggestion(*reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
                return TRUE;
            }
            break;
        case WM_TIMER:
            if (wp == suggestionTimer) editor->suggest_addresses();
            if (wp == draftTimer) editor->auto_save();
            return 0;
        case finished: editor->completed(); return 0;
        case suggestionsReady: editor->finish_suggestion_lookup(); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            auto dc=BeginPaint(hwnd,&paint);
            RECT area{};
            GetClientRect(hwnd,&area);
            ui::fill(dc,paint.rcPaint,editor->core.colors().canvas);
            const auto toolbarBottom=editor->formattingBand.bottom;
            ui::fill(dc,{area.left,toolbarBottom,area.right,editor->statusBand.top},ui::documentPaper);
            ui::fill(dc,editor->subjectRule,editor->paper.colors().line);
            ui::paint_status_bar(dc,editor->statusBand,editor->core);
            ui::paint_toolbar(dc,editor->formattingBand,editor->core,{});
            editor->formatting.paint(dc);
            // Both combo boxes own their frame, including the drop arrow.
            EndPaint(hwnd,&paint);
            return 0;
        }
        case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORSTATIC: {
            const auto dc=reinterpret_cast<HDC>(wp);
            const auto item=reinterpret_cast<HWND>(lp);
            if (item == editor->status) return reinterpret_cast<LRESULT>(ui::status_bar_colors(editor->core,dc));
            const bool onPaper = item == editor->bodyEdit || item == editor->attachments || item == editor->suggestions ||
                std::ranges::find(editor->fields,item) != editor->fields.end() ||
                std::ranges::find(editor->labels,item) != editor->labels.end() || item == editor->attachmentLabel ||
                item == editor->quoteEdit;
            return reinterpret_cast<LRESULT>(onPaper ? ui::document_edit_colors(dc) : ui::edit_colors(editor->core,dc));
        }
        case WM_CLOSE:
            if (std::exchange(editor->sendRequested,false) && !editor->autoSaving) editor->update();
            if (editor->autoSaving) {
                editor->closeRequested = true;
                return 0;
            }
            if (editor->worker.joinable()) return 0;
            if (editor->dirty) {
                const auto choice = ui::choose_unsaved_changes(hwnd,windowTitle,
                    editor->draftConflict ? L"현재 작성 내용을 별도의 초안으로 저장할까요?" : L"메일을 초안으로 저장할까요?",
                    editor->draftConflict ? L"새 초안 저장" : L"초안 저장");
                if (choice == ui::UnsavedChanges::save) editor->persist(false,true,false,editor->draftConflict);
                if (choice != ui::UnsavedChanges::discard) return 0;
            }
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            if (editor->sendImages) ImageList_Destroy(editor->sendImages);
            if (editor->originalView) editor->originalView->close();
            if (const auto dialog = editor->findDialog.window()) SendMessageW(dialog,WM_CLOSE,0,0);
            if (editor->suggestionWorker.joinable()) {
                editor->suggestionWorker.request_stop();
                editor->suggestionWorker.join();
            }
            PostQuitMessage(0);
            return 0;
        }
    } catch (const Error& e) {
        MessageBoxW(hwnd,e.message.c_str(),windowTitle,MB_OK|MB_ICONERROR);
        return message == WM_CREATE ? -1 : 0;
    } catch (const std::exception& e) {
        MessageBoxW(hwnd,from_utf8(e.what()).c_str(),windowTitle,MB_OK|MB_ICONERROR);
        return message == WM_CREATE ? -1 : 0;
    }
    return DefWindowProcW(hwnd,message,wp,lp);
}
}

void configure_mail_signature(HWND owner,fw3::ui::Theme theme) {
    if (auto change = choose_signature(owner,theme,read_signature())) {
        const auto value = std::wstring{change->newMail ? L'1' : L'0',change->replies ? L'1' : L'0',L'\n'} + change->body;
        if (!ui::write_setting_text(mailSettings,L"MailSignature",value.c_str()))
            MessageBoxW(owner,L"메일 서명 설정을 저장하지 못했습니다.",L"서명 설정",MB_OK|MB_ICONERROR);
    }
}

DWORD color_argb(COLORREF color) {
    return color == CLR_INVALID ? 0 : 0xff000000u | (DWORD(GetRValue(color))<<16) |
        (DWORD(GetGValue(color))<<8) | GetBValue(color);
}

std::optional<COLORREF> choose_document_color(HWND owner,HWND anchor,const ui::Context& theme,
    std::optional<COLORREF> selection,COLORREF fallback,const wchar_t* title,const wchar_t* automatic) {
    const auto recent = recent_colors();
    const auto current = selection ? std::optional<DWORD>(color_argb(*selection)) : std::nullopt;
    const auto choice = ui::choose_palette(owner,anchor,theme,automatic,current,recent);
    std::optional<COLORREF> color;
    switch (choice.action) {
    case ui::PaletteAction::automatic: color = CLR_INVALID; break;
    case ui::PaletteAction::color: color = argb_color(choice.argb); break;
    case ui::PaletteAction::custom:
        color = choose_text_color(owner,theme,selection && *selection != CLR_INVALID ? *selection : fallback,title,automatic);
        break;
    case ui::PaletteAction::cancelled: break;
    }
    if (color) remember_color(*color);
    return color;
}

void new_mail_document() {
    const std::wstring args[]{L"--mail",L"new"};
    if (!fw3::app::launch(fw3::app::executable(),args)) throw Error(L"메일 작성 창을 시작할 수 없습니다.");
}

int run_mail_document(HINSTANCE instance, std::span<wchar_t*> args, int show, QuotePreview* preview) {
    const INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_UPDOWN_CLASS};
    InitCommonControlsEx(&controls);
    if (args.empty()) throw Error(L"메일 문서 열기 모드가 필요합니다.");
    Editor editor;
    editor.originalView = preview;
    editor.mode = args[0];
    size_t i=1;
    if (editor.mode != L"new") {
        if (args.size() == 1) throw Error(L"메일 ID가 필요합니다.");
        editor.id=args[i++];
    }
    for (; i<args.size(); i+=2) {
        if (i+1 >= args.size()) throw Error(L"메일 문서 옵션이 올바르지 않습니다.");
        const auto option = std::wstring_view(args[i]);
        if (option == L"--store" && editor.store.empty()) editor.store=fs::absolute(args[i+1]);
        else if (option == L"--source-store" && editor.sourceStore.empty() && editor.mode != L"new" &&
                 editor.mode != L"edit" && editor.mode != L"view") editor.sourceStore=fs::absolute(args[i+1]);
        else if (option == L"--quote-handle" && editor.replyExcerpt.empty() &&
            (editor.mode == L"reply" || editor.mode == L"all"))
            editor.replyExcerpt = read_reply_excerpt(args[i+1]);
        else throw Error(L"메일 문서 옵션이 올바르지 않습니다.");
    }
    if (editor.mode == L"view") {
        std::vector<std::wstring> readerArgs;
        if (!editor.store.empty()) readerArgs = {L"--store",editor.store.native()};
        readerArgs.insert(readerArgs.end(),{L"--read",editor.id});
        if (!fw3::app::launch(fw3::cli::companion(fw3::cli::mailWindow),readerArgs))
            throw Error(L"FW3 MailClient를 설치한 뒤 메일을 여세요.");
        return 0;
    }
    const auto rich = LoadLibraryExW(L"msftedit.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!rich) throw Error(L"메일 주소 입력란을 초기화할 수 없습니다.");
    struct RichEditModule { HMODULE value; ~RichEditModule() { FreeLibrary(value); } } richEdit{rich};
    editor.cli=fw3::cli::companion(fw3::cli::mailClient);
    if (editor.cli.empty()) throw Error(L"FW3 MailClient를 설치한 뒤 메일 문서를 여세요.");
    migrate_mail_settings();
    (void)ui::enable_per_monitor_dpi();
    WNDCLASSEXW cls{sizeof(cls)};
    cls.style=CS_HREDRAW | CS_VREDRAW;
    cls.lpfnWndProc=procedure;
    cls.hInstance=instance;
    cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    cls.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(101));
    cls.hIconSm=static_cast<HICON>(LoadImageW(instance,MAKEINTRESOURCEW(101),IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON),GetSystemMetrics(SM_CYSMICON),LR_SHARED));
    cls.lpszClassName=className;
    if (!RegisterClassExW(&cls)) throw Error(L"메일 문서 창을 초기화할 수 없습니다.");
    const UINT dpi=GetDpiForSystem();
    auto hwnd=CreateWindowExW(0,className,windowTitle,WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
        CW_USEDEFAULT,CW_USEDEFAULT,ui::scale(900,dpi),ui::scale(665,dpi),nullptr,nullptr,instance,&editor);
    if (!hwnd) return 1;
    MONITORINFO monitor{sizeof(monitor)};
    RECT bounds{};
    if (GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor) &&
        GetWindowRect(hwnd,&bounds)) {
        const auto& work = monitor.rcWork;
        const auto width = std::min(bounds.right-bounds.left,work.right-work.left);
        const auto height = std::min(bounds.bottom-bounds.top,work.bottom-work.top);
        const auto left = std::clamp(bounds.left,work.left,work.right-width);
        const auto top = std::clamp(bounds.top,work.top,work.bottom-height);
        if (left != bounds.left || top != bounds.top || width != bounds.right-bounds.left ||
            height != bounds.bottom-bounds.top)
            SetWindowPos(hwnd,nullptr,left,top,width,height,SWP_NOZORDER | SWP_NOACTIVATE);
    }
    ui::show_window(hwnd, L"FW3 DocEdit\\MailDocument", show);
    SetFocus(editor.fields[0]);
    editor.open_existing();
    const auto accelerators = create_compose_accelerators();
    MSG msg{};
    while (GetMessageW(&msg,nullptr,0,0)>0) {
        if (const auto dialog = editor.findDialog.window(); dialog && IsDialogMessageW(dialog,&msg)) continue;
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN &&
            (msg.hwnd == hwnd || IsChild(hwnd,msg.hwnd)) && TranslateAcceleratorW(hwnd,accelerators,&msg)) continue;
        if ((msg.hwnd == hwnd || IsChild(hwnd,msg.hwnd)) &&
            clipboard_shortcut(msg) == WM_PASTE && editor.paste_file_list()) continue;
        RECT sizeBounds{};
        const auto clipboard = msg.hwnd == editor.bodyEdit ? clipboard_shortcut(msg) : 0;
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE && editor.copiedFormat) {
            editor.cancel_format_copy();
        } else if (msg.message == WM_MOUSEWHEEL && IsWindowEnabled(editor.fontSize) &&
            GetWindowRect(editor.fontSize,&sizeBounds) && PtInRect(&sizeBounds,msg.pt)) {
            SendMessageW(hwnd,fontWheel,msg.wParam,0);
        } else if (clipboard == EM_PASTESPECIAL) {
            SendMessageW(hwnd,WM_COMMAND,pastePlainText,0);
        } else if (clipboard) {
            SendMessageW(msg.hwnd,clipboard,0,0);
        } else if (msg.hwnd == editor.fontSize && msg.message == WM_KEYDOWN &&
            !SendMessageW(editor.sizeCombo,CB_GETDROPPEDSTATE,0,0) &&
            (msg.wParam == VK_RETURN || msg.wParam == VK_UP || msg.wParam == VK_DOWN)) {
            const int change = msg.wParam == VK_UP ? 1 : msg.wParam == VK_DOWN ? -1 : 0;
            if (change) editor.adjust_font_size(change);
            else if (editor.sizeEdited && GetWindowTextLengthW(editor.fontSize)) editor.apply_font_size(editor.font_points());
            if (!change) SetFocus(editor.bodyEdit);
        } else if (msg.message == WM_KEYDOWN && msg.wParam == VK_TAB && GetKeyState(VK_MENU) >= 0 &&
                   (msg.hwnd == editor.bodyEdit || std::ranges::find(editor.fields,msg.hwnd) != editor.fields.end())) {
            const bool back = GetKeyState(VK_SHIFT) < 0;
            const bool control = GetKeyState(VK_CONTROL) < 0;
            editor.hide_suggestions();
            if (msg.hwnd != editor.bodyEdit) {
                const auto index = std::ranges::find(editor.fields,msg.hwnd)-editor.fields.begin();
                if (back && !index) SetFocus(editor.labels.front());
                else if (!back && index == 3) SetFocus(editor.bodyEdit);
                else SetFocus(editor.fields[index+(back ? -1 : 1)]);
            } else if (editor.in_table() && !control) {
                editor.navigate_table(back);
            } else if (back && !control) {
                SetFocus(editor.fields.back());
            } else if (!(GetWindowLongPtrW(editor.bodyEdit,GWL_STYLE) & ES_READONLY) &&
                       !editor.imageDrag && !editor.tableResize) {
                editor.cancel_format_copy();
                // An isolated WM_CHAR for Tab can be ignored after ordinary typing.
                SendMessageW(editor.bodyEdit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(L"\t"));
                SendMessageW(editor.bodyEdit,EM_SCROLLCARET,0,0);
            }
        } else if (msg.hwnd == editor.attachments && msg.message == WM_KEYDOWN && msg.wParam == VK_DELETE) {
            editor.click(removeFile,0);
        } else if (msg.hwnd == editor.attachments && msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            SendMessageW(hwnd,WM_COMMAND,openAttachment,0);
        } else if (msg.message == WM_KEYDOWN && (msg.wParam == 'F' || msg.wParam == 'H') &&
                   (msg.hwnd == hwnd || IsChild(hwnd,msg.hwnd)) && GetKeyState(VK_CONTROL) < 0 &&
                   GetKeyState(VK_MENU) >= 0 && GetKeyState(VK_SHIFT) >= 0) {
            SendMessageW(hwnd,WM_COMMAND,msg.wParam == 'F' ? findBody : replaceBody,0);
        } else if (msg.hwnd == editor.bodyEdit && !editor.html && msg.message == WM_KEYDOWN &&
                   GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0 &&
                   ((GetKeyState(VK_SHIFT) >= 0 && (msg.wParam == VK_OEM_4 || msg.wParam == VK_OEM_6)) ||
                    (GetKeyState(VK_SHIFT) < 0 && (msg.wParam == VK_OEM_COMMA || msg.wParam == VK_OEM_PERIOD)))) {
            editor.adjust_font_size(msg.wParam == VK_OEM_6 || msg.wParam == VK_OEM_PERIOD ? 1 : -1,
                GetKeyState(VK_SHIFT) < 0);
        } else if (msg.hwnd == editor.bodyEdit && !editor.html && msg.message == WM_KEYDOWN &&
                   msg.wParam == VK_OEM_PLUS && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0) {
            SendMessageW(hwnd,WM_COMMAND,GetKeyState(VK_SHIFT) < 0 ? superscriptText : subscriptText,0);
        } else if (msg.hwnd == editor.bodyEdit && !editor.html && msg.message == WM_KEYDOWN &&
                   msg.wParam == VK_SPACE && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0 &&
                   GetKeyState(VK_SHIFT) >= 0) {
            SendMessageW(hwnd,WM_COMMAND,clearTextFormat,0);
        } else if (msg.hwnd == editor.bodyEdit && msg.message == WM_KEYDOWN && (GetKeyState(VK_CONTROL) & 0x8000) &&
            !(GetKeyState(VK_MENU) & 0x8000) &&
            (msg.wParam == 'B' || msg.wParam == 'I' || msg.wParam == 'U' || (!editor.html && msg.wParam == 'K'))) {
            editor.click(msg.wParam == 'K' ? insertLink :
                msg.wParam == 'B' ? boldText : msg.wParam == 'I' ? italicText : underlineText,0);
        } else if (!editor.suggestion_key(msg) && !TranslateAcceleratorW(hwnd,accelerators,&msg) && !IsDialogMessageW(hwnd,&msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (accelerators) DestroyAcceleratorTable(accelerators);
    return 0;
}
}
