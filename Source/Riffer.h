// Riffer: string-roll editor opened by right-clicking the GUITAR tab
struct Riffer : Component, Timer
{
    Arp& a; std::function<void()> onPlay;
    static constexpr int LEFT = 90, TOP = 112, LANE = 30, AUTO = 140;
    enum { SELECT, MUTE, PEN, ERASE, CUT, GLUE };
    int tool = PEN, autoType = 2, cur = -1, dragMode = 0; double scroll = 0, ppq = 70, grab = 0;
    TextButton tools[6], acts[7], autos[5], source, follow;   // acts: undo copy paste dup clear play close
    ComboBox kind, legato, snap, bars; ComboBox* main = nullptr;   // snap mirrors the main QUANTIZE box
    Slider ex[7]; ComboBox shape; int point = 0;   // ex: timing, velocity, strum, length, vibrato depth, rate, bend range
    std::vector<std::vector<RiffNote>> undo; std::vector<RiffNote> clip;
    Riffer(Arp& p) : a(p)
    {
        const char* t[] = { "Select", "Mute", "Pencil", "Eraser", "Scissors", "Glue" }, *c[] = { "Undo", "Copy", "Paste", "Duplicate", "Clear", "Play", "Close" }, *u[] = { "Bend", "1.Mod", "Velocity", "64.Hold", "7.Volume" };
        for (int i = 0; i < 6; ++i) { addAndMakeVisible(tools[i]); tools[i].setButtonText(t[i]); tools[i].onClick = [this, i] { tool = i; refresh(); }; }
        for (int i = 0; i < 7; ++i) { addAndMakeVisible(acts[i]); acts[i].setButtonText(c[i]); acts[i].onClick = [this, i] { act(i); }; }
        for (int i = 0; i < 5; ++i) { addAndMakeVisible(autos[i]); autos[i].setButtonText(u[i]); autos[i].onClick = [this, i] { autoType = i; refresh(); }; }
        addAndMakeVisible(source); source.onClick = [this] { setSource(!a.riffPlay.load()); };
        addAndMakeVisible(follow); follow.onClick = [this] { a.riffFollow = !a.riffFollow.load(); refresh(); };
        for (auto* b : { &kind, &legato, &snap, &bars }) addAndMakeVisible(b);
        legato.addItemList({ "No Legato", "Legato Slide", "Hammer On / Pull Off" }, 1);
        snap.onChange = [this] { if (main != nullptr && snap.getSelectedId() > 0) main->setSelectedId(snap.getSelectedId(), sendNotificationSync); repaint(); };
        for (int n : { 1, 2, 4, 8, 16, 32 }) bars.addItem(String(n) + " bars", n);
        bars.onChange = [this] { a.riffBars = bars.getSelectedId(); repaint(); };
        kind.onChange = [this] { const int k = kind.getSelectedId() - 1; change([k](RiffNote& n) { n.kind = k; }); };
        legato.onChange = [this] { const int k = legato.getSelectedId() - 1; change([k](RiffNote& n) { n.legato = k; }); };
        const int lo[] = { 0, 0, 1, 0, 0, 10, 1 }, hi[] = { 40, 40, 60, 40, 100, 90, 12 };
        const char* unit[] = { " ms timing", " velocity", " ms strum", " % length", " ct vibrato", " (rate Hz x10)", " st bend range" };
        for (int i = 0; i < 7; ++i)
        {
            addAndMakeVisible(ex[i]); ex[i].setSliderStyle(Slider::LinearBar); ex[i].setRange(lo[i], hi[i], 1); ex[i].setTextValueSuffix(unit[i]);
            ex[i].onValueChange = [this, i]
            {
                const int v = (int) ex[i].getValue();
                if (i < 4) a.riffHum[i] = v; else if (i == 6) a.riffRange = v;
                else { const SpinLock::ScopedLockType l(a.riffLock); for (auto& n : notes()) if (n.sel) (i == 4 ? n.vib : n.rate) = v; repaint(); }
            };
        }
        addAndMakeVisible(shape);
        shape.addItemList({ "No bend", "Bend 1/2", "Bend full", "Bend and release", "Pre-bend and release", "Pre-bend (hold)" }, 1);
        shape.setTextWhenNothingSelected("Bend shape");
        shape.onChange = [this]
        {
            static const int s[6][5] = { { 0,0,0,0,0 }, { 0,60,100,100,100 }, { 0,120,200,200,200 }, { 0,200,200,100,0 }, { 200,200,100,0,0 }, { 200,200,200,200,200 } };
            const int k = shape.getSelectedItemIndex();
            if (k >= 0) change([k](RiffNote& n) { std::copy(s[k], s[k] + 5, n.bend); });
            shape.setSelectedId(0, dontSendNotification);
        };
        setWantsKeyboardFocus(true); refresh();
    }
    void setSource(bool riffer) { a.riffPlay = riffer; if (riffer) a.pMute[P_GTR] = false; showSource(source); }
    void showSource(TextButton& b) { b.setButtonText(a.riffPlay.load() ? "Project plays: Riffer" : "Project plays: Pattern"); b.setToggleState(a.riffPlay.load(), dontSendNotification); }
    std::vector<RiffNote>& notes() { return a.riff[a.scene.load()]; }
    double line(long long k) const { return a.stepStart(k, speedLen[a.get("speed")], 0.0); }
    long long lineBefore(double q) const { return a.stepAtTime(q + 1.0e-6, speedLen[a.get("speed")], 0.0); }
    double cell(double q) const { const auto k = lineBefore(q); return line(k + 1) - line(k); }
    double nearest(double q) const { const auto k = lineBefore(q); return jmax(0.0, q - line(k) <= line(k + 1) - q ? line(k) : line(k + 1)); }
    double total() const { return a.riffBars.load() * a.barQuarters(); }
    float X(double q) const { return (float) (LEFT + (q - scroll) * ppq); }
    double Q(int x) const { return jlimit(0.0, total(), scroll + (x - LEFT) / ppq); }
    double snapped(double q) const { return jmax(0.0, line(lineBefore(q))); }
    int autoY() const { return TOP + 8 * LANE + 8; }
    Rectangle<float> box(const RiffNote& n) const { return { X(n.at), (float) (TOP + n.lane * LANE + 7), (float) (n.len * ppq) - 1, LANE - 14.0f }; }
    int hit(Point<int> p) { for (int i = (int) notes().size(); --i >= 0;) if (box(notes()[(size_t) i]).expanded(0, 6).contains(p.toFloat())) return i; return -1; }
    void push() { a.riffHome = a.scene.load(); undo.push_back(notes()); if (undo.size() > 100) undo.erase(undo.begin()); }
    template <class F> void change(F f)
    {
        push(); { const SpinLock::ScopedLockType l(a.riffLock); for (auto& n : notes()) if (n.sel) f(n); } repaint();
    }
    void refresh()
    {
        for (int i = 0; i < 6; ++i) tools[i].setToggleState(i == tool, dontSendNotification);
        for (int i = 0; i < 5; ++i) autos[i].setToggleState(i == autoType, dontSendNotification);
        const bool has = cur >= 0 && cur < (int) notes().size();
        const int lane = has ? notes()[(size_t) cur].lane : 0;
        follow.setButtonText(a.riffFollow.load() ? "Follow chord: ON" : "Follow chord: OFF"); follow.setToggleState(a.riffFollow.load(), dontSendNotification);
        kind.clear(dontSendNotification);
        if (lane == 7) kind.addItemList(riffStrums, 1); else if (lane == 6) kind.addItemList({ "Slide Out(D#0)", "Slide In(D#0)" }, 1); else kind.addItemList(riffArts, 1);
        kind.setSelectedId(has ? notes()[(size_t) cur].kind + 1 : 1, dontSendNotification);
        legato.setSelectedId(has ? notes()[(size_t) cur].legato + 1 : 1, dontSendNotification);
        legato.setEnabled(has && lane < 6); bars.setSelectedId(a.riffBars.load(), dontSendNotification);
        for (int i = 0; i < 4; ++i) ex[i].setValue(i == 2 && a.riffHum[2].load() == 0 ? 10 : a.riffHum[i].load(), dontSendNotification);
        ex[4].setValue(has ? notes()[(size_t) cur].vib : 0, dontSendNotification); ex[5].setValue(has ? notes()[(size_t) cur].rate : 55, dontSendNotification);
        ex[6].setValue(a.riffRange.load(), dontSendNotification);
        ex[4].setEnabled(has && lane < 6); ex[5].setEnabled(has && lane < 6); shape.setEnabled(has && lane < 6);
        repaint();
    }
    Rectangle<int> curve() const { return { LEFT, autoY() + AUTO + 40, 600, jlimit(100, 220, getHeight() - autoY() - AUTO - 190) }; }
    void setBend(Point<int> p)
    {
        const auto r = curve();
        if (cur < 0 || cur >= (int) notes().size() || notes()[(size_t) cur].lane > 5) return;
        const SpinLock::ScopedLockType l(a.riffLock);
        notes()[(size_t) cur].bend[point] = jlimit(0, 400, roundToInt((r.getBottom() - p.y) * 400.0 / r.getHeight() / 25.0) * 25);
        repaint();
    }
    void act(int i)
    {
        if (i == 5) { setSource(true); if (onPlay) onPlay(); return; }
        if (i == 6) { setVisible(false); return; }
        if (i == 1 || i == 3) { clip.clear(); for (auto& n : notes()) if (n.sel) clip.push_back(n); if (i == 1) return; }
        if (i == 0 && undo.empty()) return;
        if (i != 0) push();
        {
            const SpinLock::ScopedLockType l(a.riffLock);
            auto& v = notes();
            if (i == 0) { v = undo.back(); undo.pop_back(); }
            if ((i == 2 || i == 3) && !clip.empty())   // paste after the copied block, on a whole beat
            {
                double from = 1.0e9, to = 0; for (auto& n : clip) { from = jmin(from, n.at); to = jmax(to, n.at + n.len); }
                for (auto& n : v) n.sel = false;
                for (auto n : clip) { n.at += std::ceil(to - 0.001) - std::floor(from); n.sel = true; v.push_back(n); }
            }
            if (i == 4) v.clear();
        }
        cur = -1; refresh();
    }
    void erase() { push(); { const SpinLock::ScopedLockType l(a.riffLock); auto& v = notes(); v.erase(std::remove_if(v.begin(), v.end(), [](const RiffNote& n) { return n.sel; }), v.end()); } cur = -1; refresh(); }
    void setAuto(Point<int> p, bool remove)
    {
        const int val = jlimit(0, 127, (autoY() + AUTO - p.y) * 127 / AUTO); const double q = snapped(Q(p.x));
        const SpinLock::ScopedLockType l(a.riffLock);
        if (autoType == 2) { for (auto& n : notes()) if (std::abs(X(n.at) - p.x) < 6) n.vel = jmax(1, val); }
        else
        {
            auto& v = a.riffAuto[a.scene.load()];
            v.erase(std::remove_if(v.begin(), v.end(), [&](const RiffAuto& m) { return m.type == autoType && std::abs(m.at - q) < cell(q) * 0.5; }), v.end());
            if (!remove) v.push_back({ q, autoType, val });
        }
        repaint();
    }
    void setChord(int bar, int code)   // 0 = keyboard chord; a named chord rewrites the notes of its bar
    {
        push(); a.riffChord[a.scene.load()][bar] = code;
        const SpinLock::ScopedLockType l(a.riffLock);
        if (code > 0 && a.riffFollow.load())
            for (auto& n : notes()) if (n.lane < 6 && (int) (n.at / a.barQuarters()) == bar) n.pitch = Arp::riffSnap(n.pitch, code - 1, riffOpen[n.lane]);
        repaint();
    }
    void chordMenu(int bar)
    {
        PopupMenu m; m.addItem(1, "Follow keyboard chord");
        for (int r = 0; r < 12; ++r) { PopupMenu s; for (int q = 0; q < 6; ++q) s.addItem(r * 6 + q + 2, roots[r] + quals[q]); m.addSubMenu(roots[r], s); }
        m.showMenuAsync({}, [safe = Component::SafePointer<Riffer>(this), bar](int id) { if (safe != nullptr && id > 0) { safe->setChord(bar, id - 1); } });
    }
    void setCue(int x)   // the cursor sits on a bar line; a playing Riffer jumps there
    {
        const double cue = jlimit(0, a.riffBars.load() - 1, (int) (Q(x) / a.barQuarters())) * a.barQuarters();
        if (cue != a.riffCue.load()) { a.riffCue = cue; a.riffSeek = true; }
        repaint();
    }
    void mouseDown(const MouseEvent& e) override
    {
        grabKeyboardFocus(); dragMode = 0;
        if (e.y >= getHeight() - 74 && e.y < getHeight() - 46) { dragMode = 4; mouseDrag(e); return; }
        if (e.x < LEFT) return;
        if (const auto r = curve(); r.expanded(8).contains(e.getPosition()))
        { if (cur >= 0) { push(); point = jlimit(0, 4, roundToInt((e.x - r.getX()) * 4.0 / r.getWidth())); dragMode = 6; setBend(e.getPosition()); } return; }
        if (e.y >= TOP - 44 && e.y < TOP - 22) { dragMode = 7; setCue(e.x); return; }   // bar ruler: play cursor
        if (e.y >= TOP - 22 && e.y < TOP) { chordMenu(jlimit(0, 31, (int) (Q(e.x) / a.barQuarters()))); return; }
        if (e.y >= autoY()) { dragMode = 3; setAuto(e.getPosition(), e.mods.isPopupMenu()); return; }
        if (e.y < TOP || e.y >= TOP + 8 * LANE) return;
        int h = hit(e.getPosition());
        if (e.mods.isPopupMenu() || tool == ERASE) { if (h >= 0) { for (auto& n : notes()) n.sel = false; notes()[(size_t) h].sel = true; erase(); } return; }
        push();
        {
            const SpinLock::ScopedLockType l(a.riffLock);
            auto& v = notes();
            if (h < 0 && tool == PEN)
            {
                const int lane = (e.y - TOP) / LANE;
                v.push_back({ snapped(Q(e.x)), lane > 5 ? 1.0 : cell(Q(e.x)), lane, lane < 6 ? riffOpen[lane] : 0, 80, 0, 0, false, false });
                h = (int) v.size() - 1;
            }
            if (h < 0) { for (auto& n : v) n.sel = false; cur = -1; dragMode = 5; }
            else
            {
                if (!v[(size_t) h].sel) { if (!e.mods.isShiftDown()) for (auto& n : v) n.sel = false; v[(size_t) h].sel = true; }
                cur = h; auto n = v[(size_t) h];
                if (tool == MUTE) v[(size_t) h].mute = !n.mute;
                else if (tool == CUT) { const double at = snapped(Q(e.x)); if (at > n.at && at < n.at + n.len) { v[(size_t) h].len = at - n.at; n.len -= at - n.at; n.at = at; v.push_back(n); } }
                else if (tool == GLUE)
                {
                    int next = -1;
                    for (int i = 0; i < (int) v.size(); ++i) if (i != h && v[(size_t) i].lane == n.lane && v[(size_t) i].at > n.at && (next < 0 || v[(size_t) i].at < v[(size_t) next].at)) next = i;
                    if (next >= 0) { v[(size_t) h].len = v[(size_t) next].at + v[(size_t) next].len - n.at; v.erase(v.begin() + next); cur = -1; }
                }
                else { dragMode = e.x > box(n).getRight() - 7 ? 2 : 1; grab = Q(e.x) - n.at; }
            }
        }
        refresh();
    }
    void mouseDrag(const MouseEvent& e) override
    {
        if (dragMode == 4) { scroll = jlimit(0.0, total(), (e.x - LEFT) * total() / jmax(1, getWidth() - LEFT - 10) - (getWidth() - LEFT) / ppq * 0.5); repaint(); return; }
        if (dragMode == 7) { setCue(e.x); return; }
        if (dragMode == 6) { setBend(e.getPosition()); return; }
        if (dragMode == 3) { setAuto(e.getPosition(), e.mods.isPopupMenu()); return; }
        {
            const SpinLock::ScopedLockType l(a.riffLock);
            auto& v = notes();
            if (dragMode == 5) { const auto area = Rectangle<int>(e.getMouseDownPosition(), e.getPosition()).toFloat(); for (auto& n : v) n.sel = area.intersects(box(n)); }
            if ((dragMode != 1 && dragMode != 2) || cur < 0 || cur >= (int) v.size()) { repaint(); return; }
            auto& n = v[(size_t) cur];
            if (dragMode == 2) n.len = jmax(cell(n.at), nearest(Q(e.x)) - n.at);
            else
            {
                const double d = nearest(jmax(0.0, Q(e.x) - grab)) - n.at;
                for (auto& m : v) if (m.sel) m.at = jmax(0.0, m.at + d);
                const int lane = jlimit(0, 5, (e.y - TOP) / LANE);
                if (n.lane < 6 && lane != n.lane) { n.pitch += riffOpen[lane] - riffOpen[n.lane]; n.lane = lane; }
            }
        }
        repaint();
    }
    void mouseWheelMove(const MouseEvent& e, const MouseWheelDetails& w) override
    {
        const int h = hit(e.getPosition()), d = w.deltaY > 0 ? 1 : -1;
        if (e.mods.isCtrlDown()) ppq = jlimit(20.0, 400.0, ppq * (d > 0 ? 1.2 : 1 / 1.2));
        else if (h >= 0 && notes()[(size_t) h].lane < 6) { auto& n = notes()[(size_t) h]; n.pitch = jlimit(riffOpen[n.lane], riffOpen[n.lane] + 22, n.pitch + d); }
        else scroll = jlimit(0.0, total(), scroll - d * 1.0);
        repaint();
    }
    bool keyPressed(const KeyPress& k) override
    {
        const int c = k.getKeyCode(); const bool cmd = k.getModifiers().isCommandDown();
        if (c == KeyPress::escapeKey) act(6);
        else if (c == KeyPress::deleteKey || c == KeyPress::backspaceKey) erase();
        else if (cmd && c == 'A') { for (auto& n : notes()) n.sel = true; repaint(); }
        else if (cmd && c == 'Z') act(0);
        else if (cmd && c == 'C') act(1);
        else if (cmd && c == 'V') act(2);
        else if (cmd && c == 'D') act(3);
        else if (c == KeyPress::upKey || c == KeyPress::downKey) { const int d = c == KeyPress::upKey ? 1 : -1; change([d](RiffNote& n) { if (n.lane < 6) n.pitch = jlimit(riffOpen[n.lane], riffOpen[n.lane] + 22, n.pitch + d); }); }
        else return false;
        return true;
    }
    int shownScene = -1;
    void timerCallback() override   // undo history belongs to one scene
    {
        if (shownScene != a.scene.load()) { shownScene = a.scene.load(); cur = -1; undo.clear(); refresh(); }
        if (!isVisible()) return;
        showSource(source);
        if (main != nullptr && snap.getSelectedId() != main->getSelectedId() && !snap.isPopupActive()) snap.setSelectedId(main->getSelectedId(), dontSendNotification);
        repaint();
    }
    void visibilityChanged() override { if (isVisible()) { startTimerHz(30); if (main != nullptr) { snap.clear(dontSendNotification); *snap.getRootMenu() = *main->getRootMenu(); snap.setSelectedId(main->getSelectedId(), dontSendNotification); } cur = -1; undo.clear(); refresh(); } else stopTimer(); }
    void resized() override
    {
        auto top = getLocalBounds().removeFromTop(40).reduced(8, 6);
        for (int i : { 0, 1, 2, 3, 4 }) acts[i].setBounds(top.removeFromLeft(90).reduced(3, 0));
        acts[6].setBounds(top.removeFromRight(90)); source.setBounds(top.removeFromRight(190).reduced(6, 0)); follow.setBounds(top.removeFromRight(150)); acts[5].setBounds(top.removeFromRight(90).reduced(6, 0));
        kind.setBounds(430, 38, 220, 26); legato.setBounds(660, 38, 180, 26);
        const auto r = curve();
        shape.setBounds(r.getX(), r.getBottom() + 8, 190, 26);
        ex[4].setBounds(r.getX() + 200, r.getBottom() + 8, 130, 26); ex[5].setBounds(r.getX() + 340, r.getBottom() + 8, 130, 26); ex[6].setBounds(r.getX() + 480, r.getBottom() + 8, 120, 26);
        for (int i = 0; i < 4; ++i) ex[i].setBounds(r.getRight() + 40, r.getY() + i * 34, 260, 26);
        for (int i = 0; i < 5; ++i) autos[i].setBounds(8, autoY() + i * 28, LEFT - 16, 24);
        auto low = getLocalBounds().removeFromBottom(42).reduced(8, 6);
        for (auto& b : tools) b.setBounds(low.removeFromLeft(92).reduced(3, 0));
        snap.setBounds(low.removeFromRight(90)); bars.setBounds(low.removeFromRight(110).reduced(6, 0));
    }
    static Colour velColour(int v) { return Colour::fromHSV(jlimit(0.68f, 1.0f, 0.68f + (v - 50) / 77.0f * 0.32f), 0.85f, 0.65f, 1.0f); }
    void paint(Graphics& g) override
    {
        g.fillAll(K(0xff222224)); g.setFont(uiFont(12.0f));
        const int w = getWidth(), bottom = autoY() + AUTO; const double bar = a.barQuarters(), end = total();
        g.setColour(Colours::white);
        if (cur >= 0 && cur < (int) notes().size())
        {
            const auto& n = notes()[(size_t) cur];
            auto pos = [bar](double q) { return String((int) (q / bar) + 1) + "." + String((int) std::fmod(q, bar) + 1) + "." + String(roundToInt(std::fmod(q, 1.0) * 480)); };
            g.drawText(pos(n.at) + "      " + pos(n.at + n.len) + "      " + (n.lane < 6 ? MidiMessage::getMidiNoteName(n.pitch, true, true, 3) : String()) + "      Vel " + String(n.vel), 12, 44, 400, 26, Justification::centredLeft);
        }
        g.setColour(K(0xff005f87)); g.fillRect((float) LEFT, (float) TOP - 44, X(end) - LEFT, 20.0f);
        const double beat = a.meterBeat(); const bool groove = a.gCount.load() > 0;
        for (auto k = lineBefore(scroll); line(k) <= end + 1.0e-6; ++k)   // the same lines as the main editors
        {
            const double q = line(k); const float x = X(q);
            if (x > w) break;
            if (x < LEFT || q < -1.0e-6) continue;
            auto starts = [&](double unit) { return q < 0.04 || std::floor((q + 0.04) / unit) != std::floor((line(k - 1) + 0.04) / unit); };
            const bool isBar = starts(bar), isBeat = starts(beat);
            if (!isBar && !isBeat && (line(k + 1) - q) * ppq < 5.0 && !groove) continue;
            g.setColour(Colours::black.withAlpha(isBar ? 0.9f : isBeat ? 0.6f : 0.3f)); g.fillRect(x, (float) TOP, isBar ? 2.0f : 1.0f, (float) (bottom - TOP));
            g.setColour(Colours::white.withAlpha(isBar ? 0.3f : isBeat ? 0.14f : 0.04f)); g.fillRect(x + (isBar ? 2.0f : 1.0f), (float) TOP, 1.0f, (float) (bottom - TOP));
        }
        for (int b = 0; b * beat < end - 1.0e-6; ++b)   // ruler: bar and beat numbers
        {
            const double q = b * beat; const float x = X(q); if (x < LEFT || x > w) continue;
            const bool one = std::fmod(q + 0.001, bar) < 0.01;
            g.setColour(Colours::white); g.drawText(String((int) ((q + 0.001) / bar) + 1) + (one ? String() : "-" + String((int) (std::fmod(q + 0.001, bar) / beat) + 1)), (int) x + 3, TOP - 44, 40, 20, Justification::centredLeft);
        }
        if (const double cue = a.riffCue.load(); cue < end && X(cue) >= LEFT && X(cue) <= w)   // play cursor
        {
            const float x = X(cue); Path head; head.addTriangle(x - 7, (float) TOP - 52, x + 7, (float) TOP - 52, x, (float) TOP - 40);
            g.setColour(Colours::yellow); g.fillPath(head); g.fillRect(x, (float) TOP - 44, 2.0f, (float) (bottom - TOP + 44));
        }
        for (int b = 0; b < a.riffBars.load(); ++b)
        {
            const Rectangle<float> r(X(b * bar), (float) TOP - 22, (float) (bar * ppq) - 2, 20.0f); if (r.getRight() < LEFT || r.getX() > w) continue;
            const int c = a.riffChord[a.scene.load()][b].load() - 1;
            g.setColour(Colours::white.withAlpha(0.6f)); g.drawRoundedRectangle(r, 3.0f, 1.0f);
            g.drawText(c < 0 ? String("-") : roots[c / 6] + quals[c % 6], r.reduced(5, 0), Justification::centredLeft);
        }
        for (int i = 0; i < 8; ++i)
        {
            const int y = TOP + i * LANE + LANE / 2;
            g.setColour(Colours::white.withAlpha(i < 6 ? 0.5f : 0.12f)); g.fillRect(LEFT, y, w - LEFT, 1);
            g.setColour(Colours::white); g.drawText(i < 6 ? MidiMessage::getMidiNoteName(riffOpen[i], true, true, 3) : String(i == 6 ? "Slide" : "fx"), 20, y - 10, 60, 20, Justification::centredLeft);
        }
        {
            Graphics::ScopedSaveState keep(g); g.reduceClipRegion(LEFT, TOP, w - LEFT, bottom - TOP);
            const int held = a.shownChord.load() - 1;
            for (auto& n : notes())
            {
                int shown = n.pitch;
                if (a.riffFollow.load() && a.riffPlay.load() && a.riffAt.load() >= 0 && n.lane < 6 && held >= 0 && a.riffChord[a.scene.load()][jlimit(0, 31, (int) (n.at / bar))].load() == 0)
                    shown = Arp::riffSnap(n.pitch, held, riffOpen[n.lane]);
                const auto r = box(n); const auto c = velColour(n.vel).withAlpha(n.mute ? 0.3f : 1.0f);
                if (n.sel) { g.setColour(Colours::white.withAlpha(0.25f)); g.fillRect(r.expanded(4)); }
                g.setColour(c); g.fillRect(r);
                g.setColour(Colours::white.withAlpha(n.sel ? 1.0f : 0.3f)); g.drawRect(r, 1.0f);
                g.setColour(Colours::white); g.drawText(n.lane < 6 ? MidiMessage::getMidiNoteName(shown, true, true, 3) : n.lane == 6 ? String(n.kind ? "> in" : "< out") : riffStrumShort[jlimit(0, 10, n.kind)], r.reduced(3, 0), Justification::centredLeft, false);
                if (n.lane < 6 && n.legato > 0) { g.setColour(Colours::yellow); g.drawText(n.legato == 1 ? "S" : "H", (int) r.getX() - 12, (int) r.getY() - 9, 12, 12, Justification::centred); }
                if (autoType == 2) { const float y = (float) bottom - n.vel * AUTO / 127.0f; g.setColour(c); g.fillRect(r.getX(), y, 2.0f, bottom - y); g.fillEllipse(r.getX() - 3, y - 4, 8, 8); }
            }
            g.setColour(K(0xff00adef));
            for (auto& m : a.riffAuto[a.scene.load()]) if (m.type == autoType) { const float y = (float) bottom - m.value * AUTO / 127.0f; g.fillRect(X(m.at), y, 2.0f, bottom - y); g.fillEllipse(X(m.at) - 3, y - 4, 8, 8); }
            if (const double at = a.riffAt.load(); at >= 0) { g.setColour(Colours::red); g.fillRect(X(at), (float) TOP, 2.0f, (float) (bottom - TOP)); }
        }
        const auto c = curve();
        g.setColour(Colours::white); g.drawText("Bend curve (semitones, over the note length)", c.getX(), c.getY() - 22, 400, 18, Justification::centredLeft);
        g.drawText("Humanize", c.getRight() + 40, c.getY() - 22, 200, 18, Justification::centredLeft);
        for (int s = 0; s <= 4; ++s)
        {
            const int y = c.getBottom() - s * c.getHeight() / 4;
            g.setColour(Colours::white.withAlpha(0.15f)); g.fillRect(c.getX(), y, c.getWidth(), 1);
            g.setColour(Colours::white.withAlpha(0.6f)); g.drawText(String(s), c.getX() - 20, y - 8, 16, 16, Justification::centredRight);
        }
        if (cur >= 0 && cur < (int) notes().size() && notes()[(size_t) cur].lane < 6)
        {
            const auto& n = notes()[(size_t) cur]; Path line;
            for (int k = 0; k < 5; ++k)
            {
                const Point<float> at((float) c.getX() + k * c.getWidth() / 4.0f, (float) c.getBottom() - n.bend[k] * c.getHeight() / 400.0f);
                if (k == 0) line.startNewSubPath(at); else line.lineTo(at);
                g.setColour(K(0xff00adef)); g.fillEllipse(at.x - 5, at.y - 5, 10.0f, 10.0f);
            }
            g.strokePath(line, PathStrokeType(2.0f));
        }
        else { g.setColour(Colours::white.withAlpha(0.5f)); g.drawText("Select a note to edit its bend and vibrato", c, Justification::centred); }
        const float ox = (float) LEFT, ow = (float) (w - LEFT - 10), oy = (float) getHeight() - 74;
        g.setColour(Colours::white.withAlpha(0.06f)); g.fillRect(ox, oy, ow, 28.0f);
        g.setColour(K(0xff00adef)); for (auto& n : notes()) g.fillRect(ox + (float) (n.at / end) * ow, oy + 3 + n.lane * 3, jmax(2.0f, (float) (n.len / end) * ow), 2.0f);
        g.setColour(Colours::white.withAlpha(0.5f)); g.drawRect(ox + (float) (scroll / end) * ow, oy, jmin(ow, (float) ((w - LEFT) / ppq / end) * ow), 28.0f, 1.0f);
    }
};
