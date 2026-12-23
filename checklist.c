// Checklist diario do PainelLeve.
// Itens ficam salvos em checklist.txt (UTF-8): 1a linha "data=AAAA-MM-DD", depois "0|texto" ou "1|texto".
// Ao abrir num dia diferente do salvo, todas as marcacoes voltam a zero.
// Duas abas: Checklist e Notas (ver notes.h).
// Clique: marca/desmarca. Clique no X (ao passar o mouse): apaga. Caixa no rodape + Enter: adiciona. Esc: fecha.

#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <stdio.h>
#include <wchar.h>
#include <wctype.h>
#include <stdlib.h>
#include <shellapi.h>
#include <richedit.h>
#include "checklist.h"
#include "notion.h"
#include "notes.h"
#include "prints.h"
#include "board.h"
#include "pix.h"

// Com token do Notion configurado (ver notion.h), a lista vem da pagina "Checklist DD/MM" de hoje;
// sem token, sem pagina de hoje ou sem internet, usa a lista local (checklist.txt).

#define MAX_ITEMS N_MAX_ITEMS
#define MAX_TEXT  N_MAX_TEXT
#define ID_EDIT   1
#define ID_NOTES  2
#define WM_NFETCH (WM_APP + 10)
#define WM_NOP    (WM_APP + 11)

typedef NItem Item;                                          // id/header so usados no modo Notion

enum { MODE_LOCAL, MODE_LOADING, MODE_NOTION };
static int g_mode, g_gen;
static WCHAR g_status[128], g_pageId[40];                     // g_status: so avisos (carregando, salvando, erro)
static int g_tab;                                            // aba aberta: 0 Checklist, 1 Notas, 2 Prints
#define g_notes  (g_tab == 1)
#define g_prints (g_tab == 2)
static int g_printHot = -1;                                  // print sob o mouse
static int g_hot;                                            // botao do topo sob o mouse (H_*)
static BOOL g_pin;                                           // fixado: clicar fora nao fecha
static int g_userW[3], g_userH[3];                           // tamanho escolhido arrastando a borda (0 = automatico), por aba
static BOOL g_sizing;
static WCHAR g_cfg[MAX_PATH];                                // config.ini: [painel] guarda fixado e tamanhos
#define TABS_R (g_W - S(156))                                // fim das abas (depois vem noite, fixar, atualizar, abrir)
static BOOL g_night;                                         // cores da noite
static int g_right;                                          // borda direita do painel (fica no lugar ao trocar de aba)
enum { H_NONE, H_TAB1, H_TAB2, H_TAB3, H_REFRESH, H_OPEN, H_PIN, H_THEME, H_SIDE, H_NOTE = 100, H_NEW = 300, H_FMT = 400 };
static int g_drag = -1, g_downY, g_dragY, g_dropSec = -1;      // arrastar item entre secoes
static BOOL g_dragging;
static int g_nDrag = -1, g_nDrop;                            // arrastar nota na lista: qual e antes de que linha solta
static ULONGLONG g_sideLast;                                 // ultimo clique na divisoria (para o duplo clique)
static BOOL g_nMoving, g_sideDrag;                           // g_sideDrag: puxando a divisoria da lista de notas
static int g_side;                                           // fim da lista escolhido (0 = padrao)
static int g_target = -1;                                    // titulo de secao que recebe itens novos
static WCHAR g_targetName[N_MAX_TEXT] = L"Trabalho";         // lembrado entre aberturas

static HINSTANCE g_hinst;
static HFONT g_font, g_fontBold, g_fontSmall, g_fontDone, g_fontI, g_fontU, g_fontS, g_fontB;
static int g_dpi = 96;
static WCHAR g_file[MAX_PATH];
static Item g_items[MAX_ITEMS];
static int g_count, g_hover = -1, g_hoverX;
static HWND g_wnd, g_edit, g_noteEdit;
static HBRUSH g_editBr;
static WCHAR g_day[16];
static int g_W, g_H, g_x, g_y;
static ULONGLONG g_lastClose;

#define S(v) MulDiv((v), g_dpi, 96)
#define HEAD_H  S(92)                                        // abas + data + barra de progresso
#define NOTE_Y  S(54)                                        // onde comeca a aba Notas
#define SIDE_R  SideR()                                      // fim da coluna de notas (a divisoria pode ser arrastada)
#define ED_L    (SIDE_R + S(8))                              // inicio do cartao do texto
#define TB_Y    (NOTE_Y + S(6))                              // barra de formatacao
#define ITEM_H  S(30)
#define W_LIST  S(420)
#define W_NOTES S(600)
#define W_PRINTS S(480)
#define W_MIN  (g_tab == 1 ? S(500) : S(410))
#define W_TAB  (g_tab == 1 ? W_NOTES : g_tab == 2 ? W_PRINTS : W_LIST)
#define FOOT_H  S(74)                                       // avisos e gatinho + caixa de texto
#define BOX_Y   (g_H - S(50))                                // topo da caixa de texto
#define MIN_H   S(460)                                       // altura minima: trocar de aba nao faz o painel pular

static int SideR(void) {                                     // sempre sobra espaco para o texto e a barra de formatacao
    int v = g_side ? g_side : S(158), max = g_W - S(272); if (v > max) v = max; if (v < S(110)) v = S(110); return v;
}

typedef struct { UINT32 ver; void *cb; BOOL a, b; } GpStart;
int WINAPI GdiplusStartup(ULONG_PTR *, const GpStart *, void *);           // usado pela aba Prints

// ------------------------------------------------------------------ desenho no estilo 8-bit (ver pix.h)
#define PX Pix_Px(g_dpi)
#define Round(dc, l, t, r, b, c) Pix_Box(dc, l, t, r, b, c, PX)
static void Put(HDC dc, HFONT f, COLORREF c, const WCHAR *t, int l, int top, int r, int b, UINT flags) {
    RECT rc = { l, top, r, b }; SelectObject(dc, f); SetTextColor(dc, c);
    DrawTextW(dc, t, -1, &rc, flags | DT_NOPREFIX | (flags & DT_WORDBREAK ? 0 : DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS));
}

// Texto curto em letras de pixel; se faltar letra ou espaco, sai na fonte f.
static void Pix(HDC dc, HFONT f, COLORREF c, const WCHAR *t, int l, int top, int r, int b, UINT flags) {
    int px = PX, w = Pix_Width(t, px);
    if (w < 0 || w > r - l) { Put(dc, f, c, t, l, top, r, b, flags); return; }
    Pix_Text(dc, c, t, flags & DT_RIGHT ? r - w : flags & DT_CENTER ? l + (r - l - w) / 2 : l, top + (b - top - 7 * px) / 2, px);
}
typedef const char *const Art[9];
static Art A_LOOP = { ".####..", "#....#.", "#...###", "#....#.", "#......", ".#...#.", "..###.." };
static Art A_CAL = { ".#...#.", "#######", "#.....#", "#.#.#.#", "#.....#", "#.#.#.#", "#######" };
static Art A_BAG = { "..###..", ".#...#.", "#######", "#.....#", "###.###", "#.....#", "#######" };
static Art A_HOUSE = { "...#...", "..###..", ".#####.", "#######", ".#...#.", ".#.#.#.", ".#.#.#." };
static Art A_BALL = { ".......", "..###..", ".#####.", ".#####.", ".#####.", "..###..", "......." };
static Art A_EMPTY = { ".#####.", "#.....#", "#.....#", "#.....#", "#.....#", "#.....#", ".#####." };
static Art A_DONE = { ".#####.", "######.", "#####.#", "#.##.##", "##..###", "#######", ".#####." };
static Art A_X = { ".......", ".#...#.", "..#.#..", "...#...", "..#.#..", ".#...#.", "......." };
static Art A_PLUS = { ".......", "...#...", "...#...", ".#####.", "...#...", "...#...", "......." };
static Art A_NOTE = { "#####..", "#...##.", "#....#.", "#.##.#.", "#....#.", "#.##.#.", "######." };
static Art A_PIN = { ".#####.", "..###..", "..###..", ".#####.", "#######", "...#...", "...#..." };
static Art A_RELOAD = { "..###.#", ".#...##", "#...###", "#......", "#.....#", ".#...#.", "..###.." };
static Art A_OPEN = { "...####", ".....##", "##..#.#", "#..#..#", "#.....#", "#.....#", "#######" };
static Art A_MOON = { "..###..", ".##....", "##.....", "##.....", "##....#", ".#####.", "..###.." };
static Art A_SUN = { "...#...", ".#...#.", "..###..", "#.###.#", "..###..", ".#...#.", "...#..." };
static void Icon(HDC dc, Art a, COLORREF c, int l, int t, int r, int b) {      // 7 x 7 no meio da area
    int px = PX; Pix_Draw(dc, c, a, 7, l + (r - l - 7 * px) / 2, t + (b - t - 7 * px) / 2, px);
}

