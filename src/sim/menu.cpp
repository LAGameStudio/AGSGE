// menu.cpp - see menu.h.
#include "menu.h"

#include <algorithm>
#include <cmath>

namespace gsg {

namespace {
const float kScale = 1.75f;        // 8x8 font at 14 px
const float kItemH = 36.f, kSepH = 13.f, kHeaderH = 30.f, kPadX = 18.f, kPadY = 8.f, kGap = 40.f;
const Color kAccent = rgba(0x38D6FF), kText = rgba(0xE8ECF4), kDim = rgba(0x7C8394), kOff = rgba(0x4A5060);
}  // namespace

void ContextMenu::open(std::vector<MenuItem> items, float x, float y, float bound_w, float bound_h)
{
    items_ = std::move(items);
    rows_.clear();
    float label_w = 0, hint_w = 0, cy = kPadY;
    for (const MenuItem &it : items_) {
        float h = it.separator ? kSepH : it.header ? kHeaderH : kItemH;
        rows_.push_back({cy, h});
        cy += h;
        float s = it.header ? 1.5f : kScale;
        label_w = std::max(label_w, Draw::text_width(it.label, s));
        hint_w = std::max(hint_w, Draw::text_width(it.hint, 1.5f));
    }
    bool any_sub = false;
    for (const MenuItem &it : items_) any_sub |= !it.sub.empty();
    w_ = kPadX + 18 + label_w + (hint_w > 0 ? kGap + hint_w : 0) + (any_sub ? 16.f + (hint_w > 0 ? 0 : kGap) : 0) + kPadX;
    h_ = cy + kPadY;
    x_ = std::max(4.f, std::min(x, bound_w - w_ - 4));
    y_ = std::max(4.f, std::min(y, bound_h - h_ - 4));
    hover_ = -1;
    open_ = true;
    opened_at_ = SDL_GetTicks();
    open_mx_ = x;
    open_my_ = y;
    bound_w_ = bound_w;
    bound_h_ = bound_h;
    child_of_ = -1;
    if (child_) child_->close();
}

// Opens item i's submenu beside it: to the right, or to the left when there is no room.
void ContextMenu::open_sub(int i, bool keyboard)
{
    if (i < 0 || items_[i].sub.empty() || !items_[i].enabled) return;
    if (sub_open() && child_of_ == i) return;
    if (!child_) child_.reset(new ContextMenu);
    float ry = y_ + rows_[i].y - kPadY;
    child_->open(items_[i].sub, x_ + w_ - 6, ry, bound_w_, bound_h_);
    if (child_->x_ < x_ + w_ - 6) child_->x_ = std::max(4.f, x_ - child_->w_ + 6);
    child_->open_mx_ = child_->open_my_ = -1e6f;   // its first click is always a choice
    if (keyboard) child_->move_hover(1);
    child_of_ = i;
}

int ContextMenu::item_at(float x, float y) const
{
    if (x < x_ || x > x_ + w_) return -1;
    for (size_t i = 0; i < items_.size(); i++) {
        const MenuItem &it = items_[i];
        if (it.separator || it.header) continue;
        if (y >= y_ + rows_[i].y && y < y_ + rows_[i].y + rows_[i].h) return (int)i;
    }
    return -1;
}

void ContextMenu::move_hover(int dir)
{
    int n = (int)items_.size();
    if (n == 0) return;
    int i = hover_;
    for (int tries = 0; tries < n; tries++) {
        i = i < 0 ? (dir > 0 ? 0 : n - 1) : (i + dir + n) % n;
        const MenuItem &it = items_[i];
        if (!it.separator && !it.header && it.enabled) { hover_ = i; return; }
    }
}

int ContextMenu::handle_event(const SDL_Event &e)
{
    if (!open_) return 0;
    // An open submenu takes the pointer while it is over it, and the keyboard.
    if (sub_open()) {
        bool over_child = false, key = e.type == SDL_KEYDOWN;
        if (e.type == SDL_MOUSEMOTION) over_child = child_->contains((float)e.motion.x, (float)e.motion.y);
        if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP)
            over_child = child_->contains((float)e.button.x, (float)e.button.y);
        if (key && (e.key.keysym.sym == SDLK_LEFT || e.key.keysym.sym == SDLK_ESCAPE)) {
            child_->close();
            return 0;
        }
        if (over_child || key) {
            int id = child_->handle_event(e);
            if (id) close();
            return id;
        }
        if (e.type == SDL_MOUSEMOTION) child_->hover_ = -1;
    }
    switch (e.type) {
    case SDL_MOUSEMOTION: {
        int i = item_at((float)e.motion.x, (float)e.motion.y);
        // Moving onto another item closes the submenu; empty space and gaps keep it.
        if (i >= 0) {
            hover_ = i;
            if (!items_[i].sub.empty()) open_sub(i, false);
            else if (sub_open()) child_->close();
        } else if (!sub_open()) {
            hover_ = -1;
        }
        break;
    }
    case SDL_MOUSEBUTTONDOWN: {
        float mx = (float)e.button.x, my = (float)e.button.y;
        if (!contains(mx, my)) { close(); return 0; }
        break;
    }
    case SDL_MOUSEBUTTONUP: {
        float mx = (float)e.button.x, my = (float)e.button.y;
        // The release of the right-click that opened the menu is not a choice,
        // unless the pointer moved onto an item first (press-drag-release).
        bool same_spot = std::abs(mx - open_mx_) < 4 && std::abs(my - open_my_) < 4;
        if (SDL_GetTicks() - opened_at_ < 350 && same_spot) break;
        int i = item_at(mx, my);
        if (i >= 0 && !items_[i].sub.empty()) { open_sub(i, false); break; }
        if (i >= 0 && items_[i].enabled) { close(); return items_[i].id; }
        break;
    }
    case SDL_KEYDOWN:
        switch (e.key.keysym.sym) {
        case SDLK_ESCAPE: close(); break;
        case SDLK_UP: move_hover(-1); break;
        case SDLK_DOWN: move_hover(1); break;
        case SDLK_RIGHT:
            if (hover_ >= 0) open_sub(hover_, true);
            break;
        case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE:
            if (hover_ >= 0 && !items_[hover_].sub.empty()) { open_sub(hover_, true); break; }
            if (hover_ >= 0 && items_[hover_].enabled) { close(); return items_[hover_].id; }
            break;
        }
        break;
    case SDL_WINDOWEVENT:
        if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) close();
        break;
    }
    return 0;
}

