// The program's keyboard: seven octaves (C1..C8). It plays like a MIDI keyboard, so it drives the arranger and the lead split
struct PianoKeys : Component, Timer
{
    static constexpr int LOW = 24, HIGH = 108, WHITE = 50;   // seven octaves and the top C
    Arp& a;
    int mouseNote = -1, shownSplit = -1;
    float glow[128] {};
    uint32 seen[128] {};

    PianoKeys(Arp& p) : a(p) { startTimerHz(30); }
    ~PianoKeys() override { release(); }

    static bool isBlack(int n) { const int k = n % 12; return k == 1 || k == 3 || k == 6 || k == 8 || k == 10; }
    Rectangle<float> keyRect(int n) const
    {
        const auto area = getLocalBounds().toFloat();
        const float w = area.getWidth() / (float) WHITE;
        int white = 0;
        for (int k = LOW; k < n; ++k) white += isBlack(k) ? 0 : 1;
        const float x = area.getX() + white * w;
        if (isBlack(n)) return { x - w * 0.31f, area.getY(), w * 0.62f, area.getHeight() * 0.62f };
        return { x, area.getY(), w, area.getHeight() };
    }
    int keyAt(Point<float> p) const
    {
        for (const bool black : { true, false })
            for (int n = LOW; n <= HIGH; ++n)
                if (isBlack(n) == black && keyRect(n).contains(p)) return n;
        return -1;
    }
    bool held(int n) const { return n == mouseNote || a.keysDown[n].load() > 0; }
    void release() { if (mouseNote >= 0) a.keys.noteOff(1, mouseNote, 0.0f); mouseNote = -1; }
    void press(const MouseEvent& e)
    {
        const int n = keyAt(e.position);
        if (n == mouseNote) return;
        release();
        if (n >= 0)
        {
            mouseNote = n;
            const auto k = keyRect(n);   // lower on the key = louder
            a.keys.noteOn(1, n, jlimit(40, 127, 50 + roundToInt(75.0f * (e.position.y - k.getY()) / k.getHeight())) / 127.0f);
        }
        repaint();
    }
    void mouseDown(const MouseEvent& e) override { press(e); }
    void mouseDrag(const MouseEvent& e) override { press(e); }
    void mouseUp(const MouseEvent&) override { release(); repaint(); }
    void timerCallback() override
    {
        const int split = a.splitOn.load() ? a.splitNote.load() : 128;
        bool changed = split != shownSplit;
        shownSplit = split;
        for (int n = LOW; n <= HIGH; ++n)
        {
            const uint32 hits = a.keyHits[n].load();
            const float next = hits != seen[n] || held(n) ? 1.0f : jmax(0.0f, glow[n] - 0.2f);
            changed = changed || next != glow[n];
            glow[n] = next; seen[n] = hits;
        }
        if (changed) repaint();
    }
    void paint(Graphics& g) override
    {
        // piano: green-blue for the chord hand, amber for the lead hand
        const int split = a.splitOn.load() ? a.splitNote.load() : 128;
        if (gAccent == 6)   // studio: flat keys, no depth or gloss
        {
            g.fillAll(K(0xff1c1c1e));
            for (const bool black : { false, true })
                for (int n = LOW; n <= HIGH; ++n)
                {
                    if (isBlack(n) != black) continue;
                    const auto k = keyRect(n).reduced(1.0f, 0);
                    g.setColour(held(n) ? K(0xff5b8def) : (black ? K(0xff29292d) : gModern ? Colour(0xffe6e6e2) : K(0xffa9a9af))); g.fillRoundedRectangle(k, 3.0f);
                    if (!black && n % 12 == 0) { g.setColour(K(0xff333338)); g.setFont(uiFont(10.0f, true)); g.drawText("C" + String(n / 12 - 1), k.withTrimmedTop(k.getHeight() - 18).toNearestInt(), Justification::centred); }
                }
            if (split < 128) { const float x = keyRect(split).getX(); g.setColour(K(0xff5b8def)); g.fillRect(x - 1, 0.0f, 2.0f, 18.0f); g.fillRoundedRectangle(x, 2.0f, 34.0f, 13.0f, 2.0f); g.setColour(Colours::white); g.setFont(uiFont(9.0f, true)); g.drawText("SPLIT", (int) x, 2, 34, 13, Justification::centred); }
            return;
        }
        for (const bool black : { false, true })
            for (int n = LOW; n <= HIGH; ++n)
            {
                if (isBlack(n) != black) continue;
                auto k = keyRect(n).reduced(0.7f, 0);
                const Colour lit = n == mouseNote || n >= split ? K(gAccent == 6 ? 0xff5b8def : 0xffffb02e) : K(gAccent == 6 ? 0xff8fb2f5 : 0xff2fd6c3);
                const bool down = held(n);
                const float lip = (black ? 10.0f : 9.0f) * (down ? 0.35f : 1.0f), sink = down ? 3.0f : 0.0f;
                if (black)   // shadow on the white keys: shorter while the key is down
                {
                    g.setColour(Colours::black.withAlpha(0.35f));
                    g.fillRoundedRectangle(k.translated(down ? 1.5f : 4.0f, down ? 2.0f : 5.0f), 3);
                }
                auto face = k.withTrimmedBottom(lip).translated(0, sink);
                const Colour top = (gModern && !black ? Colour(0xffe6e6e2) : K(gAccent == 6 ? (black ? 0xff29292d : 0xffb4b4ba) : black ? 0xff0c0d10 : 0xffd9d9d4)).interpolatedWith(lit, glow[n]);
                const Colour end = (gModern && !black ? Colour(0xffe2e2de) : K(gAccent == 6 ? (black ? 0xff333338 : 0xffbcbcc2) : black ? 0xff2c2f36 : 0xfffffdf6)).interpolatedWith(lit, glow[n]);
                g.setColour(end.darker(black ? 0.8f : 0.35f));   // front of the key
                g.fillRoundedRectangle(k.withTop(face.getBottom() - 4), 3);
                g.setGradientFill(ColourGradient(top, 0, face.getY(), end, 0, face.getBottom(), false));
                g.fillRoundedRectangle(face, 3);
                if (black)   // bevelled sides and a glossy crown
                {
                    g.setColour(Colours::white.withAlpha(0.10f)); g.fillRect(face.withWidth(2.0f));
                    g.setGradientFill(ColourGradient(Colours::white.withAlpha(0.02f), 0, face.getY(), Colours::white.withAlpha(0.28f), 0, face.getBottom(), false));
                    g.fillRoundedRectangle(face.reduced(face.getWidth() * 0.2f, 0).withTrimmedBottom(6), 3);
                }
                else
                {
                    g.setColour(Colours::white.withAlpha(0.8f)); g.fillRect(face.getX(), face.getY(), 1.2f, face.getHeight() - 2);
                    g.setColour(Colours::black.withAlpha(0.18f)); g.fillRect(face.getRight() - 1.5f, face.getY(), 1.5f, face.getHeight() - 2);
                    if (n % 12 == 0) { g.setColour(K(0xff555a62)); g.setFont(uiFont(10.0f, true)); g.drawText("C" + String(n / 12 - 1), face.withTrimmedTop(face.getHeight() - 18).toNearestInt(), Justification::centred); }
                }
            }
        {   // felt strip and the shade under the cabinet
            const auto ka = getLocalBounds().toFloat();
            g.setGradientFill(ColourGradient(Colours::black.withAlpha(0.6f), 0, ka.getY(), Colours::transparentBlack, 0, ka.getY() + 18, false));
            g.fillRect(ka.withHeight(18));
            g.setColour(K(gAccent == 6 ? 0xff333338 : 0xff8e1d24)); g.fillRect(ka.withHeight(4));
        }
        if (split > LOW && split <= HIGH)
        {
            const float x = keyRect(split).getX();
            g.setColour(K(0xffff5f63)); g.fillRect(x - 1, 0.0f, 2.0f, 18.0f); g.fillRoundedRectangle(x, 4.0f, 34.0f, 13.0f, 2.0f);
            g.setColour(Colours::white); g.setFont(uiFont(9.0f, true)); g.drawText("SPLIT", (int) x, 4, 34, 13, Justification::centred);
        }
    }
};

