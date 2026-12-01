/*
 * GOLFITO - the six courses' looks (see gt_theme.h)
 */
#include "gt_theme.h"

#ifndef N_
#define N_(s) (s)
#endif

const gt_theme_t gt_themes[GT_TH_COUNT] = {
    [GT_TH_BEACH] = {
        .name = N_("Bahía Coco"),
        .tag = N_("Playa tropical, palmeras y una laguna"),
        .turf = { 0x2FD58C, 0x24C47E }, .turf_fleck = 0x7BF0B4,
        .wall_style = GT_WS_BAMBOO, .wall = { 0xF0CC7A, 0xC99A48, 0x8A5E28, 0x5E3C18 }, .wall_h = 14,
        .haz = { 0x0B86C2, 0x39D6EA, 0xF4FFFF },
        .sand = { 0xF6E2A8, 0xE7CB8A }, .ice = { 0xBDF4FF, 0x8FE3F5 }, .paint = { 0x1FB4A0, 0xFFE070 },
        .bg = { 0xF7E3B2, 0xEBD098, 0xD8BB82, 0x1777CC }, .bg_h = -5,
        .accent = { 0xFF5E7E, 0xFFD23F, 0x3FE0FF }, .flag = 0xFF3B5C,
        .ui = { 0x19B9DC, 0x0A5A8A, 0xFFFFFF }, .ball = 0xFFFFFF,
    },
    [GT_TH_CANDY] = {
        .name = N_("Reino Caramelo"),
        .tag = N_("Un castillo de golosinas y un río de chocolate"),
        .turf = { 0x8DEBCB, 0x7ADDBB }, .turf_fleck = 0xC8FFEB,
        .wall_style = GT_WS_CANDY, .wall = { 0xFFFFFF, 0xF2384F, 0xA81E36, 0xFFD6E0 }, .wall_h = 15,
        .haz = { 0x3E1D0C, 0x7A4122, 0xF2D4A8 },
        .sand = { 0xFFF3F8, 0xF7D7E8 }, .ice = { 0xC6F1FF, 0x9BE2FF }, .paint = { 0xFFD24D, 0x8F5BFF },
        .bg = { 0xFF9ACB, 0xFF84BC, 0xFFC6E0, 0xFFFFFF }, .bg_h = -6,
        .accent = { 0xFFE14D, 0x6FD3FF, 0xFF5FA8 }, .flag = 0x8A4DFF,
        .ui = { 0xFF6FAE, 0x9C2F6E, 0xFFFFFF }, .ball = 0xFFFFFF,
    },
    [GT_TH_JUNGLE] = {
        .name = N_("Templo Jade"),
        .tag = N_("Ruinas en la selva, antorchas y un río"),
        .turf = { 0x74CC4E, 0x64BA42 }, .turf_fleck = 0xA6E874,
        .wall_style = GT_WS_STONE, .wall = { 0xC4BEA2, 0x99937A, 0x625E4A, 0x4F9A3A }, .wall_h = 18,
        .haz = { 0x0C5752, 0x27A094, 0xCFF5E6 },
        .sand = { 0xDCC48A, 0xC9AE74 }, .ice = { 0xB8F0E0, 0x8DDCC8 }, .paint = { 0xD9B45A, 0x2AB37E },
        .bg = { 0x2F6E2B, 0x235A21, 0x47952F, 0x8C8466 }, .bg_h = -6,
        .accent = { 0xFF9A1F, 0x7CF0C0, 0xFFE070 }, .flag = 0xFFC21F,
        .ui = { 0x2FA35C, 0x14532E, 0xFFFFFF }, .ball = 0xFFFFFF,
    },
    [GT_TH_SPACE] = {
        .name = N_("Órbita Nueve"),
        .tag = N_("Una estación en el espacio, portales e imanes"),
        .turf = { 0x5D4EDB, 0x5244C8 }, .turf_fleck = 0x8C80FF,
        .wall_style = GT_WS_METAL, .wall = { 0xD2DBE8, 0x8F9BB0, 0x4A5468, 0x3CF2FF }, .wall_h = 14,
        .haz = { 0x03040F, 0x150B3A, 0x9A6CFF },
        .sand = { 0x9A8F7A, 0x7D7262 }, .ice = { 0xA9F5FF, 0x6FE2FF }, .paint = { 0x3CF2FF, 0xFF4FD8 },
        .bg = { 0x060920, 0x0E1438, 0x5B2A86, 0x1E5FA8 }, .bg_h = -64,
        .accent = { 0x3CF2FF, 0xFF4FD8, 0xB8FF5C }, .flag = 0x3CF2FF,
        .ui = { 0x6A5CFF, 0x1E1760, 0xFFFFFF }, .ball = 0xFFFFFF,
    },
    [GT_TH_FAIR] = {
        .name = N_("Feria de Medianoche"),
        .tag = N_("Un parque de diversiones de noche, con luces"),
        .turf = { 0xE3304F, 0xCF2646 }, .turf_fleck = 0xFF7A8E,
        .wall_style = GT_WS_FAIR, .wall = { 0xFFD35A, 0xE3A52C, 0x9C6614, 0xFFF4B8 }, .wall_h = 15,
        .haz = { 0x0F4A8A, 0x3A8FE0, 0xC4ECFF },
        .sand = { 0xF2D8A0, 0xDDBE80 }, .ice = { 0xC6F1FF, 0x9BE2FF }, .paint = { 0xFFD35A, 0x2A2F6E },
        .bg = { 0x1D2142, 0x272C55, 0x14172F, 0xFFB347 }, .bg_h = -6,
        .accent = { 0xFFE46B, 0x5CF0FF, 0xFF5CD6 }, .flag = 0xFFE46B,
        .ui = { 0xE3304F, 0x4A0C24, 0xFFFFFF }, .ball = 0xFFFFFF,
    },
    [GT_TH_REEF] = {
        .name = N_("Arrecife Hondo"),
        .tag = N_("En el fondo del mar, entre corales y peces"),
        .turf = { 0x22B4CC, 0x1CA2BA }, .turf_fleck = 0x6FE4F2,
        .wall_style = GT_WS_CORAL, .wall = { 0xFF9A7E, 0xF06A5C, 0xB23A3A, 0xFFD0A0 }, .wall_h = 15,
        .haz = { 0x03122E, 0x0B3570, 0x47C9FF },
        .sand = { 0xEDDCAE, 0xD9C38E }, .ice = { 0xC8F8FF, 0x9EEBFA }, .paint = { 0xFFE27A, 0xB38BFF },
        .bg = { 0x2E6E96, 0x3C82AA, 0x24587C, 0x9CFFEE }, .bg_h = -7,
        .accent = { 0xFFE27A, 0x9CFFEE, 0xFF7AC8 }, .flag = 0xFFD447,
        .ui = { 0x1F96C8, 0x0A3D66, 0xFFFFFF }, .ball = 0xFFFFFF,
    },
};
