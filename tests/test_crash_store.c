#include "crash_store.h"

#include <stdio.h>
#include <string.h>

static int g_failed;

static void expect(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", name);
        g_failed++;
    } else {
        printf("ok %s\n", name);
    }
}

static uint32_t g_fake_stack[16];

static bool read_fake_stack(uint32_t addr, uint32_t *out)
{
    uint32_t off;
    if (out == NULL || addr < 0x40000000u || (addr & 3u) != 0) {
        return false;
    }
    off = (addr - 0x40000000u) / 4u;
    if (off >= 16u) {
        return false;
    }
    *out = g_fake_stack[off];
    return true;
}

static void fill_sample(crash_record_t *r)
{
    crash_record_clear(r);
    r->reset_reason = 4;
    snprintf(r->panic_reason, sizeof(r->panic_reason), "Store access fault");
    snprintf(r->task, sizeof(r->task), "wake");
    r->pc = 0x4ff01234u;
    r->backtrace[0] = 0x4ff01234u;
    r->backtrace[1] = 0x40081200u;
    r->backtrace[2] = 0x40084568u;
    r->backtrace_len = 3;
    r->backtrace_corrupted = 0;
    snprintf(r->version, sizeof(r->version), "v20261230-abcdef0");
    snprintf(r->git_sha, sizeof(r->git_sha), "abcdef0123456789");
    r->uptime_s = 321;
    r->boot_count = 9;
    r->epoch_s = 1700000999;
    r->seq = 2;
    crash_record_seal(r);
}

