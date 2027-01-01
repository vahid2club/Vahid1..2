// - / value / + in the header; a click on the value goes back to 0
struct TransposeBox : Component, Timer
{
    Arp& a;
    TextButton down { "-" }, value, up { "+" };
    TransposeBox(Arp& p) : a(p)
    {
        for (auto* b : { &down, &value, &up }) addAndMakeVisible(*b);
        down.onClick = [this] { set(a.transpose.load() - 1); };
        up.onClick = [this] { set(a.transpose.load() + 1); };
        value.onClick = [this] { set(0); };
        startTimerHz(10); timerCallback();
    }
    void set(int t) { a.transpose = jlimit(-12, 12, t); timerCallback(); }
    void timerCallback() override
    {
        const int t = a.transpose.load();
        value.setButtonText("TR " + String(t > 0 ? "+" : "") + String(t));
        value.setToggleState(t != 0, dontSendNotification);
    }
    void resized() override
    {
        auto r = getLocalBounds();
        down.setBounds(r.removeFromLeft(30)); up.setBounds(r.removeFromRight(30));
        value.setBounds(r.reduced(3, 0));
    }
};

struct TransportBar : Component, Timer
{
    Arp& a;
    Slider bpm, click;
    TextButton tap { "TAP" }, metro { "METRO" }, count { "COUNT" }, rec { "REC" }, panic { "PANIC" }, devices { "AUDIO / MIDI" };
    double lastTap = 0;
    StringArray seenInputs;
    TransportBar(Arp& p) : a(p)
    {
        for (Component* c : std::initializer_list<Component*> { &bpm, &tap, &metro, &click, &count, &rec }) addAndMakeVisible(c);
        bpm.setSliderStyle(Slider::LinearBar); bpm.setRange(40, 250, 0.1); bpm.setTextValueSuffix(" BPM");
        bpm.setValue(a.userBpm.load(), dontSendNotification);
        bpm.onValueChange = [this] { a.userBpm = bpm.getValue(); };
        click.setSliderStyle(Slider::LinearHorizontal); click.setTextBoxStyle(Slider::NoTextBox, false, 0, 0); click.setRange(0, 100, 1);
        click.onValueChange = [this] { a.metronome.volume = (int) click.getValue(); };
        tap.onClick = [this]
        {
            const double now = Time::getMillisecondCounterHiRes(), gap = now - lastTap;
            lastTap = now;
            if (gap > 240 && gap < 1500) bpm.setValue(60000.0 / gap);
        };
        metro.onClick = [this] { a.metronome.on = !a.metronome.on.load(); };
        count.onClick = [this] { a.metronome.countIn = !a.metronome.countIn.load(); };
        rec.onClick = [this]
        {
            if (a.recorder.active.load()) { a.recorder.stop(); File(a.recorder.file).revealToUser(); }
            else a.recorder.start(a.currentRate());
        };
        panic.onClick = [this] { a.perform(Arp::T_STOP); a.panicRequest = true; };
        devices.setVisible(false);
       #if JucePlugin_Build_Standalone
        if (a.wrapperType == AudioProcessor::wrapperType_Standalone)
        {
            devices.onClick = [] { if (auto* h = StandalonePluginHolder::getInstance()) h->showAudioSettingsDialog(); };
            devices.setVisible(true);
        }
       #endif
        startTimerHz(10); timerCallback();
    }
    void timerCallback() override
    {
        const bool host = a.hostTempo.load();   // inside a DAW the DAW sets the tempo
        bpm.setEnabled(!host); tap.setEnabled(!host);
        if (!bpm.isMouseButtonDown()) bpm.setValue(host ? a.bpmNow.load() : a.userBpm.load(), dontSendNotification);
        if (!click.isMouseButtonDown()) click.setValue(a.metronome.volume.load(), dontSendNotification);
        metro.setToggleState(a.metronome.on.load(), dontSendNotification);
        count.setToggleState(a.metronome.countIn.load(), dontSendNotification);
        rec.setToggleState(a.recorder.active.load(), dontSendNotification);
        rec.setButtonText(a.recorder.active.load() ? "STOP" : "REC");
       #if JucePlugin_Build_Standalone
        // switch on every newly connected MIDI keyboard; later choices made in the settings are kept
        if (a.wrapperType == AudioProcessor::wrapperType_Standalone)
            if (auto* h = StandalonePluginHolder::getInstance())
                for (auto& d : MidiInput::getAvailableDevices())
                    if (!seenInputs.contains(d.identifier))
                    {
                        seenInputs.add(d.identifier);
                        h->deviceManager.setMidiInputDeviceEnabled(d.identifier, true);
                    }
       #endif
    }
    void resized() override
    {
        const float k = getWidth() / 334.0f;
        auto r = getLocalBounds();
        Component* parts[] = { &bpm, &tap, &metro, &click, &count, &rec };
        const int w[] = { 80, 34, 52, 58, 50, 39 };
        for (int i = 0; i < 6; ++i) { parts[i]->setBounds(r.removeFromLeft((int) (w[i] * k))); r.removeFromLeft((int) (3 * k)); }
    }
};
