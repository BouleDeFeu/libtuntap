# Windows / Wintun work — handoff notes

Status snapshot as of this writing. Intended for the next agent (or human)
picking up the Windows support and the integration test harness.

Repo layout recap:

- Windows backend — **split into a dispatch layer + two backends** (was one
  ~900-line `tuntap-windows.c`), mirroring the Unix `tuntap-unix*.c` layout:
  - `tuntap-windows.c` — thin public-API dispatch. Routes each call on
    `dev->sys != NULL` (wintun) vs `== NULL` (TAP); holds the portable
    stubs, the `tuntap_sys_*` hooks called from `tuntap.c`, and the shared
    `tuntap_win_log_error()` helper.
  - `tuntap-windows-wintun.c` — **Wintun backend** for `TUNTAP_MODE_TUNNEL`
    (layer 3). `wintun.dll` loaded at runtime via `LoadLibraryExW` +
    `GetProcAddress` (no link-time dependency).
  - `tuntap-windows-tap.c` — **Legacy OpenVPN TAP backend** for
    `TUNTAP_MODE_ETHERNET` (layer 2). Opens
    `\\.\Global\<NetCfgInstanceId>.tap`, uses the TAP ioctls + overlapped I/O.
  - `tuntap-windows.h` — private backend interface (not installed).
- `cmake/wintun.cmake` — **shared module, single source of truth for the
  pinned wintun** (0.14.1, SHA256
  `07c256185d6ee3652e09fa55c0b673e2624b565e02c4b9091c79ca7d2f24ef51`).
  `tuntap_setup_wintun()` FetchContent-downloads it at configure time and
  sets `WINTUN_DIR` / `WINTUN_ARCH` / `WINTUN_DLL`. Used by both the root and
  regress builds. The old vendored `wintun/` copy was **removed** (redundant).
  Offline: pre-set `WINTUN_DIR` or `-DFETCHCONTENT_SOURCE_DIR_WINTUN=<path>`.
- `regress/tun_icmp_echo.c` — new integration test (untracked in git).
- `regress/CMakeLists.txt` — calls the shared wintun module (inherits
  `WINTUN_DIR` from the parent, or fetches it when built standalone) and
  copies `wintun.dll` next to each test binary.
- Build trees are **not** kept in the repo (all gitignored). Configure fresh
  with `cmake -B build -DBUILD_TESTING=ON`; wintun downloads automatically.

## Current state of the integration test

`regress/tun_icmp_echo.c` was run on this machine:

```
ctest -C RelWithDebInfo -R tun_icmp_echo
→ FAILED: "Failed to create wintun adapter / Access is denied."
```

### Diagnosis (verified on this machine)

- `sc query wintun` → service exists, START_TYPE = DEMAND_START, STATE = STOPPED.
- `C:\Windows\System32\drivers\wintun.sys` → **does not exist**.
- Current user is **not** an administrator (`whoami /groups` shows no
  Administrators group; `net session` → System error 5).

`WintunCreateAdapter` must start the kernel driver, which requires
elevation and a present `wintun.sys`. The bundled `wintun.dll` itself loads
fine — the failure is purely environmental, not a code bug.

### To get the test green

Run from an **elevated** prompt (the prebuilt wintun.dll self-installs the
driver on first use when elevated):

```
:: as Administrator
cd OneDrive\Sources\libtuntap\build
ctest -C RelWithDebInfo -R tun_icmp_echo
```

