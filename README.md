# mini-buglab5

系统与存储组件，缺陷在运行时暴露。

```
make run
```

## btree2 有序节点（本次修复）

`include/btree2.h` / `src/btree2.c` 的有序节点改为容量运行时可配的升序数组：
满员且新键插入返回失败且不改动已有键，重复键幂等，计数始终与实际相符，
二分定位 + `memmove` 插入，-O2 下千键场景单次插入中位约 10ns（闸门 50ns）。

八道门验收（cap 4..1024 逐档全扫、键量 1..1000000 逐档/阶梯核对、
1000 键唯一可查、压测与负面对照）：

```
bash acceptance/run_acceptance.sh
```

详见 `acceptance/README.md`，实测记录在 `artifacts/acceptance/`。
