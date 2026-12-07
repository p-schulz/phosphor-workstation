// Page X — EXTERNAL: external plugins (M10 P3, docs/plugins.md §5.1). BROWSE lists what the last
// scan found and loads a plugin into the current instrument (instruments) or an effect slot
// (effects); PARAMS shows the parameters of one plugin of the project in pages of 16, editable with
// the keys and the light pen and MIDI-learnable (L). Parameter values are the plugin's own state.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>

#include "core/text.h"
#include "ui/layout.h"
#include "ui/midi_learn.h"
#include "ui/pages/pages.h"
#include "ui/song_commands.h"
#include "ui/ui.h"
#include "ui/widgets.h"

namespace phos::ui {

namespace {

constexpr int kPerPage = 16;
constexpr int kListTop = 5;
constexpr int kListRows = 20; // rows 5..24
constexpr int kZoneView = 1000;
constexpr int kZoneSlot = 1100;
constexpr int kZonePrev = 1200;
constexpr int kZoneNext = 1201;
constexpr int kZoneRow = 100;

constexpr std::array<std::string_view, 2> kViews = {"BROWSE", "PARAMS"};
constexpr std::array<std::string_view, 6> kSlots = {"INS 1", "INS 2", "M1", "M2", "RA", "RB"};
constexpr std::array<std::string_view, 6> kSlotArgs = {"1", "2", "M1", "M2", "RA", "RB"};

class ExternalPage final : public Page {
public:
    std::string_view id() const override { return "X"; }
    std::string_view title() const override { return "EXTERNAL"; }
    bool has_fields() const override { return true; }

    bool show(std::string_view view) override {
        for (std::size_t i = 0; i < kViews.size(); ++i) {
            if (view == kViews[i]) {
                view_ = static_cast<int>(i);
                return true;
            }
        }
        return false;
    }

    void enter(Ui& ui) override {
        if (view_ < 0) { // first visit: the parameters when the project has a plugin, else the browser
            view_ = shown_plugin(ui) != 0 ? 1 : 0;
        }
        last_uid_ = shown_plugin(ui);
    }

    bool on_key(const InputEvent& ev, Ui& ui) override {
        if (ev.type == InputEvent::Type::Text) {
            if (view_ == 1 && (ev.ch == '+' || ev.ch == '=' || ev.ch == '-' || ev.ch == '_')) {
                change(ui, (ev.ch == '+' || ev.ch == '=') ? 1 : -1, false);
                return true;
            }
            return false;
        }
        const bool big = (ev.mods & kModShift) != 0;
        return view_ == 1 ? params_key(ev, ui, big) : browse_key(ev, ui);
    }

    void update(const InputState&, Ui& ui) override {
        if (const std::uint32_t uid = shown_plugin(ui); uid != last_uid_) { // another plugin: from its start
            last_uid_ = uid;
            param_page_ = 0;
            focus_ = 0;
        }
        const int pages = std::max(1, (param_count(ui) + kPerPage - 1) / kPerPage);
        param_page_ = std::min(param_page_, pages - 1);
        focus_ = std::clamp(focus_, 0, std::max(0, page_count(ui) - 1));
        move(ui, 0); // the catalog may have changed (a scan)
    }

    void on_zone(int zone, int wheel, Ui& ui) override {
        if (zone >= kZoneView && zone < kZoneView + static_cast<int>(kViews.size())) {
            view_ = zone - kZoneView;
        } else if (zone >= kZoneSlot && zone < kZoneSlot + static_cast<int>(kSlots.size())) {
            slot_ = zone - kZoneSlot;
        } else if (zone == kZonePrev || zone == kZoneNext) {
            ui.execute(zone == kZoneNext ? "PLUGIN NEXT" : "PLUGIN PREV");
            param_page_ = 0;
        } else if (view_ == 0 && zone >= kZoneRow && zone < kZoneRow + kListRows) {
            if (wheel != 0) {
                move(ui, wheel > 0 ? -3 : 3);
            } else if (top_ + zone - kZoneRow == sel_) {
                load(ui); // a second press on the selected row loads it
            } else {
                sel_ = top_ + zone - kZoneRow;
            }
        } else if (view_ == 1 && zone >= 0 && zone < kPerPage) {
            focus_ = zone;
            if (wheel != 0) {
                change(ui, wheel, false);
            }
        }
    }