// LCD page: chord read-out, analyzers and meters
// One octave of scale keys: a click steps natural -> koron (quarter down) -> sori (quarter up)
struct ScaleKeys : Component, Timer, SettableTooltipClient
{
    Arp& a;
    ScaleKeys(Arp& p) : a(p) { setTooltip("Quarter tones: click = koron, sori, natural. Right-click = all natural."); startTimerHz(10); }
    void timerCallback() override { repaint(); }
    Rectangle<float> key(int pc) const
    {
        static const float at[] = { 0, 0.65f, 1, 1.65f, 2, 3, 3.65f, 4, 4.65f, 5, 5.65f, 6 };
        const bool black = isBlack(pc);
        const float w = getWidth() / 7.0f;
        return { at[pc] * w, 0.0f, black ? w * 0.7f : w - 1.0f, black ? getHeight() * 0.56f : (float) getHeight() };
    }
    static bool isBlack(int pc) { return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10; }
    void paint(Graphics& g) override
    {
        static const char* n[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
        for (int pass = 0; pass < 2; ++pass)
            for (int pc = 0; pc < 12; ++pc)
            {
                if (isBlack(pc) != (pass == 1)) continue;
                const auto r = key(pc); const int c = a.synth.scale[pc].load();
                g.setColour(c < 0 ? K(0xffffc53d) : c > 0 ? K(0xff38d6cc) : isBlack(pc) ? K(0xff15171b) : K(0xffd9dbe0));
                g.fillRoundedRectangle(r, 3.0f);
                g.setColour(Colours::black); g.drawRoundedRectangle(r, 3.0f, 1.0f);
                g.setColour(c != 0 || !isBlack(pc) ? Colours::black : Colours::white.withAlpha(0.7f)); g.setFont(uiFont(9.0f, true));
                auto t = r.toNearestInt();
                g.drawText(n[pc], t.removeFromBottom(12), Justification::centred);
                if (c != 0) g.drawText(c < 0 ? "-1/4" : "+1/4", t.removeFromBottom(11).expanded(3, 0), Justification::centred);
            }
    }
    void mouseDown(const MouseEvent& e) override
    {
        if (e.mods.isPopupMenu()) { for (auto& s : a.synth.scale) s = 0; repaint(); return; }
        int hit = -1;
        for (int pc = 0; pc < 12; ++pc) if (key(pc).contains(e.position) && (hit < 0 || isBlack(pc))) hit = pc;
        if (hit < 0) return;
        auto& s = a.synth.scale[hit];
        s = s.load() == 0 ? -50 : s.load() < 0 ? 50 : 0;
        a.audition(P_SOLO, 60 + hit, 100, 0, 350);
        repaint();
    }
};

struct LiveView : Component, Timer
{
    Arp& a;
    TextButton close { "EDITOR" };
    ScaleKeys scaleKeys { a };
    static constexpr int FFT = 2048, BANDS = 56;
    float band[BANDS] {}, peak[BANDS] {};
    std::function<void()> onClose;

