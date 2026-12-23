// Level Select screen for the main menu.
//
// Lists the chapter saves the game has already found (its own Load Game list) and starts one through
// the function the Load Game screen uses, so the game does the loading itself.
// The screen is drawn just before each frame is shown. Its artwork and font are read at startup from the
// player's own patch.000 (pc-w\generalbank.drm); nothing from the game is shipped with the mod.
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "LevelSelect.h"

#define ADDR_LOAD_SLOT      0x789DE0  // int __cdecl(int slot), queues "load this save"
#define ADDR_SAVE_COUNT     0xFAF794  // int, saves in the list (without Autosave)
#define ADDR_SAVE_LIST      0xFB0108  // records of 0x250 bytes, WCHAR file name without extension first
#define SAVE_RECORD         0x250
#define SAVE_MAX            56
#define ADDR_SAVE_QUEUE     0xFAF7A0  // not 0 while a save operation is running
#define ADDR_DEVICE_MANAGER 0xAD75E4  // +0x14 window, +0x20 IDirect3DDevice9*
#define ADDR_INPUT_DISABLED 0xA02B79  // byte, 1 = the game ignores all input
#define ADDR_MAIN_STATE     0xE7ED60
#define ADDR_MENU_STATE     0xFAE8DA
// Level start: the outfit is taken from the save (or forced to the wetsuit in the first level), then this
// call turns its object name into the id that is loaded. Changing the result there covers every case.
#define ADDR_OBJECT_ID      0x5BF770  // int __cdecl(const char* name), 0 = unknown
#define ADDR_OBJECT_EXISTS  0x5BF7B0  // char __cdecl(const char* name), 1 = its file exists
#define ADDR_CALLSITE_OUTFIT 0x5DE3AA
#define ADDR_SAVE_A         0xC59264  // save data in use
#define ADDR_SAVE_B         0xC59268  // the copy it is restored from
#define SAVE_OUTFIT         0x20C     // short, object id of the outfit
#define GENERALBANK_HASH    0xB3AAAFD6

static const unsigned char kLoadSlot[] = { 0x8B,0x44,0x24,0x04, 0xA3,0xC0,0xF7,0xFA,0x00, 0x33,0xC0,
    0xA3,0xA4,0xF7,0xFA,0x00, 0xA2,0xA8,0xF7,0xFA,0x00, 0xC7,0x05,0xA0,0xF7,0xFA,0x00,0x80,0x72,0x8B,0x00 };

typedef HRESULT (WINAPI *DevPresent_t)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
typedef HRESULT (WINAPI *ScPresent_t)(IDirect3DSwapChain9*, const RECT*, const RECT*, HWND, const RGNDATA*, DWORD);

// ---------------------------------------------------------------- inflate (RFC 1951)
typedef struct { const unsigned char* in; size_t n, pos; unsigned bits, cnt; unsigned char* out; size_t cap, len; int bad; } Inf;
typedef struct { unsigned short count[16], symbol[288]; } Huff;

static unsigned Bits(Inf* s, int need)
{
    unsigned long long v = s->bits;
    while ((int)s->cnt < need) {
        if (s->pos >= s->n) { s->bad = 1; return 0; }
        v |= (unsigned long long)s->in[s->pos++] << s->cnt;
        s->cnt += 8;
    }
    s->bits = (unsigned)(v >> need);
    s->cnt -= need;
    return (unsigned)(v & ((1ull << need) - 1));
}

static void Build(Huff* h, const unsigned char* len, int n)
{
    unsigned short ofs[16];
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    h->count[0] = 0;
    ofs[1] = 0;
    for (int i = 1; i < 15; i++) ofs[i + 1] = ofs[i] + h->count[i];
    for (int i = 0; i < n; i++) if (len[i]) h->symbol[ofs[len[i]]++] = (unsigned short)i;
}

static int Decode(Inf* s, const Huff* h)
{
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
        code |= (int)Bits(s, 1);
        if (s->bad) return -1;
        int count = h->count[len];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count; first += count; first <<= 1; code <<= 1;
    }
    s->bad = 1;
    return -1;
}

static void Codes(Inf* s, const Huff* lit, const Huff* dist)
{
    static const unsigned short lb[] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const unsigned char  le[] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
    static const unsigned short db[] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static const unsigned char  de[] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
    while (!s->bad) {
        int sym = Decode(s, lit);
        if (sym < 0 || sym == 256) return;
        if (sym < 256) {
            if (s->len >= s->cap) { s->bad = 1; return; }
            s->out[s->len++] = (unsigned char)sym;
            continue;
        }
        sym -= 257;
        if (sym >= 29) { s->bad = 1; return; }
        size_t len = lb[sym] + Bits(s, le[sym]);
        int d = Decode(s, dist);
        if (d < 0 || d >= 30) { s->bad = 1; return; }
        size_t back = db[d] + Bits(s, de[d]);
        if (s->bad || back > s->len || s->len + len > s->cap) { s->bad = 1; return; }
        for (; len; len--, s->len++) s->out[s->len] = s->out[s->len - back];
    }
}

