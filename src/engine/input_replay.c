#define WPE_LOG_MODULE "replay"
#include "engine/input_replay.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "core/alloc.h"
#include "core/debug.h"
#include "core/json.h"
#include "core/log.h"
#include "engine/json_read.h"
#include "platform/platform.h"

/* A time is due once the clock is this close: recordings round times to microseconds. */
#define WPE__TIME_EPSILON 1e-5
#define WPE__MAX_EVENTS 1000000u
#define WPE__MAX_FRAME 1000000000u
#define WPE__MAX_SECONDS 1e6

typedef enum wpe__Hold { WPE__HOLD_NONE, WPE__HOLD_FRAMES, WPE__HOLD_SECONDS } wpe__Hold;

typedef struct wpe__When {
    bool by_time;
    uint32_t frame;
    double time;
} wpe__When;

typedef struct wpe__ReplayEvent {
    WPE_InputEvent event; /* .text owned (wpe_alloc) for TEXT events. */
    wpe__When when;
    wpe__Hold hold; /* Released automatically this long after it plays (buttons only). */
    uint32_t hold_frames;
    double hold_seconds;
    bool counted;   /* The first part of a file event (a click's move doesn't count separately). */
    bool has_delta; /* A mouse move with its own "delta" (else the change from the last position). */
} wpe__ReplayEvent;

struct WPE_InputReplay {
    wpe__ReplayEvent* events;
    uint32_t count, next;
    wpe__ReplayEvent* releases; /* Pending automatic releases (their `when` resolved to an absolute one). */
    uint32_t release_count, release_capacity;
    float mouse_x, mouse_y; /* The last position played, for moves without a "delta". */
};

static bool wpe__due(const wpe__When* when, uint32_t frame, double time) {
    return when->by_time ? time >= when->time - WPE__TIME_EPSILON : frame >= when->frame;
}

/* ---- Parsing ------------------------------------------------------------------------------------ */

static bool wpe__read_name(wpe__JsonReader* r, const WPE_JsonValue* item, const char* key, uint32_t* out,
                           bool (*lookup)(const char*, uint32_t*)) {
    const WPE_JsonValue* v = wpe_json_get(item, key);
    const char* name = wpe_json_string(v);
    if (!name) return wpe__json_fail(r, v, WPE_RESULT_ERROR_PARSE, "\"%s\" must be a name", key);
    if (!lookup(name, out))
        return wpe__json_fail(r, v, WPE_RESULT_ERROR_PARSE, "unknown %s \"%s\"", key, name);
    return true;
}

static bool wpe__key_lookup(const char* name, uint32_t* out) {
    WPE_Key key = 0;
    if (!wpe_input_key_from_name(name, &key)) return false;
    *out = key;
    return true;
}

static bool wpe__mouse_lookup(const char* name, uint32_t* out) {
    WPE_MouseButton button = WPE_MOUSE_LEFT;
    if (!wpe_input_mouse_button_from_name(name, &button)) return false;
    *out = (uint32_t)button;
    return true;
}

static bool wpe__pad_lookup(const char* name, uint32_t* out) {
    WPE_GamepadButton button = 0;
    if (!wpe_input_pad_button_from_name(name, &button)) return false;
    *out = (uint32_t)button;
    return true;
}

static bool wpe__axis_lookup(const char* name, uint32_t* out) {
    WPE_GamepadAxis axis = 0;
    if (!wpe_input_pad_axis_from_name(name, &axis)) return false;
    *out = (uint32_t)axis;
    return true;
}

/* Reads "down", "frames" and "seconds" for a button-like event: a tap (one frame) unless given. */
static bool wpe__read_press(wpe__JsonReader* r, const WPE_JsonValue* item, wpe__ReplayEvent* e) {
    const bool has_down = wpe_json_get(item, "down") != NULL;
    const bool has_frames = wpe_json_get(item, "frames") != NULL;
    const bool has_seconds = wpe_json_get(item, "seconds") != NULL;
    if (has_down + has_frames + has_seconds > 1)
        return wpe__json_fail(r, item, WPE_RESULT_ERROR_PARSE,
                              "give at most one of \"down\", \"frames\" and \"seconds\"");
    e->event.down = true;
    if (has_down) return wpe__json_read_bool(r, item, "down", &e->event.down);
    if (has_seconds) {
        e->hold = WPE__HOLD_SECONDS;
        return wpe__json_read_double(r, item, "seconds", 0.0, WPE__MAX_SECONDS, &e->hold_seconds);
    }
    e->hold = WPE__HOLD_FRAMES;
    e->hold_frames = 1;
    return wpe__json_read_uint(r, item, "frames", 1, WPE__MAX_FRAME, &e->hold_frames);
}