    LiveView(Arp& p) : a(p)
    {
        addAndMakeVisible(close); addAndMakeVisible(scaleKeys);
        close.onClick = [this] { if (onClose) onClose(); };
        startTimerHz(30);
    }

    // ---- layout
    Rectangle<int> topArea() const { return getLocalBounds().reduced(8).withTrimmedTop(32); }
    int keysHeight() const { return jlimit(70, 130, getHeight() * 28 / 100); }
    Rectangle<int> chordCard() const { auto r = topArea().withTrimmedBottom(keysHeight() + 8); return r.removeFromLeft(r.getWidth() * 27 / 100); }
    Rectangle<int> meterCard() const { auto r = topArea(); return r.removeFromRight(r.getWidth() * 24 / 100); }
    Rectangle<int> scopeArea() const { auto r = topArea().withTrimmedBottom(keysHeight() + 8); r.removeFromLeft(chordCard().getWidth() + 8); r.removeFromRight(meterCard().getWidth() + 8); return r; }
    void resized() override
    {
        auto r = getLocalBounds().reduced(8).removeFromTop(26);
        close.setBounds(r.removeFromRight(90));
        // one octave under the chord and the waveform
        const auto c = chordCard(), w = scopeArea();
        scaleKeys.setBounds(c.getX(), c.getBottom() + 8, w.getRight() - c.getX(), keysHeight());
    }

