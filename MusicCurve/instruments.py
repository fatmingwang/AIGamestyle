#!/usr/bin/env python3
"""instruments.py -- a track's instruments, for the Curves tab of ComfyLive (ComfyLive/README.md "Curves", "A row for each instrument").

    <ComfyUI>/.venv-music/Scripts/python instruments.py read --track track.wav --out folder
        hears the notes of a finished track, sorted by instrument (dettato) -> folder/parts.json
    ... instruments.py play --dir folder --bpm 140 --beats 4 [--loop] --part 0,cello,1,file.flac [--part ...] [--notes 0,changed.json]
        plays rows of parts.json with recorded instruments (VSCO 2 Community Edition, CC0), one file for each: row, sound, speed
        (0.5, 1, 2: on the beat, see at_speed), file. All as long as the track.
    ... instruments.py serve
        the same jobs, one a line of the input (a JSON list of the arguments), answered by "=done" or "=failed why". What was
        read stays in memory, so the next job is quick. Ends with its input, or after ten idle minutes.

The recordings: TOMS_SOUNDS, else D:/Work/AI/sounds/VSCO-2-CE/VSCO-2-CE-SFZ. The track must be 48 kHz: dettato hears no drums below 40 kHz.
"""
import argparse
import copy
import functools
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

RATE = 48000
SOUNDS = Path(os.environ.get('TOMS_SOUNDS', 'D:/Work/AI/sounds/VSCO-2-CE/VSCO-2-CE-SFZ'))
MOST_ROWS = 7   # besides the drums: more do not fit in the window

# what a row can be played with (the ids are ComfyLive's too, CurvePanel.cpp): short notes, long notes, dB
KINDS = {
    'violin': ('ViolinEnsSpic', 'ViolinEnsSusVib', -3), 'viola': ('ViolaEnsSpic', 'ViolaEnsSusVib', -3),
    'cello': ('CelloEnsSpic', 'CelloEnsSusVib', 0), 'bass': ('ContrabassSpic', 'ContrabassSusVB', 0),
    'plucked': ('CelloEnsPizz', 'CelloEnsPizz', -2), 'flute': ('FluteStac', 'FluteSusVib', -2),
    'oboe': ('OboeStac', 'OboeSusVib', -4), 'clarinet': ('ClarinetStac', 'ClarinetSus', -3), 'bassoon': ('BassoonStac', 'BassoonSus', -3),
    'horn': ('FHornStac', 'FHornSus', -3), 'trumpet': ('TrumpetStac', 'TrumpetSus', -5), 'trombone': ('TromboneStac', 'TromboneSus', -4),
    'tuba': ('TubaStac', 'TubaSus', -2), 'piano': ('UprightPiano', 'UprightPiano', -2), 'organ': ('OrganLoud', 'OrganLoud', -5),
    'harp': ('Harp', 'Harp', -2), 'marimba': ('Marimba', 'Marimba', -3), 'glockenspiel': ('Glockenspiel', 'Glockenspiel', -9),
    'timpani': ('Timpani', 'Timpani', 1),
}
DRUM_DB = {36: 2, 35: 2, 38: -2, 40: -2, 37: -6}   # the others: -12
DRUM_HIGHER = {38: 5, 40: 7, 41: 3, 43: 4, 45: 6, 47: 8}   # no taiko or tom in the library: its bass drum, so many semitones higher


