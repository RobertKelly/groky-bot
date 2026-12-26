/* mkdtemp */
#define _DEFAULT_SOURCE
/* Host test for main/local_notes.c (local mode: notes kept on Groky).
 * The rules and answers keep the original note shapes: text cleaning,
 * the notes list and the /v1/notes answers.
 * gcc -Wall -Werror -Wextra -I main tests/test_local_notes.c main/local_notes.c */
#include "local_notes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <unistd.h>

static int g_fail;
static int g_checks;

#define CHECK(cond)                                                         \
    do {                                                                    \
        g_checks++;                                                         \
        if (!(cond)) {                                                      \
            fprintf(stderr, "%s:%d: FAIL %s\n", __FILE__, __LINE__, #cond); \
            g_fail++;                                                       \
        }                                                                   \
    } while (0)

static void cleaned_is(const char *in, const char *want)
{
    char out[LOCAL_NOTE_TEXT_BYTES + 64];
    int n = local_note_clean(in, out, sizeof(out));
    g_checks++;
    if (n < 0 || strcmp(out, want) != 0 || n != (int)strlen(want)) {
        fprintf(stderr, "clean mismatch: got '%s' want '%s'\n", n < 0 ? "<err>" : out, want);
        g_fail++;
    }
}

static void test_clean(void)
{
    cleaned_is("buy milk", "buy milk");
    cleaned_is("  buy milk \n", "buy milk");
    cleaned_is("line one\nline\ttwo\r", "line one line two");
    cleaned_is("a\x01" "b\x7f" "c" "\x0b", "abc");
    cleaned_is("", "");
    cleaned_is("   ", "");
    cleaned_is(NULL, "");
    cleaned_is("\xc2\xa0 pad \xe3\x80\x80", "pad");
    cleaned_is("caf\xc3\xa9", "caf\xc3\xa9");
    /* 1000 code points kept, the rest dropped; a cut never splits UTF-8. */
    char big[1200 * 2 + 1];
    for (int i = 0; i < 1200; i++) {
        memcpy(big + i * 2, "\xc3\xa9", 2);
    }
    big[2400] = '\0';
    char out[LOCAL_NOTE_TEXT_BYTES];
    int n = local_note_clean(big, out, sizeof(out));
    CHECK(n == 2000);
    /* 1001 letters then nothing: 1000 kept. */
    char asc[1100];
    memset(asc, 'x', 1099);
    asc[1099] = '\0';
    CHECK(local_note_clean(asc, out, sizeof(out)) == 1000);
    /* Clip lands on a space: stripped again. */
    memset(asc, 'y', 999);
    asc[999] = ' ';
    CHECK(local_note_clean(asc, out, sizeof(out)) == 999);
    /* Too small an output is an error, not a truncation. */
    char tiny[4];
    CHECK(local_note_clean("hello", tiny, sizeof(tiny)) == -1 && tiny[0] == '\0');
}

static void test_ids(void)
{
    char id[LOCAL_NOTE_ID_MAX];
    local_note_id(0xABCDEF012345ULL, id);
    CHECK(strcmp(id, "note-abcdef012345") == 0);
    local_note_id(0xFF00000000000001ULL, id);
    CHECK(strcmp(id, "note-000000000001") == 0);
    CHECK(local_note_id_ok("note-0123456789ab"));
    CHECK(!local_note_id_ok("note-0123456789AB"));
    CHECK(!local_note_id_ok("note-0123"));
    CHECK(!local_note_id_ok("timer-0123456789ab"));
    CHECK(!local_note_id_ok(NULL));
}

static void test_add_list_remove(void)
{
    local_notes_t s;
    local_notes_init(&s);
    char out[16384];
    const local_note_t *a = NULL;
    CHECK(local_notes_list_json(&s, out, sizeof(out)) > 0);
    CHECK(strcmp(out, "{\"ok\":true,\"notes\":[],\"function_call_output\":\"There are no notes. Say so in a few words.\"}") == 0);

    CHECK(local_notes_add(&s, "  buy milk ", 1766000000, 1, &a) == LOCAL_NOTE_OK && a != NULL);
    CHECK(strcmp(a->id, "note-000000000001") == 0 && strcmp(a->text, "buy milk") == 0);
    CHECK(local_notes_add_json(a, out, sizeof(out)) > 0);
    CHECK(strcmp(out, "{\"ok\":true,\"note\":{\"id\":\"note-000000000001\",\"text\":\"buy milk\",\"created_at\":1766000000},"
                      "\"function_call_output\":\"Noted. Confirm in a few words.\"}") == 0);

    /* Blank and missing text are refused, and nothing is stored. */
    CHECK(local_notes_add(&s, "   \n", 1, 2, &a) == LOCAL_NOTE_EMPTY && a == NULL);
    CHECK(local_notes_add(&s, NULL, 1, 2, &a) == LOCAL_NOTE_EMPTY);
    CHECK(s.count == 1);

    /* Same random value again: a new id, not a duplicate. */
    CHECK(local_notes_add(&s, "call \"Sam\" \\ back", 1766000100, 1, &a) == LOCAL_NOTE_OK);
    CHECK(strcmp(a->id, "note-000000000002") == 0);
    CHECK(local_notes_add(&s, "third", 1766000200, 3, &a) == LOCAL_NOTE_OK);

    CHECK(local_notes_list_json(&s, out, sizeof(out)) > 0);
    CHECK(strcmp(out, "{\"ok\":true,\"notes\":["
                      "{\"id\":\"note-000000000001\",\"text\":\"buy milk\",\"created_at\":1766000000},"
                      "{\"id\":\"note-000000000002\",\"text\":\"call \\\"Sam\\\" \\\\ back\",\"created_at\":1766000100},"
                      "{\"id\":\"note-000000000003\",\"text\":\"third\",\"created_at\":1766000200}],"
                      "\"function_call_output\":\"Read these notes aloud, briefly: buy milk | call \\\"Sam\\\" \\\\ back | third\"}") == 0);

    CHECK(local_notes_remove(&s, "note-000000000002"));
    CHECK(!local_notes_remove(&s, "note-000000000002"));
    CHECK(!local_notes_remove(&s, NULL));
    CHECK(s.count == 2 && strcmp(s.items[1].text, "third") == 0);
    CHECK(local_notes_delete_json("note-000000000002", out, sizeof(out)) > 0);
    CHECK(strcmp(out, "{\"ok\":true,\"id\":\"note-000000000002\"}") == 0);

    /* Small buffers fail cleanly. */
    char small[10];
    CHECK(local_notes_list_json(&s, small, sizeof(small)) == -1 && small[0] == '\0');
    CHECK(local_notes_add_json(NULL, out, sizeof(out)) == -1);
    local_notes_free(&s);
    CHECK(s.count == 0);
}

static void test_caps(void)
{
    local_notes_t s;
    local_notes_init(&s);
    for (int i = 0; i < LOCAL_NOTES_MAX + 5; i++) {
        char t[32];
        snprintf(t, sizeof(t), "n%d", i);
        CHECK(local_notes_add(&s, t, i, (uint64_t)(1000 + i), NULL) == LOCAL_NOTE_OK);
    }
    /* 205 added: the oldest five are gone, 200 kept, oldest first. */
    CHECK(s.count == LOCAL_NOTES_MAX);
    CHECK(strcmp(s.items[0].text, "n5") == 0);
    CHECK(strcmp(s.items[LOCAL_NOTES_MAX - 1].text, "n204") == 0);

    /* Only the newest ten are read aloud. */
    char spoken[4096];
    CHECK(local_notes_read_spoken(&s, spoken, sizeof(spoken)) > 0);
    CHECK(strcmp(spoken, "Read these notes aloud, briefly: n195 | n196 | n197 | n198 | n199 | n200 | n201 | n202 | n203 | n204") == 0);

    /* Import refuses to grow past the cap, and refuses bad or duplicate ids. */
    CHECK(local_notes_append(&s, "note-aaaaaaaaaaaa", "x", 1) == LOCAL_NOTE_FULL);
    CHECK(local_notes_remove(&s, s.items[0].id));
    CHECK(local_notes_append(&s, "note-aaaaaaaaaaaa", "x", 1) == LOCAL_NOTE_OK);
    CHECK(local_notes_append(&s, "note-aaaaaaaaaaaa", "y", 1) == LOCAL_NOTE_EMPTY);
    CHECK(local_notes_append(&s, "bad", "y", 1) == LOCAL_NOTE_EMPTY);
    CHECK(local_notes_append(&s, "note-bbbbbbbbbbbb", "  ", 1) == LOCAL_NOTE_EMPTY);
    CHECK(s.count == LOCAL_NOTES_MAX);
    local_notes_free(&s);
}

static void test_file(void)
{
    local_notes_t s, t;
    local_notes_init(&s);
    local_notes_init(&t);
    static uint8_t buf[LOCAL_NOTES_FILE_MAX];

    /* Empty store round trip. */
    size_t n = local_notes_encode(&s, buf, sizeof(buf));
    CHECK(n == 10);
    CHECK(local_notes_decode(&t, buf, n) && t.count == 0);

    CHECK(local_notes_add(&s, "buy milk", 1766000000, 1, NULL) == LOCAL_NOTE_OK);
    CHECK(local_notes_add(&s, "caf\xc3\xa9 \"quoted\"", -5, 2, NULL) == LOCAL_NOTE_OK);
    for (int i = 0; i < LOCAL_NOTES_MAX; i++) {
        char txt[64];
        memset(txt, 'z', 60);
        txt[60] = '\0';
        (void)local_notes_add(&s, txt, i, (uint64_t)(500 + i), NULL);
    }
    CHECK(s.count == LOCAL_NOTES_MAX);
    n = local_notes_encode(&s, buf, sizeof(buf));
    CHECK(n > 0 && n <= LOCAL_NOTES_FILE_MAX);
    CHECK(local_notes_decode(&t, buf, n));
    CHECK(t.count == s.count);
    bool same = t.count == s.count;
    for (size_t i = 0; same && i < s.count; i++) {
        same = strcmp(t.items[i].id, s.items[i].id) == 0 && strcmp(t.items[i].text, s.items[i].text) == 0 &&
               t.items[i].created_at == s.items[i].created_at;
    }
    CHECK(same);

    /* Too small an output buffer. */
    CHECK(local_notes_encode(&s, buf, 12) == 0);
    n = local_notes_encode(&s, buf, sizeof(buf));

    /* A flipped byte, a truncation, trailing junk, a bad magic: refused, store left empty. */
    buf[20] ^= 0x01;
    CHECK(!local_notes_decode(&t, buf, n) && t.count == 0);
    buf[20] ^= 0x01;
    CHECK(local_notes_decode(&t, buf, n));
    CHECK(!local_notes_decode(&t, buf, n - 1) && t.count == 0);
    CHECK(!local_notes_decode(&t, buf, 3));
    CHECK(!local_notes_decode(&t, NULL, 0));
    uint8_t bad[10] = {'X', 'N', '0', '1', 0, 0, 0, 0, 0, 0};
    CHECK(!local_notes_decode(&t, bad, sizeof(bad)));
    local_notes_free(&s);
    local_notes_free(&t);
}

/* ---- routing, POST bodies, tailnet routes, files --------------------- */

static void test_voice_call(void)
{
    CHECK(local_notes_voice_call(false, false, "/v1/notes") == LOCAL_NOTES_CALL_NONE);
    CHECK(local_notes_voice_call(false, true, "/v1/notes") == LOCAL_NOTES_CALL_NONE);
    CHECK(local_notes_voice_call(true, false, "/v1/notes") == LOCAL_NOTES_CALL_ADD);
    CHECK(local_notes_voice_call(true, true, "/v1/notes") == LOCAL_NOTES_CALL_LIST);
    /* Other planned tools are not note calls, even with the switch on. */
    const char *others[] = {"/v1/reminders", "/v1/bots", "/v1/bots/status", "/v1/briefings/latest",
                            "/v1/output", "/v1/notes/", "/v1/notes/note-000000000001", "/v1/notes?x=1", ""};
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        CHECK(local_notes_voice_call(true, false, others[i]) == LOCAL_NOTES_CALL_NONE);
        CHECK(local_notes_voice_call(true, true, others[i]) == LOCAL_NOTES_CALL_NONE);
    }
    CHECK(local_notes_voice_call(true, true, NULL) == LOCAL_NOTES_CALL_NONE);
}

