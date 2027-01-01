// One-shot / twice / looping samples: intro, 4 fills, ending, 4 FX pads
struct SampleBank
{
    static constexpr int SLOTS = 14, FIRST_PAD = 6, PAD_COUNT = 8;
    enum { ONCE, TWICE, LOOP };
    using Slot = SampleSlot;
    Slot slot[SLOTS + 1];   // the last one is the file-browser preview
    SpinLock lock;
    static String name(int i) { const char* n[] = { "INTRO", "FILL 1", "FILL 2", "FILL 3", "FILL 4", "ENDING", "PAD 1", "PAD 2", "PAD 3", "PAD 4", "PAD 5", "PAD 6", "PAD 7", "PAD 8" }; return n[i]; }

    static bool read(Slot& s, SpinLock& lock, const File& f, double seconds)
    {
        AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> r(fm.createReaderFor(f));
        if (r == nullptr || r->lengthInSamples < 16 || r->lengthInSamples > r->sampleRate * seconds) return false;
        AudioBuffer<float> b(2, (int) r->lengthInSamples);
        r->read(&b, 0, b.getNumSamples(), 0, true, true);
        const ScopedLock busy(s.build);
        const SpinLock::ScopedLockType l(lock);
        ++s.version; s.fitted.setSize(0, 0); s.ed.fit = 0; s.ed.bpm = roundToInt(bpmFromName(f) * 10);
        std::swap(s.audio, b); s.rate = r->sampleRate; s.path = f.getFullPathName(); s.playing = false; s.waiting = false; s.loaded = true;
        return true;
    }
    static void erase(Slot& s, SpinLock& lock)
    {
        const ScopedLock busy(s.build);
        const SpinLock::ScopedLockType l(lock);
        ++s.version; s.fitted.setSize(0, 0); s.audio.setSize(0, 0); s.path.clear(); s.playing = false; s.waiting = false; s.loaded = false;
    }
    bool load(int i, const File& f) { if (!read(slot[i], lock, f, i == SLOTS ? 120 : 60)) return false; if (i == SLOTS) slot[i].ed.restore({}); return true; }
    void clear(int i) { erase(slot[i], lock); }
    // message thread: keep the stretched copy in step with the project tempo
    static void refit(Slot& s, SpinLock& lock, double projectBpm)
    {
        const ScopedLock busy(s.build);
        const int n = s.audio.getNumSamples(), own = s.ed.bpm.load();
        const bool want = s.ed.fit.load() != 0 && n > 0 && own > 0 && projectBpm > 0;
        // transpose plays faster or slower, so it is compensated here and the length stays on the tempo
        const double ratio = want ? own / 10.0 / projectBpm * std::pow(2.0, (s.ed.transpose.load() + s.ed.detune.load() / 100.0) / 12.0) : 1.0;
        if (!want && s.fitted.getNumSamples() == 0) return;
        if (want && s.fitted.getNumSamples() > 0 && s.builtVersion == s.version && std::abs(ratio - s.builtRatio) < 0.0005) return;
        AudioBuffer<float> b;
        if (want) b = timeStretch(s.audio, jlimit(16, (int) (s.rate * 600), (int) std::llround(n * ratio)), s.rate, false);
        s.builtRatio = ratio; s.builtVersion = s.version;
        const SpinLock::ScopedLockType l(lock);
        const int before = s.data().getNumSamples();
        std::swap(s.fitted, b);
        if (before > 0) s.pos *= (double) s.data().getNumSamples() / before;   // a playing sample carries on
    }
    void refitAll(double bpm) { for (auto& s : slot) refit(s, lock, bpm); }
    static void start(Slot& s)
    {
        if (s.audio.getNumSamples() == 0) return;
        s.pos = s.data().getNumSamples() * (s.ed.start.load() / 10000.0); s.left = s.mode == TWICE ? 2 : 1;
        s.fade = 1; s.dir = 1; s.age = 0; s.played = 0; s.since = 1 << 30; s.stopping = false; s.playing = true;
        for (int c = 0; c < 2; ++c) s.z1[c] = s.z2[c] = 0;
    }
    static double speedOf(const Slot& s, double sr) { return s.rate / sr * std::pow(2.0, (s.ed.transpose.load() + s.ed.detune.load() / 100.0) / 12.0); }
    // start as if the pad had been running since the song started
    static void join(Slot& s, double sr, const PlayClock& clock)
    {
        start(s);
        if (!s.playing || clock.song <= 0 || clock.inc <= 0) return;
        auto& e = s.ed;
        const int n = s.data().getNumSamples();
        const double a = n * (e.start.load() / 10000.0), b = jmax(a + 1.0, n * (e.end.load() / 10000.0));
        const double ls = jlimit(a, b, n * (e.loopStart.load() / 10000.0)), le = jlimit(ls, b, n * (e.loopEnd.load() / 10000.0));
        const bool looped = e.loopMode.load() != 0 && le - ls > 32;
        const double speed = speedOf(s, sr), perQuarter = speed / clock.inc;   // source samples per quarter note
        const double total = lengthQuarters(e.len.load(), clock.beat, clock.bar);
        double at = clock.song;
        if (total > 0) { at = std::fmod(at, total); s.played = at; }
        double offset = at * perQuarter;
        if (looped) { if (a + offset >= le) offset = ls - a + std::fmod(a + offset - ls, le - ls); }
        else offset = std::fmod(offset, b - a);
        s.pos = a + offset; s.age = offset / speed; s.since = 0;   // since: short fade in, no click
    }
    // handles start / stop; true when the pad begins to sound on this sample
    static bool command(Slot& s, double sr, const PlayClock& clock, bool isPad)
    {
        const int c = s.command.exchange(0);
        const int q = isPad ? s.ed.quant.load() : 0;
        const double unit = q == 1 ? clock.beat : clock.bar;
        const double phase = clock.grid >= 0 ? std::fmod(clock.grid, unit) : -1.0;
        if (c == 2) { s.waiting = false; s.stopping = true; return false; }
        if (c == 1)
        {
            if (s.audio.getNumSamples() == 0) return false;
            if (!isPad) { start(s); return true; }
            if (q == 0) { s.waiting = false; join(s, sr, clock); return true; }
            // on the line (or a hair late), or nothing is playing: start now
            if (phase < 0 || phase <= clock.beat * 0.1) { s.waiting = false; start(s); return true; }
            s.waiting = true; s.lastPhase = phase; return false;
        }
        if (!s.waiting) return false;
        if (phase < 0 || phase < s.lastPhase - 1.0e-9) { s.waiting = false; start(s); return true; }   // the line was crossed
        s.lastPhase = phase; return false;
    }
    static void renderSlot(Slot& s, AudioBuffer<float>& out, int i, double sr, const PlayClock& clock)
    {
        if (!s.playing) return;
        auto& e = s.ed;
        const auto& buf = s.data();
        const int n = buf.getNumSamples();
        if (s.stopping) s.fade -= (float) (1.0 / (0.02 * sr));
        if (n == 0 || s.fade <= 0) { s.playing = false; return; }
        const double a = n * (e.start.load() / 10000.0), b = jmax(a + 1.0, n * (e.end.load() / 10000.0));
        const double ls = jlimit(a, b, n * (e.loopStart.load() / 10000.0)), le = jlimit(ls, b, n * (e.loopEnd.load() / 10000.0));
        const int loop = le - ls > 32 && !s.stopping ? e.loopMode.load() : 0;
        const bool rev = e.reverse.load() != 0;
        auto at = [&](int c, double p)
        {
            const int k = jlimit(0, n - 1, (int) p), k2 = jmin(k + 1, n - 1); const float f = (float) jlimit(0.0, 1.0, p - k);
            return buf.getSample(c, rev ? n - 1 - k : k) * (1 - f) + buf.getSample(c, rev ? n - 1 - k2 : k2) * f;
        };
        const double speed = speedOf(s, sr);
        const float vs = e.velSens.load() / 100.0f, pan = e.pan.load() / 100.0f;
        // drum pads: velocity 100 (the lane default) = 0 dB, squared curve so that the lane is clearly heard
        const float hit = s.drum ? square(s.velocity.load() / 100.0f) : s.velocity.load() / 127.0f;
        float g = s.fade * s.volume.load() / 100.0f * Decibels::decibelsToGain(e.gain.load() / 10.0f) * (1.0f - vs + vs * hit);
        if (const int fi = e.fadeIn.load(); fi > 0) g *= (float) jmin(1.0, s.age / (fi * 0.001 * sr));
        if (s.since < (int) (0.005 * sr)) g *= (float) (s.since++ / (0.005 * sr));
        if (const int fo = e.fadeOut.load(); fo > 0 && loop == 0) g *= (float) jlimit(0.0, 1.0, (b - s.pos) / (fo * 0.001 * s.rate));
        if (const double total = lengthQuarters(e.len.load(), clock.beat, clock.bar); total > 0)
        {
            const double remaining = total - s.played;
            if (remaining <= 0) { s.playing = false; return; }
            g *= (float) jmin(1.0, remaining / (clock.inc * sr * 0.008));   // 8 ms fade: no click
        }
        s.played += clock.inc;
        const double x = loop == 1 ? jmin(e.crossfade.load() * 0.001 * s.rate, ls, le - ls) : 0.0;
        const int type = e.filter.load();
        const float w = type == 0 ? 0.0f : (float) std::tan(MathConstants<double>::pi * jmin(sr * 0.45, 30.0 * std::pow(600.0, e.freq.load() / 100.0)) / sr);
        const float q = 2.0f - 1.9f * e.res.load() / 100.0f, h = 1.0f / (1.0f + q * w + w * w);
        for (int c = 0; c < 2; ++c)
        {
            float v = at(c, s.pos);
            if (x > 1 && s.pos > le - x) { const float t = (float) ((s.pos - (le - x)) / x); v = v * (1 - t) + at(c, s.pos - (le - ls)) * t; }
            if (type != 0)
            {
                const float high = (v - (q + w) * s.z1[c] - s.z2[c]) * h, band = w * high + s.z1[c], low = w * band + s.z2[c];
                s.z1[c] = w * high + band; s.z2[c] = w * band + low; v = type == 1 ? low : high;
            }
            out.addSample(c, i, v * g * jmin(1.0f, c == 0 ? 1.0f - pan : 1.0f + pan));
        }
        s.pos += speed * s.dir; s.age += 1;
        if (loop == 1) { if (s.pos >= le) s.pos -= le - ls; }
        else if (loop == 2)
        {
            if (s.dir > 0 && s.pos >= le) { s.pos = le; s.dir = -1; }
            else if (s.dir < 0 && s.pos <= ls) { s.pos = ls; s.dir = 1; }
        }
        else if (s.pos >= b)
        {
            if (s.mode == LOOP || --s.left > 0) { s.pos = a + std::fmod(s.pos - b, b - a); s.age = 0; }   // keep the remainder: no drift
            else s.playing = false;
        }
    }
    PlayClock clock;
    static bool isPadSlot(int k) { return k >= FIRST_PAD && k < FIRST_PAD + PAD_COUNT; }
    void render(AudioBuffer<float>& out, int i, double sr)   // caller holds the lock
    {
        for (int k = 0; k <= SLOTS; ++k)
        {
            auto& s = slot[k];
            const bool pad = isPadSlot(k), pressed = s.command.load() == 1;
            const bool began = command(s, sr, clock, pad);
            if (pad && s.ed.choke.load() != 0 && (began || (pressed && s.waiting.load())))
                for (int j = FIRST_PAD; j < FIRST_PAD + PAD_COUNT; ++j)
                {
                    if (j == k) continue;
                    slot[j].waiting = false;   // the latest press wins
                    if (began) slot[j].stopping = true;   // 20 ms fade out
                }
            renderSlot(s, out, i, sr, clock);
        }
    }
};

