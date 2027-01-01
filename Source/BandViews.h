// Views for the chord, bass and loop sections, and the mixer strip
struct PageButton : TextButton   // a button that also answers a right-click
{
    std::function<void()> onRight;
    void clicked(const ModifierKeys& m) override { if (m.isPopupMenu() && onRight) onRight(); TextButton::clicked(m); }
};
struct ChordView : Component, Timer
{
    Arp& a; TextButton mode[5]; ComboBox filter; Slider knob[7];
    std::atomic<int>* value[7];
    ChordView(Arp& p) : a(p), value { &p.desk.cfCut, &p.desk.cfRes, &p.desk.flange, &p.desk.flRate, &p.desk.chorus, &p.desk.phaser, &p.desk.duck }
    {
        const char* n[] = { "Pad", "Strum: quarters", "Strum: eighths", "Strum: pop", "Off" };
        for (int i = 0; i < 5; ++i)
        {
            mode[i].setButtonText(n[i]); addAndMakeVisible(mode[i]);
            mode[i].onClick = [this, i] { a.chordMode = i; };
        }
        filter.addItemList({ "Filter off", "Low pass", "High pass" }, 1); addAndMakeVisible(filter);
        filter.onChange = [this] { a.desk.cfType = filter.getSelectedItemIndex(); };
        for (int i = 0; i < 7; ++i)
        {
            knob[i].setSliderStyle(Slider::RotaryHorizontalVerticalDrag); knob[i].setTextBoxStyle(Slider::NoTextBox, false, 0, 0);
            knob[i].setRange(0, 100, 1); addAndMakeVisible(knob[i]);
            knob[i].getProperties().set("led", (int64) partHue[P_CHORD]);
            knob[i].onValueChange = [this, i] { value[i]->store((int) knob[i].getValue()); };
        }
        startTimerHz(10);
    }
    void timerCallback() override
    {
        if (!isVisible()) return;
        for (int i = 0; i < 5; ++i) mode[i].setToggleState(a.chordMode.load() == i, dontSendNotification);
        filter.setSelectedItemIndex(a.desk.cfType.load(), dontSendNotification);
        for (int i = 0; i < 7; ++i) if (!knob[i].isMouseButtonDown()) knob[i].setValue(value[i]->load(), dontSendNotification);
        repaint();
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced(20).removeFromTop(36);
        for (auto& b : mode) b.setBounds(r.removeFromLeft(150).reduced(4, 0));
        auto fx = getLocalBounds().reduced(20).removeFromBottom(86);
        filter.setBounds(fx.removeFromLeft(150).withSizeKeepingCentre(140, 32));
        const int w = fx.getWidth() / 7;
        for (auto& k : knob) k.setBounds(fx.removeFromLeft(w).withTrimmedTop(16));
    }
    void paint(Graphics& g) override
    {
        g.fillAll(panel);
        const int id = a.shownChord.load() - 1;
        g.setColour(K(partHue[P_CHORD])); g.setFont(displayFont(52.0f));
        g.drawText(id < 0 ? String("-") : roots[id / 6] + quals[id % 6], getLocalBounds().withTrimmedTop(60).withTrimmedBottom(130), Justification::centred);
        g.setFont(uiFont(11.0f, true)); g.setColour(dim);
        const char* names[] = { "CUTOFF", "RESONANCE", "FLANGER", "RATE", "CHORUS", "PHASER", "SIDECHAIN" };
        for (int i = 0; i < 7; ++i) g.drawText(names[i], knob[i].getX(), knob[i].getY() - 16, knob[i].getWidth(), 14, Justification::centred);
    }
};