    void draw(gfx::Canvas& c, const Ui& ui) const override {
        const int view = view_ < 0 ? 0 : view_;
        widgets::option_group(c, ui, 1, 2, kViews, view, false, kZoneView);
        const std::string formats = ui.app().plugin_formats();
        std::string right = ui.app().plugin_scan_status();
        if (right.empty()) {
            right = formats.empty() ? "NO PLUGIN FORMATS IN THIS BUILD" : "FORMATS: " + formats;
        }
        widgets::small_text(c, ui, px(kCols - 1) - static_cast<int>(right.size()) * 6, py(2) + 3, right, gfx::kInkDim);
        if (view == 1) {
            draw_params(c, ui);
        } else {
            draw_browser(c, ui);
        }
    }

private:
    // --- BROWSE ---------------------------------------------------------------------------
    bool browse_key(const InputEvent& ev, Ui& ui) {
        switch (ev.key) {
        case Key::Up:
            if (sel_ == 0) {
                ui.set_focus(Focus::Command);
            } else {
                move(ui, -1);
            }
            return true;
        case Key::Down:
            move(ui, 1);
            return true;
        case Key::PageUp:
        case Key::PageDown:
            move(ui, ev.key == Key::PageUp ? -kListRows : kListRows);
            return true;
        case Key::Left:
        case Key::Right:
            slot_ = (slot_ + (ev.key == Key::Right ? 1 : -1) + static_cast<int>(kSlots.size())) %
                    static_cast<int>(kSlots.size());
            return true;
        case Key::Enter:
            load(ui);
            return true;
        case Key::Tab:
            view_ = 1;
            return true;
        default:
            return false;
        }
    }

    static std::string instrument_label(int index) {
        char buf[24];
        std::snprintf(buf, sizeof buf, "INSTRUMENT %02d", index + 1);
        return buf;
    }
    std::string slot_label(const model::Document& doc) const {
        const std::string s(kSlots[static_cast<std::size_t>(slot_)]);
        if (s[0] == 'I') {
            return std::string("TRACK ") + model::track_label(doc.song.current_track) + " INSERT " + s.substr(4);
        }
        return s[0] == 'M' ? "MASTER INSERT " + s.substr(1) : "RETURN " + s.substr(1);
    }

    void move(Ui& ui, int delta) {
        const int n = static_cast<int>(ui.app().plugin_catalog().size());
        sel_ = std::clamp(sel_ + delta, 0, std::max(0, n - 1));
        if (sel_ < top_) {
            top_ = sel_;
        } else if (sel_ >= top_ + kListRows) {
            top_ = sel_ - kListRows + 1;
        }
    }

    void load(Ui& ui) {
        const auto& cat = ui.app().plugin_catalog();
        if (sel_ < 0 || sel_ >= static_cast<int>(cat.size())) {
            return;
        }
        const auto& choice = cat[static_cast<std::size_t>(sel_)];
        const std::string cmd = choice.instrument ? "PLUGIN " + choice.name
                                                  : "FX " + std::string(kSlotArgs[static_cast<std::size_t>(slot_)]) +
                                                        " PLUGIN " + choice.name;
        if (ui.execute(cmd)) {
            view_ = 1;
            focus_ = 0;
            param_page_ = 0;
        }
    }

