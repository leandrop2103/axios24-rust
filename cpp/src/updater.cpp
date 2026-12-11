#include "updater.hpp"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <vector>

namespace axios24 {

namespace {

std::wstring get_current_exe_w() {
    wchar_t buf[MAX_PATH * 4] = {};
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH * 4);
    if (len == 0) return {};
    return std::wstring(buf, len);
}

std::wstring replace_filename_w(const std::wstring& full_path, const std::wstring& new_name) {
    size_t slash = full_path.find_last_of(L"/\\");
    if (slash == std::wstring::npos) return new_name;
    return full_path.substr(0, slash + 1) + new_name;
}

std::optional<std::string> extract_json_str(const std::string& src, const std::string& key) {
    std::string pat = "\"" + key + "\":";
    size_t idx = src.find(pat);
    if (idx == std::string::npos) return std::nullopt;
    size_t pos = idx + pat.size();
    while (pos < src.size() && std::isspace(static_cast<unsigned char>(src[pos]))) ++pos;
    if (pos >= src.size() || src[pos] != '"') return std::nullopt;
    ++pos;

    std::string out;
    bool esc = false;
    while (pos < src.size()) {
        char ch = src[pos++];
        if (esc) {
            switch (ch) {
                case 'n': out.push_back('\n'); break;
                case 'r': break;
                case 't': out.push_back('\t'); break;
                case '\\': out.push_back('\\'); break;
                case '"': out.push_back('"'); break;
                default: out.push_back(ch); break;
            }
            esc = false;
        } else if (ch == '\\') {
            esc = true;
        } else if (ch == '"') {
            return out;
        } else {
            out.push_back(ch);
        }
    }
    return std::nullopt;
}

std::optional<std::string> extract_download_url(const std::string& src) {
    std::vector<std::string> urls;
    size_t pos = 0;
    const std::string pat = "\"browser_download_url\":";
    for (;;) {
        size_t found = src.find(pat, pos);
        if (found == std::string::npos) break;
        if (auto url = extract_json_str(src.substr(found), "browser_download_url")) {
            urls.push_back(*url);
        }
        pos = found + pat.size();
    }
    for (const auto& u : urls) {
        std::string lower = u;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        auto ends_with = [&](const char* suffix) {
            size_t slen = std::strlen(suffix);
            return lower.size() >= slen && lower.compare(lower.size() - slen, slen, suffix) == 0;
        };
        if (ends_with("/axios24_windows_cpp.exe") || lower == "axios24_windows_cpp.exe" ||
            ends_with("/axios24_cpp.exe") || lower == "axios24_cpp.exe") {
            return u;
        }
    }
    return std::nullopt;
}

bool run_silent_command_capture(const std::wstring& cmdline, std::string& stdout_out, DWORD& exit_code) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hRead = nullptr;
    HANDLE hWrite = nullptr;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) return false;
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;

    PROCESS_INFORMATION pi{};
    std::wstring mutable_cmd = cmdline;
    BOOL ok = CreateProcessW(
        nullptr,
        mutable_cmd.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &si,
        &pi
    );
    CloseHandle(hWrite);
    if (!ok) {
        CloseHandle(hRead);
        return false;
    }

    stdout_out.clear();
    char buf[4096];
    DWORD n_read = 0;
    while (ReadFile(hRead, buf, sizeof(buf), &n_read, nullptr) && n_read > 0) {
        stdout_out.append(buf, n_read);
    }
    CloseHandle(hRead);

    WaitForSingleObject(pi.hProcess, 65000);
    exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

} // namespace

void cleanup_old_exe() {
    std::wstring cur = get_current_exe_w();
    if (cur.empty()) return;
    std::wstring old_path = cur + L".old";
    DeleteFileW(old_path.c_str());
    std::wstring tmp_path = replace_filename_w(cur, L"axios24_update.tmp");
    DeleteFileW(tmp_path.c_str());
}

std::tuple<uint32_t, uint32_t, uint32_t> parse_semver(const std::string& v) {
    size_t i = 0;
    while (i < v.size() && (std::isspace(static_cast<unsigned char>(v[i])) || v[i] == 'v' || v[i] == 'V')) {
        ++i;
    }
    uint32_t nums[3] = {0, 0, 0};
    for (int idx = 0; idx < 3 && i < v.size(); ++idx) {
        while (i < v.size() && !std::isdigit(static_cast<unsigned char>(v[i]))) ++i;
        uint32_t val = 0;
        while (i < v.size() && std::isdigit(static_cast<unsigned char>(v[i]))) {
            val = val * 10u + static_cast<uint32_t>(v[i] - '0');
            ++i;
        }
        nums[idx] = val;
    }
    return {nums[0], nums[1], nums[2]};
}

