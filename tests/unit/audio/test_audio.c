#include "wpe_test.h"
#include "wpe_test_assets.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "audio/audio.h"
#include "core/alloc.h"
#include "core/log.h"
#include "platform/platform.h"
#include "scene/scene.h"

/* Scratch files live below the test's working directory. */
#define ROOT "audio_scratch"
#define RATE 48000u

static void quiet(bool on) {
    wpe_log_set_stderr_enabled(!on);
}

typedef struct Fixture {
    WPE_TestAssets assets;
    WPE_Ecs* ecs;
    WPE_Audio* audio;
    float* buffer; /* Render scratch: one second of stereo. */
} Fixture;

static Fixture make_fixture(void) {
    WPE_TEST_ASSERT_OK(wpe_directory_create(ROOT "/sounds"));
    wpe_test_write_wav(ROOT "/sounds/beep.wav", 1, 22050, 22050 / 4,
                       440.0f); /* 0.25 s mono at another rate */
    wpe_test_write_wav(ROOT "/sounds/stereo.wav", 2, RATE, RATE / 2, 330.0f); /* 0.5 s stereo */
    wpe_test_write_wav(ROOT "/sounds/long.wav", 1, RATE, RATE * 2, 220.0f);   /* 2 s mono */
    WPE_File* file = NULL;
    WPE_TEST_ASSERT_OK(wpe_file_open(ROOT "/sounds/not_audio.wav", true, &file));
    WPE_TEST_ASSERT_OK(wpe_file_write(file, "hello", 5));
    WPE_TEST_ASSERT_OK(wpe_file_close(file));

    Fixture f = {.assets = wpe_test_assets_create(ROOT, 0)};
    WPE_TEST_ASSERT_OK(wpe_ecs_create(&f.ecs));
    WPE_TEST_ASSERT_OK(wpe_scene_register_components(f.ecs));
    WPE_TEST_ASSERT_OK(wpe_audio_create(
        &(WPE_AudioDesc){.ecs = f.ecs, .assets = f.assets.assets, .no_device = true, .sample_rate = RATE},
        &f.audio));
    f.buffer = wpe_alloc((size_t)RATE * 2 * sizeof(float));
    WPE_TEST_ASSERT(f.buffer != NULL);
    return f;
}

static void free_fixture(Fixture* f) {
    wpe_audio_destroy(f->audio);
    wpe_ecs_destroy(f->ecs);
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_asset_manager_stats(f->assets.assets).assets);
    wpe_test_assets_destroy(&f->assets);
    wpe_free(f->buffer);
}

static WPE_AssetHandle load_sound(Fixture* f, const char* path) {
    WPE_AssetHandle h = WPE_ASSET_NONE;
    WPE_TEST_ASSERT_OK(wpe_asset_load(f->assets.assets, WPE_ASSET_SOUND, path, &h));
    return h;
}

/* Mixes `frames` stereo frames and returns the RMS of the left and right channels. */
static void render(Fixture* f, uint32_t frames, float* out_left, float* out_right) {
    WPE_TEST_ASSERT(frames <= RATE);
    WPE_TEST_ASSERT_OK(wpe_audio_render(f->audio, f->buffer, frames));
    double left = 0.0, right = 0.0;
    for (uint32_t i = 0; i < frames; ++i) {
        left += (double)f->buffer[2 * i] * f->buffer[2 * i];
        right += (double)f->buffer[2 * i + 1] * f->buffer[2 * i + 1];
    }
    if (out_left) *out_left = (float)sqrt(left / frames);
    if (out_right) *out_right = (float)sqrt(right / frames);
}

static float render_rms(Fixture* f, uint32_t frames) {
    float left = 0.0f, right = 0.0f;
    render(f, frames, &left, &right);
    return 0.5f * (left + right);
}

/* Advances time in 10 ms blocks (render + update), like a game loop. */
static void advance(Fixture* f, float seconds) {
    const uint32_t block = RATE / 100;
    for (float t = 0.0f; t < seconds; t += 0.01f) {
        WPE_TEST_ASSERT_OK(wpe_audio_render(f->audio, f->buffer, block));
        WPE_TEST_ASSERT_OK(wpe_audio_update(f->audio));
    }
}

static void test_audio_sound_assets(void) {
    Fixture f = make_fixture();
    const WPE_AssetHandle beep = load_sound(&f, "sounds/beep.wav");
    double seconds = 0.0;
    uint32_t channels = 0;
    WPE_TEST_ASSERT(wpe_audio_sound_info(f.assets.assets, beep, &seconds, &channels));
    WPE_TEST_ASSERT_NEAR(0.25, seconds, 1e-3);
    WPE_TEST_ASSERT_EQ_UINT(1, channels);
    WPE_TEST_ASSERT(!wpe_audio_sound_info(f.assets.assets, WPE_ASSET_NONE, &seconds, &channels));

    WPE_AssetHandle bad = WPE_ASSET_NONE;
    quiet(true);
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_UNSUPPORTED,
                           wpe_asset_load(f.assets.assets, WPE_ASSET_SOUND, "sounds/not_audio.wav", &bad));
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_NOT_FOUND,
                           wpe_asset_load(f.assets.assets, WPE_ASSET_SOUND, "sounds/missing.wav", &bad));
    quiet(false);
    const WPE_AudioStats stats = wpe_audio_stats(f.audio);
    WPE_TEST_ASSERT(!stats.device);
    WPE_TEST_ASSERT_EQ_UINT(RATE, stats.sample_rate);
    WPE_TEST_ASSERT_EQ_UINT(2, stats.channels);
    wpe_asset_release(f.assets.assets, beep);
    free_fixture(&f);
}