    void draw_browser(gfx::Canvas& c, const Ui& ui) const {
        const bool fields = ui.focus() == Focus::Fields;
        widgets::text(c, ui, 1, 3, "EFFECTS INTO", gfx::kInkLabel);
        widgets::option_group(c, ui, 14, 3, kSlots, slot_, false, kZoneSlot);
        widgets::small_text(c, ui, px(2), py(4) + 3, "KIND", gfx::kInkDim);
        widgets::small_text(c, ui, px(7), py(4) + 3, "NAME", gfx::kInkDim);
        widgets::small_text(c, ui, px(38), py(4) + 3, "VENDOR", gfx::kInkDim);
        widgets::small_text(c, ui, px(56), py(4) + 3, "FORMAT", gfx::kInkDim);

        const auto& cat = ui.app().plugin_catalog();
        if (cat.empty()) {
            widgets::text(c, ui, 2, kListTop + 1,
                          ui.app().plugin_formats().empty() ? "THIS BUILD HOSTS NO PLUGINS"
                                                            : "NO PLUGINS FOUND. INSTALL VST3 PLUGINS, THEN",
                          gfx::kInkDim);
            if (!ui.app().plugin_formats().empty()) {
                widgets::text(c, ui, 2, kListTop + 2, "TYPE PLUGINS RESCAN.", gfx::kInkDim);
            }
        }
        for (int r = 0; r < kListRows; ++r) {
            const int index = top_ + r;
            if (index >= static_cast<int>(cat.size())) {
                break;
            }
            const auto& e = cat[static_cast<std::size_t>(index)];
            const int row = kListTop + r;
            const bool selected = index == sel_;
            const gfx::Rect rect = cells(1, row, kCols - 2, 1);
            std::uint8_t ink = gfx::kInkText;
            std::uint8_t dim = gfx::kInkDim;
            if (selected) {
                c.fill_rect(rect, fields ? gfx::kInkSelect : gfx::kInkField);
                ink = fields ? gfx::kInkBg : gfx::kInkBright;
                dim = fields ? gfx::kInkBg : gfx::kInkText;
            }
            widgets::text(c, ui, 2, row, e.instrument ? "INST" : "FX", dim);
            widgets::text(c, ui, 7, row, fit(to_upper(e.name), 30), ink);
            widgets::text(c, ui, 38, row, fit(to_upper(e.vendor), 17), dim);
            widgets::text(c, ui, 56, row, fit(to_upper(e.format), 6), dim);
            ui.add_zone(rect, ZoneOwner::Page, kZoneRow + r);
        }
        if (static_cast<int>(cat.size()) > kListRows) {
            char buf[24];
            std::snprintf(buf, sizeof buf, "%d-%d / %d", top_ + 1,
                          std::min(top_ + kListRows, static_cast<int>(cat.size())), static_cast<int>(cat.size()));
            widgets::small_text(c, ui, px(50), py(25) + 2, buf, gfx::kInkDim);
        }
        const auto& doc = ui.app().workspace().doc();
        std::string where;
        if (sel_ < static_cast<int>(cat.size())) {
            where = cat[static_cast<std::size_t>(sel_)].instrument ? instrument_label(doc.current) : slot_label(doc);
        }
        widgets::small_text(c, ui, px(1), py(26) + 2,
                            "ENTER = LOAD INTO " + where + "   LEFT/RIGHT = EFFECT SLOT   PLUGINS RESCAN = SCAN",
                            gfx::kInkDim);
    }

    // --- PARAMS ---------------------------------------------------------------------------
    bool params_key(const InputEvent& ev, Ui& ui, bool big) {
        const int count = page_count(ui);
        switch (ev.key) {
        case Key::Up:
            if (focus_ == 0) {
                ui.set_focus(Focus::Command);
            } else {
                --focus_;
            }
            return true;
        case Key::Down:
            focus_ = std::min(focus_ + 1, std::max(0, count - 1));
            return true;
        case Key::Tab:
            view_ = 0;
            return true;
        case Key::Left:
            change(ui, -1, big);
            return true;
        case Key::Right:
        case Key::Enter:
            change(ui, 1, big);
            return true;
        case Key::PageUp:
        case Key::PageDown: {
            const int pages = std::max(1, (param_count(ui) + kPerPage - 1) / kPerPage);
            param_page_ = std::clamp(param_page_ + (ev.key == Key::PageDown ? 1 : -1), 0, pages - 1);
            focus_ = std::min(focus_, std::max(0, page_count(ui) - 1));
            return true;
        }
        default:
            return false;
        }
    }

