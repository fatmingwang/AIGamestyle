// TrackListen.cpp -- TrackSound::listen: how loud a track is, the tune it plays and its tempo, for the picture.
#include "TrackSound.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace {

using TrackSound::Heard;
using TrackSound::kRate;
constexpr double kPi = 3.14159265358979323846;

void fft(std::vector<std::complex<float>>& a)   // a power of two long
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        std::vector<std::complex<float>> turn(len / 2);
        for (size_t k = 0; k < len / 2; ++k)
            turn[k] = std::polar(1.0f, float(-2.0 * kPi * double(k) / double(len)));
        for (size_t i = 0; i < n; i += len)
            for (size_t k = 0; k < len / 2; ++k) {
                const std::complex<float> u = a[i + k], v = a[i + k + len / 2] * turn[k];
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
            }
    }
}

// The melody: at every moment each note between C3 and C6 gets the strength of its first overtones; the tune is the path
// through the strongest ones that does not jump about (Viterbi). A guess, for the eye: chords and choirs fool it.
std::vector<float> tuneOf(const std::vector<float>& mono, size_t count)
{
    constexpr int rate = kRate / 4, size = 4096, lowest = 48, notes = 36 * 2 + 1;   // half semitones
    const int hop = rate / Heard::kPerSecond;
    std::vector<std::vector<float>> strength(count, std::vector<float>(notes, 0.0f));
    std::vector<float> window(size);
    for (int i = 0; i < size; ++i)
        window[size_t(i)] = float(0.5 - 0.5 * std::cos(2 * kPi * i / size));
    std::vector<std::complex<float>> a(size);
    std::vector<float> power(size / 2);
    std::vector<float> best(count, 0.0f);
    std::vector<float> high(notes);
    for (int n = 0; n < notes; ++n)
        high[size_t(n)] = 0.5f + 0.5f / (1 + std::exp((57 - (lowest + n * 0.5f)) / 2.5f));   // the tune is over the bass
    float most = 1e-9f;
    for (size_t t = 0; t < count; ++t) {
        const long long first = (long long)t * hop + hop / 2 - size / 2;
        for (int i = 0; i < size; ++i) {
            const long long at = first + i;
            a[size_t(i)] = at >= 0 && at < (long long)mono.size() ? mono[size_t(at)] * window[size_t(i)] : 0.0f;
        }
        fft(a);
        for (int k = 0; k < size / 2; ++k)
            power[size_t(k)] = std::sqrt(std::abs(a[size_t(k)]));   // (the root: a loud bass does not hide the rest)
        // a plain band of noise (drums) is taken off: only what stands out over its neighbours counts
        std::vector<float> clear(size / 2, 0.0f);
        double sum = 0;
        constexpr int around = 12;
        for (int k = 0; k < std::min(2 * around + 1, size / 2); ++k)
            sum += power[size_t(k)];
        for (int k = around; k < size / 2 - around - 1; ++k) {
            clear[size_t(k)] = std::max(0.0f, power[size_t(k)] - float(sum / (2 * around + 1)) * 1.3f);
            sum += power[size_t(k + around + 1)] - power[size_t(k - around)];
        }
        for (int n = 0; n < notes; ++n) {
            const double hz = 440.0 * std::pow(2.0, (lowest + n * 0.5 - 69) / 12.0);
            float weight = 1.0f, total = 0.0f;
            for (int h = 1; h <= 5; ++h, weight *= 0.75f) {
                const int bin = int(std::lround(hz * h * size / rate));
                if (bin + 1 >= size / 2)
                    break;
                total += weight * std::max({clear[size_t(bin - 1)], clear[size_t(bin)], clear[size_t(bin + 1)]});
            }
            // the octave below would share these overtones: it needs a tone of its own
            const int own = int(std::lround(hz * size / rate));
            const float self = std::max({clear[size_t(own - 1)], clear[size_t(own)], clear[size_t(own + 1)]});
            strength[t][size_t(n)] = self > 0 ? high[size_t(n)] * total * (0.4f + 0.6f * std::min(1.0f, 3.0f * self / (total + 1e-9f))) : 0.0f;
            best[t] = std::max(best[t], strength[t][size_t(n)]);
        }
        most = std::max(most, best[t]);
    }
    std::vector<std::vector<int>> from(count, std::vector<int>(notes, 0));
    std::vector<float> score(notes, 0.0f), next(notes);
    for (size_t t = 0; t < count; ++t) {
        for (int n = 0; n < notes; ++n) {
            float top = -1e9f;
            int back = 0;
            for (int m = 0; m < notes; ++m) {
                const float s = score[size_t(m)] - 0.8f * std::min(1.0f, std::abs(n - m) / 14.0f) - (n == m ? 0.0f : 0.12f);
                if (s > top) {
                    top = s;
                    back = m;
                }
            }
            next[size_t(n)] = top + strength[t][size_t(n)] / (best[t] + 0.15f * most);
            from[t][size_t(n)] = back;
        }
        score = next;
    }
    std::vector<float> tune(count, 0.0f);
    int n = int(std::max_element(score.begin(), score.end()) - score.begin());
    for (size_t t = count; t-- > 0;) {
        if (best[t] > 0.08f * most && strength[t][size_t(n)] > 0.3f * best[t])
            tune[t] = float(lowest + n * 0.5);
        n = from[t][size_t(n)];
    }
    return tune;
}

