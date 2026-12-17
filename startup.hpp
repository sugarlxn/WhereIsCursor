#pragma once
#include <windows.h>
#include <string>
#include <vector>
namespace Startup {
constexpr auto runKey=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr auto valueName=L"WhereIsCursor";
constexpr auto legacyValueName=L"PointerLiftNative";
inline std::wstring command(const wchar_t* sibling=nullptr) {
    std::vector<wchar_t> file(32768);
    DWORD n=GetModuleFileNameW(nullptr,file.data(),DWORD(file.size()));
    if(!n || n>=file.size()) return {};
    std::wstring path(file.data(),n);
    if(sibling) {
        auto separator=path.find_last_of(L"\\/");
        if(separator==std::wstring::npos) return {};
        path.resize(separator+1);
        path+=sibling;
    }
    return L"\""+path+L"\"";
}
inline bool matches(HKEY root,const wchar_t* path,const wchar_t* name,const std::wstring& expected) {
    if(expected.empty()) return false;
    DWORD bytes=0;
    if(RegGetValueW(root,path,name,RRF_RT_REG_SZ,nullptr,nullptr,&bytes)!=ERROR_SUCCESS ||
       bytes<2 || bytes>65536) return false;
    std::vector<wchar_t> text(bytes/sizeof(wchar_t)+1);
    return RegGetValueW(root,path,name,RRF_RT_REG_SZ,nullptr,text.data(),&bytes)==ERROR_SUCCESS &&
        _wcsicmp(text.data(),expected.c_str())==0;
}
inline bool checked(HKEY root=HKEY_CURRENT_USER,const wchar_t* path=runKey) {
    return matches(root,path,valueName,command());
}
inline LSTATUS set(bool enable,HKEY root=HKEY_CURRENT_USER,const wchar_t* path=runKey) {
    HKEY key=nullptr;
    LSTATUS error=enable?RegCreateKeyExW(root,path,0,nullptr,0,KEY_SET_VALUE|KEY_QUERY_VALUE,nullptr,&key,nullptr):
        RegOpenKeyExW(root,path,0,KEY_SET_VALUE,&key);
    if(error!=ERROR_SUCCESS) return !enable && error==ERROR_FILE_NOT_FOUND?ERROR_SUCCESS:error;
    if(enable) {
        auto cmd=command();
        error=cmd.empty()?ERROR_INVALID_DATA:RegSetValueExW(key,valueName,0,REG_SZ,
             (const BYTE*)cmd.c_str(),DWORD((cmd.size()+1)*sizeof(wchar_t)));
        if(error==ERROR_SUCCESS && matches(key,nullptr,legacyValueName,command(L"PointerLiftNative.exe"))) {
            error=RegDeleteValueW(key,legacyValueName);
            if(error==ERROR_FILE_NOT_FOUND) error=ERROR_SUCCESS;
        }
    } else {
        error=RegDeleteValueW(key,valueName);
        if(error==ERROR_FILE_NOT_FOUND) error=ERROR_SUCCESS;
    }
    RegCloseKey(key);return error;
}
}
