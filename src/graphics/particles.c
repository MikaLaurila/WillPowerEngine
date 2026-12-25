#define WPE_LOG_MODULE "graphics"
#include <math.h>
#include <string.h>

#include "core/alloc.h"
#include "core/log.h"
#include "graphics/billboard_internal.h"
#include "graphics/scene_render.h"
#include "scene/scene.h"

#define WPE__PARTICLE_GRAIN 2048u /* Particles per job chunk; smaller emitters stay on this thread. */
#define WPE__TWO_PI 6.28318530717958647692f

WPE_ParticleEmitter wpe_particle_emitter_default(void) {
    return (WPE_ParticleEmitter){
        .columns = 1,
        .rows = 1,
        .blend = WPE_BILLBOARD_ALPHA,
        .color_start = wpe_vec4(1, 1, 1, 1),
        .color_end = wpe_vec4(1, 1, 1, 0),
        .size_start = 0.2f,
        .size_end = 0.05f,
        .playing = true,
        .loop = true,
        .rate = 20.0f,
        .max_particles = 256,
        .world_space = true,
        .shape_size = wpe_vec3(1, 1, 1),
        /* The default slash's crescent. */
        .curve = {{{-0.6f, 0.0f, 0.0f}}, {{-0.3f, 0.45f, 0.0f}}, {{0.3f, 0.45f, 0.0f}}, {{0.6f, 0.0f, 0.0f}}},
        .lifetime_min = 1.0f,
        .lifetime_max = 1.0f,
        .speed_min = 1.0f,
        .speed_max = 2.0f,
        .direction = wpe_vec3(0, 1, 0),
        .spread = 15.0f * WPE_PI / 180.0f,
        .flutter_rate = 1.0f,
        .friction = 0.5f};
}

/* ---- Random numbers: xorshift64*, seeded through splitmix64 so nearby seeds differ. ------------------- */

static uint64_t wpe__seed(uint64_t seed) {
    uint64_t z = seed + 0x9E3779B97F4A7C15ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    z ^= z >> 31;
    return z ? z : 1;
}

static uint64_t wpe__next(uint64_t* state) {
    uint64_t x = *state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    *state = x;
    return x * 0x2545F4914F6CDD1Dull;
}

/* Uniform in [0, 1). */
static float wpe__unit(uint64_t* state) {
    return (float)(wpe__next(state) >> 40) / 16777216.0f;
}

static float wpe__between(uint64_t* state, float a, float b) {
    return a + (b - a) * wpe__unit(state);
}

/* ---- Spawning ---------------------------------------------------------------------------------------- */

/* A unit direction within `spread` radians of `axis` (uniform over the cone's cap). */
static WPE_Vec3 wpe__cone(uint64_t* random, WPE_Vec3 axis, float spread) {
    const float cos_theta = 1.0f - wpe__unit(random) * (1.0f - cosf(spread));
    const float sin_theta = sqrtf(fmaxf(0.0f, 1.0f - cos_theta * cos_theta));
    const float phi = wpe__unit(random) * WPE__TWO_PI;
    /* Any two directions perpendicular to the axis. */
    const WPE_Vec3 helper = fabsf(axis.y) < 0.99f ? wpe_vec3(0, 1, 0) : wpe_vec3(1, 0, 0);
    const WPE_Vec3 u = wpe_vec3_normalize(wpe_vec3_cross(helper, axis));
    const WPE_Vec3 v = wpe_vec3_cross(axis, u);
    return wpe_vec3_add(
        wpe_vec3_scale(axis, cos_theta),
        wpe_vec3_add(wpe_vec3_scale(u, sin_theta * cosf(phi)), wpe_vec3_scale(v, sin_theta * sinf(phi))));
}

#define WPE__CURVE_SAMPLES 32

