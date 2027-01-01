#pragma once
#include <stddef.h>

typedef struct {
    char base[192];      /* e.g. http://192.168.5.42:5178 */
    char log_path[160];  /* appended to base unless log_url is set */
    char pic_path[160];
    char log_url[352];   /* final URL of the activity-log endpoint */
    char pic_url[352];   /* final URL of the screenshot endpoint */
} Config;

extern Config g_cfg;

#define CONFIG_DIR  "sdmc:/switch/switch-uploader"
#define CONFIG_FILE CONFIG_DIR "/config.txt"

void config_load(void);
