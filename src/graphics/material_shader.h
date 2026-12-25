/**
 * @file material_shader.h
 * @brief Shader program that renders WPE_Model primitives with their WPE_Material.
 *
 * Lighting is hybrid:
 * - Per vertex: ambient, up to WPE_MAX_OBJECT_LIGHTS point/spot lights (diffuse + Blinn-Phong
 *   specular, smooth range falloff, spot cones) and the main directional light ("sun"). Combined
 *   with adaptive subdivision near the camera, this keeps vertex lighting smooth at close range.
 * - Per pixel: the sun's shadow (PCF-filtered shadow map) and, for normal-mapped materials, the
 *   sun's diffuse/specular evaluated with the tangent-space normal from the normal map.
 * Material inputs are sampled per pixel; metallic-roughness materials are converted per pixel
 * (diffuse = base * (1 - metallic), specular = mix(0.04, base, metallic), gloss = 1 - roughness).
 * Ambient light also reflects specularly (uniform environment). Blob shadows darken the lit color per pixel
 * (not emission). Reflective meshes (`reflection`) then take a mirrored environment (WPE_ReflectionUniforms)
 * screen-blended over them, the retro chrome of a car's paint; fog is applied last.
 * Skinning (up to 4 weighted joints per vertex) runs in the vertex shader when a palette is given.
 *
 * - Dependencies: renderer, assets
 * - Thread affinity: the program is immutable; shaders run concurrently on worker threads
 *
 * @author WillPowerEngine Team
 */
#ifndef WPE_GRAPHICS_MATERIAL_SHADER_H
#define WPE_GRAPHICS_MATERIAL_SHADER_H

#include "assets/model.h"
#include "renderer/renderer.h"

/** Point/spot lights evaluated per object (the most influential ones are chosen). */
#define WPE_MAX_OBJECT_LIGHTS 4u
/** Blob shadows (WPE_BlobShadow) one draw takes at once (those nearest the camera are chosen). */
#define WPE_MAX_DRAW_BLOB_SHADOWS 8u
/** Clip planes a mesh can be cut by at once (WPE_MeshRenderer.clip_normal): enough for a wedge or a chunk. */
#define WPE_MAX_CLIP_PLANES 3u

typedef enum WPE_FogMode {
    WPE_FOG_NONE = 0,
    WPE_FOG_LINEAR,      /* 0 at fog_start, 1 at fog_end (view distance). */
    WPE_FOG_EXPONENTIAL, /* 1 - exp(-density * distance). */
} WPE_FogMode;

/* Height fog (ground mist): a layer of fog lying low. Below `height` it is `density` thick; above, it
 * thins by a factor e every `falloff` meters. How much of it covers a point is the mist along the whole
 * line of sight from the camera, so a camera inside the layer looks through it in every direction, and one
 * above it sees the mist pooled in low places. Zero-initialized: none. */
typedef struct WPE_HeightFog {
    float density;  /* Per meter inside the layer, like exponential fog's (0: no height fog). */
    float height;   /* World Y of the layer's top. */
    float falloff;  /* Meters above `height` over which it thins to 1/e (at least 0.01). */
    WPE_Vec3 color; /* sRGB, 0..1. */
} WPE_HeightFog;

typedef struct WPE_FogParams {
    WPE_FogMode mode;
    WPE_Vec3 color;
    float start;
    float end;
    float density;
    WPE_HeightFog height; /* On top of the distance fog. */
    /* Runtime, set by wpe_fog_set_camera() (the scene renderer does it each frame): the camera's height and
     * the share of the mist below it, which every pixel needs. */
    float camera_y;
    float camera_term;
} WPE_FogParams;

/** How material textures are filtered: as their samplers say, or one filter for every texture. */
typedef enum WPE_TextureFiltering {
    WPE_TEXTURE_FILTERING_MATERIAL = 0, /* Each texture's own sampler (glTF). */
    WPE_TEXTURE_FILTERING_NEAREST,
    WPE_TEXTURE_FILTERING_BILINEAR,
    WPE_TEXTURE_FILTERING_THREE_POINT, /* Nintendo 64 style (WPE_FILTER_THREE_POINT). */
} WPE_TextureFiltering;

