/*
 * MILA KART - the worlds (see kt_theme.h)
 */
#include "kt_theme.h"

#ifndef N_
#define N_(s) (s)
#endif

const kt_theme_t kt_themes[KW_WORLDS] = {
    [KW_BAY] = {
        .title = N_("Bahía"), .card = 0x1AA7C8, .laps = 3,
        .sun = { 0.42f, 0.38f, 0.82f }, .amb = 0.30f, .dif = 0.62f,
        .sh = { 0.36f, 0.42f, 0.60f }, .su = { 1.14f, 1.09f, 1.00f },
        .haze = 0xBFE6F2, .mid = 0x7CCBF4, .top = 0x2F8CE4,
        .cloud = 0.94f, .cloud_lo = 0xB9D4EC, .cloud_hi = 0xFFFFFF,
        .isle = 0x6FAFC8, .isle_h = 0.075f, .isle_min = 0.60f,
        .sand = { 0xE2BF82, 0xFFEBB8 }, .grass = { 0x3E8F33, 0x9AD44A }, .rock = { 0x8B6554, 0xDDB68C }, .g0 = 2.6f, .g1 = 4.4f,
        .tar = { 0x8B8A9E, 0x767589, 0xA39AA0 }, .edge = 0xE8CF98, .line = 0xF6EFDC, .kerb = { 0xFF5F48, 0xFFF6E6 },
        .stone = { 0xC79A72, 0x8A6154, 0xE6C296 },
        .wall = { 0xE9D3A8, 0xC9A678 }, .wood = { 0xB98350, 0xA8743F, 0xC8925C, 0x9C6B3E }, .cloth = { 0xFFF4DE, 0x19A9A0 }, .board = { 0x1F6E8C, 0xFFE27A },
        .sea = { 0x7FF0DC, 0x2CD2CC, 0x0F8FC4 }, .foam = 0xF2FFFF, .sea_speed = 1,
        .m_stone = 0xC6A585, .m_leaf = 0x3E9A3C, .m_frond = 0x4DB23E, .m_frond2 = 0x8CD04A,
        .gravity = 22, .slow = 15, .dust = 0xEFD8A2, .splash = 0xF2FFFF, .lamp = 0xFFC060,
    },
    [KW_RUST] = {
        /* Explorador's red desert, at the end of an afternoon that never ends */
        .title = N_("Óxido"), .card = 0xD2603A, .laps = 2,
        .sun = { -0.55f, 0.30f, 0.62f }, .amb = 0.27f, .dif = 0.68f,
        .sh = { 0.44f, 0.34f, 0.44f }, .su = { 1.18f, 1.04f, 0.92f },
        .haze = 0xF4C79C, .mid = 0xE8A27C, .top = 0x8E5C78,
        .cloud = 0.35f, .cloud_lo = 0xE7A98C, .cloud_hi = 0xFFE2C2,
        .isle = 0xB9674E, .isle_h = 0.17f, .isle_min = 0.40f, .stars = 0.25f,
        .body = { { 0.31f, 0.62f, 0.155f, 0xF6D9B4, 0xA8707A, 0.45f }, { 0.44f, 0.82f, 0.045f, 0xFFF0D8, 0xB08088, 0.30f } },
        .sand = { 0xC96F45, 0xF0A66E }, .grass = { 0xA94E33, 0xDC8653 }, .rock = { 0x6E3330, 0xC2714E }, .g0 = 5.0f, .g1 = 9.0f,
        .tar = { 0x7C6B78, 0x67586A, 0x9A7A78 }, .edge = 0xDF8E5C, .line = 0xFFE9C8, .kerb = { 0x37C6C0, 0xFFF1DE },
        .stone = { 0xB55E44, 0x733734, 0xE59A6C },
        .wall = { 0xF3EDE4, 0xD2C8C4 }, .wood = { 0xA9A6B2, 0x918E9C, 0xBCB9C2, 0x84818F }, .cloth = { 0xFFF4E4, 0xFF7A3C }, .board = { 0x5A2C4A, 0x8CFFF0 },
        .sea = { 0xE79A66, 0xD98555, 0xC9714A }, .foam = 0xF6B684, .dry = true, .sea_speed = 0,
        .m_stone = 0xB2624A, .m_leaf = 0x9C5A3C, .m_frond = 0xC77848, .m_frond2 = 0xE6A468,
        .gravity = 13, .slow = 15.5f, .dust = 0xE9A574, .splash = 0xF2B88A, .lamp = 0x8CFFF0,
    },
    [KW_SCRAP] = {
        /* the scrapyard of Chatarra's robots, with the sun going down */
        .title = N_("Desguace"), .card = 0x8B5FC0, .laps = 2,
        .sun = { 0.72f, -0.30f, 0.46f }, .amb = 0.30f, .dif = 0.66f,
        .sh = { 0.42f, 0.36f, 0.60f }, .su = { 1.20f, 1.02f, 0.84f },
        .haze = 0xF7B08A, .mid = 0xC77FA0, .top = 0x46407E,
        .cloud = 0.80f, .cloud_lo = 0x8E6496, .cloud_hi = 0xFFC79A,
        .isle = 0x6B4C74, .isle_h = 0.12f, .isle_min = 0.30f, .stars = 0.5f,
        .body = { { 0.93f, 0.13f, 0.085f, 0xFFF2C0, 0xFFD98A, 0 }, { 0 } },
        .sand = { 0x7E6A62, 0xB79C86 }, .grass = { 0x5C6A4C, 0x96A266 }, .rock = { 0x59453F, 0xA6714C }, .g0 = 3.6f, .g1 = 6.4f,
        .tar = { 0x6D6C7C, 0x5B5A6B, 0x847A80 }, .edge = 0x9C8674, .line = 0xFFD75E, .kerb = { 0xFFC928, 0x33323E },
        .stone = { 0xB3714A, 0x7A4A3E, 0x6FA39A },
        .wall = { 0xD8653C, 0x3E8FA6 }, .sheet = true, .wood = { 0x9A8478, 0x857066, 0xAD9484, 0x77655E }, .cloth = { 0xFFE9A8, 0xE0503A }, .board = { 0x2C2A38, 0xFFC928 },
        .sea = { 0x7B6470, 0x665366, 0x54465E }, .foam = 0x9A7E80, .dry = true, .sea_speed = 0,
        .m_stone = 0x8D7468, .m_leaf = 0x6C7C48, .m_frond = 0x7E8C4E, .m_frond2 = 0xA8AC64,
        .gravity = 22, .slow = 12.5f, .dust = 0xC4AA94, .splash = 0xB09A92, .lamp = 0xFFD070,
    },
    [KW_GARDEN] = {
        /* Mila's garden at night, as big as it is for a cat in a small kart */
        .title = N_("Jardín"), .card = 0x3E9A62, .laps = 2,
        .sun = { -0.30f, 0.52f, 0.80f }, .amb = 0.34f, .dif = 0.60f,
        .sh = { 0.30f, 0.36f, 0.62f }, .su = { 0.90f, 1.00f, 1.10f },
        .haze = 0x3C5C8C, .mid = 0x27407A, .top = 0x121C4A,
        .cloud = 0.30f, .cloud_lo = 0x2C4478, .cloud_hi = 0x7C9CCB,
        .isle = 0x1E3A56, .isle_h = 0.20f, .isle_min = 0.10f, .stars = 1,
        .body = { { 0.27f, 0.60f, 0.105f, 0xFFF8DC, 0x5E74A8, 0.18f }, { 0 } },
        .sand = { 0x9C7A5C, 0xD8B98C }, .grass = { 0x2F8A4A, 0x8FE06A }, .rock = { 0x6E6A78, 0xB2AEBC }, .g0 = 0.8f, .g1 = 2.4f,
        .tar = { 0xC2A68A, 0xA98C74, 0xD4B898 }, .edge = 0x5FA85A, .line = 0xFFF6DC, .kerb = { 0xFF6FA8, 0xFFF6E6 },
        .stone = { 0xB07A4E, 0x74492F, 0xD8A874 },
        .wall = { 0xE08A5A, 0xC46A42 }, .wood = { 0xD8A070, 0xC68C5C, 0xE8B484, 0xB87E50 }, .cloth = { 0xFFF4DE, 0xFF6FA8 }, .board = { 0x2A3C78, 0xFFE27A },
        .sea = { 0x5FA8C8, 0x2C6CA8, 0x163E7C }, .foam = 0xBFE2FF, .sea_speed = 0.35f,
        .m_stone = 0xA6A2B0, .m_leaf = 0x3FA552, .m_frond = 0x58C25C, .m_frond2 = 0x9CE070,
        .gravity = 22, .slow = 15, .dust = 0xA8CF8C, .splash = 0xD8F0FF, .lamp = 0xFFE08A,
    },
};
const kt_theme_t *kt_th = &kt_themes[KW_BAY];
int kt_world_id;

void kt_theme_set(int world)
{
    kt_world_id = world < 0 || world >= KW_WORLDS ? KW_BAY : world;
    kt_th = &kt_themes[kt_world_id];
}