bool is_newer_version(const std::string& remote, const std::string& current) {
    return parse_semver(remote) > parse_semver(current);
}

std::optional<ReleaseUpdateInfo> parse_github_release_json(const std::string& json) {
    auto tag = extract_json_str(json, "tag_name");
    if (!tag) return std::nullopt;
    std::string ver = *tag;
    while (!ver.empty() && std::isspace(static_cast<unsigned char>(ver.front()))) ver.erase(ver.begin());
    while (!ver.empty() && (ver.front() == 'v' || ver.front() == 'V')) ver.erase(ver.begin());
    while (!ver.empty() && std::isspace(static_cast<unsigned char>(ver.back()))) ver.pop_back();

    ReleaseUpdateInfo info;
    info.tag = *tag;
    info.version = ver;
    info.notes = extract_json_str(json, "body").value_or("Melhorias e correções.");
    info.download_url = extract_download_url(json).value_or("");
    return info;
}

bool fetch_latest_release(std::optional<ReleaseUpdateInfo>& out_info, std::string& err_msg) {
    out_info.reset();
    std::wstring repo_w(GITHUB_REPO, GITHUB_REPO + std::strlen(GITHUB_REPO));
    std::wstring cmd = L"curl.exe -sL -m 6 -H \"Accept: application/vnd.github+json\" -H \"User-Agent: axios24-cpp-updater\" \"https://api.github.com/repos/" + repo_w + L"/releases/latest\"";
    std::string body;
    DWORD exit_code = 1;
    if (!run_silent_command_capture(cmd, body, exit_code) || exit_code != 0) {
        err_msg = "Não foi possível consultar o GitHub.";
        return false;
    }
    if (auto info = parse_github_release_json(body)) {
        if (is_newer_version(info->version, CURRENT_VERSION)) {
            out_info = info;
        }
    }
    return true;
}

bool download_and_hot_update(const std::string& download_url, std::string& err_msg) {
    if (download_url.empty()) {
        err_msg = "URL de download não encontrada na release do GitHub.";
        return false;
    }
    std::wstring cur_exe = get_current_exe_w();
    if (cur_exe.empty()) {
        err_msg = "Erro ao localizar executável atual.";
        return false;
    }
    std::wstring tmp_exe = replace_filename_w(cur_exe, L"axios24_update.tmp");
    std::wstring old_exe = cur_exe + L".old";

    int wlen = MultiByteToWideChar(CP_UTF8, 0, download_url.c_str(), -1, nullptr, 0);
    std::wstring url_w(wlen > 1 ? static_cast<size_t>(wlen - 1) : 0, L'\0');
    if (wlen > 1) {
        MultiByteToWideChar(CP_UTF8, 0, download_url.c_str(), -1, url_w.data(), wlen);
    }

    std::wstring cmd = L"curl.exe -fSL -m 60 -o \"" + tmp_exe + L"\" \"" + url_w + L"\"";
    std::string out_dummy;
    DWORD exit_code = 1;
    if (!run_silent_command_capture(cmd, out_dummy, exit_code) || exit_code != 0) {
        DeleteFileW(tmp_exe.c_str());
        err_msg = "Falha no download da atualização no GitHub.";
        return false;
    }

    HANDLE hFile = CreateFileW(tmp_exe.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        err_msg = "Arquivo baixado inválido.";
        return false;
    }
    LARGE_INTEGER fsz{};
    GetFileSizeEx(hFile, &fsz);
    uint8_t mz[2] = {};
    DWORD rd = 0;
    ReadFile(hFile, mz, 2, &rd, nullptr);
    CloseHandle(hFile);

    if (fsz.QuadPart < 100000 || rd < 2 || mz[0] != 'M' || mz[1] != 'Z') {
        DeleteFileW(tmp_exe.c_str());
        err_msg = "O arquivo baixado não é um executável Windows válido.";
        return false;
    }

    DeleteFileW(old_exe.c_str());
    if (!MoveFileExW(cur_exe.c_str(), old_exe.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp_exe.c_str());
        err_msg = "Não foi possível substituir executável atual.";
        return false;
    }
    if (!MoveFileExW(tmp_exe.c_str(), cur_exe.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        MoveFileExW(old_exe.c_str(), cur_exe.c_str(), MOVEFILE_REPLACE_EXISTING);
        err_msg = "Falha ao aplicar nova versão.";
        return false;
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring spawn_cmd = L"\"" + cur_exe + L"\"";
    if (!CreateProcessW(cur_exe.c_str(), spawn_cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        err_msg = "Atualizado, mas falhou ao reiniciar.";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    std::exit(0);
}

} // namespace axios24
