/**
 * @file lv_linux_fbink.c
 *
 * FBInk-backed eInk display driver.
 */

#include "../../../lvgl_public.h"

#if LV_USE_LINUX_FBINK

#include <fbink.h>

#include "../../../display/lv_display_private.h"

typedef struct {
    int fbfd;
    FBInkConfig cfg;
    FBInkRect pending_refresh;
    bool has_pending_refresh;
    bool pending_is_binary;
    uint8_t waveform;
    uint8_t * draw_buf;
} lv_linux_fbink_t;

static uint8_t select_waveform(lv_display_t * disp, const lv_linux_fbink_t * dsc)
{
    if(dsc->waveform != WFM_AUTO) return dsc->waveform;

    const uint64_t damaged = (uint64_t)dsc->pending_refresh.width * dsc->pending_refresh.height;
    const uint64_t screen = (uint64_t)lv_display_get_horizontal_resolution(disp) *
                            lv_display_get_vertical_resolution(disp);

    /* DU is ideal for tiny, strictly bilevel feedback such as a cursor or a
     * button outline.  Use GC16_FAST for normal controls and retain GC16's
     * fidelity for page-sized redraws. */
    if(dsc->pending_is_binary && damaged * 100U <= screen * 3U) return WFM_DU;
    if(damaged * 100U <= screen * 45U) return WFM_GC16_FAST;
    return WFM_GC16;
}

static void del_event_cb(lv_event_t * e)
{
    lv_display_t * disp = lv_event_get_target(e);
    lv_linux_fbink_t * dsc = lv_display_get_driver_data(disp);
    if(dsc == NULL) return;

    if(dsc->fbfd >= 0) fbink_close(dsc->fbfd);
    lv_free(dsc->draw_buf);
    lv_free(dsc);
    lv_display_set_driver_data(disp, NULL);
}

static void flush_cb(lv_display_t * disp, const lv_area_t * area, uint8_t * color_p)
{
    lv_linux_fbink_t * dsc = lv_display_get_driver_data(disp);
    const int32_t width = lv_area_get_width(area);
    const int32_t height = lv_area_get_height(area);
    const size_t length = (size_t)width * (size_t)height;
    bool area_is_binary = true;

    for(size_t i = 0; i < length; i++) {
        if(color_p[i] != 0U && color_p[i] != 255U) {
            area_is_binary = false;
            break;
        }
    }

    if(fbink_print_raw_data(dsc->fbfd, color_p, width, height, length,
                            (short int)area->x1, (short int)area->y1, &dsc->cfg) < 0) {
        LV_LOG_ERROR("FBInk failed to flush the area");
    }
    else if(!dsc->has_pending_refresh) {
        dsc->pending_refresh.left = (unsigned short)area->x1;
        dsc->pending_refresh.top = (unsigned short)area->y1;
        dsc->pending_refresh.width = (unsigned short)width;
        dsc->pending_refresh.height = (unsigned short)height;
        dsc->pending_is_binary = area_is_binary;
        dsc->has_pending_refresh = true;
    }
    else {
        dsc->pending_is_binary = dsc->pending_is_binary && area_is_binary;
        const int32_t left = LV_MIN((int32_t)dsc->pending_refresh.left, area->x1);
        const int32_t top = LV_MIN((int32_t)dsc->pending_refresh.top, area->y1);
        const int32_t right = LV_MAX((int32_t)dsc->pending_refresh.left + dsc->pending_refresh.width,
                                     area->x2 + 1);
        const int32_t bottom = LV_MAX((int32_t)dsc->pending_refresh.top + dsc->pending_refresh.height,
                                      area->y2 + 1);
        dsc->pending_refresh.left = (unsigned short)left;
        dsc->pending_refresh.top = (unsigned short)top;
        dsc->pending_refresh.width = (unsigned short)(right - left);
        dsc->pending_refresh.height = (unsigned short)(bottom - top);
    }

    if(lv_display_flush_is_last(disp) && dsc->has_pending_refresh) {
        const uint8_t configured_waveform = dsc->cfg.wfm_mode;
        dsc->cfg.wfm_mode = select_waveform(disp, dsc);
        if(fbink_refresh_rect(dsc->fbfd, &dsc->pending_refresh, &dsc->cfg) < 0) {
            LV_LOG_ERROR("FBInk failed to refresh the display");
        }
        dsc->cfg.wfm_mode = configured_waveform;
        dsc->has_pending_refresh = false;
    }

    lv_display_flush_ready(disp);
}

lv_display_t * lv_linux_fbink_create(void)
{
    lv_linux_fbink_t * dsc = lv_malloc_zeroed(sizeof(*dsc));
    LV_ASSERT_MALLOC(dsc);
    if(dsc == NULL) return NULL;

    dsc->fbfd = fbink_open();
    if(dsc->fbfd < 0) {
        LV_LOG_ERROR("Unable to open the FBInk framebuffer");
        lv_free(dsc);
        return NULL;
    }

    dsc->cfg.is_quiet = true;
    dsc->cfg.no_refresh = true;
    dsc->waveform = LV_LINUX_FBINK_WAVEFORM;
    dsc->cfg.wfm_mode = dsc->waveform;
    if(fbink_init(dsc->fbfd, &dsc->cfg) < 0) {
        LV_LOG_ERROR("Unable to initialize FBInk");
        fbink_close(dsc->fbfd);
        lv_free(dsc);
        return NULL;
    }

    FBInkState state;
    fbink_get_state(&dsc->cfg, &state);
    if(state.screen_width == 0 || state.screen_height == 0) {
        LV_LOG_ERROR("FBInk returned an invalid screen size");
        fbink_close(dsc->fbfd);
        lv_free(dsc);
        return NULL;
    }

    lv_display_t * disp = lv_display_create((int32_t)state.screen_width, (int32_t)state.screen_height);
    if(disp == NULL) {
        fbink_close(dsc->fbfd);
        lv_free(dsc);
        return NULL;
    }

    const size_t draw_buf_size = (size_t)state.screen_width * LV_LINUX_FBINK_BUFFER_SIZE;
    dsc->draw_buf = lv_malloc(draw_buf_size);
    LV_ASSERT_MALLOC(dsc->draw_buf);
    if(dsc->draw_buf == NULL) {
        lv_display_delete(disp);
        fbink_close(dsc->fbfd);
        lv_free(dsc);
        return NULL;
    }

    /* FBInk accepts a single 8-bit luminance component as raw input.  This is
     * the native format for a grayscale EPD and avoids RGB conversion. */
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_L8);
    lv_display_set_buffers(disp, dsc->draw_buf, NULL, draw_buf_size, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush_cb);
    lv_display_set_driver_data(disp, dsc);
    lv_display_add_event_cb(disp, del_event_cb, LV_EVENT_DELETE, NULL);
    lv_timer_set_period(lv_display_get_refr_timer(disp), LV_LINUX_FBINK_REFRESH_PERIOD);
    if(state.screen_dpi > 0) lv_display_set_dpi(disp, state.screen_dpi);

    return disp;
}

void lv_linux_fbink_set_waveform(lv_display_t * disp, uint8_t waveform)
{
    lv_linux_fbink_t * dsc = lv_display_get_driver_data(disp);
    dsc->waveform = waveform;
    dsc->cfg.wfm_mode = waveform;
}

#endif /* LV_USE_LINUX_FBINK */
