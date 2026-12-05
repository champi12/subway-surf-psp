/* render.c - transformacion de vertices por software para reproducir el shader "Distorted" del original
 * (el mundo se curva hacia la izquierda y hacia abajo segun la distancia), recorte por software contra
 * el plano cercano y la banda de guarda de la PSP, y envio al GE ya en espacio de camara.
 */
#include <pspkernel.h>
#include <pspgu.h>
#include <pspgum.h>
#include <pspdisplay.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include <malloc.h>
#include <stdio.h>
#include "render.h"
#include "data.h"
#include "devlog.h"

#define BUF_W 512
/* tamanos medidos con el devlog: pico real ~140 KB de lista, ~480 KB de vertices y ~30 KB de indices.
 * Van por duplicado y fuera del monton, asi que cada KB de mas es RAM que le falta al juego. */
#define LIST_WORDS (128 * 1024)
#define VRING_BYTES (1024 * 1024)
#define IRING_BYTES (256 * 1024)
#define LIST_RESERVE (24 * 1024)   /* hueco para el 2D y el final del fotograma */

/* todo va por duplicado: la CPU prepara un fotograma mientras el GE dibuja el anterior */
static unsigned int __attribute__((aligned(64))) dlists[2][LIST_WORDS];
static unsigned int __attribute__((aligned(64))) kick_list[2][64];
static unsigned char __attribute__((aligned(64))) vrings[2][VRING_BYTES];
static unsigned char __attribute__((aligned(64))) irings[2][IRING_BYTES];
static unsigned char *vring = vrings[0], *iring = irings[0];
static unsigned int *dlist = dlists[0];
static int frame_par, ge_busy;
static void vfpu_selftest(void);
static int model_set;
static int bones_zero;       /* huesos 1-3 a cero (modo aproximado de objetos pequenos) */
static int vpos, ipos;
/* Imagenes: dos (dibujar una mientras se ve la otra) o tres en el mapa de la 1.5.2. Con dos, el GE espera a que se
 * muestre la imagen anterior para empezar la siguiente: si tarda 34 ms (1 mas de lo que dura un fotograma a 30 FPS)
 * pierde un refresco entero y ese fotograma dura 50 ms (20 FPS). Con tres empieza en cuanto acaba la anterior y un
 * fotograma de 34 ms sale casi siempre a tiempo (los sitios cargados de la 1.5.2 estaban justo en 32-34 ms) */
#define FB_BYTES (BUF_W * SCR_H * 2)
static void *fbp[3], *zbp;
static int nfb = 2, draw_i, kick_i = -1;
static unsigned int vram_base = 0xCC000;
static int cur_fb;

int r_stat_verts, r_stat_tris, r_stat_draws, r_stat_clipped, r_stat_skin_cpu;
M34 r_view;
V3 r_cam_pos;
float r_near = 2.0f, r_far = 1000.0f;
/* Niebla lineal de la escena del original (RenderSettings de level0: de 200 a 700, del color del cielo). Solo la
 * llevan los materiales opacos (Custom/Distorted/Unlit); los transparentes del original tienen "Fog { Mode Off }".
 * Mas alla de r_fog_end todo es del color de la niebla, asi que los objetos enteros de detras no se dibujan: el
 * plano lejano de la proyeccion sigue en 1000 porque la curvatura del mundo depende de el. */
#ifndef FOG_END
#define FOG_END 700.0f
#endif
#ifndef DIST_FIXED
#define DIST_FIXED 1.0f        /* como el original: niebla de 200 a 700 (RenderSettings de level0) */
#endif
float r_fog_start = 200.0f * DIST_FIXED, r_fog_end = FOG_END * DIST_FIXED;
unsigned int r_sky_tint = 0xffffffffu;   /* color que multiplica el cielo (blanco: sin tinte) */
int r_sky_flat;                           /* cielo liso del color de la niebla (Navidad) */
/* Distancia de dibujo fija en todo el juego: la del original (niebla de 200 a 700, se dibuja hasta 700). Antes se
 * ajustaba sola segun lo que tardaba cada fotograma y la niebla se acercaba y se alejaba durante la partida; se notaba
 * mucho (sobre todo la de Navidad). r_load_ms se sigue midiendo para el devlog */
float r_load_ms, r_dist_scale = DIST_FIXED;
void r_dist_hint(float scale) { (void)scale; }
static void dist_adapt(float load)
{
    (void)load;
#ifdef AT_DIST
    r_dist_scale = AT_DIST;   /* prueba: otra distancia */
#endif
    r_fog_end = FOG_END * r_dist_scale;
    r_fog_start = 200.0f * r_dist_scale;
}
unsigned int r_fog_color = 0xfff6e6bc;   /* ABGR (0.737, 0.902, 0.965) */
/* color de borrado: el cielo tapa todo el fondo, asi que solo asoma por las juntas de un pixel entre dos tramos de via
 * (precision del GE); con el color de la niebla (casi blanco) se veian lineas blancas en el suelo, con el del suelo no */
unsigned int r_clear_color = 0xff3c5e74u;   /* ABGR: marron del suelo */
static int cur_fog;
/* el original es vertical (retrato) con fov 60; en la pantalla apaisada de la PSP 50 encuadra parecido */
float r_fov = 50.0f;

/* constantes de la proyeccion de Unity (para calcular la curvatura igual que el original) */
static float P00, P11, ZA, ZB;
static float gx, gy;            /* banda de guarda en espacio de camara */
static float band_gxn, band_gyn, band_igl, band_igll, band_ilx, band_ily;
#ifndef HW_OK
#define HW_OK 1
#endif
#ifndef FAST_OK
#define FAST_OK 1
#endif
#define CLIP_NEAR 4.0f          /* plano cercano real de recorte */
#ifndef SKIN_GE_MIN_D
#define SKIN_GE_MIN_D 10.0f     /* personajes cerca de la camara: distancia minima del centro para la piel en el GE */
#endif
#ifndef R_VBLANKS
#define R_VBLANKS 2             /* 2 = 30 FPS, 1 = 60 FPS */
#endif
/* banda de guarda en NDC: el GE admite coordenadas de pantalla de 0 a 4096 (+-2048 px desde el centro, es decir
 * +-8,5 NDC en horizontal y +-15 en vertical); con 6 queda margen y mas trozos van por el camino rapido */
#define GUARD 6.0f
#ifndef APPROX_MIN_D
#define APPROX_MIN_D 160.0f     /* piezas pequenas mas cerca que esto: curvatura exacta (sin rendijas) */
#endif
#ifndef MIN_PX
#define MIN_PX 2.0f             /* radio en pantalla por debajo del cual un trozo lejano no se dibuja */
#endif
#ifndef MIN_EFF_PX
#define MIN_EFF_PX 2.5f            /* tamano efectivo (radio en pixeles por lo que deja ver la niebla) minimo: solo lo
                                      * que la niebla tapa casi entero (con 5 las monedas salian a 200 de distancia) */
#endif
#ifndef LOD1_D
#define LOD1_D 300.0f           /* a partir de aqui (borde mas cercano del trozo) la version ligera del escenario */
#define LOD2_D 450.0f           /* y la mas ligera */
#endif
#ifndef SEAM_GROW_PX
#define SEAM_GROW_PX 0.75f      /* cuanto se ensancha lo recortado por CPU para tapar la junta con el GE */
#endif
static float pix_x, pix_y;      /* pixeles por unidad de x/d e y/d (dependen de la proyeccion) */
/* prueba (devlog: SELECT + ARRIBA en la consola): cuanto se ensancha lo recortado por CPU, para ver si tapa la linea
 * discontinua de las paredes de Rio (0,75 / 1,5 / 2,5 px) */
float r_seam_grow = SEAM_GROW_PX;
/* Mipmaps: en la consola, dejar que el GE elija el nivel (GU_TEXTURE_AUTO) llenaba las texturas del escenario de lineas
 * negras y blancas (bordes de las piezas del atlas), sobre todo con el de Navidad; sin mipmaps salian bien pero el GE no
 * llegaba (35 ms) y la distancia de dibujo bajaba mucho. El nivel lo elige la CPU para cada trozo segun su distancia
 * (GU_TEXTURE_CONST): cerca el 0 y de lejos los reducidos. Probado en la consola: sin lineas y a 30 FPS */
static int part_lod;
/* optimizaciones agresivas (recorte en la niebla, monedas lejanas ligeras, sin bilineal a lo lejos): solo en el mapa de
 * la 1.5.2. El clasico (1.0/1.4) se dibuja como antes de ellas, que es como funcionaba bien */
int r_light;

typedef struct { float u, v, x, y, z; } OV;   /* vertice enviado al GE */

/* --------------- estado del GE --------------- */
static int cur_tex = -2, cur_blend = -1;
static unsigned int cur_color = 0;
static float cur_st[4] = {-1, -1, -1, -1};
static int filt_nearest;
static int vram_tex_next;
static void *vram_tex_ptr[64];
static unsigned char *tex_failed;
RMem r_mem;

static unsigned int vram_off;
static int vram_free_bytes(void) { return 0x200000 - (int)((vram_off ? vram_off : vram_base) + 15 & ~15u); }
static void *vram_alloc(int bytes)
{
    unsigned int off = vram_off;
    if (!off) off = vram_base;
    off = (off + 15) & ~15;
    if (off + bytes > 0x200000) return NULL;
    void *p = (void *)(0x04000000 + off);
    vram_off = off + bytes;
    return p;
}

/* Que texturas van a la VRAM (el GE las lee mucho mas deprisa que de la RAM): por orden de lo que mas se dibuja en la
 * carrera. Antes solo entraban las de 16 bits, por orden de carga: los trenes y "main" (que en la 1.5.2 solo usan la
 * sombra, efectos y el cielo) llenaban la VRAM y las de paleta del escenario (vias, paredes, objetos) se leian de la
 * RAM. Cada una entra solo si deja sitio a las de delante que aun no se han cargado */
static const char *const vram_prio15[] = {"environment", "props", "trains", "enemies", "main", "train_start"};
/* mapa clasico: "main" es su escenario (vias, paredes, edificios) y despues los trenes (con paleta: con la tercera
 * imagen quedan 960 KB y los dos de 16 bits, 1024 KB, no cabian) */
static const char *const vram_prio10[] = {"main", "trains"};
#define vram_prio (r_light ? vram_prio15 : vram_prio10)
#define NVRAM_PRIO (r_light ? (int)(sizeof(vram_prio15) / sizeof(vram_prio15[0])) : (int)(sizeof(vram_prio10) / sizeof(vram_prio10[0])))
static int vram_rank(const char *name)
{
    for (int i = 0; i < NVRAM_PRIO; i++) if (!strcmp(name, vram_prio[i])) return i;
    return -1;
}
/* bytes que hay que dejar libres para las de delante de rank (rank < 0: todas las de la lista) sin cargar */
static int vram_reserve(int rank, int self)
{
    int r = 0, n = rank < 0 ? NVRAM_PRIO : rank;
    for (int i = 0; i < n; i++) {
        int ti = data_tex_find(vram_prio[i]);
        if (ti >= 0 && ti != self && !gd.tex[ti].loaded) r += (int)gd.tex[ti].databytes;
    }
    return r;
}

/* ---- mipmaps ----
 * Las texturas no traen niveles reducidos: la via que se pierde a lo lejos leia la textura de 512x512 entera para
 * pintar unos pocos pixeles, y la cache de texturas del GE fallaba continuamente (en la consola el GE tardaba mas de
 * 33 ms en los tramos largos). Se generan al cargar, solo para las texturas de los modelos 3D: el nivel 0 sigue donde
 * estaba (VRAM o RAM) y los reducidos van a la RAM, que al ser pequenos caben en la cache. */
#ifndef MIPMAPS
#define MIPMAPS 3               /* niveles extra (0 = sin mipmaps) */
#endif
static unsigned char *tex_3d;                 /* la usa algun material de un modelo 3D */
static unsigned char *tex_nmip;
static void *(*tex_mip)[MIPMAPS > 0 ? MIPMAPS : 1];
int r_mip_bytes;

/* byte (x, y) de una textura con swizzle de la PSP (bloques de 16 bytes x 8 filas) */
static inline unsigned swz_off(unsigned xb, unsigned y, unsigned wb)
{
    return ((y >> 3) * (wb >> 4) + (xb >> 4)) * 128 + (y & 7) * 16 + (xb & 15);
}