// Unpacks a zlib stream; returns the unpacked size or 0.
static size_t Inflate(const unsigned char* in, size_t n, unsigned char* out, size_t cap)
{
    static const unsigned char order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    Inf s = { in, n, 2, 0, 0, out, cap, 0, 0 };
    Huff lit, dist;
    unsigned char len[320];
    int last;
    if (n < 6) return 0;
    do {
        last = (int)Bits(&s, 1);
        int type = (int)Bits(&s, 2);
        if (type == 0) {
            s.bits = s.cnt = 0;
            if (s.pos + 4 > n) return 0;
            size_t l = in[s.pos] | in[s.pos + 1] << 8;
            s.pos += 4;
            if (s.pos + l > n || s.len + l > cap) return 0;
            memcpy(out + s.len, in + s.pos, l);
            s.pos += l; s.len += l;
        } else if (type == 1) {
            memset(len, 8, 144); memset(len + 144, 9, 112); memset(len + 256, 7, 24); memset(len + 280, 8, 8);
            Build(&lit, len, 288);
            memset(len, 5, 30);
            Build(&dist, len, 30);
            Codes(&s, &lit, &dist);
        } else if (type == 2) {
            int nl = (int)Bits(&s, 5) + 257, nd = (int)Bits(&s, 5) + 1, nc = (int)Bits(&s, 4) + 4, i = 0;
            if (nl > 286 || nd > 30) return 0;
            memset(len, 0, sizeof len);
            for (int k = 0; k < nc; k++) len[order[k]] = (unsigned char)Bits(&s, 3);
            Build(&lit, len, 19);
            memset(len, 0, sizeof len);
            while (i < nl + nd) {
                int sym = Decode(&s, &lit), prev = 0, rep;
                if (sym < 0) return 0;
                if (sym < 16) { len[i++] = (unsigned char)sym; continue; }
                if (sym == 16) { if (!i) return 0; prev = len[i - 1]; rep = 3 + (int)Bits(&s, 2); }
                else if (sym == 17) rep = 3 + (int)Bits(&s, 3);
                else rep = 11 + (int)Bits(&s, 7);
                if (i + rep > nl + nd) return 0;
                while (rep--) len[i++] = (unsigned char)prev;
            }
            Build(&lit, len, nl);
            Build(&dist, len + nl, nd);
            Codes(&s, &lit, &dist);
        } else return 0;
        if (s.bad) return 0;
    } while (!last);
    return s.len;
}

// ---------------------------------------------------------------- artwork from the player's game files
enum { T_LOGO, T_ROW, T_LINE, T_BAR_L, T_BAR_R, T_DIAL, T_RING, T_FONT, T_COUNT };
static const unsigned kTexId[T_COUNT] = { 0x37, 0x38, 0x68, 0x6B, 0x6C, 0x67, 0x05, 0x6D };
#define FONT_ID 0x2E
typedef struct { unsigned char* data; unsigned size, format, w, h; IDirect3DTexture9* tex; } Tex;
typedef struct { unsigned code; unsigned char w, pad; unsigned short u, v, unk; } Glyph;

static Tex g_tex[T_COUNT];
static Glyph g_glyph[256];
static float g_fontH;
static volatile LONG g_artReady;

static unsigned U32(const unsigned char* p) { unsigned v; memcpy(&v, p, 4); return v; }

static unsigned char* ReadPacked(FILE* f, unsigned* size)
{
    unsigned n, hash = 0, e[4];
    if (fread(&n, 4, 1, f) != 1 || n > 100000) return NULL;
    unsigned i = 0;
    for (; i < n; i++) if (fread(&hash, 4, 1, f) != 1 || hash == GENERALBANK_HASH) break;
    if (i >= n || hash != GENERALBANK_HASH) return NULL;
    if (fseek(f, (long)(4 + n * 4 + i * 16), SEEK_SET) || fread(e, 16, 1, f) != 1) return NULL;
    if (e[0] < 32 || e[0] > 64u << 20 || fseek(f, (long)(e[1] * 0x800), SEEK_SET)) return NULL;
    unsigned char* d = malloc(e[0]);
    if (d && fread(d, e[0], 1, f) != 1) { free(d); d = NULL; }
    *size = e[0];
    return d;
}

static unsigned char* Unpack(const unsigned char* d, unsigned size, unsigned* outSize)
{
    if (memcmp(d, "CDRM", 4)) return NULL;
    unsigned cnt = U32(d + 8), total = 0, len = 0;
    if (cnt > 4096 || 16 + cnt * 8 > size) return NULL;
    for (unsigned i = 0; i < cnt; i++) total += U32(d + 16 + i * 8) >> 8;
    if (total > 128u << 20) return NULL;
    unsigned char* out = malloc(total);
    unsigned p = (16 + cnt * 8 + 15) & ~15u;
    for (unsigned i = 0; out && i < cnt; i++) {
        unsigned t = U32(d + 16 + i * 8), cs = U32(d + 20 + i * 8), raw = t >> 8;
        int ok = p <= size && cs <= size - p;
        if (ok && (t & 0xFF) == 2) ok = Inflate(d + p, cs, out + len, raw) == raw;
        else if (ok) { ok = raw <= cs; if (ok) memcpy(out + len, d + p, raw); }
        if (!ok) { free(out); return NULL; }
        len += raw;
        p = (p + cs + 15) & ~15u;
    }
    *outSize = len;
    return out;
}