static WPE_Vec3 wpe__bezier(const WPE_Vec3 points[4], float t) {
    const float u = 1.0f - t;
    const float w[4] = {u * u * u, 3.0f * u * u * t, 3.0f * u * t * t, t * t * t};
    WPE_Vec3 p = wpe_vec3(0, 0, 0);
    for (int i = 0; i < 4; ++i)
        p = wpe_vec3_add(p, wpe_vec3_scale(points[i], w[i]));
    return p;
}

/* The curve's length up to evenly spaced parameters (lengths[0] = 0), measured once per emission. */
static void wpe__curve_lengths(const WPE_Vec3 points[4], float lengths[WPE__CURVE_SAMPLES + 1]) {
    lengths[0] = 0.0f;
    WPE_Vec3 previous = points[0];
    for (int i = 1; i <= WPE__CURVE_SAMPLES; ++i) {
        const WPE_Vec3 p = wpe__bezier(points, (float)i / WPE__CURVE_SAMPLES);
        lengths[i] = lengths[i - 1] + wpe_vec3_length(wpe_vec3_sub(p, previous));
        previous = p;
    }
}

/* The point `along` (0..1) of the curve's length. */
static WPE_Vec3 wpe__curve_point(const WPE_Vec3 points[4], const float lengths[WPE__CURVE_SAMPLES + 1],
                                 float along) {
    const float total = lengths[WPE__CURVE_SAMPLES];
    if (!(total > 1e-9f)) return wpe__bezier(points, along); /* All four points together. */
    const float goal = along * total;
    int lo = 1, hi = WPE__CURVE_SAMPLES; /* The first sample at or past the goal. */
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (lengths[mid] < goal)
            lo = mid + 1;
        else
            hi = mid;
    }
    const float span = lengths[lo] - lengths[lo - 1];
    const float f = span > 1e-9f ? (goal - lengths[lo - 1]) / span : 0.0f;
    return wpe__bezier(points, ((float)(lo - 1) + f) / WPE__CURVE_SAMPLES);
}

/* Where a new particle starts, in the emitter's space. `curve_lengths` is set for the CURVE shape. */
static WPE_Vec3 wpe__spawn_point(uint64_t* random, const WPE_ParticleEmitter* e, const float* curve_lengths) {
    switch (e->shape) {
    case WPE_PARTICLES_SPHERE_EDGE:
        return wpe_vec3_scale(wpe__cone(random, wpe_vec3(0, 1, 0), WPE_PI), e->shape_size.x);
    case WPE_PARTICLES_SPHERE:
    case WPE_PARTICLES_HEMISPHERE: {
        /* Uniform in the ball: a random direction at a radius growing with the cube root. A cap of 90 degrees
         * around +Y is the upper half. */
        const float cap = e->shape == WPE_PARTICLES_SPHERE ? WPE_PI : 0.5f * WPE_PI;
        const WPE_Vec3 direction = wpe__cone(random, wpe_vec3(0, 1, 0), cap);
        return wpe_vec3_scale(direction, e->shape_size.x * cbrtf(wpe__unit(random)));
    }
    case WPE_PARTICLES_BOX:
        return wpe_vec3((wpe__unit(random) - 0.5f) * e->shape_size.x,
                        (wpe__unit(random) - 0.5f) * e->shape_size.y,
                        (wpe__unit(random) - 0.5f) * e->shape_size.z);
    case WPE_PARTICLES_DISK:
    case WPE_PARTICLES_DISK_EDGE: {
        /* Uniform over the disk's area: the radius grows with the square root. */
        const float angle = wpe__unit(random) * WPE__TWO_PI;
        const float radius =
            e->shape_size.x * (e->shape == WPE_PARTICLES_DISK ? sqrtf(wpe__unit(random)) : 1.0f);
        return wpe_vec3(radius * cosf(angle), 0.0f, radius * sinf(angle));
    }
    case WPE_PARTICLES_LINE:
        return wpe_vec3((wpe__unit(random) - 0.5f) * e->shape_size.x, 0.0f, 0.0f);
    case WPE_PARTICLES_CURVE:
        return wpe__curve_point(e->curve, curve_lengths, wpe__unit(random));
    case WPE_PARTICLES_POINT:
    default:
        return wpe_vec3(0, 0, 0);
    }
}

