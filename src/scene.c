/* scene.c - estado de la escena y logica de la pista: Track.cs, TrackChunk.cs, TrackChunkCollection.cs,
 * Selector/Randomizer/RandomizerTarget/SpawnPoint, Group, RandomizeOffset, Mirror, MovingTrain, MovingCoin,
 * CoinPool, CoinPlaceholder, CoinLine, CoinJumpCurve, PickupDefault, PickupRotate, RendererActivator.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <float.h>
#include "scene.h"
#include "render.h"
#include "spawn.h"
#include "devlog.h"
#include <pspkernel.h>

NodeRT *nrt;

float (*scene_jump_length)(float speed, float height);
float scene_jump_height_normal = 20.0f, scene_jump_height_super = 40.0f;
float scene_current_level_speed = 110.0f;
float scene_char_z;

/* ------------------------------------------------------------ escena */
static void update_world_rec(int n, const M34 *parent)
{
    NodeRT *r = &nrt[n];
    M34 local;
    m34_trs(&local, r->lpos, r->lrot, r->lscl);
    if (parent) m34_mul(&r->world, parent, &local);
    else r->world = local;
    for (int c = gd.nodes[n].first_child; c >= 0; c = gd.nodes[c].next_sibling)
        update_world_rec(c, &r->world);
}

void scene_update_world(int n)
{
    int p = gd.nodes[n].parent;
    update_world_rec(n, p >= 0 ? &nrt[p].world : NULL);
}

void scene_set_active_recursive(int n, int on)
{
    nrt[n].active = on;
    if (!on && node_comp(n, C_GROUP, NULL)) { /* OnDisable -> UpdateChildren */ }
    for (int c = gd.nodes[n].first_child; c >= 0; c = gd.nodes[c].next_sibling)
        scene_set_active_recursive(c, on);
}

static int first_mesh_in_subtree(int n)
{
    if (node_comp(n, C_MESH, NULL)) return n;
    for (int c = gd.nodes[n].first_child; c >= 0; c = gd.nodes[c].next_sibling) {
        int r = first_mesh_in_subtree(c);
        if (r >= 0) return r;
    }
    return -1;
}

static int has_collider(int n)
{
    return node_comp(n, C_BOX, NULL) || node_comp(n, C_SPHERE, NULL) || node_comp(n, C_CAPSULE, NULL);
}

static int find_parent_collider(int n)
{
    for (; n >= 0; n = gd.nodes[n].parent)
        if (has_collider(n)) return n;
    return -1;
}

static int is_selector(int n)
{
    return node_comp(n, C_RANDOMIZER, NULL) || node_comp(n, C_RANDTARGET, NULL) || node_comp(n, C_SPAWNPOINT, NULL) ||
           node_comp(n, C_RANDHOLD, NULL) || node_comp(n, C_SPAWNEGG, NULL);
}

static int is_group(int n) { return node_comp(n, C_GROUP, NULL) || node_comp(n, C_SSGROUP, NULL); }

static int ss_groups_on;

static void group_update_children(int n)
{
    int ga = node_comp(n, C_SSGROUP, NULL) ? ss_groups_on : 0;
    int on = ga && nrt[n].active;
    for (int c = gd.nodes[n].first_child; c >= 0; c = gd.nodes[c].next_sibling)
        scene_set_active_recursive(c, on);
}

void scene_glow_visible(int glow, int vis)
{
    if (glow < 0) return;
    int m = first_mesh_in_subtree(glow);
    if (m >= 0) nrt[m].rend = vis;
}

/* componentes de dibujo de cada nodo y ramas sin nada que dibujar, calculados una vez al arrancar:
 * el recorrido de cada fotograma no tiene que buscar entre los componentes ni bajar por ramas de
 * colliders, triggers y puntos de aparicion (miles de lecturas de memoria dispersas en la PSP real) */
static const uint32_t **cmesh, **cskin;
static unsigned char *subdraw;

static int calc_subdraw(int n)
{
    int any = cmesh[n] || cskin[n];
    for (int c = gd.nodes[n].first_child; c >= 0; c = gd.nodes[c].next_sibling) any |= calc_subdraw(c);
    subdraw[n] = (unsigned char)any;
    return any;
}

void scene_init(void)
{
    nrt = calloc(gd.nnodes, sizeof(NodeRT));
    cmesh = calloc(gd.nnodes, sizeof(*cmesh));
    cskin = calloc(gd.nnodes, sizeof(*cskin));
    subdraw = calloc(gd.nnodes, 1);
    for (int i = 0; i < gd.nnodes; i++) {
        cmesh[i] = node_comp(i, C_MESH, NULL);
        cskin[i] = node_comp(i, C_SKIN, NULL);
    }
    for (int i = 0; i < gd.nnodes; i++) if (gd.nodes[i].parent < 0) calc_subdraw(i);
    for (int i = 0; i < gd.nnodes; i++) {
        NodeFile *f = &gd.nodes[i];
        NodeRT *r = &nrt[i];
        r->lpos = v3(f->pos[0], f->pos[1], f->pos[2]);
        r->lrot = q4(f->rot[0], f->rot[1], f->rot[2], f->rot[3]);
        r->lscl = v3(f->scl[0], f->scl[1], f->scl[2]);
        r->active = f->active;
        const uint32_t *m = node_comp(i, C_MESH, NULL);
        const uint32_t *sk = node_comp(i, C_SKIN, NULL);
        r->rend = m ? m[1] : (sk ? sk[1] : 0);
        const uint32_t *c;
        r->col = 1;
        if ((c = node_comp(i, C_BOX, NULL)) || (c = node_comp(i, C_SPHERE, NULL)) || (c = node_comp(i, C_CAPSULE, NULL)))
            r->col = c[1];
        r->letter_mesh = -1;
    }
    /* efectos de los Awake() del original */
    for (int i = 0; i < gd.nnodes; i++) {
        const uint32_t *c;
        if (node_comp(i, C_RENDACT, NULL)) nrt[i].rend = 0;
        if ((c = node_comp(i, C_PICKUPDEFAULT, NULL))) {
            if ((int)c[0] >= 0) nrt[c[0]].rend = 0;
            scene_glow_visible((int)c[1], 0);
        }
        if ((c = node_comp(i, C_DAILYLETTER, NULL))) {
            if ((int)c[0] >= 0) nrt[c[0]].rend = 0;
            scene_glow_visible((int)c[1], 0);
            if ((int)c[2] >= 0) nrt[c[2]].rend = 0;
        }
        if ((c = node_comp(i, C_MOVINGTRAIN, NULL))) {
            float speed = u2f(c[0]), count = u2f(c[1]);
            int ch = gd.nodes[i].first_child;
            if (ch >= 0) nrt[ch].lpos = v3(0, -200, 0);
            uint32_t *b = (uint32_t *)node_comp(i, C_BOX, NULL);
            if (b) {
                float sz = u2f(b[7]) / (1.0f + speed);
                float cz = (30.0f * count + 1.0f) / (1.0f + speed);
                union { float f; uint32_t u; } cv;
                cv.f = sz; b[7] = cv.u;
                cv.f = 0.0f; b[2] = cv.u;
                cv.f = 15.2f; b[3] = cv.u;
                cv.f = cz; b[4] = cv.u;
            }
        }
        if (node_comp(i, C_MOVINGCOIN, NULL)) {
            int ch = gd.nodes[i].first_child;
            if (ch >= 0) nrt[ch].lpos = v3(0, -200, 0);
        }
    }
    for (int i = 0; i < gd.nnodes; i++) {
        if (is_selector(i))
            for (int c = gd.nodes[i].first_child; c >= 0; c = gd.nodes[c].next_sibling)
                scene_set_active_recursive(c, 0);
        if (is_group(i)) group_update_children(i);
    }
    for (int i = 0; i < gd.nnodes; i++)
        if (gd.nodes[i].parent < 0) scene_update_world(i);
}

