// pin_renderer_check_test.c - host test of src/pin_renderer_check.h: the
// packaged dashboard's gate on the host's PIN_PGL_ABI table (docs/
// CONSOLE-UPDATE-PLAN.md, R3 / S1.3 / T7). A host with no renderer must be
// refused, so the console falls back to the previous dashboard instead of
// showing a blank screen. Built on the real SDK structs (pin_abi.h, pin_pgl.h).
//   cc -I../src -I$SDK/include pin_renderer_check_test.c -o pin_renderer_check_test && ./pin_renderer_check_test
// SPDX-License-Identifier: GPL-2.0-or-later
#include <stdio.h>
#include <string.h>
#include "pin_renderer_check.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static struct pin_pgl_api table;
static int asked_abi, asked_size;
static int no_table;                       // get_abi answers NULL for everything

static const struct pin_abi *fake_get_abi(uint32_t major, uint32_t min_size)
{
    asked_abi = (int)major; asked_size = (int)min_size;
    if (no_table) return NULL;
    return major == PIN_PGL_ABI ? (const struct pin_abi *)&table : NULL;
}

// A boot block with get_abi at its real offset (not the first field).
static struct pin_boot boot;
static struct pin_boot *boot_with(void)
{
    memset(&boot, 0, sizeof boot);
    boot.get_abi = fake_get_abi;
    return &boot;
}

static void good_table(void)
{
    memset(&table, 0, sizeof table);
    table.abi_major = PIN_PGL_ABI;
    table.abi_minor = 0;
    table.size = (uint32_t)sizeof table;
    table.open = (const void *)1;          // any non-NULL entry
}

int main(void)
{
    struct pin_boot no_abi;
    memset(&no_abi, 0, sizeof no_abi);

    // no boot block, and a boot block with no get_abi
    CHECK(!pin_renderer_ok(NULL), "no boot block is refused");
    CHECK(!pin_renderer_ok(&no_abi), "a boot block with no get_abi is refused");

    // get_abi answers nothing (an older host: no PIN_PGL_ABI at all)
    no_table = 1;
    struct pin_boot *b = boot_with();
    CHECK(!pin_renderer_ok(b), "a host with no PIN_PGL_ABI table is refused");
    CHECK(asked_abi == (int)PIN_PGL_ABI, "asks for PIN_PGL_ABI, asked %d", asked_abi);
    CHECK(asked_size == (int)sizeof(struct pin_pgl_api), "asks for the size pgl asks, asked %d", asked_size);

    // a table for another ABI (a future "PGL" 2)
    no_table = 0; good_table();
    table.abi_major = PIN_PGL_ABI + 1;
    CHECK(!pin_renderer_ok(b), "a table for another abi_major is refused");

    // a table too small for the entries we call: one entry short of what pgl
    // itself requires (pgl_client.c api())
    good_table();
    table.size = (uint32_t)(sizeof(struct pin_pgl_api) - sizeof(void *));
    CHECK(!pin_renderer_ok(b), "a table one entry too small for struct pin_pgl_api is refused");
    table.size = (uint32_t)sizeof(struct pin_pgl_api);
    CHECK(pin_renderer_ok(b), "a table exactly as big as pgl asks for is accepted");

    // a table with no open()
    good_table();
    table.open = NULL;
    CHECK(!pin_renderer_ok(b), "a table with no open() is refused");

    // a valid table
    good_table();
    CHECK(pin_renderer_ok(b), "a valid table is accepted");

    // pgl opened a renderer?
    CHECK(!pin_renderer_opened(NULL), "no renderer string means pgl did not open");
    CHECK(!pin_renderer_opened(""), "an empty renderer string means pgl did not open");
    CHECK(!pin_renderer_opened(PIN_PGL_RENDERER_NONE), "pgl's own answer means it did not open");
    CHECK(pin_renderer_opened("V3D 4.2"), "the host's renderer means it opened");
    CHECK(pin_renderer_opened("soft"), "the software reference means it opened");

    // the exit code: negative (a crash, not a clean quit) and not LOADER_HUNG
    CHECK(PIN_RENDERER_EXIT < 0, "the exit code is negative: %d", PIN_RENDERER_EXIT);
    CHECK(PIN_RENDERER_EXIT != (-10), "the exit code is not LOADER_HUNG (-10): %d", PIN_RENDERER_EXIT);

    printf(fails ? "%d check(s) failed\n" : "all checks passed\n", fails);
    return fails ? 1 : 0;
}