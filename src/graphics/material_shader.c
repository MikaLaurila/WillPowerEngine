#include "graphics/material_shader.h"

#include <math.h>
#include <string.h>

#include "renderer/texture.h"

/* Varying layout. */
enum {
    WPE__V_UV0 = 0,                 /* 2 */
    WPE__V_UV1 = 2,                 /* 2 */
    WPE__V_COLOR = 4,               /* 4: vertex color */
    WPE__V_DIFFUSE = 8,             /* 3: ambient + point/spot diffuse light */
    WPE__V_SPECULAR = 11,           /* 3: point/spot specular light */
    WPE__V_SUN_NDL = 14,            /* 1: per-vertex sun diffuse term (unshadowed) */
    WPE__V_SUN_SPEC = 15,           /* 1: per-vertex sun specular term (unshadowed) */
    WPE__V_SHADOW = 16,             /* 3: shadow map (u, v, depth) */
    WPE__V_RIM = WPE__V_SHADOW,     /* 1: how near its outline a hologram is (it takes no shadow) */
    WPE__V_DISTANCE = 19,           /* 1: view distance (fog) */
    WPE__V_SUN_TS = 20,             /* 3: sun direction in tangent space (normal-mapped only) */
    WPE__V_HALF_TS = 23,            /* 3: sun half vector in tangent space (normal-mapped only) */
    WPE__V_REFLECT = WPE__V_SUN_TS, /* 3: the bounced view ray, world space (reflective, not normal-mapped) */
    WPE__V_WORLD = 26,              /* 3: world position (x, z: blob shadows; y: those and height fog) */
    WPE__V_WORLD_Y = WPE__V_WORLD + 1,
    WPE__V_CLIP = 29, /* 3: signed distances to the clip planes (scaled; only their signs matter) */
    WPE__V_COUNT = WPE__V_CLIP + WPE_MAX_CLIP_PLANES,
    /* The depth programs use UV0..COLOR, then the clip distances; the masked one also the world position
     * (dissolving). */
    WPE__V_DEPTH_CLIP = WPE__V_COLOR + 4,
    WPE__V_DEPTH_COUNT = WPE__V_DEPTH_CLIP + WPE_MAX_CLIP_PLANES,
    WPE__V_DEPTH_WORLD = WPE__V_DEPTH_COUNT,
    WPE__V_DEPTH_MASKED_COUNT = WPE__V_DEPTH_WORLD + 3,
};

static_assert(WPE__V_COUNT <= WPE_MAX_VARYINGS, "material varyings exceed the renderer limit");
static_assert(WPE__V_DEPTH_MASKED_COUNT <= WPE_MAX_VARYINGS, "depth varyings exceed the renderer limit");

/* ---- Dissolve --------------------------------------------------------------------------------------- */

/* A lattice point's value in [0, 1). */
static float wpe__lattice(int32_t x, int32_t y, int32_t z) {
    uint32_t h = (uint32_t)x * 0x8DA6B343u ^ (uint32_t)y * 0xD8163841u ^ (uint32_t)z * 0xCB1AB31Fu;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return (float)(h >> 8) * (1.0f / 16777216.0f);
}

static float wpe__value_noise(WPE_Vec3 p) {
    const float fx = floorf(p.x), fy = floorf(p.y), fz = floorf(p.z);
    /* (Far out the cells wrap; nothing dissolves a million cells from its space's origin.) */
    const int32_t ix = (int32_t)fmodf(fx, 1048576.0f), iy = (int32_t)fmodf(fy, 1048576.0f),
                  iz = (int32_t)fmodf(fz, 1048576.0f);
    float tx = p.x - fx, ty = p.y - fy, tz = p.z - fz;
    tx = tx * tx * (3.0f - 2.0f * tx);
    ty = ty * ty * (3.0f - 2.0f * ty);
    tz = tz * tz * (3.0f - 2.0f * tz);
    float c[2][2];
    for (int a = 0; a < 2; ++a) {
        for (int b = 0; b < 2; ++b) {
            const float v0 = wpe__lattice(ix, iy + a, iz + b), v1 = wpe__lattice(ix + 1, iy + a, iz + b);
            c[a][b] = v0 + (v1 - v0) * tx;
        }
    }
    const float y0 = c[0][0] + (c[1][0] - c[0][0]) * ty, y1 = c[0][1] + (c[1][1] - c[0][1]) * ty;
    return y0 + (y1 - y0) * tz;
}

float wpe_dissolve_noise(WPE_Vec3 p) {
    if (!isfinite(p.x) || !isfinite(p.y) || !isfinite(p.z)) return 0.0f;
    const float n =
        0.65f * wpe__value_noise(p) +
        0.35f * wpe__value_noise(wpe_vec3(p.x * 2.03f + 17.1f, p.y * 2.03f + 5.3f, p.z * 2.03f + 11.7f));
    /* The sum is bell-shaped around 0.5 (sigma about 0.14): a logistic evens it out. */
    return 1.0f / (1.0f + expf(-13.0f * (n - 0.5f)));
}

bool wpe_dissolve_cut(const WPE_MaterialUniforms* u, WPE_Vec3 p, bool* out_edge) {
    *out_edge = false;
    if (!(u->dissolve > 0.0f)) return false;
    if (u->dissolve >= 1.0f) return true;
    const float edge = fmaxf(u->dissolve_edge, 0.0f);
    const float n = wpe_dissolve_noise(wpe_mat4_transform_point(&u->dissolve_space, p));
    /* The edge comes in from below 0 and leaves above 1, so 0 shows no edge and 1 leaves nothing. */
    const float line = u->dissolve * (1.0f + edge);
    if (n < line - edge) return true;
    *out_edge = n < line && u->dissolve_color.w > 0.0f;
    return false;
}

/* ---- Coat ------------------------------------------------------------------------------------------- */

WPE_CoatPart wpe_coat_at(const WPE_MaterialUniforms* u, WPE_Vec3 p, float* out_shade) {
    if (out_shade) *out_shade = 0.5f;
    if (!(u->coat > 0.0f)) return WPE_COAT_BARE;
    const WPE_Vec3 c = wpe_mat4_transform_point(&u->coat_space, p);
    const float edge = fminf(fmaxf(u->coat_edge, 0.0f), 1.0f);
    float g = wpe_dissolve_noise(c);
    if (u->coat_spread > 0.0f) {
        /* Grown from a point: mostly by the distance from it (0 there .. 1 at the spread), the noise
         * roughening the front. */
        float d = fminf(wpe_vec3_length(wpe_vec3_sub(c, u->coat_from)) / u->coat_spread, 1.0f);
        if (u->coat_inward) d = 1.0f - d;
        g = 0.75f * d + 0.25f * g;
    }
    /* As the dissolve: the edge comes in from below 0 and leaves above 1, so 0 shows none and 1 covers all.
     */
    const float line = fminf(u->coat, 1.0f) * (1.0f + edge);
    if (g < line - edge || u->coat >= 1.0f) {
        if (out_shade)
            *out_shade =
                wpe_dissolve_noise(wpe_vec3(c.x * 2.7f + 31.3f, c.y * 2.7f + 7.9f, c.z * 2.7f + 3.1f));
        return WPE_COAT_COVERED;
    }
    return g < line ? WPE_COAT_FRONT : WPE_COAT_BARE;
}

static bool wpe__clipping(const WPE_MaterialUniforms* u) {
    return u->clip_plane_count > 0;
}

/* The signed distances to the clip planes into out[0..WPE_MAX_CLIP_PLANES) (1 for unused ones). */
static void wpe__clip_distances(const WPE_MaterialUniforms* u, WPE_Vec3 world_position, float* out) {
    for (uint32_t i = 0; i < WPE_MAX_CLIP_PLANES; ++i) {
        const WPE_Vec4 p = u->clip_planes[i];
        out[i] = i < u->clip_plane_count
                     ? p.x * world_position.x + p.y * world_position.y + p.z * world_position.z + p.w
                     : 1.0f;
    }
}

/* Whether a pixel is behind any clip plane (cut away). */
static bool wpe__clipped(const WPE_MaterialUniforms* u, const float* distances) {
    for (uint32_t i = 0; i < u->clip_plane_count; ++i)
        if (distances[i] < 0.0f) return true;
    return false;
}

