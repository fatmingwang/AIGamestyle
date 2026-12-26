# Music curve editor: plan

中文：[Music_Curve_Editor_Plan.zh-TW.md](Music_Curve_Editor_Plan.zh-TW.md). Written 2026-12-26. **Steps 2 to 4 are built: the Curves tab of ComfyLive, with a row for each instrument and its notes to drag.** The owner found the trial good enough (Q303). Next: step 5 (richer sound) or step 6 (song mode).

**The request:** show a track's main melody as a curve that can be dragged, to choose where the music is stressed and where it is slower and quieter. If possible, one chart for each instrument, each with its own speed and volume.

## 1. Answer: possible, with one limit

| Wish | Possible? | How |
|---|---|---|
| See the melody as a curve | Yes | A model listens to the track and writes its notes (§3) |
| Drag a curve for loud and quiet, fast and slow, on the whole track | Yes, with today's tracks | It changes the recording itself |
| One chart for each instrument | Yes, with mistakes to correct | The notes come sorted by instrument; some land in the wrong one |
| Volume, speed and melody of one instrument | Yes, if the notes are **played again** by recorded instruments | An AI track is one finished recording. Its instruments cannot be taken apart cleanly |

**The limit:** played again, the music has the same notes but not quite the same sound as the AI track. Step 1 tests this first, on our own tracks, before a window is built.

## 2. What it looks like

