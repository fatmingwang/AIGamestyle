#pragma once
#include <QStringList>

// The Curves tab without its window (README.md "Checks"):
//   --curve-test                                        the curves, the timing and the sound, on tones made here; no ComfyUI
//   --curve-render=track --out=x.ogg [--curves=c.json]  the track with its curves (the file's, else those drawn in the
//       window) written as the game's OGG, or by the name's ending as MP3 or WAV; exit 0 = written
//   --curve-melody=track                                the melody it hears, a line for each 0.05 s: the second and the note (0: none)
//   --curve-parts-test=track                            the instruments, for real: heard, played, louder, faster, exported (about 20 s)
//   --curve-speed=track                                 how long each action takes (CurveSpeed.h)
//   --curve-screenshot=window.png --track=file [--lang=en|zh_TW] [--switch-lang=zh_TW] [--size=1400x900] [--new-take] [--instruments] [--notes]
//       the window with that track open and some curves on it; nothing is saved. --new-take: then New take, with the
//       ComfyUI that is running (the track needs its settings .json beside it), and the picture is of the new song.
//       --instruments: with the instruments' rows, playing; --notes: and the second one's notes, large
namespace CurveChecks {

bool wanted(const QStringList& args);
int run(const QStringList& args);

}  // namespace CurveChecks