static const char* const wpe__filtering_names[] = {"material", "nearest", "bilinear", "three_point"};
static_assert(sizeof wpe__filtering_names / sizeof wpe__filtering_names[0] ==
                  WPE_TEXTURE_FILTERING_THREE_POINT + 1,
              "texture filtering names out of sync with WPE_TextureFiltering");

const char* wpe_texture_filtering_name(WPE_TextureFiltering filtering) {
    return (uint32_t)filtering <= WPE_TEXTURE_FILTERING_THREE_POINT ? wpe__filtering_names[filtering] : NULL;
}

bool wpe_texture_filtering_from_name(const char* name, WPE_TextureFiltering* out_filtering) {
    for (uint32_t i = 0; name && i <= WPE_TEXTURE_FILTERING_THREE_POINT; ++i) {
        if (strcmp(wpe__filtering_names[i], name) == 0) {
            *out_filtering = (WPE_TextureFiltering)i;
            return true;
        }
    }
    return false;
}

float wpe_material_shininess(float glossiness) {
    const float g = glossiness < 0.0f ? 0.0f : (glossiness > 1.0f ? 1.0f : glossiness);
    return exp2f(1.0f + 10.0f * g);
}

float wpe_snow_cover(float snow, float normal_y) {
    if (!(snow > 0.0f)) return 0.0f;
    float t = (normal_y - 0.45f) / (0.8f - 0.45f);
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return fminf(snow, 1.0f) * t * t * (3.0f - 2.0f * t);
}

float wpe_light_attenuation(float distance, float range) {
    if (!(range > 0.0f) || !(distance < range)) return 0.0f;
    const float ratio = distance / range;
    const float window = 1.0f - ratio * ratio * ratio * ratio;
    /* 1 / (1 + (d/r * 4)^2): inverse-square shaped but finite at d = 0 and scale-independent. */
    const float scaled = ratio * 4.0f;
    return window * window / (1.0f + scaled * scaled);
}

void wpe_water_wave(const WPE_WaveUniforms* waves, float x, float z, float* out_height, float* out_slope_x,
                    float* out_slope_z, float* out_brightness) {
    *out_height = *out_slope_x = *out_slope_z = 0.0f;
    *out_brightness = 1.0f;
    if (!(waves->wavelength > 0.0f)) return;
    const float k1 = 2.0f * WPE_PI / waves->wavelength, k2 = k1 * (4.0f / 3.0f);
    const float a = waves->amplitude * 0.5f, t = waves->time * waves->speed;
    const float s1 = k1 * (x - t), s2 = k2 * (z - t);
    *out_height = a * (sinf(s1) + sinf(s2));
    *out_slope_x = a * k1 * cosf(s1);
    *out_slope_z = a * k2 * cosf(s2);
    /* Diagonal bands at twice the first wave's rate: they cross the bob, so lit vertices don't just follow
     * it. */
    *out_brightness = 1.0f + waves->shimmer * sinf(1.5f * k1 * (x - z) - 2.0f * k1 * t);
}

WPE_Vec3 wpe_wind_offset(const WPE_WindUniforms* wind, WPE_Vec3 world, WPE_Vec3 local) {
    float h =
        wind->height.x * local.x + wind->height.y * local.y + wind->height.z * local.z + wind->height_base;
    h = h < 0.0f ? 0.0f : (h > 1.0f ? 1.0f : h);
    if (!(h > 0.0f) || wind->amount == 0.0f) return wpe_vec3(0, 0, 0);
    const float t = wind->time;
    const float along = world.x * wind->dir_x + world.z * wind->dir_z;
    const float gust = 0.5f + 0.5f * sinf(wind->gust_k * (along - wind->gust_speed * t));
    /* Two unrelated waves, so neighbouring plants flutter out of step and it never visibly repeats. */
    const float flutter = 0.6f * sinf(5.3f * t + 2.1f * world.x + 1.7f * world.z) +
                          0.4f * sinf(8.9f * t + 1.3f * world.x - 2.9f * world.z);
    const float sway = wind->amount * h * h * (0.25f + 0.75f * gust + wind->flutter * flutter);
    return wpe_vec3(wind->dir_x * sway, 0.0f, wind->dir_z * sway);
}

/* Meters between the lumps of rough bulges. */
#define WPE__BULGE_LUMP 0.6f

WPE_Vec3 wpe_bulge_offset(const WPE_BulgeUniforms* bulges, uint32_t count, WPE_Vec3 world) {
    WPE_Vec3 offset = wpe_vec3(0, 0, 0);
    float lump = -1.0f; /* The same for every bulge here: looked up once, if at all. */
    for (uint32_t i = 0; i < count; ++i) {
        const WPE_BulgeUniforms* b = &bulges[i];
        const float up = fabsf(world.y - b->center.y);
        if (!(up < b->depth)) continue;
        const float dx = world.x - b->center.x, dz = world.z - b->center.z;
        float from_crest, share = 1.0f, dir_x = b->dir_x, dir_z = b->dir_z;
        if (b->ring) {
            const float distance = sqrtf(dx * dx + dz * dz);
            from_crest = distance - b->radius;
            dir_x = distance > 1e-4f ? dx / distance : 0.0f;
            dir_z = distance > 1e-4f ? dz / distance : 0.0f;
        } else {
            from_crest = dx * b->dir_x + dz * b->dir_z;
            /* The ends come down over one half-width (or the whole length of a short ridge). */
            const float to_end = b->half_length - fabsf(dz * b->dir_x - dx * b->dir_z);
            if (!(to_end > 0.0f)) continue;
            const float end = to_end / fminf(b->half_width, b->half_length);
            if (end < 1.0f) share = end * end * (3.0f - 2.0f * end);
        }
        const float t = from_crest / b->half_width;
        if (!(fabsf(t) < 1.0f)) continue;
        const float hump = 1.0f - t * t;
        const float fade = 1.0f - up / b->depth;
        share *= hump * hump * fade * fade * (3.0f - 2.0f * fade);
        if (b->rough > 0.0f) {
            if (lump < 0.0f)
                lump = wpe__value_noise(
                    wpe_vec3(world.x * (1.0f / WPE__BULGE_LUMP), 0.0f, world.z * (1.0f / WPE__BULGE_LUMP)));
            share *= 1.0f - b->rough * lump;
        }
        const float rise = b->height * share, forward = b->lean * rise;
        offset.x += dir_x * forward;
        offset.y += rise;
        offset.z += dir_z * forward;
    }
    return offset;
}

/* Moves a vertex by the mesh's bulges; `out_slope_x`/`out_slope_z` (may be NULL) get how steeply they rise
 * there. */
static WPE_Vec3 wpe__bulged(const WPE_MaterialUniforms* u, WPE_Vec3 world, float* out_slope_x,
                            float* out_slope_z) {
    const WPE_Vec3 offset = wpe_bulge_offset(u->bulges, u->bulge_count, world);
    if (out_slope_x) {
        const float step = 0.05f;
        const WPE_Vec3 x = wpe_vec3(world.x + step, world.y, world.z),
                       z = wpe_vec3(world.x, world.y, world.z + step);
        *out_slope_x +=
            u->bend * (wpe_bulge_offset(u->bulges, u->bulge_count, x).y - offset.y) * (1.0f / step);
        *out_slope_z +=
            u->bend * (wpe_bulge_offset(u->bulges, u->bulge_count, z).y - offset.y) * (1.0f / step);
    }
    return wpe_vec3_add(world, wpe_vec3_scale(offset, u->bend));
}

static const WPE_Sampler wpe__reflection_sampler = {.mag_filter = WPE_FILTER_BILINEAR,
                                                    .min_filter = WPE_FILTER_BILINEAR,
                                                    .wrap_u = WPE_WRAP_REPEAT,
                                                    .wrap_v = WPE_WRAP_CLAMP};

