/*
 * The sky: one triangle covering the screen at the far plane. Its corners carry the view ray through them
 * (rays are linear in screen position for any camera, so interpolating them is exact), and each pixel
 * colors its ray: a gradient by height or an equirectangular panorama, with the sun's disc on top.
 */
#include <math.h>

#include "graphics/sky_internal.h"

WPE_SkySettings wpe_sky_settings_default(void) {
    return (WPE_SkySettings){
        .mode = WPE_SKY_COLOR,
        .zenith = wpe_vec3(0.24f, 0.43f, 0.78f),
        .horizon = wpe_vec3(0.72f, 0.82f, 0.92f),
        .ground = wpe_vec3(0.32f, 0.31f, 0.3f),
        .curve = 0.5f,
        .sun_color = wpe_vec3(1.0f, 0.95f, 0.8f),
        .clouds = wpe_sky_clouds_default(),
    };
}

WPE_SkyClouds wpe_sky_clouds_default(void) {
    return (WPE_SkyClouds){
        .coverage = 0.0f,
        .height = 200.0f,
        .scale = 150.0f,
        .softness = 0.4f,
        .opacity = 0.9f,
        .speed = 8.0f,
        .fade = 3000.0f,
        .color = wpe_vec3(1.0f, 1.0f, 1.0f),
        .shade = wpe_vec3(0.62f, 0.66f, 0.74f),
    };
}

/* The cloud pattern repeats every WPE__CLOUD_PERIOD of its base cells (each octave's lattice wraps there). */
#define WPE__CLOUD_PERIOD 256

void wpe_sky_clouds_advance(WPE_SkyClouds* clouds, const WPE_WindSettings* wind, float speed, float dt) {
    if (!clouds || !(dt >= 0.0f) || !isfinite(dt) || !isfinite(speed)) return;
    WPE_Vec2 direction = {.x = 1.0f, .y = 0.0f};
    if (wind) {
        const float length =
            sqrtf(wind->direction.x * wind->direction.x + wind->direction.y * wind->direction.y);
        if (length > 1e-6f)
            direction = (WPE_Vec2){.x = wind->direction.x / length, .y = wind->direction.y / length};
    }
    const float period = (float)WPE__CLOUD_PERIOD * (clouds->scale > 0.0f ? clouds->scale : 1.0f);
    clouds->drift.x = fmodf(clouds->drift.x + direction.x * speed * dt, period);
    clouds->drift.y = fmodf(clouds->drift.y + direction.y * speed * dt, period);
}

typedef struct wpe__SkyUniforms {
    WPE_Mat4 inverse_view_projection;
    WPE_SkyMode mode;
    WPE_Vec3 zenith, horizon, ground;
    float curve;
    const WPE_Texture* panorama;
    float rotation; /* Fraction of a turn. */
    bool sun;
    WPE_Vec3 to_sun;
    float cos_edge, cos_core; /* The disc fades from its edge to 80 % of its radius. */
    WPE_Vec3 sun_color;
    float glow;
    WPE_FogParams fog; /* Its height fog only. */
    float distance;
    /* Clouds (coverage > 0): where the camera is on their ceiling (X, Z, in base cells, drift included). */
    bool clouds;
    WPE_SkyClouds cloud;
    float cloud_x, cloud_z, cloud_cells; /* cloud_cells: cells per meter (1 / scale). */
    float cloud_threshold;
    bool lit;             /* The sun lights their edges. */
    WPE_Vec2 to_sun_flat; /* Toward the sun along the ceiling, in cells (a small step). */
} wpe__SkyUniforms;

typedef struct wpe__SkyVertex {
    float x, y; /* Normalized device coordinates. */
} wpe__SkyVertex;

static const wpe__SkyVertex wpe__sky_vertices[3] = {{-1.0f, -1.0f}, {3.0f, -1.0f}, {-1.0f, 3.0f}};
static const uint32_t wpe__sky_indices[3] = {0, 1, 2};

static WPE_Vec3 wpe__unproject(const WPE_Mat4* inverse, float x, float y, float z) {
    const WPE_Vec4 p = wpe_mat4_mul_vec4(inverse, wpe_vec4(x, y, z, 1.0f));
    return wpe_vec3_scale(wpe_vec3(p.x, p.y, p.z), 1.0f / p.w);
}

