/* hud.h - interfaz con los atlas y fuentes NGUI del juego original */
#ifndef HUD_H
#define HUD_H
/* botones de la PSP dentro de los textos: se dibujan con su forma y color (hud.c, pad_glyph) */
#define B_CROSS "\xe2\x9c\x95"
#define B_CIRCLE "\xe2\x97\x8b"
#define B_SQUARE "\xe2\x96\xa1"
#define B_TRIANGLE "\xe2\x96\xb3"

int ui_load(const char *dir);
int ui_font(const char *name);
int ui_atlas(const char *name);
/* dibuja texto; align 0 izq, 1 centro, 2 der. scale 1 = tamano original del movil */
float ui_text(int font, float x, float y, float scale, unsigned int abgr, int align, const char *s);
float ui_text_width(int font, float scale, const char *s);
/* sprite de un atlas por nombre; w/h <= 0 usa el tamano del sprite * scale */
int ui_sprite(int atlas, const char *name, float x, float y, float scale, unsigned int abgr);

void hud_draw(void);
/* aviso que baja desde arriba (UISlideInUnlock de la 1.4): dos lineas */
void hud_slide(const char *line1, const char *line2);
/* las pantallas de la 1.4 tapan el escenario con el fondo desenfocado: entonces no se dibuja el 3D */
int hud_background(void);
void hud_loading(float progress);   /* pantalla de carga (un fotograma) */
void hud_notice(const char *line1, const char *line2);   /* aviso a pantalla completa unos segundos (antes de salir) */
/* page: 1 resumen, 2 memoria y VRAM, 3 grafica de tiempos */
void perf_draw(int page, float cpu_ms, float gpu_ms, float fps);

void hud_celebrate(void);   /* pantalla de personajes: celebracion de un desbloqueo (1.11) */
#endif