    static bool isBlack(int n) { return PianoKeys::isBlack(n); }
    static String noteName(int n) { static const char* t[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }; return t[n % 12]; }
    bool held(int n) const { return a.keysDown[n].load() > 0; }
    static String chordName(const bool* pc, int lowest)
    {
        struct T { const char* name; int mask; };
        static const T types[] = { { "", 0x091 }, { "m", 0x089 }, { "7", 0x491 }, { "maj7", 0x891 }, { "m7", 0x489 }, { "sus4", 0x0a1 }, { "sus2", 0x085 },
                                   { "dim", 0x049 }, { "aug", 0x111 }, { "6", 0x291 }, { "m6", 0x289 }, { "m7b5", 0x449 }, { "dim7", 0x249 }, { "5", 0x081 } };
        int set = 0;
        for (int k = 0; k < 12; ++k) if (pc[k]) set |= 1 << k;
        for (int i = 0; i < 12; ++i)   // the bass note wins when several names fit
        {
            const int root = (lowest + i) % 12;
            const int turned = ((set >> root) | (set << (12 - root))) & 0xfff;
            for (auto& t : types)
                if (turned == t.mask) return noteName(root) + t.name + (root != lowest % 12 ? "/" + noteName(lowest) : String());
        }
        return {};
    }

