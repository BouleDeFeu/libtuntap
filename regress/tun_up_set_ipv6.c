/* Public domain - Tristan Le Guern <tleguern@bouledef.eu> */

#include <sys/types.h>

#include <stdio.h>
#if defined Windows
#include <windows.h>
#endif

#include "test_admin.h"
#include "tuntap.h"

int
main(void)
{
	struct device *dev;

	TEST_REQUIRE_ADMIN();
	dev = tuntap_init();
	if (tuntap_start(dev, TUNTAP_MODE_TUNNEL, TUNTAP_ID_ANY) == -1) {
		return 1;
	}

	if (tuntap_up(dev) == -1) {
		return 1;
	}

	if (tuntap_set_ip(dev, "fe80:1:2:3:4:5:6:7", 64) == -1) {
		return 1;
	}

	tuntap_destroy(dev);
	return 0;
}
