/**
 ****************************************************************************************
 *
 * @file atcmd_wifi.c
 *
 * @brief
 *
 * Copyright (C) ListenAI  2023-2024
 *
 ****************************************************************************************
 */
#include <stdarg.h>

#include "atcmd.h"
#include "bt_stack_cfg.h"
#include "bt_config.h"
#include "atcmd_bt_if.h"
#include "atcmd_hash.h"
#include "log_print.h"
#include "ls_event.h"
#include "ls_bt_type.h"
#include "bt_stack_hal.h"
#include "bt_app_hal.h"
#include "ble_plf_config.h"
#include "nvs.h"
#if BT_STACK_PRESENT && BT_CALL_PRESENT
#include "bt_hfp.h"
#endif
#if BT_STACK_PRESENT && BT_MUSIC_PRESENT
#include "bt_avrcp.h"
#endif

#ifdef CFG_AMP_IPC
#include "bt_ipc_api.h"
#endif

#define RETURN_IF_ERROR(cond, err_code, fmt, ...) \
    do { \
        if (cond) { \
            atcmd_rspdata(fmt, ##__VA_ARGS__); \
            return ATCMD_ERROR; \
        } \
    }while(0)

struct out_bd_addr ble_scan_filter_bd_addr;

uint32_t adv_report_num = 0;

extern uint32_t lsip_get_em_base_addr(void);
extern void hci_event_notify_reg(void *notify);
extern uint8_t atcmd_rf_set_tx_power_send(uint8_t power);

int atoi_ex(const char *str)
{
    int result = 0;
    int base   = 10;
    const char *ptr = str;

    if (!str || !*str)
    {
        return 0;
    }
    if (ptr[0] == '0' &&((ptr[1] == 'x')||(ptr[1] == 'X')))
    {
        base = 16;
        ptr += 2;
    }

    while(*ptr)
    {
        int digit = 0;
        char c = *ptr;
        if (c >= '0' && c <= '9')
        {
            digit = c - '0';
        }
        else if(base == 16)
        {
            if(c >= 'a'&&c<='f')
            {
                digit = 10 + (c - 'a');
            }
            else if(c >= 'A'&&c<='F')
            {
                digit = 10 + (c - 'A');
            }
            else
            {
                break;
            }
        }

        result = result * base + digit;
        ptr++;
    }

    return result;

}

int my_sscanf(const char *str, const char *fmt, ...)
{
    va_list ap;
    const char *s = str;
    const char *f = fmt;
    int assigned = 0;

    if (!str || !fmt)
    {
        return 0;
    }

    va_start(ap, fmt);

    while (*f)
    {
        if (*f == '%')
        {
            int suppress = 0;
            int width = 0;
            int len = 4;

            f++;

            if (*f == '*')
            {
                suppress = 1;
                f++;
            }

            while (*f >= '0' && *f <= '9')
            {
                width = width * 10 + (*f - '0');
                f++;
            }

            if (*f == 'h')
            {
                len = 2;
                f++;
                if (*f == 'h')
                {
                    len = 1;
                    f++;
                }
            }
            else if (*f == 'l' || *f == 'L')
            {
                f++;
            }

            if (*f == '[')
            {
                int negate = 0;
                const char *set_begin;
                int matched = 0;

                f++;
                if (*f == '^')
                {
                    negate = 1;
                    f++;
                }
                set_begin = f;

                while (*f && *f != ']')
                {
                    f++;
                }

                while (*s && (width == 0 || matched < width))
                {
                    const char *q = set_begin;
                    int in_set = 0;
                    while (q < f)
                    {
                        if (*q == *s)
                        { 
                            in_set = 1;
                            break;
                        }
                        q++;
                    }
                    if (in_set == negate)
                    {
                        break;
                    }
                    s++;
                    matched++;
                }

                if (*f == ']')
                {
                    f++;
                }
                continue;
            }
            else if (*f == 'i' || *f == 'd' || *f == 'x' || *f == 'X' || *f == 'u')
            {
                int base = 10;
                long val = 0;
                int ndig = 0;
                int neg = 0;
                char conv = *f;
                f++;

                while (*s == ' ' || *s == '\t')
                {
                    s++;
                }

                if (conv == 'x' || conv == 'X')
                {
                    base = 16;
                    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
                    {
                        s += 2;
                    }
                }
                else if (conv == 'i')
                {
                    if (*s == '-')
                    {
                        neg = 1;
                        s++;
                    }
                    else if (*s == '+')
                    {
                        s++;
                    }
                    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
                    {
                        base = 16;
                        s += 2;
                    }
                }
                else
                {
                    if (conv == 'd' && *s == '-')
                    {
                        neg = 1;
                        s++;
                    }
                    else if (*s == '+')
                    {
                        s++;
                    }
                }

                while (*s)
                {
                    int dig;
                    char c = *s;
                    if (c >= '0' && c <= '9')           dig = c - '0';
                    else if (base == 16 && c >= 'a' && c <= 'f') dig = 10 + (c - 'a');
                    else if (base == 16 && c >= 'A' && c <= 'F') dig = 10 + (c - 'A');
                    else break;
                    val = val * base + dig;
                    s++;
                    ndig++;
                    if (width != 0 && ndig >= width)
                    {
                        break;
                    }
                }

                if (ndig == 0)
                {
                    break;
                }
                if (neg)
                {
                    val = -val;
                }

                if (!suppress)
                {
                    void *dst = va_arg(ap, void *);
                    if (len == 1)      *(uint8_t  *)dst = (uint8_t)val;
                    else if (len == 2) *(uint16_t *)dst = (uint16_t)val;
                    else               *(uint32_t *)dst = (uint32_t)val;
                    assigned++;
                }
            }
            else if (*f == 'c')
            {
                f++;
                if (*s)
                {
                    if (!suppress)
                    {
                        *(char *)va_arg(ap, void *) = *s;
                        assigned++;
                    }
                    s++;
                }
            }
            else if (*f == '%')
            {
                f++;
                if (*s == '%') s++;
            }
            else
            {
                break;
            }
        }
        else if (*f == ' ' || *f == '\t')
        {
            while (*s == ' ' || *s == '\t')
            {
                s++;
            }
            f++;
        }
        else
        {
            if (*s == *f)
            {
                s++;
                f++;
            }
            else
            {
                break;
            }
        }
    }

    va_end(ap);
    return assigned;
}

/**
 * @brief
 * @param adv_data
 * @param data_length
 */
void print_adv_data_structure(const uint8_t* adv_data, uint8_t data_length)
{
    if (adv_data == NULL || data_length == 0)
    {
        CLOG("Invalid advertising data\n");
        return;
    }

    CLOG("   BLE Advertising Data Structure Analysis (total length: %d bytes)\n", data_length);

    uint8_t index = 0;
    uint8_t ad_count = 0;

    while (index < data_length)
    {
        uint8_t ad_length = adv_data[index];

        if (ad_length == 0)
        {
            CLOG("Encountered AD structure with length 0, skipping\n");
            index++;
            continue;
        }

        if (index + ad_length >= data_length)
        {
            CLOG("   AD structure length exceeds boundary, stopping parsing\n");
            break;
        }

        uint8_t ad_type = adv_data[index + 1];
        uint8_t ad_data_length = ad_length - 1;

        CLOG("   AD Structure #%d:\n", ++ad_count);
        CLOG("   Length: %d bytes | AD Type: 0x%02X | Data Length: %d bytes\n",
               ad_length, ad_type, ad_data_length);

        // Explain AD type
        const char* type_name = "Unknown Type";
        switch (ad_type)
        {
            case BLE_GAP_AD_TYPE_FLAGS:
                type_name = "Flags";
                break;
            case BLE_GAP_AD_TYPE_SHORT_LOCAL_NAME:
                type_name = "Shortened Local Name";
                break;
            case BLE_GAP_AD_TYPE_COMPLETE_LOCAL_NAME:
                type_name = "Complete Local Name";
                break;
            case BLE_GAP_AD_TYPE_16BIT_SERVICE_UUID_COMPLETE:
                type_name = "Complete 16-bit Service UUID List";
                break;
            case BLE_GAP_AD_TYPE_16BIT_SERVICE_UUID_MORE_AVAILABLE:
                type_name = "Incomplete 16-bit Service UUID List";
                break;
            case BLE_GAP_AD_TYPE_TX_POWER_LEVEL:
                type_name = "TX Power Level";
                break;
            case BLE_GAP_AD_TYPE_MANUFACTURER_SPECIFIC_DATA:
                type_name = "Manufacturer Specific Data";
                break;
            case BLE_GAP_AD_TYPE_SERVICE_DATA:
                type_name = "Service Data";
                break;
        }
        CLOG("   Type Description: %s\n", type_name);

        // Print data content
        if (ad_data_length > 0)
        {
            CLOG("   Data Content: ");
            for (uint8_t i = 0; i < ad_data_length; i++)
            {
                CLOG("%02X ", adv_data[index + 2 + i]);
            }
            CLOG("\n");

            // If it's device name, print readable string
            if (ad_type == BLE_GAP_AD_TYPE_SHORT_LOCAL_NAME ||
                ad_type == BLE_GAP_AD_TYPE_COMPLETE_LOCAL_NAME)
            {
                CLOG("   Device Name: \"");
                for (uint8_t i = 0; i < ad_data_length; i++)
                {
                    char c = adv_data[index + 2 + i];
                    if (c >= 32 && c <= 126)
                    {
                        // Printable ASCII characters
                        CLOG("%c", c);
                    }
                    else
                    {
                        CLOG(".");
                    }
                }
                CLOG("\"\n");
            }
        }
        //CLOGI("\n");

        index += ad_length + 1;
    }

    CLOG("   Advertising data parsing completed, found %d AD structures\n", ad_count);
}


/**
 * @brief parse device name from adv data
 * @param adv_data
 * @param data_length
 * @param result
 * @return 1 when a device name is found, otherwise 0
 */
uint8_t parse_device_name_from_adv_data(const uint8_t* adv_data,
                                        uint8_t data_length,
                                        device_name_result_t* result)
{
    if (adv_data == NULL || result == NULL || data_length == 0)
    {
        return 0;
    }

    memset(result, 0, sizeof(device_name_result_t));

    uint8_t index = 0;

    while (index < data_length)
    {

        uint8_t ad_length = adv_data[index];

        if (ad_length == 0)
        {
            index++;
            continue;
        }

        if (index + ad_length >= data_length)
        {
            break;
        }

        uint8_t ad_type = adv_data[index + 1];

        if (ad_type == BLE_GAP_AD_TYPE_COMPLETE_LOCAL_NAME ||
            ad_type == BLE_GAP_AD_TYPE_SHORT_LOCAL_NAME)
        {

            uint8_t name_data_length = ad_length - 1;

            if (name_data_length > 0 && name_data_length < sizeof(result->name))
            {
                result->found = 1;
                result->is_complete = (ad_type == BLE_GAP_AD_TYPE_COMPLETE_LOCAL_NAME);
                result->name_length = name_data_length;

                memcpy(result->name, &adv_data[index + 2], name_data_length);
                result->name[name_data_length] = '\0';

                if (result->is_complete)
                {
                    return 1;
                }
            }
        }
        index += ad_length + 1;
    }

    return result->found;
}


void parse_dev_name(uint8_t *adv_data, uint8_t adv_len)
{
    print_adv_data_structure(adv_data, adv_len);

    device_name_result_t result1;
    if (parse_device_name_from_adv_data(adv_data, adv_len, &result1))
    {
        CLOG("   Device name parsing successful!\n");
        CLOG("   Name: \"%s\"\n", result1.name);
        CLOG("   Length: %d bytes\n", result1.name_length);
        CLOG("   Type: %s\n", result1.is_complete ? "Complete name" : "Shortened name");
    }
    else
    {
        CLOG("   Device name not found\n");
    }

    CLOG("\n");
}

#if (BLE_HOST_PRESENT) && !defined(WCN_TYPE_BT_SINGLE) //(BLE_EMB_PRESENT)
/// controller
int atcmd_bleinit(int type, char *params)
{
    ls_err_t ret;
    uint8_t init = 0;

    //CLOGI("%s %d %d %s\n", __func__, __LINE__, type, params);

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        params = atcmd_next_token(&params);
        if (!params)
        {
            atcmd_rspdata("CWAUTOCONN:%d", -ATCMD_ERR_UNSPECIF);
            return ATCMD_ERROR;
        }
        init = atoi(params);
        atcmd_ble_init_send(init);

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;
}


int atcmd_blename(int type, char *params)
{
    if (type == ATCMD_PARAM)
    {
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        char *name;

        name = atcmd_next_token(&params);

        RETURN_IF_ERROR(name == NULL, ATCMD_ERR_PARAM_INVALID,
                        "Invalid param count\r\nexp: AT+BLENAME=ARCS_DEMO");
        RETURN_IF_ERROR(strlen(name) == 0, ATCMD_ERR_PARAM_INVALID,
                        "Invalid param\r\nexp: AT+BLENAME=ARCS_DEMO");

        CLOGI("name:%s", name);

        /* the length clamp lives in atcmd_blename_send(), where GAP_NAME_LEN is
           visible; no oversized copy here any more */
        #if defined(AT_TYPE_BT)
        atcmd_blename_send((uint8_t *)name);
        #else
        atcmd_ble_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        char name[64] = {0};

        atcmd_ble_get_name(name, sizeof(name));

        atcmd_rspdata("BLENAME: %s", name);

        return ATCMD_OK;
    }

    return ATCMD_UNKNOWN;

}

int atcmd_blescanparam(int type, char *params)
{
    int res;
    ls_err_t ret;
    ble_scan_params_t config = {0};

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        int cnt = 0;
        if (params)
        {
            cnt = my_sscanf(params, "%hhi%*[ ,]%hhi%*[ ,]%hi%*[ ,]%hi ", &config.scan_type, &config.scan_filt_policy, &config.scan_intv, &config.scan_window);
        }
        RETURN_IF_ERROR(cnt<4, ATCMD_ERR_PARAM_INVALID, "Invalid param count\r\nexp: AT+BLESCANPARAM=0,0,320,160");

        CLOGI("scan_type:%d", config.scan_type);
        CLOGI("scan_filt_policy:%d", config.scan_filt_policy);
        CLOGI("scan_intv:%d", config.scan_intv);
        CLOGI("scan_window:%d", config.scan_window);

        #if defined(AT_TYPE_BT)
        atcmd_ble_scan_param_send(&config);
        #else
        atcmd_ble_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}

int atcmd_blescan(int type, char *params)
{
    int res;
    ls_err_t ret;
    ble_scan_t config = {0};

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        int cnt = 0;
        if (params)
        {
            cnt = my_sscanf(params, "%hhi%*[ ,]%hi%*[ ,]%hi ", &config.enable, &config.intv, &config.filter_type);
        }
        RETURN_IF_ERROR(cnt<3, ATCMD_ERR_PARAM_INVALID, "Invalid param count\r\nexp: AT+BLESCAN=0,10,0");

        CLOGI("enable     :%d", config.enable);
        CLOGI("intv       :%d", config.intv);
        CLOGI("filter_type:%d", config.filter_type);


        if (config.filter_type == 1)
        {
            my_sscanf(params, "%*[^,],%*[^,],%*[^,], %hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx",
                &config.filter_param[0],&config.filter_param[1],&config.filter_param[2],&config.filter_param[3],&config.filter_param[4], &config.filter_param[5]);
            CLOGI("MAC %02x:%02x:%02x:%02x:%02x:%02x\n",config.filter_param[0], config.filter_param[1],config.filter_param[2],config.filter_param[3],config.filter_param[4],config.filter_param[5]);
            memcpy(&ble_scan_filter_bd_addr.addr[0], config.filter_param, BD_ADDR_LEN);
        }

        atcmd_ble_scan_send(&config);

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}


int ble_parse_scan_rspdata(char *params, ble_scan_rspdata_t *config)
{
    char *cur;
    char *next = params;
    int8_t token_idx = -1;

    if (!params)
    {
        return 0;
    }

    do
    {
        cur = atcmd_next_token(&next);
        token_idx++;

        switch (token_idx)
        {
            case 0: //type
            {
                if (cur)
                {
                    ///
                    config->type = atoi_ex(cur);
                }
                break;
            }
            case 1: //data_len
            {
                if (cur)
                {
                    config->data_len = atoi_ex(cur);
                }
                break;
            }
            case 2: //scan rspdata
            {
                if (cur)
                {
                    memcpy(config->rsp_data.data, cur, SCAN_RSP_DATA_LEN);
                }
                break;
            }
            default:
                //CLOGI("%s %d\n", __func__, __LINE__);
                break;
        }
    } while(next);

    return 0;
}


int atcmd_blescanrspdata(int type, char *params)
{
    int res;
    ls_err_t ret;
    ble_scan_rspdata_t config = {0};

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        res = ble_parse_scan_rspdata(params, &config);

        if (res)
        {
            atcmd_rspdata("blescanrspdata:%d", ATCMD_ERR_UNSPECIF);
            return ATCMD_ERROR;
        }

        #if defined(AT_TYPE_BT)
        atcmd_ble_scan_rsp_data_send(&config);
        #else
        atcmd_ble_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}


int ble_parse_adv_param(char *params, ble_adv_param_t *config)
{
    char *cur;
    char *next = params;
    int8_t token_idx = -1;

    if (!params)
    {
        return 0;
    }

    do
    {
        cur = atcmd_next_token(&next);
        token_idx++;

        switch (token_idx)
        {
            case 0: //type
            {
                if (cur)
                {
                    ///
                    config->adv_type = atoi_ex(cur);
                }
                break;
            }
            case 1: //data_len
            {
                if (cur)
                {
                    config->adv_mode = atoi_ex(cur);
                }
                break;
            }
            case 2: //scan rspdata
            {
               if (cur)
                {
                    config->adv_int_min = atoi_ex(cur);
                }
                break;
            }
            case 3: //scan rspdata
            {
                if (cur)
                {
                    config->adv_int_max = atoi_ex(cur);
                }
                break;
            }
            default:
                //CLOGI("%s %d\n", __func__, __LINE__);
                break;
        }
    } while(next);

    return 0;
}



int atcmd_bleadvparam(int type, char *params)
{
    int res = 0;
    ls_err_t ret;
    ble_adv_param_t config = {0};

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        res = ble_parse_adv_param(params, &config);

        if (res)
        {
            atcmd_rspdata("ble adv param:%d", ATCMD_ERR_UNSPECIF);
            return ATCMD_ERROR;
        }
        CLOGI("adv_type   :%d", config.adv_type);
        CLOGI("adv_mode   :%d", config.adv_mode);
        CLOGI("adv_int_min:%d", config.adv_int_min);
        CLOGI("adv_int_max:%d", config.adv_int_max);
        // 0: ADV_TYPE_IND 1: ADV_TYPE_SCAN_IND 2: ADV_TYPE_NONCONN_IND
        if (config.adv_type > 2)
        {
            res = ATCMD_ERR_PARAM_INVALID;
        }
        // 0: GENER_DISC_MODE 1: NON_DISC_MODE 2:LIMIT_DISC_MODE
        else if (config.adv_mode > 2)
        {
            res = ATCMD_ERR_PARAM_INVALID;
        }
        else if ((config.adv_int_min < ADV_INTERVAL_MIN) || (config.adv_int_min > ADV_INTERVAL_MAX))
        {
            res = ATCMD_ERR_PARAM_INVALID;
        }
        else if ((config.adv_int_max < config.adv_int_min) || (config.adv_int_max > ADV_INTERVAL_MAX))
        {
            res = ATCMD_ERR_PARAM_INVALID;
        }
        if (res)
        {
            RETURN_IF_ERROR(1, ATCMD_ERR_PARAM_INVALID, "param invalid");
        }

        #if defined(AT_TYPE_BT)
        atcmd_ble_adv_param_send(&config);
        #else
        atcmd_ble_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}

int ble_parse_adv_data(char *params, ble_adv_data_t *config)
{
    char *cur;
    char *next = params;
    int8_t token_idx = -1;

    if (!params)
    {
        return 0;
    }

    do
    {
        cur = atcmd_next_token(&next);
        token_idx++;

        switch (token_idx)
        {
            case 0: //adv type
            {
                if (cur)
                {
                    // 0: ADV_TYPE_IND 1: ADV_TYPE_SCAN_IND 2: ADV_TYPE_NONCONN_IND
                    config->adv_type = atoi_ex(cur);
                    if (config->adv_type > 2)
                    {
                        return ATCMD_ERR_PARAM_INVALID;
                    }
                }
                break;
            }
            case 1: //data_len
            {
                if (cur)
                {
                    config->data_len = atoi_ex(cur);
                }
                break;
            }
            case 2: //adv_data
            {
                if (cur)
                {
                    memcpy(config->data.data, cur,ADV_DATA_LEN);
                }
                break;
            }
            default:
                //CLOGI("%s %d\n", __func__, __LINE__);
                break;
        }
    } while(next);

    return 0;
}

int atcmd_bleadvdata(int type, char *params)
{
    int res;
    ls_err_t ret;
    ble_adv_data_t config = {0};

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        res = ble_parse_adv_data(params, &config);

        if (res)
        {
            atcmd_rspdata("bleadvparam:%d", ATCMD_ERR_UNSPECIF);
            return ATCMD_ERROR;
        }

        #if defined(AT_TYPE_BT)
        atcmd_ble_adv_data_send(&config);
        #else
        atcmd_ble_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;


}

int atcmd_bleadvstart(int type, char *params)
{

    ble_adv_en_t config = {0};

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        config.adv_en = 1;

        #if defined(AT_TYPE_BT)
        atcmd_ble_adv_start_send(&config);
        #else
        atcmd_ble_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}

int atcmd_bleadvstop(int type, char *params)
{
    ble_adv_en_t config = {0};

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        config.adv_en = 0;

        #if defined(AT_TYPE_BT)
        atcmd_ble_adv_stop_send(&config);
        #else
        atcmd_ble_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;
}

int atcmd_bleconn(int type, char *params)
{
    int res;
    ls_err_t ret;
    ble_conn_t config = {0};

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        int cnt = 0;
        if (params)
        {
            cnt = my_sscanf(params, "%hhi%*[ ,]%hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx%*[ ,]%hi ", &config.addr_type, &config.remote_addr.addr[0],&config.remote_addr.addr[1],
                                     &config.remote_addr.addr[2],&config.remote_addr.addr[3],&config.remote_addr.addr[4],&config.remote_addr.addr[5],&config.timeout);
        }

        RETURN_IF_ERROR(cnt<8, ATCMD_ERR_PARAM_INVALID, "Invalid param count\r\nexp: AT+BLECONN=0,11:22:33:78:9a:bc,500");
        RETURN_IF_ERROR((config.timeout < CON_SUP_TO_MIN) || (config.timeout > CON_SUP_TO_MAX),
                        ATCMD_ERR_PARAM_INVALID, "Invalid timeout, range: 0x000A-0x0C80 (10 ms units)");

        CLOGI("addr_type:%d", config.addr_type);
        CLOGI("timeout  :%d", config.timeout);

        CLOGI("atcmd_bleconn MAC %02x:%02x:%02x:%02x:%02x:%02x\n",config.remote_addr.addr[0], config.remote_addr.addr[1],config.remote_addr.addr[2],config.remote_addr.addr[3],config.remote_addr.addr[4],config.remote_addr.addr[5]);

        #if defined(AT_TYPE_BT)
        atcmd_ble_conn_send(&config);
        #else
        atcmd_ble_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}

int atcmd_bleconnupdate(int type, char *params)
{
    int res = 0;
    ble_conn_update_t config = {0};

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        int cnt = 0;
        if (params)
        {
            cnt = my_sscanf(params, "%hi%*[ ,]%hi%*[ ,]%hi%*[ ,]%hi%*[ ,]%hi ", &config.conn_index, &config.min_interval, &config.max_interval, &config.con_latency, &config.timeout);
        }
        RETURN_IF_ERROR(cnt<5, ATCMD_ERR_PARAM_INVALID, "Invalid param count\r\nexp: AT+BLECONNUPDATE=0,0x50,0x50,99,0x100");

        CLOGI("conn_index  :%d", config.conn_index);
        CLOGI("min_interval:%d", config.min_interval);
        CLOGI("max_interval:%d", config.max_interval);
        CLOGI("con_latency :%d", config.con_latency);
        CLOGI("timeout     :%d", config.timeout);

        if (config.conn_index > 10)
        {
            res = ATCMD_ERR_PARAM_INVALID;
        }
        else if ((config.min_interval<CON_INTERVAL_MIN)||(config.min_interval>CON_INTERVAL_MAX))
        {
            res = ATCMD_ERR_PARAM_INVALID;
        }
        else if ((config.max_interval<config.min_interval)||(config.max_interval>CON_INTERVAL_MAX))
        {
            res = ATCMD_ERR_PARAM_INVALID;
        }
        else if ((config.timeout<CON_SUP_TO_MIN) || (config.timeout>CON_SUP_TO_MAX))
        {
            res = ATCMD_ERR_PARAM_INVALID;
        }
        if (res)
        {
            RETURN_IF_ERROR(1, ATCMD_ERR_PARAM_INVALID, "param invalid");
        }

        #if defined(AT_TYPE_BT)
        atcmd_ble_conn_update_send(&config);
        #else
        atcmd_ble_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}

int atcmd_bledisconn(int type, char *params)
{
    int res;
    ble_disconn_t config = {0};

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        int cnt = 0;
        if (params)
        {
            cnt = my_sscanf(params, "%hhi%*[ ,]%hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx ", &config.addr_type, &config.remote_addr.addr[0], &config.remote_addr.addr[1],
                                                         &config.remote_addr.addr[2], &config.remote_addr.addr[3],&config.remote_addr.addr[4],&config.remote_addr.addr[5]);
        }
        RETURN_IF_ERROR(cnt<7, ATCMD_ERR_PARAM_INVALID, "Invalid param count\r\nexp: AT+BLEDISCONN=0,11:22:33:44:78:9a:bc");

        CLOGI("addr_type:%d", config.addr_type);
        CLOGI("MAC %02x:%02x:%02x:%02x:%02x:%02x\n",config.remote_addr.addr[0], config.remote_addr.addr[1],config.remote_addr.addr[2],config.remote_addr.addr[3],config.remote_addr.addr[4],config.remote_addr.addr[5]);

        #if defined(AT_TYPE_BT)
        atcmd_ble_disconn_send(&config);
        #else
        atcmd_ble_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}

int atcmd_bledatalen(int type, char *params)
{
    int res = 0;
    ble_data_len_t config = {0};

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        int cnt = 0;
        if (params)
        {
            cnt = my_sscanf(params, "%hi%*[ ,]%hi ", &config.conn_index, &config.pkt_data_len);
        }
        RETURN_IF_ERROR(cnt<2, ATCMD_ERR_PARAM_INVALID, "Invalid param count\r\nexp: AT+BLEDAATLEN=0,27");

        if (config.conn_index >10)
        {
            res = ATCMD_ERR_PARAM_INVALID;
        }
        else if ((config.pkt_data_len<LE_MIN_OCTETS) || (config.pkt_data_len>LE_MAX_OCTETS))
        {
            res = ATCMD_ERR_PARAM_INVALID;
        }
        if (res)
        {
            RETURN_IF_ERROR(1, ATCMD_ERR_PARAM_INVALID, "param invalid");
        }

        #if defined(AT_TYPE_BT)
        atcmd_ble_data_len_send(&config);
        #else
        atcmd_ble_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}

int atcmd_blesecparam(int type, char *params)
{
    int res;
    ble_sec_param_t config = {0};

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        int cnt = 0;
        if (params)
        {
            cnt = my_sscanf(params, "%hi%*[ ,]%hi%*[ ,]%hi%*[ ,]%hi%*[ ,]%hi ", &config.auth_req, &config.iocap, &config.key_size, &config.init_key, &config.rsp_key);
        }
        RETURN_IF_ERROR(cnt<5, ATCMD_ERR_PARAM_INVALID, "Invalid param count");

        #if defined(AT_TYPE_BT)
        atcmd_ble_sec_param_send(&config);
        #else
        atcmd_ble_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}

int atcmd_bleenc(int type, char *params)
{
    int res;
    ble_enc_t config = {0};

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        int cnt = 0;
        if(params)
        {
            cnt = my_sscanf(params, "%hi%*[ ,]%hi ", &config.conn_index, &config.sec_act);
        }
        RETURN_IF_ERROR(cnt<2, ATCMD_ERR_PARAM_INVALID, "Invalid param count");

        if ((config.conn_index > 10) || (config.sec_act > 4))
        {
            RETURN_IF_ERROR(1, ATCMD_ERR_PARAM_INVALID, "Invalid param");
        }

        #if defined(AT_TYPE_BT)
        atcmd_ble_enc_send(&config);
        #else
        atcmd_ble_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;
}

int ble_parse_key_replay(char *params, ble_key_reply_t *config)
{
    char *cur;
    char *next = params;
    int8_t token_idx = -1;

    if (!params)
    {
        return 0;
    }

    do
    {
        cur = atcmd_next_token(&next);
        token_idx++;

        switch (token_idx)
        {
            case 0: //conn_index
            {
                config->conn_index = atoi_ex(cur);
                if (config->conn_index > 10)
                {
                    return  ATCMD_ERR_PARAM_INVALID;
                }
                break;
            }
            case 1: //key
            {
                if (cur)
                {
                    //config->key = atoi_ex(cur);
                    memcpy(&config->key.ltk[0], cur, KEY_LEN);
                }
                break;
            }
            default:
                //CLOGI("%s %d\n", __func__, __LINE__);
                break;
        }
    } while(next);

    return 0;
}

int atcmd_blekeyreply(int type, char *params)
{
    int res;
    ble_key_reply_t config = {0};

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        res = ble_parse_key_replay(params, &config);

        if (res)
        {
            atcmd_rspdata("bleenc:%d", ATCMD_ERR_UNSPECIF);
            return ATCMD_ERROR;
        }

        #if defined(AT_TYPE_BT)
        atcmd_ble_key_reply_send(&config);
        #else
        atcmd_ble_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}


static int atcmd_paired_list(int type, char *params, uint8_t classic);

int atcmd_blenonsignaltx(int type, char *params)
{
    ls_err_t ret;
    uint8_t init = 0;

    //CLOGI("%s %d %d %s\n", __func__, __LINE__, type, params);

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        uint8_t channel = 0, data_len = 0, payload = 0, phy = 0, fhss = 0;
        int cnt = 0;
        if (params)
        {
            cnt = my_sscanf(params, "%hhi%*[ ,]%hhi%*[ ,]%hhi%*[ ,]%hhi%*[ ,]%hhi", &channel, &data_len, &payload, &phy, &fhss);
        }

        RETURN_IF_ERROR(cnt<5, ATCMD_ERR_PARAM_INVALID, "Invalid param count\r\nexp: AT+BLENONSIGNALTX=5,27,0,1,0, phy[1 2 3 4]");

        CLOGI("channel :%d", channel);
        CLOGI("data_len:%d", data_len);
        CLOGI("payload :%d", payload);
        CLOGI("phy     :%d", phy);
        CLOGI("fhss    :%d", fhss);

        #if defined(AT_TYPE_BT)
        atcmd_ble_nonsignal_tx_send(channel, data_len, payload, phy, fhss);
        #else
        atcmd_bt_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}


int atcmd_blenonsignalrx(int type, char *params)
{
    ls_err_t ret;
    uint8_t init = 0;

    //CLOGI("%s %d %d %s\n", __func__, __LINE__, type, params);

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        uint8_t channel = 0, phy = 0, mod_idx = 0, infinite_rx_mode = 0;
        int cnt = 0;

        if (params)
        {
            cnt = my_sscanf(params, "%hhi%*[ ,]%hhi%*[ ,]%hhi%*[ ,]%hhi", &channel, &phy, &mod_idx, &infinite_rx_mode);
        }

        RETURN_IF_ERROR(cnt<4, ATCMD_ERR_PARAM_INVALID, "Invalid param count\r\nexp: AT+BLENONSIGNALRX=5,1,0,0, phy[1 2 3 4]");

        CLOGI("channel         :%d", channel);
        CLOGI("phy             :%d", phy);
        CLOGI("mod_idx         :%d", mod_idx);
        CLOGI("infinite_rx_mode:%d", infinite_rx_mode);

        #if defined(AT_TYPE_BT)
        atcmd_ble_nonsignal_rx_send(channel, phy, mod_idx, infinite_rx_mode);
        #else
        atcmd_bt_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}

int atcmd_blenonsignalend(int type, char *params)
{
    ls_err_t ret;
    uint8_t init = 0;

    //CLOGI("%s %d %d %s\n", __func__, __LINE__, type, params);

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        #if defined(AT_TYPE_BT)
        atcmd_ble_nonsignal_end_send();
        #else
        atcmd_bt_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;
}


int atcmd_hbleadvstart(int type, char *params)
{
    ls_err_t ret;
    uint8_t mode = 0;

    //CLOGI("%s %d %d %s\n", __func__, __LINE__, type, params);

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        params = atcmd_next_token(&params);
        if (!params)
        {
            atcmd_rspdata("CWAUTOCONN:%d", -ATCMD_ERR_UNSPECIF);
            return ATCMD_ERROR;
        }
        mode = atoi(params);

        atcmd_hble_adv_start_send(mode);

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}
int atcmd_hbleadvstop(int type, char *params)
{
    ls_err_t ret;
    uint8_t init = 0;

    //CLOGI("%s %d %d %s\n", __func__, __LINE__, type, params);

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        atcmd_hble_adv_stop_send();
        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}



/// host

#endif // (BLE_HOST_PRESENT) && !defined(WCN_TYPE_BT_SINGLE)
// atcmd_hbtopen / atcmd_hbtclose are classic-BT host commands — keep compiled in both_single.
static int atcmd_pair_hex(char c)
{
    if(c >= '0' && c <= '9') return c - '0';
    if(c >= 'a' && c <= 'f') return c - 'a' + 10;
    if(c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int atcmd_paired_list(int type, char *params, uint8_t classic)
{
    atcmd_pair_req_t req = {0};
    req.classic = classic;

    if(type == ATCMD_PARAM)
    {
        atcmd_rspdata("%sPAIREDLIST: ? | =AA:BB:CC:DD:EE:FF | =all", classic ? "BT" : "BLE");
        return ATCMD_OK;
    }
    if(type == ATCMD_QUERY)
    {
        req.operation = ATCMD_PAIR_QUERY;
    }
    else if(type == ATCMD_EXEC)
    {
        /* A bare command or malformed address must never clear storage. */
        RETURN_IF_ERROR(params == NULL, ATCMD_ERR_PARAM_INVALID, "Missing address or all");
        while(*params == ' ' || *params == '\t') params++;
        size_t len = strlen(params);
        while(len && (params[len - 1] == ' ' || params[len - 1] == '\t')) len--;

        if(len == 3 && strncmp(params, "all", 3) == 0)
        {
            req.operation = ATCMD_PAIR_CLEAR;
        }
        else
        {
            RETURN_IF_ERROR(len != 17, ATCMD_ERR_PARAM_INVALID, "Invalid address");
            for(uint8_t i = 0; i < 6; i++)
            {
                int hi = atcmd_pair_hex(params[i * 3]);
                int lo = atcmd_pair_hex(params[i * 3 + 1]);
                RETURN_IF_ERROR(hi < 0 || lo < 0 || (i < 5 && params[i * 3 + 2] != ':'),
                                ATCMD_ERR_PARAM_INVALID, "Invalid address");
                /* AT addresses use conventional MSB-first notation. */
                req.addr[5 - i] = (uint8_t)((hi << 4) | lo);
            }
            req.operation = ATCMD_PAIR_DELETE;
        }
    }
    else
    {
        return ATCMD_UNKNOWN;
    }

    return atcmd_paired_list_send(&req) == LS_OK ? ATCMD_OK : ATCMD_ERROR;
}

#if (BLE_HOST_PRESENT) && !defined(WCN_TYPE_BT_SINGLE)
static int atcmd_blepairedlist(int type, char *params)
{
    return atcmd_paired_list(type, params, 0);
}
#endif

#if BT_STACK_PRESENT
static int atcmd_btpairedlist(int type, char *params)
{
    return atcmd_paired_list(type, params, 1);
}
#endif

int atcmd_hbtopen(int type, char *params)
{
    ls_err_t ret;
    uint8_t mode = 0;

    //CLOGI("%s %d %d %s\n", __func__, __LINE__, type, params);

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        params = atcmd_next_token(&params);
        if (!params)
        {
            atcmd_rspdata("CWAUTOCONN:%d", -ATCMD_ERR_UNSPECIF);
            return ATCMD_ERROR;
        }
        mode = atoi(params);

        atcmd_hbt_open_send(mode);

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}

int atcmd_hbtclose(int type, char *params)
{
    ls_err_t ret;
    uint8_t mode = 0;

    //CLOGI("%s %d %d %s\n", __func__, __LINE__, type, params);

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        params = atcmd_next_token(&params);
        if (!params)
        {
            atcmd_rspdata("CWAUTOCONN:%d", -ATCMD_ERR_UNSPECIF);
            return ATCMD_ERROR;
        }
        mode = atoi(params);

        atcmd_hbt_close_send(mode);

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}



#if (1) //(BT_EMB_PRESENT)
int atcmd_btinquiry(int type, char *params)
{
    int res;
    bt_inq_t config = {0};

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        uint32_t lap=0;
        int cnt = 0;
        if (params)
        {
            cnt = my_sscanf(params, "%i%*[ ,]%hhi%*[ ,]%hhi ", &lap, &config.inq_len, &config.nb_rsp);
        }
        RETURN_IF_ERROR(cnt<3, ATCMD_ERR_PARAM_INVALID, "Invalid param count\r\nexp: AT+BTINQUIRY=0x9e8b33,0x08,0x00");

        config.lap.A[0] = lap&0xFF;
        config.lap.A[1] = (lap&0xFF00)>>8;
        config.lap.A[2] = (lap&0xFF0000)>>16;

        CLOGI("lap %02x:%02x:%02x", config.lap.A[0], config.lap.A[1], config.lap.A[2]);
        CLOGI("inq_len:%d", config.inq_len);
        CLOGI("nb_rsp :%d", config.nb_rsp);

        #if (defined(AT_TYPE_BT) && BT_EMB_PRESENT)
        atcmd_bt_inquiry_send(&config);
        #else
        atcmd_bt_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}

int atcmd_btscan(int type, char *params)
{
    ls_err_t ret;
    uint8_t enable = 0;

    //CLOGI("%s %d %d %s\n", __func__, __LINE__, type, params);

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        params = atcmd_next_token(&params);
        if (!params)
        {
            atcmd_rspdata("CWAUTOCONN:%d", -ATCMD_ERR_UNSPECIF);
            return ATCMD_ERROR;
        }
        enable = atoi(params);

        #if (defined(AT_TYPE_BT) && BT_EMB_PRESENT)
        atcmd_bt_scan_send(enable);
        #else
        atcmd_bt_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}

int atcmd_btdutmode(int type, char *params)
{
    ls_err_t ret;
    uint8_t enable = 0;

    //CLOGI("%s %d %d %s\n", __func__, __LINE__, type, params);

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        params = atcmd_next_token(&params);
        if (!params)
        {
            atcmd_rspdata("CWAUTOCONN:%d", -ATCMD_ERR_UNSPECIF);
            return ATCMD_ERROR;
        }
        enable = atoi(params);

        #if (defined(AT_TYPE_BT) && BT_EMB_PRESENT)
        atcmd_bt_dutmode_send(enable);
        #else
        atcmd_bt_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}

int atcmd_btconn(int type, char *params)
{
    int res;
    bt_conn_t config = {0};

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        int cnt = 0;
        if (params)
        {
            cnt = my_sscanf(params, "%hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx%*[ ,]%hi%*[ ,]%hhi%*[ ,]%hi%*[ ,]%hhi ", &config.bd_addr.addr[0],&config.bd_addr.addr[1],&config.bd_addr.addr[2],
                              &config.bd_addr.addr[3],&config.bd_addr.addr[4],&config.bd_addr.addr[5],&config.pkt_type, &config.page_scan_rep_mode, &config.clk_off, &config.switch_en);
        }
        RETURN_IF_ERROR(cnt<10, ATCMD_ERR_PARAM_INVALID, "Invalid param count\r\nexp: AT+BTCONN=11:22:33:78:9a:bc,0x18CC,0,0,0");

        CLOGI("atcmd_btconn MAC %02x:%02x:%02x:%02x:%02x:%02x", config.bd_addr.addr[0], config.bd_addr.addr[1], config.bd_addr.addr[2],config.bd_addr.addr[3],config.bd_addr.addr[4],config.bd_addr.addr[5]);
        CLOGI("pkt_type          :%d", config.pkt_type);
        CLOGI("page_scan_rep_mode:%d", config.page_scan_rep_mode);
        CLOGI("clk_off           :%d", config.clk_off);
        CLOGI("switch_en         :%d", config.switch_en);

        #if (defined(AT_TYPE_BT) && BT_EMB_PRESENT)
        atcmd_bt_conn_send(&config);
        #else
        atcmd_bt_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}

int atcmd_btdisconn(int type, char *params)
{
    int res;
    bt_disconn_t config = {0};

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        int cnt = 0;
        if (params)
        {
            cnt = my_sscanf(params, "%hhi%*[ ,]%hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx ", &config.addr_type, &config.remote_addr.addr[0], &config.remote_addr.addr[1],
                                                                 &config.remote_addr.addr[2], &config.remote_addr.addr[3],&config.remote_addr.addr[4],&config.remote_addr.addr[5]);
        }
        RETURN_IF_ERROR(cnt<7, ATCMD_ERR_PARAM_INVALID, "Invalid param count\r\nexp: AT+BTDISCONN=0,11:22:33:78:9a:bc");
        CLOGI("addr_type:%d", config.addr_type);
        CLOGI("atcmd_btdisconn MAC %02x:%02x:%02x:%02x:%02x:%02x", config.remote_addr.addr[0], config.remote_addr.addr[1], config.remote_addr.addr[2],config.remote_addr.addr[3],config.remote_addr.addr[4],config.remote_addr.addr[5]);

        #if (defined(AT_TYPE_BT) && BT_EMB_PRESENT)
        atcmd_bt_disconn_send(&config);
        #else
        atcmd_bt_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}

int atcmd_btnonsignaltx(int type, char *params)
{
    int res;
    bt_non_signal_tx_t config = {0};

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        int cnt = 0;
        if (params)
        {
            cnt = my_sscanf(params, "%hhi%*[ ,]%hi%*[ ,]%hhi%*[ ,]%hhi%*[ ,]%hhi%*[ ,]%hhi%*[ ,]%hhi ", &config.pkt_type, &config.pkt_len, &config.pkt_per, &config.pattern, &config.tx_ch, &config.tx_power, &config.tx_value);
        }
        RETURN_IF_ERROR(cnt<7, ATCMD_ERR_PARAM_INVALID, "Invalid param count\r\nexp: AT+BTNONSIGNALTX=0x04,20,1,0,5,0,0");

        if ((config.pattern > 8) || (config.tx_ch > 78))
        {
            RETURN_IF_ERROR(1, ATCMD_ERR_PARAM_INVALID, "Invalid param");
        }

        CLOGI("pkt_type:%d", config.pkt_type);
        CLOGI("pkt_len :%d", config.pkt_len);
        CLOGI("pkt_per :%d", config.pkt_per);
        CLOGI("pattern :%d", config.pattern);
        CLOGI("tx_ch   :%d", config.tx_ch);
        CLOGI("tx_power:%d", config.tx_power);
        CLOGI("tx_value:%d", config.tx_value);

        #if (defined(AT_TYPE_BT) && BT_EMB_PRESENT)
        atcmd_bt_non_signal_tx_send(&config);
        #else
        atcmd_bt_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}

int atcmd_btnonsignalrx(int type, char *params)
{
    int res;
    bt_non_signal_rx_t config = {0};
    uint8_t rx_ch,  pkt_type, infinite_mode;

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        int cnt = 0;
        if (params)
        {
            cnt = my_sscanf(params, "%hhi%*[ ,]%hhi%*[ ,]%hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx%*[ ,]%hhi ", &rx_ch, &pkt_type, &config.peer_bd_addr.addr[0],&config.peer_bd_addr.addr[1],
                                                             &config.peer_bd_addr.addr[2],&config.peer_bd_addr.addr[3], &config.peer_bd_addr.addr[4],&config.peer_bd_addr.addr[5], &config.infinite_mode);
        }

        RETURN_IF_ERROR(cnt<9, ATCMD_ERR_PARAM_INVALID, "Invalid param count\r\nexp: AT+BTNONSIGNALRX=5,4,11:22:33:78:9a:bc,0");
        config.rx_ch = rx_ch;
        config.pkt_type = pkt_type;

        CLOGI("rx_ch        :%d", config.rx_ch);
        CLOGI("pkt_type     :%d", config.pkt_type);
        CLOGI("infinite_mode:%d", config.infinite_mode);

        CLOGI("MAC %02x:%02x:%02x:%02x:%02x:%02x", config.peer_bd_addr.addr[0], config.peer_bd_addr.addr[1], config.peer_bd_addr.addr[2],config.peer_bd_addr.addr[3],config.peer_bd_addr.addr[4],config.peer_bd_addr.addr[5]);

        #if (defined(AT_TYPE_BT) && BT_EMB_PRESENT)
        atcmd_bt_non_signal_rx_send(&config);
        #else
        atcmd_bt_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;
}

int atcmd_btnonsignaldisable(int type, char *params)
{
    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {

        #if (defined(AT_TYPE_BT) && BT_EMB_PRESENT)
        atcmd_bt_non_signal_disable_send();
        #else
        atcmd_bt_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;
}

int atcmd_btnonsignalrxgetdata(int type, char *params)
{

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        #if (defined(AT_TYPE_BT) && BT_EMB_PRESENT)
        atcmd_bt_non_signal_rx_get_data_send();
        #else
        atcmd_bt_not_support();
        #endif
        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}

#if BT_MUSIC_SOURCE_SEND_DUMMY
int atcmd_btmusicdummystart(int type, char *params)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

    (void)params;

    if (type != ATCMD_EXEC)
    {
        return ATCMD_UNKNOWN;
    }

    RETURN_IF_ERROR((stack_env->bt_open != BT_STATE_OPENED) ||
                    (stack_env->bt_classic_a2dp_connected != 1),
                    ATCMD_ERR_UNSPECIF,
                    "BTMUSICDUMMYSTART:FAIL");

    atcmd_bt_music_dummy_start_send();
    atcmd_rspdata("BTMUSICDUMMYSTART:OK");
    return ATCMD_OK;
}

int atcmd_btmusicdummystop(int type, char *params)
{
    (void)params;

    if (type != ATCMD_EXEC)
    {
        return ATCMD_UNKNOWN;
    }

    atcmd_bt_music_dummy_stop_send();
    atcmd_rspdata("BTMUSICDUMMYSTOP:OK");
    return ATCMD_OK;
}
#endif

#if BT_HFP_CALL_SOURCE_DUMMY
static uint8_t atcmd_bthfpdummy_is_ready(void)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

    return ((stack_env->bt_open == BT_STATE_OPENED) &&
            (stack_env->bt_classic_hfp_connected == 1));
}

int atcmd_bthfpdummyring(int type, char *params)
{
    (void)params;

    if (type != ATCMD_EXEC)
    {
        return ATCMD_UNKNOWN;
    }

    RETURN_IF_ERROR(!atcmd_bthfpdummy_is_ready(),
                    ATCMD_ERR_UNSPECIF,
                    "BTHFPDUMMYRING:FAIL");

    RETURN_IF_ERROR(!atcmd_bt_hfp_dummy_ring_send(),
                    ATCMD_ERR_UNSPECIF, "BTHFPDUMMYRING:FAIL");
    atcmd_rspdata("BTHFPDUMMYRING:OK");
    return ATCMD_OK;
}

int atcmd_bthfpdummyanswer(int type, char *params)
{
    (void)params;

    if (type != ATCMD_EXEC)
    {
        return ATCMD_UNKNOWN;
    }

    RETURN_IF_ERROR(!atcmd_bthfpdummy_is_ready(),
                    ATCMD_ERR_UNSPECIF,
                    "BTHFPDUMMYANSWER:FAIL");

    RETURN_IF_ERROR(!atcmd_bt_hfp_dummy_answer_send(),
                    ATCMD_ERR_UNSPECIF, "BTHFPDUMMYANSWER:FAIL");
    atcmd_rspdata("BTHFPDUMMYANSWER:OK");
    return ATCMD_OK;
}

int atcmd_bthfpdummyhangup(int type, char *params)
{
    (void)params;

    if (type != ATCMD_EXEC)
    {
        return ATCMD_UNKNOWN;
    }

    RETURN_IF_ERROR(!atcmd_bthfpdummy_is_ready(),
                    ATCMD_ERR_UNSPECIF,
                    "BTHFPDUMMYHANGUP:FAIL");

    RETURN_IF_ERROR(!atcmd_bt_hfp_dummy_hangup_send(),
                    ATCMD_ERR_UNSPECIF, "BTHFPDUMMYHANGUP:FAIL");
    atcmd_rspdata("BTHFPDUMMYHANGUP:OK");
    return ATCMD_OK;
}
#endif

#if BT_STACK_PRESENT && BT_CALL_PRESENT
/* AT OK below means that a request was queued, not accepted by the peer. */
static uint8_t atcmd_bthfp_is_ready(uint8_t conidx)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

    return ((stack_env->bt_open == BT_STATE_OPENED) &&
            (stack_env->bt_classic_hfp_connected == 1) &&
            (stack_env->bt_classic_conidx == conidx));
}

static int atcmd_bthfp_parse_value(int type, char *params, bt_at_hfp_value_t *config)
{
    int cnt;
    int conidx;
    int value;

    if(type != ATCMD_EXEC || params == NULL)
    {
        return 0;
    }

    cnt = my_sscanf(params, "%i%*[ ,]%i", &conidx, &value);
    if(cnt != 2 || conidx < 0 || conidx > UINT8_MAX || value < 0 || value > UINT8_MAX)
    {
        return 0;
    }
    config->conidx = (uint8_t)conidx;
    config->value = (uint8_t)value;
    return 1;
}

int atcmd_bthfpcallin(int type, char *params)
{
    bt_at_hfp_value_t config = {0};

    RETURN_IF_ERROR(!atcmd_bthfp_parse_value(type, params, &config),
                    ATCMD_ERR_PARAM_INVALID,
                    "Invalid param\r\nexp: AT+BTHFPCALLIN=0,0");
    RETURN_IF_ERROR(!atcmd_bthfp_is_ready(config.conidx), ATCMD_ERR_UNSPECIF,
                    "BTHFPCALLIN:FAIL");

    RETURN_IF_ERROR(!atcmd_bt_hfp_call_in_send(&config),
                    ATCMD_ERR_UNSPECIF, "BTHFPCALLIN:FAIL");
    atcmd_rspdata("BTHFPCALLIN:OK");
    return ATCMD_OK;
}

int atcmd_bthfpcallstart(int type, char *params)
{
    bt_at_hfp_value_t config = {0};

    RETURN_IF_ERROR(!atcmd_bthfp_parse_value(type, params, &config),
                    ATCMD_ERR_PARAM_INVALID,
                    "Invalid param\r\nexp: AT+BTHFPCALLSTART=0,0");
    RETURN_IF_ERROR(!atcmd_bthfp_is_ready(config.conidx), ATCMD_ERR_UNSPECIF,
                    "BTHFPCALLSTART:FAIL");

    RETURN_IF_ERROR(!atcmd_bt_hfp_call_start_send(&config),
                    ATCMD_ERR_UNSPECIF, "BTHFPCALLSTART:FAIL");
    atcmd_rspdata("BTHFPCALLSTART:OK");
    return ATCMD_OK;
}

int atcmd_bthfpcallend(int type, char *params)
{
    bt_at_hfp_value_t config = {0};

    RETURN_IF_ERROR(!atcmd_bthfp_parse_value(type, params, &config),
                    ATCMD_ERR_PARAM_INVALID,
                    "Invalid param\r\nexp: AT+BTHFPCALLEND=0,0");
    RETURN_IF_ERROR(!atcmd_bthfp_is_ready(config.conidx), ATCMD_ERR_UNSPECIF,
                    "BTHFPCALLEND:FAIL");

    RETURN_IF_ERROR(!atcmd_bt_hfp_call_end_send(&config),
                    ATCMD_ERR_UNSPECIF, "BTHFPCALLEND:FAIL");
    atcmd_rspdata("BTHFPCALLEND:OK");
    return ATCMD_OK;
}

int atcmd_bthfpring(int type, char *params)
{
    uint8_t enable = 0;
    int cnt;

    if(type != ATCMD_EXEC)
    {
        return ATCMD_UNKNOWN;
    }

    cnt = my_sscanf(params, "%hhi", &enable);
    RETURN_IF_ERROR((cnt != 1) || (enable > 1),
                    ATCMD_ERR_PARAM_INVALID,
                    "Invalid param\r\nexp: AT+BTHFPRING=1");

    atcmd_bt_hfp_ring_send(enable);
    atcmd_rspdata("BTHFPRING:OK");
    return ATCMD_OK;
}

int atcmd_bthfpsco(int type, char *params)
{
    bt_at_hfp_sco_t config = {0};
    int cnt;

    if(type != ATCMD_EXEC)
    {
        return ATCMD_UNKNOWN;
    }

    cnt = my_sscanf(params, "%hhi%*[ ,]%hhi%*[ ,]%hhi",
                    &config.conidx, &config.enable, &config.value);
    RETURN_IF_ERROR((cnt != 3) ||
                    (config.enable > 1) ||
                    (config.enable && (config.value > HFP_MEDIA_CODEC_SCO)),
                    ATCMD_ERR_PARAM_INVALID,
                    "Invalid param\r\nexp: AT+BTHFPSCO=0,1,2");
    RETURN_IF_ERROR(!atcmd_bthfp_is_ready(config.conidx), ATCMD_ERR_UNSPECIF,
                    "BTHFPSCO:FAIL");

    RETURN_IF_ERROR(!atcmd_bt_hfp_sco_send(&config),
                    ATCMD_ERR_UNSPECIF, "BTHFPSCO:FAIL");
    atcmd_rspdata("BTHFPSCO:OK");
    return ATCMD_OK;
}

int atcmd_bthfpcodec(int type, char *params)
{
    bt_at_hfp_value_t config = {0};

    RETURN_IF_ERROR(!atcmd_bthfp_parse_value(type, params, &config) ||
                    (config.value > HFP_MEDIA_CODEC_SCO),
                    ATCMD_ERR_PARAM_INVALID,
                    "Invalid param\r\nexp: AT+BTHFPCODEC=0,2");
    RETURN_IF_ERROR(!atcmd_bthfp_is_ready(config.conidx), ATCMD_ERR_UNSPECIF,
                    "BTHFPCODEC:FAIL");

    RETURN_IF_ERROR(!atcmd_bt_hfp_codec_send(&config),
                    ATCMD_ERR_UNSPECIF, "BTHFPCODEC:FAIL");
    atcmd_rspdata("BTHFPCODEC:OK");
    return ATCMD_OK;
}

int atcmd_bthfpdtmf(int type, char *params)
{
    bt_at_hfp_value_t config = {0};

    /* The HFP API accepts digits 0..9 and STAR/SHARP enums, not ASCII. */
    RETURN_IF_ERROR(!atcmd_bthfp_parse_value(type, params, &config) ||
                    (config.value > 9 && config.value != BT_HF_DTMF_STAR &&
                     config.value != BT_HF_DTMF_SHARP),
                    ATCMD_ERR_PARAM_INVALID,
                    "Invalid param\r\nexp: AT+BTHFPDTMF=0,1 (0-9,19=*,20=#)");
    RETURN_IF_ERROR(!atcmd_bthfp_is_ready(config.conidx), ATCMD_ERR_UNSPECIF,
                    "BTHFPDTMF:FAIL");

    RETURN_IF_ERROR(!atcmd_bt_hfp_dtmf_send(&config),
                    ATCMD_ERR_UNSPECIF, "BTHFPDTMF:FAIL");
    atcmd_rspdata("BTHFPDTMF:OK");
    return ATCMD_OK;
}

int atcmd_bthfpvr(int type, char *params)
{
    bt_at_hfp_value_t config = {0};

    RETURN_IF_ERROR(!atcmd_bthfp_parse_value(type, params, &config) ||
                    (config.value > 1),
                    ATCMD_ERR_PARAM_INVALID,
                    "Invalid param\r\nexp: AT+BTHFPVR=0,1");
    RETURN_IF_ERROR(!atcmd_bthfp_is_ready(config.conidx), ATCMD_ERR_UNSPECIF,
                    "BTHFPVR:FAIL");

    RETURN_IF_ERROR(!atcmd_bt_hfp_vr_send(&config),
                    ATCMD_ERR_UNSPECIF, "BTHFPVR:FAIL");
    atcmd_rspdata("BTHFPVR:OK");
    return ATCMD_OK;
}

int atcmd_bthfpchld(int type, char *params)
{
    bt_at_hfp_value_t config = {0};

    RETURN_IF_ERROR(!atcmd_bthfp_parse_value(type, params, &config),
                    ATCMD_ERR_PARAM_INVALID,
                    "Invalid param\r\nexp: AT+BTHFPCHLD=0,2");
    RETURN_IF_ERROR(!atcmd_bthfp_is_ready(config.conidx), ATCMD_ERR_UNSPECIF,
                    "BTHFPCHLD:FAIL");

    RETURN_IF_ERROR(!atcmd_bt_hfp_chld_send(&config),
                    ATCMD_ERR_UNSPECIF, "BTHFPCHLD:FAIL");
    atcmd_rspdata("BTHFPCHLD:OK");
    return ATCMD_OK;
}

int atcmd_bthfpnrec(int type, char *params)
{
    bt_at_hfp_value_t config = {0};

    RETURN_IF_ERROR(!atcmd_bthfp_parse_value(type, params, &config) ||
                    (config.value > 1),
                    ATCMD_ERR_PARAM_INVALID,
                    "Invalid param\r\nexp: AT+BTHFPNREC=0,0");
    RETURN_IF_ERROR(!atcmd_bthfp_is_ready(config.conidx), ATCMD_ERR_UNSPECIF,
                    "BTHFPNREC:FAIL");

    RETURN_IF_ERROR(!atcmd_bt_hfp_nrec_send(&config),
                    ATCMD_ERR_UNSPECIF, "BTHFPNREC:FAIL");
    atcmd_rspdata("BTHFPNREC:OK");
    return ATCMD_OK;
}

int atcmd_bthfpvol(int type, char *params)
{
    bt_at_hfp_value_t config = {0};

    RETURN_IF_ERROR(!atcmd_bthfp_parse_value(type, params, &config) ||
                    (config.value > 15),
                    ATCMD_ERR_PARAM_INVALID,
                    "Invalid param\r\nexp: AT+BTHFPVOL=0,8");
    RETURN_IF_ERROR(!atcmd_bthfp_is_ready(config.conidx), ATCMD_ERR_UNSPECIF,
                    "BTHFPVOL:FAIL");

    RETURN_IF_ERROR(!atcmd_bt_hfp_volume_send(&config),
                    ATCMD_ERR_UNSPECIF, "BTHFPVOL:FAIL");
    atcmd_rspdata("BTHFPVOL:OK");
    return ATCMD_OK;
}

static int atcmd_bthfp_volume_step(int type, char *params, uint8_t up)
{
    bt_at_hfp_value_t config = {0};
    int cnt;

    if(type != ATCMD_EXEC)
    {
        return ATCMD_UNKNOWN;
    }

    cnt = my_sscanf(params, "%hhi", &config.conidx);
    if(up)
    {
        RETURN_IF_ERROR(cnt != 1, ATCMD_ERR_PARAM_INVALID,
                        "Invalid param\r\nexp: AT+BTHFPVOLUP=0");
        RETURN_IF_ERROR(!atcmd_bthfp_is_ready(config.conidx), ATCMD_ERR_UNSPECIF,
                        "BTHFPVOLUP:FAIL");
        RETURN_IF_ERROR(!atcmd_bt_hfp_volume_up_send(&config),
                        ATCMD_ERR_UNSPECIF, "BTHFPVOLUP:FAIL");
        atcmd_rspdata("BTHFPVOLUP:OK");
    }
    else
    {
        RETURN_IF_ERROR(cnt != 1, ATCMD_ERR_PARAM_INVALID,
                        "Invalid param\r\nexp: AT+BTHFPVOLDOWN=0");
        RETURN_IF_ERROR(!atcmd_bthfp_is_ready(config.conidx), ATCMD_ERR_UNSPECIF,
                        "BTHFPVOLDOWN:FAIL");
        RETURN_IF_ERROR(!atcmd_bt_hfp_volume_down_send(&config),
                        ATCMD_ERR_UNSPECIF, "BTHFPVOLDOWN:FAIL");
        atcmd_rspdata("BTHFPVOLDOWN:OK");
    }
    return ATCMD_OK;
}

int atcmd_bthfpvolup(int type, char *params)
{
    return atcmd_bthfp_volume_step(type, params, 1);
}

int atcmd_bthfpvoldown(int type, char *params)
{
    return atcmd_bthfp_volume_step(type, params, 0);
}
#endif

#if BT_STACK_PRESENT && BT_MUSIC_PRESENT
static uint8_t atcmd_btavrcp_is_ready(uint8_t conidx)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

    return ((stack_env->bt_open == BT_STATE_OPENED) &&
            (stack_env->bt_classic_connected == 1) &&
            (stack_env->bt_classic_avrcp_connected == 1) &&
            (stack_env->bt_classic_conidx == conidx));
}