static void body_is(const char *body, int want_rc, const char *want_text)
{
    char *t = (char *)0x1;
    int rc = local_notes_body_text(body, body != NULL ? strlen(body) : 0, &t);
    g_checks++;
    bool ok = rc == want_rc && (want_text == NULL ? t == NULL : (t != NULL && strcmp(t, want_text) == 0));
    if (!ok) {
        fprintf(stderr, "body '%s': rc %d text '%s', want rc %d text '%s'\n", body ? body : "(null)", rc,
                t ? t : "(null)", want_rc, want_text ? want_text : "(null)");
        g_fail++;
    }
    free(t);
}

static void test_body(void)
{
    body_is("{\"text\":\"buy milk\"}", 0, "buy milk");
    body_is("  { \"text\" : \"a\\nb\\\"c\" , \"x\" : [1, {\"text\": \"no\"}] }  ", 0, "a\nb\"c");
    body_is("{\"text\":\"\\u00e9\\ud83d\\ude00\\/\\\\\"}", 0, "\xc3\xa9\xf0\x9f\x98\x80/\\");
    body_is("{\"t\\u0065xt\":\"escaped key\"}", 0, "escaped key");
    body_is("{\"text\":\"first\",\"text\":\"second\"}", 0, "second");
    body_is("{\"text\":\"a\",\"text\":3}", 0, NULL);
    body_is("{\"text\":5}", 0, NULL);
    body_is("{\"text\":null}", 0, NULL);
    body_is("{}", 0, NULL);
    body_is("{\"other\":\"x\"}", 0, NULL);
    body_is("{\"a\":{\"b\":[true,false,null,-1.5e3,\"s\"]}}", 0, NULL);
    /* Not a JSON object: 400 {"error":"body"}. */
    body_is("", 400, NULL);
    body_is("null", 400, NULL);
    body_is("[]", 400, NULL);
    body_is("\"text\"", 400, NULL);
    body_is("{bad}", 400, NULL);
    body_is("{\"text\":\"x\",}", 400, NULL);
    body_is("{\"text\":\"x\"} junk", 400, NULL);
    body_is("{\"text\":\"unterminated}", 400, NULL);
    body_is("{\"text\":\"\\q\"}", 400, NULL);
    body_is("{\"a\":01}", 400, NULL);
    body_is(NULL, 400, NULL);
}

