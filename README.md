# mini-buglab5

系统与存储组件，缺陷在运行时暴露。

```
make run
```

## timeout2 时间预算

`timeout2` 的扣减语义：`cost >= 0` 且不超过剩余时间才成功并累加，
否则整笔拒绝、状态不变。因此剩余时间不会被一次超额扣减推到负数，
上层不会再把它误判成“溢出/已超时”。

```bash
# 全量编译并运行所有组件测试（默认 MODE=asan）
make run

# 只跑 timeout2 的八道门（含负面对照），记录写到 artifacts/acceptance/
bash acceptance/run_acceptance.sh
```

验收说明与缺陷根因见 `acceptance/README.md`。