/* Parse a bounded decimal or hexadecimal value without libc conversion. */
static uint8_t atcmd_bt_parse_u32(char **param, uint32_t max, uint32_t *value)
{
    char *p = *param;
    uint32_t base = 10;
    uint32_t parsed = 0;
    uint8_t digit;
    char *digits;

    while(*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' ||
          *p == '\v' || *p == '\f') p++;
    if(*p == '0' && (p[1] == 'x' || p[1] == 'X'))
    {
        base = 16;
        p += 2;
    }
    if(*p == '-' || *p == '+') return 0;
    digits = p;
    if(*p == '\0') return 0;
    while(*p != '\0')
    {
        if(*p >= '0' && *p <= '9') digit = (uint8_t)(*p - '0');
        else if(*p >= 'a' && *p <= 'f') digit = (uint8_t)(*p - 'a' + 10);
        else if(*p >= 'A' && *p <= 'F') digit = (uint8_t)(*p - 'A' + 10);
        else break;
        if(digit >= base || digit > max || parsed > (max - digit) / base) return 0;
        parsed = parsed * base + digit;
        p++;
    }
    if(p == digits) return 0;
    *param = p;
    *value = parsed;
    return 1;
}

/* Parse before narrowing to uint8_t; reject overflow and trailing garbage. */
static uint8_t atcmd_btavdtpflowctrl_parse(char *params, uint8_t *conidx, uint8_t *hold)
{
    uint32_t value;

    if(params == NULL || !atcmd_bt_parse_u32(&params, 0xffffffffU, &value) ||
       value < BLE_CONNECTION_MAX ||
       value >= BLE_CONNECTION_MAX + MAX_NB_ACTIVE_ACL)
    {
        return 0;
    }
    *conidx = (uint8_t)value;
    while(*params == ' ' || *params == '\t' || *params == '\r' ||
          *params == '\n') params++;
    if(*params++ != ',') return 0;
    if(!atcmd_bt_parse_u32(&params, 1, &value)) return 0;
    *hold = (uint8_t)value;
    while(*params == ' ' || *params == '\t' || *params == '\r' ||
          *params == '\n') params++;
    return *params == '\0';
}