static void test_audio_one_shot_plays_and_finishes(void) {
    Fixture f = make_fixture();
    const WPE_AssetHandle beep = load_sound(&f, "sounds/beep.wav");
    WPE_TEST_ASSERT_NEAR(0.0, render_rms(&f, 4800), 0); /* Silence before anything plays. */

    const WPE_Voice voice = wpe_audio_play(f.audio, beep, NULL);
    WPE_TEST_ASSERT(voice != WPE_VOICE_NONE);
    WPE_TEST_ASSERT_EQ_UINT(2, wpe_asset_ref_count(f.assets.assets, beep)); /* The voice holds one. */
    float left = 0.0f, right = 0.0f;
    render(&f, 4800, &left, &right);
    /* A 0.5-amplitude sine has RMS ~0.354; a mono 2D sound plays on both channels. */
    WPE_TEST_ASSERT_MSG(left > 0.2f && right > 0.2f, "rms %f %f", (double)left, (double)right);
    WPE_TEST_ASSERT(wpe_audio_is_playing(f.audio, voice));

    advance(&f, 0.4f); /* Past its 0.25 s length (resampled from 22.05 kHz). */
    WPE_TEST_ASSERT(!wpe_audio_is_playing(f.audio, voice));
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_audio_stats(f.audio).voices);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_asset_ref_count(f.assets.assets, beep));
    WPE_TEST_ASSERT_NEAR(0.0, render_rms(&f, 4800), 1e-6);

    /* Looping one-shots continue until stopped; stale ids are ignored. */
    const WPE_Voice loop = wpe_audio_play(f.audio, beep, &(WPE_AudioPlayDesc){.loop = true});
    advance(&f, 0.6f);
    WPE_TEST_ASSERT(wpe_audio_is_playing(f.audio, loop));
    wpe_audio_stop(f.audio, loop);
    WPE_TEST_ASSERT(!wpe_audio_is_playing(f.audio, loop));
    wpe_audio_stop(f.audio, loop);
    wpe_audio_stop(f.audio, voice);
    WPE_TEST_ASSERT_EQ_UINT(WPE_VOICE_NONE, wpe_audio_play(f.audio, WPE_ASSET_NONE, NULL));
    wpe_asset_release(f.assets.assets, beep);
    free_fixture(&f);
}

static void test_audio_pitch_changes_duration(void) {
    Fixture f = make_fixture();
    const WPE_AssetHandle sound = load_sound(&f, "sounds/stereo.wav"); /* 0.5 s */
    const WPE_Voice fast = wpe_audio_play(f.audio, sound, &(WPE_AudioPlayDesc){.pitch = 2.0f});
    const WPE_Voice normal = wpe_audio_play(f.audio, sound, NULL);
    advance(&f, 0.35f);
    WPE_TEST_ASSERT(!wpe_audio_is_playing(f.audio, fast)); /* Done after ~0.25 s. */
    WPE_TEST_ASSERT(wpe_audio_is_playing(f.audio, normal));
    advance(&f, 0.3f);
    WPE_TEST_ASSERT(!wpe_audio_is_playing(f.audio, normal));
    wpe_asset_release(f.assets.assets, sound);
    free_fixture(&f);
}

/* A playing voice's pitch changes at once: a 0.5 s sound sped up to 2 halfway through ends 0.125 s later. */
static void test_audio_voice_pitch_changes(void) {
    Fixture f = make_fixture();
    const WPE_AssetHandle sound = load_sound(&f, "sounds/stereo.wav"); /* 0.5 s */
    const WPE_Voice voice = wpe_audio_play(f.audio, sound, NULL);
    advance(&f, 0.25f);
    wpe_audio_set_voice_pitch(f.audio, voice, 2.0f);
    wpe_audio_set_voice_pitch(f.audio, voice, 0.0f); /* Refused (logged): still 2. */
    advance(&f, 0.08f);
    WPE_TEST_ASSERT(wpe_audio_is_playing(f.audio, voice));
    advance(&f, 0.1f);
    WPE_TEST_ASSERT(!wpe_audio_is_playing(f.audio, voice));
    wpe_audio_set_voice_pitch(f.audio, voice, 1.0f); /* A stale id: nothing. */
    wpe_asset_release(f.assets.assets, sound);
    free_fixture(&f);
}

