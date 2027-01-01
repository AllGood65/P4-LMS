/*
 * P4-LMS - Weather for the Weather screensaver (Open-Meteo, no account needed)
 *
 * Part of main.c.  This file is #included by main.c (in order) and is not
 * compiled on its own, so it shares main.c's includes and static names.
 *
 * The location is typed on the web settings page ("Toronto", "Truro, NS",
 * a postcode...).  It is looked up once with Open-Meteo's geocoding service;
 * the current conditions are then fetched every 10 minutes while the
 * Weather screensaver is the chosen one.  Everything runs on the command
 * task (weather_tick), never on the display task.
 *
 * The current readings can instead come from your own weather station:
 * through Home Assistant (a weather.* entity and/or single sensors, which
 * covers every station brand HA knows), or straight from a station's own
 * web address on the home network (an Ecowitt gateway's get_livedata_info,
 * CumulusMX's realtimegauges.txt, or any flat JSON with temperature /
 * humidity / wind / pressure).  Those are read every minute; the forecast
 * and, if the station has none, the sky still come from Open-Meteo.
 */

#define WX_NVS_LOC    "wx_loc"
#define WX_NVS_PLACE  "wx_place"
#define WX_NVS_LAT    "wx_lat"
#define WX_NVS_LON    "wx_lon"
#define WX_NVS_UNITS  "wx_units"
#define WX_REFRESH_MS (10LL * 60 * 1000)

static char wx_location[64] = "";            /* as typed                      */
static char wx_place[96] = "";               /* as found: "Halifax, Nova Scotia" */
static char wx_lat[16] = "", wx_lon[16] = "";
static volatile int  wx_units = 0;           /* 0 = C and km/h, 1 = F and mph */
static volatile bool wx_geocode_pending = false;
static int64_t       wx_geocode_retry_ms = 0;     /* lookup failed: not before this (ms) */
static volatile bool wx_want_now = false;    /* fetch at the next tick        */
static int64_t wx_fetched_ms = 0;

/* Latest reading (written by the command task, read by the display). */
static volatile bool  wx_have = false;
static volatile float wx_temp = 0.0f;
static volatile int   wx_humidity = 0;
static volatile float wx_wind = 0.0f;
static volatile int   wx_code = -1;
static volatile int   wx_is_day = 1;
static volatile uint32_t wx_version = 0;     /* bumped on every new reading   */
static char wx_status[160] = "No location set - type one on the web page.";

/* The next three days (tomorrow first). */
#define WX_FC_DAYS 5
static volatile int   wx_fc_n = 0;
static volatile int   wx_fc_code[WX_FC_DAYS];
static volatile float wx_fc_hi[WX_FC_DAYS], wx_fc_lo[WX_FC_DAYS];
static char wx_fc_day[WX_FC_DAYS][4];                 /* "MON" */
static volatile float wx_press = -1.0f;                /* Open-Meteo sea-level pressure, shown units */
static volatile float wx_today_hi = NAN, wx_today_lo = NAN;   /* today's forecast high / low  */

/* How the Weather screensaver is laid out (web page; the Android app has its own). */
enum { WX_STYLE_CLASSIC = 0, WX_STYLE_BIG = 1, WX_STYLE_SKY = 2, WX_STYLE_CLOCK = 3, WX_STYLE_COUNT };
#define WX_NVS_STYLE  "wx_style"
static volatile int wx_style = WX_STYLE_BIG;

/* ---- your own station ---- */
#define WX_NVS_SRC    "wx_src"
#define WX_NVS_SKY    "wx_sky"
#define WX_NVS_HAW    "wx_ha_w"     /* weather.* entity                */
#define WX_NVS_HAT    "wx_ha_t"     /* sensor overrides ...            */
#define WX_NVS_HAH    "wx_ha_h"
#define WX_NVS_HAWS   "wx_ha_ws"
#define WX_NVS_HAP    "wx_ha_p"
#define WX_NVS_HAIN   "wx_ha_in"    /* indoor temperature              */
#define WX_NVS_URL    "wx_url"      /* local station address           */
#define WX_STATION_MS (60LL * 1000)         /* read the station every minute      */
#define WX_STALE_MS   (10LL * 60 * 1000)    /* older than this: use Open-Meteo    */

enum { WX_SRC_OPENMETEO = 0, WX_SRC_HA = 1, WX_SRC_LOCAL = 2 };
static volatile int  wx_src = WX_SRC_OPENMETEO;
static volatile bool wx_sky = true;          /* sky-coloured background       */
static char wx_ha_weather[80] = "", wx_ha_temp[80] = "", wx_ha_hum[80] = "";
static char wx_ha_wind[80] = "", wx_ha_press[80] = "", wx_ha_indoor[80] = "";
static char wx_url[128] = "";

/* Latest station reading, already in the chosen units; NAN = not given. */
static volatile float st_temp = NAN, st_hum = NAN, st_wind = NAN, st_press = NAN, st_indoor = NAN;
static volatile int   st_code = -1;          /* WMO-style code from HA's condition, -1 none */
static volatile int   st_is_day = -1;        /* -1: unknown                  */
static char           st_words[24] = "";     /* HA's condition, in words     */
static volatile int64_t st_ms = 0;           /* when it was read (0: never)  */
static int64_t        st_tried_ms = 0;
static char           st_status[160] = "";   /* for the web page             */

