// SPDX-License-Identifier: GPL-2.0
/* ares bringup: minimal stubs for OPlus project/eng-version symbols
 * referenced by MTK charger/battery/thermal modules. */
#include <linux/export.h>
#include <linux/kernel.h>
#include <linux/module.h>

unsigned int get_eng_version(void) { return 0; }
EXPORT_SYMBOL(get_eng_version);

unsigned int get_project(void) { return 0; }
EXPORT_SYMBOL(get_project);


unsigned int is_project(int project) { return 0; }
EXPORT_SYMBOL(is_project);

unsigned int get_PCB_Version(void) { return 0; }
EXPORT_SYMBOL(get_PCB_Version);

MODULE_LICENSE("GPL");