/* Makes room for max_particles (keeping the oldest that fit). */
static bool wpe__reserve(WPE_ParticleEmitter* e) {
    const uint32_t wanted = e->max_particles ? e->max_particles : 1;
    if (e->capacity == wanted) return true;
    WPE_Particle* particles = wpe_realloc(e->particles, (size_t)wanted * sizeof *particles);
    if (!particles) {
        wpe_log_error("out of memory for %u particles", wanted);
        return false;
    }
    e->particles = particles;
    e->capacity = wanted;
    if (e->count > wanted) e->count = wanted;
    return true;
}

static uint32_t wpe__emit(WPE_ParticleEmitter* e, const WPE_Mat4* world, uint32_t count) {
    if (!wpe__reserve(e)) return 0;
    const WPE_Vec3 axis =
        wpe_vec3_length(e->direction) > 1e-6f ? wpe_vec3_normalize(e->direction) : wpe_vec3(0, 1, 0);
    float curve_lengths[WPE__CURVE_SAMPLES + 1] = {0};
    if (e->shape == WPE_PARTICLES_CURVE && count > 0) wpe__curve_lengths(e->curve, curve_lengths);
    uint32_t emitted = 0;
    for (; emitted < count && e->count < e->capacity; ++emitted) {
        WPE_Vec3 position = wpe__spawn_point(&e->random, e, curve_lengths);
        const float away = wpe_vec3_length(position);
        const WPE_Vec3 cone_axis = e->outward && away > 1e-6f ? wpe_vec3_scale(position, 1.0f / away) : axis;
        WPE_Vec3 velocity = wpe_vec3_scale(wpe__cone(&e->random, cone_axis, e->spread),
                                           wpe__between(&e->random, e->speed_min, e->speed_max));
        if (e->world_space) {
            /* Into the world: positions with the emitter's whole transform, velocities turned (their speed
             * stays in world units). */
            position = wpe_mat4_transform_point(world, position);
            const float speed = wpe_vec3_length(velocity);
            const WPE_Vec3 turned = wpe_mat4_transform_dir(world, velocity);
            velocity = wpe_vec3_length(turned) > 1e-9f ? wpe_vec3_scale(wpe_vec3_normalize(turned), speed)
                                                       : velocity;
        }
        e->particles[e->count++] = (WPE_Particle){
            .scale = 1.0f,
            .ground = e->land_local ? world->m[3][1] : 0.0f,
            .position = position,
            .velocity = velocity,
            .lifetime = fmaxf(wpe__between(&e->random, e->lifetime_min, e->lifetime_max), 1e-3f),
            .rotation = e->random_rotation ? wpe__unit(&e->random) * WPE__TWO_PI : 0.0f,
            .spin = wpe__between(&e->random, e->spin_min, e->spin_max),
            /* (Drawn only when it flutters, so emitters without it play exactly as before.) */
            .flutter_phase = e->flutter != 0.0f ? wpe__unit(&e->random) * WPE__TWO_PI : 0.0f,
        };
        if (e->random_frame) {
            const uint32_t grid = (e->columns ? e->columns : 1) * (e->rows ? e->rows : 1);
            const uint32_t frames = e->frame_count && e->frame_count < grid ? e->frame_count : grid;
            e->particles[e->count - 1].frame = (uint32_t)(wpe__unit(&e->random) * (float)frames) % frames;
        }
        /* (Drawn only for tumbling emitters, likewise.) */
        if (e->tumble_max > 0.0f) {
            WPE_Particle* p = &e->particles[e->count - 1];
            p->tumble = wpe__unit(&e->random) * WPE__TWO_PI;
            p->tumble_rate = wpe__between(&e->random, e->tumble_min, e->tumble_max) * WPE__TWO_PI *
                             (wpe__unit(&e->random) < 0.5f ? -1.0f : 1.0f);
        }
        if (e->bounce > 0.0f)
            e->particles[e->count - 1].bounce = e->bounce * wpe__between(&e->random, 0.6f, 1.0f);
        if (e->size_vary > 0.0f)
            e->particles[e->count - 1].scale = 1.0f - e->size_vary * wpe__unit(&e->random);
    }
    return emitted;
}

