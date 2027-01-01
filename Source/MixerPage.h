// Full-page mixer: flat studio console with insert slots on every strip
namespace mx
{
    static Colour back(0xff161616), strip(0xff2b2b2b), edge(0xff454545), well(0xff1b1b1b), box(0xff363636),
                        ink(0xffd6d6d6), faint(0xff8c8c8c), blue(0xff3f68e0), ring(0xff4c93b8);
    static void apply(bool studio)
    {
        back = K(studio ? 0xff1c1c1e : 0xff161616); strip = K(studio ? 0xff29292d : 0xff2b2b2b); edge = K(studio ? 0xff3d3d43 : 0xff454545);
        well = K(studio ? 0xff222225 : 0xff1b1b1b); box = K(studio ? 0xff333338 : 0xff363636); ink = K(studio ? 0xffc4c4ca : 0xffd6d6d6);
        faint = K(studio ? 0xff8a8a92 : 0xff8c8c8c); blue = K(studio ? 0xff5b8def : 0xff3f68e0); ring = K(studio ? 0xff5b8def : 0xff4c93b8);
    }
}

struct MixLook : LookAndFeel_V4
{
    MixLook() { restyle(); }
    void restyle()
    {
        setColour(PopupMenu::backgroundColourId, mx::box);
        setColour(PopupMenu::textColourId, mx::ink);
        setColour(PopupMenu::highlightedBackgroundColourId, mx::blue);
        setColour(PopupMenu::highlightedTextColourId, Colours::white);
        setColour(ComboBox::backgroundColourId, mx::well);
        setColour(ComboBox::outlineColourId, mx::edge);
        setColour(ComboBox::textColourId, mx::ink);
        setColour(ComboBox::arrowColourId, mx::faint);
        setColour(BubbleComponent::backgroundColourId, mx::well);
        setColour(BubbleComponent::outlineColourId, mx::edge);
        setColour(TooltipWindow::textColourId, mx::ink);
    }
    Font getPopupMenuFont() override { return uiFont(14.0f); }
    Font getComboBoxFont(ComboBox&) override { return uiFont(13.0f); }
    Font getSliderPopupFont(Slider&) override { return uiFont(13.0f, true); }
    void drawRotarySlider(Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, Slider& sl) override
    {
        const float r = jmin(w, h) * 0.5f - 2, cx = x + w * 0.5f, cy = y + h * 0.5f, a = a0 + pos * (a1 - a0);
        const bool centred = sl.getMinimum() < 0 && sl.getMaximum() > 0;
        Path track, arc;
        track.addCentredArc(cx, cy, r, r, 0, a0, a1, true);
        arc.addCentredArc(cx, cy, r, r, 0, centred ? (a0 + a1) * 0.5f : a0, a, true);
        g.setColour(mx::well); g.fillEllipse(cx - r - 1.5f, cy - r - 1.5f, 2 * r + 3, 2 * r + 3);
        g.setColour(mx::edge); g.strokePath(track, PathStrokeType(2.5f));
        g.setColour(mx::ring); g.strokePath(arc, PathStrokeType(2.5f));
        const float body = r - 3.5f;
        if (gPro)
        {
            g.setColour(Colour(0xff2b2d34)); g.fillEllipse(cx - body, cy - body, 2 * body, 2 * body);
            g.setColour(Colour(0xff4a4e58)); g.drawEllipse(cx - body, cy - body, 2 * body, 2 * body, 1.0f);
            g.setColour(mx::blue); g.drawLine(cx + std::sin(a) * body * 0.35f, cy - std::cos(a) * body * 0.35f, cx + std::sin(a) * body * 0.9f, cy - std::cos(a) * body * 0.9f, 2.5f);
            return;
        }
        if (gAccent == 6)
        {
            g.setColour(mx::box); g.fillEllipse(cx - body, cy - body, 2 * body, 2 * body);
            g.setColour(mx::ink); g.drawLine(cx + std::sin(a) * body * 0.4f, cy - std::cos(a) * body * 0.4f, cx + std::sin(a) * body * 0.9f, cy - std::cos(a) * body * 0.9f, 2.0f);
            return;
        }
        g.setGradientFill(ColourGradient(K(0xff565656), cx, cy - body, K(0xff262626), cx, cy + body, false));
        g.fillEllipse(cx - body, cy - body, 2 * body, 2 * body);
        g.setColour(Colours::white);
        g.drawLine(cx + std::sin(a) * body * 0.35f, cy - std::cos(a) * body * 0.35f, cx + std::sin(a) * body * 0.95f, cy - std::cos(a) * body * 0.95f, 2.0f);
    }
    int getSliderThumbRadius(Slider& s) override { return s.isVertical() ? 14 : 6; }
    void drawLinearSlider(Graphics& g, int x, int y, int w, int h, float pos, float, float, Slider::SliderStyle, Slider&) override
    {
        const float cx = x + w * 0.5f;
        g.setColour(Colours::black); g.fillRect(cx - 1.5f, (float) y, 3.0f, (float) h);
        const Rectangle<float> cap(cx - 10, pos - 14, 20, 28);
        if (gPro)
        {
            g.setColour(mx::blue); g.fillRect(cx - 1.5f, pos, 3.0f, jmax(0.0f, y + h - pos));
            g.setColour(Colour(0xff3a3d45)); g.fillRoundedRectangle(cap, 4.0f);
            g.setColour(Colour(0xff5a5e69)); g.drawRoundedRectangle(cap, 4.0f, 1.0f);
            g.setColour(mx::blue); g.fillRect(cx - 7, pos - 1, 14.0f, 2.0f);
            return;
        }
        if (gAccent == 6)
        {
            g.setColour(mx::blue); g.fillRect(cx - 1.5f, pos, 3.0f, jmax(0.0f, y + h - pos));
            g.setColour(K(0xff5c5c63)); g.fillRoundedRectangle(cap.reduced(1, 1), 8.0f);
            g.setColour(K(0xffe4e4e8)); g.fillRect(cx - 6, pos - 1, 12.0f, 2.0f);
            return;
        }
        g.setColour(Colours::black.withAlpha(0.5f)); g.fillRoundedRectangle(cap.translated(0, 2), 3);
        ColourGradient metal(K(0xfff2f2f2), 0, cap.getY(), K(0xff8e8e8e), 0, cap.getBottom(), false);
        metal.addColour(0.45, K(0xffbcbcbc)); metal.addColour(0.55, K(0xffe4e4e4));
        g.setGradientFill(metal); g.fillRoundedRectangle(cap, 3);
        g.setColour(K(0xff333333)); g.fillRect(cap.getX() + 2, pos - 1, cap.getWidth() - 4, 2.0f);
    }
    void drawButtonBackground(Graphics& g, Button& b, const Colour&, bool over, bool down) override
    {
        const auto r = b.getLocalBounds().toFloat().reduced(0.5f);
        const Colour lamp = b.getProperties().contains("led") ? Colour((uint32) (int64) b.getProperties()["led"]) : mx::blue;
        g.setColour(b.getToggleState() ? (gAccent == 6 ? K(0xffa9a9af) : lamp) : down ? mx::well : over ? mx::edge : mx::box);
        g.fillRoundedRectangle(r, gModern ? 5.0f : 3.0f);
        g.setColour(gPro ? Colours::white.withAlpha(0.12f) : Colours::black.withAlpha(0.45f)); g.drawRoundedRectangle(r, gModern ? 5.0f : 3.0f, 1);
    }
    void drawButtonText(Graphics& g, TextButton& b, bool, bool) override
    {
        g.setFont(uiFont(12.0f, true));
        g.setColour(b.getToggleState() ? K(0xff101010) : mx::ink);
        g.drawText(b.getButtonText(), b.getLocalBounds(), Justification::centred);
    }
};

