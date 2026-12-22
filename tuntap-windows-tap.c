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
 * Legacy OpenVPN TAP backend: used for TUNTAP_MODE_ETHERNET (layer 2)
 * devices. Opens \\.\Global\<NetCfgInstanceId>.tap and drives it with the
 * OpenVPN TAP ioctls and overlapped ReadFile/WriteFile.
 */

#include <sys/types.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "private.h"
#include "tuntap-windows.h"
#include "tuntap.h"

/* From OpenVPN tap driver, common.h */
#define TAP_CONTROL_CODE(request, method) CTL_CODE(FILE_DEVICE_UNKNOWN, request, method, FILE_ANY_ACCESS)
#define TAP_IOCTL_GET_MAC TAP_CONTROL_CODE(1, METHOD_BUFFERED)
#define TAP_IOCTL_GET_VERSION TAP_CONTROL_CODE(2, METHOD_BUFFERED)
#define TAP_IOCTL_GET_MTU TAP_CONTROL_CODE(3, METHOD_BUFFERED)
#define TAP_IOCTL_GET_INFO TAP_CONTROL_CODE(4, METHOD_BUFFERED)
#define TAP_IOCTL_CONFIG_POINT_TO_POINT TAP_CONTROL_CODE(5, METHOD_BUFFERED)
#define TAP_IOCTL_SET_MEDIA_STATUS TAP_CONTROL_CODE(6, METHOD_BUFFERED)
#define TAP_IOCTL_CONFIG_DHCP_MASQ TAP_CONTROL_CODE(7, METHOD_BUFFERED)
#define TAP_IOCTL_GET_LOG_LINE TAP_CONTROL_CODE(8, METHOD_BUFFERED)
#define TAP_IOCTL_CONFIG_DHCP_SET_OPT TAP_CONTROL_CODE(9, METHOD_BUFFERED)
#define TAP_IOCTL_CONFIG_TUN TAP_CONTROL_CODE(10, METHOD_BUFFERED)

/* Windows registry crap */
#define MAX_KEY_LENGTH 255
#define MAX_VALUE_NAME 16383
#define NETWORK_ADAPTERS                                                                                                                                       \
	"SYSTEM\\CurrentControlSet\\Control\\Class\\{4D36E972-E325-11CE-BFC1-"                                                                                 \
	"08002BE10318}"

/* From OpenVPN tap driver, proto.h */
typedef unsigned long IPADDR;

/* TODO: Rework to be more generic and allow arbitrary key modification (MTU and
 * stuff) */
