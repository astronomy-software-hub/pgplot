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
