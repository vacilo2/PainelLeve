// Integracao do checklist com o Notion. Ver notion.h.
// Le a subpagina "Checklist DD/MM" de hoje dentro da pagina configurada: titulos viram secoes, to_do viram itens.

#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <wincrypt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "notion.h"

#ifndef NOTION_HOST               // trocado so nos testes, por um servidor local
#define NOTION_HOST  L"api.notion.com"
#define NOTION_PORT  INTERNET_DEFAULT_HTTPS_PORT
#define NOTION_FLAGS WINHTTP_FLAG_SECURE
#endif
#define NOTES_TITLE  L"Bloco de notas"
#if __has_include("local.h")      // so neste PC, fora do Git: pagina padrao de quem compila
#include "local.h"
#endif
#ifndef DEFAULT_PAGE
#define DEFAULT_PAGE L""          // sem ela, informe pagina=<id> no config.ini
#endif

static char  g_token[512];        // UTF-8, so em memoria
static WCHAR g_page[64];

// ------------------------------------------------------------------ token (DPAPI)
static void ToHex(const BYTE *b, DWORD n, WCHAR *out) {
    for (DWORD i = 0; i < n; i++) _snwprintf(out + i * 2, 3, L"%02x", b[i]);
    out[n * 2] = 0;
}

BOOL Notion_Init(const WCHAR *ini) {
    GetPrivateProfileStringW(L"notion", L"pagina", DEFAULT_PAGE, g_page, 64, ini);
    WCHAR plain[512]; GetPrivateProfileStringW(L"notion", L"token", L"", plain, 512, ini);
    if (!plain[0]) {                                           // token colado na linha errada (token_protegido=ntn_...): aceita e corrige
        WCHAR p2[512]; GetPrivateProfileStringW(L"notion", L"token_protegido", L"", p2, 512, ini);
        if (!wcsncmp(p2, L"ntn_", 4) || !wcsncmp(p2, L"secret_", 7)) { wcscpy(plain, p2); WritePrivateProfileStringW(L"notion", L"token_protegido", NULL, ini); }
        SecureZeroMemory(p2, sizeof p2);
    }
    if (plain[0]) {                                            // token novo em texto: cifra e apaga o texto
        char u[512]; int n = WideCharToMultiByte(CP_UTF8, 0, plain, -1, u, sizeof u, NULL, NULL);
        DATA_BLOB in = { (DWORD)(n - 1), (BYTE *)u }, out = {0};
        if (n > 1 && CryptProtectData(&in, L"PainelLeve Notion", NULL, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
            WCHAR *hex = malloc((out.cbData * 2 + 1) * sizeof(WCHAR));
            ToHex(out.pbData, out.cbData, hex);
            WritePrivateProfileStringW(L"notion", L"token_protegido", hex, ini);
            WritePrivateProfileStringW(L"notion", L"token", NULL, ini);
            free(hex); LocalFree(out.pbData);
        }
        strncpy(g_token, u, sizeof g_token - 1);
        SecureZeroMemory(plain, sizeof plain); SecureZeroMemory(u, sizeof u);
        return g_token[0] != 0;
    }
    WCHAR hex[4096]; GetPrivateProfileStringW(L"notion", L"token_protegido", L"", hex, 4096, ini);
    size_t hl = wcslen(hex); if (!hl || hl % 2) return FALSE;
    BYTE *b = malloc(hl / 2);
    for (size_t i = 0; i < hl / 2; i++) { unsigned v = 0; swscanf(hex + i * 2, L"%2x", &v); b[i] = (BYTE)v; }
    DATA_BLOB in = { (DWORD)(hl / 2), b }, out = {0};
    if (CryptUnprotectData(&in, NULL, NULL, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        DWORD n = out.cbData < sizeof g_token - 1 ? out.cbData : sizeof g_token - 1;
        memcpy(g_token, out.pbData, n); g_token[n] = 0;
        SecureZeroMemory(out.pbData, out.cbData); LocalFree(out.pbData);
    }
    free(b);
    return g_token[0] != 0;
}

BOOL Notion_Enabled(void) { return g_token[0] != 0; }

// ------------------------------------------------------------------ HTTP
// Faz uma chamada em api.notion.com. Devolve o corpo (malloc, terminado em 0) e o status HTTP.
static char *HttpEx(const WCHAR *method, const WCHAR *path, const char *body, DWORD bl, const char *ctype, DWORD *status) {
    *status = 0;
    char *resp = NULL; size_t len = 0;
    HINTERNET s = WinHttpOpen(L"PainelLeve", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, NULL, NULL, 0);
    if (!s) return NULL;
    WinHttpSetTimeouts(s, 5000, 5000, 10000, 10000);
    HINTERNET c = WinHttpConnect(s, NOTION_HOST, NOTION_PORT, 0);
    HINTERNET r = c ? WinHttpOpenRequest(c, method, path, NULL, NULL, NULL, NOTION_FLAGS) : NULL;
    if (r) {
        WCHAR hdr[700];
        _snwprintf(hdr, 700, L"Authorization: Bearer %S\r\nNotion-Version: 2022-06-28\r\nContent-Type: %S\r\n", g_token, ctype);
        if (WinHttpSendRequest(r, hdr, (DWORD)-1, (void *)body, bl, bl, 0) && WinHttpReceiveResponse(r, NULL)) {
            DWORD sz = sizeof *status;
            WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, status, &sz, NULL);
            DWORD avail;
            while (WinHttpQueryDataAvailable(r, &avail) && avail) {
                char *nr = realloc(resp, len + avail + 1); if (!nr) break; resp = nr;
                DWORD got = 0; if (!WinHttpReadData(r, resp + len, avail, &got)) break;
                len += got;
            }
            if (resp) resp[len] = 0;
        }
        SecureZeroMemory(hdr, sizeof hdr);
        WinHttpCloseHandle(r);
    }
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return resp;
}

static char *Http(const WCHAR *method, const WCHAR *path, const char *body, DWORD *status) {
    return HttpEx(method, path, body, body ? (DWORD)strlen(body) : 0, "application/json", status);
}

// ------------------------------------------------------------------ JSON minimo
typedef struct J { char t; char *k; char *s; struct J *kid, *next; } J;   // t: o a s n b z

static void JSkip(const char **p) { while (**p == ' ' || **p == '\n' || **p == '\r' || **p == '\t') (*p)++; }

static void PutUtf8(char **o, unsigned cp) {
    char *d = *o;
    if (cp < 0x80) *d++ = (char)cp;
    else if (cp < 0x800) { *d++ = (char)(0xC0 | cp >> 6); *d++ = (char)(0x80 | (cp & 63)); }
    else if (cp < 0x10000) { *d++ = (char)(0xE0 | cp >> 12); *d++ = (char)(0x80 | ((cp >> 6) & 63)); *d++ = (char)(0x80 | (cp & 63)); }
    else { *d++ = (char)(0xF0 | cp >> 18); *d++ = (char)(0x80 | ((cp >> 12) & 63)); *d++ = (char)(0x80 | ((cp >> 6) & 63)); *d++ = (char)(0x80 | (cp & 63)); }
    *o = d;
}

static char *JStr(const char **p) {                            // *p aponta para a aspa inicial
    const char *q = ++*p; while (*q && *q != '"') { if (*q == '\\' && q[1]) q++; q++; }
    char *out = malloc(q - *p + 1), *d = out;
    while (**p && **p != '"') {
        char ch = *(*p)++;
        if (ch != '\\') { *d++ = ch; continue; }
        ch = *(*p)++;
        switch (ch) {
        case 'n': *d++ = '\n'; break; case 't': *d++ = '\t'; break; case 'r': *d++ = '\r'; break;
        case 'b': *d++ = '\b'; break; case 'f': *d++ = '\f'; break;
        case 'u': {
            unsigned cp = 0; sscanf(*p, "%4x", &cp); *p += 4;
            if (cp >= 0xD800 && cp < 0xDC00 && (*p)[0] == '\\' && (*p)[1] == 'u') {
                unsigned lo = 0; sscanf(*p + 2, "%4x", &lo); *p += 6;
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            }
            PutUtf8(&d, cp); break;
        }
        default: *d++ = ch;
        }
    }
    if (**p == '"') (*p)++;
    *d = 0; return out;
}

static J *JParse(const char **p, int depth) {
    JSkip(p);
    if (depth > 64 || !**p) return NULL;
    J *j = calloc(1, sizeof *j);
    char ch = **p;
    if (ch == '{' || ch == '[') {
        j->t = ch == '{' ? 'o' : 'a'; (*p)++;
        J **tail = &j->kid;
        for (;;) {
            JSkip(p);
            if (**p == '}' || **p == ']') { (*p)++; break; }
            if (**p == ',') { (*p)++; continue; }
            if (!**p) break;
            char *key = NULL;
            if (j->t == 'o') { if (**p != '"') break; key = JStr(p); JSkip(p); if (**p == ':') (*p)++; }
            J *v = JParse(p, depth + 1);
            if (!v) { free(key); break; }
            v->k = key; *tail = v; tail = &v->next;
        }
    } else if (ch == '"') { j->t = 's'; j->s = JStr(p); }
    else {
        const char *q = *p; while (*q && !strchr(",}] \n\r\t", *q)) q++;
        j->s = malloc(q - *p + 1); memcpy(j->s, *p, q - *p); j->s[q - *p] = 0; *p = q;
        j->t = !strcmp(j->s, "null") ? 'z' : (!strcmp(j->s, "true") || !strcmp(j->s, "false")) ? 'b' : 'n';
    }
    return j;
}

static void JFree(J *j) { while (j) { J *n = j->next; JFree(j->kid); free(j->k); free(j->s); free(j); j = n; } }
static J *JGet(J *o, const char *k) { if (o) for (J *c = o->kid; c; c = c->next) if (c->k && !strcmp(c->k, k)) return c; return NULL; }
static const char *JS(J *o, const char *k) { J *v = JGet(o, k); return v && v->s ? v->s : ""; }

static void U2W(const char *u, WCHAR *w, int n) { if (!MultiByteToWideChar(CP_UTF8, 0, u, -1, w, n)) w[0] = 0; w[n - 1] = 0; }

static void RichText(J *rt, WCHAR *out, int n) {               // junta o plain_text de um rich_text
    char buf[1024]; size_t len = 0; buf[0] = 0;
    if (rt) for (J *e = rt->kid; e; e = e->next) {
        const char *s = JS(e, "plain_text"); size_t l = strlen(s);
        if (len + l >= sizeof buf) l = sizeof buf - 1 - len;
        memcpy(buf + len, s, l); len += l; buf[len] = 0;
    }
    for (char *c = buf; *c; c++) if (*c == '\n' || *c == '\r') *c = ' ';
    U2W(buf, out, n);
}

// JSON com texto do usuario: escapa aspas, barras e controles
static void JsonEsc(const char *in, char *out, size_t n) {
    size_t o = 0;
    for (; *in && o + 7 < n; in++) {
        unsigned char ch = (unsigned char)*in;
        if (ch == '"' || ch == '\\') { out[o++] = '\\'; out[o++] = (char)ch; }
        else if (ch < 0x20) o += snprintf(out + o, n - o, "\\u%04x", ch);
        else out[o++] = (char)ch;
    }
    out[o] = 0;
}

static void ErrMsg(DWORD st, WCHAR *msg) {
    if (!st) wcscpy(msg, L"sem conexão");
    else if (st == 401) wcscpy(msg, L"token inválido");
    else if (st == 404) wcscpy(msg, L"página não conectada à integração");
    else if (st == 429) wcscpy(msg, L"Notion ocupado, tente já já");
    else _snwprintf(msg, 96, L"erro %lu do Notion", st);
}

static char *HttpRetry(const WCHAR *method, const WCHAR *path, const char *body, DWORD *st) {
    for (int i = 0;; i++) {
        char *r = Http(method, path, body, st);
        if (*st != 429 || i == 4) return r;
        free(r); Sleep(1000 * (i + 1));
    }
}

// Lista os filhos de um bloco, todas as paginas. Chama cb para cada filho. Devolve status HTTP (200 = ok).
typedef void (*ChildCb)(J *blk, void *ctx);
static DWORD Children(const WCHAR *id, ChildCb cb, void *ctx) {
    char cursor[64] = "";
    for (int guard = 0; guard < 50; guard++) {
        WCHAR path[256];
        if (cursor[0]) _snwprintf(path, 256, L"/v1/blocks/%s/children?page_size=100&start_cursor=%S", id, cursor);
        else _snwprintf(path, 256, L"/v1/blocks/%s/children?page_size=100", id);
        DWORD st; char *body = HttpRetry(L"GET", path, NULL, &st);
        if (st != 200 || !body) { free(body); return st; }
        const char *p = body; J *root = JParse(&p, 0);
        J *res = JGet(root, "results");
        if (res) for (J *b = res->kid; b; b = b->next) cb(b, ctx);
        J *more = JGet(root, "has_more");
        BOOL again = more && more->s && !strcmp(more->s, "true");
        strncpy(cursor, JS(root, "next_cursor"), sizeof cursor - 1); cursor[sizeof cursor - 1] = 0;
        JFree(root); free(body);
        if (!again || !cursor[0]) return 200;
    }
    return 200;
}

// ------------------------------------------------------------------ busca da pagina de hoje
typedef struct { WCHAR want1[32], want2[32]; WCHAR found[40]; } FindCtx;
static void FindCb(J *b, void *v) {
    FindCtx *c = v;
    if (strcmp(JS(b, "type"), "child_page")) return;
    WCHAR t[128]; U2W(JS(JGet(b, "child_page"), "title"), t, 128);
    WCHAR *s = t; while (*s == L' ') s++;
    size_t n = wcslen(s); while (n && s[n - 1] == L' ') s[--n] = 0;
    if (!_wcsicmp(s, c->want1) || !_wcsicmp(s, c->want2)) U2W(JS(b, "id"), c->found, 40);   // fica com a ultima
}

typedef struct { NResult *r; int head; } ReadCtx;     // head: indice do titulo da secao atual (-1 = nenhum)
static void ReadCb(J *b, void *v) {
    ReadCtx *c = v; NResult *r = c->r;
    const char *type = JS(b, "type");
    WCHAR id[40]; U2W(JS(b, "id"), id, 40);
    if (!strncmp(type, "heading_", 8)) {
        if (r->count >= N_MAX_ITEMS) return;
        NItem *it = &r->items[r->count++];
        RichText(JGet(JGet(b, type), "rich_text"), it->text, N_MAX_TEXT);
        it->header = TRUE; it->done = FALSE; wcscpy(it->id, id);
        wcscpy(it->after, id); c->head = r->count - 1;
        return;
    }
    if (c->head >= 0) wcscpy(r->items[c->head].after, id);     // ultimo bloco da secao atual
    if (strcmp(type, "to_do") || r->count >= N_MAX_ITEMS) return;
    J *td = JGet(b, "to_do");
    NItem *it = &r->items[r->count];
    RichText(JGet(td, "rich_text"), it->text, N_MAX_TEXT);
    if (!it->text[0]) return;                                  // caixa vazia no Notion: ignora
    J *ck = JGet(td, "checked");
    it->done = ck && ck->s && !strcmp(ck->s, "true");
    it->header = FALSE; wcscpy(it->id, id);
    r->count++;
}


// ------------------------------------------------------------------ threads
typedef struct { int kind; HWND hwnd; UINT msg; int gen; BOOL checked; WCHAR id[40], after[40], page[40]; WCHAR text[N_MAX_TEXT]; } Job;

static DWORD WINAPI Worker(void *arg) {
    Job *j = arg;
    if (j->kind == 0) {                                        // leitura
        NResult *r = calloc(1, sizeof *r); r->gen = j->gen;
        SYSTEMTIME t; GetLocalTime(&t);
        FindCtx fc = {0};
        _snwprintf(fc.want1, 32, L"Checklist %02d/%02d", t.wDay, t.wMonth);
        _snwprintf(fc.want2, 32, L"Checklist %d/%d", t.wDay, t.wMonth);
        DWORD st = Children(g_page, FindCb, &fc);
        if (st != 200) { r->ok = -1; ErrMsg(st, r->msg); }
        else if (!fc.found[0]) { r->ok = 0; _snwprintf(r->msg, 96, L"sem página de hoje no Notion"); }
        else {
            wcscpy(r->pageId, fc.found);
            ReadCtx rc = { r, -1 };
            st = Children(fc.found, ReadCb, &rc);
            if (st != 200) { r->ok = -1; r->count = 0; ErrMsg(st, r->msg); }
            else r->ok = 1;
        }
        if (!PostMessageW(j->hwnd, j->msg, 0, (LPARAM)r)) free(r);
    } else {
        WCHAR path[128]; DWORD st = 0; char *resp = NULL;
        if (j->kind == NOP_TOGGLE) {
            _snwprintf(path, 128, L"/v1/blocks/%s", j->id);
            resp = Http(L"PATCH", path, j->checked ? "{\"to_do\":{\"checked\":true}}" : "{\"to_do\":{\"checked\":false}}", &st);
        } else if (j->kind == NOP_DELETE) {
            _snwprintf(path, 128, L"/v1/blocks/%s", j->id);
            resp = Http(L"DELETE", path, NULL, &st);
        } else if (j->kind == NOP_EDIT) {
            char u[N_MAX_TEXT * 3], esc[N_MAX_TEXT * 6 + 16], body[N_MAX_TEXT * 6 + 128];
            WideCharToMultiByte(CP_UTF8, 0, j->text, -1, u, sizeof u, NULL, NULL); JsonEsc(u, esc, sizeof esc);
            snprintf(body, sizeof body, "{\"to_do\":{\"rich_text\":[{\"type\":\"text\",\"text\":{\"content\":\"%s\"}}]}}", esc);
            _snwprintf(path, 128, L"/v1/blocks/%s", j->id);
            resp = Http(L"PATCH", path, body, &st);
        } else {                                               // NOP_ADD ou NOP_MOVE
            char u[N_MAX_TEXT * 3], esc[N_MAX_TEXT * 6 + 16], aft[48], body[N_MAX_TEXT * 6 + 256];
            WideCharToMultiByte(CP_UTF8, 0, j->text, -1, u, sizeof u, NULL, NULL);
            JsonEsc(u, esc, sizeof esc);
            WideCharToMultiByte(CP_UTF8, 0, j->after, -1, aft, sizeof aft, NULL, NULL);
            snprintf(body, sizeof body,
                "{\"children\":[{\"object\":\"block\",\"type\":\"to_do\",\"to_do\":{\"rich_text\":[{\"type\":\"text\",\"text\":{\"content\":\"%s\"}}],\"checked\":%s}}]%s%s%s}",
                esc, j->checked ? "true" : "false", aft[0] ? ",\"after\":\"" : "", aft, aft[0] ? "\"" : "");
            _snwprintf(path, 128, L"/v1/blocks/%s/children", j->page);
            resp = Http(L"PATCH", path, body, &st);
            if (j->kind == NOP_MOVE && st == 200) {                // copia criada: agora apaga o original
                free(resp);
                _snwprintf(path, 128, L"/v1/blocks/%s", j->id);
                resp = Http(L"DELETE", path, NULL, &st);
            }
        }
        free(resp);
        PostMessageW(j->hwnd, j->msg, st == 200, j->kind);
    }
    free(j);
    return 0;
}

static void Run(Job *j) {
    HANDLE h = CreateThread(NULL, 0, Worker, j, 0, NULL);
    if (h) CloseHandle(h); else free(j);
}

void Notion_FetchAsync(HWND hwnd, UINT msg, int gen) {
    Job *j = calloc(1, sizeof *j); j->kind = 0; j->hwnd = hwnd; j->msg = msg; j->gen = gen; Run(j);
}
void Notion_ToggleAsync(HWND hwnd, UINT msg, const WCHAR *id, BOOL checked) {
    Job *j = calloc(1, sizeof *j); j->kind = NOP_TOGGLE; j->hwnd = hwnd; j->msg = msg; j->checked = checked; wcsncpy(j->id, id, 39); Run(j);
}
void Notion_AddAsync(HWND hwnd, UINT msg, const WCHAR *pageId, const WCHAR *after, const WCHAR *text) {
    Job *j = calloc(1, sizeof *j); j->kind = NOP_ADD; j->hwnd = hwnd; j->msg = msg;
    wcsncpy(j->page, pageId, 39); wcsncpy(j->after, after, 39); wcsncpy(j->text, text, N_MAX_TEXT - 1); Run(j);
}
void Notion_MoveAsync(HWND hwnd, UINT msg, const WCHAR *pageId, const WCHAR *id, const WCHAR *after, const WCHAR *text, BOOL checked) {
    Job *j = calloc(1, sizeof *j); j->kind = NOP_MOVE; j->hwnd = hwnd; j->msg = msg; j->checked = checked;
    wcsncpy(j->page, pageId, 39); wcsncpy(j->id, id, 39); wcsncpy(j->after, after, 39); wcsncpy(j->text, text, N_MAX_TEXT - 1); Run(j);
}
void Notion_EditAsync(HWND hwnd, UINT msg, const WCHAR *id, const WCHAR *text) {
    Job *j = calloc(1, sizeof *j); j->kind = NOP_EDIT; j->hwnd = hwnd; j->msg = msg; wcsncpy(j->id, id, 39); wcsncpy(j->text, text, N_MAX_TEXT - 1); Run(j);
}
void Notion_DeleteAsync(HWND hwnd, UINT msg, const WCHAR *id) {
    Job *j = calloc(1, sizeof *j); j->kind = NOP_DELETE; j->hwnd = hwnd; j->msg = msg; wcsncpy(j->id, id, 39); Run(j);
}

// ------------------------------------------------------------------ bloco de notas
typedef struct { char *p; size_t n, cap; } Buf;
static void BPut(Buf *b, const char *s) {
    size_t l = strlen(s);
    if (b->n + l + 1 > b->cap) { b->cap = (b->n + l + 1) * 2; b->p = realloc(b->p, b->cap); }
    memcpy(b->p + b->n, s, l + 1); b->n += l;
}

// Linha codificada: 1a letra = tipo (p paragrafo, h titulo, b lista, n lista numerada); depois trechos, cada um
// comecando com N_RUN + marcas (1 negrito, 2 italico, 4 sublinhado, 8 tachado, 16 codigo). Quebra dentro do bloco = \v.
static WCHAR TypeLetter(const char *t) {
    if (!strncmp(t, "heading_", 8)) return L'h';
    if (!strcmp(t, "bulleted_list_item")) return L'b';
    if (!strcmp(t, "numbered_list_item")) return L'n';
    return L'p';
}
static const char *LetterType(WCHAR c) {
    return c == L'h' ? "heading_2" : c == L'b' ? "bulleted_list_item" : c == L'n' ? "numbered_list_item" : "paragraph";
}
#define IS_RUN(c) ((c) >= N_RUN && (c) < N_RUN + 32)

static void BRich(Buf *b, const WCHAR *line) {                 // "rich_text":[...], pedacos de ate 1800 (limite: 2000)
    BPut(b, "\"rich_text\":["); int first = 1;
    const WCHAR *t = line + (*line ? 1 : 0);
    while (*t) {
        int fl = 0; if (IS_RUN(*t)) fl = *t++ - N_RUN;
        size_t len = 0; while (t[len] && !IS_RUN(t[len])) len++;
        while (len) {
            size_t k = len > 1800 ? 1800 : len;
            if (k < len && t[k - 1] >= 0xD800 && t[k - 1] < 0xDC00) k--;      // nao parte um emoji ao meio
            WCHAR w[1801]; memcpy(w, t, k * sizeof(WCHAR)); w[k] = 0;
            for (WCHAR *c = w; *c; c++) if (*c == L'\v') *c = L'\n';
            char u[1800 * 3 + 1], *esc = malloc(1800 * 18 + 16);
            u[WideCharToMultiByte(CP_UTF8, 0, w, -1, u, sizeof u, NULL, NULL) - 1] = 0;
            JsonEsc(u, esc, 1800 * 18 + 16);
            BPut(b, first ? "" : ","); first = 0;
            BPut(b, "{\"type\":\"text\",\"text\":{\"content\":\""); BPut(b, esc); BPut(b, "\"}");
            if (fl) {
                char a[160]; snprintf(a, sizeof a, ",\"annotations\":{\"bold\":%s,\"italic\":%s,\"underline\":%s,\"strikethrough\":%s,\"code\":%s}",
                    fl & 1 ? "true" : "false", fl & 2 ? "true" : "false", fl & 4 ? "true" : "false", fl & 8 ? "true" : "false", fl & 16 ? "true" : "false");
                BPut(b, a);
            }
            BPut(b, "}"); free(esc); t += k; len -= k;
        }
    }
    BPut(b, "]");
}

static BOOL JTrue(J *o, const char *k) { J *v = JGet(o, k); return v && v->s && !strcmp(v->s, "true"); }
static WCHAR *Enc(J *blk) {                                    // bloco do Notion -> linha codificada
    const char *type = JS(blk, "type"); J *rt = JGet(JGet(blk, type), "rich_text");
    size_t cap = 16; for (J *e = rt ? rt->kid : NULL; e; e = e->next) cap += strlen(JS(e, "plain_text")) + 2;
    WCHAR *w = calloc(cap, sizeof(WCHAR)), *o = w; int last = -1;
    *o++ = TypeLetter(type);
    for (J *e = rt ? rt->kid : NULL; e; e = e->next) {
        const char *s = JS(e, "plain_text"); if (!*s) continue;
        J *a = JGet(e, "annotations");
        int fl = JTrue(a, "bold") | JTrue(a, "italic") << 1 | JTrue(a, "underline") << 2 | JTrue(a, "strikethrough") << 3 | JTrue(a, "code") << 4;
        if (fl != last) { *o++ = (WCHAR)(N_RUN + fl); last = fl; }
        o += MultiByteToWideChar(CP_UTF8, 0, s, -1, o, (int)(cap - (o - w))) - 1;
    }
    *o = 0;
    for (WCHAR *c = w, *d = w; ; c++) { if (*c == L'\n') *c = L'\v'; if (*c != L'\r') *d++ = *c; if (!*c) break; }
    return w;
}

static void NoteClear(NNote *n) { for (int i = 0; i < n->n; i++) free(n->b[i].text); free(n->b); n->b = NULL; n->n = 0; }
void NNote_Free(NNote *n) { if (n) { NoteClear(n); free(n); } }
static void NoteRemove(NNote *n, int i) { free(n->b[i].text); memmove(n->b + i, n->b + i + 1, (n->n - i - 1) * sizeof(NBlock)); n->n--; }
static NBlock *NoteInsert(NNote *n, int i) {
    n->b = realloc(n->b, (n->n + 1) * sizeof(NBlock));
    memmove(n->b + i + 1, n->b + i, (n->n - i) * sizeof(NBlock)); n->n++;
    ZeroMemory(&n->b[i], sizeof(NBlock)); return &n->b[i];
}

static void NoteReadCb(J *b, void *v) {                        // imagens, tabelas etc. nao tem rich_text: ignoradas e nunca apagadas
    NNote *n = v; const char *type = JS(b, "type"); J *rt = JGet(JGet(b, type), "rich_text");
    if (!strcmp(type, "child_page") && n->nk < N_MAX_NOTES) {   // subpaginas = as outras notas
        U2W(JS(b, "id"), n->kids[n->nk].id, 40); U2W(JS(JGet(b, "child_page"), "title"), n->kids[n->nk].title, 80); n->nk++;
        return;
    }
    if (!rt) return;
    NBlock *k = NoteInsert(n, n->n);
    U2W(JS(b, "id"), k->id, 40); strncpy(k->type, type, sizeof k->type - 1);
    k->kids = !strcmp(JS(b, "has_children"), "true"); k->text = Enc(b);
}
static void NoteFindCb(J *b, void *v) {
    WCHAR *found = v, t[128];
    if (found[0] || strcmp(JS(b, "type"), "child_page")) return;
    U2W(JS(JGet(b, "child_page"), "title"), t, 128);
    if (!_wcsicmp(t, NOTES_TITLE)) U2W(JS(b, "id"), found, 40);
}

static DWORD NewPage(const WCHAR *parent, const WCHAR *title, BOOL icon, WCHAR *id) {
    char p[64], t[N_MAX_CAPTION * 3 + 1], esc[N_MAX_CAPTION * 18], body[N_MAX_CAPTION * 18 + 400]; DWORD st;
    WideCharToMultiByte(CP_UTF8, 0, parent, -1, p, sizeof p, NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, title, -1, t, sizeof t, NULL, NULL); JsonEsc(t, esc, sizeof esc);
    snprintf(body, sizeof body, "{\"parent\":{\"page_id\":\"%s\"},%s\"properties\":{\"title\":{\"title\":[{\"type\":\"text\",\"text\":{\"content\":\"%s\"}}]}}}",
             p, icon ? "\"icon\":{\"type\":\"emoji\",\"emoji\":\"\xF0\x9F\x93\x9D\"}," : "", esc);
    char *resp = HttpRetry(L"POST", L"/v1/pages", body, &st);
    if (st == 200 && resp) { const char *q = resp; J *r = JParse(&q, 0); U2W(JS(r, "id"), id, 40); JFree(r); }
    free(resp); return st;
}

static DWORD NoteRead(NNote *n) {                              // acha a pagina (se preciso) e le os blocos
    DWORD st = 200;
    if (!n->pageId[0] && n->root) st = Children(g_page, NoteFindCb, n->pageId);
    NoteClear(n); n->nk = 0;
    if (st == 200 && n->pageId[0]) st = Children(n->pageId, NoteReadCb, n);
    return st;
}

static int LinesIn(const WCHAR *t) { int c = 1; for (; *t; t++) c += *t == L'\n'; return c; }
static BOOL Match(const WCHAR *t, WCHAR **l, int avail) {      // o bloco (que pode ter varias linhas) e igual as proximas linhas?
    if (LinesIn(t) > avail) return FALSE;
    for (;; l++) {
        size_t k = wcslen(*l);
        if (wcsncmp(t, *l, k)) return FALSE;
        t += k; if (!*t) return TRUE;
        if (*t++ != L'\n') return FALSE;
    }
}

// Aproxima a pagina do texto, uma operacao por vez, e mantem "n" igual ao que ja esta no Notion.
// Blocos mexidos por outro computador nao sao tocados, a menos que a mesma linha tenha mudado aqui.
static DWORD NoteSync(NNote *n, WCHAR **L, int N) {
    DWORD st; char *resp; WCHAR path[128];
    if (n->stale || !n->pageId[0]) { st = NoteRead(n); if (st != 200) return st; n->stale = FALSE; }
    if (!n->pageId[0]) { st = NewPage(g_page, NOTES_TITLE, TRUE, n->pageId); if (st != 200) return st; }   // primeira vez: cria a pagina
    for (int guard = 0; guard < 20000; guard++) {
        int p = 0, pl = 0, e = n->n, el = N;                   // trecho igual no comeco e no fim
        while (p < n->n && Match(n->b[p].text, L + pl, N - pl)) pl += LinesIn(n->b[p++].text);
        while (e > p) { int k = LinesIn(n->b[e - 1].text); if (el - k < pl || !Match(n->b[e - 1].text, L + el - k, k)) break; e--; el -= k; }
        if (p == e && pl == el) return 200;
        // a API nao insere antes do 1o bloco: nesse caso reescreve o 1o e o texto antigo entra depois dele
        if (pl < el && (p < e || (p == 0 && n->n > 0)) && n->b[p].text[0] != L[pl][0]) {   // mudou o tipo: apaga e cria de novo
            if (!n->b[p].kids) {
                _snwprintf(path, 128, L"/v1/blocks/%s", n->b[p].id);
                free(HttpRetry(L"DELETE", path, NULL, &st));
                if (st != 200 && st != 400 && st != 404) return st;
            }
            NoteRemove(n, p);
        } else if (pl < el && (p < e || (p == 0 && n->n > 0))) {      // linha alterada
            NBlock *k = &n->b[p]; Buf b = {0};
            BPut(&b, "{\""); BPut(&b, k->type); BPut(&b, "\":{"); BRich(&b, L[pl]); BPut(&b, "}}");
            _snwprintf(path, 128, L"/v1/blocks/%s", k->id);
            free(HttpRetry(L"PATCH", path, b.p, &st)); free(b.p);
            if (st == 200) { free(k->text); k->text = _wcsdup(L[pl]); }
            else if (st == 400 || st == 404) NoteRemove(n, p); // apagado em outro lugar: a linha volta como nova
            else return st;
        } else if (p < e) {                                    // linha apagada (com subitens, que nao aparecem aqui, fica no Notion)
            if (!n->b[p].kids) {
                _snwprintf(path, 128, L"/v1/blocks/%s", n->b[p].id);
                free(HttpRetry(L"DELETE", path, NULL, &st));
                if (st != 200 && st != 400 && st != 404) return st;
            }
            NoteRemove(n, p);
        } else {                                               // linhas novas, ate 50 por vez
            int cnt = el - pl > 50 ? 50 : el - pl; Buf b = {0};
            BPut(&b, "{\"children\":[");
            for (int i = 0; i < cnt; i++) {
                const char *ty = LetterType(L[pl + i][0]);
                BPut(&b, i ? ",{\"object\":\"block\",\"type\":\"" : "{\"object\":\"block\",\"type\":\""); BPut(&b, ty);
                BPut(&b, "\",\""); BPut(&b, ty); BPut(&b, "\":{"); BRich(&b, L[pl + i]); BPut(&b, "}}");
            }
            BPut(&b, "]");
            if (p > 0) { char a[48]; WideCharToMultiByte(CP_UTF8, 0, n->b[p - 1].id, -1, a, sizeof a, NULL, NULL); BPut(&b, ",\"after\":\""); BPut(&b, a); BPut(&b, "\""); }
            BPut(&b, "}");
            _snwprintf(path, 128, L"/v1/blocks/%s/children", n->pageId);
            resp = HttpRetry(L"PATCH", path, b.p, &st); free(b.p);
            if (st == 200 && resp) {
                const char *q = resp; J *r = JParse(&q, 0); J *res = JGet(r, "results"), *c = res ? res->kid : NULL;
                int got = 0;
                for (; c && got < cnt; c = c->next, got++) {
                    WCHAR *t = Enc(c); BOOL same = !wcscmp(t, L[pl + got]);
                    if (!same) { free(t); break; }
                    NBlock *k = NoteInsert(n, p + got); U2W(JS(c, "id"), k->id, 40); strncpy(k->type, JS(c, "type"), sizeof k->type - 1); k->text = t;
                }
                JFree(r); free(resp);
                if (got < cnt) { st = NoteRead(n); if (st != 200) { n->stale = TRUE; return st; } }   // resposta inesperada: rele
            } else {
                free(resp);
                if ((st == 400 || st == 404) && p > 0) NoteRemove(n, p - 1);   // o bloco de referencia sumiu
                else { n->stale = TRUE; return st ? st : 0; }                 // pode ter entrado: rele antes de tentar de novo
            }
        }
    }
    return 0;
}

typedef struct { HWND hwnd; UINT msg; WPARAM tag; NNote *n; WCHAR *text; } NoteJob;
static DWORD WINAPI NoteWorker(void *arg) {
    NoteJob *j = arg; DWORD st;
    if (!j->text) st = NoteRead(j->n);
    else {
        int N = j->text[0] ? LinesIn(j->text) : 0; WCHAR **L = malloc((N + 1) * sizeof *L), *t = j->text;
        for (int i = 0; i < N; i++) { L[i] = t; t = wcschr(t, L'\n'); if (t) *t++ = 0; }
        st = NoteSync(j->n, L, N); free(L);
    }
    j->n->ok = st == 200 ? 1 : -1;
    if (st != 200) ErrMsg(st, j->n->msg);
    if (!PostMessageW(j->hwnd, j->msg, j->tag, (LPARAM)j->n)) NNote_Free(j->n);
    free(j->text); free(j);
    return 0;
}

void Notion_NoteFetchAsync(HWND hwnd, UINT msg, const WCHAR *pageId, WPARAM tag) {
    NoteJob *j = calloc(1, sizeof *j); j->hwnd = hwnd; j->msg = msg; j->tag = tag; j->n = calloc(1, sizeof(NNote));
    if (pageId && pageId[0]) wcsncpy(j->n->pageId, pageId, 39); else j->n->root = TRUE;
    HANDLE h = CreateThread(NULL, 0, NoteWorker, j, 0, NULL); if (h) CloseHandle(h);
}
HANDLE Notion_NoteSaveAsync(HWND hwnd, UINT msg, NNote *base, const WCHAR *text, WPARAM tag) {
    NoteJob *j = calloc(1, sizeof *j); j->hwnd = hwnd; j->msg = msg; j->tag = tag; j->n = base; j->text = _wcsdup(text);
    return CreateThread(NULL, 0, NoteWorker, j, 0, NULL);
}

typedef struct { HWND hwnd; UINT msg; WPARAM tag; NPageOp *op; } OpJob;
static DWORD WINAPI OpWorker(void *arg) {
    OpJob *j = arg; NPageOp *o = j->op; DWORD st = 200; WCHAR path[96];
    char t[400], esc[2400], body[3000];
    WideCharToMultiByte(CP_UTF8, 0, o->title, -1, t, sizeof t, NULL, NULL); JsonEsc(t, esc, sizeof esc);
    if (o->op == NPAGE_CREATE) {
        if (!o->parent[0]) {                                   // pagina "Bloco de notas" ainda nao achada: acha ou cria
            NNote r = {0}; r.root = TRUE; st = NoteRead(&r); NoteClear(&r);
            if (st == 200 && !r.pageId[0]) st = NewPage(g_page, NOTES_TITLE, TRUE, r.pageId);
            wcscpy(o->parent, r.pageId);
        }
        if (st == 200) st = NewPage(o->parent, o->title, FALSE, o->id);
    } else {
        _snwprintf(path, 96, L"/v1/pages/%s", o->id);
        if (o->op == NPAGE_RENAME) snprintf(body, sizeof body, "{\"properties\":{\"title\":{\"title\":[{\"type\":\"text\",\"text\":{\"content\":\"%s\"}}]}}}", esc);
        else strcpy(body, "{\"archived\":true}");
        free(HttpRetry(L"PATCH", path, body, &st));
    }
    o->ok = st == 200; if (!o->ok) ErrMsg(st, o->msg);
    if (!PostMessageW(j->hwnd, j->msg, j->tag, (LPARAM)o)) free(o);
    free(j); return 0;
}
void Notion_PageOpAsync(HWND hwnd, UINT msg, int op, const WCHAR *id, const WCHAR *title, WPARAM tag) {
    OpJob *j = calloc(1, sizeof *j); j->hwnd = hwnd; j->msg = msg; j->tag = tag; j->op = calloc(1, sizeof(NPageOp));
    j->op->op = op; wcsncpy(op == NPAGE_CREATE ? j->op->parent : j->op->id, id ? id : L"", 39); wcsncpy(j->op->title, title ? title : L"", 79);
    HANDLE h = CreateThread(NULL, 0, OpWorker, j, 0, NULL); if (h) CloseHandle(h);
}

// ------------------------------------------------------------------ prints (pagina "Prints": um bloco de imagem por print)
#define PRINTS_TITLE L"Prints"
static void PrintsFindCb(J *b, void *v) {
    WCHAR *found = v, t[128];
    if (found[0] || strcmp(JS(b, "type"), "child_page")) return;
    U2W(JS(JGet(b, "child_page"), "title"), t, 128);
    if (!_wcsicmp(t, PRINTS_TITLE)) U2W(JS(b, "id"), found, 40);
}
static void PlainRich(J *rt, WCHAR *out, int n) { RichText(rt, out, n); }
void Notion_NormId(WCHAR *id) { WCHAR *d = id; for (WCHAR *c = id; *c; c++) if (*c != L'-') *d++ = *c; *d = 0; }
static void LinkId(const char *url, WCHAR *out) {              // ultimos 32 digitos hexadecimais do endereco de uma pagina
    char run[256]; int n = 0; out[0] = 0;
    for (;; url++) {
        if (*url && strchr("0123456789abcdefABCDEF", *url)) { if (n < 255) run[n++] = *url; continue; }
        if (*url == '-') continue;
        if (n >= 32) for (int i = 0; i <= 32; i++) out[i] = i < 32 ? (WCHAR)(run[n - 32 + i] | (run[n - 32 + i] >= 'A' ? 32 : 0)) : 0;
        n = 0; if (!*url || *url == '?' || *url == '#') return;
    }
}
static void PrintsReadCb(J *b, void *v) {
    NPrints *p = v;
    if (!strcmp(JS(b, "type"), "child_page") && p->nc < N_MAX_PRINTS) {          // os quadros
        U2W(JS(b, "id"), p->kids[p->nc].id, 40); Notion_NormId(p->kids[p->nc].id);
        U2W(JS(JGet(b, "child_page"), "title"), p->kids[p->nc].title, 128); p->nc++; return;
    }
    if (!strcmp(JS(b, "type"), "code") && !p->ink) {               // riscos da caneta de um quadro
        WCHAR *t = Enc(b), *r = wcsstr(t, L"riscos1;"); if (r) { p->ink = _wcsdup(r); U2W(JS(b, "id"), p->inkId, 40); } free(t); return;
    }
    if (strcmp(JS(b, "type"), "image") || p->n >= N_MAX_PRINTS) return;
    NPrint *it = &p->items[p->n++]; ZeroMemory(it, sizeof *it);
    J *im = JGet(b, "image"); const char *kind = JS(im, "type");
    U2W(JS(b, "id"), it->id, 40);
    PlainRich(JGet(im, "caption"), it->caption, N_MAX_CAPTION);
    strncpy(it->url, JS(JGet(im, kind), "url"), sizeof it->url - 1);
    J *cap = JGet(im, "caption");
    for (J *e = cap ? cap->kid : NULL; e && !it->link[0]; e = e->next) {
        LinkId(JS(JGet(JGet(e, "text"), "link"), "url"), it->link); if (!it->link[0]) LinkId(JS(e, "href"), it->link);
    }
}
static void PrintsLinks(NPrints *p) {                          // so vale link para uma subpagina de Prints; sem link, vale o nome igual
    for (int i = 0; i < p->n; i++) {
        BOOL ok = FALSE; for (int k = 0; k < p->nc; k++) ok |= !wcscmp(p->kids[k].id, p->items[i].link);
        if (!ok) p->items[i].link[0] = 0;
    }
    for (int k = 0; k < p->nc; k++) {
        BOOL used = FALSE; for (int i = 0; i < p->n; i++) used |= !wcscmp(p->kids[k].id, p->items[i].link);
        for (int i = p->n - 1; i >= 0 && !used; i--) if (!p->items[i].link[0] && p->items[i].caption[0] && !wcsncmp(p->items[i].caption, p->kids[k].title, 127)) { wcscpy(p->items[i].link, p->kids[k].id); used = TRUE; }
    }
}
static DWORD PrintsPage(WCHAR *id, BOOL create) {              // acha (ou cria) a pagina Prints
    DWORD st = 200;
    if (!id[0]) st = Children(g_page, PrintsFindCb, id);
    if (st == 200 && !id[0] && create) {
        char p[64], body[512]; WideCharToMultiByte(CP_UTF8, 0, g_page, -1, p, sizeof p, NULL, NULL);
        snprintf(body, sizeof body, "{\"parent\":{\"page_id\":\"%s\"},\"icon\":{\"type\":\"emoji\",\"emoji\":\"\xF0\x9F\x96\xBC\xEF\xB8\x8F\"},"
                 "\"properties\":{\"title\":{\"title\":[{\"type\":\"text\",\"text\":{\"content\":\"Prints\"}}]}}}", p);
        char *resp = HttpRetry(L"POST", L"/v1/pages", body, &st);
        if (st == 200 && resp) { const char *q = resp; J *r = JParse(&q, 0); U2W(JS(r, "id"), id, 40); JFree(r); }
        free(resp);
    }
    return st;
}

// Legenda em JSON (malloc): texto e, se "link", ligada a pagina do Notion.
static char *CapJson(const WCHAR *text, const WCHAR *link) {
    char t[N_MAX_CAPTION * 3 + 1], esc[N_MAX_CAPTION * 18], l[48] = ""; char *o = malloc(sizeof esc + 256);
    WideCharToMultiByte(CP_UTF8, 0, text, -1, t, sizeof t, NULL, NULL); JsonEsc(t, esc, sizeof esc);
    if (link) WideCharToMultiByte(CP_UTF8, 0, link, -1, l, sizeof l, NULL, NULL);
    if (!esc[0]) strcpy(o, "[]");
    else if (l[0]) sprintf(o, "[{\"type\":\"text\",\"text\":{\"content\":\"%s\",\"link\":{\"url\":\"https://www.notion.so/%s\"}}}]", esc, l);
    else sprintf(o, "[{\"type\":\"text\",\"text\":{\"content\":\"%s\"}}]", esc);
    return o;
}
static DWORD SetCaption(const WCHAR *id, const WCHAR *text, const WCHAR *link) {
    char *c = CapJson(text, link), *b = malloc(strlen(c) + 64); WCHAR path[96]; DWORD st;
    sprintf(b, "{\"image\":{\"caption\":%s}}", c); _snwprintf(path, 96, L"/v1/blocks/%s", id);
    free(HttpRetry(L"PATCH", path, b, &st)); free(b); free(c); return st;
}
static DWORD SetTitle(const WCHAR *page, const WCHAR *title) {
    char t[N_MAX_CAPTION * 3 + 1], esc[N_MAX_CAPTION * 18], *b = malloc(sizeof esc + 128); WCHAR path[96]; DWORD st;
    WideCharToMultiByte(CP_UTF8, 0, title, -1, t, sizeof t, NULL, NULL); JsonEsc(t, esc, sizeof esc);
    sprintf(b, "{\"properties\":{\"title\":{\"title\":[{\"type\":\"text\",\"text\":{\"content\":\"%s\"}}]}}}", esc);
    _snwprintf(path, 96, L"/v1/pages/%s", page); free(HttpRetry(L"PATCH", path, b, &st)); free(b); return st;
}
static DWORD DropBlock(const WCHAR *id) {                      // ja apagado conta como certo
    WCHAR path[96]; DWORD st; _snwprintf(path, 96, L"/v1/blocks/%s", id);
    free(HttpRetry(L"DELETE", path, NULL, &st)); return st == 400 || st == 404 ? 200 : st;
}
// Envia uma imagem e cria o bloco dela no fim da pagina.
static DWORD SendImage(const WCHAR *page, const void *data, int len, BOOL jpeg, const char *cap, WCHAR *id) {
    char body[256], up[64] = "", *resp; WCHAR path[160]; DWORD st; id[0] = 0;
    snprintf(body, sizeof body, "{\"filename\":\"print.%s\",\"content_type\":\"%s\"}", jpeg ? "jpg" : "png", jpeg ? "image/jpeg" : "image/png");
    resp = HttpRetry(L"POST", L"/v1/file_uploads", body, &st);
    if (st == 200 && resp) { const char *q = resp; J *r = JParse(&q, 0); strncpy(up, JS(r, "id"), 63); JFree(r); }
    free(resp); if (st != 200 || !up[0]) return st == 200 ? 0 : st;
    static const char bnd[] = "----PainelLevePrint7d3f";
    char head[300], tail[64], ct[96];
    int hl = snprintf(head, sizeof head, "--%s\r\nContent-Disposition: form-data; name=\"file\"; filename=\"print.%s\"\r\nContent-Type: %s\r\n\r\n",
                      bnd, jpeg ? "jpg" : "png", jpeg ? "image/jpeg" : "image/png");
    int tl = snprintf(tail, sizeof tail, "\r\n--%s--\r\n", bnd);
    char *b = malloc(hl + len + tl); memcpy(b, head, hl); memcpy(b + hl, data, len); memcpy(b + hl + len, tail, tl);
    snprintf(ct, sizeof ct, "multipart/form-data; boundary=%s", bnd);
    _snwprintf(path, 160, L"/v1/file_uploads/%S/send", up);
    for (int i = 0;; i++) { free(HttpEx(L"POST", path, b, (DWORD)(hl + len + tl), ct, &st)); if (st != 429 || i == 3) break; Sleep(1000 * (i + 1)); }
    free(b); if (st != 200) return st;
    char *bb = malloc((cap ? strlen(cap) : 0) + 256);
    sprintf(bb, "{\"children\":[{\"object\":\"block\",\"type\":\"image\",\"image\":{\"type\":\"file_upload\",\"file_upload\":{\"id\":\"%s\"}%s%s}}]}", up, cap ? ",\"caption\":" : "", cap ? cap : "");
    _snwprintf(path, 160, L"/v1/blocks/%s/children", page);
    resp = HttpRetry(L"PATCH", path, bb, &st); free(bb);
    if (st == 200 && resp) {
        const char *q = resp; J *r = JParse(&q, 0); J *res = JGet(r, "results"), *last = NULL;
        for (J *c = res ? res->kid : NULL; c; c = c->next) if (!strcmp(JS(c, "type"), "image")) last = c;
        if (last) U2W(JS(last, "id"), id, 40);
        JFree(r);
    }
    free(resp); return st == 200 && !id[0] ? 0 : st;
}

typedef struct { int kind; HWND hwnd; UINT msg; WPARAM tag; NPrints *p; NPrintOp *op; } PJob;
static DWORD WINAPI PrintsWorker(void *arg) {
    PJob *j = arg; DWORD st = 200; WCHAR path[160];
    if (j->kind == 0) {                                        // lista
        NPrints *p = j->p;
        st = PrintsPage(p->pageId, FALSE);
        if (st == 200 && p->pageId[0]) st = Children(p->pageId, PrintsReadCb, p);
        if (st == 200) PrintsLinks(p);
        p->ok = st == 200 ? 1 : -1; if (st != 200) ErrMsg(st, p->msg);
        if (!PostMessageW(j->hwnd, j->msg, j->tag, (LPARAM)p)) free(p);
    } else {
        NPrintOp *o = j->op;
        if (o->op == NPRINT_UPLOAD) {
            st = PrintsPage(o->page, TRUE);
            if (st == 200) st = SendImage(o->page, o->data, o->len, o->jpeg, NULL, o->id);
        } else if (o->op == NPRINT_CAPTION) {
            st = SetCaption(o->id, o->caption, o->page);
            if (st == 200 && o->page[0]) st = SetTitle(o->page, o->caption);
        } else if (o->op == NPRINT_DELETE) {
            _snwprintf(path, 160, L"/v1/blocks/%s", o->id);
            free(HttpRetry(L"DELETE", path, NULL, &st));
            if (st == 404) st = 200;
        } else if (o->op == NPRINT_DOWNLOAD) {                 // link assinado do Notion (sem o token)
            URL_COMPONENTS uc = { sizeof uc }; WCHAR host[256], up[2048], url[2048];
            MultiByteToWideChar(CP_UTF8, 0, o->url, -1, url, 2048);
            uc.lpszHostName = host; uc.dwHostNameLength = 256; uc.lpszUrlPath = up; uc.dwUrlPathLength = 2048;
            WCHAR extra[2048]; uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 2048;
            st = 0;
            if (WinHttpCrackUrl(url, 0, 0, &uc)) {
                wcscat(up, extra);
                HINTERNET s = WinHttpOpen(L"PainelLeve", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, NULL, NULL, 0);
                HINTERNET c = s ? WinHttpConnect(s, host, uc.nPort, 0) : NULL;
                HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", up, NULL, NULL, NULL, uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : NULL;
                if (r) WinHttpSetTimeouts(s, 5000, 5000, 15000, 30000);
                if (r && WinHttpSendRequest(r, NULL, 0, NULL, 0, 0, 0) && WinHttpReceiveResponse(r, NULL)) {
                    DWORD sz = sizeof st; WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &st, &sz, NULL);
                    WCHAR tmp[MAX_PATH + 8]; _snwprintf(tmp, MAX_PATH + 8, L"%s.tmp", o->file);
                    FILE *f = st == 200 ? _wfopen(tmp, L"wb") : NULL; DWORD avail, got; char buf[16384]; BOOL ok = f != NULL;
                    while (f && WinHttpQueryDataAvailable(r, &avail) && avail) {
                        if (avail > sizeof buf) avail = sizeof buf;
                        if (!WinHttpReadData(r, buf, avail, &got) || fwrite(buf, 1, got, f) != got) { ok = FALSE; break; }
                    }
                    if (f) { ok = !fclose(f) && ok; if (ok) MoveFileExW(tmp, o->file, MOVEFILE_REPLACE_EXISTING); else { DeleteFileW(tmp); st = 0; } }
                }
                if (r) WinHttpCloseHandle(r);
                if (c) WinHttpCloseHandle(c);
                if (s) WinHttpCloseHandle(s);
            }
        }
        o->ok = st == 200; if (!o->ok) ErrMsg(st, o->msg);
        free(o->data); o->data = NULL;
        if (!PostMessageW(j->hwnd, j->msg, j->tag, (LPARAM)o)) free(o);
    }
    free(j); return 0;
}
void Notion_PrintsFetchAsync(HWND hwnd, UINT msg, const WCHAR *pageId, WPARAM tag) {
    PJob *j = calloc(1, sizeof *j); j->hwnd = hwnd; j->msg = msg; j->tag = tag; j->p = calloc(1, sizeof(NPrints)); if (pageId) wcsncpy(j->p->pageId, pageId, 39);
    HANDLE h = CreateThread(NULL, 0, PrintsWorker, j, 0, NULL); if (h) CloseHandle(h);
}
void Notion_PrintOpAsync(HWND hwnd, UINT msg, NPrintOp *op, WPARAM tag) {
    PJob *j = calloc(1, sizeof *j); j->kind = 1; j->hwnd = hwnd; j->msg = msg; j->tag = tag; j->op = op;
    HANDLE h = CreateThread(NULL, 0, PrintsWorker, j, 0, NULL); if (h) CloseHandle(h);
}

