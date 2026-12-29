#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include "wifi.hpp"
#include "network_map.hpp"
#include "Fw3Data.hpp"
#include <wlanapi.h>
#include <algorithm>
#include <memory>
#include <map>

namespace sysinfo::wifi {
using std::to_wstring;
int Radio::channel() const {
    if (mhz == 2484) return 14;
    if (mhz == 5935) return 2;
    return (mhz - (band()==0 ? 2407 : band()==1 ? (mhz < 5000 ? 4000 : 5000) : 5950))/5;
}

static Text frequency_range(const Radio& r) {
    return to_wstring(r.center-r.span()/2)+L"–"+to_wstring(r.center+r.span()/2);
}

Text Item::cell(int col) const {
    auto& r = radio;
    switch (col) {
    case 0: return Text(r.connected ? L"● " : L"") + (r.ssid[0] ? r.ssid : L"(숨김)");
    case 1: return r.band()==0 ? L"2.4 GHz" : r.band()==1 ? L"5 GHz" : L"6 GHz";
    case 2: {
        Text result;
        for (const auto& label:channels) result+=label.text;
        return result;
    }
    case 3: return r.width ? to_wstring(r.width) : L"~20";
    case 4: return to_wstring(r.rssi) + L" dBm";
    case 5: return overlaps ? to_wstring(overlaps)+L"개 · "+summary : L"없음";
    case 6: return vendor.empty() ? L"미확인" : vendor;
    default: return r.mac;
    }
}
Text Item::details() const {
    auto& r = radio;
    constexpr const wchar_t* phys[]{L"?",L"FHSS",L"DSSS",L"IR",L"11a",L"11b",L"11g",L"11n",L"11ac",L"11ad",L"11ax",L"11be"};
    constexpr const wchar_t* security[]{L"개방",L"보호됨",L"RSN",L"WPA2",L"WPA3 SAE",L"WPA2/WPA3",L"OWE"};
    Text connection;
    if (r.connected) {
        connection=L"스캔 시 연결됨   ·   게이트웨이 IPv4 ";
        connection+=r.gateway ? network::address_text(r.gateway) : L"미확인";
        connection+=L"   ·   ";
    }
    return connection + phys[r.phy] + L"   ·   " + security[r.security] +
        L"   ·   품질 " + to_wstring(r.quality) + L"%   ·   기본 채널 " + to_wstring(r.channel()) + L" · " + to_wstring(r.mhz) +
        L" MHz   ·   중심 " + to_wstring(r.center) + L" MHz   ·   점유 " + frequency_range(r) +
        (r.width ? L" MHz" : L" MHz 추정") + L"   ·   비콘 " + to_wstring(r.beacon) + L" TU";
}

SharedBand shared(const Radio& a, const Radio& b) {
    if (a.band()!=b.band() || &a==&b) return {};
    const int low=std::max(a.center-a.span()/2,b.center-b.span()/2);
    const int high=std::min(a.center+a.span()/2,b.center+b.span()/2);
    return high>low ? SharedBand{low,high} : SharedBand{};
}

Text Snapshot::details(size_t index) const {
    const auto& item=items[index];
    const auto& r=item.radio;
    Text text=item.details();
    if (!item.overlaps) return text+L"   ·   겹치는 AP 없음";
    for (const auto& peer:items) {
        const auto& p=peer.radio;
        const auto band=shared(r,p);
        if (!band) continue;
        text+=L"\r\n"+peer.cell(0)+L" ["+p.mac+L"]   ·   채널 "+to_wstring(p.channel())+L" / "+(p.width ? to_wstring(p.width) : L"~20")+
            L" MHz   ·   "+peer.cell(4)+L"   ·   "+to_wstring(band.low)+L"–"+to_wstring(band.high)+
            L" MHz 공유   ·   "+to_wstring(band.width())+L" MHz (선택 폭의 "+
            to_wstring(MulDiv(100,band.width(),r.span()))+L"%)";
        if (!r.width || !p.width) text+=L" 추정";
    }
    return text;
}

namespace {
void record(Item& item,const Item& peer,SharedBand band) {
    const int start=item.radio.center-item.radio.span()/2;
    for (int i=0;i<item.radio.span()/20;++i) {
        const int low=start+20*i;
        if (low<band.high && low+20>band.low) item.shared_channels|=1u<<i;
    }
    ++item.overlaps;
    if (item.overlaps>2) return;
    if (!item.summary.empty()) item.summary+=L", ";
    const auto& p=peer.radio;
    item.summary+=p.ssid[0] && wcscmp(p.ssid,item.radio.ssid)!=0 ? p.ssid : p.mac;
    item.summary+=L" ";
    if (!item.radio.width || !p.width) item.summary+=L"~";
    item.summary+=to_wstring(band.width())+L" MHz ("+
        to_wstring(MulDiv(100,band.width(),item.radio.span()))+L"%)";
}
constexpr auto group = L"FW3 SystemInfo", file = L"WiFiMap";
constexpr ULONGLONG legacy_version = 0x3150464957, version = 0x3250464957;
static_assert(offsetof(Radio,gateway)==340);
struct Header { ULONGLONG magic, time; };
Snapshot prepare(ULONGLONG time, const std::vector<Radio>& rows) {
    Snapshot s{time, {}};
    for (auto& r : rows) {
        Item item{r,network::mac_vendor(r.mac)};
        for (auto& other : s.items) {
            if (auto band=shared(r,other.radio)) {
                record(other,item,band);
                record(item,other,band);
            }
        }
        s.items.push_back(std::move(item));
    }
    for (auto& item:s.items) {
        const auto& r=item.radio;
        const int count=r.span()/20;
        const int center=r.channel()+(r.center-r.mhz)/5;
        for (int i=0;i<count;++i) {
            if (i) {
                if (i==count/2)
                    item.channels.push_back({L" ["+to_wstring(center)+L"] ",true,false});
                else item.channels.push_back({L"·",false,false});
            }
            const int channel=center+4*i-2*(count-1);
            item.channels.push_back({to_wstring(channel),count==1,(item.shared_channels&(1u<<i))!=0});
        }
    }
    return s;
}
void parse_rsn(Radio& r, std::span<const BYTE> data) {
    r.security = 2;
    if (data.size()<8) return;
    data = data.subspan(6);
    // Skip pairwise cipher suites, then read advertised authentication suites.
    if (data.size()<2) return;
    const size_t skip = 2 + 4*(data[0]+256*data[1]);
    if (data.size()<skip+2) return;
    data = data.subspan(skip);
    int count = data[0]+256*data[1];
    data = data.subspan(2);
    bool sae=false, legacy=false;
    while (count-- && data.size()>=4) {
        if (!memcmp(data.data(),"\x00\x0f\xac",3)) {
            const auto type=data[3];
            if (type==18) { r.security=6; return; }
            sae |= type==8 || type==9;
            legacy |= type==2 || type==4 || type==6;
        }
        data=data.subspan(4);
    }
    r.security=sae ? (legacy ? 5 : 4) : legacy ? 3 : 2;
}
void operations(Radio& r, std::span<const BYTE> ies) {
    int ht=0, wide=0, segment=0, eht=0;
    while (ies.size()>=2 && ies[1]<=ies.size()-2) {
        const auto id=ies[0];
        auto p=ies.subspan(2,ies[1]);
        ies=ies.subspan(2+p.size());
        // EHT Operation extension: parameters, basic MCS/NSS, control and channel centers.
        if (id==255 && p.size()>=9 && p[0]==106 && r.band()==2 &&
            (p[1]&1) && (p[6]&7)==4 && abs(p[7]-p[8])==16) eht=p[8];
        if (id==48) parse_rsn(r,p);
        if (id==61 && p.size()>=2) ht=(p[1]&4) ? p[1]&3 : 2;
        if (id==192 && p.size()>=3 && r.band()==1) {
            if (p[0]==1 && !p[2]) { wide=80; segment=p[1]; }
            else if (p[0]==2 || (p[0]==1 && abs(p[1]-p[2])==8)) {
                wide=160; segment=p[0]==2 ? p[1] : p[2];
            } else if (p[0]) ht=0;
        }
        if (id==255 && p.size()>=7 && p[0]==36 && r.band()==2 && (p[3]&2)) {
            size_t offset=7+((p[2]&64)?3:0)+((p[2]&128)?1:0);
            if (p.size()<offset+5) continue;
            p=p.subspan(offset);
            wide=20<<(p[1]&3);
            segment=wide==160 ? p[3] : p[2];
            if (wide==160 && abs(p[2]-p[3])!=8) wide=0;
        }
    }
    if (eht) { wide=320; segment=eht; }
    r.center=r.mhz;
    if (wide && segment) {
        int center=(r.band()==2 ? 5950 : 5000)+5*segment;
        if (abs(center-r.mhz)<=wide/2-10 && (abs(center-r.mhz)+10)%20==0) { r.width=wide; r.center=center; }
    } else if (ht) {
        r.width=ht==2 ? 20 : 40;
        r.center+=ht==1 ? 10 : ht==3 ? -10 : 0;
    }
}

struct Client {
    HANDLE handle{};
    ~Client() { if (handle) WlanCloseHandle(handle,nullptr); }
};
struct Wait {
    GUID id;
    HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    bool failed=false;
    ~Wait() { if(event) CloseHandle(event); }
};
void WINAPI notified(WLAN_NOTIFICATION_DATA* n, void* context) {
    auto& w=*static_cast<Wait*>(context);
    if (n->InterfaceGuid!=w.id || n->NotificationSource!=WLAN_NOTIFICATION_SOURCE_ACM) return;
    if (n->NotificationCode==wlan_notification_acm_scan_complete || n->NotificationCode==wlan_notification_acm_scan_fail) {
        w.failed=n->NotificationCode==wlan_notification_acm_scan_fail;
        SetEvent(w.event);
    }
}
void check(DWORD code) {
    if (code==ERROR_ACCESS_DENIED) fail(L"Windows 설정에서 위치 서비스와 데스크톱 앱 위치 액세스를 확인하세요.",code);
    if (code) win_fail(L"WiFi 스캔",code);
}
template<class T> auto owned(T* p) { return std::unique_ptr<T,decltype(&WlanFreeMemory)>(p,WlanFreeMemory); }
DWORD default_gateway(const GUID& id) {
    NET_LUID luid{};
    MIB_IPFORWARD_TABLE2* routes{};
    if (ConvertInterfaceGuidToLuid(&id,&luid)!=NO_ERROR ||
        GetIpForwardTable2(AF_INET,&routes)!=NO_ERROR) return 0;
    const std::unique_ptr<MIB_IPFORWARD_TABLE2,decltype(&FreeMibTable)> owner(routes,FreeMibTable);
    DWORD best=MAXDWORD, address=0;
    for (ULONG i=0;i<routes->NumEntries;++i) {
        const auto& route=routes->Table[i];
        const DWORD ip=ntohl(route.NextHop.Ipv4.sin_addr.s_addr);
        if (route.InterfaceLuid.Value!=luid.Value || route.DestinationPrefix.PrefixLength ||
            !ip || !route.ValidLifetime || route.Metric>=best) continue;
        best=route.Metric;
        address=ip;
    }
    return address;
}
void collect(const GUID& id, std::map<Text,Radio>& radios) {
    Wait wait{id};
    if (!wait.event) win_fail(L"WiFi 이벤트");
    Client client;
    DWORD v{};
    check(WlanOpenHandle(2,nullptr,&v,&client.handle));
    auto h=client.handle;
    check(WlanRegisterNotification(h,WLAN_NOTIFICATION_SOURCE_ACM,FALSE,notified,&wait,nullptr,nullptr));
    check(WlanScan(h,&id,nullptr,nullptr,nullptr));
    auto result=WaitForSingleObject(wait.event,6500);
    check(WlanRegisterNotification(h,WLAN_NOTIFICATION_SOURCE_NONE,FALSE,nullptr,nullptr,nullptr,nullptr));
    if (result!=WAIT_OBJECT_0 || wait.failed) fail(L"WiFi 스캔이 완료되지 않았습니다. 무선 연결 상태를 확인하세요.");
    void* ptr{};
    DWORD size{};
    WlanQueryInterface(h,&id,wlan_intf_opcode_current_connection,nullptr,&size,&ptr,nullptr);
    auto connection=owned(static_cast<WLAN_CONNECTION_ATTRIBUTES*>(ptr));
    const bool associated=connection && size>=sizeof(*connection) &&
        connection->isState==wlan_interface_state_connected;
    const DWORD gateway=associated ? default_gateway(id) : 0;
    WLAN_BSS_LIST* raw{};
    check(WlanGetNetworkBssList(h,&id,nullptr,dot11_BSS_type_any,FALSE,nullptr,&raw));
    auto list=owned(raw);
    const size_t total=list->dwTotalSize;
    for (DWORD i=0;i<list->dwNumberOfItems;++i) {
        size_t pos=offsetof(WLAN_BSS_LIST,wlanBssEntries)+sizeof(WLAN_BSS_ENTRY)*i;
        if (pos+sizeof(WLAN_BSS_ENTRY)>total) break;
        auto& b=list->wlanBssEntries[i];
        Radio r{};
        r.mhz=static_cast<int>(b.ulChCenterFrequency/1000);
        if (!(r.mhz>=2412 && r.mhz<=2484) && !(r.mhz>=4900 && r.mhz<=7125)) continue;
        auto& name=b.dot11Ssid;
        if (name.uSSIDLength>32) continue;
        if (name.uSSIDLength && name.ucSSID[0]) {
            if (!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,reinterpret_cast<const char*>(name.ucSSID),name.uSSIDLength,r.ssid,32)) {
                for (ULONG j=0;j<name.uSSIDLength;++j) swprintf_s(r.ssid+j*2,3,L"%02X",name.ucSSID[j]);
            }
            for (auto& c:r.ssid) if (c && c<32) c=L' ';
        }
        auto m=b.dot11Bssid;
        swprintf_s(r.mac,L"%02X:%02X:%02X:%02X:%02X:%02X",m[0],m[1],m[2],m[3],m[4],m[5]);
        r.connected=associated && !memcmp(m,connection->wlanAssociationAttributes.dot11Bssid,6);
        if (r.connected) r.gateway=gateway;
        r.rssi=std::clamp<LONG>(b.lRssi,-200,100);
        r.quality=b.uLinkQuality;
        r.phy=static_cast<unsigned>(b.dot11BssPhyType)<=11 ? static_cast<int>(b.dot11BssPhyType) : 0;
        r.security=(b.usCapabilityInformation&16)?1:0;
        r.beacon=b.usBeaconPeriod;
        auto remaining=total-pos;
        if (b.ulIeOffset>remaining || b.ulIeSize>remaining-b.ulIeOffset) continue;
        operations(r,{reinterpret_cast<const BYTE*>(&b)+b.ulIeOffset,b.ulIeSize});
        auto [it,added]=radios.try_emplace(Text(r.mac)+L"/"+to_wstring(r.mhz),r);
        if (!added && (r.connected>it->second.connected || (r.connected==it->second.connected && r.rssi>it->second.rssi))) it->second=r;
    }
}
}
Snapshot scan() {
    Client c;
    DWORD v{};
    check(WlanOpenHandle(2,nullptr,&v,&c.handle));
    WLAN_INTERFACE_INFO_LIST* raw{};
    check(WlanEnumInterfaces(c.handle,nullptr,&raw));
    auto list=owned(raw);
    if (!list->dwNumberOfItems) fail(L"WiFi 어댑터가 없습니다.");
    std::map<Text,Radio> radios;
    Text error;
    bool ok=false;
    for (DWORD i=0;i<list->dwNumberOfItems;++i) {
        try { collect(list->InterfaceInfo[i].InterfaceGuid,radios); ok=true; }
        catch (const Failure& e) { error=e.message; }
    }
    if (!ok || (radios.empty() && !error.empty())) fail(error);
    if (radios.size()>4096) fail(L"WiFi 결과가 너무 많습니다.");
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    Header header{version,filetime_value(now)};
    std::vector<Radio> rows;
    for (auto& pair:radios) rows.push_back(pair.second);
    std::vector<BYTE> bytes(sizeof(header)+rows.size()*sizeof(Radio));
    memcpy(bytes.data(),&header,sizeof(header));
    if (!rows.empty()) memcpy(bytes.data()+sizeof(header),rows.data(),bytes.size()-sizeof(header));
    if (!fw3::data::write(group,file,bytes.data(),static_cast<DWORD>(bytes.size()))) fail(L"WiFi 결과 저장 실패");
    return prepare(header.time,rows);
}
Snapshot load() {
    DWORD size{};
    if (!fw3::data::read(group,file,nullptr,size)) return {};
    if (size<sizeof(Header) || size>sizeof(Header)+4096*sizeof(Radio)) fail(L"WiFi 저장 크기 오류");
    std::vector<BYTE> bytes(size);
    if (!fw3::data::read(group,file,bytes.data(),size) || size!=bytes.size()) fail(L"WiFi 결과 읽기 실패");
    Header h{};
    memcpy(&h,bytes.data(),sizeof(h));
    if (h.magic!=version && h.magic!=legacy_version) fail(L"WiFi 저장 버전 오류");
    const size_t stride=h.magic==legacy_version ? offsetof(Radio,gateway) : sizeof(Radio);
    const size_t payload=size-sizeof(h);
    if (payload%stride || payload/stride>4096) fail(L"WiFi 저장 크기 오류");
    std::vector<Radio> rows(payload/stride);
    for (size_t i=0;i<rows.size();++i)
        memcpy(&rows[i],bytes.data()+sizeof(h)+i*stride,stride);
    for (auto& r:rows)
        if (r.ssid[132] || r.mac[17] || r.phy<0 || r.phy>11 || r.security<0 || r.security>6 ||
            r.mhz<2400 || r.mhz>7125 || r.center<2300 || r.center>7300 || !(r.width==0 || r.width==20 || r.width==40 || r.width==80 || r.width==160 || r.width==320) ||
            r.rssi< -200 || r.rssi>100) fail(L"WiFi 저장 값 오류");
    return prepare(h.time,rows);
}
}
