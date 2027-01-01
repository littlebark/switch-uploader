#include "album.h"
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <dirent.h>
#include <sys/stat.h>
#include <errno.h>

AlbumEntry g_entries[ALBUM_MAX];
int g_entry_count = 0;
int g_nand_ok = 0;
int g_nand_count = 0;
char g_album_root[200] = "sdmc:/Nintendo/Album";

static FsFileSystem g_nand_fs;
static Mutex g_io_mtx;
static int g_io_mtx_init = 0;

static void io_lock(void)
{
    if (!g_io_mtx_init) {
        mutexInit(&g_io_mtx);
        g_io_mtx_init = 1;
    }
    mutexLock(&g_io_mtx);
}

static void io_unlock(void)
{
    mutexUnlock(&g_io_mtx);
}

static int has_jpg_ext(const char *name)
{
    const char *d = strrchr(name, '.');
    if (!d)
        return 0;
    return strcasecmp(d, ".jpg") == 0 || strcasecmp(d, ".jpeg") == 0;
}

static void add_entry(const char *name, const char *path, u64 size, u8 src)
{
    if (g_entry_count >= ALBUM_MAX)
        return;
    AlbumEntry *e = &g_entries[g_entry_count++];
    snprintf(e->name, sizeof e->name, "%.*s", (int)sizeof e->name - 1, name);
    snprintf(e->path, sizeof e->path, "%.*s", (int)sizeof e->path - 1, path);
    e->size = size;
    e->src = src;
}

static void walk_sd(const char *dir, int depth)
{
    if (depth > 6 || g_entry_count >= ALBUM_MAX)
        return;
    DIR *d = opendir(dir);
    if (!d)
        return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && g_entry_count < ALBUM_MAX) {
        if (de->d_name[0] == '.')
            continue;
        char full[512];
        snprintf(full, sizeof full, "%s/%s", dir, de->d_name);
        struct stat st;
        if (stat(full, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode))
            walk_sd(full, depth + 1);
        else if (S_ISREG(st.st_mode) && has_jpg_ext(de->d_name))
            add_entry(de->d_name, full, (u64)st.st_size, 0);
    }
    closedir(d);
}

static void walk_nand(const char *dir, int depth)
{
    if (depth > 8 || g_entry_count >= ALBUM_MAX)
        return;
    FsDir fd;
    if (R_FAILED(fsFsOpenDirectory(&g_nand_fs, dir, FsOpenMode_Read, &fd)))
        return;
    for (int n = 0; n < 4000 && g_entry_count < ALBUM_MAX; n++) {
        s64 cnt = 0;
        FsDirectoryEntry ent;
        if (R_FAILED(fsDirRead(&fd, &cnt, 1, &ent)) || cnt == 0)
            break;
        if (ent.name[0] == '.')
            continue;
        char full[512];
        if (dir[0] == '/' && dir[1] == '\0')
            snprintf(full, sizeof full, "/%.200s", ent.name);
        else
            snprintf(full, sizeof full, "%.380s/%.100s", dir, ent.name);
        if (ent.type == FsDirEntryType_Dir) {
            walk_nand(full, depth + 1);
        } else if (ent.type == FsDirEntryType_File && has_jpg_ext(ent.name)) {
            int before = g_entry_count;
            add_entry(ent.name, full, (u64)ent.file_size, 1);
            if (g_entry_count > before)
                g_nand_count++;
        }
    }
    fsDirClose(&fd);
}

static void trim_line(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '/'))
        s[--n] = '\0';
}

static int cmp_desc(const void *a, const void *b)
{
    const AlbumEntry *ea = (const AlbumEntry *)a;
    const AlbumEntry *eb = (const AlbumEntry *)b;
    int c = strcmp(eb->name, ea->name); /* newest (largest name) first */
    if (c != 0)
        return c;
    return (int)ea->src - (int)eb->src;
}

