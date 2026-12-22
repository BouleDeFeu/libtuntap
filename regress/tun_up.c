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
	int ret;
	struct device *dev;

	ret = 0;
	TEST_REQUIRE_ADMIN();
	dev = tuntap_init();
	if (tuntap_start(dev, TUNTAP_MODE_TUNNEL, TUNTAP_ID_ANY) == -1) {
		ret = 1;
		goto clean;
	}

	if (tuntap_up(dev) == -1) {
		ret = 1;
	}

clean:
	tuntap_destroy(dev);
	return ret;
}
