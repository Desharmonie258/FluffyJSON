// FluffyJSON 0.3.0 - single merged Kerosene addon (id fluffyjson.bodyhair).
//   Part 1: native mirror-menu patch (R6): adds fixed Level 3/4/5 rows to Jason's Body Hair item-set node.
//   Part 2: the former FluffyJSON Probe pages (diagnostics + Experiments + restore/quick-tier buttons).
//           Probe UI no longer contains the Hair parameter lab (removed: field scaling had no visible effect).
//
// Purpose: answer the open research questions in docs/DEVELOPMENT.md §6 from inside the game.
//   R6  read the live catalog / item-set tree and locate the Body Hair node in Jason's mirror
//       catalog (0xE993EC0D); dump all four known menus to a file for comparison.
//   R2/R3  ask the game (PED::IS_META_PED_USING_COMPONENT) which candidate hair items Jason wears;
//       check that the ViceHook native exports we need exist.
//   R3/R1/R7  experiments page: try to put a known NPC hair item (or a vanilla one) onto Jason with
//       _APPLY_INVENTORY_ITEM_TO_PED, then read back whether he uses it; remove an item again.
//   Writes probe_open_questions.md with the still-open checklist and the probe's current answers.
//
// Everything here is read-only except the Experiments page, which only acts while its
// "Enable experiments" toggle is on. This is a developer tool for offline story mode; do not
// ship it with the release addon.
//
// Build: build_probe.bat (MSVC) or the Zig command in docs/DEVELOPMENT.md.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include "kerosene_addon.h"

#include <windows.h>
#include <tlhelp32.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

#define PROBE_ID      "fluffyjson.bodyhair"
#define PROBE_NAME    "FluffyJSON"
#define PROBE_VERSION "1.0.3"

// Readable by Workshop tools without loading the DLL. Literals are required by the macro.
KEROSENE_ADDON_MANIFEST("fluffyjson.bodyhair", "FluffyJSON", "1.0.3", 0);

namespace {

// -------------------------------------------------------------------------------------------------
//  Basic addon state and helpers
// -------------------------------------------------------------------------------------------------
const KeroseneApiV1* g_api = nullptr;
void* C() { return g_api->context; }

char g_dir[520] = "";            // our data dir: mods\Kerosene\addons\fluffyjson.probe
char g_baseNote[64] = "not resolved";
char g_vhNote[160] = "not resolved";
char g_lastStatus[400] = "idle";
char g_findSummary[300] = "not run";
char g_wornSummary[300] = "not run";
char g_applySummary[300] = "";
char g_hairSummary[300] = "not run";

uintptr_t g_gameBase = 0;
bool g_haveBase = false;

typedef void (*VhLogLineFn)(const char*);
VhLogLineFn g_vhLogLine = nullptr;

void logf(const char* fmt, ...) {
    char b[480];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof b, fmt, a);
    va_end(a);
    if (g_api) {
        g_api->log(C(), KEROSENE_LOG_INFO, b);
    } else if (g_vhLogLine) {
        g_vhLogLine(b);
    }
}

void notifyf(const char* fmt, ...) {
    char b[240];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof b, fmt, a);
    va_end(a);
    if (g_api) g_api->notify(C(), b);
}

FILE* open_data(const char* name) {
    if (!g_dir[0]) return nullptr;
    char path[600];
    snprintf(path, sizeof path, "%s\\%s", g_dir, name);
    return fopen(path, "wb");
}

const char* data_path(const char* name, char* out, size_t cap) {
    snprintf(out, cap, "%s\\%s", g_dir, name);
    return out;
}

// -------------------------------------------------------------------------------------------------
//  Candidate hair items (from docs/DEVELOPMENT.md §3.11, decoded from the NPC kits)
// -------------------------------------------------------------------------------------------------
struct Variant {
    const char* label;
    uint32_t item;
    uint32_t category;   // MetaPed category (= joaat of the region name)
};

constexpr uint32_t kCatChest    = 0x775184B7u;   // joaat("chesthair")
constexpr uint32_t kCatArmpit   = 0x13CF4B00u;   // joaat("armpithair")
constexpr uint32_t kCatLeg      = 0x904BB7CEu;   // joaat("leghair")
constexpr uint32_t kCatBody     = 0xA228CC57u;   // joaat("bodyhair")
constexpr uint32_t kCatGenital  = 0x8C8F5410u;   // joaat("genitalhair")

const Variant kVariants[] = {
    // ---- original / vanilla catalog items (R2/R3: which one is worn, can we re-apply them?) ----
    {"Vanilla Hairy Chest (catalog)",                0x83675BCEu, kCatChest},
    {"Vanilla Shaved Chest (catalog)",               0x9092F625u, kCatChest},

    // ---- chesthairfull: 5 NPC variants ----
    {"Chest 000 straight-regular",                   0x76BF251Du, kCatChest},
    {"Chest 001 straight-light",                     0xBC5C3056u, kCatChest},
    {"Chest 002 straight-thick",                     0xAECD9539u, kCatChest},
    {"Chest 003 curly-regular",                      0xE1E7FB6Du, kCatChest},
    {"Chest 004 curly-light",                        0xD2705C7Eu, kCatChest},

    // ---- armpithairfull: 5 NPC variants ----
    {"Armpit 000 straight-regular",                  0xEB22493Eu, kCatArmpit},
    {"Armpit 001 straight-light",                    0x1960A5BAu, kCatArmpit},
    {"Armpit 002 straight-thick",                    0xAD12CD18u, kCatArmpit},
    {"Armpit 003 curly-regular",                     0xDAF3A8DDu, kCatArmpit},
    {"Armpit 004 curly-thick",                       0xA0993425u, kCatArmpit},

    // ---- leghairfull: 5 NPC variants ----
    {"Leg 000 straight-light",                       0x662732C6u, kCatLeg},
    {"Leg 001 straight-thick",                       0x5C801F78u, kCatLeg},
    {"Leg 002 straight-regular",                     0xCC7B7F6Du, kCatLeg},
    {"Leg 003 curly-regular",                        0xBAA3DBBEu, kCatLeg},
    {"Leg 004 curly-light",                          0x8EDA842Cu, kCatLeg},

    // ---- bodyhairfull: 6 mr1 record-holders (child items; the top item 0xC4F2A5A3 has placeholder materials) ----
    {"Body 000 straight-regular",                    0x88F430D1u, kCatBody},
    {"Body 001 straight-regular",                    0x9B95D614u, kCatBody},
    {"Body 003 curly-thick",                         0xC0379F5Fu, kCatBody},
    {"Body 004 straight-thick",                      0xC1EBA2C7u, kCatBody},
    {"Body 006 straight-light",                      0xE2A6E43Du, kCatBody},
    {"Body 007 straight-regular",                    0xE8E570B6u, kCatBody},
    {"Body armpits 000 straight-regular (bodyhair category)", 0xAC227908u, kCatBody},

    // ---- bodyhairgenitals / genitalhairfull: mr1 ----
    {"Genital bodyhairgenitals 000 curly-thick",     0x6068D8B6u, kCatGenital},
    {"Genital genitalhairfull 000 curly-thick (a)",  0x04B7A85Fu, kCatGenital},
    {"Genital genitalhairfull 000 curly-thick (b)",  0x0C3EF4A5u, kCatGenital},
    {"Genital genitalhairfull 002 curly-regular",    0x279CEE29u, kCatGenital},
};
constexpr int kVariantCount = int(sizeof kVariants / sizeof kVariants[0]);

const char* variantName(uint32_t item) {
    for (const Variant& v : kVariants)
        if (v.item == item) return v.label;
    return nullptr;
}

const char* categoryName(uint32_t cat) {
    if (cat == kCatChest) return "chesthair";
    if (cat == kCatArmpit) return "armpithair";
    if (cat == kCatLeg) return "leghair";
    if (cat == kCatBody) return "bodyhair";
    if (cat == kCatGenital) return "genitalhair";
    return "other";
}

// -------------------------------------------------------------------------------------------------
//  Reading the title's image: module scan, VirtualQuery-guarded reads
// -------------------------------------------------------------------------------------------------
bool readable(uintptr_t address, size_t length) {
    if (address < 0x10000 || length == 0) return false;
    uintptr_t p = address, end = address + length;
    if (end < address) return false;
    while (p < end) {
        MEMORY_BASIC_INFORMATION mbi;
        if (VirtualQuery(reinterpret_cast<LPCVOID>(p), &mbi, sizeof mbi) == 0) return false;
        if (mbi.State != MEM_COMMIT) return false;
        if (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
        if ((mbi.Protect & 0xFF) == PAGE_EXECUTE) return false;   // execute-only: not readable
        uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (next <= p) return false;
        p = next;
    }
    return true;
}

bool rmem(uintptr_t address, void* out, size_t n) {
    if (!readable(address, n)) return false;
    std::memcpy(out, reinterpret_cast<const void*>(address), n);
    return true;
}

template <class T>
bool rd(uintptr_t address, T& out) {
    return rmem(address, &out, sizeof(T));
}

uintptr_t locate_game() {
    // Preferred: a loaded module whose name carries the title executable's name.
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
    if (snap != INVALID_HANDLE_VALUE) {
        MODULEENTRY32W me;
        std::memset(&me, 0, sizeof me);
        me.dwSize = sizeof me;
        for (BOOL ok = Module32FirstW(snap, &me); ok; ok = Module32NextW(snap, &me)) {
            if (wcsstr(me.szModule, L"game_scarlett") != nullptr || wcsstr(me.szModule, L"scarlett") != nullptr) {
                uintptr_t b = reinterpret_cast<uintptr_t>(me.modBaseAddr);
                CloseHandle(snap);
                return b;
            }
        }
        CloseHandle(snap);
    }
    // Fallback: the usual preferred image base of the Xbox Series executable.
    const uintptr_t preferred = static_cast<uintptr_t>(0x140000000ULL);
    uint16_t mz = 0;
    if (rd(preferred, mz) && mz == 0x5A4D) return preferred;
    return 0;
}

// ViceHook exports, resolved dynamically (declared up here because ensure_base() asks for the game base).
typedef void (*VhInitFn)(uint64_t);
typedef void (*VhPushFn)(uint64_t);
typedef uint64_t* (*VhCallFn)();
typedef bool (*VhExistsFn)(uint64_t);
typedef void (*VhWaitFn)(uint32_t);
typedef void* (*VhGameBaseFn)();
typedef uint32_t (*VhGameVersionFn)();
typedef void (*VhScriptRegisterFn)(HMODULE, void(*)());
typedef void (*VhScriptUnregisterFn)(HMODULE);
typedef void (*VhUnloadRegisterFn)(HMODULE, void(*)());

VhInitFn   g_init = nullptr;
VhPushFn   g_push = nullptr;
VhCallFn   g_call = nullptr;
VhExistsFn g_exists = nullptr;
VhWaitFn   g_wait = nullptr;
VhGameBaseFn    g_getGameBase = nullptr;
VhGameVersionFn g_getGameVersion = nullptr;

HMODULE       g_selfModule = nullptr;
volatile bool g_standaloneRegistered = false;

bool resolve_vh();

bool ensure_base() {
    if (g_haveBase) return true;
    // ViceHook knows the title image it is hooked into: getGameBase() is the reliable answer.
    resolve_vh();
    if (g_getGameBase) {
        void* b = g_getGameBase();
        if (b) g_gameBase = reinterpret_cast<uintptr_t>(b);
    }
    if (!g_gameBase) g_gameBase = locate_game();
    g_haveBase = g_gameBase != 0;
    if (g_haveBase) {
        const uint32_t ver = g_getGameVersion ? g_getGameVersion() : 0;
        snprintf(g_baseNote, sizeof g_baseNote, "0x%llX (build %u)", (unsigned long long)g_gameBase, unsigned(ver));
    } else {
        snprintf(g_baseNote, sizeof g_baseNote, "not found");
    }
    return g_haveBase;
}

// -------------------------------------------------------------------------------------------------
//  Game functions called by address (MetaPed look read / item key / asset request), 1.0.2.1 only.
//  RVAs and first-byte signatures from Kerosene-0.14.1-alpha/src/metaped.cpp. Each is checked
//  before the first call so a different build is refused instead of called blindly.
// -------------------------------------------------------------------------------------------------
constexpr uint64_t kRvaResolvePed = 0x0526E340ULL;   // CPed* ResolvePed(const u64 ref[2])
constexpr uint64_t kRvaMetaPed    = 0x00FE83B0ULL;   // MetaPed* MetaPedFromEcs(u32 ecs)
constexpr uint64_t kRvaBuildKey   = 0x01A67930ULL;   // u8* BuildItemKey(u8 key[12], u32 item, u32 gender, u32 pack)
constexpr uint64_t kRvaResident   = 0x019E4DD0ULL;   // bool IsMetaPedAssetResident(const u8 key[12])
constexpr uint64_t kRvaRequest    = 0x007A0E80ULL;   // void RequestMetaPedAsset(out, key, 0, pos, delegate[2], delegate[2])

const uint8_t kSigResolvePed[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8};
const uint8_t kSigMetaPed[]    = {0x89, 0xC8, 0x25, 0x00, 0x00, 0x3E, 0x00, 0x3D, 0x00, 0x00, 0x06, 0x00};
const uint8_t kSigBuildKey[]   = {0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x44, 0x89, 0xC0, 0x44, 0x89, 0xC5,
                                  0x89, 0x11, 0x44, 0x89, 0x49, 0x04, 0x66, 0xC7, 0x41, 0x09};
const uint8_t kSigResident[]   = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xCE, 0x48, 0x8D, 0x7C, 0x24, 0x20,
                                  0x48, 0x89, 0xF9, 0x48, 0x89, 0xF2, 0xE8};
const uint8_t kSigRequest[]    = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x78, 0x4C, 0x89, 0xC8, 0x4C, 0x8B, 0x8C, 0x24, 0xB8, 0x00,
                                  0x00, 0x00, 0x48, 0x89, 0xCF, 0x48, 0x8B, 0x8C, 0x24, 0xB0, 0x00, 0x00, 0x00};

struct Delegate32 { const void* ctx; uint64_t invoke, copy, destroy; };

typedef uint64_t (*ResolvePedFn)(const uint64_t* ref);
typedef uint64_t (*MetaPedFn)(uint32_t ecs);
typedef uint8_t* (*BuildKeyFn)(uint8_t* out, uint32_t item, uint32_t gender, uint32_t pack);
typedef uint8_t (*ResidentFn)(const uint8_t* key);
typedef void* (*RequestFn)(uint8_t* out, const uint8_t* key, uint32_t flags, const float* pos,
                           const Delegate32* d1, const Delegate32* d2);

bool sig_ok(uint64_t rva, const uint8_t* sig, size_t n) {
    if (!ensure_base()) return false;
    const uintptr_t at = g_gameBase + static_cast<uintptr_t>(rva);
    return readable(at, n) && std::memcmp(reinterpret_cast<const void*>(at), sig, n) == 0;
}

char g_routineNote[160] = "not checked";
bool check_meta_routines() {
    if (!ensure_base()) { snprintf(g_routineNote, sizeof g_routineNote, "no game base"); return false; }
    const bool a = sig_ok(kRvaResolvePed, kSigResolvePed, sizeof kSigResolvePed);
    const bool b = sig_ok(kRvaMetaPed, kSigMetaPed, sizeof kSigMetaPed);
    const bool c = sig_ok(kRvaBuildKey, kSigBuildKey, sizeof kSigBuildKey);
    const bool d = sig_ok(kRvaResident, kSigResident, sizeof kSigResident);
    const bool e = sig_ok(kRvaRequest, kSigRequest, sizeof kSigRequest);
    snprintf(g_routineNote, sizeof g_routineNote, "resolve:%s meta:%s key:%s resident:%s request:%s",
             a ? "ok" : "BAD", b ? "ok" : "BAD", c ? "ok" : "BAD", d ? "ok" : "BAD", e ? "ok" : "BAD");
    return a && b && c && d && e;
}

void build_extra_key(uint8_t key[12], uint32_t item, uint32_t pack, uint32_t gender) {
    std::memset(key, 0, 12);
    key[0] = uint8_t(item); key[1] = uint8_t(item >> 8); key[2] = uint8_t(item >> 16); key[3] = uint8_t(item >> 24);
    key[4] = uint8_t(pack); key[5] = uint8_t(pack >> 8); key[6] = uint8_t(pack >> 16); key[7] = uint8_t(pack >> 24);
    key[8] = uint8_t(((gender & 0xFu) << 4) | 1u);
    key[9] = 0x04;
    key[10] = 0x0F;
    key[11] = 0xFF;
}

// Reads the ped's MetaPed component list into out[] (Kerosene metaped.cpp guardedWorn):
//   meta+0x160 count; meta+0x168 + (i/3)*8 block; entry = block + (i%3)*0x28; entry+0 definition;
//   definition+0x50 item, +0x54 category; entry+8 record with the 12-byte key when byte 11 is 0xFF.
struct WornRec { uint32_t item = 0, cat = 0; uint64_t def = 0, rec = 0; bool keyed = false; uint64_t lo = 0; uint32_t hi = 0; };
constexpr int kMaxWorn = 512;

int read_worn_records(uint64_t meta, WornRec* out, int max) {
    uint32_t count = 0;
    if (!rd(meta + 0x160, count) || count > uint32_t(kMaxWorn) || count > uint32_t(max)) return -1;
    int n = 0;
    for (uint32_t i = 0; i < count; ++i) {
        uint64_t block = 0;
        if (!rd(meta + 0x168 + uint64_t(i / 3) * 8, block) || !block) return -1;
        const uint64_t entry = block + uint64_t(i % 3) * 0x28;
        uint64_t def = 0;
        if (!rd(entry, def) || !def) continue;
        uint32_t item = 0, cat = 0;
        if (!rd(def + 0x50, item) || !rd(def + 0x54, cat)) continue;
        WornRec& w = out[n];
        w = WornRec{};
        w.item = item; w.cat = cat; w.def = def;
        uint64_t rec = 0;
        if (rd(entry + 8, rec)) w.rec = rec;
        if (item && rec) {
            uint8_t buf[12];
            for (uint32_t o = 0; o <= 0x20; o += 4) {
                if (!rmem(rec + o, buf, sizeof buf)) break;
                uint32_t first = 0;
                std::memcpy(&first, buf, 4);
                if (first == item && buf[11] == 0xFF) {
                    std::memcpy(&w.lo, buf, 8);
                    std::memcpy(&w.hi, buf + 8, 4);
                    w.keyed = true;
                    break;
                }
            }
        }
        ++n;
    }
    return n;
}

bool ped_to_meta(const uint64_t ref[2], uint64_t& ped, uint64_t& meta) {
    ped = meta = 0;
    if (!check_meta_routines()) return false;
    ped = reinterpret_cast<ResolvePedFn>(g_gameBase + kRvaResolvePed)(ref);
    if (!ped) return false;
    uint32_t ecs = 0;
    if (!rd(ped + 0x9C, ecs) || !ecs) return false;
    meta = reinterpret_cast<MetaPedFn>(g_gameBase + kRvaMetaPed)(ecs);
    return meta != 0;
}

// The game's key builder: true means the item database currently knows this item for that gender argument.
// NOTE the game's argument: 0 = male, 1 = female (confirmed by the 14:38 run: male-only Hairy Chest is
// known with 0 and unknown with 1). Kerosene's "gender" value for the key's byte 8 is the same number:
// male keys end ...0401 (byte 8 = 0x01).
bool game_build_key(uint32_t item, uint32_t gender, uint8_t out[12]) {
    if (!ensure_base() || !sig_ok(kRvaBuildKey, kSigBuildKey, sizeof kSigBuildKey)) return false;
    // Kerosene itemFits uses a 16-byte, 16-byte-aligned key buffer; the routine writes 12 bytes.
    alignas(16) uint8_t k[16] = {};
    reinterpret_cast<BuildKeyFn>(g_gameBase + kRvaBuildKey)(k, item, gender, 0);
    std::memcpy(out, k, 12);
    uint32_t got = 0;
    std::memcpy(&got, k, 4);
    return got == item;   // as Kerosene metaped::itemFits: the key names this very item
}

// Build the key the game itself builds for a catalog item / known item (male = gender 0), set the LOD
// mask to 0x0F like Kerosene guardedKey, and make sure the asset is resident (request + poll, <= 6 s).
bool prepare_item_key(uint32_t item, uint8_t keyOut[12], int* residentOut, unsigned* waitedOut, int* requestOut) {
    if (residentOut) *residentOut = -1;
    if (waitedOut) *waitedOut = 0;
    if (requestOut) *requestOut = -1;
    uint8_t built[12] = {};
    if (!game_build_key(item, 0u, built)) return false;
    std::memcpy(keyOut, built, 12);
    keyOut[10] = 0x0F;
    int resident = -1, request = -1;
    unsigned waited = 0;
    const uintptr_t residentAddr = g_gameBase + static_cast<uintptr_t>(kRvaResident);
    if (sig_ok(kRvaResident, kSigResident, sizeof kSigResident))
        resident = reinterpret_cast<ResidentFn>(residentAddr)(keyOut) ? 1 : 0;
    if (resident == 0 && sig_ok(kRvaRequest, kSigRequest, sizeof kSigRequest)) {
        alignas(16) uint8_t out[16] = {};
        alignas(16) float pos[4] = {};
        alignas(16) Delegate32 none[2] = {};
        reinterpret_cast<RequestFn>(g_gameBase + static_cast<uintptr_t>(kRvaRequest))(out, keyOut, 0, pos, &none[0], &none[1]);
        request = std::memcmp(out, keyOut, 12) == 0 ? 1 : 0;
        if (request == 1 && g_wait) {
            for (int t = 0; t < 60; ++t) {
                g_wait(100);
                waited += 100;
                resident = reinterpret_cast<ResidentFn>(residentAddr)(keyOut) ? 1 : 0;
                if (resident == 1) break;
            }
        }
    }
    if (residentOut) *residentOut = resident;
    if (waitedOut) *waitedOut = waited;
    if (requestOut) *requestOut = request;
    return resident == 1;
}

bool wear_key_now(const uint64_t ref[2], const uint8_t key[12]) {
    if (!g_init || !g_push || !g_call) return false;
    uint64_t lo = 0; uint32_t hi = 0;
    std::memcpy(&lo, key, 8);
    std::memcpy(&hi, key + 8, 4);
    g_init(0x33E80177B03DA5B6ULL);
    g_push(ref[0]);
    g_push(ref[1]);
    g_push(lo);
    g_push(static_cast<uint64_t>(hi));
    g_push(1);
    uint64_t* r = g_call();
    return r != nullptr && (r[0] & 0xFF) != 0;
}

bool wmem(uintptr_t address, const void* src, size_t n) {
    if (!readable(address, n)) return false;
    std::memcpy(reinterpret_cast<void*>(address), src, n);
    return true;
}

