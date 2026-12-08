// go_export.cpp - see go_export.h.
#include "go_export.h"

#include <cctype>
#include <chrono>
#include <cstdio>
#include <thread>

#include "../common/platform.h"
#include "desktop.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace gsg {

namespace {

[[maybe_unused]] const char *kApt = "sudo apt update && sudo apt install gcc-arm-linux-gnueabihf binutils-arm-linux-gnueabihf curl";

#ifdef _WIN32
// Optional: build in a named WSL distro instead of the default one.
std::string wsl_distro() { return env_var("GSG_WSL_DISTRO"); }

// Windows: one PowerShell/cmd line that installs the toolchain as root, so no sudo password is asked.
std::string wsl_install_cmd()
{
    std::string d = wsl_distro();
    return "wsl " + (d.empty() ? std::string() : "-d " + d + " ") +
           "-u root -e sh -c \"apt-get update && apt-get install -y gcc-arm-linux-gnueabihf "
           "binutils-arm-linux-gnueabihf curl\"";
}

#endif

// Native separators for paths shown to the user and written to the script.
std::string native(std::string p)
{
#ifdef _WIN32
    for (char &c : p) if (c == '/') c = '\\';
#endif
    return p;
}

std::string trim(const std::string &s)
{
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

bool is_absolute(const std::string &p)
{
    return (!p.empty() && (p[0] == '/' || p[0] == '\\')) || (p.size() > 1 && p[1] == ':');
}

std::string resolve(const std::string &base_dir, const std::string &p)
{
    return absolute_path(is_absolute(p) ? p : join_path(base_dir, p));
}

std::string cart_name(const std::string &cart_path)
{
    std::string n = stem(cart_path);
    for (char &c : n)
        if (!isalnum((unsigned char)c) && c != '_' && c != '-') c = '_';
    return n.empty() ? "cart" : n;
}

bool is_sdk_root(const std::string &dir)
{
    return !dir.empty() && file_exists(join_path(dir, "tools/build-device.sh")) &&
           file_exists(join_path(dir, "include/gsg/gsg.h"));
}

// Reads a sidecar; returns false if it does not exist.
bool read_sidecar(const std::string &path, ExportPlan &plan)
{
    std::vector<uint8_t> raw;
    if (!read_file(path, raw)) return false;
    std::string text(raw.begin(), raw.end()), base = dir_name(path);
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        std::string line = trim(text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos));
        pos = nl == std::string::npos ? text.size() : nl + 1;
        if (line.empty() || line[0] == '#') continue;
        size_t sp = line.find_first_of(" \t");
        if (sp == std::string::npos) continue;   // keyword with no value (e.g. empty include list)
        std::string key = line.substr(0, sp), val = trim(line.substr(sp));
        if (val.empty()) continue;
        if (key == "source") plan.sources.push_back(resolve(base, val));
        else if (key == "include") plan.includes.push_back(resolve(base, val));
        else if (key == "define") plan.defines.push_back(val);
        else if (key == "sdk") plan.sdk_dir = resolve(base, val);
    }
    plan.source_origin = "source map " + path;
    return true;
}

std::vector<std::string> sidecar_paths(const std::string &cart_path, const std::string &data_dir)
{
    std::string n = stem(cart_path) + ".gsgsrc";
    return {join_path(dir_name(cart_path), n), join_path(join_path(data_dir, "go"), n)};
}

std::string find_sdk(const std::string &hint)
{
    std::vector<std::string> roots = {env_var("AGSGE_DIR"), hint};
    std::string d = exe_dir();
    for (int up = 0; up < 4; up++) {
        roots.push_back(d);
        d = join_path(d, "..");
    }
    for (const std::string &r : roots)
        if (is_sdk_root(r)) return absolute_path(r);
    return "";
}