/* Manual RX gate, independent of automatic AVDTP buffer-limit protection.
 * All stack access runs in the BT task, including the completion response.
 */
static int atcmd_btavdtpflowctrl(int type, char *params)
{
    uint8_t conidx = 0;
    uint8_t hold = 0;

    if(type == ATCMD_PARAM)
    {
        atcmd_rspdata("BTAVDTPFLOWCTRL=<conidx>,<hold:0|1>");
        return ATCMD_OK;
    }
    if(type != ATCMD_EXEC)
    {
        return ATCMD_UNKNOWN;
    }

    RETURN_IF_ERROR(!atcmd_btavdtpflowctrl_parse(params, &conidx, &hold),
                    ATCMD_ERR_PARAM_INVALID,
                    "Invalid param\r\nexp: AT+BTAVDTPFLOWCTRL=%u,0|1",
                    BLE_CONNECTION_MAX);
    RETURN_IF_ERROR(!atcmd_bt_avdtp_flow_ctrl_send(conidx, hold),
                    ATCMD_ERR_UNSPECIF, "BTAVDTPFLOWCTRL:QUEUE_FAIL");
    return ATCMD_OK;
}

static int atcmd_btavrcp_parse_value(int type, char *params, bt_at_avrcp_value_t *config)
{
    int cnt;

    if(type != ATCMD_EXEC)
    {
        return 0;
    }

    cnt = my_sscanf(params, "%hhi%*[ ,]%hhi", &config->conidx, &config->value);
    return (cnt == 2);
}

