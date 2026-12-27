#include <stddef.h>

#include "io.h"
#include "ramfs.h"

#define RAMFS_MAX_FILES 32
#define RAMFS_NAME_MAX  32
#define RAMFS_DATA_MAX  1024

typedef struct RamFile {
    int used;
    char name[RAMFS_NAME_MAX];
    char data[RAMFS_DATA_MAX];
    uint64_t size;
} RamFile;

static RamFile files[RAMFS_MAX_FILES];

static void fs_copy(char *dst, const char *src, uint64_t max_len) {
    uint64_t i = 0;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    while (src[i] && i < max_len - 1) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static uint64_t fs_strlen(const char *s) {
    uint64_t n = 0;
    if (!s) {
        return 0;
    }
    while (s[n]) {
        n++;
    }
    return n;
}

static int fs_find(const char *name) {
    if (!name || !name[0]) {
        return -1;
    }
    for (int i = 0; i < RAMFS_MAX_FILES; i++) {
        if (files[i].used && orbis_str_eq(files[i].name, name)) {
            return i;
        }
    }
    return -1;
}

void orbis_fs_init(void) {
    for (int i = 0; i < RAMFS_MAX_FILES; i++) {
        files[i].used = 0;
        files[i].name[0] = '\0';
        files[i].data[0] = '\0';
        files[i].size = 0;
    }
    orbis_fs_write("readme.txt", "Welcome to Orbis OS!\nTry: ls, touch notes.txt, write notes.txt hello, cat notes.txt");
}

int orbis_fs_exists(const char *name) {
    return fs_find(name) >= 0;
}

int orbis_fs_touch(const char *name) {
    if (!name || !name[0]) {
        return 0;
    }
    if (fs_find(name) >= 0) {
        return 1;
    }
    for (int i = 0; i < RAMFS_MAX_FILES; i++) {
        if (!files[i].used) {
            files[i].used = 1;
            fs_copy(files[i].name, name, RAMFS_NAME_MAX);
            files[i].data[0] = '\0';
            files[i].size = 0;
            return 1;
        }
    }
    return 0;
}

int orbis_fs_write(const char *name, const char *content) {
    if (!name || !name[0]) {
        return 0;
    }
    int idx = fs_find(name);
    if (idx < 0) {
        if (!orbis_fs_touch(name)) {
            return 0;
        }
        idx = fs_find(name);
    }
    fs_copy(files[idx].data, content, RAMFS_DATA_MAX);
    files[idx].size = fs_strlen(files[idx].data);
    return 1;
}

const char *orbis_fs_read(const char *name) {
    int idx = fs_find(name);
    if (idx < 0) {
        return "";
    }
    return files[idx].data;
}

int orbis_fs_remove(const char *name) {
    int idx = fs_find(name);
    if (idx < 0) {
        return 0;
    }
    files[idx].used = 0;
    files[idx].name[0] = '\0';
    files[idx].data[0] = '\0';
    files[idx].size = 0;
    return 1;
}

uint64_t orbis_fs_count(void) {
    uint64_t n = 0;
    for (int i = 0; i < RAMFS_MAX_FILES; i++) {
        if (files[i].used) {
            n++;
        }
    }
    return n;
}

const char *orbis_fs_name_at(uint64_t idx) {
    uint64_t seen = 0;
    for (int i = 0; i < RAMFS_MAX_FILES; i++) {
        if (files[i].used) {
            if (seen == idx) {
                return files[i].name;
            }
            seen++;
        }
    }
    return "";
}

uint64_t orbis_fs_size_at(uint64_t idx) {
    uint64_t seen = 0;
    for (int i = 0; i < RAMFS_MAX_FILES; i++) {
        if (files[i].used) {
            if (seen == idx) {
                return files[i].size;
            }
            seen++;
        }
    }
    return 0;
}
