// Boots a generated GBA program through the VBA-M API, as Provenance's bridge
// does, and checks video, audio and save states.
#include <visualboyadvance/core/base/message.h>
#include <visualboyadvance/core/base/sound_driver.h>
#include <visualboyadvance/core/base/system.h>
#include <visualboyadvance/core/gba/gba.h>
#include <visualboyadvance/core/gba/gbaCheats.h>
#include <visualboyadvance/core/gba/gbaFlash.h>
#include <visualboyadvance/core/gba/gbaGlobals.h>
#include <visualboyadvance/core/gba/gbaRtc.h>
#include <visualboyadvance/core/gba/gbaSound.h>
#include <visualboyadvance/provenance/legacy_state.h>

#include <algorithm>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <unistd.h>
#include <zlib.h>

static void fail(int code, const char *what) {
    fprintf(stderr, "smoke: %s\n", what);
    exit(code);
}

// The host side of core/base/system.h; Provenance's bridge implements these.
struct CoreOptions coreOptions;
uint8_t systemColorMap8[0x10000];
uint16_t systemColorMap16[0x10000];
uint32_t systemColorMap32[0x10000];
int systemColorDepth = 32;
int systemRedShift = 19;
int systemGreenShift = 11;
int systemBlueShift = 3;
int systemVerbose = 0;
int systemFrameSkip = 0;
int systemSaveUpdateCounter = SYSTEM_SAVE_NOT_UPDATED;
int systemSpeed = 0;
void (*dbgOutput)(const char *s, uint32_t addr);
void (*dbgSignal)(int sig, int number);
// Not in any header: gba.cpp declares it `extern` and clears it on cleanup.
int emulating = 0;

uint32_t systemGetClock() { return 0; }
int systemGetSensorX() { return 0; }
int systemGetSensorY() { return 0; }
int systemGetSensorZ() { return 0; }
uint8_t systemGetSensorDarkness() { return 0xE8; }
void systemUpdateMotionSensor() {}
void systemCartridgeRumble(bool) {}
void systemPossibleCartridgeRumble(bool) {}
void updateRumbleFrame() {}
bool systemPauseOnFrame() { return false; }
bool systemCanChangeSoundQuality() { return false; }
void systemFrame() {}
void system10Frames() {}
void systemShowSpeed(int) {}
void systemScreenCapture(int) {}
void systemSetTitle(const char *) {}
void systemOnSoundShutdown() {}
void systemOnWriteDataToSoundBuffer(const uint16_t *, int) {}
void systemGbPrint(uint8_t *, int, int, int, int, int) {}
void systemGbBorderOn() {}
void systemSendScreen() {}
bool systemReadJoypads() { return true; }
uint32_t systemReadJoypad(int) { return 0; }

void log(const char *format, ...) {
    va_list args;
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
}
void systemScreenMessage(const char *message) { fprintf(stderr, "vbam: %s\n", message); }
void systemMessage(int, const char *format, ...) {
    va_list args;
    va_start(args, format);
    fputs("vbam: ", stderr);
    vfprintf(stderr, format, args);
    fputc('\n', stderr);
    va_end(args);
}

// The frame the core finished: g_pix rows are 241 pixels wide, after one guard row.
static const int width = 240, height = 160;
static std::vector<uint32_t> frame(size_t(width) * height);
static bool frame_delivered;

void systemDrawScreen() {
    const uint32_t *pix = reinterpret_cast<const uint32_t *>(g_pix);
    for (int y = 0; y < height; y++)
        memcpy(&frame[size_t(y) * width], pix + (y + 1) * (width + 1), width * 4);
    frame_delivered = true;
}

static const long sample_rate = 32768;
static size_t audio_bytes;

class SmokeSoundDriver : public SoundDriver {
public:
    bool init(long) override { return true; }
    void pause() override {}
    void reset() override {}
    void resume() override {}
    void setThrottle(unsigned short) override {}
    // `length` is in bytes in the desktop build: 16-bit stereo samples.
    void write(uint16_t *, int length) override { audio_bytes += size_t(length); }
};

