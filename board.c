// Quadro: varios prints lado a lado numa area livre. Ver board.h.
// Cada quadro tem uma pasta em prints\q-<chave> com as imagens e um quadro.txt; tudo e gravado ali primeiro e depois
// enviado ao Notion (3 s sem mexer, ou ao fechar). O que nao foi enviado fica com pendente=1 e vai depois.

#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <commctrl.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
#include <math.h>
#include "board.h"
#include "notion.h"
#include "prints.h"
#include "pix.h"

#define WM_BLIST  (WM_APP + 1)
#define WM_BDOWN  (WM_APP + 2)
#define WM_BSAVED (WM_APP + 3)
#define WM_BPAGE  (WM_APP + 4)
#define WM_NAMEEND (WM_APP + 5)
#define T_SAVE 1
#define T_SHARP 2
#define GAP 16                                             // espaco entre prints, em pixels da imagem
#define MAX_UNDO 60

int WINAPI GdipCreateBitmapFromFile(const WCHAR *, void **);
int WINAPI GdipCreateBitmapFromHBITMAP(HBITMAP, HPALETTE, void **);
int WINAPI GdipGetImageWidth(void *, UINT *);
int WINAPI GdipGetImageHeight(void *, UINT *);
int WINAPI GdipDisposeImage(void *);
int WINAPI GdipCreateFromHDC(HDC, void **);
int WINAPI GdipDeleteGraphics(void *);
int WINAPI GdipSetInterpolationMode(void *, int);
int WINAPI GdipSetPixelOffsetMode(void *, int);
int WINAPI GdipDrawImageRectI(void *, void *, int, int, int, int);
typedef struct { float x, y; } PtF;
int WINAPI GdipSetSmoothingMode(void *, int);
int WINAPI GdipCreatePen1(DWORD argb, float w, int unit, void **);
int WINAPI GdipSetPenLineCap197819(void *, int, int, int);
int WINAPI GdipSetPenLineJoin(void *, int);
int WINAPI GdipDrawLines(void *, void *, const PtF *, int);
int WINAPI GdipDrawCurve(void *, void *, const PtF *, int);
int WINAPI GdipDeletePen(void *);

typedef struct {
    WCHAR id[40], file[64]; int x, y, w, h, z; BOOL gone, dirty;
    int st;                                                // 0 falta baixar, 1 baixando, 2 no PC, 3 erro
    char *url; HBITMAP bmp, sc; int bw, bh, sw, sh;        // sc: copia ja no tamanho da tela
} Part;
// Risco da caneta. Preso a um print (part >= 0): pontos e grossura em 1/10000 da largura dele, para acompanhar mover e
// redimensionar. Solto (part = -1): em 1/10 de pixel da area. Nunca sai da lista, so fica "gone" (desfazer traz de volta).
typedef struct { int part, w, n; COLORREF c; BYTE a; BOOL gone; POINT *pt; } Stroke;
#define MAX_INK 120000                                     // letras: o Notion aceita 100 pedacos de 1800 num bloco
typedef struct { int x, y, w, h, z; BOOL gone; } Pose;
typedef struct { int n, ns; BYTE *sg; Pose p[N_MAX_PARTS]; } Undo;
typedef struct Board {
    int serial, n, rev, nadd, fails; Part p[N_MAX_PARTS];
    WCHAR dir[MAX_PATH], page[40], comp[40], name[N_MAX_CAPTION], add[8][MAX_PATH];
    BOOL dirty, renamed, saving, syncing, deleted;
    Stroke *s; int ns; WCHAR inkId[40];
    struct Board *next;
} Board;

static HINSTANCE g_hinst; static HWND g_msg, g_w, g_ren; static WCHAR g_root[MAX_PATH], g_cfg[MAX_PATH], g_st[160];
static BOOL g_err; static Board *g_all, *g_b; static int g_serial, g_dpi = 96, g_sel = -1, g_hot = -1;
static Undo *g_undo; static int g_nu;
static double g_z = 1, g_ox, g_oy; static BOOL g_quick;
static HFONT g_font, g_bold, g_small; static HBRUSH g_br; static WNDPROC g_renOld;
enum { T_NONE, T_PEN, T_MARK, T_ERASE }; static int g_tool, g_width = 1, g_col[2] = { 0, 5 };   // cor da caneta e do marca-texto
static const COLORREF COLORS[6] = { RGB(224, 32, 32), RGB(21, 101, 224), RGB(30, 158, 58), RGB(20, 20, 20), RGB(255, 255, 255), RGB(255, 212, 0) };
typedef struct { double x, y; } PtD; static PtD *g_live; static int g_nl, g_capl;      // risco sendo feito, em pixels da area
enum { D_NONE, D_MOVE, D_SIZE, D_PAN, D_PEN, D_ERASE }; static int g_drag, g_corner; static BOOL g_moved; static POINT g_down; static Pose g_from; static double g_fox, g_foy;

#define S(v) MulDiv(v, g_dpi, 96)
#define TOP S(52)
#define BOT S(30)
static void Paint(HDC dc, const RECT *full);
static void StartSave(Board *b);
static void Redraw(void) { if (g_w) InvalidateRect(g_w, NULL, FALSE); }
static void Status(Board *b, BOOL err, const WCHAR *t) { if (b != g_b) return; g_err = err; wcsncpy(g_st, t, 159); Redraw(); }
static const WCHAR *KeyOf(const Board *b) { return wcsrchr(b->dir, L'\\') + 1; }
static void PathOf(const Board *b, const WCHAR *f, WCHAR *out) { _snwprintf(out, MAX_PATH, L"%s\\%s", b->dir, f); }
static BOOL Exists(const WCHAR *f) { return GetFileAttributesW(f) != INVALID_FILE_ATTRIBUTES; }

// ---------------------------------------------------------------- riscos <-> texto: "riscos1;" e depois chave|cor|opacidade|grossura|x y dx dy...;
enum { K_FILE, K_INDEX };                                  // chave do print: nome do arquivo (copia no PC) ou "p<n>" (envio)
static WCHAR *InkText(const Board *b, int mode, int only) { // malloc; NULL = nenhum risco. only >= 0: so os daquele print
    size_t cap = 256, k = 0; int any = 0; WCHAR *o = malloc(cap * sizeof(WCHAR)); wcscpy(o, L"riscos1;"); k = 8;
    for (int i = 0; i < b->ns; i++) { const Stroke *s = &b->s[i]; if (s->gone || (s->part >= 0 && b->p[s->part].gone) || (only >= 0 && s->part != only)) continue;
        if (k + 160 + (size_t)s->n * 26 > cap) { cap = (k + 160 + (size_t)s->n * 26) * 2; o = realloc(o, cap * sizeof(WCHAR)); }
        if (s->part < 0) k += swprintf(o + k, cap - k, L"-"); else if (mode == K_FILE) k += swprintf(o + k, cap - k, L"f%ls", b->p[s->part].file); else k += swprintf(o + k, cap - k, L"p%d", s->part);
        k += swprintf(o + k, cap - k, L"|%06x|%d|%d|", (unsigned)s->c, s->a, s->w); int px = 0, py = 0;
        for (int j = 0; j < s->n; j++) { k += swprintf(o + k, cap - k, j ? L" %d %d" : L"%d %d", s->pt[j].x - px, s->pt[j].y - py); px = s->pt[j].x; py = s->pt[j].y; }
        o[k++] = L';'; o[k] = 0; any++; }
    if (!any) { free(o); return NULL; }
    return o;
}
static int KeyFile(const WCHAR *k, const void *v) { const Board *b = v; for (int i = 0; i < b->n; i++) if (k[0] == L'f' && !wcscmp(b->p[i].file, k + 1)) return i; return -2; }
static int KeyIndex(const WCHAR *k, const void *v) { (void)v; return k[0] == L'p' ? _wtoi(k + 1) : -2; }
static int KeyId(const WCHAR *k, const void *v) {
    const Board *b = v; for (int i = 0; i < b->n; i++) { WCHAR id[40]; wcscpy(id, b->p[i].id); Notion_NormId(id); if (k[0] == L'#' && id[0] && !wcscmp(id, k + 1)) return i; } return -2;
}
static int InkParse(const WCHAR *t, int (*who)(const WCHAR *, const void *), const void *ctx, Stroke **out) {
    int n = 0, cap = 0; Stroke *v = NULL; *out = NULL; if (!t || wcsncmp(t, L"riscos1;", 8)) return 0;
    for (t += 8; *t;) {
        const WCHAR *e = wcschr(t, L';'), *bar = wcschr(t, L'|'); if (!e) break;
        WCHAR key[80]; unsigned c; int a, w, used = 0;
        if (bar && bar < e && bar - t < 79 && swscanf(bar, L"|%x|%d|%d|%n", &c, &a, &w, &used) == 3 && used) {
            wcsncpy(key, t, bar - t); key[bar - t] = 0; int part = key[0] == L'-' ? -1 : who(key, ctx);
            if (part > -2 && part < N_MAX_PARTS) {
                Stroke s = { part, w, 0, (COLORREF)(c & 0xFFFFFF), (BYTE)a, FALSE, NULL }; const WCHAR *q = bar + used; int m = 0, x = 0, y = 0;
                for (const WCHAR *z = q; z < e; z++) m += *z == L' '; s.pt = malloc((m / 2 + 1) * sizeof(POINT));
                while (q < e && s.n <= m / 2) { WCHAR *f; long dx = wcstol(q, &f, 10); if (f == q || f >= e) break; q = f; long dy = wcstol(q, &f, 10); if (f == q || f > e) break; q = f; x += dx; y += dy; s.pt[s.n].x = x; s.pt[s.n++].y = y; }
                if (s.n) { if (n == cap) { cap = cap * 2 + 16; v = realloc(v, cap * sizeof *v); } v[n++] = s; } else free(s.pt);
            }
        }
        t = e + 1;
    }
    *out = v; return n;
}
static void InkFree(Stroke *s, int n) { for (int i = 0; i < n; i++) free(s[i].pt); free(s); }