/* ---- Simulation -------------------------------------------------------------------------------------- */

typedef struct wpe__Integrate {
    WPE_Particle* particles;
    WPE_Vec3 gravity;   /* In the particles' space. */
    WPE_Vec3 attractor; /* In the particles' space. */
    float attraction, attractor_radius;
    float damping; /* Velocity kept this step. */
    float flutter; /* Sway speed (units per second) and its angular rate (radians per second). */
    float flutter_omega;
    /* The wind's drift (world space; only for world-space emitters): along (dir_x, dir_z) at `wind` meters
     * per second, a quarter always and the rest in gusts. */
    float wind, wind_dir_x, wind_dir_z, gust_k, gust_shift;
    bool land, bounce;
    float land_y, friction;
    float flat_turn; /* Debris at rest lies at a multiple of this rotation (radians). */
    float dt;
} wpe__Integrate;

#define WPE__REST_SPEED 0.25f /* Bounces slower than this (units per second) end in a slide... */
#define WPE__STOP_SPEED 0.05f /* ...and slides slower than this in rest. */
#define WPE__TIP_SPEED 10.0f  /* Radians per second a piece at rest tips onto its side with. */

/* `angle` moved at most `step` toward the nearest multiple of `turn`. */
static float wpe__toward_multiple(float angle, float turn, float step) {
    const float goal = roundf(angle / turn) * turn;
    return angle + fminf(fmaxf(goal - angle, -step), step);
}

/* A piece of debris that has just gone down through the ground at height `ground`: back up, sliding along
 * it, or at rest. The ground brakes it along itself by `friction` times the speed it gives it upward
 * (Coulomb friction), so many small touches brake a sliding piece as much as a few large ones. */
static void wpe__hit_ground(const wpe__Integrate* s, WPE_Particle* p, float ground, float fall_step) {
    const float down = fmaxf(-p->velocity.y, 0.0f);
    float up = down * p->bounce;
    /* (Resting on the ground, a step's gravity alone gives `fall_step`: never a bounce.) */
    const bool sliding = up < WPE__REST_SPEED + fall_step;
    if (sliding) up = 0.0f;
    const float along = sqrtf(p->velocity.x * p->velocity.x + p->velocity.z * p->velocity.z);
    const float lost = s->friction * (down + up);
    const float kept = along > lost ? 1.0f - lost / along : 0.0f;
    p->velocity = wpe_vec3(p->velocity.x * kept, up, p->velocity.z * kept);
    p->position.y = sliding ? ground : ground + (ground - p->position.y) * p->bounce;
    const float turning = sliding ? kept : 0.4f + 0.6f * p->bounce;
    p->spin *= turning;
    p->tumble_rate *= turning;
    if (sliding && along * kept < WPE__STOP_SPEED) {
        p->velocity = wpe_vec3(0, 0, 0);
        p->landed = true;
    }
}

/* The squared distance from `point` to the segment a-b. */
static float wpe__segment_distance_sq(WPE_Vec3 a, WPE_Vec3 b, WPE_Vec3 point) {
    const WPE_Vec3 ab = wpe_vec3_sub(b, a);
    const float length_sq = wpe_vec3_dot(ab, ab);
    float t = length_sq > 1e-12f ? wpe_vec3_dot(wpe_vec3_sub(point, a), ab) / length_sq : 0.0f;
    t = fminf(fmaxf(t, 0.0f), 1.0f);
    const WPE_Vec3 d = wpe_vec3_sub(wpe_vec3_add(a, wpe_vec3_scale(ab, t)), point);
    return wpe_vec3_dot(d, d);
}