// settings of one insert, floating over the console
struct FxPanel : Component
{
    MixLook* look = nullptr;
    FxSlot* slot = nullptr;
    int type = 0;
    Slider knob[3];
    TextButton power { "ON" }, close { "X" };
    ComboBox preset;
    FxPanel()
    {
        for (int k = 0; k < 3; ++k)
        {
            knob[k].setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
            knob[k].setTextBoxStyle(Slider::NoTextBox, false, 0, 0);
            knob[k].setRange(0, 100, 1);
            knob[k].onValueChange = [this, k] { if (slot != nullptr) slot->p[k] = (int) knob[k].getValue(); repaint(); };
            addAndMakeVisible(knob[k]);
        }
        power.setClickingTogglesState(true);
        power.onClick = [this] { if (slot != nullptr) slot->on = power.getToggleState() ? 1 : 0; };
        close.onClick = [this] { setVisible(false); };
        preset.onChange = [this]
        {
            const int id = preset.getSelectedId();
            if (slot != nullptr && type > 0 && id > 0) { slot->set(type, id - 1); sync(); }
        };
        for (auto* c : std::initializer_list<Component*> { &power, &close, &preset }) addAndMakeVisible(c);
        setSize(270, 172);
    }
    void open(FxSlot& s)
    {
        slot = &s; type = s.type.load();
        if (type <= 0 || type > FX_COUNT) return;
        preset.clear(dontSendNotification); preset.setTextWhenNothingSelected("Presets");
        for (int i = 0; i < 3; ++i) preset.addItem(fxDefs[type - 1].preset[i].name, i + 1);
        for (int k = 0; k < 3; ++k) knob[k].setDoubleClickReturnValue(true, fxDefs[type - 1].preset[0].v[k]);
        sync(); setVisible(true); toFront(false);
    }
    void sync()   // follow presets and project loads
    {
        if (slot == nullptr || !isVisible()) return;
        if (slot->type.load() != type) { setVisible(false); return; }
        for (int k = 0; k < 3; ++k) if (!knob[k].isMouseButtonDown()) knob[k].setValue(slot->p[k].load(), dontSendNotification);
        power.setToggleState(slot->on.load() != 0, dontSendNotification);
        repaint();
    }
    void resized() override
    {
        close.setBounds(getWidth() - 30, 6, 22, 22);
        power.setBounds(getWidth() - 74, 6, 38, 22);
        for (int k = 0; k < 3; ++k) knob[k].setBounds(10 + k * 84, 54, 82, 52);
        preset.setBounds(12, getHeight() - 34, getWidth() - 24, 24);
    }
    void paint(Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced(0.5f);
        g.setColour(mx::strip); g.fillRoundedRectangle(r, 6);
        g.setColour(mx::blue); g.drawRoundedRectangle(r, 6, 1.2f);
        if (type <= 0 || type > FX_COUNT || slot == nullptr) return;
        g.setColour(Colours::white); g.setFont(uiFont(14.0f, true)); g.drawText(fxDefs[type - 1].name, 12, 6, getWidth() - 92, 22, Justification::centredLeft);
        for (int k = 0; k < 3; ++k)
        {
            g.setColour(mx::faint); g.setFont(uiFont(10.0f, true));
            g.drawText(fxDefs[type - 1].label[k], 10 + k * 84, 40, 82, 14, Justification::centred);
            g.setColour(mx::ink); g.setFont(uiFont(12.0f));
            g.drawText(fxValueText(type, k, slot->p[k].load()), 10 + k * 84, 108, 82, 16, Justification::centred);
        }
    }
};

