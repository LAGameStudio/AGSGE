// replay.h - deterministic input recordings (.gsgrec).
//
// File layout (little-endian):
//   char[8]  "GSGREC1\0"
//   u32      title length, then title bytes (machine title, informative)
//   u64      snapshot length, then snapshot bytes (Machine::save_state)
//   u64      frame count, then that many gsg_input records (raw struct)
#pragma once
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "gsg/gsg.h"

namespace gsg {

struct Recording {
    std::string title;
    std::vector<uint8_t> snapshot;
    std::vector<gsg_input> inputs;

    bool save(const std::string &path) const
    {
        FILE *f = fopen(path.c_str(), "wb");
        if (!f) return false;
        fwrite("GSGREC1", 1, 8, f);
        uint32_t tl = (uint32_t)title.size();
        fwrite(&tl, 4, 1, f);
        fwrite(title.data(), 1, tl, f);
        uint64_t sl = snapshot.size();
        fwrite(&sl, 8, 1, f);
        fwrite(snapshot.data(), 1, snapshot.size(), f);
        uint64_t n = inputs.size();
        fwrite(&n, 8, 1, f);
        if (n) fwrite(inputs.data(), sizeof(gsg_input), inputs.size(), f);
        return fclose(f) == 0;
    }

    bool load(const std::string &path)
    {
        FILE *f = fopen(path.c_str(), "rb");
        if (!f) return false;
        char magic[8];
        uint32_t tl = 0;
        uint64_t sl = 0, n = 0;
        bool ok = fread(magic, 1, 8, f) == 8 && memcmp(magic, "GSGREC1", 8) == 0 && fread(&tl, 4, 1, f) == 1 &&
                  tl < (1u << 16);
        if (ok) {
            title.resize(tl);
            ok = fread(&title[0], 1, tl, f) == tl && fread(&sl, 8, 1, f) == 1 && sl < (1ull << 30);
        }
        if (ok) {
            snapshot.resize((size_t)sl);
            ok = fread(snapshot.data(), 1, (size_t)sl, f) == sl && fread(&n, 8, 1, f) == 1 && n < (1ull << 26);
        }
        if (ok) {
            inputs.resize((size_t)n);
            ok = n == 0 || fread(inputs.data(), sizeof(gsg_input), (size_t)n, f) == n;
        }
        fclose(f);
        return ok;
    }
};

}  // namespace gsg
