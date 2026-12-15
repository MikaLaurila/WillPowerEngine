/*
 * Scripted input (engine/input_replay.h, wpe_input_simulate): input files parse strictly, play their events
 * at their frames and times (taps, holds, pads, text, the mouse), recordings replay as they were played,
 * and wpe_engine_run plays a file into a game.
 */
#include "wpe_test.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include "engine/engine.h"
#include "engine/input_replay.h"
#include "input/input.h"

#define ROOT "replay_scratch"

static void quiet(bool on) {
    wpe_log_set_stderr_enabled(!on);
}

static void write_text(const char* path, const char* text) {
    WPE_File* file = NULL;
    WPE_TEST_ASSERT_OK(wpe_file_open(path, true, &file));
    WPE_TEST_ASSERT_OK(wpe_file_write(file, text, strlen(text)));
    WPE_TEST_ASSERT_OK(wpe_file_close(file));
}

static WPE_Input* make_input(void) {
    WPE_Input* input = NULL;
    WPE_InputActionDesc actions[2] = {0};
    snprintf(actions[0].name, sizeof actions[0].name, "go");
    actions[0].bindings[0] =
        (WPE_InputBinding){.source = WPE_INPUT_SOURCE_KEY, .code = WPE_KEY_SPACE, .scale = 1};
    actions[0].bindings[1] =
        (WPE_InputBinding){.source = WPE_INPUT_SOURCE_PAD_BUTTON, .code = WPE_PAD_SOUTH, .scale = 1};
    actions[0].binding_count = 2;
    snprintf(actions[1].name, sizeof actions[1].name, "steer");
    actions[1].bindings[0] =
        (WPE_InputBinding){.source = WPE_INPUT_SOURCE_PAD_AXIS, .code = WPE_PAD_LEFT_X, .scale = 1};
    actions[1].binding_count = 1;
    WPE_TEST_ASSERT_OK(wpe_input_create(NULL, &input));
    WPE_TEST_ASSERT_OK(wpe_input_set_actions(input, actions, 2));
    wpe_platform_poll_events(NULL, NULL); /* (Drain the queue: earlier cases' pads.) */
    return input;
}

/* One frame: the replay's events, then (only) the OS events that are input's own, then the actions. */
static void frame(WPE_Input* input, WPE_InputReplay* replay, uint32_t n, double time) {
    wpe_input_begin_frame(input);
    WPE_TEST_ASSERT_OK(wpe_input_replay_apply(replay, input, n, time));
    wpe_input_update(input);
}

static WPE_InputReplay* parse(const char* text) {
    WPE_InputReplay* replay = NULL;
    WPE_TEST_ASSERT_OK(wpe_input_replay_parse(text, strlen(text), "test", &replay));
    return replay;
}

static void test_replay_taps_holds_and_order(void) {
    WPE_Input* input = make_input();
    WPE_InputReplay* replay = parse("{\"format\": \"wpe.input\", \"version\": 1, \"events\": [\n"
                                    "  {\"frame\": 2, \"key\": \"space\"},\n"
                                    "  {\"frame\": 4, \"key\": \"a\", \"frames\": 3},\n"
                                    "  {\"time\": 0.1, \"key\": \"b\", \"seconds\": 0.05},\n"
                                    "  {\"frame\": 9, \"key\": \"c\", \"down\": true},\n"
                                    "  {\"frame\": 5, \"key\": \"c\", \"down\": false},\n"
                                    "  {\"frame\": 12, \"text\": \"Hi\"}\n"
                                    "]}");
    WPE_TEST_ASSERT_EQ_UINT(6, wpe_input_replay_remaining(replay));
    const double dt = 1.0 / 60.0;
    bool go_pressed[16] = {0}, a_down[16] = {0}, b_down[16] = {0}, c_down[16] = {0};
    const char* typed_at_12 = "";
    char typed[32] = "";
    for (uint32_t n = 0; n < 16; ++n) {
        frame(input, replay, n, n * dt);
        go_pressed[n] =
            wpe_input_action_pressed(input, wpe_input_find_action(input, "go"), WPE_INPUT_ANY_PLAYER);
        a_down[n] = wpe_input_key_down(input, WPE_KEY_A);
        b_down[n] = wpe_input_key_down(input, WPE_KEY_A + 1);
        c_down[n] = wpe_input_key_down(input, WPE_KEY_A + 2);
        if (n == 12) {
            snprintf(typed, sizeof typed, "%s", wpe_input_text(input));
            typed_at_12 = typed;
        }
    }
    /* A tap: pressed on its frame, up the next. */
    for (uint32_t n = 0; n < 16; ++n)
        WPE_TEST_ASSERT_MSG(go_pressed[n] == (n == 2), "go pressed at frame %u", n);
    /* Held 3 frames from frame 4. */
    for (uint32_t n = 0; n < 16; ++n)
        WPE_TEST_ASSERT_MSG(a_down[n] == (n >= 4 && n < 7), "a down at frame %u", n);
    /* By time: 0.1 s is frame 6, held 0.05 s (3 frames). */
    for (uint32_t n = 0; n < 16; ++n)
        WPE_TEST_ASSERT_MSG(b_down[n] == (n >= 6 && n < 9), "b down at frame %u", n);
    /* File order: the release at "frame 5" waits for the press at frame 9 before it, so both play then. */
    for (uint32_t n = 0; n < 16; ++n)
        WPE_TEST_ASSERT_MSG(!c_down[n], "c down at frame %u", n);
    WPE_TEST_ASSERT_EQ_STR("Hi", typed_at_12);
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_input_replay_remaining(replay));
    wpe_input_replay_destroy(replay);
    wpe_input_destroy(input);
}