static bool wpe__read_player(wpe__JsonReader* r, const WPE_JsonValue* item, wpe__ReplayEvent* e) {
    uint32_t player = 1;
    if (!wpe__json_read_uint(r, item, "player", 1, WPE_INPUT_MAX_PLAYERS, &player)) return false;
    e->event.player = player - 1;
    return true;
}

/* One file event: one replay event, or two for a mouse move with a click. */
static bool wpe__parse_event(wpe__JsonReader* r, const WPE_JsonValue* item, wpe__ReplayEvent* out,
                             uint32_t* out_count) {
    if (!WPE__JSON_CHECK_OBJECT(r, item, "event", "frame", "time", "key", "pad_button", "pad_axis", "value",
                                "player", "text", "mouse", "delta", "click", "mouse_button", "down", "frames",
                                "seconds"))
        return false;
    wpe__ReplayEvent e = {.counted = true};
    const bool has_frame = wpe_json_get(item, "frame") != NULL, has_time = wpe_json_get(item, "time") != NULL;
    if (has_frame == has_time)
        return wpe__json_fail(r, item, WPE_RESULT_ERROR_PARSE,
                              "an event needs a \"frame\" or a \"time\" (one)");
    e.when.by_time = has_time;
    if (!wpe__json_read_uint(r, item, "frame", 0, WPE__MAX_FRAME, &e.when.frame) ||
        !wpe__json_read_double(r, item, "time", 0.0, WPE__MAX_SECONDS, &e.when.time))
        return false;

    static const char* const kinds[] = {"key", "pad_button", "pad_axis", "text", "mouse", "mouse_button"};
    const char* kind = NULL;
    for (uint32_t k = 0; k < sizeof kinds / sizeof kinds[0]; ++k) {
        if (!wpe_json_get(item, kinds[k])) continue;
        const bool mouse_pair = kind && strcmp(kind, "mouse") == 0 && strcmp(kinds[k], "mouse_button") == 0;
        if (kind && !mouse_pair)
            return wpe__json_fail(r, item, WPE_RESULT_ERROR_PARSE,
                                  "an event is one of \"key\", "
                                  "\"pad_button\", \"pad_axis\", \"text\" and \"mouse\"");
        if (!mouse_pair) kind = kinds[k];
    }
    if (!kind)
        return wpe__json_fail(r, item, WPE_RESULT_ERROR_PARSE,
                              "an event needs \"key\", \"pad_button\", \"pad_axis\", \"text\", \"mouse\" or "
                              "\"mouse_button\"");
    /* Keys that belong to other kinds are mistakes worth reporting. */
    const bool is_mouse = strcmp(kind, "mouse") == 0 || strcmp(kind, "mouse_button") == 0;
    const bool presses =
        strcmp(kind, "key") == 0 || strcmp(kind, "pad_button") == 0 || strcmp(kind, "mouse_button") == 0 ||
        (strcmp(kind, "mouse") == 0 && (wpe_json_get(item, "click") || wpe_json_get(item, "mouse_button")));
    if (!presses &&
        (wpe_json_get(item, "down") || wpe_json_get(item, "frames") || wpe_json_get(item, "seconds")))
        return wpe__json_fail(r, item, WPE_RESULT_ERROR_PARSE,
                              "\"down\", \"frames\" and \"seconds\" are for "
                              "keys, pad buttons and mouse buttons");
    if ((wpe_json_get(item, "player") && strcmp(kind, "pad_button") != 0 && strcmp(kind, "pad_axis") != 0) ||
        (wpe_json_get(item, "value") && strcmp(kind, "pad_axis") != 0) ||
        (!is_mouse && (wpe_json_get(item, "delta") || wpe_json_get(item, "click"))))
        return wpe__json_fail(r, item, WPE_RESULT_ERROR_PARSE, "a key of another kind of event");

    *out_count = 1;
    if (strcmp(kind, "key") == 0) {
        e.event.kind = WPE_INPUT_EVENT_KEY;
        if (!wpe__read_name(r, item, "key", &e.event.code, wpe__key_lookup) || !wpe__read_press(r, item, &e))
            return false;
    } else if (strcmp(kind, "pad_button") == 0) {
        e.event.kind = WPE_INPUT_EVENT_PAD_BUTTON;
        if (!wpe__read_name(r, item, "pad_button", &e.event.code, wpe__pad_lookup) ||
            !wpe__read_player(r, item, &e) || !wpe__read_press(r, item, &e))
            return false;
    } else if (strcmp(kind, "pad_axis") == 0) {
        e.event.kind = WPE_INPUT_EVENT_PAD_AXIS;
        if (!wpe_json_get(item, "value"))
            return wpe__json_fail(r, item, WPE_RESULT_ERROR_PARSE, "a \"pad_axis\" event needs a \"value\"");
        if (!wpe__read_name(r, item, "pad_axis", &e.event.code, wpe__axis_lookup) ||
            !wpe__read_player(r, item, &e) ||
            !wpe__json_read_float(r, item, "value", -1.0, 1.0, &e.event.value))
            return false;
    } else if (strcmp(kind, "text") == 0) {
        const WPE_JsonValue* v = wpe_json_get(item, "text");
        const char* text = wpe_json_string(v);
        if (!text) return wpe__json_fail(r, v, WPE_RESULT_ERROR_PARSE, "\"text\" must be a string");
        const size_t length = strlen(text);
        if (length == 0 || length >= WPE_INPUT_TEXT_MAX)
            return wpe__json_fail(r, v, WPE_RESULT_ERROR_PARSE, "\"text\" must be 1..%u bytes",
                                  WPE_INPUT_TEXT_MAX - 1);
        char* copy = wpe_alloc(length + 1);
        if (!copy) return wpe__json_fail(r, v, WPE_RESULT_ERROR_OUT_OF_MEMORY, "out of memory");
        memcpy(copy, text, length + 1);
        e.event.kind = WPE_INPUT_EVENT_TEXT;
        e.event.text = copy;
    } else {
        /* "mouse": [x, y] moves (with "delta" [dx, dy], else the change from the last position), "click"
         * taps a button there; "mouse_button" alone presses or releases at the last position. */
        float at[2] = {0}, delta[2] = {0};
        /* (With "mouse_button" the position is where it's pressed, as OS button events carry one: no move.)
         */
        const bool placed = wpe_json_get(item, "mouse") != NULL;
        const bool moves = placed && !wpe_json_get(item, "mouse_button");
        const bool has_delta = wpe_json_get(item, "delta") != NULL;
        if (has_delta && !moves)
            return wpe__json_fail(r, item, WPE_RESULT_ERROR_PARSE, "\"delta\" belongs to a \"mouse\" move");
        if (wpe_json_get(item, "click") && wpe_json_get(item, "mouse_button"))
            return wpe__json_fail(r, item, WPE_RESULT_ERROR_PARSE,
                                  "give \"click\" or \"mouse_button\", not both");
        if (placed && !wpe__json_read_floats(r, wpe_json_get(item, "mouse"), "mouse", 2, at)) return false;
        if (has_delta && !wpe__json_read_floats(r, wpe_json_get(item, "delta"), "delta", 2, delta))
            return false;
        uint32_t n = 0;
        if (moves) {
            out[n] = e;
            out[n].event = (WPE_InputEvent){
                .kind = WPE_INPUT_EVENT_MOUSE_MOVE, .x = at[0], .y = at[1], .dx = delta[0], .dy = delta[1]};
            out[n].has_delta = has_delta;
            ++n;
        }
        const char* button_key = wpe_json_get(item, "click") ? "click" : "mouse_button";
        if (wpe_json_get(item, button_key)) {
            wpe__ReplayEvent b = e;
            b.counted = n == 0;
            b.event = (WPE_InputEvent){.kind = WPE_INPUT_EVENT_MOUSE_BUTTON, .x = at[0], .y = at[1]};
            if (!wpe__read_name(r, item, button_key, &b.event.code, wpe__mouse_lookup)) return false;
            if (strcmp(button_key, "click") == 0) {
                if (wpe_json_get(item, "down"))
                    return wpe__json_fail(r, item, WPE_RESULT_ERROR_PARSE,
                                          "a \"click\" is a tap: use \"mouse_button\" with \"down\"");
                if (!wpe__read_press(r, item, &b)) return false;
            } else if (!wpe__read_press(r, item, &b)) {
                return false;
            }
            /* (No position given: pressed wherever the mouse is; marked by a NaN x.) */
            if (!placed) b.event.x = b.event.y = NAN;
            out[n++] = b;
        }
        *out_count = n;
        return true;
    }
    out[0] = e;
    return true;
}