void scene_ssgroups(int on)
{
    ss_groups_on = on;
    for (int i = 0; i < gd.nnodes; i++)
        if (node_comp(i, C_SSGROUP, NULL)) group_update_children(i);
}

void scene_draw_subtree(int n)
{
    if (!subdraw[n] || nrt[n].taken) return;
    NodeRT *r = &nrt[n];
    if (r->active && r->rend && !r->hidden) {
        const uint32_t *m = cmesh[n];
        if (m) {
            int mesh = m[0], nm = m[2];
            int mats[4];
            for (int k = 0; k < nm && k < 4; k++) mats[k] = (int)m[3 + k];
            if (r->letter_mesh >= 0) mesh = r->letter_mesh;
            int nsub = m[3 + nm];
            if (nsub > 0) {
                /* malla combinada (static batching): solo las submallas indicadas, en coordenadas de mundo */
                int smats[4] = {-1, -1, -1, -1};
                for (int k = 0; k < nsub && k < 4; k++) {
                    int si = m[4 + nm + k];
                    if (si < 4) smats[si] = mats[k < nm ? k : nm - 1];
                }
                M34 id; m34_identity(&id);
                r_draw_mesh(mesh, &id, smats, 4, 1.0f);
            } else {
                r_draw_mesh(mesh, &r->world, mats, nm, 1.0f);
            }
        }
    }
    if (r->active && r->rend) {
        const uint32_t *sk = cskin[n];
        if (sk) {
            int mesh = sk[0], nm = sk[2];
            int mats[4];
            for (int k = 0; k < nm && k < 4; k++) mats[k] = (int)sk[3 + k];
            int nb = sk[3 + nm];
            static M34 bones[64];
            Mesh *me = &gd.meshes[mesh];
            if (nb > 64) nb = 64;
            for (int k = 0; k < nb; k++) {
                int bn = (int)sk[4 + nm + k];
                const M34 *bw = bn >= 0 ? &nrt[bn].world : &r->world;
                if (k < me->nbind) m34_mul(&bones[k], bw, &me->bind[k]);
                else bones[k] = *bw;
            }
            r_draw_skinned(mesh, bones, nb, mats, nm);
        }
    }
    for (int c = gd.nodes[n].first_child; c >= 0; c = gd.nodes[c].next_sibling)
        scene_draw_subtree(c);
}

/* ------------------------------------------------------------ monedas */
CoinRT coins[MAX_COINS];
int coin_mesh_node = -1, coin_glow_node = -1;
static V3 coin_local[MAX_COINS];

/* CoinLineManager de la 1.13: altura por encima de la cual las lineas de monedas van escondidas hasta que el pogo las
 * ensena (CoinLine.topLevelHight, 70 en su constructor). Negativo: sin esa mecanica (los demas mapas) */
float scene_coin_toplevel_y = -1.0f;

/* CoinLineManager.ToggleLines: ensena o esconde las monedas de las lineas altas */
void scene_coins_toplevel_visible(int vis)
{
    if (scene_coin_toplevel_y < 0) return;
    for (int i = 0; i < MAX_COINS; i++)
        if (coins[i].active && coins[i].pos.y > scene_coin_toplevel_y) coins[i].visible = vis ? 1 : 0;
}

/* CoinLineManager.ClearTopLevelLines (lo llama Jetpack.Begin de la 1.13): quita las monedas de las lineas altas. Sin
 * esto, si el pogo las habia ensenado, el jetpack (que vuela a 95) se llevaba las de 91 de regalo */
void scene_coins_toplevel_clear(void)
{
    if (scene_coin_toplevel_y < 0) return;
    for (int i = 0; i < MAX_COINS; i++)
        if (coins[i].active && coins[i].owner >= 0 && coins[i].pos.y > scene_coin_toplevel_y &&
            node_comp(coins[i].owner, C_COINLINE, NULL)) coins[i].active = 0;
}

int coin_spawn(V3 pos, int owner)
{
    for (int i = 0; i < MAX_COINS; i++) {
        CoinRT *c = &coins[i];
        if (c->active) continue;
        memset(c, 0, sizeof(*c));
        c->active = 1; c->collider = 1; c->visible = 1;
        c->pos = pos;
        c->owner = owner;
        c->pivot = v3(0, 6, 0);
        c->rot_z = pos.z;
        if (owner >= 0) {
            M34 inv;
            m34_inverse(&inv, &nrt[owner].world);
            coin_local[i] = m34_point(&inv, pos);
        }
        return i;
    }
    static int warned;
    if (!warned++) dlog("AVISO se acabaron las %d monedas del pool: faltaran monedas en la via", MAX_COINS);
    return -1;
}

void coin_release_owner(int owner)
{
    for (int i = 0; i < MAX_COINS; i++)
        if (coins[i].active && coins[i].owner == owner) coins[i].active = 0;
}

void coins_release_inair(void) { coin_release_owner(-2); }

void coins_update(float dt)
{
    (void)dt;
    for (int i = 0; i < MAX_COINS; i++) {
        CoinRT *c = &coins[i];
        if (!c->active || c->owner < 0) continue;
        c->pos = m34_point(&nrt[c->owner].world, coin_local[i]);
    }
}

extern float game_time;

void coins_draw(void)
{
    if (coin_mesh_node < 0) return;
    int nw;
    const uint32_t *m = node_comp(coin_mesh_node, C_MESH, &nw);
    const uint32_t *g = coin_glow_node >= 0 ? node_comp(coin_glow_node, C_MESH, NULL) : NULL;
    if (!m) return;
    int mats[4] = {(int)m[3], -1, -1, -1};
    int gmats[4] = {g ? (int)g[3] : -1, -1, -1, -1};
    V3 cam = r_cam_pos;
    /* todas las monedas en una sola llamada al GE (r_draw_mesh_batch) */
    static M34 cw[MAX_COINS];
    int ncw = 0;
    for (int i = 0; i < MAX_COINS; i++) {
        CoinRT *c = &coins[i];
        if (!c->active || !c->visible) continue;
        if (c->pos.z < cam.z - 10.0f || c->pos.z > cam.z + r_fog_end) continue;
        /* PickupRotate: rotacion en Y = tiempo*180 + z*0.9 */
        float ang = game_time * 180.0f + c->rot_z * 0.9f;
        V3 p = v3add(c->pos, c->pivot);
        m34_trs(&cw[ncw++], p, qeuler(0, ang, 0), v3(1, 1, 1));
        if (g) {
            /* Glow/Plane: un plano levantado de cara a la camara (-90 grados en x), 3.3 por delante de la moneda y sin
             * girar con ella. Antes salia tumbado (sin su rotacion) y se veia como un cuadro con el borde dorado.
             * Additive (falloff): la intensidad baja con la distancia, 1 - (d / 200)^2 */
            const NodeRT *gr = &nrt[coin_glow_node];
            float d = v3len(v3sub(p, cam)) / 200.0f, k = 1.0f - d * d;
            if (k > 0.02f) {
                M34 gw;
                m34_trs(&gw, v3add(p, gr->lpos), gr->lrot, gr->lscl);
                r_draw_mesh(g[0], &gw, gmats, 1, k);
            }
        }
    }
    /* todas en una llamada solo en el mapa de la 1.5.2; en el clasico una a una, como antes */
    if (r_light) r_draw_mesh_batch((int)m[0], mats[0], cw, ncw, 1.0f);
    else for (int i = 0; i < ncw; i++) r_draw_mesh((int)m[0], &cw[i], mats, 1, 1.0f);
}

