// Sample editor, drum rack page and the loop clip editor
struct Knobs   // a table of labelled number boxes bound to atomics
{
    OwnedArray<Slider> box; OwnedArray<Label> label; std::vector<std::atomic<int>*> value;
    Slider& add(Component& parent, const String& name, int lo, int hi)
    {
        auto* s = box.add(new Slider(Slider::LinearBar, Slider::TextBoxLeft));
        auto* l = label.add(new Label({}, name));
        s->setRange(lo, hi, 1); l->setFont(uiFont(11.0f));
        parent.addAndMakeVisible(s); parent.addAndMakeVisible(l);
        return *s;
    }
    void place(int i, Rectangle<int> r) { label[i]->setBounds(r.removeFromTop(16)); box[i]->setBounds(r.removeFromTop(24)); }
};
static void drawWave(Graphics& g, const AudioBuffer<float>& b, Rectangle<int> area, bool reverse)
{
    const int n = b.getNumSamples(), w = area.getWidth(), lanes = jmin(2, b.getNumChannels());
    if (n == 0 || w <= 0) return;
    const int per = jmax(1, n / w), h = area.getHeight() / lanes;
    g.setColour(noteCol);
    for (int c = 0; c < lanes; ++c) for (int x = 0; x < w; ++x)
    {
        int from = jmin(n - 1, (int) ((int64) x * n / w)); const int len = jmin(per, n - from);
        if (reverse) from = n - from - len;
        const float m = jmin(1.0f, b.getMagnitude(c, from, len));
        g.fillRect((float) (area.getX() + x), area.getY() + h * (c + 0.5f) - m * h * 0.47f, 1.0f, jmax(1.0f, m * h * 0.94f));
    }
}
struct SlotEditor : Component, Timer
{
    SampleBank::Slot* slot = nullptr;
    Knobs knobs; ComboBox loop, filter; TextButton reverse { "Reverse" }, gate { "Gate" }, snap { "Snap" }, play { "Play / Stop" },
               fit { "Fit to tempo" }, halfBpm { "BPM /2" }, twiceBpm { "BPM x2" };
    ComboBox grid, length, quant; TextButton choke { "Cut other pads" }; bool padOptions = false; Slider fileBpm; Label bpmLabel;
    std::atomic<double>* projectBpm = nullptr;
    int drag = -1;
    double projectTempo() const { return projectBpm != nullptr ? projectBpm->load() : 120.0; }
    double fileTempo() const { return slot != nullptr && slot->ed.bpm.load() > 0 ? slot->ed.bpm.load() / 10.0 : projectTempo(); }
    void setFileTempo(double v) { if (slot != nullptr) slot->ed.bpm = roundToInt(jlimit(40.0, 300.0, v) * 10); repaint(); }
    double gridStep() const   // one snap step in marker units (0..10000), 0 = zero crossings only
    {
        static const double beatsPer[] = { 0, 1.0, 0.5, 0.25, 0.125 };
        const int n = slot != nullptr ? slot->audio.getNumSamples() : 0, g = jlimit(0, 4, grid.getSelectedItemIndex());
        return n > 0 && g > 0 ? 10000.0 * beatsPer[g] * 60.0 / fileTempo() * slot->rate / n : 0.0;
    }
    int snapped(int v) const
    {
        if (!snap.getToggleState() || slot == nullptr) return v;
        const int n = slot->audio.getNumSamples();
        if (const double step = gridStep(); step > 0)
        {
            const double line = std::round(v / step) * step;
            return std::abs(10000 - v) < std::abs(line - v) ? 10000 : jlimit(0, 10000, roundToInt(line));
        }
        if (n <= 2 || v <= 0 || v >= 10000) return v;
        const bool rev = slot->ed.reverse.load() != 0;
        auto at = [&](int k) { return slot->audio.getSample(0, rev ? n - 1 - k : k); };
        const int from = (int) ((int64) v * n / 10000);
        for (int d = 0; d < 4000; ++d)
            for (const int k : { from + d, from - d })
                if (k >= 0 && k + 1 < n && at(k) * at(k + 1) <= 0) return (int) ((int64) k * 10000 / n);
        return v;
    }
    SlotEditor()
    {
        const char* names[] = { "Start", "End", "Loop start", "Loop end", "Crossfade ms", "Transpose st", "Detune ct", "Gain 0.1dB", "Pan",
                                "Fade in ms", "Fade out ms", "Frequency", "Res", "Vol < Vel %", "Volume" };
        const int lo[] = { 0, 0, 0, 0, 0, -48, -50, -360, -100, 0, 0, 0, 0, 0, 0 };
        const int hi[] = { 10000, 10000, 10000, 10000, 500, 48, 50, 240, 100, 2000, 2000, 100, 100, 100, 100 };
        for (int i = 0; i < 15; ++i)
            knobs.add(*this, names[i], lo[i], hi[i]).onValueChange = [this, i]
            { if (auto* v = target(i)) v->store(i < 4 ? snapped((int) knobs.box[i]->getValue()) : (int) knobs.box[i]->getValue()); repaint(); };
        loop.addItemList({ "Loop off", "Loop forward", "Loop ping-pong" }, 1); filter.addItemList({ "Filter off", "Low pass", "High pass" }, 1);
        loop.onChange = [this] { if (slot) slot->ed.loopMode = loop.getSelectedItemIndex(); };
        filter.onChange = [this] { if (slot) slot->ed.filter = filter.getSelectedItemIndex(); };
        reverse.onClick = [this] { if (slot) slot->ed.reverse = !slot->ed.reverse.load(); };
        gate.onClick = [this] { if (slot) slot->ed.gate = !slot->ed.gate.load(); };
        snap.setClickingTogglesState(true); snap.setToggleState(true, dontSendNotification);
        snap.onClick = [this] { repaint(); };
        grid.addItemList({ "Zero cross", "1 beat", "1/8", "1/16", "1/32" }, 1); grid.setSelectedItemIndex(3, dontSendNotification);
        grid.onChange = [this] { repaint(); };
        bpmLabel.setText("File BPM", dontSendNotification); bpmLabel.setJustificationType(Justification::centredRight);
        fileBpm.setSliderStyle(Slider::IncDecButtons); fileBpm.setTextBoxStyle(Slider::TextBoxLeft, false, 62, 24); fileBpm.setRange(40, 300, 0.1);
        fileBpm.onValueChange = [this] { setFileTempo(fileBpm.getValue()); };
        fit.onClick = [this]
        {
            if (slot == nullptr) return;
            if (slot->ed.bpm.load() <= 0) setFileTempo(projectTempo());
            slot->ed.fit = !slot->ed.fit.load(); timerCallback();
        };
        halfBpm.onClick = [this] { setFileTempo(fileTempo() / 2); timerCallback(); };
        twiceBpm.onClick = [this] { setFileTempo(fileTempo() * 2); timerCallback(); };
        length.addItemList(playLengths, 1);
        length.onChange = [this] { if (slot) slot->ed.len = length.getSelectedItemIndex(); };
        addAndMakeVisible(length);
        for (Component* c : std::initializer_list<Component*> { &fit, &bpmLabel, &fileBpm, &halfBpm, &twiceBpm, &grid }) addAndMakeVisible(c);
        quant.addItemList({ "Start: at song position", "Start: on next beat", "Start: on next bar" }, 1);
        quant.onChange = [this] { if (slot) slot->ed.quant = quant.getSelectedItemIndex(); };
        choke.onClick = [this] { if (slot) slot->ed.choke = !slot->ed.choke.load(); timerCallback(); };
        addChildComponent(quant); addChildComponent(choke);
        play.onClick = [this] { if (slot) slot->command = slot->playing.load() || slot->waiting.load() ? 2 : 1; };
        for (Component* c : std::initializer_list<Component*> { &loop, &filter, &reverse, &gate, &snap, &play }) addAndMakeVisible(c);
        startTimerHz(15);
    }
    void showPadOptions(bool on) { padOptions = on; quant.setVisible(on); choke.setVisible(on); resized(); repaint(); }
    std::atomic<int>* target(int i)
    {
        if (slot == nullptr) return nullptr;
        auto& e = slot->ed;
        std::atomic<int>* t[] = { &e.start, &e.end, &e.loopStart, &e.loopEnd, &e.crossfade, &e.transpose, &e.detune, &e.gain, &e.pan,
                                  &e.fadeIn, &e.fadeOut, &e.freq, &e.res, &e.velSens, &slot->volume };
        return t[i];
    }
    void timerCallback() override
    {
        if (slot == nullptr) return;
        for (int i = 0; i < 15; ++i) if (!knobs.box[i]->isMouseButtonDown()) knobs.box[i]->setValue(target(i)->load(), dontSendNotification);
        loop.setSelectedItemIndex(slot->ed.loopMode.load(), dontSendNotification);
        filter.setSelectedItemIndex(slot->ed.filter.load(), dontSendNotification);
        length.setSelectedItemIndex(slot->ed.len.load(), dontSendNotification);
        quant.setSelectedItemIndex(slot->ed.quant.load(), dontSendNotification);
        choke.setToggleState(slot->ed.choke.load() != 0, dontSendNotification);
        reverse.setToggleState(slot->ed.reverse.load() != 0, dontSendNotification);
        gate.setToggleState(slot->ed.gate.load() != 0, dontSendNotification);
        fit.setToggleState(slot->ed.fit.load() != 0, dontSendNotification);
        if (!fileBpm.isMouseButtonDown(true) && !fileBpm.hasKeyboardFocus(true)) fileBpm.setValue(fileTempo(), dontSendNotification);
        repaint();
    }
    Rectangle<int> wave() const { return getLocalBounds().reduced(8).withTrimmedTop(20).withTrimmedBottom(padOptions ? 206 : 174); }
    void resized() override
    {
        auto r = getLocalBounds().reduced(8).removeFromBottom(padOptions ? 198 : 166);
        if (padOptions)
        {
            auto pads = r.removeFromTop(28);
            quant.setBounds(pads.removeFromLeft(jmin(240, pads.getWidth() / 2)).reduced(2));
            choke.setBounds(pads.removeFromLeft(jmin(180, pads.getWidth())).reduced(2));
            r.removeFromTop(4);
        }
        auto top = r.removeFromTop(28);
        for (Component* c : std::initializer_list<Component*> { &play, &reverse, &gate, &snap, &loop, &filter, &length })
        { c->setBounds(top.removeFromLeft(top.getWidth() > 0 ? jmax(1, getWidth() / 7) : 0).reduced(2)); }
        r.removeFromTop(4);
        auto row = r.removeFromTop(28);
        const int u = row.getWidth() / 8;
        fit.setBounds(row.removeFromLeft(u * 3 / 2).reduced(2));
        bpmLabel.setBounds(row.removeFromLeft(u)); fileBpm.setBounds(row.removeFromLeft(u * 2).reduced(2));
        halfBpm.setBounds(row.removeFromLeft(u).reduced(2)); twiceBpm.setBounds(row.removeFromLeft(u).reduced(2));
        grid.setBounds(row.reduced(2));
        const int w = r.getWidth() / 8;
        for (int i = 0; i < 15; ++i) knobs.place(i, { r.getX() + (i % 8) * w, r.getY() + 6 + (i / 8) * 46, w - 6, 42 });
    }
    void paint(Graphics& g) override
    {
        g.fillAll(panel);
        g.setColour(text); g.setFont(uiFont(13.0f, true));
        const bool has = slot != nullptr && slot->audio.getNumSamples() > 0;
        g.drawText(has ? File(slot->path).getFileName() : String("- no sample -"), 8, 4, getWidth() - 16, 20, Justification::centredLeft);
        const auto w = wave();
        g.setColour(bg); g.fillRect(w);
        if (!has) return;
        drawWave(g, slot->audio, w, slot->ed.reverse.load() != 0);
        if (const double step = gridStep(); snap.getToggleState() && step > 0 && w.getWidth() * step / 10000.0 >= 4)
        {
            g.setColour(Colours::white.withAlpha(0.16f));
            for (double v = step; v < 10000; v += step) g.fillRect((float) (w.getX() + w.getWidth() * v / 10000.0), (float) w.getY(), 1.0f, (float) w.getHeight());
        }
        auto xOf = [&](int v) { return w.getX() + w.getWidth() * v / 10000.0f; };
        g.setColour(Colours::black.withAlpha(0.55f));
        g.fillRect((float) w.getX(), (float) w.getY(), xOf(slot->ed.start) - w.getX(), (float) w.getHeight());
        g.fillRect(xOf(slot->ed.end), (float) w.getY(), w.getRight() - xOf(slot->ed.end), (float) w.getHeight());
        const std::atomic<int>* m[] = { &slot->ed.start, &slot->ed.end, &slot->ed.loopStart, &slot->ed.loopEnd };
        for (int i = 0; i < (slot->ed.loopMode.load() != 0 ? 4 : 2); ++i)
        {
            g.setColour(i < 2 ? Colours::white : Colours::cyan);
            g.fillRect(xOf(m[i]->load()) - 1.0f, (float) w.getY(), 2.0f, (float) w.getHeight());
        }
    }
    void mouseDown(const MouseEvent& e) override   // grab the nearest marker
    {
        drag = -1;
        if (slot == nullptr || !wave().contains(e.getPosition())) return;
        const int v = (e.x - wave().getX()) * 10000 / jmax(1, wave().getWidth());
        int best = 100000;
        for (int i = 0; i < (slot->ed.loopMode.load() != 0 ? 4 : 2); ++i)
            if (const int d = std::abs(v - target(i)->load()); d < best) { best = d; drag = i; }
        mouseDrag(e);
    }
    void mouseDrag(const MouseEvent& e) override
    {
        if (drag < 0) return;
        int v = jlimit(0, 10000, (e.x - wave().getX()) * 10000 / jmax(1, wave().getWidth()));
        v = snapped(v);
        target(drag)->store(v); repaint();
    }
};

