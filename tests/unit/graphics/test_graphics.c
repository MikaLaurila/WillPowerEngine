#include "wpe_test.h"
#include "wpe_test_assets.h"

#include "assets/font.h"
#include "assets/procedural.h"
#include "graphics/anim_states.h"
#include "graphics/animation.h"
#include "graphics/billboard_internal.h" /* The flame's shape. */
#include "graphics/debug_lines.h"
#include "graphics/draw2d.h"
#include "graphics/graphics.h"
#include "graphics/material_shader.h"
#include "graphics/scene_render.h"
#include "graphics/transition.h"
#include "renderer/texture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ASSET(path) WPE_TEST_ASSETS_DIR "/" path

static WPE_Ecs* make_world(WPE_AssetManager* assets) {
    WPE_Ecs* ecs = NULL;
    WPE_TEST_ASSERT_OK(wpe_ecs_create(&ecs));
    WPE_TEST_ASSERT_OK(wpe_scene_register_components(ecs));
    WPE_TEST_ASSERT_OK(wpe_graphics_register_components(ecs, assets));
    return ecs;
}

/* ---- Animation sampling ---------------------------------------------------------------------------- */

static void test_graphics_sample_linear_step_and_clamp(void) {
    const float times[3] = {0.0f, 1.0f, 3.0f};
    const float values[9] = {0, 0, 0, 10, 20, 30, 10, 20, 50};
    WPE_AnimationChannel ch = {.path = WPE_ANIM_TRANSLATION,
                               .interpolation = WPE_INTERP_LINEAR,
                               .key_count = 3,
                               .times = times,
                               .values = values};
    float out[4];
    wpe_animation_sample_channel(&ch, 0.5f, out);
    WPE_TEST_ASSERT_NEAR(5.0, out[0], 1e-6);
    WPE_TEST_ASSERT_NEAR(15.0, out[2], 1e-6);
    wpe_animation_sample_channel(&ch, 2.0f, out);
    WPE_TEST_ASSERT_NEAR(40.0, out[2], 1e-5);
    wpe_animation_sample_channel(&ch, -1.0f, out); /* before first key */
    WPE_TEST_ASSERT_NEAR(0.0, out[0], 0);
    wpe_animation_sample_channel(&ch, 99.0f, out); /* after last key */
    WPE_TEST_ASSERT_NEAR(50.0, out[2], 0);
    wpe_animation_sample_channel(&ch, 1.0f, out); /* exactly on a key */
    WPE_TEST_ASSERT_NEAR(30.0, out[2], 0);

    ch.interpolation = WPE_INTERP_STEP;
    wpe_animation_sample_channel(&ch, 0.99f, out);
    WPE_TEST_ASSERT_NEAR(0.0, out[0], 0);
    wpe_animation_sample_channel(&ch, 2.5f, out);
    WPE_TEST_ASSERT_NEAR(30.0, out[2], 0);

    /* A single key is constant. */
    ch = (WPE_AnimationChannel){.path = WPE_ANIM_SCALE, .key_count = 1, .times = times, .values = values + 3};
    wpe_animation_sample_channel(&ch, 5.0f, out);
    WPE_TEST_ASSERT_NEAR(20.0, out[1], 0);
}

static void test_graphics_sample_rotation_slerps_shortest_path(void) {
    const WPE_Quat a = wpe_quat_identity();
    const WPE_Quat b = wpe_quat_from_axis_angle(wpe_vec3(0, 1, 0), WPE_PI / 2);
    /* Store b negated: same rotation, opposite hemisphere; interpolation must still take the short arc. */
    const float times[2] = {0, 1};
    const float values[8] = {a.x, a.y, a.z, a.w, -b.x, -b.y, -b.z, -b.w};
    const WPE_AnimationChannel ch = {
        .path = WPE_ANIM_ROTATION, .key_count = 2, .times = times, .values = values};
    float out[4];
    wpe_animation_sample_channel(&ch, 0.5f, out);
    const WPE_Quat half = wpe_quat_from_axis_angle(wpe_vec3(0, 1, 0), WPE_PI / 4);
    const float dot = out[0] * half.x + out[1] * half.y + out[2] * half.z + out[3] * half.w;
    WPE_TEST_ASSERT_NEAR(1.0, fabsf(dot), 1e-4);
    WPE_TEST_ASSERT_NEAR(1.0, sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2] + out[3] * out[3]),
                         1e-5);
}

static void test_graphics_sample_cubic_spline(void) {
    /* Hermite from 0 to 1 over [0, 2] with zero tangents: value at the midpoint is exactly 0.5. */
    const float times[2] = {0, 2};
    /* Per key: in-tangent(3), value(3), out-tangent(3). */
    const float values[18] = {0, 0, 0, 0, 0, 0, 0, 0, 0, /**/ 0, 0, 0, 1, 1, 1, 0, 0, 0};
    WPE_AnimationChannel ch = {.path = WPE_ANIM_TRANSLATION,
                               .interpolation = WPE_INTERP_CUBIC_SPLINE,
                               .key_count = 2,
                               .times = times,
                               .values = values};
    float out[4];
    wpe_animation_sample_channel(&ch, 1.0f, out);
    WPE_TEST_ASSERT_NEAR(0.5, out[0], 1e-6);
    wpe_animation_sample_channel(&ch, 0.5f, out); /* s = 0.25: 3s^2 - 2s^3 = 0.15625 */
    WPE_TEST_ASSERT_NEAR(0.15625, out[1], 1e-6);
    wpe_animation_sample_channel(&ch, 2.0f, out);
    WPE_TEST_ASSERT_NEAR(1.0, out[2], 0);

    /* Tangents are scaled by the key interval: out-tangent 1 on key 0 adds h10 * span. */
    const float tangent_values[18] = {0, 0, 0, 0, 0, 0, 1, 0, 0, /**/ 0, 0, 0, 0, 0, 0, 0, 0, 0};
    ch.values = tangent_values;
    wpe_animation_sample_channel(&ch, 1.0f, out); /* s = 0.5: h10 = 0.125, span = 2 */
    WPE_TEST_ASSERT_NEAR(0.25, out[0], 1e-6);
}

/* ---- Crossfades ------------------------------------------------------------------------------------- */

static float quat_alignment(WPE_Quat a, const float b[4]) {
    return fabsf(a.x * b[0] + a.y * b[1] + a.z * b[2] + a.w * b[3]);
}

static void test_graphics_animation_crossfade(void) {
    WPE_TestAssets t = wpe_test_assets_create(WPE_TEST_ASSETS_DIR, 0);
    const WPE_AssetHandle handle = wpe_test_load_model(t.assets, "meshes/RiggedFigure.glb");
    const WPE_Model* model = wpe_asset_model(t.assets, handle);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_Entity root = WPE_ENTITY_NULL;
    WPE_TEST_ASSERT_OK(wpe_model_instantiate(ecs, t.assets, handle,
                                             &(WPE_InstantiateOptions){.animation = 0, .play = true}, &root));
    WPE_Animator* animator = wpe_ecs_get_component(ecs, root, WPE_COMP_ANIMATOR);
    const float duration = model->animations[0].duration;
    WPE_TEST_ASSERT(duration > 1.2f);

    /* A rotation channel whose two sample times below differ, to see the blend. */
    const WPE_AnimationChannel* channel = NULL;
    for (uint32_t c = 0; c < model->animations[0].channel_count && !channel; ++c) {
        const WPE_AnimationChannel* candidate = &model->channels[model->animations[0].first_channel + c];
        float a[4], b[4];
        wpe_animation_sample_channel(candidate, 0.8f, a);
        wpe_animation_sample_channel(candidate, 0.5f, b);
        const WPE_Quat qa = {.x = a[0], .y = a[1], .z = a[2], .w = a[3]};
        if (candidate->path == WPE_ANIM_ROTATION && quat_alignment(qa, b) < 0.999f) channel = candidate;
    }
    WPE_TEST_ASSERT(channel != NULL);
    const WPE_Entity node = animator->node_entities[channel->node];

    /* From 0.3 s into the animation, crossfade over 1 s into the same animation from its start. */
    animator->time = 0.3f;
    WPE_TEST_ASSERT_OK(wpe_animator_play(animator, 0, 1.0f, true));
    WPE_TEST_ASSERT(animator->fade_duration > 0.0f && animator->time == 0.0f);
    WPE_TEST_ASSERT_NEAR(0.3, animator->from_time, 1e-6);

    /* Halfway: the old animation at 0.8 s and the new one at 0.5 s, half each. */
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.5f));
    float from[4], to[4];
    wpe_animation_sample_channel(channel, 0.8f, from);
    wpe_animation_sample_channel(channel, 0.5f, to);
    const WPE_Quat expected =
        wpe_quat_slerp((WPE_Quat){.x = from[0], .y = from[1], .z = from[2], .w = from[3]},
                       (WPE_Quat){.x = to[0], .y = to[1], .z = to[2], .w = to[3]}, 0.5f);
    const WPE_Quat blended = ((WPE_Transform*)wpe_ecs_get_component(ecs, node, WPE_COMP_TRANSFORM))->rotation;
    WPE_TEST_ASSERT_NEAR(1.0, quat_alignment(blended, expected.v), 1e-5);
    WPE_TEST_ASSERT(quat_alignment(blended, to) < 0.9999f); /* Not the new pose alone yet. */

    /* Done: the new animation alone. */
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.6f));
    WPE_TEST_ASSERT_NEAR(0.0, animator->fade_duration, 0);
    wpe_animation_sample_channel(channel, 1.1f, to);
    const WPE_Quat after = ((WPE_Transform*)wpe_ecs_get_component(ecs, node, WPE_COMP_TRANSFORM))->rotation;
    WPE_TEST_ASSERT_NEAR(1.0, quat_alignment(after, to), 1e-5);

    /* A cut (no fade); a paused animation fades out where it stopped. */
    WPE_TEST_ASSERT_OK(wpe_animator_play(animator, 0, 0.0f, false));
    WPE_TEST_ASSERT(animator->fade_duration == 0.0f && animator->time == 0.0f && !animator->loop);
    animator->playing = false;
    animator->time = 0.4f;
    WPE_TEST_ASSERT_OK(wpe_animator_play(animator, 0, 0.5f, true));
    WPE_TEST_ASSERT_NEAR(0.0, animator->from_speed, 0);
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.25f));
    WPE_TEST_ASSERT_NEAR(0.4, animator->from_time, 1e-6);

    /* Arguments, and animations by name. */
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_INVALID_ARG, wpe_animator_play(animator, 99, 0.0f, true));
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_INVALID_ARG, wpe_animator_play(animator, 0, -1.0f, true));
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_NULL_ARG, wpe_animator_play(NULL, 0, 0.0f, true));
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_model_find_animation(model, model->animations[0].name));
    WPE_TEST_ASSERT_EQ_UINT(WPE_MODEL_NONE, wpe_model_find_animation(model, "no such animation"));

    wpe_ecs_destroy(ecs);
    wpe_asset_release(t.assets, handle);
    wpe_test_assets_destroy(&t);
}

/* The channel of `animation` that moves `node` along `path`, or NULL. */
static const WPE_AnimationChannel* find_channel(const WPE_Model* model, uint32_t animation, uint32_t node,
                                                WPE_AnimationPath path) {
    const WPE_Animation* a = &model->animations[animation];
    for (uint32_t c = 0; c < a->channel_count; ++c) {
        const WPE_AnimationChannel* channel = &model->channels[a->first_channel + c];
        if (channel->node == node && channel->path == path) return channel;
    }
    return NULL;
}

static void test_graphics_animation_crossfade_between_clips(void) {
    /* Beowulf: 24 clips, some a single held pose (duration 0). */
    WPE_TestAssets t = wpe_test_assets_create(WPE_TEST_ASSETS_DIR, 0);
    const WPE_AssetHandle handle = wpe_test_load_model(t.assets, "meshes/Beowulf.glb");
    const WPE_Model* model = wpe_asset_model(t.assets, handle);
    WPE_TEST_ASSERT_EQ_UINT(24, model->animation_count);
    const uint32_t run = wpe_model_find_animation(model, "Run");
    const uint32_t idle = wpe_model_find_animation(model, "Idle");
    const uint32_t slash = wpe_model_find_animation(model, "Slash0");
    WPE_TEST_ASSERT(run != WPE_MODEL_NONE && idle != WPE_MODEL_NONE && slash != WPE_MODEL_NONE);
    WPE_TEST_ASSERT_NEAR(0.0, model->animations[idle].duration, 0);
    WPE_TEST_ASSERT(model->animations[run].duration > 0.5f);

    WPE_Ecs* ecs = make_world(t.assets);
    WPE_Entity root = WPE_ENTITY_NULL;
    WPE_TEST_ASSERT_OK(wpe_model_instantiate(
        ecs, t.assets, handle, &(WPE_InstantiateOptions){.animation = run, .play = true}, &root));
    WPE_Animator* animator = wpe_ecs_get_component(ecs, root, WPE_COMP_ANIMATOR);

    /* A node both clips rotate, posed differently by them. */
    const WPE_AnimationChannel* run_channel = NULL;
    const WPE_AnimationChannel* idle_channel = NULL;
    for (uint32_t node = 0; node < model->node_count && !run_channel; ++node) {
        const WPE_AnimationChannel* a = find_channel(model, run, node, WPE_ANIM_ROTATION);
        const WPE_AnimationChannel* b = find_channel(model, idle, node, WPE_ANIM_ROTATION);
        if (!a || !b) continue;
        float va[4], vb[4];
        wpe_animation_sample_channel(a, 0.4f, va);
        wpe_animation_sample_channel(b, 0.0f, vb);
        if (quat_alignment((WPE_Quat){.x = va[0], .y = va[1], .z = va[2], .w = va[3]}, vb) < 0.999f) {
            run_channel = a;
            idle_channel = b;
        }
    }
    WPE_TEST_ASSERT(run_channel != NULL);
    const WPE_Entity node = animator->node_entities[run_channel->node];
    const WPE_Transform* transform = wpe_ecs_get_component(ecs, node, WPE_COMP_TRANSFORM);

    /* Running 0.2 s, then a 0.4 s fade into the held Idle pose: at 0.2 s into it, half of each. */
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.2f));
    WPE_TEST_ASSERT_OK(wpe_animator_play(animator, idle, 0.4f, true));
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.2f));
    float from[4], to[4];
    wpe_animation_sample_channel(run_channel, 0.4f, from);
    wpe_animation_sample_channel(idle_channel, 0.0f, to);
    const WPE_Quat half = wpe_quat_slerp((WPE_Quat){.x = from[0], .y = from[1], .z = from[2], .w = from[3]},
                                         (WPE_Quat){.x = to[0], .y = to[1], .z = to[2], .w = to[3]}, 0.5f);
    WPE_TEST_ASSERT_NEAR(1.0, quat_alignment(transform->rotation, half.v), 1e-4);

    /* After it, the held pose: time stays 0 and it keeps "playing". */
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.3f));
    WPE_TEST_ASSERT_NEAR(0.0, animator->fade_duration, 0);
    WPE_TEST_ASSERT_NEAR(0.0, animator->time, 0);
    WPE_TEST_ASSERT(animator->playing);
    WPE_TEST_ASSERT_NEAR(1.0, quat_alignment(transform->rotation, to), 1e-5);

    /* A one-shot slash ends on its last frame and stops. */
    WPE_TEST_ASSERT_OK(wpe_animator_play(animator, slash, 0.1f, false));
    const float length = model->animations[slash].duration;
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, length * 0.5f));
    WPE_TEST_ASSERT(animator->playing);
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, length));
    WPE_TEST_ASSERT(!animator->playing);
    WPE_TEST_ASSERT_NEAR(length, animator->time, 0);

    wpe_ecs_destroy(ecs);
    wpe_asset_release(t.assets, handle);
    wpe_test_assets_destroy(&t);
}

/* `node`'s rotation in clip `animation` at `time`, as a quaternion. */
static WPE_Quat clip_rotation(const WPE_Model* model, uint32_t animation, uint32_t node, float time) {
    const WPE_AnimationChannel* channel = find_channel(model, animation, node, WPE_ANIM_ROTATION);
    if (!channel) return wpe_quat_identity(); /* The checks comparing clips then fail. */
    float v[4];
    wpe_animation_sample_channel(channel, time, v);
    return (WPE_Quat){.x = v[0], .y = v[1], .z = v[2], .w = v[3]};
}

static void test_graphics_animation_layer(void) {
    /* Beowulf running, with the held IdleFire pose layered over the chest and everything below it. */
    WPE_TestAssets t = wpe_test_assets_create(WPE_TEST_ASSETS_DIR, 0);
    const WPE_AssetHandle handle = wpe_test_load_model(t.assets, "meshes/Beowulf.glb");
    const WPE_Model* model = wpe_asset_model(t.assets, handle);
    const uint32_t run = wpe_model_find_animation(model, "Run");
    const uint32_t fire = wpe_model_find_animation(model, "IdleFire");
    const uint32_t chest = wpe_model_find_node(model, "chest");
    const uint32_t arm = wpe_model_find_node(model, "right_arm"); /* Below the chest. */
    const uint32_t leg = wpe_model_find_node(model, "left_leg");  /* Beside it, under the waist. */
    WPE_TEST_ASSERT(run != WPE_MODEL_NONE && fire != WPE_MODEL_NONE);
    WPE_TEST_ASSERT(chest != WPE_MODEL_NONE && arm != WPE_MODEL_NONE && leg != WPE_MODEL_NONE);
    WPE_TEST_ASSERT_EQ_UINT(WPE_MODEL_NONE, wpe_model_find_node(model, "no such bone"));

    WPE_Ecs* ecs = make_world(t.assets);
    WPE_Entity root = WPE_ENTITY_NULL;
    WPE_TEST_ASSERT_OK(wpe_model_instantiate(
        ecs, t.assets, handle, &(WPE_InstantiateOptions){.animation = run, .play = true}, &root));
    WPE_Animator* animator = wpe_ecs_get_component(ecs, root, WPE_COMP_ANIMATOR);
    const WPE_Transform* arm_t = wpe_ecs_get_component(ecs, animator->node_entities[arm], WPE_COMP_TRANSFORM);
    const WPE_Transform* leg_t = wpe_ecs_get_component(ecs, animator->node_entities[leg], WPE_COMP_TRANSFORM);
    const WPE_Quat aim = clip_rotation(model, fire, arm, 0.0f);
    /* Both nodes are posed differently by the two clips, so the checks below can tell them apart. */
    WPE_TEST_ASSERT(quat_alignment(clip_rotation(model, run, arm, 0.3f), aim.v) < 0.999f);
    WPE_TEST_ASSERT(
        quat_alignment(clip_rotation(model, run, leg, 0.3f), clip_rotation(model, fire, leg, 0).v) < 0.999f);

    /* Fading in over 0.4 s: 0.2 s in, the arm is halfway between the run and the aim; the leg runs. */
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.1f));
    WPE_TEST_ASSERT_OK(wpe_animator_play_layer(animator, fire, chest, 0.4f, false));
    WPE_TEST_ASSERT(animator->layer_active && animator->layer_weight == 0.0f);
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.2f));
    /* (Run is 0.67 s long and loops: the run's poses are sampled at the animator's time.) */
    const WPE_Quat half = wpe_quat_slerp(clip_rotation(model, run, arm, animator->time), aim, 0.5f);
    WPE_TEST_ASSERT_NEAR(1.0, quat_alignment(arm_t->rotation, half.v), 1e-4);
    WPE_TEST_ASSERT_NEAR(
        1.0, quat_alignment(leg_t->rotation, clip_rotation(model, run, leg, animator->time).v), 1e-5);

    /* Faded in: the aim alone above the waist (a held pose lasts 0 s and, like a base one, keeps playing). */
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.3f));
    WPE_TEST_ASSERT_NEAR(1.0, animator->layer_weight, 0);
    WPE_TEST_ASSERT(animator->layer_playing && animator->layer_active);
    WPE_TEST_ASSERT_NEAR(1.0, quat_alignment(arm_t->rotation, aim.v), 1e-5);
    WPE_TEST_ASSERT_NEAR(
        1.0, quat_alignment(leg_t->rotation, clip_rotation(model, run, leg, animator->time).v), 1e-5);

    /* The base paused (a held landing pose): the layer is still applied over it. */
    animator->playing = false;
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.1f));
    WPE_TEST_ASSERT_NEAR(1.0, quat_alignment(arm_t->rotation, aim.v), 1e-5);
    animator->playing = true;

    /* Fading out over 0.2 s: halfway after 0.1 s, then off and the arm runs again. */
    WPE_TEST_ASSERT_OK(wpe_animator_stop_layer(animator, 0.2f));
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.1f));
    WPE_TEST_ASSERT(animator->layer_stopping);
    WPE_TEST_ASSERT_NEAR(0.5, animator->layer_weight, 1e-5);
    const WPE_Quat out = wpe_quat_slerp(clip_rotation(model, run, arm, animator->time), aim, 0.5f);
    WPE_TEST_ASSERT_NEAR(1.0, quat_alignment(arm_t->rotation, out.v), 1e-4);
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.15f));
    WPE_TEST_ASSERT(!animator->layer_active);
    WPE_TEST_ASSERT_NEAR(
        1.0, quat_alignment(arm_t->rotation, clip_rotation(model, run, arm, animator->time).v), 1e-5);

    /* No fade: on at once; a re-fire while on keeps the weight; stopping without a fade is immediate. */
    WPE_TEST_ASSERT_OK(wpe_animator_play_layer(animator, fire, chest, 0.0f, true));
    WPE_TEST_ASSERT_NEAR(1.0, animator->layer_weight, 0);
    WPE_TEST_ASSERT_OK(wpe_animator_play_layer(animator, fire, chest, 0.5f, true));
    WPE_TEST_ASSERT_NEAR(1.0, animator->layer_weight, 0);
    WPE_TEST_ASSERT_OK(wpe_animator_stop_layer(animator, 0.0f));
    WPE_TEST_ASSERT(!animator->layer_active);
    WPE_TEST_ASSERT_OK(wpe_animator_stop_layer(animator, 0.3f)); /* Without a layer: nothing. */
    WPE_TEST_ASSERT(!animator->layer_active && !animator->layer_stopping);

    /* A one-shot layer stops playing at its end and holds its last pose until stopped. */
    const uint32_t slash = wpe_model_find_animation(model, "Slash0");
    const float length = model->animations[slash].duration;
    WPE_TEST_ASSERT(length > 0.0f);
    WPE_TEST_ASSERT_OK(wpe_animator_play_layer(animator, slash, chest, 0.0f, false));
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, length + 0.1f));
    WPE_TEST_ASSERT(animator->layer_active && !animator->layer_playing);
    WPE_TEST_ASSERT_NEAR(length, animator->layer_time, 0);
    WPE_TEST_ASSERT_OK(wpe_animator_stop_layer(animator, 0.0f));
    WPE_TEST_ASSERT(!animator->layer_active && !animator->layer_stopping);

    /* Arguments. */
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_INVALID_ARG,
                           wpe_animator_play_layer(animator, 99, chest, 0, true));
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_INVALID_ARG,
                           wpe_animator_play_layer(animator, fire, 999, 0, true));
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_INVALID_ARG,
                           wpe_animator_play_layer(animator, fire, chest, -1, true));
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_INVALID_ARG, wpe_animator_stop_layer(animator, -1.0f));
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_NULL_ARG, wpe_animator_stop_layer(NULL, 0.0f));

    wpe_ecs_destroy(ecs);
    wpe_asset_release(t.assets, handle);
    wpe_test_assets_destroy(&t);
}

/* Two empty nodes, "a" at the origin and "b" at (0, 1, 0), and two clips: "move" holds b at x = 5, "still"
 * keys only a (as exporters write clips: only the nodes they move). Written beside the test as a .gltf. */
static WPE_Model* load_partial_clips_model(void) {
    const float data[14] = {0, 1, /* times */ 5, 1, 0, 5, 1, 0, /* move: b */ 0, 0, 0, 0,
                            0, 0 /* still: a */};
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const unsigned char* bytes = (const unsigned char*)data;
    const size_t size = sizeof data;
    char base64[80] = {0};
    for (size_t i = 0, o = 0; i < size; i += 3) { /* 56 bytes: the last group has two. */
        const uint32_t b1 = bytes[i + 1], b2 = i + 2 < size ? bytes[i + 2] : 0;
        const uint32_t triple = ((uint32_t)bytes[i] << 16) | (b1 << 8) | b2;
        base64[o++] = alphabet[(triple >> 18) & 63];
        base64[o++] = alphabet[(triple >> 12) & 63];
        base64[o++] = alphabet[(triple >> 6) & 63];
        base64[o++] = i + 2 < size ? alphabet[triple & 63] : '=';
    }
    char json[2048];
    snprintf(json, sizeof json,
             "{\"asset\":{\"version\":\"2.0\"},"
             "\"buffers\":[{\"byteLength\":56,\"uri\":\"data:application/octet-stream;base64,%s\"}],"
             "\"bufferViews\":[{\"buffer\":0,\"byteLength\":56}],"
             "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":2,\"type\":\"SCALAR\","
             "\"min\":[0],\"max\":[1]},"
             "{\"bufferView\":0,\"byteOffset\":8,\"componentType\":5126,\"count\":2,\"type\":\"VEC3\"},"
             "{\"bufferView\":0,\"byteOffset\":32,\"componentType\":5126,\"count\":2,\"type\":\"VEC3\"}],"
             "\"nodes\":[{\"name\":\"a\"},{\"name\":\"b\",\"translation\":[0,1,0]}],"
             "\"scenes\":[{\"nodes\":[0,1]}],\"scene\":0,"
             "\"animations\":["
             "{\"name\":\"move\",\"samplers\":[{\"input\":0,\"output\":1}],"
             "\"channels\":[{\"sampler\":0,\"target\":{\"node\":1,\"path\":\"translation\"}}]},"
             "{\"name\":\"still\",\"samplers\":[{\"input\":0,\"output\":2}],"
             "\"channels\":[{\"sampler\":0,\"target\":{\"node\":0,\"path\":\"translation\"}}]}]}",
             base64);
    FILE* f = fopen("partial_clips.gltf", "wb");
    WPE_TEST_ASSERT(f != NULL);
    WPE_TEST_ASSERT_EQ_UINT(strlen(json), fwrite(json, 1, strlen(json), f));
    WPE_TEST_ASSERT(fclose(f) == 0);
    WPE_Model* model = NULL;
    WPE_TEST_ASSERT_OK(wpe_model_load("partial_clips.gltf", NULL, &model));
    remove("partial_clips.gltf");
    return model;
}

static void test_graphics_animation_unkeyed_nodes_rest(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    const WPE_AssetHandle handle = wpe_test_add_model(t.assets, "partial_clips", load_partial_clips_model());
    const WPE_Model* model = wpe_asset_model(t.assets, handle);
    const uint32_t move = wpe_model_find_animation(model, "move");
    const uint32_t still = wpe_model_find_animation(model, "still");
    WPE_TEST_ASSERT(move != WPE_MODEL_NONE && still != WPE_MODEL_NONE);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_Entity root = WPE_ENTITY_NULL;
    WPE_TEST_ASSERT_OK(wpe_model_instantiate(
        ecs, t.assets, handle, &(WPE_InstantiateOptions){.animation = move, .play = true}, &root));
    WPE_Animator* animator = wpe_ecs_get_component(ecs, root, WPE_COMP_ANIMATOR);
    const WPE_Transform* b = wpe_ecs_get_component(ecs, animator->node_entities[1], WPE_COMP_TRANSFORM);

    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.1f));
    WPE_TEST_ASSERT_NEAR(5.0, b->position.x, 1e-6);

    /* A cut to a clip that doesn't key b: b is back at rest, not where "move" left it. */
    WPE_TEST_ASSERT_OK(wpe_animator_play(animator, still, 0.0f, true));
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.1f));
    WPE_TEST_ASSERT_NEAR(0.0, b->position.x, 1e-6);
    WPE_TEST_ASSERT_NEAR(1.0, b->position.y, 1e-6);

    /* Fading in a clip that keys b: halfway, half from rest. */
    WPE_TEST_ASSERT_OK(wpe_animator_play(animator, move, 0.5f, true));
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.25f));
    WPE_TEST_ASSERT_NEAR(2.5, b->position.x, 1e-5);
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.5f));
    WPE_TEST_ASSERT_NEAR(5.0, b->position.x, 1e-6);

    /* Fading out to one that doesn't: halfway back toward rest, then at rest once the fade ends. */
    WPE_TEST_ASSERT_OK(wpe_animator_play(animator, still, 0.5f, true));
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.25f));
    WPE_TEST_ASSERT_NEAR(2.5, b->position.x, 1e-5);
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.5f));
    WPE_TEST_ASSERT_NEAR(0.0, b->position.x, 1e-6);

    /* A fade cut short by another: what the dropped clip moved doesn't stay half-posed. */
    WPE_TEST_ASSERT_OK(wpe_animator_play(animator, move, 0.5f, true));
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.25f));
    WPE_TEST_ASSERT_OK(wpe_animator_play(animator, still, 0.0f, true));
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.1f));
    WPE_TEST_ASSERT_NEAR(0.0, b->position.x, 1e-6);

    wpe_ecs_destroy(ecs);
    wpe_asset_release(t.assets, handle);
    wpe_test_assets_destroy(&t);
}

/* ---- Animation state machines ------------------------------------------------------------------------ */

static void anim_step(WPE_Ecs* ecs, float dt) {
    wpe_anim_states_update(ecs, dt);
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, dt));
    wpe_anim_states_scan(ecs);
}

/* How many notices of a kind (and, for events, name) are queued; clears the queue when `drain`. */
static uint32_t anim_notices(WPE_AnimStates* st, WPE_AnimNoticeKind kind, const char* name, bool drain) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < st->queue_count; ++i) {
        if (st->queue[i].kind != kind) continue;
        const char* what = kind == WPE_ANIM_NOTICE_EVENT ? st->graph->events[st->queue[i].index].name
                                                         : st->graph->states[st->queue[i].index].name;
        n += !name || strcmp(what, name) == 0;
    }
    if (drain) st->queue_count = 0;
    return n;
}

static float anim_progress(const WPE_Animator* animator) {
    return animator->time / animator->model->animations[animator->animation].duration;
}

static void test_graphics_anim_states(void) {
    WPE_TestAssets t = wpe_test_assets_create(WPE_TEST_ASSETS_DIR, 0);
    const WPE_AssetHandle handle = wpe_test_load_model(t.assets, "meshes/Beowulf.glb");
    const WPE_Model* model = wpe_asset_model(t.assets, handle);
    const uint32_t idle = wpe_model_find_animation(model, "Idle"),
                   run = wpe_model_find_animation(model, "Run");
    const uint32_t slash0 = wpe_model_find_animation(model, "Slash0");
    const uint32_t slash1 = wpe_model_find_animation(model, "Slash1");
    const float length0 = model->animations[slash0].duration;
    WPE_TEST_ASSERT(length0 > 0.5f && model->animations[slash1].duration > 0.1f);

    /* Idle <-> Run by speed (the run's rate follows it), any -> Slash0 on attack while armed, Slash0 ->
     * Slash1 on attack late in the swing (the combo), both back to Idle at their ends. Slash0 has events. */
    const WPE_AnimParam params[] = {{.name = "speed", .type = WPE_ANIM_PARAM_NUMBER},
                                    {.name = "attack", .type = WPE_ANIM_PARAM_TRIGGER},
                                    {.name = "armed", .type = WPE_ANIM_PARAM_BOOL}};
    const WPE_AnimEvent events[] = {{.name = "hit", .time = length0 * 0.4f}, {.name = "start", .time = 0.0f}};
    const WPE_AnimState states[] = {
        {.name = "Idle", .animation = idle, .loop = true, .speed = 1, .speed_param = WPE_ANIM_ANY},
        {.name = "Run", .animation = run, .loop = true, .speed = 0.5f, .speed_param = 0},
        {.name = "Slash0",
         .animation = slash0,
         .speed = 1,
         .speed_param = WPE_ANIM_ANY,
         .first_event = 0,
         .event_count = 2},
        {.name = "Slash1", .animation = slash1, .speed = 1, .speed_param = WPE_ANIM_ANY}};
    const WPE_AnimCondition conditions[] = {{.param = 1, .compare = WPE_ANIM_IS_SET},
                                            {.param = 0, .compare = WPE_ANIM_GREATER, .value = 0.5f},
                                            {.param = 0, .compare = WPE_ANIM_LESS_EQUAL, .value = 0.5f},
                                            {.param = 1, .compare = WPE_ANIM_IS_SET},
                                            {.param = 2, .compare = WPE_ANIM_IS_SET}};
#define T(f, t_, e, ws, c0, cn)                                                                              \
    {                                                                                                        \
        .from = (f), .to = (t_), .fade = 0.1f, .exit = (e), .window_start = (ws), .window_end = 1.0f,        \
        .first_condition = (c0), .condition_count = (cn)                                                     \
    }
    const WPE_AnimTransition transitions[] = {
        T(2, 3, -1.0f, 0.3f, 0, 1), T(2, 0, 1.0f, 0.0f, 0, 0),  T(3, 0, 1.0f, 0.0f, 0, 0),
        T(0, 1, -1.0f, 0.0f, 1, 1), T(1, 0, -1.0f, 0.0f, 2, 1), T(WPE_ANIM_ANY, 2, -1.0f, 0.0f, 3, 2)};
#undef T
    WPE_AnimGraph* graph = NULL;
    WPE_TEST_ASSERT_OK(wpe_anim_graph_create(&(WPE_AnimGraphDesc){.params = params,
                                                                  .param_count = 3,
                                                                  .states = states,
                                                                  .state_count = 4,
                                                                  .transitions = transitions,
                                                                  .transition_count = 6,
                                                                  .conditions = conditions,
                                                                  .condition_count = 5,
                                                                  .events = events,
                                                                  .event_count = 2,
                                                                  .trigger_buffer = 0.2f},
                                             &graph));
    WPE_TEST_ASSERT_EQ_STR("start", graph->events[0].name); /* Sorted by time. */

    WPE_Ecs* ecs = make_world(t.assets);
    WPE_Entity root = WPE_ENTITY_NULL;
    WPE_TEST_ASSERT_OK(wpe_model_instantiate(
        ecs, t.assets, handle, &(WPE_InstantiateOptions){.animation = run, .play = false}, &root));
    WPE_TEST_ASSERT_OK(
        wpe_ecs_add_component(ecs, root, WPE_COMP_ANIM_STATES, &(WPE_AnimStates){.graph = graph}, NULL));
    wpe_anim_graph_destroy(graph); /* The component has its own copy. */
    WPE_AnimStates* st = wpe_ecs_get_component(ecs, root, WPE_COMP_ANIM_STATES);
    WPE_Animator* animator = wpe_ecs_get_component(ecs, root, WPE_COMP_ANIMATOR);
    const float dt = 1.0f / 30.0f;

    /* The first update enters the start state. */
    anim_step(ecs, dt);
    WPE_TEST_ASSERT_EQ_UINT(0, st->state);
    WPE_TEST_ASSERT_EQ_UINT(idle, animator->animation);
    WPE_TEST_ASSERT_EQ_UINT(1, anim_notices(st, WPE_ANIM_NOTICE_STATE, "Idle", true));

    /* Speed: Idle -> Run, played at half the speed parameter. */
    WPE_TEST_ASSERT(wpe_anim_states_set(st, "speed", 2.0f));
    anim_step(ecs, dt);
    WPE_TEST_ASSERT_EQ_UINT(run, animator->animation);
    WPE_TEST_ASSERT_NEAR(1.0, animator->speed, 1e-6);
    WPE_TEST_ASSERT(wpe_anim_states_set(st, "speed", 3.0f));
    anim_step(ecs, dt);
    WPE_TEST_ASSERT_NEAR(1.5, animator->speed, 1e-6);

    /* An attack while unarmed lapses after the buffer time. */
    WPE_TEST_ASSERT(wpe_anim_states_trigger(st, "attack"));
    for (int i = 0; i < 7; ++i)
        anim_step(ecs, dt);
    WPE_TEST_ASSERT_EQ_UINT(1, st->state);
    WPE_TEST_ASSERT_NEAR(0.0, st->values[1], 0);

    /* Armed, it slashes from any state; the trigger is used up; "start" fires at once, "hit" once. */
    WPE_TEST_ASSERT(wpe_anim_states_set(st, "armed", 5.0f)); /* Bools are 0 or 1. */
    WPE_TEST_ASSERT_NEAR(1.0, st->values[2], 0);
    WPE_TEST_ASSERT(wpe_anim_states_trigger(st, "attack"));
    anim_step(ecs, dt);
    WPE_TEST_ASSERT_EQ_UINT(slash0, animator->animation);
    WPE_TEST_ASSERT_NEAR(0.0, st->values[1], 0);
    WPE_TEST_ASSERT_EQ_UINT(1, anim_notices(st, WPE_ANIM_NOTICE_STATE, "Slash0", false));
    WPE_TEST_ASSERT_EQ_UINT(1, anim_notices(st, WPE_ANIM_NOTICE_EVENT, "start", true));
    uint32_t hits = 0;
    /* Up to 0.1 s before the combo window opens (at 30% of the swing). */
    while (anim_progress(animator) < 0.3f - 0.1f / length0) {
        anim_step(ecs, dt);
        hits += anim_notices(st, WPE_ANIM_NOTICE_EVENT, "hit", true);
    }
    /* Pressed a little early, the attack waits in the buffer and fires as the window opens. */
    WPE_TEST_ASSERT(wpe_anim_states_trigger(st, "attack"));
    while (st->state == 2) {
        WPE_TEST_ASSERT(st->values[1] > 0.0f); /* Still buffered. */
        WPE_TEST_ASSERT(anim_progress(animator) < 0.3f + dt / length0);
        anim_step(ecs, dt);
        hits += anim_notices(st, WPE_ANIM_NOTICE_EVENT, "hit", false);
    }
    WPE_TEST_ASSERT_EQ_UINT(3, st->state);
    WPE_TEST_ASSERT_EQ_UINT(slash1, animator->animation);
    WPE_TEST_ASSERT_EQ_UINT(0, hits); /* The combo left Slash0 before its hit (at 40%). */

    /* At its end, back to Idle (speed 0 now, so it stays). */
    WPE_TEST_ASSERT(wpe_anim_states_set(st, "speed", 0.0f));
    for (int i = 0; i < 60 && st->state == 3; ++i)
        anim_step(ecs, dt);
    WPE_TEST_ASSERT_EQ_UINT(0, st->state);
    WPE_TEST_ASSERT_EQ_UINT(idle, animator->animation);

    /* Slash0 again, played through this time: "hit" fires exactly once. */
    WPE_TEST_ASSERT(wpe_anim_states_trigger(st, "attack"));
    st->queue_count = 0;
    hits = 0;
    for (int i = 0; i < 60 && (i == 0 || st->state == 2); ++i) {
        anim_step(ecs, dt);
        hits += anim_notices(st, WPE_ANIM_NOTICE_EVENT, "hit", true);
    }
    WPE_TEST_ASSERT_EQ_UINT(1, hits);
    WPE_TEST_ASSERT_EQ_UINT(0, st->state);

    /* Entering a state by name; what the setters refuse. */
    WPE_TEST_ASSERT(wpe_anim_states_enter(ecs, root, "Run", 0.2f));
    WPE_TEST_ASSERT_EQ_UINT(run, animator->animation);
    WPE_TEST_ASSERT(!wpe_anim_states_enter(ecs, root, "Fly", 0.2f));
    WPE_TEST_ASSERT(!wpe_anim_states_set(st, "attack", 1.0f) && !wpe_anim_states_set(st, "nope", 1.0f));
    WPE_TEST_ASSERT(!wpe_anim_states_trigger(st, "speed") && !wpe_anim_states_set(st, "speed", NAN));

    /* A copied component owns its own graph (both free theirs). */
    WPE_AnimStates copy = *st;
    const WPE_Entity other = wpe_ecs_spawn(ecs);
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, other, WPE_COMP_ANIM_STATES, &copy, NULL));
    WPE_TEST_ASSERT(((WPE_AnimStates*)wpe_ecs_get_component(ecs, other, WPE_COMP_ANIM_STATES))->graph !=
                    st->graph);

    /* Broken descriptions are refused. */
    wpe_log_set_stderr_enabled(false);
    WPE_AnimGraph* bad = NULL;
    WPE_TEST_ASSERT_EQ_INT(
        WPE_RESULT_ERROR_INVALID_ARG,
        wpe_anim_graph_create(&(WPE_AnimGraphDesc){.states = states, .state_count = 4, .start = 4}, &bad));
    WPE_TEST_ASSERT_EQ_INT(
        WPE_RESULT_ERROR_INVALID_ARG,
        wpe_anim_graph_create(&(WPE_AnimGraphDesc){.states = states, .state_count = 2}, &bad));
    wpe_log_set_stderr_enabled(true);
    WPE_TEST_ASSERT(bad == NULL);

    wpe_ecs_destroy(ecs);
    wpe_asset_release(t.assets, handle);
    wpe_test_assets_destroy(&t);
}

