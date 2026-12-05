/**
 ****************************************************************************************************
 * @file        lvgl_demo.h
 * @brief       LVGL V8 显示与触摸移植层头文件
 ****************************************************************************************************
 */

#ifndef __LVGL_DEMO_H
#define __LVGL_DEMO_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 函数声明 */
void        lvgl_demo(void);                                                    /* 初始化 LVGL 并进入手环 UI 主循环 */
lv_disp_t  *lv_port_disp_init(void);                                            /* 初始化并注册显示设备 */
lv_indev_t *lv_port_indev_init(void);                                           /* 初始化并注册输入设备 */
void        touchpad_read(lv_indev_drv_t *indev_drv, lv_indev_data_t *data);    /* 触摸屏读取回调 */

#ifdef __cplusplus
}
#endif

#endif
