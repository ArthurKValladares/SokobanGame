# The demo

A build to give to people: a list of levels in groups, without the overworld, the
campaigns and the Maker. After each level the player can rate it and write about it, and
**Share Opinions** in its menu saves all of that as one file to send back.

## Choosing the levels

In a developer build, open the **Demo** tab (or **Session > Demo Levels...**). It lists every
level in the Maker, the game's own ones with their puzzle number. Add levels to groups, give
them the name that players will see, put them in order and press **Save**. That writes
`demo/demo.json`. Names in the Maker stay as they are.

The demo has the levels as the Maker has them on this computer when it is built.

## Making it

Press **Build demo** in the tab, or run:

```powershell
powershell -ExecutionPolicy Bypass -File tools\build_demo.ps1
```

The ZIP is `out/demo-package/Sokoban 3D Demo <date>.zip`. The first build compiles the
whole game and compresses its textures, later ones only what changed. The program is not
signed, so Windows warns about it the first time; the ZIP's `Read me.txt` says what to do. It
needs 64-bit Windows and a graphics driver with Vulkan 1.3, and installs nothing.

On its first launch the demo picks graphics that suit the computer and limits itself to 60
frames a second, and on a laptop to 30 while nothing is pressed, as the full game does. If someone's fans are still loud, have them choose a
lower **Graphics quality** under Options > Graphics, where weather, shadows and fog can also be turned
off one by one.

## Checking it

After a demo is built, play the recorded solution of each of its levels in it:

```powershell
python tools/check_demo.py
```

It unpacks the newest ZIP into a new folder, plays every level in the packaged game and ends
with exit code 1 if one cannot be solved or does not load. That takes about half a minute
for 56 levels. A level without a recorded solution is named: give it one with
`sokoban_level_tool record`, as [level-tools.md](level-tools.md) explains. See
[Checking many solutions](level-tools.md#checking-many-solutions) for what it does.

## The shared file

`sokoban-demo-opinions.json`:

| Field | |
| --- | --- |
| `demo`, `build`, `shared` | The title, the day the demo was made and when the player shared |
| `levelsInDemo`, `levelsSolved` | How far the player came |
| `opinions` | One entry for each level with a rating or a text, in the order of the list |

An opinion has `group`, `level` (its name in the demo), `originalName` and `puzzle` (its
name and ID in the Maker), `number`, `howGood` and `howDifficult` (1 to 5, or null), `opinion`,
`solved`, `bestMoves` and `bestSeconds`. Nothing in it says who the player is.

## How it works

- A package is a demo when its campaign has `demo.json`. `sokoban_level_tool demo LIST FOLDER`
  writes that campaign: each level as a puzzle with the number the list gives it, and
  an overworld that nobody sees, because a campaign has to have one.
- Numbers begin at 1001 and are never given twice, so what players solved and said stays with a level
  when the list is rearranged and they get a newer demo.
- The `demo` preset is a shipping build with `SOKOBAN_DEMO_BUILD`. It stages with
  `--play-only`, which leaves out the source images of compressed textures and the Maker's
  thumbnails.
- `DemoMode` holds the list, the opinions and the menu, `ApplicationDemo.cpp` is what the
  application does differently, and `ui/DemoScreen` draws both pages.
- Saves are apart from the game's, in `%APPDATA%\Sokoban3D\Sokoban3D Demo`. Opinions are in
  `opinions.json` there, written whenever one changes. A file that cannot be read is
  set aside, not deleted.