static void wpe__integrate(void* context, uint32_t begin, uint32_t end, uint32_t thread_index) {
    (void)thread_index;
    const wpe__Integrate* s = context;
    for (uint32_t i = begin; i < end; ++i) {
        WPE_Particle* p = &s->particles[i];
        p->age += s->dt;
        if (p->landed) { /* At rest for the rest of its life; debris still tips onto a flat side. */
            if (p->bounce > 0.0f) {
                p->rotation = wpe__toward_multiple(p->rotation, s->flat_turn, WPE__TIP_SPEED * s->dt);
                p->tumble = wpe__toward_multiple(p->tumble, WPE_PI, WPE__TIP_SPEED * s->dt);
            }
            continue;
        }
        WPE_Vec3 acceleration = s->gravity;
        if (s->attraction != 0.0f) {
            const WPE_Vec3 to = wpe_vec3_sub(s->attractor, p->position);
            const float distance = wpe_vec3_length(to);
            if (distance > 1e-6f)
                acceleration = wpe_vec3_add(acceleration, wpe_vec3_scale(to, s->attraction / distance));
        }
        p->velocity =
            wpe_vec3_scale(wpe_vec3_add(p->velocity, wpe_vec3_scale(acceleration, s->dt)), s->damping);
        const WPE_Vec3 from = p->position;
        p->position = wpe_vec3_add(p->position, wpe_vec3_scale(p->velocity, s->dt));
        if (s->flutter != 0.0f) {
            /* The sway's velocity at the step's middle: X, and Z half as much at another pace. */
            const float t = p->age - 0.5f * s->dt;
            const float x = sinf(p->flutter_phase + s->flutter_omega * t);
            const float z = 0.5f * cosf(1.7f * p->flutter_phase + 0.77f * s->flutter_omega * t);
            p->position = wpe_vec3_add(p->position, wpe_vec3_scale(wpe_vec3(x, 0.0f, z), s->flutter * s->dt));
        }
        if (s->wind != 0.0f) {
            const float along = p->position.x * s->wind_dir_x + p->position.z * s->wind_dir_z;
            const float gust = 0.5f + 0.5f * sinf(s->gust_k * along - s->gust_shift);
            const float drift = s->wind * (0.25f + 0.75f * gust) * s->dt;
            p->position.x += s->wind_dir_x * drift;
            p->position.z += s->wind_dir_z * drift;
        }
        p->tumble += p->tumble_rate * s->dt;
        const float ground = s->land_y + p->ground;
        if (s->land && p->position.y <= ground && from.y >= ground) {
            if (s->bounce && p->bounce > 0.0f) {
                wpe__hit_ground(s, p, ground, fabsf(acceleration.y) * s->dt);
            } else {
                p->position.y = ground;
                p->velocity = wpe_vec3(0, 0, 0);
                p->landed = true;
            }
        }
        /* Swallowed: anywhere along this step's path, so fast particles can't skip past the attractor. */
        if (s->attractor_radius > 0.0f && wpe__segment_distance_sq(from, p->position, s->attractor) <=
                                              s->attractor_radius * s->attractor_radius)
            p->age = p->lifetime;
        p->rotation += p->spin * s->dt;
    }
}