static void *mip_make(const Texture *tx, const unsigned char *src, int sw, int sh, unsigned char *dst)
{
    int dw = sw / 2, dh = sh / 2, bpp = tx->fmt == TEX_T8 ? 1 : 2;
    unsigned swb = sw * bpp, dwb = dw * bpp;
    if (!dst) dst = memalign(16, dwb * dh);
    if (!dst) return NULL;
    for (int y = 0; y < dh; y++)
        for (int x = 0; x < dw; x++) {
            if (bpp == 1) {
                /* con paleta no se puede promediar: de los 4 pixeles del 2x2 se queda el de color mas parecido a la
                 * media. Antes era siempre el de arriba a la izquierda: si caia en el borde oscuro de una pieza del atlas,
                 * la linea de 1 pixel se volvia una franja ancha en los niveles pequenos, que es lo que la PSP usa en las
                 * paredes vistas de lado (lineas negras en las paredes rojas de arcos de la 1.5.2) */
                const unsigned *pal = (const unsigned *)tx->pal;
                unsigned char id[4];
                int cr[4], cg[4], cb[4], ar = 0, ag = 0, ab = 0;
                for (int k = 0; k < 4; k++) {
                    id[k] = src[swz_off(2 * x + (k & 1), 2 * y + (k >> 1), swb)];
                    unsigned c = pal ? pal[id[k]] : id[k] * 0x010101u;
                    cr[k] = c & 255; cg[k] = (c >> 8) & 255; cb[k] = (c >> 16) & 255;
                    ar += cr[k]; ag += cg[k]; ab += cb[k];
                }
                int best = 0, bd = 0x7fffffff;
                for (int k = 0; k < 4; k++) {
                    int dr = cr[k] * 4 - ar, dg = cg[k] * 4 - ag, db = cb[k] * 4 - ab;
                    int d = dr * dr + dg * dg + db * db;
                    if (d < bd) { bd = d; best = k; }
                }
                dst[swz_off(x, y, dwb)] = id[best];
                continue;
            }
            unsigned p[4];
            for (int k = 0; k < 4; k++) {
                unsigned o = swz_off((2 * x + (k & 1)) * 2, 2 * y + (k >> 1), swb);
                p[k] = src[o] | (src[o + 1] << 8);
            }
            unsigned v;
            if (tx->fmt == TEX_5650) {
                unsigned r = 0, g = 0, b = 0;
                for (int k = 0; k < 4; k++) { r += p[k] & 31; g += (p[k] >> 5) & 63; b += p[k] >> 11; }
                v = ((r + 2) >> 2) | (((g + 2) >> 2) << 5) | (((b + 2) >> 2) << 11);
            } else {   /* 4444 */
                unsigned c[4] = {0, 0, 0, 0};
                for (int k = 0; k < 4; k++) for (int j = 0; j < 4; j++) c[j] += (p[k] >> (4 * j)) & 15;
                v = 0;
                for (int j = 0; j < 4; j++) v |= ((c[j] + 2) >> 2) << (4 * j);
            }
            unsigned o = swz_off(x * 2, y, dwb);
            dst[o] = v & 255; dst[o + 1] = v >> 8;
        }
    return dst;
}

/* mapa sin texturas reducidas (main.c: el de Rio). El original no las tiene; en Rio, con su atlas de colores planos
 * muy distintos pegados, los niveles reducidos cambiaban el color de las paredes a lo lejos (y el arreglo por trozos
 * salia peor). Sin ellas el escenario se ve como el original; en la consola, sin bajones notables. Ademas no se
 * generan: ~85 KB menos de RAM por textura y carga mas corta */
int r_nomips;

/* src: el nivel 0 en RAM. Si ya habia mipmaps (cambio de tema) se reescriben en los mismos bufferes */
static void mips_build(int t, const unsigned char *src)
{
    Texture *tx = &gd.tex[t];
    int had = tex_nmip[t];
    if (!had) tex_nmip[t] = 0;
    if (MIPMAPS <= 0 || r_nomips || !tex_3d[t] || tx->fmt == TEX_8888 || tx->w < 64 || tx->h < 64) return;
    int bpp = tx->fmt == TEX_T8 ? 1 : 2, w = tx->w, h = tx->h;
    for (int l = 0; l < MIPMAPS; l++) {
        /* el swizzle necesita filas de 16 bytes y 8 lineas como minimo */
        if ((w / 2) * bpp < 16 || h / 2 < 8) break;
        if (had && l >= had) break;
        void *m = mip_make(tx, src, w, h, had ? tex_mip[t][l] : NULL);
        if (!m) break;
        tex_mip[t][l] = m;
        if (!had) { tex_nmip[t] = l + 1; r_mip_bytes += (w / 2) * (h / 2) * bpp; }
        w /= 2; h /= 2;
        src = m;
    }
}

/* reserva los bufferes de los mipmaps (para que el hilo de carga los rellene con mips_build sin reservar memoria);
 * devuelve los bytes reservados */
static int mips_alloc(int t)
{
    Texture *tx = &gd.tex[t];
    tex_nmip[t] = 0;
    if (MIPMAPS <= 0 || r_nomips || !tex_3d[t] || tx->fmt == TEX_8888 || tx->w < 64 || tx->h < 64) return 0;
    int bpp = tx->fmt == TEX_T8 ? 1 : 2, w = tx->w, h = tx->h, bytes = 0;
    for (int l = 0; l < MIPMAPS; l++) {
        if ((w / 2) * bpp < 16 || h / 2 < 8) break;
        void *m = memalign(16, (w / 2) * bpp * (h / 2));
        if (!m) break;
        tex_mip[t][l] = m;
        tex_nmip[t] = l + 1;
        bytes += (w / 2) * (h / 2) * bpp;
        w /= 2; h /= 2;
    }
    return bytes;
}
static void mips_free(int t)
{
    for (int l = 0; l < tex_nmip[t]; l++) { free(tex_mip[t][l]); tex_mip[t][l] = NULL; }
    tex_nmip[t] = 0;
}

/* espera a que el GE termine el fotograma que esta dibujando (antes de liberar memoria que use) */
void r_wait_idle(void) { if (ge_busy) sceGuSync(0, 0); }

/* libera una textura de la RAM (las de los personajes que solo se han mirado en la pantalla de personajes: cada
 * una son ~340 KB con sus mipmaps y, pasando por todos, la PSP-1000 se quedaba sin memoria). Se vuelve a leer de la
 * Memory Stick si hace falta. Las de la VRAM no se tocan */
void r_tex_unload(int t)
{
    if (t < 0 || t >= gd.ntex) return;
    Texture *tx = &gd.tex[t];
    if (!tx->loaded || (t < 64 && vram_tex_ptr[t])) return;
    if (ge_busy) sceGuSync(0, 0);      /* el GE puede estar dibujando el fotograma anterior con ella */
    free(tx->data); tx->data = NULL;
    free(tx->pal); tx->pal = NULL;
    for (int l = 0; l < tex_nmip[t]; l++) { free(tex_mip[t][l]); tex_mip[t][l] = NULL; }
    tex_nmip[t] = 0;
    r_mem.ram_tex -= (int)(tx->databytes + tx->palbytes);
    r_mem.ram_tex_n--;
    tx->loaded = 0;
    tex_failed[t] = 0;
    if (cur_tex == t) cur_tex = -2;
}

/* cambio de tema con la textura ya cargada: se lee de su nuevo archivo encima de la anterior (mismo tamano) */
void r_tex_reload(int t)
{
    Texture *tx = &gd.tex[t];
    if (!tx->loaded) return;           /* aun no se ha usado: se leera del archivo nuevo cuando haga falta */
    if (ge_busy) sceGuSync(0, 0);      /* el GE no debe estar leyendola */
    unsigned char *buf = memalign(64, tx->databytes);
    if (!buf) { dlog_error("Sin memoria para cambiar la textura %s", tx->name); return; }
    if (data_tex_read(t, tx->pal, buf) < 0) { free(buf); dlog_error("Error leyendo la textura %s", tx->name); return; }
    mips_build(t, buf);
    if (vram_tex_ptr[t]) {
        memcpy((void *)((unsigned)vram_tex_ptr[t] | 0x40000000), buf, tx->databytes);
        free(buf);
    } else {
        free(tx->data);
        tx->data = buf;
    }
    sceKernelDcacheWritebackAll();
    if (cur_tex == t) cur_tex = -2;
}

/* lee la textura de la Memory Stick la primera vez que se usa (y la sube a la VRAM si cabe) */
void r_tex_async_poll(void);
static volatile int ld_tex = -1, ld_state;   /* carga en segundo plano: 0 libre, 1 leyendo, 2 leida, 3 error */
static int tex_ensure(int t)
{
    Texture *tx = &gd.tex[t];
    if (tx->loaded) return 0;
    /* la esta leyendo el hilo de carga: se espera a que acabe (comparten los bufferes) */
    while (ld_tex == t && ld_state == 1) sceKernelDelayThread(1000);
    if (ld_tex == t) { r_tex_async_poll(); if (tx->loaded) return 0; }
    if (tex_failed && tex_failed[t]) return -1;
    /* tras un error de lectura (la Memory Stick aun no lista al volver del reposo) no se insiste cada fotograma */
    static unsigned int io_wait_until;
    if (io_wait_until && (int)(sceKernelGetSystemTimeLow() - io_wait_until) < 0) return -1;
    io_wait_until = 0;
    unsigned int t0 = sceKernelGetSystemTimeLow();
    volatile const char *ph = dbg_phase_main;
    DBG_PHASE(main, "leyendo una textura de la Memory Stick");
    int lr = data_tex_load(t);
    dbg_phase_main = ph;
    if (lr == -2) {   /* error de lectura: sin dibujarla de momento, y otra vez dentro de 0,3 s */
        io_wait_until = sceKernelGetSystemTimeLow() + 300000;
        if (!io_wait_until) io_wait_until = 1;
        return -1;
    }
    if (lr < 0) {
        dlog_error("Sin memoria para la textura %s (%d KB)", tx->name, (int)((tx->databytes + tx->palbytes) / 1024));
        if (tex_failed) tex_failed[t] = 1;
        return -1;
    }
    const char *where = "RAM";
    mips_build(t, tx->data);   /* desde la copia en RAM, antes de que el nivel 0 pase a la VRAM */
    /* las texturas de 16 bits del escenario van a la VRAM si caben (solo las de los modelos 3D: la letra de la
     * interfaz se carga antes, en la pantalla de carga, y si no dejaria fuera a la de los trenes) */
    /* las de la lista por orden de prioridad (cada una si deja sitio a las de delante); las demas de 16 bits si sobra */
    int rank = vram_rank(tx->name);
    if (t < 64 && tex_3d[t] && (rank >= 0 || tx->fmt != TEX_T8)) {
        void *v = vram_free_bytes() - (int)tx->databytes >= vram_reserve(rank, t) ? vram_alloc(tx->databytes) : NULL;
        if (v) {
            memcpy((void *)((unsigned)v | 0x40000000), tx->data, tx->databytes);
            free(tx->data);
            tx->data = v;
            vram_tex_ptr[t] = v;
            vram_tex_next++;
            r_mem.vram_tex += (int)tx->databytes;
            r_mem.vram_tex_n++;
            where = "VRAM";
        } else {
            r_mem.vram_full++;
            dlog("AVISO la textura %s (%d KB) no cabe en la VRAM: se queda en la RAM (mas lenta)", tx->name, (int)(tx->databytes / 1024));
        }
    }
    if (where[0] == 'R') { r_mem.ram_tex += (int)(tx->databytes + tx->palbytes); r_mem.ram_tex_n++; }
    sceKernelDcacheWritebackAll();
    r_mem.frame_texloads++;
    dlog("TEXTURA %s %dx%d %s %d KB en %s, %d mipmaps (%.1f ms)", tx->name, tx->w, tx->h,
         tx->fmt == TEX_T8 ? "paleta" : tx->fmt == TEX_4444 ? "4444" : tx->fmt == TEX_5650 ? "5650" : "8888",
         (int)((tx->databytes + tx->palbytes) / 1024), where, tex_nmip[t], (sceKernelGetSystemTimeLow() - t0) / 1000.0f);
    return 0;
}

/* ---- carga en segundo plano ----
 * Un hilo de menos prioridad que el juego lee la textura de la Memory Stick (lo lento: ~50 ms por textura de 512x512)
 * mientras el juego sigue dibujando; el hilo solo lee, la memoria se reserva y se termina de preparar (mipmaps) en el
 * hilo principal. En la pantalla de personajes cada personaje nuevo era un tiron de 83-100 ms. Solo texturas que se
 * quedan en la RAM (las que van a la VRAM siguen el camino normal) */
static SceUID ld_thid = -1, ld_sema = -1;
static void *ld_pal, *ld_data;
static unsigned int ld_t0;
static int ld_want = -1;                      /* la ultima pedida mientras el hilo estaba ocupado */
static int ld_failed = -1;                    /* la ultima que fallo: esa se lee como siempre */
static int ld_last = -1;                      /* la ultima que se ha pedido: las demas que terminen se tiran */

static int loader_thread(SceSize args, void *argp)
{
    (void)args; (void)argp;
    char path[256], open_path[2][256] = {"", ""};
    /* dos archivos abiertos a la vez: tex.bin del mapa y data/pool_tex.bin (tools/dedupe.py) se alternan sin cerrar */
    SceUID fds[2] = {-1, -1};
    int gens[2] = {0, 0}, slot_last = 0;
    extern volatile int io_resume_gen;
    for (;;) {
        if (sceKernelWaitSema(ld_sema, 1, NULL) < 0) break;
        int t = ld_tex;
        if (t < 0) continue;
        Texture *tx = &gd.tex[t];
        data_tex_path(t, path, sizeof(path));
        int ok = 0;
        for (int tries = 0; tries < 2 && !ok; tries++) {
            /* tras el modo reposo (o un fallo de lectura) se vuelve a abrir el archivo */
            int sl = !strcmp(path, open_path[0]) ? 0 : !strcmp(path, open_path[1]) ? 1 : -1;
            if (sl < 0) sl = !slot_last;   /* otro archivo: en el hueco del que se uso antes */
            slot_last = sl;
            if (fds[sl] < 0 || strcmp(path, open_path[sl]) || gens[sl] != io_resume_gen || tries) {
                if (fds[sl] >= 0) sceIoClose(fds[sl]);
                fds[sl] = sceIoOpen(path, PSP_O_RDONLY, 0);
                strcpy(open_path[sl], path);
                gens[sl] = io_resume_gen;
            }
            SceUID fd = fds[sl];
            ok = fd >= 0 && sceIoLseek32(fd, tx->file_off, PSP_SEEK_SET) == (int)tx->file_off;
            if (ok && tx->palbytes) ok = sceIoRead(fd, ld_pal, tx->palbytes) == (int)tx->palbytes;
            /* por trozos de 32 KB cediendo entre uno y otro: de golpe (257 KB) la musica, que tambien se lee de la
             * Memory Stick, se quedaba sin datos y el audio tartamudeaba */
            for (unsigned int done = 0; ok && done < tx->databytes;) {
                unsigned int n = tx->databytes - done > 32768 ? 32768 : tx->databytes - done;
                ok = sceIoRead(fd, (char *)ld_data + done, n) == (int)n;
                done += n;
                sceKernelDelayThread(2000);
            }
        }
        /* los mipmaps tambien aqui (en sus bufferes ya reservados): elegir el color de cada 2x2 cuesta */
        if (ok && tex_nmip[t] > 0) mips_build(t, ld_data);
        ld_state = ok ? 2 : 3;
    }
    return 0;
}