/* ---- Instantiation and animation playback --------------------------------------------------------- */

static void test_graphics_instantiate_rigged_figure(void) {
    WPE_TestAssets t = wpe_test_assets_create(WPE_TEST_ASSETS_DIR, 0);
    const WPE_AssetHandle handle = wpe_test_load_model(t.assets, "meshes/RiggedFigure.glb");
    const WPE_Model* model = wpe_asset_model(t.assets, handle);
    WPE_Ecs* ecs = make_world(t.assets);

    WPE_Entity root = WPE_ENTITY_NULL;
    WPE_TEST_ASSERT_OK(wpe_model_instantiate(ecs, t.assets, handle,
                                             &(WPE_InstantiateOptions){.animation = 0, .play = true}, &root));
    WPE_TEST_ASSERT_EQ_UINT(model->node_count + 1, wpe_ecs_entity_count(ecs));
    /* The caller's reference plus one per mesh renderer and one for the animator. */
    WPE_TEST_ASSERT_EQ_UINT(3, wpe_asset_ref_count(t.assets, handle));
    WPE_TEST_ASSERT_EQ_STR("model", wpe_scene_get_name(ecs, root));

    WPE_EcsPoolView meshes;
    WPE_TEST_ASSERT_OK(wpe_ecs_pool_view(ecs, WPE_COMP_MESH, &meshes));
    WPE_TEST_ASSERT_EQ_UINT(1, meshes.count);
    const WPE_MeshRenderer* mesh = meshes.data;
    WPE_TEST_ASSERT_EQ_UINT(0, mesh->skin);
    WPE_TEST_ASSERT_EQ_UINT(19, mesh->joint_count);
    for (uint32_t j = 0; j < mesh->joint_count; ++j)
        WPE_TEST_ASSERT(wpe_ecs_is_alive(ecs, mesh->joints[j]));

    /* Every node entity sits under the root. */
    WPE_EcsIter it = wpe_ecs_query(ecs, (WPE_EcsQuery){.all = WPE_ECS_MASK(WPE_COMP_TRANSFORM)});
    while (wpe_ecs_iter_next(&it)) {
        if (it.entity != root) WPE_TEST_ASSERT(wpe_scene_is_ancestor(ecs, root, it.entity));
    }

    /* Playback moves the joints; looping wraps the time. */
    const WPE_Entity joint = mesh->joints[5];
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.0f));
    const WPE_Quat before = ((WPE_Transform*)wpe_ecs_get_component(ecs, joint, WPE_COMP_TRANSFORM))->rotation;
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, 0.4f));
    const WPE_Quat after = ((WPE_Transform*)wpe_ecs_get_component(ecs, joint, WPE_COMP_TRANSFORM))->rotation;
    WPE_TEST_ASSERT(fabsf(before.x - after.x) + fabsf(before.y - after.y) + fabsf(before.z - after.z) >
                    1e-4f);
    WPE_Animator* animator = wpe_ecs_get_component(ecs, root, WPE_COMP_ANIMATOR);
    const float duration = model->animations[0].duration;
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, duration * 2.5f));
    WPE_TEST_ASSERT(animator->time >= 0.0f && animator->time < duration);
    WPE_TEST_ASSERT(animator->playing);

    /* Non-looping playback clamps at the end and stops; backwards stops at zero. */
    animator->loop = false;
    animator->time = 0.0f;
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, duration + 1.0f));
    WPE_TEST_ASSERT_NEAR(duration, animator->time, 0);
    WPE_TEST_ASSERT(!animator->playing);
    animator->playing = true;
    animator->speed = -1.0f;
    WPE_TEST_ASSERT_OK(wpe_animation_update(ecs, duration * 3.0f));
    WPE_TEST_ASSERT_NEAR(0.0, animator->time, 0);
    WPE_TEST_ASSERT(!animator->playing);

    /* Destroying the instance releases joint/node arrays and model references through the hooks. */
    WPE_TEST_ASSERT_OK(wpe_scene_destroy_recursive(ecs, root));
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_ecs_entity_count(ecs));
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_asset_ref_count(t.assets, handle));
    wpe_ecs_destroy(ecs);
    wpe_asset_release(t.assets, handle);
    WPE_TEST_ASSERT(!wpe_asset_is_valid(t.assets, handle)); /* The last reference frees the model. */
    wpe_test_assets_destroy(&t);
}

static void test_graphics_instantiate_validates_and_cleans_up(void) {
    WPE_TestAssets t = wpe_test_assets_create(WPE_TEST_ASSETS_DIR, 0);
    const WPE_AssetHandle handle = wpe_test_load_model(t.assets, "meshes/RiggedFigure.glb");
    const WPE_Model* model = wpe_asset_model(t.assets, handle);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_Entity root = WPE_ENTITY_NULL;
    wpe_log_set_stderr_enabled(false);
    WPE_TEST_ASSERT_EQ_INT(
        WPE_RESULT_ERROR_INVALID_ARG,
        wpe_model_instantiate(ecs, t.assets, handle, &(WPE_InstantiateOptions){.animation = 7}, &root));
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_INVALID_ARG,
                           wpe_model_instantiate(ecs, t.assets, WPE_ASSET_NONE, NULL, &root));
    wpe_log_set_stderr_enabled(true);
    WPE_TEST_ASSERT(root == WPE_ENTITY_NULL);
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_ecs_entity_count(ecs));
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_asset_ref_count(t.assets, handle)); /* Failed attempts hold nothing. */
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_NULL_ARG, wpe_model_instantiate(ecs, NULL, handle, NULL, &root));

    /* Instances are independent; destroying the world with live instances releases everything, and
     * the caller may drop its reference while instances still use the model. */
    WPE_TEST_ASSERT_OK(wpe_model_instantiate(ecs, t.assets, handle, NULL, &root));
    WPE_TEST_ASSERT_OK(
        wpe_model_instantiate(ecs, t.assets, handle, &(WPE_InstantiateOptions){.animation = 0}, &root));
    WPE_TEST_ASSERT_EQ_UINT(2 * (model->node_count + 1), wpe_ecs_entity_count(ecs));
    wpe_asset_release(t.assets, handle);
    WPE_TEST_ASSERT(wpe_asset_is_valid(t.assets, handle));
    wpe_ecs_destroy(ecs);
    WPE_TEST_ASSERT(!wpe_asset_is_valid(t.assets, handle));
    wpe_test_assets_destroy(&t);
}

/* ---- Skinning (vertex shader) --------------------------------------------------------------------- */

static void test_graphics_material_vertex_shader_skinning(void) {
    const WPE_Material material = {.workflow = WPE_MATERIAL_UNLIT, .diffuse_factor = {{1, 1, 1, 1}}};
    WPE_Mat4 palette[2] = {wpe_mat4_identity(),
                           wpe_mat4_from_trs(wpe_vec3(10, 0, 0), wpe_quat_identity(), wpe_vec3(1, 1, 1))};
    WPE_MaterialUniforms u = {.mvp = wpe_mat4_identity(),
                              .world = wpe_mat4_identity(),
                              .normal_matrix = wpe_mat4_identity(),
                              .material = &material,
                              .joint_palette = palette,
                              .joint_count = 2};
    WPE_MeshVertex v = {.position = {{1, 2, 3}},
                        .normal = {{0, 1, 0}},
                        .joints = {0, 1, 0, 0},
                        .weights = {0.25f, 0.75f, 0, 0}};
    WPE_Vec4 clip;
    float varyings[WPE_MAX_VARYINGS];
    wpe_shader_material()->vertex(&u, &v, &clip, varyings);
    WPE_TEST_ASSERT_NEAR(1 + 7.5, clip.x, 1e-5); /* 0.25 * 1 + 0.75 * 11 */
    WPE_TEST_ASSERT_NEAR(2.0, clip.y, 1e-6);

    /* Out-of-range joint indices are ignored rather than read out of bounds. */
    v.joints[1] = 9;
    wpe_shader_material()->vertex(&u, &v, &clip, varyings);
    WPE_TEST_ASSERT_NEAR(1.0, clip.x, 1e-6);

    /* Without a palette the vertex is untouched. */
    u.joint_palette = NULL;
    wpe_shader_material()->vertex(&u, &v, &clip, varyings);
    WPE_TEST_ASSERT_NEAR(1.0, clip.x, 1e-6);
    WPE_TEST_ASSERT_NEAR(3.0, clip.z, 1e-6);
}

/* Texture blending (WPE_Material.blend): the vertex alpha mixes the blend texture over the diffuse one, and
 * stops being opacity (a masked material keeps pixels its weight would otherwise cut out). */
static void test_graphics_material_texture_blend(void) {
    const uint32_t red = 0xFFFF0000u, blue = 0xFF0000FFu;
    WPE_Texture* textures[2] = {NULL, NULL};
    WPE_TEST_ASSERT_OK(
        wpe_texture_create(&(WPE_TextureDesc){.width = 1, .height = 1, .texels = &red}, &textures[0]));
    WPE_TEST_ASSERT_OK(
        wpe_texture_create(&(WPE_TextureDesc){.width = 1, .height = 1, .texels = &blue}, &textures[1]));
    const WPE_Model model = {.textures = textures, .texture_count = 2};
    WPE_Material material = {.workflow = WPE_MATERIAL_UNLIT,
                             .diffuse_factor = {{1, 1, 1, 1}},
                             .diffuse_texture = {.texture = 0, .scale = {{1, 1}}},
                             .blend = true,
                             .blend_texture = {.texture = 1, .scale = {{1, 1}}},
                             .alpha_mode = WPE_ALPHA_MASK,
                             .alpha_cutoff = 0.5f};
    const WPE_MaterialUniforms u = {.material = &material, .model = &model, .ambient = {{1, 1, 1}}};
    float varyings[WPE_MAX_VARYINGS] = {0};
    varyings[4] = varyings[5] = varyings[6] = 1.0f; /* (the vertex color: white) */
    float glow = 0.0f;
    const WPE_FragmentInput in = {.front_facing = true, .varyings = varyings, .glow = &glow};
    const float weights[3] = {0.0f, 0.25f, 1.0f};
    for (int k = 0; k < 3; ++k) {
        varyings[7] = weights[k];
        WPE_Vec4 out;
        WPE_TEST_ASSERT(wpe_shader_material()->fragment(&u, &in, &out)); /* (never cut out by its weight) */
        WPE_TEST_ASSERT_NEAR(1.0 - weights[k], out.x, 1e-3);
        WPE_TEST_ASSERT_NEAR(weights[k], out.z, 1e-3);
        WPE_TEST_ASSERT_NEAR(1.0, out.w, 1e-6);
        WPE_TEST_ASSERT(wpe_shader_material_depth(true)->fragment(&u, &in, &out));
    }
    /* Without blending the same alpha is opacity again: below the cutoff, cut out. */
    material.blend = false;
    varyings[7] = 0.25f;
    WPE_Vec4 out;
    WPE_TEST_ASSERT(!wpe_shader_material()->fragment(&u, &in, &out));
    WPE_TEST_ASSERT(!wpe_shader_material_depth(true)->fragment(&u, &in, &out));
    wpe_texture_destroy(textures[0]);
    wpe_texture_destroy(textures[1]);
}

/* Box-mapped UVs (WPE_Material.uv_projection): varyings 0..1 are UV0, 2..3 UV1. */
static void test_graphics_material_projected_uvs(void) {
    WPE_Material material = {.workflow = WPE_MATERIAL_UNLIT,
                             .diffuse_factor = {{1, 1, 1, 1}},
                             .uv_projection = WPE_UV_WORLD,
                             .uv_tile = 2.0f};
    /* A box stretched 4 times along X and moved 10 m to the right. */
    const WPE_Mat4 world = wpe_mat4_from_trs(wpe_vec3(10, 0, 0), wpe_quat_identity(), wpe_vec3(4, 1, 1));
    WPE_MaterialUniforms u = {
        .mvp = world, .world = world, .normal_matrix = wpe_mat4_identity(), .material = &material};
    WPE_MeshVertex v = {.position = {{0.5f, 0.5f, 0.5f}}, .normal = {{0, 0, 1}}, .uv0 = {{0.3f, 0.7f}}};
    WPE_Vec4 clip;
    float out[WPE_MAX_VARYINGS];
    const WPE_ShaderProgram* programs[2] = {wpe_shader_material(), wpe_shader_material_depth(true)};
    for (int k = 0; k < 2; ++k) {
        /* World: the front face takes world X across and -Y down, a repeat every 2 m. */
        material.uv_projection = WPE_UV_WORLD;
        v.position = wpe_vec3(0.5f, 0.5f, 0.5f);
        v.normal = wpe_vec3(0, 0, 1);
        programs[k]->vertex(&u, &v, &clip, out);
        WPE_TEST_ASSERT_NEAR(12.0 / 2.0, out[0], 1e-5);
        WPE_TEST_ASSERT_NEAR(-0.5 / 2.0, out[1], 1e-5);
        WPE_TEST_ASSERT(out[2] == out[0] && out[3] == out[1]); /* Both UV sets. */
        /* The top: X across, Z down; the right side: -Z across. */
        v.normal = wpe_vec3(0, 1, 0);
        programs[k]->vertex(&u, &v, &clip, out);
        WPE_TEST_ASSERT_NEAR(6.0, out[0], 1e-5);
        WPE_TEST_ASSERT_NEAR(0.25, out[1], 1e-5);
        v.normal = wpe_vec3(1, 0, 0);
        programs[k]->vertex(&u, &v, &clip, out);
        WPE_TEST_ASSERT_NEAR(-0.25, out[0], 1e-5);
        WPE_TEST_ASSERT_NEAR(-0.25, out[1], 1e-5);
        /* Object: the scaled position, so moving the box doesn't slide the texture. */
        material.uv_projection = WPE_UV_OBJECT;
        v.normal = wpe_vec3(0, 0, 1);
        programs[k]->vertex(&u, &v, &clip, out);
        WPE_TEST_ASSERT_NEAR(2.0 / 2.0, out[0], 1e-5);
        WPE_TEST_ASSERT_NEAR(-0.25, out[1], 1e-5);
        /* None: the mesh's own coordinates. */
        material.uv_projection = WPE_UV_MESH;
        programs[k]->vertex(&u, &v, &clip, out);
        WPE_TEST_ASSERT_NEAR(0.3, out[0], 1e-6);
        WPE_TEST_ASSERT_NEAR(0.7, out[1], 1e-6);
    }
    /* A turned box: its front face now faces +X in the world, so it is mapped as a side. */
    material.uv_projection = WPE_UV_WORLD;
    u.world = wpe_mat4_from_trs(wpe_vec3(0, 0, 0), wpe_quat_from_axis_angle(wpe_vec3(0, 1, 0), WPE_PI * 0.5f),
                                wpe_vec3(1, 1, 1));
    v.position = wpe_vec3(0.5f, 0.5f, 0.5f); /* At world (0.5, 0.5, -0.5). */
    v.normal = wpe_vec3(0, 0, 1);
    wpe_shader_material()->vertex(&u, &v, &clip, out);
    WPE_TEST_ASSERT_NEAR(0.25, out[0], 1e-5); /* -z / 2 */
    WPE_TEST_ASSERT_NEAR(-0.25, out[1], 1e-5);
}

static void test_graphics_shininess_range(void) {
    WPE_TEST_ASSERT_NEAR(2.0, wpe_material_shininess(0.0f), 1e-4);
    WPE_TEST_ASSERT_NEAR(2048.0, wpe_material_shininess(1.0f), 1e-1);
    WPE_TEST_ASSERT_NEAR(2.0, wpe_material_shininess(-5.0f), 1e-4);
}

/* ---- Scene rendering ------------------------------------------------------------------------------ */

static WPE_Entity spawn_camera(WPE_Ecs* ecs, WPE_Vec3 position, WPE_Quat rotation) {
    const WPE_Entity camera = wpe_ecs_spawn(ecs);
    WPE_Transform t = wpe_transform_identity();
    t.position = position;
    t.rotation = rotation;
    const WPE_Camera c = wpe_camera_default();
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, camera, WPE_COMP_TRANSFORM, &t, NULL));
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, camera, WPE_COMP_CAMERA, &c, NULL));
    return camera;
}

/* ---- Mesh options ---------------------------------------------------------------------------------------
 */

static uint32_t count_color(const WPE_Framebuffer* fb, WPE_Color color);
static const WPE_Framebuffer* render_scene(WPE_Renderer* renderer, WPE_SceneRenderer* sr, WPE_Ecs* ecs,
                                           WPE_Entity camera, WPE_SceneRenderStats* stats);

static WPE_Entity spawn_mesh(WPE_Ecs* ecs, WPE_AssetHandle model, WPE_Vec3 position) {
    const WPE_Entity e = wpe_ecs_spawn(ecs);
    WPE_Transform t = wpe_transform_identity();
    t.position = position;
    const WPE_MeshRenderer mesh = wpe_mesh_renderer_default(model, 0);
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, e, WPE_COMP_TRANSFORM, &t, NULL));
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, e, WPE_COMP_MESH, &mesh, NULL));
    return e;
}

/* The framebuffer pixel showing a world point (the point must be in view). */
static WPE_Color pixel_at(const WPE_Framebuffer* fb, const WPE_Ecs* ecs, WPE_Entity camera, WPE_Vec3 p) {
    WPE_Mat4 view, projection;
    WPE_TEST_ASSERT(
        wpe_scene_camera_matrices(ecs, camera, (float)fb->width / (float)fb->height, &view, &projection));
    const WPE_Mat4 vp = wpe_mat4_mul(&projection, &view);
    const WPE_Vec4 clip = wpe_mat4_mul_vec4(&vp, wpe_vec4(p.x, p.y, p.z, 1.0f));
    const uint32_t x = (uint32_t)((clip.x / clip.w * 0.5f + 0.5f) * (float)fb->width);
    const uint32_t y = (uint32_t)((0.5f - clip.y / clip.w * 0.5f) * (float)fb->height);
    WPE_TEST_ASSERT(x < fb->width && y < fb->height);
    return fb->color[y * fb->width + x];
}

static WPE_MeshRenderer* mesh_of(WPE_Ecs* ecs, WPE_Entity e) {
    return wpe_ecs_get_component(ecs, e, WPE_COMP_MESH);
}

static void test_graphics_mesh_shadow_unlit_and_sides(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    const WPE_Material gray = wpe_material_solid(wpe_vec4(0.8f, 0.8f, 0.8f, 1), 0.0f, 1.0f);
    WPE_Model* plane = NULL;
    WPE_Model* cube = NULL;
    WPE_TEST_ASSERT_OK(wpe_model_create_plane(12.0f, 1, &gray, &plane));
    WPE_TEST_ASSERT_OK(wpe_model_create_box(wpe_vec3(1, 1, 1), &gray, &cube));
    const WPE_AssetHandle plane_asset = wpe_test_add_model(t.assets, "test/plane", plane);
    const WPE_AssetHandle cube_asset = wpe_test_add_model(t.assets, "test/cube", cube);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Entity ground = spawn_mesh(ecs, plane_asset, wpe_vec3(0, 0, 0));
    const WPE_Entity box = spawn_mesh(ecs, cube_asset, wpe_vec3(0, 2, 0));
    /* A sun going down and toward +X: the box's shadow falls about two units right of it. */
    const WPE_Entity sun = wpe_ecs_spawn(ecs);
    WPE_Transform st = wpe_transform_identity();
    const WPE_Quat down = wpe_quat_from_axis_angle(wpe_vec3(1, 0, 0), -WPE_PI * 0.5f);
    st.rotation = wpe_quat_mul(wpe_quat_from_axis_angle(wpe_vec3(0, 0, 1), WPE_PI * 0.25f), down);
    WPE_Light light = wpe_light_default(WPE_LIGHT_DIRECTIONAL);
    light.cast_shadows = true;
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, sun, WPE_COMP_TRANSFORM, &st, NULL));
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, sun, WPE_COMP_LIGHT, &light, NULL));
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 9, 0), down); /* Looking straight down. */

    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 48}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderStats stats;
    const WPE_Vec3 shadowed = wpe_vec3(2, 0, 0), open = wpe_vec3(-2.5f, 0, 0);

    const WPE_Framebuffer* fb = render_scene(renderer, sr, ecs, camera, &stats);
    const WPE_Color lit = pixel_at(fb, ecs, camera, open);
    WPE_TEST_ASSERT(pixel_at(fb, ecs, camera, shadowed) != lit); /* The box's shadow. */
    /* A box that casts no shadow, or a ground that receives none: no shadow there. */
    mesh_of(ecs, box)->cast_shadows = false;
    fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(lit, pixel_at(fb, ecs, camera, shadowed));
    mesh_of(ecs, box)->cast_shadows = true;
    mesh_of(ecs, box)->transparency = 0.5f; /* A faded box (an afterimage) casts none either. */
    fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(lit, pixel_at(fb, ecs, camera, shadowed));
    mesh_of(ecs, box)->transparency = 0.0f;
    mesh_of(ecs, ground)->receive_shadows = false;
    fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(lit, pixel_at(fb, ecs, camera, shadowed));

    /* Unlit: exactly the material's color in the open, still shadowed where the box's shadow falls. */
    mesh_of(ecs, ground)->receive_shadows = true;
    mesh_of(ecs, ground)->unlit = true;
    fb = render_scene(renderer, sr, ecs, camera, &stats);
    const WPE_Color base = wpe_color_from_vec4(wpe_vec4(0.8f, 0.8f, 0.8f, 1));
    WPE_TEST_ASSERT_EQ_UINT(base, pixel_at(fb, ecs, camera, open));
    const WPE_Color dark = pixel_at(fb, ecs, camera, shadowed);
    WPE_TEST_ASSERT(dark != base && (dark & 0xFF) < (base & 0xFF));
    mesh_of(ecs, ground)->receive_shadows = false;
    fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(base, pixel_at(fb, ecs, camera, shadowed));

    /* From below, a single-sided ground is culled; a double-sided one is drawn. */
    ((WPE_Transform*)wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM))->position = wpe_vec3(0, -9, 0);
    ((WPE_Transform*)wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM))->rotation =
        wpe_quat_from_axis_angle(wpe_vec3(1, 0, 0), WPE_PI * 0.5f);
    mesh_of(ecs, box)->visible = false;
    fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(0, count_color(fb, base));
    mesh_of(ecs, ground)->double_sided = true;
    fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT(count_color(fb, base) > 1000);

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_asset_release(t.assets, plane_asset);
    wpe_asset_release(t.assets, cube_asset);
    wpe_test_assets_destroy(&t);
}

/* ---- Billboards ------------------------------------------------------------------------------------- */

static WPE_Mat4 translation(WPE_Vec3 v) {
    return wpe_mat4_from_trs(v, wpe_quat_identity(), wpe_vec3(1, 1, 1));
}

static void assert_vec3(WPE_Vec3 expected, WPE_Vec3 actual) {
    for (int i = 0; i < 3; ++i)
        WPE_TEST_ASSERT_NEAR(expected.v[i], actual.v[i], 1e-5);
}

static void test_graphics_billboard_corners(void) {
    const WPE_Mat4 world = translation(wpe_vec3(1, 2, 0));
    const WPE_Mat4 camera = translation(wpe_vec3(1, 2, 5)); /* Looking down -Z at it. */
    WPE_Billboard b = wpe_billboard_default();
    WPE_Vec3 c[4], n;
    /* Screen-aligned, centered: counter-clockwise from the bottom-left, facing the camera. */
    WPE_TEST_ASSERT(wpe_billboard_corners(&b, &world, &camera, c, &n));
    assert_vec3(wpe_vec3(0.5f, 1.5f, 0), c[0]);
    assert_vec3(wpe_vec3(1.5f, 1.5f, 0), c[1]);
    assert_vec3(wpe_vec3(1.5f, 2.5f, 0), c[2]);
    assert_vec3(wpe_vec3(0.5f, 2.5f, 0), c[3]);
    assert_vec3(wpe_vec3(0, 0, 1), n);
    /* The pivot is the point at the entity: (0.5, 0) stands the quad on it. Size scales with the entity. */
    b.pivot = (WPE_Vec2){.x = 0.5f, .y = 0.0f};
    b.size = (WPE_Vec2){.x = 2.0f, .y = 1.0f};
    const WPE_Mat4 scaled =
        wpe_mat4_mul(&world, &(WPE_Mat4){.m = {{1, 0, 0, 0}, {0, 3, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}});
    WPE_TEST_ASSERT(wpe_billboard_corners(&b, &scaled, &camera, c, &n));
    assert_vec3(wpe_vec3(0, 2, 0), c[0]);
    assert_vec3(wpe_vec3(2, 5, 0), c[2]);

    /* Upright about world Y: seen from +X (and from above) it stays vertical and faces +X. */
    b = wpe_billboard_default();
    b.mode = WPE_BILLBOARD_AXIS_ALIGNED_Y;
    const WPE_Mat4 high = translation(wpe_vec3(6, 12, 0));
    WPE_TEST_ASSERT(wpe_billboard_corners(&b, &world, &high, c, &n));
    assert_vec3(wpe_vec3(1, 1.5f, 0.5f), c[0]); /* Its right points -Z for a viewer at +X. */
    assert_vec3(wpe_vec3(1, 2.5f, -0.5f), c[2]);
    assert_vec3(wpe_vec3(1, 0, 0), n);
    /* Screen-aligned instead follows the camera's own axes. */
    b.mode = WPE_BILLBOARD_SCREEN_ALIGNED;
    const WPE_Mat4 turned =
        wpe_mat4_mul(&high, &(WPE_Mat4){.m = {{0, 0, -1, 0}, {0, 1, 0, 0}, {1, 0, 0, 0}, {0, 0, 0, 1}}});
    WPE_TEST_ASSERT(wpe_billboard_corners(&b, &world, &turned, c, &n));
    assert_vec3(wpe_vec3(1, 1.5f, 0.5f), c[0]);
    /* Axis-aligned: faces the camera's position, upright, whatever the entity's rotation. Straight ahead it
     * matches the screen-aligned quad even for a tilted entity; from above and in front it tips back to face
     * the camera, its right staying level. */
    b.mode = WPE_BILLBOARD_AXIS_ALIGNED;
    const WPE_Mat4 tilted =
        wpe_mat4_mul(&world, &(WPE_Mat4){.m = {{0, 1, 0, 0}, {-1, 0, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}});
    WPE_TEST_ASSERT(wpe_billboard_corners(&b, &tilted, &camera, c, &n));
    assert_vec3(wpe_vec3(0.5f, 1.5f, 0), c[0]);
    assert_vec3(wpe_vec3(1.5f, 2.5f, 0), c[2]);
    const WPE_Mat4 above = translation(wpe_vec3(1, 7, 5));
    WPE_TEST_ASSERT(wpe_billboard_corners(&b, &tilted, &above, c, &n));
    const float h = 0.35355339f; /* Half a unit along a 45-degree diagonal. */
    assert_vec3(wpe_vec3(0.5f, 2.0f - h, h), c[0]);
    assert_vec3(wpe_vec3(1.5f, 2.0f + h, -h), c[2]);
    assert_vec3(wpe_vec3(0, 0.70710678f, 0.70710678f), n);
    /* Straight above, the camera's right decides the turn and the quad lies flat, facing up. */
    const WPE_Mat4 overhead = translation(wpe_vec3(1, 9, 0));
    WPE_TEST_ASSERT(wpe_billboard_corners(&b, &world, &overhead, c, &n));
    assert_vec3(wpe_vec3(0, 1, 0), n);
    /* Fixed: the entity's XY plane, whatever the camera does; rotation turns it within its plane. */
    b.mode = WPE_BILLBOARD_FIXED;
    WPE_TEST_ASSERT(wpe_billboard_corners(&b, &world, &high, c, &n));
    assert_vec3(wpe_vec3(0.5f, 1.5f, 0), c[0]);
    assert_vec3(wpe_vec3(0, 0, 1), n);
    b.rotation = WPE_PI * 0.5f;
    WPE_TEST_ASSERT(wpe_billboard_corners(&b, &world, &high, c, &n));
    assert_vec3(wpe_vec3(1.5f, 1.5f, 0), c[0]); /* A quarter turn counter-clockwise. */
    /* Empty quads have no corners. */
    b.size.x = 0.0f;
    WPE_TEST_ASSERT(!wpe_billboard_corners(&b, &world, &camera, c, &n));
}

static void test_graphics_billboard_animation(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_Billboard b = wpe_billboard_default();
    b.columns = 4;
    b.fps = 10.0f;
    const WPE_Entity looping = wpe_ecs_spawn(ecs);
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, looping, WPE_COMP_BILLBOARD, &b, NULL));
    b.loop = false;
    b.frame_count = 3;
    const WPE_Entity once = wpe_ecs_spawn(ecs);
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, once, WPE_COMP_BILLBOARD, &b, NULL));
    b.fps = 0.0f;
    const WPE_Entity still = wpe_ecs_spawn(ecs);
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, still, WPE_COMP_BILLBOARD, &b, NULL));

    wpe_billboard_update(ecs, 0.25f); /* 2.5 frames: two whole frames, half of the next one kept. */
    const WPE_Billboard* l = wpe_ecs_get_component(ecs, looping, WPE_COMP_BILLBOARD);
    WPE_TEST_ASSERT_EQ_UINT(2, l->frame);
    WPE_TEST_ASSERT_NEAR(0.05, l->frame_time, 1e-5);
    wpe_billboard_update(ecs, 0.2f); /* 4 and a half frames in all: the loop wraps to frame 0. */
    WPE_TEST_ASSERT_EQ_UINT(
        0, ((const WPE_Billboard*)wpe_ecs_get_component(ecs, looping, WPE_COMP_BILLBOARD))->frame);
    /* Without looping it stops on its last frame (frame_count 3 of the 4 cells). */
    WPE_TEST_ASSERT_EQ_UINT(
        2, ((const WPE_Billboard*)wpe_ecs_get_component(ecs, once, WPE_COMP_BILLBOARD))->frame);
    WPE_TEST_ASSERT_EQ_UINT(
        0, ((const WPE_Billboard*)wpe_ecs_get_component(ecs, still, WPE_COMP_BILLBOARD))->frame);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

static uint32_t count_color(const WPE_Framebuffer* fb, WPE_Color color);

/* Renders the world from `camera` into a black frame; returns the frame. */
static const WPE_Framebuffer* render_scene(WPE_Renderer* renderer, WPE_SceneRenderer* sr, WPE_Ecs* ecs,
                                           WPE_Entity camera, WPE_SceneRenderStats* stats) {
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    WPE_TEST_ASSERT_OK(wpe_renderer_begin_frame(
        renderer,
        &(WPE_ClearDesc){.clear_color = true, .color = 0xFF000000u, .clear_depth = true, .depth = 1.0f}));
    WPE_TEST_ASSERT_OK(wpe_scene_render(sr, renderer, ecs, camera, NULL, stats));
    WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(renderer));
    return wpe_renderer_framebuffer(renderer);
}

/* ---- Sky -------------------------------------------------------------------------------------------- */

static const WPE_Framebuffer* render_sky(WPE_Renderer* renderer, WPE_SceneRenderer* sr, WPE_Ecs* ecs,
                                         WPE_Entity camera, const WPE_SceneRenderSettings* settings) {
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    WPE_TEST_ASSERT_OK(wpe_renderer_begin_frame(
        renderer,
        &(WPE_ClearDesc){.clear_color = true, .color = 0xFF000000u, .clear_depth = true, .depth = 1.0f}));
    WPE_TEST_ASSERT_OK(wpe_scene_render(sr, renderer, ecs, camera, settings, NULL));
    WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(renderer));
    return wpe_renderer_framebuffer(renderer);
}

static WPE_Color center_pixel(const WPE_Framebuffer* fb) {
    return fb->color[(fb->height / 2) * fb->width + fb->width / 2];
}

/* Within 2 per channel (rays through pixel centers are not exactly level). */
static bool near_color(WPE_Color a, WPE_Vec3 expected) {
    const WPE_Color b = wpe_color_from_vec4(wpe_vec4(expected.x, expected.y, expected.z, 1.0f));
    for (int shift = 0; shift < 32; shift += 8) {
        const int d = (int)((a >> shift) & 0xFFu) - (int)((b >> shift) & 0xFFu);
        if (d < -2 || d > 2) return false;
    }
    return true;
}

/* Pixels of `fb` within 2 per channel of `expected`. */
static uint32_t count_near(const WPE_Framebuffer* fb, WPE_Vec3 expected) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < fb->width * fb->height; ++i)
        n += near_color(fb->color[i], expected) ? 1u : 0u;
    return n;
}

/* Pixels of `fb` within 2 per channel of the same pixel of `frame`. */
static uint32_t count_near_frame(const WPE_Framebuffer* fb, const WPE_Color* frame) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < fb->width * fb->height; ++i) {
        const WPE_Vec4 c = wpe_color_to_vec4(frame[i]);
        n += near_color(fb->color[i], wpe_vec3(c.x, c.y, c.z)) ? 1u : 0u;
    }
    return n;
}