// -------------------------------------------------------------------------------------------------
//  R7: strand hair objects (Modmee character-editor source/src/haircol_game.inc, 1.0.2.1)
//    CPed* +0x28 -> handler; handler +0x150 -> appearance;
//    appearance +0x1C n, +0x20 pieces (0x110 each: +0x10 item, +0x1C place), +0xE0 lists (per piece:
//     {handles ptr, u16 count} at +8), +0x384 7 x u32 in-use bits;
//    handle -> hair object: pool tables at game_base+0x07C17778 (generation u32 per slot) and
//    +0x07C177A8 (hair ptr per slot): slot = handle & 0xFFFF, generation in bits 16..23.
//    hair object +0x1F0 = colour set name (u32), +0x1F4 = material set name (u32).
// -------------------------------------------------------------------------------------------------
uintptr_t hair_instance(uint32_t handle) {
    if (handle == 0xFFFFFFFFu || !ensure_base()) return 0;
    uint64_t gen = 0, ptrs = 0, inst = 0;
    if (!rd(g_gameBase + 0x07C17778ULL, gen) || !rd(g_gameBase + 0x07C177A8ULL, ptrs)) return 0;
    if (gen < 0x10000 || ptrs < 0x10000) return 0;
    const size_t i = handle & 0xFFFFu;
    uint32_t g = 0;
    if (!rd(gen + i * 4, g) || ((g ^ handle) & 0xFF0000u) != 0) return 0;
    if (!rd(ptrs + i * 8, inst) || inst < 0x10000 || (inst & 7)) return 0;
    return static_cast<uintptr_t>(inst);
}

const char* hair_place_name(uint32_t place) {
    switch (place) {
        case 0x864B03AEu: return "hairstyle";
        case 0x5438003Cu: return "hair";
        case 0x83BC550Au: return "hair colour";
        case 0x44D2709Fu: return "beard";
        case 0x129C4311u: return "beard?";
        case 0x1A19EE85u: return "beard?";
        case 0xBDBFEF4Du: return "beard/brow?";
        case 0x775184B7u: return "chest hair";
        case 0x904BB7CEu: return "leg hair";
        case 0x8C8F5410u: return "genital hair";
        case 0x13CF4B00u: return "armpit hair";
        case 0xA228CC57u: return "body hair";
        default: return "?";
    }
}

// -------------------------------------------------------------------------------------------------
//  ViceHook native calls, resolved dynamically (no import library needed)
// -------------------------------------------------------------------------------------------------
bool resolve_vh() {
    if (g_init && g_push && g_call) return true;
    HMODULE vh = GetModuleHandleW(L"ViceHook.dll");
    if (!vh) {
        snprintf(g_vhNote, sizeof g_vhNote, "ViceHook.dll not loaded");
        return false;
    }
    g_init   = reinterpret_cast<VhInitFn>(reinterpret_cast<void*>(GetProcAddress(vh, "nativeInit")));
    g_push   = reinterpret_cast<VhPushFn>(reinterpret_cast<void*>(GetProcAddress(vh, "nativePush64")));
    g_call   = reinterpret_cast<VhCallFn>(reinterpret_cast<void*>(GetProcAddress(vh, "nativeCall")));
    g_exists = reinterpret_cast<VhExistsFn>(reinterpret_cast<void*>(GetProcAddress(vh, "nativeExists")));
    g_wait   = reinterpret_cast<VhWaitFn>(reinterpret_cast<void*>(GetProcAddress(vh, "scriptWait")));
    g_getGameBase    = reinterpret_cast<VhGameBaseFn>(reinterpret_cast<void*>(GetProcAddress(vh, "getGameBase")));
    g_getGameVersion = reinterpret_cast<VhGameVersionFn>(reinterpret_cast<void*>(GetProcAddress(vh, "getGameVersion")));
    g_vhLogLine      = reinterpret_cast<VhLogLineFn>(reinterpret_cast<void*>(GetProcAddress(vh, "logLine")));
    if (!g_init || !g_push || !g_call) {
        snprintf(g_vhNote, sizeof g_vhNote, "ViceHook found, nativeInit/Push/Call missing");
        return false;
    }
    snprintf(g_vhNote, sizeof g_vhNote, "nativeInit/Push/Call OK; nativeExists:%s scriptWait:%s getGameBase:%s",
             g_exists ? "yes" : "no", g_wait ? "yes" : "no", g_getGameBase ? "yes" : "no");
    return true;
}

// PLAYER_PED_ID (0x6471F11FF69D8A77) returns the 16-byte entity reference in two cells.
bool get_player_ped(uint64_t out[2]) {
    if (!resolve_vh()) return false;
    g_init(0x6471F11FF69D8A77ULL);
    uint64_t* r = g_call();
    if (!r) return false;
    out[0] = r[0];
    out[1] = r[1];
    return (out[0] | out[1]) != 0;
}

// PED::IS_META_PED_USING_COMPONENT (0xB9548C32BD16DC09): (Ped, Hash) -> BOOL.
bool native_using_component(const uint64_t ped[2], uint32_t component) {
    g_init(0xB9548C32BD16DC09ULL);
    g_push(ped[0]);
    g_push(ped[1]);
    g_push(static_cast<uint64_t>(component));
    uint64_t* r = g_call();
    return r != nullptr && (r[0] & 0xFF) != 0;
}

// _APPLY_INVENTORY_ITEM_TO_PED / _0x33E80177B03DA5B6: (Ped, key lo, key hi, BOOL) -> BOOL.
// Key layout as Kerosene wardrobe.cpp extraKey: lo = item | pack<<32;
// hi = ((gender<<4)|1) | 0x04<<8 | 0x0F<<16 | 0xFF<<24.
// The game's gender argument is 0 = male, 1 = female; male (Jason) => byte 8 = 0x01 => hi = 0xFF0F0401.
bool native_wear_item(const uint64_t ped[2], uint32_t item, uint32_t pack, uint32_t gender) {
    const uint64_t lo = static_cast<uint64_t>(item) | (static_cast<uint64_t>(pack) << 32);
    const uint32_t hi = ((gender & 0xFu) << 4 | 1u) | (0x04u << 8) | (0x0Fu << 16) | (0xFFu << 24);
    g_init(0x33E80177B03DA5B6ULL);
    g_push(ped[0]);
    g_push(ped[1]);
    g_push(lo);
    g_push(static_cast<uint64_t>(hi));
    g_push(1);
    uint64_t* r = g_call();
    return r != nullptr && (r[0] & 0xFF) != 0;
}

// _REMOVE_OUTFIT_KIT_FROM_PED / _0xD91AA37E72B91618: (Ped, item) -> void.
void native_remove_item(const uint64_t ped[2], uint32_t item) {
    g_init(0xD91AA37E72B91618ULL);
    g_push(ped[0]);
    g_push(ped[1]);
    g_push(static_cast<uint64_t>(item));
    g_call();
}

// -------------------------------------------------------------------------------------------------
//  R6: catalog manager -> catalogs -> item-set node trees
//  Layouts from home-makeup-1.3.0/home_makeup.c (1.0.2.1):
//    catalog mgr pointer  : game_base + 0x0ABB8E50
//    mgr + 0x10 = catalogs, mgr + 0x18 = u16 count; catalog entry 40 bytes:
//      +0x00 hash, +0x08 roots ptr, +0x10 u16 root count
//    item_set_node_t (0x38):
//      +0x00 hash, +0x04 label_hash, +0x18 children ptr, +0x20 u16 child_count,
//      +0x28 entries ptr, +0x30 u16 entry_count; entries stride 24, first u32 = item hash.
// -------------------------------------------------------------------------------------------------
constexpr uintptr_t kRvaCatalogMgr = 0x0ABB8E50ULL;
constexpr uint32_t kCatJasonMirror = 0xE993EC0Du;
constexpr uint32_t kCatLuciaMirror = 0xF5244559u;
constexpr uint32_t kCatSalon       = 0x1546FB62u;
constexpr uint32_t kCatBarber      = 0x50D3744Eu;

struct WalkStats {
    unsigned nodes = 0;
    unsigned entries = 0;
    unsigned matches = 0;
    unsigned errors = 0;
};

bool read_catalog_manager(uintptr_t& mgr, uintptr_t& catalogs, uint16_t& count) {
    uint64_t p = 0;
    if (!ensure_base() || !rd(g_gameBase + kRvaCatalogMgr, p) || !p) return false;
    mgr = static_cast<uintptr_t>(p);
    uint64_t c = 0;
    if (!rd(mgr + 0x10, c) || !c) return false;
    catalogs = static_cast<uintptr_t>(c);
    if (!rd(mgr + 0x18, count)) return false;
    return count > 0 && count <= 4096;
}

void walk_node(FILE* dump, FILE* search, uintptr_t node, int depth, const char* path, WalkStats& st) {
    if (depth > 8 || st.nodes > 300000) return;
    uint32_t hash = 0, label = 0;
    if (!rd(node, hash) || !rd(node + 4, label)) { ++st.errors; return; }

    uint64_t children = 0, entries = 0;
    uint16_t childCount = 0, entryCount = 0;
    rd(node + 0x18, children);
    rd(node + 0x20, childCount);
    rd(node + 0x28, entries);
    rd(node + 0x30, entryCount);
    if (childCount > 64) childCount = 0;       // same sanity bounds as Home Makeup
    if (entryCount > 256) entryCount = 0;

    ++st.nodes;
    if (dump) {
        std::fprintf(dump, "%*snode %s hash=0x%08X label=0x%08X children=%u entries=%u\n",
                     depth * 2, "", path, hash, label, unsigned(childCount), unsigned(entryCount));
    }

    bool hit = (hash == kCatChest || hash == kCatArmpit || hash == kCatLeg || hash == kCatBody || hash == kCatGenital);
    uint32_t items[256];
    uint16_t got = 0;
    for (uint16_t i = 0; i < entryCount; ++i) {
        uint32_t item = 0;
        if (!rd(entries + static_cast<uintptr_t>(i) * 24, item)) break;
        items[got++] = item;
        ++st.entries;
        if (dump) {
            const char* nm = variantName(item);
            std::fprintf(dump, "%*s  [%u] 0x%08X%s%s\n", depth * 2, "", unsigned(i), item, nm ? "  " : "", nm ? nm : "");
        }
        if (variantName(item) != nullptr) hit = true;
    }

    if (hit) {
        ++st.matches;
        char line[300];
        snprintf(line, sizeof line, "[%s] node hash=0x%08X label=0x%08X entries=%u", path, hash, label, unsigned(got));
        logf("probe: hair candidate node %s", line);
        if (search) {
            std::fprintf(search, "MATCH %s\n", line);
            for (uint16_t i = 0; i < got; ++i) {
                const char* nm = variantName(items[i]);
                std::fprintf(search, "    [%u] 0x%08X %s\n", unsigned(i), items[i], nm ? nm : "");
            }
        }
    }

    for (uint16_t i = 0; i < childCount; ++i) {
        uint64_t child = 0;
        if (!rd(children + static_cast<uintptr_t>(i) * 8, child) || !child) continue;
        char childPath[96];
        snprintf(childPath, sizeof childPath, "%s.%u", path, unsigned(i));
        walk_node(dump, search, static_cast<uintptr_t>(child), depth + 1, childPath, st);
    }
}

struct CatalogRef { uint32_t hash; uintptr_t roots; uint16_t count; bool found; };

void dump_known_catalogs(FILE* f, bool onlyJason, FILE* search, WalkStats& total, CatalogRef* outRefs, int* outFound) {
    uintptr_t mgr = 0, catalogs = 0;
    uint16_t count = 0;
    if (!read_catalog_manager(mgr, catalogs, count)) {
        std::fprintf(f, "# catalog manager not readable (base=%s)\n", g_baseNote);
        logf("probe: catalog manager not readable (game base %s)", g_baseNote);
        return;
    }
    std::fprintf(f, "# catalog manager=0x%llX catalogs=0x%llX count=%u (base=%s)\n",
                 (unsigned long long)mgr, (unsigned long long)catalogs, unsigned(count), g_baseNote);
    std::fprintf(f, "# catalog list (hash, roots, root_count):\n");
    for (uint16_t i = 0; i < count; ++i) {
        const uintptr_t e = catalogs + static_cast<uintptr_t>(i) * 40;
        uint32_t hash = 0;
        uint64_t roots = 0;
        uint16_t rc = 0;
        if (!rd(e, hash)) continue;
        rd(e + 8, roots);
        rd(e + 0x10, rc);
        const bool known = (hash == kCatJasonMirror || hash == kCatLuciaMirror || hash == kCatSalon || hash == kCatBarber);
        std::fprintf(f, "#  [%u] hash=0x%08X roots=0x%llX root_count=%u%s\n", unsigned(i), hash,
                     (unsigned long long)roots, unsigned(rc), known ? (hash == kCatJasonMirror ? "  <-- Jason home mirror" : "  <-- known") : "");
        if (!known || !roots || rc == 0 || rc > 512) continue;
        if (onlyJason && hash != kCatJasonMirror) continue;

        if (outRefs && outFound && *outFound < 4) {
            outRefs[*outFound].hash = hash;
            outRefs[*outFound].roots = static_cast<uintptr_t>(roots);
            outRefs[*outFound].count = rc;
            outRefs[*outFound].found = true;
            ++*outFound;
        }

        std::fprintf(f, "\n===== catalog 0x%08X : %u root(s) =====\n", hash, unsigned(rc));
        for (uint16_t r = 0; r < rc; ++r) {
            uint64_t root = 0;
            if (!rd(static_cast<uintptr_t>(roots) + static_cast<uintptr_t>(r) * 8, root) || !root) continue;
            char path[24];
            snprintf(path, sizeof path, "r%u", unsigned(r));
            walk_node(f, search, static_cast<uintptr_t>(root), 1, path, total);
        }
    }
}

// -------------------------------------------------------------------------------------------------
//  Reports
// -------------------------------------------------------------------------------------------------
void write_open_questions(const char* trigger) {
    FILE* f = open_data("probe_open_questions.md");
    if (!f) return;
    std::fprintf(f,
        "# FluffyJSON Probe - open questions\n\n"
        "_Written by FluffyJSON Probe %s after: %s_\n\n"
        "## Probe state\n\n"
        "- Game base: %s\n"
        "- ViceHook: %s\n"
        "- Last action: %s\n"
        "- R6 Body Hair node search: %s\n"
        "- R2/R3 worn-hair probe: %s\n"
        "- R3 experiment last result: %s\n\n"
        "## Still to find out\n\n"
        "- [ ] **R1 (visual)** Preview each of the 5-6 variants per family (chest/armpit/leg/body) and record\n"
        "      which model = which visible density, and which family covers the arms and the buttock\n"
        "      ('buttlock') area. Files: probe_worn_hair.txt / probe_mirror_catalog.txt.\n"
        "- [ ] **R2 (vanilla records)** Which drawable/material records do the two vanilla Chest Hair\n"
        "      items (0x83675BCE Hairy, 0x9092F625 Shaved) map to? They are not in the NPC kits; check the\n"
        "      current look via the worn probe (run it while wearing Hairy Chest) or the item database.\n"
        "- [ ] **R3 (wear path)** Does _APPLY_INVENTORY_ITEM_TO_PED accept an NPC kit hair item on Jason\n"
        "      directly (experiment result above: wornNow=yes/no)? If no, pin a kit that defines the item\n"
        "      first (looks::pinKit / ensureKit idea, see DEVELOPMENT.md 3.11 note 7), then retry.\n"
        "- [ ] **R6 (mirror list)** Body Hair item-set node hash / entries (see R6 line above). Then:\n"
        "      where the native Body Hair menu gets its entries, and whether the 3 new entries can be\n"
        "      added the Home Makeup way (backup node, point entries/children at our own arrays, set a\n"
        "      Home Free acquire cost 0x3B79583B for the new items).\n"
        "- [ ] **R7 (strength recipe)** Confirm how material parameters and model blending work in game\n"
        "      for the new tiers (light/regular/thick / straight/curly meshes share one material pair).\n\n"
        "## Files in this folder\n\n"
        "- `probe_mirror_catalog.txt` - full item-set trees of the four known catalogs\n"
        "- `probe_bodyhair_search.txt` - Jason mirror catalog: nodes that reference hair items\n"
        "- `probe_natives.txt` - nativeExists answers and PLAYER_PED_ID\n"
        "- `probe_worn_hair.txt` - IS_META_PED_USING_COMPONENT for every candidate item\n\n",
        PROBE_VERSION, trigger ? trigger : "?", g_baseNote, g_vhNote, g_lastStatus, g_findSummary, g_wornSummary,
        g_applySummary[0] ? g_applySummary : "(none yet)");
    std::fclose(f);
}

// -------------------------------------------------------------------------------------------------
//  Jobs (run on Kerosene's worker fiber; may WAIT with scriptWait)
// -------------------------------------------------------------------------------------------------
void jobDumpCatalogs(void*) {
    ensure_base();
    resolve_vh();
    char path[600];
    data_path("probe_mirror_catalog.txt", path, sizeof path);
    FILE* f = std::fopen(path, "wb");
    if (!f) { snprintf(g_lastStatus, sizeof g_lastStatus, "cannot open %s", path); return; }
    std::fprintf(f, "# FluffyJSON Probe - mirror catalog dump (game base %s)\n", g_baseNote);
    WalkStats st;
    CatalogRef refs[4]{};
    int found = 0;
    dump_known_catalogs(f, false, nullptr, st, refs, &found);
    std::fprintf(f, "\n# totals: nodes=%u entries=%u matchingNodes=%u readErrors=%u catalogsDumped=%d\n",
                 st.nodes, st.entries, st.matches, st.errors, found);
    std::fclose(f);
    snprintf(g_lastStatus, sizeof g_lastStatus, "catalog dump: %u nodes, %u entries, %d catalogs -> probe_mirror_catalog.txt",
             st.nodes, st.entries, found);
    logf("probe: %s", g_lastStatus);
    write_open_questions("catalog dump");
}

void jobFindBodyHair(void*) {
    ensure_base();
    resolve_vh();
    char path[600];
    data_path("probe_bodyhair_search.txt", path, sizeof path);
    FILE* sf = std::fopen(path, "wb");
    if (!sf) { snprintf(g_lastStatus, sizeof g_lastStatus, "cannot open %s", path); return; }
    std::fprintf(sf, "# FluffyJSON Probe - items referencing hair candidates in Jason's home mirror catalog (0x%08X)\n", kCatJasonMirror);
    WalkStats st;
    CatalogRef refs[4]{};
    int found = 0;
    dump_known_catalogs(sf, true, sf, st, refs, &found);
    std::fprintf(sf, "\n# totals: nodes=%u entries=%u matchingNodes=%u readErrors=%u\n", st.nodes, st.entries, st.matches, st.errors);
    std::fclose(sf);
    if (found == 0) {
        snprintf(g_findSummary, sizeof g_findSummary, "Jason mirror catalog 0x%08X not found or unreadable; see probe_bodyhair_search.txt", kCatJasonMirror);
    } else if (st.matches == 0) {
        snprintf(g_findSummary, sizeof g_findSummary, "catalog read (%u nodes, %u entries) but no node references our hair items", st.nodes, st.entries);
    } else {
        snprintf(g_findSummary, sizeof g_findSummary, "%u matching node(s) in %u nodes / %u entries - see probe_bodyhair_search.txt & ViceHook.log",
                 st.matches, st.nodes, st.entries);
    }
    logf("probe: search: %s", g_findSummary);
    write_open_questions("body hair search");
}

void jobProbeWorn(void*) {
    resolve_vh();
    uint64_t ref[2] = {0, 0};
    if (!get_player_ped(ref)) {
        snprintf(g_wornSummary, sizeof g_wornSummary, "PLAYER_PED_ID failed or ViceHook exports missing");
        logf("probe: %s", g_wornSummary);
        write_open_questions("worn probe");
        return;
    }
    uint64_t ped = 0, meta = 0;
    if (!ped_to_meta(ref, ped, meta)) {
        snprintf(g_wornSummary, sizeof g_wornSummary, "MetaPed look unreadable (%s; base %s)", g_routineNote, g_baseNote);
        logf("probe: %s", g_wornSummary);
        write_open_questions("worn probe");
        return;
    }
    WornRec worn[kMaxWorn];
    const int n = read_worn_records(meta, worn, kMaxWorn);
    char path[600];
    data_path("probe_worn_hair.txt", path, sizeof path);
    FILE* f = std::fopen(path, "wb");
    if (f) std::fprintf(f, "# FluffyJSON Probe - MetaPed component list of the player ped\n# ref 0x%016llX 0x%016llX, CPed*=0x%llX, MetaPed*=0x%llX\n# routines: %s\n",
                        (unsigned long long)ref[0], (unsigned long long)ref[1], (unsigned long long)ped, (unsigned long long)meta, g_routineNote);
    if (n < 0) {
        if (f) std::fprintf(f, "# component list unreadable\n");
        if (f) std::fclose(f);
        snprintf(g_wornSummary, sizeof g_wornSummary, "MetaPed component list unreadable (meta=0x%llX)", (unsigned long long)meta);
        logf("probe: %s", g_wornSummary);
        write_open_questions("worn probe");
        return;
    }
    int hits = 0, first = -1, otherHair = 0;
    char otherHairNote[120] = "";
    for (int i = 0; i < n; ++i) {
        const char* nm = variantName(worn[i].item);
        const bool hairCat = (worn[i].cat == kCatChest || worn[i].cat == kCatArmpit || worn[i].cat == kCatLeg || worn[i].cat == kCatBody || worn[i].cat == kCatGenital);
        if (f) {
            std::fprintf(f, "[%3d] item=0x%08X cat=0x%08X%s%s%s%s\n", i, worn[i].item, worn[i].cat,
                         nm ? "  CANDIDATE: " : "", nm ? nm : "",
                         hairCat ? "  (hair category)" : "",
                         worn[i].keyed ? "  keyed" : "");
        }
        if (nm) { ++hits; if (first < 0) { for (int k = 0; k < kVariantCount; ++k) if (kVariants[k].item == worn[i].item) { first = k; break; } } }
        if (hairCat && !nm) {
            ++otherHair;
            if (!otherHairNote[0]) snprintf(otherHairNote, sizeof otherHairNote, "other hair-cat item=0x%08X cat=0x%08X", worn[i].item, worn[i].cat);
        }
    }
    if (f) std::fclose(f);
    if (first >= 0) snprintf(g_wornSummary, sizeof g_wornSummary, "%d candidate hair item(s) worn (%d components): %s (0x%08X)", hits, n, kVariants[first].label, kVariants[first].item);
    else if (otherHair) snprintf(g_wornSummary, sizeof g_wornSummary, "no candidate among %d components; %d other hair-category item(s): %s", n, otherHair, otherHairNote);
    else snprintf(g_wornSummary, sizeof g_wornSummary, "no candidate hair item among %d worn components", n);
    logf("probe: worn probe: %s", g_wornSummary);
    write_open_questions("worn probe");
}

// Asks the game's BuildItemKey whether each candidate item is currently in the item database for male / female.
void jobCheckItemKeys(void*) {
    ensure_base();
    resolve_vh();
    const bool routines = check_meta_routines();
    char path[600];
    data_path("probe_item_keys.txt", path, sizeof path);
    FILE* f = std::fopen(path, "wb");
    if (f) std::fprintf(f, "# FluffyJSON Probe - BuildItemKey (0x01A67930) for our candidates\n# base %s; routines: %s\n# a zeroed key = item not known for that gender\n", g_baseNote, g_routineNote);
    int knownM = 0, knownF = 0;
    for (int i = 0; i < kVariantCount; ++i) {
        uint8_t km[12] = {}, kf[12] = {};
        const bool bm = routines && game_build_key(kVariants[i].item, 0u, km);   // 0 = male
        const bool bf = routines && game_build_key(kVariants[i].item, 1u, kf);   // 1 = female
        if (bm) ++knownM;
        if (bf) ++knownF;
        if (f) std::fprintf(f, "%-46s 0x%08X  male=%s key=%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X  female=%s key=%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X\n",
                            kVariants[i].label, kVariants[i].item, bm ? "known" : "not-known",
                            km[0], km[1], km[2], km[3], km[4], km[5], km[6], km[7], km[8], km[9], km[10], km[11],
                            bf ? "known" : "not-known",
                            kf[0], kf[1], kf[2], kf[3], kf[4], kf[5], kf[6], kf[7], kf[8], kf[9], kf[10], kf[11]);
    }
    if (f) std::fclose(f);
    if (!routines) snprintf(g_lastStatus, sizeof g_lastStatus, "item key check failed: routines %s", g_routineNote);
    else snprintf(g_lastStatus, sizeof g_lastStatus, "item keys: %d/%d known for male, %d/%d female -> probe_item_keys.txt", knownM, kVariantCount, knownF, kVariantCount);
    logf("probe: %s", g_lastStatus);
    write_open_questions("item key check");
}

