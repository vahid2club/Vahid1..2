// Built-in sampler: one instrument per pitched part, played by the internal synth's voices.
enum SmpParam { S_GAIN, S_PAN, S_COARSE, S_FINE, S_TRACK, S_ATTACK, S_DECAY, S_SUSTAIN, S_RELEASE, S_CUTOFF, S_RES, S_ENVAMT, S_ENVDEC, S_START, S_LOOP, S_MONO /* 0 poly, 1 retrigger, 2 legato */,
                S_HOLD, S_DECLICK, S_SPIKE, S_DRIVE, S_VELTRK, S_SPREAD, S_RANDOM, S_KTRK, S_PSPEED, S_PSYNC, S_VOICES,
                S_VSRC, S_VSPD, S_VDPT, S_BMIN, S_BMAX, S_BSPD, S_LFO /* four times L_COUNT */, S_MUTE = S_LFO + 36, S_SOLO, S_FATK, S_FSUS, S_FREL, S_FVEL, S_COUNT };
enum { L_SHAPE, L_TARGET, L_SPD, L_DPT, L_GRAN, L_SMOOTH, L_OFFSET, L_SYNC, L_TRIG, L_COUNT };
struct SmpRange { const char* name; int lo, hi, def; };
static const SmpRange smpRange[S_COUNT] = { { "GAIN", 0, 100, 80 }, { "PAN", -100, 100, 0 }, { "COARSE st", -36, 36, 0 }, { "FINE ct", -100, 100, 0 }, { "KEY TRACK", 0, 100, 100 },
    { "ATTACK ms", 0, 4000, 2 }, { "DECAY ms", 5, 8000, 600 }, { "SUSTAIN", 0, 100, 100 }, { "RELEASE ms", 5, 8000, 150 },
    { "CUTOFF", 0, 100, 100 }, { "RESO", 0, 100, 0 }, { "ENV AMT", -100, 100, 0 }, { "ENV DEC ms", 5, 4000, 300 }, { "START %", 0, 95, 0 }, { "LOOP", 0, 1, 0 }, { "Mode", 0, 2, 0 },
    { "Hld", 0, 4000, 0 }, { "Dclk", 0, 50, 0 }, { "Spk", 0, 100, 0 }, { "Drv", 0, 100, 0 }, { "Vltrk", 0, 100, 100 }, { "Sprd", 0, 100, 0 }, { "Rnd", 0, 100, 0 }, { "Ktrk", -100, 100, 0 },
    { "Spd", 0, 100, 0 }, { "Sync", 0, 1, 0 }, { "Voices", 1, 64, 32 }, { "Source", 0, 3, 1 }, { "Spd", 0, 100, 50 }, { "Dpt", 0, 100, 30 }, { "Min", -24, 0, -2 }, { "Max", 0, 24, 2 }, { "Spd", 0, 100, 0 },
    { "Shape", 0, 4, 0 }, { "Target", 0, 4, 0 }, { "Spd", 0, 100, 50 }, { "Dpt", 0, 100, 50 }, { "Gran", 0, 100, 0 }, { "Smth", 0, 100, 0 }, { "Off", 0, 100, 0 }, { "Sync", 0, 1, 0 }, { "Trig", 0, 1, 1 },
    { "Shape", 0, 4, 0 }, { "Target", 0, 4, 0 }, { "Spd", 0, 100, 50 }, { "Dpt", 0, 100, 50 }, { "Gran", 0, 100, 0 }, { "Smth", 0, 100, 0 }, { "Off", 0, 100, 0 }, { "Sync", 0, 1, 0 }, { "Trig", 0, 1, 1 },
    { "Shape", 0, 4, 0 }, { "Target", 0, 4, 0 }, { "Spd", 0, 100, 50 }, { "Dpt", 0, 100, 50 }, { "Gran", 0, 100, 0 }, { "Smth", 0, 100, 0 }, { "Off", 0, 100, 0 }, { "Sync", 0, 1, 0 }, { "Trig", 0, 1, 1 },
    { "Shape", 0, 4, 0 }, { "Target", 0, 4, 0 }, { "Spd", 0, 100, 50 }, { "Dpt", 0, 100, 50 }, { "Gran", 0, 100, 0 }, { "Smth", 0, 100, 0 }, { "Off", 0, 100, 0 }, { "Sync", 0, 1, 0 }, { "Trig", 0, 1, 1 },
    { "M", 0, 1, 0 }, { "S", 0, 1, 0 }, { "Atk", 0, 4000, 0 }, { "Sus", 0, 100, 0 }, { "Rel", 5, 8000, 150 }, { "Vel", 0, 100, 0 } };
