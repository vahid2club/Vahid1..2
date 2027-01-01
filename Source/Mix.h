// Mixing desk: per-part inserts and sends, reverb and delay returns, master bus
#include "Rack.h"
static const StringArray delayTimes { "1/2", "1/4", "1/8D", "1/8", "1/16",
    "1/1", "1/2D", "1/2T", "1/4D", "1/4T", "1/8T", "1/16D", "1/16T", "1/32" };   // new ones appended: old presets keep their index
static const double delayBeats[] = { 2.0, 1.0, 0.75, 0.5, 0.25, 4.0, 3.0, 4.0 / 3.0, 1.5, 2.0 / 3.0, 1.0 / 3.0, 0.375, 1.0 / 6.0, 0.125 };
constexpr int STRIPS = PARTS + 1;   // the parts, then the master
enum Knob { K_LOW, K_MID, K_HIGH, K_DRIVE, K_COMP, K_PAN, K_REV, K_DLY, KNOBS };

struct MixDesk
{
    std::atomic<int> knob[STRIPS][KNOBS];
    std::atomic<int> revSize { 55 }, revDamp { 50 }, revLevel { 80 }, dlyTime { 2 }, dlyFeed { 35 }, dlyLevel { 80 };
    std::atomic<int> cfType { 0 }, cfCut { 60 }, cfRes { 20 }, flange { 0 }, flRate { 25 }, chorus { 0 }, phaser { 0 }, duck { 0 };
    double beat = 0, beatStep = 0;   // for the tempo-synced side-chain pump
    IIRFilter cFilter[2];
    AudioBuffer<float> mod;
    int modWrite = 0;
    double lfo1 = 0, lfo2 = 0, lfo3 = 0;
    float ap[2][4] {};
    std::atomic<int> ceiling { 0 }, masterVol { 80 }, revPan { 0 }, dlyPan { 0 }, mstPan { 0 };
    std::atomic<float> meter[STRIPS + 2], meterR[STRIPS + 2];   // parts, master, reverb, delay
    static constexpr int RACKS = PARTS + 3, R_REV = PARTS, R_DLY = PARTS + 1, R_MST = PARTS + 2;
    FxSlot rack[RACKS][SLOTS_FX];
    AudioBuffer<float> monoScratch;

    struct Channel { IIRFilter f[3][2]; int set[3] { 999, 999, 999 }; float env = 0; };
    Channel ch[STRIPS];
    AudioBuffer<float> part[PARTS], revBus, dlyBus, line;
    Reverb reverb;
    double sr = 44100;
    int write = 0;
    float limit = 1.0f;

