// Insert effects: five slots on every channel, aux return and the master
#pragma once
constexpr int SLOTS_FX = 5;
static const char* fxCats[] = { "Delay", "Reverb", "Modulation", "Filter", "Equalizer", "Amp / Stereo", "Drive / Distortion", "Dynamic", "Pitch" };
struct FxPreset { const char* name; int v[3]; };
struct FxDef { const char* name; int cat; const char* label[3]; FxPreset preset[3]; };
// saved by number (index + 1): only append new effects at the end
static const FxDef fxDefs[] = {
    { "Stereo Delay", 0, { "TIME", "FEEDBACK", "MIX" }, { { "Default", { 65, 35, 25 } }, { "Slapback", { 0, 10, 30 } }, { "Long echoes", { 85, 60, 30 } } } },
    { "Ping Pong Delay", 0, { "TIME", "FEEDBACK", "MIX" }, { { "Default", { 40, 45, 25 } }, { "Wide quarter", { 75, 50, 30 } }, { "Fast bounce", { 0, 55, 30 } } } },
    { "Tape Echo", 0, { "TIME", "FEEDBACK", "MIX" }, { { "Default", { 65, 45, 25 } }, { "Vintage slap", { 15, 20, 35 } }, { "Dub", { 75, 75, 35 } } } },
    { "Room Reverb", 1, { "SIZE", "DAMP", "MIX" }, { { "Default", { 40, 50, 20 } }, { "Small booth", { 15, 70, 15 } }, { "Live room", { 60, 30, 28 } } } },
    { "Hall Reverb", 1, { "SIZE", "DAMP", "MIX" }, { { "Default", { 70, 45, 25 } }, { "Concert hall", { 85, 35, 32 } }, { "Vocal hall", { 65, 60, 22 } } } },
    { "Plate Reverb", 1, { "SIZE", "DAMP", "MIX" }, { { "Default", { 55, 15, 22 } }, { "Bright plate", { 50, 0, 28 } }, { "Soft plate", { 65, 45, 25 } } } },
    { "Chorus", 2, { "RATE", "DEPTH", "MIX" }, { { "Default", { 25, 50, 50 } }, { "Subtle", { 15, 30, 35 } }, { "Ensemble", { 40, 80, 70 } } } },
    { "Flanger", 2, { "RATE", "DEPTH", "FEEDBACK" }, { { "Default", { 15, 60, 50 } }, { "Jet", { 5, 90, 85 } }, { "Fast", { 60, 40, 35 } } } },
    { "Phaser", 2, { "RATE", "DEPTH", "MIX" }, { { "Default", { 20, 70, 60 } }, { "Slow sweep", { 6, 90, 75 } }, { "Fast", { 65, 50, 55 } } } },
    { "Tremolo", 2, { "RATE", "DEPTH", "SHAPE" }, { { "Default", { 45, 60, 0 } }, { "Gentle", { 30, 30, 0 } }, { "Chopper", { 60, 100, 100 } } } },
    { "Auto Pan", 2, { "RATE", "DEPTH", "SHAPE" }, { { "Default", { 20, 70, 0 } }, { "Slow drift", { 5, 50, 0 } }, { "Hard sides", { 30, 100, 80 } } } },
    { "Low Pass Filter", 3, { "CUTOFF", "RESONANCE", "MIX" }, { { "Default", { 70, 15, 100 } }, { "Muffled", { 40, 10, 100 } }, { "Resonant", { 55, 70, 100 } } } },
    { "High Pass Filter", 3, { "CUTOFF", "RESONANCE", "MIX" }, { { "Default", { 25, 10, 100 } }, { "Rumble cut", { 12, 0, 100 } }, { "Telephone", { 55, 30, 100 } } } },
    { "Auto Wah", 3, { "SENSITIVITY", "RESONANCE", "MIX" }, { { "Default", { 60, 60, 100 } }, { "Funk", { 80, 80, 100 } }, { "Soft", { 40, 30, 70 } } } },
    { "Three Band EQ", 4, { "LOW", "MID", "HIGH" }, { { "Flat", { 50, 50, 50 } }, { "Smile", { 65, 38, 65 } }, { "Vocal lift", { 42, 62, 57 } } } },
    { "Stereo Widener", 5, { "WIDTH", "HAAS", "LEVEL" }, { { "Default", { 65, 20, 50 } }, { "Extra wide", { 85, 45, 50 } }, { "Mono", { 0, 0, 50 } } } },
    { "Overdrive", 6, { "DRIVE", "TONE", "LEVEL" }, { { "Default", { 35, 60, 50 } }, { "Crunch", { 60, 65, 45 } }, { "Heavy", { 95, 55, 35 } } } },
    { "Tape Saturation", 6, { "DRIVE", "WARMTH", "LEVEL" }, { { "Default", { 30, 40, 50 } }, { "Glue", { 15, 25, 50 } }, { "Hot tape", { 70, 60, 46 } } } },
    { "Bit Crusher", 6, { "CRUSH", "DOWNSAMPLE", "MIX" }, { { "Default", { 40, 25, 100 } }, { "Lo-fi", { 55, 45, 70 } }, { "8 bit", { 65, 30, 100 } } } },
    { "Compressor", 7, { "THRESHOLD", "RATIO", "MAKEUP" }, { { "Default", { 60, 30, 20 } }, { "Gentle", { 70, 15, 10 } }, { "Squash", { 35, 75, 45 } } } },
    { "Noise Gate", 7, { "THRESHOLD", "RELEASE", "RANGE" }, { { "Default", { 30, 30, 100 } }, { "Tight", { 45, 8, 100 } }, { "Soft", { 25, 60, 60 } } } },
    { "Limiter", 7, { "CEILING", "RELEASE", "GAIN" }, { { "Default", { 90, 30, 0 } }, { "Loud", { 95, 20, 40 } }, { "Safe", { 75, 50, 0 } } } },
    { "Pitch Shifter", 8, { "SEMITONES", "FINE", "MIX" }, { { "Octave up", { 100, 50, 40 } }, { "Octave down", { 0, 50, 45 } }, { "Detune", { 50, 62, 50 } } } },
};
constexpr int FX_COUNT = (int) (sizeof(fxDefs) / sizeof(fxDefs[0]));
static const char* fxNoteNames[] = { "1/16", "1/8T", "1/16D", "1/8", "1/4T", "1/8D", "1/4", "1/4D", "1/2" };
static const double fxNoteBeats[] = { 0.25, 1.0 / 3.0, 0.375, 0.5, 2.0 / 3.0, 0.75, 1.0, 1.5, 2.0 };
static int fxNoteIndex(int v) { return jlimit(0, 8, roundToInt(v * 0.08f)); }
static String fxValueText(int type, int k, int v)
{
    if (type >= 1 && type <= 3 && k == 0) return fxNoteNames[fxNoteIndex(v)];
    if (type == 15) return String((v - 50) * 0.3f, 1) + " dB";
    if (type == 23 && k == 0) return String(roundToInt((v - 50) * 0.24f)) + " st";
    if (type == 23 && k == 1) return String((v - 50) * 2) + " ct";
    return String(v);
}

