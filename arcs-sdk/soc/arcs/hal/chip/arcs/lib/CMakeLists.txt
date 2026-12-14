cmake_minimum_required(VERSION 3.19)

set(ARCS_LIB_ROOT ${CMAKE_CURRENT_SOURCE_DIR})

# WiFi/BT coexistence hot path and BT driver interrupt entry points.
#
# The sections are listed explicitly instead of relocating whole objects:
# listenai_code_relocate(FILES ...) expands to a substring wildcard, so
# "FILES ld_coex.o" would also match libble.a's lld_coex.o, and the whole
# object form pulls statistics/debug code into SRAM as well.
#
# Each group is gated by the component that actually provides the sections
# (liblmac.a / libble.a / libbt.a), so the rule stays correct even when a
# force-injected configuration bypasses the Kconfig dependency.
# The coex timer ISR in .text.pm is placed separately by pm.cmake.
if(CONFIG_WIFI_BT_COEX_CODE_RELOCATE AND CONFIG_WIFI)
    # Keep the larger WiFi event handler and the PTA status timer callback
    # out of the internal SRAM budget.
    listenai_code_relocate(SECTIONS
        .text.coex_bt2wifi_event_handler
        .text.coex_switch_pta_status_timer_cb
        LOCATION PSRAM_TEXT
    )
    listenai_code_relocate(SECTIONS
        # WiFi side (coex_wifi.o, liblmac.a).
        .text.wifi_ke_coex_schedule
        .text.coex_win_slot_scheduling
        .text.coex_wifi2bluetooth_event_handler
        # Small WiFi/coex timing helpers; include compiler-generated clones.
        .text.coex_check_wifi_bt_status
        .text.coex_get_bt_acl_master_rem_us
        .text.coex_wifi2bt_send_event
        .text.coex_hw_timer_stop_handler
        .text.coex_hw_timer_stop_handler.*
        .text.coex_wifi_bt_window
        .text.coex_wifi2ble_send_event
        .text.coex_wifi2ble_send_event.*
        .text.coex_bluetooth2wifi_event_handler
        .text.coex_win_slot_scheduling_restart
        .text.vif_sta_get_max_bcn_loss_cnt_and_rxcnt
        .text.rwnx_get_time
        # RTOS helpers called from the timing path (modules/rtos_al).
        .text.rtos_get_sys_us
        .text.rtos_is_isr
        LOCATION SRAM_TEXT
    )
    listenai_code_relocate(SECTIONS
        .rodata.coex_win_ply_tab
        LOCATION SRAM_RODATA
    )
endif()

if(CONFIG_WIFI_BT_COEX_CODE_RELOCATE AND CONFIG_BLE)
    listenai_code_relocate(SECTIONS
        # BLE side (lld_coex.o, libble.a). Present on the bt_dual,
        # Classic-only (bt_single) and BLE-only library paths.
        .text.lld_coex_btslot_win_calc
        .text.lld_coex_skip_special_moment
        .text.lld_coex_skip_bcn_moment
        .text.lld_coex_adjust_evt_clk
        .text.lld_evt_notice_coex
        .text.coex_ble2wifi_send_event
        .text.coex_wifi2ble_event_handler
        .text.lld_coex_ble_close
        # Shared Bluetooth clock, scheduler and list helpers (libble.a).
        .text.lsip_time_get
        .text.lsip_timer_arb_set
        .text.sch_arb_remove
        .text.sch_arb_prog_timer
        .text.co_list_size
        .text.co_list_pop_front
        .text.co_list_extract
        .text.co_list_extract_sublist
        .text.co_list_insert_after
        .text.co_list_push_front
        .text.co_list_push_back
        LOCATION SRAM_TEXT
    )
endif()