static void test_audio_time_scale_slows_effects(void) {
    Fixture f = make_fixture();
    const WPE_AssetHandle sound = load_sound(&f, "sounds/stereo.wav"); /* 0.5 s */
    WPE_TEST_ASSERT_NEAR(1.0, wpe_audio_time_scale(f.audio), 0);
    /* At half speed an effect played at pitch 2 runs its normal 0.5 s; music keeps its speed (0.25 s). */
    wpe_audio_set_time_scale(f.audio, 0.5f);
    const WPE_Voice effect = wpe_audio_play(f.audio, sound, &(WPE_AudioPlayDesc){.pitch = 2.0f});
    const WPE_Voice music =
        wpe_audio_play(f.audio, sound, &(WPE_AudioPlayDesc){.pitch = 2.0f, .bus = WPE_AUDIO_BUS_MUSIC});
    advance(&f, 0.35f);
    WPE_TEST_ASSERT(wpe_audio_is_playing(f.audio, effect));
    WPE_TEST_ASSERT(!wpe_audio_is_playing(f.audio, music));
    advance(&f, 0.3f);
    WPE_TEST_ASSERT(!wpe_audio_is_playing(f.audio, effect));

    /* At a standstill effects hold where they are, silently, and resume when time runs again. */
    wpe_audio_set_time_scale(f.audio, 1.0f);
    const WPE_Voice held = wpe_audio_play(f.audio, sound, NULL);
    advance(&f, 0.2f);
    wpe_audio_set_time_scale(f.audio, 0.0f);
    advance(&f, 1.0f);
    WPE_TEST_ASSERT(wpe_audio_is_playing(f.audio, held));
    WPE_TEST_ASSERT_NEAR(0.0, render_rms(&f, 4800), 1e-4);
    const WPE_Voice late =
        wpe_audio_play(f.audio, sound, NULL); /* Started during the standstill: held too. */
    advance(&f, 0.6f);
    WPE_TEST_ASSERT(wpe_audio_is_playing(f.audio, late));
    wpe_audio_set_time_scale(f.audio, 1.0f);
    WPE_TEST_ASSERT(render_rms(&f, 4800) > 0.1f);
    advance(&f, 0.25f); /* The rest of the held one (0.3 s, minus the render above). */
    WPE_TEST_ASSERT(!wpe_audio_is_playing(f.audio, held));
    WPE_TEST_ASSERT(wpe_audio_is_playing(f.audio, late));
    advance(&f, 0.3f);
    WPE_TEST_ASSERT(!wpe_audio_is_playing(f.audio, late));

    /* The UI bus keeps its speed at a standstill: a menu's click plays in a paused game. */
    wpe_audio_set_time_scale(f.audio, 0.0f);
    const WPE_Voice click = wpe_audio_play(f.audio, sound, &(WPE_AudioPlayDesc){.bus = WPE_AUDIO_BUS_UI});
    WPE_TEST_ASSERT(render_rms(&f, 4800) > 0.1f);
    advance(&f, 0.45f);
    WPE_TEST_ASSERT(!wpe_audio_is_playing(f.audio, click));
    wpe_audio_set_time_scale(f.audio, 1.0f);

    /* Nonsense is ignored. */
    wpe_audio_set_time_scale(f.audio, -1.0f);
    wpe_audio_set_time_scale(f.audio, NAN);
    WPE_TEST_ASSERT_NEAR(1.0, wpe_audio_time_scale(f.audio), 0);
    wpe_asset_release(f.assets.assets, sound);
    free_fixture(&f);
}

static void test_audio_volume_buses(void) {
    Fixture f = make_fixture();
    const WPE_AssetHandle sound = load_sound(&f, "sounds/long.wav");
    wpe_audio_play(f.audio, sound, NULL);
    const float full = render_rms(&f, 4800);
    wpe_audio_set_volume(f.audio, WPE_AUDIO_BUS_EFFECTS, 0.5f);
    render_rms(&f, 4800); /* Let volume smoothing settle. */
    const float half = render_rms(&f, 4800);
    WPE_TEST_ASSERT_MSG(fabsf(half / full - 0.5f) < 0.05f, "ratio %f", (double)(half / full));
    WPE_TEST_ASSERT_NEAR(0.5, wpe_audio_volume(f.audio, WPE_AUDIO_BUS_EFFECTS), 0);
    wpe_audio_set_volume(f.audio, WPE_AUDIO_BUS_MUSIC, 0.0f); /* Other bus: no effect. */
    render_rms(&f, 4800);
    WPE_TEST_ASSERT_NEAR(half, render_rms(&f, 4800), half * 0.05);
    wpe_audio_set_volume(f.audio, WPE_AUDIO_BUS_MASTER, 0.0f);
    render_rms(&f, 4800);
    WPE_TEST_ASSERT_NEAR(0.0, render_rms(&f, 4800), 1e-4);
    wpe_asset_release(f.assets.assets, sound);
    free_fixture(&f);
}

/* A voice fades to a new volume from wherever it is; one played silent fades in from nothing. */
static void test_audio_voice_volume_fades(void) {
    Fixture f = make_fixture();
    const WPE_AssetHandle sound = load_sound(&f, "sounds/long.wav");
    const WPE_Voice voice =
        wpe_audio_play(f.audio, sound, &(WPE_AudioPlayDesc){.volume = 0.8f, .loop = true});
    const float full = render_rms(&f, 4800);
    wpe_audio_set_voice_volume(f.audio, voice, 0.4f, 0.0f); /* At once (1 ms). */
    render_rms(&f, 480);
    const float half = render_rms(&f, 4800);
    WPE_TEST_ASSERT_MSG(fabsf(half / full - 0.5f) < 0.05f, "ratio %f", (double)(half / full));
    wpe_audio_set_voice_volume(f.audio, voice, 0.0f, 0.5f); /* Down over half a second... */
    const float early = render_rms(&f, 4800);               /* ...0.1 s in: most of it still there... */
    WPE_TEST_ASSERT(early > half * 0.6f && early < half);
    advance(&f, 0.5f);
    WPE_TEST_ASSERT_NEAR(0.0, render_rms(&f, 4800), 1e-4); /* ...then silent, still playing. */
    WPE_TEST_ASSERT(wpe_audio_is_playing(f.audio, voice));
    wpe_audio_set_voice_volume(f.audio, voice, 0.8f, 0.0f); /* And back. */
    render_rms(&f, 480);
    WPE_TEST_ASSERT_NEAR(full, render_rms(&f, 4800), full * 0.05);
    wpe_audio_set_voice_volume(f.audio, voice, -1.0f, 0.0f); /* Refused (logged): unchanged. */
    WPE_TEST_ASSERT_NEAR(full, render_rms(&f, 4800), full * 0.05);
    wpe_audio_stop(f.audio, voice);
    wpe_audio_set_voice_volume(f.audio, voice, 1.0f, 0.0f); /* A stale id: nothing. */
    /* Played (almost) silent, then faded in. */
    const WPE_Voice quiet =
        wpe_audio_play(f.audio, sound, &(WPE_AudioPlayDesc){.volume = 1e-9f, .loop = true});
    render_rms(&f, 480); /* (A new voice's gain settles over its first few milliseconds.) */
    WPE_TEST_ASSERT_NEAR(0.0, render_rms(&f, 4800), 1e-4);
    wpe_audio_set_voice_volume(f.audio, quiet, 0.8f, 0.0f);
    render_rms(&f, 480);
    WPE_TEST_ASSERT_NEAR(full, render_rms(&f, 4800), full * 0.05);
    wpe_audio_stop(f.audio, quiet);
    wpe_asset_release(f.assets.assets, sound);
    free_fixture(&f);
}