WPE_Vec3 wpe_reflection_color(const WPE_ReflectionUniforms* r, WPE_Vec3 d) {
    WPE_Vec3 color;
    const float up = d.y < -1.0f ? -1.0f : d.y > 1.0f ? 1.0f : d.y;
    if (r->image) {
        /* Equirectangular, as the panorama sky maps it: longitude across (the center looks down -Z), latitude
         * down. */
        const WPE_Vec2 uv = {.x = atan2f(d.x, -d.z) / (2.0f * WPE_PI) + 0.5f + r->rotation,
                             .y = acosf(up) / WPE_PI};
        const WPE_Vec4 t = wpe_texture_sample_lod(r->image, &wpe__reflection_sampler, uv, 0.0f);
        color = wpe_vec3(t.x, t.y, t.z);
    } else {
        const float amount = powf(fabsf(up), r->curve > 0.0f ? r->curve : 1.0f);
        color = wpe_vec3_lerp(r->horizon, up >= 0.0f ? r->zenith : r->ground, amount);
    }
    if (r->sun) {
        /* A hot spot and a soft halo around it: the sun's glint sliding over the paint. */
        const float facing = wpe_vec3_dot(d, r->to_sun);
        if (facing > 0.0f) {
            const float glint = 2.0f * powf(facing, 400.0f) + 0.25f * powf(facing, 24.0f);
            color = wpe_vec3_add(color, wpe_vec3_scale(r->sun_color, glint));
        }
    }
    return color;
}

float wpe_shadow_visibility(const WPE_ShadowSampler* shadow, float u, float v, float depth) {
    if (!shadow || !shadow->depth || shadow->size == 0) return 1.0f;
    if (!(u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f && depth <= 1.0f)) return 1.0f;
    const int32_t size = (int32_t)shadow->size;
    const int32_t cx = (int32_t)(u * (float)size), cy = (int32_t)(v * (float)size);
    const float receiver = depth - shadow->bias;
    int lit = 0;
    for (int32_t dy = -1; dy <= 1; ++dy) {
        for (int32_t dx = -1; dx <= 1; ++dx) {
            int32_t x = cx + dx, y = cy + dy;
            x = x < 0 ? 0 : (x >= size ? size - 1 : x);
            y = y < 0 ? 0 : (y >= size ? size - 1 : y);
            lit += receiver <= shadow->depth[(size_t)y * shadow->size + (size_t)x];
        }
    }
    return (float)lit / 9.0f;
}

/* ---- Vertex stage --------------------------------------------------------------------------------- */

/* Skins position, normal and tangent with the palette; returns false if no joint applied. */
static bool wpe__skin(const WPE_MaterialUniforms* u, const WPE_MeshVertex* v, WPE_Vec3* position,
                      WPE_Vec3* normal, WPE_Vec3* tangent) {
    WPE_Vec3 p = wpe_vec3(0, 0, 0), n = wpe_vec3(0, 0, 0), t = wpe_vec3(0, 0, 0);
    const WPE_Vec3 tangent_in = wpe_vec3(v->tangent[0], v->tangent[1], v->tangent[2]);
    float total = 0.0f;
    for (int i = 0; i < 4; ++i) {
        const float w = v->weights[i];
        if (!(w > 0.0f) || v->joints[i] >= u->joint_count) continue;
        const WPE_Mat4* m = &u->joint_palette[v->joints[i]];
        p = wpe_vec3_add(p, wpe_vec3_scale(wpe_mat4_transform_point(m, v->position), w));
        n = wpe_vec3_add(n, wpe_vec3_scale(wpe_mat4_transform_dir(m, v->normal), w));
        t = wpe_vec3_add(t, wpe_vec3_scale(wpe_mat4_transform_dir(m, tangent_in), w));
        total += w;
    }
    if (!(total > 0.0f)) return false;
    *position = wpe_vec3_scale(p, 1.0f / total);
    *normal = n;
    *tangent = t;
    return true;
}

/* Writes both UV sets: the vertex's own, or, for a material with a projection, box-mapped coordinates. A face
 * takes the two axes across the one it faces most, signed so the texture reads the right way round from in
 * front of it with v running down. `position` is the (skinned) object-space position, `world_position` its
 * world position. */
static void wpe__write_uvs(const WPE_MaterialUniforms* u, const WPE_MeshVertex* v, WPE_Vec3 position,
                           WPE_Vec3 normal, WPE_Vec3 world_position, float* out) {
    const WPE_Material* material = u->material;
    if (material->uv_projection == WPE_UV_MESH || !(material->uv_tile > 0.0f)) {
        out[WPE__V_UV0 + 0] = v->uv0.x;
        out[WPE__V_UV0 + 1] = v->uv0.y;
        out[WPE__V_UV1 + 0] = v->uv1.x;
        out[WPE__V_UV1 + 1] = v->uv1.y;
        return;
    }
    /* (The world matrix turns the normal: exact for normals along the object's axes, like a box's faces, and
     * the shadow pass has no normal matrix.) */
    WPE_Vec3 p = world_position, n = wpe_mat4_transform_dir(&u->world, normal);
    if (material->uv_projection == WPE_UV_OBJECT) {
        const WPE_Mat4* w = &u->world;
        p = wpe_vec3(position.x * wpe_vec3_length(wpe_vec3(w->m[0][0], w->m[0][1], w->m[0][2])),
                     position.y * wpe_vec3_length(wpe_vec3(w->m[1][0], w->m[1][1], w->m[1][2])),
                     position.z * wpe_vec3_length(wpe_vec3(w->m[2][0], w->m[2][1], w->m[2][2])));
        n = normal;
    }
    const float ax = fabsf(n.x), ay = fabsf(n.y), az = fabsf(n.z);
    float s, t;
    if (ay >= ax && ay >= az) {
        s = p.x; /* Top and bottom: x across, z down (toward the viewer) on top. */
        t = n.y >= 0.0f ? p.z : -p.z;
    } else if (ax >= az) {
        s = n.x >= 0.0f ? -p.z : p.z;
        t = -p.y;
    } else {
        s = n.z >= 0.0f ? p.x : -p.x;
        t = -p.y;
    }
    const float scale = 1.0f / material->uv_tile;
    out[WPE__V_UV0 + 0] = out[WPE__V_UV1 + 0] = s * scale;
    out[WPE__V_UV0 + 1] = out[WPE__V_UV1 + 1] = t * scale;
}

static bool wpe__normal_mapped(const WPE_MaterialUniforms* u) {
    return u->material->normal_texture.texture != WPE_MODEL_NONE && u->has_sun;
}

/* Whether the mesh shows the reflection: lit, not normal-mapped (its tangent-space terms use the varyings).
 */
static bool wpe__reflecting(const WPE_MaterialUniforms* u) {
    return u->reflection > 0.0f && !u->unlit && u->material->workflow != WPE_MATERIAL_UNLIT &&
           !wpe__normal_mapped(u);
}

/* ---- Hologram --------------------------------------------------------------------------------------- */

#define WPE__HOLOGRAM_STEPS 12.0f /* Glitches and flickers per second. */
#define WPE__HOLOGRAM_SLICE 0.14f /* Meters a slice is tall. */

float wpe_hologram_jump(float world_y, float time) {
    const int32_t step = (int32_t)floorf(time * WPE__HOLOGRAM_STEPS);
    if (wpe__lattice(step, 0, 71) > 0.3f) return 0.0f; /* Whole most of the time. */
    const int32_t slice = (int32_t)floorf(fmodf(world_y / WPE__HOLOGRAM_SLICE, 1048576.0f));
    if (wpe__lattice(step, slice, 72) > 0.35f) return 0.0f;
    return 2.0f * wpe__lattice(step, slice, 73) - 1.0f;
}

