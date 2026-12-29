#include "accelerator.hpp"
#include "host_name.hpp"
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <charconv>
#include <array>

namespace fw3::guard {
namespace {
std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}
bool number(std::string_view s, std::uint64_t& n) {
    const auto r = std::from_chars(s.data(), s.data()+s.size(), n);
    return r.ec == std::errc{} && r.ptr == s.data()+s.size() && n <= 2147483647;
}
std::size_t cost(const std::string& key, const CachedAsset& data) {
    return key.capacity()+data.validator.capacity()+data.headers.capacity()+data.body.capacity()+sizeof(data)+128;
}
}
std::string fingerprint(std::string_view input) {
    std::string key(32,0);
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,reinterpret_cast<BYTE*>(const_cast<char*>(input.data())),
                   static_cast<ULONG>(input.size()),reinterpret_cast<BYTE*>(key.data()),32)) return {};
    return key;
}
void AssetCache::reset(bool active) {
    ++accelerationEpoch;
    std::lock_guard lock(mutex);
    enabled = active;
    ++generation;
    assets.clear();
    bytes = 0;
}
void AssetCache::invalidate(std::string_view host, std::string_view target) {
    if (!active() || target.find_first_of("?;")!=target.npos) return;
    const auto prefix = std::string(host) + "\n" + std::string(target) + "\n";
    std::lock_guard lock(mutex);
    ++generation;
    for (auto it=assets.begin(); it!=assets.end();) {
        if (it->first.starts_with(prefix)) {
            bytes-=cost(it->first,*it->second);
            it=assets.erase(it);
        } else ++it;
    }
}

CacheKey AssetCache::key(std::string_view host, std::string_view path, std::string_view headers, std::wstring_view app) {
    if (!active() || app.empty() || app.size()>512 || path.size()>2048 || path.find_first_of("?;")!=path.npos ||
        headers.size()>8192) return {};
    // Partition even public resources by executable and every request header,
    // including Origin, Referer, fetch metadata, client hints and encodings.
    auto remaining = headers;
    while (!remaining.empty()) {
        const auto end = remaining.find("\r\n");
        if (end == remaining.npos) return {};
        const auto line = remaining.substr(0,end);
        remaining.remove_prefix(end+2);
        const auto colon = line.find(':');
        if (colon == line.npos) return {};
        const auto name = ascii_lower(line.substr(0,colon));
        if (name!="host" && name!="user-agent" && name!="accept" && name!="accept-encoding" &&
            name!="accept-language" && name!="origin" && name!="referer" && name!="connection" &&
            name!="priority" && name!="upgrade-insecure-requests" && name!="dnt" && !name.starts_with("sec-fetch-") && !name.starts_with("sec-ch-")) return {};
    }
    std::string material(host);
    material += '\n';
    material += path;
    material += '\n';
    const auto prefixSize = material.size();
    material += headers;
    material += '\0';
    material.append(reinterpret_cast<const char*>(app.data()), app.size()*sizeof(wchar_t));
    std::string digest(32,0);
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,reinterpret_cast<BYTE*>(material.data()),
                   static_cast<ULONG>(material.size()),reinterpret_cast<BYTE*>(digest.data()),32)) return {};
    std::lock_guard lock(mutex);
    return {material.substr(0,prefixSize)+digest,generation};
}