/* Turned up past the volume it started at, a voice plays at the new volume, undistorted: set every frame
 * (an engine following its revs) from a near-silent start, or faded up from a quiet one. */
static void test_audio_voice_volume_rises_above_start(void) {
    Fixture f = make_fixture();
    const WPE_AssetHandle sound = load_sound(&f, "sounds/long.wav");
    const WPE_Voice reference =
        wpe_audio_play(f.audio, sound, &(WPE_AudioPlayDesc){.volume = 0.5f, .loop = true});
    render_rms(&f, 480);
    const float full = render_rms(&f, 4800);
    wpe_audio_stop(f.audio, reference);
    WPE_TEST_ASSERT_OK(wpe_audio_update(f.audio));
    const WPE_Voice engine =
        wpe_audio_play(f.audio, sound, &(WPE_AudioPlayDesc){.volume = 1e-4f, .loop = true});
    float rms = 0.0f;
    for (int frame = 0; frame < 30; ++frame) {
        wpe_audio_set_voice_volume(f.audio, engine, 0.5f, 0.0f);
        rms = render_rms(&f, RATE / 60);
        WPE_TEST_ASSERT_OK(wpe_audio_update(f.audio));
    }
    WPE_TEST_ASSERT_MSG(fabsf(rms / full - 1.0f) < 0.05f, "rms %f full %f", (double)rms, (double)full);
    wpe_audio_stop(f.audio, engine);
    WPE_TEST_ASSERT_OK(wpe_audio_update(f.audio));
    /* A fade up from 0.05 to 0.5: halfway there in the middle, then all of it (a clipped wave would be
     * louder than the reference: its peaks flattened at the fader). */
    const WPE_Voice quiet =
        wpe_audio_play(f.audio, sound, &(WPE_AudioPlayDesc){.volume = 0.05f, .loop = true});
    render_rms(&f, 480);
    wpe_audio_set_voice_volume(f.audio, quiet, 0.5f, 0.4f);
    advance(&f, 0.18f);
    const float middle = render_rms(&f, 960);
    WPE_TEST_ASSERT_MSG(middle > full * 0.4f && middle < full * 0.7f, "middle %f", (double)middle);
    advance(&f, 0.3f);
    rms = render_rms(&f, 4800);
    WPE_TEST_ASSERT_MSG(fabsf(rms / full - 1.0f) < 0.05f, "rms %f full %f", (double)rms, (double)full);
    /* Down to silence at once, and up again from it. */
    wpe_audio_set_voice_volume(f.audio, quiet, 0.0f, 0.0f);
    render_rms(&f, 480);
    WPE_TEST_ASSERT_NEAR(0.0, render_rms(&f, 4800), 1e-4);
    wpe_audio_set_voice_volume(f.audio, quiet, 0.0f, 0.5f);
    wpe_audio_set_voice_volume(f.audio, quiet, 0.5f, 0.0f);
    render_rms(&f, 480);
    WPE_TEST_ASSERT_NEAR(full, render_rms(&f, 4800), full * 0.05);
    wpe_audio_stop(f.audio, quiet);
    wpe_asset_release(f.assets.assets, sound);
    free_fixture(&f);
}

/* A bus's low-pass muffles high sounds and lets low ones through; 0 turns it off; the master sets every bus.
 */
static void test_audio_lowpass(void) {
    Fixture f = make_fixture();
    wpe_test_write_wav(ROOT "/sounds/high.wav", 1, RATE, RATE * 2, 6000.0f);
    const WPE_AssetHandle high = load_sound(&f, "sounds/high.wav");
    const WPE_Voice voice = wpe_audio_play(f.audio, high, NULL);
    render_rms(&f, 4800);
    const float open = render_rms(&f, 4800);
    WPE_TEST_ASSERT(open > 0.1f);
    wpe_audio_set_lowpass(f.audio, WPE_AUDIO_BUS_EFFECTS, 500.0f);
    WPE_TEST_ASSERT_NEAR(500.0, wpe_audio_lowpass(f.audio, WPE_AUDIO_BUS_EFFECTS), 0);
    render_rms(&f, 4800);
    const float muffled = render_rms(&f, 4800);
    WPE_TEST_ASSERT_MSG(muffled < open * 0.05f, "muffled %f open %f", (double)muffled, (double)open);
    /* Another bus's filter changes nothing here; off brings it back. */
    wpe_audio_set_lowpass(f.audio, WPE_AUDIO_BUS_EFFECTS, 0.0f);
    wpe_audio_set_lowpass(f.audio, WPE_AUDIO_BUS_MUSIC, 300.0f);
    render_rms(&f, 4800);
    WPE_TEST_ASSERT_NEAR(open, render_rms(&f, 4800), open * 0.05);
    wpe_audio_stop(f.audio, voice);

    /* A low sound passes a filter well above it. */
    const WPE_AssetHandle low = load_sound(&f, "sounds/long.wav"); /* 220 Hz */
    wpe_audio_play(f.audio, low, NULL);
    render_rms(&f, 4800);
    const float low_open = render_rms(&f, 4800);
    wpe_audio_set_lowpass(f.audio, WPE_AUDIO_BUS_MASTER, 2000.0f);
    WPE_TEST_ASSERT_NEAR(2000.0, wpe_audio_lowpass(f.audio, WPE_AUDIO_BUS_EFFECTS), 0);
    WPE_TEST_ASSERT_NEAR(2000.0, wpe_audio_lowpass(f.audio, WPE_AUDIO_BUS_MUSIC), 0);
    render_rms(&f, 4800);
    WPE_TEST_ASSERT_NEAR(low_open, render_rms(&f, 4800), low_open * 0.1);
    quiet(true);
    wpe_audio_set_lowpass(f.audio, WPE_AUDIO_BUS_EFFECTS, -1.0f); /* Refused (logged). */
    quiet(false);
    WPE_TEST_ASSERT_NEAR(2000.0, wpe_audio_lowpass(f.audio, WPE_AUDIO_BUS_EFFECTS), 0);
    wpe_asset_release(f.assets.assets, high);
    wpe_asset_release(f.assets.assets, low);
    free_fixture(&f);
}