/* Turns a shaded pixel into the projection's by the hologram's amount: its light in the hologram's color. */
static void wpe__project(const WPE_MaterialUniforms* u, const WPE_FragmentInput* in, WPE_Vec3* color,
                         float* alpha, float* glow) {
    const float* v = in->varyings;
    const float amount = fminf(u->hologram, 1.0f);
    const float rim = fminf(fmaxf(v[WPE__V_RIM], 0.0f), 1.0f);
    const float light = fminf(fmaxf(0.3f * color->x + 0.59f * color->y + 0.11f * color->z, 0.0f), 1.0f);
    float line = 1.0f;
    if (u->hologram_lines >= 1.0f) {
        /* Rolling down slowly, in pixels: a line never thins out or shimmers in the distance. */
        const float at = ((float)in->y - floorf(u->hologram_time * 6.0f)) / u->hologram_lines;
        line = at - floorf(at) < 0.5f ? 1.0f : 0.45f;
    }
    /* A bright band drifting up through it, every two meters. */
    float band = 0.5f * v[WPE__V_WORLD_Y] - 0.35f * u->hologram_time;
    band = 1.0f - 8.0f * fabsf(band - floorf(band) - 0.5f);
    band = fmaxf(band, 0.0f);
    const int32_t step = (int32_t)floorf(u->hologram_time * WPE__HOLOGRAM_STEPS);
    const float power = 1.0f - fminf(u->hologram_flicker, 1.0f) * wpe__lattice(step, 0, 74);
    const float shine = (0.35f + 0.9f * light + 0.8f * rim + 0.35f * band) * power;
    const float solid = fminf((0.35f + 0.3f * light + 0.5f * rim + 0.2f * band) * power, 1.0f) * line;
    for (int i = 0; i < 3; ++i) {
        /* Over full brightness it goes toward white, as light does. */
        const float lit = u->hologram_color.v[i] * shine + fmaxf(shine - 1.0f, 0.0f) * 0.5f;
        color->v[i] += (fminf(lit, 1.0f) - color->v[i]) * amount;
    }
    *alpha += (*alpha * solid - *alpha) * amount;
    *glow = fmaxf(*glow, fminf(u->hologram_color.w, 1.0f) * amount * fminf(shine, 1.0f) * line);
}

static void wpe__material_vs(const void* uniforms, const void* vertex, WPE_Vec4* out_position, float* out) {
    const WPE_MaterialUniforms* u = uniforms;
    const WPE_MeshVertex* v = vertex;

    WPE_Vec3 position = v->position, normal = v->normal;
    WPE_Vec3 tangent = wpe_vec3(v->tangent[0], v->tangent[1], v->tangent[2]);
    if (u->joint_palette) wpe__skin(u, v, &position, &normal, &tangent);

    WPE_Vec3 world_position = wpe_mat4_transform_point(&u->world, position);
    wpe__write_uvs(u, v, position, normal, world_position, out); /* (From where it rests, not the waves.) */
    float wave_slope_x = 0.0f, wave_slope_z = 0.0f, brightness = 1.0f;
    float bulge_slope_x = 0.0f, bulge_slope_z = 0.0f;
    if (u->water || u->wind || u->hologram > 0.0f || u->bulge_count > 0) {
        /* (Bulges first: where they are depends on where the ground rests.) */
        const WPE_Vec3 rest = world_position;
        if (u->bulge_count > 0)
            world_position = wpe__bulged(u, world_position, &bulge_slope_x, &bulge_slope_z);
        if (u->water) {
            float height;
            wpe_water_wave(&u->waves, rest.x, rest.z, &height, &wave_slope_x, &wave_slope_z, &brightness);
            world_position.y += height;
        }
        if (u->wind)
            world_position =
                wpe_vec3_add(world_position, wpe_wind_offset(&u->winds, world_position, position));
        if (u->hologram > 0.0f)
            world_position = wpe_vec3_add(
                world_position,
                wpe_vec3_scale(u->hologram_side,
                               u->hologram_glitch * wpe_hologram_jump(world_position.y, u->hologram_time)));
        *out_position = wpe_mat4_mul_vec4(
            &u->view_projection, wpe_vec4(world_position.x, world_position.y, world_position.z, 1.0f));
    } else {
        *out_position = wpe_mat4_mul_vec4(&u->mvp, wpe_vec4(position.x, position.y, position.z, 1.0f));
    }
    for (int i = 0; i < 4; ++i)
        out[WPE__V_COLOR + i] = v->color[i] * (i < 3 ? brightness : 1.0f);
    if (u->snow > 0.0f) {
        /* (Snow takes the vertex color's place: the texture, the material and the light still apply.) */
        const WPE_Vec3 up = wpe_vec3_normalize(wpe_mat4_transform_dir(&u->normal_matrix, normal));
        const float cover = wpe_snow_cover(u->snow, up.y);
        const WPE_Vec3 snow = WPE_SNOW_COLOR;
        out[WPE__V_COLOR + 0] += (snow.x - out[WPE__V_COLOR + 0]) * cover;
        out[WPE__V_COLOR + 1] += (snow.y - out[WPE__V_COLOR + 1]) * cover;
        out[WPE__V_COLOR + 2] += (snow.z - out[WPE__V_COLOR + 2]) * cover;
    }
    for (int i = WPE__V_DIFFUSE; i < WPE__V_COUNT; ++i)
        out[i] = 0.0f;
    wpe__clip_distances(u, world_position, &out[WPE__V_CLIP]);

    const WPE_Vec3 to_camera = wpe_vec3_sub(u->camera_position, world_position);
    out[WPE__V_DISTANCE] = wpe_vec3_length(to_camera);
    out[WPE__V_WORLD + 0] = world_position.x;
    out[WPE__V_WORLD_Y] = world_position.y;
    out[WPE__V_WORLD + 2] = world_position.z;

    if (u->sun_shadow) {
        const WPE_Vec3 s = wpe_mat4_transform_point(&u->shadow_matrix, world_position);
        out[WPE__V_SHADOW + 0] = s.x;
        out[WPE__V_SHADOW + 1] = s.y;
        out[WPE__V_SHADOW + 2] = s.z;
    }
    if (u->hologram > 0.0f) {
        const WPE_Vec3 n = wpe_vec3_normalize(wpe_mat4_transform_dir(&u->normal_matrix, normal));
        const float facing = fabsf(wpe_vec3_dot(n, wpe_vec3_normalize(to_camera)));
        out[WPE__V_RIM] = (1.0f - facing) * (1.0f - facing);
    }

    if (u->material->workflow == WPE_MATERIAL_UNLIT || u->unlit) {
        for (int i = 0; i < 3; ++i)
            out[WPE__V_DIFFUSE + i] = 1.0f;
        return;
    }

    const bool two_sided = u->material->double_sided || u->double_sided;
    WPE_Vec3 n = wpe_vec3_normalize(wpe_mat4_transform_dir(&u->normal_matrix, normal));
    /* A surface y = h(x, z) has the normal (-dh/dx, 1, -dh/dz): tilt the (upward) normal by the slope. */
    if (u->water) n = wpe_vec3_normalize(wpe_vec3(n.x - wave_slope_x, n.y, n.z - wave_slope_z));
    /* (By how much the surface faces up: a wall's normal doesn't tilt when its upper edge rises.) */
    if (u->bulge_count > 0)
        n = wpe_vec3_normalize(wpe_vec3(n.x - bulge_slope_x * n.y, n.y, n.z - bulge_slope_z * n.y));
    const WPE_Vec3 view = wpe_vec3_normalize(to_camera);
    WPE_Vec3 diffuse = u->ambient, specular = wpe_vec3(0, 0, 0);
    if (wpe__reflecting(u)) {
        /* The view ray bounced off the surface: r = d - 2 (d . n) n for d = -view. */
        const WPE_Vec3 r = wpe_vec3_sub(wpe_vec3_scale(n, 2.0f * wpe_vec3_dot(view, n)), view);
        out[WPE__V_REFLECT + 0] = r.x;
        out[WPE__V_REFLECT + 1] = r.y;
        out[WPE__V_REFLECT + 2] = r.z;
    }

    for (uint32_t l = 0; l < u->light_count; ++l) {
        const WPE_ShaderLight* light = &u->lights[l];
        const WPE_Vec3 to_light = wpe_vec3_sub(light->position, world_position);
        const float distance = wpe_vec3_length(to_light);
        float attenuation = wpe_light_attenuation(distance, light->range);
        if (!(attenuation > 0.0f) || !(distance > 1e-6f)) continue;
        const WPE_Vec3 l_dir = wpe_vec3_scale(to_light, 1.0f / distance);
        if (light->spot) {
            const float cos_angle = -wpe_vec3_dot(l_dir, light->direction);
            const float span = light->cos_inner - light->cos_outer;
            float cone = span > 1e-6f ? (cos_angle - light->cos_outer) / span
                                      : (cos_angle >= light->cos_outer ? 1.0f : 0.0f);
            cone = cone < 0.0f ? 0.0f : (cone > 1.0f ? 1.0f : cone);
            attenuation *= cone * cone * (3.0f - 2.0f * cone); /* smoothstep */
            if (!(attenuation > 0.0f)) continue;
        }
        float ndl = wpe_vec3_dot(n, l_dir);
        if (two_sided) ndl = fabsf(ndl);
        if (!(ndl > 0.0f)) continue;
        const WPE_Vec3 h = wpe_vec3_normalize(wpe_vec3_add(l_dir, view));
        float ndh = wpe_vec3_dot(n, h);
        if (two_sided) ndh = fabsf(ndh);
        const float spec = ndh > 0.0f ? powf(ndh, u->shininess) : 0.0f;
        diffuse = wpe_vec3_add(diffuse, wpe_vec3_scale(light->color, ndl * attenuation));
        specular = wpe_vec3_add(specular, wpe_vec3_scale(light->color, spec * attenuation));
    }
    for (int i = 0; i < 3; ++i) {
        out[WPE__V_DIFFUSE + i] = diffuse.v[i];
        out[WPE__V_SPECULAR + i] = specular.v[i];
    }

    if (!u->has_sun) return;
    const WPE_Vec3 l = wpe_vec3_scale(u->sun_direction, -1.0f);
    const WPE_Vec3 h = wpe_vec3_normalize(wpe_vec3_add(l, view));
    float ndl = wpe_vec3_dot(n, l), ndh = wpe_vec3_dot(n, h);
    if (two_sided) {
        ndl = fabsf(ndl);
        ndh = fabsf(ndh);
    }
    out[WPE__V_SUN_NDL] = ndl > 0.0f ? ndl : 0.0f;
    out[WPE__V_SUN_SPEC] = (ndl > 0.0f && ndh > 0.0f) ? powf(ndh, u->shininess) : 0.0f;

    /* Tangent-space sun and half vectors for per-pixel normal mapping (needs a valid tangent). */
    if (wpe__normal_mapped(u) && v->tangent[3] != 0.0f) {
        WPE_Vec3 t = wpe_mat4_transform_dir(&u->world, tangent);
        t = wpe_vec3_normalize(wpe_vec3_sub(t, wpe_vec3_scale(n, wpe_vec3_dot(n, t)))); /* Gram-Schmidt */
        const WPE_Vec3 b = wpe_vec3_scale(wpe_vec3_cross(n, t), v->tangent[3] < 0.0f ? -1.0f : 1.0f);
        out[WPE__V_SUN_TS + 0] = wpe_vec3_dot(l, t);
        out[WPE__V_SUN_TS + 1] = wpe_vec3_dot(l, b);
        out[WPE__V_SUN_TS + 2] = wpe_vec3_dot(l, n);
        out[WPE__V_HALF_TS + 0] = wpe_vec3_dot(h, t);
        out[WPE__V_HALF_TS + 1] = wpe_vec3_dot(h, b);
        out[WPE__V_HALF_TS + 2] = wpe_vec3_dot(h, n);
    }
}