// ---------------------------------------------------------------- copia no PC
static void SaveLocal(Board *b) {
    WCHAR f[MAX_PATH], t[MAX_PATH]; PathOf(b, L"quadro.txt", f); PathOf(b, L"quadro.tmp", t);
    FILE *o = _wfopen(t, L"w, ccs=UTF-8"); if (!o) return;
    fwprintf(o, L"pagina=%ls\nimagem=%ls\npendente=%d\nrenomeado=%d\nnome=%ls\nriscos=%ls\n", b->page, b->comp, b->dirty, b->renamed, b->name, b->inkId);
    for (int i = 0; i < b->n; i++) { Part *p = &b->p[i]; if (p->gone && !p->id[0]) continue;
        fwprintf(o, L"p|%d|%d|%d|%d|%d|%d|%d|%ls|%ls\n", p->x, p->y, p->w, p->h, p->z, p->gone, p->dirty, p->file[0] ? p->file : L"-", p->id[0] ? p->id : L"-"); }
    if (!fclose(o)) MoveFileExW(t, f, MOVEFILE_REPLACE_EXISTING);
    WCHAR *ink = InkText(b, K_FILE, -1); PathOf(b, L"riscos.txt", f);
    if (!ink) DeleteFileW(f); else if ((o = _wfopen(t, L"wb")) != NULL) { for (WCHAR *c = ink; *c; c++) fputc((char)*c, o); if (!fclose(o)) MoveFileExW(t, f, MOVEFILE_REPLACE_EXISTING); }   // so ASCII
    free(ink);
}
static Board *NewBoard(void) { Board *b = calloc(1, sizeof *b); b->serial = ++g_serial; b->next = g_all; g_all = b; return b; }
static Board *LoadLocal(const WCHAR *dir) {
    WCHAR f[MAX_PATH], l[600]; _snwprintf(f, MAX_PATH, L"%s\\quadro.txt", dir);
    FILE *in = _wfopen(f, L"r, ccs=UTF-8"); if (!in) return NULL;
    Board *b = NewBoard(); wcscpy(b->dir, dir);
    while (fgetws(l, 600, in)) {
        l[wcscspn(l, L"\r\n")] = 0;
        if (!wcsncmp(l, L"pagina=", 7)) wcsncpy(b->page, l + 7, 39);
        else if (!wcsncmp(l, L"imagem=", 7)) wcsncpy(b->comp, l + 7, 39);
        else if (!wcsncmp(l, L"pendente=", 9)) b->dirty = l[9] == L'1';
        else if (!wcsncmp(l, L"renomeado=", 10)) b->renamed = l[10] == L'1';
        else if (!wcsncmp(l, L"riscos=", 7)) wcsncpy(b->inkId, l + 7, 39);
        else if (!wcsncmp(l, L"nome=", 5)) wcsncpy(b->name, l + 5, N_MAX_CAPTION - 1);
        else if (!wcsncmp(l, L"p|", 2) && b->n < N_MAX_PARTS) {
            Part *p = &b->p[b->n]; ZeroMemory(p, sizeof *p);
            if (swscanf(l, L"p|%d|%d|%d|%d|%d|%d|%d|%63l[^|]|%39ls", &p->x, &p->y, &p->w, &p->h, &p->z, &p->gone, &p->dirty, p->file, p->id) != 9) continue;
            if (!wcscmp(p->id, L"-")) p->id[0] = 0;
            PathOf(b, p->file, f); p->st = Exists(f) ? 2 : 0;
            if (p->st == 2 || p->id[0]) b->n++;
        }
    }
    fclose(in); PathOf(b, L"riscos.txt", f); int len = 0; BYTE *d = Prints_ReadFile(f, &len);
    if (d) { WCHAR *t = malloc((len + 1) * sizeof(WCHAR)); for (int i = 0; i < len; i++) t[i] = d[i]; t[len] = 0; b->ns = InkParse(t, KeyFile, b, &b->s); free(t); free(d); }
    return b;
}
static void EachDir(BOOL (*cb)(const WCHAR *dir, void *), void *ctx) {
    WCHAR pat[MAX_PATH], d[MAX_PATH]; WIN32_FIND_DATAW fd; _snwprintf(pat, MAX_PATH, L"%s\\q-*", g_root);
    HANDLE h = FindFirstFileW(pat, &fd); if (h == INVALID_HANDLE_VALUE) return;
    do if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { _snwprintf(d, MAX_PATH, L"%s\\%s", g_root, fd.cFileName); if (cb(d, ctx)) break; } while (FindNextFileW(h, &fd));
    FindClose(h);
}
static Board *InMemory(const WCHAR *page, const WCHAR *key) {
    for (Board *b = g_all; b; b = b->next) if ((page && page[0] && !wcscmp(b->page, page)) || (key && key[0] && !wcscmp(KeyOf(b), key))) return b;
    return NULL;
}
static void Unlink(Board *b) { for (Board **q = &g_all; *q; q = &(*q)->next) if (*q == b) { *q = b->next; break; } }
static void DropBitmaps(Board *b) { for (int i = 0; i < b->n; i++) { Part *p = &b->p[i]; if (p->bmp) DeleteObject(p->bmp); if (p->sc) DeleteObject(p->sc); p->bmp = p->sc = NULL; p->sw = 0; } }
static void FreeBoard(Board *b) { Unlink(b); DropBitmaps(b); for (int i = 0; i < b->n; i++) free(b->p[i].url); InkFree(b->s, b->ns); free(b); }
static void RemoveFolder(const WCHAR *dir) {               // so as pastas q-* que este arquivo cria
    WCHAR pat[MAX_PATH], f[MAX_PATH]; WIN32_FIND_DATAW fd; _snwprintf(pat, MAX_PATH, L"%s\\*.*", dir);
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) { do if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) { _snwprintf(f, MAX_PATH, L"%s\\%s", dir, fd.cFileName); DeleteFileW(f); } while (FindNextFileW(h, &fd)); FindClose(h); }
    RemoveDirectoryW(dir);
}
typedef struct { const WCHAR *page, *key; Board *b; } FindCtx;
static BOOL FindDirCb(const WCHAR *dir, void *v) {
    FindCtx *c = v; if (InMemory(NULL, wcsrchr(dir, L'\\') + 1)) return FALSE;
    Board *b = LoadLocal(dir); if (!b) return FALSE;
    if ((c->page && c->page[0] && !wcscmp(b->page, c->page)) || (c->key && c->key[0] && !wcscmp(KeyOf(b), c->key))) { c->b = b; return TRUE; }
    FreeBoard(b); return FALSE;
}
static Board *Get(const WCHAR *page, const WCHAR *key) {
    Board *b = InMemory(page, key); if (b) return b;
    FindCtx c = { page, key, NULL }; if ((page && page[0]) || (key && key[0])) EachDir(FindDirCb, &c);
    return c.b;
}
static int Alive(const Board *b) { int k = 0; for (int i = 0; i < b->n; i++) k += !b->p[i].gone; for (int i = 0; i < b->ns; i++) k += !b->s[i].gone && b->s[i].part < 0; return k; }
static void MaybeFree(Board *b) { if (b != g_b && !b->saving && !b->syncing && !b->dirty) FreeBoard(b); }

// ---------------------------------------------------------------- imagens
static HBITMAP Dib(int w, int h, int bits, HDC dc) {
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), w, h, 1, (WORD)bits, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } }; void *px;
    return CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &px, NULL, 0);
}
static void DrawFile(HDC dc, void *img, int x, int y, int w, int h) {
    void *g = NULL; if (GdipCreateFromHDC(dc, &g) || !g) return;
    GdipSetInterpolationMode(g, 7); GdipSetPixelOffsetMode(g, 4); GdipDrawImageRectI(g, img, x, y, w, h); GdipDeleteGraphics(g);
}
static HBITMAP LoadBmp(const WCHAR *file, int *w, int *h) {
    void *img = NULL; UINT iw = 0, ih = 0; if (GdipCreateBitmapFromFile(file, &img) || !img) return NULL;
    GdipGetImageWidth(img, &iw); GdipGetImageHeight(img, &ih);
    HDC dc = CreateCompatibleDC(NULL); HBITMAP b = iw && ih ? Dib(iw, ih, 32, dc) : NULL;
    if (b) { HGDIOBJ o = SelectObject(dc, b); PatBlt(dc, 0, 0, iw, ih, WHITENESS); DrawFile(dc, img, 0, 0, iw, ih); GdiFlush(); SelectObject(dc, o); }
    DeleteDC(dc); GdipDisposeImage(img); *w = iw; *h = ih; return b;
}
static void LoadPart(Board *b, Part *p) {
    if (p->bmp || p->gone || p->st != 2) return;
    WCHAR f[MAX_PATH]; PathOf(b, p->file, f); p->bmp = LoadBmp(f, &p->bw, &p->bh); if (!p->bmp) p->st = 3;
}
static int ByZ(const void *a, const void *b) { const NBoardPart *x = *(NBoardPart *const *)a, *y = *(NBoardPart *const *)b; return x->z - y->z; }
static void DrawLine(void *g, const PtF *p, int n, float w, COLORREF c, BYTE a) {
    void *pen = NULL; if (w < 1) w = 1;
    if (GdipCreatePen1((DWORD)a << 24 | GetRValue(c) << 16 | GetGValue(c) << 8 | GetBValue(c), w, 2, &pen) || !pen) return;
    GdipSetPenLineCap197819(pen, 2, 2, 0); GdipSetPenLineJoin(pen, 2);
    if (n == 1) { PtF d[2] = { p[0], { p[0].x + .1f, p[0].y } }; GdipDrawLines(g, pen, d, 2); } else if (n == 2) GdipDrawLines(g, pen, p, 2); else GdipDrawCurve(g, pen, p, n);
    GdipDeletePen(pen);
}
static void *InkGraphics(HDC dc) { void *g = NULL; if (GdipCreateFromHDC(dc, &g) || !g) return NULL; GdipSetSmoothingMode(g, 4); GdipSetPixelOffsetMode(g, 4); return g; }
static void DrawInk(HDC dc, const Stroke *s, int n, int part, double ox, double oy, double k) {   // riscos do print "part" (-1 = soltos)
    void *g = NULL;
    for (int i = 0; i < n; i++) { if (s[i].gone || s[i].part != part) continue;
        if (!g && !(g = InkGraphics(dc))) return;
        PtF *p = malloc(s[i].n * sizeof *p); for (int j = 0; j < s[i].n; j++) { p[j].x = (float)(ox + s[i].pt[j].x * k); p[j].y = (float)(oy + s[i].pt[j].y * k); }
        DrawLine(g, p, s[i].n, (float)(s[i].w * k), s[i].c, s[i].a); free(p); }
    if (g) GdipDeleteGraphics(g);
}
static void Grow(int *l, int *t, int *r, int *b, BOOL *any, int x0, int y0, int x1, int y1) {
    if (!*any || x0 < *l) *l = x0;
    if (!*any || y0 < *t) *t = y0;
    if (!*any || x1 > *r) *r = x1;
    if (!*any || y1 > *b) *b = y1;
    *any = TRUE;
}
static void InkBounds(const Stroke *s, int *l, int *t, int *r, int *b, BOOL *any) {               // risco solto
    int m = s->w / 20 + 1; for (int j = 0; j < s->n; j++) Grow(l, t, r, b, any, s->pt[j].x / 10 - m, s->pt[j].y / 10 - m, s->pt[j].x / 10 + m, s->pt[j].y / 10 + m);
}
// Junta os prints e os riscos num bitmap de fundo branco. Usa so os arquivos: pode rodar em outra thread.
static HBITMAP Compose(NBoard *nb, double limit, int *W, int *H) {
    NBoardPart *v[N_MAX_PARTS]; int k = 0, l = 0, t = 0, r = 400, b = 240; BOOL any = FALSE;
    Stroke *ink; int ni = InkParse(nb->ink, KeyIndex, NULL, &ink);
    for (int i = 0; i < nb->n; i++) { NBoardPart *p = &nb->p[i]; if (p->gone) continue; v[k++] = p; Grow(&l, &t, &r, &b, &any, p->x, p->y, p->x + p->w, p->y + p->h); }
    for (int i = 0; i < ni; i++) if (ink[i].part < 0) InkBounds(&ink[i], &l, &t, &r, &b, &any);
    qsort(v, k, sizeof *v, ByZ); l -= 12; t -= 12; r += 12; b += 12;
    double s = 1, big = r - l > b - t ? r - l : b - t; if (big > limit) s = limit / big;
    *W = (int)((r - l) * s); *H = (int)((b - t) * s); if (*W < 1) *W = 1; if (*H < 1) *H = 1;
    HDC dc = CreateCompatibleDC(NULL); HBITMAP bm = Dib(*W, *H, 24, dc); if (!bm) { DeleteDC(dc); InkFree(ink, ni); return NULL; }
    HGDIOBJ o = SelectObject(dc, bm); PatBlt(dc, 0, 0, *W, *H, WHITENESS);
    for (int i = 0; i < k; i++) { void *img = NULL; if (GdipCreateBitmapFromFile(v[i]->file, &img) || !img) continue;
        int x = (int)floor((v[i]->x - l) * s + .5), y = (int)floor((v[i]->y - t) * s + .5), w = (int)(v[i]->w * s + .5), h = (int)(v[i]->h * s + .5);
        DrawFile(dc, img, x, y, w < 1 ? 1 : w, h < 1 ? 1 : h); GdipDisposeImage(img); DrawInk(dc, ink, ni, (int)(v[i] - nb->p), x, y, w / 10000.0); }
    DrawInk(dc, ink, ni, -1, -l * s, -t * s, s / 10); InkFree(ink, ni);
    GdiFlush(); SelectObject(dc, o); DeleteDC(dc); return bm;
}
static BYTE *RenderJob(NBoard *nb, int *len) {             // miniatura do conjunto: ate 4,5 MB (limite do Notion gratuito: 5 MB)
    for (double lim = 4000; lim > 300; lim *= .7) {
        int w, h; HBITMAP bm = Compose(nb, lim, &w, &h); if (!bm) continue;
        BYTE *d = Prints_EncodePng(bm, len); DeleteObject(bm);
        if (d && *len < 4500000) return d;
        free(d);
    }
    return NULL;
}
static void FreeJob(NBoard *j) { free(j->ink); free(j); }
static void FillJob(Board *b, NBoard *j, int only) {       // only >= 0: riscos so daquele print
    j->n = b->n; j->ink = InkText(b, K_INDEX, only); wcscpy(j->inkId, b->inkId);
    for (int i = 0; i < b->n; i++) { Part *p = &b->p[i]; NBoardPart *q = &j->p[i];
        wcscpy(q->id, p->id); PathOf(b, p->file, q->file); q->x = p->x; q->y = p->y; q->w = p->w; q->h = p->h; q->z = p->z; q->gone = p->gone; q->dirty = p->dirty; }
}

