// Tiny RAII registry helpers shared by the APO and aeq.exe.
#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace aeqwin {

class RegKey {
public:
    RegKey() = default;
    ~RegKey() { close(); }
    RegKey(const RegKey&) = delete;
    RegKey& operator=(const RegKey&) = delete;
    RegKey(RegKey&& o) noexcept : h_(o.h_) { o.h_ = nullptr; }
    RegKey& operator=(RegKey&& o) noexcept {
        if (this != &o) { close(); h_ = o.h_; o.h_ = nullptr; }
        return *this;
    }

    LSTATUS open(HKEY root, const std::wstring& path, REGSAM sam = KEY_READ) {
        close();
        return RegOpenKeyExW(root, path.c_str(), 0, sam | KEY_WOW64_64KEY, &h_);
    }
    // backupRestore: bypass the key's ACL using SeBackup/SeRestore privileges
    // (needed for MMDevices keys, which are owned by the audio service).
    LSTATUS create(HKEY root, const std::wstring& path, REGSAM sam = KEY_READ | KEY_WRITE,
                   bool backupRestore = false) {
        close();
        return RegCreateKeyExW(root, path.c_str(), 0, nullptr,
                               backupRestore ? REG_OPTION_BACKUP_RESTORE : REG_OPTION_NON_VOLATILE,
                               sam | KEY_WOW64_64KEY, nullptr, &h_, nullptr);
    }
    void close() {
        if (h_) RegCloseKey(h_);
        h_ = nullptr;
    }
    explicit operator bool() const { return h_ != nullptr; }
    HKEY get() const { return h_; }

    bool getString(const wchar_t* name, std::wstring& out) const {
        DWORD type = 0, size = 0;
        if (RegQueryValueExW(h_, name, nullptr, &type, nullptr, &size) != ERROR_SUCCESS) return false;
        if (type != REG_SZ && type != REG_EXPAND_SZ) return false;
        std::wstring s(size / sizeof(wchar_t) + 1, L'\0');
        if (RegQueryValueExW(h_, name, nullptr, nullptr, reinterpret_cast<BYTE*>(&s[0]), &size) != ERROR_SUCCESS)
            return false;
        s.resize(wcsnlen(s.c_str(), s.size()));
        out = s;
        return true;
    }
    bool getDword(const wchar_t* name, DWORD& out) const {
        DWORD type = 0, size = sizeof(DWORD), v = 0;
        if (RegQueryValueExW(h_, name, nullptr, &type, reinterpret_cast<BYTE*>(&v), &size) != ERROR_SUCCESS ||
            type != REG_DWORD)
            return false;
        out = v;
        return true;
    }
    bool getMultiString(const wchar_t* name, std::vector<std::wstring>& out) const {
        DWORD type = 0, size = 0;
        if (RegQueryValueExW(h_, name, nullptr, &type, nullptr, &size) != ERROR_SUCCESS || type != REG_MULTI_SZ)
            return false;
        std::vector<wchar_t> buf(size / sizeof(wchar_t) + 2, L'\0');
        if (RegQueryValueExW(h_, name, nullptr, nullptr, reinterpret_cast<BYTE*>(buf.data()), &size) != ERROR_SUCCESS)
            return false;
        out.clear();
        for (const wchar_t* p = buf.data(); *p; p += wcslen(p) + 1) out.emplace_back(p);
        return true;
    }
    // Raw value (any type) — for backups.
    bool getRaw(const wchar_t* name, DWORD& type, std::vector<BYTE>& data) const {
        DWORD size = 0;
        if (RegQueryValueExW(h_, name, nullptr, &type, nullptr, &size) != ERROR_SUCCESS) return false;
        data.resize(size);
        return RegQueryValueExW(h_, name, nullptr, &type, data.data(), &size) == ERROR_SUCCESS;
    }
    bool has(const wchar_t* name) const {
        return RegQueryValueExW(h_, name, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    }

    LSTATUS setString(const wchar_t* name, const std::wstring& v) {
        return RegSetValueExW(h_, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(v.c_str()),
                              static_cast<DWORD>((v.size() + 1) * sizeof(wchar_t)));
    }
    LSTATUS setDword(const wchar_t* name, DWORD v) {
        return RegSetValueExW(h_, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), sizeof v);
    }
    LSTATUS setMultiString(const wchar_t* name, const std::vector<std::wstring>& v) {
        std::wstring buf;
        for (const auto& s : v) { buf += s; buf.push_back(L'\0'); }
        buf.push_back(L'\0');
        return RegSetValueExW(h_, name, 0, REG_MULTI_SZ, reinterpret_cast<const BYTE*>(buf.data()),
                              static_cast<DWORD>(buf.size() * sizeof(wchar_t)));
    }
    LSTATUS setRaw(const wchar_t* name, DWORD type, const std::vector<BYTE>& data) {
        return RegSetValueExW(h_, name, 0, type, data.data(), static_cast<DWORD>(data.size()));
    }
    LSTATUS remove(const wchar_t* name) { return RegDeleteValueW(h_, name); }

    std::vector<std::wstring> subkeys() const {
        std::vector<std::wstring> out;
        wchar_t name[256];
        for (DWORD i = 0;; ++i) {
            DWORD len = 256;
            if (RegEnumKeyExW(h_, i, name, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            out.emplace_back(name, len);
        }
        return out;
    }
    std::vector<std::wstring> valueNames() const {
        std::vector<std::wstring> out;
        wchar_t name[512];
        for (DWORD i = 0;; ++i) {
            DWORD len = 512;
            if (RegEnumValueW(h_, i, name, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            out.emplace_back(name, len);
        }
        return out;
    }

private:
    HKEY h_ = nullptr;
};

inline bool iequals(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()),
                                TRUE) == CSTR_EQUAL;
}

inline std::wstring toLower(std::wstring s) {
    for (auto& c : s) c = static_cast<wchar_t>(towlower(c));
    return s;
}

inline std::string toUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), &s[0], n, nullptr, nullptr);
    return s;
}

inline std::wstring fromUtf8(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &w[0], n);
    return w;
}

// Read a whole (small) file. Shares read/write/delete so editors can save meanwhile.
inline bool readFileUtf8(const std::wstring& path, std::string& out, FILETIME* lastWrite = nullptr,
                         DWORD maxBytes = 1 << 20) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(h, &size) && size.QuadPart <= maxBytes;
    if (ok && lastWrite) ok = GetFileTime(h, nullptr, nullptr, lastWrite) != 0;
    if (ok) {
        out.assign(static_cast<std::size_t>(size.QuadPart), '\0');
        DWORD got = 0;
        ok = out.empty() || (ReadFile(h, &out[0], static_cast<DWORD>(out.size()), &got, nullptr) && got == out.size());
    }
    CloseHandle(h);
    // Strip UTF-8 BOM (Notepad).
    if (ok && out.size() >= 3 && static_cast<unsigned char>(out[0]) == 0xEF &&
        static_cast<unsigned char>(out[1]) == 0xBB && static_cast<unsigned char>(out[2]) == 0xBF)
        out.erase(0, 3);
    return ok;
}

inline bool writeFileUtf8(const std::wstring& path, const std::string& data) {
    // Write to a temp file and rename: the APO never sees a half-written profile.
    const std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const bool ok = WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &written, nullptr) &&
                    written == data.size();
    CloseHandle(h);
    if (!ok) { DeleteFileW(tmp.c_str()); return false; }
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

}  // namespace aeqwin
