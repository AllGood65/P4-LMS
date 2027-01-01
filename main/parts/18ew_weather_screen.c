/*
 * P4-LMS - The Weather screensaver's screen, in four styles
 * (Settings web page: Weather screensaver style).
 *
 * Part of main.c, #included by 18e_screensavers.c where its other screens
 * are; not compiled on its own.
 *
 *   Classic       the original layout: clock on top, weather below it
 *   Big and bold  a huge temperature and icon, readings with icons, 5 days
 *   Sky scene     the temperature over a big sun/cloud in a deeper sky
 *   Clock first   a big clock, the weather as a band below, 5 days
 *
 * Everything is drawn from circles, rounded bars, arcs and lines (no
 * pictures), and only redrawn when a reading changes.  The sky is its own
 * full-screen object behind the rest, so the burn-in drift of the screen
 * never uncovers a black edge.
 */

static lv_obj_t *ss_wx_box = NULL, *ss_wx_sky = NULL;
static lv_obj_t *ss_wx_clock = NULL, *ss_wx_ampm = NULL, *ss_wx_date = NULL, *ss_wx_rule = NULL;
static lv_obj_t *ss_wx_icon = NULL, *ss_wx_temp = NULL, *ss_wx_deg = NULL;
static lv_obj_t *ss_wx_cond = NULL, *ss_wx_hilo = NULL, *ss_wx_src = NULL, *ss_wx_src2 = NULL;
static lv_obj_t *ss_wx_detail = NULL, *ss_wx_detail2 = NULL;        /* Classic's two lines   */
static lv_obj_t *ss_wx_strip = NULL;                                /* Sky scene's dark band */
#define WX_CHIPS 4                                                  /* humidity wind pressure indoors */
static lv_obj_t *ss_wx_chip_ic[WX_CHIPS], *ss_wx_chip_val[WX_CHIPS], *ss_wx_chip_cap[WX_CHIPS];
static lv_obj_t *ss_wx_card[WX_FC_DAYS], *ss_wx_fc_day[WX_FC_DAYS], *ss_wx_fc_icon[WX_FC_DAYS];
static lv_obj_t *ss_wx_fc_hi[WX_FC_DAYS], *ss_wx_fc_lo[WX_FC_DAYS];
static uint32_t ss_wx_shown_version = 0xFFFFFFFF;
static int      ss_wx_laid_style = -1;
static uint32_t ss_wx_sky_top = 0, ss_wx_sky_bottom = 0;   /* sky now (0: plain black)    */
static char     ss_wx_clock_text[24] = "";

#define WX_ICON_BOX 140      /* icons are drawn for a 140 px box and scaled */

/* ------------------------------------------------------------ colours */

/* A sky for the conditions: top and bottom of the background. */
static void ss_wx_sky_colors(int code, bool day, uint32_t *top, uint32_t *bottom)
{
    wx_icon_t icon;
    (void)weather_words_day(code, day, &icon);
    switch (icon) {
        case WX_ICON_SUN:    *top = 0x134A7C; *bottom = 0x04101E; break;
        case WX_ICON_MOON:   *top = 0x0E1838; *bottom = 0x020408; break;
        case WX_ICON_PARTLY: *top = day ? 0x1D3F63 : 0x111A30; *bottom = day ? 0x07121E : 0x030509; break;
        case WX_ICON_FOG:    *top = 0x2E3238; *bottom = 0x0E0F11; break;
        case WX_ICON_RAIN:   *top = 0x1C2A38; *bottom = 0x070B10; break;
        case WX_ICON_SNOW:   *top = 0x26323F; *bottom = 0x0A0E14; break;
        case WX_ICON_STORM:  *top = 0x2C2040; *bottom = 0x09060C; break;
        case WX_ICON_CLOUD:
        default:             *top = day ? 0x2A3039 : 0x181C23; *bottom = day ? 0x12151A : 0x07080A; break;
    }
    if (!day && icon != WX_ICON_MOON && icon != WX_ICON_PARTLY) {       /* nights are darker */
        *top = lv_color_to_u32(lv_color_mix(lv_color_hex(*top), lv_color_hex(0x000000), 160)) & 0xFFFFFF;
    }
}

/* The temperature's colour: icy blue when cold, through white, to orange when hot. */
static uint32_t ss_wx_temp_color(float t)
{
    const float c = wx_units ? (t - 32.0f) * 5.0f / 9.0f : t;
    if (c <= -10.0f) return 0x8FD0FF;
    if (c <= 0.0f)   return 0xA8DBFF;
    if (c <= 8.0f)   return 0xCFEAFF;
    if (c <= 15.0f)  return 0xF4F1EC;
    if (c <= 20.0f)  return 0xFFE3A8;
    if (c <= 26.0f)  return 0xFFC36E;
    return 0xFF9F4A;
}

/* A whole-number temperature: rounded, and never "-0". */
static int ss_wx_round(float v)
{
    const int r = (int)lroundf(v);
    return r == 0 ? 0 : r;
}

/* ------------------------------------------------------------ drawing */

static void ss_wx_circle(lv_layer_t *layer, int32_t x, int32_t y, int32_t r, uint32_t rgb, lv_opa_t opa)
{
    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    rd.bg_color = lv_color_hex(rgb);
    rd.bg_opa = opa;
    rd.radius = LV_RADIUS_CIRCLE;
    lv_area_t a = { x - r, y - r, x + r, y + r };
    lv_draw_rect(layer, &rd, &a);
}

/* Icons are designed for a 140 px box; f scales every size to the real box,
 * so a big icon is drawn sharp at its own size, never stretched. */
#define WS(v) ((int32_t)lroundf((float)(v) * f))

/* A two-tone cloud centred on x, y (about 114 x 66 at f = 1). */
static void ss_wx_cloud(lv_layer_t *layer, float f, int32_t x, int32_t y, uint32_t light, uint32_t shade)
{
    ss_wx_circle(layer, x - WS(28), y + WS(6), WS(24), shade, LV_OPA_COVER);
    ss_wx_circle(layer, x + WS(36), y + WS(8), WS(22), shade, LV_OPA_COVER);
    ss_wx_circle(layer, x + WS(2), y - WS(12), WS(32), light, LV_OPA_COVER);
    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    rd.bg_color = lv_color_hex(light);
    rd.bg_opa = LV_OPA_COVER;
    rd.radius = WS(14);
    lv_area_t a = { x - WS(54), y + WS(4), x + WS(58), y + WS(32) };
    lv_draw_rect(layer, &rd, &a);
}

