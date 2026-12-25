# KY50 独立扬声器测试

## 2026-12-25 K13 播放端 DnVQE 对照

单独执行 `make dnvqe` 生成 [ky50_dnvqe](ky50_dnvqe.c)。它链接本版 Linux ARM 的 `libcvi_ssp2.a`，直接调用 `CviAud_DnAlgo_*`，沿用板上的 KY50 播放驱动。SDK 未提供这组底层函数的 Linux 头文件，换 SDK 时需复核函数签名、配置结构和每帧点数。常规固件不打包此工具。

输入为 16 kHz 单声道 S16LE WAV，最长 60 秒。每次送入 160 点，末帧补零后按有效长度截断。`off` 只做与 MIC 测试相同的 16→24 kHz 转换，`hpf` 在转换前增加官方示例的 70 Hz 高通，Q 为 0.707。标准输出只包含 24 kHz 单声道 PCM，诊断信息走标准错误。两种模式都沿用现有播放器的均衡、增益、限峰和音量设置。

在已加载 K13 音频驱动、麦克风和喇叭空闲时，可在板端私有临时目录下分别执行以下两次试听。先将工具和允许使用的录音复制到该目录。播放器位置按实际部署调整。

```sh
umask 077
player=/tmp/ky50-ui/spk/ky50_play
./ky50_dnvqe off anr.wav > off.raw && "$player" --clear --level 4 --stream 0 < off.raw
./ky50_dnvqe hpf anr.wav > hpf.raw && "$player" --clear --level 4 --stream 0 < hpf.raw
```

试听后清除测试目录中的录音副本和 PCM。用 `--stdout --clear --level 4 --stream 0` 并将标准输出重定向到文件，可在不开功放的情况下检查最终 48 kHz 双声道 PCM。

本次用同一段已做采集端 ANR 的 9.98 秒录音，DAC 32、4 档。两遍各输出 479040 帧，均无补静音。取最终数字输出左声道，安静段合并 0.5～3.5 秒及 6.0～9.5 秒，人声段取 4.0～5.3 秒。下表为 RMS，不能直接换算为喇叭声压。

| 模式 | 安静段 dBFS | 人声段 dBFS |
| --- | ---: | ---: |
| 原回放 | -69.48 | -25.91 |
| DnVQE 高通 | -69.57 | -25.92 |

现场两遍均清晰，底噪很小，听不出差别。独立预检中，试用的一组动态处理参数同时抬升了人声和底噪，另一组均衡参数出现削顶。两组都未送到喇叭，也未纳入工具。主程序默认播放配置保持原样。

## K13 流式 TTS

K13 主应用与驱动 2.0 配套使用。`ky50_play --clear --level 4 --stream 0` 从标准输入读取 24 kHz 单声道 S16LE 原始 PCM。参数 0 表示从播放器启动计时，界面传入播放事件的 CLOCK_MONOTONIC 毫秒值。测试命令加 `--stdout` 可导出滤波后的 48 kHz 双声道数据，不访问硬件。普通 WAV 文件入口保持原有的单次写入方式。

流式接口定义在 [ky50_stream.h](ky50_stream.h)。打开设备后用 `KY50_STREAM_START` 启动后台 DMA，连续写入 48 kHz 双声道 PCM，每次写入长度按 4 字节对齐。写入可能只完成一部分，调用方需继续写剩余字节。结束时用 `KY50_STREAM_DRAIN` 等待缓冲区播完并读取统计。中途关闭设备会丢弃积压数据并关闭功放。一次只允许一个播放任务使用硬件。

工厂 SPK、工厂 TTS 和识别成功播报都使用 [ky50_play.c](ky50_play.c) 的 `--clear`。软件增益 `CLEAR_GAIN_PERCENT` 默认为 200%，峰值上限 `CLEAR_PEAK_PERCENT` 为 100%（32767）。动态限峰仍然开启，响亮片段会自动降低增益。限峰后再乘以档位 N/8，4、6、8 档峰值上限分别为 16383、24575、32767。WAV 命令行末尾显式指定的增益会覆盖默认值。`linear` 和 `speech` 仍默认 100%。

