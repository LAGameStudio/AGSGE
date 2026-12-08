// desktop.cpp - see desktop.h.
#include "desktop.h"

#include <SDL_syswm.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#include "../common/platform.h"

#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shobjidl.h>
#else
#include <cerrno>
#include <climits>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace gsg {

std::string exe_dir()
{
    static std::string dir;
    if (dir.empty()) {
        char *b = SDL_GetBasePath();
        dir = b ? b : ".";
        SDL_free(b);
        while (dir.size() > 1 && (dir.back() == '/' || dir.back() == '\\')) dir.pop_back();
    }
    return dir;
}

std::string absolute_path(const std::string &path)
{
    if (path.empty()) return path;
#ifdef _WIN32
    char buf[MAX_PATH * 2];
    DWORD n = GetFullPathNameA(path.c_str(), sizeof buf, buf, nullptr);
    return n > 0 && n < sizeof buf ? std::string(buf, n) : path;
#else
    char buf[PATH_MAX];
    if (realpath(path.c_str(), buf)) return buf;
    if (path[0] == '/') return path;
    if (getcwd(buf, sizeof buf)) return join_path(buf, path);
    return path;
#endif
}

std::string env_var(const char *name)
{
    const char *v = getenv(name);
    return v ? v : "";
}

std::string sh_quote(const std::string &s)
{
    std::string q = "'";
    for (char c : s) {
        if (c == '\'') q += "'\\''";
        else q += c;
    }
    return q + "'";
}

// ---------------------------------------------------------------------------
// Child processes

namespace {

struct LineSplitter {
    std::string pending;
    const std::function<void(const std::string &)> &cb;
    void feed(const char *p, size_t n)
    {
        for (size_t i = 0; i < n; i++) {
            char c = p[i];
            if (c == '\0' || c == '\r') continue;   // wsl.exe prints its own messages as UTF-16
            if (c == '\n') { cb(pending); pending.clear(); }
            else pending += c;
        }
    }
    void flush() { if (!pending.empty()) { cb(pending); pending.clear(); } }
};

#ifndef _WIN32
bool on_path(const std::string &prog)
{
    std::string path = env_var("PATH");
    size_t start = 0;
    while (start <= path.size()) {
        size_t end = path.find(':', start);
        std::string dir = path.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!dir.empty() && access(join_path(dir, prog).c_str(), X_OK) == 0) return true;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return false;
}
#endif

#ifdef _WIN32
// Quote one argument per the MSVC runtime's CommandLineToArgv rules.
std::string win_quote(const std::string &a)
{
    if (!a.empty() && a.find_first_of(" \t\"") == std::string::npos) return a;
    std::string q = "\"";
    size_t bs = 0;
    for (char c : a) {
        if (c == '\\') { bs++; continue; }
        if (c == '"') q.append(bs * 2 + 1, '\\');
        else q.append(bs, '\\');
        bs = 0;
        q += c;
    }
    q.append(bs * 2, '\\');
    return q + "\"";
}
#endif

}  // namespace

int run_process(const std::vector<std::string> &argv, const std::string &cwd,
                const std::function<void(const std::string &)> &on_line, std::string *error)
{
    if (argv.empty()) { if (error) *error = "empty command"; return -1; }
    LineSplitter split{std::string(), on_line};
#ifdef _WIN32
    SECURITY_ATTRIBUTES sa = {sizeof sa, nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) { if (error) *error = "CreatePipe failed"; return -1; }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileA("NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOA si;
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = wr;
    si.hStdError = wr;
    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof pi);
    std::string cmd;
    for (const std::string &a : argv) cmd += (cmd.empty() ? "" : " ") + win_quote(a);
    std::vector<char> cmdbuf(cmd.begin(), cmd.end());
    cmdbuf.push_back(0);
    BOOL ok = CreateProcessA(argv[0].c_str(), cmdbuf.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                             cwd.empty() ? nullptr : cwd.c_str(), &si, &pi);
    CloseHandle(wr);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) {
        if (error) {
            char buf[256];
            FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, GetLastError(), 0, buf,
                           sizeof buf, nullptr);
            *error = "cannot start " + argv[0] + ": " + buf;
        }
        CloseHandle(rd);
        return -1;
    }
    char buf[4096];
    DWORD got = 0;
    while (ReadFile(rd, buf, sizeof buf, &got, nullptr) && got > 0) split.feed(buf, got);
    split.flush();
    CloseHandle(rd);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)code;
