# KY50 在 U 盘功能页写入固件

适用机型为 5 寸 KY50，CV1842HP SPI NAND，LCD_RST 接 K13，Wi-Fi 使能接 K15。保持单系统和已验证的独立恢复分区。原始分区表、格式及断电恢复说明见 [单系统升级记录](README.md)。

## 安装顺序

两个文件都叫 `KY50_UPDATE.zip`，在 `SDK/install/ky50_k13_k15_online_update_20261223/` 下按目标版本号分目录存放。每次只将对应目录里的 ZIP 原样复制到 FAT32 U 盘第一分区根目录，替换旧文件，不解压。只接一个 U 盘，用 J8。操作前备份本机授权、用户和配置，过程中请勿拔盘或断电。

| 当前版本 | 复制哪个目录里的 ZIP | 确认后的行为 |
|---|---|---|
| V2026122306 | 2026122307 | 旧系统按原流程重启进入 Recovery，安装后再启动新系统。本次用来装入新的 PID 1 移交逻辑。 |
| V2026122307 | 2026122308 | 检测后点「开始升级 → 确认安装」。在当前内核下完成缓存、校验、写入、读回，最后重启一次。 |
| V2026122308 及之后的同系列在线版 | 更高版本的签名包 | 沿用在线写入流程。请勿重复安装同版。 |

无恢复分区的旧机可以直接用 V2026122309 电脑 USB 整包安装。整机烧录会覆盖业务数据。已经使用 fix2 恢复分区的设备可以继续使用配套 U 盘升级流程。

## V2026122309 电脑 USB 整包

`SDK/install/ky50_k13_k15_factory_2026122309/ky50_k13_k15_online_2026122309_USB.zip` 使用 V2026122308 的主应用和 fix2 的恢复镜像。先备份授权、用户库和配置，拔掉 U 盘，解压后运行与 `partition_spinand.xml` 同目录的 `flash_cv184x.bat`。整包重写 SYSTEM、CFG 和 DATA。烧录完成后拔掉烧录线，断电再上电。

此版更新了 root 账号的默认 SSH 密码，保留串口自动登录设置。解包回读验证了 `/etc/shadow` 的权限为 0600，通过 QEMU 调用镜像中 ARM musl 的 `crypt()` 验证完整密码和截短密码。尚未进行 V2026122309 烧录后的实板 SSH 登录。

## 实现与约束

1. [升级页](../upgrade_ui.c) 通过独立进程检测 USB 包。确认前可取消，确认后禁止返回或重复操作。[stage.c](stage.c) 在单独的 tmpfs 上缓存一份完整 ZIP，检查 SHA-256、Ed25519、型号、版本、检测时记录的包标识、分区布局、好块容量和已安装的 Recovery 摘要。保留至少 16 MiB 内存预算。数据来自只读挂载的 U 盘，可执行程序仅来自只读 ROOTFS。
2. [release.py](release.py) 把静态链接的 `ky50_ram_init` 放入系统，配置 BusyBox 的 `::restart:/ky50-ram/init`。只有缓存和校验成功后才发布该入口。界面保存 LVGL 页面上部到内存，向 PID 1 发送 SIGQUIT。BusyBox 运行原关机脚本并替换 PID 1，内核继续运行。普通关机仍正常卸载。升级时保留 tmpfs，应用结束采集、算法和服务，释放 VO，保持 DSI、背光及复位脚状态。
3. [online.c](online.c) 仅允许 PID 1 运行。确认原根设备与 ubi0 对应的 mtd5，使用 pivot_root 进入 tmpfs 并迁移 dev、proc、sys。[显示子进程](online_display.c) 只使用 VO，接管升级画面。首次出帧后再次验证内存包并比对标识。通过只读映射访问 ZIP 中两个连续的原始镜像，避免在 DDR 上再保留一整份镜像。
4. 正常卸载旧挂载点和根目录。运行 UBI_IOCVOLRMBLK、UBI_IOCDET 并检查 sysfs。任何释放失败均在擦写前停止。禁止使用强制卸载或延迟卸载来跳过根分区检查。再次检查 Recovery、分区和容量后，才写入两份 UPSTATE 记录。
5. [flash.c](flash.c) 在擦除系统区之前设置并读回写入锁。先写 ROOTFS，读回通过后写 BOOT，两个读回摘要均正确才清除请求并重启。SYSTEM、CFG、DATA 不作为升级目标。正常流程不改分区表、FIP 或 RECOVERY。

## 串口核对与异常处理