static void test_graphics_sky_clouds(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 48}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderSettings settings = wpe_scene_render_settings_default();
    settings.sky.mode = WPE_SKY_GRADIENT;
    settings.sky.zenith = settings.sky.horizon = wpe_vec3(0.0f, 0.0f, 1.0f);
    settings.sky.ground = wpe_vec3(1.0f, 0.0f, 0.0f);
    settings.default_sun_direction = wpe_vec3(0.0f, -1.0f, 0.0f); /* Overhead: no lit edges, no disc. */
    WPE_SkyClouds* clouds = &settings.sky.clouds;
    WPE_TEST_ASSERT(clouds->coverage == 0.0f); /* None by default. */
    clouds->color = clouds->shade = wpe_vec3(1.0f, 1.0f, 1.0f);
    clouds->softness = 0.0f;
    clouds->opacity = 1.0f;
    const uint32_t all = 64u * 48u;

    const WPE_Entity camera =
        spawn_camera(ecs, wpe_vec3(0, 0, 0), wpe_quat_from_axis_angle(wpe_vec3(1, 0, 0), WPE_PI * 0.5f));
    WPE_Transform* transform = wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM);
    const WPE_Vec3 white = wpe_vec3(1.0f, 1.0f, 1.0f);
    WPE_TEST_ASSERT_EQ_UINT(all, count_near(render_sky(renderer, sr, ecs, camera, &settings),
                                            settings.sky.zenith)); /* Coverage 0: clear. */
    clouds->coverage = 1.0f;                                       /* Overcast: (nearly) all cloud. */
    WPE_TEST_ASSERT(count_near(render_sky(renderer, sr, ecs, camera, &settings), white) > all * 95 / 100);
    clouds->coverage = 0.5f; /* Broken: both. */
    const WPE_Framebuffer* fb = render_sky(renderer, sr, ecs, camera, &settings);
    const uint32_t cloudy = count_near(fb, white), clear = count_near(fb, settings.sky.zenith);
    WPE_TEST_ASSERT_MSG(cloudy > all / 10 && clear > all / 10, "%u cloud, %u clear", cloudy, clear);
    WPE_Color before[64 * 48];
    memcpy(before, fb->color, sizeof before);

    /* They sit above the camera: moving sideways slides them. */
    transform->position.x = 40.0f;
    WPE_TEST_ASSERT(memcmp(render_sky(renderer, sr, ecs, camera, &settings)->color, before, sizeof before) !=
                    0);
    /* The pattern repeats every 256 scales (shifted by a drift of that much, so the camera's float precision
     * plays no part). */
    transform->position.x = 0.0f;
    clouds->drift.x = 256.0f * clouds->scale;
    WPE_TEST_ASSERT_EQ_UINT(all, count_near_frame(render_sky(renderer, sr, ecs, camera, &settings), before));
    clouds->drift.x = 0.0f;

    /* Drifting moves them the same way; the camera following the drift sees the same sky. */
    wpe_sky_clouds_advance(clouds, NULL, 10.0f, 2.0f); /* No wind: toward +X. */
    WPE_TEST_ASSERT(clouds->drift.x == 20.0f && clouds->drift.y == 0.0f);
    transform->position.x = 20.0f;
    WPE_TEST_ASSERT_EQ_UINT(all, count_near_frame(render_sky(renderer, sr, ecs, camera, &settings), before));
    WPE_WindSettings wind = wpe_wind_default();
    wind.direction = (WPE_Vec2){.x = 0.0f, .y = -3.0f}; /* Normalized: toward -Z. */
    wpe_sky_clouds_advance(clouds, &wind, 5.0f, 1.0f);
    WPE_TEST_ASSERT(clouds->drift.x == 20.0f && clouds->drift.y == -5.0f);
    wpe_sky_clouds_advance(clouds, &wind, 5.0f, -1.0f); /* Ignored. */
    WPE_TEST_ASSERT(clouds->drift.y == -5.0f);
    wpe_sky_clouds_advance(clouds, NULL, 256.0f * clouds->scale, 1.0f); /* Wraps at the period. */
    WPE_TEST_ASSERT(fabsf(clouds->drift.x - 20.0f) < 0.01f);

    /* Only above the horizon: looking down shows the ground. */
    clouds->coverage = 1.0f;
    transform->rotation = wpe_quat_from_axis_angle(wpe_vec3(1, 0, 0), -WPE_PI * 0.5f);
    fb = render_sky(renderer, sr, ecs, camera, &settings);
    WPE_TEST_ASSERT(near_color(center_pixel(fb), settings.sky.ground) && count_near(fb, white) == 0);

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

static void test_graphics_sky_gradient_sun_and_occlusion(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    /* An odd height puts the middle row's pixel centers exactly level. */
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 47}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderSettings settings = wpe_scene_render_settings_default();
    settings.sky.mode = WPE_SKY_GRADIENT;
    settings.sky.zenith = wpe_vec3(0.0f, 0.0f, 1.0f);
    settings.sky.horizon = wpe_vec3(0.0f, 1.0f, 0.0f);
    settings.sky.ground = wpe_vec3(1.0f, 0.0f, 0.0f);
    settings.default_sun_direction = wpe_vec3(0.0f, -1.0f, 0.0f); /* Straight down: out of the level views. */

    /* Level: the horizon at the middle, the zenith color above, ground below. */
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 0), wpe_quat_identity());
    const WPE_Framebuffer* fb = render_sky(renderer, sr, ecs, camera, &settings);
    WPE_TEST_ASSERT(near_color(center_pixel(fb), settings.sky.horizon));
    const WPE_Color top = fb->color[fb->width / 2],
                    bottom = fb->color[(fb->height - 1) * fb->width + fb->width / 2];
    WPE_TEST_ASSERT(((top >> 0) & 0xFFu) > 0x40u && ((top >> 16) & 0xFFu) == 0);       /* Blue, no red. */
    WPE_TEST_ASSERT(((bottom >> 16) & 0xFFu) > 0x40u && ((bottom >> 0) & 0xFFu) == 0); /* Red, no blue. */
    /* Every pixel of a game-sized frame, at any angle: no holes where depths round past the far plane. */
    WPE_Renderer* large = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 320, .height = 240}, &large));
    for (int degrees = 0; degrees <= 90; degrees += 10) {
        ((WPE_Transform*)wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM))->rotation =
            wpe_quat_mul(wpe_quat_from_axis_angle(wpe_vec3(0, 1, 0), (float)degrees * 0.02f),
                         wpe_quat_from_axis_angle(wpe_vec3(1, 0, 0), (float)degrees * (WPE_PI / 180.0f)));
        WPE_TEST_ASSERT_MSG(count_color(render_sky(large, sr, ecs, camera, &settings), 0xFF000000u) == 0,
                            "holes at %d degrees", degrees);
    }
    wpe_renderer_destroy(large);
    /* Straight up the zenith, straight down the ground. */
    ((WPE_Transform*)wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM))->rotation =
        wpe_quat_from_axis_angle(wpe_vec3(1, 0, 0), WPE_PI * 0.5f);
    WPE_TEST_ASSERT(
        near_color(center_pixel(render_sky(renderer, sr, ecs, camera, &settings)), settings.sky.zenith));

    /* The sun's disc where its light comes from (here, the sun shining down from overhead). */
    settings.sky.sun_size = 5.0f;
    settings.sky.sun_color = wpe_vec3(1.0f, 0.0f, 1.0f);
    WPE_TEST_ASSERT(
        near_color(center_pixel(render_sky(renderer, sr, ecs, camera, &settings)), settings.sky.sun_color));
    settings.default_sun = false; /* No sun, no disc. */
    WPE_TEST_ASSERT(
        near_color(center_pixel(render_sky(renderer, sr, ecs, camera, &settings)), settings.sky.zenith));
    settings.default_sun = true;
    ((WPE_Transform*)wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM))->rotation =
        wpe_quat_from_axis_angle(wpe_vec3(1, 0, 0), -WPE_PI * 0.5f);
    WPE_TEST_ASSERT(
        near_color(center_pixel(render_sky(renderer, sr, ecs, camera, &settings)), settings.sky.ground));

    /* Geometry covers the sky: a white unlit box in front of a level view. */
    const WPE_Material white = wpe_material_solid(wpe_vec4(1, 1, 1, 1), 0.0f, 1.0f);
    WPE_Model* cube = NULL;
    WPE_TEST_ASSERT_OK(wpe_model_create_box(wpe_vec3(1, 1, 1), &white, &cube));
    const WPE_Entity box =
        spawn_mesh(ecs, wpe_test_add_model(t.assets, "test/cube", cube), wpe_vec3(0, 0, -4));
    mesh_of(ecs, box)->unlit = true;
    ((WPE_Transform*)wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM))->rotation = wpe_quat_identity();
    fb = render_sky(renderer, sr, ecs, camera, &settings);
    WPE_TEST_ASSERT_EQ_UINT(0xFFFFFFFFu, center_pixel(fb));
    WPE_TEST_ASSERT(near_color(fb->color[(fb->height / 2) * fb->width + 1], settings.sky.horizon));

    /* The color mode draws nothing: the clear color stays. */
    settings.sky.mode = WPE_SKY_COLOR;
    fb = render_sky(renderer, sr, ecs, camera, &settings);
    WPE_TEST_ASSERT_EQ_UINT(0xFF000000u, fb->color[(fb->height / 2) * fb->width + 1]);

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* A clip plane cuts the mesh: only the side its normal points to is drawn, the plane moves with its entity,
 * and a cap color fills the inside seen through the cut. */
static void test_graphics_mesh_clip_plane(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 48}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderSettings settings = wpe_scene_render_settings_default();
    settings.sky.mode = WPE_SKY_COLOR; /* Black behind (the clear color). */
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 0), wpe_quat_identity());
    const WPE_Material white = wpe_material_solid(wpe_vec4(1, 1, 1, 1), 0.0f, 1.0f);
    WPE_Model* cube = NULL;
    WPE_TEST_ASSERT_OK(wpe_model_create_box(wpe_vec3(1, 1, 1), &white, &cube));
    const WPE_Entity box =
        spawn_mesh(ecs, wpe_test_add_model(t.assets, "test/cube", cube), wpe_vec3(0, 0, -4));
    WPE_MeshRenderer* mesh = mesh_of(ecs, box);
    mesh->unlit = true;
    const uint32_t cx = 32, above = 24 - 4, below = 24 + 4;

    /* Through the middle, keeping the top: white above the middle, black below. */
    mesh->clip_space = box;
    mesh->clip_point[0] = wpe_vec3(0, 0, 0);
    mesh->clip_normal[0] = wpe_vec3(0, 1, 0);
    const WPE_Framebuffer* fb = render_sky(renderer, sr, ecs, camera, &settings);
    WPE_TEST_ASSERT_EQ_UINT(0xFFFFFFFFu, fb->color[above * fb->width + cx]);
    WPE_TEST_ASSERT_EQ_UINT(0xFF000000u, fb->color[below * fb->width + cx]);

    /* The plane is in the box's space: turned upside down, the kept half is below. */
    WPE_Transform* transform = wpe_ecs_get_component(ecs, box, WPE_COMP_TRANSFORM);
    transform->rotation = wpe_quat_from_axis_angle(wpe_vec3(0, 0, 1), WPE_PI);
    fb = render_sky(renderer, sr, ecs, camera, &settings);
    WPE_TEST_ASSERT_EQ_UINT(0xFF000000u, fb->color[above * fb->width + cx]);
    WPE_TEST_ASSERT_EQ_UINT(0xFFFFFFFFu, fb->color[below * fb->width + cx]);
    transform->rotation = wpe_quat_identity();

    /* Keeping the far half: the near face is cut away and the inside shows nothing (back faces culled)... */
    mesh->clip_normal[0] = wpe_vec3(0, 0, -1);
    WPE_TEST_ASSERT_EQ_UINT(0xFF000000u, center_pixel(render_sky(renderer, sr, ecs, camera, &settings)));
    /* ...until a cap color fills it, mirrored or not. */
    mesh->cap_color = wpe_vec4(1, 0, 0, 1);
    WPE_TEST_ASSERT_EQ_UINT(0xFFFF0000u, center_pixel(render_sky(renderer, sr, ecs, camera, &settings)));
    transform->scale = wpe_vec3(-1, 1, 1);
    WPE_TEST_ASSERT_EQ_UINT(0xFFFF0000u, center_pixel(render_sky(renderer, sr, ecs, camera, &settings)));
    transform->scale = wpe_vec3(1, 1, 1);
    /* Uncut, the cap changes nothing; a zero normal is off. */
    mesh->clip_normal[0] = wpe_vec3(0, 0, 0);
    mesh->cap_color = wpe_vec4(0, 0, 0, 0);
    WPE_TEST_ASSERT_EQ_UINT(0xFFFFFFFFu, center_pixel(render_sky(renderer, sr, ecs, camera, &settings)));

    /* Several planes keep only what is in front of all of them: the top right quarter (any slots, the
     * unused one between them skipped)... */
    const uint32_t left = 32 - 4, right = 32 + 4;
    mesh->clip_normal[0] = wpe_vec3(0, 1, 0);
    mesh->clip_normal[2] = wpe_vec3(1, 0, 0);
    fb = render_sky(renderer, sr, ecs, camera, &settings);
    WPE_TEST_ASSERT_EQ_UINT(0xFFFFFFFFu, fb->color[above * fb->width + right]);
    WPE_TEST_ASSERT_EQ_UINT(0xFF000000u, fb->color[above * fb->width + left]);
    WPE_TEST_ASSERT_EQ_UINT(0xFF000000u, fb->color[below * fb->width + right]);
    WPE_TEST_ASSERT_EQ_UINT(0xFF000000u, fb->color[below * fb->width + left]);
    /* ...a third makes a chunk (here cutting the near face: the inside capped, in the kept quarter only)...
     */
    mesh->clip_normal[1] = wpe_vec3(0, 0, -1);
    mesh->cap_color = wpe_vec4(1, 0, 0, 1);
    fb = render_sky(renderer, sr, ecs, camera, &settings);
    WPE_TEST_ASSERT_EQ_UINT(0xFFFF0000u, fb->color[above * fb->width + right]);
    WPE_TEST_ASSERT_EQ_UINT(0xFF000000u, fb->color[above * fb->width + left]);
    WPE_TEST_ASSERT_EQ_UINT(0xFF000000u, fb->color[below * fb->width + right]);
    /* ...and they all move with the clip space: turned upside down, the kept chunk is bottom left. */
    transform->rotation = wpe_quat_from_axis_angle(wpe_vec3(0, 0, 1), WPE_PI);
    fb = render_sky(renderer, sr, ecs, camera, &settings);
    WPE_TEST_ASSERT_EQ_UINT(0xFFFF0000u, fb->color[below * fb->width + left]);
    WPE_TEST_ASSERT_EQ_UINT(0xFF000000u, fb->color[above * fb->width + right]);

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

static void test_graphics_mesh_overlay_and_transparency(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 48}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderSettings settings = wpe_scene_render_settings_default();
    settings.sky.mode = WPE_SKY_COLOR; /* Black behind (the clear color). */
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 0), wpe_quat_identity());
    const WPE_Material white = wpe_material_solid(wpe_vec4(1, 1, 1, 1), 0.0f, 1.0f);
    WPE_Model* cube = NULL;
    WPE_TEST_ASSERT_OK(wpe_model_create_box(wpe_vec3(1, 1, 1), &white, &cube));
    const WPE_Entity box =
        spawn_mesh(ecs, wpe_test_add_model(t.assets, "test/cube", cube), wpe_vec3(0, 0, -4));
    WPE_MeshRenderer* mesh = mesh_of(ecs, box);
    mesh->unlit = true;
    WPE_TEST_ASSERT_EQ_UINT(0xFFFFFFFFu, center_pixel(render_sky(renderer, sr, ecs, camera, &settings)));

    /* An overlay replaces the color by its amount: all of it, then half. */
    mesh->overlay = wpe_vec4(1, 0, 0, 1);
    WPE_TEST_ASSERT_EQ_UINT(0xFFFF0000u, center_pixel(render_sky(renderer, sr, ecs, camera, &settings)));
    mesh->overlay = wpe_vec4(1, 0, 0, 0.5f);
    WPE_TEST_ASSERT(
        near_color(center_pixel(render_sky(renderer, sr, ecs, camera, &settings)), wpe_vec3(1, 0.5f, 0.5f)));
    mesh->overlay = wpe_vec4(0, 0, 0, 0);

    /* Transparency blends with what is behind (black): half gray at 0.5, nothing at 1. */
    mesh->transparency = 0.5f;
    WPE_TEST_ASSERT(near_color(center_pixel(render_sky(renderer, sr, ecs, camera, &settings)),
                               wpe_vec3(0.5f, 0.5f, 0.5f)));
    mesh->transparency = 1.0f;
    WPE_TEST_ASSERT_EQ_UINT(0xFF000000u, center_pixel(render_sky(renderer, sr, ecs, camera, &settings)));

    /* Dithered: each pixel is the box or the background, about half each over a patch. */
    settings.dither_transparency = true;
    mesh->transparency = 0.5f;
    const WPE_Framebuffer* fb = render_sky(renderer, sr, ecs, camera, &settings);
    uint32_t solid = 0, empty = 0;
    for (uint32_t y = fb->height / 2 - 4; y < fb->height / 2 + 4; ++y) {
        for (uint32_t x = fb->width / 2 - 4; x < fb->width / 2 + 4; ++x) {
            const WPE_Color c = fb->color[y * fb->width + x];
            solid += c == 0xFFFFFFFFu;
            empty += c == 0xFF000000u;
        }
    }
    WPE_TEST_ASSERT_EQ_UINT(64, solid + empty);
    WPE_TEST_ASSERT(solid >= 24 && solid <= 40);

    /* smooth_materials leaves faded meshes dithered: a pixel is still the box or the background. */
    settings.smooth_materials = true;
    fb = render_sky(renderer, sr, ecs, camera, &settings);
    const WPE_Color faded = fb->color[(fb->height / 2) * fb->width + fb->width / 2];
    WPE_TEST_ASSERT(faded == 0xFFFFFFFFu || faded == 0xFF000000u);
    settings.smooth_materials = false;

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* A glass material (alpha-blended, alpha 0.5) in a dithered scene: dithered by default (each pixel the box or
 * the background), but blended smoothly (half gray everywhere) with smooth_materials. */
static void test_graphics_smooth_materials_blend_glass_in_dithered_scenes(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 48}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderSettings settings = wpe_scene_render_settings_default();
    settings.sky.mode = WPE_SKY_COLOR; /* Black behind (the clear color). */
    settings.dither_transparency = true;
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 0), wpe_quat_identity());
    WPE_Material glass = wpe_material_solid(wpe_vec4(1, 1, 1, 0.5f), 0.0f, 1.0f);
    glass.alpha_mode = WPE_ALPHA_BLEND;
    WPE_Model* cube = NULL;
    WPE_TEST_ASSERT_OK(wpe_model_create_box(wpe_vec3(1, 1, 1), &glass, &cube));
    const WPE_Entity box =
        spawn_mesh(ecs, wpe_test_add_model(t.assets, "test/glass", cube), wpe_vec3(0, 0, -4));
    mesh_of(ecs, box)->unlit = true;

    for (int smooth = 0; smooth <= 1; ++smooth) {
        settings.smooth_materials = smooth;
        const WPE_Framebuffer* fb = render_sky(renderer, sr, ecs, camera, &settings);
        uint32_t solid = 0, empty = 0, blended = 0;
        for (uint32_t y = fb->height / 2 - 4; y < fb->height / 2 + 4; ++y) {
            for (uint32_t x = fb->width / 2 - 4; x < fb->width / 2 + 4; ++x) {
                const WPE_Color c = fb->color[y * fb->width + x];
                solid += c == 0xFFFFFFFFu;
                empty += c == 0xFF000000u;
                blended += near_color(c, wpe_vec3(0.5f, 0.5f, 0.5f));
            }
        }
        if (smooth) {
            WPE_TEST_ASSERT_EQ_UINT(64, blended);
        } else {
            WPE_TEST_ASSERT_EQ_UINT(64, solid + empty);
            WPE_TEST_ASSERT(solid >= 24 && solid <= 40);
        }
    }

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* A skinned character scaled by -1 on X (a sprite-style flip) draws as the mirror image of itself: its depth
 * image is the unflipped one turned left to right. Its triangles' winding flips, so the faces culled must
 * flip too; culled the usual way, the far side of the body would show (deeper) instead. */
static void test_graphics_skinned_mesh_mirrored(void) {
    WPE_TestAssets t = wpe_test_assets_create(WPE_TEST_ASSETS_DIR, 0);
    const WPE_AssetHandle handle = wpe_test_load_model(t.assets, "meshes/RiggedFigure.glb");
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_Entity root = WPE_ENTITY_NULL;
    WPE_TEST_ASSERT_OK(wpe_model_instantiate(ecs, t.assets, handle,
                                             &(WPE_InstantiateOptions){.animation = WPE_MODEL_NONE}, &root));
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    WPE_EcsPoolView meshes;
    WPE_TEST_ASSERT_OK(wpe_ecs_pool_view(ecs, WPE_COMP_MESH, &meshes));
    const WPE_MeshRenderer* mesh = meshes.data;
    WPE_TEST_ASSERT(mesh->joint_count > 0);
    /* Framed from the front, on the mirror plane (x = 0, the root's): the joints' middle height and depth. */
    WPE_Vec3 center = wpe_vec3(0, 0, 0);
    for (uint32_t j = 0; j < mesh->joint_count; ++j) {
        const WPE_Transform* joint = wpe_ecs_get_component(ecs, mesh->joints[j], WPE_COMP_TRANSFORM);
        center =
            wpe_vec3_add(center, wpe_vec3(joint->world.m[3][0], joint->world.m[3][1], joint->world.m[3][2]));
    }
    center = wpe_vec3_scale(center, 1.0f / (float)mesh->joint_count);
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, center.y, center.z + 2.0f), wpe_quat_identity());
    WPE_Camera* lens = wpe_ecs_get_component(ecs, camera, WPE_COMP_CAMERA);
    lens->near_z = 1.0f; /* Depth precision where the figure is. */
    lens->far_z = 20.0f;

    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 64}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderStats stats;
    const WPE_Framebuffer* fb = render_scene(renderer, sr, ecs, camera, &stats);
    static float plain[64 * 64];
    memcpy(plain, fb->depth, sizeof plain);
    ((WPE_Transform*)wpe_ecs_get_component(ecs, root, WPE_COMP_TRANSFORM))->scale = wpe_vec3(-1, 1, 1);
    fb = render_scene(renderer, sr, ecs, camera, &stats);

    uint32_t covered = 0, same = 0;
    for (uint32_t y = 0; y < 64; ++y) {
        for (uint32_t x = 0; x < 64; ++x) {
            const float a = plain[y * 64 + x], b = fb->depth[y * 64 + (63 - x)];
            if (a >= 1.0f && b >= 1.0f) continue;
            ++covered;
            same += fabsf(a - b) < 1e-4f;
        }
    }
    WPE_TEST_ASSERT_MSG(covered > 200, "the figure covers %u pixels", covered);
    /* Edge pixels may round to the other side; the rest match. */
    WPE_TEST_ASSERT_MSG(same * 10 >= covered * 9, "%u of %u pixels match", same, covered);

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_asset_release(t.assets, handle);
    wpe_test_assets_destroy(&t);
}

static void test_graphics_sky_panorama(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 48}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    /* 3 x 3 texels: longitude across (the middle column straight ahead, -Z), latitude down. */
    const uint32_t texels[9] = {0xFF000010u, 0xFF000020u, 0xFF000030u, 0xFFFF0000u, 0xFF00FF00u,
                                0xFF0000FFu, 0xFF100000u, 0xFF200000u, 0xFF300000u};
    WPE_Texture* panorama = NULL;
    WPE_TEST_ASSERT_OK(
        wpe_texture_create(&(WPE_TextureDesc){.width = 3, .height = 3, .texels = texels}, &panorama));
    WPE_SceneRenderSettings settings = wpe_scene_render_settings_default();
    settings.sky.mode = WPE_SKY_PANORAMA;
    settings.sky.panorama = panorama;
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 0), wpe_quat_identity());
    WPE_TEST_ASSERT_EQ_UINT(0xFF00FF00u, center_pixel(render_sky(renderer, sr, ecs, camera, &settings)));
    /* Looking toward +X: a quarter turn further along the image. */
    WPE_Transform* transform = wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM);
    transform->rotation = wpe_quat_from_axis_angle(wpe_vec3(0, 1, 0), -WPE_PI * 0.5f);
    WPE_TEST_ASSERT_EQ_UINT(0xFF0000FFu, center_pixel(render_sky(renderer, sr, ecs, camera, &settings)));
    /* Turned a third of a turn, the image moves with it. */
    transform = wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM);
    transform->rotation = wpe_quat_identity();
    settings.sky.rotation = 120.0f;
    WPE_TEST_ASSERT_EQ_UINT(0xFF0000FFu, center_pixel(render_sky(renderer, sr, ecs, camera, &settings)));
    /* Up the top row, down the bottom one. */
    settings.sky.rotation = 0.0f;
    transform = wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM);
    transform->rotation = wpe_quat_from_axis_angle(wpe_vec3(1, 0, 0), WPE_PI * 0.45f);
    WPE_TEST_ASSERT_EQ_UINT(0xFF000020u, center_pixel(render_sky(renderer, sr, ecs, camera, &settings)));
    /* Without its image a panorama draws nothing. */
    settings.sky.panorama = NULL;
    WPE_TEST_ASSERT_EQ_UINT(0xFF000000u, center_pixel(render_sky(renderer, sr, ecs, camera, &settings)));

    wpe_texture_destroy(panorama);
    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* The environment reflections mirror: the gradient by height, the sun's glint toward the sun only, and an
 * image mapped like a panorama sky (turned by its rotation). */
static void test_graphics_reflection_color(void) {
    WPE_ReflectionUniforms r = {.zenith = wpe_vec3(1, 0, 0),
                                .horizon = wpe_vec3(0, 1, 0),
                                .ground = wpe_vec3(0, 0, 1),
                                .curve = 1.0f};
    const WPE_Vec3 up = wpe_reflection_color(&r, wpe_vec3(0, 1, 0));
    const WPE_Vec3 level = wpe_reflection_color(&r, wpe_vec3(1, 0, 0));
    const WPE_Vec3 down = wpe_reflection_color(&r, wpe_vec3(0, -1, 0));
    WPE_TEST_ASSERT(up.x == 1.0f && up.y == 0.0f && level.y == 1.0f && level.x == 0.0f && down.z == 1.0f);
    const WPE_Vec3 halfway = wpe_reflection_color(&r, wpe_vec3_normalize(wpe_vec3(1, 1, 0)));
    WPE_TEST_ASSERT(halfway.x > 0.6f && halfway.x < 0.8f && halfway.y > 0.2f && halfway.y < 0.4f);

    /* The glint: bright looking at the sun, nothing a little way off it. */
    r.sun = true;
    r.to_sun = wpe_vec3(0, 0, 1);
    r.sun_color = wpe_vec3(1, 1, 1);
    const WPE_Vec3 at_sun = wpe_reflection_color(&r, wpe_vec3(0, 0, 1));
    WPE_TEST_ASSERT(at_sun.x > 2.0f && at_sun.z > 2.0f);
    const WPE_Vec3 off = wpe_vec3_normalize(wpe_vec3(0, 1, 0.2f));
    const WPE_Vec3 off_sun = wpe_reflection_color(&r, off);
    r.sun = false;
    WPE_TEST_ASSERT(wpe_vec3_length(wpe_vec3_sub(off_sun, wpe_reflection_color(&r, off))) < 0.01f);

    /* An image: its middle straight ahead along -Z, a third of a turn further with the rotation. */
    const uint32_t texels[9] = {0xFF000010u, 0xFF000020u, 0xFF000030u, 0xFFFF0000u, 0xFF00FF00u,
                                0xFF0000FFu, 0xFF100000u, 0xFF200000u, 0xFF300000u};
    WPE_Texture* image = NULL;
    WPE_TEST_ASSERT_OK(
        wpe_texture_create(&(WPE_TextureDesc){.width = 3, .height = 3, .texels = texels}, &image));
    r.image = image;
    const WPE_Vec3 ahead = wpe_reflection_color(&r, wpe_vec3(0, 0, -1));
    WPE_TEST_ASSERT(ahead.y > 0.99f && ahead.x < 0.01f && ahead.z < 0.01f);
    r.rotation = 1.0f / 3.0f;
    const WPE_Vec3 turned = wpe_reflection_color(&r, wpe_vec3(0, 0, -1));
    WPE_TEST_ASSERT(turned.z > 0.99f && turned.x < 0.01f && turned.y < 0.01f);
    wpe_texture_destroy(image);
}

/* Within 6 per channel: a flat mirror bounces each pixel's ray a little differently, so the center pixel's
 * reflection is a few degrees off the face's normal. */
static bool near_reflection(WPE_Color a, WPE_Vec3 expected) {
    const WPE_Color b = wpe_color_from_vec4(wpe_vec4(expected.x, expected.y, expected.z, 1.0f));
    for (int shift = 0; shift < 32; shift += 8) {
        const int d = (int)((a >> shift) & 0xFFu) - (int)((b >> shift) & 0xFFu);
        if (d < -6 || d > 6) return false;
    }
    return true;
}

/* A reflective box seen face on mirrors what is behind the camera, the sky level with it, screen-blended
 * over its (black) paint by the mesh's amount; unlit meshes and an amount of 0 don't reflect. The scene's
 * reflection image, else a panorama sky's, replaces the gradient. */
static void test_graphics_mesh_reflection(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 48}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderSettings settings = wpe_scene_render_settings_default();
    settings.sky.mode = WPE_SKY_COLOR; /* (Its gradient colors still give the reflection.) */
    settings.sky.zenith = wpe_vec3(1, 0, 0);
    settings.sky.horizon = wpe_vec3(0, 0.8f, 0);
    settings.sky.ground = wpe_vec3(0, 0, 1);
    settings.sky.curve = 1.0f; /* Linear, so the center pixel's slightly tilted ray stays near the horizon. */
    settings.ambient = wpe_vec3(0, 0, 0);
    settings.default_sun = false; /* No light at all: the paint is black, and no glint. */
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 0), wpe_quat_identity());
    const WPE_Material black = wpe_material_solid(wpe_vec4(0, 0, 0, 1), 0.0f, 1.0f);
    WPE_Model* cube = NULL;
    WPE_TEST_ASSERT_OK(wpe_model_create_box(wpe_vec3(1, 1, 1), &black, &cube));
    const WPE_Entity box =
        spawn_mesh(ecs, wpe_test_add_model(t.assets, "test/cube", cube), wpe_vec3(0, 0, -4));
    WPE_TEST_ASSERT_EQ_UINT(0xFF000000u, center_pixel(render_sky(renderer, sr, ecs, camera, &settings)));

    mesh_of(ecs, box)->reflection = 1.0f;
    WPE_TEST_ASSERT(near_reflection(center_pixel(render_sky(renderer, sr, ecs, camera, &settings)),
                                    wpe_vec3(0, 0.8f, 0)));
    mesh_of(ecs, box)->reflection = 0.5f;
    WPE_TEST_ASSERT(near_reflection(center_pixel(render_sky(renderer, sr, ecs, camera, &settings)),
                                    wpe_vec3(0, 0.4f, 0)));
    /* Screen blending: over a gray paint it only lightens, to 1 - (1 - 0.5)(1 - 0.4) = 0.7 in green. */
    settings.ambient = wpe_vec3(1, 1, 1);
    mesh_of(ecs, box)->unlit = true;
    WPE_TEST_ASSERT_EQ_UINT(0xFF000000u, center_pixel(render_sky(renderer, sr, ecs, camera, &settings)));
    mesh_of(ecs, box)->unlit = false;
    settings.ambient = wpe_vec3(0, 0, 0);

    /* Seen from above, the top face mirrors the zenith. */
    WPE_Transform* view = wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM);
    view->position = wpe_vec3(0, 3, -4);
    view->rotation = wpe_quat_from_axis_angle(wpe_vec3(1, 0, 0), -WPE_PI * 0.5f);
    mesh_of(ecs, box)->reflection = 1.0f;
    WPE_Color top = center_pixel(render_sky(renderer, sr, ecs, camera, &settings));
    WPE_TEST_ASSERT(near_reflection(top, wpe_vec3(1, 0, 0)));
    view = wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM);
    view->position = wpe_vec3(0, 0, 0);
    view->rotation = wpe_quat_identity();

    /* A panorama sky's image, then the scene's own reflection image turned a sixth of a turn: the box mirrors
     * +Z, half a turn round from the image's middle. */
    const uint32_t texels[9] = {0xFF000010u, 0xFF000020u, 0xFF000030u, 0xFFFF0000u, 0xFF00FF00u,
                                0xFF0000FFu, 0xFF100000u, 0xFF200000u, 0xFF300000u};
    WPE_Texture* image = NULL;
    WPE_TEST_ASSERT_OK(
        wpe_texture_create(&(WPE_TextureDesc){.width = 3, .height = 3, .texels = texels}, &image));
    settings.sky.mode = WPE_SKY_PANORAMA;
    settings.sky.panorama = image;
    settings.sky.rotation = 180.0f;
    WPE_TEST_ASSERT(
        near_reflection(center_pixel(render_sky(renderer, sr, ecs, camera, &settings)), wpe_vec3(0, 1, 0)));
    settings.sky.mode = WPE_SKY_COLOR;
    settings.reflection.image = image;
    settings.reflection.rotation = 60.0f;
    WPE_TEST_ASSERT(
        near_reflection(center_pixel(render_sky(renderer, sr, ecs, camera, &settings)), wpe_vec3(1, 0, 0)));

    wpe_texture_destroy(image);
    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* Snow cover: faces turned up take the snow's color in place of their vertex color, by the mesh's amount;
 * walls keep theirs. The light still applies (a white box under a white ambient, no sun). */
static void test_graphics_snow_cover(void) {
    WPE_TEST_ASSERT(wpe_snow_cover(1.0f, 1.0f) == 1.0f);
    WPE_TEST_ASSERT(wpe_snow_cover(0.5f, 0.9f) == 0.5f);
    WPE_TEST_ASSERT(wpe_snow_cover(1.0f, 0.3f) == 0.0f);
    WPE_TEST_ASSERT(wpe_snow_cover(0.0f, 1.0f) == 0.0f);
    const float mid = wpe_snow_cover(1.0f, 0.625f);
    WPE_TEST_ASSERT(mid > 0.45f && mid < 0.55f);

    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 48}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderSettings settings = wpe_scene_render_settings_default();
    settings.ambient = wpe_vec3(1, 1, 1);
    settings.default_sun = false;
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 0), wpe_quat_identity());
    const WPE_Material white = wpe_material_solid(wpe_vec4(1, 1, 1, 1), 0.0f, 1.0f);
    WPE_Model* cube = NULL;
    WPE_TEST_ASSERT_OK(wpe_model_create_box(wpe_vec3(1, 1, 1), &white, &cube));
    const WPE_Entity box =
        spawn_mesh(ecs, wpe_test_add_model(t.assets, "test/snow_cube", cube), wpe_vec3(0, 0, -4));
    const WPE_Vec3 snow = WPE_SNOW_COLOR;

    /* Its front face (a wall) stays white under any amount. */
    mesh_of(ecs, box)->snow = 1.0f;
    WPE_TEST_ASSERT(
        near_color(center_pixel(render_sky(renderer, sr, ecs, camera, &settings)), wpe_vec3(1, 1, 1)));
    /* Seen from above, the top face (lit a little brighter than the wall: kept under white by a gray ambient)
     * takes the snow's color times its light, then halfway there at half the amount. */
    settings.ambient = wpe_vec3(0.6f, 0.6f, 0.6f);
    WPE_Transform* view = wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM);
    view->position = wpe_vec3(0, 3, -4);
    view->rotation = wpe_quat_from_axis_angle(wpe_vec3(1, 0, 0), -WPE_PI * 0.5f);
    mesh_of(ecs, box)->snow = 0.0f;
    const WPE_Color bare = center_pixel(render_sky(renderer, sr, ecs, camera, &settings));
    const float light = (float)((bare >> 8) & 0xFFu) / 255.0f;
    WPE_TEST_ASSERT(light > 0.5f && light < 0.95f);
    mesh_of(ecs, box)->snow = 1.0f;
    WPE_TEST_ASSERT(near_color(center_pixel(render_sky(renderer, sr, ecs, camera, &settings)),
                               wpe_vec3_scale(snow, light)));
    mesh_of(ecs, box)->snow = 0.5f;
    WPE_TEST_ASSERT(near_color(center_pixel(render_sky(renderer, sr, ecs, camera, &settings)),
                               wpe_vec3_scale(wpe_vec3_lerp(wpe_vec3(1, 1, 1), snow, 0.5f), light)));

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

