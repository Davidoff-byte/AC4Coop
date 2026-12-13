# Movement SDK gate, first live run (2026-12-13)

- Build: `bin/v2/Release/AC4Coop.asi` sha256 `e8244b8b35b91c36029a716d01b4a5975c97e58c7f66b9d3c04845d0b1ded0fd`. The stamp
  says commit=4c32cf7 tree=dirty because it was built before the commit. Its content is commit 67254d0.
- Game: AC4BFSP.exe sha256 bc11ad79..., in a separate hardlinked copy at `D:\AC4-MOVESDK\game` with the template
  `v2/AC4Coop.ini`. Solo, no peer. The run was PID 27140, started by krys with the copy's launch bat, and closed at about
  15 s by a normal taskkill.
- Oracle written before the run: PASS is `[MoveSDK] gate ok (5 entries, 4 slots, 0 failed)`. Any `FAIL` row fails the run.
- Offline twin: `py tools\movesdk_sigs_check.py` gives VERDICT OK. Negative control: a mutated header fails exactly the
  2 mutated rows.

Verdict: **PASS** (gate only). No SDK call ran: nothing called NavReplica or PuppetNav in this run.

The init log, verbatim (log line numbers 226-235, then 407):
```
0.094  4328 I [MoveSDK] NavigateToPosition 01793650 len=40 at_va=1 hits=1 (unique) -> ok
0.125  4328 I [MoveSDK] NavStart           00A011D0 len=15 at_va=1 hits=1 (unique) -> ok
0.157  4328 I [MoveSDK] NavLocate          0179CDF0 len=37 at_va=1 hits=1 (unique) -> ok
0.188  4328 I [MoveSDK] SetSpeedRatio      01D51690 len=101 at_va=1 hits=1 (unique) -> ok
0.188  4328 I [MoveSDK] SetDirection       01CB91B0 len=8 at_va=1 hits=0 -> ok
0.188  4328 I [MoveSDK] CSrvNavigation[49] 026F4B70[49] = 01793650 -> ok
0.188  4328 I [MoveSDK] CSrvNavigation[45] 026F4B70[45] = 0179CDF0 -> ok
0.188  4328 I [MoveSDK] IHumanGround[1]    026E7DC0[1] = 01D51690 -> ok
0.188  4328 I [MoveSDK] IHumanGround[0]    026E7DC0[0] = 01CB91B0 -> ok
0.188  4328 I [MoveSDK] gate ok (5 entries, 4 slots, 0 failed)
0.188  4328 I [Init] done: 50 hook site(s), 0 refused
```

The gate took 0.094 s to 0.188 s on the init thread. The run logged 1 warning, from the EOS bridge, which is missing in this copy and does not matter here.
