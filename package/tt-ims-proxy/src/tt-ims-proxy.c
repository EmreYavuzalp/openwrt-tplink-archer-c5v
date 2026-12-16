// SPDX-License-Identifier: LicenseRef-Proprietary
// Copyright (c) 2026 Emre Yavuzalp. Tum haklari saklidir. / All rights reserved.

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define MAX_PKT 65535

static int str_replace_all(const char *src, size_t src_len,
                           const char *needle, const char *repl,
                           char *dst, size_t dst_cap) {
    size_t nlen = strlen(needle), rlen = strlen(repl);
    size_t out = 0, i = 0;
    if (nlen == 0) {
        if (src_len >= dst_cap) return -1;
        memcpy(dst, src, src_len);
        dst[src_len] = '\0';
        return (int)src_len;
    }
    while (i < src_len) {
        if (i + nlen <= src_len && memcmp(src + i, needle, nlen) == 0) {
            if (out + rlen >= dst_cap) return -1;
            memcpy(dst + out, repl, rlen);
            out += rlen;
            i += nlen;
        } else {
            if (out + 1 >= dst_cap) return -1;
            dst[out++] = src[i++];
        }
    }
    dst[out] = '\0';
    return (int)out;
}

static int has_auth_hdr(const char *hdr, size_t len) {
    const char *pat = "\r\nauthorization:";
    size_t plen = strlen(pat);
    if (len < plen) return 0;
    for (size_t i = 0; i + plen <= len; i++) {
        size_t j = 0;
        while (j < plen && tolower((unsigned char)hdr[i + j]) == pat[j]) j++;
        if (j == plen) return 1;
    }
    return 0;
}

static int update_content_length(char *hdr, size_t *hlen, size_t cap, size_t body_len) {
    const char *pat = "\r\ncontent-length:";
    size_t plen = strlen(pat);
    for (size_t i = 0; i + plen <= *hlen; i++) {
        size_t j = 0;
        while (j < plen && tolower((unsigned char)hdr[i + j]) == pat[j]) j++;
        if (j == plen) {
            size_t val_start = i + plen;
            size_t line_end = val_start;
            while (line_end < *hlen && hdr[line_end] != '\r') line_end++;
            char num[32];
            int nlen = snprintf(num, sizeof(num), " %zu", body_len);
            size_t old_vlen = line_end - val_start;
            if (*hlen - old_vlen + (size_t)nlen >= cap) return -1;
            memmove(hdr + val_start + nlen, hdr + line_end, *hlen - line_end + 1);
            memcpy(hdr + val_start, num, (size_t)nlen);
            *hlen = *hlen - old_vlen + (size_t)nlen;
            return 0;
        }
    }
    return 0;
}

static time_t mono_now(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0)
        return ts.tv_sec;
    return time(NULL);
}

static int is_ims_local_ip(const char *ip) {
    return strncmp(ip, "10.", 3) == 0 ||
           strncmp(ip, "100.", 4) == 0 ||
           strncmp(ip, "172.", 4) == 0;
}