static int async_ok(int t)
{
    const Texture *tx = &gd.tex[t];
    /* las que pueden ir a la VRAM (las del escenario) siguen el camino normal */
    return !(t < 64 && tex_3d[t] && (tx->fmt != TEX_T8 || vram_rank(tx->name) >= 0));
}

static int ld_mipbytes;
static void async_start(int t)
{
    Texture *tx = &gd.tex[t];
    ld_pal = tx->palbytes ? memalign(64, tx->palbytes) : NULL;
    ld_data = memalign(64, tx->databytes);
    if ((tx->palbytes && !ld_pal) || !ld_data) { free(ld_pal); free(ld_data); ld_pal = ld_data = NULL; return; }
    tx->pal = ld_pal;          /* mip_make la usa; la textura no esta cargada, nadie mas la mira */
    ld_mipbytes = mips_alloc(t);
    ld_tex = t;
    ld_state = 1;
    ld_t0 = sceKernelGetSystemTimeLow();
    sceKernelSignalSema(ld_sema, 1);
}

/* cada fotograma: termina la que haya leido el hilo y empieza la siguiente pedida */
void r_tex_async_poll(void)
{
    if (ld_state >= 2) {
        int t = ld_tex;
        Texture *tx = &gd.tex[t];
        /* pasando personajes deprisa se piden muchas: solo se queda la ultima pedida (antes se quedaban todas hasta
         * que se cambiaba de modelo y la memoria llegaba casi al limite) */
        if (ld_state == 2 && !tx->loaded && t == ld_last) {
            tx->pal = ld_pal; tx->data = ld_data;
            tx->loaded = 1;
            r_mip_bytes += ld_mipbytes;
            r_mem.ram_tex += (int)(tx->databytes + tx->palbytes); r_mem.ram_tex_n++;
            sceKernelDcacheWritebackAll();
            dlog("TEXTURA %s %dx%d %d KB en RAM, %d mipmaps (en segundo plano, %.0f ms)", tx->name, tx->w, tx->h,
                 (int)((tx->databytes + tx->palbytes) / 1024), tex_nmip[t], (sceKernelGetSystemTimeLow() - ld_t0) / 1000.0f);
        } else {
            if (!tx->loaded) { mips_free(t); tx->pal = NULL; }
            free(ld_pal); free(ld_data);
            if (ld_state == 3) { ld_failed = t; dlog_error("Error leyendo la textura %s en segundo plano", tx->name); }
        }
        ld_pal = ld_data = NULL;
        ld_tex = -1;
        ld_state = 0;
    }
    if (ld_state == 0 && ld_want >= 0) {
        int t = ld_want;
        ld_want = -1;
        if (!gd.tex[t].loaded) async_start(t);
    }
}

/* 1 si la textura ya esta en memoria; si no, la pide al hilo (sin esperar) y devuelve 0 */
int r_tex_request(int t)
{
    if (t < 0 || t >= gd.ntex) return 1;
    if (gd.tex[t].loaded) return 1;
    if (ld_sema < 0) {
        ld_sema = sceKernelCreateSema("tex_loader", 0, 0, 1, NULL);
        ld_thid = sceKernelCreateThread("tex_loader", loader_thread, 0x30, 0x2000, PSP_THREAD_ATTR_USER, NULL);
        if (ld_sema < 0 || ld_thid < 0) { tex_ensure(t); return 1; }   /* sin hilo: como siempre */
        sceKernelStartThread(ld_thid, 0, NULL);
    }
    if (!async_ok(t) || t == ld_failed) { tex_ensure(t); return 1; }
    ld_last = t;
    if (ld_tex != t) ld_want = t;
    r_tex_async_poll();
    return gd.tex[t].loaded;
}

/* carga una textura por nombre antes de empezar a jugar, para que no se lea en plena carrera. Todas las que se llaman
 * asi: hay nombres repetidos (coin_glow: el brillo de las monedas y el de los power-ups) y solo se cargaba la primera;
 * la otra se leia al coger un power-up y, con la Memory Stick ocupada (la musica), tardo 305 ms en Paris */
void r_preload_texture(const char *name)
{
    for (int t = 0; t < gd.ntex; t++)
        if (!strcmp(gd.tex[t].name, name)) tex_ensure(t);
}

static int cur_mips, mip_ok = 1;
/* modo de prueba de las texturas lejanas (devlog: SELECT + L lo cambia en la consola, para ver que quita las "sombras"
 * y lineas del mapa de Rio): 0 normal, 1 sin texturas reducidas (nivel 0 siempre), 2 con suavizado (bilineal) tambien
 * a lo lejos, 3 las reducidas el doble de lejos */
int r_texdbg;
static void tex_filter(void)
{
    /* con mipmaps el GE elige el nivel segun la distancia (GU_TEXTURE_AUTO); los objetos pequenos (monedas,
     * power-ups, personajes) usan siempre el nivel 0: el GE les ponia un nivel demasiado reducido y, al ser un
     * trozo de un atlas, se colaban los dibujos de al lado (monedas borrosas y con lineas brillantes) */
    int use = cur_mips && mip_ok && r_texdbg != 1;
    /* de lejos (nivel 2 o mas, a partir de 200: ya en la niebla) sin filtro bilineal: el GE lee 1 texel por pixel en
     * vez de 4 y no se nota a ese tamano. Era el GE el que pasaba de 33 ms en los tramos mas cargados */
    int mag = filt_nearest || (r_light && use && part_lod >= 2 && r_texdbg != 2) ? GU_NEAREST : GU_LINEAR;
    int min = !use ? mag : filt_nearest ? GU_NEAREST_MIPMAP_NEAREST : GU_LINEAR_MIPMAP_NEAREST;
#ifdef AT_MIPLEVEL
    /* prueba: el emulador no elige los niveles reducidos como la consola; asi se ve uno concreto */
    if (cur_mips) sceGuTexLevelMode(GU_TEXTURE_CONST, use ? (float)AT_MIPLEVEL : 0.0f);
#else
    if (cur_mips) {
        /* mapa clasico: el GE elige el nivel, como antes (alli no salian lineas) */
        /* nivel elegido por la CPU en todos los mapas: con el automatico del GE (GU_TEXTURE_AUTO) salian lineas en las
         * paredes de los tuneles y en las paredes rojas del mapa clasico en la consola */
        sceGuTexLevelMode(GU_TEXTURE_CONST, use ? (float)(part_lod < cur_mips ? part_lod : cur_mips) : 0.0f);
    }
#endif
    sceGuTexFilter(min, mag);
}

/* nivel de mipmap de un trozo a la distancia d (de la camara, en unidades): ~12 texeles del atlas por unidad, y con el
 * campo de vision de la PSP ~514/d pixeles por unidad: un texel por pixel a d ~ 40. Cada nivel, el doble de lejos */
static void lod_for(float d)
{
    const float d1 = r_texdbg == 3 ? 200.0f : 100.0f;
    int l = d < d1 ? 0 : d < d1 * 2 ? 1 : d < d1 * 4 ? 2 : 3;
    if (l == part_lod) return;
    part_lod = l;
    if (cur_tex >= 0 && cur_mips) tex_filter();
}

/* mipmaps solo para la geometria grande (via, edificios, trenes), que es la que se pierde a lo lejos */
static void set_mip_ok(int on)
{
    if (on == mip_ok) return;
    mip_ok = on;
    if (cur_tex >= 0 && cur_mips) tex_filter();
}

void r_bind_texture(int t)
{
    if (t == cur_tex) return;
    cur_tex = t;
    if (t < 0) { sceGuDisable(GU_TEXTURE_2D); return; }
    sceGuEnable(GU_TEXTURE_2D);
    Texture *tx = &gd.tex[t];
    if (tex_ensure(t) < 0) {
        /* sin memoria: se dibuja sin textura en lugar de leer basura */
        sceGuDisable(GU_TEXTURE_2D);
        cur_tex = -1;
        return;
    }
    int nm = tex_nmip[t];
    switch (tx->fmt) {
    case TEX_T8:
        sceGuClutMode(GU_PSM_8888, 0, 0xff, 0);
        sceGuClutLoad(256 / 8, tx->pal);
        sceGuTexMode(GU_PSM_T8, nm, 0, 1);
        break;
    case TEX_5650: sceGuTexMode(GU_PSM_5650, nm, 0, 1); break;
    case TEX_4444: sceGuTexMode(GU_PSM_4444, nm, 0, 1); break;
    default: sceGuTexMode(GU_PSM_8888, nm, 0, 1); break;
    }
    sceGuTexImage(0, tx->w, tx->h, tx->w, tx->data);
    for (int l = 0; l < nm; l++) sceGuTexImage(l + 1, tx->w >> (l + 1), tx->h >> (l + 1), tx->w >> (l + 1), tex_mip[t][l]);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    cur_mips = nm;
    tex_filter();
    sceGuTexWrap(GU_REPEAT, GU_REPEAT);
}

void r_set_nearest(int on)
{
    if (on == filt_nearest) return;
    filt_nearest = on;
    if (cur_tex >= 0) tex_filter();
}

static void set_blend(int b)
{
    if (b == cur_blend) return;
    cur_blend = b;
    switch (b) {
    case BLEND_OPAQUE:
        sceGuDisable(GU_BLEND);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuDepthMask(GU_FALSE);
        break;
    case BLEND_ALPHA:
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
        sceGuEnable(GU_ALPHA_TEST);
        sceGuAlphaFunc(GU_GREATER, 0, 0xff);
        sceGuDepthMask(GU_TRUE);
        break;
    case BLEND_ADD:
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_FIX, GU_FIX, 0xffffff, 0xffffff);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuDepthMask(GU_TRUE);
        break;
    case BLEND_ADDALPHA:
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_FIX, 0, 0xffffff);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuDepthMask(GU_TRUE);
        break;
    case BLEND_MUL:
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_DST_COLOR, GU_FIX, 0, 0);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuDepthMask(GU_TRUE);
        break;
    }
}

static unsigned int col_abgr(const float *c, float amul)
{
    int r = (int)(clamp01(c[0]) * 255.0f), g = (int)(clamp01(c[1]) * 255.0f), b = (int)(clamp01(c[2]) * 255.0f);
    int a = (int)(clamp01(c[3] * amul) * 255.0f);
    return (a << 24) | (b << 16) | (g << 8) | r;
}

extern float r_mat_uoff[256];
extern int r_mesh_verts[512];
extern unsigned int r_prof[8];
static int bind_material(int mi, float amul)
{
    if (mi < 0 || mi >= gd.nmats) return BLEND_OPAQUE;
    const MatFile *m = &gd.mats[mi];
    /* Navidad: el cielo del color exacto de la niebla. Lo que aparece a lo lejos sale ya del color de la niebla y, con el
     * degradado del cielo detras (otro morado), se veian sus siluetas como sombras al generarse el mundo */
    int flat = m->sky && r_sky_flat;
    r_bind_texture(flat ? -1 : m->tex);
    int blend = m->blend;
    if (amul < 0.999f && blend == BLEND_OPAQUE) blend = BLEND_ALPHA;
    set_blend(blend);
    int fog = blend == BLEND_OPAQUE && !m->sky;
    if (fog != cur_fog) { if (fog) sceGuEnable(GU_FOG); else sceGuDisable(GU_FOG); cur_fog = fog; }
    static const float white[4] = {1, 1, 1, 1};
    unsigned int col = col_abgr((blend == BLEND_OPAQUE || blend == BLEND_ALPHA) && m->color[3] < 0.01f ? white :
                                (blend == BLEND_OPAQUE ? white : m->color), amul);
    if (blend == BLEND_ALPHA && m->color[3] > 0.01f) col = col_abgr(m->color, amul);
    if (blend == BLEND_ADD && amul < 0.999f) {
        /* aditivo que se desvanece (brillo de las monedas con la distancia): se oscurece el color, no el alfa */
        float c[4] = {m->color[0] * amul, m->color[1] * amul, m->color[2] * amul, m->color[3]};
        col = col_abgr(c, 1.0f);
    }
    if (m->sky && r_sky_tint != 0xffffffffu) col = r_sky_tint;
    if (flat) col = r_fog_color | 0xff000000u;
    if (col != cur_color) { sceGuColor(col); cur_color = col; }
    /* uv' = uv * escala + desplazamiento (v ya viene invertida: v' = v*sv + 1 - sv - ov) */
    float st[4] = {m->st[0], m->st[1], m->st[2] + (mi < 256 ? r_mat_uoff[mi] : 0), 1.0f - m->st[1] - m->st[3]};
    if (memcmp(st, cur_st, sizeof(st))) {
        memcpy(cur_st, st, sizeof(st));
        sceGuTexScale(st[0], st[1]);
        sceGuTexOffset(st[2], st[3]);
    }
    return blend;
}

/* --------------- inicializacion y frames --------------- */
/* despues de cargar mat.bin: que texturas son de modelos 3D (llevan mipmaps) */
void r_init_materials(void)
{
    for (int i = 0; i < gd.nmats; i++)
        if (gd.mats[i].tex >= 0 && gd.mats[i].tex < gd.ntex) tex_3d[gd.mats[i].tex] = 1;
}

