#pragma once
#include <windows.h>
#include <stdio.h>
#include <string>
#include <map>
#include <mutex>

static std::wstring pvr_widen(const char* value)
{
    if (!value) return {};
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value, -1, nullptr, 0);
    if (!count) return {};
    std::wstring result(count, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value, -1, &result[0], count);
    result.pop_back();
    return result;
}

static std::string pvr_narrow(const wchar_t* value)
{
    const int count = WideCharToMultiByte(CP_UTF8, 0, value, -1, nullptr, 0, nullptr, nullptr);
    if (!count) return {};
    std::string result(count, '\0');
    WideCharToMultiByte(CP_UTF8, 0, value, -1, &result[0], count, nullptr, nullptr);
    result.pop_back();
    return result;
}

static const std::wstring& pvr_root()
{
    static const std::wstring root = [] {
        HMODULE module = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCWSTR>(&pvr_root), &module);
        wchar_t buffer[32768] = {};
        const DWORD size = GetModuleFileNameW(module, buffer, 32768);
        if (!size || size >= 32768) return std::wstring();
        std::wstring folder(buffer, size);
        folder.resize(folder.find_last_of(L"\\/"));
        const auto separator = folder.find_last_of(L"\\/");
        if (_wcsicmp(folder.substr(separator + 1).c_str(), L"build") == 0)
            folder.resize(separator);
        return folder;
    }();
    return root;
}

static const wchar_t* pvr_path_w(const wchar_t* relative)
{
    static std::map<std::wstring, std::wstring> paths;
    static std::mutex guard;
    std::lock_guard<std::mutex> lock(guard);
    auto entry = paths.emplace(relative, pvr_root() + L"\\" + relative);
    return entry.first->second.c_str();
}

static const char* pvr_path(const char* relative)
{
    static std::map<std::string, std::string> paths;
    static std::mutex guard;
    std::lock_guard<std::mutex> lock(guard);
    const std::wstring wide = pvr_root() + L"\\" + pvr_widen(relative);
    auto entry = paths.emplace(relative, pvr_narrow(wide.c_str()));
    return entry.first->second.c_str();
}

static DWORD PvrGetFileAttributes(const char* path) { return GetFileAttributesW(pvr_widen(path).c_str()); }
static BOOL PvrDeleteFile(const char* path) { return DeleteFileW(pvr_widen(path).c_str()); }
static BOOL PvrCreateDirectory(const char* path, LPSECURITY_ATTRIBUTES attributes)
{ return CreateDirectoryW(pvr_widen(path).c_str(), attributes); }
static HANDLE PvrCreateFile(const char* path, DWORD access, DWORD sharing, LPSECURITY_ATTRIBUTES attributes,
                            DWORD creation, DWORD flags, HANDLE templateFile)
{ return CreateFileW(pvr_widen(path).c_str(), access, sharing, attributes, creation, flags, templateFile); }
static FILE* PvrFopen(const char* path, const char* mode)
{ return _wfopen(pvr_widen(path).c_str(), pvr_widen(mode).c_str()); }
static HMODULE PvrLoadLibrary(const char* path) { return LoadLibraryW(pvr_widen(path).c_str()); }