// R7: list every strand-hair object of the player ped (colour set + material set names at +0x1F0/+0x1F4)
// and dump the material/colour set values together with the raw qwords around them.
void jobDumpHairObjects(void*) {
    ensure_base();
    resolve_vh();
    char path[600];
    data_path("probe_hair_objects.txt", path, sizeof path);
    FILE* f = std::fopen(path, "wb");
    if (f) std::fprintf(f, "# FluffyJSON Probe - strand hair objects of the player ped (Modmee haircol_game.inc hc_walk, 1.0.2.1)\n# base %s\n", g_baseNote);

    auto finish = [&](const char* summary) {
        if (f) std::fclose(f);
        snprintf(g_hairSummary, sizeof g_hairSummary, "%s", summary);
        logf("probe: hair objects: %s", g_hairSummary);
        write_open_questions("hair objects dump");
    };
    uint64_t ref[2] = {0, 0};
    if (!get_player_ped(ref)) { finish("PLAYER_PED_ID failed"); return; }
    uint64_t ped = 0, meta = 0;
    if (!ped_to_meta(ref, ped, meta)) { finish("ped/MetaPed unreadable"); return; }

    uint64_t handler = 0, app = 0, pieces = 0, lists = 0;
    uint32_t n = 0, bits[7] = {};
    bool ok = rd(ped + 0x28, handler) && handler >= 0x10000;
    if (ok) ok = rd(handler + 0x150, app) && app >= 0x10000;
    if (ok) ok = rd(app + 0x1C, n) && n <= 224;
    if (ok) ok = rd(app + 0x20, pieces) && pieces >= 0x10000;
    if (ok) ok = rd(app + 0xE0, lists) && lists >= 0x10000;
    if (ok) ok = rmem(app + 0x384, bits, sizeof bits);
    if (f) std::fprintf(f, "# CPed*=0x%llX handler(+0x28)=0x%llX appearance(+0x150)=0x%llX pieces(+0x20)=0x%llX lists(+0xE0)=0x%llX n(+0x1C)=%u\n",
                        (unsigned long long)ped, (unsigned long long)handler, (unsigned long long)app,
                        (unsigned long long)pieces, (unsigned long long)lists, unsigned(n));
    if (!ok) { finish("hair walk pointers unreadable (appearance layout differs?)"); return; }

    struct SetCount { uint32_t hash; unsigned count; };
    SetCount matSets[64] = {}, colSets[64] = {};
    int nMat = 0, nCol = 0;
    unsigned usedPieces = 0, strandPieces = 0, barePieces = 0, objects = 0, handlesMissing = 0;

    for (uint32_t i = 0; i < n; ++i) {
        if (!((bits[i >> 5] >> (i & 31)) & 1u)) continue;
        ++usedPieces;
        const uintptr_t pieceAddr = static_cast<uintptr_t>(pieces) + static_cast<uintptr_t>(i) * 0x110;
        uint32_t item = 0, place = 0;
        if (!rd(pieceAddr + 0x10, item) || !rd(pieceAddr + 0x1C, place)) continue;
        uint64_t hp = 0;
        uint16_t cnt = 0;
        if (!rd(static_cast<uintptr_t>(lists) + static_cast<uintptr_t>(i) * 0x10, hp) ||
            !rd(static_cast<uintptr_t>(lists) + static_cast<uintptr_t>(i) * 0x10 + 8, cnt) ||
            hp < 0x10000 || cnt == 0 || cnt > 64) {
            ++barePieces;
            if (f) std::fprintf(f, "piece %u place=0x%08X (%s) item=0x%08X: no strand hair\n", unsigned(i), place, hair_place_name(place), item);
            continue;
        }
        ++strandPieces;
        if (f) std::fprintf(f, "piece %u place=0x%08X (%s) item=0x%08X: %u hair handle(s)\n", unsigned(i), place, hair_place_name(place), item, unsigned(cnt));
        for (uint16_t k = 0; k < cnt; ++k) {
            uint32_t handle = 0;
            if (!rd(static_cast<uintptr_t>(hp) + static_cast<uintptr_t>(k) * 4, handle)) break;
            const uintptr_t inst = hair_instance(handle);
            if (!inst) { ++handlesMissing; if (f) std::fprintf(f, "    handle 0x%08X -> no live hair object\n", handle); continue; }
            uint32_t cset = 0, mset = 0;
            rd(inst + 0x1F0, cset);
            rd(inst + 0x1F4, mset);
            uint64_t raw[4] = {};
            rmem(inst + 0x1F0, raw, sizeof raw);
            ++objects;
            if (f) std::fprintf(f, "    [%u] handle=0x%08X hair=0x%llX  colourSet(+0x1F0)=0x%08X  materialSet(+0x1F4)=0x%08X\n"
                                  "         raw +0x1F0: %016llX %016llX %016llX %016llX\n",
                                unsigned(k), handle, (unsigned long long)inst, cset, mset,
                                (unsigned long long)raw[0], (unsigned long long)raw[1], (unsigned long long)raw[2], (unsigned long long)raw[3]);
            bool found = false;
            for (int m = 0; m < nMat; ++m) if (matSets[m].hash == mset) { ++matSets[m].count; found = true; break; }
            if (!found && nMat < 64) matSets[nMat++] = {mset, 1};
            found = false;
            for (int c = 0; c < nCol; ++c) if (colSets[c].hash == cset) { ++colSets[c].count; found = true; break; }
            if (!found && nCol < 64) colSets[nCol++] = {cset, 1};
        }
    }

    if (f) {
        std::fprintf(f, "\n# totals: appearance pieces n=%u, in-use bits set=%u, strand pieces=%u, pieces without strand hair=%u, hair objects=%u, dead handles=%u\n",
                     unsigned(n), usedPieces, strandPieces, barePieces, objects, handlesMissing);
        std::fprintf(f, "# unique material sets (+0x1F4): %d\n", nMat);
        for (int m = 0; m < nMat; ++m) std::fprintf(f, "#   materialSet 0x%08X  used by %u hair object(s)\n", matSets[m].hash, matSets[m].count);
        std::fprintf(f, "# unique colour sets (+0x1F0): %d\n", nCol);
        for (int c = 0; c < nCol; ++c) std::fprintf(f, "#   colourSet 0x%08X  used by %u hair object(s)\n", colSets[c].hash, colSets[c].count);
    }
    char summary[300];
    if (objects == 0) snprintf(summary, sizeof summary, "no strand hair objects (%u in-use pieces, %u bare)", usedPieces, barePieces);
    else snprintf(summary, sizeof summary, "%u hair objects in %u pieces; %d material set(s): 0x%08X%s; %d colour set(s) -> probe_hair_objects.txt",
                  objects, strandPieces, nMat, nMat ? matSets[0].hash : 0u, nMat > 1 ? ",…" : "", nCol);
    finish(summary);
}

struct NativeCheck { const char* name; uint64_t hash; };

void jobCheckNatives(void*) {
    resolve_vh();
    char path[600];
    data_path("probe_natives.txt", path, sizeof path);
    FILE* f = std::fopen(path, "wb");
    if (f) std::fprintf(f, "# FluffyJSON Probe - ViceHook nativeExists / PLAYER_PED_ID\n# ViceHook: %s\n", g_vhNote);
    static const NativeCheck checks[] = {
        {"PLAYER_PED_ID",                              0x6471F11FF69D8A77ULL},
        {"PED::IS_META_PED_USING_COMPONENT",           0xB9548C32BD16DC09ULL},
        {"_APPLY_INVENTORY_ITEM_TO_PED",               0x33E80177B03DA5B6ULL},
        {"_REMOVE_OUTFIT_KIT_FROM_PED",                0xD91AA37E72B91618ULL},
        {"_ITEMDATABASE_GET_ITEM_SET_ENTRIES",         0x5A40EA054C33F259ULL},
        {"_ITEMDATABASE_GET_ITEM_SUBSET_ENTRIES",      0xD6970931B37304B3ULL},
        {"_GET_EQUIPPED_OUTFIT_FOR_PED",               0xC876053467457493ULL},
        {"_GET_EQUIPPED_ITEM_KIT_DATA_FOR_PED",        0x21657BA953693A3BULL},
        {"_IS_PED_WEARING_ITEM_IN_CATEGORY",           0xEF6490AA6C162BBAULL},
        {"_REQUEST_OUTFIT_COLLECTION",                 0xF3C87E2F9F2FF6B1ULL},
        {"_COPY_APPEARANCE_OF_PED_TO_OUTFIT_COLLECTION", 0xC4A66B60B1AB2291ULL},
    };
    int yes = 0, no = 0;
    for (const NativeCheck& n : checks) {
        bool e = g_exists ? g_exists(n.hash) : false;
        if (e) ++yes; else ++no;
        if (f) std::fprintf(f, "%s 0x%016llX %s%s\n", g_exists ? (e ? "yes" : "no ") : "?  ", (unsigned long long)n.hash, n.name,
                            g_exists ? "" : "  (nativeExists export missing)");
    }
    uint64_t ped[2] = {0, 0};
    const bool gotPed = get_player_ped(ped);
    if (f) std::fprintf(f, "\nPLAYER_PED_ID -> %s cells 0x%016llX 0x%016llX\n", gotPed ? "ok" : "FAILED",
                        (unsigned long long)ped[0], (unsigned long long)ped[1]);
    if (f) std::fclose(f);
    snprintf(g_lastStatus, sizeof g_lastStatus, "native check: %d yes / %d no; PLAYER_PED_ID %s -> probe_natives.txt", yes, no, gotPed ? "ok" : "failed");
    logf("probe: %s", g_lastStatus);
    write_open_questions("native check");
}

// -------------------------------------------------------------------------------------------------
//  Experiments (only with the enable toggle on)
// -------------------------------------------------------------------------------------------------
bool g_expEnabled = false;
int g_selected = 0;

void onExpToggle(void*, int32_t on) { g_expEnabled = on != 0; }
void onVariant(void*, int32_t v) { if (v >= 0 && v < kVariantCount) g_selected = v; }

void txtSelected(void*, char* out, uint32_t cap) {
    const Variant& v = kVariants[g_selected];
    snprintf(out, cap, "%s (0x%08X, %s)", v.label, v.item, categoryName(v.category));
}

void txtApply(void*, char* out, uint32_t cap) {
    snprintf(out, cap, "%s", g_applySummary[0] ? g_applySummary : "(no experiment yet)");
}

bool worn_has(uint64_t meta, uint32_t item) {
    WornRec w[kMaxWorn];
    const int n = read_worn_records(meta, w, kMaxWorn);
    if (n < 0) return false;
    for (int i = 0; i < n; ++i)
        if (w[i].item == item) return true;
    return false;
}

// R3 experiment: mirrors Kerosene metaped::wearPiece's real sequence instead of calling the wear
// native on a cold asset: build the 12-byte key, ask IsMetaPedAssetResident, RequestMetaPedAsset if
// not resident, poll until resident (up to 6 s on the worker fiber), then _APPLY_INVENTORY_ITEM_TO_PED,
// wait 400 ms and read the ped's MetaPed component list again to see whether the item is worn.
void jobApplySelected(void* user) {
    const int idx = int(reinterpret_cast<intptr_t>(user));
    if (idx < 0 || idx >= kVariantCount) return;
    const Variant& v = kVariants[idx];
    ensure_base();
    resolve_vh();
    uint64_t ref[2] = {0, 0};
    if (!get_player_ped(ref)) {
        snprintf(g_applySummary, sizeof g_applySummary, "apply %s: PLAYER_PED_ID failed", v.label);
        logf("probe: %s", g_applySummary);
        return;
    }
    uint64_t ped = 0, meta = 0;
    if (!ped_to_meta(ref, ped, meta)) {
        snprintf(g_applySummary, sizeof g_applySummary, "apply %s: MetaPed look unreadable (%s; base %s)", v.label, g_routineNote, g_baseNote);
        logf("probe: %s", g_applySummary);
        write_open_questions("apply experiment");
        return;
    }

    // 1. Does the game's own key builder know this item for Jason's body (male) right now?
    uint8_t built[12] = {};
    const bool inDb = game_build_key(v.item, 0u, built);   // 0 = male (Jason)

    // 2. Kerosene extraKey: our own 12-byte key (NPC kit items are outside the catalog).
    uint8_t key[12];
    build_extra_key(key, v.item, 0x44E21C90u, 0u);         // 0 = male => hi 0xFF0F0401

    int removed = 0, afterCount = -1;
    unsigned waited = 0;
    bool queued = false, now = false;

    // Do not touch the look at all when the item database doesn't know the item yet.
    if (!inDb) {
        snprintf(g_applySummary, sizeof g_applySummary,
                 "apply %s: NOT known in item DB for male (BuildItemKey = %02X%02X%02X%02X...); stopped before changing anything; this item needs its NPC kit pinned first",
                 v.label, built[0], built[1], built[2], built[3]);
        logf("probe: %s", g_applySummary);
        write_open_questions("apply experiment");
        return;
    }

    // 3. Is the asset resident? If not, request it and poll on the worker fiber.
    //    This happens BEFORE taking anything off, so a failure leaves Jason's look untouched.
    int resident = -1, request = -1;
    const uintptr_t residentAddr = g_gameBase + static_cast<uintptr_t>(kRvaResident);
    const uintptr_t requestAddr = g_gameBase + static_cast<uintptr_t>(kRvaRequest);
    if (sig_ok(kRvaResident, kSigResident, sizeof kSigResident))
        resident = reinterpret_cast<ResidentFn>(residentAddr)(key) ? 1 : 0;
    if (resident == 0 && sig_ok(kRvaRequest, kSigRequest, sizeof kSigRequest)) {
        alignas(16) uint8_t out[16] = {};
        alignas(16) float pos[4] = {};
        alignas(16) Delegate32 none[2] = {};
        reinterpret_cast<RequestFn>(requestAddr)(out, key, 0, pos, &none[0], &none[1]);
        request = std::memcmp(out, key, 12) == 0 ? 1 : 0;
        if (request == 1 && g_wait) {
            for (int t = 0; t < 60; ++t) {   // up to 6 s, as Kerosene's wear path
                g_wait(100);
                waited += 100;
                resident = reinterpret_cast<ResidentFn>(residentAddr)(key) ? 1 : 0;
                if (resident == 1) break;
            }
        }
    }
    if (resident != 1) {
        snprintf(g_applySummary, sizeof g_applySummary,
                 "apply %s: inItemDB(male)=yes; resident=0 (request=%s, waited %ums); stopped before changing anything",
                 v.label, request == 1 ? "taken" : request == 0 ? "refused" : "not sent", waited);
        logf("probe: %s", g_applySummary);
        write_open_questions("apply experiment");
        return;
    }

    // 4. The piece is loaded. Take off whatever is worn in the same MetaPed category, then wear it.
    WornRec worn[kMaxWorn];
    const int n0 = read_worn_records(meta, worn, kMaxWorn);
    if (n0 > 0) {
        for (int i = 0; i < n0; ++i) {
            if (worn[i].item == v.item || worn[i].cat != v.category) continue;
            native_remove_item(ref, worn[i].item);
            ++removed;
        }
        if (removed && g_wait) g_wait(150);
    }
    uint64_t lo = 0; uint32_t hi = 0;
    std::memcpy(&lo, key, 8);
    std::memcpy(&hi, key + 8, 4);
    if (g_init && g_push && g_call) {
        g_init(0x33E80177B03DA5B6ULL);
        g_push(ref[0]);
        g_push(ref[1]);
        g_push(lo);
        g_push(static_cast<uint64_t>(hi));
        g_push(1);
        uint64_t* r = g_call();
        queued = r != nullptr && (r[0] & 0xFF) != 0;
    }
    if (g_wait) g_wait(400);
    uint64_t p2 = 0, m2 = 0;
    if (ped_to_meta(ref, p2, m2)) {
        WornRec w2[kMaxWorn];
        afterCount = read_worn_records(m2, w2, kMaxWorn);
        if (afterCount > 0)
            for (int i = 0; i < afterCount; ++i)
                if (w2[i].item == v.item) { now = true; break; }
    }

    snprintf(g_applySummary, sizeof g_applySummary,
             "apply %s: inItemDB(male)=yes; resident=1 (request=%s, waited %ums); wearNative=%s; wornNow=%s; removed=%d; components=%d",
             v.label, request == 1 ? "taken" : request == 0 ? "refused" : "not needed", waited,
             queued ? "TRUE" : "FALSE", now ? "yes" : "no", removed, afterCount);
    logf("probe: %s", g_applySummary);
    logf("probe: key = %02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X  buildItemKey = %02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X",
         key[0], key[1], key[2], key[3], key[4], key[5], key[6], key[7], key[8], key[9], key[10], key[11],
         built[0], built[1], built[2], built[3], built[4], built[5], built[6], built[7], built[8], built[9], built[10], built[11]);
    write_open_questions("apply experiment");
}

void jobRemoveSelected(void* user) {
    const int idx = int(reinterpret_cast<intptr_t>(user));
    if (idx < 0 || idx >= kVariantCount) return;
    const Variant& v = kVariants[idx];
    ensure_base();
    resolve_vh();
    uint64_t ref[2] = {0, 0};
    if (!get_player_ped(ref)) {
        snprintf(g_applySummary, sizeof g_applySummary, "remove %s: PLAYER_PED_ID failed", v.label);
        return;
    }
    uint64_t ped = 0, meta = 0;
    if (!ped_to_meta(ref, ped, meta)) {
        snprintf(g_applySummary, sizeof g_applySummary, "remove %s: MetaPed look unreadable (%s)", v.label, g_routineNote);
        logf("probe: %s", g_applySummary);
        return;
    }
    const bool before = worn_has(meta, v.item);
    if (!before) {
        snprintf(g_applySummary, sizeof g_applySummary, "remove %s: not worn; nothing done", v.label);
        logf("probe: %s", g_applySummary);
        write_open_questions("remove experiment");
        return;
    }
    native_remove_item(ref, v.item);
    if (g_wait) g_wait(300);
    uint64_t p2 = 0, m2 = 0;
    const bool after = ped_to_meta(ref, p2, m2) && worn_has(m2, v.item);
    snprintf(g_applySummary, sizeof g_applySummary, "remove %s: worn before=%s, after=%s", v.label, before ? "yes" : "no", after ? "yes" : "no");
    logf("probe: %s", g_applySummary);
    write_open_questions("remove experiment");
}

// -------------------------------------------------------------------------------------------------
//  One-click restore: back to the two vanilla chest-hair tiers (Shaved = tier 1, Hairy = tier 2).
//  Removes every experimental hair component this probe knows (all candidates, plus the bodyhair /
//  armpit / chest categories), then puts the vanilla catalog item on Jason through the same
//  BuildItemKey -> resident -> wear path. Leg/genital original components are left alone if they
//  are not one of our candidates.
// -------------------------------------------------------------------------------------------------
void jobRestoreVanilla(void* user) {
    const int tier = int(reinterpret_cast<intptr_t>(user));   // 1 = Shaved Chest, 2 = Hairy Chest
    const uint32_t target = tier == 1 ? 0x9092F625u : 0x83675BCEu;
    const char* name = tier == 1 ? "Shaved Chest (vanilla tier 1)" : "Hairy Chest (vanilla tier 2)";
    ensure_base();
    resolve_vh();
    uint64_t ref[2] = {0, 0};
    if (!get_player_ped(ref)) {
        snprintf(g_applySummary, sizeof g_applySummary, "restore tier %d: PLAYER_PED_ID failed", tier);
        logf("probe: %s", g_applySummary);
        return;
    }
    uint64_t ped = 0, meta = 0;
    if (!ped_to_meta(ref, ped, meta)) {
        snprintf(g_applySummary, sizeof g_applySummary, "restore tier %d: MetaPed look unreadable (%s)", tier, g_routineNote);
        logf("probe: %s", g_applySummary);
        write_open_questions("restore vanilla");
        return;
    }

    uint8_t built[12] = {};
    const bool known = game_build_key(target, 0u, built);   // 0 = male; a catalog item, built by the game
    uint8_t key[12];
    std::memcpy(key, built, 12);
    key[10] = 0x0F;   // all LODs, as Kerosene guardedKey does

    // Make sure the vanilla asset is resident before taking anything off.
    int resident = -1, request = -1;
    unsigned waited = 0;
    const uintptr_t residentAddr = g_gameBase + static_cast<uintptr_t>(kRvaResident);
    if (known && sig_ok(kRvaResident, kSigResident, sizeof kSigResident))
        resident = reinterpret_cast<ResidentFn>(residentAddr)(key) ? 1 : 0;
    if (known && resident == 0 && sig_ok(kRvaRequest, kSigRequest, sizeof kSigRequest)) {
        alignas(16) uint8_t out[16] = {};
        alignas(16) float pos[4] = {};
        alignas(16) Delegate32 none[2] = {};
        reinterpret_cast<RequestFn>(g_gameBase + static_cast<uintptr_t>(kRvaRequest))(out, key, 0, pos, &none[0], &none[1]);
        request = std::memcmp(out, key, 12) == 0 ? 1 : 0;
        if (request == 1 && g_wait) {
            for (int t = 0; t < 60; ++t) {
                g_wait(100);
                waited += 100;
                resident = reinterpret_cast<ResidentFn>(residentAddr)(key) ? 1 : 0;
                if (resident == 1) break;
            }
        }
    }
    if (!known || resident != 1) {
        snprintf(g_applySummary, sizeof g_applySummary,
                 "restore tier %d (%s): vanilla item not usable right now (BuildItemKey known=%s, resident=%d); look unchanged",
                 tier, name, known ? "yes" : "no", resident);
        logf("probe: %s", g_applySummary);
        write_open_questions("restore vanilla");
        return;
    }

    // Remove the experimental hair pieces (and anything in the categories vanilla doesn't use here).
    WornRec worn[kMaxWorn];
    const int n0 = read_worn_records(meta, worn, kMaxWorn);
    int removed = 0;
    if (n0 > 0) {
        for (int i = 0; i < n0; ++i) {
            const uint32_t it = worn[i].item, cat = worn[i].cat;
            bool candidate = false;
            for (int k = 0; k < kVariantCount; ++k)
                if (kVariants[k].item == it) { candidate = true; break; }
            const bool strip = candidate || cat == kCatChest || cat == kCatBody || cat == kCatArmpit;
            if (strip) { native_remove_item(ref, it); ++removed; }
        }
        if (removed && g_wait) g_wait(200);
    }

    uint64_t lo = 0; uint32_t hi = 0;
    std::memcpy(&lo, key, 8);
    std::memcpy(&hi, key + 8, 4);
    bool ok = false;
    if (g_init && g_push && g_call) {
        g_init(0x33E80177B03DA5B6ULL);
        g_push(ref[0]);
        g_push(ref[1]);
        g_push(lo);
        g_push(static_cast<uint64_t>(hi));
        g_push(1);
        uint64_t* r = g_call();
        ok = r != nullptr && (r[0] & 0xFF) != 0;
    }
    if (g_wait) g_wait(400);

    // Read back: what does the chest-hair category hold now?
    uint64_t p2 = 0, m2 = 0;
    uint32_t chestNow = 0;
    int leftHair = 0, total = -1;
    if (ped_to_meta(ref, p2, m2)) {
        WornRec w2[kMaxWorn];
        total = read_worn_records(m2, w2, kMaxWorn);
        if (total > 0) {
            for (int i = 0; i < total; ++i) {
                if (w2[i].cat == kCatChest) chestNow = w2[i].item;
                if (w2[i].cat == kCatChest || w2[i].cat == kCatArmpit || w2[i].cat == kCatLeg ||
                    w2[i].cat == kCatBody || w2[i].cat == kCatGenital) ++leftHair;
            }
        }
    }
    snprintf(g_applySummary, sizeof g_applySummary,
             "RESTORE vanilla tier %d (%s): wear=%s; removed %d experimental piece(s); chest component now 0x%08X; %d hair-category component(s) left; %d components total",
             tier, name, ok ? "TRUE" : "FALSE", removed, chestNow, leftHair, total);
    logf("probe: %s", g_applySummary);
    write_open_questions(tier == 1 ? "restore vanilla tier 1" : "restore vanilla tier 2");
    notifyf("Probe: restored vanilla tier %d (%s) %s", tier, tier == 1 ? "Shaved" : "Hairy", ok ? "- done" : "- wear returned FALSE, see log");
}

