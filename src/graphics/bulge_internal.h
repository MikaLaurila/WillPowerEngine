/**
 * @file bulge_internal.h
 * @brief Private to the graphics module: collecting ground bulges for the scene renderer.
 *
 * - Dependencies: graphics/material_shader, ecs, assets/model
 * - Thread affinity: thread owning the world
 *
 * @author WillPowerEngine Team
 */
#ifndef WPE_GRAPHICS_BULGE_INTERNAL_H
#define WPE_GRAPHICS_BULGE_INTERNAL_H

#include <stdint.h>

#include "assets/model.h"
#include "ecs/ecs.h"
#include "graphics/material_shader.h"

/** Fills `out` with the world's bulges that move anything, at most `max`; returns how many. */
uint32_t wpe__collect_bulges(const WPE_Ecs* ecs, WPE_BulgeUniforms* out, uint32_t max);

/** Copies the bulges that may touch a world-space `box` to `out` (room for `count`); returns how many.
 * `out_reach` gets the farthest they can move a vertex together (meters). */
uint32_t wpe__select_bulges(const WPE_BulgeUniforms* bulges, uint32_t count, const WPE_Aabb* box,
                            WPE_BulgeUniforms* out, float* out_reach);

#endif /* WPE_GRAPHICS_BULGE_INTERNAL_H */