void album_scan(void)
{
    g_entry_count = 0;
    g_nand_count = 0;
    g_nand_ok = 0;

    /* Work out which album to read: the virtual system (emuMMC) one.
       emuMMC stores its "Nintendo" folder at nintendo_path (emuMMC/SD00/Nintendo),
       so its SD album is <nintendo_path>/Album. The root sdmc:/Nintendo/Album
       belongs to the stock system and is only used when emuMMC is not set up. */
    char nintendo_path[160] = "";
    int emummc_enabled = 0;
    FILE *f = fopen("sdmc:/emuMMC/emummc.ini", "rb");
    if (f) {
        char line[256];
        while (fgets(line, sizeof line, f)) {
            char *s = line;
            while (*s == ' ' || *s == '\t')
                s++;
            char *eq = strchr(s, '=');
            if (!eq)
                continue;
            *eq = '\0';
            char *key = s;
            char *val = eq + 1;
            trim_line(key);
            trim_line(val);
            if (strcmp(key, "enabled") == 0)
                emummc_enabled = atoi(val);
            else if (strcmp(key, "nintendo_path") == 0) {
                while (*val == '/')
                    val++;
                snprintf(nintendo_path, sizeof nintendo_path, "%s", val);
            }
        }
        fclose(f);
    }

    if (emummc_enabled && nintendo_path[0])
        snprintf(g_album_root, sizeof g_album_root, "sdmc:/%s/Album", nintendo_path);
    else
        snprintf(g_album_root, sizeof g_album_root, "sdmc:/Nintendo/Album");

    struct stat st;
    if (stat(g_album_root, &st) != 0 || !S_ISDIR(st.st_mode))
        snprintf(g_album_root, sizeof g_album_root, "sdmc:/Nintendo/Album");

    walk_sd(g_album_root, 0);

    /* Try to open the console (NAND) album of the running system. This is the
       emuMMC album when running under the virtual system. Permission is not
       guaranteed for a homebrew NRO; failure is reported in the UI. */
    if (R_SUCCEEDED(fsOpenImageDirectoryFileSystem(&g_nand_fs, FsImageDirectoryId_Nand))) {
        FsDir probe;
        if (R_SUCCEEDED(fsFsOpenDirectory(&g_nand_fs, "/", FsOpenMode_Read, &probe))) {
            fsDirClose(&probe);
            g_nand_ok = 1;
            walk_nand("/", 0);
        } else {
            fsFsClose(&g_nand_fs);
        }
    }

    qsort(g_entries, (size_t)g_entry_count, sizeof(AlbumEntry), cmp_desc);
}

int afile_open(AFile *a, const AlbumEntry *e)
{
    memset(a, 0, sizeof *a);
    a->src = e->src;
    a->size = e->size;
    if (e->src == 0) {
        a->f = fopen(e->path, "rb");
        return a->f ? 0 : -1;
    }
    if (!g_nand_ok)
        return -1;
    io_lock();
    Result rc = fsFsOpenFile(&g_nand_fs, e->path, FsOpenMode_Read, &a->nf);
    if (R_SUCCEEDED(rc)) {
        s64 sz = 0;
        if (R_SUCCEEDED(fsFileGetSize(&a->nf, &sz)))
            a->size = (u64)sz;
    }
    io_unlock();
    return R_SUCCEEDED(rc) ? 0 : -1;
}

int afile_read(AFile *a, void *buf, size_t cap, size_t *got)
{
    *got = 0;
    if (a->src == 0) {
        io_lock();
        size_t n = fread(buf, 1, cap, a->f);
        int err = ferror(a->f);
        io_unlock();
        if (err)
            return -1;
        *got = n;
        return 0;
    }
    io_lock();
    u64 n = 0;
    Result rc = fsFileRead(&a->nf, (s64)a->off, buf, cap, 0, &n);
    io_unlock();
    if (R_FAILED(rc))
        return -1;
    a->off += n;
    *got = (size_t)n;
    return 0;
}

void afile_close(AFile *a)
{
    if (a->src == 0) {
        if (a->f) {
            io_lock();
            fclose(a->f);
            io_unlock();
            a->f = NULL;
        }
    } else {
        if (g_nand_ok) {
            io_lock();
            fsFileClose(&a->nf);
            io_unlock();
        }
    }
}
