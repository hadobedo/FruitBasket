# Notes for coding agents

Several agents often work here at once, on the same PC as everything else. Please keep the load down.

- **Cap heavy jobs.** Video renders, training and big scans go through this, so they slow down instead of taking the whole PC:

  ```bash
  systemd-run --user --scope -q -p CPUQuota=300% -p MemoryMax=6G nice -n 19 <command>
  ```

  Without a cap, a render once kept every core at 100% for minutes and the PC rebooted in the middle of it.
- **Test what you changed first.** `PYTHONPATH=sdk/layout python3 tests/<name>_test.py` runs one test. Run the full `make test` once, before you commit.
- **One full test run or big build at a time**, counting other worktrees. Some tests check timing and fail on a busy PC. If one fails, look at `uptime` and run it again by itself before you change any code.
- **Don't wait with `sleep`.** Start long commands in the background and carry on, or end your turn until they finish.
- **Share the React Native toolchain.** Keep one `RNPS5` folder for every worktree. A new one builds Hermes again, which takes several minutes on all the cores you give it.
- **Big files go in `$TMPDIR` or `scratch/`**, not `/tmp`, which can be in RAM.