void ContextMenu::draw(Draw &d) const
{
    if (!open_) return;
    d.round_rect(x_ + 6, y_ + 8, w_, h_, 10, rgba(0x000000, 110), rgba(0x000000, 60));   // shadow
    d.round_rect(x_, y_, w_, h_, 10, rgba(0x20242C, 248), rgba(0x15171C, 248));
    d.round_frame(x_, y_, w_, h_, 10, 1.5f, rgba(0x38D6FF, 70));
    for (size_t i = 0; i < items_.size(); i++) {
        const MenuItem &it = items_[i];
        float ry = y_ + rows_[i].y, rh = rows_[i].h;
        if (it.separator) { d.rect(x_ + 12, ry + rh / 2, w_ - 24, 1, rgba(0x2E333D)); continue; }
        if (it.header) {
            d.text(x_ + kPadX, ry + (rh - 12) / 2, 1.5f, kDim, it.label);
            continue;
        }
        bool hot = ((int)i == hover_ || (sub_open() && (int)i == child_of_)) && it.enabled;
        if (hot) d.round_rect(x_ + 6, ry + 2, w_ - 12, rh - 4, 7, kAccent, rgba(0x1F9FC0));
        Color tc = !it.enabled ? kOff : hot ? rgba(0x000000) : kText;
        float ty = ry + (rh - 8 * kScale) / 2;
        if (it.checked) {   // check mark: short stroke down-right, long stroke up-right
            Color cc = hot ? rgba(0x000000) : kAccent;
            float cx = x_ + kPadX - 1, cy = ry + rh / 2;
            for (int k = 0; k < 4; k++) d.rect(cx + k, cy + k - 1, 2.5f, 2.5f, cc);
            for (int k = 0; k < 8; k++) d.rect(cx + 4 + k, cy + 2 - k, 2.5f, 2.5f, cc);
        }
        d.text(x_ + kPadX + 18, ty, kScale, tc, it.label);
        float arrow = it.sub.empty() ? 0.f : 16.f;
        if (arrow > 0) {   // submenu chevron
            float cx = x_ + w_ - kPadX - 4, cy = ry + rh / 2;
            Color ac = hot ? rgba(0x000000) : kDim;
            for (int k = 0; k < 5; k++) {
                d.rect(cx - 5 + k, cy - 5 + k, 2, 1, ac);
                d.rect(cx - 5 + k, cy + 5 - k, 2, 1, ac);
            }
        }
        if (!it.hint.empty()) {
            float hw = Draw::text_width(it.hint, 1.5f);
            d.text(x_ + w_ - kPadX - arrow - hw, ry + (rh - 12) / 2, 1.5f, hot ? rgba(0x00262F) : kDim, it.hint);
        }
    }
    if (sub_open()) child_->draw(d);
}