struct BassView : Component, Timer
{
    Arp& a; TextButton follow { "Follow chord" }, lane { "Velocity" }, draw { "Draw" }, cut { "Split" }, rubber { "Erase" }, shorter { "Shorter" }, longer { "Longer" }, snap { "Snap" };
    ComboBox style, slide; Slider vol, pan;
    static constexpr int BAR = 68, RULER = 16, TOP = BAR + RULER, LEFT = 46, NROWS = 24, LANE = 70;
    struct Note
    {
        int row = 0, art = 0, slide = 0, vel = 100, pan = 64, start = 0, length = 1, voice = 0, off = 0, trim = 0;   // start = step; off / trim = thousandths of a step
        double begin() const { return start + off / 1000.0; }
        double finish() const { return start + length - trim / 1000.0; }
        void span(double from, double to)
        {
            from = jmax(0.0, from); to = jmax(from + 0.1, to);
            start = (int) from; off = jlimit(0, 999, roundToInt((from - start) * 1000));
            length = jmax(1, (int) std::ceil(to - 0.0005) - start); trim = jlimit(0, 999, roundToInt((start + length - to) * 1000));
        }
    };
    struct Snapshot { int bass[BSTEPS], tie[BSTEPS], art[BSTEPS], sl[BSTEPS], vel[BSTEPS], pan[BSTEPS], off[BSTEPS], trim[BSTEPS]; } before;
    double grabAt = 0, anchorAt = 0;
    enum { NONE, CREATE, MOVE, RESIZE, VALUE };
    int tool = 0, drag = NONE, anchor = 0, grab = 0, selected = -1, movingId = 0;
    Note moving;
    bool panLane = false;
    int heard = -1;
    BassView(Arp& p) : a(p)
    {
        for (Component* c : std::initializer_list<Component*> { &follow, &lane, &draw, &cut, &rubber, &shorter, &longer, &snap, &style, &slide, &vol, &pan }) addAndMakeVisible(c);
        snap.setClickingTogglesState(true); snap.setToggleState(true, dontSendNotification);
        follow.onClick = [this] { a.bassFollow = !a.bassFollow.load(); };
        lane.onClick = [this] { panLane = !panLane; lane.setButtonText(panLane ? "Pan" : "Velocity"); repaint(); };
        draw.onClick = [this] { tool = 0; }; cut.onClick = [this] { tool = 1; }; rubber.onClick = [this] { tool = 2; };
        shorter.onClick = [this] { stretch(-1); }; longer.onClick = [this] { stretch(1); };
        style.addItemList({ "Fingers: alternate", "Middle finger", "Index finger", "Ghost note", "Harmonic", "Percussive right hand",
                            "Tapping", "Slap", "Pop", "Ghost slap", "Percussive left hand" }, 1);
        slide.addItemList({ "No slide", "Slide", "Smooth slide (legato)", "Slide in", "Slide out", "Grace note up", "Grace note down" }, 1);
        style.setSelectedItemIndex(0, dontSendNotification); slide.setSelectedItemIndex(0, dontSendNotification);
        style.onChange = [this] { if (selected >= 0) a.bart[selected] = style.getSelectedItemIndex(); };
        slide.onChange = [this] { if (selected >= 0) a.bslide[selected] = slide.getSelectedItemIndex(); };
        for (auto* s : { &vol, &pan })
        {
            s->setSliderStyle(Slider::LinearHorizontal); s->setTextBoxStyle(Slider::NoTextBox, false, 0, 0);
            s->setColour(Slider::thumbColourId, K(partHue[P_BASS]));
        }
        vol.setRange(0, 100, 1); pan.setRange(-100, 100, 1); vol.setDoubleClickReturnValue(true, 80); pan.setDoubleClickReturnValue(true, 0);
        vol.onValueChange = [this] { a.pVol[P_BASS] = (int) vol.getValue(); };
        pan.onValueChange = [this] { a.desk.knob[P_BASS][K_PAN] = (int) pan.getValue(); };
        startTimerHz(30);
    }
    void timerCallback() override
    {
        if (!isVisible()) return;
        follow.setToggleState(a.bassFollow.load(), dontSendNotification);
        draw.setToggleState(tool == 0, dontSendNotification); cut.setToggleState(tool == 1, dontSendNotification); rubber.setToggleState(tool == 2, dontSendNotification);
        if (!vol.isMouseButtonDown()) vol.setValue(a.pVol[P_BASS].load(), dontSendNotification);
        if (!pan.isMouseButtonDown()) pan.setValue(a.desk.knob[P_BASS][K_PAN].load(), dontSendNotification);
        repaint();
    }
    void resized() override
    {
        auto r = getLocalBounds().removeFromTop(34).reduced(4, 4);
        follow.setBounds(r.removeFromLeft(110)); r.removeFromLeft(10);
        style.setBounds(r.removeFromLeft(200)); r.removeFromLeft(8);
        slide.setBounds(r.removeFromLeft(200)); r.removeFromLeft(40);
        const int w = jmax(60, (r.getWidth() - 46) / 2);
        vol.setBounds(r.removeFromLeft(w)); r.removeFromLeft(46);
        pan.setBounds(r.removeFromLeft(w));
        auto t = getLocalBounds().withTrimmedTop(34).removeFromTop(34).reduced(4, 4);
        for (auto* b : { &draw, &cut, &rubber }) { b->setBounds(t.removeFromLeft(74)); t.removeFromLeft(4); }
        t.removeFromLeft(20);
        for (auto* b : { &shorter, &longer, &lane }) { b->setBounds(t.removeFromLeft(86)); t.removeFromLeft(4); }
        t.removeFromLeft(20); snap.setBounds(t.removeFromLeft(86));
    }
    // ---- grid: same timing as playback, so quantize and MIDI grids show
    int length() const { return jmax(1, a.get("length")); }
    double timeOf(int k) const { return a.stepStart(k, speedLen[a.get("speed")], 0.0); }
    float xOf(int k) const { return LEFT + (float) ((getWidth() - LEFT) * (timeOf(k) - timeOf(0)) / jmax(0.001, timeOf(length()) - timeOf(0))); }
    float ch() const { return (getHeight() - TOP - LANE) / (float) NROWS; }
    int stepAt(int x) const { int k = 0; while (k + 1 < length() && xOf(k + 1) <= x) ++k; return k; }
    int rowAt(int y) const { return jlimit(0, NROWS - 1, NROWS - 1 - (int) ((y - TOP) / ch())); }
    // ---- notes are stored per step, in BL voices; a note's id is voice * STEPS + first step
    int startOf(int i) const { while (i % STEPS > 0 && a.btie[i].load()) --i; return i; }
    int lengthOf(int i) const { int n = 1; while (i % STEPS + n < STEPS && a.bass[i + n].load() && a.btie[i + n].load()) ++n; return n; }
    Note read(int i) const { return { a.bass[i].load() - 1, a.bart[i].load(), a.bslide[i].load(), a.bvel[i].load(), a.bpan[i].load(), i % STEPS, lengthOf(i), i / STEPS, a.boff[i].load(), a.btrim[i].load() }; }
    void clearStep(int i) { a.bass[i] = 0; a.btie[i] = 0; a.bart[i] = 0; a.bslide[i] = 0; a.bvel[i] = 100; a.bpan[i] = 64; a.boff[i] = 0; a.btrim[i] = 0; }
    void removeNote(int i) { for (int k = lengthOf(i) - 1; k >= 0; --k) clearStep(i + k); }
    bool isFree(int voice, int start, int len) const
    {
        for (int k = 0; k < len; ++k) if (a.bass[voice * STEPS + start + k].load()) return false;
        return true;
    }
    void write(Note n)   // overlapping notes go to another voice; only the same key replaces
    {
        n.start = jlimit(0, length() - 1, n.start);
        if (n.length > length() - n.start) { n.length = length() - n.start; n.trim = 0; }
        n.length = jmax(1, n.length);
        for (int s = n.start; s < n.start + n.length; ++s)
            for (int l = 0; l < BL; ++l)
                if (a.bass[l * STEPS + s].load() == n.row + 1)
                    if (const auto other = read(startOf(l * STEPS + s)); n.begin() < other.finish() - 0.001 && other.begin() < n.finish() - 0.001)
                        removeNote(startOf(l * STEPS + s));
        int voice = isFree(n.voice, n.start, n.length) ? n.voice : -1;
        for (int l = 0; l < BL && voice < 0; ++l) if (isFree(l, n.start, n.length)) voice = l;
        if (voice < 0)   // all four busy here: the first one gives way
        {
            voice = 0;
            for (int s = n.start; s < n.start + n.length; ++s) if (a.bass[s].load()) removeNote(startOf(s));
        }
        const int first = voice * STEPS + n.start;
        for (int k = 0; k < n.length; ++k) { clearStep(first + k); a.bass[first + k] = n.row + 1; a.btie[first + k] = k > 0 ? 1 : 0; }
        a.bart[first] = n.art; a.bslide[first] = n.slide; a.bvel[first] = n.vel; a.bpan[first] = n.pan; a.boff[first] = n.off; a.btrim[first] = n.trim;
        selected = first;
    }
    void stretch(int by)
    {
        if (selected < 0 || a.bass[selected].load() == 0) return;
        auto n = read(selected);
        if (snap.getToggleState()) { n.length = jmax(1, n.length + by); n.trim = 0; }
        else n.span(n.begin(), n.finish() + by * 0.25);
        removeNote(selected); write(n); repaint();
    }
    void keep() { for (int i = 0; i < BSTEPS; ++i) { before.bass[i] = a.bass[i]; before.tie[i] = a.btie[i]; before.art[i] = a.bart[i]; before.sl[i] = a.bslide[i]; before.vel[i] = a.bvel[i]; before.pan[i] = a.bpan[i]; before.off[i] = a.boff[i]; before.trim[i] = a.btrim[i]; } }
    void restore() { for (int i = 0; i < BSTEPS; ++i) { a.bass[i] = before.bass[i]; a.btie[i] = before.tie[i]; a.bart[i] = before.art[i]; a.bslide[i] = before.sl[i]; a.bvel[i] = before.vel[i]; a.bpan[i] = before.pan[i]; a.boff[i] = before.off[i]; a.btrim[i] = before.trim[i]; } }
    void show(int s)
    {
        selected = s;
        style.setSelectedItemIndex(a.bart[s].load(), dontSendNotification); slide.setSelectedItemIndex(a.bslide[s].load(), dontSendNotification);
    }
    double posAt(int x) const   // step position with fraction
    {
        const int k = stepAt(jmax((int) LEFT, x));
        return jlimit(0.0, (double) length(), k + (x - xOf(k)) / (double) jmax(1.0f, xOf(k + 1) - xOf(k)));
    }
    float xPos(double q) const { const int k = jlimit(0, jmax(0, length() - 1), (int) q); return xOf(k) + (float) (q - k) * (xOf(k + 1) - xOf(k)); }
    // the note under the pointer, or -1
    int noteUnder(Point<int> p) const
    {
        const int s = stepAt(p.x), key = rowAt(p.y) + 1;
        const double q = posAt(p.x);
        for (int l = 0; l < BL; ++l)
            if (a.bass[l * STEPS + s].load() == key)
            {
                const int id = startOf(l * STEPS + s);
                if (const auto n = read(id); q >= n.begin() && q <= n.finish()) return id;
            }
        return -1;
    }
    // for the velocity / pan lane: the selected note if it covers this step, else the latest one
    int noteAt(int s) const
    {
        if (selected >= 0 && a.bass[selected].load() && s >= selected % STEPS && s < selected % STEPS + lengthOf(selected)) return selected;
        int best = -1;
        for (int l = 0; l < BL; ++l)
            if (a.bass[l * STEPS + s].load())
                if (const int i = startOf(l * STEPS + s); best < 0 || i % STEPS > best % STEPS) best = i;
        return best;
    }
    bool onEdge(int id, int x) const { const auto n = read(id); return x > xPos(n.finish()) - jmin(8.0f, (xPos(n.finish()) - xPos(n.begin())) * 0.35f); }
    void mouseMove(const MouseEvent& e) override
    {
        const int s = e.x >= LEFT && e.y >= TOP && e.y < getHeight() - LANE ? noteUnder(e.getPosition()) : -1;
        setMouseCursor(tool != 0 || s < 0 ? MouseCursor::NormalCursor : onEdge(s, e.x) ? MouseCursor::LeftRightResizeCursor : MouseCursor::DraggingHandCursor);
    }
    void setLane(const MouseEvent& e)
    {
        const int s = noteAt(stepAt(e.x));
        if (s < 0) return;
        const float v = jlimit(0.0f, 1.0f, (getHeight() - e.y) / (float) (LANE - 8));
        if (panLane) a.bpan[s] = roundToInt(v * 127); else a.bvel[s] = jmax(1, roundToInt(v * 127));
        repaint();
    }
    void mouseDown(const MouseEvent& e) override
    {
        drag = NONE;
        if (e.x < LEFT || e.y < TOP) return;
        if (e.y >= getHeight() - LANE) { drag = VALUE; setLane(e); return; }
        const int s = stepAt(e.x), hit = noteUnder(e.getPosition());
        if (tool == 2 || e.mods.isPopupMenu() || e.getNumberOfClicks() > 1)
        {
            if (hit >= 0) { removeNote(hit); if (selected == hit) selected = -1; }
            return;
        }
        if (tool == 1)   // cut a long note in two at the clicked place
        {
            if (hit < 0) return;
            auto first = read(hit), second = first;
            const double q = snap.getToggleState() ? (double) s : posAt(e.x);
            if (q <= first.begin() + 0.05 || q >= first.finish() - 0.05) return;
            first.span(first.begin(), q); second.span(q, second.finish()); second.slide = 0;
            removeNote(hit); write(first); write(second); show(selected);
            return;
        }
        keep();
        if (hit >= 0)
        {
            show(hit); moving = read(hit); a.auditionBass(moving.row); heard = moving.row; movingId = hit; grab = s - hit % STEPS; grabAt = posAt(e.x) - moving.begin();
            drag = onEdge(hit, e.x) ? RESIZE : MOVE;
            return;
        }
        drag = CREATE; anchor = s; anchorAt = posAt(e.x);
        auto n = fresh(rowAt(e.y));
        a.auditionBass(n.row); heard = n.row;
        if (snap.getToggleState()) n.start = s; else n.span(anchorAt, anchorAt + 1.0);
        write(n);
    }
    Note fresh(int row) const
    {
        Note n; n.row = row; n.art = style.getSelectedItemIndex(); n.slide = slide.getSelectedItemIndex();
        return n;
    }
    void mouseDrag(const MouseEvent& e) override
    {
        if (drag == VALUE) { if (e.x >= LEFT) setLane(e); return; }
        if (drag == NONE || (e.getDistanceFromDragStart() < 3)) return;
        const bool grid = snap.getToggleState();
        const int s = stepAt(jmax((int) LEFT, e.x));
        const double q = posAt(e.x);
        restore();
        if (drag == CREATE)
        {
            auto n = fresh(rowAt(e.getMouseDownY()));
            if (grid) { n.start = jmin(s, anchor); n.length = std::abs(s - anchor) + 1; }
            else n.span(jmin(q, anchorAt), jmax(q, anchorAt));
            write(n);
        }
        else
        {
            auto n = moving;
            removeNote(movingId);
            if (drag == RESIZE)
            {
                if (grid) { n.length = jmax(1, s - n.start + 1); n.trim = 0; }
                else n.span(n.begin(), q);
            }
            else
            {
                if (grid) n.start = jlimit(0, jmax(0, length() - n.length), s - grab);
                else { const double size = n.finish() - n.begin(), from = jlimit(0.0, jmax(0.0, length() - size), q - grabAt); n.span(from, from + size); }
                n.row = rowAt(e.y);
                if (n.row != heard) { heard = n.row; a.auditionBass(n.row); }
            }
            write(n);
        }
        repaint();
    }
    void mouseUp(const MouseEvent&) override { drag = NONE; }
    void paint(Graphics& g) override
    {
        g.fillAll(bg);
        const int n = length(), now = a.playStep.load(), bottom = getHeight() - LANE, m = a.get("meter");
        const Colour hue(partHue[P_BASS]);
        const double beat = 4.0 / meterDen[m], bar = beat * meterNum[m];
        auto onLine = [](double t, double unit) { return std::abs(t / unit - std::round(t / unit)) < 0.001; };
        g.setColour(dim); g.setFont(uiFont(10.0f, true));
        g.drawText("VOL", vol.getX() - 34, vol.getY(), 32, vol.getHeight(), Justification::centredRight);
        g.drawText("PAN", pan.getX() - 34, pan.getY(), 32, pan.getHeight(), Justification::centredRight);
        for (int r = 0; r < NROWS; ++r)
        {
            const float y = TOP + (NROWS - 1 - r) * ch();
            g.setColour(String("010100101010")[r % 12] == '1' ? panel.darker(0.5f) : panel);
            g.fillRect((float) LEFT, y, (float) (getWidth() - LEFT), ch() - 1);
            g.setColour(text); g.setFont(uiFont(10.0f));
            g.drawText(roots[r % 12] + String(1 + r / 12), 0, (int) y, LEFT - 6, (int) ch(), Justification::centredRight);
        }
        g.setColour(panel); g.fillRect(LEFT, bottom + 4, getWidth() - LEFT, LANE - 4);
        g.setColour(dim); g.setFont(uiFont(10.0f, true)); g.drawText(panLane ? "PAN" : "VEL", 0, bottom, LEFT - 6, LANE, Justification::centredRight);
        for (int s = 0; s < n; ++s)
        {
            const float x = xOf(s);
            const double at = timeOf(s);
            const bool isBar = onLine(at, bar), isBeat = onLine(at, beat);
            if (s == now) { g.setColour(hue.withAlpha(0.18f)); g.fillRect(x, (float) TOP, xOf(s + 1) - x, (float) (getHeight() - TOP)); }
            g.setColour(isBar ? Colours::white.withAlpha(0.55f) : isBeat ? Colours::white.withAlpha(0.28f) : Colours::white.withAlpha(0.12f));
            g.fillRect(x, (float) (isBar ? BAR : TOP), isBar ? 1.5f : 1.0f, (float) (getHeight() - (isBar ? BAR : TOP)));
            if (isBar) { g.setColour(text); g.setFont(uiFont(10.0f, true)); g.drawText(String((int) std::round(at / bar) + 1), (int) x + 4, BAR, 30, RULER, Justification::centredLeft); }
        }
        const char* mark[] = { "", "M", "I", "GH", "HA", "PR", "TAP", "SL", "POP", "GS", "PL" };
        const char* arrow[] = { "", " /", " ~", " <", " >", " +", " -" };
        for (int id = 0; id < BSTEPS; ++id)
        {
            const int s = id % STEPS, b = a.bass[id].load();
            if (s >= n || b <= 0 || a.btie[id].load()) continue;
            const auto shape = read(id);
            const float x = xPos(shape.begin());
            const Rectangle<float> note(x + 1.0f, TOP + (NROWS - b) * ch() + 1, jmax(3.0f, xPos(jmin((double) n, shape.finish())) - x - 2), ch() - 3);
            g.setColour(hue.withMultipliedBrightness(0.5f + 0.5f * a.bvel[id].load() / 127.0f)); g.fillRoundedRectangle(note, 2.0f);
            if (id == selected) { g.setColour(Colours::white); g.drawRoundedRectangle(note, 2.0f, 1.5f); }
            g.setColour(Colours::black); g.fillRect(note.getRight() - 4, note.getY() + 2, 1.5f, note.getHeight() - 4);   // stretch handle
            g.setFont(uiFont(9.0f, true));
            g.drawText(String(mark[jlimit(0, 10, a.bart[id].load())]) + arrow[jlimit(0, 6, a.bslide[id].load())], note.toNearestInt().reduced(2, 0), Justification::centredLeft);
            g.setColour(hue);
            if (panLane)
            {
                const float mid = bottom + 4 + (LANE - 4) * 0.5f, off = (a.bpan[id].load() - 64) / 64.0f * (LANE - 10) * 0.5f;
                g.fillRect(x + 3, jmin(mid, mid - off), 5.0f, jmax(2.0f, std::abs(off)));
            }
            else
            {
                const float h = a.bvel[id].load() / 127.0f * (LANE - 8);
                g.fillRect(x + 3, getHeight() - h, 5.0f, h);
            }
        }
    }
};

