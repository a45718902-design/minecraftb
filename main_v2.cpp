// МиниКрафт v2 на C++ (SDL2): оптимизированная 2D-песочница с меню настроек и сохранением.
// Оптимизации: текстурный атлас блоков и текстура неба (рисуются один раз), фиксированный шаг
// физики 120 Гц, отрисовка только видимых клеток, пересборка графики только при смене размера.
// Сборка для ПК:        g++ -O2 main_v2.cpp -o minicraft `sdl2-config --cflags --libs`
// Сборка для браузера:  emcc main_v2.cpp -O2 -s USE_SDL=2 -o index.html
// Для Android: положи файл в SDL2 android-project (jni/src) и собери в Android Studio.
#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <string>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
using namespace std;

enum Block : unsigned char { AIR, GRASS, DIRT, STONE, WOOD, LEAVES, BEDROCK };
const int W = 160, H = 64;
unsigned char world[H][W];
int topY[W];
int inv[8] = {0, 0, 8, 4, 0, 0, 0, 0};
const int hotbar[4] = {DIRT, STONE, WOOD, LEAVES};
int selBlock = DIRT;
bool breakMode = true, menuOpen = false, dirty = false;

struct Settings { float speed, zoom, reach, btn; int creative; };
Settings S = {7.5f, 1.f, 6.f, 1.f, 0};
struct Row { const char *name; float *v; float mn, mx, st; int kind; };
Row ROWS[4] = {{"SPEED", &S.speed, 4.f, 12.f, .5f, 0}, {"ZOOM", &S.zoom, .7f, 1.6f, .1f, 1},
               {"REACH", &S.reach, 3.f, 10.f, 1.f, 2}, {"BUTTONS", &S.btn, .8f, 1.5f, .1f, 1}};

struct Color { Uint8 r, g, b; };
const Color colors[] = {{0, 0, 0}, {122, 82, 48}, {122, 82, 48}, {128, 128, 133},
                        {107, 68, 35}, {63, 143, 58}, {34, 34, 34}};

// ---------- генерация мира ----------
float rnd[W / 6 + 4];
int heightAt(int x) {
    float f = x / 6.f;
    int i = (int)f;
    float t = f - i, s = t * t * (3 - 2 * t);
    return (int)lround(26 + (rnd[i] * (1 - s) + rnd[i + 1] * s) * 8 + sin(x * 0.21f) * 1.5f);
}
void generate() {
    for (float &r : rnd) r = rand() / (float)RAND_MAX;
    memset(world, 0, sizeof world);
    for (int x = 0; x < W; x++) {
        int h = topY[x] = heightAt(x);
        for (int y = h; y < H; y++) world[y][x] = y == h ? GRASS : (y < h + 4 ? DIRT : STONE);
        world[H - 1][x] = BEDROCK;
    }
    for (int i = 0; i < 260; i++) {  // пещеры
        int x = rand() % W, y = 32 + rand() % 28;
        for (int k = 0; k < 4; k++) {
            int a = x + k, b = y + (rand() % 2);
            if (a < W && b < H - 1 && world[b][a] == STONE) world[b][a] = AIR;
        }
    }
    for (int x = 4; x < W - 4; x += 3 + rand() % 5) {  // деревья
        int h = topY[x];
        for (int k = 1; k <= 4; k++) world[h - k][x] = WOOD;
        for (int dy = -2; dy <= 0; dy++)
            for (int dx = -2; dx <= 2; dx++) {
                int a = x + dx, b = h - 4 + dy;
                if (world[b][a] == AIR) world[b][a] = LEAVES;
            }
    }
}

