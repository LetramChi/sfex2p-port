/* sfex_hud_gl.h - capa HUD propia del port (OpenGL). */
#ifndef SFEX_HUD_GL_H
#define SFEX_HUD_GL_H

#ifdef __cplusplus
extern "C" {
#endif

/* Hilo principal: publica si el dialogo se ve y copia su imagen si cambio. */
void sfex_hud_publish(int visible);

/* Callback para psx_host_set_hud_draw_cb (hilo GL). */
void sfex_hud_draw(int width, int height, void* ctx);

#ifdef __cplusplus
}
#endif

#endif
