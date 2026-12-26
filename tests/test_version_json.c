#include "version_json.h"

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

int main(void)
{
    char body[384];
    char again[384];
    char version[] = "v20261223-abcdef0";
    char git_sha[] = "abcdef0123456789";
    char build_time[] = "Dec 23 2026 12:00:00";
    char partition[] = "ota_0";
    int n = version_json(body, sizeof(body), "v20261223-abcdef0", "abcdef0123456789", "Dec 23 2026 12:00:00", "ota_0",
                         false, "");
    expect("version json is written", n > 0);
    expect("version json reports version", strstr(body, "\"version\":\"v20261223-abcdef0\"") != NULL);
    expect("version json reports git sha", strstr(body, "\"git_sha\":\"abcdef0123456789\"") != NULL);
    expect("version json reports build time", strstr(body, "\"build_time\":\"Dec 23 2026 12:00:00\"") != NULL);
    expect("version json reports partition", strstr(body, "\"partition\":\"ota_0\"") != NULL);
    expect("version json reports verified image", strstr(body, "\"pending_verify\":false") != NULL);
    expect("version json reports an empty rollback reason", strstr(body, "\"last_rollback\":\"\"") != NULL);

    n = version_json(body, sizeof(body), "v1", "abc", "t", "ota_1", true, "tailnet");
    expect("pending verify is true", n > 0 && strstr(body, "\"pending_verify\":true") != NULL);
    expect("version json reports the last rollback reason", strstr(body, "\"last_rollback\":\"tailnet\"") != NULL);
    n = version_json(body, sizeof(body), "v1", "abc", "t", "ota_1", true, NULL);
    expect("a missing rollback reason is empty", n > 0 && strstr(body, "\"last_rollback\":\"\"") != NULL);
    expect("a short buffer is refused", version_json(body, 8, "v", "s", "t", "ota_0", false, "") < 0);
    expect("a null buffer is refused", version_json(NULL, 384, "v", "s", "t", "ota_0", false, "") < 0);

    expect("cache starts empty", !version_cache_ready() && version_cache_json(body, sizeof(body), false, "") < 0);
    version_cache_store(version, git_sha, build_time, partition);
    version[0] = 'x';
    git_sha[0] = 'x';
    build_time[0] = 'x';
    partition[0] = 'x';
    expect("cache keeps the stored identity", version_cache_ready());
    n = version_cache_json(body, sizeof(body), true, "wifi,tailnet");
    expect("cached json reports version", n > 0 && strstr(body, "\"version\":\"v20261223-abcdef0\"") != NULL);
    expect("cached json reports git sha", strstr(body, "\"git_sha\":\"abcdef0123456789\"") != NULL);
    expect("cached json reports build time", strstr(body, "\"build_time\":\"Dec 23 2026 12:00:00\"") != NULL);
    expect("cached json reports partition", strstr(body, "\"partition\":\"ota_0\"") != NULL);
    expect("cached json can report pending verify", strstr(body, "\"pending_verify\":true") != NULL);
    expect("cached json reports the last rollback reason", strstr(body, "\"last_rollback\":\"wifi,tailnet\"") != NULL);
    n = version_cache_json(again, sizeof(again), true, "wifi,tailnet");
    expect("cached json is stable across reads", n > 0 && strcmp(body, again) == 0);
    n = version_cache_json(again, sizeof(again), false, "");
    expect("cached json can report a verified image", n > 0 && strstr(again, "\"pending_verify\":false") != NULL);
    expect("cached json still reports the same version", strstr(again, "\"version\":\"v20261223-abcdef0\"") != NULL);
    version_cache_store("v2", "ffff", "later", "ota_1");
    n = version_cache_json(body, sizeof(body), false, "");
    expect("a later store replaces the cache",
           n > 0 && strstr(body, "\"version\":\"v2\"") != NULL && strstr(body, "\"partition\":\"ota_1\"") != NULL);

    if (g_failed) {
        fprintf(stderr, "%d version json checks failed\n", g_failed);
        return 1;
    }
    printf("version json checks passed\n");
    return 0;
}
