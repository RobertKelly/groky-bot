/* Host test for main/tz_setting.c and main/tz_table.c (docs/TIMEZONE.md).
 *
 * gcc -Wall -Werror -Wextra -I main tests/test_tz_setting.c main/tz_setting.c main/tz_table.c
 *
 * The rules are checked with tz_setting's own POSIX evaluator (the same
 * rules newlib applies), so the results do not depend on the host libc.
 * At the end every table entry is cross-checked against glibc reading the
 * same POSIX string, which proves the table strings and the evaluator. */

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "tz_setting.h"
#include "tz_table.h"

static int g_failed;

static void expect(const char *name, int cond)
{
    if (!cond) {
        g_failed++;
        fprintf(stderr, "FAIL %s\n", name);
    }
}

static int contains(const char *hay, const char *needle)
{
    return hay != NULL && strstr(hay, needle) != NULL;
}

/* What tz_setting_esp.c builds get_time from, with tz_posix_local standing
 * in for localtime_r. */
static int answer_for(const char *input, int64_t utc, char *out, size_t cap)
{
    tz_state_t none;
    tz_state_t st;
    memset(&none, 0, sizeof(none));
    if (tz_state_update(&none, input, &st) == TZ_RESOLVE_INVALID) {
        return 0;
    }
    tz_local_t loc;
    if (st.set && !tz_posix_local(st.posix, utc, &loc)) {
        return 0;
    }
    return tz_time_answer(utc, st.set ? &loc.tm : NULL, st.set ? loc.abbr : NULL, st.set ? loc.utc_offset : 0,
                          st.set, st.name, out, cap);
}

#define DEC20_1436Z 1797777360LL /* 2026-12-20 14:36 UTC, a Sunday */
#define JUL04_1336Z 1783172160LL /* 2026-07-04 13:36 UTC */
#define DEC20_0306Z 1797735960LL /* 2026-12-20 03:06 UTC */
#define JAN15_0000Z 1768435200LL
#define JUL15_0000Z 1784073600LL

static void test_table(void)
{
    expect("table has zones", TZ_TABLE_COUNT > 300);
    int sorted = 1;
    int valid = 1;
    int found = 1;
    for (size_t i = 0; i < TZ_TABLE_COUNT; i++) {
        if (i > 0 && strcasecmp(tz_table[i - 1].name, tz_table[i].name) >= 0) {
            sorted = 0;
            fprintf(stderr, "  unsorted at %s\n", tz_table[i].name);
        }
        if (tz_table[i].posix >= TZ_TABLE_POSIX_COUNT || !tz_posix_valid(tz_table_posix[tz_table[i].posix])) {
            valid = 0;
            fprintf(stderr, "  invalid posix for %s\n", tz_table[i].name);
        }
        const char *posix = NULL;
        if (tz_table_lookup(tz_table[i].name, &posix) != tz_table[i].name ||
            posix != tz_table_posix[tz_table[i].posix]) {
            found = 0;
        }
        if (strlen(tz_table[i].name) >= TZ_NAME_MAX) {
            valid = 0;
        }
    }
    expect("table sorted case-insensitively, names unique", sorted);
    expect("every table POSIX string passes tz_posix_valid", valid);
    expect("binary search finds every entry", found);
    expect("tzdata version recorded", strlen(TZ_TABLE_TZDATA) >= 5);
    const char *posix = NULL;
    expect("America/Chicago", tz_table_lookup("America/Chicago", &posix) != NULL &&
                                  strcmp(posix, "CST6CDT,M3.2.0,M11.1.0") == 0);
    expect("Asia/Kolkata", tz_table_lookup("Asia/Kolkata", &posix) != NULL && strcmp(posix, "IST-5:30") == 0);
    expect("UTC", tz_table_lookup("UTC", &posix) != NULL && strcmp(posix, "UTC0") == 0);
    expect("Etc/GMT+5 is UTC-5", tz_table_lookup("Etc/GMT+5", &posix) != NULL && strcmp(posix, "<-05>5") == 0);
    expect("unknown zone", tz_table_lookup("Mars/Olympus_Mons", &posix) == NULL && posix == NULL);
    expect("no posixrules / localtime / Factory", tz_table_lookup("posixrules", NULL) == NULL &&
                                                      tz_table_lookup("localtime", NULL) == NULL &&
                                                      tz_table_lookup("Factory", NULL) == NULL);
    expect("no .tab or leap files", tz_table_lookup("zone.tab", NULL) == NULL &&
                                        tz_table_lookup("leapseconds", NULL) == NULL);
}