class Instrument:
    """One .sfz: which recording plays for a key and a strength."""

    def __init__(self, name):
        text = re.sub(r'//.*', '', (SOUNDS / f'{name}.sfz').read_text(encoding='latin-1'))
        self.regions, self.kept, folder, scopes = [], {}, '', {'global': {}, 'group': {}}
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
        self.low, self.high = min(int(r['lokey']) for r in self.regions), max(int(r['hikey']) for r in self.regions)
        self.turn = 0
        self.made = {}   # notes that were played: a row with one changed note plays only that one again

    @staticmethod
    def away(r, key):
        low, high = int(r['lokey']), int(r['hikey'])
        return 0 if low <= key <= high else (low - key if key < low else key - high)

    def sound(self, key, strength, seconds, higher=0):
        while key < self.low - 6:   # far out of what this instrument can play: the same note an octave nearer
            key += 12
        while key > self.high + 6:
            key -= 12
        near = min(self.away(r, key) for r in self.regions)
        fits = [r for r in self.regions if self.away(r, key) == near]
        loud = [r for r in fits if int(r.get('lovel', 0)) <= strength <= int(r.get('hivel', 127))] or fits
        self.turn += 1
        r = loud[self.turn % len(loud)]   # the same note twice: another recording of it
        which = (id(r), key + higher, round(seconds * RATE))
        if which not in self.made:
            self.made[which] = self.play(r, key + higher, seconds)
        return self.made[which]

    def play(self, r, key, seconds):
        import soundfile
        import soxr
        path = SOUNDS / r['sample']
        if path not in self.kept:
            data, rate = soundfile.read(path, always_2d=True, dtype='float32')
            data = data[:, :2] if data.shape[1] > 1 else np.repeat(data, 2, 1)
            begin = int(np.argmax(np.abs(data).max(1) > 0.02 * np.abs(data).max()))   # (some start with a little silence: late notes)
            self.kept[path] = soxr.resample(data[begin:], rate, RATE)
        data = self.kept[path]
        step = 2 ** ((key - int(r['pitch_keycenter'])) / 12)
        want = max(1, min(int((seconds + 0.35) * RATE), int(len(data) / step) - 2))
        at = np.arange(want) * step
        low = at.astype(np.int64)
        part = (at - low)[:, None].astype(np.float32)
        out = data[low] * (1 - part) + data[np.minimum(low + 1, len(data) - 1)] * part
        fade = min(len(out), int(0.33 * RATE))
        out[-fade:] *= np.linspace(1, 0, fade, dtype=np.float32)[:, None] ** 2
        return out * 10 ** (float(r.get('volume', 0)) / 20)


def at_speed(notes, speed, bar):
    """Half or double speed inside each bar, so that a row stays with the others' harmony: double plays a bar's notes twice, twice as
    fast; half plays the first half of a bar, stretched over all of it."""
    if speed == 1:
        return notes
    out = []
    for begin, end, key, strength in notes:
        number, inside = divmod(begin + 0.02, bar)   # (a note a little before the bar line belongs to the bar after it)
        inside, first, length = max(0, inside - 0.02), number * bar, end - begin
        if speed == 2:
            out += [(first + inside / 2 + k * bar / 2, first + (inside + length) / 2 + k * bar / 2, key, strength) for k in (0, 1)]
        elif inside < bar / 2 - 0.02:
            out.append((first + inside * 2, first + (inside + length) * 2, key, strength))
    return out


def guess(row):
    """A sound for a row. The model's names are often wrong (strings are "electric guitar"), so mostly by how high it plays."""
    program, middle = row['program'], np.mean([n[2] for n in row['notes']])
    if program is not None and program < 8:
        return 'piano'
    if program is not None and 16 <= program < 24:
        return 'organ'
    if middle < 43:
        return 'bass'
    if program is not None and (72 <= program < 88):
        return 'flute' if middle >= 64 else 'clarinet'
    if program is not None and (52 <= program < 55 or 56 <= program < 64):   # a choir too: the library has none
        return 'trumpet' if middle >= 70 else 'horn' if middle >= 52 else 'trombone'
    return 'cello' if middle < 57 else 'viola' if middle < 65 else 'violin'


