// Piano roll: draw / paint / select / erase / mute / slice, snap, zoom both ways, velocity lane
struct PianoRoll : Component, Timer
{
    enum Tool { Draw, Paint, Select, Erase, Mute, Slice };
    static constexpr int KEYS = 58, TOP = 58, VEL = 70;
    Arp& a;
    TextButton tool[6], zoom[4], quant { "Quantize" }, follow { "Follow chord" };
    ComboBox snapBox, barsBox;
    double ppq = 70, scrollX = 0, anchorT = 0, lastLen = 0.25;   // ppq = pixels per quarter note
    int rowH = 14, topNote = 84, action = 0, hit = -1, anchorP = 0;
    std::vector<RollNote> before, clip;
    std::vector<std::vector<RollNote>> undo;
    Rectangle<float> band;

    PianoRoll(Arp& p) : a(p)
    {
        const char* t[] = { "Draw", "Paint", "Select", "Erase", "Mute", "Slice" }, *z[] = { "H -", "H +", "V -", "V +" };
        for (int i = 0; i < 6; ++i)
        {
            tool[i].setButtonText(t[i]); tool[i].setClickingTogglesState(true); tool[i].setRadioGroupId(71); addAndMakeVisible(tool[i]);
        }
        tool[Draw].setToggleState(true, dontSendNotification);
        for (int i = 0; i < 4; ++i) { zoom[i].setButtonText(z[i]); addAndMakeVisible(zoom[i]); }
        zoom[0].onClick = [this] { zoomX(0.8); }; zoom[1].onClick = [this] { zoomX(1.25); };
        zoom[2].onClick = [this] { zoomY(-2); }; zoom[3].onClick = [this] { zoomY(2); };
        const char* s[] = { "Grid", "1/4", "1/8", "1/16", "1/32", "1/8 T", "Off" };   // Grid = the main QUANTIZE
        for (int i = 0; i < 7; ++i) snapBox.addItem(String("Snap ") + s[i], i + 1);
        snapBox.setSelectedId(1);
        for (int n : { 1, 2, 4, 8, 16 }) barsBox.addItem(String(n) + " bars", n);
        barsBox.onChange = [this] { a.rollBars = barsBox.getSelectedId(); repaint(); };
        follow.onClick = [this] { a.rollFollow = !a.rollFollow.load(); };
        quant.onClick = [this] { edit([this](std::vector<RollNote>& v) { const bool any = anySel(v); for (auto& n : v) if (n.sel || !any) n.start = jmin(nearest(n.start), jmax(0.0, total() - 1.0 / 96)); }); };
        for (Component* c : std::initializer_list<Component*> { &snapBox, &barsBox, &follow, &quant }) addAndMakeVisible(c);
        for (auto& b : tool) b.getProperties().set("toplamp", true);
        for (auto& b : zoom) b.getProperties().set("toplamp", true);
        for (auto* b : { &quant, &follow }) b->getProperties().set("toplamp", true);
        setWantsKeyboardFocus(true);
        startTimerHz(30);
    }
    std::vector<RollNote>& notes() { return a.rollNotes[a.scene.load()]; }
    static bool anySel(const std::vector<RollNote>& v) { for (auto& n : v) if (n.sel) return true; return false; }
    void remember() { undo.push_back(notes()); if (undo.size() > 100) undo.erase(undo.begin()); }
    template <class F> void edit(F f) { remember(); const SpinLock::ScopedLockType l(a.rollLock); f(notes()); repaint(); }
    // ---- the main QUANTIZE (even steps or a loaded MIDI grid): same lines as the other sections and playback
    bool onGrid() const { return snapBox.getSelectedId() <= 1; }
    double baseLen() const { return speedLen[a.get("speed")]; }
    double line(long long k) const { return a.stepStart(k, baseLen(), 0.0); }
    long long lineBefore(double q) const { return a.stepAtTime(q + 1.0e-6, baseLen(), 0.0); }
    double step() const { const double s[] = { 1, 0.5, 0.25, 0.125, 1.0 / 3, 1.0 / 96 }; return s[jlimit(0, 5, snapBox.getSelectedId() - 2)]; }
    double cellAt(double q) const { if (!onGrid()) return step(); const auto k = lineBefore(q); return line(k + 1) - line(k); }
    double nearest(double q) const
    {
        if (!onGrid()) return std::round(q / step()) * step();
        const auto k = lineBefore(q);
        const double lo = line(k), hi = line(k + 1);
        return jmax(0.0, q - lo <= hi - q ? lo : hi);
    }
    double total() const { return a.rollBars.load() * a.barQuarters(); }
    Rectangle<int> grid() const { return getLocalBounds().withTrimmedTop(TOP).withTrimmedBottom(VEL).withTrimmedLeft(KEYS); }
    float xOf(double q) const { return (float) (KEYS + (q - scrollX) * ppq); }
    double qOf(float x) const { return jlimit(0.0, total(), scrollX + (x - KEYS) / ppq); }
    float yOf(int pitch) const { return (float) (TOP + (topNote - pitch) * rowH); }
    int pitchOf(float y) const { return jlimit(0, 127, topNote - (int) std::floor((y - TOP) / rowH)); }
    double snapped(double q) const { return jmax(0.0, onGrid() ? line(lineBefore(q)) : std::floor(q / step() + 1.0e-6) * step()); }
    void zoomX(double f) { ppq = jlimit(12.0, 600.0, ppq * f); clampView(); }
    void zoomY(int d) { rowH = jlimit(8, 36, rowH + d); clampView(); }
    void clampView()
    {
        scrollX = jlimit(0.0, jmax(0.0, total() - grid().getWidth() / ppq), scrollX);
        topNote = jlimit(jmin(127, grid().getHeight() / rowH), 127, topNote); repaint();
    }
    int noteAt(Point<float> p)
    {
        const auto& v = notes();
        for (int i = (int) v.size(); --i >= 0;)
            if (v[(size_t) i].pitch == pitchOf(p.y) && p.x >= xOf(v[(size_t) i].start) && p.x < xOf(v[(size_t) i].start + v[(size_t) i].len)) return i;
        return -1;
    }
    void hear(int pitch) { a.audition(P_ROLL, pitch, 100, 0, 250); }
    void add(double q, int pitch)
    {
        const double len = onGrid() ? cellAt(q) : lastLen;   // on the grid a new note fills one cell
        const SpinLock::ScopedLockType l(a.rollLock);
        notes().push_back({ q, jmin(len, total() - q), pitch, 100, false, false });
    }
    void mouseDown(const MouseEvent& e) override
    {
        grabKeyboardFocus(); action = 0;
        const auto p = e.position;
        if (p.y < TOP) return;
        if (p.y >= getHeight() - VEL) { remember(); action = 5; mouseDrag(e); return; }
        if (p.x < KEYS) { hear(pitchOf(p.y)); return; }
        hit = noteAt(p); anchorT = qOf(p.x); anchorP = pitchOf(p.y);
        int t = 0; for (int i = 0; i < 6; ++i) if (tool[i].getToggleState()) t = i;
        if (e.mods.isRightButtonDown()) t = Erase;
        else if (e.mods.isCtrlDown()) t = Select;
        remember();
        if (t == Erase) { action = 4; mouseDrag(e); return; }
        if (t == Mute) { if (hit >= 0) { const SpinLock::ScopedLockType l(a.rollLock); notes()[(size_t) hit].mute ^= true; } repaint(); return; }
        if (t == Slice)
        {
            const double at = snapped(anchorT);
            if (hit >= 0 && at > notes()[(size_t) hit].start && at < notes()[(size_t) hit].start + notes()[(size_t) hit].len)
            {
                const SpinLock::ScopedLockType l(a.rollLock);
                auto second = notes()[(size_t) hit]; const double end = second.start + second.len;
                notes()[(size_t) hit].len = at - second.start; second.start = at; second.len = end - at; notes().push_back(second);
            }
            repaint(); return;
        }
        if (hit >= 0)
        {
            {
                const SpinLock::ScopedLockType l(a.rollLock);
                if (!notes()[(size_t) hit].sel) for (auto& n : notes()) n.sel = false;
                notes()[(size_t) hit].sel = true;
            }
            const auto& n = notes()[(size_t) hit]; lastLen = n.len;
            action = p.x > xOf(n.start + n.len) - jmin(8.0f, (float) (n.len * ppq) * 0.3f) ? 2 : 1;
            hear(n.pitch);
        }
        else if (t == Select) { for (auto& n : notes()) n.sel = false; action = 6; }
        else if (t == Paint) { action = 3; mouseDrag(e); }
        else
        {
            for (auto& n : notes()) n.sel = false;
            add(snapped(anchorT), anchorP); hit = (int) notes().size() - 1; action = 2; hear(anchorP);
        }
        before = notes(); repaint();
    }
    void mouseDrag(const MouseEvent& e) override
    {
        if (action == 0) return;
        const auto p = e.position;
        const double q = qOf(p.x);
        if (action == 3)   // paint a note in every free slot passed over
        {
            const double at = onGrid() ? snapped(q) : std::floor(q / lastLen) * lastLen;
            if (noteAt({ xOf(at) + 1, p.y }) < 0 && at < total()) add(at, pitchOf(p.y));
            repaint(); return;
        }
        const SpinLock::ScopedLockType l(a.rollLock);
        auto& v = notes();
        if (action == 4) { if (const int i = noteAt(p); i >= 0) v.erase(v.begin() + i); }
        else if (action == 5) { const bool any = anySel(v); for (auto& n : v) if (std::abs(xOf(n.start) - p.x) < 6 && (n.sel || !any)) n.vel = jlimit(1, 127, roundToInt(127.0f * (getHeight() - 6 - p.y) / (VEL - 12))); }
        else if (action == 6) { band = Rectangle<float>(e.mouseDownPosition, p); for (auto& n : v) n.sel = band.intersects(Rectangle<float>(xOf(n.start), yOf(n.pitch), (float) (n.len * ppq), (float) rowH)); }
        else if (before.size() == v.size() && hit >= 0)
        {
            // the grabbed note's start (move) or end (resize) lands on a grid line; uneven grids included
            const auto& held = before[(size_t) hit];
            const double edge = action == 1 ? held.start : held.start + held.len;
            double dt = onGrid() ? nearest(edge + q - anchorT) - edge : std::round((q - anchorT) / step()) * step(); int dp = pitchOf(p.y) - anchorP;
            if (action == 1) for (auto& n : before) if (n.sel) { dt = jlimit(-n.start, jmax(-n.start, total() - n.start - n.len), dt); dp = jlimit(-n.pitch, 127 - n.pitch, dp); }
            for (size_t i = 0; i < v.size(); ++i) if (before[i].sel)
            {
                if (action == 1) { v[i].start = before[i].start + dt; v[i].pitch = before[i].pitch + dp; }
                else { const double cell = cellAt(before[i].start); v[i].len = lastLen = jlimit(jmin(cell, before[i].len), jmax(cell, total() - before[i].start), before[i].len + dt); }
            }
        }
        repaint();
    }
    void mouseUp(const MouseEvent&) override { action = 0; band = {}; repaint(); }
    void mouseWheelMove(const MouseEvent& e, const MouseWheelDetails& w) override
    {
        const int d = w.deltaY > 0 ? 1 : -1;
        if (e.mods.isCtrlDown()) zoomX(d > 0 ? 1.2 : 1 / 1.2);
        else if (e.mods.isAltDown()) zoomY(d * 2);
        else if (e.mods.isShiftDown()) { scrollX -= d * 60 / ppq; clampView(); }
        else { topNote += d * 3; clampView(); }
    }
    bool keyPressed(const KeyPress& k) override
    {
        const int c = k.getKeyCode();
        const bool ctrl = k.getModifiers().isCtrlDown();
        if (ctrl && c == 'Z') { if (!undo.empty()) { const SpinLock::ScopedLockType l(a.rollLock); notes() = undo.back(); undo.pop_back(); } repaint(); return true; }
        if (ctrl && c == 'A') { for (auto& n : notes()) n.sel = true; repaint(); return true; }
        if (ctrl && c == 'C') { clip.clear(); for (auto& n : notes()) if (n.sel) clip.push_back(n); return true; }
        if (ctrl && c == 'V') { edit([this](std::vector<RollNote>& v) { for (auto& n : v) n.sel = false; v.insert(v.end(), clip.begin(), clip.end()); }); return true; }
        if (ctrl && c == 'D')   // duplicate right after the selection
        {
            edit([](std::vector<RollNote>& v)
            {
                double lo = 1.0e9, hi = 0; for (auto& n : v) if (n.sel) { lo = jmin(lo, n.start); hi = jmax(hi, n.start + n.len); }
                std::vector<RollNote> more; for (auto& n : v) if (n.sel) { more.push_back(n); more.back().start += hi - lo; n.sel = false; }
                v.insert(v.end(), more.begin(), more.end());
            });
            return true;
        }
        if (c == KeyPress::deleteKey || c == KeyPress::backspaceKey)
        { edit([](std::vector<RollNote>& v) { v.erase(std::remove_if(v.begin(), v.end(), [](const RollNote& n) { return n.sel; }), v.end()); }); return true; }
        const int up = c == KeyPress::upKey ? 1 : c == KeyPress::downKey ? -1 : 0, side = c == KeyPress::rightKey ? 1 : c == KeyPress::leftKey ? -1 : 0;
        if (up == 0 && side == 0) return false;
        edit([this, up, side, ctrl](std::vector<RollNote>& v) { for (auto& n : v) if (n.sel) { n.pitch = jlimit(0, 127, n.pitch + up * (ctrl ? 12 : 1)); if (side != 0) n.start = jmax(0.0, onGrid() ? line(lineBefore(nearest(n.start)) + side) : n.start + side * step()); } });
        return true;
    }
    void timerCallback() override
    {
        if (!isVisible()) return;
        barsBox.setSelectedId(a.rollBars.load(), dontSendNotification);
        follow.setToggleState(a.rollFollow.load(), dontSendNotification);
        follow.setButtonText(a.rollFollow.load() ? "Follow: ON" : "Follow: OFF");
        repaint();
    }
    void resized() override
    {
        auto r = getLocalBounds().removeFromTop(34).reduced(4);
        for (int i = 4; --i >= 0;) zoom[i].setBounds(r.removeFromRight(40).reduced(1, 0));
        r.removeFromRight(6);
        const float f = jmin(1.0f, r.getWidth() / 615.0f);
        auto take = [&](int w) { return r.removeFromLeft(roundToInt(w * f)); };
        for (auto& b : tool) b.setBounds(take(45).reduced(1, 0));
        take(6); snapBox.setBounds(take(96)); take(3); barsBox.setBounds(take(76)); take(3);
        quant.setBounds(take(70)); take(3); follow.setBounds(take(88));
        clampView();
    }
    void paint(Graphics& g) override
    {
        g.fillAll(K(gAccent == 6 ? 0xff29292d : 0xff25292d));
        const auto area = grid();
        const double bar = a.barQuarters();
        {
            Graphics::ScopedSaveState clipTo(g); g.reduceClipRegion(area);
            for (int p = topNote; p >= 0 && yOf(p) < area.getBottom(); --p)
            {
                g.setColour(K(MidiMessage::isMidiNoteBlack(p) ? (gAccent == 6 ? 0xff222225 : 0xff1d2124) : (gAccent == 6 ? 0xff2b2b2f : 0xff23272b))); g.fillRect((float) KEYS, yOf(p), (float) area.getWidth(), (float) rowH - 1);
            }
        }
        const bool midiGrid = a.gCount.load() > 0;
        const double beat = a.meterBeat();
        for (auto k = lineBefore(scrollX); line(k) <= total() + 1.0e-6; ++k)
        {
            const double q = line(k);
            const float x = xOf(q);
            if (x > getWidth()) break;
            if (x < KEYS || q < -1.0e-6) continue;
            // first grid line inside a new bar / beat (small tolerance for hand-played grids), as in the step editors
            auto starts = [&](double unit) { return q < 0.04 || std::floor((q + 0.04) / unit) != std::floor((line(k - 1) + 0.04) / unit); };
            const bool isBar = starts(bar), isBeat = starts(beat);
            if (!isBar && !isBeat && (line(k + 1) - q) * ppq < 5.0 && !midiGrid) continue;   // too dense when zoomed out
            g.setColour(Colours::black.withAlpha(isBar ? 0.9f : isBeat ? 0.6f : 0.3f)); g.fillRect(x, (float) TOP, isBar ? 2.0f : 1.0f, (float) (getHeight() - TOP));
            if (isBar && q < total() - 0.04) { g.setColour(Colours::white.withAlpha(0.7f)); g.setFont(uiFont(11.0f)); g.drawText(String((int) std::floor((q + 0.04) / bar) + 1), (int) x + 3, 38, 30, 16, Justification::centredLeft); }
        }
        {
            Graphics::ScopedSaveState clipTo(g); g.reduceClipRegion(area);
            for (auto& n : notes())
            {
                const Rectangle<float> r(xOf(n.start), yOf(n.pitch), jmax(3.0f, (float) (n.len * ppq) - 1), (float) rowH - 1);
                g.setColour(n.mute ? K(0xff596066) : n.sel ? K(0xffff8a65) : K(0xff8fd19e).darker((127 - n.vel) / 220.0f)); g.fillRoundedRectangle(r, 2);
                g.setColour(Colours::black.withAlpha(0.6f)); g.drawRoundedRectangle(r, 2, 1);
                if (rowH >= 12 && r.getWidth() > 24) { g.setFont(uiFont(9.0f, true)); g.drawText(MidiMessage::getMidiNoteName(n.pitch, true, true, 4), r.reduced(3, 0).toNearestInt(), Justification::centredLeft); }
            }
            if (!band.isEmpty()) { g.setColour(Colours::white.withAlpha(0.15f)); g.fillRect(band); g.setColour(Colours::white); g.drawRect(band); }
            if (const double at = a.rollAt.load(); at >= 0) { g.setColour(K(0xffffc53d)); g.fillRect(xOf(at), (float) TOP, 2.0f, (float) area.getHeight()); }
        }
        for (auto& n : notes())   // velocity lane
        {
            const float x = xOf(n.start), h = (VEL - 12) * n.vel / 127.0f;
            if (x < KEYS) continue;
            g.setColour(n.sel ? K(0xffff8a65) : K(0xff8fd19e)); g.fillRect(x, getHeight() - 6 - h, 3.0f, h); g.fillEllipse(x - 2, getHeight() - 9 - h, 7.0f, 7.0f);
        }
        g.setColour(Colours::white.withAlpha(0.7f)); g.setFont(uiFont(11.0f)); g.drawText("Velocity", 4, getHeight() - VEL, KEYS - 6, VEL, Justification::centred);
        Graphics::ScopedSaveState clipTo(g); g.reduceClipRegion(0, TOP, KEYS, area.getHeight());
        for (int p = topNote; p >= 0 && yOf(p) < area.getBottom(); --p)
        {
            const bool black = MidiMessage::isMidiNoteBlack(p);
            g.setColour(K(gAccent == 6 ? (p % 12 == 0 ? 0xff8a8a92 : 0xffb4b4ba) : p % 12 == 0 ? 0xffc4c8cc : 0xffeef0f2)); g.fillRect(0.0f, yOf(p), (float) KEYS - 2, (float) rowH - (black ? 0 : 1));
            if (black) { g.setColour(K(0xff2e3035)); g.fillRect(0.0f, yOf(p), KEYS * 0.62f, (float) rowH - 1); }
            else if (p % 12 == 0 || rowH >= 14) { g.setColour(K(0xff444a52)); g.setFont(uiFont(10.0f)); g.drawText(MidiMessage::getMidiNoteName(p, true, true, 4), 0, (int) yOf(p), KEYS - 6, rowH, Justification::centredRight); }
        }
    }
};