// ---------------------------------------------------------------- salvar
static void SaveSoon(int ms) { SetTimer(g_msg, T_SAVE, ms, NULL); }
static void Changed(Board *b) { b->rev++; b->dirty = TRUE; SaveLocal(b); Status(b, FALSE, L"Salvando..."); SaveSoon(3000); }
static void StartSave(Board *b) {
    if (b->saving || !b->dirty || b->deleted) return;
    if (!Notion_Enabled()) { Status(b, TRUE, L"Salvo só neste PC (sem token do Notion)"); return; }
    if (!b->page[0] && !Alive(b)) return;                  // quadro novo ainda vazio
    NBoard *j = calloc(1, sizeof *j); FillJob(b, j, -1); j->rev = b->rev; j->renamed = b->renamed;
    wcscpy(j->page, b->page); wcscpy(j->comp, b->comp); wcscpy(j->name, b->name); wcscpy(j->prints, Prints_PageId()); PathOf(b, L"conjunto.png", j->compFile);
    BOOL all = TRUE; for (int i = 0; i < b->n; i++) { if (!b->p[i].gone && b->p[i].st != 2) all = FALSE; b->p[i].dirty = FALSE; }
    j->render = all ? RenderJob : NULL; b->renamed = FALSE; b->saving = TRUE;
    Notion_BoardSaveAsync(g_msg, WM_BSAVED, j, b->serial);
}
static Board *BySerial(int s) { for (Board *b = g_all; b; b = b->next) if (b->serial == s) return b; return NULL; }
static void Forget(Board *b) {                             // excluido: some a pagina no Notion e a pasta no PC
    if (b->page[0]) Notion_PageOpAsync(g_msg, WM_BPAGE, NPAGE_ARCHIVE, b->page, L"", 0);
    if (b == g_b) { g_b = NULL; if (g_w) DestroyWindow(g_w); }
    RemoveFolder(b->dir); FreeBoard(b);
}
static void OnSaved(NBoard *j, Board *b) {
    b->saving = FALSE; wcscpy(b->page, j->page); wcscpy(b->comp, j->comp); wcscpy(b->inkId, j->inkId);
    for (int i = 0; i < j->n; i++) { wcscpy(b->p[i].id, j->p[i].id); if (j->p[i].dirty) b->p[i].dirty = TRUE; }
    if (j->renamed) b->renamed = TRUE;
    if (b->deleted) {
        if (b->comp[0]) { NPrintOp *o = calloc(1, sizeof *o); o->op = NPRINT_DELETE; wcscpy(o->id, b->comp); Notion_PrintOpAsync(g_msg, WM_BPAGE, o, 0); }
        FreeJob(j); Forget(b); return;
    }
    if (j->ok && b->rev == j->rev) b->dirty = FALSE;
    SaveLocal(b);
    Prints_SetBoard(KeyOf(b), b->page, b->comp, b->name, j->compFile, !j->ok);
    if (j->ok) { SYSTEMTIME t; GetLocalTime(&t); WCHAR m[96]; _snwprintf(m, 96, L"Salvo no Notion às %02d:%02d", t.wHour, t.wMinute); if (!b->dirty) Status(b, FALSE, m); }
    else { WCHAR m[160]; _snwprintf(m, 160, L"Salvo neste PC; o Notion fica para depois · %s", j->msg); Status(b, TRUE, m); }
    b->fails = j->ok ? 0 : b->fails + 1;                   // sem rede: tenta em 20 s, 40 s... ate 5 min
    if (b->dirty) SaveSoon(j->ok ? 1500 : b->fails > 4 ? 300000 : 10000 << b->fails);
    FreeJob(j); MaybeFree(b);
}

