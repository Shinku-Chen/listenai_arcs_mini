#ifndef SERVICE_BRIGHTNESS_H
#define SERVICE_BRIGHTNESS_H

#include <stdbool.h>
#include <stdint.h>

void service_brightness_init(void);
void service_brightness_set(int brightness);
void service_brightness_set_temp(int brightness);
/* 息屏时关闭背光并休眠面板；退出后由调用方重新应用目标亮度。 */
int service_brightness_set_blanked(bool blanked);
int service_brightness_get(void);

#endif