// -------------------------------------------------------------------------------------------------
//  Fixed recipes for Level 3 / 4 / 5 (code presets; players never pick variants):
//    Level 3 = vanilla Hairy Chest (catalog 0x83675BCE) + bodyhairfull mr1_007 straight_regular 0xE8E570B6
//    Level 4 = vanilla Hairy Chest                        + bodyhairfull mr1_001 straight_regular 0x9B95D614
//    Level 5 = vanilla Hairy Chest                        + bodyhairfull mr1_004 straight_thick    0xC1EBA2C7
// -------------------------------------------------------------------------------------------------
const uint32_t kQuickTierItem[3] = {0xE8E570B6u, 0x9B95D614u, 0xC1EBA2C7u};
const char* const kQuickTierName[3] = {
    "Body 007 straight_regular", "Body 001 straight_regular", "Body 004 straight_thick"
};

void jobQuickTier(void* user) {
    const int idx = int(reinterpret_cast<intptr_t>(user));   // 0 = tier 3, 1 = tier 4, 2 = tier 5
    if (idx < 0 || idx > 2) return;
    const int tier = idx + 3;
    const uint32_t target = kQuickTierItem[idx];
    ensure_base();
    resolve_vh();
    uint64_t ref[2] = {0, 0};
    if (!get_player_ped(ref)) {
        snprintf(g_applySummary, sizeof g_applySummary, "TIER %d quick switch: PLAYER_PED_ID failed", tier);
        logf("probe: %s", g_applySummary);
        return;
    }
    uint64_t ped = 0, meta = 0;
    if (!ped_to_meta(ref, ped, meta)) {
        snprintf(g_applySummary, sizeof g_applySummary, "TIER %d quick switch: MetaPed unreadable (%s)", tier, g_routineNote);
        logf("probe: %s", g_applySummary);
        write_open_questions("quick tier");
        return;
    }

    int removed = 0;
    WornRec worn[kMaxWorn];
    int n = read_worn_records(meta, worn, kMaxWorn);

    // 1. The vanilla Hairy Chest layer is always part of the recipe. Make sure it is on.
    uint32_t chest = 0;
    for (int i = 0; i < n; ++i) if (worn[i].cat == kCatChest) chest = worn[i].item;
    const bool hasHairy = (chest == 0x83675BCEu || chest == 0xB2024167u);
    if (!hasHairy) {
        uint8_t hk[12];
        int res = -1, req = -1; unsigned waited = 0;
        if (!prepare_item_key(0x83675BCEu, hk, &res, &waited, &req)) {
            snprintf(g_applySummary, sizeof g_applySummary,
                     "TIER %d quick switch: vanilla Hairy base not ready (resident=%d, request=%d); look unchanged",
                     tier, res, req);
            logf("probe: %s", g_applySummary);
            write_open_questions("quick tier");
            return;
        }
        for (int i = 0; i < n; ++i)
            if (worn[i].cat == kCatChest) { native_remove_item(ref, worn[i].item); ++removed; }
        if (removed && g_wait) g_wait(200);
        wear_key_now(ref, hk);
        if (g_wait) g_wait(400);
        if (!ped_to_meta(ref, ped, meta)) {
            snprintf(g_applySummary, sizeof g_applySummary, "TIER %d quick switch: MetaPed unreadable after wearing Hairy base", tier);
            logf("probe: %s", g_applySummary);
            write_open_questions("quick tier");
            return;
        }
        n = read_worn_records(meta, worn, kMaxWorn);
        chest = 0;
        for (int i = 0; i < n; ++i) if (worn[i].cat == kCatChest) chest = worn[i].item;
        if (!chest) {
            snprintf(g_applySummary, sizeof g_applySummary, "TIER %d quick switch: Hairy base did not show up in the look; stopped", tier);
            logf("probe: %s", g_applySummary);
            write_open_questions("quick tier");
            return;
        }
    }

    // 2. The tier's bodyhairfull straight variant (extra key, male).
    uint8_t tk[12];
    int res = -1, req = -1; unsigned waited = 0;
    if (!prepare_item_key(target, tk, &res, &waited, &req)) {
        snprintf(g_applySummary, sizeof g_applySummary,
                 "TIER %d quick switch: target %s not ready (resident=%d, request=%d, waited %ums); look unchanged apart from base",
                 tier, kQuickTierName[idx], res, req, waited);
        logf("probe: %s", g_applySummary);
        write_open_questions("quick tier");
        return;
    }

    // 3. Strip any other experimental hair piece (other candidates, whole bodyhair / armpit categories).
    for (int i = 0; i < n; ++i) {
        const uint32_t it = worn[i].item, cat = worn[i].cat;
        if (it == target) continue;
        bool candidate = false;
        for (int k = 0; k < kVariantCount; ++k) if (kVariants[k].item == it) { candidate = true; break; }
        if (candidate || cat == kCatBody || cat == kCatArmpit) { native_remove_item(ref, it); ++removed; }
    }
    if (removed && g_wait) g_wait(200);

    // 4. Wear the target, wait, read back.
    const bool attempted = wear_key_now(ref, tk);
    if (g_wait) g_wait(400);
    uint64_t p2 = 0, m2 = 0;
    bool targetNow = false;
    uint32_t chestNow = 0;
    int total = -1;
    if (ped_to_meta(ref, p2, m2)) {
        WornRec w2[kMaxWorn];
        total = read_worn_records(m2, w2, kMaxWorn);
        for (int i = 0; i < total; ++i) {
            if (w2[i].item == target) targetNow = true;
            if (w2[i].cat == kCatChest) chestNow = w2[i].item;
        }
    }
    snprintf(g_applySummary, sizeof g_applySummary,
             "TIER %d quick switch (vanilla Hairy + %s): wear=%s; targetWorn=%s; chest=0x%08X; removed=%d; components=%d",
             tier, kQuickTierName[idx], attempted ? "TRUE" : "FALSE", targetNow ? "yes" : "no",
             chestNow, removed, total);
    logf("probe: %s", g_applySummary);
    write_open_questions("quick tier");
    notifyf("Probe: quick switch TIER %d -> %s", tier, targetNow ? "done" : "see log");
}

// -------------------------------------------------------------------------------------------------
//  Hair parameter lab (first experimental sliders): strand hair objects' own scalar fields.
//  From the 15:02 dump, hair object +0x200 is a float around 0.989..0.995 and +0x204 is a float of
//  about 0.000245 / 0.00049 m (0.245 / 0.49 mm) for hairstyle / beard / brow -- the width range of a
//  groom strand. The sliders scale these two floats on the body-hair strand objects only
//  (places: chest 0x775184B7, leg 0x904BB7CE, genital 0x8C8F5410, armpit 0x13CF4B00, body 0xA228CC57).
//  Originals are kept per hair object; "Reset" writes them back. This is a lab experiment: the game
//  may rebuild hair objects, in which case move a slider again to re-apply.
// -------------------------------------------------------------------------------------------------
struct HairLabOrig { uintptr_t inst; uint32_t orig200, orig204; };
HairLabOrig g_lab[128];
int g_labCount = 0;
float g_labWidth = 1.0f, g_labA = 1.0f;
char g_labSummary[300] = "Hair lab: not applied yet (sliders at 1.00)";

bool is_body_hair_place(uint32_t place) {
    return place == 0x775184B7u || place == 0x904BB7CEu || place == 0x8C8F5410u ||
           place == 0x13CF4B00u || place == 0xA228CC57u;
}

// Current strand-hair objects on body-hair places of the player ped.
int collect_body_hair_insts(uintptr_t out[], int maxOut) {
    uint64_t ref[2] = {0, 0};
    uint64_t ped = 0, meta = 0;
    if (!get_player_ped(ref) || !ped_to_meta(ref, ped, meta)) return 0;
    uint64_t handler = 0, app = 0, pieces = 0, lists = 0;
    uint32_t n = 0, bits[7] = {};
    if (!rd(ped + 0x28, handler) || handler < 0x10000) return 0;
    if (!rd(handler + 0x150, app) || app < 0x10000) return 0;
    if (!rd(app + 0x1C, n) || n > 224 || !rd(app + 0x20, pieces) || pieces < 0x10000) return 0;
    if (!rd(app + 0xE0, lists) || lists < 0x10000 || !rmem(app + 0x384, bits, sizeof bits)) return 0;
    int count = 0;
    for (uint32_t i = 0; i < n && count < maxOut; ++i) {
        if (!((bits[i >> 5] >> (i & 31)) & 1u)) continue;
        const uintptr_t pieceAddr = static_cast<uintptr_t>(pieces) + static_cast<uintptr_t>(i) * 0x110;
        uint32_t place = 0;
        if (!rd(pieceAddr + 0x1C, place) || !is_body_hair_place(place)) continue;
        uint64_t hp = 0; uint16_t cnt = 0;
        if (!rd(static_cast<uintptr_t>(lists) + static_cast<uintptr_t>(i) * 0x10, hp) ||
            !rd(static_cast<uintptr_t>(lists) + static_cast<uintptr_t>(i) * 0x10 + 8, cnt) ||
            hp < 0x10000 || cnt == 0 || cnt > 64) continue;
        for (uint16_t k = 0; k < cnt && count < maxOut; ++k) {
            uint32_t handle = 0;
            if (!rd(static_cast<uintptr_t>(hp) + static_cast<uintptr_t>(k) * 4, handle)) break;
            const uintptr_t inst = hair_instance(handle);
            if (inst) out[count++] = inst;
        }
    }
    return count;
}

void lab_apply() {
    ensure_base();
    uintptr_t insts[128];
    const int n = collect_body_hair_insts(insts, 128);
    int applied = 0, stored = 0;
    for (int i = 0; i < n; ++i) {
        HairLabOrig* e = nullptr;
        for (int k = 0; k < g_labCount; ++k) if (g_lab[k].inst == insts[i]) { e = &g_lab[k]; break; }
        if (!e) {
            uint32_t a = 0, b = 0;
            if (!rd(insts[i] + 0x200, a) || !rd(insts[i] + 0x204, b)) continue;
            if (g_labCount < 128) { g_lab[g_labCount] = {insts[i], a, b}; e = &g_lab[g_labCount++]; ++stored; }
            else continue;
        }
        const float a = *reinterpret_cast<const float*>(&e->orig200) * g_labA;
        const float b = *reinterpret_cast<const float*>(&e->orig204) * g_labWidth;
        if (wmem(insts[i] + 0x200, &a, 4) && wmem(insts[i] + 0x204, &b, 4)) ++applied;
    }
    if (n == 0) snprintf(g_labSummary, sizeof g_labSummary, "Hair lab: no body-hair strand objects right now (wear TIER 3/4/5 first); sliders width x%.2f, +200 x%.3f", g_labWidth, g_labA);
    else {
        uint32_t b0 = 0;
        if (g_labCount > 0) b0 = g_lab[0].orig204;
        const float base = *reinterpret_cast<const float*>(&b0);
        snprintf(g_labSummary, sizeof g_labSummary, "Hair lab: %d body-hair strand object(s), %d written (+%d new); width x%.2f -> +0x204 %.6f m; +0x200 x%.3f", n, applied, stored, g_labWidth, base * g_labWidth, g_labA);
    }
    logf("probe: %s", g_labSummary);
}

void onLabWidth(void*, float v) { g_labWidth = v; lab_apply(); }
void onLabA(void*, float v) { g_labA = v; lab_apply(); }
void onLabReset(void*) {
    ensure_base();
    uintptr_t insts[128];
    const int n = collect_body_hair_insts(insts, 128);
    int restored = 0;
    for (int i = 0; i < n; ++i)
        for (int k = 0; k < g_labCount; ++k)
            if (g_lab[k].inst == insts[i]) {
                if (wmem(insts[i] + 0x200, &g_lab[k].orig200, 4) && wmem(insts[i] + 0x204, &g_lab[k].orig204, 4)) ++restored;
                break;
            }
    g_labWidth = 1.0f; g_labA = 1.0f;
    snprintf(g_labSummary, sizeof g_labSummary, "Hair lab: reset to originals on %d of %d object(s); move a slider again after re-dressing", restored, n);
    logf("probe: %s", g_labSummary);
}



// -------------------------------------------------------------------------------------------------
//  MIRROR TRACE HOOKS (read-only logging, v0.3.2)
//  Uses ViceHook's exported hookInstall (MinHook inline detour): int hookInstall(HMODULE module,
//  void* target, void* detour, void** original, const void* expected, int expectedSize).
//  Hooks only LOG arguments/results; they never change them. Targets (GTA VI 1.0.2.1, Home Makeup
//  research): GET_ITEM_SET_ENTRIES 0x03E8DA00, UNLOCK_IS_UNLOCKED 0x044CB870, UNLOCK_IS_VISIBLE
//  0x044CB930, UNLOCK_IS_FLAG_SET 0x044CB810 (native handlers, ctx={args, ret, arg_count});
//  CTEXT_GET 0x0375D280 (direct function const char*(out_ctx, label_hash, flag)).
//  Purpose: opening the normal (unpatched) mirror and reading the log shows which lookups the menu
//  makes for the vanilla Body Hair entries, so the same lookups can later be answered for our ids.
// -------------------------------------------------------------------------------------------------
struct MirrorTraceCtx { uint64_t* args; uint64_t* ret; int32_t arg_count; };
typedef void (*MirrorNativeHandler)(MirrorTraceCtx*);
typedef const char* (*MirrorCtextFn)(void* out_ctx, uint32_t label_hash, uint8_t flag);
typedef int (*VhHookInstallFn)(HMODULE module, void* target, void* detour, void** original, const void* expected, int expectedSize);
typedef BOOL (*VhHookRemoveFn)(int id);

constexpr uint64_t kTraceRvaGetEntries = 0x03E8DA00ULL;
constexpr uint64_t kTraceRvaUnlock = 0x044CB870ULL;
constexpr uint64_t kTraceRvaUnlockVisible = 0x044CB930ULL;
constexpr uint64_t kTraceRvaUnlockFlag = 0x044CB810ULL;
constexpr uint64_t kTraceRvaCtextGet = 0x0375D280ULL;
const uint8_t kTraceExpGetEntries[13] = {0x56,0x57,0x53,0x48,0x83,0xEC,0x30,0x83,0x79,0x10,0x00,0x48,0x89};
const uint8_t kTraceExpUnlock[13] = {0x56,0x57,0x48,0x83,0xEC,0x28,0x83,0x79,0x10,0x00,0x48,0x89,0xCE};
const uint8_t kTraceExpCtext[13] = {0x56,0x57,0x53,0x48,0x83,0xEC,0x40,0x45,0x31,0xC9,0x31,0xF6,0xE8};

MirrorNativeHandler g_origGetEntries = nullptr;
MirrorNativeHandler g_origUnlock = nullptr;
MirrorNativeHandler g_origUnlockVisible = nullptr;
MirrorNativeHandler g_origUnlockFlag = nullptr;
MirrorCtextFn g_origCtext = nullptr;
MirrorNativeHandler g_origInvGetGuid = nullptr, g_origExecTx = nullptr, g_origRemoveSingle = nullptr, g_origRemoveGroom = nullptr;
int g_hookGetEntries = 0, g_hookUnlock = 0, g_hookUnlockVisible = 0, g_hookUnlockFlag = 0, g_hookCtext = 0;
int g_hookInvGetGuid = 0, g_hookExecTx = 0, g_hookRemoveSingle = 0, g_hookRemoveGroom = 0;
constexpr uint64_t kTraceRvaInvGetGuid = 0x03E8A200ULL, kTraceRvaExecTx = 0x00DAAC10ULL, kTraceRvaRemoveSingle = 0x0114A5A0ULL, kTraceRvaRemoveGroom = 0x02777040ULL;
const uint8_t kTraceExpRemoveSingle[13] = {0x41,0x56,0x56,0x57,0x53,0x48,0x83,0xEC,0x68,0x48,0x89,0xD6,0x48};
const uint8_t kTraceExpExecTx[13] = {0x56,0x57,0x53,0x48,0x83,0xEC,0x30,0x48,0x8B,0x01,0x48,0x89,0xD7};
const uint8_t kTraceExpRemoveGroom[13] = {0x56,0x57,0x53,0x48,0x83,0xEC,0x20,0x89,0xCE,0x48,0x8D,0x0D,0x68};
bool g_traceInstalled = false;
uint64_t g_traceActiveUntil = 0;
uint64_t g_traceMirrorUntil = 0;   // 120 s after an item-set read: keep logging mirror selection flow
int g_traceLines = 0;
constexpr int kTraceMaxLines = 1600;
char g_traceStatus[300] = "lookup hooks not installed yet (CTEXT/unlock pass-through + override for the 3 new ids)";

void traceLog(const char* fmt, ...) {
    if (g_traceLines >= kTraceMaxLines) return;
    char b[420];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof b, fmt, a);
    va_end(a);
    ++g_traceLines;
    logf("FluffyJSON trace: %s", b);
}

bool mirrorIsOurItem(uint32_t h) { return h == 0xE8E570B6u || h == 0x9B95D614u || h == 0xC1EBA2C7u; }
bool g_mirrorCatalogTestActive = false;
bool mirrorIsCatalogTestItem(uint32_t h) { return h == 0xB18CFC9Au || h == 0xDA40D3D4u || h == 0x095F2DE5u; }
const char* mirrorNameFor(uint32_t h) {
    // Placeholder display names for the 3 new mirror rows (edit here to rename). The menu asks
    // CTEXT_GET with label_hash == item id; these strings answer exactly that lookup.
    if (h == 0xE8E570B6u) return "Fluffy Level 3";
    if (h == 0x9B95D614u) return "Fluffy Level 4";
    if (h == 0xC1EBA2C7u) return "Fluffy Level 5";
    return nullptr;
}

void mirrorTraceGetEntries(MirrorTraceCtx* ctx) {
    uint64_t now = GetTickCount64();
    if (ctx && ctx->args && ctx->arg_count >= 1) {
        const uint32_t cat = uint32_t(ctx->args[0]);
        const uint32_t set = ctx->arg_count >= 2 ? uint32_t(ctx->args[1]) : 0u;
        g_traceActiveUntil = now + 4000;
        if (cat == 0xE993EC0Du || cat == 0xF5244559u || cat == 0x1546FB62u || cat == 0x50D3744Eu) g_traceMirrorUntil = now + 120000;
        traceLog("GET_ITEM_SET_ENTRIES cat=0x%08X set=0x%08X arg_count=%d", cat, set, int(ctx->arg_count));
    }
    if (g_origGetEntries) g_origGetEntries(ctx);
    if (ctx && ctx->ret) traceLog("  GET_ITEM_SET_ENTRIES -> ret0=0x%llX ret1=0x%llX", (unsigned long long)ctx->ret[0], (unsigned long long)ctx->ret[1]);
    (void)now;
}

void traceUnlockCommon(const char* name, MirrorTraceCtx* ctx, MirrorNativeHandler orig) {
    if (orig) orig(ctx);
    if (ctx && ctx->args && ctx->arg_count >= 1 && ctx->ret) {
        const uint32_t h = uint32_t(ctx->args[0]);
        if (mirrorIsOurItem(h) || (g_mirrorCatalogTestActive && mirrorIsCatalogTestItem(h))) {
            *reinterpret_cast<uint32_t*>(ctx->ret) = 1u;   // visible / unlocked / flag set for our ids (or catalog test ids)
            if (g_traceLines < kTraceMaxLines) traceLog("%s arg0=0x%08X -> forced 1 for FluffyJSON item", name, h);
            return;
        }
    }
    if ((GetTickCount64() <= g_traceActiveUntil || GetTickCount64() <= g_traceMirrorUntil) && ctx) {
        const unsigned long long a0 = (ctx->args && ctx->arg_count >= 1) ? (unsigned long long)ctx->args[0] : 0ULL;
        const unsigned long long a1 = (ctx->args && ctx->arg_count >= 2) ? (unsigned long long)ctx->args[1] : 0ULL;
        const uint32_t r = ctx->ret ? uint32_t(ctx->ret[0]) : 0xFFFFFFFFu;
        traceLog("%s arg0=0x%08X arg1=0x%08X arg_count=%d -> ret=0x%08X", name, uint32_t(a0), uint32_t(a1), int(ctx->arg_count), r);
    }
}
void mirrorTraceUnlock(MirrorTraceCtx* ctx) { traceUnlockCommon("UNLOCK_IS_UNLOCKED", ctx, g_origUnlock); }
void mirrorTraceUnlockVisible(MirrorTraceCtx* ctx) { traceUnlockCommon("UNLOCK_IS_VISIBLE", ctx, g_origUnlockVisible); }
void mirrorTraceUnlockFlag(MirrorTraceCtx* ctx) { traceUnlockCommon("UNLOCK_IS_FLAG_SET", ctx, g_origUnlockFlag); }

const char* mirrorTraceCtext(void* out_ctx, uint32_t label_hash, uint8_t flag) {
    if (const char* mine = mirrorNameFor(label_hash)) {
        if (g_traceLines < kTraceMaxLines) traceLog("CTEXT_GET label=0x%08X -> \"%s\" (FluffyJSON name)", label_hash, mine);
        return mine;
    }
    const char* s = g_origCtext ? g_origCtext(out_ctx, label_hash, flag) : nullptr;
    const uint64_t now = GetTickCount64();
    const bool interesting = mirrorIsOurItem(label_hash) || mirrorIsCatalogTestItem(label_hash) ||
        label_hash == 0x4954F355u || label_hash == 0x046D6935u || label_hash == 0x6DABC317u || label_hash == 0xD7ED7F0Cu ||
        label_hash == 0xFFD9F000u || label_hash == 0x4EE4BA0Du || label_hash == 0x036D361Eu || label_hash == 0x9092F625u || label_hash == 0x83675BCEu ||
        label_hash == 0x035A1F92u;
    if (now <= g_traceActiveUntil || (now <= g_traceMirrorUntil && interesting)) {
        if (s && readable(reinterpret_cast<uintptr_t>(s), 1)) traceLog("CTEXT_GET label=0x%08X flag=%u -> \"%.60s\"", label_hash, unsigned(flag), s);
        else traceLog("CTEXT_GET label=0x%08X flag=%u -> (null/unreadable)", label_hash, unsigned(flag));
    }
    return s;
}