/* Varyings: the view ray (unnormalized). */
static void wpe__sky_vs(const void* uniforms, const void* vertex, WPE_Vec4* out_position, float* out) {
    const wpe__SkyUniforms* u = uniforms;
    const wpe__SkyVertex* v = vertex;
    /* Just inside the far plane: exactly on it, interpolated depths rounding a hair past the cleared 1.0
     * would fail the depth test and leave holes. */
    *out_position = wpe_vec4(v->x, v->y, 0.99999f, 1.0f);
    const WPE_Vec3 ray = wpe_vec3_sub(wpe__unproject(&u->inverse_view_projection, v->x, v->y, 1.0f),
                                      wpe__unproject(&u->inverse_view_projection, v->x, v->y, -1.0f));
    out[0] = ray.x;
    out[1] = ray.y;
    out[2] = ray.z;
}

static float wpe__smoothstep(float edge0, float edge1, float x) {
    const float t = edge1 != edge0 ? (x - edge0) / (edge1 - edge0) : (x >= edge1 ? 1.0f : 0.0f);
    const float c = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    return c * c * (3.0f - 2.0f * c);
}

/* Value noise on an integer lattice that wraps every `period` cells: 0..1, smooth between lattice points. */
static float wpe__cloud_hash(int32_t x, int32_t y, int32_t period) {
    uint32_t h = (uint32_t)(x & (period - 1)) * 0x8DA6B343u ^ (uint32_t)(y & (period - 1)) * 0xD8163841u;
    h ^= h >> 13;
    h *= 0x85EBCA6Bu;
    h ^= h >> 16;
    return (float)(h & 0xFFFFu) * (1.0f / 65535.0f);
}

static float wpe__cloud_value(float x, float y, int32_t period) {
    const float fx = floorf(x), fy = floorf(y);
    const int32_t ix = (int32_t)fx, iy = (int32_t)fy;
    float tx = x - fx, ty = y - fy;
    tx = tx * tx * (3.0f - 2.0f * tx);
    ty = ty * ty * (3.0f - 2.0f * ty);
    const float a = wpe__cloud_hash(ix, iy, period), b = wpe__cloud_hash(ix + 1, iy, period);
    const float c = wpe__cloud_hash(ix, iy + 1, period), d = wpe__cloud_hash(ix + 1, iy + 1, period);
    return a + (b - a) * tx + (c - a) * ty + (a - b - c + d) * tx * ty;
}

/* Octaves of value noise (0..1, about 0.5 on average). `detail` (0..1) fades the finer octaves out, so far
 * clouds, many to a pixel, don't shimmer. Every octave wraps at the same distance (WPE__CLOUD_PERIOD base
 * cells), so the drift can wrap there unseen. */
static float wpe__cloud_noise(float x, float y, int octaves, float detail) {
    float sum = 0.0f, total = 0.0f, amplitude = 1.0f;
    int32_t period = WPE__CLOUD_PERIOD;
    for (int i = 0; i < octaves; ++i) {
        const float weight = i < 2 ? amplitude : amplitude * detail;
        if (weight <= 0.0f) break;
        /* Each octave shifted, so their lattices don't line up into a grid. */
        sum += weight * wpe__cloud_value(x + 17.31f * (float)i, y - 7.93f * (float)i, period);
        total += weight;
        x *= 2.0f;
        y *= 2.0f;
        period *= 2;
        amplitude *= 0.5f;
    }
    return sum / total;
}

