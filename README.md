# mini-buglab5

系统与存储组件，缺陷在运行时暴露。

```
make run
```

心跳组件（`include/heartbeat.h` / `src/heartbeat.c`）误判修复的八道门验收：

```
bash acceptance/run_acceptance.sh
```

记录见 `artifacts/acceptance/record_*.txt`（四份记录全部 VERDICT: PASS），
根因与门映射见 `acceptance/README.md`。
