/**
 * @file platform.h
 * @brief OS integration: window creation, event pumping, presenting framebuffers, timing and
 *        PNG image I/O. Wraps SDL3; no SDL types appear in this interface.
 *
 * - Dependencies: core, renderer (WPE_Framebuffer / WPE_Color), SDL3 (private)
 * - Thread affinity: windows and events are main thread only; image I/O and time are any thread
 *
 * @author WillPowerEngine Team
 */
#ifndef WPE_PLATFORM_PLATFORM_H
#define WPE_PLATFORM_PLATFORM_H

#include <stddef.h>
#include <stdint.h>

#include "core/result.h"
#include "renderer/renderer.h"

typedef struct WPE_Window WPE_Window;

/**
 * An OS event as read by the event pump. Opaque to the engine: only modules allowed to use SDL
 * (input, and later the editor) interpret it, as a `const SDL_Event*`.
 */
typedef struct WPE_PlatformEvent WPE_PlatformEvent;

/**
 * A window's GPU-accelerated 2D renderer. Opaque like WPE_PlatformEvent: only modules allowed to use
 * SDL (the editor) interpret it, as an `SDL_Renderer*`.
 */
typedef struct WPE_PlatformRenderer WPE_PlatformRenderer;

/** Receives each event read by the pump; `event` is valid only during the call. */
typedef void (*WPE_PlatformEventFn)(const WPE_PlatformEvent* event, void* user_data);

/** How a presented framebuffer fills the window (always nearest-filtered). */
typedef enum WPE_WindowScaling {
    /* As large as fits, keeping the aspect ratio; the rest is border. Fractional scales make some
     * pixels a screen pixel wider than others. */
    WPE_WINDOW_SCALING_FIT = 0,
    /* Like FIT, but by whole multiples only (2x, 3x...), so every pixel is the same size; a window smaller
     * than the framebuffer falls back to FIT. */
    WPE_WINDOW_SCALING_INTEGER,
    /* Fills the whole window, distorting the aspect ratio. */
    WPE_WINDOW_SCALING_STRETCH,
} WPE_WindowScaling;

typedef struct WPE_WindowDesc {
    const char* title; /* Required; copied by SDL. */
    uint32_t width;    /* Initial client size in pixels. */
    uint32_t height;
    bool resizable;
    bool vsync;
    bool fullscreen; /* Borderless fullscreen on the current display (the desktop's mode, never exclusive). */
    WPE_WindowScaling scaling;
    /* Alt+Enter switches between fullscreen and windowed in wpe_window_poll_events(), which then keeps the
     * key press from the event handler (key repeats too). */
    bool alt_enter;
} WPE_WindowDesc;

/** A player's display choices, as an options screen sets them (the engine keeps them for the next run). */
typedef struct WPE_DisplaySettings {
    bool fullscreen;           /* Borderless, on the desktop's own mode. */
    WPE_WindowScaling scaling; /* How the image fills the window or screen. */
    uint32_t scale;            /* The window's size in framebuffer multiples while windowed (1..16). */
    bool vsync;
} WPE_DisplaySettings;

/**
 * Opens a window that can present WPE_Framebuffers (scaled with nearest filtering as `scaling` says).
 *
 * @param out_window Receives the window; owned by the caller, release with wpe_window_destroy().
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG, WPE_RESULT_ERROR_INVALID_ARG,
 *         WPE_RESULT_ERROR_OUT_OF_MEMORY or WPE_RESULT_ERROR (SDL failure; an ERROR is logged).
 *
 * @thread_safety Main thread only
 */
[[nodiscard]] WPE_Result wpe_window_create(const WPE_WindowDesc* desc, WPE_Window** out_window);

/** Closes the window (ownership consumed); NULL is a no-op. @thread_safety Main thread only */
void wpe_window_destroy(WPE_Window* window);