static const char* const zoneName[8] = { "ROOT", "KEY LOW", "KEY HIGH", "VEL LOW", "VEL HIGH", "VOL dB", "PAN", "FINE ct" };

// articulations: the bass ones are in the order of the Bass section's list
static const char* const bassArt[] = { "Alternate", "Middle", "Index", "Ghost", "Harmonic", "Perc right", "Tapping", "Slap", "Pop", "Ghost slap", "Perc left" };
static const char* const guitarArt[] = { "Sustain", "Down stroke", "Up stroke", "Palm mute", "Up mute", "Harmonic", "Slap", "Pop", "Scratch", "Slide in" };
enum { FAM_PLAIN, FAM_BASS, FAM_GUITAR };
inline int artCount(int family) { return family == FAM_BASS ? 11 : family == FAM_GUITAR ? 10 : 1; }
inline const char* artName(int family, int i) { return family == FAM_BASS ? bassArt[i] : family == FAM_GUITAR ? guitarArt[i] : "Sustain"; }
inline int artFromName(int family, const String& name)   // -1 = the file name does not say
{
    const auto t = StringArray::fromTokens(name.toLowerCase(), " _-.()", "");
    auto has = [&t](const char* w) { return t.contains(w); };
    const bool mute = has("mute") || has("muted") || has("palm") || has("pm"), harm = has("harm") || has("harmonic") || has("harmonics");
    if (family == FAM_BASS)
        return has("ghost") ? (has("slap") ? 9 : 3) : has("slap") ? 7 : has("pop") ? 8 : harm ? 4 : has("tap") || has("tapping") ? 6
             : has("perc") ? (has("left") ? 10 : 5) : has("middle") ? 1 : has("index") ? 2 : has("alternate") || has("sus") ? 0 : -1;
    if (family == FAM_GUITAR)
    {
        const bool up = has("up") || has("upstroke");
        return has("upmute") || (up && mute) ? 4 : mute ? 3 : up ? 2 : has("down") || has("downstroke") ? 1 : harm ? 5 : has("slap") ? 6 : has("pop") ? 7
             : has("scratch") ? 8 : has("slide") ? 9 : has("sus") || has("sustain") || has("open") ? 0 : -1;
    }
    return -1;
}

