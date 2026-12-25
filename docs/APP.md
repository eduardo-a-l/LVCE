# Desktop application (`lvce`)

Built when Qt 6 (Widgets) is found; turn off with `-DLVCE_BUILD_GUI=OFF`. On MSYS2:
`pacman -S mingw-w64-ucrt-x86_64-qt6-base`. The program is `<build>/gui/lvce` and needs the Qt and
PortAudio DLLs on `PATH` (MSYS2 `ucrt64/bin`). `lvce song.lvce` opens a file.

First use: Settings menu, choose the voicebank folder and the resampler (without one, a sine tone is
used). The folder for temporary files holds the render cache and staged samples; by default it is in
the system temp folder.

| Action | Key |
|---|---|
| Play (renders what is in the editor) | F5 |
| Stop | F6 |
| Apply changes while playing | Ctrl+Return |
| Save (also applies while playing) | Ctrl+S |

While a song plays, a version with errors or failed segments is reported and the last good one stays.
Click a message to go to its line. Looping is the Loop button.

Code: `lvce::app::Session` (no Qt) turns source text into a clip; `gui/` holds the window, editor,
highlighter and theme (all colours are in `gui/theme.hpp`). Qt is used under the LGPL, linked
dynamically; only QtCore, QtGui and QtWidgets.

Not there yet: piano roll and other visual editors, projects, a playback cursor in the code.
