// Aba "Prints". Ver prints.h.
// Cada print e um bloco de imagem na pagina "Prints" do Notion; a legenda e a legenda da imagem no Notion.
// As imagens ficam guardadas em <pasta do app>\prints\<id do bloco>.<png|jpg|gif> para nao baixar de novo.

#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <objbase.h>
#include <commctrl.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
#include "checklist.h"
#include "notes.h"
#include "notion.h"
#include "prints.h"
#include "board.h"
#include "pix.h"

#define WM_LIST   (WM_APP + 1)
#define WM_OP     (WM_APP + 2)
#define SILENT    0x7FFFFFFF              // operacao sem aviso na barra
#define MAX_DL    3                       // downloads ao mesmo tempo

int WINAPI GdipCreateBitmapFromFile(const WCHAR *, void **);
int WINAPI GdipCreateBitmapFromHBITMAP(HBITMAP, HPALETTE, void **);
int WINAPI GdipGetImageWidth(void *, UINT *);
int WINAPI GdipGetImageHeight(void *, UINT *);
int WINAPI GdipGetImageThumbnail(void *, UINT, UINT, void **, void *, void *);
int WINAPI GdipDisposeImage(void *);
int WINAPI GdipCreateFromHDC(HDC, void **);
int WINAPI GdipDeleteGraphics(void *);
int WINAPI GdipSetInterpolationMode(void *, int);
int WINAPI GdipDrawImageRectI(void *, void *, int, int, int, int);
int WINAPI GdipSaveImageToStream(void *, IStream *, const CLSID *, const void *);
int WINAPI GdipCreateHBITMAPFromBitmap(void *, HBITMAP *, UINT32);

typedef struct {
    WCHAR id[40], cap[N_MAX_CAPTION], file[MAX_PATH];
    WCHAR link[40], bkey[40];             // quadro: pagina no Notion e pasta no PC (os dois vazios = print solto)
    char url[1800];
    void *thumb; int tw, th;
    int st;                               // 0 falta baixar, 1 baixando, 2 pronto, 3 erro
    BOOL pending, capDirty;               // pending: ainda subindo para o Notion
    unsigned key;                         // identifica um envio pendente
} Shot;

static HINSTANCE g_hinst;
static HWND g_msg, g_panel, g_capEdit;
static HFONT g_font, g_small;
static WNDPROC g_capOld;
static WCHAR g_dir[MAX_PATH], g_page[40], g_status[160];
static BOOL g_err, g_loading, g_again;    // g_again: um quadro mudou durante a leitura, ler de novo
#define IS_BOARD(s) ((s)->link[0] || (s)->bkey[0])
static Shot *g_s; static int g_n, g_cap = -1, g_scroll, g_dl;
static unsigned g_nextKey = 1;
static RECT g_area;

static void Notify(void) { if (g_panel) InvalidateRect(g_panel, NULL, FALSE); }
static void Status(BOOL err, const WCHAR *s) { g_err = err; wcsncpy(g_status, s, 159); Notify(); }

// ---------------------------------------------------------------- cache
const WCHAR *Prints_ExtOf(const BYTE *b, int n) {
    if (n > 3 && b[0] == 0xFF && b[1] == 0xD8) return L"jpg";
    if (n > 3 && b[0] == 'G' && b[1] == 'I' && b[2] == 'F') return L"gif";
    return L"png";
}
static BOOL FindCache(const WCHAR *id, WCHAR *out) {
    static const WCHAR *ext[] = { L"png", L"jpg", L"gif" };
    for (int k = 0; k < 3; k++) { _snwprintf(out, MAX_PATH, L"%s\\%s.%s", g_dir, id, ext[k]); if (GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES) return TRUE; }
    return FALSE;
}
static void FixExt(Shot *s) {             // download salvo como .png: troca a extensao pela do conteudo
    BYTE head[4] = {0}; FILE *f = _wfopen(s->file, L"rb"); if (!f) return;
    int n = (int)fread(head, 1, 4, f); fclose(f);
    WCHAR nw[MAX_PATH]; _snwprintf(nw, MAX_PATH, L"%s\\%s.%s", g_dir, s->id, Prints_ExtOf(head, n));
    if (wcscmp(nw, s->file) && MoveFileExW(s->file, nw, MOVEFILE_REPLACE_EXISTING)) wcscpy(s->file, nw);
}
static void LoadThumb(Shot *s) {
    if (s->thumb) return;
    void *img = NULL; UINT w = 0, h = 0;
    if (GdipCreateBitmapFromFile(s->file, &img) || !img) { s->st = 3; return; }
    GdipGetImageWidth(img, &w); GdipGetImageHeight(img, &h);
    if (w && h) {
        double k = 360.0 / w; if (h * k > 240) k = 240.0 / h; if (k > 1) k = 1;
        s->tw = (int)(w * k) ? (int)(w * k) : 1; s->th = (int)(h * k) ? (int)(h * k) : 1;
        GdipGetImageThumbnail(img, s->tw, s->th, &s->thumb, NULL, NULL);
    }
    GdipDisposeImage(img);
    s->st = s->thumb ? 2 : 3;
}
static void FreeShot(Shot *s) { if (s->thumb) GdipDisposeImage(s->thumb); s->thumb = NULL; }