// ---------------------------------------------------------------------------

void PathPrompt::open(const std::string &title, const std::string &initial)
{
    title_ = title;
    text_ = initial;
    open_ = true;
    SDL_StartTextInput();
}

void PathPrompt::close()
{
    open_ = false;
    SDL_StopTextInput();
}

int PathPrompt::handle_event(const SDL_Event &e)
{
    if (!open_) return 0;
    if (e.type == SDL_TEXTINPUT) {
        text_ += e.text.text;
    } else if (e.type == SDL_KEYDOWN) {
        SDL_Keycode k = e.key.keysym.sym;
        bool ctrl = (e.key.keysym.mod & (KMOD_CTRL | KMOD_GUI)) != 0;
        if (k == SDLK_ESCAPE) { close(); return -1; }
        if (k == SDLK_RETURN || k == SDLK_KP_ENTER) {
            close();
            // Paths pasted from a file manager often arrive quoted.
            if (text_.size() >= 2 && (text_.front() == '"' || text_.front() == '\'') && text_.back() == text_.front())
                text_ = text_.substr(1, text_.size() - 2);
            return text_.empty() ? -1 : 1;
        }
        if (k == SDLK_BACKSPACE && !text_.empty()) {
            if (ctrl) {   // delete back to the previous separator
                size_t p = text_.find_last_of("/\\", text_.size() - 2);
                text_.erase(p == std::string::npos ? 0 : p + 1);
            } else {
                do text_.pop_back();   // whole UTF-8 sequence
                while (!text_.empty() && ((unsigned char)text_.back() & 0xC0) == 0x80);
            }
        }
        if (ctrl && k == SDLK_v) {
            if (char *clip = SDL_GetClipboardText()) {
                std::string c = clip;
                SDL_free(clip);
                c.erase(std::remove(c.begin(), c.end(), '\n'), c.end());
                c.erase(std::remove(c.begin(), c.end(), '\r'), c.end());
                text_ += c;
            }
        }
        if (ctrl && k == SDLK_u) text_.clear();
    }
    return 0;
}

void PathPrompt::draw(Draw &d, float bound_w, float bound_h) const
{
    if (!open_) return;
    d.rect(0, 0, bound_w, bound_h, rgba(0x000000, 140));
    float w = std::min(bound_w - 80, 1100.f), h = 150, x = (bound_w - w) / 2, y = (bound_h - h) / 2;
    d.round_rect(x + 6, y + 8, w, h, 12, rgba(0x000000, 110), rgba(0x000000, 60));
    d.round_rect(x, y, w, h, 12, rgba(0x20242C, 250), rgba(0x15171C, 250));
    d.round_frame(x, y, w, h, 12, 1.5f, rgba(0x38D6FF, 90));
    d.text(x + 24, y + 22, 2, kText, title_);
    d.round_rect(x + 20, y + 58, w - 40, 40, 6, rgba(0x0D0E11), rgba(0x0D0E11));
    // Show the end of long paths; that is where the file name is.
    float room = w - 72;
    size_t max_chars = (size_t)(room / (8 * kScale));
    std::string shown = text_.size() > max_chars ? "..." + text_.substr(text_.size() - max_chars + 3) : text_;
    float tx = x + 32;
    float tw = d.text(tx, y + 71, kScale, kText, shown);
    if ((SDL_GetTicks() / 500) % 2 == 0) d.rect(tx + tw + 2, y + 68, 2, 20, kAccent);
    d.text(x + 24, y + 116, 1.25f, kDim, "Enter load   Esc cancel   Ctrl+V paste   Ctrl+Backspace up a folder");
}

// ---------------------------------------------------------------------------