Alternative: extract wintun-0.14.1.zip and copy `wintun.sys` to
`C:\Windows\System32\drivers\` manually, then `sc start wintun`.

Longer term: make the test skip gracefully — **DONE**: `regress/test_admin.h`
provides `TEST_REQUIRE_ADMIN()` (checks the process token for elevation on
Windows, no-op elsewhere). All 14 wintun-device tests call it at the top of
main() and exit 77 with a NOTICE when unprivileged; CMake sets
`SKIP_RETURN_CODE 77` so CTest reports them Skipped. Unprivileged runs now
give 26 passed / 14 skipped / 1 failed (`tap_start_unit0` — this machine has
TAP units 1 and 2 only, no unit 0).

## Next feature goal: two-interface relay harness

Current `tun_icmp_echo.c` uses **one** tun device: main thread pings
10.6.7.8 via the OS stack, a responder thread reads from the device and
answers ICMP in place. This proves the wintun read/write path works through
the real OS stack, but it is not the intended "mini VPN" topology.

Planned harness (per project owner):

1. Create **two** tun devices (dev A, dev B) with wintun.
2. Assign addresses (e.g. A: 10.6.7.7/24, B: 10.6.7.8/24 — or a dedicated
   pair per test run to avoid collisions), bring both up.
3. Thread relay A→B: `tuntap_read(A)` → `tuntap_write(B)`; same for B→A.
4. Inject traffic (raw ICMP socket on Unix / `IcmpSendEcho2` on Windows, or
   just write crafted packets into A) and assert the peer side receives it.

Design notes for the relay:

- `tuntap_read_tm(dev, buf, size, timeout_ms)` is the portable blocking
  read with timeout; it exists for both backends. Use a modest timeout
  (e.g. 500 ms) and a stop flag so threads can exit.
- On Windows the read event is `tuntap_get_fd(dev)` (a HANDLE); on Unix it
  is the tun fd. Don't mix select()/WaitForSingleObject() semantics blindly.
- The responder thread in the current test uses `volatile int stop_flag`;
  prefer `_Atomic`/`std::atomic` (or an InterlockedExchange on Windows) if
  touching it.
- Two adapters at once: `WintunCreateAdapter` with distinct names, and the
  `TUNTAP_ID_ANY`/`tuntap_start(dev, TUNTAP_MODE_TUNNEL, TUNTAP_ID_ANY)`
  path already handles name suffixing ("libtuntap%d"). Note the
  `ERROR_ALREADY_EXISTS` fallback opens an existing adapter instead of
  failing — fine for single-device tests, but for the two-device harness
  make sure the names don't collide across runs; consider cleaning stale
  adapters (`WintunCloseAdapter` removes adapters created by us).
- IP assignment: `tuntap_set_ip` uses `CreateUnicastIpAddressEntry`;
  `ERROR_OBJECT_ALREADY_EXISTS` is tolerated. On re-runs without adapter
  teardown you may need `DeleteUnicastIpAddressEntry` first, or rely on the
  existing-entry tolerance.

## Known code issues in `tuntap-windows.c` (found during review)

Pre-existing and/or new — worth fixing regardless of the harness work:

1. **`formated_error()` leaks.** ~~`FormatMessage(FORMAT_MESSAGE_ALLOCATE_BUFFER)`
   allocates a buffer that is returned to the caller and never `LocalFree`'d.
   Every error path leaks. Also `va_list args = NULL;` before `va_start` is
   technically invalid (just declare `va_list args;`).~~
   **FIXED**: replaced with `log_windows_error(level, errcode)`, which formats
   via `FormatMessageW`, converts UTF-16 → UTF-8, logs, and `LocalFree`s.
   This also fixed a latent bug: the old code cast `LPWSTR` to `const char *`,
   so every error message printed as its first character only (e.g. "A"
   instead of "Access is denied."). All 24 call sites updated; verified with
   a clean MSVC build + ctest (31/41 pass; the 10 failures are environmental:
   9 need elevation, `tap_start_unit0` needs a unit-0 TAP adapter — this
   machine only has units 1 and 2).
2. **`reg_query()` leaks `deviceids`** on its early-return (NULL) paths —
   ~~the single `malloc(sizeof(char *))` + sentinel is never freed when the
   function returns NULL after `RegOpenKeyEx`/`RegQueryInfoKey` failure.~~
   **FIXED**: all three early-return paths now `free(deviceids)`; the two
   post-`RegOpenKeyEx` paths also `RegCloseKey(adapters)` (a handle leak not
   noted in the original review). Added a NULL guard on the initial malloc.
   `sub_keys <= 0` simplified to `== 0` (DWORD is unsigned).
   (The happy path is fine: the caller frees each entry and the array.)
3. **`wintun_load()` partial-failure state.** ~~If `GetProcAddress` fails
   midway, previously-set function pointers stay populated while
   `wintun_module` remains NULL.~~ **FIXED**: symbols are resolved into
   locals (typed casts, no more `*(FARPROC *)&` aliasing hack) and the
   globals are only assigned after all eleven resolve successfully.
4. **`tuntap_wintun_start()`:**
   - ~~`ConvertInterfaceLuidToNameA` return value unchecked~~ **FIXED**:
     now checked; failure logs a WARN (non-fatal, device still works).
   - Ring capacity fixed at 4 MiB (`WINTUN_RING_CAPACITY 0x400000`); fine,
     but a tunable would be nicer. (still open)
5. **Unsupported-by-design stubs** — **PARTLY FIXED**: `tuntap_set_mtu`
   and `tuntap_get_mtu` (wintun), `tuntap_get_readable` (wintun: 0-ms wait
   on the read event; returns MTU as upper bound when data pending — wintun
   can't peek byte counts — mirroring the Unix FIONREAD fallback; TAP still
   stub), and `tuntap_set_nonblocking` (wintun: flag in `struct tuntap_wintun`,
   `tuntap_read` uses a 0-ms timeout when set; TAP still stub) are now
   implemented. Remaining stubs: `tuntap_set_hwaddr` (L3 device, no MAC —
   probably permanent), `tuntap_set_debug`, `tuntap_set_descr`,
   `tuntap_get_descr` (feasible via `SetIfEntry2`/`MIB_IF_ROW2.Alias`),
   `tuntap_set_ifname` (rename needs registry tricks).

   **MTU mechanism (important, verified elevated):** wintun registers with
   NDIS at a fixed MTU and *silently ignores* `SetIfEntry`/`MIB_IFROW.dwMtu`
   (the call returns success but nothing changes — this was the first,
   wrong implementation). The MTU the Windows IP stack actually uses is the
   per-family `MIB_IPINTERFACE_ROW.NlMtu`, set via
   `GetIpInterfaceEntry` → modify → `SetIpInterfaceEntry` (this is what
   WireGuard does). Both `tuntap_wintun_get_mtu` and `tuntap_wintun_set_mtu`
   now use `NlMtu` (AF_INET primary, AF_INET6 best-effort) so set/get
   round-trip. **Gotcha:** `GetIpInterfaceEntry` returns a nonzero
   `SitePrefixLength` (64) even for IPv4 rows, and `SetIpInterfaceEntry`
   rejects that for `AF_INET` with `ERROR_INVALID_PARAMETER` (87). The
   setter must zero `row.SitePrefixLength` before writing back. Confirmed:
   `tun_set_get_mtu` now passes elevated (set 1400 → get 1400).
   Note: stale `WILL_FAIL` marks removed for `tun_set_get_mtu`,
   `tun_set_hwaddr*` (the binaries encode the expected failure themselves)
   and overridden for `tun_set_ipv6_up`/`tun_up_set_ipv6` (wintun does IPv6).
   **These need an elevated run to verify.**
6. **`tuntap_read`/`tuntap_read_tm`/`tuntap_write*` duplicated overlapped
   boilerplate** — **FIXED**: single `tuntap_tap_io(dev, buf, size,
   timeout_ms, is_write)` helper; the four public functions are thin
   dispatchers (blocking = timeout -1). Also fixed two latent bugs in the
   old blocking paths: `GetOverlappedResult` failure logged a stale
   `errcode`, and the blocking read waited on an already-completed
   overlapped.
7. **`TUNTAP_LOG_ERR 0x0016`** ~~in `tuntap.h` looks like a typo for 0x0010~~
   **FIXED**: now `0x0010`. Verified safe: levels are used as plain switch
   values, no bitmask filtering anywhere; `log_callback*` tests don't
   depend on the numeric value; no copies of the constant in bindings/.
   (bit sequence: NONE 0, DEBUG 1, INFO 2, NOTICE 4, WARN 8, ERR 16 = 0x10)

## README / docs drift

**FIXED**: `README.md` now lists Windows under Supported Systems (TUN via
wintun, TAP via tap-windows), removed it from Current Porting Efforts, and
the "Notes for Windows users" section describes both backends and the
elevation requirement.

## Git state at time of writing

- Branch state: last commit `370a05e` (Merge PR #89, remove-if-namesize).
- ~58 dirty paths: regress tests renamed (test*.c → descriptive names),
  CMakeLists.txt + regress/CMakeLists.txt heavily modified (shared wintun
  module, per-test DLL copy, TIMEOUT for tun_icmp_echo), Windows backend
  split into dispatch + wintun + tap files. Untracked: the new
  `tuntap-windows-*.{c,h}`, `cmake/wintun.cmake`, `regress/tun_icmp_echo.c`,
  `regress/test_admin.h`, `.gitignore`, this doc. All build/install trees
  were removed and are gitignored.
- Suggested next commit boundary: rename/regress CMake rework as one
  commit; wintun backend split + `cmake/wintun.cmake` module as another;
  tun_icmp_echo test + skip helper as a third. Keep `build*/` out of git —
  **done**: a `.gitignore` now excludes `build*/`, `install*/`,
  `regress_build*/` and common IDE/build artifacts.

## Quick verification checklist for the next agent

1. `cmake -B build -DBUILD_TESTING=ON` — wintun is fetched automatically by
   `cmake/wintun.cmake` (pinned 0.14.1); no vendored copy is needed.
2. `cmake --build build --config RelWithDebInfo`
3. Unprivileged: `ctest -C RelWithDebInfo` → 26 passed, 14 skipped,
   1 failed (`tap_start_unit0`, needs a unit-0 TAP adapter).
4. Elevated: `ctest -C RelWithDebInfo` → **VERIFIED**: 41/42 pass. The 14
   skipped tests run for real; `tun_icmp_echo` (real ping through the OS
   stack) and `tun_set_get_mtu` both pass. Only `tap_start_unit0` fails
   (needs a unit-0 TAP adapter; this machine has units 1 and 2).
   To launch elevated from a non-admin shell (prompts UAC):
   `powershell -Command "Start-Process cmd -Verb RunAs -ArgumentList '/c','<path>\run-elevated.cmd'"`
   where the .cmd cds to the build dir and runs ctest, redirecting to a log.
5. Then implement the two-interface relay test (`regress/tun_relay.c`
   suggested name) following the design notes above; use
   `TEST_REQUIRE_ADMIN()` from `test_admin.h` + `SKIP_RETURN_CODE 77`.