int atcmd_btavrcpcap(int type, char *params)
{
    uint8_t conidx = 0;
    int cnt;

    if(type != ATCMD_EXEC)
    {
        return ATCMD_UNKNOWN;
    }

    cnt = my_sscanf(params, "%hhi", &conidx);
    RETURN_IF_ERROR(cnt != 1, ATCMD_ERR_PARAM_INVALID,
                    "Invalid param\r\nexp: AT+BTAVRCPCAP=0");
    RETURN_IF_ERROR(!atcmd_btavrcp_is_ready(conidx), ATCMD_ERR_UNSPECIF,
                    "BTAVRCPCAP:FAIL");

    atcmd_bt_avrcp_cap_send(conidx);
    atcmd_rspdata("BTAVRCPCAP:OK");
    return ATCMD_OK;
}

int atcmd_btavrcpvol(int type, char *params)
{
    bt_at_avrcp_value_t config = {0};

    RETURN_IF_ERROR(!atcmd_btavrcp_parse_value(type, params, &config) ||
                    (config.value > 0x7f), ATCMD_ERR_PARAM_INVALID,
                    "Invalid param\r\nexp: AT+BTAVRCPVOL=0,64");
    RETURN_IF_ERROR(!atcmd_btavrcp_is_ready(config.conidx), ATCMD_ERR_UNSPECIF,
                    "BTAVRCPVOL:FAIL");

    atcmd_bt_avrcp_volume_send(&config);
    atcmd_rspdata("BTAVRCPVOL:OK");
    return ATCMD_OK;
}