/* The clouds over `color` along the (normalized) ray `d`. */
static WPE_Vec3 wpe__clouds(const wpe__SkyUniforms* u, WPE_Vec3 d, WPE_Vec3 color) {
    const WPE_SkyClouds* c = &u->cloud;
    if (d.y <= 0.002f) return color;
    const float along = c->height / d.y; /* Meters along the ray to the ceiling. */
    const float flat = along * sqrtf(fmaxf(1.0f - d.y * d.y, 0.0f));
    const float visible = 1.0f - wpe__smoothstep(c->fade * 0.35f, c->fade, flat);
    if (visible <= 0.0f) return color;
    const float x = u->cloud_x + d.x * along * u->cloud_cells, z = u->cloud_z + d.z * along * u->cloud_cells;
    /* Finer octaves go as a base cell shrinks toward a few pixels' worth (about 12 cells per fade). */
    const float detail = 1.0f - wpe__smoothstep(0.15f, 0.6f, flat / c->fade);
    const float n = wpe__cloud_noise(x, z, 5, detail);
    /* The threshold the noise must pass, so about `coverage` of the sky passes (the noise spreads around 0.5
     * roughly like a bell curve; its logit is close to the inverse): 1 overcast. */
    const float threshold = u->cloud_threshold;
    const float edge = 0.01f + 0.2f * c->softness;
    const float alpha = wpe__smoothstep(threshold - edge, threshold + edge, n) * c->opacity * visible;
    if (alpha <= 0.0f) return color;
    const float thickness = wpe__smoothstep(threshold, threshold + 0.25f, n);
    WPE_Vec3 cloud = wpe_vec3_lerp(c->color, c->shade, thickness);
    if (u->lit) {
        /* Thinner toward the sun: an edge facing it, lit. */
        const float toward = wpe__cloud_noise(x + u->to_sun_flat.x, z + u->to_sun_flat.y, 3, detail);
        const float lit = fminf(fmaxf((n - toward) * 6.0f, 0.0f), 1.0f);
        cloud = wpe_vec3_lerp(cloud, c->color, lit * 0.8f);
        /* A silver lining where the sun shines through the thin parts. */
        const float facing = wpe_vec3_dot(d, u->to_sun);
        if (facing > 0.0f) {
            const float lining = powf(facing, 24.0f) * (1.0f - thickness) * (0.4f + u->glow);
            cloud = wpe_vec3_add(cloud, wpe_vec3_scale(u->sun_color, lining));
        }
    }
    return wpe_vec3_lerp(color, cloud, alpha);
}

static const WPE_Sampler wpe__panorama_sampler = {.mag_filter = WPE_FILTER_NEAREST,
                                                  .min_filter = WPE_FILTER_NEAREST,
                                                  .wrap_u = WPE_WRAP_REPEAT,
                                                  .wrap_v = WPE_WRAP_CLAMP};

static bool wpe__sky_fs(const void* uniforms, const WPE_FragmentInput* in, WPE_Vec4* out_color) {
    const wpe__SkyUniforms* u = uniforms;
    const WPE_Vec3 d = wpe_vec3_normalize(wpe_vec3(in->varyings[0], in->varyings[1], in->varyings[2]));
    WPE_Vec3 color;
    if (u->mode == WPE_SKY_PANORAMA) {
        /* Equirectangular: longitude across (the image's center looks down -Z), latitude down. */
        const float up = d.y < -1.0f ? -1.0f : d.y > 1.0f ? 1.0f : d.y;
        const WPE_Vec2 uv = {.x = atan2f(d.x, -d.z) / (2.0f * WPE_PI) + 0.5f + u->rotation,
                             .y = acosf(up) / WPE_PI};
        const WPE_Vec4 t = wpe_texture_sample_lod(u->panorama, &wpe__panorama_sampler, uv, 0.0f);
        color = wpe_vec3(t.x, t.y, t.z);
    } else {
        const float height = d.y;
        const float amount = powf(fabsf(height), u->curve);
        color = wpe_vec3_lerp(u->horizon, height >= 0.0f ? u->zenith : u->ground, amount);
    }
    if (u->sun) {
        const float facing = wpe_vec3_dot(d, u->to_sun);
        if (u->glow > 0.0f && facing > 0.0f) {
            const float glow = u->glow * powf(facing, 48.0f);
            color = wpe_vec3_add(color, wpe_vec3_scale(u->sun_color, glow));
        }
        color = wpe_vec3_lerp(color, u->sun_color, wpe__smoothstep(u->cos_edge, u->cos_core, facing));
    }
    if (u->clouds) color = wpe__clouds(u, d, color);
    if (u->fog.height.density > 0.0f) {
        const float mist = wpe_height_fog_factor(&u->fog, u->distance, u->fog.camera_y + d.y * u->distance);
        color = wpe_vec3_lerp(color, u->fog.height.color, mist);
    }
    *out_color = wpe_vec4(color.x, color.y, color.z, 1.0f);
    return true;
}