static void test_graphics_billboard_draws_frames_and_blends(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    /* Two frames side by side: opaque red, then fully transparent. */
    const uint32_t texels[2] = {0xFFFF0000u, 0x00000000u};
    WPE_Texture* texture = NULL;
    WPE_TEST_ASSERT_OK(
        wpe_texture_create(&(WPE_TextureDesc){.width = 2, .height = 1, .texels = texels}, &texture));
    WPE_AssetHandle image = WPE_ASSET_NONE;
    WPE_TEST_ASSERT_OK(wpe_asset_add(t.assets, WPE_ASSET_IMAGE, "test/frames", texture, &image));
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 5), wpe_quat_identity());
    WPE_Billboard settings = wpe_billboard_default();
    settings.image = image;
    settings.columns = 2;
    settings.size = (WPE_Vec2){.x = 2, .y = 2};
    const WPE_Entity sprite = wpe_ecs_spawn(ecs);
    const WPE_Transform at = wpe_transform_identity();
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, sprite, WPE_COMP_TRANSFORM, &at, NULL));
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, sprite, WPE_COMP_BILLBOARD, &settings, NULL));
    wpe_asset_release(t.assets, image); /* The billboard holds its own reference. */
    WPE_TEST_ASSERT(wpe_asset_is_valid(t.assets, image));

    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 48}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderStats stats;

    /* Frame 0, unlit cutout: exactly the image's red, in the middle of the view. */
    const WPE_Framebuffer* fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(1, stats.billboards_submitted);
    const uint32_t red = count_color(fb, 0xFFFF0000u);
    WPE_TEST_ASSERT(red > 100);
    WPE_TEST_ASSERT_EQ_UINT(0xFFFF0000u, fb->color[24 * 64 + 32]);
    /* Frame 1 is transparent: cut out entirely. */
    WPE_Billboard* live = wpe_ecs_get_component(ecs, sprite, WPE_COMP_BILLBOARD);
    live->frame = 1;
    fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(0, count_color(fb, 0xFFFF0000u));
    /* Additive: half the tint added to the black background over the same area. */
    live = wpe_ecs_get_component(ecs, sprite, WPE_COMP_BILLBOARD);
    live->frame = 0;
    live->blend = WPE_BILLBOARD_ADDITIVE;
    live->color = wpe_vec4(1, 1, 1, 0.5f);
    fb = render_scene(renderer, sr, ecs, camera, &stats);
    const WPE_Color half = fb->color[24 * 64 + 32];
    WPE_TEST_ASSERT(((half >> 16) & 0xFF) >= 126 && ((half >> 16) & 0xFF) <= 129 && (half & 0xFFFF) == 0);
    /* Lit: the default sun (the world has no lights) brightens it above ambient, never above the image. */
    live = wpe_ecs_get_component(ecs, sprite, WPE_COMP_BILLBOARD);
    live->blend = WPE_BILLBOARD_CUTOUT;
    live->color = wpe_vec4(1, 1, 1, 1);
    live->lit = true;
    fb = render_scene(renderer, sr, ecs, camera, &stats);
    const uint32_t lit_red = (fb->color[24 * 64 + 32] >> 16) & 0xFF;
    WPE_TEST_ASSERT(lit_red > 64 && lit_red < 255);
    /* Behind the camera: culled. Hidden: skipped. */
    live = wpe_ecs_get_component(ecs, sprite, WPE_COMP_BILLBOARD);
    live->lit = false;
    ((WPE_Transform*)wpe_ecs_get_component(ecs, sprite, WPE_COMP_TRANSFORM))->position = wpe_vec3(0, 0, 10);
    render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT(stats.billboards_submitted == 0 && stats.billboards_culled == 1);
    live->visible = false;
    render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT(stats.billboards_submitted == 0 && stats.billboards_culled == 0);

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    WPE_TEST_ASSERT(!wpe_asset_is_valid(t.assets, image));
    wpe_test_assets_destroy(&t);
}

/* ---- Particles -------------------------------------------------------------------------------------- */

static WPE_Entity spawn_emitter(WPE_Ecs* ecs, WPE_Vec3 position, const WPE_ParticleEmitter* settings) {
    const WPE_Entity e = wpe_ecs_spawn(ecs);
    WPE_Transform t = wpe_transform_identity();
    t.position = position;
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, e, WPE_COMP_TRANSFORM, &t, NULL));
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, e, WPE_COMP_PARTICLES, settings, NULL));
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    return e;
}

static const WPE_ParticleEmitter* emitter_of(WPE_Ecs* ecs, WPE_Entity e) {
    return wpe_ecs_get_component(ecs, e, WPE_COMP_PARTICLES);
}

static void test_graphics_particles_emit_and_expire(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_ParticleEmitter settings = wpe_particle_emitter_default();
    settings.rate = 10.0f;
    const WPE_Entity steady = spawn_emitter(ecs, wpe_vec3(0, 0, 0), &settings);
    /* A one-shot: a burst of 4, half a second of emission, no loop. */
    settings.rate = 0.0f;
    settings.burst = 4;
    settings.duration = 0.5f;
    settings.loop = false;
    const WPE_Entity once = spawn_emitter(ecs, wpe_vec3(0, 0, 0), &settings);
    settings.loop = true;
    const WPE_Entity cycles = spawn_emitter(ecs, wpe_vec3(0, 0, 0), &settings);
    settings.max_particles = 3;
    settings.burst = 10;
    const WPE_Entity capped = spawn_emitter(ecs, wpe_vec3(0, 0, 0), &settings);

    WPE_TEST_ASSERT_OK(wpe_particles_update(ecs, NULL, 0.25f));
    WPE_TEST_ASSERT_EQ_UINT(2, emitter_of(ecs, steady)->count); /* 2.5 owed: 2 now, half carried over. */
    WPE_TEST_ASSERT_EQ_UINT(4, emitter_of(ecs, once)->count);
    WPE_TEST_ASSERT_EQ_UINT(4, emitter_of(ecs, cycles)->count);
    WPE_TEST_ASSERT_EQ_UINT(3, emitter_of(ecs, capped)->count); /* At most max_particles. */
    WPE_TEST_ASSERT_OK(wpe_particles_update(ecs, NULL, 0.3f));
    WPE_TEST_ASSERT_EQ_UINT(5, emitter_of(ecs, steady)->count);
    /* At 0.55 seconds the one-shot stopped (its particles live on) and the loop burst again. */
    WPE_TEST_ASSERT(!emitter_of(ecs, once)->playing);
    WPE_TEST_ASSERT_EQ_UINT(4, emitter_of(ecs, once)->count);
    WPE_TEST_ASSERT_EQ_UINT(8, emitter_of(ecs, cycles)->count);
    /* A second later the first particles (1 second of life) are gone. */
    WPE_TEST_ASSERT_OK(wpe_particles_update(ecs, NULL, 0.5f));
    WPE_TEST_ASSERT_OK(wpe_particles_update(ecs, NULL, 0.5f));
    WPE_TEST_ASSERT_EQ_UINT(0, emitter_of(ecs, once)->count);
    WPE_TEST_ASSERT_EQ_UINT(10, emitter_of(ecs, steady)->count); /* A steady state of rate x lifetime. */

    /* Emitting on demand, clearing, restarting. */
    WPE_TEST_ASSERT_EQ_UINT(2, wpe_particles_emit(ecs, once, 2));
    WPE_TEST_ASSERT_EQ_UINT(2, emitter_of(ecs, once)->count);
    wpe_particles_clear(ecs, once);
    WPE_TEST_ASSERT(emitter_of(ecs, once)->count == 0 && !emitter_of(ecs, once)->playing);
    wpe_particles_restart(ecs, once);
    WPE_TEST_ASSERT_OK(wpe_particles_update(ecs, NULL, 0.1f));
    WPE_TEST_ASSERT(emitter_of(ecs, once)->playing && emitter_of(ecs, once)->count == 4);
    /* The editor's preview plays a stopped emitter without changing its settings. */
    wpe_particles_clear(ecs, once);
    ((WPE_ParticleEmitter*)wpe_ecs_get_component(ecs, once, WPE_COMP_PARTICLES))->playing = false;
    WPE_TEST_ASSERT_OK(wpe_particles_preview(ecs, once, 0.1f));
    WPE_TEST_ASSERT_EQ_UINT(4, emitter_of(ecs, once)->count);
    WPE_TEST_ASSERT(!emitter_of(ecs, once)->playing && !emitter_of(ecs, once)->loop);
    /* An emitter copied from a live one shares none of its particles. */
    const WPE_Entity copy = spawn_emitter(ecs, wpe_vec3(0, 0, 0), emitter_of(ecs, steady));
    WPE_TEST_ASSERT(emitter_of(ecs, copy)->count == 0 && emitter_of(ecs, copy)->particles == NULL);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

static void test_graphics_particles_move(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_ParticleEmitter settings = wpe_particle_emitter_default();
    settings.rate = 0.0f;
    settings.speed_min = settings.speed_max = 2.0f;
    settings.spread = 0.0f;
    settings.direction = wpe_vec3(0, 1, 0);
    /* World space, from an emitter at (5, 0, 0) turned a quarter about Z: "up" leaves along -X. */
    const WPE_Entity turned = wpe_ecs_spawn(ecs);
    WPE_Transform tr = wpe_transform_identity();
    tr.position = wpe_vec3(5, 0, 0);
    tr.rotation = wpe_quat_from_axis_angle(wpe_vec3(0, 0, 1), WPE_PI * 0.5f);
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, turned, WPE_COMP_TRANSFORM, &tr, NULL));
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, turned, WPE_COMP_PARTICLES, &settings, NULL));
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_particles_emit(ecs, turned, 1));
    const WPE_Particle* p = &emitter_of(ecs, turned)->particles[0];
    assert_vec3(wpe_vec3(5, 0, 0), p->position);
    assert_vec3(wpe_vec3(-2, 0, 0), p->velocity);
    /* Gravity and drag: velocity first, then position, per step. */
    ((WPE_ParticleEmitter*)wpe_ecs_get_component(ecs, turned, WPE_COMP_PARTICLES))->gravity =
        wpe_vec3(0, -10, 0);
    WPE_TEST_ASSERT_OK(wpe_particles_update(ecs, NULL, 0.1f));
    p = &emitter_of(ecs, turned)->particles[0];
    assert_vec3(wpe_vec3(-2, -1, 0), p->velocity);
    assert_vec3(wpe_vec3(4.8f, -0.1f, 0), p->position);
    /* Moved and emitted before the transforms update: from where it is now, not where it was. */
    ((WPE_Transform*)wpe_ecs_get_component(ecs, turned, WPE_COMP_TRANSFORM))->position = wpe_vec3(9, 1, 0);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_particles_emit(ecs, turned, 1));
    assert_vec3(wpe_vec3(9, 1, 0), emitter_of(ecs, turned)->particles[1].position);
    assert_vec3(wpe_vec3(-2, 0, 0), emitter_of(ecs, turned)->particles[1].velocity);

    /* Local space: particles keep their place relative to the emitter, so moving it moves them. */
    settings.world_space = false;
    const WPE_Entity local = spawn_emitter(ecs, wpe_vec3(0, 3, 0), &settings);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_particles_emit(ecs, local, 1));
    assert_vec3(wpe_vec3(0, 0, 0), emitter_of(ecs, local)->particles[0].position);
    assert_vec3(wpe_vec3(0, 2, 0), emitter_of(ecs, local)->particles[0].velocity);
    /* Spawn shapes keep to their volume. */
    settings.shape = WPE_PARTICLES_BOX;
    settings.shape_size = wpe_vec3(2, 0, 4);
    const WPE_Entity box = spawn_emitter(ecs, wpe_vec3(0, 0, 0), &settings);
    WPE_TEST_ASSERT_EQ_UINT(100, wpe_particles_emit(ecs, box, 100));
    for (uint32_t i = 0; i < 100; ++i) {
        const WPE_Vec3 at = emitter_of(ecs, box)->particles[i].position;
        WPE_TEST_ASSERT(fabsf(at.x) <= 1.0f && at.y == 0.0f && fabsf(at.z) <= 2.0f);
    }
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* The other spawn shapes keep to their surfaces and fill them; the curve spreads evenly by length. */
static void test_graphics_particles_spawn_shapes(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_ParticleEmitter settings = wpe_particle_emitter_default();
    settings.rate = 0.0f;
    settings.max_particles = 1000;
    settings.world_space = false;
    settings.seed = 7;
    settings.shape_size = wpe_vec3(2, 5, 5); /* Only x counts for these shapes. */
    const WPE_ParticleShape shapes[] = {WPE_PARTICLES_HEMISPHERE, WPE_PARTICLES_DISK, WPE_PARTICLES_DISK_EDGE,
                                        WPE_PARTICLES_LINE};
    for (size_t s = 0; s < sizeof shapes / sizeof shapes[0]; ++s) {
        settings.shape = shapes[s];
        const WPE_Entity e = spawn_emitter(ecs, wpe_vec3(0, 0, 0), &settings);
        WPE_TEST_ASSERT_EQ_UINT(1000, wpe_particles_emit(ecs, e, 1000));
        uint32_t inner = 0, outer = 0, negative_x = 0, negative_z = 0;
        for (uint32_t i = 0; i < 1000; ++i) {
            const WPE_Vec3 at = emitter_of(ecs, e)->particles[i].position;
            /* A line is shape_size.x long in all, so twice its distance from the middle compares the same. */
            const float radius =
                shapes[s] == WPE_PARTICLES_LINE ? 2.0f * wpe_vec3_length(at) : wpe_vec3_length(at);
            WPE_TEST_ASSERT(radius <= 2.0f + 1e-4f);
            inner += radius < 1.0f;
            outer += radius > 1.9f;
            negative_x += at.x < 0.0f;
            negative_z += at.z < 0.0f;
            switch (shapes[s]) {
            case WPE_PARTICLES_HEMISPHERE:
                WPE_TEST_ASSERT(at.y >= 0.0f);
                break;
            case WPE_PARTICLES_DISK:
                WPE_TEST_ASSERT(at.y == 0.0f);
                break;
            case WPE_PARTICLES_DISK_EDGE:
                WPE_TEST_ASSERT(at.y == 0.0f && fabsf(radius - 2.0f) < 1e-4f);
                break;
            default:
                WPE_TEST_ASSERT(at.y == 0.0f && at.z == 0.0f);
                break;
            }
        }
        /* Both sides, and the inside as much as uniform filling makes it (a ball's inner half radius holds an
         * eighth, a disk's a quarter, a line's half). */
        WPE_TEST_ASSERT(negative_x > 400 && negative_x < 600);
        if (shapes[s] != WPE_PARTICLES_LINE) WPE_TEST_ASSERT(negative_z > 400 && negative_z < 600);
        const uint32_t expected_inner[] = {125, 250, 0, 500};
        WPE_TEST_ASSERT(inner >= expected_inner[s] * 7 / 10 && inner <= expected_inner[s] * 13 / 10);
        WPE_TEST_ASSERT(outer > 20);
    }

    /* A curve that rushes at its end by parameter (x = 4 t^3): by length, half the particles are in the
     * first half (by parameter it would be 79%). */
    settings.shape = WPE_PARTICLES_CURVE;
    settings.curve[0] = settings.curve[1] = settings.curve[2] = wpe_vec3(0, 0, 0);
    settings.curve[3] = wpe_vec3(4, 0, 0);
    const WPE_Entity line = spawn_emitter(ecs, wpe_vec3(0, 0, 0), &settings);
    WPE_TEST_ASSERT_EQ_UINT(1000, wpe_particles_emit(ecs, line, 1000));
    uint32_t first_half = 0;
    for (uint32_t i = 0; i < 1000; ++i) {
        const WPE_Vec3 at = emitter_of(ecs, line)->particles[i].position;
        WPE_TEST_ASSERT(at.x >= 0.0f && at.x <= 4.0f + 1e-4f && at.y == 0.0f && at.z == 0.0f);
        first_half += at.x < 2.0f;
    }
    WPE_TEST_ASSERT(first_half > 430 && first_half < 570);
    /* The default (a slash's crescent): every particle lies on the curve. */
    settings.curve[0] = wpe_vec3(-0.6f, 0.0f, 0.0f);
    settings.curve[1] = wpe_vec3(-0.3f, 0.45f, 0.0f);
    settings.curve[2] = wpe_vec3(0.3f, 0.45f, 0.0f);
    settings.curve[3] = wpe_vec3(0.6f, 0.0f, 0.0f);
    WPE_Slash slash = wpe_slash_default();
    for (int i = 0; i < 4; ++i)
        WPE_TEST_ASSERT(wpe_vec3_length(wpe_vec3_sub(slash.points[i], settings.curve[i])) < 1e-6f);
    const WPE_Entity arc = spawn_emitter(ecs, wpe_vec3(0, 0, 0), &settings);
    WPE_TEST_ASSERT_EQ_UINT(200, wpe_particles_emit(ecs, arc, 200));
    for (uint32_t i = 0; i < 200; ++i) {
        const WPE_Vec3 at = emitter_of(ecs, arc)->particles[i].position;
        float nearest = 1e9f;
        for (int k = 0; k <= 400; ++k)
            nearest =
                fminf(nearest, wpe_vec3_length(wpe_vec3_sub(at, wpe_slash_point(&slash, (float)k / 400))));
        WPE_TEST_ASSERT(nearest < 0.01f && at.z == 0.0f);
    }
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* `flutter` sways particles sideways (X, and Z half as much) without touching their velocity; each starts
 * at its own point of the sway, and an emitter without it moves particles exactly as before. */
static void test_graphics_particles_flutter(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_ParticleEmitter settings = wpe_particle_emitter_default();
    settings.rate = 0.0f;
    settings.spread = 0.0f;
    settings.direction = wpe_vec3(0, -1, 0);
    settings.speed_min = settings.speed_max = 1.0f;
    settings.lifetime_min = settings.lifetime_max = 10.0f;
    settings.shape = WPE_PARTICLES_POINT;
    const WPE_Entity still = spawn_emitter(ecs, wpe_vec3(0, 0, 0), &settings);
    settings.flutter = 2.0f;
    settings.flutter_rate = 0.5f;
    const WPE_Entity fluttering = spawn_emitter(ecs, wpe_vec3(0, 0, 0), &settings);
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    WPE_TEST_ASSERT_EQ_UINT(50, wpe_particles_emit(ecs, still, 50));
    WPE_TEST_ASSERT_EQ_UINT(50, wpe_particles_emit(ecs, fluttering, 50));
    float max_x = 0.0f, max_z = 0.0f, min_x = 0.0f;
    for (int step = 0; step < 60; ++step) {
        WPE_TEST_ASSERT_OK(wpe_particles_update(ecs, NULL, 1.0f / 30.0f));
        for (uint32_t i = 0; i < 50; ++i) {
            const WPE_Particle* a = &emitter_of(ecs, still)->particles[i];
            const WPE_Particle* b = &emitter_of(ecs, fluttering)->particles[i];
            WPE_TEST_ASSERT(a->position.x == 0.0f && a->position.z == 0.0f);
            WPE_TEST_ASSERT(fabsf(a->position.y - b->position.y) < 1e-4f);   /* Falls just the same... */
            WPE_TEST_ASSERT(b->velocity.x == 0.0f && b->velocity.z == 0.0f); /* ...its velocity untouched. */
            /* A sway of speed 2 at 0.5 Hz reaches at most 2 / (pi * 0.5) ~ 1.27 m either way of its start
             * (twice that from a start at one end): never far. */
            WPE_TEST_ASSERT(fabsf(b->position.x) < 2.6f && fabsf(b->position.z) < 2.6f);
            max_x = fmaxf(max_x, b->position.x);
            min_x = fminf(min_x, b->position.x);
            max_z = fmaxf(max_z, fabsf(b->position.z));
        }
    }
    WPE_TEST_ASSERT(max_x > 1.0f && min_x < -1.0f); /* Both ways, from different starts. */
    WPE_TEST_ASSERT(max_z > 0.4f && max_z < max_x);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* Leaves: the wind carries them (more in gusts), they flip as they fall, come to rest at `land_y` and each
 * shows its own frame of the sheet. */
static void test_graphics_particles_leaves(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_ParticleEmitter settings = wpe_particle_emitter_default();
    settings.rate = 0.0f;
    settings.spread = 0.0f;
    settings.direction = wpe_vec3(0, -1, 0);
    settings.speed_min = settings.speed_max = 1.0f;
    settings.lifetime_min = settings.lifetime_max = 20.0f;
    settings.shape = WPE_PARTICLES_POINT;
    settings.columns = 4;
    settings.rows = 2;
    const WPE_Entity still = spawn_emitter(ecs, wpe_vec3(0, 5, 0), &settings);
    settings.wind = 2.0f;
    settings.tumble_min = 0.5f;
    settings.tumble_max = 1.0f;
    settings.land = true;
    settings.land_y = 1.0f;
    settings.random_frame = true;
    const WPE_Entity leaves = spawn_emitter(ecs, wpe_vec3(0, 5, 0), &settings);
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    WPE_TEST_ASSERT_EQ_UINT(40, wpe_particles_emit(ecs, still, 40));
    WPE_TEST_ASSERT_EQ_UINT(40, wpe_particles_emit(ecs, leaves, 40));
    bool frames[8] = {0};
    bool both_ways = false, positive = false;
    for (uint32_t i = 0; i < 40; ++i) {
        const WPE_Particle* p = &emitter_of(ecs, leaves)->particles[i];
        WPE_TEST_ASSERT(p->frame < 8);
        frames[p->frame] = true;
        const float turns = fabsf(p->tumble_rate) / (2.0f * WPE_PI);
        WPE_TEST_ASSERT(turns >= 0.5f - 1e-5f && turns <= 1.0f + 1e-5f);
        both_ways |= p->tumble_rate < 0.0f;
        positive |= p->tumble_rate > 0.0f;
    }
    uint32_t used = 0;
    for (int i = 0; i < 8; ++i)
        used += frames[i];
    WPE_TEST_ASSERT_MSG(used >= 6 && both_ways && positive, "%u frames used", used);
    /* A wind toward +X at strength 0.5: up to 0.5 x 2 = 1 m/s at the gusts' peaks, a quarter of it between.
     */
    WPE_WindSettings wind = wpe_wind_default();
    wind.direction = (WPE_Vec2){.x = 2.0f, .y = 0.0f}; /* (Normalized when used.) */
    wind.strength = 0.5f;
    const float dt = 1.0f / 30.0f;
    for (int step = 0; step < 30; ++step) {
        WPE_TEST_ASSERT_OK(wpe_particles_update_in_wind(ecs, NULL, dt, &wind));
        wind.time += dt;
    }
    for (uint32_t i = 0; i < 40; ++i) {
        const WPE_Particle* a = &emitter_of(ecs, still)->particles[i];
        const WPE_Particle* b = &emitter_of(ecs, leaves)->particles[i];
        WPE_TEST_ASSERT(a->position.x == 0.0f); /* No `wind`: the wind doesn't touch it. */
        WPE_TEST_ASSERT_MSG(b->position.x >= 0.25f - 1e-3f && b->position.x <= 1.0f + 1e-3f, "drifted %g",
                            (double)b->position.x);
        WPE_TEST_ASSERT(b->position.z == 0.0f && !b->landed);
    }
    /* Falling at 1 m/s from 5 m, they reach the ground at 1 m after 4 s and stay there; the rest fall on. */
    for (int step = 0; step < 120; ++step)
        WPE_TEST_ASSERT_OK(wpe_particles_update_in_wind(ecs, NULL, dt, &wind));
    const float x = emitter_of(ecs, leaves)->particles[0].position.x;
    const float tumble = emitter_of(ecs, leaves)->particles[0].tumble;
    for (int step = 0; step < 30; ++step)
        WPE_TEST_ASSERT_OK(wpe_particles_update_in_wind(ecs, NULL, dt, &wind));
    for (uint32_t i = 0; i < 40; ++i) {
        const WPE_Particle* b = &emitter_of(ecs, leaves)->particles[i];
        WPE_TEST_ASSERT(b->landed && b->position.y == 1.0f);
        WPE_TEST_ASSERT(emitter_of(ecs, still)->particles[i].position.y < -0.5f);
    }
    WPE_TEST_ASSERT(emitter_of(ecs, leaves)->particles[0].position.x == x);  /* At rest: no drift... */
    WPE_TEST_ASSERT(emitter_of(ecs, leaves)->particles[0].tumble == tumble); /* ...and no flipping. */
    /* Without the wind given (plain update), nothing drifts. */
    ((WPE_ParticleEmitter*)wpe_ecs_get_component(ecs, leaves, WPE_COMP_PARTICLES))->land = false;
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_particles_emit(ecs, leaves, 1));
    const float before = emitter_of(ecs, leaves)->particles[40].position.x;
    WPE_TEST_ASSERT_OK(wpe_particles_update(ecs, NULL, 0.5f));
    WPE_TEST_ASSERT(emitter_of(ecs, leaves)->particles[40].position.x == before);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* Debris dropped or thrown over level ground at height 1, `along` meters per second sideways. */
static WPE_ParticleEmitter debris_settings(float along, float bounce, float friction) {
    WPE_ParticleEmitter settings = wpe_particle_emitter_default();
    settings.rate = 0.0f;
    settings.spread = 0.0f;
    settings.direction = wpe_vec3(1, 0, 0);
    settings.speed_min = settings.speed_max = along;
    settings.lifetime_min = settings.lifetime_max = 60.0f;
    settings.shape = WPE_PARTICLES_POINT;
    settings.gravity = wpe_vec3(0, -10, 0);
    settings.land = true;
    settings.land_y = 1.0f;
    settings.bounce = bounce;
    settings.friction = friction;
    return settings;
}

/* `bounce`: debris jumps lower each time, slides, stops, and tips onto a flat side. */
static void test_graphics_particles_bounce(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_ParticleEmitter settings = debris_settings(2.0f, 0.5f, 0.0f);
    settings.spin_min = settings.spin_max = 7.0f;
    settings.tumble_min = settings.tumble_max = 1.3f;
    settings.random_rotation = true;
    const WPE_Entity ice = spawn_emitter(ecs, wpe_vec3(0, 3, 0), &settings);
    settings.friction = 0.4f;
    const WPE_Entity stones = spawn_emitter(ecs, wpe_vec3(0, 3, 0), &settings);
    WPE_TEST_ASSERT_EQ_UINT(20, wpe_particles_emit(ecs, ice, 20));
    WPE_TEST_ASSERT_EQ_UINT(20, wpe_particles_emit(ecs, stones, 20));
    float peak[2][20] = {{0}}, second[20] = {0}, before[20] = {0};
    int hits[20] = {0};
    bool differ = false;
    for (int step = 0; step < 1200; ++step) {
        for (uint32_t i = 0; i < 20; ++i)
            before[i] = emitter_of(ecs, stones)->particles[i].velocity.y;
        WPE_TEST_ASSERT_OK(wpe_particles_update(ecs, NULL, 1.0f / 240.0f));
        for (uint32_t i = 0; i < 20; ++i) {
            const WPE_Particle* p = &emitter_of(ecs, stones)->particles[i];
            WPE_TEST_ASSERT(p->position.y >= 1.0f); /* Never under the ground. */
            if (p->velocity.y > 0.0f && before[i] < 0.0f) ++hits[i];
            if (hits[i] == 1) peak[0][i] = fmaxf(peak[0][i], p->position.y - 1.0f);
            if (hits[i] == 2) second[i] = fmaxf(second[i], p->position.y - 1.0f);
        }
    }
    for (uint32_t i = 0; i < 20; ++i) {
        const WPE_Particle* p = &emitter_of(ecs, stones)->particles[i];
        /* Up at b times the speed is b^2 times the height: 2 m x (0.3..0.5)^2, then that again. */
        WPE_TEST_ASSERT(p->bounce >= 0.3f - 1e-5f && p->bounce <= 0.5f + 1e-5f);
        differ |= fabsf(p->bounce - emitter_of(ecs, stones)->particles[0].bounce) > 0.02f;
        const float share = p->bounce * p->bounce;
        WPE_TEST_ASSERT_MSG(fabsf(peak[0][i] - 2.0f * share) < 0.03f, "peak %g for bounce %g",
                            (double)peak[0][i], (double)p->bounce);
        WPE_TEST_ASSERT(hits[i] >= 2 && fabsf(second[i] - 2.0f * share * share) < 0.03f);
        /* At rest on the ground, on a flat side: plain squares on a quarter turn, flat to the viewer. */
        WPE_TEST_ASSERT(p->landed && p->position.y == 1.0f && wpe_vec3_length(p->velocity) == 0.0f);
        const float quarter = p->rotation / (0.5f * WPE_PI), flip = p->tumble / WPE_PI;
        WPE_TEST_ASSERT(fabsf(quarter - roundf(quarter)) < 1e-3f && fabsf(flip - roundf(flip)) < 1e-3f);
        /* Without friction nothing slows it along the ground: it slides on forever. */
        const WPE_Particle* q = &emitter_of(ecs, ice)->particles[i];
        WPE_TEST_ASSERT(!q->landed && q->position.y == 1.0f && fabsf(q->velocity.x - 2.0f) < 1e-4f);
    }
    WPE_TEST_ASSERT(differ); /* Each piece bounces a little differently. */
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* How far debris slides doesn't depend on the frame rate: v^2 / (2 x friction x gravity), as real friction.
 */
static void test_graphics_particles_slide(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_ParticleEmitter settings = debris_settings(4.0f, 0.3f, 0.4f);
    const int rates[] = {30, 60, 240};
    for (size_t r = 0; r < 3; ++r) {
        const WPE_Entity e = spawn_emitter(ecs, wpe_vec3(0, 1, 0), &settings); /* On the ground already. */
        WPE_TEST_ASSERT_EQ_UINT(8, wpe_particles_emit(ecs, e, 8));
        for (int step = 0; step < 3 * rates[r]; ++step)
            WPE_TEST_ASSERT_OK(wpe_particles_update(ecs, NULL, 1.0f / (float)rates[r]));
        for (uint32_t i = 0; i < 8; ++i) {
            const WPE_Particle* p = &emitter_of(ecs, e)->particles[i];
            WPE_TEST_ASSERT_MSG(p->landed && fabsf(p->position.x - 2.0f) < 0.1f, "slid %g m at %d fps",
                                (double)p->position.x, rates[r]);
        }
        WPE_TEST_ASSERT_OK(wpe_ecs_despawn(ecs, e));
    }
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* `land_local`: the ground goes with the emitter, for what it emits from then on. `size_vary`: random sizes.
 * Emitters without the new settings draw the same random numbers as before. */
static void test_graphics_particles_debris_settings(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_ParticleEmitter settings = debris_settings(1.0f, 0.4f, 0.5f);
    settings.land_y = -0.5f;
    settings.land_local = true;
    settings.size_vary = 0.6f;
    const WPE_Entity e = spawn_emitter(ecs, wpe_vec3(0, 7, 0), &settings);
    WPE_TEST_ASSERT_EQ_UINT(30, wpe_particles_emit(ecs, e, 30));
    ((WPE_Transform*)wpe_ecs_get_component(ecs, e, WPE_COMP_TRANSFORM))->position = wpe_vec3(0, -4, 0);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_particles_emit(ecs, e, 1));
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    for (int step = 0; step < 240; ++step)
        WPE_TEST_ASSERT_OK(wpe_particles_update(ecs, NULL, 1.0f / 60.0f));
    float smallest = 1.0f, largest = 0.0f;
    for (uint32_t i = 0; i < 31; ++i) {
        const WPE_Particle* p = &emitter_of(ecs, e)->particles[i];
        WPE_TEST_ASSERT(p->landed && p->position.y == (i < 30 ? 6.5f : -4.5f));
        smallest = fminf(smallest, p->scale);
        largest = fmaxf(largest, p->scale);
    }
    WPE_TEST_ASSERT(smallest >= 0.4f && smallest < 0.55f && largest > 0.85f && largest <= 1.0f);

    settings = wpe_particle_emitter_default();
    settings.rate = 0.0f;
    settings.seed = 7;
    const WPE_Entity plain = spawn_emitter(ecs, wpe_vec3(0, 0, 0), &settings);
    settings.land = true;
    settings.land_y = -100.0f;
    settings.land_local = true;
    settings.friction = 2.0f; /* (Only `bounce` and `size_vary` draw numbers.) */
    const WPE_Entity other = spawn_emitter(ecs, wpe_vec3(0, 0, 0), &settings);
    WPE_TEST_ASSERT_EQ_UINT(10, wpe_particles_emit(ecs, plain, 10));
    WPE_TEST_ASSERT_EQ_UINT(10, wpe_particles_emit(ecs, other, 10));
    for (uint32_t i = 0; i < 10; ++i) {
        const WPE_Particle* a = &emitter_of(ecs, plain)->particles[i];
        const WPE_Particle* b = &emitter_of(ecs, other)->particles[i];
        WPE_TEST_ASSERT(a->scale == 1.0f && b->scale == 1.0f && a->bounce == 0.0f && b->bounce == 0.0f);
        WPE_TEST_ASSERT(a->velocity.x == b->velocity.x && a->velocity.y == b->velocity.y);
    }
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* `outward` aims each particle away from the emitter's origin; sphere_edge spawns on the surface. */
static void test_graphics_particles_burst_outward(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_ParticleEmitter settings = wpe_particle_emitter_default();
    settings.rate = 0.0f;
    settings.spread = 0.0f;
    settings.outward = true;
    settings.speed_min = settings.speed_max = 3.0f;
    settings.shape_size = wpe_vec3(1.5f, 1, 1);
    const WPE_ParticleShape shapes[] = {WPE_PARTICLES_DISK_EDGE, WPE_PARTICLES_SPHERE_EDGE};
    for (size_t s = 0; s < 2; ++s) {
        settings.shape = shapes[s];
        /* Turned and moved: velocities turn with the emitter and point away from its position. */
        const WPE_Entity e = spawn_emitter(ecs, wpe_vec3(5, 0, 0), &settings);
        WPE_Transform* transform = wpe_ecs_get_component(ecs, e, WPE_COMP_TRANSFORM);
        transform->rotation = wpe_quat_from_axis_angle(wpe_vec3(1, 0, 0), 0.5f * WPE_PI);
        WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
        WPE_TEST_ASSERT_EQ_UINT(200, wpe_particles_emit(ecs, e, 200));
        uint32_t below = 0;
        for (uint32_t i = 0; i < 200; ++i) {
            const WPE_Particle* p = &emitter_of(ecs, e)->particles[i];
            const WPE_Vec3 from_center = wpe_vec3_sub(p->position, wpe_vec3(5, 0, 0));
            WPE_TEST_ASSERT(fabsf(wpe_vec3_length(from_center) - 1.5f) < 1e-4f);
            WPE_TEST_ASSERT(fabsf(wpe_vec3_length(p->velocity) - 3.0f) < 1e-3f);
            WPE_TEST_ASSERT(wpe_vec3_dot(wpe_vec3_normalize(from_center), wpe_vec3_normalize(p->velocity)) >
                            0.9999f);
            if (shapes[s] == WPE_PARTICLES_DISK_EDGE) WPE_TEST_ASSERT(fabsf(p->position.z) < 1e-4f);
            below += p->position.y < 0.0f;
        }
        WPE_TEST_ASSERT(below > 60 && below < 140); /* All the way round. */
    }
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* An attractor pulls particles to its point (in the emitter's space) and swallows those that reach it; a
 * negative attraction pushes them away. */
static void test_graphics_particles_attractor(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_ParticleEmitter settings = wpe_particle_emitter_default();
    settings.rate = 0.0f;
    settings.lifetime_min = settings.lifetime_max = 10.0f;
    settings.speed_min = settings.speed_max = 0.0f;
    settings.shape = WPE_PARTICLES_SPHERE_EDGE;
    settings.shape_size = wpe_vec3(2, 1, 1);
    settings.attractor = wpe_vec3(0, 1, 0);
    settings.attraction = 8.0f;
    /* World space: the attractor goes with the emitter (at 3, 0, 0 here). */
    const WPE_Entity pulled = spawn_emitter(ecs, wpe_vec3(3, 0, 0), &settings);
    WPE_TEST_ASSERT_EQ_UINT(50, wpe_particles_emit(ecs, pulled, 50));
    const WPE_Vec3 point = wpe_vec3(3, 1, 0);
    float before = 0.0f, after = 0.0f;
    for (uint32_t i = 0; i < 50; ++i)
        before += wpe_vec3_length(wpe_vec3_sub(emitter_of(ecs, pulled)->particles[i].position, point));
    WPE_TEST_ASSERT_OK(wpe_particles_update(ecs, NULL, 0.1f));
    for (uint32_t i = 0; i < 50; ++i)
        after += wpe_vec3_length(wpe_vec3_sub(emitter_of(ecs, pulled)->particles[i].position, point));
    WPE_TEST_ASSERT(after < before - 50 * 0.5f * 8.0f * 0.01f * 0.9f); /* About a t^2 / 2 closer each. */
    /* With a radius, every particle is swallowed on its way in (none swings back out). */
    WPE_ParticleEmitter* live = wpe_ecs_get_component(ecs, pulled, WPE_COMP_PARTICLES);
    live->attractor_radius = 0.05f;
    for (int step = 0; step < 60 && emitter_of(ecs, pulled)->count > 0; ++step)
        WPE_TEST_ASSERT_OK(wpe_particles_update(ecs, NULL, 1.0f / 30.0f));
    WPE_TEST_ASSERT_EQ_UINT(0, emitter_of(ecs, pulled)->count);

    /* Pushing: everything moves away. */
    settings.attraction = -8.0f;
    settings.world_space = false;
    const WPE_Entity pushed = spawn_emitter(ecs, wpe_vec3(0, 0, 0), &settings);
    WPE_TEST_ASSERT_EQ_UINT(50, wpe_particles_emit(ecs, pushed, 50));
    float distances[50];
    for (uint32_t i = 0; i < 50; ++i)
        distances[i] =
            wpe_vec3_length(wpe_vec3_sub(emitter_of(ecs, pushed)->particles[i].position, wpe_vec3(0, 1, 0)));
    WPE_TEST_ASSERT_OK(wpe_particles_update(ecs, NULL, 0.1f));
    for (uint32_t i = 0; i < 50; ++i)
        WPE_TEST_ASSERT(wpe_vec3_length(wpe_vec3_sub(emitter_of(ecs, pushed)->particles[i].position,
                                                     wpe_vec3(0, 1, 0))) > distances[i]);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* The same seed gives the same particles, and worker threads change nothing. */
static void test_graphics_particles_are_deterministic(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_JobSystem* jobs = NULL;
    WPE_TEST_ASSERT_OK(wpe_jobs_create(4, &jobs));
    WPE_ParticleEmitter settings = wpe_particle_emitter_default();
    settings.max_particles = 20000;
    settings.rate = 20000.0f;
    settings.burst = 10000;
    settings.lifetime_min = 0.2f;
    settings.lifetime_max = 2.0f;
    settings.spread = 1.0f;
    settings.gravity = wpe_vec3(0, -9.8f, 0);
    settings.drag = 0.3f;
    settings.seed = 42;
    WPE_Ecs* a = make_world(t.assets);
    WPE_Ecs* b = make_world(t.assets);
    const WPE_Entity ea = spawn_emitter(a, wpe_vec3(1, 2, 3), &settings);
    const WPE_Entity eb = spawn_emitter(b, wpe_vec3(1, 2, 3), &settings);
    for (int step = 0; step < 10; ++step) {
        WPE_TEST_ASSERT_OK(wpe_particles_update(a, NULL, 1.0f / 30.0f));
        WPE_TEST_ASSERT_OK(wpe_particles_update(b, jobs, 1.0f / 30.0f));
    }
    const WPE_ParticleEmitter* pa = emitter_of(a, ea);
    const WPE_ParticleEmitter* pb = emitter_of(b, eb);
    WPE_TEST_ASSERT(pa->count > 10000);
    WPE_TEST_ASSERT_EQ_UINT(pa->count, pb->count);
    WPE_TEST_ASSERT(memcmp(pa->particles, pb->particles, (size_t)pa->count * sizeof *pa->particles) == 0);
    wpe_ecs_destroy(a);
    wpe_ecs_destroy(b);
    wpe_jobs_destroy(jobs);
    wpe_test_assets_destroy(&t);
}

static void test_graphics_particles_draw(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 5), wpe_quat_identity());
    WPE_ParticleEmitter settings = wpe_particle_emitter_default();
    settings.rate = 0.0f;
    settings.speed_min = settings.speed_max = 0.0f;
    settings.size_start = settings.size_end = 1.0f;
    settings.color_start = settings.color_end = wpe_vec4(1, 0, 0, 1);
    settings.shape = WPE_PARTICLES_SPHERE;
    settings.shape_size = wpe_vec3(1, 1, 1);
    const WPE_Entity e = spawn_emitter(ecs, wpe_vec3(0, 0, 0), &settings);
    WPE_TEST_ASSERT_EQ_UINT(50, wpe_particles_emit(ecs, e, 50));

    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 48}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderStats stats;
    /* Alpha blended (sorted back to front): every particle in one draw, red over black. */
    const WPE_Framebuffer* fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(50, stats.particles_drawn);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_renderer_stats(renderer).draws);
    WPE_TEST_ASSERT(count_color(fb, 0xFFFF0000u) > 100);
    /* Cutout and additive draw the same particles. */
    ((WPE_ParticleEmitter*)wpe_ecs_get_component(ecs, e, WPE_COMP_PARTICLES))->blend = WPE_BILLBOARD_ADDITIVE;
    fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT(stats.particles_drawn == 50 && count_color(fb, 0xFFFF0000u) > 100);
    /* Out of view: the whole emitter is culled. */
    ((WPE_Transform*)wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM))->rotation =
        wpe_quat_from_axis_angle(wpe_vec3(0, 1, 0), WPE_PI);
    render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT(stats.particles_drawn == 0 && stats.particle_emitters_culled == 1);

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* The pixels of one color: their count and bounding box. */
typedef struct ColorBox {
    uint32_t count;
    int min_x, min_y, max_x, max_y;
} ColorBox;

static ColorBox color_box(const WPE_Framebuffer* fb, uint32_t color) {
    ColorBox box = {0, INT32_MAX, INT32_MAX, -1, -1};
    for (uint32_t y = 0; y < fb->height; ++y) {
        for (uint32_t x = 0; x < fb->width; ++x) {
            if (fb->color[y * fb->width + x] != color) continue;
            ++box.count;
            box.min_x = (int)x < box.min_x ? (int)x : box.min_x;
            box.max_x = (int)x > box.max_x ? (int)x : box.max_x;
            box.min_y = (int)y < box.min_y ? (int)y : box.min_y;
            box.max_y = (int)y > box.max_y ? (int)y : box.max_y;
        }
    }
    return box;
}

/* Debris lies on the ground at its full (varied) size; anything else that lands lies flattened there. */
static void test_graphics_particles_draw_debris(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 5), wpe_quat_identity());
    WPE_ParticleEmitter settings = debris_settings(0.0f, 0.3f, 0.5f);
    settings.land_y = 0.0f;
    settings.size_start = settings.size_end = 1.0f;
    settings.color_start = settings.color_end = wpe_vec4(1, 0, 0, 1);
    const WPE_Entity e = spawn_emitter(ecs, wpe_vec3(0, 0.5f, 0), &settings);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_particles_emit(ecs, e, 1));
    for (int step = 0; step < 120; ++step)
        WPE_TEST_ASSERT_OK(wpe_particles_update(ecs, NULL, 1.0f / 60.0f));
    WPE_TEST_ASSERT(emitter_of(ecs, e)->particles[0].landed);

    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 160, .height = 120}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderStats stats;
    /* The ground's height is the middle row (60). */
    const ColorBox lying = color_box(render_scene(renderer, sr, ecs, camera, &stats), 0xFFFF0000u);
    const int width = lying.max_x - lying.min_x + 1, height = lying.max_y - lying.min_y + 1;
    WPE_TEST_ASSERT_MSG(width > 10 && abs(width - height) <= 1 && abs(lying.max_y - 59) <= 1,
                        "%d x %d down to %d", width, height, lying.max_y);
    WPE_ParticleEmitter* live = wpe_ecs_get_component(ecs, e, WPE_COMP_PARTICLES);
    live->particles[0].scale = 0.5f; /* Half the size, still on the ground. */
    const ColorBox half = color_box(render_scene(renderer, sr, ecs, camera, &stats), 0xFFFF0000u);
    WPE_TEST_ASSERT(abs(2 * (half.max_x - half.min_x + 1) - width) <= 2 && abs(half.max_y - 59) <= 1);
    live->particles[0].scale = 1.0f;
    live->bounce = 0.0f; /* A leaf: flat. */
    const ColorBox leaf = color_box(render_scene(renderer, sr, ecs, camera, &stats), 0xFFFF0000u);
    WPE_TEST_ASSERT(2 * (leaf.max_y - leaf.min_y + 1) < height && abs(leaf.max_y - 59) <= 1);

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* With `stretch`, a particle is a streak from its position back along its velocity; an emitter that isn't
 * in world space turns the velocity with itself. */
