// Drum rack loop slicer: warp (same engine as the Loop section), two grids, slices to pads
struct Slicer : Component, Timer
{
    DrumKit& kit; SampleBank& bank; std::atomic<double>& tempo;
    LoopTrack loop; SpinLock guard;
    std::function<double()> barLen, beatLen;                 // quarter notes, from METER
    std::function<std::vector<double>(double)> mainLines;    // the program's QUANTIZE lines up to n quarters
    std::function<Component*()> page;
    std::function<bool(Point<int>, int)> dropOnPad;          // slice released over a pad
    std::function<int()> selectedPad;
    TextButton load { "Load loop" }, play { "Play / Stop" }, warp { "Warp" }, find { "Find hits" }, quantize { "Quantize hits" },
               reset { "Reset warp" }, half { "Beats /2" }, twice { "Beats x2" }, less { "Beats -" }, more { "Beats +" }, toPads { "Slices to pads" }, editSlice { "Edit slice" },
               addCut { "+ Add cut" }, removeCut { "- Remove cut" }, snap { "Quantize: ON" };
    double grab = 0;   // free dragging keeps the distance between mouse and line
    ComboBox grid, by;
    std::unique_ptr<FileChooser> chooser;
    String message;
    int chosen = -1, mark = -1, cut = -1; bool carrying = false;
    std::vector<double> manual;   // hand-made cuts, in quarter notes
    int lastBy = 0;
    std::function<void(int)> editPad;
    std::map<int, std::pair<int, String>> placed;   // slice -> pad and the file written for it