// keyboard split for live lead playing
struct SoloView : Component, Timer
{
    static constexpr int LOW = 24, HIGH = 108;   // seven octaves
    Arp& a; TextButton on, learn; ComboBox at;
    TextButton pick[LEADS], load[LEADS], open[LEADS], remove[LEADS], octDown[LEADS], oct[LEADS], octUp[LEADS];
    ComboBox sound[LEADS]; Slider vol[LEADS];
    std::function<void(int)> onLoad, onOpen;
    SoloView(Arp& p) : a(p)
    {
        addAndMakeVisible(on); addAndMakeVisible(learn); addAndMakeVisible(at);
        for (int n = LOW; n <= HIGH; ++n) at.addItem(MidiMessage::getMidiNoteName(n, true, true, 3), n);
        on.onClick = [this] { a.splitOn = !a.splitOn.load(); timerCallback(); };
        learn.onClick = [this] { a.splitLearn = !a.splitLearn.load(); timerCallback(); };
        at.onChange = [this] { if (at.getSelectedId() > 0) a.splitNote = at.getSelectedId(); };
        for (int i = 0; i < LEADS; ++i)
        {
            for (Component* c : std::initializer_list<Component*> { &pick[i], &sound[i], &load[i], &open[i], &remove[i], &vol[i], &octDown[i], &oct[i], &octUp[i] }) addAndMakeVisible(c);
            octDown[i].setButtonText("-"); octUp[i].setButtonText("+");
            octDown[i].setTooltip("Octave down"); octUp[i].setTooltip("Octave up"); oct[i].setTooltip("Click to reset the octave");
            octDown[i].onClick = [this, i] { a.leadOct[i] = jmax(-3, a.leadOct[i].load() - 1); timerCallback(); };
            octUp[i].onClick = [this, i] { a.leadOct[i] = jmin(3, a.leadOct[i].load() + 1); timerCallback(); };
            oct[i].onClick = [this, i] { a.leadOct[i] = 0; timerCallback(); };
            pick[i].setButtonText("SOUND " + String(i + 1)); open[i].setButtonText("Open"); remove[i].setButtonText("Remove");
            for (int k = 0; k < LEAD_TONES; ++k) sound[i].addItem(leadSoundName[k], k + 1);
            vol[i].setSliderStyle(Slider::LinearHorizontal); vol[i].setTextBoxStyle(Slider::NoTextBox, false, 0, 0); vol[i].setRange(0, 100, 1);
            vol[i].setColour(Slider::thumbColourId, K(partHue[P_SOLO]));
            pick[i].onClick = [this, i] { a.leadSlot = i; };
            sound[i].onChange = [this, i] { a.leadSound[i] = sound[i].getSelectedItemIndex(); };
            vol[i].onValueChange = [this, i] { a.leadVol[i] = (int) vol[i].getValue(); };
            load[i].onClick = [this, i] { if (onLoad) onLoad(i); };
            open[i].onClick = [this, i] { if (onOpen) onOpen(i); };
            remove[i].onClick = [this, i] { a.removeInstrument(Arp::leadHost(i)); };
        }
        startTimerHz(30);
    }
    void timerCallback() override
    {
        for (int i = 0; i < LEADS; ++i)
        {
            auto* inst = a.host[Arp::leadHost(i)].inst.get();
            pick[i].setToggleState(a.leadSlot.load() == i, dontSendNotification);
            sound[i].setSelectedItemIndex(a.leadSound[i].load(), dontSendNotification); sound[i].setEnabled(inst == nullptr);
            load[i].setButtonText(inst != nullptr ? "VST: " + inst->getName() : String("Load VST..."));
            open[i].setEnabled(inst != nullptr); remove[i].setEnabled(inst != nullptr);
            const int o = a.leadOct[i].load();
            oct[i].setButtonText("OCT " + String(o > 0 ? "+" : "") + String(o));
            if (!vol[i].isMouseButtonDown()) vol[i].setValue(a.leadVol[i].load(), dontSendNotification);
        }
        on.setButtonText(a.splitOn.load() ? "Split: ON" : "Split: OFF"); on.setToggleState(a.splitOn.load(), dontSendNotification);
        learn.setButtonText(a.splitLearn.load() ? "Press a key..." : "Set split from keyboard"); learn.setToggleState(a.splitLearn.load(), dontSendNotification);
        at.setSelectedId(a.splitNote.load(), dontSendNotification);
        if (isVisible()) repaint();
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced(20).withTrimmedTop(-8).removeFromTop(32);
        on.setBounds(r.removeFromLeft(130)); r.removeFromLeft(10);
        at.setBounds(r.removeFromLeft(110)); r.removeFromLeft(10);
        learn.setBounds(r.removeFromLeft(210));
        const int h = jmin(40, (getHeight() - 196) / LEADS);
        for (int i = 0; i < LEADS; ++i)
        {
            auto row = Rectangle<int>(20, 190 + i * h, getWidth() - 40, h - 4);
            pick[i].setBounds(row.removeFromLeft(110)); row.removeFromLeft(8);
            sound[i].setBounds(row.removeFromLeft(160)); row.removeFromLeft(8);
            octDown[i].setBounds(row.removeFromLeft(34)); row.removeFromLeft(2);
            oct[i].setBounds(row.removeFromLeft(64)); row.removeFromLeft(2);
            octUp[i].setBounds(row.removeFromLeft(34)); row.removeFromLeft(8);
            load[i].setBounds(row.removeFromLeft(200)); row.removeFromLeft(8);
            open[i].setBounds(row.removeFromLeft(80)); row.removeFromLeft(8);
            remove[i].setBounds(row.removeFromLeft(80)); row.removeFromLeft(16);
            vol[i].setBounds(row);
        }
    }
    Rectangle<float> keys() const { return getLocalBounds().toFloat().reduced(20).withTrimmedTop(52).withHeight(88); }
    static bool black(int n) { return String("010100101010")[n % 12] == '1'; }
    static int whitesBelow(int n) { int c = 0; for (int k = LOW; k < n; ++k) if (!black(k)) ++c; return c; }
    Rectangle<float> keyRect(int n) const
    {
        const auto k = keys();
        const float w = k.getWidth() / (float) whitesBelow(HIGH + 1);
        const float x = k.getX() + whitesBelow(n) * w;
        return black(n) ? Rectangle<float>(x - w * 0.32f, k.getY(), w * 0.64f, k.getHeight() * 0.62f) : Rectangle<float>(x, k.getY(), w - 1, k.getHeight());
    }
    void mouseDown(const MouseEvent& e) override
    {
        for (int pass = 0; pass < 2; ++pass)   // black keys lie on top
            for (int n = LOW; n <= HIGH; ++n)
                if (black(n) == (pass == 0) && keyRect(n).contains(e.position)) { a.splitNote = n; a.splitOn = true; timerCallback(); return; }
    }
    void paint(Graphics& g) override
    {
        g.fillAll(panel);
        const int split = a.splitNote.load();
        const bool active = a.splitOn.load();
        const Colour left(partHue[P_CHORD]), right(partHue[P_SOLO]);
        for (int pass = 0; pass < 2; ++pass)
            for (int n = LOW; n <= HIGH; ++n)
            {
                if (black(n) != (pass == 1)) continue;
                const Colour zone = active && n >= split ? right : left;
                Colour c = black(n) ? zone.withMultipliedBrightness(0.28f) : zone.withMultipliedSaturation(0.45f).withMultipliedBrightness(0.85f);
                if (a.soloLit[n].load()) c = Colours::white;
                g.setColour(c); g.fillRoundedRectangle(keyRect(n), 2.0f);
                if (n % 12 == 0) { g.setColour(Colours::black); g.setFont(uiFont(9.0f, true)); g.drawText("C" + String(n / 12 - 2), keyRect(n).withTrimmedTop(62).toNearestInt(), Justification::centred); }
            }
        const auto k = keys();
        g.setFont(uiFont(13.0f, true));
        g.setColour(left); g.drawText("CHORDS / ACCOMPANIMENT", k.withY(k.getBottom() + 4).withHeight(20).toNearestInt(), Justification::centredLeft);
        if (active)
        {
            g.setColour(right); g.drawText("LEAD", k.withY(k.getBottom() + 4).withHeight(20).toNearestInt(), Justification::centredRight);
            const float x = keyRect(split).getX();
            g.setColour(Colours::white); g.fillRect(x - 1, k.getY() - 6, 2.0f, k.getHeight() + 12);
        }
    }
};

