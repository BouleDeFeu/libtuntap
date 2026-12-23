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
 * Windows dispatch layer. Implements the public tuntap API and routes each
 * call to the backend the device was started with:
 *   - dev->sys != NULL -> wintun  (tuntap-windows-wintun.c, layer 3)
 *   - dev->sys == NULL -> tap     (tuntap-windows-tap.c, layer 2)
 * The backend interface is declared in tuntap-windows.h.
 */

#include <sys/types.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "private.h"
#include "tuntap-windows.h"
#include "tuntap.h"

/*
 * Log a Windows error code as a human-readable message. FormatMessageW
 * allocates a wide-char buffer; convert it to UTF-8 for tuntap_log() and
 * free it again. This one is from Fabien Pichot, in the tNETacle source
 * code.
 */
void
tuntap_win_log_error(int level, DWORD errcode)
{
	LPWSTR wbuf;
	char buf[512];
	DWORD n;

	wbuf = NULL;
	n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, errcode,
	                   MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), (LPWSTR)&wbuf, 0, NULL);
	if (n == 0 || wbuf == NULL) {
		(void)snprintf(buf, sizeof buf, "Windows error %lu", (unsigned long)errcode);
	} else {
		/* Strip the trailing whitespace FormatMessageW appends */
		while (n > 0 && (wbuf[n - 1] == L'\r' || wbuf[n - 1] == L'\n' || wbuf[n - 1] == L' ' || wbuf[n - 1] == L'\t')) {
			wbuf[--n] = L'\0';
		}
		if (WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, buf, sizeof buf, NULL, NULL) == 0) {
			(void)snprintf(buf, sizeof buf, "Windows error %lu", (unsigned long)errcode);
		}
		LocalFree(wbuf);
	}
	tuntap_log(level, buf);
}

void
tuntap_sys_destroy(struct device *dev)
{
	if (dev->sys != NULL) {
		tuntap_wintun_stop(dev);
	}
	/* The TAP handle is closed by tuntap_release(). */
}

int
tuntap_start(struct device *dev, int mode, int tun)
{
	/* Don't re-initialise a previously started device */
	if (dev->tun_fd != TUNFD_INVALID_VALUE) {
		return -1;
	}

	/* Shift the persistence bit */
	if (mode & TUNTAP_MODE_PERSIST) {
		mode &= ~TUNTAP_MODE_PERSIST;
	}

	if (mode == TUNTAP_MODE_TUNNEL) {
		return tuntap_wintun_start(dev, tun);
	} else if (mode == TUNTAP_MODE_ETHERNET) {
		return tuntap_tap_start(dev, tun);
	}

	tuntap_log(TUNTAP_LOG_ERR, "Invalid parameter 'mode'");
	return -1;
}

void
tuntap_release(struct device *dev)
{
	if (dev->sys != NULL) {
		tuntap_wintun_stop(dev);
	} else {
		tuntap_tap_stop(dev);
	}
	dev->tun_fd = TUNFD_INVALID_VALUE;
	free(dev);
}

char *
tuntap_get_hwaddr(struct device *dev)
{
	if (dev->sys != NULL) {
		tuntap_log(TUNTAP_LOG_NOTICE, "Layer 3 devices have no hardware address");
		return NULL;
	}
	return tuntap_tap_get_hwaddr(dev);
}

int
tuntap_set_hwaddr(struct device *dev, const char *hwaddr)
{
	(void)dev;
	(void)hwaddr;
	tuntap_log(TUNTAP_LOG_NOTICE, "Your system does not support tuntap_set_hwaddr()");
	return -1;
}

int
tuntap_up(struct device *dev)
{
	if (dev->sys != NULL) {
		return tuntap_wintun_set_admin(dev, 1);
	}
	return tuntap_tap_set_updown(dev, 1);
}

int
tuntap_down(struct device *dev)
{
	if (dev->sys != NULL) {
		return tuntap_wintun_set_admin(dev, 0);
	}
	return tuntap_tap_set_updown(dev, 0);
}