static int resolve_upstream(const char *host, int port, struct sockaddr_in *out_addr,
                            char *ip_str, char *wan_ip) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res) return -1;
    struct sockaddr_in *sin = (struct sockaddr_in *)res->ai_addr;
    memset(out_addr, 0, sizeof(*out_addr));
    out_addr->sin_family = AF_INET;
    out_addr->sin_port = htons((uint16_t)port);
    out_addr->sin_addr = sin->sin_addr;
    inet_ntop(AF_INET, &sin->sin_addr, ip_str, INET_ADDRSTRLEN);
    freeaddrinfo(res);

    int tmp = socket(AF_INET, SOCK_DGRAM, 0);
    if (tmp < 0) return -1;
    if (connect(tmp, (struct sockaddr *)out_addr, sizeof(*out_addr)) < 0) {
        close(tmp);
        return -1;
    }
    struct sockaddr_in local;
    socklen_t llen = sizeof(local);
    if (getsockname(tmp, (struct sockaddr *)&local, &llen) < 0) {
        close(tmp);
        return -1;
    }
    close(tmp);

    char cand[INET_ADDRSTRLEN] = {0};
    inet_ntop(AF_INET, &local.sin_addr, cand, sizeof(cand));
    /* During cold boot before 95-voip-ims installs 10.0.0.0/8 via wan.46,
     * connect() would route out pppoe-wan (public IP). Reject non-IMS IPs. */
    if (!is_ims_local_ip(cand))
        return -1;

    strncpy(wan_ip, cand, INET_ADDRSTRLEN - 1);
    wan_ip[INET_ADDRSTRLEN - 1] = '\0';
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: %s <upstream_host> <realm> <auth_user_file>\n", argv[0]);
        return 1;
    }
    const char *up_host = argv[1];
    const char *realm = argv[2];
    FILE *f = fopen(argv[3], "r");
    if (!f) { perror("auth_user_file"); return 1; }
    char auth_user[128] = {0};
    if (!fgets(auth_user, sizeof(auth_user), f)) { fclose(f); return 1; }
    fclose(f);
    auth_user[strcspn(auth_user, "\r\n")] = '\0';
    if (auth_user[0] == '\0') {
        fprintf(stderr, "tt-ims-proxy: empty auth_user\n");
        return 1;
    }

    int loc = socket(AF_INET, SOCK_DGRAM, 0);
    int rem = socket(AF_INET, SOCK_DGRAM, 0);
    if (loc < 0 || rem < 0) { perror("socket"); return 1; }
    int one = 1;
    setsockopt(loc, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    setsockopt(rem, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

    struct sockaddr_in la = {0}, ra = {0}, ast_addr = {0};
    la.sin_family = AF_INET;
    la.sin_port = htons(5065);
    inet_pton(AF_INET, "127.0.0.1", &la.sin_addr);
    if (bind(loc, (struct sockaddr *)&la, sizeof(la)) < 0) { perror("bind loc"); return 1; }

    ra.sin_family = AF_INET;
    ra.sin_port = htons(5066);
    ra.sin_addr.s_addr = INADDR_ANY;
    if (bind(rem, (struct sockaddr *)&ra, sizeof(ra)) < 0) { perror("bind rem"); return 1; }

    ast_addr.sin_family = AF_INET;
    ast_addr.sin_port = htons(5062);
    inet_pton(AF_INET, "127.0.0.1", &ast_addr.sin_addr);

    struct sockaddr_in up_addr = {0};
    char up_ip[INET_ADDRSTRLEN] = {0}, wan_ip[INET_ADDRSTRLEN] = {0};
    time_t last_res = 0;

    static char buf[MAX_PKT], h1[MAX_PKT], h2[MAX_PKT], b1[MAX_PKT], out[MAX_PKT];

    fprintf(stderr, "tt-ims-proxy started: 127.0.0.1:5065 <-> 0.0.0.0:5066 -> %s:5060\n", up_host);
    fflush(stderr);

    for (;;) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(loc, &rfds);
        FD_SET(rem, &rfds);
        int mx = (loc > rem ? loc : rem) + 1;
        struct timeval tv = {5, 0};
        int rv = select(mx, &rfds, NULL, NULL, &tv);
        if (rv <= 0) continue;

        time_t now = mono_now();
        if (now - last_res >= 10 || wan_ip[0] == '\0') {
            if (resolve_upstream(up_host, 5060, &up_addr, up_ip, wan_ip) == 0) {
                last_res = now;
            }
        }
        if (wan_ip[0] == '\0') continue;

        char wan_hp[64], up_hp[64];
        snprintf(wan_hp, sizeof(wan_hp), "%s:5066", wan_ip);
        snprintf(up_hp, sizeof(up_hp), "%s:5060", up_ip);

        if (FD_ISSET(loc, &rfds)) {
            struct sockaddr_in src;
            socklen_t slen = sizeof(src);
            ssize_t n = recvfrom(loc, buf, sizeof(buf) - 1, 0, (struct sockaddr *)&src, &slen);
            if (n > 0) {
                buf[n] = '\0';
                ast_addr = src;
                char *sep = strstr(buf, "\r\n\r\n");
                size_t hlen = sep ? (size_t)(sep - buf) : (size_t)n;
                const char *body = sep ? (sep + 4) : "";
                size_t blen = sep ? (size_t)(n - (hlen + 4)) : 0;

                int r1 = str_replace_all(buf, hlen, "127.0.0.1:5062", wan_hp, h1, sizeof(h1));
                int r2 = (r1 >= 0) ? str_replace_all(h1, (size_t)r1, "127.0.0.1:5065", up_hp, h2, sizeof(h2)) : -1;
                if (r2 < 0) continue;
                size_t nhlen = (size_t)r2;

                if (strncmp(h2, "REGISTER ", 9) == 0 && !has_auth_hdr(h2, nhlen)) {
                    int add = snprintf(h2 + nhlen, sizeof(h2) - nhlen,
                        "\r\nAuthorization: Digest username=\"%s\", realm=\"%s\", nonce=\"\", uri=\"sip:%s\", response=\"\"",
                        auth_user, realm, realm);
                    if (add > 0 && nhlen + (size_t)add < sizeof(h2)) nhlen += (size_t)add;
                }

                char wan_sdp[64];
                snprintf(wan_sdp, sizeof(wan_sdp), "IN IP4 %s", wan_ip);
                int nblen = str_replace_all(body, blen, "IN IP4 127.0.0.1", wan_sdp, b1, sizeof(b1));
                if (nblen < 0) continue;

                if (sep) {
                    update_content_length(h2, &nhlen, sizeof(h2), (size_t)nblen);
                    if (nhlen + 4 + (size_t)nblen < sizeof(out)) {
                        memcpy(out, h2, nhlen);
                        memcpy(out + nhlen, "\r\n\r\n", 4);
                        memcpy(out + nhlen + 4, b1, (size_t)nblen);
                        sendto(rem, out, nhlen + 4 + (size_t)nblen, 0,
                               (struct sockaddr *)&up_addr, sizeof(up_addr));
                    }
                } else {
                    sendto(rem, h2, nhlen, 0, (struct sockaddr *)&up_addr, sizeof(up_addr));
                }
            }
        }

        if (FD_ISSET(rem, &rfds)) {
            struct sockaddr_in src;
            socklen_t slen = sizeof(src);
            ssize_t n = recvfrom(rem, buf, sizeof(buf) - 1, 0, (struct sockaddr *)&src, &slen);
            if (n > 0) {
                buf[n] = '\0';
                char *sep = strstr(buf, "\r\n\r\n");
                size_t hlen = sep ? (size_t)(sep - buf) : (size_t)n;
                const char *body = sep ? (sep + 4) : "";
                size_t blen = sep ? (size_t)(n - (hlen + 4)) : 0;

                int r1 = str_replace_all(buf, hlen, wan_hp, "127.0.0.1:5062", h1, sizeof(h1));
                if (r1 < 0) continue;
                size_t nhlen = (size_t)r1;

                if (sep && nhlen + 4 + blen < sizeof(out)) {
                    memcpy(out, h1, nhlen);
                    memcpy(out + nhlen, "\r\n\r\n", 4);
                    memcpy(out + nhlen + 4, body, blen);
                    sendto(loc, out, nhlen + 4 + blen, 0,
                           (struct sockaddr *)&ast_addr, sizeof(ast_addr));
                } else if (!sep) {
                    sendto(loc, h1, nhlen, 0, (struct sockaddr *)&ast_addr, sizeof(ast_addr));
                }
            }
        }
    }
}