// ---------------------------------------------------------------- posicoes
static RECT PartRect(const Part *p) {
    RECT r; r.left = (int)((p->x - g_ox) * g_z + (p->x >= g_ox ? .5 : -.5)); r.top = TOP + (int)((p->y - g_oy) * g_z + (p->y >= g_oy ? .5 : -.5));
    int w = (int)(p->w * g_z + .5), h = (int)(p->h * g_z + .5); r.right = r.left + (w < 1 ? 1 : w); r.bottom = r.top + (h < 1 ? 1 : h); return r;
}
static BOOL Bounds(Board *b, int *l, int *t, int *r, int *bt) {
    BOOL any = FALSE;
    for (int i = 0; i < b->n; i++) { Part *p = &b->p[i]; if (!p->gone && p->w > 0) Grow(l, t, r, bt, &any, p->x, p->y, p->x + p->w, p->y + p->h); }
    for (int i = 0; i < b->ns; i++) if (!b->s[i].gone && b->s[i].part < 0) InkBounds(&b->s[i], l, t, r, bt, &any);
    return any;
}
static void FitView(BOOL onlyShrink) {                     // enquadra tudo, sem ampliar alem de 100%
    int l = 0, t = 0, r = 0, b = 0; if (!g_w || !g_b) return;
    RECT c; GetClientRect(g_w, &c); double cw = c.right, ch = c.bottom - TOP - BOT, m = S(24);
    if (!Bounds(g_b, &l, &t, &r, &b)) { g_z = 1; g_ox = g_oy = -m; Redraw(); return; }
    double z = (cw - 2 * m) / (r - l), z2 = (ch - 2 * m) / (b - t); if (z2 < z) z = z2; if (z > 1) z = 1; if (z < .05) z = .05;
    if (onlyShrink && g_z < z) z = g_z;
    g_z = z; g_ox = l - (cw - (r - l) * z) / 2 / z; g_oy = t - (ch - (b - t) * z) / 2 / z; Redraw();
}
static int TopZ(Board *b) { int z = 0; for (int i = 0; i < b->n; i++) if (!b->p[i].gone && b->p[i].z > z) z = b->p[i].z; return z; }
static void Place(Board *b, Part *n) {                     // ao lado do ultimo (ou do escolhido); se ja houver algo ali, no fim da fila
    Part *a = NULL; if (b == g_b && g_sel >= 0) a = &b->p[g_sel];
    for (int i = b->n - 1; i >= 0 && !a; i--) if (!b->p[i].gone && &b->p[i] != n && b->p[i].w > 0) a = &b->p[i];
    n->x = n->y = 0; if (!a) return;
    n->x = a->x + a->w + GAP; n->y = a->y;
    for (int i = 0; i < b->n; i++) { Part *q = &b->p[i]; if (q == n || q->gone) continue;
        if (n->x < q->x + q->w && q->x < n->x + n->w && n->y < q->y + q->h && q->y < n->y + n->h) {
            int l = 0, t = 0, r = 0, bt = 0, w = n->w; n->w = 0; Bounds(b, &l, &t, &r, &bt); n->w = w; n->x = r + GAP; break; } }
}
static void ClearUndo(void) { while (g_nu) free(g_undo[--g_nu].sg); }
static void PushUndo(void) {
    if (!g_undo) g_undo = malloc(MAX_UNDO * sizeof(Undo));
    if (g_nu == MAX_UNDO) { free(g_undo[0].sg); memmove(g_undo, g_undo + 1, (MAX_UNDO - 1) * sizeof(Undo)); g_nu--; }
    Undo *u = &g_undo[g_nu++]; u->n = g_b->n; u->ns = g_b->ns; u->sg = malloc(u->ns + 1);
    for (int i = 0; i < g_b->ns; i++) u->sg[i] = (BYTE)g_b->s[i].gone;
    for (int i = 0; i < g_b->n; i++) { Part *p = &g_b->p[i]; u->p[i] = (Pose){ p->x, p->y, p->w, p->h, p->z, p->gone }; }
}
static void DoUndo(void) {
    if (!g_b || !g_nu) { Status(g_b, FALSE, L"Nada para desfazer"); return; }
    Undo *u = &g_undo[--g_nu];
    for (int i = 0; i < g_b->n; i++) { Part *p = &g_b->p[i];
        if (i >= u->n) { if (!p->gone) p->gone = p->dirty = TRUE; continue; }
        Pose *q = &u->p[i]; if (p->x == q->x && p->y == q->y && p->w == q->w && p->h == q->h && p->z == q->z && p->gone == q->gone) continue;
        p->x = q->x; p->y = q->y; p->w = q->w; p->h = q->h; p->z = q->z; p->gone = q->gone; p->dirty = TRUE; LoadPart(g_b, p); }
    for (int i = 0; i < g_b->ns; i++) g_b->s[i].gone = i >= u->ns || u->sg[i];
    free(u->sg); g_sel = -1; Changed(g_b); Redraw();
}
static BOOL AddBytes(Board *b, const BYTE *d, int len) {
    if (b->n >= N_MAX_PARTS) { Status(b, TRUE, L"Este quadro já tem 60 prints: abra outro"); return FALSE; }
    Part *p = &b->p[b->n]; ZeroMemory(p, sizeof *p); WCHAR f[MAX_PATH]; static int seq;
    _snwprintf(p->file, 64, L"%llx-%d.%s", (unsigned long long)GetTickCount64(), ++seq, Prints_ExtOf(d, len)); PathOf(b, p->file, f);
    FILE *o = _wfopen(f, L"wb"); BOOL ok = o && fwrite(d, 1, len, o) == (size_t)len; if (o) ok = !fclose(o) && ok;
    if (ok) { p->st = 2; p->bmp = LoadBmp(f, &p->bw, &p->bh); }
    if (!ok || !p->bmp) { DeleteFileW(f); Status(b, TRUE, L"Não consegui abrir essa imagem"); return FALSE; }
    if (b == g_b) PushUndo();
    p->w = p->bw; p->h = p->bh; p->z = TopZ(b) + 1; b->n++; Place(b, p);
    if (b == g_b) {
        g_sel = g_tool ? -1 : b->n - 1; RECT c, r = PartRect(p); GetClientRect(g_w, &c);
        if (r.left < 0 || r.top < TOP || r.right > c.right || r.bottom > c.bottom - BOT) FitView(TRUE);
    }
    Changed(b); return TRUE;
}
static void AddFile(Board *b, const WCHAR *f) { int n = 0; BYTE *d = Prints_ReadFile(f, &n); if (d) AddBytes(b, d, n); else Status(b, TRUE, L"Não consegui abrir essa imagem"); free(d); }
static BOOL Busy(void) { if (g_b && g_b->syncing) { Status(g_b, FALSE, L"Abrindo o quadro, só um instante..."); return TRUE; } return !g_b; }
static void Paste(void) {
    if (Busy()) return;
    int n = 0; BYTE *d = Prints_ClipImage(g_w, &n);
    if (d) AddBytes(g_b, d, n); else Status(g_b, TRUE, L"Não há imagem copiada (tire um print com Win+Shift+S)");
    free(d);
}
static void CopyJob(NBoard *j, const WCHAR *msg) {         // DIB (qualquer programa) + PNG (navegadores)
    HCURSOR c = SetCursor(LoadCursorW(NULL, IDC_WAIT)); int w, h, n = 0; HBITMAP bm = Compose(j, 12000, &w, &h); FreeJob(j); SetCursor(c);
    if (!bm) { Status(g_b, TRUE, L"Não deu para juntar as imagens"); return; }
    int row = (w * 3 + 3) & ~3; HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + (SIZE_T)row * h), gp = NULL; DIBSECTION ds; GetObjectW(bm, sizeof ds, &ds);
    if (g) { BITMAPINFOHEADER *bh = GlobalLock(g); *bh = (BITMAPINFOHEADER){ sizeof *bh, w, h, 1, 24, BI_RGB, (DWORD)row * h, 3780, 3780, 0, 0 }; memcpy(bh + 1, ds.dsBm.bmBits, (SIZE_T)row * h); GlobalUnlock(g); }
    BYTE *png = Prints_EncodePng(bm, &n); DeleteObject(bm);
    if (png && (gp = GlobalAlloc(GMEM_MOVEABLE, n)) != NULL) { memcpy(GlobalLock(gp), png, n); GlobalUnlock(gp); }
    free(png); BOOL ok = FALSE;
    if (g && OpenClipboard(g_w)) {
        EmptyClipboard(); if (SetClipboardData(CF_DIB, g)) { ok = TRUE; g = NULL; }
        if (gp && SetClipboardData(RegisterClipboardFormatW(L"PNG"), gp)) gp = NULL;
        CloseClipboard();
    }
    if (g) GlobalFree(g);
    if (gp) GlobalFree(gp);
    Status(g_b, !ok, ok ? msg : L"Não consegui copiar, tente de novo");
}
static void CopyAll(void) {
    if (Busy()) return;
    if (!Alive(g_b)) { Status(g_b, FALSE, L"O quadro está vazio"); return; }
    NBoard *j = calloc(1, sizeof *j); FillJob(g_b, j, -1); CopyJob(j, L"Quadro copiado: é só colar onde quiser");
}
static void CopyOne(int i) {
    NBoard *j = calloc(1, sizeof *j); FillJob(g_b, j, i); for (int k = 0; k < j->n; k++) if (k != i) j->p[k].gone = TRUE;
    j->p[i].w = g_b->p[i].bw ? g_b->p[i].bw : j->p[i].w; j->p[i].h = g_b->p[i].bh ? g_b->p[i].bh : j->p[i].h; CopyJob(j, L"Print copiado");
}
static void Remove1(int i) { PushUndo(); g_b->p[i].gone = g_b->p[i].dirty = TRUE; g_sel = -1; Changed(g_b); Redraw(); }