static void Today(WCHAR *out) { SYSTEMTIME t; GetLocalTime(&t); _snwprintf(out, 16, L"%04d-%02d-%02d", t.wYear, t.wMonth, t.wDay); }

static void Save(void) {
    if (g_mode != MODE_LOCAL) return;                        // lista do Notion nao sobrescreve a local
    FILE *f = _wfopen(g_file, L"w, ccs=UTF-8"); if (!f) return;
    fwprintf(f, L"data=%s\n", g_day);
    for (int i = 0; i < g_count; i++) fwprintf(f, L"%d|%s\n", g_items[i].done ? 1 : 0, g_items[i].text);
    fclose(f);
}

static void Load(void) {
    g_count = 0; g_day[0] = 0;
    FILE *f = _wfopen(g_file, L"r, ccs=UTF-8");
    if (f) {
        WCHAR line[MAX_TEXT + 16];
        while (fgetws(line, MAX_TEXT + 16, f)) {
            size_t n = wcslen(line); while (n && (line[n - 1] == L'\n' || line[n - 1] == L'\r')) line[--n] = 0;
            if (!wcsncmp(line, L"data=", 5)) { wcsncpy(g_day, line + 5, 15); g_day[15] = 0; continue; }
            if (n < 3 || line[1] != L'|' || g_count >= MAX_ITEMS) continue;
            ZeroMemory(&g_items[g_count], sizeof(Item));
            g_items[g_count].done = line[0] == L'1';
            wcsncpy(g_items[g_count].text, line + 2, MAX_TEXT - 1); g_items[g_count].text[MAX_TEXT - 1] = 0;
            g_count++;
        }
        fclose(f);
    }
    WCHAR today[16]; Today(today);
    if (wcscmp(today, g_day)) {                              // dia novo: desmarca tudo
        for (int i = 0; i < g_count; i++) g_items[i].done = FALSE;
        wcscpy(g_day, today); Save();
    }
}