static void wpe__free_events(wpe__ReplayEvent* events, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
        if (events[i].event.kind == WPE_INPUT_EVENT_TEXT) wpe_free((void*)events[i].event.text);
    }
    wpe_free(events);
}

/* The file's "events" array, after checking its header; NULL after recording an error. */
static const WPE_JsonValue* wpe__events_of(wpe__JsonReader* r, const WPE_JsonValue* root) {
    if (!WPE__JSON_CHECK_OBJECT(r, root, "input replay", "format", "version", "events")) return NULL;
    const char* format = wpe_json_string(wpe_json_get(root, "format"));
    if (!format || strcmp(format, "wpe.input") != 0) {
        wpe__json_fail(r, root, WPE_RESULT_ERROR_PARSE,
                       "not an input file (\"format\" must be \"wpe.input\")");
        return NULL;
    }
    uint32_t version = 0;
    if (!wpe__json_read_uint(r, root, "version", 1, UINT32_MAX, &version)) return NULL;
    if (version == 0) {
        wpe__json_fail(r, root, WPE_RESULT_ERROR_PARSE, "\"version\" is required");
        return NULL;
    }
    if (version > WPE_INPUT_REPLAY_FORMAT_VERSION) {
        wpe__json_fail(r, root, WPE_RESULT_ERROR_UNSUPPORTED,
                       "format version %u is newer than this engine's (%u)", version,
                       WPE_INPUT_REPLAY_FORMAT_VERSION);
        return NULL;
    }
    const WPE_JsonValue* list = wpe_json_get(root, "events");
    if (wpe_json_type(list) != WPE_JSON_ARRAY) {
        wpe__json_fail(r, root, WPE_RESULT_ERROR_PARSE, "\"events\" must be an array");
        return NULL;
    }
    if (wpe_json_count(list) > WPE__MAX_EVENTS) {
        wpe__json_fail(r, list, WPE_RESULT_ERROR_PARSE, "more than %u events", WPE__MAX_EVENTS);
        return NULL;
    }
    return list;
}

