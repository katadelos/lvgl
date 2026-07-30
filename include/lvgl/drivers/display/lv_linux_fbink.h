/**
 * @file lv_linux_fbink.h
 *
 * LVGL display driver backed by FBInk.
 */

#ifndef LV_LINUX_FBINK_H
#define LV_LINUX_FBINK_H

#ifdef __cplusplus
extern "C" {
#endif

#include "../../display/lv_display.h"

#if LV_USE_LINUX_FBINK

/**
 * Open FBInk's framebuffer, discover the panel geometry, and create an RGB888
 * partial-render display. FBInk selects the target framebuffer automatically.
 */
lv_display_t * lv_linux_fbink_create(void);

/** Set the FBInk waveform mode used for subsequent display flushes. 0 enables adaptive selection. */
void lv_linux_fbink_set_waveform(lv_display_t * disp, uint8_t waveform);

#endif /* LV_USE_LINUX_FBINK */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* LV_LINUX_FBINK_H */
