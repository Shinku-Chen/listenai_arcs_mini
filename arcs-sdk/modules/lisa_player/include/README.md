# include

该目录存放 `lisa_player` 对外公开 API。

```text
lisa_player.h
```

应用层和 SDK 集成层应只包含该头文件来创建、控制和查询播放器实例。`schedule`、
`stream`、`track`、`utils`、`avformat` 下的头文件属于模块内部实现，不作为稳定 SDK
接口承诺。

## 接口范围

- 播放器生命周期：create/destroy。
- 播放控制：play、pause、resume、stop、reset、seek。
- 状态查询：state、duration、position、format、version。
- 事件回调注册。
- 音量控制。
- stream 输入：`lisa_player_put_stream_data`。
- micro player 轻量播放接口。

## 修改约束

- `PLAYER_HANDLE` 保持 opaque，不暴露内部结构体。
- enum 数值保持兼容，除非规划明确的大版本 API 变更。
- 新增对外 API 时同步更新主 README、示例和上层组件调用。
- 不要把 `avformat` 内部结构作为新的公开 API 暴露。