struct MixerPage : Component, Timer
{
    static constexpr int COLS = PARTS + 3, REV = PARTS, DLY = PARTS + 1, MST = PARTS + 2;
    static constexpr int SLOT_H = 21, SLOTS_Y = 30, KNOB_Y = 144, PAN_Y = 298, FADER_Y = 336;
    MixLook look;
    Arp& a;
    TextButton back { "Back" }, m[PARTS], s[PARTS];
    OwnedArray<Slider> dials;
    struct Item { Slider* s; std::atomic<int>* v; String name; int column; Rectangle<int> at; };
    std::vector<Item> items;
    Slider* fader[COLS];
    Slider leadVol[LEADS];          // one fader per lead sound, above the console
    TextButton leadPick[LEADS];
    ComboBox time;
    FxPanel fxPanel;
    std::function<void()> onBack;

    Slider* dial(int c, std::atomic<int>& v, const String& name, int lo, int hi, int def, Rectangle<int> at)
    {
        auto* d = dials.add(new Slider());
        d->setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
        d->setTextBoxStyle(Slider::NoTextBox, false, 0, 0);
        d->setRange(lo, hi, 1); d->setDoubleClickReturnValue(true, def);
        d->setValue(v.load(), dontSendNotification);
        d->onValueChange = [d, &v] { v = (int) d->getValue(); };
        d->setPopupDisplayEnabled(true, true, this);
        addAndMakeVisible(d); items.push_back({ d, &v, name, c, at });
        return d;
    }
    // "at" of a knob: x = column in thirds (0..2), y = row, width = number of thirds used
    void knobAt(int c, std::atomic<int>& v, const String& name, int lo, int hi, int def, int col, int row, int span = 1)
    { dial(c, v, name, lo, hi, def, { col, row, span, 1 }); }
    void panDial(int c, std::atomic<int>& v)
    {
        auto* d = dial(c, v, {}, -100, 100, 0, { 0, -1, 0, 0 });
        d->textFromValueFunction = [](double x) { return x < -0.5 ? "L " + String(roundToInt(-x)) : x > 0.5 ? "R " + String(roundToInt(x)) : String("C"); };
    }
    void faderDial(int c, std::atomic<int>& v)
    {
        auto* d = dial(c, v, {}, 0, 100, 80, { 0, -2, 0, 0 });
        d->setSliderStyle(Slider::LinearVertical);
        d->setSkewFactor(1.5);
        d->textFromValueFunction = [](double x) { return x < 0.5 ? String("-inf dB") : String(20.0 * std::log10(x / 80.0), 1) + " dB"; };
        fader[c] = d;
    }

