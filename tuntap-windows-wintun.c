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
 * Wintun backend: used for TUNTAP_MODE_TUNNEL (layer 3) devices.
 * wintun.dll is loaded at runtime, it is not a link-time dependency.
 */

#include <sys/types.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strsafe.h>

#include "private.h"
#include "tuntap-windows.h"
#include "tuntap.h"

#include <wintun.h>

#define WINTUN_RING_CAPACITY 0x400000 /* 4MiB */
#define WINTUN_ADAPTER_NAME L"libtuntap"

static HMODULE wintun_module = NULL;
static WINTUN_CREATE_ADAPTER_FUNC *wintun_CreateAdapter;
static WINTUN_OPEN_ADAPTER_FUNC *wintun_OpenAdapter;
static WINTUN_CLOSE_ADAPTER_FUNC *wintun_CloseAdapter;
static WINTUN_GET_ADAPTER_LUID_FUNC *wintun_GetAdapterLUID;
static WINTUN_START_SESSION_FUNC *wintun_StartSession;
static WINTUN_END_SESSION_FUNC *wintun_EndSession;
static WINTUN_GET_READ_WAIT_EVENT_FUNC *wintun_GetReadWaitEvent;
static WINTUN_RECEIVE_PACKET_FUNC *wintun_ReceivePacket;
static WINTUN_RELEASE_RECEIVE_PACKET_FUNC *wintun_ReleaseReceivePacket;
static WINTUN_ALLOCATE_SEND_PACKET_FUNC *wintun_AllocateSendPacket;
static WINTUN_SEND_PACKET_FUNC *wintun_SendPacket;

struct tuntap_wintun {
	WINTUN_ADAPTER_HANDLE adapter;
	WINTUN_SESSION_HANDLE session;
	HANDLE read_event;
	NET_LUID luid;
	int nonblocking;
};