static void test_replay_pads_and_mouse(void) {
    WPE_Input* input = make_input();
    WPE_InputReplay* replay = parse("{\"format\": \"wpe.input\", \"version\": 1, \"events\": [\n"
                                    "  {\"frame\": 1, \"pad_button\": \"a\", \"frames\": 2},\n"
                                    "  {\"frame\": 1, \"pad_axis\": \"left_x\", \"value\": -1},\n"
                                    "  {\"frame\": 2, \"pad_button\": \"start\", \"player\": 2},\n"
                                    "  {\"frame\": 3, \"mouse\": [10, 20]},\n"
                                    "  {\"frame\": 4, \"mouse\": [30, 25], \"click\": \"left\"},\n"
                                    "  {\"frame\": 6, \"pad_axis\": \"left_x\", \"value\": 0}\n"
                                    "]}");
    const WPE_InputAction go = wpe_input_find_action(input, "go"),
                          steer = wpe_input_find_action(input, "steer");
    frame(input, replay, 0, 0);
    frame(input, replay, 1, 0);
    /* The simulated pad takes player 1's slot even with a real pad plugged in (closed for the replay). */
    WPE_TEST_ASSERT_EQ_UINT(1, wpe_input_gamepad_count(input));
    WPE_TEST_ASSERT(wpe_input_gamepad_connected(input, 0));
    WPE_TEST_ASSERT_EQ_STR("WPE Replay Pad", wpe_input_gamepad_name(input, 0));
    WPE_TEST_ASSERT(wpe_input_action_pressed(input, go, 0));
    WPE_TEST_ASSERT_NEAR(-1.0, wpe_input_action_value(input, steer, 0), 1e-4);
    WPE_TEST_ASSERT_EQ_INT(WPE_INPUT_DEVICE_GAMEPAD, wpe_input_last_device(input, 0));
    frame(input, replay, 2, 0);
    WPE_TEST_ASSERT(wpe_input_gamepad_down(input, 0, WPE_PAD_SOUTH));
    WPE_TEST_ASSERT(wpe_input_gamepad_pressed(input, 1, WPE_PAD_START)); /* Player 2's pad, its own slot. */
    WPE_TEST_ASSERT_EQ_UINT(2, wpe_input_gamepad_count(input));
    frame(input, replay, 3, 0);
    WPE_TEST_ASSERT(!wpe_input_gamepad_down(input, 0, WPE_PAD_SOUTH)); /* Held frames 1 and 2. */
    float x = 0, y = 0, dx = 0, dy = 0;
    wpe_input_mouse_position(input, &x, &y);
    wpe_input_mouse_delta(input, &dx, &dy);
    WPE_TEST_ASSERT_NEAR(10.0, x, 1e-6);
    WPE_TEST_ASSERT_NEAR(20.0, dy, 1e-6); /* From (0, 0). */
    frame(input, replay, 4, 0);
    wpe_input_mouse_delta(input, &dx, &dy);
    WPE_TEST_ASSERT_NEAR(20.0, dx, 1e-6);
    WPE_TEST_ASSERT(wpe_input_mouse_pressed(input, WPE_MOUSE_LEFT));
    frame(input, replay, 5, 0);
    WPE_TEST_ASSERT(wpe_input_mouse_released(input, WPE_MOUSE_LEFT));
    WPE_TEST_ASSERT_NEAR(-1.0, wpe_input_action_value(input, steer, 0), 1e-4); /* Held until set again. */
    frame(input, replay, 6, 0);
    WPE_TEST_ASSERT_NEAR(0.0, wpe_input_action_value(input, steer, 0), 1e-6);
    wpe_input_replay_destroy(replay);
    wpe_input_destroy(input);
    wpe_platform_poll_events(NULL, NULL);
}