/* ------------------------------------------------------------ MovingTrain / MovingCoin */
/* el peor caso medido son ~120 (trainTops_moving_multiple + bridge_various, con sus monedas) */
#define MAX_MOVING 256
static int moving_nodes[MAX_MOVING];
static int moving_auto[MAX_MOVING];
static int nmoving;

/* el enabled del collider tal y como viene en la escena (1 si el nodo no tiene) */
static int scene_col_enabled(int n)
{
    const uint32_t *c;
    if ((c = node_comp(n, C_BOX, NULL)) || (c = node_comp(n, C_SPHERE, NULL)) || (c = node_comp(n, C_CAPSULE, NULL))) return c[1] != 0;
    return 1;
}

static void moving_add(int n)
{
    for (int i = 0; i < nmoving; i++) if (moving_nodes[i] == n) { moving_auto[i] = 0; return; }
    static int peak, warned;
    if (nmoving < MAX_MOVING) {
        moving_auto[nmoving] = 0;
        moving_nodes[nmoving++] = n;
        nrt[n].col = scene_col_enabled(n);
        if (nmoving > peak && nmoving > MAX_MOVING * 3 / 4) dlog("Objetos en movimiento: nuevo pico %d de %d", peak = nmoving, MAX_MOVING);
        return;
    }
    /* sin sitio: el tren se quedaria escondido bajo la via con el collider activo (obstaculo invisible).
     * Mejor quitarle tambien el collider. */
    nrt[n].col = 0;
    if (!warned++) dlog("AVISO lista de objetos en movimiento llena (%d): %s se desactiva", MAX_MOVING, gd.strings[gd.nodes[n].name]);
}

static void moving_remove(int n)
{
    for (int i = 0; i < nmoving; i++)
        if (moving_nodes[i] == n) {
            moving_nodes[i] = moving_nodes[--nmoving];
            moving_auto[i] = moving_auto[nmoving];
            return;
        }
}

static float moving_speed(int n)
{
    const uint32_t *c = node_comp(n, C_MOVINGTRAIN, NULL);
    if (!c) c = node_comp(n, C_MOVINGCOIN, NULL);
    return c ? u2f(c[0]) : 1.0f;
}

void moving_update(float charZ, float dt, float speed)
{
    for (int i = 0; i < nmoving; i++) {
        int n = moving_nodes[i];
        int ch = gd.nodes[n].first_child;
        if (ch < 0) continue;
        float s = moving_speed(n);
        if (moving_auto[i]) {
            /* piloto automatico tras morir: sigue avanzando hacia la camara */
            nrt[ch].lpos.z -= dt * speed * s;
        } else {
            float wz = m34_pos(&nrt[n].world).z;
            nrt[ch].lpos = v3(0, 0, (wz - charZ) * s);
        }
        scene_update_world(ch);
    }
}

void moving_autopilot(float charZ)
{
    for (int i = 0; i < nmoving; i++) {
        int n = moving_nodes[i];
        float z = m34_pos(&nrt[n].world).z;
        const uint32_t *b = node_comp(n, C_BOX, NULL);
        if (b) z += u2f(b[4]) - u2f(b[7]) * 0.5f;
        if (z - charZ < 200.0f) moving_auto[i] = 1;
    }
}

/* ------------------------------------------------------------ PickupRotate */
#define MAX_ROT 256
static int rot_nodes[MAX_ROT], nrot;

void pickups_update(float t)
{
    for (int i = 0; i < nrot; i++) {
        int n = rot_nodes[i];
        const uint32_t *c = node_comp(n, C_PICKUPROTATE, NULL);
        if (!c || !nrt[n].rotating || (int)c[0] < 0) continue;
        int tg = c[0];
        nrt[tg].lrot = qeuler(0, t * u2f(c[1]) + nrt[n].rot_phase * u2f(c[2]), 0);
        scene_update_world(tg);
    }
}

static void rot_add(int n)
{
    for (int i = 0; i < nrot; i++) if (rot_nodes[i] == n) return;
    if (nrot < MAX_ROT) rot_nodes[nrot++] = n;
    else { static int warned; if (!warned++) dlog("AVISO demasiados power-ups girando (%d)", MAX_ROT); }
}

static void rot_remove(int n)
{
    for (int i = 0; i < nrot; i++) if (rot_nodes[i] == n) { rot_nodes[i] = rot_nodes[--nrot]; return; }
}

/* ------------------------------------------------------------ TrackObject */
static int is_trackobject(int n)
{
    return node_comp(n, C_TRACKOBJECT, NULL) || node_comp(n, C_MIRROR, NULL) || node_comp(n, C_RENDACT, NULL) ||
           node_comp(n, C_PICKUPDEFAULT, NULL) || node_comp(n, C_PICKUPROTATE, NULL) || node_comp(n, C_COINPLACE, NULL) ||
           node_comp(n, C_DAILYLETTER, NULL);
}

/* ---- DailyLetterPickup: la letra que toca de la palabra del dia (0: ninguna, la letra no sale) ----
 * DailyLetterPickupManager avisa a todas las letras que hay en la via cuando cambia la letra (2 s despues de coger
 * una), asi que se guardan las activas */
#define MAX_LETTERS 16
static char daily_letter;
static int letter_nodes[MAX_LETTERS], nletters;

static void letter_show(int n)
{
    const uint32_t *c = node_comp(n, C_DAILYLETTER, NULL);
    if (!c) return;
    int idx = daily_letter - 'A';
    int vis = idx >= 0 && idx < (int)c[3] && !nrt[n].picked;
#ifdef AT_LETTERS
    dlog("LETRA en la via %c visible %d (z %.0f)", daily_letter ? daily_letter : '-', vis, m34_pos(&nrt[n].world).z);
#endif
    if (vis && (int)c[2] >= 0) nrt[c[2]].letter_mesh = (int16_t)c[4 + idx];
    if ((int)c[0] >= 0) nrt[c[0]].rend = vis;
    if ((int)c[2] >= 0) nrt[c[2]].rend = vis;
    scene_glow_visible((int)c[1], vis);
    int pc = find_parent_collider(n);
    if (pc >= 0) nrt[pc].col = vis;
}

void scene_set_daily_letter(char l)
{
    daily_letter = l;
    for (int i = 0; i < nletters; i++) letter_show(letter_nodes[i]);
}

#ifdef AT_LETTERS
/* prueba: posicion de la letra visible mas cercana por delante */
int scene_letter_ahead(float z, V3 *out)
{
    float best = 1e9f;
    for (int i = 0; i < nletters; i++) {
        int n = letter_nodes[i];
        if (nrt[n].picked || !daily_letter) continue;
        V3 p = m34_pos(&nrt[n].world);
        if (p.z > z && p.z - z < best) { best = p.z - z; *out = p; }
    }
    return best < 1e9f;
}
#endif

void scene_letter_picked(int n)
{
    for (int k = n; k >= 0; k = gd.nodes[k].parent)
        if (node_comp(k, C_DAILYLETTER, NULL)) { nrt[k].picked = 1; letter_show(k); return; }
}

