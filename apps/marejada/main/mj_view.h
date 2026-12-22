/*
 * MAREJADA - the view: the sky, the light, the camera, and a frame built
 * from the state of the race
 */
#pragma once

#include "mj.h"
#include "mj_ras.h"
#include "mj_sea.h"

enum { SKY_DAY = 0, SKY_DUSK, SKY_GREY, SKY_NIGHT, SKY_N };

typedef struct {
    uint16_t  *sky;
    int        sky_w, sky_h, sky_hor;
    int        sky_id;
    mj_light_t light;
} view_t;

bool view_sky(view_t *v, int id);               /* from the pack              */
void view_free(view_t *v);

void cam_set(mj_cam_t *c, v3 pos, float yaw, float pitch, float roll, float f);
void view_sky_frame(const view_t *v, ras_frame_t *f, const mj_cam_t *cam);
