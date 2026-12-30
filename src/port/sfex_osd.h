/* sfex2p-port: avisos en pantalla, barra de volumen y visor de estados (sfex_osd.c). Las
 * funciones que dan una imagen la entregan en ARGB, para ponerla sobre el juego. */
#ifndef SFEX_OSD_H
#define SFEX_OSD_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

struct SDL_Renderer;
void host_osd_push(const char *msg, int duration_ms);
enum { HOST_OSD_ALL = 0, HOST_OSD_IMPORTANT = 1, HOST_OSD_NONE = 2 };
void host_osd_set_level(int level);
void host_osd_tell(const char* msg, int ms);     /* se ve siempre, con cualquier nivel: el juego en red */
void host_osd_set_status(const char *msg);
int  host_volume_get(void);
void host_volume_set(int percent);
int  host_volume_adjust(int delta);
int host_osd_needs_present(void);
int host_osd_image(const uint32_t **pixels, int *w, int *h);
int host_osd_volume_image(const uint32_t **pixels, int *w, int *h);
int host_osd_status_image(const uint32_t **pixels, int *w, int *h);
void host_osd_present_done(void);
void host_osd_draw_sdl(struct SDL_Renderer *renderer);

/* --- visor de estados (F7) --- */
void psx_savestate_menu_set_state(int open, int selected_slot);
void psx_savestate_menu_get_state(int *open, int *selected_slot, int *unavailable);
void psx_savestate_menu_note_slots_changed(void);
int  psx_savestate_menu_needs_present(void);
int  psx_savestate_menu_overlay_image(const uint32_t **pixels, int *w, int *h);

#ifdef __cplusplus
}
#endif
#endif
