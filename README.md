# NB Editor

**NB Editor** is a source editor with a live 3D preview for [Rigs of Rods](https://rigsofrods.org) vehicles. You edit the text of a `.truck`, `.car`, `.boat`, `.airplane`, `.train`, `.trailer`, `.load` or `.fixed` file, and the node/beam structure, wheels, cab surface and the vehicle's meshes follow in 3D. You can also click and drag in the 3D view to add and move parts, and the program writes the matching rows into the file.

It is written in C++20 with Qt 6 and OpenGL. The Rigs of Rods knowledge (all file sections, the linter, node weights, break analysis, calculators) is plain C++ without Qt and is covered by unit tests.

> Status: hobby project, developed together with the Rigs of Rods modding community's file format documentation. The linter and the mass calculation follow Rigs of Rods as closely as possible but are **not** a copy of the game's code; if the game disagrees with the editor, the game is right.

## Features

### Editing the file
- **Source editor** with line numbers, problem markers, full syntax highlighting of every section (colours follow the column type: node references, numbers, option letters, materials, files ...) and wavy underlines for errors.
- **Hints everywhere**: the hint bar shows the columns of the current row with the active column highlighted, hover shows the meaning, default and recommended range of a value. The letters `x`, `y`, `z` in comments and hints use the colours of the axes in the 3D view.
- **Insert any section** with a commented signature and an example row (120 sections are known, including the ones that are hard to find in the documentation).
- **Quick GUID**: type `guid` and press Enter, press `Ctrl+Shift+G`, or use the `New GUID` button.
- **Search** (`Ctrl+F`) shows `3 / 15` and moves between matches with Enter, Shift+Enter or the Up/Down arrows (`F3` also works in the editor).
- Big files stay responsive: parsing and linting run in a worker thread and the delay before the 3D view updates adapts to the size of the file.
- Original text, comments, line endings (LF/CRLF) and the file encoding (UTF-8 or Latin-1) are kept when saving.

### Rigs of Rods linter
- Errors, warnings and hints like the game's rig parser: wrong number of values, values that are not numbers, unknown option letters, unknown or duplicate nodes, nodes out of order, zero-length beams, misspelled section names (with a suggestion), text after `end`, engine and gearbox checks ...
- Knows the unusual syntaxes that work in the game, for example `engoption` rows with only some values and `axles` rows like `w1(86 87), w2(91 92), d(v)`.
- Node references follow the game rules: a number is the position of the node in the file, anything else is a name.

### Parts palette (build in 3D)
- Choose a section in the **Parts** window, adjust its values (every field has hints and recommendations), then click in the 3D view: empty space places nodes (grid snapping, work plane, optional mirroring to the other side), clicks on nodes build beams, shocks, hydros, wheels, triangles, props and more.
- The **engine wizard** edits power, gear ratios (with a calculator from speeds), `engoption` and the engine sound.
- Everything that is inserted is one undo step.

### 3D view
- Nodes, beams (each beam type separately), invisible beams, node IDs, node **weights**, mesh names, attachment frames, hooks/ties/ropables, slide rails.
- **Wheels** are drawn the way the game would: with the wheel meshes, or the face/band textures of `wheels`/`wheels2` (from the vehicle, its material scripts, or the textures of the game), otherwise only as wheel nodes and beams.
- **Submesh** (`cab` triangles with `texcoords`) with the texture atlas, `backmesh`, alpha textures, and a two-sided mode that avoids Z-fighting between the front and back faces.
- Imported models of `props`, `flexbodies`, `meshwheels` and others (Ogre `.mesh` and common formats), with per-model visibility and opacity.
- **Dashboards**: the layout named by `texturedashboard` is drawn in its resting state into the dashboard texture (`RTTTexture1`), so dashboard meshes show their gauges.
- Perspective and orthographic cameras, standard views, extra camera windows that can be moved, docked and closed.
- Select with click, box select, double click on a node (selects the node together with the beams and nodes attached to it), `Ctrl` + double click adds to the selection. Move or rotate selected nodes with the arrows or numeric fields.

### Appearance
- **Settings → Appearance**: opacity and thickness of beams, size and opacity of nodes, and the colour (with alpha) of every beam type, every node type (normal, selected, loaded, hook, exhaust, no ground contact, buoyancy, terrain) and every node marker. Changes apply live and are remembered.

### Groups
- Select nodes and beams, make a **group**, give it a name and a colour. Untick a group to hide its nodes and beams in the 3D view; `Hide others` isolates one group.
- Groups are stored in the vehicle file as comments (`;@group "name" #rrggbb n=1,2,5..9 b=1:2 t=1:2:3`) that the game ignores and NB Editor reads back.

### Analysis
- **Weights**: the mass of every node, calculated like the game does (dry mass, cargo, `load_weight`, `minimass`, wheels).
- **Breaks**: which beams can break, which nodes can be torn off, how much force holds a node, highlighted in the 3D view.
- **Calculators**: suspension (spring, damping, frequency), beam material to stiffness and strength, break force for a load, speed in a gear, gear ratio for a speed, hydro stroke.

### Mods (.zip) and tabs
- Open a **mod archive** directly (`File → Open`, or `nb-editor mod.zip`). The textures and meshes inside are unpacked once into the cache so the 3D view can use them; the **Project** window lists the files of the mod.
- Edit several files in **tabs**: vehicle files (`.truck`, `.car` ...) are shown in 3D when their tab is active, other text files (`.material`, `.layout`, `.skin`, ...) open as plain text.
- **Save** writes the changed files back into the zip (the first version of the archive is kept as `mod.zip.bak`). `Save all` saves every changed tab.

### Keyboard
Every shortcut can be changed in **Settings → Keyboard shortcuts**. Defaults:

| Key | Action |
| --- | --- |
| `1` `2` `3` `4` `5` `6` | right, left, front, back, top, bottom view (3D view focused) |
| `0` | default perspective view |
| `C` | orthographic / perspective |
| `R` / `F` | fit the vehicle / centre on the selection |
| `N` `B` `S` `H` `W` `T` `P` | place nodes, beams, shocks, hydros, wheels, triangles, props (3D view focused) |
| `Esc` | stop the active tool |
| `Ctrl+N` | node IDs → IDs and weights → off |
| `Ctrl+B` / `Ctrl+M` | show beams / show nodes |
| `Ctrl+I` | invisible beams |
| `Ctrl+Shift+W`, `Ctrl+Shift+B`, `Ctrl+Shift+M`, `Ctrl+Shift+L`, `Ctrl+Shift+A` | wheels, cab, submesh, models, attachments |
| `Ctrl+O`, `Ctrl+S`, `Ctrl+Shift+S`, `Ctrl+Alt+S`, `Ctrl+W` | open, save, save as, save all, close tab |
| `Ctrl+Tab`, `Ctrl+Shift+Tab` | next / previous tab |
| `Ctrl+F`, `F3` | find, find next |
| `F1` `F2` `F4` `F5` | Source, Parts, Analysis, Groups windows |
| `Ctrl+Z`, `Ctrl+Shift+Z` | undo, redo |

Vehicles in Rigs of Rods face `-X` and their left side is `+Z`; the standard views use that.

### Terminal output
NB Editor prints short status lines (file opened, mod unpacked, saved, slow updates, dashboard drawn) and each warning once. Set `NB_EDITOR_VERBOSE=1` for per-mesh and per-texture details. If the program ever crashes, the last log lines and a stack trace are printed and written to `~/.cache/nb-editor/crash.log`.

## Build

Dependencies: a C++20 compiler, CMake 3.21+, Qt 6.4+ (Widgets, OpenGL, OpenGLWidgets, Concurrent), Assimp and zlib.

Arch Linux:

```bash
sudo pacman -S --needed base-devel cmake qt6-base qt6-imageformats assimp zlib
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
./build/nb-editor path/to/vehicle.truck     # or a mod: ./build/nb-editor path/to/mod.zip
```

Debian/Ubuntu: `sudo apt install build-essential cmake qt6-base-dev libqt6opengl6-dev libassimp-dev zlib1g-dev`.

`make`, `make test` and `make run ARGS="file.truck"` wrap the same commands.

## Project layout

| Folder | Content |
| --- | --- |
| `src/ror` | Rigs of Rods knowledge without Qt: section schema, linter, scanner, row insertion, groups, calculators |
| `src/core` | vehicle model and parser for the 3D view, zip archives |
| `src/view` | OpenGL viewport, asset loading (meshes, materials, textures), dashboard renderer |
| `src/app` | main window, editor, parts palette, analysis, groups, dialogs |
| `src/editor` | undo commands |
| `resources/gametextures` | the standard wheel textures of the game, compiled into the program |
| `tests` | unit tests (`ror`, `zip`, parser, loaders) |

## Notes

- The standard wheel textures (`tracks/wheelface`, `tracks/wheelband1`, `tracks/daffwheelface`, ...) are built into the program (`resources/gametextures`); they are Rigs of Rods game assets and stay under their original licenses.
- To use more of the game's own textures and material scripts, add the Rigs of Rods content folder under **View → Manage meshes → search paths**; materials and textures are looked up there too.
- Rigs of Rods is a trademark of its authors; NB Editor is an independent tool.
- The source code of NB Editor is MIT licensed, see `LICENSE`.

## Licensing

NB Editor source code is licensed under the MIT License.
See [LICENSE](LICENSE).

### Third-party assets

The files in `resources/gametextures/` are original
Rigs of Rods game textures, redistributed without modification.

Source:
https://github.com/RigsOfRods/rigs-of-rods/tree/master/resources/textures

These assets are excluded from the MIT License and remain
under their original license (GPL-3.0-or-later).

All other assets loaded from external Rigs of Rods content
packages retain their respective licenses.

NB Editor is an independent project and is not affiliated
with or endorsed by the Rigs of Rods developers.