void traceAnyCall(const char* name, MirrorTraceCtx* ctx, MirrorNativeHandler orig) {
    if (orig) orig(ctx);
    const uint64_t now = GetTickCount64();
    if ((now <= g_traceActiveUntil || now <= g_traceMirrorUntil) && ctx) {
        const unsigned long long a0 = (ctx->args && ctx->arg_count >= 1) ? (unsigned long long)ctx->args[0] : 0ULL;
        const unsigned long long a1 = (ctx->args && ctx->arg_count >= 2) ? (unsigned long long)ctx->args[1] : 0ULL;
        const unsigned long long a2 = (ctx->args && ctx->arg_count >= 3) ? (unsigned long long)ctx->args[2] : 0ULL;
        const unsigned long long a3 = (ctx->args && ctx->arg_count >= 4) ? (unsigned long long)ctx->args[3] : 0ULL;
        const unsigned long long r0 = ctx->ret ? (unsigned long long)ctx->ret[0] : 0ULL;
        traceLog("%s argc=%d a0=0x%llX a1=0x%llX a2=0x%llX a3=0x%llX -> ret0=0x%llX", name, int(ctx->arg_count), a0, a1, a2, a3, r0);
    }
}
void mirrorTraceInvGetGuid(MirrorTraceCtx* ctx) { traceAnyCall("INV_GET_GUID", ctx, g_origInvGetGuid); }
void mirrorTraceExecTx(MirrorTraceCtx* ctx) { traceAnyCall("EXEC_INV_TX", ctx, g_origExecTx); }
void mirrorTraceRemoveSingle(MirrorTraceCtx* ctx) { traceAnyCall("REMOVE_SINGLE_ITEM", ctx, g_origRemoveSingle); }
void mirrorTraceRemoveGroom(MirrorTraceCtx* ctx) { traceAnyCall("REMOVE_GROOM_ITEM", ctx, g_origRemoveGroom); }

bool mirrorTraceInstall() {
    if (g_traceInstalled) return true;
    if (!ensure_base() || !g_gameBase) { snprintf(g_traceStatus, sizeof g_traceStatus, "game base not found"); return false; }
    HMODULE vh = GetModuleHandleW(L"ViceHook.dll");
    if (!vh) { snprintf(g_traceStatus, sizeof g_traceStatus, "ViceHook.dll not loaded"); return false; }
    VhHookInstallFn install = reinterpret_cast<VhHookInstallFn>(reinterpret_cast<void*>(GetProcAddress(vh, "hookInstall")));
    if (!install) { snprintf(g_traceStatus, sizeof g_traceStatus, "ViceHook hookInstall export not found"); return false; }
    HMODULE game = reinterpret_cast<HMODULE>(g_gameBase);
    g_traceLines = 0;
    g_traceActiveUntil = 0;
    g_traceMirrorUntil = 0;
    g_hookGetEntries = install(game, reinterpret_cast<void*>(g_gameBase + kTraceRvaGetEntries), reinterpret_cast<void*>(&mirrorTraceGetEntries), reinterpret_cast<void**>(&g_origGetEntries), kTraceExpGetEntries, 13);
    g_hookUnlock = install(game, reinterpret_cast<void*>(g_gameBase + kTraceRvaUnlock), reinterpret_cast<void*>(&mirrorTraceUnlock), reinterpret_cast<void**>(&g_origUnlock), kTraceExpUnlock, 13);
    g_hookUnlockVisible = install(game, reinterpret_cast<void*>(g_gameBase + kTraceRvaUnlockVisible), reinterpret_cast<void*>(&mirrorTraceUnlockVisible), reinterpret_cast<void**>(&g_origUnlockVisible), kTraceExpUnlock, 13);
    g_hookUnlockFlag = install(game, reinterpret_cast<void*>(g_gameBase + kTraceRvaUnlockFlag), reinterpret_cast<void*>(&mirrorTraceUnlockFlag), reinterpret_cast<void**>(&g_origUnlockFlag), kTraceExpUnlock, 13);
    g_hookCtext = install(game, reinterpret_cast<void*>(g_gameBase + kTraceRvaCtextGet), reinterpret_cast<void*>(&mirrorTraceCtext), reinterpret_cast<void**>(&g_origCtext), kTraceExpCtext, 13);
    g_hookInvGetGuid = install(game, reinterpret_cast<void*>(g_gameBase + kTraceRvaInvGetGuid), reinterpret_cast<void*>(&mirrorTraceInvGetGuid), reinterpret_cast<void**>(&g_origInvGetGuid), kTraceExpUnlock, 13);
    g_traceInstalled = g_hookGetEntries && g_hookUnlock && g_hookUnlockVisible && g_hookUnlockFlag && g_hookCtext;
    snprintf(g_traceStatus, sizeof g_traceStatus, "hooks: getEntries=%d unlock=%d visible=%d flag=%d ctext=%d invGuid=%d (first five nonzero=armed; invGuid log-only; execTx/remSingle/remGroom NOT hooked: they are not native handlers; trace max %d lines)",
             g_hookGetEntries, g_hookUnlock, g_hookUnlockVisible, g_hookUnlockFlag, g_hookCtext, g_hookInvGetGuid, kTraceMaxLines);
    logf("FluffyJSON: trace install: %s", g_traceStatus);
    return g_traceInstalled;
}

void mirrorTraceRemove() {
    HMODULE vh = GetModuleHandleW(L"ViceHook.dll");
    VhHookRemoveFn rem = vh ? reinterpret_cast<VhHookRemoveFn>(reinterpret_cast<void*>(GetProcAddress(vh, "hookRemove"))) : nullptr;
    if (rem) {
        if (g_hookGetEntries) rem(g_hookGetEntries);
        if (g_hookUnlock) rem(g_hookUnlock);
        if (g_hookUnlockVisible) rem(g_hookUnlockVisible);
        if (g_hookUnlockFlag) rem(g_hookUnlockFlag);
        if (g_hookCtext) rem(g_hookCtext);
        if (g_hookInvGetGuid) rem(g_hookInvGetGuid);
    }
    g_hookGetEntries = g_hookUnlock = g_hookUnlockVisible = g_hookUnlockFlag = g_hookCtext = 0;
    g_hookInvGetGuid = g_hookExecTx = g_hookRemoveSingle = g_hookRemoveGroom = 0;
    g_origGetEntries = g_origUnlock = g_origUnlockVisible = g_origUnlockFlag = nullptr;
    g_origInvGetGuid = g_origExecTx = g_origRemoveSingle = g_origRemoveGroom = nullptr;
    g_origCtext = nullptr;
    g_traceInstalled = false;
    snprintf(g_traceStatus, sizeof g_traceStatus, "trace hooks removed");
}

void txtTrace(void*, char* out, uint32_t cap) { snprintf(out, cap, "%s", g_traceStatus); }
void onTraceInstall(void*) { mirrorTraceInstall(); }
void onTraceRemove(void*) { mirrorTraceRemove(); }

// -------------------------------------------------------------------------------------------------
//  MIRROR MENU PATCH (native safehouse mirror, R6 first step) - merged from the former main addon.
//  Jason home mirror catalog 0xE993EC0D -> Body Hair item-set node 0x036D361E (entries contain the
//  two vanilla chest-hair ids). Entries stride 24. We save the node's original entries pointer /
//  count / capacity, copy the original 2 entries verbatim and append 3 clones of the Hairy entry
//  with only the first dword (item hash) replaced. Restored on shutdown and DLL detach.
//  NOT DONE YET: unlock/cost handling for the new item ids, display names, strength sliders.
// -------------------------------------------------------------------------------------------------
constexpr uint64_t kMirrorCatalogMgrPtr = 0x0ABB8E50ULL;
constexpr uint32_t kMirrorCatalogJason = 0xE993EC0Du;
constexpr uint32_t kMirrorNodeBodyHair = 0x036D361Eu;
constexpr uint32_t kMirrorItemShaved = 0x9092F625u;
constexpr uint32_t kMirrorItemHairy  = 0x83675BCEu;
constexpr uint32_t kMirrorItemL3 = 0xE8E570B6u;   // bodyhairfull mr1_007 straight_regular
constexpr uint32_t kMirrorItemL4 = 0x9B95D614u;   // bodyhairfull mr1_001 straight_regular
constexpr uint32_t kMirrorItemL5 = 0xC1EBA2C7u;   // bodyhairfull mr1_004 straight_thick
constexpr int kMirrorEntryStride = 24;
constexpr int kMirrorMaxEntries = 8;

struct MirrorNode {
    uint32_t hash;          // +0x00
    uint32_t label_hash;    // +0x04
    uint8_t  pad0[0x10];    // +0x08
    MirrorNode** children;  // +0x18
    uint16_t child_count;   // +0x20
    uint16_t child_cap;     // +0x22
    uint8_t  pad1[4];       // +0x24
    uint8_t* entries;       // +0x28
    uint16_t entry_count;   // +0x30
    uint16_t entry_cap;     // +0x32
    uint8_t  pad2[4];       // +0x34..0x38
};

MirrorNode* g_mirrorNode = nullptr;
uint8_t* g_mirrorOrigEntries = nullptr;
uint16_t g_mirrorOrigCount = 0, g_mirrorOrigCap = 0;
alignas(16) uint8_t g_mirrorNewEntries[kMirrorMaxEntries * kMirrorEntryStride];
uint16_t g_mirrorNewCount = 0, g_mirrorNewCap = 0;
uint8_t g_mirrorTemplate[kMirrorEntryStride];
bool g_mirrorPatched = false;
char g_mirrorStatus[280] = "waiting: installing lookup hooks, then patching the Body Hair node";
uint64_t g_mirrorNextTry = 0;

MirrorNode* mirrorFindBodyHair(MirrorNode* node, int depth) {
    if (!node || depth > 6 || reinterpret_cast<uintptr_t>(node) < 0x10000) return nullptr;
    if (!readable(reinterpret_cast<uintptr_t>(node), sizeof(MirrorNode))) return nullptr;
    if (node->hash == kMirrorNodeBodyHair && node->entries && node->entry_count >= 2 && node->entry_count <= 32) {
        bool hasShaved = false, hasHairy = false;
        if (readable(reinterpret_cast<uintptr_t>(node->entries), size_t(node->entry_count) * kMirrorEntryStride)) {
            for (uint16_t i = 0; i < node->entry_count; ++i) {
                uint32_t h = 0;
                std::memcpy(&h, node->entries + size_t(i) * kMirrorEntryStride, 4);
                if (h == kMirrorItemShaved) hasShaved = true;
                if (h == kMirrorItemHairy) hasHairy = true;
            }
        }
        if (hasShaved && hasHairy) return node;
    }
    const uint16_t cc = node->child_count;
    if (node->children && cc > 0 && cc <= 64 && readable(reinterpret_cast<uintptr_t>(node->children), size_t(cc) * 8)) {
        for (uint16_t i = 0; i < cc; ++i) {
            MirrorNode* r = mirrorFindBodyHair(node->children[i], depth + 1);
            if (r) return r;
        }
    }
    return nullptr;
}

MirrorNode* mirrorLocate() {
    if (!ensure_base() || !g_gameBase) return nullptr;
    uintptr_t mgr = 0;
    if (!rd(g_gameBase + kMirrorCatalogMgrPtr, mgr) || mgr < 0x10000) return nullptr;
    uintptr_t cats = 0; uint16_t count = 0;
    if (!rd(mgr + 0x10, cats) || cats < 0x10000 || !rd(mgr + 0x18, count) || count == 0 || count > 256) return nullptr;
    for (uint16_t i = 0; i < count; ++i) {
        const uintptr_t ce = cats + size_t(i) * 40;
        uint32_t hash = 0;
        if (!rd(ce, hash) || hash != kMirrorCatalogJason) continue;
        uintptr_t roots = 0; uint16_t rootCount = 0;
        if (!rd(ce + 0x08, roots) || roots < 0x10000 || !rd(ce + 0x10, rootCount) || rootCount == 0 || rootCount > 16) return nullptr;
        for (uint16_t r = 0; r < rootCount; ++r) {
            MirrorNode* root = nullptr;
            if (!rd(roots + size_t(r) * 8, root)) continue;
            MirrorNode* hit = mirrorFindBodyHair(root, 0);
            if (hit) return hit;
        }
        return nullptr;
    }
    return nullptr;
}

// Read-only: dump the full 24-byte records of every entry in the Jason home mirror catalog,
// with the Body Hair node first. Writes mirror_entries_dump.txt into the addon data dir.
int g_mirrorDumpNodes = 0, g_mirrorDumpEntries = 0;
void mirrorDumpTree(FILE* f, MirrorNode* node, int depth) {
    if (!f || !node || depth > 6 || g_mirrorDumpNodes > 256) return;
    if (!readable(reinterpret_cast<uintptr_t>(node), sizeof(MirrorNode))) return;
    ++g_mirrorDumpNodes;
    const uint16_t oc = node->entry_count, cc = node->child_count;
    const bool entOk = node->entries && oc > 0 && oc <= 512 && readable(reinterpret_cast<uintptr_t>(node->entries), size_t(oc) * 24);
    std::fprintf(f, "%*snode hash=0x%08X label=0x%08X entry_count=%u entry_cap=%u entries=0x%llX child_count=%u\n",
                 depth * 2, "", node->hash, node->label_hash, unsigned(oc), unsigned(node->entry_cap),
                 (unsigned long long)reinterpret_cast<uintptr_t>(node->entries), unsigned(cc));
    if (entOk) {
        for (uint16_t i = 0; i < oc; ++i) {
            const uint8_t* e = node->entries + size_t(i) * 24;
            ++g_mirrorDumpEntries;
            std::fprintf(f, "%*s  entry[%u] ", depth * 2, "", unsigned(i));
            for (int k = 0; k < 24; ++k) std::fprintf(f, "%02X%s", e[k], (k == 3 || k == 7 || k == 11 || k == 15 || k == 19) ? " " : "");
            uint32_t d0 = 0, d1 = 0, d2 = 0;
            std::memcpy(&d0, e, 4); std::memcpy(&d1, e + 4, 4); std::memcpy(&d2, e + 8, 4);
            std::fprintf(f, "  d0=0x%08X d1=0x%08X d2=0x%08X\n", d0, d1, d2);
        }
    }
    if (node->children && cc > 0 && cc <= 64 && readable(reinterpret_cast<uintptr_t>(node->children), size_t(cc) * 8))
        for (uint16_t i = 0; i < cc; ++i) mirrorDumpTree(f, node->children[i], depth + 1);
}

void mirrorDumpEntries() {
    if (!ensure_base() || !g_gameBase) { snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "game base not found"); return; }
    char path[600];
    data_path("mirror_entries_dump.txt", path, sizeof path);
    FILE* f = std::fopen(path, "wb");
    if (!f) { snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "cannot open mirror_entries_dump.txt"); return; }
    std::fprintf(f, "# FluffyJSON read-only mirror catalog entry dump (v%s, base 0x%llX)\n", PROBE_VERSION, (unsigned long long)g_gameBase);
    uintptr_t mgr = 0;
    if (!rd(g_gameBase + kMirrorCatalogMgrPtr, mgr) || mgr < 0x10000) { std::fprintf(f, "# catalog manager not readable\n"); std::fclose(f); snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "catalog manager not readable"); return; }
    uintptr_t cats = 0; uint16_t count = 0;
    if (!rd(mgr + 0x10, cats) || cats < 0x10000 || !rd(mgr + 0x18, count) || count == 0 || count > 256) { std::fprintf(f, "# catalogs array not readable\n"); std::fclose(f); snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "catalogs array not readable"); return; }
    g_mirrorDumpNodes = g_mirrorDumpEntries = 0;
    for (uint16_t i = 0; i < count; ++i) {
        const uintptr_t ce = cats + size_t(i) * 40;
        uint32_t hash = 0;
        if (!rd(ce, hash) || hash != kMirrorCatalogJason) continue;
        uintptr_t roots = 0; uint16_t rootCount = 0;
        if (!rd(ce + 0x08, roots) || roots < 0x10000 || !rd(ce + 0x10, rootCount) || rootCount == 0 || rootCount > 16) break;
        std::fprintf(f, "# Jason home mirror catalog 0x%08X roots=0x%llX root_count=%u\n", hash, (unsigned long long)roots, unsigned(rootCount));
        for (uint16_t r = 0; r < rootCount; ++r) {
            MirrorNode* root = nullptr;
            if (!rd(roots + size_t(r) * 8, root)) continue;
            // Body Hair subtree first, clearly separated
            MirrorNode* bh = mirrorFindBodyHair(root, 0);
            if (bh) {
                std::fprintf(f, "# ===== Body Hair node (holds both vanilla chest ids) =====\n");
                std::fprintf(f, "# Body Hair: hash=0x%08X label=0x%08X entries=0x%llX entry_count=%u entry_cap=%u children=0x%llX child_count=%u\n",
                             bh->hash, bh->label_hash, (unsigned long long)reinterpret_cast<uintptr_t>(bh->entries),
                             unsigned(bh->entry_count), unsigned(bh->entry_cap),
                             (unsigned long long)reinterpret_cast<uintptr_t>(bh->children), unsigned(bh->child_count));
                mirrorDumpTree(f, bh, 0);
                std::fprintf(f, "# ===== full Jason mirror tree =====\n");
            }
            mirrorDumpTree(f, root, 0);
        }
        break;
    }
    std::fclose(f);
    snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "READ-ONLY dump: %d nodes / %d entries -> mirror_entries_dump.txt (patch disabled)", g_mirrorDumpNodes, g_mirrorDumpEntries);
    logf("FluffyJSON: %s", g_mirrorStatus);
}

void mirrorRestore() {
    g_mirrorCatalogTestActive = false;
    if (!g_mirrorPatched || !g_mirrorNode) return;
    if (readable(reinterpret_cast<uintptr_t>(g_mirrorNode), sizeof(MirrorNode))) {
        wmem(reinterpret_cast<uintptr_t>(g_mirrorNode) + 0x28, &g_mirrorOrigEntries, 8);
        wmem(reinterpret_cast<uintptr_t>(g_mirrorNode) + 0x30, &g_mirrorOrigCount, 2);
        wmem(reinterpret_cast<uintptr_t>(g_mirrorNode) + 0x32, &g_mirrorOrigCap, 2);
        logf("FluffyJSON: mirror Body Hair node restored to the original entries");
    }
    g_mirrorPatched = false;
}

void mirrorApply() {
    if (!ensure_base() || !g_gameBase) { snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "game base not found"); return; }
    MirrorNode* node = mirrorLocate();
    if (!node) {
        g_mirrorPatched = false;
        snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "waiting: Jason mirror catalog / Body Hair node not found yet");
        return;
    }
    if (g_mirrorPatched && g_mirrorNode == node && node->entries == g_mirrorNewEntries) return;   // keep the current (normal or test) patch
    g_mirrorCatalogTestActive = false;
    const uint16_t oc = node->entry_count;
    if (oc < 2 || oc > kMirrorMaxEntries - 3 || node->entry_cap < oc) {
        snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "Body Hair node has unexpected entries: count=%u cap=%u", unsigned(oc), unsigned(node->entry_cap));
        return;
    }
    if (!readable(reinterpret_cast<uintptr_t>(node->entries), size_t(oc) * kMirrorEntryStride)) {
        snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "Body Hair entries buffer unreadable");
        return;
    }
    bool haveTemplate = false;
    for (uint16_t i = 0; i < oc; ++i) {
        const uint8_t* ent = node->entries + size_t(i) * kMirrorEntryStride;
        std::memcpy(g_mirrorNewEntries + size_t(i) * kMirrorEntryStride, ent, kMirrorEntryStride);
        uint32_t h = 0;
        std::memcpy(&h, ent, 4);
        if (h == kMirrorItemHairy) { std::memcpy(g_mirrorTemplate, ent, kMirrorEntryStride); haveTemplate = true; }
    }
    if (!haveTemplate) { snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "Hairy Chest entry not found in Body Hair node"); return; }
    const uint32_t newIds[3] = {kMirrorItemL3, kMirrorItemL4, kMirrorItemL5};
    for (int k = 0; k < 3; ++k) {
        uint8_t* dst = g_mirrorNewEntries + size_t(oc + k) * kMirrorEntryStride;
        std::memcpy(dst, g_mirrorTemplate, kMirrorEntryStride);
        std::memcpy(dst, &newIds[k], 4);
    }
    g_mirrorOrigEntries = node->entries;
    g_mirrorOrigCount = oc;
    g_mirrorOrigCap = node->entry_cap;
    g_mirrorNewCount = uint16_t(oc + 3);
    g_mirrorNewCap = g_mirrorNewCount;
    g_mirrorNode = node;

    bool ok = true;
    uint8_t* newEntriesPtr = &g_mirrorNewEntries[0];   // write the POINTER VALUE into node+0x28 (not the contents!)
    ok = ok && wmem(reinterpret_cast<uintptr_t>(node) + 0x28, &newEntriesPtr, sizeof newEntriesPtr);
    ok = ok && wmem(reinterpret_cast<uintptr_t>(node) + 0x30, &g_mirrorNewCount, 2);
    ok = ok && wmem(reinterpret_cast<uintptr_t>(node) + 0x32, &g_mirrorNewCap, 2);
    g_mirrorPatched = ok;
    if (ok) {
        snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "PATCHED: Body Hair node 0x%08X now has %u entries (2 vanilla + L3 0x%08X, L4 0x%08X, L5 0x%08X)",
                 node->hash, unsigned(g_mirrorNewCount), kMirrorItemL3, kMirrorItemL4, kMirrorItemL5);
        logf("FluffyJSON: %s", g_mirrorStatus);
        logf("FluffyJSON: CTEXT names + UNLOCK visible/unlocked/flag overrides are active for the 3 new ids; acquire cost still untested");
    } else {
        snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "writing the Body Hair node failed");
        wmem(reinterpret_cast<uintptr_t>(node) + 0x28, &g_mirrorOrigEntries, 8);
        wmem(reinterpret_cast<uintptr_t>(node) + 0x30, &g_mirrorOrigCount, 2);
        wmem(reinterpret_cast<uintptr_t>(node) + 0x32, &g_mirrorOrigCap, 2);
        g_mirrorPatched = false;
    }
}