static int g_rowY[MAX_ITEMS + 1];                            // topo de cada linha (a ultima posicao e a altura total)
#define TEXT_L S(46)
#define TEXT_R (g_W - S(44))
static void Layout(void) {                                   // textos longos quebram em varias linhas
    HDC dc = GetDC(NULL); HGDIOBJ o = SelectObject(dc, g_font); int y = 0;
    for (int i = 0; i < g_count; i++) {
        g_rowY[i] = y;
        if (g_items[i].header) { y += i ? S(38) : S(30); continue; }
        RECT r = { 0, 0, TEXT_R - TEXT_L, 0 };
        DrawTextW(dc, g_items[i].text, -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        int h = r.bottom + S(14); y += h < S(32) ? S(32) : h;
    }
    g_rowY[g_count] = y; SelectObject(dc, o); ReleaseDC(NULL, dc);
}
#define RowH(i) (g_rowY[(i) + 1] - g_rowY[i])
static int ListH(void) { return (g_count ? g_rowY[g_count] : S(40)) + S(8); }
static int g_scroll;                                         // rolagem da lista, em pixels
static int MaxScroll(void) { int v = ListH() - (g_H - HEAD_H - FOOT_H); return v > 0 ? v : 0; }
static void EndItemEdit(BOOL ok);
static void Arrange(void);
static void ClampScroll(void) { int m = MaxScroll(); if (g_scroll > m) g_scroll = m; if (g_scroll < 0) g_scroll = 0; }

static void Place(void) {                                    // altura acompanha os itens, encostado na barra
    RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int maxW = g_right - wa.left - S(12), maxH = wa.bottom - wa.top - S(24);
    g_W = g_userW[g_tab] ? g_userW[g_tab] : W_TAB;   // a largura vem antes de medir as linhas
    if (g_W < W_MIN) g_W = W_MIN;
    if (g_W > maxW) g_W = maxW;
    Layout();
    if (g_userH[g_tab]) g_H = g_userH[g_tab];
    else {
        g_H = HEAD_H + ListH() + FOOT_H; if (g_H < MIN_H) g_H = MIN_H;
        if (g_H > (wa.bottom - wa.top) * 3 / 4) g_H = (wa.bottom - wa.top) * 3 / 4;
    }
    if (g_H > maxH) g_H = maxH;
    g_y = wa.bottom - g_H - S(12);
    g_x = g_right - g_W;
    if (g_wnd) SetWindowPos(g_wnd, NULL, g_x, g_y, g_W, g_H, SWP_NOZORDER | SWP_NOACTIVATE);
    Arrange();
}

static void Arrange(void) {                                  // caixas filhas no lugar (depois de mudar o tamanho)
    ClampScroll();
    if (g_wnd) {
        SetWindowPos(g_edit, NULL, S(26), BOX_Y + S(9), g_W - S(52), S(20), SWP_NOZORDER | SWP_NOACTIVATE | (g_tab ? SWP_HIDEWINDOW : SWP_SHOWWINDOW));
        RECT n = { ED_L + S(10), TB_Y + S(40), g_W - S(26), g_H - S(44) };
        Notes_Show(g_notes ? &n : NULL);
        InvalidateRect(g_wnd, NULL, FALSE);
    }
}

static int RowFrom(int v) { for (int i = 0; i < g_count; i++) if (v >= g_rowY[i] && v < g_rowY[i + 1]) return i; return -1; }
static int RowAt(int y) {
    if (g_tab || y < HEAD_H || y >= g_H - FOOT_H) return -1;
    return RowFrom(y - HEAD_H + g_scroll);
}
static const int FMT[] = { 1, 2, 4, 8, 'h', 'b', 'n' };
static int FmtX(int k) { return ED_L + S(6) + k * S(32) + (k >= 4 ? S(10) : 0); }
static const WCHAR *TABS[3] = { L"Checklist", L"Notas", L"Prints" };
static int TabX(int k) {                                     // comeco da aba k (k = 3: fim da ultima)
    int w[3], sum = 0, x = S(14) + S(3);
    for (int i = 0; i < 3; i++) sum += w[i] = Pix_Width(TABS[i], PX);
    int pad = (TABS_R - S(14) - S(6) - sum) / 3;
    for (int i = 0; i < k; i++) x += w[i] + pad;
    return x;
}
static int HotAt(int x, int y) {                             // abas, botoes do topo, coluna de notas e formatacao
    if (g_notes && y >= NOTE_Y) {
        if (x >= S(14) && x < SIDE_R) {
            int k = (y - NOTE_Y - S(6)) / ITEM_H;
            if (y < NOTE_Y + S(6) || y >= g_H - S(36)) return H_NONE;
            if (x >= SIDE_R - S(3)) return H_SIDE;
            int i = Notes_At(k); if (i >= 0) return H_NOTE + i;
            return !k || Notes_At(k - 1) >= 0 ? H_NEW : H_NONE;
        }
        if (x >= SIDE_R && x < ED_L + S(3) && y < g_H - S(36)) return H_SIDE;
        if (y >= TB_Y && y < TB_Y + S(30)) for (int k = 0; k < 7; k++) if (x >= FmtX(k) && x < FmtX(k) + S(30)) return H_FMT + k;
        return H_NONE;
    }
    if (y < S(12) || y >= S(44)) return H_NONE;
    if (x >= g_W - S(44) && x < g_W - S(12)) return H_OPEN;
    if (x >= g_W - S(78) && x < g_W - S(46)) return H_REFRESH;
    if (x >= g_W - S(112) && x < g_W - S(80)) return H_PIN;
    if (x >= g_W - S(146) && x < g_W - S(114)) return H_THEME;
    if (x >= S(14) && x < TABS_R) return x < TabX(1) ? H_TAB1 : x < TabX(2) ? H_TAB2 : H_TAB3;
    return H_NONE;
}
static const WCHAR *NoEmoji(const WCHAR *t) { const WCHAR *c = t; while (*c && !iswalpha(*c)) c++; return *c ? c : t; }
static BOOL OnDelete(int x) { return x >= g_W - S(40); }

static void TopButton(HDC mem, int hot, Art a, int l, BOOL on) {
    if (on || g_hot == hot) Round(mem, l, S(12), l + S(32), S(44), on ? C_TEXT : C_HOVER);
    Icon(mem, a, on ? C_BG : g_hot == hot ? C_TEXT : C_DIM, l, S(12), l + S(32), S(44));
}
static void PaintTop(HDC mem) {
    { HBRUSH gb = CreateSolidBrush(C_TRACK);                  // pegador de redimensionar, no canto
      for (int k = 0; k < 3; k++) { RECT d = { S(3) + k * S(4), S(3), S(5) + k * S(4), S(5) }; FillRect(mem, &d, gb); RECT e = { S(3), S(3) + k * S(4), S(5), S(5) + k * S(4) }; FillRect(mem, &e, gb); }
      DeleteObject(gb); }
    Round(mem, S(14), S(12), TABS_R, S(44), C_CARD);
    for (int k = 0; k < 3; k++) {
        int l = TabX(k), r = TabX(k + 1);
        if (k == g_tab) Round(mem, l, S(15), r, S(41), C_TEXT);
        Pix(mem, g_fontBold, k == g_tab ? C_BG : g_hot == H_TAB1 + k ? C_TEXT : C_DIM, TABS[k], l, S(12), r, S(44), DT_CENTER);
    }
    TopButton(mem, H_THEME, g_night ? A_SUN : A_MOON, g_W - S(146), FALSE);
    TopButton(mem, H_PIN, A_PIN, g_W - S(112), g_pin);
    if (!Notion_Enabled()) return;
    TopButton(mem, H_REFRESH, A_RELOAD, g_W - S(78), FALSE);
    TopButton(mem, H_OPEN, A_OPEN, g_W - S(44), FALSE);
}
#define CAT_PX MulDiv(3, g_dpi, 96)

static int NoteRowY(int idx) {                               // topo da linha da nota idx na coluna (-1 = o botao Nova nota)
    int row = 0, i; while ((i = Notes_At(row)) >= 0 && i != idx) row++;
    return i >= 0 || idx < 0 ? NOTE_Y + S(6) + row * ITEM_H : -1;
}

static void PaintNotes(HDC mem) {
    // coluna de notas
    Round(mem, S(14), NOTE_Y, SIDE_R, g_H - S(36), C_CARD);
    int cur = Notes_Current();
    for (int i = 0; i < Notes_Count(); i++) {
        BOOL vis; const WCHAR *t = Notes_Title(i, &vis); int y = NoteRowY(i); if (!vis || y + ITEM_H > g_H - S(40)) continue;
        if (i == cur) Round(mem, S(18), y, SIDE_R - S(4), y + ITEM_H - S(2), C_TEXT);
        else if (g_hot == H_NOTE + i) Round(mem, S(18), y, SIDE_R - S(4), y + ITEM_H - S(2), C_HOVER);
        Icon(mem, i ? A_NOTE : A_PIN, i == cur ? C_BG : C_DIM, S(22), y, S(42), y + ITEM_H - S(2));
        Put(mem, i == cur ? g_fontBold : g_font, i == cur ? C_BG : C_TEXT, t, S(46), y, SIDE_R - S(8), y + ITEM_H - S(2), DT_LEFT);
    }
    { int y = NoteRowY(-1);
      if (y + ITEM_H <= g_H - S(40)) {
        if (g_hot == H_NEW) Round(mem, S(18), y, SIDE_R - S(4), y + ITEM_H - S(2), C_HOVER);
        Icon(mem, A_PLUS, g_hot == H_NEW ? C_TEXT : C_DIM, S(22), y, S(42), y + ITEM_H - S(2));
        Pix(mem, g_font, g_hot == H_NEW ? C_TEXT : C_DIM, L"Nova nota", S(46), y, SIDE_R - S(6), y + ITEM_H - S(2), DT_LEFT); } }
    if (g_hot == H_SIDE || g_sideDrag) Round(mem, SIDE_R + S(3), NOTE_Y + S(4), SIDE_R + S(6), g_H - S(40), C_TEXT);   // divisoria
    else for (int k = -1; k <= 1; k++) { int y = (NOTE_Y + g_H - S(36)) / 2 + k * S(7); Round(mem, SIDE_R + S(3), y, SIDE_R + S(5), y + S(2), C_DIM); }
    if (g_nMoving) {                                         // onde vai cair e a nota seguindo o cursor
        BOOL vis; int y = NOTE_Y + S(5) + g_nDrop * ITEM_H; Round(mem, S(18), y - S(1), SIDE_R - S(4), y + S(2), C_TEXT);
        y = g_dragY - ITEM_H / 2; Round(mem, S(24), y, SIDE_R + S(2), y + ITEM_H - S(2), C_HOVER); Pix_Frame(mem, S(24), y, SIDE_R + S(2), y + ITEM_H - S(2), C_TEXT, PX);
        Put(mem, g_font, C_TEXT, Notes_Title(g_nDrag, &vis), S(34), y, SIDE_R - S(4), y + ITEM_H - S(2), DT_LEFT);
    }
    // texto e barra de formatacao
    Round(mem, ED_L, NOTE_Y, g_W - S(14), g_H - S(36), C_CARD);
    int st8 = Notes_FormatState();
    static const WCHAR *lab[] = { L"B", L"I", L"U", L"S", L"T", L"\x2022", L"1." };
    HFONT fs[] = { g_fontB, g_fontI, g_fontU, g_fontS, g_fontBold, g_fontBold, g_fontBold };
    int on[] = { 1, 2, 4, 8, 256, 512, 1024 };
    for (int k = 0; k < 7; k++) {
        int x = FmtX(k); BOOL act = (st8 & on[k]) != 0;
        if (act) Round(mem, x, TB_Y, x + S(30), TB_Y + S(30), C_TEXT);
        else if (g_hot == H_FMT + k) Round(mem, x, TB_Y, x + S(30), TB_Y + S(30), C_HOVER);
        Put(mem, fs[k], act ? C_BG : g_hot == H_FMT + k ? C_TEXT : C_DIM, lab[k], x, TB_Y, x + S(30), TB_Y + S(29), DT_CENTER);
    }
    { int x = FmtX(4) - S(6); HPEN pn = CreatePen(PS_SOLID, 1, C_TRACK); HGDIOBJ o = SelectObject(mem, pn);
      MoveToEx(mem, x, TB_Y + S(7), NULL); LineTo(mem, x, TB_Y + S(23)); MoveToEx(mem, ED_L, TB_Y + S(35), NULL); LineTo(mem, g_W - S(14), TB_Y + S(35));
      SelectObject(mem, o); DeleteObject(pn); }
    BOOL err; const WCHAR *st = Notes_Status(&err);
    Put(mem, g_fontSmall, err ? C_WARN : C_DIM, st, ED_L + S(2), g_H - S(34), g_W - S(70), g_H - S(4), DT_LEFT);
    Pix_Cat(mem, g_W - S(62), g_H, CAT_PX, FALSE);
    int first, vis, tot; Notes_Scroll(&first, &vis, &tot);
    if (vis > 0 && tot > vis) {
        int top = TB_Y + S(40), h = g_H - S(44) - top, th = h * vis / tot; if (th < S(20)) th = S(20);
        if (first > tot - vis) first = tot - vis;
        int y = top + (h - th) * first / (tot - vis);
        Round(mem, g_W - S(21), y, g_W - S(18), y + th, C_DIM);
    }
}

static void PaintList(HDC mem) {
    // quantos faltam, data e um bloco por item (aceso = feito)
    static const WCHAR *dias[] = { L"Dom", L"Seg", L"Ter", L"Qua", L"Qui", L"Sex", L"Sáb" };
    int feitos = 0, total = 0;
    for (int i = 0; i < g_count; i++) if (!g_items[i].header) { total++; feitos += g_items[i].done; }
    int left = total - feitos; BOOL load = g_mode == MODE_LOADING;
    SYSTEMTIME t; GetLocalTime(&t);
    WCHAR title[64], date[32]; _snwprintf(date, 32, L"%s, %02d/%02d", dias[t.wDayOfWeek], t.wDay, t.wMonth);
    if (load || !total) wcscpy(title, L"Checklist");
    else if (!left) wcscpy(title, L"Tudo feito!");
    else _snwprintf(title, 64, left == 1 ? L"Falta %d item" : L"Faltam %d itens", left);
    Pix(mem, g_fontBold, C_TEXT, title, S(16), S(52), g_W - S(140), S(76), DT_LEFT);
    Pix(mem, g_fontSmall, C_DIM, date, g_W - S(180), S(52), g_W - S(16), S(76), DT_RIGHT);
    int bw = g_W - S(32), n = total ? total : 1, gap = n > 30 ? 1 : S(3);
    for (int i = 0; i < n; i++) {
        int l = S(16) + (bw + gap) * i / n, r = S(16) + (bw + gap) * (i + 1) / n - gap;
        Pix_Box(mem, l, S(79), r, S(86), i < feitos ? C_TEXT : C_TRACK, 0);
    }

    if (!g_count)
        Pix(mem, g_font, C_DIM, load ? L"Carregando..." : g_mode == MODE_NOTION ? L"Nada hoje." : L"Nenhum item. Escreva abaixo e tecle Enter.",
            S(16), HEAD_H, g_W - S(16), HEAD_H + S(40), DT_LEFT);

    HRGN clip = CreateRectRgn(0, HEAD_H, g_W, g_H - FOOT_H); SelectClipRgn(mem, clip); DeleteObject(clip);   // a lista rola por baixo do cabecalho
    for (int i = 0; i < g_count; i++) {
        int y = HEAD_H + g_rowY[i] - g_scroll, rh = RowH(i), b = y + rh;
        if (g_dragging && i == g_dropSec) {                  // secao que vai receber o item arrastado
            int end = i + 1; while (end < g_count && !g_items[end].header) end++;
            Round(mem, S(8), y + S(4), g_W - S(8), HEAD_H + g_rowY[end] - g_scroll, C_CARD);
        }
        if (b < HEAD_H || y > g_H - FOOT_H) continue;
        if (g_items[i].header) {                             // titulo de secao: icone, nome e quantos foram feitos
            const WCHAR *nome = NoEmoji(g_items[i].text); int k7 = 0, ok = 0, ty = b - S(28);
            for (int k = i + 1; k < g_count && !g_items[k].header; k++) { k7++; ok += g_items[k].done; }
            COLORREF c = i == g_target ? C_TEXT : C_DIM;
            Icon(mem, wcsstr(nome, L"bitos") ? A_LOOP : wcsstr(nome, L"Compromissos") ? A_CAL : wcsstr(nome, L"Trabalho") ? A_BAG : wcsstr(nome, L"Pessoal") ? A_HOUSE : A_BALL,
                 c, S(16), ty, S(34), b);
            BOOL hov = i == g_hover && g_mode == MODE_NOTION && !g_dragging;
            WCHAR cnt[24]; _snwprintf(cnt, 24, k7 ? L"%d/%d" : L"vazio", ok, k7);
            Pix(mem, g_fontBold, c, nome, TEXT_L, ty, g_W - (hov ? S(146) : S(80)), b, DT_LEFT);
            Pix(mem, g_fontSmall, hov ? C_TEXT : C_DIM, hov ? L"+ novo aqui" : cnt, g_W - S(144), ty, g_W - S(18), b, DT_RIGHT);
            continue;
        }
        if (i == g_hover) Round(mem, S(8), y + S(1), g_W - S(8), b - S(1), C_HOVER);
        BOOL done = g_items[i].done;
        Icon(mem, done ? A_DONE : A_EMPTY, done ? C_DIM : C_TEXT, S(16), y + S(1), S(34), y + S(31));
        Put(mem, done ? g_fontDone : g_font, done ? C_DIM : C_ITEM, g_items[i].text, TEXT_L, y + S(7), TEXT_R, b, DT_WORDBREAK | DT_LEFT);
        if (i == g_hover)                                    // X para apagar (so na linha sob o mouse)
            Icon(mem, A_X, OnDelete(g_hoverX) ? C_WARN : C_DIM, g_W - S(40), y + S(1), g_W - S(14), y + S(31));
    }
    if (g_dragging && g_drag >= 0) {                         // copia do item seguindo o cursor
        int y = g_dragY - S(17);
        Round(mem, S(12), y, g_W - S(12), y + S(34), C_TEXT);
        Put(mem, g_font, C_BG, g_items[g_drag].text, S(26), y, g_W - S(24), y + S(33), DT_LEFT);
    }
    if (MaxScroll() > 0) {                                   // barrinha de rolagem
        int vis = g_H - HEAD_H - FOOT_H, th = vis * vis / ListH(); if (th < S(20)) th = S(20);
        int ty = HEAD_H + (vis - th) * g_scroll / MaxScroll();
        Round(mem, g_W - S(6), ty, g_W - S(3), ty + th, C_DIM);
    }
    SelectClipRgn(mem, NULL);
    if (!load) Put(mem, g_fontSmall, g_mode == MODE_LOCAL ? C_WARN : C_DIM, g_status, S(16), BOX_Y - S(22), g_W - S(70), BOX_Y - S(2), DT_LEFT);
    Round(mem, S(14), BOX_Y, g_W - S(14), g_H - S(14), C_CARD);   // fundo da caixa de texto, com o gatinho em cima
    Pix_Cat(mem, g_W - S(68), BOX_Y, CAT_PX, total && !left);
}

static void Paint(HWND h) {
    PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
    RECT full; GetClientRect(h, &full);
    HDC mem = CreateCompatibleDC(dc); HBITMAP bmp = CreateCompatibleBitmap(dc, full.right, full.bottom); HGDIOBJ ob = SelectObject(mem, bmp);
    HBRUSH bg = CreateSolidBrush(C_BG); FillRect(mem, &full, bg); DeleteObject(bg);
    SetBkMode(mem, TRANSPARENT);
    PaintTop(mem);
    if (g_notes) PaintNotes(mem);
    else if (g_prints) {
        RECT a = { S(14), NOTE_Y, g_W - S(22), g_H - S(40) }; Prints_Paint(mem, &a, g_printHot);
        BOOL err; const WCHAR *st = Prints_Status(&err);
        Put(mem, g_fontSmall, err ? C_WARN : C_DIM, st, S(16), g_H - S(34), g_W - S(70), g_H - S(4), DT_LEFT);
        Pix_Cat(mem, g_W - S(62), g_H, CAT_PX, FALSE);
    } else PaintList(mem);
    BitBlt(dc, 0, 0, full.right, full.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, ob); DeleteObject(bmp); DeleteDC(mem);
    EndPaint(h, &ps);
}

static int FindHeader(const WCHAR *name) {
    for (int i = 0; i < g_count; i++) if (g_items[i].header && wcsstr(g_items[i].text, name)) return i;
    return -1;
}
static void SetStatusIdle(void);

static void AddFromEdit(void) {
    WCHAR t[MAX_TEXT]; GetWindowTextW(g_edit, t, MAX_TEXT);
    WCHAR *s = t; while (*s == L' ') s++;
    if (!*s || g_count >= MAX_ITEMS) return;
    for (WCHAR *c = s; *c; c++) if (*c == L'\n' || *c == L'\r') *c = L' ';
    if (g_mode == MODE_LOADING) return;
    ZeroMemory(&g_items[g_count], sizeof(Item));
    wcsncpy(g_items[g_count].text, s, MAX_TEXT - 1); g_items[g_count].text[MAX_TEXT - 1] = 0;
    if (g_mode == MODE_NOTION) {                             // aparece ja; o id chega quando o Notion recarregar
        // comeca com hora (9:00, 09h30...) -> Compromissos; o resto -> secao escolhida (clique no titulo)
        const WCHAR *tx = g_items[g_count].text;
        BOOL hora = iswdigit(tx[0]) && (tx[1] == L':' || tx[1] == L'h' || (iswdigit(tx[1]) && (tx[2] == L':' || tx[2] == L'h')));
        int sec = hora ? FindHeader(L"Compromissos") : -1;
        if (sec < 0) sec = g_target;
        Notion_AddAsync(g_wnd, WM_NOP, g_pageId, sec < 0 ? L"" : g_items[sec].after, tx);
        wcscpy(g_status, L"Salvando...");
    }
    g_count++; Save(); SetWindowTextW(g_edit, L""); Place();
}

static WCHAR g_cue[N_MAX_TEXT + 32];
static void SetStatusIdle(void) {                            // sem avisos; a caixa diz em qual secao o item novo entra
    g_status[0] = 0;
    wcscpy(g_cue, L"Novo item...");
    if (g_mode == MODE_NOTION && g_target >= 0) _snwprintf(g_cue, N_MAX_TEXT + 32, L"Novo item em %s...", NoEmoji(g_items[g_target].text));
    InvalidateRect(g_edit, NULL, TRUE);
}

static void OpenNotionPage(void) {                           // abre a pagina da aba atual como app do Edge
    WCHAR id[40], args[96]; int o = 0;
    const WCHAR *page = g_notes ? Notes_PageId() : g_prints ? Prints_PageId() : g_pageId; if (!page[0]) return;
    for (const WCHAR *c = page; *c && o < 39; c++) if (*c != L'-') id[o++] = *c;
    id[o] = 0;
    _snwprintf(args, 96, L"--app=https://app.notion.com/p/%s", id);
    ShellExecuteW(NULL, L"open", L"msedge.exe", args, NULL, SW_SHOWNORMAL);
}

static void PickTarget(void) {                               // reencontra a secao escolhida (ou Trabalho, ou a ultima)
    g_target = FindHeader(g_targetName);
    if (g_target < 0) g_target = FindHeader(L"Trabalho");
    if (g_target < 0) for (int i = g_count - 1; i >= 0 && g_target < 0; i--) if (g_items[i].header) g_target = i;
}

static void OnFetch(NResult *r) {
    if (r->gen != g_gen) { free(r); return; }               // resposta de uma abertura anterior
    if (r->ok == 1) {
        g_mode = MODE_NOTION;
        g_count = r->count; memcpy(g_items, r->items, sizeof(Item) * r->count);
        wcscpy(g_pageId, r->pageId); PickTarget();
        SetStatusIdle();
    } else {
        g_mode = MODE_LOCAL; Load();
        _snwprintf(g_status, 128, L"Lista local · %s", r->msg);
    }
    free(r); g_hover = -1; Place();
}

static void SetTab(int notes);
static void SaveSize(void) {
    static const WCHAR *k[6] = { L"largura_lista", L"altura_lista", L"largura_notas", L"altura_notas", L"largura_prints", L"altura_prints" };
    for (int t = 0; t < 3; t++) {
        WCHAR v[16]; _snwprintf(v, 16, L"%d", MulDiv(g_userW[t], 96, g_dpi)); WritePrivateProfileStringW(L"painel", k[t * 2], v, g_cfg);
        _snwprintf(v, 16, L"%d", MulDiv(g_userH[t], 96, g_dpi)); WritePrivateProfileStringW(L"painel", k[t * 2 + 1], v, g_cfg);
    }
}
static HWND g_itemEdit; static int g_editIdx = -1; static WNDPROC g_itemOld;
static void EndItemEdit(BOOL ok) {                           // grava (ok) ou desiste da edicao de um item
    if (!g_itemEdit) return;
    HWND e = g_itemEdit; g_itemEdit = NULL; int i = g_editIdx; g_editIdx = -1;
    WCHAR t[MAX_TEXT]; GetWindowTextW(e, t, MAX_TEXT); DestroyWindow(e);
    WCHAR *s = t; while (*s == L' ') s++;
    if (ok && *s && i >= 0 && i < g_count && wcscmp(s, g_items[i].text)) {
        wcsncpy(g_items[i].text, s, MAX_TEXT - 1);
        if (g_mode == MODE_NOTION) { Notion_EditAsync(g_wnd, WM_NOP, g_items[i].id, s); wcscpy(g_status, L"Salvando..."); }
        Save(); Place();
    }
    if (g_wnd) { InvalidateRect(g_wnd, NULL, FALSE); SetFocus(g_edit); }
}
static LRESULT CALLBACK ItemEditProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_KEYDOWN && (w == VK_RETURN || w == VK_ESCAPE)) { EndItemEdit(w == VK_RETURN); return 0; }
    if (m == WM_CHAR && (w == L'\r' || w == 27)) return 0;
    if (m == WM_KILLFOCUS) { WNDPROC o = g_itemOld; HWND p = GetParent(h); LRESULT r = CallWindowProcW(o, h, m, w, l); PostMessageW(p, WM_APP + 13, 0, 0); return r; }
    return CallWindowProcW(g_itemOld, h, m, w, l);
}
static void BeginItemEdit(int i) {
    EndItemEdit(TRUE);
    int y = HEAD_H + g_rowY[i] - g_scroll;
    g_editIdx = i;
    g_itemEdit = CreateWindowExW(0, L"EDIT", g_items[i].text, WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, TEXT_L - S(4), y + S(5), TEXT_R - TEXT_L + S(8), S(22), g_wnd, (HMENU)4, g_hinst, NULL);
    SendMessageW(g_itemEdit, WM_SETFONT, (WPARAM)g_font, TRUE); SendMessageW(g_itemEdit, EM_SETLIMITTEXT, MAX_TEXT - 1, 0);
    g_itemOld = (WNDPROC)SetWindowLongPtrW(g_itemEdit, GWLP_WNDPROC, (LONG_PTR)ItemEditProc);
    SetFocus(g_itemEdit); SendMessageW(g_itemEdit, EM_SETSEL, 0, -1);
}
static WNDPROC g_editOld;
static LRESULT CALLBACK EditProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_PAINT && !GetWindowTextLengthW(h)) {          // vazia: mostra em que secao o item novo entra
        LRESULT r = CallWindowProcW(g_editOld, h, m, w, l); RECT c; GetClientRect(h, &c);
        HideCaret(h); HDC dc = GetDC(h); SetBkMode(dc, TRANSPARENT);
        Pix(dc, g_font, C_DIM, g_cue, S(4), 0, c.right, c.bottom, DT_LEFT); ReleaseDC(h, dc); ShowCaret(h);
        return r;
    }
    if (m == WM_KEYDOWN && w == VK_TAB && GetKeyState(VK_CONTROL) < 0) { SetTab(1); return 0; }
    if (m == WM_KEYDOWN && w == VK_RETURN) { AddFromEdit(); return 0; }
    if (m == WM_MOUSEWHEEL) return SendMessageW(g_wnd, m, w, l);      // a roda rola a lista, mesmo com o foco na caixa
    if (m == WM_KEYDOWN && w == VK_ESCAPE) { Checklist_Close(); return 0; }
    if (m == WM_CHAR && (w == L'\r' || w == 27 || w == 9)) return 0;          // sem bipe
    if (m == WM_KILLFOCUS && (HWND)w != g_wnd) PostMessageW(g_wnd, WM_APP, 0, 0);
    return CallWindowProcW(g_editOld, h, m, w, l);
}

