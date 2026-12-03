"""lp3-nx: one table row per log folder: fps, GPU time and the clock boost's events.

    python -I tools/lp3_fps_summary.py <logs folder> [<logs folder> ...] [--min-draws N]

Reads logs/lp3_*.log under each folder. A 10 s window ("[renut] 10.0 s: N game frames (F fps) ... GPU G ms a frame ...
D draws") counts as gameplay when it has at least --min-draws draws a frame (default 300: menus and loading screens
have fewer) and at least 100 frames. Per folder: windows, fps median / 10th percentile / minimum, GPU ms median, the
1 % low median, windows under 27 fps, and the [LP3 clock] boosts: how many started, their lengths, and the share of
the gameplay time with a boost on.
"""
import glob
import os
import re
import statistics
import sys
from datetime import datetime

WIN = re.compile(r'^\[(\S+ \S+)\].*\[renut\] 10\.0 s: (\d+) game frames \(([\d.]+) fps\), render thread busy ([\d.]+) ms'
                 r' a frame.*?GPU ([\d.]+) ms a frame.*?; (\d+) draws')
LOW = re.compile(r'frame pacing.*?1 % low ([\d.]+) fps')
ON = re.compile(r'^\[(\S+ \S+)\].*\[LP3 clock\] (GPU )?boost on')
OFF = re.compile(r'^\[(\S+ \S+)\].*\[LP3 clock\] (GPU )?boost off(?: after ([\d.]+) s)?')
FOCUS = re.compile(r'\[LP3 clock\].*restored (on focus loss|at exit)')


def ts(s):
    return datetime.strptime(s, '%Y-%m-%d %H:%M:%S.%f')


def pct(v, p):
    v = sorted(v)
    return v[min(len(v) - 1, int(len(v) * p))] if v else 0.0


def folder(path, min_draws):
    wins, lows, cpu_len, gpu_len, cpu_on, gpu_on, restored = [], [], [], [], 0, 0, 0
    for f in sorted(glob.glob(os.path.join(path, 'logs', 'lp3_*.log'))):
        game = False
        for line in open(f, encoding='utf-8', errors='replace'):
            m = WIN.match(line)
            if m:
                frames, fps, rt, gpu, draws = int(m[2]), float(m[3]), float(m[4]), float(m[5]), int(m[6])
                game = frames >= 100 and draws / max(frames, 1) >= min_draws
                if game:
                    wins.append((fps, gpu, rt))
                continue
            m = LOW.search(line)
            if m and game:
                lows.append(float(m[1]))
                continue
            m = ON.match(line)
            if m:
                if m[2]:
                    gpu_on += 1
                else:
                    cpu_on += 1
                continue
            m = OFF.match(line)
            if m and m[3]:
                (gpu_len if m[2] else cpu_len).append(float(m[3]))
                continue
            if FOCUS.search(line):
                restored += 1
    return wins, lows, cpu_on, cpu_len, gpu_on, gpu_len, restored


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    min_draws = int(sys.argv[sys.argv.index('--min-draws') + 1]) if '--min-draws' in sys.argv else 300
    if '--min-draws' in sys.argv:
        args.remove(str(min_draws))
    print('| folder | windows | fps med | fps p10 | fps min | <27 fps | 1% low med | GPU ms med | render ms med | '
          'CPU boosts (med s / max s) | GPU boosts (med s / max s) | boost time / game time | restores |')
    print('|---|---|---|---|---|---|---|---|---|---|---|---|---|')
    for path in args:
        wins, lows, cpu_on, cpu_len, gpu_on, gpu_len, restored = folder(path, min_draws)
        if not wins:
            print('| %s | 0 | no gameplay window |' % os.path.basename(path.rstrip('\\/')))
            continue
        fps = [w[0] for w in wins]
        secs = len(wins) * 10.0

        def boosts(n, lens):
            return '%d (%.1f / %.1f)' % (n, statistics.median(lens), max(lens)) if lens else str(n)
        print('| %s | %d | %.1f | %.1f | %.1f | %d (%.0f%%) | %s | %.1f | %.1f | %s | %s | CPU %.0f%%, GPU %.0f%% | %d |' % (
            os.path.basename(path.rstrip('\\/')), len(wins), statistics.median(fps), pct(fps, 0.10), min(fps),
            sum(1 for v in fps if v < 27), 100.0 * sum(1 for v in fps if v < 27) / len(fps),
            '%.1f' % statistics.median(lows) if lows else '-', statistics.median(w[1] for w in wins),
            statistics.median(w[2] for w in wins), boosts(cpu_on, cpu_len), boosts(gpu_on, gpu_len),
            100.0 * sum(cpu_len) / secs, 100.0 * sum(gpu_len) / secs, restored))


main()
