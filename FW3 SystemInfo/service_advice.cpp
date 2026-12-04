#include "service_advice.hpp"

#include <algorithm>

namespace sysinfo {
namespace {

enum class SourceDoc {
    windows_iot, per_user, defender_core, message_queue, office, intel_tuning,
    chrome, rustdesk, adguard, everything, proton, nvidia_frameview, legacy_browser,
    hotpatch, intel_manageability, hancom_update, pluton, local
};

struct CatalogEntry {
    View name;
    ServiceImpact impact;
    SourceDoc source;
    View note;
};

constexpr CatalogEntry catalog[]{
#include "service_advice_data.inc"
};

View url(SourceDoc doc) {
    switch (doc) {
    case SourceDoc::windows_iot: return L"https://learn.microsoft.com/windows/iot/iot-enterprise/optimize/services";
    case SourceDoc::per_user: return L"https://learn.microsoft.com/windows/application-management/per-user-services-in-windows";
    case SourceDoc::defender_core: return L"https://learn.microsoft.com/en-us/defender-endpoint/microsoft-defender-core-service-overview";
    case SourceDoc::message_queue: return L"https://learn.microsoft.com/en-us/troubleshoot/windows-server/networking/service-overview-and-network-port-requirements#message-queuing";
    case SourceDoc::office: return L"https://support.microsoft.com/en-us/office/lifecycle/end-of-support-for-the-microsoft-store-installation-type-of-microsoft-365-apps";
    case SourceDoc::intel_tuning: return L"https://www.intel.com/content/www/us/en/support/articles/000102775/processors.html";
    case SourceDoc::chrome: return L"https://support.google.com/chrome/answer/14697318";
    case SourceDoc::rustdesk: return L"https://rustdesk.com/blog/rustdesk-unattended-access-setup/";
    case SourceDoc::adguard: return L"https://adguard.com/kb/adguard-for-windows/settings/app-settings/network-settings/";
    case SourceDoc::everything: return L"https://www.voidtools.com/support/everything/everything_service/";
    case SourceDoc::proton: return L"https://protonvpn.com/support/install-windows-vpn";
    case SourceDoc::nvidia_frameview:
        return L"https://www.nvidia.com/content/dam/en-zz/Solutions/GeForce/technologies/frameview/frameview-user-guide-1-1-web.pdf";
    case SourceDoc::legacy_browser:
        return L"https://learn.microsoft.com/windows-server/storage/file-server/troubleshoot/smbv1-not-installed-by-default-in-windows#explorer-network-browsing";
    case SourceDoc::hotpatch:
        return L"https://learn.microsoft.com/windows/deployment/windows-autopatch/manage/windows-autopatch-hotpatch-updates#step-6-check-windows-logs-for-any-hotpatch-errors";
    case SourceDoc::intel_manageability:
        return L"https://software.intel.com/sites/manageability/AMT_Implementation_and_Reference_Guide/WordDocuments/intelmewmiprovider.htm";
    case SourceDoc::hancom_update:
        return L"https://support.hancom.com/c7ffec9d-afce-46b9-bde8-1820066bf3c4";
    case SourceDoc::pluton:
        return L"https://learn.microsoft.com/windows/security/hardware-security/pluton/microsoft-pluton-security-processor";
    case SourceDoc::local: return {};
    }
    return {};
}

View default_note(const CatalogEntry& item) {
    if (item.source == SourceDoc::windows_iot) {
        if (item.impact == ServiceImpact::conditional)
            return L"사용 중인 기능이 등록 설명과 관련된 경우 중지하면 그 기능에 영향이 있습니다.";
        if (item.impact == ServiceImpact::high)
            return L"Microsoft의 IoT 서비스 안내에서 유지 권고 대상으로 분류합니다. 영향 범위는 등록 설명을 함께 확인하세요.";
    }
    if (item.source == SourceDoc::per_user)
        return L"이 사용자의 세션에 제공하는 기능에 영향이 있을 수 있습니다.";
    return L"공개 근거에서 중지 영향을 확인하기 어렵습니다.";
}

const CatalogEntry* lookup(View name) {
    const auto item = std::ranges::find_if(catalog, [name](const auto& entry) { return equal(entry.name, name); });
    return item != std::end(catalog) ? item : nullptr;
}

bool valid_version_suffix(View version) {
    if (version.empty() || version.front() == L'.' || version.back() == L'.') return false;
    return std::ranges::all_of(version, [](wchar_t ch) { return (ch >= L'0' && ch <= L'9') || ch == L'.'; });
}

} // namespace

ServiceAdvice service_advice(View name, DWORD service_type) {
    const auto* item = lookup(name);
    if (!item && (service_type & SERVICE_USERSERVICE_INSTANCE)) {
        const auto separator = name.rfind(L'_');
        if (separator != View::npos && separator + 1 < name.size()) item = lookup(name.substr(0, separator));
    }
    if (!item) {
        for (const View versioned : {View(L"GoogleUpdaterInternalService"), View(L"GoogleUpdaterService")}) {
            if (name.size() > versioned.size() && equal(name.substr(0, versioned.size()), versioned) &&
                valid_version_suffix(name.substr(versioned.size()))) {
                item = lookup(versioned);
                break;
            }
        }
    }
    if (!item) return {ServiceImpact::unverified, L"이 서비스의 중지 영향은 아직 확인되지 않았습니다.", {}, false};
    return {item->impact, item->note.empty() ? default_note(*item) : item->note, url(item->source), true};
}

View service_impact_name(ServiceImpact impact) {
    switch (impact) {
    case ServiceImpact::low: return L"low";
    case ServiceImpact::conditional: return L"conditional";
    case ServiceImpact::high: return L"high";
    case ServiceImpact::critical: return L"critical";
    case ServiceImpact::unverified: return L"unverified";
    }
    return {};
}

View service_impact_label(ServiceImpact impact) {
    switch (impact) {
    case ServiceImpact::low: return L"낮음";
    case ServiceImpact::conditional: return L"기능 의존";
    case ServiceImpact::high: return L"높음";
    case ServiceImpact::critical: return L"시스템 핵심";
    case ServiceImpact::unverified: return L"근거 부족";
    }
    return {};
}

View service_advice_basis(const ServiceAdvice& advice) {
    return !advice.source.empty() ? L"official-documentation" : advice.reviewed ? L"registered-description" : L"unverified";
}

} // namespace sysinfo