主机执行 `make test WAV="$PWD/../ky50_ui/assets/spk/long.wav"` 可检查默认增益、限峰和八档缩放，并比较流式与整句模式在不同分块长度下的双声道 PCM。板上时序和回归方法见[集成指南第 7.5 节](../../../../Doc/CV184X_TTS开发记录与应用集成指南.md)。

接屏 K13 产品版请使用 [ky50_ui 的 SPK 测试](../ky50_ui/README.md#k13-工厂扬声器测试2026-12-17)。应用用 `k13=1` 常驻驱动并保留两路音频复用，传入 `--clear --level 1` 至 `--clear --level 8` 调节限峰后的输出幅度。省略 `--level` 等同 8 档。

### 2026-12-21 K13 实板对照

使用工厂 `long.wav`、DAC 32 和 6 档。现场先在 70% 限峰下试听 150%、180%、200% 三种增益，选定 200%。保持增益后对照 70% 和 100% 限峰，现场确认保留 100%。下表是单声道数字采样值，实际声压受功放、喇叭和安装方式影响。

| 软件增益 | 限峰 | 6 档绝对峰值 | 6 档 RMS |
| ---: | ---: | ---: | ---: |
| 100%（旧版） | 10200 | 7649 | 964.6 |
| 150% | 70% | 17202 | 1592.4 |
| 180% | 70% | 17202 | 1822.3 |
| 200% | 70% | 17202 | 1976.9 |
| 200% | 100% | 24575 | 2166.6 |

主机与板端分别通过 WAV 和 `--stream 0` 输入同一段音频，1～8 档的输出逐档校验一致。板端使用 SSH 和只读 NFS，将播放器临时部署在 `/tmp/ky50-ui/spk/`。重启后由原固件重新复制。后续 K13 构建使用 `ky50_ui` 的 `make package` 收入新播放器。

以下为之前的独立拆屏实验，不要在运行 UI 的机器上执行下方复位脚本。

适用于本次 CV1842HP SPI NAND 无声卡固件，内核为 `5.10.4-tag--g79534ab146b7 #2 PREEMPT Tue Dec 15 00:59:42 CST 2026`。测试板已拆屏，RST_LCD 从 C25 断开，飞到 K13。只播放文件，不开启麦克风、相机、屏幕或 TTS 推理。所有运行文件来自 NFS，板上用 RAM 中的副本，未修改 Flash 和自启动。

## 本次使用

2026-12-17 在 `192.168.31.84` 完成 SSH + NFS 播放。板端本次开机可直接重播，K13 已做过一次独立复位，保持高电平。下面的命令不再触发复位。现场三选一时优选 C 版，模式名为 `clear`。**复听仍有随语音出现的杂音，音质未通过验收。**

```sh
cd /tmp/ky50_sound_bj9htW4c_03
sh run.sh --lcd-disconnected custom.wav 1 32 100 clear
```

保留原版参数含义，省略末尾模式时仍走 `linear`。测试语音要显式传 `clear`。现场复听 `clear 180%` 仍有杂音，暂不推荐直接增大幅度。参见[音质排查与硬件测量](QUALITY.md)。

| 参数 | 作用 |
| --- | --- |
| `--lcd-disconnected` | 拆屏的音频测试，不触动 K13 |
| `--rst-k13` | 仅用于已断开原 C25、K13 无外接 TX 驱动的飞线板。在整轮开始时执行一次 K13 复位，随后保持高电平 |
| WAV | 默认同目录 `custom.wav`，支持 16/24/48 kHz 单声道 PCM S16LE，最长 60 秒 |
| 次数 | 1 至 99，默认 1 |
| DAC | 1 至 32，默认 32 |
| PCM 幅度百分比 | 独立脚本 `run.sh` 显式传入 1 至 200，省略时传 100。`linear`、`speech` 按整句峰值限制增益。`clear` 在均衡后动态限峰，历史试听记录使用旧上限 10200 |
| 模式 | `linear` 为线性插值。`speech` 为 63 抽头、8 kHz 截止的 FIR 插值。`clear` 为小喇叭语音均衡和限峰。后两者仅用于 24 kHz |

## 编译和复现

在当前目录编译，使用 SDK 内的 ARM musl 工具链和已配置的 Linux 5.10 内核构建目录。主机需 Python 3 和 NumPy 生成滤波系数，板端只需打包文件。换内核、板型或设备树后需重新核对，带 ALSA 的系统不要使用此模块。

```sh
make test
make package
cd build/runtime
sha256sum -c SHA256SUMS
stage=$(mktemp -d /home/bonoy/NFS_Files/ky50_audio_XXXXXXXX)
cp ky50_play ky50_ao.ko run.sh rst_k13.sh custom.wav SHA256SUMS "$stage/"
echo "$stage"
sha256sum SHA256SUMS
```

默认源文件为 [第 9 句 custom.wav](../../../../TPU_SDK/tts_stage1_cv184x_20261217/measurements/board_20261217/reboot/additional/9/custom.wav)，提示语为“请将手掌放在识别区域内，稍等片刻。” 可用 `make package WAV=/absolute/path.wav` 替换测试包内的样本。原文件 SHA-256 为 `f18a59ff0fd9e6ec89c554a88810bd7b41038fc6b0d0af07f5ca84be1e764ab6`。

核对 SSH 主机身份后登录板子。若开机的原版 UI 正占用 C25，先确认 PID、可执行文件及板子用途，再用 `sh /tmp/ky50-ui/stop.sh` 正常停止。脚本不会自动停止 UI。保持拆屏，不热卸载显示驱动。以下 `stage` 和 `manifest` 使用本次已验证的包，新包要换成上一步的目录和清单摘要。

```sh
set -eu
export PATH=/sbin:/bin:/usr/sbin:/usr/bin
stage=/home/bonoy/NFS_Files/ky50_sound_bj9htW4c_03
manifest=481df8a97d8d3e377ebbb2c36e48b2ad83ce29bf2c36c749e4d27ab1205b6806
mp=$(mktemp -d /tmp/ky50-nfs-XXXXXX)
dst=$(mktemp -d /tmp/ky50-audio-XXXXXX)
(
    mount -t nfs -o ro,nolock,vers=3,tcp "192.168.31.57:$stage" "$mp"
    trap 'umount "$mp" && rmdir "$mp"' EXIT
    cp "$mp"/ky50_play "$mp"/ky50_ao.ko "$mp"/run.sh "$mp"/rst_k13.sh "$mp"/custom.wav "$mp"/SHA256SUMS "$dst/"
)
cd "$dst"
echo "$manifest  SHA256SUMS" | sha256sum -c -
sha256sum -c SHA256SUMS
sh run.sh --lcd-disconnected custom.wav 1 32 100 clear
dmesg | grep 'ky50_ao:' | tail -2
```

## 音频输出和复位

- [KY50 V1.0 原理图](../../../../Doc/KY50-V1.0%281%29.pdf) 第 2、4、11 页中，G2/AOUTR/C24 经 AUD、C2、LINEOUT、C133、R110 到 U17 LM4871，J14 的 1、2 脚接喇叭。GPIOA15 控制 SHUTDOWN，低电平开启。原厂已向用户确认 AOUTL/C25 与 AOUTR/C24 需成对切换。播放时两引脚同为模拟功能 0、GPIO 方向均为输入。退出时一起恢复原 GPIO 功能 3。
- 原图第 2、8 页的 F2/C25 到 J10.12 是旧接线。飞线板改用第 3 页 K13，焊盘名 UART2_RX，复用值 5 才是 UART4_RX，值 3 为 PWR_GPIO16。UART4 和 UART2 在实板设备树中均为 disabled，UART4 时钟计数为 0。K13 原先已经是 GPIO 输入。脚本通过控制器 `5021000.gpio` 动态获取编号，本板为 352+16。启动时高 20 ms、低 20 ms、高 120 ms，检查引脚读回，释放 sysfs 导出并保留高输出到下次接管或重启。可单独执行 `sh rst_k13.sh --rst-k13`。不会改动 UART0 控制台。
- 本次临时复位只在这个测试目录生效。旧 U-Boot、原 UI 和 LCD 程序仍按原板接线使用 C25。未接屏运行显示流程，未验证 LCD 起屏、触控、音频与显示并行或冷启动。
- 当前板没有 `/dev/snd` 和 `/proc/asound`。设备树仍有 I2S3、DAC 和 DMA，A15、C24 由 `ky50-speaker-shutdown`、`ky50-lineout-disabled` 两个 GPIO hog 占用。`ky50_ao.ko` 核对这两个固定用途和引脚方向，在保留 hog 的情况下临时切换功放电平。禁止同时加载旧 `ky50_amp.ko`。本模块面向这版调试固件，使用了板级寄存器和特定 DMA 计数语义。
- [ky50_play.c](ky50_play.c) 检查 RIFF、fmt 和 data 边界，跳过填充及附加块。内置 [DAC 驱动](../../../linux_5.10/sound/soc/cvitek/codec_dac.c) 未配置 24 kHz 档，故将 81,900 个单声道样本转换成 163,800 帧双声道 48 kHz，左右相同，655,200 字节，时长 3.4125 秒。
- [ky50_ao.c](ky50_ao.c) 按 [I2S 驱动](../../../linux_5.10/sound/soc/cvitek/plat_i2s.c) 配置 I2S3，使用 DMAengine 请求 TX。每周期 20 ms，8 个周期循环缓冲区。1.2 秒静音启动，检查 DAC 就绪后开启功放，末尾补齐周期并追加 300 ms 静音。每次写入均检查 DMA 进度、超时和 FIFO 异常。初版第二次启动时 DMA 已运行、DAC 状态却为零，功放未打开。按 SDK 增加 AUDDAC 单独软复位后通过重复播放。退出后关功放，恢复时钟和复用，脚本卸载临时模块。

## 板测与听感

| 方式 | 板端记录 | 实际听感 |
| --- | --- | --- |
| 原始幅度，线性 | [末次重播](evidence/original.log)，246/246 周期 | 首次清楚偏小。末次能听清，声音不清亮、有噪声 |
| 180%，线性 | [3 次完成](evidence/board-180.log) | 无严重破音，说话不清晰、有底噪 |
| 180%，语音滤波 | [2 次完成](evidence/board-speech-180.log) | 主要在说话时不清晰 |
| 130%，语音滤波 | [2 次完成](evidence/board-speech-130.log) | 仍不清晰 |
| 100%，clear | [2 次完成](evidence/board-clear.log)和[后续对照](evidence/board-XYZ.log) | 最初清晰、音量小，后续复听有杂音 |
| 180%，clear | [2 次](evidence/board-clear-180.log)及[重播 3 次](evidence/replay-clear-180.log) | 首轮未听到，重播反馈仍有杂音 |

原始幅度线性播放时用 [dac_probe.c](evidence/dac_probe.c) 只读 DAC ANA3 右路 DEM 状态位，按约 40 微秒窗口累计置位数。该数据是数字调制状态，未采集麦克风或模拟回路。对比右声道 PCM，固定采样率对齐的相关系数为 0.8643。用一条直线拟合整句时钟差后为 0.9777，100 至 3500 Hz 范围为 0.9892。未看到明显的整段丢失。该统计不能衡量声学信噪比，也不能定位噪声来自原始 TTS、模拟输出、功放还是扬声器。后续对照及测点见[音质排查与硬件测量](QUALITY.md)。

在主机测试目录复算，需 NumPy。

```sh
make test package
build/host_play --stdout build/runtime/custom.wav > build/original.raw
python3 evidence/check_dac.py evidence/original.dat.gz build/original.raw
```
