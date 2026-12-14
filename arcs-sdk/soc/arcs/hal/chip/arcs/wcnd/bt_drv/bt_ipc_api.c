/*
 * bt_ipc_api.c
 *
 *  bt ipc interface
 */

/*
 * INCLUDES
 ****************************************************************************************
 */

#include "string.h"
#include <stddef.h>    // standard definitions
#include <stdint.h>    // standard integer definition
#include <stdbool.h>   // boolean definition
#include "bt_config.h"


#include "ls_event.h"
#include "ls_bt_type.h"

#include "btos_def.h"
#include "btos_al.h"
#include "bt_ipc_api.h"
#include "atcmd_bt_if.h"
#include "bt_api.h"
#include "bt_app_hal.h"
#include "bt_os_task.h"
#if (BT_STACK_PRESENT && BT_MUSIC_PRESENT)
#include "bt_music_hal.h"
#endif
#if (BT_STACK_PRESENT && BT_CALL_PRESENT)
#include "bt_call_hal.h"
#endif

#include "log_print.h"

/*
 * LOCAL FUNCTIONS DECLARATION
 ****************************************************************************************
 */


/*
 * GLOBAL VARIABLES
 ****************************************************************************************
 */


/*
 * GLOBAL FUNCTIONS
 ****************************************************************************************
 */

extern void *btos_malloc(uint32_t size);
ls_err_t btos_malloc_api(void **buffer_ptr, uint32_t size)
{
	if(buffer_ptr == NULL)
	{
		return LS_FAIL;
	}
    *buffer_ptr = btos_malloc(size);

    return LS_OK;
}

extern void btos_free(void *ptr);
ls_err_t btos_free_api(void **ptr)
{
    btos_free(*ptr);

    return LS_OK;
}

/*************
send event throuth IPC, 
the event id is event.msg_body->msg_id

uint32_t event_len: is used for ipc memcpy event->msg_body->param

*************/
extern uint8_t btos_send_event(btos_task_id task_id, btos_event_t *event, TickType_t time_out);
ls_err_t btos_send_event_api(btos_task_id task_id, void **event, btos_msg_t *msg_body, uint32_t msg_body_len, TickType_t time_out)
{
	//btos_event_t *btos_event_ptr = (btos_event_t*)*event;
    memcpy(*event, msg_body, msg_body_len);
    return btos_send_event(task_id, (btos_event_t*)event, time_out);
}

/*
send at command event throuth IPC, 
the event id is BT_OS_AT_SEND_EVT
*/
ls_err_t btos_send_at_evt_api(btos_task_id task_id, uint16_t msg_id, void *msg_body, uint32_t msg_body_len, TickType_t time_out)
{
    btos_event_t event;
    bt_at_cmd_t *at_cmd;

    CLOGD("btos_send_api:0x%x", msg_id);
    at_cmd = atcmd_msg_alloc(&event, msg_body_len+sizeof(bt_at_cmd_t));

    at_cmd->at_id = msg_id;
    at_cmd->data_len = msg_body_len;

    if(0 !=msg_body_len)
    {
        memcpy(at_cmd->data, msg_body, msg_body_len);
    }

    return btos_send_event(task_id, &event, time_out);
}

#if (BT_STACK_PRESENT && (BT_MUSIC_PRESENT || BT_CALL_PRESENT))
/* MRPC request memory expires on return. Retain only IPC bytes until completion;
 * local media buffers remain owned by their caller. */
typedef struct bt_ipc_media_buffer
{
    struct bt_ipc_media_buffer *next;
    uint8_t data[];
} bt_ipc_media_buffer_t;

static bt_ipc_media_buffer_t *s_ipc_media_buffers;

uint8_t btos_release_ipc_media_buffer(uint8_t *data)
{
    bt_ipc_media_buffer_t *buffer = NULL;
    bt_ipc_media_buffer_t **link;
    uint32_t protect = btos_protect();

    for(link = &s_ipc_media_buffers; *link != NULL; link = &(*link)->next)
    {
        if((*link)->data == data)
        {
            buffer = *link;
            *link = buffer->next;
            break;
        }
    }
    btos_unprotect(protect);
    if(buffer == NULL)
    {
        return false;
    }
    btos_free(buffer);
    return true;
}

