/* Public domain - libtuntap integration test
 *
 * Create a tun device, assign 10.6.7.7/24 to it and bring it up.
 * A responder thread reads packets from the device and answers ICMP
 * echo requests destined to 10.6.7.8. The main thread then sends a
 * real ping to 10.6.7.8 through the OS network stack: the request
 * must come out of the device (tuntap_read) and the crafted reply
 * must be accepted by the stack (tuntap_write).
 */

#include <sys/types.h>

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined Windows
/* Windows headers are import-order dependent, disable reorder */
/* clang-format off */
#include <winsock2.h>
#include <windows.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <icmpapi.h>
/* clang-format on */
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#include "test_admin.h"
#include "tuntap.h"

#define TUN_ADDR "10.6.7.7"
#define PEER_ADDR "10.6.7.8"
#define PEER_PREFIX 24
#define PAYLOAD "libtuntap-integration"
#define PING_ATTEMPTS 3
#define PING_TIMEOUT_MS 2000
#define READ_TIMEOUT_MS 500

#define IPPROTO_ICMP_VALUE 1
#define ICMP_TYPE_ECHO_REQUEST 8
#define ICMP_TYPE_ECHO_REPLY 0

#pragma pack(push, 1)
struct ipv4_hdr {
	uint8_t ver_ihl;
	uint8_t tos;
	uint16_t len;
	uint16_t id;
	uint16_t off;
	uint8_t ttl;
	uint8_t proto;
	uint16_t sum;
	uint32_t src;
	uint32_t dst;
};

struct icmp_echo {
	uint8_t type;
	uint8_t code;
	uint16_t sum;
	uint16_t id;
	uint16_t seq;
};
#pragma pack(pop)

static struct device *shared_dev;
static volatile int stop_flag;
static uint32_t peer_addr; /* network byte order */

static uint16_t
icmp_checksum(const void *data, size_t len)
{
	const uint8_t *p = data;
	uint32_t sum = 0;

	while (len > 1) {
		sum += (uint16_t)(p[0] | (p[1] << 8));
		p += 2;
		len -= 2;
	}
	if (len == 1) {
		sum += p[0];
	}
	while (sum >> 16) {
		sum = (sum & 0xffff) + (sum >> 16);
	}
	return (uint16_t)~sum;
}

/*
 * Answer an ICMP echo request for PEER_ADDR by turning it into an
 * echo reply, in place. Swapping src and dst does not invalidate the
 * IPv4 header checksum (the one's complement sum is commutative).
 */
static void
handle_packet(void *buf, size_t len)
{
	struct ipv4_hdr *ip = buf;
	struct icmp_echo *icmp;
	size_t ihl;

	if (len < sizeof(*ip)) {
		return;
	}
	if ((ip->ver_ihl >> 4) != 4) {
		return;
	}
	if (ip->proto != IPPROTO_ICMP_VALUE) {
		return;
	}
	ihl = (ip->ver_ihl & 0x0f) * 4;
	if (len < ihl + sizeof(*icmp)) {
		return;
	}
	icmp = (struct icmp_echo *)((char *)buf + ihl);
	if (icmp->type != ICMP_TYPE_ECHO_REQUEST) {
		return;
	}
	if (ip->dst != peer_addr) {
		return;
	}

	ip->dst = ip->src;
	ip->src = peer_addr;
	icmp->type = ICMP_TYPE_ECHO_REPLY;
	icmp->sum = 0;
	icmp->sum = icmp_checksum(icmp, len - ihl);

	(void)tuntap_write(shared_dev, buf, len);
}

#if defined Windows
static DWORD WINAPI
responder(LPVOID arg)
#else
static void *
responder(void *arg)
#endif
{
	static char buf[0xFFFF];

	(void)arg;
	for (;;) {
		int n;

		if (stop_flag) {
			break;
		}
		n = tuntap_read_tm(shared_dev, buf, sizeof buf, READ_TIMEOUT_MS);
		if (n <= 0) {
			continue;
		}
		handle_packet(buf, (size_t)n);
	}
#if defined Windows
	return 0;
#else
	return NULL;
#endif
}

