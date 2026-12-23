// Aba "Notas": varias notas com formatacao, salvas sozinhas no Notion (pagina "Bloco de notas" e subpaginas).
#pragma once
#include <windows.h>

#define WM_NOTES (WM_APP + 12)   // ao painel: w 0 = redesenhar; w 1 = abrir renomear da nota l; w 2 = renomear perdeu o foco

void Notes_Init(HINSTANCE hinst, const WCHAR *file);    // file: rascunho local da nota Geral (as outras: notas-<id>.txt)
HWND Notes_Create(HWND parent, COLORREF bg, COLORREF ink);   // cria a caixa (escondida); a cada abertura do painel
void Notes_Show(const RECT *r);                         // mostra em r e carrega do Notion; NULL esconde e salva
void Notes_Changed(void);                               // EN_CHANGE da caixa
void Notes_Refresh(void);
void Notes_Closing(void);                               // antes de destruir o painel: guarda e envia o que falta
void Notes_Shutdown(void);                              // ao sair do app: espera os envios terminarem (poucos segundos)
const WCHAR *Notes_Status(BOOL *error);
const WCHAR *Notes_PageId(void);
void Notes_Scroll(int *first, int *visible, int *total);
// lista de notas (0 = Geral)
int Notes_Count(void);
int Notes_Current(void);
const WCHAR *Notes_Title(int i, BOOL *visible);
int Notes_At(int row);                                  // nota mostrada na linha row (ordem escolhida), -1 = acabou
void Notes_Move(int i, int row);                        // solta a nota i antes da linha row; a ordem fica em notas-ordem.txt
void Notes_Select(int i);
void Notes_New(void);
void Notes_Delete(int i);                               // vai para a lixeira do Notion
void Notes_BeginRename(int i, const RECT *r, HFONT font);
void Notes_RenameCommit(void);
BOOL Notes_Renaming(void);
// formatacao: 1 negrito, 2 italico, 4 sublinhado, 8 tachado; 'h' titulo, 'b' lista, 'n' lista numerada
void Notes_Format(int cmd);
int Notes_FormatState(void);                            // marcas da selecao + 256 titulo, 512 lista, 1024 numerada
void Notes_Theme(COLORREF bg, COLORREF ink);                // troca as cores da caixa aberta