    MixerPage(Arp& p) : a(p)
    {
        setLookAndFeel(&look);
        auto& k = a.desk.knob;
        for (int c = 0; c < PARTS; ++c)
        {
            knobAt(c, k[c][K_LOW], "LOW", -12, 12, 0, 0, 0); knobAt(c, k[c][K_MID], "MID", -12, 12, 0, 1, 0); knobAt(c, k[c][K_HIGH], "HIGH", -12, 12, 0, 2, 0);
            knobAt(c, k[c][K_DRIVE], "DRIVE", 0, 100, 0, 0, 1); knobAt(c, k[c][K_COMP], "COMP", 0, 100, 0, 2, 1);
            knobAt(c, k[c][K_REV], "AUX 1", 0, 100, 0, 0, 2); knobAt(c, k[c][K_DLY], "AUX 2", 0, 100, 0, 2, 2);
            panDial(c, k[c][K_PAN]);
            faderDial(c, a.pVol[c]);
            fader[c]->onDragStart = [this, c] { if (a.mapMode) a.mixLearn = c; };
            m[c].setButtonText("M"); s[c].setButtonText("S");
            addAndMakeVisible(m[c]); addAndMakeVisible(s[c]);
            m[c].onClick = [this, c] { a.pMute[c] = !a.pMute[c].load(); };
            s[c].onClick = [this, c] { a.pSolo[c] = !a.pSolo[c].load(); };
        }
        knobAt(REV, a.desk.revSize, "SIZE", 0, 100, 55, 0, 0); knobAt(REV, a.desk.revDamp, "DAMP", 0, 100, 50, 2, 0);
        panDial(REV, a.desk.revPan); faderDial(REV, a.desk.revLevel);
        knobAt(DLY, a.desk.dlyFeed, "FEEDBACK", 0, 90, 35, 0, 1, 3);
        panDial(DLY, a.desk.dlyPan); faderDial(DLY, a.desk.dlyLevel);
        knobAt(MST, k[PARTS][K_LOW], "LOW", -12, 12, 0, 0, 0); knobAt(MST, k[PARTS][K_MID], "MID", -12, 12, 0, 1, 0); knobAt(MST, k[PARTS][K_HIGH], "HIGH", -12, 12, 0, 2, 0);
        knobAt(MST, k[PARTS][K_DRIVE], "DRIVE", 0, 100, 0, 0, 1); knobAt(MST, k[PARTS][K_COMP], "COMP", 0, 100, 0, 2, 1);
        knobAt(MST, a.desk.ceiling, "CEILING dB", -12, 0, 0, 0, 2, 3);
        panDial(MST, a.desk.mstPan); faderDial(MST, a.desk.masterVol);
        for (int i : { 5, 6, 0, 7, 8, 1, 9, 2, 3, 10, 11, 4, 12, 13 }) time.addItem(delayTimes[i], i + 1);
        addAndMakeVisible(time);
        time.onChange = [this] { a.desk.dlyTime = time.getSelectedId() - 1; };
        for (int i = 0; i < LEADS; ++i)
        {
            auto& v = leadVol[i];
            v.setSliderStyle(Slider::LinearVertical); v.setTextBoxStyle(Slider::NoTextBox, false, 0, 0);
            v.setRange(0, 100, 1); v.setSkewFactor(1.5); v.setDoubleClickReturnValue(true, 80);
            v.setValue(a.leadVol[i].load(), dontSendNotification);
            v.onValueChange = [this, i] { a.leadVol[i] = (int) leadVol[i].getValue(); repaint(); };
            leadPick[i].setButtonText("LEAD " + String(i + 1));
            leadPick[i].getProperties().set("led", (int64) partHue[P_SOLO]);
            leadPick[i].onClick = [this, i] { a.leadSlot = i; };
            addAndMakeVisible(v); addAndMakeVisible(leadPick[i]);
        }
        addAndMakeVisible(back); back.onClick = [this] { fxPanel.setVisible(false); if (onBack) onBack(); };
        addChildComponent(fxPanel);
        startTimerHz(30);
    }
    ~MixerPage() override { setLookAndFeel(nullptr); }

