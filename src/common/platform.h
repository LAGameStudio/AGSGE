// platform.h - small OS helpers shared by gsgsim and gsgrun.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace gsg {

// Dynamic libraries -------------------------------------------------------
void *dl_open(const std::string &path, std::string *error);
void *dl_sym(void *lib, const char *name);
void dl_close(void *lib);

// Files -------------------------------------------------------------------
bool file_exists(const std::string &path);
int64_t file_mtime_ns(const std::string &path);   // -1 if missing
int64_t file_size(const std::string &path);       // -1 if missing
bool read_file(const std::string &path, std::vector<uint8_t> &out);
bool write_file(const std::string &path, const void *data, size_t size);
bool copy_file(const std::string &from, const std::string &to);
bool make_dirs(const std::string &path);
std::string temp_dir();                            // per-process scratch dir
std::string base_name(const std::string &path);    // "a/b/c.so" -> "c.so"
std::string stem(const std::string &path);         // "a/b/c.so" -> "c"
std::string dir_name(const std::string &path);     // "a/b/c.so" -> "a/b"
std::string extension_lower(const std::string &path); // ".so"
std::string join_path(const std::string &a, const std::string &b);

// Native shared-library suffix for this platform (".dll" or ".so").
const char *dl_suffix();

}  // namespace gsg