static int TakeTexture(Tex* t, const unsigned char* s, unsigned size)
{
    if (size < 24 || memcmp(s, "PCD9", 4)) return 0;
    unsigned fmt = U32(s + 4), bytes = U32(s + 8), w = s[16] | s[17] << 8, h = s[18] | s[19] << 8;
    unsigned need = fmt == D3DFMT_DXT5 ? ((w + 3) / 4) * ((h + 3) / 4) * 16 : fmt == D3DFMT_A8R8G8B8 ? w * h * 4 : 0;
    if (!need || bytes < need || size - 24 < need) return 0;
    if (!(t->data = malloc(need))) return 0;
    memcpy(t->data, s + 24, need);
    t->size = need; t->format = fmt; t->w = w; t->h = h;
    return 1;
}

static int TakeFont(const unsigned char* s, unsigned size)
{
    int n = 0;
    if (size < 0x3C || U32(s + 0x30) != ' ') return 0;
    for (unsigned p = 0x30; p + sizeof(Glyph) <= size; p += sizeof(Glyph)) {
        Glyph g; memcpy(&g, s + p, sizeof g);
        if (g.code >= 256) break;
        g_glyph[g.code] = g; n++;
    }
    g_fontH = 37.0f;
    return n > 90 && g_glyph['A'].w && g_glyph['Z'].w;
}

static DWORD WINAPI ArtThread(LPVOID unused)
{
    (void)unused;
    char path[MAX_PATH];
    DWORD start = GetTickCount();
    GetModuleFileNameA(NULL, path, MAX_PATH);
    char* slash = strrchr(path, '\\');
    if (slash) slash[1] = 0;
    strncat(path, "patch.000", MAX_PATH - strlen(path) - 1);
    FILE* f = fopen(path, "rb");
    unsigned size = 0, len = 0, found = 0;
    unsigned char *packed = f ? ReadPacked(f, &size) : NULL, *d = packed ? Unpack(packed, size, &len) : NULL;
    if (f) fclose(f);
    free(packed);
    if (d && len > 0x18) {
        unsigned n = U32(d + 0x14), p = 0x18 + n * 20;
        for (unsigned i = 0; n < 10000 && p < len && i < n; i++) {
            const unsigned char* h = d + 0x18 + i * 20;
            unsigned ssize = U32(h), type = h[4], rel = U32(h + 8) >> 8, id = U32(h + 12);
            if (rel > len - p || ssize > len - p - rel) break;
            const unsigned char* s = d + p + rel;
            if (type == 5) for (int t = 0; t < T_COUNT; t++)
                if (id == kTexId[t] && !g_tex[t].data && TakeTexture(&g_tex[t], s, ssize)) found++;
            if (type == 7 && id == FONT_ID && TakeFont(s, ssize)) found++;
            p += rel + ssize;
        }
    }
    free(d);
    if (found == T_COUNT + 1) {
        Log("Level Select: menu artwork read from the game files (%lu ms)", GetTickCount() - start);
        InterlockedExchange(&g_artReady, 1);
    } else Log("WARNING: Level Select disabled, menu artwork not found in patch.000 (%u of %d parts)", found, T_COUNT + 1);
    return 0;
}

// ---------------------------------------------------------------- chapter list
// Chapter names in story order. Saves with other names (other languages) are added after these.
static const struct { const char* place; const char* chapter[6]; } kStory[] = {
    { "MEDITERRANEAN SEA", { "THE PATH TO AVALON", "NIFLHEIM", "THE NORSE CONNECTION", "GOD OF THUNDER", "REALM OF THE DEAD" } },
    { "COASTAL THAILAND",  { "REMNANTS", "BHOGAVATI", "THE ANCIENT WORLD", "PUPPET NO LONGER" } },
    { "CROFT MANOR",       { "PROTECTED BY THE DEAD" } },
    { "SOUTHERN MEXICO",   { "THE UNNAMED DAYS", "XIBALBA", "THE MIDGARD SERPENT", "LAND OF THE DEAD" } },
    { "JAN MAYEN ISLAND",  { "GATE OF THE DEAD", "VALHALLA" } },
    { "ANDAMAN SEA",       { "RITUALS OLD" } },
    { "ARCTIC SEA",        { "HELHEIM", "YGGDRASIL", "OUT OF TIME" } },
    { "GAME COMPLETE",     { "TREASURE HUNT" } },
};
#define STORY_PLACES ((int)(sizeof kStory / sizeof *kStory))
#define MAX_PLACES 9
#define MAX_CHAPTERS 7
typedef struct { char name[48]; int slot; } Chapter;  // slot -1 = no save
typedef struct { char name[48]; int count, saves; Chapter ch[MAX_CHAPTERS]; } Place;

static Place g_place[24];
static int g_places, g_saves;

static Chapter* AddChapter(Place* p, const char* name, int slot)
{
    if (p->count >= MAX_CHAPTERS) return NULL;
    Chapter* c = &p->ch[p->count++];
    snprintf(c->name, sizeof c->name, "%s", name);
    c->slot = slot;
    return c;
}

