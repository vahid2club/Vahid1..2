// Parts, built-in synth and tempo-synced audio loop
enum Part { P_ARP, P_GTR, P_DRUM, P_CHORD, P_BASS, P_LOOP, P_SOLO, P_CL, P_ROLL, PARTS };
struct RollNote { double start = 0, len = 0.25; int pitch = 60, vel = 100; bool mute = false, sel = false; };
static const int partChannel[PARTS] = { 1, 2, 10, 3, 4, 16, 5, 6, 7 };
constexpr int LEADS = 10, LEAD_TONES = 5, HOSTS = PARTS + LEADS - 1;   // ten lead sounds, five built-in tones
static const char* leadSoundName[LEAD_TONES] = { "Synth lead", "Piano", "Organ", "Strings", "Flute" };
static const char* partName[PARTS] = { "ARP", "GUITAR", "DRUM", "CHORD", "BASS", "LOOP", "LEAD", "LOOP MACHINE", "PIANO ROLL" };

struct Synth
{
    enum Kind { Pluck, String_, Pad, Bass, Drum, Lead };
    double bend = 0;   // semitones, lead only
    // one sampler per part, then one for each of the ten lead sounds
    static constexpr int SMP_LEADS = 10, SMP_COUNT = PARTS + SMP_LEADS;
    static constexpr int LAYERS = 4, SMP_TOTAL = SMP_COUNT * LAYERS;
    Sampler smp[SMP_TOTAL];   // layer n of instrument b is smp[b + SMP_COUNT * n]
    std::atomic<int> layers[SMP_COUNT];
    std::atomic<int> leadSlot { 0 }, testPart { -1 };
    std::atomic<float> wheel { 0.0f }, modWheel { 0.0f }, touch { 0.0f };   // from the keyboard: the lead and the tested sampler follow them
    double now = 0;
    float jitter() { return rnd.nextFloat() * 2.0f - 1.0f; }   // -1..1
    int bankOf(int part) const { return part == P_SOLO ? PARTS + jlimit(0, SMP_LEADS - 1, leadSlot.load()) : part; }
    std::atomic<int> scale[12] {};   // cents per key: -50 koron, +50 sori
    std::atomic<int> key { 0 };      // program transpose; the scale moves with it
    struct V { bool active = false, released = false; int part = 0, note = 0, kind = 0, pos = 0, len = 2;
               float vel = 0, env = 0, lp = 0; int art = 0, slide = 0, pan = 64; double from = 0, length = 1; double t = 0, ph = 0, ph2 = 0, freq = 440; std::vector<float> ks;
               std::shared_ptr<SampleSet> set; Sampler* src = nullptr; SampleSet::Zone* zone = nullptr; double at = 0;
               float ic1 = 0, ic2 = 0, g = 0, down = 0, off = 0, fenv = 1, fall = 1; bool decaying = false, cut = false, dead = false; int tick = 0, lift = 0; double dir = 1, age = 0, played = 0; float f1 = 0, f2 = 0;
               bool fdec = true; float frel = 1; float glide = 0, glideStep = 0, bendNow = 0, lfo[4] {}, mPitch = 0, mCut = 0, mVol = 1, rPitch = 0, rGain = 1; int basePan = 64; };
    V v[64];
    double sr = 44100;
    Random rnd;
    Synth()
    {
        for (int i = 0; i < LAYERS; ++i) { smp[P_BASS + SMP_COUNT * i].family = FAM_BASS; smp[P_GTR + SMP_COUNT * i].family = FAM_GUITAR; }
        for (auto& n : layers) n = 1;
    }
    static float lfoWave(int shape, double cycle)   // -1..1
    {
        const double f = cycle - std::floor(cycle);
        if (shape == 1) return (float) (1.0 - 4.0 * std::abs(f - 0.5));
        if (shape == 2) return (float) (2.0 * f - 1.0);
        if (shape == 3) return f < 0.5 ? 1.0f : -1.0f;
        if (shape == 4) { const double h = std::sin(std::floor(cycle) * 12.9898) * 43758.5453; return (float) (2.0 * (h - std::floor(h)) - 1.0); }
        return (float) std::sin(MathConstants<double>::twoPi * f);
    }
    void prepare(double rate, int size = 8192) { block = jmax(size, 8192); for (auto& m : smp) { m.fxRate = rate; m.fxBlock = block; if (m.ownFx != nullptr) m.ownFx->prepare(rate, block); } prepareVoices(rate); }
    void prepareVoices(double rate) { sr = rate; for (auto& x : v) { x.ks.assign((size_t) (rate / 20.0) + 4, 0.0f); x.active = false; } }
    void reset() { for (auto& x : v) x.active = false; }
    // every layer that holds samples sounds; with none, the built-in sound
    void on(int part, int note, int velocity, bool strummed, int art = 0, int slide = 0, double from = 0, double length = 1, int pan = 64)
    {
        bool sampled = false;
        if (part != P_DRUM)
        {
            const int b = bankOf(part), n = jlimit(1, (int) LAYERS, layers[b].load());
            bool solo = false;
            for (int i = 0; i < n; ++i) solo = solo || smp[b + SMP_COUNT * i].p[S_SOLO] != 0;
            for (int i = 0; i < n; ++i)
                if (auto& layer = smp[b + SMP_COUNT * i]; layer.get() != nullptr)
                {
                    sampled = true;   // muted layers stay silent: they don't bring the built-in sound back
                    if (layer.p[S_MUTE] == 0 && (!solo || layer.p[S_SOLO] != 0)) voice(&layer, part, note, velocity, strummed, art, slide, from, length, pan);
                }
        }
        if (!sampled) voice(nullptr, part, note, velocity, strummed, art, slide, from, length, pan);
    }
    int block = 8192;
    void runFx(AudioBuffer<float>* parts, int n, double bpm)   // audio thread, once per block
    {
        for (int i = 0; i < SMP_TOTAL; ++i)
        {
            auto* chain = smp[i].fx.load();
            if (chain == nullptr || !chain->any() || n > chain->buf.getNumSamples()) continue;
            float* L = chain->buf.getWritePointer(0); float* R = chain->buf.getWritePointer(1);
            for (auto& s : chain->slot) s.process(L, R, n, sr, bpm);
            const int b = i % SMP_COUNT, part = b < PARTS ? b : (int) P_SOLO;
            parts[part].addFrom(0, 0, L, n); parts[part].addFrom(1, 0, R, n);
            chain->buf.clear(0, n);
        }
    }
    void voice(Sampler* use, int part, int note, int velocity, bool strummed, int art, int slide, double from, double length, int pan)
    {
        V* x = &v[0];
        for (auto& c : v) { if (!c.active) { x = &c; break; } if (c.t > x->t) x = &c; }
        if (x->ks.empty()) return;
        x->active = true; x->released = false; x->part = part; x->note = note; x->vel = velocity / 127.0f;
        x->art = art; x->slide = slide; x->from = from; x->length = length; x->pan = pan;
        x->t = x->ph = x->ph2 = 0; x->env = slide == 2 ? 1.0f : 0.0f;   // legato: no new attack
        x->lp = 0;
        const int cents = part == P_DRUM ? 0 : scale[((note - key.load()) % 12 + 12) % 12].load();
        x->freq = 440.0 * std::pow(2.0, (note - 69 + cents / 100.0) / 12.0);
        x->src = use != nullptr ? use : &smp[bankOf(part)];   // a held note keeps the sampler it started with
        x->set = use != nullptr ? use->get() : nullptr; x->zone = nullptr; x->at = 0;
        if (x->set != nullptr)
        {
            auto& m = *x->src;
            // the file of this articulation; without one, the plain sound imitates it (short for mutes, an octave up for harmonics)
            const int wanted = m.family == FAM_PLAIN ? 0 : jlimit(0, artCount(m.family) - 1, art);
            x->zone = x->set->pick(note, velocity, wanted); x->dead = false; x->lift = 0;
            if (x->zone == nullptr && m.family == FAM_GUITAR && wanted == 4) x->zone = x->set->pick(note, velocity, 3);
            if (x->zone == nullptr && wanted != 0)
            {
                x->zone = x->set->pick(note, velocity, 0);
                x->dead = m.family == FAM_BASS ? wanted == 3 || wanted == 5 || wanted == 9 || wanted == 10 : wanted == 3 || wanted == 4 || wanted == 8;
                x->lift = wanted == (m.family == FAM_BASS ? 4 : 5) ? 12 : 0;
            }
            if (x->zone == nullptr) { x->active = false; return; }   // no file is mapped there
            x->ic1 = x->ic2 = 0; x->fenv = m.p[S_FATK] > 0 ? 0.0f : 1.0f; x->fdec = m.p[S_FATK] == 0; x->decaying = x->cut = false; x->tick = 0;
            const auto& zs = x->zone->s;
            x->at = zs.data().getNumSamples() * zs.ed.start.load() / 10000.0;
            if (slide == 2) x->at += 0.06 * zs.rate;   // legato: skip the attack
            x->dir = 1; x->age = x->played = 0; x->f1 = x->f2 = 0;
            x->pan = jlimit(0, 127, pan + (m.p[S_PAN] + x->zone->m[6] + zs.ed.pan.load()) * 63 / 100);
            x->basePan = jlimit(0, 127, x->pan + (int) (jitter() * m.p[S_SPREAD] * 0.63f)); x->pan = x->basePan;
            x->rPitch = jitter() * m.p[S_RANDOM] * 0.002f;   // semitones
            x->rGain = Decibels::decibelsToGain(jitter() * m.p[S_RANDOM] * 0.03f + m.p[S_KTRK] / 100.0f * (note - 60) / 2.0f);
            // portamento: from the last note; Sync turns the speed knob into note lengths
            x->glide = x->glideStep = 0;
            if (m.last >= 0 && m.p[S_PSPEED] > 0)
            {
                const double secs = m.p[S_PSYNC] != 0 ? (0.125 * (1 << jmin(4, m.p[S_PSPEED] / 20))) * 60.0 / jmax(20.0, m.tempo.load()) : m.p[S_PSPEED] / 100.0;
                x->glide = (float) (m.last - note); x->glideStep = (float) (std::abs(x->glide) / (secs * sr));
            }
            m.last = note;
            x->mPitch = x->mCut = 0; x->mVol = 1; x->bendNow = 0;
            for (auto& l : x->lfo) l = 0;
            if (const int mode = m.p[S_MONO]; mode != 0)
                for (auto& c : v)
                    if (&c != x && c.active && c.part == part && c.src == x->src)
                    {
                        // legato: a note played over a held one carries its envelope and place on
                        if (mode == 2 && !c.released && c.zone != nullptr)
                        { x->env = c.env; x->decaying = c.decaying; x->t = c.t; if (c.zone == x->zone) { x->at = c.at; x->dir = c.dir; x->age = c.age; } }
                        c.released = c.cut = true;
                    }
            int sounding = 0; V* oldest = nullptr;   // the Voices limit
            for (auto& c : v)
                if (&c != x && c.active && !c.cut && c.src == x->src) { ++sounding; if (oldest == nullptr || c.t > oldest->t) oldest = &c; }
            if (sounding >= m.p[S_VOICES] && oldest != nullptr) oldest->released = oldest->cut = true;
        }
        x->kind = part == P_SOLO || part == P_ROLL ? Lead : part == P_DRUM ? Drum : part == P_BASS ? Bass : part == P_GTR || strummed ? String_ : part == P_CHORD ? Pad : Pluck;
        if (x->zone == nullptr && x->kind == String_)   // Karplus-Strong: a burst of noise in a delay line
        {
            x->len = jlimit(2, (int) x->ks.size() - 1, roundToInt(sr / x->freq)); x->pos = 0;
            float last = 0;
            for (int i = 0; i < x->len; ++i) { last = 0.5f * (last + rnd.nextFloat() * 2 - 1); x->ks[(size_t) i] = last; }
        }
    }
    void off(int part, int note) { for (auto& x : v) if (x.active && x.part == part && x.note == note) x.released = true; }
    void releaseAll() { for (auto& x : v) if (x.part != P_SOLO) x.released = true; }   // live lead notes ring on
    float next(V& x)
    {
        const double dt = 1.0 / sr, tau = MathConstants<double>::twoPi;
        x.t += dt;
        double semi = 0;
        if (x.kind == Bass)
        {
            const double glide = x.slide >= 5 ? 0.06 : x.slide == 3 ? 0.14 : 0.11;
            if (x.slide != 0 && x.slide != 4) semi = x.from * jmax(0.0, 1.0 - x.t / glide);
            if (x.slide == 4) semi = -7.0 * jlimit(0.0, 1.0, (x.t - (x.length - 0.14)) / 0.14);   // slide out
        }
        if (x.zone != nullptr)
        {
            auto& m = *x.src; auto& z = *x.zone;
            const SpinLock::ScopedTryLockType hold(m.lock);   // the stretched copy may be swapped
            if (!hold.isLocked()) return 0;
            auto& e = z.s.ed; const bool oneShot = e.gate.load() == 0;
            if (x.tick++ % 16 == 0)   // the slow things: envelope rates, filter frequency
            {
                auto rate = [&](int ms) { return (float) std::exp(-5.0 * dt / (jmax(5, ms) / 1000.0)); };
                x.down = rate(x.dead ? 130 : m.p[S_DECAY].load()); x.off = rate(x.cut ? 5 : m.p[S_RELEASE].load()); x.fall = rate(m.p[S_ENVDEC]); x.frel = rate(m.p[S_FREL]);
                // the four LFOs
                x.mPitch = x.mCut = 0; x.mVol = 1; float pan = 0;
                for (int k = 0; k < 4; ++k)
                {
                    const auto* l = &m.p[S_LFO + k * L_COUNT];
                    const int target = l[L_TARGET]; if (target == 0) continue;
                    static const double beats[] = { 16, 8, 4, 2, 1, 0.5, 0.25, 0.125 };
                    const double hz = l[L_SYNC] != 0 ? m.tempo.load() / 60.0 / beats[jmin(7, l[L_SPD] * 8 / 101)] : 0.05 * std::pow(400.0, l[L_SPD] / 100.0);
                    const double cycle = (l[L_TRIG] != 0 ? x.t : now / sr) * hz + l[L_OFFSET] / 100.0;
                    float w = lfoWave(l[L_SHAPE], cycle);
                    if (const int gran = l[L_GRAN]; gran > 0) { const float steps = 1.0f + (100 - gran) / 8.0f; w = std::round(w * steps) / steps; }
                    const float keep = (float) std::exp(-16.0 * dt / (l[L_SMOOTH] / 250.0 + 1.0e-5));
                    x.lfo[k] = w + (x.lfo[k] - w) * keep;
                    const float d = x.lfo[k] * l[L_DPT] / 100.0f;
                    if (target == 1) x.mPitch += d * 12.0f;
                    else if (target == 2) x.mCut += d * 50.0f;
                    else if (target == 3) x.mVol *= jmax(0.0f, 1.0f + d);
                    else pan += d * 63.0f;
                }
                x.pan = jlimit(0, 127, x.basePan + (int) pan);
                // pitch wheel and vibrato
                const bool live = x.part == P_SOLO || x.part == testPart.load();
                const float w = live ? wheel.load() : 0.0f, goal = w >= 0 ? w * m.p[S_BMAX] : -w * m.p[S_BMIN];
                x.bendNow += (goal - x.bendNow) * (float) (1.0 - std::exp(-16.0 * dt / (m.p[S_BSPD] / 200.0 + 0.001)));
                x.mPitch += x.bendNow;
                const int source = m.p[S_VSRC];
                const float amount = source == 3 ? 1.0f : !live ? 0.0f : source == 1 ? modWheel.load() : source == 2 ? touch.load() : 0.0f;
                if (amount > 0) x.mPitch += amount * m.p[S_VDPT] / 100.0f * (float) std::sin(MathConstants<double>::twoPi * x.t * (0.5 + m.p[S_VSPD] * 0.11));
                const double c = jlimit(0.0, 1.0, (m.p[S_CUTOFF] + m.p[S_ENVAMT] * x.fenv + x.mCut - m.p[S_FVEL] * (1.0f - x.vel) * 0.6f) / 100.0);
                x.g = (float) std::tan(MathConstants<double>::pi * jmin(0.45 * sr, 30.0 * std::pow(600.0, c)) / sr);
            }
            if (x.released) x.fenv *= x.frel;
            else if (!x.fdec) { if ((x.fenv += (float) (dt / (jmax(1, m.p[S_FATK].load()) / 1000.0))) >= 1.0f) { x.fenv = 1.0f; x.fdec = true; } }
            else { const float f = m.p[S_FSUS] / 100.0f; x.fenv = f + (x.fenv - f) * x.fall; }
            if (x.released && (!oneShot || x.cut || e.loopMode.load() != 0)) x.env *= x.off;   // a loop always needs the note-off
            else if (x.decaying) { const float s = x.dead ? 0.0f : m.p[S_SUSTAIN] / 100.0f; x.env = s + (x.env - s) * x.down; }
            else if ((x.env += (float) (dt / (jmax(2, m.p[S_ATTACK].load()) / 1000.0))) >= 1.0f) { x.env = 1.0f; if (x.t >= (m.p[S_ATTACK] + m.p[S_HOLD]) / 1000.0) x.decaying = true; }
            const auto& buf = z.s.data(); const int len = buf.getNumSamples();
            const double from = len * (e.start.load() / 10000.0), to = jmax(from + 1.0, len * (e.end.load() / 10000.0));
            const double ls = jlimit(from, to, len * (e.loopStart.load() / 10000.0)), le = jlimit(ls, to, len * (e.loopEnd.load() / 10000.0));
            const int loop = le - ls > 32 ? e.loopMode.load() : 0; const bool rev = e.reverse.load() != 0;
            const double length = lengthQuarters(e.len.load(), 1.0, 4.0) * 60.0 / jmax(20.0, m.tempo.load());   // seconds
            if (((x.released || x.decaying) && x.env <= 0.001f) || (loop == 0 && x.at >= to) || (length > 0 && x.t >= length)) { x.active = false; return 0; }
            auto read = [&](double p)
            {
                const int i = jlimit(0, len - 1, (int) p), j = jmin(i + 1, len - 1); const float f = (float) jlimit(0.0, 1.0, p - i);
                const int a1 = rev ? len - 1 - i : i, a2 = rev ? len - 1 - j : j;
                return 0.5f * ((buf.getSample(0, a1) + buf.getSample(1, a1)) * (1 - f) + (buf.getSample(0, a2) + buf.getSample(1, a2)) * f);
            };
            float in = read(x.at);
            const double xf = loop == 1 ? jmin(e.crossfade.load() * 0.001 * z.s.rate, ls, le - ls) : 0.0;
            if (xf > 1 && x.at > le - xf) { const float k = (float) jlimit(0.0, 1.0, (x.at - (le - xf)) / xf); in = in * (1 - k) + read(x.at - (le - ls)) * k; }
            semi += x.mPitch + x.rPitch + x.glide;
            x.glide = x.glide > 0 ? jmax(0.0f, x.glide - x.glideStep) : jmin(0.0f, x.glide + x.glideStep);
            if (x.part == P_GTR && x.slide == 2) semi += x.from * jmax(0.0, 1.0 - x.t / 0.08);   // guitar legato glide
            semi += x.lift;
            // the played pitch, measured from the zone's root, then scaled by key tracking
            const double away = 69 + 12.0 * std::log2(x.freq / 440.0) - z.m[0] + semi;
            x.at += x.dir * z.s.rate * dt * std::pow(2.0, (away * m.p[S_TRACK] / 100.0 + m.p[S_COARSE] + e.transpose + (m.p[S_FINE] + z.m[7] + e.detune) / 100.0) / 12.0);
            x.age += dt;
            if (loop == 1) { while (x.at >= le) x.at -= le - ls; }
            else if (loop == 2)
            {
                if (x.dir > 0 && x.at >= le) { x.at = le; x.dir = -1; }
                else if (x.dir < 0 && x.at <= ls) { x.at = ls; x.dir = 1; }
            }
            float out = in;
            auto lowHigh = [](float v, float g, float k, float& s1, float& s2, bool high)
            {
                const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, v3 = v - s2;
                const float v1 = a1 * s1 + a2 * v3, v2 = s2 + a2 * s1 + g * a2 * v3;
                s1 = 2 * v1 - s1; s2 = 2 * v2 - s2; return high ? v - k * v1 - v2 : v2;
            };
            if (m.p[S_CUTOFF] < 100 || m.p[S_RES] > 0 || m.p[S_ENVAMT] != 0 || x.mCut < 0 || m.p[S_FVEL] > 0)   // the instrument's low-pass
                out = lowHigh(out, x.g, 2.0f - 1.9f * m.p[S_RES] / 100.0f, x.ic1, x.ic2, false);
            if (const int type = e.filter.load(); type != 0)   // this sample's own filter
                out = lowHigh(out, (float) std::tan(MathConstants<double>::pi * jmin(sr * 0.45, 30.0 * std::pow(600.0, e.freq.load() / 100.0)) / sr),
                              2.0f - 1.9f * e.res.load() / 100.0f, x.f1, x.f2, type == 2);
            if (const int fi = e.fadeIn.load(); fi > 0) out *= (float) jmin(1.0, x.age / (fi * 0.001));
            if (const int fo = e.fadeOut.load(); fo > 0 && loop == 0) out *= (float) jlimit(0.0, 1.0, (to - x.at) / (fo * 0.001 * z.s.rate));
            const float vs = e.velSens.load() / 100.0f * m.p[S_VELTRK] / 100.0f;
            if (const int drive = m.p[S_DRIVE]; drive > 0) { const float k = 1.0f + drive * 0.09f; out = std::tanh(out * k) / std::tanh(k); }
            if (const int dc = m.p[S_DECLICK]; dc > 0) out *= (float) jmin(1.0, x.age / (dc * 0.001));
            if (const int spike = m.p[S_SPIKE]; spike > 0 && x.age < 0.2) out *= 1.0f + spike / 50.0f * (float) std::exp(-x.age / 0.03);
            return out * x.mVol * x.rGain * x.env * (1.0f - vs + vs * x.vel) * m.p[S_GAIN] / 25.0f * z.s.volume / 100.0f
                   * Decibels::decibelsToGain((float) z.m[5] + e.gain.load() / 10.0f);
        }
        if (x.kind == Lead) semi = bend + (x.art == 0 || x.art == 4 ? 0.22 : 0.0) * std::sin(tau * 5.5 * x.t) * jlimit(0.0, 1.0, (x.t - 0.35) * 3.0);
        x.ph = std::fmod(x.ph + x.freq * (semi != 0 ? std::pow(2.0, semi / 12.0) : 1.0) * dt, 1.0); x.ph2 = std::fmod(x.ph2 + x.freq * 1.006 * dt, 1.0);
        float s = 0;
        if (x.kind == Drum)
        {
            const float noise = rnd.nextFloat() * 2 - 1;
            const int n = x.note;
            double decay = 0.08;
            x.lp += 0.45f * (noise - x.lp);
            const float high = noise - x.lp;
            if (n == 35 || n == 36) { decay = 0.16; s = (float) std::sin(tau * (48 * x.t + 3.2 * (1 - std::exp(-x.t * 32)))) * 1.6f; }
            else if (n >= 38 && n <= 40) { decay = 0.11; s = noise * 0.7f + (float) std::sin(tau * 185 * x.t) * 0.6f; }
            else if (n == 42 || n == 44) { decay = 0.035; s = high; }
            else if (n == 46) { decay = 0.22; s = high; }
            else if (n == 49 || n == 51 || n == 52 || n == 55 || n == 57 || n == 59) { decay = 0.6; s = high * 0.8f; }
            else if (n >= 41 && n <= 50) { decay = 0.18; s = (float) std::sin(tau * (70 + (n - 41) * 14) * x.t); }
            else s = (float) std::sin(tau * x.freq * x.t);
            const float e = (float) std::exp(-x.t / decay);
            if (e < 0.002f) x.active = false;
            return s * e * x.vel;
        }
        const bool soft = x.kind == Pad || (x.kind == Lead && x.art == 3);
        const float attack = soft ? 0.12f : x.kind == Lead && x.art == 4 ? 0.04f : 0.003f, release = soft ? 0.3f : x.kind == Lead && x.art == 1 ? 0.18f : x.kind == String_ ? 0.09f : 0.05f;
        if (x.released) x.env -= (float) (dt / release) * jmax(x.env, 0.05f) * 3.0f;
        else x.env = jmin(1.0f, x.env + (float) dt / attack);
        if (x.released && x.env <= 0.001f) { x.active = false; return 0; }
        if (x.kind == String_)
        {
            const int nx = (x.pos + 1) % x.len;
            s = x.ks[(size_t) x.pos];
            x.ks[(size_t) x.pos] = 0.498f * (s + x.ks[(size_t) nx]);
            x.pos = nx; s *= 1.4f;
            if (x.t > 8) x.active = false;
        }
        else if (x.kind == Pad)
        {
            x.lp += 0.12f * ((float) (x.ph + x.ph2 - 1.0) - x.lp);
            s = x.lp * 0.8f;
        }
        else if (x.kind == Bass)
        {
            // 0 alternate, 1 middle, 2 index, 3 ghost, 4 harmonic, 5 perc right, 6 tapping, 7 slap, 8 pop, 9 ghost slap, 10 perc left
            static const float tone[] = { 0.07f, 0.055f, 0.095f, 0.05f, 0.02f, 0.12f, 0.2f, 0.32f, 0.5f, 0.3f, 0.08f };
            const float noise = rnd.nextFloat() * 2 - 1, saw = (float) (2 * x.ph - 1), sine = (float) std::sin(tau * x.ph);
            x.lp += tone[jlimit(0, 10, x.art)] * (saw - x.lp);
            auto fall = [&](double time) { return (float) std::exp(-x.t / time); };
            switch (x.art)
            {
                case 3:  s = (sine * 0.5f + noise * 0.25f) * fall(0.06); break;
                case 4:  s = sine * 0.8f * fall(1.2); break;
                case 5:  s = noise * fall(0.015) + sine * 0.6f * fall(0.12); break;
                case 6:  s = sine * 0.6f + x.lp * 0.7f * fall(0.35); break;
                case 7:  s = sine * 0.6f + x.lp * 1.1f * fall(0.25) + noise * 0.8f * fall(0.008); break;
                case 8:  s = sine * 0.35f + x.lp * 1.2f * fall(0.18) + noise * 0.9f * fall(0.006); break;
                case 9:  s = (noise * 0.6f + x.lp) * fall(0.035); break;
                case 10: s = noise * 0.35f * fall(0.03) + sine * fall(0.05); break;
                default: s = sine * 0.9f + x.lp * 0.5f; break;
            }
        }
        else if (x.kind == Lead)
        {
            const double w = tau * x.ph;
            if (x.art == 1)   // piano
                s = (float) ((std::sin(w) + 0.5 * std::sin(2 * w) * std::exp(-x.t * 2.0) + 0.3 * std::sin(3 * w) * std::exp(-x.t * 4.0)) * std::exp(-x.t * 0.9) * 0.75);
            else if (x.art == 2) s = (float) ((std::sin(w) + 0.6 * std::sin(2 * w) + 0.35 * std::sin(4 * w)) * 0.5);   // organ
            else if (x.art == 3) { x.lp += 0.14f * ((float) (x.ph + x.ph2 - 1.0) - x.lp); s = x.lp * 0.9f; }   // strings
            else if (x.art == 4) s = (float) (std::sin(w) + 0.12 * std::sin(2 * w)) * 0.75f + (rnd.nextFloat() - 0.5f) * 0.07f;   // flute
            else
            {
                x.lp += 0.28f * ((float) (2 * x.ph - 1) * 0.7f + (x.ph < 0.5 ? 0.3f : -0.3f) - x.lp);
                s = x.lp;
            }
        }
        else s = (float) (4 * std::abs(x.ph - 0.5) - 1) * (float) std::exp(-x.t * 2.5);
        return s * x.env * x.vel;
    }
    void render(float* left, float* right, int at)   // one stereo sum per part; the mixer does the rest
    { ++now;
        for (int p = 0; p < PARTS; ++p) left[p] = right[p] = 0;
        for (auto& x : v) if (x.active)
        {
            const float s = next(x) * 0.224f;
            const float l = s * (x.pan <= 64 ? 1.0f : (127 - x.pan) / 63.0f), r = s * (x.pan >= 64 ? 1.0f : x.pan / 64.0f);
            if (x.zone != nullptr)
            {
                if (const float a = std::abs(s); a > x.src->meter.load(std::memory_order_relaxed)) x.src->meter.store(a, std::memory_order_relaxed);
                if (auto* chain = x.src->fx.load(); chain != nullptr && chain->any() && at < chain->buf.getNumSamples())
                { chain->buf.addSample(0, at, l); chain->buf.addSample(1, at, r); continue; }
            }
            left[x.part] += l; right[x.part] += r;
        }
    }
};

