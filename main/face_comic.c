// Three faces in one comic style: tachometer, temperatures and boost, tires.
#include "face.h"

#define YELLOW HEX(0xF7E733)
#define PURPLE HEX(0x7A3FE0)
#define VIOLET HEX(0xA875FF)
#define CREAM HEX(0xFBF4E6)
#define RED HEX(0xFF3B3B)
#define TEAL HEX(0x3FE0B8)

#define START 140.0f // dial angle at 0 rpm
#define SWEEP 260.0f
#define RPM_MAX 8000
#define TIRE_LOW 190 // kPa

typedef struct { lv_obj_t *shadow, *face; } shadowed_t;

static shadowed_t shadowed(lv_obj_t *p, int cx, int cy, int w, const lv_font_t *font)
{
    int off = font == &comic_96 ? 5 : 3;
    shadowed_t t;
    t.shadow = ui_text(p, cx + off, cy + off, w, font, lv_color_black(), "--");
    t.face = ui_text(p, cx, cy, w, font, CREAM, "--");
    return t;
}

static void set_shadowed(shadowed_t t, float v, const char *format)
{
    ui_set_number(t.shadow, v, format);
    ui_set_number(t.face, v, format);
}

static void set_shadowed_channel(shadowed_t t, const gauge_data_t *d, channel_t ch)
{
    ui_set_channel(t.shadow, d, ch);
    ui_set_channel(t.face, d, ch);
}

static void frame(lv_obj_t *scr, art_t picture, int flag_y)
{
    ui_picture(scr, picture);
    ui_ring(scr, 456, 4, YELLOW);
    for (int i = 0; i < 6; i++)
        ui_box(scr, MID - 30 + i * 10, flag_y + (i % 2) * 8, 10, 8, 0, i % 2 ? YELLOW : CREAM);
}

static void badge(lv_obj_t *scr, int y)
{
    ui_box(scr, MID - 66, y - 2, 20, 4, 2, YELLOW);
    ui_box(scr, MID + 46, y - 2, 20, 4, 2, YELLOW);
    ui_box(scr, MID - 40, y - 15, 80, 30, 10, PURPLE);
    ui_text(scr, MID, y + 1, 80, &comic_22, CREAM, "PONY");
}

// Tachometer

static lv_obj_t *arc, *knob, *speed_unit;
static shadowed_t tach_rpm, tach_speed;

static void draw_ticks(lv_layer_t *layer)
{
    for (int i = 0; i <= 40; i++)
        ui_radial(layer, START + SWEEP * i / 40, i % 5 ? 200 : 194, 208, i % 5 ? 2 : 4,
                  i * 200 >= RPM_RED ? RED : CREAM);
}

static void tach_create(lv_obj_t *scr)
{
    frame(scr, ART_comic, 82);
    ui_canvas(scr, draw_ticks);
    for (int i = 0; i <= 8; i++) {
        int x, y;
        char s[4];
        ui_point(START + SWEEP * i / 8, 176, &x, &y);
        snprintf(s, sizeof s, "%d", i);
        ui_text(scr, x, y, 30, &comic_22, i * 1000 >= RPM_RED ? RED : CREAM, s);
    }
    arc = lv_arc_create(scr);
    lv_obj_set_size(arc, 440, 440);
    lv_obj_center(arc);
    lv_arc_set_bg_angles(arc, START, (int)(START + SWEEP) % 360);
    lv_arc_set_range(arc, 0, RPM_MAX);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 9, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, YELLOW, LV_PART_INDICATOR);
    knob = ui_box(scr, 0, 0, 16, 16, 8, CREAM);

    ui_text(scr, MID, 122, 150, &comic_22, CREAM, "LET'S GO!");
    tach_rpm = shadowed(scr, MID, 188, 290, &comic_96);
    ui_text(scr, MID, 247, 80, &comic_22, CREAM, "RPM");
    lv_obj_t *pill = ui_box(scr, MID - 100, 268, 200, 80, 40, PURPLE);
    lv_obj_set_style_border_width(pill, 3, 0);
    lv_obj_set_style_border_color(pill, lv_color_black(), 0);
    tach_speed = shadowed(pill, 74, 39, 116, &comic_54);
    speed_unit = ui_text(pill, 155, 44, 70, &comic_22, CREAM, "");
    badge(scr, 386);
}

static void tach_update(const gauge_data_t *d)
{
    float r = isnan(d->v[CH_RPM]) ? 0 : fminf(d->v[CH_RPM], RPM_MAX);
    int x, y;
    lv_arc_set_value(arc, (int)r);
    ui_set_color(arc, LV_PART_INDICATOR, LV_STYLE_ARC_COLOR, r >= RPM_RED ? RED : YELLOW);
    ui_point(START + SWEEP * r / RPM_MAX, 215, &x, &y);
    lv_obj_set_pos(knob, x - 8, y - 8);
    set_shadowed(tach_rpm, d->v[CH_RPM], "%.0f");
    set_shadowed_channel(tach_speed, d, CH_SPEED);
    ui_set_text(speed_unit, ui_us() ? "MPH" : "KM/H");
}