std::unique_ptr<SoundDriver> systemSoundInit() { return std::make_unique<SmokeSoundDriver>(); }

static void run_frame() {
    frame_delivered = false;
    for (int guard = 0; !frame_delivered; guard++) {
        if (guard > 1000) fail(5, "emuMain sent no frame");
        GBASystem.emuMain(GBASystem.emuCount);
    }
}

// Palette colour 0 at full red ($001F), as systemColorMap32 maps it.
static uint32_t red() { return systemColorMap32[0x001F]; }

static void expect_colour(uint32_t colour, int code, const char *what) {
    for (uint32_t p : frame)
        if (p != colour) fail(code, what);
}

// A 4 KiB cartridge. Its ARM program sets backdrop colour 0 to red, shows
// mode 0 with no layers (so only the backdrop), then counts at $03000000.
static std::vector<uint8_t> build_rom() {
    std::vector<uint8_t> rom(0x1000, 0);
    static const uint32_t program[] = {
        0xE3A00405,  // mov r0, #0x05000000   palette RAM
        0xE3A0101F,  // mov r1, #0x1F         red
        0xE1C010B0,  // strh r1, [r0]
        0xE3A00301,  // mov r0, #0x04000000   DISPCNT
        0xE3A01000,  // mov r1, #0            mode 0, no layers, no forced blank
        0xE1C010B0,  // strh r1, [r0]
        0xE3A02403,  // mov r2, #0x03000000   internal work RAM
        0xE5923000,  // loop: ldr r3, [r2]
        0xE2833001,  // add r3, r3, #1
        0xE5823000,  // str r3, [r2]
        0xEAFFFFFB,  // b loop
    };
    const auto put = [&](size_t at, uint32_t word) {
        for (int i = 0; i < 4; i++) rom[at + i] = uint8_t(word >> (8 * i));
    };
    put(0, 0xEA00002E);  // b 0x080000C0, past the header
    for (size_t i = 0; i < sizeof(program) / sizeof(program[0]); i++) put(0xC0 + 4 * i, program[i]);
    memcpy(&rom[0xA0], "PVSMOKE     ", 12);  // title
    memcpy(&rom[0xAC], "PVSE", 4);           // game code
    memcpy(&rom[0xB0], "01", 2);              // maker
    rom[0xB2] = 0x96;
    uint8_t check = 0;
    for (size_t i = 0xA0; i < 0xBD; i++) check -= rom[i];
    rom[0xBD] = uint8_t(check - 0x19);
    return rom;
}

static std::string temp_dir() {
    const char *base = getenv("TMPDIR");
    std::string pattern = std::string(base && *base ? base : "/tmp") + "/vbam-smoke-XXXXXX";
    std::vector<char> buffer(pattern.begin(), pattern.end());
    buffer.push_back(0);
    if (!mkdtemp(buffer.data())) fail(2, "mkdtemp failed");
    return buffer.data();
}

