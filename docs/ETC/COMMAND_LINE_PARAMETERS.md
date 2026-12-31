# Command Line Parameters

The common ones, for `Generals42` (Generals) and `Generals42ZH` (Zero Hour). The start scripts pass
them on: `scripts/build/linux/run-linux-zh.sh -win`.

| Parameter | What it does |
|---|---|
| `-win` / `-fullscreen` | Window or full screen (the default). The game always uses the resolution of your screen. |
| `-noshellmap` | No animated battle behind the main menu |
| `-quickstart` | Skips the videos and the battle behind the menu |
| `-mod <path>` | Loads a mod from a folder or a `.big` file |
| `-replay <file>` | Plays a replay. It has to be recorded with the same build of the game. |
| `-headless -replay <files>` | Runs replays without a picture and checks them, for example `subfolder/*.rep` |
| `-jobs <count>` | With `-headless`: how many replays run at the same time |

## Debug builds

`-logToCon` prints the engine's debug log. It exists only in builds configured with
`-DRTS_BUILD_OPTION_DEBUG=ON`:

```bash
cd ~/Generals42/GeneralsZH
./run.sh -win -logToCon 2>&1 | tee manual_run.log
```

All parameters are listed in `Core/GameEngine/Source/Common/CommandLine.cpp`.
