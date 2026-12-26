# Progress report

> 中文：[Progress_Report.zh-TW.md](Progress_Report.zh-TW.md). Newest first.

## 2026-12-26: ComfyLive can shape finished music (the Curves tab)

**In short:** open a finished track, see its melody and its instruments, and change how loud, how fast and which notes. You hear
the change while you work, then export it. How to use it: [ComfyLive/README.md](../ComfyLive/README.md), "Curves".
The plan and its state: [Music_Curve_Editor_Plan.md](Music_Curve_Editor_Plan.md).

| Part | State | What it does |
|---|---|---|
| Whole-track curves | Built | Volume and speed drawn as curves; ready shapes (louder, fade, sudden stop, slow down); a big red marker to drag; compare with the original; export as game OGG, OGG, MP3 or WAV |
| New take | Built | Makes the song again with another seed and keeps the curves |
| A row for each instrument | Built | Own volume curve, mute, listen alone, half or double speed, choice of sound |
| Notes to drag | Built | ♪ in a row: change the tune, add or delete notes, move them to another instrument |
| Faster | Done | See below |
| Richer sound (Stable Audio 3 over the result) | Planned | |
| Song mode: voice, drums, bass and the rest apart | Planned | Needs a tool to split a song, with a clear licence |

**Faster** (`battle_village.ogg`, a hidden window as large as a 4K screen, Release build)

| Action | Before | Now |
|---|---|---|
| A changed note is heard | 2.1 s | 0.4 s (the first one 1.3 s) |
| An instrument's curve is dragged, each step | 26 ms | 6 ms |
| The marker moves over the notes | 11 ms | 0.2 ms |

**Limits**

- An AI recording cannot be taken apart. The instruments' rows are played again from the notes the computer hears, so they sound
  different from the recording, and some notes are wrong or missing (worst: dense boss music).
- There are no recorded sounds for choir, taiko or toms.
- The instruments need two things that are not in this repository: the Python environment `.venv-music` in the ComfyUI folder,
  and the free VSCO 2 Community Edition sounds (CC0). Without them the whole-track curves still work.

**Checked on Windows:** `--curve-test`, `--curve-parts-test` (two tracks), `--curve-speed` and `--song-test` pass, and the Visual Studio
Debug build works. After the speed-up, nobody has tried it by hand in a real window yet.

**Also changed**

- **Model list** (`_pipeline/tools/DownloadModels/models.json`): Hunyuan3D-2 removed; TRELLIS.2 makes better 3D models.
- **Build scripts:** `build.cmd` and `make_vs_solution.bat` try once more from the start when a Visual Studio update has removed the old compiler.
- **New libraries in `ComfyLive/third_party`:** miniaudio (public domain or MIT-0), signalsmith-stretch and signalsmith-linear, each with its licence.

**Next:** try the notes by hand, then choose between the richer sound and song mode.