// ---------- игрок и физика ----------
struct Player { float x, y, vx, vy, w, h; int face; bool ground; } P;
void resetPlayer() { P = {W / 2.f, topY[W / 2] - 3.f, 0, 0, .7f, 1.8f, 1, false}; }
bool solidAt(int x, int y) {
    if (x < 0 || x >= W || y >= H) return true;
    return y >= 0 && world[y][x] != AIR;
}
bool hitBox(float x, float y) {
    for (int a = (int)floor(x); a <= (int)floor(x + P.w - 1e-4f); a++)
        for (int b = (int)floor(y); b <= (int)floor(y + P.h - 1e-4f); b++)
            if (solidAt(a, b)) return true;
    return false;
}
bool kL, kR, kJ, tL, tR, tJ;
const float STEP = 1.f / 120.f;
void step(float dt) {
    int d = ((kR || tR) ? 1 : 0) - ((kL || tL) ? 1 : 0);
    P.vx = d * S.speed;
    if (d) P.face = d;
    if ((kJ || tJ) && P.ground) { P.vy = -13.5f; P.ground = false; }
    P.vy = min(P.vy + 42.f * dt, 30.f);
    float nx = P.x + P.vx * dt;
    if (!hitBox(nx, P.y)) P.x = nx;
    float ny = P.y + P.vy * dt;
    if (!hitBox(P.x, ny)) { P.y = ny; P.ground = false; }
    else {
        if (P.vy > 0) { P.y = floor(P.y + P.h) - P.h - 0.001f; P.ground = true; }
        P.vy = 0;
    }
    P.x = max(0.f, min(W - P.w, P.x));
}

// ---------- сохранение ----------
struct SaveData { unsigned magic; Settings s; float px, py; int inv[8]; unsigned char w[H][W]; };
const unsigned MAGIC = 0x4D43A002;
string savePath;
void saveGame() {
    if (savePath.empty()) return;
    FILE *f = fopen(savePath.c_str(), "wb");
    if (!f) return;
    SaveData *d = new SaveData;
    memset(d, 0, sizeof(SaveData));
    d->magic = MAGIC; d->s = S; d->px = P.x; d->py = P.y;
    memcpy(d->inv, inv, sizeof inv); memcpy(d->w, world, sizeof world);
    fwrite(d, sizeof(SaveData), 1, f);
    fclose(f); delete d; dirty = false;
}
bool loadGame() {
    if (savePath.empty()) return false;
    FILE *f = fopen(savePath.c_str(), "rb");
    if (!f) return false;
    SaveData *d = new SaveData;
    bool ok = fread(d, sizeof(SaveData), 1, f) == 1 && d->magic == MAGIC;
    fclose(f);
    if (ok) {
        for (int i = 0; i < 4; i++) {
            float v = ((float *)&d->s)[i];
            if (!(v >= ROWS[i].mn && v <= ROWS[i].mx)) ok = false;
        }
        for (int y = 0; ok && y < H; y++)
            for (int x = 0; x < W; x++) if (d->w[y][x] > BEDROCK) ok = false;
    }
    if (ok) {
        S = d->s; memcpy(inv, d->inv, sizeof inv); memcpy(world, d->w, sizeof world);
        P.x = max(0.f, min(W - P.w, d->px)); P.y = max(0.f, min(H - 3.f, d->py));
        for (int x = 0; x < W; x++) { int y = 0; while (y < H && world[y][x] == AIR) y++; topY[x] = y; }
    }
    delete d;
    return ok;
}
void newWorld() {
    generate();
    memset(inv, 0, sizeof inv); inv[DIRT] = 8; inv[STONE] = 4;
    resetPlayer();
    saveGame();
}

// ---------- графика ----------
SDL_Renderer *R;
SDL_Window *win;
SDL_Texture *atlas = nullptr, *skyTex = nullptr;
int gTs = 0, gOx = 0, gOy = 0, outW = 960, outH = 540, winW = 960, winH = 540;
int hoverX = -1, hoverY = -1;
bool needTex = true;