// Explain a failed export in terms the user can act on.
std::string explain(int code, const std::vector<std::string> &lines, const std::string &start_error,
                    const ExportPlan &plan)
{
    if (!start_error.empty()) return start_error;
    bool started = false;
    std::string missing, tail;
    for (const std::string &l : lines) {
        if (l == "GSG-EXPORT-START") started = true;
        else if (l.rfind("GSG-MISSING:", 0) == 0) missing = trim(l.substr(12));
    }
    int shown = 0;
    for (size_t i = lines.size(); i-- > 0 && shown < 6;) {
        if (lines[i].rfind("GSG-", 0) == 0 || trim(lines[i]).empty()) continue;
        tail = lines[i] + "\n" + tail;
        shown++;
    }
    std::string log = "\n\nFull log: " + native(plan.log_path);
    if (!missing.empty())
        return "The ARM cross compiler is not installed (missing: " + missing + ").\n\n" + toolchain_help() + log;
#ifdef _WIN32
    if (!started && !wsl_distro().empty() &&
        (tail.find("DISTRO_NOT_FOUND") != std::string::npos || tail.find("no distribution") != std::string::npos))
        return "WSL has no distro named " + wsl_distro() + ", which GSG_WSL_DISTRO asks for. List the installed "
               "ones with:\n$ wsl -l -v\nThen set GSG_WSL_DISTRO to one of them, or clear it to use the default "
               "distro.\n\nWSL said:\n" + tail + log;
    if (!started)
        return "WSL could not run the export script.\n\nIf WSL has no Linux distribution yet, open PowerShell as "
               "administrator and run:\n$ wsl --install -d Ubuntu\nRestart, open Ubuntu once to create a user, then "
               "install the compiler from PowerShell:\n$ " + wsl_install_cmd() + "\n\nWSL said:\n" + tail + log;
#else
    (void)started;
#endif
    return "Device build failed (exit code " + std::to_string(code) + "). Last output:\n\n" + tail + log;
}

}  // namespace

std::string toolchain_help()
{
#ifdef _WIN32
    std::string d = wsl_distro();
    return "Export for Go builds inside WSL2 (" + (d.empty() ? std::string("default distro") : d) +
           "). Install the compiler there from PowerShell or Command Prompt:\n$ " + wsl_install_cmd() +
           "\nThen choose Export for Go again. The first export also downloads a small ARM sysroot and SDL headers.";
#else
    return "Install the ARM hard-float cross compiler, for example on Debian or Ubuntu:\n$ " + std::string(kApt) +
           "\nThen choose Export for Go again. The first export also downloads a small ARM sysroot and SDL headers.";
#endif
}

bool plan_export(const std::string &cart_path, const std::string &data_dir, ExportPlan &plan,
                 PlanProblem &problem, std::string &message)
{
    plan = ExportPlan();
    problem = PlanProblem::None;
    plan.cart_path = absolute_path(cart_path);
    plan.name = cart_name(cart_path);
    plan.go_dir = absolute_path(join_path(data_dir, "go"));
    plan.out_dir = join_path(plan.go_dir, plan.name);
    plan.script_path = join_path(plan.go_dir, plan.name + ".export.sh");
    plan.log_path = join_path(plan.go_dir, plan.name + ".export.log");

    std::string stale;   // a source map whose files are gone, e.g. made on another machine or inside WSL
    for (const std::string &sc : sidecar_paths(plan.cart_path, data_dir)) {
        if (!read_sidecar(sc, plan)) continue;
        for (const std::string &src : plan.sources)
            if (!file_exists(src)) { stale = "The source map " + native(sc) + " lists " + src + ", which does not exist here."; break; }
        if (stale.empty()) break;
        plan.sources.clear();
        plan.includes.clear();
        plan.defines.clear();
    }

    if (plan.sources.empty()) {
        std::string s = stem(cart_path), cd = dir_name(plan.cart_path), ed = exe_dir();
        std::vector<std::string> bases = {cd, join_path(cd, ".."), ed, join_path(ed, ".."), join_path(ed, "../..")};
        for (const std::string &b : bases) {
            for (const std::string &rel : {s + ".c", "src/" + s + ".c", "examples/" + s + "/" + s + ".c"}) {
                std::string c = join_path(b, rel);
                if (file_exists(c)) { plan.sources.push_back(absolute_path(c)); break; }
            }
            if (!plan.sources.empty()) { plan.source_origin = "found by name"; break; }
        }
    }
    if (plan.sources.empty() && !stale.empty()) {
        problem = PlanProblem::NoSource;
        message = stale + "\n\nNo " + stem(cart_path) + ".c was found nearby either.";
        return false;
    }
    if (plan.sources.empty()) {
        problem = PlanProblem::NoSource;
        message = "No source found for " + base_name(cart_path) + ".\n\nExport for Go rebuilds a cart from its C "
                  "source. Carts built with gsg_add_cart() record their sources in " + stem(cart_path) +
                  ".gsgsrc next to the binary; this cart has none, and no " + stem(cart_path) +
                  ".c was found nearby.";
        return false;
    }
    for (const std::string &src : plan.sources) {
        if (extension_lower(src) != ".c") {
            problem = PlanProblem::NotC;
            message = base_name(src) + " is not C. Device carts are built from C sources only: firmware ships an "
                      "old C++ runtime (see docs/SDK.md).";
            return false;
        }
    }
    plan.sdk_dir = find_sdk(plan.sdk_dir);
    if (plan.sdk_dir.empty()) {
        problem = PlanProblem::NoSdk;
        message = "Export for Go needs AGSGE's tools/build-device.sh and include/ folder, and could not find them "
                  "next to gsgsim (" + exe_dir() + ") or in its parent folders.\n\nSet the AGSGE_DIR environment "
                  "variable to your AGSGE folder and start gsgsim again.";
        return false;
    }
    for (std::string *f : {&plan.sdk_dir, &plan.go_dir, &plan.out_dir, &plan.script_path, &plan.log_path}) *f = native(*f);
    for (std::string &f : plan.sources) f = native(f);
    for (std::string &f : plan.includes) f = native(f);
    return true;
}