#if DEVLOG
/* diagnostico: power-ups visibles por delante; al pasar a su lado sin cogerlo se escribe por que */
#define MAX_PKDIAG 16
static int pkdiag[MAX_PKDIAG], npkdiag;
void scene_pickup_diag(V3 ch, int (*overlaps)(int col_node))
{
    for (int i = 0; i < npkdiag; i++) {
        int n = pkdiag[i];
        V3 p = m34_pos(&nrt[n].world);
        if (p.z > ch.z) continue;
        pkdiag[i--] = pkdiag[--npkdiag];
        if (nrt[n].picked || !nrt[n].active) continue;
        if (fabsf(p.x - ch.x) > 8.0f || fabsf(p.y - ch.y) > 25.0f) continue;   /* en otro carril o muy por encima */
        int pc = find_parent_collider(n);
        dlog("POWERUP %s no cogido: pos %.0f %.0f %.0f, personaje %.0f %.0f %.0f, collider %s col %d activo %d toca %d",
             gd.strings[gd.nodes[n].name], p.x, p.y, p.z, ch.x, ch.y, ch.z, pc >= 0 ? gd.strings[gd.nodes[pc].name] : "-",
             pc >= 0 ? nrt[pc].col : -1, pc >= 0 ? nrt[pc].active : -1, pc >= 0 && overlaps ? overlaps(pc) : -1);
        if (pc >= 0) {
            const uint32_t *sc = node_comp(pc, C_SPHERE, NULL);
            char path[256]; int l = 0;
            for (int k = pc; k >= 0 && l < 200; k = gd.nodes[k].parent)
                l += snprintf(path + l, sizeof(path) - l, "%s[a%d h%d t%d]<", gd.strings[gd.nodes[k].name], nrt[k].active, nrt[k].hidden, nrt[k].taken);
            dlog("   esfera %d enabled %d trig %d r %.1f | %s", sc != NULL, sc ? (int)sc[1] : -1, sc ? (int)sc[0] : -1, sc ? u2f(sc[5]) : 0, path);
        }
    }
}
#if defined(AT_PKTEST) || defined(AT_EGGS)
int scene_pickup_ahead(float z, V3 *out)
{
    float best = 1e9f;
    for (int i = 0; i < npkdiag; i++) {
        int n = pkdiag[i];
        if (nrt[n].picked || !nrt[n].active) continue;
        V3 p = m34_pos(&nrt[n].world);
        if (p.z > z && p.z - z < best) { best = p.z - z; *out = p; }
    }
    return best < 1e9f;
}
#endif
static void pkdiag_add(int n)
{
    for (int i = 0; i < npkdiag; i++) if (pkdiag[i] == n) return;
    if (npkdiag < MAX_PKDIAG) pkdiag[npkdiag++] = n;
}
#endif

static void obj_activate(int n)
{
    const uint32_t *c;
    if (node_comp(n, C_MIRROR, NULL)) {
        float sgn = (float)(rnd_range(0, 2) * 2 - 1);
        for (int ch = gd.nodes[n].first_child; ch >= 0; ch = gd.nodes[ch].next_sibling)
            nrt[ch].lpos.x *= sgn;
        scene_update_world(n);
    }
    if (node_comp(n, C_RENDACT, NULL)) nrt[n].rend = 1;
    if (node_comp(n, C_COIN, NULL)) {
        /* moneda suelta (la de MovingCoin): vuelve a estar disponible al reutilizar el tramo */
        int pc = find_parent_collider(n);
        if (pc >= 0) nrt[pc].col = 1;
        nrt[n].taken = 0;
        nrt[n].picked = 0;
    }
    if ((c = node_comp(n, C_PICKUPDEFAULT, NULL))) {
        int pc = find_parent_collider(n);
        if (pc >= 0) nrt[pc].col = 1;
        if ((int)c[0] >= 0) nrt[c[0]].rend = 1;
        scene_glow_visible((int)c[1], 1);
        nrt[n].picked = 0;
#if DEVLOG
        pkdiag_add(n);
#endif
    }
    if (node_comp(n, C_DAILYLETTER, NULL)) {
        nrt[n].picked = 0;
        int known = 0;
        for (int i = 0; i < nletters; i++) known |= letter_nodes[i] == n;
        if (!known && nletters < MAX_LETTERS) letter_nodes[nletters++] = n;
        letter_show(n);   /* sin letra pendiente (palabra completa) no aparece */
    }
    if (node_comp(n, C_PICKUPROTATE, NULL)) {
        nrt[n].rot_phase = m34_pos(&nrt[n].world).z;
        nrt[n].rotating = 1;
        rot_add(n);
    }
    if (node_comp(n, C_COINPLACE, NULL)) coin_spawn(m34_pos(&nrt[n].world), n);
    if ((c = node_comp(n, C_COINLINE, NULL))) {
        float len = u2f(c[0]), sp = u2f(c[1]);
        V3 p = m34_pos(&nrt[n].world), f = v3norm(m34_col(&nrt[n].world, 2));
        for (float t = 0; t < len; t += sp) {
            V3 cp = v3add(p, v3scale(f, t));
            int ci = coin_spawn(cp, n);
            /* CoinLine.OnActivate de la 1.13: las lineas por encima de topLevelHight se colocan escondidas
             * (CoinLineManager.AddLine) y solo las ensena el pogo, que es quien sube hasta ellas */
            if (ci >= 0 && scene_coin_toplevel_y >= 0 && cp.y > scene_coin_toplevel_y) coins[ci].visible = 0;
        }
    }
    if ((c = node_comp(n, C_COINJUMP, NULL))) {
        float offset = u2f(c[1]), sp = u2f(c[2]), br = u2f(c[3]), er = u2f(c[4]);
        float h = c[5] ? scene_jump_height_super : scene_jump_height_normal;
        float L = scene_jump_length ? scene_jump_length(scene_current_level_speed, h) : 100.0f;
        V3 p = m34_pos(&nrt[n].world);
        V3 f = v3norm(m34_col(&nrt[n].world, 2)), u = v3norm(m34_col(&nrt[n].world, 1));
        for (float t = br * L; t < er * L; t += sp) {
            float r = t / L;
            V3 q = v3add(p, v3add(v3scale(f, L * (r - offset)), v3scale(u, 4.0f * r * (1.0f - r) * h)));
            coin_spawn(q, n);
        }
        /* group.UpdateChildren() */
        for (int pn = n; pn >= 0; pn = gd.nodes[pn].parent)
            if (is_group(pn)) { group_update_children(pn); break; }
    }
    if (node_comp(n, C_MOVINGTRAIN, NULL) || node_comp(n, C_MOVINGCOIN, NULL)) {
        moving_add(n);
        moving_update(scene_char_z, 0, 0);
    }
}

static void obj_deactivate(int n)
{
    const uint32_t *c;
    if (node_comp(n, C_RENDACT, NULL)) nrt[n].rend = 0;
    if ((c = node_comp(n, C_PICKUPDEFAULT, NULL))) {
        if ((int)c[0] >= 0) nrt[c[0]].rend = 0;
        scene_glow_visible((int)c[1], 0);
    }
    if ((c = node_comp(n, C_DAILYLETTER, NULL))) {
        if ((int)c[0] >= 0) nrt[c[0]].rend = 0;
        if ((int)c[2] >= 0) nrt[c[2]].rend = 0;
        scene_glow_visible((int)c[1], 0);
        for (int i = 0; i < nletters; i++)
            if (letter_nodes[i] == n) { letter_nodes[i] = letter_nodes[--nletters]; break; }
    }
    if (node_comp(n, C_PICKUPROTATE, NULL)) { nrt[n].rotating = 0; rot_remove(n); }
    if (node_comp(n, C_COINPLACE, NULL) || node_comp(n, C_COINLINE, NULL) || node_comp(n, C_COINJUMP, NULL))
        coin_release_owner(n);
    if (node_comp(n, C_MOVINGTRAIN, NULL) || node_comp(n, C_MOVINGCOIN, NULL)) {
        moving_remove(n);
        int ch = gd.nodes[n].first_child;
        if (ch >= 0) { nrt[ch].lpos = v3(0, -100, 0); scene_update_world(ch); }
    }
}

