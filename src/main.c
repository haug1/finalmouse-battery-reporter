#include <errno.h>
#include <hidapi/hidapi.h>
#include <limits.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static const int BATTERY_POLL_INTERVAL_MS = 60000;
static const int RECONNECT_DELAY_SECONDS = 10;
static const int MAX_UNANSWERED_POLLS = 3;
static const int BATTERY_REPLY_TIMEOUT_MS = 1000;

// Relative path under $HOME when FMBR_OUTPUT_FILE is unset.
static const char* BATTERY_OUTPUT_FILEPATH_DEFAULT = ".cache/finalmouse/battery";

static volatile sig_atomic_t keep_running = 1;

typedef enum {
    OUTPUT_FORMAT_TEXT,
    OUTPUT_FORMAT_JSON,
    OUTPUT_FORMAT_RAW,
} output_format_t;

typedef struct {
    const char* unicode_icon;
    const char* icon_name;
    const char* color;
    const char* color_name;
    const char* level;
} battery_output_style_t;

const char* resolved_output_filepath() {
    const char* override = getenv("FMBR_OUTPUT_FILE");
    if (override && override[0] != '\0') {
        return override;
    }

    static char resolved[PATH_MAX];
    const char* home = getenv("HOME");
    if (home && home[0] != '\0') {
        snprintf(resolved, sizeof(resolved), "%s/%s", home, BATTERY_OUTPUT_FILEPATH_DEFAULT);
    } else {
        snprintf(resolved, sizeof(resolved), "/tmp/finalmouse-battery");
    }
    return resolved;
}

static void clear_battery_cache(void) {
    char path[PATH_MAX];
    struct stat st;
    // Preserve symlinks to the cache and special output files such as FIFOs.
    if (!realpath(resolved_output_filepath(), path) || stat(path, &st) < 0) {
        if (errno != ENOENT) {
            perror("Unable to locate battery cache");
        }
        return;
    }
    if (S_ISREG(st.st_mode) && unlink(path) < 0 && errno != ENOENT) {
        perror("Unable to clear battery cache");
    }
}

int ensure_parent_dir_exists(const char* filepath) {
    char path[PATH_MAX];
    size_t len = strlen(filepath);
    if (len == 0 || len >= sizeof(path)) {
        return -1;
    }

    snprintf(path, sizeof(path), "%s", filepath);
    char* last_slash = strrchr(path, '/');
    if (!last_slash) {
        return 0;
    }
    *last_slash = '\0';

    for (char* p = path + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(path, 0755) != 0 && errno != EEXIST) {
                return -1;
            }
            *p = '/';
        }
    }

    if (mkdir(path, 0755) != 0 && errno != EEXIST) {
        return -1;
    }

    return 0;
}

void handle_signal(int signum) {
    (void)signum;
    keep_running = 0;
}

output_format_t resolved_output_format() {
    const char* format = getenv("FMBR_OUTPUT_FORMAT");
    if (format && strcmp(format, "text") == 0) {
        return OUTPUT_FORMAT_TEXT;
    }
    if (format && strcmp(format, "raw") == 0) {
        return OUTPUT_FORMAT_RAW;
    }

    return OUTPUT_FORMAT_JSON;
}

int voltage_to_percent(int millivolts) {
    float voltage = millivolts / 1000.0f;
    float voltage_map[] = {3.0, 3.62, 3.66, 3.74, 3.88, 4.17, 4.38};
    float percent_map[] = {0.2f, 5, 10, 25, 50, 75, 100};
    int length = sizeof(percent_map) / sizeof(float);

    if (voltage > 4.38) return 100;
    if (voltage < 3.0) return 0;

    for (int i = 0; i < length - 1; i++) {
        if (voltage >= voltage_map[i] && voltage <= voltage_map[i + 1]) {
            float progress = (voltage - voltage_map[i]) / (voltage_map[i + 1] - voltage_map[i]);
            float percent = percent_map[i] + (percent_map[i + 1] - percent_map[i]) * progress;
            return (int)(percent + 0.5f);
        }
    }

    return 100;
}

battery_output_style_t battery_percent_to_style(int percent) {
    if (percent <= 5) {
        return (battery_output_style_t){
            .unicode_icon = "",
            .icon_name = "battery",
            .color = "#ff3b30",
            .color_name = "error",
            .level = "critical",
        };
    } else if (percent <= 30) {
        return (battery_output_style_t){
            .unicode_icon = "",
            .icon_name = "battery-1",
            .color = "#ff9500",
            .color_name = "secondary",
            .level = "low",
        };
    } else if (percent <= 60) {
        return (battery_output_style_t){
            .unicode_icon = "",
            .icon_name = "battery-2",
            .color = "#ffd60a",
            .color_name = "none",
            .level = "medium",
        };
    } else if (percent <= 80) {
        return (battery_output_style_t){
            .unicode_icon = "",
            .icon_name = "battery-3",
            .color = "#32d74b",
            .color_name = "none",
            .level = "high",
        };
    } else {
        return (battery_output_style_t){
            .unicode_icon = "",
            .icon_name = "battery-4",
            .color = "#30d158",
            .color_name = "none",
            .level = "full",
        };
    }
}

