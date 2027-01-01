# Station map updates

Apply these patches to a backup copy of `ctf1_station.lmd` in the directory containing the file. The original Station layout needs both patches in order. The version with separate solo and co-op timers only needs the second patch.

```sh
git apply /path/to/01-hiruns.patch
git apply /path/to/02-reset.patch
```

The first patch separates solo and co-op start and finish signals. The second requires the server DLL with `target_cleardrops`. It clears uncollected power cells on `q_reset` and limits the gravity sequence and third-cell ambush to once per run. A new `q_start` rearms both and resets the three-kill door counter.

To use the cleanup entity on another map, set its `targetname` to the reset signal and its `target` to the shared targetname of the `lmd_drop` or `lmd_dropcr` spawners. Only uncollected objects in that group are removed. Cleanup leaves the spawners intact and skips pickup and expiration actions.