/**
 * Processes pending OS events, passing each to the window's event handler (if set). Mouse
 * coordinates in the events are converted to framebuffer pixels of the last presented frame.
 *
 * @return false once the user has requested to close the window (it stays false afterwards).
 *
 * @thread_safety Main thread only
 */
bool wpe_window_poll_events(WPE_Window* window);

/**
 * Withdraws the user's request to close the window, so wpe_window_poll_events() returns true again
 * (for hosts that ask first, such as an editor with unsaved changes).
 *
 * @thread_safety Main thread only
 */
void wpe_window_cancel_close(WPE_Window* window);

/** Sets the function receiving the events read by wpe_window_poll_events() (NULL removes it). @thread_safety
 * Main thread only */
void wpe_window_set_event_handler(WPE_Window* window, WPE_PlatformEventFn fn, void* user_data);

/**
 * Event pump for programs without a window (headless runs, tools, tests): reads every pending event
 * and passes it to `fn` (may be NULL to discard them). Only subsystems that were initialized
 * produce events (for example the input module's gamepad support).
 *
 * @return false if an application quit request was among the events.
 *
 * @thread_safety Main thread only
 */
bool wpe_platform_poll_events(WPE_PlatformEventFn fn, void* user_data);

/**
 * Captures the mouse: the cursor is hidden and confined, and motion arrives as relative deltas
 * (for mouse look).
 *
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or WPE_RESULT_ERROR (SDL failure; logged).
 *
 * @thread_safety Main thread only
 */
WPE_Result wpe_window_set_relative_mouse(WPE_Window* window, bool enabled);

/** Gets the window's client size in pixels (0 x 0 for NULL or on failure). @thread_safety Main thread only */
void wpe_window_size(const WPE_Window* window, uint32_t* out_width, uint32_t* out_height);

/**
 * Switches the window between borderless fullscreen (the desktop's mode) and windowed. The switch may finish
 * a little later on some systems; wpe_window_is_fullscreen() follows it.
 *
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or WPE_RESULT_ERROR (SDL failure; logged).
 *
 * @thread_safety Main thread only
 */
WPE_Result wpe_window_set_fullscreen(WPE_Window* window, bool fullscreen);

/** @return Whether the window is fullscreen now (also after Alt+Enter or the OS switched it; false for
 * NULL). @thread_safety Main thread only */
bool wpe_window_is_fullscreen(const WPE_Window* window);

/**
 * Resizes the window's client area and centers it on its display. Asked while fullscreen, the window gets
 * the size when it is windowed again.
 *
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG, WPE_RESULT_ERROR_INVALID_ARG (a zero or too large size)
 *         or WPE_RESULT_ERROR (SDL failure; logged).
 *
 * @thread_safety Main thread only
 */
WPE_Result wpe_window_set_size(WPE_Window* window, uint32_t width, uint32_t height);

/** Changes how presented frames fill the window, from the next present on. NULL is a no-op. @thread_safety
 * Main thread only */
void wpe_window_set_scaling(WPE_Window* window, WPE_WindowScaling scaling);

/**
 * Turns vertical sync on or off.
 *
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or WPE_RESULT_ERROR (not supported here; logged as a
 *         warning).
 *
 * @thread_safety Main thread only
 */
WPE_Result wpe_window_set_vsync(WPE_Window* window, bool vsync);

/** Gets the largest client area a window can have on the display the window is on: the desktop without task
 * bars, less the window's frame (0 x 0 for NULL or on failure). @thread_safety Main thread only */
void wpe_window_desktop_size(WPE_Window* window, uint32_t* out_width, uint32_t* out_height);

/**
 * Turns delivery of text input events (typed characters, with keyboard layout and IME applied) on or
 * off, e.g. while a text field has focus.
 *
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or WPE_RESULT_ERROR (SDL failure; logged).
 *
 * @thread_safety Main thread only
 */
WPE_Result wpe_window_set_text_input(WPE_Window* window, bool enabled);

/**
 * Puts text on the system clipboard.
 *
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or WPE_RESULT_ERROR (no clipboard, e.g. headless; logged).
 *
 * @thread_safety Main thread only
 */