static void StartDownloads(void) {
    for (int i = 0; i < g_n && g_dl < MAX_DL; i++) {
        Shot *s = &g_s[i];
        if (s->st || s->pending || !s->url[0]) continue;
        s->st = 1; g_dl++;
        NPrintOp *o = calloc(1, sizeof *o); o->op = NPRINT_DOWNLOAD;
        strcpy(o->url, s->url); wcscpy(o->id, s->id);
        _snwprintf(s->file, MAX_PATH, L"%s\\%s.png", g_dir, s->id); wcscpy(o->file, s->file);
        Notion_PrintOpAsync(g_msg, WM_OP, o, 0);
    }
}
static int Find(const WCHAR *id) { for (int i = 0; i < g_n; i++) if (!g_s[i].pending && !wcscmp(g_s[i].id, id)) return i; return -1; }

// ---------------------------------------------------------------- respostas do Notion
static void OnList(NPrints *p) {
    g_loading = FALSE;
    if (g_again) { g_again = FALSE; free(p); Prints_Refresh(); return; }
    if (p->ok != 1) { WCHAR m[160]; _snwprintf(m, 160, L"Sem Notion agora · %s", p->msg); free(p); Status(TRUE, m); return; }
    wcscpy(g_page, p->pageId);
    int pend = 0; for (int i = 0; i < g_n; i++) pend += g_s[i].pending;
    Shot *ns = calloc(pend + p->n + 1, sizeof(Shot)); int k = 0;
    for (int i = 0; i < g_n; i++) if (g_s[i].pending) ns[k++] = g_s[i];          // envios em andamento ficam no topo
    for (int j = p->n - 1; j >= 0; j--) {                                         // mais novo primeiro
        const WCHAR *lk = p->items[j].link; int dup = -1;
        for (int i = 0; i < k && lk[0]; i++) if (!wcscmp(ns[i].link, lk)) dup = i;
        if (dup >= 0) {                                                           // imagem antiga de um quadro ja listado
            if (!ns[dup].pending) { NPrintOp *o = calloc(1, sizeof *o); o->op = NPRINT_DELETE; wcscpy(o->id, p->items[j].id); Notion_PrintOpAsync(g_msg, WM_OP, o, SILENT); }
            continue;
        }
        Shot *s = &ns[k++]; int old = Find(p->items[j].id);
        if (old >= 0) { *s = g_s[old]; g_s[old].thumb = NULL; } else wcscpy(s->id, p->items[j].id);
        if (!s->capDirty) wcscpy(s->cap, p->items[j].caption);
        strcpy(s->url, p->items[j].url); wcscpy(s->link, lk);
        if (s->st != 1 && s->st != 2) s->st = FindCache(s->id, s->file) ? 2 : 0;
    }
    for (int i = 0; i < g_n; i++) FreeShot(&g_s[i]);
    free(g_s); g_s = ns; g_n = k;
    // apaga do cache o que nao esta mais no Notion
    WIN32_FIND_DATAW fd; WCHAR pat[MAX_PATH]; _snwprintf(pat, MAX_PATH, L"%s\\*.*", g_dir);
    HANDLE fh = FindFirstFileW(pat, &fd);
    if (fh != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            WCHAR id[64]; wcsncpy(id, fd.cFileName, 63); id[63] = 0; WCHAR *dot = wcsrchr(id, L'.'); if (dot) *dot = 0;
            BOOL keep = !wcsncmp(id, L"novo-", 5);
            for (int i = 0; i < g_n && !keep; i++) keep = !wcscmp(g_s[i].id, id);
            if (!keep) { WCHAR f[MAX_PATH]; _snwprintf(f, MAX_PATH, L"%s\\%s", g_dir, fd.cFileName); DeleteFileW(f); }
        } while (FindNextFileW(fh, &fd));
        FindClose(fh);
    }
    Board_Prune(p); free(p);
    Status(FALSE, g_n ? L"Sincronizado com o Notion" : L"Nenhum print ainda");
    StartDownloads();
}

