# assetpatch — data-side improvements from the user's own archives

EA GPL'd the *source code*, not the *game data* — so this repo never ships (modified)
EA assets. Instead, `apply.py` reads the user's own `.big` archives and generates
**loose override files** into the game directory. The engine's file system prefers
loose files over archive contents, so every patch is:

- generated locally from data the user already owns,
- uninstallable (`./apply.py --uninstall`, or just delete the generated files),
- non-invasive (the `.big` archives are never touched).

```
./apply.py                  # install all patches into ~/Generals42/GeneralsZH
./apply.py --list           # dry run: report what would be generated
./apply.py --uninstall      # remove everything this tool generated
./apply.py --gamedir DIR    # other game directory
```

### Base Generals

The same patches work on the base game — it authors cameos the same way. The default `--gamedir`
is Zero Hour, so name the base game explicitly:

```
./apply.py --gamedir ~/Generals42/Generals
```

Measured 14/08/2026: 101 button cameos repointed (Zero Hour has more units, hence more there).

You rarely need to run this by hand: the deploy scripts call `apply.py` themselves, for both games.
Nothing generated is committed — the overlay is EA-derived, and it is install-specific anyway, since
it is built by scanning whichever archives are actually present. One machine's copy would be wrong
for anyone else.

### Where the generated files go

Into `<gamedir>/Data/INI/MappedImages/`, never into your original game installation. If `Data` is a
symlink to that installation, the deploy scripts first mirror it: `Data` becomes a real directory of
symlinks back to the original, except `Data/INI` — the only part we write — which is a real copy.
That is around 24KB, against 300MB for the movies we never touch. See
`scripts/build/lib/localize-data.sh`.

## Patches

### cameo-hd
Retail authored every unit/building with TWO cameo images: a 60x48 `ButtonImage`
(build/command buttons — sized for 800x600 screens) and a 120x96 `SelectPortrait`
(`<name>_L`). At native resolutions the buttons render large and the 60x48 art is
visibly blurry — except the USA Ranger, whose button EA (probably accidentally)
mapped to its 120x96 portrait region, making it the one crisp button on the panel.

This patch does the Ranger trick for everyone: a generated MappedImages INI
(`zz_generals42_cameohd.ini`) redefines every 60x48 cameo that has a 120x96 `_L`
twin (150 of them) to point at the larger region. MappedImage draws are UV-
normalized, so no other data changes are needed.

## Committed copy (game-dir overlay)

The generated file is also committed at its real game-dir path,
`GeneralsZH/Data/INI/MappedImages/TextureSize_512/zz_generals42_cameohd.ini`,
alongside the repo's other `GeneralsZH/Data/` overlay files. The deploy
scripts (`scripts/build/*/deploy-*-zh.sh`) install this overlay into the
runtime dir automatically — no manual copy needed. Caveat: its
atlas coordinates were generated against a specific install (English Zero
Hour 1.04); other localizations or community patches may lay atlases out
differently — if icons look mis-cropped, rerun `apply.py` so the coordinates
come from YOUR archives.

## How overrides load (and the load-order gotcha)

`INI::loadDirectory` loads all `*.ini` of a directory across BOTH file systems in
sorted order with `INI_LOAD_OVERWRITE` — the last definition of a name wins, which
is why generated files carry a `zz_` prefix. This matches retail Windows modding
behaviour, but only since the GeneralsX fix in `INI.cpp`: the local file system
lists paths with `/` while archives list `\`, and `'/' < '\\'` made every loose
file sort (and load) BEFORE every archive file on Linux, so archive data silently
won. `loadDirectory` now sorts on a separator/case-normalized key and dedupes
loose/archive copies of the same file.

Verified live (menu capture harness): a `zz_` override of `MainMenuRuler` visibly
repaints the menu; removing it restores a pixel-identical menu.

## Patch: stance badges (`stance/`)

`gen_stance_icons.py` packs the six glyph PNGs in `stance/src/` into the stance-badge atlas
shipped at `GeneralsZH/Art/Textures/gx_stance.tga` (mapped by
`Data/INI/MappedImages/HandCreated/zz_generals42_stance.ini`). The glyphs are original artwork
created for this project (licensed with the repository); regenerating the atlas from `src/`
reproduces the committed file byte for byte.