- 正常顺序为 `KY50 online RAM init`、`verified`、`old root unmounted`、`ROOTFS detached`、`UPSTATE armed`、`BOOT and ROOTFS readback OK, UPSTATE cleared`、`result=0`。最后才应出现一次新的 U-Boot。移交时 SSH 断开是预期行为。
- 确认之前的检测或缓存失败可在当前页面重试。移交后、设置保护标记之前出错会重启原系统，串口记录阶段和错误码。若已提交有效请求，启动时由原 Recovery 判断如何继续。
- 安装阶段发生错误会停止并保留恢复请求。确认串口报错且已停止后，保留原升级盘再重启。单系统擦写中断后，需要使用同一份包完成恢复。不要手动擦除 UPSTATE。
- 首次从旧版过渡时仍会出现 `KY50: USB recovery pending`。在线安装正常完成后不应出现这行。

## 后续出包

在 ky50_ui 目录使用 [构建说明](README.md) 中的 K13/K15 三项识别配置编译后执行。复用原板的恢复镜像和同一测试签名体系。请将示例版本号改成实际未使用的更高版本，输出目录必须为空。

```bash
KEY=../../../../.ky50-signing/ky50-k13-k15-dev.pem
make kernel KY50_WIFI_EN_K15=1
BASE=../../../install/ky50_k13_k15_usb_update_20261223_fix2/ky50_k13_k15_recovery_2026122305
HASH=../../../../.ky50-signing/ky50-k13-k15-root.crypt
OUT=../../../install/ky50-online-2026122310
python3 upgrade/release.py --key "$KEY" --root-hash "$HASH" --recovery "$BASE/recovery.spinand" --version 2026122310 --output "$OUT"
python3 upgrade/tests.py "$KEY" "$OUT/KY50_UPDATE.zip"
```

带工厂门铃测试的应用需要 `kernel/ky50_io.ko` 2.0。打包脚本会将新模块与应用一起替换进 ROOTFS，防止沿用旧底包的 J19 驱动。执行 `make kernel` 前应使用和目标机一致的内核构建目录。

如只出电脑 USB 整包，在上述 `release.py` 命令中增加 `--factory-only`，使用新的版本号和空目录。该模式复用指定的恢复镜像，使用本地已构建的带恢复支持的 FIP。核对 ZIP 旁的 SHA-256 和包内 `SHA256SUMS`，跳过仅适用于 U 盘升级包的 `tests.py`。

两类包都会替换 ROOTFS。自 V2026122309 起，打包脚本默认读取工作区 `.ky50-signing/ky50-k13-k15-root.crypt` 中的单行 SHA512-crypt 哈希，权限 0600。显式指定 `--root-hash` 可在文件缺失时中止打包，避免换开发机后回到旧底包密码。不要将明文密码写入命令行、源代码或文档。

测试密钥仅用于开发，私钥不得打入升级包。主机测试会生成 `build/upgrade/test/online-test-arm`。以只读 NFS 运行时传入 ZIP 路径、前一版本号和清单标识。这个工具仅访问匿名内存，不测试根目录切换或真实 NAND 擦写。

## 2026-12-23 验证记录

- 两份 ZIP 均为 39,866,030 字节，分别通过 18 项主机校验。已解出目标 ROOTFS，核对版本、inittab、静态安装程序及恢复镜像摘要。两份包中的 BOOT 与原 fix2 相同，主应用功能相同，系统版本记录及版本检查程序不同。LVGL 实际触摸回调和 100 轮页面切换测试通过。
- 通过只读 NFS 在 ARM 板上分别缓存两份包，验证签名、清单标识和内存映射中的 FIT、UBI 起始位置。测试前后 MemAvailable 分别为 96,800 和 96,756 KiB。
- 现场由 V2026122306 安装 V2026122307。启动后通过 SSH 核对了版本、BusyBox、移交入口和 ky50_ui、ky50_update、ky50_ram_init 三个程序，摘要与包内一致。
- 现场确认 V2026122307 → V2026122308 在升级页完成写入后只重启一次。重启后「菜单 → U盘功能」显示 V2026122308。
- 切换到内存安装环境时实屏短暂黑了一次，随后恢复升级画面。主应用在 `media_display_stop()` 释放视频帧并关闭 VO，安装程序在 `online_display()` 重新启用 VO 并送出首帧。两者之间可能出现显示空档，尚未测量持续时间。此时请保持供电和 U 盘连接。
- 模拟坏块和四处写入中断的测试均通过。没有进行实际 NAND 擦写期间的拔电测试，也没有比对升级前后的授权和业务数据。
