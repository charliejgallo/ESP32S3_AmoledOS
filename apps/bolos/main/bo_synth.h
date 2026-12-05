/*
 * BOLOS - a synthetic arm that makes IMU samples
 *
 * The simulator has no IMU worth the name, so the swing is made here: a
 * shoulder, an arm that swings, sweeps sideways and twists, and a watch
 * fixed to it on the wrist or in the hand at any angle. From the arm's
 * motion come the samples a QMI8658 would give (gravity plus the hand's
 * acceleration, the turn in degrees a second, its noise, its bias and its
 * range), and those go through the same reader as the board's.
 *
 * Two ways to drive it: a scripted swing (a profile with its peak rate, its
 * sideways sweep and its twist), and a live one whose angles the app sets
 * from the mouse in the simulator.
 */
#pragma once

#include "bo_swing.h"
#include "bo_vec.h"

enum { BO_HOLD_WRIST = 0, BO_HOLD_HAND = 1 };

typedef struct {
    float omega_dps;                    /* swing rate at the bottom */
    float back_deg;                     /* backswing, and follow-through */
    float lat_dps;                      /* hand moving sideways at release, + right */
    float twist_deg;                    /* wrist turn just before release, + clockwise from above */
    int   hold;                         /* BO_HOLD_* */
    v3    mount;                        /* an extra turn of the watch (axis * angle, rad) */
    float yaw_deg;                      /* where the bowler faces: must not matter */
    float noise;                        /* 0 clean, 1 like the sensor */
    float lift_ms;                      /* the hand: thumb off, relative to the bottom */
    uint32_t seed;
} bo_synth_params_t;

typedef struct {
    float beta, delta, psi;             /* swing, sideways, twist (rad) */
} bo_pose_t;

typedef struct {
    bo_synth_params_t p;
    m3   mount;                         /* the watch in the arm's frame */
    float len;                          /* shoulder to watch */
    v3   bias;                          /* dps */
    uint32_t rng;
    /* the script */
    float t_still, t_back, t_fwd, t_rel, t_end;
    /* live */
    bo_pose_t live_target, live_pose, live_vel;
    bo_pose_t hist[3];
    int   nhist;
} bo_synth_t;

void bo_synth_defaults(bo_synth_params_t *p);
void bo_synth_init(bo_synth_t *s, const bo_synth_params_t *p);

/* the scripted swing: its pose at t seconds from the start */
bo_pose_t bo_synth_pose(const bo_synth_t *s, float t);
/* one sample at t (seconds from the start) of the scripted swing */
void bo_synth_sample(bo_synth_t *s, float t, bo_imu_s *out);
/* when the arm is at the bottom, and how long the whole thing lasts */
float bo_synth_release_t(const bo_synth_t *s);
float bo_synth_duration(const bo_synth_t *s);

/* live: set where the arm should be, then ask for a sample every tick */
void bo_synth_live_target(bo_synth_t *s, float beta, float delta, float psi);
void bo_synth_live_sample(bo_synth_t *s, float dt, uint32_t t_ms, bo_imu_s *out);
