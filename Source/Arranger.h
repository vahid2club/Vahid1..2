// Arranger: FX pads, intro, variations, fills, ending, transport; SHIFT and MAP are placed by the editor
struct SceneButton : TextButton
{
    std::function<void()> onMenu;
    void mouseDown(const MouseEvent& e) override { if (e.mods.isPopupMenu()) { if (onMenu) onMenu(); } else TextButton::mouseDown(e); }
    void mouseUp(const MouseEvent& e) override { if (!e.mods.isPopupMenu()) TextButton::mouseUp(e); }
};
struct Arranger : Component, Timer
{
    Arp& a;
    TextButton shift { "SHIFT" }, start { "START" }, stop { "STOP" }, map { "MAP" }, pad[SampleBank::PAD_COUNT], lead[LEADS],
               sampleBtn { "SAMPLES" };
    SceneButton sc[Arp::SCENES];
    bool mapping = false;
    void sceneMenu(int i)
    {
        PopupMenu menu;
        menu.addItem(1, "Copy");
        menu.addItem(2, "Paste (replace all)", a.clip != nullptr);
        if (i == Arp::S_INTRO || i >= Arp::S_FILL1)
        {
            menu.addSeparator();
            menu.addItem(10, "Length: Auto", true, a.sceneBars[i].load() == 0);
            for (int n : { 1, 2, 3 }) menu.addItem(30 + n, "Length: " + String(n) + " beat", true, a.sceneBars[i].load() == -n);
            for (int n : { 1, 2, 4, 8 }) menu.addItem(10 + n, "Length: " + String(n) + " bar", true, a.sceneBars[i].load() == n);
        }
        menu.showMenuAsync(PopupMenu::Options().withTargetComponent(sc[i]), [safe = Component::SafePointer<Arranger>(this), i](int r)
        {
            if (safe == nullptr || r == 0) return;
            auto& arp = safe->a;
            if (r == 1) arp.copyScene(i);
            else if (r == 2) { arp.pasteScene(i); if (safe->onChange) safe->onChange(); }
            else arp.sceneBars[i] = r > 30 ? 30 - r : r - 10;
        });
    }
    std::function<void()> onChange, onSamples, onPresets;
    int shown = -1, ticks = 0;
    Arranger(Arp& p) : a(p)
    {
        setInterceptsMouseClicks(false, true);   // covers the window, so only its buttons take clicks
        for (auto* b : { &start, &stop, &sampleBtn }) addAndMakeVisible(b);
        for (int i = 0; i < Arp::SCENES; ++i) { addAndMakeVisible(sc[i]); sc[i].onClick = [this, i] { click(i); }; sc[i].onMenu = [this, i] { sceneMenu(i); }; }
        for (int i = 0; i < SampleBank::PAD_COUNT; ++i)
        {
            addAndMakeVisible(pad[i]);
            pad[i].onClick = [this, i]
            {
                if (!mapping && a.samples.slot[SampleBank::FIRST_PAD + i].path.isEmpty()) { if (onSamples) onSamples(); }
                else click(Arp::padTarget(i));
            };
        }
        for (int i = 0; i < LEADS; ++i) lead[i].onClick = [this, i] { click(Arp::leadTarget(i)); };
        shift.onClick = [this] { click(Arp::T_SHIFT); };
        start.onClick = [this] { click(Arp::T_START); };
        stop.onClick = [this] { click(Arp::T_STOP); };
        map.onClick = [this] { mapping = !mapping; a.mapMode = mapping; a.learn = -1; a.mixLearn = -1; timerCallback(); };
        sampleBtn.onClick = [this] { if (onSamples) onSamples(); };
        startTimerHz(15); timerCallback();
    }
    void click(int target)
    {
        if (!mapping) a.perform(target);
        else if (a.learn.load() == target)   // second click: remove the mapping
        { a.midiMap[target] = -1; a.keyMap[target] = 0; a.learn = -1; a.mapDirty = true; }
        else
        {
            a.learn = target;
            if (auto* editor = shift.getParentComponent()) editor->grabKeyboardFocus();
        }
        timerCallback();
    }
    Button& button(int t)
    {
        if (t < Arp::SCENES) return sc[t];
        if (t >= Arp::T_LEAD2) return lead[5 + t - Arp::T_LEAD2];
        if (t >= Arp::T_PAD2) return pad[4 + t - Arp::T_PAD2];
        if (t >= Arp::T_LEAD) return lead[t - Arp::T_LEAD];
        if (t >= Arp::T_PAD) return pad[t - Arp::T_PAD];
        return t == Arp::T_SHIFT ? shift : t == Arp::T_START ? start : stop;
    }
    String mapped(int target) const
    {
        String text;
        const int m = a.midiMap[target].load(), k = a.keyMap[target].load();
        if (m >= 128) text = "CC" + String(m - 128);
        else if (m >= 0) text = MidiMessage::getMidiNoteName(m, true, true, 3);
        if (k != 0) text << (text.isEmpty() ? "" : " / ") << KeyPress(k).getTextDescription().toUpperCase();
        return text;
    }
    void timerCallback() override
    {
        if (++ticks % 8 == 0) a.refreshUsed();
        map.setToggleState(mapping, dontSendNotification);
        const char* names[] = { "INTRO", "VAR 1", "VAR 2", "VAR 3", "VAR 4", "FILL 1", "FILL 2", "FILL 3", "FILL 4", "ENDING",
                                "SHIFT", "START", "STOP", "PAD 1", "PAD 2", "PAD 3", "PAD 4", "1", "2", "3", "4", "5", "PAD 5", "PAD 6", "PAD 7", "PAD 8", "6", "7", "8", "9", "10" };
        for (int i = 0; i < Arp::TARGETS; ++i)
        {
            String t = names[i];
            const int slot = i >= Arp::T_LEAD2 ? 5 + i - Arp::T_LEAD2 : i >= Arp::T_LEAD && i < Arp::T_PAD2 ? i - Arp::T_LEAD : -1;
            if (slot >= 0)
            {
                t = "SOUND " + String(slot + 1);
                button(i).setToggleState(a.leadSlot.load() == slot, dontSendNotification);
            }
            if (mapping) t << (a.learn.load() == i ? String(" ...") : mapped(i).isEmpty() ? String() : "=" + mapped(i));
            button(i).setButtonText(t);
        }
        if (!mapping) start.setButtonText(a.run.load() ? "STOP" : "START");
        stop.setVisible(mapping);
        shift.setToggleState(a.shift.load(), dontSendNotification);
        start.setToggleState(a.run.load(), dontSendNotification);
        for (int i = 0; i < SampleBank::PAD_COUNT; ++i) {
            auto& s = a.samples.slot[SampleBank::FIRST_PAD + i];   // blinking = waiting for the beat / bar
            pad[i].setToggleState(s.waiting.load() ? ticks % 4 < 2 : s.playing.load(), dontSendNotification);
        }
        const int now = a.scene.load(), next = a.queued.load();
        for (int i = 0; i < Arp::SCENES; ++i)   // lit = current, blinking = waiting for the bar line
            sc[i].setToggleState(i == now || (i == next && ticks % 4 < 2), dontSendNotification);
        if (now != shown) { shown = now; if (onChange) onChange(); }
        repaint();
    }
    Rectangle<int> padArea, strip, titles[5];
    void layout(Rectangle<int> padsAt, Rectangle<int> stripAt)   // pads under the mixer, song sections along the bottom
    {
        padArea = padsAt; strip = stripAt;
        const int pw = padArea.getWidth() / 4;   
        const int ph = padArea.getHeight() / 2;
        for (int i = 0; i < SampleBank::PAD_COUNT; ++i)
            pad[i].setBounds(padArea.getX() + (i % 4) * pw + 3, padArea.getY() + (i / 4) * ph + 2, pw - 6, ph - 4);
        auto r = strip.reduced(14, 8);
        const float unit = (r.getWidth() - 4 * 20) / 11.6f;   // 8 variations and fills, plus three wider keys
        auto take = [&](float units) { return r.removeFromLeft(roundToInt(unit * units)); };
        auto play = take(1.2f); r.removeFromLeft(20);
        start.setBounds(play.withTrimmedTop(16).reduced(3, 0)); stop.setBounds(play.withHeight(16));
        auto group = [&](int index, int first, int count, float units)
        {
            auto area = take(units * (float) count); r.removeFromLeft(20);
            titles[index] = area.removeFromTop(16);
            const int w = area.getWidth() / count;
            for (int i = 0; i < count; ++i) sc[first + i].setBounds(area.removeFromLeft(w).reduced(3, 0));
        };
        group(0, Arp::S_INTRO, 1, 1.2f); group(1, Arp::S_VAR1, 4, 1.0f); group(2, Arp::S_FILL1, 4, 1.0f); group(3, Arp::S_END, 1, 1.2f);
    }
    void paint(Graphics& g) override
    {
        const char* names[] = { "INTRO", "VARIATION", "FILL", "ENDING" };
        g.setFont(Font(11.0f, Font::bold));
        g.setColour(Colours::white.withAlpha(0.45f));
        for (int i = 0; i < 4; ++i) g.drawText(names[i], titles[i], Justification::centred);
    }
    void paintOverChildren(Graphics& g) override   // dot = this scene has notes
    {
        g.setColour(noteCol);
        for (int i = 0; i < Arp::SCENES && !mapping; ++i)
            if (a.sceneUsed[i].load()) g.fillEllipse((float) sc[i].getX() + 8, (float) sc[i].getBounds().getCentreY() - 2.5f, 5.0f, 5.0f);
    }
};