static int SecOf(int i) { for (; i >= 0; i--) if (g_items[i].header) return i; return -1; }
static int DropSecAt(int y) {                                // secao sob o cursor (acima da 1a linha = 1a secao)
    if (!g_count) return -1;
    int r = RowFrom((y < HEAD_H ? 0 : y - HEAD_H) + g_scroll); if (r < 0) r = g_count - 1;
    int sec = SecOf(r);
    if (sec < 0) for (int i = 0; i < g_count; i++) if (g_items[i].header) return i;
    return sec;
}
static void EndDrag(void) { g_drag = -1; g_dragging = FALSE; g_dropSec = -1; }

static void MoveItem(HWND h, int i, int sec) {               // move g_items[i] para o fim da secao "sec"
    Item it = g_items[i];
    Notion_MoveAsync(h, WM_NOP, g_pageId, it.id, g_items[sec].after, it.text, it.done);
    memmove(&g_items[i], &g_items[i + 1], (g_count - i - 1) * sizeof(Item)); g_count--;
    if (sec > i) sec--;
    int end = sec + 1; while (end < g_count && !g_items[end].header) end++;
    memmove(&g_items[end + 1], &g_items[end], (g_count - end) * sizeof(Item)); g_count++;
    g_items[end] = it; g_items[end].id[0] = 0;                // sem id ate recarregar
    wcscpy(g_status, L"Movendo...");
    PickTarget(); Layout(); InvalidateRect(h, NULL, FALSE);
}

