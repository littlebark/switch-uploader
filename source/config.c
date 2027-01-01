#include "config.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <errno.h>

Config g_cfg;

#define DEFAULT_BASE     "http://192.168.5.42:5178"
#define DEFAULT_LOG_PATH "/api/nintendo/switch/upload"
#define DEFAULT_PIC_PATH "/api/nintendo/switch/uploadPic"

static const char default_file[] =
    "# Switch Uploader configuration\n"
    "# Edit this file on a PC (FTP or MTP), then relaunch the app on the Switch.\n"
    "#\n"
    "# base      : host and port of your PC service (http:// only)\n"
    "# log_path  : POST path for the Activity Log (export.json), appended to base\n"
    "# pic_path  : POST path for screenshots, appended to base\n"
    "# log_url / pic_url : optional full URLs; if set they override base+path\n"
    "base=" DEFAULT_BASE "\n"
    "log_path=" DEFAULT_LOG_PATH "\n"
    "pic_path=" DEFAULT_PIC_PATH "\n";

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = '\0';
    char *p = s;
    while (*p == ' ' || *p == '\t')
        p++;
    if (p != s)
        memmove(s, p, strlen(p) + 1);
}

static void join_url(char *out, size_t n, const char *base, const char *path)
{
    if (path[0] == '/') {
        size_t bl = strlen(base);
        while (bl > 0 && base[bl - 1] == '/')
            bl--;
        snprintf(out, n, "%.*s%s", (int)bl, base, path);
    } else {
        snprintf(out, n, "%s/%s", base, path);
    }
}

static void write_default_file(void)
{
    mkdir("sdmc:/switch", 0777);
    mkdir(CONFIG_DIR, 0777);
    FILE *f = fopen(CONFIG_FILE, "wb");
    if (!f)
        return;
    fwrite(default_file, 1, sizeof default_file - 1, f);
    fclose(f);
}

void config_load(void)
{
    snprintf(g_cfg.base, sizeof g_cfg.base, "%s", DEFAULT_BASE);
    snprintf(g_cfg.log_path, sizeof g_cfg.log_path, "%s", DEFAULT_LOG_PATH);
    snprintf(g_cfg.pic_path, sizeof g_cfg.pic_path, "%s", DEFAULT_PIC_PATH);

    char ov_log[352] = "";
    char ov_pic[352] = "";

    FILE *f = fopen(CONFIG_FILE, "rb");
    if (!f) {
        write_default_file();
    } else {
        char line[600];
        int lines = 0;
        while (fgets(line, sizeof line, f) && lines++ < 64) {
            trim(line);
            if (line[0] == '#' || line[0] == '\0')
                continue;
            char *eq = strchr(line, '=');
            if (!eq)
                continue;
            *eq = '\0';
            char *key = line;
            char *val = eq + 1;
            trim(key);
            trim(val);
            if (strcmp(key, "base") == 0)
                snprintf(g_cfg.base, sizeof g_cfg.base, "%.*s", (int)sizeof g_cfg.base - 1, val);
            else if (strcmp(key, "log_path") == 0)
                snprintf(g_cfg.log_path, sizeof g_cfg.log_path, "%.*s", (int)sizeof g_cfg.log_path - 1, val);
            else if (strcmp(key, "pic_path") == 0)
                snprintf(g_cfg.pic_path, sizeof g_cfg.pic_path, "%.*s", (int)sizeof g_cfg.pic_path - 1, val);
            else if (strcmp(key, "log_url") == 0)
                snprintf(ov_log, sizeof ov_log, "%.*s", (int)sizeof ov_log - 1, val);
            else if (strcmp(key, "pic_url") == 0)
                snprintf(ov_pic, sizeof ov_pic, "%.*s", (int)sizeof ov_pic - 1, val);
        }
        fclose(f);
    }

    if (ov_log[0])
        snprintf(g_cfg.log_url, sizeof g_cfg.log_url, "%s", ov_log);
    else
        join_url(g_cfg.log_url, sizeof g_cfg.log_url, g_cfg.base, g_cfg.log_path);

    if (ov_pic[0])
        snprintf(g_cfg.pic_url, sizeof g_cfg.pic_url, "%s", ov_pic);
    else
        join_url(g_cfg.pic_url, sizeof g_cfg.pic_url, g_cfg.base, g_cfg.pic_path);
}
