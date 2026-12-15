/*
 * wpe_export: turns a project directory into a standalone game executable.
 *
 *   wpe_export <project-dir> <output-executable> [--runtime <wpe_runtime>] [--level N]
 *
 * The output is the runtime with the project's files packed into an archive appended to it (see
 * engine/export.h). By default the runtime next to this tool is used, so the game runs on the platform the
 * tool was built for: the summary names it, and a name whose ".exe" doesn't match it gets a warning.
 */
#define WPE_LOG_MODULE "wpe_export"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/core.h"
#include "engine/export.h"
#include "platform/platform.h"

#define OS_PATH_MAX 4096

static int usage(void) {
    fprintf(stderr,
            "usage: wpe_export <project-dir> <output-executable> [--runtime <wpe_runtime>] [--level N]\n");
    return EXIT_FAILURE;
}

/* The platform an executable is for, from its first bytes ("" if neither). */
static const char* platform_of(const char* path) {
    unsigned char magic[4] = {0};
    WPE_File* file = NULL;
    if (wpe_file_open(path, false, &file) != WPE_RESULT_OK) return "";
    const size_t got = wpe_file_read(file, magic, sizeof magic);
    (void)wpe_file_close(file);
    if (got >= 2 && magic[0] == 'M' && magic[1] == 'Z') return "Windows";
    if (got == 4 && magic[0] == 0x7f && magic[1] == 'E' && magic[2] == 'L' && magic[3] == 'F') return "Linux";
    return "";
}

static bool ends_with_exe(const char* path) {
    const size_t n = strlen(path);
    if (n < 4) return false;
    const char* tail = path + n - 4;
    return tail[0] == '.' && (tail[1] | 0x20) == 'e' && (tail[2] | 0x20) == 'x' && (tail[3] | 0x20) == 'e';
}

/* The runtime installed next to this tool. */
static bool default_runtime(char* out, size_t capacity) {
    if (wpe_platform_executable_path(out, capacity) != WPE_RESULT_OK) return false;
    char* slash = strrchr(out, '/');
    char* backslash = strrchr(out, '\\');
    if (backslash && (!slash || backslash > slash)) slash = backslash;
    const size_t directory = slash ? (size_t)(slash - out) + 1 : 0;
    return snprintf(out + directory, capacity - directory, "wpe_runtime%s", WPE_EXE_SUFFIX) <
           (int)(capacity - directory);
}

int main(int argc, char** argv) {
    if (argc < 3) return usage();
    WPE_ExportDesc desc = {.project_dir = argv[1], .output_path = argv[2]};
    for (int i = 3; i < argc; ++i) {
        if (i + 1 < argc && strcmp(argv[i], "--runtime") == 0) {
            desc.runtime_path = argv[++i];
        } else if (i + 1 < argc && strcmp(argv[i], "--level") == 0) {
            char* end = NULL;
            const long level = strtol(argv[++i], &end, 10);
            desc.compression_level = *end == '\0' && level >= 1 && level <= 19 ? (int)level : 0;
            if (desc.compression_level == 0) {
                fprintf(stderr, "--level must be 1..19\n");
                return EXIT_FAILURE;
            }
        } else {
            return usage();
        }
    }
    static char runtime[OS_PATH_MAX];
    if (!desc.runtime_path) {
        if (!default_runtime(runtime, sizeof runtime)) {
            fprintf(stderr, "cannot locate wpe_runtime; give it with --runtime\n");
            return EXIT_FAILURE;
        }
        desc.runtime_path = runtime;
    }
    WPE_ExportStats stats;
    const WPE_Result result = wpe_export_game(&desc, &stats);
    if (result != WPE_RESULT_OK) {
        fprintf(stderr, "export failed: %s\n", wpe_result_to_string(result));
        return EXIT_FAILURE;
    }
    const char* platform = platform_of(desc.runtime_path);
    printf("exported %s%s%s: %u files (%llu bytes of assets), %llu bytes in total\n", desc.output_path,
           platform[0] ? ", a game for " : "", platform, stats.files, (unsigned long long)stats.asset_bytes,
           (unsigned long long)stats.output_bytes);
    if (strcmp(platform, "Linux") == 0 && ends_with_exe(desc.output_path))
        fprintf(stderr,
                "warning: %s is a Linux program despite its .exe name: it won't run on Windows "
                "(export there, or give a Windows wpe_runtime.exe with --runtime)\n",
                desc.output_path);
    if (strcmp(platform, "Windows") == 0 && !ends_with_exe(desc.output_path))
        fprintf(stderr, "warning: %s is a Windows program: name it .exe so Windows runs it\n",
                desc.output_path);
    return EXIT_SUCCESS;
}