static const WPE_ShaderProgram wpe__sky_program = {
    .vertex = wpe__sky_vs, .fragment = wpe__sky_fs, .varying_count = 3};

WPE_Result wpe__render_sky(WPE_Renderer* renderer, const WPE_SkySettings* sky,
                           const WPE_Mat4* view_projection, bool has_sun, WPE_Vec3 sun_direction,
                           const WPE_FogParams* fog, float distance, WPE_Vec3 camera_position) {
    if (sky->mode == WPE_SKY_COLOR || (sky->mode == WPE_SKY_PANORAMA && !sky->panorama)) return WPE_RESULT_OK;
    wpe__SkyUniforms u = {
        .mode = sky->mode,
        .zenith = sky->zenith,
        .horizon = sky->horizon,
        .ground = sky->ground,
        .curve = sky->curve > 0.0f ? sky->curve : 1.0f,
        .panorama = sky->panorama,
        .rotation = sky->rotation / 360.0f,
        .sun = has_sun && sky->sun_size > 0.0f,
        .to_sun = wpe_vec3_scale(wpe_vec3_normalize(sun_direction), -1.0f),
        .sun_color = sky->sun_color,
        .glow = sky->sun_glow,
        .fog = *fog,
        .distance = distance,
    };
    const WPE_SkyClouds* clouds = &sky->clouds;
    if (clouds->coverage > 0.0f && clouds->opacity > 0.0f && clouds->height > 0.0f && clouds->scale > 0.0f &&
        clouds->fade > 0.0f) {
        u.clouds = true;
        u.cloud = *clouds;
        u.cloud.coverage = fminf(clouds->coverage, 1.0f);
        u.cloud.softness = fminf(fmaxf(clouds->softness, 0.0f), 1.0f);
        u.cloud.opacity = fminf(clouds->opacity, 1.0f);
        u.cloud_cells = 1.0f / clouds->scale;
        const float c = fminf(fmaxf(u.cloud.coverage, 0.001f), 0.999f);
        u.cloud_threshold = 0.5f - 0.07f * logf(c / (1.0f - c));
        /* Wrapped to the pattern's period, so far from the origin the noise keeps its precision. */
        const float period = (float)WPE__CLOUD_PERIOD;
        u.cloud_x = fmodf((camera_position.x - clouds->drift.x) * u.cloud_cells, period);
        u.cloud_z = fmodf((camera_position.z - clouds->drift.y) * u.cloud_cells, period);
        if (u.cloud_x < 0.0f) u.cloud_x += period;
        if (u.cloud_z < 0.0f) u.cloud_z += period;
        const float flat = sqrtf(u.to_sun.x * u.to_sun.x + u.to_sun.z * u.to_sun.z);
        u.lit = has_sun && flat > 1e-4f;
        if (u.lit) u.to_sun_flat = (WPE_Vec2){.x = u.to_sun.x / flat * 0.12f, .y = u.to_sun.z / flat * 0.12f};
    }
    if (!wpe_mat4_inverse(view_projection, &u.inverse_view_projection))
        return WPE_RESULT_OK; /* Degenerate. */
    const float radius = sky->sun_size * (WPE_PI / 180.0f);
    u.cos_edge = cosf(radius);
    u.cos_core = cosf(radius * 0.8f);
    /* Behind every opaque draw (and before the transparent ones, which have the top bit), so pixels geometry
     * already covered fail the depth test before shading. */
    WPE_RenderState state = wpe_render_state_default();
    state.cull = WPE_CULL_NONE;
    state.depth_func = WPE_DEPTH_LEQUAL;
    state.depth_write = false;
    return wpe_renderer_submit(renderer, &(WPE_DrawDesc){.program = &wpe__sky_program,
                                                         .uniforms = &u,
                                                         .uniforms_size = sizeof u,
                                                         .vertices = wpe__sky_vertices,
                                                         .vertex_stride = sizeof *wpe__sky_vertices,
                                                         .vertex_count = 3,
                                                         .indices = wpe__sky_indices,
                                                         .index_count = 3,
                                                         .state = state,
                                                         .sort_key = (UINT64_C(1) << 63) - 1});
}