static void BuildList(void)
{
    int n = *(int*)ADDR_SAVE_COUNT;
    memset(g_place, 0, sizeof g_place);
    g_saves = 0;
    g_places = STORY_PLACES;
    for (int i = 0; i < STORY_PLACES; i++) {
        snprintf(g_place[i].name, sizeof g_place[i].name, "%s", kStory[i].place);
        for (int k = 0; k < 6 && kStory[i].chapter[k]; k++) AddChapter(&g_place[i], kStory[i].chapter[k], -1);
    }
    if (n < 0 || n > SAVE_MAX) n = 0;
    for (int i = 0; i < n; i++) {
        const WCHAR* w = (const WCHAR*)(ADDR_SAVE_LIST + i * SAVE_RECORD);
        char name[128]; int k = 0;
        for (; k < 127 && w[k]; k++) name[k] = w[k] < 256 ? (char)w[k] : '?';
        name[k] = 0;
        char* sep = strstr(name, " - ");
        const char* chapter = sep ? sep + 3 : name;
        if (sep) *sep = 0;
        const char* place = sep ? name : "OTHER SAVES";
        Place* p = NULL;
        for (int j = 0; j < g_places && !p; j++) if (!_stricmp(g_place[j].name, place)) p = &g_place[j];
        if (!p) {
            if (g_places >= (int)(sizeof g_place / sizeof *g_place)) continue;
            p = &g_place[g_places++];
            snprintf(p->name, sizeof p->name, "%s", place);
        }
        Chapter* c = NULL;
        for (int j = 0; j < p->count && !c; j++) if (!_stricmp(p->ch[j].name, chapter)) c = &p->ch[j];
        if (c ? c->slot < 0 : (c = AddChapter(p, chapter, i)) != NULL) { c->slot = i; p->saves++; g_saves++; }
    }
    // In other languages the English places stay empty; show only what the player has.
    if (g_places > STORY_PLACES) {
        int out = 0;
        for (int i = 0; i < g_places; i++) if (g_place[i].saves) { if (out != i) g_place[out] = g_place[i]; out++; }
        g_places = out;
    }
}

// ---------------------------------------------------------------- outfits
// Object names with the names the game itself uses for them. Only those with a file are offered.
static const struct { const char* object; const char* name; } kOutfits[] = {
    { "lara_jungle_a", "JUNGLE SHORTS" }, { "lara_jungle_b", "JUNGLE PANTS" }, { "lara_jungle_heavy", "JUNGLE HEAVY" },
    { "lara_wetsuit_warm", "WETSUIT" }, { "lara_wetsuit_cold", "DRYSUIT LIGHT" }, { "lara_snow_heavy", "SNOW HEAVY" },
    { "lara_snow_light", "SNOW LIGHT" }, { "lara_casual", "CASUAL" }, { "lara_bikini", "BATHING SUIT" },
    { "dlc_costume_a", "EXTRA COSTUME 1" }, { "dlc_costume_b", "EXTRA COSTUME 2" }, { "dlc_costume_c", "EXTRA COSTUME 3" },
    { "dlc_costume_d", "EXTRA COSTUME 4" }, { "dlc_costume_e", "EXTRA COSTUME 5" }, { "dlc_costume_f", "EXTRA COSTUME 6" },
    { "dlc_costume_g", "EXTRA COSTUME 7" }, { "dlc_costume_h", "EXTRA COSTUME 8" }, { "dlc_costume_i", "EXTRA COSTUME 9" },
    { "dlc_costume_j", "EXTRA COSTUME 10" }, { "dlc_costume_k", "EXTRA COSTUME 11" }, { "dlc_costume_l", "EXTRA COSTUME 12" },
    { "dlc_costume_m", "EXTRA COSTUME 13" }, { "dlc_costume_n", "EXTRA COSTUME 14" }, { "dlc_costume_o", "EXTRA COSTUME 15" },
    { "dlc_costume_p", "EXTRA COSTUME 16" },
};
#define OUTFITS ((int)(sizeof kOutfits / sizeof *kOutfits))
#define OUTFIT_ROWS 9
static int g_outfitHook;
static int g_outfit[OUTFITS + 1] = { -1 }, g_outfits = 1;  // rows of the list; -1 = as saved
static volatile LONG g_wear = -1;                          // outfit for the next level start

typedef int (__cdecl *ObjectId_t)(const char*);
typedef char (__cdecl *ObjectExists_t)(const char*);

// On the game's thread, once the menu runs and the object list is loaded.
static void FindOutfits(void)
{
    g_outfits = 1;
    if (!g_outfitHook) return;
    for (int i = 0; i < OUTFITS; i++)
        if (((ObjectId_t)ADDR_OBJECT_ID)(kOutfits[i].object) > 0 && ((ObjectExists_t)ADDR_OBJECT_EXISTS)(kOutfits[i].object))
            g_outfit[g_outfits++] = i;
    Log("Level Select: %d outfits available", g_outfits - 1);
}

static int __cdecl Hook_OutfitId(const char* name)
{
    int id = ((ObjectId_t)ADDR_OBJECT_ID)(name), wear = (int)InterlockedExchange(&g_wear, -1);
    if (wear < 0) return id;
    int chosen = ((ObjectId_t)ADDR_OBJECT_ID)(kOutfits[wear].object);
    if (chosen <= 0 || !((ObjectExists_t)ADDR_OBJECT_EXISTS)(kOutfits[wear].object)) {
        Log("WARNING: Level Select: outfit \"%s\" not found, using \"%s\"", kOutfits[wear].object, name);
        return id;
    }
    // Same value the game stores itself, so restarting from a checkpoint keeps the outfit.
    char *a = *(char**)ADDR_SAVE_A, *b = *(char**)ADDR_SAVE_B;
    if (a) *(short*)(a + SAVE_OUTFIT) = (short)chosen;
    if (b) *(short*)(b + SAVE_OUTFIT) = (short)chosen;
    Log("Level Select: outfit \"%s\" instead of \"%s\"", kOutfits[wear].object, name);
    return chosen;
}