// per-sample edit settings (positions are 0..10000 of the file)
struct Edit
{
    std::atomic<int> start { 0 }, end { 10000 }, loopStart { 0 }, loopEnd { 10000 }, loopMode { 0 }, crossfade { 0 },
        transpose { 0 }, detune { 0 }, gain { 0 }, pan { 0 }, fadeIn { 0 }, fadeOut { 1 },
        filter { 0 }, freq { 80 }, res { 10 }, velSens { 45 }, reverse { 0 }, gate { 0 },
        fit { 0 }, bpm { 0 }, len { 0 },   // fit to tempo; bpm = tempo of the file in tenths; len = playLengths
        quant { 0 }, choke { 0 };   // arranger pads only: quant 0 = join at the song position, 1 = next beat, 2 = next bar
    int velDefault = 45;   // drum rack pads follow the velocity fully (100)
    std::array<std::atomic<int>*, 23> all() { return { &start, &end, &loopStart, &loopEnd, &loopMode, &crossfade, &transpose, &detune, &gain, &pan,
                                                       &fadeIn, &fadeOut, &filter, &freq, &res, &velSens, &reverse, &gate, &fit, &bpm, &len, &quant, &choke }; }
    String save() { StringArray v; for (auto* p : all()) v.add(String(p->load())); return v.joinIntoString(" "); }
    void restore(const String& t)   // empty = defaults
    {
        Edit def; def.velSens = velDefault; const auto v = StringArray::fromTokens(t, false); auto a = all(), d = def.all();
        for (size_t i = 0; i < a.size(); ++i) a[i]->store((int) i < v.size() ? v[(int) i].getIntValue() : d[i]->load());
    }
};
struct SampleSlot
{
    AudioBuffer<float> audio; double rate = 44100; String path;
    AudioBuffer<float> fitted;   // "audio" stretched to the project tempo (empty = not used)
    CriticalSection build;       // message side: loading and stretching
    int version = 0, builtVersion = -1; double builtRatio = 1.0;
    const AudioBuffer<float>& data() const { return fitted.getNumSamples() > 0 ? fitted : audio; }
    std::atomic<int> mode { 0 }, volume { 80 }, command { 0 };   // command: 1 start, 2 stop
    std::atomic<bool> playing { false }, loaded { false }, waiting { false };   // waiting = armed for the next beat / bar
    Edit ed; std::atomic<int> velocity { 127 }; bool drum = false; double dir = 1, age = 0; float z1[2] {}, z2[2] {};
    double pos = 0, played = 0; int left = 0; float fade = 1.0f; bool stopping = false; double lastPhase = 0; int since = 1 << 30;   // audio thread
};
struct SampleSet
{
    struct Zone
    {
        SampleSlot s; String name, path;   // s = audio + the same edit settings as a drum pad
        std::atomic<int> m[9] {};   // the mapping, in the order of zoneName, then the articulation
        bool has(int note, int vel) const { return note >= m[1] && note <= m[2] && vel >= m[3] && vel <= m[4]; }
    };
    std::vector<std::unique_ptr<Zone>> zones;
    Zone* pick(int note, int vel, int art) const
    {
        for (auto& z : zones) if (z->m[8] == art && z->has(note, vel)) return z.get();
        return nullptr;
    }
};

// the effects of one layer; built only for layers that use them
struct LayerFx
{
    static constexpr int SLOTS = 3;
    FxSlot slot[SLOTS];
    AudioBuffer<float> buf;   // what the layer's voices play this block
    void prepare(double sr, int block) { for (auto& s : slot) s.prepare(sr); buf.setSize(2, jmax(block, 8192)); buf.clear(); }
    bool any() const { return slot[0].type.load() != 0 || slot[1].type.load() != 0 || slot[2].type.load() != 0; }
};

struct Sampler
{
    std::atomic<int> p[S_COUNT];
    StringArray files;                   // message thread
    std::atomic<double> tempo { 120.0 };
    int last = -1;   // audio thread: the note a glide starts from
    int family = FAM_PLAIN;
    std::map<String, String> mapping;    // per file: hand-made zone settings
    SpinLock lock;
    std::shared_ptr<SampleSet> set;
    std::vector<std::shared_ptr<SampleSet>> keep;   // so that the audio thread never frees a sample
    Sampler() { for (int i = 0; i < S_COUNT; ++i) p[i] = smpRange[i].def; }

