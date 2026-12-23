// Quadro: janela para montar prints lado a lado (como no Paint), aberta pela aba Prints. Ver board.c.
#pragma once
#include <windows.h>
#include "notion.h"

void Board_Init(HINSTANCE hinst, const WCHAR *dir);        // dir: pasta do app (copias em dir\prints\q-*)
// page/key/comp vazios = quadro novo. addFile: imagem a acrescentar (NULL = nenhuma).
void Board_Open(const WCHAR *page, const WCHAR *key, const WCHAR *comp, const WCHAR *name, const WCHAR *addFile);
BOOL Board_Rename(const WCHAR *page, const WCHAR *key, const WCHAR *name);   // FALSE: nao esta em memoria, renomeie direto no Notion
void Board_Delete(const WCHAR *page, const WCHAR *key);
void Board_Resume(void);                                   // envia o que ficou pendente (sem internet, PC desligado)
void Board_Prune(const NPrints *list);                     // apaga copias de quadros que nao existem mais no Notion
void Board_Theme(void);
void Board_Shutdown(void);