/** A retro water surface's waves (WPE_Water) as the shader applies them. */
typedef struct WPE_WaveUniforms {
    float amplitude;  /* Meters the surface rises and falls. */
    float wavelength; /* Meters between the first wave's crests (the second's are 3/4 of it). */
    float speed;      /* Meters per second the crests travel. */
    float shimmer;    /* Brightness change, 0..1. */
    float time;       /* Seconds. */
} WPE_WaveUniforms;

/** The scene's wind (WPE_WindSettings) for one mesh, as the shader applies it. */
typedef struct WPE_WindUniforms {
    float dir_x, dir_z; /* Unit direction the wind blows toward. */
    float amount; /* Meters the mesh's top moves in a full gust (the wind's strength x the mesh's wind). */
    float gust_k; /* 2 pi / the gust size. */
    float gust_speed; /* Meters per second. */
    float flutter;    /* 0..1. */
    float time;       /* Seconds. */
    /* A local position p's height in the model, 0 at its lowest point (it doesn't move) and 1 at its highest
     * (it moves the whole amount): dot(height, p) + height_base. */
    WPE_Vec3 height;
    float height_base;
} WPE_WindUniforms;

/** One bulge in the ground (WPE_Bulge) as the shader applies it. */
typedef struct WPE_BulgeUniforms {
    WPE_Vec3 center;    /* World space, at the height of the ground's surface. */
    float dir_x, dir_z; /* Unit direction (on the ground) a ridge travels in. */
    float height;       /* Meters the crest rises (negative: sinks). */
    float half_width;   /* Meters from the crest to where the ground is flat again. */
    float half_length;  /* Ridges: meters from the middle to an end. */
    float radius;       /* Rings: meters from the center to the crest. */
    float depth;        /* Meters above and below `center` over which it fades out. */
    float lean;         /* Meters the crest leans forward (a ring: outward) per meter it rises. */
    float rough;        /* 0..1: how much of the height the lumps take away. */
    bool ring;
} WPE_BulgeUniforms;

/**
 * What reflective meshes mirror (WPE_MaterialUniforms.reflection): a panorama image, or a sky gradient, with
 * a glint where the sun is. Looked up per pixel by the direction a view ray bounces off the surface (from the
 * vertices' normals), so the reflections slide over a body as it turns: a PlayStation-era racing car's shine.
 */
typedef struct WPE_ReflectionUniforms {
    /* An equirectangular panorama (its center looks down -Z, like a panorama sky), or NULL: the gradient. */
    const WPE_Texture* image;
    float rotation;                   /* Fraction of a turn the image is turned about the vertical axis. */
    WPE_Vec3 zenith, horizon, ground; /* The gradient: straight up, level, straight down. */
    float curve;                      /* > 0: how fast zenith/ground take over from the horizon (1 linear). */
    bool sun;                         /* A glint toward `to_sun`. */
    WPE_Vec3 to_sun;                  /* Unit direction toward the sun. */
    WPE_Vec3 sun_color;
} WPE_ReflectionUniforms;

/** @return The color the environment `r` shows in the unit direction `direction` (sRGB, may exceed 1 in the
 * glint). @thread_safety Any thread */
WPE_Vec3 wpe_reflection_color(const WPE_ReflectionUniforms* r, WPE_Vec3 direction);

/** A blob shadow (WPE_BlobShadow) as the shader applies it: a disc below `position` darkening what is under
 * it, shrinking by `shrink` of its radius and fading out over `reach` meters down. */
typedef struct WPE_BlobShadowUniforms {
    WPE_Vec3 position; /* World space: where it drops from. */
    float radius;
    float opacity;
    float reach;    /* > 0. */
    float softness; /* 0..1. */
    float shrink;   /* 0..1. */
} WPE_BlobShadowUniforms;

/** @return How dark blob shadow `b` makes the world point `p`, 0 (untouched) to its opacity. @thread_safety
 * Any thread */
float wpe_blob_shadow_amount(const WPE_BlobShadowUniforms* b, WPE_Vec3 p);

/** A point or spot light in world space, as consumed by the shader. */
typedef struct WPE_ShaderLight {
    WPE_Vec3 position;
    WPE_Vec3 direction; /* Spot: direction the light travels (normalized). */
    WPE_Vec3 color;     /* Pre-multiplied by intensity. */
    float range;
    float cos_inner;
    float cos_outer;
    bool spot;
} WPE_ShaderLight;

/** Read-only view of a shadow map: depth in [0, 1] per texel, row 0 at the top. */
typedef struct WPE_ShadowSampler {
    const float* depth;
    uint32_t size; /* Square map, size x size texels. */
    float bias;    /* Subtracted from the receiver depth before comparison. */
} WPE_ShadowSampler;