static void ss_wx_sun(lv_layer_t *layer, float f, int32_t x, int32_t y, bool glow)
{
    lv_draw_line_dsc_t ld;
    lv_draw_line_dsc_init(&ld);
    ld.round_start = ld.round_end = 1;
    ld.width = LV_MAX(2, WS(5));
    ld.color = lv_color_hex(0xFFC857);
    if (glow) ss_wx_circle(layer, x, y, WS(44), 0xFFC857, 40);
    for (int k = 0; k < 8; k++) {
        ld.p1 = ss_an_point(x, y, (float)k * 45.0f, 36.0f * f);
        ld.p2 = ss_an_point(x, y, (float)k * 45.0f, 50.0f * f);
        lv_draw_line(layer, &ld);
    }
    ss_wx_circle(layer, x, y, WS(27), 0xFFC857, LV_OPA_COVER);
    ss_wx_circle(layer, x, y, WS(20), 0xFFD77E, LV_OPA_COVER);
}

/* user data: -1 = now, 0..4 = forecast day. */
static void ss_wx_icon_draw_cb(lv_event_t *e)
{
    const int which = (int)(intptr_t)lv_event_get_user_data(e);
    wx_now_t now;
    weather_now(&now);
    if (which < 0 && now.code < 0) return;
    if (which >= 0 && (!wx_have || which >= wx_fc_n)) return;
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_obj_t *obj = (lv_obj_t *)lv_event_get_target(e);
    lv_area_t c;
    lv_obj_get_coords(obj, &c);
    const int32_t x = (c.x1 + c.x2) / 2, y = (c.y1 + c.y2) / 2;
    const float f = (float)lv_area_get_width(&c) / (float)WX_ICON_BOX;
    wx_icon_t icon;
    (void)weather_words_day(which < 0 ? now.code : wx_fc_code[which], which < 0 ? now.day : true, &icon);
    const bool big = (which < 0) && wx_style != WX_STYLE_CLASSIC;
    lv_draw_line_dsc_t ld;
    lv_draw_line_dsc_init(&ld);
    ld.round_start = ld.round_end = 1;
    switch (icon) {
        case WX_ICON_SUN:
            ss_wx_sun(layer, f, x, y, big);
            break;
        case WX_ICON_MOON: {
            ss_wx_circle(layer, x, y, WS(32), 0xF3E6C4, LV_OPA_COVER);
            /* the bite out of the moon is the sky colour behind it */
            uint32_t bite = 0x000000;
            if (ss_wx_sky_top != 0) {
                const int32_t yy = LV_CLAMP(0, y - WS(10), 599);
                bite = lv_color_to_u32(lv_color_mix(lv_color_hex(ss_wx_sky_bottom), lv_color_hex(ss_wx_sky_top),
                                                     (uint8_t)(yy * 255 / 600))) & 0xFFFFFF;
            }
            ss_wx_circle(layer, x + WS(16), y - WS(10), WS(28), bite, LV_OPA_COVER);
            break;
        }
        case WX_ICON_PARTLY:
            ss_wx_circle(layer, x + WS(22), y - WS(18), WS(24), 0xFFC857, LV_OPA_COVER);
            ss_wx_circle(layer, x + WS(22), y - WS(18), WS(17), 0xFFD77E, LV_OPA_COVER);
            ss_wx_cloud(layer, f, x - WS(8), y + WS(10), 0xE4E9EF, 0xB7C2CF);
            break;
        case WX_ICON_FOG:
            ld.width = LV_MAX(2, WS(7));
            for (int k = 0; k < 4; k++) {
                ld.color = lv_color_hex(k % 2 ? 0xB7C2CF : 0xE4E9EF);
                ld.p1.x = x - WS(54) + (k % 2) * WS(12); ld.p1.y = y - WS(24) + k * WS(16);
                ld.p2.x = x + WS(54) - (k % 2) * WS(12); ld.p2.y = ld.p1.y;
                lv_draw_line(layer, &ld);
            }
            break;
        case WX_ICON_RAIN:
            ss_wx_cloud(layer, f, x, y - WS(14), 0xC9D2DC, 0x8E9AA8);
            ld.width = LV_MAX(2, WS(6));
            ld.color = lv_color_hex(0x6FB6FF);
            for (int k = 0; k < 3; k++) {
                ld.p1.x = x - WS(26) + k * WS(26); ld.p1.y = y + WS(30);
                ld.p2.x = ld.p1.x - WS(8);         ld.p2.y = y + WS(50);
                lv_draw_line(layer, &ld);
            }
            break;
        case WX_ICON_SNOW:
            ss_wx_cloud(layer, f, x, y - WS(14), 0xD6E3EF, 0x9FB4C9);
            for (int k = 0; k < 3; k++)
                ss_wx_circle(layer, x - WS(26) + k * WS(26), y + WS(38) + (k % 2) * WS(8), LV_MAX(2, WS(6)), 0xEAF6FF, LV_OPA_COVER);
            break;
        case WX_ICON_STORM:
            ss_wx_cloud(layer, f, x, y - WS(14), 0x9A8FA8, 0x6E6380);
            ld.width = LV_MAX(2, WS(6));
            ld.color = lv_color_hex(0xFFD24A);
            ld.p1.x = x + WS(6);  ld.p1.y = y + WS(18); ld.p2.x = x - WS(8); ld.p2.y = y + WS(40); lv_draw_line(layer, &ld);
            ld.p1 = ld.p2;        ld.p2.x = x + WS(8); ld.p2.y = y + WS(40); lv_draw_line(layer, &ld);
            ld.p1 = ld.p2;        ld.p2.x = x - WS(6); ld.p2.y = y + WS(62); lv_draw_line(layer, &ld);
            break;
        case WX_ICON_CLOUD:
        default:
            ss_wx_cloud(layer, f, x, y, 0xE4E9EF, 0xB7C2CF);
            break;
    }
}

