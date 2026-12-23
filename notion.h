// Integracao do checklist com o Notion (API oficial, WinHTTP). Parte do PainelLeve.
// config.ini, secao [notion]:
//   token=ntn_...        cole aqui o token da integracao; na 1a execucao ele e cifrado (DPAPI) e vira "token_protegido"
//   pagina=<id>          pagina-mae com as subpaginas "Checklist DD/MM" (padrao: Checklists diarios)
#pragma once
#include <windows.h>

#define N_MAX_ITEMS 80
#define N_MAX_TEXT  128

// Em titulos de secao, "after" guarda o ultimo bloco da secao: itens novos dela entram depois dele.
typedef struct { WCHAR id[40]; WCHAR after[40]; WCHAR text[N_MAX_TEXT]; BOOL done, header; } NItem;

typedef struct {
    int ok;                       // 1 = pagina de hoje lida; 0 = sem pagina hoje; -1 = erro
    int gen;                      // copia do "gen" pedido, para descartar respostas velhas
    int count; NItem items[N_MAX_ITEMS];
    WCHAR pageId[40];             // pagina "Checklist DD/MM" de hoje
    WCHAR msg[96];                // motivo, quando ok != 1
} NResult;

enum { NOP_TOGGLE = 1, NOP_ADD, NOP_DELETE, NOP_MOVE, NOP_EDIT };

BOOL Notion_Init(const WCHAR *ini);           // TRUE se ha token configurado
BOOL Notion_Enabled(void);
// Todas rodam numa thread e avisam a janela com PostMessage:
void Notion_FetchAsync(HWND notify, UINT msg, int gen);              // lParam = NResult* (quem recebe da free)
void Notion_ToggleAsync(HWND notify, UINT msg, const WCHAR *blockId, BOOL checked); // wParam = ok, lParam = NOP_*
void Notion_AddAsync(HWND notify, UINT msg, const WCHAR *pageId, const WCHAR *after, const WCHAR *text);
void Notion_EditAsync(HWND notify, UINT msg, const WCHAR *blockId, const WCHAR *text);   // troca o texto de um item
void Notion_DeleteAsync(HWND notify, UINT msg, const WCHAR *blockId);
// Mover = criar copia depois de "after" (com a mesma marcacao) e so entao apagar o original.
void Notion_MoveAsync(HWND notify, UINT msg, const WCHAR *pageId, const WCHAR *blockId, const WCHAR *after, const WCHAR *text, BOOL checked);

// ---- Bloco de notas: pagina "Bloco de notas" dentro da pagina-mae (a nota "Geral") e as subpaginas dela (as outras notas).
// Um bloco do Notion por linha; o texto vai codificado com tipo e formatacao (ver Enc em notion.c).
#define N_RUN       0xE000        // inicio de trecho: N_RUN + marcas (1 negrito, 2 italico, 4 sublinhado, 8 tachado, 16 codigo)
#define N_MAX_NOTES 60
typedef struct { WCHAR id[40]; char type[24]; BOOL kids; WCHAR *text; } NBlock;
typedef struct {
    int ok;                       // 1 = certo; -1 = erro (motivo em msg)
    BOOL root, stale;             // root: e a pagina "Bloco de notas"; stale: reler os blocos antes de comparar
    WCHAR msg[96], pageId[40];    // pageId vazio = a pagina ainda nao existe (criada ao salvar)
    NBlock *b; int n;             // blocos de texto, como estao no Notion
    int nk; struct { WCHAR id[40], title[80]; } kids[N_MAX_NOTES];   // subpaginas (so na leitura da raiz)
} NNote;
void NNote_Free(NNote *n);
// pageId NULL = a raiz. wParam = tag, lParam = NNote* (de quem recebe).
void Notion_NoteFetchAsync(HWND notify, UINT msg, const WCHAR *pageId, WPARAM tag);
// Envia so as linhas que mudaram entre "base" e "text" (linhas separadas por \n). Fica dono de "base" e a devolve
// atualizada em lParam, mesmo em caso de erro. Retorna a thread (fechar com CloseHandle) ou NULL.
HANDLE Notion_NoteSaveAsync(HWND notify, UINT msg, NNote *base, const WCHAR *text, WPARAM tag);