/* necesita el directorio de texturas (gd.ntex): se llama nada mas leer tex.bin, para la pantalla de carga */
#if DEVLOG
static void ge_signal_cb(int id);
#endif
void r_init(void)
{
    nfb = 3;   /* tres imagenes en todos los mapas */
    for (int i = 0; i < nfb; i++) fbp[i] = (void *)(FB_BYTES * i);
    zbp = (void *)(FB_BYTES * nfb);
    vram_base = FB_BYTES * (nfb + 1);
    r_mem.vram_fb = FB_BYTES * (nfb + 1);
    r_mem.dlist_max = LIST_WORDS * 4;
    r_mem.vring_max = VRING_BYTES;
    r_mem.iring_max = IRING_BYTES;
    tex_failed = calloc(gd.ntex > 0 ? gd.ntex : 1, 1);
    tex_3d = calloc(gd.ntex > 0 ? gd.ntex : 1, 1);
    tex_nmip = calloc(gd.ntex > 0 ? gd.ntex : 1, 1);
    tex_mip = calloc(gd.ntex > 0 ? gd.ntex : 1, sizeof(*tex_mip));
    sceGuInit();
#if DEVLOG
    sceGuSetCallback(GU_CALLBACK_SIGNAL, ge_signal_cb);
#endif
    sceGuStart(GU_DIRECT, dlists[0]);
    sceGuDrawBuffer(GU_PSM_5650, fbp[0], BUF_W);
    sceGuDispBuffer(SCR_W, SCR_H, fbp[1], BUF_W);
    sceGuDepthBuffer(zbp, BUF_W);
    sceGuOffset(2048 - SCR_W / 2, 2048 - SCR_H / 2);
    sceGuViewport(2048, 2048, SCR_W, SCR_H);
    sceGuDepthRange(65535, 0);
    sceGuScissor(0, 0, SCR_W, SCR_H);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuFrontFace(GU_CW);
    sceGuEnable(GU_CULL_FACE);
    sceGuShadeModel(GU_SMOOTH);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuEnable(GU_CLIP_PLANES);
    sceGuEnable(GU_DITHER);
    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);
    /* proyeccion de Unity: cerca 2, lejos 1000 */
    float f = 1.0f / tanf(r_fov * 0.5f * DEG2RAD);
    P11 = f;
    P00 = f / ((float)SCR_W / SCR_H);
    ZA = (r_far + r_near) / (r_far - r_near);
    ZB = -2.0f * r_far * r_near / (r_far - r_near);
    gx = GUARD / P00;
    gy = GUARD / P11;
    pix_x = P00 * SCR_W * 0.5f;
    pix_y = P11 * SCR_H * 0.5f;
    band_gxn = 1.0f / gx; band_gyn = 1.0f / gy;
    band_igl = 1.0f / sqrtf(band_gxn * band_gxn + 1.0f); band_igll = 1.0f / sqrtf(band_gyn * band_gyn + 1.0f);
    band_ilx = 1.0f / sqrtf(P00 * P00 + 1.0f); band_ily = 1.0f / sqrtf(P11 * P11 + 1.0f);
    vfpu_selftest();
}

void r_begin_frame(unsigned int clear)
{
    vpos = ipos = 0;
    vring = vrings[frame_par];
    iring = irings[frame_par];
    dlist = dlists[frame_par];
    r_stat_verts = r_stat_tris = r_stat_draws = r_stat_clipped = r_stat_hw = r_stat_seam = r_stat_skin_cpu = 0;
    r_mem.dropped = r_mem.frame_texloads = 0;
    model_set = 0;
    bones_zero = 0;
    /* lista "llamable": se construye mientras el GE sigue con el fotograma anterior */
    sceGuStart(GU_CALL, dlist);
    sceGuFog(r_fog_start, r_fog_end, r_fog_color);
    sceGuDisable(GU_FOG); cur_fog = 0;
    cur_tex = -2; cur_blend = -1; cur_color = 0; cur_st[0] = -1;
    sceGuDrawBufferList(GU_PSM_5650, fbp[draw_i], BUF_W);
    sceGuClearColor(clear);
    sceGuClearDepth(0);
    sceGuDepthMask(GU_FALSE);
    sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuEnable(GU_CULL_FACE);
    sceGumMatrixMode(GU_PROJECTION);
    sceGumLoadIdentity();
    sceGumPerspective(r_fov, (float)SCR_W / SCR_H, r_near, r_far);
    sceGumMatrixMode(GU_VIEW);
    sceGumLoadIdentity();
    sceGumMatrixMode(GU_MODEL);
    sceGumLoadIdentity();
    sceGumUpdateMatrix();
    sceGuColor(0xffffffff); cur_color = 0xffffffff;
}

float r_wait_ms;
static void ge_kick(void);

#if DEVLOG
/* Cronometro del GE (solo en la version de pruebas): marcas (sceGuSignal) en la lista de cada fotograma; el GE avisa
 * al pasar por cada una y se apunta la hora. Asi el devlog dice cuanto tarda el GE en cada bloque (via, trenes,
 * monedas, personajes, efectos, interfaz), que es lo que en la consola baja a 20 FPS en los sitios cargados */
static volatile unsigned int ge_mark_t[R_GE_MARKS];
static unsigned int ge_kick_t;
float r_ge_ms[R_GE_MARKS], r_ge_total;
static void ge_signal_cb(int id) { if (id >= 0 && id < R_GE_MARKS) ge_mark_t[id] = sceKernelGetSystemTimeLow(); }
void r_ge_mark(int id) { if (id >= 0 && id < R_GE_MARKS) sceGuSignal(GU_SIGNAL_NOWAIT, id); }
static void ge_marks_read(void)
{
    unsigned int prev = ge_kick_t;
    for (int k = 0; k < R_GE_MARKS; k++) {
        unsigned int t = ge_mark_t[k];
        r_ge_ms[k] = t && (int)(t - prev) >= 0 ? (t - prev) / 1000.0f : 0.0f;
        if (t && (int)(t - prev) >= 0) prev = t;
    }
    r_ge_total = (prev - ge_kick_t) / 1000.0f;
}
#else
void r_ge_mark(int id) { (void)id; }
#endif

void r_end_frame(void)
{
    r_mem.dlist_used = sceGuCheckList();
    r_mem.vring_used = vpos;
    r_mem.iring_used = ipos;
    if (r_mem.dlist_used > r_mem.dlist_peak) r_mem.dlist_peak = r_mem.dlist_used;
    if (vpos > r_mem.vring_peak) r_mem.vring_peak = vpos;
    if (ipos > r_mem.iring_peak) r_mem.iring_peak = ipos;
    r_ge_mark(R_GE_MARKS - 1);   /* fin del fotograma (solo devlog) */
    sceGuFinish();
    sceKernelDcacheWritebackAll();
    unsigned int t0 = sceKernelGetSystemTimeLow();
    /* espera a que el GE termine el fotograma anterior y lo muestra en el siguiente VBlank */
    DBG_PHASE(main, "r_end_frame: esperando a que el GE termine (sceGuSync)");
    if (ge_busy) sceGuSync(0, 0);
#if DEVLOG
    if (ge_busy) ge_marks_read();
#endif
    static unsigned int t_kick;
    if (t_kick) {
        r_load_ms = (sceKernelGetSystemTimeLow() - t_kick) / 1000.0f;
        dist_adapt(r_load_ms);
#if DEVLOG
        /* con tres imagenes el GE no espera a nadie: lo que tarda es lo que marcan sus avisos */
        if (nfb == 3 && r_ge_total > 0) r_load_ms = r_ge_total;
#endif
    }
    /* el fotograma anterior (ya dibujado) esta en fbp[kick_i] */
    int done_i = ge_busy ? kick_i : -1;
    static unsigned int last_vc;   /* refresco en el que se empezo a ver la ultima imagen */
    if (nfb == 3) {
        /* Tres imagenes: la CPU no se queda esperando al refresco. El GE empieza ya el fotograma nuevo en la imagen que
         * dejo de verse en el ultimo cambio (si ese cambio aun no ha llegado, se espera a el: solo pasa si el
         * fotograma fue muy rapido) y la terminada se manda a la pantalla para el proximo refresco que toque
         * (SETBUF_NEXTFRAME): mientras, la CPU ya prepara el siguiente. Antes la CPU esperaba al refresco despues de
         * cada envio y perdia hasta 16 ms: con 27-31 ms de CPU (el puente, varios trenes en marcha) no llegaba */
        DBG_PHASE(main, "r_end_frame: esperando el cambio de imagen anterior");
        while ((int)(sceDisplayGetVcount() - last_vc) < 0) sceDisplayWaitVblankStart();
        ge_kick();
        t_kick = sceKernelGetSystemTimeLow();
        if (done_i >= 0) {
            /* 30 FPS fijos: cada imagen se ve al menos R_VBLANKS refrescos (se espera solo si va sobrado) */
            DBG_PHASE(main, "r_end_frame: esperando el VBlank");
            unsigned int vc = sceDisplayGetVcount();
            while ((int)(vc + 1 - last_vc) < R_VBLANKS) { sceDisplayWaitVblankStart(); vc = sceDisplayGetVcount(); }
            sceDisplaySetFrameBuf((void *)(0x04000000 + (unsigned)fbp[done_i]), BUF_W, PSP_DISPLAY_PIXEL_FORMAT_565,
                                  PSP_DISPLAY_SETBUF_NEXTFRAME);
            last_vc = vc + 1;
        }
        r_wait_ms = (sceKernelGetSystemTimeLow() - t0) / 1000.0f;
        return;
    }
    DBG_PHASE(main, "r_end_frame: esperando el VBlank");
    /* 30 FPS fijos como el original (Unity en movil): cada fotograma dura al menos R_VBLANKS refrescos de 60 Hz.
     * Asi el ritmo es estable en la consola en vez de saltar entre 60, 30 y 20. */
    unsigned int vc;
    do {
        sceDisplayWaitVblankStart();
        vc = sceDisplayGetVcount();
    } while (vc - last_vc < R_VBLANKS);
    last_vc = vc;
    if (done_i >= 0) sceDisplaySetFrameBuf((void *)(0x04000000 + (unsigned)fbp[done_i]), BUF_W,
                                           PSP_DISPLAY_PIXEL_FORMAT_565, PSP_DISPLAY_SETBUF_IMMEDIATE);
    r_wait_ms = (sceKernelGetSystemTimeLow() - t0) / 1000.0f;
    /* con dos imagenes, el nuevo solo cuando ya se ve el anterior (dibuja en la que se dejaba de ver) */
    ge_kick();
    t_kick = sceKernelGetSystemTimeLow();
}

/* lanza al GE la lista del fotograma preparado (dibuja en fbp[draw_i]) */
static void ge_kick(void)
{
    DBG_PHASE(main, "r_end_frame: enviando la lista al GE");
#if DEVLOG
    for (int k = 0; k < R_GE_MARKS; k++) ge_mark_t[k] = 0;
    ge_kick_t = sceKernelGetSystemTimeLow();
#endif
    sceGuStart(GU_DIRECT, kick_list[frame_par]);
    sceGuCallList(dlist);
    sceGuFinish();
    ge_busy = 1;
    kick_i = draw_i;
    draw_i = (draw_i + 1) % nfb;
    frame_par ^= 1;
}

void r_present_last(void)
{
    if (!ge_busy) return;
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceDisplaySetFrameBuf((void *)(0x04000000 + (unsigned)fbp[kick_i]), BUF_W,
                          PSP_DISPLAY_PIXEL_FORMAT_565, PSP_DISPLAY_SETBUF_IMMEDIATE);
    ge_busy = 0;
}

void r_set_camera_matrix(const M34 *cam, float fov)
{
    (void)fov;
    m34_inverse(&r_view, cam);
    r_cam_pos = m34_pos(cam);
}

void r_set_camera(V3 pos, V3 target, float fov)
{
    /* Transform.LookAt con arriba = (0,1,0) */
    V3 fwd = v3norm(v3sub(target, pos));
    if (v3len(fwd) < 1e-6f) fwd = v3(0, 0, 1);
    V3 right = v3norm(v3cross(v3(0, 1, 0), fwd));
    if (v3len(right) < 1e-6f) right = v3(1, 0, 0);
    V3 up = v3cross(fwd, right);
    M34 c;
    c.m[0] = right.x; c.m[1] = right.y; c.m[2] = right.z;
    c.m[3] = up.x; c.m[4] = up.y; c.m[5] = up.z;
    c.m[6] = fwd.x; c.m[7] = fwd.y; c.m[8] = fwd.z;
    c.m[9] = pos.x; c.m[10] = pos.y; c.m[11] = pos.z;
    r_set_camera_matrix(&c, fov);
}

/* --------------- recorte --------------- */
enum { OC_NEAR = 1, OC_LEFT = 2, OC_RIGHT = 4, OC_BOTTOM = 8, OC_TOP = 16, OC_FAR = 32 };

static inline int outcode(float x, float y, float d)
{
    int c = 0;
    if (d < CLIP_NEAR) c |= OC_NEAR;
    if (d > r_far) c |= OC_FAR;
    float ex = gx * d, ey = gy * d;
    if (x < -ex) c |= OC_LEFT;
    if (x > ex) c |= OC_RIGHT;
    if (y < -ey) c |= OC_BOTTOM;
    if (y > ey) c |= OC_TOP;
    return c;
}

typedef struct { float u, v, x, y, d; } CV;

static inline float plane_dist(const CV *p, int pl)
{
    switch (pl) {
    case OC_NEAR: return p->d - CLIP_NEAR;
    case OC_LEFT: return p->x + gx * p->d;
    case OC_RIGHT: return gx * p->d - p->x;
    case OC_BOTTOM: return p->y + gy * p->d;
    case OC_TOP: return gy * p->d - p->y;
    default: return r_far - p->d;
    }
}

