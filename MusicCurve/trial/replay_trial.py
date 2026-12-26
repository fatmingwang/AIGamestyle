#!/usr/bin/env python3
"""replay_trial.py -- step 1 of Doc/Music_Curve_Editor_Plan.md: can a finished AI track be played again from its notes?

    <ComfyUI>/.venv-music/Scripts/python replay_trial.py [--polish]

Reads Build/art_out/audio/curve_trial/<track>.wav and notes/<track>.mid (made by dettato) of TOMS, plays the notes with the VSCO 2
Community Edition orchestra (CC0; D:/Work/AI/sounds) and writes, with a page to listen:
  <track>_replay.ogg    the notes as they were heard
  <track>_edited.ogg    the same with curves: the melody swells, a slower bar before the middle, louder drums after it
  <track>_polish.ogg    --polish: the replay made richer by Stable Audio 3 in the running ComfyUI
A trial: plain and slow on purpose. The editor will play with sfizz.
"""
import argparse
import re
import subprocess
import sys
from pathlib import Path

import numpy as np
import pretty_midi
import soundfile
import soxr

TOMS = Path(__file__).resolve().parents[3]
SOUNDS = Path('D:/Work/AI/sounds/VSCO-2-CE/VSCO-2-CE-SFZ')
OUT = TOMS / 'Build' / 'art_out' / 'audio' / 'curve_trial'
FFMPEG = TOMS / 'tools' / 'ffmpeg' / 'ffmpeg.exe'
RATE = 48000

# Each row the model found (in its order) -> (what it is called here, short notes, long notes, dB). The model's own names are often wrong.
ROWS = {
    'battle_village': [('Low strings', 'CelloEnsSpic', 'CelloEnsSusVib', 0), ('Flute melody', 'FluteStac', 'FluteSusVib', -2), ('Violas', 'ViolaEnsSpic', 'ViolaEnsSusVib', -3), ('Basses', 'ContrabassSpic', 'ContrabassSusVB', 0)],
    'battle_normal': [('Cellos', 'CelloEnsSpic', 'CelloEnsSusVib', 0), ('Horns, violas', 'FHornStac', 'FHornSus', -4), ('Basses', 'ContrabassSpic', 'ContrabassSusVB', 1)],
    'boss_chapter': [('Cellos', 'CelloEnsSpic', 'CelloEnsSusVib', 0), ('Violins', 'ViolinEnsSpic', 'ViolinEnsSusVib', -3), ('Low brass', 'TromboneStac', 'TromboneSus', -4), ('Choir (no choir here: horns)', 'FHornStac', 'FHornSus', -3)],
}
MELODY = {'battle_village': 1, 'battle_normal': 1, 'boss_chapter': 3}   # which row is the tune
BPM = {'battle_village': 140, 'battle_normal': 150, 'boss_chapter': 148}
DRUM_DB = {36: 2, 35: 2, 38: -2, 40: -2, 37: -6}   # the others: -12
DRUM_HIGHER = {38: 5, 40: 7, 41: 3, 43: 4, 45: 6, 47: 8}   # no taiko or tom in the library: its bass drum, so many semitones higher


class Instrument:
    """One .sfz: which recording plays for a key and a strength."""
    kept = {}

    def __init__(self, name):
        text = re.sub(r'//.*', '', (SOUNDS / f'{name}.sfz').read_text(encoding='latin-1'))
        self.regions, folder, scopes = [], '', {'global': {}, 'group': {}}
        for head, body in re.findall(r'<(\w+)>([^<]*)', text):
            values = {k: v.strip() for k, v in re.findall(r'(\w+)=(.*?)(?=\s+\w+=|\s*$)', body, re.M)}
            if head == 'control':
                folder = values.get('default_path', folder)
            elif head == 'region':
                self.regions.append({**scopes['global'], **scopes['group'], **values, 'sample': (folder + values['sample']).replace('\\', '/')})
            else:
                scopes[head] = values
                if head == 'global':
                    scopes['group'] = {}
        self.turn = 0

    def pick(self, key, strength):
        near = min(abs(self.middle(r, key)) for r in self.regions)
        fits = [r for r in self.regions if abs(self.middle(r, key)) == near]
        loud = [r for r in fits if int(r.get('lovel', 0)) <= strength <= int(r.get('hivel', 127))] or fits
        self.turn += 1
        return loud[self.turn % len(loud)]   # the same note twice: another recording of it

    @staticmethod
    def middle(r, key):
        low, high = int(r['lokey']), int(r['hikey'])
        return 0 if low <= key <= high else (low - key if key < low else key - high)

    def sound(self, key, strength, seconds, higher=0):
        r = self.pick(key, strength)
        path = SOUNDS / r['sample']
        if path not in self.kept:
            data, rate = soundfile.read(path, always_2d=True, dtype='float32')
            data = data[:, :2] if data.shape[1] > 1 else np.repeat(data, 2, 1)
            begin = int(np.argmax(np.abs(data).max(1) > 0.02 * np.abs(data).max()))   # (some start with a little silence: late notes)
            self.kept[path] = soxr.resample(data[begin:], rate, RATE)
        data = self.kept[path]
        step = 2 ** ((key + higher - int(r['pitch_keycenter'])) / 12)
        want = min(int((seconds + 0.35) * RATE), int(len(data) / step) - 2)
        at = np.arange(max(want, 1)) * step
        out = np.stack([np.interp(at, np.arange(len(data)), data[:, c]) for c in (0, 1)], 1)
        fade = min(len(out), int(0.33 * RATE))
        out[-fade:] *= np.linspace(1, 0, fade)[:, None] ** 2
        return out * 10 ** (float(r.get('volume', 0)) / 20)


