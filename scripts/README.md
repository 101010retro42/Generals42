# Scripts

How to build is described in [docs/BUILD](../docs/BUILD): the scripts here install and start what was
built. They can be started from any folder.

| Folder | What is in it |
|---|---|
| `build/linux/` | `deploy-linux-zh.sh`, `deploy-linux.sh`: copy Zero Hour or Generals with everything they need into the game folder. `run-linux-zh.sh`, `run-linux.sh`: start them. |
| `build/macos/` | The same for macOS, plus building. Not tried with the current version. |
| `build/lib/` | A part shared by the install scripts |
| `env/cache/` | `setup_ccache.sh`, `test_ccache.sh`: compiler cache |
| `qa/` | `parse_deep_crc.py` reads the files written when a network game loses sync, `sync/` runs a replay for comparing |
| `tests/` | `ffshader_golden.sh` checks the shader mapping |
| `tooling/clang-tidy/` | The project's own clang-tidy checks and the program that runs them |
| `tooling/cpp/maintenance/` | Programs for large mechanical changes to the source code |

`cpp/`, `clang-tidy-plugin/` and `run-clang-tidy.py` are the older places of what is now in `tooling/`.

The install scripts put the games into `$HOME/Generals42/GeneralsZH` and `$HOME/Generals42/Generals`.
Set `RUNTIME_DIR` to use another folder and `BUILD_DIR` for another build folder.