static int clip_plane(const CV *in, int n, CV *out, int pl)
{
    int m = 0;
    for (int i = 0; i < n; i++) {
        const CV *a = &in[i], *b = &in[(i + 1) % n];
        float da = plane_dist(a, pl), db = plane_dist(b, pl);
        if (da >= 0) out[m++] = *a;
        if ((da >= 0) != (db >= 0)) {
            float t = da / (da - db);
            CV *o = &out[m++];
            o->u = a->u + (b->u - a->u) * t;
            o->v = a->v + (b->v - a->v) * t;
            o->x = a->x + (b->x - a->x) * t;
            o->y = a->y + (b->y - a->y) * t;
            o->d = a->d + (b->d - a->d) * t;
        }
    }
    return m;
}

/* --------------- envio de triangulos --------------- */
typedef struct {
    OV *verts;
    unsigned char *codes;
    int nv, maxv;
    uint16_t *idx;
    int ni, maxi;
} Batch;

static int batch_begin(Batch *b, int nv, int extra_v, int maxi)
{
    int vbytes = (nv + extra_v) * sizeof(OV);
    int ibytes = maxi * 2;
    if (vpos + vbytes + 64 > VRING_BYTES || ipos + ibytes + 64 > IRING_BYTES) { r_mem.dropped++; return 0; }
    b->verts = (OV *)(vring + vpos);
    b->nv = nv;
    b->maxv = nv + extra_v;
    b->idx = (uint16_t *)(iring + ipos);
    b->ni = 0;
    b->maxi = maxi;
    return 1;
}

/* skip_inside: el trozo ya lo ha dibujado el GE entero; aqui solo hacen falta los triangulos que el GE descarta
 * (los que se salen de la banda de guarda o cruzan el plano cercano) */
static void batch_tris(Batch *b, const uint16_t *src, int n, int skip_inside)
{
    OV *V = b->verts;
    const unsigned char *C = b->codes;
    for (int i = 0; i + 2 < n; i += 3) {
        int i0 = src[i], i1 = src[i + 1], i2 = src[i + 2];
        int c0 = C[i0], c1 = C[i1], c2 = C[i2];
        if (c0 & c1 & c2) continue;
        if (skip_inside && !((c0 | c1 | c2) & ~OC_FAR)) continue;
        if (!(c0 | c1 | c2) || !((c0 | c1 | c2) & ~OC_FAR)) {
            if (b->ni + 3 > b->maxi) return;
            b->idx[b->ni++] = i0; b->idx[b->ni++] = i1; b->idx[b->ni++] = i2;
            continue;
        }
        /* recorte por software del triangulo */
        CV pa[12], pb[12];
        int ids[3] = {i0, i1, i2};
        for (int k = 0; k < 3; k++) {
            OV *o = &V[ids[k]];
            pa[k].u = o->u; pa[k].v = o->v; pa[k].x = o->x; pa[k].y = o->y; pa[k].d = -o->z;
        }
        int cnt = 3, all = c0 | c1 | c2;
        CV *in = pa, *out = pb;
        static const int planes[5] = {OC_NEAR, OC_LEFT, OC_RIGHT, OC_BOTTOM, OC_TOP};
        for (int p = 0; p < 5 && cnt >= 3; p++) {
            if (!(all & planes[p])) continue;
            cnt = clip_plane(in, cnt, out, planes[p]);
            CV *t = in; in = out; out = t;
        }
        if (cnt < 3) continue;
        if (b->nv + cnt > b->maxv || b->ni + (cnt - 2) * 3 > b->maxi) return;
        /* El recortado por CPU se ensancha ~0,75 px hacia fuera en pantalla. Sus vecinos los transforma el GE, que en la
         * consola redondea la junta distinto: quedaba una rendija de 1 px por la que se veia lo de detras (lineas
         * negras en las paredes rojas de arcos de la 1.5.2, blancas en los tuneles). Lo que se solapa es la misma
         * superficie, asi que no se nota */
        {
            /* la textura no se estira con el borde: sus coordenadas se acercan al centro del poligono en la misma
             * proporcion en que el borde se aleja. Antes el ensanche repetia los texeles del mismo borde del trozo del
             * atlas, que en Rio son oscuros: la "linea negra" discontinua de las paredes, mas gruesa cuanto mas se
             * ensanchaba */
            float cx = 0, cy = 0, cu = 0, cv = 0;
            for (int k = 0; k < cnt; k++) { cx += in[k].x / in[k].d; cy += in[k].y / in[k].d; cu += in[k].u; cv += in[k].v; }
            cx /= cnt; cy /= cnt; cu /= cnt; cv /= cnt;
            for (int k = 0; k < cnt; k++) {
                float sx = in[k].x / in[k].d, sy = in[k].y / in[k].d;
                float px = (sx - cx) * pix_x, py = (sy - cy) * pix_y;   /* en pixeles */
                float l2 = px * px + py * py;
                if (l2 < 1e-4f) continue;
                float g = r_seam_grow / sqrtf(l2);
                in[k].x += px * g / pix_x * in[k].d;
                in[k].y += py * g / pix_y * in[k].d;
                float ui = g / (1.0f + g);   /* el texel que antes quedaba en el borde original */
                in[k].u += (cu - in[k].u) * ui;
                in[k].v += (cv - in[k].v) * ui;
            }
        }
        int base = b->nv;
        for (int k = 0; k < cnt; k++) {
            OV *o = &V[b->nv++];
            o->u = in[k].u; o->v = in[k].v; o->x = in[k].x; o->y = in[k].y; o->z = -in[k].d;
        }
        for (int k = 1; k + 1 < cnt; k++) {
            b->idx[b->ni++] = base; b->idx[b->ni++] = base + k; b->idx[b->ni++] = base + k + 1;
        }
        r_stat_clipped++;
    }
}

static void batch_commit(Batch *b)
{
    vpos += (b->nv * sizeof(OV) + 63) & ~63;
    ipos += (b->ni * 2 + 63) & ~63;
}

/* --------------- objetos transparentes diferidos --------------- */
typedef struct { int mesh; M34 world; int mats[4]; int nmats; float amul, dist; } Deferred;
#define MAX_DEFER 256
static Deferred defer[MAX_DEFER];
static int ndefer;

static unsigned char codebuf[65536 + 4096];

/* 0 = fuera, 1 = dentro de la banda de guarda (no hace falta recortar), 2 = hay que recortar */
/* esfera ya en coordenadas de camara (p = centro * vista) */
static int sphere_visible_v(V3 p, float r)
{
    float d = p.z;
    if (d + r < r_near) return 0;
    if (d - r > r_fog_end) return 0;   /* entero dentro de la niebla: del color del fondo */
    /* se aplica la curvatura al centro (como hace el shader con cada vertice) */
    float zc = ZA * d + ZB, zz = zc * zc;
    float x = p.x + (-0.0005f / P00) * zz, y = p.y + (-0.0003f / P11) * zz;
    /* margen por la curvatura dentro del propio objeto */
    float rr = r * 1.15f + 0.0012f * r * (d > 0 ? d : 0);
    /* distancias a los planos laterales del frustum y de la banda de guarda (inversas precalculadas en r_init) */
    const float nx = P00, ny = P11, ilx = band_ilx, ily = band_ily;
    float dl = (nx * x + d) * ilx, dr = (-nx * x + d) * ilx, db = (ny * y + d) * ily, dt = (-ny * y + d) * ily;
    if (dl < -rr || dr < -rr || db < -rr || dt < -rr) return 0;
    /* completamente dentro de la banda de guarda y delante del plano cercano? */
    if (d - rr <= CLIP_NEAR) return 2;
    const float gxn = band_gxn, gyn = band_gyn, igl = band_igl, igll = band_igll;
    if ((gxn * x + d) * igl < rr || (-gxn * x + d) * igl < rr) return 2;
    if ((gyn * y + d) * igll < rr || (-gyn * y + d) * igll < rr) return 2;
    return 1;
}

static int sphere_visible(V3 c, float r) { return sphere_visible_v(m34_point(&r_view, c), r); }

/* Version VFPU: la matriz 4x4 entera en un registro de matriz, una instruccion por vertice */
static int use_vfpu = 0;
static float __attribute__((aligned(16))) vf_mat[16];
static float __attribute__((aligned(16))) vf_par[4];

static void transform_vfpu(OV *o, const MVert *src, int nv, const M34 *mv, float kx, float ky)
{
    const float *m = mv->m;
    for (int c = 0; c < 4; c++) {
        vf_mat[c * 4 + 0] = m[c * 3 + 0];
        vf_mat[c * 4 + 1] = m[c * 3 + 1];
        vf_mat[c * 4 + 2] = m[c * 3 + 2];
        vf_mat[c * 4 + 3] = c == 3 ? 1.0f : 0.0f;
    }
    vf_par[0] = kx; vf_par[1] = ky; vf_par[2] = ZA; vf_par[3] = ZB;
    __asm__ volatile(
        "lv.q   C000, 0(%0)\n"
        "lv.q   C010, 16(%0)\n"
        "lv.q   C020, 32(%0)\n"
        "lv.q   C030, 48(%0)\n"
        "lv.q   C200, 0(%1)\n"
        : : "r"(vf_mat), "r"(vf_par) : "memory");
    for (int i = 0; i < nv; i++, src++, o++) {
        __asm__ volatile(
            "lv.s   S100, 16(%1)\n"          /* MVert: 4 pesos de 16 bits, u, v, x, y, z */
            "lv.s   S101, 20(%1)\n"
            "lv.s   S102, 24(%1)\n"
            "vhtfm4.q C110, E000, C100\n"     /* (x, y, d, 1) */
            "vmul.s S120, S112, S202\n"       /* d * za */
            "vadd.s S120, S120, S203\n"       /* zc */
            "vmul.s S120, S120, S120\n"       /* zc^2 */
            "vscl.p C132, C200, S120\n"       /* (kx, ky) * zc^2 */
            "vadd.p C110, C110, C132\n"       /* x, y curvados */
            "vneg.s S112, S112\n"
            "sv.s   S110, 8(%0)\n"
            "sv.s   S111, 12(%0)\n"
            "sv.s   S112, 16(%0)\n"
            : : "r"(o), "r"(src) : "memory");
        o->u = src->u; o->v = src->v;
    }
}

static void transform_fast_c(OV *o, const MVert *src, int nv, const M34 *mv, float kx, float ky);

/* Matriz del GE que aproxima la curvatura alrededor de un punto (desarrollo de Taylor de primer orden):
 * x' = x + kx*zc^2 con zc = ZA*d + ZB  ->  lineal en d cerca de d0. Error kx*ZA^2*(d-d0)^2: para objetos de
 * menos de 20 unidades es menor que 0.2 unidades (invisible). */
static void bent_gumatrix(ScePspFMatrix4 *out, const M34 *mv, float d0, float kx, float ky)
{
    float zc0 = ZA * d0 + ZB;
    float gxk = 2.0f * kx * zc0 * ZA, cxk = kx * (zc0 * zc0 - 2.0f * zc0 * ZA * d0);
    float gyk = 2.0f * ky * zc0 * ZA, cyk = ky * (zc0 * zc0 - 2.0f * zc0 * ZA * d0);
    const float *m = mv->m;
    float *o = (float *)out;
    for (int c = 0; c < 4; c++) {
        float x = m[c * 3], y = m[c * 3 + 1], d = m[c * 3 + 2];
        o[c * 4 + 0] = x + gxk * d + (c == 3 ? cxk : 0.0f);
        o[c * 4 + 1] = y + gyk * d + (c == 3 ? cyk : 0.0f);
        o[c * 4 + 2] = -d;
        o[c * 4 + 3] = c == 3 ? 1.0f : 0.0f;
    }
}

/* Curvatura EXACTA en el GE con skinning de 4 "huesos". Cada vertice lleva los pesos (1, ux, uy, uz), su posicion
 * normalizada a la caja del modelo (v = bmin + u*ext). Con zc(v) = ZA*d(v) + ZB (afin en v):
 *   zc^2 = zc * (c0 + sum_j u_j*c_j)   con c0 = zc(bmin), c_j = ZA*dd/dv_j*ext_j
 * hueso 0 (peso 1):   x + kx*c0*zc, y + ky*c0*zc, -d
 * hueso j (peso u_j): kx*c_j*zc, ky*c_j*zc, 0
 * Es la misma funcion de la posicion en todos los trozos: los vertices compartidos caen en el mismo sitio y no
 * quedan grietas (con la aproximacion lineal por trozo quedaban puntos sueltos en las juntas). */

static void exact_bones(const M34 *mv, const Mesh *me, float kx, float ky)
{
    const float *m = mv->m;
    float zcc[4], ext[3], bmn[3] = {me->bmin.x, me->bmin.y, me->bmin.z}, bmx[3] = {me->bmax.x, me->bmax.y, me->bmax.z};
    for (int c = 0; c < 4; c++) zcc[c] = ZA * m[c * 3 + 2];
    zcc[3] += ZB;
    float c0 = zcc[3];
    for (int j = 0; j < 3; j++) { c0 += zcc[j] * bmn[j]; ext[j] = bmx[j] > bmn[j] ? bmx[j] - bmn[j] : 1.0f; }
    ScePspFMatrix4 b;
    float *o = (float *)&b;
    for (int c = 0; c < 4; c++) {
        o[c * 4 + 0] = m[c * 3] + kx * c0 * zcc[c];
        o[c * 4 + 1] = m[c * 3 + 1] + ky * c0 * zcc[c];
        o[c * 4 + 2] = -m[c * 3 + 2];
        o[c * 4 + 3] = c == 3 ? 1.0f : 0.0f;
    }
    sceGuBoneMatrix(0, &b);
    for (int j = 0; j < 3; j++) {
        float cj = zcc[j] * ext[j];
        for (int c = 0; c < 4; c++) {
            o[c * 4 + 0] = kx * cj * zcc[c];
            o[c * 4 + 1] = ky * cj * zcc[c];
            o[c * 4 + 2] = 0.0f;
            o[c * 4 + 3] = c == 3 ? 1.0f : 0.0f;
        }
        sceGuBoneMatrix(j + 1, &b);
    }
    bones_zero = 0;
}

