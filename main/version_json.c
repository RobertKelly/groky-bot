#include "version_json.h"

#include <stdio.h>
#include <string.h>

static char s_version[VERSION_CACHE_VERSION_MAX];
static char s_git_sha[VERSION_CACHE_SHA_MAX];
static char s_build_time[VERSION_CACHE_TIME_MAX];
static char s_partition[VERSION_CACHE_PART_MAX];
static bool s_ready;

static void copy_field(char *dst, size_t cap, const char *src)
{
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    snprintf(dst, cap, "%s", src);
}

int version_json(char *out, size_t cap, const char *version, const char *git_sha, const char *build_time,
                 const char *partition, bool pending_verify, const char *last_rollback)
{
    int n;

    if (out == NULL || cap == 0) {
        return -1;
    }
    if (version == NULL) {
        version = "";
    }
    if (git_sha == NULL) {
        git_sha = "";
    }
    if (build_time == NULL) {
        build_time = "";
    }
    if (partition == NULL) {
        partition = "";
    }
    if (last_rollback == NULL) {
        last_rollback = "";
    }
    n = snprintf(out, cap,
                 "{\"version\":\"%s\",\"git_sha\":\"%s\",\"build_time\":\"%s\",\"partition\":\"%s\",\"pending_verify\":%s,"
                 "\"last_rollback\":\"%s\"}",
                 version, git_sha, build_time, partition, pending_verify ? "true" : "false", last_rollback);
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    return n;
}

void version_cache_store(const char *version, const char *git_sha, const char *build_time, const char *partition)
{
    copy_field(s_version, sizeof(s_version), version);
    copy_field(s_git_sha, sizeof(s_git_sha), git_sha);
    copy_field(s_build_time, sizeof(s_build_time), build_time);
    copy_field(s_partition, sizeof(s_partition), partition);
    s_ready = true;
}

bool version_cache_ready(void)
{
    return s_ready;
}

int version_cache_json(char *out, size_t cap, bool pending_verify, const char *last_rollback)
{
    if (!s_ready) {
        if (out != NULL && cap > 0) {
            out[0] = '\0';
        }
        return -1;
    }
    return version_json(out, cap, s_version, s_git_sha, s_build_time, s_partition, pending_verify, last_rollback);
}