WPE_Result wpe_input_replay_parse(const char* text, size_t size, const char* name,
                                  WPE_InputReplay** out_replay) {
    if (!text || !out_replay) return WPE_RESULT_ERROR_NULL_ARG;
    *out_replay = NULL;
    wpe__JsonReader r = {.name = name ? name : "(input)", .kind = "input replay"};
    WPE_JsonDocument* doc = NULL;
    WPE_JsonError error;
    WPE_Result result = wpe_json_parse(text, size, &doc, &error);
    if (result == WPE_RESULT_ERROR_PARSE)
        wpe_log_error("input replay '%s', line %u, column %u: %s", r.name, error.line, error.column,
                      error.message);
    if (result != WPE_RESULT_OK) return result;

    wpe__ReplayEvent* events = NULL;
    uint32_t count = 0;
    const WPE_JsonValue* list = wpe__events_of(&r, wpe_json_root(doc));
    if (list) {
        const uint32_t n = wpe_json_count(list);
        events = wpe_alloc_zeroed(n * 2u + 1u, sizeof *events); /* (A click is two.) */
        if (!events) r.result = WPE_RESULT_ERROR_OUT_OF_MEMORY;
        for (uint32_t i = 0; events && i < n && r.result == WPE_RESULT_OK; ++i) {
            uint32_t made = 0;
            if (wpe__parse_event(&r, wpe_json_at(list, i), events + count, &made)) count += made;
        }
    }
    wpe_json_free(doc);
    if (r.result != WPE_RESULT_OK) {
        if (events) wpe__free_events(events, count);
        return r.result;
    }
    WPE_InputReplay* replay = wpe_alloc_zeroed(1, sizeof *replay);
    if (!replay) {
        wpe__free_events(events, count);
        return WPE_RESULT_ERROR_OUT_OF_MEMORY;
    }
    replay->events = events;
    replay->count = count;
    *out_replay = replay;
    return WPE_RESULT_OK;
}