/* objetos pequenos de un solo trozo: la aproximacion lineal de siempre en el hueso 0 (1 matriz en vez de 4) */
static void approx_bones(const M34 *mv, float d0, float kx, float ky)
{
    ScePspFMatrix4 b;
    bent_gumatrix(&b, mv, d0, kx, ky);
    sceGuBoneMatrix(0, &b);
    if (!bones_zero) {
        memset(&b, 0, sizeof(b));
        for (int j = 1; j < 4; j++) sceGuBoneMatrix(j, &b);
        bones_zero = 1;
    }
}

#define MESH_VTYPE (GU_WEIGHTS(4) | GU_WEIGHT_16BIT | GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_INDEX_16BIT | GU_TRANSFORM_3D)

static void model_identity(void)
{
    if (!model_set) return;
    ScePspFMatrix4 id;
    memset(&id, 0, sizeof(id));
    id.x.x = id.y.y = id.z.z = id.w.w = 1.0f;
    sceGuSetMatrix(GU_MODEL, &id);
    model_set = 0;
}

int r_stat_hw, r_stat_seam;

static void transform_fast(OV *o, const MVert *src, int nv, const M34 *mv, float kx, float ky)
{
    if (use_vfpu) transform_vfpu(o, src, nv, mv, kx, ky);
    else transform_fast_c(o, src, nv, mv, kx, ky);
}

/* comprueba al arrancar que la VFPU da lo mismo que la version en C */
static void vfpu_selftest(void)
{
    MVert v[3] = {{{0}, 0.1f, 0.2f, 3.0f, -4.0f, 50.0f}, {{0}, 0.5f, 0.5f, -20.0f, 10.0f, 300.0f}, {{0}, 0, 1, 7.5f, 2.5f, 900.0f}};
    OV a[3], b[3];
    M34 m;
    m34_trs(&m, v3(1, -33, 33), qeuler(21.5f, 3.0f, 0), v3(1, 1, 1));
    transform_fast_c(a, v, 3, &m, -0.0005f / P00, -0.0003f / P11);
    transform_vfpu(b, v, 3, &m, -0.0005f / P00, -0.0003f / P11);
    use_vfpu = 1;
#ifdef AUTOTEST
    {
        FILE *f = fopen("vfpu.log", "w");
        if (f) {
            for (int i = 0; i < 3; i++) fprintf(f, "C %f %f %f %f %f | V %f %f %f %f %f\n", a[i].u, a[i].v, a[i].x, a[i].y, a[i].z,
                                                b[i].u, b[i].v, b[i].x, b[i].y, b[i].z);
            fclose(f);
        }
    }
#endif
    for (int i = 0; i < 3; i++)
        if (fabsf(a[i].x - b[i].x) > 0.01f || fabsf(a[i].y - b[i].y) > 0.01f || fabsf(a[i].z - b[i].z) > 0.01f ||
            a[i].u != b[i].u) use_vfpu = 0;
}

int r_using_vfpu(void) { return use_vfpu; }

static void transform_fast_c(OV *o, const MVert *src, int nv, const M34 *mv, float kx, float ky)
{
    const float *m = mv->m;
    const float m0 = m[0], m1 = m[1], m2 = m[2], m3 = m[3], m4 = m[4], m5 = m[5], m6 = m[6], m7 = m[7], m8 = m[8];
    const float m9 = m[9], m10 = m[10], m11 = m[11], za = ZA, zb = ZB;
    for (int i = 0; i < nv; i++, src++, o++) {
        float px = src->x, py = src->y, pz = src->z;
        float d = m2 * px + m5 * py + m8 * pz + m11;
        float zc = za * d + zb;
        float zz = zc * zc;
        o->u = src->u; o->v = src->v;
        o->x = m0 * px + m3 * py + m6 * pz + m9 + kx * zz;
        o->y = m1 * px + m4 * py + m7 * pz + m10 + ky * zz;
        o->z = -d;
    }
}

static void transform_into(Batch *b, const MVert *src, int nv, const M34 *mv, float kx, float ky)
{
    if (use_vfpu) {
        /* la VFPU transforma (una instruccion por vertice) y aqui solo se calculan los codigos de recorte */
        transform_vfpu(b->verts, src, nv, mv, kx, ky);
        const OV *o = b->verts;
        for (int i = 0; i < nv; i++, o++) codebuf[i] = outcode(o->x, o->y, -o->z);
        b->codes = codebuf;
        return;
    }
    const float *m = mv->m;
    OV *o = b->verts;
    unsigned char *c = codebuf;
    for (int i = 0; i < nv; i++, src++, o++) {
        float px = src->x, py = src->y, pz = src->z;
        float x = m[0] * px + m[3] * py + m[6] * pz + m[9];
        float y = m[1] * px + m[4] * py + m[7] * pz + m[10];
        float d = m[2] * px + m[5] * py + m[8] * pz + m[11];
        float zc = ZA * d + ZB;
        float zz = zc * zc;
        x += kx * zz;
        y += ky * zz;
        o->u = src->u; o->v = src->v; o->x = x; o->y = y; o->z = -d;
        c[i] = outcode(x, y, d);
    }
    b->codes = codebuf;
}

float r_mat_uoff[256];
int r_mesh_verts[512];
unsigned int r_prof[8];   /* microsegundos: 0 rapido, 1 recorte, 2 piel, 3 culling */
/* cronometros finos: solo en la prueba automatica (en la PSP real cada lectura del reloj es una llamada al sistema) */
#ifdef AUTOTEST
#define PT_START(v) unsigned int v = sceKernelGetSystemTimeLow()
#define PT_ADD(i, v) (r_prof[i] += sceKernelGetSystemTimeLow() - (v))
#else
#define PT_START(v) ((void)0)
#define PT_ADD(i, v) ((void)0)
#endif

/* si la lista del GE se llenara, el GE leeria comandos de memoria ajena: mejor no dibujar */
static int list_full(int reserve)
{
    if (sceGuCheckList() + reserve < LIST_WORDS * 4) return 0;
    r_mem.dropped++;
    return 1;
}

/* Lo que la niebla ya casi tapa no se dibuja: tamano en pantalla (radio en pixeles) por lo que deja ver la niebla
 * (1 hasta r_fog_start, 0 en r_fog_end). Con la distancia del original (niebla de 200 a 700) lo que habia entre 560 y
 * 700 subia el GE de ~22000 a ~33000 vertices en los tramos con muchos vagones y monedas (20 FPS en la consola);
 * de eso, casi todo eran trozos que se ven con un 10-30 % de su color */
static int fog_hidden(float r, float d)
{
    if (d <= r_fog_start) return r * pix_x < MIN_PX * d;
    float k = (r_fog_end - d) / (r_fog_end - r_fog_start);
    if (k <= 0.0f) return 1;
    /* solo lo que la niebla tapa casi entero (mas del 90 %): una pieza grande de tunel que desaparecia antes dejaba ver
     * el cielo por el hueco */
    if (k > 0.1f) return 0;
    return r * pix_x * (k < 1.0f ? k : 1.0f) < MIN_EFF_PX * d;
}

static void draw_mesh_now(int mi, const M34 *world, const int *mats, int nmats, float amul)
{
    if (list_full(LIST_RESERVE)) return;
    Mesh *me = &gd.meshes[mi];
    if (me->nparts <= 0) return;
    set_mip_ok(me->radius * v3len(m34_col(world, 0)) >= 20.0f);
    M34 mv;
    m34_mul(&mv, &r_view, world);
    float kx = -0.0005f / P00, ky = -0.0003f / P11;
    int first_mat = -1;
    for (int s = 0; s < nmats; s++) if (mats[s] >= 0) { first_mat = mats[s]; break; }
    if (first_mat < 0) return;
    int sky = 0;
    if (first_mat < gd.nmats) {
        kx = gd.mats[first_mat].distort[0] / P00;
        ky = gd.mats[first_mat].distort[1] / P11;
        if (gd.mats[first_mat].sky) { kx = ky = 0; sky = 1; }
    }
    if (sky) { sceGuDisable(GU_CULL_FACE); sceGuDisable(GU_DEPTH_TEST); }
    float sc = v3len(m34_col(world, 0));
    float s1 = v3len(m34_col(world, 1)), s2 = v3len(m34_col(world, 2));
    if (s1 > sc) sc = s1;
    if (s2 > sc) sc = s2;
    int bones_mesh = 0;   /* 1 = huesos exactos de este objeto ya enviados */
    for (int k = 0; k < me->nparts; k++) {
        MeshPart *pt = &me->parts[k];
        int mat = pt->sub < nmats ? mats[pt->sub] : (nmats > 0 ? mats[nmats - 1] : -1);
        if (mat < 0) continue;
        PT_START(tq0);
        /* centro del trozo en coordenadas de camara: una sola multiplicacion (mv = vista * mundo) */
        V3 pc = m34_point(&mv, pt->center);
        int vis = sky ? 2 : sphere_visible_v(pc, pt->radius * sc);
        PT_ADD(3, tq0);
        if (!vis) continue;
        float d0 = vis == 1 ? pc.z : 0;
        float pr = pt->radius * sc;
        /* trozos que a lo lejos ocupan menos de MIN_PX pixeles (ya casi del color de la niebla): ni se mandan al GE,
         * que es el que no llegaba a 33 ms en los tramos cargados */
        /* los objetos pequenos (monedas de los trenes en marcha, power-ups) no: su brillo va aparte y se quedaba solo */
        if (r_light && vis == 1 && !sky && pr > 6.0f && fog_hidden(pr, d0)) continue;
        if (vis == 1 && HW_OK) {
            /* lo transforma el GE (sin trabajo de CPU): curvatura exacta con los pesos de cada vertice; los objetos
             * pequenos de un solo trozo usan la aproximacion lineal (no tienen juntas con otros trozos) */
            model_identity();
            /* cerca de la camara tambien las piezas pequenas van con la curvatura exacta: el tunel de la 1.5.2 son
             * muchas piezas sueltas y con la aproximacion lineal quedaban rendijas de menos de un pixel entre una y otra
             * (puntos blancos en las paredes en la consola). De lejos la diferencia no llega a un pixel */
            if (me->nparts == 1 && pr <= 20.0f && d0 > APPROX_MIN_D) { approx_bones(&mv, d0, kx, ky); bones_mesh = -1; }
            else if (bones_mesh != 1) { exact_bones(&mv, me, kx, ky); bones_mesh = 1; }
            /* el nivel de mipmap por la parte mas cercana del trozo; en el mapa de la 1.5.2 los trozos dispersos son
             * grandes (hasta 256 unidades) y casi todo el trozo esta mas lejos: con el borde cercano el suelo lejano
             * (nieve de Navidad) salia con un nivel demasiado nitido y lineas blancas que se movian */
            lod_for(d0 - (r_light ? 0.5f : 1.0f) * pr);
            bind_material(mat, amul);
            /* de lejos (ya en la niebla) la version ligera: los mismos vertices con menos triangulos */
            {
                const uint16_t *ix = pt->idx;
                int ni = pt->ni;
                float dn = d0 - pr;
                /* desactivado (huecos en los tuneles en la consola): siempre la malla normal */
                (void)dn;
                sceGuDrawArray(GU_TRIANGLES, MESH_VTYPE, ni, ix, pt->verts);
                r_stat_draws++;
                r_stat_hw += pt->nv;
                r_stat_tris += ni / 3;
#ifdef AUTOTEST
                if (mi < 512) r_mesh_verts[mi] += pt->nv;   /* perf.log de las pruebas: vertices por malla */
#endif
            }
            continue;
        }
        int ge_drawn = 0;
        if (vis == 2 && !sky && HW_OK && me->nparts > 1) {
            /* trozo que hay que recortar por CPU: se dibuja tambien en el GE, como sus vecinos. Si no, la junta con
             * ellos sale de dos cuentas distintas (CPU y GE) que no caen en el mismo pixel y queda una rendija por
             * la que se ve el fondo (lineas en los tuneles y en el suelo). El GE recorta solo contra el plano
             * cercano y descarta lo que se sale de la banda de guarda; eso lo tapa la version recortada de abajo */
            model_identity();
            if (bones_mesh != 1) { exact_bones(&mv, me, kx, ky); bones_mesh = 1; }
            lod_for(0);   /* cerca (se recorta): el nivel 0 */
            bind_material(mat, amul);
            sceGuDrawArray(GU_TRIANGLES, MESH_VTYPE, pt->ni, pt->idx, pt->verts);
            r_stat_draws++;
            r_stat_seam++;
            ge_drawn = 1;
        }
        model_identity();
        if (vis == 1 && FAST_OK) {
            /* camino rapido: todo dentro de la banda de guarda, se usan los indices originales */
            int bytes = pt->nv * sizeof(OV);
            if (vpos + bytes + 64 > VRING_BYTES) { r_mem.dropped++; break; }
            OV *ov = (OV *)(vring + vpos);
            PT_START(tp0);
            transform_fast(ov, pt->verts, pt->nv, &mv, kx, ky);
            PT_ADD(0, tp0);
            vpos += (bytes + 63) & ~63;
            r_stat_verts += pt->nv;
            if (mi < 512) r_mesh_verts[mi] += pt->nv;
            lod_for(0);   /* cerca (se recorta): el nivel 0 */
            bind_material(mat, amul);
            sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_INDEX_16BIT | GU_TRANSFORM_3D,
                           pt->ni, pt->idx, ov);
            r_stat_draws++;
            r_stat_tris += pt->ni / 3;
            continue;
        }
        Batch b;
        if (!batch_begin(&b, pt->nv, 256 + pt->ni / 3, pt->ni + 1024)) break;
        PT_START(tc0);
        transform_into(&b, pt->verts, pt->nv, &mv, kx, ky);
        r_stat_verts += pt->nv;
        if (mi < 512) r_mesh_verts[mi] += pt->nv;
        batch_tris(&b, pt->idx, pt->ni, ge_drawn);
        PT_ADD(1, tc0);
        if (b.ni > 0) {
            lod_for(0);   /* cerca (se recorta): el nivel 0 */
            bind_material(mat, amul);
            sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_INDEX_16BIT | GU_TRANSFORM_3D,
                           b.ni, b.idx, b.verts);
            r_stat_draws++;
            r_stat_tris += b.ni / 3;
        }
        batch_commit(&b);
    }
    if (sky) { sceGuEnable(GU_CULL_FACE); sceGuEnable(GU_DEPTH_TEST); }
}