static void route_is(const char *method, const char *uri, local_notes_http_t want, const char *want_id)
{
    char id[64];
    local_notes_http_t got = local_notes_http_route(method, uri, id, sizeof(id));
    g_checks++;
    if (got != want || strcmp(id, want_id) != 0) {
        fprintf(stderr, "route %s %s: %d '%s', want %d '%s'\n", method, uri, got, id, want, want_id);
        g_fail++;
    }
}

static void test_routes(void)
{
    route_is("GET", "/v1/local/notes", LOCAL_NOTES_HTTP_LIST, "");
    route_is("GET", "/v1/local/notes?limit=5", LOCAL_NOTES_HTTP_LIST, "");
    route_is("POST", "/v1/local/notes", LOCAL_NOTES_HTTP_ADD, "");
    route_is("DELETE", "/v1/local/notes/note-0123456789ab", LOCAL_NOTES_HTTP_DELETE, "note-0123456789ab");
    route_is("DELETE", "/v1/local/notes/note-0123456789ab?x=1", LOCAL_NOTES_HTTP_DELETE, "note-0123456789ab");
    route_is("DELETE", "/v1/local/notes/a%2Db", LOCAL_NOTES_HTTP_DELETE, "a-b");
    /* Not routed: migration import, delete without id, deeper paths, others. */
    route_is("PUT", "/v1/local/notes", LOCAL_NOTES_HTTP_NONE, "");
    route_is("DELETE", "/v1/local/notes", LOCAL_NOTES_HTTP_NONE, "");
    route_is("DELETE", "/v1/local/notes/", LOCAL_NOTES_HTTP_NONE, "");
    route_is("DELETE", "/v1/local/notes/a/b", LOCAL_NOTES_HTTP_NONE, "");
    route_is("GET", "/v1/local/notes/note-0123456789ab", LOCAL_NOTES_HTTP_NONE, "");
    route_is("GET", "/v1/local", LOCAL_NOTES_HTTP_NONE, "");
    route_is("GET", "/v1/local/notesx", LOCAL_NOTES_HTTP_NONE, "");
    route_is("GET", "/v1/notes", LOCAL_NOTES_HTTP_NONE, "");
}