WPE_Result wpe_input_replay_load(const char* os_path, WPE_InputReplay** out_replay) {
    if (!os_path || !out_replay) return WPE_RESULT_ERROR_NULL_ARG;
    *out_replay = NULL;
    void* data = NULL;
    size_t size = 0;
    WPE_Result result = wpe_file_read_all(os_path, &data, &size);
    if (result != WPE_RESULT_OK) {
        wpe_log_error("cannot read the input file '%s': %s", os_path, wpe_result_to_string(result));
        return result;
    }
    result = wpe_input_replay_parse(data, size, os_path, out_replay);
    wpe_free(data);
    return result;
}

void wpe_input_replay_destroy(WPE_InputReplay* replay) {
    if (!replay) return;
    wpe__free_events(replay->events, replay->count);
    wpe_free(replay->releases);
    wpe_free(replay);
}

uint32_t wpe_input_replay_remaining(const WPE_InputReplay* replay) {
    if (!replay) return 0;
    uint32_t left = 0;
    for (uint32_t i = replay->next; i < replay->count; ++i)
        left += replay->events[i].counted;
    return left;
}

/* ---- Playing ------------------------------------------------------------------------------------ */

static bool wpe__push_release(WPE_InputReplay* replay, const WPE_InputEvent* press, wpe__When when) {
    if (replay->release_count == replay->release_capacity) {
        const uint32_t capacity = replay->release_capacity ? replay->release_capacity * 2u : 16u;
        wpe__ReplayEvent* grown = wpe_alloc_zeroed(capacity, sizeof *grown);
        if (!grown) return false;
        if (replay->release_count) memcpy(grown, replay->releases, replay->release_count * sizeof *grown);
        wpe_free(replay->releases);
        replay->releases = grown;
        replay->release_capacity = capacity;
    }
    wpe__ReplayEvent* release = &replay->releases[replay->release_count++];
    *release = (wpe__ReplayEvent){.event = *press, .when = when};
    release->event.down = false;
    return true;
}

static WPE_Result wpe__play(WPE_InputReplay* replay, WPE_Input* input, WPE_InputEvent event) {
    if (event.kind == WPE_INPUT_EVENT_MOUSE_BUTTON && isnan(event.x)) {
        event.x = replay->mouse_x;
        event.y = replay->mouse_y;
    }
    if (event.kind == WPE_INPUT_EVENT_MOUSE_BUTTON || event.kind == WPE_INPUT_EVENT_MOUSE_MOVE) {
        replay->mouse_x = event.x;
        replay->mouse_y = event.y;
    }
    return wpe_input_simulate(input, &event);
}

WPE_Result wpe_input_replay_apply(WPE_InputReplay* replay, WPE_Input* input, uint32_t frame, double time) {
    if (!replay || !input) return WPE_RESULT_ERROR_NULL_ARG;
    WPE_Result result = WPE_RESULT_OK;
    /* Releases first, so a key tapped again the frame its last tap ends is pressed anew. */
    for (uint32_t i = 0; i < replay->release_count;) {
        wpe__ReplayEvent* release = &replay->releases[i];
        if (!wpe__due(&release->when, frame, time)) {
            ++i;
            continue;
        }
        const WPE_Result played = wpe__play(replay, input, release->event);
        if (result == WPE_RESULT_OK) result = played;
        *release = replay->releases[--replay->release_count];
    }
    while (replay->next < replay->count && wpe__due(&replay->events[replay->next].when, frame, time)) {
        const wpe__ReplayEvent* e = &replay->events[replay->next++];
        WPE_InputEvent event = e->event;
        if (event.kind == WPE_INPUT_EVENT_MOUSE_MOVE && !e->has_delta) {
            event.dx = event.x - replay->mouse_x;
            event.dy = event.y - replay->mouse_y;
        }
        const WPE_Result played = wpe__play(replay, input, event);
        if (result == WPE_RESULT_OK) result = played;
        if (event.kind == WPE_INPUT_EVENT_MOUSE_MOVE || e->hold == WPE__HOLD_NONE) continue;
        const wpe__When when = e->hold == WPE__HOLD_FRAMES
                                   ? (wpe__When){.frame = frame + e->hold_frames}
                                   : (wpe__When){.by_time = true, .time = time + e->hold_seconds};
        if (!wpe__push_release(replay, &event, when) && result == WPE_RESULT_OK) {
            wpe_log_error("out of memory scheduling a release");
            result = WPE_RESULT_ERROR_OUT_OF_MEMORY;
        }
    }
    return result;
}

