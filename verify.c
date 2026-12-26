// Compiled only for the isolated preflight. Exercises the installed library, not a copy of the filter.
#define _GNU_SOURCE
#include <assert.h>
#include <link.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <sys/prctl.h>
#include <uchar.h>
#include <unistd.h>
#include "layout.h"

static uintptr_t base;
static int locate(struct dl_phdr_info *image, size_t size, void *unused) {
    (void)size; (void)unused;
    if (*image->dlpi_name) return 0;
    base = image->dlpi_addr;
    return 1;
}

enum Dialog { Private, Group, Broadcast, Supergroup };
static void trial(const char16_t *name, enum Dialog dialog, int as_channel, int album, int want) {
    uintptr_t author[160] = {0}, item[128] = {0}, view[256] = {0}, empty[128] = {0};
    uintptr_t history[128] = {0}, chat[160] = {0};
    int refs = 5;
    struct { int *owner; const char16_t *text; intptr_t size; } str = {&refs, name, 0};
    if (name) {
        while (name[str.size]) ++str.size;
        author[0x250 / 8] = (uintptr_t)&str;
        author[0x258 / 8] = (uintptr_t)(&str + 1);
    }
    author[1] = 12345UL | (as_channel ? 2UL << 48 : 0);
    chat[1] = 23456UL | ((dialog == Supergroup ? 2UL : (uintptr_t)dialog) << 48);
    if (dialog == Supergroup) chat[0x1f0 / 8] = 0x200;
    history[HISTORY_PEER / 8] = (uintptr_t)chat;
    item[0x10 / 8] = (uintptr_t)history;
    item[0x18 / 8] = (uintptr_t)author;
    view[0] = base + TABLE;
    view[0x40 / 8] = (uintptr_t)item;
    empty[0] = (uintptr_t)(empty + 1);
    view[0x18 / 8] = (uintptr_t)empty;
    int cached = 53;
    memcpy((char *)view + 0x14, &cached, sizeof(cached));
    unsigned char *flags = (unsigned char *)view + FLAGS;
    if (album) *flags |= HIDDEN_BIT;
    // Telegram's own countCurrentSize dispatches to Message::performCountCurrentSize.
    uint64_t (*layout)(void *, int) = (void *)(base + COUNT);
    _Bool (*hidden)(void *) = (void *)(base + HIDDEN);
    for (int pass = 0; pass < 2; ++pass) {
        if (pass && !album) *flags &= ~HIDDEN_BIT; // refreshMedia
        uint64_t result = layout(view, -1); // Telegram returns the cached height for narrow widths
        assert(hidden(view) == want);
        assert((result >> 32) == (want ? 0 : 53));
        if (want) assert(layout(view, 720) == 720);
        assert(refs == 5);
    }
}

__attribute__((constructor)) static void verify(void) {
    prctl(PR_SET_DUMPABLE, 0);
    char path[64];
    if (readlink("/proc/self/exe", path, sizeof(path)) != 9 || memcmp(path, "/Telegram", 9)) _exit(20);
    if (dl_iterate_phdr(locate, NULL) != 1 || *(uintptr_t *)(base + SIZE_SLOT) == base + SIZE) _exit(21);
    trial(u"demo_user", Supergroup, 0, 0, 1);
    trial(u"DeMo_UsEr", Group, 0, 0, 1);
    trial(u"other_target", Group, 0, 0, 1);
    trial(u"demo_useX", Supergroup, 0, 0, 0);
    trial(u"demo_user2", Group, 0, 0, 0);
    trial(NULL, Group, 0, 0, 0);
    trial(u"demo_user", Private, 0, 0, 0);
    trial(u"demo_user", Broadcast, 0, 0, 0);
    trial(u"demo_user", Supergroup, 1, 0, 0);
    trial(u"demo_user", Group, 0, 1, 1);
    trial(u"other", Supergroup, 0, 1, 1);
    puts("OK: 11 isolated layout cases, including second pass after media refresh");
    fflush(stdout);
    _exit(0);
}
