#pragma once
#include "index.hpp"
#include "Fw3Ui.hpp"

struct ViewOptions {
    bool lines = true, stripes = true, guides = true, bars = false;
    bool sizeColors = true, compactSize = true;
    fw3::ui::Theme theme = fw3::ui::Theme::light;
};

enum class DatePeriod { Any, Today, Last7, Last30, Custom };
struct FilterSettings {
    ntfs::ItemKind kind = ntfs::ItemKind::All;
    ntfs::DateField dateField = ntfs::DateField::Modified;
    DatePeriod period = DatePeriod::Any;
    std::optional<SYSTEMTIME> from, to;
    std::wstring minimum, maximum;
};

ntfs::Filter compileFilter(std::wstring query, const FilterSettings& settings, std::wstring_view extensions = {});
bool editViewOptions(HWND owner, ViewOptions& settings, std::vector<std::wstring>& excluded);
bool editFilters(HWND owner, FilterSettings& settings, bool treeMode, fw3::ui::Theme theme);
