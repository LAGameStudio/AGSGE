// menu.h - gsgsim's right-click menu and a one-line path prompt, drawn with Draw.
#pragma once
#include <SDL.h>

#include <string>
#include <vector>

#include "draw.h"

namespace gsg {

struct MenuItem {
    int id = 0;              // returned when chosen; header and separators use 0
    std::string label;
    std::string hint;        // right-aligned, dim: shortcut or state
    bool enabled = true;
    bool checked = false;    // accent dot: the cart now running
    bool separator = false;
    bool header = false;     // non-selectable caption
};

class ContextMenu {
public:
    // x, y: cursor in layout coordinates; the menu stays inside bound_w x bound_h.
    void open(std::vector<MenuItem> items, float x, float y, float bound_w, float bound_h);
    void close() { open_ = false; }
    bool is_open() const { return open_; }
    // Feed every event while open. Returns the chosen item id, 0 for none.
    // Clicking outside or pressing Esc closes the menu.
    int handle_event(const SDL_Event &e);
    void draw(Draw &d) const;

private:
    struct Row { float y, h; };
    int item_at(float x, float y) const;
    void move_hover(int dir);

    std::vector<MenuItem> items_;
    std::vector<Row> rows_;
    float x_ = 0, y_ = 0, w_ = 0, h_ = 0;
    int hover_ = -1;
    bool open_ = false;
    uint32_t opened_at_ = 0;
    float open_mx_ = 0, open_my_ = 0;
};

// Modal text field for typing a path when the desktop has no file dialog.
class PathPrompt {
public:
    void open(const std::string &title, const std::string &initial);
    void close();
    bool is_open() const { return open_; }
    // 1 = accepted (text() holds the path), -1 = cancelled, 0 = still editing.
    int handle_event(const SDL_Event &e);
    const std::string &text() const { return text_; }
    void draw(Draw &d, float bound_w, float bound_h) const;

private:
    std::string title_, text_;
    bool open_ = false;
};

}  // namespace gsg
