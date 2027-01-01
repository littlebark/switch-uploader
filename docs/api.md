# Switch Uploader 请求格式（给电脑端）

两个接口各自独立，**一次请求只传一个文件**：请求体就是文件原始字节（不是 multipart、不是 base64），元数据放在请求头里。任意 `2xx` 视为成功，响应体不解析。

所有地址都来自 Switch 上的 `sdmc:/switch/switch-uploader/config.txt`（默认 `base=http://192.168.5.42:5178`）。

## 1. 活动记录（NX-Activity-Log export.json）

```
POST /api/nintendo/3ds/upload
Host: 192.168.5.42:5178
User-Agent: switch-uploader/1.0
Content-Type: application/json
X-File-Name: export.json
Content-Length: 1505620
Connection: close

<export.json 原始字节>
```

- 固定文件：`sdmc:/switch/NX-Activity-Log/export.json`
- ⚠️ 现有 `/api/nintendo/3ds/upload` 是按 3DS `play_events.log` 的文本格式解析的，收到 JSON 会返回 `400`。电脑端加好 JSON 分支（或给个新路径）后，改 `config.txt` 里的 `log_path=`（或 `log_url=`）即可，不用重编 NRO。

## 2. 截图（Switch 相册 jpg）

```
POST /api/nintendo/3ds/uploadPic
Host: 192.168.5.42:5178
User-Agent: switch-uploader/1.0
Content-Type: image/jpeg
X-File-Name: 2026121722134500-6010DF5DF224717F365FCCB1DDB53652.jpg
Content-Length: 273905
Connection: close

<jpg 原始字节>
```

- `X-File-Name` 是 SD 卡上的原始文件名（`<YYYYMMDDHHMMSS00>-<32位TitleID>.jpg`），不含路径
- 批量上传 = 连续 N 个这样的请求，按文件名从新到旧依次发出；每张独立成败，失败不影响后续
- 现有 `/api/nintendo/3ds/uploadPic` 已实测兼容：返回 `200`，`sourceFormat: jpeg`、`converted: false`，原样保存（例如 `Y:\游戏机导出数据\3ds\images\<原文件名>`）
- 来自机内相册的图同样是 jpg，请求格式不变（`X-File-Name` 一样）
- 建议单文件上限 8 MB（实际截图 90–300 KB）
