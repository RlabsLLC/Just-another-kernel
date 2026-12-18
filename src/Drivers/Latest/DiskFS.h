#ifndef DISK_FS_H
#define DISK_FS_H

#include <stdint.h>

void diskfs_init(void);
int diskfs_probe(void);
int diskfs_mount(void);
int diskfs_format(const char* confirmation);
int diskfs_sync(void);
void diskfs_print_info(void);

#endif