if(CONFIG_WIFI_BT_COEX_CODE_RELOCATE AND CONFIG_LISA_BLUETOOTH_CLASSIC)
    # Keep the Classic event handler out of the internal SRAM budget, like the
    # WiFi-side event handler above. The remaining Classic helpers stay in SRAM.
    listenai_code_relocate(SECTIONS
        .text.coex_wifi2bt_event_handler
        .text.ld_acl_count_set
        .text.ld_acl_tx_pending_sch
        .text.ld_adjust_clk_for_wifi_sta_bcn_is_work
        .text.ld_acl_tx_prog
        .text.coex_switch_pta_timer_start
        .text.ld_adjust_clk_for_wifi_sta_bcn
        .text.bt2wificoex_iscan_pscan_evt_send
        .text.bt2wificoex_acl_sniff_evt_send
        .text.bt2wificoex_acl_rsw_evt_send
        .text.bt2wifi_coex_notice_acl_retrycnt_evt
        .text.coex_win_policy_update
        .text.ld_acl_tx_pending_sch
        .text.ld_acl_tx_prog
        .text.ld_page_1st_pkt_rx
        .text.ld_pscan_1st_pkt_rx
        .text.sch_arb_event_start_isr
        .text.sch_arb_remove
        .test.ld_pscan_frm_isr
        .text.coex_win_stats_update
        # coex L2
        .text.ld_acl_backoff_for_wifi
        .text.coex_win_period_and_percent_update
        # BT ACL L2
        .text.ld_acl_evt_start_cbk
        .text.ld_acl_frm_cbk
        .text.ld_acl_frm_isr
        .text.ld_acl_rx_isr
        .text.sch_prog_disable
        .text.sch_prog_enable

        # BT isr L0
        .text.sch_prog_rx_isr
        .text.sch_prog_fifo_isr
        .text.sch_prog_skip_isr
        #BT ACL L3
        .text.ld_acl_rx
        .text.ld_acl_sched
        .text.ld_acl_tx
        #BT page L3
        .text.ld_pscan_evt_start_cbk
        .text.ld_pscan_frm_cbk
        .text.ld_pscan_frm_isr
        .text.ld_pscan_prog
        .text.ld_pscan_resched
        .text.ld_pscan_evt_canceled_cbk
        .text.ld_page_evt_start_cbk
        .text.ld_page_evt_canceled_cbk
        .text.ld_page_prog
        .text.ld_page_frm_cbk
        .text.ld_page_frm_isr
        .text.ld_pscan_em_init

        # isr notice TASK L2
        .test.btos_send_event_isr
        .test.bt_send_schedule_notify_isr

        # BT isr L1
        .text.sch_arb_sw_isr
        .text.sch_arb_elt_cancel
        .text.sch_alarm_timer_isr
        .text.sch_alarm_prog
        .text.sch_arb_insert
        .text.modem_cfg_phy_alarm_clean

        # BT isr L3
        .text.lsip_prevent_sleep_set
        .text.lsip_prevent_sleep_clear
        .text.ld_rxdesc_check
        .text.ld_rxdesc_free
        .text.ld_acl_resched
        .text.ld_acl_sket_isr
        .text.ld_acl_rsw_evt_start_cbk
        .text.ld_acl_rsw_frm_cbk
        .text.ld_acl_rsw_frm_isr
        .text.ld_acl_rsw_evt_canceled_cbk
        .text.ld_acl_sniff_evt_start_cbk
        .text.ld_acl_sniff_frm_cbk
        .text.ld_acl_sniff_frm_isr
        .text.ld_acl_sniff_evt_canceled_cbk


        LOCATION PSRAM_TEXT
    )
    listenai_code_relocate(SECTIONS
        # Classic BT side (ld_coex.o, libbt.a). libbt.a is only linked when
        # classic support is enabled.
        .text.ld_adjust_clk_for_bt_window
        .text.bt2wifi_coex_notice_evt
        .text.bt2wifi_acl_master_keep_time
        .text.coex_bt2wifi_send_event
        .text.coex_get_btslot_rem_us
        .text.coex_bt_slot_rem_slot
        .text.ld_wifi_bt_coex_win
        .text.coex_pta_config
        .text.coex_pti_status_update
        # Small Classic ACL helpers; leave the larger scheduling bodies in Flash.
        .text.coex_get_bt_acl_slave_rxdiff_us
        .text.ld_acl_tx_cnt
        .text.ld_acl_txing_cnt
        .text.ld_acl_data_pending_pop
        .text.ld_acl_tx_data_sch_push
        .text.ld_acl_tx_pending_flush_all
        .text.ld_acl_tx_pending_rem_hs
        .text.ld_acl_tx_data_cfm
        .text.ld_acl_tx_packet_type_select
        .text.ld_acl_get_tx_packet_min_duration
        .text.ld_read_clock
        # bt L0
        .text.sch_prog_end_isr
        .text.bt_disable_GINT
        .text.bt_enable_GINT
        LOCATION SRAM_TEXT
    )
endif()

if(CONFIG_WIFI_BT_COEX_CODE_RELOCATE AND (CONFIG_WIFI OR CONFIG_BLE))
    listenai_code_relocate(SECTIONS
        .text.vPortRaiseBASEPRI
        .text.vPortSetBASEPRI
        LOCATION SRAM_TEXT
    )
endif()

# BT driver interrupt entry points. The bt_dual, Classic-only (bt_single) and
# BLE-only library paths all provide these as per-function sections, so the
# rule is kept here instead of in the library directories. Placing only the
# interrupt/handler entry points leaves the crypto, time conversion, init and
# sleep code of lsip_driver.o/lsbt.o/lsble.o in Flash.
if(CONFIG_BLE)
    listenai_code_relocate(SECTIONS
        # lsip_driver.o / lsble.o (libble.a).
        .text.lsip_isr
        .text.lsip_btdm_isr
        .text.lsip_timer_alarm_handler
        .text.lsip_timer_arb_handler
        .text.lsip_timer_co_handler
        .text.lsip_sw_int_handler
        .text.lsip_sw_int_req
        .text.lsip_isr_notify
        .text.lsble_isr
        LOCATION SRAM_TEXT
    )
endif()

if(CONFIG_LISA_BLUETOOTH_CLASSIC)
    listenai_code_relocate(SECTIONS
        # lsbt.o (libbt.a).
        .text.lsbt_isr
        LOCATION SRAM_TEXT
    )
endif()

# Extra timing-sensitive sections (CONFIG_BT_DUAL_SRAM_TEXT), split by the
# same provider rule as above.
if(CONFIG_BT_DUAL_SRAM_TEXT AND CONFIG_BLE)
    listenai_code_relocate(SECTIONS
        # sch_prog.o (libble.a).
        .text.sch_prog_clk_isr
        .text.sch_prog_push
        LOCATION SRAM_TEXT
    )
endif()

if(CONFIG_BT_DUAL_SRAM_TEXT AND CONFIG_LISA_BLUETOOTH_CLASSIC)
    listenai_code_relocate(SECTIONS
        # ld_acl.o (libbt.a).
        .text.ld_acl_clk_isr
        LOCATION SRAM_TEXT
    )
endif()

if(CONFIG_WIFI_STA_ONLY)
    add_subdirectory(wifi_sta)
else()
    add_subdirectory(wifi)
endif()
add_subdirectory(ble)
if(CONFIG_BT_DUAL AND CONFIG_LISA_BLUETOOTH_CLASSIC AND CONFIG_BT_CLASSIC_ONLY_LIB)
    add_subdirectory(bt_single)
else()
    add_subdirectory(bt_dual)
endif()