enum { NPAGE_CREATE = 1, NPAGE_RENAME, NPAGE_ARCHIVE };     // arquivar = vai para a lixeira do Notion (30 dias)
typedef struct { int op, ok; WCHAR id[40], parent[40], title[80], msg[96]; } NPageOp;
// CREATE: id = pagina-mae (vazio = acha ou cria "Bloco de notas"). lParam = NPageOp* (de quem recebe, free).
void Notion_PageOpAsync(HWND notify, UINT msg, int op, const WCHAR *id, const WCHAR *title, WPARAM tag);

// ---- Prints: pagina "Prints" dentro da pagina-mae, um bloco de imagem (com legenda) por print.
#define N_MAX_PRINTS  200
#define N_MAX_CAPTION 200
typedef struct { WCHAR id[40], caption[N_MAX_CAPTION], link[40]; char url[1800]; } NPrint;   // link: pagina do quadro (vazio = print solto)
typedef struct { int ok; WCHAR msg[96], pageId[40]; int n; NPrint items[N_MAX_PRINTS]; int nc; struct { WCHAR id[40], title[128]; } kids[N_MAX_PRINTS]; WCHAR *ink, inkId[40]; } NPrints;   // ink: riscos da caneta (so em paginas de quadro; free)   // em ordem do Notion (mais antigo primeiro)
void Notion_PrintsFetchAsync(HWND notify, UINT msg, const WCHAR *pageId, WPARAM tag);   // wParam = tag, lParam = NPrints* (de quem recebe, free)

enum { NPRINT_UPLOAD = 1, NPRINT_CAPTION, NPRINT_DELETE, NPRINT_DOWNLOAD };
typedef struct {
    int op, ok; WCHAR msg[96];
    WCHAR page[40], id[40];       // UPLOAD: page (vazio = acha ou cria Prints) e devolve o id do bloco novo
    WCHAR caption[N_MAX_CAPTION]; // CAPTION (com page = pagina do quadro: renomeia a pagina junto)
    void *data; int len; BOOL jpeg;   // UPLOAD: bytes da imagem (o trabalho libera)
    char url[1800]; WCHAR file[MAX_PATH];   // DOWNLOAD: link do Notion -> arquivo
} NPrintOp;
void Notion_PrintOpAsync(HWND notify, UINT msg, NPrintOp *op, WPARAM tag);  // op alocado com calloc; volta em lParam (free)

// ---- Quadros: varios prints arrumados lado a lado. Cada quadro e uma subpagina de "Prints" com um bloco de imagem por print
// (legenda "quadro x y w h z"); a imagem pronta do conjunto fica na pagina Prints, com a legenda ligada a subpagina.
#define N_MAX_PARTS 60
typedef struct { WCHAR id[40], file[MAX_PATH]; int x, y, w, h, z; BOOL gone, dirty; } NBoardPart;
typedef struct NBoard {
    int ok, rev; WCHAR msg[96];
    WCHAR prints[40], page[40], comp[40], name[N_MAX_CAPTION], compFile[MAX_PATH];   // comp: bloco da imagem pronta
    BOOL renamed;
    WCHAR *ink, inkId[40];                                    // riscos da caneta em texto (NULL = nenhum): um bloco de codigo na pagina; "p<n>" vira o id do print n
    BYTE *(*render)(struct NBoard *b, int *len);              // monta a imagem pronta (PNG, malloc); NULL = deixa a que esta la
    int n; NBoardPart p[N_MAX_PARTS];                         // o trabalho preenche os ids e limpa "dirty" do que ja foi
} NBoard;
void Notion_BoardSaveAsync(HWND notify, UINT msg, NBoard *b, WPARAM tag);   // b com calloc; volta em lParam (free), mesmo com erro
void Notion_NormId(WCHAR *id);                                // tira os tracos do id