struct FxSlot
{
    std::atomic<int> type { 0 }, on { 1 }, p[3];
    // audio thread only
    int last = 0, w = 0, hold = 0;
    double phase = 0;
    float env = 0, gain = 1, z[2][6] {}, kept[2] {};
    AudioBuffer<float> buf;
    IIRFilter f[2][3];
    Reverb reverb;

    FxSlot() { for (auto& v : p) v = 0; }
    void set(int newType, int preset = 0)
    {
        if (newType > 0 && newType <= FX_COUNT) for (int k = 0; k < 3; ++k) p[k] = fxDefs[newType - 1].preset[preset].v[k];
        on = 1; type = newType;
    }
    void clear()
    {
        buf.clear(); reverb.reset(); w = hold = 0; phase = 0; env = 0; gain = 1;
        for (auto& c : z) for (auto& v : c) v = 0;
        kept[0] = kept[1] = 0;
        for (auto& c : f) for (auto& x : c) x.reset();
    }
    void prepare(double sr) { buf.setSize(2, (int) (sr * 2.0) + 8); reverb.setSampleRate(sr); clear(); }
    float read(int c, double delay) const   // interpolated, delay in samples
    {
        const int size = buf.getNumSamples();
        double pos = w - delay; while (pos < 0) pos += size;
        const int i = (int) pos; const float frac = (float) (pos - i);
        const float* d = buf.getReadPointer(c);
        return d[i % size] * (1 - frac) + d[(i + 1) % size] * frac;
    }
    void advance() { if (++w >= buf.getNumSamples()) w = 0; }