static int
wintun_load(void)
{
	HMODULE mod;
	WINTUN_CREATE_ADAPTER_FUNC *CreateAdapter;
	WINTUN_OPEN_ADAPTER_FUNC *OpenAdapter;
	WINTUN_CLOSE_ADAPTER_FUNC *CloseAdapter;
	WINTUN_GET_ADAPTER_LUID_FUNC *GetAdapterLUID;
	WINTUN_START_SESSION_FUNC *StartSession;
	WINTUN_END_SESSION_FUNC *EndSession;
	WINTUN_GET_READ_WAIT_EVENT_FUNC *GetReadWaitEvent;
	WINTUN_RECEIVE_PACKET_FUNC *ReceivePacket;
	WINTUN_RELEASE_RECEIVE_PACKET_FUNC *ReleaseReceivePacket;
	WINTUN_ALLOCATE_SEND_PACKET_FUNC *AllocateSendPacket;
	WINTUN_SEND_PACKET_FUNC *SendPacket;

	if (wintun_module != NULL) {
		return 0;
	}

	mod = LoadLibraryExW(L"wintun.dll", NULL, LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
	if (mod == NULL) {
		int errcode = GetLastError();
		tuntap_log(TUNTAP_LOG_ERR, "Failed to load wintun.dll");
		tuntap_win_log_error(TUNTAP_LOG_ERR, errcode);
		return -1;
	}

	/* Resolve into locals first, so a failure leaves no half-populated state */
#define X(name, type)                                                                                                                                          \
	if ((name = (type)GetProcAddress(mod, "Wintun" #name)) == NULL) {                                                                                      \
		goto clean;                                                                                                                                    \
	}
	X(CreateAdapter, WINTUN_CREATE_ADAPTER_FUNC *)
	X(OpenAdapter, WINTUN_OPEN_ADAPTER_FUNC *)
	X(CloseAdapter, WINTUN_CLOSE_ADAPTER_FUNC *)
	X(GetAdapterLUID, WINTUN_GET_ADAPTER_LUID_FUNC *)
	X(StartSession, WINTUN_START_SESSION_FUNC *)
	X(EndSession, WINTUN_END_SESSION_FUNC *)
	X(GetReadWaitEvent, WINTUN_GET_READ_WAIT_EVENT_FUNC *)
	X(ReceivePacket, WINTUN_RECEIVE_PACKET_FUNC *)
	X(ReleaseReceivePacket, WINTUN_RELEASE_RECEIVE_PACKET_FUNC *)
	X(AllocateSendPacket, WINTUN_ALLOCATE_SEND_PACKET_FUNC *)
	X(SendPacket, WINTUN_SEND_PACKET_FUNC *)
#undef X

	wintun_CreateAdapter = CreateAdapter;
	wintun_OpenAdapter = OpenAdapter;
	wintun_CloseAdapter = CloseAdapter;
	wintun_GetAdapterLUID = GetAdapterLUID;
	wintun_StartSession = StartSession;
	wintun_EndSession = EndSession;
	wintun_GetReadWaitEvent = GetReadWaitEvent;
	wintun_ReceivePacket = ReceivePacket;
	wintun_ReleaseReceivePacket = ReleaseReceivePacket;
	wintun_AllocateSendPacket = AllocateSendPacket;
	wintun_SendPacket = SendPacket;
	wintun_module = mod;
	return 0;

clean: {
	int errcode = GetLastError();
	FreeLibrary(mod);
	tuntap_log(TUNTAP_LOG_ERR, "Failed to resolve wintun.dll symbols");
	tuntap_win_log_error(TUNTAP_LOG_ERR, errcode);
	return -1;
}
}

void
tuntap_wintun_stop(struct device *dev)
{
	struct tuntap_wintun *ctx;

	ctx = dev->sys;
	if (ctx == NULL) {
		return;
	}
	if (ctx->session != NULL) {
		wintun_EndSession(ctx->session);
	}
	if (ctx->adapter != NULL) {
		wintun_CloseAdapter(ctx->adapter);
	}
	free(ctx);
	dev->sys = NULL;
	dev->tun_fd = TUNFD_INVALID_VALUE;
}

int
tuntap_wintun_start(struct device *dev, int tun)
{
	struct tuntap_wintun *ctx;
	WINTUN_ADAPTER_HANDLE adapter;
	wchar_t name[IF_NAMESIZE];

	if (wintun_load() == -1) {
		return -1;
	}

	if (tun != TUNTAP_ID_ANY && (tun < 0 || tun >= TUNTAP_ID_MAX)) {
		tuntap_log(TUNTAP_LOG_ERR, "Invalid parameter 'tun'");
		return -1;
	}

	if (tun == TUNTAP_ID_ANY) {
		(void)StringCchCopyW(name, _countof(name), WINTUN_ADAPTER_NAME);
	} else {
		(void)StringCchPrintfW(name, _countof(name), WINTUN_ADAPTER_NAME L"%d", tun);
	}

	adapter = wintun_CreateAdapter(name, WINTUN_ADAPTER_NAME, NULL);
	if (adapter == NULL && GetLastError() == ERROR_ALREADY_EXISTS) {
		/* Open an adapter created by someone else instead of failing */
		adapter = wintun_OpenAdapter(name);
	}
	if (adapter == NULL) {
		int errcode = GetLastError();
		tuntap_log(TUNTAP_LOG_ERR, "Failed to create wintun adapter");
		tuntap_win_log_error(TUNTAP_LOG_ERR, errcode);
		return -1;
	}

	ctx = calloc(1, sizeof(*ctx));
	if (ctx == NULL) {
		wintun_CloseAdapter(adapter);
		return -1;
	}
	ctx->adapter = adapter;
	wintun_GetAdapterLUID(adapter, &ctx->luid);

	ctx->session = wintun_StartSession(adapter, WINTUN_RING_CAPACITY);
	if (ctx->session == NULL) {
		int errcode = GetLastError();
		tuntap_log(TUNTAP_LOG_ERR, "Failed to start wintun session");
		tuntap_win_log_error(TUNTAP_LOG_ERR, errcode);
		wintun_CloseAdapter(adapter);
		free(ctx);
		return -1;
	}
	ctx->read_event = wintun_GetReadWaitEvent(ctx->session);

	if (ConvertInterfaceLuidToNameA(&ctx->luid, dev->if_name, sizeof(dev->if_name)) != NO_ERROR) {
		/* Non-fatal: the device works, only its name is unknown */
		tuntap_win_log_error(TUNTAP_LOG_WARN, GetLastError());
	}

	dev->sys = ctx;
	dev->tun_fd = (t_tun)ctx->read_event;
	return 0;
}

int
tuntap_wintun_set_admin(struct device *dev, int up)
{
	struct tuntap_wintun *ctx;
	MIB_IFROW ifrow;
	DWORD ifindex;

	ctx = dev->sys;
	if (ConvertInterfaceLuidToIndex(&ctx->luid, &ifindex) != NO_ERROR) {
		return -1;
	}

	ZeroMemory(&ifrow, sizeof(ifrow));
	ifrow.dwIndex = ifindex;
	if (GetIfEntry(&ifrow) != NO_ERROR) {
		return -1;
	}
	ifrow.dwAdminStatus = up ? MIB_IF_ADMIN_STATUS_UP : MIB_IF_ADMIN_STATUS_DOWN;
	if (SetIfEntry(&ifrow) != NO_ERROR) {
		int errcode = GetLastError();
		tuntap_log(TUNTAP_LOG_ERR, "Failed to set wintun interface state");
		tuntap_win_log_error(TUNTAP_LOG_ERR, errcode);
		return -1;
	}
	return 0;
}

int
tuntap_wintun_get_mtu(struct device *dev)
{
	struct tuntap_wintun *ctx;
	MIB_IPINTERFACE_ROW row;

	ctx = dev->sys;
	InitializeIpInterfaceEntry(&row);
	row.InterfaceLuid = ctx->luid;
	row.Family = AF_INET;
	if (GetIpInterfaceEntry(&row) != ERROR_SUCCESS) {
		return -1;
	}
	return (int)row.NlMtu;
}

/*
 * Wintun registers with NDIS at a fixed MTU and silently ignores the
 * MIB_IFROW.dwMtu written by SetIfEntry. The MTU the Windows IP stack
 * actually uses is the per-family MIB_IPINTERFACE_ROW.NlMtu, which is what
 * WireGuard sets (via SetIpInterfaceEntry). Read-modify-write the row so we
 * don't clobber the other fields.
 */
int
tuntap_wintun_set_mtu(struct device *dev, int mtu)
{
	struct tuntap_wintun *ctx;
	MIB_IPINTERFACE_ROW row;
	DWORD err;

	ctx = dev->sys;

	InitializeIpInterfaceEntry(&row);
	row.InterfaceLuid = ctx->luid;
	row.Family = AF_INET;
	err = GetIpInterfaceEntry(&row);
	if (err != ERROR_SUCCESS) {
		tuntap_win_log_error(TUNTAP_LOG_ERR, err);
		return -1;
	}
	row.NlMtu = (ULONG)mtu;
	/*
	 * GetIpInterfaceEntry reports a nonzero SitePrefixLength even for IPv4
	 * rows, but SetIpInterfaceEntry rejects that for AF_INET with
	 * ERROR_INVALID_PARAMETER. The site prefix is only meaningful for IPv6,
	 * so clear it before writing the row back.
	 */
	row.SitePrefixLength = 0;
	err = SetIpInterfaceEntry(&row);
	if (err != ERROR_SUCCESS) {
		tuntap_win_log_error(TUNTAP_LOG_ERR, err);
		return -1;
	}

	/* Best-effort: keep IPv6 in sync, but don't fail if it's disabled. */
	InitializeIpInterfaceEntry(&row);
	row.InterfaceLuid = ctx->luid;
	row.Family = AF_INET6;
	if (GetIpInterfaceEntry(&row) == ERROR_SUCCESS) {
		row.NlMtu = (ULONG)mtu;
		(void)SetIpInterfaceEntry(&row);
	}
	return 0;
}

static int
tuntap_wintun_set_ip(struct device *dev, ADDRESS_FAMILY family, void *addr, uint8_t prefixlen)
{
	struct tuntap_wintun *ctx;
	MIB_UNICASTIPADDRESS_ROW row;
	DWORD err;

	ctx = dev->sys;

	InitializeUnicastIpAddressEntry(&row);
	row.InterfaceLuid = ctx->luid;
	row.Address.si_family = family;
	row.OnLinkPrefixLength = prefixlen;
	if (family == AF_INET) {
		row.Address.Ipv4.sin_addr = *(t_tun_in_addr *)addr;
	} else {
		row.Address.Ipv6.sin6_addr = *(t_tun_in6_addr *)addr;
	}

	err = CreateUnicastIpAddressEntry(&row);
	if (err != ERROR_SUCCESS && err != ERROR_OBJECT_ALREADY_EXISTS) {
		tuntap_log(TUNTAP_LOG_ERR, "Failed to set wintun IP address");
		tuntap_win_log_error(TUNTAP_LOG_ERR, err);
		return -1;
	}
	return 0;
}

int
tuntap_wintun_set_ipv4(struct device *dev, t_tun_in_addr *s, uint32_t mask)
{
	uint32_t m;
	uint8_t prefixlen;

	/* Convert the network-ordered netmask to a prefix length */
	m = ntohl(mask);
	prefixlen = 0;
	while (m) {
		prefixlen += m & 1;
		m >>= 1;
	}
	return tuntap_wintun_set_ip(dev, AF_INET, s, prefixlen);
}

int
tuntap_wintun_set_ipv6(struct device *dev, t_tun_in6_addr *s, uint32_t mask)
{
	return tuntap_wintun_set_ip(dev, AF_INET6, s, (uint8_t)mask);
}

int
tuntap_wintun_read(struct device *dev, void *buf, size_t size, int timeout_ms)
{
	struct tuntap_wintun *ctx;
	DWORD timeout;

	ctx = dev->sys;
	timeout = (timeout_ms < 0) ? INFINITE : (DWORD)timeout_ms;

	for (;;) {
		DWORD plen;
		BYTE *packet;

		packet = wintun_ReceivePacket(ctx->session, &plen);
		if (packet != NULL) {
			size_t n;

			n = ((size_t)plen <= size) ? (size_t)plen : size;
			memcpy(buf, packet, n);
			wintun_ReleaseReceivePacket(ctx->session, packet);
			return (int)n;
		}

		switch (GetLastError()) {
		case ERROR_NO_MORE_ITEMS:
			/* Buffer exhausted: wait for more data or timeout */
			if (WaitForSingleObject(ctx->read_event, timeout) != WAIT_OBJECT_0) {
				return -1;
			}
			break;
		case ERROR_HANDLE_EOF:
			/* Adapter is terminating */
			return -1;
		default:
			tuntap_win_log_error(TUNTAP_LOG_ERR, GetLastError());
			return -1;
		}
	}
}

/*
 * Blocking read honouring the nonblocking flag: when the device has been
 * switched to nonblocking mode, even tuntap_read() must not wait.
 */
int
tuntap_wintun_read_blocking(struct device *dev, void *buf, size_t size)
{
	struct tuntap_wintun *ctx;

	ctx = dev->sys;
	return tuntap_wintun_read(dev, buf, size, ctx->nonblocking ? 0 : -1);
}

int
tuntap_wintun_write(struct device *dev, const void *buf, size_t size)
{
	struct tuntap_wintun *ctx;
	BYTE *packet;

	ctx = dev->sys;
	if (size == 0 || size > WINTUN_MAX_IP_PACKET_SIZE) {
		tuntap_log(TUNTAP_LOG_ERR, "Invalid parameter 'size'");
		return -1;
	}

	packet = wintun_AllocateSendPacket(ctx->session, (DWORD)size);
	if (packet == NULL) {
		int errcode = GetLastError();
		if (errcode != ERROR_BUFFER_OVERFLOW) {
			tuntap_win_log_error(TUNTAP_LOG_ERR, errcode);
		}
		return -1;
	}
	memcpy(packet, buf, size);
	wintun_SendPacket(ctx->session, packet);
	return (int)size;
}

int
tuntap_wintun_get_readable(struct device *dev)
{
	struct tuntap_wintun *ctx;

	ctx = dev->sys;
	/*
	 * Wintun cannot peek the pending byte count without consuming a
	 * packet. Report the MTU as an upper bound when data is pending,
	 * mirroring the Unix FIONREAD fallback, and 0 otherwise.
	 */
	if (WaitForSingleObject(ctx->read_event, 0) == WAIT_OBJECT_0) {
		return tuntap_wintun_get_mtu(dev);
	}
	return 0;
}

int
tuntap_wintun_set_nonblocking(struct device *dev, int set)
{
	((struct tuntap_wintun *)dev->sys)->nonblocking = (set != 0);
	return 0;
}