static char **
reg_query(char *key_name, int id)
{
	HKEY adapters, adapter;
	DWORD i, ret, len;
	char **deviceids;
	int devicecnt;
	DWORD sub_keys = 0;

	deviceids = malloc(sizeof(char *));
	if (deviceids == NULL) {
		return NULL;
	}
	*deviceids = NULL; /* sentinel */
	devicecnt = 1;

	ret = RegOpenKeyEx(HKEY_LOCAL_MACHINE, TEXT(key_name), 0, KEY_READ, &adapters);
	if (ret != ERROR_SUCCESS) {
		tuntap_win_log_error(TUNTAP_LOG_ERR, ret);
		free(deviceids);
		return NULL;
	}

	ret = RegQueryInfoKey(adapters, NULL, NULL, NULL, &sub_keys, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
	if (ret != ERROR_SUCCESS) {
		tuntap_win_log_error(TUNTAP_LOG_ERR, ret);
		RegCloseKey(adapters);
		free(deviceids);
		return NULL;
	}

	if (sub_keys == 0) {
		tuntap_log(TUNTAP_LOG_DEBUG, "Wrong registry key");
		RegCloseKey(adapters);
		free(deviceids);
		return NULL;
	}

	/* Walk througt all adapters */
	for (i = 0; i < sub_keys; i++) {
		char new_key[MAX_KEY_LENGTH];
		char data[256];
		TCHAR key[MAX_KEY_LENGTH];
		DWORD keylen = MAX_KEY_LENGTH;

		/* Get the adapter key name */
		ret = RegEnumKeyEx(adapters, i, key, &keylen, NULL, NULL, NULL, NULL);
		if (ret != ERROR_SUCCESS) {
			continue;
		}

		/* Append it to NETWORK_ADAPTERS and open it */
		snprintf(new_key, sizeof new_key, "%s\\%s", key_name, key);
		ret = RegOpenKeyEx(HKEY_LOCAL_MACHINE, TEXT(new_key), 0, KEY_READ, &adapter);
		if (ret != ERROR_SUCCESS) {
			continue;
		}

		/* Check its values */
		len = sizeof data;
		ret = RegQueryValueEx(adapter, "ComponentId", NULL, NULL, (LPBYTE)data, &len);
		if (ret != ERROR_SUCCESS) {
			/* This value doesn't exist in this adaptater tree */
			goto clean;
		}
		/* If its a tap adapter, its all good */
		if (strncmp(data, "tap", 3) == 0 || strncmp(data, "root\\tap", 8) == 0) {
			DWORD type;

			len = sizeof data;
			ret = RegQueryValueEx(adapter, "DeviceInstanceId", NULL, &type, (LPBYTE)data, &len);
			if (ret != ERROR_SUCCESS) {
				tuntap_win_log_error(TUNTAP_LOG_INFO, ret);
				goto clean;
			}
			int idx = 0;
			if (1 == sscanf(data, "ROOT\\NET\\%i", &idx)) {
				if (TUNTAP_ID_ANY == id || idx == id) {
					len = sizeof data;
					ret = RegQueryValueEx(adapter, "NetCfgInstanceId", NULL, &type, (LPBYTE)data, &len);
					if (ret != ERROR_SUCCESS) {
						tuntap_win_log_error(TUNTAP_LOG_INFO, ret);
						goto clean;
					}
					/* append to result list */
					deviceids[devicecnt - 1] = strdup(data);
					deviceids = realloc(deviceids, (++devicecnt) * sizeof(char *));
					deviceids[devicecnt - 1] = NULL;
				}
			}
		}
	clean:
		RegCloseKey(adapter);
	}
	RegCloseKey(adapters);
	return deviceids;
}

int
tuntap_tap_start(struct device *dev, int tun)
{
	HANDLE tun_fd;
	char buf[60];
	char **deviceids;
	char **idptr;

	/* get a list of candidate adapters, "tun" may be TUNTAP_ID_ANY */
	deviceids = reg_query(NETWORK_ADAPTERS, tun);
	if (deviceids == NULL) {
		return -1;
	}

	/* loop through adapters open first available */
	tun_fd = TUNFD_INVALID_VALUE;
	for (idptr = deviceids; *idptr != NULL; ++idptr) {
		snprintf(buf, sizeof buf, "\\\\.\\Global\\%s.tap", *idptr);
		tun_fd = CreateFile(buf, GENERIC_WRITE | GENERIC_READ, 0, 0, OPEN_EXISTING, FILE_ATTRIBUTE_SYSTEM | FILE_FLAG_OVERLAPPED, 0);
		if (tun_fd != TUNFD_INVALID_VALUE) {
			break;
		}
	}

	/* clean up device id list */
	for (idptr = deviceids; *idptr != NULL; ++idptr) {
		free(*idptr);
	}
	free(deviceids);

	if (tun_fd == TUNFD_INVALID_VALUE) {
		int errcode = GetLastError();
		if (NOERROR == errcode) {
			tuntap_log(TUNTAP_LOG_ERR, "Nonexisting device requested");
		} else {
			tuntap_win_log_error(TUNTAP_LOG_ERR, errcode);
		}
		return -1;
	}

	dev->tun_fd = tun_fd;
	return 0;
}

void
tuntap_tap_stop(struct device *dev)
{
	if (dev->tun_fd != TUNFD_INVALID_VALUE) {
		(void)CloseHandle(dev->tun_fd);
	}
}

int
tuntap_tap_set_updown(struct device *dev, DWORD flag)
{
	DWORD len;

	if (DeviceIoControl(dev->tun_fd, TAP_IOCTL_SET_MEDIA_STATUS, &flag, sizeof(flag), &flag, sizeof(flag), &len, NULL) == 0) {
		int errcode = GetLastError();

		tuntap_win_log_error(TUNTAP_LOG_ERR, errcode);
		return -1;
	} else {
		char buf[32];

		(void)_snprintf_s(buf, sizeof buf, sizeof buf, "Status: %s", flag ? "Up" : "Down");
		tuntap_log(TUNTAP_LOG_DEBUG, buf);
		return 0;
	}
}

char *
tuntap_tap_get_hwaddr(struct device *dev)
{
	static unsigned char hwaddr[ETHER_ADDR_LEN];
	DWORD len;

	if (DeviceIoControl(dev->tun_fd, TAP_IOCTL_GET_MAC, &hwaddr, sizeof(hwaddr), &hwaddr, sizeof(hwaddr), &len, NULL) == 0) {
		int errcode = GetLastError();

		tuntap_win_log_error(TUNTAP_LOG_ERR, errcode);
		return NULL;
	} else {
		char buf[128];

		(void)_snprintf_s(buf, sizeof buf, sizeof buf, "MAC address: %.2x:%.2x:%.2x:%.2x:%.2x:%.2x", hwaddr[0], hwaddr[1], hwaddr[2], hwaddr[3],
		                  hwaddr[4], hwaddr[5]);
		tuntap_log(TUNTAP_LOG_DEBUG, buf);
	}
	return (char *)hwaddr;
}

int
tuntap_tap_get_mtu(struct device *dev)
{
	ULONG mtu;
	DWORD len;

	if (DeviceIoControl(dev->tun_fd, TAP_IOCTL_GET_MTU, &mtu, sizeof(mtu), &mtu, sizeof(mtu), &len, NULL) == 0) {
		int errcode = GetLastError();

		tuntap_win_log_error(TUNTAP_LOG_ERR, errcode);
		return -1;
	}
	return mtu;
}

int
tuntap_tap_set_ipv4(struct device *dev, t_tun_in_addr *s, uint32_t mask)
{
	IPADDR psock[4];
	DWORD len;

	/* Address + Netmask */
	psock[0] = s->S_un.S_addr;
	psock[1] = mask;
	/* DHCP server address (We don't want it) */
	psock[2] = 0;
	/* DHCP lease time */
	psock[3] = 0;

	if (DeviceIoControl(dev->tun_fd, TAP_IOCTL_CONFIG_DHCP_MASQ, &psock, sizeof(psock), &psock, sizeof(psock), &len, NULL) == 0) {
		int errcode = GetLastError();

		tuntap_win_log_error(TUNTAP_LOG_ERR, errcode);
		return -1;
	}
	return 0;
}

static int
wait_completion_or_timeout(HANDLE fd, OVERLAPPED *overlapped, int timeout_ms)
{
	// An operation is pending (either a read or a write),
	// so wait until either it completes or the timeout
	// triggers. If timeout_ms < 0, then don't set a timeout.

	DWORD timeout;
	if (timeout_ms < 0) {
		timeout = INFINITE;
	} else {
		timeout = timeout_ms;
	}

	DWORD len;
	BOOL ok = GetOverlappedResultEx(fd, overlapped, &len, timeout, FALSE);
	if (!ok) {
		int errcode = GetLastError();
		if (errcode == ERROR_IO_INCOMPLETE || errcode == WAIT_TIMEOUT) {
			CancelIo(fd);
		} else {
			tuntap_win_log_error(TUNTAP_LOG_ERR, errcode);
		}
		return -1;
	}

	return (int)len;
}

/*
 * Shared overlapped I/O path for the legacy TAP driver: start a ReadFile or
 * WriteFile, return immediately if it completed synchronously, otherwise
 * wait for completion. A negative timeout_ms waits forever.
 */
int
tuntap_tap_io(struct device *dev, void *buf, size_t size, int timeout_ms, int is_write)
{
	OVERLAPPED overlapped;
	DWORD len;
	BOOL ok;
	int errcode;

	memset(&overlapped, 0, sizeof overlapped);
	if (is_write) {
		ok = WriteFile(dev->tun_fd, buf, (DWORD)size, &len, &overlapped);
	} else {
		ok = ReadFile(dev->tun_fd, buf, (DWORD)size, &len, &overlapped);
	}
	if (ok) {
		return (int)len; /* Operation completed immediately */
	}

	errcode = GetLastError();
	if (errcode != ERROR_IO_PENDING) {
		/* Couldn't start the operation at all */
		tuntap_win_log_error(TUNTAP_LOG_ERR, errcode);
		return -1;
	}

	return wait_completion_or_timeout(dev->tun_fd, &overlapped, timeout_ms);
}