int
tuntap_get_mtu(struct device *dev)
{
	if (dev->sys != NULL) {
		return tuntap_wintun_get_mtu(dev);
	}
	return tuntap_tap_get_mtu(dev);
}

int
tuntap_set_mtu(struct device *dev, int mtu)
{
	if (dev->tun_fd == TUNFD_INVALID_VALUE) {
		tuntap_log(TUNTAP_LOG_NOTICE, "Device is not started");
		return 0;
	}
	if (dev->sys == NULL) {
		tuntap_log(TUNTAP_LOG_NOTICE, "The TAP driver does not support setting the MTU");
		return -1;
	}
	if (mtu <= 0) {
		tuntap_log(TUNTAP_LOG_ERR, "Invalid parameter 'mtu'");
		return -1;
	}
	return tuntap_wintun_set_mtu(dev, mtu);
}

int
tuntap_sys_set_ipv4(struct device *dev, t_tun_in_addr *s, uint32_t mask)
{
	if (dev->sys != NULL) {
		return tuntap_wintun_set_ipv4(dev, s, mask);
	}
	return tuntap_tap_set_ipv4(dev, s, mask);
}

int
tuntap_sys_set_ipv6(struct device *dev, t_tun_in6_addr *s, uint32_t mask)
{
	if (dev->sys != NULL) {
		return tuntap_wintun_set_ipv6(dev, s, mask);
	}
	tuntap_log(TUNTAP_LOG_NOTICE, "Your system does not support tuntap_sys_set_ipv6()");
	return -1;
}

int
tuntap_read(struct device *dev, void *buf, size_t size)
{
	if (dev->sys != NULL) {
		return tuntap_wintun_read_blocking(dev, buf, size);
	}
	return tuntap_tap_io(dev, buf, size, -1, 0);
}

int
tuntap_read_tm(struct device *dev, void *buf, size_t size, int timeout_ms)
{
	if (dev->sys != NULL) {
		return tuntap_wintun_read(dev, buf, size, timeout_ms);
	}
	return tuntap_tap_io(dev, buf, size, timeout_ms, 0);
}

int
tuntap_write(struct device *dev, void *buf, size_t size)
{
	if (dev->sys != NULL) {
		return tuntap_wintun_write(dev, buf, size);
	}
	return tuntap_tap_io(dev, buf, size, -1, 1);
}

int
tuntap_write_tm(struct device *dev, void *buf, size_t size, int timeout_ms)
{
	if (dev->sys != NULL) {
		return tuntap_wintun_write(dev, buf, size);
	}
	return tuntap_tap_io(dev, buf, size, timeout_ms, 1);
}

int
tuntap_get_readable(struct device *dev)
{
	if (dev->sys == NULL) {
		tuntap_log(TUNTAP_LOG_NOTICE, "Your system does not support tuntap_get_readable()");
		return -1;
	}
	return tuntap_wintun_get_readable(dev);
}

int
tuntap_set_nonblocking(struct device *dev, int set)
{
	if (dev->sys == NULL) {
		tuntap_log(TUNTAP_LOG_NOTICE, "Your system does not support tuntap_set_nonblocking()");
		return -1;
	}
	return tuntap_wintun_set_nonblocking(dev, set);
}

int
tuntap_set_debug(struct device *dev, int set)
{
	(void)dev;
	(void)set;
	tuntap_log(TUNTAP_LOG_NOTICE, "Your system does not support tuntap_set_debug()");
	return -1;
}

int
tuntap_set_descr(struct device *dev, const char *descr)
{
	(void)dev;
	(void)descr;
	tuntap_log(TUNTAP_LOG_NOTICE, "Your system does not support tuntap_set_descr()");
	return -1;
}

int
tuntap_set_ifname(struct device *dev, const char *name)
{
	/* TODO: Check Windows API to know how to rename an interface */
	(void)dev;
	(void)name;
	tuntap_log(TUNTAP_LOG_NOTICE, "Your system does not support tuntap_set_ifname()");
	return -1;
}

char *
tuntap_get_descr(struct device *dev)
{
	(void)dev;
	tuntap_log(TUNTAP_LOG_NOTICE, "Your system does not support tuntap_get_descr()");
	return NULL;
}