/* ------------------------------------------------------------ TrackChunkCollection */
typedef struct {
    int node;
    float zSize, zMin, zMax;
    int prob, tutorial;
    int *objs, nobjs;
    int ncp; int cp_track[16]; float cp_z[16];
    /* obstaculos escondidos por la tabla o al revivir (hiddenObstacles: en el original un diccionario sin limite).
     * Antes eran 64 fijos: en bonus_long (119 objetos) y trainTops_moving_combined (73) los que no cabian se
     * escondian sin apuntarlos y no volvian nunca (el tramo salia vacio en las carreras siguientes). Crece al usarse */
    int *hidden; float *hidden_y; int nhidden, hidden_cap;
} Chunk;

#define MAX_CHUNKS 96
static Chunk chunks[MAX_CHUNKS];
static int nchunks;
static int order[MAX_CHUNKS];          /* ordenados por zMinimum (como AddToChunks) */
static int coll_active[MAX_CHUNKS], ncoll_active, last_added = -1;
static int random_space[1024], nrandom;

int track_active[MAX_ACTIVE_CHUNKS];
int track_nactive;
float track_spacing = 20.0f;
int track_tutorial, track_running_tutorial;
static float track_chunk_z;
static int first_chunk = 1;
static int track_left = -1, track_right = -1, jetpack_landing = -1, tutorial_chunk = -1;
static float clean_up_distance = 300.0f, track_ahead = 1500.0f;

int track_chunk_node(int ci) { return chunks[ci].node; }
int track_chunk_overlaps(int ci, float z0, float z1)
{
    float a = nrt[chunks[ci].node].lpos.z;
    return a <= z1 && a + chunks[ci].zSize >= z0;
}

static int chunk_of_node(int n)
{
    for (int i = 0; i < nchunks; i++) if (chunks[i].node == n) return i;
    return -1;
}

static void collect_objs(int n, int *buf, int *cnt, int max)
{
    if (is_trackobject(n) || node_comp(n, C_COINLINE, NULL) || node_comp(n, C_COINJUMP, NULL) ||
        node_comp(n, C_MOVINGTRAIN, NULL) || node_comp(n, C_MOVINGCOIN, NULL)) {
        if (*cnt < max) buf[(*cnt)++] = n;
    }
    for (int c = gd.nodes[n].first_child; c >= 0; c = gd.nodes[c].next_sibling) collect_objs(c, buf, cnt, max);
}

static void recalc(void)
{
    nrandom = 0;
    for (int i = 0; i < ncoll_active; i++)
        for (int j = 0; j < chunks[coll_active[i]].prob && nrandom < 1024; j++) random_space[nrandom++] = i;
}

static void coll_initialize(float z)
{
    ncoll_active = 0;
    last_added = -1;
    for (int i = 0; i < nchunks; i++) {
        Chunk *c = &chunks[order[i]];
        if (c->zMin <= z && z < c->zMax) { coll_active[ncoll_active++] = order[i]; last_added = i; }
    }
    recalc();
}

static void coll_move_forward(float z)
{
    int added = 0, removed = 0;
    for (int i = last_added + 1; i < nchunks; i++) {
        Chunk *c = &chunks[order[i]];
        if (c->zMin > z) break;
        coll_active[ncoll_active++] = order[i];
        added++;
        last_added = i;
    }
    for (int i = 0; i < ncoll_active;) {
        if (chunks[coll_active[i]].zMax < z) {
            memmove(&coll_active[i], &coll_active[i + 1], (ncoll_active - i - 1) * sizeof(int));
            ncoll_active--;
            removed++;
        } else i++;
    }
    if (added || removed) recalc();
}

static int coll_random(void)
{
    if (nrandom <= 0) return -1;
    return coll_active[random_space[rnd_range(0, nrandom)]];
}

/* ------------------------------------------------------------ Track */
void track_init(void)
{
    int level = node_find_root("Level");
    track_left = node_find_child(level, "TrackLeft");
    track_right = node_find_child(level, "TrackRight");
    jetpack_landing = node_find_child(level, "JetpackLanding");
    tutorial_chunk = node_find_path(level, "Chunks/Tutorial");
    if (track_left >= 0 && track_right >= 0)
        track_spacing = v3len(v3sub(node_pos(track_right), node_pos(track_left))) / 2.0f;
    static int objbuf[8192];
    int objpos = 0;
    for (int i = 0; i < gd.nnodes && nchunks < MAX_CHUNKS; i++) {
        const uint32_t *c = node_comp(i, C_TRACKCHUNK, NULL);
        if (!c) continue;
        Chunk *ch = &chunks[nchunks];
        free(ch->hidden); free(ch->hidden_y);   /* si se vuelven a leer los tramos */
        memset(ch, 0, sizeof(*ch));
        ch->node = i;
        ch->zSize = u2f(c[0]);
        ch->prob = c[1];
        ch->zMin = u2f(c[2]);
        ch->zMax = c[3] ? u2f(c[4]) : FLT_MAX;
        ch->tutorial = c[5];
        ch->ncp = c[6] > 16 ? 16 : c[6];
        for (int k = 0; k < ch->ncp; k++) { ch->cp_track[k] = c[7 + 2 * k]; ch->cp_z[k] = u2f(c[8 + 2 * k]); }
        ch->objs = &objbuf[objpos];
        collect_objs(i, ch->objs, &ch->nobjs, 8192 - objpos);
        objpos += ch->nobjs;
        /* AddToChunks: insercion ordenada por zMinimum */
        int pos = 0;
        while (pos < nchunks && chunks[order[pos]].zMin < ch->zMin) pos++;
        memmove(&order[pos + 1], &order[pos], (nchunks - pos) * sizeof(int));
        order[pos] = nchunks;
        nchunks++;
    }
    track_tutorial = 0;
}

float track_ahead_distance(void) { return track_ahead; }
float track_get_x(int idx) { return track_spacing * idx; }
V3 track_pos(float x, float z)
{
    V3 l = track_left >= 0 ? node_pos(track_left) : v3(-20, 0, 0);
    return v3(l.x + x, l.y, l.z + z);
}

static void chunk_deactivate(int ci)
{
    Chunk *c = &chunks[ci];
    for (int i = 0; i < c->nobjs; i++) obj_deactivate(c->objs[i]);
}

static void restore_hidden(Chunk *c)
{
    for (int i = 0; i < c->nhidden; i++) {
        nrt[c->hidden[i]].lpos.y = c->hidden_y[i];
        nrt[c->hidden[i]].hidden = 0;
    }
    c->nhidden = 0;
}

/* RandomizeOffset.ChooseRandomOffset */
static void random_offset(int n)
{
    const uint32_t *c = node_comp(n, C_RANDOFFSET, NULL);
    if (!c) return;
    float opts[3]; int k = 0;
    if (c[0]) opts[k++] = -20.0f;
    if (c[1]) opts[k++] = 0.0f;
    if (c[2]) opts[k++] = 20.0f;
    if (k > 0) nrt[n].lpos.x = opts[rnd_range(0, k)];
}

#define MAXV 2048
static void perform_selection(int n, int *visit, int *nv);
void scene_randhold_init(void);

static int cmp_z_nodes(const void *a, const void *b)
{
    float za = nrt[*(const int *)a].world.m[11], zb = nrt[*(const int *)b].world.m[11];
    return za < zb ? -1 : (za > zb ? 1 : 0);
}

