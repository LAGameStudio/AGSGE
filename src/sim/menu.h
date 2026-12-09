// menu.h - gsgsim's right-click menu and a one-line path prompt, drawn with Draw.
#pragma once
#include <SDL.h>

#include <memory>
#include <string>
#include <vector>

#include "draw.h"

namespace gsg {

struct MenuItem {
    int id = 0;              // returned when chosen; header and separators use 0
    std::string label;
    std::string hint;        // right-aligned, dim: shortcut or state
    bool enabled = true;
    bool checked = false;    // check mark: the cart now running, the active mode
    bool separator = false;
    bool header = false;     // non-selectable caption
    std::vector<MenuItem> sub;   // non-empty: hovering or choosing opens a submenu
};

class ContextMenu {
public:
    // x, y: cursor in layout coordinates; the menu stays inside bound_w x bound_h.
    void open(std::vector<MenuItem> items, float x, float y, float bound_w, float bound_h);
    void close() { open_ = false; if (child_) child_->close(); }
    bool is_open() const { return open_; }
    // Feed every event while open. Returns the chosen item id, 0 for none.
    // Clicking outside or pressing Esc closes the menu.
    int handle_event(const SDL_Event &e);
    void draw(Draw &d) const;

private:
    struct Row { float y, h; };
    int item_at(float x, float y) const;
    bool contains(float x, float y) const { return x >= x_ && x <= x_ + w_ && y >= y_ && y <= y_ + h_; }
    void move_hover(int dir);
    void open_sub(int i, bool keyboard);
    bool sub_open() const { return child_ && child_->open_; }

    std::vector<MenuItem> items_;
    std::vector<Row> rows_;
    float x_ = 0, y_ = 0, w_ = 0, h_ = 0;
    int hover_ = -1;
    bool open_ = false;
    uint32_t opened_at_ = 0;
    float open_mx_ = 0, open_my_ = 0;
    float bound_w_ = 0, bound_h_ = 0;
    std::unique_ptr<ContextMenu> child_;
    int child_of_ = -1;      // item whose submenu is open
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

// Modal message panel for errors that need action. Lines starting with "$ " are shell
// commands, shown in their own box with a Copy button; "Full log: PATH" adds Open log.
class NoticeDialog {
public:
    enum Action { kNone, kClosed, kOpenLog };
    void open(const std::string &title, const std::string &text);
    bool is_open() const { return open_; }
    int handle_event(const SDL_Event &e);
    void draw(Draw &d, float bound_w, float bound_h) const;
    const std::string &log_path() const { return log_path_; }
    // Commands joined by newlines (what Ctrl+C copies).
    std::string all_commands() const;

private:
    struct Block { bool command; std::string text; };
    struct Button { SDL_FRect r; int id; };   // id >= 0: copy command id; -1 close; -2 open log; -3 copy all
    void press(int id);

    std::string title_, log_path_;
    std::vector<Block> blocks_;
    bool open_ = false;
    int hover_ = -100;
    int copied_ = -100;
    uint32_t copied_at_ = 0;
    mutable std::vector<Button> buttons_;   // laid out by draw()
};

}  // namespace gsg