int atcmd_btavrcplocalvol(int type, char *params)
{
    bt_at_avrcp_value_t config = {0};

    RETURN_IF_ERROR(!atcmd_btavrcp_parse_value(type, params, &config) ||
                    (config.value > 0x7f), ATCMD_ERR_PARAM_INVALID,
                    "Invalid param\r\nexp: AT+BTAVRCPLOCALVOL=0,64");
    RETURN_IF_ERROR(!atcmd_btavrcp_is_ready(config.conidx), ATCMD_ERR_UNSPECIF,
                    "BTAVRCPLOCALVOL:FAIL");

    atcmd_bt_avrcp_local_volume_send(&config);
    atcmd_rspdata("BTAVRCPLOCALVOL:OK");
    return ATCMD_OK;
}

int atcmd_btavrcpkey(int type, char *params)
{
    bt_at_avrcp_key_t config = {0};
    int cnt;

    if(type != ATCMD_EXEC)
    {
        return ATCMD_UNKNOWN;
    }

    cnt = my_sscanf(params, "%hhi%*[ ,]%hhi%*[ ,]%hhi%*[ ,]%hhi",
                    &config.conidx, &config.key_type, &config.key_id, &config.key_value);
    RETURN_IF_ERROR((cnt != 4) || (config.key_type > BT_AVRCP_KEY_PRESS_RELEASE),
                    ATCMD_ERR_PARAM_INVALID,
                    "Invalid param\r\nexp: AT+BTAVRCPKEY=0,0,0x44,0");
    RETURN_IF_ERROR(!atcmd_btavrcp_is_ready(config.conidx), ATCMD_ERR_UNSPECIF,
                    "BTAVRCPKEY:FAIL");

    atcmd_bt_avrcp_key_send(&config);
    atcmd_rspdata("BTAVRCPKEY:OK");
    return ATCMD_OK;
}

int atcmd_btavrcpnotify(int type, char *params)
{
    bt_at_avrcp_value_t config = {0};

    RETURN_IF_ERROR(!atcmd_btavrcp_parse_value(type, params, &config) ||
                    (config.value < BT_AVRCP_NOTIFI_PLAYBACK_STATUS_CHANGED) ||
                    (config.value > BT_AVRCP_NOTIFI_VOLUME_CHANGED),
                    ATCMD_ERR_PARAM_INVALID,
                    "Invalid param\r\nexp: AT+BTAVRCPNOTIFY=0,0x0d");
    RETURN_IF_ERROR(!atcmd_btavrcp_is_ready(config.conidx), ATCMD_ERR_UNSPECIF,
                    "BTAVRCPNOTIFY:FAIL");

    atcmd_bt_avrcp_notify_send(&config);
    atcmd_rspdata("BTAVRCPNOTIFY:OK");
    return ATCMD_OK;
}

int atcmd_btavrcpplay(int type, char *params)
{
    bt_at_avrcp_value_t config = {0};

    RETURN_IF_ERROR(!atcmd_btavrcp_parse_value(type, params, &config) ||
                    ((config.value > BT_AVRCP_PLAYBACK_STATUS_REV_SEEK) &&
                     (config.value != BT_AVRCP_PLAYBACK_STATUS_ERROR)),
                    ATCMD_ERR_PARAM_INVALID,
                    "Invalid param\r\nexp: AT+BTAVRCPPLAY=0,1");
    RETURN_IF_ERROR(!atcmd_btavrcp_is_ready(config.conidx), ATCMD_ERR_UNSPECIF,
                    "BTAVRCPPLAY:FAIL");

    atcmd_bt_avrcp_play_status_send(&config);
    atcmd_rspdata("BTAVRCPPLAY:OK");
    return ATCMD_OK;
}

static int atcmd_btavrcp_key_command(int type, char *params, uint8_t key_id,
                                     const char *name)
{
    bt_at_avrcp_key_t config = {0};
    int cnt;

    if(type != ATCMD_EXEC)
    {
        return ATCMD_UNKNOWN;
    }

    cnt = my_sscanf(params, "%hhi", &config.conidx);
    RETURN_IF_ERROR(cnt != 1, ATCMD_ERR_PARAM_INVALID,
                    "Invalid param\r\nexp: AT+BTAVRCP%s=<conidx>", name);
    RETURN_IF_ERROR(!atcmd_btavrcp_is_ready(config.conidx), ATCMD_ERR_UNSPECIF,
                    "BTAVRCP%s:FAIL", name);

    /* A single press is auto-released by the AVRCP controller. */
    config.key_type = BT_AVRCP_KEY_PRESS_SINGLE;
    config.key_id = key_id;
    config.key_value = 0;
    atcmd_bt_avrcp_key_send(&config);
    atcmd_rspdata("BTAVRCP%s:OK", name);
    return ATCMD_OK;
}

int atcmd_btavrcpplaycmd(int type, char *params)
{
    return atcmd_btavrcp_key_command(type, params, BT_AVRCP_KEY_ID_PLAY, "PLAYCMD");
}

int atcmd_btavrcppausecmd(int type, char *params)
{
    return atcmd_btavrcp_key_command(type, params, BT_AVRCP_KEY_ID_PAUSE, "PAUSECMD");
}

int atcmd_btavrcpnextcmd(int type, char *params)
{
    return atcmd_btavrcp_key_command(type, params, BT_AVRCP_KEY_ID_FORWARD, "NEXTCMD");
}

int atcmd_btavrcpprevcmd(int type, char *params)
{
    return atcmd_btavrcp_key_command(type, params, BT_AVRCP_KEY_ID_BACKWARD, "PREVCMD");
}

int atcmd_btavrcpmeta(int type, char *params)
{
    bt_at_avrcp_value_t config = {0};

    RETURN_IF_ERROR(!atcmd_btavrcp_parse_value(type, params, &config) ||
                    (config.value < BT_AVRCP_META_GET_CAPABILITIES_INFO) ||
                    (config.value > BT_AVRCP_META_GET_ELEMENT_ATTRIBUTE_INFO),
                    ATCMD_ERR_PARAM_INVALID,
                    "Invalid param\r\nexp: AT+BTAVRCPMETA=0,0x10");
    RETURN_IF_ERROR(!atcmd_btavrcp_is_ready(config.conidx), ATCMD_ERR_UNSPECIF,
                    "BTAVRCPMETA:FAIL");

    atcmd_bt_avrcp_meta_send(&config);
    atcmd_rspdata("BTAVRCPMETA:OK");
    return ATCMD_OK;
}
#endif
#endif

