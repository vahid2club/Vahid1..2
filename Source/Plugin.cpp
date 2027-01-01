#include <juce_audio_utils/juce_audio_utils.h>
#include "BinaryData.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <vector>
using namespace juce;

static const StringArray speeds { "1/1D","1/1","1/2D","1/1T","1/2","1/4D","1/2T","1/4","1/8D","1/4T","1/8","1/16D","1/8T","1/16","1/32D","1/16T","1/32","1/32T","1/64" };
static const double speedLen[] = { 6, 4, 3, 8.0/3, 2, 1.5, 4.0/3, 1, .75, 2.0/3, .5, .375, 1.0/3, .25, .1875, 1.0/6, .125, 1.0/12, .0625 };
static const StringArray filters { "Off","First","Last","Lowest","Highest","Fixed C3" };
static const StringArray meters { "2/4","3/4","4/4","5/8","6/8","7/8" };
static const int meterNum[] = { 2,3,4,5,6,7 }, meterDen[] = { 4,4,4,8,8,8 };
static const StringArray modes { "Up","Down","Up/Down","Random","Order","Chord" };
static const StringArray starts { "Next Beat","Next 1/4","Next 1/2","Next Bar" }, sections { "ARP","GUITAR","DRUM","CHORD","BASS","LOOP","LEAD","LOOP MACHINE","PIANO ROLL" };
static const StringArray roots { "C","C#","D","D#","E","F","F#","G","G#","A","A#","B" }, quals { "","m","7","maj7","m7","sus4" };
// chord id = root * 6 + quality, found from a set of pitch classes
static int detectChord(int pcs, int bass)
{
    static const int sets[] = { 0x91, 0x89, 0x491, 0x891, 0x489, 0xA1 };
    for (int i = 0; i < 12; ++i)
    {
        const int root = (bass + i) % 12, rel = ((pcs >> root) | (pcs << (12 - root))) & 0xFFF;
        for (int q = 0; q < 6; ++q) if (rel == sets[q]) return root * 6 + q;
    }
    return bass * 6 + ((pcs >> ((bass + 3) % 12)) & 1);
}
// real fingerings (strings 6..1); position 1-3 = from the lowest fret upwards
static void voiceChord(int id, int position, int* out)
{
    static const int E[6][6] = {{0,2,2,1,0,0},{0,2,2,0,0,0},{0,2,0,1,0,0},{0,2,1,1,0,0},{0,2,0,0,0,0},{0,2,2,2,0,0}};
    static const int A[6][6] = {{-1,0,2,2,2,0},{-1,0,2,2,1,0},{-1,0,2,0,2,0},{-1,0,2,1,2,0},{-1,0,2,0,1,0},{-1,0,2,2,3,0}};
    static const int D[6][6] = {{-1,-1,0,2,3,2},{-1,-1,0,2,3,1},{-1,-1,0,2,1,2},{-1,-1,0,2,2,2},{-1,-1,0,2,1,1},{-1,-1,0,2,3,3}};
    static const int openC[] = {-1,3,2,0,1,0}, openG[] = {3,2,0,0,0,3}, tune[] = {40,45,50,55,59,64};
    const int root = id / 6, q = id % 6;
    struct Shape { int fret; const int* f; };
    std::vector<Shape> v { {(root + 8) % 12, E[q]}, {(root + 3) % 12, A[q]}, {(root + 10) % 12, D[q]} };
    std::sort(v.begin(), v.end(), [](const Shape& a, const Shape& b) { return a.fret < b.fret; });
    if (q == 0 && root == 0) v.insert(v.begin(), {0, openC});
    if (q == 0 && root == 7) v.insert(v.begin(), {0, openG});
    const auto sh = v[(size_t) jlimit(0, 2, position - 1)];
    for (int k = 0; k < 6; ++k) out[k] = sh.f[k] < 0 ? -1 : tune[k] + sh.f[k] + sh.fret;
}
// smooth voicing: pick the bass (root / 3rd / 5th) nearest to the anchor C, so chords stay in one register
static int bassTone(int id, int sel, int anchor, int& pitch)
{
    static const int iv[6][3] = {{0,4,7},{0,3,7},{0,4,7},{0,4,7},{0,3,7},{0,5,7}}, weight[3] = { -2, 2, 0 };
    int best = 0, cost = 1000;
    for (int k = 0; k < 3; ++k)
    {
        const int p = anchor + (id / 6 + iv[id % 6][k] + 5) % 12 - 5, c = std::abs(p - anchor) + weight[k];
        if (sel == k + 1 || (sel == 0 && c < cost)) { best = k; cost = c; pitch = p; }
    }
    return best;
}
static void voiceGuitar(int id, int sel, int position, int anchor, int* out)
{
    static const int sets[] = { 0x91, 0x89, 0x491, 0x891, 0x489, 0xA1 };
    int bass = anchor;
    if (bassTone(id, sel, anchor, bass) == 0)   // root position: real guitar fingering
    {
        voiceChord(id, position, out);
        int lowest = 127;
        for (int k = 0; k < 6; ++k) if (out[k] >= 0) lowest = jmin(lowest, out[k]);
        for (int k = 0; k < 6; ++k) if (out[k] >= 0) out[k] = jlimit(0, 127, out[k] + bass - lowest);
        return;
    }
    out[0] = bass;
    for (int k = 1; k < 6; ++k)   // inversion: stack chord tones above the bass
    {
        int n = out[k - 1] + 3;
        while (!(sets[id % 6] & (1 << ((n - id / 6 + 120) % 12)))) ++n;
        out[k] = n;
    }
}
constexpr int BARS = 16, KEY1 = 36;   // KEY1 = C1 in Cubase: keys C1..D#2 play chord slots 1..16
constexpr int ROWS = 24, STEPS = 64, DRUMS = 64;
constexpr int BL = 4, BSTEPS = BL * STEPS;   // bass voices, so notes can overlap   // DRUMS = maximum drum rows

// drum lanes: Velocity, Repeats, Probability, Offset (late, % of step), Gate
static const int laneLo[] = { 1, 1, 0, 0, 5 }, laneHi[] = { 127, 4, 100, 50, 100 }, laneDef[] = { 100, 1, 100, 0, 100 };

#include "Stretch.h"
#include "Rack.h"
#include "Sampler.h"
#include "Band.h"
#include "Mix.h"
#include "Samples.h"
#include "Transport.h"
#if JucePlugin_Build_Standalone
 #include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>
#endif

struct InstWindow : DocumentWindow
{
    InstWindow(const String& name, AudioProcessorEditor* ed)
        : DocumentWindow(name, Colours::black, DocumentWindow::closeButton)
    {
        setUsingNativeTitleBar(true); setContentOwned(ed, true); setResizable(ed->isResizable(), false);
        setAlwaysOnTop(true); centreWithSize(getWidth(), getHeight()); setVisible(true);
    }
    void closeButtonPressed() override { setVisible(false); }
};

// runs the hosted instruments on several cores; the audio thread helps and waits
struct RenderPool
{
    std::function<void(int)> job;
    std::atomic<uint64> ticket { 0 };   // high word: job count, low word: next job
    std::atomic<int> done { 0 };
    struct Worker : Thread
    {
        RenderPool& p;
        Worker(RenderPool& o) : Thread("vst"), p(o) { startThread(Priority::highest); }
        ~Worker() override { stopThread(2000); }
        void run() override { while (!threadShouldExit()) { wait(-1); ScopedNoDenormals nd; p.work(); } }
    };
    OwnedArray<Worker> workers;
    RenderPool() { for (int i = jlimit(0, 6, SystemStats::getNumPhysicalCpus() - 1); --i >= 0;) workers.add(new Worker(*this)); }
    void work()
    {
        for (;;)
        {
            const uint64 t = ticket.fetch_add(1);
            const int i = (int) (uint32) t;
            if (i >= (int) (t >> 32)) return;
            job(i); ++done;
        }
    }
    void run(int n)
    {
        done = 0; ticket = (uint64) n << 32;
        for (int i = 0; i < jmin(n - 1, workers.size()); ++i) workers[i]->notify();
        work();
        while (done.load() < n) Thread::yield();
    }
};

struct RiffNote { double at, len; int lane, pitch, vel, kind, legato; bool mute, sel; int bend[5] {}, vib = 0, rate = 55; };   // bend and vib in cents, rate in Hz/10
struct RiffAuto { double at; int type, value; };   // type: 0 bend, 1 mod, 3 hold, 4 volume
static const int riffOpen[6] = { 64, 59, 55, 50, 45, 40 };
static const StringArray riffArts { "Sustain(C0)", "Pop(C0)", "Natural Harmonic(C#0)", "Palm Mute(D0)", "Slide In(D#0)" };
static const StringArray riffStrums { "Scratch 1(F5)", "Slap(F#5)", "Muting(G5)", "Strum Mute(G#5)", "Downstroke 1(A5)", "Upstroke 1(A#5)", "Downstroke 2(B5)", "Upstroke 2(C6)", "Hit Top (Open)(C#6)", "Hit Top (Mute)(C#6)", "Hit Rim(C#6)" };
static const char* riffStrumShort[] = { "SC1", "SLP", "MUT", "SMT", "DN1", "UP1", "DN2", "UP2", "HTO", "HTM", "RIM" };

class Arp : public AudioProcessor, private Timer
{
public:
    // mixer: one strip per part
    std::atomic<bool> pMute[PARTS], pSolo[PARTS], pSynth[PARTS];
    std::atomic<int> pVol[PARTS], chordMode { 0 }, bass[BSTEPS], btie[BSTEPS], bart[BSTEPS], bslide[BSTEPS], bvel[BSTEPS], bpan[BSTEPS], boff[BSTEPS], btrim[BSTEPS];   // index = voice * STEPS + step; off / trim = thousandths of a step
    int emitArt = 0, emitSlide = 0, emitPan = 64, lastBass = -1, lastBassPan = 64;
    double emitFrom = 0;
    std::atomic<bool> bassFollow { true };
    std::atomic<int> shownChord { 0 };
    std::atomic<double> bpmNow { 120.0 };
    DrumKit kit;
    static constexpr int PAGES = 8, CLOOPS = 24;   // loop pages are layers that sound together
    LoopTrack loops[PAGES][10];   // one per page and scene
    SpinLock loopGuard;
    int playingLoop[PAGES] { -1, -1, -1, -1, -1, -1, -1, -1 };   // audio thread; index for loopAt()
    std::atomic<int> loopPage { 0 }, clPage { 0 };   // the page shown / edited
    double loopAnchor = 0;
    std::vector<RollNote> rollNotes[10];   // one piano roll per scene
    std::vector<RiffNote> riff[10]; std::vector<RiffAuto> riffAuto[10]; std::atomic<int> riffChord[10][32] {}, riffBars { 4 };
    SpinLock riffLock; std::atomic<bool> riffPlay { false }, riffFollow { true }; std::atomic<int> riffHome { 0 };   /* home: last edited scene, used when the current one is empty */ std::atomic<int> riffHum[4] {}, riffRange { 2 }; bool riffBent = false; /* humanize: timing ms, velocity, strum ms, length % */ std::atomic<double> riffAt { -1.0 }, riffCue { 0.0 }; std::atomic<bool> riffSeek { false }; double riffShift = 0, riffRel = 0; /* play cursor (quarters) */ long long riffLast = -1; int riffKs = 24; bool riffDirty = false;
    SpinLock rollLock;
    std::atomic<int> rollBars { 4 };
    std::atomic<bool> rollFollow { false };
    std::atomic<double> rollAt { -1.0 };
    long long rollTick = -1;   // audio thread
    double barQuarters() const { return meterNum[get("meter")] * 4.0 / meterDen[get("meter")]; }
    std::atomic<bool> clSync { true };
    LoopTrack chordLoops[PAGES][CLOOPS];
    std::atomic<int> clChord[PAGES][CLOOPS] {}, clBass[PAGES][CLOOPS] {}, clSel { 0 }, shownLoop[PAGES] {};
    // a pad clicked in the loop machine is heard on its own until it is clicked again
    std::atomic<int> previewLoop { -1 };
    std::atomic<float> previewAt { 0 };
    int previewWas = -1, previewPos = 0;   // audio thread   // clBass: note + 1 of a slash chord, 0 = any   // chord id + 1, 0 = none
    LoopTrack& curLoop() { return get("section") == P_CL ? chordLoops[clPage.load()][clSel.load()] : loops[loopPage.load()][scene.load()]; }
    static int machineIndex(int page, int k) { return PAGES * 10 + page * CLOOPS + k; }
    LoopTrack& chordAt(int i) { return chordLoops[i / CLOOPS][i % CLOOPS]; }   // i = page * CLOOPS + pad
    LoopTrack& loopAt(int i) { return i < PAGES * 10 ? loops[i / 10][i % 10] : chordAt(i - PAGES * 10); }
    // length / octave / gate: one set per section (and per scene); the knobs hold the shown section's
    std::atomic<int> secLen[PARTS + 1], secOct[PARTS + 1], secGate[PARTS + 1], knobSec { -1 }, trigPart { -1 };
    int lenOf(int p) const { return p == knobSec.load() ? get("length") : secLen[p].load(); }
    int octOf(int p) const { return p == knobSec.load() ? get("baseoct") : secOct[p].load(); }
    int gateOf(int p) const { return p == knobSec.load() ? get("gate") : secGate[p].load(); }
    int maxLen() const { return jmax(lenOf(0), lenOf(1), lenOf(2), lenOf(4)); }
    void storeKnobs() { if (const int k = knobSec.load(); k >= 0) { secLen[k] = get("length"); secOct[k] = get("baseoct"); secGate[k] = get("gate"); } }
    void setKnob(const char* id, int v) { auto* p = params.getParameter(id); p->setValueNotifyingHost(p->convertTo0to1((float) v)); }
    void syncKnobs()
    {
        const ScopedLock l(patLock);
        const int s = jlimit(0, (int) PARTS, get("section"));
        if (s == knobSec.load()) return;
        storeKnobs(); knobSec = -1;
        setKnob("length", secLen[s]); setKnob("baseoct", secOct[s]); setKnob("gate", secGate[s]);
        knobSec = s;
    }
    Synth synth;
    MixDesk desk;
    Metronome metronome;
    Recorder recorder;
    InternalClock clock;
    std::atomic<double> userBpm { 120.0 };
    std::atomic<bool> hostTempo { false }, panicRequest { false };
    double currentRate() const { return sampleRate; }
    std::atomic<bool> splitOn { true }, splitLearn { false }, soloLit[128] {};
    std::atomic<int>& transpose { synth.key };   // semitones for every pitched section; drums and audio loops stay
    std::atomic<int> splitNote { 60 };
    uint8 soloHeld[128] {};            // 1 = built-in sound, 2 = instrument / MIDI
    bool soloSustain[128] {}, pedal = false;
    void soloRelease(MidiBuffer& out, int n, int i)
    {
        if (soloHeld[n] == 1) synth.off(P_SOLO, soloPitch[n]);
        else if (soloHeld[n] == 2) send(out, leadHost(soloSlot[n]), MidiMessage::noteOff(partChannel[P_SOLO], soloPitch[n]), i);
        soloHeld[n] = 0; soloSustain[n] = false; soloLit[n] = false;
    }
    // while the sampler page is open the keyboard plays the part being edited
    std::atomic<int>& testPart { synth.testPart };
    std::atomic<int> testArt { 0 };
    int testHeld[128] {};   // part + 1 of a held test note
    bool playTest(const MidiMessage& m)
    {
        const int n = m.getNoteNumber(), part = testPart.load();
        if (m.isNoteOn())
        {
            if (part < 0) return false;
            if (testHeld[n] != 0) synth.off(testHeld[n] - 1, n);
            synth.on(part, n, m.getVelocity(), false, testArt.load()); testHeld[n] = part + 1;
            return true;
        }
        if (!m.isNoteOff() || testHeld[n] == 0) return false;
        synth.off(testHeld[n] - 1, n); testHeld[n] = 0;
        return true;
    }
    // keys at or above the split play the lead; the rest drives the accompaniment
    bool playSolo(MidiBuffer& out, const MidiMessage& m, int i)
    {
        if (m.isNoteOn())
        {
            const int n = m.getNoteNumber();
            if (splitLearn.load()) { splitNote = n; splitOn = true; splitLearn = false; return true; }
            if (!splitOn.load() || n < splitNote.load()) return false;
            if (soloHeld[n] != 0) soloRelease(out, n, i);
            if (!audible(P_SOLO)) return true;
            const int slot = leadSlot.load(), h = leadHost(slot);   // a held note stays on the sound it started with
            soloLit[n] = true; soloSlot[n] = (uint8) slot;
            int pitch = n + 12 * leadOct[slot].load() + transpose.load();
            while (pitch > 127) pitch -= 12;
            while (pitch < 0) pitch += 12;
            soloPitch[n] = (uint8) pitch;
            if (!hasInst[h] && pSynth[P_SOLO].load())
            {
                synth.on(P_SOLO, pitch, jmin(127, m.getVelocity() * leadVol[slot].load() / 80), false, leadSound[slot].load());
                soloHeld[n] = 1;
            }
            else
            {
                const int v = hasInst[h] ? m.getVelocity() : jlimit(1, 127, m.getVelocity() * pVol[P_SOLO].load() * leadVol[slot].load() / 6400);
                send(out, h, MidiMessage::noteOn(partChannel[P_SOLO], pitch, (uint8) v), i); soloHeld[n] = 2;
            }
            return true;
        }
        if (m.isNoteOff())
        {
            const int n = m.getNoteNumber();
            if (soloHeld[n] == 0) return splitOn.load() && n >= splitNote.load();
            if (pedal) soloSustain[n] = true; else soloRelease(out, n, i);
            return true;
        }
        if (splitOn.load() && (m.isPitchWheel() || m.isControllerOfType(1) || m.isControllerOfType(64)))
        {   // expression belongs to the lead hand
            if (m.isPitchWheel()) synth.bend = (m.getPitchWheelValue() - 8192) / 8192.0 * 2.0;
            if (m.isControllerOfType(64))
            {
                pedal = m.getControllerValue() >= 64;
                if (!pedal) for (int n = 0; n < 128; ++n) if (soloSustain[n]) soloRelease(out, n, i);
            }
            auto copy = m; copy.setChannel(partChannel[P_SOLO]);
            out.addEvent(copy, i);
            for (int slot = 0; slot < LEADS; ++slot) partMidi[leadHost(slot)].addEvent(copy, i);
            return true;
        }
        return false;
    }
    SampleBank samples;
    int sampleScene = -1;
    static int sampleSlot(int sc) { return sc == 0 ? 0 : sc >= 5 ? sc - 4 : -1; }   // scene -> sample slot
    void followScene(bool active)   // start a scene's sample when it becomes the one playing
    {
        const int now = active ? scene.load() : -1;
        if (now == sampleScene) return;
        if (const int old = sampleSlot(sampleScene); old >= 0 && samples.slot[old].mode == SampleBank::LOOP) samples.slot[old].command = 2;
        if (const int fresh = sampleSlot(now); fresh >= 0) samples.slot[fresh].command = 1;
        sampleScene = now;
    }
    void stopSamples() { for (auto& x : samples.slot) x.command = 2; }
    float loopGain[PAGES] {};
    double loopBegan[PAGES] {};
    double songFrom = -1;   // where the song started, for pads that join at the song position (-1 = take it again)
    bool loopSounded[PAGES] {};
    int loopScene[PAGES] {};
    ~Arp() override { stopTimer(); }
    void timerCallback() override
    {
        syncKnobs();
        const int tr = transpose.load();
        for (auto& m : synth.smp)   // sampler files that are fitted to the tempo
        {
            m.tempo = bpmNow.load();
            if (m.set != nullptr) for (auto& z : m.set->zones) SampleBank::refit(z->s, m.lock, bpmNow.load());
        }
        for (auto& page : chordLoops) for (auto& l : page)
        {
            if (l.shift.exchange(tr) != tr) l.changed = true;
            l.update(bpmNow.load(), sampleRate);
        }
        for (auto& page : loops) for (auto& l : page) l.update(bpmNow.load(), sampleRate);
        samples.refitAll(bpmNow.load()); kit.refitAll(bpmNow.load());
        if (mapDirty.exchange(false)) saveMap();
    }
    bool audible(int part) const
    {
        bool solo = false;
        for (auto& x : pSolo) solo = solo || x.load();
        return !pMute[part].load() && (!solo || pSolo[part].load());
    }
    AudioProcessorValueTreeState params;
    std::atomic<uint64> aon[STEPS], atie[STEPS], amute[STEPS];   // bit r = offset r - 24
    std::atomic<int> mask[STEPS], vel[STEPS], tie[STEPS], gtr[STEPS], barChord[BARS], pan[STEPS], slide[STEPS], arep[STEPS], sceneBars[10] {}, mixMap[PARTS], mixLearn { -1 };
    std::atomic<bool> mapMode { false };
    std::atomic<uint64> previewRows { 0 };
    // notes held on the keyboard, and the latest output, for the live page
    std::atomic<uint8> keysDown[128] {};
    std::atomic<uint32> keyHits[128] {};
    std::atomic<float> scope[2048] {};
    std::atomic<int> scopePos { 0 };
    // hearing a note from the screen (editors and the piano); it bypasses the arranger
    struct Audition { int part, note, velocity; double delayMs, lengthMs; bool release; int art = 0; };   // lengthMs < 0: until released
    struct Sounding { int part, host, note, velocity, wait, left; bool on, internal; int shift = 0, art = 0; };   // note + shift is what sounds
    SpinLock auditionLock;
    std::vector<Audition> auditionQueue;     // screen -> audio
    std::vector<Sounding> sounding;          // audio thread
    void audition(int part, int note, int velocity, double delayMs, double lengthMs, bool release = false, int art = 0)
    {
        if (note < 0 || note > 127) return;
        const SpinLock::ScopedLockType l(auditionLock);
        if (auditionQueue.size() < 64) auditionQueue.push_back({ part, note, velocity, delayMs, lengthMs, release, art });
    }
    void auditionKey(int note, int velocity) { audition(P_SOLO, note, velocity, 0, -1); }
    void auditionRelease(int note) { audition(P_SOLO, note, 0, 0, 0, true); }
    int shownRoot() const { return jmax(0, shownChord.load() - 1) / 6; }
    void auditionArp(int offset) { audition(P_ARP, 12 * (get("baseoct") + 2) + shownRoot() + offset, 100, 0, 350); }
    void auditionBass(int row) { audition(P_BASS, bassNote(row, jmax(0, shownChord.load() - 1), bassFollow.load()), 100, 0, 450); }
    void auditionGuitar(int row)
    {
        int str[6];
        const int last = lastGuitar.load();
        voiceGuitar(last % 100 - 1, last / 100, get("position"), 12 * (get("baseoct") + 2), str);
        Random rnd;
        int art = 0;
        guitarStep(rnd, 1 << row, str, 0.0, 700.0, 100, 14.0, [this, &art](int note, int velocity, double on, double end)
                   { audition(P_GTR, note, velocity, on, end - on < 1.0 ? 90.0 : 700.0, false, art); }, &art);
    }
    void stopSounding(MidiBuffer& out, const Sounding& v, int at)
    {
        if (!v.on) return;
        if (v.internal) synth.off(v.part, v.note + v.shift); else send(out, v.host, MidiMessage::noteOff(partChannel[v.part], v.note + v.shift), at);
    }
    void playAuditions(MidiBuffer& out, int n)
    {
        if (const SpinLock::ScopedTryLockType l(auditionLock); l.isLocked())
        {
            for (auto& q : auditionQueue)
            {
                if (q.release)
                {   // a very short click still gets a short note
                    for (auto& v : sounding) if (v.part == q.part && v.note == q.note && v.left < 0) v.left = (int) (sampleRate * 0.08);
                    continue;
                }
                if (sounding.size() >= 64) break;
                int h = q.part;
                if (q.part == P_SOLO) h = leadHost(leadSlot.load());
                sounding.push_back({ q.part, h, q.note, q.velocity, (int) (q.delayMs * sampleRate / 1000.0),
                                     q.lengthMs < 0 ? -1 : (int) (q.lengthMs * sampleRate / 1000.0), false, false });
                sounding.back().art = q.art;
                if (q.part != P_DRUM) sounding.back().shift = jlimit(-q.note, 127 - q.note, transpose.load());
            }
            auditionQueue.clear();
        }
        for (size_t k = 0; k < sounding.size();)
        {
            auto& v = sounding[k];
            if (!v.on)
            {
                if (v.wait >= n) { v.wait -= n; ++k; continue; }
                for (size_t j = 0; j < k; ++j)   // the same note again: end the old one first
                    if (sounding[j].on && sounding[j].part == v.part && sounding[j].note + sounding[j].shift == v.note + v.shift) { stopSounding(out, sounding[j], 0); sounding[j].on = false; sounding[j].left = 0; sounding[j].wait = 0; }
                v.internal = !hasInst[v.host] && pSynth[v.part].load();
                if (v.internal) synth.on(v.part, v.note + v.shift, v.velocity, false, v.part == P_SOLO ? leadSound[leadSlot.load()].load() : v.art, 0, 0.0, v.left < 0 ? 2.0 : v.left / sampleRate);
                else send(out, v.host, MidiMessage::noteOn(partChannel[v.part], v.note + v.shift, (uint8) jlimit(1, 127, v.velocity)), 0);
                v.on = true; ++k; continue;   // at least one block long
            }
            if (v.left >= 0 && (v.left -= n) <= 0) { stopSounding(out, v, n - 1); sounding.erase(sounding.begin() + (long) k); continue; }
            ++k;
        }
        sounding.erase(std::remove_if(sounding.begin(), sounding.end(), [](const Sounding& v) { return !v.on && v.wait == 0 && v.left == 0; }), sounding.end());
    }
    std::atomic<int> playSlot { -1 };
    std::atomic<int> playStep { -1 };
    std::atomic<uint64> drum[STEPS], dmute { 0 }, dsolo { 0 };
    std::atomic<int> dvel[DRUMS][STEPS], extra[4][DRUMS][STEPS];
    std::atomic<int> drumNote[DRUMS], drumRows { 22 };   // C1 .. A2   // MIDI note per row, number of rows in use
    static uint64 bit(int r) { return (uint64) 1 << r; }
    int addDrumRow(int note)
    {
        const int n = drumRows.load();
        if (n >= DRUMS) return -1;
        drumNote[n] = note; drumRows = n + 1; return n;
    }
    static uint64 dropBit(uint64 v, int r) { const uint64 low = v & (bit(r) - 1); return low | (((v >> r) >> 1) << r); }
    void removeDrumRow(int r)
    {
        const int n = drumRows.load();
        if (n <= 1 || r < 0 || r >= n) return;
        for (int i = 0; i < STEPS; ++i) drum[i] = dropBit(drum[i].load(), r);
        const ScopedLock lock(patLock);
        for (auto& p : patterns)
        {
            for (auto& h : p.hits) h = dropBit(h, r);
            for (int l = 0; l < 5; ++l)
            {
                for (int k = r; k < n - 1; ++k) for (int i = 0; i < STEPS; ++i) p.lanes[l][k][i] = p.lanes[l][k + 1][i];
                for (auto& v : p.lanes[l][n - 1]) v = laneDef[l];
            }
        }
        for (auto& c : scenes)
            for (auto& p : c.patterns)
            {
                for (auto& h : p.hits) h = dropBit(h, r);
                for (int l = 0; l < 5; ++l)
                {
                    for (int k = r; k < n - 1; ++k) for (int i = 0; i < STEPS; ++i) p.lanes[l][k][i] = p.lanes[l][k + 1][i];
                    for (auto& v : p.lanes[l][n - 1]) v = laneDef[l];
                }
            }
        dmute = dropBit(dmute.load(), r); dsolo = dropBit(dsolo.load(), r);
        for (int k = r; k < n - 1; ++k)
        {
            drumNote[k] = drumNote[k + 1].load();
            for (int l = 0; l < 5; ++l) for (int i = 0; i < STEPS; ++i) lane(l, k, i) = lane(l, k + 1, i).load();
        }
        for (int l = 0; l < 5; ++l) for (int i = 0; i < STEPS; ++i) lane(l, n - 1, i) = laneDef[l];
        drumRows = n - 1;
    }
    std::atomic<int>& lane(int n, int r, int s) { return n == 0 ? dvel[r][s] : extra[n - 1][r][s]; }
    void resetLanes() { for (int n = 0; n < 5; ++n) for (int r = 0; r < DRUMS; ++r) for (int i = 0; i < STEPS; ++i) lane(n, r, i) = laneDef[n]; }

