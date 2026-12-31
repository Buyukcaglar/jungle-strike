// SPDX-License-Identifier: GPL-3.0-or-later
// The Roland synthesizers behind the MPU-401.
//   MT-32 / CM-32L: Munt's mt32emu (LGPL-2.1-or-later), https://github.com/munt/munt
//   Sound Canvas (SC-55, SC-55mk2 and others): Nuked-SC55 by nukeykt, in J.C. Moyer's library form (GPL-2.0-or-later),
//   https://github.com/jcmoyer/Nuked-SC55
//   or, for the Sound Canvas, a SoundFont: TinySoundFont by Bernhard Schelling (MIT), third_party/tsf
// The first two recognise ROMs by their hashes, so the files may have any names, in any folder below the one given.
#include "synth.h"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "mt32emu.h"

#include "common/rom_loader.h"
#include "emu.h"
#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <pthread.h>
extern "C" void vita_log(const char *fmt, ...);
#endif

#define TSF_IMPLEMENTATION
#define TSF_STATIC
#define TSF_NO_STDIO
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "tsf.h"
#pragma GCC diagnostic pop

namespace fs = std::filesystem;

namespace {

int out_rate = 48000;
int used = SYNTH_NONE;
FILE *record;                                    // the test: bytes with the frame they came at
unsigned long long frames_made;

/* ---- MT-32 -------------------------------------------------------------------------------------------- */
struct Mt32 {
    std::vector<uint8_t> control, pcm;
    std::string name = "MT-32: no ROMs found";
    bool found = false;
    mt32emu_context ctx = nullptr;

    void find(const fs::path &dir)
    {
        // the machines in the order they are preferred; a game of 1995 wrote for any of them
        static const char *const machines[] = { "mt32_1_07", "mt32_1_06", "mt32_1_05", "mt32_1_04", "mt32_bluer", "mt32_2_07",
                                                "mt32_2_06", "mt32_2_04", "mt32_2_03", "cm32l_1_02", "cm32l_1_00", "cm32ln_1_00" };
        std::vector<std::vector<uint8_t>> files;
        std::error_code e;
        for (fs::recursive_directory_iterator it(dir, e), end; !e && it != end; it.increment(e)) {
            if (!it->is_regular_file(e)) continue;
            const auto size = it->file_size(e);
            if (size != 32768 && size != 65536 && size != 131072 && size != 262144 && size != 524288 && size != 1048576) continue;
            std::ifstream f(it->path(), std::ios::binary);
            std::vector<uint8_t> d((size_t)size);
            if (f.read((char *)d.data(), (std::streamsize)size)) files.push_back(std::move(d));
        }
        for (const char *m : machines) {
            const std::vector<uint8_t> *c = nullptr, *p = nullptr;
            const char *what = nullptr;
            for (const auto &d : files) {
                mt32emu_rom_info i;
                if (mt32emu_identify_rom_data(&i, d.data(), d.size(), m) != MT32EMU_RC_OK) continue;
                if (i.control_rom_id && !c) { c = &d; what = i.control_rom_description; }
                if (i.pcm_rom_id && !p) p = &d;
            }
            if (c && p) {
                control = *c; pcm = *p; found = true;
                name = std::string(std::strncmp(m, "cm32", 4) ? "MT-32" : "CM-32L") + " (" + (what ? what : m) + ")";
                return;
            }
        }
    }
    bool open()
    {
        if (ctx) return true;
        if (!found) return false;
        ctx = mt32emu_create_context(mt32emu_report_handler_i{ nullptr }, nullptr);
        mt32emu_add_rom_data(ctx, control.data(), control.size(), nullptr);
        mt32emu_add_rom_data(ctx, pcm.data(), pcm.size(), nullptr);
        mt32emu_set_stereo_output_samplerate(ctx, out_rate);
        mt32emu_set_samplerate_conversion_quality(ctx, MT32EMU_SRCQ_GOOD);
        if (mt32emu_open_synth(ctx) != MT32EMU_RC_OK) { mt32emu_free_context(ctx); ctx = nullptr; found = false; name = "MT-32: the ROMs do not work"; return false; }
        return true;
    }
    void byte(uint8_t b) { if (ctx) mt32emu_parse_stream(ctx, &b, 1); }
    void render(int16_t *lr, int n) { mt32emu_render_bit16s(ctx, lr, (mt32emu_bit32u)n); }
};

/* ---- Sound Canvas ------------------------------------------------------------------------------------- */
struct Sc55 {
    common::LoadRomsetResult roms;
    std::string name = "Sound Canvas: no ROMs found";
    bool found = false, open_ = false;
    std::unique_ptr<Emulator> emu;
    // the emulator's own rate (about 32 kHz) to ours: cubic interpolation over its last four frames
    double step = 0, pos = 0;
    float hist[4][2] = {};
    float rest[2] = {};                          // its converter rests beside 0: followed slowly and taken away
    bool rested = false;
    std::vector<float> fresh;                    // frames the emulator made that are not used yet, interleaved
    size_t used_ = 0;

