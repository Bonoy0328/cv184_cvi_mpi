# CV184X 离线 TTS 第一阶段 Demo

**K13 主应用接入**　[工厂 TTS 测试](../ky50_ui/README.md) 复用 [tts_engine.hpp](tts_engine.hpp)。下文的 `tts_demo` 保留原音素命令行和常驻三网络的独立回归模式。主应用使用 [text_frontend.hpp](text_frontend.hpp) 分词、拼音声调和数字展开，英文在 CPU 上由 Flite 合成。普通话模型按段装卸。应用的构建和实测步骤见[指南第 7 节](../../../../Doc/CV184X_TTS开发记录与应用集成指南.md)。

后续接入 KY50 请先看[开发记录与应用集成指南](../../../../Doc/CV184X_TTS开发记录与应用集成指南.md)，其中记录了成功事件入口、模型和 PCM 接口、编译差异、NPU 调度实验、音频限制和回归清单。现阶段可直接使用 [ARM 运行包](../../../../TPU_SDK/tts_stage1_cv184x_20261217/tts_cv1842hp_armhf.tar.gz) 或试听[九句板端样音](../../../../TPU_SDK/tts_stage1_cv184x_20261217/measurements/board_20261217/reboot/samples.md)。

本程序用于 CV1842HP、Linux 5.10、32 位 ARM musl 环境。输入为带声调的音素序列。编码和时长预测、解码、声码器都通过 BMRuntime 加载 BF16 bmodel。C++ 完成查表、时长展开、加位置编码、分块、裁剪和 24 kHz 单声道 S16LE WAV 输出。程序不初始化媒体链路，不打开声卡，不修改 KY50 UI 或启动服务。

## 构建

从本目录执行。默认使用当前 SDK 的编译器、libsophon 头文件和 rootfs 动态库。模型和词表来自工作区的 [TTS 评估目录](../../../../TPU_SDK/tts_eval_cv184x_20261217/README.md)，可用 ASSETS 指向该目录的副本。打包需要主机的 Python 3 和 NumPy，板端无需 Python。

```bash
make runtime
(cd build/runtime && sha256sum -c SHA256SUMS)
```

整个 build/runtime 目录为板端运行包。必须在该目录内执行程序。输入为固定两例“您好，识别成功，请开门。”及“您好。”，或通过 --phones 传入其他已标注音素。音素之间加空格，韵母可带 1 到 5 声调，停顿为 sp。上限为 48 个输入标记和预测的 384 帧，超过上限应按短语切分。当前没有任意汉字转音素功能。

```sh
out=$(mktemp -d /tmp/tts-results-XXXXXX)
./tts_demo --out "$out"
./tts_demo --out "$out" --phones 'q ing3 ch ong2 sh iii4 sp'
sh bench.sh "$out" 50
```

每种输入仅首轮落盘，分别保存 .wav、.dur.i32、.mel.f32 和 .wave.f32。自定义输入使用 custom 前缀。重复运行请用新的输出目录避免覆盖。音素表、嵌入表及位置表在初始化时加载，静态输入补零并使用有效位掩码。每帧对应 300 个音频采样点。长句每次输入 60 帧，内部块各留 14 帧上下文。短句复制尾帧，最后裁回真实长度。

## NFS 实测

开发机已导出 /home/bonoy/NFS_Files 且允许测试板访问时，可在主机运行下列命令。BOARD 需要指向已核验的 SSH 主机，脚本使用 SSH 自身的认证机制，不保存密码。若用户登录配置使用独立主机密钥文件，可以设置 KNOWN_HOSTS。脚本要求有权限临时挂载 NFS，并且板端可写本次输出目录。

```bash
export SERVER=192.168.31.57 BOARD=root@192.168.31.84
export STAGE=$(mktemp -d /home/bonoy/NFS_Files/ky50_tts_XXXXXXXX)
cp -a build/runtime "$STAGE/"
PAIRS=1 ./nfs_test.sh
PAIRS=50 ./nfs_test.sh
```

先检查两条语音，再连续跑 50 对共 100 条。脚本在板端 /tmp 创建临时挂载点，结束时卸载本次挂载，结果保存到主机 STAGE 下的 run_ 开头目录。当前 UI 如将标准输出重定向到普通文件，会提取 20 秒基线和并发期的检测与帧率统计。默认不启停任何业务。若 UI 未输出逐帧耗时，现有 5 秒平均值和最大值不能替代识别 P95。真实业务目标需另采逐帧数据。

## 指标与复核

- load_ms 从初始化查表到三模型加载完成，包含内存快照和运行包的文件读取。首轮 long 的 since_load_ms 记录从此初始化起点到整句生成结束的耗时。后续 since_load_ms 是累计运行时间。
- first_ms 从音素序列已解析后开始查表，至第一个有效 PCM 块就绪。total_ms 到最后一个有效 PCM 块就绪。两者包含推理排队、CPU 运算，不含保存文件、摘要检查或播放。rtf 为 total_ms 除以生成音频的毫秒数。
- enc_ms、dec_ms、voc_ms 为阻塞式 bmrt_launch_data 的耗时，包含数据传输。voc_ms 为整句各块累计，max_block_ms 为最慢一块。长句有 6 块，短句有 1 块。
- 每条 PCM 算 32 位重复性摘要，发现不一致直接报错。每对输入各剔除首轮，再分别计算热启动 P50/P95、均值和最大值。建议以首块 P95 ≤ 300 ms、RTF ≤ 0.8 作为初始目标。
- MEM 记录 RSS、高水位、系统 MemAvailable，若已有可读 ION debugfs 还记录 carveout 总占用。不可取得时输出 -1。bench.sh 记录进程启动前及退出后可见的最大空闲块。这些是采样值，非连续跟踪的瞬时峰值。
- 主机校验要求时长完全一致、Mel 余弦至少 0.9999、波形余弦至少 0.999，另核对 WAV 头、采样点、PCM 写入和逐字节结果。阈值为本 Demo 的回归标准，不能代表听感。

```bash
python3 verify.py "$RESULT"
python3 summarize.py "$RESULT/console.log" --pairs 50
```

## 同源 C++ 模拟回归

在已安装 TPU-MLIR 1.30.2 且 libcmodel.so 指向 libcmodel_cv184x.so 的 x86_64 TPU 容器中，使用本目录及 SDK 头文件。先在开发机完成 runtime 打包，再将它和源文件放在相同的相对目录下。容器内编译 host 目标无需 ARM 编译器。

```bash
export CMODEL=/usr/local/lib/python3.10/dist-packages/tpu_mlir/lib
readlink -f "$CMODEL/libcmodel.so"
make host CMODEL="$CMODEL"
mkdir -p build/cmodel
(cd build/runtime && ../tts_host --out ../cmodel)
python3 verify.py build/cmodel
```

模拟耗时和内存只用于排查主机回归，不能代替 CV1842HP 的实测结果。