static void test_audio_spatial_panning_and_attenuation(void) {
    Fixture f = make_fixture();
    const WPE_AssetHandle sound = load_sound(&f, "sounds/long.wav");
    /* Listener at the origin facing -Z (no listener entity): +X is to the right. */
    WPE_TEST_ASSERT_OK(wpe_audio_update(f.audio));
    const WPE_Voice right = wpe_audio_play(
        f.audio, sound, &(WPE_AudioPlayDesc){.spatial = true, .position = wpe_vec3(4.0f, 0.0f, 0.0f)});
    render(&f, 4800, NULL, NULL); /* Spatial gains are smoothed in. */
    float l = 0.0f, r = 0.0f;
    render(&f, 4800, &l, &r);
    WPE_TEST_ASSERT_MSG(r > l * 2.0f, "right %f left %f", (double)r, (double)l);
    const float near_level = 0.5f * (l + r);

    /* Ten times farther is much quieter (inverse distance from min_distance 1). */
    wpe_audio_set_voice_position(f.audio, right, wpe_vec3(40.0f, 0.0f, 0.0f));
    render(&f, 4800, NULL, NULL);
    render(&f, 4800, &l, &r);
    WPE_TEST_ASSERT_MSG(0.5f * (l + r) < near_level * 0.2f, "far %f near %f", (double)(0.5f * (l + r)),
                        (double)near_level);

    /* Turning the listener around swaps the sides. */
    const WPE_Entity listener = wpe_ecs_spawn(f.ecs);
    WPE_Transform t = wpe_transform_identity();
    t.rotation = wpe_quat_from_axis_angle(wpe_vec3(0, 1, 0), WPE_PI);
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(f.ecs, listener, WPE_COMP_TRANSFORM, &t, NULL));
    wpe_audio_set_listener(f.audio, listener);
    wpe_audio_set_voice_position(f.audio, right, wpe_vec3(4.0f, 0.0f, 0.0f));
    WPE_TEST_ASSERT_OK(wpe_audio_update(f.audio));
    render(&f, 4800, NULL, NULL);
    render(&f, 4800, &l, &r);
    WPE_TEST_ASSERT_MSG(l > r * 2.0f, "right %f left %f", (double)r, (double)l);
    wpe_asset_release(f.assets.assets, sound);
    free_fixture(&f);
}

static void test_audio_source_components(void) {
    Fixture f = make_fixture();
    const WPE_AssetHandle beep = load_sound(&f, "sounds/beep.wav");
    const WPE_Entity e = wpe_ecs_spawn(f.ecs);
    const WPE_Transform t = wpe_transform_identity();
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(f.ecs, e, WPE_COMP_TRANSFORM, &t, NULL));
    WPE_AudioSource source = wpe_audio_source_default(beep);
    source.spatial = false;
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(f.ecs, e, WPE_COMP_AUDIO_SOURCE, &source, NULL));
    WPE_TEST_ASSERT_EQ_UINT(2, wpe_asset_ref_count(f.assets.assets, beep)); /* The component holds one. */
    wpe_asset_release(f.assets.assets, beep);                               /* ...and keeps it alive. */

    WPE_TEST_ASSERT_OK(wpe_audio_update(f.audio));
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_audio_stats(f.audio).voices); /* Not playing yet. */
    ((WPE_AudioSource*)wpe_ecs_get_component(f.ecs, e, WPE_COMP_AUDIO_SOURCE))->playing = true;
    WPE_TEST_ASSERT_OK(wpe_audio_update(f.audio));
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_audio_stats(f.audio).voices);
    WPE_TEST_ASSERT(render_rms(&f, 2400) > 0.2f);

    /* A non-looping source stops itself and clears `playing`. */
    advance(&f, 0.4f);
    const WPE_AudioSource* s = wpe_ecs_get_component(f.ecs, e, WPE_COMP_AUDIO_SOURCE);
    WPE_TEST_ASSERT(!s->playing);
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_audio_stats(f.audio).voices);

    /* Looping keeps going; clearing `playing` stops it; despawning releases everything. */
    WPE_AudioSource* live = wpe_ecs_get_component(f.ecs, e, WPE_COMP_AUDIO_SOURCE);
    live->loop = true;
    live->playing = true;
    advance(&f, 0.6f);
    WPE_TEST_ASSERT(((WPE_AudioSource*)wpe_ecs_get_component(f.ecs, e, WPE_COMP_AUDIO_SOURCE))->playing);
    ((WPE_AudioSource*)wpe_ecs_get_component(f.ecs, e, WPE_COMP_AUDIO_SOURCE))->playing = false;
    WPE_TEST_ASSERT_OK(wpe_audio_update(f.audio));
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_audio_stats(f.audio).voices);
    ((WPE_AudioSource*)wpe_ecs_get_component(f.ecs, e, WPE_COMP_AUDIO_SOURCE))->playing = true;
    WPE_TEST_ASSERT_OK(wpe_audio_update(f.audio));
    WPE_TEST_ASSERT_OK(wpe_ecs_despawn(f.ecs, e));
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_audio_stats(f.audio).voices);
    WPE_TEST_ASSERT(!wpe_asset_is_valid(f.assets.assets, beep)); /* Last reference gone. */

    /* A source with an invalid handle never plays. */
    const WPE_Entity broken = wpe_ecs_spawn(f.ecs);
    WPE_AudioSource none = wpe_audio_source_default(0x1234u);
    none.playing = true;
    quiet(true);
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(f.ecs, broken, WPE_COMP_AUDIO_SOURCE, &none, NULL));
    quiet(false);
    WPE_TEST_ASSERT_OK(wpe_audio_update(f.audio));
    WPE_TEST_ASSERT(
        !((WPE_AudioSource*)wpe_ecs_get_component(f.ecs, broken, WPE_COMP_AUDIO_SOURCE))->playing);
    free_fixture(&f);
}