    void find(const fs::path &dir)
    {
        if (common::LoadRomset(dir, "", common::RomLoader::Hashing, common::RomOverrides{}, roms) != common::LoadRomsetError{}) return;
        found = true;
        name = "Sound Canvas (" + roms.picked_name + ")";
    }
    static void on_sample(void *self, const AudioFrame<int32_t> &f)
    {
        auto &s = *(Sc55 *)self;
        s.fresh.push_back((float)f.left / 2147483648.0f);
        s.fresh.push_back((float)f.right / 2147483648.0f);
    }
    bool open()
    {
        if (open_) return true;
        if (!found) return false;
        emu = std::make_unique<Emulator>();
        if (!emu->Init({}) || !emu->LoadRoms(roms.romset, roms.romset_info)) { emu.reset(); found = false; name = "Sound Canvas: the ROMs do not work"; return false; }
        roms.Purge();
        emu->Reset();
        emu->GetPCM().enable_oversampling = false;
        emu->SetSampleCallback(on_sample, this);
        step = (double)PCM_GetOutputFrequency(emu->GetPCM()) / out_rate;
        // it starts as the real one does: about a second before it listens
        while (fresh.size() < 2u * PCM_GetOutputFrequency(emu->GetPCM())) emu->Step();
        fresh.clear();
        open_ = true;
        return true;
    }
    void byte(uint8_t b) { if (open_) emu->PostMIDI(b); }
    bool next(float *l, float *r)
    {
        while (used_ * 2 >= fresh.size()) {
            if (used_) { fresh.clear(); used_ = 0; }
            emu->Step();
        }
        *l = fresh[used_ * 2]; *r = fresh[used_ * 2 + 1]; used_++;
        return true;
    }
    void render(int16_t *lr, int n)
    {
        for (int i = 0; i < n; i++) {
            pos += step;
            while (pos >= 1.0) {
                memmove(hist[0], hist[1], sizeof hist[0] * 3);
                next(&hist[3][0], &hist[3][1]);
                pos -= 1.0;
            }
            const float t = (float)pos;
            for (int c = 0; c < 2; c++) {                    // Catmull-Rom between hist[1] and hist[2]
                const float a = hist[0][c], b = hist[1][c], d = hist[2][c], e = hist[3][c];
                float v = b + 0.5f * t * (d - a + t * (2 * a - 5 * b + 4 * d - e + t * (3 * (b - d) + e - a)));
                if (!rested) rest[c] = v;
                rest[c] += (v - rest[c]) * 0.0004f;          // below 3 Hz
                v = (v - rest[c]) * 65534.0f;                // twice its level: as loud as the MT-32
                lr[i * 2 + c] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
            }
            rested = true;
        }
    }
};

/* ---- a SoundFont in the Sound Canvas' place ------------------------------------------------------------- */
struct Font {
    fs::path path;
    std::string name = "Sound Canvas: no SoundFont found";
    bool found = false;
    tsf *f = nullptr;
    int status = 0, got = 0, d0 = 0;
    std::vector<uint8_t> sysex;
    bool in_sysex = false;
    int volume[16], expression[16];