static bool btos_send_ipc_media(uint16_t msg_id, uint8_t conidx, uint8_t frame_num,
                                uint16_t len, const uint8_t *data)
{
    bt_ipc_media_buffer_t *buffer;
    bool queued = false;
    uint32_t protect;

    if((data == NULL) || (len == 0))
    {
        return false;
    }
    buffer = btos_malloc(sizeof(*buffer) + len);
    if(buffer == NULL)
    {
        return false;
    }
    memcpy(buffer->data, data, len);
    protect = btos_protect();
    buffer->next = s_ipc_media_buffers;
    s_ipc_media_buffers = buffer;
    btos_unprotect(protect);
#if BT_MUSIC_PRESENT
    if(msg_id == BT_OS_A2DP_SEND_MEDIA_EVT)
    {
        queued = bt_stack_a2dp_send_media_to_peer(conidx, frame_num, len, buffer->data);
    }
#endif
#if BT_CALL_PRESENT
    if(msg_id == BT_OS_HFP_SEND_AUD_EVT)
    {
        queued = bt_stack_hfp_send_media_to_peer(conidx, len, buffer->data);
    }
#endif
    if(!queued)
    {
        btos_release_ipc_media_buffer(buffer->data);
    }
    return queued;
}
#endif

/*
send app event throuth IPC, 
the event id is input msg_id
*/
ls_err_t btos_send_app_evt_api(btos_task_id task_id, uint16_t msg_id, void *msg_body, uint32_t msg_body_len, TickType_t time_out)
{
    btos_event_t app_event;

    CLOGD("btos_send_app_evt_api:0x%x", msg_id);

    /* IPC carries bytes. Normalize media before it enters the local BT queue. */
#if (BT_STACK_PRESENT && BT_MUSIC_PRESENT)
    if((task_id == OS_TASK_ID_BT) && (msg_id == BT_OS_A2DP_SEND_MEDIA_EVT))
    {
        bt_a2dp_send_media_ipc_info_t *info = msg_body;

        if((info == NULL) || (msg_body_len < sizeof(*info)) ||
           (info->len > msg_body_len - sizeof(*info)))
        {
            return LS_FAIL;
        }
        return btos_send_ipc_media(msg_id, info->conidx, info->frame_num,
                                   info->len, info->data);
    }
#endif
#if (BT_STACK_PRESENT && BT_CALL_PRESENT)
    if((task_id == OS_TASK_ID_BT) && (msg_id == BT_OS_HFP_SEND_AUD_EVT))
    {
        bt_hfp_send_aud_ipc_info_t *info = msg_body;

        if((info == NULL) || (msg_body_len < sizeof(*info)) ||
           (info->len > msg_body_len - sizeof(*info)))
        {
            return LS_FAIL;
        }
        return btos_send_ipc_media(msg_id, info->conidx, 0, info->len, info->data);
    }
#endif

#ifdef CFG_AMP_IPC_MRPC_CLIENT_BT
    btos_malloc_api(&(app_event.msg_body), sizeof(btos_msg_t)+msg_body_len);
#else
    app_event.msg_body = btos_malloc(sizeof(btos_msg_t) + msg_body_len);
#endif
    
    app_event.msg_body->msg_id = msg_id;
    app_event.msg_body->param_len = msg_body_len;
    
    if(0 !=msg_body_len)
    {
        memcpy(app_event.msg_body->param, msg_body, msg_body_len);
    }

    return btos_send_event(task_id, &app_event, time_out);
}


extern void llm_get_local_pub_addr(uint8_t *addr);
ls_err_t llm_get_local_pub_addr_api(uint8_t           *bd_addr)
{
    #if(BT_EMB_PRESENT)
    llm_get_local_pub_addr(bd_addr);
    #endif

    return LS_OK;
}

extern void ld_bd_addr_get(uint8_t *addr);
ls_err_t ld_bd_addr_get_api(struct out_bd_addr *bd_addr)
{
    #if(BT_EMB_PRESENT)
    ld_bd_addr_get(bd_addr->addr);
    #endif

    return LS_OK;
}

extern uint8_t *bt_stack_if_get_env(void);
ls_err_t bt_stack_if_get_env_api(void **env)
{
    *env = (void*)bt_stack_if_get_env();
    return LS_OK;
}

ls_err_t lsip_reset_api(void)
{
	lsip_reset();
	return LS_OK;
}

ls_err_t bt_set_task_priority_api(btos_task_id task_id, btos_prio priority)
{
	btos_task_handle handle;

	handle = btos_get_task_handle_by_id(task_id);
	if(handle == NULL)
	{
		return LS_FAIL;
	}

	/* 0 restores the creation-time default priority */
	if(priority == 0)
	{
		priority = btos_get_default_priority(task_id);
	}

	if(priority >= configMAX_PRIORITIES)
	{
		return LS_FAIL;
	}

	btos_priority_set(handle, priority);
	CLOGD("bt_set_task_priority_api: task_id=%d prio=%d -> actual=%d",
	      task_id, priority, uxTaskPriorityGet(handle));
	return LS_OK;
}