/* Track.PerformRecursiveSelection */
static void recursive_selection(int parent, int sort_spawn)
{
    static int visit_stack[4][MAXV];
    static int act_stack[4][MAXV];
    static int sp_stack[4][256];
    static int depth = 0;
    if (depth >= 4) return;
    int *visit = visit_stack[depth], *act = act_stack[depth], *sps = sp_stack[depth];
    depth++;
    int head = 0, nv = 0, na = 0, nsp = 0;
    visit[nv++] = parent;
    while (head < nv) {
        int g = visit[head++];
        /* Track.PerformRecursiveSelection de la 1.8: los puntos de los huevos (SpawnPointEgg) se ordenan por z junto
         * con los de los power-ups */
        if (sort_spawn && (node_comp(g, C_SPAWNPOINT, NULL) || node_comp(g, C_SPAWNEGG, NULL))) {
            if (nsp < 256) sps[nsp++] = g;
            continue;
        }
        if (node_comp(g, C_RANDOFFSET, NULL)) { random_offset(g); scene_update_world(g); }
        if (na < MAXV) act[na++] = g;
        if (is_selector(g)) {
            perform_selection(g, visit, &nv);
        } else if (!is_group(g)) {
            for (int c = gd.nodes[g].first_child; c >= 0; c = gd.nodes[c].next_sibling)
                if (nv < MAXV) visit[nv++] = c;
        }
    }
    for (int i = 0; i < na; i++) {
        nrt[act[i]].active = 1;
        if (is_group(act[i])) group_update_children(act[i]);
    }
    if (nsp > 0) {
        qsort(sps, nsp, sizeof(int), cmp_z_nodes);
        for (int i = 0; i < nsp; i++) recursive_selection(sps[i], 0);
    }
    depth--;
}

/* RandomizerHold (1.5.2): el ambiente del tramo de carretera sale de una secuencia fija segun la z (cambia cada 3000
 * unidades), desde un punto al azar en cada carrera (RandomizerHold.Initialize) */
static const unsigned char randhold_seq[21] = {0, 1, 2, 3, 0, 4, 5, 1, 0, 2, 4, 1, 3, 2, 0, 5, 1, 0, 3, 1, 3};
static int randhold_start;
/* tramos en los que ha salido el subterraneo (z inicial): por detras se dibuja un fondo del color del tunel */
#define MAX_SUBWAY 32
static float subway_z[MAX_SUBWAY];
static int nsubway;
void scene_randhold_init(void) { randhold_start = rnd_range(0, 21); nsubway = 0; }
int scene_subway_ranges(const float **z) { *z = subway_z; return nsubway; }
static void subway_add(float z)
{
    for (int i = 0; i < nsubway; i++) if (subway_z[i] == z) return;
    if (nsubway < MAX_SUBWAY) { subway_z[nsubway++] = z; return; }
    /* lleno: se sustituye el que mas atras se haya quedado */
    int k = 0;
    for (int i = 1; i < nsubway; i++) if (subway_z[i] < subway_z[k]) k = i;
    subway_z[k] = z;
}

static void perform_selection(int n, int *visit, int *nv)
{
    const uint32_t *c;
    if (node_comp(n, C_SPAWNPOINT, NULL)) {
        spawn_perform_selection(n, visit, nv, MAXV);
        return;
    }
    if (node_comp(n, C_SPAWNEGG, NULL)) {   /* SpawnPointEgg de la 1.8 (mapa de Roma) */
        spawn_egg_selection(n, -1, visit, nv, MAXV);
        return;
    }
    if ((c = node_comp(n, C_RANDHOLD, NULL))) {
        int cnt = c[0];
        int num = (int)floorf(nrt[n].world.m[11] / 3000.0f) + randhold_start;
        int pick = randhold_seq[((randhold_start + num) % 21 + 21) % 21];
#ifdef AT_RANDHOLD
        pick = AT_RANDHOLD;   /* prueba: siempre el mismo ambiente (2 = subterraneo) */
#endif
        for (int i = 0; i < cnt; i++) {
            int t = (int)c[1 + i];
            if (t < 0) continue;
            if (i == pick) {
                if (*nv < MAXV) visit[(*nv)++] = t;
                if (strstr(gd.strings[gd.nodes[t].name], "subway")) subway_add(nrt[n].world.m[11]);
            }
            else scene_set_active_recursive(t, 0);
        }
        return;
    }
    if ((c = node_comp(n, C_RANDTARGET, NULL))) {
        int cnt = c[0];
        int pick = rnd_range(0, cnt);
        for (int i = 0; i < cnt; i++) {
            int t = (int)c[1 + i];
            if (t < 0) continue;
            if (i == pick) { if (*nv < MAXV) visit[(*nv)++] = t; }
            else scene_set_active_recursive(t, 0);
        }
        return;
    }
    /* Randomizer */
    int cnt = 0;
    for (int ch = gd.nodes[n].first_child; ch >= 0; ch = gd.nodes[ch].next_sibling) cnt++;
    int pick = rnd_range(0, cnt), i = 0;
    for (int ch = gd.nodes[n].first_child; ch >= 0; ch = gd.nodes[ch].next_sibling, i++) {
        if (i == pick) { if (*nv < MAXV) visit[(*nv)++] = ch; }
        else scene_set_active_recursive(ch, 0);
    }
}

static int cmp_objs_z(const void *a, const void *b) { return cmp_z_nodes(a, b); }

/* Colocar un tramo (TrackChunk.Activate) recorre su arbol entero varias veces: en la consola costaba 35-65 ms de CPU de
 * golpe (en el emulador no se ve: no cuenta las esperas a la memoria) y ese fotograma se perdia (bajon a 20 FPS justo
 * al aparecer un tramo). El tramo nuevo empieza ~1500 unidades por delante y solo se dibuja hasta 700: hay segundos de
 * margen. Se prepara por partes, unos 2 ms por fotograma, y solo entra en la lista de tramos activos (dibujo y
 * colisiones) cuando esta terminado. Los del principio de la carrera y del jetpack se colocan enteros, como antes */
#ifndef LAY_BUDGET_US
#define LAY_BUDGET_US 2000u
#endif
#define LAY_NEAR 900.0f          /* un tramo que empieza a menos de esto se termina en el acto */
static struct { int ci, stage, cur, obj; float z0; unsigned int us; int frames; } lay_job = {-1, 0, -1, 0, 0, 0, 0};

static void lay_node_world(int n)
{
    NodeRT *r = &nrt[n];
    M34 local;
    m34_trs(&local, r->lpos, r->lrot, r->lscl);
    int p = gd.nodes[n].parent;
    if (p >= 0) m34_mul(&r->world, &nrt[p].world, &local);
    else r->world = local;
}

static int time_up(unsigned int t_end) { return (int)(sceKernelGetSystemTimeLow() - t_end) >= 0; }

/* lo mismo que scene_update_world(root), en preorden y sin pila: se puede cortar y seguir en otro fotograma */
static int upd_step(int root, unsigned int t_end)
{
    int cur = lay_job.cur < 0 ? root : lay_job.cur, k = 0;
    while (cur >= 0) {
        lay_node_world(cur);
        int nx = gd.nodes[cur].first_child;
        if (nx < 0) {
            int c = cur;
            while (c != root && gd.nodes[c].next_sibling < 0) c = gd.nodes[c].parent;
            nx = c == root ? -1 : gd.nodes[c].next_sibling;
        }
        cur = nx;
        if (cur >= 0 && ++k >= 16) { k = 0; if (time_up(t_end)) break; }
    }
    lay_job.cur = cur;
    return cur < 0;
}

