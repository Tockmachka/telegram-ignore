#define _GNU_SOURCE
#include <link.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <uchar.h>
#include <unistd.h>
#include "layout.h"

// Linux x86-64, Qt 6: QSize is returned in one register. QString uses sret.
typedef struct { void *owner; const char16_t *text; intptr_t size; } String;
typedef uint64_t (*SizeFn)(void *, int);
static uintptr_t base;
static char *names[128];
static size_t count;
#define METHOD(offset, result, ...) ((result (*)(__VA_ARGS__))(base + (offset)))

static bool matches(const String *name) {
    if (!name->text || name->size < 1 || name->size > 32) return false;
    for (size_t i = 0; i < count; ++i) {
        const char *target = names[i];
        if (strlen(target) != (size_t)name->size) continue;
        intptr_t j = 0;
        for (; j < name->size; ++j) {
            char16_t c = name->text[j];
            if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
            if (c != (unsigned char)target[j]) break;
        }
        if (j == name->size) return true;
    }
    return false;
}

static bool ignored(void *view) {
    void *item = METHOD(DATA, void *, void *)(view);
    void *history = METHOD(HISTORY, void *, void *)(item);
    void *chat;
    memcpy(&chat, (char *)history + HISTORY_PEER, sizeof(chat));
    if (!METHOD(AS_CHAT, void *, void *)(chat) && !METHOD(MEGAGROUP, bool, void *)(chat)) return false;
    void *author = METHOD(AUTHOR, void *, void *)(item);
    if (!METHOD(AS_USER, void *, void *)(author)) return false;
    String username = {0};
    METHOD(USERNAME, void *, String *, void *)(&username, author);
    bool result = matches(&username);
    METHOD(DESTROY, void, String *)(&username);
    return result;
}

static uint64_t filter_size(void *view, int width) {
    // Never unhide an album child. refreshMedia() resets this flag; reapply on resize.
    unsigned char *flags = (unsigned char *)view + FLAGS;
    if (!(*flags & HIDDEN_BIT) && ignored(view)) *flags |= HIDDEN_BIT;
    return METHOD(SIZE, uint64_t, void *, int)(view, width);
}

static int main_image(struct dl_phdr_info *image, size_t size, void *unused) {
    (void)size; (void)unused;
    if (*image->dlpi_name) return 0;
    static const unsigned char note[] = BUILD_NOTE;
    for (int i = 0; i < image->dlpi_phnum; ++i) {
        const ElfW(Phdr) *ph = image->dlpi_phdr + i;
        if (ph->p_type != PT_NOTE) continue;
        if (memmem((void *)(image->dlpi_addr + ph->p_vaddr), ph->p_filesz, note, sizeof(note))) {
            base = image->dlpi_addr;
            return 1;
        }
    }
    return -1;
}

static bool install(void) {
    if (dl_iterate_phdr(main_image, NULL) != 1) return false;
    SizeFn *slot = (SizeFn *)(base + SIZE_SLOT);
    if (*slot != (SizeFn)(base + SIZE)) return false;
    long page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0) return false;
    void *page = (void *)((uintptr_t)slot & ~((uintptr_t)page_size - 1));
    // Only the Message layout slot in the private, non-executable RELRO page.
    if (mprotect(page, page_size, PROT_READ | PROT_WRITE)) return false;
    *slot = filter_size;
    if (mprotect(page, page_size, PROT_READ)) {
        *slot = (SizeFn)(base + SIZE);
        return false;
    }
    return true;
}

__attribute__((constructor)) static void activate(void) {
    const char *list = getenv("TG_IGNORE_NAMES");
    if (!list) return;
    char *copy = strdup(list);
    unsetenv("TG_IGNORE_NAMES");
    unsetenv("LD_PRELOAD"); // Do not load this library in helpers, browser or updater.
    char *rest = copy, *name;
    while (rest && count < sizeof(names) / sizeof(*names) && (name = strsep(&rest, ","))) {
        if (*name) names[count++] = name;
    }
    if (!count || !install()) {
        fputs("Telegram Ignore: inactive (incompatible build or read-only layout).\n", stderr);
        free(copy);
        return;
    }
    fputs("Telegram Ignore: group message filter active.\n", stderr);
}