    void timerCallback() override
    {
        if (!isVisible()) return;
        for (auto& it : items) if (!it.s->isMouseButtonDown()) it.s->setValue(it.v->load(), dontSendNotification);
        for (int c = 0; c < PARTS; ++c)
        { m[c].setToggleState(a.pMute[c].load(), dontSendNotification); s[c].setToggleState(a.pSolo[c].load(), dontSendNotification); }
        time.setSelectedId(a.desk.dlyTime.load() + 1, dontSendNotification);
        for (int i = 0; i < LEADS; ++i)
        {
            if (!leadVol[i].isMouseButtonDown()) leadVol[i].setValue(a.leadVol[i].load(), dontSendNotification);
            leadPick[i].setToggleState(a.leadSlot.load() == i, dontSendNotification);
        }
        fxPanel.sync();
        repaint();
    }
    Rectangle<int> column(int c) const
    {
        auto r = getLocalBounds().reduced(8).withTrimmedTop(34);
        const int gap = 12, w = (r.getWidth() - 2 * gap) / COLS;   // gaps before the aux returns and the master
        // the console sits at the bottom; faders take half of the free height
        const int h = FADER_Y + 28 + jmax(150, (r.getHeight() - FADER_Y - 28) / 2);
        return { r.getX() + c * w + (c >= REV ? gap : 0) + (c >= MST ? gap : 0), r.getBottom() - jmin(h, r.getHeight()), w - 4, jmin(h, r.getHeight()) };
    }
    Rectangle<int> slotRect(int c, int i) const { auto r = column(c); return { r.getX() + 4, r.getY() + SLOTS_Y + i * SLOT_H, r.getWidth() - 8, SLOT_H - 2 }; }
    Rectangle<int> faderArea(int c) const { auto r = column(c); return r.withTrimmedTop(FADER_Y).withTrimmedBottom(28).reduced(4, 0); }
    Rectangle<int> leadArea() const   // the free space over the console
    {
        const int top = 42, bottom = column(0).getY() - 8;
        const int h = jmin(230, bottom - top);
        return { 8, bottom - h, getWidth() - 16, h };
    }
    Rectangle<int> leadStrip(int i) const
    {
        const auto r = leadArea(); const int w = r.getWidth() / LEADS;
        return { r.getX() + i * w, r.getY(), w - 4, r.getHeight() };
    }
    void resized() override
    {
        back.setBounds(8, 6, 90, 26);
        const bool room = leadArea().getHeight() >= 110;
        for (int i = 0; i < LEADS; ++i)
        {
            auto r = leadStrip(i).reduced(4, 4);
            leadPick[i].setVisible(room); leadVol[i].setVisible(room);
            leadPick[i].setBounds(r.removeFromTop(22));
            r.removeFromTop(16); r.removeFromBottom(16);
            leadVol[i].setBounds(r.withSizeKeepingCentre(34, jmax(0, r.getHeight())));
        }
        for (auto& it : items)
        {
            const auto r = column(it.column);
            if (it.at.getY() == -1) it.s->setBounds(r.getCentreX() - 17, r.getY() + PAN_Y, 34, 34);
            else if (it.at.getY() == -2) it.s->setBounds(faderArea(it.column).withWidth(34));
            else
            {
                const int third = (r.getWidth() - 4) / 3;
                it.s->setBounds(r.getX() + 2 + it.at.getX() * third, r.getY() + KNOB_Y + it.at.getY() * 50 + 13, third * it.at.getWidth(), 34);
            }
        }
        for (int c = 0; c < PARTS; ++c)
        {
            const auto r = column(c);
            m[c].setBounds(r.getX() + 6, r.getY() + PAN_Y + 7, 24, 20);
            s[c].setBounds(r.getRight() - 30, r.getY() + PAN_Y + 7, 24, 20);
        }
        time.setBounds(column(DLY).getX() + 6, column(DLY).getY() + KNOB_Y + 14, column(DLY).getWidth() - 12, 26);
    }