    void process(float* L, float* R, int n, double sr, double bpm)
    {
        const int t = type.load();
        if (t != last) { clear(); last = t; }
        if (t <= 0 || t > FX_COUNT || on.load() == 0 || buf.getNumSamples() == 0) return;
        const int i0 = p[0].load(), i1 = p[1].load(), i2 = p[2].load();
        const float a = i0 / 100.0f, b = i1 / 100.0f, c = i2 / 100.0f;
        float* io[2] = { L, R };
        const double tau = MathConstants<double>::twoPi;
        auto coeff = [sr](double seconds) { return (float) std::exp(-1.0 / (seconds * sr)); };
        auto onePole = [sr](double hz) { return (float) (1.0 - std::exp(-MathConstants<double>::twoPi * jmin(hz, sr * 0.45) / sr)); };

        if (t <= 3)   // delays
        {
            const double d = jlimit(1.0, (double) buf.getNumSamples() - 4, fxNoteBeats[fxNoteIndex(i0)] * 60.0 / jmax(20.0, bpm) * sr);
            const float feed = b * 0.9f, lp = onePole(t == 3 ? 2600.0 : 12000.0);
            for (int i = 0; i < n; ++i)
            {
                const double wow = t == 3 ? std::sin(phase * tau) * 0.0012 * sr : 0.0;
                phase = std::fmod(phase + 0.7 / sr, 1.0);
                float e[2];
                for (int x = 0; x < 2; ++x) { e[x] = read(x, jmax(1.0, d + wow)); z[x][0] += lp * (e[x] - z[x][0]); }
                const float mono = 0.5f * (L[i] + R[i]);
                for (int x = 0; x < 2; ++x)
                {
                    float in = t == 2 ? (x == 0 ? mono + z[1][0] * feed : z[0][0] * feed) : io[x][i] + z[x][0] * feed;
                    if (t == 3) in = std::tanh(in);
                    buf.setSample(x, w, in);
                    io[x][i] += e[x] * c;
                }
                advance();
            }
        }
        else if (t <= 6)   // reverbs; hall adds a short pre-delay
        {
            Reverb::Parameters rp;
            rp.roomSize = t == 4 ? a * 0.7f : t == 5 ? 0.45f + a * 0.54f : 0.3f + a * 0.6f;
            rp.damping = b; rp.width = t == 4 ? 0.6f : 1.0f;
            rp.wetLevel = c * 0.5f; rp.dryLevel = (1.0f - c * 0.6f) * 0.5f;
            if (t == 5)
            {
                rp.dryLevel = 0; rp.wetLevel = 0.5f; reverb.setParameters(rp);
                const double pre = 0.025 * sr;
                float wl[256], wr[256];
                for (int start = 0; start < n; start += 256)
                {
                    const int m = jmin(256, n - start);
                    for (int i = 0; i < m; ++i)
                    {
                        buf.setSample(0, w, L[start + i]); buf.setSample(1, w, R[start + i]);
                        wl[i] = read(0, pre); wr[i] = read(1, pre); advance();
                    }
                    reverb.processStereo(wl, wr, m);
                    for (int i = 0; i < m; ++i)
                    {
                        L[start + i] = L[start + i] * (1.0f - c * 0.6f) + wl[i] * c;
                        R[start + i] = R[start + i] * (1.0f - c * 0.6f) + wr[i] * c;
                    }
                }
            }
            else { reverb.setParameters(rp); reverb.processStereo(L, R, n); }
        }
        else if (t == 7 || t == 8)   // chorus, flanger
        {
            const double rate = 0.05 + a * a * 5.0;
            for (int i = 0; i < n; ++i)
            {
                phase = std::fmod(phase + rate / sr, 1.0);
                for (int x = 0; x < 2; ++x)
                {
                    const double s = std::sin(tau * (phase + x * 0.25));
                    const double ms = t == 7 ? 15.0 + 8.0 * b * s : 0.6 + 3.5 * b * (1.0 + s);
                    const float dry = io[x][i], wet = read(x, ms * 0.001 * sr);
                    buf.setSample(x, w, t == 8 ? dry + wet * c * 0.9f : dry);
                    io[x][i] = t == 7 ? dry * (1.0f - c * 0.4f) + wet * c * 0.8f : (dry + wet) * 0.6f;
                }
                advance();
            }
        }
        else if (t == 9)   // phaser
        {
            const double rate = 0.05 + a * a * 4.0;
            for (int i = 0; i < n; ++i)
            {
                phase = std::fmod(phase + rate / sr, 1.0);
                for (int x = 0; x < 2; ++x)
                {
                    const double hz = 300.0 * std::pow(10.0, b * (0.5 + 0.5 * std::sin(tau * (phase + x * 0.25))));
                    const float tn = (float) std::tan(MathConstants<double>::pi * jmin(hz, sr * 0.45) / sr), k = (tn - 1) / (tn + 1);
                    float y = io[x][i];
                    for (int s = 0; s < 4; ++s) { const float out = k * y + z[x][s]; z[x][s] = y - k * out; y = out; }
                    io[x][i] = (io[x][i] + y * c) / (1.0f + 0.3f * c);
                }
            }
        }
        else if (t == 10 || t == 11)   // tremolo, auto pan
        {
            const double rate = 0.2 + a * a * 12.0;
            const float smooth = coeff(0.002);
            for (int i = 0; i < n; ++i)
            {
                phase = std::fmod(phase + rate / sr, 1.0);
                const float s = (float) std::sin(tau * phase), lfo = jlimit(-1.0f, 1.0f, s * (1.0f + c * 8.0f));
                env = lfo + smooth * (env - lfo);
                if (t == 10) { const float g = 1.0f - b * (0.5f + 0.5f * env); L[i] *= g; R[i] *= g; }
                else { L[i] *= 1.0f - b * jmax(0.0f, env); R[i] *= 1.0f - b * jmax(0.0f, -env); }
            }
        }
        else if (t == 12 || t == 13)   // filters
        {
            const double hz = jmin(sr * 0.45, 30.0 * std::pow(600.0, a)), q = 0.7 + b * 7.0;
            const auto co = t == 12 ? IIRCoefficients::makeLowPass(sr, hz, q) : IIRCoefficients::makeHighPass(sr, hz, q);
            for (int x = 0; x < 2; ++x)
            {
                f[x][0].setCoefficients(co);
                for (int i = 0; i < n; ++i) { const float dry = io[x][i]; io[x][i] = dry + c * (f[x][0].processSingleSampleRaw(dry) - dry); }
            }
        }
        else if (t == 14)   // auto wah: state-variable band-pass following the level
        {
            const float up = coeff(0.005), down = coeff(0.09), damp = 1.0f - b * 0.9f;
            for (int i = 0; i < n; ++i)
            {
                const float level = jmax(std::abs(L[i]), std::abs(R[i]));
                env = level + (level > env ? up : down) * (env - level);
                const double hz = 250.0 + 2800.0 * jmin(1.0f, env * (1.0f + a * 8.0f));
                const float g = (float) (2.0 * std::sin(MathConstants<double>::pi * jmin(hz, sr * 0.15) / sr));
                for (int x = 0; x < 2; ++x)
                {
                    const float dry = io[x][i];
                    z[x][0] += g * z[x][1];
                    z[x][1] += g * (dry - z[x][0] - damp * z[x][1]);
                    io[x][i] = dry + c * (z[x][1] * jmax(0.35f, damp) * 1.6f - dry);
                }
            }
        }
        else if (t == 15)   // EQ
        {
            auto db = [](int v) { return Decibels::decibelsToGain((v - 50) * 0.3f); };
            const IIRCoefficients co[] = { IIRCoefficients::makeLowShelf(sr, 200.0, 0.707, db(i0)),
                                           IIRCoefficients::makePeakFilter(sr, 1200.0, 0.8, db(i1)),
                                           IIRCoefficients::makeHighShelf(sr, 4500.0, 0.707, db(i2)) };
            for (int x = 0; x < 2; ++x) for (int k = 0; k < 3; ++k) { f[x][k].setCoefficients(co[k]); f[x][k].processSamples(io[x], n); }
        }
        else if (t == 16)   // widener: mid/side plus a short delay on the right
        {
            const float width = a * 2.0f, level = c * 2.0f;
            const double d = b * 0.018 * sr;
            for (int i = 0; i < n; ++i)
            {
                buf.setSample(1, w, R[i]);
                const float r = d >= 1.0 ? read(1, d) : R[i];
                const float mid = 0.5f * (L[i] + r), side = 0.5f * (L[i] - r) * width;
                L[i] = (mid + side) * level; R[i] = (mid - side) * level;
                advance();
            }
        }
        else if (t == 17 || t == 18)   // overdrive, tape saturation
        {
            const float g = 1.0f + a * (t == 17 ? 30.0f : 6.0f), norm = 0.6f / std::tanh(g * 0.6f), level = c * 2.0f;
            const float lp = onePole(t == 17 ? 700.0 * std::pow(20.0, (double) b) : 18000.0 * std::pow(0.2, (double) b));
            const float bias = t == 18 ? 0.12f : 0.0f, offset = std::tanh(bias);
            for (int x = 0; x < 2; ++x)
                for (int i = 0; i < n; ++i)
                {
                    const float y = (std::tanh(io[x][i] * g + bias) - offset) * norm;
                    z[x][0] += lp * (y - z[x][0]);
                    io[x][i] = z[x][0] * level;
                }
        }
        else if (t == 19)   // bit crusher
        {
            const float steps = std::pow(2.0f, 15.0f - a * 12.0f);
            const int skip = 1 + roundToInt(b * 30.0f);
            for (int i = 0; i < n; ++i)
            {
                if (--hold <= 0) { hold = skip; for (int x = 0; x < 2; ++x) kept[x] = std::round(io[x][i] * steps) / steps; }
                for (int x = 0; x < 2; ++x) io[x][i] += c * (kept[x] - io[x][i]);
            }
        }
        else if (t == 20 || t == 22)   // compressor, limiter
        {
            const bool lim = t == 22;
            const float threshold = lim ? -24.0f + a * 24.0f : -48.0f + a * 48.0f, slope = lim ? 1.0f : 1.0f - 1.0f / (1.0f + b * 11.0f);
            const float makeup = Decibels::decibelsToGain(c * (lim ? 12.0f : 24.0f));
            const float up = lim ? 0.0f : coeff(0.008), down = coeff(lim ? 0.02 + b * 0.4 : 0.14);
            const float top = Decibels::decibelsToGain(threshold);
            for (int i = 0; i < n; ++i)
            {
                const float boost = lim ? makeup : 1.0f;
                const float level = jmax(std::abs(L[i]), std::abs(R[i])) * boost;
                env = level + (level > env ? up : down) * (env - level);
                const float over = Decibels::gainToDecibels(env) - threshold;
                const float g = env > top ? Decibels::decibelsToGain(-over * slope) : 1.0f;
                L[i] *= g * makeup; R[i] *= g * makeup;
            }
        }
        else if (t == 21)   // gate
        {
            const float threshold = Decibels::decibelsToGain(-70.0f + a * 60.0f), floor = 1.0f - c;
            const float open = coeff(0.001), close = coeff(0.01 + b * 0.5), fall = coeff(0.02);
            for (int i = 0; i < n; ++i)
            {
                const float level = jmax(std::abs(L[i]), std::abs(R[i]));
                env = jmax(level, level + fall * (env - level));
                const float want = env > threshold ? 1.0f : floor;
                gain = want + (want > gain ? open : close) * (gain - want);
                L[i] *= gain; R[i] *= gain;
            }
        }
        else if (t == 23)   // pitch shifter: two crossfading read heads
        {
            const double semis = std::round((i0 - 50) * 0.24) + (i1 - 50) * 0.02, ratio = std::pow(2.0, semis / 12.0);
            const double win = 0.06 * sr;
            for (int i = 0; i < n; ++i)
            {
                phase = std::fmod(phase + (1.0 - ratio) / win, 1.0); if (phase < 0) phase += 1.0;
                const double other = std::fmod(phase + 0.5, 1.0);
                const float g1 = (float) std::sin(MathConstants<double>::pi * phase), g2 = (float) std::sin(MathConstants<double>::pi * other);
                for (int x = 0; x < 2; ++x)
                {
                    const float dry = io[x][i];
                    buf.setSample(x, w, dry);
                    const float wet = read(x, 2.0 + phase * win) * g1 * g1 + read(x, 2.0 + other * win) * g2 * g2;
                    io[x][i] = dry + c * (wet - dry);
                }
                advance();
            }
        }
    }
};