std::shared_ptr<const CachedAsset> AssetCache::find(const CacheKey& key, std::uint64_t now) {
    std::lock_guard lock(mutex);
    if (!key || generation!=key.generation || !enabled) return {};
    const auto it = assets.find(key.variant);
    if (it == assets.end()) return {};
    if (now >= it->second->expiry || now < it->second->born) {
        bytes -= cost(it->first,*it->second);
        assets.erase(it);
        return {};
    }
    it->second->used = ++clock;
    return it->second;
}
std::string CachedAsset::response_headers(std::uint64_t now) const {
    return headers+"Content-Length: "+std::to_string(body.size())+"\r\nAge: "+std::to_string(age+(now-born)/1000)+"\r\n\r\n";
}
bool CachedAsset::validated(std::string_view response) const {
    if (validator.empty() || !response.ends_with("\r\n\r\n")) return false;
    response.remove_prefix(response.find("\r\n")+2);
    bool match=false;
    const auto old=ascii_lower(headers);
    while (response!="\r\n") {
        const auto end=response.find("\r\n");
        if (!end || end==response.npos) return false;
        const auto line=response.substr(0,end);
        response.remove_prefix(end+2);
        const auto colon=line.find(':');
        if (colon==line.npos) return false;
        const auto name=ascii_lower(line.substr(0,colon));
        const auto value=trim(line.substr(colon+1));
        if (name=="etag") {
            if (match || value!=validator) return false;
            match=true;
        } else if (name=="cache-control") {
            auto rest=value;
            while (!rest.empty()) {
                const auto comma=rest.find(',');
                const auto item=ascii_lower(trim(rest.substr(0,comma)));
                if (item!="public" && item!="max-age=0" && item!="must-revalidate") return false;
                if (comma==rest.npos) break;
                rest.remove_prefix(comma+1);
            }
        } else if (name=="vary" || name=="strict-transport-security") {
            if (old.find("\r\n"+ascii_lower(line)+"\r\n")==old.npos) return false;
        } else if (name!="date" && name!="age" && name!="server" && name!="cache-status" &&
                   name!="connection" && name!="x-nf-request-id" && name!="content-length") return false;
    }
    return match;
}
std::unique_ptr<CachedAsset> AssetCache::prepare(std::string_view headers, std::string_view filtered, std::size_t removed, std::uint64_t started, std::uint64_t now) {
    if (!removed || headers.size()>16384 || filtered.size()>16384 || !filtered.ends_with("\r\n\r\n") ||
        !filtered.starts_with("HTTP/1.1 200 ") || !headers.ends_with("\r\n\r\n")) return {};
    const auto first = headers.find("\r\n");
    if (first==headers.npos) return {};
    headers.remove_prefix(first+2);
    std::string validator;
    bool explicitAge=false, shared=false, type=false, hasAge=false, hasDate=false;
    std::uint64_t lifetime=0, age=0, sharedLifetime=0, apparent=0;
    while (headers!="\r\n") {
        const auto end=headers.find("\r\n");
        if (!end || end==headers.npos) return {};
        const auto line=headers.substr(0,end);
        headers.remove_prefix(end+2);
        const auto colon=line.find(':');
        if (!colon || colon==line.npos) return {};
        const auto name=ascii_lower(line.substr(0,colon));
        const auto value=trim(line.substr(colon+1));
        if (name=="cache-control") {
            const auto lower=ascii_lower(value);
            auto rest=std::string_view(lower);
            while (!rest.empty()) {
                const auto comma=rest.find(',');
                const auto item=trim(rest.substr(0,comma));
                if (item=="public") shared=true;
                else if (item.starts_with("max-age=")) {
                    if (explicitAge || !number(item.substr(8),lifetime)) return {};
                    explicitAge=true;
                } else if (item.starts_with("s-maxage=")) {
                    if (sharedLifetime || !number(item.substr(9),sharedLifetime) || !sharedLifetime) return {};
                } else if (item!="immutable" && item!="must-revalidate" &&
                           !item.starts_with("stale-while-revalidate=") && !item.starts_with("stale-if-error=")) return {};
                if (comma==rest.npos) break;
                rest.remove_prefix(comma+1);
            }
        } else if (name=="etag") {
            auto tag=value;
            if (tag.starts_with("W/")) tag.remove_prefix(2);
            if (!validator.empty() || tag.size()<2 || tag.size()>256 || tag.front()!='"' || tag.back()!='"') return {};
            for (unsigned char c:tag.substr(1,tag.size()-2)) if (c<33 || c>126 || c=='"') return {};
            validator=value;
        } else if (name=="age") {
            if (hasAge || !number(value,age)) return {};
            hasAge=true;
            continue;
        } else if (name=="date") {
            SYSTEMTIME st{};
            FILETIME ft{}, current{};
            if (hasDate || !WinHttpTimeToSystemTime(std::wstring(value.begin(),value.end()).c_str(),&st) ||
                !SystemTimeToFileTime(&st,&ft)) return {};
            hasDate=true;
            GetSystemTimeAsFileTime(&current);
            auto ticks=[](FILETIME f){return (std::uint64_t(f.dwHighDateTime)<<32)|f.dwLowDateTime;};
            if (ticks(current)>ticks(ft)) apparent=(ticks(current)-ticks(ft))/10000000;
        } else if (name=="content-type") {
            if (type || ascii_lower(trim(value.substr(0,value.find(';'))))!="text/html") return {};
            type=true;
        } else if (name.starts_with("content-security-policy") && ascii_lower(value).find("nonce-")!=value.npos) {
            return {};
        } else if (name=="vary") {
            if (value.find('*')!=value.npos) return {};
        } else if (name=="set-cookie" || name=="set-cookie2" || name=="content-range" || name=="www-authenticate" ||
                   name=="clear-site-data" || name=="content-disposition" || name=="pragma" || name=="location" ||
                   name=="authentication-info" || name=="refresh" || name=="report-to") return {};

    }
    age=std::max(apparent,age+(now-started+999)/1000);
    if (sharedLifetime) lifetime=explicitAge ? std::min(lifetime,sharedLifetime) : sharedLifetime;
    const bool revalidate=explicitAge && !lifetime && !validator.empty();
    if (!shared || !type || (!revalidate && lifetime<=age)) return {};
    // Preserve only the rewritten wire headers. Browser-side storage stays disabled.
    std::string clean;
    while (filtered!="\r\n") {
        const auto pos=filtered.find("\r\n");
        if (pos==filtered.npos || pos==0) return {};
        const auto line=filtered.substr(0,pos);
        const auto name=ascii_lower(line.substr(0,line.find(':')));
        if (name!="age" && name!="content-length") clean.append(line).append("\r\n");
        filtered.remove_prefix(pos+2);
    }
    auto asset=std::make_unique<CachedAsset>();
    asset->born=now;
    asset->age=age;
    asset->expiry=now+1000*(revalidate ? 120 : std::min<std::uint64_t>(lifetime-age,120));
    if (revalidate) asset->validator=std::move(validator);
    asset->headers=std::move(clean);
    asset->removed=removed;
    return asset;
}
bool AssetCache::put(const CacheKey& key,std::unique_ptr<CachedAsset> data,std::uint64_t now) {
    if (!key || !data || !data->removed || data->body.empty() || data->body.size()>maxObject || now>=data->expiry) return false;
    const auto lower=ascii_lower(data->body);
    if (lower.find("nonce=")!=lower.npos || lower.find("csrf")!=lower.npos ||
        lower.find("<form")!=lower.npos || lower.find("access_token")!=lower.npos) return false;
    std::lock_guard lock(mutex);
    if (!enabled || generation!=key.generation || assets.contains(key.variant)) return false;
    const auto size=cost(key.variant,*data);
    while (!assets.empty() && (assets.size()>=512 || bytes+size>budget)) {
        auto victim=std::ranges::min_element(assets,{},[now](const auto& item){
            return item.second->expiry<=now ? std::uint64_t{} : item.second->used;
        });
        bytes-=cost(victim->first,*victim->second);
        assets.erase(victim);
    }
    data->used=++clock;
    assets.emplace(key.variant,std::move(data));
    bytes+=size;
    return true;
}
} // namespace fw3::guard
