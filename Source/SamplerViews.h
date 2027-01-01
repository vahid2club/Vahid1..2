// what the FX tab needs to know about the page's layers
struct SynthLayers
{
    std::function<int()> count, chosen;
    std::function<Sampler&(int)> layer;
    std::function<void(int)> choose;
    Sampler& current() const { return layer(chosen()); }
};

// The MOD tab: amplifier, vibrato, pitch bend, portamento, global and four LFOs
struct SamplerMod : Component
{
    struct Item { int param; std::unique_ptr<Component> c; };
    std::vector<Item> items;
    std::function<Sampler&()> current;
    SamplerMod()
    {
        for (int p : { (int) S_DECLICK, (int) S_ATTACK, (int) S_HOLD, (int) S_DECAY, (int) S_SUSTAIN, (int) S_RELEASE, (int) S_SPIKE,
                       (int) S_DRIVE, (int) S_GAIN, (int) S_VELTRK, (int) S_PAN, (int) S_SPREAD, (int) S_RANDOM, (int) S_KTRK }) knob(p);
        choice(S_VSRC, { "Off", "Modwheel", "Aftertouch", "Always" }); knob(S_VSPD); knob(S_VDPT);
        knob(S_BMIN); knob(S_BMAX); knob(S_BSPD);
        choice(S_MONO, { "Poly", "Retrigger", "Legato" }); knob(S_PSPEED); toggle(S_PSYNC);
        knob(S_VOICES); knob(S_VELTRK); knob(S_GAIN);
        for (int k = 0; k < 4; ++k)
        {
            const int b = S_LFO + k * L_COUNT;
            choice(b + L_SHAPE, { "Sine", "Triangle", "Saw", "Square", "Random" }); choice(b + L_TARGET, { "Target: off", "Pitch", "Cutoff", "Volume", "Pan" });
            for (int j : { L_SPD, L_DPT, L_GRAN, L_SMOOTH, L_OFFSET }) knob(b + j);
            toggle(b + L_SYNC); toggle(b + L_TRIG);
        }
    }
    void add(int param, std::unique_ptr<Component> c) { addAndMakeVisible(*c); items.push_back({ param, std::move(c) }); }
    void knob(int p)
    {
        auto s = std::make_unique<Slider>(Slider::RotaryHorizontalVerticalDrag, Slider::TextBoxBelow);
        s->setTextBoxStyle(Slider::TextBoxBelow, false, 56, 15); s->setRange(smpRange[p].lo, smpRange[p].hi, 1); s->setDoubleClickReturnValue(true, smpRange[p].def);
        s->onValueChange = [this, p, w = s.get()] { current().p[p] = (int) w->getValue(); repaint(); };
        add(p, std::move(s));
    }
    void choice(int p, const StringArray& names)
    {
        auto b = std::make_unique<ComboBox>(); b->addItemList(names, 1);
        b->onChange = [this, p, w = b.get()] { if (w->getSelectedItemIndex() >= 0) current().p[p] = w->getSelectedItemIndex(); repaint(); };
        add(p, std::move(b));
    }
    void toggle(int p)
    {
        auto b = std::make_unique<TextButton>(smpRange[p].name);
        b->onClick = [this, p] { current().p[p] = current().p[p] != 0 ? 0 : 1; sync(); };
        add(p, std::move(b));
    }
    void sync()
    {
        for (auto& i : items)
        {
            const int v = current().p[i.param];
            if (auto* s = dynamic_cast<Slider*>(i.c.get())) { if (!s->isMouseButtonDown()) s->setValue(v, dontSendNotification); }
            else if (auto* b = dynamic_cast<ComboBox*>(i.c.get())) b->setSelectedItemIndex(v, dontSendNotification);
            else if (auto* t = dynamic_cast<TextButton*>(i.c.get())) t->setToggleState(v != 0, dontSendNotification);
        }
        repaint();
    }
    // ---- layout: amp across the top, then four small modules, then the LFOs
    Rectangle<int> amp() const { return { 0, 0, getWidth(), getHeight() * 30 / 100 }; }
    Rectangle<int> small(int i) const { const int w = getWidth() / 4; return { i * w, amp().getBottom() + 8, w - 8, getHeight() * 22 / 100 }; }
    Rectangle<int> lfoBox(int k) const { const int w = getWidth() / 4, y = small(0).getBottom() + 8; return { k * w, y, w - 8, getHeight() - y }; }
    Rectangle<int> curve() const { auto r = amp().reduced(8).withTrimmedTop(16); return r.withTrimmedBottom(88); }
    Rectangle<int> lfoCurve(int k) const { auto r = lfoBox(k).reduced(8).withTrimmedTop(16); return r.withTrimmedBottom(148); }
    void resized() override
    {
        size_t n = 0;
        auto put = [&](int x, int y, int w, int h) { items[n++].c->setBounds(x, y, w, h); };
        auto knobs = [&](Rectangle<int> r, int count) { const int w = jmin(90, r.getWidth() / count), x = r.getCentreX() - w * count / 2; for (int i = 0; i < count; ++i) put(x + i * w, r.getY(), w - 4, 66); };
        knobs(amp().reduced(8).removeFromBottom(68), 14);
        auto r = small(0).reduced(8).withTrimmedTop(20); put(r.getX(), r.getY() + 24, r.getWidth() / 2 - 8, 28); knobs(r.removeFromRight(r.getWidth() / 2).withTrimmedTop(14), 2);
        knobs(small(1).reduced(8).withTrimmedTop(34), 3);
        r = small(2).reduced(8).withTrimmedTop(20); put(r.getX(), r.getY() + 24, r.getWidth() / 2 - 8, 28);
        auto right = r.removeFromRight(r.getWidth() / 2); knobs(right.withTrimmedTop(14), 1); put(right.getCentreX() - 30, right.getY() + 82, 60, 22);
        knobs(small(3).reduced(8).withTrimmedTop(34), 3);
        for (int k = 0; k < 4; ++k)
        {
            auto l = lfoBox(k).reduced(8); l.removeFromTop(lfoCurve(k).getBottom() - l.getY() + 4);
            auto boxes = l.removeFromTop(26); put(boxes.getX(), boxes.getY(), boxes.getWidth() / 2 - 2, 26); put(boxes.getCentreX() + 2, boxes.getY(), boxes.getWidth() / 2 - 2, 26);
            l.removeFromTop(16);
            knobs(l.removeFromTop(68), 5);
            l.removeFromTop(4);
            put(l.getCentreX() - 66, l.getY(), 60, 22); put(l.getCentreX() + 6, l.getY(), 60, 22);
        }
    }
    void paint(Graphics& g) override
    {
        auto module = [&](Rectangle<int> r, const String& name)
        {
            g.setColour(panel); g.fillRoundedRectangle(r.toFloat(), 6.0f);
            g.setColour(text); g.setFont(uiFont(12.0f, true)); g.drawText(name, r.reduced(10, 6), Justification::topLeft);
        };
        module(amp(), "Amp"); const char* names[] = { "Vibrato", "Pitchbend", "Portamento", "Global" };
        for (int i = 0; i < 4; ++i) module(small(i), names[i]);
        for (int k = 0; k < 4; ++k) module(lfoBox(k), "LFO" + String(k + 1));
        g.setColour(dim); g.setFont(uiFont(10.0f, true));
        for (auto& i : items)
            if (dynamic_cast<Slider*>(i.c.get()) != nullptr) g.drawText(smpRange[i.param].name, i.c->getX(), i.c->getY() - 12, i.c->getWidth(), 12, Justification::centred);
        auto& m = current();
        // amp envelope
        const auto c = curve().toFloat(); g.setColour(bg); g.fillRect(c);
        const float a = (float) jmax(2, m.p[S_ATTACK].load()), h = (float) m.p[S_HOLD], d = (float) m.p[S_DECAY], rel = (float) m.p[S_RELEASE], s = m.p[S_SUSTAIN] / 100.0f;
        const float total = a + h + d + rel + 500.0f, x1 = c.getX() + c.getWidth() * a / total, x2 = x1 + c.getWidth() * h / total,
                    x3 = x2 + c.getWidth() * d / total, x4 = x3 + c.getWidth() * 500.0f / total, sy = c.getBottom() - s * c.getHeight();
        Path env; env.startNewSubPath(c.getX(), c.getBottom()); env.lineTo(x1, c.getY()); env.lineTo(x2, c.getY());
        env.quadraticTo(x2 + (x3 - x2) * 0.25f, sy, x3, sy); env.lineTo(x4, sy); env.quadraticTo(x4 + (c.getRight() - x4) * 0.25f, c.getBottom(), c.getRight(), c.getBottom());
        g.setColour(Colours::white); g.strokePath(env, PathStrokeType(1.5f));
        for (int k = 0; k < 4; ++k)
        {
            const auto w = lfoCurve(k).toFloat(); g.setColour(bg); g.fillRect(w);
            const int b = S_LFO + k * L_COUNT;
            Path p;
            for (int x = 0; x <= (int) w.getWidth(); x += 2)
            {
                float v = Synth::lfoWave(m.p[b + L_SHAPE], 2.0 * x / w.getWidth() + m.p[b + L_OFFSET] / 100.0);
                if (const int gran = m.p[b + L_GRAN]; gran > 0) { const float steps = 1.0f + (100 - gran) / 8.0f; v = std::round(v * steps) / steps; }
                const float y = w.getCentreY() - v * w.getHeight() * 0.4f * (m.p[b + L_DPT] / 100.0f);
                if (x == 0) p.startNewSubPath(w.getX(), y); else p.lineTo(w.getX() + x, y);
            }
            g.setColour(Colours::white.withAlpha(m.p[b + L_TARGET] != 0 ? 1.0f : 0.35f)); g.strokePath(p, PathStrokeType(1.5f));
        }
    }
};