void battery_percent_to_output_text(int percent, char* buffer, size_t buffer_size) {
    battery_output_style_t style = battery_percent_to_style(percent);
    snprintf(buffer, buffer_size, "%d%% %s\n\n%s", percent, style.unicode_icon, style.level);
}

void battery_percent_to_output_json(
    int percent,
    char* buffer,
    size_t buffer_size,
    int use_icon_names,
    int use_color_names
) {
    battery_output_style_t style = battery_percent_to_style(percent);
    snprintf(
        buffer,
        buffer_size,
        "{\"text\":\"%d%%\",\"color\":\"%s\",\"icon\":\"%s\"}\n",
        percent,
        use_color_names ? style.color_name : style.color,
        use_icon_names ? style.icon_name : style.unicode_icon
    );
}

void battery_percent_to_output_raw(int percent, char* buffer, size_t buffer_size) {
    snprintf(buffer, buffer_size, "%d\n", percent);
}

int write_battery_percent_to_file(int percent) {
    const char* output_path = resolved_output_filepath();
    const char* icon_mode = getenv("FMBR_ICON_FORMAT");
    const char* color_mode = getenv("FMBR_COLOR_FORMAT");
    int use_icon_names = !icon_mode || strcmp(icon_mode, "unicode") != 0;
    int use_color_names = color_mode && strcmp(color_mode, "name") == 0;

    if (ensure_parent_dir_exists(output_path) != 0) {
        fprintf(stderr, "Failed to ensure output directory for %s\n", output_path);
        return -1;
    }

    FILE* fp = fopen(output_path, "w");
    if (!fp) {
        perror("Failed to open file for writing");
        return -1;
    }

    char output[160];
    output_format_t format = resolved_output_format();
    if (format == OUTPUT_FORMAT_JSON) {
        battery_percent_to_output_json(percent, output, sizeof(output), use_icon_names, use_color_names);
    } else if (format == OUTPUT_FORMAT_RAW) {
        battery_percent_to_output_raw(percent, output, sizeof(output));
    } else {
        battery_percent_to_output_text(percent, output, sizeof(output));
    }

    if (fprintf(fp, "%s", output) < 0) {
        perror("Failed to write to file");
        fclose(fp);
        return -1;
    }

    fclose(fp);
    return 0;
}

static uint64_t current_millis(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static void report_battery(hid_device* handle) {
    // ULX report ID 4 with a read-all-settings request, including battery voltage.
    static const unsigned char request_all_settings[64] = {0x04, 0x02, 0xe0};
    uint64_t next_poll = 0;
    uint64_t reply_deadline = 0;
    int unanswered_polls = 0;
    unsigned char buf[65];

    while (keep_running) {
        uint64_t now = current_millis();
        if (unanswered_polls >= MAX_UNANSWERED_POLLS && now >= reply_deadline) {
            clear_battery_cache();
            unanswered_polls = 0;
        }
        if (now >= next_poll) {
            int sent = hid_write(handle, request_all_settings, sizeof(request_all_settings));
            if (sent != (int)sizeof(request_all_settings)) {
                fprintf(stderr, "Unable to request battery status: %ls\n", hid_error(handle));
                return;
            }
            next_poll = now + BATTERY_POLL_INTERVAL_MS;
            reply_deadline = now + BATTERY_REPLY_TIMEOUT_MS;
            unanswered_polls++;
        }

        int res = hid_read_timeout(handle, buf, sizeof(buf), 500);
        if (res < 0) {
            if (keep_running) {
                fprintf(stderr, "Unable to read receiver: %ls\n", hid_error(handle));
            }
            return;
        }
        // VBAT input report: report ID, body length, command, payload length, millivolts (LE).
        if (res < 6 || buf[0] != 5 || buf[1] != 4 || buf[2] != 5 || buf[3] != 2) {
            continue;
        }

        int mv = (buf[5] << 8) | buf[4];
        if (mv == 0 || mv == UINT16_MAX) {
            clear_battery_cache();
            continue;
        }
        unanswered_polls = 0;
        write_battery_percent_to_file(voltage_to_percent(mv));
    }
}

int main(void) {
    clear_battery_cache();
    if (hid_init()) {
        return 1;
    }

    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);
    signal(SIGHUP, handle_signal);

    while (keep_running) {
        hid_device* handle = hid_open(0x361d, 0x0100, NULL);
        if (!handle) {
            fprintf(stderr, "Unable to open receiver, retrying in %d seconds\n", RECONNECT_DELAY_SECONDS);
            sleep(RECONNECT_DELAY_SECONDS);
            continue;
        }

        fprintf(stderr, "Listening for battery status reports\n");
        report_battery(handle);
        hid_close(handle);
        clear_battery_cache();
    }

    hid_exit();
    return 0;
}