/* Subdivision support: interpolates every attribute; skin weights are merged from both endpoints. */
static void wpe__material_lerp(const void* a_ptr, const void* b_ptr, float t, void* out_ptr) {
    const WPE_MeshVertex* a = a_ptr;
    const WPE_MeshVertex* b = b_ptr;
    WPE_MeshVertex* out = out_ptr;
    out->position = wpe_vec3_lerp(a->position, b->position, t);
    out->normal = wpe_vec3_lerp(a->normal, b->normal, t);
    out->uv0 =
        (WPE_Vec2){.x = a->uv0.x + (b->uv0.x - a->uv0.x) * t, .y = a->uv0.y + (b->uv0.y - a->uv0.y) * t};
    out->uv1 =
        (WPE_Vec2){.x = a->uv1.x + (b->uv1.x - a->uv1.x) * t, .y = a->uv1.y + (b->uv1.y - a->uv1.y) * t};
    for (int i = 0; i < 4; ++i) {
        out->tangent[i] = a->tangent[i] + (b->tangent[i] - a->tangent[i]) * t;
        out->color[i] = a->color[i] + (b->color[i] - a->color[i]) * t;
    }
    out->tangent[3] = a->tangent[3]; /* Handedness is not interpolated. */

    /* Merge the weighted joint sets of both endpoints and keep the four strongest influences. */
    uint16_t joints[8];
    float weights[8];
    int count = 0;
    for (int e = 0; e < 2; ++e) {
        const WPE_MeshVertex* src = e == 0 ? a : b;
        const float scale = e == 0 ? 1.0f - t : t;
        for (int i = 0; i < 4; ++i) {
            if (!(src->weights[i] > 0.0f)) continue;
            int k = 0;
            while (k < count && joints[k] != src->joints[i])
                ++k;
            if (k == count) {
                joints[count] = src->joints[i];
                weights[count++] = 0.0f;
            }
            weights[k] += src->weights[i] * scale;
        }
    }
    for (int i = 0; i < 4; ++i) {
        int best = -1;
        for (int k = 0; k < count; ++k) {
            if (weights[k] > 0.0f && (best < 0 || weights[k] > weights[best])) best = k;
        }
        out->joints[i] = best >= 0 ? joints[best] : 0;
        out->weights[i] = best >= 0 ? weights[best] : 0.0f;
        if (best >= 0) weights[best] = 0.0f;
    }
    const float sum = out->weights[0] + out->weights[1] + out->weights[2] + out->weights[3];
    if (sum > 0.0f) {
        for (int i = 0; i < 4; ++i)
            out->weights[i] /= sum;
    }
}

/* ---- Fragment stage ------------------------------------------------------------------------------- */

/* Samples a material texture reference (KHR_texture_transform applied, the filter override of `u` too), or
 * returns `fallback`. */
static WPE_Vec4 wpe__sample_ref(const WPE_MaterialUniforms* u, const WPE_TextureRef* ref,
                                const WPE_FragmentInput* in, WPE_Vec4 fallback) {
    const WPE_Model* model = u->model;
    if (ref->texture == WPE_MODEL_NONE || ref->texture >= model->texture_count) return fallback;
    const WPE_Texture* texture = model->textures[ref->texture];
    if (!texture) return fallback;

    const float* uv_in = in->varyings + (ref->texcoord == 1 ? WPE__V_UV1 : WPE__V_UV0);
    WPE_Vec2 uv = {.x = uv_in[0] * ref->scale.x, .y = uv_in[1] * ref->scale.y};
    WPE_Vec2 dx = {.x = in->uv_dx.x * ref->scale.x, .y = in->uv_dx.y * ref->scale.y};
    WPE_Vec2 dy = {.x = in->uv_dy.x * ref->scale.x, .y = in->uv_dy.y * ref->scale.y};
    if (ref->rotation != 0.0f) {
        /* KHR_texture_transform: uv' = T * R * S * uv with R = [cos sin; -sin cos]. */
        const float c = cosf(ref->rotation), s = sinf(ref->rotation);
        uv = (WPE_Vec2){.x = c * uv.x + s * uv.y, .y = -s * uv.x + c * uv.y};
        dx = (WPE_Vec2){.x = c * dx.x + s * dx.y, .y = -s * dx.x + c * dx.y};
        dy = (WPE_Vec2){.x = c * dy.x + s * dy.y, .y = -s * dy.x + c * dy.y};
    }
    uv.x += ref->offset.x + u->uv_offset.x;
    uv.y += ref->offset.y + u->uv_offset.y;
    if (u->texture_filtering == WPE_TEXTURE_FILTERING_MATERIAL)
        return wpe_texture_sample(texture, &ref->sampler, uv, dx, dy);
    static const WPE_TextureFilter filters[] = {
        [WPE_TEXTURE_FILTERING_NEAREST] = WPE_FILTER_NEAREST,
        [WPE_TEXTURE_FILTERING_BILINEAR] = WPE_FILTER_BILINEAR,
        [WPE_TEXTURE_FILTERING_THREE_POINT] = WPE_FILTER_THREE_POINT,
    };
    WPE_Sampler sampler = ref->sampler;
    sampler.mag_filter = sampler.min_filter = filters[u->texture_filtering];
    /* Nearest stays crisp when minified too: one mip level, not a blend of two (glTF's default is trilinear).
     */
    if (u->texture_filtering == WPE_TEXTURE_FILTERING_NEAREST && sampler.mip_filter == WPE_MIP_LINEAR)
        sampler.mip_filter = WPE_MIP_NEAREST;
    return wpe_texture_sample(texture, &sampler, uv, dx, dy);
}

