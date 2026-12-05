/*
 * BOLOS - reading the swing from the IMU
 *
 * Pure C, no LVGL: the app, the simulator's synthetic arm and the bench on
 * the Mac all feed it the same samples.
 *
 * Nothing here assumes how the watch is held. Every quantity is a dot or a
 * cross product between vectors measured in the sensor's own frame (the
 * gyro's turn and the accelerometer's pull), so a rotation of the whole
 * watch - on the wrist, in the hand, upside down - changes the samples and
 * not the answer. README.md, "How the swing is read", has the argument.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define BO_SW_N 512                     /* ~4 s at 125 Hz */

typedef struct {
    uint32_t t;                         /* ms */
    float a[3];                         /* g, specific force */
    float g[3];                         /* dps */
} bo_imu_s;

typedef struct {
    float min_dps;                      /* slower than this is not a swing */
    float full_dps;                     /* this fast is the fastest ball */
    float dir_gain;                     /* release angle -> ball angle */
    float spin_gain;                    /* m/s of hook per degree of twist */
    float lift_lag_ms;                  /* the touch reports a lift this late */
    int   gyro_sign;                    /* 0: decided by the data, +1 / -1 forced */
} bo_swing_cfg_t;

enum {
    BO_SW_OK = 0,
    BO_SW_NONE,                         /* no movement at all */
    BO_SW_WEAK,                         /* moved, but too slow */
    BO_SW_SHORT,                        /* fast, but not a swing (a twitch) */
    BO_SW_TIMEOUT,                      /* wrist: nothing in time */
};

typedef struct {
    int   why;                          /* BO_SW_* */
    float speed;                        /* ball, m/s */
    float angle;                        /* rad, + to the right */
    float spin;                         /* hook, m/s, + to the right */
    /* what was measured, for the readout and the log */
    float peak_dps;                     /* swing rate at release */
    float sweep_deg;                    /* forward swing */
    float back_deg;                     /* backswing */
    float dir_deg;                      /* raw release direction off the swing's plane */
    float twist_deg;                    /* wrist turn in the last quarter second */
    float acc_g;                        /* |a| at release */
    float gyro_check;                   /* +1: gyro and accelerometer agree on the sign */
    int   clipped;                      /* samples at the sensor's range near release */
    int   n;                            /* samples used */
    float hz;                           /* their rate */
    uint32_t t_peak;
} bo_throw_t;

typedef struct {
    bo_imu_s s[BO_SW_N];
    int      head, count;
    uint32_t t_arm;
    bo_swing_cfg_t cfg;
    /* the wrist's live reading */
    int      w_phase;                   /* 0 waiting, 1 first swing, 2 second */
    float    w_u1[3];
    float    w_sweep1, w_sweep2, w_peak2;
    int      w_peak2_idx;               /* absolute sample count at the peak */
    uint32_t w_peak2_t;
    uint32_t w_t2;                      /* when the second swing began */
    uint32_t total;                     /* samples ever added */
} bo_swing_t;

void bo_swing_defaults(bo_swing_cfg_t *c);
void bo_swing_reset(bo_swing_t *sw, uint32_t t_arm);
void bo_swing_add(bo_swing_t *sw, const bo_imu_s *s);

/* The hand: the thumb left the screen at t_lift (ms, as the touch saw it). */
void bo_swing_eval_hand(bo_swing_t *sw, uint32_t t_lift, bo_throw_t *out);

/* The wrist: call after every sample. 0 still waiting, 1 thrown (out filled),
 * -1 gave up (out->why says why). */
int bo_swing_poll_wrist(bo_swing_t *sw, uint32_t now, uint32_t timeout_ms, bo_throw_t *out);

/* ball speed for a swing rate, the same mapping the throw uses */
float bo_swing_speed_of(const bo_swing_cfg_t *c, float dps);