typedef struct WPE_MaterialUniforms {
    WPE_Mat4 mvp;           /* Object (or, for skinned meshes, world) space to clip space. */
    WPE_Mat4 world;         /* Object to world (identity for skinned meshes). */
    WPE_Mat4 normal_matrix; /* Inverse-transpose of `world` (upper 3x3 used). */
    WPE_Vec3 camera_position;
    WPE_Vec3 ambient;

    bool has_sun;
    WPE_Vec3 sun_direction;              /* Direction the light travels (normalized). */
    WPE_Vec3 sun_color;                  /* Pre-multiplied by intensity. */
    const WPE_ShadowSampler* sun_shadow; /* NULL = unshadowed. Borrowed until the frame ends. */
    WPE_Mat4 shadow_matrix;              /* World -> (u, v, depth) in [0, 1] of the shadow map. */

    WPE_ShaderLight lights[WPE_MAX_OBJECT_LIGHTS];
    uint32_t light_count;
    WPE_FogParams fog;

    float shininess;               /* Blinn-Phong exponent derived from the material's gloss factor. */
    const WPE_Model* model;        /* Borrowed until the frame ends. */
    const WPE_Material* material;  /* Borrowed until the frame ends. */
    const WPE_Mat4* joint_palette; /* World-space skinning matrices, or NULL for static meshes. */
    uint32_t joint_count;
    /* Per-mesh overrides (WPE_MeshRenderer). Unlit: the material's colors without lighting, darkened toward
     * the ambient light where the sun's shadow (if sun_shadow is set) falls. Double-sided: both faces lit, as
     * for a double-sided material. */
    bool unlit;
    bool double_sided;
    WPE_Vec4 overlay;   /* rgb laid over the final color by w (0: none). */
    float transparency; /* The output alpha is scaled by 1 - transparency (0: as the material has it). */
    /* Glow written for bloom (WPE_FragmentInput::glow): the brightest channel of the emissive light it adds,
     * plus this (0 .. 1: the whole mesh shines), faded by fog. */
    float glow;
    /* World-space clip planes, the first `clip_plane_count`: pixels where dot(xyz, p) + w < 0 for any of
     * them are discarded, so what is drawn is the part in front of all of them. The depth programs honor
     * them too (wpe_shader_material_depth with alpha_masked true runs the test). */
    WPE_Vec4 clip_planes[WPE_MAX_CLIP_PLANES];
    uint32_t clip_plane_count;
    /* Back faces drawn flat in this rgb (by w > 0; the caller turns culling off), the inside of a cut.
     * `mirrored` says the transform flips winding, so which faces are back faces flips too. */
    WPE_Vec4 cap_color;
    bool mirrored;
    /* Replaces the magnification and minification filters of every material texture (mip filtering is
     * kept). */
    WPE_TextureFiltering texture_filtering;
    WPE_Vec2 uv_offset; /* Added to every texture coordinate after the texture transform (animated UVs). */
    /* Water: vertices are moved in world space by `waves`, then projected by `view_projection` (world to
     * clip) instead of `mvp`. */
    bool water;
    WPE_WaveUniforms waves;
    /* Wind: vertices sway in world space by `winds` (projected by `view_projection` as for water). */
    bool wind;
    WPE_WindUniforms winds;
    /* Bulges: the first `bulge_count` of `bulges` push vertices in world space, by `bend` (projected by
     * `view_projection` as for water). */
    const WPE_BulgeUniforms* bulges;
    uint32_t bulge_count;
    float bend;
    WPE_Mat4 view_projection;
    /* Blob shadows over this mesh, the first `blob_shadow_count`: the darkest one at each pixel scales the
     * color (before fog) by 1 - its amount. */
    WPE_BlobShadowUniforms blob_shadows[WPE_MAX_DRAW_BLOB_SHADOWS];
    uint32_t blob_shadow_count;
    /* Reflection (WPE_MeshRenderer.reflection): 0 none .. 1 the environment `environment` screen-blended over
     * the lit color at full strength (dark parts of it change nothing, bright ones lighten). Lit materials
     * only: unlit ones and normal-mapped ones (whose tangent-space terms use the same varyings) ignore it. */
    float reflection;
    WPE_ReflectionUniforms environment;
    /* Snow cover (WPE_MeshRenderer.snow): 0 none .. 1 the faces turned up colored WPE_SNOW_COLOR. */
    float snow;
    /* Dissolve (WPE_MeshRenderer.dissolve): 0 none .. 1 all gone. A pixel whose wpe_dissolve_noise() at its
     * world position taken through `dissolve_space` (world to noise cells) is below the amount is
     * discarded, and up to `dissolve_edge` above it glows in `dissolve_color` (by its w; 0: a bare cut). The
     * depth programs discard the same pixels (wpe_shader_material_depth with alpha_masked true). */
    float dissolve;
    float dissolve_edge;
    WPE_Vec4 dissolve_color;
    WPE_Mat4 dissolve_space;
    /* Coat (WPE_MeshRenderer.coat): 0 none .. 1 covered. wpe_coat_at() decides each pixel, from its world
     * position taken through `coat_space` (world to noise cells); `coat_from` (cells) and `coat_spread`
     * (cells, 0: no growing from a point) shape the growth. Covered pixels take `coat_color` mottled by
     * `coat_mottle` and are lit with `coat_shine`; the edge takes `coat_edge_color` (lit, or unlit and
     * glowing by its w). The color pass only: the depth programs ignore it. */
    float coat;
    WPE_Vec4 coat_color;
    float coat_mottle;
    float coat_shine;
    float coat_edge;
    WPE_Vec4 coat_edge_color;
    WPE_Mat4 coat_space;
    WPE_Vec3 coat_from;
    float coat_spread;
    bool coat_inward;
    /* Hologram (WPE_MeshRenderer.hologram): 0 none .. 1 a projection. `hologram_side` is the direction its
     * slices jump along (the camera's right), `hologram_time` its clock (seconds). The vertices then go
     * through `view_projection`, and `sun_shadow` must be NULL (its varyings carry the outline). */
    float hologram;
    WPE_Vec4 hologram_color;
    float hologram_lines;
    float hologram_flicker;
    float hologram_glitch;
    WPE_Vec3 hologram_side;
    float hologram_time;
} WPE_MaterialUniforms;

