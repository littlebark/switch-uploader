#pragma once
#include <switch.h>
#include <stdio.h>

#define ALBUM_MAX 3000

/* One screenshot. src: 0 = SD card (path is a full sdmc:/ path),
   1 = console image directory (NAND, path relative to that file system). */
typedef struct {
    char name[128];
    char path[300];
    u64 size;
    u8 src;
} AlbumEntry;

extern AlbumEntry g_entries[ALBUM_MAX];
extern int g_entry_count;
extern int g_nand_ok;      /* console (NAND) album file system opened */
extern int g_nand_count;   /* entries that came from the console album */
extern char g_album_root[200]; /* SD album directory that was scanned */

void album_scan(void);

/* Sequential reader that works for both SD and console-album entries. */
typedef struct {
    int src;
    FILE *f;
    FsFile nf;
    u64 size;
    u64 off;
} AFile;

int afile_open(AFile *a, const AlbumEntry *e);
int afile_read(AFile *a, void *buf, size_t cap, size_t *got);
void afile_close(AFile *a);