int main(void)
{
    crash_record_t rec;
    crash_record_t copy;
    crash_record_t got;
    char json[CRASH_JSON_MAX];
    uint32_t stack[6];
    uint32_t bt[CRASH_BT_MAX];
    int n;

    expect("panic reset reason is named panic", strcmp(reset_reason_name(4), "panic") == 0);
    expect("software reset reason is named sw", strcmp(reset_reason_name(3), "sw") == 0);
    expect("power-on reset reason is named poweron", strcmp(reset_reason_name(1), "poweron") == 0);
    expect("an unknown reset reason is named unknown", strcmp(reset_reason_name(99), "unknown") == 0);

    crash_record_clear(&rec);
    expect("a cleared crash record is not valid", !crash_record_valid(&rec));
    fill_sample(&rec);
    expect("a sealed crash record is valid", crash_record_valid(&rec));
    expect("sealing fills the panic reset name", strcmp(rec.reset_name, "panic") == 0);
    copy = rec;
    copy.pc ^= 1u;
    expect("a crash record with a changed pc fails the checksum", !crash_record_valid(&copy));
    copy = rec;
    copy.magic = 0;
    expect("a crash record with a cleared magic is rejected", !crash_record_valid(&copy));
    copy = rec;
    copy.backtrace_len = CRASH_BT_MAX + 1;
    copy.crc = rec.crc;
    expect("a crash record with too many backtrace frames is rejected", !crash_record_valid(&copy));

    n = crash_record_json(json, sizeof(json), &rec);
    expect("crash json encodes a sealed record", n > 0);
    expect("crash json names the panic reset", strstr(json, "\"reset_reason\":4") != NULL &&
                                                 strstr(json, "\"reset_reason_name\":\"panic\"") != NULL);
    expect("crash json includes the panic reason and task",
           strstr(json, "\"panic_reason\":\"Store access fault\"") != NULL && strstr(json, "\"task\":\"wake\"") != NULL);
    expect("crash json includes pc and backtrace addresses",
           strstr(json, "\"pc\":\"0x4ff01234\"") != NULL && strstr(json, "\"0x40081200\"") != NULL &&
               strstr(json, "\"0x40084568\"") != NULL);
    expect("crash json includes version uptime boot count and epoch",
           strstr(json, "\"version\":\"v20261230-abcdef0\"") != NULL && strstr(json, "\"uptime_s\":321") != NULL &&
               strstr(json, "\"boot_count\":9") != NULL && strstr(json, "\"epoch\":1700000999") != NULL);
    n = crash_record_json(json, sizeof(json), NULL);
    expect("missing crash json is null", n == 4 && strcmp(json, "null") == 0);
    expect("a short crash json buffer is refused", crash_record_json(json, 4, &rec) < 0);

    fill_sample(&rec);
    snprintf(rec.panic_reason, sizeof(rec.panic_reason), "bad\"reason");
    snprintf(rec.task, sizeof(rec.task), "ta\\sk");
    crash_record_seal(&rec);
    n = crash_record_json(json, sizeof(json), &rec);
    expect("crash json sanitizes quotes and backslashes",
           n > 0 && strstr(json, "bad_reason") != NULL && strstr(json, "bad\"reason") == NULL &&
               strstr(json, "ta_sk") != NULL);

    expect("an odd address is not a code address", !crash_addr_is_code(0x40081201u));
    expect("a mapped code address is accepted", crash_addr_is_code(0x40081200u));
    expect("a low ram address is not a code address", !crash_addr_is_code(0x20000000u));
    stack[0] = 0x11111111u;
    stack[1] = 0x40081200u;
    stack[2] = 0x4ff01234u;
    stack[3] = 0x40084568u;
    stack[4] = 0x40081200u;
    stack[5] = 0x00000010u;
    n = crash_backtrace_scan(0x4ff01234u, 0x40080010u, stack, 6, bt, CRASH_BT_MAX);
    expect("stack scan keeps pc and ra first", n >= 4 && bt[0] == 0x4ff01234u && bt[1] == 0x40080010u);
    expect("stack scan collects later code addresses once", bt[2] == 0x40081200u && bt[3] == 0x40084568u);
    expect("stack scan skips duplicates of pc", n == 4);

    {
        uint32_t fp;
        memset(g_fake_stack, 0, sizeof(g_fake_stack));
        fp = 0x40000020u;
        g_fake_stack[6] = 0x40000030u;
        g_fake_stack[7] = 0x40084568u;
        g_fake_stack[10] = 0;
        g_fake_stack[11] = 0x40081200u;
        n = crash_backtrace_fp(0x4ff01234u, fp, read_fake_stack, bt, CRASH_BT_MAX);
        expect("frame walk keeps the panic pc first", n >= 3 && bt[0] == 0x4ff01234u);
        expect("frame walk collects caller return addresses", bt[1] == 0x40084568u && bt[2] == 0x40081200u);
        n = crash_backtrace_fp(0x4ff01234u, 0x40000021u, read_fake_stack, bt, CRASH_BT_MAX);
        expect("an unaligned frame pointer stops the walk", n == 1 && bt[0] == 0x4ff01234u);
    }

    fill_sample(&rec);
    rec.version[0] = '\0';
    rec.git_sha[0] = '\0';
    crash_record_fill_identity(&rec, "v20261230-890421c", "890421caec7761778678ecd600d2e7050b5ce2e0");
    expect("empty crash identity takes the app version and git sha",
           strcmp(rec.version, "v20261230-890421c") == 0 &&
               strcmp(rec.git_sha, "890421caec7761778678ecd600d2e7050b5ce2e0") == 0);
    snprintf(rec.git_sha, sizeof(rec.git_sha), "c5bbd4a12");
    rec.version[0] = '\0';
    crash_record_fill_identity(&rec, "v20261230-890421c", "890421caec7761778678ecd600d2e7050b5ce2e0");
    expect("a missing version replaces a short elf sha with the git sha",
           strcmp(rec.version, "v20261230-890421c") == 0 &&
               strcmp(rec.git_sha, "890421caec7761778678ecd600d2e7050b5ce2e0") == 0);
    crash_record_fill_identity(&rec, "other", "ffffffffffffffffffffffffffffffffffffffff");
    expect("a present version keeps the stored git sha",
           strcmp(rec.version, "v20261230-890421c") == 0 &&
               strcmp(rec.git_sha, "890421caec7761778678ecd600d2e7050b5ce2e0") == 0);
    rec.version[0] = '\0';
    rec.git_sha[0] = '\0';
    crash_record_boot_identity(&rec);
    expect("boot leaves an unknown crash identity as unknown",
           strcmp(rec.version, "unknown") == 0 && strcmp(rec.git_sha, "unknown") == 0);
    crash_record_boot_identity(&rec);
    expect("boot does not replace a stored crash identity",
           strcmp(rec.version, "unknown") == 0 && strcmp(rec.git_sha, "unknown") == 0);
    snprintf(rec.version, sizeof(rec.version), "v20261229-c9be536");
    snprintf(rec.git_sha, sizeof(rec.git_sha), "c9be536f4938940479add617351f4a15a3a97085");
    crash_record_boot_identity(&rec);
    expect("boot keeps the version recorded at crash time",
           strcmp(rec.version, "v20261229-c9be536") == 0 &&
               strcmp(rec.git_sha, "c9be536f4938940479add617351f4a15a3a97085") == 0);

    crash_store_reset();
    expect("no crash is stored after reset", !crash_store_get(&got));
    n = crash_store_json(json, sizeof(json));
    expect("empty crash store json is null", n == 4 && strcmp(json, "null") == 0);
    fill_sample(&rec);
    crash_store_set(&rec);
    expect("a sealed crash is stored", crash_store_get(&got) && got.pc == rec.pc && strcmp(got.task, "wake") == 0);
    n = crash_store_json(json, sizeof(json));
    expect("stored crash json includes the task", n > 0 && strstr(json, "\"task\":\"wake\"") != NULL);
    copy = rec;
    copy.magic = 1;
    crash_store_set(&copy);
    expect("an invalid crash does not replace a stored crash with garbage", !crash_store_get(&got));

    if (g_failed) {
        fprintf(stderr, "%d crash store checks failed\n", g_failed);
        return 1;
    }
    printf("crash store checks passed\n");
    return 0;
}