static WPE_Result wpe__advance(WPE_ParticleEmitter* e, const WPE_Mat4* world, WPE_JobSystem* jobs, float dt,
                               const WPE_WindSettings* wind) {
    if (!(dt > 0.0f)) return WPE_RESULT_OK;
    if (!wpe__reserve(e)) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
    /* Move what is alive (in order, chunk by chunk, so the result never depends on the threads)... */
    if (e->count > 0) {
        wpe__Integrate s = {.particles = e->particles,
                            .gravity = e->gravity,
                            .attractor =
                                e->world_space ? wpe_mat4_transform_point(world, e->attractor) : e->attractor,
                            .attraction = e->attraction,
                            .attractor_radius = e->attractor_radius,
                            .damping = fmaxf(0.0f, 1.0f - e->drag * dt),
                            .flutter = e->flutter,
                            .flutter_omega = e->flutter_rate * WPE__TWO_PI,
                            .land = e->land && e->world_space,
                            .land_y = e->land_y,
                            .bounce = e->bounce > 0.0f,
                            .friction = e->friction,
                            .flat_turn = e->texture ? WPE_PI : 0.5f * WPE_PI,
                            .dt = dt};
        const float dir_length =
            wind ? sqrtf(wind->direction.x * wind->direction.x + wind->direction.y * wind->direction.y)
                 : 0.0f;
        if (wind && e->wind != 0.0f && e->world_space && dir_length > 1e-6f && wind->strength > 0.0f) {
            s.wind = e->wind * wind->strength;
            s.wind_dir_x = wind->direction.x / dir_length;
            s.wind_dir_z = wind->direction.y / dir_length;
            s.gust_k = WPE__TWO_PI / fmaxf(wind->gust_size, 0.01f);
            s.gust_shift = s.gust_k * wind->gust_speed * wind->time; /* The gusts roll as the meshes' do. */
        }
        WPE_Mat4 inverse;
        if (!e->world_space && wpe_mat4_inverse(world, &inverse))
            s.gravity = wpe_mat4_transform_dir(&inverse, e->gravity);
        if (jobs && e->count > WPE__PARTICLE_GRAIN) {
            wpe_jobs_parallel_for(jobs, e->count, WPE__PARTICLE_GRAIN, wpe__integrate, &s);
        } else {
            wpe__integrate(&s, 0, e->count, 0);
        }
        /* ...drop the expired ones, keeping the order... */
        uint32_t kept = 0;
        for (uint32_t i = 0; i < e->count; ++i) {
            if (e->particles[i].age < e->particles[i].lifetime) e->particles[kept++] = e->particles[i];
        }
        e->count = kept;
    }
    /* ...then emit: a cycle's burst when it starts, and the steady rate while playing. */
    if (!e->playing) return WPE_RESULT_OK;
    if (!e->started) {
        e->started = true;
        e->time = 0.0f;
        wpe__emit(e, world, e->burst);
    }
    e->time += dt;
    if (e->duration > 0.0f && e->time >= e->duration) {
        if (e->loop) {
            e->time = fmodf(e->time, e->duration);
            wpe__emit(e, world, e->burst);
        } else {
            e->playing = false;
            e->started = false;
            return WPE_RESULT_OK;
        }
    }
    e->accumulator += e->rate * dt;
    const float whole = floorf(e->accumulator);
    if (whole >= 1.0f) {
        e->accumulator -= whole;
        wpe__emit(e, world, whole > 1e6f ? 1000000u : (uint32_t)whole);
    }
    return WPE_RESULT_OK;
}

static WPE_Mat4 wpe__world_of(const WPE_Ecs* ecs, WPE_Entity entity) {
    const WPE_Transform* t = wpe_ecs_get_component(ecs, entity, WPE_COMP_TRANSFORM);
    return t ? t->world : wpe_mat4_identity();
}

WPE_Result wpe_particles_update_in_wind(WPE_Ecs* ecs, WPE_JobSystem* jobs, float dt,
                                        const WPE_WindSettings* wind) {
    if (!ecs) return WPE_RESULT_ERROR_NULL_ARG;
    WPE_Result result = WPE_RESULT_OK;
    WPE_EcsIter it = wpe_ecs_query(ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_PARTICLES)});
    while (wpe_ecs_iter_next(&it)) {
        const WPE_Mat4 world = wpe__world_of(ecs, it.entity);
        const WPE_Result advanced =
            wpe__advance(wpe_ecs_iter_get(&it, WPE_COMP_PARTICLES), &world, jobs, dt, wind);
        if (result == WPE_RESULT_OK) result = advanced;
    }
    return result;
}

