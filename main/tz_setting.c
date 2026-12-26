#include "tz_setting.h"

#include <stdio.h>
#include <string.h>

#include "tz_table.h"

/* ---- small helpers -------------------------------------------------------- */

static int lower(int c)
{
    return (c >= 'A' && c <= 'Z') ? c + ('a' - 'A') : c;
}

static bool is_digit(int c)
{
    return c >= '0' && c <= '9';
}

static bool is_alpha(int c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

static bool is_space(int c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static int casecmp_ascii(const char *a, const char *b)
{
    for (;; a++, b++) {
        int ca = lower((unsigned char)*a);
        int cb = lower((unsigned char)*b);
        if (ca != cb || ca == 0) {
            return ca - cb;
        }
    }
}

static bool eq_nocase(const char *a, const char *b)
{
    return casecmp_ascii(a, b) == 0;
}

/* ---- table ---------------------------------------------------------------- */

const char *tz_table_lookup(const char *name, const char **posix)
{
    if (posix != NULL) {
        *posix = NULL;
    }
    if (name == NULL || name[0] == '\0') {
        return NULL;
    }
    size_t lo = 0;
    size_t hi = TZ_TABLE_COUNT;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int c = casecmp_ascii(name, tz_table[mid].name);
        if (c == 0) {
            if (posix != NULL) {
                *posix = tz_table_posix[tz_table[mid].posix];
            }
            return tz_table[mid].name;
        }
        if (c < 0) {
            hi = mid;
        } else {
            lo = mid + 1;
        }
    }
    return NULL;
}

/* ---- POSIX TZ parsing ----------------------------------------------------- */

typedef struct {
    char kind; /* 'M', 'J' or 'D' (zero-based day) */
    int m, w, d, n;
    long secs; /* local time of day of the change, 0 .. 167 h */
} tz_rule_t;

typedef struct {
    char std[TZ_ABBR_MAX];
    char dst[TZ_ABBR_MAX];
    long std_west; /* as written: seconds west of UTC */
    long dst_west;
    bool has_dst;
    tz_rule_t rule[2];
} tz_posix_t;

typedef struct {
    const char *s;
    size_t i;
} cur_t;

/* Up to max_digits decimal digits, value within lo..hi. */
static bool num(cur_t *c, int max_digits, long lo, long hi, long *out)
{
    long v = 0;
    int n = 0;
    while (is_digit((unsigned char)c->s[c->i])) {
        if (++n > max_digits) {
            return false;
        }
        v = v * 10 + (c->s[c->i] - '0');
        c->i++;
    }
    if (n == 0 || v < lo || v > hi) {
        return false;
    }
    *out = v;
    return true;
}

static bool parse_name(cur_t *c, char out[TZ_ABBR_MAX])
{
    size_t n = 0;
    if (c->s[c->i] == '<') {
        c->i++;
        while (is_alpha((unsigned char)c->s[c->i]) || is_digit((unsigned char)c->s[c->i]) ||
               c->s[c->i] == '+' || c->s[c->i] == '-') {
            if (n + 1 >= TZ_ABBR_MAX) {
                return false;
            }
            out[n++] = c->s[c->i++];
        }
        if (n < 3 || c->s[c->i] != '>') {
            return false;
        }
        c->i++;
    } else {
        while (is_alpha((unsigned char)c->s[c->i])) {
            if (n + 1 >= TZ_ABBR_MAX) {
                return false;
            }
            out[n++] = c->s[c->i++];
        }
        if (n < 3) {
            return false;
        }
    }
    out[n] = '\0';
    return true;
}

static bool parse_hms(cur_t *c, long max_hours, bool signed_ok, long *out)
{
    long sign = 1;
    if (signed_ok && (c->s[c->i] == '+' || c->s[c->i] == '-')) {
        sign = c->s[c->i] == '-' ? -1 : 1;
        c->i++;
    }
    long h = 0;
    long m = 0;
    long sec = 0;
    if (!num(c, max_hours > 99 ? 3 : 2, 0, max_hours, &h)) {
        return false;
    }
    if (c->s[c->i] == ':') {
        c->i++;
        if (!num(c, 2, 0, 59, &m)) {
            return false;
        }
        if (c->s[c->i] == ':') {
            c->i++;
            if (!num(c, 2, 0, 59, &sec)) {
                return false;
            }
        }
    }
    *out = sign * (h * 3600 + m * 60 + sec);
    return true;
}

static bool parse_rule(cur_t *c, tz_rule_t *r)
{
    long v = 0;
    memset(r, 0, sizeof(*r));
    char ch = c->s[c->i];
    if (ch == 'M') {
        c->i++;
        r->kind = 'M';
        if (!num(c, 2, 1, 12, &v)) {
            return false;
        }
        r->m = (int)v;
        if (c->s[c->i] != '.') {
            return false;
        }
        c->i++;
        if (!num(c, 1, 1, 5, &v)) {
            return false;
        }
        r->w = (int)v;
        if (c->s[c->i] != '.') {
            return false;
        }
        c->i++;
        if (!num(c, 1, 0, 6, &v)) {
            return false;
        }
        r->d = (int)v;
    } else if (ch == 'J') {
        c->i++;
        r->kind = 'J';
        if (!num(c, 3, 1, 365, &v)) {
            return false;
        }
        r->n = (int)v;
    } else if (is_digit((unsigned char)ch)) {
        r->kind = 'D';
        if (!num(c, 3, 0, 365, &v)) {
            return false;
        }
        r->n = (int)v;
    } else {
        return false;
    }
    r->secs = 2 * 3600;
    if (c->s[c->i] == '/') {
        c->i++;
        /* newlib reads this with %hu: a sign would wrap, so none. */
        if (!parse_hms(c, 167, false, &r->secs)) {
            return false;
        }
    }
    return true;
}

static bool parse_posix(const char *s, tz_posix_t *p)
{
    memset(p, 0, sizeof(*p));
    if (s == NULL || s[0] == '\0' || strlen(s) >= TZ_POSIX_MAX) {
        return false;
    }
    cur_t c = {s, 0};
    if (!parse_name(&c, p->std) || !parse_hms(&c, 24, true, &p->std_west)) {
        return false;
    }
    if (s[c.i] == '\0') {
        return true;
    }
    if (!parse_name(&c, p->dst)) {
        return false;
    }
    p->has_dst = true;
    p->dst_west = p->std_west - 3600;
    if (s[c.i] != ',' && !parse_hms(&c, 24, true, &p->dst_west)) {
        return false;
    }
    /* newlib falls back to US rules when they are missing; require them. */
    for (int i = 0; i < 2; i++) {
        if (s[c.i] != ',') {
            return false;
        }
        c.i++;
        if (!parse_rule(&c, &p->rule[i])) {
            return false;
        }
    }
    return s[c.i] == '\0';
}

bool tz_posix_valid(const char *s)
{
    tz_posix_t p;
    return parse_posix(s, &p);
}

/* ---- civil calendar (proleptic Gregorian, days since 1970-01-01) ---------- */

static int64_t days_from_civil(int64_t y, int m, int d)
{
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static void civil_from_days(int64_t z, int64_t *y, int *m, int *d)
{
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = yoe + era * 400 + (*m <= 2);
}

static bool is_leap(int64_t y)
{
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

static int month_days(int64_t y, int m)
{
    static const int days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return m == 2 && is_leap(y) ? 29 : days[m - 1];
}

static int64_t floor_div(int64_t a, int64_t b)
{
    int64_t q = a / b;
    return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}

static void fill_tm(int64_t local_secs, struct tm *tm)
{
    int64_t days = floor_div(local_secs, 86400);
    int64_t rem = local_secs - days * 86400;
    int64_t y = 0;
    int m = 0;
    int d = 0;
    civil_from_days(days, &y, &m, &d);
    memset(tm, 0, sizeof(*tm));
    tm->tm_year = (int)(y - 1900);
    tm->tm_mon = m - 1;
    tm->tm_mday = d;
    tm->tm_hour = (int)(rem / 3600);
    tm->tm_min = (int)(rem % 3600 / 60);
    tm->tm_sec = (int)(rem % 60);
    tm->tm_wday = (int)(((days % 7) + 11) % 7); /* 1970-01-01 was a Thursday */
    tm->tm_yday = (int)(days - days_from_civil(y, 1, 1));
}

/* Seconds from 00:00 Jan 1 (local) of year y to the rule's change. */
static int64_t rule_offset(const tz_rule_t *r, int64_t y)
{
    int64_t yday = 0;
    if (r->kind == 'J') {
        yday = r->n - 1 + ((is_leap(y) && r->n >= 60) ? 1 : 0);
    } else if (r->kind == 'D') {
        yday = r->n;
    } else {
        int64_t first = days_from_civil(y, r->m, 1);
        int wday1 = (int)(((first % 7) + 11) % 7);
        int day = 1 + (r->d - wday1 + 7) % 7 + (r->w - 1) * 7;
        while (day > month_days(y, r->m)) {
            day -= 7;
        }
        yday = first + day - 1 - days_from_civil(y, 1, 1);
    }
    return yday * 86400 + r->secs;
}

bool tz_posix_local(const char *posix, int64_t utc, tz_local_t *out)
{
    tz_posix_t p;
    if (out == NULL || !parse_posix(posix, &p)) {
        return false;
    }
    long east = -p.std_west;
    bool dst = false;
    if (p.has_dst) {
        int64_t y = 0;
        int m = 0;
        int d = 0;
        civil_from_days(floor_div(utc - p.std_west, 86400), &y, &m, &d);
        int64_t jan1 = days_from_civil(y, 1, 1) * 86400;
        /* The start is in standard time, the end in daylight time. */
        int64_t start = jan1 + rule_offset(&p.rule[0], y) + p.std_west;
        int64_t end = jan1 + rule_offset(&p.rule[1], y) + p.dst_west;
        dst = start < end ? (utc >= start && utc < end) : !(utc >= end && utc < start);
        if (dst) {
            east = -p.dst_west;
        }
    }
    fill_tm(utc + east, &out->tm);
    out->tm.tm_isdst = dst ? 1 : 0;
    out->utc_offset = east;
    snprintf(out->abbr, sizeof(out->abbr), "%s", dst ? p.dst : p.std);
    return true;
}

long tz_tm_offset(const struct tm *local, int64_t utc)
{
    if (local == NULL) {
        return 0;
    }
    int64_t secs = days_from_civil((int64_t)local->tm_year + 1900, local->tm_mon + 1, local->tm_mday) * 86400 +
                   local->tm_hour * 3600 + local->tm_min * 60 + local->tm_sec;
    return (long)(secs - utc);
}

/* ---- resolving input ------------------------------------------------------- */

static bool name_chars_ok(const char *s)
{
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (!is_alpha(c) && !is_digit(c) && c != '/' && c != '_' && c != '+' && c != '-') {
            return false;
        }
    }
    return true;
}

tz_resolve_t tz_resolve(const char *input, char name[TZ_NAME_MAX], char posix[TZ_POSIX_MAX])
{
    if (name != NULL) {
        name[0] = '\0';
    }
    if (posix != NULL) {
        posix[0] = '\0';
    }
    if (input == NULL || name == NULL || posix == NULL) {
        return TZ_RESOLVE_INVALID;
    }
    while (is_space((unsigned char)*input)) {
        input++;
    }
    size_t n = strlen(input);
    while (n > 0 && is_space((unsigned char)input[n - 1])) {
        n--;
    }
    if (n == 0) {
        return TZ_RESOLVE_CLEAR;
    }
    if (n >= TZ_NAME_MAX || n >= TZ_POSIX_MAX) {
        return TZ_RESOLVE_INVALID;
    }
    char buf[TZ_NAME_MAX];
    memcpy(buf, input, n);
    buf[n] = '\0';
    if (eq_nocase(buf, "unset") || eq_nocase(buf, "none")) {
        return TZ_RESOLVE_CLEAR;
    }
    const char *table_posix = NULL;
    const char *canon = name_chars_ok(buf) ? tz_table_lookup(buf, &table_posix) : NULL;
    if (canon != NULL && table_posix != NULL && strlen(canon) < TZ_NAME_MAX && strlen(table_posix) < TZ_POSIX_MAX) {
        snprintf(name, TZ_NAME_MAX, "%s", canon);
        snprintf(posix, TZ_POSIX_MAX, "%s", table_posix);
        return TZ_RESOLVE_ZONE;
    }
    if (tz_posix_valid(buf)) {
        snprintf(name, TZ_NAME_MAX, "%s", buf);
        snprintf(posix, TZ_POSIX_MAX, "%s", buf);
        return TZ_RESOLVE_POSIX;
    }
    return TZ_RESOLVE_INVALID;
}

tz_resolve_t tz_state_update(const tz_state_t *cur, const char *input, tz_state_t *next)
{
    tz_state_t tmp;
    memset(&tmp, 0, sizeof(tmp));
    tz_resolve_t r = tz_resolve(input, tmp.name, tmp.posix);
    if (next == NULL) {
        return r;
    }
    if (r == TZ_RESOLVE_INVALID) {
        if (cur != NULL) {
            memcpy(next, cur, sizeof(*next));
        } else {
            memset(next, 0, sizeof(*next));
        }
        return r;
    }
    tmp.set = r != TZ_RESOLVE_CLEAR;
    memcpy(next, &tmp, sizeof(*next));
    return r;
}

void tz_state_load(const char *stored, tz_state_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (stored == NULL) {
        return;
    }
    tz_state_t none;
    memset(&none, 0, sizeof(none));
    (void)tz_state_update(&none, stored, out);
}

/* ---- answers ---------------------------------------------------------------- */

static const char *const WEEKDAYS[7] = {"Sunday", "Monday", "Tuesday", "Wednesday",
                                        "Thursday", "Friday", "Saturday"};
static const char *const MONTHS[12] = {"January", "February", "March", "April", "May", "June", "July",
                                       "August", "September", "October", "November", "December"};

static bool tm_ok(const struct tm *t)
{
    return t != NULL && t->tm_mon >= 0 && t->tm_mon < 12 && t->tm_wday >= 0 && t->tm_wday < 7 &&
           t->tm_hour >= 0 && t->tm_hour < 24 && t->tm_min >= 0 && t->tm_min < 60;
}

/* An abbreviation worth speaking: starts with a letter (CST, IST, GMT). */
static bool abbr_spoken(const char *abbr)
{
    return abbr != NULL && is_alpha((unsigned char)abbr[0]);
}

/* "UTC", "UTC-3", "UTC+5:30" */
static void offset_label(long east, char *out, size_t cap)
{
    if (east == 0) {
        snprintf(out, cap, "UTC");
        return;
    }
    long a = east < 0 ? -east : east;
    char sign = east < 0 ? '-' : '+';
    if (a % 3600 == 0) {
        snprintf(out, cap, "UTC%c%ld", sign, a / 3600);
    } else {
        snprintf(out, cap, "UTC%c%ld:%02ld", sign, a / 3600, a % 3600 / 60);
    }
}

int tz_offset_string(long east, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return -1;
    }
    long a = east < 0 ? -east : east;
    int n = snprintf(out, cap, "%c%02ld:%02ld", east < 0 ? '-' : '+', a / 3600, a % 3600 / 60);
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    return n;
}

bool tz_time_answer(int64_t utc, const struct tm *local, const char *abbr, long utc_offset, bool set,
                    const char *name, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return false;
    }
    out[0] = '\0';
    if (utc < TZ_CLOCK_MIN) {
        return false; /* before SNTP the clock reads 1970 */
    }
    int n;
    if (!set || name == NULL || name[0] == '\0') {
        /* No zone: speak UTC and say so, never as the person's local time. */
        struct tm u;
        fill_tm(utc, &u);
        int h12 = u.tm_hour % 12 == 0 ? 12 : u.tm_hour % 12;
        n = snprintf(out, cap,
                     "UTC time is %d:%02d %s on %s, %s %d, %d. No time zone is set on Groky, so this is "
                     "UTC, not the person's local time. Say it is UTC, in a few words.",
                     h12, u.tm_min, u.tm_hour < 12 ? "AM" : "PM", WEEKDAYS[u.tm_wday], MONTHS[u.tm_mon],
                     u.tm_mday, u.tm_year + 1900);
    } else {
        if (!tm_ok(local)) {
            return false;
        }
        char zone[TZ_ABBR_MAX + 8];
        if (abbr_spoken(abbr)) {
            snprintf(zone, sizeof(zone), "%s", abbr);
        } else {
            offset_label(utc_offset, zone, sizeof(zone));
        }
        int h12 = local->tm_hour % 12 == 0 ? 12 : local->tm_hour % 12;
        n = snprintf(out, cap, "Local time is %d:%02d %s %s on %s, %s %d, %d (%s). Say it in a few words.", h12,
                     local->tm_min, local->tm_hour < 12 ? "AM" : "PM", zone, WEEKDAYS[local->tm_wday],
                     MONTHS[local->tm_mon], local->tm_mday, local->tm_year + 1900, name);
    }
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return false;
    }
    return true;
}