WPE_Result wpe_clipboard_set_text(const char* text);

/**
 * Copies the system clipboard's text (UTF-8, cut at a whole character to fit `capacity`).
 *
 * @return The bytes written (0: empty, no text there, or no clipboard).
 *
 * @thread_safety Main thread only
 */
size_t wpe_clipboard_text(char* out, size_t capacity);

/** Changes the window title (copied). @thread_safety Main thread only */
void wpe_window_set_title(WPE_Window* window, const char* title);

/**
 * Displays a framebuffer's color target.
 *
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or WPE_RESULT_ERROR (SDL failure; logged).
 *
 * @thread_safety Main thread only
 */
WPE_Result wpe_window_present(WPE_Window* window, const WPE_Framebuffer* framebuffer);

/**
 * The renderer that presents the window, for hosts that draw the window themselves instead of
 * presenting framebuffers (the editor draws its interface on the GPU). Such a host never calls
 * wpe_window_present(), and event mouse coordinates are then the renderer's output pixels.
 *
 * @return The renderer, owned by the window (valid until wpe_window_destroy()), or NULL for NULL.
 *
 * @thread_safety Main thread only
 */
WPE_PlatformRenderer* wpe_window_renderer(WPE_Window* window);

/** @return Monotonic time in seconds since an unspecified point. @thread_safety Any thread */
double wpe_platform_time_seconds(void);

/** Blocks the calling thread for about `milliseconds` (at least that long). @thread_safety Any thread */
void wpe_platform_sleep_ms(uint32_t milliseconds);

/** An image in WPE_Color (0xAARRGGBB) pixels, rows tightly packed. */
typedef struct WPE_Image {
    uint32_t width;
    uint32_t height;
    WPE_Color* pixels; /* Owned; release with wpe_image_free(). */
} WPE_Image;

/**
 * Writes pixels to a PNG file (alpha preserved).
 *
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG, WPE_RESULT_ERROR_INVALID_ARG or
 *         WPE_RESULT_ERROR_IO (logged).
 *
 * @thread_safety Any thread
 */
WPE_Result wpe_image_save_png(const char* path, uint32_t width, uint32_t height, const WPE_Color* pixels);

/**
 * Reads a PNG file into memory.
 *
 * @param out_image Receives the image; free with wpe_image_free().
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG, WPE_RESULT_ERROR_IO (missing/unreadable file;
 *         logged) or WPE_RESULT_ERROR_OUT_OF_MEMORY.
 *
 * @thread_safety Any thread
 */
WPE_Result wpe_image_load_png(const char* path, WPE_Image* out_image);

/** Releases an image's pixels and zeroes it; NULL is a no-op. @thread_safety Any thread */
void wpe_image_free(WPE_Image* image);

/**
 * Reads a whole file into memory. Paths are UTF-8 on every platform.
 *
 * @param path File path; must not be NULL.
 * @param out_data Receives a wpe_alloc() buffer owned by the caller (release with wpe_free()). A
 *                 terminating NUL byte is appended (not counted in out_size) so text can be
 *                 parsed in place.
 * @param out_size Receives the file size in bytes.
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG, WPE_RESULT_ERROR_IO (logged) or
 *         WPE_RESULT_ERROR_OUT_OF_MEMORY.
 *
 * @thread_safety Any thread
 */
WPE_Result wpe_file_read_all(const char* path, void** out_data, size_t* out_size);

/**
 * Reads a file's last modification time (for change detection such as hot reload).
 *
 * @param out_time Receives an opaque, monotonically comparable timestamp (nanoseconds).
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or WPE_RESULT_ERROR_NOT_FOUND (no such file;
 *         not logged, since polling for missing files is normal).
 *
 * @thread_safety Any thread
 */
WPE_Result wpe_file_modified_time(const char* path, int64_t* out_time);

/** An open file stream (binary). */
typedef struct WPE_File WPE_File;