/** How far (-1..1, mostly 0) the slice of a hologram at height `world_y` has jumped sideways at `time`.
 * @thread_safety Any thread */
float wpe_hologram_jump(float world_y, float time);

/** What the coat does at a pixel (wpe_coat_at). */
typedef enum WPE_CoatPart {
    WPE_COAT_BARE = 0, /* The surface as it is. */
    WPE_COAT_COVERED,  /* Under the coat. */
    WPE_COAT_FRONT     /* On the edge along the coat's front. */
} WPE_CoatPart;

/* The color snow gives the faces it covers (WPE_MeshRenderer.snow): a slightly blue white. */
#define WPE_SNOW_COLOR wpe_vec3(0.9f, 0.93f, 0.97f)

/**
 * The dissolve pattern at a point (in noise cells): smooth value noise of two octaves, evened out so that
 * every share of 0..1 covers about that share of a surface (dissolve 0.5 eats about half of it).
 *
 * @return 0..1.
 * @thread_safety Any thread
 */
float wpe_dissolve_noise(WPE_Vec3 p);

/**
 * Whether dissolving discards a pixel at world point `p`, for the uniforms' dissolve settings; *out_edge
 * says whether a kept pixel lies on the glowing edge.
 *
 * @return true when the pixel is eaten away.
 * @thread_safety Any thread
 */
bool wpe_dissolve_cut(const WPE_MaterialUniforms* u, WPE_Vec3 p, bool* out_edge);

/**
 * What the uniforms' coat does at world point `p`: bare, covered, or on its front's edge. *out_shade (may
 * be NULL) gets the covered surface's mottling, 0..1 (wpe_dissolve_noise of a finer pattern).
 *
 * @thread_safety Any thread
 */
WPE_CoatPart wpe_coat_at(const WPE_MaterialUniforms* u, WPE_Vec3 p, float* out_shade);

/**
 * How much snow covers a face whose world normal points `normal_y` up (1 flat, 0 a wall), for a mesh's
 * `snow` amount: 0 below 0.45, the amount from 0.8, smoothly between.
 *
 * @thread_safety Any thread
 */
float wpe_snow_cover(float snow, float normal_y);

/** @return The material program (static storage); supports subdivision. @thread_safety Any thread */
const WPE_ShaderProgram* wpe_shader_material(void);