#include "Slicer.h"
struct DrumRackPage : Component, Timer, FileDragAndDropTarget
{
    DrumKit& kit; SampleBank& bank;
    TextButton slicerBtn { "Loop slicer" }, back { "Back" }, load { "Load" }, clearBtn { "Clear" };
    SlotEditor editor; Slicer slicer;
    std::unique_ptr<Audition> preview; std::unique_ptr<FileChooser> chooser;
    std::function<void()> onBack;
    int sel = 0, hover = -1;
    DrumRackPage(DrumKit& k, SampleBank& b, std::atomic<double>& tempo) : kit(k), bank(b), slicer(k, b, tempo)
    {
        editor.projectBpm = &tempo;
        for (Component* c : std::initializer_list<Component*> { &back, &load, &clearBtn, &editor }) addAndMakeVisible(c);
        addAndMakeVisible(slicerBtn); addChildComponent(slicer);
        slicerBtn.onClick = [this] { showSlicer(!slicer.isVisible()); if (slicer.isVisible()) follow(); };
        slicer.page = [this] { return static_cast<Component*>(this); };
        slicer.selectedPad = [this] { return sel; };
        slicer.editPad = [this](int i) { select(i); showSlicer(false); };
        slicer.dropOnPad = [this](Point<int> p, int slice)
        {
            const int i = padAt(p);
            if (i >= 0) { slicer.assign(slice, i); select(i); }
            return i >= 0;
        };
        back.onClick = [this] { if (onBack) onBack(); };
        load.onClick = [this] { browse(); };
        clearBtn.onClick = [this] { SampleBank::erase(kit.pad[sel], kit.lock); repaint(); };
        select(0); startTimerHz(10);
    }
    static String note(int i) { return MidiMessage::getMidiNoteName(DrumKit::FIRST + i, true, true, 3); }
    void select(int i) { sel = i; editor.slot = &kit.pad[i]; editor.timerCallback(); repaint(); }
    void browse()
    {
        Audition::browse(bank, preview, chooser, "Sample for " + note(sel), [this, i = sel](File f) { SampleBank::read(kit.pad[i], kit.lock, f, 30); if (slicer.isVisible() && sel == i) follow(); repaint(); });
    }
    void timerCallback() override { if (isVisible()) repaint(); }
    String offered;   // the pad file last handed to the slicer
    void follow()     // the slicer shows the file of the selected pad
    {
        auto& p = kit.pad[sel];
        if (!p.loaded.load() || p.path == slicer.loop.path) return;
        // keep the loop being edited: its own slices, and a file it has been given already, don't replace it
        const bool slice = File(p.path).isAChildOf(slicer.sliceFolder().getParentDirectory());
        if (slicer.has() && (slice || p.path == offered)) return;
        offered = p.path; slicer.open(File(offered));
    }
    void showSlicer(bool on) { slicer.setVisible(on); editor.setVisible(!on); slicerBtn.setToggleState(on, dontSendNotification); }
    int padAt(Point<int> p) const { for (int k = 0; k < DrumKit::PADS; ++k) if (cell(k).contains(p)) return k; return -1; }
    // files dragged from Explorer: short sounds go to the pads, loops to the slicer
    static bool isSound(const String& f) { return File(f).hasFileExtension("wav;mp3;aif;aiff"); }
    static bool isLoop(const File& f)
    {
        if (bpmFromName(f) > 0) return true;
        AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> r(fm.createReaderFor(f));
        return r != nullptr && r->lengthInSamples > r->sampleRate * 3;
    }
    bool isInterestedInFileDrag(const StringArray& files) override { for (auto& f : files) if (isSound(f)) return true; return false; }
    void fileDragMove(const StringArray&, int x, int y) override { hover = padAt({ x, y }); repaint(); }
    void fileDragExit(const StringArray&) override { hover = -1; repaint(); }
    void filesDropped(const StringArray& files, int x, int y) override
    {
        int pad = padAt({ x, y }); hover = -1;
        const bool onSlicer = pad < 0;
        for (auto& name : files)
        {
            if (!isSound(name)) continue;
            const File f(name);
            if (onSlicer || (files.size() == 1 && isLoop(f)))
            {
                if (pad >= 0) select(pad);
                showSlicer(true); slicer.open(f); break;
            }
            if (pad >= DrumKit::PADS) break;
            if (SampleBank::read(kit.pad[pad], kit.lock, f, 30)) { kit.pad[pad].ed.restore({}); select(pad); ++pad; }
        }
        repaint();
    }
    Rectangle<int> cell(int k) const   // lowest note bottom-left
    {
        const int w = jmin(96, getWidth() / 12), h = jmin(84, (getHeight() - 60) / 8);   // all 32 pads: 4 across, 8 up
        return Rectangle<int>(12 + (k % 4) * w, 48 + (7 - k / 4) * h, w - 4, h - 4);
    }
    void resized() override
    {
        back.setBounds(8, 6, 110, 28); load.setBounds(300, 6, 80, 28); clearBtn.setBounds(384, 6, 80, 28);
        slicerBtn.setBounds(472, 6, 120, 28);
        const int x = cell(3).getRight() + 12;
        editor.setBounds(x, 44, getWidth() - x - 8, jmin(460, getHeight() - 52));
        slicer.setBounds(x, 44, getWidth() - x - 8, jmin(520, getHeight() - 52));
    }
    void paint(Graphics& g) override
    {
        g.fillAll(bg);
        g.setColour(noteCol); g.setFont(displayFont(22.0f)); g.drawText("DRUM RACK", 130, 6, 165, 28, Justification::centredLeft);
        for (int k = 0; k < DrumKit::PADS; ++k)
        {
            const int i = k; auto r = cell(k); auto& p = kit.pad[i];
            g.setColour(p.playing.load() ? noteCol.withAlpha(0.6f) : panel); g.fillRoundedRectangle(r.toFloat(), 4.0f);
            if (i == hover) { g.setColour(K(0xffff9a2e)); g.drawRoundedRectangle(r.toFloat(), 4.0f, 3.0f); }
            if (i == sel) { g.setColour(noteCol); g.drawRoundedRectangle(r.toFloat(), 4.0f, 2.0f); }
            g.setColour(text); g.setFont(uiFont(12.0f));
            g.drawFittedText(p.loaded.load() ? File(p.path).getFileNameWithoutExtension() : note(i), r.reduced(4).withTrimmedBottom(18), Justification::centred, 2);
            auto foot = r.removeFromBottom(18);
            const char* t[] = { "M", ">", "S" };
            for (int n = 0; n < 3; ++n)
            {
                auto c = foot.removeFromLeft(n == 2 ? foot.getWidth() : r.getWidth() / 3);
                g.setColour((n == 0 && kit.mute[i]) || (n == 2 && kit.solo[i]) ? noteCol : dim);
                g.drawText(t[n], c, Justification::centred);
            }
        }
    }
    void hit(int i)   // play the loaded file; a second click stops a looping pad
    {
        auto& p = kit.pad[i];
        if (!p.loaded.load()) return;
        if (p.playing.load() && p.ed.loopMode.load() != 0) { p.command = 2; return; }
        p.velocity = 100; p.command = 1;
    }
    void mouseDown(const MouseEvent& e) override
    {
        for (int k = 0; k < DrumKit::PADS; ++k)
            if (const auto r = cell(k); r.contains(e.getPosition()))
            {
                const int i = k; select(i);
                if (e.y > r.getBottom() - 18)
                {
                    const int n = (e.x - r.getX()) * 3 / r.getWidth();
                    if (n == 0) kit.mute[i] = !kit.mute[i].load();
                    else if (n == 1) hit(i);
                    else kit.solo[i] = !kit.solo[i].load();
                }
                else if (e.getNumberOfClicks() > 1) browse();
                else if (!e.mods.isPopupMenu()) hit(i);
            }
    }
};
