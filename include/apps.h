/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * include/apps.h — GUI-приложения, Boot Splash, WinRE Recovery и питание
 */

#ifndef HORIZON_APPS_H
#define HORIZON_APPS_H

#include "types.h"

/* Системные этапы загрузки и среда восстановления */
void boot_splash_draw_progress(const char *stage_text, uint32_t percent);
void boot_splash_finish(void);
bool recovery_run(bool forced_by_cmdline);

/* Запуск 10+ встроенных приложений */
void app_browser_launch(const char *initial_url);
void app_store_launch(void);
void app_explorer_launch(void);
void app_terminal_launch(void);
void app_settings_launch(void);
void app_taskmgr_launch(void);
void app_notepad_launch(const char *initial_path);
void app_paint_launch(void);
void app_calc_launch(void);
void app_minesweeper_launch(void);
void app_media_launch(void);

/* Запуск .hpkg-модулей/утилит по пути VFS */
void app_run_hpkg(const char *path);

/* Управление питанием и перезагрузкой в Recovery */
void system_reboot(void);
void system_reboot_to_recovery(void);
void system_shutdown(void);

#endif /* HORIZON_APPS_H */