    static void cubes(Graphics& g, Rectangle<int> area)   // the dark isometric pattern behind the console
    {
        Graphics::ScopedSaveState keep(g);
        g.reduceClipRegion(area);
        const float s = 24, w = s * 0.866f;
        Path p;
        for (int row = 0; row * s * 1.5f < area.getHeight() + s; ++row)
            for (int col = 0; col * w * 2 < area.getWidth() + w * 2; ++col)
            {
                const float x = area.getX() + col * w * 2 + (row % 2) * w, y = area.getY() + row * s * 1.5f;
                p.startNewSubPath(x, y - s); p.lineTo(x + w, y - s * 0.5f); p.lineTo(x + w, y + s * 0.5f); p.lineTo(x, y + s);
                p.lineTo(x - w, y + s * 0.5f); p.lineTo(x - w, y - s * 0.5f); p.closeSubPath();
                p.startNewSubPath(x - w, y - s * 0.5f); p.lineTo(x, y); p.lineTo(x + w, y - s * 0.5f);
                p.startNewSubPath(x, y); p.lineTo(x, y + s);
            }
        g.setColour(Colours::white.withAlpha(0.045f)); g.strokePath(p, PathStrokeType(1.5f));
    }
    void paint(Graphics& g) override
    {
        g.fillAll(mx::back);
        cubes(g, getLocalBounds());
        g.setColour(mx::ink); g.setFont(uiFont(16.0f, true)); g.drawText("Mixer", 110, 6, 200, 26, Justification::centredLeft);
        if (leadArea().getHeight() >= 110)
            for (int i = 0; i < LEADS; ++i)
            {
                auto r = leadStrip(i);
                g.setColour(mx::strip); g.fillRect(r);
                g.setColour(mx::edge); g.drawRect(r);
                g.setColour(gAccent == 6 ? mx::blue : K(partHue[P_SOLO])); g.fillRect(r.withHeight(2));
                r = r.reduced(4, 4); r.removeFromTop(22);
                const auto* inst = a.host[Arp::leadHost(i)].inst.get();
                g.setColour(mx::ink); g.setFont(uiFont(11.0f));
                g.drawText(inst != nullptr ? inst->getName() : String(leadSoundName[jlimit(0, LEAD_TONES - 1, a.leadSound[i].load())]), r.removeFromTop(16), Justification::centred, true);
                const int v = a.leadVol[i].load();
                g.setColour(mx::faint); g.setFont(uiFont(10.0f, true));
                g.drawText(v == 0 ? String("-inf dB") : String(20.0 * std::log10(v / 80.0), 1) + " dB", r.removeFromBottom(16), Justification::centred);
            }
        for (int c = 0; c < COLS; ++c)
        {
            const auto r = column(c);
            const Colour hue = gAccent == 6 ? mx::blue : c < PARTS ? K(partHue[c]) : c == MST ? Colours::white : mx::ring;
            g.setColour(mx::strip); g.fillRect(r);
            g.setColour(mx::edge); g.drawRect(r);

            const auto head = r.withHeight(24).reduced(3, 3);
            g.setColour(mx::box); g.fillRect(head);
            g.setColour(hue); g.fillRect(head.withHeight(2));
            g.setColour(Colours::white); g.setFont(uiFont(12.0f, true));
            g.drawText(c < PARTS ? String(partName[c]) : c == REV ? String("Aux 1 Reverb") : c == DLY ? String("Aux 2 Delay") : String("Master"), head, Justification::centred);

            g.setColour(mx::well); g.fillRect(r.getX() + 3, r.getY() + SLOTS_Y - 3, r.getWidth() - 6, SLOTS_FX * SLOT_H + 4);
            bool plusShown = false;
            for (int i = 0; i < SLOTS_FX; ++i)
            {
                const auto box = slotRect(c, i);
                const auto& slot = a.desk.rack[c][i];
                const int t = slot.type.load();
                if (t <= 0 || t > FX_COUNT)
                {
                    if (!plusShown) { g.setColour(mx::faint); g.setFont(uiFont(16.0f)); g.drawText("+", box.withTrimmedLeft(5), Justification::centredLeft); plusShown = true; }
                    continue;
                }
                const bool on = slot.on.load() != 0;
                g.setColour(mx::box); g.fillRect(box);
                g.setColour(on ? mx::blue : mx::edge); g.fillEllipse((float) box.getX() + 5, (float) box.getCentreY() - 3.5f, 7.0f, 7.0f);
                g.setColour(on ? mx::ink : mx::faint); g.setFont(uiFont(11.0f));
                g.drawText(fxDefs[t - 1].name, box.withTrimmedLeft(17).withTrimmedRight(2), Justification::centredLeft, true);
            }

            g.setColour(mx::faint); g.setFont(uiFont(9.0f, true));
            for (auto& it : items) if (it.column == c && it.name.isNotEmpty())
                g.drawText(it.name, it.s->getX() - 8, it.s->getY() - 12, it.s->getWidth() + 16, 11, Justification::centred);
            if (c == DLY) g.drawText("TIME", r.getX(), r.getY() + KNOB_Y, r.getWidth(), 12, Justification::centred);

            // dB scale next to the fader, then the stereo meter
            const auto f = faderArea(c);
            const Slider& sl = *fader[c];
            const float top = (float) f.getY() + 14, len = (float) f.getHeight() - 28;
            g.setFont(uiFont(9.0f, true));
            const int marks[] = { 2, 0, -3, -6, -12, -99 };
            for (const int db : marks)
            {
                const double value = db == -99 ? 0.0 : jmin(100.0, 80.0 * std::pow(10.0, db / 20.0));
                const float y = top + len * (float) (1.0 - const_cast<Slider&>(sl).valueToProportionOfLength(value));
                g.setColour(mx::edge); g.fillRect((float) f.getX() + 34, y, 4.0f, 1.0f);
                g.setColour(mx::faint); g.drawText(db == -99 ? String("-oo") : (db > 0 ? "+" : "") + String(db), f.getX() + 39, (int) y - 6, 24, 12, Justification::centredLeft);
            }
            const int index = c < PARTS ? c : c == REV ? PARTS + 1 : c == DLY ? PARTS + 2 : PARTS;
            const float levels[] = { a.desk.meter[index].load(), a.desk.meterR[index].load() };
            const auto meters = Rectangle<float>((float) f.getRight() - 19, top, 19.0f, len);
            for (int x = 0; x < 2; ++x)
            {
                const auto bar = Rectangle<float>(meters.getX() + x * 10.0f, meters.getY(), 8.0f, meters.getHeight());
                g.setColour(mx::well); g.fillRect(bar);
                const float level = jlimit(0.0f, 1.0f, (Decibels::gainToDecibels(levels[x], -60.0f) + 60.0f) / 60.0f);
                ColourGradient heat(K(0xffe5484d), 0, bar.getY(), K(0xff2faa6a), 0, bar.getBottom(), false);
                heat.addColour(0.12, K(0xffe8c547)); heat.addColour(0.35, K(0xff46c878));
                if (gAccent == 6) g.setColour(mx::blue); else g.setGradientFill(heat);
                g.fillRect(bar.withTop(bar.getBottom() - bar.getHeight() * level));
            }

            const auto out = r.withTop(r.getBottom() - 24).reduced(3, 3);
            g.setColour(mx::box); g.fillRect(out);
            g.setColour(mx::ink); g.setFont(uiFont(10.0f, true));
            g.drawText(c == MST ? "Audio Out" : c >= REV ? "Return" : "Main Out", out, Justification::centred);
        }
    }