def read(args):
    import pretty_midi
    import soundfile
    seconds = soundfile.info(args.track).duration
    with tempfile.TemporaryDirectory() as folder:
        program = Path(sys.executable).parent / 'dettato.exe'
        for offline in ('1', '0'):   # its model is on the disk after the first time: the internet is asked only then
            run = subprocess.run([str(program), args.track, '-o', folder], capture_output=True, text=True, encoding='utf-8', errors='replace', env={**os.environ, 'HF_HUB_OFFLINE': offline})
            made = sorted(Path(folder).rglob('*.mid'))
            if made:
                break
        if not made:
            sys.exit('dettato: ' + (run.stderr or run.stdout)[-400:])
        song = pretty_midi.PrettyMIDI(str(made[0]))
    rows, drums = [], []
    for one in song.instruments:
        notes = [(round(float(n.start), 4), round(float(min(n.end, seconds)), 4), int(n.pitch), int(n.velocity)) for n in one.notes if n.start < seconds]
        if one.is_drum:
            drums += notes
        elif notes:
            rows.append({'name': one.name, 'program': int(one.program), 'drums': False, 'notes': notes})
    while len(rows) > MOST_ROWS:   # the smallest joins the row that plays nearest to it
        small = min(rows, key=lambda r: len(r['notes']))
        rows.remove(small)
        high = np.mean([n[2] for n in small['notes']])
        near = min(rows, key=lambda r: abs(np.mean([n[2] for n in r['notes']]) - high))
        near['notes'] = sorted(near['notes'] + small['notes'])
    for row in rows:
        row['sound'] = guess(row)
    if drums:
        rows.append({'name': 'Drums', 'program': None, 'drums': True, 'sound': 'drums', 'notes': sorted(drums)})
    if not rows:
        sys.exit('no notes were heard in this track')
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    part = out / 'parts.json.part'
    part.write_text(json.dumps({'seconds': seconds, 'rows': rows}), encoding='utf-8')
    part.replace(out / 'parts.json')
    print(f'{len(rows)} rows: ' + ', '.join(f'{r["sound"]} ({len(r["notes"])})' for r in rows))


KEPT = []   # every instrument that was read


@functools.lru_cache(None)
def instrument_read(name):
    KEPT.append(Instrument(name))
    return KEPT[-1]


def instrument(name):
    """One for a row: the recordings that were read are everybody's, whose turn it is is its own (the same notes give the same sound)."""
    one = copy.copy(instrument_read(name))
    one.turn = 0
    return one


def drum_sounds():
    kit = instrument('GM-StylePerc')

    def find(*words):
        for word in words:
            for r in kit.regions:
                if word in r['sample'].lower():
                    return int(r['lokey'])
        return None
    low, snare, hat, crash = find('bdrumnew', 'bassdrum'), find('snare'), find('shaker', 'hihat', 'tamb'), find('cymbal', 'crash')
    return kit, {36: low, 35: low, 37: snare, **{drum: low for drum in DRUM_HIGHER}, 49: crash, 57: crash}, hat


