#pragma once

#include <lvgl.h>
#include "home_assistant/energy_values.h"

namespace sunton {
// Draw the 658 x 344 content area in place. Snapshot strings remain valid for
// the whole LVGL frame. No framebuffer or per-segment widgets are needed.
inline void DrawEnergy(lv_layer_t* layer, int x0, int y0, const ha::EnergyValues& v,
                       const lv_font_t* body, const lv_font_t* medium, const lv_font_t* large,
                       bool light) {
    const uint32_t card = light ? 0xeef4f7 : 0x142338, edge = light ? 0xc2d6e0 : 0x263e55;
    const uint32_t blue = light ? 0x08689b : 0x61b8ff, amber = light ? 0x995200 : 0xffc763;
    const uint32_t mint = light ? 0x007363 : 0x45dfc5, green = light ? 0x006a51 : 0x46dfab;
    const uint32_t muted = light ? 0x506975 : 0x93abc4, white = light ? 0x162c38 : 0xf0f5ff;
    auto box = [&](int x, int y, int w, int h, int radius, uint32_t color, int border = 0) {
        lv_draw_rect_dsc_t d;
        lv_draw_rect_dsc_init(&d);
        d.radius = radius;
        d.bg_color = lv_color_hex(color);
        d.bg_opa = LV_OPA_COVER;
        d.border_width = border;
        d.border_color = lv_color_hex(edge);
        lv_area_t a{x + x0, y + y0, x + x0 + w - 1, y + y0 + h - 1};
        lv_draw_rect(layer, &d, &a);
    };
    auto line = [&](int x, int y, int a, int b, uint32_t color, int w = 2) {
        lv_draw_line_dsc_t d;
        lv_draw_line_dsc_init(&d);
        d.p1.x = x + x0;
        d.p1.y = y + y0;
        d.p2.x = a + x0;
        d.p2.y = b + y0;
        d.color = lv_color_hex(color);
        d.width = w;
        d.round_start = d.round_end = 1;
        lv_draw_line(layer, &d);
    };
    auto text = [&](int x, int y, int w, const char* str, const lv_font_t* font, uint32_t color,
                    lv_text_align_t align = LV_TEXT_ALIGN_CENTER) {
        lv_point_t size{};
        lv_text_get_size(&size, str, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (size.x > w && font == large)
            font = medium;
        lv_draw_label_dsc_t d;
        lv_draw_label_dsc_init(&d);
        d.text = str;
        d.font = font;
        d.color = lv_color_hex(color);
        d.align = align;
        int top = y0 + y - font->line_height / 2;
        lv_area_t a{x + x0, top, x + x0 + w - 1, top + font->line_height - 1};
        lv_draw_label(layer, &d, &a);
    };
    auto top = [&](int x, const char* name, const std::string& value, const char* sub,
                   uint32_t color) {
        box(x, 0, 188, 140, 15, card, 1);
        text(x, 54, 188, name, body, muted);
        text(x + 3, 86, 182, value.c_str(), large, color);
        text(x, 119, 188, sub, body, color);
    };
    top(0, "Сеть", v.grid_power, v.grid_voltage.c_str(), blue);
    top(235, "Инвертор", v.output_voltage, v.mode.c_str(), amber);
    top(470, "Дом", v.load, "Нагрузка", mint);
    // Transmission tower, DC/AC converter and house.
    for (int s : {-1, 1}) {
        line(94, 11, 94 + s * 9, 39, blue);
        line(94, 12, 94 + s * 11, 20, blue);
        line(94, 20, 94 + s * 13, 29, blue);
        line(94 + s * 7, 29, 94 - s * 8, 39, blue);
    }
    line(83, 20, 105, 20, blue);
    line(81, 29, 107, 29, blue);
    box(317, 11, 25, 29, 5, amber);
    box(319, 13, 21, 25, 3, card);
    line(322, 22, 325, 18, amber);
    line(325, 18, 328, 18, amber);
    line(328, 18, 332, 24, amber);
    line(332, 24, 334, 24, amber);
    line(334, 24, 337, 20, amber);
    line(322, 30, 336, 30, amber);
    line(322, 34, 328, 34, amber);
    for (int s : {-1, 1}) {
        line(564, 12, 564 + s * 14, 24, mint);
        line(564 + s * 10, 21, 564 + s * 10, 38, mint);
        line(564 + s * 3, 29, 564 + s * 3, 38, mint);
    }
    line(554, 38, 574, 38, mint);
    line(561, 29, 567, 29, mint);
    auto flow = [&](int x, bool reverse, bool active) {
        int sign = reverse ? -1 : 1;
        int end = x + (reverse ? 0 : 36);
        for (int i = 0; i < 4; i++)
            line(x + i * 10, 70, x + i * 10 + 5, 70, active ? mint : edge);
        if (active) {
            line(end, 70, end - sign * 5, 65, mint);
            line(end, 70, end - sign * 5, 75, mint);
        }
    };
    flow(193, v.reverse, v.grid_flow);
    flow(428, false, v.house_flow);
    box(0, 151, 658, 111, 14, card);
    text(15, 176, 313, "Аккумулятор", medium, white, LV_TEXT_ALIGN_LEFT);
    text(330, 176, 313, v.charge.c_str(), large, green, LV_TEXT_ALIGN_RIGHT);
    for (int i = 0; i < 32; i++)
        box(11 + i * 20, 201, 17, 17, 3, i < v.segments ? green : edge);
    text(15, 239, 325, v.battery_details.c_str(), body, muted, LV_TEXT_ALIGN_LEFT);
    auto powerColor = v.direction < 0 ? amber : green;
    text(365, 239, 278, v.battery_power.c_str(), medium, powerColor, LV_TEXT_ALIGN_RIGHT);
    if (v.direction) {
        lv_point_t size{};
        lv_text_get_size(&size, v.battery_power.c_str(), medium, 0, 0, LV_COORD_MAX,
                         LV_TEXT_FLAG_NONE);
        int x = 632 - size.x, y = 238 - 7 * v.direction;
        line(x, y, x, 238 + 7 * v.direction, powerColor);
        for (int s : {-1, 1})
            line(x, y, x + 4 * s, y + 4 * v.direction, powerColor);
    }
    auto footer = [&](int x, const char* name, const std::string& value) {
        box(x, 273, 212, 71, 12, card);
        text(x + 13, 293, 186, name, body, muted, LV_TEXT_ALIGN_LEFT);
        text(x + 13, 322, 186, value.c_str(), medium, white, LV_TEXT_ALIGN_LEFT);
    };
    footer(0, "Автономность", v.runtime);
    footer(223, "За сегодня", v.today);
    footer(446, "Резерв", v.reserve);
}
}  // namespace sunton