// right-click on LOOP / LOOP MACHINE: pick one of the eight pages
static void showPageMenu(Arp& a, Component& at, bool machine, std::function<void()> done)
{
    PopupMenu menu;
    menu.setLookAndFeel(&at.getLookAndFeel());
    const int now = machine ? a.clPage.load() : a.loopPage.load();
    for (int pg = 0; pg < Arp::PAGES; ++pg)
    {
        int files = 0;
        if (machine) { for (auto& l : a.chordLoops[pg]) files += l.path.isNotEmpty(); }
        else { for (auto& l : a.loops[pg]) files += l.path.isNotEmpty(); }
        menu.addItem(pg + 1, "Page " + String(pg + 1) + (files > 0 ? "   (" + String(files) + ")" : String()), true, pg == now);
    }
    menu.showMenuAsync(PopupMenu::Options().withTargetComponent(at), [&a, machine, done, safe = Component::SafePointer<Component>(&at)](int id)
    {
        if (safe == nullptr || id <= 0) return;
        a.previewLoop = -1;
        (machine ? a.clPage : a.loopPage) = id - 1;
        done();
    });
}

struct LoopView : Component, Timer
{
    Arp& a; TextButton load { "Import" }, remove { "Remove" }, warp { "Fit tempo" }, reverse { "Reverse" }, half { "BPM /2" }, twice { "BPM x2" }; ComboBox beats, length, hits; TextButton markers { "Warp hits" }, pageBtn { "Page 1" };
    int mark = -1;
    int page() const { return machine() ? a.clPage.load() : a.loopPage.load(); }
    void pageChanged() { error = {}; drag = -1; mark = -1; setEditing(false); resized(); repaint(); }
    void choosePage(Component& at) { showPageMenu(a, at, machine(), [safe = Component::SafePointer<LoopView>(this)] { if (safe != nullptr) safe->pageChanged(); }); }
    // loop machine: the pads fill the view; right-click opens one pad in a large editor
    bool editing = false;
    int dragOver = -1;   // pad under a file being dragged in
    TextButton back { "< Loops" }, play { "Play" };
    std::function<void()> onEditChange;
    void setEditing(bool on) { if (editing == on) return; editing = on; drag = -1; mark = -1; resized(); if (onEditChange) onEditChange(); repaint(); }
    int previewId(int k) const { return a.clPage.load() * Arp::CLOOPS + k; }
    void togglePreview(int k) { const int id = previewId(k); a.previewLoop = a.previewLoop.load() == id || a.chordAt(id).source.getNumSamples() == 0 ? -1 : id; }
    Slider fileBpm; Label bpmLabel;
    Knobs knobs; int drag = -1; double dragBpm = 0;
    std::unique_ptr<Audition> preview;
    std::unique_ptr<FileChooser> chooser;
    String error;
    void showSlotMenu(int k)   // a member function: MSVC mis-reads "this" in a capture inside a nested lambda
    {
        select(k);
        auto menu = *chordPick.getRootMenu();
        menu.setLookAndFeel(&getLookAndFeel());
        menu.showMenuAsync(PopupMenu::Options().withTargetComponent(slotBtn[k]), [safe = Component::SafePointer<LoopView>(this), k](int id)
        { if (safe != nullptr && id > 0) { safe->a.clSel = k; safe->chordPick.setSelectedId(id, sendNotificationSync); } });
    }
    LoopView(Arp& p) : a(p)
    {
        addAndMakeVisible(load); addAndMakeVisible(remove); addAndMakeVisible(beats);
        addAndMakeVisible(pageBtn);
        pageBtn.onClick = [this] { choosePage(pageBtn); };
        for (int n : { 1, 2, 4, 8, 12, 16, 24, 32, 48, 64, 128 }) beats.addItem(String(n) + " beats", n);
        beats.onChange = [this] { if (beats.getSelectedId() > 0) { a.curLoop().fileBpm = 0; a.curLoop().marks.clear(); a.curLoop().beats = beats.getSelectedId(); a.curLoop().changed = true; } };
        bpmLabel.setText("File BPM", dontSendNotification); bpmLabel.setJustificationType(Justification::centredRight);
        fileBpm.setSliderStyle(Slider::IncDecButtons); fileBpm.setTextBoxStyle(Slider::TextBoxLeft, false, 62, 24); fileBpm.setRange(40, 300, 0.1);
        fileBpm.onValueChange = [this]
        {
            auto& l = a.curLoop();
            if (l.source.getNumSamples() == 0) return;
            l.fileBpm = roundToInt(fileBpm.getValue() * 10); l.warp = 1; l.marks.clear();
            l.beats = jlimit(1, 256, roundToInt(regionSeconds() * fileBpm.getValue() / 60.0)); l.changed = true; repaint();
        };
        addAndMakeVisible(bpmLabel); addAndMakeVisible(fileBpm);
        remove.onClick = [this] { a.previewLoop = -1; a.curLoop().clear(); repaint(); };
        load.onClick = [this]
        {
            Audition::browse(a.samples, preview, chooser, "Import loop", [this](File f)
            {
                error = a.curLoop().load(f) ? String() : String("Could not read this file (WAV or MP3, up to 2 minutes).");
                repaint();
            });
        };
        for (Component* c : std::initializer_list<Component*> { &warp, &reverse, &half, &twice }) addAndMakeVisible(c);
        warp.onClick = [this] { auto& l = a.curLoop(); l.warp = !l.warp.load(); l.changed = true; };
        reverse.onClick = [this] { auto& l = a.curLoop(); l.reverse = !l.reverse.load(); l.marks.clear(); l.changed = true; };
        half.onClick = [this] { auto& l = a.curLoop(); l.fileBpm = 0; l.marks.clear(); l.beats = jmax(1, l.beats.load() / 2); l.changed = true; };
        twice.onClick = [this] { auto& l = a.curLoop(); l.fileBpm = 0; l.marks.clear(); l.beats = jmin(256, l.beats.load() * 2); l.changed = true; };
        length.addItemList(playLengths, 1);
        length.onChange = [this] { a.curLoop().playLen = length.getSelectedItemIndex(); };
        hits.addItemList({ "Hits to 1/4", "Hits to 1/8", "Hits to 1/16", "Reset hits" }, 1);
        hits.setTextWhenNothingSelected("Quantize");
        hits.onChange = [this]
        {
            const int k = hits.getSelectedItemIndex();
            if (k < 0) return;
            static const double grid[] = { 1.0, 0.5, 0.25 };
            auto& l = a.curLoop();
            if (k < 3) { l.findMarks(grid[k]); markers.setToggleState(true, dontSendNotification); }
            else { l.marks.clear(); l.changed = true; }
            hits.setSelectedId(0, dontSendNotification); repaint();
        };
        markers.setClickingTogglesState(true);
        markers.onClick = [this]
        {
            auto& l = a.curLoop();
            if (markers.getToggleState() && l.marks.empty()) l.findMarks(0.0);
            repaint();
        };
        for (Component* c : std::initializer_list<Component*> { &length, &markers, &hits }) addAndMakeVisible(c);
        addChildComponent(back); addChildComponent(play);
        back.onClick = [this] { setEditing(false); };
        play.onClick = [this] { togglePreview(a.clSel.load()); };
        setWantsKeyboardFocus(true);
        for (int k = 0; k < Arp::CLOOPS; ++k)
        {
            addChildComponent(slotBtn[k]);
            slotBtn[k].setButtonText(String(k + 1));
            slotBtn[k].onClick = [this, k] { showSlotMenu(k); };
        }
        addChildComponent(chordPick);
        chordPick.addItem("- (empty)", 1);
        for (int r = 0; r < 12; ++r)
        {
            PopupMenu keys;
            for (int q = 0; q < 6; ++q) keys.addItem(r * 6 + q + 2, roots[r] + quals[q]);
            chordPick.getRootMenu()->addSubMenu(roots[r], keys);
        }
        addChildComponent(bassPick);
        bassPick.addItem("Bass: any", 1);
        for (int n = 0; n < 12; ++n) bassPick.addItem("/ " + roots[n], n + 2);
        chordPick.onChange = bassPick.onChange = [this]
        {
            const int c = chordPick.getSelectedId() - 1, b = bassPick.getSelectedId() - 1, sel = a.clSel.load(), pg = a.clPage.load();
            if (c < 0 || b < 0) return;
            for (int k = 0; k < Arp::CLOOPS; ++k)   // one loop per chord on each page
                if (c > 0 && k != sel && a.clChord[pg][k].load() == c && a.clBass[pg][k].load() == b) a.clChord[pg][k] = 0;
            a.clChord[pg][sel] = c; a.clBass[pg][sel] = b;
        };
        const char* names[] = { "Start", "End", "Gain 0.1 dB", "Pitch st", "Pan  L / R" };
        const int lo[] = { 0, 0, -360, -24, -100 }, hi[] = { 10000, 10000, 240, 24, 100 };
        for (int i = 0; i < 5; ++i)
            knobs.add(*this, names[i], lo[i], hi[i]).onValueChange = [this, i]
            { target(i)->store((int) knobs.box[i]->getValue()); if (i < 2) a.curLoop().marks.clear(); a.curLoop().changed = true; repaint(); };
        startTimerHz(30);
    }
    std::atomic<int>* target(int i) { auto& l = a.curLoop(); std::atomic<int>* t[] = { &l.start, &l.end, &l.gain, &l.pitch, &l.pan }; return t[i]; }
    TextButton slotBtn[Arp::CLOOPS]; ComboBox chordPick, bassPick; int shownMode = -1;
    bool machine() const { return a.get("section") == P_CL; }
    void select(int k) { a.clSel = k; error = {}; drag = -1; mark = -1; timerCallback(); }
    String chordText(int k) const
    {
        const int pg = a.clPage.load(), c = a.clChord[pg][k].load() - 1, b = a.clBass[pg][k].load() - 1;
        return c < 0 ? String("-") : roots[c / 6] + quals[c % 6] + (b >= 0 ? "/" + roots[b] : String());
    }
    Rectangle<int> padRect(int k) const
    {
        const auto r = getLocalBounds().reduced(10).withTrimmedTop(80);
        return { r.getX() + (k % 6) * r.getWidth() / 6, r.getY() + (k / 6) * r.getHeight() / 4, r.getWidth() / 6 - 6, r.getHeight() / 4 - 6 };
    }
    int padAt(Point<int> p) const { for (int k = 0; k < Arp::CLOOPS; ++k) if (machine() && !editing && padRect(k).contains(p)) return k; return -1; }
    Rectangle<int> wave() const
    {
        if (machine()) return getLocalBounds().reduced(16).withTrimmedTop(154);
        return getLocalBounds().reduced(16).withTrimmedTop(128).withTrimmedLeft(150);
    }
    bool keyPressed(const KeyPress& k) override { if (editing && k == KeyPress::escapeKey) { setEditing(false); return true; } return false; }
    double regionSeconds() const { auto& l = a.curLoop(); return l.source.getNumSamples() / l.sourceRate * jmax(1, l.end.load() - l.start.load()) / 10000.0; }
    double loopTempo() const
    {
        auto& l = a.curLoop();
        return l.fileBpm.load() > 0 ? l.fileBpm.load() / 10.0 : l.beats.load() * 60.0 / regionSeconds();
    }
    void mouseDown(const MouseEvent& e) override
    {
        if (e.mods.isPopupMenu() && (machine() ? !editing && padAt(e.getPosition()) < 0 : !(warping() && wave().expanded(8, 20).contains(e.getPosition()))))
        { choosePage(pageBtn); return; }
        if (machine() && !editing)   // click: hear the loop; right-click: edit it
        {
            if (const int k = padAt(e.getPosition()); k >= 0)
            {
                select(k);
                if (e.mods.isPopupMenu()) { setEditing(true); grabKeyboardFocus(); }
                else togglePreview(k);
            }
            return;
        }
        auto& l = a.curLoop(); drag = -1; mark = -1;
        if (warping())   // grab the nearest hit
        {
            if (!wave().expanded(8, 20).contains(e.getPosition())) return;
            float best = 9.0f;
            for (int i = 0; i < (int) l.marks.size(); ++i)
                if (const float d = std::abs(e.x - beatX(l.marks[(size_t) i].dst / 1000.0)); d < best) { best = d; mark = i; }
            if (mark >= 0 && (e.getNumberOfClicks() > 1 || e.mods.isPopupMenu()))   // back to where it was recorded
            { l.moveMark(mark, l.natural(l.marks[(size_t) mark])); mark = -1; repaint(); }
            return;
        }
        if (!wave().expanded(0, 20).contains(e.getPosition()) || l.source.getNumSamples() == 0) return;
        const int v = (e.x - wave().getX()) * 10000 / jmax(1, wave().getWidth());
        drag = std::abs(v - l.start.load()) < std::abs(v - l.end.load()) ? 0 : 1;
        dragBpm = loopTempo();
    }
    bool warping() const { return markers.getToggleState() && a.curLoop().source.getNumSamples() > 0; }
    float beatX(double beat) const { return wave().getX() + (float) (wave().getWidth() * beat / a.curLoop().beats.load()); }
    void mouseDrag(const MouseEvent& e) override
    {
        if (mark >= 0)
        {
            double beat = (e.x - wave().getX()) * (double) a.curLoop().beats.load() / jmax(1, wave().getWidth());
            if (!e.mods.isShiftDown()) beat = std::round(beat * 4) / 4;   // 1/16; Shift = free
            a.curLoop().moveMark(mark, beat); repaint(); return;
        }
        if (drag < 0) return;
        auto& l = a.curLoop();
        const int v = jlimit(0, 10000, (e.x - wave().getX()) * 10000 / jmax(1, wave().getWidth()));
        target(drag)->store(drag == 0 ? jmin(v, l.end.load() - 50) : jmax(v, l.start.load() + 50));
        l.marks.clear(); repaint();
    }
    void mouseUp(const MouseEvent&) override   // trimming keeps the loop's tempo
    {
        mark = -1;
        if (drag < 0) return;
        auto& l = a.curLoop(); l.marks.clear(); l.beats = jlimit(1, 256, roundToInt(dragBpm * regionSeconds() / 60.0)); l.changed = true; drag = -1;
    }
    void timerCallback() override
    {
        if (!isVisible() || !machine()) { a.previewLoop = -1; setEditing(false); }
        if (!isVisible()) return;
        const int sel = a.clSel.load();
        if (shownMode != (int) machine()) { shownMode = machine(); load.setButtonText(machine() ? "Import file" : "Import"); resized(); }
        for (int k = 0; k < Arp::CLOOPS; ++k) { slotBtn[k].setVisible(machine() && !editing); slotBtn[k].setToggleState(k == sel, dontSendNotification); }
        const bool grid = machine() && !editing, form = !grid;
        chordPick.setVisible(machine() && editing); bassPick.setVisible(machine() && editing);
        back.setVisible(machine() && editing); play.setVisible(machine() && editing);
        play.setButtonText(a.previewLoop.load() == previewId(sel) ? "Stop" : "Play");
        pageBtn.setVisible(!(machine() && editing)); pageBtn.setButtonText("Page " + String(page() + 1));
        for (Component* c : std::initializer_list<Component*> { &remove, &beats, &length, &bpmLabel, &fileBpm, &warp, &reverse, &half, &twice, &markers, &hits }) c->setVisible(form);
        for (auto* k : knobs.box) k->setVisible(form);
        for (auto* k : knobs.label) k->setVisible(form);
        chordPick.setSelectedId(a.clChord[a.clPage.load()][sel].load() + 1, dontSendNotification);
        bassPick.setSelectedId(a.clBass[a.clPage.load()][sel].load() + 1, dontSendNotification);
        const int n = a.curLoop().beats.load();
        if (beats.indexOfItemId(n) < 0) beats.addItem(String(n) + " beats", n);
        beats.setSelectedId(n, dontSendNotification);
        length.setSelectedItemIndex(a.curLoop().playLen.load(), dontSendNotification);
        for (int i = 0; i < 5; ++i) if (!knobs.box[i]->isMouseButtonDown()) knobs.box[i]->setValue(target(i)->load(), dontSendNotification);
        warp.setToggleState(a.curLoop().warp.load() != 0, dontSendNotification);
        if (a.curLoop().source.getNumSamples() > 0 && !fileBpm.isMouseButtonDown(true) && !fileBpm.hasKeyboardFocus(true))
            fileBpm.setValue(loopTempo(), dontSendNotification);
        reverse.setToggleState(a.curLoop().reverse.load() != 0, dontSendNotification);
        repaint();
    }
    void resized() override
    {
        if (machine() && !editing)
        {
            auto top = getLocalBounds().reduced(10);
            auto first = top.removeFromTop(28);
            load.setBounds(first.removeFromLeft(130)); first.removeFromLeft(8);
            pageBtn.setBounds(first.removeFromLeft(90));
            auto strip = top.withTrimmedTop(4).removeFromTop(24);
            for (int k = 0; k < Arp::CLOOPS; ++k) slotBtn[k].setBounds(strip.removeFromLeft(strip.getWidth() / (Arp::CLOOPS - k)).reduced(2, 0));
            return;
        }
        if (machine())   // the editor: controls in two rows, the rest is waveform
        {
            auto p = getLocalBounds().reduced(16);
            auto row = p.removeFromTop(32);
            auto put = [&row](Component& c, int w) { c.setBounds(row.removeFromLeft(w)); row.removeFromLeft(8); };
            put(back, 100); put(play, 90); put(load, 110); put(remove, 90); put(chordPick, 100); put(bassPick, 110);
            put(beats, 110); put(length, 125); put(bpmLabel, 72); put(fileBpm, 130);
            p.removeFromTop(6);
            row = p.removeFromTop(42);
            const int kw = jmin(150, row.getWidth() / 5 - 8);
            for (int i = 0; i < 5; ++i) { knobs.place(i, row.removeFromLeft(kw)); row.removeFromLeft(8); }
            row = row.withTrimmedTop(12);
            put(warp, 90); put(reverse, 90); put(half, 80); put(twice, 80); put(markers, 105); put(hits, 125);
            return;
        }
        auto r = getLocalBounds().reduced(16).removeFromTop(32);
        pageBtn.setBounds(r.removeFromRight(84));   // first row, far right
        load.setBounds(r.removeFromLeft(100)); r.removeFromLeft(8);
        remove.setBounds(r.removeFromLeft(80)); r.removeFromLeft(8);
        beats.setBounds(r.removeFromLeft(110));
        bpmLabel.setBounds(r.removeFromLeft(72)); fileBpm.setBounds(r.removeFromLeft(130).reduced(2, 2));
        r = getLocalBounds().reduced(16).withTrimmedTop(40).removeFromTop(32);   // second row
        length.setBounds(r.removeFromLeft(130)); r.removeFromLeft(8);
        markers.setBounds(r.removeFromLeft(105)); r.removeFromLeft(8);
        hits.setBounds(r.removeFromLeft(125));
        auto side = getLocalBounds().reduced(16).withTrimmedTop(108).removeFromLeft(138);
        for (int i = 0; i < 5; ++i) knobs.place(i, side.removeFromTop(42));
        auto row = side.removeFromTop(28); warp.setBounds(row.removeFromLeft(68)); reverse.setBounds(row.withTrimmedLeft(2));
        row = side.removeFromTop(28).withTrimmedTop(2); half.setBounds(row.removeFromLeft(68)); twice.setBounds(row.withTrimmedLeft(2));
    }
    void paint(Graphics& g) override
    {
        g.fillAll(panel);
        auto area = wave();
        g.setColour(text); g.setFont(uiFont(13.0f));
        auto& loop = a.curLoop();
        const char* scenes[] = { "INTRO", "VAR 1", "VAR 2", "VAR 3", "VAR 4", "FILL 1", "FILL 2", "FILL 3", "FILL 4", "ENDING" };
        const auto& b = loop.source;
        const bool has = b.getNumSamples() > 0;
        const String where = "P" + String(page() + 1) + " " + (machine() ? "LOOP " + String(a.clSel.load() + 1) : String(scenes[a.scene.load()]));
        if (machine() && !editing)
        {
            for (int k = 0; k < Arp::CLOOPS; ++k)
            {
                const int pg = a.clPage.load();
                const auto& l = a.chordLoops[pg][k];
                const bool playing = a.shownLoop[pg].load() == Arp::machineIndex(pg, k) || a.previewLoop.load() == previewId(k);
                const auto pad = padRect(k).toFloat();
                g.setColour(k == dragOver ? noteCol.withAlpha(0.45f) : playing ? K(0xff2f7d4f) : l.source.getNumSamples() > 0 ? K(0xff1f3a52) : bg); g.fillRoundedRectangle(pad, 6);
                g.setColour(k == a.clSel.load() ? noteCol : text.withAlpha(0.25f)); g.drawRoundedRectangle(pad, 6, k == a.clSel.load() ? 2.0f : 1.0f);
                g.setColour(text); g.setFont(uiFont(13.0f, true));
                g.drawFittedText(String(k + 1) + "   " + chordText(k) + "\n" + (l.path.isEmpty() ? String("empty") : File(l.path).getFileNameWithoutExtension()), padRect(k).reduced(4), Justification::centred, 2);
                const auto b = slotBtn[k].getBounds();
                g.setFont(uiFont(10.0f, true)); g.drawFittedText(chordText(k), b.getX() - 1, b.getBottom() + 2, b.getWidth() + 2, 16, Justification::centred, 1, 0.6f);
            }
            g.setColour(dim); g.setFont(uiFont(13.0f));
            g.drawText(error.isNotEmpty() ? error : String("Click = play / stop     Right-click = edit     Drag WAV or MP3 files onto a pad"),
                       getLocalBounds().reduced(10).removeFromTop(28).withTrimmedLeft(240), Justification::centredLeft);
            return;
        }
        String head = (machine() ? where : "Loop of " + where) + "  -  drag a WAV or MP3 file here";
        if (has) head = where + ":  " + File(loop.path).getFileName() + "   |   " + String(loop.sourceRate / 1000.0, 1) + " kHz   |   "
                        + String(loopTempo(), 2) + " BPM  ->  " + String(a.bpmNow.load(), 2) + " BPM";
        g.drawText(head, getLocalBounds().reduced(16).withTrimmedTop(machine() ? 88 : 76).withHeight(22), Justification::centredLeft);
        if (error.isNotEmpty() || !has)
        {
            g.drawText(error.isNotEmpty() ? error : loop.path.isNotEmpty() ? "File not found: " + loop.path : String("No loop loaded"), area, Justification::centred);
            return;
        }
        g.setColour(bg); g.fillRect(area);
        const bool rev = loop.reverse.load() != 0;
        const bool heard = machine() && a.previewLoop.load() == previewId(a.clSel.load());
        auto playhead = [&](float from, float to) { if (heard) { g.setColour(Colours::white); g.fillRect(from + (to - from) * a.previewAt.load(), (float) area.getY(), 2.0f, (float) area.getHeight()); } };
        if (warping())   // the warped result on the beat grid, with a handle on every hit
        {
            drawWave(g, loop.ready, area, false);
            const int count = loop.beats.load();
            for (int k = 0; k <= count * 4; ++k)
            {
                const bool isBeat = k % 4 == 0;
                if (!isBeat && area.getWidth() < count * 24) continue;
                g.setColour(text.withAlpha(k % 16 == 0 ? 0.6f : isBeat ? 0.35f : 0.1f)); g.fillRect(beatX(k / 4.0), (float) area.getY(), 1.0f, (float) area.getHeight());
            }
            g.setColour(K(0xffffc53d));
            for (auto& m : loop.marks)
            {
                const float x = beatX(m.dst / 1000.0);
                g.fillRect(x - 0.5f, (float) area.getY(), 1.5f, (float) area.getHeight());
                Path tip; tip.addTriangle(x - 6, area.getY() - 12.0f, x + 6, area.getY() - 12.0f, x, (float) area.getY()); g.fillPath(tip);
            }
            g.setColour(text); g.setFont(uiFont(11.0f));
            playhead((float) area.getX(), (float) area.getRight());
            g.setColour(text);
            g.drawText("Drag a yellow hit to a line (Shift = free, double-click = undo)", area.reduced(6).removeFromBottom(16), Justification::centredRight);
            return;
        }
        drawWave(g, b, area, rev);
        const float x1 = area.getX() + area.getWidth() * loop.start.load() / 10000.0f, x2 = area.getX() + area.getWidth() * loop.end.load() / 10000.0f;
        g.setFont(uiFont(10.0f));
        const int count = loop.beats.load();
        for (int k = 0; k < count; ++k)   // bar.beat ruler
        {
            const float x = x1 + (x2 - x1) * k / count;
            g.setColour(text.withAlpha(k % 4 == 0 ? 0.5f : 0.18f)); g.fillRect(x, (float) area.getY(), 1.0f, (float) area.getHeight());
            if (count <= 32 || k % 4 == 0) g.drawText(String(k / 4 + 1) + (k % 4 ? "." + String(k % 4 + 1) : String()), (int) x + 2, area.getY() - 16, 30, 14, Justification::centredLeft);
        }
        g.setColour(Colours::black.withAlpha(0.55f));
        g.fillRect((float) area.getX(), (float) area.getY(), x1 - area.getX(), (float) area.getHeight());
        g.fillRect(x2, (float) area.getY(), area.getRight() - x2, (float) area.getHeight());
        playhead(x1, x2);
        g.setColour(noteCol); g.fillRect(x1, area.getY() - 3.0f, x2 - x1, 3.0f);
        g.fillRect(x1 - 1, (float) area.getY(), 2.0f, (float) area.getHeight()); g.fillRect(x2 - 1, (float) area.getY(), 2.0f, (float) area.getHeight());
    }
};