#else
    std::vector<char *> args;   // built before fork: the child should only exec
    for (const std::string &a : argv) args.push_back(const_cast<char *>(a.c_str()));
    args.push_back(nullptr);
    int fds[2];
    if (pipe(fds) != 0) { if (error) *error = "pipe failed"; return -1; }
    pid_t pid = fork();
    if (pid < 0) { close(fds[0]); close(fds[1]); if (error) *error = "fork failed"; return -1; }
    if (pid == 0) {
        dup2(fds[1], 1);
        dup2(fds[1], 2);
        close(fds[0]);
        close(fds[1]);
        int devnull = open("/dev/null", O_RDONLY);
        if (devnull >= 0) dup2(devnull, 0);
        if (!cwd.empty() && chdir(cwd.c_str()) != 0) _exit(126);
        execvp(args[0], args.data());
        const char *msg = "cannot start program\n";
        if (write(2, msg, strlen(msg)) < 0) {}
        _exit(127);
    }
    close(fds[1]);
    char buf[4096];
    ssize_t got;
    while ((got = read(fds[0], buf, sizeof buf)) > 0 || (got < 0 && errno == EINTR))
        if (got > 0) split.feed(buf, (size_t)got);
    split.flush();
    close(fds[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    return 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
#endif
}

// ---------------------------------------------------------------------------
// Dialogs and folders

DialogResult open_file_dialog(SDL_Window *parent, const std::string &title, const std::string &start,
                              const std::string &filter_name, const std::vector<std::string> &extensions,
                              std::string &out_path)
{
#ifdef _WIN32
    std::string pattern;
    for (const std::string &e : extensions) pattern += (pattern.empty() ? "*" : ";*") + e;
    std::string filter = filter_name + " (" + pattern + ")";
    filter.push_back('\0');
    filter += pattern;
    filter.push_back('\0');
    filter += "All files (*.*)";
    filter.push_back('\0');
    filter += "*.*";
    filter.push_back('\0');
    filter.push_back('\0');
    char file[MAX_PATH * 2] = "";
    std::string dir = absolute_path(start);
    if (!extension_lower(dir).empty() && file_exists(dir)) {   // a file: open its folder, preselect it
        snprintf(file, sizeof file, "%s", base_name(dir).c_str());
        dir = dir_name(dir);
    }
    OPENFILENAMEA ofn;
    ZeroMemory(&ofn, sizeof ofn);
    ofn.lStructSize = sizeof ofn;
    SDL_SysWMinfo wm;
    SDL_VERSION(&wm.version);
    if (parent && SDL_GetWindowWMInfo(parent, &wm) && wm.subsystem == SDL_SYSWM_WINDOWS) ofn.hwndOwner = wm.info.win.window;
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile = file;
    ofn.nMaxFile = sizeof file;
    ofn.lpstrInitialDir = dir.empty() ? nullptr : dir.c_str();
    ofn.lpstrTitle = title.c_str();
    // NOCHANGEDIR: keep the working directory, which relative --data paths depend on.
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    if (GetOpenFileNameA(&ofn)) { out_path = file; return DialogResult::Picked; }
    return CommDlgExtendedError() == 0 ? DialogResult::Cancelled : DialogResult::Unavailable;
#else
    (void)parent;
    std::vector<std::string> argv;
    std::string at = absolute_path(start.empty() ? "." : start);
    bool is_file = !extension_lower(at).empty() && file_exists(at);
    std::string dir = is_file ? dir_name(at) : at;
    (void)is_file;
#if defined(__APPLE__)
    argv = {"osascript", "-e", "POSIX path of (choose file with prompt \"" + title + "\" default location (POSIX file \"" + dir + "\"))"};
#else
    std::string pattern;
    for (const std::string &e : extensions) pattern += (pattern.empty() ? "*" : " *") + e;
    if (on_path("zenity"))
        argv = {"zenity", "--file-selection", "--title=" + title, "--filename=" + (is_file ? at : dir + "/"),
                "--file-filter=" + filter_name + " | " + pattern, "--file-filter=All files | *"};
    else if (on_path("kdialog"))
        argv = {"kdialog", "--title", title, "--getopenfilename", is_file ? at : dir, pattern + "|" + filter_name};
    else
        return DialogResult::Unavailable;
#endif
    std::string picked, err;
    int code = run_process(argv, "", [&](const std::string &l) { if (!l.empty()) picked = l; }, &err);
    if (code < 0 || code == 127) return DialogResult::Unavailable;
    if (code != 0 || picked.empty()) return DialogResult::Cancelled;
    out_path = picked;
    return DialogResult::Picked;
#endif
}

DialogResult choose_folder_dialog(SDL_Window *parent, const std::string &title, const std::string &start,
                                  std::string &out_path)
{
#ifdef _WIN32
    HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    DialogResult result = DialogResult::Unavailable;
    IFileOpenDialog *dlg = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileOpenDialog,
                                   (void **)&dlg))) {
        auto widen = [](const std::string &s) {
            int n = MultiByteToWideChar(CP_ACP, 0, s.c_str(), -1, nullptr, 0);
            std::wstring w(n > 0 ? n - 1 : 0, L'\0');
            if (n > 1) MultiByteToWideChar(CP_ACP, 0, s.c_str(), -1, &w[0], n);
            return w;
        };
        DWORD opts = 0;
        dlg->GetOptions(&opts);
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
        dlg->SetTitle(widen(title).c_str());
        std::string dir = absolute_path(start);
        IShellItem *at = nullptr;
        if (!dir.empty() && SUCCEEDED(SHCreateItemFromParsingName(widen(dir).c_str(), nullptr, IID_IShellItem, (void **)&at))) {
            dlg->SetFolder(at);
            at->Release();
        }
        HWND owner = nullptr;
        SDL_SysWMinfo wm;
        SDL_VERSION(&wm.version);
        if (parent && SDL_GetWindowWMInfo(parent, &wm) && wm.subsystem == SDL_SYSWM_WINDOWS) owner = wm.info.win.window;
        HRESULT hr = dlg->Show(owner);
        result = DialogResult::Cancelled;
        IShellItem *item = nullptr;
        if (SUCCEEDED(hr) && SUCCEEDED(dlg->GetResult(&item))) {
            PWSTR wpath = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &wpath))) {
                int n = WideCharToMultiByte(CP_ACP, 0, wpath, -1, nullptr, 0, nullptr, nullptr);
                std::string p(n > 0 ? n - 1 : 0, '\0');
                if (n > 1) WideCharToMultiByte(CP_ACP, 0, wpath, -1, &p[0], n, nullptr, nullptr);
                CoTaskMemFree(wpath);
                out_path = p;
                result = DialogResult::Picked;
            }
            item->Release();
        }
        dlg->Release();
    }
    if (SUCCEEDED(init)) CoUninitialize();
    return result;