static void expect_parse_error(const char* events, WPE_Result expected) {
    char text[512];
    snprintf(text, sizeof text, "{\"format\": \"wpe.input\", \"version\": 1, \"events\": [%s]}", events);
    WPE_InputReplay* replay = NULL;
    WPE_TEST_ASSERT_EQ_INT(expected, wpe_input_replay_parse(text, strlen(text), "bad", &replay));
    WPE_TEST_ASSERT(replay == NULL);
}

static void test_replay_rejects_mistakes(void) {
    quiet(true);
    expect_parse_error("{\"key\": \"space\"}", WPE_RESULT_ERROR_PARSE);                            /* when? */
    expect_parse_error("{\"frame\": 1, \"time\": 1, \"key\": \"space\"}", WPE_RESULT_ERROR_PARSE); /* both */
    expect_parse_error("{\"frame\": 1}", WPE_RESULT_ERROR_PARSE);                                  /* what? */
    expect_parse_error("{\"frame\": 1, \"key\": \"spcae\"}", WPE_RESULT_ERROR_PARSE);              /* name */
    expect_parse_error("{\"frame\": 1, \"key\": \"a\", \"pad_button\": \"a\"}", WPE_RESULT_ERROR_PARSE);
    expect_parse_error("{\"frame\": 1, \"key\": \"a\", \"down\": true, \"frames\": 2}",
                       WPE_RESULT_ERROR_PARSE);
    expect_parse_error("{\"frame\": 1, \"key\": \"a\", \"value\": 1}", WPE_RESULT_ERROR_PARSE);
    expect_parse_error("{\"frame\": 1, \"pad_axis\": \"left_x\"}", WPE_RESULT_ERROR_PARSE); /* value */
    expect_parse_error("{\"frame\": 1, \"pad_axis\": \"left_x\", \"value\": 2}", WPE_RESULT_ERROR_PARSE);
    expect_parse_error("{\"frame\": 1, \"pad_button\": \"a\", \"player\": 5}", WPE_RESULT_ERROR_PARSE);
    expect_parse_error("{\"frame\": 1, \"text\": \"\"}", WPE_RESULT_ERROR_PARSE);
    expect_parse_error("{\"frame\": 1, \"text\": \"x\", \"down\": true}", WPE_RESULT_ERROR_PARSE);
    expect_parse_error("{\"frame\": 1, \"mouse\": [1]}", WPE_RESULT_ERROR_PARSE);
    expect_parse_error("{\"frame\": 1, \"key\": \"a\", \"typo\": 1}", WPE_RESULT_ERROR_PARSE);
    expect_parse_error("{\"frame\": -1, \"key\": \"a\"}", WPE_RESULT_ERROR_PARSE);
    WPE_InputReplay* replay = NULL;
    static const char newer[] = "{\"format\": \"wpe.input\", \"version\": 2, \"events\": []}";
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_UNSUPPORTED,
                           wpe_input_replay_parse(newer, sizeof newer - 1, NULL, &replay));
    static const char other[] = "{\"format\": \"wpe.scene\", \"version\": 1, \"events\": []}";
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_PARSE,
                           wpe_input_replay_parse(other, sizeof other - 1, NULL, &replay));
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_PARSE, wpe_input_replay_parse("{", 1, NULL, &replay));
    WPE_TEST_ASSERT(wpe_input_replay_load(ROOT "/missing.json", &replay) != WPE_RESULT_OK);
    quiet(false);
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_NULL_ARG, wpe_input_replay_parse(NULL, 0, NULL, &replay));
    WPE_TEST_ASSERT_EQ_INT(WPE_RESULT_ERROR_NULL_ARG, wpe_input_simulate(NULL, NULL));
}