static void BeginRename(int i) {
    int y = NoteRowY(i); if (y < 0) return;
    RECT r = { S(44), y + S(4), SIDE_R - S(8), y + ITEM_H - S(6) };
    Notes_BeginRename(i, &r, g_font);
}

static void SaveSide(void) { WCHAR v[16]; _snwprintf(v, 16, L"%d", MulDiv(g_side, 96, g_dpi)); WritePrivateProfileStringW(L"painel", L"largura_coluna", v, g_cfg); }
static void FitSide(void) {                                  // duplo clique na divisoria: largura do nome mais comprido
    HDC dc = GetDC(NULL); HGDIOBJ o = SelectObject(dc, g_fontBold); int w = 0, i; SIZE z; BOOL vis;
    for (int r = 0; (i = Notes_At(r)) >= 0; r++) for (int k = 0; k < 2; k++) {   // negrito (escolhida) e normal: vale a maior
        SelectObject(dc, k ? g_font : g_fontBold); const WCHAR *t = Notes_Title(i, &vis); GetTextExtentPoint32W(dc, t, (int)wcslen(t), &z); if (z.cx > w) w = z.cx; }
    SelectObject(dc, o); ReleaseDC(NULL, dc);
    int nova = Pix_Width(L"Nova nota", PX); if (nova > w) w = nova;
    g_side = S(46) + w + S(12);
    int need = g_side + S(272), maxW = g_right - S(12);      // painel estreito demais para o nome: alarga o painel junto
    if (need > g_W) { g_userW[1] = need < maxW ? need : maxW; SaveSize(); Place(); }
    SaveSide(); Arrange();
}
static void EndNoteDrag(void) { g_nDrag = -1; g_nMoving = FALSE; if (g_sideDrag) { g_sideDrag = FALSE; SaveSide(); } }

