/**
 * @file input_replay.h
 * @brief Scripted input: replays (an input file played into a run, frame by frame) and recordings (a
 *        played session's input written as such a file), for automated tests of a game as players play it.
 *
 * The file format (docs/runtime.md#input-replays) is strict JSON:
 *
 *   {"format": "wpe.input", "version": 1, "events": [
 *     {"frame": 60, "key": "return"},                         a tap: down this frame, up the next
 *     {"time": 2.5, "key": "right", "frames": 30},            held 30 frames
 *     {"time": 3.0, "pad_button": "south", "player": 1, "seconds": 0.5},
 *     {"frame": 200, "pad_axis": "left_x", "value": -1},      a stick held until set again
 *     {"frame": 260, "key": "space", "down": true},           pressed, released by a later "down": false
 *     {"frame": 300, "text": "Alice"},                        typed into a text field
 *     {"frame": 320, "mouse": [160, 120], "click": "left"}    moved there (and clicked)
 *   ]}
 *
 * Each event happens at a frame (counted from 0, the run's first) or a time (seconds of frame time since
 * the run started), and events play in file order: one waits for the events before it. Pad events go to
 * simulated gamepads (wpe_input_simulate), so real pads don't take the players' slots.
 *
 * - Dependencies: core (JSON), input, platform (files)
 * - Thread affinity: main thread only
 *
 * @author WillPowerEngine Team
 */
#ifndef WPE_ENGINE_INPUT_REPLAY_H
#define WPE_ENGINE_INPUT_REPLAY_H

#include <stddef.h>
#include <stdint.h>

#include "core/result.h"
#include "input/input.h"

#define WPE_INPUT_REPLAY_FORMAT_VERSION 1u

typedef struct WPE_InputReplay WPE_InputReplay;

/**
 * Parses an input file's text.
 * @param name for messages (a file name), may be NULL.
 * @param out_replay receives the replay; free with wpe_input_replay_destroy().
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG, WPE_RESULT_ERROR_PARSE (logged with the line),
 *         WPE_RESULT_ERROR_UNSUPPORTED (a newer version) or WPE_RESULT_ERROR_OUT_OF_MEMORY.
 * @thread_safety Any thread
 */
[[nodiscard]] WPE_Result wpe_input_replay_parse(const char* text, size_t size, const char* name,
                                                WPE_InputReplay** out_replay);

/** Reads and parses the input file at an OS path. @return as wpe_input_replay_parse(), or a file error
 * (logged). @thread_safety Any thread */
[[nodiscard]] WPE_Result wpe_input_replay_load(const char* os_path, WPE_InputReplay** out_replay);

/** Frees a replay; NULL is a no-op. @thread_safety Owning thread */
void wpe_input_replay_destroy(WPE_InputReplay* replay);

/**
 * Plays the events due at `frame` (the frame's number from 0) and `time` (seconds of frame time before
 * it) into `input`, with the releases of taps and holds now due. Call once per frame between
 * wpe_input_begin_frame() and wpe_input_update().
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or the first simulation error (logged).
 * @thread_safety Main thread only
 */
WPE_Result wpe_input_replay_apply(WPE_InputReplay* replay, WPE_Input* input, uint32_t frame, double time);

/** @return The events (taps and holds count once) not played yet. @thread_safety Owning thread */
uint32_t wpe_input_replay_remaining(const WPE_InputReplay* replay);

typedef struct WPE_InputRecorder WPE_InputRecorder;

/**
 * Starts recording `input`'s events (it installs itself as the input's observer until destroyed).
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or WPE_RESULT_ERROR_OUT_OF_MEMORY.
 * @thread_safety Main thread only
 */
[[nodiscard]] WPE_Result wpe_input_recorder_create(WPE_Input* input, WPE_InputRecorder** out_recorder);

/** Stops recording (removing the observer) and frees the recorder; NULL is a no-op. @thread_safety Main
 * thread only */
void wpe_input_recorder_destroy(WPE_InputRecorder* recorder);

/** The frame and time events coming in now belong to (set before each frame's events). @thread_safety Main
 * thread only */
void wpe_input_recorder_set_time(WPE_InputRecorder* recorder, uint32_t frame, double time);

/** @return The events recorded so far. @thread_safety Main thread only */
uint32_t wpe_input_recorder_count(const WPE_InputRecorder* recorder);

/**
 * Writes the recording as an input file (each event with its time, so it replays at the same moments
 * whatever the frame rate; with --fixed-dt, on the same frames too).
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG, WPE_RESULT_ERROR_OUT_OF_MEMORY or WPE_RESULT_ERROR_IO
 *         (logged).
 * @thread_safety Main thread only
 */
WPE_Result wpe_input_recorder_save(const WPE_InputRecorder* recorder, const char* os_path);

#endif /* WPE_ENGINE_INPUT_REPLAY_H */
