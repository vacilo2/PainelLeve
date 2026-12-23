// Aba "Notas". Ver notes.h.
// Varias notas: "Geral" e a propria pagina "Bloco de notas"; as outras sao subpaginas dela. Uma caixa RichEdit mostra a
// nota aberta, com negrito, italico, sublinhado, tachado, titulo e listas, que vao para o Notion com a mesma formatacao.
// Salva 1,2 s depois da ultima tecla, ao trocar de nota ou de aba e ao fechar. Enquanto o texto nao chega ao Notion,
// uma copia fica em notas*.txt; se o app fechar antes, ela e juntada ao fim da nota na proxima leitura.

#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <richedit.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
#include "checklist.h"
#include "notes.h"
#include "notion.h"

#define WM_FETCHED (WM_APP + 1)
#define WM_SAVED   (WM_APP + 2)
#define WM_PAGEOP  (WM_APP + 3)
#define MAX_NOTES  200000
#define HEAD_SP    120                    // espaco antes do paragrafo (twips) que marca um titulo
#define TXT_SIZE   200                    // 10 pt
#define HEAD_SIZE  280                    // 14 pt
#define IS_RUN(c) ((c) >= N_RUN && (c) < N_RUN + 32)

typedef struct {
    WCHAR id[40], title[80];
    NNote *base;                          // o que esta no Notion, pelo que sabemos
    WCHAR *text;                          // texto atual, codificado (ver notion.h), linhas com \n
    BOOL dirty, loading, gone, err;
    unsigned ver, savingVer;
    HANDLE saving;
    WCHAR status[160];
} Note;

static HINSTANCE g_hinst;
static HWND g_msg, g_edit, g_ren;         // g_msg: janela invisivel, vive mais que o painel; g_ren: caixa de renomear
static WNDPROC g_old, g_renOld;
static WCHAR g_file[MAX_PATH];
static Note g_n[N_MAX_NOTES + 1];         // [0] = Geral (a raiz)
static int g_nn = 1, g_cur, g_renIdx = -1;
static BOOL g_setting, g_busyOp;
static COLORREF g_ink = RGB(42, 29, 0);

static void Notify(void) { if (g_edit) PostMessageW(GetParent(g_edit), WM_NOTES, 0, 0); }
static void Status(int i, BOOL err, const WCHAR *s) { g_n[i].err = err; wcsncpy(g_n[i].status, s, 159); if (i == g_cur) Notify(); }
static void SetText(int i, WCHAR *t) { free(g_n[i].text); g_n[i].text = t; }

// ---------------------------------------------------------------- rascunho local
static void DraftPath(int i, WCHAR *out) {
    wcscpy(out, g_file);
    if (i) { WCHAR *dot = wcsrchr(out, L'.'); _snwprintf(dot, MAX_PATH - (dot - out), L"-%.8s.txt", g_n[i].id); }
}
static void DraftWrite(int i) {           // grava ao lado e troca, para nunca ficar pela metade
    WCHAR f[MAX_PATH], tmp[MAX_PATH + 8]; DraftPath(i, f);
    const WCHAR *t = g_n[i].text;
    if (!t || !t[0]) { DeleteFileW(f); return; }
    _snwprintf(tmp, MAX_PATH + 8, L"%s.tmp", f);
    int n = WideCharToMultiByte(CP_UTF8, 0, t, -1, NULL, 0, NULL, NULL); char *u = malloc(n);
    WideCharToMultiByte(CP_UTF8, 0, t, -1, u, n, NULL, NULL);
    FILE *fp = _wfopen(tmp, L"wb");
    if (fp) { BOOL ok = fwrite(u, 1, n - 1, fp) == (size_t)(n - 1); ok = !fclose(fp) && ok; if (ok) MoveFileExW(tmp, f, MOVEFILE_REPLACE_EXISTING); }
    free(u);
}
static WCHAR *DraftRead(int i) {          // rascunho antigo, sem codigos, vira texto comum
    WCHAR f[MAX_PATH]; DraftPath(i, f);
    FILE *fp = _wfopen(f, L"rb"); if (!fp) return _wcsdup(L"");
    fseek(fp, 0, SEEK_END); long n = ftell(fp); rewind(fp);
    char *u = malloc(n + 1); n = (long)fread(u, 1, n, fp); u[n] = 0; fclose(fp);
    WCHAR *w = calloc(n + 1, sizeof(WCHAR)), *o = w; MultiByteToWideChar(CP_UTF8, 0, u, -1, w, n + 1); free(u);
    for (WCHAR *c = w; *c; c++) if (*c != L'\r' && *c != 0xFEFF) *o++ = *c;
    *o = 0;
    if (w[0] && !IS_RUN(w[1]) && w[1] != L'\n' && w[1]) {      // formato da versao 3 (texto puro): codifica cada linha
        size_t len = wcslen(w), lines = 1; for (WCHAR *c = w; *c; c++) lines += *c == L'\n';
        WCHAR *e = malloc((len + lines * 2 + 1) * sizeof(WCHAR)), *d = e, *c = w;
        for (;;) { *d++ = L'p'; if (*c && *c != L'\n') *d++ = N_RUN; while (*c && *c != L'\n') *d++ = *c++; if (!*c) break; *d++ = *c++; }
        *d = 0; free(w); return e;
    }
    return w;
}
static void DraftDelete(int i) { WCHAR f[MAX_PATH]; DraftPath(i, f); DeleteFileW(f); }