static void test_graphics_particles_stretch_into_streaks(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 5), wpe_quat_identity());
    WPE_ParticleEmitter settings = wpe_particle_emitter_default();
    settings.rate = 0.0f;
    settings.shape = WPE_PARTICLES_POINT;
    settings.direction = wpe_vec3(1, 0, 0);
    settings.spread = 0.0f;
    settings.speed_min = settings.speed_max = 4.0f;
    settings.size_start = settings.size_end = 0.2f;
    settings.color_start = settings.color_end = wpe_vec4(1, 0, 0, 1);
    settings.blend = WPE_BILLBOARD_CUTOUT;
    const WPE_Entity e = spawn_emitter(ecs, wpe_vec3(0, 0, 0), &settings);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_particles_emit(ecs, e, 1));

    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 64}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderStats stats;
    /* Without stretch: a small square in the middle. */
    ColorBox square = color_box(render_scene(renderer, sr, ecs, camera, &stats), 0xFFFF0000u);
    WPE_TEST_ASSERT(square.count > 0 && square.max_x - square.min_x <= 4 && square.max_y - square.min_y <= 4);
    /* Half a second of motion at 4 m/s: 2 m back to the left of the head, as thin as before. */
    WPE_ParticleEmitter* live = wpe_ecs_get_component(ecs, e, WPE_COMP_PARTICLES);
    live->stretch = 0.5f;
    ColorBox streak = color_box(render_scene(renderer, sr, ecs, camera, &stats), 0xFFFF0000u);
    WPE_TEST_ASSERT_EQ_UINT(1, stats.particles_drawn);
    WPE_TEST_ASSERT_MSG(streak.max_x - streak.min_x >= 8 * (square.max_x - square.min_x + 1) / 2,
                        "streak %d..%d", streak.min_x, streak.max_x);
    WPE_TEST_ASSERT(streak.max_y - streak.min_y <= square.max_y - square.min_y + 1);
    WPE_TEST_ASSERT(streak.max_x <= square.max_x + 1 && streak.min_x < square.min_x - 8);
    /* Facing the camera from either side: the same streak seen from behind. */
    WPE_Transform* view = wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM);
    view->position = wpe_vec3(0, 0, -5);
    view->rotation = wpe_quat_from_axis_angle(wpe_vec3(0, 1, 0), WPE_PI);
    ColorBox behind = color_box(render_scene(renderer, sr, ecs, camera, &stats), 0xFFFF0000u);
    WPE_TEST_ASSERT(behind.count > streak.count / 2 && behind.max_x - behind.min_x >= 8);
    view->position = wpe_vec3(0, 0, 5);
    view->rotation = wpe_quat_identity();
    /* Emitter-space particles: their velocity turns with the emitter, so a quarter turn stands it upright. */
    live = wpe_ecs_get_component(ecs, e, WPE_COMP_PARTICLES);
    live->world_space = false;
    ((WPE_Transform*)wpe_ecs_get_component(ecs, e, WPE_COMP_TRANSFORM))->rotation =
        wpe_quat_from_axis_angle(wpe_vec3(0, 0, 1), WPE_PI / 2);
    ColorBox upright = color_box(render_scene(renderer, sr, ecs, camera, &stats), 0xFFFF0000u);
    WPE_TEST_ASSERT(upright.max_y - upright.min_y >= 8 && upright.max_x - upright.min_x <= 4);
    /* Moving straight at the camera: no direction across it, so the plain square. */
    live = wpe_ecs_get_component(ecs, e, WPE_COMP_PARTICLES);
    live->world_space = true;
    live->particles[0].velocity = wpe_vec3(0, 0, 4);
    ColorBox head_on = color_box(render_scene(renderer, sr, ecs, camera, &stats), 0xFFFF0000u);
    WPE_TEST_ASSERT(head_on.count > 0 && head_on.max_x - head_on.min_x <= 4);
    WPE_TEST_ASSERT_OK(wpe_ecs_despawn(ecs, e));
    /* The image's top is at the head: red over blue, moving right, puts the red half on the right. */
    const uint32_t texels[2] = {0xFFFF0000u, 0xFF0000FFu}; /* Top row, bottom row. */
    WPE_Texture* texture = NULL;
    WPE_TEST_ASSERT_OK(
        wpe_texture_create(&(WPE_TextureDesc){.width = 1, .height = 2, .texels = texels}, &texture));
    WPE_AssetHandle image = WPE_ASSET_NONE;
    WPE_TEST_ASSERT_OK(wpe_asset_add(t.assets, WPE_ASSET_IMAGE, "test/streak", texture, &image));
    settings.image = image;
    settings.color_start = settings.color_end = wpe_vec4(1, 1, 1, 1);
    settings.stretch = 0.5f;
    const WPE_Entity imaged = spawn_emitter(ecs, wpe_vec3(0, 0, 0), &settings);
    wpe_asset_release(t.assets, image); /* The emitter holds its own reference. */
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_particles_emit(ecs, imaged, 1));
    const WPE_Framebuffer* fb = render_scene(renderer, sr, ecs, camera, &stats);
    const ColorBox head = color_box(fb, 0xFFFF0000u), tail = color_box(fb, 0xFF0000FFu);
    WPE_TEST_ASSERT(head.count > 4 && tail.count > 4);
    WPE_TEST_ASSERT_MSG(head.min_x >= tail.max_x - 1, "head %d..%d, tail %d..%d", head.min_x, head.max_x,
                        tail.min_x, tail.max_x);

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* ---- Trails ---------------------------------------------------------------------------------------- */

static WPE_Entity spawn_point(WPE_Ecs* ecs, WPE_Vec3 position) {
    const WPE_Entity e = wpe_ecs_spawn(ecs);
    WPE_Transform t = wpe_transform_identity();
    t.position = position;
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, e, WPE_COMP_TRANSFORM, &t, NULL));
    return e;
}

/* A trail records where its edges are each update while emitting, keeps a place for `lifetime`, and draws a
 * ribbon between the edges through the recent places; a copy starts with none. */
static void test_graphics_trail_records_and_draws(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 5), wpe_quat_identity());
    const WPE_Entity base = spawn_point(ecs, wpe_vec3(-1.5f, 0, 0));
    const WPE_Entity tip = spawn_point(ecs, wpe_vec3(-1.5f, 1.5f, 0));
    WPE_Trail settings = wpe_trail_default();
    settings.base = base;
    settings.tip = tip;
    settings.lifetime = 0.5f;
    settings.width_end = 1.0f;
    settings.color_start = settings.color_end = wpe_vec4(0, 1, 0, 1);
    settings.blend = WPE_BILLBOARD_CUTOUT;
    const WPE_Entity holder = spawn_point(ecs, wpe_vec3(0, 0, 0));
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, holder, WPE_COMP_TRAIL, &settings, NULL));

    /* The edges sweep to the right over ten updates: ten places, newest first. */
    for (int i = 0; i < 10; ++i) {
        ((WPE_Transform*)wpe_ecs_get_component(ecs, base, WPE_COMP_TRANSFORM))->position.x =
            -1.5f + 0.3f * (float)i;
        ((WPE_Transform*)wpe_ecs_get_component(ecs, tip, WPE_COMP_TRANSFORM))->position.x =
            -1.5f + 0.3f * (float)i;
        WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
        wpe_trail_update(ecs, 1.0f / 60.0f);
    }
    const WPE_Trail* trail = wpe_ecs_get_component(ecs, holder, WPE_COMP_TRAIL);
    WPE_TEST_ASSERT_EQ_UINT(10, trail->sample_count);
    WPE_TEST_ASSERT_NEAR(1.2, trail->samples[0].base.x, 1e-4);
    WPE_TEST_ASSERT_NEAR(-1.5, trail->samples[9].base.x, 1e-4);
    WPE_TEST_ASSERT(trail->samples[0].age < trail->samples[9].age);

    /* Drawn: one draw covering the swept band between y = 0 and 1.5, green. */
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 48}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderStats stats;
    const WPE_Framebuffer* fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_renderer_stats(renderer).draws);
    WPE_TEST_ASSERT(count_color(fb, 0xFF00FF00u) > 100);

    /* Not emitting, it ages away: nothing left after its lifetime, and nothing drawn. */
    ((WPE_Trail*)wpe_ecs_get_component(ecs, holder, WPE_COMP_TRAIL))->emitting = false;
    wpe_trail_update(ecs, 0.4f);
    WPE_TEST_ASSERT(trail->sample_count > 0 && trail->sample_count < 10); /* The oldest went first. */
    wpe_trail_update(ecs, 0.3f);
    WPE_TEST_ASSERT_EQ_UINT(0, trail->sample_count);
    fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(0, count_color(fb, 0xFF00FF00u));

    /* A full trail drops its oldest place; a copy (a duplicate entity) starts empty; clear forgets. */
    WPE_Trail* live = wpe_ecs_get_component(ecs, holder, WPE_COMP_TRAIL);
    live->emitting = true;
    live->lifetime = 60.0f;
    for (uint32_t i = 0; i < WPE_TRAIL_MAX_SAMPLES + 5; ++i)
        wpe_trail_update(ecs, 0.001f);
    WPE_TEST_ASSERT_EQ_UINT(WPE_TRAIL_MAX_SAMPLES, live->sample_count);
    const WPE_Entity copy = spawn_point(ecs, wpe_vec3(0, 0, 0));
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, copy, WPE_COMP_TRAIL, live, NULL));
    WPE_TEST_ASSERT_EQ_UINT(0, ((WPE_Trail*)wpe_ecs_get_component(ecs, copy, WPE_COMP_TRAIL))->sample_count);
    wpe_trail_clear(ecs, holder);
    WPE_TEST_ASSERT_EQ_UINT(0,
                            ((WPE_Trail*)wpe_ecs_get_component(ecs, holder, WPE_COMP_TRAIL))->sample_count);

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* ---- Marks ---------------------------------------------------------------------------------------- */

static const WPE_MarkSample* mark_at(const WPE_Marks* marks, uint32_t k) {
    return &marks->samples[(marks->first + k) % marks->allocated];
}

static void move_and_mark(WPE_Ecs* ecs, WPE_Entity e, float x, float dt) {
    ((WPE_Transform*)wpe_ecs_get_component(ecs, e, WPE_COMP_TRANSFORM))->position.x = x;
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    WPE_TEST_ASSERT_OK(wpe_marks_update(ecs, dt));
}

/* Marks: a sample every `spacing` meters while emitting, lifted along the entity's up; a pause, a jump or
 * no strength breaks the stroke; drawn flat across the way they went; they last, fade and go; a full ring
 * drops the oldest; a copy starts empty. */
static void test_graphics_marks_lay_and_draw(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 5), wpe_quat_identity());
    /* Its up turned to face the camera (+Z), so the strip it lays along X is seen face on. */
    const WPE_Entity wheel = spawn_point(ecs, wpe_vec3(-1.5f, 0, 0));
    ((WPE_Transform*)wpe_ecs_get_component(ecs, wheel, WPE_COMP_TRANSFORM))->rotation =
        wpe_quat_from_euler_xyz(wpe_vec3(WPE_PI / 2.0f, 0, 0));
    WPE_Marks settings = wpe_marks_default();
    settings.width = 0.5f;
    settings.spacing = 0.25f;
    settings.lift = 0.1f;
    settings.lifetime = 1.0f;
    settings.fade = 1.0f;
    settings.color = wpe_vec4(0, 1, 0, 1);
    settings.blend = WPE_BILLBOARD_CUTOUT;
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, wheel, WPE_COMP_MARKS, &settings, NULL));
    const WPE_Marks* marks = wpe_ecs_get_component(ecs, wheel, WPE_COMP_MARKS);

    /* Eleven steps of 0.3 m, and one of 0.1 m (under the spacing: no sample). */
    for (int i = 0; i <= 10; ++i)
        move_and_mark(ecs, wheel, -1.5f + 0.3f * (float)i, 0.01f);
    move_and_mark(ecs, wheel, 1.6f, 0.01f);
    WPE_TEST_ASSERT_EQ_UINT(11, marks->count);
    WPE_TEST_ASSERT(!mark_at(marks, 0)->joined);
    for (uint32_t k = 1; k < 11; ++k)
        WPE_TEST_ASSERT(mark_at(marks, k)->joined);
    WPE_TEST_ASSERT_NEAR(-1.5, mark_at(marks, 0)->point.x, 1e-4);
    WPE_TEST_ASSERT_NEAR(1.5, mark_at(marks, 10)->point.x, 1e-4);
    WPE_TEST_ASSERT_NEAR(0.1, mark_at(marks, 10)->point.z, 1e-4); /* Lifted along its up. */
    WPE_TEST_ASSERT_NEAR(1.0, mark_at(marks, 10)->up.z, 1e-4);

    /* Drawn: one draw, a green band across the middle of the view. */
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 48}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderStats stats;
    const WPE_Framebuffer* fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_renderer_stats(renderer).draws);
    const uint32_t band = count_color(fb, 0xFF00FF00u);
    WPE_TEST_ASSERT(band > 100);

    /* A pause starts a new stroke; so does a jump; no strength lays nothing. */
    WPE_Marks* live = wpe_ecs_get_component(ecs, wheel, WPE_COMP_MARKS);
    live->emitting = false;
    move_and_mark(ecs, wheel, 2.0f, 0.01f);
    WPE_TEST_ASSERT_EQ_UINT(11, live->count);
    live->emitting = true;
    move_and_mark(ecs, wheel, 2.2f, 0.01f);
    WPE_TEST_ASSERT_EQ_UINT(12, live->count);
    WPE_TEST_ASSERT(!mark_at(live, 11)->joined);
    move_and_mark(ecs, wheel, 2.2f + WPE_MARKS_JUMP + 1.0f, 0.01f);
    WPE_TEST_ASSERT_EQ_UINT(13, live->count);
    WPE_TEST_ASSERT(!mark_at(live, 12)->joined);
    live->strength = 0.0f;
    move_and_mark(ecs, wheel, 0.0f, 0.01f);
    WPE_TEST_ASSERT_EQ_UINT(13, live->count);

    /* Whole for `lifetime`, fading over `fade` (still there), then gone, the oldest first. */
    live->emitting = false;
    WPE_TEST_ASSERT_OK(wpe_marks_update(ecs, 1.5f));
    WPE_TEST_ASSERT_EQ_UINT(13, live->count);
    WPE_TEST_ASSERT_OK(
        wpe_marks_update(ecs, 0.465f)); /* The first eleven 2.015..2.115 s old, the rest under 2. */
    WPE_TEST_ASSERT_EQ_UINT(2, live->count);
    WPE_TEST_ASSERT_OK(wpe_marks_update(ecs, 0.1f));
    WPE_TEST_ASSERT_EQ_UINT(0, live->count);
    fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(0, count_color(fb, 0xFF00FF00u));

    /* A full ring drops its oldest, and what follows it starts the stroke; a new capacity starts over. */
    live->emitting = true;
    live->strength = 1.0f;
    live->capacity = 4;
    for (int i = 0; i < 6; ++i)
        move_and_mark(ecs, wheel, 0.3f * (float)i, 0.01f);
    WPE_TEST_ASSERT_EQ_UINT(4, live->count);
    WPE_TEST_ASSERT_EQ_UINT(4, live->allocated);
    WPE_TEST_ASSERT(!mark_at(live, 0)->joined && mark_at(live, 1)->joined);
    WPE_TEST_ASSERT_NEAR(1.5, mark_at(live, 3)->point.x, 1e-4);
    live->capacity = 8;
    move_and_mark(ecs, wheel, 1.8f, 0.01f);
    WPE_TEST_ASSERT_EQ_UINT(1, live->count);

    /* A copy (a duplicate entity) starts empty; clear forgets. */
    const WPE_Entity copy = spawn_point(ecs, wpe_vec3(0, 0, 0));
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, copy, WPE_COMP_MARKS, live, NULL));
    const WPE_Marks* copied = wpe_ecs_get_component(ecs, copy, WPE_COMP_MARKS);
    WPE_TEST_ASSERT(copied->samples == NULL && copied->count == 0);
    wpe_marks_clear(ecs, wheel);
    WPE_TEST_ASSERT_EQ_UINT(0, ((WPE_Marks*)wpe_ecs_get_component(ecs, wheel, WPE_COMP_MARKS))->count);

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* Dissolving eats about the amount's share of a surface; 0 eats nothing, 1 everything; kept pixels within
 * the edge above the cut are marked, and none without an edge color. */
static void test_graphics_dissolve_cut(void) {
    WPE_MaterialUniforms u = {.dissolve_edge = 0.1f, .dissolve_color = wpe_vec4(1, 0.5f, 0, 1)};
    u.dissolve_space = wpe_mat4_identity();
    const float amounts[3] = {0.25f, 0.5f, 0.75f};
    for (int a = 0; a < 3; ++a) {
        u.dissolve = amounts[a];
        uint32_t cut = 0, edges = 0, total = 0;
        for (int x = 0; x < 64; ++x) {
            for (int z = 0; z < 64; ++z) {
                bool edge;
                const WPE_Vec3 p = wpe_vec3((float)x * 0.37f, 0.5f, (float)z * 0.37f);
                const float n = wpe_dissolve_noise(p);
                WPE_TEST_ASSERT(n >= 0.0f && n <= 1.0f);
                cut += wpe_dissolve_cut(&u, p, &edge);
                edges += edge;
                ++total;
            }
        }
        /* The threshold is amount * 1.1 - 0.1 of an even pattern. */
        const float expected = amounts[a] * 1.1f - 0.1f;
        WPE_TEST_ASSERT_MSG(fabsf((float)cut / (float)total - expected) < 0.08f, "dissolve %g ate %g",
                            (double)amounts[a], (double)cut / (double)total);
        WPE_TEST_ASSERT(edges > total / 40 && edges < total / 4);
    }
    bool edge = true;
    u.dissolve = 0.0f;
    WPE_TEST_ASSERT(!wpe_dissolve_cut(&u, wpe_vec3(1, 2, 3), &edge) && !edge);
    u.dissolve = 1.0f;
    WPE_TEST_ASSERT(wpe_dissolve_cut(&u, wpe_vec3(1, 2, 3), &edge));
    u.dissolve = 0.5f;
    u.dissolve_color.w = 0.0f;
    for (int i = 0; i < 200; ++i) {
        (void)wpe_dissolve_cut(&u, wpe_vec3((float)i * 0.13f, 0, 0), &edge);
        WPE_TEST_ASSERT(!edge);
    }
}

/* The share of a 64 x 64 grid of points (0.37 m apart, around the origin) that the coat covers. */
static float coat_share(const WPE_MaterialUniforms* u, uint32_t* out_fronts) {
    uint32_t covered = 0, fronts = 0;
    for (int x = 0; x < 64; ++x) {
        for (int z = 0; z < 64; ++z) {
            float shade;
            const WPE_CoatPart part =
                wpe_coat_at(u, wpe_vec3((float)(x - 32) * 0.37f, 0.5f, (float)(z - 32) * 0.37f), &shade);
            WPE_TEST_ASSERT(shade >= 0.0f && shade <= 1.0f);
            covered += part == WPE_COAT_COVERED;
            fronts += part == WPE_COAT_FRONT;
        }
    }
    if (out_fronts) *out_fronts = fronts;
    return (float)covered / 4096.0f;
}

/* A coat covers about the amount's share of a surface, with a front along it; 0 leaves it bare, 1 covers it
 * all. Grown from a point it covers near the point first (or, inward, far from it first). */
static void test_graphics_coat_parts(void) {
    WPE_MaterialUniforms u = {.coat_edge = 0.06f, .coat_space = wpe_mat4_identity()};
    const float amounts[3] = {0.25f, 0.5f, 0.75f};
    for (int a = 0; a < 3; ++a) {
        u.coat = amounts[a];
        uint32_t fronts;
        const float share = coat_share(&u, &fronts);
        const float expected = amounts[a] * 1.06f - 0.06f;
        WPE_TEST_ASSERT_MSG(fabsf(share - expected) < 0.08f, "coat %g covered %g", (double)amounts[a],
                            (double)share);
        WPE_TEST_ASSERT(fronts > 4096 / 80 && fronts < 4096 / 5);
    }
    u.coat = 0.0f;
    WPE_TEST_ASSERT(coat_share(&u, NULL) == 0.0f);
    WPE_TEST_ASSERT(wpe_coat_at(&u, wpe_vec3(1, 2, 3), NULL) == WPE_COAT_BARE);
    u.coat = 1.0f;
    WPE_TEST_ASSERT(coat_share(&u, NULL) == 1.0f);
    /* From a point: half-way, near it is covered and far from it bare; inward the other way round. */
    u.coat = 0.5f;
    u.coat_from = wpe_vec3(0, 0.5f, 0);
    u.coat_spread = 10.0f;
    const WPE_Vec3 near = wpe_vec3(0.5f, 0.5f, 0.3f), far = wpe_vec3(9.0f, 0.5f, 3.0f);
    WPE_TEST_ASSERT(wpe_coat_at(&u, near, NULL) == WPE_COAT_COVERED);
    WPE_TEST_ASSERT(wpe_coat_at(&u, far, NULL) == WPE_COAT_BARE);
    u.coat_inward = true;
    WPE_TEST_ASSERT(wpe_coat_at(&u, near, NULL) == WPE_COAT_BARE);
    WPE_TEST_ASSERT(wpe_coat_at(&u, far, NULL) == WPE_COAT_COVERED);
    /* The pattern lives in the coat's space: moved with it, the same parts are covered. */
    u.coat_inward = false;
    u.coat_spread = 0.0f;
    u.coat_space = wpe_mat4_from_trs(wpe_vec3(-5, 0, 0), wpe_quat_identity(), wpe_vec3(1, 1, 1));
    for (int i = 0; i < 50; ++i) {
        const WPE_Vec3 p = wpe_vec3((float)i * 0.29f, 0.4f, 1.1f);
        WPE_MaterialUniforms moved = u;
        moved.coat_space = wpe_mat4_identity();
        WPE_TEST_ASSERT(wpe_coat_at(&u, wpe_vec3(p.x + 5.0f, p.y, p.z), NULL) ==
                        wpe_coat_at(&moved, p, NULL));
    }
}

/* The farthest any point of a bolt lies from the straight line between its ends. */
static float bolt_deviation(const WPE_Vec3* points, const WPE_LightningBolt* bolt) {
    const WPE_Vec3 a = points[bolt->first], b = points[bolt->first + bolt->count - 1];
    const WPE_Vec3 d = wpe_vec3_normalize(wpe_vec3_sub(b, a));
    float most = 0.0f;
    for (uint32_t k = 0; k < bolt->count; ++k) {
        const WPE_Vec3 r = wpe_vec3_sub(points[bolt->first + k], a);
        most = fmaxf(most, wpe_vec3_length(wpe_vec3_sub(r, wpe_vec3_scale(d, wpe_vec3_dot(r, d)))));
    }
    return most;
}

/* Moves a flame's entity at `velocity` for `seconds` in frames of `dt`; returns its tip relative to it. */
static WPE_Vec3 flame_tip_after(WPE_Ecs* ecs, WPE_Entity e, WPE_Vec3 velocity, float seconds, float dt,
                                const WPE_WindSettings* wind) {
    const int frames = (int)lroundf(seconds / dt);
    for (int i = 0; i < frames; ++i) {
        WPE_Transform* t = wpe_ecs_get_component(ecs, e, WPE_COMP_TRANSFORM);
        t->position = wpe_vec3_add(t->position, wpe_vec3_scale(velocity, dt));
        WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
        wpe_flame_update(ecs, dt, wind);
    }
    const WPE_Transform* t = wpe_ecs_get_component(ecs, e, WPE_COMP_TRANSFORM);
    WPE_Vec3 points[WPE_FLAME_POINTS];
    float width = 0.0f;
    WPE_TEST_ASSERT(
        wpe_flame_spine(wpe_ecs_get_component(ecs, e, WPE_COMP_FLAME), &t->world, points, &width));
    return wpe_vec3_sub(points[WPE_FLAME_POINTS - 1], t->position);
}

/* A flame's middle line: upright at rest, behind its source by what it moved since the tip left it (whatever
 * the frame rate), never turned over by a jump, bent by the wind, whole after a teleport. */
static void test_graphics_flame_trails(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Entity e = spawn_point(ecs, wpe_vec3(1, 2, 3));
    WPE_Flame settings = wpe_flame_default(); /* 1 m at 2.5 m/s: the tip is 0.4 s old. */
    settings.sample_count = 5;                /* (A copy's: adding it starts without a past.) */
    settings.placed = true;
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, e, WPE_COMP_FLAME, &settings, NULL));
    WPE_Flame* f = wpe_ecs_get_component(ecs, e, WPE_COMP_FLAME);
    WPE_TEST_ASSERT(f->sample_count == 0 && !f->placed);

    WPE_Vec3 points[WPE_FLAME_POINTS];
    float width = 0.0f;
    WPE_Mat4 world = wpe_mat4_from_trs(wpe_vec3(1, 2, 3), wpe_quat_identity(), wpe_vec3(1, 1, 1));
    WPE_TEST_ASSERT(wpe_flame_spine(f, &world, points, &width));
    WPE_TEST_ASSERT_NEAR(0.5, width, 1e-6);
    WPE_TEST_ASSERT_NEAR(3.0, points[WPE_FLAME_POINTS - 1].y, 1e-5);
    WPE_TEST_ASSERT(points[0].y < 2.0f && points[0].y > 1.7f); /* The round foot. */
    for (uint32_t i = 0; i < WPE_FLAME_POINTS; ++i) {
        WPE_TEST_ASSERT_NEAR(1.0, points[i].x, 1e-6);
        WPE_TEST_ASSERT(i == 0 || points[i].y > points[i - 1].y);
    }
    /* Half as strong: half as high and thinner; out: nothing. The entity's scale sizes it. */
    f->strength = 0.5f;
    WPE_TEST_ASSERT(wpe_flame_spine(f, &world, points, &width));
    WPE_TEST_ASSERT_NEAR(2.5, points[WPE_FLAME_POINTS - 1].y, 1e-5);
    WPE_TEST_ASSERT(width < 0.5f && width > 0.25f);
    f->strength = 0.0f;
    WPE_TEST_ASSERT(!wpe_flame_spine(f, &world, points, &width));
    f->strength = 1.0f;
    world = wpe_mat4_from_trs(wpe_vec3(0, 0, 0), wpe_quat_from_axis_angle(wpe_vec3(0, 0, 1), 1.0f),
                              wpe_vec3(2, 3, 2));
    WPE_TEST_ASSERT(wpe_flame_spine(f, &world, points, &width));
    WPE_TEST_ASSERT_NEAR(1.0, width, 1e-5);
    WPE_TEST_ASSERT_NEAR(3.0, points[WPE_FLAME_POINTS - 1].y, 1e-4); /* (Up, however it is turned.) */
    WPE_TEST_ASSERT_NEAR(0.0, points[WPE_FLAME_POINTS - 1].x, 1e-4);

    /* Running at 3 m/s: the tip hangs 0.4 s x 3 m/s x 0.5 behind, at any frame rate. */
    WPE_Vec3 tip = flame_tip_after(ecs, e, wpe_vec3(3, 0, 0), 1.0f, 1.0f / 60.0f, NULL);
    WPE_TEST_ASSERT_NEAR(-0.6, tip.x, 0.02);
    WPE_TEST_ASSERT_NEAR(1.0, tip.y, 1e-3);
    const uint32_t kept = f->sample_count;
    WPE_TEST_ASSERT(kept > 4 && kept <= WPE_FLAME_SAMPLES);
    tip = flame_tip_after(ecs, e, wpe_vec3(3, 0, 0), 1.0f, 1.0f / 240.0f, NULL);
    WPE_TEST_ASSERT_NEAR(-0.6, tip.x, 0.02);
    tip = flame_tip_after(ecs, e, wpe_vec3(3, 0, 0), 1.0f, 0.1f, NULL);
    WPE_TEST_ASSERT_NEAR(-0.6, tip.x, 0.02);
    /* Just turned: the tip still hangs where it ran from; a moment on it is behind the other way. */
    tip = flame_tip_after(ecs, e, wpe_vec3(-3, 0, 0), 0.1f, 1.0f / 60.0f, NULL);
    WPE_TEST_ASSERT(tip.x < -0.2f);
    tip = flame_tip_after(ecs, e, wpe_vec3(-3, 0, 0), 0.9f, 1.0f / 60.0f, NULL);
    WPE_TEST_ASSERT_NEAR(0.6, tip.x, 0.02);
    /* A teleport takes it along as it is; a hit-stop (no time passes) leaves it as it is. */
    WPE_Transform* at = wpe_ecs_get_component(ecs, e, WPE_COMP_TRANSFORM);
    at->position = wpe_vec3_add(at->position, wpe_vec3(50, 0, 0));
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    wpe_flame_update(ecs, 0.0f, NULL);
    tip = flame_tip_after(ecs, e, wpe_vec3(0, 0, 0), 0.0f, 1.0f / 60.0f, NULL);
    WPE_TEST_ASSERT_NEAR(0.6, tip.x, 0.02);
    /* Standing still it stands up again. */
    tip = flame_tip_after(ecs, e, wpe_vec3(0, 0, 0), 1.0f, 1.0f / 60.0f, NULL);
    WPE_TEST_ASSERT_NEAR(0.0, tip.x, 1e-3);
    /* Shot up faster than it rises it flattens but stays up; falling it streams up higher. */
    tip = flame_tip_after(ecs, e, wpe_vec3(0, 20, 0), 1.0f, 1.0f / 60.0f, NULL);
    WPE_TEST_ASSERT_NEAR(0.35, tip.y, 1e-3);
    tip = flame_tip_after(ecs, e, wpe_vec3(0, -5, 0), 1.0f, 1.0f / 60.0f, NULL);
    WPE_TEST_ASSERT_NEAR(2.0, tip.y, 0.03);

    /* Wind toward +Z bends it that way, `wind` 0 not at all. */
    WPE_WindSettings wind = wpe_wind_default();
    wind.direction = (WPE_Vec2){.x = 0.0f, .y = 2.0f};
    wind.gust_speed = 0.0f;
    tip = flame_tip_after(ecs, e, wpe_vec3(0, 0, 0), 1.0f, 1.0f / 60.0f, &wind);
    WPE_TEST_ASSERT(tip.z > 0.1f && tip.z < 0.45f);
    WPE_TEST_ASSERT_NEAR(0.0, tip.x, 1e-3);
    f->wind = 0.0f;
    tip = flame_tip_after(ecs, e, wpe_vec3(0, 0, 0), 0.0f, 1.0f / 60.0f, &wind);
    WPE_TEST_ASSERT_NEAR(0.0, tip.z, 1e-3);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* A flame's outline (calm: a drop on its middle; wild: licking, in pieces, never cut off by its ribbon's
 * sides), and its pixels: core, body and edge colors from the inside out, shining for bloom. */
