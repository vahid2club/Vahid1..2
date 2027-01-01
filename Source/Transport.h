// Standalone essentials: tempo, tap, metronome, count-in, recording, panic, audio/MIDI settings
struct Recorder   // writes the master output to a WAV file on a background thread
{
    TimeSliceThread thread { "recorder" };
    std::unique_ptr<AudioFormatWriter::ThreadedWriter> writer;
    SpinLock lock;
    File file;
    std::atomic<bool> active { false };
    ~Recorder() { stop(); }
    bool start(double rate)
    {
        stop();
        auto folder = File::getSpecialLocation(File::userDocumentsDirectory).getChildFile("SAHRA ARP/Recordings");
        folder.createDirectory();
        file = folder.getNonexistentChildFile("VAHID " + Time::getCurrentTime().formatted("%Y-%m-%d %H-%M-%S"), ".wav");
        auto stream = std::make_unique<FileOutputStream>(file);
        if (!stream->openedOk()) return false;
        WavAudioFormat wav;
        auto* w = wav.createWriterFor(stream.get(), rate, 2, 24, {}, 0);
        if (w == nullptr) return false;
        stream.release();
        thread.startThread();
        auto next = std::make_unique<AudioFormatWriter::ThreadedWriter>(w, thread, 1 << 17);
        const SpinLock::ScopedLockType l(lock);
        writer = std::move(next); active = true;
        return true;
    }
    void stop()
    {
        std::unique_ptr<AudioFormatWriter::ThreadedWriter> old;
        { const SpinLock::ScopedLockType l(lock); old = std::move(writer); active = false; }
        old.reset();   // flushes to disk
        thread.stopThread(2000);
    }
    void write(const AudioBuffer<float>& b)
    {
        const SpinLock::ScopedTryLockType l(lock);
        if (l.isLocked() && writer != nullptr && b.getNumChannels() >= 2) writer->write(b.getArrayOfReadPointers(), b.getNumSamples());
    }
};

// tempo for hosted instruments when there is no DAW
struct InternalClock : AudioPlayHead
{
    double bpm = 120.0, ppq = 0.0;
    int num = 4, den = 4;
    bool playing = false;
    Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setBpm(bpm); p.setPpqPosition(ppq); p.setIsPlaying(playing); p.setTimeSignature(TimeSignature { num, den });
        return p;
    }
};

struct Metronome
{
    std::atomic<bool> on { false }, countIn { false }, counting { false };
    std::atomic<int> volume { 70 };
    double countPos = 0, t = 1.0, freq = 1000.0;   // audio thread
    long long last = -1;
    // pos is in quarter notes; adds one click per beat
    void render(AudioBuffer<float>& out, double pos, double step, double beat, int beats, double rate)
    {
        const bool active = on.load() || counting.load();
        for (int i = 0; i < out.getNumSamples(); ++i)
        {
            const long long index = (long long) std::floor((pos + i * step) / beat + 1.0e-6);
            if (index != last) { last = index; if (active) { t = 0; freq = ((index % beats) + beats) % beats == 0 ? 1760.0 : 1100.0; } }
            if (t < 0.08)
            {
                const float s = (float) (std::sin(MathConstants<double>::twoPi * freq * t) * std::exp(-t * 70.0)) * volume.load() / 140.0f;
                for (int c = 0; c < out.getNumChannels(); ++c) out.addSample(c, i, s);
                t += 1.0 / rate;
            }
        }
    }
};
