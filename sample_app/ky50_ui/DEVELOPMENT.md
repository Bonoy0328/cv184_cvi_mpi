# ky50_ui 开发指南

更新于 2026-12-22，适用于 CV1842HP / KY50、480×854 ST7102 和双 GC2083。当前交付为五寸 K13/K15 改线板，RTC 测试已完成。硬件、版本和实测范围见 [UI 与预览开发记录](../../../../Doc/KY50_触控UI与RGB预览开发记录及扩展指南.md#ky50-rtc-auto)。

<a id="ky50-current"></a>

## 1. 当前工作状态

| 接手任务 | 当前实现和入口 |
|---|---|
| 复现本次交付 | 先核对 J10.12 LCD_RST 已改接 K13，U15 第 12 脚 WIFI_CHIP_EN 已改接 K15。按第 10 节构建应用，按 [README 的 K13 构建步骤](README.md#ky50-k13-build) 构建配套引导和文件系统。[USB 包和验收清单](../../../../Doc/KY50_触控UI与RGB预览开发记录及扩展指南.md#ky50-rtc-usb) |
| RTC 时钟 | [首页与待机时间源](README.md#ky50-rtc)由 [rtc_clock.c](rtc_clock.c) 维护，网络授时见 [factory_time.c](factory_time.c)，U7 读写见 [factory_rtc.c](factory_rtc.c)。[工厂复测与排障](../../../../Doc/KY50_触控UI与RGB预览开发记录及扩展指南.md#ky50-rtc-check) |
| 显示与摄像头 | 提前显示使用 `keep-dsi`。RGB、IR 必需，显示和算法输入同向。J7 可选，离线时保留指纹模板和双摄业务。[切换与降级记录](../../../../Doc/KY50_触控UI与RGB预览开发记录及扩展指南.md#ky50-camera-rotation) |
| 掌静脉 | [R7、三维角度和同帧校验](../../../libpva_face/掌静脉开发与维护记录.md)。异步提交时复制整个 `HandPoseRes_t` 和同帧 Y。角度文字仅供调试，本次交付关闭 |
| 成功播报 | 三种生物识别共用成功事件。K13 播报注册姓名，缺失时只说“你好，识别成功”。[第 15 节](#ky50-k13-audio) 说明如何修改、测试和定位异常 |
| 工厂页与待机 | [待机唤醒](../../../../Doc/KY50_触控UI与RGB预览开发记录及扩展指南.md#ky50-ui-standby) 和身份确认独立。[K15 Wi-Fi 连接](README.md#ky50-wlan)已通过实板扫描、WPA2、DHCP、重连和忘记网络测试。原厂 RTL8189FS 驱动随 K15 运行目录部署，旧 L14 版本单独选择。RTL8189FTV 无蓝牙测试 |

### 1.1 早期验收记录（2026-11）

以下保留当时的检测、注册、离场和性能数据。第 14 节补充指纹接入，当前版本的显示方向、可选模组和音频以本页上表为准。

**人脸集成阶段已完成。2026-11-15已增加DVP指纹，三路接入与存在检测实测见§14，用户已完成注册并确认人脸、掌静脉正常；指纹匹配灵敏度按用户要求暂缓处理；已完成RGB预览下三路性能优化，用户已确认本轮三种识别、优先级、双框、提示/继电器及DVP注册方向/返回RGB正常。** 已完成应用接入、注册/识别业务路径、独立 UUID、双框绘制、性能优化、参数页面及实时配置，并完成构建、自动化回归、板端 SDK 验证和现场交互确认。工程接入完成与量产准确率验收分别记录。

| 项目 | 当前状态与验证边界 |
| --- | --- |
| 人脸与掌静脉输入 | 人脸固定来自 RGB pipe1；掌静脉固定来自 IR pipe0。两种检测每轮分别执行，预览选择不改变算法模态 |
| 双框与业务优先级 | 同时检测、同时绘制；原始手掌检测命中时，只进行掌静脉特征/识别业务；用户确认“现在跟随可以接受，双框正常” |
| 用户业务 | 新建人员、两种模态注册、识别记录、取消、删除、异常恢复已接入；主机业务和真实 LVGL 交互回归通过。人脸相机实测已检出；真实人员注册/认证准确率尚需专项验收 |
| UUID | 人脸和掌静脉各自使用 SDK 空闲 ID 接口，0～99，允许跨模态同号；上层人员关系由 SQLite 凭证绑定决定 |
| 高级设置 | 六页参数设置，包含掌静脉三项、人脸七个独立项、独立离场帧数、继电器时长，以及共用匹配确认次数、成功冷却秒数和人脸强活体开关；离场/人脸参数用户确认“页面、触摸和保存均正常” |
| 配置生效 | 点击保存后在算法线程立即应用，不需重启；持久化只负责后续启动恢复。真实 SDK 的七项人脸 setter 和独立离场配置已在板端隔离测试通过 |
| 离场 | 两种模态默认均为5次连续未检测到，各自可设1～100；最近一次现场验收时用户保存为掌静脉3、人脸3，升级不得覆盖该选择 |
| 性能与识别响应 | 后台特征/认证与检测分开；上一异步版现场确认“等待明显缩短，跟随正常”；本轮硬件加速后无人场景预览实测约24～25 fps。上一版常见两次有效人脸匹配间隔531～596 ms，当时另有3秒事件间隔；该成功限制已改为共用可配置参数，默认0秒，历史间隔不能当作当前总识别耗时保证 |
| 掌静脉曝光优化 | 已取消曝光固定等待与ISP稳定标志阻塞，修复异步成功曝光保存，并合并后台特征/匹配；成功冷却可设0～60秒、默认0；共用匹配确认可设1～10次、默认1；保留同次停留去重；验证见掌静脉专题 |
| 成功显示与继电器 | 识别页绿色表示业务确认成功，与结果文字同帧提交；两种模态确认成功均触发内核定时继电器，默认5秒，可设1～60秒；本轮验证见下方新记录 |
| 发布方式 | 本轮通过 SSH + NFS 发布，运行资产复制到板端 `/tmp`；本轮没有刷写固件或更新开机服务 |

仍需按新需求单独完成：真实人员注册/识别、误识/拒识及活体效果评估，代表性光照/姿态/距离下的测试，长时间运行、频繁切源、断电恢复及最终固件冷启动验收。已有 ISP `WDMA buffer full` 告警尚未单独闭环，不能把画面正常写成内核告警已解决。

卡、密码入口及若干菜单仍是预留；指纹入口已在§14接入；额外门禁授权策略（时段/权限组等）、完整考勤规则、数据导出/同步、Wi-Fi、真实门铃不随人脸接入自动完成。本轮已按需求接入两种识别成功后的自动继电器脉冲；工厂测试继续固定5秒，二者共用设备控制器。DVP、音频的硬件条件和验收范围查历史专题，不由本次人脸验收覆盖。

2026-11-13 新增工厂灯控：现有两个补光灯占位按钮已接通独立 GPIO 开关。白光 `LED_PWM` → GPIOA19，红外 `ILED-PWM` → GPIOA8；均为高开低关、mux 3，不使用 PWM。按用户最新要求，应用每次启动默认红外常亮、白光关闭；之后允许手动切换，切页保持状态，不持久化。退出时两路 GPIO 拉低。后端为 `factory.c` 与 `kernel/ky50_lights.c`，默认值由 `main.c` 在灯控初始化成功后、采集线程启动前应用。此次构建及上板验收范围独立记录在 [灯控验证记录](evidence/lights/VALIDATION.md)，不沿用此前其他功能的板端验收结论。

首版灯控包已通过 NFS 在 `192.168.31.83` 启动，GPIO 寄存器与输入回读开关检查通过，用户确认白光正常亮灭。红外关闭后仍微亮，物理关断未通过；原理图存在 `5V → R52(20Ω) → D6 → LED+` 旁路，用户已确认 R52/D6 焊接，EN 电压未测、支路隔离未做，按用户最新要求暂不处理。不能将 GPIO 低电平等同于红外灯已经熄灭。首版日志 `/tmp/ky50-lights.log`；启动默认值更新后的发布和验证结果见 [历史开发记录第15节](../../../../Doc/KY50_触控UI与RGB预览开发记录及扩展指南.md#15-工厂灯控与应用启动默认状态2026-11-13)。本轮保留离场参数3/3，未更新固件或自启。

主要证据：

- [成功显示同步、硬件旋转/CSC及继电器验证](evidence/success-relay/VALIDATION.md)。
- [人脸强活体与开销验证](evidence/ir-strong/VALIDATION.md)。
- [掌静脉曝光与异步衔接验证](evidence/palm-ae/VALIDATION.md)。
- [异步识别、延迟与本轮现场验证](evidence/async-recognition/VALIDATION.md)。
- [人脸性能与双框现场验证](evidence/face-performance/VALIDATION.md)。
- [参数、独立离场配置与现场保存验证](evidence/face-settings/VALIDATION.md)。
- [用户数据库和恢复协议](USER_DATABASE.md)、[SDK 集成说明](../../../libpva_face/SDK_INTEGRATION_zh.md)。

2026-11-14追加：掌静脉 `PVA_PALM_SECOND_KEYPOINT_ENABLE` 默认关闭，跳过特征阶段的大图旋转和二次关键点检测，保留首次检测及小ROI处理。两种宏构建通过，当前板上为0；用户确认“掌识别速度明显变快，倾斜也能识别成功，框跟随正常”。10次成功任务38～93 ms，成功任务到显示中位243 ms。人脸失败分数表明小幅降低质量/IR阈值收益有限，本轮未改阈值。交接和SQLite仍有开销，独立临时库证明WAL/FULL值得后续实施；正式数据库仍为DELETE/FULL。详见[二次关键点、失败阈值与后续方案](evidence/image-resample/FIRST_KEYPOINT.md)。

2026-11-14追加人脸输入优化：默认NV12直接生成两张112×112对齐图，三种插值逐像素回归通过；保留reference整图转换和vpss硬件颜色后端做同程序对照。实景准备阶段129→约73 ms，但成功任务到显示仅500→475/481 ms，用户反馈三种都正常、没有明显变快。当前选择direct，RGB活体关闭、IR强活体开启，用户保存的活体阈值0.20保持不变。实现、后端生命周期与完整对照见[人脸输入优化](evidence/image-resample/FACE_INPUT.md)。

### RGB/IR人脸位置校准（2026-11-14）

工厂测试新增“人脸双摄对齐”：采集120组有效配对，用两路五点关键点拟合映射并以框验证，成功后自动保存、立即启用。
已校准的人脸认证通过RGB框直接计算IR裁剪位置，调用`pvaFaceLiveIrRegion`，省掉IR重复检测。
映射人脸框、关键点越界直接不合格，不修补映射框、不回退检测；IR按映射人脸矩形1.0倍裁剪，不向外扩展，缩放时保持比例并填充模型画布；掌静脉路径不变。

参数独立存储在`/mnt/system/ky50-data/face_ir_calibration.conf`。首台实机验证后的参数纳入
`assets/face_ir_calibration.conf`随应用发布，同一摄像头装配的后续设备直接复用，无须逐台校准；本机重新校准可覆盖默认值。
与`pvaConf.json`和`app.conf`分开。120帧校准、配对/误差门槛、加载规则及本轮验证见
[人脸RGB/IR校准记录](evidence/image-resample/FACE_IR_CALIBRATION.md)。本轮已采到120组实机参数并纳入assets，RMS为4.847像素，后续同装配设备直接复用。
最终1.0倍版本已上板，用户确认“成功提示速度及框跟随正常，这版体验比较好。认为这个优化成功”。
6次成功样本中位：IR45ms、后台170ms、成功任务至显示324ms；旧直接NV12版本分别183/305/475ms。
本轮已明显提速，但250ms总响应目标尚未达到；保留现有同步考勤和结果消费线程，后续另行优化。


## 2. 版本与目录基线

以下是2026-11-14最近一次部署的固定记录，不表示以后每次打开本文时的实时板端状态。重新上板应读取实际进程和配置核对，不能只看目录名或 PID。

| 项目 | 最近部署值 |
| --- | --- |
| 源码 | `SDK/cvi_mpi/sample_app/ky50_ui` |
| SDK 源码 | `SDK/libpva_face` |
| SDK 交付产物 | `SDK/libpva_face/build/cv184x-delivery` |
| 应用实际链接库 | `ky50_ui/pva/lib/libpva.a` |
| NFS 主机发布目录 | `/home/bonoy/NFS_Files/ky50_face_input_compare` |
| 板端发布目录 | `/mnt/data/opt/ky50_face_input_compare` |
| 运行程序 / 日志 | `/tmp/ky50-ui/ky50_ui` / `/tmp/ky50-face-direct-final.log` |
| 正式用户数据目录 | `/mnt/system/ky50-data` |
| ELF SHA-256 | `cfdda1e7827bc094550e84902ebf1e92a2f02ae722710f1dae6bcb8c9c2209a9` |
| 应用 libpva SHA-256 | `752386e4f2b46800bd58ee744a9d400fc44c9206a330e9b0e64dedda9a6fa8c0` |

当前 `cvi_mpi` 工作树中 `sample_app/ky50_ui/` 仍显示为未跟踪目录；不能认为新功能已由 Git 提交保护。继续开发或交接前，确认源码、配置、工具和必要文档的版本管理范围，保留现有未提交修改。历史发布包、`build/` 下的验证日志和源码备份也不要随手用 `make clean` 清掉。

## 3. 从哪里增加代码

| 文件 | 职责 / 扩展位置 |
| --- | --- |
| [main.c](main.c) | 线程启动与退出、预览源切换、帧交接、两种检测调度、结果绘制与统计 |
| [camera_port.c](camera_port.c)、[scale.c](scale.c)、[pixels.c](pixels.c) | VI/ISP、VPSS 缩放、按 stride 读取、旋转、颜色和布局转换 |
| [display_port.c](display_port.c) | LCD/VO 资源及最终显示提交；沿用已验证面板时序 |
| [biometric_worker.h](biometric_worker.h)、[biometric_worker.c](biometric_worker.c) | 单任务后台特征/认证、独占输入、结果交接与取消代次 |
| [palm_queue.h](palm_queue.h)、[palm_queue.c](palm_queue.c) | 有界最新帧队列；名字虽为 palm，已同时携带 IR 和人脸 NV12 |
| [handpose_bridge.cpp](handpose_bridge.cpp) | C/C++ 边界、PVA 初始化、公开 API 适配、两种 backend、SDK 参数应用 |
| [access.h](access.h)、[access.c](access.c) | 命令队列与快照、注册/识别状态机、优先级、离场、参数保存流程 |
| [access_store.h](access_store.h)、[access_store.c](access_store.c) | 人员和凭证关系、事务、恢复待办、考勤审计、SDK 参数持久化 |
| [face_ir_calibration.h](face_ir_calibration.h)、[face_ir_calibration.c](face_ir_calibration.c) | 120帧双摄配对、仿射拟合、独立校准文件与严格映射边界；通用默认值在assets，重新校准在主应用数据目录 |
| [app_config.h](app_config.h)、[app_config.c](app_config.c) | 主应用配置 `app.conf`；离场帧数、继电器时长、共用匹配确认和成功冷却；v1/v2/v3保留原值升级到v4 |
| [hand_overlay.h](hand_overlay.h)、[hand_overlay.c](hand_overlay.c) | 人脸/手掌坐标映射、绘制副本、显示防抖 |
| [ui.h](ui.h)、[ui.c](ui.c)、[user_ui.c](user_ui.c) | 页面、触摸回调、参数草稿、异步操作状态和人员流程 |
| [settings.c](settings.c)、[ir_exposure.c](ir_exposure.c)、[factory.c](factory.c) | 预览选择持久化、IR AE 反馈、工厂硬件测试；不要与识别策略混为一层 |
| [relay_control.c](relay_control.c)、[kernel/ky50_relay.c](kernel/ky50_relay.c) | UI线程非阻塞发脉冲，内核负责定时关闭、重触发和退出关闭 |
| [factory.c](factory.c)、[tts_task.cpp](tts_task.cpp)、[tts_mandarin.cpp](tts_mandarin.cpp) | 识别播报队列、工厂音频互斥、语音合成与视觉推理调度 |
| [text_frontend.hpp](../tts_cv184x/text_frontend.hpp)、[ky50_play.c](../ky50_audio/ky50_play.c)、[ky50_ao.c](../ky50_audio/ky50_ao.c) | 姓名与通用提示、流式 PCM 滤波、功放和 DMA |
| `tools/`、`evidence/` | 可重现测试工具和分阶段验证结论 |

`UI_PALM_ENROLL` 是既有枚举名，目前两种注册共用该页面，根据 `enrollment_modality` 分支；新增功能不要仅凭名字推断只支持掌静脉。

## 4. 线程、缓冲与生命周期

2026-11-14 结果交接优化：检测、特征/SDK认证和结果接收分离；业务状态、SQLite和ISP回调仍由同一把 `algorithm_lock` 串行保护。历史改造见 [异步识别验证](evidence/async-recognition/VALIDATION.md)，本轮实现与验证见 [结果交接与写库优化](evidence/image-resample/RESULT_LATENCY.md)。此前单算法线程的描述由本节更新取代。

```mermaid
flowchart LR
    C[采集线程：VI / VPSS / 切源] --> Q[单槽最新帧队列：IR + RGB NV12]
    Q --> A[检测线程：两种 Pose / 新帧状态 / 命令]
    A --> B[单个后台任务：特征或 SDK 认证]
    B --> D[结果接收线程：条件变量唤醒]
    A --> L[algorithm_lock：业务状态 / SQLite / AE]
    D --> L
    C --> V[最新预览副本]
    L --> S[业务快照与独立绘框副本]
    V --> U[主线程：LVGL / 触摸 / 合成与 VO 提交]
    S --> U
    U --> R[AccessCommand 有界队列]
    R --> A
```

运行期遵守以下所有权。初始化/退出期间，采集线程在算法线程启动前完成 SDK、数据库打开，并在算法线程退出后关闭；不能把这两个阶段误改成并发访问。

1. 主线程独占 LVGL、触摸和 UI 对象。按钮回调只校验、复制参数、入队和显示状态，不做 SDK 推理、数据库扫描、网络等待或文件批量复制。
2. 采集线程独占 VI/VPSS 的获取、释放和切源。算法只能使用应用拥有的帧副本，不能在原 VI/VPSS 帧释放后继续持有其地址。
3. 检测线程在 `algorithm_lock` 外执行两路 Pose；输入为其独占CPU副本。手掌 Pose 返回后先取得锁，发布原始掌优先信息，再解锁执行RGB Pose。每次重新加锁都检查媒体epoch；旧epoch只丢弃，不能提交业务。检测线程负责新帧/离场计数、SDK样本捕获和命令；结果接收线程由 `bio_worker_wait_result` 条件变量立即唤醒，在同一把锁内调用 `access_consume_results`，执行结果校验、注册/认证完成处理、SQLite和AE。两者不能并发改业务状态或操作ISP。后台特征/认证线程只执行SDK计算并返回独占结果，不写SQLite/UI；nice=1，结果接收nice=1，检测nice=3，采集/UI nice=0。
4. `palm_queue` 只有一个待处理帧，消费者取走后独占缓冲。替换旧待处理帧用于降低延迟，不算漏检；不要改成无限队列。`have_ir` / `have_face` 分别表示输入有效性，`epoch` 用于淘汰切源前结果。`face_pair`随同一槽传递RGB/IR原始PTS，不能用取帧完成时间替代；`ir_sample` 随 IR 图像传递采集序号、采集时间、曝光目标和 ISP 稳定标志，不能用消费结果时刻替代。
5. 当前输入采集后超过250 ms会被丢弃并打断连续计数；这是输入过期策略，与500 ms绘框结果超时、后台结果1500 ms有效期不同。新增任务不能长期占用算法线程，使输入不断过期。
6. 切源先清队列、递增 epoch、取消后台结果，再协调媒体资源。退出先由检测线程停止并 join 结果接收线程，再 join 检测线程，`access_close` 取消并 join 特征/认证线程，随后关闭数据库和 SDK，再停止媒体/释放队列；主线程等待采集线程退出后释放 UI、VO、SYS。不要用强杀或热卸载 VO 替代正常停止。
7. 后台只有一个任务槽，无待执行积压。人脸先用 `pvaCaptureFaceSample` 固化当前 NV12、浮点检测与关键点，后台用 `pvaGetFaceSampleFeat`，完成后释放；不能延迟调用旧的 `pvaGetFaceFeat` 并依赖“最近一帧”缓存。手掌复制 Y 图，SDK 对共用检测模型的输入/推理/输出加锁；人脸检测输出与特征输出分开，TPU提交串行，CPU前后处理允许并行。
8. 原始目标消失/输入异常会废弃该模态的在途结果；原始手掌非零（存在或未知）会立即废弃人脸任务。任务无法强行中断 SDK 内部执行，但结果不得用于业务成功提交、注册或更新 UI。有效结果最长保留1500 ms；立即接收还要求最新原始掌观测不超过250 ms，人脸结果另要求最新人脸观测不超过250 ms。页面epoch或尚未处理的配置/用户命令也立即取消结果。业务离场仍按每次有效 Pose 连续未检出计数，绝不等特征完成。
9. 修改参数、取消/删除/开始注册时，先取消旧任务并等待其自然结束；等待期间继续检测，不再提交新任务，随后由状态线程应用命令。保存提示只在真正应用后出现；仍是运行期实时生效。SDK生命周期和参数更改不能与后台操作直接并发。识别页面变化同样取消旧任务。

新增网络同步、U盘导出等耗时任务应使用有界后台任务；若要访问业务数据库，先通过现有所有者取得一致的数据或设计明确的同步协议。线程之间传数据与请求编号，不传 `lv_obj_t *`。用户离页后，旧任务不能操作已经销毁的控件。

### IR 曝光与掌静脉异步衔接（2026-11-13）

按最新现场要求，正常曝光调整不再阻塞认证：没有固定500 ms、没有固定3帧门限，也不要求ISP全局稳定标志置位。后台特征返回SDK质量通过即可继续匹配；SDK过亮/过暗/模糊等拒绝条件仍生效。ISP全局稳定标志随图记录用于诊断，不能作为额外的业务成功门槛。首次入场图像已经合格时，不为恢复历史曝光而改变它。

曝光写操作仍属于检测/业务线程；采集线程读取IR帧元数据。过亮/过暗反馈只使用对应当前曝光目标的新样本，丢弃旧/重复反馈，防止滞后图像驱动连续过调。读取/写入失败的1秒重试、亮度到边界的2秒退避只约束AE调整，不阻塞质量已通过的认证。曝光反馈返回值不得再次加入认证条件。

异步任务携带原图的采集序号、曝光目标和generation。真实成功后校验曝光版本及目标仍一致，再保存成功目标；不要求认证完成时刻等于特征反馈时刻。图像质量与身份匹配通过的结果不因后续AE状态变化而丢弃，但不一致的曝光凭据不能更新保存值。确认离场/切源和再次改曝光使旧曝光凭据失效。保存位置仍为主应用SQLite的`pva.ir_ae_target.v1`，不是pvaConf.json。

`BIO_PALM_RECOGNIZE`在一个后台任务内完成特征和匹配，消费结果后立即尝试提交当前新的IR样本，不重复计入场/离场，也不重复使用同一采集序号。取消异步掌静脉认证原180 ms人为间隔，注册与同步兼容路径保留。两种模态共用`match_confirmations`，1～10次，默认1次；在参数第6页设置。`candidate_count`与`face_candidates`分别累计同一UUID的有效匹配，达到该共用值才提交成功。修改参数会清除尚未完成的累计计数并取消旧后台任务，但不解除成功锁。它属于主应用策略，不是SDK参数。

两种模态共用`success_cooldown_seconds`，0～60秒，默认0秒，参数第6页保存后立即应用。冷却以最近一次真实成功为起点，跨模态共用；失败事件不会重置这个起点。设为0时，每种模态同一次停留只成功一次，达到该模态配置的连续离场帧数后重新进入即可再次认证；设为正数时还须满足成功冷却。修改冷却不解除成功锁，也不改变已经启动的继电器脉冲。未知人员的失败记录节流保留。

回归：`make exposure-test access-test biometric-test queue-test`与`tools/run_async_tests.sh`，覆盖无固定等待/旧曝光反馈/异步保存与恢复/任务取消，以及两种模态在3秒内离场重入、跨模态无冷却、持续停留不重复、共用匹配次数/冷却的默认值、边界及实时修改。板端结果见[evidence/palm-ae/VALIDATION.md](evidence/palm-ae/VALIDATION.md)。

### 人脸强活体（2026-11-13）

参数第6页的“强活体检测”默认开启，仅增强人脸识别，不参与掌静脉和注册。它由独立主应用app.conf的`strong_liveness`控制。2026-11-14改为两个独立开关：“RGB活体检测”只控制RGB特征流程，“强活体检测”只控制IR检查，支持全开、仅RGB、仅IR、全关；不再互相限制或自动关闭另一项。RGB仍经原SDK参数链路保存，IR仍保存在app.conf，不增加混用配置。两者当前共用人脸活体阈值。CV184X SDK初始化时保持共用活体模型可用，RGB关闭后冷启动也能执行IR检查。

2026-11-14扩展为全SDK统一图像采样宏 `PVA_IMAGE_RESIZE_METHOD`：0=各入口原实现，1=定点双线性+ARM NEON（默认），2=最近邻。涵盖RGB/IR检测、人脸对齐/质量/活体、掌一次/二次检测、特征ROI及旋转采样；取代仅控制活体的旧宏。切换时以同名环境变量构建SDK，再pva-sync并强制重链接应用，启动日志确认实际值。现有ISP/VPSS硬件缩放保持。覆盖清单、验证方法及全流程计时见[全SDK图像采样](evidence/image-resample/VALIDATION.md)。此前局部活体优化及用户反馈保留在[历史对照](evidence/ir-strong/LIVE_OPTIONS.md)。

2026-11-14全SDK版本完成实拍：用户确认“速度有明显变快”。人脸仅IR 7次/双活体6次、掌5次成功；后台任务中位334/424/67 ms，末次成功任务起点至上屏516/556/270 ms。该批次掌存在大ROI任意角旋转导致的623 ms后台长任务；随后关闭二次关键点的当前版本已消除这一尖峰，10次任务38～93 ms，详见[追加验证](evidence/image-resample/FIRST_KEYPOINT.md)。含重试的等待与上述单任务时间不同。完整分段、样本范围和剩余瓶颈见[全流程实测](evidence/image-resample/VALIDATION.md#全流程实拍)。当前保存RGB活体关闭、强活体开启，其他用户参数保持。

后台首先提取RGB样本并匹配，只有匹配到SDK用户的候选才检查IR活体：已校准调用`pvaFaceLiveIrRegion`，未校准调用`pvaFaceLiveIr`。IR为同批采集的540×960 Y，提交时复制为独占NV12并补UV=128。每个确认样本各自检查，false/异常不能发布业务成功或触发继电器。开关实时保存沿用取消旧任务、等待SDK自然退出后应用的协议；不能复用旧开关下的检查结果。

最初接入版同时锁住人脸检测/特征/数据库。优化第一轮在CV184X缩小到检测模型缓冲互斥，IR活体阶段允许RGB Pose继续；入口仍持有特征锁，配置、退出及特征推理须等待，不能直接去锁。IR路径只读取Y，检测、裁剪及缩放均按单通道计算，最后按模型要求复制为三个相同通道；保留原UV=128对应的亮度转换。实际耗时区分`BIO_IR_LIVE rgb_us`、额外IR调用`elapsed_us`、整体`BIO_STAGE`、检测周期及预览帧率，不能把后台线程理解为零开销。UI、采集继续独立运行。同步兼容路径也有同等IR成功门槛。当前优化及验证见[优化记录](evidence/ir-strong/OPTIMIZATION.md)。

优化前的同版本开关对照各5次成功：后台任务中位数由471.623 ms增至919.044 ms，增加约0.45秒；通过的IR调用中位数444.098 ms。采集仍约24 fps，活跃检测窗口最大周期由227.97 ms升至404.61 ms；用户反馈“明显会慢挺多”。这些是旧版任务及周期耗时，不是入画到提示的总时间或优化后结论；IR false重试还会增加等待。详细基线见[强活体验证记录](evidence/ir-strong/VALIDATION.md#板端开关对照)。默认开关仍为开启，实际运行按用户保存值。

2026-11-14 Y优化版板测8次成功：后台任务中位671 ms，IR检查212 ms，比初始强活体版分别减少约27%/52%，预览仍约24 fps。但用户反馈“还是很慢”：首次特征尝试到成功上屏中位约1.75秒，包含质量/RGB活体/IR未过后的重试。末次通过任务到上屏约868 ms；RGB约454 ms、IR约212 ms，另有结果交接和同步考勤保存。单Linux CPU的调度/资源竞争放大了前处理墙钟时间，下一步应重点分析RGB前处理、失败重试和结果发布路径，详见[分段分析](evidence/ir-strong/OPTIMIZATION.md#第二轮实拍结果及剩余耗时)。性能体验尚未验收通过。

接口只返回最大IR人脸的bool，不提供几何或身份对应信息。本轮绑定同一采集批次，但没有实现双镜头标定/跨模态身份关联；多人场景与活体攻防需专项验证。板端测量和验收边界见强活体专题。

## 5. 图像与双模态业务约定

| 用途 | 摄像头 / 数据格式 | 当前处理 |
| --- | --- | --- |
| 掌静脉 | IR pipe0，I2C3 `0x37`，算法使用 Y | 1920×1080 → VPSS 960×540 → GDC硬件顺时针90° → 540×960整帧，无裁剪；兼容接口缓冲的 UV 填128 |
| 人脸 | RGB pipe1，I2C3 `0x3f`，算法使用 NV12 | 1920×1080 → VPSS 960×540 → GDC硬件顺时针90° → 540×960；真实 VU 转为 UV，保留彩色信息 |
| 屏幕 | 当前预览源，480×854 RGB/ARGB | 独立缩放、旋转和显示裁剪；不要拿屏幕裁剪图代替算法整帧 |

这里的“RGB人脸”指 RGB 摄像头；`pvaGetFacePose` / `pvaGetFaceFeat` 实际接收紧密排列的 **NV12**，不是 RGB888，也不是 NV21。算法半尺寸来自硬件 VPSS；不能把它写成“ISP已直接输出540×960”。当前缩放 group1由采集线程顺序服务 IR/RGB，模型内部输入尺寸也不等于应用输入尺寸。两种算法仍接收紧密排列的540×960：GDC产生的576×960存储宽度及36像素右侧padding必须去除。真实UV只交换VU/UV，不得换成中性UV。

业务顺序必须保持：

- 用 `pvaGetHandPose` 和 `pvaGetFacePose` 的当次原始返回值判断是否存在目标，分别保留坐标副本。
- 两个目标同时出现时两个框都绘制；掌静脉优先限制的是后续业务，不是人脸检测或绘框。
- `raw_hand > 0` 即阻止人脸特征/注册/认证，即使手掌质量不合格或还未达到进入确认帧数；`raw_hand < 0` 是未知/错误，也不能当作无手掌放行人脸。只有有效的 `raw_hand == 0` 才允许人脸业务。
- 质量/活体失败不能注册或认证。显示副本可更新状态/颜色，不能改写SDK后续特征调用需要的原坐标、关键点及对应输入。
- 预览选为 IR 不会把人脸切到 IR。注册会临时切 RGB 预览，退出恢复之前选择；一次只进行一种模态注册。RGB/IR 切源和 DVP 切换的资源行为不同，切回后要清理旧 epoch。

历史“手掌检不出”的现场原因曾是补光灯未开启。排查时先确认模态、补光灯、图像亮度、输入格式和有效帧，再检查阈值，避免用降低算法阈值掩盖采集问题。

### 5.1 固定旋转与预览颜色转换

RGB/IR 预览与两种算法使用 GDC 的 `ROTATION_90`，即顺时针 90°。预览链路为group0缩放864×486 → GDC → group2按内容坐标(4,6)裁为480×854并转RGB888。IR预览仍直接使用Y转灰度，RGB/IR切换不重建采集器。DVP保持原软件路径。

**两级缓冲池都必须按旋转要求分配。** 当前BSP在启用GDC时，也把VPSS中间帧宽、高均向64对齐；只扩大GDC输出池会造成UV跨块损坏。group0中间分配896×512，GDC输出512×896；有效内容486×864，偏移L26/R0/T0/B32。group1中间960×576，GDC输出576×960；有效内容540×960，偏移L36/R0/T0/B0。必须使用实际stride和offset，不能把padding当裁剪内容。

RGB888不能直接使用这版BSP的GDC旋转接口。因此先对NV21旋转，再由group2硬件CSC；不得调用RGB888的`SetChnRotation`，即使角度为0也会报错。group2 crop相对于有效内容；VPSS会再加帧offset，不可重复加偏移。默认CSC矩阵按全范围Y处理，应用通过当前BSP的`VPSS_SET_GRP_CSC_CFG`明确设置与`pixels_nv21`相同的有限范围Y矩阵；该内部UAPI仅用于group2，升级BSP时必须复核ABI。group1不能套用这个矩阵。

初始化硬件旋转失败回退软件路径；可用`KY50_ROTATION=software`作诊断对照，`KY50_PREVIEW_CSC=software`单独关闭硬件颜色转换。运行中CSC组不可用时回退软件颜色转换。每次停机先停止并释放VPSS/GDC作业，再解绑并销毁各私有池。不得让上一代源的帧进入新源，也不能热卸载VO。

切换并行采集的预览源时，只重建预览组和预览颜色转换组。group1 和指纹 group7 保留。若硬件旋转后的预览或算法帧获取失败，放弃本进程后续 GDC 旋转，重建软件路径并重试同一张 VI 输入。重试失败仍按采集失败处理。观察日志中的 `ROTATION GDC` 和 `ROTATION_PIPELINE`，软件旋转会降低帧率。

旧双摄校准文件 `rgb1_ir0_ccw90_nv12` 校验通过后仅在内存中转换。设旧仿射为 A，翻转为 R(x,y)=(539-x,959-y)，则新映射为 R(A(R(x,y)))。重新校准写入 `rgb1_ir0_cw90_nv12`，再次加载时直接使用。图像已经旋转，显示层只需按 HandViewport 缩放和裁剪。

## 6. 离场、显示防抖和识别去重分别维护

| 机制 | 当前规则 | 后续修改注意 |
| --- | --- | --- |
| 掌静脉进入 | 连续2次原始检测命中确认 | 与离场阈值不同；短暂漏检后仍在同一会话时不重复进入确认 |
| 业务离场 | 两种模态各自连续未检出计数，默认5，运行值来自 `app.conf` | 按算法有效检测次数计数，不按摄像头帧数/屏幕刷新次数计数；命中或错误打断计数 |
| 绘框隐藏 | 连续3次未检出或首次漏检后150 ms，先达到者隐藏；完成结果超过500 ms也隐藏 | 仅影响显示；不能用“框还在”驱动认证，也不能用“框消失”代替业务离场 |
| 成功锁 | 同一目标未离场时不重复成功认证 | 页面切换、保存参数、单纯等待不得直接解除成功锁；保存离场阈值会重新开始计漏检 |
| 成功冷却 | 共用参数0～60秒，默认0秒 | 以最近一次真实成功计时；冷却为0仍须确认离场才能解除同次停留成功锁 |

人脸成功后仍检测和绘框，`face_held` 会跳过后续人脸特征/认证；掌静脉成功后在后台空闲时继续提特征更新质量和 AE，只停止认证调用。两者实现不同，不要为“统一流程”无意恢复重复认证或增加人脸特征负担。

### 6.1 成功显示与自动继电器

识别页面中，蓝框表示检测/质量合格但尚未确认成功，红框表示当前质量不满足要求，绿色只来自该模态的成功锁。注册页面仍以原SDK质量状态显示颜色，不触发开锁。`AccessSnapshot.verified_modalities`与成功文字来自同一个快照；UI先更新文字，再由`main.c`绘制框并一次提交VO，不用固定延时猜测认证完成。成功提示仍保留2.5秒；已成功目标在离场之前保持成功锁与绿框。

`success_sequence`只在配置数量的匹配、成功冷却及其他业务条件均通过时递增，携带模态、时刻和当次`success_relay_seconds`。UI线程每个序号只调用一次`relay_control_pulse`。注册、单次质量合格、未知人员、失败结果、参数保存、持续停留和过期异步结果都不能开锁。成功冷却默认0秒；同一模态持续停留去重，确认离场后重新进入即可再次认证。设为正数时跨模态共用最近成功的冷却时间。

`/dev/ky50-relay`由`kernel/ky50_relay.c` 2.0控制GPIOA21，高有效。`P N\n`提供1～60秒内核脉冲；再次确认成功时，结束时刻更新为本次触发之后N秒，不先断开。单字节`1`保留旧的固定5秒工厂协议。最后一个设备句柄关闭、正常退出或进程异常退出时立即拉低，内核定时器也独立于用户态运行。新模块定时器与重触发共享锁，并复核截止时间以防过期回调提前关断。

`run.sh`只在旧应用已停止时升级旧版继电器模块，使用模块版本2.0识别；不卸载媒体模块。识别开锁和工厂测试共用一个用户态控制器，避免独占设备的两个fd互相冲突。新时长保存后用于下一次确认成功；已开启的一次按原截止时间关闭，除非又有新成功重新计时。设备错误记录`ACCESS_RELAY rc`，不伪造硬件开启成功。

## 7. 人员、UUID 与数据演进

SDK UUID是0～99的整数模板ID，不是全局人员ID。必须区分：

| 标识 | 含义 |
| --- | --- |
| `users.id` | SQLite 永久人员记录主键 |
| `users.local_id` | UI使用的0～99资料编号，可复用，不等于模板ID |
| `(kind, template_uuid)` | 某模态模板的唯一标识；跨模态可同号 |
| `employee_id` | 工号字符串，保留前导零，不用于直接分配SDK槽位 |

掌静脉注册开始时调用 `pvaDataBasePickFreeId()`，人脸调用 `pvaDataBasePickFreeIdFace()`。每次注册只查询一次，先持久化绑定与待办，再调用注册；查询不占用ID，不能把查询结果当成已注册，也不能用资料编号代替它。未绑定在SQL中为NULL、应用结构体中为-1；**0是有效模板ID**。

识别、删除、取消和恢复都通过模态加模板ID查询人员。删除一个人员要分别操作其两种凭证；新增卡、密码或指纹时，不能再次引入跨模态共用裸UUID的假设。人脸默认一次采集生成3条模板，不是需要用户采集3次；模板大小/数量由SDK配置和接口确定。

考勤数据库使用 **WAL + synchronous=FULL**，不降低同步级别。打开时核验实际journal mode；256页自动checkpoint作为持续写入的兜底，双路均无目标且无后台任务时每秒最多一次PASSIVE checkpoint，正常关闭尝试TRUNCATE。`journal_size_limit=1 MiB`约束可回收日志的保留大小；长读事务可能阻止checkpoint，使WAL继续增长，不能把它当硬容量上限。正式数据仍在本机UBIFS，不能把WAL数据库移到NFS。所有导出读事务应尽快结束；在线备份使用 `access_inspect DB --backup NEW_FILE`，禁止只复制正在使用的 `.sqlite3` 而遗漏 `-wal`。进程强杀恢复测试不等于物理断电验证。

完成考勤写入尝试后才发布 `success_sequence`、绿框、提示和继电器事件。写入失败沿用“识别成功，记录保存失败”，不会伪造考勤落盘成功。UI提前读取成功快照并推进下一次显示，仍保留20 ms最小VO提交间隔；不从业务线程调用LVGL。新增 `BIO_RESULT wait_us` 测量结果就绪到接收，`ACCESS_PUBLISH`测量发布到VO提交，不能把后端、排队、写库、扫描显示混为同一个耗时。

当前 schema v3 的跨 SQLite/PVA 操作通过 `operations` 记录恢复；模板写成功但SQLite未提交、部分删除失败等情况已有恢复路径。新增操作要定义中间状态、失败恢复和唯一约束，不能只补一个界面成功提示。

**v1/v2旧数据直接清空是此前特定升级要求，已经实现；不是以后升级都可以清库的授权。** 该分支有 `templates_reset_pending` 标记，完成一次清理后，v3正常重启必须保留新数据。当前代码拒绝未知 schema；未来增加字段/表时明确升级和旧版回退策略，不要复用旧库删除分支。不同模型、模态或模板布局不兼容时，也要明确处理方案。

测试目录隔离必须同时覆盖 `--data-dir`、掌静脉 `database_path`、人脸 `database_path`。仅换SQLite路径仍可能写正式SDK模板库。详情见 [USER_DATABASE.md](USER_DATABASE.md)。

## 8. 配置归属与实时生效

| 配置类别 | 持久位置 | 生效方式 |
| --- | --- | --- |
| 主应用离场与继电器策略 | `/mnt/system/ky50-data/app.conf`，随 `--data-dir` 改变 | `ACCESS_APP_PARAMETERS`：校验、原子保存、更新内存，后续检测/成功事件使用新值 |
| 掌静脉三项SDK参数 | `users.sqlite3` / `device_meta['pva.parameters.v1']` | `ACCESS_PARAMETERS` → backend setter，立即生效，保存失败回滚 |
| 人脸七项SDK参数 | `users.sqlite3` / `device_meta['pva.face.parameters.v1']` | `ACCESS_FACE_PARAMETERS` → 人脸setter，立即生效，保存失败回滚 |
| 模型路径、输入尺寸、模板布局、SDK模块启用 | 发布的 `pva/pvaConf.json`，运行副本位于 `/tmp/ky50-ui/pva/` | 初始化参数，不属于当前运行期参数页面 |
| 预览选择 | `/mnt/cfg/ky50-ui/display-source`，随 `--config-dir` 改变 | `settings.c` 管理，与算法输入模态分离 |
| 上次IR成功曝光目标 | `device_meta['pva.ir_ae_target.v1']` | `ir_exposure.c` 管理，仅在对应手掌场景恢复 |

SDK setter会更新其内存配置和运行JSON；`run.sh` 每次启动会重新复制发布JSON，所以跨启动恢复依靠应用保存的参数。主应用的离场、继电器、匹配确认和成功冷却策略不能塞入 `pvaConf.json`，也不要写入SDK参数键。

`app.conf` 当前格式必须保持版本与校验一致：

```ini
version=4
palm_leave_frames=5
face_leave_frames=5
relay_seconds=5
match_confirmations=1
success_cooldown_seconds=0
strong_liveness=1
```

首次缺文件时生成默认值，已存在的有效配置必须保留；无效/不可读配置会提示错误并停止识别。读取v1/v2/v3时保留已有离场/继电器/共用策略值，为缺少的新策略补`match_confirmations=1`和`success_cooldown_seconds=0`；v1另外补继电器默认5秒，补`strong_liveness=1`并原子保存为v4。v4任一字段缺失、超范围及无效版本均拒绝。回退到只支持v3或更早格式的旧应用前应恢复备份配置，不能将v4直接交给旧解析器。未来增加主应用设置时同时更新结构体、版本/读取兼容、校验和原子保存逻辑，不能只在文件尾追加字段。手工改文件并不是当前已实现的热加载入口，实时更新应走页面命令链路。

人脸页面范围与API映射：

| 页面项 | 实际SDK接口 | UI范围 / 发布默认 |
| --- | --- | --- |
| 人脸检测阈值 | `pvaConfigSetModelProbabilityThresholdFace`；`pvaConfigSetFaceThreshold`为同义接口 | 0.01～1.00 / 0.50 |
| 质量检测 / 质量阈值 | `pvaConfigSetQualityEnableFace` / `pvaConfigSetQualityThresholdFace` | 开关 / 0.00～1.00；默认开启 / 0.30 |
| RGB活体检测 / 活体阈值 | `pvaConfigSetLivenessEnableFace` / `pvaConfigSetLivenessThresholdFace` | 开关仅控制RGB；阈值仍供RGB/IR共用，0.00～1.00；默认开启 / 0.50 |
| 认证阈值 | `pvaConfigSetAuthThresholdFace` | -1.00～1.00 / 0.24 |
| 过滤阈值 | `pvaConfigSetFilterThresholdFace` | -1.00～1.00 / 0.24 |

增加运行期参数时，按现有流程补齐：UI草稿 → 命令完整复制 → 工作线程校验/应用/持久化 → 成败快照及序号 → UI确认。保存失败不能显示成功；部分SDK调用失败要恢复旧值，恢复失败则禁用对应业务并提示。注册期间拒绝参数变更。属于初始化期的参数要明确重初始化流程，不能伪装成“保存立即生效”。

## 9. 增加页面或外设业务

新增页面从 `ui.h` 的枚举、`ui.c` 的路由及 `user_ui.c` 的业务页面入口接入；保持返回路径、对象生命周期、忙碌状态和错误反馈。人脸三页共用一份草稿，“保存人脸”保存全部人脸字段；“保存应用参数”只保存两个离场帧数和继电器秒数三个主应用字段。翻页不提交，退出参数页丢弃未保存草稿。

新增中文文案后运行 `python3 tools/make_fonts.py`，并用真实LVGL渲染检查480×854下的文字、按钮和触摸区域。只改枚举而没有接通事件、命令和工作线程，不算功能完成。

新增语音、联网或导出时，消费已确认的业务事件，保持人员ID和模态信息，耗时动作另设有界工作队列。继电器已有独立成功序号与内核定时协议；以后增加时段/权限组等条件，应在发布成功事件前判断，不能靠隐藏绿框代替授权条件。

<a id="ky50-app-build"></a>

## 10. 构建、发布与验证

在应用源码目录的 Bash 中执行。下列参数复现五寸 K13 应用。裸 `make` 默认选择 C25 且三项算法均关。只改文档时检查链接与内容即可。

```bash
flags=(KY50_LCD_RST_K13=1 KY50_WIFI_EN_K15=1 KY50_EARLY_DISPLAY=1 KY50_ENABLE_FACE=1
       KY50_ENABLE_PALM=1 KY50_ENABLE_FINGERPRINT=1 KY50_SHOW_PALM_ANGLES=0)
make -j6 "${flags[@]}" package
(cd build/deploy && sha256sum -c SHA256SUMS)
cat build/board/ky50_features.h

# 界面和业务检查，先完成主机公共对象，测试目标顺序执行。
make -j6 "${flags[@]}" TARGET=host ui_preview
mkdir -p build/previews
./ui_preview build/previews
make factory-test
make access-test biometric-test fingerprint-test async-test overlay-test queue-test exposure-test
make tts-test
make -C ../ky50_audio test WAV="$PWD/assets/spk/long.wav"
../../../libpva_face/tests/run_face_api_tests.sh
```

测试默认含ASan/UBSan。若当前执行环境只因ptrace限制导致LeakSanitizer失败，可给测试命令加 `ASAN_OPTIONS=detect_leaks=0` 并记录原因，不能因此关闭其他检查或忽略断言失败。不同 `make` 进程不要同时重建同一目标对象。

修改 `libpva_face` 后，按 [SDK说明](../../../libpva_face/README.cv184x.md) 生成交付库，再同步、强制重链接：

```bash
# 沿用上面的 flags 数组，在同一 Bash 会话中执行
make pva-sync
make -j6 "${flags[@]}" -W pva/lib/libpva.a package
sha256sum ../../../libpva_face/build/cv184x-delivery/lib/libpva.a pva/lib/libpva.a
sha256sum build/deploy/ky50_ui
```

`pva-sync` 同时复制头文件、静态库和模型，不只是换一个 `.a`。核对SDK交付、应用链接副本、打包模型与manifest是否成套。已有前处理优化覆盖NV12颜色转换、检测画布和HWC/CHW排列；变更预处理应重跑SDK `tests/testCv184Preprocess.cpp`，保持UV、通道顺序、填边、缩放及坐标还原一致。不同量化版本的输出dtype/scale也应以manifest为准。

上板使用新的发布目录，保留上一验收包。`run.sh` 把运行资产复制到 `/tmp/ky50-ui`，从NFS分发不等于从NFS直接运行ELF，也不等于安装固件。先验证主机密钥和板身份，再使用既有账号；本文不保存密码或设备授权内容。

```sh
# 板端：正常停止后，启动已经发布的新目录；替换下面目录名。
/tmp/ky50-ui/stop.sh
nohup /mnt/data/opt/NEW_RELEASE/run.sh --source RGB > /tmp/ky50-new-release.log 2>&1 < /dev/null &

# 初始化完成后检查实际运行身份，而不只检查NFS副本。
pid=$(cat /run/ky50-ui.pid)
readlink /proc/$pid/exe
sha256sum /proc/$pid/exe
cat /mnt/system/ky50-data/app.conf
```

停止超时先查线程和资源引用，不强杀、不热卸载VO。需要回退时先确认旧程序的数据/配置兼容性，再正常停止并启动保留包；不能把旧schema程序直接指向已升级的正式数据库。`install-local.sh` / `boot.sh` 是另一个安装流程，只有执行并完成冷启动验证后，才能记录新版本已自启。

## 11. 按修改内容做回归

| 改动类型 | 必须关注的行为 / 已有工具 |
| --- | --- |
| 新页面、文案、控件 | 实际指针点击、返回/取消、离页后异步结果、布局；`ui_preview`、`tools/user_ui_test.inc`，板上手指确认 |
| 识别、注册、UUID、恢复 | 跨模态同号、单模态满库、一次分配、部分失败恢复、掌静脉优先；`access-test`、`biometric-test` |
| 离场、参数 | N-1次保持/N次离场、命中/错误打断、不同模态不同值、保存当场生效、失败回滚、重启保留；不要用可配置成功冷却误判离场 |
| 取帧、线程、叠框 | 旧epoch丢弃、缓冲所有权、丢弃帧不算漏检、同时双框、倾斜手掌防闪、离场再进入；`queue-test`、`overlay-test` |
| 图像/预处理 | 主机与ARM像素比较、真实UV/stride、尺寸和坐标；`pixel_check`及SDK前处理测试 |
| RTC、网络校时 | 运行 `make factory-test`。离线先读 U7，联网后查 `RTC_AUTO verified U7`。验证首页秒数和待机分钟跨界。J21 掉电测试先隔离网络，防止自动校准覆盖原始读数。 |
| 外设、媒体生命周期 | 切源/退出重入、正常stop、故障恢复及实际物理效果；不能仅凭API返回成功验收 |

真实SDK参数隔离测试见 `tools/face_parameters_probe.cpp` 与参数验证记录；运行前停止媒体应用，使用独立临时配置和空模板库。该工具拒绝复用已存在的测试目录，失败重试前先确认遗留文件归属，不要误指正式数据。

诊断日志按层看：`FACE_STATS` / `PALM_STATS` 是检测统计，`PERF biometric.detect` 是双模态检测耗时，`PERF palm.access` 实际覆盖双模态业务耗时，`STATS` 是采集/显示速率，`PALM_SESSION` 与 `ACCESS departure` 是业务离场/参数状态。摄像头30 fps、显示提交次数、约10次/s检测和完整认证速度不是同一个指标。新功能需在同一光照、补光灯和目标场景下比较，记录仅人脸、仅手掌、双目标三种情况。

`SIGUSR1` 会触发实际画面及配对算法输入转储，不是纯文本状态查询；普通参数和性能排查优先用统计日志。需要图像诊断时明确采集范围，避免把现场生物特征输入混入通用交付包。

每次功能交付应留下：具体改动、验证命令与结果、实际运行ELF/库/模型身份、现场确认内容，以及未覆盖的边界。补充到对应 `evidence/`，同步本指南的当前状态和配置说明；历史验收记录保留原日期，不把旧阶段的20帧规则、只支持掌静脉或单模态帧率当成当前结论。

## 12. 三路 RTSP（2026-11-14）

工厂页 `UI_ACTION_RTSP` 只投递请求；采集线程串行处理媒体生命周期、失败恢复与三路健康检查。界面状态由实际结果回传，处理中禁用按钮，离页后保留服务状态。默认关闭，开关不写配置；`--rtsp` 仅用于启动诊断。

`camera_port.c` 的 `media_camera_start_mode(source,1)` 保留 IR pipe0 / RGB pipe1，并通过 `gc0328_start_parallel()` 把 DVP 接到 MAC2/dev2/pipe2。DVP仍使用TTL VI1输入和已经确认的swapped时钟接线。本节RTSP基线关闭后恢复双摄/独占DVP；§14指纹模式保持三路采集。SDK关闭SensorClock会影响共享时钟，因此并行DVP退出不单独关闭MCLK，由双摄生命周期最后处理。

`rtsp_stream.c` 使用VPSS group4/5/6，各2个私有块，将RGB/IR NV21和DVP YUYV转换为VENC要求的NV12。屏幕预览始终开启，不提供关闭预览按钮。RTSP基线将预览/算法缩放的池缩至2块、深度1；§14指纹三路模式也采用此配置；这样给约102 MiB的ION池留出编码和识别空间。VENC ch0/1/2分别服务rgb/ir/dvp；RGB/IR为960×540、2 Mbps，DVP为640×480、768 Kbps，H.264 Baseline、15 fps、GOP15。显式设置RC的首帧QP、I/P范围与I帧比例；本板只设置CreateChn码率属性时出现过超大码流。

VI取帧/归还始终由原采集线程执行，流不复用屏幕RGB缓存。编码输出和网络发送位于独立线程，最多2个待取编码帧；停止顺序为网络/编码、RTSP专用VPSS池、预览缩放、相机。不要在无提交帧时轮询本BSP的VENC QueryStatus，否则会阻塞后续提交。网络断开忽略SIGPIPE，由服务自身关闭连接；无客户端时仅准备SDP首帧，避免填满网络环形缓冲。

RTSP依赖SDK `ipcamera/components/comps_install/arm-none-linux-musleabihf/{rtsp,ringbuffer,osal}`静态库及对应头文件，不使用旧 `cvi_rtsp/libcvi_rtsp.a`。依赖路径与哈希记录在验证材料中。流为原方向、无UI/识别框、无音频。RGB/IR算法来源和原有叠框防抖不变；本节为11-14的RTSP基线；§14三路指纹模式中DVP预览继续运行三种检测。

`make rtsp_check`生成独立三摄诊断工具；运行前必须正常停止主应用并独占媒体锁，不指向人员库。`tools/check_rtsp.py`同时解码三路并检查帧数和解码错误，按README调用。开关、带客户端关闭、再次开启、本机三源切换和正常stop/start都要上板验证；图像方向、现场变化和实际手指操作需要现场确认。不要把NFS运行记录写成固件或开机自启交付。

## 13. DVP 默认反相（2026-11-15）

GC0328 在 Page0 的 `0x43 bit0` 开启 `Inverse_color`。本板实测它也反转亮度，可把黑底白色指纹图像变为白底黑色；用户已现场确认“白底黑色且显示正常”。不能仅依据 Application Notes 中“Cb/Cr 反色使能位”的描述判断它不会反转亮度。

`gc0328.c` 的共用 `start(int parallel)` 在通用寄存器表写完后、VI 就绪和 sensor 输出开启前，按 `{0xfe,0x00}` → `{0x43,0x01}` 配置。独占 DVP 的 `gc0328_start()` 和三路 RTSP 的 `gc0328_start_parallel()` 都走此处，重新初始化会自动恢复反相。反相作用于 sensor 的 YUYV 输出，因此同时影响本机 DVP 预览与 `/dvp` RTSP；RGB/IR 沿用原配置。无需增加逐帧 CPU 反相、UI 开关或配置文件。启动日志增加 `inverse=on`，实际生效仍以寄存器读回和图像为准。

运行时诊断写入后立即读回曾得到旧值；等待 150ms 后读回正确。此值只是本次诊断等待时间，不是精确生效延迟。生产初始化在输出关闭阶段配置，未增加额外等待；已验证开启采集后的寄存器为 `0x01`。恢复正相应只清 `0x43 bit0`；本次生产默认值为 `0x01`。

验证：`make -j8 package` 通过；默认 DVP 启动、`--rtsp` 三路并行启动均自动读回 `0x01`，抓图为白底。三路 TCP 并发解码10秒，每路151帧、耗时约11.5秒、零解码错误；DVP RTSP整帧也已保存核对。独占DVP采样 `LostFrame=0`、`VbFail=0`；并行采样 `VbFail` 非零，不能将本轮功能验证写成媒体全链路零告警。

独立发布目录为 `/mnt/data/opt/ky50_dvp_inverse_20261115`，strip ELF SHA256 为 `b4e8650868724e93b3836522761c84cca02e6ab6931247c3a9a47aed9798ab87`，构建包、NFS副本及实际运行文件一致。验证后保持默认DVP反相、RTSP关闭，与测试前业务状态一致。证据见 [固化验证](evidence/dvp/20261115-inverse/INTEGRATION.txt) 和 [此前寄存器对照](evidence/dvp/20261115-inverse/RESULT.txt)。本次固化到应用源码并验证应用重启；没有刷写固件或更新开机服务，整板断电后的旧启动入口不会因此自动更新。


## 14. 三路指纹集成（2026-11-15）

> 使用2026-11-16更新的SDK时，指纹预处理和有效样本条件以§14.2为准；本节原PPI/AREA整图流程与耗时为历史记录。

2026-12-16 起，应用以双 GC2083 为必选，GC0328 为可选。并行初始化检查 ID、启动和首帧，pipe2 首帧等待上限 500 ms。失败时只回收 DVP 资源，保留共享 MCLK 和双摄。设备离线后通过 `access_set_finger_online` 解除指纹对人脸、掌静脉的阻塞，保留 SDK 模板读写能力。工作中连续 1.2 秒缺帧也按离线处理，若底层仍在采集，重新收到 DVP 帧时恢复指纹检测。离线本身不计作手指抬起。RTSP 在开启时按实际可用设备建立两路或三路，健康检查以 RGB 和 IR 为准。

新增指纹存在检测 `pvaDetectFingerprint`，三路同时采集与检测，认证优先级为指纹 > 掌静脉 > 人脸。无指纹时不调用指纹特征/匹配，面积达标的指纹或在线模组短时丢帧时不允许低优先级认证结果提交；108面积不足只保持接触/离场状态，不抢占认证（见§14.2）。所有算法图像在异步队列中独立持有；使用每次新 DVP 帧的单调 sample_id，不能用重复帧累加注册进度或匹配次数。SDK 生命周期需要等待检测线程和认证线程结束。

DVP 原始 640×480 YUYV，在 `media_fingerprint_frame` 取 Y 并逆时针 90° 成为完整 480×640 GRAY8。保留已验证 GC0328 `0x43=0x01` 的传感器极性，不进行二次反相、屏幕裁剪或屏幕缩放。检测存在只检查中心 ROI，模型特征预处理保持 SDK 已验证的 PPI/AREA 算法，不能把屏幕预览图当作模型输入。具体样本与 ARM 耗时见 `evidence/fingerprint/VALIDATION.md`。

指纹配置在 pvaConf 的 fingerprint 三节：enable=true，embed_p333，sensor_dpi=500，presence_roi=[0.25,0.25,0.5,0.5]，min_contrast=16，auth_threshold=0.87，security_level=1，注册 3 个新样本，quality/liveness 均关闭（后端不支持）。存在检测是灰度统计门控，不是质量、活体或特征匹配。接口返回错误不得计为正常离场。

主应用当前只绑定 embed_p333，发现其它 model_variant 会拒绝初始化，防止不同模型库的同号 UUID 误绑定。后续若开放 embed_w160b 切换，须先实现按模型隔离的业务绑定。数据库 schema 4 将 fingerprint 纳入独立 `(kind,template_uuid)` 约束，v3 自动事务迁移并保留旧用户、考勤、设备参数、待处理操作。指纹 UUID 由 pvaDataBasePickFreeIdFingerprint 查询，0 是有效值，UINT16_MAX 为失败；查询不占号。每个用户目前支持一个指纹凭据，新增多手指需要扩展凭据主键，不能复用本地用户 ID 当模板 UUID。

用户管理中的“指纹”已启用注册/删除/恢复；注册时自动显示 DVP，结束恢复之前预览。DVP 预览不叠加坐标来自 RGB/IR 的检测框；RGB/IR 预览继续同时绘制人脸和掌框。指纹成功走同一考勤、提示、音频和继电器事件。共享 app.conf 的匹配确认次数、成功冷却和继电器时间；指纹离场当前为 5 次新帧无指纹，同一次停留只成功一次，采集错误或预览切换不能解除成功锁。新帧离场后可再次识别。

三路采集现在不依赖 RTSP 开关。RTSP 关闭只关闭编码和网络流，DVP/RGB/IR 为识别保留；CPU/ION 压力须按三路模式评估。保留工厂 RTSP 与显示/触控/补光验证。后续发布必须 `make pva-sync` 后重新链接，再检查实际运行哈希；包包含 pva_fingerprint.model 及其清单。用 `make fingerprint-test` 验证指纹路径，原生物识别/异步/WAL/队列测试也应通过。用户模板、授权文件和完整用户备份不得提交 Git。


§14补充：DVP预览的YUYV软件显示路径与RGB/IR的NV21算法GDC已经解耦，不能再根据当前预览源统一关闭硬件旋转。RGB预览空场景开关指纹对照：24.256→19.996fps、双检测90.883→98.125ms（约+8%）；不是成功认证耗时保证。指纹匹配分数诊断用环境变量PVA_FINGER_TRACE=1，正式运行可去掉；若降低认证阈值，应基于已注册和未注册手指分数评估，不能只凭存在检测的125张样本调整认证阈值。

### 14.1 RGB 预览下的三路性能优化

量产以 RGB 为预览，DVP 预览用于调试及指纹注册。当前启动使用 `run.sh --source RGB`，不会自动覆盖工厂预览源保存值。用户暂缓指纹“不灵敏”的处理，认证阈值保持 0.87，不能将性能优化混同于阈值放宽。

`scale.c` 的指纹输入默认走 VPSS group7：原尺寸 YUYV→NV21，最近邻系数，GDC 固定270°，只取旋转后有效区域的 Y。输出仍为完整480×640，无裁剪、缩小或二次反相。硬件缓冲宽度可能为512，按 stride 和 offsets 提取480有效列，不得把填边送给模型。组7与预览/算法/彩色转换组0～3、RTSP组4～6分开；生命周期由采集线程管理，失败回退原软件旋转。用户允许少量灰度变化，实板120帧误差统计见验证报告。

`KY50_FINGER_ROTATION=software` 用于回退；`compare` 将前120帧与软件参考逐像素比较，只打印统计、不保存图像。比较模式的粗差保护不是认证阈值，也不应长期用于帧率测量。默认模式仅运行硬件路径，硬件失败时本次媒体生命周期使用软件，重新初始化后可再尝试。

RGB/IR 预览时，`media_camera_try_get_dvp` 以timeout=0取已就绪帧，避免DVP约20fps限制RGB刷新率。没有新帧时仅复用最多100ms的已拥有GRAY8副本；不持有VI帧，不更新sample_id或指纹观察时间，不增加注册、匹配确认、离场计数。超过期限、图像准备失败或媒体epoch改变时按未知状态处理，不能当成正常“无指纹”。DVP 作为预览源时按预览超时取帧。

SDK `fingerprintImage.h::grayStdDev` 使用精确64位整数和/平方和，ARM启用NEON并行，最后才转double求标准差；不改presence_roi、min_contrast、模型AREA/PPI预处理或特征数据。125张样本分数与判定完全一致；主机与ARM还覆盖非16对齐、stride填边和平方和32位溢出的情况。

三路RTSP与新组7同时运行的短测通过（每路151帧、零解码错误），但不代表长时间老化、物理切源和量产识别率验收。最终空场景性能及现场验收状态以 `evidence/fingerprint/VALIDATION.md` 为准。新改动回归应包含重复sample_id不能解除成功锁或重复确认；误将缓存帧计数会导致离场过快或重复开锁。

### 14.2 指纹ROI与15%面积门限接入（2026-11-16）

`pva/pvaConf.json` 的 `fingerprint` 节已新增 `"min_area_ratio": 0.15`。SDK通用及CV184X配置也为0.15；缺省取同值。有效范围[0,1]，不能填15或字符串。这里是最小占比门限，不是每帧压力值；占比为SDK估计的指纹区域面积除以完整输入画面面积，不含裁剪边距、补白或外接框多余背景。

升级后的SDK：先以既有 `presence_roi/min_contrast` 做快速对比度过滤，再在完整原图定位；面积达到15%才返回OK。`pvaDetectFingerprint` 不运行NPU；`pvaGetFingerprintFeat` 复查相同门限，裁剪原图、等比例缩放、补255白边后推理。小于15%的轻触也返回NO_FINGER，特征长度为0、缓冲清零，不累计注册/确认。

主应用仍传DVP旋转后的完整480×640 GRAY8，不传显示图，不自行裁剪、DPI缩放或二次归一化。新SDK内部已处理ROI；保持实际stride和新帧sample_id。公开结构体和函数签名不变，`FingerprintRes_t.quality` 仍为-1，不是面积占比。

本地配置修改不表示运行中应用已更新。接入步骤：构建 `libpva_face/scripts/build_cv184x.sh`，在本目录执行 `make pva-sync`，再 `make -j8 -W pva/lib/libpva.a package` 强制链接，部署新的ELF和配置后正常重启。`pva-sync` 不覆盖本地 `pva/pvaConf.json`，修改配置后须重建其SHA256清单；本轮已同步该配置项的清单。只修改JSON、继续运行旧ELF时，旧库不会执行面积门控。

ROI改变了输入几何，部署前清理旧指纹模板以及对应的 `(fingerprint, template_uuid)` 应用绑定后重新登记；保留人脸、掌静脉和其它业务数据。原始128字节INT8存储、匹配阈值0.87、模型选择及API调用顺序不变。当前应用仍只绑定embed_p333。

联调重点：15%门限下轻触不得增加注册进度；面积达标后恢复提特征；5次新帧NO_FINGER的离场规则现在也包含面积不足，应检查持续轻触与重复开锁行为。停止SDK前仍须join检测/认证线程。已审批样本中47/55达标、8张低于15%被拒绝，70张空图拒绝；不据此推断生产识别率。先Detect再Feat会定位两次，独立单次前处理平均32.8ms不能当作应用总认证耗时。

SDK详细配置和生命周期见 [SDK_INTEGRATION_zh.md §9.1](../../../libpva_face/SDK_INTEGRATION_zh.md#91-面积门限与主应用接入2026-11-16)。本轮不自动重启现有主应用；新流程的实时交互验收另行记录。

验证边界：新版SDK主机ASan/UBSan及ARM构建通过；15%板端CPU回放的47张达标图，裁剪及224/160输入与审批版本逐字节一致。完整NPU公开API回放未完成，遇到与UI并行时的设备内存不足和设备信号量等待，已结束独立测试。证据在NFS `fingerprint_roi_config_20261116/`；当前运行中的主应用仍是原版本，须按上述步骤重链接部署后再做实时验收。


### 14.2 五轮指纹注册与面积状态（2026-11-16）

用户新编译的SDK已增加指纹ROI特征，旧全图模板不得继续认证。用户明确只删除旧指纹、保留人脸和掌静脉。应用用`fingerprint.input_contract`标记`cv184x-fingerprint-embed_p333-roi-20261116`；首次启动先通过SDK删除指纹模板，再事务清理指纹绑定和待完成指纹注册，最后落标记。中断可重试，不删除人员、脸/掌绑定、考勤或设备参数。后续重启保留新指纹，不重复清库。以后再改变模型/前处理必须显式评估新契约版本。

指纹注册不切换DVP显示，覆盖全屏进度页，底层原预览源与三路采集保留。页面显示第几次按压、百分比、保持/抬起提示；返回可取消。配置为regis_max_count=50、regis_center_count=5，SDK采样上限同步由16扩至50，模板包最多16条的限制保留。五轮各10个有效、不同sample_id的特征；每个样本进度增加2%。本轮未满10帧即抬手/发生采集错误，丢弃本轮暂存特征并回退到上一整轮进度，先前完整轮保留。

每满10帧才将这批提交到SDK，并停止提特征等待抬手。连续新帧NO_FINGER满2000ms才允许下一次按压；重复帧不计时、检测间断超过500ms重计、错误/重新接触会中断计时。最终50帧由SDK选出5个模板后完成注册。五轮控制属于主应用业务，SDK不能单凭50帧判断是否抬手。

`STATUS_FINGERPRINT_AREA_TOO_SMALL=108`表示已定位到指纹但面积不足，不等于NO_FINGER=101。主应用观察值2表示此状态：不提特征、不计注册/匹配、不计离场、不开始抬手计时。普通识别时，108不抢占掌/脸认证，也不取消它们的在途任务；面积达标的指纹仍优先，采集错误仍按未知阻止低优先级提交。注册中只运行被选中的模态。采集中提示完整按压；等待抬手时仍要求离开。真实检测失败是未知状态，不能推动进度。

SDK新增`pvaSetMinAreaRatioFingerprint(double)`，仅在线改变检测及Feat门限，持有特征锁后再持检测锁，不写JSON、不清注册缓存。开始注册设0.20，正常识别0.15；成功、失败、取消、超时、退出以及启动恢复都切回0.15。恢复失败则停用指纹业务并报错，不能静默继续。基准JSON保持0.15。其它配置setter原有持久化语义不变。

主要入口：`access.c`五轮状态与暂存、`user_ui.c`全屏百分比、`main.c`不切预览源及108状态映射、`handpose_bridge.cpp`运行期门限桥接、`access_store.c`单模态迁移。SDK涉及`pvaFingerprint.cpp`、`embedBackend.cpp`、公开头文件。后续重编静态库必须pva-sync并强制重链接。测试包含五轮50→5模板、部分轮回退、重复帧、短离开/错误、面积不足不离场、取消/超时恢复、人脸掌静脉保留及真实LVGL注册/返回流程。

本轮具体构建、部署和现场验收见`evidence/fingerprint/ENROLL50_20261116.md`。不要把11-15的“3帧注册、自动DVP预览、统计存在检测”作为当前行为；当前SDK使用ROI定位、108面积状态和50帧注册。

#### 14.2.1 面积不足与认证优先级分离

首轮实测已完成50帧注册，4次正常轮间抬手约2038～2058ms（另有一次未完成轮的重试2089ms），结束恢复min_area_ratio=0.15，新指纹成功。用户随后报告掌静脉受阻；日志可见手掌已检测到但指纹108反复抢占，首次掌会话features=0。之后仍有掌成功，且用户单独移开手指复测成功，所以不是永久锁死或掌模板丢失。

修复集中在`access.c::finger_blocks()`及其取消/清确认调用：观察值2不占认证优先级；接触、抬手2秒、成功锁及108跳过指纹Feat的语义保持。新增测试先在旧逻辑复现失败，再验证同步脸掌放行、异步掌任务不被108取消、达标指纹仍能取消掌任务，以及108不解除指纹成功锁。ASan/UBSan和异步、双模态回归通过。

SDK的108只是小纹理候选，并非物理接触的独立证据。空采集器返回108属于存在检测误判；本修复防止它阻塞其他模态，不宣称修复了误判本身。没有放宽指纹匹配阈值或把108改成无指纹。

#### 14.2.2 SDK空场景误判

经用户确认空采集器后捕获16张108和8张101，对相同局部小纹理误报增加“相邻2×2窗口纹线一致性>=0.60”的SDK存在判断，独立于面积门限。94空图全部无指纹，55真指纹保留存在（47达标、8不足）；有效模型输入不变，ARM回放与主机一致。真实物理成因尚未确定，不宣称所有污渍已解决。仅此检测门控不改变特征契约，不重复清库。

`KY50_FINGER_EMPTY_DIAG`仅用于明确安排空采集器的诊断：指向预先建立的私有目录，最多8张101+16张108，60秒自动停止，不保存合格指纹/脸/掌。正常运行不设置该变量；不要把诊断图像放进通用发布包。现场结果及hash见`evidence/fingerprint/ENROLL50_20261116.md`。

#### 14.2.3 当前第二轮存在检测

第一轮仅要求2×2一致性核心，现场仍有空置误报。最终SDK还要求整个候选至少55%的窗口支持纹线方向（一致性平方>=0.20），过滤只有局部核心的杂乱纹理。新增合成反例及第二批空场景，173张主机/ARM结果一致：118空图、55真指纹（47达标、8不足），有效模型输入不变。以本节及验证报告末节为当前状态，第一轮149张通过为历史结果。

第二轮已在NFS `ky50_fingerprint_presence_r2_20261116`运行，实际ELF已核对。用户确认空置后连续60秒无108，约22fps；三模态各1条注册数据保留、数据库完整性正常。用户已完成按压/抬手与模态切换复测；日志确认指纹7、掌4、脸2次成功，13次继电器rc=0，结束空场景持续101。实际反馈为“已完成”，不要扩写成额外UI或量产准确率验收。

#### 14.2.4 存在检测耗时

ARM同输入AB/BA对照（173张、每版16次）显示：真实指纹CPU时间约5.5～5.7ms→5.9～6.1ms，增加0.42～0.46ms；杂乱背景空图4.46→4.15ms；快筛空图约0.138ms不变。正常三路应用日志调用抽样均值14～16ms，包含调度，不能与CPU时间混用。探针无NPU、低优先级、未重启应用；完整口径和原始证据见[存在检测耗时](evidence/fingerprint/PRESENCE_TIMING_20261116.md)。

<a id="ky50-k13-audio"></a>

## 15. K13 识别语音维护（2026-12-17）

### 15.1 修改播报内容或触发条件

| 位置 | 维护约定 |
|---|---|
| [access.c](access.c) 的 `recognized()`、[access.h](access.h) 的 `AccessSnapshot` | 从匹配通过的 `AppUser` 复制 `success_name`，和成功序号、模态、时间一起发布。不要从 UI 提示解析姓名，考勤写入失败时提示会改变。不同模态的 SDK ID 可重号 |
| [main.c](main.c) 的 `success_sequence` 判断 | 每个新序号先请求继电器脉冲，K13 再调用 `speaker_recognized()`。保留原有离场、确认次数和冷却逻辑。不要在逐帧检测、画框或唤醒回调中触发播报 |
| [factory.c](factory.c) 的 `play_next_greeting()` 和 `factory_poll()` | UI 线程持有队列和播放器 PID，合成在后台执行。除当前播放外最多等 4 条，满时移除最早待播条目。进出 SPK 或 TTS 页调用 `factory_speaker_cancel()`，取消当前播放并清空队列 |
| [tts_task.cpp](tts_task.cpp) 与 [prepareGreeting()](../tts_cv184x/text_frontend.hpp) | 在发送首块 PCM 前确定姓名和兜底文案。保留空姓名请求。姓名包含无法转换的字符时使用通用播报。改文案后同步 [文本测试](tools/tts_text_test.cpp) 和 [板端合成对照](tools/tts_check.cpp) |

“识别成功”只说明身份匹配通过。考勤写入和继电器执行分别看各自的结果。不要让合成耗时、队列溢出或播放器异常改变认证结果，也不要把注册姓名写入命令行或调试日志。

### 15.2 查找无声、停顿或重复播报

先确认使用第 10 节的 K13 配置。`ky50_ui`、`tts/ky50_zh`、`spk/ky50_play` 和 `spk/ky50_ao.ko` 2.0 需要成套部署。固件由 `S21user` 加载媒体模块，`S22ky50_ui` 运行 `/system/ky50-ui/run.sh`。NFS 调试版把模型复制到内存，固件版的 `tts` 和 `pva` 目录链接到本机只读文件系统。两版的进程路径相同，仅凭 `/tmp/ky50-ui/ky50_ui` 无法区分。

在板端核对进程、播放器、驱动和日志。固件启动日志只保留开头 64 KiB。按第 10 节启动的 NFS 版请把日志路径改为 `/tmp/ky50-new-release.log`。

```sh
pid=$(cat /run/ky50-ui.pid)
readlink "/proc/$pid/exe"
sha256sum "/proc/$pid/exe" /tmp/ky50-ui/spk/ky50_play
ls -ld /tmp/ky50-ui/tts /tmp/ky50-ui/pva
cat /sys/module/ky50_ao/version
log=/tmp/ky50-ui-boot.log
grep -E '^(STARTUP|ACCESS_(RELAY|PRESENT|TTS)|FACTORY_(SPK|TTS)|TTS )' "$log" | tail -60
dmesg | grep ky50_ao | tail -12
```

1. **所有语音都无声**　先播工厂 SPK 的固定 WAV，检查 K13 接线、双 DAC 复用、驱动和功放。SPK 正常再试工厂 TTS 的“你好 Hello 0012”，逐项排查模型、读音表和英文合成。
2. **识别有绿框但不播报**　用同一个 `sequence` 核对 `ACCESS_RELAY`、`ACCESS_PRESENT` 和 `ACCESS_TTS`。播放器一次启动和一次退出各占一行，按 `pid` 配对。排队时启动日志会晚于画面。检查 `start_error`、`queue full`、`cancel` 和 `failed`。
3. **播放完成却有停顿**　`producer_ms ... rc=1` 表示合成线程成功，`result=done status=0` 表示播放器正常退出。仍要核对 `gap_ms`。若大于零，先检查播放器是否在首块后过早恢复优先级，再核对并发负载。[调整前](evidence/tts/greeting-board.log) 和 [调整后](evidence/tts/greeting-board-final.log) 均已保存。
4. **姓名错误或连续播报**　检查凭证所属用户、快照复制、离场和序号。运行 [主机回归](evidence/tts/greeting-host.log) 对应的 `biometric-test`、`fingerprint-test`、`async-test` 和 `tts-test`，重点复测“有姓名 → 空姓名”、同一人持续停留和多人连续到达。

流式接口、视觉与语音的 NPU 提交顺序及首声测量见 [TTS 开发记录](../../../../Doc/CV184X_TTS开发记录与应用集成指南.md#ky50-tts-stream)。单独运行板端 `tts_check` 前正常停止主应用，避免两个独立进程同时占用 NPU 和 ION。