static void weather_load(void)
{
    nvs_handle_t nvs;
    if (nvs_open(PLAYER_NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) return;
    size_t n = sizeof(wx_location);
    if (nvs_get_str(nvs, WX_NVS_LOC, wx_location, &n) != ESP_OK) wx_location[0] = '\0';
    n = sizeof(wx_place);
    if (nvs_get_str(nvs, WX_NVS_PLACE, wx_place, &n) != ESP_OK) wx_place[0] = '\0';
    n = sizeof(wx_lat);
    if (nvs_get_str(nvs, WX_NVS_LAT, wx_lat, &n) != ESP_OK) wx_lat[0] = '\0';
    n = sizeof(wx_lon);
    if (nvs_get_str(nvs, WX_NVS_LON, wx_lon, &n) != ESP_OK) wx_lon[0] = '\0';
    uint8_t u = 0;
    if (nvs_get_u8(nvs, WX_NVS_UNITS, &u) == ESP_OK) wx_units = (u != 0);
    if (nvs_get_u8(nvs, WX_NVS_SRC, &u) == ESP_OK && u <= WX_SRC_LOCAL) wx_src = u;
    if (nvs_get_u8(nvs, WX_NVS_SKY, &u) == ESP_OK) wx_sky = (u != 0);
    if (nvs_get_u8(nvs, WX_NVS_STYLE, &u) == ESP_OK && u < WX_STYLE_COUNT) wx_style = u;
    struct { const char *key; char *dst; size_t size; } strs[] = {
        { WX_NVS_HAW, wx_ha_weather, sizeof(wx_ha_weather) }, { WX_NVS_HAT, wx_ha_temp, sizeof(wx_ha_temp) },
        { WX_NVS_HAH, wx_ha_hum, sizeof(wx_ha_hum) },         { WX_NVS_HAWS, wx_ha_wind, sizeof(wx_ha_wind) },
        { WX_NVS_HAP, wx_ha_press, sizeof(wx_ha_press) },     { WX_NVS_HAIN, wx_ha_indoor, sizeof(wx_ha_indoor) },
        { WX_NVS_URL, wx_url, sizeof(wx_url) },
    };
    for (size_t k = 0; k < sizeof(strs) / sizeof(strs[0]); k++) {
        n = strs[k].size;
        if (nvs_get_str(nvs, strs[k].key, strs[k].dst, &n) != ESP_OK) strs[k].dst[0] = '\0';
    }
    nvs_close(nvs);
    if (wx_location[0] && !wx_lat[0]) wx_geocode_pending = true;
    if (wx_place[0]) snprintf(wx_status, sizeof(wx_status), "Weather for %s", wx_place);
}

static void weather_save(void)
{
    nvs_handle_t nvs;
    if (nvs_open(PLAYER_NVS_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK) return;
    nvs_set_str(nvs, WX_NVS_LOC, wx_location);
    nvs_set_str(nvs, WX_NVS_PLACE, wx_place);
    nvs_set_str(nvs, WX_NVS_LAT, wx_lat);
    nvs_set_str(nvs, WX_NVS_LON, wx_lon);
    nvs_set_u8(nvs, WX_NVS_UNITS, wx_units ? 1 : 0);
    nvs_set_u8(nvs, WX_NVS_SRC, (uint8_t)wx_src);
    nvs_set_u8(nvs, WX_NVS_SKY, wx_sky ? 1 : 0);
    nvs_set_u8(nvs, WX_NVS_STYLE, (uint8_t)wx_style);
    nvs_set_str(nvs, WX_NVS_HAW, wx_ha_weather);
    nvs_set_str(nvs, WX_NVS_HAT, wx_ha_temp);
    nvs_set_str(nvs, WX_NVS_HAH, wx_ha_hum);
    nvs_set_str(nvs, WX_NVS_HAWS, wx_ha_wind);
    nvs_set_str(nvs, WX_NVS_HAP, wx_ha_press);
    nvs_set_str(nvs, WX_NVS_HAIN, wx_ha_indoor);
    nvs_set_str(nvs, WX_NVS_URL, wx_url);
    nvs_commit(nvs);
    nvs_close(nvs);
}

/* Web page: a new location (looked up at the next tick) and/or units. */
static void weather_set(const char *location, int units)
{
    char loc[64];
    snprintf(loc, sizeof(loc), "%s", location ? location : "");
    size_t l = strlen(loc);
    while (l > 0 && loc[l - 1] == ' ') loc[--l] = '\0';
    const bool changed = strcmp(loc, wx_location) != 0;
    const bool units_changed = (units != wx_units);
    snprintf(wx_location, sizeof(wx_location), "%s", loc);
    wx_units = units;
    if (changed) {
        wx_place[0] = wx_lat[0] = wx_lon[0] = '\0';
        wx_have = false;
        wx_geocode_pending = (loc[0] != '\0');
        wx_geocode_retry_ms = 0;                     /* a new place: look it up now */
        snprintf(wx_status, sizeof(wx_status), loc[0] ? "Looking up %.60s..." : "No location set.", loc);
    }
    if (changed || units_changed) wx_want_now = true;
    weather_save();
}

/* Plain GET into buf (http first: no TLS memory needed; then https). */
static bool weather_get(const char *path_and_query, const char *host, char *buf, size_t size)
{
    for (int attempt = 0; attempt < 2; attempt++) {
        if (attempt == 1 && command_pending()) return false;   /* a tap first; retried later */
        char url[512];
        snprintf(url, sizeof(url), "%s://%s%s", attempt == 0 ? "http" : "https", host, path_and_query);
        esp_http_client_config_t cfg = {
            .url = url, .method = HTTP_METHOD_GET, .timeout_ms = 6000,
            .buffer_size = 2048, .buffer_size_tx = 1024,
        };
        if (attempt == 1) cfg.crt_bundle_attach = esp_crt_bundle_attach;
        esp_http_client_handle_t c = esp_http_client_init(&cfg);
        if (c == NULL) continue;
        size_t len = 0;
        bool ok = esp_http_client_open(c, 0) == ESP_OK;
        if (ok) {
            (void)esp_http_client_fetch_headers(c);
            while (len + 1 < size) {
                const int n = esp_http_client_read(c, buf + len, (int)(size - 1 - len));
                if (n <= 0) break;
                len += (size_t)n;
            }
            ok = esp_http_client_get_status_code(c) == 200 && len > 0;
            esp_http_client_close(c);
        }
        esp_http_client_cleanup(c);
        buf[len] = '\0';
        if (ok) return true;
        ESP_LOGW(TAG, "Weather: %s request failed", attempt == 0 ? "http" : "https");
    }
    return false;
}

/* One lookup: search for name, prefer a result whose province / state /
 * country matches hint.  Returns 1 found, 0 not found, -1 service unreachable. */
static int weather_try(const char *name, const char *hint, char *buf, size_t buf_size)
{
    char esc[128], path[200];
    url_escape(name, esc, sizeof(esc));
    snprintf(path, sizeof(path), "/v1/search?name=%s&count=10&language=en&format=json", esc);
    if (!weather_get(path, "geocoding-api.open-meteo.com", buf, buf_size)) return -1;
    int found = 0;
    cJSON *root = cJSON_Parse(buf);
    cJSON *res = root ? cJSON_GetObjectItem(root, "results") : NULL;
    cJSON *pick = NULL, *r = NULL;
    cJSON_ArrayForEach(r, res) {
        if (pick == NULL) pick = r;                           /* first = most likely */
        if (hint[0]) {
            const char *keys[3] = { "admin1", "country", "country_code" };
            for (int k = 0; k < 3; k++) {
                cJSON *v = cJSON_GetObjectItem(r, keys[k]);
                if (cJSON_IsString(v) && v->valuestring &&
                    (strcasecmp(v->valuestring, hint) == 0 ||
                     strncasecmp(v->valuestring, hint, strlen(hint)) == 0)) {
                    pick = r;
                    goto chosen;
                }
            }
        }
    }
chosen:
    if (pick != NULL) {
        cJSON *la = cJSON_GetObjectItem(pick, "latitude");
        cJSON *lo = cJSON_GetObjectItem(pick, "longitude");
        cJSON *nm = cJSON_GetObjectItem(pick, "name");
        cJSON *a1 = cJSON_GetObjectItem(pick, "admin1");
        cJSON *co = cJSON_GetObjectItem(pick, "country");
        if (cJSON_IsNumber(la) && cJSON_IsNumber(lo)) {
            snprintf(wx_lat, sizeof(wx_lat), "%.4f", la->valuedouble);
            snprintf(wx_lon, sizeof(wx_lon), "%.4f", lo->valuedouble);
            snprintf(wx_place, sizeof(wx_place), "%.40s%s%.30s%s%.20s",
                     cJSON_IsString(nm) ? nm->valuestring : name,
                     cJSON_IsString(a1) ? ", " : "", cJSON_IsString(a1) ? a1->valuestring : "",
                     cJSON_IsString(co) ? ", " : "", cJSON_IsString(co) ? co->valuestring : "");
            found = 1;
        }
    }
    if (root) cJSON_Delete(root);
    return found;
}

static void weather_geocode(void)
{
    wx_geocode_pending = false;
    /* "Truro, NS" -> search "Truro", and "NS" helps pick among the results. */
    char name[64], hint[64] = "";
    snprintf(name, sizeof(name), "%s", wx_location);
    char *comma = strchr(name, ',');
    if (comma != NULL) {
        *comma = '\0';
        const char *h = comma + 1;
        while (*h == ' ') h++;
        snprintf(hint, sizeof(hint), "%s", h);
    }
    char *buf = heap_caps_malloc(16384, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buf == NULL) return;
    int got = weather_try(name, hint, buf, 16384);

    /* No comma, e.g. "Halifax Nova Scotia" or "St Johns NL": try the first
     * words as the town and the rest as the hint, longest town name first. */
    if (got == 0 && comma == NULL && strchr(name, ' ') != NULL) {
        char words[64];
        snprintf(words, sizeof(words), "%s", name);
        for (char *sp = strrchr(words, ' '); sp != NULL && got == 0; ) {
            *sp = '\0';
            const char *rest = name + (sp - words) + 1;
            while (*rest == ' ') rest++;
            char town[64];
            snprintf(town, sizeof(town), "%s", words);
            size_t tl = strlen(town);
            while (tl > 0 && town[tl - 1] == ' ') town[--tl] = '\0';
            if (tl > 0) got = weather_try(town, rest, buf, 16384);
            sp = strrchr(words, ' ');
        }
    }
    heap_caps_free(buf);

    const bool found = (got == 1);
    if (got < 0) {
        snprintf(wx_status, sizeof(wx_status), "Couldn't reach the weather service");
        wx_geocode_pending = true;                             /* try again later... */
        wx_geocode_retry_ms = esp_timer_get_time() / 1000 + 5 * 60000;   /* ...in 5 minutes */
        wx_version++;                                          /* the screensaver shows the status */
    } else {
        snprintf(wx_status, sizeof(wx_status), found ? "Weather for %.80s" : "Couldn't find \"%.60s\" - try another spelling",
                 found ? wx_place : wx_location);
    }
    ESP_LOGI(TAG, "Weather location: %s", wx_status);
    if (found) {
        weather_save();
        wx_want_now = true;
    }
}

static void weather_fetch(void)
{
    char path[384];
    snprintf(path, sizeof(path),
             "/v1/forecast?latitude=%s&longitude=%s&current=temperature_2m,relative_humidity_2m,"
             "weather_code,wind_speed_10m,is_day,pressure_msl&daily=weather_code,temperature_2m_max,"
             "temperature_2m_min&forecast_days=6&timezone=auto&temperature_unit=%s&wind_speed_unit=%s",
             wx_lat, wx_lon, wx_units ? "fahrenheit" : "celsius", wx_units ? "mph" : "kmh");
    char *buf = heap_caps_malloc(8192, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buf == NULL) return;
    if (weather_get(path, "api.open-meteo.com", buf, 8192)) {
        cJSON *root = cJSON_Parse(buf);
        cJSON *cur = root ? cJSON_GetObjectItem(root, "current") : NULL;
        if (cJSON_IsObject(cur)) {
            cJSON *t = cJSON_GetObjectItem(cur, "temperature_2m");
            cJSON *h = cJSON_GetObjectItem(cur, "relative_humidity_2m");
            cJSON *w = cJSON_GetObjectItem(cur, "wind_speed_10m");
            cJSON *c = cJSON_GetObjectItem(cur, "weather_code");
            cJSON *d = cJSON_GetObjectItem(cur, "is_day");
            cJSON *pr = cJSON_GetObjectItem(cur, "pressure_msl");          /* hPa */
            wx_press = cJSON_IsNumber(pr) ? (wx_units ? (float)pr->valuedouble / 33.8639f
                                                      : (float)pr->valuedouble) : -1.0f;
            if (cJSON_IsNumber(t)) {
                wx_temp = (float)t->valuedouble;
                wx_humidity = cJSON_IsNumber(h) ? h->valueint : -1;
                wx_wind = cJSON_IsNumber(w) ? (float)w->valuedouble : -1.0f;
                wx_code = cJSON_IsNumber(c) ? c->valueint : -1;
                wx_is_day = cJSON_IsNumber(d) ? d->valueint : 1;
                wx_have = true;
                wx_version++;
                ESP_LOGI(TAG, "Weather: %.1f%s, code %d, humidity %d%%, wind %.0f",
                         wx_temp, wx_units ? "F" : "C", wx_code, wx_humidity, wx_wind);
            }
        }
        /* daily: index 0 is today, 1..3 the next days */
        cJSON *daily = root ? cJSON_GetObjectItem(root, "daily") : NULL;
        if (cJSON_IsObject(daily)) {
            cJSON *tm = cJSON_GetObjectItem(daily, "time");
            cJSON *co = cJSON_GetObjectItem(daily, "weather_code");
            cJSON *hi = cJSON_GetObjectItem(daily, "temperature_2m_max");
            cJSON *lo = cJSON_GetObjectItem(daily, "temperature_2m_min");
            cJSON *h0 = cJSON_GetArrayItem(hi, 0), *l0 = cJSON_GetArrayItem(lo, 0);
            wx_today_hi = cJSON_IsNumber(h0) ? (float)h0->valuedouble : NAN;
            wx_today_lo = cJSON_IsNumber(l0) ? (float)l0->valuedouble : NAN;
            int n = 0;
            for (int k = 1; k <= WX_FC_DAYS && cJSON_IsArray(tm); k++) {
                cJSON *t1 = cJSON_GetArrayItem(tm, k);
                cJSON *c1 = cJSON_GetArrayItem(co, k);
                cJSON *h1 = cJSON_GetArrayItem(hi, k);
                cJSON *l1 = cJSON_GetArrayItem(lo, k);
                if (!cJSON_IsString(t1) || !cJSON_IsNumber(h1) || !cJSON_IsNumber(l1)) break;
                struct tm d = { 0 };
                int yy = 0, mm = 0, dd = 0;
                if (sscanf(t1->valuestring, "%d-%d-%d", &yy, &mm, &dd) != 3) break;
                d.tm_year = yy - 1900; d.tm_mon = mm - 1; d.tm_mday = dd; d.tm_hour = 12;
                mktime(&d);
                static const char *const wd[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
                snprintf(wx_fc_day[n], sizeof(wx_fc_day[n]), "%s", wd[d.tm_wday % 7]);
                wx_fc_code[n] = cJSON_IsNumber(c1) ? c1->valueint : -1;
                wx_fc_hi[n] = (float)h1->valuedouble;
                wx_fc_lo[n] = (float)l1->valuedouble;
                n++;
            }
            wx_fc_n = n;
            wx_version++;
        }
        if (root) cJSON_Delete(root);
        wx_fetched_ms = esp_timer_get_time() / 1000;
    } else {
        wx_fetched_ms = esp_timer_get_time() / 1000 - WX_REFRESH_MS + 60000;   /* retry in a minute */
    }
    heap_caps_free(buf);
}

/* ------------------------------------------------------------------ */
/* Your own station                                                     */
/* ------------------------------------------------------------------ */

/* Unit conversions into the chosen units (wx_units: 0 metric, 1 imperial).
 * `u` is the unit as the source wrote it ("°F", "km/h", "inHg"...), or NULL
 * / "" when it gave none - then metric is assumed. */
static float wx_conv_temp(float v, const char *u)
{
    float c = v;
    if (u != NULL && strchr(u, 'F') != NULL) c = (v - 32.0f) * 5.0f / 9.0f;
    else if (u != NULL && u[0] == 'K') c = v - 273.15f;
    return wx_units ? c * 9.0f / 5.0f + 32.0f : c;
}

static float wx_conv_wind(float v, const char *u)
{
    float kmh = v;
    if (u != NULL && u[0]) {
        if (strstr(u, "mph") != NULL)                              kmh = v * 1.609344f;
        else if (strstr(u, "m/s") != NULL)                         kmh = v * 3.6f;
        else if (strstr(u, "ft/s") != NULL)                        kmh = v * 1.09728f;
        else if (strstr(u, "kn") != NULL || strstr(u, "kt") != NULL) kmh = v * 1.852f;
    }
    return wx_units ? kmh / 1.609344f : kmh;
}

static float wx_conv_press(float v, const char *u)
{
    float hpa = v;
    if (u != NULL && u[0]) {
        if (strstr(u, "inHg") != NULL || strstr(u, "inhg") != NULL || strcmp(u, "in") == 0) hpa = v * 33.8639f;
        else if (strstr(u, "mmHg") != NULL || strstr(u, "mmhg") != NULL) hpa = v * 1.33322f;
        else if (strstr(u, "kPa") != NULL || strstr(u, "kpa") != NULL)   hpa = v * 10.0f;
        else if (strstr(u, "psi") != NULL)                              hpa = v * 68.9476f;
        else if (strcmp(u, "Pa") == 0)                                  hpa = v / 100.0f;
    } else if (v > 25.0f && v < 33.0f) {
        hpa = v * 33.8639f;                          /* no unit given, but clearly inches */
    }
    return wx_units ? hpa / 33.8639f : hpa;
}

/* A number from a JSON value: a number, or a string like "21.4", "86%",
 * "5.4 km/h".  The unit text after the number (if any) goes to unit_out. */
static bool wx_json_num(const cJSON *it, float *out, char *unit_out, size_t unit_size)
{
    if (unit_out != NULL && unit_size > 0) unit_out[0] = '\0';
    if (cJSON_IsNumber(it)) { *out = (float)it->valuedouble; return true; }
    if (!cJSON_IsString(it) || it->valuestring == NULL) return false;
    char *end = NULL;
    const float v = strtof(it->valuestring, &end);
    if (end == it->valuestring || isnan(v)) return false;           /* "unavailable", "--" */
    if (unit_out != NULL && unit_size > 0) {
        while (*end == ' ') end++;
        snprintf(unit_out, unit_size, "%s", end);
    }
    *out = v;
    return true;
}

/* Home Assistant's weather conditions, as the WMO-style codes the icons use. */
static int wx_ha_condition(const char *c, int *is_day, char *words, size_t words_size)
{
    static const struct { const char *ha; int code; int day; const char *words; } map[] = {
        { "clear-night", 0, 0, "Clear" },          { "sunny", 0, 1, "Sunny" },
        { "partlycloudy", 2, -1, "Partly cloudy" }, { "cloudy", 3, -1, "Cloudy" },
        { "fog", 45, -1, "Fog" },                   { "rainy", 61, -1, "Rain" },
        { "pouring", 65, -1, "Heavy rain" },        { "snowy", 71, -1, "Snow" },
        { "snowy-rainy", 67, -1, "Sleet" },         { "hail", 96, -1, "Hail" },
        { "lightning", 95, -1, "Thunderstorm" },    { "lightning-rainy", 95, -1, "Thunderstorm" },
        { "windy", 3, -1, "Windy" },                { "windy-variant", 3, -1, "Windy" },
        { "exceptional", 3, -1, "Exceptional" },
    };
    for (size_t k = 0; k < sizeof(map) / sizeof(map[0]); k++) {
        if (strcmp(c, map[k].ha) == 0) {
            *is_day = map[k].day;
            snprintf(words, words_size, "%s", map[k].words);
            return map[k].code;
        }
    }
    return -1;
}

/* GET /api/states/<entity> into buf and parse it (NULL if it failed). */
static cJSON *wx_ha_get(const char *entity, char *buf, size_t size)
{
    if (entity == NULL || entity[0] == '\0') return NULL;
    char path[112];
    snprintf(path, sizeof(path), "/api/states/%s", entity);
    int status = 0;
    if (!ha_request(path, NULL, buf, size, &status) || status != 200) return NULL;
    return cJSON_Parse(buf);
}

/* One sensor's value (its state) with its unit. */
static bool wx_ha_sensor(const char *entity, char *buf, size_t size, float *v, char *unit, size_t unit_size)
{
    cJSON *j = wx_ha_get(entity, buf, size);
    if (j == NULL) return false;
    bool ok = wx_json_num(cJSON_GetObjectItem(j, "state"), v, NULL, 0);
    unit[0] = '\0';
    cJSON *a = cJSON_GetObjectItem(j, "attributes");
    cJSON *u = a ? cJSON_GetObjectItem(a, "unit_of_measurement") : NULL;
    if (cJSON_IsString(u)) snprintf(unit, unit_size, "%s", u->valuestring);
    cJSON_Delete(j);
    return ok;
}

typedef struct {
    float temp, hum, wind, press, indoor;
    int code, is_day;
    char words[24];
} wx_reading_t;

static void wx_reading_clear(wx_reading_t *r)
{
    r->temp = r->hum = r->wind = r->press = r->indoor = NAN;
    r->code = -1;
    r->is_day = -1;
    r->words[0] = '\0';
}

/* Home Assistant: the weather entity first, then any single sensors on top. */
static bool wx_read_ha(wx_reading_t *r, char *buf, size_t size, char *why, size_t why_size)
{
    if (!HA_TOKEN_SET) { snprintf(why, why_size, "Home Assistant isn't set up (see Home Assistant above)"); return false; }
    bool any = false;
    char unit[24];
    float v;
    if (wx_ha_weather[0]) {
        cJSON *j = wx_ha_get(wx_ha_weather, buf, size);
        if (j == NULL) {
            snprintf(why, why_size, "Couldn't read %.60s from Home Assistant", wx_ha_weather);
        } else {
            cJSON *st = cJSON_GetObjectItem(j, "state");
            if (cJSON_IsString(st)) r->code = wx_ha_condition(st->valuestring, &r->is_day, r->words, sizeof(r->words));
            cJSON *a = cJSON_GetObjectItem(j, "attributes");
            if (cJSON_IsObject(a)) {
                cJSON *tu = cJSON_GetObjectItem(a, "temperature_unit");
                cJSON *wu = cJSON_GetObjectItem(a, "wind_speed_unit");
                cJSON *pu = cJSON_GetObjectItem(a, "pressure_unit");
                if (wx_json_num(cJSON_GetObjectItem(a, "temperature"), &v, NULL, 0))
                    r->temp = wx_conv_temp(v, cJSON_IsString(tu) ? tu->valuestring : NULL);
                if (wx_json_num(cJSON_GetObjectItem(a, "humidity"), &v, NULL, 0)) r->hum = v;
                if (wx_json_num(cJSON_GetObjectItem(a, "wind_speed"), &v, NULL, 0))
                    r->wind = wx_conv_wind(v, cJSON_IsString(wu) ? wu->valuestring : NULL);
                if (wx_json_num(cJSON_GetObjectItem(a, "pressure"), &v, NULL, 0))
                    r->press = wx_conv_press(v, cJSON_IsString(pu) ? pu->valuestring : NULL);
            }
            any = !isnan(r->temp) || r->code >= 0;
            cJSON_Delete(j);
        }
    }
    if (wx_ha_sensor(wx_ha_temp, buf, size, &v, unit, sizeof(unit)))   { r->temp = wx_conv_temp(v, unit); any = true; }
    if (wx_ha_sensor(wx_ha_hum, buf, size, &v, unit, sizeof(unit)))    { r->hum = v; any = true; }
    if (wx_ha_sensor(wx_ha_wind, buf, size, &v, unit, sizeof(unit)))   { r->wind = wx_conv_wind(v, unit); any = true; }
    if (wx_ha_sensor(wx_ha_press, buf, size, &v, unit, sizeof(unit)))  { r->press = wx_conv_press(v, unit); any = true; }
    if (!any && !wx_ha_weather[0] && !wx_ha_temp[0] && !wx_ha_hum[0] && !wx_ha_wind[0] && !wx_ha_press[0]) {
        snprintf(why, why_size, "Type a weather entity or sensor names below");
    } else if (!any && why[0] == '\0') {
        snprintf(why, why_size, "Home Assistant didn't return any readings - check the entity names");
    }
    return any;
}

static bool wx_parse_station(const char *buf, wx_reading_t *r, char *why, size_t why_size);

/* CumulusMX's built-in interface (port 8998) answers this with live JSON. */
#define WX_CMX_API "/api/tags/process.json?rc&temp&hum&wspeed&press&intemp" \
                   "&tempunitnodeg&windunit&pressunit&isdaylight"

/* The full address to ask. Adds http:// if missing. A bare address (no path)
 * gets the usual one: CumulusMX's API on port 8998, else an Ecowitt gateway's
 * get_livedata_info. CumulusMX's port doesn't serve realtimegauges.txt, so
 * that is swapped for the API too. */
static void wx_station_url(char *url, size_t size)
{
    const char *sep = strstr(wx_url, "://");
    const char *scheme = sep ? "" : "http://";
    const char *host = sep ? sep + 3 : wx_url;
    const char *path = strchr(host, '/');
    const int upto = path ? (int)(path - wx_url) : (int)strlen(wx_url);   /* scheme + host[:port] */
    const bool cmx = strstr(wx_url, ":8998") != NULL;
    const bool bare = path == NULL || strcmp(path, "/") == 0;
    if ((bare && cmx) || (cmx && strstr(path, "realtimegauges.txt") != NULL))
        snprintf(url, size, "%s%.*s%s", scheme, upto, wx_url, WX_CMX_API);
    else if (bare)
        snprintf(url, size, "%s%.*s/get_livedata_info", scheme, upto, wx_url);
    else
        snprintf(url, size, "%s%s", scheme, wx_url);
}

/* A station's own web address: Ecowitt gateway, CumulusMX, or flat JSON. */
static bool wx_read_local(wx_reading_t *r, char *buf, size_t size, char *why, size_t why_size)
{
    if (wx_url[0] == '\0') { snprintf(why, why_size, "Type the station's address below"); return false; }
    char url[sizeof(wx_url) + 128];
    wx_station_url(url, sizeof(url));
    esp_http_client_config_t cfg = { .url = url, .method = HTTP_METHOD_GET, .timeout_ms = 4000,
                                     .buffer_size = 2048, .buffer_size_tx = 1024 };
    if (strncmp(url, "https", 5) == 0) cfg.crt_bundle_attach = esp_crt_bundle_attach;
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (c == NULL) { snprintf(why, why_size, "Not enough memory to reach the station"); return false; }
    size_t len = 0;
    bool ok = esp_http_client_open(c, 0) == ESP_OK;
    int status = 0;
    if (ok) {
        (void)esp_http_client_fetch_headers(c);
        while (len + 1 < size) {
            const int n = esp_http_client_read(c, buf + len, (int)(size - 1 - len));
            if (n <= 0) break;
            len += (size_t)n;
        }
        status = esp_http_client_get_status_code(c);
        esp_http_client_close(c);
    }
    esp_http_client_cleanup(c);
    buf[len] = '\0';
    if (!ok || status != 200 || len == 0) {
        if (!ok) snprintf(why, why_size, "Couldn't reach the station at %.80s", wx_url);
        else     snprintf(why, why_size, "The station answered with error %d", status);
        return false;
    }
    return wx_parse_station(buf, r, why, why_size);
}

/* The reply of a station's own web address, whichever kind it is. */
static bool wx_parse_station(const char *buf, wx_reading_t *r, char *why, size_t why_size)
{
    cJSON *j = cJSON_Parse(buf);
    if (j == NULL) { snprintf(why, why_size, "The station's reply isn't JSON - check the address"); return false; }

    char unit[24];
    float v;
    cJSON *common = cJSON_GetObjectItem(j, "common_list");
    if (cJSON_IsArray(common)) {
        /* Ecowitt gateway: {"common_list":[{"id":"0x02","val":"3.8","unit":"C"},...],"wh25":[...]} */
        cJSON *it;
        cJSON_ArrayForEach(it, common) {
            cJSON *id = cJSON_GetObjectItem(it, "id");
            cJSON *val = cJSON_GetObjectItem(it, "val");
            cJSON *un = cJSON_GetObjectItem(it, "unit");
            if (!cJSON_IsString(id) || !wx_json_num(val, &v, unit, sizeof(unit))) continue;
            if (cJSON_IsString(un)) snprintf(unit, sizeof(unit), "%s", un->valuestring);
            const char *k = id->valuestring;
            if (strcasecmp(k, "0x02") == 0)      r->temp = wx_conv_temp(v, unit);
            else if (strcasecmp(k, "0x07") == 0) r->hum = v;
            else if (strcasecmp(k, "0x0B") == 0) r->wind = wx_conv_wind(v, unit);
        }
        cJSON *wh25 = cJSON_GetObjectItem(j, "wh25");
        cJSON *in = cJSON_IsArray(wh25) ? cJSON_GetArrayItem(wh25, 0) : NULL;
        if (cJSON_IsObject(in)) {
            cJSON *tu = cJSON_GetObjectItem(in, "unit");
            if (wx_json_num(cJSON_GetObjectItem(in, "rel"), &v, unit, sizeof(unit)))      r->press = wx_conv_press(v, unit);
            else if (wx_json_num(cJSON_GetObjectItem(in, "abs"), &v, unit, sizeof(unit))) r->press = wx_conv_press(v, unit);
            if (wx_json_num(cJSON_GetObjectItem(in, "intemp"), &v, NULL, 0))
                r->indoor = wx_conv_temp(v, cJSON_IsString(tu) ? tu->valuestring : NULL);
        }
    } else {
        /* CumulusMX realtimegauges.txt ("temp", "hum", "wspeed", "press",
         * "TempUnit"...), or any flat JSON with plain names. */
        /* realtimegauges.txt says "TempUnit"; CumulusMX's own api/tags
         * reply says "tempunitnodeg" / "tempunit", "windunit", "pressunit". */
        cJSON *tu = cJSON_GetObjectItem(j, "TempUnit");
        if (!cJSON_IsString(tu)) tu = cJSON_GetObjectItem(j, "tempunitnodeg");
        if (!cJSON_IsString(tu)) tu = cJSON_GetObjectItem(j, "tempunit");
        cJSON *wu = cJSON_GetObjectItem(j, "WindUnit");
        if (!cJSON_IsString(wu)) wu = cJSON_GetObjectItem(j, "windunit");
        cJSON *pu = cJSON_GetObjectItem(j, "PressUnit");
        if (!cJSON_IsString(pu)) pu = cJSON_GetObjectItem(j, "pressunit");
        const char *tun = cJSON_IsString(tu) ? tu->valuestring : NULL;
        const char *wun = cJSON_IsString(wu) ? wu->valuestring : NULL;
        const char *pun = cJSON_IsString(pu) ? pu->valuestring : NULL;
        static const char *const tk[] = { "temp", "temperature", "OutdoorTemp", "outTemp" };
        static const char *const hk[] = { "hum", "humidity", "OutdoorHum", "outHumidity" };
        static const char *const wk[] = { "wspeed", "wind_speed", "windSpeed", "WindAverage" };
        static const char *const pk[] = { "press", "pressure", "Pressure", "barometer" };
        static const char *const ik[] = { "intemp", "indoor_temperature", "IndoorTemp", "inTemp" };
        for (int k = 0; k < 4; k++) {
            if (isnan(r->temp) && wx_json_num(cJSON_GetObjectItem(j, tk[k]), &v, unit, sizeof(unit)))
                r->temp = wx_conv_temp(v, tun ? tun : unit);
            if (isnan(r->hum) && wx_json_num(cJSON_GetObjectItem(j, hk[k]), &v, NULL, 0)) r->hum = v;
            if (isnan(r->wind) && wx_json_num(cJSON_GetObjectItem(j, wk[k]), &v, unit, sizeof(unit)))
                r->wind = wx_conv_wind(v, wun ? wun : unit);
            if (isnan(r->press) && wx_json_num(cJSON_GetObjectItem(j, pk[k]), &v, unit, sizeof(unit)))
                r->press = wx_conv_press(v, pun ? pun : unit);
            if (isnan(r->indoor) && wx_json_num(cJSON_GetObjectItem(j, ik[k]), &v, unit, sizeof(unit)))
                r->indoor = wx_conv_temp(v, tun ? tun : unit);
        }
        cJSON *dl = cJSON_GetObjectItem(j, "isdaylight");              /* CumulusMX */
        if (wx_json_num(dl, &v, NULL, 0)) r->is_day = v > 0.5f ? 1 : 0;
    }
    cJSON_Delete(j);
    const bool any = !isnan(r->temp) || !isnan(r->hum) || !isnan(r->wind) || !isnan(r->press);
    if (!any) snprintf(why, why_size, "Found the station, but no readings I recognise in its reply");
    return any;
}

/* Read the chosen station (command task). */
static void weather_station_fetch(void)
{
    const int src = wx_src;
    wx_reading_t r;
    wx_reading_clear(&r);
    char why[160] = "";
    char *buf = heap_caps_malloc(8192, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buf == NULL) return;
    bool ok = (src == WX_SRC_HA) ? wx_read_ha(&r, buf, 8192, why, sizeof(why))
                                 : wx_read_local(&r, buf, 8192, why, sizeof(why));
    /* an indoor sensor in Home Assistant works with either kind of station */
    float v;
    char unit[24];
    if (wx_ha_indoor[0] && HA_TOKEN_SET && wx_ha_sensor(wx_ha_indoor, buf, 8192, &v, unit, sizeof(unit)))
        r.indoor = wx_conv_temp(v, unit);
    heap_caps_free(buf);
    st_tried_ms = esp_timer_get_time() / 1000;
    if (ok) {
        st_temp = r.temp; st_hum = r.hum; st_wind = r.wind; st_press = r.press; st_indoor = r.indoor;
        snprintf(st_words, sizeof(st_words), "%s", r.words);
        st_is_day = r.is_day;
        st_code = r.code;
        st_ms = st_tried_ms;
        char t[16] = "--";
        if (!isnan(r.temp)) snprintf(t, sizeof(t), "%.1f\xC2\xB0%s", (double)r.temp, wx_units ? "F" : "C");
        snprintf(st_status, sizeof(st_status), "Station reading OK: %s", t);
        ESP_LOGI(TAG, "Weather station: temp %.1f, humidity %.0f, wind %.1f, pressure %.1f, indoor %.1f, %s",
                 (double)r.temp, (double)r.hum, (double)r.wind, (double)r.press, (double)r.indoor,
                 r.words[0] ? r.words : "-");
    } else {
        snprintf(st_status, sizeof(st_status), "%s", why);
        ESP_LOGW(TAG, "Weather station: %s", why);
    }
    wx_version++;
}

/* True while the station's last reading is recent enough to show. */
static bool wx_station_fresh(void)
{
    return wx_src != WX_SRC_OPENMETEO && st_ms != 0 && esp_timer_get_time() / 1000 - st_ms < WX_STALE_MS;
}

/* Command task, every few seconds. */
static void weather_tick(void)
{
    if (!(xEventGroupGetBits(wifi_event_group) & WIFI_CONNECTED_BIT)) return;
    const bool needed = (ss_pause_mode == 4) || wx_want_now;       /* Weather screensaver chosen */
    const int64_t now = esp_timer_get_time() / 1000;
    const bool want_now = wx_want_now;
    wx_want_now = false;

    /* your own station, every minute */
    if (wx_src != WX_SRC_OPENMETEO && needed &&
        (want_now || st_tried_ms == 0 || now - st_tried_ms >= WX_STATION_MS)) {
        weather_station_fetch();
        if (command_pending()) return;              /* a tap first; the rest next tick */
    }

    /* Open-Meteo: forecast, sky, and the readings a station doesn't give */
    if (!wx_location[0]) return;
    if (wx_geocode_pending) {
        if (now < wx_geocode_retry_ms) return;   /* backing off */
        weather_geocode();
        return;
    }
    if (!wx_lat[0]) return;
    if (needed && (want_now || wx_fetched_ms == 0 || now - wx_fetched_ms >= WX_REFRESH_MS)) {
        weather_fetch();
    }
}

/* ---- words and a picture for the WMO weather code ---- */
typedef enum { WX_ICON_SUN, WX_ICON_MOON, WX_ICON_PARTLY, WX_ICON_CLOUD, WX_ICON_FOG,
               WX_ICON_RAIN, WX_ICON_SNOW, WX_ICON_STORM } wx_icon_t;

static const char *weather_words_day(int code, bool day, wx_icon_t *icon)
{
    if (code == 0)                 { *icon = day ? WX_ICON_SUN : WX_ICON_MOON; return "Clear"; }
    if (code == 1)                 { *icon = day ? WX_ICON_SUN : WX_ICON_MOON; return "Mainly clear"; }
    if (code == 2)                 { *icon = WX_ICON_PARTLY; return "Partly cloudy"; }
    if (code == 3)                 { *icon = WX_ICON_CLOUD;  return "Cloudy"; }
    if (code == 45 || code == 48)  { *icon = WX_ICON_FOG;    return "Fog"; }
    if (code >= 51 && code <= 57)  { *icon = WX_ICON_RAIN;   return "Drizzle"; }
    if (code >= 61 && code <= 67)  { *icon = WX_ICON_RAIN;   return code >= 66 ? "Freezing rain" : "Rain"; }
    if (code >= 71 && code <= 77)  { *icon = WX_ICON_SNOW;   return "Snow"; }
    if (code >= 80 && code <= 82)  { *icon = WX_ICON_RAIN;   return "Showers"; }
    if (code == 85 || code == 86)  { *icon = WX_ICON_SNOW;   return "Snow showers"; }
    if (code >= 95)                { *icon = WX_ICON_STORM;  return "Thunderstorm"; }
    *icon = WX_ICON_CLOUD;
    return "";
}

/* What the screen shows right now: the station's values where it has them
 * (and they are recent), Open-Meteo's for the rest.  NAN = nothing to show. */
typedef struct {
    bool  have;                 /* anything at all                         */
    float temp, hum, wind, press, indoor;
    int   code;                 /* -1: no sky to show                       */
    bool  day;
    const char *words;
    bool  from_station;
} wx_now_t;

static void weather_now(wx_now_t *n)
{
    const bool st = wx_station_fresh();
    const bool om = wx_have;
    n->temp  = (st && !isnan(st_temp))  ? st_temp  : (om ? wx_temp : NAN);
    n->hum   = (st && !isnan(st_hum))   ? st_hum   : (om && wx_humidity >= 0 ? (float)wx_humidity : NAN);
    n->wind  = (st && !isnan(st_wind))  ? st_wind  : (om && wx_wind >= 0.0f ? wx_wind : NAN);
    n->press = (st && !isnan(st_press)) ? st_press : (om && wx_press > 0.0f ? wx_press : NAN);
    n->indoor = (wx_src != WX_SRC_OPENMETEO && st_ms != 0 && esp_timer_get_time() / 1000 - st_ms < WX_STALE_MS)
                ? st_indoor : NAN;
    n->from_station = st;
    /* day or night: the station, else Open-Meteo, else the clock */
    int day = st ? st_is_day : -1;
    if (day < 0 && om) day = wx_is_day;
    if (day < 0) {
        time_t t = time(NULL);
        struct tm lt;
        day = (localtime_r(&t, &lt) != NULL && lt.tm_hour >= 7 && lt.tm_hour < 19) ? 1 : 0;
    }
    n->day = day != 0;
    wx_icon_t icon;
    if (st && st_code >= 0) {
        n->code = st_code;
        n->words = st_words[0] ? st_words : weather_words_day(st_code, n->day, &icon);
    } else if (om && wx_code >= 0) {
        n->code = wx_code;
        n->words = weather_words_day(wx_code, n->day, &icon);
    } else {
        n->code = -1;
        n->words = "";
    }
    n->have = !isnan(n->temp) || n->code >= 0;
}

/* Web page: where the current readings come from.  Strings are trimmed;
 * any change reads the station again at the next tick. */
static void weather_set_station(int src, bool sky, int style, const char *ha_weather, const char *ha_temp,
                                const char *ha_hum, const char *ha_wind, const char *ha_press,
                                const char *ha_indoor, const char *url)
{
    struct { const char *in; char *dst; size_t size; } f[] = {
        { ha_weather, wx_ha_weather, sizeof(wx_ha_weather) }, { ha_temp, wx_ha_temp, sizeof(wx_ha_temp) },
        { ha_hum, wx_ha_hum, sizeof(wx_ha_hum) },             { ha_wind, wx_ha_wind, sizeof(wx_ha_wind) },
        { ha_press, wx_ha_press, sizeof(wx_ha_press) },       { ha_indoor, wx_ha_indoor, sizeof(wx_ha_indoor) },
        { url, wx_url, sizeof(wx_url) },
    };
    bool changed = (src != wx_src) || (sky != wx_sky) || (style != wx_style);
    for (size_t k = 0; k < sizeof(f) / sizeof(f[0]); k++) {
        char t[128];
        const char *in = f[k].in ? f[k].in : "";
        while (*in == ' ') in++;
        snprintf(t, sizeof(t) < f[k].size ? sizeof(t) : f[k].size, "%s", in);
        size_t l = strlen(t);
        while (l > 0 && (t[l - 1] == ' ' || t[l - 1] == '/')) t[--l] = '\0';   /* trailing "/" on a URL is fine too */
        if (strcmp(t, f[k].dst) != 0) {
            snprintf(f[k].dst, f[k].size, "%s", t);
            changed = true;
        }
    }
    wx_src = src;
    wx_sky = sky;
    wx_style = style;
    if (changed) {
        st_ms = 0;
        st_tried_ms = 0;
        st_status[0] = '\0';
        wx_want_now = true;
        wx_version++;
        weather_save();
    }
}