static void test_graphics_flame_shape_and_draws(void) {
    wpe__FlameUniforms u = {.tongues = 3.0f, .aspect = 2.0f, .turbulence = 0.0f, .seed = 5};
    WPE_TEST_ASSERT(wpe__flame_heat(&u, 0.0f, 0.2f) > 0.9f);
    WPE_TEST_ASSERT(wpe__flame_heat(&u, 0.0f, 0.97f) > 0.0f && wpe__flame_heat(&u, 0.0f, 1.0f) < 0.0f);
    WPE_TEST_ASSERT(wpe__flame_heat(&u, 0.3f, 0.2f) > 0.0f && wpe__flame_heat(&u, 0.3f, 0.02f) < 0.0f);
    WPE_TEST_ASSERT_NEAR(wpe__flame_heat(&u, 0.3f, 0.5f), wpe__flame_heat(&u, -0.3f, 0.5f), 1e-6);
    u.turbulence = 1.0f;
    uint32_t loose = 0, changed = 0, cut = 0;
    for (int step = 0; step < 200; ++step) {
        u.risen = 0.13f * (float)step;
        bool gap = false, over_gap = false;
        for (int i = 1; i < 100; ++i) {
            const float up = (float)i / 100.0f;
            cut += wpe__flame_heat(&u, 0.99f, up) > 0.0f || wpe__flame_heat(&u, -0.99f, up) > 0.0f;
            bool burns = false;
            for (int k = -20; k <= 20 && !burns; ++k)
                burns = wpe__flame_heat(&u, (float)k / 20.0f, up) > 0.0f;
            if (!burns) gap = true;
            if (burns && gap) over_gap = true;
        }
        loose += over_gap;
        const float before = wpe__flame_heat(&u, 0.1f, 0.6f);
        u.risen += 0.13f;
        changed += fabsf(wpe__flame_heat(&u, 0.1f, 0.6f) - before) > 0.02f;
    }
    WPE_TEST_ASSERT_MSG(loose > 10 && loose < 190, "%u of 200 have loose pieces", loose);
    WPE_TEST_ASSERT_MSG(changed > 150, "only %u of 200 licked", changed);
    WPE_TEST_ASSERT_MSG(cut < 100, "%u of 19800 rows cut off at the sides", cut); /* (Half a percent.) */

    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Entity e = spawn_point(ecs, wpe_vec3(0, -0.8f, 0));
    WPE_Flame settings = wpe_flame_default();
    settings.height = 2.0f;
    settings.width = 1.4f;
    settings.turbulence = 0.0f;
    settings.soft = 0.0f;
    settings.core_color = wpe_vec4(1, 0, 0, 1);
    settings.color = wpe_vec4(0, 1, 0, 1);
    settings.edge_color = wpe_vec4(0, 0, 1, 1);
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, e, WPE_COMP_FLAME, &settings, NULL));
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 4), wpe_quat_identity());
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    WPE_Renderer* renderer = NULL;
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 64}, &renderer));
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderStats stats;
    const WPE_Framebuffer* fb = render_scene(renderer, sr, ecs, camera, &stats);
    const WPE_Color red = wpe_color_rgba8(255, 0, 0, 255), green = wpe_color_rgba8(0, 255, 0, 255),
                    blue = wpe_color_rgba8(0, 0, 255, 255);
    /* From the middle of the belly outward: core, body, edge, nothing. */
    int order = 0;
    const WPE_Color bands[3] = {red, green, blue};
    const uint32_t row = 41;
    WPE_TEST_ASSERT_EQ_UINT(red, fb->color[row * 64 + 32]);
    for (uint32_t x = 32; x < 64; ++x) {
        const WPE_Color c = fb->color[row * 64 + x];
        while (order < 3 && c != bands[order])
            ++order;
        if (order == 3) break;
    }
    WPE_TEST_ASSERT_EQ_INT(3, order);
    uint32_t counts[3] = {0};
    for (uint32_t i = 0; i < 64 * 64; ++i) {
        for (int b = 0; b < 3; ++b)
            counts[b] += fb->color[i] == bands[b];
    }
    WPE_TEST_ASSERT_MSG(counts[0] > 20 && counts[1] > 40 && counts[2] > 20, "%u core, %u body, %u edge",
                        counts[0], counts[1], counts[2]);
    /* Hidden, or out: nothing. */
    WPE_Flame* f = wpe_ecs_get_component(ecs, e, WPE_COMP_FLAME);
    f->visible = false;
    fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT(fb->color[row * 64 + 32] != red);
    f->visible = true;
    f->strength = 0.0f;
    fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT(fb->color[row * 64 + 32] != red);
    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* A lightning arc: its main bolt runs exactly between its ends, forks start on bolts before them, the shape
 * replays for the same settings and changes with every flicker; voltage makes it more jagged; a strike shows
 * it for its duration; drawn as one draw between the ends. */
static void test_graphics_lightning_shapes_and_draws(void) {
    static WPE_Vec3 points[WPE_LIGHTNING_MAX_POINTS], again[WPE_LIGHTNING_MAX_POINTS];
    WPE_LightningBolt bolts[1 + WPE_LIGHTNING_MAX_BRANCHES], bolts_again[1 + WPE_LIGHTNING_MAX_BRANCHES];
    WPE_Lightning arc = wpe_lightning_default();
    const WPE_Vec3 a = wpe_vec3(-1.5f, 0, 0), b = wpe_vec3(1.5f, 0, 0);
    WPE_TEST_ASSERT_EQ_UINT(4, wpe_lightning_build(&arc, 7, a, b, points, bolts));
    WPE_TEST_ASSERT_EQ_UINT(33, bolts[0].count);
    WPE_TEST_ASSERT(wpe_vec3_length(wpe_vec3_sub(points[0], a)) < 1e-6f);
    WPE_TEST_ASSERT(wpe_vec3_length(wpe_vec3_sub(points[32], b)) < 1e-6f);
    for (uint32_t f = 1; f < 4; ++f) {
        WPE_TEST_ASSERT(bolts[f].tapers && bolts[f].width < bolts[0].width && bolts[f].count >= 3);
        bool on_earlier = false;
        for (uint32_t k = 0; k < bolts[f].first; ++k)
            on_earlier |= wpe_vec3_length(wpe_vec3_sub(points[k], points[bolts[f].first])) < 1e-6f;
        WPE_TEST_ASSERT_MSG(on_earlier, "fork %u starts nowhere on the arc", f);
    }
    /* Replays; another shape, salt or seed differs. */
    WPE_TEST_ASSERT_EQ_UINT(4, wpe_lightning_build(&arc, 7, a, b, again, bolts_again));
    WPE_TEST_ASSERT(memcmp(points, again, (size_t)(bolts[3].first + bolts[3].count) * sizeof *points) == 0);
    arc.shape += 1;
    (void)wpe_lightning_build(&arc, 7, a, b, again, bolts_again);
    WPE_TEST_ASSERT(memcmp(&points[1], &again[1], 31 * sizeof *points) != 0);
    arc.shape -= 1;
    (void)wpe_lightning_build(&arc, 8, a, b, again, bolts_again);
    WPE_TEST_ASSERT(memcmp(&points[1], &again[1], 31 * sizeof *points) != 0);
    /* More voltage, more jagged (on average over shapes); no forks, one bolt; spread moves the end. */
    arc.branches = 0;
    float calm = 0.0f, wild = 0.0f;
    for (uint32_t shape = 0; shape < 16; ++shape) {
        arc.shape = shape;
        arc.voltage = 0.0f;
        WPE_TEST_ASSERT_EQ_UINT(1, wpe_lightning_build(&arc, 7, a, b, points, bolts));
        calm += bolt_deviation(points, &bolts[0]);
        arc.voltage = 1.0f;
        (void)wpe_lightning_build(&arc, 7, a, b, points, bolts);
        wild += bolt_deviation(points, &bolts[0]);
    }
    WPE_TEST_ASSERT_MSG(wild > calm * 1.5f, "jaggedness %g at voltage 1, %g at 0", (double)wild,
                        (double)calm);
    arc.spread = 0.5f;
    (void)wpe_lightning_build(&arc, 7, a, b, points, bolts);
    const float moved = wpe_vec3_length(wpe_vec3_sub(points[32], b));
    WPE_TEST_ASSERT(moved > 1e-4f && moved <= 0.5f + 1e-4f);

    /* In a world: a new shape every flicker; a strike shows it for its duration. */
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 5), wpe_quat_identity());
    const WPE_Entity coil = spawn_point(ecs, a);
    const WPE_Entity terminal = spawn_point(ecs, b);
    WPE_Lightning settings = wpe_lightning_default();
    settings.target = terminal;
    settings.thickness = 0.2f;
    settings.flicker = 0.05f;
    settings.color = settings.core_color = wpe_vec4(0, 1, 0, 1);
    settings.blend = WPE_BILLBOARD_CUTOUT;
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, coil, WPE_COMP_LIGHTNING, &settings, NULL));
    WPE_Lightning* live = wpe_ecs_get_component(ecs, coil, WPE_COMP_LIGHTNING);
    wpe_lightning_update(ecs, 0.03f);
    WPE_TEST_ASSERT_EQ_UINT(0, live->shape);
    wpe_lightning_update(ecs, 0.09f); /* 0.12 s: two shapes on. */
    WPE_TEST_ASSERT_EQ_UINT(2, live->shape);
    WPE_TEST_ASSERT_NEAR(0.02, live->time, 1e-4);
    live->duration = 0.2f;
    live->visible = false;
    wpe_lightning_strike(ecs, coil);
    WPE_TEST_ASSERT(live->visible && live->shape == 3);
    wpe_lightning_update(ecs, 0.15f);
    WPE_TEST_ASSERT(live->visible);
    wpe_lightning_update(ecs, 0.1f);
    WPE_TEST_ASSERT(!live->visible);
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    WPE_Vec3 start, end;
    WPE_TEST_ASSERT(wpe_lightning_ends(ecs, coil, &start, &end));
    WPE_TEST_ASSERT_NEAR(1.5, end.x, 1e-5);

    /* Hidden: nothing drawn. Shown: one draw, green between the ends and nothing beyond them. */
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 96, .height = 64}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderStats stats;
    const WPE_Framebuffer* fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_renderer_stats(renderer).draws);
    live->visible = true;
    fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_renderer_stats(renderer).draws);
    WPE_TEST_ASSERT(count_color(fb, 0xFF00FF00u) > 60);
    uint32_t middle = 0, outside = 0;
    for (uint32_t y = 0; y < fb->height; ++y) {
        middle += fb->color[y * fb->width + fb->width / 2] == 0xFF00FF00u;
        for (uint32_t x = 0; x < 4; ++x)
            outside += fb->color[y * fb->width + x] == 0xFF00FF00u;
    }
    WPE_TEST_ASSERT(middle > 0);
    WPE_TEST_ASSERT_EQ_UINT(0, outside);

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* Steps a rope `frames` times by `dt`, with transforms updated before each (as the engine does). */
static void step_rope(WPE_Ecs* ecs, uint32_t frames, float dt, const WPE_WindSettings* wind) {
    for (uint32_t f = 0; f < frames; ++f) {
        WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
        if (wpe_rope_update(ecs, dt, wind, true)) WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    }
}

/* Where the end of a rope pushed sideways is after `frames` frames of `dt` (its own world). */
static WPE_Vec3 pushed_rope_end(WPE_AssetManager* assets, uint32_t frames, float dt) {
    WPE_Ecs* ecs = make_world(assets);
    const WPE_Entity e = spawn_point(ecs, wpe_vec3(0, 3, 0));
    WPE_Rope settings = wpe_rope_default();
    settings.segments = 10;
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, e, WPE_COMP_ROPE, &settings, NULL));
    step_rope(ecs, 1, 0.0f, NULL); /* (Laid out.) */
    WPE_Rope* rope = wpe_ecs_get_component(ecs, e, WPE_COMP_ROPE);
    rope->points[10].x += 0.5f;
    step_rope(ecs, frames, dt, NULL);
    const WPE_Vec3 end = rope->points[10];
    wpe_ecs_destroy(ecs);
    return end;
}

/* A rope hangs straight down at its length, sags between two ends it is tied to, carries an entity at its
 * free end, swings when its anchor moves and settles again, leans in the wind, steps the same whatever
 * the frame rate, lays itself out again after a jump, and draws one lit ribbon. */
static void test_graphics_rope_hangs_swings_and_draws(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Entity hook = spawn_point(ecs, wpe_vec3(0, 3, 0));
    const WPE_Entity lamp = spawn_point(ecs, wpe_vec3(9, 9, 9));
    WPE_Rope settings = wpe_rope_default();
    settings.length = 2.0f;
    settings.segments = 8;
    settings.carry = lamp;
    settings.end_weight = 10.0f;
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, hook, WPE_COMP_ROPE, &settings, NULL));
    WPE_Rope* rope = wpe_ecs_get_component(ecs, hook, WPE_COMP_ROPE);
    WPE_TEST_ASSERT_EQ_UINT(0, rope->point_count);

    /* Hanging still: straight down, its end where the lamp is. */
    step_rope(ecs, 60, 1.0f / 60.0f, NULL);
    WPE_TEST_ASSERT_EQ_UINT(9, rope->point_count);
    WPE_TEST_ASSERT_NEAR(0.0, rope->points[8].x, 1e-4);
    WPE_TEST_ASSERT(rope->points[8].y > 0.95f && rope->points[8].y < 1.02f); /* (It stretches a hair.) */
    const WPE_Transform* lamp_t = wpe_ecs_get_component(ecs, lamp, WPE_COMP_TRANSFORM);
    WPE_TEST_ASSERT_NEAR(rope->points[8].y, lamp_t->world.m[3][1], 1e-4);
    WPE_TEST_ASSERT_NEAR(0.0, lamp_t->world.m[3][0], 1e-4);

    /* The hook moves: the rope swings behind it (the end lags), then settles under it again. */
    WPE_Transform* hook_t = wpe_ecs_get_component(ecs, hook, WPE_COMP_TRANSFORM);
    hook_t->position.x = 1.0f;
    step_rope(ecs, 6, 1.0f / 60.0f, NULL);
    WPE_TEST_ASSERT(rope->points[8].x < 0.6f);
    rope->damping = 0.9f;
    step_rope(ecs, 600, 1.0f / 60.0f, NULL);
    WPE_TEST_ASSERT_NEAR(1.0, rope->points[8].x, 0.02);
    /* The lamp turns with its +Y up the rope: straight up when it hangs still. */
    WPE_TEST_ASSERT_NEAR(1.0, lamp_t->world.m[1][1], 1e-3);

    /* Wind toward +X leans it that way. */
    WPE_WindSettings wind = wpe_wind_default();
    wind.direction = (WPE_Vec2){.x = 1.0f, .y = 0.0f};
    wind.strength = 0.5f;
    wind.gust_speed = 0.0f;
    wind.flutter = 0.0f;
    rope->end_weight = 1.0f;
    step_rope(ecs, 300, 1.0f / 60.0f, &wind);
    WPE_TEST_ASSERT(rope->points[8].x > 1.3f);

    /* The same steps whatever the frame rate: 1/30 s frames end where twice as many 1/60 s frames do. */
    const WPE_Vec3 at_30 = pushed_rope_end(t.assets, 30, 1.0f / 30.0f);
    const WPE_Vec3 at_60 = pushed_rope_end(t.assets, 60, 1.0f / 60.0f);
    WPE_TEST_ASSERT(wpe_vec3_length(wpe_vec3_sub(at_30, at_60)) < 1e-4f);
    WPE_TEST_ASSERT(fabsf(at_60.x) > 1e-3f); /* (It still swings: the check means something.) */

    /* Tied to another entity, it hangs between the two and sags below them. */
    const WPE_Entity post = spawn_point(ecs, wpe_vec3(2, 3, 0));
    rope->target = post;
    rope->carry = WPE_ENTITY_NULL;
    rope->length = 3.0f;
    hook_t = wpe_ecs_get_component(ecs, hook, WPE_COMP_TRANSFORM);
    hook_t->position.x = 0.0f;
    step_rope(ecs, 300, 1.0f / 60.0f, NULL);
    WPE_TEST_ASSERT_NEAR(0.0, rope->points[0].x, 1e-5);
    WPE_TEST_ASSERT_NEAR(2.0, rope->points[8].x, 1e-5);
    WPE_TEST_ASSERT_NEAR(3.0, rope->points[8].y, 1e-5);
    WPE_TEST_ASSERT(rope->points[4].y < 2.4f);

    /* A jump far away lays it out afresh (no rope dragged across the world). */
    hook_t->position = wpe_vec3(100, 3, 0);
    rope->target = WPE_ENTITY_NULL;
    step_rope(ecs, 1, 1.0f / 60.0f, NULL);
    WPE_TEST_ASSERT_NEAR(100.0, rope->points[8].x, 1e-3);
    WPE_TEST_ASSERT(rope->points[8].y < 0.1f);

    /* Drawn: one draw, green from the hook down. */
    hook_t->position = wpe_vec3(0, 1, 0);
    wpe_rope_reset(ecs, hook);
    rope->color = wpe_vec4(0, 1, 0, 1);
    rope->lit = false;
    rope->width = 0.2f;
    step_rope(ecs, 1, 0.0f, NULL);
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 5), wpe_quat_identity());
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 96, .height = 64}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderStats stats;
    const WPE_Framebuffer* fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_renderer_stats(renderer).draws);
    uint32_t above = 0, below = 0, column = 0;
    for (uint32_t y = 0; y < fb->height; ++y) {
        const bool green = fb->color[y * fb->width + fb->width / 2] == 0xFF00FF00u;
        column += green;
        if (y < fb->height / 4) above += green; /* (The hook is at y 1: a quarter down the frame and less.) */
        if (y > fb->height / 2 + 4) below += green; /* (Its end is at y -1.) */
    }
    WPE_TEST_ASSERT(column > 10);
    WPE_TEST_ASSERT(below > 0);
    WPE_TEST_ASSERT_EQ_UINT(0, above);
    rope->visible = false;
    (void)render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_renderer_stats(renderer).draws);

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* Steps cloth `frames` times by `dt`, with transforms updated before each. */
static void step_cloth(WPE_Ecs* ecs, uint32_t frames, float dt, const WPE_WindSettings* wind) {
    for (uint32_t f = 0; f < frames; ++f) {
        WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
        wpe_cloth_update(ecs, dt, wind);
    }
}

/* The point at (column, row) of a cloth. */
static WPE_Vec3 cloth_point(const WPE_Cloth* cloth, uint32_t column, uint32_t row) {
    return cloth->points[row * cloth->columns + column];
}

/* A banner hangs from its pinned top at its size, follows its entity as it turns, billows in a wind meeting
 * it, sheds a collider; a flag streams out from its pole; it steps the same at any frame rate, lays itself
 * out again for a new grid, and draws one two-sided sheet. */
static void test_graphics_cloth_hangs_blows_and_draws(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Entity bar = spawn_point(ecs, wpe_vec3(0, 3, 0));
    WPE_Cloth settings = wpe_cloth_default();
    settings.width = 1.0f;
    settings.height = 1.5f;
    settings.columns = 5;
    settings.rows = 6;
    settings.damping = 0.9f;
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, bar, WPE_COMP_CLOTH, &settings, NULL));
    WPE_Cloth* cloth = wpe_ecs_get_component(ecs, bar, WPE_COMP_CLOTH);
    WPE_TEST_ASSERT_EQ_UINT(0, cloth->point_count);
    WPE_TEST_ASSERT(wpe_cloth_pinned(cloth, 3, 0) && !wpe_cloth_pinned(cloth, 3, 1));

    /* Hanging still: the top row where it is pinned, the bottom its height below. */
    step_cloth(ecs, 120, 1.0f / 60.0f, NULL);
    WPE_TEST_ASSERT_EQ_UINT(30, cloth->point_count);
    WPE_TEST_ASSERT_NEAR(-0.5, cloth_point(cloth, 0, 0).x, 1e-5);
    WPE_TEST_ASSERT_NEAR(3.0, cloth_point(cloth, 4, 0).y, 1e-5);
    WPE_TEST_ASSERT(cloth_point(cloth, 2, 5).y > 1.4f && cloth_point(cloth, 2, 5).y < 1.56f);
    WPE_TEST_ASSERT(fabsf(cloth_point(cloth, 2, 5).z) < 1e-3f);

    /* A wind meeting it squarely (toward +Z) billows it that way. */
    WPE_WindSettings wind = wpe_wind_default();
    wind.direction = (WPE_Vec2){.x = 0.0f, .y = 1.0f};
    wind.strength = 0.4f;
    wind.gust_speed = 0.0f;
    wind.flutter = 0.0f;
    step_cloth(ecs, 240, 1.0f / 60.0f, &wind);
    WPE_TEST_ASSERT(cloth_point(cloth, 2, 5).z > 0.3f);
    WPE_TEST_ASSERT_NEAR(0.0, cloth_point(cloth, 2, 0).z, 1e-5); /* (The top stays pinned.) */

    /* Squarely facing the wind it is pushed hard; edge-on the same wind only drags it along its plane, which
     * barely moves it. */
    const float facing_push = cloth_point(cloth, 2, 5).z;
    {
        WPE_Ecs* world = make_world(t.assets);
        const WPE_Entity e = spawn_point(world, wpe_vec3(0, 3, 0));
        WPE_TEST_ASSERT_OK(wpe_ecs_add_component(world, e, WPE_COMP_CLOTH, &settings, NULL));
        WPE_WindSettings along = wind;
        along.direction = (WPE_Vec2){.x = 1.0f, .y = 0.0f};
        step_cloth(world, 240, 1.0f / 60.0f, &along);
        const WPE_Cloth* edge_on = wpe_ecs_get_component(world, e, WPE_COMP_CLOTH);
        const float edge_push = cloth_point(edge_on, 2, 5).x;
        WPE_TEST_ASSERT_MSG(edge_push < 0.1f && facing_push > 0.8f, "edge-on %f, facing %f",
                            (double)edge_push, (double)facing_push);
        wpe_ecs_destroy(world);
    }

    /* A collider in front of it pushes it back out of its sphere. */
    const WPE_Entity body = spawn_point(ecs, wpe_vec3(0, 2.2f, 0.5f));
    cloth->collider = body;
    cloth->collider_radius = 0.6f;
    step_cloth(ecs, 60, 1.0f / 60.0f, &wind);
    for (uint32_t i = 0; i < cloth->point_count; ++i) {
        if (i < 5) continue; /* (Pinned.) */
        WPE_TEST_ASSERT(wpe_vec3_length(wpe_vec3_sub(cloth->points[i], wpe_vec3(0, 2.2f, 0.5f))) > 0.59f);
    }
    cloth->collider = WPE_ENTITY_NULL;

    /* Turned a quarter about Y, its pinned top turns with it: along Z instead of X. */
    WPE_Transform* bar_t = wpe_ecs_get_component(ecs, bar, WPE_COMP_TRANSFORM);
    bar_t->rotation = wpe_quat_from_axis_angle(wpe_vec3(0, 1, 0), 1.5707963f);
    step_cloth(ecs, 30, 1.0f / 60.0f, NULL);
    WPE_TEST_ASSERT_NEAR(0.0, cloth_point(cloth, 0, 0).x, 1e-4);
    WPE_TEST_ASSERT_NEAR(0.5, cloth_point(cloth, 0, 0).z, 1e-4);

    /* A new grid lays it out again. */
    cloth->columns = 8;
    step_cloth(ecs, 1, 0.0f, NULL);
    WPE_TEST_ASSERT_EQ_UINT(48, cloth->point_count);

    /* A flag on a pole streams out along the wind. */
    const WPE_Entity pole = spawn_point(ecs, wpe_vec3(10, 3, 0));
    WPE_Cloth flag = wpe_cloth_default();
    flag.pin = WPE_CLOTH_PIN_LEFT;
    flag.columns = 8;
    flag.rows = 5;
    flag.width = 1.6f;
    flag.height = 1.0f;
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, pole, WPE_COMP_CLOTH, &flag, NULL));
    WPE_Cloth* live_flag = wpe_ecs_get_component(ecs, pole, WPE_COMP_CLOTH);
    WPE_TEST_ASSERT(wpe_cloth_pinned(live_flag, 0, 4) && !wpe_cloth_pinned(live_flag, 1, 0));
    wind.direction = (WPE_Vec2){.x = 1.0f, .y = 0.0f};
    wind.strength = 0.5f;
    step_cloth(ecs, 180, 1.0f / 60.0f, &wind);
    WPE_TEST_ASSERT_NEAR(10.0, cloth_point(live_flag, 0, 2).x, 1e-4);
    WPE_TEST_ASSERT(cloth_point(live_flag, 7, 0).x > 10.8f);
    WPE_TEST_ASSERT_OK(wpe_ecs_remove_component(ecs, pole, WPE_COMP_CLOTH));

    /* The same steps whatever the frame rate. */
    WPE_Vec3 ends[2];
    for (int run = 0; run < 2; ++run) {
        WPE_Ecs* world = make_world(t.assets);
        const WPE_Entity e = spawn_point(world, wpe_vec3(0, 3, 0));
        WPE_Cloth c = wpe_cloth_default();
        c.columns = 4;
        c.rows = 4;
        WPE_TEST_ASSERT_OK(wpe_ecs_add_component(world, e, WPE_COMP_CLOTH, &c, NULL));
        step_cloth(world, 1, 0.0f, NULL);
        WPE_Cloth* live = wpe_ecs_get_component(world, e, WPE_COMP_CLOTH);
        live->points[15].x += 0.4f; /* (A push.) */
        step_cloth(world, run == 0 ? 6 : 12, run == 0 ? 1.0f / 30.0f : 1.0f / 60.0f, NULL);
        ends[run] = live->points[15];
        wpe_ecs_destroy(world);
    }
    WPE_TEST_ASSERT(wpe_vec3_length(wpe_vec3_sub(ends[0], ends[1])) < 1e-4f);
    WPE_TEST_ASSERT(fabsf(ends[1].x - 0.5f) > 1e-3f); /* (Still moving: the check means something.) */

    /* Drawn: one draw, green, seen from either side. */
    bar_t = wpe_ecs_get_component(ecs, bar, WPE_COMP_TRANSFORM);
    bar_t->rotation = wpe_quat_identity();
    bar_t->position = wpe_vec3(0, 1, 0);
    cloth = wpe_ecs_get_component(ecs, bar, WPE_COMP_CLOTH);
    cloth->color = wpe_vec4(0, 1, 0, 1);
    cloth->lit = false;
    wpe_cloth_reset(ecs, bar);
    step_cloth(ecs, 1, 0.0f, NULL);
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 96, .height = 64}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderStats stats;
    for (int side = 0; side < 2; ++side) {
        const WPE_Entity camera =
            side == 0 ? spawn_camera(ecs, wpe_vec3(0, 0.25f, 4), wpe_quat_identity())
                      : spawn_camera(ecs, wpe_vec3(0, 0.25f, -4),
                                     wpe_quat_from_axis_angle(wpe_vec3(0, 1, 0), 3.14159265f));
        const WPE_Framebuffer* fb = render_scene(renderer, sr, ecs, camera, &stats);
        WPE_TEST_ASSERT_EQ_UINT(1, wpe_renderer_stats(renderer).draws);
        WPE_TEST_ASSERT(count_color(fb, 0xFF00FF00u) > 200);
    }

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* A hologram shows its color see-through over what is behind, dark and bright by scanlines, glows, casts no
 * shadow, jumps sideways only at times and by its glitch at most, and at 0 leaves the mesh as it was. */
static void test_graphics_hologram(void) {
    uint32_t whole = 0, jumped = 0;
    for (int step = 0; step < 600; ++step) {
        const float time = ((float)step + 0.5f) / 12.0f;
        bool any = false;
        for (int slice = 0; slice < 12; ++slice) {
            const float jump = wpe_hologram_jump(((float)slice + 0.5f) * 0.14f, time);
            WPE_TEST_ASSERT(fabsf(jump) <= 1.0f);
            any = any || jump != 0.0f;
        }
        ++*(any ? &jumped : &whole);
    }
    WPE_TEST_ASSERT_MSG(whole > 360 && jumped > 100, "%u whole, %u jumped", whole, jumped);

    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 48}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 0), wpe_quat_identity());
    WPE_Model *cube = NULL, *wall_model = NULL;
    const WPE_Material white = wpe_material_solid(wpe_vec4(1, 1, 1, 1), 0.0f, 1.0f);
    const WPE_Material red = wpe_material_solid(wpe_vec4(1, 0, 0, 1), 0.0f, 1.0f);
    WPE_TEST_ASSERT_OK(wpe_model_create_box(wpe_vec3(1, 1, 1), &white, &cube));
    WPE_TEST_ASSERT_OK(wpe_model_create_box(wpe_vec3(40, 40, 1), &red, &wall_model));
    const WPE_Entity box =
        spawn_mesh(ecs, wpe_test_add_model(t.assets, "test/cube", cube), wpe_vec3(0, 0, -3));
    const WPE_Entity wall =
        spawn_mesh(ecs, wpe_test_add_model(t.assets, "test/wall", wall_model), wpe_vec3(0, 0, -20));
    mesh_of(ecs, wall)->unlit = mesh_of(ecs, box)->unlit = true;
    WPE_SceneRenderStats stats;
    WPE_TEST_ASSERT_EQ_UINT(0xFFFFFFFFu, center_pixel(render_scene(renderer, sr, ecs, camera, &stats)));

    WPE_MeshRenderer* mesh = mesh_of(ecs, box);
    mesh->hologram = 1.0f;
    mesh->hologram_color = wpe_vec4(0, 1, 0, 1);
    mesh->hologram_lines = 4.0f;
    mesh->hologram_flicker = mesh->hologram_glitch = 0.0f;
    const WPE_Framebuffer* fb = render_scene(renderer, sr, ecs, camera, &stats);
    uint32_t bright = 0, dim = 0;
    for (uint32_t y = 20; y < 28; ++y) { /* (Two scanlines' worth: half the rows each.) */
        const WPE_Color c = fb->color[y * 64 + 32];
        const uint32_t r = (c >> 16) & 255u, g = (c >> 8) & 255u;
        WPE_TEST_ASSERT_MSG(r > 20 && r < 230 && g > 60, "row %u: %08x", y, c); /* Both show. */
        ++*(g > r ? &bright : &dim);
    }
    WPE_TEST_ASSERT_EQ_UINT(4, bright);
    WPE_TEST_ASSERT_EQ_UINT(4, dim);
    WPE_TEST_ASSERT(fb->glow == NULL || fb->glow[24 * 64 + 32] > 0);
    /* Half way there is more of the white box left; at 0 all of it. */
    mesh->hologram_lines = 0.0f;
    const uint32_t blue_full = center_pixel(render_scene(renderer, sr, ecs, camera, &stats)) & 255u;
    mesh->hologram = 0.5f;
    const uint32_t blue_half = center_pixel(render_scene(renderer, sr, ecs, camera, &stats)) & 255u;
    WPE_TEST_ASSERT_MSG(blue_half > blue_full + 30, "%u, %u", blue_half, blue_full);
    mesh->hologram = 0.0f;
    WPE_TEST_ASSERT_EQ_UINT(0xFFFFFFFFu, center_pixel(render_scene(renderer, sr, ecs, camera, &stats)));

    /* With a glitch its corners jump sideways in some moments; without one it never moves. */
    WPE_SceneRenderSettings settings = wpe_scene_render_settings_default();
    uint32_t moved[2] = {0, 0};
    static WPE_Color still[64 * 48];
    mesh->hologram = 1.0f;
    for (int glitch = 0; glitch < 2; ++glitch) {
        mesh->hologram_glitch = glitch ? 0.5f : 0.0f;
        for (int step = 0; step < 40; ++step) {
            /* (Every two meters' band: the same picture but for the jumps.) */
            settings.wind.time = (float)step * (1.0f / 0.35f);
            WPE_TEST_ASSERT_OK(wpe_renderer_begin_frame(renderer, &(WPE_ClearDesc){.clear_color = true,
                                                                                   .color = 0xFF000000u,
                                                                                   .clear_depth = true,
                                                                                   .depth = 1.0f}));
            WPE_TEST_ASSERT_OK(wpe_scene_render(sr, renderer, ecs, camera, &settings, &stats));
            WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(renderer));
            const WPE_Color* now = wpe_renderer_framebuffer(renderer)->color;
            if (glitch == 0 && step == 0) memcpy(still, now, sizeof still);
            uint32_t changed = 0;
            for (uint32_t i = 0; i < 64 * 48; ++i) {
                const int before = (int)((still[i] >> 8) & 255u), after = (int)((now[i] >> 8) & 255u);
                changed += abs(after - before) > 40;
            }
            moved[glitch] += changed > 20;
        }
    }
    WPE_TEST_ASSERT_MSG(moved[0] == 0 && moved[1] >= 3 && moved[1] < 30, "%u, %u", moved[0], moved[1]);
    mesh->hologram = 0.0f;

    /* No shadow from it, in a world with a shadow-casting sun. */
    WPE_Light sun = wpe_light_default(WPE_LIGHT_DIRECTIONAL);
    sun.cast_shadows = true;
    const WPE_Entity sun_e = spawn_point(ecs, wpe_vec3(0, 0, 0));
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, sun_e, WPE_COMP_LIGHT, &sun, NULL));
    render_scene(renderer, sr, ecs, camera, &stats);
    const uint32_t casters = stats.shadow_casters;
    mesh_of(ecs, box)->hologram = 0.2f;
    render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(casters - 1, stats.shadow_casters);

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

static void step_afterimages(WPE_Ecs* ecs, WPE_Entity mover, float x, float dt) {
    WPE_Transform* t = wpe_ecs_get_component(ecs, mover, WPE_COMP_TRANSFORM);
    t->position.x = x;
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    WPE_TEST_ASSERT_OK(wpe_afterimages_update(ecs, dt));
}

/* Images are left on the beat and only after moving far enough, cover the whole subtree, stay where they were
 * left (plus the offset), fade out, and are freed with the component; a copied component shares none. */
