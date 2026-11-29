# Changelog

## 0.4.1
- Fixed: Ctrl+Z did nothing after placing parts in the 3D view. Showing the error underlines re-highlighted lines, Qt reported that as a text change, which started a parse that cleared the undo history. Only a real change of the text starts a parse now. This also removes extra parse cycles that made typing in big files slower.

## 0.4.0 (NB Editor, formerly TruckViz)
- Renamed to **NB Editor**. Old settings are copied on the first start.
- Open mods (`.zip`) directly, edit several files in tabs, Save writes back into the zip; Project window.
- Appearance settings: opacity, thickness and colours of every beam type, node type and marker.
- Rebindable keyboard shortcuts; new defaults: 1-6 views, C orthographic, N/B/S/H/W/T/P tools, Ctrl+N/B/M display toggles.
- Wheels are drawn only with textures or meshes the game would draw, otherwise as nodes and beams; face and band materials separated by a space are read; both radii are drawn.
- Two-sided submesh without Z-fighting; dashboard layouts drawn into `RTTTexture1`.
- Groups can be hidden in the 3D view; `x`, `y`, `z` in comments use the axis colours.
- Linter: `engoption` with few values and `axles` rows with `w1(a b)` syntax.
- Search shows the number of matches and moves with Up/Down.
- Parsing and linting run in a worker thread; adaptive update delay for big files.
- Terminal: concise logs, repeated warnings once, Wayland text-input warning hidden, crash report.
- Node picks from the 3D view are handled after the mouse event, and editable combo boxes no longer use completion popups (possible cause of the crash when placing a wheel).