// ---------------------------------------------------------------- caixa de texto (RichEdit) <-> texto codificado
static int Flags(const CHARFORMAT2W *cf) {
    return (cf->dwEffects & CFE_BOLD ? 1 : 0) | (cf->dwEffects & CFE_ITALIC ? 2 : 0) | (cf->dwEffects & CFE_UNDERLINE ? 4 : 0) |
           (cf->dwEffects & CFE_STRIKEOUT ? 8 : 0) | (!_wcsicmp(cf->szFaceName, L"Consolas") ? 16 : 0);
}
static WCHAR ParaType(const PARAFORMAT2 *pf) {
    return pf->wNumbering == PFN_BULLET ? L'b' : pf->wNumbering == PFN_ARABIC ? L'n' : pf->dySpaceBefore == HEAD_SP ? L'h' : L'p';
}
static void SetPara(LONG a, LONG b, WCHAR type) {          // tipo do paragrafo, e tamanho da letra para titulo
    PARAFORMAT2 pf = { sizeof pf };
    pf.dwMask = PFM_NUMBERING | PFM_NUMBERINGSTYLE | PFM_NUMBERINGSTART | PFM_NUMBERINGTAB | PFM_OFFSET | PFM_STARTINDENT | PFM_SPACEBEFORE | PFM_SPACEAFTER;
    pf.wNumbering = type == L'b' ? PFN_BULLET : type == L'n' ? PFN_ARABIC : 0;
    pf.wNumberingStyle = PFNS_PERIOD; pf.wNumberingStart = 1;
    pf.wNumberingTab = pf.dxOffset = pf.wNumbering ? 300 : 0;
    pf.dySpaceBefore = type == L'h' ? HEAD_SP : 0; pf.dySpaceAfter = type == L'h' ? 40 : 0;
    SendMessageW(g_edit, EM_SETSEL, a, b); SendMessageW(g_edit, EM_SETPARAFORMAT, 0, (LPARAM)&pf);
    CHARFORMAT2W cf = { sizeof cf }; cf.dwMask = CFM_SIZE; cf.yHeight = type == L'h' ? HEAD_SIZE : TXT_SIZE;
    SendMessageW(g_edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
}
static void SetRun(LONG a, LONG b, int fl, int mask) {
    CHARFORMAT2W cf = { sizeof cf };
    cf.dwMask = (mask & 1 ? CFM_BOLD : 0) | (mask & 2 ? CFM_ITALIC : 0) | (mask & 4 ? CFM_UNDERLINE : 0) | (mask & 8 ? CFM_STRIKEOUT : 0) | (mask & 16 ? CFM_FACE : 0);
    cf.dwEffects = (fl & 1 ? CFE_BOLD : 0) | (fl & 2 ? CFE_ITALIC : 0) | (fl & 4 ? CFE_UNDERLINE : 0) | (fl & 8 ? CFE_STRIKEOUT : 0);
    wcscpy(cf.szFaceName, fl & 16 ? L"Consolas" : L"Segoe UI");
    SendMessageW(g_edit, EM_SETSEL, a, b); SendMessageW(g_edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
}
static void BaseFormat(UINT scf) {
    CHARFORMAT2W cf = { sizeof cf };
    cf.dwMask = CFM_FACE | CFM_SIZE | CFM_COLOR | CFM_CHARSET | CFM_BOLD | CFM_ITALIC | CFM_UNDERLINE | CFM_STRIKEOUT;
    wcscpy(cf.szFaceName, L"Segoe UI"); cf.yHeight = TXT_SIZE; cf.crTextColor = g_ink; cf.bCharSet = DEFAULT_CHARSET;
    SendMessageW(g_edit, EM_SETCHARFORMAT, scf, (LPARAM)&cf);
}

typedef struct { CHARRANGE sel; int top; BOOL vis; } View;
static void Freeze(View *v) {
    g_setting = TRUE; v->vis = (GetWindowLongPtrW(g_edit, GWL_STYLE) & WS_VISIBLE) != 0;   // WM_SETREDRAW TRUE mostra uma caixa escondida (outra aba)
    if (v->vis) SendMessageW(g_edit, WM_SETREDRAW, FALSE, 0);
    SendMessageW(g_edit, EM_EXGETSEL, 0, (LPARAM)&v->sel); v->top = (int)SendMessageW(g_edit, EM_GETFIRSTVISIBLELINE, 0, 0);
}
static void Thaw(View *v) {
    SendMessageW(g_edit, EM_EXSETSEL, 0, (LPARAM)&v->sel);
    SendMessageW(g_edit, EM_LINESCROLL, 0, v->top - (int)SendMessageW(g_edit, EM_GETFIRSTVISIBLELINE, 0, 0));
    if (v->vis) { SendMessageW(g_edit, WM_SETREDRAW, TRUE, 0); InvalidateRect(g_edit, NULL, TRUE); }
    g_setting = FALSE;
}

static WCHAR *PlainText(LONG *len) {
    GETTEXTLENGTHEX gl = { GTL_DEFAULT | GTL_NUMCHARS, 1200 };
    LONG n = (LONG)SendMessageW(g_edit, EM_GETTEXTLENGTHEX, (WPARAM)&gl, 0);
    WCHAR *t = calloc(n + 2, sizeof(WCHAR)); GETTEXTEX gt = { (DWORD)((n + 1) * sizeof(WCHAR)), GT_DEFAULT, 1200, NULL, NULL };
    SendMessageW(g_edit, EM_GETTEXTEX, (WPARAM)&gt, (LPARAM)t);
    *len = (LONG)wcslen(t); return t;
}

static void FromEdit(void) {              // caixa -> texto codificado da nota aberta
    if (!g_edit) return;
    LONG n; WCHAR *t = PlainText(&n);
    WCHAR *o = malloc((n * 2 + 8) * sizeof(WCHAR)), *d = o;
    View v; Freeze(&v);
    for (LONG a = 0; n > 0; ) {
        LONG b = a; while (b < n && t[b] != L'\r') b++;
        PARAFORMAT2 pf = { sizeof pf }; SendMessageW(g_edit, EM_SETSEL, a, a); SendMessageW(g_edit, EM_GETPARAFORMAT, 0, (LPARAM)&pf);
        *d++ = ParaType(&pf);
        if (b > a) {
            CHARFORMAT2W cf = { sizeof cf }; DWORD need = CFM_BOLD | CFM_ITALIC | CFM_UNDERLINE | CFM_STRIKEOUT | CFM_FACE;
            SendMessageW(g_edit, EM_SETSEL, a, b); SendMessageW(g_edit, EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
            if ((cf.dwMask & need) == need) { *d++ = (WCHAR)(N_RUN + Flags(&cf)); memcpy(d, t + a, (b - a) * sizeof(WCHAR)); d += b - a; }
            else for (LONG k = a, last = -1; k < b; k++) {                 // paragrafo com formatacao mista: letra a letra
                SendMessageW(g_edit, EM_SETSEL, k, k + 1); SendMessageW(g_edit, EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
                int fl = Flags(&cf); if (fl != last) { *d++ = (WCHAR)(N_RUN + fl); last = fl; }
                *d++ = t[k];
            }
        }
        if (b >= n) break;
        *d++ = L'\n'; a = b + 1;
    }
    *d = 0; Thaw(&v); free(t);
    SetText(g_cur, o);
}

static void ToEdit(void) {                // texto codificado da nota aberta -> caixa, mantendo cursor e rolagem
    if (!g_edit) return;
    const WCHAR *e = g_n[g_cur].text ? g_n[g_cur].text : L"";
    size_t n = wcslen(e); WCHAR *plain = malloc((n + 1) * sizeof(WCHAR)), *p = plain;
    for (const WCHAR *c = e; *c; ) {      // tira tipos e marcas
        c++; while (*c && *c != L'\n') { if (!IS_RUN(*c)) *p++ = *c; c++; }
        if (*c) { *p++ = L'\r'; c++; }
    }
    *p = 0;
    LONG oldLen; WCHAR *old = PlainText(&oldLen); BOOL wasEmpty = !oldLen; free(old);
    View v; Freeze(&v);
    SETTEXTEX st = { ST_DEFAULT, 1200 }; SendMessageW(g_edit, EM_SETTEXTEX, (WPARAM)&st, (LPARAM)plain);
    BaseFormat(SCF_ALL);
    LONG pos = 0;
    for (const WCHAR *c = e; *c; ) {
        WCHAR type = *c++; LONG start = pos, rs = pos; int fl = 0;
        while (*c && *c != L'\n') {
            if (IS_RUN(*c)) { if (fl && pos > rs) SetRun(rs, pos, fl, 31); fl = *c - N_RUN; rs = pos; }
            else pos++;
            c++;
        }
        if (fl && pos > rs) SetRun(rs, pos, fl, 31);
        if (type != L'p') SetPara(start, pos, type);
        if (*c) { c++; pos++; }
    }
    SendMessageW(g_edit, EM_EMPTYUNDOBUFFER, 0, 0);
    if (wasEmpty) { v.sel.cpMin = v.sel.cpMax = (LONG)(p - plain); v.top = 1 << 20; }   // caixa vazia: comeca no fim do texto
    Thaw(&v); free(plain);
}

static WCHAR *Join(const NNote *n) {
    size_t len = 1; for (int i = 0; i < n->n; i++) len += wcslen(n->b[i].text) + 1;
    WCHAR *w = calloc(len, sizeof(WCHAR)), *o = w;
    for (int i = 0; i < n->n; i++) { if (i) *o++ = L'\n'; size_t k = wcslen(n->b[i].text); memcpy(o, n->b[i].text, k * sizeof(WCHAR)); o += k; }
    *o = 0; return w;
}

// ---------------------------------------------------------------- carregar e salvar
static void Fetch(int i) {
    Note *n = &g_n[i];
    if (n->loading || n->saving || (i && !n->id[0])) return;
    n->loading = TRUE; if (!n->dirty && i == g_cur) Status(i, FALSE, L"Carregando do Notion...");
    Notion_NoteFetchAsync(g_msg, WM_FETCHED, i ? n->id : NULL, i);
}

static void Save(int i) {
    Note *n = &g_n[i];
    KillTimer(g_msg, 100 + i);
    if (i == g_cur && n->dirty && !g_setting) FromEdit();
    if (!n->dirty) return;
    DraftWrite(i);
    if (!Notion_Enabled()) { n->dirty = FALSE; Status(i, FALSE, L"Salvo só neste PC (sem token do Notion)"); return; }
    if (n->saving || n->loading) return;                           // ao terminar, confere de novo
    if (!n->base) { Fetch(i); return; }                            // ainda nao lemos a pagina: le, junta e salva
    Status(i, FALSE, L"Salvando...");
    NNote *b = n->base; n->base = NULL; n->savingVer = n->ver;
    n->saving = Notion_NoteSaveAsync(g_msg, WM_SAVED, b, n->text ? n->text : L"", i);
    if (!n->saving) { NNote_Free(b); Status(i, TRUE, L"Não salvo · guardado neste PC"); }
}

static void MergeList(const NNote *r) {   // lista de notas que veio do Notion
    if (r->pageId[0]) wcscpy(g_n[0].id, r->pageId);
    for (int i = 1; i < g_nn; i++) {
        BOOL found = FALSE;
        for (int k = 0; k < r->nk; k++) if (!wcscmp(g_n[i].id, r->kids[k].id)) found = TRUE;
        if (!found && !g_n[i].dirty && !g_n[i].saving) g_n[i].gone = TRUE;      // apagada em outro lugar
    }
    for (int k = 0; k < r->nk; k++) {
        int i = 1; while (i < g_nn && wcscmp(g_n[i].id, r->kids[k].id)) i++;
        if (i == g_nn) { if (g_nn > N_MAX_NOTES) break; ZeroMemory(&g_n[i], sizeof(Note)); wcscpy(g_n[i].id, r->kids[k].id); g_nn++; }
        g_n[i].gone = FALSE;
        if (i != g_renIdx) wcsncpy(g_n[i].title, r->kids[k].title[0] ? r->kids[k].title : L"Sem título", 79);
    }
    if (g_n[g_cur].gone) Notes_Select(0);
    Notify();
}

static void OnFetched(int i, NNote *r) {
    Note *n = &g_n[i];
    n->loading = FALSE; if (i == g_cur && g_edit) SendMessageW(g_edit, EM_SETREADONLY, FALSE, 0);
    if (r->ok == 1 && r->root) MergeList(r);
    if (r->ok != 1) {
        WCHAR m[160]; _snwprintf(m, 160, n->dirty ? L"Guardado neste PC · %s" : L"Sem Notion agora · %s", r->msg);
        NNote_Free(r);
        if (!n->base && !n->dirty) { SetText(i, DraftRead(i)); if (i == g_cur) ToEdit(); }   // sem pagina lida: mostra o rascunho
        Status(i, TRUE, m); if (n->dirty) SetTimer(g_msg, 100 + i, 20000, NULL);
        return;
    }
    if (n->base && n->dirty) { NNote_Free(r); Save(i); return; }  // digitou enquanto lia: vale a base antiga
    BOOL first = !n->base;
    NNote_Free(n->base); n->base = r;
    WCHAR *remote = Join(r), *draft = first ? (n->dirty ? _wcsdup(n->text ? n->text : L"") : DraftRead(i)) : _wcsdup(L"");
    n->dirty = FALSE;
    if (draft[0] && !wcsstr(remote, draft)) {                      // texto que nao chegou a ser enviado: entra no fim
        size_t len = wcslen(remote) + wcslen(draft) + 2; WCHAR *all = malloc(len * sizeof(WCHAR));
        _snwprintf(all, len, remote[0] ? L"%s\n%s" : L"%s%s", remote, draft);
        SetText(i, all); free(remote); free(draft); if (i == g_cur) ToEdit();
        n->dirty = TRUE; n->ver++; Save(i); return;
    }
    free(draft); DraftDelete(i);
    if (!n->text || wcscmp(n->text, remote)) { SetText(i, remote); if (i == g_cur) ToEdit(); } else free(remote);
    Status(i, FALSE, L"Sincronizado com o Notion");
}

static void OnSaved(int i, NNote *r) {
    Note *n = &g_n[i];
    CloseHandle(n->saving); n->saving = NULL;
    n->base = r; if (r->pageId[0] && !n->id[0]) wcscpy(n->id, r->pageId);
    if (r->ok != 1) {
        WCHAR m[160]; _snwprintf(m, 160, L"Guardado neste PC · %s", r->msg);
        Status(i, TRUE, m); SetTimer(g_msg, 100 + i, 20000, NULL); return;   // tenta de novo sozinho
    }
    if (n->ver != n->savingVer) { Save(i); return; }   // digitou durante o envio
    n->dirty = FALSE; DraftDelete(i); Status(i, FALSE, L"Salvo no Notion");
}

static void OnPageOp(NPageOp *o) {
    g_busyOp = FALSE;
    if (!o->ok) { WCHAR m[160]; _snwprintf(m, 160, L"Não deu: %s", o->msg); Status(g_cur, TRUE, m); free(o); return; }
    if (o->op == NPAGE_CREATE && g_nn <= N_MAX_NOTES) {
        if (o->parent[0]) wcscpy(g_n[0].id, o->parent);
        Note *n = &g_n[g_nn]; ZeroMemory(n, sizeof(Note));
        wcscpy(n->id, o->id); wcscpy(n->title, o->title);
        n->base = calloc(1, sizeof(NNote)); wcscpy(n->base->pageId, o->id); n->base->ok = 1;
        n->text = _wcsdup(L""); g_nn++;
        Notes_Select(g_nn - 1); Status(g_cur, FALSE, L"Nota criada no Notion");
        PostMessageW(GetParent(g_edit), WM_NOTES, 1, g_nn - 1);   // o painel abre a caixa de renomear
    } else if (o->op == NPAGE_ARCHIVE) {
        for (int i = 1; i < g_nn; i++) if (!wcscmp(g_n[i].id, o->id)) { g_n[i].gone = TRUE; DraftDelete(i); if (i == g_cur) Notes_Select(0); }
        Status(g_cur, FALSE, L"Nota movida para a lixeira do Notion");
    }
    free(o); Notify();
}

static LRESULT CALLBACK MsgProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_TIMER: if (w >= 100 && w < 100 + (WPARAM)g_nn) Save((int)w - 100); return 0;
    case WM_FETCHED: OnFetched((int)w, (NNote *)l); return 0;
    case WM_SAVED: OnSaved((int)w, (NNote *)l); return 0;
    case WM_PAGEOP: OnPageOp((NPageOp *)l); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ---------------------------------------------------------------- formatacao
static int SelFlags(int *mixed) {
    CHARFORMAT2W cf = { sizeof cf }; SendMessageW(g_edit, EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
    *mixed = (cf.dwMask & CFM_BOLD ? 0 : 1) | (cf.dwMask & CFM_ITALIC ? 0 : 2) | (cf.dwMask & CFM_UNDERLINE ? 0 : 4) | (cf.dwMask & CFM_STRIKEOUT ? 0 : 8);
    return Flags(&cf) & ~*mixed & 15;
}
static WCHAR CurPara(void) {
    PARAFORMAT2 pf = { sizeof pf }; SendMessageW(g_edit, EM_GETPARAFORMAT, 0, (LPARAM)&pf); return ParaType(&pf);
}

int Notes_FormatState(void) {             // marcas da selecao (1,2,4,8) + 256 titulo, 512 lista, 1024 numerada
    if (!g_edit) return 0;
    int mixed, f = SelFlags(&mixed); WCHAR t = CurPara();
    return f | (t == L'h' ? 256 : t == L'b' ? 512 : t == L'n' ? 1024 : 0);
}

void Notes_Format(int cmd) {              // 1,2,4,8: liga/desliga a marca; 'h','b','n': tipo do paragrafo
    if (!g_edit || GetWindowLongW(g_edit, GWL_STYLE) & ES_READONLY) return;
    CHARRANGE r; SendMessageW(g_edit, EM_EXGETSEL, 0, (LPARAM)&r);
    if (cmd < 32) {
        int mixed, f = SelFlags(&mixed);
        CHARFORMAT2W cf = { sizeof cf };
        cf.dwMask = cmd == 1 ? CFM_BOLD : cmd == 2 ? CFM_ITALIC : cmd == 4 ? CFM_UNDERLINE : CFM_STRIKEOUT;
        cf.dwEffects = (f & cmd) && !(mixed & cmd) ? 0 : (cmd == 1 ? CFE_BOLD : cmd == 2 ? CFE_ITALIC : cmd == 4 ? CFE_UNDERLINE : CFE_STRIKEOUT);
        SendMessageW(g_edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);   // sem selecao: vale para o que for digitado
    } else {
        WCHAR t = CurPara() == (WCHAR)cmd ? L'p' : (WCHAR)cmd;
        LONG a = (LONG)SendMessageW(g_edit, EM_LINEINDEX, SendMessageW(g_edit, EM_EXLINEFROMCHAR, 0, r.cpMin), 0);
        LONG n; WCHAR *txt = PlainText(&n); LONG b = r.cpMax; while (b < n && txt[b] != L'\r') b++;
        while (a > 0 && txt[a - 1] != L'\r') a--;
        free(txt);
        g_setting = TRUE; SetPara(a, b, t); SendMessageW(g_edit, EM_EXSETSEL, 0, (LPARAM)&r); g_setting = FALSE;
    }
    SetFocus(g_edit); Notes_Changed(); Notify();
}

static BOOL AutoList(HWND h) {            // "- " ou "* " no comeco da linha vira lista; "1. " vira lista numerada
    CHARRANGE r; SendMessageW(h, EM_EXGETSEL, 0, (LPARAM)&r);
    if (r.cpMin != r.cpMax || CurPara() != L'p') return FALSE;
    LONG n; WCHAR *t = PlainText(&n); LONG a = r.cpMin; while (a > 0 && t[a - 1] != L'\r') a--;
    WCHAR head[4] = {0}; if (r.cpMin - a <= 2) wcsncpy(head, t + a, r.cpMin - a);
    free(t);
    WCHAR type = (!wcscmp(head, L"-") || !wcscmp(head, L"*")) ? L'b' : !wcscmp(head, L"1.") ? L'n' : 0;
    if (!type) return FALSE;
    SendMessageW(h, EM_SETSEL, a, r.cpMin); SendMessageW(h, EM_REPLACESEL, TRUE, (LPARAM)L"");
    Notes_Format(type); return TRUE;
}

static LRESULT CALLBACK EditProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    HWND p = GetParent(h); BOOL ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    switch (m) {
    case WM_KEYDOWN:
        if (w == VK_ESCAPE) { Checklist_Close(); return 0; }
        if (ctrl && !shift && (w == 'B' || w == 'I' || w == 'U')) { Notes_Format(w == 'B' ? 1 : w == 'I' ? 2 : 4); return 0; }
        if (ctrl && shift && w == 'X') { Notes_Format(8); return 0; }
        if (w == VK_RETURN && !shift && !ctrl) {
            WCHAR t = CurPara();
            if (t == L'b' || t == L'n') {                          // Enter numa linha de lista vazia: sai da lista
                CHARRANGE r; SendMessageW(h, EM_EXGETSEL, 0, (LPARAM)&r);
                LONG n; WCHAR *txt = PlainText(&n); BOOL empty = (r.cpMin == 0 || txt[r.cpMin - 1] == L'\r') && (r.cpMin >= n || txt[r.cpMin] == L'\r');
                free(txt);
                if (empty) { Notes_Format(t); return 0; }
            }
            LRESULT res = CallWindowProcW(g_old, h, m, w, l);
            if (t == L'h') { CHARRANGE r; SendMessageW(h, EM_EXGETSEL, 0, (LPARAM)&r); g_setting = TRUE; SetPara(r.cpMin, r.cpMin, L'p'); SendMessageW(h, EM_EXSETSEL, 0, (LPARAM)&r); g_setting = FALSE; Notes_Changed(); }
            return res;
        }
        if ((ctrl && w == 'V') || (shift && w == VK_INSERT)) { SendMessageW(h, EM_PASTESPECIAL, CF_UNICODETEXT, 0); return 0; }   // cola so o texto
        break;
    case WM_CHAR:
        if (w == L' ' && AutoList(h)) return 0;
        if (ctrl && (w == 2 || w == 9 || w == 21 || w == 24)) return 0;   // Ctrl+B/I/U e Ctrl+Shift+X ja foram tratados: sem caractere estranho
        break;
    case WM_MOUSEWHEEL: SendMessageW(h, EM_LINESCROLL, 0, -GET_WHEEL_DELTA_WPARAM(w) * 3 / WHEEL_DELTA); Notify(); return 0;
    case WM_KILLFOCUS: if ((HWND)w != p && (HWND)w != g_ren) PostMessageW(p, WM_APP, 0, 0); break;
    }
    return CallWindowProcW(g_old, h, m, w, l);
}

// ---------------------------------------------------------------- ordem da lista (so neste PC; os indices de g_n nao mudam)
static WCHAR g_ord[N_MAX_NOTES * 2][40]; static int g_no;      // ids na ordem escolhida ("geral" = a raiz); quem nao esta aqui vai para o fim
static const WCHAR *OrdId(int i) { return i ? g_n[i].id : L"geral"; }
static void OrdPath(WCHAR *out) { wcscpy(out, g_file); wcscpy(wcsrchr(out, L'.'), L"-ordem.txt"); }
static void OrdLoad(void) {
    WCHAR f[MAX_PATH], l[80]; OrdPath(f); FILE *in = _wfopen(f, L"r"); if (!in) return;
    while (g_no < N_MAX_NOTES * 2 && fgetws(l, 80, in)) { l[wcscspn(l, L"\r\n")] = 0; if (l[0] && wcslen(l) < 40) wcscpy(g_ord[g_no++], l); }
    fclose(in);
}
static int Sorted(int *out) {
    int k = 0; BOOL used[N_MAX_NOTES + 1] = {0};
    for (int o = 0; o < g_no; o++) for (int i = 0; i < g_nn; i++) if (!used[i] && !g_n[i].gone && !wcscmp(OrdId(i), g_ord[o])) { used[i] = TRUE; out[k++] = i; }
    for (int i = 0; i < g_nn; i++) if (!used[i] && !g_n[i].gone) out[k++] = i;
    return k;
}
int Notes_At(int row) { int v[N_MAX_NOTES + 1], k = Sorted(v); return row >= 0 && row < k ? v[row] : -1; }
void Notes_Move(int i, int row) {
    int v[N_MAX_NOTES + 1], k = Sorted(v), at = 0; while (at < k && v[at] != i) at++;
    if (at == k || row == at || row == at + 1) return;
    memmove(v + at, v + at + 1, (k - at - 1) * sizeof(int)); if (row > at) row--;
    if (row < 0) row = 0;
    if (row > k - 1) row = k - 1;
    memmove(v + row + 1, v + row, (k - 1 - row) * sizeof(int)); v[row] = i;
    static WCHAR old[N_MAX_NOTES * 2][40]; int no = g_no; memcpy(old, g_ord, sizeof old); g_no = 0;
    for (int j = 0; j < k; j++) wcscpy(g_ord[g_no++], OrdId(v[j]));
    for (int o = 0; o < no && g_no < N_MAX_NOTES * 2; o++) {   // notas ainda nao lidas do Notion: nao perdem o registro
        BOOL on = FALSE; for (int i2 = 0; i2 < g_nn; i2++) on |= !wcscmp(OrdId(i2), old[o]);
        if (!on) wcscpy(g_ord[g_no++], old[o]);
    }
    WCHAR f[MAX_PATH]; OrdPath(f); FILE *out = _wfopen(f, L"w");
    if (out) { for (int o = 0; o < g_no; o++) fwprintf(out, L"%ls\n", g_ord[o]); fclose(out); }
    Notify();
}

// ---------------------------------------------------------------- interface
void Notes_Init(HINSTANCE hinst, const WCHAR *file) {
    g_hinst = hinst; wcsncpy(g_file, file, MAX_PATH - 1);
    wcscpy(g_n[0].title, L"Geral"); OrdLoad();
    LoadLibraryW(L"Msftedit.dll");
    WNDCLASSW wc = {0}; wc.lpfnWndProc = MsgProc; wc.hInstance = hinst; wc.lpszClassName = L"PainelLeveNotas"; RegisterClassW(&wc);
    g_msg = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, hinst, NULL);
}

HWND Notes_Create(HWND parent, COLORREF bg, COLORREF ink) {
    g_ink = ink;
    g_edit = CreateWindowExW(0, MSFTEDIT_CLASS, L"", WS_CHILD | ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | ES_NOOLEDRAGDROP,
                             0, 0, 10, 10, parent, (HMENU)2, g_hinst, NULL);
    SendMessageW(g_edit, EM_SETTEXTMODE, TM_RICHTEXT | TM_MULTILEVELUNDO, 0);
    SendMessageW(g_edit, EM_SETBKGNDCOLOR, 0, bg);
    SendMessageW(g_edit, EM_EXLIMITTEXT, 0, MAX_NOTES);
    SendMessageW(g_edit, EM_SETEVENTMASK, 0, ENM_CHANGE | ENM_SELCHANGE);
    BaseFormat(SCF_DEFAULT);
    g_old = (WNDPROC)SetWindowLongPtrW(g_edit, GWLP_WNDPROC, (LONG_PTR)EditProc);
    ToEdit();
    return g_edit;
}

void Notes_Theme(COLORREF bg, COLORREF ink) {
    g_ink = ink; if (!g_edit) return;
    BOOL was = g_setting; g_setting = TRUE;                  // so a cor muda: nao e uma edicao da nota
    CHARFORMAT2W cf = { sizeof cf }; cf.dwMask = CFM_COLOR; cf.crTextColor = ink;
    SendMessageW(g_edit, EM_SETBKGNDCOLOR, 0, bg);
    SendMessageW(g_edit, EM_SETCHARFORMAT, SCF_DEFAULT, (LPARAM)&cf); SendMessageW(g_edit, EM_SETCHARFORMAT, SCF_ALL, (LPARAM)&cf);
    g_setting = was;
}

void Notes_Changed(void) {
    if (g_setting || !g_edit) return;
    Note *n = &g_n[g_cur]; n->dirty = TRUE; n->ver++;
    if (!n->saving && wcscmp(n->status, L"Editando...")) Status(g_cur, FALSE, L"Editando...");
    SetTimer(g_msg, 100 + g_cur, 1200, NULL);
}

void Notes_Refresh(void) {
    Note *n = &g_n[g_cur];
    if (n->dirty) { Save(g_cur); return; }
    if (!Notion_Enabled()) { SetText(g_cur, DraftRead(g_cur)); ToEdit(); Status(g_cur, FALSE, L"Salvo só neste PC (sem token do Notion)"); return; }
    if (!n->base && g_edit) SendMessageW(g_edit, EM_SETREADONLY, TRUE, 0);   // primeira leitura: espera o texto chegar
    Fetch(0);                                                      // a raiz traz tambem a lista de notas
    if (g_cur) Fetch(g_cur);
}

void Notes_Select(int i) {
    if (i < 0 || i >= g_nn || g_n[i].gone) return;
    if (i != g_cur) { Save(g_cur); g_cur = i; }
    if (!g_edit) return;
    ToEdit(); Notify();
    if (!g_n[i].dirty && !g_n[i].saving) {
        if (!g_n[i].base && Notion_Enabled()) SendMessageW(g_edit, EM_SETREADONLY, TRUE, 0);
        if (i) Fetch(i); else Notes_Refresh();
    }
    SetFocus(g_edit);
}

void Notes_New(void) {
    if (!Notion_Enabled()) { Status(g_cur, TRUE, L"Para criar notas, configure o token do Notion"); return; }
    if (g_busyOp) return;
    g_busyOp = TRUE; Status(g_cur, FALSE, L"Criando nota...");
    Notion_PageOpAsync(g_msg, WM_PAGEOP, NPAGE_CREATE, g_n[0].id, L"Nova nota", 0);
}

void Notes_Delete(int i) {
    if (i <= 0 || i >= g_nn || g_busyOp) return;
    g_busyOp = TRUE; Status(g_cur, FALSE, L"Excluindo...");
    Notion_PageOpAsync(g_msg, WM_PAGEOP, NPAGE_ARCHIVE, g_n[i].id, NULL, 0);
}

static void RenameEnd(BOOL ok) {
    if (!g_ren) return;
    HWND r = g_ren; g_ren = NULL; int i = g_renIdx; g_renIdx = -1;
    WCHAR t[80]; GetWindowTextW(r, t, 80); DestroyWindow(r);
    WCHAR *s = t; while (*s == L' ') s++;
    if (ok && *s && wcscmp(s, g_n[i].title)) {
        wcsncpy(g_n[i].title, s, 79);
        Notion_PageOpAsync(g_msg, WM_PAGEOP, NPAGE_RENAME, g_n[i].id, s, 0);
    }
    Notify(); if (g_edit) SetFocus(g_edit);
}
static LRESULT CALLBACK RenProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_KEYDOWN && (w == VK_RETURN || w == VK_ESCAPE)) { RenameEnd(w == VK_RETURN); return 0; }
    if (m == WM_CHAR && (w == L'\r' || w == 27)) return 0;
    if (m == WM_KILLFOCUS) { WNDPROC o = g_renOld; PostMessageW(GetParent(h), WM_NOTES, 2, 0); return CallWindowProcW(o, h, m, w, l); }
    return CallWindowProcW(g_renOld, h, m, w, l);
}
void Notes_RenameCommit(void) { RenameEnd(TRUE); }
void Notes_BeginRename(int i, const RECT *r, HFONT font) {
    if (i <= 0 || i >= g_nn || !g_edit) return;
    RenameEnd(TRUE);
    g_renIdx = i;
    g_ren = CreateWindowExW(0, L"EDIT", g_n[i].title, WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, r->left, r->top, r->right - r->left, r->bottom - r->top,
                            GetParent(g_edit), (HMENU)3, g_hinst, NULL);
    SendMessageW(g_ren, WM_SETFONT, (WPARAM)font, TRUE); SendMessageW(g_ren, EM_SETLIMITTEXT, 79, 0);
    g_renOld = (WNDPROC)SetWindowLongPtrW(g_ren, GWLP_WNDPROC, (LONG_PTR)RenProc);
    SetFocus(g_ren); SendMessageW(g_ren, EM_SETSEL, 0, -1);
}

void Notes_Show(const RECT *r) {
    if (!g_edit) return;
    if (!r) { if (IsWindowVisible(g_edit)) { ShowWindow(g_edit, SW_HIDE); RenameEnd(TRUE); Save(g_cur); } return; }
    BOOL was = IsWindowVisible(g_edit);
    SetWindowPos(g_edit, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_SHOWWINDOW);
    if (!was) Notes_Refresh();
}

void Notes_Closing(void) { RenameEnd(TRUE); Save(g_cur); g_edit = NULL; }

void Notes_Shutdown(void) {
    for (int i = 0; i < g_nn; i++) Save(i);
    ULONGLONG end = GetTickCount64() + 5000;
    for (;;) {
        BOOL busy = FALSE; for (int i = 0; i < g_nn; i++) busy |= g_n[i].saving != NULL || (g_n[i].dirty && g_n[i].loading);
        if (!busy || GetTickCount64() > end) break;
        MSG m; MsgWaitForMultipleObjects(0, NULL, FALSE, 100, QS_ALLINPUT);
        while (PeekMessageW(&m, g_msg, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    }
}

const WCHAR *Notes_Status(BOOL *error) { *error = g_n[g_cur].err; return g_n[g_cur].status; }
const WCHAR *Notes_PageId(void) { return g_n[g_cur].id; }
int Notes_Count(void) { return g_nn; }
int Notes_Current(void) { return g_cur; }
const WCHAR *Notes_Title(int i, BOOL *visible) { *visible = i >= 0 && i < g_nn && !g_n[i].gone; return *visible ? g_n[i].title : L""; }
BOOL Notes_Renaming(void) { return g_ren != NULL; }
void Notes_Scroll(int *first, int *visible, int *total) {
    *first = *visible = *total = 0; if (!g_edit) return;
    RECT r; GetClientRect(g_edit, &r);
    *first = (int)SendMessageW(g_edit, EM_GETFIRSTVISIBLELINE, 0, 0);
    *total = (int)SendMessageW(g_edit, EM_GETLINECOUNT, 0, 0);
    int lh = MulDiv(TXT_SIZE, GetDpiForWindow(g_edit), 1440) * 4 / 3;
    *visible = (r.bottom - r.top) / (lh ? lh : 1);
}