std::string write_sidecar(const std::string &cart_path, const std::string &data_dir, const std::string &source)
{
    std::string text = "# AGSGE cart source map, picked in gsgsim. One 'source', 'include', 'define' or 'sdk' per line.\n"
                       "source " + absolute_path(source) + "\n";
    for (const std::string &p : sidecar_paths(absolute_path(cart_path), data_dir)) {
        make_dirs(dir_name(p));
        if (write_file(p, text.data(), text.size())) return p;
    }
    return "";
}

// ---------------------------------------------------------------------------

namespace {

std::string make_script(const ExportPlan &p)
{
    // Host path, converted inside the script (wslpath under WSL). Windows paths get one separator style.
    auto q = [](const std::string &path) { return "\"$(p " + sh_quote(native(path)) + ")\""; };
    std::string s;
    s += "#!/bin/sh\n";
    s += "# Generated by gsgsim \"Export for Go\" for " + p.name + ". Re-run from this folder:\n";
    s += "#   Linux:   sh " + base_name(p.script_path) + "\n";
    s += "#   Windows: wsl sh ./" + base_name(p.script_path) + "\n";
    s += "set -eu\n";
    s += "echo GSG-EXPORT-START\n";
    s += "if command -v wslpath >/dev/null 2>&1; then p() { wslpath -u \"$1\"; }; else p() { printf '%s\\n' \"$1\"; }; fi\n";
    s += "missing=\n";
    s += "for t in arm-linux-gnueabihf-gcc arm-linux-gnueabihf-nm arm-linux-gnueabihf-objdump curl sha256sum tar; do\n";
    s += "    command -v \"$t\" >/dev/null 2>&1 || missing=\"$missing $t\"\n";
    s += "done\n";
    s += "if [ -n \"$missing\" ]; then echo \"GSG-MISSING:$missing\"; exit 3; fi\n";
    s += "root=" + q(p.sdk_dir) + "\n";
    s += "tools=$root/tools\n";
    s += "# A Windows checkout may have CRLF scripts; build from LF copies instead.\n";
    s += "if grep -q \"$(printf '\\r')\" \"$tools/build-device.sh\"; then\n";
    s += "    tmp=$(mktemp -d)\n";
    s += "    trap 'rm -rf \"$tmp\"' EXIT\n";
    s += "    mkdir \"$tmp/tools\"\n";
    s += "    ln -s \"$root/include\" \"$tmp/include\"\n";
    s += "    ln -s \"$root/src\" \"$tmp/src\"\n";
    s += "    for f in build-device.sh make-sysroot.sh gsg-leds.txt; do tr -d '\\r' < \"$tools/$f\" > \"$tmp/tools/$f\"; done\n";
    s += "    tools=$tmp/tools\n";
    s += "fi\n";
    s += "export GSG_CACHE=\"${GSG_CACHE:-$HOME/.cache/agsge-device}\"\n";
    s += "sh \"$tools/build-device.sh\" --cart " + p.name;
    for (const std::string &i : p.includes) s += " \\\n    -I " + q(i);
    for (const std::string &d : p.defines) s += " \\\n    -D " + sh_quote(d);
    s += " \\\n    " + q(p.out_dir);
    for (const std::string &src : p.sources) s += " \\\n    " + q(src);
    s += "\necho GSG-EXPORT-OK\n";
    return s;
}

std::vector<std::string> command_for(const ExportPlan &p, std::string &error)
{
#ifdef _WIN32
    char sys[MAX_PATH];
    UINT n = GetSystemDirectoryA(sys, MAX_PATH);
    std::string wsl = n ? std::string(sys, n) + "\\wsl.exe" : "C:\\Windows\\System32\\wsl.exe";
    if (!file_exists(wsl)) {
        error = "Export for Go on Windows builds inside WSL2, which is not installed.\n\nOpen PowerShell as "
                "administrator and run:\n$ wsl --install -d Ubuntu\nRestart, open Ubuntu once to create a user, "
                "then install the compiler from PowerShell:\n$ " + wsl_install_cmd();
        return {};
    }
    std::vector<std::string> argv = {wsl};
    if (!wsl_distro().empty()) argv.insert(argv.end(), {"-d", wsl_distro()});
    argv.insert(argv.end(), {"-e", "sh", "./" + base_name(p.script_path)});
    return argv;
#else
    (void)error;
    return {"sh", p.script_path};
#endif
}

}  // namespace

