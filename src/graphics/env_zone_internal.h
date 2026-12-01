/**
 * @file env_zone_internal.h
 * @brief Private: the environment zone's hooks, registered by wpe_graphics_register_components(). Not a
 * public API.
 */
#ifndef WPE_GRAPHICS_ENV_ZONE_INTERNAL_H
#define WPE_GRAPHICS_ENV_ZONE_INTERNAL_H

#include "graphics/env_zone.h"

/* `user_data` is the asset manager: the add hook takes a reference to the grade's LUT image, the remove hook
 * gives it back. */
void wpe__env_zone_on_add(WPE_Ecs* ecs, WPE_Entity entity, void* component, void* user_data);
void wpe__env_zone_on_remove(WPE_Ecs* ecs, WPE_Entity entity, void* component, void* user_data);

#endif /* WPE_GRAPHICS_ENV_ZONE_INTERNAL_H */
