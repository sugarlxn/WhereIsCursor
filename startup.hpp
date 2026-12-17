#pragma once
#include <windows.h>
#include <string>
#include <vector>
namespace Startup {
constexpr auto runKey=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr auto valueName=L"PointerLiftNative";
inline std::wstring command() {
    std::vector<wchar_t> file(32768);
    DWORD n=GetModuleFileNameW(nullptr,file.data(),DWORD(file.size()));
    if(!n || n>=file.size()) return {};
    return L"\""+std::wstring(file.data(),n)+L"\"";
}
inline bool checked(HKEY root=HKEY_CURRENT_USER,const wchar_t* path=runKey) {
    DWORD bytes=0;
    if(RegGetValueW(root,path,valueName,RRF_RT_REG_SZ,nullptr,nullptr,&bytes)!=ERROR_SUCCESS ||
       bytes<2 || bytes>65536) return false;
    std::vector<wchar_t> text(bytes/sizeof(wchar_t)+1);
    return RegGetValueW(root,path,valueName,RRF_RT_REG_SZ,nullptr,text.data(),&bytes)==ERROR_SUCCESS &&
        _wcsicmp(text.data(),command().c_str())==0;
}
inline LSTATUS set(bool enable,HKEY root=HKEY_CURRENT_USER,const wchar_t* path=runKey) {
    HKEY key=nullptr;
    LSTATUS error=enable?RegCreateKeyExW(root,path,0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr):
        RegOpenKeyExW(root,path,0,KEY_SET_VALUE,&key);
    if(error!=ERROR_SUCCESS) return !enable && error==ERROR_FILE_NOT_FOUND?ERROR_SUCCESS:error;
    if(enable) {
        auto cmd=command();
        error=cmd.empty()?ERROR_INVALID_DATA:RegSetValueExW(key,valueName,0,REG_SZ,
             (const BYTE*)cmd.c_str(),DWORD((cmd.size()+1)*sizeof(wchar_t)));
    } else {
        error=RegDeleteValueW(key,valueName);
        if(error==ERROR_FILE_NOT_FOUND) error=ERROR_SUCCESS;
    }
    RegCloseKey(key);return error;
}
}
