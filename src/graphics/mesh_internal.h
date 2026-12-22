/**
 * @file mesh_internal.h
 * @brief Private to the graphics module: skinning palettes shared by the scene renderer and afterimages,
 * and the afterimages' component hooks.
 *
 * - Dependencies: math, ecs, graphics.h
 * - Thread affinity: same as the owning WPE_Ecs world
 */
#ifndef WPE_GRAPHICS_MESH_INTERNAL_H
#define WPE_GRAPHICS_MESH_INTERNAL_H

#include <stdint.h>

#include "graphics/graphics.h"

/* Whether a mesh renderer (with a model) is drawn through a skin. */
bool wpe__mesh_skinned(const WPE_MeshRenderer* mesh);
/* Matrices in a skinned mesh's palette. */
uint32_t wpe__palette_size(const WPE_MeshRenderer* mesh);
/* Writes a skinned mesh's wpe__palette_size() world-space skinning matrices. */
void wpe__fill_palette(const WPE_Ecs* ecs, const WPE_MeshRenderer* mesh, WPE_Mat4* out);

/* Afterimages hooks (afterimages.c; user_data: the asset manager): a copy starts without images; the remove
 * hook frees them and releases their models. */
void wpe__afterimages_on_add(WPE_Ecs* ecs, WPE_Entity entity, void* component, void* user_data);
void wpe__afterimages_on_remove(WPE_Ecs* ecs, WPE_Entity entity, void* component, void* user_data);

#endif /* WPE_GRAPHICS_MESH_INTERNAL_H */