/* The diffuse texel; with texture blending, the blend texture mixed in by the vertex alpha, which then stops
 * being opacity (*vertex_alpha becomes 1). */
static WPE_Vec4 wpe__diffuse_texel(const WPE_MaterialUniforms* u, const WPE_FragmentInput* in,
                                   float* vertex_alpha) {
    const WPE_Material* m = u->material;
    const WPE_Vec4 one = wpe_vec4(1, 1, 1, 1);
    const WPE_Vec4 tex = wpe__sample_ref(u, &m->diffuse_texture, in, one);
    if (!m->blend) return tex;
    const float w = fminf(fmaxf(*vertex_alpha, 0.0f), 1.0f);
    *vertex_alpha = 1.0f;
    if (w <= 0.0f) return tex;
    const WPE_Vec4 over = wpe__sample_ref(u, &m->blend_texture, in, one);
    return wpe_vec4(tex.x + (over.x - tex.x) * w, tex.y + (over.y - tex.y) * w, tex.z + (over.z - tex.z) * w,
                    tex.w + (over.w - tex.w) * w);
}

/* Applies the alpha mode; returns false to discard. */
static bool wpe__resolve_alpha(const WPE_Material* m, float* alpha) {
    switch (m->alpha_mode) {
    case WPE_ALPHA_MASK:
        if (!(*alpha >= m->alpha_cutoff)) return false;
        *alpha = 1.0f;
        return true;
    case WPE_ALPHA_OPAQUE:
        *alpha = 1.0f;
        return true;
    case WPE_ALPHA_BLEND:
    default:
        return true;
    }
}

float wpe_fog_factor(const WPE_FogParams* fog, float distance) {
    switch (fog->mode) {
    case WPE_FOG_LINEAR: {
        const float span = fog->end - fog->start;
        const float f = span > 0.0f ? (distance - fog->start) / span : (distance >= fog->end ? 1.0f : 0.0f);
        return f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f);
    }
    case WPE_FOG_EXPONENTIAL:
        return 1.0f - expf(-fog->density * distance);
    case WPE_FOG_NONE:
    default:
        return 0.0f;
    }
}

/* The mist below height y (relative to the layer's top), integrated over height: 1 per meter inside the
 * layer, e^(-y / falloff) above it. Continuous at 0, so the mist along a line is G(b) - G(a). */
static float wpe__height_fog_integral(float y, float falloff) {
    return y <= 0.0f ? y : falloff * (1.0f - expf(-y / falloff));
}

static float wpe__height_fog_falloff(const WPE_HeightFog* h) {
    return h->falloff > 0.01f ? h->falloff : 0.01f;
}

void wpe_fog_set_camera(WPE_FogParams* fog, float camera_y) {
    fog->camera_y = camera_y;
    fog->camera_term =
        wpe__height_fog_integral(camera_y - fog->height.height, wpe__height_fog_falloff(&fog->height));
}

float wpe_height_fog_factor(const WPE_FogParams* fog, float distance, float world_y) {
    const WPE_HeightFog* h = &fog->height;
    if (!(h->density > 0.0f) || !(distance > 0.0f)) return 0.0f;
    const float falloff = wpe__height_fog_falloff(h);
    const float a = fog->camera_y - h->height, b = world_y - h->height;
    /* The average density along the line: the integral over height divided by the height crossed; a level
     * line has the density at its height. */
    float average;
    if (fabsf(b - a) > 1e-3f) {
        average = (wpe__height_fog_integral(b, falloff) - fog->camera_term) / (b - a);
    } else {
        const float y = 0.5f * (a + b);
        average = y <= 0.0f ? 1.0f : expf(-y / falloff);
    }
    const float depth = h->density * distance * average;
    return depth > 0.0f ? 1.0f - expf(-depth) : 0.0f;
}

WPE_Vec3 wpe_fog_apply(const WPE_FogParams* fog, WPE_Vec3 color, float distance, float world_y) {
    const float amount = wpe_fog_factor(fog, distance);
    if (amount > 0.0f) color = wpe_vec3_lerp(color, fog->color, amount);
    const float mist = wpe_height_fog_factor(fog, distance, world_y);
    if (mist > 0.0f) color = wpe_vec3_lerp(color, fog->height.color, mist);
    return color;
}

float wpe_blob_shadow_amount(const WPE_BlobShadowUniforms* b, WPE_Vec3 p) {
    const float below = b->position.y - p.y;
    /* Surfaces a little above the point (a slope rising beside the feet) take it too. */
    if (below < -0.5f * b->radius || !(below < b->reach)) return 0.0f;
    const float depth = fmaxf(below, 0.0f) / b->reach; /* 0 right below, 1 where it ends. */
    const float radius = b->radius * (1.0f - fminf(fmaxf(b->shrink, 0.0f), 1.0f) * depth);
    const float dx = p.x - b->position.x, dz = p.z - b->position.z;
    const float distance_sq = dx * dx + dz * dz;
    if (!(distance_sq < radius * radius)) return 0.0f;
    const float distance = sqrtf(distance_sq);
    const float inner = radius * (1.0f - fminf(fmaxf(b->softness, 0.0f), 1.0f));
    float edge = distance <= inner ? 1.0f : (radius - distance) / (radius - inner);
    edge = edge * edge * (3.0f - 2.0f * edge); /* Smoothstep. */
    return fminf(fmaxf(b->opacity, 0.0f), 1.0f) * (1.0f - depth) * edge;
}

/* The darkest blob shadow over a pixel (0: none). */
static float wpe__blob_shade(const WPE_MaterialUniforms* u, const float* v) {
    float shade = 0.0f;
    const WPE_Vec3 p = wpe_vec3(v[WPE__V_WORLD], v[WPE__V_WORLD_Y], v[WPE__V_WORLD + 2]);
    for (uint32_t i = 0; i < u->blob_shadow_count; ++i)
        shade = fmaxf(shade, wpe_blob_shadow_amount(&u->blob_shadows[i], p));
    return shade;
}

/* Glow as fog leaves it: fog hides the glow with the light. */
static float wpe__fogged_glow(const WPE_MaterialUniforms* u, const float* v, float glow) {
    return glow * (1.0f - wpe_fog_factor(&u->fog, v[WPE__V_DISTANCE])) *
           (1.0f - wpe_height_fog_factor(&u->fog, v[WPE__V_DISTANCE], v[WPE__V_WORLD_Y]));
}

/* A glowing edge (a dissolve's or a coat's): its own color, unlit, glowing by c.w, under fog and overlay. */
static bool wpe__hot_edge(const WPE_MaterialUniforms* u, const WPE_FragmentInput* in, WPE_Vec4 c,
                          WPE_Vec4* out_color) {
    const float* v = in->varyings;
    WPE_Vec3 hot = wpe_fog_apply(&u->fog, wpe_vec3(c.x, c.y, c.z), v[WPE__V_DISTANCE], v[WPE__V_WORLD_Y]);
    if (u->overlay.w > 0.0f)
        hot =
            wpe_vec3_lerp(hot, wpe_vec3(u->overlay.x, u->overlay.y, u->overlay.z), fminf(u->overlay.w, 1.0f));
    *out_color = wpe_vec4(hot.x, hot.y, hot.z, 1.0f - fminf(fmaxf(u->transparency, 0.0f), 1.0f));
    *in->glow = wpe__fogged_glow(u, v, fminf(c.w, 1.0f));
    return true;
}

