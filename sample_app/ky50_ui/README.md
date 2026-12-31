# KY50 触控 UI / RGB 实时预览

**五寸 K13/K15 · 默认晴屿 V2-01 · V2026122903**　[自定义滤波器默认关闭](DEVELOPMENT.md#ky50-spk-flat) · [U 盘升级包](../../../install/ky50_k13_k15_ui_v2_2026122903/KY50_UPDATE.zip) · [完整 USB 烧录包](../../../install/ky50_k13_k15_ui_v2_2026122903/ky50_k13_k15_ui_v2_2026122903_USB.zip) · [当前开发进度](../../../../Doc/KY50_触控UI与RGB预览开发记录及扩展指南.md#ky50-progress)

**显示与补光**　在「管理 → 系统设置 → 显示与补光」保存七项[亮度、定时和自动白光参数](DEVELOPMENT.md#ky50-light)。仅需临时调节时，用「硬件自检」最后一行的[背光和补光亮度测试](DEVELOPMENT.md#ky50-brightness-tests)。退出恢复测试前的状态。灯控 2.1、读卡 2.0 和音频输出 2.2 已随整包回读，待烧录后冷启动验收。

首页「密码」先输入工号，再输入 6～32 位数字密码。「门铃」支持[局域网 SIP 可视对讲](SIP_RTP.md)。有管理员时，点「管理」会在首页提示「请验证管理员」2 秒。管理员通过任一已登记方式正常开门后，30 秒内可点「管理」进入一次。回首页后须重新验证。详见[人员、卡片、密码和通行规则](USER_DATABASE.md)。

晴屿版的工厂页入口为「管理 → 系统设置 → 硬件自检」。指定 `KY50_UI_VERSION=1` 可构建旧界面。见[晴屿接入及双版本构建](DEVELOPMENT.md#ky50-qingyu)。单独执行 `make` 的默认开关与烧录版有差异，复现五寸三算法版请使用[第 28 节的构建参数](DEVELOPMENT.md#ky50-usb-2806)。

独立应用 `ky50_ui`，C + LVGL **9.6.0**，适用于当前已联调的 CV1842HP KY50 板、480×854 ST7102 模组、RGB GC2083。SDK 通用应用仍为 `ipcamera/solutions/ipcamera/src/app_ipcam_main.c`；本应用不接管其业务。第二阶段新增工厂测试和可选的板端本地安装／开机恢复，见下文。

**2026-12-22 · 五寸 K13/K15 版 · RTC 测试完成**　首页和待机页显示外置 U7 的北京时间，联网后自动校准。见[时钟与工厂测试](#ky50-rtc)和[实板测试记录](../../../../Doc/KY50_触控UI与RGB预览开发记录及扩展指南.md#ky50-rtc-auto)。本版保留人脸、掌静脉 R7、指纹和识别成功语音。旧 C25 板请按实际接线选择固件。

[当前开发指南](DEVELOPMENT.md#ky50-current) · [K13 构建](#ky50-k13-build) · [RTC 版 USB 固件与校验](../../../../Doc/KY50_触控UI与RGB预览开发记录及扩展指南.md#ky50-rtc-usb) · [播报排障](DEVELOPMENT.md#ky50-k13-audio)

## 产品功能开关与固件

### 五寸屏 LCD 复位接线（2026-12-17）

| `KY50_LCD_RST_K13` | J10.12 LCD_RST | Linux GPIO 控制器和偏移 |
|---|---|---|
| `0`（默认） | 原板 F2 / GPIOC25 | `3022000.gpio` 的 25 |
| `1` | 改线板 K13 / PWR_GPIO16 | `5021000.gpio` 的 16 |

K13 版仅适用于已断开 C25、J10.12 改接 K13 的板。K13 属于 1.8 V 域，不能同时接入外部 UART 发送端。原理图上的 UART4_RX 对应芯片的 UART2_RX 焊盘。U-Boot 与 Linux 设备树均禁用 UART4、UART2，K13 在 `0x030010c8` 的低三位选 GPIO 功能 3。触摸复位仍为 C18，背光仍为 A7。

使用下方完整构建流程时，改线板在 `build_uboot` 之前执行 `export KY50_LCD_RST_K13=1`，并保持到 ROOTFS 打包结束。切回原板时显式设为 `0`。两版均需让 FIP 和 ROOTFS 使用相同接线。单独编译 NFS 应用也要传入对应开关。K13 版串口和应用日志中应出现 `LCD_RST K13 PWR_GPIO16, TP_RST C18`。核对冷启动、接管预览、应用重启和触控。

### K13 识别成功播报

晴屿 V2 的人脸、掌静脉、指纹、门禁卡和工号加密码共用通行成功事件。通过后使用注册姓名播报“你好，张三，识别成功”。未填写姓名、姓名为空格或姓名无法转换为读音时，播报“你好，识别成功”。不会朗读工号。仅检测到目标、注册完成、识别失败和工厂开门测试均不触发播报。

音量默认 4 档，本次运行可在工厂 TTS 测试页选择 1～8 档。多人连续识别时按顺序播放，最多等待 4 条，超出时移除最早的待播提示。进入 TTS 或 SPK 测试页会停止当前播报并清空待播提示。识别和继电器控制无需等待语音完成。详见[开发指南第 8 节](../../../../Doc/CV184X_TTS开发记录与应用集成指南.md)。

### K13 工厂 TTS 测试（2026-12-17）

在「菜单 → 高级设置 → 工厂测试」第四行点击 **TTS测试**。默认使用拼音，输入一个音节后点候选字，左右箭头翻页。用「中/英」切到英文，支持大小写、空格。「数字」切换数字键盘，选择 1～8 档后点「播放」。默认第 4 档。播放键在合成和播放期间变成停止键，返回页面会取消当前任务。

每次最多输入 64 个字符，支持现有键盘的 6,756 个汉字。中文为普通话，英文按英语单词朗读，数字用普通话逐位朗读并保留前导零。中英音色不同，多音字按词表匹配。标点用于断句。播放前需选完候选字。中文和数字按声码器窗口边合成边播放，英文按连续英文片段合成后送入同一音频流。页面退出时清空文字。现有 SPK 测试仍播放固定 WAV。

流式播放需配套 `ky50_ui`、`tts/ky50_zh`、`spk/ky50_play` 和 `spk/ky50_ao.ko` 2.0。请用整个运行目录启动。实时日志的 `first_dma_ms` 从界面收到播放事件算到首个有声 DMA 周期，精度按 20 ms 周期估计。`gap_ms` 记录数据不足时驱动额外插入的静音。完整测量方法见开发指南第 7.5 节。

K13 的 `make package` 包含 TTS。C25 原板不提供 TTS 播放入口。详见[集成和测试记录](../../../../Doc/CV184X_TTS开发记录与应用集成指南.md)。应用代码入口为 [user_ui.c](user_ui.c)、[factory.c](factory.c) 和 [tts_task.cpp](tts_task.cpp)。每段中文由 [tts/ky50_zh](tts_mandarin.cpp) 单独合成，进程退出时回收模型动态库映射。主应用和辅助程序均使用链接参数 `--wrap=bmrt_launch_data`，替换视觉 SDK 后请重新确认调用路径。

### K13 工厂麦克风测试（2026-12-22）

接好 J15 麦克风和 J14 喇叭，在「菜单 → 高级设置 → 工厂测试 → MIC测试」点「开始录音」。电平条显示最近 100 ms 的峰值。手动点「停止录音」或等待 30 秒后自动停止，选择 1～8 档回放音量（默认 4 档），点「回放」。可以中途停止、重复回放。重新录音会替换上一段，退出该页会停止采集或回放、释放录音。录音未满 200 ms 时提示重录。

- [采集驱动](../ky50_audio/ky50_ai.c) 适配当前无 ALSA 声卡的 CV1842HP 固件。K13 的 `run.sh` 加载 `spk/ky50_ai.ko` 后只注册 `/dev/ky50-ai`。点击录音才独占 I2S0 RX、ADC、C23/C22 和 DMA，停止后恢复输入引脚和时钟。J15 接左路 C23，右路 C22 为喇叭参考，采集时静音右路。C24/C25 保留 DAC 功能。
- [应用采集](factory_mic.c) 每 20 ms 读取 960 个双声道 48 kHz 帧，左路采集增益保持 +30 dB。保留去直流、前 100 ms 静音和 20 ms 淡入。[麦克风降噪](mic_anr.c) 低通抽取到 16 kHz，以 160 点为一帧送入 CV184X 官方 `libcvi_ssp.a` 的 `CviAud_Algo_Process`。只启用 `AI_TALKVQE_MASK_ANR`，跟踪系数为 11，未开 AGC、AEC 和噪声门。每次录音独立初始化和释放。按 SDK 示例给输入和输出各留 320 个 short 的可写空间，有效数据各 160 点。跳过第一帧延迟，停止时补一帧零取出末帧。
- 电平条取降噪前峰值。降噪结果转为 24 kHz 单声道供匿名 `memfd` 回放，最多 1,440,000 字节。保留 30 秒上限和驱动超时关停。回放复用 [工厂播放器](factory.c) 和 `ky50_play --clear --level N --stream`，音量档位只调回放。
- **电脑试听（2026-12-25）**　常规启动不保存文件。现场调试时将环境变量 `KY50_MIC_EXPORT=once` 传给本次进程。只有第一次有效录音完成后才会在板端 RAM 中生成权限为 0700 的临时目录，路径见日志 `FACTORY_MIC exported=`。其中 `before.wav` 为降噪输入，`anr.wav` 为对齐后的降噪输出，两者均为 16 kHz、单声道、16 位 PCM，未经过回放均衡、音量或功放。两份文件权限为 0600，退出页面后可经 SSH 取回，核对 SHA-256 后清理。重启后板端文件消失。录音期间不依赖网络，未完成的录音不会导出。
- 在本目录执行 `make mic-test` 验证合成数据、自动停止和退出清理。执行 `make factory-test tts-test` 回归工厂功能、播报和取消逻辑。板端只看 `FACTORY_MIC`、`FACTORY_MIC_PLAY` 和内核 `ky50_ai`、`ky50_ao` 状态。出现录音失败先核对设备节点、ADC 时钟、DMA 和返回码。电平条无变化时再检查 J15 接线、偏置和输入通道。

**2026-12-22 实板验证**　K13/K15 版通过 SSH 和 NFS 运行。手动停止得到 4.48 秒录音，4 档和 8 档各回放 215,040 帧，两次均为 `gap_ms=0`，现场试听正常。重新录音后自动停在 30,000 ms，ADC 和 I2S0 时钟均已关闭。回放中返回，日志可见 `FACTORY_MIC cleared` 和 `result=cancel`，播放器已退出，进程已关闭录音描述符。现场确认重新进入时回放键变灰。本次摄像头未出帧，尚未验证相机和识别满负载下的录音。

**2026-12-25 ANR 实板验证**　V2026122401 基础版、K13/K15、未接摄像头，SSH + 只读 NFS 更新内存程序。官方 SSP 独立测试用已有语音完成一轮 30 秒和八轮 1 秒处理。工厂页 J15 实录 9.98 秒，ADC 削顶计数 0。导出的降噪前后 WAV 各 159680 点，互相关峰值偏移为 0。电脑端核对两份文件的 SHA-256，现场复听确认底噪几乎听不到、人声正常。未用本次电脑复听推断板载喇叭自身的底噪。

| 区间 | 降噪前 RMS | 降噪后 RMS |
|---|---:|---:|
| 1–3 秒与 6–9 秒，安静段全频 | −25.0 dBFS | −49.9 dBFS |
| 同一安静段，300–4000 Hz | −47.2 dBFS | −68.1 dBFS |
| 4–5.3 秒，含说话声的全频信号 | −19.4 dBFS | −20.2 dBFS |

这段录音在进入播放器前就有明显的 50 Hz、150 Hz 分量。实际耦合路径仍待硬件对照。上述电平来自一次实测，其他麦克风、供电和整机负载需要分别验证。

### K13 工厂扬声器测试（2026-12-17）

晴屿 V2 进入「管理 → 系统设置 → 硬件自检 → SPK测试」，V1 进入「菜单 → 高级设置 → 工厂测试 → SPK测试」。SPK 音量为 1～8 档，默认 4 档，保留至应用退出。播放时设置锁定，可点「停止」或返回。C25 复位版继续提示“音频已关闭”，不装载扬声器模块。

| 四类回放共用的设置 | 范围 | 默认 |
| --- | --- | --- |
| DnVQE | 开、关 | 开 |
| [播放滤波器](evidence/spk-filter/default.png) | 开、关 | 关 |
| 低频截止 | 100～1000 Hz，每步 10 Hz | 580 Hz |
| 高频截止 | 3.0～10.0 kHz，每步 0.1 kHz | 3.9 kHz |
| 软件增益 | 1%～400%，每步 1% | 200% |
| 限峰 | 满幅的 1%～100%，每步 1% | 100% |
| 五段均衡 | 五段可分别设 100～10000 Hz、−6～+6 dB、Q 值 0.3～5.0 | 关 |
| 加强压缩（关闭 DnVQE 时为动态压缩） | 开、关 | 关 |

拖动滑条粗调，点加减键微调。关滤波时保留截止频率，增益和限峰继续生效。SPK、TTS 测试、识别播报和 MIC 回放下次播放共用以上设置。各自音量逻辑不变，识别播报继续取 TTS 档位。麦克风采集、ANR 与 SIP 对讲不受影响。

「播放滤波器」与 DnVQE 独立。DnVQE 开启时使用 SDK 的高通、均衡、扩展与压缩、限幅，右上「高级音效设置」的「加强压缩」将压缩阈值从 −6 dB 调至 −12 dB。关闭 DnVQE 后，原开关控制独立动态压缩。「推荐均衡」启用五段均衡并恢复推荐曲线。可分别调整中心频率、增益和 Q 值，Q 越大，调整覆盖的频率范围越窄。

停止调整约 650 ms 后自动保存，立即播放或离开页面也会提交。默认配置文件为 `/mnt/cfg/ky50-ui/speaker`，跟随 `--config-dir`。旧配置缺少 DnVQE 字段时默认开启。基本页「恢复默认」重置表内参数。U 盘升级保留已存设置，若只想关掉自定义滤波，可单独关闭「播放滤波器」。SSH + NFS 换版需一并核对主程序、`run.sh`、播放器、音源和输出驱动。

- 在「音频」中选择默认语音、13 段中文或 5 段英文，按「播放」试听。基本页和高级页共用选曲，应用重启后回到[默认语音](assets/spk/long.wav)，即 `text2audio.wav` 原件。选曲不影响 TTS 合成或识别播报。见[选曲和 DnVQE 实测](DEVELOPMENT.md#ky50-dnvqe)。
- 点基本页底部的[压力测试](evidence/spk-stress/speaker.png)，依次播放默认语音、13 段中文、5 段英文，播完自动重头循环。[测试中](evidence/spk-stress/speaker-stress.png)显示轮次、序号和音频名。点「停止测试」或退出页面会停止，恢复手选音频。长时间测试前请确认「显示与补光 → 界面返回」为「永不」。
- [播放器](../ky50_audio/ky50_play.c)等待第一块 PCM 就绪再启动 DMA。输出驱动 2.2 在解除功放关断后保留 240 ms 启动静音，以保护固定音频和流式语音的首字。详见[时序与实板对照](../ky50_audio/README.md)。
- 首版用档位乘 4 设置 DAC 增益，低档在功放开启前读不到 `TXDAC_GAIN_RAMP_DONE`，现场 1～3 档失败。现固定 DAC 增益为 32。播放失败时检查 `FACTORY_SPK`、`PLAY` 和 `dmesg | grep ky50_ao`，不要绕过 DAC 就绪检查。
- K13 版从 U-Boot 的 `ky50_start.c` 开始把 C24/AOUTR 和 C25/AOUTL 设成音频复用。LCD 初始化跳过这两个引脚。`run.sh` 在应用启动前加载 `ky50_ao.ko k13=1 volume=32`，空闲、播放和取消后都保持复用。功放 A15 空闲高、播放低。现有设备树的 `ky50-lineout-disabled` 保留 C24 GPIO 输入方向，由模块检查并设置焊盘复用。勿并用旧 `ky50_amp` 或运行独立拆屏复位脚本。
- 检查 `devmem 0x030011cc 32` 和 `devmem 0x030011c8 32`，低三位均应为 0。K13 的 `0x030010c8` 低三位为 3，`0x05021050` 第 16 位为 1。NFS 可以验证应用启动后状态。要保留上电引导阶段的配置和新应用，更新配套 K13 FIP 和 ROOTFS。

在 `ky50_ui` 目录复现本次构建，板端用生成目录的 `run.sh` 启动。主机生成播放器滤波系数需要 Python 3 和 NumPy。

```sh
make -C ../ky50_audio test WAV="$PWD/assets/spk/long.wav"
make -j6 package KY50_LCD_RST_K13=1 KY50_EARLY_DISPLAY=1 \
    KY50_ENABLE_FINGERPRINT=1 KY50_ENABLE_FACE=1 KY50_ENABLE_PALM=1 KY50_SHOW_PALM_ANGLES=0
(cd build/deploy && sha256sum -c SHA256SUMS)
```

[实板记录](evidence/spk/k13-20261217.log) 包含中途停止、工厂页逐档播放、独立逐档播放与寄存器采样。两轮各 8 次均完整写入，现场确认声音、显示和触摸正常。完整 USB 包已做镜像回读，冷启动仍待实际烧录确认。

### 五寸屏提前显示和首页时钟（2026-12-15）

[开机页和首页预览](evidence/startup-clock/preview.png) · [首页顶部原尺寸图](evidence/startup-clock/header.png)

五寸 KY50 的提前显示版需要同时更新 FIP、BOOT、ROOTFS。引导程序驱动 ST7102 显示开机页，Linux 在保留帧上更新加载点，应用在第一帧相机画面到达后进入首页。若未收到相机帧，开机页最多等待 8 秒，随后可进入菜单排查。

**ST7102 接屏**　请使用 `keep_dsi` 版。Linux 启动驱动确认引导帧地址、步长、时序、扫描和 DSI 高速模式后，应用保持背光、LCD 复位脚和触控复位脚为高，只读回 MIPI 时序并接管 VO 视频层。首次提交 UI 帧成功后等 20 ms，释放启动驱动的时钟引用。此路径不能停用、重新配置或重复使能 MIPI TX。缺少有效引导流或重启应用时，仍完整执行复位及 ST7102 指令表，提交首帧后点亮背光。

从 `/tmp/ky50-ui-boot.log` 核对接屏分支。冷启动正常为 `STARTUP panel=keep-dsi splash=1`，应用重启为 `STARTUP panel=reset splash=0`。`display_start_ms` 包括接管或复位到首次提交后的等待，`first_ui_ms` 和 `home_ms` 为 Linux 启动后的时间戳。串口或日志出现 `camera=1` 只能证明应用收到了相机帧，还须实屏核对预览和触摸。

<a id="ky50-k13-build"></a>

### 五寸 K13 固件构建

以下命令用于已选中 `cv1842hp_wevb_0014a_spinand` 且已完成 SDK 基础构建的开发机。在 SDK 根目录的 Bash 中执行。K13 开关须在 `build_uboot` 前导出，并保留到 `pack_rootfs`。原 C25 接线板改用 `KY50_LCD_RST_K13=0`，不带 SPK 播放和 TTS。

```bash
source build/envsetup_soc.sh
cvi_setup_env
(
    test "$PROJECT_FULLNAME" = cv1842hp_wevb_0014a_spinand || exit 1
    export KY50_EARLY_DISPLAY=1 KY50_LCD_RST_K13=1
    export KY50_ENABLE_FACE=1 KY50_ENABLE_PALM=1 KY50_ENABLE_FINGERPRINT=1
    export KY50_SHOW_PALM_ANGLES=0
    build_uboot && build_kernel && pack_rootfs && pack_upgrade
)
```

这组命令生成 SDK 镜像和升级包。对外提供完整 USB 包时，另核对分区表、配套 FIP、BOOT、ROOTFS、SYSTEM、CFG、DATA、USB 工具和 [flash_cv184x.bat](../../../../Doc/flash_cv184x.bat)。RTC 版沿用 2026-12-22 的 K13/K15 Wi-Fi 底包，重建 ROOTFS 和升级包。具体回读范围见[版本记录](../../../../Doc/KY50_触控UI与RGB预览开发记录及扩展指南.md#ky50-rtc-usb)。

提前显示版中 `S21user` 加载媒体驱动，`S22ky50_ui` 启动应用。固件先顺序复制主程序到 `/tmp/ky50-ui`，模型和授权工具从本地 SquashFS 读取。NFS 调试时模型和授权工具也会复制到本地。主机端生成新的开机页后，可在应用目录执行 `python3 tools/boot_frame.py build/auth-on/boot.ppm ../../../u-boot-2021.10/board/cvitek/cv184x/ky50_frame.rgbz`，然后重编 U-Boot。原厂交接包的时间与日期字号为 51、26，实机保留时分秒和年份，使用 35、18 两档，按共同中心线布局。

应用顶层 Makefile 中的三个编译宏均默认为 `0`。将 `KY50_ENABLE_FINGERPRINT`、`KY50_ENABLE_FACE` 或 `KY50_ENABLE_PALM` 设为 `1` 可分别启用指纹、人脸或掌静脉。可直接修改默认值，也可在构建时覆盖。例如，在本目录执行 `make -j4 KY50_ENABLE_FACE=1 package` 可生成仅启用人脸的应用包。更换开关后可直接增量编译。算法开启时仍需本机授权和匹配的模型。

临时调试角度时，在原有编译命令中追加 `KY50_SHOW_PALM_ANGLES=1`。该开关默认关闭，只有同时开启 `KY50_ENABLE_PALM=1` 才生效。画手掌框时会在预览上叠加一行 Pitch、Yaw、Roll，显示到 0.1°，仅有二维检测时显示 `--`。框消失时一起隐藏，原有按钮位置和预览尺寸保持不变。开关不影响 SDK 的姿态输出、特征裁剪或识别条件。首次使用新版 `HandPoseRes_t` 时先执行 `make pva-sync`，以便同步配套的头文件和静态库。

全关版保留用户管理、预览、切换镜头及工厂测试。注册方式列表按编译选择显示，人脸双摄校准入口随人脸开关显示。常规全关版不加载生物识别模型，也不显示设备授权入口。ISP 调试版单独保留授权。

### 可视对讲（2026-12-27）

五寸 K13 版从 **菜单 → 通讯设置 → 可视对讲** 设置开关、接听端 IPv4、SIP 端口、分机号和 1～8 档音量。默认开启，目标 `1001@192.168.31.57:5060`，4 档。点「保存并应用」后，下次按首页门铃会读取新的配置。电脑端程序为 [tools/sip_desk.py](tools/sip_desk.py)。详见[配置和通话验证](SIP_RTP.md)与[配套固件、驱动和构建步骤](DEVELOPMENT.md#ky50-sip-usb)。

<a id="ky50-wlan"></a>

### Wi-Fi 连接（2026-12-22）

从 **菜单 → 通讯设置 → Wi-Fi 连接** 进入，原有 ETH 设置和工厂 Wi-Fi 测试均保留。顶栏的无线图标和连接状态跟随实际认证及获取地址的结果。

1. 进入页面会扫描 2.4 GHz 热点。列表按信号从强到弱排序，相同名称和安全类型合并。每页 5 条，支持翻页及手动刷新。
2. 选中 WPA/WPA2 个人热点，输入 8～63 个可打印 ASCII 字符或 64 位十六进制密钥，点「连接」。支持大小写、数字、空格及符号，密码默认遮挡。开放网络需确认。纯 WPA3、企业认证、WEP 和手动添加隐藏热点未接入。
3. 先完成无线认证，再通过 DHCP 获取 IPv4。页面显示「已连接」和地址表示局域网连接成功。无须等待互联网探测。有线默认路由优先，Wi-Fi 路由 metric 为 600。仅使用 Wi-Fi 也可从首页[申请设备授权](#首页申请设备授权)。
4. 成功后保存一个网络。点「断开」只断开本次连接，可用「重连」恢复。点「忘记」并确认会断开并删除保存的配置。切换失败会尝试恢复原网络。

应用使用 [wlan_ui.c](wlan_ui.c) 和 [wlan_client.c](wlan_client.c)，通过本地套接字与 [wlan_agent.c](wlan_agent.c) 通信。后台程序独立管理 SDK 的 wpa_supplicant 和 wlan0 的 udhcpc。启动时有配置才自动重连，否则首次进入页面才启动无线服务。[wifi_lease.sh](wifi_lease.sh) 单独更新无线地址、路由和 /run/resolv.conf 中 wlan0 的记录。无线租约有效时让内核忽略网线拔出后 eth0 的失效路由，释放无线租约时恢复原策略。当前板 /etc/resolv.conf 为固件静态文件，未改写该文件。

仅在获取地址成功后原子替换 `/mnt/cfg/ky50-ui/wlan0.conf`，权限为 0600。保存 SSID 原始字节的十六进制表示及派生的 PSK。PSK 可用于接入该网络，应作为敏感凭证保管，勿打印、上传或加入固件。连接密码不会传给命令行或写入日志。运行时目录为 `/run/ky50-wlan`。正常停止应用会结束后台进程并释放无线租约。

K13 屏幕、K15 使能及三项算法构建和验证命令如下。K15 版需要工作区 Doc/wifi 中的原厂压缩包。运行目录应整体部署，包含 wifi/ 下的后台程序、认证程序、动态库及 DHCP 脚本。主机单元测试需要 OpenSSL 开发头文件。

```sh
make -j6 runtime KY50_LCD_RST_K13=1 KY50_WIFI_EN_K15=1 KY50_ENABLE_FACE=1 KY50_ENABLE_PALM=1 KY50_ENABLE_FINGERPRINT=1 RUNTIME=build/wlan-k15-release
make wlan-test factory-test
modinfo -F wifi_en build/wlan-k15-release/ky50_wifi.ko
```

2026-12-22 用 SSH + NFS 在实板核验。K15 使能的 SDIO1 枚举成功，原厂驱动 v5.15.17-27.1-3-g434ab4d57.20241119 创建 wlan0。现场从屏幕选择 WPA2-PSK 热点后获得无线地址，无线网关 4 次 ping 全部成功，有线 SSH 正常。正常退出并重启应用后自动重连。现场验证了断开、重连、忘记和再次输入密码连接。测试期间未重烧 Flash，未进行断电冷启动、拔网线切换或外网 DNS 验证。

### 有线网络设置（2026-12-18）

从 **菜单 → 通讯设置 → ETH 设置** 进入。K13 常规版和 ISP 调试版使用相同的 `eth0` 配置，工厂测试里的以太网检测仍只读。

- 首次启动使用 DHCP。页面每 500 ms 从网卡和默认路由读取实际的 IPv4 地址、网关和子网掩码。三项只读，未获租约时显示 `--`，不会显示上一次手动填写的数值。
- 选“手动设置”后，点击某一行，再输入数字和小数点。首个数字替换原值，退格删除末位，“清空”清除所选字段。网关应与本机位于同一子网。独立局域网无网关时可填 `0.0.0.0`。
- 点击“保存并应用”才会更新网卡。左上角返回会放弃未保存的编辑。切换模式或修改地址后，SSH、RTSP、NFS 和 CviPQTool 可能断开，请按当前地址重新连接。
- `eth_ui.c` 管理界面与草稿，`eth_client.c` 异步启动 `ky50_eth`。该工具由 `eth_apply.c` 和 `eth_config.c` 编译，校验地址并处理 DHCP 客户端与默认路由，应用成功后原子替换 `/mnt/cfg/ky50-ui/eth0.conf`。写入失败会尝试恢复原配置。DHCP 模式仅保存模式，手动模式按 IP、网关、掩码顺序保存。
- `firmware-install` 调用 `tools/install_eth.py` 在 `S20network` 的 MAC 初始化之后接入启动配置。文件缺失或内容无效时回退到 DHCP。NFS 单独运行应用不会更新旧固件的 `S20network`，验证断电恢复应使用配套固件。

本机运行 `bash tools/test_eth.sh` 可在独立网络和进程命名空间验证 DHCP、静态地址、重读配置、错误输入及保存失败恢复。需要 Linux 用户命名空间、iproute2、BusyBox 的 udhcpc 和 udhcpd。主机 `ui_preview` 使用模拟租约验证触摸和只读行为，不修改开发机网络。

### K13 屏幕预览和 CviPQTool 调试版（2026-12-18）

`KY50_ISP_TUNING` 默认为 `0`。仅在隔离的调试网络使用下列配置。此服务监听所有网口，允许远程调整 ISP 参数。正式交付时恢复 `KY50_ISP_TUNING=0`。

```sh
make -j4 KY50_LCD_RST_K13=1 KY50_EARLY_DISPLAY=1 KY50_ISP_TUNING=1 \
    KY50_ENABLE_FACE=0 KY50_ENABLE_PALM=0 KY50_ENABLE_FINGERPRINT=0 runtime
```

制作固件时将同一组变量传给 `firmware-install` 或在上面的 K13 构建子 shell 中导出后运行 `pack_rootfs`。使用 K13 配套的 FIP 和 BOOT。本版保留开机画面、LCD 触摸、工厂切源和首页预览，关闭首页 60 秒待机。保留 ISP 自身的 AE 和 AWB，应用不再根据手掌亮度调整 IR 曝光。三项识别模型不打入此包，设备授权后也不启动识别。

1. `main.c` 在首帧成功后拉起 `ky50_isp_ctrl`。它通过 SDK IPC 接入已运行的两路 ISP，独立于设备授权状态。禁止并行启动会接管相机的 `isp_tool_daemon`。应用重建相机管线或授权后重启时先退出控制进程，再随预览重启。
2. `isp_ctrl.c` 分别调用 `CVI_ISP_Client_Init(0/1)` 并启动 `isp_daemon2_init(5566)`。映射 ISP 内存不会改变 Top 默认管线，所以进程启动时向本机发一次 `CVI_SetTopInfo` 选择 RGB。随后由电脑选路，禁止守护程序重绑预览通道。
3. CviPQTool 选择 CV184X 和板端当前 IP，TCP 端口 `5566`。Top 设置 `ViPipe=1` 为 RGB、`ViPipe=0` 为 IR，`ViChn=0`。先 Read 确认，屏幕在工厂测试中独立切源。重连后重新检查 Top。日志见 `/tmp/ky50-ui-boot.log` 的 `ISP tuning ready`。
4. `KY50_DEVICE_LICENSE` 在启用任一生物识别功能或开启 ISP 调试时生效。无模型版本使用 `device_license_check.cpp` 校验本机授权，不依赖 `pvaConf.json`。打包和 `run.sh` 独立部署 `device_authorize`，不随模型删掉授权入口。未授权也可以预览和调参。

### 首页申请设备授权

启用至少一项生物识别功能时，应用用 SDK 的 `pvacheckAuth` 校验本机授权。固件的默认路径为 `/mnt/cfg/ky50-ui/pva/deviceID.key`。校验未通过时，预览首页显示“设备未授权”和“请求设备授权”按钮。[查看主机渲染的各状态](evidence/authorization/preview.png)。配置解析或模型初始化错误不会触发重新申请。

1. 连接可访问授权服务的以太网，或从「管理 → 通信设置 → Wi-Fi 连接」选择热点。等待 `eth0` 或 `wlan0` 中至少一个接口已连接且取得 IPv4 地址，回首页点击「请求设备授权」。两个接口都未就绪时提示「请连接网线或 Wi-Fi 后重试」。连上网络不会自动提交申请。双网时由系统路由选择出口，有线优先。
2. 主线程以独立进程运行 SDK 原版 `device_authorize 1`，等待期间不接受重复申请。应用不打印授权工具的请求内容。若请求失败或超过 45 秒，可在首页重试。
3. 工具退出后再次执行本机校验。成功时提示“设备已授权”，约 1.2 秒后自动重启应用，仅加载编译时选中的模型。若正在其他页面操作，返回首页后才重启。该流程不会重启系统。重新烧录前请备份本板 CFG 和本机用户数据，授权文件不要跨板复制。

编译时保留原有的 `KY50_ENABLE_*` 默认值。三开版和 ISP 调试版的 `runtime` 和 `firmware-install` 均带上 SDK 工具，常规全关版不携带。自定义配置若改写了 `keyPath`，请按 SDK 的自定义目录方式授权，避免向默认目录写错密钥。

在应用目录执行以下命令做离线回归。测试在独立临时目录中模拟以太网、Wi-Fi、授权工具和校验结果，不调用原厂授权服务。

```sh
make license-test
```

`cv1842hp_wevb_0014a_spinand` 的 SDK `pack_rootfs` 会编译应用并将运行文件装入 `/system/ky50-ui`。常规版使用 `/etc/init.d/S99zz_ky50_ui`，提前显示版使用 `/etc/init.d/S22ky50_ui`。两者都在媒体驱动加载后调用 `run.sh`，启动日志的前 64 KiB 保存在 `/tmp/ky50-ui-boot.log`。在已构建该板型的 SDK 根目录执行以下命令，可以重新生成固件。若要临时启用某项功能，请在 `pack_rootfs` 前导出对应变量，例如 `export KY50_ENABLE_FACE=1`。

```bash
source build/envsetup_soc.sh
cvi_setup_env && pack_rootfs && pack_upgrade
```

## 已实现的界面

以下截图、菜单和设计资源记录的是早期 V1。晴屿 V2 支持刷卡和密码开门，当前操作见[人员管理与通行规则](USER_DATABASE.md)。

[启动、待机和首页等 6 张预览](evidence/ui-standby/preview.png) · [用户管理](evidence/ui-standby/users.png) · [工厂测试与参数设置](evidence/ui-standby/factory.png)

预览由应用的 LVGL 主机版渲染。首页底图取自交接包的模拟取景，用户、时间和参数为测试数据。板端使用实时相机，程序中没有模拟取景图。

- 启动后进入预览。默认在首页连续 60 秒未触摸、未检测到人脸或手掌、未读到有效 ID 或 IC 卡才进入时钟页。长按期间保持唤醒，返回首页重新计时。
- V2 默认从首页最后一次活动起累计 10 分钟关背光。时钟页与关背光期间均保持采集、识别和已开启的 RTSP。触摸任意位置可唤醒，这次按下和抬起不会操作底部按钮。检测到人脸或手掌即可唤醒，无需注册。指纹不作为唤醒来源。
- 三个生物识别宏全关时只允许触摸唤醒。其他组合下人脸和手掌分别跟随对应的宏，ID、IC 均参与计时和唤醒。首页和启用刷卡唤醒的待机页会查询人员库，已绑定的卡通过门禁判定后可开门。人员登记页用于绑卡，工厂读卡测试独立运行。
- RGB 和 IR 均顺时针旋转 90°，等比例缩放、居中裁剪铺满屏幕。
- 顶部显示外置 RTC 的北京时间（UTC+8）、日期、星期和网络图标。网线图标反映物理链路，Wi-Fi 图标反映无线连接状态。RTC 读数无效时显示「北京时间待校准」。见[校时和故障处理](#ky50-rtc)。
- 早期 V1 截图中首页底部为“密码、门铃、菜单”。当前晴屿 V2 的密码入口支持工号加密码开门，K13 版门铃打开可视对讲。
- 菜单：**4 行 × 2 列**，图形 + 中文。用户管理接入本机用户列表、添加、人脸/掌静脉注册和批量删除；高级设置进入工厂测试及参数设置；其余六个入口保留占位页，均可返回。
- 本机用户通过独立的掌静脉/人脸 UUID 绑定各自的 PVA 模板；首页识别显示姓名/工号并保存考勤，注册页临时显示 RGB；掌静脉使用 IR，人脸使用 RGB 摄像头的 NV12。IR ISP 和预览固定灰度，检测阈值默认 0.76。数据库、输入法、恢复规则和容量说明见 [USER_DATABASE.md](USER_DATABASE.md)。2026-11-11 历史板测包为 `ky50_session20_20261111`，日志 `/tmp/ky50-session20.log`；下文旧 PVA 包保留为上一阶段记录。
- 菜单、输入和设置使用深色背景，摄像头继续采集。触控直接来自 Linux evdev。

### 设计资源与调试开关

适配 `Doc/界面设计/LVGL门禁UI软件交接包.zip` 的 720×1280 设计，按 480×854 实屏排版。`ui_theme.c` 提供通用控件，`design_assets.c` 和 `assets/design/ky50.bin` 随 ELF 链接。仅在修改设计资源时用 Python 3、Pillow、PyGObject、librsvg 和 Noto Sans CJK 重新生成。

```sh
python3 tools/make_design.py ../../../../Doc/界面设计/LVGL门禁UI软件交接包.zip
make -j6 KY50_ENABLE_FACE=1 KY50_ENABLE_PALM=1 KY50_ENABLE_FINGERPRINT=1 runtime
make -j6 KY50_ENABLE_FACE=1 KY50_ENABLE_PALM=1 KY50_ENABLE_FINGERPRINT=1 test calibration-test
```

三开版必须在板上使用该板自己的有效授权，授权文件不随包分发。普通构建仍按文件顶部的默认开关执行。应用日志中的 `UI standby idle_ms=...` 和 `UI wake touch/face/hand/ID/IC` 用于核对实际进入时间和唤醒来源。时钟页只在内容变化时提交 VO，`page=19` 的 `display_fps=0` 可与正常的 `capture_fps` 同时出现。

## 三路 RTSP 工厂测试

进入“菜单 → 高级设置 → 工厂测试”，点击“开启RTSP”，等待按钮变为“关闭RTSP”。默认关闭，不保存开关状态，返回其他页面后继续推流。以下地址以 `192.168.31.83` 为例，使用时替换成实际板端 IP。

| 图像 | 地址 | H.264 输出 |
| --- | --- | --- |
| RGB | `rtsp://192.168.31.83:8554/rgb` | 960×540，目标15 fps，2 Mbps |
| 红外 | `rtsp://192.168.31.83:8554/ir` | 960×540，目标15 fps，2 Mbps |
| DVP | `rtsp://192.168.31.83:8554/dvp` | 640×480，目标15 fps，768 Kbps |

用 VLC 打开网络串流，或分别运行 `ffplay -rtsp_transport tcp rtsp://192.168.31.83:8554/rgb`（另外两个路径替换为 `ir` / `dvp`）。推荐 TCP；流为相机原方向、无屏幕菜单和识别框、无音频。服务绑定板端8554端口，当前工厂测试不配置账号密码，请在受信任测试网络使用。

屏幕预览始终开启。RGB 和 IR 是必需的两路，J7 的 GC0328 可选。开启 RTSP 时仅在验证到 DVP 首帧后创建 `/dvp`。RGB、IR 两路均有编码帧后显示已开启，其中任一路持续无帧会停止 RTSP 并恢复普通预览。本机切换画面不会更改远端相机身份。DVP 仍要求已确认的 `swapped` 时钟接线。

远端批量验证（依赖本机Python 3、ffmpeg，不保存现场图像）：

```sh
python3 tools/check_rtsp.py 192.168.31.83 --seconds 30
```

实现与板测边界见 [RTSP验证记录](evidence/rtsp/VALIDATION.md) 和 [开发指南](DEVELOPMENT.md)。`--rtsp` 参数可用于诊断时启动即开启；正常启动不需要此参数。

## 构建

以下为通用构建目标，均在 `SDK/cvi_mpi/sample_app/ky50_ui` 目录执行。**不带开关时默认 C25、三项识别全关**。复现 K13 语音版请使用 [开发指南第 10 节](DEVELOPMENT.md#ky50-app-build) 的完整参数。

```sh
make -j8              # ARM musl 应用，libpva/libdeviceCerf 静态链接
make kernel           # 构建 KY50 板级模块
make runtime          # 含 RTL8189FTV 驱动的运行目录 build/runtime/
make factory-test     # RTC、WG26/WG34 和无线扫描结果解析
make test             # LVGL 页面回归 + 旋转/坐标/副本保护 ASan/UBSan 测试
make pixel_check      # ARM NEON/标量结果一致性测试，在板端执行
make package          # 打包到 build/deploy/
```

内核构建目录为 `SDK/linux_5.10/build/cv1842hp_wevb_0014a_spinand`；模块必须与板上内核配置和版本匹配。本次板端内核为 `5.10.4-tag--g79534ab146b7`。应用工具链固定为 SDK 自带 ARM GNU 11.3 musl 工具链。`pixels.c` 使用已核对支持 NEON 的 Cortex-A53 ARM32 指令。字体已编入程序，正常构建无需网络、npm、Pillow 或外部字体文件。

`make test` 输出 `build/previews/*.ppm`，可用环境变量 `KY50_PREVIEW_RGB` 为主机首页指定一帧 480×854 RGB24 文件。默认背景由主机生成。`evidence/home-board.png` 为旧版板端 RGB 和 UI 合成记录。

## NFS 部署与运行

示例挂载为开发机 `/home/bonoy/NFS_Files` 到板端 `/mnt/data/opt`。将 `build/runtime/` 的完整内容放在导出目录下的 `ky50_ui/`，也可以解压对应的 NFS 包并替换下面的目录名。先确认当前板型和原媒体进程，再在板上执行。

```sh
# 当前固件的 ky50_ui 正在运行时先正常退出，停止超时应先查日志
/tmp/ky50-ui/stop.sh

# 前台运行（Ctrl-C 正常退出）
/mnt/data/opt/ky50_ui/run.sh

# 或持续联调，日志写板端，不依赖 NFS：
nohup /mnt/data/opt/ky50_ui/run.sh > /tmp/ky50-ui.log 2>&1 &

# 正常停止
/mnt/data/opt/ky50_ui/stop.sh
```

NFS 调试时，`run.sh` 检测到已有媒体进程会拒绝启动。它先复制 ELF、基础模块、已启用的模型、配置和停止脚本到 `/tmp/ky50-ui/`，之后从本地执行，PID 保存在 `/run/ky50-ui.pid`。正常退出用 `/tmp/ky50-ui/stop.sh`，不强杀进程或卸载 VO 驱动。NFS 临时部署不改变开机服务，重启后按 Flash 中的版本启动。

恢复原双摄显示：

```sh
/tmp/ky50-ui/stop.sh
/mnt/data/opt/ky50_sensor/run.sh both 0
```

若需卸载本次触控模块，先停止应用，再按 `rmmod ky50_touch`、`rmmod ky50_i2c1` 顺序执行。不要在 UI 运行时卸载。I2C1 桥接模块卸载时恢复原 SDA/SCL pinmux。退出显示后 TP 被原显示清理流程复位，尚未卸载的轮询模块可能报告一次 I2C 读取失败；下一次屏幕初始化会恢复读取。

## 真实触控

触摸使用 I2C1，SDA GPIOC20 / SCL GPIOC21（mux 6），TP reset GPIOC18，TP interrupt GPIOC19。LCD reset 按接线选 GPIOC25 或 K13，背光为 GPIOA7。显示和触控复位统一由 ST7102 初始化管理，触控驱动不重复操作复位或供电。

本机设备树的 I2C1 节点当前为 disabled。为先做 NFS 联调而不刷机：

1. `ky50_i2c1.ko` 用原设备树节点的 MMIO/IRQ/clock/reset 信息创建 I2C1，并保存/切换 C20/C21 pinmux；已有 I2C1 时拒绝重复创建。
2. LCD 完成厂家初始化、释放 TP reset 后，应用加载 `ky50_touch.ko`。
3. 驱动读取 `0x55` 的 **16 位寄存器地址**信息块，核对 480×854 和触点数。实板读回 FW `01`、revision `01.42.01.03`、5 个触点。
4. 每 10 ms 轮询完整触点帧，产生 MT slot、ABS_X/Y、BTN_TOUCH、SYN_REPORT，设备名 `KY50 ST7102 Touchscreen`（本板 `/dev/input/event1`，应用按名称发现）。无新坐标时保持静止按住状态；3 次连续 I2C 错误时释放触点，避免卡住。

当前已通过实际手指四角、中心、长按后抬起、菜单和数字键盘测试，坐标不随摄像头旋转。本版使用轮询，**尚未改为 C19 中断模式**，不假设中断极性。未来固件集成应通过正式 DTS 启用 I2C1/触控节点，并移除临时桥接模块；本次不更改已启动的设备树或烧录固件。

## 视频、显示与生命周期

`camera_port.c` 从原 capture.c 提取已验证的 GC2083 初始化，拆分 SYS/VB 与可切换的 VI/ISP 生命周期。RGB/IR 模式均初始化双摄：pipe0 固定 IR（I2C3 `0x37`，MAC1，lanes 5/4/3），pipe1 固定 RGB（I2C3 `0x3f`，MAC0，lanes 2/1/0），各 30 fps；选择的预览源不会改变算法来源。一个应用独占 SYS/VB/VI/ISP/VO/MIPI，保留 `/tmp/ky50-sensor.lock` 与原显示锁，Get/Release 配对。

RGB 和 IR 的 1920×1080 NV21 预览经过 VPSS group0 缩放到 864×486，顺时针旋转 90° 到 486×864，从 `(4,6)` 取 480×854，再合成检测框和界面。与旧版相比画面旋转 180°，原来不对称的裁剪边距也随之调换。group1 将两路算法输入缩放到 960×540 后沿同一方向转成完整 540×960，分别输出 RGB 相机的 NV12 和 IR 相机的 Y 平面。界面、触摸和 DVP 方向不变。

指纹算法启用或工厂测试需要 DVP 时，应用会先启动 RGB 和 IR，再检查 GC0328 和 pipe2 首帧。DVP 缺失时跳过指纹采集和注册，不清除已有指纹模板。保存的预览源若为 DVP，本次启动临时显示 RGB。工厂页选择离线的 DVP 时保留当前可用画面。安装或拆卸 J7 需先断电。

本板硬件 GDC 在旧版运行中已卡住；重启后双 group 旋转也复现了异常尺寸和 `gdc op blocked`。当前版本用经过逐像素测试的 NEON 分块转置处理 Y/VU，VPSS 设置 `ROTATION_0`，不再提交 GDC 任务。保留 VPSS 硬件缩放，不更改 BSP 驱动。实际 group0 的 stride 为 896，有效宽 864；group1 stride/有效宽为 960，均按 stride 读取。公共 VI 池 10 块，每个 VPSS group 独立 4 块，VO 独立 3 块。

显示复用完整厂家 ST7102 初始化、DSI payload CRC workaround、HS **4/16/8**，请求 HSA/HBP/HFP=2/40/40、VSA/VBP/VFP=2/9/193，使用实际读回的 HFP=54、pixel clock=36563 kHz。旧资料中的简化 DCS、6/32/1 或旧 porch 不是本版本参数。基线显示日志中 `top=IR bottom=RGB` 属于原双摄提示，本应用实际显示所选单路摄像头。

LVGL 与 evdev 在主线程调度；阻塞 VI/VPSS 等待在采集线程，线程间以带时间戳的最新 RGB 帧交接。UI 的持久 ARGB 缓冲只由 UI 线程写。合成写入当前独占的 VB，提交给 VO 后立即释放用户引用，不再改写该块，等 VB 池重新归还后才复用。

GFBG 选择记录：实板 `/dev/fb0` 存在，ARGB8888、stride 1920，但当前图形层关闭。本 SDK 的 `gfbg_wait_regconfig_work()` 在 40 ms 超时返回 0 时仍报告成功（`osdrv/interdrv/gfbg/platform/linux/gfbg_main.c`），不能据该接口证明翻页已经完成。因此本期选择计划中的 **持久 ARGB + 原 VO 三缓冲合成** 后端，不依赖 GFBG 内置双缓冲。没有宣称已完成 GFBG 硬件透明翻页验收。

## 诊断与验收

```sh
# 可选前台参数
/mnt/data/opt/ky50_ui/run.sh --touch-test --seconds 60

# SIGUSR1：下次提交时保存实际合成帧 /tmp/ky50-ui/screen.ppm
kill -USR1 "$(cat /run/ky50-ui.pid)"

# SIGUSR2：自动 100 轮首页→菜单→八类占位页→菜单→首页
# 自动切换期间不做手指操作，避免干扰。此测试不替代实际手指验收。
kill -USR2 "$(cat /run/ky50-ui.pid)"

# 板端像素一致性测试
/mnt/data/opt/ky50_ui/pixel_check

# 30 分钟监控（先复制到本地，拔网线也继续记录）
cp /mnt/data/opt/ky50_ui/soak.sh /tmp/ky50-ui/soak.sh
nohup sh /tmp/ky50-ui/soak.sh "$(cat /run/ky50-ui.pid)" 1800 > /tmp/ky50-ui-soak.log 2>&1 &
```

`STATS` 每 5 秒记录实际时间间隔计算的采集/提交 fps、帧数、页面和 carrier。`TOUCH_SUBMIT latency_ms` 是内核 evdev 时间戳至提交 VO 的耗时，不含触控扫描与屏幕扫描时间。截图写盘、自动高频切页属于诊断负载，应与静态首页预览性能分开记录。

拔网线应先确认程序已在 `/tmp` 执行，并观察实屏；本次主机未发现可用的串口设备，网络断开期间只能通过实屏观察和板端本地日志验证，插回后再收集 SSH 日志。实测结果及剩余项目见 `evidence/VALIDATION.md`。

## 第二阶段：工厂测试与断电恢复

入口：菜单 → 高级设置 → 工厂测试。屏幕纯色顺序是红、绿、蓝、白、黑、灰；每次触摸抬起切下一色，第六次返回工厂页。全屏不叠加状态栏。

- RGB / IR：切换 GC2083，并打开实时预览页，左上角返回工厂页。确认新 sensor 首帧经过缩放后，才保存选择。失败回滚原摄像头。RGB 与 IR 均 1920×1080、30 fps、顺时针旋转及等比裁剪。
- DVP：GC0328 0x21/8-bit 寄存器，640×480 YUYV，片内 ISP，LCD 预览和指纹算法均逆时针旋转 90°，保留完整的 480×640 图像。预览按原始像素大小居中显示在 480×854 屏幕上，上下各留 107 像素，不缩放、不裁剪。指纹算法仍单独使用完整灰度图。RTSP 仍输出原方向 640×480。默认开启芯片反相（Page0 `0x43=0x01`），输出白底黑色；独占预览和三路 RTSP 共用该初始化，摄像头重新初始化时自动恢复反相。两块已交换 VIVO_D10/VIVO_CLK 的板均取得真实图像，第一块板用户已确认工厂页点击 DVP 后画面随手指变化正常。必须使用已核实的 `KY50_DVP_CLOCK_WIRING=swapped`；软件关键修正为 VS 低有效、VI 就绪后开启 sensor 输出、CIF 显式 YUYV 输出和 VPSS 640×480 输入尺寸。基础验收见 `evidence/dvp/20261112/`，反相实测与固化见 [开发指南第13节](DEVELOPMENT.md#13-dvp-默认反相2026-11-15)；应用运行验证不等同固件冷启动验收。
- 继电器：GPIOA21 LOCK 高电平吸合，只触发一次；独立内核 delayed_work 在 5 秒后关闭，重复点击不延长，不因离开页面丢失关闭动作，进程退出立即关闭。
- [SPK测试](#k13-工厂扬声器测试2026-12-17) 在 K13 复位版提供 8 档播放设置。
- [防拆报警测试](#ky50-tamper) 在工厂页第三行右侧，观察 SW2 和报警继电器 K1 的硬件联动。
- [TTS测试](#k13-工厂-tts-测试2026-12-17) 支持现场输入中文、英文和数字并选择音量播放。
- 白光灯和红外灯在硬件自检中独立手动控制。白光 `LED_PWM` 接 GPIOA19，红外 `ILED-PWM` 接 GPIOA8。默认红外常亮，红外手动控制保持原逻辑。V2 离开自检及其相机预览后，白光恢复[自动补光策略](DEVELOPMENT.md#ky50-light)。进程释放 `/dev/ky50-lights` 时两路灯关闭。[早期 GPIO 验证记录](evidence/lights/VALIDATION.md)保留硬件说明。
- **IC刷卡测试**。把单张 13.56 MHz ISO/IEC 14443-A 卡贴近 J16 天线，状态栏显示十六进制 UID。应用日志还记录 ATQA 和 SAK。
- **ID刷卡测试**。把单张 125 kHz EM4100 兼容曼彻斯特编码卡平贴 J17 线圈，状态栏显示完整 5 字节卡号（含前导零）。使用板载电路时，预留外置 ID 韦根模块应断开。两项测试各等待最多 15 秒，离开工厂页会取消本次读取。
- K13 版 [MIC测试](#k13-工厂麦克风测试2026-12-22) 支持手动录音和回放。
- 工厂页「门铃测试」向 J19 输出一次 1 秒的门铃信号，输出中连点不延时，离开工厂页提前关闭。首页门铃发起 SIP 呼叫，两者相互独立。

KY50 SPI-NAND 版的 `SD0_CD` 接 ID 数据，`SD0_CMD` 接红外灯。本版读卡模块需配套移除 `cv-sd@4310000` 的 BOOT。冷启动后，`/proc/device-tree/cv-sd@4310000` 和 `/sys/bus/platform/devices/4310000.cv-sd` 均应不存在。旧版内核在线解绑 SD0 会触发驱动异常，升级时请直接使用配套设备树。仅从 NFS 更新应用不会更新设备树。

ID 读卡期间按 32 µs 周期采样 GPIOA13。信号连续时校验完整的 64 位周期，方向和帧位置有歧义时继续采集。弱信号保留重复帧校验。日志 `FACTORY_ID_READ` 从工作线程打开设备前计至读出卡号，`FACTORY_ID_PRESENT` 从同一起点计至提交显示完成。先按键后放卡时，这两项均包含等待放卡的时间。主机解码回归可在应用目录执行 `cc -Wall -Wextra -Werror -O2 tools/card_decode_test.c -o /tmp/ky50_card_test && /tmp/ky50_card_test`。

设置文件：`/mnt/cfg/ky50-ui/display-source`，内容为 `RGB\n`、`IR\n` 或 `DVP\n`。采用临时文件、fsync、rename、目录 fsync；缺失或损坏回退 RGB。不会逐帧写 Flash。临时探测 `--source IR` 不自动修改保存值；正常 UI 成功选择才保存。

```sh
# 将 build/deploy 全部文件放在 /mnt/data/opt/ky50_factory 后执行：
/mnt/data/opt/ky50_factory/install-local.sh
# 安装不会打断当前应用，手动切换到已安装版本：
/tmp/ky50-ui/stop.sh
nohup /mnt/system/ky50-ui/boot.sh >/tmp/ky50-ui-boot.log 2>&1 &
```

安装位置 `/mnt/system/ky50-ui`（UBIFS）；在 `/mnt/data/auto.sh` 中加入带边界标记的启动段，并保留原脚本和旧应用备份。`boot.sh` 等待 rcS 退出，再停止已刷固件中的 `S99z_ky50_lcd`，避免两个 VO 所有者。`run.sh` 把程序和基础模块复制到 `/tmp/ky50-ui` 后运行，运行不依赖网络。

以下为历史音频说明，本版不加载功放模块。`ky50_amp` 是匹配现有内核的兼容模块：模块加载期间原 codec_dac 的左功放 GPIO 控制槽暂时禁用，GPIO request 仍属于 codec，兼容模块独占控制电平；不允许同时解绑或替换 codec_dac。`kernel/codec-dac-polarity.patch` 提供后续正式内核修复，尚未刷入；应用此补丁会改变内部结构布局，**必须移除兼容模块并调整 factory.c 的功放打开路径，不能混用**。

本阶段独立证据记录见 `evidence/FACTORY_VALIDATION.md`；首版 `evidence/VALIDATION.md` 的 30 分钟结果只对应首版构建。

<a id="ky50-tamper"></a>

### 防拆报警测试（2026-12-22）

在「菜单 → 高级设置 → 工厂测试 → 防拆报警测试」依次松开、按下、松开 SW2。实测 GPIOA14 依次为高、低、高。页面只在完整检测到这一轮变化后显示「防拆输入测试通过」。按住进入时先松开再测试。通过后继续显示实时电平，点「重新测试」清除本轮结果。离开页面释放 GPIO。

KY50 V1.0 五寸板原理图第 1、4 页中，`Alarm_In_Out` 同时连到 SW2、N1（SD0_PWR_EN / XGPIOA14）和 R153 → T9 → K1。SW2 松开时可直接接通 3.3 V，**禁止把 GPIOA14 设置为推挽低电平**。测试前确认 AL+、AL− 端允许动作。K1 跟随开关硬件动作，现场听按下和松开时的动作声。屏幕通过仅表示输入变化正常，AL+、AL− 触点通断须另测。开门用的 GPIOA21 属于另一条电路。

[factory_io.c](factory_io.c) 按 `3020000.gpio` 查找 GPIO 控制器，仅申请偏移 14 的输入句柄。依赖当前禁用 SD0 的固件、N1 复用值 3 和 GPIO 字符设备接口。每 10 ms 采样一次，连续稳定 40 ms 才确认变化。遇到占用、输出模式或读失败时提示异常，点「重新测试」可重试。功能仅在工厂测试页生效，不增加后台报警、开门或语音动作。

在应用目录执行 `make factory-test` 检查防抖、按住进入、重新测试、设备忙和句柄释放。[preview.c](preview.c) 覆盖页面入口、按键和返回。K13/K15 板通过 SSH 和 NFS 实测，首次及重新测试均记录 `FACTORY_TAMPER GPIOA14=1 SW2=released input=pass`。现场确认屏幕提示和 K1 动作声正常。返回后 `/sys/kernel/debug/gpio` 中 `ky50-tamper` 已释放。未进行报警端带载测试。

<a id="ky50-rtc"></a>

### 首页、待机时钟与联网自动校时

从 2026-12-22 的 K13/K15 RTC 版起，[main.c](main.c) 通过 [rtc_clock.c](rtc_clock.c) 获取显示时间。应用启动先读 I²C0 上的 U7 SD8564，再检测网络。首页和待机页仅显示外置 RTC 读数。U7 保存北京时间，传给界面前转换为 UTC 秒，日期、星期和时间由界面统一按 UTC+8 格式化。掉电无效标志、停振或异常日期会显示「北京时间待校准」。短暂总线错误可保留上次读数最多 3 秒。

后台线程约每 250 毫秒读一次 U7，每 500 毫秒检查 eth0、wlan0 链路及 IPv4 地址。首次联网或可用接口变化后等 1 秒再启动校时，使用系统默认路由。NTP 校验成功后校准 Linux 时钟，写入 U7 并读回，稳定联网时不会周期性重复写入。失败后按 10 秒、60 秒、300 秒的间隔重试，后续间隔保持 300 秒。断开所有网络时取消查询，继续读取 RTC。工厂手动操作独占时钟，避免写入打断走时测试。自动校时需要 DNS 和 UDP 123 可用。

**现场已确认 RTC 测试完成。** 实板通过 SSH + NFS 重启应用后，先记录 `RTC_DISPLAY source=U7 2026-12-22 15:27:29`，随后有线校时记录 `RTC_AUTO verified U7 2026-12-22 15:27:37`。现场确认首页和待机时间正常。主机 `make factory-test` 覆盖离线读取、跨年、无效时钟、重连、Wi-Fi 接口切换、写入失败和手动操作互斥。详见[实测范围](../../../../Doc/KY50_触控UI与RGB预览开发记录及扩展指南.md#ky50-rtc-auto)及[复测与排障](../../../../Doc/KY50_触控UI与RGB预览开发记录及扩展指南.md#ky50-rtc-check)。

对应 [USB 整包](../../../install/ky50_ui_cv1842hp_spinand_20261222_r7_k13_k15_rtc_auto_USB.zip) 和 [SHA256](../../../install/ky50_ui_cv1842hp_spinand_20261222_r7_k13_k15_rtc_auto_USB.zip.sha256)。整包会覆盖 SYSTEM、CFG、DATA，请先备份本板授权、网络配置和业务数据。

### 5 寸版硬件自检（2026-12-28）

晴屿 V2从「管理 → 系统设置 → 硬件自检」进入。K13/K15 三项算法开启时，[27 个按键](evidence/display-light/self-test.png)按 3 列 9 行排布，每个按键 144×56 像素，行间距 9 像素，字号 16 像素。串口一行从 y=643 开始，最后一行从 y=708 开始，开门按键、门磁、消防输入从 y=778 开始。顶部显示当前图源和最近的测试结果。V1 的「菜单 → 高级设置 → 工厂测试」保留原 25 项。

| 左列 | 中列 | 右列 |
| --- | --- | --- |
| RGB显示 | IR显示 | DVP显示 |
| 屏幕测试 | 人脸双摄对齐 | RTSP 开关 |
| 白光灯 | 红外灯 | 防拆报警测试 |
| SPK测试 | MIC测试 | TTS测试 |
| IC刷卡测试 | ID刷卡测试 | 门铃测试 |
| Wi-Fi测试 | Wi-Fi 扫描 | 以太网测试 |
| 继电器测试 | RTC测试 | 韦根测试 |
| RS485测试 | RS232测试 | 串口1测试(J6) |
| USB Host测试 | 背光亮度测试 | 补光亮度测试 |

#### 两项亮度测试

- [屏幕背光亮度测试](evidence/display-light/backlight-test.png)可用滑块和加减键调到 1～255，或点 1、64、128、192、255。用灰阶条观察明暗，点「恢复原亮度」回到进入时的值。
- [补光灯亮度测试](evidence/display-light/white-test.png)可点 1～10 档或「关闭白光」。即使系统关闭自动补光，也可单独测试白光。进入时保持原开关状态，返回自检时恢复原状态，回首页时由自动补光策略接管。红外灯不参与调节。
- 两项测试均不写入「显示与补光」配置。如需保留新亮度，请在系统设置中调整。

#### J19 门铃输出

点第 5 行右侧「门铃测试」，顶部显示 J19 的 12 脚 BL+ 和 14 脚 BL−。按钮依次显示「输出中」「输出完成」。原理图第 1、2 页标明 E14 的 BL_EN 经 R147 驱动光耦 U20。系统只能核对 GPIOB2 高、低电平，外部门铃是否响铃需另行试听。该测试不播放本机音频，也不操作门锁。

配套驱动为 `ky50_io.ko` 2.0，需和新版应用一起部署。旧驱动不支持门铃命令，界面会提示「不可用」。硬件占用或引脚未复用为 GPIO 时提示「设备占用」，电平回读异常时提示「输出失败」。

#### J19、J6 与 J8 的测试接线

调整串口接线前先断电，拔下外部业务设备。J19 的 RS485 和 RS232 共用 UART3，两个发送端会同时输出，只接其中一路。RS485 的方向由硬件控制。三个串口入口均默认 9600、8N1，无流控。点击「切换波特率」循环选择 9600、19200、38400、57600、115200，切换后清零计数。

| 入口 | 板端接线 | 验证方法 |
| --- | --- | --- |
| RS485 | J19 的 11 脚 A、9 脚 B、13 脚 GND | 使用 RS485 对端原样回发，禁止短接 A、B |
| RS232 | J19 的 17 脚 TX、19 脚 RX、13 脚 GND | 外接 RS232 对端或空载时连接 17 与 19 |
| 串口1 | J6 的 3 脚 TX、4 脚 RX、2 脚 GND | 断开 4G 模组，接 3.3 V TTL 对端或连接 3 与 4。不要接 RS232 电平 |
| USB Host | J8，先拔下电脑烧录线 | 插入一个设备核对 VID/PID。U 盘还应显示容量和读取结果，拔下后回到等待状态 |

进入串口页只接收，点「发送测试」发送一条带递增序号和 CR LF 的 ASCII 报文，例如 `KY50-485-0001\r\n`。2 秒内收到本次完整报文才显示回环通过。空载发送后超时符合预期。可从对端发送其他数据，观察字节数、最近 20 字节的可打印文本和末尾 8 字节的十六进制。串口内容不写入日志。返回时关闭串口并还原引脚。

[factory_ports.c](factory_ports.c) 负责非阻塞串口收发，[kernel/ky50_uart.c](kernel/ky50_uart.c) 负责临时占用 SD0_D0～D3。旧版设备树仍可通过模块注册 UART3。旧 FIP 的小核控制台占用 UART1，J6 须配套升级 FIP、BOOT 与 ROOTFS。构建前选择 `cv1842hp_wevb_0014a_spinand`，按上文顺序执行 `build_uboot` 和 `build_kernel`，让 RT-Thread 编译时使用 `KY50_UART1_LINUX`。Linux 调试口保持 UART0。

[factory_usb.c](factory_usb.c) 排除主机根集线器和外部集线器，在相同 USB 设备路径下查找整盘并核对设备号。后台只读前 4096 字节，不挂载、不写入，也不检查整个盘的完整性。「重新检测」可再次读取。界面在 [ports_ui.c](ports_ui.c)。`make factory-test` 包含伪终端和模拟 USB 插拔测试。

#### 2026-12-23 串口与 USB Host 实板记录

- [K13/K15 整包](../../../install/ky50_ui_cv1842hp_spinand_20261223_r7_k13_k15_uart_usb_USB.zip) 和 [SHA-256 校验文件](../../../install/ky50_ui_cv1842hp_spinand_20261223_r7_k13_k15_uart_usb_USB.zip.sha256)。烧录会覆盖 SYSTEM、CFG、DATA，需先备份本机授权、配置和业务数据。以 12 月 22 日 RTC 版为底包，沿用原 Linux 内核、分区表、SYSTEM、CFG、DATA 和 Wi-Fi 诊断工具。更新两份 FIP、BOOT 内的设备树和 ROOTFS 中的应用、启动脚本、MIC 及串口模块。ZIP 回读的应用与实测版本一致。
- 旧 FIP 中 `rtthread.bin` 与本机小核构建逐字节相同，启用 UART1 串口控制台。Linux 侧只启用 UART1 时，内部回环曾不发数或反复回显。新版由 RT-Thread 的 `bsp/cvitek/c906_little/SConstruct` 仅为当前板型选择 `KY50_UART1_LINUX`，停用小核 UART 和交互 shell，保留内存日志。编译设备树时打开 UART1、UART3，UART0 保持可用，UART4 仍关闭。
- 旧固件配合 NFS 应用时，RS485 在 115200、RS232 在 38400 下空载各发送 15 B，均按预期超时。新版整包冷启动后，应用及串口模块与 USB 包一致。保持四个外部引脚未复用，使用 Linux `TIOCM_LOOP` 分别验证五档，UART1 合计发收各 70 B，UART3 各 75 B，十次报文逐一匹配。
- J6 实屏切换波特率正常。日志记录 115200 下空载发送 14 B，2 秒超时后返回，SD0_D1、D2 复用从 4 恢复为 0。J8 枚举出 7680 MiB U 盘，首次读取和重新检测均通过，拔出回到等待状态。板上无串口对端，三个物理接口的外部回环、收发器和长线通信仍待实测。本轮相机已拆下。

[ui.c](ui.c) 的 `factory_page()` 集中配置布局。「RTC测试」集中提供走时测试、校准系统时间、校准 RTC。进入页面时不会自动写入，返回时取消尚未完成的手动校时或走时检查。「韦根测试」显示 D0/D1 电平和独立的收发结果，进入时默认选中 WG26。两个页面左上角均直接返回工厂测试。修改按钮文案后可运行 `python3 tools/make_fonts.py --factory` 重新生成 16 像素字库 [factory_font.c](factory_font.c)。

**2026-12-23 验证记录**

- 主机端 `ui_preview` 覆盖三列入口、WG26 / WG34 选择、双行结果、输入电平变化和页面返回，`make factory-test` 通过。最初三列版在 K13/K15 实机确认三列同屏、以太网 100M 全双工、RTC 走时正常、进入 MIC 再返回。
- RTC 和韦根改为独立页面后，前六行与原版像素对比一致，现场确认最后两行位置和两个页面正常。移除相机后通过 SSH + NFS 热启动紧凑版，系统校时成功，RTC 走时差为 1 秒。板端记录 WG34、WG26 均完成发送 12345，返回工厂页后重新显示三路输入电平。未验证外部接收端或回环，未复测接入相机时的热启动。
- 在这块板上，先正常停止 Flash 中的旧程序，再启动 NFS 调试版，曾出现整机无响应。临时分阶段程序能操作工厂页，三项算法初始化完成。恢复相机时，串口最后记录两路 MCLK 均为 24 MHz，随后 SSH 和串口同时无响应。旧程序退出时有两条 `vi_csi_stop_streaming` 超时，尚未证明它们与卡死的因果关系。
- 冷启动对照中，临时跳过旧程序，由常规三列版首次打开相机。主程序及 MIC 驱动来自只读 NFS，启动前已卸载 NFS，模型沿用板端版本。日志为 `panel=keep-dsi splash=1`、`camera=1`，两路 GC2083 均读到 0x2083，DVP 离线，三项算法已启用。现场确认预览、三列工厂页、以太网测试、防拆页和返回操作正常。回到工厂页重新读到五路输入，回到首页后 J19 已释放，预览约 23 帧/秒。一次性启动脚本和临时挂载已清理。此项只验证首次打开相机，未验证热重启修复或重新烧录。

| 操作 | 实际检测范围 |
| --- | --- |
| Wi-Fi 扫描 | RTL8189FTV 扫描热点，显示数量、最强信号和名称摘要。只扫描，不连接、不保存密码。找不到网卡时尝试重新枚举 Wi-Fi 专用 SDIO1。未发现模块、网卡未就绪、没有热点和扫描失败分别提示。该模块没有蓝牙。 |
| 以太网测试 | 读取 eth0 链路、协商速率、双工模式和 IPv4，不改变地址和路由。未检测外网连通性。 |
| RTC 走时测试 | 两次读取 U7 SD8564，间隔约 1.2 秒，检查有效性、停振标志和走时。只读，不使用片内 rtc0 代替。 |
| 校准系统时间 | 通过当前默认路由（有线或 Wi-Fi）查询 NTP 时间，校准 Linux 系统时钟并显示北京时间。最长等待 20 秒，返回上级页面可取消尚未完成的查询。此操作不写外置 RTC。 |
| 校准 RTC | 手动将已校时的系统时刻按 UTC+8 写入 U7，立即读回并复查走时。系统未同步且无近期有效校时结果时拒绝写入。掉电保持需接 J21 备用电源并在离线状态下断电验证。 |
| WG26 / WG34 | 默认 WG26，选格式不会发送。点击「发送 12345」才发送一帧，前半偶校验、后半奇校验。J19-7 为 D0，J19-5 为 D1。只接测试工装，避免将固定号码发给在用门禁。 |
| 韦根输入 | 进入页面即监听 J19-16 的 D0 和 J19-14 的 D1，自动识别 26 位和 34 位，校验后显示十进制数据。点「韦根输入」清除原读数，重新等待 15 秒。台架回环需连接 7 到 16 和 5 到 14，确认端子号后操作。发送完成与输入校验独立显示。 |
| 开门按键 | 只在工厂测试主页面联动。先确认门锁端空载或允许开门。观察底部电平，按下 J19-21 外接按键后由高变低，顶部显示继电器输出时长。沿用识别开门时长，默认 5 秒。按住不重复触发，松开后可再按。进页面时已按住需先松开。底部电平卡片仅显示状态。 |
| 门磁、消防输入 | 实时显示 J19-18、15 对应的板内电平，按现场接线分别施加和撤除信号，核对仅目标通道变化。两路均不联动继电器。 |

**工厂校时顺序**　进入「菜单 → 高级设置 → 工厂测试 → RTC测试」，先点「校准系统时间」。看到「系统校时成功」和正确的北京时间后，点「校准 RTC」，最后点「RTC 走时测试」。若要验证备用供电，断电重启后先做只读走时测试，避免重新校准覆盖原读数。

[factory_time.c](factory_time.c) 在后台调用固件自带的 `/bin/ntpdate -4 -q -u -p 2 -t 2 0.pool.ntp.org 1.pool.ntp.org`。网络需能解析域名并访问 UDP 123。程序使用工具选出的偏移量，检查时间范围和查询期间的时钟跳变后设置系统时间，再读回校验。保留常驻 ntpd 及内核同步标志的管理方式。若内核仍标为未同步，[factory_rtc.c](factory_rtc.c) 还可接受本进程最近 5 分钟内成功校时的结果，要求实时时钟与开机时钟的增量偏差不超过 250 毫秒。超时后若内核仍未同步，重新点击「校准系统时间」。

2026-12-22 在 5 寸 K13/K15 板用 SSH + NFS 实测有线校时。系统校时成功后显示 15:19:06，校准外置 RTC 后读回 15:19:11，两次走时测试显示 15:19:14、15:19:20。手动操作查看 `FACTORY_TIME` 和 `FACTORY_RTC`，启动读取和自动校准查看 `RTC_DISPLAY` 和 `RTC_AUTO`。

用 `make factory-test` 检查 RTC 日期边界、韦根帧及无线扫描结果解析。用 `make -j8 runtime` 构建完整运行目录 `build/runtime/`。运行脚本会加载 `ky50_io.ko`、`ky50_wifi.ko`、固件内的 `/system/ko/cfg80211.ko` 和所选版本的 `8189fs.ko`。[factory_io.c](factory_io.c) 在工厂主页与韦根测试页间共用 J19 句柄，切页时立即刷新电平，离开这两个页面时释放。SDIO1 主机保持至重启，避免在当前 CV184x 内核上热解绑。SD0 仍关闭，禁止套用通用 Wi-Fi 示例的 GPIOA18 和 PWR_GPIO7，它们已用于 ID 线圈和门磁。

**Wi-Fi 使能改线版**。当前五寸板默认 `KY50_WIFI_EN_K15=1`，U15 第 12 脚必须已与 L14 断开并改接 K15。旧 L14（PWR_GPIO10）板须显式使用 `KY50_WIFI_EN_K15=0`，沿用原 SDK 驱动。K15 为 UART2_TX 焊球，功能 3 选 PWR_GPIO14，复用寄存器为 `0x030010c0`，电平 1.8 V。请禁用 UART2 和 UART4，保持 LCD_RST 在 K13。K15 版不操作 L14，驱动初始化时仍先拉低 20 ms，拉高 150 ms 后注册 SDIO1。

在应用目录执行 `make kernel KY50_WIFI_EN_K15=1` 和 `make -C tools/wifi_diag KY50_WIFI_EN_K15=1`。两条命令分别生成 `kernel/ky50_wifi.ko` 和 `build/wifi-diag/ky50_sdprobe.ko`。宿主机用 `modinfo -F wifi_en` 检查两份模块，均应显示 `K15`。打包时同步替换 `/system/ky50-ui/ky50_wifi.ko` 和 `/system/ky50-ui/wifi-diag/ky50_sdprobe.ko`。后续若执行 `make runtime` 或诊断工具的 `vendor` 目标，需同时指定该开关和对应产品的其他构建选项。

5 寸板 Wi-Fi 若提示“未识别无线模块”，可从应用目录单独执行 `make -C tools/wifi_diag`，将 `build/wifi-diag/` 中的 `probe.sh` 和 `ky50_sdprobe.ko` 放入 NFS，先在板端执行 `./probe.sh status`。仅在无 SDIO 卡、主机停钟时使用 `./probe.sh query` 检查 CMD5。需要测量 U15 第 16、17 脚时可用 `./probe.sh meter`，每档 6 秒，顺序为 CMD/CLK 高低、低低、高低、高高、高低。测试时勿点扫描。该工具专用于无 SD0 的调试板，未打入产品。

原厂 RTL8189FS 单独执行 `make -j6 -C tools/wifi_diag vendor`，同目录另生成 `8189fs.ko`、`radio` 和 `SHA256SUMS`。板端 `./radio` 复用工厂扫描函数。旧 L14 板 12 月 14 日曾偶发识别 `024C:F179`，12 月 21 日原厂模块已加载，SDIO1 枚举仍超时。参见[构建和上板方法](../../../../Doc/KY50_触控UI与RGB预览开发记录及扩展指南.md#ky50-wifi-vendor)、[早期日志](evidence/wifi/20261214-cold-boot.log)和[新驱动对照](evidence/wifi/20261221-vendor.log)。

## CV184X 红外手掌实时绘制（2026-11-11）

业务静态库和头文件在 `pva/lib/`、`pva/include/`，模型在 `pva/models/pva.model`。来源为 `SDK/libpva_face/build/cv184x-delivery`；`make pva-sync` 可同步重新构建的交付。应用用 C++ 交叉链接器链接 `libpva.a`、`libdeviceCerf.a` 和 `libsodium.a`，板端还需配套 `libbmrt.so.1.0`、`libbmlib.so.0`、`libatomic.so.1` 和 musl。C++ 标准运行库静态链接。

`pva/pvaConf.json` 使用本地 `/tmp/ky50-ui/pva/pva.model`。三个 fused-input 模型按 tiny、large、small 顺序加密打包，模型在内存解密后加载，不写出明文文件。首次授权使用[首页申请设备授权](#首页申请设备授权)，沿用 SDK 原有的校验和请求地址。

- 算法只接收 IR pipe0：1920×1080 → 960×540（宽高均减半）→ CW90 → 连续 Y 平面 540×960。保持 YUV 接口，UV 填 128，库只读 Y 并复制到 RGB 三平面，模型内部完成归一化。
- IR 背景时由同一 VI 帧产生预览与算法输入；实时显示持续推进，叠加最新算法结果（500ms没有新完成结果则隐藏）。RGB 背景时另外从 IR pipe0 取帧检测。不会将 RGB 送给 `pvaGetHandPose`。当前指纹三路模式在DVP预览下仍检测掌静脉/人脸，但不叠加其它镜头的框。
- `HandPoseRes_t draw_copy = pose` 复制整个结果，再生成独立 `HandOverlay`。原始框和关键点仍为算法的 540×960 坐标，后续 `pvaGetFeat` 应继续使用原图和原结果。
- 映射：`x_screen = round(x_algo * 486 / 540 - 2)`，`y_screen = round(y_algo * 864 / 960 - 4)`。比例/偏移取自当前预览 viewport。仅绘制时裁剪越界线条和点。
- 首次进入须连续2帧检测true后才提特征；2026-11-13 起原始true即绘制检测框，确认前为红色；确认后每个true帧都调用`pvaGetFeat`，以`HandPoseRes_t.status`决定框和7个点颜色：OK绿色，其他红色。false帧不继续提特征/业务；显示按下文性能优化新增的3帧/150ms短暂漏检防抖。状态宏名/数值及“红外检测”提示条已移除。非OK不注册/识别；绘制仍使用独立坐标副本，只复制提特征后的status。
- 采集线程独占 VI/VPSS 与相机切换；算法线程独占 PVA/SQLite/曝光反馈，单槽最新帧交接，不积压。主线程独占 LVGL/触控，并对最新预览副本绘制框和点。跨线程输入拥有独立内存，源切换通过 epoch 丢弃旧输入和旧叠层；媒体退出先等待算法线程，避免访问已停用 ISP。

历史状态颜色包为`ky50_quality_20261111`。`ky50_session20_20261111`起已移除两条检测状态文字，RGB背景中的红绿框与关键点直接使用同帧质量结果。识别成功只锁住`pvaGetAuthRes`，`pvaGetFeat`和曝光反馈继续执行。

本次独立 NFS 包：主机 `/home/bonoy/NFS_Files/ky50_pva_20261111`，板端 `/mnt/data/opt/ky50_pva_20261111`。常用命令：

```sh
/tmp/ky50-ui/stop.sh
nohup /mnt/data/opt/ky50_pva_20261111/run.sh >/tmp/ky50-pva.log 2>&1 &
# 临时查看 IR，不改 /mnt/cfg/ky50-ui/display-source 的保存值：
# 先 stop，再执行：
/mnt/data/opt/ky50_pva_20261111/run.sh --source IR
# 仅关闭检测以诊断显示：--no-handpose
# 可选替换配置：--pva-config /absolute/path/to/pvaConf.json
kill -USR1 "$(cat /run/ky50-ui.pid)"
```

SIGUSR1 保存 `screen.ppm`（实际 UI 合成帧），另由下一次检测保存同一帧的 `palm-ir.pgm`（完整 540×960）、`palm-overlay.ppm`（480×854）和 `palm-result.json`（原坐标、viewport、屏幕坐标），全部位于 `/tmp/ky50-ui/`。UI 截图与算法转储分线程触发，不保证相同时间点；算法转储的三个文件互相对应。`PALM_STATS` 每5秒记录IR输入来源、调用数、命中数和检测耗时。`PERF`分开记录取帧、预览、IR处理、帧间隔、检测、提特征/业务及UI耗时，`PALM_QUEUE`记录替换未处理帧的次数。预览采集、屏幕提交和检测更新帧率分别统计。

回退：正常 stop 后运行 `/mnt/data/opt/ky50_factory/run.sh`。本次未执行 `install-local.sh`，未修改 Flash、自启脚本或固件。验证结果见 [evidence/pva/VALIDATION.md](evidence/pva/VALIDATION.md)。

### 参数设置（2026-11-11）

入口：高级设置 → 参数设置。手掌检测阈值和识别相似度阈值范围均为 0.00-1.00，点击加减以 0.01 调整；动态注册等级为 0-4，0 表示不检查动态，数值越大越严格。点击保存后立即生效，返回会放弃尚未保存的修改。

依次调用 `pvaConfigSetHandThreshold`、`pvaConfigSetAuthThreshold`、`pvaConfigSetDynamicDetectionLevel`；全部调用在算法工作线程执行，不与推理并发。三个值作为一组存入本机 `users.sqlite3` 的 `device_meta`（键 `pva.parameters.v1`，阈值按百分位整数保存），启动时恢复。SQLite 持久化失败会恢复旧运行参数并提示失败；注册进行中不允许修改。授权、模型、SDK 公共接口保持原样。

出厂默认 `model_probability_threshold=0.76`、`auth_threshold=0.52`、`dynamic_detection_level=2`。默认配置的 ROI 亮度范围改为 `60-160`，`horizontal_offset_tolerance`、`vertical_offset_tolerance` 均改为 `0.01`。每次启动加载发布包的默认配置，再覆盖上次通过界面保存的三个可调参数；不再依赖 `/tmp` 配置文件保留设置。

### IR 手掌曝光反馈（2026-11-11）

仅在 `pvaGetHandPose=true` 的 IR 帧上检查 `pvaGetFeat` 返回结构体的 status。连续两帧 `STATUS_TOO_BRIGHT` 时降低 IR pipe0 的 AE 目标亮度 `stAuto.u8Compensation`；连续两帧 `STATUS_TOO_DARK` 时提高。初始步长 4，方向反转时减半，最小步长 1；目标限定为 1-255，每次调整后等待 500ms，让 ISP 曝光和缓冲帧更新，再继续注册/识别。其他质量状态不调整，未检出手掌时不读写 ISP，原有非 OK 禁止注册/识别的规则保留。

只使用 `CVI_ISP_GetExposureAttr/SetExposureAttr` 调整 pipe0 的自动曝光目标，保留其他 AE 字段。RGB pipe1、补光灯、PVA 亮度阈值均不参与调节。依据 `Doc/ISPDevelopmentReference_zh.pdf` 的 AE 属性说明，Compensation 是目标亮度，实际快门/增益由 ISP 自动曝光处理。

首页确认识别成功后读取实际 AE 目标（同时记录曝光时间、增益和平均亮度日志），将目标保存至本机 SQLite `device_meta` 的 `pva.ir_ae_target.v1`。仅在值变化时持久化。连续20个有效检测帧返回false后视为下一轮；下一轮连续2帧true确认进入后恢复成功目标。应用重启也读取该记录，但启动和无手掌阶段不下发曝光调整。识别成功保存的是 AE 目标，不锁定快门/增益，以便 ISP 继续适应环境光。

日志前缀 `IR_AE`，其中 luma 是 ISP 全局统计，与 PVA ROI 灰度均值不同。曝光到达范围边界仍不合格时保持边界并绘制红框，不通过修改阈值或光源绕过检查。NFS 本轮包 `ky50_ir_ae_20261111`，日志 `/tmp/ky50-ir-ae.log`。

### 进入滤波与成功锁（2026-11-11）

掌静脉进入确认仍为 `PALM_ENTER_FRAMES=2`。人脸和掌静脉离场阈值分别配置，默认均为连续5次未检测到；少于阈值的漏检不解除成功锁。达到各自阈值后解除该模态会话，掌静脉下一轮再从两帧确认开始。取帧/检测错误打断连续计数，不能当作false累加。屏幕隐藏仍独立按下文显示防抖处理。

识别成功后仍逐帧调用`pvaGetHandPose`和`pvaGetFeat`，更新实时坐标、红绿颜色及曝光反馈；只暂停`pvaGetAuthRes`。成功锁独立于页面、参数保存和时间去重，直到确认离开才解除。原注册流程、质量门控、识别结果和注册进度保留。

日志 `PALM_SESSION` 记录进入/成功锁/离开；每5秒 `PALM_PIPELINE` 输出 features/auth 累计调用数及成功锁状态。长时间举手成功后应看到 features 持续增加，auth 保持不变；确认离开再进入后 auth 才继续增加。

### 手掌出现时的性能优化（2026-11-11）

当前性能版本位于 `/mnt/data/opt/ky50_perf_stable_20261111`，日志 `/tmp/ky50-perf-stable.log`。灰度扩展与图像旋转/合成使用NEON常量通道索引，避免旧实现逐像素计算和每8像素转置的栈读写。算法线程使用普通调度nice=3，预览和UI保持正常优先级，不使用实时调度。

`palm_queue.c`只保留一个待处理红外帧；消费者交换获得独占缓冲，摄像头不能覆盖正在推理的图像。相机跳过的帧不算检测false；掌静脉两帧进入、各模态配置的离场帧数都只按实际检测结果计数。成功后继续提特征/ISP反馈，确认离场前不再识别。绘制仅使用算法结果的副本；异步框会比当前预览晚一个算法处理周期，500ms没有新完成结果时自动隐藏。SIGUSR1仍保留同帧输入和背景的配对转储。

性能基线、优化结果和验证命令见 [evidence/performance/VALIDATION.md](evidence/performance/VALIDATION.md)。回退时正常执行stop，再运行 `/mnt/data/opt/ky50_session20_20261111/run.sh`；数据库、模型、授权和已保存参数沿用原位置。

绘制防闪烁策略（用户已确认）：原始检测false仍立即停止当帧提特征、注册/识别及曝光反馈，只在显示端短暂保留上一份结果副本；连续3次false或从首次false起150ms即隐藏。下一次true会在提特征前结束漏检计时，避免倾斜手掌的较慢旋转/二次推理使框提前消失。看门狗按结果完成时间计500ms，修复原先按输入采集时间计250ms导致的新结果过早失效；输入等待超过250ms仍丢弃，不进行过期输入推理。相机/接口故障及切换立即清空显示，显示防抖不改变各模态独立的业务离场计数。`PALM_QUALITY`表示当次算法结果，`PALM_DRAW`记录实际显示/隐藏变化。

最终性能与防抖版已由用户实机确认正常；实际预览约30fps。记录见 `evidence/performance/VALIDATION.md`，程序SHA256 `1163dfaf316a4de987d17fffd4fece3a87dba0424556377403ea3aaa9e14c23d`。


## RGB 人脸与 IR 掌静脉集成（2026-11-13）

接口依据 `SDK/libpva_face/SDK_INTEGRATION_zh.md`。`init_pva` 一次加载手掌三模型及人脸四模型，退出统一 `deinit_pva`。默认配置开启人脸质量与活体检测；初始化失败会停用识别。

- RGB pipe1：1920×1080 → 960×540 → CW90 → 540×960 紧密 NV12。逐行处理实际 stride，旋转色度对后将 NV21 的 VU 交换成 UV，保留真实颜色。IR pipe0 保持原有完整半尺寸 Y 输入。
- 采集线程串行复用现有半尺寸 VPSS group，不新增 VB pool；最新帧队列保存各自独立的 IR 和 RGB 算法缓冲。算法持有缓冲直到 Pose/Feat/业务调用全部结束，采集不会覆盖。RGB/IR 预览都采集这两路；当前指纹三路模式在DVP预览下仍采集检测RGB/IR。两路是同一采集轮次取得的帧，不保证硬件同步。
- 同一个算法线程每轮调用 `pvaGetHandPose(IR)` 与 `pvaGetFacePose(RGB_NV12, judgeMode=0)`。原始 hand=true 时只走掌静脉特征/识别；掌静脉质量失败或尚未完成两帧进入确认也不会改做人脸。只有原始 hand=false 且 face=true 才允许人脸特征/识别。IR 取帧/API 错误不视作“无手掌”。
- 两个框和各自关键点独立绘制，可同时显示；复制 Pose 几何后才提特征。人脸仅检测时蓝色，实际执行人脸 Feat 后 OK 为绿色、失败为红色；框的颜色不表示身份已匹配。各自保留 3 次/150ms 漏检绘制防抖和 500ms 完成结果超时，防抖不参与业务判断。映射沿用当前预览的缩放/裁剪，无双目视差校正。
- 用户管理已开放人脸注册，使用同一注册预览页、独立进度与模板库；默认单张采集，保存 3 条双 ROI 模板。注册人脸时需移开手掌。首页人脸识别也经过质量/活体、用户启用状态和连续两次同 UUID 匹配检查，再写 `method=face` 的考勤；成功后等待 20 次原始无脸检测解除保持。掌静脉注册、曝光反馈和成功保持逻辑继续沿用。
- 新人脸库为 `/mnt/system/ky50-data/pva/pvis_face_1000_3tpl_20261113.bin`。不自动导入旧人脸模板布局。两库和 SQLite 的持久化/删除恢复规则见 [USER_DATABASE.md](USER_DATABASE.md)。

`make pva-sync` 同步统一头文件、静态库、两份模型及人脸清单；随后必须 `make -j8 package` 重新链接。`run.sh` 将两份模型暂存本机 `/tmp/ky50-ui/pva`，持久数据仍留在独立目录。`--no-handpose` 作为原有诊断选项会一起关闭两种算法。

构建与回归：`make -j8 TARGET=host all`、`make test`、`make -j8 package`。本沙箱中 LeakSanitizer 无法在 ptrace 下运行，测试使用 `ASAN_OPTIONS=detect_leaks=0`，保留 AddressSanitizer/UndefinedBehaviorSanitizer。新增覆盖真实 UV 旋转、双框绘制、双缓冲并发交接、优先级、活体失败、两种注册/删除恢复、人脸注册触控流程；初版结果存于 `build/face-integration/`。后续独立 UUID 修订的验证结果见 `build/independent-ids/`。

本次仅本地构建与模拟后端回归，尚未部署到板端；真实相机识别、双框对齐、预览帧率、退出重入及触控需要实机确认。前文历史板测结论不代表本次七模型集成已完成板测。包新增约 7 MiB 人脸模型，安装到持久分区前应核对空间；本次未执行安装、自启或刷机。


### 独立模板 UUID（2026-11-13 修订）

`local_id` 是应用资料编号；`palm_uuid`、`face_uuid` 分别存放两种 SDK 模板编号。开始掌静脉注册时调用 `pvaDataBasePickFreeId()`，开始人脸注册时调用 `pvaDataBasePickFreeIdFace()`，各自取得 0～99 的空闲 ID，填入 `User_For_C_t.uuid`。每轮只查询一次，整个采集过程固定该 ID；创建人员资料不分配模板编号。查询不占 SDK 槽位，应用会先持久保存本轮的模态和编号，SDK 成功写入后才完成注册状态。

两个模态的同号可以属于不同人，同一人的两个模板编号也可以不同。识别通过 `(kind, template_uuid)` 回查人员；删除和取消使用该人员实际绑定的各自模板 ID。某个模态满库只阻止该模态的新注册。用户界面仍使用自己的资料编号和工号。

按本次要求不迁移旧注册数据：遇到 SQLite schema v1/v2 时，删除旧人员、凭证、待办、考勤与审计数据，并清空两种 SDK 模板。清空标记持久保存，任一步失败则暂停业务、下次启动继续，完成后进入 schema v3。v3 的正常重启保留新数据；设备参数不随人员数据清空。`run.sh` 不再从旧目录导入模板。

独立 UUID 的 ARM 构建和主机模拟回归已通过，覆盖同号不同人、异号同一人、分别分配/满库、识别与考勤映射、删除中断恢复、取消与槽位复用、旧库一次性清空。尚未上板验证。


## 人脸参数与独立离场设置（2026-11-13）

高级设置 → 参数设置共五页：掌静脉三项、人脸检测/质量、人脸活体/认证、人脸过滤、两种模态离场帧数。点击“上一页/下一页”切换。人脸三页共用一份草稿，“保存人脸”保存全部人脸项；“保存离场设置”只保存两个离场值。未保存的编辑在退出参数页面后丢弃。

| 页面项 | SDK 接口或主应用字段 | 可调范围 |
| --- | --- | --- |
| 人脸检测阈值 | `pvaConfigSetModelProbabilityThresholdFace`，与 `pvaConfigSetFaceThreshold` 同义，只设一项 | 0.01～1.00 |
| 人脸质量检测 | `pvaConfigSetQualityEnableFace` | 关闭/开启 |
| 人脸质量阈值 | `pvaConfigSetQualityThresholdFace` | 0.00～1.00 |
| 人脸活体检测 | `pvaConfigSetLivenessEnableFace` | 关闭/开启 |
| 人脸活体阈值 | `pvaConfigSetLivenessThresholdFace` | 0.00～1.00 |
| 人脸认证阈值 | `pvaConfigSetAuthThresholdFace` | -1.00～1.00 |
| 人脸过滤阈值 | `pvaConfigSetFilterThresholdFace` | -1.00～1.00 |
| 掌静脉离场帧数 | 主应用 `palm_leave_frames` | 1～100，默认5 |
| 人脸离场帧数 | 主应用 `face_leave_frames` | 1～100，默认5 |

阈值步长0.01，帧数步长1。所有项点击保存后由算法线程在帧间处理并立即生效，无需重启。人脸参数通过SDK setter更新，持久值单独写入 `device_meta['pva.face.parameters.v1']`，应用/存储失败回滚，回滚失败则禁用人脸业务并提示。注册期间不允许改参数。质量和活体开关保持当前值，首次使用读取发布配置（均开启）。

离场参数属于主应用，单独写入 `/mnt/system/ky50-data/app.conf`，绝不放入 `pvaConf.json` 或SDK参数记录。文件不存在时生成默认值，保存采用临时文件、fsync及原子重命名；失败不更新运行值。修改离场阈值会从零重新计连续漏检，不直接解除已成功的认证锁。启动读取同一文件保留设置：

```ini
version=1
palm_leave_frames=5
face_leave_frames=5
```

无效或不可读的主应用配置会显示错误并停止识别，避免静默改变已保存的业务策略。原有显示防抖（3次/150ms、500ms结果超时）保持不变；离场帧数统计算法检测结果，不按摄像头采集帧数计数。

指纹集成：DVP 640×480 YUYV 取 Y 并逆时针 90°，独立存在检测后才提特征和匹配。三路认证优先级为指纹、掌静脉、人脸；支持指纹注册/删除和独立 UUID。见 [开发指南 §14](DEVELOPMENT.md) 与 [存在检测验证](evidence/fingerprint/VALIDATION.md)。


### 指纹三路运行性能（2026-11-15）

量产以RGB为预览，DVP用于调试和指纹注册。三路优先级为指纹 > 掌静脉 > 人脸，空指纹不提特征。当前DVP算法输入默认VPSS原尺寸转换＋GDC270°，完整480×640 GRAY8；允许少量硬件灰度差异，失败自动回退软件。RGB/IR预览且RTSP关闭时，非阻塞取DVP，最多100ms缓存复用，重复sample_id不计确认或离场。SDK存在检测用等价NEON统计。

RGB空场景三路实测：采集19.996→21.878fps，检测整轮98.125→94.990ms；相对原双路24.256fps仍有开销。不是成功识别时延或准确率保证。默认`run.sh --source RGB`；诊断回退可设`KY50_FINGER_ROTATION=software`，`compare`只用于120帧像素差异统计。参数、用户库和阈值0.87保留。详细实现及待验收项见[开发指南§14](DEVELOPMENT.md#14-三路指纹集成2026-11-15)与[验证报告](evidence/fingerprint/VALIDATION.md)。