/* The small icons by the readings (28 px): 0 drop, 1 wind, 2 gauge, 3 house. */
static void ss_wx_chip_draw_cb(lv_event_t *e)
{
    const int kind = (int)(intptr_t)lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_obj_t *obj = (lv_obj_t *)lv_event_get_target(e);
    lv_area_t c;
    lv_obj_get_coords(obj, &c);
    const int32_t x = (c.x1 + c.x2) / 2, y = (c.y1 + c.y2) / 2;
    lv_draw_line_dsc_t ld;
    lv_draw_line_dsc_init(&ld);
    ld.round_start = ld.round_end = 1;
    ld.width = 3;
    switch (kind) {
        case 0: {                                           /* a blue drop */
            ss_wx_circle(layer, x, y + 4, 8, 0x6FB6FF, LV_OPA_COVER);
            lv_draw_triangle_dsc_t td;
            lv_draw_triangle_dsc_init(&td);
            td.color = lv_color_hex(0x6FB6FF);
            td.opa = LV_OPA_COVER;
            td.p[0].x = x;     td.p[0].y = y - 11;
            td.p[1].x = x - 8; td.p[1].y = y + 3;
            td.p[2].x = x + 8; td.p[2].y = y + 3;
            lv_draw_triangle(layer, &td);
            break;
        }
        case 1:                                             /* green wind lines */
            ld.color = lv_color_hex(0x9EE6D0);
            ld.p1.x = x - 11; ld.p1.y = y - 4; ld.p2.x = x + 6;  ld.p2.y = y - 4; lv_draw_line(layer, &ld);
            ld.p1.x = x - 11; ld.p1.y = y + 3; ld.p2.x = x + 10; ld.p2.y = y + 3; lv_draw_line(layer, &ld);
            ld.p1.x = x - 7;  ld.p1.y = y + 10; ld.p2.x = x + 3; ld.p2.y = y + 10; lv_draw_line(layer, &ld);
            break;
        case 2: {                                           /* a violet dial */
            lv_draw_arc_dsc_t ad;
            lv_draw_arc_dsc_init(&ad);
            ad.color = lv_color_hex(0xC9A7FF);
            ad.width = 3;
            ad.center.x = x; ad.center.y = y;
            ad.radius = 11;
            ad.start_angle = 0; ad.end_angle = 360;
            lv_draw_arc(layer, &ad);
            ld.color = lv_color_hex(0xC9A7FF);
            ld.p1.x = x; ld.p1.y = y; ld.p2.x = x + 5; ld.p2.y = y - 6;
            lv_draw_line(layer, &ld);
            ss_wx_circle(layer, x, y, 2, 0xC9A7FF, LV_OPA_COVER);
            break;
        }
        default:                                            /* a peach house */
            ld.color = lv_color_hex(0xFFB38A);
            ld.p1.x = x - 10; ld.p1.y = y - 1;  ld.p2.x = x;      ld.p2.y = y - 10; lv_draw_line(layer, &ld);
            ld.p1 = ld.p2;    ld.p2.x = x + 10; ld.p2.y = y - 1;                     lv_draw_line(layer, &ld);
            ld.p1.x = x - 8;  ld.p1.y = y;      ld.p2.x = x - 8;  ld.p2.y = y + 10; lv_draw_line(layer, &ld);
            ld.p1 = ld.p2;    ld.p2.x = x + 8;  ld.p2.y = y + 10;                    lv_draw_line(layer, &ld);
            ld.p1 = ld.p2;    ld.p2.x = x + 8;  ld.p2.y = y;                         lv_draw_line(layer, &ld);
            break;
    }
}

/* ------------------------------------------------------------ building */

static lv_obj_t *ss_wx_drawn(lv_obj_t *parent, int32_t size, lv_event_cb_t cb, int which)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, size, size);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o, cb, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)which);
    return o;
}

