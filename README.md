# Hash Tool

一个便携的 Windows 哈希小工具：拖入文件自动计算，所有算法内置，配置文件与 exe 同目录。

## 构建

需要 Visual Studio 2019/2022 的 C++ 桌面开发工具（x64）。

```bat
build.bat
```

产物为 `build\HashTool.exe`，静态链接 CRT，只依赖系统 DLL。

## 使用

- 拖入文件到主窗口，或按 `Ctrl+O` 选择文件。
- 程序未运行时，把文件直接拖到 `HashTool.exe` 上也会启动并直接计算该文件。
- 如果上次关闭时窗口处于贴边状态，下次启动会直接显示贴边条，不弹主窗口；点击贴边条即可展开。
- 双击某行的哈希值可复制；行右侧按钮分别为重命名和复制。
- 重命名会把文件改为“当前算法哈希 + 原扩展名”，可在 footer 撤销（默认 5 秒，可在设置中调整）；撤销仅保留最近一次重命名。
- 按 `Esc` 取消正在进行的计算。
- 把窗口拖到屏幕左/右边缘会收起为竖向贴边条；点击贴边条或把文件拖到贴边条可恢复。
- 最小化按钮默认收进系统托盘；左键托盘图标恢复，右键菜单可退出。托盘图标不支持文件拖放。

## 设置页

- 外观：主题自动/深色/浅色。
- 行为：撤销时长、贴边条宽度/高度。
- 算法：逐个启用/禁用，至少保留一个。
- 所有改动立即写入 exe 同目录的 `hash_tool.ini`；“恢复本页默认”只重置本页设置。
- 高 DPI 或小屏下，内容区可用鼠标滚轮滚动。

## 命令行

```bat
HashTool.exe --cli <file>
```

输出每行 `标签<TAB>十六进制`，最后一行 `# bytes=N`；失败时输出 `# error=...` 并以 1 退出。命令行模式使用 `hash_tool.ini` 中的算法列表；列表为空会报 `no algorithms`。

## 配置

`hash_tool.ini` 主要键：

```ini
[ui]
topmost=1
width=420
buffer_kb=4096
theme=auto
accent=#5E9BD8
minimize_to_tray=1
fade=1
undo_seconds=5
sliver_w=8
sliver_h=80
edge=0
edge_side=right
; x=..., y=... 关闭时自动保存

[hash]
list=xxh,xxh3,md5,sha1
```

- `edge=1` 表示下次启动直接收起为贴边条；`edge_side` 为 `left` 或 `right`。程序在贴边/展开时即时更新这两个值，关闭时再保存位置。
- `list` 的顺序决定结果行顺序；设置页改动会保留已有顺序，新启用的算法追加到末尾。
- 支持：`xxh`（XXH64）、`xxh_64`（别名）、`xxh_32`、`xxh3`（XXH3-128）、`xxh3_128`（别名）、`xxh3_64`、`md5`、`sha1`、`sha256`、`sha384`、`sha512`、`sm3`。
- `buffer_kb` 默认 4096；对常见磁盘/CPU 组合实测最优，通常不需要改。

## 测试

```bat
python tests/compare_hashes.py
```

需要 Python 3.10+；`xxhash` 包可选，缺失时会跳过 XXH 用例。脚本会运行 system / 内置 / 禁用 SHA-NI 三种模式，并检查边界尺寸、`# bytes`、空算法列表、缺失文件和别名去重。

## 说明

- Windows 10 1607+，Per-Monitor V2 DPI。
- 哈希结果使用 Consolas；窄窗口下长哈希会省略显示，双击或复制按钮可取完整值。
- 不支持超长路径（>MAX_PATH）、UIA 屏幕阅读器和托盘文件拖放。