```
 boss_chapter   148 bpm  C minor     [Play] [Loop bars 5-8] [Before / After]        [Export]
 bars        1    2    3    4    5    6    7    8    9   10 ...
 SPEED     ---------------.            .--------------------      drag down = slower
                           `----------'
 ALL       ______/~~~~~~~~\____________/~~~~~~~~~~~~~~~~~~~~      drag up = louder
 ------------------------------------------------------------------------------------
 MELODY    .-'-._.-'-.      _.-'''-._          (thick = loud, thin = quiet)
 Choir     ____/~~~~\____________/~~~~~~~\___   [M] [S]  speed x1    sound: choir
 Cellos    ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~   [M] [S]  speed x1    sound: cello, short
 Drums     | | | | | | | | |  |  | | | | | |    [M] [S]  speed x2    sound: taiko
```

- **The melody curve:** left to right is time, up is a higher note, thickness is loudness. Drag a part up or down to make it louder, or its notes to change the tune.
- **One row for each instrument:** a volume curve, mute (M), listen alone (S), speed and sound.
- **Shapes to drop on a curve:** swell, fade, sudden stop, slow down before a hit.
- **Before / After** switches at the same place and the same loudness.

### Speed of one instrument

If one instrument really plays slower than the others, they soon play different bars and it sounds like a mistake. So:

- **The speed curve belongs to the whole track:** everybody slows down together.
- **An instrument has half, normal or double speed.** It stays on the beat. Double drums over a slow melody is a common way to make tension.
- **It may push or drag inside a bar,** and meets the others at the next bar.

## 3. How it works

**Part A, the whole track (today's recording).** Volume is a curve over the samples. Speed uses a stretching library that keeps the pitch. It sounds good from 0.75 to 1.5 times the speed.

**Part B, instrument by instrument (the notes).**

1. A model writes the notes of the track, sorted by instrument.
2. The user changes curves and notes.
3. Recorded instruments play the notes. Each instrument is its own clean sound, so any volume and speed is possible.
4. Optional: Stable Audio 3 gets the result and makes a close variation of it, for a richer sound. `make_music.py` already does this for a boss's second part. More change sounds richer but follows the curves less.

| Part | Choice | Licence | Checked 2026-12-26 |
|---|---|---|---|
| Recording to notes | [Dettato](https://github.com/kobimusic/dettato), 28 million parameters, small enough for the RTX 4070 | Code and model Apache 2.0 | Its authors' test: 59.2 points, MuScriptor 45.1. They say sorting notes by instrument is its weakest step, and that some training data of two of its four models has non-commercial terms |
| Notes to sound | [sfizz](https://github.com/sfztools/sfizz) with [VSCO 2 Community Edition](https://github.com/sgossner/VSCO-2-CE), an orchestra | BSD 2-Clause; CC0 | No choir or taiko confirmed in it: these may need another free library |
| Speed with the same pitch | [Signalsmith Stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch) (C++) | MIT | Best from 0.75 to 1.5 times |
| Playing | miniaudio, already in TOMS | Public domain or MIT-0 | ComfyLive's Windows player cannot change volume live |

**Looked at and not chosen**

| What | Why not |
|---|---|
| Splitting the recording ([Demucs](https://github.com/adefossez/demucs), [BS-RoFormer, SCNet](https://github.com/ZFTurbo/Music-Source-Separation-Training)) | They give drums, bass, voice and "other" (at most also guitar and piano). Strings, brass and flute all stay in "other". Demucs' author says the licence of its models is not clear |
| [ACE-Step 1.5 XL Base](https://huggingface.co/ACE-Step/acestep-v15-xl-base) (makes or takes out one instrument) | MIT, 10 GB, but its authors recommend 24 GB of video memory for this (we have 12), and our ComfyUI has no node for it. Look again later |
| [MuScriptor](https://huggingface.co/MuScriptor/muscriptor-large) | Its model is non-commercial |

## 4. Rules for the game

- **The loop stays a loop:** the start and the end of a volume or speed curve are tied together, and the number of bars does not change.
- **A boss's two halves share one speed curve,** because the game changes from one to the other at the same place in the music.
- **Export** uses the game's format and loudness (OGG, 32 kHz, -18 LUFS). The limit on high sound of `tools/audio/make_game_music.py` is not in it: the game's tracks already have it. A file is written only where the user chooses.
- **The model needs the 48 kHz takes** (`Build/art_out/audio/game_music/takes/`), not the game's 32 kHz files: its drum part skips anything under 40 kHz.
- **The original is never changed.** The curves are kept in ComfyLive's own folder, not beside the track: another file in the game's music folder would fail its audio check. A moved track still finds them.

## 5. The program

- **A tab of ComfyLive** (Q302), written as its own objects in `ComfyLive/src/`, so ComfyLive's main window does not grow. ComfyLive already starts ComfyUI, knows the music settings and makes the track: after a change of the curves, one button makes the richer sound or a new take. The trial's script is in `AIGamestyle/MusicCurve/trial/`.
- The notes model runs in Python in its own environment, like the speech server, so it cannot break ComfyUI's.
- English and Traditional Chinese.

## 6. Steps

| Step | What you get | Size | Go on when |
|---|---|---|---|
| **1 Trial** | No window: three of our tracks as notes and played again, on a page beside the originals | Small | You say the played version is good enough, and which instruments are wrong |
| **2 Whole track: built** | The Curves tab: melody to look at, volume and speed curves to drag, shapes, listen, export, New take | Medium | You have changed one battle track and like it |
| **3 Instruments: built** | A row for each instrument: volume, mute, half or double speed, choice of sound | Large | You can make the drums louder in one half only |
| **4 Melody: built** | Drag the notes; move a note to the right instrument; shapes to drop | Medium | You change a tune without help |
| **5 Richer sound** | Stable Audio 3 over the result, with a slider | Small | You prefer it to step 4's sound, or it is left out |
| **6 Song mode** | For songs with a singer: a row each for voice, drums, bass and the rest | Medium | You can make the singer louder without the drums |

Step 2 is useful even if the trial in step 1 fails: it needs only the recording. In that case steps 3 to 5 stop.

### Step 6, song mode

**A song already works in step 2,** as one whole: volume, speed, New take. Song mode adds the parts.

- **The recording is split,** not played again: the real singer stays. Each part gets its own volume curve, mute and listen alone. Speed stays one curve for the whole song.
- **It does not wait for Q303:** it needs no notes and no replayed instruments.
- **It cannot change** the words or the tune of the singer. New words mean a new take from ACE-Step.
- **First to settle: the splitter.** Demucs is the usual one, but its author says the licence of its models is not clear. Step 6 starts by finding one with a clear licence and testing it on three of our songs. Split parts always keep a little of each other.

**Later, only if you want it:** the game could play the instruments as separate tracks and add drums when a boss is nearly beaten.

### What step 2 is like

- **How to use it:** `AIGamestyle/ComfyLive/README.md`, "Curves".
- **Checked by program, not by ear:** the pitch stays, hits land within 1 ms of their new moment, the loop has no jump, and a new take kept its curves. How it sounds is for the owner to judge.
- **The melody line is a guess.** Compared with the trial's note reading, it is on a note that is really played in 79 % of battle_village, 61 % of battle_normal and 25 % of boss_chapter (a choir). It often picks another part than the top tune. The curves do not depend on it.

### What step 3 is like

- **The rows come by themselves,** about 10 seconds after a track is opened, and are kept. The first change plays them: a few seconds.
- **sfizz is not used:** `MusicCurve/instruments.py` plays the recordings itself, as in the trial.
- **The AI recording is a row too,** muted at first: louder drums can go under the original sound.
- **Speed of a row** is inside each bar, so it stays with the others' harmony.
- **Read from the game's own files** (32 kHz) some high drums are missed: 390 hits in battle_village against 634 from the 48 kHz version.
- **Still missing:** recordings of a choir, a taiko and tom drums.

### What step 4 is like

- **♪ in a row** opens its notes large: drag, make longer, add, delete, an octave up or down, move to another instrument.
- **You hear the note you drag** as a plain tone at once; the instrument plays the change after about half a second.
- **Only the instruments play changed notes.** The AI recording cannot change its tune.

### What the trial showed

Three tracks, read in about 2 s each and played again: `Build/art_out/audio/curve_trial/index.html`.

- **The notes are found, the names are wrong.** Our strings were called "electric guitar", the flute "synth lead". Choosing an instrument for a row must be easy, so it moves to step 3.
- **Tones and beat, compared with the AI track:** see the table. The choir and the deep drums of the boss track are read worst.
- **Missing sounds:** the orchestra library has no choir, taiko or tom drums. The trial uses horns and a tuned bass drum; steps 3 to 5 need free recordings of these.
- **Changing curves works:** the "curves changed" version has a swelling tune, a slower bar and louder drums in its second half.

| Track | Same tones as the AI track, 0 to 1 (by chance) | Beat: AI track | Beat: played again | Beat: made richer by AI |
|---|---|---|---|---|
| battle_village | 0.74 (0.61) | 0.58 | 0.35 | 0.45 |
| battle_normal | 0.75 (0.48) | 0.85 | 0.37 | 0.28 |
| boss_chapter | 0.59 (0.41) | 0.36 | 0.07 | 0.08 |

Made richer, the boss track also got uneven (jumps of 7.6 dB). Measured by `replay_trial.py`; only listening says whether it is good.

## 7. What can go wrong

| Risk | What we do |
|---|---|
| Notes land in the wrong instrument, most likely in thick orchestra and choir | Step 1 measures it on our tracks; step 4 lets you move them |
| Played again, it sounds like a cheap keyboard | Step 1 decides; better free sounds; step 5 |
| Choir with words cannot be played by notes | Keep the choir as "aah", or keep the AI track for that boss and use step 2 only |
| A licence problem when the game is sold | Dettato is only a tool here, but check its data terms again before a release |

## 8. Decisions

| Question | Default | Yours | Answer |
|---|---|---|---|
| **Q301 Start with the trial (step 1)?** It downloads Dettato and the free orchestra sounds | Nothing starts | Yes: it answers the biggest question before a window is built | **Yes** (2026-12-26) |
| **Q302 A program of its own, or a tab in ComfyLive?** | Its own | Its own: ComfyLive makes a song from words, this one shapes a finished track | Own app, or in ComfyLive if that makes adjusting and making again easier. It does, so: **in ComfyLive** |
| **Q303 If the played version sounds worse than the AI track?** | Only step 2 is built | Only step 2, and look again when a better model comes out | **Good enough** (2026-12-26): the instruments' rows are built |
| **Q304 Speed of one instrument:** free, or half / normal / double on the beat? | Half, normal, double | The same: free speed makes the instruments drift apart | **The same** |