    static constexpr int MAXPAT = 16;
    struct Pattern
    {
        uint64 hits[STEPS] {};
        int lanes[5][DRUMS][STEPS];
        Pattern() { for (int l = 0; l < 5; ++l) for (auto& r : lanes[l]) for (auto& v : r) v = laneDef[l]; }
    };
    std::vector<Pattern> patterns = std::vector<Pattern>(1);   // the current one lives in the atomics
    std::atomic<int> curPattern { 0 };
    CriticalSection patLock;
    void capture(Pattern& p)
    {
        for (int i = 0; i < STEPS; ++i) p.hits[i] = drum[i].load();
        for (int l = 0; l < 5; ++l) for (int r = 0; r < DRUMS; ++r) for (int i = 0; i < STEPS; ++i) p.lanes[l][r][i] = lane(l, r, i).load();
    }
    void apply(const Pattern& p)
    {
        for (int l = 0; l < 5; ++l) for (int r = 0; r < DRUMS; ++r) for (int i = 0; i < STEPS; ++i) lane(l, r, i) = p.lanes[l][r][i];
        for (int i = 0; i < STEPS; ++i) drum[i] = p.hits[i];
    }
    // ---- arranger scenes: intro, 4 variations, 4 fills, ending. The live one sits in the atomics.
    static constexpr int SCENES = 10, S_INTRO = 0, S_VAR1 = 1, S_FILL1 = 5, S_END = 9;
    struct Scene
    {
        std::vector<Pattern> patterns = std::vector<Pattern>(1);
        int curPattern = 0, chordMode = 4, length = 16;
        int sl[PARTS + 1], so[PARTS + 1], sg[PARTS + 1];
        uint64 aon[STEPS] {}, atie[STEPS] {}, amute[STEPS] {};
        int mask[STEPS] {}, vel[STEPS], tie[STEPS] {}, gtr[STEPS] {}, pan[STEPS], slide[STEPS] {}, arep[STEPS], bass[BSTEPS] {}, btie[BSTEPS] {}, bart[BSTEPS] {}, bslide[BSTEPS] {}, bvel[BSTEPS], bpan[BSTEPS], boff[BSTEPS] {}, btrim[BSTEPS] {};
        Scene() { for (int i = 0; i <= PARTS; ++i) { sl[i] = 16; so[i] = 3; sg[i] = 80; } for (auto& v : arep) v = 1; for (auto& v : vel) v = 100; for (auto& v : pan) v = 64; for (auto& v : bvel) v = 100; for (auto& v : bpan) v = 64; patterns.reserve(MAXPAT); }
        bool used() const
        {
            for (int i = 0; i < STEPS; ++i)
            {
                if (aon[i] || gtr[i]) return true;
                for (int l = 0; l < BL; ++l) if (bass[l * STEPS + i]) return true;
                for (auto& p : patterns) if (p.hits[i]) return true;
            }
            return false;
        }
    };
    Scene scenes[SCENES];
    std::atomic<int> scene { S_VAR1 }, queued { -1 }, lastVar { S_VAR1 };
    std::atomic<bool> shift { false }, run { false }, sceneUsed[SCENES] {};
    int seqLength() const { const int t = trigPart.load(); return lenOf(t >= 0 ? t : jlimit(0, (int) PARTS, get("section"))); }
    void copyLive(Scene& d)   // everything except the drum patterns
    {
        for (int i = 0; i < STEPS; ++i)
        {
            d.aon[i] = aon[i]; d.atie[i] = atie[i]; d.amute[i] = amute[i]; d.mask[i] = mask[i]; d.vel[i] = vel[i]; d.tie[i] = tie[i];
            d.gtr[i] = gtr[i]; d.pan[i] = pan[i]; d.slide[i] = slide[i]; d.arep[i] = arep[i];
        }
        for (int i = 0; i < BSTEPS; ++i)
        { d.bass[i] = bass[i]; d.btie[i] = btie[i]; d.bart[i] = bart[i]; d.bslide[i] = bslide[i]; d.bvel[i] = bvel[i]; d.bpan[i] = bpan[i]; d.boff[i] = boff[i]; d.btrim[i] = btrim[i]; }
        d.chordMode = chordMode; d.length = seqLength(); storeKnobs();
        for (int i = 0; i <= PARTS; ++i) { d.sl[i] = secLen[i].load(); d.so[i] = secOct[i].load(); d.sg[i] = secGate[i].load(); }
    }
    // where the music of a one-shot section really ends (quarters, whole beats), so it never trails off into silence
    double sectionContent(int now, double len, double shuffle, double bar, double bpm, bool twice, bool samplesReadable) const
    {
        const int count = maxLen();
        const bool drums = audible(P_DRUM), arp = audible(P_ARP), gtrs = audible(P_GTR), low = audible(P_BASS);
        const uint64 muted = dmute.load();
        int last = 0;   // number of steps up to the last one with a note
        for (int s = count - 1; s >= 0 && last == 0; --s)
        {
            bool has = (drums && (drum[s].load() & ~muted) != 0) || (arp && (aon[s].load() & ~amute[s].load()) != 0) || (gtrs && gtr[s].load() != 0);
            for (int l = 0; low && l < BL && !has; ++l) has = bass[l * STEPS + s].load() != 0;
            if (has) last = s + 1;
        }
        // the chord part plays by itself, whatever the grid holds
        if (audible(P_CHORD) && chordMode.load() != 4) last = count;
        const double unit = meterBeat();
        auto beats = [unit](double quarters) { return quarters <= 0 ? 0.0 : unit * std::ceil(quarters / unit - 0.1); };
        double end = beats(stepStart(last, len, shuffle));
        if (twice && end > 0) end += stepStart(count, len, shuffle);   // the second pass starts after the whole pattern
        for (const auto& page : loops)
            if (const auto& l = page[now]; audible(P_LOOP) && l.ready.getNumSamples() > 0)
            {
                const double set = lengthQuarters(l.playLen.load(), meterBeat(), bar);
                end = jmax(end, beats(set > 0 ? set : (double) l.beats.load()));
            }
        if (const int n = sampleSlot(now); n >= 0 && samplesReadable)
            if (const auto& x = samples.slot[n]; x.data().getNumSamples() > 0)
            {
                const double speed = std::pow(2.0, (x.ed.transpose.load() + x.ed.detune.load() / 100.0) / 12.0);
                const double seconds = x.data().getNumSamples() * jmax(0, x.ed.end.load() - x.ed.start.load()) / 10000.0 / x.rate / speed;
                double quarters = seconds * bpm / 60.0 * (twice ? 2 : 1);
                if (const double set = lengthQuarters(x.ed.len.load(), meterBeat(), bar); set > 0) quarters = jmin(quarters, set);
                end = jmax(end, beats(quarters));
            }
        return end;
    }
    double meterBeat() const { return 4.0 / meterDen[get("meter")]; }
    // no memory allocation here: it also runs on the audio thread
    bool switchScene(int n)
    {
        const ScopedTryLock lock(patLock);
        if (!lock.isLocked()) return false;
        const int old = scene.load();
        if (n < 0 || n >= SCENES || n == old) return true;
        auto& from = scenes[old];
        auto& to = scenes[n];
        copyLive(from);
        capture(patterns[(size_t) curPattern.load()]);
        from.curPattern = curPattern; patterns.swap(from.patterns);
        patterns.swap(to.patterns); curPattern = to.curPattern;
        apply(patterns[(size_t) curPattern.load()]);
        for (int i = 0; i < STEPS; ++i)
        {
            aon[i] = to.aon[i]; atie[i] = to.atie[i]; amute[i] = to.amute[i]; mask[i] = to.mask[i]; vel[i] = to.vel[i]; tie[i] = to.tie[i];
            gtr[i] = to.gtr[i]; pan[i] = to.pan[i]; slide[i] = to.slide[i]; arep[i] = to.arep[i];
        }
        for (int i = 0; i < BSTEPS; ++i)
        { bass[i] = to.bass[i]; btie[i] = to.btie[i]; bart[i] = to.bart[i]; bslide[i] = to.bslide[i]; bvel[i] = to.bvel[i]; bpan[i] = to.bpan[i]; boff[i] = to.boff[i]; btrim[i] = to.btrim[i]; }
        chordMode = to.chordMode; knobSec = -1;   // the timer puts the new values on the knobs
        for (int i = 0; i <= PARTS; ++i) { secLen[i] = to.sl[i]; secOct[i] = to.so[i]; secGate[i] = to.sg[i]; }
        scene = n;
        if (n >= S_VAR1 && n < S_FILL1) lastVar = n;
        return true;
    }
    std::unique_ptr<Scene> clip;
    void copyScene(int n)
    {
        const ScopedLock lock(patLock);
        clip = std::make_unique<Scene>(scenes[n]);
        if (n != scene.load()) return;
        copyLive(*clip); capture(patterns[(size_t) curPattern.load()]);
        clip->patterns = patterns; clip->curPattern = curPattern.load();
    }
    void pasteScene(int n)
    {
        const ScopedLock lock(patLock);
        if (clip == nullptr) return;
        const int live = scene.load();
        if (n != live) { scenes[n] = *clip; scenes[n].patterns.reserve(MAXPAT); }
        else   // park on another slot, replace, come back
        {
            const int other = n == 0 ? 1 : 0, keep = lastVar.load();
            switchScene(other); scenes[n] = *clip; scenes[n].patterns.reserve(MAXPAT); switchScene(n); lastVar = keep;
        }
        refreshUsed();
    }
    // ---- mapping: targets 0..9 are the scenes, then SHIFT, START, STOP
    static constexpr int T_SHIFT = SCENES, T_START = SCENES + 1, T_STOP = SCENES + 2, T_PAD = SCENES + 3, T_LEAD = SCENES + 7, T_PAD2 = SCENES + 12, T_LEAD2 = SCENES + 16, TARGETS = SCENES + 21;   // pads 5-8 come last, so saved mappings keep their place
    static constexpr int leadTarget(int i) { return i < 5 ? T_LEAD + i : T_LEAD2 + i - 5; }
    static constexpr int padTarget(int i) { return i < 4 ? T_PAD + i : T_PAD2 + i - 4; }
    std::atomic<int> midiMap[TARGETS], keyMap[TARGETS], learn { -1 };   // midi: note 0..127, CC + 128, -1 = none
    std::atomic<bool> mapDirty { false };
    bool ccDown[128] {};
    static File mapFile() { return dataDir().getChildFile("controls.txt"); }
    void loadMap()
    {
        const auto v = StringArray::fromTokens(mapFile().loadFileAsString(), false);
        for (int t = 0; t < TARGETS; ++t)
        {
            const int at = t < T_PAD2 ? 2 * t : 2 * t + PARTS;   // the old file layout, with pads 5-8 after the mixer
            midiMap[t] = at + 1 < v.size() ? v[at].getIntValue() : -1;
            keyMap[t] = at + 1 < v.size() ? v[at + 1].getIntValue() : 0;
        }
        for (int i = 0; i < PARTS; ++i) mixMap[i] = 2 * T_PAD2 + i < v.size() ? v[2 * T_PAD2 + i].getIntValue() : -1;
    }
    void saveMap()
    {
        StringArray v;
        auto pair = [&](int t) { v.add(String(midiMap[t].load())); v.add(String(keyMap[t].load())); };
        for (int t = 0; t < T_PAD2; ++t) pair(t);
        for (auto& x : mixMap) v.add(String(x.load()));
        for (int t = T_PAD2; t < TARGETS; ++t) pair(t);
        mapFile().replaceWithText(v.joinIntoString(" "));
    }
    void assign(std::atomic<int>* map, int target, int code, int none)   // one control drives one button
    {
        for (int t = 0; t < TARGETS; ++t) if (map[t].load() == code) map[t] = none;
        map[target] = code; learn = -1; mapDirty = true;
    }
    void perform(int target)
    {
        if (target >= T_LEAD2) leadSlot = 5 + target - T_LEAD2;
        else if (target >= T_LEAD && target < T_PAD2) leadSlot = target - T_LEAD;
        else if (target >= T_PAD)
        {
            auto& x = samples.slot[SampleBank::FIRST_PAD + (target >= T_PAD2 ? 4 + target - T_PAD2 : target - T_PAD)];
            x.command = x.waiting.load() || (x.playing.load() && x.mode == SampleBank::LOOP) ? 2 : 1;   // a second press cancels a waiting pad
        }
        else if (target == T_SHIFT) shift = !shift.load();
        else if (target == T_START && (run.load() || metronome.counting.load())) perform(T_STOP);
        else if (target == T_START)
        {
            if (metronome.countIn.load() && !run.load()) { metronome.countPos = 0; metronome.last = -1; metronome.counting = true; }
            else run = true;
        }
        else if (target == T_STOP) { run = false; queued = -1; metronome.counting = false; stopSamples(); }
        else if (shift.load() && switchScene(target)) queued = -1;
        else queued = target;
    }
    bool control(const MidiMessage& m)   // true = the message was used by a button
    {
        int code = -1; bool pressed = false;
        if (m.isNoteOnOrOff()) { code = m.getNoteNumber(); pressed = m.isNoteOn(); }
        else if (m.isController() && m.getControllerNumber() < 120)
        {
            const int cc = m.getControllerNumber();
            const bool high = m.getControllerValue() >= 64;
            code = 128 + cc; pressed = high && !ccDown[cc]; ccDown[cc] = high;
        }
        if (code < 0) return false;
        if (m.isController())
        {
            if (const int part = mixLearn.load(); part >= 0) { mixMap[part] = m.getControllerNumber(); mixLearn = -1; mapDirty = true; return true; }
            bool used = false;
            for (int i = 0; i < PARTS; ++i)
                if (mixMap[i].load() == m.getControllerNumber()) { pVol[i] = roundToInt(m.getControllerValue() * 100 / 127.0f); used = true; }
            if (used) return true;
        }
        if (const int t = learn.load(); t >= 0 && pressed) { assign(midiMap, t, code, -1); return true; }
        for (int t = 0; t < TARGETS; ++t)
            if (midiMap[t].load() == code) { if (pressed) perform(t); return true; }
        return false;
    }
    void press(int n)   // a scene button
    {
        if (shift.load()) { queued = -1; switchScene(n); }
        else queued = n;
    }
    void refreshUsed()
    {
        const ScopedLock lock(patLock);
        for (int k = 0; k < SCENES; ++k)
        {
            if (k != scene.load()) { sceneUsed[k] = scenes[k].used(); continue; }
            bool any = false;
            for (int i = 0; i < STEPS; ++i) any = any || aon[i].load() || gtr[i].load() || drum[i].load();
            for (int i = 0; i < BSTEPS; ++i) any = any || bass[i].load();
            sceneUsed[k] = any;
        }
    }
    String encodeScene(const Scene& c) const
    {
        MemoryOutputStream o;
        o.writeInt(c.curPattern); o.writeInt(c.chordMode); o.writeInt(c.length);
        for (int i = 0; i < STEPS; ++i)
        {
            o.writeInt64((int64) c.aon[i]); o.writeInt64((int64) c.atie[i]); o.writeInt64((int64) c.amute[i]);
            for (int v : { c.mask[i], c.vel[i], c.tie[i], c.gtr[i], c.pan[i], c.slide[i], c.bass[i], c.btie[i] }) o.writeInt(v);
        }
        o.writeInt((int) c.patterns.size());
        for (auto& p : c.patterns) o.writeString(encode(p, drumRows.load()));
        for (int i = 0; i < STEPS; ++i) for (int v : { c.bart[i], c.bslide[i], c.bvel[i], c.bpan[i] }) o.writeInt(v);
        for (int v : c.arep) o.writeInt(v);
        for (int i = STEPS; i < BSTEPS; ++i) for (int v : { c.bass[i], c.btie[i], c.bart[i], c.bslide[i], c.bvel[i], c.bpan[i] }) o.writeInt(v);
        for (int i = 0; i < BSTEPS; ++i) { o.writeInt(c.boff[i]); o.writeInt(c.btrim[i]); }
        for (int i = 0; i <= PARTS; ++i) { o.writeInt(c.sl[i]); o.writeInt(c.so[i]); o.writeInt(c.sg[i]); }
        return o.getMemoryBlock().toBase64Encoding();
    }
    void decodeScene(const String& text, Scene& c)
    {
        MemoryBlock m;
        c = Scene();
        if (text.isEmpty() || !m.fromBase64Encoding(text)) return;
        MemoryInputStream in(m, false);
        c.curPattern = in.readInt(); c.chordMode = in.readInt(); c.length = jlimit(1, STEPS, in.readInt());
        for (int i = 0; i < STEPS; ++i)
        {
            c.aon[i] = (uint64) in.readInt64(); c.atie[i] = (uint64) in.readInt64(); c.amute[i] = (uint64) in.readInt64();
            for (int* v : { &c.mask[i], &c.vel[i], &c.tie[i], &c.gtr[i], &c.pan[i], &c.slide[i], &c.bass[i], &c.btie[i] }) *v = in.readInt();
        }
        const int count = jlimit(1, MAXPAT, in.readInt());
        c.patterns.assign((size_t) count, Pattern());
        for (auto& p : c.patterns) decode(in.readString(), p, drumRows.load());
        c.curPattern = jlimit(0, count - 1, c.curPattern);
        const bool styled = !in.isExhausted();
        for (int i = 0; i < STEPS; ++i)
            if (styled) for (int* v : { &c.bart[i], &c.bslide[i], &c.bvel[i], &c.bpan[i] }) *v = in.readInt();
            else c.bvel[i] = c.vel[i];
        if (!in.isExhausted()) for (int& v : c.arep) v = jlimit(1, 4, in.readInt());
        if (!in.isExhausted())
            for (int i = STEPS; i < BSTEPS; ++i) for (int* v : { &c.bass[i], &c.btie[i], &c.bart[i], &c.bslide[i], &c.bvel[i], &c.bpan[i] }) *v = in.readInt();
        if (!in.isExhausted())
            for (int i = 0; i < BSTEPS; ++i) { c.boff[i] = in.readInt(); c.btrim[i] = in.readInt(); }
        const bool own = !in.isExhausted();
        for (int i = 0; i <= PARTS; ++i)
            if (own && !in.isExhausted()) { c.sl[i] = in.readInt(); c.so[i] = in.readInt(); c.sg[i] = in.readInt(); }
            else { c.sl[i] = c.length; c.so[i] = i == P_CHORD || i == P_BASS ? 3 : get("baseoct"); c.sg[i] = i == P_CHORD || i == P_BASS ? 80 : get("gate"); }
    }
    void selectPattern(int n)
    {
        const ScopedLock lock(patLock);
        if (n < 0 || n >= (int) patterns.size() || n == curPattern.load()) return;
        capture(patterns[(size_t) curPattern.load()]); curPattern = n; apply(patterns[(size_t) n]);
    }
    void addPattern(bool duplicate)
    {
        const ScopedLock lock(patLock);
        if ((int) patterns.size() >= MAXPAT) return;
        capture(patterns[(size_t) curPattern.load()]);
        patterns.reserve(MAXPAT);
        if (duplicate) patterns.push_back(patterns[(size_t) curPattern.load()]); else patterns.emplace_back();
        curPattern = (int) patterns.size() - 1; apply(patterns.back());
    }
    void deletePattern()
    {
        const ScopedLock lock(patLock);
        if (patterns.size() <= 1) return;
        patterns.erase(patterns.begin() + curPattern.load());
        curPattern = jmin(curPattern.load(), (int) patterns.size() - 1); apply(patterns[(size_t) curPattern.load()]);
    }
    String encode(const Pattern& p, int nd) const
    {
        MemoryOutputStream o;
        for (auto h : p.hits) o.writeInt64((int64) h);
        for (int l = 0; l < 5; ++l) for (int r = 0; r < nd; ++r) for (auto v : p.lanes[l][r]) o.writeByte((char) v);
        return o.getMemoryBlock().toBase64Encoding();
    }
    static void decode(const String& text, Pattern& p, int nd)
    {
        MemoryBlock m;
        if (!m.fromBase64Encoding(text)) return;
        MemoryInputStream in(m, false);
        for (auto& h : p.hits) h = (uint64) in.readInt64();
        for (int l = 0; l < 5; ++l) for (int r = 0; r < nd; ++r) for (auto& v : p.lanes[l][r])
            if (!in.isExhausted()) v = jlimit(laneLo[l], laneHi[l], (int) (uint8) in.readByte());
    }

    Arp() : AudioProcessor(BusesProperties().withOutput("Out", AudioChannelSet::stereo(), true)),
            params(*this, nullptr, "P", layout())
    {
        for (int i = 0; i < STEPS; ++i) { aon[i] = 0; atie[i] = 0; amute[i] = 0; mask[i] = 0; vel[i] = 100; tie[i] = 0;
            gtr[i] = 0; }
        for (auto& c : barChord) c = 0;
        for (int i = 0; i < STEPS; ++i) { pan[i] = 64; slide[i] = 0; arep[i] = 1; }
        for (auto& v : mixMap) v = -1;
        for (auto& d : drum) d = 0;
        for (int r = 0; r < DRUMS; ++r) drumNote[r] = jmin(127, 36 + r);
        resetLanes();
        for (auto& p : gPos) p = 0.0;
        formats.addDefaultFormats();
        if (auto xml = parseXML(dataDir().getChildFile("plugins.xml"))) known.recreateFromXml(*xml);
        chord.reserve(256); pending.reserve(256); voices.reserve(512); work.reserve(256); sounding.reserve(64); auditionQueue.reserve(64);
        for (int i = 0; i < LEADS; ++i) { leadSound[i] = i % LEAD_TONES; leadVol[i] = 80; leadOct[i] = 0; }
        for (int i = 0; i < PARTS; ++i) { pMute[i] = i == P_GTR || i == P_CHORD; pSolo[i] = false; pSynth[i] = true; pVol[i] = 80; }
        for (int i = 0; i < BSTEPS; ++i) { bass[i] = 0; btie[i] = 0; bart[i] = 0; bslide[i] = 0; bvel[i] = 100; bpan[i] = 64; boff[i] = 0; btrim[i] = 0; }
        patterns.reserve(MAXPAT);
        for (auto& page : loops) for (auto& l : page) l.guard = &loopGuard;
        for (auto& page : chordLoops) for (auto& l : page) l.guard = &loopGuard;
        for (int i = 0; i <= PARTS; ++i) { secLen[i] = 16; secOct[i] = 3; secGate[i] = 80; }
        loadMap();
        getStateInformation(blank);
        startTimerHz(20);
    }

    static AudioProcessorValueTreeState::ParameterLayout layout()
    {
        AudioProcessorValueTreeState::ParameterLayout l;
        auto choice = [&](const char* id, const StringArray& s, int d)
            { l.add(std::make_unique<AudioParameterChoice>(ParameterID{id,1}, id, s, d)); };
        auto num = [&](const char* id, int lo, int hi, int d)
            { l.add(std::make_unique<AudioParameterInt>(ParameterID{id,1}, id, lo, hi, d)); };
        choice("speed", speeds, 13); choice("filter", filters, 0); num("humsep", 0, 50, 10); num("humvel", 0, 30, 8);
        num("release", 1, 80, 20); num("position", 1, 3, 1); choice("meter", meters, 2); choice("arpmode", modes, 0);
        num("length", 1, STEPS, 16); num("octaves", 1, 4, 1); num("baseoct", 0, 8, 3); num("gate", 5, 100, 80);
        num("strum", 0, 100, 0); num("strumms", 0, 80, 25); num("human", 0, 30, 5);
        choice("start", starts, 0);
        l.add(std::make_unique<AudioParameterBool>(ParameterID{"sens",1}, "sens", true)); choice("section", sections, 0); num("shuffle", 0, 100, 0);
        l.add(std::make_unique<AudioParameterBool>(ParameterID{"hold",1}, "hold", false));
        return l;
    }
    std::atomic<int> gCount { 0 };              // 0 = regular grid
    std::atomic<double> gPos[STEPS], gLen { 4.0 };
    String gName;
    String setName;   // the saved project (.sahra) that is open; empty = a new project
    MemoryBlock blank;   // the state of a new project, taken at start-up
    bool loadSet(const File& f)
    {
        MemoryBlock data;
        if (!f.loadFileAsData(data)) return false;
        riffCue = 0.0;
        setStateInformation(data.getData(), (int) data.getSize());
        setName = f.getFileNameWithoutExtension();
        return true;
    }
    void newSet() { riffCue = 0.0; setStateInformation(blank.getData(), (int) blank.getSize()); setName.clear(); }
    double stepStart(long long k, double len, double shuffle) const
    {
        const long long n = gCount.load();
        if (n <= 0) return k * len + ((k & 1) ? shuffle : 0.0);
        long long c = k / n, i = k % n;
        if (i < 0) { i += n; --c; }
        return c * gLen.load() + gPos[i].load();
    }
    long long stepAtTime(double rel, double len, double shuffle) const
    {
        const int n = gCount.load();
        if (n <= 0) { auto k = (long long) std::floor(rel / len); return rel < stepStart(k, len, shuffle) ? k - 1 : k; }
        const double L = gLen.load(), c = std::floor(rel / L), x = rel - c * L;
        int i = -1;
        while (i + 1 < n && gPos[i + 1].load() <= x + 1e-9) ++i;
        return (long long) c * n + i;
    }
    // hosted VST3 instrument
    AudioPluginFormatManager formats;
    KnownPluginList known;
    // one hosted instrument per part (the loop part has none)
    struct Host
    {
        std::unique_ptr<AudioPluginInstance> inst;
        std::unique_ptr<InstWindow> window;   // declared after inst: destroyed first
        String wantedDesc, wantedState;
    };
    Host host[HOSTS];
    std::atomic<bool> hasInst[HOSTS] {};
    MidiBuffer partMidi[HOSTS];
    std::atomic<int>& leadSlot { synth.leadSlot };
    std::atomic<int> leadSound[LEADS], leadVol[LEADS];
    uint8 soloSlot[128] {}, soloPitch[128] {};   // sound and sounding note of each held key
    std::atomic<int> leadOct[LEADS] {};   // octave shift per lead sound, -3..+3
    static int leadHost(int slot) { return slot == 0 ? (int) P_SOLO : PARTS + slot - 1; }
    static String hostName(int i) { return i == P_SOLO ? String("LEAD 1") : i >= PARTS ? "LEAD " + String(i - PARTS + 2) : String(partName[i]); }
    SpinLock instLock;
    AudioBuffer<float> instAudio;
    std::shared_ptr<int> alive = std::make_shared<int>(0);
    int block = 512;

    static File dataDir()
    {
        auto d = File::getSpecialLocation(File::userDocumentsDirectory).getChildFile("SAHRA ARP");
        d.createDirectory(); return d;
    }
    void prepareInst(AudioPluginInstance& p)
    {
        p.setRateAndBufferSizeDetails(sampleRate, block);
        p.prepareToPlay(sampleRate, block);
        instAudio.setSize(jmax(2, instAudio.getNumChannels(), p.getTotalNumInputChannels(), p.getTotalNumOutputChannels()), block);
    }
    void updateLatency()
    {
        int worst = 0;
        for (auto& h : host) if (h.inst != nullptr) worst = jmax(worst, h.inst->getLatencySamples());
        setLatencySamples(worst);
    }
    void loadInstrument(int part, const PluginDescription& d, const String& state64 = {})
    {
        formats.createPluginInstanceAsync(d, sampleRate, block,
            [this, part, weak = std::weak_ptr<int>(alive), state64](std::unique_ptr<AudioPluginInstance> p, const String&)
            {
                if (weak.expired() || p == nullptr) return;
                MemoryBlock m;
                if (m.fromBase64Encoding(state64) && m.getSize() > 0) p->setStateInformation(m.getData(), (int) m.getSize());
                auto& h = host[part];
                h.window.reset();
                std::unique_ptr<AudioPluginInstance> old;
                {
                    const SpinLock::ScopedLockType l(instLock);
                    prepareInst(*p);
                    old = std::move(h.inst); h.inst = std::move(p); hasInst[part] = true;
                }
                if (state64.isEmpty() && part < PARTS && part != P_SOLO) pSynth[part] = false;   // newly chosen: play through it
                h.wantedDesc.clear(); h.wantedState.clear();
                updateLatency();
            });
    }
    void removeInstrument(int part)
    {
        auto& h = host[part];
        h.window.reset();
        std::unique_ptr<AudioPluginInstance> old;
        { const SpinLock::ScopedLockType l(instLock); old = std::move(h.inst); hasInst[part] = false; }
        h.wantedDesc.clear(); h.wantedState.clear(); updateLatency();
    }
    void openInstrument(int part)
    {
        auto& h = host[part];
        if (h.inst == nullptr) return;
        if (h.window != nullptr) { h.window->setVisible(true); h.window->toFront(true); return; }
        auto* ed = h.inst->hasEditor() ? h.inst->createEditorIfNeeded() : nullptr;
        if (ed == nullptr) ed = new GenericAudioProcessorEditor(*h.inst);
        h.window = std::make_unique<InstWindow>(hostName(part) + " - " + h.inst->getName(), ed);
    }
    AudioBuffer<float> hostAudio[HOSTS];
    MidiBuffer hostMidi[HOSTS];
    int quiet[HOSTS] {}, jobs[HOSTS] {}, jobLen = 0;
    std::atomic<float> partLoad[HOSTS] {};
    std::atomic<bool> editorOpen[HOSTS] {};
    AudioProcessLoadMeasurer load;
    struct Snapshot : AudioPlayHead { Optional<PositionInfo> info; Optional<PositionInfo> getPosition() const override { return info; } } snapshot;
    RenderPool pool;
    void renderOne(int j)
    {
        const int part = jobs[j];
        auto* inst = host[part].inst.get();
        const double start = Time::getMillisecondCounterHiRes();
        inst->setPlayHead(&snapshot);
        inst->processBlock(hostAudio[part], hostMidi[part]);
        const float used = (float) ((Time::getMillisecondCounterHiRes() - start) * sampleRate / (10.0 * jmax(1, jobLen)));
        partLoad[part] = partLoad[part].load() * 0.95f + used * 0.05f;
    }
    void renderInstruments(int n)
    {
        const SpinLock::ScopedTryLockType l(instLock);
        if (!l.isLocked()) return;
        snapshot.info = (getPlayHead() != nullptr ? getPlayHead() : &clock)->getPosition();
        jobLen = n;
        int count = 0;
        for (int part = 0; part < HOSTS; ++part)
        {
            auto* inst = host[part].inst.get();
            if (inst == nullptr) { partLoad[part] = 0; quiet[part] = 0; continue; }
            auto& midiIn = hostMidi[part];
            midiIn.clear();
            for (const auto e : partMidi[part])
            {
                auto m = e.getMessage();
                if (m.isControllerOfType(10) && part == P_ARP) continue;
                if (m.getChannel() > 0) m.setChannel(1);
                midiIn.addEvent(m, e.samplePosition);
            }
            // asleep: no MIDI and silent for 5 seconds (never while its window is open)
            if (!midiIn.isEmpty() || editorOpen[part].load()) quiet[part] = 0;
            else if (quiet[part] > (int) (5 * sampleRate)) { partLoad[part] = 0; continue; }
            hostAudio[part].setSize(jmax(2, inst->getTotalNumInputChannels(), inst->getTotalNumOutputChannels()), n, false, false, true);
            hostAudio[part].clear();
            jobs[count++] = part;
        }
        if (count > 0) pool.run(count);
        for (int j = 0; j < count; ++j)
        {
            const int part = jobs[j], strip = part < PARTS ? part : (int) P_SOLO;
            auto& out = hostAudio[part];
            if (out.getMagnitude(0, n) < 1.0e-4f) quiet[part] = jmin(quiet[part] + n, 1 << 30); else quiet[part] = 0;
            if (part == P_ARP)   // arp pan lane
            {
                int from = 0;
                auto balance = [&](int to)
                {
                    if (to <= from) return;
                    const float left = panNow <= 64 ? 1.0f : (127 - panNow) / 63.0f, right = panNow >= 64 ? 1.0f : panNow / 64.0f;
                    out.applyGain(0, from, to - from, left); out.applyGain(1, from, to - from, right); from = to;
                };
                for (const auto e : partMidi[part]) if (e.getMessage().isControllerOfType(10))
                { balance(e.samplePosition); panNow = e.getMessage().getControllerValue(); }
                balance(n);
            }
            for (int c = 0; c < 2; ++c) desk.part[strip].addFrom(c, 0, out, c, 0, n, strip == P_SOLO ? leadVol[part == P_SOLO ? 0 : part - PARTS + 1].load() / 80.0f : 1.0f);
        }
    }
    MidiBuffer instMidi;
    int get(const char* id) const { return (int) params.getRawParameterValue(id)->load(); }

    void prepareToPlay(double sr, int size) override
    {
        sampleRate = sr; block = size; synth.prepare(sr, size); desk.prepare(sr, size); reset();
        for (auto& m : partMidi) m.ensureSize(4096);
        for (auto& m : hostMidi) m.ensureSize(4096);
        for (auto& b : hostAudio) b.setSize(32, size);
        load.reset(sr, size); pool.job = [this](int j) { renderOne(j); };
        const SpinLock::ScopedLockType l(instLock);
        for (auto& h : host) if (h.inst != nullptr) prepareInst(*h.inst);
    }
    void releaseResources() override { reset(); }
    void reset() override
    {
        chord.clear(); pending.clear(); voices.clear(); synth.reset(); synth.bend = 0; pedal = false;
        sounding.clear(); for (auto& k : keysDown) k = 0;
        for (int n = 0; n < 128; ++n) { soloHeld[n] = 0; soloSustain[n] = false; soloLit[n] = false; } lastChordKey = -1;
        for (int pg = 0; pg < PAGES; ++pg) { loopGain[pg] = 0; playingLoop[pg] = -1; shownLoop[pg] = -1; loopSounded[pg] = false; }
        std::fill(std::begin(down), std::end(down), false);
        freeP = origin = lastP = loopStart = loopAnchor = 0; run = false; wasRunning = false; lastStep = -1; counter = 0; playStep = -1;
    }