/* ---- Recording ---------------------------------------------------------------------------------- */

typedef struct wpe__Recorded {
    WPE_InputEvent event; /* .text owned for TEXT events. */
    double time;
} wpe__Recorded;

struct WPE_InputRecorder {
    WPE_Input* input;
    wpe__Recorded* events;
    uint32_t count, capacity;
    double time;
    bool failed; /* Ran out of memory: the rest wasn't kept. */
};

static void wpe__record(void* user_data, const WPE_InputEvent* event) {
    WPE_InputRecorder* rec = user_data;
    if (rec->failed) return;
    if (rec->count == rec->capacity) {
        const uint32_t capacity = rec->capacity ? rec->capacity * 2u : 256u;
        wpe__Recorded* grown = capacity <= WPE__MAX_EVENTS ? wpe_alloc(capacity * sizeof *grown) : NULL;
        if (!grown) {
            wpe_log_error("input recording stopped: too many events or out of memory (%u kept)", rec->count);
            rec->failed = true;
            return;
        }
        if (rec->count) memcpy(grown, rec->events, rec->count * sizeof *grown);
        wpe_free(rec->events);
        rec->events = grown;
        rec->capacity = capacity;
    }
    wpe__Recorded* r = &rec->events[rec->count];
    r->event = *event;
    r->time = rec->time;
    if (event->kind == WPE_INPUT_EVENT_TEXT) {
        const size_t length = event->text ? strlen(event->text) : 0;
        char* copy = length ? wpe_alloc(length + 1) : NULL;
        if (!copy) return; /* (Nothing typed, or no memory: skipped.) */
        memcpy(copy, event->text, length + 1);
        r->event.text = copy;
    }
    ++rec->count;
}

WPE_Result wpe_input_recorder_create(WPE_Input* input, WPE_InputRecorder** out_recorder) {
    if (!input || !out_recorder) return WPE_RESULT_ERROR_NULL_ARG;
    *out_recorder = NULL;
    WPE_InputRecorder* rec = wpe_alloc_zeroed(1, sizeof *rec);
    if (!rec) return WPE_RESULT_ERROR_OUT_OF_MEMORY;
    rec->input = input;
    wpe_input_set_observer(input, wpe__record, rec);
    *out_recorder = rec;
    return WPE_RESULT_OK;
}

void wpe_input_recorder_destroy(WPE_InputRecorder* rec) {
    if (!rec) return;
    wpe_input_set_observer(rec->input, NULL, NULL);
    for (uint32_t i = 0; i < rec->count; ++i) {
        if (rec->events[i].event.kind == WPE_INPUT_EVENT_TEXT) wpe_free((void*)rec->events[i].event.text);
    }
    wpe_free(rec->events);
    wpe_free(rec);
}

void wpe_input_recorder_set_time(WPE_InputRecorder* rec, uint32_t frame, double time) {
    (void)frame;
    if (rec) rec->time = time;
}

uint32_t wpe_input_recorder_count(const WPE_InputRecorder* rec) {
    return rec ? rec->count : 0;
}

