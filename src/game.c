/* game.c - traduccion de la logica de Subway Surfers 1.0 (Unity/C#) a C.
 * Clases originales: Game, Character, Running, Jetpack, CharacterCamera, FollowingGuard, Hoverboard,
 * SuperSneakers, CoinMagnet, DoubleScoreMultiplier, GameStats, CharacterPickupParticles, RunnerAnimPlayer.
 * Los valores numericos son los guardados en la escena del juego (level0), no los de por defecto del codigo.
 */
#include <pspkernel.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <psprtc.h>
#include "game.h"
#include "maps.h"
#include "scene.h"
#include "physics.h"
#include "anim.h"
#include "render.h"
#include "audio.h"
#include "spawn.h"
#include "devlog.h"
#include "lang.h"
#include "data.h"
#include "hud.h"
#include "missions.h"
static void game_save_bg(void);   /* guardar en segundo plano (al acabar la carrera, mapa de la 1.5.2) */

GameInfo ginfo;
float game_time;

/* ------------------------------------------------------------ curvas de animacion (AnimationCurve) */
typedef struct { float t, v, in, out; } Key;

static float curve_eval(const Key *k, int n, float t)
{
    if (n <= 0) return 0;
    if (t <= k[0].t) return k[0].v;
    if (t >= k[n - 1].t) return k[n - 1].v;
    int i = 0;
    while (i < n - 2 && t > k[i + 1].t) i++;
    float dt = k[i + 1].t - k[i].t;
    if (dt <= 0) return k[i].v;
    float s = (t - k[i].t) / dt, s2 = s * s, s3 = s2 * s;
    return (2 * s3 - 3 * s2 + 1) * k[i].v + (s3 - 2 * s2 + s) * k[i].out * dt + (-2 * s3 + 3 * s2) * k[i + 1].v +
           (s3 - s2) * k[i + 1].in * dt;
}

static const Key superSneakersJumpCurve[] = {{0, 0, 1, 6.312727f}, {0.1369736f, 0.538523f, 1.658518f, 1.658518f}, {1, 1, 0, 0}};
static const Key transitionFromJetpackCurve[] = {{0, 0, 19.99203f, 19.99203f}, {0.04928456f, 0.50026f, 1.818718f, 1.818718f}, {1, 1, 0, 0}};
static const Key flyAheadCameraCurve[] = {{0, 0, 12.01637f, 12.01637f}, {0.07373233f, 0.5023816f, 1.880047f, 1.880047f}, {1, 1, 0, 0}};
/* PogoStick de la 1.13 (sacadas de su componente en la escena): el perfil de subida del salto y las dos de la camara */
static const Key pogoJumpCurve[] = {{0.00376293f, 0.000396861f, 3.00962f, 3.00962f},
                                    {0.314551f, 0.684751f, 1.20346f, 1.20346f}, {1, 1, 0, 0}};
static const Key pogoCameraCurve[] = {{0, 0, 0, 0}, {0.0883903f, 0.332443f, 3.95056f, 3.95056f},
                                      {0.371369f, 0.799387f, 0.438478f, 0.438478f}, {1, 0.9f, 0, 0}};
static const Key pogoAimFollowCurve[] = {{0, 0, 0, 0}, {0.42067f, 0.699708f, 1.44124f, 1.44124f}, {1, 1, 0, 0}};

/* ------------------------------------------------------------ constantes de la escena */
#define GRAVITY 200.0f
#define JUMP_HEIGHT_NORMAL 20.0f
#define JUMP_HEIGHT_SUPER 40.0f
#define VERTICAL_FALL_SPEED_LIMIT (-10.0f)
#define STUMBLE_CORNER_TOLERANCE 15.0f
#define STUMBLE_DECAY_TIME 5.0f
#define CHARACTER_ANGLE 45.0f
#define COLLIDER_TRACK_WIDTH 17.0f
#define SS_APEX_RATIO 0.5f
#define SPEED_MIN 110.0f
#define SPEED_MAX 220.0f
#define SPEED_RAMP 180.0f
#define CHANGE_TRACK_LENGTH 30.0f
#define CAM_OFFSET_Y 33.0f
#define CAM_OFFSET_Z (-33.0f)
#define CAM_AIM 20.0f
#define CAM_X_SMOOTH 0.05f
#define CAM_Y_SMOOTH 0.1f
#define TUNNEL_DELTA (-20.0f)
#define GUARD_DIST_MIN 10.0f
#define GUARD_DIST_MAX 30.0f
#define GUARD_CATCHUP 0.7f
#define GUARD_RESET 1.5f
#define GUARD_LG_SMOOTH 0.3f
#define GUARD_X_SMOOTH 0.1f
#define GUARD_VOLUME 0.25f
#define JET_SPEEDUP 2.0f
#define JET_FLY_HEIGHT 95.0f
#define JET_COIN_OFFSET 200.0f
#define JET_FLY_AHEAD 1.5f
#define JET_STOP_BEFORE_LANDING 50.0f
#define JET_CHANGE_TRACK_LENGTH 60.0f
#define JET_CAM_AIM 15.0f
/* PogoStick de la 1.13: un salto largo (no una serie de botes). Valores de su componente en la escena */
#define POGO_JUMP_HEIGHT 160.0f       /* jumpHeight: altura en lo alto del salto */
#define POGO_JUMP_DISTANCE 300.0f     /* jumpDistance: lo que avanza el salto entero */
#define POGO_ROWS 18                  /* rows: filas en que se reparten las monedas */
#define POGO_ROW_START 3              /* startRowPosition: la primera fila con monedas */
#define POGO_ROW_END 18               /* endRowPosition */
#define POGO_FADE_IN 0.1f             /* fadeInPosition: el primer 10% sube suave desde el suelo */
#define POGO_HANGTIME 0.5f            /* hangtimePosition: a la mitad, la animacion del aire */
#define POGO_FINAL_JUMP 0.1f          /* finalJumpSpeed: el empujoncito hacia arriba al acabar */
#define POGO_CAM_AIM 10.0f            /* cameraAimOffset */
#define POGO_CAM_SMOOTH_X 0.05f       /* smoothCameraXDuration */
#define POGO_CHANGE_TRACK_LENGTH 60.0f /* characterChangeTrackLength */
#define POGO_CAM_OFF_Y 33.0f          /* cameraOffset = (0, 33, -33) */
#define POGO_CAM_OFF_Z (-33.0f)
#define POGO_CAM_X_FACTOR 0.75f       /* la camara sigue la x del personaje a 3/4 */
#define HB_COOLDOWN_DIST 116.0f
#define HB_SLOWMO_DIST 90.0f
#define HB_REMOVE_DIST 250.0f
#define HB_PARTICLE_DELAY 0.14f
#define HB_COOLDOWN 5.0f
#define MAGNET_PULL 150.0f
#define SNEAKERS_PULL 200.0f
#define INAIR_STAY 60.0f
#define INAIR_COIN_DIST 30.0f

/* ------------------------------------------------------------ sonidos */
static ClipInfo snd_dodgeL, snd_dodgeR, snd_hL, snd_hR, snd_stumble, snd_stumbleBush, snd_stumbleSide, snd_die,
    snd_coin, snd_powerup, snd_powerdown, snd_hcrash, snd_runL, snd_runR, snd_superL, snd_superR, snd_groundL,
    snd_groundR, snd_jump, snd_roll, snd_landing, snd_hroll, snd_hkick, snd_hminikick, snd_hlong, snd_hmid,
    snd_hshort, snd_hlandgrind, snd_superjump, snd_paint, snd_painthigh, snd_shake, snd_deathtrain, snd_bodyfall,
    snd_catch, snd_startpan;
static int sfx_guardloop = -1, sfx_trainpass = -1, sfx_magnetloop = -1, sfx_jetloop = -1, sfx_tap = -1;
static int h_guardloop = -1, h_magnetloop = -1, h_jetloop = -1;

static void ci(ClipInfo *c, const char *name, float p0, float p1, float v0, float v1)
{
    c->sfx = sfx_find(name); c->minPitch = p0; c->maxPitch = p1; c->minVol = v0; c->maxVol = v1;
}

static void sounds_init(void)
{
    ci(&snd_dodgeL, "Hr_run_dodge", 0.8f, 1.0f, 0.7f, 1.0f);
    ci(&snd_dodgeR, "Hr_run_dodge", 0.93f, 1.3f, 0.7f, 1.0f);
    ci(&snd_hL, "Hr_swishFMid", 0.7f, 0.97f, 0.6f, 0.9f);
    ci(&snd_hR, "Hr_swishFMid", 0.93f, 1.3f, 0.6f, 0.9f);
    ci(&snd_stumble, "Hr_stumble", 0.9f, 1.0f, 0.85f, 0.95f);
    ci(&snd_stumbleBush, "Hr_stumble_bush", 0.8f, 1.1f, 0.7f, 0.7f);
    ci(&snd_stumbleSide, "Hr_stumble_side", 0.8f, 1.1f, 0.7f, 0.9f);
    ci(&snd_die, "Hr_death", 0.9f, 1.0f, 0.8f, 0.9f);
    ci(&snd_coin, "Hr_coin", 0.8f, 1.1f, 0.05f, 0.225f);
    ci(&snd_powerup, "Hr_powerUp", 0.8f, 1.1f, 0.6f, 0.7f);
    ci(&snd_powerdown, "Hr_powerDown", 0.8f, 1.1f, 0.5f, 0.7f);
    ci(&snd_hcrash, "Hr_H_crash", 0.9f, 1.0f, 0.5f, 0.6f);
    ci(&snd_runL, "Hr_run_leftFoot", 0.8f, 1.1f, 0.06f, 0.4f);
    ci(&snd_runR, "Hr_run_rightFoot", 0.8f, 1.1f, 0.06f, 0.4f);
    ci(&snd_superL, "Hr_superSneakers_leftFoot", 0.8f, 1.1f, 0.6f, 0.95f);
    ci(&snd_superR, "Hr_superSneakers_rightFoot", 0.8f, 1.1f, 0.6f, 0.95f);
    ci(&snd_groundL, "Hr_run_leftFoot", 0.8f, 0.95f, 0.1f, 0.7f);
    ci(&snd_groundR, "Hr_run_rightFoot", 0.95f, 1.1f, 0.1f, 0.7f);
    ci(&snd_jump, "Hr_run_jump", 0.8f, 1.1f, 0.6f, 0.8f);
    ci(&snd_roll, "Hr_run_roll", 0.8f, 1.1f, 0.5f, 0.7f);
    ci(&snd_landing, "Hr_landing", 0.8f, 1.1f, 0.4f, 0.6f);
    ci(&snd_hroll, "Hr_swishCShort", 1.2f, 1.5f, 0.1f, 0.4f);
    ci(&snd_hkick, "Hr_H_kick", 0.8f, 1.1f, 0.3f, 0.6f);
    ci(&snd_hminikick, "Hr_H_kick", 0.6f, 0.8f, 0.0f, 0.23f);
    ci(&snd_hlong, "Hr_swishDLong", 0.5f, 3.0f, 0.2f, 0.8f);
    ci(&snd_hmid, "Hr_swishFMid", 0.5f, 3.0f, 0.2f, 0.8f);
    ci(&snd_hshort, "Hr_swishCShort", 0.5f, 3.0f, 0.3f, 0.9f);
    ci(&snd_hlandgrind, "Hr_H_land", 0.8f, 1.1f, 0.5f, 0.7f);
    ci(&snd_superjump, "Hr_superSneakers_jump", 0.8f, 1.1f, 0.7f, 1.0f);
    ci(&snd_paint, "Hr_intro_canSpray", 0.8f, 1.4f, 0.05f, 0.12f);
    ci(&snd_painthigh, "Hr_intro_canSpray", 1.1f, 1.4f, 0.05f, 0.12f);
    ci(&snd_shake, "Hr_intro_canShake", 0.8f, 1.1f, 0.1f, 0.2f);
    ci(&snd_deathtrain, "Hr_death_hitCam", 0.8f, 1.1f, 0.8f, 0.9f);
    ci(&snd_bodyfall, "Hr_death_bodyfall", 0.8f, 1.1f, 0.8f, 0.9f);
    ci(&snd_catch, "Hr_Guard_catchPlayer", 0.9f, 1.0f, 0.5f, 0.5f);
    /* el original lo pone al 25 % (KeyFrameAudio de la camara), pero en la PSP, con la musica encima y el resto de
     * efectos al 70-100 %, el silbato del inspector (sale a los 1,6 s) no se oia: solo el perro */
    ci(&snd_startpan, "Hr_intro_gameStart", 1.0f, 1.0f, 0.25f, 0.25f);
    sfx_guardloop = sfx_find("Hr_Guard_proximityLoop");
    sfx_trainpass = sfx_find("Hr_trainPass");
    sfx_magnetloop = sfx_find("Hr_magnet_mainLOOP");
    sfx_jetloop = sfx_find("Hr_jetPack_mainLOOP");
    sfx_tap = sfx_find("Tap");
}

/* ------------------------------------------------------------ nodos usados */
static int n_character, n_charModel, n_avatar, n_colChar, n_colMagnet, n_colSneakers, n_shadow, n_sprayCan;
static int n_jroot = -1, n_meshSneakers, n_meshHoverboard, n_meshMagnet, n_meshJetpack, n_spine, n_shoulder;
static int n_meshPogo = -1;     /* avatar_prefab/powerups/pogostick (malla rocketPogo de la 1.13) */
static int n_enemies, n_guard, n_dog, n_camRig, n_mainCam, n_sky, n_intro_env, n_efx, n_jetParticles, n_ssRing;
static V3 enemy_start[2];
static int n_cloud[2] = {-1, -1}, n_cloud_tgt[2] = {-1, -1}, cloud_mat[2] = {-1, -1};
static Q4 cloud_rot0[2];

/* ParticleFollow + JetPackCloud: estelas del jetpack pegadas a las boquillas */
static void jet_clouds_update(void)
{
    extern float r_mat_uoff[256];
    static const float soff[2] = {5.0f, 0.0f}, sspd[2] = {5.0f, 4.9f};
    static const float start[2] = {1.15f, 1.0f};
    for (int i = 0; i < 2; i++) {
        int n = n_cloud[i];
        if (n < 0 || !nrt[n].active || n_cloud_tgt[i] < 0) continue;
        nrt[n].lpos = node_pos(n_cloud_tgt[i]);    /* EFX esta en el origen */
        float wob = sinf(soff[i] + game_time * sspd[i]) * 5.5f;
        nrt[n].lrot = qmul(nrt[n_cloud_tgt[i]].lrot, qmul(qeuler(0, wob, 0), cloud_rot0[i]));
        scene_update_world(n);
        if (cloud_mat[i] >= 0 && cloud_mat[i] < 256)
            r_mat_uoff[cloud_mat[i]] = fmodf(start[i] - 2.0f * game_time, 1.0f);
    }
}

/* ------------------------------------------------------------ estado */
static Animator anim_char, anim_guard, anim_dog, anim_cam;
static int char_posing;              /* pantalla de personajes: quieto en su pose de reposo de la 1.4 */
static void char_pose(int i);
static void skeleton_rest(int root);   /* el esqueleto a su postura de reposo */
static void fin_tex_release(void);     /* fuera las texturas de la pantalla de fin */
static void run_tex_trim(void);        /* al empezar la carrera: fuera las que solo usan los menus */
static void classic_shop(void);        /* la tienda del clasico de la 1.0 */
static int char_tex(int i);
static int char_base_used(int i, int th);
static int outfit_view(int i);
static void celeb_queue(int ci, int theme);   /* pone en cola la pagina de celebracion */
static void celeb_queue_board(int r);          /* ...la de una tabla */
static void brag_open(int score);              /* celebracion del record (1.12) */
static int brag_pend;                          /* record por celebrar al acabar de abrir las cajas de la carrera */
static void brag_tick(void);
static void brag_close(void);
static CharCtrl cc;
static V3 cc_center0; static float cc_height0;
static V3 col_center0; static float col_height0, col_height, col_radius = 3.0f; static V3 col_center;

typedef struct {
    const char *runAnimations[4], *landAnimations[4], *jumpAnimations[5], *hangtimeAnimations[4];
    const char *grindAnimations[3], *grindLandAnimations[3], *hoverJump[11], *hoverHang[11];
    const char *jump, *run, *landing, *hangtime, *roll, *dodgeLeft, *dodgeRight, *hitMid, *hitUpper, *hitLower,
        *hitMoving, *stumble, *stumbleDeath, *stumbleLeftSide, *stumbleRightSide, *stumbleLeftCorner, *stumbleRightCorner;
} Anims;

static Anims an = {
    {"run", "run2", "run3", "run4_long"}, {"landing", "landing", "landing", "landing3"},
    {"jump", "jump", "jump_salto", "jump2", "jump3"}, {"hangtime", "hangtime", "hangtime2", "hangtime3"},
    {"h_Grind1", "h_Grind2", "h_Grind3"}, {"landing_grind1", "landing_grind2", "landing_grind3"},
    {"h_jump", "h_jump2_kickflip", "h_jump3_180", "h_jump4_360flip", "h_jump5_Impossible", "h_jump6_nollie",
     "h_jump7_heelflip", "h_jump8_pop shuvit", "h_jump9_fs360", "h_jump10_heel360", "h_jump11_fs salto"},
    {"h_hangtime", "h_jump2_kickflip", "h_jump3_180", "h_jump4_360flip", "h_jump5_Impossible", "h_jump6_nollie",
     "h_jump7_heelflip", "h_jump8_pop shuvit", "h_jump9_fs360", "h_jump10_heel360", "h_jump11_fs salto"},
    "jump", "run", "landing", "hangtime", "roll", "dodgeLeft", "dodgeRight", "death_bounce", "death_upper",
    "death_lower", "death_movingTrain", "stumble_low", "caught", "stumbleSideLeft", "stumbleSideRight",
    "stumbleCornerLeft", "stumbleCornerRight"};

enum { OB_JUMPHIGH, OB_JUMPTRAIN, OB_ROLL, OB_JUMP, OB_NONE };
enum { RP_GROUND, RP_STATION, RP_TRAIN, RP_MOVINGTRAIN, RP_AIR };

static struct {
    int trackIndex, trackIndexTarget;
    float trackIndexPosition, x, z, verticalSpeed, lastGroundedY;
    int isInsideSubway, trackMovement, trackMovementNext;
    float subwayMaxY;   /* 1.5.2: techo del tunel en el que se ha entrado (para la camara) */
    float characterRotation, jumpHeight;
    int stumble; float stumble_end;
    int jumping, falling, inAirJump, fallAnim;
    int ssj; float ss_zstart, ss_zlen, ss_zend, ss_ystart;
    int startedJumpFromGround, trainJump; float trainJumpSampleZ;
    int immune, stopColliding;
    int rolling, roll_started; float roll_end;
    /* tween del cambio de carril */
    int tc; float tc_start, tc_dur, tc_ipos0, tc_x0, tc_x1, tc_dir, tc_rot0; int tc_new;
    /* caida tras el tren en marcha */
    int hbt; float hbt_start; V3 hbt_from, hbt_cam;
    /* volver al punto de control (tutorial) */
    int mtp; float mtp_start, mtp_dur, mtp_x0, mtp_z0, mtp_x1, mtp_z1;
    int lastObstacle, lastObstacleTrack, lastHitTag, lastHitName;
    int runPosition;
    int shadow_on;
} ch;

static int state = GS_MENU;
static float state_time, start_time;
static float currentSpeed, currentLevelSpeed = SPEED_MIN;
static int isDead;
/* AudioStateLoop.MusicFader de la 1.11: al revivir y al abrir una caja la musica baja (0,5 s), calla un rato y vuelve
 * a subir. fade_t0: game_time al empezar (-1 nada); fade_run: empezo en la carrera (al acabarla se corta) */
static float fade_t0 = -1, fade_pause, fade_up, fade_vol, fade_to;
static int fade_run;
/* to: volumen al que sube al final (< 0: el de antes). El MusicFader del original sube siempre a menuMusicVolume
 * (0,25 en la escena de la 1.11), tambien en la carrera (ingameMusicVolume 0,3): tras revivir la musica sigue un poco
 * mas baja hasta la siguiente carrera */
static void music_dip(float pause, float up, int in_run, float to)
{
    if (fade_t0 < 0) fade_vol = music_get_volume();   /* si ya bajaba, se vuelve al volumen de antes */
    fade_to = to < 0 ? fade_vol : to;
    fade_t0 = game_time; fade_pause = pause; fade_up = up; fade_run = in_run;
}
static V3 die_pos;   /* posicion del personaje al morir (Save Me lo devuelve ahi) */
#ifdef AT_NOTUT
static int tutorial_completed = 1;   /* prueba automatica: sin tutorial */
#else
static int tutorial_completed = 0;   /* sin partida guardada: primera vez, con tutorial */
#endif
static int tut_board_ok;             /* TutorialEvent.allowHoverboard: la tabla se puede usar desde ese punto */
static int tut_arrow_on, n_tut_arrow = -1;

/* camara */
static int cam_follow;          /* CharacterCamera.enabled */
static V3 cam_pos, cam_target, cam_shake;
static float shake_t = -1, shake_amp_t; static V3 shake_diff;
static float sm_x, sm_xv, sm_y, sm_yv, sm_y_target, aim, aim_v;
static V3 cam_off, cam_off_v;
static int from_jetpack; float from_jet_t; V3 from_jet_pos, from_jet_tgt;
/* Running.Begin de la 1.13: al volver a correr por encima de 100 (el pogo acaba a 160) transitionFromPogostick: la camara
 * baja pegada al personaje mientras cae y la transicion dura transitionTimeMax, mas deprisa al tocar suelo */
static int from_pogo;
/* transitionTimeLength (se acorta al tocar suelo) y las alturas relativas del principio: cameraPositionStartOffset.y
 * (personaje - camara) y cameraTargetStartOffset.y (camara - objetivo) */
static float pogo_tlen, pogo_cam_dy, pogo_tgt_dy;
#define POGO_LAND_Y 100.0f            /* por encima: viene del pogo (entre 70 y 100 es el jetpack) */
#define POGO_LAND_Y_SMOOTH 0.01f      /* ySmoothDurationPogostick de la escena (la normal es 0.1) */
#define POGO_LAND_TRANSITION 1.0f     /* transitionTimeMax */
#define POGO_LAND_SPEEDUP 5.0f        /* speedupTransitionTime: con los pies en el suelo */
static int tunnel_on; float tunnel_start, tunnel_len;

/* guardia */
static struct {
    int enabled, showing, close;
    float dist, y, vs, lg_smooth, lg_vel, xs, xv;
    int tw; float tw_start, tw_dur, tw_from, tw_to;
    int hide_pending; float hide_at;
    float jump_at; int jump_pending;
    float roll_at; int roll_pending;   /* FollowingGuard.OnRollNoAnimation de la 1.8 */
    int catching; float catch_start; float catch_dur; int catch_weight; float catch_weight_start;
    int hit_train; float ht_start;
    float vol;
} gu;

/* modificadores (CharacterModifier) */
enum { MOD_MAGNET, MOD_SNEAKERS, MOD_HOVERBOARD, MOD_DOUBLE, MOD_COUNT };
enum { STOP_DONT, STOP_STOP, STOP_NOEND };
static struct {
    int active, paused, stop, phase;
    float t0, dist_left, cooldown_left;
    int did_stop_cd;
} mods[MOD_COUNT];
static float hb_last_end = -1000;

/* power-ups activos (GameStats._listOfActivePowerups) */
enum { PT_HOVERBOARD, PT_JETPACK, PT_SNEAKERS, PT_MAGNET, PT_DOUBLE, PT_HEADSTART, PT_COUNT };
static float pw_left[PT_COUNT];
static int pw_on[PT_COUNT];

/* jetpack */
static struct {
    int phase, headStart;
    float speed, flyDur, startTime, landingZ, extFly, cameraZ, startY;
    V3 cam_off0, cam_pos0, cam_tgt0; float aim0;
    float headStartDistance;
} jp;

/* pogo saltador (PogoStick de la 1.13, solo en el mapa de Pekin) */
static struct {
    int hangtime;                  /* reachedHangtime (el "isActive" del original es state == GS_POGO) */
    float speed, startZ, endZ, startY;
    V3 cam_off0, cam_pos0;         /* startCameraOffset y cameraPositionStart */
    V3 tgt_off0;                   /* CameraTargetStartOffset: posicion - objetivo al empezar */
    float smx, smxv, smt;          /* smoothCameraX: valor, velocidad y objetivo (SmoothDampFloat) */
} pg;

/* puntuacion (GameStats) */
static float meters_last;
static int score, coins_run, meters;
/* GameStats de la 1.4: lo que se lleva hecho en la carrera para las misiones nuevas (sin saltar, sin rodar, sin
 * power-ups, uno de cada power-up) y el momento del ultimo cambio de carril (StayInOneLane) */
static int run_jumps, run_rolls, run_pickups, run_pk[4];
static float lane_t;
/* GameStats.CalculateScore / AddScoreForPickup de la 1.6: las misiones "sin monedas / saltos / rodar / power-ups"
 * pasaron de "X puntos ANTES de la primera" (1.5.2: tras la primera ya no contaban) a "X puntos SIN" (WithoutScore):
 * los puntos se suman siempre y cada moneda, salto, voltereta o power-up pone la cuenta a cero (RemoveProgressForThis).
 * La de power-ups suma mientras no hay ninguno activo (la tabla no cuenta) */
static int powerup_active_no_board(void);
static int booster_on;   /* Score Booster activo (definido mas abajo) */
int game_run_seconds(void)
{
    return (state == GS_RUNNING || state == GS_JETPACK || state == GS_POGO || state == GS_INTRO) ? (int)(game_time - start_time) : 0;
}
/* MissionPopup.oneOfEach de la 1.10: de los cuatro power-ups (2x, iman, zapatillas, jetpack), cuantos faltan */
int game_oneofeach_left(void)
{
    if (!(state == GS_RUNNING || state == GS_JETPACK || state == GS_POGO)) return 4;
    return 4 - (run_pk[0] > 0) - (run_pk[1] > 0) - (run_pk[2] > 0) - (run_pk[3] > 0);
}
static void score_missions(int num, int from_meters)
{
    missions_did(M_SCORE, num);
    missions_did(M_NOCOINSBEFORESCORE, num);
    missions_did(M_NOROLLSBEFORESCORE, num);
    missions_did(M_NOJUMPSBEFORESCORE, num);
    if (from_meters && !powerup_active_no_board()) missions_did(M_NOPOWERUPSBEFORESCORE, num);
    if (from_meters && booster_on) missions_did(M_SCOREWITHBOOSTER, num);   /* 1.10 */
}
/* power-up recogido: jetpack, zapatillas, iman, multiplicador (OneOfEachPowerup: el producto de los cuatro) */
/* CharacterPickupParticles.PickedUpPowerUp: un destello breve sobre el personaje (PowerUpEFX) */
static float pw_flash_t = -100;
int game_powerup_flash(V3 *p, float *age)
{
    float e = game_time - pw_flash_t;
    if (e < 0 || e > 0.35f || (state != GS_RUNNING && state != GS_JETPACK && state != GS_POGO)) return 0;
    *p = v3add(cc.pos, v3(0, 9.0f, 1.2f));
    *age = e / 0.35f;
    return 1;
}
static void powerup_picked(int k)
{
    pw_flash_t = game_time;
    static const char *const kn[] = {"iman", "zapatillas", "jetpack", "x2"};
    dlog("POWERUP %s cogido", k >= 0 && k < 4 ? kn[k] : "?");
    (void)kn;
    run_pickups++;
    missions_reset(M_NOPOWERUPSBEFORESCORE);   /* 1.6: la racha "sin power-ups" vuelve a cero */
    if (k >= 0) run_pk[k]++;
    missions_did(M_ONEOFEACHPOWERUP, run_pk[0] * run_pk[1] * run_pk[2] * run_pk[3]);
}
/* Character.ChangeTrack: los segundos que se llevaban en el carril cuentan para StayInOneLane y se empieza de cero */
static void lane_time_flush(void)
{
    missions_did(M_STAYINONELANE, (int)(game_time - lane_t));
    missions_reset(M_STAYINONELANE);
    lane_t = game_time;
}
static int double_score;
static int coin_stairway, fly_way;

/* entradas pendientes (swipes) */
static int in_left, in_right, in_up, in_down, in_board;
static float last_tap = -100;

/* ------------------------------------------------------------ utilidades */
static float Speed(float t)
{
    if (t < SPEED_RAMP) return t * (SPEED_MAX - SPEED_MIN) / SPEED_RAMP + SPEED_MIN;
    return SPEED_MAX;
}
static float normalized_speed(void) { return currentSpeed / SPEED_MIN; }
static float jump_vs(float h) { return sqrtf(2.0f * h * GRAVITY); }
static float jump_length(float speed, float h) { return speed * 2.0f * jump_vs(h) / GRAVITY; }
/* Score Booster de la 1.7 (PlayerInfo.scoreMultiplier): +5 al multiplicador durante la carrera en que se activa; las
 * monedas al final siguen contando con el multiplicador sin el (CoinToScoreConversion usa rawMultiplier) */
static int booster_on;
static float booster_t;   /* ginfo.time al activarlo (la cuenta del multiplicador en el marcador) */
int game_booster_on(void) { return booster_on; }
float game_booster_time(void) { return booster_t; }
static int score_multiplier(void) { return (missions_multiplier() + (booster_on ? 5 : 0)) * (double_score ? 2 : 1); }
static int mod_active(int m) { return mods[m].active; }
static float bell(float x) { return smoothstepf(0, 1, 1.0f - fabsf(x - 0.5f) / 0.5f); }

static void set_node_active(int n, int on) { if (n >= 0) nrt[n].active = on; }

static int play_ci(const ClipInfo *c) { DBG_PHASE(main, "play_ci (sonido)"); return snd_clip(c); }

/* ------------------------------------------------------------ tablas (Hoverboards / HoverboardManager de la 1.5.2)
 * boards.bin trae la lista (nombre, precio, efecto y animaciones de cada accion); boardanim.bin, las animaciones,
 * de las que solo se cargan las de la tabla elegida. La normal es la de la 1.0 (su malla y su textura main); las
 * demas cambian la malla de la tabla del personaje (chars14.bin, se lee al usarla) y su material (board_props) */
static int board_sel = -1, board_owned;       /* fila de boards.bin; bit i: comprada */
static int board_applied = -2, board_applied_full, board_base_states = -1, board_mesh_cur = -1, board_mat = -2;
static uint32_t *hb_mesh_comp, hb_mesh0, hb_mat0;
static int board_previewing, prev_mesh[32], nprev_mesh;
static void fx_load(void);
static void fx_board_crash(void);
static void fx_update(float dt);
static int nfx;   /* pantalla de tablas: mallas de las vistas previas */

static int board_default(void)
{
    for (int i = 0; i < gd_nboards; i++) if (gd_boards[i].unlock == BOARD_ALWAYS) return i;
    return 0;
}
/* la normal es siempre tuya; las de monedas y la de regalo (Starboard, "FREE GIFT") hasta que se compran o se reclaman */
static int board_has(int i)
{
    if (i < 0 || i >= gd_nboards) return 0;
    return gd_boards[i].unlock == BOARD_ALWAYS || (board_owned >> i & 1);
}
int ny_season(void);
/* BoardsNotificationHelper / HoverboardOverlayHelper de la 1.6: las tablas nuevas de esta version (isNewInThisUpdate:
 * Miami, Monster y Skull Fire, detras de las 7 de la 1.5.2; Liberty no cuenta: lleva su limite de tiempo) llevan la
 * pegatina NEW hasta que se marcan en el carrusel, y los botones ME y Tablas dicen cuantas quedan por ver */
#define BOARD_FIRST16 7
static int board_seen;                 /* bit i: tabla vista en el carrusel */
/* TutorialHoverboardPopup (PlayerInfo.RunCompleted de la 1.5.2/1.6): tablas usadas en total, carreras desde el ultimo
 * aviso y si toca / ya se enseno */
static int hb_used, hb_runs, hb_should, hb_shown, hb_fixed;   /* hb_fixed: partida ya con las 3 tablas iniciales */
static void hb_run_completed(void);
/* la de temporada (Liberty de la 1.6) solo sale en su temporada, en cualquier mapa, o si ya es tuya */
int rio_season(void);
int rome_season(void);
int sydney_season(void);
int tokyo_season(void);
int paris_season(void);
int beijing_season(void);
/* actualizacion de cada tabla (filas de boards.bin): 0 la 1.5.2, 1 la 1.6, 2 la 1.7, 3 la 1.8, 4 la 1.9, 5 la 1.10 */
static int board_update(int row)
{
    return row < 7 ? 0 : row < 11 ? 1 : row < 14 ? 2 : row < 17 ? 3 : row < 19 ? 4 : row < 21 ? 5 : row < 23 ? 6 : 7;
}
/* actualizaciones "alcanzadas": se ha jugado alguna vez en la temporada de su ciudad (bit 1 la 1.6 ... bit 5 la
 * 1.10). Sus tablas que no son de temporada (Miami, Monster, Skull Fire, Daredevil, Lumberjack, Scoot, Great White...)
 * no salen hasta entonces y despues se quedan en la partida, se compren o no */
static int updates_reached;
static int hunt_week_now(void);
static int board_avail(int i)
{
    if (i < 0 || i >= gd_nboards) return 0;
    int u = gd_boards[i].unlock;
    if (board_has(i)) return 1;
    if (u == BOARD_SEASON) return ny_season();
    if (u == BOARD_SEASON_RIO) return rio_season();
    if (u == BOARD_SEASON_ROME || u == BOARD_EGGS) return rome_season();
    if (u == BOARD_SEASON_SYDNEY) return sydney_season();
    if (u == BOARD_SEASON_TOKYO) return tokyo_season();
    if (u == BOARD_SEASON_MIAMI) return miami_season();
    if (u == BOARD_SEASON_PARIS) return paris_season();
    if (u == BOARD_SEASON_BEIJING) return beijing_season();
    if (u == BOARD_HUNT) return hunt_week_now() == 4 && tokyo_season();   /* Cherry: la cuarta semana de Tokio (IsBoardActive) */
    if (u == BOARD_HUNT_BEIJING) return hunt_week_now() == 4 && beijing_season();   /* Dragon: la cuarta semana de Pekin */
    int up = board_update(i);
    return up == 0 || (updates_reached >> up & 1);
}
static void updates_reached_check(void)
{
    int r = updates_reached;
    if (ny_season()) r |= 1 << 1;
    if (rio_season()) r |= 1 << 2;
    if (rome_season()) r |= 1 << 3;
    if (sydney_season()) r |= 1 << 4;
    if (tokyo_season()) r |= 1 << 5;
    if (miami_season()) r |= 1 << 6 | 1 << 7;   /* bit 7: los trajes (solo con la fecha, no por las tablas vistas) */
    if (paris_season()) r |= 1 << 8 | 1 << 9;   /* 1.12: sus tablas fijas y (bit 9) los trajes de Spike y Tagbot */
    if (beijing_season()) r |= 1 << 10 | 1 << 11;   /* 1.13: sus tablas fijas y (bit 11) los trajes de Fresh */
    if (r != updates_reached) {
        updates_reached = r;
        dlog("ACTUALIZACIONES alcanzadas: 0x%02x (sus tablas fijas ya salen)", r);
        game_save_bg();   /* en el menu: no se nota */
    }
}
/* EggHuntManager de la 1.8: durante la temporada de Roma salen huevos de Pascua (en cualquier mapa); con 100 se gana
 * Chicky (la tabla de unlock eggHunt, cuyo "precio" es el numero de huevos) y una caja de la busqueda. Los huevos son
 * de la temporada (amountOfSeasonalEggs): cada ano se empieza de cero */
#define EGGS_MAX 100
static int console_date(ScePspDateTime *t);
static int eggs, egg_year, egg_box;   /* huevos; ano (- 2000) de esos huevos; caja de la busqueda por abrir */
static int egg_hunt_run;              /* ShouldSpawnEggs al empezar la carrera: contador en pantalla y huevos */
static int chick_row(void)
{
    for (int i = 0; i < gd_nboards; i++) if (gd_boards[i].unlock == BOARD_EGGS) return i;
    return -1;
}
static int season_year(void)
{
    int y = 26;
#ifndef AUTOTEST
    ScePspDateTime t;
    if (console_date(&t) >= 0) y = t.year - 2000;
#endif
    return y;
}
/* EggHuntManager.ShouldSpawnEggs: temporada, menos de 100 y sin Chicky */
/* el mapa de la 1.0 (data/, sin Halloween): el juego como al principio del port, sin cazas ni Save Me */
static int classic_10(void) { extern int game_world, theme_halloween; return game_world == 0 && !theme_halloween; }
static int egg_hunt_active(void)
{
    if (classic_10()) return 0;
    int r = chick_row();
    if (r < 0 || !rome_season() || board_has(r)) return 0;
    int y = season_year();
    if (egg_year != y) { egg_year = y; eggs = 0; }
    return eggs < EGGS_MAX;
}
int egg_should_spawn(void) { return egg_hunt_run; }
int game_eggs(void) { return eggs < EGGS_MAX ? eggs : EGGS_MAX; }
int game_eggs_max(void) { return EGGS_MAX; }
int game_egg_counter(void) { return egg_hunt_run; }
float game_level_speed(void) { return currentLevelSpeed; }

static int save_pending;
/* caza semanal (WeeklyHuntManager): de la 1.10 en Tokio (munecas), de la 1.11 en Miami (su objeto) y de la 1.12 en
 * Paris (la torre Eiffel). Cada semana su objetivo y su premio; lo cogido es de la temporada: cada ano se empieza de
 * cero. hc: 1 Tokio, 2 Miami, 3 Paris, 4 Pekin */
int miami_season(void);
int paris_season(void);
static const int hunt_goal[5][5] = {{0}, {0, 25, 40, 30, 60}, {0, 40, 25, 60, 30}, {0, 30, 25, 40, 30},
                                    {0, 10, 30, 40, 60}};   /* Pekin: WeeklyHuntManager.prizeData de la 1.13 */
static int hunt_items[5][5], hunt_year[5];
static int hunt_box, hunt_box_city;              /* semana y ciudad cuyo premio esta por abrir */
static int hunt_run;                             /* IsAnyPeriodActive al empezar la carrera */
static float hunt_elapsed;                       /* Game.ElapsedGameTime: segundos de carrera (no se reinicia) */
/* la caza de una ciudad solo si sus datos estan (se extrajo con su APK): su icono va con su objeto en los mapas. Sin el
 * APK de la 1.11 salia la caza de Miami en su fecha sin nada que coger (y lo mismo la de Tokio sin la 1.10) */
static int hunt_data(int hc)
{
    static int have[5] = {-2, -2, -2, -2, -2};
    if (hc < 1 || hc > 4) return 0;
    if (have[hc] == -2) have[hc] = data_tex_find(hc == 1 ? "ui_doll" : hc == 2 ? "ui_hunt111" :
                                                 hc == 3 ? "ui_hunt112" : "ui_hunt113") >= 0;
    return have[hc];
}
static int hunt_city(void)
{
#if defined(AT_MIAMI)
    return 2;
#elif defined(AT_PARIS)
    return 3;
#elif defined(AT_BEIJING)
    return 4;
#else
    int hc = tokyo_season() ? 1 : miami_season() ? 2 : paris_season() ? 3 : beijing_season() ? 4 : 0;
    return hunt_data(hc) ? hc : 0;
#endif
}
static int hunt_active(void)
{
    if (classic_10()) return 0;
    int w = hunt_week_now(), hc = hunt_city();
    if (!w || !hc) return 0;
    int y = season_year();
    if (hunt_year[hc] != y) { hunt_year[hc] = y; memset(hunt_items[hc], 0, sizeof(hunt_items[hc])); }
    return hunt_items[hc][w] < hunt_goal[hc][w] ? w : 0;
}
int game_hunt_counter(int *have, int *goal)
{
    int w = hunt_week_now(), hc = hunt_city();
    if (!hunt_run || !w || !hc) return 0;
    *have = hunt_items[hc][w] < hunt_goal[hc][w] ? hunt_items[hc][w] : hunt_goal[hc][w];
    *goal = hunt_goal[hc][w];
    return 1;
}
int game_hunt_city(void) { return hunt_city(); }
int game_hunt_items(int w)
{
    int hc = hunt_city();
    if (w < 1 || w > 4 || !hc) return 0;
    hunt_active();
    return hunt_items[hc][w] < hunt_goal[hc][w] ? hunt_items[hc][w] : hunt_goal[hc][w];
}
int game_hunt_goal(int w) { int hc = hunt_city(); return w >= 1 && w <= 4 && hc ? hunt_goal[hc][w] : 0; }
/* el boton de la portada: 1 huevos (Roma, FrontScreen.eggButton), 2 munecas (Tokio), 3 objeto de Miami, 4 torre
 * Eiffel (Paris) */
/* el boton de la caza en la portada: solo en las fechas de una caza (no depende del mapa: con un selector de mapas
 * saldria igual en cualquiera), nunca en el clasico de la 1.0, y el de los huevos se va al tenerlos todos */
int game_hunt_button(void)
{
    if (classic_10()) return 0;
    int hc = hunt_city();
    if (hunt_week_now() && hc) return 1 + hc;
    return egg_hunt_active() ? 1 : 0;
}
int game_hunt_box_next(void) { return hunt_box != 0; }
int game_hunt_box_city(void) { return hunt_box_city; }
/* 0 sin caza, 1 huevos (temporada de Roma), 2 munecas (Tokio), 3 objeto de Miami, 4 torre Eiffel (Paris), 5 dragon (Pekin) */
int game_hunt_kind(void) { return hunt_run ? 1 + hunt_city() : egg_hunt_run ? 1 : 0; }
float game_hunt_time(void) { return hunt_elapsed; }
static void hunt_picked(void)
{
    /* WeeklyHuntManager.ItemPickedUp: con la ultima, la caja con el premio de la semana (en la tercera, una super caja
     * misteriosa normal) y en la cuarta ademas Cherry */
    int w = hunt_week_now(), hc = hunt_city();
    if (!w || !hc || hunt_items[hc][w] >= hunt_goal[hc][w]) return;
    hunt_items[hc][w]++;
    dlog("CAZA semanal (%s) %d/%d (semana %d)", hc == 1 ? "Tokio" : hc == 2 ? "Miami" : hc == 3 ? "Paris" : "Pekin", hunt_items[hc][w], hunt_goal[hc][w], w);
    if (hunt_items[hc][w] >= hunt_goal[hc][w]) {
        ginfo.sboxes_pending++;
        hunt_box = w;   /* Tokio 3 y Miami 4: una super caja normal, pero con el fondo de la caza */
        hunt_box_city = hc;
        if (hc == 1 && w == 4) {
            for (int i = 0; i < gd_nboards; i++)
                if (gd_boards[i].unlock == BOARD_HUNT) { board_owned |= 1 << i; celeb_queue_board(i); }
        }
        if (hc == 4 && w == 4) {
            for (int i = 0; i < gd_nboards; i++)
                if (gd_boards[i].unlock == BOARD_HUNT_BEIJING) { board_owned |= 1 << i; celeb_queue_board(i); }
        }
        hunt_run = 0;
        static const char *const pz[5][5][2] = {
            {{0}},
            {{"", ""}, {"10 hoverboards", "10 Hoverboards"}, {"7 llaves", "7 Keys"}, {"Súper caja misteriosa", "Super Mystery Box"}, {"Tabla Cherry", "Cherry board"}},
            {{"", ""}, {"6 Score Boosters", "6 Score Boosters"}, {"5 Headstart 1000", "5 Mega Headstarts"}, {"10 llaves", "10 Keys"}, {"Súper caja misteriosa", "Super Mystery Box"}},
            {{"", ""}, {"20 hoverboards", "20 Hoverboards"}, {"4 llaves", "4 Keys"}, {"12 Headstart 1000", "12 Mega Headstarts"}, {"4 Score Boosters", "4 Score Boosters"}},
            {{"", ""}, {"2 llaves", "2 Keys"}, {"20 hoverboards", "20 Hoverboards"}, {"6 Score Boosters", "6 Score Boosters"}, {"Tabla Dragon", "Dragon board"}},
        };
        hud_slide(TR("¡Caza semanal completada!", "Weekly Hunt complete!"), TR(pz[hc][w][0], pz[hc][w][1]));
    }
    save_pending = 1;
}

/* Save Me de la 1.9 (SaveMeManager, Revive): llaves que se cogen en la via o salen en las cajas y sirven para seguir
 * la carrera tras chocar (1 llave, luego 2, 4...). En el original solo se activaba en algunos paises desde su servidor
 * y tras ver el aviso de las llaves (ShowKeysPopup); aqui, de momento, solo en el mapa de Sidney */
static int keys, keys_popup_shown, keys_first_mb, keys_first_smb;
static int keys_gift;   /* PlayerInfo de la 1.9/1.10: se empieza con 5 llaves; aqui una sola vez, en el primer mapa con llaves */
static int saveme_cost = 1;           /* SaveMeManager._numberOfUsedKeysInCurrentRun */
static float saveme_t0 = -1;          /* cuando se abrio la ventana de Save Me (-1: cerrada) */
static int saveme_done;               /* ya se decidio en esta muerte (revivir o no) */
static float revive_t0 = -1;          /* Revive.ReviveNow empezado: el sonido ya suena y a los 0,144 s se revive */
/* mapas con Save Me y llaves: todos menos el clasico sin el evento de Halloween (de momento) */
extern int theme_halloween;
/* Save Me y llaves: en todos los mapas menos el de la 1.0 (el clasico, como al principio del port). Halloween es su
 * propio mapa (4); con datos viejos sin data/whw se juega en el clasico con el tema y tambien lo lleva */
int game_saveme_map(void) { extern int game_world; return game_world != 0 || theme_halloween; }
int game_saveme_on(void) { return game_saveme_map() && keys_popup_shown; }
int game_keys(void) { return keys; }
int game_saveme_cost(void) { return saveme_cost; }
static int save_pending;
static void egg_picked(void)
{
    /* EggHuntManager.EggPickedUp: con el ultimo se desbloquea Chicky, se pone en cola la caja de la busqueda y sale
     * el aviso "Egg Hunt complete" */
    eggs++;
    dlog("HUEVO de Pascua %d/%d", eggs, EGGS_MAX);
    int r = chick_row();
    if (eggs >= EGGS_MAX && r >= 0 && !board_has(r)) {
        board_owned |= 1 << r;
        celeb_queue_board(r);   /* la pagina sale al entrar en la pantalla de tablas */
        egg_box = 1;
        ginfo.sboxes_pending++;   /* se abre con las cajas, al acabar la carrera (la primera) */
        egg_hunt_run = 0;
        hud_slide(TR("¡Búsqueda de huevos completada!", "Egg Hunt complete!"), gd_boards[r].name);
    }
    save_pending = 1;
}

static const BoardDef *board_def(void) { return board_applied >= 0 && board_applied < gd_nboards ? &gd_boards[board_applied] : NULL; }
/* lista de animaciones de una accion: la de la tabla o, si no trae ninguna (Superhero, Starboard), la de la normal */
static const BoardDef *board_anim_src(int i)
{
    if (i < 0 || i >= gd_nboards) return NULL;
    const BoardDef *d = &gd_boards[i];
    for (int a = 0; a < BOARD_NACT; a++) if (d->nact[a]) return d;
    int k = board_default();
    return k < gd_nboards ? &gd_boards[k] : NULL;
}
/* una animacion al azar de la accion a (solo de las que estan cargadas); def si no hay */
static const char *bpick(int a, const char *def)
{
    const BoardDef *d = board_anim_src(board_applied);
    if (!d || !d->nact[a]) return def;
    const char *n = d->act[a][rnd_range(0, d->nact[a])];
    return anim_find(&anim_char, n) >= 0 ? n : def;
}
static int board_fx(int fx) { const BoardDef *d = board_def(); return d && d->effect == fx && mods[MOD_HOVERBOARD].active; }

/* Game.ActivateHighSpeed / DeactivateHighSpeed de la 1.7 (EN PRUEBAS): con Daredevil (effect 3) la velocidad pasa en
 * 0,5 s (trasitionTime) de speed (110-220) a highSpeedInfo (160-240), con la misma rampa, y la camara se abre: FOV de
 * 40 a 50 en el original (aqui el 50 de la PSP se escala igual, x1,25). Al acabar la tabla vuelve igual de deprisa */
extern float r_fov;
#define HS_MIN 160.0f
#define HS_MAX 240.0f
#define HS_TRANSITION 0.5f
#define FOV_RUN 50.0f
static float hs_blend;
static void high_speed_update(float dt, float t)
{
    int hot = board_fx(4);
    int on = (state == GS_RUNNING) && (board_fx(3) || hot) && !mods[MOD_HOVERBOARD].paused;
    static int was_on;
    if (on != was_on) { dlog("DAREDEVIL velocidad alta %s a %d m", on ? "SI" : "NO", ginfo.meters); was_on = on; }
    float step = dt / HS_TRANSITION;
    hs_blend = on ? fminf(1.0f, hs_blend + step) : fmaxf(0.0f, hs_blend - step);
    if (hs_blend > 0) {
        /* Hotrod de la 1.11: su propia velocidad (hotrodSpeedInfo 135-230); Daredevil la de la 1.7 (160-240) */
        float hmn = hot ? 135.0f : HS_MIN, hmx = hot ? 230.0f : HS_MAX;
        float mn = SPEED_MIN + (hmn - SPEED_MIN) * hs_blend, mx = SPEED_MAX + (hmx - SPEED_MAX) * hs_blend;
        currentLevelSpeed = t < SPEED_RAMP ? mn + (mx - mn) * t / SPEED_RAMP : mx;
    }
    r_fov = FOV_RUN * (1.0f + 0.25f * hs_blend);
}
static void high_speed_reset(void) { hs_blend = 0; r_fov = FOV_RUN; }

static void board_find_mesh_comp(void)
{
    if (hb_mesh_comp || n_meshHoverboard < 0) return;
    int stack[16], sp = 0;
    stack[sp++] = n_meshHoverboard;
    while (sp) {
        int n = stack[--sp];
        uint32_t *c = (uint32_t *)node_comp(n, C_MESH, NULL);
        if (c && c[2] >= 1) { hb_mesh_comp = c; hb_mesh0 = c[0]; hb_mat0 = c[3]; return; }
        for (int k = gd.nodes[n].first_child; k >= 0 && sp < 16; k = gd.nodes[k].next_sibling) stack[sp++] = k;
    }
}

/* pone la tabla i en el personaje: malla, material y sus animaciones (las de la anterior se liberan). full = 0: solo
 * la de correr (vista previa del carrusel: cada animacion que se lee de la Memory Stick es un tiron) */
/* HoverboardRendering.InitialieAnimationSounds (1.5.2): las animaciones propias de la tabla elegida llevan los sonidos
 * de la tabla clasica: salto -> patada (fotograma 1) y silbido largo (2); aterrizaje -> patada (0); agacharse -> roce
 * (0) y patadita (4). Sin esto las tablas de la 1.5.2 no sonaban al saltar, caer ni agacharse */
#define MAX_BOARD_EV 48
static struct { int ev; ClipInfo *snd; } board_ev[MAX_BOARD_EV];
static int nboard_ev, kfa_ready;
static void board_add_sounds(void)
{
    nboard_ev = 0;
    if (!kfa_ready || board_base_states < 0) return;
    const BoardDef *src = board_anim_src(board_applied);
    static const struct { int act, frame; ClipInfo *snd; } rule[] = {
        {BA_JUMP, 1, &snd_hkick}, {BA_JUMP, 2, &snd_hlong}, {BA_LAND, 0, &snd_hkick},
        {BA_ROLL, 0, &snd_hroll}, {BA_ROLL, 4, &snd_hminikick},
    };
    for (int r = 0; src && r < (int)(sizeof(rule) / sizeof(rule[0])); r++)
        for (int k = 0; k < src->nact[rule[r].act] && nboard_ev < MAX_BOARD_EV; k++) {
            const char *nm = src->act[rule[r].act][k];
            int st = anim_find(&anim_char, nm);
            /* las de la tabla clasica (estados fijos) ya los tienen en kfa */
            if (st < board_base_states) continue;
            float rate = gd.clips[anim_char.st[st].clip].sample_rate;
            if (rate <= 0) rate = 30;
            int e = anim_char.nev;
            anim_add_event(&anim_char, nm, rule[r].frame / rate);
            if (anim_char.nev == e + 1) { board_ev[nboard_ev].ev = e; board_ev[nboard_ev++].snd = rule[r].snd; }
        }
    dlog("TABLA sonidos: %d en sus animaciones (eventos del personaje %d de %d)", nboard_ev, anim_char.nev, ANIM_MAX_EV);
}

static void board_apply_mode(int i, int full)
{
    /* full = 2: sin leer ninguna animacion ahora (al volver al menu, que pinta el tren: board_full_step las lee en
     * segundo plano). Antes se releian aqui las de correr: el primer fotograma del menu tardaba 168-209 ms */
    int load_now = full != 2;
    if (full == 2) full = 0;
    if (gd_nboards <= 0 || i < 0 || i >= gd_nboards || (i == board_applied && (board_applied_full || !full))) return;
    board_applied = i;
    board_applied_full = full;
    const BoardDef *d = &gd_boards[i];
    /* animaciones: fuera las de la tabla anterior, dentro las de esta. En la pantalla de tablas las vistas previas se
     * van sumando (solo la de correr de cada una): pasar de una a otra no vuelve a leer de la Memory Stick */
    if (board_base_states < 0) board_base_states = anim_char.nstates;
    anim_stop_all(&anim_char);
    if (!(board_previewing && !full)) {
        anim_trim_states(&anim_char, board_base_states);   /* y los eventos de sonido de esos estados */
        nboard_ev = 0;
        data_board_clips_free();
    }
    const BoardDef *src = board_anim_src(i);
    const char *names[BOARD_MAX_CLIPS];
    int n = 0;
    for (int a = 0; src && a < BOARD_NACT; a++)
        for (int k = 0; k < src->nact[a] && n < BOARD_MAX_CLIPS && (full || a == BA_RUN); k++) {
            int dup = 0;
            for (int j = 0; j < n && !dup; j++) dup = !strcmp(names[j], src->act[a][k]);
            if (!dup) names[n++] = src->act[a][k];
        }
    int c0 = gd.nclips, added = load_now ? data_board_clips_load(names, n) : 0;
    for (int c = c0; c < gd.nclips; c++) anim_add_state(&anim_char, c);
    /* malla y material */
    board_find_mesh_comp();
    if (hb_mesh_comp) {
        if (board_mesh_cur >= 0) {
            /* en la vista previa se quedan todas cargadas (una vez cada una: antes se apuntaba otra vez en cada paso, la
             * lista se llenaba tras ~16 pasos y desde ahi cada tabla se soltaba y se volvia a leer de la Memory Stick:
             * tirones de 50-180 ms y el sonido entrecortado al recorrer el carrusel) */
            int kept = 0;
            if (board_previewing && !full) {
                for (int j = 0; j < nprev_mesh && !kept; j++) kept = prev_mesh[j] == board_mesh_cur;
                if (!kept && nprev_mesh < 32) { prev_mesh[nprev_mesh++] = board_mesh_cur; kept = 1; }
            }
            if (!kept) { r_wait_idle(); data_mesh_release(board_mesh_cur); }
            board_mesh_cur = -1;
        }
        hb_mesh_comp[0] = hb_mesh0; hb_mesh_comp[3] = hb_mat0;
        int m = d->mesh[0] ? data_mesh_find(d->mesh) : -1;
        if (m >= 0 && board_mat == -2) {
            int t = data_tex_find("board_props");
            board_mat = t >= 0 && hb_mat0 < (uint32_t)gd.nmats ? data_mat_clone(gd.mats[hb_mat0].name, t) : -1;
            if (board_mat >= 0) r_init_materials();
        }
        if (m >= 0 && board_mat >= 0 && data_mesh_acquire(m) == 0) {
            hb_mesh_comp[0] = (uint32_t)m; hb_mesh_comp[3] = (uint32_t)board_mat;
            board_mesh_cur = m;
        }
    }
    if (full) board_add_sounds();
    dlog("TABLA %s (%d animaciones propias cargadas%s)", d->name, added, full ? "" : ", vista previa");
    (void)added;
}
static void board_apply(int i) { board_apply_mode(i, 1); }
/* al salir de la pantalla de tablas: la tabla elegida se pone con la animacion de correr y el resto de sus animaciones
 * se leen de dos en dos en los fotogramas siguientes del menu. Antes se leian todas de golpe (9 de la Memory Stick y
 * los sonidos): tiron de ~150 ms al volver al menu */
static int board_full_pending = -1;
static void board_full_step(int maxadd)
{
    if (board_full_pending < 0) return;
    if (board_full_pending != board_applied) { board_full_pending = -1; return; }
    const BoardDef *src = board_anim_src(board_full_pending);
    const char *names[BOARD_MAX_CLIPS];
    int n = 0;
    for (int a = 0; src && a < BOARD_NACT; a++)
        for (int k = 0; k < src->nact[a] && n < BOARD_MAX_CLIPS; k++) {
            int dup = 0;
            for (int j = 0; j < n && !dup; j++) dup = !strcmp(names[j], src->act[a][k]);
            if (!dup) names[n++] = src->act[a][k];
        }
    int c0 = gd.nclips, done;
    if (maxadd >= (1 << 30)) {   /* empieza la carrera: lo que falte, ya */
        int added = data_board_clips_load_max(names, n, maxadd);
        done = added < maxadd;
    } else {                     /* en el menu: leido en segundo plano, sin tirones */
        int added;
        done = data_board_clips_async(names, n, &added);
    }
    for (int c = c0; c < gd.nclips; c++) anim_add_state(&anim_char, c);
    if (done) {
        board_add_sounds();
        board_applied_full = 1;
        dlog("TABLA %s: animaciones completas (repartidas en el menu)", gd_boards[board_full_pending].name);
        board_full_pending = -1;
    }
}

/* ------------------------------------------------------------ animaciones del personaje */
static int rnd_i(int n) { return rnd_range(0, n); }
static void SetRandomRun(void) { int i = rnd_i(4); an.run = an.runAnimations[i]; an.landing = an.landAnimations[i]; }
static void SetRandomJump(void) { an.jump = an.jumpAnimations[rnd_i(5)]; an.hangtime = an.hangtimeAnimations[rnd_i(4)]; }
static void SetRandomGrind(void) { int i = rnd_i(3); an.run = an.grindAnimations[i]; an.landing = an.grindLandAnimations[i]; }
static void SetRandomHover(void) { an.run = bpick(BA_RUN, "h_run"); an.landing = bpick(BA_LAND, "h_landing"); }
static void SetRandomHoverJump(void)
{
    /* las de la tabla: salto y vuelo van por parejas (misma posicion en las dos listas) */
    const BoardDef *d = board_anim_src(board_applied);
    if (d && d->nact[BA_JUMP] && d->nact[BA_JUMP] == d->nact[BA_HANG]) {
        int i = rnd_i(d->nact[BA_JUMP]);
        if (anim_find(&anim_char, d->act[BA_JUMP][i]) >= 0 && anim_find(&anim_char, d->act[BA_HANG][i]) >= 0) {
            an.jump = d->act[BA_JUMP][i]; an.hangtime = d->act[BA_HANG][i];
            return;
        }
    }
    int i = rnd_i(11); an.jump = an.hoverJump[i]; an.hangtime = an.hoverHang[i];
}

static void ChangeAnimations(void)
{
    if (isDead) return;
    if (mods[MOD_HOVERBOARD].active && mod_active(MOD_HOVERBOARD) && 1) {
        an.run = bpick(BA_RUN, "h_run"); an.roll = bpick(BA_ROLL, "h_roll");
        an.dodgeLeft = bpick(BA_LEFT, "h_left"); an.dodgeRight = bpick(BA_RIGHT, "h_right");
    } else {
        if (mods[MOD_SNEAKERS].active) { an.run = "superRun"; an.landing = "landing"; }
        else SetRandomRun();
        an.roll = "roll"; an.dodgeLeft = "dodgeLeft"; an.dodgeRight = "dodgeRight";
        SetRandomJump();
    }
    if (cc.grounded) anim_crossfade(&anim_char, an.run, 0.3f);
}

static void SetRunAnim(void)
{
    if (mods[MOD_HOVERBOARD].active) {
        if (cc.pos.y > 20.0f) SetRandomGrind();
        else SetRandomHover();
    } else if (!mods[MOD_SNEAKERS].active) SetRandomRun();
}

/* ------------------------------------------------------------ eventos de animacion (RunnerAnimPlayer) */
typedef struct { int frame; const char *clip; ClipInfo *snd; int kind; } KFA;   /* kind 1: salto, 2: pintura */
static KFA kfa[] = {
    {1, "run", &snd_runL}, {6, "run", &snd_runR}, {1, "run2", &snd_runL}, {6, "run2", &snd_runR},
    {1, "run3", &snd_runL}, {6, "run3", &snd_runR},
    {1, "run4_long", &snd_runL}, {6, "run4_long", &snd_runR}, {10, "run4_long", &snd_runL}, {15, "run4_long", &snd_runR},
    {20, "run4_long", &snd_runL}, {25, "run4_long", &snd_runR}, {30, "run4_long", &snd_runL}, {35, "run4_long", &snd_runR},
    {40, "run4_long", &snd_runL}, {45, "run4_long", &snd_runR}, {50, "run4_long", &snd_runL}, {55, "run4_long", &snd_runR},
    {60, "run4_long", &snd_runL}, {65, "run4_long", &snd_runR}, {70, "run4_long", &snd_runL}, {75, "run4_long", &snd_runR},
    {80, "run4_long", &snd_runL}, {85, "run4_long", &snd_runR}, {90, "run4_long", &snd_runL}, {95, "run4_long", &snd_runR},
    {100, "run4_long", &snd_runL}, {105, "run4_long", &snd_runR}, {110, "run4_long", &snd_runL},
    {1, "superRun", &snd_superR}, {10, "superRun", &snd_superL},
    {0, "dodgeLeft", &snd_groundL}, {0, "dodgeRight", &snd_groundR}, {8, "dodgeLeft", &snd_groundL}, {8, "dodgeRight", &snd_groundR},
    {1, "landing", &snd_landing},
    {0, "jump", &snd_jump, 1}, {0, "jump_salto", &snd_jump, 1}, {0, "jump2", &snd_jump, 1}, {0, "jump3", &snd_jump, 1},
    {0, "jump", &snd_groundL}, {0, "jump_salto", &snd_groundR}, {0, "jump2", &snd_groundL}, {0, "jump3", &snd_groundL},
    {1, "roll", &snd_roll}, {1, "slide_roll2", &snd_roll}, {0, "roll", &snd_groundR}, {0, "slide_roll2", &snd_groundR},
    {0, "h_landing", &snd_hkick}, {0, "h_roll", &snd_hroll}, {4, "h_roll", &snd_hminikick},
    {1, "h_jump", &snd_hkick}, {2, "h_jump", &snd_hlong},
    {1, "h_jump2_kickflip", &snd_hkick}, {4, "h_jump2_kickflip", &snd_hlong}, {21, "h_jump2_kickflip", &snd_hshort},
    {1, "h_jump3_180", &snd_hkick}, {2, "h_jump3_180", &snd_hshort}, {8, "h_jump3_180", &snd_hmid},
    {1, "h_jump4_360flip", &snd_hkick}, {2, "h_jump4_360flip", &snd_hshort}, {8, "h_jump4_360flip", &snd_hshort},
    {13, "h_jump4_360flip", &snd_hminikick}, {19, "h_jump4_360flip", &snd_hmid},
    {1, "h_jump5_Impossible", &snd_hkick}, {2, "h_jump5_Impossible", &snd_hmid}, {8, "h_jump5_Impossible", &snd_hshort},
    {11, "h_jump5_Impossible", &snd_hminikick}, {22, "h_jump5_Impossible", &snd_hmid},
    {1, "h_jump6_nollie", &snd_hkick}, {2, "h_jump6_nollie", &snd_hlong}, {2, "h_jump6_nollie", &snd_hshort},
    {21, "h_jump6_nollie", &snd_hmid},
    {3, "h_jump7_heelflip", &snd_hkick}, {2, "h_jump7_heelflip", &snd_hmid}, {8, "h_jump7_heelflip", &snd_hshort},
    {13, "h_jump7_heelflip", &snd_hminikick}, {18, "h_jump7_heelflip", &snd_hmid},
    {1, "h_jump8_pop shuvit", &snd_hkick}, {2, "h_jump8_pop shuvit", &snd_hshort}, {4, "h_jump8_pop shuvit", &snd_hminikick},
    {10, "h_jump8_pop shuvit", &snd_hmid},
    {2, "h_jump9_fs360", &snd_hkick}, {3, "h_jump9_fs360", &snd_hshort}, {10, "h_jump9_fs360", &snd_hshort},
    {20, "h_jump9_fs360", &snd_hmid},
    {0, "h_jump10_heel360", &snd_hminikick}, {4, "h_jump10_heel360", &snd_hkick}, {5, "h_jump10_heel360", &snd_hshort},
    {8, "h_jump10_heel360", &snd_hmid}, {11, "h_jump10_heel360", &snd_hshort}, {14, "h_jump10_heel360", &snd_hminikick},
    {20, "h_jump10_heel360", &snd_hmid},
    {1, "h_jump11_fs salto", &snd_hkick}, {2, "h_jump11_fs salto", &snd_hlong}, {8, "h_jump11_fs salto", &snd_hshort},
    {1, "landing_grind1", &snd_hlandgrind}, {1, "landing_grind2", &snd_hlandgrind}, {1, "landing_grind3", &snd_hlandgrind},
    {1, "idlePaint", &snd_paint, 2}, {28, "idlePaint", &snd_shake, 2}, {100, "idlePaint", &snd_shake, 2},
    {150, "idlePaint", &snd_painthigh, 2}, {200, "idlePaint", &snd_paint, 2}, {237, "idlePaint", &snd_paint, 2},
    {260, "idlePaint", &snd_shake, 2}, {310, "idlePaint", &snd_paint, 2}, {350, "idlePaint", &snd_paint, 2},
    {13, "death_movingTrain", &snd_deathtrain}, {8, "death_lower", &snd_bodyfall}, {11, "death_bounce", &snd_bodyfall},
    {2, "death_upper", &snd_bodyfall},
};
#define NKFA ((int)(sizeof(kfa) / sizeof(kfa[0])))
static int kfa_ev_index[NKFA];
static int paint_sound = 1;

static void char_anim_event(Animator *a, int state, float t)
{
    for (int i = 0; i < NKFA; i++) {
        if (kfa_ev_index[i] < 0) continue;
        if (a->ev_clip[kfa_ev_index[i]] != state || a->ev_times[kfa_ev_index[i]] != t) continue;
        if (kfa[i].kind == 1) play_ci(mods[MOD_SNEAKERS].active ? &snd_superjump : kfa[i].snd);
        else if (kfa[i].kind == 2) { if (paint_sound) play_ci(kfa[i].snd); }
        else play_ci(kfa[i].snd);
    }
    for (int i = 0; i < nboard_ev; i++)
        if (a->ev_clip[board_ev[i].ev] == state && a->ev_times[board_ev[i].ev] == t) play_ci(board_ev[i].snd);
}

static void guard_anim_event(Animator *a, int state, float t) { (void)a; (void)state; (void)t; play_ci(&snd_catch); }
static void cam_anim_event(Animator *a, int state, float t)
{
    (void)a; (void)state; (void)t;
    int h = play_ci(&snd_startpan);
    dlog("SONIDO inicio de carrera (silbato y perro): %s", h >= 0 ? "suena" : "sin voz libre");
}

/* ------------------------------------------------------------ guardia (FollowingGuard) */
static void show_rec(int n, int vis)
{
    if (node_comp(n, C_SKIN, NULL) || node_comp(n, C_MESH, NULL)) nrt[n].active = vis;
    for (int c = gd.nodes[n].first_child; c >= 0; c = gd.nodes[c].next_sibling) show_rec(c, vis);
}

static void guard_show(int vis)
{
    gu.showing = vis;
    if (n_enemies >= 0) show_rec(n_enemies, vis);
}

static void guard_restart(int close)
{
    gu.tw = 0; gu.hide_pending = 0; gu.jump_pending = 0; gu.roll_pending = 0; gu.catching = 0; gu.hit_train = 0;
    gu.close = close;
    gu.dist = close ? GUARD_DIST_MIN : GUARD_DIST_MAX;
}

static void guard_tween(float to, float dur)
{
    gu.tw = 1; gu.tw_start = game_time; gu.tw_dur = dur; gu.tw_from = gu.dist; gu.tw_to = to;
}

static void guard_catch_up(void)
{
    if (gu.close) return;
    guard_show(1);
    gu.hide_pending = 0;
    anim_play(&anim_guard, "Guard_grap after");
    anim_play_queued(&anim_guard, "Guard_Run");
    if (h_guardloop < 0 || !snd_playing(h_guardloop)) h_guardloop = snd_play(sfx_guardloop, 0, rnd_rangef(0.9f, 1.05f), 1);
    gu.vol = 0;
    guard_tween(GUARD_DIST_MIN, GUARD_CATCHUP);
    gu.close = 1;
}

static void guard_reset_catch_up(void)
{
    if (!gu.close) return;
    gu.close = 0;
    guard_tween(GUARD_DIST_MAX, GUARD_RESET);
    gu.hide_pending = 1;
    gu.hide_at = game_time + GUARD_RESET * 2.0f;
}

static void guard_mute(void) { snd_stop(h_guardloop); h_guardloop = -1; }

static void guard_on_enable(void)
{
    gu.lg_smooth = ch.lastGroundedY; gu.lg_vel = 0;
    gu.y = ch.lastGroundedY;
    gu.xs = cc.pos.x; gu.xv = 0;
    gu.dist = GUARD_DIST_MIN;
    gu.close = 1;
    gu.vs = 0;
}

static void guard_play_intro(void)
{
    nrt[n_enemies].lpos = v3(0, 0, -10);
    if (n_guard >= 0) { nrt[n_guard].lpos = enemy_start[0]; nrt[n_guard].lrot = qident(); }
    if (n_dog >= 0) { nrt[n_dog].lpos = enemy_start[1]; nrt[n_dog].lrot = qident(); }
    scene_update_world(n_enemies);
    anim_play(&anim_guard, "playIntro");
    anim_play(&anim_dog, "playIntro");
    anim_crossfade_queued(&anim_guard, "Guard_Run", 0.2f);
    anim_crossfade_queued(&anim_dog, "Dog_Fast Run", 0.2f);
}

static void guard_jump(void)
{
    if (gu.dist <= GUARD_DIST_MIN) missions_did(M_GUARDJUMP, 1);
    gu.jump_pending = 1;
    gu.jump_at = game_time + gu.dist / (currentSpeed > 1 ? currentSpeed : 1);
}

/* FollowingGuard de la 1.7: el inspector y el perro esquivan y ruedan como el personaje (sus animaciones nuevas solo
 * salen de la 1.7 y van en todos los mapas; sin el APK de la 1.7 no hay y no se hace nada, como antes). Solo cambia que animacion suena:
 * mismo modelo y mismos huesos, sin coste de dibujo */
static void guard_react(const char *g, const char *d)
{
    if (!gu.enabled || gu.catching) return;
    AnimState *s;
    if (g && anim_find(&anim_guard, g) >= 0) {
        if ((s = anim_get(&anim_guard, g))) s->speed = normalized_speed();
        anim_crossfade(&anim_guard, g, 0.1f);
        anim_crossfade_queued(&anim_guard, "Guard_Run", 0.2f);
    }
    if (d && anim_find(&anim_dog, d) >= 0) {
        if ((s = anim_get(&anim_dog, d))) s->speed = normalized_speed();
        anim_crossfade(&anim_dog, d, 0.1f);
        anim_crossfade_queued(&anim_dog, "Dog_Fast Run", 0.2f);
    }
}

static void guard_catch_player(float pos)
{
    guard_mute();
    gu.tw = 0; gu.hide_pending = 0; gu.jump_pending = 0;
    anim_stop(&anim_char, "caught");
    anim_stop(&anim_char, "caught2");
    if (pos < 20.0f) {
        anim_crossfade(&anim_guard, "catch2", 0.2f);
        anim_crossfade(&anim_dog, "catch2", 0.2f);
        an.stumbleDeath = "caught2";
    } else {
        anim_crossfade(&anim_guard, "catch", 0.2f);
        anim_crossfade(&anim_dog, "catch", 0.2f);
        an.stumbleDeath = "caught";
    }
    AnimState *s = anim_get(&anim_char, an.stumbleDeath);
    if (s) { s->weight = 0; s->target_weight = 0; s->enabled = 1; s->time = 0; }
    gu.catching = 1; gu.catch_start = game_time; gu.catch_dur = 0.68f;
    gu.catch_weight = 0;
}

static void guard_hit_by_train(void)
{
    guard_mute();
    gu.hit_train = 1; gu.ht_start = game_time;
}

static void guard_late_update(float dt)
{
    /* tweens y corrutinas */
    if (gu.tw) {
        float t = (game_time - gu.tw_start) / gu.tw_dur;
        if (t >= 1) { t = 1; gu.tw = 0; }
        gu.dist = smoothstepf(gu.tw_from, gu.tw_to, t);
        if (h_guardloop >= 0) {
            float v = gu.close ? smoothstepf(0, GUARD_VOLUME, t) : smoothstepf(GUARD_VOLUME, 0, t * 0.5f);
            snd_set(h_guardloop, v, 1.0f);
        }
    }
    if (gu.hide_pending && game_time >= gu.hide_at) {
        gu.hide_pending = 0;
        guard_mute();
        if (!isDead) guard_show(0);
    }
    if (gu.jump_pending && game_time >= gu.jump_at) {
        gu.jump_pending = 0;
        /* solo desde el suelo: rodando en el aire se aterriza enseguida y se vuelve a saltar, y cada salto nuevo
         * relanzaba al inspector antes de que cayera; saltando y rodando seguido subia sin parar (un tester) */
        if (gu.y <= gu.lg_smooth + 1.0f) {
            anim_play(&anim_guard, "Guard_jump");
            anim_crossfade_queued(&anim_guard, "Guard_Run", 0.2f);
            anim_play(&anim_dog, "Dog_jump");
            anim_crossfade_queued(&anim_dog, "Dog_Fast Run", 0.2f);
            gu.vs = jump_vs(ch.jumpHeight) * 0.6f;
        }
    }
    if (gu.roll_pending && game_time >= gu.roll_at) {
        /* RollCoroutine de la 1.8: al rodar el personaje, el inspector baja en seco donde lo hizo el (si estaba en el
         * aire cae enseguida; en el suelo no cambia nada). Sin animacion: la de rodar solo bajo las barreras */
        gu.roll_pending = 0;
        gu.vs = -jump_vs(ch.jumpHeight);
    }
    if (gu.catching) {
        float t = (game_time - gu.catch_start) / gu.catch_dur;
        if (t > 1) t = 1;
        int ens[2] = {n_guard, n_dog};
        for (int i = 0; i < 2; i++) {
            if (ens[i] < 0) continue;
            V3 wp = node_pos(ens[i]);
            V3 np = v3lerp(wp, cc.pos, t);
            /* pasar la posicion de mundo a local del padre (Enemies) */
            M34 inv; m34_inverse(&inv, &nrt[n_enemies].world);
            nrt[ens[i]].lpos = m34_point(&inv, np);
        }
        if (game_time - gu.catch_start >= gu.catch_dur) {
            float wt = (game_time - gu.catch_start - gu.catch_dur) / 0.2f;
            AnimState *s = anim_get(&anim_char, an.stumbleDeath);
            if (s) { s->enabled = 1; s->weight = clamp01(wt); s->target_weight = s->weight; }
            if (wt >= 1) gu.catching = 0;
        }
    }
    if (gu.hit_train) {
        float e = game_time - gu.ht_start;
        int ens[2] = {n_guard, n_dog};
        if (e < 0.2f) {
            for (int i = 0; i < 2; i++) {
                if (ens[i] < 0) continue;
                V3 np = v3lerp(node_pos(ens[i]), cc.pos, e / 0.2f);
                M34 inv; m34_inverse(&inv, &nrt[n_enemies].world);
                nrt[ens[i]].lpos = m34_point(&inv, np);
            }
        } else if (gu.hit_train == 1) {
            anim_play(&anim_dog, "Dog_death_movingTrain");
            gu.hit_train = 2;
        }
        if (gu.hit_train == 2 && e >= 0.6f) {
            ch.hbt = 2; ch.hbt_start = game_time; ch.hbt_from = cc.pos;
            gu.hit_train = 3;
        }
        if (gu.hit_train == 3 && e >= 0.8f) { anim_play(&anim_guard, "Guard_death_movingTrain"); gu.hit_train = 4; }
    }
    if (!gu.enabled) { scene_update_world(n_enemies); return; }
    gu.xs = smoothdamp(gu.xs, cc.pos.x, &gu.xv, GUARD_X_SMOOTH, dt);
    gu.lg_smooth = smoothdamp(gu.lg_smooth, ch.lastGroundedY, &gu.lg_vel, GUARD_LG_SMOOTH, dt);
    if (gu.y > gu.lg_smooth) gu.vs -= GRAVITY * dt;
    gu.y += gu.vs * dt;
    if (gu.y < gu.lg_smooth) gu.y = gu.lg_smooth;
    nrt[n_enemies].lpos = v3(gu.xs, gu.y, cc.pos.z - gu.dist);
    scene_update_world(n_enemies);
}

/* ------------------------------------------------------------ power-ups activos */
static float trigger_powerup(int type, int pw_type)
{
    pw_on[type] = 1;
    pw_left[type] = powerup_duration(pw_type);
    if (type == PT_HOVERBOARD) pw_left[type] = 30.0f;
    if (type == PT_HEADSTART) pw_left[type] = 0;
    /* AddScoreForPickup */
    if (type == PT_JETPACK || type == PT_SNEAKERS || type == PT_MAGNET || type == PT_DOUBLE) {
        int num = score_multiplier() * 50;
        score += num;
        missions_did(M_SCORE, num);
        missions_did(M_NOCOINSBEFORESCORE, num);   /* _AddScoreForPickup de la 1.6 (power-up: no la de power-ups) */
        missions_did(M_NOROLLSBEFORESCORE, num);
        missions_did(M_NOJUMPSBEFORESCORE, num);
    }
    if (type != PT_HEADSTART) missions_did(M_POWERUPS, 1);   /* GameStats.usePowerups */
    if (type != PT_HEADSTART) {
        /* GameStats.AddPowerup de la 1.10: cuantos hay activos a la vez (la tabla cuenta) */
        int na = pw_on[PT_JETPACK] + pw_on[PT_SNEAKERS] + pw_on[PT_MAGNET] + pw_on[PT_DOUBLE] + pw_on[PT_HOVERBOARD];
        missions_reset(M_ACTIVEPOWERUPS);
        missions_did(M_ACTIVEPOWERUPS, na);
    }
    return pw_left[type];
}

static void update_powerup_times(float dt)
{
    for (int i = 0; i < PT_COUNT; i++) {
        if (!pw_on[i]) continue;
        if ((state == GS_JETPACK || state == GS_POGO) && (i == PT_HOVERBOARD || i == PT_SNEAKERS)) continue;
        pw_left[i] -= dt;
        if (pw_left[i] >= 0 || (state == GS_JETPACK && i == PT_JETPACK)) continue;
        if (i == PT_HOVERBOARD && pw_left[i] > -(HB_PARTICLE_DELAY + HB_COOLDOWN)) continue;
        pw_on[i] = 0;
    }
}

static void clear_powerups(void) { for (int i = 0; i < PT_COUNT; i++) pw_on[i] = 0; }
static int powerup_active_no_board(void)
{
    return pw_on[PT_JETPACK] || pw_on[PT_SNEAKERS] || pw_on[PT_MAGNET] || pw_on[PT_DOUBLE];
}

/* ------------------------------------------------------------ Character */
static void char_set_pos(V3 p) { cc.pos = p; nrt[n_character].lpos = p; }

static void stumble_set(int v);

static void subway_leave_all(void);
static void character_restart(void)
{
    ch.trackIndex = ch.trackIndexTarget = 1;
    ch.x = track_get_x(1);
    ch.trackIndexPosition = 1;
    ch.z = 0;
    ch.trackMovement = ch.trackMovementNext = 0;
    char_set_pos(v3add(track_pos(ch.x, ch.z), v3(0, 5, 0)));
    cc_move(&cc, v3(0, -5, 0));
    ch.verticalSpeed = 0;
    ch.ssj = 0;
    ch.jumpHeight = JUMP_HEIGHT_NORMAL;
    ch.inAirJump = 0;
    ch.lastGroundedY = 0;
    ch.tc = 0; ch.hbt = 0; ch.mtp = 0;
    ch.characterRotation = 0;
    ch.rolling = 0;
    guard_restart(1);
    stumble_set(1);
    ch.startedJumpFromGround = 0;
    subway_leave_all();   /* Character.Restart: subwayColliders.Clear() */
}

static void track_change_update(float t)
{
    ch.trackIndexPosition = lerpf(ch.tc_ipos0, (float)ch.tc_new, t);
    ch.x = lerpf(ch.tc_x0, ch.tc_x1, t);
    ch.characterRotation = bell(t) * ch.tc_dir * CHARACTER_ANGLE + lerpf(ch.tc_rot0, 0, t);
    nrt[n_avatar].lrot = qeuler(0, ch.characterRotation, 0);
}

static void notify_stumble(const ClipInfo *snd, const char *name);

/* CharacterRendering.jetpackAnimations de la 1.8: volando, Jetpack_forward o Jetpack_forward_2, y al cambiar de carril
 * un giro (BarrelRoll) o inclinarse (changeLane), al azar cada vez (GetRandomAnimationName). Hasta la 1.7 todo era
 * jetpack_forward. Si los datos no traen las de la 1.8, como antes */
static int jet18;
static const char *jet_run(void)
{
    if (!jet18) return "jetpack_forward";
    return rnd_i(2) ? "Jetpack_forward_2" : "Jetpack_forward";
}
static const char *jet_dodge(int left)
{
    if (left) return rnd_i(2) ? "Jetpack_changeLane_left" : "Jetpack_BarrelRoll_left";
    return rnd_i(2) ? "Jackpack_changeLane_Right" : "Jetpack_BarrelRoll_right";
}

static void change_track_start(int move, float duration)
{
    ch.trackMovement = move;
    ch.trackMovementNext = 0;
    int newIdx = ch.trackIndexTarget + move;
    float dist = fabsf((float)newIdx - ch.trackIndexPosition);
    float dir = signf((float)(newIdx - ch.trackIndexTarget));
    /* CharacterRendering.OnChangeTrack de la 1.13: sin animacion de esquivar mientras PogoStick.isActive. En el pogo el
     * personaje sigue con la suya (el bote o la voltereta); antes metia el cambio de carril en 0,02 s en pleno aire */
    if (cc.grounded && state != GS_POGO) {
        const char *da = dir < 0 ? an.dodgeLeft : an.dodgeRight;
        if (state == GS_JETPACK && jet18) {
            da = jet_dodge(dir < 0); an.run = jet_run();
#ifdef AUTOTEST
            dlog("JETPACK cambio de carril: %s", da);
#endif
        }
        AnimState *s;
        if ((s = anim_get(&anim_char, "dodgeRight"))) s->speed = normalized_speed();
        if ((s = anim_get(&anim_char, "dodgeLeft"))) s->speed = normalized_speed();
        anim_crossfade(&anim_char, da, 0.02f);
        guard_react(dir < 0 ? "Guard_dodgeLeft" : "Guard_dodgeRight", dir < 0 ? "Dog_dodgeLeft" : "Dog_dodgeRight");
    }
    if (!ch.jumping) anim_crossfade_queued(&anim_char, an.run, mods[MOD_HOVERBOARD].active ? 0.4f : 0.02f);
    if (newIdx < 0 || newIdx >= 3) {
        notify_stumble(&snd_stumbleSide, "side");
        if (!mods[MOD_HOVERBOARD].active && state != GS_JETPACK && state != GS_POGO)
            anim_crossfade(&anim_char, dir < 0 ? "stumbleOffLeft" : "stumbleOffRight", 0.2f);
        if (!ch.jumping) anim_crossfade_queued(&anim_char, an.run, mods[MOD_HOVERBOARD].active ? 0.4f : 0.02f);
        /* la corrutina termina aqui: el movimiento sigue marcado */
        ch.tc = 0;
        return;
    }
    if (move < 0) play_ci(mods[MOD_HOVERBOARD].active ? &snd_hL : &snd_dodgeL);
    else play_ci(mods[MOD_HOVERBOARD].active ? &snd_hR : &snd_dodgeR);
    ch.trackIndexTarget = newIdx;
    ch.tc = 1;
    ch.tc_start = game_time;
    ch.tc_dur = dist * duration;
    ch.tc_ipos0 = ch.trackIndexPosition;
    ch.tc_x0 = ch.x;
    ch.tc_x1 = track_get_x(newIdx);
    ch.tc_dir = dir;
    ch.tc_rot0 = ch.characterRotation;
    ch.tc_new = newIdx;
    track_change_update(0);
}

static float tc_duration;

static void stop_all_char_coroutines(void) { ch.tc = 0; ch.mtp = 0; ch.hbt = 0; }

static void force_change_track(int move, float duration)
{
    ch.trackMovement = move;
    ch.trackMovementNext = 0;
    stop_all_char_coroutines();
    tc_duration = duration;
    change_track_start(move, duration);
}

static void change_track(int move, float duration)
{
    if (ch.trackMovement != move) force_change_track(move, duration);
    else ch.trackMovementNext = move;
}

static void track_change_tick(void)
{
    if (!ch.tc) return;
    float t = ch.tc_dur > 0 ? (game_time - ch.tc_start) / ch.tc_dur : 1;
    if (t < 1) { track_change_update(t); return; }
    track_change_update(1);
    ch.tc = 0;
    ch.trackIndex = ch.tc_new;
    ch.trackMovement = 0;
    if (ch.trackMovementNext != 0) {
        int m = ch.trackMovementNext;
        ch.trackMovement = m;
        ch.trackMovementNext = 0;
        change_track_start(m, tc_duration);
    }
}

static int is_running_on_ground(void) { return ch.runPosition == RP_GROUND; }

static void character_jump(void)
{
    ch.fallAnim = 1;
    if (mods[MOD_HOVERBOARD].active) SetRandomHoverJump();
    else SetRandomJump();
    int flag = ch.falling && !ch.jumping && ch.verticalSpeed < 0 && ch.verticalSpeed > -30.0f;
    if (cc.grounded || flag) {
        ch.jumping = 1;
        ch.falling = 0;
        ch.shadow_on = 0;
        anim_crossfade(&anim_char, an.jump, 0.05f);
        if (mods[MOD_SNEAKERS].active || board_fx(BOARD_FX_SUPERJUMP)) {
            ch.ssj = 1;
            ch.ss_zstart = cc.pos.z;
            ch.ss_zlen = jump_length(currentSpeed, ch.jumpHeight) * SS_APEX_RATIO;
            ch.ss_zend = ch.ss_zstart + ch.ss_zlen;
            ch.ss_ystart = cc.pos.y;
            ch.verticalSpeed = 0;
        } else ch.verticalSpeed = jump_vs(ch.jumpHeight);
        if (is_running_on_ground()) {
            ch.startedJumpFromGround = 1;
            ch.trainJump = 0;
            ch.trainJumpSampleZ = ch.z + 10.0f;
        }
        if (gu.enabled) guard_jump();
        run_jumps++;
        missions_reset(M_NOJUMPSBEFORESCORE);
        missions_did(M_JUMP, 1);
    } else if (ch.verticalSpeed < 0) ch.inAirJump = 1;
}

static void set_char_capsules(int rolling)
{
    if (rolling) {
        cc.height = 4.0f; cc.center = v3(0, 2, cc_center0.z);
        col_height = 4.0f; col_center = v3(0, 4, col_center0.z);
    } else {
        cc.height = cc_height0; cc.center = cc_center0;
        col_height = col_height0; col_center = col_center0;
    }
}

/* Bouncer: saltos como con las Super Zapatillas (Character.IsJumpingHigher); Lowrider: siempre la capsula de rodar
 * (Character.SqueezeCollider), pasa por debajo de las barreras sin rodar */
static void board_fx_set(int on)
{
    if (on && board_fx(BOARD_FX_SUPERJUMP)) ch.jumpHeight = JUMP_HEIGHT_SUPER;
    else if (!on) ch.jumpHeight = mods[MOD_SNEAKERS].active ? JUMP_HEIGHT_SUPER : JUMP_HEIGHT_NORMAL;
    if (on && board_fx(BOARD_FX_LOW)) set_char_capsules(1);
    else if (!on && !ch.rolling) set_char_capsules(0);
}

static void character_roll(void)
{
    if (ch.rolling) return;
    ch.ssj = 0;
    ch.rolling = 1;
    ch.roll_started = 0;
    run_rolls++;
    missions_reset(M_NOROLLSBEFORESCORE);
    missions_did(M_ROLL, 1);
    missions_did(ch.trackIndex == 0 ? M_ROLLLEFT : ch.trackIndex == 1 ? M_ROLLCENTER : M_ROLLRIGHT, 1);
    if (gu.enabled) { gu.roll_pending = 1; gu.roll_at = game_time + gu.dist / (currentSpeed > 1 ? currentSpeed : 1); }
}

static void roll_tick(void)
{
    if (!ch.rolling) return;
    if (!ch.roll_started) {
        ch.roll_started = 1;
        DBG_PHASE(main, "roll_tick: anim_crossfade(roll)");
        anim_crossfade(&anim_char, an.roll, 0.1f);
        DBG_PHASE(main, "roll_tick: SetRunAnim");
        SetRunAnim();
        ch.fallAnim = 0;
        DBG_PHASE(main, "roll_tick: anim_crossfade_queued(run)");
        anim_crossfade_queued(&anim_char, an.run, mods[MOD_HOVERBOARD].active ? 0.2f : 0.0f);
        DBG_PHASE(main, "roll_tick: set_char_capsules(1)");
        set_char_capsules(1);
        ch.verticalSpeed = -jump_vs(ch.jumpHeight);
        DBG_PHASE(main, "roll_tick: anim_length");
        ch.roll_end = game_time + anim_length(&anim_char, an.roll);
        DBG_PHASE(main, "roll_tick: inicio hecho");
        return;
    }
    AnimState *rs = anim_get(&anim_char, an.roll);
    if (game_time < ch.roll_end && rs && rs->enabled) return;
    DBG_PHASE(main, "roll_tick: fin de la rodada, cc_move arriba");
    if (cc.enabled) cc_move(&cc, v3(0, 2, 0));
    set_char_capsules(board_fx(BOARD_FX_LOW));
    DBG_PHASE(main, "roll_tick: fin de la rodada, cc_move abajo");
    if (cc.enabled) cc_move(&cc, v3(0, -2, 0));
    ch.rolling = 0;
    ch.fallAnim = 1;
}

static void update_ground_tag(void);

static void on_grounded(void) { update_ground_tag(); }

static void apply_gravity(float dt)
{
    if (ch.verticalSpeed < 0 && cc.grounded) {
        if (ch.startedJumpFromGround && ch.trainJump && is_running_on_ground()) missions_did(M_JUMPTRAIN, 1);
        if (ch.runPosition != RP_AIR) ch.startedJumpFromGround = 0;
        ch.verticalSpeed = 0;
        ch.shadow_on = 1;
        if (ch.jumping || ch.falling) {
            ch.jumping = 0;
            ch.falling = 0;
            on_grounded();
            if (ch.runPosition == RP_GROUND) { missions_reset(M_LANDONTRAININROW); missions_reset(M_COINSINAIR); }   /* OnChangeIsCharacterOnGround */
            else if (ch.runPosition == RP_TRAIN || ch.runPosition == RP_MOVINGTRAIN) missions_did(M_LANDONTRAININROW, 1);
            if (!ch.rolling) {
                SetRunAnim();
                if (ch.fallAnim) {
                    anim_crossfade(&anim_char, an.landing, 0.05f);
                    anim_crossfade_queued(&anim_char, an.run, 0.1f);
                } else {
                    ch.fallAnim = 1;
                    anim_crossfade(&anim_char, an.run, 0.1f);
                }
            }
        }
    } else if (ch.startedJumpFromGround && ch.trainJumpSampleZ < ch.z) {
        float d;
        int hit = phys_raycast_down(cc.pos, 1000.0f, &d, 1);
        if (hit >= 0 && (cols[hit].tag == TAG_HITMOVINGTRAIN || cols[hit].tag == TAG_HITTRAIN)) ch.trainJump = 1;
        ch.trainJumpSampleZ += 10.0f;
    }
#ifdef AT_DT
    {   /* prueba del salto a FPS fijos (AT_DT): largo y altura de cada salto */
        static float jz0, jy0, ymax; static int air;
        if (!cc.grounded && !air) { air = 1; jz0 = ch.z; jy0 = cc.pos.y; ymax = cc.pos.y; }
        if (air && cc.pos.y > ymax) ymax = cc.pos.y;
        if (cc.grounded && air) { air = 0; dlog("SALTO largo %.1f altura %.1f vel %.0f", ch.z - jz0, ymax - jy0, currentSpeed); }
    }
#endif
    ch.verticalSpeed -= GRAVITY * dt;
    if (!cc.grounded && !ch.falling && ch.verticalSpeed < VERTICAL_FALL_SPEED_LIMIT && !ch.rolling) {
        ch.falling = 1;
        if (ch.fallAnim) {
            anim_crossfade(&anim_char, an.hangtime, 0.2f);
            ch.shadow_on = 0;
        }
    }
}

static void move_with_gravity(float dt)
{
    if (!cc.enabled) return;
    ch.verticalSpeed -= GRAVITY * dt;
    if (ch.verticalSpeed > 0) ch.verticalSpeed = 0;
    cc_move(&cc, v3(0, ch.verticalSpeed * dt, 0));
}

static void move_forward(float dt)
{
    V3 position = cc.pos;
    float nz = ch.z + currentSpeed * dt;
    /* apply_gravity ya resto g*dt a la velocidad: con v*dt (Euler, como el original) la parabola depende de dt, y a
     * 15-20 FPS los saltos salian mas bajos y cortos (en los tirones no se llegaba de un vagon a otro). Lo que el
     * original hace a 30 FPS (h = 1/30) es una parabola exacta con velocidad inicial v0 - g*h/2; con este termino
     * sale esa misma parabola a cualquier ritmo, y a 30 FPS no cambia nada. En el suelo se deja como estaba. */
    float vy = ch.verticalSpeed;
    if (!cc.grounded || vy > 0) vy += 0.5f * GRAVITY * (dt - 1.0f / 30.0f);
    V3 vert = v3(0, vy * dt, 0);
    V3 p2 = track_pos(ch.x, nz);
    V3 v2 = v3(position.x, 0, position.z);
    if (ch.ssj) {
        if (ch.z < ch.ss_zend) {
            float y = curve_eval(superSneakersJumpCurve, 3, (nz - ch.ss_zstart) / ch.ss_zlen) * JUMP_HEIGHT_SUPER + ch.ss_ystart;
            vert = v3(0, y - position.y, 0);
        } else {
            ch.ssj = 0;
            ch.verticalSpeed = 0;
            vert = v3(0, 0, 0);
        }
    }
    V3 v3_ = v3sub(p2, v2);
    if (cc.enabled) cc_move(&cc, v3add(vert, v3_));
    else cc.pos = v3add(cc.pos, v3_);
    ch.z = cc.pos.z;
    if (cc.grounded) ch.lastGroundedY = position.y;
}

static float char_track_x_world(void) { return track_pos(track_get_x(ch.trackIndex), 0).x; }

/* ---- colisiones del personaje (OnCharacterColliderEnter / Exit) ---- */
static void char_bounds(V3 *mn, V3 *mx)
{
    V3 c = v3add(cc.pos, col_center);
    float hh = col_height * 0.5f;
    if (hh < col_radius) hh = col_radius;
    *mn = v3(c.x - col_radius, c.y - hh, c.z - col_radius);
    *mx = v3(c.x + col_radius, c.y + hh, c.z + col_radius);
}

static int obstacle_type(int tag)
{
    switch (tag) {
    case TAG_JUMPTRAIN: return OB_JUMPTRAIN;
    case TAG_ROLLBARRIER: return OB_ROLL;
    case TAG_JUMPBARRIER: return OB_JUMP;
    case TAG_JUMPHIGHBARRIER: return OB_JUMPHIGH;
    }
    return OB_NONE;
}

static void game_die(void);
static void notify_critical_hit(void);
static void hit_by_train_sequence(void);
static void notify_pickup(int node);

static void stumble_set(int v)
{
    if (v) {
        guard_catch_up();
        ch.stumble_end = game_time + STUMBLE_DECAY_TIME;
    } else guard_reset_catch_up();
    ch.stumble = v;
}

static void stumble_death_check(void);

static void notify_stumble(const ClipInfo *snd, const char *name)
{
    (void)name;
    if (state == GS_JETPACK || state == GS_POGO) return;
    play_ci(snd);
    if (track_running_tutorial) return;
    dlog("TROPIEZO contra %s a %d m, carril %d%s", name, ginfo.meters, ch.trackIndex,
         ch.stumble ? " (ya iba tropezado: el inspector le atrapa)" : "");
    if (!strcmp(name, "lightSignal")) missions_did(M_BUMPLIGHTSIGNAL, 1);
    else if (!strcmp(name, "bush") || !strcmp(name, "powerbox")) missions_did(M_BUMPBUSH, 1);
    else if (!strncmp(name, "blocker_", 8)) missions_did(M_BUMPBARRIER, 1);
    else if (strcmp(name, "side") && strcmp(name, "collider")) missions_did(M_BUMPTRAIN, 1);
    stumble_death_check();
    stumble_set(1);
}

static const char *node_name(int n) { return gd.strings[gd.nodes[n].name]; }

/* Character.subwayColliders: los colliders "Subway" en los que esta el personaje. Se sigue dentro mientras quede
 * alguno (las piezas de las estaciones y los tuneles se solapan: techos a 59,5 dentro del metro de 75). Antes el
 * port salia del tunel al dejar cualquiera de ellos y la camara se quedaba sin techo y atravesaba el de la estacion */
#define MAX_SUBWAY_COLS 8
static int subway_cols[MAX_SUBWAY_COLS], nsubway_cols;
static void subway_leave_all(void) { nsubway_cols = 0; ch.isInsideSubway = 0; }   /* ForceLeaveSubway */

static void on_char_enter(const Col *c)
{
    int n = c->node;
    /* 1.5.2 (Character.OnCharacterColliderEnter): el techo de la camara es el del collider del tunel menos 3 */
    if (c->tag == TAG_SUBWAY) {
        int k = 0;
        while (k < nsubway_cols && subway_cols[k] != c->node) k++;
        if (k == nsubway_cols && nsubway_cols < MAX_SUBWAY_COLS) subway_cols[nsubway_cols++] = c->node;
        ch.isInsideSubway = nsubway_cols > 0;
        ch.subwayMaxY = c->bmax.y - 3.0f;
#ifdef AUTOTEST
        dlog("TUNEL entra en %s: techo de la camara %.1f (camara %.1f)", node_name(c->node), ch.subwayMaxY, cam_pos.y);
#endif
        return;
    }
    if (ch.stopColliding || c->layer == 16) return;
    /* Pickup en el collider o sus hijos */
    for (int k = n, depth = 0; k >= 0 && depth < 1; depth++) {
        /* GetComponentInChildren<Pickup> sobre objetos activos */
        int stack[64], sp = 0;
        stack[sp++] = n;
        while (sp > 0) {
            int q = stack[--sp];
            if (!nrt[q].active) continue;
            if (node_comp(q, C_PICKUP, NULL)) { notify_pickup(q); return; }
            for (int cc_ = gd.nodes[q].first_child; cc_ >= 0 && sp < 64; cc_ = gd.nodes[cc_].next_sibling) stack[sp++] = cc_;
        }
        k = -1;
    }
    /* ya muerto (p. ej. tras el tren en marcha, otro vagon en el mismo fotograma): un tropiezo pondria la
     * animacion de correr encima de la de la muerte y Jake se quedaba corriendo hasta que salia el fin */
    if (isDead) return;
    if (c->layer == 0) {
        if (c->trigger && cc.grounded) on_grounded();
        if (c->trigger) {
            int ot = obstacle_type(c->tag);
            if (ot != OB_NONE) { ch.lastObstacle = ot; ch.lastObstacleTrack = ch.trackIndex; }
        }
        /* TunnelTrigger */
        if (node_comp(n, C_TUNNEL, NULL)) {
            tunnel_on = 1; tunnel_start = ch.z; tunnel_len = c->bmax.z - c->bmin.z;
        }
        return;
    }
    if (c->trigger) {
        anim_crossfade(&anim_char, an.stumble, 0.05f);
        anim_crossfade_queued(&anim_char, an.run, 0.5f);
        notify_stumble(!strcmp(node_name(n), "bush") ? &snd_stumbleBush : &snd_stumble, node_name(n));
        return;
    }
    ch.lastHitTag = c->tag;
    V3 bmn, bmx;
    char_bounds(&bmn, &bmx);
    /* ImpactX */
    float lo = fmaxf(bmn.x, c->bmin.x), hi = fminf(bmx.x, c->bmax.x);
    float mid = (lo + hi) * 0.5f, ix = mid - c->bmin.x, sx = c->bmax.x - c->bmin.x;
    int impactX = ix > sx - COLLIDER_TRACK_WIDTH * 0.33f ? 2 : (ix < COLLIDER_TRACK_WIDTH * 0.33f ? 0 : 1);
    /* ImpactY */
    lo = fmaxf(bmn.y, c->bmin.y); hi = fminf(bmx.y, c->bmax.y);
    float ry = ((lo + hi) * 0.5f - bmn.y) / (bmx.y - bmn.y);
    int impactY = ry < 0.33f ? 2 : (ry < 0.66f ? 1 : 0);   /* 0 arriba, 1 medio, 2 abajo */
    /* ImpactZ */
    float pz = cc.pos.z, szz = c->bmax.z - c->bmin.z;
    int impactZ;
    if (pz > c->bmax.z - (szz > 30.0f ? STUMBLE_CORNER_TOLERANCE : szz * 0.5f)) impactZ = 2;
    else if (pz < c->bmin.z + STUMBLE_CORNER_TOLERANCE) impactZ = 0;
    else impactZ = 1;
    int num = (c->bmin.x + c->bmax.x) * 0.5f > cc.pos.x ? 1 : -1;
    int flag = ch.trackMovement == num;
    int flag2 = (bmn.z + bmx.z) * 0.5f < c->bmin.z;
    int flag3 = impactZ == 0 && !flag2 && flag;
    if (impactZ == 1 || flag3) {
        if (ch.trackMovement != 0) change_track(-ch.trackMovement, track_running_tutorial ? 0.2f : 0.5f);
        if (impactX == 0) {
            anim_play(&anim_char, an.stumbleLeftSide);
            anim_play_queued(&anim_char, an.run);
            notify_stumble(&snd_stumble, node_name(n));
        } else if (impactX == 2) {
            anim_play(&anim_char, an.stumbleRightSide);
            anim_play_queued(&anim_char, an.run);
            notify_stumble(&snd_stumble, node_name(n));
        }
        return;
    }
    /* Character.OnCharacterColliderEnter de la 1.9: de frente (en el medio, o de lado sin estar cambiando de carril)
     * solo se choca si el golpe es por delante (ImpactZ.Before); si no, no pasa nada. Hasta la 1.8 chocaba siempre
     * en el medio, aunque se le tocara de lado o por detras */
    if (impactX == 1 || ch.trackMovement == 0) {
        if (impactZ != 0) return;
        int crit = 1;
        if (!ch.immune) {
            if (impactY == 2) {
                anim_crossfade(&anim_char, an.stumble, 0.05f);
                anim_crossfade_queued(&anim_char, an.run, 0.5f);
                crit = 0;
                ch.verticalSpeed = jump_vs(8.0f);
                notify_stumble(&snd_stumble, node_name(n));
            } else if (c->tag == TAG_HITMOVINGTRAIN) hit_by_train_sequence();
            else if (impactY == 1) anim_crossfade(&anim_char, an.hitMid, 0.07f);
            else anim_crossfade(&anim_char, an.hitUpper, 0.07f);
        }
        if (crit) notify_critical_hit();
        return;
    }
    if (impactZ == 0 && flag) {
        if (c->tag == TAG_HITMOVINGTRAIN) {
            hit_by_train_sequence();
            notify_critical_hit();
            if (isDead) return;   /* el original sigue y pone el tropiezo de esquina (y correr) sobre la muerte */
        } else if (c->layer == 13) {
            anim_crossfade(&anim_char, an.stumble, 0.05f);
            anim_crossfade_queued(&anim_char, an.run, 0.5f);
        } else force_change_track(-ch.trackMovement, 0.5f);
    } else if (c->layer == 13) force_change_track(-ch.trackMovement, 0.5f);
    if (impactX == 0) { anim_play(&anim_char, an.stumbleLeftCorner); anim_play_queued(&anim_char, an.run); }
    else if (impactX == 2) { anim_play(&anim_char, an.stumbleRightCorner); anim_play_queued(&anim_char, an.run); }
    notify_stumble(&snd_stumble, node_name(n));
}

static void tutorial_event(const uint32_t *t);

static void on_char_exit(const Col *c)
{
    const uint32_t *te = node_comp(c->node, C_TUTORIAL, NULL);
    if (te && !ch.stopColliding) tutorial_event(te);
    if (c->tag == TAG_SUBWAY) {
        for (int k = 0; k < nsubway_cols; k++)
            if (subway_cols[k] == c->node) { subway_cols[k] = subway_cols[--nsubway_cols]; break; }
        ch.isInsideSubway = nsubway_cols > 0;
#ifdef AUTOTEST
        dlog("TUNEL sale de %s: quedan %d (camara %.1f)", node_name(c->node), nsubway_cols, cam_pos.y);
#endif
        return;
    }
    /* Character.OnRollGuard de la 1.8: el inspector rueda cuando el personaje pasa por debajo de una barrera de rodar
     * (al salir de su collider), no cada vez que se rueda (1.7) */
    if (c->tag == TAG_ROLLBARRIER) guard_react("Guard_Roll", NULL);
    int ot = obstacle_type(c->tag);
    if (ot != OB_NONE && ot == ch.lastObstacle && ch.lastObstacleTrack == ch.trackIndex) {
        switch (ot) {
        case OB_JUMP: case OB_JUMPHIGH: missions_did(M_JUMPBARRIERS, 1); missions_did(M_DODGEBARRIERS, 1); break;
        case OB_JUMPTRAIN: missions_did(M_JUMPTRAIN, 1); break;
        case OB_ROLL: missions_did(M_ROLLUNDERBARRIERS, 1); missions_did(M_DODGEBARRIERS, 1); break;
        }
    }
}

static void hit_by_train_sequence(void)
{
    if (mods[MOD_HOVERBOARD].active) return;
    anim_play(&anim_char, an.hitMoving);
    ch.hbt = 1;
    ch.hbt_start = game_time;
    ch.hbt_from = cc.pos;
    ch.hbt_cam = cam_pos;
}

/* triggers: estado anterior */
#define MAX_OVER 64
static int over_prev[MAX_OVER], nover_prev;

#if DEVLOG
static int diag_overlaps(int node)
{
    V3 c = v3add(cc.pos, col_center);
    float half = col_height * 0.5f - col_radius;
    if (half < 0) half = 0;
    V3 a = v3sub(c, v3(0, half, 0)), b = v3add(c, v3(0, half, 0));
    for (int i = 0; i < ncols; i++) if (cols[i].node == node) return 1 + capsule_overlaps(a, b, col_radius, &cols[i]);
    return 0;   /* 0: no esta en la lista de colliders; 1: esta pero no toca; 2: toca */
}
#endif

static void check_triggers(void)
{
    if (!nrt[n_colChar].active) { nover_prev = 0; return; }
    int over_now[MAX_OVER], nover = 0;
    V3 c = v3add(cc.pos, col_center);
    float half = col_height * 0.5f - col_radius;
    if (half < 0) half = 0;
    V3 a = v3sub(c, v3(0, half, 0)), b = v3add(c, v3(0, half, 0));
    for (int i = 0; i < ncols && nover < MAX_OVER; i++) {
        const Col *k = &cols[i];
        if (!phys_layer_hits(k->layer) || k->layer == 11) continue;
        if (capsule_overlaps(a, b, col_radius, k)) over_now[nover++] = k->node;
#ifdef AT_COINTEST
        /* prueba: una moneda suelta a la altura de Jake (en z) cuenta como tocada, este donde este */
        else if (k->type == COL_SPHERE && node_comp(k->node, C_COIN, NULL) && fabsf(k->p0.z - c.z) < 3.0f) over_now[nover++] = k->node;
#endif
    }
    for (int i = 0; i < nover; i++) {
        int found = 0;
        for (int j = 0; j < nover_prev; j++) if (over_prev[j] == over_now[i]) { found = 1; break; }
        if (!found) {
            for (int k = 0; k < ncols; k++) if (cols[k].node == over_now[i]) { on_char_enter(&cols[k]); break; }
        }
    }
    for (int j = 0; j < nover_prev; j++) {
        int found = 0;
        for (int i = 0; i < nover; i++) if (over_prev[j] == over_now[i]) { found = 1; break; }
        if (!found) for (int k = 0; k < ncols; k++) if (cols[k].node == over_prev[j]) { on_char_exit(&cols[k]); break; }
    }
    memcpy(over_prev, over_now, sizeof(int) * nover);
    nover_prev = nover;
}

/* ---- monedas: recogida, iman y zapatillas ---- */
static void pickup_coin_effect(float y)
{
    static const int pent[17] = {12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28};
    float pitch;
    if (80.0f < y) {
        coin_stairway = 0;
        /* compressCurve */
        static const Key cc_[] = {{0.005888f, -0.001934f, 1.064513f, 1.064513f}, {0.1921872f, 0.1221492f, 0.3349617f, 0.3349617f},
                                  {4.507387f, 1.110226f, 0.01911923f, 0.01911923f}};
        pitch = powf(2.0f, curve_eval(cc_, 3, fly_way / 48.0f));
        fly_way++;
    } else if (y < 0.1f || (8.795f < y && y < 8.805f) || (9.95f < y && y < 10.05f) || (28.95f < y && y < 29.05f) ||
               (34.95f < y && y < 35.05f)) {
        fly_way = 0; coin_stairway = 0;
        pitch = powf(2.0f, pent[0] / 12.0f) * 0.5f;
    } else {
        fly_way = 0;
        if (coin_stairway < 16) coin_stairway++;
        pitch = powf(2.0f, pent[coin_stairway % 17] / 12.0f) * 0.5f;
    }
    snd_play(snd_coin.sfx, rnd_rangef(snd_coin.minVol, snd_coin.maxVol), pitch, 0);
}

/* Coin.OnPickup de la 1.10: monedas en el aire (IsAboveGround: y > 20), con el jetpack y en cada carril */
static void coin_missions_110(void)
{
    if (cc.pos.y > 20.0f) missions_did(M_COINSINAIR, 1);
    if (state == GS_JETPACK) missions_did(M_COINSWITHJETPACK, 1);
    missions_did(ch.trackIndex == 0 ? M_COINSLEFT : ch.trackIndex == 2 ? M_COINSRIGHT : M_COINSCENTER, 1);
}
static void collect_coin(int i)
{
    coins_run++;
    coin_missions_110();
    missions_reset(M_NOCOINSBEFORESCORE);
    missions_did(M_EARNCOIN, 1);
    if (coins[i].pulling && mods[MOD_MAGNET].active) missions_did(M_COINSWITHMAGNET, 1);
    pickup_coin_effect(coins[i].pos.y);
    coins[i].visible = 0;
    coins[i].collider = 0;
    coins[i].pulling = 0;
    if (coins[i].owner == -3) coins[i].active = 0;   /* la que vino de un tren en marcha: se libera */
}

/* esfera de la moneda (r=4.5) contra la capsula del personaje (eje a-b) */
static int coin_touch(V3 sp, V3 a, V3 b)
{
    V3 ab = v3sub(b, a);
    /* al rodar la capsula es un punto (l2 = 0): fmaxf evita la division por cero que -ffast-math adelanta */
    float l2 = v3dot(ab, ab), t = clamp01(v3dot(v3sub(sp, a), ab) / fmaxf(l2, 1e-12f));
    return v3len(v3sub(sp, v3add(a, v3scale(ab, t)))) < 4.5f + col_radius;
}

static void coins_tick(float dt)
{
    (void)dt;
    V3 c = v3add(cc.pos, col_center);
    float half = col_height * 0.5f - col_radius;
    if (half < 0) half = 0;
    V3 a = v3sub(c, v3(0, half, 0)), b = v3add(c, v3(0, half, 0));
    /* el pogo no pausa el iman (su ShouldPauseInJetpack es falso: PauseInJetpackMode solo pausa zapatillas y tabla) */
    int magnet = mods[MOD_MAGNET].active && !mods[MOD_MAGNET].paused && state != GS_JETPACK;
    int sneak = mods[MOD_SNEAKERS].active && !mods[MOD_SNEAKERS].paused;
    V3 magc = v3add(cc.pos, v3(0, 5.7f + 5.0f, 10.0f));
    /* en el pogo no: cols no se rehace (phys_build no corre en el salto) y esas monedas van en los trenes, por debajo de
     * los 70 a los que el iman de la 1.13 deja de atraer las de abajo */
    if (magnet && !ch.stopColliding && state != GS_POGO) {
        /* el iman tambien atrae las monedas sueltas de la escena (las de los trenes en marcha): CoinMagnet.CoinHit.
         * La moneda del tren se oculta y en su sitio sale una del pool (sin dueno, -3) que vuela hasta Jake */
        for (int i = 0; i < ncols; i++) {
            const Col *k = &cols[i];
            if (k->type != COL_SPHERE || nrt[k->node].taken || !node_comp(k->node, C_COIN, NULL)) continue;
            if (v3len(v3sub(k->p0, magc)) >= 60.0f + k->r) continue;
            /* En el original el collider de la moneda del tren esta quieto en la via (donde se cruza con Jake) y
             * MovingCoin mueve solo su "pivot" (la moneda que se ve, por delante sobre el tren). CoinMagnet.Pull la
             * atrae desde el pivot, desde donde se ve, y el vuelo dura lo que mide ese camino. Antes salia desde el
             * collider, mucho mas cerca: la moneda lejana desaparecia y otra llegaba al momento */
            int pv = gd.nodes[k->node].first_child;
            V3 from = pv >= 0 ? m34_pos(&nrt[pv].world) : k->p0;
            int ci = coin_spawn(v3sub(from, v3(0, 6, 0)), -3);
            if (ci < 0) { notify_pickup(k->node); continue; }   /* pool lleno: se recoge al momento */
            nrt[k->node].taken = 1;
            CoinRT *pc = &coins[ci];
            pc->collider = 0;
            pc->pulling = 1;
            pc->pull_t = game_time;
            pc->pull_from = from;
            pc->pull_dur = v3len(v3sub(from, cc.pos)) / (MAGNET_PULL * normalized_speed());
            if (pc->pull_dur < 0.01f) pc->pull_dur = 0.01f;
#ifdef AUTOTEST
            dlog("MONEDA de tren en marcha atraida por el iman (vuelo %.2f s)", pc->pull_dur);
#endif
        }
    }
    for (int i = 0; i < MAX_COINS; i++) {
        CoinRT *k = &coins[i];
        if (!k->active) continue;
        if (k->pulling) {
            float t = (game_time - k->pull_t) / k->pull_dur;
            V3 dst = v3add(cc.pos, v3(0, 7, 2));   /* posicion del objeto del power-up */
            if (t >= 1) { collect_coin(i); k->pulling = 0; continue; }
            V3 p = v3lerp(k->pull_from, dst, t * t);
            k->pivot = v3sub(p, k->pos);
            continue;
        }
        if (!k->collider || !k->visible) continue;
        if (fabsf(k->pos.z - cc.pos.z) > 80.0f) { k->prel_ok = 0; continue; }
        V3 sp = v3add(k->pos, v3(0, 6, 0));
        /* trigger de la moneda (esfera r=4.5) contra la capsula del personaje. Las monedas de los trenes en
         * marcha se acercan al doble de velocidad (~13 unidades por fotograma a 20 FPS, tanto como la zona de
         * recogida): tambien se prueban los puntos intermedios del camino desde el fotograma anterior */
        V3 rel = v3sub(sp, c);
        int got = coin_touch(sp, a, b);
        if (!got && k->prel_ok) {
            V3 dr = v3sub(rel, k->prel);
            int steps = (int)(v3len(dr) * 0.5f);
            if (steps > 16) steps = 16;
            for (int s = 1; s <= steps && !got; s++)
                got = coin_touch(v3add(c, v3add(k->prel, v3scale(dr, (float)s / (steps + 1)))), a, b);
#ifdef AUTOTEST
            if (got) dlog("MONEDA recogida gracias al barrido (se movio %.1f en un fotograma)", v3len(dr));
#endif
        }
        k->prel = rel; k->prel_ok = 1;
        if (got && !ch.stopColliding) { collect_coin(i); continue; }
        if (magnet || sneak) {
            V3 mc = magnet ? magc : v3add(cc.pos, v3(0, -21.0f, 3.0f));
            float r = magnet ? 60.0f : 2.0f;
            int hit;
            if (magnet) {
                hit = v3len(v3sub(sp, mc)) < r + 4.5f;
                /* CoinMagnet.CoinHit de la 1.13: solo atrae las monedas del mismo lado de los 70 que el personaje. En el
                 * suelo, no las de las lineas altas; en el pogo, las de arriba (arco y lineas altas) y no las del suelo.
                 * La 1.12 no lo hacia, asi que solo en Pekin (donde scene_coin_toplevel_y vale esos 70) */
                if (hit && scene_coin_toplevel_y >= 0 &&
                    (cc.pos.y >= scene_coin_toplevel_y) != (k->pos.y >= scene_coin_toplevel_y)) hit = 0;
            } else {
                /* capsula de las zapatillas: r=2, h=60, centro (0,-21,3) */
                V3 sa = v3add(cc.pos, v3(0, -21.0f - 28.0f, 3.0f)), sb = v3add(cc.pos, v3(0, -21.0f + 28.0f, 3.0f));
                V3 sab = v3sub(sb, sa);
                float tt = clamp01(v3dot(v3sub(sp, sa), sab) / v3dot(sab, sab));
                hit = v3len(v3sub(sp, v3add(sa, v3scale(sab, tt)))) < 2.0f + 4.5f;
            }
            if (hit) {
                k->collider = 0;
                k->pulling = 1;
                k->pull_t = game_time;
                k->pull_from = sp;
                float dist = v3len(v3sub(sp, cc.pos));
                k->pull_dur = dist / ((magnet ? MAGNET_PULL : SNEAKERS_PULL) * normalized_speed());
                if (k->pull_dur < 0.01f) k->pull_dur = 0.01f;
            }
        }
    }
}

/* ---- power-ups recogidos ---- */
static void mod_add(int m);
static void start_jetpack(int headstart, float hs_dist);
static void start_pogo(void);   /* 1.13: el pogo saltador (solo en el mapa de Pekin) */

/* ------------------------------------------------------------ palabra del dia (PlayerInfo.dailyWord)
 * En el original la palabra la mandaba el servidor cada dia: las letras salen en la via (SpawnPointManager, un
 * power-up mas), siempre la siguiente que falta (GetNewDailyLetter), y al completarla se gana una caja misteriosa
 * (PickedupLetter). Sin servidor la palabra sale de esta lista segun la fecha de la consola y cambia a medianoche. */
static const char *const daily_words[] = {
    "SURF", "TRAIN", "SPRAY", "COINS", "JUMP", "ROLL", "BOARD", "MAGNET", "TRACK", "METRO", "GUARD", "CREW",
    "PAINT", "TAGS", "RAIL", "SPEED", "DODGE", "RUSH", "JETPACK", "SNEAKER", "TOKEN", "STAR", "CITY", "TUNNEL",
    "BRIDGE", "RAMP", "GRIND", "HOVER", "DASH", "SUBWAY", "GRAFFITI",
};
#define NDAILY ((int)(sizeof(daily_words) / sizeof(daily_words[0])))
static int dw_day = -1;              /* dia de la palabra (ano*372 + mes*31 + dia) */
static unsigned dw_mask;             /* letras cogidas (bit i = letra i) */
static int dw_paid;                  /* caja ya dada */
static float dw_next_t;              /* DailyLetterPickup: la siguiente letra sale 2 s despues */

/* fecha de la consola (la hora local de los ajustes del sistema). Si la funcion de la hora local falla en algun
 * firmware se usa la UTC: el evento de Halloween, la palabra del dia y su racha dependen de esto */
static int console_date(ScePspDateTime *t)
{
    if (sceRtcGetCurrentClockLocalTime(t) >= 0 && t->year >= 2000) return 0;
    if (sceRtcGetCurrentClock(t, 0) >= 0 && t->year >= 2000) return 0;
    return -1;
}

static int today_id(void)
{
#ifdef AUTOTEST
    return 0;
#else
    ScePspDateTime t;
    if (console_date(&t) < 0) return 0;
    return t.year * 372 + (t.month - 1) * 31 + (t.day - 1);
#endif
}

/* dia de verdad (dias desde 1970) para saber si la racha de la palabra sigue: today_id no es correlativo entre meses */
static int day_number(void)
{
#ifdef AUTOTEST
    return 20000;
#else
    ScePspDateTime t;
    if (console_date(&t) < 0) return 0;
    int y = t.year - (t.month <= 2), m = t.month, era = y / 400, yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + t.day - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
#endif
}
static int dw_streak, dw_last_paid;  /* dias seguidos con la palabra completada y el ultimo dia que se pago */

const char *daily_word(void) { return daily_words[(dw_day < 0 ? 0 : dw_day) % NDAILY]; }
unsigned daily_word_mask(void) { return dw_mask; }
int daily_word_complete(void) { return dw_mask == (1u << strlen(daily_word())) - 1; }

/* DailyWord.GetRewardForDay: monedas del dia n de la racha (1..5); 0 = super caja misteriosa */
int daily_prize(int day)
{
    static const int coins[5] = {500, 750, 1050, 1500, 0};
    return coins[day < 1 ? 0 : day > 5 ? 4 : day - 1];
}
int daily_streak(void) { return dw_streak; }
int daily_paid_today(void) { return dw_paid; }
/* segundos hasta medianoche (UIDailyTimer: lo que queda de la palabra de hoy) */
int daily_seconds_left(void)
{
    ScePspDateTime t;
    if (console_date(&t) < 0) return 0;
    return 86400 - (t.hour * 3600 + t.minute * 60 + t.second);
}
/* dia de la racha del proximo premio: el de hoy si falta completar la palabra, si no el de manana (PauseUI: "Come back
 * and win") */
int daily_day_next(void)
{
    if (dw_paid) return dw_streak + 1;
    return day_number() - dw_last_paid == 1 ? dw_streak + 1 : 1;
}
int daily_prize_next(void) { return daily_prize(daily_day_next()); }

/* GetNewDailyLetter: la primera que falta */
static char daily_next_letter(void)
{
    const char *w = daily_word();
    for (int i = 0; w[i]; i++) if (!(dw_mask >> i & 1)) return w[i];
    return 0;
}

int game_letter_pending(void) { return daily_next_letter() != 0; }

/* nuevo dia: palabra nueva desde cero (InitDailyWord) */
static void daily_word_check(void)
{
    int d = today_id();
    if (d != dw_day) { dw_day = d; dw_mask = 0; dw_paid = 0; }
    /* PlayerInfo.CheckIfWeShouldRemoveProgressForDailyQuestInRow: si ayer no se completo, se pierde la racha */
    if (dw_streak && day_number() - dw_last_paid > 1) { dw_streak = 0; missions_reset(M_DAILYQUESTINROW); }
    scene_set_daily_letter(daily_next_letter());
}

static int save_pending;   /* algo de la carrera por guardar (las letras): se guarda al acabar o al pausar */
static void daily_letter_picked(char letter)
{
    const char *w = daily_word();
    for (int i = 0; w[i]; i++)
        if (w[i] == letter && !(dw_mask >> i & 1)) { dw_mask |= 1u << i; break; }
    scene_set_daily_letter(0);           /* hasta que pasen los 2 s no sale otra */
    dw_next_t = game_time + 2.0f;
    dlog("LETRA %c de %s (%d de %d)", letter, w, __builtin_popcount(dw_mask), (int)strlen(w));
    static char msg[48];
    int k = 0;
    for (int i = 0; w[i] && k < 40; i++) { msg[k++] = (dw_mask >> i & 1) ? w[i] : '_'; msg[k++] = ' '; }
    msg[k ? k - 1 : 0] = 0;
    ginfo.message = msg;
    ginfo.message_t = game_time;
    if (daily_word_complete() && !dw_paid) {
        /* PlayerInfo.PickedupLetter de la 1.4: el premio depende de los dias seguidos (DailyWord.REWARDS):
         * 500, 750, 1050 y 1500 monedas, y desde el quinto dia una super caja misteriosa */
        dw_paid = 1;
        int today = day_number();
        dw_streak = today - dw_last_paid == 1 ? dw_streak + 1 : 1;
        dw_last_paid = today;
        missions_did(M_DAILYQUESTS, 1);
        missions_did(M_DAILYQUESTINROW, 1);
        int prize = daily_prize(dw_streak);
        char buf[48];
        if (prize > 0) {
            ginfo.total_coins += prize;
            snprintf(buf, sizeof(buf), TR("+%d monedas", "+%d coins"), prize);
        } else {
            ginfo.sboxes_pending++;
            snprintf(buf, sizeof(buf), "%s", TR("Súper caja misteriosa", "Super Mystery Box"));
        }
        hud_slide(TR("¡Palabra del día completada!", "Daily Challenge completed"), buf);
        ginfo.message = NULL;
        dlog("PALABRA DEL DIA completada: %s (racha %d)", w, dw_streak);
    }
    /* guardar en plena carrera eran ~60 ms de Memory Stick (un tiron en cada letra): se guarda al acabar la carrera
     * (game_save del fin de partida) o al pausar */
    save_pending = 1;
}

static void notify_pickup(int node)
{
    const uint32_t *p = node_comp(node, C_PICKUP, NULL);
    if (!p || nrt[node].picked) return;
    int kind = (int)p[0];
    /* PickupDefault.OnPickup: desactiva el collider padre y oculta la malla */
    const uint32_t *pd = node_comp(node, C_PICKUPDEFAULT, NULL);
    for (int k = node; k >= 0; k = gd.nodes[k].parent)
        if (node_comp(k, C_BOX, NULL) || node_comp(k, C_SPHERE, NULL) || node_comp(k, C_CAPSULE, NULL)) { nrt[k].col = 0; break; }
    if (pd) {
        if ((int)pd[0] >= 0) nrt[pd[0]].rend = 0;
        scene_glow_visible((int)pd[1], 0);
    }
    nrt[node].picked = 1;
    switch (kind) {
    case PK_MAGNET: mod_add(MOD_MAGNET); play_ci(&snd_powerup); missions_did(M_MAGNETS, 1); powerup_picked(2); break;
    case PK_SNEAKERS: mod_add(MOD_SNEAKERS); play_ci(&snd_powerup); missions_did(M_SUPERSNEAKERS, 1); powerup_picked(1); break;
    case PK_DOUBLE: mod_add(MOD_DOUBLE); play_ci(&snd_powerup); missions_did(M_DOUBLEMULTIPLIER, 1); powerup_picked(3); break;
    case PK_JETPACK: start_jetpack(0, 0); play_ci(&snd_powerup); missions_did(M_JETPACK, 1); powerup_picked(0); break;
    case PK_MYSTERY:
        /* MysteryBoxPickup: se abre al terminar la carrera */
        ginfo.boxes_pending++;
        powerup_picked(-1);
        score += score_multiplier() * 50;
        score_missions(score_multiplier() * 50, 0);
        missions_did(M_MYSTERYBOXES, 1);
        play_ci(&snd_powerup);
        break;
    case PK_KEY:
        /* SaveMeTokenPickup.OnPickup: una llave (AddSaveMeTokenToUnlock) y las particulas de los power-ups */
        keys++;
        missions_did(M_PICKUPKEYS, 1);
        powerup_picked(-1);
        play_ci(&snd_powerup);
        hud_slide(TR("¡Una llave!", "A Key!"), TR("Sirve para Save Me", "Use it to Save Me"));
        dlog("LLAVE cogida (%d)", keys);
        save_pending = 1;
        break;
    case PK_POGO:
        /* PogoStickPickup.OnPickup de la 1.13 (solo en el mapa de Pekin): no se puede coger volando con el jetpack
         * (IsInJetpackMode) */
        if (state == GS_JETPACK || state == GS_POGO) break;
        powerup_picked(-1);
        start_pogo();
        break;
    case PK_EGG:
        /* EasterEggPickup.OnPickup: EggHuntManager.EggPickedUp (la 1.10: WeeklyHuntManager.ItemPickedUp, la muneca) y
         * las particulas de los power-ups */
        if (game_hunt_kind() >= 2) hunt_picked(); else egg_picked();   /* 2 munecas (Tokio), 3 objeto de Miami */
        play_ci(&snd_powerup);
        break;
    case PK_LETTER: {
        /* DailyLetterPickup.PickupCoroutine */
        char l = daily_next_letter();
        scene_letter_picked(node);
        score += score_multiplier() * 50;
        score_missions(score_multiplier() * 50, 0);
        missions_did(M_LETTERS, 1);
        play_ci(&snd_powerup);
        if (l) daily_letter_picked(l);
        break;
    }
    case PK_COIN:
        /* moneda suelta de la escena (la de MovingCoin, encima de los trenes en marcha): Coin.OnPickup.
         * Antes no hacia nada: ni sonaba ni sumaba */
        coins_run++;
        missions_reset(M_NOCOINSBEFORESCORE);
        missions_did(M_EARNCOIN, 1);
        coin_missions_110();
        pickup_coin_effect(m34_pos(&nrt[node].world).y);
        nrt[node].taken = 1;
#ifdef AUTOTEST
        dlog("MONEDA suelta recogida a %d m", ginfo.meters);
#endif
        break;
    default: break;
    }
}

/* ------------------------------------------------------------ modificadores */
static void mod_begin(int m)
{
    mods[m].paused = 0;
    mods[m].stop = STOP_DONT;
    mods[m].phase = 0;
    switch (m) {
    case MOD_MAGNET:
        if (sfx_magnetloop >= 0) { snd_stop(h_magnetloop); h_magnetloop = snd_play(sfx_magnetloop, 0.2f, 0.25f, 1); }
        stumble_set(0);
        set_node_active(n_meshMagnet, 1);
        { AnimState *s = anim_get(&anim_char, "hold_magnet"); if (s) { s->enabled = 1; s->weight = 0.9f; s->target_weight = 0.9f; s->time = 0; } }
        trigger_powerup(PT_MAGNET, PW_MAGNET);
        mods[m].active = 1;
        break;
    case MOD_SNEAKERS:
        stumble_set(0);
        mods[m].active = 1;
        set_node_active(n_meshSneakers, 1);
        ChangeAnimations();
        trigger_powerup(PT_SNEAKERS, PW_SNEAKERS);
        ch.jumpHeight = JUMP_HEIGHT_SUPER;
        scene_ssgroups(1);
        break;
    case MOD_DOUBLE:
        trigger_powerup(PT_DOUBLE, PW_DOUBLE);
        double_score = 1;
        mods[m].active = 1;
        break;
    case MOD_HOVERBOARD: {
        float since = game_time - hb_last_end;
        if (since < HB_PARTICLE_DELAY + HB_COOLDOWN) { mods[m].active = 0; mods[m].phase = 99; return; }
        ginfo.hoverboards--;
        if (hb_used < 4095) hb_used++;   /* Achievements.GetNumberOfHoverboardsUsed */
        missions_did(M_HOVERBOARD, 1);
        mods[m].paused = 0;
        stumble_set(0);
        mods[m].active = 1;
        ChangeAnimations();
        anim_crossfade(&anim_char, bpick(BA_GETON, "h_skate_on"), 0.06f);
        anim_crossfade_queued(&anim_char, an.run, 0.2f);
        board_fx_set(1);
        play_ci(&snd_powerup);
        ch.immune = 1;
        trigger_powerup(PT_HOVERBOARD, 0);
        set_node_active(n_meshHoverboard, 1);
        break;
    }
    }
}

static void mod_end_common(int m)
{
    switch (m) {
    case MOD_MAGNET:
        set_node_active(n_meshMagnet, 0);
        { AnimState *s = anim_get(&anim_char, "hold_magnet"); if (s) { s->enabled = 0; s->weight = 0; } }
        snd_stop(h_magnetloop); h_magnetloop = -1;
        if (pw_left[PT_MAGNET] <= 0) play_ci(&snd_powerdown);
        break;
    case MOD_SNEAKERS:
        scene_ssgroups(0);
        ch.jumpHeight = JUMP_HEIGHT_NORMAL;
        set_node_active(n_meshSneakers, 0);
        mods[m].active = 0;
        ChangeAnimations();
        if (pw_left[PT_SNEAKERS] <= 0) play_ci(&snd_powerdown);
        break;
    case MOD_DOUBLE:
        double_score = 0;
        if (pw_left[PT_DOUBLE] <= 0) play_ci(&snd_powerdown);
        break;
    }
    mods[m].active = 0;
}

static void mod_add(int m)
{
    if (mods[m].active || mods[m].phase > 0) {
        /* Reset + Begin de nuevo */
        if (m == MOD_HOVERBOARD) { ch.immune = 0; cc.enabled = 1; set_node_active(n_meshHoverboard, 0); mods[m].active = 0; board_fx_set(0); }
    }
    mod_begin(m);
}

static void mods_update(float dt)
{
    (void)dt;
    for (int m = 0; m < MOD_COUNT; m++) {
        if (mods[m].paused) continue;
        if (m == MOD_HOVERBOARD) {
            if (mods[m].phase == 99 || (!mods[m].active && mods[m].phase == 0)) continue;
            if (mods[m].phase == 0) {
                if (pw_left[PT_HOVERBOARD] > 0 && mods[m].stop == STOP_DONT) continue;
                if (mods[m].stop == STOP_DONT) { play_ci(&snd_powerdown); missions_did(M_HOVERBOARDEXPIRE, 1); }
                set_node_active(n_meshHoverboard, 0);
                ch.immune = 0;
                mods[m].active = 0;
                board_fx_set(0);
                ChangeAnimations();
                hb_last_end = game_time;
                if (mods[m].stop != STOP_STOP) { mods[m].phase = 99; continue; }
                play_ci(&snd_hcrash);
                fx_board_crash();   /* hoverboardCrashParticleSystem.Play() */
                dlog("TABLA rota a %d m (humo de colores, %d particulas)", ginfo.meters, nfx);
                mods[m].phase = 1;
                mods[m].t0 = game_time;
                continue;
            }
            if (mods[m].phase == 1) {
                if (game_time - mods[m].t0 < HB_PARTICLE_DELAY) continue;
                track_remove_obstacles(ch.z + HB_REMOVE_DIST * normalized_speed());
                ch.jumping = 1;
                ch.falling = 0;
                ch.verticalSpeed = jump_vs(10.0f);
                anim_crossfade(&anim_char, an.jump, 0.05f);
                mods[m].dist_left = HB_SLOWMO_DIST * normalized_speed();
                mods[m].cooldown_left = HB_COOLDOWN_DIST * normalized_speed();
                mods[m].did_stop_cd = 0;
                mods[m].phase = 2;
                continue;
            }
            if (mods[m].phase == 2) {
                float d = currentLevelSpeed * dt;
                mods[m].dist_left -= d;
                mods[m].cooldown_left -= d;
                if (mods[m].cooldown_left < 0 && !mods[m].did_stop_cd) { ch.immune = 0; mods[m].did_stop_cd = 1; }
                if (mods[m].dist_left <= 0) mods[m].phase = 99;
            }
            continue;
        }
        if (!mods[m].active) continue;
        int pt = m == MOD_MAGNET ? PT_MAGNET : m == MOD_SNEAKERS ? PT_SNEAKERS : PT_DOUBLE;
        if (pw_left[pt] > 0 && mods[m].stop == STOP_DONT) continue;
        mod_end_common(m);
    }
}

static void mods_pause_jetpack(void)
{
    mods[MOD_HOVERBOARD].paused = mods[MOD_HOVERBOARD].active;
    if (mods[MOD_HOVERBOARD].active) set_node_active(n_meshHoverboard, 0);
    mods[MOD_SNEAKERS].paused = mods[MOD_SNEAKERS].active;
}

static void mods_resume(void)
{
    for (int m = 0; m < MOD_COUNT; m++) mods[m].paused = 0;
    if (mods[MOD_HOVERBOARD].active) set_node_active(n_meshHoverboard, 1);
}

static void mods_stop_no_ending(void)
{
    for (int m = 0; m < MOD_COUNT; m++) if (mods[m].active) mods[m].stop = STOP_NOEND;
}

static void mods_reset_all(void)
{
    for (int m = 0; m < MOD_COUNT; m++) {
        if (mods[m].active) mod_end_common(m);
        memset(&mods[m], 0, sizeof(mods[m]));
    }
    ch.immune = 0;
    set_node_active(n_meshHoverboard, 0);
    set_node_active(n_meshSneakers, 0);
    set_node_active(n_meshMagnet, 0);
    double_score = 0;
    scene_ssgroups(0);
    ch.jumpHeight = JUMP_HEIGHT_NORMAL;
}

/* ------------------------------------------------------------ camara */
static void camera_shake(void)
{
    shake_t = game_time;
    shake_diff = v3(0, 0, 0);
}

static void camera_shake_tick(float dt)
{
    if (shake_t < 0) { cam_shake = v3(0, 0, 0); return; }
    float t = (game_time - shake_t) / 0.3f;
    if (t >= 1) { t = 1; shake_t = -1; }
    shake_diff = v3add(shake_diff, v3(rnd_rangef(-1, 1), rnd_rangef(-1, 1), rnd_rangef(-1, 1)));
    cam_shake = v3scale(shake_diff, (1.0f - t) * 100.0f * dt);
}

/* ------------------------------------------------------------ estados del juego */
static void change_state(int s) { state = s; state_time = game_time; }

static void stage_menu_sequence(void)
{
    AnimState *s = anim_get(&anim_char, an.stumbleDeath);
    if (s) s->enabled = 0;
    ch.shadow_on = 1;
    gu.enabled = 0;
    guard_show(0);
    gu.tw = gu.hide_pending = gu.jump_pending = gu.catching = gu.hit_train = 0;
    stop_all_char_coroutines();
    char_set_pos(v3(0, 0.8f, 0));
    nrt[n_avatar].lrot = qident();
    nrt[n_sprayCan].rend = 1;   /* Game.StageMenuSequence: en el menu lo lleva cualquier personaje */
    cam_follow = 0;
    if (n_mainCam >= 0) {
        nrt[n_mainCam].lpos = v3(0, 0.8f + 33.0f + 0.8f, -33.0f);
        nrt[n_mainCam].lrot = qeuler(21.50143f, 0, 0);
    }
    anim_play(&anim_char, "idlePaint");
    char_posing = 0;
}

/* ------------------------------------------------------------ tema de Halloween (1.4 clasica)
 * La 1.4 activaba el tema por el servidor y lo quitaba el 5 de noviembre de 2012 a las 00:00 (Globals.
 * DEFAULT_ENDSEASON_DATETIME); el evento empezaba el 24 de octubre. Aqui manda el reloj de la consola: del 24 de
 * octubre al 4 de noviembre, cualquier ano. Se mira al arrancar y cada vez que se vuelve al menu. */
int theme_halloween, theme_xmas;
static int theme_available = -1;
#define FOG_XMAS 0xfff85e8au        /* (0.541, 0.369, 0.973), ThemeAssets "xmas" de la 1.5.2 */

/* Navidad de la 1.5.2 (PlayerInfo.Season.xmas). El APK no trae inicio (lo encendia el servidor) y acaba el 2 de enero
 * a las 00:00 (Globals.DEFAULT_ENDSEASON_DATETIME): ultimo dia el 1 de enero. Como Halloween (una semana antes del 31
 * de octubre), empieza una semana antes del 25 de diciembre: del 18 de diciembre al 1 de enero, cada ano. El contenido
 * se queda en el juego y vuelve cada temporada */
int xmas_season(void)
{
#if defined(AT_XMAS)
    return 1;
#elif defined(AUTOTEST)
    return 0;
#else
    ScePspDateTime t;
    if (console_date(&t) < 0) return 0;
    return (t.month == 12 && t.day >= 18) || (t.month == 1 && t.day <= 1);
#endif
}
#define FOG_NORMAL 0xfff6e6bcu      /* (0.737, 0.902, 0.965), RenderSettings de la 1.0 */
#define FOG_HALLOWEEN 0xff4affb5u   /* (0.710, 1.000, 0.290), ThemeAssets de la 1.4 */

int halloween_season(void)
{
#if defined(AT_HALLOWEEN)
    return 1;
#elif defined(AUTOTEST)
    return 0;   /* las pruebas automaticas no deben depender del dia */
#else
    ScePspDateTime t;
    if (console_date(&t) < 0) return 0;
    return (t.month == 10 && t.day >= 24) || (t.month == 11 && t.day <= 4);
#endif
}

/* Rio de la 1.7 (Carmen, la tabla Toucan y su mapa): la temporada de la actualizacion 1.7, del 30 de enero al 27 de
 * febrero (Carmen y Toucan se vendian del 28 de enero al 28 de febrero a las 00:00: Characters.cs / Hoverboards.cs) */
int rio_season(void)
{
#if defined(AT_RIO)
    return 1;
#elif defined(AUTOTEST)
    return 0;
#else
    ScePspDateTime t;
    if (console_date(&t) < 0) return 0;
    return (t.month == 1 && t.day >= 30) || (t.month == 2 && t.day <= 27);
#endif
}

/* Roma de la 1.8 (Roberto, Kick-Off, la busqueda de huevos de Pascua y su mapa): en el original del 7 de febrero al 4
 * de abril a las 00:00 (Characters.cs / Hoverboards.cs de la 1.8: ultimo dia el 3 de abril); aqui empieza al acabar
 * Rio, el 28 de febrero, y acaba igual, el 3 de abril */
int rome_season(void)
{
#if defined(AT_ROME)
    return 1;
#elif defined(AUTOTEST)
    return 0;
#else
    ScePspDateTime t;
    if (console_date(&t) < 0) return 0;
    return (t.month == 2 && t.day >= 28) || t.month == 3 || (t.month == 4 && t.day <= 3);
#endif
}

/* Sidney de la 1.9 (Kim, la tabla Outback y su mapa): la temporada de la actualizacion 1.9, del 4 de abril al 1 de mayo
 * (Kim y Outback se vendian del 20 de marzo al 2 de mayo a las 00:00: Characters.cs / Hoverboards.cs) */
int sydney_season(void)
{
#if defined(AT_SYDNEY)
    return 1;
#elif defined(AUTOTEST)
    return 0;
#else
    ScePspDateTime t;
    if (console_date(&t) < 0) return 0;
    return (t.month == 4 && t.day >= 4) || (t.month == 5 && t.day <= 1);
#endif
}

/* Tokio de la 1.10 (Harumi, la tabla Kitty, la caza semanal y su mapa): la temporada de la actualizacion 1.10, del 2
 * al 29 de mayo (Harumi y Kitty se vendian del 15 de abril al 30 de mayo) */
int tokyo_season(void)
{
#if defined(AT_TOKYO)
    return 1;
#elif defined(AUTOTEST)
    return 0;
#else
    ScePspDateTime t;
    if (console_date(&t) < 0) return 0;
    return t.month == 5 && t.day >= 2 && t.day <= 29;
#endif
}
/* WeeklyHuntManager de la 1.10: cuatro semanas dentro de la temporada de Tokio (en el original del 8 de abril al 30 de
 * mayo de 2013), cada una con su premio */
static int hunt_week_now(void)
{
#if defined(AT_HUNTWEEK)
    return AT_HUNTWEEK;
#elif defined(AUTOTEST)
    return 0;
#else
    ScePspDateTime t;
    if (console_date(&t) < 0) return 0;
    if (tokyo_season()) return t.day <= 8 ? 1 : t.day <= 15 ? 2 : t.day <= 22 ? 3 : 4;
    /* Miami: 30 de mayo - 5 de junio, 6-12, 13-19 y 20-27 (en el original del 1 de mayo al 27 de junio de 2013) */
    if (miami_season()) return t.month == 5 || t.day <= 5 ? 1 : t.day <= 12 ? 2 : t.day <= 19 ? 3 : 4;
    /* Paris: 28 de junio - 4 de julio, 5-11, 12-18 y 19-25 (en el original del 30 de mayo al 24 de julio de 2013) */
    if (paris_season()) return t.month == 6 || t.day <= 4 ? 1 : t.day <= 11 ? 2 : t.day <= 18 ? 3 : 4;
    /* Pekin: 26 de julio - 1 de agosto, 2-8, 9-15 y 16-22 */
    if (beijing_season()) return t.month == 7 || t.day <= 1 ? 1 : t.day <= 8 ? 2 : t.day <= 15 ? 3 : 4;
    return 0;
#endif
}
int game_hunt_week(void) { return hunt_week_now(); }

/* Miami de la 1.11 (Nick, las tablas Hotrod y Flamingo, los trajes, su caza semanal y su mapa): del 30 de mayo al 27
 * de junio, despues de Tokio (en el original Nick y Flamingo del 13 de mayo al 27 de junio de 2013) */
int miami_season(void)
{
#if defined(AT_MIAMI)
    return 1;
#elif defined(AUTOTEST)
    return 0;
#else
    ScePspDateTime t;
    if (console_date(&t) < 0) return 0;
    return (t.month == 5 && t.day >= 30) || (t.month == 6 && t.day <= 27);
#endif
}

/* Paris de la 1.12 (Coco, la tabla Rose, los trajes de Spike y Tagbot, la caza de la torre Eiffel y su mapa): del 28 de
 * junio al 25 de julio, despues de Miami (en el original Coco y Rose del 2 de junio al 1 de agosto de 2013) */
int paris_season(void)
{
#if defined(AT_PARIS)
    return 1;
#elif defined(AUTOTEST)
    return 0;
#else
    ScePspDateTime t;
    if (console_date(&t) < 0) return 0;
    return (t.month == 6 && t.day >= 28) || (t.month == 7 && t.day <= 25);
#endif
}

/* Pekin de la 1.13 (MonkeyKing, las tablas Dragon y Panda, la caza semanal, el pogo saltador y su mapa): del 26 de
 * julio al 22 de agosto, despues de Paris */
int beijing_season(void)
{
#if defined(AT_BEIJING)
    return 1;
#elif defined(AUTOTEST)
    return 0;
#else
    ScePspDateTime t;
    if (console_date(&t) < 0) return 0;
    return (t.month == 7 && t.day >= 26) || (t.month == 8 && t.day <= 22);
#endif
}

/* Nueva York de la 1.6 (Tony, la tabla Liberty y su mapa de ciudad): la temporada de la actualizacion 1.6, del 3 al 29
 * de enero (Tony y Liberty se vendian del 2 de diciembre al 1 de febrero a las 00:00: Characters.cs / Hoverboards.cs);
 * despues viene Rio. El 2 de enero, tras la Navidad, el mapa normal */
int ny_season(void)
{
#if defined(AT_NY)
    return 1;
#elif defined(AUTOTEST)
    return 0;
#else
    ScePspDateTime t;
    if (console_date(&t) < 0) return 0;
    return t.month == 1 && t.day >= 3 && t.day <= 29;
#endif
}

/* segundos que quedan del evento (hasta el 5 de noviembre a las 00:00: el contador "13 days 03:12:34" de la 1.4) y
 * del dia (la palabra del dia cambia a medianoche) */
int season_seconds_left(void)
{
#ifdef AUTOTEST
    return halloween_season() || xmas_season() || ny_season() || rio_season() || rome_season() || sydney_season() || tokyo_season() || miami_season() || paris_season() || beijing_season() ?
           10 * 86400 + 3 * 3600 + 12 * 60 + 34 : 0;
#else
    ScePspDateTime t;
    if (console_date(&t) < 0) return 0;
    int days;                                                  /* dias enteros despues de hoy */
    if (halloween_season()) days = t.month == 10 ? 31 - t.day + 4 : 4 - t.day;
    else if (xmas_season()) days = t.month == 12 ? 31 - t.day + 1 : 1 - t.day;   /* hasta el 1 de enero */
    else if (ny_season()) days = 29 - t.day;                                     /* hasta el 29 de enero */
    else if (rio_season()) days = t.month == 1 ? 31 - t.day + 27 : 27 - t.day;  /* hasta el 27 de febrero */
    else if (rome_season()) {                                                    /* hasta el 3 de abril */
        int feb = (t.year % 4 == 0 && (t.year % 100 != 0 || t.year % 400 == 0)) ? 29 : 28;
        days = t.month == 2 ? feb - t.day + 31 + 3 : t.month == 3 ? 31 - t.day + 3 : 3 - t.day;
    }
    else if (sydney_season()) days = t.month == 4 ? 30 - t.day + 1 : 1 - t.day;   /* hasta el 1 de mayo */
    else if (tokyo_season()) days = 29 - t.day;                                    /* hasta el 29 de mayo */
    else if (miami_season()) days = t.month == 5 ? 31 - t.day + 27 : 27 - t.day;  /* hasta el 27 de junio */
    else if (paris_season()) days = t.month == 6 ? 30 - t.day + 25 : 25 - t.day;  /* hasta el 25 de julio */
    else if (beijing_season()) days = t.month == 7 ? 31 - t.day + 22 : 22 - t.day;  /* hasta el 22 de agosto */
    else return 0;
    return days * 86400 + 86400 - (t.hour * 3600 + t.minute * 60 + t.second);
#endif
}

int day_seconds_left(void)
{
#ifdef AUTOTEST
    return 5 * 3600 + 42 * 60 + 7;
#else
    ScePspDateTime t;
    if (console_date(&t) < 0) return 0;
    return 86400 - (t.hour * 3600 + t.minute * 60 + t.second);
#endif
}

/* HalloweenThemePopup: la primera vez que se abre el menu en cada temporada */
static int hw_popup_year;            /* ano - 2000 en que ya se enseno */
static void halloween_popup_check(void)
{
    /* en temporada pero sin los datos de la 1.4: se avisa una vez por partida (si no, parece que el evento falla) */
    static int warned;
    if (!theme_halloween && !warned && halloween_season() && theme_available == 0) {
        warned = 1;
        hud_slide(TR("Halloween: faltan los datos de la 1.4", "Halloween: 1.4 data missing"),
                  TR("Genera data con el APK 1.4.0 (README)", "Rebuild data with the 1.4.0 APK"));
    }
    if (!theme_halloween || ginfo.popup) return;
    int y = 26;
#ifndef AUTOTEST
    ScePspDateTime t;
    if (console_date(&t) >= 0) y = t.year - 2000;
#endif
    if (hw_popup_year == y) return;
    hw_popup_year = y;
    ginfo.popup = POPUP_HALLOWEEN;
    game_save_bg();
}

/* ChangelogThemePopup (1.5.2): ChangeLogStarter lo pone en cola al llegar a la portada si la temporada es la de
 * Navidad. Aqui, la primera vez que se abre el menu en cada temporada (la de diciembre y el 1 de enero cuentan
 * como la misma) */
static int xm_popup_year;            /* ano - 2000 de la temporada en que ya se enseno */
static void xmas_popup_check(void)
{
    if (!theme_xmas || ginfo.popup) return;
    int y = 26;
#ifndef AUTOTEST
    ScePspDateTime t;
    if (console_date(&t) >= 0) y = t.year - 2000 - (t.month == 1);
#endif
    if (xm_popup_year == y) return;
    xm_popup_year = y;
    ginfo.popup = POPUP_XMAS;
    game_save_bg();
}

/* ChangelogPopup de la 1.6 ("Welcome to NYC!", con Tony y las tablas nuevas): la 1.6 lo ensenaba la primera vez que se
 * abria esa version. Aqui, como el de Navidad, la primera vez que se abre el menu en cada temporada de Nueva York, si
 * esta el contenido de la 1.6 (Tony) */
static int ny_popup_year, rio_popup_year, rome_popup_year, sydney_popup_year, tokyo_popup_year, miami_popup_year;
static int paris_popup_year, beijing_popup_year;
int game_world;   /* mapa cargado (main.c): 0 clasico (1.0), 4 Halloween (data/whw), 15, 16, 17, 18, 19, 110, 111, 112 o 113 */
static int tony_ready(void);
/* WelcomePopup de la 1.7 (con Carmen): la primera vez que se abre el menu en cada temporada de Rio, en su mapa */
static int carmen_ready(void);
static void rio_popup_check(void)
{
    if (!rio_season() || ginfo.popup || !carmen_ready() || game_world != 17) return;
    int y = 26;
#ifndef AUTOTEST
    ScePspDateTime t;
    if (console_date(&t) >= 0) y = t.year - 2000;
#endif
    if (rio_popup_year == y) return;
    rio_popup_year = y;
    ginfo.popup = POPUP_RIO;
    game_save_bg();
}
/* aviso de la temporada de Roma (1.8: Roberto, las tablas nuevas y la busqueda de huevos): la primera vez que se abre
 * el menu en cada temporada. Los huevos salen en cualquier mapa, asi que no hace falta estar en el de Roma */
static int roberto_ready(void);
static void rome_popup_check(void)
{
    if (!rome_season() || ginfo.popup || !roberto_ready()) return;
    int y = 26;
#ifndef AUTOTEST
    ScePspDateTime t;
    if (console_date(&t) >= 0) y = t.year - 2000;
#endif
    if (rome_popup_year == y) return;
    rome_popup_year = y;
    ginfo.popup = POPUP_ROME;
    game_save_bg();
}
/* aviso de la temporada de Sidney (1.9: Kim y las tablas nuevas): la primera vez que se abre el menu en la temporada */
static int kim_ready(void);
static void sydney_popup_check(void)
{
    if (!sydney_season() || ginfo.popup || !kim_ready()) return;
    int y = season_year();
    if (sydney_popup_year == y) return;
    sydney_popup_year = y;
    ginfo.popup = POPUP_SYDNEY;
    game_save_bg();
}
/* aviso de la temporada de Tokio (1.10: Harumi, Kitty y la caza semanal) */
static int harumi_ready(void);
static void tokyo_popup_check(void)
{
    if (!tokyo_season() || ginfo.popup || !harumi_ready()) return;
    int y = season_year();
    if (tokyo_popup_year == y) return;
    tokyo_popup_year = y;
    ginfo.popup = POPUP_TOKYO;
    game_save_bg();
}
/* aviso de la temporada de Miami (1.11: Nick, Flamingo, Hotrod y la caza semanal) */
static int nick_ready(void);
static int coco_ready(void);
static void miami_popup_check(void)
{
    if (!miami_season() || ginfo.popup || !nick_ready()) return;
    int y = season_year();
    if (miami_popup_year == y) return;
    miami_popup_year = y;
    ginfo.popup = POPUP_MIAMI;
    game_save_bg();
}
/* aviso de la temporada de Paris (1.12: "The World Tour goes to Europe": Coco, Rose, la caza de la torre Eiffel y los
 * trajes de Spike y Tagbot) */
static void paris_popup_check(void)
{
    if (!paris_season() || ginfo.popup || !coco_ready()) return;
    int y = season_year();
    if (paris_popup_year == y) return;
    paris_popup_year = y;
    ginfo.popup = POPUP_PARIS;
    game_save_bg();
}
/* aviso de la temporada de Pekin (1.13: MonkeyKing, las tablas Dragon y Panda, su caza semanal y el pogo saltador) */
static int monkeyking_ready(void);
static void beijing_popup_check(void)
{
    if (!beijing_season() || ginfo.popup || !monkeyking_ready()) return;
    int y = season_year();
    if (beijing_popup_year == y) return;
    beijing_popup_year = y;
    ginfo.popup = POPUP_BEIJING;
    game_save_bg();
}
/* ShowKeysPopup de la 1.9: la primera vez en el mapa de Sidney se explican las llaves; desde entonces Save Me va */
static void keys_popup_check(void)
{
    extern int game_world;
    (void)game_world;
    if (!game_saveme_map() || ginfo.popup) return;
    if (!keys_gift) {
        /* las 5 llaves de regalo (amountOfKeys empieza en 5): solo la primera vez, en el mapa con llaves que sea */
        keys_gift = 1;
        keys += 5;
        dlog("LLAVES de regalo: 5 (ahora %d)", keys);
        if (keys_popup_shown) { hud_slide(TR("¡5 llaves de regalo!", "5 free Keys!"), TR("Sirven para Save Me", "Use them to Save Me")); game_save_bg(); }
    }
    if (keys_popup_shown) return;
    keys_popup_shown = 1;
    ginfo.popup = POPUP_KEYS;
    game_save_bg();
}
static void ny_popup_check(void)
{
    /* con el mapa de Rio de pruebas (WORLD17) no: decia "Bienvenido a Nueva York" corriendo por Rio */
    if (!ny_season() || ginfo.popup || !tony_ready() || game_world == 17) return;
    int y = 26;
#ifndef AUTOTEST
    ScePspDateTime t;
    if (console_date(&t) >= 0) y = t.year - 2000;
#endif
    if (ny_popup_year == y) return;
    ny_popup_year = y;
    ginfo.popup = POPUP_NY;
    game_save_bg();
}

/* SettingsPopup de la 1.5.2: el boton de temporada (quitar la Navidad) ya no sale: el selector de mapas tiene
 * "Navidad" y "Subway Surfers" (el mismo mapa sin ella) */
int game_season_button(void) { return 0; }

/* boot: al arrancar, antes de cargar ninguna textura (no hace falta volver a leer nada) */
void game_theme_check(int boot)
{
    /* el tema por la fecha, o el del mapa elegido en el selector (Halloween y Navidad aunque no sea su fecha; los
     * demas mapas sin tema aunque lo sea) */
    int hw_on = map_theme_force < 0 ? halloween_season() : map_theme_force == MAP_THEME_HALLOWEEN;
    if (theme_available < 0) theme_available = data_theme_init(hw_on);
    int on = theme_available && hw_on;
    /* Navidad: solo si no es Halloween y este mundo trae su tema (xm_tex.bin, el de la 1.5.2). El boton de los ajustes
     * para quitarla ya no esta (opt_season_off se ignora): se elige el mapa sin ella en el selector */
    int xm = !on && data_xm_ok && (map_theme_force < 0 ? xmas_season() : map_theme_force == MAP_THEME_XMAS);
    if (xm) data_xmas_meshes_init();
    if (on == theme_halloween && xm == theme_xmas && !boot) return;
    theme_halloween = on;
    theme_xmas = xm;
    if (boot) classic_shop();   /* con el mapa y el tema ya sabidos */
    r_wait_idle();       /* el GE no debe estar dibujando con las mallas o texturas que se cambian */
    data_theme_set(on ? 1 : xm ? 2 : 0);
    r_fog_color = on ? FOG_HALLOWEEN : xm ? FOG_XMAS : FOG_NORMAL;
    /* el cielo de Navidad es su propia malla con el degradado morado del atlas (data_theme_set): sin tintes */
    r_sky_tint = 0xffffffffu;
    r_sky_flat = xm;
    r_clear_color = on ? 0xff324c8cu : 0xff3c5e74u;   /* color medio del suelo (normal / Halloween) */
    if (boot && xm) dlog("TEMA de Navidad activo (fecha de la consola)");
    if (boot) {
#ifndef AUTOTEST
        ScePspDateTime t;
        if (console_date(&t) == 0) dlog("Fecha de la consola: %04d-%02d-%02d %02d:%02d", t.year, t.month, t.day, t.hour, t.minute);
        else dlog("AVISO no se puede leer la fecha de la consola");
#endif
        if (on) dlog("TEMA de Halloween activo (fecha de la consola)");
        else if (halloween_season()) dlog("AVISO es temporada de Halloween pero faltan hw_tex.bin/hw_mesh.bin: data se genero sin el APK de la 1.4 clasica");
        return;
    }
    /* con el juego abierto (el evento empieza o acaba): se vuelven a leer las texturas que ya se usaban */
    dlog("TEMA %s: cambiando texturas", on ? "de Halloween" : xm ? "de Navidad" : "normal");
    int n = 0, k = 0;
    for (int t = 0; t < gd.ntex; t++) n += data_theme_has_tex(t);
    hud_loading(0);
    for (int t = 0; t < gd.ntex; t++)
        if (data_theme_has_tex(t)) { r_tex_reload(t); hud_loading((float)++k / (n ? n : 1)); }
}


static void high_speed_reset(void);
static void game_top_menu(void)
{
    high_speed_reset();
    char_pose(-1);   /* el del fin de partida, de pie mirando a la camara: vuelve a pintar */
    game_theme_check(0);
    daily_word_check();
    change_state(GS_MENU);
    music_set_volume(0.25f);
    guard_mute();
    track_deactivate_all();
    mods_stop_no_ending();
    mods_reset_all();
    clear_powerups();
    coins_release_inair();
    guard_show(0);
    stage_menu_sequence();
    anim_crossfade(&anim_cam, "menuIdle", 0.1f);
    snd_stop(h_jetloop); h_jetloop = -1;
    ginfo.state = GS_MENU;
}

/* PauseScreen "Home" (UIScreenController.GoToMainMenuFromGame): se deja la carrera y se vuelve al menu. Las monedas
 * recogidas se guardan */
static void game_quit_run(void)
{
    ginfo.paused = 0; ginfo.countdown = 0;
    snd_pause_all(0); music_pause(0);
    ginfo.total_coins += coins_run; coins_run = 0;
    game_save();
    game_top_menu();
}

static void game_start_run(void)
{
    board_full_step(1 << 30);   /* si aun faltaban animaciones de la tabla, todas ya */
    tut_board_ok = 0; tut_arrow_on = 0; ginfo.message = NULL;
    dw_next_t = 0;
    daily_word_check();   /* palabra nueva si ha cambiado el dia */
    /* Game.Intro */
    score = 0; coins_run = 0; meters = 0; meters_last = 0;
    fade_t0 = -1;
    music_set_volume(0.3f);
    music_restart();
    guard_mute();
    isDead = 0;
    stage_menu_sequence();
    guard_show(1);
    guard_play_intro();
    /* el AudioSource de FollowingGuard suena solo al activarse los enemigos (playOnAwake, a guardProximityLoopVolume):
     * el silbato y el perro de la persecucion al empezar. Luego ResetCatchUp lo apaga poco a poco. Antes solo sonaba
     * tras un tropiezo (CatchUp) */
    if (sfx_guardloop >= 0) {
        h_guardloop = snd_play(sfx_guardloop, GUARD_VOLUME, rnd_rangef(0.9f, 1.05f), 1);
        gu.vol = GUARD_VOLUME;
    }
    currentLevelSpeed = Speed(0);
    high_speed_reset();
    start_time = game_time;
    fin_tex_release();   /* las de la pantalla de fin de la carrera anterior, fuera */
    run_tex_trim();
#ifdef AT_TEXLIST
    {   /* prueba: que texturas siguen en la RAM al empezar la carrera (para ver que no se suelta) */
        int tot = 0;
        for (int t = 0; t < gd.ntex; t++)
            if (gd.tex[t].loaded && gd.tex[t].data) {
                int kb = (int)((gd.tex[t].databytes + gd.tex[t].palbytes) / 1024); tot += kb;
                dlog("RAM al correr: %-26s %4d KB", gd.tex[t].name, kb);
            }
        dlog("RAM al correr: total %d KB", tot);
    }
#endif
#if DEVLOG
    unsigned int rt0 = sceKernelGetSystemTimeLow();
#endif
    character_restart();
#ifdef AT_EGGS
    { static int once; if (!once) { once = 1; egg_year = season_year(); eggs = 96; } }   /* prueba: casi completa */
#endif
    egg_hunt_run = egg_hunt_active();   /* IngameScreen.Show: el contador de huevos solo si la busqueda sigue */
    hunt_run = hunt_active() != 0;      /* y el de la caza semanal (IsAnyPeriodActive) */
    saveme_cost = 1; saveme_t0 = -1; saveme_done = 0; revive_t0 = -1;   /* SaveMeManager.ResetSaveMeForNewRun */
#ifdef AT_KEYS
    { static int once; if (!once) { once = 1; keys = AT_KEYS; } }   /* prueba: llaves para Save Me */
#endif
    spawn_restart();
#if DEVLOG
    unsigned int rt1 = sceKernelGetSystemTimeLow();
#endif
    track_restart();
#if DEVLOG
    unsigned int rt2 = sceKernelGetSystemTimeLow();
#endif
    track_lay_chunks(0, track_ahead_distance(), 0);
#if DEVLOG
    unsigned int rt3 = sceKernelGetSystemTimeLow();
    dlog("REINICIO %.1f ms: personaje %.1f | quitar tramos %.1f | tramos nuevos %.1f", (rt3 - rt0) / 1000.0f,
         (rt1 - rt0) / 1000.0f, (rt2 - rt1) / 1000.0f, (rt3 - rt2) / 1000.0f);
#endif
    anim_crossfade(&anim_cam, "startPan", 0.2f);
    anim_crossfade(&anim_char, "introRun", 0.2f);
    /* el principio de la carrera es lo mas pesado (entorno del menu, inspector y perro y toda la via por delante):
     * se empieza con algo menos de distancia en vez de esperar a que la medida la recorte tras los primeros tirones */
    r_dist_hint(0.8f);
    change_state(GS_INTRO);
    ginfo.state = GS_INTRO;
}

static void running_begin(void);

static void intro_tick(void)
{
    if (game_time - state_time < anim_length(&anim_char, "introRun")) return;
    score = 0; coins_run = 0; meters = 0; meters_last = 0;
    nrt[n_sprayCan].rend = 0;
    gu.enabled = 1;
    guard_on_enable();
    if (track_running_tutorial) { guard_reset_catch_up(); ch.stumble = 0; }
    running_begin();
    /* SlideinPowerupHelper de la 1.7: al empezar, 5 s con Score Booster (L) y Mega Headstart (R) si se tienen. El
     * headstart pequeno ya no sale (la 1.7 lo quito de la tienda y de la carrera) */
    booster_on = 0;
    ginfo.headstart_until = (classic_10() ? (ginfo.hs500 > 0 || ginfo.hs2000 > 0) : (ginfo.boosters > 0 || ginfo.hs2000 > 0))
                            ? game_time + 5.0f : 0;   /* el clasico: headstart pequeno (L) y Mega (R), como la 1.0 */
    run_jumps = run_rolls = run_pickups = 0;
    memset(run_pk, 0, sizeof(run_pk));
    lane_t = game_time;
    missions_run_start();
}

static void running_begin(void)
{
    in_left = in_right = in_up = in_down = in_board = 0;
    from_jetpack = cc.pos.y > 70.0f;
    from_pogo = cc.pos.y > POGO_LAND_Y;
    nrt[n_colChar].active = 1;
    cam_follow = 1;
    cam_off = v3(0, CAM_OFFSET_Y, CAM_OFFSET_Z); cam_off_v = v3(0, 0, 0);
    /* posicion inicial de la camara: la del rig animado */
    if (n_mainCam >= 0) {
        V3 p = node_pos(n_mainCam);
        sm_x = p.x;
        if (!from_jetpack) {
            cam_pos = p;
            /* el primer fotograma mira hacia donde miraba la camara de la intro (antes cam_target aun valia
             * (0,0,0) y la camara apuntaba un instante al origen: el "salto" al empezar la carrera) */
            cam_target = v3add(p, v3scale(v3norm(m34_col(&nrt[n_mainCam].world, 2)), 35.0f));
        }
    }
    sm_xv = 0;
    aim = CAM_AIM; aim_v = 0;
    tunnel_on = 0;
    ch.lastGroundedY = cc.pos.y;
    from_jet_t = 0;
    from_jet_pos = cam_pos;
    from_jet_tgt = cam_target;
    pogo_tlen = POGO_LAND_TRANSITION;
    pogo_cam_dy = cc.pos.y - cam_pos.y;      /* antes de bajarlo 2 (CharacterController.Move(down * 2)) */
    pogo_tgt_dy = cam_pos.y - cam_target.y;
    ch.fallAnim = 0;
    cc_move(&cc, v3(0, -2, 0));
    ch.fallAnim = 1;
    ChangeAnimations();
    sm_y = cc.pos.y; sm_yv = 0; sm_y_target = sm_y;
    change_state(GS_RUNNING);
    ginfo.state = GS_RUNNING;
}

#ifdef AUTOTEST
/* piloto automatico para las pruebas: mira los obstaculos de cada carril y decide como el jugador */
static float ap_next;
static void autopilot(void)
{
    if (game_time < ap_next || ch.tc || ch.rolling) return;
    float z = cc.pos.z, look = currentSpeed * 0.9f;
    float firstz[3] = {1e9f, 1e9f, 1e9f};
    int firstcol[3] = {-1, -1, -1};
    for (int i = 0; i < ncols; i++) {
        const Col *k = &cols[i];
        if (k->layer != 10 || k->bmax.z < z || k->bmin.z > z + 400.0f) continue;
        if (k->bmax.y < cc.pos.y + 1.0f || k->bmin.y > cc.pos.y + 9.0f) continue;
        for (int L = 0; L < 3; L++) {
            float lx = track_pos(track_get_x(L), 0).x;
            if (k->bmax.x < lx - 6.0f || k->bmin.x > lx + 6.0f) continue;
            if (k->bmin.z < firstz[L]) { firstz[L] = k->bmin.z; firstcol[L] = i; }
        }
    }
    int L = ch.trackIndex;
    float d = firstz[L] - z;
    if (d > look) return;
    const Col *k = &cols[firstcol[L]];
    float h = k->bmax.y - cc.pos.y;
    const char *nm = gd.strings[gd.nodes[k->node].name];
    if (k->trigger || h < 13.0f || !strcmp(nm, "blocker_jump")) { if (d < 35.0f) { in_up = 1; ap_next = game_time + 0.3f; } return; }
    if (k->bmin.y > cc.pos.y + 6.0f || !strcmp(nm, "blocker_roll")) { if (d < 35.0f) { in_down = 1; ap_next = game_time + 0.3f; } return; }
    /* tren o pared: al carril con mas espacio */
    int best = L;
    for (int c = 0; c < 3; c++) if (firstz[c] > firstz[best] + 20.0f && abs(c - L) == 1) best = c;
    if (best == L) for (int c = 0; c < 3; c++) if (firstz[c] > firstz[best] + 20.0f) best = c;
    if (best < L) in_left = 1; else if (best > L) in_right = 1;
    else if (d < 40.0f) in_up = 1;
    ap_next = game_time + 0.25f;
}
#endif

static void handle_controls_running(void)
{
#ifdef AUTOTEST
    autopilot();
#endif
    float dur = CHANGE_TRACK_LENGTH / (currentSpeed > 1 ? currentSpeed : 1);
    if (in_left || in_right) lane_time_flush();
    if (in_left) change_track(-1, dur);
    if (in_right) change_track(1, dur);
    if (in_up) character_jump();
    if (in_down) character_roll();
    if (in_board && !mods[MOD_HOVERBOARD].active) {
        /* en el tutorial la tabla se prueba gratis, pero solo desde su aviso (allowHoverboard) */
        /* en el tutorial se usa una de las 3 del principio (TutorialEvent.allowHoverboard, como el original); solo si no
         * queda ninguna se regala para poder seguir */
        if (track_running_tutorial) { if (tut_board_ok) { if (ginfo.hoverboards <= 0) ginfo.hoverboards++; mod_add(MOD_HOVERBOARD); } }
        else if (ginfo.hoverboards > 0) mod_add(MOD_HOVERBOARD);
    }
    in_left = in_right = in_up = in_down = in_board = 0;
}

static void update_ground_tag(void)
{
    float d;
    int hit = phys_raycast_down(node_pos(n_avatar), 1000.0f, &d, 1);
    if (hit < 0) return;
    switch (cols[hit].tag) {
    case TAG_GROUND: ch.runPosition = RP_GROUND; break;
    case TAG_HITTRAIN: ch.runPosition = RP_TRAIN; break;
    case TAG_HITMOVINGTRAIN: ch.runPosition = RP_MOVINGTRAIN; break;
    case TAG_STATION: ch.runPosition = RP_STATION; break;
    }
}

static void update_meters(void) { meters = (int)roundf(ch.z / DISTANCE_PER_METER); }

static void calculate_score(void)
{
    if (meters_last < meters) {
        float ms = meters - meters_last;
        meters_last = meters;
        int num = (int)(ms * score_multiplier());
        score += num;
        score_missions(num, 1);
    }
}

/* camara que sigue al personaje (CharacterCamera): en carrera y al volver al punto de control del tutorial */
static void follow_camera(float dt)
{
    V3 position = cc.pos;
    /* tras el pogo, mientras cae, la camara va a su altura (asi se ve donde va a caer); manda sobre las zapatillas,
     * que la dejarian a medio camino entre los 160 del salto y el personaje */
    if (from_pogo) {
        /* Running.Begin de la 1.13: transitionFromPogostick */
        if (cc.grounded) pogo_tlen -= dt * POGO_LAND_SPEEDUP;   /* transitionTimeLength -= dt * speedupTransitionTime */
        if (mods[MOD_SNEAKERS].active) sm_y_target = position.y;
        else if (cc.grounded) sm_y_target = ch.lastGroundedY;
        else if (position.y < ch.lastGroundedY) sm_y_target = position.y;
    }
    else if (mods[MOD_SNEAKERS].active) sm_y_target = 0.5f * (ch.lastGroundedY + position.y);
    else if (cc.grounded) sm_y_target = ch.lastGroundedY;
    else if (position.y < ch.lastGroundedY) sm_y_target = position.y;
    sm_y = smoothdamp(sm_y, sm_y_target, &sm_yv, from_pogo ? POGO_LAND_Y_SMOOTH : CAM_Y_SMOOTH, dt);
    cam_off.x = smoothdamp(cam_off.x, 0, &cam_off_v.x, 0.7f, dt);
    cam_off.y = smoothdamp(cam_off.y, CAM_OFFSET_Y, &cam_off_v.y, 0.7f, dt);
    cam_off.z = smoothdamp(cam_off.z, CAM_OFFSET_Z, &cam_off_v.z, 0.7f, dt);
    aim = smoothdamp(aim, CAM_AIM, &aim_v, 0.7f, dt);
    sm_x = smoothdamp(sm_x, position.x * 0.75f, &sm_xv, CAM_X_SMOOTH, dt);
    /* curva del tunel (Running.StartTunnel) */
    float od = 0;
    if (tunnel_on) {
        static Key k[3];
        k[0] = (Key){0, 0, -1, -1};
        k[1] = (Key){tunnel_len / 2, TUNNEL_DELTA, 0, 0};
        k[2] = (Key){tunnel_len, 0, 0.001f, 0.001f};
        od = curve_eval(k, 3, ch.z - tunnel_start);
        if (ch.z - tunnel_start > tunnel_len) tunnel_on = 0;
    }
    V3 pe = v3add(v3add(v3(sm_x, sm_y, position.z), cam_off), v3(0, od, 0));
    V3 te = v3add(v3add(v3(sm_x, sm_y, position.z), v3(0, aim, 0)), v3(0, od * 0.5f, 0));
    /* Dentro del tunel la camara no pasa del techo (en la 1.0 no habia limite y al saltar se salia por arriba: lo
     * anadio la 1.4 con un techo fijo de 72 y la 1.5.2 con el de cada tunel, su collider menos 3). Antes el port usaba
     * 64 para los dos: en la 1.5.2 los techos de la estacion y de los pilares estan a 59,5 y la camara se metia por
     * encima. Se baja la camara y el punto al que mira con ella, manteniendo la direccion (Running.cs) */
    if (ch.isInsideSubway && !from_pogo) {   /* tras el pogo no hay techo (y al acabar ForceLeaveSubway) */
        /* cada mapa con la regla de su version: en el clasico los colliders "Subway" llegan a 198 (la 1.4 usaba un
         * techo fijo de 72 por eso); en el de la 1.5.2 miden 75 (metro) y 59,5 (techos de estacion y pilares) */
        extern int r_light;
        float maxy = r_light && ch.subwayMaxY > 0 ? ch.subwayMaxY : 72.0f;
        V3 off = v3sub(te, pe);
        if (pe.y > maxy) { pe.y = maxy; te = v3add(pe, off); }
    }
    if (from_pogo) {
        /* tras el pogo (1.13): x y z van ya a su sitio; la altura parte de la que tenia la camara respecto al personaje
         * (asi baja con el mientras cae) y llega a la normal en linea recta. Antes iba desde el sitio fijo donde acabo
         * el salto y el personaje caia por debajo de la camara: parecia que caia encima de algo y luego bajaba */
        float r = pogo_tlen > 0 ? clamp01(from_jet_t / pogo_tlen) : 1.0f;
        cam_pos = v3(pe.x, lerpf(position.y - pogo_cam_dy, pe.y, r), pe.z);
        cam_target = v3(te.x, lerpf(cam_pos.y - pogo_tgt_dy, te.y, r), te.z);
        if (r >= 1) {
            from_jetpack = from_pogo = 0;
            sm_y = position.y; sm_yv = 0;   /* y = new SmoothDampFloat(posicion.y, ySmoothDuration) */
            subway_leave_all();             /* ForceLeaveSubway */
        }
        from_jet_t += dt;
    } else if (from_jetpack) {
        /* tras el pogo: transitionTimeMax, y al tocar suelo la transicion corre speedupTransitionTime veces mas deprisa;
         * tras el jetpack, la de siempre del port */
        float r = clamp01(from_jet_t / (from_pogo ? POGO_LAND_TRANSITION : 2.0f));
        float w = curve_eval(transitionFromJetpackCurve, 3, r);
        cam_pos = v3lerp(from_jet_pos, pe, w);
        cam_target = v3lerp(from_jet_tgt, te, w);
        if (r >= 1) from_jetpack = from_pogo = 0;
        from_jet_t += dt * (from_pogo && cc.grounded ? POGO_LAND_SPEEDUP : 1.0f);
    } else { cam_pos = pe; cam_target = te; }
}

/* Frenado de frente contra algo solido sin que salte el choque: el aviso de choque solo llega al entrar en el
 * collider, y si se entra por un lado (tropiezo lateral, o al terminar de rodar) y luego el personaje queda delante
 * de el, la capsula lo frena y se quedaba corriendo contra el pilar con el inspector detras. Si casi no avanza
 * durante 0.2 s se trata como el choque frontal que es. */
static float blocked_t;

static void blocked_check(float moved, float want, float dt)
{
    /* (tras romperse la tabla el original espera a las particulas y luego quita los obstaculos de delante) */
    int board_crash = mods[MOD_HOVERBOARD].phase == 1;
    if (state != GS_RUNNING || ch.stopColliding || ch.immune || ch.hbt || board_crash || want < 0.05f ||
        moved > want * 0.25f) {
        blocked_t = 0;
        return;
    }
    blocked_t += dt;
    if (blocked_t < 0.2f) return;
    blocked_t = 0;
    dlog("ATASCADO de frente a %d m, carril %d: cuenta como choque", ginfo.meters, ch.trackIndex);
    /* contra que: el collider que se esta tocando (un tren en marcha se para con el personaje, porque su posicion
     * depende de la de el, y los dos se quedaban quietos) */
    ch.lastHitTag = TAG_UNTAGGED;
    for (int j = 0; j < nover_prev; j++)
        for (int k = 0; k < ncols; k++)
            if (cols[k].node == over_prev[j] && !cols[k].trigger && cols[k].layer != 0 &&
                (cols[k].tag == TAG_HITMOVINGTRAIN || ch.lastHitTag == TAG_UNTAGGED)) ch.lastHitTag = cols[k].tag;
    if (ch.lastHitTag == TAG_HITMOVINGTRAIN) hit_by_train_sequence();
    else anim_crossfade(&anim_char, an.hitMid, 0.07f);
    notify_critical_hit();
}

static void running_tick(float dt)
{
    track_lay_chunks(ch.z, track_ahead_distance(), 0);
    scene_current_level_speed = currentLevelSpeed;
    currentSpeed = currentLevelSpeed;
    handle_controls_running();
    apply_gravity(dt);
    float z0 = ch.z;
    move_forward(dt);
    blocked_check(ch.z - z0, currentSpeed * dt, dt);
    follow_camera(dt);
    /* CheckInAirJump */
    if (cc.grounded && ch.inAirJump) { character_jump(); ch.inAirJump = 0; }
    update_meters();
    if (!cc.grounded) ch.runPosition = RP_AIR;
}

/* ---- Jetpack ---- */
static void start_jetpack(int headstart, float hs_dist)
{
    if (state == GS_JETPACK) return;
#if DEVLOG
    unsigned int jt0 = sceKernelGetSystemTimeLow(), jt1, jt2, jt3;
#endif
    jp.headStart = headstart;
    jp.headStartDistance = hs_dist;
    jp.phase = 0;
    change_state(GS_JETPACK);
    ginfo.state = GS_JETPACK;
    /* Jetpack.Begin (parte sincrona) */
    trigger_powerup(headstart ? PT_HEADSTART : PT_JETPACK, PW_JETPACK);
    if (sfx_jetloop >= 0) { snd_stop(h_jetloop); h_jetloop = snd_play(sfx_jetloop, 0.4f, 1.1f, 1); }
    mods_pause_jetpack();
    stumble_set(0);
    set_node_active(n_meshJetpack, 1);
    ch.shadow_on = 0;
    jet18 = anim_find(&anim_char, "Jetpack_forward") >= 0 && anim_find(&anim_char, "Jetpack_forward_2") >= 0 &&
            anim_find(&anim_char, "Jetpack_BarrelRoll_left") >= 0 && anim_find(&anim_char, "Jetpack_changeLane_left") >= 0 &&
            anim_find(&anim_char, "Jetpack_BarrelRoll_right") >= 0 && anim_find(&anim_char, "Jackpack_changeLane_Right") >= 0;
    an.run = jet_run(); an.dodgeLeft = an.run; an.dodgeRight = an.run;
    dlog("JETPACK con las animaciones de la 1.8: %s", jet18 ? "si (giro y cambio de carril)" : "no (jetpack_forward)");
    anim_crossfade(&anim_char, an.run, 0.3f);
#if DEVLOG
    jt1 = sceKernelGetSystemTimeLow();
#endif
    scene_coins_toplevel_clear();   /* Jetpack.Begin de la 1.13: CoinLineManager.ClearTopLevelLines (solo hace algo en Pekin) */
    /* Jetpack de la 1.5+: al despegar dentro de un tunel se rompe el techo y se sale de el (ForceLeaveSubway) */
    if (ch.isInsideSubway) subway_leave_all();
    jp.cam_off0 = v3sub(cam_pos, cc.pos);
    jp.aim0 = CAM_AIM;
    jp.startY = cc.pos.y;
    cc.detect = 0;
    nrt[n_colChar].active = 0;
    jp.speed = headstart ? 1000.0f : currentLevelSpeed * JET_SPEEDUP;
    jp.flyDur = headstart ? jp.headStartDistance / 1000.0f : pw_left[PT_JETPACK];
    float flyDist = jp.speed * jp.flyDur;
    float aheadDist = jp.speed * JET_FLY_AHEAD;
    float jd = aheadDist + flyDist;
    jd = track_lay_jetpack_chunks(ch.z, jd) - JET_STOP_BEFORE_LANDING * normalized_speed();
#if DEVLOG
    jt2 = sceKernelGetSystemTimeLow();
#endif
    float extDur = jd / jp.speed;
    jp.extFly = extDur - JET_FLY_AHEAD;
    flyDist = jp.extFly * jp.speed;
    if (!headstart) {
        /* InAirCoinsManager.Spawn */
        float cd = flyDist - JET_COIN_OFFSET, cz = ch.z + aheadDist + JET_COIN_OFFSET;
        float keys_z[256], keys_x[256]; int nk = 0, tr = 1;
        for (float z = cz; z < cz + cd && nk < 250; z += JET_CHANGE_TRACK_LENGTH + INAIR_STAY) {
            keys_z[nk] = z; keys_x[nk++] = track_get_x(tr);
            keys_z[nk] = z + INAIR_STAY; keys_x[nk++] = track_get_x(tr);
            tr = (int)clampf((float)(tr + rnd_range(-1, 2)), 0, 2);
            keys_z[nk] = z + INAIR_STAY + JET_CHANGE_TRACK_LENGTH; keys_x[nk++] = track_get_x(tr);
        }
        for (float z = cz; z < cz + cd; z += INAIR_COIN_DIST) {
            float x = keys_x[0];
            for (int i = 0; i + 1 < nk; i++) {
                if (z >= keys_z[i] && z <= keys_z[i + 1]) {
                    float t = (z - keys_z[i]) / (keys_z[i + 1] - keys_z[i] + 1e-6f);
                    x = keys_x[i] + (keys_x[i + 1] - keys_x[i]) * smoothstepf(0, 1, t);
                    break;
                }
                if (z > keys_z[i + 1]) x = keys_x[i + 1];
            }
            coin_spawn(v3add(track_pos(x, z), v3(0, JET_FLY_HEIGHT, 0)), -2);
        }
    } else play_ci(&snd_powerup);
    jp.landingZ = ch.z + jd;
    jp.cameraZ = ch.z;
    jp.startTime = game_time;
    currentSpeed = jp.speed;
    jp.cam_pos0 = cam_pos;
    jp.cam_tgt0 = cam_target;
    scene_set_active_recursive(n_jetParticles, 1);
    jp.phase = 1;
#if DEVLOG
    jt3 = sceKernelGetSystemTimeLow();
    dlog("JETPACK inicio %.1f ms: estado, sonido y animacion %.1f | tramos del vuelo %.1f | monedas del aire %.1f",
         (jt3 - jt0) / 1000.0f, (jt1 - jt0) / 1000.0f, (jt2 - jt1) / 1000.0f, (jt3 - jt2) / 1000.0f);
#endif
}

static void jetpack_tick(float dt)
{
    /* HandleControls (solo izquierda/derecha) */
    float dur = JET_CHANGE_TRACK_LENGTH / (currentSpeed > 1 ? currentSpeed : 1);
    if (in_left || in_right) lane_time_flush();
    if (in_left) change_track(-1, dur);
    if (in_right) change_track(1, dur);
    in_left = in_right = in_up = in_down = in_board = 0;
    if (jp.phase == 1) {
        float ratio = (game_time - jp.startTime) / JET_FLY_AHEAD;
        if (ratio >= 1) {
            nrt[n_colChar].active = 1;
            jp.phase = 2;
            jp.startTime = game_time;
        } else {
            V3 off = v3lerp(jp.cam_off0, v3(0, CAM_OFFSET_Y, CAM_OFFSET_Z), smoothstepf(0, 1, ratio));
            float aimv = lerpf(jp.aim0, JET_CAM_AIM, smoothstepf(0, 1, ratio));
            ch.z += jp.speed * dt;
            V3 pivot = v3add(track_pos(ch.x, ch.z), v3(0, jp.startY + (JET_FLY_HEIGHT - jp.startY) * smoothstepf(0, 1, ratio), 0));
            char_set_pos(pivot);
            V3 pe = v3add(v3(track_pos(ch.x, ch.z).x, pivot.y, ch.z), off);
            V3 te = v3add(pivot, v3(0, aimv, 0));
            float w = curve_eval(flyAheadCameraCurve, 3, ratio);
            V3 np = v3lerp(jp.cam_pos0, pe, w), nt = v3lerp(jp.cam_tgt0, te, w);
            np.x = pe.x; nt.x = pe.x;
            cam_pos = np; cam_target = nt;
            update_meters();
            track_lay_chunks(ch.z, track_ahead_distance(), 0);
            return;
        }
    }
    if (jp.phase == 2) {
        float ratio = (game_time - jp.startTime) / jp.extFly;
        if (ratio < 1) {
            ch.z += jp.speed * dt;
            char_set_pos(v3add(track_pos(ch.x, ch.z), v3(0, JET_FLY_HEIGHT, 0)));
            cam_pos = v3add(cc.pos, v3(0, CAM_OFFSET_Y, CAM_OFFSET_Z));
            cam_target = v3add(cc.pos, v3(0, JET_CAM_AIM, 0));
            update_meters();
            track_lay_chunks(ch.z, track_ahead_distance(), 0);
            return;
        }
        /* fin del jetpack */
        cc.detect = 1;
        scene_set_active_recursive(n_jetParticles, 0);
        set_node_active(n_meshJetpack, 0);
        snd_stop(h_jetloop); h_jetloop = -1;
        coins_release_inair();
        mods_resume();
        pw_on[PT_JETPACK] = 0; pw_on[PT_HEADSTART] = 0;
        running_begin();
        ChangeAnimations();
        play_ci(&snd_powerdown);
    }
}

/* ---- pogo saltador (PogoStick.Begin de la 1.13) ----
 * Un salto largo, no una serie de botes: el personaje sube siguiendo pogoJumpCurve hasta POGO_JUMP_HEIGHT mientras
 * avanza POGO_JUMP_DISTANCE, y al llegar vuelve a correr con un empujoncito hacia arriba. Durante el salto solo se
 * puede cambiar de carril (HandleSwipe del original: arriba y abajo no hacen nada, y el salto no se puede cancelar).
 * La malla del pogo va donde la tabla (su CopyTransform copia el nodo hoverBoard) */
static void start_pogo(void)
{
    if (state == GS_POGO) return;
    change_state(GS_POGO);
    ginfo.state = GS_POGO;
    pg.hangtime = 0;
    pg.speed = currentSpeed;              /* a la velocidad de la carrera (el jetpack si acelera, el pogo no) */
    pg.startZ = ch.z;
    pg.endZ = ch.z + POGO_JUMP_DISTANCE;
    pg.startY = cc.pos.y;
    mods_pause_jetpack();                 /* PauseInJetpackMode: los modificadores se pausan igual que con el jetpack */
    stumble_set(0);                       /* si venia tropezando, StopStumble */
    ch.shadow_on = 0;                     /* meshBlobShadow.enabled = false */
    ch.inAirJump = 0;
    ch.verticalSpeed = 0;
    cc.detect = 0;
    nrt[n_colChar].active = 0;            /* detectCollisions = false */
    set_node_active(n_meshPogo, 1);
    /* CharacterRendering.PogostickOnStart: meshPogostick.enabled = true. En la escena su MeshRenderer viene apagado,
     * asi que sin esto el nodo estaba activo pero no se dibujaba (el pogo invisible) */
    if (n_meshPogo >= 0) nrt[n_meshPogo].rend = 1;
    pg.cam_off0 = v3sub(cam_pos, cc.pos);         /* startCameraOffset */
    pg.cam_pos0 = cam_pos;                        /* cameraPositionStart */
    pg.tgt_off0 = v3sub(cam_pos, cam_target);     /* CameraTargetStartOffset */
    pg.smx = pg.smt = cam_pos.x; pg.smxv = 0;   /* new SmoothDampFloat(x): valor y objetivo, la x de la camara */
    scene_coins_toplevel_visible(1);      /* coinLineManager.ToggleLines(true): salen las monedas de arriba */
    /* PogostickCoinsManager.placeRow: por cada paso del salto, una fila de 3 monedas (una por carril) a la altura que
     * marca la curva en ese punto, asi que las monedas dibujan el arco del salto */
    float rowz = POGO_JUMP_DISTANCE / (float)POGO_ROWS;
    for (int i = 0; i < POGO_ROW_END; i++) {
        if (i <= POGO_ROW_START) continue;
        float y = curve_eval(pogoJumpCurve, 3, (float)i / (float)POGO_ROWS) * POGO_JUMP_HEIGHT;
        float z = ch.z + i * rowz;
        for (int tr = 0; tr < 3; tr++)
            coin_spawn(v3add(track_pos(track_get_x(tr), z), v3(0, y, 0)), -2);
    }
    /* PogostickOnStart: pogostickClips.run es {SpinMove, kicking}, uno al azar */
    an.run = rnd_i(2) ? "pogostick_kicking" : "pogostick_SpinMove";
    an.dodgeLeft = "pogostick_changeLane_left"; an.dodgeRight = "pogostick_changeLane_right";
    if (anim_find(&anim_char, an.run) < 0) { an.run = "run"; an.dodgeLeft = an.run; an.dodgeRight = an.run; }
    anim_crossfade(&anim_char, an.run, 0.3f);   /* Animation.CrossFade(nombre): el fundido por defecto de Unity, 0,3 s */
    play_ci(&snd_powerup);
    dlog("POGO inicio: %.0f de salto, %.0f de alto (mapa de Pekin)", (double)POGO_JUMP_DISTANCE, (double)POGO_JUMP_HEIGHT);
}

static void pogo_tick(float dt)
{
    /* HandleSwipe: solo izquierda y derecha */
    float dur = POGO_CHANGE_TRACK_LENGTH / (pg.speed > 1 ? pg.speed : 1);
    if (in_left || in_right) lane_time_flush();
    if (in_left) change_track(-1, dur);
    if (in_right) change_track(1, dur);
    in_left = in_right = in_up = in_down = in_board = 0;
    ch.z += pg.speed * dt;
    float np = (ch.z - pg.startZ) / POGO_JUMP_DISTANCE;
    V3 pivot = v3add(track_pos(ch.x, ch.z), v3(0, curve_eval(pogoJumpCurve, 3, np) * POGO_JUMP_HEIGHT, 0));
    /* fadeInPosition: el arranque sube desde donde estaba, para que no salte de golpe */
    if (np <= POGO_FADE_IN) pivot.y = lerpf(pg.startY, pivot.y, np / POGO_FADE_IN);
    if (np > POGO_HANGTIME && !pg.hangtime) {
        pg.hangtime = 1;                  /* NotifyHangtime: la animacion del aire */
        /* pogostickClips.hangtime es {front_flip1, flying, front_flip1}: dos de cada tres, voltereta */
        const char *h = rnd_i(3) == 1 ? "pogostick_Hangtime_flying" : "pogostick_Hangtime_front_flip1";
        if (anim_find(&anim_char, h) >= 0) anim_crossfade(&anim_char, h, 0.2f);
    }
    char_set_pos(pivot);
    /* camara: sigue la x del personaje a 3/4 suavizada, y pasa del sitio de la carrera al del salto */
    /* smoothCameraX.Update() y DESPUES Target = x * 0.75: se mueve hacia el objetivo del fotograma anterior */
    pg.smx = smoothdamp(pg.smx, pg.smt, &pg.smxv, POGO_CAM_SMOOTH_X, dt);
    pg.smt = cc.pos.x * POGO_CAM_X_FACTOR;
    float warped = curve_eval(pogoCameraCurve, 4, np);
    V3 off = v3lerp(pg.cam_off0, v3(0, POGO_CAM_OFF_Y, POGO_CAM_OFF_Z), smoothstepf(0, 1, np));
    V3 cend = v3add(v3(pg.smx, pivot.y, ch.z), off);
    V3 cnew = v3(pg.smx, lerpf(pg.cam_pos0.y, cend.y, warped), cend.z);
    V3 tnew = v3lerp(v3sub(cnew, pg.tgt_off0), v3add(cc.pos, v3(0, POGO_CAM_AIM, 0)),
                     curve_eval(pogoAimFollowCurve, 3, np));
    tnew.x = pg.smx;
    cam_pos = cnew; cam_target = tnew;
    update_meters();
    track_lay_chunks(ch.z, track_ahead_distance(), 0);
    if (ch.z < pg.endZ) return;
    /* fin del salto: a correr con el empujon final (CalculateJumpVerticalSpeed(finalJumpSpeed)) */
    pg.hangtime = 0;
    cc.detect = 1;
    /* las monedas altas que ha ensenado se quedan (el original no llama nunca a ToggleLines(false)): se puede caer en el
     * techo de un tunel y cogerlas. Las lineas que se coloquen despues ya salen escondidas */
    set_node_active(n_meshPogo, 0);
    if (n_meshPogo >= 0) nrt[n_meshPogo].rend = 0;   /* PogostickOnStop: meshPogostick.enabled = false */
    coins_release_inair();
    mods_resume();
    running_begin();
    ch.verticalSpeed = jump_vs(POGO_FINAL_JUMP);
    /* PogostickOnStop: con la tabla, OnSwitchToHoverboard; si no, OnSwitchToRunning (o zapatillas) y OnHangtime en el
     * acto, porque cae desde 160. ChangeAnimations solo cambia de animacion con los pies en el suelo: sin esto seguia la
     * del pogo durante la caida, con el pogo ya escondido, y parecia agarrado a algo invisible */
    ChangeAnimations();
    anim_crossfade(&anim_char, mods[MOD_HOVERBOARD].active ? an.run : an.hangtime, 0.2f);
    play_ci(&snd_powerdown);
    dlog("POGO fin a %d m", ginfo.meters);
}

/* ---- muerte ---- */
static void notify_critical_hit(void)
{
    if (state != GS_RUNNING && state != GS_JETPACK) return;
#ifdef AT_GOD
    return;   /* prueba automatica: invencible para recorrer tramos dificiles */
#endif
    dlog("CHOQUE contra %s en el carril %d a %d m (velocidad %.0f)%s", ch.lastHitTag == TAG_HITTRAIN ? "tren" :
         ch.lastHitTag == TAG_HITMOVINGTRAIN ? "tren en marcha" : ch.lastHitTag == TAG_HITBARRIER ? "barrera" : "obstaculo",
         ch.trackIndex, ginfo.meters, (double)currentSpeed, mods[MOD_HOVERBOARD].active ? " - salva la tabla" : "");
    play_ci(&snd_die);
    if (ch.lastHitTag == TAG_HITTRAIN) missions_did(M_CRASHTRAINS, 1);
    else if (ch.lastHitTag == TAG_HITBARRIER) missions_did(M_CRASHBARRIERS, 1);
    else if (ch.lastHitTag == TAG_HITMOVINGTRAIN) { missions_did(M_DIETOTRAIN, 1); missions_did(M_CRASHTRAINS, 1); }
    if (state == GS_RUNNING) { camera_shake(); game_die(); }
}

static int stumble_pending; static float stumble_pending_t;

static void stumble_death_check(void)
{
    /* Game.OnStumble: si ya estaba tropezado y hay estado -> StumbleDeathSequence */
    if (ch.stumble && (state == GS_RUNNING || state == GS_JETPACK)) {
        stumble_pending = 1;
        stumble_pending_t = game_time + 0.2f;
    }
}

static void back_to_checkpoint(void);

static void game_die(void)
{
    if (mods[MOD_HOVERBOARD].active) {
        guard_mute();
        guard_reset_catch_up();
        ch.stumble = 0;
        guard_restart(0);
        /* guard_restart borraba la orden de esconderse de guard_reset_catch_up: si la tabla se rompia mientras el
         * inspector perseguia, se quedaba visible al fondo para siempre. Se va y se esconde como tras un tropiezo */
        if (gu.showing) { gu.hide_pending = 1; gu.hide_at = game_time + GUARD_RESET * 2.0f; }
        mods[MOD_HOVERBOARD].stop = STOP_STOP;
        pw_on[PT_HOVERBOARD] = 0; pw_left[PT_HOVERBOARD] = 0;
        return;
    }
    if (track_running_tutorial && track_last_checkpoint(ch.z) >= 0) { back_to_checkpoint(); return; }
    clear_powerups();
    die_pos = cc.pos;   /* para Save Me: donde estaba antes de que el tren o la caida lo movieran */
    isDead = 1;
    missions_did(M_TIMEDEATH, (int)(game_time - start_time));
    moving_autopilot(ch.z);
    if (gu.showing) {
        if (anim_is_playing(&anim_char, "death_movingTrain")) guard_hit_by_train();
        else guard_catch_player(ch.x - track_get_x(ch.trackIndex) + 20.0f * 0);
    }
    gu.enabled = 0;
    stumble_pending = 0;
    change_state(GS_DIEFALL);
    ginfo.state = GS_DIEFALL;
}


/* texturas de la pantalla de fin (y de la ventana de Save Me) que se leen en segundo plano mientras cae el personaje */
static const char *const fin_tex[] = {"ui_settings", "ui_key", "ui_bg", "ui_notebook", "ui_mbox_bg", "ui_boxes"};
/* ...y fuera de la memoria cuando ya no hacen falta: al revivir con Save Me (no se llega a la pantalla de fin) y al
 * empezar otra carrera. Antes se quedaban: +0,39 MB el resto de la carrera tras revivir (en el devlog de 14,9 a 15,2
 * MB) y la siguiente carrera empezaba con ellas. Si vuelven a hacer falta se leen otra vez en segundo plano, sin tiron.
 * La llave no: pesa 2 KB y la usa el contador de llaves */
/* las de los menus que no se dibujan en la carrera (se vuelven a leer al volver a ellos, son pequenas) y la textura
 * normal del personaje si lleva un traje que la cambia (257 KB): en el devlog de Miami la RAM pasaba de 14.4 a 15.2 MB
 * por quedarse cargadas la normal de Jake con su traje puesto y las de la tienda, personajes y tablas */
static const char *const menu_tex[] = {"ui_booster_shop", "ui_sel_fill", "ui_sel_char", "ui_sel_skin", "ui_chars",
                                       "ui_boards", "ui_celeb_bg", "ui_celeb_stripe"};
static void run_tex_trim(void)
{
    for (int i = 0; i < (int)(sizeof(menu_tex) / sizeof(menu_tex[0])); i++) r_tex_unload(data_tex_find(menu_tex[i]));
    int c = ginfo.character;
    if (!char_base_used(c, outfit_view(c))) r_tex_unload(char_tex(c));
}
static void fin_tex_release(void)
{
    for (int i = 0; i < (int)(sizeof(fin_tex) / sizeof(fin_tex[0])); i++)
        if (strcmp(fin_tex[i], "ui_key")) r_tex_unload(data_tex_find(fin_tex[i]));
}

/* Revive.ReviveNow + Game.Revive de la 1.9: fuera los obstaculos de delante (250 por la velocidad), el inspector se
 * reinicia lejos y escondido, sin power-ups, y el personaje sale de un salto (altura 15) */
static int sfx_revive = -2;
float game_saveme_left(void) { return saveme_t0 < 0 ? -1.0f : 3.0f - (game_time - saveme_t0); }
/* Revive.ReviveNow de la 1.11: la nube de colores y PlayReviveSound al pulsar; espera WaitForParticlesDelay (0,144 s
 * en la escena) y entonces quita los obstaculos y revive. Antes todo pasaba a la vez y el sonido iba 0,144 s tarde
 * respecto al salto */
static void saveme_revive_start(void)
{
    keys -= saveme_cost;
    if (keys < 0) keys = 0;
    missions_did(M_SPENDKEYS, saveme_cost);   /* SaveMeButton de la 1.10 */
    fx_board_crash();   /* Revive.reviveParticle: la misma nube de colores que al romperse la tabla */
    dlog("SAVE ME: revive por %d llave%s (quedan %d) a %d m", saveme_cost, saveme_cost > 1 ? "s" : "", keys, ginfo.meters);
    saveme_cost *= 2;   /* SaveMeManager.IncrementNumberOfUsedKeys */
    saveme_t0 = -1;
    if (sfx_revive == -2) sfx_revive = sfx_find("deat mystery combo");   /* AudioStateLoop.reviveSound de la 1.9 */
    /* reviveVolume 1 en la escena; el clip entero (3,8 s, los ultimos 0,4 por debajo de -54 dB los quita extract.py) */
    if (sfx_ready(sfx_revive)) snd_play(sfx_revive, 1.0f, 1.0f, 0);
    else play_ci(&snd_powerup);
    /* PlayReviveSound: revivePauseTime 0,5 y reviveFadeUpTime 3 (1.11), y sube a menuMusicVolume (0,25) */
    music_dip(0.5f, 3.0f, 1, 0.25f);
    revive_t0 = game_time;
}
static void saveme_revive(void)
{
    revive_t0 = -1;
    track_remove_obstacles(ch.z + 250.0f * normalized_speed());
    /* Character.HandleRevive: StopAllCoroutines. Tras chocar con un tren en marcha el atropello (hbt) seguia
     * moviendo al personaje cada fotograma: se quedaba clavado bajo el suelo, invisible, y la camara quieta. Se para
     * y vuelve a su carril donde murio */
    stop_all_char_coroutines();
    char_set_pos(v3(track_get_x(ch.trackIndex), die_pos.y < 0 ? 0 : die_pos.y, die_pos.z));
    ch.x = track_get_x(ch.trackIndex); ch.z = die_pos.z;
    /* Game.Revive */
    guard_mute();
    guard_reset_catch_up();
    stumble_set(0);
    guard_restart(0);
    /* el inspector y el perro a su sitio: la captura (CatchPlayer) los acerca a la posicion del personaje y aqui se
     * quedaban alli, asi que en el siguiente tropiezo salian DELANTE de el. En el original su posicion se recalcula en
     * cada fotograma desde enemiesStartPos; aqui solo se ponia al empezar la carrera (guard_play_intro) */
    if (n_guard >= 0) { nrt[n_guard].lpos = enemy_start[0]; nrt[n_guard].lrot = qident(); }
    if (n_dog >= 0) { nrt[n_dog].lpos = enemy_start[1]; nrt[n_dog].lrot = qident(); }
    fin_tex_release();   /* no se llega a la pantalla de fin: sus texturas fuera */
    mods_stop_no_ending();
    clear_powerups();
    gu.catching = 0; gu.hit_train = 0;
    gu.enabled = 1;
    guard_show(0);   /* FollowingGuard.HandleReviveJump: escondidos hasta el siguiente tropiezo */
    isDead = 0;
    nrt[n_colChar].active = 1;
    cc.detect = 1;
    in_left = in_right = in_up = in_down = in_board = 0;
    change_state(GS_RUNNING);
    ginfo.state = GS_RUNNING;
    /* OnReviveJump: salto alto */
    ch.jumping = 1; ch.falling = 0; ch.rolling = 0;
    ch.verticalSpeed = jump_vs(15.0f);
    /* fuera las animaciones de la muerte: "caught" / "caught2" (atrapado por el inspector) van en su capa (4) y nadie
     * las apagaba, asi que seguian encima de la de correr con peso 1: tras revivir corria con la postura de atrapado.
     * Y el esqueleto a su postura de reposo (la de "caught" lo deja girado) */
    anim_stop_all(&anim_char);
    skeleton_rest(n_avatar);
    SetRunAnim();
    anim_play(&anim_char, an.jump);
    anim_crossfade_queued(&anim_char, an.run, 0.1f);
    game_save_bg();
}

static void die_tick(float dt)
{
    if (state == GS_DIEFALL) {
        if (!cc.grounded) { move_with_gravity(dt); return; }
        change_state(GS_DIE);
        return;
    }
    if (state == GS_DIE) {
        float e = game_time - state_time;
        if (e < 0.5f) return;
        if (revive_t0 >= 0) {   /* ReviveNow: esperando WaitForParticlesDelay */
            if (game_time - revive_t0 >= 0.144f) saveme_revive();
            return;
        }
        if (game_saveme_on() && !saveme_done) {
            /* Game.DieSequence de la 1.9: a los 0,5 s la ventana de Save Me (SaveMePopup), 3 s con el reloj. X revive si
             * hay llaves; O o el tiempo, fin de partida */
            if (saveme_t0 < 0) { saveme_t0 = game_time; in_up = 0; }
            /* el sonido de revivir (3 s, 146 KB) no esta siempre en la RAM: se lee mientras la ventana esta abierta, y
             * solo si hay llaves para revivir (sin ellas no va a sonar) */
            if (sfx_revive == -2) sfx_revive = sfx_find("deat mystery combo");
            if (keys >= saveme_cost) sfx_ready(sfx_revive);
            if (in_up) {
                in_up = 0;
                if (keys >= saveme_cost) { saveme_done = 0; saveme_revive_start(); return; }
                /* sin llaves suficientes el original abria la compra de llaves; aqui solo se avisa */
                snd_play(sfx_find("Hr_stumble_side"), 0.5f, 1.2f, 0);
                char b[40];
                snprintf(b, sizeof(b), TR("Tienes %d de %d", "You have %d of %d"), keys, saveme_cost);
                hud_slide(TR("Faltan llaves", "Not enough Keys"), b);
            }
            if (game_time - saveme_t0 < 3.2f && !ginfo.saveme_skip) return;
            saveme_done = 1;
            saveme_t0 = -1;
            ginfo.saveme_skip = 0;
        } else {
            if (e < 2.0f && !in_up) return;
        }
        in_up = 0;
        /* fin de la partida: puntuacion final = puntos + monedas*2*multiplicador */
        lane_time_flush();
        missions_run_end();
        ginfo.final_score = score + coins_run * 2 * missions_multiplier();
        ginfo.total_coins += coins_run;
        ginfo.gameover_coins = coins_run;
        ginfo.gameover_score0 = score;
        ginfo.gameover_t = ginfo.time;
        ginfo.reward[0] = 0;
        /* GameOverScreen de la 1.10: superar el record y acabar con las monedas justas */
        int new_record = ginfo.final_score > ginfo.highscore;
        if (ginfo.final_score > ginfo.highscore) missions_did(M_BEATHIGHSCORE, 1);
        missions_did(M_EXACTCOINS, coins_run);
        if (ginfo.final_score > ginfo.highscore) ginfo.highscore = ginfo.final_score;
        hb_run_completed();
        game_save_bg();   /* en segundo plano (todos los mapas) */
        change_state(GS_GAMEOVER);
        ginfo.state = GS_GAMEOVER;
        /* de pie en el fin de partida, como en la 1.5.2, sin los objetos de los power-ups de la carrera (el iman se
         * le quedaba en la mano) */
        set_node_active(n_meshMagnet, 0);
        set_node_active(n_meshSneakers, 0);
        set_node_active(n_meshJetpack, 0);
        set_node_active(n_meshHoverboard, 0);
        /* si se salta la escena del inspector (X a partir de 0,5 s, como el original) antes de que acabe (0,88 s), su
         * corrutina seguia y volvia a poner "caught" encima de la pose: de espaldas y sacudiendose en la libreta */
        gu.catching = 0; gu.hit_train = 0;
        char_pose(ginfo.character);
        /* 1.12: la celebracion del record (no en el clasico de la 1.0, que se queda como era). RewardManager.
         * PutNewHighScoreLast: va la ultima, despues de abrir las cajas de la carrera */
        brag_pend = 0;
        if (new_record && !classic_10()) {
            if (ginfo.boxes_pending > 0 || ginfo.sboxes_pending > 0) brag_pend = ginfo.final_score;
            else brag_open(ginfo.final_score);
        }
    }
}

/* ------------------------------------------------------------ tutorial (TutorialEvent.cs, Game.BackToCheckPoint) */
static float tut_arrow_t0, tut_arrow_time, tut_arrow_dir;

static void tut_message(const char *txt)
{
    ginfo.message = txt;
    ginfo.message_t = game_time;
}

/* el nodo con la malla de la flecha del tutorial (material tutorial_arrow), o -1 */
static int tut_arrow_find(void)
{
    static int found = -2;
    if (found != -2) return found;
    found = -1;
    for (int n = 0; n < gd.nnodes && found < 0; n++) {
        const uint32_t *m = node_comp(n, C_MESH, NULL);
        if (m && m[3] < (uint32_t)gd.nmats && !strcmp(gd.mats[m[3]].name, "tutorial_arrow")) found = n;
    }
    dlog("Flecha del tutorial: nodo %d", found);
    return found;
}

/* TutorialEvent.OnTriggerExit: textos del original con los botones de la PSP */
static void tutorial_event(const uint32_t *t)
{
#ifdef AUTOTEST
    dlog("TUTORIAL evento texto%d flecha%d (nodo %d) dir %.0f fin%d a %d m", t[0], t[2], (int)t[3], u2f(t[4]), t[6], ginfo.meters);
#endif
    if (t[0]) {
        const char *txt = (int)t[1] >= 0 ? gd.strings[t[1]] : "";
        if (strstr(txt, "GO")) tut_message(TR("¡Genial! ¡Ahora a correr!", "You rock! Now GO!"));
        else if (strstr(txt, "Hoverboard")) tut_message(TR(B_SQUARE " o " B_TRIANGLE " tabla", B_SQUARE " or " B_TRIANGLE " Hoverboard"));
        else if (strstr(txt, "Fresh")) tut_message(TR("¡Buenos movimientos!", "Fresh Moves!"));
        else tut_message(txt);
    }
    if (t[2]) {
        /* ShowArrow: la flecha 3D delante de la camara, y el boton de la PSP debajo. En el mundo de la 1.5.2 el evento
         * no trae enlazada la flecha (-1): se busca en la escena por su material, y el texto sale aunque no la haya */
        n_tut_arrow = (int)t[3] >= 0 ? (int)t[3] : tut_arrow_find();
        tut_arrow_dir = u2f(t[4]);
        tut_arrow_time = u2f(t[5]) > 0.05f ? u2f(t[5]) : 1.0f;
        tut_arrow_t0 = game_time;
        tut_arrow_on = 1;
        /* direccion de la flecha: 0 arriba, 180 abajo, 90 izquierda, -90 derecha */
        if (fabsf(tut_arrow_dir) > 135.0f) tut_message(TR("ABAJO o " B_CIRCLE " rodar", "DOWN or " B_CIRCLE " roll"));
        else if (tut_arrow_dir > 45.0f) tut_message(TR("IZQUIERDA: cambiar de vía", "LEFT: change lane"));
        else if (tut_arrow_dir < -45.0f) tut_message(TR("DERECHA: cambiar de vía", "RIGHT: change lane"));
        else tut_message(TR("ARRIBA o " B_CROSS " saltar", "UP or " B_CROSS " jump"));
    }
    if (t[7]) tut_board_ok = 1;
    if (t[6]) {
        /* endTutorial: a partir de aqui, carrera normal; no se vuelve a ver */
        track_running_tutorial = 0;
        track_tutorial = 0;
        tutorial_completed = 1;
        game_save_bg();   /* en mitad de la carrera: en segundo plano (si no, tiron de ~50 ms) */
        dlog("TUTORIAL completado");
    }
}

/* la flecha del tutorial: hija de la camara, a 20 unidades, girada segun la direccion y desplazandose por ella */
static void tutorial_draw_arrow(void)
{
    if (!tut_arrow_on || n_tut_arrow < 0) return;
    float t = (game_time - tut_arrow_t0) / tut_arrow_time;
    if (t >= 1.0f) { tut_arrow_on = 0; return; }
    Q4 r = qeuler(0, 0, tut_arrow_dir);
    V3 up = qrot(r, v3(0, 1, 0));
    V3 pos = v3add(v3(0, 0, 20), v3scale(up, -5.0f + 10.0f * t));
    M34 cw, local;
    m34_inverse(&cw, &r_view);
    /* el shader de particulas del original no descarta caras: se gira 180 grados en Y para que el plano mire a la camara
     * (la flecha es simetrica, asi que el giro no cambia su direccion) */
    m34_trs(&local, pos, qmul(r, qeuler(0, 180, 0)), nrt[n_tut_arrow].lscl);
    m34_mul(&nrt[n_tut_arrow].world, &cw, &local);
    int was_active = nrt[n_tut_arrow].active, was_rend = nrt[n_tut_arrow].rend;
    nrt[n_tut_arrow].active = 1;
    nrt[n_tut_arrow].rend = 1;
    scene_draw_subtree(n_tut_arrow);
    nrt[n_tut_arrow].active = was_active;
    nrt[n_tut_arrow].rend = was_rend;
}

/* Character.SetBackToCheckPoint: tras 0.7 s, 1 s de vuelta suave al ultimo punto de control, en la via central */
static struct { int phase; float t0, x0, z0, x1, z1; } cpk;

static void back_to_checkpoint(void)
{
    dlog("TUTORIAL vuelta al punto de control desde %d m", ginfo.meters);
    change_state(GS_CHECKPOINT);
    cpk.phase = 0;
    stumble_pending = 0;
    stumble_set(0);
}

static void checkpoint_tick(float dt)
{
    if (cpk.phase == 0) {
        if (game_time - state_time < 0.7f) { follow_camera(dt); return; }
        cpk.phase = 1;
        cpk.t0 = game_time;
        cpk.x0 = ch.x; cpk.z0 = ch.z;
        cpk.z1 = track_last_checkpoint(ch.z);
        ch.trackIndex = ch.trackIndexTarget = 1;
        ch.trackIndexPosition = 1;
        ch.trackMovement = ch.trackMovementNext = 0;
        ch.tc = 0;
        cpk.x1 = track_get_x(1);
        ch.immune = 1;
        ch.stopColliding = 1;
        anim_crossfade(&anim_char, an.run, 1.0f);
    }
    float t = clamp01(game_time - cpk.t0), s = t * t * (3.0f - 2.0f * t);
    ch.x = lerpf(cpk.x0, cpk.x1, s);
    ch.z = lerpf(cpk.z0, cpk.z1, s);
    V3 p = track_pos(ch.x, ch.z);
    char_set_pos(v3(p.x, cc.pos.y, p.z));
    follow_camera(dt);
    if (t >= 1.0f) {
        ch.immune = 0;
        ch.stopColliding = 0;
        anim_play(&anim_char, an.run);
        change_state(GS_RUNNING);
        ginfo.state = GS_RUNNING;
    }
}

/* ------------------------------------------------------------ inicializacion */
static int find(const char *path)
{
    int n = node_find_path(-1, path);
    return n;
}

static int n_avatars = -1;            /* Character Model/avatar_prefab/avatars: un modelo por personaje */
static void char_show_model(int i);
static void outfit_apply_tex(int i);
static int outfit_replaces(int i);
int game_char_replaces(int i);
static void outfits_load(void);
static void zombie_init(int slick_node);
static void char_check_selected(void);

void game_init(void)
{
    sounds_init();
    scene_jump_length = jump_length;
    n_character = find("Character");
    n_charModel = find("Character/Character Model");
    n_avatar = find("Character/Character Model/avatar_prefab");
    n_colChar = find("Character/Collider Character");
    n_colMagnet = find("Character/Collider Coin Magnet");
    n_colSneakers = find("Character/Collider Super Sneakers");
    n_shadow = find("Character/Character Model/shadowPlane_blob");
    n_spine = find("Character/Character Model/avatar_prefab/gSkeleton_game/jRoot/jLowerSpine");
    n_shoulder = node_find_path(n_spine, "jShoulder_R");
    n_jroot = find("Character/Character Model/avatar_prefab/gSkeleton_game/jRoot");
    n_sprayCan = node_find_path(n_shoulder, "jElbow_R/jHand_R/sprayCan");
    n_meshMagnet = node_find_path(n_shoulder, "jElbow_R/jHand_R/magnetBooster");
    n_meshJetpack = node_find_path(n_spine, "sprayCanBooster");
    n_meshHoverboard = find("Character/Character Model/avatar_prefab/powerups/hoverBoard");
    n_meshSneakers = find("Character/Character Model/avatar_prefab/powerups/jumpBooster");
    /* la 1.13: el pogo va donde la tabla (su CopyTransform copia el nodo hoverBoard), asi que se dibuja ahi */
    n_meshPogo = find("Character/Character Model/avatar_prefab/powerups/pogostick");
    n_enemies = find("Enemies");
    n_guard = find("Enemies/guard_prefab");
    n_dog = find("Enemies/dog_prefab");
    n_camRig = find("cameraRig_startGame");
    n_mainCam = find("cameraRig_startGame/Main Camera");
    n_sky = find("cameraRig_startGame/Main Camera/Sky");
    n_intro_env = find("Level/Intro/Intro_environment");
    n_efx = find("EFX");
    n_jetParticles = find("EFX/Jetpack");
    n_ssRing = find("EFX/superSneakersRing");
    fx_load();
    n_cloud[0] = find("EFX/Jetpack/jetpackCloud_L");
    n_cloud[1] = find("EFX/Jetpack/jetpackCloud_R");
    n_cloud_tgt[0] = node_find_path(n_spine, "sprayCanBooster/jetpackCloud_posL");
    n_cloud_tgt[1] = node_find_path(n_spine, "sprayCanBooster/jetpackCloud_posR");
    for (int i = 0; i < 2; i++) {
        if (n_cloud[i] < 0) continue;
        cloud_rot0[i] = nrt[n_cloud[i]].lrot;
        int pl = gd.nodes[n_cloud[i]].first_child;
        const uint32_t *m = pl >= 0 ? node_comp(pl, C_MESH, NULL) : NULL;
        if (m) cloud_mat[i] = (int)m[3];
    }
    if (n_jetParticles >= 0) scene_set_active_recursive(n_jetParticles, 0);
    if (n_guard >= 0) enemy_start[0] = nrt[n_guard].lpos;
    if (n_dog >= 0) enemy_start[1] = nrt[n_dog].lpos;
    /* monedas: prefab "coin" */
    int coinroot = node_find_root("coin");
    if (coinroot >= 0) {
        int piv = node_find_child(coinroot, "pivot");
        coin_mesh_node = piv >= 0 ? node_find_child(piv, "coin") : -1;
        int glow = piv >= 0 ? node_find_child(piv, "Glow") : -1;
        coin_glow_node = glow >= 0 ? gd.nodes[glow].first_child : -1;
    }
    /* CharacterController y capsula de colision */
    const uint32_t *c = node_comp(n_character, C_CHARCTRL, NULL);
    memset(&cc, 0, sizeof(cc));
    cc.height = c ? u2f(c[0]) : 9.0f; cc.radius = c ? u2f(c[1]) : 2.0f; cc.slope = c ? u2f(c[2]) : 70.0f;
    cc.step = c ? u2f(c[3]) : 5.0f; cc.skin = c ? u2f(c[4]) : 0.2f;
    cc.center = c ? v3(u2f(c[5]), u2f(c[6]), u2f(c[7])) : v3(0, 4.5f, 0);
    cc.enabled = 1; cc.detect = 1;
    cc_center0 = cc.center; cc_height0 = cc.height;
    const uint32_t *cap = node_comp(n_colChar, C_CAPSULE, NULL);
    col_center0 = cap ? v3(u2f(cap[2]), u2f(cap[3]), u2f(cap[4])) : v3(0, 5.5f, 1);
    col_radius = cap ? u2f(cap[5]) : 3.0f;
    col_height0 = cap ? u2f(cap[6]) : 10.0f;
    col_center = col_center0; col_height = col_height0;
    /* animadores */
    anim_init(&anim_char, n_avatar);
    n_avatars = node_find_child(n_avatar, "avatars");
    zombie_init(n_avatars >= 0 ? node_find_child(n_avatars, "slick") : -1);
    if (data_boards_load() > 0) {
        /* partidas de antes: la de regalo contaba como tuya sin reclamarla; si estaba elegida, se queda */
        if (board_sel >= 0 && board_sel < gd_nboards && gd_boards[board_sel].unlock == BOARD_FREE) board_owned |= 1 << board_sel;
        /* HouseKeeper.UnlockFlamingoBoard de la 1.12: con los datos de la 1.12 (trae Rose, de Paris) la Flamingo de Miami
         * es de todos, sin aviso, como el original */
        for (int i = 0; i < gd_nboards && i < 32; i++)
            if (gd_boards[i].unlock == BOARD_SEASON_PARIS) {
                for (int k = 0; k < gd_nboards && k < 32; k++)
                    if (!strcmp(gd_boards[k].name, "Flamingo") && !(board_owned >> k & 1)) {
                        board_owned |= 1 << k;
                        dlog("TABLA Flamingo de regalo (1.12)");
                    }
                break;
            }
#ifdef AT_BOARDSEL
        board_sel = AT_BOARDSEL;   /* prueba: esta tabla elegida (p. ej. 11, Daredevil de la 1.7) */
#endif
        if (!board_has(board_sel)) board_sel = board_default();
        board_apply(board_sel);
        dlog("Tablas: %d, %d a la venta (elegida %s)", gd_nboards, board_count(), gd_boards[board_sel].name);
    }
    outfits_load();
    char_check_selected();
    char_show_model(ginfo.character);   /* game_load ya ha leido el personaje elegido */
    anim_init(&anim_guard, n_guard);
    anim_init(&anim_dog, n_dog);
    anim_init(&anim_cam, n_camRig);
    AnimState *s;
    if ((s = anim_get(&anim_char, "caught"))) { s->layer = 4; s->enabled = 0; }
    if ((s = anim_get(&anim_char, "caught2"))) { s->layer = 4; s->enabled = 0; }
    anim_add_mixing(&anim_char, "stumbleCornerLeft", n_spine);
    anim_add_mixing(&anim_char, "stumbleCornerRight", n_spine);
    if ((s = anim_get(&anim_char, "stumbleCornerLeft"))) { s->layer = 2; s->weight = 1; }
    if ((s = anim_get(&anim_char, "stumbleCornerRight"))) { s->layer = 2; s->weight = 1; }
    anim_add_mixing(&anim_char, "hold_magnet", n_shoulder);
    if ((s = anim_get(&anim_char, "hold_magnet"))) { s->layer = 3; s->weight = 0.9f; s->enabled = 0; }
    for (int i = 0; i < NKFA; i++) {
        kfa_ev_index[i] = -1;
        int st = anim_find(&anim_char, kfa[i].clip);
        if (st < 0) continue;
        float rate = gd.clips[anim_char.st[st].clip].sample_rate;
        if (rate <= 0) rate = 30;
        kfa_ev_index[i] = anim_char.nev;
        anim_add_event(&anim_char, kfa[i].clip, kfa[i].frame / rate);
    }
    anim_char.on_event = char_anim_event;
    kfa_ready = 1;
    if (board_applied_full) board_add_sounds();   /* la tabla elegida ya se puso: sus sonidos detras de los fijos */
    anim_add_event(&anim_guard, "catch", 0);
    anim_add_event(&anim_guard, "catch2", 0);
    anim_guard.on_event = guard_anim_event;
    anim_add_event(&anim_cam, "startPan", 0);
    anim_cam.on_event = cam_anim_event;
    track_init();
    track_tutorial = !tutorial_completed;
    track_restart();
    character_restart();
    game_top_menu();
    music_play("Hr_music_newFunky", 1);
    music_set_volume(0.25f);
}

/* ------------------------------------------------------------ personajes (CharacterModels.cs, PlayerInfo.cs) */
/* fichas por tipo (CharacterModels.TokenType); a los de monedas se les "dan" sus fichas al comprarlos, como en
 * PlayerInfo: un personaje esta desbloqueado cuando sus fichas llegan al precio */
enum { TK_JAKE, TK_TRICKY, TK_FRESH, TK_SPIKE, TK_YUTANI, TK_FRANK, TK_FRIZZY, TK_KING, TK_LUCY, TK_NINJA, TK_COUNT };
typedef struct {
    const char *model, *name; int unlock, token, price; const char *tok_es, *tok_en, *tok_sprite;
    int event;                     /* solo se compra en temporada: 1 Halloween, 2 Navidad */
    const char *mesh14, *tex14;    /* personajes de la 1.4: malla (chars14.bin) y textura (hw_tex.bin) */
} CharDef;
/* el indice es el que se guarda en save.dat: los nuevos van siempre al final */
static const CharDef chars[] = {
    {"slick", "Jake", UL_FREE, TK_JAKE, 0, "", "", NULL},
    {"tricky", "Tricky", UL_TOKENS, TK_TRICKY, 3, "Gorra de Tricky", "Tricky's Hat", "trophy_tricky_token"},
    {"fresh", "Fresh", UL_TOKENS, TK_FRESH, 50, "Radio de Fresh", "Fresh's Stereo", "trophy_fresh_token"},
    {"spike", "Spike", UL_TOKENS, TK_SPIKE, 200, "Guitarra de Spike", "Spike's Guitar", "trophy_spike_token"},
    {"yutani", "Yutani", UL_TOKENS, TK_YUTANI, 500, "OVNI de Yutani", "Yutani's UFO", "trophy_yutani_token"},
    {"lucy", "Lucy", UL_COINS, TK_LUCY, 7000, "", "", NULL},
    {"ninja", "Ninja", UL_COINS, TK_NINJA, 20000, "", "", NULL},
    {"frank", "Frank", UL_COINS, TK_FRANK, 40000, "", "", NULL},
    {"king", "King", UL_COINS, TK_KING, 80000, "", "", NULL},
    {"frizzy", "Frizzy", UL_COINS, TK_FRIZZY, 150000, "", "", NULL},
    /* 1.4 (Characters.cs). Se dibujan con el nodo de Jake (mismo esqueleto) cambiando la malla y la textura */
    {"slick", "Zombie Jake", UL_COINS, TK_JAKE, 95000, "", "", NULL, 1, "halloweenJake", "avatar_zombieJake"},
    {"slick", "Tagbot", UL_COINS, TK_JAKE, 12000, "", "", NULL, 0, "tag", "avatar_tag"},
    {"slick", "Tasha", UL_COINS, TK_JAKE, 30000, "", "", NULL, 0, "tasha", "avatar_tasha"},
    {"slick", "Zoe", UL_COINS, TK_JAKE, 120000, "", "", NULL, 0, "zoe", "avatar_zoe"},
    {"slick", "Brody", UL_COINS, TK_JAKE, 350000, "", "", NULL, 0, "brody", "avatar_brody"},
    {"slick", "Prince K", UL_COINS, TK_JAKE, 980000, "", "", NULL, 0, "princek", "avatar_princek"},
    /* 1.5.2: Elf Tricky, solo en Navidad (event 2); comprado se queda */
    {"slick", "Elf Tricky", UL_COINS, TK_JAKE, 95000, "", "", NULL, 2, "xmasTricky", "avatar_trickyXmas"},
    /* 1.6: Tony, "New York Special" (event 3, temporada de Nueva York); comprado se queda */
    {"slick", "Tony", UL_COINS, TK_JAKE, 95000, "", "", NULL, 3, "tony", "avatar_tony"},
    /* 1.7: Carmen, "Rio Special" (event 4, temporada de Rio); comprada se queda */
    {"slick", "Carmen", UL_COINS, TK_JAKE, 95000, "", "", NULL, 4, "carmen", "avatar_carmen"},
    /* 1.8: Roberto, "Rome Special" (event 5, temporada de Roma); comprado se queda */
    {"slick", "Roberto", UL_COINS, TK_JAKE, 95000, "", "", NULL, 5, "roberto", "avatar_roberto"},
    /* 1.9: Kim, "Sydney Special" (event 6, temporada de Sidney); comprada se queda */
    {"slick", "Kim", UL_COINS, TK_JAKE, 95000, "", "", NULL, 6, "kim", "avatar_kim"},
    /* 1.10: Harumi, "Tokyo Special" (event 7, temporada de Tokio); comprada se queda */
    {"slick", "Harumi", UL_COINS, TK_JAKE, 95000, "", "", NULL, 7, "harumi", "avatar_harumi"},
    /* 1.11: Nick, "Miami Special" (event 8, temporada de Miami); comprado se queda */
    {"slick", "Nick", UL_COINS, TK_JAKE, 95000, "", "", NULL, 8, "nick", "avatar_nick"},
    /* 1.12: Coco, la mimo, "Paris Special" (event 9, temporada de Paris); comprada se queda. Su malla es chloe */
    {"slick", "Coco", UL_COINS, TK_JAKE, 95000, "", "", NULL, 9, "chloe", "avatar_chloe"},
    /* 1.13: MonkeyKing, "Beijing Special" (event 10, temporada de Pekin); comprado se queda */
    {"slick", "MonkeyKing", UL_COINS, TK_JAKE, 95000, "", "", NULL, 10, "monkeyKing", "avatar_monkeyking"},
};
#define NCHARS ((int)(sizeof(chars) / sizeof(chars[0])))
#define CH_ZOMBIE 10
#define CH_FIRST14 10
/* orden de la lista: Jake, los de fichas y los de monedas por precio; Zombie Jake al final */
static const int char_order[] = {0, 1, 2, 3, 4, 5, 11, 6, 12, 7, 8, 13, 9, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 10};
_Static_assert(sizeof(char_order) / sizeof(char_order[0]) == sizeof(chars) / sizeof(chars[0]), "char_order: todos los personajes");
static int char_tokens[TK_COUNT];
static int owned14;                  /* bit (i - CH_FIRST14): personaje de la 1.4 comprado (Zombie Jake se queda) */

static uint32_t *slick_skin;
static int n_slick_node = -1, slick_mesh = -1, slick_mat = -1;
static int ext_mesh[NCHARS], ext_mat[NCHARS];
static int char_tex(int i);

static int is14(int i) { return chars[i].mesh14 != NULL; }
static int ext_ready(int i) { return slick_skin && ext_mesh[i] >= 0 && ext_mat[i] >= 0; }
static int owned_14(int i) { return owned14 >> (i - CH_FIRST14) & 1; }
#define CH_TONY 17
#define CH_CARMEN 18
static int tony_ready(void) { return CH_TONY < NCHARS && ext_ready(CH_TONY); }
static int carmen_ready(void) { return CH_CARMEN < NCHARS && ext_ready(CH_CARMEN); }
#define CH_ROBERTO 19
static int roberto_ready(void) { return CH_ROBERTO < NCHARS && ext_ready(CH_ROBERTO); }
#define CH_KIM 20
static int kim_ready(void) { return CH_KIM < NCHARS && ext_ready(CH_KIM); }
#define CH_HARUMI 21
static int harumi_ready(void) { return CH_HARUMI < NCHARS && ext_ready(CH_HARUMI); }
#define CH_NICK 22
static int nick_ready(void) { return CH_NICK < NCHARS && ext_ready(CH_NICK); }
#define CH_COCO 23
static int coco_ready(void) { return CH_COCO < NCHARS && ext_ready(CH_COCO); }
#define CH_MONKEYKING 24
static int monkeyking_ready(void) { return CH_MONKEYKING < NCHARS && ext_ready(CH_MONKEYKING); }

/* sin el APK que los trae no salen; los de temporada (Zombie Jake, Elf Tricky, Tony) solo en sus fechas, en
 * cualquier mapa, o si ya son tuyos: si no se compran desaparecen hasta la temporada siguiente */
static int char_available(int i)
{
    if (!is14(i)) return 1;
    if (!ext_ready(i)) return 0;
    if (!chars[i].event || owned_14(i)) return 1;
    switch (chars[i].event) {
    case 1: return halloween_season();
    case 2: return xmas_season();
    case 3: return ny_season();
    case 4: return rio_season();
    case 5: return rome_season();
    case 6: return sydney_season();
    case 7: return tokyo_season();
    case 8: return miami_season();
    case 9: return paris_season();
    case 10: return beijing_season();
    }
    return 0;
}

static int ch_unlocked(int i)
{
    if (is14(i)) return owned_14(i) && ext_ready(i);
    return chars[i].unlock == UL_FREE || char_tokens[chars[i].token] >= chars[i].price;
}

/* filas de la pantalla de personajes -> indice del personaje */
static int char_rows[NCHARS], char_nrows;
static void char_rows_build(void)
{
    char_nrows = 0;
    for (int k = 0; k < (int)(sizeof(char_order) / sizeof(char_order[0])); k++)
        if (char_order[k] < NCHARS && char_available(char_order[k])) char_rows[char_nrows++] = char_order[k];
}
static int char_id(int row) { char_rows_build(); return row >= 0 && row < char_nrows ? char_rows[row] : 0; }
int game_char_id(int row) { return char_id(row); }
static int char_row(int id) { char_rows_build(); for (int r = 0; r < char_nrows; r++) if (char_rows[r] == id) return r; return 0; }

int char_count(void) { char_rows_build(); return char_nrows; }
const char *char_name(int row) { return chars[char_id(row)].name; }
int char_unlock_type(int row) { return chars[char_id(row)].unlock; }
int char_price(int row) { return chars[char_id(row)].price; }
int char_is_event(int row) { return chars[char_id(row)].event; }
int char_is_selected(int row) { return char_id(row) == ginfo.character; }
int char_have(int row)
{
    int i = char_id(row);
    if (is14(i)) return owned_14(i) ? chars[i].price : 0;
    return char_tokens[chars[i].token];
}
int char_unlocked(int row) { return ch_unlocked(char_id(row)); }
const char *char_token_name(int row) { return TR(chars[char_id(row)].tok_es, chars[char_id(row)].tok_en); }
const char *char_token_sprite(int row) { return chars[char_id(row)].tok_sprite; }

/* CharacterModel.ChangeCharacterModel: todos los modelos comparten el esqueleto; se ve solo el elegido.
 * En el menu todos pintan con el spray (Game.StageMenuSequence lo activa sea quien sea); en la pantalla de
 * personajes del original solo lo llevaba Jake, pero alli el modelo no pintaba: aqui es la misma animacion del
 * menu, asi que sin spray parecia que pintaba con la mano.
 * Memoria: solo quedan cargadas la malla y la textura del que se ve y las del elegido */
static int char_shown = -1;   /* personaje cuyo modelo se esta viendo */
static void outfits_trim_tex(int shown);
static int char_base_used(int i, int th);
static int outfit_view(int i);
static int outfit_shows(int i, int sel);
static void char_show_model(int i)
{
    if (i < 0 || i >= NCHARS) i = 0;
    char_shown = i;
    if (n_avatars >= 0)
        for (int c = gd.nodes[n_avatars].first_child; c >= 0; c = gd.nodes[c].next_sibling)
            nrt[c].rend = !strcmp(gd.strings[gd.nodes[c].name], chars[i].model);
    if (n_avatars >= 0 && game_char_replaces(i))   /* Tricky: su nodo no se dibuja; va su cuerpo de la 1.11 */
        for (int c = gd.nodes[n_avatars].first_child; c >= 0; c = gd.nodes[c].next_sibling)
            if (!strcmp(gd.strings[gd.nodes[c].name], chars[i].model)) nrt[c].rend = 0;
    if (slick_skin) {
        int e = is14(i) && ext_ready(i) && data_mesh_acquire(ext_mesh[i]) == 0;
        slick_skin[0] = (uint32_t)(e ? ext_mesh[i] : slick_mesh);
        slick_skin[3] = (uint32_t)(e ? ext_mat[i] : slick_mat);
    }
    int sel = ginfo.character;
    /* la textura normal solo si se dibuja: con un traje que la cambia (Jake) o con su cuerpo de la 1.11 (Tricky) no.
     * Antes se quedaba en la memoria aunque llevara traje: 257 KB de mas en toda la carrera */
    int th = outfit_view(i);
    if (!outfit_shows(i, th)) th = 0;
    int keep1 = char_base_used(i, th) ? char_tex(i) : -1;
    int keep2 = char_base_used(sel, outfit_view(sel)) ? char_tex(sel) : -1;
    for (int c = 0; c < NCHARS; c++) {
        int t = char_tex(c);
        if (t >= 0 && t != keep1 && t != keep2) r_tex_unload(t);
        if (is14(c) && ext_ready(c) && c != i && c != sel) {
            r_wait_idle();   /* el GE dibuja directamente de la malla: que no la este usando */
            data_mesh_release(ext_mesh[c]);
        }
    }
    outfit_apply_tex(i);   /* 1.11: si el personaje lleva un traje, su textura */
    outfits_trim_tex(i);   /* y fuera de la memoria las de los trajes que no se ven */
}

/* ------------------------------------------------------------ trajes de la 1.11 (CharacterCustomization)
 * cada traje cambia la textura del personaje (tenida al extraer) y su accesorio. Si el aspecto normal del personaje
 * ya lleva un accesorio aparte (el gorro y las gafas de Tricky), se dibuja su CUERPO de la 1.11 (sin esos accesorios)
 * y encima el accesorio que toca: asi el traje militar cambia el gorro por el casco y quita las gafas, como el
 * original. Si no (Jake), solo cambia la textura y anade su accesorio. Aparecen al jugar en la temporada de Miami
 * (como las tablas de cada actualizacion) y se quedan; se compran con llaves */
typedef struct { int replace; char base_mesh[32], base_tex[32], def_acc[32], def_tex[32];
                 int base_idx, base_mat, dacc_idx, dacc_mat; } OutfitChar;
static OutfitChar ochar[NCHARS];
typedef struct { uint8_t ci, ti, has_acc; int price; char btex[32], amesh[32], atex[32];
                 int mat, amesh_idx, amat, bodymat; } Outfit;
static Outfit outfits[16];
static int noutfits;
static int char_theme_owned[NCHARS];   /* bit t: traje t comprado */
static int char_theme_sel[NCHARS];     /* 0 normal, t+1 el traje t puesto */
static int theme_hi;                   /* en la pantalla de personajes: el traje que se esta mirando */
static int theme_shown;                /* ...y el que lleva el modelo: cambia cuando sus texturas ya estan leidas (como
                                        * el resto de personajes en el carrusel; antes se leian de golpe al pasar) */
static int theme_for = -1;             /* de que personaje es theme_shown: al salir de la pantalla con otro personaje
                                        * mirado (R a Tablas), Jake se quedaba con el "sin traje" de ese otro en el cuerpo
                                        * (y con las gafas del suyo, que van por char_theme_sel) */
static int theme_mode;                 /* 1: dentro del selector de trajes (X para entrar, O para salir) */
static const char *const OUTFIT_JOINTS[18] = {
    "jRoot", "jLeg_L", "jKnee_L", "jFoot_L", "jToes_L", "jLeg_R", "jKnee_R", "jFoot_R", "jToes_R",
    "jLowerSpine", "jShoulder_R", "jElbow_R", "jHand_R", "jShoulder_L", "jElbow_L", "jHand_L", "jHead", "jAfro_3"};
static int outfit_joint[18];

static int node_find_desc(int root, const char *name)
{
    if (root < 0) return -1;
    if (!strcmp(gd.strings[gd.nodes[root].name], name)) return root;
    for (int c = gd.nodes[root].first_child; c >= 0; c = gd.nodes[c].next_sibling) {
        int r = node_find_desc(c, name);
        if (r >= 0) return r;
    }
    return -1;
}
static void rd32s(FILE *f, char *out) { if (fread(out, 1, 32, f) != 32) out[0] = 0; out[31] = 0; }
static void outfits_load(void)
{
    for (int i = 0; i < 18; i++) outfit_joint[i] = node_find_desc(n_jroot, OUTFIT_JOINTS[i]);
    for (int i = 0; i < NCHARS; i++) ochar[i].base_idx = ochar[i].base_mat = ochar[i].dacc_idx = ochar[i].dacc_mat = -2;
    FILE *f = fopen("data/outfits.bin", "rb");
    if (!f) return;
    char magic[4];
    uint32_t nc = 0, nr = 0;
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "SSO2", 4) || fread(&nc, 4, 1, f) != 1) { fclose(f); return; }
    for (uint32_t i = 0; i < nc; i++) {
        uint8_t ci, rep, p1, p2;
        char bm[32], bt[32], da[32], dt[32];
        if (fread(&ci, 1, 1, f) != 1 || fread(&rep, 1, 1, f) != 1 || fread(&p1, 1, 1, f) != 1 || fread(&p2, 1, 1, f) != 1) break;
        rd32s(f, bm); rd32s(f, bt); rd32s(f, da); rd32s(f, dt);
        if (ci < NCHARS) {
            OutfitChar *o = &ochar[ci];
            o->replace = rep;
            memcpy(o->base_mesh, bm, 32); memcpy(o->base_tex, bt, 32); memcpy(o->def_acc, da, 32); memcpy(o->def_tex, dt, 32);
        }
    }
    if (fread(&nr, 4, 1, f) == 1)
        for (uint32_t i = 0; i < nr && noutfits < 16; i++) {
            uint8_t ci, ti, ha, pad;
            uint32_t price;
            if (fread(&ci, 1, 1, f) != 1 || fread(&ti, 1, 1, f) != 1 || fread(&ha, 1, 1, f) != 1 ||
                fread(&pad, 1, 1, f) != 1 || fread(&price, 4, 1, f) != 1) break;
            Outfit *o = &outfits[noutfits++];
            o->ci = ci; o->ti = ti; o->has_acc = ha; o->price = (int)price;
            rd32s(f, o->btex); rd32s(f, o->amesh); rd32s(f, o->atex);
            o->mat = o->amesh_idx = o->amat = o->bodymat = -2;
        }
    fclose(f);
    dlog("Trajes de la 1.11: %d personajes, %d trajes", (int)nc, noutfits);
}
static int outfit_find(int ci, int sel)   /* sel: 0 normal, t+1 traje t */
{
    if (sel <= 0) return -1;
    for (int i = 0; i < noutfits; i++) if (outfits[i].ci == ci && outfits[i].ti == sel - 1) return i;
    return -1;
}
/* nombre de cada traje (CharacterThemes de la 1.11: *_THEME_TITLE) */
static const char *outfit_name(int oi)
{
    /* CharacterThemes de la 1.11, la 1.12 y la 1.13 (*_THEME_TITLE): {personaje, {es, en} de cada traje} */
    static const struct { int ci; const char *t[2][2]; } nm[] = {
        {0,  {{"Traje Oscuro", "Dark Outfit"},       {"Traje Estrella", "Star Outfit"}}},   /* Jake */
        {1,  {{"Traje Camuflaje", "Camo Outfit"},    {"Traje Corazón", "Heart Outfit"}}},   /* Tricky */
        {11, {{"Traje Espacial", "Space Outfit"},    {"Traje Juguete", "Toy Outfit"}}},     /* Tagbot (1.12) */
        {3,  {{"Traje Rock", "Rock Outfit"},         {"Traje Punk", "Punk Outfit"}}},       /* Spike (1.12) */
        {2,  {{"Traje Baloncesto", "Basket Outfit"}, {"Traje Elegante", "Smooth Outfit"}}}, /* Fresh (1.13) */
    };
    if (oi < 0 || oi >= noutfits) return "";
    int ci = outfits[oi].ci, ti = outfits[oi].ti;
    for (int k = 0; k < (int)(sizeof(nm) / sizeof(nm[0])); k++)
        if (nm[k].ci == ci && ti >= 0 && ti < 2) return TR(nm[k].t[ti][0], nm[k].t[ti][1]);
    return ci >= 0 && ci < NCHARS ? chars[ci].name : "";
}
/* los trajes de cada actualizacion. Los de una version los trae tambien cualquier version posterior, asi que basta con
 * haber jugado la temporada de esa o de una mas nueva: los de Jake y Tricky (1.11) salen jugando Miami (bit 7), Paris
 * (bit 9) o Pekin (bit 11), aunque se hayan saltado las anteriores; los de Spike y Tagbot (1.12), jugando Paris o
 * Pekin; los de Fresh (1.13), jugando Pekin. Una version futura que los traiga anade su bit a las tres mascaras.
 * Las tablas no: las de temporada solo salen en su fecha (o regaladas, como la de Paris) */
#define OUTFITS_JT_BITS (1 << 7 | 1 << 9 | 1 << 11)
#define OUTFITS_112_BITS (1 << 9 | 1 << 11)
#define OUTFITS_113_BITS (1 << 11)   /* 1.13: los trajes de Fresh (Basket y Smooth) */
/* Jake y Tricky son de la 1.11, Fresh de la 1.13 y los demas (Spike, Tagbot) de la 1.12 */
static int outfit_ci_avail(int ci)
{
    int bits = ci <= 1 ? OUTFITS_JT_BITS : ci == 2 ? OUTFITS_113_BITS : OUTFITS_112_BITS;
    return (updates_reached & bits) != 0;
}
int char_theme_count(int ci)
{
    if (!outfit_ci_avail(ci)) return 0;
    int n = 0;
    for (int i = 0; i < noutfits; i++) if (outfits[i].ci == ci) n++;
    return n;
}
/* como las tablas de cada actualizacion: aparecen la primera vez que se juega en la temporada de Miami (su fecha) y
 * desde ahi se quedan en todos los mapas. Bit propio (7): el 6 tambien lo encienden las tablas de la 1.11 vistas o
 * compradas, y los trajes salian sin haber llegado a la fecha */
int outfits_avail(void) { return (updates_reached & (OUTFITS_JT_BITS | OUTFITS_112_BITS | OUTFITS_113_BITS)) != 0; }
/* PlayerInfo.isAnyCharacterWithFreeTheme (1.11): queda un traje gratis sin reclamar. Los gratis NO se dan solos: el
 * boton ME lleva la pegatina FREE GIFT (GiftBradCharacters) y en la pantalla de personajes se reclaman con X */
int game_free_outfit(void)
{
    if (!outfits_avail()) return 0;
    for (int k = 0; k < noutfits; k++)
        if (outfits[k].price == 0 && outfits[k].ci < NCHARS && outfit_ci_avail(outfits[k].ci) &&
            !(char_theme_owned[outfits[k].ci] >> outfits[k].ti & 1))
            return 1;
    return 0;
}
static int outfit_view(int i)
{
    if (state == GS_CHARS && i == char_shown && theme_for == i) return theme_shown;
    return char_theme_sel[i];
}
static int outfit_owned(int i, int sel) { return sel > 0 && (char_theme_owned[i] >> (sel - 1) & 1); }
static int outfit_shows(int i, int sel)   /* si se ve ese traje: comprado, o mirandolo en el menu */
{
    return sel == 0 || outfit_owned(i, sel) || (state == GS_CHARS && i == char_shown);
}
/* CharacterStickerManager de la 1.12 (pegatinas de personajes y trajes) */
static int theme_seen[NCHARS];   /* bit t-1: traje t mirado en el selector (PlayerInfo.ThemeSeen) */
static int coco_seen;            /* Coco ya visto en el carrusel (MarkCharacterAsSeen; el personaje nuevo de la 1.12) */
/* ShouldShowStickersForCharacterThemes: no a un jugador recien empezado (el original pide haber visto el aviso de las
 * tablas, el de Facebook y el de la primera mision; aqui, el de las tablas) */
static int sticker_flow(void) { return hb_shown; }
/* visto: mirado en el selector o ya comprado (partidas de antes de las pegatinas) */
static int theme_is_seen(int ci, int t) { return ((theme_seen[ci] | char_theme_owned[ci]) >> (t - 1)) & 1; }
/* isNewInThisUpdate: Spike y Tagbot de la 1.12, y Fresh de la 1.13 */
static int outfit_is_new(int oi) { int ci = outfits[oi].ci; return ci == 2 || ci == 3 || ci == 11; }
/* burbuja del boton del traje t (1..) del personaje ci en el selector (UICharacterThemeShifter.SetupButton):
 * 1 NUEVO (de pago, nuevo en la 1.12 y sin mirar), 2 REGALO (gratis y sin reclamar), 0 ninguna */
int game_theme_bubble(int ci, int t)
{
    int oi = outfit_find(ci, t);
    if (oi < 0 || !outfit_ci_avail(ci)) return 0;
    if (!theme_is_seen(ci, t) && sticker_flow() && outfit_is_new(oi) && outfits[oi].price != 0) return 1;
    if (!outfit_owned(ci, t) && outfits[oi].price == 0) return 2;
    return 0;
}
/* CharactersNotificationHelper (getNumberOfNewCharactersOrThemes): el numero del boton de personajes. Coco sin ver (si
 * esta disponible) y los trajes nuevos sin mirar */
int game_chars_new_count(void)
{
    int n = 0;
    if (CH_COCO < NCHARS && char_available(CH_COCO) && !coco_seen && !ch_unlocked(CH_COCO)) n++;
    if (!sticker_flow()) return n;
    for (int k = 0; k < noutfits; k++) {
        int ci = outfits[k].ci;
        if (ci < NCHARS && outfit_ci_avail(ci) && outfit_is_new(k) && !theme_is_seen(ci, outfits[k].ti + 1)) n++;
    }
    return n;
}
static void theme_mark_seen(int ci, int t)
{
    if (ci < 0 || ci >= NCHARS || t <= 0 || (theme_seen[ci] >> (t - 1) & 1)) return;
    theme_seen[ci] |= 1 << (t - 1);
    game_save_bg();
}
static void char_mark_seen(int ci)
{
    if (ci != CH_COCO || coco_seen) return;
    coco_seen = 1;
    game_save_bg();
}
/* GiftBreadHoverboards (1.12): queda una tabla de regalo sin reclamar */
int game_free_board(void)
{
    for (int i = 0; i < gd_nboards && i < 32; i++)
        if (board_is_gift(i) && !(board_owned >> i & 1) && board_avail(i)) return 1;
    return 0;
}
static uint32_t *char_skin_comp(int i)
{
    if (i == 0) return slick_skin;   /* Jake usa el nodo slick */
    if (n_avatars < 0) return NULL;
    for (int c = gd.nodes[n_avatars].first_child; c >= 0; c = gd.nodes[c].next_sibling)
        if (!strcmp(gd.strings[gd.nodes[c].name], chars[i].model)) return (uint32_t *)node_comp(c, C_SKIN, NULL);
    return NULL;
}
/* un material clonado del de la piel (slick) con una textura dada; se guarda en *cache */
static int outfit_mat(int *cache, const char *tex)
{
    if (*cache == -2) {
        int t = tex[0] ? data_tex_find(tex) : -1;
        *cache = (t >= 0 && slick_mat >= 0) ? data_mat_clone(gd.mats[slick_mat].name, t) : (slick_mat >= 0 ? slick_mat : -1);
    }
    return *cache;
}
/* dibuja una malla con los huesos del personaje (como el cuerpo) */
static void outfit_draw_mesh(int mesh, int mat)
{
    if (mesh < 0 || data_mesh_acquire(mesh) != 0) return;
    Mesh *me = &gd.meshes[mesh];
    M34 bones[18];
    for (int k = 0; k < 18; k++) {
        int j = outfit_joint[k] >= 0 ? outfit_joint[k] : n_avatar;
        if (k < me->nbind) m34_mul(&bones[k], &nrt[j].world, &me->bind[k]);
        else bones[k] = nrt[j].world;
    }
    r_draw_skinned(mesh, bones, 18, &mat, 1);
}
/* para los personajes que se dibujan con su cuerpo de la 1.11 (Tricky): oculta el nodo normal */
static int outfit_replaces(int i) { return i >= 0 && i < NCHARS && ochar[i].replace && noutfits >= 0 && ochar[i].base_mesh[0]; }
/* pone la textura del traje al personaje que anade accesorio sobre su cuerpo de siempre (Jake) */
static void outfit_apply_tex(int i)
{
    if (outfit_replaces(i)) return;
    int sel = outfit_view(i);
    int oi = outfit_find(i, sel);
    if (oi < 0 || !outfit_shows(i, sel)) return;
    Outfit *o = &outfits[oi];
    uint32_t *sk = char_skin_comp(i);
    if (!sk) return;
    if (o->mat == -2) {
        int t = data_tex_find(o->btex);
        o->mat = (t >= 0 && (int)sk[3] < gd.nmats) ? data_mat_clone(gd.mats[sk[3]].name, t) : -1;
    }
    if (o->mat >= 0) sk[3] = (uint32_t)o->mat;
}
/* si el personaje i con el traje th se dibuja con su textura de siempre (no: Tricky con su cuerpo de la 1.11, o un traje
 * que trae su propia textura del cuerpo) */
static int char_base_used(int i, int th)
{
    if (i < 0 || i >= NCHARS || outfit_replaces(i)) return 0;
    int oi = outfit_find(i, th);
    return !(oi >= 0 && outfits[oi].btex[0]);
}
/* texturas de trajes que hacen falta para dibujar al personaje ci con el traje th (2 como mucho) */
static int outfit_tex_names(int ci, int th, const char **out)
{
    int n = 0;
    if (ci < 0 || ci >= NCHARS) return 0;
    int oi = outfit_find(ci, th);
    if (oi >= 0) { out[n++] = outfits[oi].btex; if (outfits[oi].has_acc) out[n++] = outfits[oi].atex; }
    else if (outfit_replaces(ci)) { out[n++] = ochar[ci].base_tex; out[n++] = ochar[ci].def_tex; }
    return n;
}
/* como char_show_model con las de los personajes: fuera de la memoria (257 KB cada una) las texturas de trajes que
 * no lleva ni el que se ve ni el elegido. Antes se quedaban todas: la memoria subia ~300 KB por traje mirado */
static void outfits_trim_tex(int shown)
{
    if (noutfits <= 0) return;
    const char *keep[4] = {0};
    int nk = outfit_tex_names(shown, outfit_view(shown), keep);
    if (ginfo.character != shown) nk += outfit_tex_names(ginfo.character, char_theme_sel[ginfo.character], keep + nk);
    const char *all[40];
    int na = 0;
    for (int k = 0; k < noutfits && na < 36; k++) { all[na++] = outfits[k].btex; all[na++] = outfits[k].atex; }
    for (int ci = 0; ci < NCHARS && na < 40; ci++)
        if (ochar[ci].base_tex[0]) { all[na++] = ochar[ci].base_tex; all[na++] = ochar[ci].def_tex; }
    for (int a = 0; a < na; a++) {
        if (!all[a] || !all[a][0]) continue;
        int kept = 0;
        for (int k = 0; k < nk && !kept; k++) kept = keep[k] && !strcmp(keep[k], all[a]);
        if (kept) continue;
        int t = data_tex_find(all[a]);
#ifdef AUTOTEST
        if (t >= 0 && gd.tex[t].loaded) dlog("TRAJES fuera de la memoria: %s", all[a]);
#endif
        r_tex_unload(t);   /* si no esta cargada no hace nada */
    }
}
/* dibuja el cuerpo de la 1.11 (si procede) y el accesorio del traje puesto, con los huesos del personaje */
void outfit_draw_accessory(void)
{
    int i = char_shown;
    if (i < 0 || game_unlock_board()) return;   /* la pagina de una tabla: solo la tabla */
    int sel = outfit_view(i);
    if (!outfit_shows(i, sel)) sel = 0;
    OutfitChar *oc = &ochar[i];
    int oi = outfit_find(i, sel);
    if (oc->replace && oc->base_mesh[0]) {
        /* Tricky: su cuerpo de la 1.11, con la textura del traje puesto (un material por traje) o la normal */
        if (oc->base_idx == -2) oc->base_idx = data_mesh_find(oc->base_mesh);
        int bmat = (oi >= 0 && outfits[oi].btex[0]) ? outfit_mat(&outfits[oi].bodymat, outfits[oi].btex)
                                                     : outfit_mat(&oc->base_mat, oc->base_tex);
        outfit_draw_mesh(oc->base_idx, bmat);
    }
    /* el accesorio: el del traje si lo lleva, o el normal del personaje (gorro/gafas de Tricky) */
    if (oi >= 0 && outfits[oi].has_acc) {
        Outfit *o = &outfits[oi];
        if (o->amesh_idx == -2) { o->amesh_idx = data_mesh_find(o->amesh); o->amat = -2; }
        outfit_draw_mesh(o->amesh_idx, outfit_mat(&o->amat, o->atex[0] ? o->atex : o->btex));
    } else if (oc->replace && oc->def_acc[0]) {
        if (oc->dacc_idx == -2) oc->dacc_idx = data_mesh_find(oc->def_acc);
        outfit_draw_mesh(oc->dacc_idx, outfit_mat(&oc->dacc_mat, oc->def_tex));
    }
}
/* UICharacterThemeShifter: ver el traje siguiente (flecha abajo) en la pantalla de personajes */
void char_theme_shift(int dir)
{
    int i = char_shown;
    if (i < 0 || !outfits_avail() || char_theme_count(i) == 0) return;
    int n = 1 + char_theme_count(i);
    theme_hi = ((theme_hi + dir) % n + n) % n;   /* solo previsualiza (cuando sus texturas esten); la X aplica */
    theme_mark_seen(i, theme_hi);                 /* SelectTheme -> PlayerInfo.ThemeSeen */
}
/* X sobre un traje sin comprar: lo compra con llaves (SendBuyThemeRequest) */
int char_theme_buy(void)
{
    int i = char_shown;
    int sel = theme_hi, oi = outfit_find(i, sel);
    if (oi < 0 || outfit_owned(i, sel)) return 0;
    if (!ch_unlocked(i)) {   /* "UNLOCK TRICKY FIRST": hay que tener el personaje */
        snd_play(sfx_find("Hr_stumble_side"), 0.5f, 1.2f, 0);
        hud_slide(TR("Desbloquea el personaje primero", "Unlock the character first"), chars[i].name);
        return 1;
    }
    int price = outfits[oi].price;
    if (keys < price) {
        snd_play(sfx_find("Hr_stumble_side"), 0.5f, 1.2f, 0);
        char b[40];
        snprintf(b, sizeof(b), TR("Tienes %d de %d", "You have %d of %d"), keys, price);
        hud_slide(TR("Faltan llaves", "Not enough Keys"), b);
        return 1;
    }
    keys -= price;
    char_theme_owned[i] |= 1 << (sel - 1);
    char_theme_sel[i] = sel;
    snd_play(sfx_find("Hr_gui_cash"), 0.8f, 1.0f, 0);
    celeb_queue(i, sel);   /* la pagina de celebracion al volver a la pantalla de personajes */
    char_show_model(i);
    game_save_bg();   /* en el menu: en segundo plano (si no, tiron de 50-100 ms) */
    return 1;
}
int game_theme_hi(void) { return theme_hi; }
const char *game_theme_name(int ci, int th) { int oi = outfit_find(ci, th); return oi >= 0 ? outfit_name(oi) : chars[ci].name; }
int game_theme_mode(void) { return theme_mode; }
int game_theme_sel(int i) { return (i >= 0 && i < NCHARS) ? char_theme_sel[i] : 0; }
int game_theme_owned(int i, int t) { return (i >= 0 && i < NCHARS) ? (char_theme_owned[i] >> t & 1) : 0; }
int game_theme_price(int i, int t) { int oi = outfit_find(i, t + 1); return oi >= 0 ? outfits[oi].price : 0; }
int game_char_replaces(int i) { return outfit_replaces(i); }

/* nombre del personaje en CharacterModelPreviewFactory de la 1.4 (su pose y su miniatura del carrusel) */
static const char *char_key(int i) { return !is14(i) ? chars[i].model : i == CH_ZOMBIE ? "zombiejake" : chars[i].mesh14; }
const char *char_thumb(int row) { return char_key(char_id(row)); }

/* pantalla de personajes de la 1.4: cada uno de pie en el primer fotograma de su animacion de reposo (anim.bin
 * lleva 1 fotograma por personaje, ~1 KB) en vez de pintar el tren; i < 0 vuelve a la del menu. Sin el APK de la
 * 1.4 no hay poses y se queda la de pintar */
#ifndef CHARS_TURN
#define CHARS_TURN 200.0f     /* de cara a la camara y un poco girado hacia el centro, como en la 1.4 */
#endif
/* el esqueleto a su postura de reposo (la de world.bin): la pose solo pone los huesos que lleva, y los demas se quedaban
 * como los dejo la ultima animacion (al atraparte el inspector, "caught" gira el esqueleto y salia de espaldas) */
static void skeleton_rest(int n)
{
    for (int c = gd.nodes[n].first_child; c >= 0; c = gd.nodes[c].next_sibling) {
        const NodeFile *f = &gd.nodes[c];
        nrt[c].lpos = v3(f->pos[0], f->pos[1], f->pos[2]);
        nrt[c].lrot = q4(f->rot[0], f->rot[1], f->rot[2], f->rot[3]);
        nrt[c].lscl = v3(f->scl[0], f->scl[1], f->scl[2]);
        skeleton_rest(c);
    }
}

static void char_pose(int i)
{
    char nm[32];
    if (i >= 0) {
        /* anim.bin trae una pose por personaje, pero el Animator solo tiene un estado para todas */
        static int pose_state = -2;
        if (pose_state == -2) {
            pose_state = -1;
            for (int s = 0; s < anim_char.nstates; s++)
                if (!strncmp(gd.clips[anim_char.st[s].clip].name, "pose_", 5)) pose_state = s;
        }
        snprintf(nm, sizeof(nm), "pose_%s", char_key(i));
        int ci = -1;
        for (int c = 0; c < gd.nclips && pose_state >= 0; c++) if (!strcmp(gd.clips[c].name, nm)) { ci = c; break; }
        if (ci >= 0 && anim_set_clip(&anim_char, pose_state, ci) == 0) {
            /* "caught" (atrapado por el inspector) va en otra capa: seguia sonando encima de la pose y le giraba */
            anim_stop_all(&anim_char);
            skeleton_rest(n_avatar);
            anim_play(&anim_char, nm);
            nrt[n_sprayCan].rend = 0;
            nrt[n_avatar].lrot = qeuler(0, CHARS_TURN, 0);   /* en el menu mira al tren: aqui, a la camara */
            char_posing = 1;
            return;
        }
    }
    if (char_posing) {
        anim_play(&anim_char, "idlePaint");
        nrt[n_sprayCan].rend = 1;
        nrt[n_avatar].lrot = qident();
        char_posing = 0;
    }
}

/* --- pagina de celebracion (1.11): al conseguir un personaje o un traje por PRIMERA vez sale una pagina aparte (como
 * la del premio de las cajas) con el fondo de colores, el personaje corriendo y su nombre. Se pone en cola donde se
 * consigue (puede ser en una caja misteriosa) y sale al entrar en la pantalla de personajes. Los trajes de regalo
 * cuentan la primera vez que se tienen. Lo celebrado se guarda, asi que no se repite */
static int celeb_pend_char = -1, celeb_pend_theme;   /* lo que falta por celebrar (-1: nada) */
_Static_assert(NCHARS < 63, "el personaje pendiente se guarda en 6 bits (63 = ninguno)");
static int celeb_theme_done[NCHARS];                 /* trajes ya celebrados de cada personaje */
static float celeb_page_t0 = -1;                     /* game_time al abrir la pagina (-1: cerrada) */
static int celeb_pend_board = -1;                    /* tabla por celebrar (-1: nada) */
static int celeb_kind;                               /* pagina abierta: 0 personaje o traje, 1 tabla */
static void board_preview(int row);
int game_unlock_show(void) { return celeb_page_t0 >= 0; }
float game_unlock_time(void) { return celeb_page_t0 < 0 ? 0 : game_time - celeb_page_t0; }
int game_unlock_char(void) { return celeb_pend_char; }
int game_unlock_theme(void) { return celeb_pend_theme; }
int game_unlock_board(void) { return celeb_page_t0 >= 0 && celeb_kind == 1; }
const char *game_unlock_name(void)
{
    if (celeb_kind == 1) return celeb_pend_board >= 0 && celeb_pend_board < gd_nboards ? gd_boards[celeb_pend_board].name : "";
    if (celeb_pend_char < 0 || celeb_pend_char >= NCHARS) return "";
    if (celeb_pend_theme <= 0) return chars[celeb_pend_char].name;
    int oi = outfit_find(celeb_pend_char, celeb_pend_theme);
    return oi >= 0 ? outfit_name(oi) : chars[celeb_pend_char].name;
}
/* pone en cola la celebracion (theme 0: el personaje; 1+: ese traje suyo) */
static void celeb_queue(int ci, int theme)
{
    if (ci < 0 || ci >= NCHARS || celeb_pend_char >= 0) return;   /* si ya hay una, esa se ve primero */
    celeb_pend_char = ci; celeb_pend_theme = theme;
    if (theme > 0) celeb_theme_done[ci] |= 1 << (theme - 1);
}
/* HoverboardBuyButton.ShowUnlockAnimation: la tabla conseguida (comprada, de regalo, de una caza o de una caja) */
static int flamingo_celebrated;   /* la Flamingo ya tuvo su pagina (comprada, o regalada y elegida una vez) */
static int flamingo_row(void)
{
    for (int k = 0; k < gd_nboards && k < 32; k++) if (!strcmp(gd_boards[k].name, "Flamingo")) return k;
    return -1;
}
static void celeb_queue_board(int r)
{
    if (r < 0 || r >= gd_nboards || celeb_pend_board >= 0) return;
    celeb_pend_board = r;
    if (r == flamingo_row()) flamingo_celebrated = 1;
}
/* abre la pagina de la tabla (solo en la pantalla de tablas): el personaje subido a ella, como su vista previa */
static void celeb_board_open(void)
{
    if (celeb_pend_board < 0 || celeb_page_t0 >= 0 || state != GS_BOARDS || ginfo.popup) return;
    if (celeb_pend_board >= gd_nboards) { celeb_pend_board = -1; return; }
    ginfo.board_sel = celeb_pend_board;
    board_preview(celeb_pend_board);
    anim_stop_all(&anim_char);   /* quieta: solo gira (antes llevaba la animacion de correr encima de ella) */
    skeleton_rest(n_avatar);
    /* solo la tabla: el cuerpo del personaje (y su traje) no se dibuja mientras la pagina este abierta */
    if (n_avatars >= 0)
        for (int c = gd.nodes[n_avatars].first_child; c >= 0; c = gd.nodes[c].next_sibling) nrt[c].rend = 0;
    celeb_kind = 1;
    celeb_page_t0 = game_time;
    snd_play(sfx_find("Hr_gui_cash"), 0.8f, 1.0f, 0);
    game_save_bg();
}
/* trajes que ya son suyos y no se han celebrado (los de regalo entran por aqui) */
static void celeb_check_themes(void)
{
    if (!outfits_avail()) return;
    for (int ci = 0; ci < NCHARS && celeb_pend_char < 0; ci++)
        for (int t = 1; t <= char_theme_count(ci); t++)
            if (outfit_owned(ci, t) && !(celeb_theme_done[ci] >> (t - 1) & 1)) { celeb_queue(ci, t); break; }
}
/* las texturas que lleva ese traje (o el aspecto normal de Tricky, que va con su cuerpo de la 1.11): se piden en segundo
 * plano de una en una (el lector solo se queda con la ultima pedida). 1 cuando ya estan todas. Sin esto, la textura del
 * traje se leia de la Memory Stick al abrir la pagina: un pico de 44-70 ms de CPU */
static int outfit_tex_ready(int ci, int sel)
{
    if (ci < 0 || ci >= NCHARS) return 1;
    const char *need[2] = {NULL, NULL};
    int oi = outfit_find(ci, sel);
    if (oi >= 0) { need[0] = outfits[oi].btex; if (outfits[oi].has_acc) need[1] = outfits[oi].atex; }
    else if (ochar[ci].replace) { need[0] = ochar[ci].base_tex; need[1] = ochar[ci].def_tex; }
    /* la normal, si es la que se dibuja (con un traje que la cambia ya no se tiene en la memoria) */
    if (char_base_used(ci, sel) && !r_tex_request(char_tex(ci))) return 0;
    for (int k = 0; k < 2; k++) {
        if (!need[k] || !need[k][0]) continue;
        int t = data_tex_find(need[k]);
        if (t >= 0 && !r_tex_request(t)) return 0;   /* esta aun se lee: la siguiente, cuando acabe */
    }
    return 1;
}
/* velocidad de la animacion de correr: en la pagina de celebracion va mas lenta. Se fija en el estado y anim_play no
 * la cambia, asi que al cerrar la pagina se devuelve a 1 (si no, en la carrera correria a media velocidad) */
static void celeb_run_speed(float v)
{
    /* la del record va con "run"; al volver a 1 tambien la de la carrera que haya quedado en an.run */
    int st = anim_find(&anim_char, "run");
    if (st >= 0) anim_char.st[st].speed = v;
    st = anim_find(&anim_char, an.run);
    if (st >= 0) anim_char.st[st].speed = v;
}
/* el personaje i se puede ensenar ya en el carrusel: su textura y la de su traje leidas (se piden en segundo plano) */
static int char_tex_ready(int i)
{
    return outfit_tex_ready(i, char_theme_sel[i]);   /* la normal (si se dibuja) y las de su traje */
}
/* abre la pagina si hay algo pendiente (solo en la pantalla de personajes) */
static void celeb_page_open(void)
{
    if (celeb_pend_char < 0 || celeb_page_t0 >= 0 || state != GS_CHARS || ginfo.popup) return;
    /* su textura puede no estar en memoria (p. ej. lo desbloqueo una caja): se lee en segundo plano y se abre al estar */
    /* su textura (Tricky no: va con su cuerpo de la 1.11 y la vieja no se usa) y las de su traje */
    if (!outfit_tex_ready(celeb_pend_char, celeb_pend_theme)) return;
    ginfo.char_sel = char_row(celeb_pend_char);
    theme_hi = theme_shown = celeb_pend_theme;   /* sus texturas ya estan (outfit_tex_ready) */
    theme_for = celeb_pend_char;
    char_show_model(celeb_pend_char);
    celeb_kind = 0;
    celeb_page_t0 = game_time;
    /* UIModelController.MysteryBoxCharacter (1.11 y 1.12): el personaje de pie y de frente sobre el fondo de colores que
     * gira. Su pose de la pantalla de personajes (ya cargada: nada mas en la memoria). Antes corria: correr es ahora la
     * celebracion del record de la 1.12 */
    char_pose(celeb_pend_char);
    snd_play(sfx_find("Hr_gui_cash"), 0.8f, 1.0f, 0);
    game_save_bg();
}
/* --- celebracion del record (BragCelebration de la 1.12): al acabar una carrera con mas puntos que el record, antes de
 * la pantalla de fin, el fondo de colores (quieto, con las rayas moviendose) y el personaje corriendo. Arriba "Nuevo
 * record" y la puntuacion. Reutiliza el fondo de la pagina de desbloqueo (dos texturas pequenas) y el personaje que ya
 * esta en la memoria.
 * UIModelController de la 1.13: el modelo va de hijo de TutorialPopupAnchor (en 3DMenuElements, z 400, que cuelga de
 * la "2normal 3D Camera": perspectiva de 60 grados en el origen; todo en unidades de la UI) con escala 21 y giro
 * Euler(30, 210, 10). AnimateRunningCharacterForBragCelebration lo lleva en 3.5 s de CHAR_FROM_POS (lejos, a la
 * derecha) a CHAR_TO_POS (cerca, abajo a la izquierda) con la curva 2t - t^2, y la velocidad de "run" baja de 1 a 0.45
 * (Clamp(1 - t / 3.5, 0.45, 1)). Aqui se pone la camara donde la veria el modelo (mismo encuadre) */
#define BRAG_SECS 3.5f
static float brag_t0 = -1;
static int brag_score;
int game_brag_show(void) { return brag_t0 >= 0; }
float game_brag_time(void) { return brag_t0 < 0 ? 0 : game_time - brag_t0; }
int game_brag_score(void) { return brag_score; }
float game_brag_curve(void) { float t = game_brag_time() / BRAG_SECS; if (t > 1) t = 1; return 2 * t - t * t; }
static void brag_open(int score)
{
    if (data_tex_find("ui_celeb_bg") < 0) return;   /* sin el fondo (datos sin la 1.11 o la 1.12) */
    brag_t0 = game_time;
    brag_score = score;
    anim_stop_all(&anim_char);
    skeleton_rest(n_avatar);
    /* la carrera normal: no an.run, que se queda en "superRun" si se muere con las Super Sneakers (estira los pies y
     * lleva los pasos de las botas) o en la de la tabla */
    anim_play(&anim_char, "run");
    celeb_run_speed(1.0f);   /* empieza a su velocidad y frena (brag_tick) */
    nrt[n_sprayCan].rend = 0;
    set_node_active(n_meshSneakers, 0);
    nrt[n_avatar].lrot = qident();   /* el giro del original va en la camara (game_draw) */
    char_posing = 1;
    dlog("RECORD nuevo: %d (celebracion de la 1.12)", score);
}
static void brag_tick(void)
{
    if (brag_t0 < 0) return;
    if (state != GS_GAMEOVER) { brag_t0 = -1; celeb_run_speed(1.0f); return; }
    /* runFactor = Clamp(1 - factor, 0.45, 1): frena al llegar y sigue corriendo despacio */
    float v = 1.0f - game_brag_time() / BRAG_SECS;
    celeb_run_speed(v < 0.45f ? 0.45f : v > 1 ? 1 : v);
}
static void brag_close(void)
{
    brag_t0 = -1;
    celeb_run_speed(1.0f);
    char_pose(ginfo.character);   /* de pie en la pantalla de fin, como siempre */
    ginfo.gameover_t = ginfo.time;   /* la cuenta de las monedas empieza ahora */
}

/* X (o O) cierra la pagina y vuelve a la pantalla de personajes con lo conseguido puesto */
static void celeb_page_close(void)
{
    if (celeb_kind == 1) {
        celeb_page_t0 = -1; celeb_pend_board = -1; celeb_kind = 0;
        char_show_model(char_shown);                      /* vuelve el personaje encima de la tabla */
        /* y su animacion de ir en la tabla: en la pagina se pararon todas (para que la tabla solo girase) y, sin esto,
         * al cerrarla se quedaba en pose de T encima de ella */
        board_preview(ginfo.board_sel);
        game_save_bg();
        return;
    }
    int ci = celeb_pend_char, th = celeb_pend_theme;
    celeb_run_speed(1.0f);   /* la de la carrera, a su velocidad */
    celeb_page_t0 = -1;
    celeb_pend_char = -1; celeb_pend_theme = 0;
    if (ci >= 0) {
        if (th > 0) char_theme_sel[ci] = th;   /* el traje nuevo queda puesto */
        if (ch_unlocked(ci)) ginfo.character = ci;
        theme_hi = theme_shown = th; theme_for = ci;
        char_show_model(ci);
        char_pose(ci);
    }
    game_save_bg();
}
/* una vez por fotograma: al acabar la celebracion (o al salir de la pantalla) vuelve a su pose */
static void char_celebrate_tick(void)
{
    int pst = celeb_kind == 1 ? GS_BOARDS : GS_CHARS;
    if (celeb_page_t0 >= 0 && state != pst) { celeb_run_speed(1.0f); celeb_page_t0 = -1; celeb_kind = 0; return; }   /* se salio: al volver */
    if (state == GS_CHARS) { celeb_check_themes(); celeb_page_open(); }
    if (state == GS_CHARS && celeb_page_t0 < 0 && char_shown >= 0 && theme_shown != theme_hi &&
        outfit_tex_ready(char_shown, theme_hi)) {
        theme_shown = theme_hi; theme_for = char_shown;
        char_show_model(char_shown);
    }
    if (state == GS_BOARDS) celeb_board_open();
    if (celeb_page_t0 >= 0 && celeb_kind == 1) {
        /* la tabla sola girando en 3D (un poco inclinada para que se vea por encima), una vuelta cada 4 s */
        nrt[n_avatar].lrot = qeuler(20, 200 + game_unlock_time() * 90.0f, 0);
    }
}

/* textura del personaje i (la de su material de piel; los de la 1.4, la de su material propio) */
static int char_tex(int i)
{
    if (is14(i)) return ext_mat[i] >= 0 ? gd.mats[ext_mat[i]].tex : -1;
    if (n_avatars < 0) return -1;
    for (int c = gd.nodes[n_avatars].first_child; c >= 0; c = gd.nodes[c].next_sibling) {
        if (strcmp(gd.strings[gd.nodes[c].name], chars[i].model)) continue;
        const uint32_t *sk = node_comp(c, C_SKIN, NULL);
        if (!sk || sk[2] < 1) return -1;
        int m = (c == n_slick_node && slick_mat >= 0) ? slick_mat : (int)sk[3];   /* Jake: su material */
        return m >= 0 && m < gd.nmats ? gd.mats[m].tex : -1;
    }
    return -1;
}

/* como CharacterModel.Awake: si el elegido no esta desbloqueado (o faltan sus datos de la 1.4), Jake */
static void char_check_selected(void)
{
    if (ginfo.character < 0 || ginfo.character >= NCHARS || !ch_unlocked(ginfo.character)) ginfo.character = 0;
}

/* tras cargarlo todo: mallas y materiales de los personajes de la 1.4 (chars14.bin / hw_tex.bin) */
static void zombie_init(int slick_node)
{
    for (int i = 0; i < NCHARS; i++) ext_mesh[i] = ext_mat[i] = -1;
    const uint32_t *sk = slick_node >= 0 ? node_comp(slick_node, C_SKIN, NULL) : NULL;
    if (!sk || sk[2] < 1) return;
    slick_skin = (uint32_t *)sk;
    n_slick_node = slick_node;
    slick_mesh = (int)sk[0];
    slick_mat = (int)sk[3];
    int n = 0;
    for (int i = 0; i < NCHARS; i++) {
        if (!is14(i)) continue;
        int m = data_mesh_find(chars[i].mesh14), t = data_tex_find(chars[i].tex14);
        if (m < 0 || t < 0 || slick_mat < 0) {
            dlog("AVISO personaje %s sin %s%s", chars[i].name, m < 0 ? "malla " : "", t < 0 ? "textura" : "");
            continue;
        }
        ext_mesh[i] = m;
        ext_mat[i] = data_mat_clone(gd.mats[slick_mat].name, t);
        n += ext_mat[i] >= 0;
    }
    if (n) r_init_materials();   /* que tengan mipmaps como los demas */
    if (n) dlog("Personajes de la 1.4 disponibles: %d%s", n, halloween_season() ? " (Halloween: Zombie Jake a la venta)" : xmas_season() ? " (Navidad: Elf Tricky a la venta)" : ny_season() ? " (Nueva York: Tony a la venta)" : rio_season() ? " (Rio: Carmen a la venta)" : rome_season() ? " (Roma: Roberto a la venta)" : sydney_season() ? " (Sidney: Kim a la venta)" : tokyo_season() ? " (Tokio: Harumi a la venta)" : miami_season() ? " (Miami: Nick a la venta)" : paris_season() ? " (Paris: Coco a la venta)" : beijing_season() ? " (Pekin: MonkeyKing a la venta)" : "");
}

/* MysteryBox.Roll: ficha de un personaje que aun la necesite; -1 si ya no queda ninguno */
static int char_useful_token(void)
{
    int opts[4], n = 0;
    for (int i = 0; i < NCHARS; i++)
        if (chars[i].unlock == UL_TOKENS && char_tokens[chars[i].token] < chars[i].price) opts[n++] = i;
    return n ? opts[rnd_range(0, n)] : -1;
}

static void open_shop(void) { ginfo.shop_sel = 0; change_state(GS_SHOP); ginfo.state = GS_SHOP; }

/* ------------------------------------------------------------ pantalla de tablas (BoardScreen de la 1.5.2) */
static void open_chars(void);
int board_count(void) { int n = 0; for (int i = 0; i < gd_nboards; i++) n += board_avail(i); return n; }
/* la siguiente tabla disponible desde la fila row (dir +1 / -1), saltando las de temporada fuera de fecha */
int board_step(int row, int dir)
{
    for (int k = 0; k < gd_nboards; k++) {
        row = ((row + dir) % gd_nboards + gd_nboards) % gd_nboards;
        if (board_avail(row)) return row;
    }
    return row;
}
/* 1: de Nueva York (Liberty), 2: de Rio (Toucan), 3: de Roma (Kick-Off), 4: la de la busqueda de huevos (Chicky) */
int board_is_season(int row)
{
    if (row < 0 || row >= gd_nboards) return 0;
    int u = gd_boards[row].unlock;
    return u == BOARD_SEASON ? 1 : u == BOARD_SEASON_RIO ? 2 : u == BOARD_SEASON_ROME ? 3 : u == BOARD_EGGS ? 4 :
           u == BOARD_SEASON_SYDNEY ? 5 : u == BOARD_SEASON_TOKYO ? 6 : u == BOARD_HUNT ? 7 :
           u == BOARD_SEASON_MIAMI ? 8 : u == BOARD_SEASON_PARIS ? 9 : u == BOARD_SEASON_BEIJING ? 10 :
           u == BOARD_HUNT_BEIJING ? 11 : 0;
}
int board_is_new(int row)
{
    /* solo las que se ven en la tienda: las ocultas (de actualizaciones aun no jugadas) dejaban el globo de ME
     * para siempre, porque no se puede llegar a ellas para verlas */
    return row >= BOARD_FIRST16 && row < gd_nboards && row < 32 && !board_is_season(row) && !(board_seen >> row & 1) &&
           board_avail(row);
}
int board_new_count(void) { int n = 0; for (int i = 0; i < gd_nboards; i++) n += board_is_new(i); return n; }
/* GameOverScreen.CountUpCoins (1.5.2 y 1.6): 1,2 s quieto y luego las monedas pasan a los puntos (y a la hucha) en
 * 0,3-2 s segun cuantas (100 o mas: 2 s), con Mathf.SmoothStep */
float gameover_count(void)
{
    float ct = 0.3f + 1.7f * fminf(1.0f, ginfo.gameover_coins / 100.0f);
    float f = (ginfo.time - ginfo.gameover_t - 1.2f) / ct;
    if (f <= 0) return 0;
    if (f >= 1) return 1;
    return f * f * (3 - 2 * f);
}

int game_board_guideline(void)
{
#ifdef AT_HBPOPUP
    { static int once; if (!once) { once = 1; hb_should = 1; hb_used = 2; } }   /* prueba: el aviso desde el principio */
#endif
    return hb_should && !hb_shown;
}
int game_boards_used(void) { return hb_used; }
/* PlayerInfo.RunCompleted: cada 5 carreras, si nunca se ha usado una tabla o aun no se ha comprado ninguna (las que
 * quedan son las 3 del principio menos las usadas), el boton de tablas del menu lleva el aviso */
static void hb_run_completed(void)
{
    if (++hb_runs <= 4) return;
    hb_runs = 0;
    if (!hb_shown && (hb_used == 0 || ginfo.hoverboards == 3 - hb_used)) { hb_should = 1; return; }
    hb_shown = 1;
}
const char *board_name(int row) { return row >= 0 && row < gd_nboards ? gd_boards[row].name : ""; }
int board_price(int row) { return row >= 0 && row < gd_nboards ? gd_boards[row].price : 0; }
int board_is_owned(int row) { return board_has(row); }
int board_is_selected(int row) { return row == board_sel; }
int board_effect(int row) { return row >= 0 && row < gd_nboards ? gd_boards[row].effect : 0; }
int board_is_gift(int row) { return row >= 0 && row < gd_nboards && gd_boards[row].unlock == BOARD_FREE; }

/* el personaje de pie en la tabla marcada, de cara a la camara (como la pose de la pantalla de personajes) */
static void board_preview(int row)
{
    board_apply_mode(row, 0);
    set_node_active(n_meshHoverboard, 1);
    nrt[n_sprayCan].rend = 0;
    nrt[n_avatar].lrot = qeuler(0, CHARS_TURN, 0);
    anim_play(&anim_char, bpick(BA_RUN, "h_run"));
    char_posing = 0;
}
static void board_preview_end(void)
{
    set_node_active(n_meshHoverboard, 0);
    board_previewing = 0;
    board_applied_full = 0;   /* que se vuelva a poner entera aunque sea la misma */
    board_applied = -2;
    board_apply_mode(board_sel, 2);   /* malla ya; todas sus animaciones, en segundo plano (board_full_step) */
    board_full_pending = board_sel;
    if (nprev_mesh) {
        /* las mallas no llevan cuenta de usos: la de la tabla elegida (que puede estar en la lista) no se suelta.
         * Antes se soltaba y en la carrera la tabla no se veia (solo la animacion) */
        r_wait_idle();
        for (int k = 0; k < nprev_mesh; k++) {
            int m = prev_mesh[k], dup = 0;
            for (int j = 0; j < k; j++) dup |= prev_mesh[j] == m;
            if (m != board_mesh_cur && !dup) data_mesh_release(m);
        }
        nprev_mesh = 0;
    }
    nrt[n_sprayCan].rend = 1;
    nrt[n_avatar].lrot = qident();
    anim_play(&anim_char, "idlePaint");
}
static void open_boards(void)
{
    if (gd_nboards <= 0) return;
    ginfo.board_sel = board_sel;
    char_show_model(ginfo.character);
    /* todas las vistas previas de una vez al entrar (una espera al abrir la pantalla en vez de un tiron de 50-130 ms
     * cada vez que se pasa a otra tabla) */
    board_previewing = 1;
    board_applied = -2;
    for (int k = 0; k < gd_nboards; k++) board_apply_mode(k, 0);
    board_preview(board_sel);
    change_state(GS_BOARDS); ginfo.state = GS_BOARDS;
}
static void boards_input(unsigned in, int confirm)
{
    /* pagina de celebracion de la tabla: solo se puede cerrar (tras un momento) */
    if (game_unlock_show()) {
        if (game_unlock_time() > 0.6f && (confirm || (in & (IN_CIRCLE | IN_START | IN_CROSS))))
            { snd_play(sfx_tap, 1, 1, 0); celeb_page_close(); }
        return;
    }
    int r = ginfo.board_sel;
    if (in & IN_LEFT) in |= IN_UP;
    if (in & IN_RIGHT) in |= IN_DOWN;
    if ((in & IN_UP) && !(in & IN_CROSS)) r = board_step(r, -1);
    if ((in & IN_DOWN) && !(in & IN_CIRCLE)) r = board_step(r, 1);
    if (r != ginfo.board_sel) {
        ginfo.board_sel = r; board_preview(r); snd_play(sfx_tap, 0.5f, 1, 0);
        if (board_is_new(r)) { board_seen |= 1 << r; game_save_bg(); }   /* HoverboardOverlayHelper.SelectedInMenu */
    }
    if (confirm) {
        const BoardDef *d = &gd_boards[r];
        if (board_has(r)) {
            board_sel = r;
            snd_play(sfx_find("Hr_gui_coin"), 0.6f, 1.2f, 0);
            /* la Flamingo que regala la 1.12 llega sin aviso: la primera vez que se elige, su pagina de tabla
             * desbloqueada, como si se acabara de conseguir */
            int p112 = 0;   /* solo con los datos de la 1.12 (los que la regalan: traen Rose) */
            for (int k = 0; k < gd_nboards; k++) if (gd_boards[k].unlock == BOARD_SEASON_PARIS) p112 = 1;
            if (p112 && r == flamingo_row() && !flamingo_celebrated) celeb_queue_board(r);
            game_save_bg();
        } else if (d->unlock == BOARD_EGGS) {
            /* PurchaseHandler de la 1.8: Chicky no se compra, se gana con los huevos (TryToUnlockEggBoard) */
            char b[40];
            snprintf(b, sizeof(b), TR("Huevos: %d/%d", "Eggs: %d/%d"), game_eggs(), EGGS_MAX);
            snd_play(sfx_find("Hr_stumble_side"), 0.5f, 1.2f, 0);
            hud_slide(TR("Búscalos corriendo", "Find them while running"), b);
        } else if (d->unlock == BOARD_HUNT) {
            /* 1.10: Cherry no se compra, es el premio de la cuarta semana de la caza semanal */
            char b[40];
            snprintf(b, sizeof(b), TR("Muñecas: %d/%d", "Dolls: %d/%d"), game_hunt_items(4), game_hunt_goal(4));
            snd_play(sfx_find("Hr_stumble_side"), 0.5f, 1.2f, 0);
            hud_slide(TR("Búscalas corriendo", "Find them while running"), b);
        } else if (d->unlock == BOARD_HUNT_BEIJING) {
            /* 1.13: Dragon tampoco se compra, es el premio de la cuarta semana de la caza de Pekin */
            char b[40];
            snprintf(b, sizeof(b), TR("Dragones: %d/%d", "Dragons: %d/%d"), game_hunt_items(4), game_hunt_goal(4));
            snd_play(sfx_find("Hr_stumble_side"), 0.5f, 1.2f, 0);
            hud_slide(TR("Búscalos corriendo", "Find them while running"), b);
        } else if (d->unlock == BOARD_FREE) {
            /* regalo: se reclama y queda elegida */
            board_owned |= 1 << r;
            board_sel = r;
            celeb_queue_board(r);   /* PurchaseSuccessful -> ShowUnlockAnimation: tambien las de regalo */
            game_save_bg();
        } else if (ginfo.total_coins >= d->price) {
            /* HoverboardBuyButton: se paga y queda elegida */
            ginfo.total_coins -= d->price;
            missions_did(M_SPENDCOIN, d->price);
            board_owned |= 1 << r;
            board_sel = r;
            celeb_queue_board(r);   /* PurchaseSuccessful -> ShowUnlockAnimation */
            game_save_bg();
        } else {
            snd_play(sfx_find("Hr_stumble_side"), 0.5f, 1.2f, 0);
            hud_slide(TR("No tienes monedas suficientes", "Not enough coins"), d->name);
        }
    }
    if (in & IN_L) { snd_play(sfx_tap, 1, 1, 0); board_preview_end(); open_chars(); }
    else if (in & IN_SQUARE) {   /* Trofeos, en el pie de la seccion ME */
        snd_play(sfx_tap, 1, 1, 0); board_preview_end();
        ginfo.trophy_sel = 0; change_state(GS_TROPHIES); ginfo.state = GS_TROPHIES;
    }
    else if (in & (IN_CIRCLE | IN_START)) {
        snd_play(sfx_tap, 1, 1, 0);
        board_preview_end();
        change_state(GS_MENU); ginfo.state = GS_MENU;
    }
}
static void open_chars(void)
{
    ginfo.char_sel = char_row(ginfo.character);   /* fila de la lista */
    theme_hi = theme_shown = char_theme_sel[ginfo.character];   /* empieza mirando el traje que lleva puesto */
    theme_for = ginfo.character;
    char_mark_seen(ginfo.character);
    theme_mode = 0;                               /* se empieza en el carrusel, no dentro del selector */
    char_show_model(ginfo.character);
    char_pose(ginfo.character);
    change_state(GS_CHARS); ginfo.state = GS_CHARS;
}

static void chars_input(unsigned in, int confirm)
{
    /* pagina de celebracion: solo se puede cerrar (tras un momento, para que no se salte sin querer) */
    if (game_unlock_show()) {
        if (game_unlock_time() > 0.6f && (confirm || (in & (IN_CIRCLE | IN_START | IN_CROSS))))
            { snd_play(sfx_tap, 1, 1, 0); celeb_page_close(); }
        return;
    }
    int nc = char_count();
    int i0 = char_id(ginfo.char_sel);
    int has_out = outfits_avail() && char_theme_count(i0);
    /* --- dentro del selector de trajes (1.11, UICharacterThemeShifter) ---
     * se entra con X sobre un personaje desbloqueado que tiene trajes. Izquierda/derecha: traje anterior/siguiente (se
     * ve en el modelo). X: si es suyo (o el normal) se lo pone; si no, lo compra con llaves y se lo pone. En los dos
     * casos queda elegido el personaje y se vuelve al carrusel. O: sale sin cambiar nada */
    if (theme_mode) {
        if (!has_out || i0 != char_shown) { theme_mode = 0; return; }
        if (in & IN_LEFT)  { snd_play(sfx_tap, 1, 1, 0); char_theme_shift(-1); }
        if (in & IN_RIGHT) { snd_play(sfx_tap, 1, 1, 0); char_theme_shift(1); }
        if (confirm) {
            int sel = theme_hi;
            if (!ch_unlocked(i0) && (sel == 0 || outfit_owned(i0, sel))) {
                /* personaje sin comprar: se miran sus trajes, pero no se puede elegir ("UNLOCK ... FIRST") */
                snd_play(sfx_find("Hr_stumble_side"), 0.5f, 1.2f, 0);
                hud_slide(TR("Desbloquea el personaje primero", "Unlock the character first"), chars[i0].name);
                return;
            }
            if (sel > 0 && !outfit_owned(i0, sel)) {
                char_theme_buy();                        /* sin llaves: avisa y se queda dentro */
                if (!outfit_owned(i0, sel)) return;
            } else {
                char_theme_sel[i0] = sel;
                snd_play(sfx_find("Hr_gui_coin"), 0.6f, 1.2f, 0);
            }
            ginfo.character = i0;
            char_show_model(i0);
            game_save_bg();
            theme_mode = 0;
            return;
        }
        if (in & (IN_CIRCLE | IN_START)) {
            snd_play(sfx_tap, 1, 1, 0);
            theme_hi = char_theme_sel[i0];               /* vuelve el traje que llevaba */
            char_show_model(i0);
            theme_mode = 0;
        }
        return;   /* dentro del selector no se mueve el carrusel ni se sale de la pantalla */
    }
    /* --- carrusel de la 1.4: izquierda y derecha (y arriba/abajo si el personaje no tiene trajes). X ("arriba") y
     * O ("abajo") son saltar y rodar: aqui no deben mover nada --- */
    int prevc = (in & IN_LEFT) || (!has_out && (in & IN_UP) && !(in & IN_CROSS));
    int nextc = (in & IN_RIGHT) || (!has_out && (in & IN_DOWN) && !(in & IN_CIRCLE));
    if (prevc) { ginfo.char_sel = (ginfo.char_sel + nc - 1) % nc; snd_play(sfx_tap, 0.5f, 1, 0); }
    if (nextc) { ginfo.char_sel = (ginfo.char_sel + 1) % nc; snd_play(sfx_tap, 0.5f, 1, 0); }
    int i = char_id(ginfo.char_sel);
    /* el modelo cambia cuando su textura ya esta en memoria (se lee en segundo plano): mientras tanto se sigue viendo
     * el anterior. Antes cada personaje nuevo paraba el juego 83-100 ms leyendo de la Memory Stick */
    if (i != char_shown && char_tex_ready(i)) {
        theme_hi = theme_shown = char_theme_sel[i]; theme_for = i;
        char_show_model(i); char_pose(i);
        char_mark_seen(i);   /* CharacterOverlayHelper.SelectedInMenu */
    }
    /* X sobre un personaje ya suyo con trajes: entra al selector de trajes (empieza en el que lleva puesto) */
    /* y triangulo, en cualquier personaje con trajes, aunque no sea suyo: como en el original se pueden mirar (y asi se
     * quitan las burbujas NUEVO de los trajes de la 1.12); comprarlos o elegirlos pide tener el personaje */
    if (((confirm && ch_unlocked(i)) || (in & IN_TRIANGLE)) && i == i0 && i == char_shown && outfits_avail() &&
        char_theme_count(i)) {
        snd_play(sfx_tap, 1, 1, 0);
        theme_hi = char_theme_sel[i];
        theme_mode = 1;
        theme_mark_seen(i, theme_hi);
        return;
    }
    if (confirm) {
        if (ch_unlocked(i)) {
            ginfo.character = i;
            snd_play(sfx_find("Hr_gui_coin"), 0.6f, 1.2f, 0);
            game_save_bg();
        } else if (chars[i].unlock == UL_COINS && ginfo.total_coins >= chars[i].price) {
            /* UICharacterBuyButton: se paga y queda elegido */
            ginfo.total_coins -= chars[i].price;
            missions_did(M_SPENDCOIN, chars[i].price);
            if (is14(i)) owned14 |= 1 << (i - CH_FIRST14);
            else char_tokens[chars[i].token] = chars[i].price;
            ginfo.character = i;
            snd_play(sfx_find("Hr_gui_cash"), 0.8f, 1.0f, 0);
            celeb_queue(i, 0);   /* 1.11: la pagina de celebracion con el personaje corriendo */
            game_save_bg();
        } else {
            snd_play(sfx_find("Hr_stumble_side"), 0.5f, 1.2f, 0);
            if (chars[i].unlock == UL_COINS) hud_slide(TR("No tienes monedas suficientes", "Not enough coins"), chars[i].name);
            else hud_slide(TR("Consigue sus fichas en las", "Get the tokens from"), TR("cajas misteriosas", "Mystery Boxes"));
        }
    }
    if (((in & IN_R) && gd_nboards > 0) || (in & IN_SQUARE)) {
        /* pie de la seccion ME de la 1.5.2: R a Tablas, cuadrado a Trofeos */
        snd_play(sfx_tap, 1, 1, 0);
        char_show_model(ginfo.character);
        char_pose(-1);
        if (in & IN_SQUARE) { ginfo.trophy_sel = 0; change_state(GS_TROPHIES); ginfo.state = GS_TROPHIES; }
        else open_boards();
    } else if (in & (IN_CIRCLE | IN_START)) {
        snd_play(sfx_tap, 1, 1, 0);
        change_state(GS_MENU); ginfo.state = GS_MENU;
        char_show_model(ginfo.character);
        char_pose(-1);
    }
}

/* ------------------------------------------------------------ trofeos (Trophies.cs) */
static const struct { const char *name, *name_en, *desc, *desc_en, *sprite; } trophies[NTROPHIES] = {
    {"Gema", "Gemstone", "¡Su sitio está en un museo!", "It belongs in a museum!", "trophy_diamond"},
    {"Lingote de oro", "Gold Bar", "Directo de Fort Knox.", "Directly from Fort Knox.", "trophy_gold"},
    {"Reloj con clase", "Classy Clock", "¡Luce estilo como Flavor Flav!", "Show your style like Flavor Flav!", "trophy_goldChainClock"},
    {"Cadena de dólar", "Dollar Chain", "Pon brillo en la fiesta.", "Bring some bling to the party.", "trophy_goldChainDollar"},
    {"El pisapapeles", "The Paperweight", "Un pequeño Gold Sapiens.", "A little Gold Sapiens.", "trophy_goldSkull"},
    {"Auriculares", "Headphones", "El ritmo está en el corazón.", "Groove is in the heart.", "trophy_headphones"},
    {"Disco de platino", "Platinum Record", "¡Que vuelva el ritmo!", "Bring the beat back!", "trophy_lpBlack"},
    {"Cinta de casete", "Cassette Tape", "Música retro.", "Retro musicology.", "trophy_tapeBlack"},
};
static int trophies_mask;

int trophy_unlocked(int i) { return i >= 0 && i < NTROPHIES && (trophies_mask >> i & 1); }
int trophies_collected(void) { int n = 0; for (int i = 0; i < NTROPHIES; i++) n += trophy_unlocked(i); return n; }
const char *trophy_name(int i) { return TR(trophies[i].name, trophies[i].name_en); }
const char *trophy_desc(int i) { return TR(trophies[i].desc, trophies[i].desc_en); }
const char *trophy_sprite(int i) { return trophy_unlocked(i) ? trophies[i].sprite : "trophy_locked"; }

/* MysteryBox.Roll: un trofeo que aun no se tenga, al azar; -1 si ya estan todos */
static int trophy_roll(void)
{
    int left[NTROPHIES], n = 0;
    for (int i = 0; i < NTROPHIES; i++) if (!trophy_unlocked(i)) left[n++] = i;
    return n ? left[rnd_range(0, n)] : -1;
}

/* ------------------------------------------------------------ tienda (Upgrades.cs) */
enum { SK_AMOUNT, SK_TIER, SK_BOX, SK_SKIP };
ShopItem shop_items[] = {
    /* nombres en ingles: los de Upgrades.cs del original */
    {"Hoverboard", "Hoverboard", "icon_upgrades_hoverboard", SK_AMOUNT, 0},
    {"Score Booster", "Score Booster", "ui_booster", SK_AMOUNT, 3},   /* 1.7: en lugar del headstart pequeno (icono aparte) */
    {"Headstart 1000", "Headstart 1000", "icon_upgrades_headstart2000", SK_AMOUNT, 2},
    {"Caja misteriosa", "Mystery Box", "icon_upgrades_mysteryBox", SK_BOX, 0},
    {"Jetpack", "Jetpack", "icon_upgrades_jetpack", SK_TIER, PW_JETPACK},
    {"Super Sneakers", "Super Sneakers", "icon_upgrades_superSneakers", SK_TIER, PW_SNEAKERS},
    {"Coin Magnet", "Coin Magnet", "icon_upgrades_coinMagnet", SK_TIER, PW_MAGNET},
    {"2x Multiplier", "2x Multiplier", "icon_upgrades_doubleScore", SK_TIER, PW_DOUBLE},
    {"Saltar misión 1", "Skip Mission 1", "icon_upgrades_skipMission1", SK_SKIP, 0},
    {"Saltar misión 2", "Skip Mission 2", "icon_upgrades_skipMission2", SK_SKIP, 1},
    {"Saltar misión 3", "Skip Mission 3", "icon_upgrades_skipMission3", SK_SKIP, 2},
};
const int shop_count = sizeof(shop_items) / sizeof(shop_items[0]);
static const char *shop_descs[][2] = {
    {"Te protege de un choque durante 30 s (" B_SQUARE ").", "Protect yourself from crashing for 30 seconds (" B_SQUARE ")."},
    {"+5 al multiplicador en una carrera (L al empezar).", "+5 to your multiplier for one run (L at start)."},
    {"Avanza 1000 metros al empezar.", "Skip ahead 1000 meters in a run."},
    {"Monedas, hoverboards, fichas y trofeos.", "Coins, hoverboards, tokens and trophies."},
    {"Dura más el jetpack del spray.", "Increases the duration of the Spray Can Jetpack pickup."},
    {"Duran más las Super Sneakers.", "Increases the duration of the Super Sneakers."},
    {"Dura más el imán de monedas.", "Increases the duration of the Coin Magnet pickup."},
    {"Dura más el multiplicador doble.", "Increases the duration of the Double Multiplier pickup."},
    {"Salta tu misión 1 actual.", "Skip your current mission 1"},
    {"Salta tu misión 2 actual.", "Skip your current mission 2"},
    {"Salta tu misión 3 actual.", "Skip your current mission 3"},
};
const char *shop_desc(int i) { return TR(shop_descs[i][0], shop_descs[i][1]); }
int game_classic(void) { return classic_10(); }
/* el clasico de la 1.0: el headstart pequeno en la tienda en lugar del Score Booster (como al principio del port) */
static void classic_shop(void)
{
    if (!classic_10()) return;
    shop_items[1] = (ShopItem){"Headstart 500", "Headstart 500", "icon_upgrades_headstart500", SK_AMOUNT, 1};
    shop_descs[1][0] = "Avanza 500 metros al empezar (L).";
    shop_descs[1][1] = "Skip ahead 500 meters in a run (L at start).";
}
/* Upgrades.cs de la 1.8: un nivel mas (7 en total) por 60000 monedas */
static const int tier_prices[7] = {0, 500, 1500, 3000, 10000, 30000, 60000};

int shop_price(int i)
{
    const ShopItem *it = &shop_items[i];
    if (it->kind == SK_BOX) return 500;
    if (it->kind == SK_SKIP) return missions_done(it->idx) ? -1 : missions_skip_price();
    if (it->kind == SK_AMOUNT) return it->idx == 0 ? 300 : it->idx == 1 ? 400 : it->idx == 3 ? 3000 : 2000;
    int t = upgrade_tier[it->idx];
    return t >= UPGRADE_MAX_TIER ? -1 : tier_prices[t + 1];
}

int shop_amount(int i)
{
    const ShopItem *it = &shop_items[i];
    if (it->kind == SK_AMOUNT) return it->idx == 0 ? ginfo.hoverboards : it->idx == 1 ? ginfo.hs500 : it->idx == 3 ? ginfo.boosters : ginfo.hs2000;
    if (it->kind == SK_TIER) return upgrade_tier[it->idx];
    if (it->kind == SK_SKIP) return missions_done(it->idx);
    return ginfo.boxes_pending;
}

/* MysteryBox.Roll: tablas de premios con peso (_lootTables) para la caja normal y la super, las de la 1.7 (la ultima
 * version portada): sin el headstart pequeno, con el Score Booster y algo mas de fichas, hoverboards y Mega Headstart.
 * Las tres primeras cajas normales dan 1000 monedas, una ficha de Tricky y 3 hoverboards. Random.Range con enteros no
 * incluye el maximo */
enum { LT_TOKEN, LT_TROPHY, LT_COINS, LT_HOVER, LT_HS500, LT_HS2000, LT_BOOSTER, LT_KEYS };
typedef struct { int type; float weight; int min, max; } Loot;
static const Loot loot_normal[] = {
    {LT_TOKEN, 43, 1, 1}, {LT_TROPHY, 2, 1, 1}, {LT_COINS, 20, 200, 300}, {LT_COINS, 10.65f, 500, 500},
    {LT_HOVER, 9.8f, 2, 2}, {LT_COINS, 4, 1000, 1000}, {LT_COINS, 2, 1500, 1500}, {LT_HOVER, 1, 3, 9},
    {LT_HS2000, 4.5f, 1, 1}, {LT_COINS, 1, 2500, 2500}, {LT_BOOSTER, 1, 1, 1}, {LT_HOVER, 0.2f, 10, 10},
    {LT_COINS, 0.3f, 5000, 5000}, {LT_HS2000, 0.3f, 2, 2}, {LT_HS2000, 0.2f, 3, 3}, {LT_COINS, 0.05f, 100000, 100000},
};
static const Loot loot_super[] = {
    {LT_TOKEN, 35, 3, 3}, {LT_HS2000, 4, 1, 1}, {LT_COINS, 13, 1500, 1500}, {LT_HOVER, 11, 4, 8},
    {LT_COINS, 9, 2000, 2000}, {LT_COINS, 8, 3000, 3000}, {LT_BOOSTER, 3, 1, 1}, {LT_HS2000, 3, 2, 2},
    {LT_HOVER, 2.2f, 10, 20}, {LT_COINS, 3, 5000, 5000}, {LT_HS2000, 2, 3, 3}, {LT_BOOSTER, 2, 2, 2},
    {LT_COINS, 1.6f, 8000, 8000}, {LT_BOOSTER, 1, 3, 3}, {LT_HS2000, 1, 5, 5}, {LT_HOVER, 0.8f, 40, 40},
    {LT_COINS, 0.3f, 50000, 50000}, {LT_COINS, 0.1f, 300000, 300000},
};

/* las de la 1.9 con Save Me activo (_lootTables con llaves); sin el, las de arriba (iguales en la 1.9) */
static const Loot loot_normal_keys[] = {
    {LT_TOKEN, 43, 1, 1}, {LT_TROPHY, 2, 1, 1}, {LT_COINS, 20, 200, 300}, {LT_COINS, 8.67f, 500, 500},
    {LT_HOVER, 8.8f, 2, 2}, {LT_COINS, 6, 1000, 1000}, {LT_COINS, 2, 1500, 1500}, {LT_HOVER, 1, 3, 9},
    {LT_KEYS, 1, 1, 1}, {LT_HS2000, 3.7f, 1, 1}, {LT_COINS, 1, 2500, 2500}, {LT_BOOSTER, 2, 1, 1},
    {LT_HOVER, 0.2f, 10, 10}, {LT_COINS, 0.3f, 5000, 5000}, {LT_HS2000, 0.2f, 2, 2}, {LT_HS2000, 0.1f, 3, 3},
    {LT_COINS, 0.03f, 100000, 100000},
};
static const Loot loot_super_keys[] = {
    {LT_TOKEN, 36, 3, 3}, {LT_HS2000, 3.5f, 1, 1}, {LT_COINS, 14.5f, 1500, 1500}, {LT_HOVER, 8.8f, 4, 8},
    {LT_COINS, 10, 2000, 2000}, {LT_COINS, 7, 3000, 3000}, {LT_BOOSTER, 3, 1, 1}, {LT_KEYS, 3.5f, 1, 1},
    {LT_KEYS, 1, 2, 2}, {LT_HS2000, 2, 2, 2}, {LT_HOVER, 0.8f, 10, 20}, {LT_COINS, 2, 5000, 5000},
    {LT_KEYS, 0.5f, 3, 3}, {LT_HS2000, 1.5f, 3, 3}, {LT_BOOSTER, 2, 2, 2}, {LT_COINS, 1, 8000, 8000},
    {LT_BOOSTER, 1, 3, 3}, {LT_HS2000, 1, 5, 5}, {LT_HOVER, 0.4f, 40, 40}, {LT_COINS, 0.4f, 50000, 50000},
    {LT_COINS, 0.1f, 300000, 300000},
};

static const Loot *loot_roll(int super)
{
    int k = game_saveme_on();
    const Loot *t = super ? (k ? loot_super_keys : loot_super) : (k ? loot_normal_keys : loot_normal);
    int n = super ? (k ? (int)(sizeof(loot_super_keys) / sizeof(Loot)) : (int)(sizeof(loot_super) / sizeof(Loot)))
                  : (k ? (int)(sizeof(loot_normal_keys) / sizeof(Loot)) : (int)(sizeof(loot_normal) / sizeof(Loot)));
    float tot = 0, acc = 0;
    for (int i = 0; i < n; i++) tot += t[i].weight;
    float r = rnd01() * tot;
    for (int i = 0; i < n; i++) { acc += t[i].weight; if (r <= acc) return &t[i]; }
    return &t[n - 1];
}

/* MysteryBox.Roll de la 1.7 (hasFirstMBoxScoreBooster / firstMBoxScoreBoosterAtNumber): la primera caja normal
 * despues de las tres primeras da un Score Booster, y otro la tercera caja despues de esa. La 1.8 lo quito; aqui es
 * de la temporada de Rio (la de la 1.7): solo da el booster en esas fechas */
static int mb_first_booster, mb_booster_at = -1;
static int rio_box_booster(void)
{
    if (!rio_season()) return 0;
    if (ginfo.boxes_opened > 3 && !mb_first_booster) {
        mb_first_booster = 1;
        mb_booster_at = ginfo.boxes_opened;
        return 1;
    }
    return mb_booster_at >= 0 && mb_booster_at + 3 == ginfo.boxes_opened;
}

/* abre una caja misteriosa (super: la de las misiones repetibles y la palabra del dia del quinto dia) */
/* MysteryBoxPopup.OpenBox -> AudioStateLoop.PlayMysteryBoxOpenSound: el sonido de la caja al salir el premio, en
 * todos los mapas */
static int box_from_shop;   /* la caja se compro en la tienda: ahi se queda el sonido de siempre (lo pidio el usuario) */
static int s_box = -2;
static void box_open_sound(void)
{
    if (box_from_shop) { snd_play(sfx_find("Hr_powerUp"), 0.8f, 1.0f, 0); return; }
    if (s_box == -2) s_box = sfx_find("Hr_mysteryBoxOpen");
    /* sin bajar la musica: en el juego (lo comprobo el usuario en la consola) solo baja al revivir. El codigo de la 1.11
     * llama a MusicFader tambien aqui, pero en la pantalla de la caja no se nota */
    if (sfx_ready(s_box)) snd_play(s_box, 1.0f, 1.0f, 0);
    else snd_play(sfx_find("Hr_powerUp"), 0.8f, 1.0f, 0);
}
/* el sonido de la caja (6 s, 265 KB) se lee de antemano mientras hay cajas por abrir fuera de la carrera, y sigue en la
 * memoria mientras suena; en la carrera no ocupa nada */
static void box_sound_prefetch(void)
{
    /* tampoco al morir: se leia en la caida (302 KB) a la vez que el de revivir y las texturas de la pantalla de fin
     * (el pico de RAM de la partida). Se lee ya en la pantalla de fin o en el menu, antes de abrir la caja */
    int run = state == GS_INTRO || state == GS_RUNNING || state == GS_JETPACK || state == GS_POGO || state == GS_CHECKPOINT ||
              state == GS_DIEFALL || state == GS_DIE;
    if (run || box_from_shop) return;
    if (ginfo.boxes_pending > 0 || ginfo.sboxes_pending > 0 || (ginfo.reward_t > 0 && game_time - ginfo.reward_t < 1.0f)) {
        if (s_box == -2) s_box = sfx_find("Hr_mysteryBoxOpen");
        sfx_ready(s_box);
    }
}
static void mystery_open_type(int super)
{
    ginfo.reward_hunt = 0;
    ginfo.reward_jackpot = 0;
    if (super && ((hunt_box == 3 && hunt_box_city == 1) || (hunt_box == 4 && hunt_box_city == 2))) {
        /* ItemHuntPeriodThree: una super caja normal (MakeRoll(Super)), con el fondo de la caza */
        hunt_box = 0;
        ginfo.reward_hunt = 1;
    } else if (super && hunt_box) {
        /* MysteryBox.Roll(ItemHuntPeriodOne/Two/Four) de la 1.10: 10 hoverboards, 7 llaves o la tabla Cherry */
        if (ginfo.sboxes_pending > 0) ginfo.sboxes_pending--;
        int w = hunt_box;
        hunt_box = 0;
        if (hunt_box_city == 2) {
            /* WeeklyHuntManager de la 1.11 (Miami): 6 Score Boosters, 5 Mega Headstarts o 10 llaves */
            if (w == 1) { ginfo.boosters += 6; snprintf(ginfo.reward, sizeof(ginfo.reward), "6 Score Boosters"); ginfo.reward_icon = "ui_booster"; }
            else if (w == 2) { ginfo.hs2000 += 5; snprintf(ginfo.reward, sizeof(ginfo.reward), "5 Headstart 1000"); ginfo.reward_icon = "icon_upgrades_headstart2000"; }
            else { keys += 10; snprintf(ginfo.reward, sizeof(ginfo.reward), TR("10 llaves", "10 Keys")); ginfo.reward_icon = "ui_key"; }
            w = 0;
        } else if (hunt_box_city == 3) {
            /* WeeklyHuntManager de la 1.12 (Paris): 20 hoverboards, 4 llaves, 12 Mega Headstarts o 4 Score Boosters */
            if (w == 1) { ginfo.hoverboards += 20; snprintf(ginfo.reward, sizeof(ginfo.reward), "20 hoverboards"); ginfo.reward_icon = "icon_upgrades_hoverboard"; }
            else if (w == 2) { keys += 4; snprintf(ginfo.reward, sizeof(ginfo.reward), TR("4 llaves", "4 Keys")); ginfo.reward_icon = "ui_key"; }
            else if (w == 3) { ginfo.hs2000 += 12; snprintf(ginfo.reward, sizeof(ginfo.reward), "12 Headstart 1000"); ginfo.reward_icon = "icon_upgrades_headstart2000"; }
            else { ginfo.boosters += 4; snprintf(ginfo.reward, sizeof(ginfo.reward), "4 Score Boosters"); ginfo.reward_icon = "ui_booster"; }
            w = 0;
        } else if (hunt_box_city == 4) {
            /* WeeklyHuntManager.prizeData de la 1.13 (Pekin): 2 llaves, 20 hoverboards, 6 Score Boosters o la tabla
             * Dragon (esa ya se dio en hunt_picked al coger el dragon 60). Antes caia en los premios de Tokio */
            if (w == 1) { keys += 2; snprintf(ginfo.reward, sizeof(ginfo.reward), TR("2 llaves", "2 Keys")); ginfo.reward_icon = "ui_key"; }
            else if (w == 2) { ginfo.hoverboards += 20; snprintf(ginfo.reward, sizeof(ginfo.reward), "20 hoverboards"); ginfo.reward_icon = "icon_upgrades_hoverboard"; }
            else if (w == 3) { ginfo.boosters += 6; snprintf(ginfo.reward, sizeof(ginfo.reward), "6 Score Boosters"); ginfo.reward_icon = "ui_booster"; }
            else { snprintf(ginfo.reward, sizeof(ginfo.reward), TR("Tabla Dragon", "Dragon board")); ginfo.reward_icon = "ui_hunt113"; }
            w = 0;
        }
        if (w == 0) { }
        else if (w == 1) { ginfo.hoverboards += 10; snprintf(ginfo.reward, sizeof(ginfo.reward), "10 hoverboards"); ginfo.reward_icon = "icon_upgrades_hoverboard"; }
        else if (w == 2) { keys += 7; snprintf(ginfo.reward, sizeof(ginfo.reward), TR("7 llaves", "7 Keys")); ginfo.reward_icon = "ui_key"; }
        else { snprintf(ginfo.reward, sizeof(ginfo.reward), TR("Tabla Cherry", "Cherry board")); ginfo.reward_icon = "ui_doll"; }
        ginfo.reward_super = 1;
        ginfo.reward_hunt = 1;
        ginfo.reward_trophy = 0;
        ginfo.reward_t = game_time;
        box_open_sound();
        game_save_bg();
        return;
    }
    if (super && egg_box) {
        /* MysteryBox.Roll(EggHunt): el premio es Chicky (ya desbloqueada al coger el huevo 100) */
        if (ginfo.sboxes_pending > 0) ginfo.sboxes_pending--;
        egg_box = 0;
        int r = chick_row();
        snprintf(ginfo.reward, sizeof(ginfo.reward), TR("Tabla %s", "%s board"), r >= 0 ? gd_boards[r].name : "Chicky");
        ginfo.reward_icon = "ui_egg";
        ginfo.reward_super = 1;
        ginfo.reward_trophy = 0;
        ginfo.reward_t = game_time;
        box_open_sound();
        game_save_bg();
        return;
    }
    if (super) { if (ginfo.sboxes_pending <= 0) return; ginfo.sboxes_pending--; ginfo.sboxes_opened++; }
    else { if (ginfo.boxes_pending <= 0) return; ginfo.boxes_pending--; ginfo.boxes_opened++; }
    int coins = 0, hb = 0, h5 = 0, h20 = 0, tok = 0, trophy = -1, tc = -1, bst = 0, ky = 0;
    Loot first = {LT_COINS, 0, 0, 0};
    const Loot *l = &first;
    if (!super && ginfo.boxes_opened == 1) first.min = 1000;
    else if (!super && ginfo.boxes_opened == 2) { first.type = LT_TOKEN; first.min = 1; tc = 1; }   /* Tricky */
    else if (!super && ginfo.boxes_opened == 3) { first.type = LT_HOVER; first.min = 3; }
    else if (!super && !classic_10() && rio_box_booster()) { first.type = LT_BOOSTER; first.min = 1; }
    /* MysteryBox.Roll de la 1.9: con Save Me, la primera caja (tras las tres primeras) y la primera super dan una llave */
    else if (!super && game_saveme_on() && !keys_first_mb) { first.type = LT_KEYS; first.min = 1; keys_first_mb = 1; }
    else if (super && game_saveme_on() && !keys_first_smb) { first.type = LT_KEYS; first.min = 1; keys_first_smb = 1; }
    else l = loot_roll(super);
    int amount = l->max > l->min ? rnd_range(l->min, l->max) : l->min;
    int lt = l->type;
    if (classic_10() && lt == LT_BOOSTER) lt = LT_HS500;   /* el clasico no tiene Score Booster: el headstart pequeno */
    switch (lt) {
    case LT_COINS: coins = amount; break;
    case LT_HOVER: hb = amount; break;
    case LT_HS500: h5 = amount; break;
    case LT_HS2000: h20 = amount; break;
    case LT_BOOSTER: bst = amount; break;
    case LT_KEYS: ky = amount; break;
    case LT_TROPHY:
        trophy = trophy_roll();
        if (trophy < 0) coins = 500;          /* TROPHY_CONSOLATION_REWARD */
        break;
    case LT_TOKEN:
        /* ficha de un personaje que aun la necesite; si no queda ninguno, 500 monedas (TOKEN_CONSOLATION_REWARD) */
        if (tc < 0 || !(chars[tc].unlock == UL_TOKENS && char_tokens[chars[tc].token] < chars[tc].price)) tc = char_useful_token();
        if (tc < 0) coins = 500;
        else {
            tok = amount;
            int have = char_tokens[chars[tc].token];
            char_tokens[chars[tc].token] = have + tok > chars[tc].price ? chars[tc].price : have + tok;
            if (have < chars[tc].price && char_tokens[chars[tc].token] >= chars[tc].price) {
                hud_slide(TR("Has desbloqueado", "You unlocked"), chars[tc].name);
                celeb_queue(tc, 0);   /* la pagina sale al entrar en la pantalla de personajes */
            }
        }
        break;
    }
    ginfo.total_coins += coins; ginfo.hoverboards += hb; ginfo.hs500 += h5; ginfo.hs2000 += h20; ginfo.tokens += tok;
    ginfo.boosters += bst;
    keys += ky;
    if (coins) missions_did(M_EARNCOIN, coins);
    if (tok) missions_did(M_TOKENS, tok);
    if (trophy >= 0) {
        trophies_mask |= 1 << trophy;
        dlog("TROFEO %s (%d de %d)", trophies[trophy].name, trophies_collected(), NTROPHIES);
        snprintf(ginfo.reward, sizeof(ginfo.reward), TR("Trofeo: %s", "Trophy: %s"), trophy_name(trophy));
    } else if (tok) snprintf(ginfo.reward, sizeof(ginfo.reward), "%dx %s", tok, char_token_name(tc));
    else if (coins) snprintf(ginfo.reward, sizeof(ginfo.reward), TR("%d monedas", "%d coins"), coins);
    else if (hb) snprintf(ginfo.reward, sizeof(ginfo.reward), "%d hoverboard%s", hb, hb > 1 ? "s" : "");
    else if (h5) snprintf(ginfo.reward, sizeof(ginfo.reward), "%d Headstart 250", h5);
    else if (bst) snprintf(ginfo.reward, sizeof(ginfo.reward), "%d Score Booster", bst);
    else if (ky) snprintf(ginfo.reward, sizeof(ginfo.reward), TR("%d llave%s", "%d Key%s"), ky, ky > 1 ? "s" : "");
    else snprintf(ginfo.reward, sizeof(ginfo.reward), "%d Headstart 1000", h20);
    /* el objeto que sale de la caja (MysteryBoxRewardLabelTemplate): un sprite del atlas de la interfaz, que ya esta
     * cargado; nada de memoria aparte */
    ginfo.reward_icon = trophy >= 0 ? trophies[trophy].sprite : tok ? chars[tc].tok_sprite :
                        coins ? (coins >= 1000 ? "Icon_coin_pouch_larger" : "icon_coin_large") :
                        hb ? "icon_upgrades_hoverboard" : h5 ? "icon_upgrades_headstart500" : bst ? "ui_booster" :
                        ky ? "ui_key" :
                        "icon_upgrades_headstart2000";
    ginfo.reward_super = super;
    ginfo.reward_jackpot = coins >= 100000;   /* MysteryBox de la 1.11: mysteryBoxJackpotAmount / superMysteryBoxJackpotAmount */
    ginfo.reward_trophy = trophy >= 0;
    ginfo.reward_t = game_time;
#ifdef AUTOTEST
    dlog("CAJA %s %d: %s", super ? "super" : "normal", super ? ginfo.sboxes_opened : ginfo.boxes_opened, ginfo.reward);
#endif
    box_open_sound();
    game_save_bg();   /* en segundo plano: abrir una caja daba un tiron de ~50 ms */
}

/* primero las super */
static void mystery_open(void) { mystery_open_type(ginfo.sboxes_pending > 0); }

/* Missions.Complete: cada grupo de misiones repetibles da una super caja (se abre en el fin de carrera) */
void missions_super_box(void)
{
    ginfo.sboxes_pending++;
    hud_slide(TR("Grupo de misiones completado", "Mission Set complete"), TR("Súper caja misteriosa", "Super Mystery Box"));
    game_save_bg();   /* en mitad de la carrera: en segundo plano (si no, tiron de ~50 ms) */
}

static void shop_buy(int i)
{
    int price = shop_price(i);
    if (price < 0 || ginfo.total_coins < price) {
        snd_play(sfx_find("Hr_stumble_side"), 0.5f, 1.2f, 0);
        if (price >= 0) hud_slide(TR("No tienes monedas suficientes", "Not enough coins"), TR(shop_items[i].name, shop_items[i].name_en));
        return;
    }
    ginfo.total_coins -= price;
    missions_did(M_SPENDCOIN, price);
    const ShopItem *it = &shop_items[i];
    if (it->kind == SK_AMOUNT) {
        if (it->idx == 0) ginfo.hoverboards++;
        else if (it->idx == 1) ginfo.hs500++;
        else if (it->idx == 3) ginfo.boosters++;
        else ginfo.hs2000++;
    } else if (it->kind == SK_TIER) upgrade_tier[it->idx]++;
    else if (it->kind == SK_SKIP) missions_skip(it->idx);
    else { ginfo.boxes_pending++; missions_did(M_BUYMYSTERYBOX, 1); box_from_shop = 1; mystery_open_type(0); box_from_shop = 0; }
    snd_play(sfx_find("Hr_gui_coin"), 0.8f, 1.0f, 0);
    game_save_bg();   /* comprar en la tienda: en segundo plano (tirones de 100 ms en el devlog) */
}

/* ------------------------------------------------------------ entradas */
static void use_booster(void)
{
    if (state != GS_RUNNING || game_time > ginfo.headstart_until || ginfo.boosters <= 0 || booster_on) return;
    ginfo.boosters--;
    booster_on = 1;   /* GameStats.scoreBoosterActivated */
    missions_did(M_SCOREBOOSTER, 1);   /* SlideinPowerupHelper de la 1.10 */
    booster_t = ginfo.time;
    snd_play(sfx_find("Hr_gui_cash"), 0.8f, 1.2f, 0);
    dlog("SCORE BOOSTER activado: multiplicador x%d", score_multiplier());
    game_save_bg();   /* en mitad de la carrera: en segundo plano (si no, tiron de ~50 ms) */
}
static void use_headstart(int big)
{
    if (state != GS_RUNNING || game_time > ginfo.headstart_until) return;
    if (big ? ginfo.hs2000 <= 0 : ginfo.hs500 <= 0) return;
    if (big) ginfo.hs2000--; else ginfo.hs500--;
    ginfo.headstart_until = 0;
    /* Game.StartHeadStart500/2000: distancia = duracion (metros) * 8, velocidad 1000 */
    start_jetpack(1, (big ? 1000.0f : 250.0f) * DISTANCE_PER_METER);
    missions_did(M_HEADSTART, 1);
    game_save_bg();   /* en mitad de la carrera: en segundo plano (si no, tiron de ~50 ms) */
}

void game_input(unsigned in)
{
    int confirm = (in & IN_CROSS) != 0;
    if ((in & IN_START) && (state == GS_RUNNING || state == GS_JETPACK || state == GS_POGO || state == GS_INTRO)) {
        if (!ginfo.paused) {
            ginfo.paused = 1;
            snd_pause_all(1);
            if (save_pending) { save_pending = 0; game_save(); }   /* en la pausa el tiron no se nota */
            music_pause(1);
        } else if (ginfo.countdown <= 0) ginfo.countdown = 3.0f;   /* "Starting in" 3, 2, 1 */
        return;
    }
    if (ginfo.paused) {
        /* PauseUI de la 1.4: X (o START) seguir, O "Home" deja la carrera y vuelve al menu */
        if (ginfo.countdown > 0) return;
        if (confirm) ginfo.countdown = 3.0f;
        else if (in & IN_CIRCLE) { snd_play(sfx_tap, 1, 1, 0); game_quit_run(); }
        return;
    }
    /* lista de premios de las cajas (PrizeListPopup) y reto diario (DailyChallengePopup) de la 1.5.2 */
    if (ginfo.popup == POPUP_PRIZES || ginfo.popup == POPUP_DAILY) {
        if (in & (IN_CROSS | IN_CIRCLE | IN_SQUARE | IN_START)) { snd_play(sfx_tap, 1, 1, 0); ginfo.popup = POPUP_NONE; }
        return;
    }
    /* selector de mapas: izquierda/derecha cambia, X juega en el marcado (reinicia el juego si es otro), O vuelve */
    if (ginfo.popup == POPUP_MAPS) {
        int d = ((in & IN_RIGHT) ? 1 : 0) - ((in & IN_LEFT) ? 1 : 0);
        if (d) {
            int j = ginfo.map_sel;
            for (int k = 0; k < maps_n; k++) { j = (j + d + maps_n) % maps_n; if (maps_available(j)) break; }
            if (j != ginfo.map_sel) { ginfo.map_sel = j; snd_play(sfx_tap, 0.5f, 1, 0); }
        }
        if (in & IN_CROSS) {
            snd_play(sfx_tap, 1, 1, 0);
            if (ginfo.map_sel == maps_current()) ginfo.popup = POPUP_SETTINGS;   /* el mismo: nada que cargar */
            else maps_request_restart(ginfo.map_sel);   /* main.c reinicia el juego al acabar este fotograma */
        } else if (in & (IN_CIRCLE | IN_START)) { snd_play(sfx_tap, 1, 1, 0); ginfo.popup = POPUP_SETTINGS; }
        return;
    }
    /* ajustes (SettingsPopup de la 1.5.2): sonido y el mapa (selector de mapas) */
    if (ginfo.popup == POPUP_SETTINGS) {
        int n = 2;
        /* X tambien da IN_UP y O IN_DOWN (los gestos de la carrera): solo las flechas mueven la seleccion */
        if (((in & IN_UP) && !(in & IN_CROSS)) || ((in & IN_DOWN) && !(in & IN_CIRCLE))) {
            ginfo.settings_sel = (ginfo.settings_sel + 1) % n;
            snd_play(sfx_tap, 0.5f, 1, 0);
        }
        if (ginfo.settings_sel >= n) ginfo.settings_sel = 0;
        if (confirm) {
            snd_play(sfx_tap, 1, 1, 0);
            if (ginfo.settings_sel == 0) {
                dlog("AJUSTES %s", ginfo.opt_sound_off ? "sonido si" : "sonido no");
                ginfo.opt_sound_off = !ginfo.opt_sound_off;   /* SoundButton.Click */
                audio_set_mute(ginfo.opt_sound_off);
                game_save_bg();
            } else {
                ginfo.map_sel = maps_current();   /* el carrusel empieza en el mapa que se esta jugando */
                ginfo.popup = POPUP_MAPS;
            }
        } else if (in & (IN_CIRCLE | IN_SQUARE | IN_START)) { snd_play(sfx_tap, 1, 1, 0); ginfo.popup = POPUP_NONE; }
        return;
    }
    switch (state) {
    case GS_MENU:
        /* menu: X jugar, triangulo misiones, cuadrado reto diario, START ajustes, L personajes y R tienda */
        if (ginfo.popup) {
            if (in & (IN_CROSS | IN_CIRCLE | IN_START)) {
                snd_play(sfx_tap, 1, 1, 0);
                if (ginfo.popup == POPUP_BOARDS) {
                    /* OkClicked / CloseClicked: las dos dan las 3 tablas */
                    ginfo.hoverboards += 3;
                    hb_shown = 1; hb_should = 0;
                    snd_play(sfx_find("Hr_gui_cash"), 0.8f, 1.0f, 0);
                    game_save_bg();
                }
                ginfo.popup = POPUP_NONE;
            }
            break;
        }
        if (ginfo.missions_open) {
            if (in & (IN_TRIANGLE | IN_CROSS | IN_CIRCLE | IN_START)) { snd_play(sfx_tap, 1, 1, 0); ginfo.missions_open = 0; }
            break;
        }
        if (in & IN_TRIANGLE) { snd_play(sfx_tap, 1, 1, 0); ginfo.missions_open = 1; }
        else if (in & IN_SQUARE) { snd_play(sfx_tap, 1, 1, 0); ginfo.popup = POPUP_DAILY; }
        else if (in & IN_START) { snd_play(sfx_tap, 1, 1, 0); ginfo.popup = POPUP_SETTINGS; ginfo.settings_sel = 0; }
        else if ((in & IN_CIRCLE) && game_board_guideline()) { snd_play(sfx_tap, 1, 1, 0); ginfo.popup = POPUP_BOARDS; }
        /* GuidelineButton itemHunt de la 1.10: la muneca de la portada abre la ventana de la caza semanal */
        else if ((in & IN_LEFT) && !(in & IN_CROSS) && game_hunt_button()) { snd_play(sfx_tap, 1, 1, 0); ginfo.popup = POPUP_HUNT; }
        else if (confirm) { snd_play(sfx_tap, 1, 1, 0); game_start_run(); }
        else if (in & IN_R) { snd_play(sfx_tap, 1, 1, 0); open_shop(); }
        else if (in & IN_L) { snd_play(sfx_tap, 1, 1, 0); open_chars(); }
        break;
    case GS_CHARS:
        chars_input(in, confirm);
        break;
    case GS_BOARDS:
        boards_input(in, confirm);
        break;
    case GS_TROPHIES:
        /* rejilla de 4 x 2 */
        if (in & IN_LEFT) ginfo.trophy_sel = (ginfo.trophy_sel + NTROPHIES - 1) % NTROPHIES;
        if (in & IN_RIGHT) ginfo.trophy_sel = (ginfo.trophy_sel + 1) % NTROPHIES;
        if ((in & (IN_UP | IN_DOWN)) && !(in & (IN_CROSS | IN_CIRCLE))) ginfo.trophy_sel = (ginfo.trophy_sel + 4) % NTROPHIES;
        if ((in & (IN_LEFT | IN_RIGHT | IN_UP | IN_DOWN)) && !(in & (IN_CROSS | IN_CIRCLE))) snd_play(sfx_tap, 0.5f, 1, 0);
        if (in & (IN_CIRCLE | IN_SQUARE | IN_CROSS | IN_START)) { snd_play(sfx_tap, 1, 1, 0); change_state(GS_MENU); ginfo.state = GS_MENU; }
        break;
    case GS_SHOP: {
        /* tarjetas en dos columnas */
        int sel = ginfo.shop_sel, old = sel;
        if ((in & IN_UP) && !(in & IN_CROSS) && sel >= 2) sel -= 2;
        if ((in & IN_DOWN) && !(in & IN_CIRCLE) && sel + 2 < shop_count) sel += 2;
        if ((in & IN_LEFT) && (sel & 1)) sel--;
        if ((in & IN_RIGHT) && !(sel & 1) && sel + 1 < shop_count) sel++;
        if (sel != old) { ginfo.shop_sel = sel; snd_play(sfx_tap, 0.5f, 1, 0); }
        if (confirm) shop_buy(ginfo.shop_sel);
        if (in & IN_SQUARE) { snd_play(sfx_tap, 1, 1, 0); ginfo.popup = POPUP_PRIZES; }
        else if (in & (IN_L | IN_R)) { snd_play(sfx_tap, 1, 1, 0); open_chars(); }
        else if (in & (IN_CIRCLE | IN_START)) { snd_play(sfx_tap, 1, 1, 0); change_state(GS_MENU); ginfo.state = GS_MENU; }
        break;
    }
    case GS_GAMEOVER:
        /* GameoverUI de la 1.4: X "PLAY" (otra carrera), O "Home" (menu), R "Boosts" (tienda). Las cajas misteriosas
         * de la carrera se abren antes, una a una */
        if (brag_t0 >= 0) {   /* la celebracion del record va primero: X (u O) la cierra */
            if ((confirm || (in & (IN_START | IN_CIRCLE))) && game_brag_time() > 0.5f) { snd_play(sfx_tap, 1, 1, 0); brag_close(); }
            break;
        }
        if (confirm || (in & IN_START)) {
            /* X durante la animacion de abrir la salta; despues, sigue con la siguiente caja */
            if (ginfo.reward[0] && game_time - ginfo.reward_t < REWARD_REVEAL) ginfo.reward_t = game_time - REWARD_REVEAL;
            else if (ginfo.reward[0]) {
                ginfo.reward[0] = 0;
                /* la ultima caja: ahora el record (PutNewHighScoreLast) */
                if (brag_pend && ginfo.boxes_pending <= 0 && ginfo.sboxes_pending <= 0) { brag_open(brag_pend); brag_pend = 0; }
            }
            else if (ginfo.boxes_pending > 0 || ginfo.sboxes_pending > 0) mystery_open();
            else if (brag_pend) { brag_open(brag_pend); brag_pend = 0; }
            else {
                snd_play(sfx_tap, 1, 1, 0);
#if DEVLOG
                unsigned int gt0 = sceKernelGetSystemTimeLow();
#endif
                game_top_menu();
#if DEVLOG
                unsigned int gt1 = sceKernelGetSystemTimeLow();
#endif
                game_start_run();
#if DEVLOG
                dlog("OTRA CARRERA %.1f ms: menu %.1f | carrera nueva %.1f", (sceKernelGetSystemTimeLow() - gt0) / 1000.0f,
                     (gt1 - gt0) / 1000.0f, (sceKernelGetSystemTimeLow() - gt1) / 1000.0f);
#endif
            }
        } else if (ginfo.boxes_pending > 0 || ginfo.sboxes_pending > 0 || ginfo.reward[0]) {
            /* MysteryBoxPopup de la 1.5.2: "View Prizes" (cuadrado) mientras se espera a abrir la caja */
            if ((in & IN_SQUARE) && !ginfo.reward[0] && !classic_10()) { snd_play(sfx_tap, 1, 1, 0); ginfo.popup = POPUP_PRIZES; }
            break;
        } else if (in & IN_CIRCLE) { snd_play(sfx_tap, 1, 1, 0); game_top_menu(); }
        else if (in & IN_SQUARE) { snd_play(sfx_tap, 1, 1, 0); ginfo.popup = POPUP_PRIZES; }
        else if (in & IN_R) { snd_play(sfx_tap, 1, 1, 0); game_top_menu(); open_shop(); }
        break;
    case GS_DIE:
        if (in & (IN_UP | IN_CROSS)) in_up = 1;
        if ((in & IN_CIRCLE) && saveme_t0 >= 0) ginfo.saveme_skip = 1;   /* SaveMeCancelButton */
        break;
    case GS_INTRO:
    case GS_CHECKPOINT:
        /* como en el original, mientras la intro o la vuelta al punto de control no se puede mover: si se guardara
         * la pulsacion, el personaje saltaria, rodaria o cambiaria de via nada mas empezar a correr */
        break;
    default:
        if (in & IN_L) { if (classic_10()) use_headstart(0); else use_booster(); }
        if (in & IN_R) use_headstart(1);
        in_left |= (in & IN_LEFT) != 0;
        in_right |= (in & IN_RIGHT) != 0;
        in_up |= (in & IN_UP) != 0;
        in_down |= (in & IN_DOWN) != 0;
        in_board |= (in & IN_BOARD) != 0;
        break;
    }
}

/* ------------------------------------------------------------ bucle */
static int extra_cols[8];
/* solo los tramos cerca del personaje entran en la fisica (el piloto automatico mira mas lejos) */
#define PHYS_BEHIND 80.0f
#ifdef AUTOTEST
#define PHYS_AHEAD 450.0f
#else
#define PHYS_AHEAD 250.0f
#endif

void game_update(float dt)
{
#ifdef AT_CATCHREVIVE
    /* prueba: a los 8 s (sale del tutorial) te atrapa el inspector (como tropezar dos veces) y con AT_KEYS se revive con la llave */
    { static int done; static float t_rv = -1;
      if (state == GS_RUNNING && game_time - start_time > 8.0f && !done && !mods[MOD_HOVERBOARD].active) {
        track_running_tutorial = 0;   /* en el tutorial game_die no mata: vuelve al punto de control */
        done = 1; guard_show(1); anim_crossfade(&anim_char, "stumbleFall", 0.2f); game_die(); }   /* game_die le atrapa */
      /* y 3 s despues de revivir, un tropiezo: el inspector tiene que salir DETRAS (antes salia delante) */
      if (done == 1 && state == GS_RUNNING && isDead == 0 && t_rv < 0) t_rv = game_time;
      if (done == 1 && t_rv >= 0 && game_time - t_rv > 3.0f) { done = 2; stumble_set(1); dlog("PRUEBA tropiezo tras revivir"); } }
#endif
#ifdef AT_CAUGHT
    /* prueba: a los 5 s de carrera te atrapa el inspector (para ver el fin de partida despues) */
    { static int done; if (state == GS_RUNNING && game_time - start_time > 5.0f && !done) { done = 1; guard_show(1); game_die(); } }
#endif
    if (state != GS_RUNNING && state != GS_JETPACK && state != GS_POGO && state != GS_INTRO) board_full_step(2);
    if (state == GS_MENU) { halloween_popup_check(); xmas_popup_check(); ny_popup_check(); rio_popup_check(); rome_popup_check(); sydney_popup_check(); tokyo_popup_check(); miami_popup_check(); paris_popup_check(); beijing_popup_check(); keys_popup_check();
                            updates_reached_check(); }
    if (ginfo.paused) {
        if (ginfo.countdown > 0) {
            ginfo.countdown -= dt;
            if (ginfo.countdown <= 0) {
                ginfo.countdown = 0; ginfo.paused = 0; snd_pause_all(0); music_pause(0);
                /* la pausa leia la libreta y su fondo (~190 KB) y se quedaban toda la carrera: en el devlog del 14 nov,
                 * cada pausa en una carrera larga dejaba la RAM mas alta */
                fin_tex_release();
            }
        }
        return;
    }
    if (dt > 1.0f / 15.0f) dt = 1.0f / 15.0f;
    game_time += dt;
    scene_char_z = ch.z;
    float t = game_time - start_time;
    currentLevelSpeed = Speed(t);
    high_speed_update(dt, t);
    /* colisiones de los tramos activos y del entorno inicial */
    extra_cols[0] = n_intro_env;
    DBG_PHASE(main, "game_update: phys_build");
    phys_build(extra_cols, 1, ch.z - PHYS_BEHIND, ch.z + PHYS_AHEAD);
    DBG_PHASE(main, "game_update: running_tick (movimiento y colisiones)");
    switch (state) {
    case GS_INTRO: intro_tick(); break;
    case GS_RUNNING: running_tick(dt); break;
    case GS_JETPACK: jetpack_tick(dt); break;
    case GS_POGO: pogo_tick(dt); break;
    case GS_DIEFALL: case GS_DIE: die_tick(dt); break;
    case GS_CHECKPOINT: checkpoint_tick(dt); break;
    case GS_GAMEOVER: {
        /* las cajas misteriosas de la carrera se abren antes (MysteryBoxPopup encima del fin): la cuenta de monedas
         * espera a que se cierren, y empieza (1,2 s despues) con el marcador ya a la vista. Antes sonaba debajo de la
         * caja */
        if (ginfo.boxes_pending > 0 || ginfo.sboxes_pending > 0 || ginfo.reward[0]) ginfo.gameover_t = ginfo.time;
        /* ScoreCounterSoundPlayer: mientras cuentan las monedas, su sonido cada 1/16 s subiendo de tono (2^avance) y
         * uno ultimo a tono 2 al acabar */
        static float next_t; static int counting;
        float ct = 0.3f + 1.7f * fminf(1.0f, ginfo.gameover_coins / 100.0f);
        float raw = (ginfo.time - ginfo.gameover_t - 1.2f) / ct;
        if (raw > 0 && raw < 1) {
            if (!counting || ginfo.time >= next_t) {
                snd_play(snd_coin.sfx, 0.3f, powf(2.0f, raw), 0);
                next_t = ginfo.time + 0.0625f;
            }
            counting = 1;
        } else if (raw >= 1 && counting) { counting = 0; snd_play(snd_coin.sfx, 0.3f, 2.0f, 0); }
        else if (raw <= 0) counting = 0;
    }
        /* el escenario ya no se ve: se van quitando y escondiendo los tramos de la carrera (6 ms por fotograma, que
         * sobran: en el fin de carrera la CPU va a ~4 ms) mientras se mira el marcador, para que PLAY no tenga que
         * hacerlo de golpe (tras una carrera larga eran ~45 ms: un tiron al empezar la siguiente) */
        if (game_time - state_time > 0.3f) track_hide_used_step(6000);
        break;
    default: break;
    }
    /* mientras cae el personaje (~0,6 s) se leen en segundo plano las texturas de la pantalla de fin; antes se leian
     * de golpe al aparecer (~110 ms de Memory Stick en la consola, un tiron). Se pide una cada fotograma: el cargador
     * lleva una a la vez */
    if (state == GS_DIEFALL || state == GS_DIE) {
        /* con Save Me (1.9) primero las de su ventana (sale a los 0,5 s): el panel y la llave; antes se leian de golpe
         * al abrirse (~70 ms, un tiron) */
        for (int i = game_saveme_on() ? 0 : 2; i < (int)(sizeof(fin_tex) / sizeof(fin_tex[0])); i++) {
            int t = data_tex_find(fin_tex[i]);
            if (t >= 0 && !r_tex_request(t)) break;   /* esta se esta leyendo: las demas, despues */
        }
    }
    DBG_PHASE(main, "game_update: power-ups");
    if (state == GS_RUNNING || state == GS_JETPACK || state == GS_POGO) { mods_update(dt); hunt_elapsed += dt; }
    char_celebrate_tick();
    brag_tick();
    box_sound_prefetch();
    sfx_big_tick();   /* los efectos largos: termina de leerlos y suelta los que ya no se piden */
    if (fade_t0 >= 0 && fade_run && state != GS_RUNNING && state != GS_JETPACK && state != GS_POGO) fade_t0 = -1;   /* fin de carrera: el menu pone su volumen */
    if (fade_t0 >= 0) {
        /* MusicFader: baja en 0,5 s (fadeDownTime), calla fade_pause y sube en fade_up hasta el volumen de antes */
        float e = game_time - fade_t0, v;
        if (e < 0.5f) v = fade_vol * (1.0f - e / 0.5f);
        else if (e < 0.5f + fade_pause) v = 0;
        else if (e < 0.5f + fade_pause + fade_up) v = fade_to * (e - 0.5f - fade_pause) / fade_up;
        else { v = fade_to; fade_t0 = -1; }
        music_set_volume(v);
    }
    update_powerup_times(dt);
    /* corrutinas del personaje */
    track_change_tick();
    DBG_PHASE(main, "game_update: roll_tick (rodar)");
    if (state == GS_RUNNING || state == GS_JETPACK || state == GS_DIEFALL) roll_tick();
    DBG_PHASE(main, "game_update: personaje");
    if (ch.stumble && game_time >= ch.stumble_end) { ch.stumble = 0; guard_reset_catch_up(); }
    if (stumble_pending && game_time >= stumble_pending_t) {
        stumble_pending = 0;
#ifdef AT_GOD
        if (0) {
#else
        if (state == GS_RUNNING) {
#endif
            dlog("MUERTE por tropezar dos veces seguidas: te atrapa el inspector a %d m", ginfo.meters);
            anim_crossfade(&anim_char, "stumbleFall", 0.2f);
            game_die();
        }
    }
    if (dw_next_t > 0 && game_time >= dw_next_t) { dw_next_t = 0; scene_set_daily_letter(daily_next_letter()); }
#ifdef AT_JETLANE
    if (state == GS_JETPACK && !ch.trackMovement) {   /* prueba: cambiar de carril volando */
        static float jl_t;
        if (game_time - jl_t > 1.5f) {
            jl_t = game_time;
            int d = ch.trackIndex == 0 ? 1 : ch.trackIndex == 2 ? -1 : (rnd_i(2) ? 1 : -1);
            change_track(d, 0.2f);
        }
    }
#endif
#if defined(AT_LETTERS) || defined(AT_PKTEST) || defined(AT_EGGS)
    {   /* prueba: ir al carril de la letra (o del power-up) que viene */
#if defined(AT_PKTEST) || defined(AT_EGGS)
        extern int scene_pickup_ahead(float z, V3 *out);
#define scene_letter_ahead scene_pickup_ahead
#else
        extern int scene_letter_ahead(float z, V3 *out);
#endif
        V3 lp;
        if (state == GS_RUNNING && !ch.trackMovement && scene_letter_ahead(cc.pos.z, &lp) && lp.z - cc.pos.z < 150.0f) {
            int best = 0; float bd = 1e9f;
            for (int k = 0; k < 3; k++) { float d = fabsf(track_get_x(k) - lp.x); if (d < bd) { bd = d; best = k; } }
            if (best != ch.trackIndex) change_track(best > ch.trackIndex ? 1 : -1, 0.2f);
        }
    }
#endif
    if (ch.hbt == 1) {
        /* Character.HitByTrainSequence: pTween de 0,5 s; luego cae con la gravedad (SwitchToDieStateWhenGrounded).
         * Antes se quedaba clavado delante de la camara y, si el inspector no estaba, la partida tardaba en acabar */
        float e = clamp01((game_time - ch.hbt_start) / 0.5f);
        V3 tgt = v3(ch.hbt_cam.x, ch.hbt_cam.y - 33.0f, ch.hbt_from.z);
        char_set_pos(v3lerp(ch.hbt_from, tgt, e));
        if (e >= 1.0f) ch.hbt = 0;
    } else if (ch.hbt == 2) {
        float e = clamp01(game_time - ch.hbt_start);
        char_set_pos(v3lerp(ch.hbt_from, v3(ch.hbt_from.x, -5.0f, ch.hbt_from.z), e));
    }
    /* posicion del personaje */
    if (cc.pos.y < 0 && state != GS_MENU) cc.pos.y = 1.0f;
    nrt[n_character].lpos = cc.pos;
    /* en la pagina de una tabla no: era un circulo oscuro en medio y la tabla, al girar, pasaba por debajo */
    set_node_active(n_shadow, ch.shadow_on && !game_unlock_board());
    scene_update_world(n_character);
    /* objetos moviles, pickups y monedas */
    DBG_PHASE(main, "game_update: trenes, power-ups y monedas");
    moving_update(ch.z, dt, currentSpeed);
    pickups_update(game_time);
    coins_update(dt);
    if (state == GS_RUNNING || state == GS_JETPACK) {
        phys_build(extra_cols, 1, ch.z - PHYS_BEHIND, ch.z + PHYS_AHEAD);
        DBG_PHASE(main, "game_update: check_triggers");
        check_triggers();
#if DEVLOG
        scene_pickup_diag(v3add(cc.pos, col_center), diag_overlaps);
#endif
        DBG_PHASE(main, "game_update: coins_tick (monedas e iman)");
        coins_tick(dt);
    } else if (state == GS_POGO) {
        /* PogoStick: detectCollisions = false (ningun obstaculo le da en el salto), pero las monedas del arco y las de
         * las lineas altas si se recogen: coins_tick no depende de phys_build ni de check_triggers */
        coins_tick(dt);
    }
    DBG_PHASE(main, "game_update: calculate_score");
    calculate_score();
    /* animaciones */
    DBG_PHASE(main, "game_update: animaciones");
    anim_update(&anim_char, dt);
    DBG_PHASE(main, "game_update: anim_update guardia/perro/camara");
    anim_update(&anim_guard, dt);
    anim_update(&anim_dog, dt);
    anim_update(&anim_cam, dt);
    fx_update(dt);
    DBG_PHASE(main, "game_update: anim_apply Jake");
    anim_apply(&anim_char);
    if (char_posing && n_spine >= 0) {
        /* respiracion: la columna sube y baja 1 grado cada 2,4 s (la pose es un solo fotograma) */
        float b = sinf(game_time * (2.0f * 3.14159265f / 2.4f));
        nrt[n_spine].lrot = qmul(nrt[n_spine].lrot, qeuler(b, 0, 0));
    }
    /* CopyTransform.LateUpdate de la 1.13: en el pogo la malla (powerups/pogostick) toma la posicion y el giro locales de
     * powerups/hoverBoard, que es lo que animan los clips pogostick_* (son hermanos; la escala no se copia). Sin esto se
     * quedaba en su pose de reposo y el personaje parecia agarrado a algo invisible */
    if (state == GS_POGO && n_meshPogo >= 0 && n_meshHoverboard >= 0) {
        nrt[n_meshPogo].lpos = nrt[n_meshHoverboard].lpos;
        nrt[n_meshPogo].lrot = nrt[n_meshHoverboard].lrot;
    }
    DBG_PHASE(main, "game_update: anim_apply guardia/perro");
    anim_apply(&anim_guard);
    anim_apply(&anim_dog);
    DBG_PHASE(main, "game_update: despues de las animaciones");
    if (!cam_follow) anim_apply(&anim_cam);
    scene_update_world(n_character);
    guard_late_update(dt);
    scene_update_world(n_camRig);
    jet_clouds_update();
    /* PointConstraint de la sombra: debajo de jRoot, a la altura de los pies (+0.3 para no pelear con el suelo) */
    if (n_shadow >= 0 && n_jroot >= 0) {
        V3 jr = node_pos(n_jroot), cm = node_pos(n_charModel);
        nrt[n_shadow].lpos = v3(jr.x - cm.x, 0.3f, jr.z - cm.z);
        scene_update_world(n_shadow);
    }
    camera_shake_tick(dt);
    /* datos para la interfaz */
    ginfo.score = score; ginfo.coins = coins_run; ginfo.meters = meters;
    ginfo.multiplier = score_multiplier();
    ginfo.time = game_time;
    for (int i = 0; i < PT_COUNT && i < 8; i++) {
        ginfo.pw_left[i] = pw_on[i] ? pw_left[i] : 0;
        ginfo.pw_total[i] = i == PT_HOVERBOARD ? 30.0f : powerup_duration(i == PT_JETPACK ? PW_JETPACK : i == PT_SNEAKERS ? PW_SNEAKERS :
                                                                      i == PT_MAGNET ? PW_MAGNET : PW_DOUBLE);
    }
}

#ifndef CHARS_CAM_Y
#define CHARS_CAM_Y -1.2f     /* por debajo de la cadera: de pie queda entre el saldo y el pie de pantalla */
#define CHARS_CAM_X 7.5f      /* el personaje queda a la derecha del centro */
#define CHARS_CAM_D 24.0f     /* distancia */
#endif
void game_draw(void)
{
    /* camara */
#ifdef AT_CAMLOG
    {
        static int fr;
        fr++;
        if (state == GS_INTRO || (state == GS_RUNNING && game_time - state_time < 0.5f)) {
            V3 mp = n_mainCam >= 0 ? node_pos(n_mainCam) : v3(0, 0, 0);
            dlog("CAM f%d st%d follow%d t%.3f pos %.1f %.1f %.1f tgt %.1f %.1f %.1f main %.1f %.1f %.1f", fr, state, cam_follow,
                 game_time - state_time, cam_pos.x, cam_pos.y, cam_pos.z, cam_target.x, cam_target.y, cam_target.z, mp.x, mp.y, mp.z);
        }
    }
#endif
    if (cam_follow) {
        r_set_camera(v3add(cam_pos, cam_shake), v3add(cam_target, cam_shake), 60.0f);
    } else if (n_mainCam >= 0) {
        r_set_camera_matrix(&nrt[n_mainCam].world, 60.0f);
    }
    /* cronometro por bloques para el devlog (pocas lecturas del reloj por fotograma) */
    unsigned int tsec = sceKernelGetSystemTimeLow(), tnow;
#ifdef AT_STAT1
    /* prueba: triangulos, dibujos y vertices del GE de cada bloque */
    static int st_t[8], st_d[8], st_v[8], st_n;
    int pt = 0, pd = 0, pv = 0;
#define SECT(i) (tnow = sceKernelGetSystemTimeLow(), dbg_sect_ms[i] = (tnow - tsec) / 1000.0f, tsec = tnow, \
                 st_t[i] += r_stat_tris - pt, st_d[i] += r_stat_draws - pd, st_v[i] += r_stat_hw - pv, \
                 pt = r_stat_tris, pd = r_stat_draws, pv = r_stat_hw, DBG_PHASE(main, sect_phase[i]))
    if (++st_n == 30) {
        dlog("BLOQUES tri/dib/vertGE: cielo %d/%d/%d via %d/%d/%d menu %d/%d/%d monedas %d/%d/%d pers %d/%d/%d efx %d/%d/%d",
             st_t[1] / 30, st_d[1] / 30, st_v[1] / 30, st_t[2] / 30, st_d[2] / 30, st_v[2] / 30, st_t[3] / 30, st_d[3] / 30,
             st_v[3] / 30, st_t[4] / 30, st_d[4] / 30, st_v[4] / 30, st_t[5] / 30, st_d[5] / 30, st_v[5] / 30,
             st_t[6] / 30, st_d[6] / 30, st_v[6] / 30);
        memset(st_t, 0, sizeof(st_t)); memset(st_d, 0, sizeof(st_d)); memset(st_v, 0, sizeof(st_v)); st_n = 0;
    }
#else
#define SECT(i) (tnow = sceKernelGetSystemTimeLow(), dbg_sect_ms[i] = (tnow - tsec) / 1000.0f, tsec = tnow, \
                 r_ge_mark(i), DBG_PHASE(main, sect_phase[i]))
#endif
    static const char *const sect_phase[7] = {"game_draw: cielo", "game_draw: via", "game_draw: entorno del menu",
                                              "game_draw: monedas", "game_draw: personajes (Jake, inspector, perro)",
                                              "game_draw: efectos y transparentes", "game_draw: fin"};
    SECT(0);   /* camara */
    if (hud_background()) {
        /* tienda, personajes, fin de carrera y pausa de la 1.4: fondo desenfocado en lugar del escenario (no se dibuja
         * el 3D); en personajes, el personaje elegido delante */
        if (state == GS_CHARS || state == GS_BOARDS) {
            /* camara del menu acercada al personaje (mirandolo desde donde esta la del menu), para que se vea grande a la
             * derecha, como el modelo de la pantalla de personajes de la 1.4 */
            V3 cp = m34_pos(&nrt[n_mainCam].world);
            int bpage = game_unlock_board();   /* pagina de una tabla: la camara a su altura y mas cerca */
            V3 chest = v3add(node_pos(n_jroot), v3(0, bpage ? -3.6f : CHARS_CAM_Y, 0));   /* el esqueleto: la animacion lo mueve */
            V3 f = v3norm(v3sub(chest, cp)), rt = v3norm(v3cross(v3(0, 1, 0), f));
            V3 tgt = v3sub(chest, v3scale(rt, game_unlock_show() ? 0.0f : CHARS_CAM_X));   /* la pagina de celebracion lo pone en el centro */
            r_set_camera(v3sub(chest, v3scale(f, bpage ? 20.0f : CHARS_CAM_D)), tgt, 60.0f);   /* 20: girando no se sale de la pantalla */
            scene_draw_subtree(n_character);
            outfit_draw_accessory();
            r_flush_transparent();
        } else if (state == GS_GAMEOVER && char_posing) {
            /* GameoverUI de la 1.5.2: el personaje de pie a la izquierda de la libreta (el marcador va a la derecha).
             * La camara, por detras como la de la carrera, mirando al personaje que se gira hacia ella */
            V3 chest = v3add(node_pos(n_jroot), v3(0, CHARS_CAM_Y, 0));
            /* la camara delante de hacia donde mira el personaje (el eje z del modelo): al atraparle el inspector la
             * animacion le gira y con la camara fija salia de espaldas */
            V3 face = m34_col(&nrt[n_avatar].world, 2);
            face.y = 0;
            if (v3len(face) < 1e-4f) face = v3(0, 0, -1);
            face = v3norm(face);
            V3 f = v3scale(face, -1.0f), rt = v3norm(v3cross(v3(0, 1, 0), f));
            float cx = CHARS_CAM_X, cd = CHARS_CAM_D;
            if (game_brag_show()) {
                /* BragCelebration: el modelo en el espacio de la camara 3D de la UI (en el origen, mirando a +z) es
                 * ancla * modelo; la camara, vista desde el modelo, es su inversa. Se lleva al personaje de la pantalla */
                static const V3 from = {382, -125, 750}, to = {-60, -150, -100};   /* CHAR_FROM_POS / CHAR_TO_POS */
                float k = game_brag_curve();
                M34 anc, mdl, ui, inv, cam;
                /* TutorialPopupAnchor: (75, 10, 30) dentro de 3DMenuElements (0, 0, 400), girado -10 grados en x */
                m34_trs(&anc, v3(75, 10, 430), q4(-0.08715575f, 0, 0, 0.99619472f), v3(1, 1, 1));
                m34_trs(&mdl, v3add(from, v3scale(v3sub(to, from), k)), qeuler(30, 210, 10), v3(21, 21, 21));
                m34_mul(&ui, &anc, &mdl);
                m34_inverse(&inv, &ui);                       /* la camara en el espacio del modelo */
                m34_mul(&cam, &nrt[n_avatar].world, &inv);    /* ...y en el mundo */
                /* la camara 3D de la UI abre 60 grados y el port dibuja con r_fov (50): ejes x e y mas largos en esa
                 * proporcion para ver lo mismo que el original (si no, el personaje salia mas grande y muy abajo) */
                extern float r_fov;
                float wide = tanf(30.0f * 0.017453293f) / tanf(r_fov * 0.5f * 0.017453293f);
                for (int c = 0; c < 3; c++) {                 /* sin la escala del modelo: solo los ejes */
                    V3 ax = v3scale(v3norm(m34_col(&cam, c)), c < 2 ? wide : 1.0f);
                    cam.m[c * 3] = ax.x; cam.m[c * 3 + 1] = ax.y; cam.m[c * 3 + 2] = ax.z;
                }
                r_set_camera_matrix(&cam, 60.0f);
            } else {
                V3 tgt = v3add(chest, v3scale(rt, cx));
                r_set_camera(v3sub(chest, v3scale(f, cd)), tgt, 60.0f);
            }
            scene_draw_subtree(n_character);
            outfit_draw_accessory();
            r_flush_transparent();
        }
        return;
    }
    /* el cielo va pegado a la camara: se dibuja primero */
#if defined(AT_CRACKS) && !defined(AT_CRACKS_SKY)
    if (0) {   /* prueba de grietas: sin cielo, el fondo magenta se ve por cualquier hueco */
#else
    if (n_sky >= 0) {
#endif
        if (cam_follow) {
            /* con CharacterCamera el cielo sigue a la camara */
            M34 cw; m34_inverse(&cw, &r_view);
            M34 local; m34_trs(&local, nrt[n_sky].lpos, nrt[n_sky].lrot, nrt[n_sky].lscl);
            m34_mul(&nrt[n_sky].world, &cw, &local);
        }
        scene_draw_subtree(n_sky);
    }
    SECT(1);
    /* debajo del suelo de las vias (y = 0; lo mas bajo, los fosos, llega a -6): si queda una rendija se ve suelo */
#ifdef AT_CRACKS
    if (state != GS_MENU) r_draw_underlay(-32, 32, -7, r_cam_pos.z - 30, r_cam_pos.z + r_fog_end, 0xff00ff00);   /* verde */
#else
    if (state != GS_MENU) r_draw_underlay(-32, 32, -7, r_cam_pos.z - 30, r_cam_pos.z + r_fog_end, r_clear_color);
#endif
    if (state != GS_MENU) for (int i = 0; i < track_nactive; i++) {
        extern int track_chunk_node(int ci);
        scene_draw_subtree(track_chunk_node(track_active[i]));
    }
    SECT(2);
    if (n_intro_env >= 0) scene_draw_subtree(n_intro_env);
    SECT(3);
    coins_draw();
    SECT(4);
    scene_draw_subtree(n_character);
    outfit_draw_accessory();
    if (gu.showing || state == GS_DIE || state == GS_DIEFALL) scene_draw_subtree(n_enemies);
#ifdef AT_STAT1
    {   /* prueba: que mallas dibuja el inspector con el perro (una vez) */
        static int done;
        if (gu.showing && !done) {
            done = 1;
            for (int i = 0; i < gd.nnodes; i++) {
                int in = 0;
                for (int k = i; k >= 0 && !in; k = gd.nodes[k].parent) in = k == n_enemies;
                if (!in || !nrt[i].active || !nrt[i].rend) continue;
                const uint32_t *sk = node_comp(i, C_SKIN, NULL), *me = node_comp(i, C_MESH, NULL);
                if (!sk && !me) continue;
                const Mesh *m = &gd.meshes[sk ? sk[0] : me[0]];
                int vb = 0;
                for (int b = 0; b < m->nbatches; b++) vb += m->batches[b].nv;
                dlog("ENEMIGO %s malla %s piel %d trozos %d lotes %d (vert %d) huesos %d", gd.strings[gd.nodes[i].name], m->name,
                     sk != NULL, m->nparts, m->nbatches, vb, sk ? (int)sk[3 + sk[2]] : 0);
            }
        }
    }
#endif
    SECT(5);
    if (n_efx >= 0) scene_draw_subtree(n_efx);
    tutorial_draw_arrow();
    r_flush_transparent();
    SECT(6);
#undef SECT
}

/* ------------------------------------------------------------ humo al romperse la tabla
 * Character.hoverboardCrashParticleSystem de la 1.5.2, con sus parametros (fx.bin, del ParticleSystem de la escena):
 * una rafaga de 35 manchas de spray (spraySplash) que salen en un cono hacia arriba y atras, vida 1 s, velocidad y
 * tamano al azar entre sus dos valores, color al azar entre los dos degradados (verde-naranja y magenta-cian) y
 * tamano que crece con la curva del SizeModule. moveWithTransform: se mueven con el personaje */
typedef struct { V3 p, v; float age, life, size, rot; unsigned int col; } FxPart;
#define MAX_FX 48
static FxPart fxp[MAX_FX];
static struct {
    int ok, count;
    float life0, life1, spd0, spd1, size0, size1, rot, radius, angle;
    V3 lpos; Q4 lrot; float scale, sz0, sz1;
    unsigned int col[4];
} fxd;

static void fx_load(void)
{
    const uint8_t *b = data_load_world_opt("fx.bin");
    if (!b || memcmp(b, "SSF1", 4)) return;
    float f[23];
    memcpy(&fxd.count, b + 4, 4);
    memcpy(f, b + 8, 4 * 20);
    fxd.life0 = f[0]; fxd.life1 = f[1]; fxd.spd0 = f[2]; fxd.spd1 = f[3]; fxd.size0 = f[4]; fxd.size1 = f[5];
    fxd.rot = f[6]; fxd.radius = f[7]; fxd.angle = f[8];
    fxd.lpos = v3(f[9], f[10], f[11]); fxd.lrot = q4(f[12], f[13], f[14], f[15]);
    fxd.scale = f[16]; fxd.sz0 = f[17]; fxd.sz1 = f[18];
    memcpy(fxd.col, b + 8 + 4 * 19, 16);
    if (fxd.count > MAX_FX) fxd.count = MAX_FX;
    fxd.ok = fxd.count > 0;
}

static unsigned int col_lerp(unsigned int a, unsigned int b, float t)
{
    unsigned int r = 0;
    for (int k = 0; k < 32; k += 8) {
        float ca = (a >> k) & 255, cb = (b >> k) & 255;
        r |= (unsigned int)(ca + (cb - ca) * t + 0.5f) << k;
    }
    return r;
}

static void fx_board_crash(void)
{
    if (!fxd.ok) return;
    float ta = tanf(fxd.angle * 0.0174533f);
    nfx = 0;
    for (int i = 0; i < fxd.count; i++) {
        FxPart *q = &fxp[nfx++];
        /* ShapeModule cono: un punto del circulo de la base y la direccion abriendose con el angulo (eje Z local) */
        float a = rnd_rangef(0, 6.2831853f), r = sqrtf(rnd_rangef(0, 1));
        V3 base = v3(cosf(a) * r * fxd.radius, sinf(a) * r * fxd.radius, 0);
        V3 dir = v3norm(v3(cosf(a) * r * ta, sinf(a) * r * ta, 1));
        q->p = v3add(fxd.lpos, qrot(fxd.lrot, v3scale(base, fxd.scale)));
        q->v = v3scale(qrot(fxd.lrot, dir), rnd_rangef(fxd.spd0, fxd.spd1));
        q->age = 0;
        q->life = rnd_rangef(fxd.life0, fxd.life1);
        q->size = rnd_rangef(fxd.size0, fxd.size1);
        q->rot = rnd_rangef(0, fxd.rot);
        /* color: al azar entre los dos degradados (cada uno evaluado en el mismo punto al azar) */
        float t = rnd_rangef(0, 1);
        q->col = col_lerp(col_lerp(fxd.col[0], fxd.col[1], t), col_lerp(fxd.col[2], fxd.col[3], t), rnd_rangef(0, 1));
    }
}

static void fx_update(float dt)
{
    for (int i = 0; i < nfx;) {
        FxPart *q = &fxp[i];
        q->age += dt;
        if (q->age >= q->life) { fxp[i] = fxp[--nfx]; continue; }
        q->p = v3add(q->p, v3scale(q->v, dt));
        i++;
    }
}

/* para la interfaz: posicion en el mundo, tamano y color de la particula i (0 si no hay) */
int game_fx_get(int i, V3 *pos, float *size, unsigned int *col)
{
    if (i < 0 || i >= nfx || ginfo.paused) return 0;
    const FxPart *q = &fxp[i];
    float k = q->age / q->life;
    *pos = v3add(cc.pos, q->p);
    *size = q->size * (fxd.sz0 + (fxd.sz1 - fxd.sz0) * k);
    *col = q->col;
    return 1;
}

/* textura de las nubes de la estela del jetpack (tambien para el humo de la tabla) */
int game_cloud_tex(void)
{
    int m = cloud_mat[0];
    return m >= 0 && m < gd.nmats ? gd.mats[m].tex : -1;
}

/* ------------------------------------------------------------ partida guardada */
#define SAVE_MAGIC 0x53535033   /* v3: + fichas por personaje (v2 sin ellas se sigue leyendo) */
/* los datos de save.dat (dos bloques: el de la 1.0 y el de la 1.4) en buf; devuelve los bytes */
static int save_fill(unsigned char *buf)
{
    int d[32] = {SAVE_MAGIC, ginfo.highscore, ginfo.total_coins, ginfo.hoverboards, ginfo.hs500, ginfo.hs2000,
                 ginfo.boxes_pending, ginfo.boxes_opened, upgrade_tier[PW_JETPACK], upgrade_tier[PW_SNEAKERS],
                 upgrade_tier[PW_MAGNET], upgrade_tier[PW_DOUBLE], tutorial_completed, mission_set, ginfo.tokens,
                 mission_progress[0], mission_progress[1], mission_progress[2], ginfo.character};
    for (int i = 0; i < TK_COUNT; i++) d[20 + i] = char_tokens[i];
    d[30] = trophies_mask;
    d[31] = owned14 | (hw_popup_year & 0xff) << 16 | (unsigned)(xm_popup_year & 0xff) << 24;
    d[19] = dw_day < 0 ? 0 : (int)(((unsigned)dw_day << 12) | (dw_paid << 11) | (dw_mask & 0x7ff));
    /* de la 1.4: racha de dias con la palabra completada, ultimo dia pagado y super cajas por abrir */
    int e[8] = {dw_streak, dw_last_paid, ginfo.sboxes_pending, ginfo.sboxes_opened, board_sel + 1, board_owned,
                (ginfo.opt_sound_off ? 1 : 0) | (ginfo.opt_season_off ? 2 : 0) | (ny_popup_year & 0xff) << 8,
                (hb_used & 0xfff) | (hb_runs & 15) << 12 | hb_should << 16 | hb_shown << 17 | (board_seen & 0xfff) << 18 |
                hb_fixed << 30};
    /* de la 1.7: Score Boosters, tablas vistas (todas) y el ano del aviso de Rio */
    /* de la 1.8: huevos de Pascua (y su ano, y la caja de la busqueda) y el ano del aviso de Roma */
    int e2[8] = {ginfo.boosters | 1 << 30, board_seen, rio_popup_year,
                 (eggs & 0xff) | (egg_year & 0xff) << 8 | egg_box << 16, rome_popup_year,
                 ((mb_booster_at + 1) & 0xffff) | mb_first_booster << 16, sydney_popup_year,
                 (keys & 0xffff) | keys_popup_shown << 16 | keys_first_mb << 17 | keys_first_smb << 18 | keys_gift << 19 | 1 << 30};
    memcpy(buf, d, sizeof(d));
    memcpy(buf + sizeof(d), e, sizeof(e));
    memcpy(buf + sizeof(d) + sizeof(e), e2, sizeof(e2));
    /* de la 1.10: aviso de Tokio, munecas de cada semana (7 bits), su ano y la caja del premio, y las actualizaciones
     * alcanzadas (tablas fijas de cada una) */
    int e3[8] = {tokyo_popup_year,
                 (hunt_items[1][1] & 127) | (hunt_items[1][2] & 127) << 7 | (hunt_items[1][3] & 127) << 14 | (hunt_items[1][4] & 127) << 21,
                 (hunt_year[1] & 0xff) | hunt_box << 8 | hunt_box_city << 12, updates_reached | 1 << 30, 1 /* misiones de la 1.10 */ | ((celeb_pend_board + 1) & 63) << 1 /* tabla por celebrar */,
                 (hunt_items[2][1] & 127) | (hunt_items[2][2] & 127) << 7 | (hunt_items[2][3] & 127) << 14 | (hunt_items[2][4] & 127) << 21,
                 (hunt_year[2] & 0xff) | miami_popup_year << 8,
                 (char_theme_owned[0] & 15) | (char_theme_owned[1] & 15) << 4 | (char_theme_sel[0] & 7) << 8 |
                 (char_theme_sel[1] & 7) << 11 |
                 /* celebracion: trajes ya celebrados y lo que queda pendiente (63: nada) */
                 (celeb_theme_done[0] & 15) << 14 | (celeb_theme_done[1] & 15) << 18 |
                 ((celeb_pend_char < 0 ? 63 : celeb_pend_char) & 63) << 22 | (celeb_pend_theme & 7) << 28 |
                 (int)(1u << 31)};
    memcpy(buf + sizeof(d) + sizeof(e) + sizeof(e2), e3, sizeof(e3));
    /* de la 1.12: torres Eiffel de cada semana, su ano y el aviso de Paris, y los trajes de Spike (3) y Tagbot (11):
     * comprados, puesto y ya celebrados */
    int e4[8] = {(hunt_items[3][1] & 127) | (hunt_items[3][2] & 127) << 7 | (hunt_items[3][3] & 127) << 14 | (hunt_items[3][4] & 127) << 21,
                 (hunt_year[3] & 0xff) | (paris_popup_year & 0xffff) << 8,
                 (char_theme_owned[3] & 15) | (char_theme_owned[11] & 15) << 4 | (char_theme_sel[3] & 7) << 8 |
                 (char_theme_sel[11] & 7) << 11 | (celeb_theme_done[3] & 15) << 14 | (celeb_theme_done[11] & 15) << 18,
                 (theme_seen[3] & 15) | (theme_seen[11] & 15) << 4 | (coco_seen & 1) << 8 | 1 << 9 | (flamingo_celebrated & 1) << 10,   /* pegatinas */
                 0, 0, 0, 1 << 30};
    memcpy(buf + sizeof(d) + sizeof(e) + sizeof(e2) + sizeof(e3), e4, sizeof(e4));
    /* de la 1.13: los dragones de cada semana de la caza de Pekin, su ano y el aviso de la temporada */
    int e5[8] = {(hunt_items[4][1] & 127) | (hunt_items[4][2] & 127) << 7 | (hunt_items[4][3] & 127) << 14 | (hunt_items[4][4] & 127) << 21,
                 (hunt_year[4] & 0xff) | (beijing_popup_year & 0xffff) << 8,
                 /* los trajes de Fresh (ci 2): comprados, puesto, ya celebrados y mirados */
                 (char_theme_owned[2] & 15) | (char_theme_sel[2] & 7) << 4 | (celeb_theme_done[2] & 15) << 8 |
                 (theme_seen[2] & 15) << 12,
                 0, 0, 0, 0, 1 << 30};
    memcpy(buf + sizeof(d) + sizeof(e) + sizeof(e2) + sizeof(e3) + sizeof(e4), e5, sizeof(e5));
    return (int)(sizeof(d) + sizeof(e) + sizeof(e2) + sizeof(e3) + sizeof(e4) + sizeof(e5));
}

static void save_write(const unsigned char *buf, int n)
{
    FILE *f = fopen("save.dat", "wb");
    if (!f) return;
    fwrite(buf, 1, n, f);
    fclose(f);
}

/* Guardar en segundo plano (mapa de la 1.5.2, al acabar la carrera): escribir save.dat en la Memory Stick son ~50 ms
 * y se hacia justo al aparecer la pantalla de fin (un tiron). Los datos se copian al momento y los escribe otro hilo;
 * game_save() espera a que termine antes de escribir, asi nunca se escriben dos a la vez */
static unsigned char save_bg_buf[352];
static int save_bg_len;
static volatile int save_bg_busy;
static SceUID save_bg_sema = -1;

static int save_bg_thread(SceSize args, void *argp)
{
    (void)args; (void)argp;
    for (;;) {
        if (sceKernelWaitSema(save_bg_sema, 1, NULL) < 0) return 0;
        save_write(save_bg_buf, save_bg_len);
        save_bg_busy = 0;
    }
    return 0;
}

static void save_bg_wait(void)
{
    while (save_bg_busy) sceKernelDelayThread(1000);
}

void game_save(void)
{
    save_pending = 0;
    save_bg_wait();
    unsigned char buf[352];
    int n = save_fill(buf);
    save_write(buf, n);
}

static void game_save_bg(void)
{
    if (save_bg_sema < 0) {
        save_bg_sema = sceKernelCreateSema("save_bg", 0, 0, 1, NULL);
        SceUID th = save_bg_sema >= 0 ? sceKernelCreateThread("save_bg", save_bg_thread, 0x30, 0x4000, PSP_THREAD_ATTR_USER, NULL) : -1;
        if (th < 0 || sceKernelStartThread(th, 0, NULL) < 0) {
            if (save_bg_sema >= 0) sceKernelDeleteSema(save_bg_sema);
            save_bg_sema = -1;
            game_save();   /* sin hilo: como siempre */
            return;
        }
    }
    save_pending = 0;
    save_bg_wait();
    save_bg_len = save_fill(save_bg_buf);
    save_bg_busy = 1;
    sceKernelSignalSema(save_bg_sema, 1);
}

void game_load(void)
{
    FILE *f = fopen("save.dat", "rb");
    /* partida nueva: PlayerInfo.ResetPlayerData empieza con 3 tablas (la del tutorial es una de ellas) */
    if (!f) { ginfo.hoverboards = 3; ginfo.boosters = 3; hb_fixed = 1; return; }
    int d[32];
    memset(d, 0, sizeof(d));
    int n = fread(d, 4, 32, f);
    int e[8], e2[8];
    memset(e, 0, sizeof(e)); memset(e2, 0, sizeof(e2));
    int ne = n == 32 ? (int)fread(e, 4, 8, f) : 0;
    int ne2 = ne == 8 ? (int)fread(e2, 4, 8, f) : 0;
    int e3[8];
    memset(e3, 0, sizeof(e3));
    int ne3 = ne2 == 8 ? (int)fread(e3, 4, 8, f) : 0;
    int e4[8];
    memset(e4, 0, sizeof(e4));
    int ne4 = ne3 == 8 ? (int)fread(e4, 4, 8, f) : 0;
    int e5[8];
    memset(e5, 0, sizeof(e5));
    int ne5 = ne4 == 8 ? (int)fread(e5, 4, 8, f) : 0;
    fclose(f);
    if (ne4 == 8 && (e4[7] >> 30 & 1)) {
        for (int w = 1; w <= 4; w++) hunt_items[3][w] = (e4[0] >> (7 * (w - 1))) & 127;
        hunt_year[3] = e4[1] & 0xff; paris_popup_year = (e4[1] >> 8) & 0xffff;
        char_theme_owned[3] = e4[2] & 15; char_theme_owned[11] = (e4[2] >> 4) & 15;
        char_theme_sel[3] = (e4[2] >> 8) & 7; char_theme_sel[11] = (e4[2] >> 11) & 7;
        celeb_theme_done[3] = (e4[2] >> 14) & 15; celeb_theme_done[11] = (e4[2] >> 18) & 15;
        if (e4[3] >> 9 & 1) { theme_seen[3] = e4[3] & 15; theme_seen[11] = (e4[3] >> 4) & 15; coco_seen = (e4[3] >> 8) & 1;
                              flamingo_celebrated = (e4[3] >> 10) & 1; }
    }
    if (ne5 == 8 && (e5[7] >> 30 & 1)) {
        for (int w = 1; w <= 4; w++) hunt_items[4][w] = (e5[0] >> (7 * (w - 1))) & 127;
        hunt_year[4] = e5[1] & 0xff; beijing_popup_year = (e5[1] >> 8) & 0xffff;
        char_theme_owned[2] = e5[2] & 15; char_theme_sel[2] = (e5[2] >> 4) & 7;
        celeb_theme_done[2] = (e5[2] >> 8) & 15; theme_seen[2] = (e5[2] >> 12) & 15;
    }
    if (ne >= 4) { dw_streak = e[0]; dw_last_paid = e[1]; ginfo.sboxes_pending = e[2]; ginfo.sboxes_opened = e[3]; }
    if (ne >= 6) { board_sel = e[4] - 1; board_owned = e[5]; }   /* se comprueba al cargar boards.bin */
    if (ne >= 7) { ginfo.opt_sound_off = e[6] & 1; ginfo.opt_season_off = (e[6] >> 1) & 1; ny_popup_year = (e[6] >> 8) & 0xff; }
    /* Score Booster: las partidas de antes empiezan con 3, como en la 1.7 (PlayerInfo: si no lo tiene, 3) */
    ginfo.boosters = ne2 >= 1 && (e2[0] >> 30 & 1) ? e2[0] & 0xffff : 3;
    if (ne2 >= 3) rio_popup_year = e2[2];
    if (ne2 >= 7) sydney_popup_year = e2[6];
    if (ne2 >= 8 && (e2[7] >> 30 & 1)) {
        keys = e2[7] & 0xffff; keys_popup_shown = (e2[7] >> 16) & 1;
        keys_first_mb = (e2[7] >> 17) & 1; keys_first_smb = (e2[7] >> 18) & 1;
        keys_gift = (e2[7] >> 19) & 1;
    }
    if (ne2 >= 6) { mb_booster_at = (e2[5] & 0xffff) - 1; mb_first_booster = (e2[5] >> 16) & 1; }
    if (ne2 >= 5) { eggs = e2[3] & 0xff; egg_year = (e2[3] >> 8) & 0xff; egg_box = (e2[3] >> 16) & 1; rome_popup_year = e2[4]; }
    if (ne >= 8) { hb_used = e[7] & 0xfff; hb_runs = (e[7] >> 12) & 15; hb_should = (e[7] >> 16) & 1; hb_shown = (e[7] >> 17) & 1; board_seen = (e[7] >> 18) & 0xfff; hb_fixed = (e[7] >> 30) & 1; }
    if (ne2 >= 2) board_seen = e2[1];
    if (ne3 >= 4 && (e3[3] >> 30 & 1)) {
        tokyo_popup_year = e3[0];
        for (int w = 1; w <= 4; w++) hunt_items[1][w] = (e3[1] >> (7 * (w - 1))) & 127;
        /* la ciudad con 3 bits: con & 3 la de Pekin (4) se leia 0 y la linea de abajo la convertia en Tokio */
        hunt_year[1] = e3[2] & 0xff; hunt_box = (e3[2] >> 8) & 7; hunt_box_city = (e3[2] >> 12) & 7;
        if (hunt_box && !hunt_box_city) hunt_box_city = 1;
        if (ne3 >= 7) {
            for (int w = 1; w <= 4; w++) hunt_items[2][w] = (e3[5] >> (7 * (w - 1))) & 127;
            hunt_year[2] = e3[6] & 0xff; miami_popup_year = (e3[6] >> 8) & 0xffff;
        }
        if (ne3 >= 8 && (e3[7] >> 31 & 1)) {
            char_theme_owned[0] = e3[7] & 15; char_theme_owned[1] = (e3[7] >> 4) & 15;
            char_theme_sel[0] = (e3[7] >> 8) & 7; char_theme_sel[1] = (e3[7] >> 11) & 7;
            celeb_theme_done[0] = (e3[7] >> 14) & 15; celeb_theme_done[1] = (e3[7] >> 18) & 15;
            int pc = (e3[7] >> 22) & 63;
            celeb_pend_char = pc == 63 ? -1 : pc; celeb_pend_theme = (e3[7] >> 28) & 7;
            int pb = (e3[4] >> 1) & 63;
            celeb_pend_board = pb ? pb - 1 : -1;
        }
        updates_reached = e3[3] & 0xffff;   /* bits 8 y 9 la 1.12, 10 y 11 la 1.13 */
    } else {
        /* partidas de antes: las actualizaciones cuyas tablas ya se vieron o se compraron cuentan como alcanzadas */
        for (int r = 7; r < 32; r++) if ((board_seen | board_owned) >> r & 1) updates_reached |= 1 << board_update(r);
    }
    /* misiones de la 1.10 (40 repetibles): quien venia de antes sigue en su grupo */
    if (!(ne3 >= 5 && e3[4] >= 1)) missions_upgrade_110();
    audio_set_mute(ginfo.opt_sound_off);
    if (n >= 4 && d[0] == 0x53535031) { ginfo.highscore = d[1]; ginfo.total_coins = d[2]; ginfo.hoverboards = d[3]; tutorial_completed = 1; return; }
    int v2 = d[0] == 0x53535032;
    if (n < 13 || (d[0] != SAVE_MAGIC && !v2)) return;
    ginfo.highscore = d[1]; ginfo.total_coins = d[2]; ginfo.hoverboards = d[3]; ginfo.hs500 = d[4]; ginfo.hs2000 = d[5];
    ginfo.boxes_pending = d[6]; ginfo.boxes_opened = d[7];
    upgrade_tier[PW_JETPACK] = d[8]; upgrade_tier[PW_SNEAKERS] = d[9]; upgrade_tier[PW_MAGNET] = d[10]; upgrade_tier[PW_DOUBLE] = d[11];
    tutorial_completed = v2 ? 1 : d[12];   /* quien ya jugo con la version anterior no repite el tutorial */
    if (n >= 20) {
        mission_set = d[13]; ginfo.tokens = d[14];
        mission_progress[0] = d[15]; mission_progress[1] = d[16]; mission_progress[2] = d[17]; ginfo.character = d[18];
    }
    if (!v2 && n >= 20 + TK_COUNT) for (int i = 0; i < TK_COUNT; i++) char_tokens[i] = d[20 + i];
    else if (v2) char_tokens[TK_TRICKY] = ginfo.tokens;   /* las fichas sin tipo de la v2 van a Tricky */
    if (!v2 && n >= 31) trophies_mask = d[30] & ((1 << NTROPHIES) - 1);
    if (!v2 && n >= 32) { owned14 = d[31] & 0xffff; hw_popup_year = (d[31] >> 16) & 0xff; xm_popup_year = ((unsigned)d[31] >> 24) & 0xff; }
    if (!v2 && n >= 20 && d[19]) { dw_day = (unsigned)d[19] >> 12; dw_paid = d[19] >> 11 & 1; dw_mask = d[19] & 0x7ff; }
    if (!hb_fixed) {
        /* partidas de antes del arreglo: empezaban con 0 tablas y el tutorial regalaba la suya, asi que tras el
         * tutorial (1 usada, 0 quedan) el aviso "Out of Boards?" se daba por visto sin salir nunca. Se les dan las 3 del
         * principio, no cuenta la del tutorial y el aviso vuelve a estar pendiente */
        ginfo.hoverboards += 3;
        if (hb_used > 0) hb_used--;
        hb_shown = 0; hb_should = 0; hb_runs = 0;
        hb_fixed = 1;
    }
    /* el personaje elegido se comprueba en game_init, cuando ya se sabe si esta Zombie Jake */
}

void scene_on_chunk_laid(int chunk) { (void)chunk; }

#ifdef AUTOTEST
/* para la prueba automatica: todo desbloqueado (personajes, Zombie Jake, trofeos, mejoras, tablas, headstarts) */
void game_debug_unlock_all(void)
{
    for (int i = 0; i < NCHARS; i++) if (!chars[i].event) char_tokens[chars[i].token] = chars[i].price;
    owned14 = 0x3f;
    trophies_mask = (1 << NTROPHIES) - 1;
    for (int k = 0; k < PW_COUNT; k++) upgrade_tier[k] = UPGRADE_MAX_TIER;
    ginfo.total_coins = 999999; ginfo.hoverboards = 99; ginfo.hs500 = 20; ginfo.hs2000 = 20;
    ginfo.boxes_pending = 5;
    ginfo.character = ext_ready(15) ? 15 : 0;   /* Prince K */
    char_show_model(ginfo.character);
    game_save();
    dlog("PRUEBA todo desbloqueado, personaje %s", chars[ginfo.character].name);
}

/* para la prueba automatica: abrir n cajas misteriosas de golpe */
/* prueba: una caja comprada en la tienda que debe dar la llave de la primera caja (MysteryBox.Roll de la 1.9) */
/* prueba: la caja del premio de la primera semana de la caza y el grupo de misiones con "que te pillen en N s" */
/* prueba: todos los trajes desbloqueados y la temporada de Miami jugada */
#ifndef AT_OUTFIT_CH
#define AT_OUTFIT_CH 1
#endif
void game_debug_outfit(void)
{
    updates_reached |= 1 << 6 | 1 << 7;
    char_theme_owned[0] = 2; char_theme_owned[1] = 2;   /* el 2o comprado; el 1o no, para ver su precio */
#if defined(AT_OUTFITRUN) || defined(AT_TEXLIST2)
    char_theme_sel[0] = 2; char_theme_sel[1] = 2;   /* en la prueba de carrera: lleva puesto el 2o traje */
#else
    char_theme_sel[0] = 0; char_theme_sel[1] = 0;
#endif
    keys = 999;
    int c = AT_OUTFIT_CH;
    ginfo.character = c;
    if (!is14(c) && chars[c].unlock != UL_FREE) char_tokens[chars[c].token] = chars[c].price;   /* desbloquea el personaje */
    theme_hi = theme_shown = 0; theme_for = c;
    char_show_model(c);
#ifdef AT_UNLOCKCH
    celeb_queue(c, 0);   /* prueba: la pagina de un personaje desbloqueado */
#endif
    dlog("PRUEBA trajes desbloqueados (char %d)", c);
}
#ifdef AT_BOARDCEL
void game_debug_boardcel(void) { celeb_queue_board(AT_BOARDCEL); dlog("PRUEBA tabla %d por celebrar", AT_BOARDCEL); }
#endif
void game_debug_huntbox(void)
{
    hunt_box = 1; hunt_box_city = hunt_city() ? hunt_city() : 1;
    ginfo.sboxes_pending++;
    mission_set = 7;
    dlog("PRUEBA caja de la caza semanal pendiente, misiones del grupo 8");
}
void game_debug_keybox(void)
{
    if (ginfo.boxes_opened < 3) ginfo.boxes_opened = 3;
    keys_first_mb = 0; keys_popup_shown = 1; ginfo.popup = 0;
    ginfo.boxes_pending++;
    mystery_open_type(0);
    dlog("PRUEBA caja con llave: %s icono %s", ginfo.reward, ginfo.reward_icon ? ginfo.reward_icon : "-");
}
void game_debug_boxes(int n)
{
    for (int i = 0; i < n; i++) { ginfo.boxes_pending++; mystery_open(); }
    dlog("PRUEBA %d cajas abiertas: %d trofeos, monedas %d", n, trophies_collected(), ginfo.total_coins);
}

/* para la prueba automatica: activar power-ups a voluntad */

/* prueba: romper la tabla como al chocar */
void game_debug_board_crash(void) { if (mods[MOD_HOVERBOARD].active) mods[MOD_HOVERBOARD].stop = STOP_STOP; }

void game_debug_powerup(int k)
{
    if (state != GS_RUNNING) return;
    switch (k) {
    case 0: mod_add(MOD_MAGNET); break;
    case 1: mod_add(MOD_SNEAKERS); break;
    case 2: mod_add(MOD_DOUBLE); break;
    case 3: start_jetpack(0, 0); break;
    case 4: if (ginfo.hoverboards < 1) ginfo.hoverboards = 1; in_board = 1; break;
    }
}
#endif
