/*
 * Copyright (c) 2012 Tristan Le Guern <tleguern@bouledef.eu>
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */

/*
 * Internal interface between the Windows dispatch layer (tuntap-windows.c)
 * and the two backends. This header is private to the library and is not
 * installed.
 *
 * A started device uses exactly one backend:
 *   - TUNTAP_MODE_TUNNEL   -> wintun  (dev->sys != NULL, layer 3)
 *   - TUNTAP_MODE_ETHERNET -> tap     (dev->sys == NULL, layer 2)
 */

#ifndef TUNTAP_WINDOWS_H
#define TUNTAP_WINDOWS_H

#include "private.h"

/* Shared helper, defined in tuntap-windows.c */
void tuntap_win_log_error(int level, DWORD errcode);

/*
 * Wintun backend (tuntap-windows-wintun.c), TUNTAP_MODE_TUNNEL.
 * wintun.dll is loaded at runtime; it is not a link-time dependency.
 */
int tuntap_wintun_start(struct device *, int tun);
void tuntap_wintun_stop(struct device *);
int tuntap_wintun_set_admin(struct device *, int up);
int tuntap_wintun_get_mtu(struct device *);
int tuntap_wintun_set_mtu(struct device *, int mtu);
int tuntap_wintun_set_ipv4(struct device *, t_tun_in_addr *, uint32_t mask);
int tuntap_wintun_set_ipv6(struct device *, t_tun_in6_addr *, uint32_t mask);
int tuntap_wintun_read(struct device *, void *buf, size_t size, int timeout_ms);
int tuntap_wintun_read_blocking(struct device *, void *buf, size_t size);
int tuntap_wintun_write(struct device *, const void *buf, size_t size);
int tuntap_wintun_get_readable(struct device *);
int tuntap_wintun_set_nonblocking(struct device *, int set);

/*
 * Legacy OpenVPN TAP backend (tuntap-windows-tap.c), TUNTAP_MODE_ETHERNET.
 */
int tuntap_tap_start(struct device *, int tun);
void tuntap_tap_stop(struct device *);
int tuntap_tap_set_updown(struct device *, DWORD flag);
char *tuntap_tap_get_hwaddr(struct device *);
int tuntap_tap_get_mtu(struct device *);
int tuntap_tap_set_ipv4(struct device *, t_tun_in_addr *, uint32_t mask);
int tuntap_tap_io(struct device *, void *buf, size_t size, int timeout_ms, int is_write);

#endif /* TUNTAP_WINDOWS_H */