def fast_size(least):
    """The next length that a Fourier transform is quick with."""
    return min(m << max(0, (-(-least // m) - 1).bit_length()) for m in (1, 3, 5, 9, 15))


@functools.lru_cache(2)
def hall(size):
    """The hall's echo (dark, 1.6 s), as play_row multiplies it in."""
    t = np.arange(int(1.6 * RATE)) / RATE
    echo = np.random.default_rng(1).standard_normal((len(t), 2)) * np.exp(-t * 4.3)[:, None]
    dark = 1 / (1 + (np.fft.rfftfreq(size, 1 / RATE) / 2500) ** 2)[:, None]
    return (np.fft.rfft(echo, size, 0) * dark).astype(np.complex64)


def play_row(row, sound, speed, file, seconds, bar, loop):
    import soundfile
    total = int(round(seconds * RATE))
    tail = 3 * RATE
    out = np.zeros((total + tail, 2), np.float32)
    notes = [n for n in at_speed(row['notes'], speed, bar) if n[0] < seconds]
    if row['drums']:
        kit, keys, hat = drum_sounds()
    else:
        short, long, db = KINDS[sound]
        a = instrument(short)
        b = a if long == short else instrument(long)
    for begin, end, key, strength in notes:
        if row['drums']:
            place = keys.get(key) or hat
            if place is None:
                continue
            one = kit.sound(place, strength, 1.2, DRUM_HIGHER.get(key, 0))
            one = one / (np.abs(one).max() + 1e-6) * (strength / 127) ** 1.5 * 10 ** (DRUM_DB.get(key, -12) / 20)
        else:
            one = (b if end - begin > 0.32 else a).sound(key, strength, end - begin) * (strength / 127) ** 1.3
        first = max(0, int(begin * RATE))
        one = one[:len(out) - first]
        out[first:first + len(one)] += one
    # the library's instruments are not equally loud: each row to one level; then a hall, the recordings are dry
    level = np.sqrt((out[:total] ** 2).mean()) + 1e-9
    out *= (0.05 / level if notes else 1) * (1.25 if row['drums'] else 10 ** (db / 20))
    size = fast_size(len(out) + int(1.6 * RATE))
    echo = hall(size)
    with ThreadPoolExecutor(2) as sides:   # left and right
        wet = np.stack(list(sides.map(lambda c: np.fft.irfft(np.fft.rfft(out[:, c], size) * echo[:, c], size)[:len(out)], (0, 1))), 1)
    out = out + wet * (np.sqrt((out ** 2).mean()) / (np.sqrt((wet ** 2).mean()) + 1e-9)) * 0.35
    result = out[:total]
    if loop:   # what still sounds at the end is heard over the start
        rest = out[total:][:total]
        result[:len(rest)] += rest
    peak = np.abs(result).max()
    file = Path(file)
    part = file.with_name(file.name + '.part')
    soundfile.write(part, result / max(1.0, peak / 0.99), RATE, format='FLAC', subtype='PCM_16')
    part.replace(file)
    print(f'played {file.name}', flush=True)


def play(args):
    if not SOUNDS.is_dir():
        sys.exit(f'the recorded instruments are not in {SOUNDS}')
    data = json.loads((Path(args.dir) / 'parts.json').read_text(encoding='utf-8'))
    bar = 60 / args.bpm * args.beats
    for text in args.notes:
        number, file = text.split(',', 1)
        data['rows'][int(number)]['notes'] = json.loads(Path(file).read_text(encoding='utf-8'))
    jobs = []
    for text in args.part:
        number, sound, speed, file = text.split(',', 3)
        jobs.append((data['rows'][int(number)], sound, float(speed), file, data['seconds'], bar, args.loop))
    with ThreadPoolExecutor(4) as pool:
        for job in [pool.submit(play_row, *j) for j in jobs]:
            job.result()


def serve(parser):
    """One job a line (a JSON list of the arguments), until the input ends: what was read stays. ComfyLive keeps it running."""
    import soundfile, soxr   # noqa: F401 (ready before the first job)
    idle = None
    for line in iter(sys.stdin.readline, ''):
        if idle:
            idle.cancel()
        try:
            play(parser.parse_args(json.loads(line)))
            print('=done', flush=True)
        except (Exception, SystemExit) as e:
            print('=failed', ' '.join(str(e).split()) or type(e).__name__, flush=True)
        if sum(a.nbytes for i in KEPT for a in [*i.kept.values(), *i.made.values()]) > 800e6:   # many instruments were tried
            for i in KEPT:
                i.kept.clear()
                i.made.clear()
        idle = threading.Timer(600, os._exit, [0])
        idle.daemon = True
        idle.start()


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    s = p.add_subparsers(dest='what', required=True)
    r = s.add_parser('read')
    r.add_argument('--track', required=True)
    r.add_argument('--out', required=True)
    y = s.add_parser('play')
    y.add_argument('--dir', required=True)
    y.add_argument('--bpm', type=float, required=True)
    y.add_argument('--beats', type=int, default=4)
    y.add_argument('--loop', action='store_true')
    y.add_argument('--part', action='append', default=[], required=True)
    y.add_argument('--notes', action='append', default=[], help='row,file.json: these notes for that row, not the heard ones')
    s.add_parser('serve', help='plays job after job, one a line of the input')
    args = p.parse_args()
    if args.what == 'serve':
        return serve(p)
    (read if args.what == 'read' else play)(args)


if __name__ == '__main__':
    main()