static void test_audio_voice_stealing(void) {
    Fixture f = make_fixture();
    const WPE_AssetHandle sound = load_sound(&f, "sounds/long.wav");
    WPE_Voice first = WPE_VOICE_NONE;
    for (uint32_t i = 0; i < WPE_AUDIO_MAX_VOICES; ++i) {
        const WPE_Voice v = wpe_audio_play(f.audio, sound, &(WPE_AudioPlayDesc){.volume = 0.01f});
        WPE_TEST_ASSERT(v != WPE_VOICE_NONE);
        if (i == 0) first = v;
    }
    WPE_TEST_ASSERT_EQ_UINT(WPE_AUDIO_MAX_VOICES, wpe_audio_stats(f.audio).voices);
    const WPE_Voice extra = wpe_audio_play(f.audio, sound, NULL);
    WPE_TEST_ASSERT(extra != WPE_VOICE_NONE);
    WPE_TEST_ASSERT(!wpe_audio_is_playing(f.audio, first)); /* The oldest was stolen. */
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_audio_stats(f.audio).voices_lost);
    WPE_TEST_ASSERT_EQ_UINT(WPE_AUDIO_MAX_VOICES + 1, wpe_asset_ref_count(f.assets.assets, sound));
    wpe_asset_release(f.assets.assets, sound);
    free_fixture(&f); /* Destroying audio stops and releases every voice. */
}

static void test_audio_music_streams_and_crossfades(void) {
    Fixture f = make_fixture();
    /* Music streamed from an archive (stored uncompressed: incompressible enough here is not
     * guaranteed, so force it). */
    wpe_test_write_wav(ROOT "/track_a.wav", 2, RATE, RATE * 3, 262.0f);
    wpe_test_write_wav(ROOT "/track_b.wav", 2, RATE, RATE * 3, 392.0f);
    WPE_PakWriter* writer = NULL;
    WPE_TEST_ASSERT_OK(wpe_pak_writer_create(ROOT "/music.pak", 0, &writer));
    const char* names[2] = {"track_a.wav", "track_b.wav"};
    for (int i = 0; i < 2; ++i) {
        char os_path[64];
        snprintf(os_path, sizeof os_path, ROOT "/%s", names[i]);
        void* data = NULL;
        size_t size = 0;
        WPE_TEST_ASSERT_OK(wpe_file_read_all(os_path, &data, &size));
        char pak_path[64];
        snprintf(pak_path, sizeof pak_path, "music/%s", names[i]);
        WPE_TEST_ASSERT_OK(wpe_pak_writer_add(writer, pak_path, data, size,
                                              i == 0 ? WPE_PAK_COMPRESS_NONE : WPE_PAK_COMPRESS_ALWAYS));
        wpe_free(data);
    }
    WPE_TEST_ASSERT_OK(wpe_pak_writer_finish(writer));
    wpe_pak_writer_destroy(writer);
    WPE_TEST_ASSERT_OK(wpe_vfs_mount_pak(f.assets.vfs, ROOT "/music.pak"));

    WPE_TEST_ASSERT(!wpe_audio_music_playing(f.audio));
    WPE_TEST_ASSERT_OK(wpe_audio_play_music(f.audio, "music/track_a.wav", 0.0f, true));
    WPE_TEST_ASSERT(wpe_audio_music_playing(f.audio));
    WPE_TEST_ASSERT(render_rms(&f, 4800) > 0.2f);

    /* Crossfade: both tracks play during the fade, then only the new one remains. */
    WPE_TEST_ASSERT_OK(wpe_audio_play_music(f.audio, "music/track_b.wav", 0.5f, false));
    advance(&f, 0.1f);
    WPE_TEST_ASSERT_EQ_UINT(2, wpe_audio_stats(f.audio).voices);
    advance(&f, 0.6f);
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_audio_stats(f.audio).voices);
    WPE_TEST_ASSERT(render_rms(&f, 4800) > 0.2f);

    /* Music has its own bus. */
    wpe_audio_set_volume(f.audio, WPE_AUDIO_BUS_EFFECTS, 0.0f);
    render_rms(&f, 4800);
    WPE_TEST_ASSERT(render_rms(&f, 4800) > 0.2f);

    /* Non-looping music ends by itself (3 s track); stopping with a fade is gradual. */
    WPE_TEST_ASSERT_OK(wpe_audio_play_music(f.audio, "music/track_a.wav", 0.0f, false));
    wpe_audio_stop_music(f.audio, 0.3f);
    WPE_TEST_ASSERT(!wpe_audio_music_playing(f.audio));
    WPE_TEST_ASSERT(render_rms(&f, 2400) > 0.05f); /* Still fading out. */
    advance(&f, 0.5f);
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_audio_stats(f.audio).voices);
    WPE_TEST_ASSERT_NEAR(0.0, render_rms(&f, 4800), 1e-6);

    quiet(true);
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_NOT_FOUND,
                           wpe_audio_play_music(f.audio, "music/none.wav", 0.0f, true));
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_INVALID_ARG,
                           wpe_audio_play_music(f.audio, "../x.wav", 0.0f, true));
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_UNSUPPORTED,
                           wpe_audio_play_music(f.audio, "sounds/not_audio.wav", 0.0f, true));
    quiet(false);
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_audio_stats(f.audio).voices);
    free_fixture(&f);
}