const face_t face_comic_tach = {BIT_OF(CH_SPEED) | BIT_OF(CH_RPM), false, tach_create, tach_update, {ART_comic}};

// Temperatures, boost, gear

static shadowed_t cells[4], gear;
static lv_obj_t *units[4];
static const channel_t cell_channels[4] = {CH_TRANS, CH_COOLANT, CH_INTAKE, CH_BOOST};

static void cell(lv_obj_t *scr, int i, lv_color_t color, const char *name)
{
    int cx = i % 2 ? 316 : 150, cy = i < 2 ? 124 : 242;
    ui_text(scr, cx, cy - 40, 130, &comic_22, color, name);
    units[i] = ui_text(scr, cx, cy + 36, 130, &inter_17, CREAM, "");
    cells[i] = shadowed(scr, cx, cy, 150, &comic_54);
}

static void grid_create(lv_obj_t *scr)
{
    frame(scr, ART_comic, 30);
    ui_box(scr, MID - 1, 66, 2, 234, 0, HEX(0x5C7078));
    ui_box(scr, 66, 182, SIZE - 132, 2, 0, HEX(0x5C7078));
    ui_box(scr, 80, 300, SIZE - 160, 2, 0, HEX(0x5C7078));
    cell(scr, 0, YELLOW, "TRANS.T");
    cell(scr, 1, VIOLET, "WATER.T");
    cell(scr, 2, VIOLET, "INTAKE.T");
    cell(scr, 3, YELLOW, "TURBO.P");
    ui_text(scr, MID, 318, 100, &comic_22, YELLOW, "GEAR");
    gear = shadowed(scr, MID, 354, 100, &comic_54);
    badge(scr, 404);
}

static void grid_update(const gauge_data_t *d)
{
    for (int i = 0; i < 4; i++) {
        set_shadowed_channel(cells[i], d, cell_channels[i]);
        ui_set_text(units[i], ui_unit(cell_channels[i]));
    }
    set_shadowed(gear, d->v[CH_GEAR] > 0 ? d->v[CH_GEAR] : NAN, "%.0f");
    ui_set_color(cells[1].face, 0, LV_STYLE_TEXT_COLOR, d->v[CH_COOLANT] >= COOLANT_HOT ? RED : CREAM);
}

const face_t face_comic_grid = {
    BIT_OF(CH_TRANS) | BIT_OF(CH_COOLANT) | BIT_OF(CH_INTAKE) | BIT_OF(CH_BOOST) | BIT_OF(CH_GEAR),
    false, grid_create, grid_update, {ART_comic}};

// Tires

static lv_obj_t *verdict, *tire_units[4];
static shadowed_t tires[4]; // in channel order: FL, FR, RL, RR

static void draw_leads(lv_layer_t *layer)
{
    for (int i = 0; i < 4; i++) {
        int side = i % 2 ? 1 : -1, y = i < 2 ? 176 : 292;
        ui_line(layer, MID + side * 56, y + 6, MID + side * 66, y - 4, 2, CREAM);
        ui_line(layer, MID + side * 66, y - 4, MID + side * 78, y - 4, 2, CREAM);
    }
}

static void tires_create(lv_obj_t *scr)
{
    static const char *const names[] = {"FL", "FR", "RL", "RR"};
    frame(scr, ART_car, 38);
    ui_text(scr, MID, 72, 100, &comic_22, CREAM, "TIRES");
    verdict = ui_text(scr, MID, 96, 140, &comic_22, TEAL, "");

    ui_canvas(scr, draw_leads);

    for (int i = 0; i < 4; i++) {
        int cx = i % 2 ? 368 : 98, cy = i < 2 ? 176 : 292;
        ui_text(scr, cx, cy - 38, 60, &comic_22, CREAM, names[i]);
        tires[i] = shadowed(scr, cx, cy, 120, &comic_54);
        tire_units[i] = ui_text(scr, cx, cy + 36, 60, &inter_17, CREAM, "");
    }
    badge(scr, 384);
}

static void tires_update(const gauge_data_t *d)
{
    bool known = true, low = false;
    for (int i = 0; i < 4; i++) {
        float p = d->v[CH_TIRE_FL + i];
        known &= !isnan(p);
        low |= p < TIRE_LOW;
        set_shadowed_channel(tires[i], d, CH_TIRE_FL + i);
        ui_set_text(tire_units[i], ui_unit(CH_TIRE_FL));
        ui_set_color(tires[i].face, 0, LV_STYLE_TEXT_COLOR, p < TIRE_LOW ? RED : CREAM);
    }
    ui_set_text(verdict, low ? "LOW" : known ? "ALL GOOD" : "NO DATA");
    ui_set_color(verdict, 0, LV_STYLE_TEXT_COLOR, low ? RED : known ? TEAL : HEX(0x8FA3AB));
}

const face_t face_comic_tires = {
    BIT_OF(CH_TIRE_FL) | BIT_OF(CH_TIRE_FR) | BIT_OF(CH_TIRE_RL) | BIT_OF(CH_TIRE_RR),
    false, tires_create, tires_update, {ART_car}};
