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
    w_ = kPadX + 18 + label_w + (hint_w > 0 ? kGap + hint_w : 0) + kPadX;
    h_ = cy + kPadY;
    x_ = std::max(4.f, std::min(x, bound_w - w_ - 4));
    y_ = std::max(4.f, std::min(y, bound_h - h_ - 4));
    hover_ = -1;
    open_ = true;
    opened_at_ = SDL_GetTicks();
    open_mx_ = x;
    open_my_ = y;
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
    switch (e.type) {
    case SDL_MOUSEMOTION:
        hover_ = item_at((float)e.motion.x, (float)e.motion.y);
        break;
    case SDL_MOUSEBUTTONDOWN: {
        float mx = (float)e.button.x, my = (float)e.button.y;
        if (mx < x_ || mx > x_ + w_ || my < y_ || my > y_ + h_) { open_ = false; return 0; }
        break;
    }
    case SDL_MOUSEBUTTONUP: {
        float mx = (float)e.button.x, my = (float)e.button.y;
        // The release of the right-click that opened the menu is not a choice,
        // unless the pointer moved onto an item first (press-drag-release).
        bool same_spot = std::abs(mx - open_mx_) < 4 && std::abs(my - open_my_) < 4;
        if (SDL_GetTicks() - opened_at_ < 350 && same_spot) break;
        int i = item_at(mx, my);
        if (i >= 0 && items_[i].enabled) { open_ = false; return items_[i].id; }
        break;
    }
    case SDL_KEYDOWN:
        switch (e.key.keysym.sym) {
        case SDLK_ESCAPE: open_ = false; break;
        case SDLK_UP: move_hover(-1); break;
        case SDLK_DOWN: move_hover(1); break;
        case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE:
            if (hover_ >= 0 && items_[hover_].enabled) { open_ = false; return items_[hover_].id; }
            break;
        }
        break;
    case SDL_WINDOWEVENT:
        if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) open_ = false;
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
        bool hot = (int)i == hover_ && it.enabled;
        if (hot) d.round_rect(x_ + 6, ry + 2, w_ - 12, rh - 4, 7, kAccent, rgba(0x1F9FC0));
        Color tc = !it.enabled ? kOff : hot ? rgba(0x000000) : kText;
        float ty = ry + (rh - 8 * kScale) / 2;
        if (it.checked) d.disc(x_ + kPadX + 5, ry + rh / 2, 4.5f, hot ? rgba(0x000000) : kAccent, hot ? rgba(0x000000) : kAccent);
        d.text(x_ + kPadX + 18, ty, kScale, tc, it.label);
        if (!it.hint.empty()) {
            float hw = Draw::text_width(it.hint, 1.5f);
            d.text(x_ + w_ - kPadX - hw, ry + (rh - 12) / 2, 1.5f, hot ? rgba(0x00262F) : kDim, it.hint);
        }
    }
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

}  // namespace gsg
