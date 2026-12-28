**适用范围**　Intel x86_64 · macOS 27.2（26B123）· [Liberator Beta 12](https://github.com/nullmoth/liberator/releases/tag/v3.0.0-beta.12)。图形相关实测来自 RTX 3080、NVMTL 和 NVK 环境。

## R5.2 · Geekbench 7 Metal Face Tracking 异常退出

Geekbench 7 的 Metal Face Tracking 任务会在 RTX 3080 上异常退出。该 AIR 程序用函数常量在共用同一 Metal buffer slot 的多个参数间选择实际缓冲区。R5.2 只在函数引用和常量值都能被精确解析、绑定且折叠时，先由 LLVM 生成已特化的链接程序，再交给 NVMTL 转译；不满足精确条件或特化转译失败时，仍走原有链接路径。这样不会把未选中的候选缓冲区参数当作有效地址带入实际着色器。

译库缓存标识从实际装入的动态库映像取得，避免按请求路径标记到与 dyld 最终加载映像不同的库。完整改动见 [`nvmtl-r52.patch`](patches/nvmtl-r52.patch)，它包含 R4.1 NVMTL 修复及 R5.2 增量，可单独从 Beta 12 基线导出。 上游修复见 [PR #113](https://github.com/nullmoth/liberator/pull/113)。

GUI 实测在 RTX 3080、26B123 上完成全部 11 项 Metal workloads，Face Tracking 与 Background Blur 都返回分项成绩；公开总分为 106,299。独立真实入口重放中，Face Tracking 的 15,400 B SPIR-V 与 GUI 进程的 GPU 缓存逐字节一致，Background Blur 的 19,560 B SPIR-V 也与其 GPU 缓存逐字节一致。预编译载荷与 R5.1 的 `libnvmtl_translate.dylib` 保持逐字节相同；此项结果验证着色器输出路径，不等于已在升级后的整套桌面中验收安装。

---

## R5.1 · loginwindow 异常登出

在 26B123 上，LaunchServices 判断窗口是否可见时会调用 `CGRegionGetBoundingBox`。Beta 12 和 R5 将区域指针放在 x86_64 的返回缓冲区位置，导致原生 CoreGraphics 在 `shape_bounds+2` 读取错误的形状指针。R5.1 使用正确的函数签名传递指针，并将矩形写回 ARM64 的 d0–d3。相邻的 `CA_CGRectApplyTransform` 也已修正，按 x86_64 调用约定传递完整的矩形和 128 字节变换矩阵。

本版替换两个通用宿主模板。它们的 A2X 构建标识分别为 `r27 GeekAudio-R5.1-26B123-mac` 和 `r27 GeekAudio-R5.1-26B123-cat`。旧版在缩放加平移测试中返回 `(1, 0, 5, 7)`，两个新宿主均返回原生结果 `(11, -2, 10, 21)`。报告设备的实际登录会话仍待验收。[异常登出跟踪 #4](https://github.com/GeekAudio/liberator/issues/4)

## R5 修复 DisplayPort 换孔后显示器不被识别

双屏工作时，把同一台显示器的 DP 线从显卡的一个接口换到另一个接口，NVKMS 已看到显示器，macOS 却没有为新增的帧缓冲区接通显示管线。[上游 PR #111](https://github.com/nullmoth/liberator/pull/111) 修正了 NVRMFB 的热插拔处理。

新版本先确认原输出已断开，再核对新接口的完整 EDID、显示模式和显示引擎。条件满足时沿用开机时已有的帧缓冲区、显示引擎和画面缓冲区。NVKMS 接受新输出后才更新绑定并通知 macOS。仅处理可唯一识别的外接单流 DP 显示器。MST、相同 EDID 无法区分的多屏、内屏等继续走原有流程。

**实机验证** 在 Intel 26B123、RTX 3080 双屏环境下，将 4K 屏从接口 `0x2` 移至 `0x6`，保留 `fb0 / head 0`。4K 60 Hz 恢复显示，另一台 1080p 60 Hz 屏幕仍在桌面中。该修复面向同一台屏幕换孔，未覆盖开机后新增第三台屏幕。其他显卡及扩展坞尚未实测。

**只提供完整安装。** 在已装原版 Liberator Beta 12 的系统上，运行一次 `Install.command` 即可安装全部匹配的组件。无需先装 R1–R5.1。R5.2 不提供差分包、分项安装或旧版备份迁移。定制组件和不匹配的文件保留原样，跳过的组件不会获得对应修复。

安装器只在原版 NVRMFB、辅助内核集合（AuxKC）、六个扩展、启动内核集合与实载状态匹配时，成对更新 NVRMFB 和 NullMoth 的 AuxKC。请在 `pkgroot` 目录先运行 `./Install.command --check`，确认同时列出 `dp-fb` 和 `dp-kc`。如显示“跳过 DP”，请保留当前配置并核对版本。

### 驱动和安装包验证

- 原版在换孔后新增了 `fb2`，已发布、已注册、有显示管线的位掩码分别为 `7 / 3 / 3`。修复后为 `3 / 3 / 3`，WindowServer 继续使用原来的两个帧缓冲区。
- 实机内核记录为 `hot-plug: DP move 0x200 -> 0x2000 connector 0x6 kept fb0 head 0`，六个扩展均已加载。单项回归覆盖同孔重连、新旧端口枚举顺序、遗漏旧句柄、无效 EDID、模式拒绝和提交失败。使用模拟 NVKMS 的本地测试另做了 100 次换孔。
- 已在隔离目录验证 17 项安装、签名与哈希检查、重复安装、整包回退和两项驱动写入之间的中断回退。另在临时 APFS 卷验证离线恢复。发布包的 NVRMFB 与实机验证版逐字节一致。为移除本机构建路径，发布版 AuxKC 重新生成，已核对六个扩展及链接内容。发布版 AuxKC 和完整安装流程尚未在另一轮实机启动中验收。

| 发布文件 | UUID | SHA-256 |
| --- | --- | --- |
| `NVRMFB` | `26F9D01F-ACE5-32FE-BB8C-00466B4ED8C3` | `7b317bcbc7bd0f7c8bf1465e6c489bd548fe4d45f44304f1c0022ce9f729b13f` |
| `AuxiliaryKernelExtensions.kc` | `C9009390-D2FB-5CB8-D669-5DA47F985D4B` | `6e3ac5d4ebb617dd0f3863801bd1d33f85859e4abbe3fa622cc921df9db3cf62` |

辅助集合只有 NullMoth 的 NMXAudio、NVAccel、NVRMAGDC、NVRMFB、RTW89Bridge 和 RTW89Wifi。沿用五项原版组件，只有 NVRMFB 的代码发生变化。启动和系统内核集合仅用于校验，不随包分发。

## R4.1 · QQ 识码相关的 GPU 修复

**仅供全新安装。** 适用于 Intel x86_64 上已安装原版 Liberator Beta 12 的 macOS 27.2（26B123 / Darwin 27.2.0）。无需依次安装早期补丁。安装器只使用本次的备份记录，不迁移旧版本。已有定制或无法匹配的组件会保留。

[上游 PR #110](https://github.com/nullmoth/liberator/pull/110) 修复 NVMTL 着色器转译器处理通用指针转换时丢失缓冲区地址的问题。QQ 识别二维码时出现过 GPU 设备丢失，随后 MPSImage 因输入为空而退出。独立 Vision 测试复现了设备丢失，出错着色器与 QQ 缓存中的版本逐字节一致。R4.1 保留原有 RenderBox 优化，只追踪不改变地址和地址空间的指针转换。

在 Intel 26B123、RTX 3080、NVMTL/NVK 上，合并版重放产生的 SPIR-V 与正确对照逐字节相同。Rust 转译器 2,316 项测试通过，2 项忽略。实测边界见发布说明。未修改 QQ，未在 QQ 本体中验证识码，也未验证其他显卡。非 NVMTL 机器和使用定制驱动的机器不会自动获得这项修复。

## R4 的三项更新

感谢 Raijin451 在上游提供问题、示例和测试材料。本次实测使用 Intel 26B123 上的隔离宿主及签名应用副本。实现与测试使用 Codex。对应上游 [PR #109](https://github.com/nullmoth/liberator/pull/109)、[PR #107](https://github.com/nullmoth/liberator/pull/107) 和 [PR #108](https://github.com/nullmoth/liberator/pull/108)。

- [#93 浮点结构体](https://github.com/nullmoth/liberator/issues/93)　原生 x86_64 将多个 float 成对放入 XMM 寄存器。A2X 现在按 ARM64 约定把小型同类结构体的成员分开放入浮点寄存器。Swift 调用从 2/6 提升到 6/6，模拟 DockHelper 方法的矩形测试从 0/3 提升到 3/3。R4 更新通用和 Catalyst 宿主，保留已有的 Dock 专用实现。未重启桌面验证菜单。
- [#94 国际象棋](https://github.com/nullmoth/liberator/issues/94)　scanf 读取浮点数时需要目标地址。修复参数分类后，系统自带的 sjeng 引擎由退出 139 变为收到 e2e4 后正常应棋并退出 0。两种宿主各通过 12 项格式测试。未验收整套图形界面。
- [#95 通用应用签名](https://github.com/nullmoth/liberator/issues/95)　a2x-userapps.sh 扫描时保留自带原生 Intel 主程序的应用及其嵌套助手。用 Beta 12 工具在签名测试应用上验证，改写的助手从 1 个降到 0 个，外层签名严格校验通过。纯 ARM 应用仍按原流程转译。此项只预防后续误改，已受损的应用需从可信原始副本恢复。

## R3.1 的历史变更

R3 曾跳过部分 Beta 12 原版通用宿主，也未更新 Mac Catalyst 宿主。请把 R3 系列安装、升级和回退问题发到 [GeekAudio/liberator #3](https://github.com/GeekAudio/liberator/issues/3)，上游 PR #104 只讨论共享栈参数缓存。

- 通用宿主除了已知的签名版 `a892d671…`，还接受实机安装版 `43903097…`。两者的代码和权限一致，签名区的长度与填充不同。安装器检查完整 SHA-256、原始模板和签名。只有 `.unsigned` 相同不会触发覆盖。
- `a2xhost-cat` 单独按 Mac Catalyst 27.2 构建，保留原版的首项依赖 `a2xpre.dylib`。安装器只接受匹配的原版签名文件、未签名模板及依赖。两个宿主分别沿用原标识与权限。保留其他宿主、分派入口 `a2xhost`、未签名模板和已生成的应用副本。
- 隔离测试中，旧版两个宿主在最后 10 万次冲突调用中各增加 12,800,000 字节，更新后各增加 0 字节。测试衡量该缓存的增长，未验证日常系统中的 PID 1 宿主映射、长时间内存曲线或 Finder 手势崩溃。


源码包 `Liberator-Beta12-System-Patches-26B123-r5.2.zip`，按症状选用其中的 **26 份源码补丁（含组合版本）**。包内附中文说明、源码校验工具和系统设置专项工具。构建或集成后才能改变相应组件的行为。需要中文版安装应用的用户请下载 [Liberator ZH 0.12.0](https://github.com/GeekAudio/liberator/releases/tag/v0.12.0-zh.1)。

## 功能修复

## R3 修复了两处持续增长

**A2X 栈参数缓存**　旧宿主在调用点冲突时反复分配 128 B 的堆块。R3 将 C 与 Swift 桥接共用的布局表固定为 8,192 项，最多探测 8 次。表满或槽位忙时用本次调用的局部存储。已发布的布局保持只读。代码代次频繁变动时，回退到重新扫描的频率可能上升。

**NVMTL 资源历史**　驱动为故障报告保存内存、图像和视图的生命周期。旧表持续追加已销毁记录，部分延迟销毁的视图也未标记死亡。R3 在驱动实际销毁视图时记账，表满时保留全部存活和暂存资源以及最近 2,048 条创建记录。只有可释放至少四分之一槽位时才压缩并重建索引。因此大量真实存活资源仍可扩容，故障报告不再保留所有历史。

### 验证范围

- 在 Intel 26B123 的 WindowServer 上，使用保留本机定制功能的通用宿主实测同一 A2X 改动。桌面约 192 秒，128 B 存活块净增由 56,020 降至 61。播放 4K 片源的小窗测试中，首末堆采样相隔约 131 秒，净增由 65,592 变为净减 7。该统计涵盖整个进程。[原报告 #3](https://github.com/GeekAudio/liberator/issues/3) 提到的 Finder 手势 SIGSEGV 仍待单独定位。
- 同机 RTX 3080 由独立测试进程直接加载 R2、R3 驱动。每轮新建并释放纹理、视图与堆，共 32,768 轮。R2 三表最终容量 27,000,832 字节，R3 为 1,212,416 字节，从第 1,024 轮起的 32 个采样点保持不变。R3 三次 Metal 绘制的 12,288 个像素值全部吻合。
- **R3 测试时本机 WindowServer 尚未加载该版驱动。** 未做 30–60 分钟播放或全套安装重启验收。独立进程测得的是三张表的容量，无法据此推算 WindowServer 总内存节省。XPC 等其他存活对象的长期趋势仍待验证。

### 既有组件

| 遇到的问题 | 本次改动和验证结果 |
| --- | --- |
| 访达搜索或索引操作触发异常 | `finder-spotlight` 修正跨架构回调的参数、生命周期、索引释放及同步时的电源断言回调。实机新文件改名后能搜到新名，最新同步回调通过隔离测试。**既有索引仍可能显示旧名**。[#82](https://github.com/nullmoth/liberator/pull/82) |
| Dock 右键菜单偏离图标，首次打开等待较长 | `dock` 补齐菜单定位所需的四个坐标分量，调整 DockHelper 服务注册、宿主选择和首帧处理。实机菜单恢复对齐，五个应用的菜单都能展开和关闭。最新 RenderBox 优化仅完成离屏验证，首次右键仍可能慢。[#65](https://github.com/nullmoth/liberator/pull/65) · [#81](https://github.com/nullmoth/liberator/pull/81) |
| 日历图标只显示日期，缺少星期 | `calendar` 修复先绑定纹理、后创建渲染管线时第一次绘制读到空纹理的问题。日历未启动时，Dock 实测恢复显示「周日 20」。**已包含在 dock 中，两者选一。** [#80](https://github.com/nullmoth/liberator/pull/80) |
| 双击图片时「预览」启动后退出 | `preview` 将 SpatialPreview 及其服务加入 A2X 缓存生成清单。重建后的实机样本可打开 PNG、JPEG 和 PDF。[#66](https://github.com/nullmoth/liberator/pull/66) |
| 访达图片只有通用图标，空格键看不到原图 | `quicklook` 修正空分类的返回长度，保留访问检查结果。等效 EFI 补丁启动后实测 JPEG、PNG 缩略图和空格预览正常。本包源码通过 9 项原生测试，未随包提供 EFI。[#68](https://github.com/nullmoth/liberator/pull/68) |
| 双击 ZIP 后没有解压文件 | `archive` 让归档实用工具的专用宿主正确注册并连接 AUHelperService。实机用中文文件名和应用包验证了解压、内容及应用签名。[#69](https://github.com/nullmoth/liberator/pull/69) |
| 「关于本机 → 更多信息」弹出应用选择框 | `settings-links` 检查系统设置的 LaunchServices 注册，仅在识别到已知错误且明确指定刷新时更新该条记录。原生和转译环境均能打开「通用 → 关于本机」。[#83](https://github.com/nullmoth/liberator/pull/83) |
| 系统设置侧栏和「通用」图标反复只剩底色 | `settings-metal` 让匹配的 RTX 3080 上的 `iconservicesagent` 使用 Metal，避免 CPU 渲染丢失前景。保留自定义规则和符号链接。单项实测在新会话中复查 32 个 2× 请求均有前景。[#92](https://github.com/nullmoth/liberator/pull/92) |
| 系统设置二级页面的图标只剩底色 | `settings-icons` 检查 1×、2× 图标，可按需重新生成缺失前景的项目。实机修复 25 个异常图像版本，复查 136 项均正常。仅提供检查和定向刷新工具。[6f84f62](https://github.com/GeekAudio/liberator/commit/6f84f6204b21c413c52b79ceeffbcd7931124535) |

## 仍有已知限制的改进

| 组件 | 实测与限制 |
| --- | --- |
| `menubar` 苹果菜单和控制中心 | 保留实机最终采用的 V29，修复延迟查找类名时读取错误记录而退出的问题，减少 Swift 回调开销。两侧点击仍可能需要数百毫秒。[#64](https://github.com/nullmoth/liberator/pull/64) · [本仓库 #1](https://github.com/GeekAudio/liberator/pull/1) |
| `windowmanager` 窗口拖拽 | 采用 [#67](https://github.com/nullmoth/liberator/pull/67) 的专用宿主改动，减少 Swift 迭代、字典查询和寄存器复制开销。保留 Beta 12 栈保护，未打包本机 R18 实验树。拖拽仍可能掉帧。 |
| `webkit-gpu` Safari 滚动 | 让 WebKit GPU 进程先完成共享图块写入，再通知其他进程。实机抽样未再见半行错位，整行文字延迟出现仍可能发生。未附带 WebKit 或 Safari。 |
| `capture` 窗口采集 | 减少重复申请共享显存。实机合并驱动中，单路静置时窗口查询中位延迟从 18.27 降至 4.27 毫秒。双路采集未改善，仍有超过 100 毫秒的停顿。 |

## 使用前请看

- 基线为 `3c1fa1e`。每次从干净基线选择一份补丁，**不要依次应用全部文件**。多个专用宿主修改同一份转译层源码。
- 发布前逐份验证了 SHA-256、应用后的 Git 源码树和反向还原。实机结果来自各组件单独验证或注明的等效实现，整包只在隔离目录中验证过安装与回退。
- 开发者源码包不含安装载荷、Apple 二进制、EFI、内核扩展成品或个人日志。其校验值见 `SHA256SUMS.txt`。PR 链接供核对来源，版本以包内清单为准。

## sharingd 历史回归

原版 Beta 12 已修复 Swift 异步栈回收问题。R5 仅保留 [#106](https://github.com/nullmoth/liberator/pull/106) 对应的 `sharingd-swift-regression` 源码测试。导出后在源码根目录执行 `python3 -m unittest tests.test_swift_door_stack_pop`。旧宿主的独立更新工具已从完整安装包移除。