int main() {
    // As the bridge does: a 32-bit colour map, then the core's options.
    for (int i = 0; i < 0x10000; i++)
        systemColorMap32[i] = ((i & 0x1f) << systemRedShift) | (((i & 0x3e0) >> 5) << systemGreenShift) |
                              (((i & 0x7c00) >> 10) << systemBlueShift);
    coreOptions.skipBios = true;
    coreOptions.skipSaveGameBattery = 0;
    coreOptions.skipSaveGameCheats = 0;
    coreOptions.cheatsEnabled = 1;

    const std::string dir = temp_dir();
    const std::string rom_path = dir + "/smoke.gba";
    const std::string state_path = dir + "/smoke.sgm";
    const std::vector<uint8_t> rom = build_rom();
    FILE *file = fopen(rom_path.c_str(), "wb");
    if (!file || fwrite(rom.data(), 1, rom.size(), file) != rom.size() || fclose(file) != 0)
        fail(2, "could not write the ROM");

    const int rom_size = CPULoadRom(rom_path.c_str());
    if (rom_size == 0) fail(3, "CPULoadRom failed");
    coreOptions.cpuSaveType = GBA_SAVE_AUTO;
    flashDetectSaveType(rom_size);
    coreOptions.rtcEnabled = rtcIsEnabled();
    coreOptions.mirroringEnable = false;
    doMirroring(false);
    soundInit();
    soundSetSampleRate(sample_rate);
    CPUInit(nullptr, false);
    CPUReset();
    if (soundGetSampleRate() != sample_rate) fail(6, "the sample rate did not stick");

    for (int i = 0; i < 60; i++) {
        run_frame();
        if (i >= 2) expect_colour(red(), 5, "the backdrop is not red");
    }
    // 16-bit stereo at 32768 Hz for 60 frames of 59.7275 Hz, written in 1/60 s chunks.
    const double expected_bytes = sample_rate * 4 * 60 / 59.7275;
    if (audio_bytes < expected_bytes * 0.95 || audio_bytes > expected_bytes * 1.05)
        fail(6, "60 frames do not match the sample rate");

    // A state saved now must replay the next frames' video and RAM exactly.
    if (!GBASystem.emuWriteState(state_path.c_str())) fail(8, "emuWriteState failed");
    const std::vector<uint8_t> saved_iram(g_internalRAM, g_internalRAM + SIZE_IRAM);
    struct Snapshot { std::vector<uint32_t> pixels; std::vector<uint8_t> iram, wram; };
    std::vector<Snapshot> expected;
    for (int i = 0; i < 10; i++) {
        run_frame();
        expect_colour(red(), 5, "the backdrop is not red");
        expected.push_back({frame, std::vector<uint8_t>(g_internalRAM, g_internalRAM + SIZE_IRAM),
                            std::vector<uint8_t>(g_workRAM, g_workRAM + SIZE_WRAM)});
    }
    if (memcmp(expected.back().iram.data(), saved_iram.data(), 4) == 0)
        fail(14, "the program's counter at $03000000 never changed");

    // Black out the backdrop and see it, so loading has to restore the red.
    g_paletteRAM[0] = g_paletteRAM[1] = 0;
    run_frame();
    expect_colour(systemColorMap32[0], 10, "the backdrop did not turn black");

    // A missing save fails to read; one that inflates past the layout is incompatible.
    if (pvvba::LoadState(dir + "/missing.sgm", dir) != pvvba::StateLoadResult::ReadFailed)
        fail(9, "a missing state did not report ReadFailed");
    {
        const std::string big_path = dir + "/big.sgm";
        gzFile big = gzopen(big_path.c_str(), "wb");
        if (!big) fail(9, "could not write the oversized state");
        const std::vector<uint8_t> zeros(4 * 1024 * 1024);
        gzwrite(big, zeros.data(), (unsigned)zeros.size());
        gzclose(big);
        if (pvvba::LoadState(big_path, dir) != pvvba::StateLoadResult::Incompatible)
            fail(9, "an oversized state did not report Incompatible");
        unlink(big_path.c_str());
    }

    // Load the state through Provenance's loader, which also checks its layout.
    if (pvvba::LoadState(state_path, dir) != pvvba::StateLoadResult::Loaded) fail(9, "pvvba::LoadState failed");
    if (memcmp(g_internalRAM, saved_iram.data(), saved_iram.size()) != 0)
        fail(11, "loading the state did not restore internal RAM");
    for (const Snapshot &snapshot : expected) {
        run_frame();
        if (frame != snapshot.pixels) fail(12, "replayed video differs");
        if (memcmp(g_internalRAM, snapshot.iram.data(), snapshot.iram.size()) != 0) fail(13, "replayed IRAM differs");
        if (memcmp(g_workRAM, snapshot.wram.data(), snapshot.wram.size()) != 0) fail(13, "replayed WRAM differs");
    }

    // States from the cores Provenance shipped before still load: 2.x version 10
    // (without the nine v11/v12 DMA ints just before internal RAM), version 11
    // (without the v12 DMA3 flag, the int just before internal RAM), and 1.8
    // (version 10 with 100 cheat slots instead of MAX_CHEATS).
    {
        auto read_state = [](const std::string &path) {
            gzFile in = gzopen(path.c_str(), "rb");
            if (!in) fail(16, "could not reopen the state");
            std::vector<uint8_t> bytes;
            uint8_t chunk[64 * 1024];
            int n;
            while ((n = gzread(in, chunk, sizeof(chunk))) > 0) bytes.insert(bytes.end(), chunk, chunk + n);
            if (n < 0 || gzclose(in) != Z_OK || bytes.size() < sizeof(int32_t)) fail(16, "could not read the state back");
            return bytes;
        };
        const size_t dma_fields = 9 * sizeof(int32_t);
        // Internal RAM follows the DMA fields; it holds what the last load restored.
        auto find_iram = [&](const std::vector<uint8_t> &bytes) {
            for (size_t at = dma_fields; at + saved_iram.size() <= bytes.size(); at++)
                if (memcmp(bytes.data() + at, saved_iram.data(), saved_iram.size()) == 0) return at;
            fail(16, "could not find internal RAM in the state");
            return size_t(0);
        };
        std::vector<uint8_t> state = read_state(state_path);
        int32_t version = 0;
        memcpy(&version, state.data(), sizeof(version));
        if (version != SAVE_GAME_VERSION_12) fail(16, "the core no longer writes version 12 states");
        const size_t iram_at = find_iram(state);

        // Writes `older` as a state file, loads it and checks internal RAM came back.
        auto load_older = [&](std::vector<uint8_t> older, int32_t older_version, pvvba::StateLoadResult want,
                              const char *what) {
            memcpy(older.data(), &older_version, sizeof(older_version));
            const std::string older_path = dir + "/older.sgm";
            gzFile out = gzopen(older_path.c_str(), "wb");
            if (!out || gzwrite(out, older.data(), (unsigned)older.size()) != (int)older.size() || gzclose(out) != Z_OK)
                fail(16, what);
            memset(g_internalRAM, 0, SIZE_IRAM);
            if (pvvba::LoadState(older_path, dir) != want) fail(16, what);
            if (memcmp(g_internalRAM, saved_iram.data(), saved_iram.size()) != 0) fail(16, what);
            unlink(older_path.c_str());
        };

        std::vector<uint8_t> v11 = state;
        v11.erase(v11.begin() + (std::ptrdiff_t)(iram_at - sizeof(int32_t)), v11.begin() + (std::ptrdiff_t)iram_at);
        load_older(v11, SAVE_GAME_VERSION_11, pvvba::StateLoadResult::Loaded, "a version 11 state did not load");

        std::vector<uint8_t> v10 = state;
        v10.erase(v10.begin() + (std::ptrdiff_t)(iram_at - dma_fields), v10.begin() + (std::ptrdiff_t)iram_at);
        load_older(v10, SAVE_GAME_VERSION_10, pvvba::StateLoadResult::Loaded, "a version 10 state did not load");

        // 1.8: version 10 with 100 cheat slots instead of MAX_CHEATS. Mark the last
        // legacy slot, write a state, drop the slots after it, and check the
        // upgrade puts the mark back in slot 99 with empty slots after it.
        static const char mark[] = "PV-LEGACY-SLOT-99";
        memcpy(cheatsList[99].desc, mark, sizeof(mark));
        const std::string cheat_path = dir + "/cheat.sgm";
        if (!CPUWriteState(cheat_path.c_str())) fail(16, "could not write the cheat state");
        memset(&cheatsList[99], 0, sizeof(CheatsData));
        std::vector<uint8_t> legacy18 = read_state(cheat_path);
        unlink(cheat_path.c_str());
        size_t at_iram = find_iram(legacy18);
        legacy18.erase(legacy18.begin() + (std::ptrdiff_t)(at_iram - dma_fields), legacy18.begin() + (std::ptrdiff_t)at_iram);
        size_t mark_at = 0;
        for (size_t at = 0; at + sizeof(mark) <= legacy18.size() && !mark_at; at++)
            if (memcmp(legacy18.data() + at, mark, sizeof(mark)) == 0) mark_at = at;
        if (!mark_at) fail(16, "could not find the cheat mark in the state");
        const size_t legacy_end = mark_at - offsetof(CheatsData, desc) + sizeof(CheatsData);
        const size_t growth = (MAX_CHEATS - 100) * sizeof(CheatsData);
        if (legacy_end + growth > legacy18.size()) fail(16, "the state is too short for a cheat block");
        for (size_t at = legacy_end; at < legacy_end + growth; at++)
            if (legacy18[at] != 0) fail(16, "the cheat slots after slot 99 are not empty");
        legacy18.erase(legacy18.begin() + (std::ptrdiff_t)legacy_end, legacy18.begin() + (std::ptrdiff_t)(legacy_end + growth));
        // After the cheat block comes the cartridge clock, stored as raw bytes.
        // Give it a pattern no fresh state has, so a lost or shifted clock shows.
        std::vector<uint8_t> after_cheats(legacy18.begin() + (std::ptrdiff_t)legacy_end, legacy18.end());
        if (after_cheats.empty()) fail(16, "the state has no data after the cheat block");
        for (size_t i = 0; i < after_cheats.size(); i++) after_cheats[i] = uint8_t(i * 7 + 1);
        std::copy(after_cheats.begin(), after_cheats.end(), legacy18.begin() + (std::ptrdiff_t)legacy_end);
        memset(cheatsList, 0xA5, sizeof(cheatsList));
        load_older(legacy18, SAVE_GAME_VERSION_10, pvvba::StateLoadResult::LoadedLegacy, "a 1.8 state did not load");
        if (memcmp(cheatsList[99].desc, mark, sizeof(mark)) != 0) fail(16, "the 1.8 state's slot 99 moved");
        for (size_t slot = 100; slot < MAX_CHEATS; slot++) {
            static const CheatsData empty = {};
            if (memcmp(&cheatsList[slot], &empty, sizeof(empty)) != 0) fail(16, "the 1.8 upgrade left a new cheat slot set");
        }
        // The clock pattern must survive the upgrade: write the loaded state
        // again and compare its tail.
        const std::string reread_path = dir + "/reread.sgm";
        if (!CPUWriteState(reread_path.c_str())) fail(16, "could not write the upgraded state");
        const std::vector<uint8_t> reread = read_state(reread_path);
        unlink(reread_path.c_str());
        if (reread.size() < after_cheats.size() ||
            !std::equal(after_cheats.begin(), after_cheats.end(), reread.end() - (std::ptrdiff_t)after_cheats.size()))
            fail(16, "the 1.8 upgrade changed the data after the cheat block");
        memset(cheatsList, 0, sizeof(cheatsList));
    }

    // The 1.8-state upgrade refuses data that is not the 1.8 counterpart of a 2.x state.
    std::vector<uint8_t> legacy(100);
    if (pvvba::UpgradeLegacyState(legacy, 100, 0)) fail(15, "UpgradeLegacyState accepted a bad length");

    GBASystem.emuCleanUp();
    soundShutdown();
    unlink(rom_path.c_str());
    unlink(state_path.c_str());
    rmdir(dir.c_str());
    puts("smoke: ok");
    return 0;
}