static void NoteMenu(HWND h, int i, POINT pt) {              // botao direito numa nota
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 1, L"Abrir no Notion");
    if (i) { AppendMenuW(m, MF_STRING, 2, L"Renomear"); AppendMenuW(m, MF_SEPARATOR, 0, NULL); AppendMenuW(m, MF_STRING, 3, L"Excluir (vai para a lixeira do Notion)"); }
    ClientToScreen(h, &pt);
    int id = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, NULL); DestroyMenu(m);
    if (id == 1) { Notes_Select(i); OpenNotionPage(); }
    else if (id == 2) BeginRename(i);
    else if (id == 3) {
        HMENU c = CreatePopupMenu(); BOOL vis;
        WCHAR q[128]; _snwprintf(q, 128, L"Sim, excluir \"%s\"", Notes_Title(i, &vis));
        AppendMenuW(c, MF_STRING, 1, q); AppendMenuW(c, MF_STRING, 2, L"Cancelar");
        if (TrackPopupMenu(c, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, NULL) == 1) Notes_Delete(i);
        DestroyMenu(c);
    }
    InvalidateRect(h, NULL, FALSE);
}

static void SetTab(int notes) {
    EndItemEdit(TRUE);
    if (notes == g_tab) return;
    Prints_EndEdit(TRUE);
    g_tab = notes; g_hover = -1; g_printHot = -1; Place(); SetFocus(g_tab == 1 ? g_noteEdit : g_tab == 2 ? g_wnd : g_edit);
    if (g_tab == 2) Prints_Refresh();
}

