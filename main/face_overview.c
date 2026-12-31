// Ten readings in a list.
#include "face.h"

static const struct { const char *name, *format; channel_t ch; uint32_t color; } items[] = { // no format: the value has a unit to choose
    {"RPM", "%.0f", CH_RPM, 0xFF6A2A},          {"BATTERY", "%.1f V", CH_VOLTS, 0xFFFFFF},
    {"FUEL", "%.0f%%", CH_FUEL, 0xFF6A2A},      {"BOOST", NULL, CH_BOOST, 0x3DA5FF},
    {"IGNITION", "%.1f°", CH_TIMING, 0xA875FF}, {"COOLANT", NULL, CH_COOLANT, 0xFF3B3B},
    {"INTAKE", NULL, CH_INTAKE, 0xFF3B3B},  {"AIR FLOW", NULL, CH_AIRFLOW, 0x3DA5FF},
    {"THROTTLE", "%.0f%%", CH_THROTTLE, 0xFF6A2A}, {"TRANS", NULL, CH_TRANS, 0xFF3B3B},
};
#define ITEMS ((int)(sizeof items / sizeof items[0]))

static lv_obj_t *values[ITEMS];

static void create(lv_obj_t *scr)
{
    ui_picture(scr, ART_city);
    ui_text(scr, MID, 54, 260, &race_20, lv_color_white(), "VEHICLE OVERVIEW");
    ui_text(scr, MID, 78, 200, &inter_17, HEX(0xC3CBE0), "Live data");
    for (int i = 0; i < ITEMS; i++) {
        int x = i % 2 ? 243 : 53, y = 100 + i / 2 * 56; // 170 px wide columns
        ui_box(scr, x, y + 4, 8, 8, 4, HEX(items[i].color));
        lv_obj_t *name = ui_text(scr, x + 93, y + 9, 150, &inter_17, HEX(0xD5DCEC), items[i].name);
        lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_LEFT, 0);
        values[i] = ui_text(scr, x + 85, y + 32, 166, &race_20, lv_color_white(), "--");
        lv_obj_set_style_text_align(values[i], LV_TEXT_ALIGN_RIGHT, 0);
        ui_box(scr, x, y + 46, 170, 2, 0, HEX(0xC0303A));
    }
}

static void update(const gauge_data_t *d)
{
    for (int i = 0; i < ITEMS; i++) {
        channel_t ch = items[i].ch;
        char format[24];
        if (!items[i].format)
            snprintf(format, sizeof format, "%%.%df%s%s", ch == CH_AIRFLOW || (ch == CH_BOOST && ui_us()),
                     ch == CH_BOOST || ch == CH_AIRFLOW ? " " : "", ui_unit(ch));
        ui_set_number(values[i], ui_value(d, ch), items[i].format ? items[i].format : format);
        if (ch == CH_FUEL) ui_color_fuel(values[i], d, lv_color_white());
    }
}

const face_t face_overview = {
    BIT_OF(CH_RPM) | BIT_OF(CH_VOLTS) | BIT_OF(CH_FUEL) | BIT_OF(CH_BOOST) | BIT_OF(CH_TIMING) | BIT_OF(CH_COOLANT)
    | BIT_OF(CH_INTAKE) | BIT_OF(CH_AIRFLOW) | BIT_OF(CH_THROTTLE) | BIT_OF(CH_TRANS),
    false, create, update, {ART_city}};