    Slicer(DrumKit& k, SampleBank& b, std::atomic<double>& t) : kit(k), bank(b), tempo(t)
    {
        loop.guard = &guard;
        for (Component* c : std::initializer_list<Component*> { &load, &play, &warp, &find, &quantize, &reset, &half, &twice, &less, &more, &toPads, &editSlice, &addCut, &removeCut, &snap, &grid, &by }) addAndMakeVisible(c);
        addCut.setClickingTogglesState(true); removeCut.setClickingTogglesState(true); snap.setClickingTogglesState(true);
        snap.setToggleState(true, dontSendNotification);
        addCut.onClick = [this] { if (addCut.getToggleState()) removeCut.setToggleState(false, dontSendNotification); repaint(); };
        removeCut.onClick = [this] { if (removeCut.getToggleState()) addCut.setToggleState(false, dontSendNotification); repaint(); };
        snap.onClick = [this] { snap.setButtonText(snap.getToggleState() ? "Quantize: ON" : "Quantize: OFF"); };
        grid.addItemList({ "Grid: 1 bar", "Grid: 1/4", "Grid: 1/8", "Grid: 1/16", "Grid: 1/32" }, 1); grid.setSelectedItemIndex(3, dontSendNotification);
        by.addItemList({ "Slice by grid", "Slice by hits", "Manual cuts" }, 1); by.setSelectedItemIndex(0, dontSendNotification);
        grid.onChange = [this] { chosen = -1; if (by.getSelectedItemIndex() != 2) placed.clear(); repaint(); };
        by.onChange = [this]
        {
            const int now = by.getSelectedItemIndex();
            if (now == 2 && manual.empty() && has()) seed(cutsFor(lastBy));   // start from the cuts already shown
            lastBy = now; chosen = -1; placed.clear(); repaint();
        };
        editSlice.onClick = [this] { edit(); };
        load.onClick = [this]
        {
            chooser = std::make_unique<FileChooser>("Loop to slice", File(), "*.wav;*.mp3;*.aif;*.aiff");
            chooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                                 [this](const FileChooser& fc) { if (fc.getResult() != File()) open(fc.getResult()); });
        };
        play.onClick = [this]
        {
            auto& s = bank.slot[SampleBank::SLOTS];
            if (s.playing.load()) s.command = 2; else { rebuild(); audition(loop.ready); }
        };
        warp.onClick = [this] { loop.warp = loop.warp.load() ? 0 : 1; loop.changed = true; };
        find.onClick = [this] { loop.findMarks(0); };
        quantize.onClick = [this] { loop.findMarks(step()); };
        reset.onClick = [this] { loop.marks.clear(); loop.changed = true; };
        half.onClick = [this] { setBeats(loop.beats.load() / 2); };
        twice.onClick = [this] { setBeats(loop.beats.load() * 2); };
        less.onClick = [this] { setBeats(loop.beats.load() - 1); };
        more.onClick = [this] { setBeats(loop.beats.load() + 1); };
        toPads.onClick = [this] { distribute(); };
        startTimerHz(10);
    }
    bool has() const { return loop.ready.getNumSamples() > 0; }
    void open(const File& f)
    {
        if (!loop.load(f)) { message = "Could not read that loop (WAV, MP3 or AIFF, up to 2 minutes)."; repaint(); return; }
        chosen = -1; manual.clear(); placed.clear(); by.setSelectedItemIndex(0, dontSendNotification); lastBy = 0;
        message.clear(); rebuild(); repaint();
    }
    void rebuild() { if (loop.source.getNumSamples() > 0) loop.update(tempo.load(), loop.sourceRate); }
    void setBeats(int n)
    {
        n = jlimit(1, 256, n);
        if (n != loop.beats.load()) { loop.beats = n; loop.marks.clear(); loop.changed = true; chosen = -1; manual.clear(); placed.clear(); }
    }
    double step() const   // own grid, in quarter notes
    {
        const double v[] = { 0, 1.0, 0.5, 0.25, 0.125 };
        const int i = jlimit(0, 4, grid.getSelectedItemIndex());
        return i == 0 ? (barLen ? barLen() : 4.0) : v[i];
    }
    void seed(const std::vector<double>& c) { manual.assign(c.begin() + 1, c.end() - 1); }
    void toManual()   // the first hand edit keeps the cuts that are shown
    {
        if (by.getSelectedItemIndex() == 2) return;
        seed(cuts()); by.setSelectedItemIndex(2, dontSendNotification); lastBy = 2;
    }
    std::vector<double> cuts() const { return cutsFor(by.getSelectedItemIndex()); }
    std::vector<double> cutsFor(int mode) const   // slice starts and the end, in quarter notes
    {
        const double total = loop.beats.load();
        std::vector<double> c { 0.0 };
        if (mode == 2) { for (const double q : manual) if (q > c.back() + 0.01 && q < total - 0.01) c.push_back(q); }
        else if (mode == 1)
        {
            if (!loop.marks.empty()) { for (auto& m : loop.marks) if (m.dst / 1000.0 > c.back() + 0.01) c.push_back(m.dst / 1000.0); }
            else for (const int o : findOnsets(loop.ready, loop.builtRate))
                if (const double q = o * total / loop.ready.getNumSamples(); q > c.back() + 0.01) c.push_back(q);
        }
        else for (double q = step(); q < total - 0.01; q += step()) c.push_back(q);
        c.push_back(total);
        return c;
    }
    AudioBuffer<float> piece(const std::vector<double>& c, int i) const
    {
        const int n = loop.ready.getNumSamples();
        const double total = loop.beats.load();
        const int a = jlimit(0, n - 1, (int) (c[(size_t) i] / total * n)), b = jlimit(a + 1, n, (int) (c[(size_t) i + 1] / total * n));
        AudioBuffer<float> out(2, jmax(16, b - a)); out.clear();
        for (int ch = 0; ch < 2; ++ch) out.copyFrom(ch, 0, loop.ready, ch, a, b - a);
        const int fade = jmin(b - a, (int) (0.003 * loop.builtRate));
        if (fade > 0) out.applyGainRamp(b - a - fade, fade, 1.0f, 0.0f);   // no click at the cut
        return out;
    }
    void audition(const AudioBuffer<float>& sound)
    {
        if (sound.getNumSamples() == 0) return;
        auto& s = bank.slot[SampleBank::SLOTS];
        AudioBuffer<float> copy; copy.makeCopyOf(sound);
        {
            const ScopedLock busy(s.build);
            const SpinLock::ScopedLockType l(bank.lock);
            ++s.version; s.fitted.setSize(0, 0); std::swap(s.audio, copy); s.rate = loop.builtRate; s.playing = false; s.loaded = true; s.mode = SampleBank::ONCE;
        }
        s.ed.restore({}); s.velocity = 100; s.command = 1;
    }
    File sliceFolder() const
    {
        return File::getSpecialLocation(File::userDocumentsDirectory).getChildFile("SAHRA ARP/Slices")
                   .getChildFile(File(loop.path).getFileNameWithoutExtension() + " " + String(Time::currentTimeMillis()));
    }
    // a slice is written to disk, so that projects (.sahra) find it again
    bool put(const AudioBuffer<float>& sound, int pad, const File& folder, int number)
    {
        folder.createDirectory();
        const auto f = folder.getChildFile(File(loop.path).getFileNameWithoutExtension() + " " + String(number + 1).paddedLeft('0', 2) + ".wav");
        f.deleteFile();
        {
            auto out = std::make_unique<FileOutputStream>(f);
            if (!out->openedOk()) return false;
            WavAudioFormat wav;
            std::unique_ptr<AudioFormatWriter> w(wav.createWriterFor(out.get(), loop.builtRate, 2, 24, {}, 0));
            if (w == nullptr) return false;
            out.release();   // the writer owns it now
            if (!w->writeFromAudioSampleBuffer(sound, 0, sound.getNumSamples())) return false;
        }
        if (!SampleBank::read(kit.pad[pad], kit.lock, f, 120)) return false;
        kit.pad[pad].ed.restore({});
        return true;
    }
    void distribute()   // from the selected pad upwards, one slice per pad
    {
        rebuild();
        if (!has()) return;
        const auto c = cuts(); const int count = (int) c.size() - 1, first = selectedPad ? selectedPad() : 0;
        const auto folder = sliceFolder(); int done = 0;
        for (int i = 0; i < count && first + i < DrumKit::PADS; ++i) if (put(piece(c, i), first + i, folder, i)) { ++done; placed[i] = { first + i, kit.pad[first + i].path }; }
        message = String(done) + " of " + String(count) + " slices placed, starting at pad " + MidiMessage::getMidiNoteName(DrumKit::FIRST + first, true, true, 3) + ".";
        repaint();
    }
    void assign(int slice, int pad)
    {
        const auto c = cuts();
        if (!isPositiveAndBelow(slice, (int) c.size() - 1)) return;
        const bool ok = put(piece(c, slice), pad, sliceFolder(), slice);
        if (ok) placed[slice] = { pad, kit.pad[pad].path };
        message = ok ? "Slice " + String(slice + 1) + " placed on " + MidiMessage::getMidiNoteName(DrumKit::FIRST + pad, true, true, 3) + "." : String("Could not write the slice.");
        repaint();
    }
    void edit()   // the chosen slice in the pad editor (start, end, pitch, fades, reverse ...)
    {
        const auto c = cuts();
        if (!has() || !isPositiveAndBelow(chosen, (int) c.size() - 1)) { message = "Click a slice first."; repaint(); return; }
        const auto it = placed.find(chosen);
        int pad = it != placed.end() && kit.pad[it->second.first].path == it->second.second ? it->second.first : -1;
        if (pad < 0) { pad = selectedPad ? selectedPad() : 0; assign(chosen, pad); }
        if (editPad && kit.pad[pad].loaded.load()) editPad(pad);
    }
    void timerCallback() override
    {
        if (!isVisible()) return;
        if (mark < 0) rebuild();
        warp.setToggleState(loop.warp.load() != 0, dontSendNotification);
        repaint();
    }
    // ---- drawing and mouse
    Rectangle<int> ruler() const { return { 8, 154, getWidth() - 16, 20 }; }
    Rectangle<int> wave() const { return { 8, 174, getWidth() - 16, jmax(80, jmin(300, getHeight() - 232)) }; }
    float X(double q) const { return (float) (wave().getX() + wave().getWidth() * q / jmax(1, loop.beats.load())); }
    double Q(float x) const { return jlimit(0.0, (double) loop.beats.load(), (x - wave().getX()) * (double) loop.beats.load() / jmax(1, wave().getWidth())); }
    void resized() override
    {
        auto lay = [this](int y, std::initializer_list<Component*> row)
        {
            const int w = (getWidth() - 16) / (int) row.size(); int x = 8;
            for (auto* c : row) { c->setBounds(x + 2, y, w - 4, 28); x += w; }
        };
        lay(30, { &load, &play, &warp, &find, &quantize, &reset });
        lay(62, { &half, &less, &more, &twice, &grid, &by });
        toPads.setBounds(10, 92, 160, 26); editSlice.setBounds(176, 92, 120, 26);
        addCut.setBounds(10, 122, 110, 26); removeCut.setBounds(126, 122, 120, 26); snap.setBounds(252, 122, 130, 26);
    }
    void paint(Graphics& g) override
    {
        g.fillAll(panel);
        g.setColour(text); g.setFont(uiFont(13.0f, true));
        g.drawText(loop.path.isEmpty() ? String("LOOP SLICER - drop a loop here")
                                       : File(loop.path).getFileName() + "    " + String(loop.beats.load()) + " beats  >  " + String(tempo.load(), 1) + " BPM", 8, 6, getWidth() - 16, 20, Justification::centredLeft);
        g.setColour(dim); g.setFont(uiFont(12.0f));
        g.drawText(message.isNotEmpty() ? message : String("Click = hear, drag = to a pad.  Yellow cuts: drag, double-click adds, right-click removes.  Red markers = warp."),
                   304, 92, getWidth() - 312, 26, Justification::centredLeft);
        const auto w = wave();
        g.setColour(bg); g.fillRect(w); g.fillRect(ruler());
        if (!has()) return;
        const double total = loop.beats.load(), bar = barLen ? barLen() : 4.0, beat = beatLen ? beatLen() : 1.0;
        const auto c = cuts();
        if (isPositiveAndBelow(chosen, (int) c.size() - 1))
        {
            g.setColour(noteCol.withAlpha(0.22f));
            g.fillRect(X(c[(size_t) chosen]), (float) w.getY(), X(c[(size_t) chosen + 1]) - X(c[(size_t) chosen]), (float) w.getHeight());
        }
        drawWave(g, loop.ready, w, false);
        auto line = [&](double q, Colour colour, float width, float top, float bottom)
        { g.setColour(colour); g.fillRect(X(q) - width * 0.5f, top, width, bottom - top); };
        const float top = (float) w.getY(), bottom = (float) w.getBottom();
        if (X(step()) - X(0) >= 4) for (double q = 0; q <= total + 1.0e-6; q += step()) line(q, K(0xff2fd9e8).withAlpha(0.55f), 1.0f, top, bottom);   // own grid
        if (mainLines)   // program QUANTIZE: orange, lower edge and faint through
            for (const double q : mainLines(total)) { line(q, K(0xffff9a2e).withAlpha(0.3f), 1.0f, top, bottom); line(q, K(0xffff9a2e), 2.0f, bottom - 14, bottom); }
        for (double q = 0; q <= total + 1.0e-6; q += bar) line(q, Colours::white.withAlpha(0.8f), 1.5f, top, bottom);
        int bars = 0;
        for (double start = 0; start < total - 1.0e-6; start += bar, ++bars)   // bar and beat numbers
            for (int b = 0; b * beat < bar - 1.0e-6 && start + b * beat < total - 1.0e-6; ++b)
            {
                const double q = start + b * beat;
                g.setColour(b == 0 ? Colours::white : dim); g.setFont(uiFont(b == 0 ? 12.0f : 10.0f, b == 0));
                if (b == 0 || X(q + beat) - X(q) >= 24)
                    g.drawText(b == 0 ? String(bars + 1) : String(bars + 1) + "." + String(b + 1), (int) X(q) + 3, ruler().getY(), 40, 20, Justification::centredLeft);
                g.fillRect(X(q), (float) ruler().getBottom() - 5, 1.0f, 5.0f);
            }
        for (size_t i = 1; i + 1 < c.size(); ++i)   // cuts, with a handle at the foot
        {
            line(c[i], Colours::yellow.withAlpha(0.85f), 1.5f, top + 12, bottom);
            Path foot; const float x = X(c[i]); foot.addTriangle(x - 5, bottom, x + 5, bottom, x, bottom - 9); g.setColour(Colours::yellow); g.fillPath(foot);
        }
        for (auto& m : loop.marks)
        {
            line(m.dst / 1000.0, K(0xffff4f5e), 1.5f, top, bottom);
            g.setColour(K(0xffff4f5e)); Path head; const float x = X(m.dst / 1000.0); head.addTriangle(x - 6, top, x + 6, top, x, top + 10); g.fillPath(head);
        }
        const float ly = bottom + 8;
        const std::pair<const char*, Colour> key[] = { { "slicer grid", K(0xff2fd9e8) }, { "program quantize", K(0xffff9a2e) }, { "bar", Colours::white }, { "cut", Colours::yellow }, { "warp marker", K(0xffff4f5e) } };
        for (int i = 0; i < 5; ++i)
        {
            g.setColour(key[i].second); g.fillRect(12.0f + i * 130, ly + 4, 12.0f, 8.0f);
            g.setColour(text); g.setFont(uiFont(11.0f)); g.drawText(key[i].first, 30 + i * 130, (int) ly, 105, 16, Justification::centredLeft);
        }
    }
    int markAt(float x) const
    {
        for (int i = 0; i < (int) loop.marks.size(); ++i) if (std::abs(X(loop.marks[(size_t) i].dst / 1000.0) - x) < 6) return i;
        return -1;
    }
    int cutAt(float x) const
    {
        const auto c = cuts();
        int best = -1; float reach = 6.0f;
        for (int i = 1; i + 1 < (int) c.size(); ++i)
            if (const float d = std::abs(X(c[(size_t) i]) - x); d < reach) { reach = d; best = i - 1; }
        return best;
    }
    double snapped(float x, const ModifierKeys& mods) const { const double q = Q(x); return isFree(mods) ? q : std::round(q / step()) * step(); }
    bool isFree(const ModifierKeys& mods) const { return mods.isShiftDown() || !snap.getToggleState(); }
    int insertCut(float x, const ModifierKeys& mods)   // index of the new cut, -1 if there is no room
    {
        const auto c = cuts();
        auto taken = [&c](double q) { for (const double v : c) if (std::abs(v - q) < 0.012) return true; return false; };
        double q = snapped(x, mods);
        if (taken(q)) q = Q(x);   // that grid line is cut already: use the exact spot
        if (taken(q)) return -1;
        toManual();
        const auto at = manual.insert(std::lower_bound(manual.begin(), manual.end(), q), q);
        chosen = -1; placed.clear();
        return (int) (at - manual.begin());
    }
    void eraseCut(int i)
    {
        toManual();
        if (isPositiveAndBelow(i, (int) manual.size())) manual.erase(manual.begin() + i);
        chosen = -1; placed.clear();
    }
    bool top(const MouseEvent& e) const { return e.y < wave().getY() + 24; }   // the strip of the warp markers
    void mouseDown(const MouseEvent& e) override
    {
        mark = -1; cut = -1; carrying = false;
        if (!has() || !wave().contains(e.getPosition())) return;
        const int hit = markAt(e.position.x), line = cutAt(e.position.x);
        if (e.mods.isPopupMenu())
        {
            if (hit >= 0 && top(e)) { loop.marks.erase(loop.marks.begin() + hit); loop.changed = true; }
            else if (line >= 0) eraseCut(line);
            repaint(); return;
        }
        if (hit >= 0 && top(e)) { mark = hit; return; }
        if (removeCut.getToggleState() && line >= 0) { eraseCut(line); repaint(); return; }
        if (addCut.getToggleState())   // click adds; an existing line can still be dragged
        {
            if (e.getNumberOfClicks() > 1) return;
            cut = line >= 0 ? line : insertCut(e.position.x, e.mods);
            grab = line >= 0 ? cuts()[(size_t) line + 1] - Q(e.position.x) : 0.0;
            repaint(); return;
        }
        if (line >= 0 && !top(e)) { cut = line; grab = cuts()[(size_t) line + 1] - Q(e.position.x); return; }
        const auto c = cuts(); const double q = Q(e.position.x);
        for (int i = 0; i + 1 < (int) c.size(); ++i) if (q >= c[(size_t) i] && q < c[(size_t) i + 1]) chosen = i;
        if (chosen >= 0) { carrying = true; audition(piece(c, chosen)); }
        repaint();
    }
    void mouseDoubleClick(const MouseEvent& e) override   // add a marker where the waveform is now
    {
        if (!has() || !wave().contains(e.getPosition())) return;
        if (!top(e))   // a new cut
        {
            if (addCut.getToggleState() || removeCut.getToggleState() || cutAt(e.position.x) >= 0) return;
            insertCut(e.position.x, e.mods); repaint(); return;
        }
        if (markAt(e.position.x) >= 0) return;
        const double q = Q(e.position.x), total = loop.beats.load();
        double q0 = 0, s0 = 0, q1 = total, s1 = 1.0e6; size_t at = 0;
        for (; at < loop.marks.size(); ++at)
        {
            const auto& m = loop.marks[at];
            if (m.dst / 1000.0 > q) { q1 = m.dst / 1000.0; s1 = m.src; break; }
            q0 = m.dst / 1000.0; s0 = m.src;
        }
        const double src = s0 + (s1 - s0) * (q - q0) / jmax(1.0e-6, q1 - q0);
        loop.marks.insert(loop.marks.begin() + (ptrdiff_t) at, { (int) std::llround(src), (int) std::llround(q * 1000) });
        loop.warp = 1; loop.changed = true;
    }
    void mouseDrag(const MouseEvent& e) override
    {
        if (cut >= 0)
        {
            if (e.getDistanceFromDragStart() < 2) return;
            toManual();
            if (!isPositiveAndBelow(cut, (int) manual.size())) return;
            const double lo = cut > 0 ? manual[(size_t) cut - 1] + 0.012 : 0.012, hi = cut + 1 < (int) manual.size() ? manual[(size_t) cut + 1] - 0.012 : loop.beats.load() - 0.012;
            manual[(size_t) cut] = jlimit(lo, jmax(lo, hi), isFree(e.mods) ? Q(e.position.x) + grab : snapped(e.position.x, e.mods)); chosen = -1; placed.clear(); repaint();
        }
        else if (mark >= 0) { double q = Q(e.position.x); if (!isFree(e.mods)) q = std::round(q / step()) * step(); loop.moveMark(mark, q); loop.warp = 1; repaint(); }
        else if (carrying && e.getDistanceFromDragStart() > 6) setMouseCursor(MouseCursor::DraggingHandCursor);
    }
    void mouseUp(const MouseEvent& e) override
    {
        if (carrying && e.getDistanceFromDragStart() > 6 && page && dropOnPad)
            dropOnPad(page()->getLocalPoint(this, e.getPosition()), chosen);
        mark = -1; cut = -1; carrying = false; setMouseCursor(MouseCursor::NormalCursor);
    }
};