def even(sounds):
    """The library's instruments are not equally loud: each row is brought to one level first."""
    level = np.sqrt((sounds ** 2).mean()) + 1e-9
    return sounds * 0.05 / level


def drum_keys():
    """MIDI drum -> the library's recording: the first of these names it has."""
    kit = Instrument('GM-StylePerc')
    def find(*words):
        for word in words:
            for r in kit.regions:
                if word in r['sample'].lower():
                    return int(r['lokey'])
        return None
    low, snare, hat, crash = find('bdrumnew', 'bassdrum'), find('snare'), find('shaker', 'hihat', 'tamb'), find('cymbal', 'crash')
    return kit, {36: low, 35: low, 37: snare, **{drum: low for drum in DRUM_HIGHER}, 49: crash, 57: crash}, hat


def play(name, edited):
    song = pretty_midi.PrettyMIDI(str(OUT / 'notes' / f'{name}.mid'))
    seconds = soundfile.info(OUT / f'{name}.wav').duration
    bar = 240 / BPM[name]
    middle = round(seconds / 2 / bar) * bar

    # the edit: time runs slower in the bar before the middle, for every row together
    def when(t):
        if not edited:
            return t
        inside = np.clip(t - (middle - bar), 0, bar) / bar
        return t + 0.35 * bar * inside ** 2
    total = int((when(seconds) + 1.5) * RATE)
    rows = []
    tuned = [i for i in song.instruments if not i.is_drum]
    for number, (row, (title, short, long, db)) in enumerate(zip(tuned, ROWS[name])):
        out, a, b = np.zeros((total, 2)), Instrument(short), Instrument(long)
        for note in row.notes:
            begin, end = when(note.start), when(note.end)
            strength = note.velocity / 127
            sound = (b if end - begin > 0.32 else a).sound(note.pitch, note.velocity, end - begin) * strength ** 1.3
            if edited and number == MELODY[name]:   # the tune: a swell every four bars, and louder over all
                sound = sound * (0.7 + 1.3 * np.sin(np.pi * ((note.start / (4 * bar)) % 1)) ** 2)
            first = int(begin * RATE)
            out[first:first + len(sound)] += sound[:max(0, total - first)]
        rows.append((title, even(out) * 10 ** (db / 20)))
    kit, keys, hat = drum_keys()
    out = np.zeros((total, 2))
    for row in song.instruments:
        for note in row.notes if row.is_drum else []:
            key = keys.get(note.pitch) or hat
            if key is None:
                continue
            sound = kit.sound(key, note.velocity, 1.2, DRUM_HIGHER.get(note.pitch, 0))
            sound = sound / (np.abs(sound).max() + 1e-6) * (note.velocity / 127) ** 1.5 * 10 ** (DRUM_DB.get(note.pitch, -12) / 20)
            if edited:
                sound = sound * (0.5 if note.start < middle else 1.5)
            first = int(when(note.start) * RATE)
            out[first:first + len(sound)] += sound[:max(0, total - first)]
    rows.append(('Drums', even(out) * 1.25))
    mix = sum(sound for _, sound in rows)
    # a hall: the recordings are dry
    t = np.arange(int(1.6 * RATE)) / RATE
    hall = np.random.default_rng(1).standard_normal((len(t), 2)) * np.exp(-t * 4.3)[:, None]
    size = 1 << (total + len(t)).bit_length()
    dark = 1 / (1 + (np.fft.rfftfreq(size, 1 / RATE) / 2500) ** 2)[:, None]
    wet = np.fft.irfft(np.fft.rfft(mix, size, 0) * np.fft.rfft(hall, size, 0) * dark, size, 0)[:total]
    mix = mix + wet * (np.sqrt((mix ** 2).mean()) / np.sqrt((wet ** 2).mean())) * 0.35
    return mix, [title for title, _ in rows]


