# switch-uploader

大气层（Atmosphère）下的 Switch 自制应用（NRO）：把 **NX-Activity-Log 的 export.json** 和**虚拟系统相册截图（jpg）**通过 HTTP POST 发到电脑上的服务。

- 相册页带缩略图，可单张勾选、全选后批量上传；mp4 录屏忽略
- 只读虚拟系统（emuMMC）的相册，不碰机身原系统的相册
- 尝试读取虚拟系统的机内（NAND）相册，读不到时给出提示
- 地址只需改 SD 卡上的 `config.txt`，不用重新编译

同类的 3DS 版本见 [3ds-uploader](https://github.com/littlebark/3ds-uploader)，电脑端接口约定见 [`docs/api.md`](docs/api.md)。

## 安装

1. 取 `dist/switch-uploader.nro`（或 Release 里的资产、或自行构建的 `switch-uploader.nro`）
2. 放到 SD 卡 `sdmc:/switch/switch-uploader/switch-uploader.nro`
3. 在 hbmenu（相册里按 R 或按 R 启动任意游戏 / 直接进相册的 hbmenu）里启动 **Switch Uploader**
   - 想拿完整内存可以“按住 R 点开相册里的游戏”进 hbmenu（title override）；相册里直接启动（applet 模式）一般也够用
4. 首次启动会在同一目录生成 `config.txt`；默认 `base=http://192.168.5.42:5178`，按自己电脑的地址改即可

也可以用电脑直接推送运行（调试用）：hbmenu 按 `Y` 进 netloader，然后

```
C:\devkitPro\tools\bin\nxlink.exe -a 192.168.5.26 switch-uploader.nro
```

或走 FTP 覆盖 `switch-uploader.nro` 后重新启动。

## 使用

主页有两张卡片，十字键上下选，`A` 打开：

- **Activity Log**：上传 `sdmc:/switch/NX-Activity-Log/export.json`（`POST` 原始 JSON 请求体，`Content-Type: application/json`）
- **Screenshots**：进入相册页

相册页：

| 按键 | 作用 |
|---|---|
| 十字键 | 移动光标（跨页会自动翻页） |
| `A` | 勾选 / 取消勾选当前图片 |
| `Y` | 全选 / 取消全选 |
| `X` | 上传选中项；没有选中时上传光标所在那张 |
| `L` / `R` | 上一页 / 下一页（每页 12 张） |
| `B` | 返回主页 |

- 每张图一次请求；上传时弹出进度框（`3 / 12 文件名`、成功/失败计数），结束后显示汇总，`A` 或 `B` 关闭；失败时显示第一条失败原因
- 上传在后台线程进行，结束后结果会留在底部状态栏
- 主页 `+` 退出

### 相册范围

只扫虚拟系统相册：读取 `sdmc:/emuMMC/emummc.ini`，取 `nintendo_path`（例如 `emuMMC/SD00/Nintendo`），扫 `sdmc:/emuMMC/SD00/Nintendo/Album/YYYY/MM/DD/*.jpg`；没有装 emuMMC 时才退回 `sdmc:/Nintendo/Album`。根目录那份属于原系统的相册不会被读。

机内（NAND）相册：启动时尝试用 `fsOpenImageDirectoryFileSystem(FsImageDirectoryId_Nand)` 挂载，成功就读当前运行系统（虚拟系统）的机内相册，和 SD 相册合并显示（文件后带 `NAND` 标记）；普通 NRO 可能没有这个权限，失败时主页与状态栏会提示“Console album not accessible”，并把机内截图按官方路径复制出来：**设置 → 数据管理 → 管理画面照片 → 系统内存里的照片 → 复制到 microSD**。想核对机内相册也可以用 DBI 的 MTP（`switch/dbi/DBI.nro`，按 `X` 启动 MTP 后电脑资源管理器里的 `Album`）。

## 配置：`sdmc:/switch/switch-uploader/config.txt`

```ini
base=http://192.168.5.42:5178
log_path=/api/nintendo/switch/upload
pic_path=/api/nintendo/switch/uploadPic
```

- `base`：电脑服务地址，**只支持 `http://`**（NRO 内没有 TLS）
- `log_path` / `pic_path`：拼在 `base` 后面的 POST 路径；接口改名只改这里
- `log_url` / `pic_url`（可选）：直接写完整 URL，会覆盖 `base + path`
- 改完重新启动应用生效；启动时文件不存在会自动生成上面的默认内容

请求格式（给电脑端）见 [`docs/api.md`](docs/api.md)：一次请求 = 一个文件，请求体是文件原始字节，文件名放在 `X-File-Name`，任意 `2xx` 算成功。

## 构建

本机工具链：`C:\devkitPro`（devkitA64 + libnx 4.12.0 + switch-tools，按 devkitPro 仓库的 `.pkg.tar.zst` 解包安装）。

```bat
cd switch-uploader
build.cmd
```

产物：`switch-uploader.nro`、`switch-uploader.nacp`。

- 依赖：`libnx`（`-lnx`）、`-lm`；JPEG 解码与字体渲染用单头文件 `include/stb_image.h`、`include/stb_truetype.h`（已随仓库提交）
- 字体：`romfs/Roboto-Regular.ttf`（Roboto，Apache License 2.0），打包进 NRO 的 RomFS
- 界面：libnx Framebuffer（RGBA8888），按 1280×720 设计；主机模式（1080p）自动按 1.5 倍缩放
- 网络：libnx 的 BSD socket（`socketInitializeDefault`），自己拼 HTTP/1.1 请求

## 源码结构

```
source/main.c      界面、输入、上传任务线程、弹窗
source/album.c     emuMMC 相册定位、SD/NAND 遍历、统一文件读取
source/thumb.c     缩略图缓存与解码线程（stb_image + 面积平均缩放）
source/net.c       HTTP POST（原始请求体 + X-File-Name）
source/config.c    config.txt 读写
source/canvas.c    2D 绘制：矩形/圆角/文字/图片（stb_truetype）
include/           头文件 + stb 单头文件
romfs/             打包进 NRO 的字体
docs/api.md        电脑端接口约定
```

## 已知限制

- 只支持 `http://`，不支持 HTTPS
- 只上传 `.jpg`/`.jpeg`，相册里的 `.mp4` 一律跳过
- 不做删除图片功能
- 机内相册读取依赖 `fsOpenImageDirectoryFileSystem(Nand)` 的权限，未在自制 NRO 下验证过，失败会自动降级为提示
- 每个请求的发送/接收超时 30 秒（局域网单张截图约 0.1–0.3 MB，足够）

## License

MIT，见 `LICENSE`。`romfs/Roboto-Regular.ttf` 为 Apache License 2.0（Roboto）。