// ---------------------------------------------------------------- state and keys
enum { CLOSED, OPEN, CLOSING };
static int g_on, g_key = 'L', g_state = CLOSED, g_sel, g_chapter, g_row, g_column, g_inputHeld;
static DWORD g_startTick;
static int g_chosen = -1;                 // save to start once the keys are released
static volatile LONG g_startSlot = -1;
static volatile DWORD g_menuTick;

static int MenuActive(void)
{
    return g_menuTick && GetTickCount() - g_menuTick < 300 &&
           *(int*)ADDR_MAIN_STATE == 10 && *(unsigned char*)ADDR_MENU_STATE == 3;
}

static void HoldInput(int hold)
{
    if (hold == g_inputHeld) return;
    g_inputHeld = hold;
    *(unsigned char*)ADDR_INPUT_DISABLED = (unsigned char)hold;
}

static const int kKeys[] = { VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, VK_RETURN, VK_ESCAPE, 0 };
enum { K_UP, K_DOWN, K_LEFT, K_RIGHT, K_ENTER, K_ESC, K_OPEN, K_COUNT };

static int FirstPlayable(const Place* p)
{
    for (int i = 0; i < p->count; i++) if (p->ch[i].slot >= 0) return i;
    return 0;
}

static void Update(HWND wnd)
{
    static unsigned char down[K_COUNT];
    int hit[K_COUNT], anyDown = 0, focus = GetForegroundWindow() == wnd;
    for (int i = 0; i < K_COUNT; i++) {
        int d = focus && (GetAsyncKeyState(i == K_OPEN ? g_key : kKeys[i]) & 0x8000) != 0;
        hit[i] = d && !down[i];
        down[i] = (unsigned char)d;
        anyDown |= d;
    }
    if (!MenuActive()) { g_state = CLOSED; g_chosen = -1; HoldInput(0); return; }

    // The player said no to the game's question: forget the outfit.
    if (*(int*)ADDR_SAVE_QUEUE || g_startSlot >= 0) g_startTick = GetTickCount();
    else if (g_wear >= 0 && g_chosen < 0 && GetTickCount() - g_startTick > 1500) {
        InterlockedExchange(&g_wear, -1);
        Log("Level Select: cancelled");
    }

    if (g_state == CLOSED) {
        if (!hit[K_OPEN] || *(int*)ADDR_SAVE_QUEUE) return;
        BuildList();
        Log("Level Select: opened, %d chapter saves found", g_saves);
        g_sel = 0; g_column = 0; g_row = 0;
        for (int i = 0; i < g_places; i++) if (g_place[i].saves) { g_sel = i; break; }
        g_chapter = FirstPlayable(&g_place[g_sel]);
        g_state = OPEN;
        HoldInput(1);
        return;
    }
    if (g_state == CLOSING) {  // wait for the keys, so the game's menu does not react to them
        if (anyDown) return;
        g_state = CLOSED;
        HoldInput(0);
        // From here on the game is in charge: it asks about the autosave and then loads.
        if (g_chosen >= 0) {
            g_startTick = GetTickCount();
            InterlockedExchange(&g_wear, g_outfit[g_row]);
            InterlockedExchange(&g_startSlot, g_chosen);
        }
        g_chosen = -1;
        return;
    }

    Place* p = &g_place[g_sel];
    int step = hit[K_DOWN] - hit[K_UP];
    if (step && !g_column) {
        g_sel = (g_sel + step + g_places) % g_places;
        g_chapter = FirstPlayable(&g_place[g_sel]);
    } else if (step && g_column == 2) {
        g_row = (g_row + step + g_outfits) % g_outfits;
    } else if (step && p->saves) {
        do g_chapter = (g_chapter + step + p->count) % p->count; while (p->ch[g_chapter].slot < 0);
    }
    if (hit[K_OPEN]) g_state = CLOSING;
    else if (hit[K_ESC] || hit[K_LEFT]) {
        if (g_column) g_column--;
        else if (hit[K_ESC]) g_state = CLOSING;
    } else if (!g_column) {
        if ((hit[K_ENTER] || hit[K_RIGHT]) && p->saves) g_column = 1;
    } else if (g_column == 1 && g_outfits > 1) {
        if ((hit[K_ENTER] || hit[K_RIGHT]) && p->ch[g_chapter].slot >= 0) g_column = 2;
    } else if (hit[K_ENTER] && p->ch[g_chapter].slot >= 0) {
        Log("Level Select: starting \"%s - %s\" (save %d), outfit %s", p->name, p->ch[g_chapter].name, p->ch[g_chapter].slot,
            g_outfit[g_row] < 0 ? "as saved" : kOutfits[g_outfit[g_row]].object);
        g_chosen = p->ch[g_chapter].slot;
        g_state = CLOSING;
    }
}

// ---------------------------------------------------------------- drawing (1920x1080 layout, scaled to the screen)
typedef struct { float x, y, z, rhw; DWORD color; float u, v; } Vtx;
static IDirect3DDevice9* g_dev;
static float g_scale, g_ox, g_oy;

#define WHITE 0x00EBF0F5u
#define GREY  0x0096A5B4u
#define BLUE  0x0078BEFFu
#define ALPHA(a) ((DWORD)((a) * 255.0f) << 24)