    MixDesk()
    {
        for (auto& s : knob) for (auto& k : s) k = 0;
        for (auto& m : meter) m = 0.0f;
        for (auto& m : meterR) m = 0.0f;
    }
    void prepare(double rate, int size)
    {
        sr = rate;
        for (auto& b : part) b.setSize(2, jmax(size, 8192));
        revBus.setSize(2, jmax(size, 8192)); dlyBus.setSize(2, jmax(size, 8192));
        mod.setSize(4, (int) (rate * 0.06)); mod.clear(); modWrite = 0; for (auto& f : cFilter) f.reset();
        line.setSize(2, (int) (rate * 6.0)); line.clear(); write = 0;
        reverb.setSampleRate(rate); reverb.reset();
        for (auto& c : ch) { for (int b = 0; b < 3; ++b) { c.set[b] = 999; c.f[b][0].reset(); c.f[b][1].reset(); } c.env = 0; }
        limit = 1.0f;
        monoScratch.setSize(1, jmax(size, 8192));
        for (auto& strip : rack) for (auto& slot : strip) slot.prepare(rate);
    }
    void runRack(int r, AudioBuffer<float>& b, double bpm)
    {
        const int n = b.getNumSamples();
        float* L = b.getWritePointer(0);
        float* R = b.getNumChannels() > 1 ? b.getWritePointer(1) : nullptr;
        if (R == nullptr) { monoScratch.setSize(1, n, false, false, true); monoScratch.copyFrom(0, 0, b, 0, 0, n); R = monoScratch.getWritePointer(0); }
        for (auto& slot : rack[r]) slot.process(L, R, n, sr, bpm);
    }
    void begin(int n)
    {
        for (auto& b : part) { b.setSize(2, n, false, false, true); b.clear(); }
        revBus.setSize(2, n, false, false, true); revBus.clear();
        dlyBus.setSize(2, n, false, false, true); dlyBus.clear();
    }
    void inserts(int s, AudioBuffer<float>& b)   // EQ, drive, compressor
    {
        auto& c = ch[s];
        const int n = b.getNumSamples(), channels = jmin(2, b.getNumChannels());
        for (int band = 0; band < 3; ++band)
        {
            const int db = knob[s][K_LOW + band].load();
            if (db != c.set[band])
            {
                const float gain = Decibels::decibelsToGain((float) db);
                const auto co = band == 0 ? IIRCoefficients::makeLowShelf(sr, 150.0, 0.707, gain)
                              : band == 1 ? IIRCoefficients::makePeakFilter(sr, 1000.0, 0.8, gain)
                                          : IIRCoefficients::makeHighShelf(sr, 5000.0, 0.707, gain);
                for (auto& f : c.f[band]) f.setCoefficients(co);
                c.set[band] = db;
            }
            if (db != 0) for (int x = 0; x < channels; ++x) c.f[band][x].processSamples(b.getWritePointer(x), n);
        }
        if (const int d = knob[s][K_DRIVE].load(); d > 0)
        {
            const float g = 1.0f + d * 0.08f, norm = 1.0f / std::tanh(g * 0.7f) * 0.7f;
            for (int x = 0; x < channels; ++x) { auto* p = b.getWritePointer(x); for (int i = 0; i < n; ++i) p[i] = std::tanh(p[i] * g) * norm; }
        }
        if (const int a = knob[s][K_COMP].load(); a > 0)
        {
            const float threshold = -36.0f * a / 100.0f, ratio = 1.0f + 3.0f * a / 100.0f, slope = 1.0f - 1.0f / ratio;
            const float makeup = -threshold * slope * 0.5f;
            const float up = (float) std::exp(-1.0 / (0.008 * sr)), down = (float) std::exp(-1.0 / (0.12 * sr));
            for (int i = 0; i < n; ++i)
            {
                float level = 0;
                for (int x = 0; x < channels; ++x) level = jmax(level, std::abs(b.getSample(x, i)));
                c.env = level + (level > c.env ? up : down) * (c.env - level);
                const float over = Decibels::gainToDecibels(c.env) - threshold;
                const float g = Decibels::decibelsToGain(makeup - (over > 0 ? over * slope : 0.0f));
                for (int x = 0; x < channels; ++x) b.getWritePointer(x)[i] *= g;
            }
        }
    }
    static void balance(AudioBuffer<float>& b, int value)
    {
        const float pan = value / 100.0f;
        b.applyGain(0, 0, b.getNumSamples(), jmin(1.0f, 1.0f - pan));
        if (b.getNumChannels() > 1) b.applyGain(1, 0, b.getNumSamples(), jmin(1.0f, 1.0f + pan));
    }
    void chordEffects(AudioBuffer<float>& b)
    {
        const int n = b.getNumSamples(), size = mod.getNumSamples();
        if (const int type = cfType.load(); type != 0 && size > 0)
        {
            const double hz = 60.0 * std::pow(200.0, cfCut.load() / 100.0), q = 0.7 + cfRes.load() * 0.06;
            const auto co = type == 1 ? IIRCoefficients::makeLowPass(sr, jmin(hz, sr * 0.45), q) : IIRCoefficients::makeHighPass(sr, jmin(hz, sr * 0.45), q);
            for (int c = 0; c < 2; ++c) { cFilter[c].setCoefficients(co); cFilter[c].processSamples(b.getWritePointer(c), n); }
        }
        const float fl = flange.load() / 100.0f, ch = chorus.load() / 100.0f, ph = phaser.load() / 100.0f, sc = duck.load() / 100.0f;
        const double rate = 0.05 + flRate.load() / 100.0 * 2.0, tau = MathConstants<double>::twoPi;
        for (int i = 0; i < n && size > 0; ++i)
        {
            lfo1 = std::fmod(lfo1 + rate / sr, 1.0); lfo2 = std::fmod(lfo2 + 0.8 / sr, 1.0); lfo3 = std::fmod(lfo3 + 0.35 / sr, 1.0);
            for (int c = 0; c < 2; ++c)
            {
                float x = b.getSample(c, i);
                auto tap = [&](int lane, double ms)
                {
                    double pos = modWrite - ms * 0.001 * sr; while (pos < 0) pos += size;
                    const int k = (int) pos % size; const float f = (float) (pos - std::floor(pos));
                    return mod.getSample(lane, k) * (1 - f) + mod.getSample(lane, (k + 1) % size) * f;
                };
                const double side = c * 0.25;
                const float f = tap(c, 1.0 + 3.5 * (0.5 + 0.5 * std::sin(tau * (lfo1 + side))));
                mod.setSample(c, modWrite, x + f * 0.6f * fl);
                x = (x + f * fl) / (1.0f + 0.5f * fl);
                mod.setSample(2 + c, modWrite, x);
                const float d = tap(2 + c, 14.0 + 6.0 * std::sin(tau * (lfo2 + side)));
                x = (x + d * ch) / (1.0f + 0.4f * ch);
                if (ph > 0)
                {
                    const double hz = 300.0 * std::pow(8.0, 0.5 + 0.5 * std::sin(tau * (lfo3 + side)));
                    const float t = (float) std::tan(MathConstants<double>::pi * hz / sr), k = (t - 1) / (t + 1);
                    float y = x;
                    for (int s = 0; s < 4; ++s) { const float out = k * y + ap[c][s]; ap[c][s] = y - k * out; y = out; }
                    x = (x + y * ph) / (1.0f + 0.3f * ph);
                }
                if (sc > 0)
                {
                    double frac = std::fmod(beat + i * beatStep, 1.0); if (frac < 0) frac += 1.0;
                    const float left = (float) (1.0 - jmin(1.0, frac * 1.6));
                    x *= 1.0f - sc * left * left * jmin(1.0f, (float) frac * 40.0f + 0.3f);
                }
                b.setSample(c, i, x);
            }
            modWrite = (modWrite + 1) % size;
        }
    }
    void note(int i, const AudioBuffer<float>& b)
    {
        const int n = b.getNumSamples();
        meter[i] = jmax(b.getMagnitude(0, 0, n), meter[i].load() * 0.85f);
        meterR[i] = jmax(b.getMagnitude(b.getNumChannels() > 1 ? 1 : 0, 0, n), meterR[i].load() * 0.85f);
    }
    void process(AudioBuffer<float>& out, double bpm, const std::atomic<int>* volume)
    {
        const int n = out.getNumSamples();
        out.clear();
        const int outs = jmin(2, out.getNumChannels());
        for (int s = 0; s < PARTS; ++s)
        {
            auto& b = part[s];
            if (s == P_CHORD) chordEffects(b);
            inserts(s, b);
            runRack(s, b, bpm);
            const float gain = volume[s].load() / 80.0f, pan = knob[s][K_PAN].load() / 100.0f;
            b.applyGain(0, 0, n, gain * jmin(1.0f, 1.0f - pan)); b.applyGain(1, 0, n, gain * jmin(1.0f, 1.0f + pan));
            note(s, b);
            for (int x = 0; x < 2; ++x)
            {
                if (x < outs) out.addFrom(x, 0, b, x, 0, n);
                revBus.addFrom(x, 0, b, x, 0, n, knob[s][K_REV].load() / 100.0f);
                dlyBus.addFrom(x, 0, b, x, 0, n, knob[s][K_DLY].load() / 100.0f);
            }
        }
        Reverb::Parameters rp;
        rp.roomSize = revSize.load() / 100.0f; rp.damping = revDamp.load() / 100.0f; rp.wetLevel = 0.5f; rp.dryLevel = 0; rp.width = 1.0f;
        reverb.setParameters(rp);
        reverb.processStereo(revBus.getWritePointer(0), revBus.getWritePointer(1), n);
        runRack(R_REV, revBus, bpm);
        revBus.applyGain(revLevel.load() / 80.0f); balance(revBus, revPan.load());
        note(PARTS + 1, revBus);
        const int size = line.getNumSamples(), delay = jlimit(1, size - 1, (int) (delayBeats[jlimit(0, delayTimes.size() - 1, dlyTime.load())] * 60.0 / jmax(20.0, bpm) * sr));
        const float feed = dlyFeed.load() / 100.0f;
        for (int i = 0; i < n; ++i)
        {
            for (int x = 0; x < 2; ++x)
            {
                const float echo = line.getSample(x, (write - delay + size) % size);
                line.setSample(x, write, dlyBus.getSample(x, i) + echo * feed);
                dlyBus.setSample(x, i, echo * dlyLevel.load() / 80.0f);
            }
            write = (write + 1) % size;
        }
        runRack(R_DLY, dlyBus, bpm);
        balance(dlyBus, dlyPan.load());
        note(PARTS + 2, dlyBus);
        for (int x = 0; x < outs; ++x) { out.addFrom(x, 0, revBus, x, 0, n); out.addFrom(x, 0, dlyBus, x, 0, n); }
        inserts(PARTS, out);
        runRack(R_MST, out, bpm);
        out.applyGain(masterVol.load() / 80.0f); balance(out, mstPan.load());
        const float top = Decibels::decibelsToGain(ceiling.load() - 0.3f), release = (float) std::exp(-1.0 / (0.08 * sr));
        for (int i = 0; i < n; ++i)   // limiter: never above the ceiling
        {
            float level = 0;
            for (int x = 0; x < outs; ++x) level = jmax(level, std::abs(out.getSample(x, i)));
            const float need = level > top ? top / level : 1.0f;
            limit = need < limit ? need : need + release * (limit - need);
            for (int x = 0; x < outs; ++x) out.getWritePointer(x)[i] *= limit;
        }
        note(PARTS, out);
    }
    String saveRack() const
    {
        StringArray v;
        for (auto& strip : rack)
            for (auto& s : strip)
                for (const int x : { s.type.load(), s.on.load(), s.p[0].load(), s.p[1].load(), s.p[2].load() }) v.add(String(x));
        return v.joinIntoString(" ");
    }
    void restoreRack(const String& text)   // empty (old preset) = no inserts
    {
        const auto v = StringArray::fromTokens(text, false);
        int i = 0;
        auto next = [&](int def) { const int x = i < v.size() ? v[i].getIntValue() : def; ++i; return x; };
        for (auto& strip : rack)
            for (auto& s : strip)
            {
                const int type = jlimit(0, FX_COUNT, next(0));
                s.on = next(1);
                for (auto& p : s.p) p = jlimit(0, 100, next(0));
                s.type = type;
            }
    }
    String save() const
    {
        StringArray v;
        for (auto& s : knob) for (auto& k : s) v.add(String(k.load()));
        for (auto* k : { &revSize, &revDamp, &revLevel, &dlyTime, &dlyFeed, &dlyLevel, &ceiling, &masterVol, &revPan, &dlyPan, &mstPan, &cfType, &cfCut, &cfRes, &flange, &flRate, &chorus, &phaser, &duck }) v.add(String(k->load()));
        return v.joinIntoString(" ");
    }
    void restore(const String& text)   // empty (old preset) = flat desk
    {
        const auto v = StringArray::fromTokens(text, false);
        const int def[] = { 55, 50, 80, 2, 35, 80, 0, 80, 0, 0, 0, 0, 60, 20, 0, 25, 0, 0, 0 };
        std::atomic<int>* rest[] = { &revSize, &revDamp, &revLevel, &dlyTime, &dlyFeed, &dlyLevel, &ceiling, &masterVol, &revPan, &dlyPan, &mstPan, &cfType, &cfCut, &cfRes, &flange, &flRate, &chorus, &phaser, &duck };
        int i = 0;
        const bool old = v.size() < STRIPS * KNOBS + 19;
        for (int s = 0; s < STRIPS; ++s)
            for (auto& k : knob[s])
                if (old && s == P_SOLO) k = 0;
                else { k = i < v.size() ? v[i].getIntValue() : 0; ++i; }
        for (int r = 0; r < 19; ++r, ++i) rest[r]->store(i < v.size() ? v[i].getIntValue() : def[r]);
    }
};
