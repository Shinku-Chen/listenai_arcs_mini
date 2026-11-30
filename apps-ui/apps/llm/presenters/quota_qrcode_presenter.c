#include "quota_qrcode_view.h"
#include "model_qrcode.h"
#include "lisa_ui.h"
#include "lisa_ui_nav_scr_ids.h"
#include "lvgl.h"

#ifdef LISA_UI_PLATFORM_ARCS
#include "voice_msg.h"
#include "lisa_ui_invoke.h"
#endif

#define TAG "quota_qrcode_presenter"

struct quota_qrcode_nav_scr_data {
    lv_obj_t *view;
    lv_timer_t *retry_qr;
    lv_timer_t *auto_return;
};

#ifdef LISA_UI_PLATFORM_ARCS
static void quota_qrcode_nav_home_ui(void *arg, uint32_t len)
{
    (void)arg;
    (void)len;
    if (lisa_ui_nav_scr_get_top_id() == LISA_UI_NAV_SCR_ID_QUOTA_QRCODE) {
        LISA_UI_LOGI("Quota QR code: wakeup received, returning to home");
        lisa_ui_nav_scr_nav_to(LISA_UI_NAV_SCR_ID_HOME);
    }
}

static void quota_qrcode_on_wakeup(void *unused, uint32_t msg_id, void *data,
                                   uint32_t len, void *user_data)
{
    (void)unused;
    (void)msg_id;
    (void)data;
    (void)len;
    (void)user_data;
    lisa_ui_invoke_ui_delayed(quota_qrcode_nav_home_ui, NULL, 0, 0);
}
#endif

static void retry_qr_timer_cb(lv_timer_t *timer)
{
    struct quota_qrcode_nav_scr_data *scr_data = timer->user_data;
    
    if (model_qrcode_is_netease_login()) return;
    qrcode_data_t qr_data;
    if (model_qrcode_get_quota_data(&qr_data) == 0) {
        if (qr_data.top_text && !qr_data.top_text[0] && !qr_data.qr_image) {
            lisa_ui_nav_scr_nav_to(LISA_UI_NAV_SCR_ID_HOME);
            return;
        }
        lisa_ui_quota_qrcode_view_set_title(scr_data->view, qr_data.top_text);
        lisa_ui_quota_qrcode_view_set_message(scr_data->view, qr_data.bottom_text);

        lisa_ui_quota_qrcode_view_set_qr_image(scr_data->view, qr_data.qr_image);
        if (qr_data.qr_image || (qr_data.bottom_text && strcmp(qr_data.bottom_text, "单击返回") == 0)) {
            if (!qr_data.qr_image && scr_data->auto_return) {
                lv_timer_set_period(scr_data->auto_return, 5000);
                lv_timer_reset(scr_data->auto_return);
                lv_timer_resume(scr_data->auto_return);
            }
            lv_timer_del(timer);
            scr_data->retry_qr = NULL;
        }
    }
}

static void auto_return_timer_cb(lv_timer_t *timer)
{
    struct quota_qrcode_nav_scr_data *scr_data = NULL;

    if (timer) {
        scr_data = (struct quota_qrcode_nav_scr_data *)timer->user_data;
        if (scr_data) {
            scr_data->auto_return = NULL;
        }
    }

    LISA_UI_LOGI("Auto return to home page");
    lisa_ui_nav_scr_nav_to(LISA_UI_NAV_SCR_ID_HOME);
}

static int quota_qrcode_nav_scr_open(const struct lisa_ui_nav_scr *scr, void **data)
{
    struct quota_qrcode_nav_scr_data *scr_data = lisa_ui_malloc(sizeof(struct quota_qrcode_nav_scr_data));
    memset(scr_data, 0, sizeof(struct quota_qrcode_nav_scr_data));

    scr_data->view = lisa_ui_quota_qrcode_view_create(lv_scr_act());

    qrcode_data_t qr_data;
    if (model_qrcode_get_quota_data(&qr_data) == 0) {
        lisa_ui_quota_qrcode_view_set_title(scr_data->view, qr_data.top_text);
        lisa_ui_quota_qrcode_view_set_message(scr_data->view, qr_data.bottom_text);

        if (qr_data.qr_image) {
            lisa_ui_quota_qrcode_view_set_qr_image(scr_data->view, qr_data.qr_image);
            LISA_UI_LOGI("QR code image set immediately");
        } else {
            scr_data->retry_qr = lv_timer_create(retry_qr_timer_cb, 100, scr_data);
            LISA_UI_LOGI("QR code image not ready, will retry");
        }
    } else {
        LISA_UI_LOGE("Failed to get QR code data");
    }

    if (model_qrcode_is_netease_login() && !scr_data->retry_qr)
        scr_data->retry_qr = lv_timer_create(retry_qr_timer_cb, 200, scr_data);
    /* Bound QR visibility even when a network request is still pending.
     * Closing cancels polling and restarts the power-policy idle clock. */
    scr_data->auto_return = lv_timer_create(auto_return_timer_cb, model_qrcode_is_netease_login() ? 300000 : 10000, scr_data);
    lv_timer_set_repeat_count(scr_data->auto_return, 1);

#ifdef LISA_UI_PLATFORM_ARCS
    uint8_t visible = 1;
    voice_msg_pub(VOICE_MSG_CLOUD_QRCODE_VISIBILITY, &visible, sizeof(visible));
    voice_msg_sub(VOICE_MSG_WAKEUP_KEYWORD, quota_qrcode_on_wakeup, NULL);
#endif

    *data = scr_data;
    LISA_UI_LOGI("Quota QR code page opened");
    return 0;
}

static int quota_qrcode_nav_scr_close(const struct lisa_ui_nav_scr *scr, void *data)
{
    struct quota_qrcode_nav_scr_data *scr_data = data;

#ifdef LISA_UI_PLATFORM_ARCS
    uint8_t visible = 0;
    voice_msg_pub(VOICE_MSG_CLOUD_QRCODE_VISIBILITY, &visible, sizeof(visible));
    voice_msg_unsub(VOICE_MSG_WAKEUP_KEYWORD, quota_qrcode_on_wakeup);
#endif

    if (scr_data->retry_qr) {
        lv_timer_del(scr_data->retry_qr);
    }

    if (scr_data->auto_return) {
        lv_timer_del(scr_data->auto_return);
    }

    if (scr_data->view) {
        lv_obj_del(scr_data->view);
    }

#ifdef LISA_UI_PLATFORM_ARCS
    if (model_qrcode_is_netease_login()) {
        voice_msg_pub(VOICE_MSG_CLOUD_NETEASE_LOGIN_CANCEL, NULL, 0);
    }
#endif

    lisa_ui_free(scr_data);
    LISA_UI_LOGI("Quota QR code page closed");
    return 0;
}

const struct lisa_ui_nav_scr quota_qrcode_nav_scr = {
    .unique_id = LISA_UI_NAV_SCR_ID_QUOTA_QRCODE,
    .open = quota_qrcode_nav_scr_open,
    .close = quota_qrcode_nav_scr_close,
};
