lisa_player API 使用说明
========================

概览
----

本文说明应用侧如何使用 ``lisa_player`` 的公开 API。公开接口位于：

.. code-block:: text

   include/lisa_player.h

应用侧只需要保存 ``PLAYER_HANDLE``，不需要访问播放器内部结构。

基本播放流程
------------

典型本地文件或 URL 播放流程：

.. code-block:: c

   static int player_evt_cb(PlayerEvt evt, int arg1, int arg2, int id)
   {
       switch (evt) {
       case PLAYER_EVT_PREPARED:
           break;
       case PLAYER_EVT_PLAYING:
           break;
       case PLAYER_EVT_PLAYBACK_COMPLETE:
           break;
       case PLAYER_EVT_ERROR:
           break;
       default:
           break;
       }
       return 0;
   }

   PLAYER_HANDLE player = lisa_player_create("music", 0);
   lisa_player_set_callback(player, player_evt_cb);
   lisa_player_seturl(player, "/mnt/sdcard/test.mp3");
   lisa_player_play(player);

   /* ... */

   lisa_player_stop_sync(player);
   lisa_player_destory(player);

播放 URL
--------

``lisa_player_seturl`` 接收统一资源路径。底层由 ``stream`` 模块解析并选择数据源。

常见输入类型：

- 本地文件：例如 ``/mnt/sdcard/test.mp3``
- HTTP/HTTPS：例如 ``https://example.com/test.mp3``
- PCM 推流：例如 ``stream://type=pcm&rate=16000&channel=1&bits=16``

PCM 推流示例
------------

当音频数据由应用持续推送时，先设置 ``stream://`` URL，再调用
``lisa_player_put_stream_data`` 写入数据。

.. code-block:: c

   PLAYER_HANDLE player = lisa_player_create("pcm-stream", 0);

   lisa_player_seturl(player, "stream://type=pcm&rate=16000&channel=1&bits=16");
   lisa_player_play(player);

   while (has_pcm_data()) {
       uint8_t *data = get_pcm_data();
       uint32_t size = get_pcm_size();
       lisa_player_put_stream_data(player, data, size, 100);
   }

   /* data == NULL 且 size == 0 表示流结束 */
   lisa_player_put_stream_data(player, NULL, 0, 100);

播放控制
--------

常用控制接口：

- ``lisa_player_play``：开始播放。
- ``lisa_player_pause``：暂停。
- ``lisa_player_resume``：恢复。
- ``lisa_player_resume_sync``：同步恢复。
- ``lisa_player_stop``：异步停止。
- ``lisa_player_stop_sync``：同步停止。
- ``lisa_player_reset``：重置播放器内部状态。

同步接口会等待内部线程完成对应动作。应用线程调用同步接口时，需要避免在播放器事件
回调中反向等待播放器自身，否则容易形成阻塞。

Seek
----

Seek 相关接口：

- ``lisa_player_seek(player, seek_ms)``
- ``lisa_player_seek_sync(player, seek_ms)``

``seek_ms`` 单位是毫秒。是否支持 seek 取决于输入源和格式：

- 本地文件通常更容易支持 seek。
- HTTP 音频需要底层支持 Range 或可重新定位读取。
- 直播流、部分 HLS、未知长度流可能不支持 seek。

状态和进度查询
--------------

常用查询接口：

- ``lisa_player_get_state``：播放器状态。
- ``lisa_player_get_duration``：总时长，单位通常为毫秒。
- ``lisa_player_get_pos``：当前播放位置。
- ``lisa_player_get_format``：当前音频格式。

状态枚举包括：

- ``PLAYER_ST_NONE``
- ``PLAYER_ST_READY_TO_PLAY``
- ``PLAYER_ST_PREPARED``
- ``PLAYER_ST_PLAYING``
- ``PLAYER_ST_PAUSED``
- ``PLAYER_ST_STOPED``
- ``PLAYER_ST_PLAYBACK_COMPLETE``
- ``PLAYER_ST_ERROR``

事件回调
--------

应用可通过 ``lisa_player_set_callback`` 注册事件回调。

常见事件：

- ``PLAYER_EVT_PREPARED``：缓冲/准备完成。
- ``PLAYER_EVT_PLAYING``：开始播放。
- ``PLAYER_EVT_PAUSED``：已暂停。
- ``PLAYER_EVT_STOPED``：已停止。
- ``PLAYER_EVT_NEARLY_COMPLETE``：即将播放完成。
- ``PLAYER_EVT_PLAYBACK_COMPLETE``：播放完成。
- ``PLAYER_EVT_SEEKING``：seek 中。
- ``PLAYER_EVT_SEEK_COMPLETE``：seek 完成。
- ``PLAYER_EVT_ERROR``：播放错误。

音量
----

``lisa_player_set_vol`` 设置播放器音量。当前接口使用整数音量值，通常范围为 0 到
100，具体处理由 ``lisa_track`` 和 ``utils/volume`` 完成。

Micro Player
------------

Micro Player 提供轻量播放接口：

- ``lisa_player_micro_create``
- ``lisa_player_micro_play``
- ``lisa_player_micro_stop``
- ``lisa_player_micro_set_vol``
- ``lisa_player_micro_destory``

它适合提示音、短音频或资源较小的播放场景。复杂控制和完整状态管理仍建议使用普通
player API。

错误处理
--------

API 返回 ``PlayerErr``。常见错误包括：

- ``PLAYER_INVALID_HANDLE``：播放器句柄无效。
- ``PLAYER_INVALID_PARAM``：参数错误。
- ``PLAYER_INVALID_STATE``：状态不允许执行当前操作。
- ``PLAYER_DEMUX_ERR``：解封装失败。
- ``PLAYER_DECODE_ERR``：解码失败。
- ``PLAYER_PLAY_ERR``：输出失败。
- ``PLAYER_AUTH_FAIL``：内部鉴权失败，开源默认配置关闭该路径。

使用建议
--------

- 每个 ``create`` 必须配对 ``destory``。
- 切换 URL 前建议先 stop/reset，避免旧流水线未释放。
- 事件回调中避免执行耗时操作。
- 对在线音频，应用侧应准备好网络断开和超时错误处理。