#if defined Windows
static int
send_ping(void)
{
	HANDLE icmp;
	IPAddr dst;
	int ret = -1;
	int attempt;

	if (inet_pton(AF_INET, PEER_ADDR, &dst) != 1) {
		return -1;
	}
	icmp = IcmpCreateFile();
	if (icmp == INVALID_HANDLE_VALUE) {
		return -1;
	}

	for (attempt = 0; attempt < PING_ATTEMPTS; attempt++) {
		char reply[sizeof(ICMP_ECHO_REPLY) + sizeof(PAYLOAD) + 8];
		DWORD n;

		n = IcmpSendEcho2(icmp, NULL, NULL, NULL, dst, PAYLOAD, sizeof(PAYLOAD), NULL, reply, sizeof(reply), PING_TIMEOUT_MS);
		if (n >= 1) {
			ICMP_ECHO_REPLY *echo = (ICMP_ECHO_REPLY *)reply;

			if (echo->Status == IP_SUCCESS && echo->Address == dst && echo->DataSize == sizeof(PAYLOAD) &&
			    memcmp(echo->Data, PAYLOAD, sizeof(PAYLOAD)) == 0) {
				ret = 0;
				break;
			}
		}
	}

	(void)IcmpCloseHandle(icmp);
	return ret;
}
#else
static int
send_ping(void)
{
	int sock;
	int ret = -1;
	struct sockaddr_in dst;
	struct timeval tv;
	uint16_t id;
	uint16_t seq;

	sock = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
	if (sock == -1) {
		return -1;
	}
	tv.tv_sec = PING_TIMEOUT_MS / 1000;
	tv.tv_usec = (PING_TIMEOUT_MS % 1000) * 1000;
	(void)setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

	memset(&dst, 0, sizeof dst);
	dst.sin_family = AF_INET;
	dst.sin_addr.s_addr = peer_addr;

	id = (uint16_t)(getpid() & 0xffff);
	for (seq = 0; seq < PING_ATTEMPTS; seq++) {
		char pkt[sizeof(struct icmp_echo) + sizeof(PAYLOAD)];
		struct icmp_echo *req = (struct icmp_echo *)pkt;

		req->type = ICMP_TYPE_ECHO_REQUEST;
		req->code = 0;
		req->id = htons(id);
		req->seq = htons(seq);
		req->sum = 0;
		memcpy(pkt + sizeof(*req), PAYLOAD, sizeof(PAYLOAD));
		req->sum = icmp_checksum(pkt, sizeof pkt);

		if (sendto(sock, pkt, sizeof pkt, 0, (struct sockaddr *)&dst, sizeof dst) == -1) {
			continue;
		}

		for (;;) {
			char buf[0xFFFF];
			struct sockaddr_in from;
			socklen_t fromlen = sizeof from;
			struct ipv4_hdr *ip = (struct ipv4_hdr *)buf;
			struct icmp_echo *rep;
			size_t ihl, dlen;
			ssize_t n;

			n = recvfrom(sock, buf, sizeof buf, 0, (struct sockaddr *)&from, &fromlen);
			if (n <= 0) {
				break; /* timeout: try the next sequence number */
			}
			if ((size_t)n < sizeof(*ip)) {
				continue;
			}
			ihl = (ip->ver_ihl & 0x0f) * 4;
			if ((size_t)n < ihl + sizeof(*rep)) {
				continue;
			}
			rep = (struct icmp_echo *)(buf + ihl);
			if (rep->type != ICMP_TYPE_ECHO_REPLY) {
				continue;
			}
			if (rep->id != htons(id) || rep->seq != htons(seq)) {
				continue;
			}
			if (from.sin_addr.s_addr != dst.sin_addr.s_addr) {
				continue;
			}
			dlen = (size_t)n - ihl - sizeof(*rep);
			if (dlen == sizeof(PAYLOAD) && memcmp(rep + 1, PAYLOAD, sizeof(PAYLOAD)) == 0) {
				ret = 0;
				goto clean;
			}
		}
	}

clean:
	(void)close(sock);
	return ret;
}
#endif

int
main(void)
{
	struct device *dev;
	int ret = 1;
#if defined Windows
	HANDLE thread;
#else
	pthread_t thread;
#endif

	TEST_REQUIRE_ADMIN();
	dev = tuntap_init();
	if (tuntap_start(dev, TUNTAP_MODE_TUNNEL, TUNTAP_ID_ANY) == -1) {
		goto clean;
	}
	if (tuntap_set_ip(dev, TUN_ADDR, PEER_PREFIX) == -1) {
		goto clean;
	}
	if (tuntap_up(dev) == -1) {
		goto clean;
	}

	if (inet_pton(AF_INET, PEER_ADDR, &peer_addr) != 1) {
		goto clean;
	}

	shared_dev = dev;
	stop_flag = 0;
#if defined Windows
	thread = CreateThread(NULL, 0, responder, NULL, 0, NULL);
	if (thread == NULL) {
		goto clean;
	}
#else
	if (pthread_create(&thread, NULL, responder, NULL) != 0) {
		goto clean;
	}
#endif

	if (send_ping() == 0) {
		fprintf(stderr, "tun connectivity: OK\n");
		ret = 0;
	} else {
		fprintf(stderr, "tun connectivity: FAILED\n");
	}

	stop_flag = 1;
#if defined Windows
	(void)WaitForSingleObject(thread, 10000);
	(void)CloseHandle(thread);
#else
	(void)pthread_join(thread, NULL);
#endif

clean:
	tuntap_destroy(dev);
	return ret;
}