static void Quad(int t, float x, float y, float w, float h, float u0, float v0, float u1, float v1, DWORD color)
{
    float l = g_ox + x * g_scale - 0.5f, r = l + w * g_scale, a = g_oy + y * g_scale - 0.5f, b = a + h * g_scale;
    Vtx q[4] = { {l,a,0,1,color,u0,v0}, {r,a,0,1,color,u1,v0}, {l,b,0,1,color,u0,v1}, {r,b,0,1,color,u1,v1} };
    IDirect3DDevice9_SetTexture(g_dev, 0, t < 0 ? NULL : (IDirect3DBaseTexture9*)g_tex[t].tex);
    IDirect3DDevice9_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof *q);
}

static void Image(int t, float x, float y, float w, float h, float alpha)
{
    Quad(t, x, y, w, h, 0, 0, 1, 1, ALPHA(alpha) | 0xFFFFFF);
}

static float TextW(const char* s, float size)
{
    float w = 0;
    for (; *s; s++) w += g_glyph[(unsigned char)*s].w;
    return w * size / g_fontH;
}

// align: 0 = left, 1 = centred, 2 = right; y is the middle of the line
static void Text(float x, float y, const char* s, float size, DWORD rgb, float alpha, int align)
{
    float k = size / g_fontH, tw = (float)g_tex[T_FONT].w, th = (float)g_tex[T_FONT].h;
    x -= TextW(s, size) * align * 0.5f;
    for (int pass = 0; pass < 2; pass++) {
        float cx = x + (pass ? 0 : 2), cy = y - size * 0.5f + (pass ? 0 : 2);
        DWORD c = pass ? ALPHA(alpha) | rgb : ALPHA(alpha * 0.8f);
        for (const char* p = s; *p; p++) {
            const Glyph* g = &g_glyph[(unsigned char)*p];
            if (*p != ' ' && g->w > 1)
                Quad(T_FONT, cx, cy, (g->w - 1) * k, size, g->u / tw, g->v / th, (g->u + g->w - 1) / tw, (g->v + g_fontH) / th, c);
            cx += g->w * k;
        }
    }
}

static const char* KeyName(void)
{
    static char n[16];
    if ((g_key >= 'A' && g_key <= 'Z') || (g_key >= '0' && g_key <= '9')) snprintf(n, sizeof n, "%c", g_key);
    else if (g_key >= VK_F1 && g_key <= VK_F12) snprintf(n, sizeof n, "F%d", g_key - VK_F1 + 1);
    else snprintf(n, sizeof n, "KEY %d", g_key);
    return n;
}

static void DrawScreen(int width, int height)
{
    char s[64];
    if (g_state != OPEN) {
        if (g_chosen >= 0 || g_startSlot >= 0 || *(int*)ADDR_SAVE_QUEUE) return;  // the game shows its own question
        snprintf(s, sizeof s, "%s   LEVEL SELECT", KeyName());
        Text(1850, 1035, s, 26, GREY, 0.9f, 2);
        return;
    }
    Quad(-1, -g_ox / g_scale, -g_oy / g_scale, width / g_scale, height / g_scale, 0, 0, 1, 1, ALPHA(0.92f));
    Image(T_LOGO, 70, 60, 560, 280, 1);
    Image(T_DIAL, 1180, 220, 720, 720, 0.85f);
    Image(T_RING, 1130, 170, 820, 820, 0.55f);

    int first = g_sel >= MAX_PLACES ? g_sel - MAX_PLACES + 1 : 0;
    for (int i = first; i < g_places && i < first + MAX_PLACES; i++) {
        float y = 390 + (i - first) * 68.0f;
        int sel = i == g_sel;
        Quad(T_ROW, 110, y, 620, 60, 1, 0, 0, 1, ALPHA(sel ? 1 : 0.7f) | 0xFFFFFF);
        if (sel) {
            Image(T_BAR_R, 110, y + 9, 620, 42, g_column ? 0.35f : 0.75f);
            Image(T_LINE, 50, y + 54, 620, 8, g_column ? 0.5f : 1);
        }
        Text(134, y + 30, g_place[i].name, 32, sel ? WHITE : GREY, g_place[i].saves ? 1 : 0.4f, 0);
    }

    const Place* p = &g_place[g_sel];
    int n = g_column == 2 ? g_outfits : p->count, pick = g_column == 2 ? g_row : g_chapter, top = 0;
    if (n > OUTFIT_ROWS && pick > OUTFIT_ROWS / 2) top = pick - OUTFIT_ROWS / 2;
    if (top > n - OUTFIT_ROWS) top = n > OUTFIT_ROWS ? n - OUTFIT_ROWS : 0;
    if (g_column == 2) Text(1540, 285, p->ch[g_chapter].name, 26, GREY, 1, 1);
    Text(1540, 335, g_column == 2 ? "OUTFIT" : p->name, 36, BLUE, 1, 1);
    Image(T_LINE, 1290, 360, 500, 8, 1);
    float step = n > 7 ? 52.0f : n > 5 ? 64.0f : 84.0f;
    for (int i = top; i < n && i < top + OUTFIT_ROWS; i++) {
        float y = 432 + (i - top) * step;
        int sel = g_column && i == pick, have = g_column == 2 || p->ch[i].slot >= 0;
        const char* name = g_column < 2 ? p->ch[i].name : g_outfit[i] < 0 ? "AS SAVED" : kOutfits[g_outfit[i]].name;
        if (sel) { Image(T_BAR_L, 1230, y - 25, 310, 50, 0.6f); Image(T_BAR_R, 1540, y - 25, 310, 50, 0.6f); }
        Text(1540, y, name, 30, sel ? WHITE : GREY, have ? 1 : 0.35f, 1);
    }
    if (!p->saves) Text(1540, 850, "NO SAVE FOR THIS LOCATION", 24, GREY, 0.8f, 1);
    Text(1850, 1035, g_column == 2 || (g_column && g_outfits < 2) ? "ENTER   PLAY          ESC   BACK" : "ENTER   SELECT          ESC   BACK", 26, GREY, 1, 2);
}