/* What an observer saw, as text: compares a run with its replay. */
typedef struct Seen {
    char log[2048];
    uint32_t frame;
} Seen;

static void see(void* user_data, const WPE_InputEvent* e) {
    Seen* seen = user_data;
    const size_t used = strlen(seen->log);
    snprintf(seen->log + used, sizeof seen->log - used, "%u:%d/%u/%u/%d/%.3f/%.1f,%.1f/%s;", seen->frame,
             (int)e->kind, e->code, e->player, (int)e->down, (double)e->value, (double)e->x, (double)e->y,
             e->text ? e->text : "");
}

static void test_recording_replays_as_played(void) {
    WPE_TEST_ASSERT_OK(wpe_directory_create(ROOT));
    WPE_Input* input = make_input();
    WPE_InputRecorder* recorder = NULL;
    WPE_TEST_ASSERT_OK(wpe_input_recorder_create(input, &recorder));
    Seen played = {0};
    const double dt = 1.0 / 30.0;
    /* A session: the events the recorder sees go into the log too (a second observer would replace it, so
     * the session logs what it simulates itself). */
    const WPE_InputEvent session[][2] = {
        {{.kind = WPE_INPUT_EVENT_KEY, .code = WPE_KEY_SPACE, .down = true}},
        {{.kind = WPE_INPUT_EVENT_PAD_AXIS, .code = WPE_PAD_RIGHT_TRIGGER, .value = 0.75f},
         {.kind = WPE_INPUT_EVENT_TEXT, .text = "ok"}},
        {{.kind = WPE_INPUT_EVENT_KEY, .code = WPE_KEY_SPACE, .down = false},
         {.kind = WPE_INPUT_EVENT_PAD_BUTTON, .code = WPE_PAD_NORTH, .player = 0, .down = true}},
        {{.kind = WPE_INPUT_EVENT_MOUSE_MOVE, .x = 5, .y = 6, .dx = 5, .dy = 6},
         {.kind = WPE_INPUT_EVENT_MOUSE_BUTTON, .code = WPE_MOUSE_RIGHT, .down = true, .x = 5, .y = 6}},
    };
    for (uint32_t n = 0; n < 6; ++n) {
        wpe_input_begin_frame(input);
        wpe_input_recorder_set_time(recorder, n, n * dt);
        played.frame = n;
        if (n >= 1 && n <= 4) {
            for (uint32_t k = 0; k < 2; ++k) {
                const WPE_InputEvent* e = &session[n - 1][k];
                if (e->kind == WPE_INPUT_EVENT_KEY && e->code == 0) continue; /* (An empty slot.) */
                WPE_TEST_ASSERT_OK(wpe_input_simulate(input, e));
                see(&played, e);
            }
        }
        wpe_input_update(input);
    }
    WPE_TEST_ASSERT_EQ_UINT(7, wpe_input_recorder_count(recorder));
    WPE_TEST_ASSERT_OK(wpe_input_recorder_save(recorder, ROOT "/recorded.json"));
    wpe_input_recorder_destroy(recorder);
    wpe_input_destroy(input);
    wpe_platform_poll_events(NULL, NULL);

    /* Played back into a fresh input: the same events on the same frames. */
    WPE_InputReplay* replay = NULL;
    WPE_TEST_ASSERT_OK(wpe_input_replay_load(ROOT "/recorded.json", &replay));
    input = make_input();
    Seen replayed = {0};
    wpe_input_set_observer(input, see, &replayed);
    for (uint32_t n = 0; n < 6; ++n) {
        replayed.frame = n;
        frame(input, replay, n, n * dt);
    }
    WPE_TEST_ASSERT_EQ_STR(played.log, replayed.log);
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_input_replay_remaining(replay));
    wpe_input_replay_destroy(replay);
    wpe_input_destroy(input);
    wpe_platform_poll_events(NULL, NULL);
}