// Beats a minute: how far apart the hits are, between 70 and 180.
double tempoOf(const std::vector<float>& mono)
{
    constexpr int perSecond = 200, step = kRate / 4 / perSecond;
    std::vector<float> hits(mono.size() / step);
    float before = 0;
    for (size_t i = 0; i < hits.size(); ++i) {
        float power = 0;
        for (int k = 0; k < step; ++k)
            power += mono[i * step + size_t(k)] * mono[i * step + size_t(k)];
        const float now = std::log(std::sqrt(power / step) + 1e-3f);
        hits[i] = std::max(0.0f, now - before);
        before = 0.7f * before + 0.3f * now;
    }
    float mean = 0;
    for (float h : hits)
        mean += h / float(hits.size());
    for (float& h : hits)
        h -= mean;
    auto same = [&hits](int lag) {
        float sum = 0;
        for (size_t i = size_t(lag); i < hits.size(); ++i)
            sum += hits[i] * hits[i - size_t(lag)];
        return sum / float(hits.size() - size_t(lag));
    };
    double best = 120;
    float top = 0;
    for (int bpm2 = 140; bpm2 <= 360; ++bpm2) {   // half beats a minute
        const double lag = perSecond * 120.0 / bpm2;
        if (lag * 4 + 1 >= double(hits.size()))
            break;
        float s = 0;
        for (int k : {1, 2, 4})   // the beat after, two after, a bar after
            s += same(int(std::lround(lag * k)));
        s *= float(std::exp(-0.5 * std::pow(std::log2(bpm2 / 2.0 / 125.0) / 0.9, 2)));
        if (s > top) {
            top = s;
            best = bpm2 / 2.0;
        }
    }
    // finer: the same hits 16 and 32 beats later, so the bar lines still fit at the end of the track
    double fine = best;
    top = 0;
    for (double bpm = best - 1.5; bpm <= best + 1.5; bpm += 0.05) {
        float s = 0;
        for (int k : {16, 32}) {
            const int lag = int(std::lround(perSecond * 60.0 / bpm * k));
            if (lag * 2 < int(hits.size()))
                s += same(lag);
        }
        if (s > top) {
            top = s;
            fine = bpm;
        }
    }
    return std::abs(fine - std::round(fine)) < 0.2 ? std::round(fine) : fine;   // most music is made at a whole number
}

}  // namespace

namespace TrackSound {

Heard listen(const Sound& sound)
{
    Heard out;
    const size_t step = kRate / Heard::kPerSecond, count = sound.frames() / step;
    std::vector<float> mono(sound.frames() / 4);
    for (size_t i = 0; i < mono.size(); ++i) {
        float sum = 0;
        for (size_t k = 0; k < 8; ++k)
            sum += sound.samples[i * 8 + k];
        mono[i] = sum / 8;
    }
    out.loudness.resize(count);
    out.peak.resize(count);
    for (size_t t = 0; t < count; ++t) {
        float power = 0, peak = 0;
        for (size_t i = t * step * 2; i < (t + 1) * step * 2; ++i) {
            power += sound.samples[i] * sound.samples[i];
            peak = std::max(peak, std::abs(sound.samples[i]));
        }
        out.loudness[t] = std::sqrt(power / float(step * 2));
        out.peak[t] = std::min(1.0f, peak);
    }
    const float top = std::max(1e-6f, out.loudness.empty() ? 0.0f : *std::max_element(out.loudness.begin(), out.loudness.end()));
    for (float& l : out.loudness)
        l /= top;
    out.tune = tuneOf(mono, count);
    out.bpm = tempoOf(mono);
    return out;
}

}  // namespace TrackSound