struct LoopTrack
{
    AudioBuffer<float> source, ready;   // ready = stretched to the project tempo
    double sourceRate = 44100, builtBpm = 0, builtRate = 0;
    int builtBeats = 0;
    std::atomic<int> beats { 8 }, playLen { 0 }, fileBpm { 0 }, start { 0 }, end { 10000 }, gain { 0 }, pitch { 0 }, pan { 0 }, reverse { 0 }, warp { 1 };   // clip editor
    void resetEdit() { start = 0; end = 10000; gain = 0; pitch = 0; pan = 0; reverse = 0; warp = 1; fileBpm = 0; playLen = 0; marks.clear(); }
    std::atomic<bool> changed { false };
    std::atomic<int> shift { 0 };   // the program's transpose (Loop Machine only), on top of the clip's own pitch
    String path;
    SpinLock* guard = nullptr;   // guards "ready"; one lock shared by all loops of the plugin

    bool load(const File& f)
    {
        AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> r(fm.createReaderFor(f));
        if (r == nullptr || r->lengthInSamples < 2048 || r->lengthInSamples > r->sampleRate * 120) return false;
        AudioBuffer<float> b(2, (int) r->lengthInSamples);
        r->read(&b, 0, b.getNumSamples(), 0, true, true);
        source = std::move(b); sourceRate = r->sampleRate; path = f.getFullPathName();
        const double seconds = source.getNumSamples() / sourceRate;
        const double hint = bpmFromName(f);
        int n = 4;
        if (hint > 30 && hint < 300) n = jmax(1, roundToInt(seconds * hint / 60.0));
        else
        {
            while (n * 60.0 / seconds < 70 && n < 256) n *= 2;
            while (n * 60.0 / seconds >= 180 && n > 1) n /= 2;
        }
        resetEdit(); beats = n; changed = true;
        return true;
    }
    void clear()
    {
        const SpinLock::ScopedLockType l(*guard);
        source.setSize(0, 0); ready.setSize(0, 0); path.clear(); marks.clear();
    }
    // ---- warp markers: a hit at "src" (millionths of the trimmed loop) is played at beat "dst" / 1000
    struct Mark { int src, dst; };
    std::vector<Mark> marks;   // message thread only; empty = the loop is stretched evenly
    // the trimmed region, reversed / pitched, exactly n beats long when the file tempo was typed in
    AudioBuffer<float> region(double rate) const
    {
        const int total = source.getNumSamples();
        const int from = jlimit(0, total - 2, (int) ((int64) total * start.load() / 10000));
        const int to = jlimit(from + 2, total, (int) ((int64) total * end.load() / 10000));
        const bool rev = reverse.load() != 0;
        const double step = sourceRate / rate * std::pow(2.0, (pitch.load() + shift.load()) / 12.0);
        const int len = jmax(2, (int) ((to - from) / step));
        AudioBuffer<float> at(2, len);
        for (int c = 0; c < 2; ++c) for (int i = 0; i < len; ++i)
        {
            const double x = i * step; const int k = (int) x; const float f = (float) (x - k);
            auto get = [&](int j) { j = jmin(j, to - from - 1); return source.getSample(c, rev ? to - 1 - j : from + j); };
            at.setSample(c, i, get(k) * (1 - f) + get(k + 1) * f);
        }
        if (const int own = fileBpm.load(); own > 0 && warp.load() != 0)
            at.setSize(2, jlimit(2, (int) (rate * 240), (int) std::llround(beats.load() * 600.0 / own * rate / std::pow(2.0, (pitch.load() + shift.load()) / 12.0))), true, true, false);
        return at;
    }
    double natural(const Mark& m) const { return m.src / 1.0e6 * beats.load(); }   // where the hit is without warping
    // find the hits; grid > 0 moves each one onto the nearest grid line (in beats)
    void findMarks(double grid)
    {
        if (source.getNumSamples() == 0) return;
        const double rate = builtRate > 0 ? builtRate : sourceRate;
        const auto at = region(rate);
        const int len = at.getNumSamples(), n = beats.load();
        std::vector<Mark> found;
        double nearest = 1.0e9;
        for (const int o : findOnsets(at, rate))
        {
            if (at.getMagnitude(o, jmin(len - o, (int) (0.03 * rate))) < 0.05f * at.getMagnitude(0, len)) continue;   // silence
            const Mark m { (int) std::llround(o * 1.0e6 / len), 0 };
            const double where = natural(m), to = grid > 0 ? std::round(where / grid) * grid : where;
            if (to >= n - 1.0e-6) continue;
            const Mark placed { m.src, (int) std::llround(to * 1000) };
            if (!found.empty() && placed.dst <= found.back().dst)   // two hits on one line: the closer one wins
            {
                if (std::abs(where - to) < nearest) { found.back() = placed; nearest = std::abs(where - to); }
                continue;
            }
            found.push_back(placed); nearest = std::abs(where - to);
        }
        marks = std::move(found); warp = 1; changed = true;
    }
    void moveMark(int i, double beat)   // never past its neighbours
    {
        if (i < 0 || i >= (int) marks.size()) return;
        const int lo = i > 0 ? marks[(size_t) i - 1].dst + 20 : 0;
        const int hi = i + 1 < (int) marks.size() ? marks[(size_t) i + 1].dst - 20 : beats.load() * 1000 - 20;
        marks[(size_t) i].dst = jlimit(lo, jmax(lo, hi), (int) std::llround(beat * 1000)); changed = true;
    }
    String saveMarks() const { StringArray v; for (auto& m : marks) v.add(String(m.src) + ":" + String(m.dst)); return v.joinIntoString(" "); }
    void restoreMarks(const String& text)
    {
        marks.clear();
        for (auto& t : StringArray::fromTokens(text, false))
            marks.push_back({ t.upToFirstOccurrenceOf(":", false, false).getIntValue(), t.fromFirstOccurrenceOf(":", false, false).getIntValue() });
        changed = true;
    }
    // every piece between two markers gets its own stretch, so each hit lands exactly on its beat
    AudioBuffer<float> warped(const AudioBuffer<float>& at, int outLen, double rate) const
    {
        const int len = at.getNumSamples(), n = beats.load();
        std::vector<std::pair<int, int>> points;
        if (marks.front().dst > 0) points.push_back({ 0, 0 });
        for (auto& m : marks)
        {
            const int in = (int) (m.src * (double) len / 1.0e6), to = (int) std::llround(m.dst / 1000.0 / n * outLen);
            if (in < len && to < outLen && (points.empty() || (in > points.back().first && to > points.back().second))) points.push_back({ in, to });
        }
        points.push_back({ len, outLen });
        AudioBuffer<float> out(2, outLen); out.clear();
        for (size_t k = 0; k + 1 < points.size(); ++k)
        {
            const int a = points[k].first, b = points[k + 1].first, oa = points[k].second, ob = points[k + 1].second;
            if (b <= a || ob <= oa) continue;
            AudioBuffer<float> piece(2, b - a);
            for (int c = 0; c < 2; ++c) piece.copyFrom(c, 0, at, c, a, b - a);
            const auto done = timeStretch(piece, ob - oa, rate, false);
            for (int c = 0; c < 2; ++c) out.copyFrom(c, oa, done, c, 0, ob - oa);
        }
        return out;
    }
    void update(double bpm, double rate)   // message thread
    {
        if (source.getNumSamples() == 0 || bpm <= 0) return;
        const int n = beats.load();
        if (!changed.exchange(false) && std::abs(bpm - builtBpm) < 0.05 && rate == builtRate && n == builtBeats) return;
        builtBpm = bpm; builtRate = rate; builtBeats = n;
        auto at = region(rate);
        if (const int s = shift.load(); s != 0 && warp.load() == 0)   // unwarped clip: the transpose must not change its speed
            at = timeStretch(at, jlimit(16, (int) (rate * 240), (int) std::llround(at.getNumSamples() * std::pow(2.0, s / 12.0))), rate, false);
        const int outLen = jlimit(2048, (int) (rate * 240), (int) std::llround(n * 60.0 / bpm * rate));
        AudioBuffer<float> out;
        if (warp.load() == 0)   // original speed inside the loop length
        {
            out.setSize(2, outLen); out.clear();
            for (int c = 0; c < 2; ++c) out.copyFrom(c, 0, at, c, 0, jmin(at.getNumSamples(), outLen));
        }
        else out = marks.empty() ? timeStretch(at, outLen, rate, true) : warped(at, outLen, rate);
        out.applyGain(Decibels::decibelsToGain(gain.load() / 10.0f));
        const float side = pan.load() / 100.0f;   // -100 = left, 100 = right
        out.applyGain(0, 0, outLen, jmin(1.0f, 1.0f - side)); out.applyGain(1, 0, outLen, jmin(1.0f, 1.0f + side));
        const SpinLock::ScopedLockType l(*guard);
        std::swap(ready, out);
    }
};