    void find(const fs::path &dir)
    {
        std::error_code e;
        for (fs::recursive_directory_iterator it(dir, e), end; !e && it != end; it.increment(e)) {
            std::string x = it->path().extension().string();
            for (char &c : x) c = (char)std::tolower((unsigned char)c);
            if (x == ".sf2" && it->is_regular_file(e) && (!found || it->path() < path)) { path = it->path(); found = true; }
        }
        if (!found) return;
        const auto stem = path.stem().u8string();
        name = "SoundFont, as Sound Canvas\n" + std::string(stem.begin(), stem.end());
    }
    bool open()
    {
        if (!f && found) {
            std::ifstream in(path, std::ios::binary);
            const std::vector<char> d((std::istreambuf_iterator<char>(in)), {});
            if (d.size() < 0x7fffffff) f = tsf_load_memory(d.data(), (int)d.size());
            if (!f) { found = false; name = "Sound Canvas: the SoundFont does not work"; return false; }
            tsf_set_max_voices(f, 128);
        }
        if (f) reset();
        return f != nullptr;
    }
    void loud(int c) { tsf_channel_set_volume(f, c, (float)std::pow(volume[c] * expression[c] / (127.0 * 127.0), 2)); }
    // the master volume works on the finished sound: the games end their music by turning it to 0 with notes still
    // held, and TinySoundFont's own volume only counts for the notes that follow
    float gain = 1, gain_now = 1;
    void master(int v) { gain = (float)(v * v / (127.0 * 127.0)); }
    void reset()                                 // as a Sound Canvas after a GS reset
    {
        tsf_reset(f);
        tsf_set_output(f, TSF_STEREO_INTERLEAVED, out_rate, 0);
        master(127);
        for (int c = 0; c < 16; c++) {
            volume[c] = 100; expression[c] = 127;
            tsf_channel_set_bank(f, c, 0);
            tsf_channel_set_presetnumber(f, c, 0, c == 9);
            loud(c);
        }
        status = got = 0; in_sysex = false;
    }
    void control(int c, int n, int v)
    {
        if (n == 7) { volume[c] = v; loud(c); }
        else if (n == 11) { expression[c] = v; loud(c); }
        else if (n == 121) {                     // volume, pan and sound stay
            expression[c] = 127; loud(c);
            tsf_channel_set_sustain(f, c, 0);
            tsf_channel_set_pitchwheel(f, c, 8192);
            tsf_channel_midi_control(f, c, 98, 0);
        } else tsf_channel_midi_control(f, c, n, v);
    }
    void system()                                // Roland's: 41 dev 42 12 address(3) data.. sum
    {
        const auto &s = sysex;
        if (s.size() >= 9 && s[0] == 0x41 && s[2] == 0x42 && s[3] == 0x12 && s[4] == 0x40 && s[5] == 0) {
            if (s[6] == 0x7f) reset();
            else if (s[6] == 0x04) master(s[7]);
        } else if (s.size() >= 4 && s[0] == 0x7e && s[2] == 9) reset();      // General MIDI on
    }
    void byte(uint8_t b)
    {
        if (b >= 0xF8) return;
        if (b & 0x80) {
            if (in_sysex) { in_sysex = false; if (b == 0xF7) system(); }
            if (b == 0xF0) { in_sysex = true; sysex.clear(); }
            status = b < 0xF0 ? b : 0; got = 0;
            return;
        }
        if (in_sysex) { if (sysex.size() < 1024) sysex.push_back(b); return; }
        if (!status) return;
        const int c = status & 15, k = status >> 4;
        if (k != 0xC && k != 0xD && !got) { d0 = b; got = 1; return; }
        got = 0;
        switch (k) {
        case 0x8: tsf_channel_note_off(f, c, d0); break;
        case 0x9: if (b) tsf_channel_note_on(f, c, d0, b / 127.0f); else tsf_channel_note_off(f, c, d0); break;
        case 0xB: control(c, d0, b); break;
        case 0xC: tsf_channel_set_presetnumber(f, c, b, c == 9); break;
        case 0xE: tsf_channel_set_pitchwheel(f, c, d0 | b << 7); break;
        default: break;
        }
    }
    void render(int16_t *lr, int n)
    {
        const float most = 200.0f / (float)out_rate;         // from 0 to full in 5 ms: no clicks
        tsf_render_short(f, lr, n, 0);
        for (int i = 0; i < n; i++) {
            gain_now += std::clamp(gain - gain_now, -most, most);
            lr[i * 2] = (int16_t)((float)lr[i * 2] * gain_now);
            lr[i * 2 + 1] = (int16_t)((float)lr[i * 2 + 1] * gain_now);
        }
    }
};

Mt32 mt32;
Sc55 sc55;
Font font;
int canvas = CANVAS_AUTO;
bool by_font() { return font.found && canvas != CANVAS_ROMS && (canvas == CANVAS_FONT || !sc55.found); }

/* the test's synthesizer: a square wave while any note sounds */
struct Toy {
    int notes = 0, status = 0, got = 0, key = 0;
    unsigned phase = 0;
    void byte(uint8_t b)
    {
        if (b >= 0xF8) return;
        if (b & 0x80) { status = b; got = 0; return; }
        if ((status & 0xE0) != 0x80 || ++got < 2) { key = b; return; }  // note on, note off: two data bytes
        got = 0;
        if ((status & 0xF0) == 0x90 && b) notes++;
        else if (notes) notes--;
        (void)key;
    }
    void render(int16_t *lr, int n)
    {
        for (int i = 0; i < n; i++, phase++) lr[i * 2] = lr[i * 2 + 1] = (int16_t)(notes ? (phase / 54 & 1 ? 4000 : -4000) : 0);
    }
};
Toy toy;
constexpr int SYNTH_TOY = 99, SYNTH_FONT = 98;

void engine_byte(int kind, uint8_t b) { if (kind == SYNTH_MT32) mt32.byte(b); else if (kind == SYNTH_SC55) sc55.byte(b); else if (kind == SYNTH_FONT) font.byte(b); else toy.byte(b); }
void engine_render(int kind, int16_t *lr, int n)
{
    if (kind == SYNTH_MT32) mt32.render(lr, n); else if (kind == SYNTH_SC55) sc55.render(lr, n); else if (kind == SYNTH_FONT) font.render(lr, n); else toy.render(lr, n);
}

/* ---- what was set on a synthesizer -----------------------------------------------------------------------
 * A quicksave cannot hold the inside of a synthesizer. It holds the messages that made it what it is instead: the last
 * one for each thing that can be set, in the order they came. A load resets it and sends them again. */
struct Past {
    typedef std::vector<uint8_t> Bytes;
    std::vector<std::pair<Bytes, Bytes>> set;               // (what, the message)
    Bytes part;                                             // of the message that is coming in now, with its status
    uint8_t param[16][4] = {};                              // controllers 98 to 101: what data entry is for

