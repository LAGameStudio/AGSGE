// desktop.h - host OS services for gsgsim's menu: file dialogs, folders, child processes.
#pragma once
#include <SDL.h>

#include <functional>
#include <string>
#include <vector>

namespace gsg {

// Folder holding the gsgsim executable, with a trailing separator removed.
std::string exe_dir();
// Absolute form of path (does not require it to exist on Windows).
std::string absolute_path(const std::string &path);
// Value of an environment variable, or "" when unset.
std::string env_var(const char *name);

enum class DialogResult { Picked, Cancelled, Unavailable };

// Native "open file" dialog starting at start (a folder, or a file to preselect). extensions like {".dll"} filter the list; "*" entries are always offered too.
// Windows: common dialog. Linux: zenity or kdialog. macOS: osascript.
// Returns Unavailable when this desktop has no dialog helper, so the caller can ask for a typed path.
DialogResult open_file_dialog(SDL_Window *parent, const std::string &title, const std::string &start,
                              const std::string &filter_name, const std::vector<std::string> &extensions,
                              std::string &out_path);

// Native "choose folder" dialog; same results as open_file_dialog.
DialogResult choose_folder_dialog(SDL_Window *parent, const std::string &title, const std::string &start,
                                  std::string &out_path);

// Show a folder in the desktop file manager.
bool open_folder(const std::string &path);

// Run a command line, calling on_line for each output line (stdout and stderr merged).
// Windows: argv[0] is an executable path, run without a console window.
// Returns the exit code, or -1 when the process could not start (error filled in).
int run_process(const std::vector<std::string> &argv, const std::string &cwd,
                const std::function<void(const std::string &)> &on_line, std::string *error);

// Quote one argument for a POSIX shell: abc -> 'abc', it's -> 'it'\''s'.
std::string sh_quote(const std::string &s);

}  // namespace gsg