static void ApplyTheme(void) {
    Pix_SetNight(g_night);
    if (g_editBr) DeleteObject(g_editBr);
    g_editBr = CreateSolidBrush(C_CARD); Board_Theme();
    if (!g_wnd) return;
    COLORREF edge = C_TRACK; DwmSetWindowAttribute(g_wnd, 34, &edge, sizeof edge);
    Notes_Theme(C_CARD, C_ITEM);
    RedrawWindow(g_wnd, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

static LRESULT CALLBACK ListProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_PAINT: Paint(h); return 0;
    case WM_MOUSEWHEEL: {
        EndItemEdit(TRUE);
        if (g_prints) { Prints_Wheel(GET_WHEEL_DELTA_WPARAM(w)); return 0; }
        g_scroll -= GET_WHEEL_DELTA_WPARAM(w) * S(68) / WHEEL_DELTA; ClampScroll();
        POINT pt = { GET_X_LPARAM(l), GET_Y_LPARAM(l) }; ScreenToClient(h, &pt);
        if (g_dragging) g_dropSec = DropSecAt(pt.y); else g_hover = RowAt(pt.y);
        InvalidateRect(h, NULL, FALSE); return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_LBUTTONDOWN: {
        if (g_itemEdit) { EndItemEdit(TRUE); return 0; }
        int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l), i = RowAt(y);
        if (g_notes) {
            int hot = HotAt(x, y);
            if (hot == H_SIDE) {
                BOOL dbl = GetTickCount64() - g_sideLast < GetDoubleClickTime(); g_sideLast = dbl ? 0 : GetTickCount64();
                if (Notes_Renaming()) Notes_RenameCommit();
                if (dbl) FitSide(); else { g_sideDrag = TRUE; g_downY = x - SIDE_R; SetCapture(h); }
            } else if (hot >= H_NOTE && hot < H_NEW) { g_nDrag = hot - H_NOTE; g_nMoving = FALSE; g_downY = y; SetCapture(h); }
            return 0;
        }
        if (g_mode == MODE_NOTION && i >= 0 && !g_items[i].header && g_items[i].id[0] && !OnDelete(x)) {
            g_drag = i; g_downY = y; g_dragging = FALSE; SetCapture(h);
        }
        return 0;
    }
    case WM_RBUTTONUP: {
        int hot = HotAt(GET_X_LPARAM(l), GET_Y_LPARAM(l));
        if (g_prints) { int k = Prints_HitTest(GET_X_LPARAM(l), GET_Y_LPARAM(l)); POINT pt = { GET_X_LPARAM(l), GET_Y_LPARAM(l) }; ClientToScreen(h, &pt); Prints_Menu(k, pt); return 0; }
        if (g_notes && hot >= H_NOTE && hot < H_NEW) { POINT pt = { GET_X_LPARAM(l), GET_Y_LPARAM(l) }; NoteMenu(h, hot - H_NOTE, pt); }
        int i = RowAt(GET_Y_LPARAM(l));
        if (!g_notes && i >= 0 && !g_items[i].header && g_mode != MODE_LOADING && (g_mode == MODE_LOCAL || g_items[i].id[0])) {
            HMENU m = CreatePopupMenu(); AppendMenuW(m, MF_STRING, 1, L"Editar"); AppendMenuW(m, MF_STRING, 2, L"Excluir");
            POINT pt = { GET_X_LPARAM(l), GET_Y_LPARAM(l) }; ClientToScreen(h, &pt);
            int id = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, NULL); DestroyMenu(m);
            if (id == 1) BeginItemEdit(i);
            else if (id == 2) {
                if (g_mode == MODE_NOTION) { Notion_DeleteAsync(h, WM_NOP, g_items[i].id); wcscpy(g_status, L"Salvando..."); }
                memmove(&g_items[i], &g_items[i + 1], (g_count - i - 1) * sizeof(Item)); g_count--; g_hover = -1; Save(); if (g_mode == MODE_NOTION) PickTarget(); Place();
            }
        }
        return 0;
    }
    case WM_NOTIFY: if (((NMHDR *)l)->idFrom == ID_NOTES && ((NMHDR *)l)->code == EN_SELCHANGE) InvalidateRect(h, NULL, FALSE); return 0;
    case WM_SETCURSOR:
        if ((HWND)w == h && LOWORD(l) == HTCLIENT && g_notes) {
            POINT pt; GetCursorPos(&pt); ScreenToClient(h, &pt);
            if (g_sideDrag || HotAt(pt.x, pt.y) == H_SIDE) { SetCursor(LoadCursorW(NULL, IDC_SIZEWE)); return TRUE; }
        }
        break;
    case WM_CAPTURECHANGED:
        if ((HWND)l != h && (g_nDrag >= 0 || g_sideDrag)) { EndNoteDrag(); InvalidateRect(h, NULL, FALSE); }
        if ((HWND)l != h && g_dragging) { EndDrag(); InvalidateRect(h, NULL, FALSE); } return 0;
    case WM_MOUSEMOVE: {
        if (g_sideDrag) {
            int v = GET_X_LPARAM(l) - g_downY, max = g_W - S(272); if (v > max) v = max; if (v < S(110)) v = S(110);
            if (v != SIDE_R) { g_side = v; g_sideLast = 0; Arrange(); UpdateWindow(h); }
            return 0;
        }
        if (g_nDrag >= 0) {
            int y = GET_Y_LPARAM(l); if (!g_nMoving && abs(y - g_downY) > S(6)) g_nMoving = TRUE;
            if (g_nMoving) { int n = 0; while (Notes_At(n) >= 0) n++; g_dragY = y; g_nDrop = (y - NOTE_Y - S(6) + ITEM_H / 2) / ITEM_H; if (g_nDrop < 0 || y < NOTE_Y) g_nDrop = 0; if (g_nDrop > n) g_nDrop = n; InvalidateRect(h, NULL, FALSE); }
            return 0;
        }
        if (g_drag >= 0) {
            int y = GET_Y_LPARAM(l);
            if (!g_dragging && abs(y - g_downY) > S(6)) { g_dragging = TRUE; g_hover = -1; }
            if (g_dragging) { g_dragY = y; g_dropSec = DropSecAt(y); InvalidateRect(h, NULL, FALSE); return 0; }
        }
        int x = GET_X_LPARAM(l), i = RowAt(GET_Y_LPARAM(l)), hot = HotAt(x, GET_Y_LPARAM(l));
        if (hot != g_hot) { g_hot = hot; InvalidateRect(h, NULL, FALSE); }
        if (g_prints) { int ph = Prints_HitTest(x, GET_Y_LPARAM(l)); if (ph != g_printHot) { g_printHot = ph; InvalidateRect(h, NULL, FALSE); } }
        if (i != g_hover || (i >= 0 && OnDelete(x) != OnDelete(g_hoverX))) { g_hover = i; g_hoverX = x; InvalidateRect(h, NULL, FALSE); }
        g_hoverX = x;
        TRACKMOUSEEVENT tm = { sizeof tm, TME_LEAVE, h, 0 }; TrackMouseEvent(&tm);
        return 0;
    }
    case WM_MOUSELEAVE: g_hover = -1; g_hot = H_NONE; g_printHot = -1; InvalidateRect(h, NULL, FALSE); return 0;
    case WM_LBUTTONUP: {
        int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l), i = RowAt(y);
        if (g_nDrag >= 0 || g_sideDrag) {
            int n = g_nDrag, to = g_nDrop; BOOL was = g_nMoving || g_sideDrag, mv = g_nMoving;
            EndNoteDrag(); ReleaseCapture(); InvalidateRect(h, NULL, FALSE);
            if (mv) Notes_Move(n, to);
            if (was) return 0;                               // foi arrasto, nao clique
        }
        if (g_drag >= 0) {
            int from = g_drag, sec = g_dropSec; BOOL was = g_dragging;
            EndDrag(); ReleaseCapture();
            if (was) { if (sec >= 0 && sec != SecOf(from)) MoveItem(h, from, sec); else InvalidateRect(h, NULL, FALSE); return 0; }
        }
        switch (HotAt(x, y)) {
        case H_TAB1: SetTab(0); return 0;
        case H_TAB2: SetTab(1); return 0;
        case H_TAB3: SetTab(2); return 0;
        case H_REFRESH: if (Notion_Enabled()) { if (g_notes) Notes_Refresh(); else if (g_prints) Prints_Refresh(); else { wcscpy(g_status, L"Atualizando..."); Notion_FetchAsync(h, WM_NFETCH, ++g_gen); InvalidateRect(h, NULL, FALSE); } } return 0;
        case H_OPEN: if (Notion_Enabled()) OpenNotionPage(); return 0;
        case H_THEME: g_night = !g_night; WritePrivateProfileStringW(L"painel", L"noturno", g_night ? L"1" : L"0", g_cfg); ApplyTheme(); return 0;
        case H_PIN: g_pin = !g_pin; WritePrivateProfileStringW(L"painel", L"fixado", g_pin ? L"1" : L"0", g_cfg); InvalidateRect(h, NULL, FALSE); return 0;
        }
        if (g_prints) { Prints_EndEdit(TRUE); Prints_Open(Prints_HitTest(x, y)); return 0; }
        if (g_notes) {
            int hot = HotAt(x, y);
            if (hot == H_NEW) Notes_New();
            else if (hot >= H_FMT) Notes_Format(FMT[hot - H_FMT]);
            else if (hot >= H_NOTE && hot < H_NEW) {
                static ULONGLONG last; static int lastI = -1; int i = hot - H_NOTE;
                if (i == lastI && GetTickCount64() - last < 450 && i) BeginRename(i);   // duplo clique: renomear
                else Notes_Select(i);
                last = GetTickCount64(); lastI = i;
            }
            InvalidateRect(h, NULL, FALSE); return 0;
        }
        if (i >= 0 && g_items[i].header && g_mode == MODE_NOTION) {  // clique no titulo da secao: itens novos vao para ela
            g_target = i;
            wcsncpy(g_targetName, NoEmoji(g_items[i].text), N_MAX_TEXT - 1);   // guarda sem o emoji
            SetFocus(g_edit);
            SetStatusIdle(); InvalidateRect(h, NULL, FALSE); return 0;
        }
        if (i < 0 || g_items[i].header || g_mode == MODE_LOADING) return 0;
        if (g_mode == MODE_NOTION && !g_items[i].id[0]) return 0;   // item recem-criado, ainda sem id
        if (OnDelete(x)) {
            if (g_mode == MODE_NOTION) { Notion_DeleteAsync(h, WM_NOP, g_items[i].id); wcscpy(g_status, L"Salvando..."); }
            memmove(&g_items[i], &g_items[i + 1], (g_count - i - 1) * sizeof(Item)); g_count--; g_hover = -1; Save(); if (g_mode == MODE_NOTION) PickTarget(); Place();
        } else {
            g_items[i].done = !g_items[i].done;
            if (g_mode == MODE_NOTION) { Notion_ToggleAsync(h, WM_NOP, g_items[i].id, g_items[i].done); wcscpy(g_status, L"Salvando..."); }
            Save(); InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    }
    case WM_NFETCH: OnFetch((NResult *)l); return 0;
    case WM_NOP:
        if (!w || l != NOP_TOGGLE) { if (!w) wcscpy(g_status, L"Erro ao salvar"); Notion_FetchAsync(h, WM_NFETCH, g_gen); }
        else SetStatusIdle();
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)w; SetTextColor(dc, C_ITEM); SetBkColor(dc, C_CARD); return (LRESULT)g_editBr;
    }
    case WM_CTLCOLORSTATIC: {                                // caixa de notas enquanto carrega (so leitura)
        HDC dc = (HDC)w; SetTextColor(dc, C_DIM); SetBkColor(dc, C_CARD); return (LRESULT)g_editBr;
    }
    case WM_COMMAND:
        if (HIWORD(w) == EN_CHANGE && LOWORD(w) == ID_NOTES) Notes_Changed();
        if (HIWORD(w) == EN_CHANGE && LOWORD(w) == ID_EDIT) InvalidateRect((HWND)l, NULL, TRUE);   // a dica some ao digitar
        return 0;
    case WM_NOTES:
        if (w == 1) BeginRename((int)l);
        else if (w == 2) { Notes_RenameCommit(); if (!g_pin && GetForegroundWindow() != h) Checklist_Close(); }
        if (g_notes) InvalidateRect(h, NULL, FALSE); return 0;
    case WM_KEYDOWN:
        if (w == VK_ESCAPE) Checklist_Close();
        else if (g_prints && ((w == 'V' && GetKeyState(VK_CONTROL) < 0) || (w == VK_INSERT && GetKeyState(VK_SHIFT) < 0))) Prints_Paste();
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE) { if (!g_pin) Checklist_Close(); } else SetFocus(g_notes ? g_noteEdit : g_prints ? h : g_edit);
        return 0;
    case WM_NCHITTEST: {                                     // bordas da esquerda e de cima mudam o tamanho
        POINT pt = { GET_X_LPARAM(l), GET_Y_LPARAM(l) }; ScreenToClient(h, &pt); int e = S(6);
        if (pt.x < e && pt.y < e) return HTTOPLEFT;
        if (pt.x < e) return HTLEFT;
        if (pt.y < e) return HTTOP;
        return HTCLIENT;
    }
    case WM_NCLBUTTONDBLCLK:                                 // duplo clique na borda: volta ao tamanho automatico
        if (w == HTLEFT || w == HTTOP || w == HTTOPLEFT) {
            g_userW[g_tab] = g_userH[g_tab] = 0; SaveSize(); Place(); return 0;
        }
        break;
    case WM_GETMINMAXINFO: { MINMAXINFO *mm = (MINMAXINFO *)l; mm->ptMinTrackSize.x = W_MIN; mm->ptMinTrackSize.y = S(300); return 0; }
    case WM_ENTERSIZEMOVE: g_sizing = TRUE; EndItemEdit(TRUE); return 0;
    case WM_EXITSIZEMOVE: g_sizing = FALSE; SaveSize(); return 0;
    case WM_SIZE:
        if (g_sizing) {
            RECT wr; GetWindowRect(h, &wr); g_x = wr.left; g_y = wr.top;
            g_W = g_userW[g_tab] = LOWORD(l); g_H = g_userH[g_tab] = HIWORD(l);
            Layout(); Arrange(); UpdateWindow(h);
        }
        return 0;
    case WM_APP: if (!g_pin && GetForegroundWindow() != h) Checklist_Close(); return 0;
    case WM_APP + 13: if (!g_pin && GetForegroundWindow() != h) Checklist_Close(); else { EndItemEdit(TRUE); if (GetFocus() != h) Prints_EndEdit(TRUE); } return 0;
    case WM_DESTROY: EndNoteDrag(); g_wnd = NULL; g_edit = NULL; g_hover = -1; return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

