// go_export.h - "Export for Go": rebuild the loaded cart's source as an ARM device cart.
//
// A cart binary (.so/.dll) maps to its source through, in order:
//   1. a sidecar <cart>.gsgsrc next to the cart (gsg_add_cart writes one at build time),
//      or <data>/go/<cart>.gsgsrc (written when you pick a source by hand);
//   2. conventional places: <cart dir>/<cart>.c, <cart dir>/src/<cart>.c, and
//      examples/<cart>/<cart>.c beside or above gsgsim (release and build layouts).
//
// Sidecar format, one entry per line, paths absolute or relative to the sidecar:
//   source  src/mygame.c        (repeatable; C only)
//   include src/vendor          (repeatable)
//   define  MYGAME_DEVICE=1     (repeatable)
//   sdk     ../AGSGE            (AGSGE root holding tools/build-device.sh)
//
// The build runs tools/build-device.sh: directly on Linux and macOS, through WSL on Windows.
// Output: <data>/go/<cart>/ with gsgrun, <cart>.so, run-<cart>.sh, gsg-leds.txt.
#pragma once
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace gsg {

struct ExportPlan {
    std::string cart_path;
    std::string name;            // device cart name (sanitised stem)
    std::vector<std::string> sources, includes, defines;
    std::string source_origin;   // how the sources were found, for messages
    std::string sdk_dir;         // AGSGE root containing tools/build-device.sh
    std::string go_dir;          // <data>/go
    std::string out_dir;         // <data>/go/<name>: where the build writes
    std::string deliver_dir;     // optional <chosen folder>/<name>: files are copied here after a good build
    std::string script_path;     // <data>/go/<name>.export.sh
    std::string log_path;        // <data>/go/<name>.export.log
};

enum class PlanProblem { None, NoSource, NotC, NoSdk };

// Resolve sources and SDK for a cart. On failure, problem and message say why.
bool plan_export(const std::string &cart_path, const std::string &data_dir, ExportPlan &plan,
                 PlanProblem &problem, std::string &message);

// Record a hand-picked source for a cart as a sidecar. Returns the sidecar path, or "" on failure.
std::string write_sidecar(const std::string &cart_path, const std::string &data_dir, const std::string &source);

// Shown when the toolchain is missing; platform-specific install steps.
std::string toolchain_help();

// Runs the export on a worker thread; the UI polls it once per frame.
class ExportJob {
public:
    // Writes the script and starts the build. False (with error) if it could not start.
    bool start(const ExportPlan &plan, std::string &error);
    bool running() const;
    // Move new output lines into out. Returns true once, when the job finishes.
    bool poll(std::vector<std::string> &out);
    bool succeeded() const { return ok_; }
    // One-paragraph explanation of a failure, with what to do next.
    const std::string &failure() const { return failure_; }
    const ExportPlan &plan() const { return plan_; }
    // Folder holding the finished files: deliver_dir when set, else out_dir.
    const std::string &result_dir() const { return plan_.deliver_dir.empty() ? plan_.out_dir : plan_.deliver_dir; }

private:
    struct Shared {
        std::mutex mu;
        std::vector<std::string> lines;
        std::vector<std::string> all;
        std::string start_error;
        int code = 0;
        std::atomic<bool> done{false};
    };
    std::shared_ptr<Shared> sh_;
    ExportPlan plan_;
    bool reported_ = false, ok_ = false;
    std::string failure_;
};

// Default destination parent (<data>/go) or the folder last chosen for exports.
std::string remembered_export_parent(const std::string &data_dir);
void remember_export_parent(const std::string &data_dir, const std::string &parent);
// Set plan.deliver_dir to <parent>/<name>, or clear it when parent is the default.
void deliver_to(ExportPlan &plan, const std::string &parent);

// Blocking export for the command line (--export-go). Prints output; returns process exit code.
// export_to: optional folder; the cart's files land in <export_to>/<name>/.
int export_cli(const std::string &cart_path, const std::string &data_dir, bool plan_only,
               const std::string &export_to = "");

}  // namespace gsg