void setc(int r, int g, int b, int a = 255) { SDL_SetRenderDrawColor(R, r, g, b, a); }
void fillr(int x, int y, int w, int h) { SDL_Rect r = {x, y, w, h}; SDL_RenderFillRect(R, &r); }
void framer(int x, int y, int w, int h, int t) {
    for (int i = 0; i < t; i++) { SDL_Rect r = {x + i, y + i, w - 2 * i, h - 2 * i}; SDL_RenderDrawRect(R, &r); }
}
void drawBlockRaw(int b, int x, int y, int s) {
    Color c = colors[b];
    setc(c.r, c.g, c.b);
    fillr(x, y, s, s);
    switch (b) {
        case GRASS: setc(79, 166, 63); fillr(x, y, s, s * 3 / 10); break;
        case STONE: setc(0, 0, 0, 36); fillr(x + s * 15 / 100, y + s / 5, s / 4, s / 5); fillr(x + s * 55 / 100, y + s * 6 / 10, s * 3 / 10, s / 5); break;
        case WOOD: setc(0, 0, 0, 46); fillr(x + s * 3 / 10, y, s / 10, s); fillr(x + s * 7 / 10, y, s / 10, s); break;
        case LEAVES: setc(255, 255, 255, 36); fillr(x + s / 5, y + s / 5, s / 5, s / 5); fillr(x + s * 6 / 10, y + s * 55 / 100, s / 5, s / 5); break;
    }
    if (b != LEAVES) { setc(0, 0, 0, 50); framer(x, y, s, s, 1); }
}
void buildTextures() {  // вызывается только при смене размера тайла или потере контекста
    if (atlas) SDL_DestroyTexture(atlas);
    if (skyTex) SDL_DestroyTexture(skyTex);
    atlas = SDL_CreateTexture(R, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, gTs * 7, gTs);
    SDL_SetTextureBlendMode(atlas, SDL_BLENDMODE_BLEND);
    SDL_SetRenderTarget(R, atlas);
    setc(0, 0, 0, 0); SDL_RenderClear(R);
    for (int b = 1; b <= 6; b++) drawBlockRaw(b, b * gTs, 0, gTs);
    skyTex = SDL_CreateTexture(R, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, 1, 64);
    SDL_SetRenderTarget(R, skyTex);
    for (int i = 0; i < 64; i++) { setc(121 + 86 * i / 63, 191 + 43 * i / 63, 230 + 15 * i / 63); fillr(0, i, 1, 1); }
    SDL_SetRenderTarget(R, nullptr);
    needTex = false;
}
void drawBlock(int b, int x, int y, int s) {
    SDL_Rect src = {b * gTs, 0, gTs, gTs}, dst = {x, y, s, s};
    SDL_RenderCopy(R, atlas, &src, &dst);
}

// мини-шрифт 3x5 (латиница, цифры, знаки)
const char *glyphOf(char c) {
    static const char *LET[26] = {"010101111101101", "110101110101110", "011100100100011", "110101101101110", "111100110100111",
                                  "111100110100100", "011100101101011", "101101111101101", "111010010010111", "001001001101010",
                                  "101101110101101", "100100100100111", "101111111101101", "110101101101101", "010101101101010",
                                  "110101110100100", "010101101111011", "110101110101101", "011100010001110", "111010010010010",
                                  "101101101101111", "101101101101010", "101101111111101", "101101010101101", "101101010010010",
                                  "111001010100111"};
    static const char *DIG[10] = {"111101101101111", "010110010010111", "111001111100111", "111001111001111", "101101111001001",
                                  "111100111001111", "111100111101111", "111001001001001", "111101111101111", "111101111001111"};
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c >= 'A' && c <= 'Z') return LET[c - 'A'];
    if (c >= '0' && c <= '9') return DIG[c - '0'];
    switch (c) {
        case '.': return "000000000000010";
        case '%': return "101001010100101";
        case '-': return "000000111000000";
        case '+': return "000010111010000";
    }
    return nullptr;
}
int textW(const char *s, int sc) { int n = (int)strlen(s); return n ? n * 4 * sc - sc : 0; }
void drawText(const char *s, int x, int y, int sc, int r, int g, int b, bool shadow) {
    for (int pass = shadow ? 0 : 1; pass < 2; pass++) {
        int off = pass == 0 ? sc / 2 + 1 : 0, px = x;
        if (pass == 0) setc(0, 0, 0); else setc(r, g, b);
        for (const char *p = s; *p; p++, px += 4 * sc) {
            const char *gl = glyphOf(*p);
            if (!gl) continue;
            for (int i = 0; i < 15; i++)
                if (gl[i] == '1') fillr(px + (i % 3) * sc + off, y + (i / 3) * sc + off, sc, sc);
        }
    }
}
void drawTextC(const char *s, int cx, int cy, int sc, int r, int g, int b, bool shadow) {
    drawText(s, cx - textW(s, sc) / 2, cy - 5 * sc / 2, sc, r, g, b, shadow);
}

