// Tema 8-bit do painel, igual ao widget do iPhone: amarelo e marrom, letras e desenhos de pixel.
#pragma once
#include <windows.h>

typedef struct { COLORREF bg, card, hover, track, text, dim, warn, item; } PixTheme;
extern PixTheme g_theme;                                     // dia (amarelo) ou noite (marrom escuro)
#define C_BG    g_theme.bg
#define C_CARD  g_theme.card                                 // cartoes e caixas de texto
#define C_HOVER g_theme.hover
#define C_TRACK g_theme.track                                // blocos do progresso ainda por fazer
#define C_TEXT  g_theme.text                                 // tinta
#define C_DIM   g_theme.dim
#define C_WARN  g_theme.warn
#define C_ITEM  g_theme.item                                 // nomes dos itens e texto das notas

void Pix_SetNight(BOOL night);
int  Pix_Px(int dpi);                                        // lado de um pixel das letras
int  Pix_Width(const WCHAR *t, int px);                      // -1 se faltar alguma letra
void Pix_Text(HDC dc, COLORREF c, const WCHAR *t, int x, int y, int px);
void Pix_Draw(HDC dc, COLORREF c, const char *const *rows, int n, int x, int y, int px);   // "#" = pixel aceso
void Pix_Box(HDC dc, int l, int t, int r, int b, COLORREF c, int px);    // retangulo com cantos em degrau
void Pix_Frame(HDC dc, int l, int t, int r, int b, COLORREF c, int px);  // so o contorno
void Pix_Cat(HDC dc, int x, int bottom, int px, BOOL asleep);            // 13 x 7 pixels, apoiado em "bottom"