static void test_resolve(void)
{
    char name[TZ_NAME_MAX];
    char posix[TZ_POSIX_MAX];
    expect("resolve America/Chicago",
           tz_resolve("America/Chicago", name, posix) == TZ_RESOLVE_ZONE && strcmp(name, "America/Chicago") == 0 &&
               strcmp(posix, "CST6CDT,M3.2.0,M11.1.0") == 0);
    expect("case: america/CHICAGO keeps the canonical spelling",
           tz_resolve("america/CHICAGO", name, posix) == TZ_RESOLVE_ZONE && strcmp(name, "America/Chicago") == 0);
    expect("spaces around are ignored",
           tz_resolve("  Asia/Kolkata\n", name, posix) == TZ_RESOLVE_ZONE && strcmp(name, "Asia/Kolkata") == 0);
    expect("alias US/Central -> Chicago's rules",
           tz_resolve("us/central", name, posix) == TZ_RESOLVE_ZONE && strcmp(name, "US/Central") == 0 &&
               strcmp(posix, "CST6CDT,M3.2.0,M11.1.0") == 0);
    expect("alias UTC", tz_resolve("utc", name, posix) == TZ_RESOLVE_ZONE && strcmp(name, "UTC") == 0 &&
                            strcmp(posix, "UTC0") == 0);
    expect("alias Etc/GMT+5", tz_resolve("Etc/GMT+5", name, posix) == TZ_RESOLVE_ZONE &&
                                  strcmp(posix, "<-05>5") == 0);
    expect("raw POSIX accepted", tz_resolve("CST6CDT,M3.2.0,M11.1.0", name, posix) == TZ_RESOLVE_ZONE ||
                                     tz_resolve("CST6CDT,M3.2.0,M11.1.0", name, posix) == TZ_RESOLVE_POSIX);
    expect("raw POSIX keeps the string as the name",
           tz_resolve("CST6CDT,M3.2.0,M11.1.0", name, posix) == TZ_RESOLVE_POSIX &&
               strcmp(name, "CST6CDT,M3.2.0,M11.1.0") == 0 && strcmp(posix, name) == 0);
    expect("raw UTC0", tz_resolve("UTC0", name, posix) == TZ_RESOLVE_POSIX && strcmp(posix, "UTC0") == 0);
    expect("clear: empty", tz_resolve("", name, posix) == TZ_RESOLVE_CLEAR && name[0] == '\0' && posix[0] == '\0');
    expect("clear: blank", tz_resolve("   ", name, posix) == TZ_RESOLVE_CLEAR);
    expect("clear: unset", tz_resolve("unset", name, posix) == TZ_RESOLVE_CLEAR);
    expect("clear: UNSET", tz_resolve("UNSET", name, posix) == TZ_RESOLVE_CLEAR);
    expect("clear: none", tz_resolve("none", name, posix) == TZ_RESOLVE_CLEAR);
    static const char *const bad[] = {
        "Mars/Olympus_Mons", "America/Chicago; reboot", "America/Chicag", "America//Chicago", "../etc/passwd",
        "posixrules", "localtime", "cst6cdt,m3.2.0,m11.1.0", "CST", "CST6CDT,M3.2.0",
        "CST6CDT,M3.2.0,M11.1.0,", "\x01\x02garbage", "America/Chicago\x7f", "12345",
        "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        strcpy(name, "x");
        strcpy(posix, "x");
        int r = tz_resolve(bad[i], name, posix);
        if (r != TZ_RESOLVE_INVALID || name[0] != '\0' || posix[0] != '\0') {
            fprintf(stderr, "  accepted: %s\n", bad[i]);
            expect("invalid input rejected", 0);
        }
    }
    expect("NULL input rejected", tz_resolve(NULL, name, posix) == TZ_RESOLVE_INVALID);
    char longname[200];
    memset(longname, 'A', sizeof(longname) - 1);
    longname[sizeof(longname) - 1] = '\0';
    memcpy(longname, "America/", 8);
    expect("over-long input rejected", tz_resolve(longname, name, posix) == TZ_RESOLVE_INVALID);
}

