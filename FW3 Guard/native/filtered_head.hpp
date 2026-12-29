#pragma once
#include "filter_policy.hpp"
#include "host_name.hpp"

#include <vector>

namespace fw3::guard {
namespace head_filter {
inline bool static_cdn(std::string_view host) {
    for (auto known:{"fonts.googleapis.com","fonts.gstatic.com","ajax.googleapis.com","cdnjs.cloudflare.com",
                     "cdn.jsdelivr.net","unpkg.com","cdn.tailwindcss.com",
                     "s.pstatic.net","ssl.pstatic.net","static.cdninstagram.com","i.ytimg.com"})
        if (host==known) return true;
    return false;
}
constexpr std::string_view spaces = " \t\n\r\f";
inline bool blocked(std::string_view tag, std::string_view attrs, std::string_view host,
                    const FilterPolicy& policy, Hints* hints) {
    std::string_view url, rel, as;
    bool script=tag=="script", protectedTag=false;
    constexpr std::string_view terminators = " \t\n\r\f=/>";
    while (!attrs.empty()) {
        const auto start=attrs.find_first_not_of(spaces);
        if (start==attrs.npos || attrs.substr(start)=="/") break;
        attrs.remove_prefix(start);
        const auto end=attrs.find_first_of(terminators);
        if (end==0) return false;
        const auto name=ascii_lower(attrs.substr(0,end));
        if (name=="integrity" || name=="id") protectedTag=true;
        if (name.starts_with("on") || name=="nonce" ||
            name=="blocking" || name=="data-cfasync") return false;
        if (end==attrs.npos) break;
        const auto equals=attrs.find_first_not_of(spaces,end);
        if (equals==attrs.npos) break;
        attrs.remove_prefix(equals);
        if (attrs.front()!='=') continue;
        const auto pos=attrs.find_first_not_of(spaces,1);
        if (pos==attrs.npos) return false;
        attrs.remove_prefix(pos);
        const bool quoted=attrs.front()=='"' || attrs.front()=='\'';
        const auto stop=quoted ? attrs.find(attrs.front(),1) : attrs.find_first_of(spaces);
        if (quoted && stop==attrs.npos) return false;
        const auto value=attrs.substr(quoted?1:0,stop-(quoted?1:0));
        if (name==(script?"src":"href")) {
            if (!url.empty()) return false;
            url=value;
        } else if (name=="rel") rel=value;
        else if (name=="as") as=value;
        else if (script && name=="type" && value!="text/javascript" && value!="application/javascript" &&
                 value!="module") return false;
        if (stop==attrs.npos) break;
        attrs.remove_prefix(stop+(quoted?1:0));
    }
    if (!script && rel!="stylesheet" && rel!="preload" && rel!="modulepreload" && rel!="prefetch" &&
        rel!="dns-prefetch" && rel!="preconnect") return false;
    if (url.starts_with("https://")) url.remove_prefix(8);
    else if (url.starts_with("//")) url.remove_prefix(2);
    else return false;
    if (url.find_first_of(" \r\n\t\\#")!=url.npos || url.size()>2048) return false;
    const auto slash=url.find('/');
    const auto target=slash==url.npos ? std::string_view("/") : url.substr(slash);
    const auto destination=ascii_lower(url.substr(0,slash));
    if (!valid_hostname(destination) || destination==host || destination.find('.')==destination.npos) return false;
    const auto action=policy.connect_action(destination);
    const bool removable=!protectedTag && rel!="stylesheet";
    if (action==ConnectAction::block) return removable;
    if (action!=ConnectAction::inspect) return false;
    const bool connect=rel=="preconnect" || rel=="dns-prefetch";
    const auto type=script || rel=="modulepreload" ? ResourceType::script :
                    filter_resource(rel=="stylesheet" ? "style" : as,{});
    if (policy.request_decision(destination,target,true,{host,type,RequestParty::unknown}).block)
        return removable && !connect && target.find('&')==target.npos;
    if (!hints || rel=="prefetch" || policy.has_app_inspection_exception(destination)) return false;
    const bool cdn=static_cdn(destination);
    if (!cdn && (!destination.ends_with("."+std::string(host)) ||
        destination.find_first_not_of("0123456789.")==destination.npos)) return false;
    const unsigned priority=rel=="stylesheet" || as=="style" || as=="font" ? 4u :
        script || rel=="modulepreload" ? 3u : rel=="dns-prefetch" ? 0u : 1u;
    for (auto& hint:*hints) if (hint.host==destination) {
        hint.priority=std::max(priority,hint.priority);
        hint.tls |= cdn && rel!="dns-prefetch";
        return false;
    }
    if (hints->size()<16) hints->push_back({destination,cdn && rel!="dns-prefetch",priority});
    return false;
}
} // namespace head_filter

// Work only on complete tags in the unforwarded part of the document head. Do not touch inline
// JavaScript, JSON, comments or templates. Abandon ambiguous markup unchanged.
inline std::size_t prune_head(std::string& html, std::size_t end, std::string_view host, const FilterPolicy& policy,
                              head_filter::Hints* hints=nullptr, std::size_t start=0,
                              std::size_t* boundary=nullptr) {
    head_filter::Hints found;
    if (!end || end>html.size()) return 0;
    const auto raw=std::string_view(html).substr(0,end);
    // Memoize only edit offsets and static host hints, never the source markup.
    std::string key;
    if (hints && !start && !boundary && end<=128*1024 && webCache.active()) {
        key=fingerprint(raw);
        if (!key.empty()) key.append(host);
    }
    const auto apply=[&](const auto& cuts) {
        std::size_t write=0,read=0;
        for (const auto& [begin,finish]:cuts) {
            html.replace(write,begin-read,html,read,begin-read);
            write+=begin-read;
            read=finish;
        }
        if (boundary) *boundary-=read-write;
        html.erase(write,read-write);
        return read-write;
    };
    const auto& memo=policy.memo();
    if (!key.empty()) {
        head_filter::Plan saved;
        {
            std::lock_guard lock(memo.mutex);
            memo.check_epoch();
            if (const auto it=memo.plans.find(key);it!=memo.plans.end()) saved=it->second;
        }
        if (!saved.cuts.empty()) {
            ++planHits;
            *hints=std::move(saved.hints);
            return apply(saved.cuts);
        }
    }
    const auto lower=ascii_lower(raw);
    if (lower.find("<base")!=lower.npos || lower.find("content-security-policy")!=lower.npos ||
        lower.find("<noscript")!=lower.npos || lower.find("<template")!=lower.npos) return 0;
    std::vector<std::pair<std::size_t,std::size_t>> cuts;
    std::size_t p=start, safe=start;
    unsigned checked=0;
    while ((p=lower.find('<',p))!=lower.npos) {
        if (lower.compare(p,4,"<!--")==0) {
            const auto stop=lower.find("-->",p+4);
            if (stop==lower.npos) { if (boundary) break; return 0; }
            safe=p=stop+3;
            continue;
        }
        const auto n=lower.find_first_of(" \t\n\r\f/>",p+1);
        if (n==lower.npos) { if (boundary) break; return 0; }
        const auto name=std::string_view(lower).substr(p+1,n-p-1);
        if (name!="!doctype" && name!="html" && name!="head" && name!="meta" && name!="link" &&
            name!="script" && name!="style" && name!="title") return 0;
        char quote=0;
        auto last=n;
        for (;last<end;++last) {
            const auto c=lower[last];
            if (quote) { if (c==quote) quote=0; }
            else if (c=='"' || c=='\'') quote=c;
            else if (c=='>') break;
            else if (c=='<') return 0;
        }
        if (last==end) { if (boundary) break; return 0; }
        auto next=last+1;
        bool empty=true;
        if (name=="script" || name=="style" || name=="title") {
            const auto closing="</"+std::string(name)+">";
            const auto close=lower.find(closing,next);
            if (close==lower.npos && boundary) break;
            if (close==lower.npos || lower.find("</"+std::string(name),next)!=close) return 0;
            empty=raw.substr(next,close-next).find_first_not_of(head_filter::spaces)==raw.npos;
            next=close+closing.size();
        }
        if (empty && (name=="script" || name=="link") && ++checked<=128 &&
            head_filter::blocked(name,raw.substr(n,last-n),host,policy,hints ? &found : nullptr)) cuts.emplace_back(p,next);
        safe=p=next;
    }
    if (boundary) *boundary=safe;
    if (!key.empty() && !cuts.empty()) {
        std::lock_guard lock(memo.mutex);
        if (memo.plans.size()>=128) memo.plans.erase(memo.plans.begin());
        memo.plans.emplace(key,head_filter::Plan{cuts,found});
    }
    if (hints) *hints=std::move(found);
    return cuts.empty() ? 0 : apply(cuts);
}
} // namespace fw3::guard
