# KY50 独立扬声器测试

## 2026-12-28 K13 提示音首字保护

板上的固定语音和 TTS 都出现过首字缺失。2.1 版 [ky50_ao](ky50_ao.c) 在第 10 个 DMA 周期后才开启功放，首包却可提前排到第 12 个周期。每周期 20 ms，留给功放的时间只有约 40 ms，调度延迟还会缩短这个间隔。CH 101 在约 1.4 ms 已有信号，CH 146 从第一个采样点就有信号。板上 LM4871 的开启速度受旁路电容影响，见 [TI 数据手册第 11 页](https://www.ti.com/lit/ds/symlink/lm4871.pdf#page=11)。

2.2 版在实际解除功放关断后读取 DMA ACK，向上取整到下个周期边界，再给出 12 个完整的静音周期。首包到得早时由 FIFO 保留，晚到时沿用原来的安全写入距离。启动静音不计入丢帧或业务帧数。240 ms 是本板试听通过的保护时间，尚未通过示波器测量功放的最短建立时间。SPK、TTS、识别成功播报和 MIC 回放共用该逻辑。SIP 对讲保留原有低延迟调度，旧式整段写入保留原有启动静音。

K13/K15 实板用 4 档、128% 增益、84% 限峰、560～3900 Hz 滤波和 DnVQE 测试。每组前两项走文件入口，最后一项将预先合成的 MB-MelGAN「您好，识别成功，请开门」去掉 WAV 头走 `--stream 0`。表中记录的是从播放器启动到首次检测到有效 DMA 周期的时间，未计入现场合成耗时。

| 音源 | 2.1 | 2.2 | 两版输出帧数 |
|---|---:|---:|---:|
| CH 101 | 256 ms | 471 ms | 31,166 |
| CH 146 | 248 ms | 475 ms | 56,360 |
| MB-MelGAN 流式输入 | 303 ms | 523 ms | 123,600 |

六次均为 `gap_ms=0`，现场确认 2.2 三段开头都能听全。复测运行 `make test WAV=../ky50_ui/assets/spk/ch_146.wav` 检查 [启动时序](test_start.c) 和 PCM，运行 `make all` 构建 ARM 播放器和内核模块。打包时 [run.sh](../ky50_ui/run.sh) 和 [release.py](../ky50_ui/upgrade/release.py) 均要求输出驱动 2.2。

## 2026-12-28 K13 播放端 DnVQE

晴屿 V2 的「管理 → 系统设置 → 硬件自检 → SPK测试」提供选曲和 DnVQE 开关。SPK、工厂 TTS、识别播报、MIC 回放都由 [factory.c](../ky50_ui/factory.c) 将 `--dnvqe 1` 或 `--dnvqe 0` 传入 [ky50_play](ky50_play.c)。应用初次使用和读取旧版配置时默认开启。命令行省略参数仍沿用旧版处理。SIP 对讲和麦克风采集保持原路径。

1. [voice_fx.c](voice_fx.c) 使用 Linux ARM32 `libcvi_ssp2.a` 的 `CviAud_DnAlgo_Init/Process/DeInit`。按每次播放建立状态。掩码 `0x0f` 依次开启 70 Hz 高通、EQ、扩展与压缩、限幅。主应用无需加载动态库。厂商初始化时会打印到 stdout，导出 PCM 时将打印重定向到 stderr。
2. 明确设置 SDK 的六个 EQ 段，避免继承 SDK 初始增益。150 Hz、1 kHz、8 kHz 为 0 dB，500 Hz、4.8 kHz 为 −1 dB，2.2 kHz 为 +1 dB。内部 `cvi_audio_pp_set_eq_params` 的入参比公开的 `CVI_EQ_CONFIG_S` 多一个前置的 32 位 enable，升级 SDK 要复核布局。
3. 扩展阈值 −52 dB，压缩阈值 −6 dB，压缩比 2∶1，限幅 −2 dB。Linux 版限幅的 `postGain` 取 1，取 0 会静音。「加强压缩」将同一个压缩器阈值调至 −12 dB。关掉 DnVQE 后该开关恢复独立动态压缩。用户五段均衡仍可独立微调。之后沿用可选 FIR、24 → 48 kHz 插值、软件增益、前瞻限峰、音量和双声道输出。
4. 24 kHz 单声道有符号 16 位 PCM 每次送入 160 点。流式每轮输出 2400 个源采样，保留 720 点历史，DnVQE 开启时预读 800 点。重叠区复用处理结果。最后一块补零，输出按实际点数裁切。SPK 读取并校验 WAV 后走流式 DMA，首帧及补静音统计见 `SPK first_dma_ms`、`gap_ms`。
5. [stream_pcm](ky50_play.c) 读到首块有效 PCM 后才打开 `/dev/ky50-ao` 并调用 `KY50_STREAM_START`。这样 TTS 模型加载不占用驱动等首包的 8 秒，后续仍有原超时保护。排查时分开看 `first_pcm_ms`（合成）、`first_write_ms`（写入）和 `first_dma_ms`（开始输出）。后两项按请求时间计算，不能相加。

在 `ky50_ui` 目录执行 `python3 tools/spk_wavs.py /path/to/wav.zip` 可从原始语音包重新生成测试音频，需要 FFmpeg。已生成的文件在 `assets/spk`，正常构建无需外部 ZIP。板端进入包含 `spk/` 的运行目录后执行 `sh /tmp/test_dnvqe.sh` 做 19 个音源和 8 组参数的无声对照，脚本需先从 [test_dnvqe.sh](test_dnvqe.sh) 复制。另用 [test_fx.sh](test_fx.sh) 回归旧版。两者都不打开功放。

## 2026-12-28 K13 高级音效（独立处理路径）

板端 `make build/ky50_play` 将 SDK 自带的 Linux ARM32 [libcvi_ssp2.a](../../lib/libcvi_ssp2.a) 静态链接进播放器。UI 和生成 TTS 的进程不加载音效库。建议先在 SPK 测试的「高级音效设置」对比一条固定语音，再切到 TTS 测试复听问题句。

- [voice_fx.c](voice_fx.c) 用 `cvitek_hpfilter_create` 的 `E_FILTER_PEF` 模式独立创建五个峰值滤波器，0 dB 的频段直接跳过。未使用带默认高低频增益的组合 EQ。推荐均衡在 250、500、1000、2500、4000 Hz 分别设置 −4、−2、0、+2、+2 dB，Q 均为 1.0。
- 压缩使用 `cvitek_drc_create` 的压缩器模式。阈值 −12 dBFS，压缩比 2:1，启动 5 ms，释放 150 ms，不另加补偿增益。保留原播放器的末级前瞻限峰，防止后续软件增益导致削顶。
- SDK 使用归一化浮点输入。每次播放单独创建状态，单声道 24 kHz 输入按最多 160 点分块处理，末块按实长。均衡后压缩，再用保留余量的 32 位样本进入原 24→48 kHz 滤波插值。流式模式在滤波窗口移动时保留已处理的样本，避免重复推进 SDK 状态。两个开关都关时走原整数通路。
- 本版 Linux 库的底层函数没有配套的公开 Linux 头文件。参数结构取自 [cvi_comm_aio.h](../../include/cvi_comm_aio.h)。升级 SDK 后核对 `cvi_hpf.o` 和 `cvi_drc.o` 的 DWARF 函数签名和入参，并重新跑板端频响及流式对照。RT-Thread 同名创建函数的参数数量不同。

在板上运行下列两条命令验证数据，不会打开音频硬件。进入有 `spk/long.wav` 的应用运行目录，将 [test_fx.sh](test_fx.sh) 另行复制到 `/tmp`。脚本比较同一播放器的整句和流式输出，覆盖基本滤波开关、均衡、压缩以及极值。主机 `make test` 只测试参数解析和原数字路径，x86 版对启用 SDK 音效的命令返回错误。

```sh
sh /tmp/test_fx.sh ./spk/ky50_play
./spk/ky50_play --stdout --clear --level 4 --fx '1,0,250:-4:10,500:-2:10,1000:0:10,2500:2:10,4000:2:10' ./spk/long.wav | sha256sum
```

`--fx` 前两项依次是均衡和压缩开关，随后为五组「频率 Hz、增益 dB、Q 的十倍」。旧命令不提供该参数时，两个开关均为关。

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

SPK、TTS 测试、识别播报和 MIC 回放共用 [playback.h](playback.h) 的参数。应用默认使用 `--flat` 关闭自定义滤波，保留 2 倍插值、DnVQE、200% 增益、100% 限峰和档位缩放。打开「播放滤波器」时应用传入 `--clear`，低频、高频截止的默认值分别为 580 Hz 和 3900 Hz。4、6、8 档在默认限峰下峰值上限分别为 16383、24575、32767。旧 WAV 命令行末尾的增益参数仍支持 1～200，不能和 `--gain` 同时传入。

[design_clear.py](design_clear.py) 在编译时生成低频曲线及高频变化量，在 2100 Hz 处衔接。两个截止点按单位增益的约 −3 dB 标注。播放器每次启动按当前选择合成一组 513 抽头系数，整句和流式共用。下面两条命令将 48 kHz 双声道 PCM 送往摘要工具，不启用功放。

```sh
make test
./build/host_play --stdout --clear --level 4 --gain 275 --peak 68 --low-hz 220 --high-hz 8000 ../ky50_ui/assets/spk/long.wav | sha256sum
./build/host_play --stdout --flat --level 4 --gain 275 --peak 68 ../ky50_ui/assets/spk/long.wav | sha256sum
```

主机执行 `make test WAV="$PWD/../ky50_ui/assets/spk/long.wav"` 可检查默认增益、限峰和八档缩放，并比较流式与整句模式在不同分块长度下的双声道 PCM。板上时序和回归方法见[集成指南第 7.5 节](../../../../Doc/CV184X_TTS开发记录与应用集成指南.md)。

接屏 K13 产品版请使用 [ky50_ui 的 SPK 测试](../ky50_ui/README.md#k13-工厂扬声器测试2026-12-17)。应用用 `k13=1` 常驻驱动并保留两路音频复用，传入 `--level 1` 至 `--level 8` 调节限峰后的输出幅度。省略 `--level` 等同 8 档。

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