namespace {

// Greedy wrap at spaces; breaks long words (paths) at max_chars.
std::vector<std::string> wrap(const std::string &text, size_t max_chars)
{
    std::vector<std::string> out;
    std::string line;
    size_t i = 0;
    while (i < text.size()) {
        size_t sp = text.find(' ', i);
        std::string word = text.substr(i, sp == std::string::npos ? std::string::npos : sp - i);
        i = sp == std::string::npos ? text.size() : sp + 1;
        while (word.size() > max_chars) {
            if (!line.empty()) { out.push_back(line); line.clear(); }
            out.push_back(word.substr(0, max_chars));
            word.erase(0, max_chars);
        }
        if (!line.empty() && line.size() + 1 + word.size() > max_chars) { out.push_back(line); line.clear(); }
        line += (line.empty() ? "" : " ") + word;
    }
    if (!line.empty() || out.empty()) out.push_back(line);
    return out;
}

const float kNoticeText = 1.5f, kCmdText = 1.25f;

}  // namespace

void NoticeDialog::open(const std::string &title, const std::string &text)
{
    title_ = title;
    log_path_.clear();
    blocks_.clear();
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        std::string line = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = nl == std::string::npos ? text.size() + 1 : nl + 1;
        if (line.rfind("$ ", 0) == 0) blocks_.push_back({true, line.substr(2)});
        else if (line.rfind("Full log: ", 0) == 0) log_path_ = line.substr(10);
        else blocks_.push_back({false, line});
    }
    while (!blocks_.empty() && !blocks_.back().command && blocks_.back().text.empty()) blocks_.pop_back();
    open_ = true;
    hover_ = copied_ = -100;
}

std::string NoticeDialog::all_commands() const
{
    std::string s;
    for (const Block &b : blocks_)
        if (b.command) s += (s.empty() ? "" : "\n") + b.text;
    return s;
}

void NoticeDialog::press(int id)
{
    std::string clip;
    if (id >= 0) {
        int n = 0;
        for (const Block &b : blocks_)
            if (b.command && n++ == id) clip = b.text;
    } else if (id == -3) clip = all_commands();
    else if (id == -2) clip = log_path_;
    if (!clip.empty()) SDL_SetClipboardText(clip.c_str());
    copied_ = id;
    copied_at_ = SDL_GetTicks();
}

int NoticeDialog::handle_event(const SDL_Event &e)
{
    if (!open_) return kNone;
    auto at = [&](float x, float y) {
        for (const Button &b : buttons_)
            if (x >= b.r.x && x < b.r.x + b.r.w && y >= b.r.y && y < b.r.y + b.r.h) return b.id;
        return -100;
    };
    switch (e.type) {
    case SDL_MOUSEMOTION: hover_ = at((float)e.motion.x, (float)e.motion.y); break;
    case SDL_MOUSEBUTTONUP: {
        if (e.button.button != SDL_BUTTON_LEFT) break;
        int id = at((float)e.button.x, (float)e.button.y);
        if (id == -1) { open_ = false; return kClosed; }
        if (id == -2) { press(-2); return kOpenLog; }
        if (id >= 0 || id == -3) press(id);
        break;
    }
    case SDL_KEYDOWN: {
        SDL_Keycode k = e.key.keysym.sym;
        bool ctrl = (e.key.keysym.mod & (KMOD_CTRL | KMOD_GUI)) != 0;
        if (k == SDLK_ESCAPE || k == SDLK_RETURN || k == SDLK_KP_ENTER) { open_ = false; return kClosed; }
        if (ctrl && k == SDLK_c) press(-3);
        break;
    }
    }
    return kNone;
}

