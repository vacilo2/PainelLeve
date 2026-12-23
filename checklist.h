// Checklist diario: itens fixos que voltam desmarcados a cada novo dia. Parte do PainelLeve.
#pragma once
#include <windows.h>

void Checklist_Init(HINSTANCE hinst, HFONT font, int dpi, const WCHAR *file);   // file: caminho do checklist.txt
void Checklist_Toggle(void);                                                     // abre perto do cursor ou fecha
void Checklist_Close(void);
void Checklist_Shutdown(void);                                                   // ao sair: fecha e termina de salvar as notas
