// Aba "Prints": galeria de imagens com legenda, guardada na pagina "Prints" do Notion. Parte do checklist.
#pragma once
#include <windows.h>

void Prints_Init(HINSTANCE hinst, const WCHAR *dir);       // dir: pasta do app (o cache fica em dir\prints)
void Prints_Attach(HWND panel, HFONT font, HFONT small);   // a cada abertura do painel
void Prints_Detach(void);                                  // painel fechando
void Prints_Refresh(void);                                 // le a lista do Notion e baixa o que falta
void Prints_Paint(HDC dc, const RECT *area, int hot);      // hot: indice sob o mouse (-1 = nenhum)
int  Prints_HitTest(int x, int y);                         // indice do print em (x, y) ou -1
void Prints_Wheel(int delta);
BOOL Prints_Paste(void);                                   // Ctrl+V: TRUE se havia imagem
void Prints_Open(int i);                                   // abre a imagem no visualizador do Windows
void Prints_Menu(int i, POINT screen);                     // botao direito
void Prints_EndEdit(BOOL ok);
const WCHAR *Prints_Status(BOOL *error);
const WCHAR *Prints_PageId(void);
// Usados pelo quadro (board.c):
const WCHAR *Prints_ExtOf(const BYTE *data, int len);      // png, jpg ou gif
BYTE *Prints_ReadFile(const WCHAR *file, int *len);        // ate 19 MB (malloc)
BYTE *Prints_EncodePng(HBITMAP bmp, int *len);             // malloc
BYTE *Prints_ClipImage(HWND owner, int *len);              // imagem da area de transferencia em PNG/JPG (malloc) ou NULL
void Prints_SetBoard(const WCHAR *key, const WCHAR *page, const WCHAR *comp, const WCHAR *name, const WCHAR *file, BOOL pending);   // poe ou atualiza a miniatura do quadro
#define PRINT_NEWBOARD (-2)                                // Prints_HitTest: botao "Novo quadro"