/* avanza el tramo a medio colocar hasta t_end (0: hasta terminarlo) */
static void lay_step(unsigned int t_end)
{
    if (lay_job.ci < 0) return;
    unsigned int t0 = sceKernelGetSystemTimeLow();
    if (!t_end) t_end = t0 + 0x40000000u;
    Chunk *c = &chunks[lay_job.ci];
    int n = c->node;
    for (;;) {
        if (lay_job.stage == 0 || lay_job.stage == 2 || lay_job.stage == 5) {
            if (!upd_step(n, t_end)) break;
            lay_job.cur = -1;
            lay_job.stage++;
        } else if (lay_job.stage == 1) {
            recursive_selection(n, 1);
            lay_job.stage++;
        } else if (lay_job.stage == 3) {
            qsort(c->objs, c->nobjs, sizeof(int), cmp_objs_z);
            lay_job.obj = 0;
            lay_job.stage++;
        } else if (lay_job.stage == 4) {
            while (lay_job.obj < c->nobjs) {
                int o = c->objs[lay_job.obj++];
                if (nrt[o].active) obj_activate(o);
                if ((lay_job.obj & 7) == 0 && time_up(t_end)) break;
            }
            if (lay_job.obj < c->nobjs) break;
            lay_job.stage++;
        } else {
            /* terminado: entra en la lista de tramos activos */
            int ci = lay_job.ci;
            lay_job.ci = -1;
            lay_job.us += sceKernelGetSystemTimeLow() - t0;
            if (track_nactive < MAX_ACTIVE_CHUNKS) track_active[track_nactive++] = ci;
            else dlog("AVISO demasiados tramos activos (%d): el tramo %s no tendra colisiones", MAX_ACTIVE_CHUNKS, gd.strings[gd.nodes[n].name]);
            dlog("TRAMO %s z=%d (%d.%d ms en %d fotogramas)", gd.strings[gd.nodes[n].name], (int)(lay_job.z0 + c->zSize),
                 (int)(lay_job.us / 1000), (int)(lay_job.us / 100 % 10), lay_job.frames + 1);
            scene_on_chunk_laid(ci);
            return;
        }
        if (time_up(t_end)) break;
    }
    lay_job.us += sceKernelGetSystemTimeLow() - t0;
    lay_job.frames++;
}

static void lay_finish(void) { lay_step(0); }

static void lay_chunk_ex(int ci, int now)
{
    lay_finish();
    Chunk *c = &chunks[ci];
    int n = c->node;
    nrt[n].lpos = v3(0, 0, track_chunk_z);
    /* el padre de los tramos esta en el origen: la posicion local es la del mundo */
    lay_job.ci = ci; lay_job.stage = 0; lay_job.cur = -1; lay_job.obj = 0;
    lay_job.z0 = track_chunk_z; lay_job.us = 0; lay_job.frames = 0;
    track_chunk_z += c->zSize;
    restore_hidden(c);
    if (now) lay_finish();
}

static void lay_chunk(int ci) { lay_chunk_ex(ci, 1); }

static void cleanup(float charZ)
{
    float lim = charZ - clean_up_distance;
    for (int i = 0; i < track_nactive;) {
        Chunk *c = &chunks[track_active[i]];
        if (nrt[c->node].lpos.z + c->zSize < lim) {
            if (!c->tutorial) chunk_deactivate(track_active[i]);
            memmove(&track_active[i], &track_active[i + 1], (track_nactive - i - 1) * sizeof(int));
            track_nactive--;
        } else i++;
    }
}

static int is_active_chunk(int ci)
{
    if (lay_job.ci == ci) return 1;
    for (int i = 0; i < track_nactive; i++) if (track_active[i] == ci) return 1;
    return 0;
}

static int jet_index_chunk(int idx)
{
    int i = nchunks - 1 - idx;
    if (i < 0) i = 0;
    return order[i];
}

void track_lay_chunks(float charZ, float ahead, int jetpack)
{
    if (nrandom <= 0) return;
    float lim = charZ + ahead;
    /* el que se esta preparando: un poco cada fotograma, entero si ya se acerca (o en el jetpack) */
    if (lay_job.ci >= 0) {
        if (jetpack || lay_job.z0 < charZ + LAY_NEAR) lay_finish();
        else lay_step(sceKernelGetSystemTimeLow() + LAY_BUDGET_US);
    }
    if (track_chunk_z < lim) cleanup(charZ);
    int jet = 0, guard = 0;
    while (track_chunk_z < lim && guard++ < 32) {
        coll_move_forward(track_chunk_z);
        int ci;
        if (first_chunk && track_tutorial && tutorial_chunk >= 0) {
            ci = chunk_of_node(tutorial_chunk);
            first_chunk = 0;
            if (chunks[ci].ncp > 0) track_running_tutorial = 1;
        } else if (jetpack) {
            ci = jet_index_chunk(jet++);
        } else {
            ci = coll_random();
#ifdef AT_CHUNK
            for (int q = 0; q < nchunks; q++)
                if (!strcmp(gd.strings[gd.nodes[chunks[q].node].name], AT_CHUNK) && !is_active_chunk(q) && track_chunk_z > 0) ci = q;
#ifdef AT_CHUNK2
            if (is_active_chunk(ci) || strcmp(gd.strings[gd.nodes[chunks[ci].node].name], AT_CHUNK))
                for (int q = 0; q < nchunks; q++)
                    if (!strcmp(gd.strings[gd.nodes[chunks[q].node].name], AT_CHUNK2) && !is_active_chunk(q) && track_chunk_z > 0) ci = q;
#endif
#endif
            int tries = 0;
            while (ci >= 0 && is_active_chunk(ci) && tries < 1000) { ci = coll_random(); tries++; }
        }
        if (ci < 0) break;
        /* lejos (fuera de la vista): por partes en los fotogramas siguientes */
        /* (solo el mapa de la 1.5.2: el clasico coloca cada tramo entero en el acto, como antes) */
        int far_ = r_light && !jetpack && track_chunk_z >= charZ + LAY_NEAR;
        lay_chunk_ex(ci, !far_);
        if (far_) {
            lay_step(sceKernelGetSystemTimeLow() + LAY_BUDGET_US);
            /* uno lejano por fotograma: al empezar la carrera se colocaban de golpe todos hasta 1500 por delante (el
             * primer fotograma tardaba 60-100 ms en la consola); los siguientes se preparan en los proximos */
            break;
        }
    }
}

float track_lay_jetpack_chunks(float charZ, float flyLength)
{
    track_lay_chunks(charZ, flyLength, 1);
    float res = track_chunk_z - charZ;
    int ci = chunk_of_node(jetpack_landing);
    if (ci >= 0) lay_chunk(ci);
    return res;
}

void track_deactivate_all(void)
{
    lay_finish();
    for (int i = 0; i < track_nactive; i++) chunk_deactivate(track_active[i]);
    /* ya no estan en la via: si no, track_restart los volvia a desactivar todos (otros ~20 ms al volver a jugar
     * tras una carrera larga) */
    track_nactive = 0;
}

/* fin de carrera: el escenario no se dibuja (la libreta tapa todo), asi que se esconden ahi, unos pocos por fotograma,
 * los tramos usados en la carrera. Antes se hacia todo al pulsar PLAY (20-30 ms tras carreras largas, un tiron al
 * empezar la siguiente). Devuelve cuantos quedan por esconder */
