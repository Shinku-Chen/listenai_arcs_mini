/**
 ****************************************************************************************
 *
 * @file rf_log.h
 *
 * @brief definitions and declarations of rf log
 * Copyright (C) ListenAI 2026-2099
 *
 *
 ****************************************************************************************
 */
#ifndef _RF_LOG_H_
#define _RF_LOG_H_

#include "log_print.h"

extern uint32_t rfloglvl;

#define RF_LOG(fmt, ...)     do {CLOG(fmt,##__VA_ARGS__);} while(0)
#define RF_LOGE(fmt, ...)     do {if (rfloglvl >= CLOG_LEVEL_ERROR)  { CLOG("ERR"fmt,##__VA_ARGS__);}} while(0)
#define RF_LOGW(fmt, ...)     do {if (rfloglvl >= CLOG_LEVEL_WARN)   { CLOG("WRN:"fmt,##__VA_ARGS__);}} while(0)
#define RF_LOGI(fmt, ...)     do {if (rfloglvl >= CLOG_LEVEL_INFO)   { CLOG("INF:"fmt,##__VA_ARGS__);}} while(0)
#define RF_LOGD(fmt, ...)     do {if (rfloglvl >= CLOG_LEVEL_DEBUG)  { CLOG("DBG:"fmt,##__VA_ARGS__);}} while(0)
#define RF_LOGV(fmt, ...)     do {if (rfloglvl >= CLOG_LEVEL_VERBOSE){ CLOG("VBS:"fmt,##__VA_ARGS__);}} while(0)



#endif
