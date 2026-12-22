/* Public domain - libtuntap test helpers
 *
 * Creating a wintun adapter requires an elevated (Administrator) process.
 * Tests that need a live TUN device call TEST_REQUIRE_ADMIN() at the top of
 * main(): when not elevated they print a NOTICE and exit with TEST_SKIP_EXIT,
 * which CTest reports as "Skipped" (see SKIP_RETURN_CODE in CMakeLists.txt).
 * On other platforms the macro is a no-op.
 */

#ifndef TUNTAP_TEST_ADMIN_H
#define TUNTAP_TEST_ADMIN_H

#include <stdio.h>

#define TEST_SKIP_EXIT 77

#if defined Windows

#include <windows.h>

static int
test_is_elevated(void)
{
	HANDLE token;
	TOKEN_ELEVATION elev;
	DWORD len;
	BOOL elevated;

	elevated = FALSE;
	if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
		if (GetTokenInformation(token, TokenElevation, &elev, sizeof elev, &len)) {
			elevated = elev.TokenIsElevated;
		}
		(void)CloseHandle(token);
	}
	return elevated ? 1 : 0;
}

#define TEST_REQUIRE_ADMIN()                                                                                                                                   \
	do {                                                                                                                                                   \
		if (!test_is_elevated()) {                                                                                                                     \
			fprintf(stderr, "NOTICE: skipped, requires administrator privileges\n");                                                               \
			return TEST_SKIP_EXIT;                                                                                                                 \
		}                                                                                                                                              \
	} while (0)

#else

#define TEST_REQUIRE_ADMIN() ((void)0)

#endif

#endif /* TUNTAP_TEST_ADMIN_H */