    static engine::PluginInstance* instance(const Ui& ui, std::uint32_t uid) {
        engine::PluginInstance* p = uid ? ui.app().plugin_instance(uid) : nullptr;
        return p && p->loaded() ? p : nullptr;
    }
    int param_count(const Ui& ui) const {
        const auto* p = instance(ui, shown_plugin(ui));
        return p ? static_cast<int>(p->processor()->params().size()) : 0;
    }
    int page_count(const Ui& ui) const { return std::clamp(param_count(ui) - param_page_ * kPerPage, 0, kPerPage); }
    const engine::PluginParamInfo* focused_param(const Ui& ui, engine::PluginInstance** out) const {
        auto* p = instance(ui, shown_plugin(ui));
        const int index = param_page_ * kPerPage + focus_;
        if (!p || index >= static_cast<int>(p->processor()->params().size())) {
            return nullptr;
        }
        *out = p;
        return &p->processor()->params()[static_cast<std::size_t>(index)];
    }

    static double step_of(const engine::PluginParamInfo& info, bool big) {
        return info.steps > 0 ? 1.0 / info.steps : (big ? 0.1 : 0.01);
    }

    static void set(Ui& ui, engine::PluginInstance& p, const engine::PluginParamInfo& info, double v) {
        if (info.steps > 0) {
            v = std::round(std::clamp(v, 0.0, 1.0) * info.steps) / info.steps;
        }
        p.set_param(info.id, v);
        ui.app().workspace().note_outside_edit();
    }

    void change(Ui& ui, int dir, bool big) {
        engine::PluginInstance* p = nullptr;
        const engine::PluginParamInfo* info = focused_param(ui, &p);
        if (!info || info->read_only) {
            return;
        }
        set(ui, *p, *info, p->processor()->param_value(info->id) + dir * step_of(*info, big));
    }

    static std::string value_text(const engine::PluginInstance& p, const engine::PluginParamInfo& info) {
        const double v = p.processor()->param_value(info.id);
        std::string text = to_upper(p.processor()->param_text(info.id, v));
        if (text.empty()) {
            char buf[16];
            std::snprintf(buf, sizeof buf, "%5.1f", v * 100.0);
            text = buf;
        }
        return text;
    }