static void rm_all(const char *dir)
{
    char p[128];
    const char *names[] = {"notes.bin", "notes.bak", "notes.tmp"};
    for (int i = 0; i < 3; i++) {
        snprintf(p, sizeof(p), "%s/%s", dir, names[i]);
        remove(p);
    }
}

static bool exists(const char *dir, const char *name)
{
    char p[128];
    snprintf(p, sizeof(p), "%s/%s", dir, name);
    FILE *f = fopen(p, "rb");
    if (f == NULL) {
        return false;
    }
    fclose(f);
    return true;
}

static void corrupt(const char *dir, const char *name)
{
    char p[128];
    snprintf(p, sizeof(p), "%s/%s", dir, name);
    FILE *f = fopen(p, "r+b");
    if (f != NULL) {
        fseek(f, 8, SEEK_SET);
        fputc('X', f);
        fclose(f);
    }
}

static void copy_file(const char *dir, const char *from, const char *to)
{
    char a[128], b[128];
    snprintf(a, sizeof(a), "%s/%s", dir, from);
    snprintf(b, sizeof(b), "%s/%s", dir, to);
    FILE *fi = fopen(a, "rb");
    FILE *fo = fopen(b, "wb");
    int c;
    while (fi != NULL && fo != NULL && (c = fgetc(fi)) != EOF) {
        fputc(c, fo);
    }
    if (fi) fclose(fi);
    if (fo) fclose(fo);
}