static void OnOp(NPrintOp *o, unsigned key) {
    if (key == SILENT) { free(o); return; }
    if (o->op == NPRINT_DOWNLOAD) {
        g_dl--; int i = Find(o->id);
        if (i >= 0) { if (o->ok) { FixExt(&g_s[i]); g_s[i].st = 2; } else g_s[i].st = 3; }
        StartDownloads();
    } else if (o->op == NPRINT_UPLOAD) {
        int i = 0; while (i < g_n && !(g_s[i].pending && g_s[i].key == key)) i++;
        if (i < g_n) {
            Shot *s = &g_s[i];
            if (o->ok && o->id[0]) {
                if (o->page[0]) wcscpy(g_page, o->page);
                s->pending = FALSE; wcscpy(s->id, o->id);
                WCHAR nw[MAX_PATH]; const WCHAR *ext = wcsrchr(s->file, L'.'); _snwprintf(nw, MAX_PATH, L"%s\\%s%s", g_dir, s->id, ext ? ext : L".png");
                if (MoveFileExW(s->file, nw, MOVEFILE_REPLACE_EXISTING)) wcscpy(s->file, nw);
                Status(FALSE, L"Print salvo no Notion");
                if (s->cap[0]) {                                           // legenda escrita enquanto subia
                    NPrintOp *c = calloc(1, sizeof *c); c->op = NPRINT_CAPTION; wcscpy(c->id, s->id); wcscpy(c->caption, s->cap);
                    Notion_PrintOpAsync(g_msg, WM_OP, c, 0);
                }
            } else {
                WCHAR m[160]; _snwprintf(m, 160, L"Print não foi enviado · %s", o->msg); Status(TRUE, m);
                DeleteFileW(s->file); FreeShot(s); memmove(s, s + 1, (g_n - i - 1) * sizeof(Shot)); g_n--;
            }
        }
    } else if (o->op == NPRINT_CAPTION) {
        int i = Find(o->id); if (i >= 0 && o->ok) g_s[i].capDirty = FALSE;
        if (o->ok) Status(FALSE, L"Legenda salva no Notion"); else { WCHAR m[160]; _snwprintf(m, 160, L"Legenda não salva · %s", o->msg); Status(TRUE, m); }
    } else if (o->op == NPRINT_DELETE) {
        if (o->ok) Status(FALSE, L"Print movido para a lixeira do Notion");
        else { WCHAR m[160]; _snwprintf(m, 160, L"Não excluiu · %s", o->msg); Status(TRUE, m); Prints_Refresh(); }
    }
    free(o); Notify();
}

static LRESULT CALLBACK MsgProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_LIST) { OnList((NPrints *)l); return 0; }
    if (m == WM_OP) { OnOp((NPrintOp *)l, (unsigned)w); return 0; }
    return DefWindowProcW(h, m, w, l);
}

// ---------------------------------------------------------------- grade
#define HINT_H   MulDiv(40, g_dpi, 96)
static int g_dpi = 96;
static int SS(int v) { return MulDiv(v, g_dpi, 96); }
static void Grid(int *cols, int *tw, int *ih, int *th) {
    int w = g_area.right - g_area.left, gap = SS(8);
    *cols = w / SS(170); if (*cols < 1) *cols = 1;
    *tw = (w - (*cols - 1) * gap) / *cols; *ih = *tw * 62 / 100; *th = *ih + SS(26);
}
static RECT Tile(int i) {
    int cols, tw, ih, th; Grid(&cols, &tw, &ih, &th); int gap = SS(8);
    RECT r; r.left = g_area.left + (i % cols) * (tw + gap); r.top = g_area.top + HINT_H + (i / cols) * (th + gap) - g_scroll;
    r.right = r.left + tw; r.bottom = r.top + th; return r;
}
static RECT NewRect(void) {                                 // botao "Novo quadro"
    RECT r = { g_area.left, g_area.top + SS(2) - g_scroll, g_area.left + Pix_Width(L"+ Novo quadro", Pix_Px(g_dpi)) + SS(22), g_area.top + SS(32) - g_scroll }; return r;
}
static int MaxScroll(void) {
    int cols, tw, ih, th; Grid(&cols, &tw, &ih, &th);
    int rows = (g_n + cols - 1) / cols, total = HINT_H + rows * (th + SS(8)), vis = g_area.bottom - g_area.top;
    return total > vis ? total - vis : 0;
}