bool ExportJob::start(const ExportPlan &plan, std::string &error)
{
    if (running()) { error = "an export is already running"; return false; }
    plan_ = plan;
    reported_ = ok_ = false;
    failure_.clear();
    make_dirs(plan_.out_dir);
    std::string script = make_script(plan_);
    if (!write_file(plan_.script_path, script.data(), script.size())) {
        error = "Cannot write " + plan_.script_path + ". Check that the data folder is writable (--data DIR).";
        return false;
    }
    std::vector<std::string> argv = command_for(plan_, error);
    if (argv.empty()) return false;
    // Previous build output would otherwise look like fresh success.
    remove(join_path(plan_.out_dir, plan_.name + ".so").c_str());

    sh_ = std::make_shared<Shared>();
    std::shared_ptr<Shared> sh = sh_;
    std::string cwd = plan_.go_dir, log = plan_.log_path;
    std::thread([sh, argv, cwd, log] {
        FILE *lf = fopen(log.c_str(), "w");
        std::string err;
        int code = run_process(argv, cwd, [&](const std::string &l) {
            if (lf) { fputs(l.c_str(), lf); fputc('\n', lf); fflush(lf); }
            std::lock_guard<std::mutex> g(sh->mu);
            sh->lines.push_back(l);
            sh->all.push_back(l);
        }, &err);
        if (lf) fclose(lf);
        std::lock_guard<std::mutex> g(sh->mu);
        sh->code = code;
        sh->start_error = err;
        sh->done = true;
    }).detach();
    return true;
}

bool ExportJob::running() const { return sh_ && !sh_->done; }

