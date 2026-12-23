// Checklist Leve - so o checklist diario do PainelLeve, num icone de bandeja. Windows 10 e 11.
// Sem transparencia, mixer ou bateria: nada e injetado no Explorer.
// Clique no icone: abre/fecha o checklist. Botao direito: menu. Na 1a execucao cria o atalho na pasta Inicializar.
// config.ini ao lado do exe, secao [notion]: token=ntn_... (cifrado na 1a execucao; ver notion.h).

#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <objbase.h>
#include <commctrl.h>
#include <stdio.h>
#include <wchar.h>
#include "checklist.h"
#include "notion.h"

#define APP_TITLE L"Checklist Leve"
#define WM_TRAY   (WM_APP + 1)
enum { ID_OPEN = 100, ID_STARTUP, ID_CONFIG, ID_EXIT };

static HINSTANCE g_hinst;
static HWND g_main;
static HICON g_icon;
static UINT g_taskbarCreated;
static WCHAR g_exe[MAX_PATH], g_ini[MAX_PATH];

// ---------------------------------------------------------------- icone: o gatinho de pixel (painel.ico)
static HICON MakeIcon(int size) { return LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, 0); }

// ---------------------------------------------------------------- iniciar com o Windows (atalho na pasta Inicializar)
static void StartupPath(WCHAR *out) {
    out[0] = 0;
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_STARTUP, NULL, 0, out))) wcscat(out, L"\\Checklist Leve.lnk");
}
static BOOL StartupOn(void) { WCHAR p[MAX_PATH]; StartupPath(p); return p[0] && GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }
static void SetStartup(BOOL on) {
    WCHAR p[MAX_PATH]; StartupPath(p); if (!p[0]) return;
    if (!on) { DeleteFileW(p); return; }
    IShellLinkW *sl; IPersistFile *pf;
    if (FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&sl))) return;
    WCHAR dir[MAX_PATH]; wcscpy(dir, g_exe); *wcsrchr(dir, L'\\') = 0;
    IShellLinkW_SetPath(sl, g_exe); IShellLinkW_SetWorkingDirectory(sl, dir); IShellLinkW_SetDescription(sl, APP_TITLE);
    if (SUCCEEDED(IShellLinkW_QueryInterface(sl, &IID_IPersistFile, (void **)&pf))) { IPersistFile_Save(pf, p, TRUE); IPersistFile_Release(pf); }
    IShellLinkW_Release(sl);
}

// ---------------------------------------------------------------- bandeja
static void TrayAdd(void) {
    NOTIFYICONDATAW n = { sizeof n }; n.hWnd = g_main; n.uID = 1; n.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    n.uCallbackMessage = WM_TRAY; n.hIcon = g_icon; wcscpy(n.szTip, L"Checklist de hoje");
    Shell_NotifyIconW(NIM_ADD, &n);
}
static void TrayRemove(void) { NOTIFYICONDATAW n = { sizeof n }; n.hWnd = g_main; n.uID = 1; Shell_NotifyIconW(NIM_DELETE, &n); }

static void Menu(void) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, ID_OPEN, L"Abrir checklist");
    AppendMenuW(m, MF_STRING | (StartupOn() ? MF_CHECKED : 0), ID_STARTUP, L"Iniciar com o Windows");
    AppendMenuW(m, MF_STRING, ID_CONFIG, L"Abrir config.ini (token do Notion)");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, ID_EXIT, L"Sair");
    POINT pt; GetCursorPos(&pt); SetForegroundWindow(g_main);
    int id = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_main, NULL);
    DestroyMenu(m);
    switch (id) {
    case ID_OPEN: Notion_Init(g_ini); Checklist_Toggle(); break;
    case ID_STARTUP: SetStartup(!StartupOn()); WritePrivateProfileStringW(L"geral", L"inicio_auto", StartupOn() ? L"1" : L"0", g_ini); break;
    case ID_CONFIG: {                                       // deixa a linha "token=" pronta para colar
        WCHAR prot[8], tok[8];
        GetPrivateProfileStringW(L"notion", L"token_protegido", L"", prot, 8, g_ini);
        GetPrivateProfileStringW(L"notion", L"token", L"", tok, 8, g_ini);
        if (!prot[0] && !tok[0]) WritePrivateProfileStringW(L"notion", L"token", L"", g_ini);
        ShellExecuteW(NULL, L"open", L"notepad.exe", g_ini, NULL, SW_SHOWNORMAL); break;
    }
    case ID_EXIT: DestroyWindow(g_main); break;
    }
}

static LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == g_taskbarCreated && m) { TrayAdd(); return 0; }
    switch (m) {
    case WM_TRAY:
        if (LOWORD(l) == WM_LBUTTONUP) { Notion_Init(g_ini); Checklist_Toggle(); }   // le o token de novo: colar e ja usar
        else if (LOWORD(l) == WM_RBUTTONUP) Menu();
        return 0;
    case WM_DESTROY: Checklist_Shutdown(); TrayRemove(); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE prev, LPWSTR cmd, int show) {
    (void)prev; (void)cmd; (void)show;
    HANDLE one = CreateMutexW(NULL, TRUE, L"ChecklistLeve.unico");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;      // ja esta rodando
    g_hinst = hi;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    BOOL (WINAPI *setCtx)(HANDLE) = (void *)GetProcAddress(u32, "SetProcessDpiAwarenessContext");
    if (setCtx) setCtx((HANDLE)-4);
    UINT (WINAPI *getDpi)(void) = (void *)GetProcAddress(u32, "GetDpiForSystem");
    int dpi = getDpi ? (int)getDpi() : 96;

    GetModuleFileNameW(NULL, g_exe, MAX_PATH);
    wcscpy(g_ini, g_exe); wcscpy(wcsrchr(g_ini, L'\\') + 1, L"config.ini");
    WCHAR list[MAX_PATH]; wcscpy(list, g_ini); wcscpy(wcsrchr(list, L'\\') + 1, L"checklist.txt");

    // 1a execucao (ou exe movido): liga o inicio automatico, a menos que tenha sido desligado no menu
    if (GetPrivateProfileIntW(L"geral", L"inicio_auto", 1, g_ini)) SetStartup(TRUE);

    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_WIN95_CLASSES }; InitCommonControlsEx(&icc);
    HFONT font = CreateFontW(-MulDiv(12, dpi, 96), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    Checklist_Init(hi, font, dpi, list);
    Notion_Init(g_ini);
    g_icon = MakeIcon(GetSystemMetrics(SM_CXSMICON));
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSW wc = {0}; wc.lpfnWndProc = MainProc; wc.hInstance = hi; wc.lpszClassName = L"ChecklistLeveMain"; RegisterClassW(&wc);
    g_main = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, APP_TITLE, WS_POPUP, 0, 0, 0, 0, NULL, NULL, hi, NULL);
    for (int i = 0; i < 120 && !FindWindowW(L"Shell_TrayWnd", NULL); i++) Sleep(500);   // no logon a barra pode demorar
    TrayAdd();

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    CoUninitialize(); ReleaseMutex(one);
    return 0;
}