int tz_local_string(const struct tm *local, const char *abbr, long utc_offset, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return -1;
    }
    out[0] = '\0';
    if (!tm_ok(local)) {
        return -1;
    }
    char zone[TZ_ABBR_MAX + 8];
    if (abbr_spoken(abbr)) {
        snprintf(zone, sizeof(zone), "%s", abbr);
    } else {
        char off[16];
        tz_offset_string(utc_offset, off, sizeof(off));
        snprintf(zone, sizeof(zone), "UTC%s", utc_offset == 0 ? "" : off);
    }
    int n = snprintf(out, cap, "%04d-%02d-%02d %02d:%02d %s", local->tm_year + 1900, local->tm_mon + 1,
                     local->tm_mday, local->tm_hour, local->tm_min, zone);
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    return n;
}

/* ---- JSON body ------------------------------------------------------------- */

typedef struct {
    const char *p;
    const char *end;
    int depth;
} json_t;

static void ws(json_t *j)
{
    while (j->p < j->end && is_space((unsigned char)*j->p)) {
        j->p++;
    }
}

static int hexval(int c)
{
    if (is_digit(c)) {
        return c - '0';
    }
    c = lower(c);
    return (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
}

/* A JSON string at j->p. Decoded into out when out != NULL; non-ASCII is
 * kept as '?' (never a valid zone). *overflow when it did not fit. */
static bool json_string(json_t *j, char *out, size_t cap, bool *overflow)
{
    size_t n = 0;
    if (overflow != NULL) {
        *overflow = false;
    }
    if (j->p >= j->end || *j->p != '"') {
        return false;
    }
    j->p++;
    while (j->p < j->end) {
        unsigned char c = (unsigned char)*j->p++;
        int ch;
        if (c == '"') {
            if (out != NULL) {
                out[n < cap ? n : cap - 1] = '\0';
            }
            return true;
        }
        if (c < 0x20) {
            return false;
        }
        if (c == '\\') {
            if (j->p >= j->end) {
                return false;
            }
            char e = *j->p++;
            switch (e) {
            case '"': ch = '"'; break;
            case '\\': ch = '\\'; break;
            case '/': ch = '/'; break;
            case 'b': ch = '\b'; break;
            case 'f': ch = '\f'; break;
            case 'n': ch = '\n'; break;
            case 'r': ch = '\r'; break;
            case 't': ch = '\t'; break;
            case 'u': {
                if (j->end - j->p < 4) {
                    return false;
                }
                int v = 0;
                for (int k = 0; k < 4; k++) {
                    int h = hexval((unsigned char)j->p[k]);
                    if (h < 0) {
                        return false;
                    }
                    v = v * 16 + h;
                }
                j->p += 4;
                ch = v < 0x80 ? v : '?';
                if (ch == 0) {
                    ch = '?';
                }
                break;
            }
            default:
                return false;
            }
        } else {
            ch = c < 0x80 ? c : '?';
        }
        if (out != NULL) {
            if (n + 1 < cap) {
                out[n++] = (char)ch;
            } else if (overflow != NULL) {
                *overflow = true;
            }
        }
    }
    return false;
}

static bool json_literal(json_t *j, const char *lit)
{
    size_t n = strlen(lit);
    if ((size_t)(j->end - j->p) < n || memcmp(j->p, lit, n) != 0) {
        return false;
    }
    j->p += n;
    return true;
}

static bool json_skip(json_t *j);

static bool json_skip_container(json_t *j, char close, bool object)
{
    if (++j->depth > 16) {
        return false;
    }
    j->p++;
    ws(j);
    if (j->p < j->end && *j->p == close) {
        j->p++;
        j->depth--;
        return true;
    }
    for (;;) {
        ws(j);
        if (object) {
            if (!json_string(j, NULL, 0, NULL)) {
                return false;
            }
            ws(j);
            if (j->p >= j->end || *j->p++ != ':') {
                return false;
            }
            ws(j);
        }
        if (!json_skip(j)) {
            return false;
        }
        ws(j);
        if (j->p >= j->end) {
            return false;
        }
        char c = *j->p++;
        if (c == close) {
            j->depth--;
            return true;
        }
        if (c != ',') {
            return false;
        }
    }
}

static bool json_skip(json_t *j)
{
    if (j->p >= j->end) {
        return false;
    }
    char c = *j->p;
    if (c == '"') {
        return json_string(j, NULL, 0, NULL);
    }
    if (c == '{') {
        return json_skip_container(j, '}', true);
    }
    if (c == '[') {
        return json_skip_container(j, ']', false);
    }
    if (c == 't') {
        return json_literal(j, "true");
    }
    if (c == 'f') {
        return json_literal(j, "false");
    }
    if (c == 'n') {
        return json_literal(j, "null");
    }
    if (c == '-' || is_digit((unsigned char)c)) {
        const char *start = j->p;
        while (j->p < j->end && (is_digit((unsigned char)*j->p) || *j->p == '-' || *j->p == '+' ||
                                 *j->p == '.' || *j->p == 'e' || *j->p == 'E')) {
            j->p++;
        }
        return j->p > start;
    }
    return false;
}

const char *tz_body_value(const char *body, size_t len, char *value, size_t cap)
{
    if (value == NULL || cap == 0) {
        return "timezone";
    }
    value[0] = '\0';
    if (body == NULL) {
        return "json";
    }
    json_t j = {body, body + len, 0};
    bool found = false;
    bool bad_value = false;
    ws(&j);
    if (j.p >= j.end || *j.p != '{') {
        return "json";
    }
    j.p++;
    ws(&j);
    if (j.p < j.end && *j.p == '}') {
        j.p++;
    } else {
        for (;;) {
            char key[16];
            bool key_long = false;
            ws(&j);
            if (!json_string(&j, key, sizeof(key), &key_long)) {
                return "json";
            }
            ws(&j);
            if (j.p >= j.end || *j.p++ != ':') {
                return "json";
            }
            ws(&j);
            if (!key_long && strcmp(key, "timezone") == 0) {
                found = true;
                bad_value = false;
                if (j.p < j.end && *j.p == '"') {
                    bool overflow = false;
                    if (!json_string(&j, value, cap, &overflow)) {
                        return "json";
                    }
                    bad_value = overflow;
                } else if (j.p < j.end && *j.p == 'n') {
                    if (!json_literal(&j, "null")) {
                        return "json";
                    }
                    value[0] = '\0';
                } else {
                    if (!json_skip(&j)) {
                        return "json";
                    }
                    bad_value = true;
                }
            } else if (!json_skip(&j)) {
                return "json";
            }
            ws(&j);
            if (j.p >= j.end) {
                return "json";
            }
            char c = *j.p++;
            if (c == '}') {
                break;
            }
            if (c != ',') {
                return "json";
            }
        }
    }
    ws(&j);
    if (j.p != j.end) {
        return "json";
    }
    if (!found || bad_value) {
        value[0] = '\0';
        return "timezone";
    }
    return NULL;
}

/* ---- status JSON ------------------------------------------------------------ */

/* Names and POSIX strings hold no quote, backslash or control character
 * (checked on the way in), but escape anyway. */
static int put_str(char *out, size_t cap, size_t *n, const char *s)
{
    if (*n + 1 >= cap) {
        return -1;
    }
    out[(*n)++] = '"';
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        char esc[8];
        int k;
        if (c == '"' || c == '\\') {
            k = snprintf(esc, sizeof(esc), "\\%c", c);
        } else if (c < 0x20) {
            k = snprintf(esc, sizeof(esc), "\\u%04x", c);
        } else {
            esc[0] = (char)c;
            esc[1] = '\0';
            k = 1;
        }
        if (*n + (size_t)k + 1 >= cap) {
            return -1;
        }
        memcpy(out + *n, esc, (size_t)k);
        *n += (size_t)k;
    }
    if (*n + 2 >= cap) {
        return -1;
    }
    out[(*n)++] = '"';
    out[*n] = '\0';
    return 0;
}