static void ss_wx_create(lv_obj_t *overlay)
{
    /* the sky: behind everything in the screensaver, never drifting */
    ss_wx_sky = lv_obj_create(overlay);
    lv_obj_remove_style_all(ss_wx_sky);
    lv_obj_set_size(ss_wx_sky, 1024, 600);
    lv_obj_clear_flag(ss_wx_sky, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(ss_wx_sky, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_grad_dir(ss_wx_sky, LV_GRAD_DIR_VER, 0);
    lv_obj_add_flag(ss_wx_sky, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_background(ss_wx_sky);

    ss_wx_box = ss_new_box(overlay);

    ss_wx_strip = lv_obj_create(ss_wx_box);
    lv_obj_remove_style_all(ss_wx_strip);
    lv_obj_set_style_bg_color(ss_wx_strip, lv_color_hex(0x000A19), 0);
    lv_obj_set_style_bg_opa(ss_wx_strip, 90, 0);
    lv_obj_clear_flag(ss_wx_strip, LV_OBJ_FLAG_CLICKABLE);

    ss_wx_clock = ui_text(ss_wx_box, "", &p4_font_48, UI_ACCENT_GLOW, 0, 0, 0);
    ss_wx_ampm = ui_text(ss_wx_box, "", &p4_font_28, UI_ACCENT_GLOW, 0, 0, 0);
    ss_wx_date = ui_text(ss_wx_box, "", &p4_font_28, UI_DATE, 0, 0, 0);
    ss_wx_rule = lv_obj_create(ss_wx_box);
    lv_obj_remove_style_all(ss_wx_rule);
    lv_obj_set_style_bg_color(ss_wx_rule, lv_color_hex(0x3A4656), 0);
    lv_obj_set_style_bg_opa(ss_wx_rule, LV_OPA_COVER, 0);

    ss_wx_icon = ss_wx_drawn(ss_wx_box, WX_ICON_BOX, ss_wx_icon_draw_cb, -1);
    ss_wx_temp = ui_text(ss_wx_box, "", &p4_clock_oswald, UI_TEXT, 0, 0, 0);
    lv_obj_set_style_transform_pivot_x(ss_wx_temp, 0, 0);
    lv_obj_set_style_transform_pivot_y(ss_wx_temp, 0, 0);
    ss_wx_deg = lv_obj_create(ss_wx_box);             /* the degree sign: a ring */
    lv_obj_remove_style_all(ss_wx_deg);
    lv_obj_set_style_radius(ss_wx_deg, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_opa(ss_wx_deg, LV_OPA_COVER, 0);

    ss_wx_cond = ui_text(ss_wx_box, "", &p4_font_40, UI_TEXT, 0, 0, 0);
    ss_wx_hilo = ui_text(ss_wx_box, "", &p4_font_16, UI_TEXT_SOFT, 0, 0, 0);
    ss_wx_detail = ui_text(ss_wx_box, "", &p4_font_16, UI_TEXT_DIM, 0, 0, 0);
    ss_wx_detail2 = ui_text(ss_wx_box, "", &p4_font_16, UI_TEXT_DIM, 0, 0, 0);
    ss_wx_src = ui_text(ss_wx_box, "", &p4_font_14, UI_TEXT_DIM, 0, 0, 0);
    ss_wx_src2 = ui_text(ss_wx_box, "", &p4_font_14, 0x7FD1B9, 0, 0, 0);

    for (int k = 0; k < WX_CHIPS; k++) {
        ss_wx_chip_ic[k] = ss_wx_drawn(ss_wx_box, 28, ss_wx_chip_draw_cb, k);
        ss_wx_chip_val[k] = ui_text(ss_wx_box, "", &p4_font_28, UI_TEXT, 0, 0, 0);
        ss_wx_chip_cap[k] = ui_text(ss_wx_box, "", &p4_font_14, 0xA9B3BE, 0, 0, 0);
        lv_obj_set_style_text_letter_space(ss_wx_chip_cap[k], 1, 0);
    }
    static const char *const caps[WX_CHIPS] = { "HUMIDITY", "WIND", "PRESSURE", "INDOORS" };
    for (int k = 0; k < WX_CHIPS; k++) lv_label_set_text_static(ss_wx_chip_cap[k], caps[k]);

    for (int k = 0; k < WX_FC_DAYS; k++) {
        ss_wx_card[k] = lv_obj_create(ss_wx_box);
        lv_obj_remove_style_all(ss_wx_card[k]);
        lv_obj_set_style_radius(ss_wx_card[k], 14, 0);
        lv_obj_set_style_bg_color(ss_wx_card[k], lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_bg_opa(ss_wx_card[k], 15, 0);
        lv_obj_clear_flag(ss_wx_card[k], LV_OBJ_FLAG_CLICKABLE);
        ss_wx_fc_day[k] = ui_text(ss_wx_box, "", &p4_font_16, UI_TEXT_SOFT, 0, 0, 0);
        lv_obj_set_style_text_letter_space(ss_wx_fc_day[k], 2, 0);
        ss_wx_fc_icon[k] = ss_wx_drawn(ss_wx_box, WX_ICON_BOX, ss_wx_icon_draw_cb, k);
        ss_wx_fc_hi[k] = ui_text(ss_wx_box, "", &p4_font_18, UI_TEXT, 0, 0, 0);
        ss_wx_fc_lo[k] = ui_text(ss_wx_box, "", &p4_font_16, 0x8FA3B8, 0, 0, 0);
    }
}

/* ------------------------------------------------------------ layout */

static void ss_wx_show(lv_obj_t *o, bool on)
{
    if (on) lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
    else    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

/* Put an icon's centre at (cx, cy), drawn at `px` across (about). */
static void ss_wx_place_icon(lv_obj_t *o, int32_t cx, int32_t cy, int32_t px)
{
    const int32_t box = px * WX_ICON_BOX / 118;                  /* a cloud is ~118 px in a 140 box */
    lv_obj_set_size(o, box, box);
    lv_obj_set_pos(o, cx - box / 2, cy - box / 2);
}

static void ss_wx_text(lv_obj_t *l, const lv_font_t *font, uint32_t color, int32_t x, int32_t y, int32_t w,
                       lv_text_align_t align)
{
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, align, 0);
    if (w > 0) lv_obj_set_width(l, w); else lv_obj_set_width(l, LV_SIZE_CONTENT);
    lv_obj_set_pos(l, x, y);
    lv_obj_clear_flag(l, LV_OBJ_FLAG_HIDDEN);
}

/* The forecast: n cards (or Classic's plain columns) across the bottom. */
static void ss_wx_layout_forecast(int n, int32_t y, int32_t h, bool cards, int32_t icon_px)
{
    const int32_t gap = 11, w = (1024 - 80 - gap * (n - 1)) / n;
    for (int k = 0; k < WX_FC_DAYS; k++) {
        const bool on = k < n;
        ss_wx_show(ss_wx_card[k], on && cards);
        ss_wx_show(ss_wx_fc_day[k], on);
        ss_wx_show(ss_wx_fc_icon[k], on);
        ss_wx_show(ss_wx_fc_hi[k], on);
        ss_wx_show(ss_wx_fc_lo[k], on && cards);
        if (!on) continue;
        int32_t x, cx;
        if (cards) {
            x = 40 + k * (w + gap);
            cx = x + w / 2;
            lv_obj_set_pos(ss_wx_card[k], x, y);
            lv_obj_set_size(ss_wx_card[k], w, h);
            ss_wx_text(ss_wx_fc_day[k], &p4_font_16, UI_TEXT_SOFT, x, y + 14, w, LV_TEXT_ALIGN_CENTER);
            ss_wx_place_icon(ss_wx_fc_icon[k], cx, y + h / 2 - 2, icon_px);
            ss_wx_text(ss_wx_fc_hi[k], &p4_font_18, UI_TEXT, x, y + h - 38, w / 2 - 4, LV_TEXT_ALIGN_RIGHT);
            ss_wx_text(ss_wx_fc_lo[k], &p4_font_16, 0x8FA3B8, x + w / 2 + 4, y + h - 36, w / 2 - 4, LV_TEXT_ALIGN_LEFT);
        } else {                                      /* Classic: three columns, no cards */
            cx = 512 + (k - 1) * 150;
            ss_wx_text(ss_wx_fc_day[k], &p4_font_16, UI_TEXT_SOFT, cx - 60, y, 120, LV_TEXT_ALIGN_CENTER);
            ss_wx_place_icon(ss_wx_fc_icon[k], cx, y + 52, icon_px);
            ss_wx_text(ss_wx_fc_hi[k], &p4_font_16, UI_TEXT_DIM, cx - 60, y + 90, 120, LV_TEXT_ALIGN_CENTER);
        }
    }
}

/* Lay out everything for the chosen style (positions only; the words come in tick). */
static void ss_wx_layout(int style)
{
    ss_wx_laid_style = style;
    const bool classic = style == WX_STYLE_CLASSIC;
    ss_wx_show(ss_wx_strip, style == WX_STYLE_SKY);
    ss_wx_show(ss_wx_rule, classic || style == WX_STYLE_CLOCK);
    ss_wx_show(ss_wx_detail, classic);
    ss_wx_show(ss_wx_detail2, classic);
    ss_wx_show(ss_wx_hilo, style == WX_STYLE_BIG);
    ss_wx_show(ss_wx_ampm, style == WX_STYLE_CLOCK);
    ss_wx_show(ss_wx_src2, style == WX_STYLE_BIG);
    for (int k = 0; k < WX_CHIPS; k++) {
        ss_wx_show(ss_wx_chip_ic[k], !classic);
        ss_wx_show(ss_wx_chip_val[k], !classic);
        ss_wx_show(ss_wx_chip_cap[k], style == WX_STYLE_BIG);
    }

    switch (style) {
        case WX_STYLE_CLASSIC:
            ss_wx_text(ss_wx_clock, &p4_font_48, UI_ACCENT_GLOW, 0, 110, 1024, LV_TEXT_ALIGN_CENTER);
            ss_wx_text(ss_wx_date, &p4_font_28, UI_DATE, 0, 186, 1024, LV_TEXT_ALIGN_CENTER);
            lv_obj_set_pos(ss_wx_rule, 312, 250);
            lv_obj_set_size(ss_wx_rule, 400, 1);
            ss_wx_place_icon(ss_wx_icon, 360, 350, 118);
            lv_obj_set_style_text_font(ss_wx_temp, &p4_font_48, 0);
            lv_obj_set_style_transform_scale(ss_wx_temp, 256, 0);
            lv_obj_set_pos(ss_wx_temp, 440, 318);
            ss_wx_text(ss_wx_cond, &p4_font_28, UI_TEXT_SOFT, 580, 300, 420, LV_TEXT_ALIGN_LEFT);
            ss_wx_text(ss_wx_detail, &p4_font_16, UI_TEXT_DIM, 580, 342, 420, LV_TEXT_ALIGN_LEFT);
            ss_wx_text(ss_wx_detail2, &p4_font_16, UI_TEXT_DIM, 580, 366, 420, LV_TEXT_ALIGN_LEFT);
            ss_wx_text(ss_wx_src, &p4_font_14, UI_TEXT_DIM, 580, 394, 420, LV_TEXT_ALIGN_LEFT);
            ss_wx_layout_forecast(3, 438, 0, false, 50);
            break;

        case WX_STYLE_BIG:
            ss_wx_text(ss_wx_clock, &p4_font_40, UI_ACCENT_GLOW, 40, 26, 0, LV_TEXT_ALIGN_LEFT);
            ss_wx_text(ss_wx_date, &p4_font_16, UI_DATE, 42, 80, 0, LV_TEXT_ALIGN_LEFT);
            lv_obj_set_style_text_letter_space(ss_wx_date, 3, 0);
            ss_wx_text(ss_wx_src, &p4_font_14, 0xA9B3BE, 584, 30, 400, LV_TEXT_ALIGN_RIGHT);
            ss_wx_text(ss_wx_src2, &p4_font_14, 0x7FD1B9, 584, 50, 400, LV_TEXT_ALIGN_RIGHT);
            ss_wx_place_icon(ss_wx_icon, 162, 214, 228);
            lv_obj_set_style_text_font(ss_wx_temp, &p4_clock_oswald, 0);
            lv_obj_set_style_transform_scale(ss_wx_temp, 240, 0);
            lv_obj_set_pos(ss_wx_temp, 300, 108);
            ss_wx_text(ss_wx_cond, &p4_font_40, UI_TEXT, 560, 146, 440, LV_TEXT_ALIGN_LEFT);
            ss_wx_text(ss_wx_hilo, &p4_font_16, 0xA9B3BE, 562, 198, 440, LV_TEXT_ALIGN_LEFT);
            for (int k = 0; k < WX_CHIPS; k++) {              /* 2 x 2 from (562, 236) */
                const int32_t x = 562 + (k % 2) * 200, y = 236 + (k / 2) * 74;
                lv_obj_set_pos(ss_wx_chip_ic[k], x, y + 8);
                ss_wx_text(ss_wx_chip_val[k], &p4_font_28, UI_TEXT, x + 40, y, 0, LV_TEXT_ALIGN_LEFT);
                ss_wx_text(ss_wx_chip_cap[k], &p4_font_14, 0xA9B3BE, x + 41, y + 34, 0, LV_TEXT_ALIGN_LEFT);
            }
            ss_wx_layout_forecast(5, 410, 160, true, 66);
            break;

        case WX_STYLE_SKY:
            ss_wx_text(ss_wx_clock, &p4_font_28, 0xFFE2B8, 44, 28, 0, LV_TEXT_ALIGN_LEFT);
            ss_wx_text(ss_wx_date, &p4_font_28, 0xFFE2B8, 44, 28, 0, LV_TEXT_ALIGN_LEFT);   /* placed after the clock in tick */
            lv_obj_set_style_text_letter_space(ss_wx_date, 2, 0);
            ss_wx_text(ss_wx_src, &p4_font_14, 0x9FB8D0, 584, 384, 400, LV_TEXT_ALIGN_RIGHT);
            ss_wx_place_icon(ss_wx_icon, 850, 140, 250);
            lv_obj_set_style_text_font(ss_wx_temp, &p4_clock_oswald, 0);
            lv_obj_set_style_transform_scale(ss_wx_temp, 256, 0);
            lv_obj_set_pos(ss_wx_temp, 36, 78);
            ss_wx_text(ss_wx_cond, &p4_font_40, UI_TEXT, 46, 290, 560, LV_TEXT_ALIGN_LEFT);
            for (int k = 0; k < WX_CHIPS; k++) {              /* one row, no captions */
                const int32_t x = 48 + k * 186;
                lv_obj_set_pos(ss_wx_chip_ic[k], x, 350);
                ss_wx_text(ss_wx_chip_val[k], &p4_font_18, 0xD7E6F5, x + 36, 352, 0, LV_TEXT_ALIGN_LEFT);
            }
            lv_obj_set_pos(ss_wx_strip, -40, 416);
            lv_obj_set_size(ss_wx_strip, 1104, 220);
            ss_wx_layout_forecast(5, 430, 150, true, 60);
            break;

        case WX_STYLE_CLOCK:
        default:
            lv_obj_set_style_text_font(ss_wx_clock, &p4_clock_montserrat, 0);
            lv_obj_set_style_text_color(ss_wx_clock, lv_color_hex(UI_ACCENT_GLOW), 0);
            lv_obj_set_width(ss_wx_clock, LV_SIZE_CONTENT);
            lv_obj_set_style_transform_pivot_x(ss_wx_clock, 0, 0);
            lv_obj_set_style_transform_pivot_y(ss_wx_clock, 0, 0);
            lv_obj_set_style_transform_scale(ss_wx_clock, 160, 0);     /* ~112 px digits */
            lv_obj_clear_flag(ss_wx_clock, LV_OBJ_FLAG_HIDDEN);
            ss_wx_text(ss_wx_ampm, &p4_font_28, UI_ACCENT_GLOW, 0, 110, 0, LV_TEXT_ALIGN_LEFT);
            ss_wx_text(ss_wx_date, &p4_font_18, UI_DATE, 0, 160, 1024, LV_TEXT_ALIGN_CENTER);
            lv_obj_set_style_text_letter_space(ss_wx_date, 4, 0);
            lv_obj_set_pos(ss_wx_rule, 112, 214);
            lv_obj_set_size(ss_wx_rule, 800, 1);
            ss_wx_place_icon(ss_wx_icon, 190, 300, 140);
            lv_obj_set_style_text_font(ss_wx_temp, &p4_clock_oswald, 0);
            lv_obj_set_style_transform_scale(ss_wx_temp, 150, 0);
            lv_obj_set_pos(ss_wx_temp, 284, 224);
            ss_wx_text(ss_wx_cond, &p4_font_28, UI_TEXT, 486, 240, 520, LV_TEXT_ALIGN_LEFT);
            for (int k = 0; k < WX_CHIPS; k++) {
                const int32_t x = 488 + k * 128;
                lv_obj_set_pos(ss_wx_chip_ic[k], x, 284);
                ss_wx_text(ss_wx_chip_val[k], &p4_font_16, 0xD7E6F5, x + 32, 289, 0, LV_TEXT_ALIGN_LEFT);
            }
            ss_wx_text(ss_wx_src, &p4_font_14, 0x8D99A8, 488, 330, 520, LV_TEXT_ALIGN_LEFT);
            ss_wx_layout_forecast(5, 404, 166, true, 62);
            break;
    }
    if (style != WX_STYLE_CLOCK) {
        lv_obj_set_style_transform_scale(ss_wx_clock, 256, 0);
    }
    if (style != WX_STYLE_BIG && style != WX_STYLE_SKY) lv_obj_set_style_text_letter_space(ss_wx_date, 2, 0);
}

/* ------------------------------------------------------------ updating */

/* The sky is a dithered picture, not an LVGL gradient: this screen has only
 * 32 levels of red and blue (64 of green), so a dark fade drawn plainly
 * shows as 3 or 4 wide bands with a green tinge.  Mixing the two nearest
 * levels in a fine 8 x 8 pattern gives a smooth fade.  It is drawn once per
 * change of weather into a 32 px wide strip (38 KB of PSRAM) that the sky
 * object repeats across the screen. */
#include "src/misc/cache/instance/lv_image_cache.h"   /* lv_image_cache_drop() */
#define WX_SKY_TILE_W 32
#define WX_SKY_H      600
static uint16_t      *ss_wx_sky_px = NULL;
static lv_image_dsc_t ss_wx_sky_img;

static bool ss_wx_sky_render(uint32_t top, uint32_t bottom)
{
    static const uint8_t bayer[8][8] = {
        {  0, 32,  8, 40,  2, 34, 10, 42 }, { 48, 16, 56, 24, 50, 18, 58, 26 },
        { 12, 44,  4, 36, 14, 46,  6, 38 }, { 60, 28, 52, 20, 62, 30, 54, 22 },
        {  3, 35, 11, 43,  1, 33,  9, 41 }, { 51, 19, 59, 27, 49, 17, 57, 25 },
        { 15, 47,  7, 39, 13, 45,  5, 37 }, { 63, 31, 55, 23, 61, 29, 53, 21 },
    };
    if (ss_wx_sky_px == NULL) {
        ss_wx_sky_px = heap_caps_malloc(WX_SKY_TILE_W * WX_SKY_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (ss_wx_sky_px == NULL) return false;
    }
    const float r0 = (float)((top >> 16) & 255), g0 = (float)((top >> 8) & 255), b0 = (float)(top & 255);
    const float r1 = (float)((bottom >> 16) & 255), g1 = (float)((bottom >> 8) & 255), b1 = (float)(bottom & 255);
    for (int y = 0; y < WX_SKY_H; y++) {
        const float t = (float)y / (float)(WX_SKY_H - 1);
        const float r = (r0 + (r1 - r0) * t) * 31.0f / 255.0f;
        const float g = (g0 + (g1 - g0) * t) * 63.0f / 255.0f;
        const float b = (b0 + (b1 - b0) * t) * 31.0f / 255.0f;
        uint16_t *row = &ss_wx_sky_px[y * WX_SKY_TILE_W];
        for (int x = 0; x < WX_SKY_TILE_W; x++) {
            const float th = ((float)bayer[y & 7][x & 7] + 0.5f) / 64.0f;
            int rr = (int)(r + th), gg = (int)(g + th), bb = (int)(b + th);
            if (rr > 31) rr = 31;
            if (gg > 63) gg = 63;
            if (bb > 31) bb = 31;
            row[x] = (uint16_t)((rr << 11) | (gg << 5) | bb);
        }
    }
    memset(&ss_wx_sky_img, 0, sizeof(ss_wx_sky_img));
    ss_wx_sky_img.header.magic = LV_IMAGE_HEADER_MAGIC;
    ss_wx_sky_img.header.cf = LV_COLOR_FORMAT_RGB565;
    ss_wx_sky_img.header.w = WX_SKY_TILE_W;
    ss_wx_sky_img.header.h = WX_SKY_H;
    ss_wx_sky_img.header.stride = WX_SKY_TILE_W * 2;
    ss_wx_sky_img.data_size = WX_SKY_TILE_W * WX_SKY_H * 2;
    ss_wx_sky_img.data = (const uint8_t *)ss_wx_sky_px;
    lv_image_cache_drop(&ss_wx_sky_img);             /* same address, new picture */
    return true;
}

static void ss_wx_set_sky(const wx_now_t *wn)
{
    uint32_t top = 0, bottom = 0;
    if (wx_sky && wn->code >= 0) ss_wx_sky_colors(wn->code, wn->day, &top, &bottom);
    if (top == ss_wx_sky_top && bottom == ss_wx_sky_bottom) return;
    ss_wx_sky_top = top;
    ss_wx_sky_bottom = bottom;
    if (top == 0) {
        lv_obj_set_style_bg_opa(ss_wx_sky, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_image_src(ss_wx_sky, NULL, 0);
    } else if (ss_wx_sky_render(top, bottom)) {
        lv_obj_set_style_bg_opa(ss_wx_sky, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_image_src(ss_wx_sky, NULL, 0);     /* let go, so the new picture is read */
        lv_obj_set_style_bg_image_src(ss_wx_sky, &ss_wx_sky_img, 0);
        lv_obj_set_style_bg_image_tiled(ss_wx_sky, true, 0);
        lv_obj_invalidate(ss_wx_sky);
    } else {                                          /* no memory: the plain fade */
        lv_obj_set_style_bg_opa(ss_wx_sky, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(ss_wx_sky, lv_color_hex(top), 0);
        lv_obj_set_style_bg_grad_color(ss_wx_sky, lv_color_hex(bottom), 0);
    }
}

/* The big temperature and its degree ring, right after the digits. */
static int32_t ss_wx_set_temp(float t, uint32_t color)
{
    char tmp[16];
    const bool classic = ss_wx_laid_style == WX_STYLE_CLASSIC;
    if (isnan(t)) tmp[0] = '\0';
    else if (classic) snprintf(tmp, sizeof(tmp), "%d\xC2\xB0", ss_wx_round(t));
    else snprintf(tmp, sizeof(tmp), "%d", ss_wx_round(t));
    ui_set_label(ss_wx_temp, tmp);
    lv_obj_set_style_text_color(ss_wx_temp, lv_color_hex(classic ? UI_TEXT : color), 0);
    lv_obj_update_layout(ss_wx_temp);
    const int32_t scale = lv_obj_get_style_transform_scale_x(ss_wx_temp, 0);
    const int32_t x = lv_obj_get_x(ss_wx_temp), y = lv_obj_get_y(ss_wx_temp);
    const int32_t right = x + lv_obj_get_width(ss_wx_temp) * scale / 256;
    if (classic || tmp[0] == '\0') {
        lv_obj_add_flag(ss_wx_deg, LV_OBJ_FLAG_HIDDEN);
        return right;
    }
    const int32_t d = 34 * scale / 256, bw = LV_MAX(4, 9 * scale / 256);
    lv_obj_set_size(ss_wx_deg, d, d);
    lv_obj_set_style_border_width(ss_wx_deg, bw, 0);
    lv_obj_set_style_border_color(ss_wx_deg, lv_color_hex(color), 0);
    lv_obj_set_pos(ss_wx_deg, right + 4 * scale / 256, y + 34 * scale / 256);
    lv_obj_clear_flag(ss_wx_deg, LV_OBJ_FLAG_HIDDEN);
    return right + d + 8 * scale / 256;
}

static void ss_wx_set_clock(void)
{
    const char *full = (ss_art_clock != NULL) ? lv_label_get_text(ss_art_clock) : "";
    if (full == NULL) full = "";
    if (strcmp(full, ss_wx_clock_text) == 0) return;
    snprintf(ss_wx_clock_text, sizeof(ss_wx_clock_text), "%s", full);
    if (ss_wx_laid_style != WX_STYLE_CLOCK) {
        ui_set_label(ss_wx_clock, full);
        if (ss_wx_laid_style == WX_STYLE_SKY) {                      /* the date follows the clock */
            lv_obj_update_layout(ss_wx_clock);
            lv_obj_set_x(ss_wx_date, lv_obj_get_x(ss_wx_clock) + lv_obj_get_width(ss_wx_clock) + 18);
        }
        return;
    }
    /* Clock first: the digits in the big clock font (it has no letters), the
     * AM / PM after them in ordinary type, the whole centred. */
    char digits[16], ampm[8] = "";
    snprintf(digits, sizeof(digits), "%s", full);
    char *sp = strchr(digits, ' ');
    if (sp != NULL) { snprintf(ampm, sizeof(ampm), "%s", sp + 1); *sp = '\0'; }
    ui_set_label(ss_wx_clock, digits);
    ui_set_label(ss_wx_ampm, ampm);
    lv_obj_update_layout(ss_wx_clock);
    lv_obj_update_layout(ss_wx_ampm);
    const int32_t dw = lv_obj_get_width(ss_wx_clock) * 160 / 256;
    const int32_t aw = ampm[0] ? lv_obj_get_width(ss_wx_ampm) + 14 : 0;
    const int32_t x = (1024 - dw - aw) / 2;
    lv_obj_set_pos(ss_wx_clock, x, 22);
    lv_obj_set_pos(ss_wx_ampm, x + dw + 14, 100);
}

static void ss_wx_tick(void)
{
    const int style = wx_style;
    if (style != ss_wx_laid_style) {
        ss_wx_layout(style);
        ss_wx_shown_version = 0xFFFFFFFF;
        ss_wx_clock_text[0] = '\0';
    }
    ss_wx_set_clock();
    time_t now = time(NULL);
    struct tm t;
    if (localtime_r(&now, &t) != NULL && time_is_valid(&t)) {
        char d[48];
        ss_clk_date_text(&t, d, sizeof(d));      /* Settings > Clock style date */
        for (char *p = d; *p; p++) *p = (char)toupper((unsigned char)*p);
        ui_set_label(ss_wx_date, d);
    }

    wx_now_t wn;
    weather_now(&wn);
    /* redraw when there is a new reading, or the station's reading just went stale */
    const uint32_t sig = wx_version * 4u + (wn.from_station ? 2u : 0u) + (wn.day ? 1u : 0u);
    if (sig == ss_wx_shown_version) return;
    ss_wx_shown_version = sig;
    ss_wx_set_sky(&wn);

    const bool classic = style == WX_STYLE_CLASSIC;
    const uint32_t tcol = isnan(wn.temp) ? UI_TEXT : ss_wx_temp_color(wn.temp);
    int32_t after_temp = ss_wx_set_temp(wn.have ? wn.temp : NAN, tcol);

    /* Big and bold: the words and readings sit right of the temperature,
     * pushed along if a long one ("-12") needs the room. */
    if (style == WX_STYLE_BIG) {
        const int32_t x = LV_CLAMP(560, after_temp + 24, 620);
        lv_obj_set_x(ss_wx_cond, x);
        lv_obj_set_x(ss_wx_hilo, x + 2);
        for (int k = 0; k < WX_CHIPS; k++) {
            const int32_t cx = x + 2 + (k % 2) * 200;
            lv_obj_set_x(ss_wx_chip_ic[k], cx);
            lv_obj_set_x(ss_wx_chip_val[k], cx + 40);
            lv_obj_set_x(ss_wx_chip_cap[k], cx + 41);
        }
    } else if (style == WX_STYLE_CLOCK) {
        const int32_t x = LV_MAX(486, after_temp + 20);
        lv_obj_set_x(ss_wx_cond, x);
        lv_obj_set_x(ss_wx_src, x + 2);
    }

    if (!wn.have) {
        ui_set_label(ss_wx_cond, "");
        ui_set_label(ss_wx_hilo, "");
        const char *why = (wx_src != WX_SRC_OPENMETEO && st_status[0]) ? st_status : wx_status;
        ui_set_label(classic ? ss_wx_detail : ss_wx_src, why);
        ui_set_label(ss_wx_src2, "");
        for (int k = 0; k < WX_CHIPS; k++) { ui_set_label(ss_wx_chip_val[k], ""); ss_wx_show(ss_wx_chip_ic[k], false); ss_wx_show(ss_wx_chip_cap[k], false); }
        for (int k = 0; k < WX_FC_DAYS; k++) { ui_set_label(ss_wx_fc_day[k], ""); ui_set_label(ss_wx_fc_hi[k], ""); ui_set_label(ss_wx_fc_lo[k], ""); ss_wx_show(ss_wx_card[k], false); }
        lv_obj_invalidate(ss_wx_icon);
        return;
    }

    ui_set_label(ss_wx_cond, wn.words);
    char hl[48] = "";
    if (!isnan(wx_today_hi) && !isnan(wx_today_lo) && wx_have)
        snprintf(hl, sizeof(hl), "High %d\xC2\xB0  " LV_SYMBOL_BULLET "  Low %d\xC2\xB0", ss_wx_round(wx_today_hi), ss_wx_round(wx_today_lo));
    ui_set_label(ss_wx_hilo, hl);

    /* the readings */
    char v[WX_CHIPS][24];
    for (int k = 0; k < WX_CHIPS; k++) v[k][0] = '\0';
    if (!isnan(wn.hum))    snprintf(v[0], sizeof(v[0]), "%.0f%%", (double)wn.hum);
    if (!isnan(wn.wind))   snprintf(v[1], sizeof(v[1]), "%.0f %s", (double)wn.wind, wx_units ? "mph" : "km/h");
    if (!isnan(wn.press))  snprintf(v[2], sizeof(v[2]), wx_units ? "%.2f inHg" : "%.0f hPa", (double)wn.press);
    if (!isnan(wn.indoor)) snprintf(v[3], sizeof(v[3]), "%d\xC2\xB0%s", ss_wx_round(wn.indoor),
                                    style == WX_STYLE_BIG ? "" : " in");
    if (classic) {
        char det[112] = "", det2[112] = "";
        if (v[0][0]) snprintf(det, sizeof(det), "Humidity %s", v[0]);
        if (v[1][0]) { size_t n = strlen(det); snprintf(det + n, sizeof(det) - n, "%sWind %s", n ? "  " LV_SYMBOL_BULLET "  " : "", v[1]); }
        if (v[2][0]) snprintf(det2, sizeof(det2), "Pressure %s", v[2]);
        if (v[3][0]) { size_t n = strlen(det2); snprintf(det2 + n, sizeof(det2) - n, "%sIndoors %d\xC2\xB0", n ? "  " LV_SYMBOL_BULLET "  " : "", ss_wx_round(wn.indoor)); }
        ui_set_label(ss_wx_detail, det);
        ui_set_label(ss_wx_detail2, det2);
    } else {
        /* readings it doesn't have leave no gap: the others move up */
        int shown = 0;
        for (int k = 0; k < WX_CHIPS; k++) {
            const bool on = v[k][0] != '\0';
            ss_wx_show(ss_wx_chip_ic[k], on);
            ss_wx_show(ss_wx_chip_val[k], on);
            ss_wx_show(ss_wx_chip_cap[k], on && style == WX_STYLE_BIG);
            if (!on) continue;
            ui_set_label(ss_wx_chip_val[k], v[k]);
            if (style == WX_STYLE_BIG) {
                const int32_t bx = lv_obj_get_x(ss_wx_cond) + 2 + (shown % 2) * 200, by = 236 + (shown / 2) * 74;
                lv_obj_set_pos(ss_wx_chip_ic[k], bx, by + 8);
                lv_obj_set_pos(ss_wx_chip_val[k], bx + 40, by);
                lv_obj_set_pos(ss_wx_chip_cap[k], bx + 41, by + 34);
            } else {
                const int32_t step = style == WX_STYLE_SKY ? 186 : 128;
                const int32_t bx = (style == WX_STYLE_SKY ? 48 : lv_obj_get_x(ss_wx_cond) + 2) + shown * step;
                const int32_t by = style == WX_STYLE_SKY ? 350 : 284;
                lv_obj_set_pos(ss_wx_chip_ic[k], bx, by);
                lv_obj_set_pos(ss_wx_chip_val[k], bx + (style == WX_STYLE_SKY ? 36 : 32), by + (style == WX_STYLE_SKY ? 2 : 5));
            }
            shown++;
        }
    }

    /* where it came from */
    char src[160];
    if (style == WX_STYLE_BIG) {
        ui_set_label(ss_wx_src, wx_place);
        ui_set_label(ss_wx_src2, wn.from_station ? "Your weather station" : "");
    } else {
        if (wn.from_station) snprintf(src, sizeof(src), "%s%sYour weather station", wx_place,
                                      wx_place[0] ? "  " LV_SYMBOL_BULLET "  " : "");
        else snprintf(src, sizeof(src), "%s", wx_place);
        ui_set_label(ss_wx_src, src);
    }

    /* the forecast */
    const int days = classic ? 3 : WX_FC_DAYS;
    for (int k = 0; k < WX_FC_DAYS; k++) {
        const bool on = wx_have && k < wx_fc_n && k < days;
        if (!classic) ss_wx_show(ss_wx_card[k], on);
        if (on) {
            char hi[16], lo[16];
            ui_set_label(ss_wx_fc_day[k], wx_fc_day[k]);
            if (classic) {
                snprintf(hi, sizeof(hi), "%d\xC2\xB0 / %d\xC2\xB0", ss_wx_round(wx_fc_hi[k]), ss_wx_round(wx_fc_lo[k]));
                ui_set_label(ss_wx_fc_hi[k], hi);
            } else {
                snprintf(hi, sizeof(hi), "%d\xC2\xB0", ss_wx_round(wx_fc_hi[k]));
                snprintf(lo, sizeof(lo), "%d\xC2\xB0", ss_wx_round(wx_fc_lo[k]));
                ui_set_label(ss_wx_fc_hi[k], hi);
                ui_set_label(ss_wx_fc_lo[k], lo);
                lv_obj_set_style_text_color(ss_wx_fc_hi[k], lv_color_hex(ss_wx_temp_color(wx_fc_hi[k])), 0);
            }
        } else {
            ui_set_label(ss_wx_fc_day[k], "");
            ui_set_label(ss_wx_fc_hi[k], "");
            ui_set_label(ss_wx_fc_lo[k], "");
        }
        lv_obj_invalidate(ss_wx_fc_icon[k]);
    }
    lv_obj_invalidate(ss_wx_icon);
}