void Checklist_Init(HINSTANCE hinst, HFONT font, int dpi, const WCHAR *file) {
    (void)font;                                              // o painel usa as proprias fontes, mais leves
    g_hinst = hinst; g_dpi = dpi;
    wcsncpy(g_file, file, MAX_PATH - 1);
    wcscpy(g_cfg, g_file); wcscpy(wcsrchr(g_cfg, L'\\') + 1, L"config.ini");
    g_pin = GetPrivateProfileIntW(L"painel", L"fixado", 0, g_cfg);
    g_userW[0] = S(GetPrivateProfileIntW(L"painel", L"largura_lista", 0, g_cfg)); g_userH[0] = S(GetPrivateProfileIntW(L"painel", L"altura_lista", 0, g_cfg));
    g_userW[1] = S(GetPrivateProfileIntW(L"painel", L"largura_notas", 0, g_cfg)); g_userH[1] = S(GetPrivateProfileIntW(L"painel", L"altura_notas", 0, g_cfg));
    g_userW[2] = S(GetPrivateProfileIntW(L"painel", L"largura_prints", 0, g_cfg)); g_userH[2] = S(GetPrivateProfileIntW(L"painel", L"altura_prints", 0, g_cfg));
    g_side = S(GetPrivateProfileIntW(L"painel", L"largura_coluna", 0, g_cfg));
    { WCHAR d[MAX_PATH]; wcscpy(d, g_file); *wcsrchr(d, L'\\') = 0; Prints_Init(hinst, d); Board_Init(hinst, d); }
    WCHAR notas[MAX_PATH]; wcscpy(notas, g_file); wcscpy(wcsrchr(notas, L'\\') + 1, L"notas.txt"); Notes_Init(hinst, notas);
    ULONG_PTR tok; GpStart gs = { 1, NULL, FALSE, FALSE }; GdiplusStartup(&tok, &gs, NULL);
    #define FONT(px, peso, risco, nome) CreateFontW(-S(px), 0, 0, 0, peso, 0, 0, risco, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, nome)
    g_font = FONT(14, FW_NORMAL, 0, L"Segoe UI");
    g_fontDone = FONT(14, FW_NORMAL, 1, L"Segoe UI");        // riscada: itens feitos
    g_fontBold = FONT(13, FW_SEMIBOLD, 0, L"Segoe UI");
    g_fontSmall = FONT(12, FW_NORMAL, 0, L"Segoe UI");
    g_fontB = FONT(14, FW_BOLD, 0, L"Segoe UI");             // botoes de formatacao
    g_fontI = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, 1, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_fontU = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, 0, 1, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_fontS = FONT(14, FW_NORMAL, 1, L"Segoe UI");
    {   // sem escolha gravada, acompanha o modo claro/escuro do Windows
        DWORD light = 1, n = sizeof light; RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, NULL, &light, &n);
        g_night = GetPrivateProfileIntW(L"painel", L"noturno", !light, g_cfg);
    }
    ApplyTheme();
    WNDCLASSW wc = {0}; wc.lpfnWndProc = ListProc; wc.hInstance = hinst; wc.lpszClassName = L"PainelLeveChecklist";
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW); RegisterClassW(&wc);
}

void Checklist_Close(void) {
    if (!g_wnd) return;
    EndItemEdit(TRUE); Notes_Closing(); Prints_Detach();
    g_lastClose = GetTickCount64();
    HWND w = g_wnd; g_wnd = NULL; DestroyWindow(w);
}

void Checklist_Shutdown(void) { Checklist_Close(); Notes_Shutdown(); Board_Shutdown(); }

void Checklist_Toggle(void) {
    if (g_wnd) { Checklist_Close(); return; }
    if (GetTickCount64() - g_lastClose < 400) return;         // o clique que fechou nao reabre
    g_gen++; g_scroll = 0;
    if (Notion_Enabled()) { g_mode = MODE_LOADING; g_count = 0; wcscpy(g_status, L"Carregando..."); }
    else { g_mode = MODE_LOCAL; g_status[0] = 0; Load(); }
    g_W = W_TAB;
    RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    POINT cur; GetCursorPos(&cur);
    g_x = cur.x - W_LIST / 2;
    if (g_x + W_LIST > wa.right - S(12)) g_x = wa.right - W_LIST - S(12);
    if (g_x < wa.left + S(12)) g_x = wa.left + S(12);
    g_right = g_x + W_LIST;                                  // a aba Notas, mais larga, cresce para a esquerda
    if (g_right - W_NOTES < wa.left + S(12)) g_right = wa.left + S(12) + W_NOTES;
    Place();
    g_wnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"PainelLeveChecklist", L"Checklist diário", WS_POPUP | WS_CLIPCHILDREN,
                            g_x, g_y, g_W, g_H, NULL, NULL, g_hinst, NULL);
    int corner = 2; DwmSetWindowAttribute(g_wnd, 33, &corner, sizeof corner);
    COLORREF edge = C_TRACK; DwmSetWindowAttribute(g_wnd, 34, &edge, sizeof edge);
    g_edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                             S(26), BOX_Y + S(9), g_W - S(52), S(20), g_wnd, (HMENU)ID_EDIT, g_hinst, NULL);
    SendMessageW(g_edit, WM_SETFONT, (WPARAM)g_font, TRUE);
    SendMessageW(g_edit, EM_SETLIMITTEXT, MAX_TEXT - 1, 0);
    { WCHAR st[128]; wcscpy(st, g_status); SetStatusIdle(); wcscpy(g_status, st); }
    g_editOld = (WNDPROC)SetWindowLongPtrW(g_edit, GWLP_WNDPROC, (LONG_PTR)EditProc);
    g_noteEdit = Notes_Create(g_wnd, C_CARD, C_ITEM);
    ShowWindow(g_wnd, SW_SHOW); SetForegroundWindow(g_wnd); Place(); SetFocus(g_notes ? g_noteEdit : g_prints ? g_wnd : g_edit);
    Prints_Attach(g_wnd, g_font, g_fontSmall); if (g_prints) Prints_Refresh();
    if (g_mode == MODE_LOADING) Notion_FetchAsync(g_wnd, WM_NFETCH, g_gen);
}
