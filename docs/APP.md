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
| Loop | Ctrl+L |
| Export WAV | Ctrl+E |
| Code text bigger / smaller / normal | Ctrl+Plus / Ctrl+Minus / Ctrl+0, or Ctrl+wheel |

The piano roll shows the notes: it follows your typing, and the playing version during playback.
Wheel scrolls it, Ctrl+wheel zooms, and clicking a note jumps to the line that wrote it. It does not
edit notes yet. Click beside the notes to move to that beat: playback jumps there, or, when stopped,
Play starts there (Stop returns to the beginning).

While playing, the statement of the note being sung is highlighted in the code (until you change the
text). The last opened or saved song is reopened at start.

While a song plays, a version with errors or failed segments is reported and the last good one stays.
Click a message to go to its line. All commands are in the menus.

Code: `lvce::app::Session` (no Qt) turns source text into a clip; `gui/` holds the window, editor,
highlighter, piano roll, logo and theme (all colours are in `gui/theme.hpp`). Qt is used under the LGPL, linked
dynamically; only QtCore, QtGui and QtWidgets.

Not there yet: editing in the piano roll, other visual editors, projects, a playback cursor in the code.

## Errors and warnings

After Play or Apply changes, errors (coral) and warnings (sand) are listed below the editor and
underlined in the code; hover an underline to read the message. The underlines are replaced by the
next build.

## Pitch line

The thin line in the piano roll is the pitch the renderer asks for: the glides between touching
notes and any `@vibrato`. It does not include pitch movement that is in the voicebank's own
recordings or that a resampler adds.

## Completion

After `@`, or after two letters of a word, the editor lists annotation names, keywords and names
already used in the song. Enter or Tab accepts, Esc closes, Ctrl+Space opens the list.

## Panning

`@pan(-100..100)` places a track, part or note from left to right, for playback and WAV export.

## Copying messages

Click a message, or Ctrl/Shift-click several, and press Ctrl+C; right-click offers Copy and Copy all.

## One track at a time

View > Piano roll tracks shows one track or all of them. It changes only what is drawn, not what plays.

## Several voicebanks

Put the voicebank folders side by side (for example `Voicebanks\TETO`, `Voicebanks\Other`) and
choose one of them in Settings; it sings every track that does not say otherwise. `voice("Other");`
inside a track gives that track the voicebank in the folder of that name.

## Export to OpenUtau

File > Export to OpenUtau writes a `.ustx` file with the tracks, notes, lyrics (as kana), tempo,
glides, vibrato, velocity, volume, the flags g/B/H/P and track pan. In OpenUtau, pick the singer and
a matching Japanese phonemizer (VCV or CVVC for those banks) for each track. OpenUtau renders with
its own settings, so it will not sound exactly like LVCE.

## Dragging notes

Drag a note up or down to change its pitch, or drag its right end to change its length (in 16ths).
The code is edited, so Ctrl+Z undoes it, and later notes of the part move with a changed length.
Only a note written once with a literal pitch and length can be dragged; notes from loops,
functions and patterns are edited in the code.

## Note menu

Double-click a note to change its lyric. Right-click for: change lyric, split in two, add a note
after, delete but keep the gap (a rest), or delete and close the gap (the following notes of the part
start sooner). The same notes can be edited as
can be dragged.

Right-click empty space and choose Add note here to write a quarter note at that pitch and time
(snapped to 16ths). This works inside a rest that follows a note, where later notes stay put, and
after the last note of a part.

## Playing while rendering

On Play, a long song starts as soon as enough of it is rendered for rendering to stay ahead (judged
by its speed so far); the rest fills in while it plays. Playing from the middle (after clicking the
roll) and Apply changes during playback still wait for the whole song.

## Feedback while typing

A moment after you stop typing, errors are underlined and the first is shown in the status bar, and
the piano roll is redrawn (unless a song is playing). With Song > Apply automatically checked, a
change made during playback is rendered and applied by itself once the code has no errors.