/* wpe_engine_run(.input): a game that waits on its title screen gets its key presses and a pad. */
static void test_engine_runs_an_input_file(void) {
    WPE_TEST_ASSERT_OK(wpe_directory_create(ROOT "/game/scenes"));
    WPE_TEST_ASSERT_OK(wpe_directory_create(ROOT "/game/scripts"));
    write_text(ROOT "/game/project.json",
               "{\"format\": \"wpe.project\", \"version\": 1, \"name\": \"Title\", \"start_scene\": "
               "\"scenes/a.scene\", \"display\": {\"width\": 32, \"height\": 24},\n"
               " \"input\": {\"actions\": {\"start\": [{\"key\": \"return\"}, {\"pad_button\": \"start\"}],\n"
               "                          \"run\": [{\"pad_axis\": \"left_x\"}]}}}\n");
    write_text(ROOT "/game/scenes/a.scene", "{\"format\": \"wpe.scene\", \"version\": 1, \"entities\": [\n"
                                            "  {\"id\": 1, \"name\": \"title\", \"script\": {\"path\": "
                                            "\"scripts/title.luau\"}}]}\n");
    /* Quits only when it saw: Return at frame 10, the pad's start at frame 20, the stick from frame 25. */
    write_text(
        ROOT "/game/scripts/title.luau",
        "local T = {}\n"
        "function T:on_start() self.n = -1; self.seen = '' end\n"
        "function T:on_update(dt)\n"
        "  self.n += 1\n"
        "  if wpe.action_pressed('start') then self.seen ..= self.n .. ',' end\n"
        "  if self.n == 26 and wpe.action_value('run') > 0.9 and self.seen == '10,20,' then wpe.quit() end\n"
        "end\n"
        "return T\n");
    write_text(ROOT "/input.json", "{\"format\": \"wpe.input\", \"version\": 1, \"events\": [\n"
                                   "  {\"frame\": 10, \"key\": \"return\"},\n"
                                   "  {\"frame\": 20, \"pad_button\": \"start\"},\n"
                                   "  {\"frame\": 25, \"pad_axis\": \"left_x\", \"value\": 1},\n"
                                   "  {\"frame\": 500, \"key\": \"escape\"}\n"
                                   "]}\n");
    WPE_Engine* engine = NULL;
    WPE_TEST_ASSERT_OK(
        wpe_engine_create(&(WPE_EngineDesc){.project_dir = ROOT "/game", .headless = true}, &engine));
    quiet(true); /* (The escape at frame 500 never plays: a warning.) */
    WPE_TEST_ASSERT_OK(wpe_engine_run(engine, &(WPE_RunOptions){.frames = 60,
                                                                .fixed_dt = 1.0 / 30.0,
                                                                .input = ROOT "/input.json",
                                                                .record_input = ROOT "/run.json"}));
    quiet(false);
    WPE_TEST_ASSERT(!wpe_engine_running(engine));
    WPE_TEST_ASSERT_EQ_UINT(27, wpe_engine_stats(engine).frames);
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_script_host_stats(wpe_engine_scripts(engine)).errors);
    wpe_engine_destroy(engine);
    wpe_platform_poll_events(NULL, NULL);

    /* The run's own recording plays the game the same way. */
    WPE_TEST_ASSERT_OK(
        wpe_engine_create(&(WPE_EngineDesc){.project_dir = ROOT "/game", .headless = true}, &engine));
    WPE_TEST_ASSERT_OK(wpe_engine_run(
        engine, &(WPE_RunOptions){.frames = 60, .fixed_dt = 1.0 / 30.0, .input = ROOT "/run.json"}));
    WPE_TEST_ASSERT_EQ_UINT(27, wpe_engine_stats(engine).frames);
    wpe_engine_destroy(engine);
    wpe_platform_poll_events(NULL, NULL);

    /* A missing file stops the run before it starts. */
    WPE_TEST_ASSERT_OK(
        wpe_engine_create(&(WPE_EngineDesc){.project_dir = ROOT "/game", .headless = true}, &engine));
    quiet(true);
    WPE_TEST_ASSERT(wpe_engine_run(engine, &(WPE_RunOptions){.frames = 5, .input = ROOT "/none.json"}) !=
                    WPE_RESULT_OK);
    quiet(false);
    WPE_TEST_ASSERT_EQ_UINT(0, wpe_engine_stats(engine).frames);
    wpe_engine_destroy(engine);
}

WPE_TEST_MAIN(WPE_TEST_CASE(test_replay_taps_holds_and_order), WPE_TEST_CASE(test_replay_pads_and_mouse),
              WPE_TEST_CASE(test_replay_rejects_mistakes), WPE_TEST_CASE(test_recording_replays_as_played),
              WPE_TEST_CASE(test_engine_runs_an_input_file))