// 32 pads from C1 (note 36); a loaded pad replaces the synth / VST for its note
struct DrumKit
{
    static constexpr int PADS = 32, FIRST = 36;
    SampleBank::Slot pad[PADS];
    std::atomic<bool> mute[PADS], solo[PADS];
    SpinLock lock;
    DrumKit() { for (int i = 0; i < PADS; ++i) { mute[i] = false; solo[i] = false; pad[i].volume = 100; pad[i].drum = true; pad[i].ed.velDefault = 100; pad[i].ed.velSens = 100; } }
    bool has(int note) const { return note >= FIRST && note < FIRST + PADS && pad[note - FIRST].loaded.load(); }
    void on(int note, int velocity)
    {
        bool any = false; for (auto& s : solo) any = any || s.load();
        const int i = note - FIRST;
        if (mute[i].load() || (any && !solo[i].load())) return;
        pad[i].velocity = velocity; pad[i].command = 1;
    }
    void off(int note) { auto& s = pad[note - FIRST]; if (s.ed.gate.load() != 0) s.command = 2; }
    PlayClock clock;
    void render(AudioBuffer<float>& out, int i, double sr) { for (auto& s : pad) { SampleBank::command(s, sr, clock, false); SampleBank::renderSlot(s, out, i, sr, clock); } }
    void refitAll(double bpm) { for (auto& s : pad) SampleBank::refit(s, lock, bpm); }
};

