// Time-stretch without changing pitch. Attacks (drum hits) are copied untouched and placed on the new
// time grid; only what lies between them is stretched (WSOLA). "circular" is for seamless loops.
static std::vector<int> findOnsets(const AudioBuffer<float>& in, double rate)
{
    const int n = in.getNumSamples(), block = 256, count = n / block, gap = (int) (0.06 * rate);
    std::vector<float> energy((size_t) jmax(0, count), 0.0f);
    float peak = 0;
    for (int k = 0; k < count; ++k)
    {
        float sum = 0;   // energy of the difference signal: sharp on hits
        for (int i = jmax(1, k * block); i < (k + 1) * block; ++i)
        {
            const float d = in.getSample(0, i) + in.getSample(1, i) - in.getSample(0, i - 1) - in.getSample(1, i - 1);
            sum += d * d;
        }
        energy[(size_t) k] = sum; peak = jmax(peak, sum);
    }
    std::vector<int> found { 0 };
    for (int k = 1; k < count; ++k)
    {
        float before = 0; const int from = jmax(0, k - 8);
        for (int j = from; j < k; ++j) before += energy[(size_t) j];
        before /= (float) (k - from);
        if (!(energy[(size_t) k] > 3.0f * before && energy[(size_t) k] > 0.02f * peak)) continue;
        auto edge = [&](int i) { return std::abs(in.getSample(0, i) + in.getSample(1, i) - in.getSample(0, i - 1) - in.getSample(1, i - 1)); };
        const int lo = jmax(1, k * block - block / 2), hi = jmin(n, (k + 1) * block);
        float top = 0; for (int i = lo; i < hi; ++i) top = jmax(top, edge(i));
        int at = lo; while (at < hi - 1 && edge(at) < 0.3f * top) ++at;   // the exact start of the hit
        at = jmax(0, at - (int) (0.001 * rate));
        if (at - found.back() >= gap) found.push_back(at);
    }
    return found;
}
static AudioBuffer<float> timeStretch(const AudioBuffer<float>& in, int outLen, double rate, bool circular)
{
    const int inLen = in.getNumSamples(), N = 2048, hop = N / 2, seek = 512;
    AudioBuffer<float> out(2, outLen);
    out.clear();
    if (inLen <= 0 || outLen <= 0) return out;
    auto index = [&](int i) { return circular ? ((i % inLen) + inLen) % inLen : (i >= 0 && i < inLen ? i : -1); };
    auto get = [&](int c, int i) { const int k = index(i); return k < 0 ? 0.0f : in.getSample(c, k); };
    if (std::abs(outLen - inLen) < jmax(2, inLen / 1000))   // same tempo: keep the original audio
    {
        for (int c = 0; c < 2; ++c) for (int i = 0; i < outLen; ++i) out.setSample(c, i, get(c, i));
        return out;
    }
    std::vector<float> mono((size_t) inLen), win((size_t) N);
    for (int i = 0; i < inLen; ++i) mono[(size_t) i] = in.getSample(0, i) + in.getSample(1, i);
    for (int i = 0; i < N; ++i) win[(size_t) i] = 0.5f - 0.5f * std::cos(MathConstants<float>::twoPi * i / N);
    auto m = [&](int i) { const int k = index(i); return k < 0 ? 0.0f : mono[(size_t) k]; };
    const auto onsets = findOnsets(in, rate);
    const double scale = (double) outLen / inLen;
    const int attack = (int) (0.035 * rate), fade = (int) (0.005 * rate);
    for (size_t s = 0; s < onsets.size(); ++s)
    {
        const int a = onsets[s], b = s + 1 < onsets.size() ? onsets[s + 1] : inLen;
        const int oa = (int) std::llround(a * scale), ob = s + 1 < onsets.size() ? (int) std::llround(b * scale) : outLen;
        const int len = ob - oa, head = jmin(attack, len, b - a);
        if (len <= 0) continue;
        for (int c = 0; c < 2; ++c) for (int i = 0; i < head; ++i) out.setSample(c, oa + i, get(c, a + i));
        const int rest = len - head;
        if (rest > 0)
        {
            const int from = a + head;
            const double ratio = (double) (b - from) / rest;
            std::vector<float> l((size_t) rest, 0.0f), r((size_t) rest, 0.0f), weight((size_t) rest, 0.0f);
            int prev = from - hop;
            for (int start = -hop; start < rest; start += hop)
            {
                int pos = start <= 0 ? from + start : from + (int) std::llround(start * ratio);
                auto src = [&](int i) { return i >= b ? 2 * b - 1 - i : i; };   // never read the next hit early (no double attacks)
                if (start > 0)
                {
                    pos = jmin(pos, jmax(from, b - hop));
                    const int want = prev + hop;   // what would naturally follow the last frame
                    double best = -1e30; int chosen = pos;
                    for (int d = -seek; d <= seek; d += 4)
                    {
                        double sum = 0, power = 1.0e-9;
                        for (int i = 0; i < hop; i += 4) { const float x = m(src(pos + d + i)); sum += x * m(src(want + i)); power += x * x; }
                        const double match = sum / std::sqrt(power);
                        if (match > best) { best = match; chosen = pos + d; }
                    }
                    pos = chosen;
                }
                prev = pos;
                for (int i = jmax(0, -start); i < N && start + i < rest; ++i)
                {
                    const size_t to = (size_t) (start + i);
                    l[to] += get(0, src(pos + i)) * win[(size_t) i]; r[to] += get(1, src(pos + i)) * win[(size_t) i]; weight[to] += win[(size_t) i];
                }
            }
            for (int i = 0; i < rest; ++i)
            {
                const float w = jmax(0.001f, weight[(size_t) i]);
                out.setSample(0, oa + head + i, l[(size_t) i] / w); out.setSample(1, oa + head + i, r[(size_t) i] / w);
            }
        }
        const int f = jmin(fade, rest);   // glide into the next attack
        for (int c = 0; c < 2; ++c) for (int i = 0; i < f; ++i)
        {
            const int to = ob - f + i; const float t = (float) (i + 1) / f;
            out.setSample(c, to, out.getSample(c, to) * (1 - t) + get(c, b - f + i) * t);
        }
    }
    return out;
}
// "drums_90bpm.wav" -> 90, else 0
static double bpmFromName(const File& f)
{
    const auto name = f.getFileNameWithoutExtension().toLowerCase();
    if (!name.contains("bpm")) return 0;
    const double v = name.upToFirstOccurrenceOf("bpm", false, false).trimCharactersAtEnd(" _-")
                         .retainCharacters("0123456789 _-.").fromLastOccurrenceOf("_", false, false)
                         .fromLastOccurrenceOf("-", false, false).fromLastOccurrenceOf(" ", false, false).getDoubleValue();
    return v > 30 && v < 300 ? v : 0;
}
// how long a loop / sample / pad plays before it ends (0 = all of it); beats and bars follow the METER
static const StringArray playLengths { "Full length", "1 beat", "2 beats", "3 beats", "1 bar", "2 bars", "3 bars", "4 bars" };
static double lengthQuarters(int code, double beat, double bar) { return code <= 0 ? 0.0 : code <= 3 ? code * beat : (code - 3) * bar; }
// quarter notes per sample, per beat, per bar; grid = position on the bar grid, song = position since the song started (-1 = stopped)
struct PlayClock { double inc = 0.00005, beat = 1.0, bar = 4.0, grid = -1.0, song = -1.0; };