// ---------------------------------------------------------------- leitura do Notion
static void Download(Board *b) {
    for (int i = 0; i < b->n; i++) { Part *p = &b->p[i]; if (p->st || p->gone || !p->url) continue;
        NPrintOp *o = calloc(1, sizeof *o); o->op = NPRINT_DOWNLOAD; strncpy(o->url, p->url, sizeof o->url - 1); PathOf(b, p->file, o->file); p->st = 1;
        Notion_PrintOpAsync(g_msg, WM_BDOWN, o, (WPARAM)b->serial * 1000 + i); }
}
static void AddQueued(Board *b) { for (int i = 0; i < b->nadd; i++) AddFile(b, b->add[i]); b->nadd = 0; }
static void OnList(NPrints *l, Board *b) {
    b->syncing = FALSE;
    if (l->ok != 1) { WCHAR m[160]; _snwprintf(m, 160, L"Sem Notion agora: usando a cópia deste PC · %s", l->msg); Status(b, TRUE, m); }
    else {
        BOOL first = !Alive(b);
        for (int i = 0; i < b->n; i++) { BOOL on = FALSE; for (int k = 0; k < l->n; k++) on |= !wcscmp(b->p[i].id, l->items[k].id); if (!on) b->p[i].gone = TRUE; b->p[i].dirty = FALSE; if (!on) b->p[i].id[0] = 0; }
        for (int k = 0; k < l->n; k++) {
            int i = 0; while (i < b->n && wcscmp(b->p[i].id, l->items[k].id)) i++;
            if (i == N_MAX_PARTS) break;
            Part *p = &b->p[i];
            if (i == b->n) { ZeroMemory(p, sizeof *p); b->n++; wcscpy(p->id, l->items[k].id); _snwprintf(p->file, 64, L"%s.img", p->id); WCHAR f[MAX_PATH]; PathOf(b, p->file, f); p->st = Exists(f) ? 2 : 0; }
            int v[5]; if (swscanf(l->items[k].caption, L"quadro %d %d %d %d %d", v, v + 1, v + 2, v + 3, v + 4) == 5 && v[2] > 0 && v[3] > 0) { p->x = v[0]; p->y = v[1]; p->w = v[2]; p->h = v[3]; p->z = v[4]; }
            p->gone = FALSE; free(p->url); p->url = _strdup(l->items[k].url); if (p->st == 3) p->st = 0;
        }
        InkFree(b->s, b->ns); b->ns = InkParse(l->ink, KeyId, b, &b->s); wcscpy(b->inkId, l->inkId);   // depois dos prints: usa os ids
        SaveLocal(b); Download(b);
        if (b == g_b) { for (int i = 0; i < b->n; i++) LoadPart(b, &b->p[i]); if (first) FitView(FALSE); }
        Status(b, FALSE, L"Sincronizado com o Notion");
    }
    if (b == g_b) AddQueued(b);
    free(l->ink); free(l); MaybeFree(b);
}
static void OnDown(NPrintOp *o, int serial, int i) {
    Board *b = BySerial(serial);
    if (b && i < b->n) { Part *p = &b->p[i]; p->st = o->ok ? 2 : 3;
        if (b == g_b) { LoadPart(b, p);
            if (p->bmp && p->w <= 0) { p->w = p->bw; p->h = p->bh; p->z = TopZ(b) + 1; Place(b, p); p->dirty = TRUE; Changed(b); FitView(FALSE); }   // imagem posta direto no Notion
            if (!o->ok) Status(b, TRUE, L"Um dos prints não carregou"); }
        Redraw(); }
    free(o);
}
static LRESULT CALLBACK MsgProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    Board *b;
    switch (m) {
    case WM_BLIST: b = BySerial((int)w); if (b) OnList((NPrints *)l, b); else { free(((NPrints *)l)->ink); free((void *)l); } return 0;
    case WM_BDOWN: OnDown((NPrintOp *)l, (int)(w / 1000), (int)(w % 1000)); return 0;
    case WM_BSAVED: b = BySerial((int)w); if (b) OnSaved((NBoard *)l, b); else FreeJob((NBoard *)l); return 0;
    case WM_BPAGE: free((void *)l); return 0;
    case WM_TIMER:
        if (g_drag) { SaveSoon(1000); return 0; }          // ainda arrastando
        KillTimer(h, T_SAVE); for (b = g_all; b; b = b->next) StartSave(b);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ---------------------------------------------------------------- desenho
enum { B_PEN, B_PASTE, B_UNDO, B_FIT, B_COPY, B_COUNT, B_NAME };
static const WCHAR *LAB[B_COUNT] = { L"Caneta", L"Colar", L"Desfazer", L"Ver tudo", L"Copiar tudo" };
static RECT BtnRect(int k) {
    RECT c; GetClientRect(g_w, &c); int px = Pix_Px(g_dpi), r = c.right - S(14);
    for (int i = B_COUNT - 1; i > k; i--) r -= Pix_Width(LAB[i], px) + S(24) + S(8);
    RECT o = { r - Pix_Width(LAB[k], px) - S(24), S(11), r, S(41) }; return o;
}
static RECT NameRect(void) { RECT b = BtnRect(0), r = { S(14), S(11), b.left - S(14), S(41) }; return r; }
static void Text(HDC dc, HFONT f, COLORREF c, const WCHAR *t, RECT r, UINT fl) { SelectObject(dc, f); SetTextColor(dc, c); DrawTextW(dc, t, -1, &r, fl | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX); }
// Barra da caneta, logo abaixo dos botoes: ferramenta, cor, grossura e fechar
enum { P_PEN, P_MARK, P_ERASE, P_COLOR, P_WIDTH = P_COLOR + 6, P_CLOSE = P_WIDTH + 3, P_COUNT };
static RECT PalRect(int k) {                               // k = -1: a barra inteira
    RECT c; GetClientRect(g_w, &c); int cell = S(32), gap = S(10), w = P_COUNT * cell + 3 * gap + S(12), l = (c.right - w) / 2, t = TOP + S(8);
    RECT r = { l, t, l + w, t + S(42) }; if (k < 0) return r;
    r.left = l + S(6) + k * cell + (k >= P_COLOR ? gap : 0) + (k >= P_WIDTH ? gap : 0) + (k >= P_CLOSE ? gap : 0); r.right = r.left + cell; r.top += S(5); r.bottom -= S(5); return r;
}
static int PalAt(int x, int y) {                           // -1 = fora; P_COUNT = na barra, entre botoes
    POINT p = { x, y }; RECT a = PalRect(-1); if (!g_tool || !PtInRect(&a, p)) return -1;
    for (int k = 0; k < P_COUNT; k++) { RECT r = PalRect(k); if (PtInRect(&r, p)) return k; } return P_COUNT;
}
static const int WIDTHS[3] = { 3, 6, 12 };
static double PenW(void) { return S(WIDTHS[g_width]) * (g_tool == T_MARK ? 4.0 : 1.0); }   // na tela
static void DrawPalette(HDC dc) {
    static const char *const pen[7] = { ".....#.", "....###", "...###.", "..###..", ".###...", ".##....", "#......" }, *const mark[7] = { "...###.", "...####", "..####.", ".####..", ".###...", ".......", "#######" };
    static const char *const era[7] = { "...###.", "..#####", ".######", "#######", "#..###.", "#...#..", ".###..." }, *const cls[7] = { "#.....#", ".#...#.", "..#.#..", "...#...", "..#.#..", ".#...#.", "#.....#" };
    int px = Pix_Px(g_dpi); RECT a = PalRect(-1); Pix_Box(dc, a.left, a.top, a.right, a.bottom, C_BG, px); Pix_Frame(dc, a.left, a.top, a.right, a.bottom, C_TRACK, px);
    for (int k = 0; k < P_COUNT; k++) {
        RECT r = PalRect(k); int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2; BOOL color = k >= P_COLOR && k < P_WIDTH, width = k >= P_WIDTH && k < P_CLOSE;
        BOOL on = k < P_COLOR ? g_tool == k + 1 : g_tool != T_ERASE && (color ? g_col[g_tool == T_MARK] == k - P_COLOR : width && g_width == k - P_WIDTH);
        if (on) Pix_Box(dc, r.left + S(1), r.top, r.right - S(1), r.bottom, C_TEXT, px);
        COLORREF ink = on ? C_BG : g_tool == T_ERASE && (color || width) ? C_TRACK : C_DIM;
        if (color) { int h = S(9); Pix_Box(dc, cx - h, cy - h, cx + h, cy + h, ink, px); Pix_Box(dc, cx - h + S(2), cy - h + S(2), cx + h - S(2), cy + h - S(2), COLORS[k - P_COLOR], 0); }
        else if (width) { int h = S(WIDTHS[k - P_WIDTH]) / 2 + 1; Pix_Box(dc, cx - S(9), cy - h, cx + S(9), cy + h, ink, 0); }
        else { const char *const *art = k == P_PEN ? pen : k == P_MARK ? mark : k == P_ERASE ? era : cls; Pix_Draw(dc, ink, art, 7, cx - 7 * px / 2, cy - 7 * px / 2, px); }
    }
}
static int Handles(RECT r, RECT *o) {
    int s = S(6); int xs[2] = { r.left, r.right }, ys[2] = { r.top, r.bottom };
    for (int i = 0; i < 4; i++) { int x = xs[i & 1], y = ys[i >> 1]; SetRect(&o[i], x - s, y - s, x + s, y + s); } return 4;
}
static void DrawPart(HDC dc, Part *p) {
    RECT r = PartRect(p); int w = r.right - r.left, h = r.bottom - r.top;
    if (!p->bmp) { Pix_Box(dc, r.left, r.top, r.right, r.bottom, C_HOVER, 0); Text(dc, g_small, C_DIM, p->st == 3 ? L"Não carregou" : L"Carregando...", r, DT_CENTER); return; }
    HDC m = CreateCompatibleDC(dc); HGDIOBJ o; BOOL same = w == p->bw && h == p->bh;
    if (!same && !(p->sc && p->sw == w && p->sh == h) && !g_quick && (double)w * h < 1.2e7) {
        if (p->sc) DeleteObject(p->sc);
        p->sc = CreateCompatibleBitmap(dc, w, h); p->sw = w; p->sh = h;
        if (p->sc) { o = SelectObject(m, p->sc); void *img = NULL; if (!GdipCreateBitmapFromHBITMAP(p->bmp, NULL, &img) && img) { DrawFile(m, img, 0, 0, w, h); GdipDisposeImage(img); } SelectObject(m, o); }
    }
    BOOL sc = !same && p->sc && p->sw == w && p->sh == h;
    o = SelectObject(m, sc ? p->sc : p->bmp);
    if (same || sc) BitBlt(dc, r.left, r.top, w, h, m, 0, 0, SRCCOPY);
    else { SetStretchBltMode(dc, COLORONCOLOR); StretchBlt(dc, r.left, r.top, w, h, m, 0, 0, p->bw, p->bh, SRCCOPY); }
    SelectObject(m, o); DeleteDC(m);
}
static int Order(int *ix) {                                // de tras para a frente
    int k = 0; for (int i = 0; i < g_b->n; i++) if (!g_b->p[i].gone && g_b->p[i].w > 0) { int j = k++; while (j > 0 && g_b->p[ix[j - 1]].z > g_b->p[i].z) { ix[j] = ix[j - 1]; j--; } ix[j] = i; }
    return k;
}
static void Paint(HDC dc, const RECT *full) {
    int W = full->right, H = full->bottom, px = Pix_Px(g_dpi); SetBkMode(dc, TRANSPARENT);
    SelectObject(dc, GetStockObject(DC_BRUSH)); SetDCBrushColor(dc, C_CARD); PatBlt(dc, 0, 0, W, H, PATCOPY);
    { SetDCBrushColor(dc, C_TRACK); int st = S(28), ox = (int)(-g_ox * g_z) % st, oy = (int)(-g_oy * g_z) % st;   // pontinhos: mostram que a area anda
      for (int y = TOP + oy - st; y < H - BOT; y += st) for (int x = ox - st; x < W; x += st) PatBlt(dc, x, y, px, px, PATCOPY); }
    int ix[N_MAX_PARTS], k = g_b ? Order(ix) : 0;
    for (int i = 0; i < k; i++) { Part *p = &g_b->p[ix[i]]; DrawPart(dc, p); RECT r = PartRect(p); DrawInk(dc, g_b->s, g_b->ns, ix[i], r.left, r.top, (r.right - r.left) / 10000.0); }
    if (g_b) DrawInk(dc, g_b->s, g_b->ns, -1, -g_ox * g_z, TOP - g_oy * g_z, g_z / 10);
    if (g_b && g_sel >= 0) {
        RECT r = PartRect(&g_b->p[g_sel]), hd[4]; Handles(r, hd);
        Pix_Frame(dc, r.left - S(2), r.top - S(2), r.right + S(2), r.bottom + S(2), RGB(120, 84, 0), S(2));
        for (int i = 0; i < 4; i++) { Pix_Box(dc, hd[i].left, hd[i].top, hd[i].right, hd[i].bottom, RGB(42, 29, 0), 0); Pix_Box(dc, hd[i].left + S(2), hd[i].top + S(2), hd[i].right - S(2), hd[i].bottom - S(2), RGB(255, 216, 58), 0); }
    }
    if (!k && !(g_b && Alive(g_b)) && !g_drag) { RECT c = { 0, TOP, W, H - BOT }; const WCHAR *t = g_b && g_b->syncing ? L"Abrindo..." : L"Ctrl+V cola o primeiro print"; int w = Pix_Width(t, px);
        if (w > 0) Pix_Text(dc, C_DIM, t, (W - w) / 2, (c.top + c.bottom) / 2 - 4 * px, px);
        Pix_Cat(dc, W / 2 - S(20), (c.top + c.bottom) / 2 - S(24), MulDiv(3, g_dpi, 96), TRUE); }
    SetDCBrushColor(dc, C_BG); PatBlt(dc, 0, 0, W, TOP, PATCOPY); PatBlt(dc, 0, H - BOT, W, BOT, PATCOPY);
    if (g_b && !g_ren) { RECT n = NameRect(); if (g_hot == B_NAME) Pix_Box(dc, n.left - S(4), n.top, n.right, n.bottom, C_CARD, px); n.left += S(4); n.right -= S(4); Text(dc, g_bold, C_ITEM, g_b->name, n, DT_LEFT); }
    for (int i = 0; i < B_COUNT; i++) { RECT r = BtnRect(i); BOOL main = i == B_COPY || (i == B_PEN && g_tool); int w = Pix_Width(LAB[i], px);
        Pix_Box(dc, r.left, r.top, r.right, r.bottom, main ? C_TEXT : g_hot == i ? C_HOVER : C_CARD, px);
        Pix_Text(dc, main ? C_BG : g_hot == i ? C_TEXT : C_DIM, LAB[i], r.left + (r.right - r.left - w) / 2, r.top + (r.bottom - r.top - 7 * px) / 2, px); }
    if (g_tool) DrawPalette(dc);
    WCHAR z[160]; if (g_tool) _snwprintf(z, 160, L"%s  ·  Ctrl+Z desfaz  ·  Esc volta a mover  ·  zoom %d%%", g_tool == T_ERASE ? L"Passe por cima do risco para apagar" : L"Risque com o mouse  ·  Shift faz linha reta", (int)(g_z * 100 + .5));
    else _snwprintf(z, 160, L"%sarraste move  ·  canto muda o tamanho  ·  Delete apaga  ·  Ctrl+roda: zoom %d%%", W > S(980) ? L"Ctrl+V cola  ·  " : L"", (int)(g_z * 100 + .5));
    RECT s = { S(16), H - BOT, W * 2 / 5, H }, q = { W * 2 / 5 + S(10), H - BOT, W - S(16), H }; Text(dc, g_small, g_err ? C_WARN : C_DIM, g_st, s, DT_LEFT); Text(dc, g_small, C_DIM, z, q, DT_RIGHT);
}

static HBITMAP g_snap;                                     // tela pronta sem o risco atual: riscar nao redesenha o quadro inteiro
static void PaintPen(HDC dc, const RECT *full) {
    HDC m = CreateCompatibleDC(dc); HGDIOBJ o; BOOL first = !g_snap;
    if (first) g_snap = CreateCompatibleBitmap(dc, full->right, full->bottom);
    o = SelectObject(m, g_snap); if (first) Paint(m, full);
    BitBlt(dc, 0, 0, full->right, full->bottom, m, 0, 0, SRCCOPY); SelectObject(m, o); DeleteDC(m); if (!g_nl) return;
    RECT a = PalRect(-1); int sv = SaveDC(dc); IntersectClipRect(dc, 0, TOP, full->right, full->bottom - BOT); ExcludeClipRect(dc, a.left, a.top, a.right, a.bottom);
    void *g = InkGraphics(dc); PtF *q = malloc(g_nl * sizeof *q); for (int i = 0; i < g_nl; i++) { q[i].x = (float)((g_live[i].x - g_ox) * g_z); q[i].y = (float)(TOP + (g_live[i].y - g_oy) * g_z); }
    if (g) { DrawLine(g, q, g_nl, (float)PenW(), COLORS[g_col[g_tool == T_MARK]], g_tool == T_MARK ? 100 : 255); GdipDeleteGraphics(g); }
    free(q); RestoreDC(dc, sv);
}
static void DropSnap(void) { if (g_snap) DeleteObject(g_snap); g_snap = NULL; }

// ---------------------------------------------------------------- mouse
static int BtnAt(int x, int y) { POINT p = { x, y }; for (int i = 0; i < B_COUNT; i++) { RECT r = BtnRect(i); if (PtInRect(&r, p)) return i; } RECT n = NameRect(); return PtInRect(&n, p) ? B_NAME : -1; }
static BOOL InCanvas(int y) { RECT c; GetClientRect(g_w, &c); return y >= TOP && y < c.bottom - BOT; }
static int CornerAt(int x, int y) { if (!g_b || g_sel < 0) return -1; RECT h[4]; POINT p = { x, y }; Handles(PartRect(&g_b->p[g_sel]), h); for (int i = 3; i >= 0; i--) { InflateRect(&h[i], S(3), S(3)); if (PtInRect(&h[i], p)) return i; } return -1; }
static int PartAt(int x, int y) { int ix[N_MAX_PARTS]; POINT p = { x, y }; if (!g_b) return -1; for (int k = Order(ix) - 1; k >= 0; k--) { RECT r = PartRect(&g_b->p[ix[k]]); if (PtInRect(&r, p)) return ix[k]; } return -1; }
static void Best(int d, int *b, int lim) { if (abs(d) <= lim && abs(d) < abs(*b)) *b = d; }
static void Snap(Part *p) {                                // encosta nas bordas dos vizinhos (com ou sem o espaco padrao)
    int lim = (int)(S(9) / g_z), dx = lim + 1, dy = lim + 1;
    for (int i = 0; i < g_b->n; i++) { Part *q = &g_b->p[i]; if (q == p || q->gone) continue;
        int xs[] = { q->x, q->x + q->w, q->x + q->w + GAP }, xe[] = { q->x + q->w, q->x, q->x - GAP }, ys[] = { q->y, q->y + q->h, q->y + q->h + GAP }, ye[] = { q->y + q->h, q->y, q->y - GAP };
        for (int k = 0; k < 3; k++) { Best(xs[k] - p->x, &dx, lim); Best(xe[k] - p->x - p->w, &dx, lim); Best(ys[k] - p->y, &dy, lim); Best(ye[k] - p->y - p->h, &dy, lim); } }
    if (abs(dx) <= lim) p->x += dx;
    if (abs(dy) <= lim) p->y += dy;
}
static void Resize(Part *p, double mx, double my) {        // mantem a proporcao; o canto oposto fica parado
    int left = !(g_corner & 1), top = !(g_corner >> 1), ax = left ? g_from.x + g_from.w : g_from.x, ay = top ? g_from.y + g_from.h : g_from.y;
    double fw = (left ? ax - mx : mx - ax) / g_from.w, fh = (top ? ay - my : my - ay) / g_from.h, f = fw > fh ? fw : fh, min = 24.0 / (g_from.w < g_from.h ? g_from.w : g_from.h);
    if (f < min) f = min;
    if (f > 10) f = 10;
    double best = S(9) / g_z, bf = f;                      // mesma altura, largura ou borda de um vizinho
    for (int i = 0; i < g_b->n; i++) { Part *q = &g_b->p[i]; if (q == p || q->gone) continue;
        double c[] = { (double)q->w / g_from.w, (double)(left ? ax - q->x : q->x + q->w - ax) / g_from.w, (double)q->h / g_from.h, (double)(top ? ay - q->y : q->y + q->h - ay) / g_from.h };
        for (int k = 0; k < 4; k++) { double d = (c[k] - f) * (k < 2 ? g_from.w : g_from.h); if (d < 0) d = -d; if (c[k] >= min && d < best) { best = d; bf = c[k]; } } }
    p->w = (int)(g_from.w * bf + .5); p->h = (int)(g_from.h * bf + .5); p->x = left ? ax - p->w : ax; p->y = top ? ay - p->h : ay;
}
static void Sharpen(void) { g_quick = TRUE; SetTimer(g_w, T_SHARP, 160, NULL); }
static void Zoom(double k, int x, int y) {
    double z = g_z * k; if (z < .05) z = .05; if (z > 4) z = 4; if (z > .97 && z < 1.03) z = 1;
    double wx = g_ox + x / g_z, wy = g_oy + (y - TOP) / g_z; g_z = z; g_ox = wx - x / z; g_oy = wy - (y - TOP) / z; Sharpen(); Redraw();
}
// ---------------------------------------------------------------- caneta
static void Tool(int t) { g_tool = t; g_sel = -1; g_nl = 0; Redraw(); }
static void AddLive(int x, int y) {
    double wx = g_ox + x / g_z, wy = g_oy + (y - TOP) / g_z;
    if (g_nl && GetKeyState(VK_SHIFT) < 0) {               // linha reta; quase deitada ou quase em pe: endireita
        double dx = fabs(wx - g_live[0].x), dy = fabs(wy - g_live[0].y); if (dy < dx * .12) wy = g_live[0].y; else if (dx < dy * .12) wx = g_live[0].x;
        g_nl = 1;
    } else if (g_nl > 1) { double dx = (wx - g_live[g_nl - 1].x) * g_z, dy = (wy - g_live[g_nl - 1].y) * g_z; if (dx * dx + dy * dy < 4) return; }
    if (g_nl == g_capl) { g_capl = g_capl * 2 + 256; g_live = realloc(g_live, g_capl * sizeof *g_live); }
    g_live[g_nl].x = wx; g_live[g_nl++].y = wy;
}
static void Thin(int a, int b, BYTE *keep, double tol) {   // tira pontos que nao mudam o desenho (Douglas-Peucker)
    while (b - a > 1) {
        double dx = g_live[b].x - g_live[a].x, dy = g_live[b].y - g_live[a].y, len = sqrt(dx * dx + dy * dy), best = 0; int at = a;
        for (int i = a + 1; i < b; i++) { double ex = g_live[i].x - g_live[a].x, ey = g_live[i].y - g_live[a].y, d = len > 1e-6 ? fabs(ex * dy - ey * dx) / len : sqrt(ex * ex + ey * ey); if (d > best) { best = d; at = i; } }
        if (best <= tol) return;
        keep[at] = 1; if (at - a < b - at) { Thin(a, at, keep, tol); a = at; } else { Thin(at, b, keep, tol); b = at; }
    }
}
static int PartAt(int x, int y);
static void CommitStroke(void) {
    if (!g_nl || !g_b) { g_nl = 0; return; }
    int part = PartAt((int)((g_live[0].x - g_ox) * g_z), TOP + (int)((g_live[0].y - g_oy) * g_z)); double pw = PenW() / g_z;
    if (part >= 0) { Part *p = &g_b->p[part]; double m = 6 / g_z;                            // passou para fora do print: fica solto, por cima de tudo
        for (int i = 0; i < g_nl; i++) if (g_live[i].x < p->x - m || g_live[i].y < p->y - m || g_live[i].x > p->x + p->w + m || g_live[i].y > p->y + p->h + m) { part = -1; break; } }
    double ox = part >= 0 ? g_b->p[part].x : 0, oy = part >= 0 ? g_b->p[part].y : 0, k = part >= 0 ? 10000.0 / g_b->p[part].w : 10;
    BYTE *keep = calloc(g_nl, 1); keep[0] = keep[g_nl - 1] = 1; Thin(0, g_nl - 1, keep, .5 / g_z);
    Stroke s = { part, (int)(pw * k + .5), 0, COLORS[g_col[g_tool == T_MARK]], g_tool == T_MARK ? 100 : 255, FALSE, malloc(g_nl * sizeof(POINT)) }; if (s.w < 1) s.w = 1;
    for (int i = 0; i < g_nl; i++) if (keep[i]) { s.pt[s.n].x = (int)floor((g_live[i].x - ox) * k + .5); s.pt[s.n++].y = (int)floor((g_live[i].y - oy) * k + .5); }
    free(keep); g_nl = 0; PushUndo();
    g_b->s = realloc(g_b->s, (g_b->ns + 1) * sizeof(Stroke)); g_b->s[g_b->ns++] = s;
    WCHAR *t = InkText(g_b, K_FILE, -1); size_t len = t ? wcslen(t) : 0; free(t);
    if (len > MAX_INK) { g_b->ns--; free(s.pt); free(g_undo[--g_nu].sg); Status(g_b, TRUE, L"Este quadro chegou ao limite de riscos"); Redraw(); return; }
    Changed(g_b); Redraw();
}
static void Erase(int x, int y) {                          // apaga o risco inteiro que o mouse tocar
    BOOL hit = FALSE;
    for (int i = 0; i < g_b->ns; i++) {
        Stroke *s = &g_b->s[i]; if (s->gone || (s->part >= 0 && g_b->p[s->part].gone)) continue;
        double ox = -g_ox * g_z, oy = TOP - g_oy * g_z, k = g_z / 10; if (s->part >= 0) { RECT r = PartRect(&g_b->p[s->part]); ox = r.left; oy = r.top; k = (r.right - r.left) / 10000.0; }
        double lim = S(6) + s->w * k / 2; BOOL on = FALSE;
        for (int j = 0; j < s->n && !on; j++) { int m = j + 1 < s->n ? j + 1 : j; double ax = ox + s->pt[j].x * k, ay = oy + s->pt[j].y * k, dx = ox + s->pt[m].x * k - ax, dy = oy + s->pt[m].y * k - ay, q = dx * dx + dy * dy, u = q > 0 ? ((x - ax) * dx + (y - ay) * dy) / q : 0;
            u = u < 0 ? 0 : u > 1 ? 1 : u; double ex = ax + u * dx - x, ey = ay + u * dy - y; on = ex * ex + ey * ey <= lim * lim; }
        if (on) { if (!g_moved) { g_moved = TRUE; PushUndo(); } s->gone = hit = TRUE; }
    }
    if (hit) Redraw();
}
static void Palette(int k) {
    if (k == P_CLOSE) Tool(T_NONE); else if (k < P_COLOR) Tool(k + 1);
    else if (k < P_WIDTH) { if (g_tool == T_ERASE) g_tool = T_PEN; g_col[g_tool == T_MARK] = k - P_COLOR; }
    else if (k < P_CLOSE) { if (g_tool == T_ERASE) g_tool = T_PEN; g_width = k - P_WIDTH; }
    Redraw();
}
static void EndDrag(void) {
    int d = g_drag; g_drag = D_NONE; if (GetCapture() == g_w) ReleaseCapture();
    if (d == D_SIZE) { g_quick = FALSE; Redraw(); }
    DropSnap(); if (d == D_PEN) CommitStroke();
    if (d == D_ERASE && g_moved && g_b) Changed(g_b);
    if ((d == D_MOVE || d == D_SIZE) && g_moved && g_b && g_sel >= 0) { g_b->p[g_sel].dirty = TRUE; Changed(g_b); }
}

// ---------------------------------------------------------------- nome
static void SetName(Board *b, const WCHAR *t) { if (!t[0] || !wcscmp(t, b->name)) return; wcsncpy(b->name, t, N_MAX_CAPTION - 1); b->renamed = TRUE; Changed(b); }
static void EndName(BOOL ok) {
    if (!g_ren) return;
    HWND e = g_ren; WCHAR t[N_MAX_CAPTION]; g_ren = NULL; GetWindowTextW(e, t, N_MAX_CAPTION); DestroyWindow(e);
    if (ok && g_b) SetName(g_b, t);
    Redraw();
}
static LRESULT CALLBACK NameProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_KEYDOWN && (w == VK_RETURN || w == VK_ESCAPE)) { PostMessageW(GetParent(h), WM_NAMEEND, w == VK_RETURN, 0); return 0; }
    if (m == WM_CHAR && (w == L'\r' || w == 27)) return 0;
    if (m == WM_KILLFOCUS) PostMessageW(GetParent(h), WM_NAMEEND, TRUE, 0);
    return CallWindowProcW(g_renOld, h, m, w, l);
}
static void BeginName(void) {
    if (Busy() || g_ren) return;
    RECT r = NameRect(); int w = r.right - r.left > S(360) ? S(360) : r.right - r.left;
    g_ren = CreateWindowExW(0, L"EDIT", g_b->name, WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, r.left, r.top + S(4), w, S(23), g_w, NULL, g_hinst, NULL);
    SendMessageW(g_ren, WM_SETFONT, (WPARAM)g_bold, TRUE); SendMessageW(g_ren, EM_SETLIMITTEXT, 120, 0);
    g_renOld = (WNDPROC)SetWindowLongPtrW(g_ren, GWLP_WNDPROC, (LONG_PTR)NameProc); SetFocus(g_ren); SendMessageW(g_ren, EM_SETSEL, 0, -1); Redraw();
}

