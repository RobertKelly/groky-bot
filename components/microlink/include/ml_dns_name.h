/*
 * ml_dns_name: this node's MagicDNS name, checked and normalised.
 *
 * The coordination server names every node in Node.Name as an FQDN with a
 * trailing dot ("groky.example-tailnet.ts.net."). MicroLink keeps its own
 * one (microlink_get_self_dns_name) so an application can hand peers a
 * name instead of a 100.x address. Pure C, no ESP-IDF: host-tested.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 253 characters plus the NUL (RFC 1035 limit on a dotted name). */
#define ML_DNS_NAME_MAX 254

/**
 * @brief Check and normalise a DNS name such as Node.Name
 *
 * One trailing dot is dropped and ASCII letters are lowercased. The rest
 * must be letters, digits, '-' and '.': at least two labels, each 1..63
 * characters, none starting or ending with '-', 253 characters at most.
 * So a scheme, port, path, space or '_' is refused, and so is an IPv4
 * literal: the last label must not be all digits.
 *
 * @param in  NUL-terminated name, may be NULL
 * @param out Receives the normalised name (NUL-terminated); "" on failure
 * @param cap Size of out
 * @return true when in is a valid name and fits in out
 */
bool ml_dns_name_normalize(const char *in, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