/* Muchas copias de una malla pequena de un solo trozo (las monedas y sus brillos): la VFPU las transforma todas, con la
 * curvatura, en un solo bloque y el GE las dibuja con una sola llamada. Antes cada copia era una llamada completa
 * (visibilidad, huesos de la curvatura, material...) y en los tramos con muchas monedas eran 100-200 llamadas: 4-8 ms
 * de CPU en la consola, la causa de los bajones a 20 FPS. Las que hay que recortar (pegadas a la camara) van aparte */
/* Version ligera de una malla con forma de moneda para verla de lejos (a 3-6 pixeles): solo las dos caras (sin el
 * canto) y con la mitad de lados, hecha al vuelo de la propia malla (abanico desde el centro de cada cara con uno de
 * cada dos vertices del borde, con sus mismas coordenadas de textura). 82 vertices -> ~22. Sin forma de moneda: no */
#define COIN_LOD_D 150.0f
typedef struct { int mesh; MeshPart pt; } CoinLod;
static CoinLod coin_lod = {-2};
static const MeshPart *coin_lod_get(int mi)
{
    if (coin_lod.mesh == mi) return coin_lod.pt.nv ? &coin_lod.pt : NULL;
    if (coin_lod.mesh != -2) return NULL;           /* solo se hace para una malla (la moneda) */
    coin_lod.mesh = mi;
    const Mesh *me = &gd.meshes[mi];
    if (me->nparts != 1 || me->skinned) return NULL;
    const MeshPart *src = &me->parts[0];
    static MVert lv[2 * 24];
    static uint16_t li[2 * 23 * 3];
    int nv = 0, ni = 0;
    for (int side = -1; side <= 1; side += 2) {
        /* vertices de los triangulos de esta cara (normal casi en z) */
        int used[256], nu = 0;
        for (int t = 0; t + 2 < src->ni && nu < 250; t += 3) {
            const MVert *a = &src->verts[src->idx[t]], *b = &src->verts[src->idx[t + 1]], *c = &src->verts[src->idx[t + 2]];
            float ux = b->x - a->x, uy = b->y - a->y, uz = b->z - a->z, vx = c->x - a->x, vy = c->y - a->y, vz = c->z - a->z;
            float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
            float l = sqrtf(nx * nx + ny * ny + nz * nz);
            if (l < 1e-6f || nz * side < 0.9f * l) continue;
            for (int k = 0; k < 3; k++) {
                int id = src->idx[t + k], dup = 0;
                for (int j = 0; j < nu && !dup; j++) dup = used[j] == id;
                if (!dup) used[nu++] = id;
            }
        }
        if (nu < 8 || nu > 48) { coin_lod.pt.nv = 0; return NULL; }
        /* el centro: el mas cercano al eje; el borde, ordenado por angulo */
        int ci = 0;
        for (int j = 1; j < nu; j++) {
            const MVert *a = &src->verts[used[j]], *b = &src->verts[used[ci]];
            if (a->x * a->x + a->y * a->y < b->x * b->x + b->y * b->y) ci = j;
        }
        int ctr = used[ci];
        int ring[48], nr = 0;
        for (int j = 0; j < nu; j++) if (j != ci) ring[nr++] = used[j];
        for (int i = 1; i < nr; i++)
            for (int j = i; j > 0; j--) {
                const MVert *a = &src->verts[ring[j]], *b = &src->verts[ring[j - 1]];
                if (atan2f(a->y, a->x) < atan2f(b->y, b->x)) { int t = ring[j]; ring[j] = ring[j - 1]; ring[j - 1] = t; }
                else break;
            }
        int base = nv;
        lv[nv++] = src->verts[ctr];
        int nk = 0;
        for (int j = 0; j < nr; j += 2) { lv[nv++] = src->verts[ring[j]]; nk++; }
        for (int k = 0; k < nk; k++) {
            uint16_t a = (uint16_t)(base + 1 + k), b = (uint16_t)(base + 1 + (k + 1) % nk);
            /* el mismo sentido que la cara original (normal hacia side) */
            if (side > 0) { li[ni++] = (uint16_t)base; li[ni++] = a; li[ni++] = b; }
            else { li[ni++] = (uint16_t)base; li[ni++] = b; li[ni++] = a; }
        }
    }
    coin_lod.pt = *src;
    coin_lod.pt.verts = lv;
    coin_lod.pt.idx = li;
    coin_lod.pt.nv = nv;
    coin_lod.pt.ni = ni;
    dlog("Moneda lejana: %d vertices y %d triangulos (la normal %d y %d)", nv, ni / 3, src->nv, src->ni / 3);
    return &coin_lod.pt;
}

void r_draw_mesh_batch(int mi, int mat, const M34 *worlds, int n, float amul)
{
    if (mi < 0 || mi >= gd.nmeshes || n <= 0) return;
    Mesh *me = &gd.meshes[mi];
    if (me->nparts != 1 || me->skinned) {
        for (int i = 0; i < n; i++) r_draw_mesh(mi, &worlds[i], &mat, 1, amul);
        return;
    }
    const MeshPart *pt = &me->parts[0];
    /* la version ligera solo para las monedas opacas (los brillos aditivos son planos de 4 vertices) */
    const MeshPart *lod = r_light && mat >= 0 && mat < gd.nmats && gd.mats[mat].blend == BLEND_OPAQUE ? coin_lod_get(mi) : NULL;
    float kx = -0.0005f / P00, ky = -0.0003f / P11;
    if (mat >= 0 && mat < gd.nmats) { kx = gd.mats[mat].distort[0] / P00; ky = gd.mats[mat].distort[1] / P11; }
    int per = pt->nv > 0 ? 65000 / pt->nv : 0;
    if (per > 96) per = 96;
    if (per <= 0) return;
    static int clip[96];
    for (int i = 0; i < n; i += per) {
        int cnt = n - i < per ? n - i : per;
        if (list_full(LIST_RESERVE)) return;
        int vbytes = cnt * pt->nv * (int)sizeof(OV), ibytes = cnt * pt->ni * 2;
        if (vpos + vbytes + 64 > VRING_BYTES || ipos + ibytes + 64 > IRING_BYTES) { r_mem.dropped++; return; }
        OV *ov = (OV *)(vring + vpos);
        uint16_t *ix = (uint16_t *)(iring + ipos);
        int nv = 0, ni = 0, nclip = 0;
        for (int k = 0; k < cnt; k++) {
            const M34 *w = &worlds[i + k];
            M34 mv;
            m34_mul(&mv, &r_view, w);
            V3 pc = m34_point(&mv, pt->center);
            /* las monedas se ven hasta el final de la niebla, como en el original: en lote cuestan poco */
            int vis = sphere_visible_v(pc, pt->radius * v3len(m34_col(w, 0)));
            if (!vis) continue;
            if (vis == 2) { clip[nclip++] = i + k; continue; }
            const MeshPart *use = pt;
            if (pc.z > COIN_LOD_D && lod) use = lod;
            transform_fast(ov + nv, use->verts, use->nv, &mv, kx, ky);
            for (int j = 0; j < use->ni; j++) ix[ni + j] = (uint16_t)(use->idx[j] + nv);
            nv += use->nv;
            ni += use->ni;
        }
        vpos += (nv * (int)sizeof(OV) + 63) & ~63;
        ipos += (ni * 2 + 63) & ~63;
        if (ni > 0) {
            model_identity();
            set_mip_ok(0);
            lod_for(0);
            bind_material(mat, amul);
            sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_INDEX_16BIT | GU_TRANSFORM_3D, ni, ix, ov);
            r_stat_draws++;
            r_stat_verts += nv;
            r_stat_tris += ni / 3;
        }
        for (int k = 0; k < nclip; k++) draw_mesh_now(mi, &worlds[clip[k]], &mat, 1, amul);
    }
}

void r_draw_mesh(int mi, const M34 *world, const int *mats, int nmats, float amul)
{
    if (mi < 0 || mi >= gd.nmeshes) return;
    Mesh *me = &gd.meshes[mi];
    V3 c = m34_point(world, me->center);
    float sc = v3len(m34_col(world, 0));
    float s1 = v3len(m34_col(world, 1)), s2 = v3len(m34_col(world, 2));
    if (s1 > sc) sc = s1;
    if (s2 > sc) sc = s2;
    if (!sphere_visible(c, me->radius * sc)) return;
    int transp = amul < 0.999f;
    for (int s = 0; s < nmats && !transp; s++)
        if (mats[s] >= 0 && mats[s] < gd.nmats && gd.mats[mats[s]].blend != BLEND_OPAQUE) transp = 1;
    if (transp) {
        if (ndefer >= MAX_DEFER) { static int warned; if (!warned++) dlog("AVISO demasiados objetos transparentes (%d): algunos no se dibujan", MAX_DEFER); }
        if (ndefer < MAX_DEFER) {
            Deferred *d = &defer[ndefer++];
            d->mesh = mi; d->world = *world; d->nmats = nmats > 4 ? 4 : nmats;
            for (int s = 0; s < d->nmats; s++) d->mats[s] = mats[s];
            d->amul = amul;
            d->dist = m34_point(&r_view, c).z;
        }
        return;
    }
    draw_mesh_now(mi, world, mats, nmats, amul);
}

static int cmp_defer(const void *a, const void *b)
{
    float da = ((const Deferred *)a)->dist, db = ((const Deferred *)b)->dist;
    return da < db ? 1 : (da > db ? -1 : 0);
}

/* franja del color del suelo por debajo de las vias (y), curvada como el escenario. No se ve nunca salvo por una
 * rendija de 1 pixel entre dos trozos del suelo: en la consola real el GE redondea las juntas un poco distinto que
 * el emulador y por ahi se colaba el cielo (lineas blancas en el suelo al correr). 2 triangulos por tramo */
#define UL_SEG 24
/* banda entre los puntos (x0, y0) y (x1, y1) de la seccion, de z0 a z1 (suelo, paredes o techo de fondo) */
void r_draw_backdrop(float x0, float y0, float x1, float y1, float z0, float z1, unsigned int abgr)
{
    static MVert v[2 * (UL_SEG + 1)];
    static uint16_t idx[UL_SEG * 6];
    for (int i = 0; i <= UL_SEG; i++) {
        float z = z0 + (z1 - z0) * i / UL_SEG;
        v[2 * i] = (MVert){{32768, 0, 0, 0}, 0, 0, x0, y0, z};
        v[2 * i + 1] = (MVert){{32768, 0, 0, 0}, 0, 0, x1, y1, z};
        if (i < UL_SEG) {
            uint16_t *t = &idx[i * 6], a = 2 * i;
            t[0] = a; t[1] = a + 1; t[2] = a + 2; t[3] = a + 1; t[4] = a + 3; t[5] = a + 2;
        }
    }
    Batch b;
    if (list_full(LIST_RESERVE) || !batch_begin(&b, 2 * (UL_SEG + 1), 256, UL_SEG * 6 + 512)) return;
    model_identity();
    transform_into(&b, v, 2 * (UL_SEG + 1), &r_view, -0.0005f / P00, -0.0003f / P11);
    batch_tris(&b, idx, UL_SEG * 6, 0);
    if (b.ni > 0) {
        sceGuDisable(GU_TEXTURE_2D);
        sceGuDisable(GU_CULL_FACE);
        sceGuColor(abgr);
        sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_INDEX_16BIT | GU_TRANSFORM_3D,
                       b.ni, b.idx, b.verts);
        sceGuEnable(GU_CULL_FACE);
        sceGuEnable(GU_TEXTURE_2D);
        cur_color = abgr;
        r_stat_draws++;
    }
    batch_commit(&b);
}

void r_draw_underlay(float x0, float x1, float y, float z0, float z1, unsigned int abgr)
{
    r_draw_backdrop(x0, y, x1, y, z0, z1, abgr);
}