// ---------------------------------------------------------------- janela
static void Leave(void) {                                  // tira o quadro da tela; o que falta enviar continua em segundo plano
    Board *b = g_b; if (!b) return;
    EndName(TRUE); EndDrag(); g_b = NULL; g_sel = -1; ClearUndo(); DropBitmaps(b);
    if (!b->page[0] && !b->saving && !Alive(b)) { RemoveFolder(b->dir); FreeBoard(b); return; }   // novo e vazio: nao guarda
    if (b->dirty) StartSave(b);
    MaybeFree(b);
}
static void PartMenu(int i, POINT pt) {
    HMENU m = CreatePopupMenu(); Part *p = &g_b->p[i];
    AppendMenuW(m, MF_STRING, 1, L"Trazer para a frente"); AppendMenuW(m, MF_STRING, 2, L"Mandar para trás"); AppendMenuW(m, MF_STRING | (p->bmp ? 0 : MF_GRAYED), 3, L"Voltar ao tamanho original");
    AppendMenuW(m, MF_STRING, 4, L"Copiar só este print"); AppendMenuW(m, MF_SEPARATOR, 0, NULL); AppendMenuW(m, MF_STRING, 5, L"Tirar do quadro\tDelete");
    int id = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_w, NULL); DestroyMenu(m);
    if (!id || !g_b || i >= g_b->n || Busy()) return;
    if (id == 4) { CopyOne(i); return; }
    if (id == 5) { Remove1(i); return; }
    PushUndo();
    if (id == 1) p->z = TopZ(g_b) + 1;
    else if (id == 2) { int z = p->z; for (int k = 0; k < g_b->n; k++) if (!g_b->p[k].gone && g_b->p[k].z < z) z = g_b->p[k].z; p->z = z - 1; }
    else { p->w = p->bw; p->h = p->bh; }
    p->dirty = TRUE; Changed(g_b); Redraw();
}
static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT c; GetClientRect(h, &c);
        if (c.right > 0 && c.bottom > 0) { HDC mem = CreateCompatibleDC(dc); HBITMAP b = CreateCompatibleBitmap(dc, c.right, c.bottom); HGDIOBJ o = SelectObject(mem, b);
            if (g_drag == D_PEN) PaintPen(mem, &c); else Paint(mem, &c);
            BitBlt(dc, 0, 0, c.right, c.bottom, mem, 0, 0, SRCCOPY); SelectObject(mem, o); DeleteObject(b); DeleteDC(mem); }
        EndPaint(h, &ps); return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_LBUTTONDOWN: {
        SetFocus(h); int k = BtnAt(x, y);
        if (k == B_NAME) { BeginName(); return 0; }
        if (k == B_PEN) Tool(g_tool ? T_NONE : T_PEN); else if (k == B_PASTE) Paste(); else if (k == B_UNDO) { if (!Busy()) DoUndo(); } else if (k == B_FIT) FitView(FALSE); else if (k == B_COPY) CopyAll();
        if (k >= 0 || !InCanvas(y) || Busy()) return 0;
        if ((k = PalAt(x, y)) >= 0) { if (k < P_COUNT) Palette(k); return 0; }
        g_down.x = x; g_down.y = y; g_moved = FALSE;
        if (g_tool) { SetCapture(h); g_drag = g_tool == T_ERASE ? D_ERASE : D_PEN; g_nl = 0; if (g_drag == D_PEN) AddLive(x, y); else Erase(x, y); Redraw(); return 0; }
        g_corner = CornerAt(x, y);
        if (g_corner >= 0) g_drag = D_SIZE; else { g_sel = PartAt(x, y); g_drag = g_sel >= 0 ? D_MOVE : D_PAN; }
        if (g_sel >= 0) { Part *p = &g_b->p[g_sel]; g_from = (Pose){ p->x, p->y, p->w, p->h, p->z, 0 }; }
        g_fox = g_ox; g_foy = g_oy; SetCapture(h); Redraw(); return 0;
    }
    case WM_MOUSEMOVE: {
        if (!g_drag) { int k = BtnAt(x, y); if (k != g_hot) { g_hot = k; Redraw(); } TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, h, 0 }; TrackMouseEvent(&t); return 0; }
        if (g_drag == D_PEN) { AddLive(x, y); Redraw(); return 0; }
        if (g_drag == D_ERASE) { if (g_b) Erase(x, y); return 0; }
        if (!g_moved && abs(x - g_down.x) < S(4) && abs(y - g_down.y) < S(4)) return 0;
        if (g_drag == D_PAN) { g_moved = TRUE; g_ox = g_fox - (x - g_down.x) / g_z; g_oy = g_foy - (y - g_down.y) / g_z; Redraw(); return 0; }
        if (!g_b || g_sel < 0) return 0;
        Part *p = &g_b->p[g_sel];
        if (!g_moved) { g_moved = TRUE; PushUndo(); if (g_drag == D_MOVE && p->z < TopZ(g_b)) p->z = TopZ(g_b) + 1; }
        if (g_drag == D_MOVE) { p->x = g_from.x + (int)((x - g_down.x) / g_z); p->y = g_from.y + (int)((y - g_down.y) / g_z); if (GetKeyState(VK_MENU) >= 0) Snap(p); }
        else { g_quick = TRUE; int cx = g_corner & 1 ? g_from.x + g_from.w : g_from.x, cy = g_corner >> 1 ? g_from.y + g_from.h : g_from.y; Resize(p, cx + (x - g_down.x) / g_z, cy + (y - g_down.y) / g_z); }
        Redraw(); return 0;
    }
    case WM_MOUSELEAVE: g_hot = -1; Redraw(); return 0;
    case WM_LBUTTONUP: if (g_drag) EndDrag(); return 0;
    case WM_CAPTURECHANGED: if (g_drag && (HWND)l != h) EndDrag(); return 0;
    case WM_RBUTTONUP: { if (!InCanvas(y) || Busy()) return 0; if (g_drag || PalAt(x, y) >= 0) return 0; int i = PartAt(x, y); if (i < 0) return 0; g_sel = i; Redraw(); UpdateWindow(h); POINT p = { x, y }; ClientToScreen(h, &p); PartMenu(i, p); return 0; }
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: {
        POINT p = { x, y }; ScreenToClient(h, &p); double d = GET_WHEEL_DELTA_WPARAM(w) / 120.0; if (g_drag) return 0;
        if (m == WM_MOUSEWHEEL && (w & MK_CONTROL)) { Zoom(d > 0 ? 1 + .15 * d : 1 / (1 - .15 * d), p.x, p.y); return 0; }
        if (m == WM_MOUSEHWHEEL) g_ox += d * S(90) / g_z; else if (w & MK_SHIFT) g_ox -= d * S(90) / g_z; else g_oy -= d * S(90) / g_z;
        Redraw(); return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) { POINT p; GetCursorPos(&p); ScreenToClient(h, &p);
            if (g_tool && InCanvas(p.y)) { SetCursor(LoadCursorW(NULL, PalAt(p.x, p.y) >= 0 ? IDC_ARROW : IDC_CROSS)); return TRUE; }
            int c = InCanvas(p.y) ? CornerAt(p.x, p.y) : -1;
            SetCursor(LoadCursorW(NULL, c == 0 || c == 3 ? IDC_SIZENWSE : c > 0 ? IDC_SIZENESW : InCanvas(p.y) && PartAt(p.x, p.y) >= 0 ? IDC_SIZEALL : IDC_ARROW)); return TRUE; }
        break;
    case WM_KEYDOWN: {
        BOOL ct = GetKeyState(VK_CONTROL) < 0, sh = GetKeyState(VK_SHIFT) < 0; if (g_drag) return 0;
        if ((ct && w == 'V') || (sh && w == VK_INSERT)) Paste();
        else if (ct && w == 'C') { if (!Busy()) { if (g_sel >= 0) CopyOne(g_sel); else CopyAll(); } }
        else if (ct && w == 'Z') { if (!Busy()) DoUndo(); }
        else if (ct && (w == '0' || w == VK_NUMPAD0)) FitView(FALSE);
        else if (w == VK_ESCAPE) Tool(T_NONE);
        else if (!ct && w == 'P') Tool(g_tool == T_PEN ? T_NONE : T_PEN);
        else if (!ct && w == 'M') Tool(g_tool == T_MARK ? T_NONE : T_MARK);
        else if (!ct && w == 'B') Tool(g_tool == T_ERASE ? T_NONE : T_ERASE);
        else if (g_sel >= 0 && !Busy()) {
            if (w == VK_DELETE || w == VK_BACK) Remove1(g_sel);
            else if (w >= VK_LEFT && w <= VK_DOWN) { int s = sh ? 20 : 2; Part *p = &g_b->p[g_sel]; if (!(l & (1 << 30))) PushUndo();
                p->x += w == VK_LEFT ? -s : w == VK_RIGHT ? s : 0; p->y += w == VK_UP ? -s : w == VK_DOWN ? s : 0; p->dirty = TRUE; Changed(g_b); Redraw(); }
        }
        return 0;
    }
    case WM_DROPFILES: { HDROP d = (HDROP)w; if (!Busy()) { int n = DragQueryFileW(d, 0xFFFFFFFF, NULL, 0); WCHAR f[MAX_PATH]; for (int i = 0; i < n && i < 20; i++) if (DragQueryFileW(d, i, f, MAX_PATH)) AddFile(g_b, f); } DragFinish(d); return 0; }
    case WM_NAMEEND: EndName((BOOL)w); if (GetForegroundWindow() == h) SetFocus(h); return 0;
    case WM_CTLCOLOREDIT: SetTextColor((HDC)w, C_ITEM); SetBkColor((HDC)w, C_CARD); return (LRESULT)g_br;
    case WM_TIMER: if (w == T_SHARP) { KillTimer(h, T_SHARP); g_quick = FALSE; Redraw(); } return 0;
    case WM_SIZE: DropSnap(); EndName(TRUE); Redraw(); return 0;
    case WM_GETMINMAXINFO: ((MINMAXINFO *)l)->ptMinTrackSize.x = S(780); ((MINMAXINFO *)l)->ptMinTrackSize.y = S(360); return 0;
    case WM_CLOSE: DestroyWindow(h); return 0;
    case WM_DESTROY: {
        WINDOWPLACEMENT p = { sizeof p }; WCHAR v[16]; GetWindowPlacement(h, &p); RECT r = p.rcNormalPosition;
        #define PUT(k, n) (_snwprintf(v, 16, L"%d", n), WritePrivateProfileStringW(L"quadro", k, v, g_cfg))
        PUT(L"largura", MulDiv(r.right - r.left, 96, g_dpi)); PUT(L"altura", MulDiv(r.bottom - r.top, 96, g_dpi)); PUT(L"cheia", p.showCmd == SW_SHOWMAXIMIZED);
        Leave(); g_tool = T_NONE; g_w = NULL; g_ren = NULL; g_quick = FALSE;
        DeleteObject(g_font); DeleteObject(g_bold); DeleteObject(g_small); return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}