static void test_state(void)
{
    tz_state_t cur;
    tz_state_t next;
    memset(&cur, 0, sizeof(cur));
    expect("set Chicago", tz_state_update(&cur, "America/Chicago", &next) == TZ_RESOLVE_ZONE && next.set &&
                              strcmp(next.name, "America/Chicago") == 0);
    cur = next;
    tz_state_t before = cur;
    static const char *const bad[] = {"Not/A_Zone", "garbage!!", "CST6CDT,M3.2.0,M11.1.0/-1",
                                      "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        memset(&next, 0x5a, sizeof(next));
        expect("invalid leaves the stored zone unchanged",
               tz_state_update(&cur, bad[i], &next) == TZ_RESOLVE_INVALID &&
                   memcmp(&next, &before, sizeof(next)) == 0);
    }
    expect("unset clears", tz_state_update(&cur, "unset", &next) == TZ_RESOLVE_CLEAR && !next.set &&
                               next.name[0] == '\0' && next.posix[0] == '\0');
    expect("empty clears", tz_state_update(&cur, "", &next) == TZ_RESOLVE_CLEAR && !next.set);

    tz_state_t boot;
    tz_state_load(NULL, &boot);
    expect("boot with no key: unset", !boot.set && boot.name[0] == '\0');
    tz_state_load("America/Chicago", &boot);
    expect("boot with a saved zone applies it", boot.set && strcmp(boot.posix, "CST6CDT,M3.2.0,M11.1.0") == 0);
    tz_state_load("UTC0", &boot);
    expect("boot with a saved POSIX string", boot.set && strcmp(boot.posix, "UTC0") == 0);
    tz_state_load("Gone/Zone", &boot);
    expect("boot with a name that no longer resolves: unset", !boot.set && boot.posix[0] == '\0');
}

static void test_posix(void)
{
    static const char *const good[] = {
        "UTC0", "GMT0", "CST6CDT,M3.2.0,M11.1.0", "<+0530>-5:30", "IST-5:30", "<-03>3",
        "AEST-10AEDT,M10.1.0,M4.1.0/3", "IST-2IDT,M3.4.4/26,M10.5.0", "EST5EDT4,J60/2,J300/2",
        "EST5EDT,59,300", "NZST-12NZDT,M9.5.0,M4.1.0/3", "<+1245>-12:45<+1345>,M9.5.0/2:45,M4.1.0/3:45",
        "ABCDEFGHIJ0", "XXX+12:30:15", "CET-1CEST,M3.5.0,M10.5.0/3", "<-00>0",
    };
    for (size_t i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
        if (!tz_posix_valid(good[i])) {
            fprintf(stderr, "  rejected: %s\n", good[i]);
            expect("valid POSIX accepted", 0);
        }
    }
    static const char *const bad[] = {
        "", "UTC", "CS6", "ABCDEFGHIJK0", "CST25", "CST6:60", "CST6CDT", "CST6CDT,M3.2.0",
        "CST6CDT,M13.2.0,M11.1.0", "CST6CDT,M3.6.0,M11.1.0", "CST6CDT,M3.2.7,M11.1.0", "CST6CDT,M0.2.0,M11.1.0",
        "CST6CDT,M3.2.0,M11.1.0x", "CST6CDT,M3.2.0,M11.1.0/-1", "CST6CDT,M3.2.0,M11.1.0/168",
        "CST6CDT,J0,J300", "CST6CDT,J366,J300", "CST6CDT,366,300", "<AB>5", "<ABC5", "<A_C>5", "CST6 ",
        " CST6", "C5T6", "CST6CDT;M3.2.0,M11.1.0", "CST+-6", "CST6CDT,M3.2.0,M11.1.0,M1.1.0",
        "CST06000", ":America/Chicago", "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA0",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        if (tz_posix_valid(bad[i])) {
            fprintf(stderr, "  accepted: %s\n", bad[i]);
            expect("bad POSIX rejected", 0);
        }
    }
    expect("NULL POSIX rejected", !tz_posix_valid(NULL));
}