int atcmd_bdaddr(int type, char *params)
{
    struct out_bd_addr lc_bd_addr;

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        int cnt = 0;
        uint8_t nvs_ret;
        if (params)
        {
            cnt = my_sscanf(params, "%hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx%*1[:]%hhx", &lc_bd_addr.addr[0],&lc_bd_addr.addr[1],
                         &lc_bd_addr.addr[2],&lc_bd_addr.addr[3], &lc_bd_addr.addr[4],&lc_bd_addr.addr[5]);
        }

        RETURN_IF_ERROR(cnt<6, ATCMD_ERR_PARAM_INVALID, "Invalid param count\r\nexp: AT+BDADDR=11:22:33:78:9a:bc");

        atcmd_bt_set_bd_addr(lc_bd_addr.addr);

        nvs_ret = bt_stack_nvs_set(NVS_ID_BD_ADDRESS, GAP_BD_ADDR_LEN, lc_bd_addr.addr);
        if (nvs_ret != NVDS_OK)
        {
            uint8_t cur_addr[GAP_BD_ADDR_LEN];
            uint8_t cur_len = GAP_BD_ADDR_LEN;
            if ((bt_stack_nvs_get(NVS_ID_BD_ADDRESS, &cur_len, cur_addr) == NVDS_OK)
                        && (cur_len == GAP_BD_ADDR_LEN)
                        && (memcmp(cur_addr, lc_bd_addr.addr, GAP_BD_ADDR_LEN) == 0))
            {
                nvs_ret = NVDS_OK;
            }
        }

        if (nvs_ret != NVDS_OK)
        {
            atcmd_rspdata("BDADDR: applied, save to nvs failed(%d)", nvs_ret);
            return ATCMD_ERROR;
        }

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        bt_ctrl_rsp_t rsp;

        if (LS_OK == BT_CTRL_GET(BT_AT_BT_GET_BD_ADDR_CMD, rsp))
        {
            atcmd_rspdata("BT MAC: %02x:%02x:%02x:%02x:%02x:%02x",
                          rsp.u.bd_addr.bt.addr[0], rsp.u.bd_addr.bt.addr[1], rsp.u.bd_addr.bt.addr[2],
                          rsp.u.bd_addr.bt.addr[3], rsp.u.bd_addr.bt.addr[4], rsp.u.bd_addr.bt.addr[5]);

            atcmd_rspdata("BLE MAC: %02x:%02x:%02x:%02x:%02x:%02x",
                          rsp.u.bd_addr.ble.addr[0], rsp.u.bd_addr.ble.addr[1], rsp.u.bd_addr.ble.addr[2],
                          rsp.u.bd_addr.ble.addr[3], rsp.u.bd_addr.ble.addr[4], rsp.u.bd_addr.ble.addr[5]);
        }

        return ATCMD_OK;

    }

    return ATCMD_UNKNOWN;

}


int atcmd_btname(int type, char *params)
{
    if (type == ATCMD_PARAM)
    {
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        char *name;
        uint32_t len;
        uint8_t nvs_ret;

        RETURN_IF_ERROR(params == NULL, ATCMD_ERR_PARAM_INVALID,
                        "Invalid param count\r\nexp: AT+BTNAME=ARCS_DEMO,1");

        name = params;
        while (*name == ' ')
        {
            name++;
        }

        len = strlen(name);
        RETURN_IF_ERROR(len == 0, ATCMD_ERR_PARAM_INVALID,
                        "Invalid param\r\nexp: AT+BTNAME=ARCS_DEMO,1");
        RETURN_IF_ERROR(len >= BT_AT_NAME_LEN, ATCMD_ERR_PARAM_INVALID,
                        "Name too long, max %d", BT_AT_NAME_LEN - 1);

        CLOGI("name    :%s", name);

        atcmd_bt_set_name_send(name);

        nvs_ret = bt_stack_nvs_set(NVS_ID_DEVICE_NAME, (uint8_t)(len + 1), (uint8_t *)name);
        if (nvs_ret != NVDS_OK)
        {
            uint8_t cur_name[GAP_NAME_LEN];
            uint8_t cur_len = (uint8_t)sizeof(cur_name);
            if ((bt_stack_nvs_get(NVS_ID_DEVICE_NAME, &cur_len, cur_name) == NVDS_OK)
                                && (cur_len == (uint8_t)(len+1))
                                && (memcmp(cur_name, name, len+1) == 0))
            {
                nvs_ret = NVDS_OK;
            }
        }

        if (nvs_ret != NVDS_OK)
        {
            atcmd_rspdata("BTNAME: applied, save to nvs failed(%d)", nvs_ret);
            return ATCMD_ERROR;
        }

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        bt_ctrl_rsp_t rsp;

        if (LS_OK == BT_CTRL_GET(BT_AT_BT_GET_NAME_CMD, rsp))
        {
            atcmd_rspdata("BTNAME: %.*s", rsp.u.name.len, rsp.u.name.name);
        }

        return ATCMD_OK;
    }

    return ATCMD_UNKNOWN;
}