// file browser with instant preview and favourite folders
struct Audition : FilePreviewComponent
{
    SampleBank& bank; File current;
    TextButton play { "PLAY" }, stop { "STOP" }, addFav { "+ Favourite folder" }, dropFav { "- Remove" }; Label name;
    ComboBox favs;
    static File favFile() { return File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("SAHRA ARP/folders.txt"); }
    static StringArray favourites() { auto v = StringArray::fromLines(favFile().loadFileAsString()); v.removeEmptyStrings(); return v; }
    static void store(const StringArray& v) { favFile().getParentDirectory().createDirectory(); favFile().replaceWithText(v.joinIntoString("\n")); }
    FileBrowserComponent* browser() const { return findParentComponentOfClass<FileBrowserComponent>(); }
    void fill()
    {
        favs.clear(dontSendNotification);
        const auto v = favourites();
        for (int i = 0; i < v.size(); ++i) favs.addItem(File(v[i]).getFileName() + "   (" + File(v[i]).getParentDirectory().getFileName() + ")", i + 1);
        favs.setTextWhenNothingSelected(v.isEmpty() ? "No favourites yet" : "Favourite folders");
    }
    Audition(SampleBank& b) : bank(b)
    {
        for (Component* c : std::initializer_list<Component*> { &favs, &addFav, &dropFav, &play, &stop, &name }) addAndMakeVisible(c);
        play.onClick = [this] { bank.slot[SampleBank::SLOTS].command = 1; };
        stop.onClick = [this] { bank.slot[SampleBank::SLOTS].command = 2; };
        favs.onChange = [this]
        {
            const auto v = favourites(); const int i = favs.getSelectedId() - 1;
            if (auto* br = browser(); br != nullptr && isPositiveAndBelow(i, v.size()) && File(v[i]).isDirectory()) br->setRoot(File(v[i]));
        };
        addFav.onClick = [this]
        {
            auto* br = browser();
            if (br == nullptr) return;
            auto v = favourites(); v.addIfNotAlreadyThere(br->getRoot().getFullPathName()); store(v); fill();
            favs.setSelectedId(v.indexOf(br->getRoot().getFullPathName()) + 1, dontSendNotification);
        };
        dropFav.onClick = [this]   // removes the chosen one, or the folder being shown
        {
            auto v = favourites(); const int i = favs.getSelectedId() - 1;
            if (isPositiveAndBelow(i, v.size())) v.remove(i);
            else if (auto* br = browser()) v.removeString(br->getRoot().getFullPathName());
            store(v); fill();
        };
        name.setJustificationType(Justification::centred);
        fill();
        setSize(220, 260);
    }
    ~Audition() override { stop.onClick(); }
    void selectedFileChanged(const File& f) override
    {
        if (f == current || !f.existsAsFile()) return;
        current = f;
        const bool ok = bank.load(SampleBank::SLOTS, f);
        name.setText(ok ? f.getFileName() : String("No preview"), dontSendNotification);
        if (ok) play.onClick();
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced(8);
        favs.setBounds(r.removeFromTop(30)); r.removeFromTop(6);
        addFav.setBounds(r.removeFromTop(30)); r.removeFromTop(4); dropFav.setBounds(r.removeFromTop(30));
        name.setBounds(r.removeFromTop(48));
        play.setBounds(r.removeFromTop(34)); r.removeFromTop(6); stop.setBounds(r.removeFromTop(34));
    }
    static void browse(SampleBank& b, std::unique_ptr<Audition>& view, std::unique_ptr<FileChooser>& chooser, const String& title, std::function<void(File)> done)
    {
        static File folder;
        chooser.reset();
        view = std::make_unique<Audition>(b);
        chooser = std::make_unique<FileChooser>(title, folder, "*.wav;*.mp3", false);
        chooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [&b, done](const FileChooser& fc)
        {
            b.slot[SampleBank::SLOTS].command = 2;
            const auto f = fc.getResult();
            if (f != File()) { folder = f.getParentDirectory(); done(f); }
        }, view.get());
    }
};