WPE_Result wpe_particles_update(WPE_Ecs* ecs, WPE_JobSystem* jobs, float dt) {
    return wpe_particles_update_in_wind(ecs, jobs, dt, NULL);
}

uint32_t wpe_particles_emit(WPE_Ecs* ecs, WPE_Entity entity, uint32_t count) {
    WPE_ParticleEmitter* e = ecs ? wpe_ecs_get_component(ecs, entity, WPE_COMP_PARTICLES) : NULL;
    if (!e) return 0;
    /* From where the emitter is now: game code often moves it and emits in one go, before the frame's
     * transform update would refresh the cached world matrix. */
    WPE_Mat4 world;
    if (!wpe_scene_compute_world_matrix(ecs, entity, &world)) world = wpe__world_of(ecs, entity);
    return wpe__emit(e, &world, count);
}

WPE_Result wpe_particles_preview(WPE_Ecs* ecs, WPE_Entity entity, float dt) {
    if (!ecs) return WPE_RESULT_ERROR_NULL_ARG;
    WPE_ParticleEmitter* e = wpe_ecs_get_component(ecs, entity, WPE_COMP_PARTICLES);
    if (!e) return WPE_RESULT_OK;
    /* Played and looped for the occasion; the settings are put back as they were. */
    const bool playing = e->playing, loop = e->loop;
    e->playing = true;
    e->loop = true;
    const WPE_Mat4 world = wpe__world_of(ecs, entity);
    const WPE_Result result = wpe__advance(e, &world, NULL, dt, NULL);
    e->playing = playing;
    e->loop = loop;
    return result;
}

void wpe_particles_clear(WPE_Ecs* ecs, WPE_Entity entity) {
    WPE_ParticleEmitter* e = ecs ? wpe_ecs_get_component(ecs, entity, WPE_COMP_PARTICLES) : NULL;
    if (!e) return;
    e->count = 0;
    e->time = 0.0f;
    e->accumulator = 0.0f;
    e->started = false;
}

void wpe_particles_restart(WPE_Ecs* ecs, WPE_Entity entity) {
    WPE_ParticleEmitter* e = ecs ? wpe_ecs_get_component(ecs, entity, WPE_COMP_PARTICLES) : NULL;
    if (!e) return;
    wpe_particles_clear(ecs, entity);
    e->playing = true;
}

/* ---- Hooks (registered in components.c) ------------------------------------------------------------- */

/* The runtime state starts empty whatever the initial data held (a copy of another emitter shares nothing).
 */
void wpe__particles_on_add(WPE_Ecs* ecs, WPE_Entity entity, void* component, void* user_data) {
    (void)ecs;
    WPE_ParticleEmitter* e = component;
    e->particles = NULL;
    e->count = e->capacity = 0;
    e->time = e->accumulator = 0.0f;
    e->started = false;
    e->random = wpe__seed(e->seed ? e->seed : entity);
    e->texture = wpe_asset_image(user_data, e->image);
    if (e->texture) {
        wpe_asset_retain(user_data, e->image);
    } else if (e->image != WPE_ASSET_NONE) {
        wpe_log_error("the particles of entity 0x%08x reference 0x%08x, which is not a loaded image", entity,
                      e->image);
    }
}

void wpe__particles_on_remove(WPE_Ecs* ecs, WPE_Entity entity, void* component, void* user_data) {
    (void)ecs;
    (void)entity;
    WPE_ParticleEmitter* e = component;
    wpe_free(e->particles);
    e->particles = NULL;
    e->count = e->capacity = 0;
    if (e->texture) wpe_asset_release(user_data, e->image);
    e->texture = NULL;
}