static bool wpe__material_fs(const void* uniforms, const WPE_FragmentInput* in, WPE_Vec4* out_color) {
    const WPE_MaterialUniforms* u = uniforms;
    const WPE_Material* m = u->material;
    const float* v = in->varyings;
    const WPE_Vec4 one = wpe_vec4(1, 1, 1, 1);
    if (wpe__clipping(u) && wpe__clipped(u, &v[WPE__V_CLIP])) return false; /* Cut away. */
    if (u->dissolve > 0.0f) {
        bool edge;
        if (wpe_dissolve_cut(u, wpe_vec3(v[WPE__V_WORLD], v[WPE__V_WORLD_Y], v[WPE__V_WORLD + 2]), &edge))
            return false;                                                    /* Eaten away. */
        if (edge) return wpe__hot_edge(u, in, u->dissolve_color, out_color); /* The burning edge. */
    }
    WPE_CoatPart coat = WPE_COAT_BARE;
    float coat_shade = 0.5f;
    if (u->coat > 0.0f) {
        coat = wpe_coat_at(u, wpe_vec3(v[WPE__V_WORLD], v[WPE__V_WORLD_Y], v[WPE__V_WORLD + 2]), &coat_shade);
        if (coat == WPE_COAT_FRONT && u->coat_edge_color.w > 0.0f)
            return wpe__hot_edge(u, in, u->coat_edge_color, out_color); /* A glowing front. */
    }
    if (u->cap_color.w > 0.0f && in->front_facing == u->mirrored) {
        /* The inside of a cut (a back face): flat, with fog, overlay and transparency as usual. */
        WPE_Vec3 cap = wpe_vec3(u->cap_color.x, u->cap_color.y, u->cap_color.z);
        cap = wpe_fog_apply(&u->fog, cap, v[WPE__V_DISTANCE], v[WPE__V_WORLD_Y]);
        if (u->overlay.w > 0.0f)
            cap = wpe_vec3_lerp(cap, wpe_vec3(u->overlay.x, u->overlay.y, u->overlay.z),
                                fminf(u->overlay.w, 1.0f));
        const float alpha = fminf(u->cap_color.w, 1.0f) * (1.0f - fminf(fmaxf(u->transparency, 0.0f), 1.0f));
        *out_color = wpe_vec4(cap.x, cap.y, cap.z, alpha);
        if (u->glow > 0.0f) *in->glow = wpe__fogged_glow(u, v, u->glow); /* (A glowing body's inside too.) */
        return true;
    }

    float vertex_alpha = v[WPE__V_COLOR + 3];
    const WPE_Vec4 tex = wpe__diffuse_texel(u, in, &vertex_alpha);
    WPE_Vec4 base = wpe_vec4(
        m->diffuse_factor.x * tex.x * v[WPE__V_COLOR + 0], m->diffuse_factor.y * tex.y * v[WPE__V_COLOR + 1],
        m->diffuse_factor.z * tex.z * v[WPE__V_COLOR + 2], m->diffuse_factor.w * tex.w * vertex_alpha);
    if (!wpe__resolve_alpha(m, &base.w)) return false;
    if (coat == WPE_COAT_COVERED) {
        /* The coat over the surface: its color, mottled around it (shade 0.5 leaves it as it is). */
        const float mottle = 1.0f + fminf(fmaxf(u->coat_mottle, 0.0f), 1.0f) * (coat_shade - 0.5f);
        const float hide = fminf(fmaxf(u->coat_color.w, 0.0f), 1.0f);
        for (int i = 0; i < 3; ++i)
            base.v[i] += (u->coat_color.v[i] * mottle - base.v[i]) * hide;
    } else if (coat == WPE_COAT_FRONT) {
        base =
            wpe_vec4(u->coat_edge_color.x, u->coat_edge_color.y, u->coat_edge_color.z, base.w); /* A crack. */
    }

    WPE_Vec3 color;
    if (m->workflow == WPE_MATERIAL_UNLIT || u->unlit) {
        color = wpe_vec3(base.x, base.y, base.z);
        /* A mesh made unlit still takes the sun's shadow: shadowed parts fall to the ambient light, as lit
         * surfaces do. */
        if (u->unlit && u->sun_shadow) {
            const float shadow = wpe_shadow_visibility(u->sun_shadow, v[WPE__V_SHADOW], v[WPE__V_SHADOW + 1],
                                                       v[WPE__V_SHADOW + 2]);
            for (int i = 0; i < 3; ++i) {
                const float floor_light = fminf(fmaxf(u->ambient.v[i], 0.0f), 1.0f);
                color.v[i] *= floor_light + (1.0f - floor_light) * shadow;
            }
        }
    } else {
        WPE_Vec3 diffuse, specular;
        float gloss;
        if (m->workflow == WPE_MATERIAL_METALLIC_ROUGHNESS) {
            const WPE_Vec4 mr = wpe__sample_ref(u, &m->metallic_roughness_texture, in, one);
            const float metallic = m->metallic_factor * mr.z;
            const float roughness = m->roughness_factor * mr.y;
            diffuse = wpe_vec3_scale(wpe_vec3(base.x, base.y, base.z), 1.0f - metallic);
            specular = wpe_vec3(0.04f + (base.x - 0.04f) * metallic, 0.04f + (base.y - 0.04f) * metallic,
                                0.04f + (base.z - 0.04f) * metallic);
            gloss = 1.0f - roughness;
        } else {
            const WPE_Vec4 sg = wpe__sample_ref(u, &m->specular_glossiness_texture, in, one);
            diffuse = wpe_vec3(base.x, base.y, base.z);
            specular = wpe_vec3(m->specular_factor.x * sg.x, m->specular_factor.y * sg.y,
                                m->specular_factor.z * sg.z);
            gloss = m->glossiness_factor * sg.w;
        }
        if (coat != WPE_COAT_BARE) {
            /* The coat is its own surface: not metal, matte, or glossy by its shine (ice). */
            const float shine = fminf(fmaxf(u->coat_shine, 0.0f), 1.0f);
            diffuse = wpe_vec3(base.x, base.y, base.z);
            specular = wpe_vec3(0.04f + 0.36f * shine, 0.04f + 0.36f * shine, 0.04f + 0.36f * shine);
            gloss = coat == WPE_COAT_COVERED ? shine : 0.0f;
        }

        /* Sun: per-vertex terms, replaced by per-pixel normal-mapped terms when available. */
        float sun_ndl = v[WPE__V_SUN_NDL], sun_spec = v[WPE__V_SUN_SPEC];
        const WPE_Vec3 sun_ts = wpe_vec3(v[WPE__V_SUN_TS], v[WPE__V_SUN_TS + 1], v[WPE__V_SUN_TS + 2]);
        if (wpe__normal_mapped(u) && wpe_vec3_length_sq(sun_ts) > 1e-8f) {
            const WPE_Vec4 nt = wpe__sample_ref(u, &m->normal_texture, in, wpe_vec4(0.5f, 0.5f, 1.0f, 1.0f));
            const WPE_Vec3 nm =
                wpe_vec3_normalize(wpe_vec3((nt.x * 2.0f - 1.0f) * m->normal_scale,
                                            (nt.y * 2.0f - 1.0f) * m->normal_scale, nt.z * 2.0f - 1.0f));
            const WPE_Vec3 l = wpe_vec3_normalize(sun_ts);
            const WPE_Vec3 h =
                wpe_vec3_normalize(wpe_vec3(v[WPE__V_HALF_TS], v[WPE__V_HALF_TS + 1], v[WPE__V_HALF_TS + 2]));
            float ndl = wpe_vec3_dot(nm, l), ndh = wpe_vec3_dot(nm, h);
            if ((m->double_sided || u->double_sided) && !in->front_facing) {
                ndl = -ndl;
                ndh = -ndh;
            }
            sun_ndl = ndl > 0.0f ? ndl : 0.0f;
            sun_spec = (ndl > 0.0f && ndh > 0.0f) ? powf(ndh, u->shininess) : 0.0f;
        }
        const float shadow = u->sun_shadow ? wpe_shadow_visibility(u->sun_shadow, v[WPE__V_SHADOW],
                                                                   v[WPE__V_SHADOW + 1], v[WPE__V_SHADOW + 2])
                                           : 1.0f;

        const float ao =
            1.0f + m->occlusion_strength * (wpe__sample_ref(u, &m->occlusion_texture, in, one).x - 1.0f);
        for (int i = 0; i < 3; ++i) {
            const float diffuse_light = v[WPE__V_DIFFUSE + i] + u->sun_color.v[i] * sun_ndl * shadow;
            const float specular_light = v[WPE__V_SPECULAR + i] + u->sun_color.v[i] * sun_spec * shadow;
            /* Ambient as a uniform environment: scattered diffusely and reflected specularly. */
            const float ambient_specular = specular.v[i] * u->ambient.v[i];
            color.v[i] = (diffuse.v[i] * diffuse_light + ambient_specular) * ao +
                         specular.v[i] * specular_light * gloss;
        }
    }

    if (u->blob_shadow_count > 0) color = wpe_vec3_scale(color, 1.0f - wpe__blob_shade(u, v));
    if (wpe__reflecting(u)) {
        const WPE_Vec3 r = wpe_vec3(v[WPE__V_REFLECT], v[WPE__V_REFLECT + 1], v[WPE__V_REFLECT + 2]);
        if (wpe_vec3_length_sq(r) > 1e-12f) {
            /* Screen: 1 - (1 - color)(1 - mirrored), so dark parts of the environment leave the paint alone.
             */
            const WPE_Vec3 mirrored = wpe_reflection_color(&u->environment, wpe_vec3_normalize(r));
            const float strength = fminf(u->reflection, 1.0f);
            for (int i = 0; i < 3; ++i) {
                const float c = fminf(fmaxf(color.v[i], 0.0f), 1.0f);
                const float e = fminf(fmaxf(mirrored.v[i] * strength, 0.0f), 1.0f);
                color.v[i] = 1.0f - (1.0f - c) * (1.0f - e);
            }
        }
    }
    const WPE_Vec4 emissive_tex = wpe__sample_ref(u, &m->emissive_texture, in, one);
    float glow = u->glow;
    for (int i = 0; i < 3; ++i) {
        const float emitted = m->emissive_factor.v[i] * emissive_tex.v[i];
        color.v[i] += emitted;
        glow = fmaxf(glow, u->glow + emitted);
    }
    float alpha = base.w;
    if (u->hologram > 0.0f) wpe__project(u, in, &color, &alpha, &glow);
    if (glow > 0.0f) *in->glow = wpe__fogged_glow(u, v, glow);

    color = wpe_fog_apply(&u->fog, color, v[WPE__V_DISTANCE], v[WPE__V_WORLD_Y]);
    if (u->overlay.w > 0.0f)
        color = wpe_vec3_lerp(color, wpe_vec3(u->overlay.x, u->overlay.y, u->overlay.z),
                              fminf(u->overlay.w, 1.0f));
    if (u->transparency > 0.0f) alpha *= 1.0f - fminf(u->transparency, 1.0f);

    *out_color = wpe_vec4(color.x, color.y, color.z, alpha);
    return true;
}

