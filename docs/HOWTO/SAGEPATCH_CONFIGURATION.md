# SagePatch

SagePatch adds a few hotkeys to Zero Hour on Linux:

| Key | What it does |
|---|---|
| `F11` | Saves a screenshot to `~/Pictures/Generals42/` (needs ImageMagick or `gnome-screenshot`) |
| `Scroll Lock` | Keeps the mouse inside the game window, or lets it out again |
| `Ctrl` + `Page Up` / `Page Down` | Brighter / darker (X11 only, not on Wayland) |
| `Ctrl` + `Alt` + `1` | Moves the window to the center of the screen |
| `Ctrl` + `Alt` + `2` … `5` | Moves the window to the top left, top right, bottom left or bottom right corner |

The hotkeys work only when the game is started with the `run.sh` in the game folder:

```bash
~/Generals42/GeneralsZH/run.sh
```

To start without them:

```bash
SAGE_PATCH_DISABLED=1 ~/Generals42/GeneralsZH/run.sh
```

## Camera height, scroll speed, draw distance

These are set in the game: *Options* → *Camera Settings*. The game also creates a file named
`SagePatch.ini` next to your saves, but the camera heights and the scroll speed in it are not used;
the page in the game decides.