    void draw_params(gfx::Canvas& c, const Ui& ui) const {
        const bool fields = ui.focus() == Focus::Fields;
        const model::Document& doc = ui.app().workspace().doc();
        const std::uint32_t uid = shown_plugin(ui);
        const model::PluginRef* ref = model::find_plugin(doc.plugins, uid);
        widgets::button(c, ui, 1, 3, "<", false, kZonePrev);
        widgets::button(c, ui, 4, 3, ">", false, kZoneNext);
        if (!ref) {
            widgets::text(c, ui, 7, 3, "NO PLUGIN IN THIS PROJECT", gfx::kInkDim);
            widgets::text(c, ui, 2, 6, "BROWSE (TAB) LISTS THE INSTALLED PLUGINS; ENTER LOADS ONE.", gfx::kInkDim);
            widgets::text(c, ui, 2, 7, "OR: PLUGIN <NAME>, FX 1|2|M1|M2|RA|RB PLUGIN <NAME>", gfx::kInkDim);
            return;
        }
        widgets::text(c, ui, 7, 3, fit(to_upper(ref->name), 26), gfx::kInkBright);
        const std::string where = plugin_place(doc, uid) + "  " + to_upper(ref->format) + "  " + to_upper(ref->vendor);
        widgets::small_text(c, ui, px(34), py(3) + 3, fit(where, 48), gfx::kInkDim);

        const engine::PluginInstance* p = instance(ui, uid);
        if (!p) {
            const auto* any = ui.app().plugin_instance(uid);
            widgets::text(c, ui, 2, 6, any ? "NOT INSTALLED (OR IT DID NOT LOAD): SILENT, STATE KEPT" : "LOADING ...",
                          any ? gfx::kInkWarn : gfx::kInkDim);
            if (any) {
                widgets::text(c, ui, 2, 7, "INSTALL IT, THEN PLUGINS RESCAN.", gfx::kInkDim);
            }
            return;
        }
        const auto& params = p->processor()->params();
        if (params.empty()) {
            widgets::text(c, ui, 2, 6, "THIS PLUGIN SHOWS NO PARAMETERS", gfx::kInkDim);
        }
        widgets::frame(c, ui, gfx::Rect{2, py(5) - 4, kCanvasW - 4, py(21) - py(5) + 4});
        for (int i = 0; i < kPerPage; ++i) {
            const int index = param_page_ * kPerPage + i;
            if (index >= static_cast<int>(params.size())) {
                break;
            }
            const auto& info = params[static_cast<std::size_t>(index)];
            const int col = i < 8 ? 2 : 33;
            const int row = 5 + (i % 8) * 2;
            char num[16];
            std::snprintf(num, sizeof num, "%3d", index + 1);
            widgets::small_text(c, ui, px(col) - 2, py(row) + 3, num, gfx::kInkDim);
            widgets::text(c, ui, col + 3, row, fit(to_upper(info.name), 13),
                          info.read_only ? gfx::kInkDim : gfx::kInkLabel);
            widgets::value_field(c, ui, col + 17, row, 12, value_text(*p, info), fields && focus_ == i, i);
            // The normalised value as a bar under the field.
            const gfx::Rect bar{px(col + 17), py(row) + kCellH + 1, px(12), 3};
            c.rect(bar, gfx::kInkGrid);
            const double v = std::clamp(p->processor()->param_value(info.id), 0.0, 1.0);
            c.fill_rect(gfx::Rect{bar.x, bar.y, static_cast<int>(std::lround(v * bar.w)), bar.h}, gfx::kInkText);
        }
        const int pages = std::max(1, (static_cast<int>(params.size()) + kPerPage - 1) / kPerPage);
        char buf[96];
        std::snprintf(buf, sizeof buf, "PARAMETERS %d-%d OF %zu   PAGE %d / %d", param_page_ * kPerPage + 1,
                      std::min((param_page_ + 1) * kPerPage, static_cast<int>(params.size())), params.size(),
                      param_page_ + 1, pages);
        widgets::small_text(c, ui, px(2), py(21) + 4, buf, gfx::kInkDim);
        widgets::small_text(c, ui, px(1), py(26) + 2,
                            "ARROWS SELECT, LEFT/RIGHT CHANGE (SHIFT = x10), PGUP/PGDN = PAGE, L = MIDI LEARN",
                            gfx::kInkDim);
    }

    // MIDI learn: the focused parameter of the shown plugin; the address is (uid, parameter id).
    std::optional<LearnTarget> learn_target(const Ui& ui) const override {
        engine::PluginInstance* p = nullptr;
        const engine::PluginParamInfo* info = view_ == 1 ? focused_param(ui, &p) : nullptr;
        if (!info || info->read_only) {
            return std::nullopt;
        }
        const model::PluginRef* ref = model::find_plugin(ui.app().workspace().doc().plugins, shown_plugin(ui));
        return LearnTarget{to_upper(ref ? ref->name.substr(0, 12) + " " : std::string{}) + to_upper(info->name),
                           {static_cast<int>(shown_plugin(ui)), static_cast<int>(info->id), 0, 0}};
    }

    std::optional<std::string> learn_apply(Ui& ui, const LearnTarget& t, const ControlValue& v) override {
        const auto uid = static_cast<std::uint32_t>(t.at[0]);
        const auto id = static_cast<std::uint32_t>(t.at[1]);
        engine::PluginInstance* p = instance(ui, uid);
        if (!p) {
            return std::nullopt;
        }
        for (const auto& info : p->processor()->params()) {
            if (info.id != id) {
                continue;
            }
            const double now = p->processor()->param_value(id);
            set(ui, *p, info, v.relative ? now + v.steps * step_of(info, false) : static_cast<double>(v.unit));
            return to_upper(info.name) + " " + value_text(*p, info);
        }
        return std::nullopt;
    }

    int view_ = -1; // -1: not visited yet
    int sel_ = 0;
    int top_ = 0;
    int slot_ = 0;
    int focus_ = 0;
    int param_page_ = 0;
    std::uint32_t last_uid_ = 0;
};

} // namespace

std::unique_ptr<Page> make_external_page() { return std::make_unique<ExternalPage>(); }

} // namespace phos::ui