    void clear() { set.clear(); part.clear(); memset(param, 127, sizeof param); }
    Past() { clear(); }
    template <class F> void drop(F f) { set.erase(std::remove_if(set.begin(), set.end(), [&](const auto &e) { return f(e.first); }), set.end()); }
    void put(const Bytes &what, const Bytes &message)
    {
        drop([&](const Bytes &w) { return w == what; });
        set.emplace_back(what, message);
    }
    void system()                                           // F0 41 dev model 12 address(3) data.. sum F7
    {
        const Bytes &p = part;
        const bool roland = p.size() >= 11 && p[1] == 0x41 && p[4] == 0x12;
        if ((roland && p[3] == 0x16 && p[5] == 0x7f) || (roland && p[3] == 0x42 && p[5] == 0x40 && !p[6] && p[7] == 0x7f) ||
            (p.size() >= 6 && p[1] == 0x7e && p[3] == 9)) set.clear();                  // it is as new
        Bytes what = p;
        if (roland) { what.resize(8); what.push_back((uint8_t)(p.size() & 255)); what.push_back((uint8_t)(p.size() >> 8)); }
        put(what, p);
    }
    void control(uint8_t st, uint8_t n, uint8_t v)
    {
        uint8_t *q = param[st & 15];
        if (n >= 98 && n <= 101) q[n - 98] = v;
        if (n == 121) drop([&](const Bytes &w) { return (w[0] == st && (w[1] == 1 || w[1] == 11 || (w[1] >= 64 && w[1] < 70))) || w[0] == (0xE0 | (st & 15)); });
        else if (n == 6 || n == 38)                         // data entry goes with the parameter it is for
            put({ st, n, q[0], q[1], q[2], q[3] }, { st, 99, q[1], st, 98, q[0], st, 101, q[3], st, 100, q[2], st, n, v });
        else if (n < 120) put({ st, n }, { st, n, v });
    }
    void byte(uint8_t b)
    {
        if (b >= 0xF8) return;
        if (b & 0x80) {
            if (b == 0xF7 && !part.empty() && part[0] == 0xF0) { part.push_back(b); system(); part.clear(); }
            else part.assign(1, b);
            if (b > 0xF0) part.clear();
            return;
        }
        if (part.empty()) return;
        const uint8_t st = part[0], k = st >> 4;
        if (part.size() < 4096) part.push_back(b);
        if (st == 0xF0 || part.size() < (k == 0xC || k == 0xD ? 2u : 3u)) return;
        if (k == 0xB) control(st, part[1], part[2]);
        else if (k >= 0xC) put({ st }, part);
        part.resize(1);                                     // the status stays for the next
    }
    static void bytes(State *s, Bytes &b)
    {
        uint32_t n = (uint32_t)b.size();
        STATE(s, n);
        if (n > 8192) n = 0;
        b.resize(n);
        state_io(s, b.data(), n);
    }
    void state(State *s)
    {
        uint32_t n = (uint32_t)set.size();
        STATE(s, n);
        if (n > 65536) n = 0;
        set.resize(n);
        for (auto &e : set) { bytes(s, e.first); bytes(s, e.second); }
        bytes(s, part);
        STATE(s, param);
    }
};
Past past[3];                                               // by SYNTH_

/* ---- its own thread ------------------------------------------------------------------------------------
 * The game posts each byte with the frame it came at; the thread makes the frames up to where the game is, those
 * bytes at their frames, while the game goes on.  The mix takes them LAG frames late, so that both run at once. */
constexpr unsigned LAG = 2048, RING = 1u << 15;            // 43 ms at 48 kHz
#ifdef __vita__
/* std::thread leaves the size of the stack to the system: too small there for mt32emu, whose buffers are on it */
struct Thread {
    pthread_t t{};
    bool on = false;
    void begin(void (*f)(void *), void *arg)
    {
        struct Both { void (*f)(void *); void *arg; };
        pthread_attr_t a;
        pthread_attr_init(&a);
        pthread_attr_setstacksize(&a, 512 * 1024);
        auto *b = new Both{f, arg};
        on = !pthread_create(&t, &a, [](void *p) -> void * { const Both b = *(Both *)p; delete (Both *)p; b.f(b.arg); return nullptr; }, b);
        if (!on) delete b;
        pthread_attr_destroy(&a);
    }
    bool joinable() const { return on; }
    void join() { pthread_join(t, nullptr); on = false; }
};
#else
struct Thread : std::thread {
    void begin(void (*f)(void *), void *arg) { std::thread::operator=(std::thread(f, arg)); }
};
#endif
struct Worker {
    Thread t;
    std::mutex m;
    std::condition_variable wake, made_more;
    std::vector<std::pair<uint64_t, uint8_t>> events;       // (frame, byte), in order
    uint64_t target = 0, done = 0, taken = 0;               // frames: asked for, made, mixed
    std::vector<int16_t> ring = std::vector<int16_t>(RING * 2);
    bool stop = false;
    int kind = SYNTH_NONE;
    uint64_t busy = 0;                                      // until then the messages of a quicksave are on their way

