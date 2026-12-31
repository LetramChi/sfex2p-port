/* dialog_test.c - tests the dialog's logic and saves the image (PPM). */
#include "../../src/port/sfex_exit_dialog.h"

#include <stdio.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static void dump(const char* path)
{
    FILE* f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6 %d %d 255\n", SFEX_DLG_W, SFEX_DLG_H);
    const uint8_t* p = sfex_dlg_image();
    for (int i = 0; i < SFEX_DLG_W * SFEX_DLG_H; i++) fwrite(p + i * 4, 1, 3, f);
    fclose(f);
}

int main(int argc, char** argv)
{
    sfex_dlg_open();
    CHECK(sfex_dlg_is_open());
    CHECK(!sfex_dlg_selected_yes());               /* NO by default */
    if (argc > 1) dump(argv[1]);
    CHECK(sfex_dlg_input(SFEX_DLG_ACCEPT) == SFEX_DLG_CLOSED_NO); /* Enter right away = NO */
    CHECK(!sfex_dlg_is_open());

    sfex_dlg_open();
    uint32_t v = sfex_dlg_image_version();
    CHECK(sfex_dlg_input(SFEX_DLG_LEFT) == SFEX_DLG_OPEN);  /* already on NO: no change */
    CHECK(sfex_dlg_image_version() == v);
    CHECK(sfex_dlg_input(SFEX_DLG_RIGHT) == SFEX_DLG_OPEN);
    CHECK(sfex_dlg_selected_yes());
    CHECK(sfex_dlg_image_version() != v);
    if (argc > 2) dump(argv[2]);
    CHECK(sfex_dlg_input(SFEX_DLG_CANCEL) == SFEX_DLG_CLOSED_NO); /* cancel with YES marked */

    sfex_dlg_open();
    CHECK(!sfex_dlg_selected_yes());               /* on opening again it goes back to NO */
    sfex_dlg_input(SFEX_DLG_TOGGLE);
    CHECK(sfex_dlg_input(SFEX_DLG_ACCEPT) == SFEX_DLG_CLOSED_YES);

    printf(fails ? "dialog_test: %d failures\n" : "dialog_test: OK\n", fails);
    return fails ? 1 : 0;
}