// ---------- интерфейс ----------
struct Rect { int x, y, w, h; bool has(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; } };
Rect rL, rR, rJ, rMode, rGear, rSlot[4];
struct MenuL { Rect panel, minus[4], plus[4], toggle, reset, play; int mu, pad, rh, gap, sc, rowY[7], valW; } M;
bool resetArm = false;
Uint32 resetTime = 0;
void layout() {
    int u = max(40, min(outW, outH) / 10), m = u / 2, b = (int)(u * 2 * S.btn), sz = u * 5 / 4, gap = u / 5;
    rL = {m, outH - m - b, b, b};
    rR = {m + b + m, outH - m - b, b, b};
    rJ = {outW - m - b, outH - m - b, b, b};
    rMode = {outW - m - sz, u, sz, sz};
    rGear = {rMode.x - gap - sz, u, sz, sz};
    for (int i = 0; i < 4; i++) rSlot[i] = {m + i * (sz + gap), u, sz, sz};
    int mu = max(16, min(u, outH / 15));
    M.mu = mu; M.pad = mu / 2; M.rh = mu * 3 / 2; M.gap = mu / 4; M.sc = max(2, mu / 12); M.valW = M.rh * 3 / 2;
    int pw = min(outW - u, mu * 12), ph = M.pad * 2 + mu + 7 * (M.rh + M.gap) - M.gap;
    M.panel = {(outW - pw) / 2, (outH - ph) / 2, pw, ph};
    int y0 = M.panel.y + M.pad + mu;
    int plusX = M.panel.x + pw - M.pad - M.rh, minusX = plusX - M.valW - M.rh;
    for (int i = 0; i < 7; i++) M.rowY[i] = y0 + i * (M.rh + M.gap);
    for (int i = 0; i < 4; i++) { M.minus[i] = {minusX, M.rowY[i], M.rh, M.rh}; M.plus[i] = {plusX, M.rowY[i], M.rh, M.rh}; }
    M.toggle = {minusX, M.rowY[4], plusX + M.rh - minusX, M.rh};
    M.reset = {M.panel.x + M.pad, M.rowY[5], pw - 2 * M.pad, M.rh};
    M.play = {M.panel.x + M.pad, M.rowY[6], pw - 2 * M.pad, M.rh};
}
void button(const Rect &r, bool pressed) {
    int o = pressed ? 3 : 0;
    setc(30, 25, 20); fillr(r.x, r.y + 4, r.w, r.h);
    setc(255, 250, 235, 235); fillr(r.x, r.y + o, r.w, r.h - 4);
    setc(30, 25, 20); framer(r.x, r.y + o, r.w, r.h - 4, 3);
}
void arrow(const Rect &r, int dir, bool pressed) {  // 0 влево, 1 вправо, 2 вверх
    int s = r.w / 2, cx = r.x + r.w / 2, cy = r.y + (r.h - 4) / 2 + (pressed ? 3 : 0);
    setc(30, 25, 20);
    for (int k = 0; k <= s; k++) {
        int hh = k / 2;
        if (dir == 0) { int x = cx - s / 2 + k; SDL_RenderDrawLine(R, x, cy - hh, x, cy + hh); }
        if (dir == 1) { int x = cx + s / 2 - k; SDL_RenderDrawLine(R, x, cy - hh, x, cy + hh); }
        if (dir == 2) { int y = cy - s / 2 + k; SDL_RenderDrawLine(R, cx - hh, y, cx + hh, y); }
    }
}
void drawHud() {
    char buf[16];
    for (int i = 0; i < 4; i++) {
        const Rect &r = rSlot[i];
        bool sel = hotbar[i] == selBlock;
        setc(30, 25, 20); fillr(r.x, r.y, r.w, r.h);
        setc(sel ? 242 : 255, sel ? 182 : 250, sel ? 50 : 235, 235); fillr(r.x + 3, r.y + 3, r.w - 6, r.h - 6);
        if (sel) { setc(242, 182, 50); framer(r.x, r.y, r.w, r.h, 5); setc(30, 25, 20); framer(r.x - 3, r.y - 3, r.w + 6, r.h + 6, 3); }
        drawBlock(hotbar[i], r.x + r.w / 6, r.y + r.h / 6, r.w * 2 / 3);
        if (S.creative) snprintf(buf, sizeof buf, "+"); else snprintf(buf, sizeof buf, "%d", inv[hotbar[i]]);
        int sc = max(2, r.w / 20);
        drawText(buf, r.x + r.w - 4 - textW(buf, sc), r.y + r.h - 4 - 5 * sc, sc, 255, 255, 255, true);
    }
    button(rMode, false);
    int cx = rMode.x + rMode.w / 2, cy = rMode.y + (rMode.h - 4) / 2, s = rMode.w / 4, t = max(3, rMode.w / 12);
    if (breakMode) {
        setc(200, 50, 40);
        for (int k = -s; k <= s; k++) { fillr(cx + k - t / 2, cy + k - t / 2, t, t); fillr(cx + k - t / 2, cy - k - t / 2, t, t); }
    } else {
        setc(50, 150, 60);
        fillr(cx - s, cy - t / 2, 2 * s, t); fillr(cx - t / 2, cy - s, t, 2 * s);
    }
    button(rGear, false);
    cx = rGear.x + rGear.w / 2; cy = rGear.y + (rGear.h - 4) / 2;
    setc(30, 25, 20);
    for (int k = -1; k <= 1; k++) fillr(cx - s, cy + k * s * 2 / 3 - t / 2, 2 * s, t);
    button(rL, tL); arrow(rL, 0, tL);
    button(rR, tR); arrow(rR, 1, tR);
    button(rJ, tJ); arrow(rJ, 2, tJ);
}
void drawMenu() {
    setc(0, 0, 0, 150); fillr(0, 0, outW, outH);
    setc(30, 25, 20); fillr(M.panel.x - 3, M.panel.y - 3, M.panel.w + 6, M.panel.h + 6);
    setc(255, 250, 235); fillr(M.panel.x, M.panel.y, M.panel.w, M.panel.h);
    int sc = M.sc, lx = M.panel.x + M.pad, vcx = M.minus[0].x + M.rh + M.valW / 2;
    drawTextC("SETTINGS", M.panel.x + M.panel.w / 2, M.panel.y + M.pad + M.mu / 2, sc * 3 / 2, 30, 25, 20, false);
    char buf[24];
    for (int i = 0; i < 4; i++) {
        const Row &r = ROWS[i];
        int cy = M.rowY[i] + (M.rh - 4) / 2;
        drawText(r.name, lx, cy - 5 * sc / 2, sc, 30, 25, 20, false);
        button(M.minus[i], false); drawTextC("-", M.minus[i].x + M.rh / 2, cy, sc * 2, 30, 25, 20, false);
        button(M.plus[i], false); drawTextC("+", M.plus[i].x + M.rh / 2, cy, sc * 2, 30, 25, 20, false);
        if (r.kind == 0) snprintf(buf, sizeof buf, "%.1f", *r.v);
        else if (r.kind == 1) snprintf(buf, sizeof buf, "%d%%", (int)lround(*r.v * 100));
        else snprintf(buf, sizeof buf, "%d", (int)lround(*r.v));
        drawTextC(buf, vcx, cy, sc, 30, 25, 20, false);
    }
    int cy = M.rowY[4] + (M.rh - 4) / 2;
    drawText("CREATIVE", lx, cy - 5 * sc / 2, sc, 30, 25, 20, false);
    button(M.toggle, false);
    drawTextC(S.creative ? "ON" : "OFF", M.toggle.x + M.toggle.w / 2, cy, sc * 3 / 2, S.creative ? 40 : 190, S.creative ? 140 : 50, S.creative ? 50 : 40, false);
    button(M.reset, false);
    drawTextC(resetArm ? "TAP AGAIN" : "NEW WORLD", M.reset.x + M.reset.w / 2, M.rowY[5] + (M.rh - 4) / 2, sc * 3 / 2, 190, 50, 40, false);
    button(M.play, false);
    drawTextC("PLAY", M.play.x + M.play.w / 2, M.rowY[6] + (M.rh - 4) / 2, sc * 3 / 2, 30, 25, 20, false);
}
void render() {
    int ts = max(16, (int)lround(max(30.f, min(outW, outH) / 9.f) * S.zoom));
    if (ts != gTs) { gTs = ts; needTex = true; }
    if (needTex) buildTextures();
    SDL_RenderCopy(R, skyTex, nullptr, nullptr);
    float vw = outW / (float)gTs, vh = outH / (float)gTs;
    float cx = max(0.f, min(W - vw, P.x + P.w / 2 - vw / 2));
    float cy = max(0.f, min(H - vh, P.y + P.h / 2 - vh / 2));
    gOx = (int)lround(cx * gTs); gOy = (int)lround(cy * gTs);
    int x0 = max(0, gOx / gTs), x1 = min(W - 1, (gOx + outW) / gTs + 1);
    int y0 = max(0, gOy / gTs), y1 = min(H - 1, (gOy + outH) / gTs + 1);
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++)
            if (world[y][x]) drawBlock(world[y][x], x * gTs - gOx, y * gTs - gOy, gTs);
    int sx = (int)lround(P.x * gTs) - gOx, sy = (int)lround(P.y * gTs) - gOy;
    int pw = (int)lround(P.w * gTs), ph = (int)lround(P.h * gTs), hd = (int)lround(gTs * 0.6), lg = gTs / 2;
    setc(47, 79, 154); fillr(sx, sy + hd, pw, ph - hd - lg);
    setc(59, 51, 64); fillr(sx, sy + ph - lg, pw, lg);
    setc(224, 180, 138); fillr(sx, sy, pw, hd);
    setc(58, 38, 22); fillr(sx, sy, pw, hd * 3 / 10);
    setc(34, 34, 34); fillr(sx + (P.face > 0 ? pw * 6 / 10 : pw * 15 / 100), sy + hd / 2, pw / 5, hd / 5);
    if (hoverX >= 0) { setc(255, 255, 255); framer(hoverX * gTs - gOx, hoverY * gTs - gOy, gTs, gTs, 2); }
    drawHud();
    if (menuOpen) drawMenu();
    SDL_RenderPresent(R);
}