    // ---- insert slots ----
    static PopupMenu effectMenu()
    {
        PopupMenu menu;
        for (int cat = 0; cat < (int) (sizeof(fxCats) / sizeof(fxCats[0])); ++cat)
        {
            PopupMenu group;
            for (int t = 0; t < FX_COUNT; ++t)
                if (fxDefs[t].cat == cat)
                {
                    PopupMenu presets;
                    for (int i = 0; i < 3; ++i) presets.addItem((t + 1) * 10 + i, fxDefs[t].preset[i].name);
                    group.addSubMenu(fxDefs[t].name, presets);
                }
            menu.addSubMenu(fxCats[cat], group);
        }
        return menu;
    }
    void showPanel(int c, int i)
    {
        const auto box = slotRect(c, i);
        const int x = jlimit(8, jmax(8, getWidth() - fxPanel.getWidth() - 8), box.getX());
        fxPanel.setTopLeftPosition(x, box.getBottom() + 4);
        fxPanel.open(a.desk.rack[c][i]);
    }
    void slotMenu(int c, int i)
    {
        auto& slot = a.desk.rack[c][i];
        const bool used = slot.type.load() > 0;
        PopupMenu menu = effectMenu();
        if (used)
        {
            menu.addSeparator();
            menu.addItem(1, slot.on.load() ? "Bypass" : "Enable");
            menu.addItem(2, "Move up", i > 0);
            menu.addItem(3, "Move down", i < SLOTS_FX - 1);
            menu.addItem(4, "Remove");
        }
        menu.setLookAndFeel(&look);
        menu.showMenuAsync(PopupMenu::Options().withTargetScreenArea(localAreaToGlobal(slotRect(c, i))),
            [safe = Component::SafePointer<MixerPage>(this), c, i](int id)
            {
                if (safe == nullptr || id <= 0) return;
                auto& rack = safe->a.desk.rack[c];
                if (id >= 10) { rack[i].set(id / 10, id % 10); safe->showPanel(c, i); }
                else if (id == 1) rack[i].on = rack[i].on.load() ? 0 : 1;
                else if (id == 4) { rack[i].type = 0; safe->fxPanel.setVisible(false); }
                else
                {
                    auto& other = rack[id == 2 ? i - 1 : i + 1];
                    auto swap = [](std::atomic<int>& x, std::atomic<int>& y) { const int t = x.load(); x = y.load(); y = t; };
                    swap(rack[i].type, other.type); swap(rack[i].on, other.on);
                    for (int k = 0; k < 3; ++k) swap(rack[i].p[k], other.p[k]);
                    safe->fxPanel.setVisible(false);
                }
                safe->repaint();
            });
    }
    void mouseDown(const MouseEvent& e) override
    {
        for (int c = 0; c < COLS; ++c)
            for (int i = 0; i < SLOTS_FX; ++i)
                if (const auto box = slotRect(c, i); box.contains(e.getPosition()))
                {
                    auto& slot = a.desk.rack[c][i];
                    if (e.mods.isPopupMenu() || slot.type.load() <= 0) slotMenu(c, i);
                    else if (e.x < box.getX() + 17) slot.on = slot.on.load() ? 0 : 1;   // the lamp is the bypass
                    else showPanel(c, i);
                    repaint();
                    return;
                }
        fxPanel.setVisible(false);
    }
};