static int MakeTextures(IDirect3DDevice9* dev)
{
    static IDirect3DDevice9* owner;
    if (owner == dev) return g_tex[0].tex != NULL;
    owner = dev;  // tried once per device
    for (int t = 0; t < T_COUNT; t++) {
        Tex* x = &g_tex[t];
        D3DLOCKED_RECT r;
        x->tex = NULL;
        HRESULT hr = IDirect3DDevice9_CreateTexture(dev, x->w, x->h, 1, 0, x->format, D3DPOOL_MANAGED, &x->tex, NULL);
        if (SUCCEEDED(hr)) hr = IDirect3DTexture9_LockRect(x->tex, 0, &r, NULL, 0);
        if (FAILED(hr)) {
            Log("WARNING: Level Select: texture %d failed (%08lx)", t, hr);
            g_tex[0].tex = NULL;
            return 0;
        }
        unsigned rows = x->format == D3DFMT_DXT5 ? (x->h + 3) / 4 : x->h, line = x->size / rows;
        for (unsigned y = 0; y < rows; y++) memcpy((char*)r.pBits + y * r.Pitch, x->data + y * line, line);
        IDirect3DTexture9_UnlockRect(x->tex, 0);
    }
    return 1;
}

static void Render(IDirect3DDevice9* dev)
{
    IDirect3DStateBlock9* state = NULL;
    IDirect3DSurface9 *back = NULL, *target = NULL, *depth = NULL;
    D3DSURFACE_DESC d;
    if (IDirect3DDevice9_TestCooperativeLevel(dev) != D3D_OK || !MakeTextures(dev)) return;
    if (FAILED(IDirect3DDevice9_GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &back))) return;
    if (FAILED(IDirect3DDevice9_CreateStateBlock(dev, D3DSBT_ALL, &state))) { IDirect3DSurface9_Release(back); return; }
    IDirect3DDevice9_GetRenderTarget(dev, 0, &target);
    IDirect3DDevice9_GetDepthStencilSurface(dev, &depth);
    IDirect3DSurface9_GetDesc(back, &d);
    g_dev = dev;
    float sx = d.Width / 1920.0f, sy = d.Height / 1080.0f;
    g_scale = sx < sy ? sx : sy;
    g_ox = (d.Width - 1920 * g_scale) * 0.5f;
    g_oy = (d.Height - 1080 * g_scale) * 0.5f;

    if (SUCCEEDED(IDirect3DDevice9_BeginScene(dev))) {
        static const DWORD rs[][2] = {
            {D3DRS_ZENABLE,0}, {D3DRS_ZWRITEENABLE,0}, {D3DRS_CULLMODE,D3DCULL_NONE}, {D3DRS_ALPHATESTENABLE,0},
            {D3DRS_ALPHABLENDENABLE,1}, {D3DRS_SRCBLEND,D3DBLEND_SRCALPHA}, {D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA},
            {D3DRS_BLENDOP,D3DBLENDOP_ADD}, {D3DRS_SEPARATEALPHABLENDENABLE,0}, {D3DRS_FOGENABLE,0}, {D3DRS_STENCILENABLE,0},
            {D3DRS_SCISSORTESTENABLE,0}, {D3DRS_LIGHTING,0}, {D3DRS_FILLMODE,D3DFILL_SOLID}, {D3DRS_SHADEMODE,D3DSHADE_GOURAUD},
            {D3DRS_COLORWRITEENABLE,15}, {D3DRS_SRGBWRITEENABLE,0}, {D3DRS_CLIPPLANEENABLE,0}, {D3DRS_SPECULARENABLE,0} };
        static const DWORD ss[][2] = {
            {D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP}, {D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP}, {D3DSAMP_MINFILTER,D3DTEXF_LINEAR},
            {D3DSAMP_MAGFILTER,D3DTEXF_LINEAR}, {D3DSAMP_MIPFILTER,D3DTEXF_NONE}, {D3DSAMP_SRGBTEXTURE,0} };
        static const DWORD ts[][2] = {
            {D3DTSS_COLOROP,D3DTOP_MODULATE}, {D3DTSS_COLORARG1,D3DTA_TEXTURE}, {D3DTSS_COLORARG2,D3DTA_DIFFUSE},
            {D3DTSS_ALPHAOP,D3DTOP_MODULATE}, {D3DTSS_ALPHAARG1,D3DTA_TEXTURE}, {D3DTSS_ALPHAARG2,D3DTA_DIFFUSE},
            {D3DTSS_TEXCOORDINDEX,0}, {D3DTSS_TEXTURETRANSFORMFLAGS,D3DTTFF_DISABLE} };
        IDirect3DDevice9_SetDepthStencilSurface(dev, NULL);
        IDirect3DDevice9_SetRenderTarget(dev, 0, back);
        IDirect3DDevice9_SetVertexShader(dev, NULL);
        IDirect3DDevice9_SetPixelShader(dev, NULL);
        IDirect3DDevice9_SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
        for (int i = 0; i < (int)(sizeof rs / sizeof *rs); i++) IDirect3DDevice9_SetRenderState(dev, rs[i][0], rs[i][1]);
        for (int i = 0; i < (int)(sizeof ss / sizeof *ss); i++) IDirect3DDevice9_SetSamplerState(dev, 0, ss[i][0], ss[i][1]);
        for (int i = 0; i < (int)(sizeof ts / sizeof *ts); i++) IDirect3DDevice9_SetTextureStageState(dev, 0, ts[i][0], ts[i][1]);
        IDirect3DDevice9_SetTextureStageState(dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        IDirect3DDevice9_SetTextureStageState(dev, 1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        DrawScreen((int)d.Width, (int)d.Height);
        IDirect3DDevice9_EndScene(dev);
        if (target) IDirect3DDevice9_SetRenderTarget(dev, 0, target);
        IDirect3DDevice9_SetDepthStencilSurface(dev, depth);
    }
    IDirect3DStateBlock9_Apply(state);
    IDirect3DStateBlock9_Release(state);
    if (depth) IDirect3DSurface9_Release(depth);
    if (target) IDirect3DSurface9_Release(target);
    IDirect3DSurface9_Release(back);
}

// ---------------------------------------------------------------- hooks
static DevPresent_t g_devPresent;
static ScPresent_t g_scPresent;
static int g_depth;

static void Frame(IDirect3DDevice9* dev)
{
    char* mgr = *(char**)ADDR_DEVICE_MANAGER;
    if (!mgr) return;
    Update(*(HWND*)(mgr + 0x14));
    if (MenuActive()) Render(dev);
}

static HRESULT WINAPI Hook_DevPresent(IDirect3DDevice9* dev, const RECT* a, const RECT* b, HWND w, const RGNDATA* r)
{
    if (!g_depth++) Frame(dev);
    HRESULT hr = g_devPresent(dev, a, b, w, r);
    g_depth--;
    return hr;
}

static HRESULT WINAPI Hook_ScPresent(IDirect3DSwapChain9* sc, const RECT* a, const RECT* b, HWND w, const RGNDATA* r, DWORD f)
{
    IDirect3DDevice9* dev = NULL;
    if (!g_depth++ && SUCCEEDED(IDirect3DSwapChain9_GetDevice(sc, &dev))) { Frame(dev); IDirect3DDevice9_Release(dev); }
    HRESULT hr = g_scPresent(sc, a, b, w, r, f);
    g_depth--;
    return hr;
}

static int SwapPtr(void** slot, void* hook, void** orig)
{
    DWORD old;
    if (*slot == hook) return 1;
    if (*orig || !VirtualProtect(slot, sizeof *slot, PAGE_EXECUTE_READWRITE, &old)) return 0;
    *orig = *slot;
    *slot = hook;
    VirtualProtect(slot, sizeof *slot, old, &old);
    return 1;
}

// Called from the main menu loop on the game's thread.
void LevelSelect_MenuTick(void)
{
    static int hooked;
    if (!g_on || !g_artReady) return;
    if (!hooked) {
        char* mgr = *(char**)ADDR_DEVICE_MANAGER;
        IDirect3DDevice9* dev = mgr ? *(IDirect3DDevice9**)(mgr + 0x20) : NULL;
        IDirect3DSwapChain9* sc = NULL;
        if (!dev) return;
        hooked = 1;
        FindOutfits();
        int ok = SwapPtr((void**)&dev->lpVtbl->Present, (void*)Hook_DevPresent, (void**)&g_devPresent);
        if (SUCCEEDED(IDirect3DDevice9_GetSwapChain(dev, 0, &sc))) {
            ok &= SwapPtr((void**)&sc->lpVtbl->Present, (void*)Hook_ScPresent, (void**)&g_scPresent);
            IDirect3DSwapChain9_Release(sc);
        }
        Log(ok ? "Level Select ready (press %s in the main menu)" : "WARNING: Level Select could not hook the display (%s)", KeyName());
    }
    g_menuTick = GetTickCount();
    LONG slot = InterlockedExchange(&g_startSlot, -1);
    if (slot >= 0 && slot < *(int*)ADDR_SAVE_COUNT && !*(int*)ADDR_SAVE_QUEUE) ((int (__cdecl*)(int))ADDR_LOAD_SLOT)(slot);
}

void LevelSelect_Init(int enabled, int key)
{
    if (!enabled) return;
    for (int i = 0; i < 200 && memcmp((void*)ADDR_LOAD_SLOT, kLoadSlot, sizeof kLoadSlot); i++) Sleep(5);  // still decrypting
    if (memcmp((void*)ADDR_LOAD_SLOT, kLoadSlot, sizeof kLoadSlot)) {
        Log("WARNING: Level Select disabled, load function bytes differ");
        return;
    }
    if (key > 0 && key < 256) g_key = key;
    if (CallsTarget(ADDR_CALLSITE_OUTFIT, ADDR_OBJECT_ID) && PatchCall(ADDR_CALLSITE_OUTFIT, (void*)Hook_OutfitId)) g_outfitHook = 1;
    else Log("WARNING: Level Select: outfit choice disabled, code bytes differ");
    g_on = 1;
    HANDLE h = CreateThread(NULL, 0, ArtThread, NULL, 0, NULL);
    if (h) CloseHandle(h);
}
