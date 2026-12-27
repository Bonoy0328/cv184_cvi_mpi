# KY50 五寸 K13/K15 单系统 U 盘升级

**V2026122702 起默认晴屿 V2-01。** [当前电脑 USB 整包和构建步骤](../DEVELOPMENT.md#ky50-qingyu-usb)包含新引导帧与 Linux 进度条。晴屿进入「管理 → U 盘工具 → 固件升级」。下文显式选择 V1 的命令用于复现旧版。默认 V2 打包使用 SDK 重建的 BOOT，并核对设备树与原底包一致。

从 V2026122307 开始，正常升级由内存程序在当前 Linux 内核下写入并校验，完成后重启一次。安装顺序、关键日志和后续出包请先看 [在线升级说明](ONLINE.md)。下文的两次重启流程适用于 fix2 旧系统及独立 Recovery。

适用于 CV1842HP、256 MiB SPI NAND、2 KiB 页、128 KiB 擦除块的测试板。LCD_RST 接 K13，Wi-Fi 使能接 K15。沿用三项识别、授权、J6 交给 Linux、SD0 禁用、指纹头可选的常规版本。

**实板已确认 fix2 升级成功，当前基线为 V2026122305 基础版和 V2026122306 升级包。** 使用 `SDK/install/ky50_k13_k15_usb_update_20261223_fix2/` 内的配套文件。已成功升级的设备无需再烧基础版。

停用 V2026122301～V2026122304 两组测试包。V2026122301 的恢复程序在进度 0% 处发生 ARM 对齐异常。已提交请求的板子会再次进入故障程序，拔盘或替换 U 盘文件无法修复。V2026122303 的首次实板测试又遇到升级请求比对失败。

## 首次安装和现场升级

1. 首次用电脑安装带恢复分区的基础版。先备份本板授权、用户数据及配置，尤其是 `/mnt/cfg/ky50-ui`、`/mnt/system/ky50-data` 和 `/mnt/data` 中需要保留的内容。**电脑整包会重写 FIP、SYSTEM、CFG、DATA 等分区。** 不要将一块板的授权交给另一块板。
2. 拔掉 U 盘，解压 `ky50_k13_k15_recovery_2026122305_USB.zip`，运行与 `partition_spinand.xml` 同目录的 `flash_cv184x.bat`。完成后拔下烧录线，断电再上电。检查首页和「菜单 → U盘功能」的 V2026122305。
3. 将单独的 `KY50_UPDATE.zip` 原样放在 FAT32 U 盘第一分区根目录。不要解压、改名或放入子目录。只接一个 U 盘，插在 J8。不要把电脑整包或 SDK 的 `upgrade.zip` 复制过去代替。
4. 进入「菜单 → U盘功能」，点「检测升级包」。核对 V2026122306，点「开始升级」后可以取消。点「确认重启升级」才提交请求。保持供电和 U 盘连接，设备重启进入独立恢复环境，校验、写入、读回后再次重启。
5. 回到 U 盘功能页，核对当前版本已更新。再次检测应提示只允许更高版本。再核对已有授权状态、用户数量、配置和网络。首组测试包使用相同内核、设备树和主应用，更新版本记录及配套校验程序，仍实际重写两个系统分区。

### 异常处理

- 检测失败时先检查 J8、FAT32、文件名、签名、设备型号和版本。旧版用 NFS 仅替换应用，不能获得恢复分区。
- 提交后若还没开始擦写，恢复环境会等待原包。无盘等错误连续 15 次未取得可用包时会撤销请求返回原系统，间隔 2 秒，校验耗时另计。若插入的包本身有效但与提交的请求不符，会直接提示并撤销未锁定的请求。
- 恢复环境中 0% 检测 U 盘，1% 验签，2%～29% 读盘及校验，30% 起进入安装。验签可能很快，查串口 `verifying signature` 和 `checking BOOT and ROOTFS` 可区分阶段。读盘线程连续 60 秒无进展时，未开始写入的设备撤销请求并重启。若上次写入已开始，保留请求并提示使用原升级盘重启。写入和读回阶段不使用此超时。
- **擦写开始后无法自动回滚旧系统。** 中断后保留同一份升级包并重启。恢复程序会检查请求记录和包标识，等待原包并重新写入。若已完成写入但标记尚未清除，会先核对目标内容。
- 发生介质错误或校验失败时，保留串口日志。反复失败、恢复环境损坏或新系统自身不能启动时，通过电脑 USB 烧录恢复。勿在维护中的正式设备上做断电测试。
- 本版签名密钥供开发测试。量产须换成单独保管的产品密钥，重新制作基础版并验证公钥匹配。开发机私钥不要上传、复制到 NFS 或放进交付包。

## 分区与启动

| MTD | 分区 | 起始偏移 | 大小 | U 盘升级中的访问 |
|---|---|---|---|---|
| 0 | fip | 0 | 2560 KiB | 保持原样 |
| 1 | BOOT | 0x280000 | 8 MiB | 独立环境最后写入并读回 |
| 2–4 | MISC、ENV、ENV_BAK | 0xa80000 起 | 合计 640 KiB | 保持原样 |
| 5 | ROOTFS | 0xb20000 | 70 MiB | 独立环境先写入并读回 |
| 6–8 | SYSTEM、CFG、DATA | 0x5120000 起 | 20、4、4 MiB | 恢复环境不挂载 |
| 9 | RECOVERY | 0x6d20000 | 8 MiB | 独立 FIT，仅首次安装写入 |
| 10 | UPSTATE | 0x7520000 | 1 MiB | 请求和断电恢复记录 |

常规系统的 /system/ky50-ui 位于只读 ROOTFS。/mnt/system 是另一个可写分区。旧分区及设备号保持不变，正常启动时仍按原挂载流程处理。单系统只保留一份业务系统。

- [升级界面](../upgrade_ui.c) 通过子进程调用 [校验工具](agent.c)。[读盘逻辑](usb.c) 将 J8 的 /dev/sda1 或无分区表的 /dev/sda 只读挂载，并禁用执行、设备节点和 setuid。主应用复核用户选定的升级包及现有 RECOVERY 镜像，只有 UPSTATE 允许写入。
- [签名格式](package.py) 与 [校验实现](package.c) 使用单个无压缩 ZIP 成员 ky50.bin。112 字节小端清单包含设备标识、恢复 ABI、单调版本号、两个长度及 SHA-256。后跟 64 字节 Ed25519 签名、原始 FIT、原始 UBI。仅接受规定格式，不解包文件路径、不执行外来脚本。版本检查针对当前系统，无硬件防回滚计数器。
- [U-Boot 入口](../../../../u-boot-2021.10/board/cvitek/cv184x/ky50_recovery.c) 保留原厂电脑下载优先级。普通启动走 NAND，存在有效请求则由 U-Boot 从固定位置读取独立 FIT，设置 rdinit=/init，不指定 ubi.mtd。恢复环境运行自己的内核及内存文件系统。原厂 USB 下载会重置 ENV，因此默认分区表和运行时分区表均须包含末尾两项。
- [恢复入口](recovery.c) 仅以 PID 1 在带恢复参数的内核中工作。检查没有挂载业务 UBI，将两个镜像完整放入内存并重新验签，再按 [Flash 逻辑](flash.c) 擦写。校验设备名、编号、偏移、大小、页大小、可用好块。跳过已标记坏块，出现新写入错误时停止。CRC 校验的请求保存在两个独立好块的首个页面，第二页标记写入阶段。两个镜像读回 SHA-256 均正确后才清除记录。
- 串口可用 `cat /proc/mtd`、`cat /etc/ky50-version`、`/system/ky50-ui/ky50_update check` 做只读核对。恢复过程查找 `KY50: USB recovery pending` 和 `KY50 recovery`。错误号见 [package.h](package.h)。

## 构建与回归

在本工作区 SDK 目录执行以下命令，沿用当前 cv1842hp_wevb_0014a_spinand 的 SDK 配置和小核 UART1 已禁用的源码。仅首次制作基础版时需要构建 U-Boot 和 FIP。

```bash
source build/envsetup_soc.sh
CHIP=cv1842hp BOARD=wevb_0014a_spinand cvi_setup_env
export KY50_EARLY_DISPLAY=1 KY50_LCD_RST_K13=1 KY50_RECOVERY=1 KY50_P12_INPUT=1 KY50_UI_VERSION=1
build_uboot
cd cvi_mpi/sample_app/ky50_ui
make -j6 TARGET=board KY50_LCD_RST_K13=1 KY50_WIFI_EN_K15=1 KY50_P12_INPUT=1 KY50_UI_VERSION=1 \
  KY50_ENABLE_FACE=1 KY50_ENABLE_PALM=1 KY50_ENABLE_FINGERPRINT=1 ky50_ui ky50-vi kernel
make -j6 -C ../ky50_audio module
KEY=../../../../.ky50-signing/ky50-k13-k15-dev.pem
python3 upgrade/release.py --key "$KEY" --first 2026122311 --version 2026122312 \
  --output ../../../install/ky50-recovery-build
python3 upgrade/tests.py "$KEY" ../../../install/ky50-recovery-build/KY50_UPDATE.zip
```

输出目录要求为空。先检查设备和镜像版本，避免重复发布同一版本号。签名私钥使用权限 0600 的 Ed25519 PKCS8 PEM。首次建立全新的签名体系才运行 `python3 upgrade/package.py --new-key 路径`，该命令拒绝覆盖已有密钥。

后续单独生成 U 盘包，传入**已烧录基础版的 recovery.spinand**，无需重新生成恢复分区。恢复镜像摘要须与板端逐字节一致。

```bash
BASE=../../../install/ky50_k13_k15_usb_update_20261223_fix2/ky50_k13_k15_recovery_2026122305
python3 upgrade/release.py --key "$KEY" --version 2026122309 \
  --recovery "$BASE/recovery.spinand" --output ../../../install/ky50-release-2026122309
```

打包脚本默认使用 20261223 串口和 USB Host 版作九分区底包。除主程序和升级文件外，[release.py](release.py) 的 `RUNTIME` 会将 `run.sh`、J19 驱动、VI 热启动修复、AI 1.1 和 AO 2.1 写入 ROOTFS 并回读核对。电脑整包还带有 `tools/sip_desk.py`。制作前先编译对应驱动，核对版本，避免回退到旧的采集或录放音接口。V1 的复现命令和验收范围见[对讲烧录版](../DEVELOPMENT.md#ky50-sip-usb)。

若要发布其他内核、驱动、模型或资源，先准备匹配的九分区底包，明确传入 `--base` 并核对所在硬件及恢复 ABI。不要直接用通用 SDK 输出目录覆盖 KY50 资源。构建依赖 Python cryptography、Pillow、Noto CJK 字体、cpio、squashfs-tools、SDK 的 mkimage、dumpimage、ubinize 和交叉工具链。

## 2026-12-23 首次实板升级在 0% 处崩溃

旧版串口出现 `Unhandled fault: alignment exception (0xa21) at 0xb6c705bb`，随后 `Attempted to kill init! exitcode=0x00000007`。U-Boot 已进入恢复分区，Linux 也已启动 /init。异常发生在首次调用 `progress(0)`，早于 `usb_read` 和系统分区擦写。请求还在 UPSTATE，因此重启后重复进入恢复环境。

ST7102 开机缓冲区的物理基址是 `0x88000000`，每行 1472 字节，RGB888 每个像素 3 字节。进度条第一个奇地址像素为 `435 × 1472 + 41 × 3 = 0x9c5bb`。故障页及页内偏移对应 `0x8809c5bb`。旧 /init 的 Thumb-2 反汇编在 0x114f2 处把 3 字节复制编译成了半字写 `strh.w` 和字节写，设备映射上的非对齐半字写导致 PID 1 收到 SIGBUS。

新 [recovery.c](recovery.c) 对背景、文字、进度条统一使用三个 volatile 字节写。仅恢复程序增加 `-mno-unaligned-access`。回读成品 initramfs 的 /init，使用 `arm-none-linux-musleabihf-objdump -d -Mforce-thumb init` 检查三个循环向帧缓冲区只发出 STRB 系列指令。后续修改显示逻辑或更换编译器时应复查实际指令。普通主机内存可接受非对齐写，单靠主机模拟无法验证该硬件约束。

## 2026-12-23 恢复环境报告 media error 9

V2026122303 → V2026122304 已通过 0% 绘图、USB 枚举、签名和镜像校验，随后多次打印 `media error 9`，没有进入 30% 安装阶段，自动回到 V2026122303。`9` 为 E_CHANGED，表示目标版本或 64 字节包标识不一致。旧串口日志没有分别打印两端的值，无法追溯当时哪个字段不同。

回到普通系统后，在同一块板和同一只 U 盘上通过 SSH + 只读 NFS 验证。签名清单的 SHA-256 为 `641fc85923f01e70217302a526c0854ed297e938d1b885f4e3a2a7ab30166634`。原装 ky50_update、恢复程序编译参数的检查工具、memfd 模拟的请求及缓存校验线程都得到相同结果，未复现差异。

V2026122305 将摘要转十六进制改为固定查表，保留原始 64 字节小写 ASCII 格式及完整比对。启动时保留请求快照，读盘校验后再次读取 UPSTATE。快照与记录不同则停止，两个副本及写入锁保持不变。签名包与记录不同则打印 `mismatch`、`request id` 和 `USB id`，按是否进入写入阶段决定撤销或保留请求。安装函数仍会再次检查记录。

- 配套 V2026122306 的清单标识为 `89b42687c2e41e94905f9466b39d96429809d32a9e154cb387c8b5c4f329a97e`。V2026122305 提交该包时请求 CRC 应为 `679765e8`。普通系统内的 ARM 内存模拟结果一致。
- 现场只读定位可以在开发机运行 `dd if=KY50_UPDATE.zip bs=1 skip=38 count=112 status=none | sha256sum`，对比串口包标识。此偏移仅适用当前固定格式。不要将整个 ZIP 的 SHA-256 与清单标识混用。
- 主机回归分别注入目标版本差异和标识末字节差异，均应返回 E_CHANGED。测试日志中的两条模拟 mismatch 为预期拒绝。

## 2026-12-23 验证范围

- 480×854 主机触摸模拟通过。未检测时升级键禁用，检测通过后允许确认及取消。八个菜单与 100 轮页面切换通过。
- 主机用实际签名升级包验证了错误签名、错误板型、同版、降版、镜像篡改、截断、额外文件及非法路径。常规文件模拟已标记坏块、容量不足、读回损坏及四处中断后重试。不能据此认定物理断电测试通过。
- 解包回读 FIP、恢复 FIT、initramfs、CIMG、UBI 和 SquashFS。原板通过 SSH + 只读 NFS 使用 ARM 工具验证完整升级包，耗时 3.77 秒，同版被拒绝。测试没有写板端 Flash。
- 修复版在 V2026122305 和 V2026122306 的 ROOTFS 中均核对了 RECOVERY 长度和摘要。主机 [recovery_test.c](recovery_test.c) 覆盖全部 101 档进度、每行尾部留白、无盘、完整签名包及写入前后两种读盘超时，ASan 和 UBSan 均通过。
- 现场在 K13/K15 测试板上使用 fix2 配套文件，从「菜单 → U盘功能」确认重启后进入独立恢复程序，用户反馈升级成功。此次测试没有通过 SSH 再读升级后的版本号，也没有在真实 NAND 擦写中人为断电或使用已有业务数据验证保留情况。