static void test_answers(void)
{
    char out[TZ_ANSWER_MAX];
    expect("Chicago in December: 8:36 AM CST",
           answer_for("America/Chicago", DEC20_1436Z, out, sizeof(out)) &&
               strcmp(out, "Local time is 8:36 AM CST on Sunday, December 20, 2026 (America/Chicago). "
                           "Say it in a few words.") == 0);
    expect("Chicago in July: 8:36 AM CDT (DST)",
           answer_for("America/Chicago", JUL04_1336Z, out, sizeof(out)) &&
               strcmp(out, "Local time is 8:36 AM CDT on Saturday, July 4, 2026 (America/Chicago). "
                           "Say it in a few words.") == 0);
    expect("alias answers with the alias name and Chicago time",
           answer_for("US/Central", DEC20_1436Z, out, sizeof(out)) &&
               contains(out, "8:36 AM CST") && contains(out, "(US/Central)"));
    expect("raw POSIX string answers like the zone",
           answer_for("CST6CDT,M3.2.0,M11.1.0", DEC20_1436Z, out, sizeof(out)) && contains(out, "8:36 AM CST"));
    expect("half-hour zone: Asia/Kolkata 8:36 AM IST",
           answer_for("Asia/Kolkata", DEC20_0306Z, out, sizeof(out)) &&
               strcmp(out, "Local time is 8:36 AM IST on Sunday, December 20, 2026 (Asia/Kolkata). "
                           "Say it in a few words.") == 0);
    /* Southern hemisphere: DST in January, standard time in July. */
    tz_local_t loc;
    const char *syd = NULL;
    tz_table_lookup("Australia/Sydney", &syd);
    expect("Sydney January is AEDT +11", syd != NULL && tz_posix_local(syd, JAN15_0000Z, &loc) &&
                                             strcmp(loc.abbr, "AEDT") == 0 && loc.utc_offset == 11 * 3600 &&
                                             loc.tm.tm_isdst == 1 && loc.tm.tm_hour == 11);
    expect("Sydney July is AEST +10", syd != NULL && tz_posix_local(syd, JUL15_0000Z, &loc) &&
                                          strcmp(loc.abbr, "AEST") == 0 && loc.utc_offset == 10 * 3600 &&
                                          loc.tm.tm_isdst == 0 && loc.tm.tm_hour == 10);
    expect("Sydney answer in January",
           answer_for("Australia/Sydney", JAN15_0000Z, out, sizeof(out)) &&
               contains(out, "Local time is 11:00 AM AEDT on Thursday, January 15, 2026 (Australia/Sydney)"));
    /* Chicago transitions: 2026-03-08 08:00Z and 2026-11-01 07:00Z. */
    const char *chi = NULL;
    tz_table_lookup("America/Chicago", &chi);
    expect("1 s before spring forward is CST", tz_posix_local(chi, 1772956800LL - 1, &loc) && !loc.tm.tm_isdst &&
                                                   loc.tm.tm_hour == 1 && loc.tm.tm_min == 59);
    expect("spring forward to 3:00 CDT", tz_posix_local(chi, 1772956800LL, &loc) && loc.tm.tm_isdst &&
                                             loc.tm.tm_hour == 3 && loc.tm.tm_min == 0);
    expect("fall back to 1:00 CST", tz_posix_local(chi, 1793516400LL, &loc) && !loc.tm.tm_isdst &&
                                        loc.tm.tm_hour == 1);
    expect("1 s before fall back is CDT 1:59", tz_posix_local(chi, 1793516400LL - 1, &loc) && loc.tm.tm_isdst &&
                                                   loc.tm.tm_hour == 1 && loc.tm.tm_min == 59);
    expect("numeric abbreviation spoken as UTC offset",
           answer_for("Etc/GMT+5", DEC20_1436Z, out, sizeof(out)) &&
               strcmp(out, "Local time is 9:36 AM UTC-5 on Sunday, December 20, 2026 (Etc/GMT+5). "
                           "Say it in a few words.") == 0);
    expect("numeric half-hour offset",
           answer_for("<+0530>-5:30", DEC20_0306Z, out, sizeof(out)) && contains(out, "8:36 AM UTC+5:30"));
    expect("midnight and noon are 12",
           answer_for("UTC", 1797724800LL, out, sizeof(out)) && contains(out, "12:00 AM UTC") &&
               answer_for("UTC", 1797768000LL, out, sizeof(out)) && contains(out, "12:00 PM UTC"));

    /* Unset: UTC, said plainly. */
    expect("unset says UTC and that no zone is set",
           answer_for("unset", DEC20_1436Z, out, sizeof(out)) &&
               strncmp(out, "UTC time is 2:36 PM on Sunday, December 20, 2026. ", 50) == 0 &&
               contains(out, "No time zone is set") && contains(out, "not the person's local time") &&
               !contains(out, "Local time is") && !contains(out, "Current Time"));
    struct tm junk;
    memset(&junk, 0, sizeof(junk));
    expect("unset ignores the local tm",
           tz_time_answer(DEC20_1436Z, &junk, "CST", -21600, false, "America/Chicago", out, sizeof(out)) &&
               strncmp(out, "UTC time is 2:36 PM", 19) == 0);

    /* Clock not set yet (before SNTP the clock reads 1970). */
    strcpy(out, "x");
    expect("clock not set: no answer (set)", !answer_for("America/Chicago", 1000, out, sizeof(out)) && out[0] == '\0');
    strcpy(out, "x");
    expect("clock not set: no answer (unset)", !answer_for("", 1699999999LL, out, sizeof(out)) && out[0] == '\0');
    expect("short buffer", !answer_for("America/Chicago", DEC20_1436Z, out, 30) && out[0] == '\0');
    expect("NULL out", !tz_time_answer(DEC20_1436Z, NULL, NULL, 0, false, NULL, NULL, 10));
    expect("set with NULL tm", !tz_time_answer(DEC20_1436Z, NULL, "CST", 0, true, "America/Chicago", out,
                                               sizeof(out)));

    /* The longest name and a long raw POSIX string still fit clock[200]. */
    size_t longest = 0;
    const char *lname = NULL;
    for (size_t i = 0; i < TZ_TABLE_COUNT; i++) {
        if (strlen(tz_table[i].name) > longest) {
            longest = strlen(tz_table[i].name);
            lname = tz_table[i].name;
        }
    }
    expect("longest zone name fits the answer", answer_for(lname, 1790771760LL /* a Wednesday in September */, out,
                                                           sizeof(out)));
    expect("long raw POSIX fits the answer",
           answer_for("<+1245>-12:45<+1345>,M9.5.0/2:45,M4.1.0/3:45", 1790771760LL, out, sizeof(out)));
    expect("unset answer fits", answer_for("", 1790771760LL, out, sizeof(out)));
}