/**
 * @param alpha_masked true for WPE_ALPHA_MASK materials or a clip plane: the program then runs a fragment
 *                     shader that discards cut-out texels and pixels behind the clip plane; otherwise no
 *                     fragment shader runs at all.
 * @return A depth-only program for shadow casters using WPE_MaterialUniforms (mvp, palette,
 *         material and model are used). Use with WPE_RenderState::depth_only. @thread_safety Any thread
 */
const WPE_ShaderProgram* wpe_shader_material_depth(bool alpha_masked);

/** @return How much fog covers a point `distance` from the camera, 0 (none) to 1. @thread_safety Any thread
 */
float wpe_fog_factor(const WPE_FogParams* fog, float distance);

/** Records the camera's height for wpe_height_fog_factor(). @thread_safety Not thread-safe on the same
 * params */
void wpe_fog_set_camera(WPE_FogParams* fog, float camera_y);

/** @return How much height fog covers a point at height `world_y`, `distance` from the camera (set by
 * wpe_fog_set_camera()), 0 (none) to 1. @thread_safety Any thread */
float wpe_height_fog_factor(const WPE_FogParams* fog, float distance, float world_y);

/** @return `color` (sRGB) with the distance fog and then the height fog laid over it. @thread_safety Any
 * thread */
WPE_Vec3 wpe_fog_apply(const WPE_FogParams* fog, WPE_Vec3 color, float distance, float world_y);

/** @return The filtering's name in scene files and scripts ("material", "nearest", "bilinear",
 * "three_point"), or NULL for an invalid value. @thread_safety Any thread */
const char* wpe_texture_filtering_name(WPE_TextureFiltering filtering);

/** Looks up a filtering by its name (wpe_texture_filtering_name). @return false for an unknown name.
 * @thread_safety Any thread */
bool wpe_texture_filtering_from_name(const char* name, WPE_TextureFiltering* out_filtering);

/**
 * The water surface at world (x, z): two sine waves, along X and (3/4 as long) along Z, each half the
 * amplitude, travelling at `speed`. Everything repeats every 3 wavelengths of travel.
 *
 * @param out_height Meters above the mesh. @param out_slope_x,out_slope_z The height's slope along X and Z.
 * @param out_brightness A factor around 1 (1 +- shimmer) for the vertex's color.
 * @thread_safety Any thread
 */
void wpe_water_wave(const WPE_WaveUniforms* waves, float x, float z, float* out_height, float* out_slope_x,
                    float* out_slope_z, float* out_brightness);

/**
 * How far the wind moves a vertex: along the wind's direction, by its height within the model (`local`
 * through `height`/`height_base`, clamped to 0..1 and squared), times a gust rolling along the direction (a
 * quarter of the amount always, the rest with the gust) and a flutter varying with time and the world
 * position.
 *
 * @param world The vertex's world position at rest. @param local Its position in the mesh.
 * @return The world-space offset (Y is always 0).
 * @thread_safety Any thread
 */
WPE_Vec3 wpe_wind_offset(const WPE_WindUniforms* wind, WPE_Vec3 world, WPE_Vec3 local);

/**
 * How far bulges move a vertex at `world`: each one's crest shape at its place on the ground, lumpy by
 * `rough`, fading out `depth` meters above and below the surface, plus the lean; overlapping bulges add up.
 *
 * @thread_safety Any thread
 */
WPE_Vec3 wpe_bulge_offset(const WPE_BulgeUniforms* bulges, uint32_t count, WPE_Vec3 world);

/** @return Blinn-Phong exponent for a glossiness in [0, 1] (2 at 0, 2048 at 1). @thread_safety Any thread */
float wpe_material_shininess(float glossiness);

/**
 * Smooth distance falloff used for point/spot lights: inverse-square-like, reaching exactly zero
 * at `range` (windowed as in the glTF punctual-light recommendation, normalized so it is 1 at 0).
 *
 * @thread_safety Any thread
 */
float wpe_light_attenuation(float distance, float range);

/**
 * Shadow visibility in [0, 1] (1 = fully lit) at shadow-map coordinates, 3x3 PCF.
 * Coordinates outside the map are lit.
 *
 * @thread_safety Any thread
 */
float wpe_shadow_visibility(const WPE_ShadowSampler* shadow, float u, float v, float depth);

#endif /* WPE_GRAPHICS_MATERIAL_SHADER_H */