// ------------------------------------------------------------------ quadros
static BYTE *FileBytes(const WCHAR *f, int *len) {
    FILE *fp = _wfopen(f, L"rb"); if (!fp) return NULL;
    fseek(fp, 0, SEEK_END); long n = ftell(fp); rewind(fp); BYTE *b = n > 0 ? malloc(n) : NULL;
    if (b && fread(b, 1, n, fp) != (size_t)n) { free(b); b = NULL; }
    fclose(fp); *len = (int)n; return b;
}
static WCHAR *InkIds(const NBoard *b) {                        // "p3|..." -> "#<id do bloco>|..."; 1a letra sobrando (ver BRich)
    size_t cap = wcslen(b->ink) + 2, seg = 0; for (const WCHAR *c = b->ink; *c; c++) seg += *c == L';';
    WCHAR *o = malloc((cap + seg * 40) * sizeof(WCHAR)), *d = o; *d++ = L'p';
    for (const WCHAR *c = b->ink; *c;) {
        const WCHAR *e = wcschr(c, L';'); size_t n = e ? (size_t)(e - c) + 1 : wcslen(c); int i = -1;
        if (*c == L'p') { i = _wtoi(c + 1); const WCHAR *bar = wcschr(c, L'|'); if (i < 0 || i >= b->n || !b->p[i].id[0] || !bar) { c += n; continue; }
            *d++ = L'#'; for (const WCHAR *k = b->p[i].id; *k; k++) if (*k != L'-') *d++ = *k; n -= bar - c; c = bar; }
        memcpy(d, c, n * sizeof(WCHAR)); d += n; c += n;
    }
    *d = 0; return o;
}
static DWORD InkSync(NBoard *b) {
    DWORD st = 200; WCHAR path[96];
    if (!b->ink) { if (b->inkId[0]) { st = DropBlock(b->inkId); if (st == 200) b->inkId[0] = 0; } return st; }
    WCHAR *t = InkIds(b); Buf r = {0}; BRich(&r, t); free(t);
    if (b->inkId[0]) {
        Buf q = {0}; BPut(&q, "{\"code\":{"); BPut(&q, r.p); BPut(&q, "}}"); _snwprintf(path, 96, L"/v1/blocks/%s", b->inkId);
        free(HttpRetry(L"PATCH", path, q.p, &st)); free(q.p);
        if (st == 400 || st == 404) b->inkId[0] = 0;           // apagado por fora: cria de novo
    }
    if (!b->inkId[0]) {
        Buf q = {0}; BPut(&q, "{\"children\":[{\"object\":\"block\",\"type\":\"code\",\"code\":{\"language\":\"plain text\","); BPut(&q, r.p); BPut(&q, "}}]}");
        _snwprintf(path, 96, L"/v1/blocks/%s/children", b->page); char *resp = HttpRetry(L"PATCH", path, q.p, &st); free(q.p);
        if (st == 200 && resp) { const char *p = resp; J *j = JParse(&p, 0), *res = JGet(j, "results"); if (res && res->kid) U2W(JS(res->kid, "id"), b->inkId, 40); JFree(j); }
        free(resp);
    }
    free(r.p); return st;
}
typedef struct { HWND hwnd; UINT msg; WPARAM tag; NBoard *b; } BJob;
static DWORD BoardSync(NBoard *b) {
    DWORD st; WCHAR path[96]; int cl = 0; BYTE *comp = b->render ? b->render(b, &cl) : NULL;
    if (comp) { FILE *f = _wfopen(b->compFile, L"wb"); if (f) { fwrite(comp, 1, cl, f); fclose(f); } }   // antes da rede: a miniatura vale mesmo sem internet
    st = PrintsPage(b->prints, TRUE); if (st != 200) goto end;
    if (b->page[0]) {                                          // apagado por fora (Notion, outro PC): cria de novo, nada se perde
        _snwprintf(path, 96, L"/v1/pages/%s", b->page);
        char *resp = HttpRetry(L"GET", path, NULL, &st); BOOL gone = st == 404;
        if (st == 200 && resp) { const char *q = resp; J *r = JParse(&q, 0); gone = JTrue(r, "archived") || JTrue(r, "in_trash"); JFree(r); }
        free(resp); if (st != 200 && st != 404) goto end;
        if (gone) { b->page[0] = b->inkId[0] = 0; for (int i = 0; i < b->n; i++) b->p[i].id[0] = 0; }
    }
    if (!b->page[0]) { st = NewPage(b->prints, b->name, FALSE, b->page); if (st != 200) goto end; Notion_NormId(b->page); b->renamed = FALSE; }
    for (int i = 0; i < b->n; i++) {
        NBoardPart *p = &b->p[i];
        if (p->gone) { if (p->id[0]) { st = DropBlock(p->id); if (st != 200) goto end; p->id[0] = 0; } p->dirty = FALSE; continue; }
        WCHAR pos[96]; _snwprintf(pos, 96, L"quadro %d %d %d %d %d", p->x, p->y, p->w, p->h, p->z);
        if (p->id[0] && p->dirty) {
            st = SetCaption(p->id, pos, NULL);
            if (st == 400 || st == 404) p->id[0] = 0; else if (st != 200) goto end;
        }
        if (!p->id[0]) {
            int len = 0; BYTE *d = FileBytes(p->file, &len); if (!d) { st = 200; continue; }
            char *c = CapJson(pos, NULL); st = SendImage(b->page, d, len, len > 2 && d[0] == 0xFF, c, p->id); free(c); free(d);
            if (st != 200) goto end;
        }
        p->dirty = FALSE;
    }
    st = InkSync(b); if (st != 200) goto end;
    if (b->renamed) { st = SetTitle(b->page, b->name); if (st != 200) goto end; }
    if (comp) {                                                // imagem nova entra no fim (= mais recente na galeria) e a antiga sai
        WCHAR id[40]; char *c = CapJson(b->name, b->page); st = SendImage(b->prints, comp, cl, FALSE, c, id); free(c);
        if (st != 200) goto end;
        if (b->comp[0]) DropBlock(b->comp);
        wcscpy(b->comp, id);
    } else if (b->renamed && b->comp[0]) { st = SetCaption(b->comp, b->name, b->page); if (st != 200) goto end; }
    b->renamed = FALSE; st = 200;
end:
    free(comp); return st;
}
static DWORD WINAPI BoardWorker(void *arg) {
    BJob *j = arg; DWORD st = BoardSync(j->b);
    j->b->ok = st == 200; if (st != 200) ErrMsg(st, j->b->msg);
    if (!PostMessageW(j->hwnd, j->msg, j->tag, (LPARAM)j->b)) { free(j->b->ink); free(j->b); }
    free(j); return 0;
}
void Notion_BoardSaveAsync(HWND hwnd, UINT msg, NBoard *b, WPARAM tag) {
    BJob *j = calloc(1, sizeof *j); j->hwnd = hwnd; j->msg = msg; j->b = b; j->tag = tag;
    HANDLE h = CreateThread(NULL, 0, BoardWorker, j, 0, NULL); if (h) CloseHandle(h);
}