static void test_body(void)
{
    char v[TZ_NAME_MAX];
    const char *b;
#define BODY(s) (b = (s), tz_body_value(b, strlen(b), v, sizeof(v)))
    expect("body: name", BODY("{\"timezone\":\"America/Chicago\"}") == NULL && strcmp(v, "America/Chicago") == 0);
    expect("body: spaces and other members",
           BODY(" {\n \"x\": [1, {\"a\": null}], \"timezone\" : \"Asia/Kolkata\" , \"y\":-1.5e3 } ") == NULL &&
               strcmp(v, "Asia/Kolkata") == 0);
    expect("body: escapes", BODY("{\"timezone\":\"America\\/Chi\\u0063ago\"}") == NULL &&
                                strcmp(v, "America/Chicago") == 0);
    expect("body: null clears", BODY("{\"timezone\":null}") == NULL && v[0] == '\0');
    expect("body: empty string clears", BODY("{\"timezone\":\"\"}") == NULL && v[0] == '\0');
    expect("body: last of repeated wins", BODY("{\"timezone\":\"UTC\",\"timezone\":\"Asia/Kolkata\"}") == NULL &&
                                              strcmp(v, "Asia/Kolkata") == 0);
    expect("body: missing", BODY("{\"tz\":\"UTC\"}") != NULL && strcmp(b = BODY("{}"), "timezone") == 0);
    expect("body: number", strcmp(BODY("{\"timezone\":5}"), "timezone") == 0 && v[0] == '\0');
    expect("body: object", strcmp(BODY("{\"timezone\":{}}"), "timezone") == 0);
    expect("body: too long", strcmp(BODY("{\"timezone\":\"AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
                                         "AAAAAAAAAAAAAAAAAAAAAAAAAAAA\"}"),
                                    "timezone") == 0 &&
                                 v[0] == '\0');
    static const char *const bad[] = {
        "", "   ", "\"America/Chicago\"", "[\"America/Chicago\"]", "{\"timezone\":\"UTC\"", "{\"timezone\" \"UTC\"}",
        "{\"timezone\":\"UTC\"} x", "{\"timezone\":\"UTC\",}", "{timezone:\"UTC\"}", "{\"timezone\":\"U\nTC\"}",
        "{\"timezone\":\"\\x\"}", "{\"timezone\":\"\\u00\"}", "{\"timezone\":nul}", "null", "{\"a\":[[[[[[[[[[[[[[[[[[1]]]]]]]]]]]]]]]]]]}",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        const char *err = tz_body_value(bad[i], strlen(bad[i]), v, sizeof(v));
        if (err == NULL || strcmp(err, "json") != 0) {
            fprintf(stderr, "  body accepted: %s (%s)\n", bad[i], err ? err : "ok");
            expect("bad JSON body rejected as json", 0);
        }
    }
    expect("body: length bounds the parse", tz_body_value("{\"timezone\":\"UTC\"}xx", 18, v, sizeof(v)) == NULL &&
                                                strcmp(v, "UTC") == 0);
    expect("body: NULL", strcmp(tz_body_value(NULL, 0, v, sizeof(v)), "json") == 0);
    /* A non-ASCII value is kept as '?' and then fails resolve. */
    expect("body: non-ASCII becomes ?", BODY("{\"timezone\":\"Am\xc3\xa9rica\"}") == NULL &&
                                            strchr(v, '?') != NULL);
    char name[TZ_NAME_MAX];
    char posix[TZ_POSIX_MAX];
    expect("non-ASCII never resolves", tz_resolve(v, name, posix) == TZ_RESOLVE_INVALID);
#undef BODY
}