// SYN: a click opens the part's sampler, a right-click switches the built-in sound on or off
struct SynButton : TextButton
{
    std::function<void(bool)> onPick;
    void clicked(const ModifierKeys& m) override { if (onPick) onPick(m.isPopupMenu()); }
};
struct Mixer : Component, Timer
{
    Arp& a;
    std::function<void(int, Component&)> onPage;
    PageButton name[PARTS];
    TextButton m[PARTS], s[PARTS];
    SynButton syn[PARTS];
    std::function<void(int)> onSynth;
    Slider vol[PARTS];
    std::function<void(int)> onSelect;
    Mixer(Arp& p) : a(p)
    {
        for (int i = 0; i < PARTS; ++i)
        {
            name[i].setButtonText(partName[i]); m[i].setButtonText("M"); s[i].setButtonText("S"); syn[i].setButtonText("SYN");
            for (auto* b : { static_cast<TextButton*>(&name[i]), &m[i], &s[i], static_cast<TextButton*>(&syn[i]) }) addAndMakeVisible(b);
            syn[i].setVisible(i != P_LOOP);
            syn[i].setTooltip(i == P_CL ? "Loop sync" : i == P_DRUM ? "Click: Drum Rack. Right-click: built-in sound on / off." : "Click: sampler. Right-click: built-in sound on / off.");
            name[i].onClick = [this, i] { if (onSelect) onSelect(i); };
            if (i == P_LOOP || i == P_CL || i == P_DRUM || i == P_SOLO) name[i].onRight = [this, i] { if (onPage) onPage(i, name[i]); };
            m[i].onClick = [this, i] { a.pMute[i] = !a.pMute[i].load(); };
            s[i].onClick = [this, i] { a.pSolo[i] = !a.pSolo[i].load(); };
            syn[i].onPick = [this, i](bool right)
            {
                if (i == P_CL) a.clSync = !a.clSync.load();
                else if (right) a.pSynth[i] = !a.pSynth[i].load();
                else if (onSynth) onSynth(i);
            };
            vol[i].setSliderStyle(Slider::LinearVertical); vol[i].setTextBoxStyle(Slider::NoTextBox, false, 0, 0);
            vol[i].setRange(0, 100, 1); addAndMakeVisible(vol[i]);
            vol[i].onValueChange = [this, i] { a.pVol[i] = (int) vol[i].getValue(); };
            vol[i].onDragStart = [this, i] { if (a.mapMode) a.mixLearn = i; };
        }
        startTimerHz(10); timerCallback();
    }
    void timerCallback() override
    {
        for (int i = 0; i < PARTS; ++i)
        {
            name[i].setToggleState(a.get("section") == i, dontSendNotification);
            const int cc = a.mixMap[i].load();
            static const char* const brief[PARTS] = { "ARP", "GTR", "DRM", "CHD", "BASS", "LOOP", "LEAD", "L.M", "ROLL" };
            name[i].setButtonText(!a.mapMode ? String(brief[i]) : a.mixLearn.load() == i ? String("...") : cc < 0 ? String(brief[i]) : String(cc));
            if (!vol[i].isMouseButtonDown()) vol[i].setValue(a.pVol[i].load(), dontSendNotification);
            m[i].setToggleState(a.pMute[i].load(), dontSendNotification);
            s[i].setToggleState(a.pSolo[i].load(), dontSendNotification);
            syn[i].setToggleState(i == P_CL ? a.clSync.load() : a.pSynth[i].load(), dontSendNotification);
            if (!vol[i].isMouseButtonDown()) vol[i].setValue(a.pVol[i].load(), dontSendNotification);
        }
    }
    static constexpr int order[PARTS] = { P_ARP, P_GTR, P_DRUM, P_CL, P_CHORD, P_BASS, P_ROLL, P_LOOP, P_SOLO };
    void resized() override   // one vertical channel strip per part, like the sliders of an arranger
    {
        const int w = getWidth() / PARTS;
        for (int col = 0; col < PARTS; ++col)
        {
            const int i = order[col];
            Rectangle<int> c(col * w, 0, w, getHeight());
            name[i].setBounds(c.removeFromTop(22).reduced(1, 0));
            auto keys = c.removeFromBottom(78);
            m[i].setBounds(keys.removeFromTop(26).reduced(2, 1)); s[i].setBounds(keys.removeFromTop(26).reduced(2, 1)); syn[i].setBounds(keys.reduced(1, 1));
            vol[i].setBounds(c.reduced(0, 4));
        }
    }
};