static void Fill(HDC dc, int l, int t, int r, int b, COLORREF c) { Pix_Box(dc, l, t, r, b, c, SS(2)); }
static void Text(HDC dc, HFONT f, COLORREF c, const WCHAR *t, int l, int top, int r, int b, UINT fl) {
    RECT rc = { l, top, r, b }; SelectObject(dc, f); SetTextColor(dc, c);
    DrawTextW(dc, t, -1, &rc, fl | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
}

void Prints_Paint(HDC dc, const RECT *area, int hot) {
    g_area = *area; if (g_scroll > MaxScroll()) g_scroll = MaxScroll();
    int save = SaveDC(dc);
    IntersectClipRect(dc, area->left, area->top, area->right + SS(8), area->bottom);   // + barra de rolagem
    SetBkMode(dc, TRANSPARENT);
    { RECT nb = NewRect(); BOOL h = hot == PRINT_NEWBOARD; int px = Pix_Px(g_dpi);
      Pix_Box(dc, nb.left, nb.top, nb.right, nb.bottom, h ? C_HOVER : C_CARD, px);
      Pix_Text(dc, C_TEXT, L"+ Novo quadro", nb.left + SS(11), nb.top + (nb.bottom - nb.top - 7 * px) / 2, px);
      Text(dc, g_small, C_DIM, Notion_Enabled() ? L"Ctrl+V cola  ·  clique abre  ·  botão direito: opções" : L"Configure o token do Notion para usar os prints",
           nb.right + SS(12), nb.top, area->right, nb.bottom, DT_LEFT); }
    int cols, tw, ih, th; Grid(&cols, &tw, &ih, &th);
    for (int i = 0; i < g_n; i++) {
        RECT r = Tile(i); Shot *s = &g_s[i];
        if (r.bottom < area->top || r.top > area->bottom) continue;
        Fill(dc, r.left, r.top, r.right, r.bottom, i == hot ? C_HOVER : C_CARD);
        RECT ir = { r.left + SS(6), r.top + SS(6), r.right - SS(6), r.top + ih };
        if (s->st == 2) LoadThumb(s);
        if (s->thumb) {
            double k = (double)(ir.right - ir.left) / s->tw; if (s->th * k > ir.bottom - ir.top) k = (double)(ir.bottom - ir.top) / s->th;
            int w = (int)(s->tw * k), h = (int)(s->th * k), x = ir.left + (ir.right - ir.left - w) / 2, y = ir.top + (ir.bottom - ir.top - h) / 2;
            void *g = NULL; int sv = SaveDC(dc);              // o GDI+ descarta o recorte do DC: um por imagem, e o recorte volta depois
            if (!GdipCreateFromHDC(dc, &g) && g) { GdipSetInterpolationMode(g, 7); GdipDrawImageRectI(g, s->thumb, x, y, w, h); GdipDeleteGraphics(g); }
            RestoreDC(dc, sv);
        } else Text(dc, g_small, C_DIM, s->st == 3 ? L"Não carregou" : L"Carregando...", ir.left, ir.top, ir.right, ir.bottom, DT_CENTER);
        if (IS_BOARD(s)) {                                                       // selo: dois prints lado a lado
            static const char *const art[7] = { "#######", "#..#..#", "#..#..#", "#..#..#", "#..#..#", "#..#..#", "#######" }; int px = Pix_Px(g_dpi), x = r.right - SS(8) - 11 * px, y = r.top + SS(8);
            Pix_Box(dc, x, y, x + 11 * px, y + 11 * px, C_TEXT, px); Pix_Draw(dc, C_BG, art, 7, x + 2 * px, y + 2 * px, px);
        }
        if (s->pending) Text(dc, g_small, C_TEXT, IS_BOARD(s) ? L"Falta enviar" : L"Enviando...", ir.left, ir.bottom - SS(22), ir.right - SS(6), ir.bottom, DT_RIGHT);
        if (i != g_cap)
            Text(dc, s->cap[0] ? g_font : g_small, s->cap[0] ? C_TEXT : C_DIM, s->cap[0] ? s->cap : L"Sem legenda",
                 r.left + SS(10), r.top + ih + SS(2), r.right - SS(8), r.bottom - SS(2), DT_LEFT);
    }
    if (!g_n && !g_loading && Notion_Enabled())
        Text(dc, g_font, C_DIM, L"Tire um print (Win+Shift+S) e aperte Ctrl+V aqui", area->left, area->top + HINT_H, area->right, area->top + HINT_H + SS(60), DT_CENTER);
    int ms = MaxScroll();
    if (ms > 0) {
        int vis = area->bottom - area->top, total = vis + ms, h = vis * vis / total, y = area->top + (vis - h) * g_scroll / ms;
        Fill(dc, area->right + SS(4), y, area->right + SS(7), y + h, C_DIM);
    }
    RestoreDC(dc, save);
}

int Prints_HitTest(int x, int y) {
    POINT p = { x, y }; if (!PtInRect(&g_area, p)) return -1;
    RECT nb = NewRect(); if (PtInRect(&nb, p)) return PRINT_NEWBOARD;
    for (int i = 0; i < g_n; i++) { RECT r = Tile(i); if (PtInRect(&r, p)) return i; }
    return -1;
}
void Prints_Wheel(int delta) {
    Prints_EndEdit(TRUE);
    g_scroll -= delta * SS(80) / WHEEL_DELTA; int m = MaxScroll();
    if (g_scroll > m) g_scroll = m;
    if (g_scroll < 0) g_scroll = 0;
    Notify();
}

// ---------------------------------------------------------------- colar
BYTE *Prints_ReadFile(const WCHAR *f, int *len) {
    FILE *fp = _wfopen(f, L"rb"); if (!fp) return NULL;
    fseek(fp, 0, SEEK_END); long n = ftell(fp); rewind(fp);
    BYTE *b = n > 0 && n < 19 * 1024 * 1024 ? malloc(n) : NULL;
    if (b && fread(b, 1, n, fp) != (size_t)n) { free(b); b = NULL; }
    fclose(fp); *len = (int)n; return b;
}
BYTE *Prints_EncodePng(HBITMAP hb, int *len) {
    static const CLSID pngId = { 0x557cf406, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
    void *img = NULL; IStream *st = NULL; BYTE *png = NULL;
    if (hb && !GdipCreateBitmapFromHBITMAP(hb, NULL, &img) && SUCCEEDED(CreateStreamOnHGlobal(NULL, TRUE, &st)) && !GdipSaveImageToStream(img, st, &pngId, NULL)) {
        HGLOBAL g; STATSTG ss; GetHGlobalFromStream(st, &g); *len = SUCCEEDED(st->lpVtbl->Stat(st, &ss, STATFLAG_NONAME)) ? (int)ss.cbSize.QuadPart : (int)GlobalSize(g);
        png = malloc(*len); if (png) memcpy(png, GlobalLock(g), *len);
        GlobalUnlock(g);
    }
    if (img) GdipDisposeImage(img);
    if (st) st->lpVtbl->Release(st);
    return png;
}
BYTE *Prints_ClipImage(HWND owner, int *len) {
    if (!OpenClipboard(owner)) return NULL;
    BYTE *data = NULL; HDROP hd = (HDROP)GetClipboardData(CF_HDROP); WCHAR f[MAX_PATH];
    if (hd && DragQueryFileW(hd, 0, f, MAX_PATH)) {                // arquivo de imagem copiado no Explorer
        const WCHAR *e = wcsrchr(f, L'.');
        if (e && (!_wcsicmp(e, L".png") || !_wcsicmp(e, L".jpg") || !_wcsicmp(e, L".jpeg"))) data = Prints_ReadFile(f, len);
    }
    if (!data) data = Prints_EncodePng((HBITMAP)GetClipboardData(CF_BITMAP), len);
    CloseClipboard(); return data;
}

BOOL Prints_Paste(void) {
    if (!Notion_Enabled()) { Status(TRUE, L"Configure o token do Notion para usar os prints"); return TRUE; }
    BOOL bmp = IsClipboardFormatAvailable(CF_BITMAP), drop = IsClipboardFormatAvailable(CF_HDROP);
    if (!bmp && !drop) { Status(TRUE, L"Não há imagem copiada (tire um print com Win+Shift+S)"); return FALSE; }
    int len = 0; BYTE *data = Prints_ClipImage(g_panel, &len);
    if (!data) { Status(TRUE, L"Só dá para colar PNG ou JPG de até 19 MB"); return TRUE; }
    Shot *ns = realloc(g_s, (g_n + 1) * sizeof(Shot)); if (!ns) { free(data); return TRUE; }
    g_s = ns; memmove(g_s + 1, g_s, g_n * sizeof(Shot)); g_n++;
    Shot *s = &g_s[0]; ZeroMemory(s, sizeof *s);
    s->pending = TRUE; s->key = g_nextKey++;
    _snwprintf(s->file, MAX_PATH, L"%s\\novo-%u.%s", g_dir, s->key, Prints_ExtOf(data, len));
    FILE *f = _wfopen(s->file, L"wb"); if (f) { fwrite(data, 1, len, f); fclose(f); }
    s->st = 2; g_scroll = 0;
    if (g_cap >= 0) g_cap++;
    NPrintOp *o = calloc(1, sizeof *o); o->op = NPRINT_UPLOAD; wcscpy(o->page, g_page);
    o->data = data; o->len = len; o->jpeg = data[0] == 0xFF;
    Notion_PrintOpAsync(g_msg, WM_OP, o, s->key);
    Status(FALSE, L"Enviando print para o Notion...");
    return TRUE;
}

// ---------------------------------------------------------------- legenda (caixa sobre o print)
void Prints_EndEdit(BOOL ok) {
    if (!g_capEdit) return;
    HWND e = g_capEdit; g_capEdit = NULL; int i = g_cap; g_cap = -1;
    WCHAR t[N_MAX_CAPTION]; GetWindowTextW(e, t, N_MAX_CAPTION); DestroyWindow(e);
    if (ok && i >= 0 && i < g_n && wcscmp(t, g_s[i].cap)) {
        Shot *s = &g_s[i]; BOOL bd = IS_BOARD(s);
        if (bd && !t[0]) { Notify(); return; }                          // quadro sempre tem nome
        wcscpy(s->cap, t);
        if (bd && Board_Rename(s->link, s->bkey, t)) { if (g_panel) SetFocus(g_panel); Notify(); return; }
        s->capDirty = TRUE;
        if (!g_s[i].pending) {
            NPrintOp *o = calloc(1, sizeof *o); o->op = NPRINT_CAPTION; wcscpy(o->id, g_s[i].id); wcscpy(o->caption, t); wcscpy(o->page, s->link);
            Notion_PrintOpAsync(g_msg, WM_OP, o, 0); Status(FALSE, L"Salvando legenda...");
        }
    }
    if (g_panel) SetFocus(g_panel);
    Notify();
}
static LRESULT CALLBACK CapProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_KEYDOWN && (w == VK_RETURN || w == VK_ESCAPE)) { Prints_EndEdit(w == VK_RETURN); return 0; }
    if (m == WM_CHAR && (w == L'\r' || w == 27)) return 0;
    if (m == WM_KILLFOCUS) { WNDPROC o = g_capOld; HWND p = GetParent(h); LRESULT r = CallWindowProcW(o, h, m, w, l); PostMessageW(p, WM_APP + 13, 0, 0); return r; }
    return CallWindowProcW(g_capOld, h, m, w, l);
}
static void BeginCaption(int i) {
    Prints_EndEdit(TRUE);
    if (i < 0 || i >= g_n || !g_panel) return;
    int cols, tw, ih, th; Grid(&cols, &tw, &ih, &th);
    RECT r = Tile(i);
    if (r.top < g_area.top) { g_scroll -= g_area.top - r.top; r = Tile(i); }
    if (r.bottom > g_area.bottom) { g_scroll += r.bottom - g_area.bottom; r = Tile(i); }
    g_cap = i;
    g_capEdit = CreateWindowExW(0, L"EDIT", g_s[i].cap, WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, r.left + SS(8), r.top + ih + SS(4), r.right - r.left - SS(16), SS(20),
                                g_panel, (HMENU)5, g_hinst, NULL);
    SendMessageW(g_capEdit, WM_SETFONT, (WPARAM)g_font, TRUE); SendMessageW(g_capEdit, EM_SETLIMITTEXT, N_MAX_CAPTION - 1, 0);
    SendMessageW(g_capEdit, EM_SETCUEBANNER, TRUE, (LPARAM)L"Legenda... (Enter salva)");
    g_capOld = (WNDPROC)SetWindowLongPtrW(g_capEdit, GWLP_WNDPROC, (LONG_PTR)CapProc);
    SetFocus(g_capEdit); SendMessageW(g_capEdit, EM_SETSEL, 0, -1);
    Notify();
}

