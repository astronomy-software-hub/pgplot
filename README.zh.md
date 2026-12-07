# PGPLOT（C11 重写版）

[English](README.md) | **中文**

PGPLOT 图形子程序库的 **纯 C11 重写**，API 与原版 [PGPLOT 5.2.2](https://astro.caltech.edu/~tjp/pgplot/)（源码基线：[pgplot-autotool](https://github.com/djerius/pgplot-autotool) 5.2.2-9）兼容：

- **C 接口**：110 个 `cpg*` 函数（`cpgplot.h`），签名与原版逐一致
- **Fortran 接口**：导出 gfortran ABI 符号（`pgline_`、`grclip_` 等），现有 Fortran 程序**不改一行代码**即可链接

不再需要 Fortran 编译器或 libgfortran 运行时。CMake 管理构建，Linux / macOS 原生支持。

## 状态

核心重写已完成并通过验证：

| 验证项 | 结果 |
|---|---|
| 原版 17 个 Fortran demo（pgdemo1~17）链接新库运行 | 全部通过 |
| 驱动调用逐操作码计数对比（`PGPLOT_DEBUG`） | 17/17 与原版一致 |
| PostScript / PNG 输出 golden 文件对比 | 逐字节一致（归一化日期行后） |
| 单元测试（字符串语义 / 字体数据 / 双库对照） | CTest 3/3 |

详见 [docs/DESIGN.md](docs/DESIGN.md)（架构与技术方案）与 [docs/devlog.md](docs/devlog.md)（开发日志）。

## 构建与安装

依赖：CMake ≥ 3.16、C11 编译器。可选：libpng（PNG 驱动）、SDL2（交互窗口）、X11（X11 驱动）、FreeType（PNG/SDL/XW 轮廓文字）。

Debian/Ubuntu 安装可选依赖：

```bash
sudo apt install libpng-dev libsdl2-dev libx11-dev libfreetype-dev
```

各项均可选——缺失时 CMake 自动关闭对应驱动。如需编译 Fortran 示例，另装 `gfortran`。

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
ctest --test-dir build          # 单元测试
cmake --install build --prefix /usr/local
```

安装内容：

```
include/pgplot/cpgplot.h       # C 接口头文件
include/pgplot/driver.h        # 驱动协议头（用于编写自定义驱动）
lib/libpgplot.so               # 全部符号：cpg* + pg*_ + gr*_ + 设备驱动
lib/libpgplot.a                # 静态库
lib/libcpgplot.so              # 兼容符号链接 → libpgplot.so
                               #   （旧构建脚本的 -lcpgplot 无需修改）
libexec/pgplot/grfont.dat      # Hershey 字体数据
libexec/pgplot/rgb.txt         # 颜色名数据库
lib/pkgconfig/{pgplot,cpgplot}.pc
```

CMake 选项（探测失败会自动关闭）：

| 选项 | 默认 | 说明 |
|---|---|---|
| `PGPLOT_BUILD_SHARED` / `PGPLOT_BUILD_STATIC` | ON | 动态/静态库 |
| `PGPLOT_FORTRAN_ABI` | ON | 导出 `pg*_`/`gr*_` Fortran ABI 符号 |
| `PGPLOT_WITH_SDL` | ON | `/SDL` 交互窗口驱动（Linux+macOS，需 SDL2）|
| `PGPLOT_WITH_PNG` | ON | `/PNG`、`/TPNG` 驱动（需 libpng）|
| `PGPLOT_WITH_X11` | ON | X11 驱动 `/XWINDOW`、`/XSERVE`（需 libX11）|

## 使用

### C

```c
#include <math.h>
#include <cpgplot.h>          /* 或 <pgplot/cpgplot.h>，取决于 -I 路径 */

int main(void)
{
    int id = cpgopen("/ps");              /* 打开设备；失败返回 ≤0 */
    if (id <= 0) return 1;

    cpgenv(0.0f, 10.0f, -1.0f, 1.0f, 0, 0);
    cpglab("x", "sin(x)", "示例");
    float x[100], y[100];
    for (int i = 0; i < 100; i++) {
        x[i] = 0.1f * i;
        y[i] = sinf(x[i]);
    }
    cpgline(100, x, y);
    cpgclos();
    return 0;
}
```

```bash
cc demo.c -o demo $(pkg-config --cflags --libs cpgplot) -lm
# 或：-I<prefix>/include/pgplot -lpgplot
```

完整 C API 参考、文字转义、Fortran ABI 与驱动接口见
[docs/api.md](docs/api.md)。

### Fortran（既有程序无需修改）

```fortran
      PROGRAM DEMO
      CALL PGOPEN('/ps')
      CALL PGENV(0.0, 10.0, -1.0, 1.0, 0, 0)
      CALL PGLAB('x', 'sin(x)', 'Example')
      CALL PGLINE(N, X, Y)
      CALL PGCLOS
      END
```

```bash
gfortran demo.f -o demo -L<prefix>/lib -lpgplot -lm
```

## 设备列表

| 设备 | 类型 | 说明 |
|---|---|---|
| `/NULL` | 无输出 | 测试/抑制输出（`PGPLOT_DEBUG` 可打印驱动调用计数）|
| `/PS` `/VPS` `/CPS` `/VCPS` | PostScript | 横/纵向 × 单色/彩色，默认 `pgplot.ps` |
| `/PNG` `/TPNG` | PNG | 调色板 PNG，默认 `pgplot.png`（`/TPNG` 透明背景）；多页自动编号 `_N` |
| `/PDF` | PDF | 原生矢量 PDF（PDF 1.4），默认 `pgplot.pdf`；多页输出合并为一个 PDF；本重写版新增 |
| `/PPM` `/VPPM` | PPM（P6）| 原始 RGB 位图，默认 `pgplot.ppm`；页码 `#` 或 `_N` 命名 |
| `/GIF` `/VGIF` | GIF87a | 自带 LZW，256 色调色板，默认 `pgplot.gif` |
| `/LATEX` | LaTeX | `\put`/`\line`/`\multiput` picture 环境，默认 `pgplot.tex` |
| `/CGM` `/CGMD` | CGM | 计算机图形元文件（索引/直接颜色），默认 `pgplot.cgm` |
| `/XWINDOW` `/XSERVE` | X11 窗口 | Xlib，设备名与原版兼容；单进程实现（无 pgxwin_server）；需 X11。`/XSERVE` 为同一窗口的别名 |
| `/SDL` | 交互窗口 | SDL2，Linux/macOS 同一份代码（macOS 无需 XQuartz）|

环境变量与原版一致（`PGPLOT_DEV`、`PGPLOT_FONT`、`PGPLOT_DIR`、`PGPLOT_RGB`、`PGPLOT_PS_WIDTH/HEIGHT`、`PGPLOT_PNG_WIDTH/HEIGHT` 等）；PDF 驱动新增 `PGPLOT_PDF_WIDTH/HEIGHT`；`PGOPEN('?')` 交互选择设备。`/PNG` 驱动默认输出现代化：1700×1360 @ 170 dpi（即原版 10×8 英寸版面、两倍像素；可用 `PGPLOT_PNG_WIDTH/HEIGHT` 覆盖，dpi 随宽度等比缩放，物理宽度恒为 10 英寸），并默认抗锯齿（`PGPLOT_PNG_AA` 设定超采样倍数，默认 2，`0`/`1` 关闭；输出为 RGB，`/TPNG` 为 RGBA；关闭后保持原调色板格式）。

## 字体与原生文字

默认使用 PGPLOT 内置的 Hershey 笔画字体，输出与原版一致。`pgscf`
（C 接口 `cpgscf`）提供四种字形：`1` normal（默认）、`2` roman、`3`
italic、`4` script；字符串内也可用 `\fn`、`\fr`、`\fi`、`\fs` 临时切换。
`examples/c/fonts.c` 可生成四种字体的示例。

如需 PDF / PostScript 中使用真正的矢量轮廓字体，设置：

```sh
export PGPLOT_NATIVE_TEXT=1
```

`/PDF` 与 `/PS`（各变体）会把每个可打印 ASCII 字符交给标准字体绘制，
文字长度、对齐与文字背景框都使用同一套度量：

| `pgscf` | 原生字体 |
|---|---|
| 1 normal | Helvetica |
| 2 roman | Times-Roman |
| 3 italic | Times-Italic |
| 4 script | Times-BoldItalic（标准 14 字体中没有手写体） |

原生文字默认在支持它的设备上启用——`/PDF`、`/PS`（全部变体，base-14 字体）
以及 `/PNG`、`/PPM`、`/SDL`、`/XW`（构建时链接 FreeType 后启用，否则回退笔
画）。`PGPLOT_NATIVE_TEXT=0`（或 `NO`）可显式改回 Hershey 笔画。栅格驱动通
过 `fc-match` 定位 DejaVu Sans 字体家族（与 matplotlib 默认一致：1 正体、
2 粗体、3 斜体、4 粗斜体；含静态路径后备），`PGPLOT_PNG_TTF` 可指定具体
TrueType 文件（一个文件服务四种字体）；驱动无法原生绘制的字符（希腊字母、
标记符号、PGPLOT 转义标记等）逐字回退到 Hershey 笔画。

## 目录结构

```
src/
├── pg/            # 141 个 pg*.c 公开 API（1:1 对应原版 pg*.f）
├── grpckg/        # 98 个 gr*.c 内部层（状态/裁剪/文本/图像引擎）
├── cpg/           # 110 个 cpg* C 绑定薄包装
├── drivers/       # null / ps / png / sdl + registry.c 驱动注册表
├── font/          # 字体加载 + pgpack 打包工具 + Hershey 源数据
├── sys/           # 系统层（日期/用户名/终端）
├── pgstate.c      # 全局状态（原 COMMON 块）
├── pgstr.c        # Fortran CHARACTER 语义辅助
└── pgsys.c        # GRGENV/GRWARN/GRGFIL 系统接口
include/pgplot/    # 公共头（cpgplot.h、driver.h）+ 内部头
tests/             # 单元测试 + 新库/原版双库对照测试
```

`grfont.dat` 在构建期由 `grfont.txt` 生成并编译进库。

## 参考

- 原版 PGPLOT：<https://astro.caltech.edu/~tjp/pgplot/>
- autotools 移植版（本项目的源码基线）：<https://github.com/djerius/pgplot-autotool>
- 另一个 C 重写实现（面向 OpenGL 的现代接口）：<https://github.com/danieljprice/giza/>

## 许可证

沿用 PGPLOT 原许可条款：免费用于非商业用途，保留 Tim Pearson 及贡献者版权声明。