/**
 * Opens a file for reading, or for writing (created or truncated).
 *
 * @param out_file Receives the stream; close with wpe_file_close().
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG, WPE_RESULT_ERROR_NOT_FOUND (reading a missing
 *         file; not logged), WPE_RESULT_ERROR_IO (logged) or WPE_RESULT_ERROR_OUT_OF_MEMORY.
 *
 * @thread_safety Any thread; one stream must not be used by two threads at once
 */
[[nodiscard]] WPE_Result wpe_file_open(const char* path, bool write, WPE_File** out_file);

/**
 * Closes a stream (ownership consumed); NULL is a no-op.
 *
 * @return WPE_RESULT_OK, or WPE_RESULT_ERROR_IO when flushing written data failed (logged).
 *
 * @thread_safety Any thread
 */
WPE_Result wpe_file_close(WPE_File* file);

/** @return Bytes read (less than `size` only at end of file or on error). @thread_safety See wpe_file_open()
 */
size_t wpe_file_read(WPE_File* file, void* buffer, size_t size);

/** @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or WPE_RESULT_ERROR_IO (short write; logged).
 * @thread_safety See wpe_file_open() */
WPE_Result wpe_file_write(WPE_File* file, const void* data, size_t size);

/** Seeks to an absolute byte offset. @return WPE_RESULT_OK or WPE_RESULT_ERROR_IO. @thread_safety See
 * wpe_file_open() */
WPE_Result wpe_file_seek(WPE_File* file, uint64_t offset);

/** @return The current byte offset, or UINT64_MAX on error. @thread_safety See wpe_file_open() */
uint64_t wpe_file_tell(WPE_File* file);

/** @return The file size in bytes, or UINT64_MAX on error. @thread_safety See wpe_file_open() */
uint64_t wpe_file_size(WPE_File* file);

/**
 * Called for every regular file below a directory by wpe_directory_walk().
 *
 * @param relative_path Path relative to the walked directory, with '/' separators (borrowed for
 *                      the duration of the call).
 * @return false to stop the walk.
 */
typedef bool (*WPE_DirectoryWalkFn)(const char* relative_path, void* user_data);

/**
 * Recursively lists the regular files below a directory, in no particular order.
 *
 * @return WPE_RESULT_OK (also when the callback stopped the walk), WPE_RESULT_ERROR_NULL_ARG,
 *         WPE_RESULT_ERROR_NOT_FOUND (not a directory), WPE_RESULT_ERROR_CAPACITY (nesting deeper
 *         than 32 levels or a path longer than 1023 bytes; logged) or WPE_RESULT_ERROR_IO (logged).
 *
 * @thread_safety Any thread
 */
WPE_Result wpe_directory_walk(const char* directory, WPE_DirectoryWalkFn fn, void* user_data);

/** @return Whether `path` names an existing directory. @thread_safety Any thread */
bool wpe_directory_exists(const char* path);

/**
 * Creates a directory and any missing parents (succeeds if it already exists).
 *
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or WPE_RESULT_ERROR_IO (logged).
 *
 * @thread_safety Any thread
 */
WPE_Result wpe_directory_create(const char* path);

/**
 * Deletes a file or an empty directory.
 *
 * @return WPE_RESULT_OK (also if nothing existed), WPE_RESULT_ERROR_NULL_ARG or WPE_RESULT_ERROR_IO
 *         (for example a non-empty directory; logged).
 *
 * @thread_safety Any thread
 */
WPE_Result wpe_path_remove(const char* path);

/**
 * Renames (moves) a file or directory, replacing an existing file at `to`.
 *
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG or WPE_RESULT_ERROR_IO (logged).
 *
 * @thread_safety Any thread
 */
WPE_Result wpe_path_rename(const char* from, const char* to);

/**
 * Gets the absolute path of the running executable (UTF-8).
 *
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG, WPE_RESULT_ERROR_CAPACITY (buffer too small),
 *         WPE_RESULT_ERROR_OUT_OF_MEMORY or WPE_RESULT_ERROR_IO (logged).
 *
 * @thread_safety Any thread
 */
