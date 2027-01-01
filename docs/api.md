# Switch Uploader 请求格式（给电脑端）

两个接口各自独立，**一次请求只传一个文件**：请求体就是文件原始字节（不是 multipart、不是 base64），元数据放在请求头里。任意 `2xx` 视为成功，响应体不解析。

两个路径都以 `/api/nintendo/switch/` 开头（和 3DS 版的 `/api/nintendo/3ds/` 区分开，电脑端需要新增这两个路由，或转发到现有处理逻辑）。

所有地址都来自 Switch 上的 `sdmc:/switch/switch-uploader/config.txt`（默认 `base=http://192.168.5.42:5178`）。

## 1. 活动记录（NX-Activity-Log export.json）

```
POST /api/nintendo/switch/upload
Host: 192.168.5.42:5178
User-Agent: switch-uploader/1.0
Content-Type: application/json
X-File-Name: export.json
Content-Length: 1505620
Connection: close

<export.json 原始字节>
```

- 固定文件：`sdmc:/switch/NX-Activity-Log/export.json`，`X-File-Name` 固定为 `export.json`
- 请求体和 3DS 的 `play_events.log` 完全不同：这里是完整 JSON 文件，需要电脑端按 JSON 解析（现有 `/api/nintendo/3ds/upload` 只认文本格式，收到会返回 `400`）
- 整份文件一次 POST 过来，不需要按行拆分

## 2. 截图（Switch 相册 jpg）

```
POST /api/nintendo/switch/uploadPic
Host: 192.168.5.42:5178
User-Agent: switch-uploader/1.0
Content-Type: image/jpeg
X-File-Name: 2026121722134500-6010DF5DF224717F365FCCB1DDB53652.jpg
Content-Length: 273905
Connection: close

<jpg 原始字节>
```

- 和 3DS 版 `/api/nintendo/3ds/uploadPic` 的传法一致：原始字节直传，只是 `Content-Type` 是 `image/jpeg`（不再有 BMP）
- `X-File-Name` 是 SD 卡上的原始文件名（`<YYYYMMDDHHMMSS00>-<32位TitleID>.jpg`），不含路径
- 批量上传 = 连续 N 个这样的请求，按文件名从新到旧依次发出；每张独立成败，失败不影响后续
- 不需要转码，原样保存即可（可沿用 3DS 接口那种返回 `200` + `sourceFormat: jpeg`、`converted: false` 的风格）
- 来自机内相册的图同样是 jpg，请求格式不变（`X-File-Name` 一样）
- 建议单文件上限 8 MB（实际截图 90–300 KB）