// The FX tab: the layers with mute / solo / volume / pan, the filter modifier and three effects
struct SamplerFx : Component
{
    SynthLayers get;                       // the instrument's layers
    TextButton name[4], mute[4], solo[4], pick[3], power[3];
    Slider vol[4], pan[4], filter[8], value[3][3];
    ComboBox preset[3];
    float level[4] {};
    const int filterParam[8] = { S_FVEL, S_ENVAMT, S_CUTOFF, S_RES, S_FATK, S_ENVDEC, S_FSUS, S_FREL };
    void knob(Slider& s, int lo, int hi)
    { s.setSliderStyle(Slider::RotaryHorizontalVerticalDrag); s.setTextBoxStyle(Slider::NoTextBox, false, 0, 0); s.setRange(lo, hi, 1); s.setPopupDisplayEnabled(true, true, nullptr); addAndMakeVisible(s); }
    SamplerFx()
    {
        for (int i = 0; i < 4; ++i)
        {
            mute[i].setButtonText("M"); solo[i].setButtonText("S");
            for (auto* c : std::initializer_list<Component*> { &name[i], &mute[i], &solo[i] }) addAndMakeVisible(c);
            knob(vol[i], 0, 100); knob(pan[i], -100, 100);
            name[i].onClick = [this, i] { if (get.choose) get.choose(i); };
            mute[i].onClick = [this, i] { auto& p = get.layer(i).p[S_MUTE]; p = p != 0 ? 0 : 1; sync(); };
            solo[i].onClick = [this, i] { auto& p = get.layer(i).p[S_SOLO]; p = p != 0 ? 0 : 1; sync(); };
            vol[i].onValueChange = [this, i] { get.layer(i).p[S_GAIN] = (int) vol[i].getValue(); };
            pan[i].onValueChange = [this, i] { get.layer(i).p[S_PAN] = (int) pan[i].getValue(); };
        }
        for (int k = 0; k < 8; ++k)
        {
            const auto& r = smpRange[filterParam[k]]; knob(filter[k], r.lo, r.hi); filter[k].setDoubleClickReturnValue(true, r.def);
            filter[k].onValueChange = [this, k] { get.current().p[filterParam[k]] = (int) filter[k].getValue(); repaint(); };
        }
        for (int s = 0; s < 3; ++s)
        {
            for (auto* c : std::initializer_list<Component*> { &pick[s], &power[s], &preset[s] }) addAndMakeVisible(c);
            power[s].setButtonText("ON");
            pick[s].onClick = [this, s] { menu(s); };
            power[s].onClick = [this, s] { if (auto* f = slot(s)) { f->on = f->on != 0 ? 0 : 1; sync(); } };
            preset[s].setTextWhenNothingSelected("Preset");
            preset[s].onChange = [this, s] { if (auto* f = slot(s); f != nullptr && preset[s].getSelectedId() > 0) { f->set(f->type, preset[s].getSelectedId() - 1); sync(); } };
            for (int k = 0; k < 3; ++k) { knob(value[s][k], 0, 100); value[s][k].setPopupDisplayEnabled(false, false, nullptr); value[s][k].onValueChange = [this, s, k] { if (auto* f = slot(s)) { f->p[k] = (int) value[s][k].getValue(); repaint(); } }; }
        }
    }
    FxSlot* slot(int s) { auto& m = get.current(); return m.ownFx != nullptr ? &m.ownFx->slot[s] : nullptr; }
    void menu(int s)
    {
        PopupMenu all; const auto* now = slot(s); const int type = now != nullptr ? now->type.load() : 0;
        all.addItem(1000, "No effect", true, type == 0); all.addSeparator();
        for (int c = 0; c < numElementsInArray(fxCats); ++c)
        {
            PopupMenu sub;
            for (int t = 0; t < FX_COUNT; ++t) if (fxDefs[t].cat == c) sub.addItem(t + 1, fxDefs[t].name, true, type == t + 1);
            if (sub.getNumItems() > 0) all.addSubMenu(fxCats[c], sub);
        }
        all.showMenuAsync(PopupMenu::Options().withTargetComponent(pick[s]), [safe = Component::SafePointer<SamplerFx>(this), s, m = &get.current()](int r)
        {
            if (safe == nullptr || r <= 0) return;
            m->needFx(m->fxRate, m->fxBlock).slot[s].set(r == 1000 ? 0 : r);
            safe->sync();
        });
    }
    void sync()
    {
        const int count = get.count(), chosen = get.chosen();
        for (int i = 0; i < 4; ++i)
        {
            for (Component* c : std::initializer_list<Component*> { &name[i], &mute[i], &solo[i], &vol[i], &pan[i] }) c->setVisible(i < count);
            if (i >= count) continue;
            auto& m = get.layer(i);
            name[i].setButtonText(String(i + 1) + " - " + (m.files.isEmpty() ? String("Layer") : File(m.files[0]).getFileNameWithoutExtension()));
            name[i].setToggleState(i == chosen, dontSendNotification);
            mute[i].setToggleState(m.p[S_MUTE] != 0, dontSendNotification); solo[i].setToggleState(m.p[S_SOLO] != 0, dontSendNotification);
            if (!vol[i].isMouseButtonDown()) vol[i].setValue(m.p[S_GAIN].load(), dontSendNotification);
            if (!pan[i].isMouseButtonDown()) pan[i].setValue(m.p[S_PAN].load(), dontSendNotification);
            level[i] = jmax(m.meter.exchange(0.0f), level[i] * 0.7f);
        }
        for (int k = 0; k < 8; ++k) if (!filter[k].isMouseButtonDown()) filter[k].setValue(get.current().p[filterParam[k]].load(), dontSendNotification);
        for (int s = 0; s < 3; ++s)
        {
            const auto* f = slot(s); const int type = f != nullptr ? f->type.load() : 0;
            pick[s].setButtonText(type > 0 ? fxDefs[type - 1].name : "+ Add effect");
            power[s].setVisible(type > 0); preset[s].setVisible(type > 0);
            power[s].setToggleState(f != nullptr && f->on != 0, dontSendNotification);
            if (type > 0 && preset[s].getProperties()["type"] != var(type))
            {
                preset[s].getProperties().set("type", type); preset[s].clear(dontSendNotification);
                for (int k = 0; k < 3; ++k) preset[s].addItem(fxDefs[type - 1].preset[k].name, k + 1);
            }
            for (int k = 0; k < 3; ++k)
            {
                value[s][k].setVisible(type > 0 && String(fxDefs[jmax(0, type - 1)].label[k]).isNotEmpty());
                if (type > 0 && !value[s][k].isMouseButtonDown()) value[s][k].setValue(f->p[k].load(), dontSendNotification);
            }
        }
        repaint();
    }
    Rectangle<int> list() const { return { 0, 0, jmin(460, getWidth() / 3), getHeight() }; }
    Rectangle<int> filterBox() const { return { list().getRight() + 8, 0, getWidth() - list().getRight() - 8, getHeight() * 38 / 100 }; }
    Rectangle<int> fxBox(int s) const { const int w = filterBox().getWidth() / 3, y = filterBox().getBottom() + 8; return { filterBox().getX() + s * w, y, w - (s < 2 ? 8 : 0), getHeight() - y }; }
    void resized() override
    {
        for (int i = 0; i < 4; ++i)
        {
            Rectangle<int> r(8, 34 + i * 58, list().getWidth() - 16, 50);
            r.removeFromRight(16);
            pan[i].setBounds(r.removeFromRight(48)); vol[i].setBounds(r.removeFromRight(48));
            mute[i].setBounds(r.removeFromLeft(30).reduced(2, 12)); solo[i].setBounds(r.removeFromLeft(30).reduced(2, 12));
            name[i].setBounds(r.reduced(6, 10));
        }
        const auto f = filterBox(); const int w = (f.getWidth() - 20) / 8;
        for (int k = 0; k < 8; ++k) filter[k].setBounds(f.getX() + 10 + k * w, f.getBottom() - 76, w, 56);
        for (int s = 0; s < 3; ++s)
        {
            auto r = fxBox(s).reduced(10);
            r.removeFromTop(20);
            auto top = r.removeFromTop(30); power[s].setBounds(top.removeFromRight(52)); pick[s].setBounds(top.withTrimmedRight(6));
            r.removeFromTop(8); preset[s].setBounds(r.removeFromTop(28)); r.removeFromTop(24);
            for (int k = 0; k < 3; ++k) value[s][k].setBounds(r.getX() + k * r.getWidth() / 3, r.getY(), r.getWidth() / 3, 64);
        }
    }
    void paint(Graphics& g) override
    {
        auto module = [&](Rectangle<int> r, const String& title)
        { g.setColour(panel); g.fillRoundedRectangle(r.toFloat(), 6.0f); g.setColour(text); g.setFont(uiFont(12.0f, true)); g.drawText(title, r.reduced(10, 6), Justification::topLeft); };
        module(list(), "Layers"); module(filterBox(), "Filter modifier");
        for (int i = 0; i < get.count(); ++i)
        {
            const int y = 34 + i * 58;
            g.setColour(K(0xff4ade80)); g.fillRect(2, y, 3, 50);
            g.setColour(bg); g.fillRect(list().getWidth() - 18, y + 4, 8, 42);
            const int h = roundToInt(jmin(1.0f, level[i] * 2.0f) * 42.0f);
            g.setColour(K(0xff4ade80)); g.fillRect(list().getWidth() - 18, y + 46 - h, 8, h);
            g.setColour(dim); g.setFont(uiFont(9.0f)); g.drawText("Vol", vol[i].getX(), y + 40, 48, 12, Justification::centred); g.drawText("Pan", pan[i].getX(), y + 40, 48, 12, Justification::centred);
        }
        auto& m = get.current();
        g.setColour(dim); g.setFont(uiFont(10.0f, true));
        const char* names[] = { "Vel", "Env", "Cutoff", "Res", "Atk", "Dec", "Sus", "Rel" };
        for (int k = 0; k < 8; ++k) g.drawText(names[k], filter[k].getX(), filter[k].getBottom() + 2, filter[k].getWidth(), 12, Justification::centred);
        const auto c = filterBox().reduced(10).withTrimmedTop(18).withTrimmedBottom(82).toFloat();
        g.setColour(bg); g.fillRect(c);
        const float a = (float) m.p[S_FATK], d = (float) m.p[S_ENVDEC], rel = (float) m.p[S_FREL], s = m.p[S_FSUS] / 100.0f, total = a + d + rel + 500.0f;
        const float x1 = c.getX() + c.getWidth() * a / total, x2 = x1 + c.getWidth() * d / total, x3 = x2 + c.getWidth() * 500.0f / total, sy = c.getBottom() - s * c.getHeight();
        Path e; e.startNewSubPath(c.getX(), c.getBottom()); e.lineTo(x1, c.getY()); e.quadraticTo(x1 + (x2 - x1) * 0.25f, sy, x2, sy); e.lineTo(x3, sy);
        e.quadraticTo(x3 + (c.getRight() - x3) * 0.25f, c.getBottom(), c.getRight(), c.getBottom());
        g.setColour(Colours::white); g.strokePath(e, PathStrokeType(1.5f));
        for (int sl = 0; sl < 3; ++sl)
        {
            module(fxBox(sl), "Effect " + String(sl + 1));
            if (const auto* f = slot(sl); f != nullptr && f->type.load() > 0)
                for (int k = 0; k < 3; ++k)
                {
                    const int t = f->type.load(); if (!value[sl][k].isVisible()) continue;
                    const auto b = value[sl][k].getBounds();
                    g.setColour(dim); g.setFont(uiFont(10.0f, true)); g.drawText(fxDefs[t - 1].label[k], b.getX(), b.getY() - 14, b.getWidth(), 12, Justification::centred);
                    g.setColour(text); g.drawText(fxValueText(t, k, f->p[k].load()), b.getX(), b.getBottom() + 2, b.getWidth(), 12, Justification::centred);
                }
        }
    }
};