void r_flush_transparent(void)
{
    model_identity();
    /* los aditivos (brillos de las monedas y de los power-ups) no necesitan orden: suman luz. Los de la misma malla,
     * material e intensidad (en 8 escalones) van juntos en una sola llamada (solo el mapa de la 1.5.2) */
    if (r_light) {
        static M34 w[96];
        int keep = 0;
        for (int i = 0; i < ndefer; i++) {
            Deferred *d = &defer[i];
            int m = d->nmats > 0 ? d->mats[0] : -1;
            if (d->nmats != 1 || m < 0 || m >= gd.nmats || gd.mats[m].blend != BLEND_ADD || gd.meshes[d->mesh].nparts != 1) {
                defer[keep++] = *d;
                continue;
            }
            d->amul = (float)((int)(d->amul * 8.0f + 0.5f)) / 8.0f;
            if (d->amul <= 0) { d->mesh = -1; continue; }
            defer[keep++] = *d;
        }
        ndefer = keep;
        for (int i = 0; i < ndefer; i++) {
            Deferred *d = &defer[i];
            int m = d->nmats == 1 ? d->mats[0] : -1;
            if (d->mesh < 0 || m < 0 || m >= gd.nmats || gd.mats[m].blend != BLEND_ADD || gd.meshes[d->mesh].nparts != 1) continue;
            int n = 0, mesh = d->mesh;
            float a = d->amul;
            for (int j = i; j < ndefer && n < 96; j++) {
                Deferred *e = &defer[j];
                if (e->mesh == mesh && e->nmats == 1 && e->mats[0] == m && e->amul == a) { w[n++] = e->world; e->mesh = -1; }
            }
            r_draw_mesh_batch(mesh, m, w, n, a);
        }
        keep = 0;
        for (int i = 0; i < ndefer; i++) if (defer[i].mesh >= 0) defer[keep++] = defer[i];
        ndefer = keep;
    }
    qsort(defer, ndefer, sizeof(Deferred), cmp_defer);
    for (int i = 0; i < ndefer; i++)
        draw_mesh_now(defer[i].mesh, &defer[i].world, defer[i].mats, defer[i].nmats, defer[i].amul);
    ndefer = 0;
    set_blend(BLEND_OPAQUE);
}

void r_draw_skinned(int mi, const M34 *bones, int nbones, const int *mats, int nmats)
{
    if (mi < 0 || mi >= gd.nmeshes || list_full(LIST_RESERVE)) return;
    Mesh *me = &gd.meshes[mi];
    if (!me->skinned) return;
    set_mip_ok(0);
    static M34 vb[64];
    PT_START(ts0);
    int nb = nbones < 64 ? nbones : 64;
    if (me->nbatches > 0 && nb > 0) {
        /* centro aproximado: media de las posiciones de los huesos */
        V3 c = v3(0, 0, 0);
        for (int i = 0; i < nb; i++) c = v3add(c, m34_pos(&bones[i]));
        c = v3scale(c, 1.0f / nb);
        /* GE si cabe entero, o si esta cerca pero con el centro a mas de SKIN_GE_MIN_D delante: el GE recorta solo
         * contra el plano cercano (GU_CLIP_PLANES) y a esa distancia ningun vertice se sale de su rango de pantalla.
         * Antes el inspector y el perro iban por la CPU en cuanto se acercaban a la camara (5-15 ms por fotograma) */
        int sv = sphere_visible(c, 12.0f);
        /* fuera de la pantalla: nada. Antes iba a la piel por CPU, que transforma todos los vertices para luego
         * descartarlos: el inspector y el perro, persiguiendo por debajo de la camara tras un tropiezo, costaban
         * 1000-2000 vertices de CPU por fotograma (8-10 ms de "personajes" en la consola) */
        if (sv == 0) return;
        if (sv == 1 || (sv == 2 && m34_point(&r_view, c).z > SKIN_GE_MIN_D)) {
            DBG_PHASE(main, "r_draw_skinned: piel por hardware (GE)");
            float d0 = m34_point(&r_view, c).z;
            M34 idm; m34_identity(&idm);
            ScePspFMatrix4 bent;
            bent_gumatrix(&bent, &r_view, d0, -0.0005f / P00, -0.0003f / P11);
            /* la matriz "bent" (camara curvada) por cada hueso */
            M34 bv;
            const float *B = (const float *)&bent;
            for (int c2 = 0; c2 < 4; c2++)
                for (int r = 0; r < 3; r++) bv.m[c2 * 3 + r] = B[c2 * 4 + r];
            /* bent tiene z = -d: el GE recibe directamente coordenadas de vista */
            ScePspFMatrix4 id;
            memset(&id, 0, sizeof(id));
            id.x.x = id.y.y = id.z.z = id.w.w = 1.0f;
            sceGuSetMatrix(GU_MODEL, &id);
            model_set = 0;
            /* cada hueso por la camara curvada, una vez por malla (antes una vez por lote y hueso) */
            static ScePspFMatrix4 gbone[64];
            for (int i = 0; i < nb; i++) {
                M34 r2;
                m34_mul(&r2, &bv, &bones[i]);
                float *o = (float *)&gbone[i];
                for (int c2 = 0; c2 < 4; c2++) {
                    o[c2 * 4 + 0] = r2.m[c2 * 3]; o[c2 * 4 + 1] = r2.m[c2 * 3 + 1]; o[c2 * 4 + 2] = r2.m[c2 * 3 + 2];
                    o[c2 * 4 + 3] = c2 == 3 ? 1.0f : 0.0f;
                }
            }
            for (int k = 0; k < me->nbatches; k++) {
                SkinBatch *sb = &me->batches[k];
                int mat = sb->sub < nmats ? mats[sb->sub] : (nmats > 0 ? mats[nmats - 1] : -1);
                if (mat < 0) continue;
                for (int j = 0; j < sb->nb; j++) sceGuBoneMatrix(j, &gbone[sb->bones[j] < nb ? sb->bones[j] : 0]);
                bones_zero = 0;
                lod_for(0);
                bind_material(mat, 1.0f);
                sceGuDrawArray(GU_TRIANGLES, GU_WEIGHTS(sb->nb) | GU_WEIGHT_32BITF | GU_TEXTURE_32BITF | GU_VERTEX_32BITF |
                               GU_INDEX_16BIT | GU_TRANSFORM_3D, sb->ni, sb->idx, sb->verts);
                r_stat_draws++;
                r_stat_hw += sb->nv;
                r_stat_tris += sb->ni / 3;
            }
            PT_ADD(2, ts0);
            return;
        }
    }
    DBG_PHASE(main, "r_draw_skinned: piel por software (CPU)");
    model_identity();
    for (int i = 0; i < nb; i++) m34_mul(&vb[i], &r_view, &bones[i]);
    float kx = -0.0005f / P00, ky = -0.0003f / P11;
    for (int k = 0; k < me->nparts; k++) {
        MeshPart *pt = &me->parts[k];
        int mat = pt->sub < nmats ? mats[pt->sub] : (nmats > 0 ? mats[nmats - 1] : -1);
        if (mat < 0) continue;
        Batch b;
        if (!batch_begin(&b, pt->nv, 256 + pt->ni / 3, pt->ni + 1024)) return;
        OV *o = b.verts;
        for (int i = 0; i < pt->nv; i++, o++) {
            const MVert *v = &pt->verts[i];
            const MSkin *sk = &pt->skin[i];
            float x = 0, y = 0, d = 0;
            for (int q = 0; q < 4; q++) {
                float w = sk->w[q];
                if (w <= 0.0f) continue;
                int bi = sk->b[q];
                if (bi >= nb) bi = 0;
                const float *m = vb[bi].m;
                x += w * (m[0] * v->x + m[3] * v->y + m[6] * v->z + m[9]);
                y += w * (m[1] * v->x + m[4] * v->y + m[7] * v->z + m[10]);
                d += w * (m[2] * v->x + m[5] * v->y + m[8] * v->z + m[11]);
            }
            float zc = ZA * d + ZB, zz = zc * zc;
            x += kx * zz; y += ky * zz;
            o->u = v->u; o->v = v->v; o->x = x; o->y = y; o->z = -d;
            codebuf[i] = outcode(x, y, d);
        }
        b.codes = codebuf;
        r_stat_verts += pt->nv;
        r_stat_skin_cpu += pt->nv;
        batch_tris(&b, pt->idx, pt->ni, 0);
        if (b.ni > 0) {
            lod_for(0);
            bind_material(mat, 1.0f);
            sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_INDEX_16BIT | GU_TRANSFORM_3D,
                           b.ni, b.idx, b.verts);
            r_stat_draws++;
            r_stat_tris += b.ni / 3;
        }
        batch_commit(&b);
    }
    PT_ADD(2, ts0);
}

/* --------------- 2D --------------- */
typedef struct { float u, v; unsigned int c; float x, y, z; } SV;

void r_begin_2d(void)
{
    model_identity();
    if (cur_fog) { sceGuDisable(GU_FOG); cur_fog = 0; }
    set_blend(BLEND_ALPHA);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_CULL_FACE);
    sceGuTexScale(1, 1); sceGuTexOffset(0, 0);
    cur_st[0] = -1;
    sceGuColor(0xffffffff); cur_color = 0xffffffff;
}

/* fondo a pantalla completa antes del 3D (pantallas de la 1.4): despues se puede dibujar el personaje encima.
 * extra: lo que va encima del fondo y debajo del personaje (la hoja de libreta de la 1.5.2) */
void (*r_background_extra)(void);
void r_background(int tex)
{
    r_begin_2d();
    sceGuDepthMask(GU_TRUE);     /* sin escribir profundidad: el personaje de delante debe pasar el test */
    r_sprite(tex, 0, 0, SCR_W, SCR_H, 0, 0, 1, 1, 0xffffffff);
    if (r_background_extra) r_background_extra();
    sceGuDepthMask(GU_FALSE);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuEnable(GU_CULL_FACE);
}

void r_sprite(int tex, float x, float y, float w, float h, float u0, float v0, float u1, float v1, unsigned int abgr)
{
    if (list_full(1024)) return;
    r_bind_texture(tex);
    SV *v = (SV *)sceGuGetMemory(2 * sizeof(SV));
    float tw = 1, th = 1;
    if (tex >= 0) { tw = gd.tex[tex].w; th = gd.tex[tex].h; }
    v[0].u = u0 * tw; v[0].v = v0 * th; v[0].c = abgr; v[0].x = x; v[0].y = y; v[0].z = 0;
    v[1].u = u1 * tw; v[1].v = v1 * th; v[1].c = abgr; v[1].x = x + w; v[1].y = y + h; v[1].z = 0;
    sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, 2, 0, v);
}

/* varios sprites con la misma textura y color en una sola llamada de dibujo (el texto: una por frase, no por letra).
 * q: n grupos de 8 floats (x, y, w, h, u0, v0, u1, v1) con uv normalizadas */
void r_sprites(int tex, const float *q, int n, unsigned int abgr)
{
    if (n <= 0 || list_full(1024 + n * 2 * (int)sizeof(SV))) return;
    r_bind_texture(tex);
    SV *v = (SV *)sceGuGetMemory(n * 2 * sizeof(SV));
    float tw = 1, th = 1;
    if (tex >= 0) { tw = gd.tex[tex].w; th = gd.tex[tex].h; }
    for (int i = 0; i < n; i++, q += 8) {
        SV *a = &v[i * 2], *b = &v[i * 2 + 1];
        a->u = q[4] * tw; a->v = q[5] * th; a->c = abgr; a->x = q[0]; a->y = q[1]; a->z = 0;
        b->u = q[6] * tw; b->v = q[7] * th; b->c = abgr; b->x = q[0] + q[2]; b->y = q[1] + q[3]; b->z = 0;
    }
    sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, n * 2, 0, v);
}

/* sprite girado: rectangulo de w x h centrado en (cx, cy) y girado ang radianes (dos triangulos en 2D) */
void r_sprite_rot(int tex, float cx, float cy, float w, float h, float ang, unsigned int abgr)
{
    if (list_full(1024)) return;
    r_bind_texture(tex);
    float tw = 1, th = 1;
    if (tex >= 0) { tw = gd.tex[tex].w; th = gd.tex[tex].h; }
    float c = cosf(ang), sn = sinf(ang);
    const float px[4] = {-0.5f, 0.5f, 0.5f, -0.5f}, py[4] = {-0.5f, -0.5f, 0.5f, 0.5f};
    const float pu[4] = {0, 1, 1, 0}, pv[4] = {0, 0, 1, 1};
    static const int ord[6] = {0, 1, 2, 0, 2, 3};
    SV *v = (SV *)sceGuGetMemory(6 * sizeof(SV));
    for (int i = 0; i < 6; i++) {
        int k = ord[i];
        float x = px[k] * w, y = py[k] * h;
        v[i].u = pu[k] * tw; v[i].v = pv[k] * th; v[i].c = abgr;
        v[i].x = cx + x * c - y * sn; v[i].y = cy + x * sn + y * c; v[i].z = 0;
    }
    sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, 6, 0, v);
}

void r_rect(float x, float y, float w, float h, unsigned int abgr)
{
    if (list_full(1024)) return;
    r_bind_texture(-1);
    SV *v = (SV *)sceGuGetMemory(2 * sizeof(SV));
    v[0].u = 0; v[0].v = 0; v[0].c = abgr; v[0].x = x; v[0].y = y; v[0].z = 0;
    v[1].u = 0; v[1].v = 0; v[1].c = abgr; v[1].x = x + w; v[1].y = y + h; v[1].z = 0;
    sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, 2, 0, v);
}

/* punto del mundo -> pixel de pantalla (con la curvatura); 0 si queda detras de la camara */
int r_project(V3 w, float *sx, float *sy)
{
    V3 v = m34_point(&r_view, w);
    if (v.z < r_near) return 0;
    float zc = ZA * v.z + ZB, zz = zc * zc;
    float x = v.x + (-0.0005f / P00) * zz, y = v.y + (-0.0003f / P11) * zz;
    *sx = SCR_W * 0.5f * (1.0f + x * P00 / v.z);
    *sy = SCR_H * 0.5f * (1.0f - y * P11 / v.z);
    return 1;
}
/* tamano en pixeles de algo de "size" unidades del mundo en ese punto (0 si esta detras de la camara) */
float r_world_px(V3 w, float size)
{
    V3 v = m34_point(&r_view, w);
    return v.z < r_near ? 0 : size * P00 * SCR_W * 0.5f / v.z;
}
