#pragma once
#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <stdexcept>
#include <string>
inline std::filesystem::path checked_archive_path(std::wstring name) {
 std::replace(name.begin(),name.end(),L'\\',L'/'); if(name.empty() || name.front()==L'/') throw std::runtime_error("Unsafe ZIP path");
 std::filesystem::path p; size_t start=0;
 while(start<name.size()) { size_t end=name.find(L'/',start); if(end==std::wstring::npos) end=name.size(); auto part=name.substr(start,end-start); start=end+1;
  if(part.empty() || part==L"." || part==L".." || part.back()==L'.' || part.back()==L' ' || part.find_first_of(L"<>:\"|?*")!=std::wstring::npos) throw std::runtime_error("Unsafe ZIP path");
  for(auto c:part) if(c<32) throw std::runtime_error("Unsafe ZIP path");
  auto base=part.substr(0,part.find(L'.')); for(auto& ch:base)ch=static_cast<wchar_t>(towlower(ch)); if(base==L"con"||base==L"prn"||base==L"aux"||base==L"nul" || (base.size()==4 && (base.substr(0,3)==L"com"||base.substr(0,3)==L"lpt") && base[3]>=L'1' && base[3]<=L'9')) throw std::runtime_error("Reserved Windows filename");
  p/=part;
 } return p;
}
