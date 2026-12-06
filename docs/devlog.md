# 开发日志（Development Log）

> 每个任务结束更新一条；格式：日期、任务、产出、验证、提交。

## 2026-12-06 — P2 完成：状态层 + 查询/设置例程 + NULL 驱动

- **产出**：pgstate.h 状态结构体（4 个 COMMON 块的忠实映射，大写访问宏）；GRPCKG 层 36 例程、PGPLOT 层 34 例程、sys 层 4 例程；NULL 驱动完整移植
- **验证**：双库对照测试（tests/test_pg.c）——同一会话脚本分别链接新库与原版 Fortran 库，输出逐字节一致（归一化 3 类已知差异：设备数、原版缺字体警告）
- **提交**：b48b630..d8f1c99（docs/P1/P2×2 共 5 个提交，邮箱已统一为 zhangyazhou416@outlook.com）

## 2026-12-06 — P1 完成：CMake 骨架 + 字体子系统

- **产出**：CMake 工程（选项/探测/配置头/安装/pkg-config）；pgpack 打包工具（内嵌 C 数组 + 自描述 grfont.dat）；pgstr 字符串语义层；pgsys 系统层；pgfont 加载器；driver.h 驱动协议
- **验证**：字体数据与原版逐字一致（INDEX 全量、BUFFER 有效区）；CTest 单元测试
- **备注**：FORMAT 7(2X,2I4) 字段布局曾两次踩错（每组 10 列、两个紧邻 I4）

## 2026-12-06 — P0 完成：原版基线

- **产出**：/tmp/pgplot-ref 基线构建（libpgplot/libcpgplot/pgxwin_server/grfont.dat）；16 demo + cpgdemo × {ps,png} golden；导出符号表 371 项；生成的 cpgplot.c/h 与 grexec.f 规范文本
- **验证**：原版可复现构建；pgdemo5（光标交互）确认无头不可运行，列入 P6 人工验证
- **备注**：/tmp 会被系统清理，基线丢失后按本文档 P0 条目重建

## 2026-12-06 — P3 完成：变换与图元层

- **产出**：grpckg 层 22 例程（线引擎 grlin0-3、裁剪 grclip/grclpl、矢量 grvct0/grvect/grtxy0、填充 grfa/grpocl/grrec0/grrect、点 grdot0/grdot1、标记 grmker/grsyxd/grsymk【自 P4 提前，304×4 HERSH 映射表由脚本从 grsymk.f DATA 生成】）；pg 层 9 例程（pgline/pgmove/pgdraw/pgpt/pgpt1/pgpoly/pghtch/pgrect/pgeras）
- **验证**：test_pg.c 扩展绘图序列（折线越界裁剪、四类多边形填充、点/标记、矩形、擦除），PGPLOT_DEBUG=1 下逐操作码调用计数与原版一致（op12=168、op13=6、op16=18、op20=5、op24=2、op28=4）；双库输出逐字节一致
- **修复**：① 移植签名全面改为 Fortran ABI 引用传递（此前按值传递与原版静默不兼容，由对照测试发现）；② pgpap.f/pgpage.f 因截断读取漏尾部分别补回 4/3 行（教训：批量读取必须核对文件尾）；③ nuldriv 消息长度改用 strlen；④ run_pg_match.sh 加 GFORTRAN_UNBUFFERED_ALL=1（libgfortran 缓冲导致 ref 输出乱序的假差异）
- **文档**：仓库结构调整（fonts/ 并入 src/font/、驱动归 src/drivers/）；提交信息改英文 [add/fix/update] 格式；git 邮箱改为 zhangyazhou416@outlook.com（历史已重写）
- **提交**：本次 P3 提交 + 前序结构调整提交