// ---------------------------------------------------------------- acoes
static void OpenBoard(int i, const WCHAR *add) {                // i < 0: quadro novo
    WCHAR a[MAX_PATH] = L""; if (add) wcscpy(a, add);
    if (i < 0) { Board_Open(L"", L"", L"", L"", add ? a : NULL); return; }
    Shot s = g_s[i]; Board_Open(s.link, s.bkey, s.pending ? L"" : s.id, s.cap, add ? a : NULL);
}
void Prints_Open(int i) {
    if (i == PRINT_NEWBOARD) { OpenBoard(-1, NULL); return; }
    if (i >= 0 && i < g_n && IS_BOARD(&g_s[i])) { OpenBoard(i, NULL); return; }
    if (i < 0 || i >= g_n || g_s[i].st != 2) return;
    ShellExecuteW(NULL, L"open", g_s[i].file, NULL, NULL, SW_SHOWNORMAL);
}
static void Copy(int i) {
    void *img = NULL; HBITMAP hb = NULL;
    if (GdipCreateBitmapFromFile(g_s[i].file, &img) || !img) return;
    GdipCreateHBITMAPFromBitmap(img, &hb, 0xFFFFFFFF); GdipDisposeImage(img);
    if (hb && OpenClipboard(g_panel)) { EmptyClipboard(); if (!SetClipboardData(CF_BITMAP, hb)) DeleteObject(hb); CloseClipboard(); Status(FALSE, L"Imagem copiada"); }
    else if (hb) DeleteObject(hb);
}
static void Delete(int i) {
    Shot *s = &g_s[i];
    if (s->id[0]) { NPrintOp *o = calloc(1, sizeof *o); o->op = NPRINT_DELETE; wcscpy(o->id, s->id); Notion_PrintOpAsync(g_msg, WM_OP, o, 0); }
    if (IS_BOARD(s)) Board_Delete(s->link, s->bkey);
    DeleteFileW(s->file); FreeShot(s); memmove(s, s + 1, (g_n - i - 1) * sizeof(Shot)); g_n--;
    Status(FALSE, L"Excluindo...");
}
void Prints_Menu(int i, POINT pt) {
    if (i < 0 || i >= g_n) return;
    Prints_EndEdit(TRUE);
    BOOL ready = g_s[i].st == 2, sent = !g_s[i].pending, bd = IS_BOARD(&g_s[i]);
    HMENU m = CreatePopupMenu();
    if (bd) AppendMenuW(m, MF_STRING, 3, L"Abrir quadro");
    else {                                                        // escolher em que quadro entra
        HMENU q = CreatePopupMenu(); AppendMenuW(q, MF_STRING, 100, L"Novo quadro"); int c = 0;
        for (int k = 0; k < g_n && c < 25; k++) if (IS_BOARD(&g_s[k])) { if (!c++) AppendMenuW(q, MF_SEPARATOR, 0, NULL); WCHAR nm[70]; int o = 0; for (const WCHAR *t = g_s[k].cap; *t && o < 60; t++) { if (*t == L'&') nm[o++] = L'&'; nm[o++] = *t; } nm[o] = 0; AppendMenuW(q, MF_STRING, 101 + k, nm); }
        AppendMenuW(m, MF_POPUP | (ready ? 0 : MF_GRAYED), (UINT_PTR)q, L"Adicionar ao quadro");
    }
    AppendMenuW(m, MF_STRING, 1, bd ? L"Renomear" : g_s[i].cap[0] ? L"Editar legenda" : L"Escrever legenda");
    AppendMenuW(m, MF_STRING | (ready ? 0 : MF_GRAYED), 2, L"Copiar imagem");
    if (!bd) AppendMenuW(m, MF_STRING | (ready ? 0 : MF_GRAYED), 3, L"Abrir");
    AppendMenuW(m, MF_STRING | (sent && g_page[0] ? 0 : MF_GRAYED), 4, L"Abrir no Notion");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING | (sent || bd ? 0 : MF_GRAYED), 5, bd ? L"Excluir o quadro (vai para a lixeira do Notion)" : L"Excluir (vai para a lixeira do Notion)");
    int id = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_panel, NULL); DestroyMenu(m);
    if (id >= 100) OpenBoard(id == 100 ? -1 : id - 101, g_s[i].file);
    else if (id == 1) BeginCaption(i);
    else if (id == 2) Copy(i);
    else if (id == 3) Prints_Open(i);
    else if (id == 4) {
        WCHAR a[96], p[40]; int o = 0; for (const WCHAR *c = g_s[i].link[0] ? g_s[i].link : g_page; *c && o < 39; c++) if (*c != L'-') p[o++] = *c;
        p[o] = 0; _snwprintf(a, 96, L"--app=https://app.notion.com/p/%s", p);
        ShellExecuteW(NULL, L"open", L"msedge.exe", a, NULL, SW_SHOWNORMAL);
    } else if (id == 5) {
        HMENU c = CreatePopupMenu(); AppendMenuW(c, MF_STRING, 1, bd ? L"Sim, excluir o quadro inteiro" : L"Sim, excluir este print"); AppendMenuW(c, MF_STRING, 2, L"Cancelar");
        if (TrackPopupMenu(c, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_panel, NULL) == 1) Delete(i);
        DestroyMenu(c);
    }
    Notify();
}