// Diagnostic (safe): same patch, but the 3 appended entries are copies of the VALID Hairy entry
// (item id unchanged). If the mirror then lists 5 rows, the count/array extension works and the
// earlier 2-row result means the menu stops at an unknown item id. If it still lists 2 rows, the
// menu takes the number of rows from somewhere else.
void mirrorApplyDupTest() {
    mirrorRestore();
    g_mirrorCatalogTestActive = false;
    if (!ensure_base() || !g_gameBase) { snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "dup test: game base not found"); return; }
    MirrorNode* node = mirrorLocate();
    if (!node) { snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "dup test: Body Hair node not found"); return; }
    const uint16_t oc = node->entry_count;
    if (oc < 2 || oc > kMirrorMaxEntries - 3 || !node->entries || !readable(reinterpret_cast<uintptr_t>(node->entries), size_t(oc) * kMirrorEntryStride)) {
        snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "dup test: unexpected node (count=%u)", unsigned(oc)); return;
    }
    bool haveTemplate = false;
    for (uint16_t i = 0; i < oc; ++i) {
        const uint8_t* ent = node->entries + size_t(i) * kMirrorEntryStride;
        std::memcpy(g_mirrorNewEntries + size_t(i) * kMirrorEntryStride, ent, kMirrorEntryStride);
        uint32_t h = 0; std::memcpy(&h, ent, 4);
        if (h == kMirrorItemHairy) { std::memcpy(g_mirrorTemplate, ent, kMirrorEntryStride); haveTemplate = true; }
    }
    if (!haveTemplate) { snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "dup test: Hairy entry not found"); return; }
    for (int k = 0; k < 3; ++k)
        std::memcpy(g_mirrorNewEntries + size_t(oc + k) * kMirrorEntryStride, g_mirrorTemplate, kMirrorEntryStride);
    g_mirrorOrigEntries = node->entries; g_mirrorOrigCount = oc; g_mirrorOrigCap = node->entry_cap;
    g_mirrorNewCount = uint16_t(oc + 3); g_mirrorNewCap = g_mirrorNewCount; g_mirrorNode = node;
    uint8_t* newEntriesPtr = &g_mirrorNewEntries[0];
    bool ok = wmem(reinterpret_cast<uintptr_t>(node) + 0x28, &newEntriesPtr, sizeof newEntriesPtr);
    ok = ok && wmem(reinterpret_cast<uintptr_t>(node) + 0x30, &g_mirrorNewCount, 2);
    ok = ok && wmem(reinterpret_cast<uintptr_t>(node) + 0x32, &g_mirrorNewCap, 2);
    g_mirrorPatched = ok;
    if (ok) {
        snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "DUP TEST active: Body Hair node has %u entries (Shaved, Hairy + 3 copies of the VALID Hairy id 0x83675BCE). Open the mirror and check the row count; use Undo Mirror Patch to go back.", unsigned(g_mirrorNewCount));
        logf("FluffyJSON: %s", g_mirrorStatus);
    } else {
        snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "dup test: write failed; restoring originals");
        wmem(reinterpret_cast<uintptr_t>(node) + 0x28, &g_mirrorOrigEntries, 8);
        wmem(reinterpret_cast<uintptr_t>(node) + 0x30, &g_mirrorOrigCount, 2);
        wmem(reinterpret_cast<uintptr_t>(node) + 0x32, &g_mirrorOrigCap, 2);
        g_mirrorPatched = false;
    }
}
void mirrorApplyDupTest2_dummy() {}
// Diagnostic 2 (safe): append 3 entries that point at three EXISTING catalog items (male earrings from
// Kerosene's generated wardrobe_catalog.inc: 0xB18CFC9A "name 4528", 0xDA40D3D4 "name 4529",
// 0x095F2DE5 "name 4532"). If the Body Hair list shows these rows (with their earring names), the menu
// accepts any valid catalog item id and rejects unknown ones; then the fix is to hijack 3 valid ids.
void mirrorApplyCatalogTest() {
    mirrorRestore();
    g_mirrorCatalogTestActive = false;
    if (!ensure_base() || !g_gameBase) { snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "catalog test: game base not found"); return; }
    MirrorNode* node = mirrorLocate();
    if (!node) { snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "catalog test: Body Hair node not found"); return; }
    const uint16_t oc = node->entry_count;
    if (oc < 2 || oc > kMirrorMaxEntries - 3 || !node->entries || !readable(reinterpret_cast<uintptr_t>(node->entries), size_t(oc) * kMirrorEntryStride)) {
        snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "catalog test: unexpected node (count=%u)", unsigned(oc)); return;
    }
    bool haveTemplate = false;
    for (uint16_t i = 0; i < oc; ++i) {
        const uint8_t* ent = node->entries + size_t(i) * kMirrorEntryStride;
        std::memcpy(g_mirrorNewEntries + size_t(i) * kMirrorEntryStride, ent, kMirrorEntryStride);
        uint32_t h = 0; std::memcpy(&h, ent, 4);
        if (h == kMirrorItemHairy) { std::memcpy(g_mirrorTemplate, ent, kMirrorEntryStride); haveTemplate = true; }
    }
    if (!haveTemplate) { snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "catalog test: Hairy entry not found"); return; }
    const uint32_t testIds[3] = {0xB18CFC9Au, 0xDA40D3D4u, 0x095F2DE5u};
    for (int k = 0; k < 3; ++k) {
        uint8_t* dst = g_mirrorNewEntries + size_t(oc + k) * kMirrorEntryStride;
        std::memcpy(dst, g_mirrorTemplate, kMirrorEntryStride);
        std::memcpy(dst, &testIds[k], 4);
    }
    g_mirrorOrigEntries = node->entries; g_mirrorOrigCount = oc; g_mirrorOrigCap = node->entry_cap;
    g_mirrorNewCount = uint16_t(oc + 3); g_mirrorNewCap = g_mirrorNewCount; g_mirrorNode = node;
    uint8_t* newEntriesPtr = &g_mirrorNewEntries[0];
    bool ok = wmem(reinterpret_cast<uintptr_t>(node) + 0x28, &newEntriesPtr, sizeof newEntriesPtr);
    ok = ok && wmem(reinterpret_cast<uintptr_t>(node) + 0x30, &g_mirrorNewCount, 2);
    ok = ok && wmem(reinterpret_cast<uintptr_t>(node) + 0x32, &g_mirrorNewCap, 2);
    g_mirrorPatched = ok;
    g_mirrorCatalogTestActive = ok;
    if (ok) {
        snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "CATALOG TEST active: Body Hair node has %u entries (Shaved, Hairy + 3 valid catalog earring ids 0xB18CFC9A, 0xDA40D3D4, 0x095F2DE5; visibility/unlock forced). Open the mirror and check the rows; Undo Mirror Patch to restore.", unsigned(g_mirrorNewCount));
        logf("FluffyJSON: %s", g_mirrorStatus);
    } else {
        snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "catalog test: write failed; restoring originals");
        wmem(reinterpret_cast<uintptr_t>(node) + 0x28, &g_mirrorOrigEntries, 8);
        wmem(reinterpret_cast<uintptr_t>(node) + 0x30, &g_mirrorOrigCount, 2);
        wmem(reinterpret_cast<uintptr_t>(node) + 0x32, &g_mirrorOrigCap, 2);
        g_mirrorPatched = false;
    }
}
void onMirrorCatalogTest(void*) { mirrorApplyCatalogTest(); }
void onMirrorDupTest(void*) { mirrorApplyDupTest(); }

// -------------------------------------------------------------------------------------------------
//  v0.6.1: VISE 0.9.5 mirror-menu compatibility fixer (no inline hooks; pure data inspection/fix)
//    1. Inspects Jason's Body Hair node (0x036D361E) after VISE::_ITEM_SET_ADD_TO_NODE appends
//       0x6C1D8597 / 0xA5C2F8E1 / 0x98A95EAE. If d1 != 0xD3B360C4, fixes d1..d5 to match Hairy.
//    2. Inspects AcquireCostMgr (game_base + 0x0ABB9AA8) for 0x83675BCE (Home Free 0x3B79583B),
//       0xB18CFC9A (catalog earring), and our 3 VISE items (which VISE gives 0xC96FEC6B Salon).
//    3. Replaces our 3 VISE items' cost defs in AcquireCostMgr with the Home Free (0x3B79583B)
//       48-byte cost def cloned from 0x83675BCE (same mechanism as Home Makeup).
// -------------------------------------------------------------------------------------------------
constexpr uintptr_t kRvaAcquireCostMgrPtr = 0x0ABB9AA8ULL;
constexpr uint32_t  kCostTypeHomeFree     = 0x3B79583Bu;
constexpr uint32_t  kViseL3               = 0xE8E570B6u;
constexpr uint32_t  kViseL4               = 0x9B95D614u;
constexpr uint32_t  kViseL5               = 0xC1EBA2C7u;

struct ViseCostBackup {
    uintptr_t rec = 0;
    uint64_t  origCosts = 0;
    uint16_t  origCount = 0;
    uint16_t  origCap   = 0;
    bool      active    = false;
};

ViseCostBackup g_viseCostBackups[3];
alignas(16) uint8_t g_viseHomeCostDef[48] = {};
bool g_viseFixDone = false;
uint64_t g_viseFixNextTry = 0;

void viseCostRestore() {
    for (int i = 0; i < 3; ++i) {
        if (!g_viseCostBackups[i].active || !g_viseCostBackups[i].rec) continue;
        if (readable(g_viseCostBackups[i].rec, 40)) {
            wmem(g_viseCostBackups[i].rec + 0x18, &g_viseCostBackups[i].origCosts, 8);
            wmem(g_viseCostBackups[i].rec + 0x20, &g_viseCostBackups[i].origCount, 2);
            wmem(g_viseCostBackups[i].rec + 0x22, &g_viseCostBackups[i].origCap, 2);
        }
        g_viseCostBackups[i].active = false;
    }
    g_viseFixDone = false;
}

uintptr_t findCostRecord(uintptr_t arr, uint16_t count, uint32_t itemHash) {
    if (!arr || count == 0) return 0;
    const uint8_t* base = reinterpret_cast<const uint8_t*>(arr);
    for (uint16_t i = 0; i < count; ++i) {
        uint32_t h = 0;
        std::memcpy(&h, base + size_t(i) * 40, 4);
        if (h == itemHash) return arr + size_t(i) * 40;
    }
    return 0;
}

void dumpCostRec(FILE* f, const char* label, uintptr_t arr, uint16_t count, uint32_t itemHash) {
    const uintptr_t rec = findCostRecord(arr, count, itemHash);
    if (!rec) {
        if (f) std::fprintf(f, "  cost[%s 0x%08X]: NOT FOUND in AcquireCostMgr (count=%u)\n", label, itemHash, unsigned(count));
        return;
    }
    uint64_t costs = 0; uint16_t cnt = 0, cap = 0;
    rd(rec + 0x18, costs); rd(rec + 0x20, cnt); rd(rec + 0x22, cap);
    if (f) {
        std::fprintf(f, "  cost[%s 0x%08X]: rec=0x%llX costs=0x%llX cnt=%u cap=%u\n    rec40: ",
                     label, itemHash, (unsigned long long)rec, (unsigned long long)costs, unsigned(cnt), unsigned(cap));
        const uint8_t* rb = reinterpret_cast<const uint8_t*>(rec);
        for (int k = 0; k < 40; ++k) std::fprintf(f, "%02X%s", rb[k], (k % 4 == 3) ? " " : "");
        std::fprintf(f, "\n");
    }
    if (costs >= 0x10000 && cnt > 0 && cnt <= 16 && readable(static_cast<uintptr_t>(costs), size_t(cnt) * 48)) {
        for (uint16_t k = 0; k < cnt; ++k) {
            const uintptr_t da = static_cast<uintptr_t>(costs) + size_t(k) * 48;
            uint32_t ctype = 0;
            rd(da, ctype);
            if (f) {
                std::fprintf(f, "    def[%u] cost_type=0x%08X%s\n      def48: ", unsigned(k), ctype,
                             ctype == kCostTypeHomeFree ? " (HOME_FREE)" : (ctype == 0xC96FEC6Bu ? " (SALON/STORE)" : ""));
                const uint8_t* db = reinterpret_cast<const uint8_t*>(da);
                for (int j = 0; j < 48; ++j) std::fprintf(f, "%02X%s", db[j], (j % 4 == 3) ? " " : "");
                std::fprintf(f, "\n");
            }
        }
    }
}

// -------------------------------------------------------------------------------------------------
//  v0.7.0: Native Mirror Body Hair Apply & Persistence Closure
//    - Tracks focus & Apply click in Jason's mirror Body Hair menu via INV_GET_GUID (0x03E8A200).
//      (Hovering calls INV_GET_GUID once for the highlighted item; clicking Apply calls it again
//       for the same highlighted item >= 120ms later.)
//    - Overrides INV_GET_GUID return so the active custom tier shows "Applied" and all other 4
//      items (including vanilla Shaved/Hairy) show "Not Applied" with a working Apply button.
//    - On Apply, wears the selected bodyhairfull (or restores vanilla Shaved/Hairy) on the worker
//      fiber and persists Jason's look via the game's own mirror outfit-save natives (Keep In Save).
//    - Re-verifies once right after exiting the mirror in case the mirror script restores its
//      pre-preview look on exit.
// -------------------------------------------------------------------------------------------------
constexpr uintptr_t kRvaInvGetGuid2     = 0x03E8A200ULL;
const uint8_t kExpInvGetGuid2[13] = {
    0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE
};
constexpr uint32_t kInvIdJason       = 0xC0000003u;
constexpr uint32_t kInvIdFlufIpc     = 0x464C5546u; // 'FLUF' IPC read from fluffyjson_bodyhair.luau
constexpr uint32_t kInvIdFlufRestore = 0x464C5552u; // 'FLUR' IPC restore from VISE 1.0.0 save_get
constexpr uint32_t kSlotChestHair    = 0xDA736954u;
constexpr uint32_t kPersCharJason    = 0x072B3FF4u;

struct InvGuidNativeCtx {
    uint64_t* args;
    uint64_t* ret;
    int32_t   arg_count;
};
typedef void (*NativeHandlerFn2)(InvGuidNativeCtx* ctx);
NativeHandlerFn2 g_origInvGuid2 = nullptr;
int g_hookInvGuid2 = 0;

volatile uint32_t g_activeCustomItem = 0;   // 0 = vanilla, else kViseL3 / kViseL4 / kViseL5
volatile uint32_t g_committedTier    = 0;   // last confirmed tier (vanilla or custom)
uint32_t g_lastInvItem = 0;
uint64_t g_lastInvMs = 0;
uint64_t g_burstUntilMs = 0;                // suppresses focus/apply during the 5-item menu-open burst
volatile uint32_t g_focusedItem = 0;
uint64_t g_focusSetMs = 0;
uint64_t g_lastApplyMs = 0;
volatile uint64_t g_inMirrorUntil = 0;
volatile bool g_needExitVerify = false;
volatile bool g_initWornChecked = false;
volatile bool g_initWornInFlight = false;

volatile uint32_t g_pendingCommitItem  = 0;
volatile uint32_t g_pendingRestoreItem = 0;
volatile bool     g_commitInFlight     = false;

bool isCurrentPlayerJason() {
    if (!resolve_vh() || !g_init || !g_push || !g_call) return false;
    g_init(0x6BB683FC651CCE47ULL); // PLAYER::_GET_PLAYER_CHARACTER_HASH
    g_push(0ULL);
    uint64_t* r = g_call();
    return r != nullptr && static_cast<uint32_t>(r[0]) == kPersCharJason;
}

bool isCustomBodyHairItem(uint32_t h) {
    return h == kViseL3 || h == kViseL4 || h == kViseL5;
}

bool isVanillaBodyHairItem(uint32_t h) {
    return h == kMirrorItemShaved || h == kMirrorItemHairy;
}

// Mirror's own outfit-save natives (Kerosene wardrobe.cpp "Keep In Save", PR #159):
// persists the ped's current MetaPed look into Jason's story character outfits so it survives
// mirror exit, reloads, and saves.
void saveJasonLookToOutfit(const uint64_t pedRef[2]) {
    if (!g_init || !g_push || !g_call) return;
    // 1. name = 0x191BF9A5317725A0(JASON, false)
    g_init(0x191BF9A5317725A0ULL);
    g_push(kPersCharJason);
    g_push(0);
    uint64_t* rName = g_call();
    const uint32_t outfitName = rName ? static_cast<uint32_t>(rName[0]) : 0;

    // 2. look1 = _REQUEST_OUTFIT_COLLECTION() -> copy ped -> write 0x3DB5F65A -> release
    g_init(0xF3C87E2F9F2FF6B1ULL);
    uint64_t* rLook1 = g_call();
    const uint32_t look1 = rLook1 ? static_cast<uint32_t>(rLook1[0]) : 0;
    if (look1 && (look1 & 0xFFFFu) != 0xFFFFu) {
        g_init(0xC4A66B60B1AB2291ULL);
        g_push(pedRef[0]); g_push(pedRef[1]); g_push(look1);
        uint64_t* rFill1 = g_call();
        if (rFill1 && (rFill1[0] & 0xFFu)) {
            g_init(0xFE3B247C095DE5E5ULL);
            g_push(kPersCharJason); g_push(look1); g_push(0x3DB5F65Au);
            g_call();
        }
        g_init(0x8D7FC24751107432ULL);
        g_push(look1);
        g_call();
    }

    // 3. look2 = _REQUEST_OUTFIT_COLLECTION() -> copy base outfit -> write outfitName -> release
    if (outfitName) {
        g_init(0xF3C87E2F9F2FF6B1ULL);
        uint64_t* rLook2 = g_call();
        const uint32_t look2 = rLook2 ? static_cast<uint32_t>(rLook2[0]) : 0;
        if (look2 && (look2 & 0xFFFFu) != 0xFFFFu) {
            g_init(0x01905CE10F8F2159ULL);
            g_push(pedRef[0]); g_push(pedRef[1]); g_push(look2);
            uint64_t* rFill2 = g_call();
            if (rFill2 && (rFill2[0] & 0xFFu)) {
                g_init(0xFE3B247C095DE5E5ULL);
                g_push(kPersCharJason); g_push(look2); g_push(outfitName);
                g_call();
            }
            g_init(0x8D7FC24751107432ULL);
            g_push(look2);
            g_call();
        }
    }
    logf("FluffyJSON: saved Jason look to outfit (name=0x%08X)", outfitName);
}

struct TierRecipe {
    uint32_t body;
    uint32_t armpit;
    uint32_t leg;
    uint32_t genital;
};

// Vanilla Jason pieces for restoring Tier 1/2 cleanly.
constexpr uint32_t kVanillaLegHair     = 0xC8C73DA0u;
constexpr uint32_t kVanillaGenitalHair = 0x76978833u;

// Tier recipes (all verified male=known in BuildItemKey):
//   L3/L4: straight_regular for body / armpit / leg; genitalhairfull 000 curly_thick (0x04B7A85F,
//          since genitals has no straight_regular and 002 curly_regular 0x279CEE29 is not-known).
//   L5:    straight_thick for body / armpit / leg; genitalhairfull 000 curly_thick (0x04B7A85F).
bool getTierRecipe(uint32_t bodyItem, TierRecipe& out) {
    if (bodyItem == kViseL3) {
        out = {kViseL3, 0xEB22493Eu /* Armpit 000 straight-regular */, 0xCC7B7F6Du /* Leg 002 straight-regular */, 0x04B7A85Fu /* Genital 000 curly-thick */};
        return true;
    }
    if (bodyItem == kViseL4) {
        out = {kViseL4, 0xEB22493Eu /* Armpit 000 straight-regular */, 0xCC7B7F6Du /* Leg 002 straight-regular */, 0x04B7A85Fu /* Genital 000 curly-thick */};
        return true;
    }
    if (bodyItem == kViseL5) {
        out = {kViseL5, 0xAD12CD18u /* Armpit 002 straight-thick */,   0x5C801F78u /* Leg 001 straight-thick */,   0x04B7A85Fu /* Genital 000 curly-thick */};
        return true;
    }
    return false;
}

bool wearIfNotWearing(const uint64_t ref[2], uint32_t item, bool alreadyWearing) {
    if (!item || alreadyWearing) return true;
    uint8_t key[12] = {};
    if (!prepare_item_key(item, key, nullptr, nullptr, nullptr)) {
        logf("FluffyJSON: prepare_item_key failed for 0x%08X", item);
        return false;
    }
    return wear_key_now(ref, key);
}

// Apply visual MetaPed pieces for any of the 5 tiers (vanilla 1/2 or custom 3/4/5).
// Does NOT save to outfit unless saveOutfit == true.
void applyTierAppearance(const uint64_t ref[2], uint32_t target, bool saveOutfit) {
    TierRecipe recipe{};
    if (getTierRecipe(target, recipe)) {
        bool hasBody = false, hasArmpit = false, hasLeg = false, hasGenital = false;
        uint64_t ped = 0, meta = 0;
        if (ped_to_meta(ref, ped, meta)) {
            WornRec worn[kMaxWorn];
            const int n = read_worn_records(meta, worn, kMaxWorn);
            if (n > 0) {
                for (int i = 0; i < n; ++i) {
                    const uint32_t it = worn[i].item;
                    const uint32_t cat = worn[i].cat;
                    if (it == recipe.body)    hasBody = true;
                    if (it == recipe.armpit)  hasArmpit = true;
                    if (it == recipe.leg)     hasLeg = true;
                    if (it == recipe.genital) hasGenital = true;

                    // Strip Shaved / non-Hairy chest piece so vanilla Tier 2 (Hairy Chest) always layers cleanly.
                    if (cat == kCatChest && it != kMirrorItemHairy && it != 0xB2024167u) native_remove_item(ref, it);
                    if (cat == kCatBody && it != recipe.body)       native_remove_item(ref, it);
                    if (cat == kCatArmpit && it != recipe.armpit)   native_remove_item(ref, it);
                    if (cat == kCatLeg && it != recipe.leg)         native_remove_item(ref, it);
                    if (cat == kCatGenital && it != recipe.genital) native_remove_item(ref, it);
                }
            }
        }
        // Always explicitly wear vanilla Tier 2 (Hairy Chest 0x83675BCE) underneath Tier 3/4/5
        // so it layers with full-body hair even after inventory unequip/remove of vanilla Hairy.
        wearIfNotWearing(ref, kMirrorItemHairy, false);
        if (g_wait) g_wait(50);
        wearIfNotWearing(ref, recipe.body, hasBody);
        wearIfNotWearing(ref, recipe.armpit, hasArmpit);
        wearIfNotWearing(ref, recipe.leg, hasLeg);
        wearIfNotWearing(ref, recipe.genital, hasGenital);
        if (saveOutfit) {
            if (g_wait) g_wait(60);
            saveJasonLookToOutfit(ref);
            logf("FluffyJSON: committed custom tier (Hairy base + body=0x%08X armpit=0x%08X leg=0x%08X genital=0x%08X)",
                 recipe.body, recipe.armpit, recipe.leg, recipe.genital);
        }
    } else if (isVanillaBodyHairItem(target)) {
        // Strip custom body/armpit/leg/genital and any conflicting chest piece, then restore vanilla.
        bool hasVanillaLeg = false, hasVanillaGenital = false, hasTargetChest = false;
        uint64_t ped = 0, meta = 0;
        if (ped_to_meta(ref, ped, meta)) {
            WornRec worn[kMaxWorn];
            const int n = read_worn_records(meta, worn, kMaxWorn);
            if (n > 0) {
                for (int i = 0; i < n; ++i) {
                    const uint32_t it = worn[i].item;
                    const uint32_t cat = worn[i].cat;
                    if (it == kVanillaLegHair)     hasVanillaLeg = true;
                    if (it == kVanillaGenitalHair) hasVanillaGenital = true;
                    if (target == kMirrorItemHairy && (it == kMirrorItemHairy || it == 0xB2024167u)) hasTargetChest = true;
                    if (target == kMirrorItemShaved && it == kMirrorItemShaved) hasTargetChest = true;

                    if (cat == kCatBody || cat == kCatArmpit) native_remove_item(ref, it);
                    if (cat == kCatLeg && it != kVanillaLegHair) native_remove_item(ref, it);
                    if (cat == kCatGenital && it != kVanillaGenitalHair) native_remove_item(ref, it);
                    if (cat == kCatChest && !hasTargetChest) native_remove_item(ref, it);
                }
            }
        }
        wearIfNotWearing(ref, kVanillaLegHair, hasVanillaLeg);
        wearIfNotWearing(ref, kVanillaGenitalHair, hasVanillaGenital);
        wearIfNotWearing(ref, target, hasTargetChest);
        if (saveOutfit) {
            if (g_wait) g_wait(60);
            saveJasonLookToOutfit(ref);
            logf("FluffyJSON: committed vanilla tier 0x%08X (+ vanilla leg/genital)", target);
        }
    }
}