WPE_Result wpe_platform_executable_path(char* out_path, size_t capacity);

/** A program started by wpe_process_start(). */
typedef struct WPE_Process WPE_Process;

/**
 * Starts a program. It shares this process's standard input and output and runs on its own; it is
 * not stopped when this process ends.
 *
 * @param argv The program's path, then its arguments, then NULL (copied).
 * @param out_process Receives the owned handle; release it with wpe_process_destroy().
 * @return WPE_RESULT_OK; WPE_RESULT_ERROR_NULL_ARG; WPE_RESULT_ERROR_IO (it can't be started; logged).
 *
 * @thread_safety Any thread
 */
[[nodiscard]] WPE_Result wpe_process_start(const char* const* argv, WPE_Process** out_process);

/** Whether the program still runs. @thread_safety The thread that started it */
bool wpe_process_running(WPE_Process* process);

/** Ends the program if it still runs and frees the handle. NULL is a no-op. @thread_safety The thread that
 * started it */
void wpe_process_destroy(WPE_Process* process);

/**
 * Gets (creating it if needed) the per-user directory where an application may write its data:
 * `%APPDATA%\<org>\<app>\` on Windows, `~/.local/share/<org>/<app>/` on Linux. The path ends with a
 * separator. Names should hold only letters, digits and spaces.
 *
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG, WPE_RESULT_ERROR_CAPACITY (buffer too small) or
 *         WPE_RESULT_ERROR_IO (logged).
 *
 * @thread_safety Any thread
 */
WPE_Result wpe_platform_save_directory(const char* org, const char* app, char* out_path, size_t capacity);

/**
 * Like wpe_platform_save_directory(), but only finds the directory: it is never created, so reading saved
 * settings at startup leaves no trace for a game that never saved anything.
 *
 * @return WPE_RESULT_OK (the directory exists; the path ends with a separator), WPE_RESULT_ERROR_NOT_FOUND
 *         (not made yet, or no user directory), WPE_RESULT_ERROR_NULL_ARG or WPE_RESULT_ERROR_CAPACITY.
 *
 * @thread_safety Any thread
 */
WPE_Result wpe_platform_find_save_directory(const char* org, const char* app, char* out_path,
                                            size_t capacity);

/**
 * Shows a directory in the system's file manager (as a file:// URL; returns at once, the file manager runs on
 * its own).
 *
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG, WPE_RESULT_ERROR_NOT_FOUND (not a directory),
 *         WPE_RESULT_ERROR_CAPACITY (path too long) or WPE_RESULT_ERROR_IO (no program to show it; logged).
 *
 * @thread_safety Main thread
 */
WPE_Result wpe_platform_open_folder(const char* path);

/**
 * Programs built as GUI applications (the game runtime on Windows) have no console; when started
 * from a terminal, this attaches stdout/stderr to it so logs stay visible. Does nothing elsewhere
 * or when output is already redirected.
 *
 * @thread_safety Main thread, at startup
 */
void wpe_platform_attach_console(void);

/**
 * Shows a modal error message box (blocking until dismissed); logs instead when no display is
 * available. For fatal errors of interactive programs only (never in headless runs).
 *
 * @thread_safety Main thread only
 */
void wpe_platform_show_error(const char* title, const char* message);

/**
 * Marks a file as executable (POSIX: adds execute permission wherever read permission is granted;
 * Windows: nothing to do, executability follows the extension).
 *
 * @return WPE_RESULT_OK, WPE_RESULT_ERROR_NULL_ARG, WPE_RESULT_ERROR_NOT_FOUND or WPE_RESULT_ERROR_IO
 *         (logged).
 *
 * @thread_safety Any thread
 */
WPE_Result wpe_file_set_executable(const char* path);

#endif /* WPE_PLATFORM_PLATFORM_H */