    MidiKeyboardState keys;
    void processBlock(AudioBuffer<float>& audio, MidiBuffer& midi) override
    {
        AudioProcessLoadMeasurer::ScopedTimer cpuTimer(load, audio.getNumSamples());
        audio.clear();
        keys.processNextMidiBuffer(midi, 0, audio.getNumSamples(), true);   // on-screen keyboard plays like a MIDI keyboard
        MidiBuffer out;
        for (auto& m : partMidi) m.clear();
        double bpm = 120.0, hostP = 0.0; bool playing = false;
        if (auto* ph = getPlayHead())
            if (auto pos = ph->getPosition())
            {
                bpm = pos->getBpm().orFallback(120.0);
                hostP = pos->getPpqPosition().orFallback(0.0);
                playing = pos->getIsPlaying();
            }
        hostTempo = false;
        if (auto* ph = getPlayHead())
            if (auto pos = ph->getPosition()) hostTempo = pos->getBpm().hasValue();
        if (!hostTempo.load()) bpm = userBpm.load();   // standalone: our own tempo

        const int meter = get("meter");
        const double len = speedLen[get("speed")];
        const double beat = 4.0 / meterDen[meter];
        const double bar = beat * meterNum[meter];
        barPpq = bar;
        const double shuffle = get("shuffle") / 100.0 * len * 0.5;
        ppqPerMs = bpm / 60000.0;
        bpmNow = bpm;
        const int numSamples = audio.getNumSamples();
        desk.begin(numSamples);
        for (auto& v : voices) if (!audible(v.part)) v.offAt = -1.0e18;   // muted: stop its notes
        const SpinLock::ScopedTryLockType loopLock(loopGuard);
        const bool loopOn = audible(P_LOOP);
        const SpinLock::ScopedTryLockType sampleLock(samples.lock), kitLock(kit.lock);
        const double inc = bpm / (60.0 * sampleRate);
        samples.clock = kit.clock = { inc, beat, bar };

        if (playing != wasPlaying)
        {
            flush(out, 0); wasPlaying = playing; lastStep = -1; freeP = 0; songFrom = -1;
            origin = playing ? std::floor(hostP / bar) * bar : 0.0;
            lastP = playing ? hostP : 0.0;
            if (!pending.empty()) { chord = pending; pending.clear(); }
            if (!playing)   // transport stopped: drop notes that are only latched
                chord.erase(std::remove_if(chord.begin(), chord.end(), [this](const Note& n) { return !down[n.number]; }), chord.end());
        }

        if (const uint64 hits = previewRows.exchange(0); hits != 0)
            for (int r = 0; r < DRUMS; ++r)
                if (hits & bit(r))
                {
                    const int note = drumNote[r].load(), v = 100;
                    if (pSynth[P_DRUM].load() && !kit.has(note)) synth.on(P_DRUM, note, v, false, 0, 0, 0.0, 0.25, 64);
                    else
                    {
                        send(out, P_DRUM, MidiMessage::noteOn(1, note, (uint8) v), 0);
                        send(out, P_DRUM, MidiMessage::noteOff(1, note), jmax(0, audio.getNumSamples() - 1));
                    }
                }
        if (panicRequest.exchange(false))
        { previewLoop = -1;
            flush(out, 0); chord.clear(); pending.clear(); synth.reset(); run = false;
            sounding.clear(); for (auto& k : keysDown) k = 0;
            std::fill(std::begin(down), std::end(down), false);
            for (int n = 0; n < 128; ++n) if (soloHeld[n] != 0) soloRelease(out, n, 0);
            pedal = false;
            for (int part = 0; part < HOSTS; ++part)
                for (const int cc : { 64, 123 }) partMidi[part].addEvent(MidiMessage::controllerEvent(1, cc, 0), 0);
        }
        const double countStep = ppqPerMs * 1000.0 / sampleRate;
        const double countBar = meterNum[get("meter")] * 4.0 / meterDen[get("meter")];
        if (metronome.counting.load() && metronome.countPos >= countBar - 1.0e-9) { metronome.counting = false; run = true; }
        const bool running = run.load();
        if (running != wasRunning)
        {
            flush(out, 0); wasRunning = running; lastStep = -1; pending.clear(); lastBarSeen = -1; songFrom = -1;
            riffShift = 0; riffRel = 0; riffSeek = running && riffCue.load() > 0;   // every start begins at the cursor
            if (running) { origin = loopStart = loopAnchor = playing ? std::floor(hostP / bar) * bar : freeP; }
            else chord.erase(std::remove_if(chord.begin(), chord.end(), [this](const Note& n) { return !down[n.number]; }), chord.end());
        }
        for (const auto e : midi)   // for the on-screen piano
        {
            const auto m = e.getMessage();
            if (m.isNoteOn()) { keysDown[m.getNoteNumber()] = m.getVelocity(); ++keyHits[m.getNoteNumber()]; }
            else if (m.isNoteOff()) keysDown[m.getNoteNumber()] = 0;
            else if (m.isAllNotesOff() || m.isAllSoundOff()) for (auto& k : keysDown) k = 0;
        }
        playAuditions(out, numSamples);
        auto it = midi.begin();
        int endScene = -1; double endContent = 0;   // cached per block
        for (int i = 0; i < audio.getNumSamples(); ++i)
        {
            const double p = playing ? hostP + i * inc : freeP;
            if (!playing) freeP += inc;
            if (p < lastP - 0.001) { flush(out, i); origin = std::floor(p / bar) * bar; lastStep = -1; songFrom = -1; }  // loop/jump
            lastP = p;

            for (; it != midi.end() && (*it).samplePosition <= i; ++it)
            {
                const auto m = (*it).getMessage();
                if (control(m)) continue;
                if (m.isPitchWheel()) synth.wheel = (m.getPitchWheelValue() - 8192) / 8192.0f;
                if (m.isControllerOfType(1)) synth.modWheel = m.getControllerValue() / 127.0f;
                if (m.isChannelPressure()) synth.touch = m.getChannelPressureValue() / 127.0f;
                if (playTest(m)) continue;
                if (playSolo(out, m, i)) continue;
                if (m.isNoteOn())
                {
                    const bool fresh = std::none_of(std::begin(down), std::end(down), [](bool b) { return b; });
                    Note n { m.getNoteNumber(), m.getChannel(), m.getVelocity() };
                    down[n.number] = true; n.order = ++orderCount;
                    if (fresh)   // new chord: start on the next beat
                    {
                        pending.clear();
                        startAt = p;
                        const int q = get("start");
                        const double unit = q == 0 ? beat : q == 1 ? 1.0 : q == 2 ? 2.0 : bar;
                        if (playing || !chord.empty())
                        {
                            const double base = playing ? std::floor(p / bar) * bar : origin + std::floor((p - origin) / bar) * bar;
                            const double prev = base + std::floor((p - base) / unit) * unit;
                            startAt = (p - prev < beat * 0.15) ? prev : jmin(prev + unit, base + bar);
                        }
                        if (get("section") == 2 && playing) startAt = p;   // drums follow the drawn note exactly
                        add(pending, n);
                    }
                    else add(pending.empty() ? chord : pending, n);
                }
                else if (m.isNoteOff())
                {
                    down[m.getNoteNumber()] = false;
                    remove(chord, m.getNoteNumber()); remove(pending, m.getNoteNumber());
                    if (chord.empty()) flush(out, i);
                }
                else
                {
                    if (m.isAllNotesOff() || m.isAllSoundOff())
                    { flush(out, i); chord.clear(); pending.clear(); std::fill(std::begin(down), std::end(down), false); }
                    out.addEvent(m, i);
                    for (auto& pm : partMidi) pm.addEvent(m, i);
                }
            }

            if (run.load() && chord.empty() && pending.empty()) autoChord();   // START without keys: keep the last chord
            if (const int next = queued.load(); next >= 0)
            {
                const long long barNow = chord.empty() ? -1 : (long long) std::floor((p - origin) / bar + 1.0e-6);
                if (chord.empty() || (barNow != lastBarSeen && lastBarSeen >= 0))   // on the next bar line
                {
                    if (switchScene(next))
                    {
                        queued = -1;
                        if (!chord.empty()) { origin += (double) barNow * bar; lastStep = -1; lastBarSeen = 0; lastChordKey = -1; }
                    }
                }
                else lastBarSeen = barNow;
            }
            else lastBarSeen = chord.empty() ? -1 : (long long) std::floor((p - origin) / bar + 1.0e-6);
            // intro, fills and ending play once (unless SHIFT is on for writing)
            if (const int now = scene.load(); !chord.empty() && queued.load() < 0 && !shift.load() && (now == S_INTRO || now >= S_FILL1))
            {
                const int slotNo = sampleSlot(now), repeat = samples.slot[slotNo].mode.load();
                const double seqDur = bar * std::ceil(stepStart(maxLen(), len, shuffle) / bar - 1.0e-6) * (repeat == SampleBank::TWICE ? 2 : 1);
                if (endScene != now) { endScene = now; endContent = sectionContent(now, len, shuffle, bar, bpm, repeat == SampleBank::TWICE, sampleLock.isLocked()); }
                const int fixedBars = sceneBars[now].load();
                const double set = fixedBars > 0 ? bar * fixedBars : beat * -fixedBars;   // the length from the menu, 0 = Auto
                // a set length longer than the pattern repeats it; otherwise stop where the music stops
                const double duration = fixedBars == 0 ? endContent : set > seqDur ? set : jmin(set, endContent);
                if ((fixedBars != 0 || repeat != SampleBank::LOOP) && p - origin >= duration - 1.0e-6)
                {
                    if (now == S_END) { flush(out, i); run = false; wasRunning = false; chord.clear(); pending.clear(); switchScene(lastVar.load()); }
                    else if (switchScene(lastVar.load())) { origin += duration; lastStep = -1; lastBarSeen = 0; lastChordKey = -1; }
                }
            }

            if (!pending.empty() && p >= startAt)
            {
                flush(out, i); chord = pending; pending.clear();
                if (!run.load() && !(get("section") == 2 && playing)) { origin = loopStart = startAt; songFrom = -1; }
                lastStep = -1; counter = 0;
                if (get("section") == 2 && playing)   // a note starting mid-step waits for the next step
                {
                    const auto k = stepAtTime(p - origin, len, shuffle);
                    if (p - origin - stepStart(k, len, shuffle) > 0.06) lastStep = k;
                }
            }

            sendDue(out, i, p);

            // every page is its own layer: the scene's loop, or the machine loop of the chord on that page
            if (loopLock.isLocked())
            {
                const int now = scene.load(), var = lastVar.load();
                int found[PAGES]; std::fill(std::begin(found), std::end(found), -1);
                bool machine = false;
                if (!chord.empty() && audible(P_CL))   // a chord with its own loops wins over the scene's loops
                {
                    int id, sel, slot; currentChord(id, sel, slot);
                    int low = 128; for (auto& c : chord) low = jmin(low, c.number);
                    int bassPc = low % 12;
                    if (slot >= 0) { int t[4]; const int n = chordTones(id, t); bassPc = (id / 6 + t[sel % jmax(1, n)]) % 12; }
                    for (int pg = 0; pg < PAGES; ++pg)
                        for (int k = 0; k < CLOOPS; ++k)
                            if (clChord[pg][k].load() == id + 1 && chordLoops[pg][k].ready.getNumSamples() > 0)
                            {
                                machine = true;
                                if (clBass[pg][k].load() == bassPc + 1) { found[pg] = k; break; }   // exact slash chord first
                                if (clBass[pg][k].load() == 0) found[pg] = k;
                            }
                }
                if (chord.empty()) loopAnchor = 0;
                for (int pg = 0; pg < PAGES; ++pg)
                {
                    const int first = pg * SCENES, before = playingLoop[pg];
                    const bool own = loops[pg][now].ready.getNumSamples() > 0;
                    int want = own ? first + now : before >= 0 && before < PAGES * SCENES ? before : first + var;
                    if (chord.empty()) want = first + (own ? now : var);
                    if (machine) want = found[pg] >= 0 ? machineIndex(pg, found[pg]) : -1;
                    if (want != before)
                    {
                        loopSounded[pg] = false;
                        if (!chord.empty() && before >= 0) { loopAnchor = loopStart = origin; loopGain[pg] = 0; }   // start the new loop from its top
                        playingLoop[pg] = want;
                    }
                    if (want < 0) loopGain[pg] = 0;
                }
            }
            for (int pg = 0; pg < PAGES; ++pg)
            {
                const int playingNow = playingLoop[pg];
                shownLoop[pg] = chord.empty() ? -1 : playingNow;
                // a loop with a set length starts from its top with the chord or the section, plays, and ends
                if (const bool sounding = !chord.empty(); sounding && (!loopSounded[pg] || loopScene[pg] != scene.load() || p < loopBegan[pg] - 0.001))
                { loopBegan[pg] = p; loopScene[pg] = scene.load(); loopSounded[pg] = true; }
                else if (!sounding) loopSounded[pg] = false;
                const bool fromMachine = playingNow >= PAGES * SCENES;
                loopGain[pg] += (((fromMachine ? audible(P_CL) : loopOn) && !chord.empty() ? 1.0f : 0.0f) - loopGain[pg]) * 0.004f;
                const int loopLen = loopLock.isLocked() && playingNow >= 0 ? loopAt(playingNow).ready.getNumSamples() : 0;
                if (loopLen <= 0 || loopGain[pg] <= 0.001f) continue;
                auto& track = loopAt(playingNow);
                const double beats = track.beats.load();
                const double total = lengthQuarters(track.playLen.load(), beat, bar), elapsed = p - loopBegan[pg];
                double phase = std::fmod(total > 0 || (fromMachine && !clSync.load()) ? elapsed : playing ? p - loopAnchor : p - loopStart, beats) / beats;
                if (phase < 0) phase += 1.0;
                const double x = phase * loopLen; const int k = (int) x % loopLen; const float f = (float) (x - std::floor(x));
                const float g = loopGain[pg] * 0.8f * (total > 0 ? (float) jlimit(0.0, 1.0, (total - elapsed) / 0.02) : 1.0f);
                for (int c = 0; c < 2; ++c)
                    desk.part[fromMachine ? P_CL : P_LOOP].addSample(c, i, g * (track.ready.getSample(c, k) * (1 - f) + track.ready.getSample(c, (k + 1) % loopLen) * f));
            }
            if (const int pk = previewLoop.load(); pk != previewWas) { previewWas = pk; previewPos = 0; }
            if (previewWas >= 0 && loopLock.isLocked())
                if (const auto& ready = chordAt(previewWas).ready; ready.getNumSamples() > 0)
                {
                    previewPos %= ready.getNumSamples();
                    for (int c = 0; c < 2; ++c) desk.part[P_CL].addSample(c, i, 0.8f * ready.getSample(c, previewPos));
                    previewAt = previewPos++ / (float) ready.getNumSamples();
                }
            followScene(run.load() || !chord.empty());
            {
                const bool rolling = playing || run.load() || !chord.empty();
                if (!rolling) songFrom = -1; else if (songFrom < 0) songFrom = origin;
                samples.clock.grid = rolling ? jmax(0.0, p - origin) : -1.0;
                samples.clock.song = rolling ? jmax(0.0, p - songFrom) : -1.0;
            }
            if (sampleLock.isLocked() && (loopOn || samples.slot[SampleBank::SLOTS].playing.load() || samples.slot[SampleBank::SLOTS].command.load())) samples.render(desk.part[P_LOOP], i, sampleRate);
            if (kitLock.isLocked()) kit.render(desk.part[P_DRUM], i, sampleRate);
            if (i == 0) desk.beat = run.load() || !chord.empty() ? p - origin : p;
            float left[PARTS], right[PARTS];
            synth.render(left, right, i);
            for (int part = 0; part < PARTS; ++part) { desk.part[part].addSample(0, i, left[part]); desk.part[part].addSample(1, i, right[part]); }

            if (chord.empty()) { playStep = -1; playSlot = -1; lastChordKey = -1; rollTick = -1; rollAt = -1.0; riffStop(out, i); continue; }
            if (const SpinLock::ScopedTryLockType rl(rollLock); rl.isLocked() && p >= origin)
            {
                const double loop = rollBars.load() * barQuarters(), rel = p - origin;
                rollAt = std::fmod(rel, loop);
                if (const long long tick = (long long) (rel * 96.0); tick != rollTick)
                {
                    rollTick = tick;
                    if (audible(P_ROLL))
                    {
                        const long long at = tick % jmax(1LL, (long long) std::llround(loop * 96.0));
                        int id, sel, slot; currentChord(id, sel, slot);
                        const int root = rollFollow.load() ? (id / 6 > 7 ? id / 6 - 12 : id / 6) : 0;
                        emitPart = P_ROLL; emitArt = 1; emitStrum = false;
                        for (auto& n : rollNotes[scene.load()])
                            if (!n.mute && n.start < loop && (long long) std::llround(n.start * 96.0) == at) emit(n.pitch + root, 1, n.vel, p, p + n.len, 0.0);
                        emitArt = 0;
                        sendDue(out, i, p);
                    }
                }
            }
            const double rel = p - origin;
            if (rel >= 0) riffTick(out, i, p, rel);
            const auto step = stepAtTime(rel, len, shuffle);
            auto startOf = [&](long long k) { return stepStart(k, len, shuffle); };
            if (step >= 0 && step != lastStep)
            {
                lastStep = step;
                for (const int part : { (int) P_DRUM, (int) P_BASS, (int) P_GTR, (int) P_ARP })
                {
                    trigPart = part;
                    trigger(out, i, (int) (step % seqLength()), origin + startOf(step), startOf(step + 1) - startOf(step), len);
                }
                trigPart = -1;
                playStep = (int) (step % seqLength());
                sendDue(out, i, p);
            }
            if (audible(P_CHORD)) { chordStep(p, origin, bar); sendDue(out, i, p); }
        }
        midi.swapWith(out);
        renderInstruments(numSamples);
        desk.beatStep = ppqPerMs * 1000.0 / sampleRate;
        synth.runFx(desk.part, numSamples, bpm);   // the sampler layers' own effects
        desk.process(audio, bpm, pVol);
        {
            const int w = scopePos.load();
            const float* l = audio.getReadPointer(0);
            const float* r = audio.getReadPointer(audio.getNumChannels() > 1 ? 1 : 0);
            for (int i = 0; i < audio.getNumSamples(); ++i) scope[(w + i) % 2048].store(0.5f * (l[i] + r[i]), std::memory_order_relaxed);
            scopePos = (w + audio.getNumSamples()) % 2048;
        }
        recorder.write(audio);   // the click is not recorded
        {
            const int m = get("meter");
            const bool count = metronome.counting.load();
            metronome.render(audio, count ? metronome.countPos : desk.beat, desk.beatStep, 4.0 / meterDen[m], meterNum[m], sampleRate);
            if (count) metronome.countPos += audio.getNumSamples() * countStep;
            clock.bpm = bpm; clock.num = meterNum[m]; clock.den = meterDen[m]; clock.playing = run.load();
            clock.ppq += audio.getNumSamples() * desk.beatStep;
        }
    }

    AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const String getName() const override { return "VAHID Arranger"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    double getTailLengthSeconds() const override { return 6.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const String getProgramName(int) override { return {}; }
    void changeProgramName(int, const String&) override {}

    void getStateInformation(MemoryBlock& d) override
    {
        auto state = params.copyState();
        for (int i = 0; i < STEPS; ++i)
        {
            state.setProperty("m" + String(i), mask[i].load(), nullptr);
            state.setProperty("ao" + String(i), (int64) aon[i].load(), nullptr);
            state.setProperty("at" + String(i), (int64) atie[i].load(), nullptr);
            state.setProperty("am" + String(i), (int64) amute[i].load(), nullptr);
            if (i < BARS) state.setProperty("c" + String(i), barChord[i].load(), nullptr);
            state.setProperty("v" + String(i), vel[i].load(), nullptr);
            state.setProperty("t" + String(i), tie[i].load(), nullptr);
            state.setProperty("g" + String(i), gtr[i].load(), nullptr);
            state.setProperty("pn" + String(i), pan[i].load(), nullptr);
            state.setProperty("sl" + String(i), slide[i].load(), nullptr);
            state.setProperty("rp" + String(i), arep[i].load(), nullptr);
            if (i < SCENES) state.setProperty("bars" + String(i), sceneBars[i].load(), nullptr);
        }
        for (int i = 0; i < STEPS; ++i) state.setProperty("d" + String(i), (int64) drum[i].load(), nullptr);
        const int nd = drumRows.load();
        state.setProperty("drows", nd, nullptr);
        {
            const ScopedLock lock(patLock);
            state.setProperty("pats", (int) patterns.size(), nullptr);
            state.setProperty("pcur", curPattern.load(), nullptr);
            auto now = std::make_unique<Pattern>(); capture(*now);
            for (int i = 0; i < (int) patterns.size(); ++i)
                state.setProperty("pat" + String(i), encode(i == curPattern.load() ? *now : patterns[(size_t) i], nd), nullptr);
        }
        for (int r = 0; r < nd; ++r) state.setProperty("dn" + String(r), drumNote[r].load(), nullptr);
        for (int r = 0; r < nd; ++r)
        { StringArray v; for (auto& x : dvel[r]) v.add(String(x.load())); state.setProperty("dv" + String(r), v.joinIntoString(" "), nullptr); }
        for (int n = 1; n < 5; ++n) for (int r = 0; r < nd; ++r)
        { StringArray v; for (int i = 0; i < STEPS; ++i) v.add(String(lane(n, r, i).load())); state.setProperty("l" + String(n) + "_" + String(r), v.joinIntoString(" "), nullptr); }
        state.setProperty("dmute", (int64) dmute.load(), nullptr); state.setProperty("dsolo", (int64) dsolo.load(), nullptr);
        state.setProperty("gName", gName, nullptr);
        state.setProperty("setName", setName, nullptr);
        state.setProperty("transpose", transpose.load(), nullptr);
        {
            StringArray keys; for (auto& k : synth.scale) keys.add(String(k.load()));
            state.setProperty("scale", keys.joinIntoString(" "), nullptr);
            for (int b = 0; b < Synth::SMP_COUNT; ++b) state.setProperty("ly" + String(b), synth.layers[b].load(), nullptr);
            for (int i = 0; i < Synth::SMP_TOTAL; ++i)
                if (i / Synth::SMP_COUNT < synth.layers[i % Synth::SMP_COUNT].load())
            { state.setProperty("smpf" + String(i), synth.smp[i].saveFx(), nullptr); state.setProperty("smpz" + String(i), synth.smp[i].saveZones(), nullptr); state.setProperty("smp" + String(i), synth.smp[i].files.joinIntoString("\n"), nullptr); state.setProperty("smpp" + String(i), synth.smp[i].save(), nullptr); }
        }
        state.setProperty("gCount", gCount.load(), nullptr);
        state.setProperty("gLen", gLen.load(), nullptr);
        for (int i = 0; i < STEPS; ++i) state.setProperty("p" + String(i), gPos[i].load(), nullptr);
        state.removeProperty("instDesc", nullptr); state.removeProperty("instState", nullptr);   // old single-instrument keys
        for (int i = 0; i < HOSTS; ++i)
        {
            String desc = host[i].wantedDesc, st = host[i].wantedState;
            if (auto* inst = host[i].inst.get())
            {
                MemoryBlock m; inst->getStateInformation(m); st = m.toBase64Encoding();
                if (auto dx = inst->getPluginDescription().createXml()) desc = dx->toString();
            }
            state.setProperty("instDesc" + String(i), desc, nullptr);
            state.setProperty("instState" + String(i), st, nullptr);
        }
        for (int i = 0; i < PARTS; ++i)
        {
            state.setProperty("mx" + String(i), (pMute[i] ? 1 : 0) + (pSolo[i] ? 2 : 0) + (pSynth[i] ? 4 : 0), nullptr);
            state.setProperty("mv" + String(i), pVol[i].load(), nullptr);
        }
        for (int i = 0; i < BSTEPS; ++i)
        {
            state.setProperty("b" + String(i), bass[i].load() + 100 * btie[i].load(), nullptr);
            state.setProperty("bf" + String(i), boff[i].load() + 1000 * btrim[i].load(), nullptr);
            state.setProperty("bx" + String(i), String(bart[i].load()) + " " + String(bslide[i].load()) + " " + String(bvel[i].load()) + " " + String(bpan[i].load()), nullptr);
        }
        state.setProperty("bfollow", bassFollow.load(), nullptr); state.setProperty("chmode", chordMode.load(), nullptr);
        state.setProperty("desk", desk.save(), nullptr);
        state.setProperty("inserts", desk.saveRack(), nullptr);
        state.setProperty("bpm", userBpm.load(), nullptr); state.setProperty("metro", metronome.on.load(), nullptr);
        state.setProperty("countIn", metronome.countIn.load(), nullptr); state.setProperty("metroVol", metronome.volume.load(), nullptr);
        state.setProperty("leadSlot", leadSlot.load(), nullptr);
        for (int i = 0; i < LEADS; ++i) { state.setProperty("ls" + String(i), leadSound[i].load(), nullptr); state.setProperty("lv" + String(i), leadVol[i].load(), nullptr); state.setProperty("lo" + String(i), leadOct[i].load(), nullptr); }
        state.setProperty("splitOn", splitOn.load(), nullptr); state.setProperty("splitNote", splitNote.load(), nullptr);
        for (int i = 0; i < SampleBank::SLOTS; ++i)
        {
            state.setProperty("smp" + String(i), samples.slot[i].path, nullptr);
            state.setProperty("smm" + String(i), samples.slot[i].mode.load(), nullptr);
            state.setProperty("smv" + String(i), samples.slot[i].volume.load(), nullptr);
            state.setProperty("sme" + String(i), samples.slot[i].ed.save(), nullptr);
        }
        {
            const ScopedLock lock(patLock);
            state.setProperty("scene", scene.load(), nullptr);
            for (int k = 0; k < SCENES; ++k)
                state.setProperty("sc" + String(k), k == scene.load() ? String() : encodeScene(scenes[k]), nullptr);
        }
        state.removeProperty("loopFile", nullptr); state.removeProperty("loopBeats", nullptr);   // old single loop
        auto saveLoop = [&state](LoopTrack& l, const String& k)
        {
            state.setProperty("lp" + k, l.path, nullptr); state.setProperty("lb" + k, l.beats.load(), nullptr);
            state.setProperty("le" + k, StringArray { String(l.start.load()), String(l.end.load()), String(l.gain.load()), String(l.pitch.load()), String(l.reverse.load()), String(l.warp.load()), String(l.fileBpm.load()), String(l.playLen.load()), String(l.pan.load()) }.joinIntoString(" "), nullptr);
            state.setProperty("lw" + k, l.saveMarks(), nullptr);
        };
        for (int pg = 0; pg < PAGES; ++pg)
        {
            const String at = pg == 0 ? String() : "g" + String(pg) + "_";
            for (int k = 0; k < SCENES; ++k) saveLoop(loops[pg][k], at + String(k));
            for (int k = 0; k < CLOOPS; ++k)
            {
                saveLoop(chordLoops[pg][k], at + "c" + String(k));
                state.setProperty("cc" + at + String(k), clChord[pg][k].load(), nullptr); state.setProperty("cs" + at + String(k), clBass[pg][k].load(), nullptr);
            }
        }
        {
            const SpinLock::ScopedLockType l(rollLock);
            for (int k = 0; k < SCENES; ++k)
            {
                String t; for (auto& n : rollNotes[k]) t << n.start << ':' << n.len << ':' << n.pitch << ':' << n.vel << ':' << (int) n.mute << ' ';
                state.setProperty("roll" + String(k), t, nullptr);
                String r, u, c;
                for (auto& n : riff[k]) r << n.at << ':' << n.len << ':' << n.lane << ':' << n.pitch << ':' << n.vel << ':' << n.kind << ':' << n.legato << ':' << (int) n.mute << ':' << n.bend[0] << ':' << n.bend[1] << ':' << n.bend[2] << ':' << n.bend[3] << ':' << n.bend[4] << ':' << n.vib << ':' << n.rate << ' ';
                for (auto& m : riffAuto[k]) u << m.at << ':' << m.type << ':' << m.value << ' ';
                for (auto& x : riffChord[k]) c << x.load() << ' ';
                state.setProperty("rf" + String(k), r, nullptr); state.setProperty("rplay", riffPlay.load(), nullptr); state.setProperty("rfol", riffFollow.load(), nullptr); state.setProperty("rhome", riffHome.load(), nullptr); state.setProperty("rhum", String(riffHum[0].load()) + " " + String(riffHum[1].load()) + " " + String(riffHum[2].load()) + " " + String(riffHum[3].load()) + " " + String(riffRange.load()), nullptr); state.setProperty("ra" + String(k), u, nullptr); state.setProperty("rc" + String(k), c, nullptr);
            }
            state.setProperty("rollbars", rollBars.load(), nullptr); state.setProperty("rollfollow", rollFollow.load(), nullptr);
        }
        state.setProperty("clsync", clSync.load(), nullptr); state.setProperty("hostv", 2, nullptr);
        storeKnobs();
        StringArray sv;
        for (int i = 0; i <= PARTS; ++i) { sv.add(String(secLen[i].load())); sv.add(String(secOct[i].load())); sv.add(String(secGate[i].load())); }
        state.setProperty("secLive", sv.joinIntoString(" "), nullptr);
        for (int i = 0; i < DrumKit::PADS; ++i)
        {
            auto& p = kit.pad[i]; const String n(i);
            state.setProperty("kp" + n, p.path, nullptr); state.setProperty("ke" + n, p.ed.save(), nullptr);
            state.setProperty("kv" + n, p.volume.load(), nullptr); state.setProperty("km" + n, kit.mute[i].load(), nullptr);
        }
        state.setProperty("kitVel", 2, nullptr);
        if (auto x = state.createXml()) copyXmlToBinary(*x, d);
    }
    bool editorMade = false;
    void setStateInformation(const void* data, int size) override
    {
        if (wrapperType == wrapperType_Standalone && !editorMade) return;   // start empty
        if (auto x = getXmlFromBinary(data, size))
        {
            auto state = ValueTree::fromXml(*x);
            for (int i = 0; i < STEPS; ++i)
            {
                mask[i] = (int) state.getProperty("m" + String(i), 0);
                aon[i] = (uint64) (int64) state.getProperty("ao" + String(i), (int64) bit(24));   // older presets: plain arp
                atie[i] = (uint64) (int64) state.getProperty("at" + String(i), 0);
                amute[i] = (uint64) (int64) state.getProperty("am" + String(i), 0);
                if (i < BARS) barChord[i] = (int) state.getProperty("c" + String(i), 0);
                vel[i] = (int) state.getProperty("v" + String(i), 100);
                tie[i] = (int) state.getProperty("t" + String(i), 0);
                gtr[i] = (int) state.getProperty("g" + String(i), 0);
                pan[i] = (int) state.getProperty("pn" + String(i), 64);
                slide[i] = (int) state.getProperty("sl" + String(i), 0);
                arep[i] = jlimit(1, 4, (int) state.getProperty("rp" + String(i), 1));
                if (i < SCENES) sceneBars[i] = (int) state.getProperty("bars" + String(i), 0);
            }
            for (int i = 0; i < STEPS; ++i) drum[i] = (uint64) (int64) state.getProperty("d" + String(i), 0);
            // presets saved before editable rows had 18 rows from note 36
            drumRows = jlimit(1, DRUMS, (int) state.getProperty("drows", 18));
            for (int r = 0; r < DRUMS; ++r) drumNote[r] = jlimit(0, 127, (int) state.getProperty("dn" + String(r), jmin(127, 36 + r)));
            for (int r = 0; r < DRUMS; ++r)
            {
                auto v = StringArray::fromTokens(state.getProperty("dv" + String(r)).toString(), false);
                for (int i = 0; i < STEPS; ++i) dvel[r][i] = i < v.size() ? v[i].getIntValue() : 100;
            }
            for (int n = 1; n < 5; ++n) for (int r = 0; r < DRUMS; ++r)
            {
                auto v = StringArray::fromTokens(state.getProperty("l" + String(n) + "_" + String(r)).toString(), false);
                for (int i = 0; i < STEPS; ++i) lane(n, r, i) = i < v.size() ? v[i].getIntValue() : laneDef[n];
            }
            {
                const ScopedLock lock(patLock);
                const int count = jlimit(1, MAXPAT, (int) state.getProperty("pats", 1));
                patterns.assign((size_t) count, Pattern());
                curPattern = jlimit(0, count - 1, (int) state.getProperty("pcur", 0));
                for (int i = 0; i < count; ++i) decode(state.getProperty("pat" + String(i)).toString(), patterns[(size_t) i], drumRows.load());
                if (state.hasProperty("pats")) apply(patterns[(size_t) curPattern.load()]);
            }
            dmute = (uint64) (int64) state.getProperty("dmute", 0); dsolo = (uint64) (int64) state.getProperty("dsolo", 0);
            gName = state.getProperty("gName").toString();
            setName = state.getProperty("setName").toString();
            transpose = jlimit(-12, 12, (int) state.getProperty("transpose", 0));
            {
                const auto keys = StringArray::fromTokens(state.getProperty("scale").toString(), false);
                for (int i = 0; i < 12; ++i) synth.scale[i] = i < keys.size() ? jlimit(-50, 50, keys[i].getIntValue()) : 0;
                // the first versions had one sampler for all leads: it goes to the selected lead sound
                const bool oneLead = !state.hasProperty("smp" + String((int) PARTS)) && state.getProperty("smp" + String((int) P_SOLO)).toString().isNotEmpty();
                const int oldLead = jlimit(0, LEADS - 1, (int) state.getProperty("leadSlot", 0));
                if (state.hasProperty("smp0"))
                    for (int b = 0; b < Synth::SMP_COUNT; ++b) synth.layers[b] = jlimit(1, (int) Synth::LAYERS, (int) state.getProperty("ly" + String(b), 1));
                for (int i = 0; i < Synth::SMP_TOTAL; ++i)
                {
                    const int from = oneLead && i == PARTS + oldLead ? (int) P_SOLO : i;
                    if (!state.hasProperty("smp" + String(from)))   // older files keep the loaded samples
                    {
                        if (i >= Synth::SMP_COUNT && state.hasProperty("smp0")) synth.smp[i].reset();   // a layer this project doesn't have
                        continue;
                    }
                    const auto files = StringArray::fromLines(state.getProperty("smp" + String(from)).toString().trim());
                    synth.smp[i].restore(state.getProperty("smpp" + String(from)).toString());
                    if (files.joinIntoString("\n") != synth.smp[i].files.joinIntoString("\n")) synth.smp[i].load(files);
                    synth.smp[i].restoreZones(state.getProperty("smpz" + String(from)).toString());
                    synth.smp[i].restoreFx(state.getProperty("smpf" + String(from)).toString(), synth.sr, synth.block);
                }
            }
            gLen = (double) state.getProperty("gLen", 4.0);
            for (int i = 0; i < STEPS; ++i) gPos[i] = (double) state.getProperty("p" + String(i), 0.0);
            gCount = (int) state.getProperty("gCount", 0);
            params.replaceState(state);
            {
                const auto sv = StringArray::fromTokens(state.getProperty("secLive").toString(), false);
                const int have = sv.size() / 3;
                for (int i = 0; i <= PARTS; ++i)
                {
                    const bool own = i < have;
                    const bool fixed = i == P_CHORD || i == P_BASS;
                    secLen[i] = own ? sv[3 * i].getIntValue() : get("length");
                    secOct[i] = own ? sv[3 * i + 1].getIntValue() : fixed ? 3 : get("baseoct");
                    secGate[i] = own ? sv[3 * i + 2].getIntValue() : fixed ? 80 : get("gate");
                }
                knobSec = jlimit(0, (int) PARTS, get("section"));
            }
            {
                const SpinLock::ScopedLockType l(rollLock);
                rollBars = jlimit(1, 16, (int) state.getProperty("rollbars", 4)); rollFollow = (bool) state.getProperty("rollfollow", false);
                for (int k = 0; k < SCENES; ++k)
                {
                    {
                        const SpinLock::ScopedLockType rl(riffLock);
                        riff[k].clear(); riffAuto[k].clear();
                        for (auto& t : StringArray::fromTokens(state.getProperty("rf" + String(k)).toString(), false))
                            if (const auto f = StringArray::fromTokens(t, ":", ""); f.size() >= 8)
                            {
                                riff[k].push_back({ f[0].getDoubleValue(), f[1].getDoubleValue(), jlimit(0, 7, f[2].getIntValue()), f[3].getIntValue(), f[4].getIntValue(), f[5].getIntValue(), f[6].getIntValue(), f[7].getIntValue() != 0, false });
                                if (f.size() == 15) { auto& n = riff[k].back(); for (int j = 0; j < 5; ++j) n.bend[j] = f[8 + j].getIntValue(); n.vib = f[13].getIntValue(); n.rate = f[14].getIntValue(); }
                            }
                        for (auto& t : StringArray::fromTokens(state.getProperty("ra" + String(k)).toString(), false))
                            if (const auto f = StringArray::fromTokens(t, ":", ""); f.size() == 3) riffAuto[k].push_back({ f[0].getDoubleValue(), f[1].getIntValue(), f[2].getIntValue() });
                        const auto c = StringArray::fromTokens(state.getProperty("rc" + String(k)).toString(), false);
                        for (int b = 0; b < 32; ++b) riffChord[k][b] = c[b].getIntValue();
                    }
                    const auto hv = StringArray::fromTokens(state.getProperty("rhum", "0 8 12 0 2").toString(), false);
                    for (int j = 0; j < 4; ++j) riffHum[j] = hv[j].getIntValue();
                    riffRange = jmax(1, hv[4].getIntValue());
                    bool any = false; for (auto& v : riff) any = any || !v.empty();
                    riffPlay = (bool) state.getProperty("rplay", any); riffHome = (int) state.getProperty("rhome", 0); riffFollow = (bool) state.getProperty("rfol", true);
                    rollNotes[k].clear();
                    for (auto& t : StringArray::fromTokens(state.getProperty("roll" + String(k)).toString(), false))
                        if (const auto f = StringArray::fromTokens(t, ":", ""); f.size() == 5)
                            rollNotes[k].push_back({ f[0].getDoubleValue(), f[1].getDoubleValue(), f[2].getIntValue(), f[3].getIntValue(), f[4].getIntValue() != 0, false });
                }
            }
            clSync = (bool) state.getProperty("clsync", true);
            const int saved = jlimit(0, PARTS - 1, get("section"));
            const bool external = state.getProperty("instDesc").toString().isNotEmpty();
            for (int i = 0; i < PARTS; ++i)
            {   // presets without a mixer: only the saved section plays, as before
                const int def = i == P_SOLO || i >= P_CL ? 4 : (i == saved ? 0 : 1) + (i == saved && external ? 0 : 4);
                const int f = (int) state.getProperty("mx" + String(i), def);
                pMute[i] = (f & 1) != 0; pSolo[i] = (f & 2) != 0; pSynth[i] = (f & 4) != 0;
                pVol[i] = jlimit(0, 100, (int) state.getProperty("mv" + String(i), 80));
            }
            for (int i = 0; i < BSTEPS; ++i)
            {
                const int b = (int) state.getProperty("b" + String(i), 0); bass[i] = b % 100; btie[i] = b / 100;
                const int fine = (int) state.getProperty("bf" + String(i), 0); boff[i] = fine % 1000; btrim[i] = fine / 1000;
                const auto x = StringArray::fromTokens(state.getProperty("bx" + String(i)).toString(), false);
                const bool has = x.size() == 4;
                bart[i] = has ? x[0].getIntValue() : 0; bslide[i] = has ? x[1].getIntValue() : 0;
                bvel[i] = has ? x[2].getIntValue() : (int) state.getProperty("v" + String(i), 100); bpan[i] = has ? x[3].getIntValue() : 64;
            }
            bassFollow = (bool) state.getProperty("bfollow", true); chordMode = (int) state.getProperty("chmode", 0);
            {
                auto knobs = StringArray::fromTokens(state.getProperty("desk").toString(), false), inserts = StringArray::fromTokens(state.getProperty("inserts").toString(), false);
                if (!state.hasProperty("hostv"))   // make room for the two new strips
                {
                    if (knobs.size() >= 8 * KNOBS) for (int i = 0; i < 2 * KNOBS; ++i) knobs.insert(P_CL * KNOBS, "0");
                    const int strip = SLOTS_FX * 5;
                    if (inserts.size() >= 10 * strip) for (int i = 0; i < 2 * strip; ++i) inserts.insert(P_CL * strip, "0");
                }
                desk.restore(knobs.joinIntoString(" ")); desk.restoreRack(inserts.joinIntoString(" "));
            }
            userBpm = jlimit(40.0, 250.0, (double) state.getProperty("bpm", 120.0));
            metronome.on = (bool) state.getProperty("metro", false); metronome.countIn = (bool) state.getProperty("countIn", false);
            metronome.volume = jlimit(0, 100, (int) state.getProperty("metroVol", 70));
            leadSlot = jlimit(0, LEADS - 1, (int) state.getProperty("leadSlot", 0));
            for (int i = 0; i < LEADS; ++i)
            {
                leadSound[i] = jlimit(0, LEAD_TONES - 1, (int) state.getProperty("ls" + String(i), i % LEAD_TONES));
                leadVol[i] = jlimit(0, 100, (int) state.getProperty("lv" + String(i), 80));
                leadOct[i] = jlimit(-3, 3, (int) state.getProperty("lo" + String(i), 0));
            }
            if (!state.hasProperty("leadSlot")) pSynth[P_SOLO] = true;
            splitOn = (bool) state.getProperty("splitOn", true); splitNote = jlimit(0, 127, (int) state.getProperty("splitNote", 60));
            for (int i = 0; i < SampleBank::SLOTS; ++i)
            {
                samples.clear(i);
                const String file = state.getProperty("smp" + String(i)).toString();
                if (file.isNotEmpty() && !(File(file).existsAsFile() && samples.load(i, File(file)))) samples.slot[i].path = file;
                samples.slot[i].mode = jlimit(0, 2, (int) state.getProperty("smm" + String(i), 0));
                samples.slot[i].volume = jlimit(0, 100, (int) state.getProperty("smv" + String(i), 80));
                samples.slot[i].ed.restore(state.getProperty("sme" + String(i)).toString());
            }
            {   // older presets have no scenes: their notes become variation 1
                const ScopedLock lock(patLock);
                queued = -1; knobSec = -1;
                scene = jlimit(0, SCENES - 1, (int) state.getProperty("scene", S_VAR1));
                lastVar = scene >= S_VAR1 && scene < S_FILL1 ? scene.load() : S_VAR1;
                for (int k = 0; k < SCENES; ++k) decodeScene(state.getProperty("sc" + String(k)).toString(), scenes[k]);
            }
            for (int i = 0; i < DrumKit::PADS; ++i)
            {
                const String n(i), file = state.getProperty("kp" + n).toString();
                auto& p = kit.pad[i];
                SampleBank::erase(p, kit.lock); kit.solo[i] = false;
                if (file.isNotEmpty() && !(File(file).existsAsFile() && SampleBank::read(p, kit.lock, File(file), 30))) p.path = file;
                p.ed.restore(state.getProperty("ke" + n).toString());
                if ((int) state.getProperty("kitVel", 1) < 2 && p.ed.velSens.load() == 45) p.ed.velSens = 100;
                p.volume = jlimit(0, 100, (int) state.getProperty("kv" + n, 100)); kit.mute[i] = (bool) state.getProperty("km" + n, false);
            }
            auto loadLoop = [&state](LoopTrack& l, const String& k, bool oneLoop)
            {
                const String file = state.getProperty(oneLoop ? String("loopFile") : "lp" + k).toString();
                const int beats = (int) state.getProperty(oneLoop ? String("loopBeats") : "lb" + k, 0);
                if (file.isEmpty()) return;
                if (File(file).existsAsFile() && l.load(File(file))) { if (beats > 0) l.beats = beats; }
                else l.path = file;
                const auto e = StringArray::fromTokens(state.getProperty("le" + k).toString(), false);
                if (e.size() < 6) return;
                std::atomic<int>* t[] = { &l.start, &l.end, &l.gain, &l.pitch, &l.reverse, &l.warp };
                for (int j = 0; j < 6; ++j) t[j]->store(e[j].getIntValue());
                l.fileBpm = e[6].getIntValue(); l.playLen = e[7].getIntValue(); l.pan = e[8].getIntValue();
                l.restoreMarks(state.getProperty("lw" + k).toString());
                l.changed = true;
            };
            const bool oneLoop = !state.hasProperty("lp0");   // older presets had a single loop
            previewLoop = -1;
            for (int pg = 0; pg < PAGES; ++pg)
            {
                const String at = pg == 0 ? String() : "g" + String(pg) + "_";
                const bool single = oneLoop && pg == 0;
                for (int k = 0; k < SCENES; ++k)
                {
                    loops[pg][k].clear();
                    if (single && k != (int) state.getProperty("scene", S_VAR1)) continue;
                    loadLoop(loops[pg][k], at + String(k), single);
                }
                for (int k = 0; k < CLOOPS; ++k)
                {
                    chordLoops[pg][k].clear(); clChord[pg][k] = (int) state.getProperty("cc" + at + String(k), 0);
                    clBass[pg][k] = (int) state.getProperty("cs" + at + String(k), 0);
                    loadLoop(chordLoops[pg][k], at + "c" + String(k), false);
                }
            }
            for (int i = 0; i < HOSTS; ++i)
            {
                if (i == P_LOOP || i == P_CL) continue;
                const bool oldMap = !state.hasProperty("hostv");
                if (oldMap && (i == P_ROLL)) continue;
                const int key = oldMap && i >= PARTS ? i - 2 : i;
                const bool old = !state.hasProperty("instDesc0");   // one instrument: give it to the saved section
                if (old && (i != saved || !external)) continue;
                const String desc = state.getProperty(old ? String("instDesc") : "instDesc" + String(key)).toString();
                const String data = state.getProperty(old ? String("instState") : "instState" + String(key)).toString();
                removeInstrument(i);
                host[i].wantedDesc = desc; host[i].wantedState = data;
                PluginDescription pd;
                if (auto dx = parseXML(desc))
                    if (pd.loadFromXml(*dx)) loadInstrument(i, pd, data);
            }
        }
    }

private:
    struct Note { int number, channel, velocity, order = 0; };
    std::vector<Note> work;
    int orderCount = 0;
    struct Voice { int note, channel, velocity; double onAt, offAt; bool on; int part; bool strum, internal; int art, slide, pan; double from; };
    int emitPart = 0; bool emitStrum = false, emitKeySwitch = false; long long lastChordKey = -1, lastEighth = -1;
    std::vector<Note> chord, pending;
    std::vector<Voice> voices;
    bool down[128] {};
    Random random;
    double sampleRate = 44100, freeP = 0, origin = 0, lastP = 0, startAt = 0;
    long long lastStep = -1;
    int counter = 0;
    bool wasPlaying = false, porta = false, wasRunning = false;
    long long lastBarSeen = -1;
    double loopStart = 0;
    int lastId = -1;
    int lastPan = 64, panNow = 64, ccChannel = 1;

    static void remove(std::vector<Note>& v, int n)
    { v.erase(std::remove_if(v.begin(), v.end(), [n](const Note& x) { return x.number == n; }), v.end()); }
    static void add(std::vector<Note>& v, const Note& n)
    {
        remove(v, n.number); v.push_back(n);
        std::sort(v.begin(), v.end(), [](const Note& a, const Note& b) { return a.number < b.number; });
    }
    void send(MidiBuffer& out, int part, const MidiMessage& m, int i)
    {
        if (part == P_DRUM && m.isNoteOnOrOff() && kit.has(m.getNoteNumber()))   // the rack plays it, not the VST
        { if (m.isNoteOn()) kit.on(m.getNoteNumber(), m.getVelocity()); else kit.off(m.getNoteNumber()); return; }
        out.addEvent(m, i); partMidi[part].addEvent(m, i); }
    void flush(MidiBuffer& out, int i)
    {
        for (auto& v : voices) if (v.on) { if (!v.internal) send(out, v.part, MidiMessage::noteOff(v.channel, v.note), i); }
        voices.clear(); synth.releaseAll(); lastChordKey = -1;
        if (lastPan != 64) { send(out, P_ARP, MidiMessage::controllerEvent(ccChannel, 10, 64), i); lastPan = 64; }
        if (porta) { send(out, P_ARP, MidiMessage::controllerEvent(ccChannel, 65, 0), i); porta = false; }
    }
    void sendDue(MidiBuffer& out, int i, double p)
    {
        for (size_t k = 0; k < voices.size();)
        {
            auto& v = voices[k];
            if (v.on && p >= v.offAt)
            {
                if (v.internal) synth.off(v.part, v.note); else send(out, v.part, MidiMessage::noteOff(v.channel, v.note), i);
                voices.erase(voices.begin() + (long) k); continue;
            }
            if (!v.on && p >= v.onAt)
            {
                v.internal = pSynth[v.part].load() && !(v.part == P_DRUM && kit.has(v.note));
                if (v.internal) synth.on(v.part, v.note, v.velocity, v.strum, v.art, v.slide, v.from, (v.offAt - v.onAt) / jmax(1.0e-9, ppqPerMs) / 1000.0, v.pan);
                else if (const int scaled = hasInst[v.part] || (v.part == P_DRUM && kit.has(v.note)) ? v.velocity : v.velocity * pVol[v.part].load() / 80; scaled > 0)
                    send(out, v.part, MidiMessage::noteOn(v.channel, v.note, (uint8) jmin(127, scaled)), i);
                v.on = true;
            }
            ++k;
        }
    }
    double ppqPerMs = 0.002, barPpq = 4.0;
    void riffTick(MidiBuffer& out, int i, double p, double rel)
    {
        const SpinLock::ScopedTryLockType l(riffLock);
        int sc = scene.load();
        if (!l.isLocked()) return;
        if (rel < riffRel - 0.001) riffShift = 0;   // the song position was restarted
        riffRel = rel;
        if (riffSeek.exchange(false))   // jump to the cursor's bar, staying on the beat
        {
            if (riffDirty) riffStop(out, i);
            const double cue = riffCue.load(), length = riffBars.load() * barQuarters();
            riffShift = (cue < length ? cue : 0.0) - std::floor(rel / barQuarters() + 1.0e-6) * barQuarters();
            riffLast = -1;
        }
        const long long tick = (long long) (jmax(0.0, rel + riffShift) * 96.0);
        if (tick == riffLast) return;
        if (!riffPlay.load()) { if (riffDirty) riffStop(out, i); riffAt = -1.0; return; }
        if (riff[sc].empty()) sc = jlimit(0, 9, riffHome.load());
        riffLast = tick;
        if (riff[sc].empty() || !audible(P_GTR)) { riffAt = -1.0; return; }
        const double loop = riffBars.load() * barQuarters();
        const long long at = tick % jmax(1LL, (long long) std::llround(loop * 96.0));
        riffAt = at / 96.0;
        const bool real = !pSynth[P_GTR].load();   // keyswitches only go to a hosted instrument
        const int ch = partChannel[P_GTR];
        for (auto& m : riffAuto[sc])
            if ((long long) std::llround(m.at * 96.0) == at && real)
            {
                send(out, P_GTR, m.type == 0 ? MidiMessage::pitchWheel(ch, jmin(16383, m.value * 129)) : MidiMessage::controllerEvent(ch, m.type == 1 ? 1 : m.type == 3 ? 64 : 7, m.value), i);
                riffDirty = true;
            }
        emitPart = P_GTR; emitArt = 0; emitStrum = false;
        auto rnd = [this](int amount) { return (random.nextDouble() * 2 - 1) * amount; };
        auto play = [&](int note, int vel, double on, double off)   // the Riffer's own humanize
        {
            on += random.nextDouble() * riffHum[0].load() * ppqPerMs;
            off = on + jmax(0.02, (off - on) * (1.0 + rnd(riffHum[3].load()) / 100.0));
            const auto before = voices.size();
            emit(note, 1, vel, on, off, 0.0);
            if (voices.size() > before) voices.back().velocity = jlimit(1, 127, vel + roundToInt(rnd(riffHum[1].load())));
        };
        if (real)   // bend curve and vibrato of the sounding notes (the wheel is shared by all strings)
        {
            double cents = 0; bool bending = false;
            for (auto& n : riff[sc])
            {
                const double x = (at / 96.0 - n.at) / jmax(0.01, n.len);
                if (n.mute || n.lane > 5 || x < 0 || x >= 1) continue;
                if (n.vib == 0 && !(n.bend[0] | n.bend[1] | n.bend[2] | n.bend[3] | n.bend[4])) continue;
                const int k = jmin(3, (int) (x * 4)); const double f = x * 4 - k, seconds = x * n.len / jmax(1.0e-9, ppqPerMs) / 1000.0;
                cents = n.bend[k] + (n.bend[k + 1] - n.bend[k]) * f + n.vib * jmin(1.0, x * 3) * std::sin(MathConstants<double>::twoPi * n.rate / 10.0 * seconds);
                bending = true;
            }
            if (bending || riffBent)
            {
                send(out, P_GTR, MidiMessage::pitchWheel(ch, jlimit(0, 16383, 8192 + roundToInt(cents * 81.92 / jmax(1, riffRange.load())))), i);
                riffBent = bending; riffDirty = true;
            }
        }
        int live, liveSel, liveSlot; currentChord(live, liveSel, liveSlot);
        const int set = riffChord[sc][jlimit(0, 31, (int) (at / 96.0 / barQuarters()))].load();
        const int chordNow = set > 0 ? set - 1 : live;   // a chord written in the bar wins over the keyboard
        auto fit = [&](const RiffNote& n) { return riffFollow.load() ? riffSnap(n.pitch, chordNow, riffOpen[n.lane]) : n.pitch; };
        auto keySwitch = [this](int note, int velocity, double on, double off)
        { emitKeySwitch = true; emit(note, 1, velocity, on, off, 0.0); emitKeySwitch = false; };
        for (auto& n : riff[sc])
        {
            if (n.mute || n.at >= loop || (long long) std::llround(n.at * 96.0) != at) continue;
            const double off = p + n.len;
            if (n.lane < 6)
            {
                const int ks = n.kind == 2 ? 25 : n.kind == 3 ? 26 : n.kind == 4 ? 27 : 24;
                if (real && ks != riffKs) { keySwitch(ks, 100, p, p + 0.05); riffKs = ks; }
                // legato needs the note before (same string) to still sound when this one starts
                const RiffNote* next = nullptr; const RiffNote* prev = nullptr;
                for (auto& m : riff[sc])
                {
                    if (m.mute || m.lane != n.lane) continue;
                    if (m.at > n.at && (next == nullptr || m.at < next->at)) next = &m;
                    if (m.at < n.at && (prev == nullptr || m.at > prev->at)) prev = &m;
                }
                const bool tied = next != nullptr && next->legato > 0 && next->at <= n.at + n.len + 0.26;
                const bool joined = n.legato > 0 && prev != nullptr && n.at <= prev->at + prev->len + 0.26;
                if (real && n.legato > 0) keySwitch(n.legato == 1 ? 28 : 29, 100, p, off);
                else if (joined) { emitSlide = 2; emitFrom = n.legato == 1 ? fit(*prev) - fit(n) : 0; }   // built-in sound: glide, no new attack
                const double on = joined && real ? p + 0.01 : p, end = tied ? p + (next->at - n.at) + 0.12 : off;
                emitArt = n.kind == 1 ? 7 : n.kind == 2 ? 5 : n.kind == 3 ? 3 : n.kind == 4 ? 9 : 0;   // pop, harmonic, palm mute, slide in
                if (n.kind == 1) emit(fit(n), 1, 131, on, end, 0.0); else play(fit(n), jmin(126, n.vel), on, end);
                emitSlide = 0; emitFrom = 0; emitArt = 0;
            }
            else if (n.lane == 6) { if (real) keySwitch(27, n.vel, p, off); }
            else if ((n.kind >= 4 && n.kind <= 7) || (!real && n.kind < 4 && synth.smp[P_GTR].get() != nullptr))   // strokes from the chord; scratch, slap, mutes too with a sampler
            {
                int id, sel, slot; currentChord(id, sel, slot);
                if (const int c = riffChord[sc][jlimit(0, 31, (int) (at / 96.0 / barQuarters()))].load(); c > 0) id = c - 1;
                int str[6]; voiceGuitar(id, sel, get("position"), 12 * (octOf(P_GTR) + 2), str);
                const bool up = n.kind >= 4 && n.kind % 2 == 1;
                emitArt = n.kind == 0 ? 8 : n.kind == 1 ? 6 : n.kind < 4 ? 3 : up ? 2 : 1;
                double t = p;
                for (int k = 0; k < 6; ++k)
                    if (const int note = str[up ? 5 - k : k]; note >= 0) { play(note, n.vel, t, off); t += (riffHum[2].load() > 0 ? riffHum[2].load() : 10) * (n.kind >= 6 ? 1.4 : 0.7) * ppqPerMs; }
                emitArt = 0;
            }
            else if (real) keySwitch(n.kind < 4 ? 89 + n.kind : 97, n.vel, p, off);
        }
        sendDue(out, i, p);
    }
    void riffStop(MidiBuffer& out, int i)   // release pedal and bend
    {
        riffLast = -1; riffAt = -1.0; riffKs = -1;
        if (!riffDirty) return;
        riffDirty = false; riffBent = false;
        send(out, P_GTR, MidiMessage::controllerEvent(partChannel[P_GTR], 64, 0), i);
        send(out, P_GTR, MidiMessage::pitchWheel(partChannel[P_GTR], 8192), i);
    }
    void emit(int note, int channel, int velocity, double on, double off, double shared = -1.0)
    {
        if (emitPart == P_CHORD || emitPart == P_BASS || (emitPart == P_ROLL && rollFollow.load()))
        {
            note += 12 * (octOf(emitPart) - 3);
            off = on + (off - on) * jmin(1.0, gateOf(emitPart) / 80.0);
        }
        if (emitPart != P_DRUM && !emitKeySwitch) note += transpose.load();
        if (note < 0 || note > 127) return;
        const double h = shared >= 0 ? shared : get("human") * ppqPerMs * random.nextDouble();
        for (auto& old : voices) if (old.note == note && old.part == emitPart) old.offAt = jmin(old.offAt, on + h);
        ignoreUnused(channel);
        voices.push_back({ note, partChannel[emitPart], jlimit(1, 127, velocity + random.nextInt(get("humvel") + 1) - get("humvel") / 2),
                           on + h, jmax(off, on + h + 0.02), false, emitPart, emitStrum, false, emitArt, emitSlide, emitPan, emitFrom });
    }
public:
    std::atomic<int> lastGuitar { 1 };   // last played guitar chord, coded like a chord slot (default C)
    // one guitar step, shared by playback and MIDI export; strings always keep their strum order
    template <class F> void guitarStep(Random& rnd, int bits, const int* str, double time, double ring, int v, double gap, F&& note, int* art = nullptr)
    {
        auto stroke = [&](int lo, int hi, bool up, double end, int velocity, int kind)
        {
            if (art != nullptr) *art = kind;   // which recording the sampler should use
            double at = time;
            for (int k = 0; k <= hi - lo; ++k)
            {
                if (k > 0) at += gap * (1.0 + (rnd.nextDouble() * 2 - 1) * get("humsep") / 100.0);
                const int n = str[up ? hi - k : lo + k];
                if (n >= 0) note(n, velocity, at, end);
            }
        };
        for (int k = 0; k < 6; ++k)
            if (bits & (1 << k)) { int j = k; while (j < 5 && str[j] < 0) ++j; stroke(j, j, false, ring, v, 0); }
        if (bits & 128)  stroke(0, 5, false, ring, v, 1);
        if (bits & 64)   stroke(2, 5, true, ring, v * 85 / 100, 2);
        if (bits & 256)  stroke(0, 5, false, time + 0.06, v * 90 / 100, 3);
        if (bits & 512)  stroke(0, 3, false, ring, v, 1);
        if (bits & 1024) stroke(2, 5, false, ring, v * 90 / 100, 1);
        if (bits & 2048) stroke(3, 5, true, ring, v * 75 / 100, 2);
        if (bits & 4096) stroke(0, 2, true, ring, v * 80 / 100, 2);
        if (bits & 8192) stroke(2, 5, true, time + 0.06, v * 75 / 100, 4);
    }
    // the guitar pattern once per filled chord slot (in slot order), or once with the last played chord
    MidiMessageSequence guitarSequence()
    {
        std::vector<int> chords;
        for (int i = 0; i < BARS; ++i) if (barChord[i].load() > 0) chords.push_back(barChord[i].load());
        if (chords.empty()) chords.push_back(lastGuitar.load());
        Random rnd;
        const double len = speedLen[get("speed")], ms = ppqPerMs, shuffle = get("shuffle") / 100.0 * len * 0.5;
        const int steps = seqLength(), spread = get("humvel");
        const double cycle = stepStart(steps, len, shuffle);
        struct E { int note, vel; double on, off; };
        std::vector<E> ev;
        for (size_t c = 0; c < chords.size(); ++c)
        {
            int str[6];
            voiceGuitar(chords[c] % 100 - 1, chords[c] / 100, get("position"), 12 * (get("baseoct") + 2), str);
            const double base = cycle * (double) c;
            for (int s = 0; s < steps; ++s)
            {
                const int bits = gtr[s].load();
                if (bits == 0) continue;
                const double time = base + stepStart(s, len, shuffle), h = get("human") * ms * rnd.nextDouble();
                guitarStep(rnd, bits, str, time, time + get("release") * 100.0 * ms, vel[s].load(), get("strumms") * ms / 5.0,
                    [&](int note, int velocity, double on, double off)
                    {
                        if (note > 127) return;
                        const int jitter = rnd.nextInt(spread + 1) - spread / 2;
                        ev.push_back({ note, jlimit(1, 127, velocity + jitter), on + h, jmin(jmax(off, on + h + 0.02), base + cycle) });
                    });
            }
        }
        std::stable_sort(ev.begin(), ev.end(), [](const E& x, const E& y) { return x.on < y.on; });
        MidiMessageSequence seq;
        for (size_t i = 0; i < ev.size(); ++i)
        {
            double off = ev[i].off;
            for (size_t j = i + 1; j < ev.size(); ++j)
                if (ev[j].note == ev[i].note) { off = jmin(off, ev[j].on); break; }
            const double onTick = std::round(ev[i].on * 960), offTick = std::round(off * 960);
            if (offTick <= onTick) continue;
            seq.addEvent(MidiMessage::noteOn(1, ev[i].note, (uint8) ev[i].vel), onTick);
            seq.addEvent(MidiMessage::noteOff(1, ev[i].note), offTick);
        }
        return seq;
    }
    // bass or chord part as MIDI: once per filled chord slot, otherwise once with the last chord
    MidiMessageSequence backingSequence(bool isBass)
    {
        std::vector<int> ids;
        for (int k = 0; k < BARS; ++k) if (barChord[k].load() > 0) ids.push_back(barChord[k].load() % 100 - 1);
        if (ids.empty()) ids.push_back(lastGuitar.load() % 100 - 1);
        const int m = get("meter"), steps = seqLength();
        const double len = speedLen[get("speed")], shuffle = get("shuffle") / 100.0 * len * 0.5;
        const double bar = meterNum[m] * 4.0 / meterDen[m], cycle = isBass ? stepStart(steps, len, shuffle) : bar;
        MidiMessageSequence seq;
        auto add = [&](int note, int velocity, double on, double off)
        {
            seq.addEvent(MidiMessage::noteOn(1, note, (uint8) velocity), std::round(on * 960));
            seq.addEvent(MidiMessage::noteOff(1, note), std::round(off * 960) - 1);
        };
        for (size_t c = 0; c < ids.size(); ++c)
        {
            const double base = cycle * (double) c;
            if (!isBass)
            {
                int tones[4]; const int n = chordTones(ids[c], tones);
                add(36 + ids[c] / 6, 90, base, base + bar);
                for (int k = 0; k < n; ++k) add(48 + ids[c] / 6 + tones[k], 90, base, base + bar);
                continue;
            }
            for (int l = 0; l < BL; ++l) for (int st = 0; st < steps; ++st)
            {
                const int at = l * STEPS + st;
                if (bass[at].load() == 0 || btie[at].load()) continue;
                int k = 1;
                while (st + k < steps && btie[at + k].load()) ++k;
                add(bassNote(bass[at].load() - 1, ids[c], bassFollow.load()), bvel[at].load(),
                    base + stepStart(st, len, shuffle) + boff[at].load() / 1000.0 * (stepStart(st + 1, len, shuffle) - stepStart(st, len, shuffle)),
                    base + stepStart(st + k, len, shuffle) - btrim[at].load() / 1000.0 * (stepStart(st + k, len, shuffle) - stepStart(st + k - 1, len, shuffle)));
            }
        }
        return seq;
    }
private:
    // chord of the moment: newest held slot key, otherwise the held notes
    void currentChord(int& id, int& sel, int& slot) const
    {
        int pcs = 0, newest = -1;
        for (auto& c : chord) pcs |= 1 << (c.number % 12);
        id = detectChord(pcs, chord.front().number % 12); sel = 0; slot = -1;
        for (auto& c : chord)
        {
            const int k = c.number - KEY1;
            if (k >= 0 && k < BARS && barChord[k].load() > 0 && c.order > newest) { newest = c.order; slot = k; }
        }
        if (slot >= 0) { const int value = barChord[slot].load(); id = value % 100 - 1; sel = value / 100; }
    }
public:
    static int riffSnap(int pitch, int id, int open)   // nearest note of the chord that this string can reach
    {
        int t[4]; const int n = chordTones(id, t);
        for (int d = 0; d < 12; ++d)
            for (const int p : { pitch - d, pitch + d })
                for (int k = 0; k < n; ++k)
                    if (p >= open && p <= open + 22 && p % 12 == (id / 6 + t[k]) % 12) return p;
        return pitch;
    }
private:
    static int chordTones(int id, int* out)   // semitones above the root
    {
        static const int iv[6][4] = {{0,4,7,-1},{0,3,7,-1},{0,4,7,10},{0,4,7,11},{0,3,7,10},{0,5,7,-1}};
        int n = 0;
        for (int k = 0; k < 4; ++k) if (iv[id % 6][k] >= 0) out[n++] = iv[id % 6][k];
        return n;
    }
public:
    static int bassNote(int row, int id, bool follow)   // row 0..23; written in C, follows the chord
    {
        if (!follow) return 36 + row;
        const int root = id / 6, q = id % 6;
        int r = row;
        if (r % 12 == 4) r += q == 1 || q == 4 ? -1 : q == 5 ? 1 : 0;
        if (r % 12 == 11 && (q == 2 || q == 4)) --r;
        return 36 + (root > 7 ? root - 12 : root) + r;
    }
private:
    void autoChord()
    {
        int slot = -1;
        for (int k = 0; k < BARS && slot < 0; ++k) if (barChord[k].load() > 0) slot = k;
        const int id = lastId >= 0 ? lastId : slot >= 0 ? barChord[slot].load() % 100 - 1 : 0;
        if (lastId < 0 && slot >= 0) { add(chord, { KEY1 + slot, 1, 100, ++orderCount }); return; }
        int tones[4]; const int count = chordTones(id, tones);
        for (int k = 0; k < count; ++k) add(chord, { 60 + id / 6 + tones[k], 1, 100, ++orderCount });
    }
    void chordStep(double p, double from, double bar)
    {
        int id, sel, slot; currentChord(id, sel, slot);
        const int mode = chordMode.load(), v = 90;
        const double rel = jmax(0.0, p - from);
        const long long unit = (long long) std::floor(rel / (mode == 0 ? bar : 0.5) + 1.0e-6);
        const long long key = unit * 1000 + id + mode * 100;
        if (key == lastChordKey) return;
        const bool newChord = lastChordKey < 0 || lastChordKey % 1000 != id + mode * 100;
        lastChordKey = key; shownChord = id + 1;
        emitPart = P_CHORD;
        if (mode == 4) { for (auto& x : voices) if (x.part == P_CHORD) x.offAt = jmin(x.offAt, p); return; }
        if (mode == 0)   // pad: hold the chord until the bar ends
        {
            emitStrum = false;
            for (auto& x : voices) if (x.part == P_CHORD) x.offAt = jmin(x.offAt, p);
            int tones[4]; const int n = chordTones(id, tones);
            const double end = from + (unit + 1) * bar - 0.01;
            emit(36 + id / 6, 1, v, p, end, 0.0);
            for (int k = 0; k < n; ++k) emit(48 + id / 6 + tones[k], 1, v, p, end, 0.0);
            return;
        }
        static const char* pattern[] = { "D.D.D.D.", "DUDUDUDU", "D.DU.UDU" };
        const char c = pattern[jlimit(0, 2, mode - 1)][unit % 8];
        if (newChord) for (auto& x : voices) if (x.part == P_CHORD) x.offAt = jmin(x.offAt, p);
        if (c == '.') return;
        emitStrum = true;
        int str[6];
        voiceGuitar(id, sel, get("position"), 48, str);
        double at = p;
        for (int k = 0; k < 6; ++k)
        {
            const int note = str[c == 'U' ? 5 - k : k];
            if (note < 0 || (c == 'U' && k > 3)) continue;
            emit(note, 1, c == 'U' ? v * 75 / 100 : v, at, p + bar, 0.0);
            at += 10.0 * ppqPerMs;
        }
        emitStrum = false;
    }
    void trigger(MidiBuffer& out, int i, int s, double time, double stepLen, double len)
    {
        emitStrum = false;
        if (trigPart == P_DRUM && audible(P_DRUM))
        {
            emitPart = P_DRUM;
            const uint64 solo = dsolo.load(), bits = drum[s].load() & ~dmute.load() & (solo ? solo : ~(uint64) 0);
            for (int r = 0; r < drumRows.load(); ++r)
            {
                if (!(bits & bit(r)) || random.nextInt(100) >= lane(2, r, s).load()) continue;
                const int reps = lane(1, r, s).load();
                const double part = stepLen / reps, t = time + stepLen * lane(3, r, s).load() / 100.0;
                for (int k = 0; k < reps; ++k)
                    emit(drumNote[r].load(), 1, lane(0, r, s).load(), t + k * part, t + k * part + part * gateOf(P_DRUM) * lane(4, r, s).load() / 10000.0);
            }
        }
        int id, sel, slot; currentChord(id, sel, slot);
        playSlot = slot; lastId = id; shownChord = id + 1;
        if (trigPart == P_BASS && audible(P_BASS))
        {
            // notes starting on this step glide from what sounded before the step, not from each other
            const int previous = lastBass;
            int order[BL]; for (int l = 0; l < BL; ++l) order[l] = l * STEPS + s;
            std::sort(order, order + BL, [this](int x, int y) { return boff[x].load() < boff[y].load(); });   // earliest first
            for (const int at : order)
            {
                if (bass[at].load() == 0 || btie[at].load()) continue;
                emitPart = P_BASS;
                int k = 0;
                while (s + k + 1 < seqLength() && btie[at + k + 1].load()) ++k;
                const int art = bart[at].load(), slide = bslide[at].load(), pn = bpan[at].load();
                const int note = bassNote(bass[at].load() - 1, id, bassFollow.load()) + (art == 4 ? 12 : 0);
                const double late = boff[at].load() / 1000.0, on = time + late * stepLen;
                const double cutOff = btrim[at].load() / 1000.0 * (k == 0 ? stepLen : len);
                double length = jmax(0.02, stepLen * (1.0 - late) + k * len - cutOff - 0.01);
                if (art == 3 || art == 5 || art == 9 || art == 10) length = jmin(length, len * 0.45);   // dead notes are short
                int from = previous;
                if (slide == 1 || slide == 2)   // slid onto a note that is still ringing: take it over (legato)
                    for (auto& x : voices)
                        if (x.part == P_BASS && x.onAt < on - 0.01 && x.offAt > on + 0.01)
                        { from = x.note - transpose.load(); x.offAt = on + 25.0 * ppqPerMs; }
                emitArt = art; emitSlide = slide; emitPan = pn;
                emitFrom = slide == 1 || slide == 2 ? (from < 0 ? -2.0 : jlimit(-24, 24, from - note)) : slide == 3 ? -5.0 : slide == 5 ? -2.0 : slide == 6 ? 2.0 : 0.0;
                if (pn != lastBassPan && !pSynth[P_BASS]) { send(out, P_BASS, MidiMessage::controllerEvent(partChannel[P_BASS], 10, pn), i); lastBassPan = pn; }
                emit(note, 1, bvel[at].load(), on, on + length);
                lastBass = note; emitArt = emitSlide = 0; emitPan = 64; emitFrom = 0;
            }
        }
        if (trigPart == P_GTR && audible(P_GTR) && gtr[s].load() != 0 && !riffPlay.load())
        {
            emitPart = P_GTR;
            const int gv = get("sens") ? vel[s].load() * chord.front().velocity / 100 : vel[s].load();
            int str[6];
            voiceGuitar(id, sel, get("position"), 12 * (octOf(P_GTR) + 2), str);
            const double gap = get("strumms") * ppqPerMs / 5.0, ring = time + get("release") * 100.0 * ppqPerMs;
            lastGuitar = (id + 1) + 100 * sel;
            const double h = get("human") * ppqPerMs * random.nextDouble();   // one timing error for the whole step
            guitarStep(random, gtr[s].load(), str, time, ring, gv, gap, [&](int note, int velocity, double on, double end)
            { emit(note, 1, velocity, on, end, h); }, &emitArt);
            emitArt = 0;
        }
        if (trigPart != P_ARP || !audible(P_ARP)) return;
        emitPart = P_ARP;
        work = chord;
        if (slot >= 0)   // a slot key plays its chord on the arpeggiator too
        {
            int tones[4]; const int count = chordTones(id, tones);
            work.clear();
            for (int k = 0; k < count; ++k) work.push_back({ 48 + id / 6 + tones[k], chord.front().channel, chord.front().velocity, k });
        }
        const int mode = get("arpmode");
        auto byOrder = [](const Note& x, const Note& y) { return x.order < y.order; };
        if (mode == 4) std::sort(work.begin(), work.end(), byOrder);
        const int n = (int) work.size(), ch = partChannel[P_ARP];
        const int v = get("sens") ? vel[s].load() * work[0].velocity / 100 : vel[s].load();
        const double off = time + stepLen * gateOf(P_ARP) / 100.0;
        int lowest = 127;
        for (auto& x : work) lowest = jmin(lowest, x.number);
        for (auto& x : work) x.number = jlimit(0, 127, x.number + 12 * (octOf(P_ARP) + 2 - lowest / 12));
        const uint64 starts = aon[s].load() & ~atie[s].load() & ~amute[s].load();
        if (starts == 0) return;
        const int total = n * get("octaves");
        int idx = counter % total;
        if (mode == 1) idx = total - 1 - idx;
        if (mode == 2 && total > 1) { idx = counter % (2 * total - 2); if (idx >= total) idx = 2 * total - 2 - idx; }
        if (mode == 3) idx = random.nextInt(total);
        ++counter;
        const double strum = get("strum") / 100.0 * len * 0.15;
        ccChannel = ch;
        if (const int pn = pan[s].load(); pn != lastPan && !pSynth[P_ARP]) { send(out, P_ARP, MidiMessage::controllerEvent(ch, 10, pn), i); lastPan = pn; }
        if (const bool glide = slide[s].load() != 0; glide != porta)
        {
            if (glide) send(out, P_ARP, MidiMessage::controllerEvent(ch, 5, 50), i);   // portamento time
            send(out, P_ARP, MidiMessage::controllerEvent(ch, 65, glide ? 127 : 0), i); porta = glide;
        }
        int played = 0;
        for (int r = 0; r < 49; ++r)
        {
            if (!(starts & bit(r))) continue;
            int k = 0;   // long note: count tied cells
            while (s + k + 1 < seqLength() && (atie[s + k + 1].load() & aon[s + k + 1].load() & bit(r))) ++k;
            double end = off + k * len;   // a slide on the next step: overlap the notes (legato)
            if (slide[(s + k + 1) % seqLength()].load()) end = time + stepLen + k * len + (get("human") + 30) * ppqPerMs;
            const int first = mode == 5 ? 0 : idx, last = mode == 5 ? total : idx + 1;
            for (int i = first; i < last; ++i)
            {
                const Note& h = work[(size_t) (i % n)];
                const int note = h.number + 12 * (i / n) + r - 24;
                if (note < 0 || note >= 128) continue;
                const double t0 = time + strum * played++;
                const int reps = jlimit(1, 4, arep[s].load());
                if (reps == 1) emit(note, h.channel, v, t0, end);
                else for (int q = 0; q < reps; ++q) emit(note, h.channel, v, t0 + q * stepLen / reps, t0 + (q + 0.8) * stepLen / reps);
            }
        }
    }
};

static int gTheme = 2, gAccent = 6, gLang = 0;   // only Minimal remains; gAccent: green, purple, blue, rosewood, night, stage (default)
static const uint32 accents[] = { 0xff8ee6a8, 0xffb794ff, 0xff6cb6ff, 0xffff8a7a, 0xff4fd6d0, 0xff93e04c, 0xff5b8def };   // theme: 0 Neon, 1 Metric ; language: 0 English, 1 Persian
static bool gModern = false;   // Modern Dark and Modern Pro: dark palette
static bool gPro = false;      // Modern Pro: own knobs, faders, keys and Inter font
static Colour K(uint32 argb)
{
    const Colour c(argb);
    if (!gModern) return c;
    const float h = c.getHue(), s = c.getSaturation(), v = c.getBrightness(), al = c.getFloatAlpha();
    if (argb == 0xffa9a9af) return Colour(gPro ? 0xff35d6b4 : 0xff2fd3e0);   // Studio "on" fill
    if (s > 0.35f && h > 0.54f && h < 0.70f) return Colour::fromHSV(gPro ? 0.565f : 0.515f, jmin(0.84f, s + 0.2f), v, al);   // blue to electric turquoise
    if (s < 0.2f) return Colour::fromHSV(0.6f, v < 0.6f ? 0.11f : 0.03f, v < 0.3f ? v * 0.66f : v < 0.5f ? v * 0.8f : v, al);   // graphite and off-white
    return c;
}
static Colour themeBase(uint32 c)
{
    if (gTheme == 2) return Colour(c);
    if (gTheme == 0) return Colour(c);
    static const uint32 map[][2] = { {0xff060b14,0xff2b2c2e},{0xff172836,0xff404144},{0xff0a121c,0xff232426},{0xff2fc99a,0xff94a7b8},
        {0xffd8fff1,0xffc9d3dc},{0xff3ee6b0,0xff9db2c4},{0xffeef6ff,0xffe4e4e2},{0xff7d93a6,0xffa2a3a5},{0xff0a121b,0xff29292c},
        {0xff33495a,0xff6e6f73},{0xff243b4d,0xff5c5d61},{0xff122130,0xff3d3e42},{0xff264052,0xff4f5054},{0xff1a2b39,0xff343538},
        {0xff2c4456,0xff202123},{0xff0e1a25,0xff2e2f31},{0xff1a2e3c,0xff4d4e52},{0xff111f2c,0xff38393c},{0xff2a4152,0xff626367},{0xff6a7078,0xff747578} };
    for (auto& m : map) if (m[0] == c) return Colour(m[1]);
    return Colour(c);
}
static Colour th(uint32 c)
{
    const auto col = themeBase(c);
    if (gTheme == 2)   // Minimal: neutral near-black with one mint accent
    {
        if (col.getBrightness() > 0.55f && col.getSaturation() > 0.45f) return K(accents[gAccent]);
        const float v = col.getBrightness();
        const bool dark = v < 0.45f, wood = gAccent == 3;   // rosewood: warm brown surfaces, cream text
        if (gAccent == 6)   // studio: flat slate surfaces, blue accent
            return K(Colour::fromHSV(0.66f, 0.07f, dark ? v * 0.55f + 0.068f : v * 0.85f, col.getFloatAlpha()).getARGB());
        if (gAccent == 5)   // stage: graphite hardware, green LEDs
            return Colour::fromHSV(0.6f, dark ? 0.07f : 0.04f, dark ? v * 0.3f : v * 0.92f, col.getFloatAlpha());
        if (gAccent == 4)   // night: much darker surfaces, turquoise accent
            return Colour::fromHSV(0.5f, dark ? 0.18f : 0.05f, dark ? v * 0.42f : v * 0.92f, col.getFloatAlpha());
        return Colour::fromHSV(wood ? (dark ? 0.985f : 0.09f) : 0.6f, wood ? (dark ? 0.26f : 0.11f) : 0.12f,
                               dark ? v * 0.62f + 0.02f : v * 0.9f, col.getFloatAlpha());
    }
    if (gTheme == 0) return col.darker(0.15f);
    return col.getBrightness() < 0.5f ? col.darker(0.25f) : col;
}
static Colour bg, panel, line, accent, light, noteCol, text, dim;
// one colour per part: ARP, GUITAR, DRUM, CHORD, BASS, LOOP
static const uint32 partHue[] = { 0xff93e04c, 0xffffa53d, 0xffff5f63, 0xffb58cff, 0xff4fa8ff, 0xff38d6cc, 0xffffe14d, 0xff2fd6c3, 0xffff8a65 };
static void tint(Component& c, uint32 colour) { c.getProperties().set("led", (int64) colour); }
static void applyTheme()
{
    bg = th(0xff060b14); panel = th(0xff172836); line = th(0xff0a121c); accent = th(0xff2fc99a);
    light = th(0xffd8fff1); noteCol = th(0xff3ee6b0); text = th(0xffeef6ff); dim = th(0xff7d93a6);
}
static String tr(const char* en)
{
    if (gLang == 0) return en;
    static const char* t[][2] = { {"SECTION","بخش"},{"METER","میزان"},{"HOLD START","شروع"},{"QUANTIZE","کوانتایز"},{"MODE","حالت"},{"FILTER","فیلتر"},
        {"LENGTH","طول"},{"OCTAVE","اکتاو"},{"GATE","گیت"},{"STRUM","استرام"},{"SHUFFLE","شافل"},{"STRUM MS","زمان استرام"},{"HUM TIME","خطای زمان"},
        {"SEPARATION","فاصله سیم"},{"HUM VEL","خطای شدت"},{"RELEASE","رهش"},{"POSITION","پوزیشن"},{"RANGE","دامنه"},{"EMPTY","خالی"},{"HOLD","نگه‌داشتن"},{"CLEAR","پاک کردن"},
        {"1 BAR","یک میزان"},{"EXPORT MIDI","خروجی میدی"},{"IMPORT MIDI","ورود میدی"},{"LOAD PRESET","باز کردن"},{"SAVE PRESET","ذخیره"},
        {"VEL SENS","حساسیت"},{"INSTRUMENT","ساز"},{"OPEN","نمایش"},{"SCAN","اسکن"},{"SETTINGS","تنظیمات"},{"Appearance / Theme","ظاهر / تم"},{"Language","زبان"},
        {"About","درباره"},{"Software Developer:","برنامه‌نویس:"},{"Support Contact Number:","شماره پشتیبانی:"},{"Instagram","اینستاگرام"},{"Remove row","حذف ردیف"},{"+ Add row","+ افزودن ردیف"},{"Green","سبز"},{"Purple","بنفش"},{"Blue","آبی"},{"Rosewood","چوب رز"},{"Night","شب"},{"Studio","استودیو"},{"Draw","قلم"},{"Paint","پینت"},{"Select","انتخاب"},{"Mute","میوت"},{"Erase","پاک‌کن"},{"Lock","قفل"},{"Fit","اندازه"},{"Patterns","پترن‌ها"},{"MAIN","اصلی"},{"GROOVE","گرووْ"},{"ARP","آرپ"},{"GUITAR","گیتار"},{"New","جدید"},{"Duplicate","تکثیر"},{"Delete","حذف"} };
    for (auto& p : t) if (String(p[0]) == en) return String::fromUTF8(p[1]);
    return en;
}

static Font uiFont(float height, bool bold = false)   // embedded Plus Jakarta Sans, Vazirmatn for Persian
{
    #define SAHRA_FACE(n) Typeface::createSystemTypefaceFor(BinaryData::n##_ttf, BinaryData::n##_ttfSize)
    static const Typeface::Ptr faces[] = { SAHRA_FACE(regular), SAHRA_FACE(bold), SAHRA_FACE(fa), SAHRA_FACE(fabold) };
    #undef SAHRA_FACE
    static const Typeface::Ptr inter[] = { Typeface::createSystemTypefaceFor(BinaryData::inter_otf, BinaryData::inter_otfSize),
                                           Typeface::createSystemTypefaceFor(BinaryData::interbold_otf, BinaryData::interbold_otfSize) };
    if (gPro && gLang == 0) return Font(FontOptions(inter[bold ? 1 : 0]).withHeight(height * 1.06f));
    return Font(FontOptions(faces[(gLang == 1 ? 2 : 0) + (bold ? 1 : 0)]).withHeight(height * 1.06f));
}

static Font displayFont(float height)   // Unbounded: brand name and big labels
{
    static const Typeface::Ptr face = Typeface::createSystemTypefaceFor(BinaryData::display_ttf, BinaryData::display_ttfSize);
    return Font(FontOptions(face).withHeight(height));
}

static void brushed(Graphics& g, Rectangle<float> area, float alpha)   // brushed-metal grain
{
    if (gTheme == 2) return;
    static const Image grain = []
    {
        Image im(Image::ARGB, 512, 512, true); Random r(7);
        for (int y = 0; y < 512; ++y)
        {
            float v = r.nextFloat();
            for (int x = 0; x < 512; ++x)
            {
                v = jlimit(0.0f, 1.0f, v + (r.nextFloat() - 0.5f) * 0.18f);
                im.setPixelAt(x, y, (v > 0.5f ? Colours::white : Colours::black).withAlpha(std::abs(v - 0.5f)));
            }
        }
        return im;
    }();
    Graphics::ScopedSaveState keep(g);
    g.reduceClipRegion(area.toNearestInt()); g.setOpacity(alpha);
    for (float y = area.getY(); y < area.getBottom(); y += 512)
        for (float x = area.getX(); x < area.getRight(); x += 512) g.drawImageAt(grain, (int) x, (int) y);
}
static void screw(Graphics& g, float x, float y)
{
    if (gTheme == 2) return;
    g.setColour(Colours::black.withAlpha(0.6f)); g.fillEllipse(x - 4.5f, y - 3.5f, 9.0f, 9.0f);
    g.setGradientFill(ColourGradient(K(0xffa6a7aa), x - 3, y - 3, K(0xff2c2d30), x + 3, y + 3, false));
    g.fillEllipse(x - 4, y - 4, 8.0f, 8.0f);
    g.setColour(K(0xff151517)); g.drawLine(x - 2.2f, y + 1.4f, x + 2.2f, y - 1.4f, 1.3f);
}
static void woodCheek(Graphics& g, Rectangle<float> r)
{
    if (gTheme == 2) return;
    g.setGradientFill(ColourGradient(K(0xff5a3420), r.getX(), 0, K(0xff24130b), r.getRight(), 0, false));
    g.fillRect(r);
    Random rnd(3);
    for (int i = 0; i < 60; ++i)
    {
        g.setColour((i % 3 ? Colours::black : K(0xffb97a4a)).withAlpha(0.22f));
        g.fillRect(r.getX() + rnd.nextFloat() * r.getWidth(), rnd.nextFloat() * r.getHeight(), 1.0f, 30.0f + rnd.nextFloat() * 160.0f);
    }
}

struct Metal : LookAndFeel_V4
{
    Font getComboBoxFont(ComboBox&) override { return uiFont(15.0f, true); }
    Font getPopupMenuFont() override { return uiFont(15.0f); }
    Font getTextButtonFont(TextButton&, int) override { return uiFont(14.0f, true); }
    void drawButtonText(Graphics& g, TextButton& b, bool, bool) override
    {
        if (b.getProperties().contains("mini")) { g.setFont(uiFont(10.5f, true)); g.setColour(K(gAccent == 6 && b.getToggleState() ? 0xff1c1c1e : 0xffe6e8ec)); g.drawFittedText(b.getButtonText(), b.getLocalBounds().reduced(3, 2).withTrimmedTop(9).withTrimmedBottom(1), Justification::centred, 2, 0.8f); return; }
        if (b.getProperties().contains("pad")) { g.setFont(uiFont(14.0f, true)); g.setColour(K(gAccent != 6 ? 0xff2a0b00 : b.getToggleState() ? 0xff1c1c1e : 0xffb4b4ba)); g.drawFittedText(b.getButtonText(), b.getLocalBounds().reduced(3, 0), Justification::centred, 2); return; }
        const bool two = b.getButtonText().containsChar('\n');
        if (gAccent == 6)
        {
            g.setFont(uiFont(two ? 11.5f : 13.0f, true));
            g.setColour(K(b.getToggleState() ? 0xff1c1c1e : 0xffb4b4ba).withMultipliedAlpha(b.isEnabled() ? 1.0f : 0.4f));
            g.drawFittedText(b.getButtonText(), b.getLocalBounds().reduced(3, 0), Justification::centred, two ? 2 : 1);
            return;
        }
        g.setFont(uiFont(two ? 12.0f : 14.0f, true));
        g.setColour(b.findColour(b.getToggleState() ? TextButton::textColourOnId : TextButton::textColourOffId).withMultipliedAlpha(b.isEnabled() ? 1.0f : 0.4f));
        g.drawFittedText(b.getButtonText(), b.getLocalBounds().reduced(3, 0).withTrimmedTop(b.getHeight() >= 36 ? 6 : b.getProperties().contains("toplamp") ? 4 : 0), Justification::centred, two ? 2 : 1);
    }
    void drawRotarySlider(Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, Slider& sl) override
    {
        const float r = jmin(w, h) * 0.5f - 3, cx = x + w * 0.5f, cy = y + h * 0.5f - 1, a = a0 + pos * (a1 - a0);
        const bool m = gTheme != 0, off = !sl.isEnabled();
        if (off) g.beginTransparencyLayer(0.3f);
        if (gPro)   // hardware encoder: value arc, dark cap, lit pointer
        {
            Path track, arc;
            track.addCentredArc(cx, cy, r - 1, r - 1, 0, a0, a1, true);
            arc.addCentredArc(cx, cy, r - 1, r - 1, 0, a0, a, true);
            const PathStrokeType stroke(2.5f, PathStrokeType::curved, PathStrokeType::rounded);
            g.setColour(Colour(0xff34363d)); g.strokePath(track, stroke);
            g.setColour(K(accents[6])); g.strokePath(arc, stroke);
            const Rectangle<float> e(cx - r + 5, cy - r + 5, 2 * r - 10, 2 * r - 10);
            g.setGradientFill(ColourGradient(Colour(0xff32343b), cx, e.getY(), Colour(0xff1c1d22), cx, e.getBottom(), false));
            g.fillEllipse(e);
            g.setColour(Colour(0xff464952)); g.drawEllipse(e, 1.0f);
            g.setColour(K(accents[6]));
            g.drawLine(cx + std::sin(a) * r * 0.48f, cy - std::cos(a) * r * 0.48f, cx + std::sin(a) * r * 0.72f, cy - std::cos(a) * r * 0.72f, 2.5f);
            g.setColour(Colour(0xffe8e9ec)); g.setFont(uiFont(r * 0.34f, true));
            g.drawText((sl.getProperties().contains("note") ? "C" : "") + String(roundToInt(sl.getValue())), e.reduced(r * 0.25f), Justification::centred);
            if (off) g.endTransparencyLayer();
            return;
        }
        if (gAccent == 6)   // studio: flat disc, thin ring, one pointer
        {
            const Rectangle<float> e(cx - r + 2, cy - r + 2, 2 * r - 4, 2 * r - 4);
            g.setColour(K(0xff333338)); g.fillEllipse(e);
            g.setColour(K(0xff5a5a61)); g.drawEllipse(e, 2.0f);
            g.setColour(K(0xffc4c4ca));
            g.drawLine(cx + std::sin(a) * r * 0.5f, cy - std::cos(a) * r * 0.5f, cx + std::sin(a) * r * 0.82f, cy - std::cos(a) * r * 0.82f, 2.0f);
            g.setFont(uiFont(r * 0.36f, true));
            g.drawText((sl.getProperties().contains("note") ? "C" : "") + String(roundToInt(sl.getValue())), e.reduced(r * 0.3f), Justification::centred);
            if (off) g.endTransparencyLayer();
            return;
        }
        auto disc = [&](float rad, float dy) { return Rectangle<float>(cx - rad, cy - rad + dy, 2 * rad, 2 * rad); };
        auto ball = [&](Rectangle<float> e, Colour hi, Colour lo)   // lit from the upper left
        {
            g.setGradientFill(ColourGradient(hi, e.getX() + e.getWidth() * 0.32f, e.getY() + e.getHeight() * 0.25f,
                                             lo, e.getRight(), e.getBottom(), true));
            g.fillEllipse(e);
        };
        const float body = r - 2.0f;
        for (int i = 5; i > 0; --i) { g.setColour(Colours::black.withAlpha(0.14f)); g.fillEllipse(disc(body + i * 0.7f, 2.0f + i)); }
        g.setColour(K(0xff08090a)); g.fillEllipse(disc(body, 0));
        ball(disc(body - 2.5f, 0), K(0xff6a707b), K(0xff101216));
        ball(disc(body * 0.74f, 0), K(0xff454a54), K(0xff17191e));
        g.setColour(Colours::white.withAlpha(0.14f)); g.drawEllipse(disc(body - 2.5f, 0), 1.0f);
        g.setColour(Colours::white);
        g.drawLine(cx + std::sin(a) * body * 0.55f, cy - std::cos(a) * body * 0.55f,
                   cx + std::sin(a) * body * 0.9f, cy - std::cos(a) * body * 0.9f, 3.0f);
        g.setFont(uiFont(body * 0.4f, true));
        g.drawText((sl.getProperties().contains("note") ? "C" : "") + String(roundToInt(sl.getValue())), disc(body * 0.6f, 0), Justification::centred);
        if (off) g.endTransparencyLayer();
    }
    void drawLinearSlider(Graphics& g, int x, int y, int w, int h, float pos, float lo, float hi, Slider::SliderStyle style, Slider& sl) override
    {
        if (style != Slider::LinearVertical) { LookAndFeel_V4::drawLinearSlider(g, x, y, w, h, pos, lo, hi, style, sl); return; }
        const float cx = x + w * 0.5f;
        if (gPro)   // slim track, rectangular hardware cap
        {
            const float cy = jlimit((float) y + 12, (float) (y + h - 12), pos);
            g.setColour(Colour(0xff0d0e11)); g.fillRoundedRectangle(cx - 2, (float) y, 4.0f, (float) h, 2.0f);
            g.setColour(K(accents[6])); g.fillRoundedRectangle(cx - 1.5f, cy, 3.0f, y + h - cy, 1.5f);
            g.setColour(Colour(0xff3a3d45)); g.fillRoundedRectangle(cx - 11, cy - 11, 22.0f, 22.0f, 4.0f);
            g.setColour(Colour(0xff5a5e69)); g.drawRoundedRectangle(cx - 11, cy - 11, 22.0f, 22.0f, 4.0f, 1.0f);
            g.setColour(K(accents[6])); g.fillRect(cx - 8, cy - 1, 16.0f, 2.0f);
            return;
        }
        if (gAccent == 6)   // studio: thin blue track, round grey cap
        {
            const float cy = jlimit((float) y + 11, (float) (y + h - 11), pos);
            g.setColour(K(0xff222225)); g.fillRoundedRectangle(cx - 2, (float) y, 4.0f, (float) h, 2.0f);
            g.setColour(K(accents[6])); g.fillRoundedRectangle(cx - 1.5f, cy, 3.0f, y + h - cy, 1.5f);
            g.setColour(K(0xff6a6a72)); for (int i = 0; i <= 6; ++i) g.fillRect(cx + 11, y + h * i / 6.0f, 3.0f, 1.0f);
            g.setColour(K(0xff5c5c63)); g.fillRoundedRectangle(cx - 9, cy - 13, 18.0f, 26.0f, 8.0f);
            g.setColour(K(0xffe4e4e8)); g.fillRect(cx - 6, cy - 1, 12.0f, 2.0f);
            return;
        }
        g.setColour(K(0xff020203)); g.fillRoundedRectangle(cx - 3, (float) y, 6.0f, (float) h, 3.0f);
        g.setColour(Colours::white.withAlpha(0.2f)); g.drawRoundedRectangle(cx - 3.5f, y - 0.5f, 7.0f, h + 1.0f, 3.5f, 1.0f);
        for (int i = 0; i <= 8; ++i) g.fillRect(cx - 11, y + h * i / 8.0f, 5.0f, 1.0f);
        const Rectangle<float> cap(cx - 11, jlimit((float) y, (float) (y + h - 30), pos - 15), 22, 30);
        g.setColour(sl.findColour(Slider::thumbColourId)); g.fillRoundedRectangle(cx - 2, cap.getCentreY(), 4.0f, (float) (y + h) - cap.getCentreY(), 2.0f);
        g.setColour(Colours::black.withAlpha(0.6f)); g.fillRoundedRectangle(cap.translated(3, 5), 4.0f);
        g.setGradientFill(ColourGradient(K(0xfff4f6f9), 0, cap.getY(), K(0xff555a63), 0, cap.getBottom(), false));
        g.fillRoundedRectangle(cap, 4.0f);
        g.setGradientFill(ColourGradient(K(0xff676c75), 0, cap.getCentreY() - 6, K(0xffeef0f3), 0, cap.getCentreY() + 6, false));
        g.fillRect(cap.reduced(2, 9));
        g.setColour(K(0xff0c0d0f)); g.fillRect(cap.getX() + 2, cap.getCentreY() - 1, cap.getWidth() - 4, 2.0f);
    }
    void drawButtonBackground(Graphics& g, Button& b, const Colour&, bool over, bool down) override
    {
        auto r = b.getLocalBounds().toFloat().reduced(1.5f);
        if (b.getProperties().contains("pad"))   // big illuminated pad
        {
            const bool lit = b.getToggleState() || down;
            if (gAccent == 6) { g.setColour(K(lit ? 0xff5b8def : over ? 0xff3d3d43 : 0xff333338)); g.fillRoundedRectangle(r, 4.0f); return; }
            g.setColour(Colours::black.withAlpha(0.7f)); g.fillRoundedRectangle(r.translated(0, 1.5f), 8.0f);
            g.setGradientFill(ColourGradient(K(lit ? 0xffffe0b0 : 0xffd9602a), 0, r.getY(), K(lit ? 0xffff6a1f : 0xff6e1f0a), 0, r.getBottom(), false));
            g.fillRoundedRectangle(r.reduced(0, 1), 8.0f);
            g.setGradientFill(ColourGradient(K(lit ? 0xfffff0c0 : 0xffff9a4d), r.getCentreX(), r.getCentreY(), K(lit ? 0xffff7a22 : 0xffb8370f), r.getX(), r.getY(), true));
            g.fillRoundedRectangle(r.reduced(5, 6), 6.0f);
            return;
        }
        if (gAccent == 6)   // studio: flat rounded key, light fill when on
        {
            g.setColour(b.getToggleState() ? K(0xffa9a9af) : K(down ? 0xff29292d : over ? 0xff3d3d43 : 0xff333338));
            g.fillRoundedRectangle(r, gModern ? 6.0f : 4.0f);
            g.setColour(Colours::white.withAlpha(gPro ? 0.12f : 0.05f)); g.drawRoundedRectangle(r, gModern ? 6.0f : 4.0f, 1.0f);
            return;
        }
        if (gAccent == 5)   // stage: raised hardware key with a light strip
        {
            const bool lit = b.getToggleState(), in = lit || down;
            g.setColour(Colours::black.withAlpha(0.85f)); g.fillRoundedRectangle(r.translated(0, 1.5f), 5.0f);
            const Colour face(over ? 0xff424751 : 0xff353a43);
            const auto key = r.withTrimmedBottom(in ? 1.0f : 3.0f).translated(0, in ? 1.5f : 0.0f);
            g.setGradientFill(ColourGradient(lit ? K(0xff565c67) : face.brighter(0.15f), 0, key.getY(), lit ? K(0xff2e323a) : face.darker(0.5f), 0, key.getBottom(), false));
            g.fillRoundedRectangle(key, 5.0f);
            g.setColour(Colours::white.withAlpha(0.38f)); g.fillRect(key.getX() + 4, key.getY() + 1, key.getWidth() - 8, 1.0f);
            const Colour led = b.getProperties().contains("led") ? Colour((uint32) (int64) b.getProperties()["led"]) : noteCol;
            const float lw = jlimit(8.0f, 18.0f, r.getWidth() * 0.34f), lx = r.getCentreX() - lw * 0.5f;
            if (r.getHeight() < 36.0f && !b.getProperties().contains("toplamp") && !b.getProperties().contains("mini"))   // small key: the lamp goes to the left edge, clear of the text
            {
                g.setColour(lit ? led : led.withAlpha(0.38f));
                g.fillRoundedRectangle(r.getX() + 3.0f, r.getY() + r.getHeight() * 0.22f, 2.4f, r.getHeight() * 0.56f, 1.2f);
                return;
            }
            if (lit) { g.setColour(led.withAlpha(0.28f)); g.fillRoundedRectangle(lx - 3, r.getY() + 1.0f, lw + 6, 6.0f, 3.0f); }
            g.setColour(lit ? led : led.withAlpha(0.38f));
            g.fillRoundedRectangle(lx, r.getY() + 2.8f, lw, 2.4f, 1.2f);
            return;
        }
        if (gTheme == 2)
        {
            const bool sel = b.getToggleState() || down;
            g.setColour(sel ? noteCol.withAlpha(0.22f) : over ? Colours::white.withAlpha(0.09f) : Colours::white.withAlpha(0.04f));
            g.fillRoundedRectangle(r, 5.0f);
            return;
        }
        const bool on = b.getToggleState(), in = on || down;
        g.setColour(Colours::black.withAlpha(0.55f)); g.fillRoundedRectangle(r.translated(0, in ? 0.5f : 1.8f), 4.0f);
        const auto base = th(over ? 0xff264052 : 0xff1a2b39);
        g.setGradientFill(ColourGradient(in ? base.darker(0.45f) : base.brighter(0.2f), 0, r.getY(),
                                         in ? base.darker(0.15f) : base.darker(0.25f), 0, r.getBottom(), false));
        g.fillRoundedRectangle(r, 4.0f);
        g.setColour(Colours::white.withAlpha(in ? 0.05f : 0.16f));
        g.fillRect(r.getX() + 3, r.getY() + 1, r.getWidth() - 6, 1.0f);
        g.setColour(K(0xff0b0c0d)); g.drawRoundedRectangle(r, 4.0f, 1.0f);
        if (on)   // amber LED
        {
            const float cx = r.getCentreX();
            g.setColour(K(0x55ff9a2e)); g.fillRoundedRectangle(cx - 10, r.getBottom() - 6.5f, 20, 6, 3);
            g.setColour(noteCol); g.fillRoundedRectangle(cx - 7, r.getBottom() - 5, 14, 3, 1.5f);
        }
    }
};

// segmented selector bound to a choice parameter
struct Segments : Component
{
    OwnedArray<TextButton> buttons;
    std::unique_ptr<ParameterAttachment> attach;
    std::function<void()> onUser;
    TextButton pick;
    bool drop = false;
    StringArray list;
    int current = 0;
    void choose(int i) { attach->setValueAsCompleteGesture((float) i); if (onUser) onUser(); }
    void show()
    {
        PopupMenu menu;
        menu.setLookAndFeel(&getLookAndFeel());
        for (int i = 0; i < list.size(); ++i) menu.addItem(i + 1, buttons[i]->getButtonText(), true, i == current);
        menu.showMenuAsync(PopupMenu::Options().withTargetComponent(pick),
            [safe = Component::SafePointer<Segments>(this)](int id) { if (safe != nullptr && id > 0) safe->choose(id - 1); });
    }
    void refreshPick() { if (drop && current < buttons.size()) pick.setButtonText(buttons[current]->getButtonText() + String::fromUTF8("  \xe2\x96\xbe")); }
    void init(RangedAudioParameter& p, const StringArray& items)
    {
        list = items;
        if (drop) { addAndMakeVisible(pick); pick.onClick = [this] { show(); }; }
        for (int i = 0; i < items.size(); ++i)
        {
            auto* b = buttons.add(new TextButton(items[i]));
            if (drop) addChildComponent(b); else addAndMakeVisible(b);
            b->onClick = [this, i] { choose(i); };
        }
        attach = std::make_unique<ParameterAttachment>(p, [this](float v)
        { current = roundToInt(v); for (int i = 0; i < buttons.size(); ++i) buttons[i]->setToggleState(i == current, dontSendNotification); refreshPick(); });
        attach->sendInitialUpdate();
    }
    void paint(Graphics& g) override { g.setColour(th(0xff0e1a25)); g.fillRoundedRectangle(getLocalBounds().toFloat(), 6); }
    void resized() override
    {
        auto r = getLocalBounds().reduced(2);
        if (drop) { pick.setBounds(r); refreshPick(); return; }
        for (int i = 0; i < buttons.size(); ++i)
            buttons[i]->setBounds(r.removeFromLeft(r.getWidth() / (buttons.size() - i)));
    }
};

struct Roll : Component, Timer
{
    Arp& a; bool paintOn = true; int startStep = 0, startRow = 0;
    bool guitar() const { return a.get("section") == 1; }
    int rows() const { return drums() ? a.drumRows.load() : guitar() ? 14 : ROWS; }
    uint64 cell(int s) const { return drums() ? a.drum[s].load() : (uint64) (uint32) (guitar() ? a.gtr : a.mask)[s].load(); }
    void setCell(int s, uint64 v) { if (drums()) a.drum[s] = v; else (guitar() ? a.gtr : a.mask)[s] = (int) v; }
    static String noteName(int n) { return MidiMessage::getMidiNoteName(n, true, true, 3); }
    int scroll = 0;   // first visible drum row
    int visibleRows() const { return jmax(1, (getHeight() - TOP - VEL) / minRow); }
    static constexpr int minRow = 18;
    int maxScroll() const { return drums() ? jmax(0, rows() - visibleRows()) : 0; }
    float yOf(int r) const { return TOP + (drums() ? r - scroll : rows() - 1 - r) * ch(); }   // drum rows run top-down
    bool rowShown(int r) const { return !drums() || (r >= scroll && r < scroll + visibleRows()); }
    Rectangle<int> addButton() const { return { 10, 1, 88, TOP - 3 }; }

    void noteMenu(int row)   // row < 0 adds a new row
    {
        PopupMenu m;
        m.setLookAndFeel(&getLookAndFeel());
        const int current = row < 0 ? -1 : a.drumNote[row].load();
        for (int base = 0; base < 128; base += 12)
        {
            PopupMenu sub;
            for (int n = base; n < jmin(128, base + 12); ++n)
            {
                bool used = false;
                for (int r = 0; r < a.drumRows.load(); ++r) used = used || a.drumNote[r].load() == n;
                sub.addItem(n + 1, noteName(n), !used, n == current);
            }
            m.addSubMenu(noteName(base) + " - " + noteName(jmin(127, base + 11)), sub, true, nullptr,
                         current >= base && current < base + 12);
        }
        if (row >= 0) { m.addSeparator(); m.addItem(1000, tr("Remove row"), a.drumRows.load() > 1); }
        m.showMenuAsync(PopupMenu::Options(), [safe = Component::SafePointer<Roll>(this), row](int id)
        {
            if (safe == nullptr || id == 0) return;
            auto& p = safe->a;
            if (id == 1000) { p.removeDrumRow(row); safe->sel = jlimit(0, p.drumRows.load() - 1, safe->sel); }
            else if (row >= 0) p.drumNote[row] = id - 1;
            else { const int r = p.addDrumRow(id - 1); if (r >= 0) { safe->sel = r; safe->scroll = DRUMS; } }
            safe->repaint();
        });
    }
    void addNextRow()   // the + button: one note above the last row
    {
        auto used = [this](int n) { for (int r = 0; r < a.drumRows.load(); ++r) if (a.drumNote[r].load() == n) return true; return false; };
        int n = (a.drumNote[a.drumRows.load() - 1].load() + 1) % 128;
        for (int i = 0; i < 128 && used(n); ++i) n = (n + 1) % 128;
        const int r = a.addDrumRow(n);
        if (r >= 0) { sel = r; scroll = DRUMS; }
        repaint();
    }
    void mouseWheelMove(const MouseEvent& e, const MouseWheelDetails& d) override
    {
        if (!drums() || d.deltaY == 0) return Component::mouseWheelMove(e, d);
        scroll = jlimit(0, maxScroll(), scroll + (d.deltaY < 0 ? 1 : -1));
        repaint();
    }
    String name(int r) const
    {
        if (drums()) return noteName(a.drumNote[r].load());
        if (guitar()) return StringArray{"String 6","String 5","String 4","String 3","String 2","String 1","Up","Down","Mute","Dn Bass","Dn Treble","Up Treble","Up Bass","Up Mute"}[r];
        return String(StringArray{"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"}[r % 12]) + String(3 + r / 12);
    }
    static constexpr int TOP = 22, VEL = 80;
    int sel = 0, ln = 0;
    static constexpr int TAB = 20;
    bool drums() const { return a.get("section") == 2; }
    int left() const { return drums() ? 130 : 62; }
    int velAt(int s) const { return drums() ? a.dvel[sel][s].load() : a.vel[s].load(); }
    Roll(Arp& p) : a(p) { startTimerHz(30); }
    void timerCallback() override { repaint(); }
    float cw() const { return (getWidth() - left()) / (float) a.get("length"); }
    double baseLen() const { return speedLen[a.get("speed")]; }
    double timeOf(int k) const { return a.stepStart(k, baseLen(), 0.0) - (k == a.get("length") ? 0.0 : 0.0); }
    float xOf(int k) const
    {
        const int n = a.get("length");
        return left() + (float) ((getWidth() - left()) * (timeOf(k) - (a.gCount > 0 ? 0.0 : timeOf(0))) / jmax(0.001, timeOf(n)));
    }
    float wOf(int k) const { return xOf(k + 1) - xOf(k); }
    float ch() const { return (getHeight() - TOP - VEL) / (float) (drums() ? jlimit(1, visibleRows(), jmax(8, rows())) : rows()); }

    void paint(Graphics& g) override
    {
        g.fillAll(bg);
        scroll = jlimit(0, maxScroll(), scroll); sel = jlimit(0, jmax(0, a.drumRows.load() - 1), sel);
        const int length = a.get("length"), m = a.get("meter"), now = a.playStep.load();
        const double len = speedLen[a.get("speed")], beat = 4.0 / meterDen[m], bar = beat * meterNum[m];
        auto onLine = [](double t, double unit) { return std::abs(t / unit - std::round(t / unit)) < 0.001; };
        for (int r = 0; r < rows(); ++r)
        {
            if (!rowShown(r)) continue;
            const float y = yOf(r);
            const bool black = !drums() && !guitar() && String("010100101010")[r % 12] == '1';
            g.setColour(black ? panel.darker(0.5f) : panel);
            g.fillRect((float) left(), y, (float) (getWidth() - left()), ch() - 1);
            g.setColour(text); g.setFont(uiFont(11.0f));
            g.drawText(name(r) + (drums() ? String::fromUTF8(" \xe2\x96\xbe") : String()), 0, (int) y, (drums() ? 70 : left()) - 6, (int) ch(), Justification::centredRight);
            if (drums())
            {
                g.setColour(Colour::fromHSV(std::fmod(0.5f + r * 0.085f, 1.0f), 0.85f, 0.9f, 1.0f));
                g.fillRect(2.0f, y + 1, 5.0f, ch() - 2);
                for (int k = 0; k < 2; ++k)
                {
                    const bool on = ((k ? a.dsolo : a.dmute).load() >> r) & 1;
                    g.setColour(on ? (k ? K(0xffd9534f) : K(0xffe0b040)) : panel.brighter(0.15f));
                    g.fillRoundedRectangle(74.0f + k * 26, y + 1, 22.0f, ch() - 2, 3.0f);
                    g.setColour(text); g.drawText(k ? "S" : "M", 74 + k * 26, (int) y, 22, (int) ch(), Justification::centred);
                }
                if (r == sel) { g.setColour(accent); g.drawRect(10.0f, y, 60.0f, ch(), 1.0f); }
            }
        }
        if (guitar()) { g.setColour(accent); g.fillRect(0.0f, TOP + 8 * ch() - 1, (float) getWidth(), 2.0f); }
        for (int s = 0; s < length; ++s)
        {
            const float x = xOf(s), cw_ = wOf(s);
            const double at = timeOf(s);
            const bool isBar = onLine(at, bar), isBeat = onLine(at, beat);
            if (s == now) { g.setColour((gTheme == 1 ? K(0xffe08a45) : accent).withAlpha(0.22f)); g.fillRect(x, (float) TOP, cw_, (float) (getHeight() - TOP)); }
            g.setColour(isBar ? accent : isBeat ? th(0xff6a7078) : line);
            g.fillRect(x, (float) TOP, isBar ? 2.0f : 1.0f, (float) (getHeight() - TOP));
            if (isBeat)
            {
                const int barNo = (int) std::floor(at / bar + 0.001) + 1;
                const int beatNo = (int) std::round((at - (barNo - 1) * bar) / beat) + 1;
                g.setColour(isBar ? accent.brighter(0.6f) : text.withAlpha(0.6f));
                g.setFont(uiFont(isBar ? 13.0f : 11.0f, isBar));
                g.drawText(String(barNo) + "." + String(beatNo), (int) x + 4, 0, 36, TOP, Justification::centredLeft);
            }
            if (drums())
                for (int r = 0; r < rows(); ++r)
                {
                    if (!rowShown(r)) continue;
                    g.setColour(panel.brighter((int) std::floor(at / beat + 0.001) % 2 == 0 ? 0.3f : 0.05f));
                    g.fillRoundedRectangle(x + 2, yOf(r) + 1, cw_ - 4, ch() - 3, 2.0f);
                }
            for (int r = 0; r < rows(); ++r)
                if (rowShown(r) && (cell(s) & Arp::bit(r)))
                {
                    const bool tied = !drums() && !guitar() && s > 0 && (a.tie[s].load() & (1 << r));
                    g.setColour(noteCol.withAlpha(0.45f + 0.55f * (drums() ? a.dvel[r][s].load() : a.vel[s].load()) / 127.0f));
                    g.fillRoundedRectangle(x + (tied ? -3 : 2), yOf(r) + 1, cw_ - (tied ? -1 : 4), ch() - 3, 2.0f);
                }
            const int full = drums() ? VEL - TAB - 4 : VEL - 8;
            const float h = drums() ? full * a.lane(ln, sel, s).load() / (float) laneHi[ln] : full * velAt(s) / 127.0f;
            if (gTheme == 1) { g.setColour(K(0xff48494c)); g.fillRect(x + 3, (float) (getHeight() - full), drums() ? cw_ - 6 : jmin(6.0f, cw_ - 4), (float) full); }
            g.setColour(accent);
            g.fillRect(x + 3, getHeight() - h, drums() ? cw_ - 6 : jmin(6.0f, cw_ - 4), h);
        }
    }
    void paintOverChildren(Graphics& g) override
    {
        if (!drums()) return;
        g.setColour(panel.brighter(0.2f)); g.fillRoundedRectangle(addButton().toFloat(), 4.0f);
        g.setColour(text); g.setFont(uiFont(12.0f, true)); g.drawText(tr("+ Add row"), addButton(), Justification::centred);
        const char* n[] = { "Velocity", "Repeats", "Probability", "Offset", "Gate" };
        for (int i = 0; i < 5; ++i)
        {
            const Rectangle<int> t(left() + i * 92, getHeight() - VEL, 90, TAB - 2);
            g.setColour(i == ln ? accent : panel); g.fillRoundedRectangle(t.toFloat(), 3.0f);
            g.setColour(i == ln ? bg : text); g.setFont(uiFont(12.0f, true)); g.drawText(n[i], t, Justification::centred);
        }
        g.setColour(dim); g.drawText(name(sel) + "  " + String(laneLo[ln]) + " - " + String(laneHi[ln]), 0, getHeight() - VEL + TAB, left() - 8, 20, Justification::centredRight);
    }
    int stepAt(const MouseEvent& e) const { int k = 0; while (k + 1 < a.get("length") && xOf(k + 1) <= e.x) ++k; return k; }
    int rowAt(const MouseEvent& e) const
    {
        const int i = (int) std::floor((e.y - TOP) / ch());
        return jlimit(0, rows() - 1, drums() ? scroll + i : rows() - 1 - i);
    }
    bool belowRows(const MouseEvent& e) const { return drums() && e.getMouseDownY() >= yOf(rows() - 1) + ch(); }
    bool inVel(const MouseEvent& e) const { return e.getMouseDownY() >= getHeight() - VEL; }
    void edit(const MouseEvent& e)
    {
        if (e.x < left()) return;
        const int s = stepAt(e);
        if (inVel(e))
        {
            if (!drums()) a.vel[s] = jlimit(1, 127, (getHeight() - e.y) * 127 / (VEL - 8));
            else if (e.getMouseDownY() >= getHeight() - VEL + TAB)
                a.lane(ln, sel, s) = jlimit(laneLo[ln], laneHi[ln], roundToInt((getHeight() - e.y) * laneHi[ln] / (float) (VEL - TAB - 4)));
        }
        else if (e.y >= TOP && e.y < getHeight() - VEL && !belowRows(e))
        {
            const uint64 bit = Arp::bit(startRow);
            for (int k = jmin(s, startStep); k <= jmax(s, startStep); ++k)   // drag sideways = long note
            {
                setCell(k, paintOn ? (cell(k) | bit) : (cell(k) & ~bit));
                if (!drums() && !guitar()) a.tie[k] = paintOn && k > startStep ? (a.tie[k].load() | (int) bit) : (a.tie[k].load() & ~(int) bit);
            }
        }
        repaint();
    }
    void mouseDown(const MouseEvent& e) override
    {
        if (drums() && addButton().contains(e.getPosition())) { e.mods.isPopupMenu() ? noteMenu(-1) : addNextRow(); return; }
        if (belowRows(e) && !inVel(e)) return;
        if (drums() && inVel(e) && e.y < getHeight() - VEL + TAB)
        {
            const int i = (e.x - left()) / 92;
            if (e.x >= left() && i < 5) ln = i;
            repaint(); return;
        }
        if (drums() && e.x < left() && e.y >= TOP && !inVel(e))
        {
            sel = rowAt(e);
            if (e.x < 74) noteMenu(sel);
            else if (e.x < 100) a.dmute ^= Arp::bit(sel);
            else a.dsolo ^= Arp::bit(sel);
            return;
        }
        if (e.x >= left() && e.y >= TOP && !inVel(e))
        {
            startStep = stepAt(e); startRow = rowAt(e);
            sel = drums() ? startRow : 0;
            if (!e.mods.isPopupMenu()) { if (drums()) a.previewRows.fetch_or(Arp::bit(startRow)); else if (guitar()) a.auditionGuitar(startRow); }
            paintOn = !(cell(startStep) & Arp::bit(startRow));
            if (drums()) a.previewRows |= Arp::bit(startRow);
        }
        edit(e);
    }
    void mouseDrag(const MouseEvent& e) override { edit(e); }
};

// drum pattern slots with new / duplicate / delete
struct PatternBar : Component
{
    Arp& a; bool vertical = true;
    TextButton slot[Arp::MAXPAT], add, dup, del;
    std::function<void()> onUse;
    PatternBar(Arp& p) : a(p)
    {
        for (int i = 0; i < Arp::MAXPAT; ++i)
        {
            slot[i].setButtonText(String(i + 1)); addChildComponent(slot[i]);
            slot[i].onClick = [this, i] { a.selectPattern(i); used(); };
        }
        for (auto* b : { &add, &dup, &del }) addAndMakeVisible(b);
        add.onClick = [this] { a.addPattern(false); used(); };
        dup.onClick = [this] { a.addPattern(true); used(); };
        del.onClick = [this] { a.deletePattern(); used(); };
    }
    void used() { if (onUse) onUse(); refresh(); }
    void refresh()
    {
        const int n = (int) a.patterns.size();
        add.setButtonText(vertical ? "+ " + tr("New") : String("+")); dup.setButtonText(tr("Duplicate")); del.setButtonText(tr("Delete"));
        add.setEnabled(n < Arp::MAXPAT); dup.setEnabled(n < Arp::MAXPAT); del.setEnabled(n > 1);
        for (int i = 0; i < Arp::MAXPAT; ++i) { slot[i].setVisible(i < n); slot[i].setToggleState(i == a.curPattern.load(), dontSendNotification); }
    }
    void paint(Graphics& g) override
    {
        if (!vertical) return;
        g.setColour(text); g.setFont(uiFont(15.0f, true));
        g.drawText(tr("Patterns"), 0, 0, getWidth(), 22, Justification::centred);
    }
    void resized() override
    {
        auto r = getLocalBounds();
        if (vertical)
        {
            r.removeFromTop(26);
            const int w = r.getWidth() / 4;
            for (int i = 0; i < Arp::MAXPAT; ++i) slot[i].setBounds(r.getX() + i % 4 * w, r.getY() + i / 4 * 34, w, 32);
            r.removeFromTop(142);
            auto row = r.removeFromTop(30); add.setBounds(row);
            r.removeFromTop(4); row = r.removeFromTop(30);
            dup.setBounds(row.removeFromLeft(row.getWidth() * 3 / 5)); del.setBounds(row);
        }
        else
        {
            del.setBounds(r.removeFromRight(62)); dup.setBounds(r.removeFromRight(80)); add.setBounds(r.removeFromRight(32));
            const int w = jmin(30, r.getWidth() / Arp::MAXPAT);
            for (int i = 0; i < Arp::MAXPAT; ++i) slot[i].setBounds(r.removeFromLeft(w));
        }
        refresh();
    }
};

#include "Editors.h"
#include "ArpView.h"
#include "BandViews.h"
#include "MixerPage.h"
#include "LiveView.h"
#include "PianoRoll.h"
#include "Riffer.h"
#include "Arranger.h"
#include "Pages.h"
#include "TransportBar.h"
#include "SamplerViews.h"

// transparent layer on top: animated RGB edges, glowing logo, level bars
struct Fx : Component, Timer
{
    std::function<void(Graphics&)> draw;
    Fx() { setInterceptsMouseClicks(false, false); startTimerHz(30); }
    void timerCallback() override { repaint(); }
    void paint(Graphics& g) override { if (draw) draw(g); }
};

static void rgbEdge(Graphics& g, Rectangle<float> r, float t, float shift)
{
    Path p; p.addRoundedRectangle(r, 14.0f);
    const float total = p.getLength();
    for (int c = 0; c < 4; ++c)   // four comets running round the card
    {
        const float head = std::fmod(t * 0.12f + c * 0.25f + shift, 1.0f);
        const Colour col = Colour::fromHSV(std::fmod(t * 0.07f + shift, 1.0f), 0.75f, 1.0f, 1.0f);
        Point<float> prev = p.getPointAlongPath(head * total);
        for (int i = 1; i <= 36; ++i)
        {
            const auto pt = p.getPointAlongPath(std::fmod(head - i * 0.004f + 1.0f, 1.0f) * total);
            const float fade = 1.0f - i / 37.0f;
            g.setColour(col.withAlpha(0.18f * fade)); g.drawLine({ prev, pt }, 8.0f);
            g.setColour(col.withAlpha(fade)); g.drawLine({ prev, pt }, 2.2f);
            prev = pt;
        }
    }
}

struct About : Component
{
    Image logo;
    HyperlinkButton insta { "@vahid_norouzi.music", URL("https://instagram.com/vahid_norouzi.music") };
    About() { addAndMakeVisible(insta); insta.setColour(HyperlinkButton::textColourId, K(0xfff5a9c8)); }
    void resized() override { insta.setFont(uiFont(15.0f, true), false); insta.setBounds(getWidth() / 2 + 20, 358, 190, 28); insta.setJustificationType(Justification::centredRight); }
    void mouseDown(const MouseEvent&) override { setVisible(false); }
    void paint(Graphics& g) override
    {
        g.fillAll(K(0xff2b2b2e));
        const int c = getWidth() / 2;
        g.drawImageWithin(logo, c - 50, 70, 100, 100, RectanglePlacement::centred);
        g.setColour(Colours::white); g.setFont(displayFont(22.0f)); g.drawText("VAHID Arranger", c - 210, 182, 420, 30, Justification::centred);
        g.setColour(Colours::grey); g.setFont(uiFont(13.0f)); g.drawText("v" JucePlugin_VersionString, c - 210, 214, 420, 20, Justification::centred);
        const char* k[] = { "Software Developer:", "Support Contact Number:", "Instagram" };
        const char* v[] = { "Vahid Norouzi", "09194172466", "" };
        for (int i = 0; i < 3; ++i)
        {
            const int y = 260 + i * 49;
            g.setColour(Colours::grey); g.setFont(uiFont(15.0f)); g.drawText(tr(k[i]), c - 210, y, 240, 28, Justification::centredLeft);
            g.setColour(Colours::white); g.setFont(uiFont(15.0f, true)); g.drawText(v[i], c - 10, y, 220, 28, Justification::centredRight);
            g.setColour(K(0xff47474b)); g.fillRect(c - 210, y + 36, 420, 1);
        }
    }
};

struct Editor : AudioProcessorEditor, Timer, FileDragAndDropTarget
{
    Fx fx;
    About about;
    TextButton settings { "SETTINGS" };
    TextButton instBtn { "NO INSTRUMENT" }, openBtn { "OPEN" }, scanBtn { "SCAN" };
    std::unique_ptr<PluginDirectoryScanner> scanner;
    TextButton sens { "VEL SENS" }, midiIn { "IMPORT MIDI" }, bars[BARS];
    std::unique_ptr<AudioProcessorValueTreeState::ButtonAttachment> sensAt;
    int shownSection = -1;
    using State = AudioProcessorValueTreeState;
    Arp& a; Metal look; Roll roll; ArpView arpView { a }; ChordView chordView { a }; BassView bassView { a }; LoopView loopView { a }; PianoRoll pianoRoll { a }; SoloView soloView { a }; Mixer mixer { a }; LiveView liveView { a }; Riffer riffer { a }; TextButton gtrSource; TextButton piano { "LCD" }; MixerPage page { a }; Arranger arranger { a }; SamplePage samplePage { a }; PresetPage presetPage { a }; DrumRackPage rackPage { a.kit, a.samples, a.bpmNow }; TransportBar transport { a }; TransposeBox transposeBox { a }; SamplerPage samplerPage { a }; TextButton samplerBtn { "SAMPLER" }; Image logo, sign;
    PatternBar pats;
    Segments seg[3];
    ComboBox combo[3]; std::unique_ptr<State::ComboBoxAttachment> comboAt[3];   // [2] unused (was filter)
    Slider knob[12]; std::unique_ptr<State::SliderAttachment> knobAt[12];
    Label labels[18];
    TextButton setBtn { "SET" }, mixBtn { "MIX" }, clear { "CLEAR" }, oneBar { "1 BAR" }, midiOut { "EXPORT MIDI" }, imp { "LOAD PRESET" }, exp { "SAVE PRESET" };
    std::unique_ptr<FileChooser> chooser;

    Editor(Arp& p) : AudioProcessorEditor(p), a(p), roll(p), pats(p)
    {
        const auto cfg = StringArray::fromTokens(settingsFile().loadFileAsString(), false);
        gAccent = 6; gModern = gPro = false;   // an old Stage choice (5) opens as Studio
        if (cfg.size() > 1) { gModern = cfg[0].getIntValue() >= 7; gPro = cfg[0].getIntValue() == 8; gLang = cfg[1].getIntValue(); }
        else   // first run after the update: keep the old language, start on the new default theme
        {
            auto oldFile = Arp::dataDir().getChildFile("settings-v23.txt");
            if (!oldFile.existsAsFile()) oldFile = Arp::dataDir().getChildFile("settings-v21.txt");
            if (!oldFile.existsAsFile()) oldFile = Arp::dataDir().getChildFile("settings-v18.txt");
            const auto old = StringArray::fromTokens(oldFile.loadFileAsString(), false);
            if (old.size() > 1) gLang = old[1].getIntValue();
        }
        applyTheme();
        look.setColour(ComboBox::backgroundColourId, th(0xff0e1a25));
        look.setColour(ComboBox::outlineColourId, line);
        look.setColour(ComboBox::textColourId, light);
        look.setColour(ComboBox::arrowColourId, accent);
        look.setColour(PopupMenu::backgroundColourId, panel);
        look.setColour(PopupMenu::highlightedBackgroundColourId, accent.darker(0.2f));
        look.setColour(Label::textColourId, dim);
        look.setColour(TextButton::textColourOffId, th(0xffb8b8b8));
        look.setColour(TextButton::textColourOnId, Colours::white);
        setLookAndFeel(&look);

        const char* sid[] = { "section", "meter", "start" };
        const StringArray* slist[] = { &sections, &meters, &starts };
        for (int i = 0; i < 3; ++i)
        {
            seg[i].drop = i > 0;
            seg[i].init(*a.params.getParameter(sid[i]), *slist[i]);
            addAndMakeVisible(seg[i]);
        }
        const char* cid[] = { "speed", "arpmode", "filter" };
        const StringArray* lists[] = { &speeds, &modes, &filters };
        for (int i = 0; i < 3; ++i)
        {
            combo[i].addItemList(*lists[i], 1);
            if (i < 2) addAndMakeVisible(combo[i]);
            if (i > 0) comboAt[i] = std::make_unique<State::ComboBoxAttachment>(a.params, cid[i], combo[i]);
        }
        const char* kid[] = { "length", "baseoct", "gate", "strum", "shuffle", "strumms", "human", "humsep", "humvel", "release", "position", "octaves" };
        for (int i = 0; i < 12; ++i)
        {
            knob[i].setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
            knob[i].setTextBoxStyle(Slider::NoTextBox, false, 0, 0);
            addAndMakeVisible(knob[i]);
            knobAt[i] = std::make_unique<State::SliderAttachment>(a.params, kid[i], knob[i]);
        }
        const char* names[] = { "SECTION", "METER", "HOLD START", "QUANTIZE", "MODE", "FILTER", "LENGTH", "OCTAVE", "GATE", "STRUM", "SHUFFLE", "STRUM MS", "HUM TIME", "SEPARATION", "HUM VEL", "RELEASE", "POSITION", "RANGE" };
        for (int i = 0; i < 18; ++i)
        {
            labels[i].setText(names[i], dontSendNotification);
            labels[i].setFont(uiFont(11.0f, true).withExtraKerningFactor(0.12f));
            labels[i].setJustificationType(i < 6 ? Justification::centredLeft : Justification::centred);
            addAndMakeVisible(labels[i]);
        }
        fillSpeeds();
        combo[0].onChange = [this]
        {
            const int id = combo[0].getSelectedId();
            if (id >= 100) loadGroove(grids[id - 100], false);
            else if (id > 0) { a.gCount = 0; setParam("speed", (float) (id - 1)); }
        };
        oneBar.onClick = [this]
        {
            if (a.gCount > 0) { setParam("length", (float) a.gCount.load()); return; }
            const int m = a.get("meter");
            knob[0].setValue(jlimit(1, STEPS, roundToInt(meterNum[m] * 4.0 / meterDen[m] / speedLen[a.get("speed")])), sendNotificationSync);
        };
        seg[1].onUser = [this] { oneBar.onClick(); };
        clear.onClick = [this] { if (a.get("section") == P_ROLL) { pianoRoll.edit([](std::vector<RollNote>& v) { v.clear(); }); return; } if (a.get("section") > 2) { if (a.get("section") == P_BASS) for (int i = 0; i < BSTEPS; ++i) { a.bass[i] = 0; a.btie[i] = 0; a.bart[i] = 0; a.bslide[i] = 0; a.bvel[i] = 100; a.bpan[i] = 64; a.boff[i] = 0; a.btrim[i] = 0; } return; } for (int i = 0; i < STEPS; ++i) { if (roll.drums()) { a.drum[i] = 0; a.resetLanes(); } else if (roll.guitar()) a.gtr[i] = 0; else { a.aon[i] = 0; a.atie[i] = 0; a.amute[i] = 0; a.pan[i] = 64; a.slide[i] = 0; } } };
        midiOut.onClick = [this] { exportMidi(); };
        exp.onClick = [this] { arranger.onPresets(); };
        imp.onClick = [this] { arranger.onPresets(); };
        for (auto* c : std::initializer_list<Component*> { &setBtn, &mixBtn, &clear, &oneBar, &midiOut, &imp, &exp, &roll }) addAndMakeVisible(c);
        for (auto* c : std::initializer_list<Component*> { &chordView, &bassView, &loopView, &soloView, &pianoRoll }) addChildComponent(c);
        addAndMakeVisible(mixer);
        addAndMakeVisible(arranger);
        setWantsKeyboardFocus(true);
        arranger.onChange = [this] { pats.refresh(); repaint(); };
        arranger.onSamples = [this] { showPage(samplePage); };
        arranger.onPresets = [this] { presetPage.refresh(); showPage(presetPage); };
        addAndMakeVisible(arranger.shift); addAndMakeVisible(arranger.map);
        colourise();
        addAndMakeVisible(transport); addAndMakeVisible(transport.panic); addChildComponent(transport.devices);
        addAndMakeVisible(transposeBox); tint(transposeBox.value, 0xffffc53d);
       #if JucePlugin_Build_Standalone
        transport.devices.setVisible(a.wrapperType == AudioProcessor::wrapperType_Standalone);
       #endif
        for (auto* b : { &transport.tap, &transport.count }) tint(*b, 0xff4fa8ff);
        tint(transport.metro, 0xffffc53d); tint(transport.rec, 0xffff5f63); tint(transport.panic, 0xffff5f63); tint(transport.devices, 0xff38d6cc);
        for (int k = 0; k < LEADS; ++k) { addAndMakeVisible(arranger.lead[k]); tint(arranger.lead[k], partHue[P_SOLO]); }
        soloView.onLoad = [this](int slot) { a.leadSlot = slot; instrumentMenu(Arp::leadHost(slot)); };
        soloView.onOpen = [this](int slot) { a.openInstrument(Arp::leadHost(slot)); };
        for (int i = 0; i < PARTS; ++i)
        {
            addAndMakeVisible(tab[i]);
            tab[i].setButtonText(tabPart[i] == P_CL ? String("LOOP M.") : String(partName[tabPart[i]]));
            tab[i].onClick = [this, i] { liveView.setVisible(false); setParam("section", (float) tabPart[i]); resized(); repaint(); };
            if (tabPart[i] == P_LOOP || tabPart[i] == P_CL) tab[i].onRight = [this, i] { pageMenu(tabPart[i], tab[i]); };
        }
        tab[1].onRight = [this] { setParam("section", (float) P_GTR); a.pMute[P_GTR] = false; riffer.setVisible(true); riffer.toFront(true); };
        addChildComponent(gtrSource); gtrSource.onClick = [this] { riffer.setSource(!a.riffPlay.load()); riffer.showSource(gtrSource); };
        riffer.main = &combo[0]; addChildComponent(riffer); riffer.onPlay = [this] { arranger.start.triggerClick(); };
        mixer.onPage = [this](int part, Component& at) { if (part == P_DRUM) showPage(rackPage); else if (part == P_SOLO) leadMenu(at); else pageMenu(part, at); };
        for (int i = 0; i < PARTS; ++i) if (tabPart[i] == P_DRUM) { tab[i].onRight = [this] { showPage(rackPage); }; tab[i].setTooltip("Right-click: Drum Rack"); }
        mixer.name[P_DRUM].setTooltip("Right-click: Drum Rack");
        for (int i = 0; i < PARTS; ++i) if (tabPart[i] == P_SOLO) { tab[i].onRight = [this, i] { leadMenu(tab[i]); }; tab[i].setTooltip("Right-click: sampler of Lead 1-10"); }
        mixer.name[P_SOLO].setTooltip("Right-click: sampler of Lead 1-10");
        mixer.onSelect = [this](int part) { liveView.setVisible(false); setParam("section", (float) part); resized(); repaint(); };
        addChildComponent(liveView); addAndMakeVisible(piano);
        loopView.onEditChange = [this] { resized(); repaint(); };
        piano.onClick = [this] { liveView.setVisible(!liveView.isVisible()); resized(); repaint(); };
        liveView.onClose = [this] { liveView.setVisible(false); resized(); repaint(); };
        tint(piano, 0xff38d6cc);
        sens.setClickingTogglesState(true);
        sensAt = std::make_unique<State::ButtonAttachment>(a.params, "sens", sens);
        midiIn.onClick = [this] { importMidi(); };
        addAndMakeVisible(sens); addAndMakeVisible(midiIn);
        for (int i = 0; i < BARS; ++i) { bars[i].onClick = [this, i] { chordMenu(i); }; addChildComponent(bars[i]); }
        startTimerHz(10);
        for (auto* b : { &instBtn, &openBtn, &scanBtn }) addAndMakeVisible(b);
        openBtn.onClick = [this] { a.openInstrument(editedHost()); };
        scanBtn.onClick = [this]
        {
            for (auto* f : a.formats.getFormats())
                if (f->getName() == "VST3")
                    scanner = std::make_unique<PluginDirectoryScanner>(a.known, *f, f->getDefaultLocationsToSearch(),
                                                                       true, Arp::dataDir().getChildFile("scan-crashed.txt"));
        };
        instBtn.onClick = [this] { instrumentMenu(editedHost()); };
        addChildComponent(pats);
        addChildComponent(arpView);
        pats.onUse = [this] { setParam("section", 2.0f); roll.repaint(); };
        addAndMakeVisible(fx);
        addChildComponent(page);
        addChildComponent(samplePage); addChildComponent(presetPage); addChildComponent(rackPage);
        addAndMakeVisible(samplerBtn); addChildComponent(samplerPage);
        samplerBtn.onClick = [this] { samplerPage.sync(); showPage(samplerPage); };
        mixer.onSynth = [this](int part)
        {
            if (part == P_DRUM) { showPage(rackPage); return; }
            samplerPage.part = part; samplerPage.sync(); showPage(samplerPage);
        };
        samplerPage.onBack = [this] { samplerPage.setVisible(false); repaint(); };
        rackPage.onBack = [this] { rackPage.setVisible(false); repaint(); };
        rackPage.slicer.barLen = [this] { return a.barQuarters(); };
        rackPage.slicer.beatLen = [this] { return 4.0 / meterDen[a.get("meter")]; };
        rackPage.slicer.mainLines = [this](double total)   // where the program's QUANTIZE puts its steps
        {
            std::vector<double> lines;
            const int n = a.gCount.load();
            const double len = n > 0 ? a.gLen.load() : speedLen[a.get("speed")];
            if (len <= 0) return lines;
            for (double at = 0; at <= total + 1.0e-6 && lines.size() < 2048; at += len)
                if (n <= 0) lines.push_back(at);
                else for (int i = 0; i < n && at + a.gPos[i].load() <= total; ++i) lines.push_back(at + a.gPos[i].load());
            return lines;
        };
        samplePage.onBack = [this] { samplePage.setVisible(false); repaint(); };
        presetPage.onBack = [this] { presetPage.setVisible(false); repaint(); };
        presetPage.onImport = [this] { file(false); };
        page.onBack = [this] { page.setVisible(false); repaint(); };
        mixBtn.onClick = [this] { showPage(page); };
        setBtn.onClick = [this] { setMenu(); };
        addAndMakeVisible(settings); settings.onClick = [this] { settingsMenu(); };
        addChildComponent(about);
        fx.draw = [this](Graphics& g)
        {
            const float t = (float) (Time::getMillisecondCounter() % 1000000) * 0.001f;
            const float w = (float) getWidth(), h = (float) getHeight();
            if (! about.isVisible())
            {
                Graphics::ScopedSaveState keep(g);
                g.excludeClipRegion(pats.getBounds());   // don't paint over the pattern slots
                for (auto& q : arranger.pad) g.excludeClipRegion(q.getBounds());
                drawSidebar(g);
            }
            if (! about.isVisible())
            {
                woodCheek(g, { 0.0f, 0.0f, 10.0f, (float) getHeight() });
                woodCheek(g, { (float) getWidth() - 10.0f, 0.0f, 10.0f, (float) getHeight() });
            }
        if (gTheme == 0) {
            rgbEdge(g, { SIDE + 10.0f, 64.0f, w - SIDE - RIGHT - 20, 76.0f }, t, 0.0f);
            rgbEdge(g, roll.getBounds().expanded(8).toFloat(), t, 0.33f);
            rgbEdge(g, { 10.0f, h - STRIP + 4, w - 20, SECTIONS - 12.0f }, t, 0.66f); }
            const Colour col = Colour::fromHSV(std::fmod(t * 0.07f, 1.0f), 0.6f, 1.0f, 1.0f);
            g.setGradientFill(ColourGradient(col.withAlpha(0.45f), 36.0f, 31.0f, col.withAlpha(0.0f), 68.0f, 31.0f, true));
            if (gTheme == 0) g.fillEllipse(4.0f, -1.0f, 64.0f, 64.0f);
            g.setColour(noteCol); g.drawImageWithin(logo, 18, 13, 36, 36, RectanglePlacement::centred, true);
            const bool playing = a.playStep.load() >= 0;
            for (int i = 0; i < (gTheme == 0 ? 12 : 0); ++i)   // equaliser dots, taller while playing
            {
                const float v = 0.5f + 0.5f * std::sin(t * (playing ? 7.0f : 2.0f) + i * 0.7f);
                const float bh = 5.0f + v * (playing ? 22.0f : 8.0f);
                g.setColour(noteCol.withAlpha(0.5f + 0.5f * v));
                g.fillRoundedRectangle(w * 0.5f - 230 + i * 10, 32 - bh * 0.5f, 6.0f, bh, 3.0f);
            }
        };
        logo = ImageCache::getFromMemory(BinaryData::logo_png, BinaryData::logo_pngSize);
        sign = ImageCache::getFromMemory(BinaryData::sign_png, BinaryData::sign_pngSize);
        setResizable(true, true);
        addAndMakeVisible(keyboard);
        for (auto& q : arranger.pad) q.getProperties().set("pad", true);
        about.logo = logo;
        setResizeLimits(1440, 950, 2300, 1370);
        setSize(1440, 980);
       #if JucePlugin_Build_Standalone
        if (a.wrapperType == AudioProcessor::wrapperType_Standalone)
            if (auto* display = Desktop::getInstance().getDisplays().getPrimaryDisplay())
            {
                const float scale = jmin(1.0f, (display->userArea.getHeight() - 70) / (float) getHeight(), (display->userArea.getWidth() - 20) / (float) getWidth());
                if (scale < 1.0f) setScaleFactor(scale);
            }
       #endif
        restyle();
    }
    ~Editor() override { for (auto& h : a.host) h.window.reset(); setLookAndFeel(nullptr); }

    static File settingsFile() { return Arp::dataDir().getChildFile("settings-v29.txt"); }
    void restyle()
    {
        applyTheme();
        mx::apply(gAccent == 6); page.look.restyle(); page.sendLookAndFeelChange(); page.repaint();
        const bool m = gTheme == 1;
        look.setColour(ComboBox::backgroundColourId, th(0xff0e1a25)); look.setColour(ComboBox::outlineColourId, line);
        look.setColour(ComboBox::textColourId, light); look.setColour(ComboBox::arrowColourId, accent);
        look.setColour(PopupMenu::backgroundColourId, panel); look.setColour(PopupMenu::highlightedBackgroundColourId, accent.darker(0.2f));
        look.setColour(Label::textColourId, m ? text : dim);
        look.setColour(TextButton::textColourOnId, m ? accent : Colours::white);
        const char* names[] = { "SECTION", "METER", "HOLD START", "QUANTIZE", "MODE", "FILTER", "LENGTH", "OCTAVE", "GATE", "STRUM", "SHUFFLE", "STRUM MS", "HUM TIME", "SEPARATION", "HUM VEL", "RELEASE", "POSITION", "RANGE" };
        for (int i = 0; i < 18; ++i)
        {
            labels[i].setText(tr(names[i]), dontSendNotification);
            labels[i].setFont(uiFont(11.0f, true).withExtraKerningFactor(gLang ? 0.0f : 0.12f));
        }
        TextButton* b[] = { &clear, &oneBar, &midiOut, &midiIn, &imp, &exp, &sens, &openBtn, &scanBtn, &settings };
        const char* en[] = { "CLEAR", "1 BAR", "EXPORT MIDI", "IMPORT MIDI", "LOAD PRESET", "SAVE PRESET", "VEL SENS", "OPEN", "SCAN", "SETTINGS" };
        for (int i = 0; i < 10; ++i) b[i]->setButtonText(tr(en[i]));
        setResizeLimits(1440, 950, 2300, 1370);
        setSize(jmax(1440, getWidth()), jmax(950, getHeight()));
        sendLookAndFeelChange(); arpView.sync(); about.resized(); resized(); pats.resized(); pats.repaint(); repaint();
    }
    void settingsMenu()
    {
        PopupMenu m, theme, lang;
        m.setLookAndFeel(&look);
        theme.addItem(16, tr("Studio"), true, !gModern); theme.addItem(17, "Modern Dark", true, gModern && !gPro); theme.addItem(18, "Modern Pro", true, gPro);
        lang.addItem(3, "English", true, gLang == 0); lang.addItem(4, String::fromUTF8("فارسی"), true, gLang == 1);
        m.addSubMenu(tr("Appearance / Theme"), theme); m.addSubMenu(tr("Language"), lang); m.addItem(5, tr("About"));
        m.showMenuAsync(PopupMenu::Options().withTargetComponent(settings), [safe = Component::SafePointer<Editor>(this)](int id)
        {
            if (safe == nullptr || id == 0) return;
            if (id == 5) { safe->about.setVisible(true); safe->about.toFront(false); return; }
            if (id >= 10) { gModern = id >= 17; gPro = id == 18; } else gLang = id - 3;
            settingsFile().replaceWithText(String(gPro ? 8 : gModern ? 7 : 6) + " " + String(gLang));
            safe->restyle();
        });
    }
    int editedHost() const { const int sec = a.get("section"); return sec == P_SOLO ? Arp::leadHost(a.leadSlot.load()) : sec; }
    void instrumentMenu(int part)
    {
        if (part == P_LOOP) return;
        const auto types = a.known.getTypes();
        std::map<String, PopupMenu> makers;
        for (int i = 0; i < types.size(); ++i)
            if (types[i].isInstrument && types[i].name != "VAHID Arranger" && types[i].name != "SAHRA ARP" && types[i].name != "SAHRA ARRANGER" && types[i].name != "SAHARA ARRANGER")
                makers[types[i].manufacturerName].addItem(i + 1, types[i].name);
        PopupMenu m;
        m.setLookAndFeel(&look);
        m.addItem(100000, makers.empty() ? "- none (press SCAN first)" : "- none (MIDI out only)");
        const auto favFile = Arp::dataDir().getChildFile("favorites.txt");
        auto favs = StringArray::fromLines(favFile.loadFileAsString());
        favs.removeEmptyStrings();
        const String star = String::fromUTF8("\xe2\x98\x85 ");
        const String now = a.host[part].inst != nullptr ? a.host[part].inst->getName() : String();
        if (now.isNotEmpty()) m.addItem(100001, star + (favs.contains(now) ? "Remove from favorites: " : "Add to favorites: ") + now);
        if (!favs.isEmpty()) m.addSectionHeader("Favorites");
        for (int i = 0; i < types.size(); ++i)
            if (types[i].isInstrument && favs.contains(types[i].name)) m.addItem(i + 1, star + types[i].name);
        m.addSeparator();
        for (auto& kv : makers) m.addSubMenu(kv.first, kv.second);
        m.showMenuAsync(PopupMenu::Options().withTargetComponent(instBtn),
            [safe = Component::SafePointer<Editor>(this), types, part, favFile, favs, now](int id)
            {
                if (safe == nullptr || id == 0) return;
                if (id == 100001) { auto list = favs; if (list.contains(now)) list.removeString(now); else list.add(now); favFile.replaceWithText(list.joinIntoString("\n")); }
                else if (id == 100000) safe->a.removeInstrument(part);
                else safe->a.loadInstrument(part, types[id - 1]);
            });
    }
    void timerCallback() override
    {
        if (scanner != nullptr)
        {
            String name;
            const bool more = scanner->scanNextFile(true, name);
            scanBtn.setButtonText(String(roundToInt(scanner->getProgress() * 100)) + "%");
            if (auto xml = a.known.createXml()) xml->writeTo(Arp::dataDir().getChildFile("plugins.xml"));
            if (!more) { scanner.reset(); scanBtn.setButtonText(tr("SCAN")); }
        }
        int heavy = 0;
        for (int i = 0; i < (int) std::size(a.host); ++i)
        {
            a.editorOpen[i] = a.host[i].window != nullptr && a.host[i].window->isVisible();
            if (a.partLoad[i].load() > a.partLoad[heavy].load()) heavy = i;
        }
        String cpu = "LEAD SOUNDS    CPU " + String(roundToInt(a.load.getLoadAsPercentage())) + "%";
        if (a.host[heavy].inst != nullptr && a.partLoad[heavy].load() >= 1) cpu << "  (" << a.host[heavy].inst->getName() << " " << roundToInt(a.partLoad[heavy].load()) << "%)";
        labels[5].setText(cpu, dontSendNotification);
        const int part = a.get("section");
        auto* inst = a.host[editedHost()].inst.get();
        instBtn.setButtonText(Arp::hostName(editedHost()) + ": " + (inst != nullptr ? inst->getName() : tr("INSTRUMENT")));
        instBtn.setEnabled(part != P_LOOP && part != P_CL);
        openBtn.setEnabled(inst != nullptr);
        if (!combo[0].isPopupActive())
        {
            if (a.gCount > 0) combo[0].setText(a.gName, dontSendNotification);
            else combo[0].setSelectedId(a.get("speed") + 1, dontSendNotification);
        }
        for (int i = 0; i < BARS; ++i)
        {
                        const int value = a.barChord[i].load(), id = value % 100 - 1;
            String name = String(i + 1);
            if (id >= 0)
            {
                static const int iv[6][3] = {{0,4,7},{0,3,7},{0,4,7},{0,4,7},{0,3,7},{0,5,7}};
                int pitch = 0;
                const int k = bassTone(id, value / 100, 12 * (a.get("baseoct") + 2), pitch);
                name = roots[id / 6] + quals[id % 6] + (k ? "/" + roots[(id / 6 + iv[id % 6][k]) % 12] : String());
            }
            const bool now = a.playSlot.load() == i;
            bars[i].setButtonText((now ? String::fromUTF8("\xe2\x96\xb6 ") : String()) + name + "\n" + MidiMessage::getMidiNoteName(KEY1 + i, true, true, 3));
            bars[i].setToggleState(id >= 0, dontSendNotification);
            bars[i].setColour(TextButton::textColourOffId, gTheme == 1 ? K(0xffe08a45) : th(0xffb8b8b8));
            bars[i].setColour(TextButton::textColourOnId, now ? accent : gTheme == 1 ? K(0xffffb37a) : Colours::white);
        }
        pats.refresh();
        updateControls();
        showViews();
        if (shownSection != a.get("section"))
        {
            shownSection = a.get("section");
            if (gAccent == 5) noteCol = K(partHue[shownSection]);   // the editor follows the part
            resized(); repaint(); sendLookAndFeelChange();
        }
    }
    void chordMenu(int bar)
    {
        PopupMenu m;
        m.setLookAndFeel(&look);
        m.addItem(1000, "- (empty)");
        const int value = a.barChord[bar].load();
        if (value > 0)
        {
            const char* names[] = { "Bass: Auto (smooth)", "Bass: Root", "Bass: 3rd (1st inversion)", "Bass: 5th (2nd inversion)" };
            for (int k = 0; k < 4; ++k) m.addItem(2000 + k, names[k], true, value / 100 == k);
            m.addSeparator();
        }
        for (int r = 0; r < 12; ++r)
        {
            PopupMenu sub;
            for (int q = 0; q < 6; ++q) sub.addItem(1 + r * 6 + q, roots[r] + quals[q]);
            m.addSubMenu(roots[r], sub);
        }
        m.showMenuAsync(PopupMenu::Options().withTargetComponent(bars[bar]), [safe = Component::SafePointer<Editor>(this), bar](int id)
        { if (safe == nullptr || id <= 0) return;
          const int old = safe->a.barChord[bar].load();
          safe->a.barChord[bar] = id >= 2000 ? old % 100 + 100 * (id - 2000) : id == 1000 ? 0 : id; });
    }
    void setParam(const char* id, float value)
    {
        auto* p = a.params.getParameter(id);
        p->setValueNotifyingHost(p->convertTo0to1(value));
    }
    Array<File> grids;
    static File gridDir()
    {
        auto d = File::getSpecialLocation(File::userDocumentsDirectory).getChildFile("SAHRA ARP/Grids");
        d.createDirectory();
        return d;
    }
    void fillSpeeds()
    {
        combo[0].clear(dontSendNotification);
        combo[0].addItemList(speeds, 1);
        grids = gridDir().findChildFiles(File::findFiles, false, "*.mid;*.midi");
        if (!grids.isEmpty()) combo[0].addSectionHeading("MIDI grids");
        for (int i = 0; i < grids.size(); ++i) combo[0].addItem(grids[i].getFileNameWithoutExtension(), 100 + i);
    }
    void importMidi()
    {
        chooser = std::make_unique<FileChooser>("Import MIDI", File(), "*.mid;*.midi");
        chooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [this](const FileChooser& fc)
        {
            const auto src = fc.getResult();
            if (!src.existsAsFile()) return;
            const auto copy = gridDir().getChildFile(src.getFileName());
            if (copy != src) src.copyFileTo(copy);
            fillSpeeds();
            loadGroove(copy, true);
        });
    }
    // every note start in the file becomes its own grid line
    void loadGroove(const File& file, bool withNotes)
    {
        FileInputStream in(file);
        MidiFile mf;
        if (!in.openedOk() || !mf.readFrom(in) || mf.getTimeFormat() <= 0) return;
        const double tpq = mf.getTimeFormat();
        struct N { double on, off; int note, vel; };
        std::vector<N> notes;
        int num = 0, den = 4;
        for (int t = 0; t < mf.getNumTracks(); ++t)
        {
            MidiMessageSequence seq(*mf.getTrack(t));
            seq.updateMatchedPairs();
            for (auto* e : seq)
            {
                const auto& msg = e->message;
                if (msg.isTimeSignatureMetaEvent() && num == 0) msg.getTimeSignatureInfo(num, den);
                if (msg.isNoteOn() && e->noteOffObject != nullptr)
                    notes.push_back({ msg.getTimeStamp() / tpq, e->noteOffObject->message.getTimeStamp() / tpq, msg.getNoteNumber(), msg.getVelocity() });
            }
        }
        if (notes.empty()) return;
        for (int i = 0; i < meters.size(); ++i) if (meterNum[i] == num && meterDen[i] == den) setParam("meter", (float) i);
        std::sort(notes.begin(), notes.end(), [](const N& x, const N& y) { return x.on < y.on; });
        std::vector<double> pos;
        double end = 0; int low = 127;
        for (auto& n : notes)
        {
            if (pos.empty() || n.on - pos.back() > 0.04) pos.push_back(n.on);   // chord = one line
            end = jmax(end, n.off); low = jmin(low, n.note);
        }
        const int count = jmin(STEPS, (int) pos.size());
        const int m = a.get("meter");
        const double bar = meterNum[m] * 4.0 / meterDen[m];
        double total = bar * jmax(1.0, std::ceil(end / bar - 0.05));
        if ((int) pos.size() > count) total = bar * (std::floor(pos[(size_t) count - 1] / bar) + 1);
        total = jmax(total, pos[(size_t) count - 1] + 0.05);
        a.gCount = 0;
        for (int i = 0; i < count; ++i) a.gPos[i] = pos[(size_t) i];
        a.gLen = total;
        a.gName = file.getFileNameWithoutExtension();
        a.gCount = count;
        setParam("length", (float) count);
        if (!withNotes || a.get("section") > 2) return;
        if (a.get("section") == 2)
        {
            for (auto& d : a.drum) d = 0;
            a.resetLanes();
            for (auto& n : notes)
            {
                int k = 0;
                while (k + 1 < count && pos[(size_t) k + 1] <= n.on + 0.001) ++k;
                int row = 0;
                while (row < a.drumRows.load() && a.drumNote[row].load() != n.note) ++row;
                if (row == a.drumRows.load()) row = a.addDrumRow(n.note);
                if (row >= 0) { a.drum[k] |= Arp::bit(row); a.dvel[row][k] = n.vel; }
            }
            return;
        }
        const bool gtrOn = a.get("section") == 1;
        for (int i = 0; i < STEPS; ++i) { if (gtrOn) a.gtr[i] = 0; else { a.aon[i] = 0; a.atie[i] = 0; a.amute[i] = 0; } }
        for (auto& n : notes)
        {
            int k = 0;
            while (k + 1 < count && pos[(size_t) k + 1] <= n.on + 0.001) ++k;
            a.vel[k] = n.vel;
            if (gtrOn) { a.gtr[k] = 128; continue; }
            const int row = jlimit(0, 48, 24 + n.note - low);   // lowest note of the file = offset 0
            a.aon[k] |= Arp::bit(row);
            for (int j = k + 1; j < count && pos[(size_t) j] < n.off - 0.04; ++j) { a.aon[j] |= Arp::bit(row); a.atie[j] |= Arp::bit(row); }
        }
        if (!gtrOn) return;
        for (int b = 0; b < BARS; ++b)
        {
            int pcs = 0, bass = 128;
            for (auto& n : notes) if (n.on >= b * bar - 0.05 && n.on < (b + 1) * bar - 0.05)
            { pcs |= 1 << (n.note % 12); bass = jmin(bass, n.note); }
            a.barChord[b] = pcs ? 1 + detectChord(pcs, bass % 12) : 0;
        }
    }
    static File presetDir()
    {
        auto d = File::getSpecialLocation(File::userDocumentsDirectory).getChildFile("SAHRA ARP/Presets");
        d.createDirectory();
        return d;
    }
    void exportMidi()   // Seq pattern as a MIDI file, root = C3
    {
        chooser = std::make_unique<FileChooser>("Export MIDI", File(), "*.mid");
        chooser->launchAsync(FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles, [this](const FileChooser& fc)
        {
            if (fc.getResult() == File()) return;
            const double len = speedLen[a.get("speed")] * 960;
            MidiMessageSequence seq;
            for (int i = 0; i < a.get("length"); ++i)
                for (int r = 0; r < 49; ++r)
                {
                    const uint64 b = Arp::bit(r);
                    if (!(a.aon[i].load() & b) || ((a.atie[i].load() | a.amute[i].load()) & b)) continue;
                    int k = 1;
                    while (i + k < a.get("length") && (a.atie[i + k].load() & a.aon[i + k].load() & b)) ++k;
                    const double at = a.stepStart(i, len / 960, 0.0) * 960;
                    const bool glide = a.slide[(i + k) % a.get("length")].load() != 0;
                    seq.addEvent(MidiMessage::controllerEvent(1, 10, a.pan[i].load()), at);
                    seq.addEvent(MidiMessage::controllerEvent(1, 65, a.slide[i].load() ? 127 : 0), at);
                    seq.addEvent(MidiMessage::noteOn(1, 36 + r, (uint8) a.vel[i].load()), at);
                    seq.addEvent(MidiMessage::noteOff(1, 36 + r), a.stepStart(i + k, len / 960, 0.0) * 960 + (glide ? 40 : -1));
                }
            if (a.get("section") == 2)
            {
                seq.clear();
                for (int i = 0; i < a.get("length"); ++i)
                    for (int r = 0; r < a.drumRows.load(); ++r) if (a.drum[i].load() & Arp::bit(r))
                    {
                        const double t0 = a.stepStart(i, len / 960, 0.0) * 960, step = a.stepStart(i + 1, len / 960, 0.0) * 960 - t0;
                        const int reps = a.lane(1, r, i).load();
                        const double part = step / reps, t = t0 + step * a.lane(3, r, i).load() / 100.0;
                        for (int k = 0; k < reps; ++k)
                        {
                            seq.addEvent(MidiMessage::noteOn(1, a.drumNote[r].load(), (uint8) a.dvel[r][i].load()), t + k * part);
                            seq.addEvent(MidiMessage::noteOff(1, a.drumNote[r].load()), t + k * part + jmax(1.0, part * a.get("gate") * a.lane(4, r, i).load() / 10000.0 - 1));
                        }
                    }
            }
            if (a.get("section") == 1) seq = a.guitarSequence();
            if (a.get("section") == P_CHORD || a.get("section") == P_BASS) seq = a.backingSequence(a.get("section") == P_BASS);
            seq.sort();
            MidiFile mf; mf.setTicksPerQuarterNote(960); mf.addTrack(seq);
            auto f = fc.getResult().withFileExtension("mid");
            f.deleteFile();
            FileOutputStream os(f);
            if (os.openedOk()) mf.writeTo(os);
        });
    }
    void file(bool save)
    {
        chooser = std::make_unique<FileChooser>(save ? "Export preset" : "Import preset", presetDir(), "*.sahra");
        const int flags = save ? FileBrowserComponent::saveMode | FileBrowserComponent::warnAboutOverwriting
                               : FileBrowserComponent::openMode;
        chooser->launchAsync(flags | FileBrowserComponent::canSelectFiles, [this, save](const FileChooser& fc)
        {
            auto f = fc.getResult();
            if (f == File()) return;
            MemoryBlock data;
            if (save) { a.setName = f.getFileNameWithoutExtension(); a.getStateInformation(data); f.withFileExtension("sahra").replaceWithData(data.getData(), data.getSize()); }
            else a.loadSet(f);
        });
    }
    PageButton tab[PARTS];
    PianoKeys keyboard { a };
    static constexpr int tabPart[PARTS] = { P_ARP, P_GTR, P_DRUM, P_CL, P_CHORD, P_BASS, P_ROLL, P_LOOP, P_SOLO };
    static constexpr int SIDE = 340, RIGHT = 280, SECTIONS = 112, KEYS = 160, STRIP = SECTIONS + KEYS;   // wide arranger: mixer | screen | sounds, sections below
    int side() const { return SIDE; }
    Rectangle<int> group[4];
    static bool isAudio(const String& f) { return File(f).hasFileExtension("wav;mp3"); }
    bool isInterestedInFileDrag(const StringArray& files) override
    {
        for (auto& f : files) if (isAudio(f)) return true;
        return false;
    }
    void fileDragEnter(const StringArray& f, int x, int y) override { fileDragMove(f, x, y); }
    void fileDragMove(const StringArray&, int x, int y) override
    {
        loopView.dragOver = a.get("section") == P_CL && over(loopView, { x, y }) ? loopView.padAt(loopView.getLocalPoint(this, Point<int>(x, y))) : -1;
        loopView.repaint();
    }
    void fileDragExit(const StringArray&) override { loopView.dragOver = -1; loopView.repaint(); }
    bool over(Component& c, Point<int> p) { return c.isVisible() && getLocalArea(&c, c.getLocalBounds()).contains(p); }
    // where a dropped file goes: a sample slot, or the loop of a scene
    void filesDropped(const StringArray& files, int x, int y) override
    {
        File file;
        for (auto& f : files) if (isAudio(f)) { file = File(f); break; }
        if (file == File()) return;
        const Point<int> at(x, y);
        auto sample = [this, &file](int slot)
        { samplePage.error = a.samples.load(slot, file) ? String() : String("Could not read that file (WAV or MP3, up to 60 seconds)."); if (samplePage.error.isNotEmpty()) showPage(samplePage); };
        auto loopTo = [this, &file](int sc)
        {
            const bool ok = a.loops[a.loopPage.load()][sc].load(file);
            loopView.error = ok ? String() : String("Could not read this file (WAV or MP3, up to 2 minutes).");
            if (!ok) setParam("section", (float) P_LOOP);
            loopView.repaint();
        };
        if (page.isVisible() || presetPage.isVisible()) return;
        if (samplePage.isVisible())
        {
            for (int i = 0; i < SampleBank::SLOTS; ++i)
                if (samplePage.getLocalArea(this, Rectangle<int>(x, y, 1, 1)).intersects(samplePage.line(i))) sample(i);
            return;
        }
        if (a.get("section") == P_CL && over(loopView, at))
        {
            loopView.dragOver = -1;
            int k = loopView.padAt(loopView.getLocalPoint(this, at));
            if (k >= 0) a.clSel = k; else k = a.clSel.load();
            loopView.error = {};
            for (auto& f : files)
                if (isAudio(f) && k < Arp::CLOOPS)
                    if (!a.chordLoops[a.clPage.load()][k++].load(File(f))) loopView.error = "Could not read a file (WAV or MP3, up to 2 minutes).";
            loopView.repaint(); return;
        }
        for (int i = 0; i < SampleBank::PAD_COUNT; ++i) if (over(arranger.pad[i], at)) return sample(SampleBank::FIRST_PAD + i);
        for (int sc = 0; sc < Arp::SCENES; ++sc) if (over(arranger.sc[sc], at))
        {
            if (const int slot = Arp::sampleSlot(sc); slot >= 0) return sample(slot);   // intro, fill, ending
            return loopTo(sc);   // variation
        }
        if (over(loopView, at) || over(mixer.name[P_LOOP], at) || over(seg[0], at))
        {
            loopTo(a.scene.load());
            setParam("section", (float) P_LOOP);
        }
    }
    void colourise()
    {
        for (int i = 0; i < PARTS; ++i)
        {
            const Colour hue(partHue[i]);
            tint(*seg[0].buttons[i], partHue[i]); tint(mixer.name[i], partHue[i]);
            for (auto* sl : { &mixer.vol[i] }) { sl->setColour(Slider::thumbColourId, hue); sl->setColour(Slider::trackColourId, hue.withAlpha(0.45f)); }
            for (auto* m : { &mixer.m[i], &page.m[i] }) tint(*m, 0xffff5f63);
            for (auto* x : { &mixer.s[i], &page.s[i] }) tint(*x, 0xffffc53d);
            tint(mixer.syn[i], 0xff38d6cc);
        }
        tint(mixer.syn[P_CL], 0xff38d6cc);
        tint(arranger.sc[0], 0xff38d6cc); tint(arranger.sc[9], 0xffff5f63);
        for (int i = 1; i <= 4; ++i) { tint(arranger.sc[i], 0xff93e04c); tint(arranger.sc[i + 4], 0xffffa53d); }
        for (auto& q : arranger.pad) tint(q, 0xffff8a3d);
        tint(arranger.start, 0xff93e04c); tint(arranger.stop, 0xffff5f63);
        tint(arranger.shift, 0xffffc53d); tint(arranger.map, 0xff4fa8ff);
        tint(arranger.sampleBtn, 0xffff6fc8); tint(samplerBtn, 0xff38d6cc);
        tint(seg[1].pick, 0xff4fa8ff); tint(seg[2].pick, 0xffffc53d);
        for (auto* b : { &settings, &instBtn, &openBtn, &scanBtn }) tint(*b, 0xff4fa8ff);
        tint(sens, 0xff38d6cc); tint(mixBtn, 0xff4fa8ff); tint(setBtn, 0xff93e04c); tint(oneBar, 0xff93e04c); tint(clear, 0xffff5f63);
        tint(midiIn, 0xff4fa8ff); tint(midiOut, 0xff4fa8ff); tint(imp, 0xffb58cff); tint(exp, 0xffb58cff);
    }
    void setMenu()   // the saved projects; the first entry opens a new, empty one
    {
        auto files = PresetPage::folder().findChildFiles(File::findFiles, false, "*.sahra");
        files.sort();
        PopupMenu m;
        m.addItem(1, tr("EMPTY"), true, a.setName.isEmpty());
        m.addSeparator();
        for (int i = 0; i < files.size(); ++i)
        {
            const auto n = files[i].getFileNameWithoutExtension();
            m.addItem(i + 2, n, true, n == a.setName);
        }
        m.showMenuAsync(PopupMenu::Options().withTargetComponent(setBtn).withMinimumWidth(220),
                        [safe = Component::SafePointer<Editor>(this), files](int id)
        {
            if (safe == nullptr || id <= 0) return;
            if (id == 1) safe->a.newSet();
            else if (id - 2 < files.size()) safe->a.loadSet(files[id - 2]);
            safe->updateControls(); safe->resized(); safe->repaint();
        });
    }
    void showPage(Component& c)
    {
        c.setVisible(true); c.toFront(false); about.toFront(false);
    }
    bool keyPressed(const KeyPress& k) override
    {
        const int code = k.getKeyCode();
        if (code == KeyPress::spaceKey) { a.learn = -1; a.perform(a.run.load() || a.metronome.counting.load() ? Arp::T_STOP : Arp::T_START); return true; }
        if (const int t = a.learn.load(); t >= 0)
        {
            if (code == KeyPress::escapeKey) a.learn = -1; else a.assign(a.keyMap, t, code, 0);
            return true;
        }
        for (int t = 0; t < Arp::TARGETS; ++t) if (a.keyMap[t].load() == code) { a.perform(t); return true; }
        return false;
    }
    void updateControls()   // grey out whatever the current section does not use
    {
        riffer.showSource(gtrSource);
        const int sec = a.get("section");
        const bool used[] = { true, sec != 2, sec != 1, sec == 0, true, sec == 1, true, sec == 1, true, sec == 1, sec == 1, sec == 0 };
        for (int i = 0; i < 12; ++i) { knob[i].setEnabled(used[i]); labels[i + 6].setAlpha(used[i] ? 1.0f : 0.35f); }
        combo[1].setEnabled(sec == 0); labels[4].setAlpha(sec == 0 ? 1.0f : 0.35f);
    }
    struct Side { float sign, screenTop, screen; int rowsTop, rows; Rectangle<float> disc; };
    Side sideLayout() const   // everything stacks, so nothing overlaps at any window height
    {
        Side s;
        s.sign = 70.0f; s.screenTop = 76.0f + s.sign + 8.0f; s.screen = 0.0f;
        s.rowsTop = roundToInt(s.screenTop + s.screen + 10.0f); s.rows = 250;
        const float top = (float) (s.rowsTop + s.rows), bottom = (float) (getHeight() - STRIP - 154);   // bottom = top of the pads
        const float r = 0.84f * jlimit(28.0f, 90.0f, (bottom - top - 6.0f) * 0.5f), cy = (top + bottom) * 0.5f;
        s.disc = { SIDE * 0.5f - r, cy - r, 2 * r, 2 * r };
        return s;
    }
    Rectangle<float> discArea() const { return sideLayout().disc; }
    // the dial: master volume, or the tempo while SHIFT is on (drag up / right, or use the wheel)
    bool turning = false, turnTempo = false; double turnFrom = 0;
    bool onDial(Point<float> p) const { return p.getDistanceFrom(discArea().getCentre()) < discArea().getWidth() * 0.5f + 30; }
    void setDial(double value, bool tempo)
    {
        if (!tempo) a.desk.masterVol = jlimit(0, 100, roundToInt(value));
        else if (!a.hostTempo.load()) a.userBpm = jlimit(40.0, 250.0, value);   // inside a DAW the DAW sets the tempo
        repaint();
    }
    double dialValue(bool tempo) const { return tempo ? (a.hostTempo.load() ? a.bpmNow.load() : a.userBpm.load()) : (double) a.desk.masterVol.load(); }
    void mouseDrag(const MouseEvent& e) override
    {
        if (turning) setDial(std::round(turnFrom + (e.getDistanceFromDragStartX() - e.getDistanceFromDragStartY()) * 0.5), turnTempo);
    }
    void mouseUp(const MouseEvent&) override { turning = false; }
    void mouseDoubleClick(const MouseEvent& e) override { if (onDial(e.position) && !a.shift.load()) setDial(80, false); }
    void mouseWheelMove(const MouseEvent& e, const MouseWheelDetails& wheel) override
    {
        const bool tempo = a.shift.load();
        if (onDial(e.position) && wheel.deltaY != 0) setDial(dialValue(tempo) + (wheel.deltaY > 0 ? 1 : -1) * (tempo ? 1 : 2), tempo);
    }
    void mouseDown(const MouseEvent& e) override
    {
        if (!onDial(e.position)) return;
        turning = true; turnTempo = a.shift.load(); turnFrom = dialValue(turnTempo);
    }
    void drawScreen(Graphics& g, Rectangle<float> r)   // small status display under the signature
    {
        const char* names[] = { "INTRO", "VAR 1", "VAR 2", "VAR 3", "VAR 4", "FILL 1", "FILL 2", "FILL 3", "FILL 4", "ENDING" };
        const int now = a.scene.load(), next = a.queued.load(), step = a.playStep.load();
        const Colour dim = gAccent == 6 ? K(accents[6]) : ::dim;
        const Colour hue(gAccent == 6 ? accents[6] : now == 0 ? 0xff38d6cc : now == 9 ? 0xffff5f63 : now >= 5 ? 0xffffa53d : 0xff93e04c);
        g.setColour(K(gAccent == 6 ? 0xff29292d : 0xff030405)); g.fillRoundedRectangle(r, 8.0f);
        g.setColour(gAccent == 6 ? K(0xff3d3d43) : hue.withAlpha(0.45f)); g.drawRoundedRectangle(r, 8.0f, 1.2f);
        auto in = r.reduced(12, 10).toNearestInt();
        {
            const int m = a.get("meter"), id = a.shownChord.load() - 1;
            auto in = r.reduced(14, 6).toNearestInt();
            auto row_ = in.removeFromBottom(10);   // beat lights: a full line under the read-out
            const int whole = in.getWidth();
            auto cell = [&](int percent, const String& label, const String& value, Colour colour, float size)
            {
                auto c = in.removeFromLeft(whole * percent / 100);
                if (c.getX() > r.getX() + 20) { g.setColour(Colours::white.withAlpha(0.1f)); g.fillRect(c.getX() - 7, c.getY() + 3, 1, c.getHeight() - 6); }
                c.removeFromRight(12);
                g.setColour(dim); g.setFont(uiFont(10.0f, true)); g.drawText(label, c.removeFromTop(13), Justification::centredLeft);
                g.setColour(gAccent == 6 ? dim : colour); g.setFont(displayFont(size)); g.drawText(value, c, Justification::centredLeft);
            };
            cell(30, "SET", a.setName.isEmpty() ? String("-") : a.setName, gAccent == 6 ? dim : K(0xff93e04c), 20.0f);
            cell(23, next >= 0 ? "NEXT: " + String(names[next]) : String(step >= 0 ? "PLAYING" : "STOPPED"), names[now], hue, 26.0f);
            cell(21, "TEMPO", String(a.bpmNow.load(), 1), K(0xffffc53d), 24.0f);
            cell(12, "METER", String(meterNum[m]) + "/" + String(meterDen[m]), K(0xff4fa8ff), 22.0f);
            cell(14, "CHORD", step >= 0 && id >= 0 ? roots[id / 6] + quals[id % 6] : String("-"), K(0xffb58cff), 24.0f);
            const double bar = meterNum[m] * 4.0 / meterDen[m], beat = 4.0 / meterDen[m];
            const int beats = meterNum[m], on = step < 0 ? -1 : (int) (std::fmod(step * speedLen[a.get("speed")], bar) / beat);
            auto lights = row_;
            const int w = lights.getWidth() / jmax(1, beats);
            for (int i = 0; i < beats; ++i)
            {
                g.setColour(i == on ? (i == 0 ? K(0xffff5f63) : hue) : Colours::white.withAlpha(0.12f));
                g.fillRoundedRectangle(lights.removeFromLeft(w).reduced(2, 0).toFloat(), 3.0f);
            }
            return;
        }
        const bool small = r.getHeight() < 180.0f;
        g.setColour(hue); g.setFont(displayFont(small ? 22.0f : 28.0f)); g.drawText(names[now], in.removeFromTop(small ? 28 : 38), Justification::centredLeft);
        g.setColour(dim); g.setFont(uiFont(11.0f, true));
        g.drawText(next >= 0 ? "NEXT: " + String(names[next]) : String(step >= 0 ? "PLAYING" : "STOPPED"), in.removeFromTop(small ? 14 : 18), Justification::centredLeft);
        const int rowH = jlimit(16, 28, (in.getHeight() - 22) / 3);
        auto row = [&](const String& label, const String& value, Colour colour)
        {
            auto line = in.removeFromTop(rowH);
            g.setColour(dim); g.setFont(uiFont(11.0f, true)); g.drawText(label, line, Justification::centredLeft);
            g.setColour(gAccent == 6 ? dim : colour); g.setFont(uiFont(jmin(17.0f, rowH * 0.8f), true)); g.drawText(value, line, Justification::centredRight);
        };
        in.removeFromTop(small ? 2 : 6);
        const int m = a.get("meter"), id = a.shownChord.load() - 1;
        row("TEMPO", String(a.bpmNow.load(), 1), K(0xffffc53d));
        row("METER", String(meterNum[m]) + "/" + String(meterDen[m]), K(0xff4fa8ff));
        row("CHORD", step >= 0 && id >= 0 ? roots[id / 6] + quals[id % 6] : String("-"), K(0xffb58cff));
        // one light per beat
        const double bar = meterNum[m] * 4.0 / meterDen[m], beat = 4.0 / meterDen[m];
        const int beats = meterNum[m], on = step < 0 ? -1 : (int) (std::fmod(step * speedLen[a.get("speed")], bar) / beat);
        auto lights = in.removeFromTop(20);
        const int w = lights.getWidth() / beats;
        for (int i = 0; i < beats; ++i)
        {
            g.setColour(i == on ? (i == 0 ? K(0xffff5f63) : hue) : Colours::white.withAlpha(0.09f));
            g.fillRoundedRectangle(lights.removeFromLeft(w).reduced(2, 6).toFloat(), 3.0f);
        }
    }
    void drawSidebar(Graphics& g)
    {
        const float h = (float) getHeight();
        const bool neon = gTheme != 1;
        ColourGradient plate(K(neon ? 0xff1d3347 : 0xff747578), 0, 64, K(neon ? 0xff070d15 : 0xff252628), 0, h, false);
        plate.addColour(0.3, K(neon ? 0xff152839 : 0xff5c5d60));
        if (gTheme == 2) plate = ColourGradient(panel, 0, 64, panel, 0, h, false);
        g.setGradientFill(plate);
        g.fillRect(0.0f, 64.0f, (float) SIDE - 2, h - STRIP - 64);
        brushed(g, { 0.0f, 64.0f, (float) SIDE - 2, h - STRIP - 64 }, 0.2f);
        g.setColour(noteCol);   // signature straight on the panel, no frame
        g.setImageResamplingQuality(Graphics::highResamplingQuality);
        const auto side_ = sideLayout();
        g.drawImage(sign, Rectangle<float>(10, 76, SIDE - 22, side_.sign), RectanglePlacement::centred, true);
        screw(g, 18, h - STRIP - 14); screw(g, SIDE - 16, h - STRIP - 14);

        // big 3D selector: shadow, knurled collar, chrome bevel, domed cap
        const auto d = discArea();
        const auto c = d.getCentre();
        const float R = d.getWidth() * 0.5f;
        auto ring = [&](float rad, float dy = 0) { return Rectangle<float>(c.x - rad, c.y - rad + dy, 2 * rad, 2 * rad); };
        const bool tempo = a.shift.load();
        const float level = (float) (tempo ? jlimit(0.0, 1.0, (dialValue(true) - 40.0) / 210.0) : dialValue(false) / 100.0);
        const String caption = tempo ? "TEMPO" : "VOL", number = String(roundToInt(dialValue(tempo)));
        if (gAccent == 6)   // studio: the same flat knob as the small ones
        {
            const float at = MathConstants<float>::pi * 0.75f * (level * 2.0f - 1.0f);
            g.setColour(K(0xff333338)); g.fillEllipse(ring(R));
            g.setColour(K(0xff5a5a61)); g.drawEllipse(ring(R), 3.0f);
            g.setColour(K(0xffc4c4ca)); g.drawLine(c.x + std::sin(at) * R * 0.6f, c.y - std::cos(at) * R * 0.6f, c.x + std::sin(at) * R * 0.88f, c.y - std::cos(at) * R * 0.88f, 3.0f);
            g.setFont(uiFont(R * 0.22f, true)); g.drawText(caption, ring(R).translated(0, -R * 0.17f).toNearestInt(), Justification::centred);
            g.setFont(uiFont(R * 0.36f, true)); g.drawText(number, ring(R).translated(0, R * 0.19f).toNearestInt(), Justification::centred);
            }
        if (gAccent != 6) {   // raised dial: soft shadow, side wall, bevel and domed cap
        for (int i = 10; i > 0; --i) { g.setColour(Colours::black.withAlpha(0.11f)); g.fillEllipse(ring(R + i * 0.7f, 3.0f + i * 0.7f)); }
        g.setGradientFill(ColourGradient(K(0xff4a4e57), c.x, c.y - R, K(0xff050608), c.x, c.y + R, false));
        g.fillEllipse(ring(R));
        g.setGradientFill(ColourGradient(K(0xff777d89), c.x - R * 0.6f, c.y - R * 0.7f, K(0xff0c0d10), c.x + R * 0.6f, c.y + R * 0.7f, false));
        g.fillEllipse(ring(R - 4));
        ColourGradient dome(K(0xff3b404a), c.x - R * 0.3f, c.y - R * 0.45f, K(0xff0d0f13), c.x + R * 0.75f, c.y + R * 0.75f, true);
        g.setGradientFill(dome); g.fillEllipse(ring(R - 10));
        g.setGradientFill(ColourGradient(Colours::white.withAlpha(0.2f), c.x, c.y - R + 12, Colours::white.withAlpha(0.0f), c.x, c.y - 6, false));
        g.fillEllipse(c.x - R * 0.56f, c.y - R + 13, R * 1.12f, R * 0.62f);
        {
            const float end = MathConstants<float>::pi * 0.75f, at = -end + 2 * end * level;
            g.setColour(Colours::white);
            g.drawLine(c.x + std::sin(at) * R * 0.55f, c.y - std::cos(at) * R * 0.55f, c.x + std::sin(at) * R * 0.92f, c.y - std::cos(at) * R * 0.92f, jmax(3.0f, R * 0.08f));
        }
        const auto upper = d.translated(0, -R * 0.17f).toNearestInt(), lower = d.translated(0, R * 0.19f).toNearestInt();
        g.setColour(Colours::white.withAlpha(0.7f)); g.setFont(uiFont(R * 0.2f, true)); g.drawText(caption, upper, Justification::centred);
        g.setColour(tempo ? K(0xffffc53d) : Colours::white); g.setFont(displayFont(R * 0.34f)); g.drawText(number, lower, Justification::centred);
        }
        drawScreen(g, { SIDE + 16.0f, 68.0f, (float) getWidth() - SIDE - RIGHT - 292.0f, 68.0f });
        g.setColour(K(0xff121419)); g.fillRoundedRectangle(12, h - STRIP - 40, SIDE - 26, 20, 3);
        g.setColour(text); g.setFont(uiFont(13.0f)); g.drawText(a.gName.isEmpty() ? String("Default") : a.gName, 16, (int) h - STRIP - 40, SIDE - 34, 20, Justification::centred);
        // brand name is already in the top bar
//        g.setColour(dim); g.setFont(displayFont(22.0f)); g.drawText("SAHRA", 12, (int) h - 44, SIDE - 26, 34, Justification::centred);
    }
    void paint(Graphics& g) override
    {
        const float w = (float) getWidth(), h = (float) getHeight(), x0 = (float) side();
        g.fillAll(bg);
        g.setGradientFill(ColourGradient(K(0xff34363c), 0, 0, K(0xff121316), 0, h, false)); g.fillAll(); brushed(g, { 0.0f, 0.0f, w, h }, 0.12f);
        if (gTheme == 1)
        {
            g.setGradientFill(ColourGradient(K(0xff808185), 0, 0, K(0xff626366), 0, 62, false));
            g.fillRect(0.0f, 0.0f, w, 62.0f);
            brushed(g, { 0.0f, 0.0f, w, 62.0f }, 0.22f);
        }
        auto card = [&](Rectangle<float> r)
        {
            g.setGradientFill(ColourGradient(th(0xff1a2e3c), 0, r.getY(), th(0xff111f2c), 0, r.getBottom(), false));
            const float corner = gTheme == 1 ? 6.0f : 14.0f;
            if (gTheme == 1) g.setGradientFill(ColourGradient(K(0xff2c2d2f), r.getCentreX(), r.getCentreY(), K(0xff1b1c1e), r.getX(), r.getY(), true));
            g.fillRoundedRectangle(r, corner);
            brushed(g, r.reduced(3), 0.09f);
            g.setColour(gTheme == 1 ? K(0xff15161a) : th(0xff2a4152)); g.drawRoundedRectangle(r, corner, gTheme == 1 ? 2.0f : 1.0f);
        };
        card({ x0 + 10, 64.0f, w - x0 - RIGHT - 20, 76.0f });
        g.setColour(K(gAccent == 6 ? 0xff222225 : 0xff05070a)); g.fillRoundedRectangle(x0 + 16, 68.0f, w - x0 - RIGHT - 32, 68.0f, 8.0f);
        card(roll.getBounds().expanded(8).toFloat());
        card({ w - RIGHT, 64.0f, RIGHT - 10.0f, h - STRIP - 64 });
        card({ 10.0f, h - STRIP + 4, w - 20, SECTIONS - 12.0f });
        card({ 10.0f, h - KEYS - 4, w - 20, KEYS + 0.0f });
        g.setColour(K(0xff8c1420)); g.fillRect(14.0f, h - KEYS - 1, w - 28, 4.0f);
        card({ 8.0f, 64.0f, SIDE - 14.0f, 4.0f });
        if (gAccent == 5)   // stage: brushed front panel
        {
            g.setGradientFill(ColourGradient(K(0xff181a1f), 0, 0, K(0xff0b0c0f), 0, 62, false));
            g.fillRect(0.0f, 0.0f, w, 62.0f);
            brushed(g, { 0.0f, 0.0f, w, 62.0f }, 0.16f);
            g.setColour(noteCol.withAlpha(0.8f)); g.fillRect(0.0f, 62.0f, w, 1.5f);
        }
        if (gAccent == 4)   // night: a clear frame around every control block
        {
            g.setColour(Colours::white.withAlpha(0.13f));
            for (int i = 0; i < 3; ++i)
            {
                g.drawRoundedRectangle(labels[i].getBounds().getUnion(seg[i].getBounds()).toFloat().expanded(5.0f, 2.0f), 8.0f, 1.0f);
            }
            for (auto& m : group) g.drawRoundedRectangle(m.toFloat().expanded(2.0f), 7.0f, 1.0f);
        }
        
        const char* titles[] = { "MAIN", "GROOVE", "ARP", "GUITAR" };
        for (int i = 0; i < 4; ++i)   // engraved knob modules
        {
            const auto m = group[i].toFloat();
            g.setColour(Colours::black.withAlpha(0.28f)); g.fillRoundedRectangle(m, 5);
            g.setColour(Colours::white.withAlpha(0.14f)); g.drawRoundedRectangle(m, 5, 1.0f);
            const bool live = i < 2 || (i == 2 && a.get("section") == 0) || (i == 3 && a.get("section") == 1);
            const uint32 moduleHue[] = { 0xff4fa8ff, 0xffffc53d, partHue[P_ARP], partHue[P_GTR] };
            g.setColour(Colour(moduleHue[i]).withAlpha(live ? 0.95f : 0.3f)); g.setFont(uiFont(10.0f, true).withExtraKerningFactor(0.2f));
            g.drawText(tr(titles[i]), group[i].withHeight(15), Justification::centred);
        }
        drawSidebar(g);
        const Colour ink = gTheme == 1 ? K(0xff0f1011) : noteCol;
        g.setColour(ink); g.setFont(displayFont(20.0f));
        g.drawText("VAHID Arranger", 76, 8, 320, 30, Justification::centredLeft);
        g.setColour(gTheme == 1 ? ink : dim); g.setFont(uiFont(10.0f, true).withExtraKerningFactor(0.25f));
        g.drawFittedText("ARP + GUITAR + CHORD + BASS + DRUM + LOOP", 77, 38, 254, 16, Justification::centredLeft, 1, 0.6f);
    }
    void resized() override
    {
        auto r = getLocalBounds().withTrimmedLeft(side()).withTrimmedRight(RIGHT).reduced(16, 0);
        r.removeFromBottom(STRIP);
        fx.setBounds(getLocalBounds()); about.setBounds(getLocalBounds()); page.setBounds(getLocalBounds().withTrimmedTop(64));
        samplePage.setBounds(page.getBounds()); presetPage.setBounds(page.getBounds()); rackPage.setBounds(page.getBounds()); samplerPage.setBounds(page.getBounds());
        settings.setBounds(getWidth() - 596, 16, 88, 30);
        setBtn.setBounds(338, 16, 58, 30);
        transport.setBounds(404, 16, getWidth() - 596 - 8 - 404 - 130, 30);
        transposeBox.setBounds(getWidth() - 596 - 8 - 124, 16, 124, 30);
        transport.panic.setBounds(getWidth() - 180, 16, 60, 30);
        transport.devices.setBounds(getWidth() - 114, 16, 100, 30);
        instBtn.setBounds(getWidth() - 500, 16, 180, 30);
        openBtn.setBounds(getWidth() - 314, 16, 60, 30);
        scanBtn.setBounds(getWidth() - 250, 16, 62, 30);
        r.removeFromTop(70);
        auto row = r.removeFromTop(62);
        seg[0].setVisible(false); labels[0].setVisible(false);   // sections live in the side mixer
        {
            auto right = row.removeFromRight(248);
            Component* items[] = { &combo[0], &seg[1] };
            Label* names[] = { &labels[3], &labels[1] };
            const int widths[] = { 110, 120 };
            for (int i = 0; i < 2; ++i)
            {
                auto cell = right.removeFromLeft(widths[i]).translated(0, 7); right.removeFromLeft(8);   // centred beside the screen
                names[i]->setBounds(cell.removeFromTop(18));
                items[i]->setBounds(cell.withHeight(30));
            }
        }
        r.removeFromTop(10);
        {
            auto tabs = r.removeFromTop(30);
            const int tw = tabs.getWidth() / PARTS;
            for (auto& t : tab) t.setBounds(tabs.removeFromLeft(tw).reduced(2, 0));
        }
        r.removeFromTop(8);
        arranger.setBounds(getLocalBounds());
        {
            auto right = Rectangle<int>(getWidth() - RIGHT, 64, RIGHT - 10, getHeight() - STRIP - 64).reduced(12, 10);
            auto pair = [&](Component& x, Component& y, int height)
            {
                auto line_ = right.removeFromTop(height); right.removeFromTop(6);
                x.setBounds(line_.removeFromLeft(line_.getWidth() / 2 - 3)); line_.removeFromLeft(6); y.setBounds(line_);
            };
            mixBtn.setBounds(right.removeFromBottom(56));
            pair(arranger.shift, arranger.map, 34);
            labels[5].setBounds(right.removeFromTop(22));
            for (int k = 0; k < LEADS; ++k)   // two columns: sounds 1-5 and 6-10
                arranger.lead[k].setBounds(right.getX() + (k / 5) * (right.getWidth() / 2 + 3), right.getY() + (k % 5) * 44, right.getWidth() / 2 - 3, 40);
            right.removeFromTop(5 * 44);
            right.removeFromTop(12);
            pair(arranger.sampleBtn, samplerBtn, 44);
            right.removeFromTop(12);
            // tool keys: half as wide as the others, four to a row, so they read as a different group
            Component* tools[] = { &midiOut, &midiIn, &imp, &exp, &oneBar, &clear, &sens, &piano };
            const int cw = right.getWidth() / 4;
            for (int i = 0; i < 8; ++i)
            {
                tools[i]->getProperties().set("mini", true);
                tools[i]->setBounds(right.getX() + (i % 4) * cw + 2, right.getY() + (i / 4) * 46, cw - 4, 42);
            }
            right.removeFromTop(2 * 46 + 12);
            labels[2].setBounds(right.removeFromTop(18));   // HOLD START
            seg[2].setBounds(right.removeFromTop(34).reduced(2, 0));
        }
        row = r.removeFromTop(96);
        const int order[] = { 0, 1, 2, 4, 6, 8, 3, 11, 5, 7, 9, 10 }, count[] = { 3, 3, 2, 4 };
        const int gap = 8, kw = (r.getWidth() - 3 * gap) / 12;
        for (int gr = 0, n = 0; gr < 4; ++gr)
        {
            group[gr] = row.removeFromLeft(kw * count[gr]); row.removeFromLeft(gap);
            auto inner = group[gr].withTrimmedTop(14);
            for (int k = 0; k < count[gr]; ++k, ++n)
            {
                auto cell = inner.removeFromLeft(kw);
                labels[order[n] + 6].setBounds(cell.removeFromTop(16));
                knob[order[n]].setBounds(cell.reduced(4, 0));
            }
        }
        knob[1].getProperties().set("note", true);
        pats.vertical = true;
        pats.setBounds({});
        for (int k = 0; k < LEADS; ++k)
        {
            arranger.lead[k].toFront(false);
        }
        pats.resized();
        mixer.setBounds(14, sideLayout().rowsTop, SIDE - 30, sideLayout().rows);
        mixer.toFront(false);
        arranger.layout({ 16, getHeight() - STRIP - 154, SIDE - 32, 108 }, { 10, getHeight() - STRIP + 4, getWidth() - 20, SECTIONS - 12 });
        {
            const Rectangle<int> k(14, getHeight() - KEYS + 3, getWidth() - 28, KEYS - 9);
            keyboard.setBounds(k);
        }
        labels[5].setVisible(true);
        riffer.setBounds(getLocalBounds());
        liveView.setBounds(r.reduced(2, 8));   // covers the whole editor card
        piano.setToggleState(liveView.isVisible(), dontSendNotification);
        showViews();
        updateControls();
        const int sec = a.get("section");
        const bool gtrOn = sec == 1 || sec == P_CHORD || sec == P_BASS;
        for (auto& b : bars) b.setVisible(gtrOn && !liveView.isVisible());
        gtrSource.setVisible(sec == P_GTR && !liveView.isVisible()); riffer.showSource(gtrSource);
        if (gtrOn)
        {
            auto slots = r.removeFromTop(44).reduced(8, 3);
            if (sec == P_GTR) gtrSource.setBounds(slots.removeFromRight(180).reduced(3, 0));
            const int bw = slots.getWidth() / BARS;
            for (auto& b : bars) b.setBounds(slots.removeFromLeft(bw));
        }
        roll.setBounds(r.reduced(8, 14));
        for (auto* c : std::initializer_list<Component*> { &arpView, &chordView, &bassView, &loopView, &soloView, &pianoRoll }) c->setBounds(roll.getBounds());
        labels[4].setBounds(arpView.getX() + 8, arpView.getY() + 2, 46, 26);
        combo[1].setBounds(arpView.getX() + 56, arpView.getY() + 2, 104, 26);
        for (Component* c : { (Component*) &labels[4], (Component*) &combo[1] }) c->toBehind(&page);
        if (loopView.editing)
        {
            loopView.setBounds(0, 64, getWidth(), getHeight() - 64 - STRIP);
            loopView.toFront(false);   // above the mixer and sound keys, below any open page
        }
        // an open page stays over the mixer and the sound keys, which were just brought to the front
        for (Component* c : std::initializer_list<Component*> { &page, &samplePage, &presetPage, &rackPage, &samplerPage, &about })
            if (c->isVisible()) c->toFront(false);
        if (riffer.isVisible()) riffer.toFront(false);
    }
    // right-click on LEAD: pick one of the ten sounds and open its own sampler
    void leadMenu(Component& at)
    {
        PopupMenu m;
        m.addSectionHeader("Sampler for");
        for (int i = 0; i < LEADS; ++i)
        {
            const auto& files = a.synth.smp[PARTS + i].files;
            m.addItem(i + 1, "LEAD " + String(i + 1) + (files.isEmpty() ? String() : "   -   " + File(files[0]).getFileNameWithoutExtension()), true, a.leadSlot.load() == i);
        }
        m.showMenuAsync(PopupMenu::Options().withTargetComponent(at), [safe = Component::SafePointer<Component>(this), this](int r)
        {
            if (safe == nullptr || r <= 0) return;
            a.leadSlot = r - 1;
            samplerPage.part = P_SOLO; samplerPage.sync(); showPage(samplerPage);
        });
    }
    void pageMenu(int part, Component& at)
    {
        showPageMenu(a, at, part == P_CL, [this, part] { liveView.setVisible(false); setParam("section", (float) part); loopView.pageChanged(); resized(); repaint(); });
    }
    void showViews()
    {
        const int sec = a.get("section");
        for (int i = 0; i < PARTS; ++i)
        {
            tab[i].setColour(TextButton::buttonOnColourId, K(partHue[tabPart[i]]).withAlpha(0.55f));
            tab[i].setToggleState(sec == tabPart[i] && !liveView.isVisible(), dontSendNotification);
        }
        arpView.setVisible(sec == P_ARP); combo[1].setVisible(sec == P_ARP); labels[4].setVisible(sec == P_ARP); roll.setVisible(sec == P_GTR || sec == P_DRUM);
        chordView.setVisible(sec == P_CHORD); bassView.setVisible(sec == P_BASS); loopView.setVisible(sec == P_LOOP || sec == P_CL); soloView.setVisible(sec == P_SOLO); pianoRoll.setVisible(sec == P_ROLL);
        midiOut.setEnabled(sec != P_LOOP && sec != P_SOLO && sec != P_CL && sec != P_ROLL);
        if (liveView.isVisible())
            for (auto* c : std::initializer_list<Component*> { &arpView, &combo[1], &labels[4], &roll, &chordView, &bassView, &loopView, &soloView, &pianoRoll }) c->setVisible(false);
    }
};

AudioProcessorEditor* Arp::createEditor() { editorMade = true; return new Editor(*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Arp(); }
