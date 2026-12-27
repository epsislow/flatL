#include "flat_uibash_core.h"
#include "flat_uibash_input.h"

#include <stdio.h>
#include <string.h>

static int expect_key(FlatUibashCore *core, uint32_t id, uint32_t code) {
    FlatUibashKey key;
    return flat_uibash_input_next(core, id, &key) == 1 && key.code == code && key.modifiers == 0;
}

int main(void) {
    FlatUibashCore *core = flat_uibash_core_create();
    uint32_t id = 0;
    unsigned char ascii[] = { 'x', '\r', '\t', 0x7f, 0x08 };
    unsigned char esc = 0x1b, csi1[] = { '[', 'A' }, csi2[] = { '[', '3', '~' };
    unsigned char incomplete[] = { '[', '1' };
    unsigned char ss3[] = { 'O', 'H' }, f1[] = { 'O', 'P' }, f12[] = { '[', '2', '4', '~' }, invalid[] = { '[', '9', 'z' };
    unsigned char ctrl_a = 1, alt_x[] = { 0x1b, 'x' };
    unsigned char full[FLAT_UIBASH_INPUT_FIFO_CAPACITY + 4];
    size_t i;
    int rc = 1;
    int stage = 0;
    if (!core || flat_uibash_term_create(core, &id) != 0) goto done;

    stage = 1;
    if (flat_uibash_input_feed(core, id, ascii, sizeof(ascii), 100) != 0) goto done;
    if (!expect_key(core, id, 'x') || !expect_key(core, id, FLAT_UIBASH_KEY_ENTER) ||
        !expect_key(core, id, FLAT_UIBASH_KEY_TAB) ||
        !expect_key(core, id, FLAT_UIBASH_KEY_BACKSPACE) ||
        !expect_key(core, id, FLAT_UIBASH_KEY_BACKSPACE)) goto done;

    stage = 2;
    /* ESC/CSI is deliberately split over calls. */
    if (flat_uibash_input_feed(core, id, &esc, 1, 200) != 0 ||
        flat_uibash_input_feed(core, id, csi1, sizeof(csi1), 205) != 0 ||
        !expect_key(core, id, FLAT_UIBASH_KEY_UP)) goto done;
    stage = 3;
    if (flat_uibash_input_feed(core, id, &esc, 1, 300) != 0 ||
        flat_uibash_input_feed(core, id, csi2, sizeof(csi2), 301) != 0 ||
        !expect_key(core, id, FLAT_UIBASH_KEY_DELETE)) goto done;
    stage = 4;
    if (flat_uibash_input_feed(core, id, &esc, 1, 400) != 0 ||
        flat_uibash_input_feed(core, id, ss3, sizeof(ss3), 401) != 0 ||
        !expect_key(core, id, FLAT_UIBASH_KEY_HOME)) goto done;

    stage = 5;
    /* A standalone ESC is emitted only after the ambiguity timeout. */
    if (flat_uibash_input_feed(core, id, &esc, 1, 500) != 0 ||
        flat_uibash_input_tick(core, id, 549) != 0 ||
        flat_uibash_input_next(core, id, &(FlatUibashKey){0}) != 0 ||
        flat_uibash_input_tick(core, id, 550) != 0 ||
        !expect_key(core, id, FLAT_UIBASH_KEY_ESCAPE)) goto done;

    stage = 6;
    /* An incomplete CSI is flushed literally when its timeout expires. */
    if (flat_uibash_input_feed(core, id, &esc, 1, 560) != 0 ||
        flat_uibash_input_feed(core, id, incomplete, sizeof(incomplete), 561) != 0 ||
        flat_uibash_input_tick(core, id, 610) != 0 ||
        !expect_key(core, id, FLAT_UIBASH_KEY_ESCAPE) ||
        !expect_key(core, id, '[') || !expect_key(core, id, '1')) goto done;

    /* Unknown escape sequences are preserved as ESC plus literal bytes. */
    if (flat_uibash_input_feed(core, id, &esc, 1, 600) != 0 ||
        flat_uibash_input_feed(core, id, invalid, sizeof(invalid), 601) != 0 ||
        !expect_key(core, id, FLAT_UIBASH_KEY_ESCAPE) ||
        !expect_key(core, id, '[') || !expect_key(core, id, '9') ||
        !expect_key(core, id, 'z')) goto done;

    stage = 7;
    if (flat_uibash_input_feed(core, id, f1, sizeof(f1), 620) != 0 ||
        !expect_key(core, id, FLAT_UIBASH_KEY_F1) ||
        flat_uibash_input_feed(core, id, f12, sizeof(f12), 621) != 0 ||
        !expect_key(core, id, FLAT_UIBASH_KEY_F12) ||
        flat_uibash_input_feed(core, id, &ctrl_a, 1, 622) != 0 ||
        !expect_key(core, id, FLAT_UIBASH_KEY_CTRL) || !expect_key(core, id, 'a') ||
        flat_uibash_input_feed(core, id, alt_x, sizeof(alt_x), 623) != 0 ||
        !expect_key(core, id, FLAT_UIBASH_KEY_ALT) || !expect_key(core, id, 'x')) goto done;

    stage = 8;
    /* Exercise circular FIFO wraparound before the overflow check. */
    memset(full, 'b', 200);
    if (flat_uibash_input_feed(core, id, full, 200, 650) != 0) goto done;
    for (i = 0; i < 150; ++i)
        if (!expect_key(core, id, 'b')) goto done;
    memset(full, 'c', 100);
    if (flat_uibash_input_feed(core, id, full, 100, 660) != 0) goto done;
    for (i = 0; i < 50; ++i)
        if (!expect_key(core, id, 'b')) goto done;
    for (i = 0; i < 100; ++i)
        if (!expect_key(core, id, 'c')) goto done;

    memset(full, 'a', sizeof(full));
    if (flat_uibash_input_feed(core, id, full, sizeof(full), 700) != -2) goto done;
    if (flat_uibash_input_take_dropped(core, id) != sizeof(full) - FLAT_UIBASH_INPUT_FIFO_CAPACITY)
        goto done;
    for (i = 0; i < FLAT_UIBASH_INPUT_FIFO_CAPACITY; ++i)
        if (!expect_key(core, id, 'a')) goto done;
    if (flat_uibash_input_next(core, id, &(FlatUibashKey){0}) != 0) goto done;
    rc = 0;
done:
    if (rc) fprintf(stderr, "UIBASH key decoder/FIFO test failed at stage %d\n", stage);
    flat_uibash_core_destroy(core);
    return rc;
}