    void run()
    {
#ifdef __vita__                                         // the game has the first core
        sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2);
        sceKernelChangeThreadPriority(sceKernelGetThreadId(), 0x10000100 + 10);     // after the drawing: it has 43 ms
#endif
        std::vector<std::pair<uint64_t, uint8_t>> now;
        std::unique_lock<std::mutex> l(m);
        for (;;) {
            // the ring keeps the LAG frames before the mix's place, which it has not taken yet
            wake.wait(l, [&] { return stop || (done < target && done < taken + RING - LAG); });
            if (stop) return;
            uint64_t to = std::min(target, taken + RING - LAG), at = done;
#ifdef __vita__
            const uint64_t t0 = sceKernelGetProcessTimeWide(), was = at;
#endif
            now.swap(events);
            events.clear();
            l.unlock();
            size_t e = 0;
            while (at < to) {
                while (e < now.size() && now[e].first <= at) engine_byte(kind, now[e++].second);
                uint64_t end = e < now.size() && now[e].first < to ? now[e].first : to;
                while (at < end) {                          // into the ring, in pieces that do not wrap
                    const unsigned pos = (unsigned)(at % RING), n = (unsigned)std::min<uint64_t>(end - at, RING - pos);
                    engine_render(kind, &ring[pos * 2], (int)n);
                    at += n;
                }
            }
#ifdef __vita__
            {   // how much of the processor's time it needs, for the log
                static uint64_t us, made_;
                us += sceKernelGetProcessTimeWide() - t0; made_ += to - was;
                if (made_ >= 5u * (unsigned)out_rate) { vita_log("synthesizer: %u ms for %u ms of sound", (unsigned)(us / 1000), (unsigned)(made_ * 1000 / (unsigned)out_rate)); us = made_ = 0; }
            }
#endif
            l.lock();
            events.insert(events.begin(), now.begin() + (ptrdiff_t)e, now.end());   // later than what was asked for
            done = at;
            made_more.notify_all();
        }
    }
    void start(int k)
    {
        kind = k; target = done = taken = busy = 0; stop = false; events.clear();
        std::fill(ring.begin(), ring.end(), 0);
        t.begin([](void *w) { ((Worker *)w)->run(); }, this);
        if (!t.joinable()) stop = true;                     // no thread: silence, not a wait without end
    }
    ~Worker() { end(); }
    void end()
    {
        if (!t.joinable()) return;
        { std::lock_guard<std::mutex> g(m); stop = true; }
        wake.notify_all();
        t.join();
    }
    void byte(uint8_t b) { std::lock_guard<std::mutex> g(m); events.emplace_back(std::max(target, busy), b); }
    // as fast as the cable would be: a Sound Canvas cannot take more
    void again(const std::vector<uint8_t> &message) 
    {
        for (uint8_t b : message) {
            if (record) std::fprintf(record, "again %02x\n", b);
            byte(b); 
            busy = std::max(target, busy) + (unsigned)out_rate / 3125 + 1;
        }
    }
    void rest(unsigned ms) { busy = std::max(target, busy) + (unsigned)out_rate / 1000 * ms; }
    void render(int16_t *lr, int n)
    {
        std::unique_lock<std::mutex> l(m);
        target += (unsigned)n;
        wake.notify_all();
        for (int i = 0; i < n; i++) {
            const uint64_t f = taken;                       // this frame of the mix is frame f - LAG of the synthesizer
            if (f < LAG) { lr[i * 2] = lr[i * 2 + 1] = 0; taken++; continue; }
#ifdef __vita__                                         // the game does not wait for it: silence instead
            if (done <= f - LAG) { lr[i * 2] = lr[i * 2 + 1] = 0; taken++; continue; }
#endif
            made_more.wait(l, [&] { return done > f - LAG || stop; });
            const unsigned pos = (unsigned)((f - LAG) % RING);
            lr[i * 2] = ring[pos * 2]; lr[i * 2 + 1] = ring[pos * 2 + 1];
            taken++;
        }
    }
};
Worker worker;

} // namespace