// ---------- ввод ----------
map<long long, int> held;
long long worldFinger = -999;
int lastTx = -1, lastTy = -1;

void openMenu(bool v) {
    menuOpen = v;
    held.clear(); worldFinger = -999; hoverX = -1; resetArm = false;
    if (v) kL = kR = kJ = false;
}
void act(int px, int py) {
    if (px + gOx < 0 || py + gOy < 0) return;
    int x = (px + gOx) / gTs, y = (py + gOy) / gTs;
    if (x >= W || y >= H) return;
    hoverX = x; hoverY = y;
    float dx = x + .5f - (P.x + P.w / 2), dy = y + .5f - (P.y + P.h / 2);
    if (dx * dx + dy * dy > S.reach * S.reach) return;
    int b = world[y][x];
    if (breakMode) {
        if (b != AIR && b != BEDROCK) { inv[b == GRASS ? DIRT : b]++; world[y][x] = AIR; dirty = true; }
    } else if (b == AIR && (inv[selBlock] > 0 || S.creative)) {
        world[y][x] = selBlock;
        if (hitBox(P.x, P.y)) world[y][x] = AIR;
        else { if (!S.creative) inv[selBlock]--; dirty = true; }
    }
}
void changeRow(int i, int d) {
    const Row &r = ROWS[i];
    float v = max(r.mn, min(r.mx, *r.v + d * r.st));
    *r.v = roundf(v * 100.f) / 100.f;
    saveGame();
}
void menuPress(int px, int py) {
    if (!M.panel.has(px, py)) { openMenu(false); return; }
    for (int i = 0; i < 4; i++) {
        if (M.minus[i].has(px, py)) changeRow(i, -1);
        else if (M.plus[i].has(px, py)) changeRow(i, 1);
    }
    if (M.toggle.has(px, py)) { S.creative = !S.creative; saveGame(); }
    if (M.reset.has(px, py)) {
        if (resetArm) { newWorld(); openMenu(false); }
        else { resetArm = true; resetTime = SDL_GetTicks(); }
    }
    if (M.play.has(px, py)) openMenu(false);
}
void press(long long id, int px, int py) {
    if (menuOpen) { menuPress(px, py); return; }
    if (rGear.has(px, py)) { openMenu(true); return; }
    if (rMode.has(px, py)) { breakMode = !breakMode; return; }
    for (int i = 0; i < 4; i++)
        if (rSlot[i].has(px, py)) { selBlock = hotbar[i]; breakMode = false; return; }
    if (rL.has(px, py)) { held[id] = 1; return; }
    if (rR.has(px, py)) { held[id] = 2; return; }
    if (rJ.has(px, py)) { held[id] = 3; return; }
    worldFinger = id;
    act(px, py);
    lastTx = (px + gOx) / gTs; lastTy = (py + gOy) / gTs;
}
void moveTo(long long id, int px, int py) {
    if (menuOpen || id != worldFinger) return;
    int tx = (px + gOx) / gTs, ty = (py + gOy) / gTs;
    if (tx != lastTx || ty != lastTy) { lastTx = tx; lastTy = ty; act(px, py); }
}
void release(long long id) {
    held.erase(id);
    if (id == worldFinger) { worldFinger = -999; hoverX = -1; }
}

