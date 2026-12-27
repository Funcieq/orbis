#ifndef ORBIS_RAMFS_H
#define ORBIS_RAMFS_H

#include <stdint.h>

void orbis_fs_init(void);
int orbis_fs_exists(const char *name);
int orbis_fs_touch(const char *name);
int orbis_fs_write(const char *name, const char *content);
const char *orbis_fs_read(const char *name);
int orbis_fs_remove(const char *name);
uint64_t orbis_fs_count(void);
const char *orbis_fs_name_at(uint64_t idx);
uint64_t orbis_fs_size_at(uint64_t idx);

#endif /* ORBIS_RAMFS_H */