#else
    (void)parent;
    std::string dir = absolute_path(start.empty() ? "." : start);
    std::vector<std::string> argv;
#if defined(__APPLE__)
    argv = {"osascript", "-e", "POSIX path of (choose folder with prompt \"" + title + "\" default location (POSIX file \"" + dir + "\"))"};
#else
    if (on_path("zenity"))
        argv = {"zenity", "--file-selection", "--directory", "--title=" + title, "--filename=" + dir + "/"};
    else if (on_path("kdialog"))
        argv = {"kdialog", "--title", title, "--getexistingdirectory", dir};
    else
        return DialogResult::Unavailable;
#endif
    std::string picked, err;
    int code = run_process(argv, "", [&](const std::string &l) { if (!l.empty()) picked = l; }, &err);
    if (code < 0 || code == 127) return DialogResult::Unavailable;
    if (code != 0 || picked.empty()) return DialogResult::Cancelled;
    while (picked.size() > 1 && picked.back() == '/') picked.pop_back();
    out_path = picked;
    return DialogResult::Picked;
#endif
}

bool open_folder(const std::string &path)
{
#ifdef _WIN32
    return (INT_PTR)ShellExecuteA(nullptr, "open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL) > 32;
#else
#if defined(__APPLE__)
    std::vector<std::string> argv = {"open", path};
#else
    std::vector<std::string> argv = {"xdg-open", path};
    if (!on_path("xdg-open")) return false;
#endif
    std::thread([argv] { run_process(argv, "", [](const std::string &) {}, nullptr); }).detach();
    return true;
#endif
}

}  // namespace gsg