static void test_files(void)
{
    char dir[] = "/tmp/groky_notes_XXXXXX";
    if (mkdtemp(dir) == NULL) {
        CHECK(false);
        return;
    }
    local_notes_t s;
    local_notes_init(&s);
    CHECK(local_notes_file_load(dir, &s) == LOCAL_NOTES_FILE_MISSING && s.count == 0);

    CHECK(local_notes_add(&s, "first", 100, 1, NULL) == LOCAL_NOTE_OK);
    CHECK(local_notes_file_save(dir, &s));
    CHECK(exists(dir, "notes.bin") && !exists(dir, "notes.tmp") && !exists(dir, "notes.bak"));
    local_notes_t l;
    local_notes_init(&l);
    CHECK(local_notes_file_load(dir, &l) == LOCAL_NOTES_FILE_OK && l.count == 1 &&
          strcmp(l.items[0].text, "first") == 0 && l.items[0].created_at == 100);

    CHECK(local_notes_add(&s, "second", 200, 2, NULL) == LOCAL_NOTE_OK);
    CHECK(local_notes_file_save(dir, &s));
    CHECK(exists(dir, "notes.bak"));
    local_notes_free(&l);
    local_notes_init(&l);
    CHECK(local_notes_file_load(dir, &l) == LOCAL_NOTES_FILE_OK && l.count == 2 &&
          strcmp(l.items[1].text, "second") == 0);

    /* A torn notes.bin falls back to notes.bak (the previous save). */
    corrupt(dir, "notes.bin");
    local_notes_free(&l);
    local_notes_init(&l);
    CHECK(local_notes_file_load(dir, &l) == LOCAL_NOTES_FILE_OK && l.count == 1 &&
          strcmp(l.items[0].text, "first") == 0);
    CHECK(exists(dir, "notes.bin"));

    /* Power cut after notes.bin was renamed to notes.bak: notes.tmp is newer. */
    rm_all(dir);
    CHECK(local_notes_file_save(dir, &s));      /* bin = second state */
    copy_file(dir, "notes.bin", "notes.tmp");
    {
        char p[128];
        snprintf(p, sizeof(p), "%s/notes.bin", dir);
        char q[128];
        snprintf(q, sizeof(q), "%s/notes.bak", dir);
        rename(p, q);
    }
    local_notes_free(&l);
    local_notes_init(&l);
    CHECK(local_notes_file_load(dir, &l) == LOCAL_NOTES_FILE_OK && l.count == 2);
    CHECK(exists(dir, "notes.bin") && !exists(dir, "notes.tmp"));

    /* Nothing decodes: reported bad, and the files are left alone. */
    rm_all(dir);
    CHECK(local_notes_file_save(dir, &s));
    corrupt(dir, "notes.bin");
    local_notes_free(&l);
    local_notes_init(&l);
    CHECK(local_notes_file_load(dir, &l) == LOCAL_NOTES_FILE_BAD && l.count == 0);
    CHECK(exists(dir, "notes.bin"));

    /* Delete persists. */
    rm_all(dir);
    char id[LOCAL_NOTE_ID_MAX];
    snprintf(id, sizeof(id), "%s", s.items[0].id);
    CHECK(local_notes_remove(&s, id));
    CHECK(local_notes_file_save(dir, &s));
    local_notes_free(&l);
    local_notes_init(&l);
    CHECK(local_notes_file_load(dir, &l) == LOCAL_NOTES_FILE_OK && l.count == 1 &&
          strcmp(l.items[0].text, "second") == 0);

    local_notes_free(&l);
    local_notes_free(&s);
    rm_all(dir);
    rmdir(dir);
}

int main(void)
{
    test_clean();
    test_ids();
    test_add_list_remove();
    test_caps();
    test_file();
    test_voice_call();
    test_body();
    test_routes();
    test_files();
    if (g_fail != 0) {
        fprintf(stderr, "local_notes: %d of %d checks failed\n", g_fail, g_checks);
        return 1;
    }
    printf("local_notes: %d checks passed\n", g_checks);
    return 0;
}
