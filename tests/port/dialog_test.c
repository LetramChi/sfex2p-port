/* dialog_test.c - prueba la logica del dialogo y guarda la imagen (PPM). */
#include "../../src/port/sfex_exit_dialog.h"

#include <stdio.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FALLA linea %d: %s\n", __LINE__, #c); fails++; } } while (0)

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
    CHECK(!sfex_dlg_selected_yes());               /* NO por defecto */
    if (argc > 1) dump(argv[1]);
    CHECK(sfex_dlg_input(SFEX_DLG_ACCEPT) == SFEX_DLG_CLOSED_NO); /* Enter directo = NO */
    CHECK(!sfex_dlg_is_open());

    sfex_dlg_open();
    uint32_t v = sfex_dlg_image_version();
    CHECK(sfex_dlg_input(SFEX_DLG_LEFT) == SFEX_DLG_OPEN);  /* ya en NO: sin cambio */
    CHECK(sfex_dlg_image_version() == v);
    CHECK(sfex_dlg_input(SFEX_DLG_RIGHT) == SFEX_DLG_OPEN);
    CHECK(sfex_dlg_selected_yes());
    CHECK(sfex_dlg_image_version() != v);
    if (argc > 2) dump(argv[2]);
    CHECK(sfex_dlg_input(SFEX_DLG_CANCEL) == SFEX_DLG_CLOSED_NO); /* cancelar con YES marcado */

    sfex_dlg_open();
    CHECK(!sfex_dlg_selected_yes());               /* al reabrir vuelve a NO */
    sfex_dlg_input(SFEX_DLG_TOGGLE);
    CHECK(sfex_dlg_input(SFEX_DLG_ACCEPT) == SFEX_DLG_CLOSED_YES);

    printf(fails ? "dialog_test: %d fallas\n" : "dialog_test: OK\n", fails);
    return fails ? 1 : 0;
}