    std::shared_ptr<SampleSet> get() { const SpinLock::ScopedTryLockType l(lock); return l.isLocked() ? set : nullptr; }
    static int rootFromName(const String& n)   // "Oud_C3", "ney F#2"; middle C = C3; no note in the name = C3
    {
        for (int i = n.length() - 2; i >= 0; --i)
        {
            const int letter = String("C D EF G A B").indexOfChar(CharacterFunctions::toUpperCase(n[i]));
            if (letter < 0 || n[i] == ' ' || (i > 0 && CharacterFunctions::isLetter(n[i - 1]))) continue;
            int k = i + 1, acc = 0;
            if (n[k] == '#') { acc = 1; ++k; } else if (n[k] == 'b') { acc = -1; ++k; }
            const bool minus = n[k] == '-'; if (minus) ++k;
            if (!CharacterFunctions::isDigit(n[k]) || CharacterFunctions::isDigit(n[k + 1])) continue;
            const int octave = (int) (n[k] - '0') * (minus ? -1 : 1);
            return jlimit(0, 127, (octave + 2) * 12 + letter + acc);
        }
        return 60;
    }
    void load(const StringArray& paths, int unnamed = 0)   // unnamed = articulation of files whose name has none
    {
        saveZones();
        AudioFormatManager fm; fm.registerBasicFormats();
        auto next = std::make_shared<SampleSet>();
        for (auto& path : paths)
        {
            std::unique_ptr<AudioFormatReader> r(fm.createReaderFor(File(path)));
            const File file(path);
            if (r == nullptr || r->lengthInSamples < 64 || r->lengthInSamples > r->sampleRate * 30) continue;
            const int len = (int) r->lengthInSamples;
            AudioBuffer<float> b(2, len); r->read(&b, 0, len, 0, true, true);
            auto z = std::make_unique<SampleSet::Zone>();
            z->s.rate = r->sampleRate; z->s.path = path; z->path = path; z->name = File(path).getFileNameWithoutExtension(); z->m[0] = rootFromName(z->name);
            const int named = artFromName(family, z->name);
            z->m[8] = family == FAM_PLAIN ? 0 : named >= 0 ? named : unnamed;
            if (const auto it = mapping.find(path); it != mapping.end())
                if (const auto t = StringArray::fromTokens(it->second, false); t.size() > 8) z->m[8] = jlimit(0, artCount(family) - 1, t[8].getIntValue());
            z->s.audio = std::move(b); z->s.loaded = true; z->s.volume = 100;
            z->s.ed.velDefault = z->s.ed.velSens = 100; z->s.ed.gate = 1;   // notes are held by default
            z->s.ed.bpm = roundToInt(bpmFromName(file) * 10);
            applyEdit(*z);
            next->zones.push_back(std::move(z));
        }
        files = paths;   // a file that is missing today stays in the project
        auto& zs = next->zones;
        std::sort(zs.begin(), zs.end(), [](const auto& a, const auto& b) { return a->m[8] != b->m[8] ? a->m[8] < b->m[8] : a->m[0] != b->m[0] ? a->m[0] < b->m[0] : a->name.compareNatural(b->name) < 0; });
        // automatic mapping, per articulation: keys split between roots, files on the same root become velocity layers
        for (size_t i = 0, j; i < zs.size(); i = j)
        {
            const int root = zs[i]->m[0];
            const int art = zs[i]->m[8];
            for (j = i; j < zs.size() && zs[j]->m[0] == root && zs[j]->m[8] == art; ++j) {}
            const int lo = i == 0 || zs[i - 1]->m[8] != art ? 0 : (zs[i - 1]->m[0] + root) / 2 + 1, hi = j == zs.size() || zs[j]->m[8] != art ? 127 : (root + zs[j]->m[0]) / 2, n = (int) (j - i);
            for (int k = 0; k < n; ++k) { auto& z = *zs[i + (size_t) k]; z.m[1] = lo; z.m[2] = hi; z.m[3] = 1 + k * 127 / n; z.m[4] = (k + 1) * 127 / n; }
        }
        applyZones(*next);
        auto made = next->zones.empty() ? nullptr : next;
        keep.erase(std::remove_if(keep.begin(), keep.end(), [](const auto& s) { return s.use_count() == 1; }), keep.end());
        if (made != nullptr) keep.push_back(made);
        const SpinLock::ScopedLockType l(lock); set = made;
    }
    void applyZones(SampleSet& s)
    {
        for (auto& z : s.zones)
            if (const auto it = mapping.find(z->path); it != mapping.end())
            {
                const auto t = StringArray::fromTokens(it->second, false);
                for (int i = 0; i < 9 && i < t.size(); ++i) z->m[i] = t[i].getIntValue();
                applyEdit(*z);
            }
    }
    void applyEdit(SampleSet::Zone& z)   // after the 9 mapping numbers: the edit settings, then the volume
    {
        const auto it = mapping.find(z.path);
        if (it == mapping.end()) return;
        auto t = StringArray::fromTokens(it->second, false);
        if (t.size() < 11) return;
        z.s.volume = t[t.size() - 1].getIntValue();
        t.remove(t.size() - 1); t.removeRange(0, 9);
        z.s.ed.restore(t.joinIntoString(" "));
    }
    String saveZones()
    {
        if (set != nullptr) for (auto& z : set->zones) { StringArray t; for (auto& v : z->m) t.add(String(v.load())); t.add(z->s.ed.save()); t.add(String(z->s.volume.load())); mapping[z->path] = t.joinIntoString(" "); }
        StringArray lines; for (auto& path : files) if (mapping.count(path)) lines.add(path + "|" + mapping[path]);
        return lines.joinIntoString("\n");
    }
    void restoreZones(const String& text)
    {
        mapping.clear();
        for (auto& line : StringArray::fromLines(text)) if (line.containsChar('|')) mapping[line.upToLastOccurrenceOf("|", false, false)] = line.fromLastOccurrenceOf("|", false, false);
        if (set != nullptr) applyZones(*set);
    }
    std::unique_ptr<LayerFx> ownFx;
    std::atomic<LayerFx*> fx { nullptr };
    std::atomic<float> meter { 0.0f };
    LayerFx& needFx(double sr, int block)   // message thread
    {
        if (ownFx == nullptr) { ownFx = std::make_unique<LayerFx>(); ownFx->prepare(sr, block); fx = ownFx.get(); }
        return *ownFx;
    }
    String saveFx() const
    {
        if (ownFx == nullptr || !ownFx->any()) return {};
        StringArray t;
        for (auto& s : ownFx->slot) for (int x : { s.type.load(), s.on.load(), s.p[0].load(), s.p[1].load(), s.p[2].load() }) t.add(String(x));
        return t.joinIntoString(" ");
    }
    void restoreFx(const String& text, double sr, int block)
    {
        const auto t = StringArray::fromTokens(text, false);
        if (t.size() < LayerFx::SLOTS * 5) { if (ownFx != nullptr) for (auto& s : ownFx->slot) s.type = 0; return; }
        int i = 0;
        for (auto& s : needFx(sr, block).slot)
        {
            const int type = jlimit(0, FX_COUNT, t[i++].getIntValue()); s.on = t[i++].getIntValue();
            for (auto& v : s.p) v = jlimit(0, 100, t[i++].getIntValue());
            s.type = type;
        }
    }
    void copyFrom(Sampler& o)   // message thread: used when a layer is removed
    {
        const auto zonesText = o.saveZones();
        restore(o.save()); mapping = o.mapping; load(o.files); restoreZones(zonesText);
        if (o.ownFx != nullptr) restoreFx(o.saveFx(), fxRate, fxBlock); else if (ownFx != nullptr) for (auto& s : ownFx->slot) s.type = 0;
    }
    void reset() { mapping.clear(); load({}); mapping.clear(); restore({}); if (ownFx != nullptr) for (auto& s : ownFx->slot) s.type = 0; }
    double fxRate = 44100; int fxBlock = 8192;
    String save() const { StringArray t; for (auto& v : p) t.add(String(v.load())); return t.joinIntoString(" "); }
    void restore(const String& text)
    {
        const auto t = StringArray::fromTokens(text, false);
        for (int i = 0; i < S_COUNT; ++i) p[i] = t.size() >= 16 && i < t.size() ? jlimit(smpRange[i].lo, smpRange[i].hi, t[i].getIntValue()) : smpRange[i].def;
        if (t.size() == 6)   // the first sampler version: volume, attack, release, tune, cutoff, loop
        { const int to[] = { S_GAIN, S_ATTACK, S_RELEASE, S_COARSE, S_CUTOFF, S_LOOP }; for (int i = 0; i < 6; ++i) p[to[i]] = t[i].getIntValue(); }
    }
};