static void test_status(void)
{
    char out[400];
    tz_local_t loc;
    tz_posix_local("CST6CDT,M3.2.0,M11.1.0", DEC20_1436Z, &loc);
    int n = tz_status_json("America/Chicago", "CST6CDT,M3.2.0,M11.1.0", true, DEC20_1436Z, &loc.tm, loc.abbr,
                           loc.utc_offset, out, sizeof(out));
    expect("status set",
           n > 0 && strcmp(out, "{\"timezone\":\"America/Chicago\",\"set\":true,\"posix\":\"CST6CDT,M3.2.0,M11.1.0\","
                                "\"clock_set\":true,\"local_time\":\"2026-12-20 08:36 CST\",\"utc_offset\":\"-06:00\","
                                "\"tzdata\":\"" TZ_TABLE_TZDATA "\"}") == 0);
    if (n <= 0 || !contains(out, "08:36 CST")) {
        fprintf(stderr, "  got: %s\n", out);
    }
    tz_local_t utc;
    tz_posix_local("UTC0", DEC20_1436Z, &utc);
    n = tz_status_json("", "", false, DEC20_1436Z, &utc.tm, "UTC", 0, out, sizeof(out));
    expect("status unset", n > 0 && contains(out, "\"timezone\":null,\"set\":false,\"posix\":null") &&
                               contains(out, "\"local_time\":\"2026-12-20 14:36 UTC\"") &&
                               contains(out, "\"utc_offset\":\"+00:00\""));
    n = tz_status_json("America/Chicago", "CST6CDT,M3.2.0,M11.1.0", true, 1000, &loc.tm, "CST", -21600, out,
                       sizeof(out));
    expect("status clock not set", n > 0 && contains(out, "\"clock_set\":false,\"local_time\":null,\"utc_offset\":null"));
    tz_posix_local("<-03>3", DEC20_1436Z, &loc);
    n = tz_status_json("America/Sao_Paulo", "<-03>3", true, DEC20_1436Z, &loc.tm, loc.abbr, loc.utc_offset, out,
                       sizeof(out));
    expect("status numeric abbr", n > 0 && contains(out, "\"local_time\":\"2026-12-20 11:36 UTC-03:00\""));
    expect("status small buffer", tz_status_json("America/Chicago", "CST6", true, DEC20_1436Z, &loc.tm, "CST", 0,
                                                  out, 40) == -1 &&
                                      out[0] == '\0');
}