int track_hide_used_step(int max)
{
    /* max: microsegundos de CPU por fotograma. Primero se quitan de la via los tramos que estaban en ella (lo que
     * hacia de golpe el menu al pulsar PLAY) y luego se esconden los usados en la carrera */
    unsigned int t0 = sceKernelGetSystemTimeLow();
    if (track_nactive > 0) lay_finish();
    while (track_nactive > 0 && sceKernelGetSystemTimeLow() - t0 < (unsigned)max)
        chunk_deactivate(track_active[--track_nactive]);
    int left = track_nactive;
    for (int i = 0; i < nchunks; i++) {
        if (nrt[chunks[i].node].lpos.y == -1000.0f) continue;
        if (sceKernelGetSystemTimeLow() - t0 >= (unsigned)max) { left++; continue; }
        nrt[chunks[i].node].lpos.y = -1000.0f;
        scene_update_world(chunks[i].node);
    }
    return left;
}

void track_restart(void)
{
    lay_finish();
    scene_randhold_init();
    for (int i = 0; i < nchunks; i++) {
        /* solo los que se colocaron en la carrera anterior (unos 10 de ~50); los demas ya estan escondidos y con
         * su arbol al dia. Recalcular los ~50 arboles enteros eran ~40 ms de CPU en la consola al reiniciar */
        if (nrt[chunks[i].node].lpos.y == -1000.0f) continue;
        nrt[chunks[i].node].lpos.y = -1000.0f;
        scene_update_world(chunks[i].node);
    }
    track_chunk_z = 0;
    coll_initialize(0);
    for (int i = 0; i < track_nactive; i++) chunk_deactivate(track_active[i]);
    track_nactive = 0;
    first_chunk = 1;
    track_running_tutorial = 0;
    for (int i = 0; i < MAX_COINS; i++) coins[i].active = 0;
    nmoving = 0;
}

/* TrackChunk.DeactivateObstacles (choque con la tabla) */
static void deactivate_obstacles_rec(Chunk *c, int n, float maxZ)
{
    if (!node_comp(n, C_SNAP, NULL)) {
        for (int ch = gd.nodes[n].first_child; ch >= 0; ch = gd.nodes[ch].next_sibling)
            deactivate_obstacles_rec(c, ch, maxZ);
        return;
    }
    float z = m34_pos(&nrt[n].world).z;
    const uint32_t *b = node_comp(n, C_BOX, NULL);
    if (b) {
        /* bounds.min.z del collider */
        V3 ctr = m34_point(&nrt[n].world, v3(u2f(b[2]), u2f(b[3]), u2f(b[4])));
        float ext = fabsf(nrt[n].world.m[8]) * u2f(b[7]) * 0.5f + fabsf(nrt[n].world.m[5]) * u2f(b[6]) * 0.5f +
                    fabsf(nrt[n].world.m[2]) * u2f(b[5]) * 0.5f;
        z = ctr.z - ext;
    }
    if (z < maxZ && gd.nodes[n].layer != 16) {
        int already = 0;
        for (int i = 0; i < c->nhidden && !already; i++) if (c->hidden[i] == n) already = 1;
        if (!already) {
            if (c->nhidden == c->hidden_cap) {
                int cap = c->hidden_cap ? c->hidden_cap * 2 : 64;
                int *h = realloc(c->hidden, cap * sizeof(int));
                if (h) c->hidden = h;
                float *hy = h ? realloc(c->hidden_y, cap * sizeof(float)) : NULL;
                if (hy) c->hidden_y = hy;
                if (!h || !hy) return;   /* sin memoria: mejor no esconderlo que perderlo para siempre */
                c->hidden_cap = cap;
            }
            c->hidden[c->nhidden] = n; c->hidden_y[c->nhidden++] = nrt[n].lpos.y;
        }
        nrt[n].lpos.y = -1000.0f;
        nrt[n].hidden = 1;
        scene_update_world(n);
    }
}

void track_remove_obstacles(float maxZ)
{
    for (int i = 0; i < track_nactive; i++) {
        Chunk *c = &chunks[track_active[i]];
        for (int ch = gd.nodes[c->node].first_child; ch >= 0; ch = gd.nodes[ch].next_sibling)
            deactivate_obstacles_rec(c, ch, maxZ);
    }
    /* las monedas que colgaban de obstaculos escondidos tambien desaparecen: todas las del obstaculo, no solo las de
     * antes de maxZ (en un vagon largo las de atras se quedaban flotando donde estaba y el iman las seguia atrayendo) */
    for (int i = 0; i < MAX_COINS; i++)
        if (coins[i].active && coins[i].owner >= 0) {
            int o = coins[i].owner, hid = 0;
            for (int p = o; p >= 0; p = gd.nodes[p].parent) if (nrt[p].hidden) { hid = 1; break; }
            if (hid) coins[i].active = 0;
        }
    /* y las sueltas (las lineas de monedas que no cuelgan de un obstaculo con SnapObject: en el original se quedaban
     * en la via al romper la tabla o al revivir). Todas hasta el corte, para que la via quede limpia; no las que ya
     * vienen hacia el personaje con el iman */
    {
        int nloose = 0;
        for (int i = 0; i < MAX_COINS; i++)
            if (coins[i].active && !coins[i].pulling && coins[i].pos.z <= maxZ) { coins[i].active = 0; nloose++; }
        dlog("MONEDAS sueltas quitadas hasta z=%d: %d", (int)maxZ, nloose);
    }
#if DEVLOG
    /* diagnostico: monedas que se quedan en la via por delante del corte (hasta 400 mas alla). Para cada una, su linea
     * de monedas, el objeto con SnapObject que la contiene (lo que se esconde o no), su z y su capa */
    {
        extern float scene_char_z;
        int nleft = 0, logged = 0;
        for (int i = 0; i < MAX_COINS; i++) {
            const CoinRT *c = &coins[i];
            if (!c->active || c->pos.z < scene_char_z || c->pos.z > maxZ + 400.0f) continue;
            nleft++;
            if (logged >= 8 || c->owner < 0) continue;
            int snap = -1;
            for (int p = c->owner; p >= 0; p = gd.nodes[p].parent) if (node_comp(p, C_SNAP, NULL)) { snap = p; }
            int o = c->owner;
            dlog("   moneda en z=%d (corte %d, personaje %d): %s, objeto %s z=%d capa %d %s", (int)c->pos.z, (int)maxZ,
                 (int)scene_char_z, gd.strings[gd.nodes[o].name], snap >= 0 ? gd.strings[gd.nodes[snap].name] : "-",
                 snap >= 0 ? (int)m34_pos(&nrt[snap].world).z : 0, snap >= 0 ? gd.nodes[snap].layer : -1,
                 snap >= 0 && nrt[snap].hidden ? "ESCONDIDO" : "visible");
            logged++;
        }
        dlog("OBSTACULOS quitados hasta z=%d: quedan %d monedas entre el personaje y 400 mas alla", (int)maxZ, nleft);
    }
#endif
}

float track_last_checkpoint(float charZ)
{
    for (int i = 0; i < track_nactive; i++) {
        Chunk *c = &chunks[track_active[i]];
        if (track_running_tutorial && c->node == tutorial_chunk) {
            float best = 0; int found = 0;
            for (int k = 0; k < c->ncp; k++)
                if (c->cp_z[k] <= charZ && (!found || c->cp_z[k] >= best)) { best = c->cp_z[k]; found = 1; }
            return found ? best : -1.0f;
        }
    }
    /* el tramo del tutorial ya no esta cargado (se ha pasado): no hay punto de control al que volver. Antes devolvia 0
     * y el personaje volvia al principio de la via, donde ya no habia escenario (pantalla vacia) */
    return -1.0f;
}