// ---------------------------------------------------------------- interface
void Prints_Init(HINSTANCE hinst, const WCHAR *dir) {
    g_hinst = hinst; _snwprintf(g_dir, MAX_PATH, L"%s\\prints", dir); CreateDirectoryW(g_dir, NULL);
    WNDCLASSW wc = {0}; wc.lpfnWndProc = MsgProc; wc.hInstance = hinst; wc.lpszClassName = L"PainelLevePrints"; RegisterClassW(&wc);
    g_msg = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, hinst, NULL);
}
void Prints_Attach(HWND panel, HFONT font, HFONT small) { g_panel = panel; g_font = font; g_small = small; g_dpi = GetDpiForWindow(panel); }
void Prints_Detach(void) { Prints_EndEdit(TRUE); g_panel = NULL; }
void Prints_Refresh(void) {
    if (!Notion_Enabled() || g_loading) return;
    g_loading = TRUE; if (!g_n) Status(FALSE, L"Carregando do Notion...");
    Notion_PrintsFetchAsync(g_msg, WM_LIST, g_page, 0);
    Board_Resume();
}
void Prints_SetBoard(const WCHAR *key, const WCHAR *page, const WCHAR *comp, const WCHAR *name, const WCHAR *file, BOOL pending) {
    Prints_EndEdit(TRUE); int i = 0;
    while (i < g_n && !((page[0] && !wcscmp(g_s[i].link, page)) || (g_s[i].bkey[0] && !wcscmp(g_s[i].bkey, key)))) i++;
    Shot s; ZeroMemory(&s, sizeof s);
    if (i < g_n) { FreeShot(&g_s[i]); memmove(&g_s[i], &g_s[i + 1], (g_n - i - 1) * sizeof(Shot)); g_n--; }
    Shot *ns = realloc(g_s, (g_n + 1) * sizeof(Shot)); if (!ns) return;
    g_s = ns; memmove(g_s + 1, g_s, g_n * sizeof(Shot)); g_n++;
    wcscpy(s.id, comp); wcscpy(s.link, page); wcscpy(s.bkey, key); wcscpy(s.cap, name); s.pending = pending; wcscpy(s.file, file);
    if (!pending && comp[0]) {                                     // guarda a miniatura como as outras
        WCHAR f[MAX_PATH]; _snwprintf(f, MAX_PATH, L"%s\\%s.png", g_dir, comp);
        if (GetFileAttributesW(f) != INVALID_FILE_ATTRIBUTES || CopyFileW(file, f, FALSE)) wcscpy(s.file, f);
    }
    s.st = GetFileAttributesW(s.file) != INVALID_FILE_ATTRIBUTES ? 2 : 3;
    g_s[0] = s; if (g_loading) g_again = TRUE;
    Notify();
}
const WCHAR *Prints_Status(BOOL *error) { *error = g_err; return g_status; }
const WCHAR *Prints_PageId(void) { return g_page; }