bool isTierFullyWorn(const uint64_t ref[2], uint32_t target) {
    TierRecipe recipe{};
    if (!getTierRecipe(target, recipe)) return true;
    uint64_t ped = 0, meta = 0;
    if (!ped_to_meta(ref, ped, meta)) return false;
    WornRec worn[kMaxWorn];
    const int n = read_worn_records(meta, worn, kMaxWorn);
    if (n <= 0) return false;
    bool hasHairy = false, hasBody = false, hasArmpit = false;
    for (int i = 0; i < n; ++i) {
        const uint32_t it = worn[i].item;
        if (it == kMirrorItemHairy || it == 0xB2024167u) hasHairy = true;
        if (it == recipe.body)   hasBody = true;
        if (it == recipe.armpit) hasArmpit = true;
    }
    return hasHairy && hasBody && hasArmpit;
}

void jobCommitMirrorTier(void*) {
    resolve_vh();
    ensure_base();
    while (true) {
        const uint32_t target = g_pendingCommitItem;
        if (target == 0) break;
        g_pendingCommitItem = 0;
        uint64_t ref[2] = {0, 0};
        if (!get_player_ped(ref)) break;
        applyTierAppearance(ref, target, true);

        // When equipping a custom tier, fluffyjson_bodyhair.luau runs VISE::_WARDROBE_GRANT +
        // INVENTORY::_INVENTORY_EQUIP_ITEM_WITH_GUID so the mirror renders the native solid-circle
        // "Applied" badge. That async inventory transaction can rebuild the ped from the Shaved
        // template ~150-500 ms later; poll briefly and re-apply our layered pieces if stripped.
        if (isCustomBodyHairItem(target) && g_wait) {
            for (int pass = 0; pass < 4; ++pass) {
                g_wait(250);
                if (g_pendingCommitItem != 0 || g_activeCustomItem != target) break;
                if (!get_player_ped(ref)) break;
                if (!isTierFullyWorn(ref, target)) {
                    logf("FluffyJSON: async equip stripped custom/base tier; re-applying 0x%08X + Hairy base", target);
                    applyTierAppearance(ref, target, true);
                }
            }
        }
    }
    g_commitInFlight = false;
}

void jobCheckInitialCustomWorn(void*) {
    resolve_vh();
    ensure_base();
    uint64_t ref[2] = {0, 0};
    if (!get_player_ped(ref)) { g_initWornInFlight = false; return; }
    uint64_t ped = 0, meta = 0;
    if (!ped_to_meta(ref, ped, meta)) { g_initWornInFlight = false; return; }
    WornRec worn[kMaxWorn];
    const int n = read_worn_records(meta, worn, kMaxWorn);
    if (n <= 0) { g_initWornInFlight = false; return; }
    g_initWornChecked = true;
    g_initWornInFlight = false;
    bool hasHairy = false;
    for (int i = 0; i < n; ++i) {
        if (isCustomBodyHairItem(worn[i].item)) {
            g_activeCustomItem = worn[i].item;
            g_committedTier = worn[i].item;
            logf("FluffyJSON: detected already-worn custom bodyhair 0x%08X on startup", worn[i].item);
            return;
        }
        if (worn[i].item == kMirrorItemHairy || worn[i].item == 0xB2024167u) hasHairy = true;
    }
    g_committedTier = hasHairy ? kMirrorItemHairy : kMirrorItemShaved;
}

void jobRestoreSavedTier(void*) {
    resolve_vh();
    ensure_base();
    const uint32_t target = g_pendingRestoreItem;
    if (!isCustomBodyHairItem(target)) {
        g_pendingRestoreItem = 0;
        return;
    }
    if (!isCurrentPlayerJason()) {
        // Save loaded as Lucia (or character not ready yet); keep pending until Jason is active.
        return;
    }
    uint64_t ref[2] = {0, 0};
    if (!get_player_ped(ref)) return;
    uint64_t ped = 0, meta = 0;
    if (!ped_to_meta(ref, ped, meta)) return;
    WornRec worn[kMaxWorn];
    if (read_worn_records(meta, worn, kMaxWorn) <= 0) return;

    g_pendingRestoreItem = 0;
    if (!isTierFullyWorn(ref, target)) {
        logf("FluffyJSON: restoring saved custom tier 0x%08X + Hairy base", target);
        applyTierAppearance(ref, target, false);
    }
    // Verify briefly after spawn/load in case post-load wardrobe init or VISE inventory equip
    // rebuilds Jason's MetaPed components a moment later.
    if (g_wait) {
        for (int pass = 0; pass < 4; ++pass) {
            g_wait(400);
            if (g_pendingCommitItem != 0 || g_pendingRestoreItem != 0 || g_activeCustomItem != target) break;
            if (!isCurrentPlayerJason() || !get_player_ped(ref)) break;
            if (!isTierFullyWorn(ref, target)) {
                logf("FluffyJSON: post-load re-applying saved custom tier 0x%08X + Hairy base", target);
                applyTierAppearance(ref, target, false);
            }
        }
    }
}

void jobVerifyAfterMirror(void*) {
    if (g_wait) g_wait(350);
    const uint32_t want = g_activeCustomItem;
    if (!isCustomBodyHairItem(want)) return;
    resolve_vh();
    ensure_base();
    uint64_t ref[2] = {0, 0};
    if (!get_player_ped(ref)) return;
    uint64_t ped = 0, meta = 0;
    if (!ped_to_meta(ref, ped, meta)) return;
    WornRec worn[kMaxWorn];
    const int n = read_worn_records(meta, worn, kMaxWorn);
    bool hasTarget = false, hasHairy = false;
    if (n > 0) {
        for (int i = 0; i < n; ++i) {
            if (worn[i].item == want) hasTarget = true;
            if (worn[i].item == kMirrorItemHairy || worn[i].item == 0xB2024167u) hasHairy = true;
        }
    }
    if (!hasTarget || !hasHairy) {
        logf("FluffyJSON: mirror exit reverted custom/base tier; re-applying 0x%08X + Hairy base", want);
        applyTierAppearance(ref, want, true);
    }
}

void triggerMirrorApply(uint32_t itemHash, uint64_t now, const char* source) {
    if (now - g_lastApplyMs < 250ULL) return;
    if (isCustomBodyHairItem(itemHash) && itemHash != g_activeCustomItem) {
        g_activeCustomItem = itemHash;
        g_committedTier = itemHash;
        g_lastApplyMs = now;
        g_pendingCommitItem = itemHash;
        g_needExitVerify = true;
        logf("FluffyJSON: mirror Apply (%s) -> custom 0x%08X", source, itemHash);
    } else if (isVanillaBodyHairItem(itemHash) && g_activeCustomItem != 0) {
        // Only intervene on vanilla items when transitioning AWAY from a custom tier!
        // Vanilla 1 <-> 2 is left 100% untouched for the game's native handler.
        g_activeCustomItem = 0;
        g_committedTier = itemHash;
        g_lastApplyMs = now;
        g_pendingCommitItem = itemHash;
        g_needExitVerify = false;
        logf("FluffyJSON: mirror Apply (%s) -> vanilla 0x%08X (clearing custom)", source, itemHash);
    }
}

void detourInvGuid2(InvGuidNativeCtx* ctx) {
    uint32_t invId = 0, itemHash = 0, slotHash = 0;
    if (ctx && ctx->args && ctx->arg_count >= 4) {
        invId = static_cast<uint32_t>(ctx->args[0]);
        itemHash = static_cast<uint32_t>(ctx->args[2]);
        slotHash = static_cast<uint32_t>(ctx->args[3]);
    }

    // Lightweight IPC from fluffyjson_bodyhair.luau:
    // - 'FLUF': returns the committed custom tier hash (0 if vanilla).
    // - 'FLUR': restores the saved tier from VISE 1.0.0 story save blob (vise.gameui.save_get).
    if (invId == kInvIdFlufIpc) {
        if (ctx && ctx->ret) *ctx->ret = static_cast<uint64_t>(g_activeCustomItem);
        return;
    }
    if (invId == kInvIdFlufRestore) {
        if (isCustomBodyHairItem(itemHash)) {
            g_activeCustomItem = itemHash;
            g_committedTier = itemHash;
            g_pendingRestoreItem = itemHash;
            g_initWornChecked = true;
            logf("FluffyJSON: received saved custom tier 0x%08X from VISE save blob", itemHash);
        } else {
            g_activeCustomItem = 0;
            g_pendingRestoreItem = 0;
            g_initWornChecked = true;
        }
        if (ctx && ctx->ret) *ctx->ret = 1ULL;
        return;
    }

    if (g_origInvGuid2) g_origInvGuid2(ctx);

    const bool isBodyHair = (invId == kInvIdJason && slotHash == kSlotChestHair &&
                             (isVanillaBodyHairItem(itemHash) || isCustomBodyHairItem(itemHash)));
    if (!isBodyHair) return;

    const uint64_t now = GetTickCount64();
    g_inMirrorUntil = now + 2500ULL;

    // Detect the 5-item menu-open burst scan: whenever two distinct items are queried < 35 ms
    // apart, suppress focus/Apply for 80 ms so duplicate per-item calls inside the burst never
    // leak into g_focusedItem or false-trigger Apply.
    if (itemHash != g_lastInvItem && (now - g_lastInvMs) < 35ULL) {
        g_burstUntilMs = now + 80ULL;
        g_focusedItem = 0;
    }

    if (now >= g_burstUntilMs) {
        if (itemHash != g_focusedItem) {
            g_focusedItem = itemHash;
            g_focusSetMs = now;
        } else if ((now - g_focusSetMs) >= 150ULL && (now - g_lastInvMs) >= 80ULL) {
            // Same focused item queried again after a real pause (>= 80 ms since last call) ->
            // genuine Apply press! (Back-to-back 0 ms duplicate calls are ignored.)
            triggerMirrorApply(itemHash, now, "mirror");
        }
    }
    g_lastInvItem = itemHash;
    g_lastInvMs = now;

    // Hide inactive body-hair items so ONLY the single currently active tier is checked in the
    // mirror menu (and the other 4 always show "Not Applied" + Apply button):
    // - Custom tier active: hide Shaved, Hairy, and the other 2 custom tiers.
    // - Vanilla tier active: hide all 3 custom tiers (leave Shaved/Hairy 100% native).
    const bool hideItem = (g_activeCustomItem != 0)
        ? (itemHash != g_activeCustomItem)
        : isCustomBodyHairItem(itemHash);
    if (hideItem && ctx && ctx->ret) {
        *ctx->ret = 0ULL;
    }
}

void installExecTxTrace() {
    if (g_hookInvGuid2 || !ensure_base() || !g_gameBase) return;
    HMODULE vh = GetModuleHandleW(L"ViceHook.dll");
    if (!vh) return;
    VhHookInstallFn install = reinterpret_cast<VhHookInstallFn>(reinterpret_cast<void*>(GetProcAddress(vh, "hookInstall")));
    if (!install) return;
    g_hookInvGuid2 = install(reinterpret_cast<HMODULE>(g_gameBase),
                             reinterpret_cast<void*>(g_gameBase + kRvaInvGetGuid2),
                             reinterpret_cast<void*>(&detourInvGuid2),
                             reinterpret_cast<void**>(&g_origInvGuid2),
                             kExpInvGetGuid2, 13);
    logf("FluffyJSON: INV_GET_GUID mirror apply hook id=%d", g_hookInvGuid2);
}

void removeExecTxTrace() {
    if (!g_hookInvGuid2) return;
    HMODULE vh = GetModuleHandleW(L"ViceHook.dll");
    if (vh) {
        VhHookRemoveFn remove = reinterpret_cast<VhHookRemoveFn>(reinterpret_cast<void*>(GetProcAddress(vh, "hookRemove")));
        if (remove) remove(g_hookInvGuid2);
    }
    g_hookInvGuid2 = 0;
    g_origInvGuid2 = nullptr;
}

void viseMirrorFixAndDump(bool silentIfWaiting) {
    if (!ensure_base() || !g_gameBase) return;
    MirrorNode* node = mirrorLocate();
    if (!node || !node->entries || node->entry_count < 2) {
        if (!silentIfWaiting) snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "VISE fix: Body Hair node not ready");
        return;
    }
    const uint16_t oc = node->entry_count;
    if (oc > 64 || !readable(reinterpret_cast<uintptr_t>(node->entries), size_t(oc) * 24)) return;

    const uint32_t viseIds[3] = {kViseL3, kViseL4, kViseL5};
    bool hasAnyVise = false;
    uint8_t hairyTail[20] = {};
    bool haveHairyTail = false;
    for (uint16_t i = 0; i < oc; ++i) {
        uint32_t h = 0;
        std::memcpy(&h, node->entries + size_t(i) * 24, 4);
        if (h == kMirrorItemHairy) { std::memcpy(hairyTail, node->entries + size_t(i) * 24 + 4, 20); haveHairyTail = true; }
        if (h == kViseL3 || h == kViseL4 || h == kViseL5) hasAnyVise = true;
    }
    if (!hasAnyVise) {
        if (!silentIfWaiting) snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "VISE fix: waiting for VISE items in node 0x036D361E (count=%u)", unsigned(oc));
        return;
    }

    FILE* f = nullptr;
    if (g_dir[0]) {
        char path[600];
        data_path("vise_mirror_diag.txt", path, sizeof path);
        f = std::fopen(path, "wb");
    }
    if (f) std::fprintf(f, "# FluffyJSON v%s VISE mirror entry + AcquireCost diagnostic (base 0x%llX)\n", PROBE_VERSION, (unsigned long long)g_gameBase);
    if (f) std::fprintf(f, "# Body Hair node 0x%08X entries=0x%llX count=%u cap=%u\n",
                        node->hash, (unsigned long long)reinterpret_cast<uintptr_t>(node->entries), unsigned(oc), unsigned(node->entry_cap));

    int fixedEntries = 0;
    for (uint16_t i = 0; i < oc; ++i) {
        uint8_t* e = node->entries + size_t(i) * 24;
        uint32_t d0 = 0, d1 = 0, d2 = 0;
        std::memcpy(&d0, e, 4); std::memcpy(&d1, e + 4, 4); std::memcpy(&d2, e + 8, 4);
        if (f) {
            std::fprintf(f, "  entry[%u] ", unsigned(i));
            for (int k = 0; k < 24; ++k) std::fprintf(f, "%02X%s", e[k], (k == 3 || k == 7 || k == 11 || k == 15 || k == 19) ? " " : "");
            std::fprintf(f, "  d0=0x%08X d1=0x%08X d2=0x%08X\n", d0, d1, d2);
        }
        if (haveHairyTail && (d0 == kViseL3 || d0 == kViseL4 || d0 == kViseL5)) {
            if (std::memcmp(e + 4, hairyTail, 20) != 0) {
                wmem(reinterpret_cast<uintptr_t>(e) + 4, hairyTail, 20);
                ++fixedEntries;
                if (f) std::fprintf(f, "    -> FIXED entry[%u] tail bytes to match Hairy Chest (d1=0xD3B360C4)\n", unsigned(i));
            }
        }
    }

    int fixedCosts = 0;
    uintptr_t costMgr = 0, costArr = 0;
    uint16_t costCount = 0;
    if (rd(g_gameBase + kRvaAcquireCostMgrPtr, costMgr) && costMgr >= 0x10000 &&
        rd(costMgr + 0x30, costArr) && costArr >= 0x10000 &&
        rd(costMgr + 0x38, costCount) && costCount > 0 && costCount <= 32768 &&
        readable(costArr, size_t(costCount) * 40)) {
        if (f) std::fprintf(f, "\n# AcquireCostMgr=0x%llX arr=0x%llX count=%u\n",
                            (unsigned long long)costMgr, (unsigned long long)costArr, unsigned(costCount));
        dumpCostRec(f, "VanillaShaved", costArr, costCount, kMirrorItemShaved);
        dumpCostRec(f, "VanillaHairy",  costArr, costCount, kMirrorItemHairy);
        dumpCostRec(f, "EarringB18C",   costArr, costCount, 0xB18CFC9Au);
        dumpCostRec(f, "ViseL3",        costArr, costCount, kViseL3);
        dumpCostRec(f, "ViseL4",        costArr, costCount, kViseL4);
        dumpCostRec(f, "ViseL5",        costArr, costCount, kViseL5);

        // Extract Home Free (0x3B79583B) 48-byte cost_def AND rec+0x08 vtable from Vanilla Hairy Chest.
        bool haveHomeDef = false;
        uint64_t hairyVtable = 0;
        const uintptr_t hairyRec = findCostRecord(costArr, costCount, kMirrorItemHairy);
        if (hairyRec) {
            rd(hairyRec + 0x08, hairyVtable);
            uint64_t hCosts = 0; uint16_t hCnt = 0;
            if (rd(hairyRec + 0x18, hCosts) && rd(hairyRec + 0x20, hCnt) && hCosts >= 0x10000 && hCnt > 0 && hCnt <= 16) {
                for (uint16_t k = 0; k < hCnt; ++k) {
                    uint32_t ct = 0;
                    const uintptr_t defAddr = static_cast<uintptr_t>(hCosts) + size_t(k) * 48;
                    if (rd(defAddr, ct) && ct == kCostTypeHomeFree && rmem(defAddr, g_viseHomeCostDef, 48)) {
                        haveHomeDef = true;
                        break;
                    }
                }
            }
        }

        if (haveHomeDef) {
            for (int i = 0; i < 3; ++i) {
                const uintptr_t rec = findCostRecord(costArr, costCount, viseIds[i]);
                if (!rec) continue;

                // Fix missing rec+0x08 (vtable) and rec+0x10 (item hash) left zero by VISE::_STORE_ITEM_ADD.
                uint64_t curVt = 0;
                uint32_t curItem = 0;
                if (hairyVtable && rd(rec + 0x08, curVt) && curVt == 0) {
                    wmem(rec + 0x08, &hairyVtable, 8);
                    if (f) std::fprintf(f, "    -> FIXED rec+0x08 vtable=0x%llX for 0x%08X\n", (unsigned long long)hairyVtable, viseIds[i]);
                }
                if (rd(rec + 0x10, curItem) && curItem == 0) {
                    wmem(rec + 0x10, &viseIds[i], 4);
                    if (f) std::fprintf(f, "    -> FIXED rec+0x10 itemHash=0x%08X\n", viseIds[i]);
                }

                uint64_t origCosts = 0; uint16_t origCnt = 0, origCap = 0;
                if (!rd(rec + 0x18, origCosts) || !rd(rec + 0x20, origCnt) || !rd(rec + 0x22, origCap)) continue;
                bool alreadyHome = false;
                if (origCosts >= 0x10000 && origCnt > 0 && origCnt <= 16) {
                    for (uint16_t k = 0; k < origCnt; ++k) {
                        uint32_t ct = 0;
                        if (rd(static_cast<uintptr_t>(origCosts) + size_t(k) * 48, ct) && ct == kCostTypeHomeFree) alreadyHome = true;
                    }
                }
                if (!alreadyHome) {
                    if (!g_viseCostBackups[i].active) {
                        g_viseCostBackups[i].rec = rec;
                        g_viseCostBackups[i].origCosts = origCosts;
                        g_viseCostBackups[i].origCount = origCnt;
                        g_viseCostBackups[i].origCap = origCap;
                        g_viseCostBackups[i].active = true;
                    }
                    uint64_t newPtr = reinterpret_cast<uint64_t>(&g_viseHomeCostDef[0]);
                    uint16_t one = 1;
                    wmem(rec + 0x18, &newPtr, 8);
                    wmem(rec + 0x20, &one, 2);
                    wmem(rec + 0x22, &one, 2);
                    ++fixedCosts;
                    if (f) std::fprintf(f, "    -> PATCHED AcquireCost for 0x%08X to HOME_FREE (0x3B79583B)\n", viseIds[i]);
                }
            }
        } else if (f) {
            std::fprintf(f, "  WARNING: HOME_FREE (0x3B79583B) cost_def not found on Vanilla Hairy Chest\n");
        }
    } else if (f) {
        std::fprintf(f, "\n# AcquireCostMgr not readable (base+0x%llX)\n", (unsigned long long)kRvaAcquireCostMgrPtr);
    }

    if (f) std::fclose(f);
    g_viseFixDone = true;
    snprintf(g_mirrorStatus, sizeof g_mirrorStatus,
             "VISE diag+fix done: node=%u entries (fixedD1=%d), HomeFree costs patched=%d -> vise_mirror_diag.txt",
             unsigned(oc), fixedEntries, fixedCosts);
    logf("FluffyJSON: %s", g_mirrorStatus);
}

void standaloneScriptMain() {
    resolve_vh();
    ensure_base();
    if (!g_wait) return;

    installExecTxTrace();
    logf("FluffyJSON %s standalone ViceHook script active (Kerosene optional; debug UI attaches when Kerosene loads)", PROBE_VERSION);

    bool wasJason = false;
    while (true) {
        const uint64_t now = GetTickCount64();

        if (!g_commitInFlight && g_pendingCommitItem != 0) {
            g_commitInFlight = true;
            jobCommitMirrorTier(nullptr);
        }

        if (!g_commitInFlight && g_pendingRestoreItem != 0) {
            jobRestoreSavedTier(nullptr);
        }

        if (g_needExitVerify && !g_commitInFlight && g_activeCustomItem != 0 &&
            g_inMirrorUntil != 0 && now > g_inMirrorUntil) {
            g_needExitVerify = false;
            jobVerifyAfterMirror(nullptr);
        }

        if (now >= g_viseFixNextTry) {
            g_viseFixNextTry = now + 1000;
            const bool isJasonNow = isCurrentPlayerJason();
            if (isJasonNow && !wasJason && g_activeCustomItem != 0 && !g_commitInFlight) {
                g_pendingRestoreItem = g_activeCustomItem;
            }
            wasJason = isJasonNow;

            if (!g_initWornChecked && !g_initWornInFlight && isJasonNow) {
                g_initWornInFlight = true;
                jobCheckInitialCustomWorn(nullptr);
            }
            if (!g_viseFixDone) {
                viseMirrorFixAndDump(true);
            }
        }

        g_wait(16);
    }
}

void onViceHookUnload() {
    removeExecTxTrace();
    mirrorTraceRemove();
    mirrorRestore();
    viseCostRestore();
}