static void test_graphics_afterimages_leave_and_fade(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Material white = wpe_material_solid(wpe_vec4(1, 1, 1, 1), 0.0f, 1.0f);
    WPE_Model* cube = NULL;
    WPE_TEST_ASSERT_OK(wpe_model_create_box(wpe_vec3(1, 1, 1), &white, &cube));
    const WPE_AssetHandle model = wpe_test_add_model(t.assets, "test/cube", cube);
    /* A root without a mesh, a body, a hidden mesh, and a blade under the body. */
    const WPE_Entity root = spawn_point(ecs, wpe_vec3(0, 0, 0));
    const WPE_Entity body = spawn_mesh(ecs, model, wpe_vec3(0, 0, 0));
    const WPE_Entity hidden = spawn_mesh(ecs, model, wpe_vec3(0, 0, 0));
    const WPE_Entity blade = spawn_mesh(ecs, model, wpe_vec3(0, 2, 0));
    const WPE_Entity bystander = spawn_mesh(ecs, model, wpe_vec3(0, 50, 0));
    mesh_of(ecs, hidden)->visible = false;
    WPE_TEST_ASSERT_OK(wpe_scene_set_parent(ecs, hidden, root, false));
    WPE_TEST_ASSERT_OK(wpe_scene_set_parent(ecs, body, root, false));
    WPE_TEST_ASSERT_OK(wpe_scene_set_parent(ecs, blade, body, false));
    WPE_Afterimages settings = wpe_afterimages_default();
    settings.interval = 0.1f;
    settings.spacing = 0.5f;
    settings.lifetime = 1.0f;
    settings.offset = wpe_vec3(0, 0, -0.25f);
    settings.color = wpe_vec4(0, 1, 0, 1);
    settings.transparency = 0.0f;
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, root, WPE_COMP_AFTERIMAGES, &settings, NULL));
    WPE_Afterimages* a = wpe_ecs_get_component(ecs, root, WPE_COMP_AFTERIMAGES);

    /* One at once: the body and the blade, not the hidden mesh or a mesh elsewhere. */
    step_afterimages(ecs, root, 0.0f, 0.05f);
    WPE_TEST_ASSERT_EQ_UINT(1, a->count);
    WPE_TEST_ASSERT_EQ_UINT(2, a->images[0].mesh_count);
    WPE_TEST_ASSERT(fabsf(a->images[0].meshes[1].world.m[3][1] - 2.0f) < 1e-5f);
    WPE_TEST_ASSERT(fabsf(a->images[0].meshes[1].world.m[3][2] + 0.25f) < 1e-5f);
    /* Time without movement leaves none; movement before its time neither; both do. */
    step_afterimages(ecs, root, 0.2f, 0.2f);
    WPE_TEST_ASSERT_EQ_UINT(1, a->count);
    step_afterimages(ecs, root, 2.0f, 0.05f);
    WPE_TEST_ASSERT_EQ_UINT(2, a->count);
    step_afterimages(ecs, root, 4.0f, 0.02f);
    WPE_TEST_ASSERT_EQ_UINT(2, a->count);
    WPE_TEST_ASSERT(fabsf(a->images[0].meshes[0].world.m[3][0]) < 1e-5f); /* Left where it was. */
    WPE_TEST_ASSERT(fabsf(a->images[1].meshes[0].world.m[3][0] - 2.0f) < 1e-5f);

    /* Drawn in the tint where it was left, by the age it has; none of it in the shadow pass or when hidden.
     */
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 96, .height = 64}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 8), wpe_quat_identity());
    a->images[0].age = 0.0f;
    WPE_SceneRenderStats stats;
    const WPE_Framebuffer* fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(0xFF00FF00u, pixel_at(fb, ecs, camera, wpe_vec3(0, 0, 0.25f)));
    a->images[0].age = 0.5f; /* Half way: a quarter faded. */
    const WPE_Color faded =
        pixel_at(render_scene(renderer, sr, ecs, camera, &stats), ecs, camera, wpe_vec3(0, 0, 0.25f));
    const uint32_t green = (faded >> 8) & 255u;
    WPE_TEST_ASSERT_MSG(green < 250 && green > 185, "green %u", green);
    /* Double-sided, its far side doesn't add to it (seen from both ends: one draws its far face first). */
    const WPE_Entity behind =
        spawn_camera(ecs, wpe_vec3(0, 0, -8), wpe_quat_from_axis_angle(wpe_vec3(0, 1, 0), 3.14159265f));
    const WPE_Entity cameras[2] = {camera, behind};
    const float faces[2] = {0.25f, -0.75f};
    for (int side = 0; side < 2; ++side) {
        WPE_Color shades[2];
        for (int doubled = 0; doubled < 2; ++doubled) {
            a->images[0].meshes[0].look.double_sided = doubled == 1;
            shades[doubled] = pixel_at(render_scene(renderer, sr, ecs, cameras[side], &stats), ecs,
                                       cameras[side], wpe_vec3(0, 0, faces[side]));
        }
        WPE_TEST_ASSERT_EQ_UINT(shades[0], shades[1]);
    }
    /* On top of its model it stays hidden. */
    a->visible = false;
    WPE_Transform* still = wpe_ecs_get_component(ecs, root, WPE_COMP_TRANSFORM);
    const float moved_x = still->position.x;
    still->position = wpe_vec3(0, 0, -0.25f); /* (Where the first image is.) */
    const WPE_Color model_color =
        pixel_at(render_scene(renderer, sr, ecs, camera, &stats), ecs, camera, wpe_vec3(0, 0, 0.25f));
    a->visible = true;
    WPE_TEST_ASSERT_EQ_UINT(model_color, pixel_at(render_scene(renderer, sr, ecs, camera, &stats), ecs,
                                                  camera, wpe_vec3(0, 0, 0.25f)));
    still->position = wpe_vec3(moved_x, 0, 0);
    a->visible = false;
    fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(0, count_color(fb, 0xFF00FF00u));
    a->visible = true;

    /* Turned off, those left fade away; a single one can be asked for; on again, one comes at once. */
    a->emitting = false;
    step_afterimages(ecs, root, 9.0f, 0.6f);
    WPE_TEST_ASSERT_EQ_UINT(1, a->count);
    step_afterimages(ecs, root, 12.0f, 0.6f);
    WPE_TEST_ASSERT_EQ_UINT(0, a->count);
    wpe_afterimages_leave(ecs, root);
    step_afterimages(ecs, root, 12.0f, 0.01f);
    step_afterimages(ecs, root, 12.0f, 0.01f);
    WPE_TEST_ASSERT_EQ_UINT(1, a->count);
    a->emitting = true;
    step_afterimages(ecs, root, 12.0f, 0.01f);
    WPE_TEST_ASSERT_EQ_UINT(2, a->count);
    wpe_afterimages_clear(ecs, root);
    WPE_TEST_ASSERT_EQ_UINT(0, a->count);

    /* No more than max_images: the oldest go. */
    a->max_images = 3;
    for (int i = 0; i < 6; ++i)
        step_afterimages(ecs, root, 20.0f + (float)i, 0.11f);
    WPE_TEST_ASSERT_EQ_UINT(3, a->count);
    WPE_TEST_ASSERT(fabsf(a->images[0].meshes[0].world.m[3][0] - 23.0f) < 1e-4f);

    /* A copy of the component starts empty (removing both frees every image once: the leak check). An image
     * outlives the meshes it shows. */
    const WPE_Afterimages copy = *a;
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, bystander, WPE_COMP_AFTERIMAGES, &copy, NULL));
    const WPE_Afterimages* other = wpe_ecs_get_component(ecs, bystander, WPE_COMP_AFTERIMAGES);
    WPE_TEST_ASSERT_EQ_UINT(0, other->count);
    WPE_TEST_ASSERT_OK(wpe_ecs_despawn(ecs, blade));
    WPE_TEST_ASSERT_OK(wpe_ecs_despawn(ecs, body));
    a = wpe_ecs_get_component(ecs, root, WPE_COMP_AFTERIMAGES);
    a->emitting = false;
    render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(2, a->images[0].mesh_count);
    WPE_TEST_ASSERT_OK(wpe_ecs_remove_component(ecs, root, WPE_COMP_AFTERIMAGES));

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* A skinned model's image keeps the pose it was left in while the model plays on. */
static void test_graphics_afterimages_keep_the_pose(void) {
    WPE_TestAssets t = wpe_test_assets_create(WPE_TEST_ASSETS_DIR, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_AssetHandle figure = wpe_test_load_model(t.assets, "meshes/RiggedFigure.glb");
    WPE_Entity root;
    WPE_TEST_ASSERT_OK(
        wpe_model_instantiate(ecs, t.assets, figure, &(WPE_InstantiateOptions){.animation = 0}, &root));
    WPE_Animator* animator = wpe_ecs_get_component(ecs, root, WPE_COMP_ANIMATOR);
    animator->time = 0.6f;
    wpe_animation_apply(ecs, animator);
    const WPE_Afterimages settings = wpe_afterimages_default();
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, root, WPE_COMP_AFTERIMAGES, &settings, NULL));
    step_afterimages(ecs, root, 0.0f, 0.01f);
    const WPE_Afterimages* a = wpe_ecs_get_component(ecs, root, WPE_COMP_AFTERIMAGES);
    WPE_TEST_ASSERT_EQ_UINT(1, a->count);
    const WPE_AfterimageMesh* mesh = &a->images[0].meshes[0];
    WPE_TEST_ASSERT(mesh->palette != NULL && mesh->look.joint_count > 10);
    const WPE_Mat4 before = mesh->palette[mesh->look.joint_count - 1];
    animator = wpe_ecs_get_component(ecs, root, WPE_COMP_ANIMATOR);
    animator->time = 1.1f;
    wpe_animation_apply(ecs, animator);
    step_afterimages(ecs, root, 3.0f, 0.1f);
    WPE_TEST_ASSERT_EQ_UINT(2, a->count);
    const WPE_Mat4 later = a->images[1].meshes[0].palette[mesh->look.joint_count - 1];
    WPE_TEST_ASSERT(
        memcmp(&before, &a->images[0].meshes[0].palette[mesh->look.joint_count - 1], sizeof before) == 0);
    WPE_TEST_ASSERT(fabsf(later.m[3][0] - before.m[3][0]) > 1.0f);
    wpe_ecs_destroy(ecs);
    wpe_asset_release(t.assets, figure);
    wpe_test_assets_destroy(&t);
}

/* Updates transforms, swings the springs and updates transforms again, `frames` times. */
static void step_springs(WPE_Ecs* ecs, uint32_t frames, float dt) {
    for (uint32_t f = 0; f < frames; ++f) {
        WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
        if (wpe_spring_bones_update(ecs, dt, NULL)) WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    }
}

/* A spring bone keeps its pose while its parent is still, trails behind when the parent moves (its tip
 * lagging), settles back, follows a new pose the animation gives it, never turns past max_angle, and only
 * ever changes its rotation. */
static void test_graphics_spring_bone_trails_and_settles(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Entity body = spawn_point(ecs, wpe_vec3(0, 2, 0));
    const WPE_Entity tail = spawn_point(ecs, wpe_vec3(0, 0, 0));
    WPE_TEST_ASSERT_OK(wpe_scene_set_parent(ecs, tail, body, false));
    WPE_Transform* tail_t = wpe_ecs_get_component(ecs, tail, WPE_COMP_TRANSFORM);
    /* Posed hanging down: +Y turned to -Y. */
    const WPE_Quat down = wpe_quat_from_axis_angle(wpe_vec3(1, 0, 0), 3.14159265f);
    tail_t->rotation = down;
    WPE_SpringBone settings = wpe_spring_bone_default();
    settings.tip = wpe_vec3(0, 1, 0);
    settings.wind = 0.0f;
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, tail, WPE_COMP_SPRING_BONE, &settings, NULL));
    WPE_SpringBone* spring = wpe_ecs_get_component(ecs, tail, WPE_COMP_SPRING_BONE);

    /* Still: it stays in its pose. */
    step_springs(ecs, 60, 1.0f / 60.0f);
    WPE_TEST_ASSERT(spring->started && spring->swing < 1e-3f);
    WPE_TEST_ASSERT_NEAR(1.0, wpe_vec3_length(wpe_vec3_sub(spring->point, wpe_vec3(0, 2, 0))), 1e-4);
    WPE_TEST_ASSERT_NEAR(1.0, spring->point.y, 1e-3);

    /* The body runs along +X: the tail trails behind it (its tip toward -X of the body). */
    WPE_Transform* body_t = wpe_ecs_get_component(ecs, body, WPE_COMP_TRANSFORM);
    float most = 0.0f, behind = 0.0f;
    for (int f = 0; f < 30; ++f) {
        body_t->position.x += 0.1f; /* 6 m/s. */
        step_springs(ecs, 1, 1.0f / 60.0f);
        most = fmaxf(most, spring->swing);
        behind = fminf(behind, spring->point.x - body_t->position.x);
        WPE_TEST_ASSERT(spring->swing <= settings.max_angle + 1e-3f);
    }
    WPE_TEST_ASSERT(behind < -0.1f);
    WPE_TEST_ASSERT_MSG(most > 0.15f, "most %f", (double)most);
    const WPE_Transform* tail_world = wpe_ecs_get_component(ecs, tail, WPE_COMP_TRANSFORM);
    const WPE_Vec3 tip_now = wpe_mat4_transform_point(&tail_world->world, settings.tip);
    WPE_TEST_ASSERT(wpe_vec3_length(wpe_vec3_sub(tip_now, spring->point)) < 1e-3f); /* (Drawn where it is.) */
    WPE_TEST_ASSERT(wpe_vec3_length(tail_t->position) < 1e-6f);                     /* (Only its rotation.) */

    /* It stops: the tail settles back into its pose. */
    step_springs(ecs, 240, 1.0f / 60.0f);
    WPE_TEST_ASSERT_MSG(spring->swing < 0.01f, "swing %f", (double)spring->swing);

    /* With a small max_angle the same run turns it no further than that, and right up to it. */
    spring->max_angle = 0.1f;
    most = 0.0f;
    for (int f = 0; f < 30; ++f) {
        body_t->position.x += 0.1f;
        step_springs(ecs, 1, 1.0f / 60.0f);
        most = fmaxf(most, spring->swing);
    }
    WPE_TEST_ASSERT_MSG(most <= 0.1f + 1e-3f && most > 0.09f, "most %f", (double)most);
    spring->max_angle = settings.max_angle;
    step_springs(ecs, 240, 1.0f / 60.0f);

    /* A new pose (the animation turning it to point along +Z): it swings over to it and settles there. */
    tail_t = wpe_ecs_get_component(ecs, tail, WPE_COMP_TRANSFORM);
    tail_t->rotation = wpe_quat_from_axis_angle(wpe_vec3(1, 0, 0), 1.5707963f);
    step_springs(ecs, 1, 1.0f / 60.0f);
    WPE_TEST_ASSERT(spring->swing > 0.5f); /* (Still near where it was.) */
    for (int f = 0; f < 240; ++f) {
        tail_t->rotation = wpe_quat_from_axis_angle(wpe_vec3(1, 0, 0), 1.5707963f); /* (Posed every frame.) */
        step_springs(ecs, 1, 1.0f / 60.0f);
    }
    WPE_TEST_ASSERT(spring->swing < 0.01f);
    WPE_TEST_ASSERT_NEAR(1.0, spring->point.z, 1e-2);

    /* Left in the pose it was written (no animation): it keeps swinging around that pose, not its own swing.
     */
    body_t->position.x += 0.5f;
    step_springs(ecs, 300, 1.0f / 60.0f);
    WPE_TEST_ASSERT(spring->swing < 0.01f);
    WPE_TEST_ASSERT_NEAR(1.0, spring->point.z, 1e-2);

    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* A slash sweeps along its curve when played: drawn while playing (a ribbon, thin at both ends), its head
 * entity following the head, and gone at the end. */
static void test_graphics_slash_sweeps(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 5), wpe_quat_identity());
    const WPE_Entity e = spawn_point(ecs, wpe_vec3(0, 0, 0));
    const WPE_Entity sparks = spawn_point(ecs, wpe_vec3(0, 0, 0));
    WPE_TEST_ASSERT_OK(wpe_scene_set_parent(ecs, sparks, e, false));
    WPE_Slash settings = wpe_slash_default();
    settings.points[0] = wpe_vec3(-2, 0, 0);
    settings.points[1] = wpe_vec3(-1, 1, 0);
    settings.points[2] = wpe_vec3(1, 1, 0);
    settings.points[3] = wpe_vec3(2, 0, 0);
    settings.width = 0.6f;
    settings.duration = 1.0f;
    settings.length = 0.5f;
    settings.color_head = settings.color_tail = wpe_vec4(1, 0, 1, 1);
    settings.blend = WPE_BILLBOARD_CUTOUT;
    settings.head = sparks;
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, e, WPE_COMP_SLASH, &settings, NULL));
    /* The curve's ends and middle. */
    WPE_TEST_ASSERT_NEAR(-2.0, wpe_slash_point(&settings, 0.0f).x, 1e-5);
    WPE_TEST_ASSERT_NEAR(0.75, wpe_slash_point(&settings, 0.5f).y, 1e-5);
    /* Evenly along a lopsided curve: halfway by length, not by parameter. */
    WPE_Slash lopsided = settings;
    lopsided.points[1] = wpe_vec3(-1.9f, 0.1f, 0);
    lopsided.points[2] = wpe_vec3(-1.8f, 0.2f, 0);
    const WPE_Vec3 middle = wpe_slash_point_along(&lopsided, 0.5f);
    float first = 0.0f, second = 0.0f;
    WPE_Vec3 previous = lopsided.points[0];
    for (int i = 1; i <= 400; ++i) {
        const WPE_Vec3 p = wpe_slash_point(&lopsided, (float)i / 400.0f);
        const float step = wpe_vec3_length(wpe_vec3_sub(p, previous));
        if (p.x <= middle.x)
            first += step;
        else
            second += step;
        previous = p;
    }
    WPE_TEST_ASSERT_NEAR(1.0, first / second, 0.03);
    lopsided.even = false;
    WPE_TEST_ASSERT(wpe_vec3_length(wpe_vec3_sub(wpe_slash_point_along(&lopsided, 0.5f), middle)) > 0.2f);

    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 48}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderStats stats;
    /* Not playing: nothing. */
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    const WPE_Framebuffer* fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(0, count_color(fb, 0xFFFF00FFu));
    /* Playing, a third of the way: the head (at 0.5 of the curve) leads, and the sparks are there. */
    wpe_slash_play(ecs, e);
    wpe_slash_update(ecs, 1.0f / 3.0f);
    const WPE_Vec3 head = ((WPE_Transform*)wpe_ecs_get_component(ecs, sparks, WPE_COMP_TRANSFORM))->position;
    WPE_TEST_ASSERT_NEAR(0.0, head.x, 1e-4);
    WPE_TEST_ASSERT_NEAR(0.75, head.y, 1e-4);
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_renderer_stats(renderer).draws);
    WPE_TEST_ASSERT(count_color(fb, 0xFFFF00FFu) > 20);
    /* Its screen distortion: none until asked for, then the visible piece on screen, from the tail at the
     * curve's start to the head above the middle. */
    WPE_Mat4 view, projection;
    WPE_TEST_ASSERT(wpe_scene_camera_matrices(ecs, camera, 64.0f / 48.0f, &view, &projection));
    const WPE_Mat4 view_projection = wpe_mat4_mul(&projection, &view);
    WPE_CurveDistortParams wakes[2];
    float wake_points[2 * WPE_SLASH_DISTORTION_POINTS * 3];
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_slash_distortions(ecs, &view_projection, 64, 48, wakes, wake_points, 2));
    ((WPE_Slash*)wpe_ecs_get_component(ecs, e, WPE_COMP_SLASH))->distortion = 4.0f;
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_slash_distortions(ecs, &view_projection, 64, 48, wakes, wake_points, 2));
    WPE_TEST_ASSERT_EQ_UINT(WPE_SLASH_DISTORTION_POINTS, wakes[0].point_count);
    WPE_TEST_ASSERT(wakes[0].points == wake_points && wakes[0].amplitude == 4.0f &&
                    wakes[0].strength == 1.0f);
    const float* last = &wakes[0].points[(WPE_SLASH_DISTORTION_POINTS - 1) * 3];
    WPE_TEST_ASSERT_NEAR(32.0, last[0], 1e-3);
    WPE_TEST_ASSERT(last[1] < 24.0f && wakes[0].points[0] < 32.0f && wakes[0].points[1] > last[1]);
    WPE_TEST_ASSERT(last[2] > 0.0f && last[2] < 1.0f);
    /* Done after its duration: stopped and not drawn. */
    wpe_slash_update(ecs, 0.7f);
    WPE_TEST_ASSERT(!((WPE_Slash*)wpe_ecs_get_component(ecs, e, WPE_COMP_SLASH))->playing);
    fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT_EQ_UINT(0, count_color(fb, 0xFFFF00FFu));
    /* A length above 1 shows the whole curve for most of the sweep: with 4, from a fifth of the duration to
     * four fifths; halfway its piece runs from the start (left) to the end (right), level with each other. */
    ((WPE_Slash*)wpe_ecs_get_component(ecs, e, WPE_COMP_SLASH))->length = 4.0f;
    wpe_slash_play(ecs, e);
    wpe_slash_update(ecs, 0.5f);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_slash_distortions(ecs, &view_projection, 64, 48, wakes, wake_points, 2));
    WPE_TEST_ASSERT_NEAR(64.0 - wakes[0].points[0], last[0], 1e-2);
    WPE_TEST_ASSERT_NEAR(wakes[0].points[1], last[1], 1e-2);
    WPE_TEST_ASSERT(wakes[0].points[0] < 20.0f);
    fb = render_scene(renderer, sr, ecs, camera, &stats);
    WPE_TEST_ASSERT(count_color(fb, 0xFFFF00FFu) > 20);

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* ---- Animated surfaces: scrolling textures and water --------------------------------------------------- */

static void test_graphics_surface_update_wraps(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Model* plane = NULL;
    WPE_TEST_ASSERT_OK(wpe_model_create_plane(1.0f, 1, NULL, &plane));
    const WPE_AssetHandle asset = wpe_test_add_model(t.assets, "test/plane", plane);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Entity e = spawn_mesh(ecs, asset, wpe_vec3(0, 0, 0));
    mesh_of(ecs, e)->uv_scroll = (WPE_Vec2){.x = 0.5f, .y = -0.25f};
    WPE_Water water = wpe_water_default();
    water.wavelength = 3.0f;
    water.speed = 1.0f;
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, e, WPE_COMP_WATER, &water, NULL));

    /* Offsets stay in [0, 2): 0.5 a second along U reaches 2 and starts over; -0.25 along V wraps below 0. */
    wpe_surface_update(ecs, 1.0f);
    WPE_TEST_ASSERT_NEAR(0.5, mesh_of(ecs, e)->uv_offset.x, 1e-6);
    WPE_TEST_ASSERT_NEAR(1.75, mesh_of(ecs, e)->uv_offset.y, 1e-6);
    for (int i = 0; i < 3; ++i)
        wpe_surface_update(ecs, 1.0f);
    WPE_TEST_ASSERT_NEAR(0.0, mesh_of(ecs, e)->uv_offset.x, 1e-6);
    WPE_TEST_ASSERT_NEAR(1.0, mesh_of(ecs, e)->uv_offset.y, 1e-6);
    /* The waves repeat every 3 wavelengths of travel: 9 s here, so 10 s in is 1 s in. */
    wpe_surface_update(ecs, 6.0f);
    const WPE_Water* live = wpe_ecs_get_component(ecs, e, WPE_COMP_WATER);
    WPE_TEST_ASSERT_NEAR(1.0, live->wpe__time, 1e-5);
    wpe_surface_update(ecs, -1.0f); /* Ignored. */
    WPE_TEST_ASSERT_NEAR(1.0, live->wpe__time, 1e-5);

    wpe_ecs_destroy(ecs);
    wpe_asset_release(t.assets, asset);
    wpe_test_assets_destroy(&t);
}

static void test_graphics_water_wave_is_periodic_with_matching_slopes(void) {
    WPE_WaveUniforms waves = {
        .amplitude = 0.4f, .wavelength = 3.0f, .speed = 1.5f, .shimmer = 0.3f, .time = 0.7f};
    const float period = 3.0f * 3.0f / 1.5f;
    for (float x = -4.0f; x <= 4.0f; x += 1.3f) {
        for (float z = -4.0f; z <= 4.0f; z += 1.7f) {
            float h, sx, sz, b, h2, sx2, sz2, b2;
            waves.time = 0.7f;
            wpe_water_wave(&waves, x, z, &h, &sx, &sz, &b);
            WPE_TEST_ASSERT(fabsf(h) <= waves.amplitude + 1e-5f);
            WPE_TEST_ASSERT(b >= 1.0f - waves.shimmer - 1e-5f && b <= 1.0f + waves.shimmer + 1e-5f);
            /* One period later: the same surface. */
            waves.time = 0.7f + period;
            wpe_water_wave(&waves, x, z, &h2, &sx2, &sz2, &b2);
            WPE_TEST_ASSERT_NEAR(h, h2, 1e-4);
            WPE_TEST_ASSERT_NEAR(b, b2, 1e-4);
            /* The slopes are the height's derivatives (central differences). */
            waves.time = 0.7f;
            const float d = 1e-3f;
            float hp, hm, unused1, unused2, unused3;
            wpe_water_wave(&waves, x + d, z, &hp, &unused1, &unused2, &unused3);
            wpe_water_wave(&waves, x - d, z, &hm, &unused1, &unused2, &unused3);
            WPE_TEST_ASSERT_NEAR(sx, (hp - hm) / (2.0f * d), 2e-3);
            wpe_water_wave(&waves, x, z + d, &hp, &unused1, &unused2, &unused3);
            wpe_water_wave(&waves, x, z - d, &hm, &unused1, &unused2, &unused3);
            WPE_TEST_ASSERT_NEAR(sz, (hp - hm) / (2.0f * d), 2e-3);
        }
    }
    float h, sx, sz, b;
    waves.wavelength = 0.0f; /* Invalid: flat. */
    wpe_water_wave(&waves, 1.0f, 2.0f, &h, &sx, &sz, &b);
    WPE_TEST_ASSERT(h == 0.0f && sx == 0.0f && sz == 0.0f && b == 1.0f);
}

static bool same_frame(const WPE_Framebuffer* fb, const WPE_Color* copy) {
    return memcmp(fb->color, copy, (size_t)fb->width * fb->height * sizeof *copy) == 0;
}

static void test_graphics_uv_offset_and_water_render(void) {
    WPE_TestAssets t = wpe_test_assets_create(WPE_TEST_ASSETS_DIR, 0);
    /* A textured plane seen from straight above, unlit so only the texture shows. */
    const WPE_AssetHandle water_model = wpe_test_load_model(t.assets, "meshes/water.glb");
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Entity surface = spawn_mesh(ecs, water_model, wpe_vec3(0, 0, 0));
    mesh_of(ecs, surface)->unlit = true;
    const WPE_Quat down = wpe_quat_from_axis_angle(wpe_vec3(1, 0, 0), -WPE_PI * 0.5f);
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 4, 0), down);
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 48}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    static WPE_Color still[64 * 48];

    /* Shifting the texture changes the picture; a whole repeat brings it back exactly. */
    const WPE_Framebuffer* fb = render_scene(renderer, sr, ecs, camera, NULL);
    memcpy(still, fb->color, sizeof still);
    mesh_of(ecs, surface)->uv_offset = (WPE_Vec2){.x = 0.25f, .y = 0.0f};
    WPE_TEST_ASSERT(!same_frame(render_scene(renderer, sr, ecs, camera, NULL), still));
    mesh_of(ecs, surface)->uv_offset = (WPE_Vec2){.x = 1.0f, .y = 0.0f};
    WPE_TEST_ASSERT(same_frame(render_scene(renderer, sr, ecs, camera, NULL), still));

    /* Waves move the vertices: an opaque plane's depth below the camera changes where the surface dips. */
    mesh_of(ecs, surface)->visible = false;
    const WPE_Material gray = wpe_material_solid(wpe_vec4(0.8f, 0.8f, 0.8f, 1), 0.0f, 1.0f);
    WPE_Model* grid = NULL;
    WPE_TEST_ASSERT_OK(wpe_model_create_plane(8.0f, 16, &gray, &grid));
    const WPE_AssetHandle grid_asset = wpe_test_add_model(t.assets, "test/grid", grid);
    const WPE_Entity pond = spawn_mesh(ecs, grid_asset, wpe_vec3(0, 0, 0));
    fb = render_scene(renderer, sr, ecs, camera, NULL);
    const size_t middle = (size_t)(fb->height / 2) * fb->width + fb->width / 2;
    const float flat_depth = fb->depth[middle];
    memcpy(still, fb->color, sizeof still);
    /* At 0.75 s both waves are below rest at the origin: 1 m amplitude sinks it by about 0.93 m. */
    WPE_Water water = {
        .amplitude = 1.0f, .wavelength = 3.0f, .speed = 1.0f, .shimmer = 0.5f, .wpe__time = 0.75f};
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, pond, WPE_COMP_WATER, &water, NULL));
    fb = render_scene(renderer, sr, ecs, camera, NULL);
    WPE_TEST_ASSERT(fb->depth[middle] > flat_depth); /* Farther from the camera above it. */
    WPE_TEST_ASSERT(!same_frame(fb, still));         /* Tilted normals and shimmer light it differently. */

    /* A mesh without a transform draws at the origin. */
    WPE_TEST_ASSERT_OK(wpe_ecs_remove_component(ecs, pond, WPE_COMP_WATER));
    WPE_TEST_ASSERT_OK(wpe_ecs_remove_component(ecs, pond, WPE_COMP_TRANSFORM));
    fb = render_scene(renderer, sr, ecs, camera, NULL);
    WPE_TEST_ASSERT_NEAR(flat_depth, fb->depth[middle], 1e-6);

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_asset_release(t.assets, water_model);
    wpe_asset_release(t.assets, grid_asset);
    wpe_test_assets_destroy(&t);
}

/* ---- Bulges in the ground -------------------------------------------------------------------------------
 */

static void test_graphics_bulge_shapes(void) {
    WPE_BulgeUniforms b = {.center = {{2, 1, 0}},
                           .dir_x = 1.0f,
                           .height = 0.8f,
                           .half_width = 1.0f,
                           .half_length = 3.0f,
                           .depth = 1.0f};
    /* A ridge: highest along its middle, flat again half its width before and behind it. */
    WPE_TEST_ASSERT_NEAR(0.8, wpe_bulge_offset(&b, 1, wpe_vec3(2, 1, 0)).y, 1e-6);
    WPE_TEST_ASSERT_NEAR(0.8, wpe_bulge_offset(&b, 1, wpe_vec3(2, 1, 1.5f)).y, 1e-6);
    const float side = wpe_bulge_offset(&b, 1, wpe_vec3(2.5f, 1, 0)).y;
    WPE_TEST_ASSERT(side > 0.2f && side < 0.7f);
    WPE_TEST_ASSERT_NEAR(side, wpe_bulge_offset(&b, 1, wpe_vec3(1.5f, 1, 0)).y, 1e-6);
    WPE_TEST_ASSERT(wpe_bulge_offset(&b, 1, wpe_vec3(3.01f, 1, 0)).y == 0.0f);
    /* Its ends slope down, and there is nothing past them. */
    const float end = wpe_bulge_offset(&b, 1, wpe_vec3(2, 1, 2.5f)).y;
    WPE_TEST_ASSERT(end > 0.0f && end < 0.8f);
    WPE_TEST_ASSERT(wpe_bulge_offset(&b, 1, wpe_vec3(2, 1, 3.0f)).y == 0.0f);
    /* It fades out below (and above) the surface, so a floor's underside stays put. */
    const float below = wpe_bulge_offset(&b, 1, wpe_vec3(2, 0.5f, 0)).y;
    WPE_TEST_ASSERT(below > 0.0f && below < 0.8f);
    WPE_TEST_ASSERT(wpe_bulge_offset(&b, 1, wpe_vec3(2, 0, 0)).y == 0.0f);
    WPE_TEST_ASSERT(wpe_bulge_offset(&b, 1, wpe_vec3(2, 2, 0)).y == 0.0f);
    /* Without a lean it only goes up; with one the crest goes forward by its share of the rise. */
    WPE_TEST_ASSERT(wpe_bulge_offset(&b, 1, wpe_vec3(2, 1, 0)).x == 0.0f);
    b.lean = 0.5f;
    WPE_TEST_ASSERT_NEAR(0.4, wpe_bulge_offset(&b, 1, wpe_vec3(2, 1, 0)).x, 1e-6);
    /* Turned a quarter, it runs along Z. */
    b.dir_x = 0.0f;
    b.dir_z = 1.0f;
    WPE_TEST_ASSERT_NEAR(0.8, wpe_bulge_offset(&b, 1, wpe_vec3(3.5f, 1, 0)).y, 1e-6);
    WPE_TEST_ASSERT_NEAR(0.4, wpe_bulge_offset(&b, 1, wpe_vec3(2, 1, 0)).z, 1e-6);
    WPE_TEST_ASSERT(wpe_bulge_offset(&b, 1, wpe_vec3(2, 1, 1.2f)).y == 0.0f);

    /* A ring: the same height all round at its radius, flat in the middle, leaning outward. */
    b.ring = true;
    b.radius = 3.0f;
    for (int i = 0; i < 8; ++i) {
        const float a = (float)i * WPE_PI / 4.0f;
        const WPE_Vec3 at = wpe_bulge_offset(&b, 1, wpe_vec3(2 + 3 * cosf(a), 1, 3 * sinf(a)));
        WPE_TEST_ASSERT_NEAR(0.8, at.y, 1e-5);
        WPE_TEST_ASSERT_NEAR(0.4 * (double)cosf(a), at.x, 1e-5);
        WPE_TEST_ASSERT_NEAR(0.4 * (double)sinf(a), at.z, 1e-5);
    }
    WPE_TEST_ASSERT(wpe_bulge_offset(&b, 1, wpe_vec3(2, 1, 0)).y == 0.0f);
    b.radius = 0.0f; /* A hump. */
    WPE_TEST_ASSERT_NEAR(0.8, wpe_bulge_offset(&b, 1, wpe_vec3(2, 1, 0)).y, 1e-6);

    /* Lumps only take away, and stay where they are in the world while the bulge passes. */
    b.rough = 0.5f;
    bool lumpy = false;
    for (int i = 0; i < 40; ++i) {
        b.center.x = 0.21f * (float)i;
        const float y = wpe_bulge_offset(&b, 1, wpe_vec3(b.center.x, 1, 0)).y;
        WPE_TEST_ASSERT(y >= 0.4f - 1e-5f && y <= 0.8f + 1e-5f);
        lumpy = lumpy || y < 0.65f;
    }
    WPE_TEST_ASSERT(lumpy);
    /* Two in one place add up; a dent takes away. */
    b.rough = 0.0f;
    WPE_BulgeUniforms both[2] = {b, b};
    both[1].height = -0.3f;
    WPE_TEST_ASSERT_NEAR(0.5, wpe_bulge_offset(both, 2, wpe_vec3(b.center.x, 1, 0)).y, 1e-6);
}

static void test_graphics_bulge_bends_the_ground(void) {
    WPE_TestAssets t = wpe_test_assets_create(WPE_TEST_ASSETS_DIR, 0);
    const WPE_Material gray = wpe_material_solid(wpe_vec4(0.8f, 0.8f, 0.8f, 1), 0.0f, 1.0f);
    WPE_Model* slab = NULL;
    WPE_TEST_ASSERT_OK(
        wpe_model_create_box_segments(wpe_vec3(8, 2, 8), (const uint32_t[3]){32, 2, 32}, &gray, &slab));
    const WPE_AssetHandle asset = wpe_test_add_model(t.assets, "test/slab", slab);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Entity ground = spawn_mesh(ecs, asset, wpe_vec3(0, -1, 0)); /* Its top at 0. */
    const WPE_Quat down = wpe_quat_from_axis_angle(wpe_vec3(1, 0, 0), -WPE_PI * 0.5f);
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 6, 0), down);
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 48}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    static WPE_Color still[64 * 48];
    const WPE_Framebuffer* fb = render_scene(renderer, sr, ecs, camera, NULL);
    const size_t middle = (size_t)(fb->height / 2) * fb->width + fb->width / 2;
    const float flat_depth = fb->depth[middle];
    memcpy(still, fb->color, sizeof still);

    /* A bulge leaves meshes that don't bend alone. */
    WPE_Bulge settings = wpe_bulge_default();
    settings.height = 1.0f;
    settings.rough = 0.0f;
    const WPE_Entity wave = spawn_mesh(ecs, WPE_ASSET_NONE, wpe_vec3(0, 0, 0));
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, wave, WPE_COMP_BULGE, &settings, NULL));
    WPE_TEST_ASSERT(same_frame(render_scene(renderer, sr, ecs, camera, NULL), still));
    WPE_TEST_ASSERT_NEAR(1.0, wpe_bulge_lift(ecs, wpe_vec3(0, 0, 0)), 1e-5);
    WPE_TEST_ASSERT(wpe_bulge_lift(ecs, wpe_vec3(3, 0, 0)) == 0.0f);

    /* The ground rises toward the camera, by as much as it bends, and its slopes are lit differently. */
    mesh_of(ecs, ground)->bend = 1.0f;
    fb = render_scene(renderer, sr, ecs, camera, NULL);
    const float full = fb->depth[middle];
    WPE_TEST_ASSERT(full < flat_depth);
    WPE_TEST_ASSERT(!same_frame(fb, still));
    mesh_of(ecs, ground)->bend = 0.5f;
    const float half = render_scene(renderer, sr, ecs, camera, NULL)->depth[middle];
    WPE_TEST_ASSERT(half < flat_depth && half > full);
    mesh_of(ecs, ground)->bend = 1.0f;

    /* It travels with its entity (elsewhere the middle is flat again), and a dent goes the other way. */
    WPE_Transform* at = wpe_ecs_get_component(ecs, wave, WPE_COMP_TRANSFORM);
    at->position.x = 2.0f;
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    WPE_TEST_ASSERT_NEAR(flat_depth, render_scene(renderer, sr, ecs, camera, NULL)->depth[middle], 1e-6);
    at->position.x = 0.0f;
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    WPE_Bulge* live = wpe_ecs_get_component(ecs, wave, WPE_COMP_BULGE);
    live->height = -0.5f;
    WPE_TEST_ASSERT(render_scene(renderer, sr, ecs, camera, NULL)->depth[middle] > flat_depth);

    /* Hidden, flat, far away or broken settings: the picture is the still ground's, bit for bit. */
    live->visible = false;
    WPE_TEST_ASSERT(same_frame(render_scene(renderer, sr, ecs, camera, NULL), still));
    *live = settings;
    live->height = 0.0f;
    WPE_TEST_ASSERT(same_frame(render_scene(renderer, sr, ecs, camera, NULL), still));
    *live = settings;
    live->width = 0.0f;
    WPE_TEST_ASSERT(same_frame(render_scene(renderer, sr, ecs, camera, NULL), still));
    *live = settings;
    at->position.y = 5.0f;
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    WPE_TEST_ASSERT(same_frame(render_scene(renderer, sr, ecs, camera, NULL), still));

    /* A floor just out of the picture still shows the part a bulge pushes into it. */
    at->position.y = 0.0f;
    live->height = 3.0f;
    WPE_Transform* eye = wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM);
    eye->rotation = wpe_quat_identity();
    eye->position = wpe_vec3(0, 3.6f, 4);
    WPE_Camera* lens = wpe_ecs_get_component(ecs, camera, WPE_COMP_CAMERA);
    lens->fov_y = 0.6f; /* Sees no lower than 1.1 m where the slab ends, 8 m away. */
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    fb = render_scene(renderer, sr, ecs, camera, NULL);
    bool seen = false;
    for (size_t i = 0; i < (size_t)fb->width * fb->height; ++i)
        seen = seen || fb->depth[i] < 1.0f;
    WPE_TEST_ASSERT(seen);

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_asset_release(t.assets, asset);
    wpe_test_assets_destroy(&t);
}

/* ---- Blob shadows -------------------------------------------------------------------------------------- */

