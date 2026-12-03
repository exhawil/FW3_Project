#pragma once
#include <string>

// Escape one argument for the Windows C runtime command-line parser.
inline std::wstring quote_argument(const std::wstring& value) {
    std::wstring result=L"\"";unsigned slashes=0;
    for(auto c:value) {
        if(c==L'\\'){++slashes;continue;}
        result.append(c==L'"'?2*slashes+1:slashes,L'\\');
        slashes=0;result+=c;
    }
    result.append(2*slashes,L'\\');return result+L"\"";
}