bool running = true;
Uint32 lastTicks = 0, lastSave = 0;
float acc = 0;
void frame() {
    SDL_GetWindowSize(win, &winW, &winH);
    SDL_GetRendererOutputSize(R, &outW, &outH);
    layout();
    float sx = outW / (float)max(1, winW), sy = outH / (float)max(1, winH);
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
            case SDL_QUIT: saveGame(); running = false; break;
            case SDL_APP_WILLENTERBACKGROUND: case SDL_APP_TERMINATING: saveGame(); break;
            case SDL_RENDER_TARGETS_RESET: case SDL_RENDER_DEVICE_RESET: needTex = true; break;
            case SDL_KEYDOWN: case SDL_KEYUP: {
                bool d = e.type == SDL_KEYDOWN;
                SDL_Keycode k = e.key.keysym.sym;
                if (k == SDLK_a || k == SDLK_LEFT) kL = d;
                if (k == SDLK_d || k == SDLK_RIGHT) kR = d;
                if (k == SDLK_w || k == SDLK_UP || k == SDLK_SPACE) kJ = d;
                if (d && !e.key.repeat) {
                    if (k == SDLK_b) breakMode = !breakMode;
                    if (k >= SDLK_1 && k <= SDLK_4) { selBlock = hotbar[k - SDLK_1]; breakMode = false; }
                    if (k == SDLK_ESCAPE || k == SDLK_m) openMenu(!menuOpen);
                }
                break;
            }
            case SDL_MOUSEBUTTONDOWN:
                if (e.button.which != SDL_TOUCH_MOUSEID && e.button.button == SDL_BUTTON_LEFT) press(0, (int)(e.button.x * sx), (int)(e.button.y * sy));
                break;
            case SDL_MOUSEBUTTONUP:
                if (e.button.which != SDL_TOUCH_MOUSEID && e.button.button == SDL_BUTTON_LEFT) release(0);
                break;
            case SDL_MOUSEMOTION:
                if (e.motion.which != SDL_TOUCH_MOUSEID && (e.motion.state & SDL_BUTTON_LMASK)) moveTo(0, (int)(e.motion.x * sx), (int)(e.motion.y * sy));
                break;
            case SDL_FINGERDOWN: press((long long)e.tfinger.fingerId + 1, (int)(e.tfinger.x * outW), (int)(e.tfinger.y * outH)); break;
            case SDL_FINGERMOTION: moveTo((long long)e.tfinger.fingerId + 1, (int)(e.tfinger.x * outW), (int)(e.tfinger.y * outH)); break;
            case SDL_FINGERUP: release((long long)e.tfinger.fingerId + 1); break;
        }
    }
    tL = tR = tJ = false;
    for (auto &kv : held) { if (kv.second == 1) tL = true; if (kv.second == 2) tR = true; if (kv.second == 3) tJ = true; }
    Uint32 now = SDL_GetTicks();
    float dt = min((now - lastTicks) / 1000.f, 0.1f);
    lastTicks = now;
    if (resetArm && now - resetTime > 2500) resetArm = false;
    if (!menuOpen) {  // фиксированный шаг физики
        acc += dt;
        int n = 0;
        while (acc >= STEP && n < 12) { step(STEP); acc -= STEP; n++; }
        if (n == 12) acc = 0;
    } else acc = 0;
    if (dirty && now - lastSave > 8000) { saveGame(); lastSave = now; }
    render();
#ifndef __EMSCRIPTEN__
    SDL_Delay(1);  // не грузим процессор, если vsync недоступен
#endif
}

int main(int, char **) {
    srand((unsigned)time(nullptr));
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    if (SDL_Init(SDL_INIT_VIDEO) != 0) return 1;
    win = SDL_CreateWindow("MiniCraft", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 960, 540,
                           SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!win) return 1;
    R = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_TARGETTEXTURE);
    if (!R) return 1;
    SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_BLEND);
    char *pp = SDL_GetPrefPath("minicraft", "game");
    if (pp) { savePath = string(pp) + "save.bin"; SDL_free(pp); }
    generate();
    resetPlayer();
    if (!loadGame()) { generate(); resetPlayer(); }
    lastTicks = lastSave = SDL_GetTicks();
#ifdef __EMSCRIPTEN__
    emscripten_set_main_loop(frame, 0, 1);
#else
    while (running) frame();
#endif
    SDL_DestroyTexture(atlas);
    SDL_DestroyTexture(skyTex);
    SDL_DestroyRenderer(R);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
