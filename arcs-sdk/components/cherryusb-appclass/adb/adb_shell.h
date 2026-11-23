#ifndef __ADB_SHELL_H__
#define __ADB_SHELL_H__

#include <stdint.h>
#include <stdbool.h>

void adb_shell_init(void);
int adb_shell_write_datas(const char *data, int size);
int adb_shell_write_binary(const uint8_t *data, int size);
void adb_shell_set_v2(bool enabled);
void adb_shell_set_exec(bool enabled);
int adb_printf(const char *format, ...);

#endif