void KEROSENE_CALL onViseFixTick(void*, double) {
    const uint64_t now = GetTickCount64();

    // Dispatch committed Apply job (applies pieces + saves outfit).
    if (!g_commitInFlight && g_pendingCommitItem != 0 && g_api) {
        g_commitInFlight = true;
        if (g_api->post_job(C(), "fluffyjson: mirror commit tier", jobCommitMirrorTier, nullptr) != KEROSENE_OK) {
            g_commitInFlight = false;
        }
    }

    // After mirror activity stops, verify once that custom tier wasn't reverted on mirror exit.
    if (g_needExitVerify && !g_commitInFlight && g_activeCustomItem != 0 &&
        g_inMirrorUntil != 0 && now > g_inMirrorUntil && g_api) {
        g_needExitVerify = false;
        g_api->post_job(C(), "fluffyjson: verify after mirror", jobVerifyAfterMirror, nullptr);
    }

    if (now < g_viseFixNextTry) return;
    g_viseFixNextTry = now + 1000;

    if (!g_initWornChecked && !g_initWornInFlight && g_api) {
        g_initWornInFlight = true;
        g_api->post_job(C(), "fluffyjson: check startup worn", jobCheckInitialCustomWorn, nullptr);
    }
    if (!g_viseFixDone) {
        viseMirrorFixAndDump(true);
    }
}

void onViseFixNow(void*) {
    g_viseFixDone = false;
    viseMirrorFixAndDump(false);
}

void KEROSENE_CALL onMirrorTick(void*, double) {
    const uint64_t now = GetTickCount64();
    if (now < g_mirrorNextTry) return;
    g_mirrorNextTry = now + 1000;
    mirrorApply();
}
void txtMirror(void*, char* out, uint32_t cap) { snprintf(out, cap, "%s", g_mirrorStatus); }
void onMirrorApply(void*) { mirrorApply(); }
void onMirrorUndo(void*) { mirrorRestore(); snprintf(g_mirrorStatus, sizeof g_mirrorStatus, "mirror Body Hair node restored to the original 2 entries"); }

// Capture item records for the "hijack 3 valid catalog ids" plan (diagnostic, worker fiber).
// Temporarily wears each of our 3 bodyhairfull items and 3 shell catalog items, reads the worn
// component's record pointer (entry+8) and copies 184 bytes, then removes the piece again.
// Writes hijack_records.txt (hex) into the addon data dir. NOTE: temporarily changes Jason's hair.
void dumpRecordHex(FILE* f, const char* tag, uint32_t item, uint64_t rec, uint64_t def) {
    if (!f) return;
    std::fprintf(f, "[%s] item=0x%08X record=0x%llX definition=0x%llX\n", tag, item, (unsigned long long)rec, (unsigned long long)def);
    if (!rec || !readable(reinterpret_cast<uintptr_t>(rec), 184)) { std::fprintf(f, "  record unreadable\n"); return; }
    const uint8_t* b = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(rec));
    for (int off = 0; off < 184; off += 16) {
        std::fprintf(f, "  +%03X ", off);
        for (int k = 0; k < 16 && off + k < 184; ++k) std::fprintf(f, "%02X%s", b[off + k], (k == 7 || k == 15) ? " " : "");
        std::fprintf(f, "\n");
    }
}

void jobCaptureHijackRecords(void*) {
    ensure_base();
    resolve_vh();
    char path[600];
    data_path("hijack_records.txt", path, sizeof path);
    FILE* f = std::fopen(path, "wb");
    if (!f) { snprintf(g_lastStatus, sizeof g_lastStatus, "capture records: cannot open hijack_records.txt"); return; }
    std::fprintf(f, "# FluffyJSON hijack record capture v%s base 0x%llX\n", PROBE_VERSION, (unsigned long long)g_gameBase);
    uint64_t ref[2] = {0, 0};
    if (!get_player_ped(ref)) { std::fprintf(f, "# PLAYER_PED_ID failed\n"); std::fclose(f); snprintf(g_lastStatus, sizeof g_lastStatus, "capture records: PLAYER_PED_ID failed"); return; }
    int captured = 0;
    auto captureOne = [&](uint32_t item, const char* tag) -> bool {
        uint8_t key[12];
        int res = -1, req = -1; unsigned waited = 0;
        if (!prepare_item_key(item, key, &res, &waited, &req)) {
            std::fprintf(f, "[%s] item=0x%08X: NOT READY (BuildItemKey/resident failed: res=%d req=%d waited=%u)\n", tag, item, res, req, waited);
            return false;
        }
        uint64_t ped = 0, meta = 0;
        if (!ped_to_meta(ref, ped, meta)) { std::fprintf(f, "[%s] item=0x%08X: MetaPed unreadable\n", tag, item); return false; }
        WornRec worn[kMaxWorn];
        int n = read_worn_records(meta, worn, kMaxWorn);
        if (n > 0) for (int i = 0; i < n; ++i)
            if (worn[i].cat == kCatBody && worn[i].item != item) { native_remove_item(ref, worn[i].item); }
        if (g_wait) g_wait(200);
        wear_key_now(ref, key);
        if (g_wait) g_wait(450);
        if (!ped_to_meta(ref, ped, meta)) { std::fprintf(f, "[%s] item=0x%08X: MetaPed unreadable after wear\n", tag, item); return false; }
        n = read_worn_records(meta, worn, kMaxWorn);
        bool found = false;
        if (n > 0) for (int i = 0; i < n; ++i) if (worn[i].item == item) {
            dumpRecordHex(f, tag, item, worn[i].rec, worn[i].def);
            found = true; break;
        }
        if (!found) std::fprintf(f, "[%s] item=0x%08X: worn after wear but not found in component list\n", tag, item);
        else ++captured;
        native_remove_item(ref, item);
        if (g_wait) g_wait(250);
        return found;
    };
    const uint32_t targets[3] = {0xE8E570B6u, 0x9B95D614u, 0xC1EBA2C7u};
    const char* targetTags[3] = {"L3_bodyhairfull_007", "L4_bodyhairfull_001", "L5_bodyhairfull_004"};
    for (int i = 0; i < 3; ++i) captureOne(targets[i], targetTags[i]);
    const uint32_t shells[3] = {0xB18CFC9Au, 0xDA40D3D4u, 0x095F2DE5u};
    const char* shellTags[3] = {"shell_earring_B18CFC9A", "shell_earring_DA40D3D4", "shell_earring_095F2DE5"};
    for (int i = 0; i < 3; ++i) captureOne(shells[i], shellTags[i]);
    std::fprintf(f, "# captured %d of 6 records\n", captured);
    std::fclose(f);
    snprintf(g_lastStatus, sizeof g_lastStatus, "capture records: %d/6 records -> hijack_records.txt", captured);
    logf("probe: capture records: %d/6 -> %s", captured, path);
    notifyf("Probe: captured %d/6 item records -> hijack_records.txt", captured);
}

void onCaptureHijackRecords(void*) { g_api->post_job(C(), "probe: capture hijack records", jobCaptureHijackRecords, nullptr); }

// -------------------------------------------------------------------------------------------------
//  Menu callbacks
// -------------------------------------------------------------------------------------------------
void txtBase(void*, char* out, uint32_t cap) { snprintf(out, cap, "%s", g_baseNote); }
void txtVh(void*, char* out, uint32_t cap) { snprintf(out, cap, "%s", g_vhNote); }
void txtStatus(void*, char* out, uint32_t cap) { snprintf(out, cap, "%s", g_lastStatus); }
void txtFind(void*, char* out, uint32_t cap) { snprintf(out, cap, "%s", g_findSummary); }
void txtWorn(void*, char* out, uint32_t cap) { snprintf(out, cap, "%s", g_wornSummary); }
void txtHair(void*, char* out, uint32_t cap) { snprintf(out, cap, "%s", g_hairSummary); }
void txtLab(void*, char* out, uint32_t cap) { snprintf(out, cap, "%s", g_labSummary); }

bool post(const char* label, KeroJobFn fn, void* user) {
    const int32_t r = g_api->post_job(C(), label, fn, user);
    if (r == KEROSENE_QUEUE_FULL) { notifyf("Probe: job queue full, try again in a moment"); return false; }
    if (r != KEROSENE_OK) { notifyf("Probe: could not start job (%d)", int(r)); return false; }
    return true;
}

void onDumpCatalogs(void*) { post("probe: dump catalogs", jobDumpCatalogs, nullptr); }
void onFindBodyHair(void*) { post("probe: find Body Hair node", jobFindBodyHair, nullptr); }
void onProbeWorn(void*)   { post("probe: worn hair", jobProbeWorn, nullptr); }
void onCheckNatives(void*) { post("probe: native check", jobCheckNatives, nullptr); }
void onCheckItemKeys(void*) { post("probe: item keys", jobCheckItemKeys, nullptr); }
void onDumpHairObjects(void*) { post("probe: dump hair objects", jobDumpHairObjects, nullptr); }

void onWriteQuestions(void*) { write_open_questions("manual"); snprintf(g_lastStatus, sizeof g_lastStatus, "wrote probe_open_questions.md"); }

void onApplySelected(void*) {
    if (!g_expEnabled) { notifyf("Probe: turn on 'Enable experiments' on the Experiments page first"); return; }
    post("probe: apply hair item", jobApplySelected, reinterpret_cast<void*>(static_cast<intptr_t>(g_selected)));
}
void onRemoveSelected(void*) {
    if (!g_expEnabled) { notifyf("Probe: turn on 'Enable experiments' on the Experiments page first"); return; }
    post("probe: remove hair item", jobRemoveSelected, reinterpret_cast<void*>(static_cast<intptr_t>(g_selected)));
}
void onRestoreTier1(void*) { post("probe: restore vanilla tier 1", jobRestoreVanilla, reinterpret_cast<void*>(static_cast<intptr_t>(1))); }
void onRestoreTier2(void*) { post("probe: restore vanilla tier 2", jobRestoreVanilla, reinterpret_cast<void*>(static_cast<intptr_t>(2))); }
void onQuickTier3(void*) { post("probe: quick tier 3", jobQuickTier, reinterpret_cast<void*>(static_cast<intptr_t>(0))); }
void onQuickTier4(void*) { post("probe: quick tier 4", jobQuickTier, reinterpret_cast<void*>(static_cast<intptr_t>(1))); }
void onQuickTier5(void*) { post("probe: quick tier 5", jobQuickTier, reinterpret_cast<void*>(static_cast<intptr_t>(2))); }

}  // namespace

extern "C" {

KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_info(KeroseneAddonInfoV1* out) {
    if (!out) return KEROSENE_BAD_ARG;
    out->abi_major = KEROSENE_ADDON_ABI_MAJOR;
    out->abi_minor = 0;
    snprintf(out->id, sizeof out->id, "%s", PROBE_ID);
    snprintf(out->name, sizeof out->name, "%s", PROBE_NAME);
    snprintf(out->version, sizeof out->version, "%s", PROBE_VERSION);
    return KEROSENE_OK;
}

KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_init(const KeroseneApiV1* api) {
    if (!api || api->abi_major != KEROSENE_ADDON_ABI_MAJOR) return KEROSENE_UNSUPPORTED_ABI;
    g_api = api;
    void* c = api->context;

    if (api->get_data_dir(c, g_dir, sizeof g_dir) != KEROSENE_OK) g_dir[0] = 0;
    ensure_base();
    resolve_vh();
    // v1.0.2+: core mirror logic runs on ViceHook's standalone script fiber (Kerosene optional).
    // Only register Kerosene's tick fallback if the standalone fiber wasn't registered in DllMain.
    installExecTxTrace();
    if (!g_standaloneRegistered) {
        api->register_tick(c, onViseFixTick, nullptr);
    }

    // ---- main page ----
    const KeroMenu mainPage = api->menu_create(c, "FluffyJSON");
    if (mainPage == 0) { g_api = nullptr; return KEROSENE_ERROR; }

    api->add_info(c, mainPage, "Game Base", "Location of the title image found by the probe.", txtBase, nullptr);
    api->add_info(c, mainPage, "ViceHook", "Native call exports resolved from ViceHook.dll.", txtVh, nullptr);
    api->add_info(c, mainPage, "Last Action", "What the probe last did.", txtStatus, nullptr);

    api->add_header(c, mainPage, "Mirror menu - Body Hair (VISE 0.9.5 + Home-Free fix)");
    api->add_info(c, mainPage, "Mirror Patch Status", "Status of the VISE mirror entry & Home-Free AcquireCost fixer.", txtMirror, nullptr);
    api->add_action(c, mainPage, "Run VISE Mirror Diag & Home-Free Fix", "Inspects Body Hair node 0x036D361E entries (24-byte hex) and AcquireCostMgr, fixes entry d1 to 0xD3B360C4 if needed, and sets Home Free (0x3B79583B) cost on the 3 VISE items. Writes vise_mirror_diag.txt.", onViseFixNow, nullptr);
    api->add_action(c, mainPage, "Apply Mirror Patch Now", "Patch the Body Hair node now (also retried every second). Only runs when all lookup hooks (CTEXT/unlock) are installed; the 3 new rows get names and forced visible/unlocked.", onMirrorApply, nullptr);
    api->add_action(c, mainPage, "Undo Mirror Patch", "Write the original entries pointer/count/capacity back into the Body Hair node.", onMirrorUndo, nullptr);
    api->add_action(c, mainPage, "Test: 5 entries with Hairy duplicates (safe)", "Diagnostic only: replaces the node entries with Shaved, Hairy + 3 copies of the valid Hairy entry. Open the mirror and report how many rows it lists. Does not use any unknown item id.", onMirrorDupTest, nullptr);
    api->add_action(c, mainPage, "Test: 5 entries with 3 valid catalog items (earrings, safe)", "Diagnostic only: Shaved, Hairy + 3 EXISTING catalog item ids (male earrings 0xB18CFC9A, 0xDA40D3D4, 0x095F2DE5), with visibility/unlock forced for them. If these rows show, the menu accepts valid catalog ids and rejects unknown ones (hijack route viable).", onMirrorCatalogTest, nullptr);
    api->add_header(c, mainPage, "Not yet implemented (mirror feature)");
    api->add_info(c, mainPage, "Pending", "unlock visibility + Home Free cost for the 3 new item ids; menu display names; strength sliders (the hair-lab field scaling had no visible effect and was removed)", nullptr, nullptr);
    api->add_header(c, mainPage, "Mirror trace hooks (read-only logging via ViceHook hookInstall)");
    api->add_action(c, mainPage, "Install Mirror Trace Hooks", "Detours GET_ITEM_SET_ENTRIES, UNLOCK_IS_UNLOCKED, UNLOCK_IS_VISIBLE, UNLOCK_IS_FLAG_SET (native handlers) and CTEXT_GET with LOG-ONLY wrappers through ViceHook hookInstall. Then open the normal (unpatched) mirror once. Writes FluffyJSON trace: lines to ViceHook.log (max 900).", onTraceInstall, nullptr);
    api->add_action(c, mainPage, "Remove Mirror Trace Hooks", "Remove the five logging hooks again.", onTraceRemove, nullptr);
    api->add_info(c, mainPage, "Mirror Trace Status", "State of the read-only mirror trace hooks.", txtTrace, nullptr);

    api->add_header(c, mainPage, "R6 - Mirror catalog (read-only)");
    api->add_action(c, mainPage, "Dump All 4 Catalogs", "Walk the catalog manager's item-set trees for the Jason home mirror (0xE993EC0D), Lucia home mirror, Salon and Barber. Writes probe_mirror_catalog.txt, then scan ViceHook.log for 'probe:' lines.", onDumpCatalogs, nullptr);
    api->add_action(c, mainPage, "Find Body Hair Node (Jason mirror)", "Walk only Jason's home mirror catalog and list every node whose entries include one of our hair items (or whose hash is a hair category). Writes probe_bodyhair_search.txt and logs MATCH lines.", onFindBodyHair, nullptr);
    api->add_info(c, mainPage, "R6 Result", "Last Body Hair search result.", txtFind, nullptr);

    api->add_header(c, mainPage, "R2 / R3 - Worn look & native checks");
    api->add_action(c, mainPage, "Probe Jason Worn Hair", "Read Jason's MetaPed component list (ped resolve -> ECS -> MetaPed, Kerosene metaped.cpp offsets) and list every worn item/category; candidates and hair categories are marked. Writes probe_worn_hair.txt.", onProbeWorn, nullptr);
    api->add_info(c, mainPage, "Worn Hair Probe", "Last worn-hair probe result.", txtWorn, nullptr);
    api->add_action(c, mainPage, "Check Native Calls", "nativeExists for the natives this probe uses, and PLAYER_PED_ID through nativeInit/nativeCall. Writes probe_natives.txt.", onCheckNatives, nullptr);
    api->add_action(c, mainPage, "Check Item Keys (BuildItemKey)", "Call the game's key builder 0x01A67930 for every candidate item with male and female gender; a non-zero key means the item database currently knows that item for that body. Writes probe_item_keys.txt.", onCheckItemKeys, nullptr);
    api->add_action(c, mainPage, "Capture Hijack Item Records (6 records)", "Diagnostic for the hijack plan: temporarily wears the 3 bodyhairfull targets (0xE8E570B6/0x9B95D614/0xC1EBA2C7) and 3 shell catalog items (earrings 0xB18CFC9A/0xDA40D3D4/0x095F2DE5), copies each worn component record (184 bytes at entry+8) to hijack_records.txt, then removes the piece. Temporarily changes Jason hair/earrings; restore with Quick Tier/Undo afterwards.", onCaptureHijackRecords, nullptr);

    api->add_header(c, mainPage, "R7 - Strand hair / material sets");
    api->add_action(c, mainPage, "Dump Hair Objects & Material Sets", "Walk the player ped's strand-hair pieces (Modmee haircol_game.inc hc_walk): handler -> appearance -> pieces -> hair handles -> hair objects. For every hair object prints colourSet (+0x1F0), materialSet (+0x1F4, the material preset name the strand shader uses) and the raw qwords; lists unique material/colour sets. Writes probe_hair_objects.txt.", onDumpHairObjects, nullptr);
    api->add_info(c, mainPage, "Hair Objects", "Result of the last strand-hair dump.", txtHair, nullptr);

    api->add_header(c, mainPage, "Reports");
    api->add_action(c, mainPage, "Write Open Questions Report", "Write probe_open_questions.md with the remaining checklist and the latest probe answers.", onWriteQuestions, nullptr);

    // ---- experiments page ----
    const KeroMenu expPage = api->menu_create(c, "Probe Experiments");
    api->add_link(c, mainPage, "Experiments (lab)", "Put known hair items on Jason to answer R3/R1/R7. Modifies Jason's appearance only while enabled.", expPage);
    api->add_toggle(c, expPage, "Enable Experiments", "Safety latch: when off, Apply/Remove do nothing. Experiments change Jason's hair; re-select a vanilla style in the mirror menu to restore.", 0, onExpToggle, nullptr);
    static const char* g_optionNames[kVariantCount];
    for (int i = 0; i < kVariantCount; ++i) g_optionNames[i] = kVariants[i].label;
    api->add_list(c, expPage, "Hair Item", "Candidate item to apply or remove (mr1, pack=base 0x44E21C90).", g_optionNames, kVariantCount, 0, onVariant, nullptr);
    api->add_action(c, expPage, "Apply Selected to Jason", "Full Kerosene wear sequence: BuildItemKey check, 12-byte key (item, 0x44E21C90, male), remove other worn items of the same category, IsMetaPedAssetResident / RequestMetaPedAsset + poll up to 6 s, then _APPLY_INVENTORY_ITEM_TO_PED and read back the MetaPed component list. Result in Last Experiment / ViceHook.log.", onApplySelected, nullptr);
    api->add_action(c, expPage, "Remove Selected from Jason", "Call _REMOVE_OUTFIT_KIT_FROM_PED for the selected item, wait 300 ms, read back.", onRemoveSelected, nullptr);
    api->add_info(c, expPage, "Selected", "Currently highlighted candidate.", txtSelected, nullptr);
    api->add_info(c, expPage, "Last Experiment", "Result of the last Apply/Remove experiment.", txtApply, nullptr);
    api->add_header(c, expPage, "One-click restore (works without Enable Experiments)");
    api->add_action(c, expPage, "Restore Vanilla Tier 1 - Shaved Chest", "One click back to the vanilla first tier: removes our experimental hair pieces and wears the vanilla Shaved Chest (0x9092F625) through the normal BuildItemKey -> resident -> wear path.", onRestoreTier1, nullptr);
    api->add_action(c, expPage, "Restore Vanilla Tier 2 - Hairy Chest", "One click back to the vanilla second tier: removes our experimental hair pieces and wears the vanilla Hairy Chest (0x83675BCE). Result in Last Experiment / ViceHook.log.", onRestoreTier2, nullptr);

    api->add_header(c, expPage, "Quick switch - fixed recipes (work without Enable Experiments)");
    api->add_action(c, expPage, "Quick Switch to TIER 3 - Body 007 straight_regular", "Fixed recipe preset: vanilla Hairy Chest (0x83675BCE) + bodyhairfull mr1_007 straight_regular (0xE8E570B6). Wears the vanilla Hairy base if needed, strips other experimental pieces and wears the tier's straight_regular on top. Result in Last Experiment / ViceHook.log.", onQuickTier3, nullptr);
    api->add_action(c, expPage, "Quick Switch to TIER 4 - Body 001 straight_regular", "Fixed recipe preset: vanilla Hairy Chest (0x83675BCE) + bodyhairfull mr1_001 straight_regular (0x9B95D614). Same safe pipeline as TIER 3.", onQuickTier4, nullptr);
    api->add_action(c, expPage, "Quick Switch to TIER 5 - Body 004 straight_thick", "Fixed recipe preset: vanilla Hairy Chest (0x83675BCE) + bodyhairfull mr1_004 straight_thick (0xC1EBA2C7). Same safe pipeline as TIER 3.", onQuickTier5, nullptr);

    logf("FluffyJSON: VISE mode - runtime mirror hooks/node patch are OFF; the VISE Luau script adds the 3 items (VISE 0.9.5 required)");
    logf("FluffyJSON %s loaded (merged addon: mirror patch + tools; base=%s, vh=%s, dir=%s)", PROBE_VERSION, g_baseNote, g_vhNote, g_dir);
    logf("probe: FluffyJSON Probe pages loaded inside FluffyJSON %s (data dir %s)", PROBE_VERSION, g_dir);
    return KEROSENE_OK;
}

KEROSENE_EXPORT void KEROSENE_CALL kerosene_addon_shutdown(void) {
    if (!g_standaloneRegistered) {
        removeExecTxTrace();
        mirrorTraceRemove();
        mirrorRestore();
        viseCostRestore();
    }
    g_api = nullptr;
}

}  // extern "C"

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_selfModule = hinst;
        DisableThreadLibraryCalls(hinst);
        HMODULE vh = GetModuleHandleW(L"ViceHook.dll");
        if (vh) {
            auto reg = reinterpret_cast<VhScriptRegisterFn>(reinterpret_cast<void*>(GetProcAddress(vh, "scriptRegister")));
            if (reg) {
                reg(hinst, standaloneScriptMain);
                g_standaloneRegistered = true;
            }
            auto unlReg = reinterpret_cast<VhUnloadRegisterFn>(reinterpret_cast<void*>(GetProcAddress(vh, "unloadHandlerRegister")));
            if (unlReg) {
                unlReg(hinst, onViceHookUnload);
            }
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_standaloneRegistered && g_selfModule) {
            HMODULE vh = GetModuleHandleW(L"ViceHook.dll");
            if (vh) {
                auto unreg = reinterpret_cast<VhScriptUnregisterFn>(reinterpret_cast<void*>(GetProcAddress(vh, "scriptUnregister")));
                if (unreg) unreg(g_selfModule);
            }
            g_standaloneRegistered = false;
        }
        removeExecTxTrace();
        mirrorTraceRemove();
        mirrorRestore();
        viseCostRestore();
    }
    return TRUE;
}