void NoticeDialog::draw(Draw &d, float bound_w, float bound_h) const
{
    buttons_.clear();
    if (!open_) return;
    const float w = std::min(bound_w - 60, 1180.f), pad = 28, inner = w - pad * 2;
    const float btn_w = 96, line_h = 8 * kNoticeText + 8, cmd_line_h = 8 * kCmdText + 6;
    const size_t text_chars = (size_t)(inner / (8 * kNoticeText));
    const size_t cmd_chars = (size_t)((inner - btn_w - 40) / (8 * kCmdText));

    // Measure, then draw centred.
    struct Laid { const Block *b; std::vector<std::string> lines; float h; };
    std::vector<Laid> laid;
    float body_h = 0;
    for (const Block &b : blocks_) {
        Laid l{&b, b.command ? wrap(b.text, cmd_chars) : wrap(b.text, text_chars), 0};
        if (b.command) l.h = std::max(44.f, l.lines.size() * cmd_line_h + 22) + 10;
        else l.h = b.text.empty() ? line_h * 0.6f : l.lines.size() * line_h;
        body_h += l.h;
        laid.push_back(std::move(l));
    }
    bool any_cmd = !all_commands().empty();
    float h = 70 + body_h + (log_path_.empty() ? 0 : 30) + 74;
    float x = (bound_w - w) / 2, y = std::max(10.f, (bound_h - h) / 2);

    d.rect(0, 0, bound_w, bound_h, rgba(0x000000, 150));
    d.round_rect(x + 6, y + 8, w, h, 12, rgba(0x000000, 120), rgba(0x000000, 60));
    d.round_rect(x, y, w, h, 12, rgba(0x20242C, 252), rgba(0x15171C, 252));
    d.round_frame(x, y, w, h, 12, 1.5f, rgba(0xFF6A5A, 130));
    d.disc(x + pad + 7, y + 32, 7, rgba(0xFF6A5A), rgba(0xFF6A5A));
    d.text(x + pad + 24, y + 24, 2, kText, title_);

    float cy = y + 70;
    int cmd_id = 0;
    for (const Laid &l : laid) {
        if (!l.b->command) {
            for (const std::string &t : l.lines) { d.text(x + pad, cy, kNoticeText, rgba(0xC8CDD8), t); cy += line_h; }
            if (l.b->text.empty()) cy += line_h * 0.6f;
            continue;
        }
        float bh = l.h - 10;
        d.round_rect(x + pad, cy, inner, bh, 6, rgba(0x0A0B0E), rgba(0x0A0B0E));
        d.round_frame(x + pad, cy, inner, bh, 6, 1, rgba(0x2E333D));
        float ty = cy + 11;
        d.text(x + pad + 12, ty, kCmdText, rgba(0x5A6070), "$");
        for (const std::string &t : l.lines) { d.text(x + pad + 30, ty, kCmdText, rgba(0x7FE3A0), t); ty += cmd_line_h; }
        SDL_FRect br = {x + pad + inner - btn_w - 8, cy + (bh - 30) / 2, btn_w, 30};
        bool hot = hover_ == cmd_id, done = copied_ == cmd_id && SDL_GetTicks() - copied_at_ < 1500;
        d.round_rect(br.x, br.y, br.w, br.h, 6, hot ? kAccent : rgba(0x2A3040), hot ? rgba(0x1F9FC0) : rgba(0x22262F));
        d.text_center(br.x + br.w / 2, br.y + 9, 1.5f, hot ? rgba(0x000000) : done ? rgba(0x7FE3A0) : kText, done ? "Copied" : "Copy");
        buttons_.push_back({br, cmd_id});
        cmd_id++;
        cy += l.h;
    }
    if (!log_path_.empty()) {
        cy += 6;
        d.text(x + pad, cy, 1.25f, kDim, "Log: " + (log_path_.size() > 100 ? "..." + log_path_.substr(log_path_.size() - 97) : log_path_));
        cy += 24;
    }

    // Footer buttons, right-aligned: [Copy all] [Open log] [Close]
    float fy = y + h - 52, fx = x + w - pad;
    auto footer = [&](int id, const std::string &label, bool primary) {
        float bw = Draw::text_width(label, 1.5f) + 36;
        fx -= bw;
        SDL_FRect r = {fx, fy, bw, 34};
        bool hot = hover_ == id, done = copied_ == id && SDL_GetTicks() - copied_at_ < 1500;
        Color top = hot || primary ? kAccent : rgba(0x2A3040), bot = hot || primary ? rgba(0x1F9FC0) : rgba(0x22262F);
        d.round_rect(r.x, r.y, r.w, r.h, 7, top, bot);
        d.text_center(r.x + r.w / 2, r.y + 11, 1.5f, hot || primary ? rgba(0x000000) : kText, done ? "Copied" : label);
        buttons_.push_back({r, id});
        fx -= 12;
    };
    footer(-1, "Close", true);
    if (!log_path_.empty()) footer(-2, "Open log", false);
    if (any_cmd && cmd_id > 1) footer(-3, "Copy all", false);
    d.text(x + pad, fy + 12, 1.25f, kDim, any_cmd ? "Ctrl+C copies the commands" : "");
}

}  // namespace gsg