/* Position and seeking, in the track's own time (44.1 kHz here, mixed at 48 kHz). */
static void test_audio_music_position_and_seek(void) {
    Fixture f = make_fixture();
    wpe_test_write_wav(ROOT "/sounds/song.wav", 2, 44100, 44100 * 3, 262.0f); /* 3 s */
    quiet(true);
    WPE_TEST_ASSERT(wpe_audio_music_position(f.audio) < 0.0);
    WPE_TEST_ASSERT_NEAR(0.0, wpe_audio_music_length(f.audio), 0.0);
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_NOT_FOUND, wpe_audio_seek_music(f.audio, 1.0));
    quiet(false);

    WPE_TEST_ASSERT_OK(wpe_audio_play_music(f.audio, "sounds/song.wav", 0.0f, false));
    WPE_TEST_ASSERT_NEAR(0.0, wpe_audio_music_position(f.audio), 1e-6);
    WPE_TEST_ASSERT_NEAR(3.0, wpe_audio_music_length(f.audio), 1e-3);
    advance(&f, 0.5f);
    WPE_TEST_ASSERT_NEAR(0.5, wpe_audio_music_position(f.audio), 0.02);

    /* A seek counts at once, and playing goes on from there. */
    WPE_TEST_ASSERT_OK(wpe_audio_seek_music(f.audio, 2.0));
    WPE_TEST_ASSERT_NEAR(2.0, wpe_audio_music_position(f.audio), 1e-3);
    advance(&f, 0.25f);
    WPE_TEST_ASSERT_NEAR(2.25, wpe_audio_music_position(f.audio), 0.02);
    WPE_TEST_ASSERT(render_rms(&f, 2400) > 0.2f);
    /* Backwards too; past the end clamps to it (a non-looping track then ends). */
    WPE_TEST_ASSERT_OK(wpe_audio_seek_music(f.audio, 0.1));
    advance(&f, 0.1f);
    WPE_TEST_ASSERT_NEAR(0.2, wpe_audio_music_position(f.audio), 0.02);
    WPE_TEST_ASSERT_OK(wpe_audio_seek_music(f.audio, 99.0));
    WPE_TEST_ASSERT_NEAR(3.0, wpe_audio_music_position(f.audio), 1e-3);
    advance(&f, 0.1f);
    WPE_TEST_ASSERT(!wpe_audio_music_playing(f.audio));

    /* A looping track starts over at 0. */
    WPE_TEST_ASSERT_OK(wpe_audio_play_music(f.audio, "sounds/song.wav", 0.0f, true));
    WPE_TEST_ASSERT_OK(wpe_audio_seek_music(f.audio, 2.9));
    advance(&f, 0.3f);
    WPE_TEST_ASSERT_NEAR(0.2, wpe_audio_music_position(f.audio), 0.02);
    WPE_TEST_ASSERT(wpe_audio_music_playing(f.audio));
    quiet(true);
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_INVALID_ARG, wpe_audio_seek_music(f.audio, -1.0));
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_INVALID_ARG, wpe_audio_seek_music(f.audio, NAN));
    quiet(false);
    wpe_audio_stop_music(f.audio, 0.0f);
    free_fixture(&f);
}