// The sampler of one part: sound controls on top, then the sample and its mapping (keys x velocity)
struct SamplerPage : Component, Timer, FileDragAndDropTarget
{
    static constexpr int N = 6, KNOBS = 13;
    Arp& a;
    const int parts[N] = { P_ARP, P_GTR, P_CHORD, P_BASS, P_SOLO, P_ROLL };
    TextButton back { "Back" }, load { "Load samples" }, add { "+ Add" }, clear { "Clear" }, modBtn { "MOD" }, fxBtn { "LAYER FX" }, use { "Use sampler" }, tab[N];
    Slider knob[KNOBS], zone[5];
    SamplerMod mod;
    SamplerFx fxPage;
    SynButton layerTab[Synth::LAYERS];
    TextButton addLayer { "+" };
    int layer = 0;
    SlotEditor editor;                    // start / end / loop / reverse / fit ... of the chosen file, as in the Drum Rack
    std::shared_ptr<SampleSet> shown;     // keeps the edited file alive
    int dragEdge = 0, downX = 0, downY = 0, from[5] {};
    ComboBox leadBox, artView, zoneArt;
    int shownBank = -1, shownSlot = -1;   // bass and guitar: which technique is shown, and which one a file belongs to
    int shownFamily = -1;
    std::unique_ptr<FileChooser> chooser;
    std::function<void()> onBack;
    int part = P_ARP, sel = 0;
    SamplerPage(Arp& p) : a(p)
    {
        for (Component* c : std::initializer_list<Component*> { &back, &load, &add, &clear, &modBtn, &fxBtn, &use, &editor }) addAndMakeVisible(c);
        for (int i = 0; i < N; ++i)
        {
            tab[i].setButtonText(partName[parts[i]]); addAndMakeVisible(tab[i]);
            tab[i].onClick = [this, i] { part = parts[i]; sel = 0; sync(); };
        }
        for (int k = 0; k < KNOBS; ++k)
        {
            knob[k].setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
            knob[k].setTextBoxStyle(Slider::TextBoxBelow, false, 70, 16);
            knob[k].setRange(smpRange[k].lo, smpRange[k].hi, 1); knob[k].setDoubleClickReturnValue(true, smpRange[k].def); addAndMakeVisible(knob[k]);
            knob[k].onValueChange = [this, k] { current().p[k] = (int) knob[k].getValue(); repaint(); };
        }
        const int lo[] = { 0, 0, 0, 1, 1 };
        editor.projectBpm = &a.bpmNow;
        for (int k = 0; k < 5; ++k)
        {
            zone[k].setSliderStyle(Slider::LinearBar); zone[k].setRange(lo[k], 127, 1); addAndMakeVisible(zone[k]);
            if (k < 3) zone[k].textFromValueFunction = [](double v) { return MidiMessage::getMidiNoteName((int) v, true, true, 3); };
            zone[k].onValueChange = [this, k] { if (auto* z = chosen()) z->m[k] = (int) zone[k].getValue(); repaint(); };
        }
        addChildComponent(artView); addChildComponent(zoneArt); addChildComponent(leadBox);
        for (int i = 0; i < LEADS; ++i) leadBox.addItem("LEAD " + String(i + 1), i + 1);
        leadBox.onChange = [this] { if (leadBox.getSelectedItemIndex() >= 0) a.leadSlot = leadBox.getSelectedItemIndex(); sync(); };
        artView.onChange = [this] { sel = firstOf(view()); repaint(); };
        zoneArt.onChange = [this]
        {
            if (auto* z = chosen(); z != nullptr && zoneArt.getSelectedItemIndex() >= 0)
            { z->m[8] = zoneArt.getSelectedItemIndex(); artView.setSelectedItemIndex(z->m[8], dontSendNotification); }
            repaint();
        };
        back.onClick = [this] { if (onBack) onBack(); };
        for (int i = 0; i < Synth::LAYERS; ++i)
        {
            layerTab[i].setButtonText(String(i + 1) + " - Layer"); addChildComponent(layerTab[i]);
            layerTab[i].setTooltip("Layers sound together. Right-click: remove.");
            layerTab[i].onPick = [this, i](bool right) { if (right) layerMenu(i); else { layer = i; sync(); } };
        }
        addAndMakeVisible(addLayer); addLayer.setTooltip("Add a layer");
        addLayer.onClick = [this]
        {
            auto& n = a.synth.layers[bank()];
            if (n.load() >= Synth::LAYERS) return;
            a.synth.smp[bank() + Synth::SMP_COUNT * n.load()].reset();
            layer = n.load(); ++n; sync();
        };
        addChildComponent(mod); mod.current = [this]() -> Sampler& { return current(); };
        fxPage.get.count = [this] { return jlimit(1, (int) Synth::LAYERS, a.synth.layers[bank()].load()); };
        fxPage.get.chosen = [this] { return layer; };
        fxPage.get.layer = [this](int i) -> Sampler& { return a.synth.smp[bank() + Synth::SMP_COUNT * i]; };
        fxPage.get.choose = [this](int i) { layer = i; sync(); };
        addChildComponent(fxPage);
        modBtn.setClickingTogglesState(true); fxBtn.setClickingTogglesState(true);
        modBtn.onClick = [this] { if (modBtn.getToggleState()) fxBtn.setToggleState(false, dontSendNotification); showTabs(); };
        fxBtn.onClick = [this] { if (fxBtn.getToggleState()) modBtn.setToggleState(false, dontSendNotification); showTabs(); };
        clear.onClick = [this] { current().mapping.clear(); current().load({}); sel = 0; sync(); };
        use.onClick = [this] { if (hasVst()) a.removeInstrument(host()); a.pSynth[part] = true; sync(); };
        load.onClick = [this] { choose(false); };
        add.onClick = [this] { choose(true); };
        startTimerHz(10); sync();
    }
    void choose(bool append)
    {
        chooser = std::make_unique<FileChooser>("Samples for " + String(partName[part]) + " (note in the file name, e.g. Oud C3.wav)", File(), "*.wav;*.aif;*.aiff;*.mp3;*.flac");
        chooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles | FileBrowserComponent::canSelectMultipleItems,
            [this, to = part, slot = slotOf(), append, art = append ? view() : 0](const FileChooser& fc)
            {
                StringArray paths; if (append) paths = a.synth.smp[slot].files;
                for (auto& f : fc.getResults()) paths.addIfNotAlreadyThere(f.getFullPathName());
                if (!fc.getResults().isEmpty()) take(to, slot, paths, art);
            });
    }
    int bank() const { return a.synth.bankOf(part); }
    int slotOf() const { return bank() + Synth::SMP_COUNT * layer; }   // the instrument's chosen layer
    Sampler& current() { return a.synth.smp[slotOf()]; }
    void layerMenu(int i)
    {
        PopupMenu m; m.addItem(1, "Remove layer " + String(i + 1), a.synth.layers[bank()].load() > 1);
        m.showMenuAsync(PopupMenu::Options().withTargetComponent(layerTab[i]), [safe = Component::SafePointer<SamplerPage>(this), i, b = bank()](int r)
        {
            if (safe == nullptr || r != 1) return;
            auto& synth = safe->a.synth; const int n = synth.layers[b].load();
            synth.layers[b] = n - 1;
            for (int k = i; k + 1 < n; ++k) synth.smp[b + Synth::SMP_COUNT * k].copyFrom(synth.smp[b + Synth::SMP_COUNT * (k + 1)]);
            synth.smp[b + Synth::SMP_COUNT * (n - 1)].reset();
            safe->layer = jmin(safe->layer, n - 2); safe->sel = 0; safe->sync();
        });
    }
    SampleSet::Zone* chosen() { auto s = current().set; return s != nullptr && isPositiveAndBelow(sel, (int) s->zones.size()) ? s->zones[(size_t) sel].get() : nullptr; }
    bool otherTab() const { return mod.isVisible() || fxPage.isVisible(); }
    void showTabs()   // MOD and LAYER FX take the place of the mapping and the sample editor
    {
        mod.setVisible(modBtn.getToggleState()); fxPage.setVisible(fxBtn.getToggleState());
        const bool on = otherTab();
        for (auto& k : knob) k.setVisible(!on);
        for (int k = 0; k < 5; ++k) zone[k].setVisible(!on);
        editor.setVisible(!on);
        sync();
    }
    int host() const { return part == P_SOLO ? Arp::leadHost(a.leadSlot.load()) : part; }
    bool hasVst() const { return a.host[host()].inst != nullptr; }
    // while this page is open the MIDI keyboard plays this part
    void visibilityChanged() override { a.testPart = isVisible() ? part : -1; if (isVisible()) sync(); }
    int view() const { return artView.isVisible() ? jmax(0, artView.getSelectedItemIndex()) : 0; }
    int firstOf(int art)
    {
        if (auto s = current().set) for (int i = 0; i < (int) s->zones.size(); ++i) if (s->zones[(size_t) i]->m[8] == art) return i;
        return -1;
    }
    void take(int to, int slot, const StringArray& paths, int art) { auto& s = a.synth.smp[slot]; s.load(paths, art); if (s.set != nullptr) a.pSynth[to] = true; part = to; sel = firstOf(art); sync(); }
    bool isInterestedInFileDrag(const StringArray&) override { return true; }
    void filesDropped(const StringArray& f, int, int) override   // dropped files join the ones already there
    {
        auto paths = current().files; for (auto& p : f) paths.addIfNotAlreadyThere(p);
        take(part, slotOf(), paths, view());
    }
    void syncArt()
    {
        const int fam = current().family; const bool on = fam != FAM_PLAIN;
        artView.setVisible(on); zoneArt.setVisible(on && !otherTab());
        if (fam != shownFamily)
        {
            shownFamily = fam; artView.clear(dontSendNotification); zoneArt.clear(dontSendNotification);
            for (int i = 0; i < artCount(fam); ++i) { artView.addItem(artName(fam, i), i + 1); zoneArt.addItem(artName(fam, i), i + 1); }
            artView.setSelectedItemIndex(0, dontSendNotification); sel = firstOf(0);
        }
        for (int i = 0; i < artCount(fam); ++i)   // how many files each technique has
        {
            int n = 0; if (auto s = current().set) for (auto& z : s->zones) n += z->m[8] == i;
            artView.changeItemText(i + 1, artName(fam, i) + (n > 0 ? "  (" + String(n) + ")" : String()));
        }
        auto* z = chosen();
        zoneArt.setEnabled(z != nullptr);
        if (z != nullptr) zoneArt.setSelectedItemIndex(z->m[8], dontSendNotification);
    }
    void sync()
    {
        if (shownBank != bank()) { shownBank = bank(); layer = 0; }   // another part or lead sound
        const int count = jlimit(1, (int) Synth::LAYERS, a.synth.layers[bank()].load());
        layer = jlimit(0, count - 1, layer);
        if (shownSlot != slotOf()) { shownSlot = slotOf(); sel = 0; }
        for (int i = 0; i < Synth::LAYERS; ++i) { layerTab[i].setVisible(i < count); layerTab[i].setToggleState(i == layer, dontSendNotification); }
        addLayer.setVisible(count < Synth::LAYERS);
        addLayer.setBounds(340 + count * 124, 6, 36, 28);
        leadBox.setVisible(part == P_SOLO);
        leadBox.setSelectedItemIndex(a.leadSlot.load(), dontSendNotification);
        syncArt();
        for (int i = 0; i < N; ++i) { tab[i].setToggleState(parts[i] == part, dontSendNotification);
            if (parts[i] == P_SOLO) tab[i].setButtonText("LEAD " + String(a.leadSlot.load() + 1)); tab[i].setColour(TextButton::buttonOnColourId, K(partHue[parts[i]]).withAlpha(0.6f)); }
        for (int k = 0; k < KNOBS; ++k) if (!knob[k].isMouseButtonDown()) knob[k].setValue(current().p[k].load(), dontSendNotification);
        auto* z = chosen();
        for (int k = 0; k < 5; ++k) { zone[k].setEnabled(z != nullptr); if (z != nullptr && !zone[k].isMouseButtonDown()) zone[k].setValue(z->m[k].load(), dontSendNotification); }
        shown = current().set;
        editor.slot = z != nullptr ? &z->s : nullptr;
        a.testPart = isVisible() ? part : -1; a.testArt = view();
        if (mod.isVisible()) mod.sync();
        if (fxPage.isVisible()) fxPage.sync();
        use.setToggleState(a.pSynth[part].load() && !hasVst(), dontSendNotification);
        use.setButtonText(hasVst() ? "Replace VST with sampler" : "Use sampler");
        repaint();
    }
    void timerCallback() override
    {
        if (!isVisible()) return;
        if (auto* z = chosen(); z != nullptr && z->s.command.exchange(0) == 1)   // the editor's Play button
            a.audition(part, z->m[0], 100, 0, 1500, false, view());
        sync();
    }
    // ---- layout: sound knobs, mapping of the file, mapping picture, keys, sample editor
    static int knobX(int k) { return 20 + k * 100 + (k >= 5) * 24 + (k >= 9) * 24; }
    static constexpr int rowY = 248;
    int editorHeight() const { return jlimit(260, 380, getHeight() * 38 / 100); }
    Rectangle<int> keysArea() const { return { 20, getHeight() - editorHeight() - 56, getWidth() - 40, 46 }; }
    Rectangle<int> grid() const { const int y = rowY + 46; return { 20, y, getWidth() - 40, jmax(60, keysArea().getY() - y - 2) }; }
    Rectangle<float> box(const SampleSet::Zone& z) const
    {
        const auto r = grid().toFloat(); const float kw = r.getWidth() / 128.0f, vh = r.getHeight() / 127.0f;
        return { r.getX() + z.m[1] * kw, r.getBottom() - z.m[4] * vh, jmax(1, z.m[2] - z.m[1] + 1) * kw, jmax(1, z.m[4] - z.m[3] + 1) * vh };
    }
    void resized() override
    {
        back.setBounds(8, 6, 110, 28);
        for (int i = 0; i < Synth::LAYERS; ++i) layerTab[i].setBounds(340 + i * 124, 6, 118, 28);
        const int w = jmin(140, (getWidth() - 40) / N);
        for (int i = 0; i < N; ++i) tab[i].setBounds(20 + i * w, 46, w - 6, 30);
        int x = 20;
        for (auto [c, width] : std::initializer_list<std::pair<Component*, int>> { { &load, 130 }, { &add, 70 }, { &clear, 70 }, { &modBtn, 70 }, { &fxBtn, 100 }, { &use, 200 } })
        { c->setBounds(x, 86, width, 30); x += width + 6; }
        artView.setBounds(x + 10, 86, 220, 30);
        leadBox.setBounds(x + 10, 86, 160, 30);
        for (int k = 0; k < KNOBS; ++k) knob[k].setBounds(knobX(k), 154, 88, 80);
        const int zw = (getWidth() - 40) / 6;
        for (int k = 0; k < 5; ++k) zone[k].setBounds(20 + k * zw, rowY + 16, zw - 8, 24);
        zoneArt.setBounds(20 + 5 * zw, rowY + 16, zw - 8, 24);
        editor.setBounds(12, getHeight() - editorHeight() - 4, getWidth() - 24, editorHeight());
        mod.setBounds(12, 124, getWidth() - 24, getHeight() - 130);
        fxPage.setBounds(mod.getBounds());
    }
    // ---- drawing
    void paint(Graphics& g) override
    {
        g.fillAll(bg);
        g.setColour(noteCol); g.setFont(displayFont(22.0f)); g.drawText("SAMPLER", 130, 6, 200, 28, Justification::centredLeft);
        // under each layer tab, its envelope
        for (int i = 0; i < Synth::LAYERS; ++i)
        {
            if (!layerTab[i].isVisible()) continue;
            auto& m = a.synth.smp[bank() + Synth::SMP_COUNT * i];
            const float x = (float) layerTab[i].getX(), wd = (float) layerTab[i].getWidth(), top = 35.0f, low = 43.0f;
            const float sus = low - (low - top) * m.p[S_SUSTAIN] / 100.0f, rise = 2.0f + wd * 0.2f * m.p[S_ATTACK] / 4000.0f, fall = 6.0f + wd * 0.5f * m.p[S_DECAY] / 8000.0f;
            Path e; e.startNewSubPath(x, low); e.lineTo(x + rise, top); e.quadraticTo(x + rise + fall * 0.25f, sus, x + rise + fall, sus); e.lineTo(x + wd - 10, sus); e.lineTo(x + wd, low);
            g.setColour(K(0xff4ade80).withAlpha(m.set != nullptr ? 1.0f : 0.3f)); g.strokePath(e, PathStrokeType(1.3f));
        }
        if (otherTab()) return;
        const Colour hue(partHue[part]);
        const auto set = current().set;
        const char* title[] = { "OSCILLATOR", "AMP ENVELOPE", "FILTER" };
        const int first[] = { 0, 5, 9, 13 };
        for (int i = 0; i < 3; ++i)
        {
            const Rectangle<int> box(knobX(first[i]) - 4, 124, knobX(first[i + 1] - 1) + 96 - knobX(first[i]), 114);
            g.setColour(panel); g.fillRoundedRectangle(box.toFloat(), 6.0f);
            g.setColour(hue); g.setFont(uiFont(10.0f, true).withExtraKerningFactor(0.15f)); g.drawText(title[i], box.withHeight(16), Justification::centred);
        }
        g.setColour(dim); g.setFont(uiFont(10.0f, true));
        for (int k = 0; k < KNOBS; ++k) g.drawText(smpRange[k].name, knobX(k), 141, 88, 12, Justification::centred);
        for (int k = 0; k < 5; ++k) g.drawText(zoneName[k], zone[k].getX(), rowY, zone[k].getWidth(), 12, Justification::centred);
        if (zoneArt.isVisible()) g.drawText("TECHNIQUE", zoneArt.getX(), rowY, zoneArt.getWidth(), 12, Justification::centred);

        // mapping: keys left to right, velocity bottom to top
        const auto r = grid();
        g.setColour(panel); g.fillRect(r);
        g.setColour(Colours::white.withAlpha(0.05f));
        for (int n = 0; n <= 128; n += 12) g.fillRect((float) r.getX() + n * r.getWidth() / 128.0f, (float) r.getY(), 1.0f, (float) r.getHeight());
        if (set != nullptr)
            for (int i = 0; i < (int) set->zones.size(); ++i)
            {
                if (set->zones[(size_t) i]->m[8] != view()) continue;
                const auto b = box(*set->zones[(size_t) i]).reduced(0.5f);
                g.setColour(hue.withAlpha(i == sel ? 0.75f : 0.3f)); g.fillRect(b);
                g.setColour(i == sel ? Colours::white : hue); g.drawRect(b, 1.0f);
                if (b.getWidth() > 40 && b.getHeight() > 14) { g.setFont(uiFont(11.0f)); g.drawText(set->zones[(size_t) i]->name, b.reduced(3), Justification::centred, true); }
            }
        const auto k = keysArea().toFloat(); const float kw = k.getWidth() / 128.0f;
        if (set == nullptr)
        {
            g.setColour(dim); g.setFont(uiFont(14.0f));
            g.drawText("Drop samples here, or press Load samples. Note names in the file names map them to the keys.", r, Justification::centred);
        }
        auto* z = chosen();
        for (int n = 0; n < 128; ++n)
        {
            const bool black = ScaleKeys::isBlack(n % 12);
            g.setColour(z != nullptr && z->m[0] == n ? K(0xffff5f63) : black ? K(0xff15171b) : K(0xffd9dbe0));
            g.fillRect(k.getX() + n * kw, k.getY(), kw - 0.6f, black ? k.getHeight() * 0.62f : k.getHeight());
            if (n % 12 == 0) { g.setColour(Colours::black); g.setFont(uiFont(8.0f, true)); g.drawText(MidiMessage::getMidiNoteName(n, true, true, 3), Rectangle<float>(k.getX() + n * kw - 6, k.getBottom() - 11, kw + 12, 10), Justification::centred); }
        }
    }
    // mapping: drag a zone to move it, drag an edge to change its key or velocity range; a click plays it
    static constexpr int LEFT = 1, RIGHT = 2, TOP = 4, BOTTOM = 8, MOVE = 16;
    int zoneAt(Point<float> p) const   // the chosen one first, so overlapping zones stay reachable
    {
        const auto s = current_();
        if (s == nullptr) return -1;
        auto hit = [&](int i) { return isPositiveAndBelow(i, (int) s->zones.size()) && s->zones[(size_t) i]->m[8] == view() && box(*s->zones[(size_t) i]).expanded(4).contains(p); };
        if (hit(sel)) return sel;
        for (int i = (int) s->zones.size(); --i >= 0;) if (hit(i)) return i;
        return -1;
    }
    std::shared_ptr<SampleSet> current_() const { return a.synth.smp[slotOf()].set; }
    int edgesAt(Point<float> p, int i) const
    {
        const auto s = current_();
        if (s == nullptr || i < 0) return 0;
        const auto b = box(*s->zones[(size_t) i]);
        const float mx = jmin(6.0f, b.getWidth() / 3), my = jmin(6.0f, b.getHeight() / 3);
        int e = p.x < b.getX() + mx ? LEFT : p.x > b.getRight() - mx ? RIGHT : 0;
        e |= p.y < b.getY() + my ? TOP : p.y > b.getBottom() - my ? BOTTOM : 0;
        return e != 0 ? e : MOVE;
    }
    void mouseMove(const MouseEvent& e) override
    {
        const int k = edgesAt(e.position, zoneAt(e.position));
        const bool h = (k & (LEFT | RIGHT)) != 0, up = (k & (TOP | BOTTOM)) != 0;
        setMouseCursor(k == MOVE ? MouseCursor::DraggingHandCursor : h && up ? MouseCursor::CrosshairCursor : h ? MouseCursor::LeftRightResizeCursor
                       : up ? MouseCursor::UpDownResizeCursor : MouseCursor::NormalCursor);
    }
    void mouseDown(const MouseEvent& e) override
    {
        dragEdge = 0;
        if (otherTab()) return;
        const auto r = grid(), k = keysArea();
        if (!r.contains(e.getPosition()) && !k.contains(e.getPosition())) return;
        const int note = jlimit(0, 127, (e.x - r.getX()) * 128 / jmax(1, r.getWidth()));
        int vel = 100;
        if (r.contains(e.getPosition()))
        {
            vel = jlimit(1, 127, (r.getBottom() - e.y) * 127 / jmax(1, r.getHeight()));
            if (const int hit = zoneAt(e.position); hit >= 0)
            {
                sel = hit; dragEdge = edgesAt(e.position, hit);
                for (int i = 0; i < 5; ++i) from[i] = chosen()->m[i].load();
                downX = e.x; downY = e.y;
            }
        }
        a.audition(part, note, vel, 0, 600, false, view());
        sync();
    }
    void mouseDrag(const MouseEvent& e) override
    {
        auto* z = chosen();
        if (z == nullptr || dragEdge == 0 || e.getDistanceFromDragStart() < 3) return;
        const auto r = grid();
        const int dk = roundToInt((e.x - downX) * 128.0 / r.getWidth()), dv = roundToInt((downY - e.y) * 127.0 / r.getHeight());
        const int root = from[0], lo = from[1], hi = from[2], vlo = from[3], vhi = from[4];
        if (dragEdge == MOVE)
        {
            const int k = jlimit(-lo, 127 - hi, dk), v = jlimit(1 - vlo, 127 - vhi, dv);
            z->m[0] = jlimit(0, 127, root + k); z->m[1] = lo + k; z->m[2] = hi + k; z->m[3] = vlo + v; z->m[4] = vhi + v;
        }
        if (dragEdge & LEFT)   z->m[1] = jlimit(0, hi, lo + dk);
        if (dragEdge & RIGHT)  z->m[2] = jlimit(lo, 127, hi + dk);
        if (dragEdge & TOP)    z->m[4] = jlimit(vlo, 127, vhi + dv);
        if (dragEdge & BOTTOM) z->m[3] = jlimit(1, vhi, vlo + dv);
        sync();
    }
    void mouseUp(const MouseEvent&) override { dragEdge = 0; }
};