bool ExportJob::poll(std::vector<std::string> &out)
{
    if (!sh_) return false;
    std::lock_guard<std::mutex> g(sh_->mu);
    for (std::string &l : sh_->lines) out.push_back(std::move(l));
    sh_->lines.clear();
    if (!sh_->done || reported_) return false;
    reported_ = true;
    bool marked = false;
    for (const std::string &l : sh_->all) if (l == "GSG-EXPORT-OK") marked = true;
    ok_ = sh_->code == 0 && marked && file_exists(join_path(plan_.out_dir, plan_.name + ".so"));
    if (!ok_) { failure_ = explain(sh_->code, sh_->all, sh_->start_error, plan_); return true; }
    if (!plan_.deliver_dir.empty()) {
        // Copied on the host, not in WSL: removable drives and network folders are not always mounted there.
        make_dirs(plan_.deliver_dir);
        const std::string files[] = {"gsgrun", plan_.name + ".so", "run-" + plan_.name + ".sh", "gsg-leds.txt"};
        for (const std::string &f : files) {
            std::string from = join_path(plan_.out_dir, f), to = join_path(plan_.deliver_dir, f);
            if (f == "gsg-leds.txt" && file_exists(to)) continue;   // keep a mapping edited after probing
            if (!copy_file(from, to)) {
                ok_ = false;
                failure_ = "The build succeeded, but copying " + f + " to " + native(plan_.deliver_dir) +
                           " failed. Check that the folder is writable and has free space.\n\nThe built files are in " +
                           native(plan_.out_dir) + ".";
                return true;
            }
#ifndef _WIN32
            if (f != plan_.name + ".so" && f != "gsg-leds.txt") chmod(to.c_str(), 0755);
#endif
        }
    }
    return true;
}

std::string remembered_export_parent(const std::string &data_dir)
{
    std::string go = native(absolute_path(join_path(data_dir, "go")));
    std::vector<uint8_t> raw;
    if (read_file(join_path(go, "last-export-folder.txt"), raw)) {
        std::string p = trim(std::string(raw.begin(), raw.end()));
        if (!p.empty() && file_exists(p)) return p;
    }
    return go;
}

void remember_export_parent(const std::string &data_dir, const std::string &parent)
{
    std::string go = absolute_path(join_path(data_dir, "go"));
    make_dirs(go);
    std::string text = native(parent) + "\n";
    write_file(join_path(go, "last-export-folder.txt"), text.data(), text.size());
}

void deliver_to(ExportPlan &plan, const std::string &parent)
{
    std::string p = native(absolute_path(parent));
    plan.deliver_dir = p.empty() || p == native(plan.go_dir) ? "" : native(join_path(p, plan.name));
}

static std::string job_dir_hint(const ExportPlan &p) { return p.deliver_dir.empty() ? p.out_dir : p.deliver_dir; }

int export_cli(const std::string &cart_path, const std::string &data_dir, bool plan_only,
               const std::string &export_to)
{
    ExportPlan plan;
    PlanProblem problem;
    std::string msg;
    if (!plan_export(cart_path, data_dir, plan, problem, msg)) {
        fprintf(stderr, "gsgsim: %s\n", msg.c_str());
        return 2;
    }
    printf("cart     %s\nname     %s\nsources  (%s)\n", plan.cart_path.c_str(), plan.name.c_str(),
           plan.source_origin.c_str());
    for (auto &s : plan.sources) printf("  %s\n", s.c_str());
    for (auto &s : plan.includes) printf("include  %s\n", s.c_str());
    for (auto &s : plan.defines) printf("define   %s\n", s.c_str());
    if (!export_to.empty()) deliver_to(plan, export_to);
    printf("sdk      %s\noutput   %s\n", plan.sdk_dir.c_str(), job_dir_hint(plan).c_str());
    if (plan_only) return 0;
    ExportJob job;
    if (!job.start(plan, msg)) { fprintf(stderr, "gsgsim: %s\n", msg.c_str()); return 1; }
    std::vector<std::string> lines;
    for (;;) {
        bool finished = job.poll(lines);
        for (auto &l : lines)
            if (l.rfind("GSG-", 0) != 0) printf("  %s\n", l.c_str());
        lines.clear();
        fflush(stdout);
        if (finished) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (!job.succeeded()) { fprintf(stderr, "gsgsim: export failed\n%s\n", job.failure().c_str()); return 1; }
    printf("gsgsim: exported %s for GameStation Go to %s\n", plan.name.c_str(), job.result_dir().c_str());
    printf("copy that folder to /sdcard/bin/%s/ and start run-%s.sh\n", plan.name.c_str(), plan.name.c_str());
    return 0;
}

}  // namespace gsg