void Board_Theme(void) {
    if (g_br) DeleteObject(g_br);
    g_br = CreateSolidBrush(C_CARD); if (!g_w) return;
    BOOL dark = GetRValue(C_BG) < 128; COLORREF bg = C_BG, tx = C_TEXT;
    DwmSetWindowAttribute(g_w, 20, &dark, sizeof dark); DwmSetWindowAttribute(g_w, 35, &bg, sizeof bg); DwmSetWindowAttribute(g_w, 36, &tx, sizeof tx); Redraw();
}
static void ShowWin(void) {
    if (g_w) { if (IsIconic(g_w)) ShowWindow(g_w, SW_RESTORE); SetForegroundWindow(g_w); return; }
    g_w = CreateWindowExW(0, L"PainelLeveQuadro", L"Quadro de prints", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, 400, 300, NULL, NULL, g_hinst, NULL);
    g_dpi = GetDpiForWindow(g_w);
    #define FNT(px, wt) CreateFontW(-S(px), 0, 0, 0, wt, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI")
    g_font = FNT(14, FW_NORMAL); g_bold = FNT(16, FW_SEMIBOLD); g_small = FNT(12, FW_NORMAL);
    MONITORINFO mi = { sizeof mi }; GetMonitorInfoW(MonitorFromWindow(g_w, MONITOR_DEFAULTTONEAREST), &mi);
    int aw = mi.rcWork.right - mi.rcWork.left, ah = mi.rcWork.bottom - mi.rcWork.top, W = S(GetPrivateProfileIntW(L"quadro", L"largura", 1100, g_cfg)), H = S(GetPrivateProfileIntW(L"quadro", L"altura", 720, g_cfg));
    if (W > aw) W = aw;
    if (H > ah) H = ah;
    SetWindowPos(g_w, NULL, mi.rcWork.left + (aw - W) / 2, mi.rcWork.top + (ah - H) / 2, W, H, SWP_NOZORDER | SWP_NOACTIVATE);
    DragAcceptFiles(g_w, TRUE); Board_Theme();
    ShowWindow(g_w, GetPrivateProfileIntW(L"quadro", L"cheia", 0, g_cfg) ? SW_SHOWMAXIMIZED : SW_SHOW); SetForegroundWindow(g_w);
}
void Board_Open(const WCHAR *page, const WCHAR *key, const WCHAR *comp, const WCHAR *name, const WCHAR *addFile) {
    Board *b = Get(page, key); if (b && b->deleted) return;
    if (!b) {
        b = NewBoard(); static int seq; FILETIME t; GetSystemTimeAsFileTime(&t);
        _snwprintf(b->dir, MAX_PATH, L"%s\\q-%08lx%08lx%d", g_root, t.dwHighDateTime, t.dwLowDateTime, ++seq); CreateDirectoryW(b->dir, NULL);
        if (page) wcsncpy(b->page, page, 39);
        SYSTEMTIME n; GetLocalTime(&n); _snwprintf(b->name, N_MAX_CAPTION, L"Quadro %02d/%02d %02d:%02d", n.wDay, n.wMonth, n.wHour, n.wMinute);
    }
    if (!b->dirty && !b->saving) { if (comp && comp[0]) wcsncpy(b->comp, comp, 39); if (name && name[0]) wcsncpy(b->name, name, N_MAX_CAPTION - 1); }
    if (addFile && b->nadd < 8) wcsncpy(b->add[b->nadd++], addFile, MAX_PATH - 1);
    if (g_b != b) { Leave(); g_b = b; g_sel = -1; ClearUndo(); g_st[0] = 0; g_err = FALSE; }
    ShowWin(); for (int i = 0; i < b->n; i++) LoadPart(b, &b->p[i]);
    FitView(FALSE);
    if (b->page[0] && !b->dirty && !b->saving && !b->syncing && Notion_Enabled()) { b->syncing = TRUE; Status(b, FALSE, L"Abrindo..."); Notion_PrintsFetchAsync(g_msg, WM_BLIST, b->page, b->serial); }
    if (!b->syncing) { AddQueued(b); if (b->dirty) SaveSoon(3000); }
}
BOOL Board_Rename(const WCHAR *page, const WCHAR *key, const WCHAR *name) { Board *b = InMemory(page, key); if (!b && !page[0]) b = Get(page, key); if (!b) return FALSE; SetName(b, name); return TRUE; }
void Board_Delete(const WCHAR *page, const WCHAR *key) {
    Board *b = Get(page, key);
    if (!b) { if (page[0]) Notion_PageOpAsync(g_msg, WM_BPAGE, NPAGE_ARCHIVE, page, L"", 0); return; }
    if (b->saving) { b->deleted = TRUE; if (b == g_b && g_w) DestroyWindow(g_w); return; }
    b->dirty = FALSE; Forget(b);
}
static BOOL ResumeCb(const WCHAR *dir, void *v) {
    (void)v; if (InMemory(NULL, wcsrchr(dir, L'\\') + 1)) return FALSE;
    Board *b = LoadLocal(dir); if (!b) return FALSE;
    if (b->dirty) { WCHAR f[MAX_PATH]; PathOf(b, L"conjunto.png", f); Prints_SetBoard(KeyOf(b), b->page, b->comp, b->name, f, TRUE); SaveSoon(1000); } else FreeBoard(b);
    return FALSE;
}
void Board_Resume(void) { static BOOL done; if (done || !Notion_Enabled()) return; done = TRUE; EachDir(ResumeCb, NULL); }
static BOOL PruneCb(const WCHAR *dir, void *v) {           // quadro excluido no Notion ou em outro PC: apaga a copia deste
    const NPrints *l = v; if (InMemory(NULL, wcsrchr(dir, L'\\') + 1)) return FALSE;
    Board *b = LoadLocal(dir); if (!b) return FALSE;
    BOOL keep = b->dirty || !b->page[0]; for (int i = 0; i < l->nc; i++) keep |= !wcscmp(l->kids[i].id, b->page);
    FreeBoard(b); if (!keep) RemoveFolder(dir);
    return FALSE;
}
void Board_Prune(const NPrints *l) { if (l->ok == 1 && l->pageId[0] && l->nc < N_MAX_PRINTS) EachDir(PruneCb, (void *)l); }
void Board_Init(HINSTANCE hinst, const WCHAR *dir) {
    g_hinst = hinst; _snwprintf(g_root, MAX_PATH, L"%s\\prints", dir); _snwprintf(g_cfg, MAX_PATH, L"%s\\config.ini", dir);
    WNDCLASSW wc = {0}; wc.lpfnWndProc = MsgProc; wc.hInstance = hinst; wc.lpszClassName = L"PainelLeveQuadroMsg"; RegisterClassW(&wc);
    g_msg = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, hinst, NULL);
    wc.lpfnWndProc = Proc; wc.lpszClassName = L"PainelLeveQuadro"; wc.hIcon = LoadIconW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(1)); RegisterClassW(&wc);
}
void Board_Shutdown(void) {                                // o que nao der tempo fica gravado e vai na proxima vez
    if (g_w) DestroyWindow(g_w);
    ULONGLONG end = GetTickCount64() + 6000;
    for (;;) {
        BOOL busy = FALSE; for (Board *b = g_all; b; b = b->next) busy |= b->saving;
        if (!busy || GetTickCount64() > end) return;
        MSG m; MsgWaitForMultipleObjects(0, NULL, FALSE, 100, QS_ALLINPUT);
        while (PeekMessageW(&m, g_msg, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    }
}