/* The music drops under a voice line (silent here, so only the music is measured) and comes back after it. */
static void test_audio_music_ducks_under_voices(void) {
    Fixture f = make_fixture();
    wpe_test_write_wav(ROOT "/sounds/song.wav", 2, RATE, RATE * 3, 262.0f);
    wpe_test_write_wav(ROOT "/sounds/line.wav", 1, RATE, RATE / 2, 0.0f); /* 0.5 s of silence */
    const WPE_AssetHandle line = load_sound(&f, "sounds/line.wav");
    WPE_TEST_ASSERT_OK(wpe_audio_play_music(f.audio, "sounds/song.wav", 0.0f, true));
    advance(&f, 0.1f);
    const float full = render_rms(&f, 2400);
    WPE_TEST_ASSERT(full > 0.2f && !wpe_audio_ducked(f.audio));

    /* A line on the voice bus: down to 35% within the attack (0.15 s). */
    WPE_TEST_ASSERT(wpe_audio_play(f.audio, line, &(WPE_AudioPlayDesc){.bus = WPE_AUDIO_BUS_VOICE}) !=
                    WPE_VOICE_NONE);
    WPE_TEST_ASSERT(wpe_audio_ducked(f.audio));
    advance(&f, 0.05f);
    const float falling = render_rms(&f, 480);
    WPE_TEST_ASSERT(falling < full * 0.95f && falling > full * 0.35f);
    advance(&f, 0.15f);
    WPE_TEST_ASSERT_NEAR(full * 0.35, render_rms(&f, 2400), full * 0.02);
    /* The line ends (0.5 s); the music returns over the release (0.6 s). */
    advance(&f, 0.3f);
    WPE_TEST_ASSERT(!wpe_audio_ducked(f.audio));
    advance(&f, 0.7f);
    WPE_TEST_ASSERT_NEAR(full, render_rms(&f, 2400), full * 0.02);

    /* Effects don't duck unless asked to. */
    wpe_audio_play(f.audio, line, NULL);
    WPE_TEST_ASSERT_OK(wpe_audio_update(f.audio));
    WPE_TEST_ASSERT(!wpe_audio_ducked(f.audio));
    wpe_audio_play(f.audio, line, &(WPE_AudioPlayDesc){.duck = true});
    WPE_TEST_ASSERT(wpe_audio_ducked(f.audio));
    advance(&f, 0.6f);
    WPE_TEST_ASSERT(!wpe_audio_ducked(f.audio));

    /* Settings: a deeper duck applies to a duck under way; out of range is refused. */
    WPE_TEST_ASSERT_OK(
        wpe_audio_set_ducking(f.audio, &(WPE_AudioDucking){.volume = 0.0f, .attack = 0.0f, .release = 0.0f}));
    WPE_AudioSource source = wpe_audio_source_default(line);
    source.bus = WPE_AUDIO_BUS_VOICE;
    source.spatial = false;
    source.playing = true;
    const WPE_Entity speaker = wpe_ecs_spawn(f.ecs);
    WPE_TEST_ASSERT_OK(wpe_ecs_add_component(f.ecs, speaker, WPE_COMP_AUDIO_SOURCE, &source, NULL));
    WPE_TEST_ASSERT_OK(wpe_audio_update(f.audio)); /* Starts the source. */
    WPE_TEST_ASSERT(wpe_audio_ducked(f.audio));
    advance(&f, 0.05f);
    WPE_TEST_ASSERT_NEAR(0.0, render_rms(&f, 480), 1e-3);
    quiet(true);
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_INVALID_ARG,
                           wpe_audio_set_ducking(f.audio, &(WPE_AudioDucking){.volume = 1.5f}));
    WPE_TEST_ASSERT_EQ_INT(
        WPE_RESULT_ERROR_INVALID_ARG,
        wpe_audio_set_ducking(f.audio, &(WPE_AudioDucking){.volume = 0.5f, .release = -1.0f}));
    quiet(false);
    WPE_TEST_ASSERT_NEAR(0.0, wpe_audio_ducking(f.audio).volume, 0.0);
    /* The voice bus has its own volume. */
    wpe_audio_set_volume(f.audio, WPE_AUDIO_BUS_VOICE, 0.5f);
    WPE_TEST_ASSERT_NEAR(0.5, wpe_audio_volume(f.audio, WPE_AUDIO_BUS_VOICE), 0.0);
    wpe_audio_stop_music(f.audio, 0.0f);
    wpe_ecs_despawn(f.ecs, speaker);
    wpe_asset_release(f.assets.assets, line);
    free_fixture(&f);
}

static void test_audio_create_validation(void) {
    WPE_TestAssets assets = wpe_test_assets_create(NULL, 0);
    WPE_Ecs* ecs = NULL;
    WPE_TEST_ASSERT_OK(wpe_ecs_create(&ecs));
    WPE_TEST_ASSERT_OK(wpe_scene_register_components(ecs));
    WPE_Audio* audio = NULL;
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_NULL_ARG, wpe_audio_create(&(WPE_AudioDesc){.ecs = ecs}, &audio));
    WPE_TEST_ASSERT_EQ_INT(
        WPE_RESULT_ERROR_INVALID_ARG,
        wpe_audio_create(
            &(WPE_AudioDesc){.ecs = ecs, .assets = assets.assets, .no_device = true, .channels = 9}, &audio));
    WPE_TEST_ASSERT_OK(
        wpe_audio_create(&(WPE_AudioDesc){.ecs = ecs, .assets = assets.assets, .no_device = true}, &audio));
    WPE_Audio* second = NULL;
    quiet(true);
    WPE_TEST_ASSERT_EQ_INT(
        WPE_RESULT_ERROR_ALREADY_EXISTS,
        wpe_audio_create(&(WPE_AudioDesc){.ecs = ecs, .assets = assets.assets, .no_device = true}, &second));
    quiet(false);
    float out[16];
    WPE_TEST_ASSERT_OK(wpe_audio_render(audio, out, 8));
    wpe_audio_destroy(audio);
    /* Recreating works once the previous instance is gone. */
    WPE_TEST_ASSERT_OK(
        wpe_audio_create(&(WPE_AudioDesc){.ecs = ecs, .assets = assets.assets, .no_device = true}, &audio));
    wpe_audio_destroy(audio);
    wpe_ecs_destroy(ecs);
    wpe_test_assets_destroy(&assets);
}

WPE_TEST_MAIN(WPE_TEST_CASE(test_audio_sound_assets), WPE_TEST_CASE(test_audio_one_shot_plays_and_finishes),
              WPE_TEST_CASE(test_audio_pitch_changes_duration), WPE_TEST_CASE(test_audio_voice_pitch_changes),
              WPE_TEST_CASE(test_audio_time_scale_slows_effects), WPE_TEST_CASE(test_audio_volume_buses),
              WPE_TEST_CASE(test_audio_voice_volume_fades),
              WPE_TEST_CASE(test_audio_voice_volume_rises_above_start), WPE_TEST_CASE(test_audio_lowpass),
              WPE_TEST_CASE(test_audio_spatial_panning_and_attenuation),
              WPE_TEST_CASE(test_audio_source_components), WPE_TEST_CASE(test_audio_voice_stealing),
              WPE_TEST_CASE(test_audio_music_streams_and_crossfades),
              WPE_TEST_CASE(test_audio_music_position_and_seek),
              WPE_TEST_CASE(test_audio_music_ducks_under_voices), WPE_TEST_CASE(test_audio_create_validation))