def write(name, samples, rate=RATE):
    """At the originals' loudness (-18 LUFS)."""
    wav = OUT / '_temp.wav'
    soundfile.write(wav, samples / np.abs(samples).max() * 0.8, rate)
    said = subprocess.run([str(FFMPEG), '-hide_banner', '-nostats', '-i', str(wav), '-af', 'ebur128', '-f', 'null', '-'], capture_output=True, text=True).stderr
    gain = -18 - float(said.rsplit('I:', 1)[1].split('LUFS')[0])
    subprocess.run([str(FFMPEG), '-y', '-v', 'error', '-i', str(wav), '-af', f'volume={gain}dB,alimiter=limit=0.89:level=false', '-c:a', 'libvorbis', '-q:a', '5', str(OUT / f'{name}.ogg')], check=True)
    wav.unlink()


def tones(samples):
    """How much of each of the 12 notes is heard, ten times a second."""
    mono = soxr.resample(samples.mean(1), RATE, 11025)
    size, step = 4096, 1102
    frames = np.stack([mono[i:i + size] for i in range(0, len(mono) - size, step)]) * np.hanning(size)
    power, f = np.abs(np.fft.rfft(frames)), np.fft.rfftfreq(size, 1 / 11025)
    use = (f > 60) & (f < 2000)
    pitch = np.round(69 + 12 * np.log2(f[use] / 440)).astype(int) % 12
    out = np.stack([power[:, use][:, pitch == p].sum(1) for p in range(12)], 1)
    out -= out.mean(1, keepdims=True)
    return out / (np.linalg.norm(out, axis=1, keepdims=True) + 1e-9)


def polish(name, samples):
    sys.path.insert(0, str(TOMS / 'tools' / 'audio'))
    import json
    import make_game_music as g
    data = json.loads((TOMS / 'tools' / 'audio' / 'game_music.json').read_text(encoding='utf-8'))
    track = data['tracks'][name]
    path = OUT / 'polish'
    path.mkdir(exist_ok=True)
    (path / 'takes').mkdir(exist_ok=True)
    g.OUT = path
    return g.make_take(name + '_polish', {**track, 'model': 'stable3', 'seconds': len(samples) // RATE}, track['words'] + ', ' + data['styles'][track['style']], 41, start=samples / np.abs(samples).max() * 0.7, change=0.45)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--polish', action='store_true')
    args = p.parse_args()
    page = ''
    for name in ROWS:
        original, _ = soundfile.read(OUT / f'{name}.wav', always_2d=True)
        write(f'{name}_original', original)
        replay, titles = play(name, False)
        write(f'{name}_replay', replay)
        write(f'{name}_edited', play(name, True)[0])
        a, b = tones(original), tones(replay)
        n = min(len(a), len(b))
        same, chance = (a[:n] * b[:n]).sum(1).mean(), (a[:n] * np.roll(b[:n], n // 3, 0)).sum(1).mean()
        print(f'{name}: rows {", ".join(titles)}; same tones as the original {same:.2f} (1: all; the wrong place of the track: {chance:.2f})', flush=True)
        kinds = [('original', 'The AI track 原曲'), ('replay', 'Played again from its notes 用音符重新演奏'), ('edited', 'Played again, with curves changed: the tune swells, a slower bar before the middle, drums quieter before it and louder after 修改曲線後')]
        if args.polish:
            rich = polish(name, replay)
            write(f'{name}_polish', rich)
            c = tones(rich)
            n = min(len(a), len(c))
            print(f'   made richer: same tones as the original {(a[:n] * c[:n]).sum(1).mean():.2f}', flush=True)
            kinds.append(('polish', 'Played again, then made richer by Stable Audio 3 重新演奏後再由 AI 加工'))
        page += f'<h2>{name}</h2>' + ''.join(f'<p>{label}<br><audio controls preload="none" src="{name}_{kind}.ogg"></audio></p>' for kind, label in kinds)
    (OUT / 'index.html').write_text('<!DOCTYPE html><meta charset="utf-8"><title>Music curve trial</title><style>body{font:16px sans-serif;max-width:640px;margin:2em auto}audio{width:100%}</style>'
                                    '<h1>Is the replay good enough? 重新演奏夠好嗎？</h1><p>All at the same loudness. 音量都相同。</p>' + page, encoding='utf-8')
    print(OUT / 'index.html')


if __name__ == '__main__':
    main()
