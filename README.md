# PainelLeve

Painel de controle leve na bandeja do Windows 11, em C puro + Win32, sem dependências.
Substitui o TranslucentTB e o EarTrumpet num único app de ~120 KB e ~13 MB de RAM, e ainda mostra a bateria do mouse sem fio na barra de tarefas.

## Instalar (um comando)

Abra o **PowerShell** (Win + X → Terminal) e cole:

```powershell
irm https://raw.githubusercontent.com/vacilo2/PainelLeve/main/instalar.ps1 | iex
```

Isso baixa a versão mais recente, instala em `%LOCALAPPDATA%\Programs\PainelLeve`, configura para
iniciar com o Windows (atalho na pasta Inicializar) e abre o app. Para **atualizar**, rode o mesmo
comando de novo.

Requisito: Windows 11. (No Windows 10 o app abre, mas a barra não fica transparente.)

### Instalar à mão

1. Baixe o `PainelLeve-vX.Y.Z.zip` na página de [Releases](https://github.com/vacilo2/PainelLeve/releases/latest).
2. Extraia numa pasta qualquer (ex.: `C:\PainelLeve`).
3. Abra `PainelLeve.exe`. No menu (clique direito no ícone da bandeja) marque **Iniciar com o Windows**.

### Desinstalar

Clique direito no ícone → desmarque **Iniciar com o Windows** → **Sair**, e apague a pasta
`%LOCALAPPDATA%\Programs\PainelLeve`. Não há nada no registro.

## Como usar

| Ação | Resultado |
|---|---|
| Clique **esquerdo** no ícone | abre/fecha o mixer de volume |
| Clique **direito** no ícone | menu: barra transparente, medidor de velocidade, bateria do mouse, iniciar com o Windows, sair |
| Bateria do mouse na barra | passe o cursor para ver o nome; clique para ler de novo; clique direito abre o menu |
| No mixer: arrastar / roda do mouse | muda o volume (toca o som de amostra ao soltar) |
| No mixer: clicar no ícone do app | silencia / desfaz |
| No mixer: seta no cabeçalho | mostra ou esconde os outros dispositivos de saída |
| Barrinha de velocidade | arraste para onde quiser; clique direito nela abre o menu |

## Recursos

- **Barra de tarefas transparente** — só transparência. Política de acento do DWM + a DLL `PainelLeveTap`,
  carregada no Explorer via `InitializeXamlDiagnosticsEx`, que oculta o fundo XAML que o Windows 11 pinta
  por cima (mesma técnica do TranslucentTB).
- **Medidor de velocidade da internet** — download/upload da interface que leva à internet.
- **Bateria do mouse na barra de tarefas** — mouses Logitech em receptor Lightspeed / Unifying / Bolt, via protocolo
  HID++ (o mesmo do G HUB; o percentual bate com o dele). Lido a cada 15 s numa thread própria; fica vermelho
  abaixo de 15%, mostra um raio verde carregando e fica esmaecido com o mouse em repouso. Baseado em
  [windows-taskbar-battery](https://github.com/renanleonel/windows-taskbar-battery) (MIT).
- **Mixer de volume** estilo EarTrumpet — por dispositivo e por aplicativo, medidor de nível em tempo real,
  ícone por tipo de dispositivo, nomes amigáveis, animação de abertura.
- Instância única; reaplica tudo se o Explorer reiniciar.

## Checklist, notas e prints (Notion)

Painel opcional ligado a uma página sua do Notion. No `config.ini`, seção `[notion]`, preencha `token=` (o token da sua
integração, cifrado com DPAPI na primeira execução) e `pagina=` (id da página-mãe).

- **Checklist** do dia, lido da subpágina "Checklist DD/MM".
- **Notas** com formatação, salvas sozinhas; funcionam sem internet e sincronizam depois.
- **Prints** — galeria com legenda, e **Quadro** para montar vários prints lado a lado, com caneta, marca-texto e borracha.
- Tema claro e noturno em pixel art.

`build_leve.cmd` gera o **Checklist Leve** (`ChecklistLeve.exe`): só essa parte, para Windows 10 e 11, sem mexer no Explorer.

## Compilar a partir do código

Só precisa do [Zig](https://ziglang.org):

```powershell
winget install zig.zig
git clone https://github.com/vacilo2/PainelLeve.git
cd PainelLeve
.\build.cmd
```

Gera `PainelLeve.exe` e `PainelLeveTap.dll`. Para testar uma DLL nova sem reiniciar o Explorer (que trava
a DLL carregada), compile com outro nome e aponte no `config.ini`:

```
build.cmd PainelLeveTap.dev2.dll
```
```ini
[geral]
tap_dll=PainelLeveTap.dev2.dll
```

## Arquivos

| Arquivo | O que é |
|---|---|
| `main.c` | bandeja, menu, transparência, medidor de velocidade, injeção da DLL |
| `mixer.c` / `mixer.h` | mixer de volume (Core Audio) |
| `battery.c` / `battery.h` | bateria do mouse Logitech (HID++) |
| `PainelLeve.rc` / `PainelLeve.manifest` | manifesto (compatibilidade Windows 8+, exigida pela janela na barra) |
| `tap.cpp` / `tap.def` | DLL carregada no Explorer (XAML diagnostics) |
| `build.cmd` | compilação com `zig cc` / `zig c++` |
| `instalar.ps1` | instalador/atualizador de um comando |

## Notas técnicas

- O endpoint do `InitializeXamlDiagnosticsEx` tem de ser `VisualDiagConnection1`.
- `IVisualTreeService2::GetPropertyIndex` devolve `E_INVALIDARG`; o índice vem de `GetPropertyValuesChain`.
- `IAudioMeterInformation` não vem nos cabeçalhos do mingw; está declarada em `mixer.c`.
- `SetMasterVolume` custa até ~20 ms por sessão; o mixer envia numa thread auxiliar para a interface não travar.
- O Explorer carrega a DLL de `%LOCALAPPDATA%\Programs\PainelLeve`, `Documents` ou `%USERPROFILE%`, mas **não** de
  `%LOCALAPPDATA%\PainelLeve` nem de `%APPDATA%\PainelLeve` (a injeção devolve S_OK e nada acontece).
- O indicador de bateria é uma janela filha *layered* da `Shell_TrayWnd`; isso só funciona com o manifesto de
  compatibilidade Windows 8+ embutido no exe.
- Tarefa agendada de logon exige administrador; por isso "Iniciar com o Windows" usa a pasta Inicializar.