extern "C" {

void synth_find(const char *dir, int rate)
{
    out_rate = rate;
    if (!dir) return;
    const fs::path d((const char8_t *)dir);             // UTF-8
    std::error_code e;
    if (!fs::is_directory(d, e)) return;
    mt32.find(d);
    sc55.find(d);
    font.find(d);
}
void synth_canvas(int how) { canvas = how; }
bool synth_has(int kind) { return record ? kind != SYNTH_NONE : kind == SYNTH_MT32 ? mt32.found : kind == SYNTH_SC55 ? sc55.found || by_font() : false; }
const char *synth_name(int kind) { return kind == SYNTH_MT32 ? mt32.name.c_str() : kind == SYNTH_SC55 ? (by_font() ? font.name : sc55.name).c_str() : "none"; }
bool synth_use(int kind)
{
    if (record) std::fprintf(record, "%llu use %s\n", frames_made, kind == SYNTH_MT32 ? "MT-32" : kind == SYNTH_SC55 ? "Sound Canvas" : "none");
    if (kind == used) return used != SYNTH_NONE;
    worker.end();
    used = SYNTH_NONE;
    if (!(record ? kind != SYNTH_NONE : kind == SYNTH_MT32 ? mt32.open() : kind == SYNTH_SC55 ? (by_font() ? font.open() : sc55.open()) : false)) return false;
    used = kind;
    if (kind == SYNTH_SC55 && by_font()) past[kind].clear();             // open made it new
    worker.start(record ? SYNTH_TOY : kind == SYNTH_SC55 && by_font() ? SYNTH_FONT : kind);
    return true;
}
int synth_used(void) { return used; }
void synth_byte(uint8_t b)
{
    if (record) std::fprintf(record, "%llu %02x\n", frames_made, b);
    if (used) { past[used].byte(b); worker.byte(b); }
}
void synth_render(int16_t *lr, int frames)
{
    frames_made += (unsigned)frames;
    if (used) worker.render(lr, frames);
    else memset(lr, 0, sizeof *lr * 2 * (size_t)frames);
}

void synth_state(State *s)
{
    int kind = used;
    Past p;
    if (state_saving(s)) p = past[used];
    STATE(s, kind);
    p.state(s);
    if (state_saving(s)) return;
    synth_use(SYNTH_NONE);                                  // what is still to be heard goes, too
    if (kind != SYNTH_MT32 && kind != SYNTH_SC55) return;
    if (!synth_use(kind)) return;
    for (int c = 0; c < 16; c++) worker.again({ (uint8_t)(0xB0 | c), 120, 0, (uint8_t)(0xB0 | c), 123, 0, (uint8_t)(0xB0 | c), 121, 0 });
    if (kind == SYNTH_MT32) worker.again({ 0xF0, 0x41, 0x10, 0x16, 0x12, 0x7F, 0, 0, 0, 1, 0xF7 });
    else worker.again({ 0xF0, 0x41, 0x10, 0x42, 0x12, 0x40, 0, 0x7F, 0, 0x41, 0xF7 });
    worker.rest(60);
    for (const auto &e : p.set) worker.again(e.second);
    worker.again(p.part);
    past[kind] = p;
}

void synth_record(const char *path) { record = std::fopen(path, "w"); }

} // extern "C"