static int put_raw(char *out, size_t cap, size_t *n, const char *s)
{
    size_t k = strlen(s);
    if (*n + k + 1 >= cap) {
        return -1;
    }
    memcpy(out + *n, s, k + 1);
    *n += k;
    return 0;
}

int tz_status_json(const char *name, const char *posix, bool set, int64_t utc, const struct tm *local,
                   const char *abbr, long utc_offset, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return -1;
    }
    out[0] = '\0';
    size_t n = 0;
    bool clock_set = utc >= TZ_CLOCK_MIN && tm_ok(local);
    char when[48];
    char off[16];
    bool ok = put_raw(out, cap, &n, "{\"timezone\":") == 0 &&
              (set && name != NULL && name[0] ? put_str(out, cap, &n, name) : put_raw(out, cap, &n, "null")) == 0 &&
              put_raw(out, cap, &n, set ? ",\"set\":true,\"posix\":" : ",\"set\":false,\"posix\":") == 0 &&
              (set && posix != NULL && posix[0] ? put_str(out, cap, &n, posix) : put_raw(out, cap, &n, "null")) == 0 &&
              put_raw(out, cap, &n, clock_set ? ",\"clock_set\":true,\"local_time\":" : ",\"clock_set\":false,\"local_time\":") == 0;
    if (ok && clock_set && tz_local_string(local, abbr, utc_offset, when, sizeof(when)) > 0 &&
        tz_offset_string(utc_offset, off, sizeof(off)) > 0) {
        ok = put_str(out, cap, &n, when) == 0 && put_raw(out, cap, &n, ",\"utc_offset\":") == 0 &&
             put_str(out, cap, &n, off) == 0;
    } else if (ok) {
        ok = put_raw(out, cap, &n, "null,\"utc_offset\":null") == 0;
    }
    ok = ok && put_raw(out, cap, &n, ",\"tzdata\":\"" TZ_TABLE_TZDATA "\"}") == 0;
    if (!ok) {
        out[0] = '\0';
        return -1;
    }
    return (int)n;
}
