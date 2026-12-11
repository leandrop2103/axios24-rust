#include "file_dialogs.hpp"

#include <windows.h>
#include <commdlg.h>
#include <shobjidl.h>
#include <shellapi.h>

#include <algorithm>
#include <cctype>

namespace axios24 {

namespace {

std::wstring u8_to_w(const std::string& s) {
    if (s.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (needed <= 1) return {};
    std::wstring out(static_cast<size_t>(needed - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), needed);
    return out;
}

std::string w_to_u8(const std::wstring& w) {
    if (w.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return {};
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, out.data(), needed, nullptr, nullptr);
    return out;
}

} // namespace

std::optional<std::string> dialog_open_scn_file() {
    wchar_t file_buf[MAX_PATH * 4] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = GetActiveWindow();
    ofn.lpstrFilter = L"Duonn Axios 24 Scene (*.scn)\0*.scn\0Todos os Arquivos (*.*)\0*.*\0";
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = MAX_PATH * 4;
    ofn.lpstrTitle = L"Importar Cena Oficial Axios 24 (.scn)";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        return w_to_u8(file_buf);
    }
    return std::nullopt;
}

std::optional<std::string> dialog_save_scn_file(const std::string& default_filename) {
    wchar_t file_buf[MAX_PATH * 4] = {};
    std::wstring def_w = u8_to_w(default_filename);
    if (!def_w.empty() && def_w.size() < MAX_PATH * 3) {
        wcsncpy(file_buf, def_w.c_str(), MAX_PATH * 3);
    }
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = GetActiveWindow();
    ofn.lpstrFilter = L"Duonn Axios 24 Scene (*.scn)\0*.scn\0";
    ofn.lpstrDefExt = L"scn";
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = MAX_PATH * 4;
    ofn.lpstrTitle = L"Exportar Cena Oficial Axios 24 (.scn)";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetSaveFileNameW(&ofn)) {
        return w_to_u8(file_buf);
    }
    return std::nullopt;
}

std::vector<std::string> dialog_open_wav_files() {
    std::vector<wchar_t> file_buf(65536, L'\0');
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = GetActiveWindow();
    ofn.lpstrFilter = L"Áudio WAV Multitrack (*.wav)\0*.wav;*.WAV\0";
    ofn.lpstrFile = file_buf.data();
    ofn.nMaxFile = static_cast<DWORD>(file_buf.size());
    ofn.lpstrTitle = L"Selecione até 24 faixas WAV (ou 1 WAV multicanal)";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_NOCHANGEDIR;

    std::vector<std::string> result;
    if (!GetOpenFileNameW(&ofn)) {
        return result;
    }

    const wchar_t* p = file_buf.data();
    std::wstring first(p);
    p += first.size() + 1;
    if (*p == L'\0') {
        result.push_back(w_to_u8(first));
    } else {
        while (*p != L'\0') {
            std::wstring name(p);
            std::wstring full = first;
            if (!full.empty() && full.back() != L'\\' && full.back() != L'/') {
                full.push_back(L'\\');
            }
            full += name;
            result.push_back(w_to_u8(full));
            p += name.size() + 1;
        }
        std::sort(result.begin(), result.end());
    }
    return result;
}

std::optional<std::string> dialog_pick_folder() {
    HRESULT hr_co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IFileOpenDialog* pfd = nullptr;
    std::optional<std::string> chosen;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pfd))) && pfd) {
        DWORD opts = 0;
        if (SUCCEEDED(pfd->GetOptions(&opts))) {
            pfd->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR);
        }
        pfd->SetTitle(L"Selecione a pasta com as faixas .WAV do Multitrack");
        if (SUCCEEDED(pfd->Show(GetActiveWindow()))) {
            IShellItem* psi = nullptr;
            if (SUCCEEDED(pfd->GetResult(&psi)) && psi) {
                PWSTR pszPath = nullptr;
                if (SUCCEEDED(psi->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath) {
                    chosen = w_to_u8(pszPath);
                    CoTaskMemFree(pszPath);
                }
                psi->Release();
            }
        }
        pfd->Release();
    }
    if (SUCCEEDED(hr_co)) {
        CoUninitialize();
    }
    return chosen;
}

bool read_binary_file_utf8(const std::string& path, std::vector<unsigned char>& out_bytes) {
    std::wstring wpath = u8_to_w(path);
    HANDLE h = CreateFileW(wpath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0) {
        CloseHandle(h);
        return false;
    }
    out_bytes.resize(static_cast<size_t>(sz.QuadPart));
    DWORD rd = 0;
    if (!out_bytes.empty()) {
        if (!ReadFile(h, out_bytes.data(), static_cast<DWORD>(out_bytes.size()), &rd, nullptr)) {
            CloseHandle(h);
            return false;
        }
        out_bytes.resize(rd);
    }
    CloseHandle(h);
    return true;
}

bool write_binary_file_utf8(const std::string& path, const std::vector<unsigned char>& bytes) {
    std::wstring wpath = u8_to_w(path);
    HANDLE h = CreateFileW(wpath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    BOOL ok = TRUE;
    if (!bytes.empty()) {
        ok = WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &wr, nullptr);
    }
    CloseHandle(h);
    return ok && wr == bytes.size();
}

std::vector<std::string> list_wav_files_in_folder(const std::string& folder_path) {
    std::vector<std::string> files;
    std::wstring dir_w = u8_to_w(folder_path);
    if (dir_w.empty()) return files;
    if (dir_w.back() != L'\\' && dir_w.back() != L'/') dir_w.push_back(L'\\');
    std::wstring pattern = dir_w + L"*";

    WIN32_FIND_DATAW fd{};
    HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) return files;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            std::wstring fn(fd.cFileName);
            if (fn.size() >= 4) {
                std::wstring ext = fn.substr(fn.size() - 4);
                for (wchar_t& wc : ext) wc = static_cast<wchar_t>(towlower(wc));
                if (ext == L".wav") {
                    files.push_back(w_to_u8(dir_w + fn));
                }
            }
        }
    } while (FindNextFileW(hFind, &fd));
    FindClose(hFind);
    std::sort(files.begin(), files.end());
    return files;
}

void open_url_in_browser(const std::string& url) {
    std::wstring wurl = u8_to_w(url);
    ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

} // namespace axios24