/* Every table string, read by glibc and by tz_posix_local, gives the same
 * local time, offset, DST flag and abbreviation through 2026-2028 (every 3
 * hours, plus one second either side of each hour mark). */
static void test_glibc_cross_check(void)
{
    int mismatches = 0;
    for (size_t p = 0; p < TZ_TABLE_POSIX_COUNT; p++) {
        const char *posix = tz_table_posix[p];
        setenv("TZ", posix, 1);
        tzset();
        for (int64_t t = 1767225600LL; t < 1861920000LL && mismatches < 10; t += 3 * 3600 + 1) {
            for (int d = -1; d <= 1; d++) {
                time_t tt = (time_t)(t + d);
                struct tm g;
                tz_local_t m;
                if (localtime_r(&tt, &g) == NULL || !tz_posix_local(posix, t + d, &m)) {
                    mismatches++;
                    continue;
                }
                if (g.tm_year != m.tm.tm_year || g.tm_mon != m.tm.tm_mon || g.tm_mday != m.tm.tm_mday ||
                    g.tm_hour != m.tm.tm_hour || g.tm_min != m.tm.tm_min || g.tm_sec != m.tm.tm_sec ||
                    g.tm_wday != m.tm.tm_wday || g.tm_yday != m.tm.tm_yday || (g.tm_isdst > 0) != m.tm.tm_isdst ||
                    g.tm_gmtoff != m.utc_offset || strcmp(g.tm_zone, m.abbr) != 0 ||
                    tz_tm_offset(&m.tm, t + d) != m.utc_offset) {
                    if (mismatches++ < 5) {
                        fprintf(stderr, "  %s at %lld: glibc %02d:%02d %s %ld, ours %02d:%02d %s %ld\n", posix,
                                (long long)(t + d), g.tm_hour, g.tm_min, g.tm_zone, (long)g.tm_gmtoff, m.tm.tm_hour,
                                m.tm.tm_min, m.abbr, m.utc_offset);
                    }
                }
            }
        }
    }
    unsetenv("TZ");
    tzset();
    expect("tz_posix_local matches glibc for every table string", mismatches == 0);
}

int main(void)
{
    test_table();
    test_resolve();
    test_state();
    test_posix();
    test_answers();
    test_body();
    test_status();
    test_glibc_cross_check();
    if (g_failed) {
        fprintf(stderr, "test_tz_setting: %d failed\n", g_failed);
        return 1;
    }
    printf("test_tz_setting: all passed (%d zones, tzdata %s)\n", TZ_TABLE_COUNT, TZ_TABLE_TZDATA);
    return 0;
}