    static void fft(float* re, float* im)
    {
        for (int i = 1, j = 0; i < FFT; ++i)
        {
            int bit = FFT >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j |= bit;
            if (i < j) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); }
        }
        for (int len = 2; len <= FFT; len <<= 1)
        {
            const float ang = -MathConstants<float>::twoPi / len, wr = std::cos(ang), wi = std::sin(ang);
            for (int i = 0; i < FFT; i += len)
            {
                float cr = 1, ci = 0;
                for (int k = 0; k < len / 2; ++k)
                {
                    const int u = i + k, v = u + len / 2;
                    const float tr_ = re[v] * cr - im[v] * ci, ti = re[v] * ci + im[v] * cr;
                    re[v] = re[u] - tr_; im[v] = im[u] - ti; re[u] += tr_; im[u] += ti;
                    const float next = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = next;
                }
            }
        }
    }
    float wave[FFT] {};
    void analyse()
    {
        const int w = a.scopePos.load();
        float re[FFT], im[FFT];
        for (int i = 0; i < FFT; ++i)
        {
            wave[i] = a.scope[(w + i) % FFT].load(std::memory_order_relaxed);
            re[i] = wave[i] * (0.5f - 0.5f * std::cos(MathConstants<float>::twoPi * i / (FFT - 1)));
            im[i] = 0;
        }
        fft(re, im);
        const double sr = a.currentRate() > 0 ? a.currentRate() : 44100.0;
        for (int b = 0; b < BANDS; ++b)
        {
            const double lo = 35.0 * std::pow(450.0, b / (double) BANDS), hi = 35.0 * std::pow(450.0, (b + 1) / (double) BANDS);
            const int from = jlimit(1, FFT / 2 - 1, (int) (lo * FFT / sr)), to = jlimit(from + 1, FFT / 2, (int) (hi * FFT / sr) + 1);
            float m = 0;
            for (int k = from; k < to; ++k) m = jmax(m, std::sqrt(re[k] * re[k] + im[k] * im[k]) * 4.0f / FFT);
            const float v = jlimit(0.0f, 1.0f, (Decibels::gainToDecibels(m, -72.0f) + 72.0f) / 66.0f);
            band[b] = jmax(v, band[b] * 0.8f);
            peak[b] = jmax(band[b], peak[b] - 0.012f);
        }
    }
    float needle[2] {};
    void dial(Graphics& g, Rectangle<float> r, float pos, const String& name) const
    {
        if (gAccent == 6)   // studio: flat card, one thin arc and a needle
        {
            g.setColour(K(0xff222225)); g.fillRoundedRectangle(r, 6);
            const Point<float> c(r.getCentreX(), r.getBottom() - 24); const float len = jmin(r.getWidth() * 0.45f, r.getHeight() * 0.65f), an = -0.8f + 1.6f * jlimit(0.0f, 1.0f, pos);
            Path arc; arc.addCentredArc(c.x, c.y, len, len, 0, -0.8f, 0.8f, true);
            g.setColour(K(0xff4a4a51)); g.strokePath(arc, PathStrokeType(2.0f));
            g.setColour(K(0xff5b8def)); g.drawLine(c.x, c.y, c.x + std::sin(an) * len, c.y - std::cos(an) * len, 2.0f);
            g.setColour(K(0xff5b8def)); g.setFont(uiFont(11.0f, true)); g.drawText("VU " + name, r.withTop(r.getBottom() - 20), Justification::centred);
            return;
        }
        g.setColour(Colours::black.withAlpha(0.5f)); g.fillRoundedRectangle(r.translated(2, 3), 9);
        g.setGradientFill(ColourGradient(K(0xffd9dde3), r.getX(), r.getY(), K(0xff3c4047), r.getX(), r.getBottom(), false));
        g.fillRoundedRectangle(r, 9);   // metal bezel
        g.setColour(K(0xff101114)); g.fillRoundedRectangle(r.reduced(5), 6);
        const auto face = r.reduced(8);
        Graphics::ScopedSaveState clip(g); g.reduceClipRegion(face.toNearestInt());
        g.setGradientFill(ColourGradient(K(0xfffff6d8), face.getCentreX(), face.getBottom(), K(0xffc9a564), face.getX(), face.getY(), true));
        g.fillRect(face);   // lamp behind the dial
        g.setGradientFill(ColourGradient(Colours::black.withAlpha(0.45f), 0, face.getY(), Colours::transparentBlack, 0, face.getY() + 14, false));
        g.fillRect(face.withHeight(14));
        const float len = jmin(face.getHeight() * 0.82f, face.getWidth() * 0.60f);
        const Point<float> c(face.getCentreX(), face.getBottom() + 2);
        auto at = [&](float v, float radius) { return c.getPointOnCircumference(radius, -0.82f + 1.64f * v); };
        Path arc, red;
        arc.addCentredArc(c.x, c.y, len * 0.84f, len * 0.84f, 0, -0.82f, -0.82f + 1.64f * 20 / 23, true);
        red.addCentredArc(c.x, c.y, len * 0.86f, len * 0.86f, 0, -0.82f + 1.64f * 20 / 23, 0.82f, true);
        g.setColour(K(0xff2b2218)); g.strokePath(arc, PathStrokeType(1.4f));
        g.setColour(K(0xffc8231e)); g.strokePath(red, PathStrokeType(5.0f));
        g.setFont(uiFont(10.0f, true));
        for (const int db : { -20, -15, -10, -7, -5, -3, -1, 0, 1, 2, 3 })
        {
            const float v = (db + 20) / 23.0f;
            g.setColour(db > 0 ? K(0xffc8231e) : K(0xff2b2218));
            g.drawLine({ at(v, len * 0.84f), at(v, len * 0.93f) }, 1.3f);
            if (db == -20 || db == -10 || db == -5 || db == 0 || db == 3)
                g.drawText((db > 0 ? "+" : "") + String(db), Rectangle<float>(24, 12).withCentre(at(v, len * 1.05f)), Justification::centred);
        }
        g.setColour(K(0xff2b2218)); g.setFont(displayFont(16.0f));
        g.drawText("VU  " + name, face.withTrimmedTop(face.getHeight() * 0.5f).withTrimmedBottom(8), Justification::centred);
        const Line<float> pin(c, at(pos, len * 0.98f));
        g.setColour(Colours::black.withAlpha(0.22f)); g.drawLine({ pin.getStart().translated(4, 3), pin.getEnd().translated(4, 3) }, 2.0f);
        g.setColour(K(0xff1a120c)); g.drawLine(pin, 1.7f);
        g.setGradientFill(ColourGradient(K(0xff8b8f96), c.x - 8, c.y - 14, K(0xff0b0c0e), c.x + 8, c.y, true));
        g.fillEllipse(c.x - 12, c.y - 12, 24, 24);   // pivot cap
        Path glass; glass.startNewSubPath(face.getTopLeft()); glass.lineTo(face.getRight(), face.getY());
        glass.quadraticTo(face.getCentreX(), face.getCentreY() * 0.2f + face.getY() * 0.8f, face.getX(), face.getCentreY());
        glass.closeSubPath();
        g.setColour(Colours::white.withAlpha(0.16f)); g.fillPath(glass);
    }
    void timerCallback() override
    {
        for (int i = 0; i < 2; ++i)
        {
            const float level = (i == 0 ? a.desk.meter[PARTS] : a.desk.meterR[PARTS]).load();
            const float vu = Decibels::gainToDecibels(level, -60.0f) + 12.0f;   // -20 ... +3 VU
            needle[i] += 0.25f * (jlimit(0.0f, 1.0f, (vu + 20.0f) / 23.0f) - needle[i]);   // needle inertia
        }
        if (!isShowing()) return;
        analyse();
        repaint();
    }

    void paint(Graphics& g) override
    {
        const Colour dim = gAccent == 6 ? K(0xff5b8def) : ::dim;
        g.fillAll(bg);
        auto card = [&](Rectangle<int> r, const String& title)
        {
            g.setColour(K(gAccent == 6 ? 0xff222225 : 0xff07090c)); g.fillRoundedRectangle(r.toFloat(), 8);
            g.setColour(Colours::white.withAlpha(gAccent == 6 ? 0.0f : 0.12f)); g.drawRoundedRectangle(r.toFloat(), 8, 1);
            g.setColour(dim); g.setFont(uiFont(10.0f, true).withExtraKerningFactor(0.15f));
            g.drawText(title, r.getX() + 10, r.getY() + 6, r.getWidth() - 20, 14, Justification::centredLeft);
        };
        g.setColour(noteCol); g.setFont(uiFont(15.0f, true)); g.drawText("LCD", 14, 8, 200, 26, Justification::centredLeft);

        // chord from the keys being held, and what the arranger is playing
        const auto chordBox = chordCard();
        card(chordBox, "CHORD");
        bool pc[12] {}; int lowest = -1; StringArray names;
        for (int n = 0; n < 128; ++n)
            if (held(n)) { if (lowest < 0) lowest = n; pc[n % 12] = true; if (names.size() < 8) names.add(noteName(n) + String(n / 12 - 1)); }
        String big = lowest >= 0 ? chordName(pc, lowest) : String();
        if (big.isEmpty() && names.size() > 0) big = noteName(lowest);
        auto in = chordBox.reduced(10).withTrimmedTop(16);
        const int id = a.shownChord.load() - 1;
        auto bottom = in.removeFromBottom(36);
        g.setColour(gAccent == 6 ? K(0xff5b8def) : Colours::white); g.setFont(displayFont(jmin(44.0f, in.getHeight() * 0.5f)));
        g.drawFittedText(big.isEmpty() ? String("-") : big, in.removeFromTop(in.getHeight() * 2 / 3), Justification::centred, 1);
        g.setColour(noteCol); g.setFont(uiFont(13.0f, true)); g.drawFittedText(names.joinIntoString("  "), in, Justification::centred, 2);
        g.setColour(dim); g.setFont(uiFont(11.0f, true));
        g.drawText("BAND  " + (a.playStep.load() >= 0 && id >= 0 ? roots[id / 6] + quals[id % 6] : String("-")), bottom.removeFromTop(18), Justification::centred);
        g.drawText(String(a.bpmNow.load(), 1) + " BPM", bottom, Justification::centred);

        // spectrum above, waveform below
        auto sc = scopeArea();
        const auto spec = sc.removeFromTop(sc.getHeight() * 40 / 100);
        sc.removeFromTop(6);
        card(spec, "SPECTRUM"); card(sc, "WAVEFORM");
        const auto bars = spec.reduced(10, 8).withTrimmedTop(14).toFloat();
        const float bw = bars.getWidth() / BANDS;
        for (int b = 0; b < BANDS; ++b)
        {
            const float x = bars.getX() + b * bw;
            if (gAccent == 6) g.setColour(K(0xff5b8def)); else g.setGradientFill(ColourGradient(K(0xffff5f63), x, bars.getY(), K(0xff38d6cc), x, bars.getBottom(), false));
            g.fillRect(x + 1, bars.getBottom() - bars.getHeight() * band[b], bw - 2, bars.getHeight() * band[b]);
            g.setColour(Colours::white.withAlpha(0.7f)); g.fillRect(x + 1, bars.getBottom() - bars.getHeight() * peak[b] - 1.5f, bw - 2, 1.5f);
        }
        const auto osc = sc.reduced(10, 6).withTrimmedTop(12).toFloat();
        int start = 0;   // hold the picture still on a rising zero crossing
        for (int i = 1; i < FFT / 2; ++i) if (wave[i - 1] <= 0 && wave[i] > 0) { start = i; break; }
        Path line_;
        for (int x = 0; x < (int) osc.getWidth(); ++x)
        {
            const float v = jlimit(-1.0f, 1.0f, wave[start + x * (FFT / 2) / jmax(1, (int) osc.getWidth())] * 2.0f);
            const float y = osc.getCentreY() - v * osc.getHeight() * 0.5f;
            if (x == 0) line_.startNewSubPath(osc.getX(), y); else line_.lineTo(osc.getX() + x, y);
        }
        g.setColour(noteCol); g.strokePath(line_, PathStrokeType(1.3f));

        // two analog VU meters, master L and R. 0 VU = -12 dBFS
        auto mc = meterCard().toFloat();
        dial(g, mc.removeFromTop(mc.getHeight() / 2).reduced(2, 3), needle[0], "L");
        dial(g, mc.reduced(2, 3), needle[1], "R");
    }
};