static void wpe__write_event(WPE_JsonWriter* w, const wpe__Recorded* r) {
    const WPE_InputEvent* e = &r->event;
    wpe_json_write_object_begin(w);
    wpe_json_write_key(w, "time");
    wpe_json_write_rounded(w, round(r->time * 1e6) / 1e6, 12);
    switch (e->kind) {
    case WPE_INPUT_EVENT_KEY:
        wpe_json_write_key(w, "key");
        wpe_json_write_string(w, wpe_input_key_name(e->code));
        wpe_json_write_key(w, "down");
        wpe_json_write_bool(w, e->down);
        break;
    case WPE_INPUT_EVENT_TEXT:
        wpe_json_write_key(w, "text");
        wpe_json_write_string(w, e->text);
        break;
    case WPE_INPUT_EVENT_MOUSE_BUTTON:
    case WPE_INPUT_EVENT_MOUSE_MOVE:
        wpe_json_write_key(w, "mouse");
        wpe_json_write_array_begin(w, true);
        wpe_json_write_rounded(w, e->x, 6);
        wpe_json_write_rounded(w, e->y, 6);
        wpe_json_write_array_end(w);
        if (e->kind == WPE_INPUT_EVENT_MOUSE_MOVE) {
            wpe_json_write_key(w, "delta");
            wpe_json_write_array_begin(w, true);
            wpe_json_write_rounded(w, e->dx, 6);
            wpe_json_write_rounded(w, e->dy, 6);
            wpe_json_write_array_end(w);
        } else {
            wpe_json_write_key(w, "mouse_button");
            wpe_json_write_string(w, wpe_input_mouse_button_name((WPE_MouseButton)e->code));
            wpe_json_write_key(w, "down");
            wpe_json_write_bool(w, e->down);
        }
        break;
    case WPE_INPUT_EVENT_PAD_BUTTON:
        wpe_json_write_key(w, "pad_button");
        wpe_json_write_string(w, wpe_input_pad_button_name((WPE_GamepadButton)e->code));
        wpe_json_write_key(w, "player");
        wpe_json_write_integer(w, (int64_t)e->player + 1);
        wpe_json_write_key(w, "down");
        wpe_json_write_bool(w, e->down);
        break;
    case WPE_INPUT_EVENT_PAD_AXIS:
        wpe_json_write_key(w, "pad_axis");
        wpe_json_write_string(w, wpe_input_pad_axis_name((WPE_GamepadAxis)e->code));
        wpe_json_write_key(w, "player");
        wpe_json_write_integer(w, (int64_t)e->player + 1);
        wpe_json_write_key(w, "value");
        wpe_json_write_rounded(w, e->value, 5);
        break;
    }
    wpe_json_write_object_end(w);
}

WPE_Result wpe_input_recorder_save(const WPE_InputRecorder* rec, const char* os_path) {
    if (!rec || !os_path) return WPE_RESULT_ERROR_NULL_ARG;
    WPE_File* file = NULL;
    WPE_Result result = wpe_file_open(os_path, true, &file);
    if (result != WPE_RESULT_OK) {
        wpe_log_error("cannot write the input recording '%s': %s", os_path, wpe_result_to_string(result));
        return result;
    }
    static const char head[] = "{\"format\": \"wpe.input\", \"version\": 1, \"events\": [\n";
    result = wpe_file_write(file, head, sizeof head - 1);
    /* One event a line: small diffs when a test's recording is redone. */
    for (uint32_t i = 0; i < rec->count && result == WPE_RESULT_OK; ++i) {
        WPE_JsonWriter* w = NULL;
        result = wpe_json_writer_create(&w);
        if (result != WPE_RESULT_OK) break;
        wpe_json_writer_set_compact(w, true);
        wpe__write_event(w, &rec->events[i]);
        const char* text = NULL;
        size_t size = 0;
        result = wpe_json_writer_finish(w, &text, &size);
        if (result == WPE_RESULT_OK) {
            while (size > 0 && text[size - 1] == '\n')
                --size;
            result = wpe_file_write(file, "  ", 2);
            if (result == WPE_RESULT_OK) result = wpe_file_write(file, text, size);
            if (result == WPE_RESULT_OK)
                result = wpe_file_write(file, i + 1 < rec->count ? ",\n" : "\n", i + 1 < rec->count ? 2 : 1);
        }
        wpe_json_writer_destroy(w);
    }
    if (result == WPE_RESULT_OK) result = wpe_file_write(file, "]}\n", 3);
    const WPE_Result closed = wpe_file_close(file);
    if (result == WPE_RESULT_OK) result = closed;
    if (result != WPE_RESULT_OK)
        wpe_log_error("writing the input recording '%s' failed: %s", os_path, wpe_result_to_string(result));
    return result;
}