int atcmd_bttestmode(int type, char *params)
{
    if (type == ATCMD_PARAM)
    {
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        uint8_t mode = 0;
        int cnt = 0;
        if (params)
        {
            cnt = my_sscanf(params, "%hhi", &mode);
        }

        RETURN_IF_ERROR(cnt<1, ATCMD_ERR_PARAM_INVALID, "Invalid param count");

        CLOGI("bt_test_mode = %d", mode);

        atcmd_set_bt_testmode_send(mode);

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}


int atcmd_txpower(int type, char *params)
{
    if (type == ATCMD_PARAM)
    {
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        uint8_t txpower = 0;
        int cnt = 0;
        if (params)
        {
            cnt = my_sscanf(params, "%hhi", &txpower);
        }

        RETURN_IF_ERROR(cnt<1, ATCMD_ERR_PARAM_INVALID, "Invalid param count");

        CLOGI("txpower:%d", txpower);

        atcmd_rf_set_tx_power_send(txpower);

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}


int atcmd_testtonestart(int type, char *params)
{
    ls_err_t ret;
    uint8_t mode = 0;

    //CLOGI("%s %d %d %s\n", __func__, __LINE__, type, params);

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        uint16_t channel = 0;
        uint16_t power = 0;
        int cnt = 0;
        if (params)
        {
            cnt = my_sscanf(params, "%hi%*[ ,]%hi ", &channel, &power);
        }

        RETURN_IF_ERROR(cnt<2, ATCMD_ERR_PARAM_INVALID, "Invalid param count");

        CLOGI("channel:%d", channel);
        CLOGI("power  :%d", power);

        #if defined(AT_TYPE_BT)
        atcmd_rf_test_tone_start_send(channel, power);
        #else
        atcmd_bt_not_support();
        #endif

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}

int atcmd_testtonestop(int type, char *params)
{
    ls_err_t ret;
    uint8_t mode = 0;

    //CLOGI("%s %d %d %s\n", __func__, __LINE__, type, params);

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        #if defined(AT_TYPE_BT)
        atcmd_rf_test_tone_stop_send();
        #else
        atcmd_bt_not_support();
        #endif
        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}

int atcmd_bthcimode(int type, char *params)
{
    ls_err_t ret;
    uint8_t mode = 0;

    //CLOGI("%s %d %d %s\n", __func__, __LINE__, type, params);

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        atcmd_bt_hci_mode_send();

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}


int atcmd_bt_set_event_filter(int type, char *params)
{
    //CLOGI("%s %d %d %s\n", __func__, __LINE__, type, params);

    if (type == ATCMD_PARAM)
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        uint8_t filter_type = 0;
        uint8_t filter_con_type = 0;
        uint8_t con[7] = {0};

        CLOGI("params = %s", params);

        int cnt = 0;
        if (params)
        {
            cnt = my_sscanf(params, "%hhi%*[ ,]%hhi%*[ ,]%hhi%*[ ,]%hhi%*[ ,]%hhi%*[ ,]%hhi%*[ ,]%hhi%*[ ,]%hhi%*[ ,]%hhi",
                        &filter_type, &filter_con_type, &con[0], &con[1], &con[2], &con[3], &con[4], &con[5], &con[6]);
        }

        CLOGI("cnt = %d", cnt);

        RETURN_IF_ERROR(cnt<2, ATCMD_ERR_PARAM_INVALID, "Invalid param count");

        CLOGI("filter_type:      %d",       filter_type);
        CLOGI("filter_con_type  :%d", filter_con_type);
        CLOGI("con[0]:           %d",       con[0]);

        atcmd_bt_set_event_filter_send(filter_type, filter_con_type, con);

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        //CLOGI("%s %d\n",__func__, __LINE__);
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;

}

int atcmd_bt_set_task_priority(int type, char *params)
{
    if (type == ATCMD_PARAM)
    {
        return ATCMD_UNKNOWN;
    }
    else if (type == ATCMD_EXEC)
    {
        int core = 0;
        int task_id = 0;
        int priority = 0;
        int cnt = 0;

        if (params)
        {
            cnt = my_sscanf(params, "%i%*[ ,]%i%*[ ,]%i", &core, &task_id, &priority);
        }

        RETURN_IF_ERROR(cnt < 3, ATCMD_ERR_PARAM_INVALID, "Invalid param count");

        CLOGI("set task priority: core=%d task_id=%d priority=%d", core, task_id, priority);

        if (app_bt_set_task_priority((uint8_t)core, (btos_task_id)task_id, (btos_prio)priority) != 0)
        {
            return ATCMD_ERROR;
        }

        return ATCMD_OK;
    }
    else //ATCMD_QUERY
    {
        return ATCMD_UNKNOWN;
    }

    return ATCMD_UNKNOWN;
}


int bt_event_cb(void *arg, event_module_t event_module,
                  int event_id, void *event_data)
{
    event_ble_non_signal_end_param_t         *ble_non_signal_end_param;
    event_bt_inq_result_param_t              *bt_inq_result_param;
    event_bt_inq_rssi_result_param_t         *bt_inq_rssi_result_param;
    event_bt_inq_eir_result_param_t          *bt_inq_eir_result_param;
    event_bt_non_signal_get_rx_data_param_t  *bt_get_rx_data_param;
    event_ble_scan_adv_report_param_t        *ble_scan_adv_report_param;
    event_ble_scan_ext_adv_report_param_t    *ble_scan_ext_adv_report_param;
    event_ble_scan_dir_adv_report_param_t    *ble_scan_dir_adv_report_param;

    struct out_bd_addr t_bd_addr = {0};

    switch (event_id)
    {
        case EVENT_BLE_INIT_DONE:
        break;
        case EVENT_BLE_CONNECTED:
        break;
        case EVENT_BLE_DISCONNECT:
        break;
        case EVENT_BLE_SCAN:
        break;
        case EVENT_BLE_SCAN_ADV_REPORT:

            ble_scan_adv_report_param = (event_ble_scan_adv_report_param_t*)event_data;

            memcpy(&t_bd_addr.addr[0], &ble_scan_adv_report_param->adv_rep[0].adv_addr.addr[0], BD_ADDR_LEN);
            //if (!memcmp(&ble_scan_filter_bd_addr.addr[0], &t_bd_addr.addr[0], BD_ADDR_LEN))
            {
                CLOG("index[%02d]: adv report, bd_addr %02x:%02x:%02x:%02x:%02x:%02x, rssi %i, evt_type:0x%x\n\n", adv_report_num, t_bd_addr.addr[0], t_bd_addr.addr[1],t_bd_addr.addr[2],t_bd_addr.addr[3],t_bd_addr.addr[4],t_bd_addr.addr[5], ble_scan_adv_report_param->adv_rep[0].rssi, ble_scan_adv_report_param->adv_rep[0].evt_type);
            }

            adv_report_num++;
            parse_dev_name(ble_scan_adv_report_param->adv_rep[0].data, ble_scan_adv_report_param->adv_rep[0].data_len);
        break;
        case EVENT_BLE_SCAN_EXT_ADV_REPORT:

            ble_scan_ext_adv_report_param = (event_ble_scan_ext_adv_report_param_t*)event_data;

            memcpy(&t_bd_addr.addr[0], &ble_scan_ext_adv_report_param->adv_rep[0].adv_addr.addr[0], BD_ADDR_LEN);
            //if (!memcmp(&ble_scan_filter_bd_addr.addr[0], &t_bd_addr.addr[0], BD_ADDR_LEN))
            {
                CLOG("index[%02d]: adv ext report, bd_addr %02x:%02x:%02x:%02x:%02x:%02x, rssi %i, evt_type:0x%x\n\n", adv_report_num, t_bd_addr.addr[0], t_bd_addr.addr[1],t_bd_addr.addr[2],t_bd_addr.addr[3],t_bd_addr.addr[4],t_bd_addr.addr[5],ble_scan_ext_adv_report_param->adv_rep[0].rssi, ble_scan_ext_adv_report_param->adv_rep[0].evt_type);
            }
            parse_dev_name(ble_scan_ext_adv_report_param->adv_rep[0].data, ble_scan_ext_adv_report_param->adv_rep[0].data_len);
            adv_report_num++;
        break;
        case EVENT_BLE_SCAN_DIR_ADV_REPORT:

            ble_scan_dir_adv_report_param = (event_ble_scan_dir_adv_report_param_t*)event_data;
            //memcpy(&t_bd_addr.addr[0], &ble_scan_dir_adv_report_param->adv_rep[0].addr.addr[0], BD_ADDR_LEN);
            //if (!memcmp(&ble_scan_filter_bd_addr.addr[0], &t_bd_addr.addr[0], BD_ADDR_LEN))
            {
                CLOG("index[%02d]: adv dir report, bd_addr %02x:%02x:%02x:%02x:%02x:%02x, rssi %i, evt_type:0x%x\n\n", adv_report_num, t_bd_addr.addr[0], t_bd_addr.addr[1],t_bd_addr.addr[2],t_bd_addr.addr[3],t_bd_addr.addr[4],t_bd_addr.addr[5], ble_scan_dir_adv_report_param->adv_rep[0].rssi, ble_scan_dir_adv_report_param->adv_rep[0].evt_type);
            }
            adv_report_num++;
        break;
        case EVENT_BLE_DISCOVERY:
        break;
        case EVENT_BT_NON_SIGNAL_END:
        case EVENT_BLE_NON_SIGNAL_END:
            ble_non_signal_end_param = (event_ble_non_signal_end_param_t*)event_data;
            ///put le end recv packet number in em, EM_BLE_WPAL_OFFSET = 0x0584
            // ble test mode only
            //*(uint16_t*)(lsip_get_em_base_addr() + 0x0584) = ble_non_signal_end_param->nb_pkt_recv;
            *(uint16_t*)(0x200c0000 + 0x0584) = ble_non_signal_end_param->nb_pkt_recv;
            CLOG("[DTM] test end, nb_pkt_recv: %d\n", ble_non_signal_end_param->nb_pkt_recv);
        break;
        case EVENT_BT_CONNECTED:
        break;
        case EVENT_BT_DISCONNECT:
        break;
        case EVENT_BT_INQ_RESULT:
            bt_inq_result_param = (event_bt_inq_result_param_t*)event_data;
            memcpy(&t_bd_addr.addr[0], &bt_inq_result_param->bd_addr.addr[0], BD_ADDR_LEN);
            CLOG("bd_addr %02x:%02x:%02x:%02x:%02x:%02x, clk_off:0x%x\n", t_bd_addr.addr[0], t_bd_addr.addr[1],t_bd_addr.addr[2],t_bd_addr.addr[3],t_bd_addr.addr[4],t_bd_addr.addr[5],bt_inq_result_param->clk_off);
        break;
        case EVENT_BT_INQ_RSSI_RESULT:
            bt_inq_rssi_result_param = (event_bt_inq_rssi_result_param_t*)event_data;
            memcpy(&t_bd_addr.addr[0], &bt_inq_rssi_result_param->bd_addr.addr[0], BD_ADDR_LEN);
            CLOG("bd_addr %02x:%02x:%02x:%02x:%02x:%02x, clk_off:0x%x,rssi:%d\n", t_bd_addr.addr[0], t_bd_addr.addr[1],t_bd_addr.addr[2],t_bd_addr.addr[3],t_bd_addr.addr[4],t_bd_addr.addr[5],bt_inq_rssi_result_param->clk_off, bt_inq_rssi_result_param->rssi);
            //CLOGI("event <%d %d> bd_addr:0x%x, clk_off:0x%x, rssi:%d\n", event_module, event_id, bt_inq_rssi_result_param->bd_addr, bt_inq_rssi_result_param->clk_off, bt_inq_rssi_result_param->rssi);
        break;
        case EVENT_BT_INQ_EIR_RESULT:
            bt_inq_eir_result_param = (event_bt_inq_eir_result_param_t*)event_data;
            memcpy(&t_bd_addr.addr[0], &bt_inq_eir_result_param->bd_addr.addr[0], BD_ADDR_LEN);
            CLOG("bd_addr %02x:%02x:%02x:%02x:%02x:%02x, clk_off:0x%x, rssi:%d, EIR\n", t_bd_addr.addr[0], t_bd_addr.addr[1],t_bd_addr.addr[2],t_bd_addr.addr[3],t_bd_addr.addr[4],t_bd_addr.addr[5],bt_inq_eir_result_param->clk_off, bt_inq_eir_result_param->rssi);
        break;
        case EVENT_BT_SCAN:
        break;
        case EVENT_BT_NON_SIGNAL_RX_GET_DATA:
            bt_get_rx_data_param = (event_bt_non_signal_get_rx_data_param_t*)event_data;
            CLOG("total_packet:%d, error_packet:%d, total_bit:%d, error_bit:%d\n", bt_get_rx_data_param->total_packet, bt_get_rx_data_param->error_packet, bt_get_rx_data_param->total_bit, bt_get_rx_data_param->error_bit);
        break;
        default:
        break;
    }


    return LS_OK;
}
#ifndef MFG_RAM_TEST
/** There are 4 kinds of AT cmd
*  (1) AT+<x>=?      (ATCMD_PARAM)  at cmd to get all configurable parameters range
*  (2) AT+<x>?       (ATCMD_QUERY)  at cmd to get informations
*  (3) AT+<x>=<...>  (ATCMD_EXEC)   at cmd with parameters
*  (4) AT+<x>        (ATCMD_EXEC)   at cmd without parameters
**/
const atcmd_item_t atcmd_bt_table[] =
{
    #if (BLE_HOST_PRESENT) && !defined(WCN_TYPE_BT_SINGLE) //(BLE_EMB_PRESENT)
    // bt controller
    {atcmd_bleinit,      "AT+BLEINIT",    "init ble env\r\n"
                       "AT+BLEINIT=<init>\r\n"},
    {atcmd_blename,      "AT+BLENAME",    "read or write ble device name\r\n"
                       "AT+BLENAME?, read ble device name\r\n"
                       "AT+BLENAME=<device_name>\r\n"},
    {atcmd_blescanparam, "AT+BLESCANPARAM",    "set ble scan para\r\n"
                       "AT+BLESCANPARAM=<scan_type>, <filter_policy>, <scan_interval>, <scan_window>\r\n"
                       "<scan_type:0 passive scan 1: active scan>\r\n"
                       "<fiter_policy>:\r\n"
                       "0 BT_LE_SCAN_FILTER_DUPLICATE\r\n"
                       "1 BT_LE_SCAN_FILTER_WHITELIST\r\n"
                       "2 BT_LE_SCAN_FILTER_EXTENDED\r\n"},
    {atcmd_blescan,      "AT+BLESCAN",    "ble scan\r\n"
                       "AT+BLESCAN=<enable>,<interval>,<filter_type>,<filter_param>, rsp is as below:\r\n"
                       "+BLESCAN: <addr>,<event_type>,<rssi>,<name>\r\n"
                       "<enable>: 1 disable continuous scanning, 0: enable continuous scanning\r\n"
                       "<interval>: optional parameter, unit second\r\n"
                       "when disabling the scanning, this parameter should be omitted\r\n"
                       "when enabling the scanning, and <interval> is 0, it means that scanning is continuous\r\n"
                       "when enabling the scanning, and <interval> is NOT 0,for example, command, AT+BLESCAN=0,3,\r\n"
                       "it means that scanning should last for 3 seconds and then stop automatically\r\n"},
    {atcmd_blescanrspdata,      "AT+BLESCANRSPDATA",    "set ble scan rsp data\r\n"
                              "AT+BLESCANRSPDATA=<type>,<data_len>,<scan_rsp_data>\r\n"
                              "<scan_rsp_data>: scan response data is a HEX string\r\n"
                              "exp: AT+BLESCANRSPDATA=0x1, 0x2, 1234\r\n"},
    {atcmd_bleadvparam,  "AT+BLEADVPARAM",    "set ble adv param\r\n"
                       "AT+BLEADVPARAM=<adv_type>,<adv_mode>,<adv_int_min>,<adv_int_max>\r\n"
                       "<adv_type>\r\n"
                       "0: ADV_TYPE_IND\r\n"
                       "1: ADV_TYPE_SCAN_IND\r\n"
                       "2: ADV_TYPE_NONCONN_IND\r\n"
                       "<adv_mode>\r\n"
                       "0: GENER_DISC_MODE\r\n"
                       "1: NON_DISC_MODE\r\n"
                       "2: LIMIT_DISC_MODE\r\n"
                       "<adv_int_min> minimum value of advertising interval, range: 0x0020 ~ 0x4000\r\n"
                       "<adv_int_max> maximum value of advertising interval, range: 0x0020 ~ 0x4000\r\n"},
    {atcmd_bleadvdata,   "AT+BLEADVDATA",    "set ble adv data\r\n"
                       "AT+BLEADVDATA=<type>,<data_len>,<adv_data>\r\n"
                       "<adv_data>: advertising data, this is a HEX string\r\n"
                       "eg: AT+BLEADVDATA = 0x1, 0x1, 3\r\n"},
    {atcmd_bleadvstart,  "AT+BLEADVSTART",    "ble adv start\r\n"
                       "AT+BLEADVSTART\r\n"},
    {atcmd_bleadvstop,   "AT+BLEADVSTOP",    "ble adv stop\r\n"
                       "AT+BLEADVSTOP\r\n"},
    {atcmd_bleconn,      "AT+BLECONN",    "ble connect\r\n"
                       "AT+BLECONN=<addr_type>,<remote_address>,<timeout>\r\n"
                       "<addr_type>:the address type of broadcaster\r\n"
                       "0: ADDR_PUBLIC /*Public BD address*/\r\n"
                       "1: ADDR_RAND /*Random BD address*/\r\n"
                       "2: ADDR_RPA_OR_PUBLIC\r\n"
                       "3: ADDR_RPA_OR_RAND\r\n"
                       "<timeout>: supervision timeout, 0x000A-0x0C80 (10 ms units)\r\n"},
    {atcmd_bleconnupdate, "AT+BLECONNUPDATE",    "set ble con update\r\n"
                       "AT+BLECONNUPDATE=<conn_index>,<min_interval>,<max_interval>,<latency>,<timeout>\r\n"
                       "<conn_index>:index of BLE connection, range[0~10]\r\n"
                       "<min_interval>: minimum value of connecting interval, range: 0x0006 ~ 0x0C80\r\n"
                       "<max_interval>: maximum value of connecting interval, range: 0x0006 ~ 0x0C80\r\n"
                       "<latency>: latency, range: 0x0000 ~ 0x01F3\r\n"
                       "<timeout>: timeout, range: 0x000A ~ 0x0C80\r\n"},
    {atcmd_bledisconn,   "AT+BLEDISCONN",    "ble connection disconnect\r\n"
                       "AT+BLEDISCONN=<addr_type>, <addr>\r\n"
                       "eg: AT+BLEDISCONN=0, 18B905DE97CA\r\n"},
    {atcmd_bledatalen,   "AT+BLEDATALEN",    "set ble data length\r\n"
                       "AT+BLEDATALEN=<conn_index>,<pkt_data_len>\r\n"
                       "<conn_index>: index of BLE connection, range: [0~10]\r\n"
                       "<pkt_data_len>: data packet's leghth, range: 0xx001B ~ 0x00FB\r\n"},
    {atcmd_blesecparam,  "AT+BLESECPARAM?",    "set ble sec param\r\n"
                       "rsp is: +BLESECPARAM: <auth_req>,<iocap>,<key_size>,<init_key>,<rsp_key>\r\n"},
    {atcmd_bleenc,       "AT+BLEENC",    "ble enc\r\n"
                       "AT+BLEENC=<conn_index>,<sec_act>\r\n"
                       "<conn_index>: index of BLE connection, range: [0~10]\r\n"
                       "<sec_act>: \r\n"
                       "1: SEC_NONE\r\n"
                       "2: SEC_ENCRYPT\r\n"
                       "3: SEC_ENCRYPT_NO_MIMT\r\n"
                       "4: SEC_ENCRYPT_MIMT\r\n"},
    {atcmd_blekeyreply,  "AT+BLEKEYREPLY",    "ble key reply\r\n"
                       "AT+BLEKEYREPLY=<conn_index>,<key>\r\n"
                       "<conn_index>: index of BLE connection, range: [0~10]\r\n"
                       "<key>: pairing key"},
    {atcmd_blepairedlist, "AT+BLEPAIREDLIST", "query/delete BLE paired devices\r\n"
                       "AT+BLEPAIREDLIST? | =AA:BB:CC:DD:EE:FF | =all\r\n"},
    {atcmd_blenonsignaltx, "AT+BLENONSIGNALTX",    "ble non signal tx\r\n"
                         "AT+BLENONSIGNALTX=<tx_channel>,<data_len>,<pkt_payl>,<phy>,<fhss>\r\n"
                         "<tx_channel>: tx channel,   range: 0x00~0x27\r\n"
                         "<data_len>: tx data length, range: 0x00~0xFF\r\n"
                         "<pkt_payl>:\r\n"
                         "0x00 PRBS9 sequence\r\n"
                         "0x01 Repeated 11110000\r\n"
                         "0x02 Repeated 10101010\r\n"
                         "0x03 PRBS15 sequence\r\n"
                         "0x04 Repeated 11111111\r\n"
                         "0x05 Repeated 00000000\r\n"
                         "0x06 Repeated 00001111\r\n"
                         "0x07 Repeated 01010101\r\n"
                         "0x08 inifinite mode\r\n"
                         "<phy>: 1: 1M 2: 2M 3: coded\r\n"
                         "<fhss>:\r\n"
                         "0x01 fhss hopping suppoorted\r\n"
                         "0x00 fhss hopping not supported\r\n"},
    {atcmd_blenonsignalrx, "AT+BLENONSIGNALRX",    "ble non signal rx\r\n"
                         "AT+BLENONSIGNALRX=<rx_channel>,<phy>,<mod_idx>,<infinite_rx_mode>\r\n"
                         "<rx_channel>: rx channel,   range: 0x00~0x27\r\n"
                         "<phy>: 1: 1M 2: 2M 3: coded\r\n"
                         "<mod_idx>: 0: standard 1: stable\r\n"
                         "<infinite_rx_mode>: 1: inifinate rx mode 0: normal rx mode\r\n"},
    {atcmd_blenonsignalend,"AT+BLENONSIGNALEND",    "ble non signal test end\r\n"
                         "rsp is: <nb_pkt_recv>"},
    // bt host
    {atcmd_hbleadvstart,   "AT+ADVSTART",    "host adv start \r\n"
                         "AT+ADVSTART=<mode>\r\n"},
    {atcmd_hbleadvstop,    "AT+ADVSTOP",     "host adv stop \r\n"
                         "rsp is: <status>"},
    #endif // (BLE_HOST_PRESENT) && !defined(WCN_TYPE_BT_SINGLE)
    // atcmd_hbtopen / atcmd_hbtclose are classic-BT host commands — keep in both_single.
    {atcmd_hbtopen,      "AT+BTOPEN",    "bt open \r\n"
                         "AT+BTOPEN=<mode>\r\n"},
    #if BT_STACK_PRESENT
    {atcmd_btpairedlist, "AT+BTPAIREDLIST", "query/delete Classic paired devices\r\n"
                       "AT+BTPAIREDLIST? | =AA:BB:CC:DD:EE:FF | =all\r\n"},
    #endif
    {atcmd_hbtclose,     "AT+BTCLOSE",     "bt close \r\n"
                         "AT+BTCLOSE=<mode>\r\n"},
    #if (1) //(BT_EMB_PRESENT)
    {atcmd_btinquiry,      "AT+BTINQUIRY",    "bt inquiry\r\n"
                         "AT+BTINQUIRY=<lap>,<inq_len>,<nb_rsp>\r\n"
                         "rsp is: +BTINQUIRY: <addr>,<class_of_dev>,<page_scan_req_mode>,<clk_offset>\r\n"
                         "<lap>: 0x9E8B00 - 0x9E8B3F, normal is 0x9E8B33\r\n"
                         "<inq_len>: inquiry length, range: 0x01(1.28s) ~ 0x30(61.44s), normal is 8(10.24s)\r\n"
                         "<nb_rsp>\r\n"
                         "0x00: unlimited number of responses\r\n"
                         "0xXX: Maximum number of responses from the inquiry before inquiry is halted (0x01 to 0xFF)\r\n"},
    {atcmd_btscan,         "AT+BTSCAN",    "bt scan\r\n"
                         "AT+BTSCAN=<scan_en>\r\n"
                         "<scan_en>\r\n"
                         "0: no scan\r\n"
                         "1: inquiry scan enable\r\n"
                         "2: page scan enable\r\n"
                         "3: both scan enable\r\n"},
    {atcmd_btdutmode,      "AT+BTDUTMODE",    "enter bt dut mode\r\n"
                         "AT+BTDUTMODE=<enable>\r\n"
                         "<enable>: 1 enable 0 disable\r\n"},
    {atcmd_btconn,         "AT+BTCONN",    "bt connect\r\n"
                         "AT+BTCONN=<bd_addr>,<pkt_type>,<page_scan_rep_mode>,<clk_off>,<switch_en>\r\n"
                         "<bd_addr>: remote bd addr\r\n"
                         "<pkt_type>: alow packet type\r\n"
                         "<page_scan_rep_mode>: from inquiry result\r\n"
                         "<>clk_off>: from inquiry result\r\n"
                         "<switch_en>: 1 allow role switch 0 not allow role switch\r\n"},
    {atcmd_btdisconn,      "AT+BTDISCONN",    "bt connection disconnect\r\n"
                         "AT+BTDISCONN=<addr_type>, <addr>\r\n"
                         "eg: AT+BTDISCONN=0, 18B905DE97CA\r\n"},
#if BT_MUSIC_SOURCE_SEND_DUMMY
    {atcmd_btmusicdummystart, "AT+BTMUSICDUMMYSTART", "bt music dummy start\r\n"
                         "AT+BTMUSICDUMMYSTART\r\n"},
    {atcmd_btmusicdummystop, "AT+BTMUSICDUMMYSTOP", "bt music dummy stop\r\n"
                         "AT+BTMUSICDUMMYSTOP\r\n"},
#endif
#if BT_HFP_CALL_SOURCE_DUMMY
    {atcmd_bthfpdummyring, "AT+BTHFPDUMMYRING", "bt hfp dummy ring\r\n"
                         "AT+BTHFPDUMMYRING\r\n"},
    {atcmd_bthfpdummyanswer, "AT+BTHFPDUMMYANSWER", "bt hfp dummy answer\r\n"
                         "AT+BTHFPDUMMYANSWER\r\n"},
    {atcmd_bthfpdummyhangup, "AT+BTHFPDUMMYHANGUP", "bt hfp dummy hangup\r\n"
                         "AT+BTHFPDUMMYHANGUP\r\n"},
#endif
#if BT_STACK_PRESENT && BT_CALL_PRESENT
    {atcmd_bthfpcallin,   "AT+BTHFPCALLIN", "hfp incoming call indication\r\n"
                         "AT+BTHFPCALLIN=<conidx>,<call_idx>\r\n"},
    {atcmd_bthfpcallstart,"AT+BTHFPCALLSTART", "hfp call active/start\r\n"
                         "AT+BTHFPCALLSTART=<conidx>,<call_idx>\r\n"},
    {atcmd_bthfpcallend,  "AT+BTHFPCALLEND", "hfp call end/release\r\n"
                         "AT+BTHFPCALLEND=<conidx>,<call_idx>\r\n"},
    {atcmd_bthfpring,     "AT+BTHFPRING", "hfp local ring start/stop\r\n"
                         "AT+BTHFPRING=<enable:0|1>\r\n"},
    {atcmd_bthfpsco,      "AT+BTHFPSCO", "hfp sco open/close\r\n"
                         "AT+BTHFPSCO=<conidx>,<enable:0|1>,<codec_or_reason>\r\n"},
    {atcmd_bthfpcodec,    "AT+BTHFPCODEC", "hfp set codec\r\n"
                         "AT+BTHFPCODEC=<conidx>,<codec:0-auto|1-cvsd|2-msbc|3-sco>\r\n"},
    {atcmd_bthfpdtmf,     "AT+BTHFPDTMF", "hfp send dtmf\r\n"
                         "AT+BTHFPDTMF=<conidx>,<code:0-9|19=*|20=#>\r\n"},
    {atcmd_bthfpvr,       "AT+BTHFPVR", "hfp voice recognition\r\n"
                         "AT+BTHFPVR=<conidx>,<enable:0|1>\r\n"},
    {atcmd_bthfpchld,     "AT+BTHFPCHLD", "hfp chld command\r\n"
                         "AT+BTHFPCHLD=<conidx>,<chld>\r\n"},
    {atcmd_bthfpnrec,     "AT+BTHFPNREC", "hfp nrec command\r\n"
                         "AT+BTHFPNREC=<conidx>,<enable:0|1>\r\n"},
    {atcmd_bthfpvol,      "AT+BTHFPVOL", "set hfp speaker gain\r\n"
                         "AT+BTHFPVOL=<conidx>,<volume:0-15>\r\n"},
    {atcmd_bthfpvolup,    "AT+BTHFPVOLUP", "increase hfp speaker gain\r\n"
                         "AT+BTHFPVOLUP=<conidx>\r\n"},
    {atcmd_bthfpvoldown,  "AT+BTHFPVOLDOWN", "decrease hfp speaker gain\r\n"
                         "AT+BTHFPVOLDOWN=<conidx>\r\n"},
#endif
#if BT_STACK_PRESENT && BT_MUSIC_PRESENT
    {atcmd_btavdtpflowctrl, "AT+BTAVDTPFLOWCTRL", "test-only force AVDTP RX hold state\r\n"
                         "AT+BTAVDTPFLOWCTRL=<conidx>,<hold:0|1>\r\n"
                         "hold=1: hold ACL RX, hold=0: release manual hold\r\n"
                         "automatic buffer-limit hold remains active; DONE status: 0 success, 1 failure\r\n"},
    {atcmd_btavrcpcap,     "AT+BTAVRCPCAP", "read cached peer AVRCP capabilities\r\n"
                         "AT+BTAVRCPCAP=<conidx>\r\n"
                         "abs_vol: 0 unknown, 1 supported, 2 unsupported\r\n"},
    {atcmd_btavrcpvol,     "AT+BTAVRCPVOL", "send SetAbsoluteVolume to peer Target\r\n"
                         "AT+BTAVRCPVOL=<conidx>,<volume:0-127>\r\n"},
    {atcmd_btavrcplocalvol,"AT+BTAVRCPLOCALVOL", "change local Target volume\r\n"
                         "AT+BTAVRCPLOCALVOL=<conidx>,<volume:0-127>\r\n"},
    {atcmd_btavrcpkey,     "AT+BTAVRCPKEY", "send AVRCP passthrough/vendor key\r\n"
                         "AT+BTAVRCPKEY=<conidx>,<type:0-2>,<key_id>,<key_value>\r\n"},
    {atcmd_btavrcpnotify,  "AT+BTAVRCPNOTIFY", "register AVRCP notification\r\n"
                         "AT+BTAVRCPNOTIFY=<conidx>,<event_id:1-13>\r\n"},
    {atcmd_btavrcpplay,    "AT+BTAVRCPPLAY", "set local Target playback status\r\n"
                         "AT+BTAVRCPPLAY=<conidx>,<status:0-4|255>\r\n"},
    {atcmd_btavrcpplaycmd, "AT+BTAVRCPPLAYCMD", "send AVRCP Play key\r\n"
                         "AT+BTAVRCPPLAYCMD=<conidx>\r\n"},
    {atcmd_btavrcppausecmd, "AT+BTAVRCPPAUSECMD", "send AVRCP Pause key\r\n"
                         "AT+BTAVRCPPAUSECMD=<conidx>\r\n"},
    {atcmd_btavrcpnextcmd, "AT+BTAVRCPNEXTCMD", "send AVRCP Next Track key\r\n"
                         "AT+BTAVRCPNEXTCMD=<conidx>\r\n"},
    {atcmd_btavrcpprevcmd, "AT+BTAVRCPPREVCMD", "send AVRCP Previous Track key\r\n"
                         "AT+BTAVRCPPREVCMD=<conidx>\r\n"},
    {atcmd_btavrcpmeta,    "AT+BTAVRCPMETA", "send AVRCP metadata request\r\n"
                         "AT+BTAVRCPMETA=<conidx>,<info_id:0x10-0x12>\r\n"},
#endif
    {atcmd_btnonsignaltx,  "AT+BTNONSIGNALTX",    "bt non signal tx\r\n"
                         "AT+BTNONSIGNALTX=<pkt_type>,<pkt_len>,<packet_period>,<pattern>,<tx_ch>,<tx_power>,<tx_value>\r\n"
                         "<pkt_type>\r\n"
                         "DM1:0x03\r\n"
                         "DM3:0x0A\r\n"
                         "DM5:0x0E\r\n"
                         "DH1:0x04\r\n"
                         "DH3:0x0B\r\n"
                         "DH5:0x0F\r\n"
                         "2-DH1:0x14\r\n"
                         "2-DH3:0x1A\r\n"
                         "2-DH5:0x1E\r\n"
                         "3-DH1:0x18\r\n"
                         "3-DH3:0x1B\r\n"
                         "3-DH5:0x1F\r\n"
                         "<packet_period>: interv between packets, default is 1\r\n"
                         "<pattern>:\r\n"
                         "0x00 PRBS9 sequence\r\n"
                         "0x01 Repeated 11110000\r\n"
                         "0x02 Repeated 10101010\r\n"
                         "0x03 PRBS15 sequence\r\n"
                         "0x04 Repeated 11111111\r\n"
                         "0x05 Repeated 00000000\r\n"
                         "0x06 Repeated 00001111\r\n"
                         "0x07 Repeated 01010101\r\n"
                         "0x08 inifinite mode\r\n"
                         "<tx_ch>: tx channel, range: 0 ~ 78\r\n"
                         "<tx_power>: 0 index 1 keyword, default is 0\r\n"
                         "<tx_value>: index or  keyword, default is 0\r\n"},
    {atcmd_btnonsignalrx,  "AT+BTNONSIGNALRX",    "bt non signal rx\r\n"
                         "AT+BTNONSIGNALRX=<rx_channel>,<pkt_type>,<peer_addr>,<infinite_rx_mode>\r\n"
                         "<rx_channel>: rx channel,   range: 0~78\r\n"
                         "<pkt_type>: as tx\r\n"
                         "<peer_addr>: remote bd adde\r\n"
                         "<infinite_rx_mode>: 1: inifinate rx mode 0: normal rx mode\r\n"},
    {atcmd_btnonsignaldisable,  "AT+BTNONSIGNALDISABLE",    "bt non signal disable\r\n"},
    {atcmd_btnonsignalrxgetdata,"AT+BTNONSIGNALRXGETDATA",  "bt non signal rx get data\r\n"
                              "rsp is:<total_packets>,<error_packets>,<total_bits>,<error_bits>\r\n"},
    #endif
    // test tone
    {atcmd_testtonestart,  "AT+TESTTONESTART",    "rf tx test tone\r\n"
                           "AT+TESTTONESTART=<ch>,<power>\r\n"},
    {atcmd_testtonestop,   "AT+TESTTONESTOP",    "rf stop tet tone\r\n"},
    {atcmd_txpower,        "AT+TXPOWER", "rf set tx power\r\n"
                           "AT+TXPOWER=<power>"},
    {atcmd_bdaddr,         "AT+BDADDR",     "read or write bd addr \r\n"
                           "AT+BDADDR?, read bd addr\r\n"
                           "AT+BDADDR=<bd_addr>, write bd addr"},
    {atcmd_btname,         "AT+BTNAME",     "read or write bt local name\r\n"
                           "AT+BTNAME?, read bt local name\r\n"
                           "AT+BTNAME=<name>, write bt local name\r\n"
                           "<name>: classic local name, max 31 chars\r\n"
                           "exp: AT+BTNAME=ARCS_DEMO"},
    {atcmd_bttestmode,     "AT+BTTESTMODE",  "set bt test mode\r\n"
                           "AT+BTTESTMODE=<mode>, 0 exit test mode 1 enter test mode\r\n"
                           "exp: AT+BTTESTMODE=1"},
    // switch bt hci hci mode
    {atcmd_bthcimode,  "AT+BTHCIMODE",    "bt hci test mode\r\n"},
    // set event filter
    {atcmd_bt_set_event_filter, "AT+SETEVTFILTER",    "bt set event filter\r\n"
                         "AT+SETEVTFILTER=<filter_type>,<filter_con_type>,<con>\r\n"
                         "<filter_type>: "
                         "0 clear all filters\r\n"
                         "1 inquiry result\r\n"
                         "2 connection setup\r\n"},
    {atcmd_bt_set_task_priority, "AT+BTSETPRIORITY",  "bt set btos task priority\r\n"
                         "AT+BTSETPRIORITY=<core>,<task_id>,<priority>\r\n"
                         "<core>: 0=local 1=peer(CP->AP controller)\r\n"
                         "<task_id>: btos task id, 1=APP 2=BT 3=AUD 4=AUD_PRO\r\n"
                         "<priority>: 0 restore default, 1~max-1 set priority\r\n"},
};
#else
const atcmd_item_t atcmd_bt_table[] =
{
    {atcmd_blenonsignaltx, "AT+BLENONSIGNALTX",    "ble non signal tx\r\n"
                         "AT+BLENONSIGNALTX=<tx_channel>,<data_len>,<pkt_payl>,<phy>,<fhss>\r\n"
                         "<tx_channel>: tx channel,   range: 0x00~0x27\r\n"
                         "<data_len>: tx data length, range: 0x00~0xFF\r\n"
                         "<pkt_payl>:\r\n"
                         "0x00 PRBS9 sequence\r\n"
                         "0x01 Repeated 11110000\r\n"
                         "0x02 Repeated 10101010\r\n"
                         "0x03 PRBS15 sequence\r\n"
                         "0x04 Repeated 11111111\r\n"
                         "0x05 Repeated 00000000\r\n"
                         "0x06 Repeated 00001111\r\n"
                         "0x07 Repeated 01010101\r\n"
                         "0x08 inifinite mode\r\n"
                         "<phy>: 1: 1M 2: 2M 3: coded\r\n"
                         "<fhss>:\r\n"
                         "0x01 fhss hopping suppoorted\r\n"
                         "0x00 fhss hopping not supported\r\n"},
    {atcmd_blenonsignalrx, "AT+BLENONSIGNALRX",    "ble non signal rx\r\n"
                         "AT+BLENONSIGNALRX=<rx_channel>,<phy>,<mod_idx>,<infinite_rx_mode>\r\n"
                         "<rx_channel>: rx channel,   range: 0x00~0x27\r\n"
                         "<phy>: 1: 1M 2: 2M 3: coded\r\n"
                         "<mod_idx>: 0: standard 1: stable\r\n"
                         "<infinite_rx_mode>: 1: inifinate rx mode 0: normal rx mode\r\n"},
    {atcmd_blenonsignalend,"AT+BLENONSIGNALEND",    "ble non signal test end\r\n"
                         "rsp is: <nb_pkt_recv>"},
    {atcmd_txpower,        "AT+TXPOWER", "rf set tx power\r\n"
                           "AT+TXPOWER=<power>"},
    {atcmd_bdaddr,         "AT+BDADDR",     "read or write bd addr \r\n"
                           "AT+BDADDR?, read bd addr\r\n"
                           "AT+BDADDR=<bd_addr>, write bd addr"},
};
#endif
void atcmd_bt_register(void)
{
    atcmd_entry_add_table(atcmd_bt_table, sizeof(atcmd_bt_table)/sizeof(atcmd_item_t));

#ifdef CFG_AMP_IPC
    //hci_event_notify_reg_api(ls_event_post);
#else
    #if defined(MFG_RAM_TEST) || defined(MFG_RF_TEST)
    hci_event_notify_reg(ls_event_post);
    #endif
#endif

}

void atcmd_bt_help(void)
{
    int i;
    int item_len;
    item_len = sizeof(atcmd_bt_table)/sizeof(atcmd_item_t);
    for (i = 0; i < item_len; i++)
      CLOGI("%s: %s\n", atcmd_bt_table[i].atcmd_entry.name, atcmd_bt_table[i].atcmd_entry.help);
}

