# Liberator Beta 12 系统修复补丁 · 26B123 R5.2

目标为 Intel x86_64 上运行的 macOS 27.2（26B123）。[修复清单与实测边界](CHANGES.md)列出了适用症状、对应组件和原始 PR。下文命令从解压目录运行。

## R5.2 · Geekbench 7 Metal Face Tracking 异常退出

Geekbench 7 的 Metal Face Tracking 任务会在 RTX 3080 上异常退出。该 AIR 程序用函数常量在共用同一 Metal buffer slot 的多个参数间选择实际缓冲区。R5.2 只在函数引用和常量值都能被精确解析、绑定且折叠时，先由 LLVM 生成已特化的链接程序，再交给 NVMTL 转译；不满足精确条件或特化转译失败时，仍走原有链接路径。这样不会把未选中的候选缓冲区参数当作有效地址带入实际着色器。

译库缓存标识从实际装入的动态库映像取得，避免按请求路径标记到与 dyld 最终加载映像不同的库。完整改动见 [`nvmtl-r52.patch`](patches/nvmtl-r52.patch)，它包含 R4.1 NVMTL 修复及 R5.2 增量，可单独从 Beta 12 基线导出。 上游修复见 [PR #113](https://github.com/nullmoth/liberator/pull/113)。

GUI 实测在 RTX 3080、26B123 上完成全部 11 项 Metal workloads，Face Tracking 与 Background Blur 都返回分项成绩；公开总分为 106,299。独立真实入口重放中，Face Tracking 的 15,400 B SPIR-V 与 GUI 进程的 GPU 缓存逐字节一致，Background Blur 的 19,560 B SPIR-V 也与其 GPU 缓存逐字节一致。预编译载荷与 R5.1 的 `libnvmtl_translate.dylib` 保持逐字节相同；此项结果验证着色器输出路径，不等于已在升级后的整套桌面中验收安装。

R5.2 完整安装包只有一个入口：[`Liberator-Beta12-System-Installer-26B123-r5.2.tar.gz`](https://github.com/GeekAudio/liberator/releases/download/v0.12.0-system.5.2/Liberator-Beta12-System-Installer-26B123-r5.2.tar.gz)。

## R5.1 · loginwindow 异常登出

在 26B123 上，LaunchServices 判断窗口是否可见时会调用 `CGRegionGetBoundingBox`。Beta 12 和 R5 将区域指针放在 x86_64 的返回缓冲区位置，导致原生 CoreGraphics 在 `shape_bounds+2` 读取错误的形状指针。R5.1 使用正确的函数签名传递指针，并将矩形写回 ARM64 的 d0–d3。相邻的 `CA_CGRectApplyTransform` 也已修正，按 x86_64 调用约定传递完整的矩形和 128 字节变换矩阵。

本版替换两个通用宿主模板。它们的 A2X 构建标识分别为 `r27 GeekAudio-R5.1-26B123-mac` 和 `r27 GeekAudio-R5.1-26B123-cat`。旧版在缩放加平移测试中返回 `(1, 0, 5, 7)`，两个新宿主均返回原生结果 `(11, -2, 10, 21)`。报告设备的实际登录会话仍待验收。[异常登出跟踪 #4](https://github.com/GeekAudio/liberator/issues/4)

导出 `a2x-r51` 并按下文构建两个宿主后，用原生 x86_64 和同一程序的 arm64e 版本检查矩形、空区域和变换结果。编译器需要支持两种架构。

```sh
bash tools/region-abi/run.sh --iterations 32 --threads 4 "$PWD/mac-out/a2xhost-mac" "$PWD/cat-out/a2xhost-cat"
```

## R5 · NVRMFB 换孔修复

[上游 PR #111](https://github.com/nullmoth/liberator/pull/111)。此压缩包面向开发者。预编译的 R5.2 完整安装包只有一个安装入口。`tools/installer` 中的脚本用于源码审阅，缺少安装载荷，不能独立安装。

```sh
python3 prepare.py /path/to/liberator nvrmfb-dp-move ./fb-src
python3 ./fb-src/source/nvidia/tools/test_nvrmfb_dp_move.py
OGKM=/path/to/open-gpu-kernel-modules-620.70.06 bash build-nvrmfb.sh ./fb-src ./fb-out
```

驱动测试用合成 EDID 和模拟的 NVKMS 调用生产代码中的换孔逻辑。构建使用 NVIDIA open-gpu-kernel-modules 620.70.06 头文件、支持 x86_64 的 clang++、ld 及 macOS 26.5 SDK。可显式设置 `SDKROOT`、`KSDK`、`CXX`、`LD_X64`。输出为离线 `fb-out/NVRMFB`，脚本不会安装驱动或重建系统集合。实机验证范围与发布文件 SHA-256 见 [变更记录](CHANGES.md)。

## R4.1 图形转译器

安装包仅面向全新安装。QQ 识码相关修复来自 [#110](https://github.com/nullmoth/liberator/pull/110)。选 `nvmtl-array-ref` 查看 R4.1 的单项改动，或导出 `nvmtl-r41` 获取 R5.1 图形组件的完整源码改动。R5.2 的 Geekbench 7 修复见 `nvmtl-r52`，它合并 R5.1 NVMTL 改动并从原始 Beta 12 基线独立导出。

```sh
python3 prepare.py /path/to/liberator nvmtl-r41 ./gpu-src
cd gpu-src/source/nvidia/translator
cargo build --release --locked --manifest-path wrapper/Cargo.toml
cargo test --lib --manifest-path translator/Cargo.toml
```

需要 x86_64 Rust 工具链、macOS SDK、链接器和可用的 SPIRV-Tools。测试使用独立的 translator 清单，可能更新测试目录内的 Cargo.lock。正式动态库使用 wrapper 的锁文件构建。发布前清除调试路径，设置安装名 `@rpath/libnvmtl_translate.dylib` 并签名。安装包的 src/translator.tar.gz 包含相应源码和测试所需的公开样例。tools/installer 中是本次安装器的脚本副本，独立运行请用 Installer 包。

## 构建通用与 Catalyst 宿主

从 Beta 12 导出 `a2x-r51` 组合源码，包含两个矩形桥接、栈参数缓存、scanf 和浮点结构体修复。Mac Catalyst 的宿主使用独立的构建入口。需要匹配的 Beta 12 `a2xpre.dylib`，其他工具链变量与下文相同。

```sh
python3 prepare.py /path/to/liberator a2x-r51 ./stack-tree
bash build-catalyst.sh ./stack-tree ./cat-out
bash build-host.sh a2x-r51 ./stack-tree ./mac-out
bash tools/stack-traffic/traffic.sh "$PWD/cat-out/a2xhost-cat" "$PWD/mac-out/a2xhost-mac"
```

只对自己构建的独立测试宿主运行最后一条命令。它在临时目录构建 ARM64 测试程序和本地采样库，打印每 10 万次调用的存活分配量。构建输出没有系统权限配置。用配套安装包做完整性检查和安装。R5.2 安装包反馈请使用 [GeekAudio/liberator Issues](https://github.com/GeekAudio/liberator/issues)。

## 按组件导出源码

| 用途 | 补丁名 | 需要处理的组件 |
| --- | --- | --- |
| 同屏 DP 换孔后不识别 | `nvrmfb-dp-move` | NVRMFB 热插拔与回归测试 |
| QQ 识码相关 GPU 设备丢失 | `nvmtl-array-ref` | 转译器指针传播及回归测试 |
| R5.2 Geekbench 7 Metal 修复 | `nvmtl-r52` | R5.1 NVMTL 合并改动与条件缓冲区特化、缓存映像识别 |
| R5.1 NVMTL 合并源码 | `nvmtl-r41` | 图形插件、转译器及相关测试，含 QQ 识码修复 |
| 矩形边界及三维变换 | `a2x-region` | 通用 macOS 和 Catalyst 宿主中的两个 C 接口 |
| R5.1 合并宿主 | `a2x-r51` | 上述接口和 R4 的全部宿主修复 |
| R4 通用和 Catalyst 宿主 | `a2x-r4` | 含栈参数缓存及下面两项宿主修复。独立 Swift 测试在 a2x-float-struct 中 |
| 小型浮点结构体丢失坐标 | `a2x-float-struct` | ObjC 桥接与 Swift 测试 |
| 国际象棋引擎启动崩溃 | `a2x-scanf` | scanf 目标指针及格式测试 |
| 原生 Intel 应用签名被破坏 | `userapps` | 应用扫描脚本和签名测试 |
| WindowServer 等进程的 128 B 堆增长 | `a2x-stack-cache` | 通用 A2X 宿主及碰撞回归 |
| 驱动内存、图像和视图记录持续增长 | `nvmtl-history` | NVMTL 插件及保留策略测试 |
| 访达搜索、Spotlight 回调 | `finder-spotlight` | Finder 与索引服务的 A2X 宿主 |
| Dock 右键菜单定位和首次显示 | `dock` | A2X 宿主与分派、NVMTL、着色器转译器。已含日历补丁 |
| 只修复日历星期 | `calendar` | NVMTL 插件 |
| 预览图片或 PDF 时退出 | `preview` | A2X 缓存生成清单。实际使用仍需重新生成转译缓存 |
| 访达缩略图和空格预览 | `quicklook` | Liberator 的 Sandbox 组件，涉及内核构建 |
| 双击 ZIP 解压 | `archive` | 归档实用工具专用 A2X 宿主 |
| 设置侧栏和「通用」图标只有底色 | `settings-metal` | Beta 12 图形安装脚本、2× 检查器与临时卷测试，见下文 |
| 更多信息打开失败、设置图标缺失 | `settings-links`、`settings-icons` | 两项工具可直接从下方入口使用 |
| 苹果菜单、控制中心 | `menubar` | 分别构建 MenuBarAgent 与 ControlCenter 专用宿主 |
| 窗口拖拽 | `windowmanager` | WindowManager 专用宿主 |
| Safari 共享图块错位、窗口采集 | `webkit-gpu`、`capture` | 两份独立的 NVMTL 插件补丁 |

**一个输出目录只放一个组件。** 每份补丁均从同一干净基线生成。不同宿主修改的文件有重叠，不能把它们当成按编号连续安装的更新。不要用测试宿主替换通用宿主。源码包不含预编译安装载荷。

## R4 独立回归测试

感谢 Raijin451 提供 #93、#94、#95 的问题和示例。分别导出 a2x-float-struct、a2x-scanf、userapps 后，在各自的源码根目录运行对应命令。HOST 指向上面构建的通用宿主绝对路径。测试只使用临时文件。

```sh
# a2x-float-struct
python3 tests/native/float_struct_args/run.py "$HOST"
python3 tests/native/float_struct_args/test_stack_guard.py
# a2x-scanf
bash tools/check/check_scanf_float.sh "$HOST"
# userapps
python3 -m unittest tests.test_userapps_native
```

## 既有组件构建与测试

26 个入口都以 Beta 12 为基线。`finder-spotlight`、`archive`、`dock` 已合入栈布局修复，别重复叠加。单独复测旧版缓存时使用 `a2x-stack-cache`，导出后在源码目录运行 `python3 -m unittest tests.test_stack_layout_cache`。构建时给 `build-host.sh` 的首个参数传所选补丁名。独立测试构建不含本机系统宿主的权限配置。

单独导出 `nvmtl-history` 后，在 `source/nvidia` 分别执行以下测试。实卡对照和限制见 [CHANGES.md](CHANGES.md)。

```sh
cc -O2 -Iplugin tools/test_slots.c -o test_slots && ./test_slots
cc -O2 -Iplugin tools/test_history.c -o test_history && ./test_history
```

R5.1 图形合并版 `nvmtl-r41` 包含 Dock、日历、窗口采集、WebKit、资源历史和 QQ 相关改动。R5.2 的 `nvmtl-r52` 在该合并版上加入 Geekbench 7 条件缓冲区特化，并从 Beta 12 原始基线独立导出；不要重复叠加单项补丁。

## 继承 R2 的设置图标修复

R2 新增 [#92](https://github.com/nullmoth/liberator/pull/92) 对应的 `settings-metal`。Beta 12 的 NVMTL 规则强制 `iconservicesagent` 用 CPU 渲染，部分图标只剩底色。在 26B123、单张 RTX 3080（10de:2206）、匹配原版 NVMTL、NVK 和规则时，这份补丁允许它使用 Metal。应用该规则不清空全局图标缓存。

用下方的 `prepare.py` 导出 `settings-metal` 后，可在导出目录运行 `python3 -m unittest tests.test_settings_icons tests.test_legacy_nvidia_27`。这份补丁自带 32 项 2× 检查。`settings-icons` 和它都新增了 `tests/native/settings_icons.m`，请分开导出。检查 1×、2× 及「隐私与安全性」时，直接使用本包 `tools/` 中覆盖 136 项的版本。

预编译包见 [R5.2 完整安装版](https://github.com/GeekAudio/liberator/releases/tag/v0.12.0-system.5.2)。

## 系统设置的两项工具

`tools/` 中是两份补丁内的同版工具，可直接使用。链接检查只支持已装 A2X 的 26B123。请在发生故障的桌面账户中运行，无需管理员权限。

```sh
bash tools/system-settings.sh
```

工具默认只读。仅当它确认系统设置的注册记录已过期时，才可用 `bash tools/system-settings.sh --apply` 单独刷新该记录。未知状态会中止。之后从「关于本机」点「更多信息」，确认打开「通用 → 关于本机」。

图标工具需要支持 Intel 的 Clang 和 macOS SDK。它会检查设置侧栏、通用、隐私与安全性等页面的两种显示倍率。

```sh
clang -fobjc-arc -framework Foundation -framework CoreGraphics tools/settings_icons.m -o settings_icons
./settings_icons
```

`foreground=0` 表示检测不到前景。仅在出现零值时，可运行 `./settings_icons --refresh-blank` 向 IconServices 请求重绘，再以新进程执行 `./settings_icons`，在相应显示器重新打开系统设置核对。负值表示无法读取有效图像。此工具不删除缓存，也不改显卡驱动的允许列表。若重绘后仍失败，需要另查渲染链路。

## 校验并导出一份源码

要求 Python 3.9 或更高版本、Git 和包含指定基线的本地仓库。已有该提交可省去 clone。示例从本次发布标签追溯到 Beta 12 基线取得源码，再导出 Dock 的独立目录。

```sh
git clone --depth 9 --branch v0.12.0-system.5 https://github.com/GeekAudio/liberator.git liberator-src
python3 prepare.py liberator-src
python3 prepare.py liberator-src dock dock-src
```

第一次执行只在临时 Git 索引中逐份核对 SHA-256、正向应用后的 Git 树和反向还原后的基线树。第二次执行会新建 `dock-src`，已存在的目录会被拒绝。工具不更改输入仓库。完整提交及各补丁的目标树见 [manifest.json](manifest.json)。

如需手动审阅，切到 [Beta 12 原始提交](https://github.com/GeekAudio/liberator/commit/3c1fa1ea494ca7741d9ece97d4ffa7e58b7acce8) 的干净副本，在仓库根目录对选中的文件先运行 `git apply --check /path/to/dock.patch`，再运行 `git apply /path/to/dock.patch`。撤销前先运行 `git apply -R --check /path/to/dock.patch`。这只还原源码，不能撤销已部署组件。

## 离线构建与测试

目标机器需要支持 x86_64 的完整 LLVM 工具，包括 clang、llc，以及匹配的 macOS SDK 和链接器。必要时显式设置 `ARM2X86_LLVM`、`HOST_SDK` 和 `HOST_LD_DIR`，分别指向 LLVM 的 bin 目录、SDK 根目录和含 ld 的目录。运行 Swift 测试还需可用的 swiftc。请使用简短、可写的临时目录。

```sh
bash build-host.sh dock dock-src dock-test
bash dock-src/tests/native/test_dock.sh "$PWD/dock-test/a2xhost-mac"
```

构建脚本在临时副本中生成表，输出临时签名的测试宿主。可选参数 `NVMTL_DOCK_TRANSLATOR` 指向另外构建的转译器动态库时，Dock 测试还会检查 RenderBox。上面的命令不会构建或安装 NVMTL 驱动。

| 来源目录使用的补丁 | build-host.sh 第一个参数 | 验证入口 |
| --- | --- | --- |
| `finder-spotlight` | `finder-spotlight` | 在导出目录运行 `python3 tests/native/run_spotlight.py /path/to/a2xhost-mac` |
| `menubar` | `MenuBarAgent` 或 `ControlCenter` | `bash tests/native/menu_frame.sh` 单独构建两种测试宿主并校验 |
| `windowmanager` | `WindowManager` | `tests/native/swift_iterator.swift`、`swift_stack.c` 及 `window_drag_table.c` 文件头的构建说明 |

归档实用工具另用 `stock27/hosts/mkarchivehost.sh` 在本机暂存专用宿主。其他组件依各自源码和上游构建要求集成。请在隔离的测试环境中进行硬件验证。上述构建命令只输出离线测试文件。

## 来源与许可

本包由 GeekAudio 整理，补丁开发、测试和发布整理使用了 Codex。菜单栏采用已验证的 V29。窗口拖拽采用 PR #67 的单独差异。窗口采集采用第二版，WebKit GPU 仅取调度策略。两项设置工具与补丁中对应源码相同。未包含实机日志、截图、Apple 程序或私有配置。

保留 [Liberator 许可](licenses/Liberator-LICENSE)及[声明](licenses/Liberator-NOTICE.md)、[图形驱动许可](licenses/NVIDIA-LICENSE)及[声明](licenses/NVIDIA-NOTICE)、[转译器许可](licenses/Translator-LICENSE)。另附 [RTW89 许可](licenses/RTW89-LICENSE)、[第三方声明](licenses/RTW89-NOTICE.md)与 [NVIDIA 开源头文件许可](licenses/NVIDIA-open-gpu-kernel-modules-COPYING.txt)。各文件继续适用其标明的许可。

Required Notice: Copyright (c) 2026 NullMoth Systems (https://nullmothsystems.com)

## sharingd 历史回归

原版 Beta 12 已修复 Swift 异步栈回收问题。R5 仅保留 [#106](https://github.com/nullmoth/liberator/pull/106) 对应的 `sharingd-swift-regression` 源码测试。导出后在源码根目录执行 `python3 -m unittest tests.test_swift_door_stack_pop`。旧宿主的独立更新工具已从完整安装包移除。