static void test_graphics_blob_shadow_amount(void) {
    const WPE_BlobShadowUniforms b = {.position = {{1, 2, 0}},
                                      .radius = 1.0f,
                                      .opacity = 0.8f,
                                      .reach = 4.0f,
                                      .softness = 0.5f,
                                      .shrink = 0.5f};
    /* Right below: the full opacity in the middle (soft edge: the inner half), fading to the rim. */
    WPE_TEST_ASSERT_NEAR(0.8, wpe_blob_shadow_amount(&b, wpe_vec3(1, 2, 0)), 1e-6);
    WPE_TEST_ASSERT_NEAR(0.8, wpe_blob_shadow_amount(&b, wpe_vec3(1.4f, 2, 0)), 1e-6);
    WPE_TEST_ASSERT_NEAR(0.4, wpe_blob_shadow_amount(&b, wpe_vec3(1, 2, 0.75f)), 1e-5); /* Halfway out. */
    WPE_TEST_ASSERT_NEAR(0.0, wpe_blob_shadow_amount(&b, wpe_vec3(2.01f, 2, 0)), 0.0);
    /* 2 m down (half its reach): half as dark, the radius three quarters. */
    WPE_TEST_ASSERT_NEAR(0.4, wpe_blob_shadow_amount(&b, wpe_vec3(1, 0, 0)), 1e-6);
    WPE_TEST_ASSERT(wpe_blob_shadow_amount(&b, wpe_vec3(1.7f, 0, 0)) > 0.0f);
    WPE_TEST_ASSERT_NEAR(0.0, wpe_blob_shadow_amount(&b, wpe_vec3(1.8f, 0, 0)), 0.0);
    /* Gone at its reach; above the point only up to half the radius. */
    WPE_TEST_ASSERT_NEAR(0.0, wpe_blob_shadow_amount(&b, wpe_vec3(1, -2, 0)), 0.0);
    WPE_TEST_ASSERT(wpe_blob_shadow_amount(&b, wpe_vec3(1, 2.4f, 0)) > 0.7f);
    WPE_TEST_ASSERT_NEAR(0.0, wpe_blob_shadow_amount(&b, wpe_vec3(1, 2.6f, 0)), 0.0);
    /* Softness 0: a hard edge. */
    const WPE_BlobShadowUniforms hard = {
        .position = {{0, 0, 0}}, .radius = 1.0f, .opacity = 1.0f, .reach = 4.0f, .softness = 0.0f};
    WPE_TEST_ASSERT_NEAR(1.0, wpe_blob_shadow_amount(&hard, wpe_vec3(0.99f, 0, 0)), 1e-6);
    /* Shrink 1: gone to nothing at its reach, so a quarter of the radius left 3 m down; 0: no smaller. */
    WPE_BlobShadowUniforms shrinking = hard;
    shrinking.shrink = 1.0f;
    WPE_TEST_ASSERT(wpe_blob_shadow_amount(&shrinking, wpe_vec3(0.24f, -3, 0)) > 0.0f);
    WPE_TEST_ASSERT_NEAR(0.0, wpe_blob_shadow_amount(&shrinking, wpe_vec3(0.26f, -3, 0)), 0.0);
    WPE_TEST_ASSERT(wpe_blob_shadow_amount(&hard, wpe_vec3(0.99f, -3, 0)) > 0.0f);
}

static void test_graphics_blob_shadow_render(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Material gray = wpe_material_solid(wpe_vec4(0.8f, 0.8f, 0.8f, 1), 0.0f, 1.0f);
    WPE_Model *plane = NULL, *box = NULL;
    WPE_TEST_ASSERT_OK(wpe_model_create_plane(8.0f, 1, &gray, &plane));
    WPE_TEST_ASSERT_OK(wpe_model_create_box(wpe_vec3(0.5f, 0.5f, 0.5f), &gray, &box));
    const WPE_AssetHandle plane_asset = wpe_test_add_model(t.assets, "test/floor", plane);
    const WPE_AssetHandle box_asset = wpe_test_add_model(t.assets, "test/crate", box);
    /* A floor seen from straight above, and a crate hanging over its middle. */
    const WPE_Entity floor = spawn_mesh(ecs, plane_asset, wpe_vec3(0, 0, 0));
    const WPE_Entity crate = spawn_mesh(ecs, box_asset, wpe_vec3(0, 1, 0));
    mesh_of(ecs, floor)->unlit = true;
    mesh_of(ecs, crate)->unlit = true;
    const WPE_Quat down = wpe_quat_from_axis_angle(wpe_vec3(1, 0, 0), -WPE_PI * 0.5f);
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 6, 0), down);
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 48}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    static WPE_Color plain[64 * 48];
    const WPE_Framebuffer* fb = render_scene(renderer, sr, ecs, camera, NULL);
    memcpy(plain, fb->color, sizeof plain);

    /* The crate drops a shadow from above itself: the floor around it darkens, the crate (its own) doesn't,
     * and the corners (out of its radius) stay. */
    WPE_BlobShadow blob = wpe_blob_shadow_default();
    blob.radius = 1.5f;
    blob.opacity = 1.0f;
    blob.offset = wpe_vec3(0, 1, 0);
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, crate, WPE_COMP_BLOB_SHADOW, &blob, NULL));
    fb = render_scene(renderer, sr, ecs, camera, NULL);
    const size_t width = fb->width, middle = (size_t)(fb->height / 2) * width + width / 2;
    WPE_TEST_ASSERT_EQ_UINT(plain[middle], fb->color[middle]);
    WPE_TEST_ASSERT_EQ_UINT(plain[0], fb->color[0]);
    uint32_t darker = 0;
    for (size_t i = 0; i < width * fb->height; ++i) {
        const uint32_t before = plain[i] & 0xFFu, after = fb->color[i] & 0xFFu;
        WPE_TEST_ASSERT(after <= before);
        darker += after < before;
    }
    WPE_TEST_ASSERT(darker > 20);

    /* A floor that doesn't receive shadows doesn't take it. */
    mesh_of(ecs, floor)->receive_shadows = false;
    WPE_TEST_ASSERT(same_frame(render_scene(renderer, sr, ecs, camera, NULL), plain));

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_asset_release(t.assets, plane_asset);
    wpe_asset_release(t.assets, box_asset);
    wpe_test_assets_destroy(&t);
}

/* A floor under more blob shadows than one draw takes: those nearest the camera win. */
static void test_graphics_blob_shadow_crowd(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Material gray = wpe_material_solid(wpe_vec4(0.8f, 0.8f, 0.8f, 1), 0.0f, 1.0f);
    WPE_Model* plane = NULL;
    WPE_TEST_ASSERT_OK(wpe_model_create_plane(12.0f, 1, &gray, &plane));
    const WPE_AssetHandle plane_asset = wpe_test_add_model(t.assets, "test/floor", plane);
    mesh_of(ecs, spawn_mesh(ecs, plane_asset, wpe_vec3(0, 0, 0)))->unlit = true;
    /* The camera looks down at x = 4; a crowd stands near the floor's middle, one under the camera. */
    const WPE_Quat down = wpe_quat_from_axis_angle(wpe_vec3(1, 0, 0), -WPE_PI * 0.5f);
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(4, 6, 0), down);
    WPE_BlobShadow blob = wpe_blob_shadow_default();
    blob.opacity = 1.0f;
    for (uint32_t i = 0; i < WPE_MAX_DRAW_BLOB_SHADOWS + 2; ++i) {
        const WPE_Entity e = wpe_ecs_spawn(ecs);
        WPE_Transform tr = wpe_transform_identity();
        tr.position = wpe_vec3(-0.5f + 0.1f * (float)i, 1, 0);
        WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, e, WPE_COMP_TRANSFORM, &tr, NULL));
        WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, e, WPE_COMP_BLOB_SHADOW, &blob, NULL));
    }
    const WPE_Entity hero = wpe_ecs_spawn(ecs);
    WPE_Transform tr = wpe_transform_identity();
    tr.position = wpe_vec3(4, 1, 0);
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, hero, WPE_COMP_TRANSFORM, &tr, NULL));
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, hero, WPE_COMP_BLOB_SHADOW, &blob, NULL));
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 48}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    static WPE_Color with_hero[64 * 48];
    memcpy(with_hero, render_scene(renderer, sr, ecs, camera, NULL)->color, sizeof with_hero);
    /* The hero's shadow is in the picture: without it, the frame differs. */
    WPE_TEST_ASSERT_OK(wpe_ecs_remove_component(ecs, hero, WPE_COMP_BLOB_SHADOW));
    WPE_TEST_ASSERT(!same_frame(render_scene(renderer, sr, ecs, camera, NULL), with_hero));

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_asset_release(t.assets, plane_asset);
    wpe_test_assets_destroy(&t);
}

/* ---- Wind ---------------------------------------------------------------------------------------------- */

static void test_graphics_wind_offset_bends_by_height(void) {
    WPE_WindUniforms wind = {.dir_x = 0.6f,
                             .dir_z = 0.8f,
                             .amount = 0.5f,
                             .gust_k = 2.0f * WPE_PI / 10.0f,
                             .gust_speed = 4.0f,
                             .flutter = 0.3f,
                             .time = 1.3f,
                             .height = wpe_vec3(0.0f, 0.5f, 0.0f), /* From y = -1 to y = 1. */
                             .height_base = 0.5f};
    for (float x = -5.0f; x <= 5.0f; x += 1.1f) {
        for (float t = 0.0f; t < 6.0f; t += 0.7f) {
            wind.time = t;
            const WPE_Vec3 world = wpe_vec3(x, 0.0f, 0.5f * x);
            /* The bottom stays; below it too. */
            const WPE_Vec3 base = wpe_wind_offset(&wind, world, wpe_vec3(0, -1.0f, 0));
            WPE_TEST_ASSERT(base.x == 0.0f && base.y == 0.0f && base.z == 0.0f);
            WPE_TEST_ASSERT(wpe_wind_offset(&wind, world, wpe_vec3(0, -3.0f, 0)).x == 0.0f);
            /* The top moves along the direction, at most the amount with all the flutter. */
            const WPE_Vec3 top = wpe_wind_offset(&wind, world, wpe_vec3(0, 1.0f, 0));
            const float sway = top.x * wind.dir_x + top.z * wind.dir_z;
            WPE_TEST_ASSERT_NEAR(0.0, top.y, 0.0);
            WPE_TEST_ASSERT_NEAR(0.0, top.x * wind.dir_z - top.z * wind.dir_x, 1e-6); /* Nothing across it. */
            WPE_TEST_ASSERT(fabsf(sway) <= wind.amount * (1.0f + wind.flutter) + 1e-5f);
            /* Halfway up moves a quarter as far (it bends), above the top no further than the top. */
            const WPE_Vec3 middle = wpe_wind_offset(&wind, world, wpe_vec3(0, 0.0f, 0));
            WPE_TEST_ASSERT_NEAR(0.25 * sway, middle.x * wind.dir_x + middle.z * wind.dir_z, 1e-5);
            WPE_TEST_ASSERT_NEAR(top.x, wpe_wind_offset(&wind, world, wpe_vec3(0, 5.0f, 0)).x, 1e-6);
        }
    }
    /* Without flutter it always leans downwind: a quarter of the amount at least. */
    wind.flutter = 0.0f;
    for (float t = 0.0f; t < 6.0f; t += 0.3f) {
        wind.time = t;
        const WPE_Vec3 top = wpe_wind_offset(&wind, wpe_vec3(1, 0, 2), wpe_vec3(0, 1.0f, 0));
        const float sway = top.x * wind.dir_x + top.z * wind.dir_z;
        WPE_TEST_ASSERT(sway >= 0.25f * wind.amount - 1e-5f && sway <= wind.amount + 1e-5f);
    }
    wind.amount = 0.0f;
    WPE_TEST_ASSERT(wpe_wind_offset(&wind, wpe_vec3(1, 0, 2), wpe_vec3(0, 1.0f, 0)).x == 0.0f);

    /* The clock: advances, wraps after an hour, ignores negative and non-finite steps. */
    WPE_WindSettings settings = wpe_wind_default();
    wpe_wind_advance(&settings, 2.5f);
    WPE_TEST_ASSERT_NEAR(2.5, settings.time, 1e-6);
    wpe_wind_advance(&settings, -1.0f);
    wpe_wind_advance(&settings, NAN);
    WPE_TEST_ASSERT_NEAR(2.5, settings.time, 1e-6);
    wpe_wind_advance(&settings, 3600.0f);
    WPE_TEST_ASSERT_NEAR(2.5, settings.time, 1e-3);
    wpe_wind_advance(NULL, 1.0f);
}

/* The mean column of the lit pixels in rows [y0, y1), or -1 if none. */
static float lit_column(const WPE_Framebuffer* fb, uint32_t y0, uint32_t y1) {
    double sum = 0.0;
    uint32_t count = 0;
    for (uint32_t y = y0; y < y1; ++y) {
        for (uint32_t x = 0; x < fb->width; ++x) {
            if ((fb->color[(size_t)y * fb->width + x] & 0x00FFFFFFu) == 0) continue;
            sum += x;
            ++count;
        }
    }
    return count ? (float)(sum / count) : -1.0f;
}

static void test_graphics_wind_sways_meshes(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    /* A tall thin post, its bottom at the entity's origin, seen from the front. */
    const WPE_Material white = wpe_material_solid(wpe_vec4(1, 1, 1, 1), 0.0f, 1.0f);
    WPE_Model* post = NULL;
    WPE_TEST_ASSERT_OK(wpe_model_create_box(wpe_vec3(0.2f, 2.0f, 0.2f), &white, &post));
    const WPE_AssetHandle asset = wpe_test_add_model(t.assets, "test/post", post);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Entity e = spawn_mesh(ecs, asset, wpe_vec3(0, 1, 0));
    mesh_of(ecs, e)->unlit = true;
    const WPE_Entity sun = wpe_ecs_spawn(ecs); /* Straight down, casting shadows. */
    WPE_Transform st = wpe_transform_identity();
    st.rotation = wpe_quat_from_axis_angle(wpe_vec3(1, 0, 0), -WPE_PI * 0.5f);
    WPE_Light light = wpe_light_default(WPE_LIGHT_DIRECTIONAL);
    light.cast_shadows = true;
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, sun, WPE_COMP_TRANSFORM, &st, NULL));
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(ecs, sun, WPE_COMP_LIGHT, &light, NULL));
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 1, 4), wpe_quat_identity());
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 64}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));
    WPE_SceneRenderSettings settings = wpe_scene_render_settings_default();
    settings.wind = (WPE_WindSettings){
        .direction = {.x = 2.0f, .y = 0.0f}, .strength = 0.5f, .gust_speed = 4.0f, .gust_size = 10.0f};

    float still_top = 0.0f, still_bottom = 0.0f;
    /* Still, swaying, then with no strength (still again). The sun's shadow map sways with it. */
    static float still_shadow[1024 * 1024];
    for (int pass = 0; pass < 3; ++pass) {
        mesh_of(ecs, e)->wind = pass ? 1.0f : 0.0f;
        if (pass == 2) settings.wind.strength = 0.0f;
        WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
        WPE_TEST_ASSERT_OK(wpe_renderer_begin_frame(
            renderer,
            &(WPE_ClearDesc){.clear_color = true, .color = 0xFF000000u, .clear_depth = true, .depth = 1.0f}));
        WPE_TEST_ASSERT_OK(wpe_scene_render(sr, renderer, ecs, camera, &settings, NULL));
        WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(renderer));
        const WPE_Framebuffer* fb = wpe_renderer_framebuffer(renderer);
        const float top = lit_column(fb, 19, 23), bottom = lit_column(fb, 41, 45);
        WPE_TEST_ASSERT(top >= 0.0f && bottom >= 0.0f);
        const WPE_ShadowSampler* shadow = wpe_scene_renderer_shadow_map(sr);
        WPE_TEST_ASSERT(shadow && shadow->size == 1024);
        const bool same_shadow = memcmp(shadow->depth, still_shadow, sizeof still_shadow) == 0;
        if (pass == 0) {
            still_top = top;
            still_bottom = bottom;
            WPE_TEST_ASSERT_NEAR(still_top, still_bottom, 0.5);
            memcpy(still_shadow, shadow->depth, sizeof still_shadow);
        } else if (pass == 2) {
            WPE_TEST_ASSERT_NEAR(still_top, top, 1e-6);
            WPE_TEST_ASSERT(same_shadow);
        } else {
            WPE_TEST_ASSERT(!same_shadow);
            /* At time 0 the gust is halfway: the top leans 0.5 x (0.25 + 0.75 / 2) m toward +X, to the right;
             * the bottom stays. */
            WPE_TEST_ASSERT(top > still_top + 2.0f);
            WPE_TEST_ASSERT_NEAR(still_bottom, bottom, 0.5);
        }
    }

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_asset_release(t.assets, asset);
    wpe_test_assets_destroy(&t);
}

/* ---- Scene transitions ----------------------------------------------------------------------------------
 */

static uint32_t covered_count(const WPE_Framebuffer* fb) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < fb->width * fb->height; ++i)
        n += fb->color[i] == 0xFF000000u;
    return n;
}

static void test_graphics_transition_shapes(void) {
    WPE_Color pixels[8 * 4];
    WPE_Framebuffer fb = {.width = 8, .height = 4, .color = pixels};
    const WPE_Color white = 0xFFFFFFFFu;
    WPE_Transition t = wpe_transition_default(WPE_TRANSITION_FADE);
#define RESET()                                                                                              \
    for (int i = 0; i < 32; ++i)                                                                             \
    pixels[i] = white

    /* Nothing at 0; a fade blends every pixel; everything is the color at 1. */
    RESET();
    wpe_transition_cover(&fb, &t, 0.0f, false);
    WPE_TEST_ASSERT_EQ_UINT(white, pixels[5]);
    wpe_transition_cover(&fb, &t, 0.5f, false);
    WPE_TEST_ASSERT_EQ_UINT(0xFF7F7F7Fu, pixels[5]);
    RESET();
    wpe_transition_cover(&fb, &t, 1.0f, false);
    WPE_TEST_ASSERT_EQ_UINT(32, covered_count(&fb));

    /* A wipe closes from the left and opens toward the right: half covered either way, other halves. */
    t.kind = WPE_TRANSITION_WIPE;
    RESET();
    wpe_transition_cover(&fb, &t, 0.5f, false);
    WPE_TEST_ASSERT(pixels[0] == 0xFF000000u && pixels[3] == 0xFF000000u && pixels[4] == white);
    RESET();
    wpe_transition_cover(&fb, &t, 0.5f, true);
    WPE_TEST_ASSERT(pixels[3] == white && pixels[4] == 0xFF000000u && pixels[7] == 0xFF000000u);
    WPE_TEST_ASSERT_EQ_UINT(16, covered_count(&fb));

    /* An iris closes on its center: the corners go first, the middle last. */
    t.kind = WPE_TRANSITION_IRIS;
    RESET();
    wpe_transition_cover(&fb, &t, 0.5f, false);
    WPE_TEST_ASSERT(pixels[0] == 0xFF000000u && pixels[1 * 8 + 3] == white);
    RESET();
    wpe_transition_cover(&fb, &t, 1.0f, false);
    WPE_TEST_ASSERT_EQ_UINT(32, covered_count(&fb));

    /* A dissolve turns pixels over in the dither order: exactly half at 0.5, in every 4x4 block. */
    t.kind = WPE_TRANSITION_DISSOLVE;
    t.color = wpe_vec3(0, 0, 0);
    RESET();
    wpe_transition_cover(&fb, &t, 0.5f, false);
    WPE_TEST_ASSERT_EQ_UINT(16, covered_count(&fb));
    RESET();
    wpe_transition_cover(&fb, &t, 0.25f, false);
    WPE_TEST_ASSERT_EQ_UINT(8, covered_count(&fb));
#undef RESET

    /* Names. */
    WPE_TransitionKind kind = WPE_TRANSITION_NONE;
    WPE_TEST_ASSERT(wpe_transition_from_name("iris", &kind) && kind == WPE_TRANSITION_IRIS);
    WPE_TEST_ASSERT(!wpe_transition_from_name("swirl", &kind));
    WPE_TEST_ASSERT_EQ_STR("dissolve", wpe_transition_name(WPE_TRANSITION_DISSOLVE));
}

static void test_graphics_scene_render_frustum_culling(void) {
    WPE_TestAssets t = wpe_test_assets_create(WPE_TEST_ASSETS_DIR, 32);
    const WPE_AssetHandle model = wpe_test_load_model(t.assets, "meshes/damaged_helmet.glb");
    WPE_Ecs* ecs = make_world(t.assets);
    WPE_Entity root;
    WPE_TEST_ASSERT_OK(wpe_model_instantiate(ecs, t.assets, model, NULL, &root));
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 5), wpe_quat_identity());
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));

    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 48}, &renderer));
    WPE_SceneRenderer* sr = NULL;
    WPE_TEST_ASSERT_OK(wpe_scene_renderer_create(&sr));

    /* Looking at the helmet: one primitive drawn. */
    WPE_SceneRenderStats stats;
    WPE_TEST_ASSERT_OK(wpe_renderer_begin_frame(renderer, NULL));
    WPE_TEST_ASSERT_OK(wpe_scene_render(sr, renderer, ecs, camera, NULL, &stats));
    WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(renderer));
    WPE_TEST_ASSERT_EQ_UINT(1, stats.primitives_submitted);
    WPE_TEST_ASSERT_EQ_UINT(0, stats.primitives_culled);
    WPE_TEST_ASSERT(wpe_renderer_stats(renderer).fragments_shaded > 100);

    /* Turned around: culled before reaching the rasterizer. */
    ((WPE_Transform*)wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM))->rotation =
        wpe_quat_from_axis_angle(wpe_vec3(0, 1, 0), WPE_PI);
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    WPE_TEST_ASSERT_OK(wpe_renderer_begin_frame(renderer, NULL));
    WPE_TEST_ASSERT_OK(wpe_scene_render(sr, renderer, ecs, camera, NULL, &stats));
    WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(renderer));
    WPE_TEST_ASSERT_EQ_UINT(0, stats.primitives_submitted);
    WPE_TEST_ASSERT_EQ_UINT(1, stats.primitives_culled);

    /* Invisible mesh renderers are skipped; invalid cameras are rejected. */
    WPE_EcsPoolView meshes;
    WPE_TEST_ASSERT_OK(wpe_ecs_pool_view(ecs, WPE_COMP_MESH, &meshes));
    ((WPE_MeshRenderer*)meshes.data)->visible = false;
    WPE_TEST_ASSERT_OK(wpe_renderer_begin_frame(renderer, NULL));
    WPE_TEST_ASSERT_OK(wpe_scene_render(sr, renderer, ecs, camera, NULL, &stats));
    wpe_log_set_stderr_enabled(false);
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_INVALID_ARG,
                           wpe_scene_render(sr, renderer, ecs, root, NULL, &stats));
    wpe_log_set_stderr_enabled(true);
    WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(renderer));
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_renderer_stats(renderer).draws);

    wpe_scene_renderer_destroy(sr);
    wpe_renderer_destroy(renderer);
    wpe_ecs_destroy(ecs);
    wpe_asset_release(t.assets, model);
    wpe_test_assets_destroy(&t);
}

static void test_graphics_camera_matrices_validation(void) {
    WPE_TestAssets t = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = make_world(t.assets);
    const WPE_Entity camera = spawn_camera(ecs, wpe_vec3(0, 0, 0), wpe_quat_identity());
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    WPE_Mat4 view, proj;
    WPE_TEST_ASSERT(wpe_scene_camera_matrices(ecs, camera, 1.5f, &view, &proj));
    WPE_TEST_ASSERT(!wpe_scene_camera_matrices(ecs, camera, 0.0f, &view, &proj));

    WPE_Camera* c = wpe_ecs_get_component(ecs, camera, WPE_COMP_CAMERA);
    c->near_z = 0.0f;
    WPE_TEST_ASSERT(!wpe_scene_camera_matrices(ecs, camera, 1.0f, &view, &proj));
    *c = wpe_camera_default();
    c->orthographic = true;
    c->ortho_height = 4.0f;
    WPE_TEST_ASSERT(wpe_scene_camera_matrices(ecs, camera, 2.0f, &view, &proj));
    /* Orthographic: the top edge of a 4-unit-tall view maps to NDC y = 1. */
    const WPE_Vec4 top = wpe_mat4_mul_vec4(&proj, wpe_vec4(0, 2, -1, 1));
    WPE_TEST_ASSERT_NEAR(1.0, top.y, 1e-5);

    /* A camera with zero scale has no valid view. */
    ((WPE_Transform*)wpe_ecs_get_component(ecs, camera, WPE_COMP_TRANSFORM))->scale = wpe_vec3(0, 0, 0);
    WPE_TEST_ASSERT_OK(wpe_scene_update_transforms(ecs));
    WPE_TEST_ASSERT(!wpe_scene_camera_matrices(ecs, camera, 1.0f, &view, &proj));
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&t);
}

/* ---- 2D ------------------------------------------------------------------------------------------- */

static void test_graphics_draw2d_text_is_pixel_exact(void) {
    WPE_BitmapFont* font = NULL;
    WPE_TEST_ASSERT_OK(wpe_font_load(ASSET("fonts/small.png"), &font));
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 40, .height = 20}, &renderer));
    WPE_Draw2D* d = NULL;
    WPE_TEST_ASSERT_OK(wpe_draw2d_create(&d));

    WPE_TEST_ASSERT_OK(
        wpe_renderer_begin_frame(renderer, &(WPE_ClearDesc){.clear_color = true, .color = 0xFF000000u}));
    wpe_draw2d_begin(d, 40, 20);
    wpe_draw2d_text(d, font, 3, 4, "AB", 0xFFFFFFFFu, 1.0f);
    WPE_TEST_ASSERT_OK(wpe_draw2d_submit(d, renderer));
    WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(renderer));

    /* Every framebuffer pixel equals the atlas glyph texel it should show (ink white, rest black). */
    const WPE_Framebuffer* fb = wpe_renderer_framebuffer(renderer);
    const WPE_TextureLevel* atlas = &font->atlas->levels[0];
    const WPE_FontGlyph* glyphs[2] = {wpe_font_glyph(font, 'A'), wpe_font_glyph(font, 'B')};
    uint32_t pen = 3, ink = 0;
    for (int g = 0; g < 2; ++g) {
        for (uint32_t y = 0; y < glyphs[g]->height; ++y) {
            for (uint32_t x = 0; x < glyphs[g]->width; ++x) {
                const uint32_t texel = atlas->texels[(glyphs[g]->y + y) * atlas->width + glyphs[g]->x + x];
                const WPE_Color expected = (texel >> 24) ? 0xFFFFFFFFu : 0xFF000000u;
                WPE_TEST_ASSERT_EQ_UINT(expected, fb->color[(4 + y) * 40 + pen + x]);
                ink += expected == 0xFFFFFFFFu;
            }
        }
        pen += glyphs[g]->width + font->glyph_spacing;
    }
    WPE_TEST_ASSERT(ink > 10);
    /* Nothing outside the text area was touched. */
    for (uint32_t x = 0; x < 40; ++x)
        WPE_TEST_ASSERT_EQ_UINT(0xFF000000u, fb->color[x]);

    /* Rectangles blend over 3D content and respect alpha. */
    WPE_TEST_ASSERT_OK(
        wpe_renderer_begin_frame(renderer, &(WPE_ClearDesc){.clear_color = true, .color = 0xFF0000FFu}));
    wpe_draw2d_begin(d, 40, 20);
    wpe_draw2d_rect(d, (WPE_Rect){0, 0, 10, 10}, wpe_color_rgba8(255, 0, 0, 128));
    wpe_draw2d_rect(d, (WPE_Rect){20, 0, 0, 10}, 0xFFFFFFFFu); /* zero-size: ignored */
    WPE_TEST_ASSERT_OK(wpe_draw2d_submit(d, renderer));
    WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(renderer));
    WPE_TEST_ASSERT_EQ_UINT(wpe_color_rgba8(128, 0, 127, 255), fb->color[5 * 40 + 5]);
    WPE_TEST_ASSERT_EQ_UINT(0xFF0000FFu, fb->color[5 * 40 + 15]);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_renderer_stats(renderer).draws);

    wpe_draw2d_destroy(d);
    wpe_renderer_destroy(renderer);
    wpe_font_destroy(font);
}

/* ---- Debug lines ------------------------------------------------------------------------------------ */

static uint32_t count_color(const WPE_Framebuffer* fb, WPE_Color color) {
    uint32_t count = 0;
    for (uint32_t i = 0; i < fb->width * fb->height; ++i)
        count += fb->color[i] == color;
    return count;
}

static void test_graphics_debug_lines(void) {
    WPE_Renderer* renderer = NULL;
    WPE_TEST_ASSERT_OK(wpe_renderer_create(&(WPE_RendererDesc){.width = 64, .height = 48}, &renderer));
    WPE_DebugLines* lines = NULL;
    WPE_TEST_ASSERT_OK(wpe_debug_lines_create(&lines));
    const WPE_Mat4 identity = wpe_mat4_identity(); /* World coordinates are clip coordinates. */
    const WPE_Framebuffer* fb = wpe_renderer_framebuffer(renderer);
    const WPE_ClearDesc clear = {
        .clear_color = true, .color = 0xFF000000u, .clear_depth = true, .depth = 1.0f};

    /* A horizontal line across half the screen covers one pixel row of 32 pixels. */
    WPE_TEST_ASSERT_OK(wpe_renderer_begin_frame(renderer, &clear));
    wpe_debug_lines_begin(lines, &identity, 64, 48, 1.0f);
    wpe_debug_lines_add(lines, wpe_vec3(-0.5f, 0.01f, 0.0f), wpe_vec3(0.5f, 0.01f, 0.0f), 0xFFFF0000u);
    /* Entirely behind the near plane: rejected. */
    wpe_debug_lines_add(lines, wpe_vec3(0.0f, 0.0f, -2.0f), wpe_vec3(0.5f, 0.5f, -3.0f), 0xFF00FF00u);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_debug_lines_count(lines));
    WPE_TEST_ASSERT_OK(wpe_debug_lines_submit(lines, renderer, true));
    WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(renderer));
    WPE_TEST_ASSERT_EQ_UINT(32, count_color(fb, 0xFFFF0000u));
    WPE_TEST_ASSERT_EQ_UINT(0xFFFF0000u, fb->color[23 * 64 + 32]);
    WPE_TEST_ASSERT_NEAR(1.0, fb->depth[23 * 64 + 32], 0); /* No depth writes. */

    /* A wider vertical line: 3 pixel columns over half the height. */
    WPE_TEST_ASSERT_OK(wpe_renderer_begin_frame(renderer, &clear));
    wpe_debug_lines_begin(lines, &identity, 64, 48, 3.0f);
    wpe_debug_lines_add(lines, wpe_vec3(0.01f, -0.5f, 0.0f), wpe_vec3(0.01f, 0.5f, 0.0f), 0xFF00FF00u);
    WPE_TEST_ASSERT_OK(wpe_debug_lines_submit(lines, renderer, true));
    WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(renderer));
    WPE_TEST_ASSERT_EQ_UINT(3 * 24, count_color(fb, 0xFF00FF00u));

    /* Depth testing hides lines behind the stored depth unless disabled. */
    const WPE_ClearDesc near_depth = {
        .clear_color = true, .color = 0xFF000000u, .clear_depth = true, .depth = 0.25f};
    for (int test = 0; test < 2; ++test) {
        WPE_TEST_ASSERT_OK(wpe_renderer_begin_frame(renderer, &near_depth));
        wpe_debug_lines_begin(lines, &identity, 64, 48, 1.0f);
        wpe_debug_lines_add(lines, wpe_vec3(-0.5f, 0.01f, 0.0f), wpe_vec3(0.5f, 0.01f, 0.0f), 0xFFFF0000u);
        WPE_TEST_ASSERT_OK(wpe_debug_lines_submit(lines, renderer, test == 0));
        WPE_TEST_ASSERT_OK(wpe_renderer_end_frame(renderer));
        WPE_TEST_ASSERT_EQ_UINT(test == 0 ? 0u : 32u, count_color(fb, 0xFFFF0000u));
    }
    wpe_debug_lines_destroy(lines);
    wpe_renderer_destroy(renderer);
}

WPE_TEST_MAIN(
    WPE_TEST_CASE(test_graphics_sample_linear_step_and_clamp),
    WPE_TEST_CASE(test_graphics_sample_rotation_slerps_shortest_path),
    WPE_TEST_CASE(test_graphics_sample_cubic_spline), WPE_TEST_CASE(test_graphics_instantiate_rigged_figure),
    WPE_TEST_CASE(test_graphics_animation_crossfade),
    WPE_TEST_CASE(test_graphics_animation_crossfade_between_clips),
    WPE_TEST_CASE(test_graphics_animation_layer), WPE_TEST_CASE(test_graphics_animation_unkeyed_nodes_rest),
    WPE_TEST_CASE(test_graphics_sky_gradient_sun_and_occlusion), WPE_TEST_CASE(test_graphics_sky_clouds),
    WPE_TEST_CASE(test_graphics_sky_panorama), WPE_TEST_CASE(test_graphics_reflection_color),
    WPE_TEST_CASE(test_graphics_mesh_reflection), WPE_TEST_CASE(test_graphics_snow_cover),
    WPE_TEST_CASE(test_graphics_instantiate_validates_and_cleans_up),
    WPE_TEST_CASE(test_graphics_material_vertex_shader_skinning),
    WPE_TEST_CASE(test_graphics_material_projected_uvs), WPE_TEST_CASE(test_graphics_material_texture_blend),
    WPE_TEST_CASE(test_graphics_shininess_range), WPE_TEST_CASE(test_graphics_scene_render_frustum_culling),
    WPE_TEST_CASE(test_graphics_billboard_corners), WPE_TEST_CASE(test_graphics_billboard_animation),
    WPE_TEST_CASE(test_graphics_billboard_draws_frames_and_blends),
    WPE_TEST_CASE(test_graphics_mesh_shadow_unlit_and_sides),
    WPE_TEST_CASE(test_graphics_mesh_overlay_and_transparency),
    WPE_TEST_CASE(test_graphics_smooth_materials_blend_glass_in_dithered_scenes),
    WPE_TEST_CASE(test_graphics_mesh_clip_plane), WPE_TEST_CASE(test_graphics_skinned_mesh_mirrored),
    WPE_TEST_CASE(test_graphics_particles_emit_and_expire), WPE_TEST_CASE(test_graphics_particles_move),
    WPE_TEST_CASE(test_graphics_particles_are_deterministic), WPE_TEST_CASE(test_graphics_particles_draw),
    WPE_TEST_CASE(test_graphics_particles_stretch_into_streaks),
    WPE_TEST_CASE(test_graphics_particles_spawn_shapes), WPE_TEST_CASE(test_graphics_particles_burst_outward),
    WPE_TEST_CASE(test_graphics_particles_flutter), WPE_TEST_CASE(test_graphics_particles_leaves),
    WPE_TEST_CASE(test_graphics_particles_bounce), WPE_TEST_CASE(test_graphics_particles_slide),
    WPE_TEST_CASE(test_graphics_particles_debris_settings),
    WPE_TEST_CASE(test_graphics_particles_draw_debris), WPE_TEST_CASE(test_graphics_particles_attractor),
    WPE_TEST_CASE(test_graphics_trail_records_and_draws), WPE_TEST_CASE(test_graphics_marks_lay_and_draw),
    WPE_TEST_CASE(test_graphics_lightning_shapes_and_draws), WPE_TEST_CASE(test_graphics_flame_trails),
    WPE_TEST_CASE(test_graphics_flame_shape_and_draws),
    WPE_TEST_CASE(test_graphics_rope_hangs_swings_and_draws),
    WPE_TEST_CASE(test_graphics_cloth_hangs_blows_and_draws),
    WPE_TEST_CASE(test_graphics_spring_bone_trails_and_settles),
    WPE_TEST_CASE(test_graphics_afterimages_leave_and_fade),
    WPE_TEST_CASE(test_graphics_afterimages_keep_the_pose), WPE_TEST_CASE(test_graphics_dissolve_cut),
    WPE_TEST_CASE(test_graphics_coat_parts), WPE_TEST_CASE(test_graphics_hologram),
    WPE_TEST_CASE(test_graphics_slash_sweeps), WPE_TEST_CASE(test_graphics_anim_states),
    WPE_TEST_CASE(test_graphics_surface_update_wraps),
    WPE_TEST_CASE(test_graphics_water_wave_is_periodic_with_matching_slopes),
    WPE_TEST_CASE(test_graphics_wind_offset_bends_by_height), WPE_TEST_CASE(test_graphics_wind_sways_meshes),
    WPE_TEST_CASE(test_graphics_uv_offset_and_water_render), WPE_TEST_CASE(test_graphics_bulge_shapes),
    WPE_TEST_CASE(test_graphics_bulge_bends_the_ground), WPE_TEST_CASE(test_graphics_blob_shadow_amount),
    WPE_TEST_CASE(test_graphics_blob_shadow_render), WPE_TEST_CASE(test_graphics_blob_shadow_crowd),
    WPE_TEST_CASE(test_graphics_transition_shapes), WPE_TEST_CASE(test_graphics_camera_matrices_validation),
    WPE_TEST_CASE(test_graphics_draw2d_text_is_pixel_exact), WPE_TEST_CASE(test_graphics_debug_lines))
