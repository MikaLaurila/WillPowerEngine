/**
 * @file procedural.h
 * @brief Procedurally generated models (single mesh, single material) such as planes and boxes.
 *
 * The results are ordinary WPE_Model objects (one root node with one mesh), so they render,
 * instantiate and cast/receive shadows exactly like imported models.
 *
 * - Dependencies: assets/model
 * - Thread affinity: any thread
 *
 * @author WillPowerEngine Team
 */
#ifndef WPE_ASSETS_PROCEDURAL_H
#define WPE_ASSETS_PROCEDURAL_H

#include "assets/model.h"

/**
 * Creates a model from raw geometry with one primitive and the given material.
 *
 * @param vertices Copied; `vertex_count` > 0.
 * @param indices Copied; triangle list, every index < vertex_count, index_count a multiple of 3.
 * @param material Copied; texture references must be WPE_MODEL_NONE (procedural models own no
 *                 textures). NULL uses the default material.
 * @param name Mesh/node name (copied; may be NULL).
 * @param out_model Receives the model; release with wpe_model_destroy().
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG, WPE_RESULT_ERROR_INVALID_ARG or
 *         WPE_RESULT_ERROR_OUT_OF_MEMORY.
 *
 * @thread_safety Any thread
 */
[[nodiscard]] WPE_Result wpe_model_create_mesh(const WPE_MeshVertex* vertices, uint32_t vertex_count,
                                               const uint32_t* indices, uint32_t index_count,
                                               const WPE_Material* material, const char* name,
                                               WPE_Model** out_model);

/** @return A copy of the default material with the given diffuse color, tuned roughness and no textures.
 * @thread_safety Any thread */
WPE_Material wpe_material_solid(WPE_Vec4 color, float metallic, float roughness);

/**
 * Creates a flat XZ plane centered at the origin facing +Y, split into `segments` x `segments`
 * quads (more segments give smoother per-vertex lighting without subdivision). UVs span [0, 1].
 *
 * @thread_safety Any thread
 */
[[nodiscard]] WPE_Result wpe_model_create_plane(float size, uint32_t segments, const WPE_Material* material,
                                                WPE_Model** out_model);

/** Creates an axis-aligned box centered at the origin with per-face normals and UVs. @thread_safety Any
 * thread */
[[nodiscard]] WPE_Result wpe_model_create_box(WPE_Vec3 size, const WPE_Material* material,
                                              WPE_Model** out_model);

/** The most quads wpe_model_create_box_segments() makes. */
#define WPE_MODEL_MAX_BOX_QUADS (1u << 20)

/**
 * wpe_model_create_box() with its faces split into a grid of quads: vertices for the light, and for bulges in
 * the ground (WPE_Bulge) to move.
 *
 * @param segments Quads along X, Y and Z, 1..1024 each, at most WPE_MODEL_MAX_BOX_QUADS in all.
 * @thread_safety Any thread
 */
[[nodiscard]] WPE_Result wpe_model_create_box_segments(WPE_Vec3 size, const uint32_t segments[3],
                                                       const WPE_Material* material, WPE_Model** out_model);

/**
 * Creates a UV sphere centered at the origin (latitude rings from pole to pole, longitude segments
 * around +Y). UVs wrap once around and run from the top pole (v = 0) to the bottom (v = 1).
 *
 * @param rings 2..512. @param segments 3..1024.
 * @thread_safety Any thread
 */
[[nodiscard]] WPE_Result wpe_model_create_sphere(float radius, uint32_t rings, uint32_t segments,
                                                 const WPE_Material* material, WPE_Model** out_model);

/**
 * Builds a model from a primitive description (a ".prim" JSON file, see docs/assets.md), e.g.
 * `{"shape": "box", "size": [1, 2, 1], "color": [0.9, 0.5, 0.1], "roughness": 0.4}`.
 * Shapes: "plane" (size, segments), "box" (size [x, y, z], segments: one number or [x, y, z]), "sphere"
 * (radius, rings, segments). Material keys: color (RGB or RGBA, sRGB), metallic, roughness, emissive (RGB),
 * double_sided; boxes take "faces" (per-face vertex colors, a top-to-bottom gradient on upright faces);
 * texture keys (texture, tile, tile_space, filter) are read but need wpe_model_load_primitive() to load the
 * image. Unknown keys are errors.
 *
 * @param name Used in error messages (usually the asset path).
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG, WPE_RESULT_ERROR_PARSE (logged with the reason)
 *         or WPE_RESULT_ERROR_OUT_OF_MEMORY.
 *
 * @thread_safety Any thread
 */
[[nodiscard]] WPE_Result wpe_model_parse_primitive(const char* text, size_t size, const char* name,
                                                   WPE_Model** out_model);

/**
 * wpe_model_parse_primitive() with textures: a description's "texture" (an asset path read through
 * `options->vfs`, downscaled to `options->max_texture_size`) becomes the diffuse texture, box-mapped every
 * "tile" meters (1; 0: the shape's own UVs) in "tile_space" "world" (default) or "object", sampled with
 * "filter" "linear" (default) or "nearest". A texture that can't be read or decoded is logged and left out.
 *
 * @param options May be NULL (then a description with a texture loads untextured, logged).
 * @return As wpe_model_parse_primitive().
 *
 * @thread_safety Any thread
 */
[[nodiscard]] WPE_Result wpe_model_load_primitive(const char* text, size_t size, const char* name,
                                                  const WPE_ModelLoadOptions* options, WPE_Model** out_model);

#endif /* WPE_ASSETS_PROCEDURAL_H */