/* ---- Depth-only (shadow casters) ------------------------------------------------------------------ */

/* Writes the depth programs' varyings; returns the vertex's world position. */
static WPE_Vec3 wpe__depth_vertex(const void* uniforms, const void* vertex, WPE_Vec4* out_position,
                                  float* out) {
    const WPE_MaterialUniforms* u = uniforms;
    const WPE_MeshVertex* v = vertex;
    WPE_Vec3 position = v->position, normal = v->normal, tangent = wpe_vec3(0, 0, 0);
    if (u->joint_palette) wpe__skin(u, v, &position, &normal, &tangent);
    WPE_Vec3 world_position = wpe_mat4_transform_point(&u->world, position);
    wpe__write_uvs(u, v, position, normal, world_position, out); /* (Alpha-masked casters sample them.) */
    if (u->water || u->wind || u->bulge_count > 0) {
        const WPE_Vec3 rest = world_position;
        if (u->bulge_count > 0) world_position = wpe__bulged(u, world_position, NULL, NULL);
        if (u->water) {
            float height, slope_x, slope_z, brightness;
            wpe_water_wave(&u->waves, rest.x, rest.z, &height, &slope_x, &slope_z, &brightness);
            world_position.y += height;
        }
        if (u->wind)
            world_position =
                wpe_vec3_add(world_position, wpe_wind_offset(&u->winds, world_position, position));
        *out_position = wpe_mat4_mul_vec4(
            &u->view_projection, wpe_vec4(world_position.x, world_position.y, world_position.z, 1.0f));
    } else {
        *out_position = wpe_mat4_mul_vec4(&u->mvp, wpe_vec4(position.x, position.y, position.z, 1.0f));
    }
    for (int i = 0; i < 4; ++i)
        out[WPE__V_COLOR + i] = v->color[i];
    wpe__clip_distances(u, world_position, &out[WPE__V_DEPTH_CLIP]);
    return world_position;
}

static void wpe__depth_vs(const void* uniforms, const void* vertex, WPE_Vec4* out_position, float* out) {
    (void)wpe__depth_vertex(uniforms, vertex, out_position, out);
}

/* The masked casters' vertices also carry the world position (where dissolving eats them away). */
static void wpe__depth_masked_vs(const void* uniforms, const void* vertex, WPE_Vec4* out_position,
                                 float* out) {
    const WPE_Vec3 world_position = wpe__depth_vertex(uniforms, vertex, out_position, out);
    out[WPE__V_DEPTH_WORLD + 0] = world_position.x;
    out[WPE__V_DEPTH_WORLD + 1] = world_position.y;
    out[WPE__V_DEPTH_WORLD + 2] = world_position.z;
}

/* Alpha-tested or clipped casters: discard where the material would be cut out, or the clip plane cuts. */
static bool wpe__depth_mask_fs(const void* uniforms, const WPE_FragmentInput* in, WPE_Vec4* out_color) {
    const WPE_MaterialUniforms* u = uniforms;
    const WPE_Material* m = u->material;
    if (wpe__clipping(u) && wpe__clipped(u, &in->varyings[WPE__V_DEPTH_CLIP])) return false; /* Cut away. */
    if (u->dissolve > 0.0f) {
        const float* w = &in->varyings[WPE__V_DEPTH_WORLD];
        bool edge;
        if (wpe_dissolve_cut(u, wpe_vec3(w[0], w[1], w[2]), &edge)) return false; /* Eaten away. */
    }
    if (m->alpha_mode == WPE_ALPHA_OPAQUE) {
        *out_color = wpe_vec4(0, 0, 0, 1);
        return true;
    }
    float vertex_alpha = in->varyings[WPE__V_COLOR + 3];
    const WPE_Vec4 tex = wpe__diffuse_texel(u, in, &vertex_alpha);
    float alpha = m->diffuse_factor.w * tex.w * vertex_alpha;
    *out_color = wpe_vec4(0, 0, 0, 1);
    return wpe__resolve_alpha(m, &alpha);
}

static const WPE_ShaderProgram wpe__material_program = {
    .vertex = wpe__material_vs,
    .fragment = wpe__material_fs,
    .varying_count = WPE__V_COUNT,
    .uv_derivatives = true,
    .uv_varying = WPE__V_UV0,
    .vertex_lerp = wpe__material_lerp,
};

static const WPE_ShaderProgram wpe__depth_program = {
    .vertex = wpe__depth_vs,
    .fragment = NULL, /* Opaque casters only write depth. */
    .varying_count = WPE__V_DEPTH_COUNT,
    .vertex_lerp = wpe__material_lerp,
};

static const WPE_ShaderProgram wpe__depth_masked_program = {
    .vertex = wpe__depth_masked_vs,
    .fragment = wpe__depth_mask_fs,
    .varying_count = WPE__V_DEPTH_MASKED_COUNT,
    .uv_derivatives = true,
    .uv_varying = WPE__V_UV0,
    .vertex_lerp = wpe__material_lerp,
};

const WPE_ShaderProgram* wpe_shader_material(void) {
    return &wpe__material_program;
}

const WPE_ShaderProgram* wpe_shader_material_depth(bool alpha_masked) {
    return alpha_masked ? &wpe__depth_masked_program : &wpe__depth_program;
}
