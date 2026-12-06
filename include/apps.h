/*
 * HorizonOS v1.0 "Aurora"
 * include/apps.h — Встроенные GUI-приложения и управление питанием
 */

#ifndef HORIZON_APPS_H
#define HORIZON_APPS_H

#include "types.h"

/* Запуск 5 встроенных графических приложений */
void app_terminal_launch(void);
void app_explorer_launch(void);
void app_notepad_launch(const char *initial_path);
void app_calc_launch(void);
void app_sysmon_launch(void);

/* Аппаратная перезагрузка и выключение (QEMU / VirtualBox / Bochs / 8042) */
void system_reboot(void);
void system_shutdown(void);

#endif /* HORIZON_APPS_H */
