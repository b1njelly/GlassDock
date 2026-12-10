# GlassDock

*English version: [README.md](README.md)*

Ein Dock im macOS-Stil für Windows 11 (und Windows 10 22H2). Es ersetzt die Windows-Taskleiste.
Geschrieben in C++20 mit Win32, Direct2D und DirectComposition, ohne Fremdbibliotheken.
Die EXE hat rund 800 KB und läuft ohne Installation und ohne Admin-Rechte.

<p align="left">
  <a href="https://ko-fi.com/b1njelly"><img alt="GlassDock auf Ko-fi unterstützen" src="https://img.shields.io/badge/GlassDock_unterst%C3%BCtzen-Ko--fi-FF5E5B?style=for-the-badge&logo=ko-fi&logoColor=white"></a>
  <a href="../../releases/latest"><img alt="Download" src="https://img.shields.io/github/v/release/b1njelly/GlassDock?style=for-the-badge&label=Download&color=5AA2FF"></a>
</p>

## ✨ Neu in 1.3.2

- **Neustart aus dem Dock:** Rechtsklick auf eine freie Stelle → **GlassDock neu starten**.

### Neu in 1.3.1

- **Admin-Abfragen gehen aus dem Dock:** Das Schild einer wartenden Windows-Admin-Abfrage (UAC) und Fenster von Programmen, die als Administrator laufen, öffnen sich jetzt per Klick.

### Neu in 1.3

- **Schnellsuche** für Apps und Dateien: **Alt+Leertaste**.
- **Neue Widgets:** Timer, Notizen zum Abhaken, Mikrofon stumm und Wach bleiben.
- **Monatskalender** per Klick auf die Uhr.
- **Ordner im Dock:** Downloads und Co. anheften und die neuesten Dateien sehen.
- **Theme-Editor** für eigene Farben und **drei Profile** (Arbeit, Gaming, Aufnahme).

[Alle Änderungen in den Release Notes →](../../releases/tag/v1.3.2)

![GlassDock](docs/dock.png)

**Hügel beim Überfahren**

![Hügel beim Überfahren](docs/hover.gif)

**Live-Fenstervorschau**

![Fenstervorschau](docs/preview.png)

**Schnellsuche (Alt+Leertaste)**

![Schnellsuche](docs/search.png)

**Monatskalender (Klick auf die Uhr)**

![Monatskalender](docs/calendar.png)

## Features

- **Glas-Optik:** Blur hinter dem Dock (Acrylic), abgerundet, folgt dem dunklen oder hellen Systemmodus.
- **Apps im Dock:** laufende und angeheftete Apps erscheinen sofort.
  - Fenster werden ereignisbasiert über den Shell-Hook verfolgt, ohne Polling.
  - Gruppiert wird nach Programm bzw. AppUserModelID (Store-Apps).
  - Ein Punkt markiert laufende Apps.
- **Klick:**
  - startet die App bzw. holt ihr Fenster nach vorne;
  - minimiert das Fenster, wenn es schon aktiv ist;
  - wechselt bei mehreren Fenstern reihum;
  - öffnet auch Admin-Fenster und die wartende UAC-Abfrage (das Schild), wie die Taskleiste.
- **Genie-Effekt (wie macOS):** Beim Minimieren und Wiederherstellen über das Dock wird das Fenster in das Icon gesaugt bzw. herausgezogen.
  - Das Fenster wird schon im Hintergrund aufgenommen, sobald die Maus aufs Dock kommt. So startet der Effekt ohne Verzögerung.
  - Die Windows-eigene Minimier-Animation zielt ebenfalls auf das Dock-Icon.
- **Animationen:**
  - Hügel beim Überfahren: Die Oberkante des Glases wölbt sich unter der Maus und folgt ihr federnd (Form nach Lucent). Alternativ die klassische Vergrößerung (`HoverHill=0`);
  - Hüpfen beim App-Start;
  - einzelnes Hüpfen bei „Aufmerksamkeit“ (blinkende Taskleisten-Schaltfläche);
  - Ein- und Ausblenden von Icons.
- **Rechtsklick-Menü im Dock-Look** (gleiches Glas, gleiche Tönung, runde Ecken, Tastatur bedienbar): Öffnen bzw. Neues Fenster, Im Dock behalten / Vom Dock lösen, Alle Fenster schließen, Beenden. Rechtsklick auf eine freie Stelle öffnet das GlassDock-Menü (Task-Manager ganz oben, **GlassDock neu starten** unten).
- **Fenster-Vorschau:** Ruht die Maus kurz auf dem Icon einer laufenden App, erscheinen darüber Live-Bilder aller ihrer Fenster mit Titel (DWM-Thumbnails, im Glas-Look des Docks).
  - Klick holt das Fenster nach vorne; minimierte Fenster kommen mit Genie-Effekt.
  - × oder mittlere Maustaste schließt ein Fenster.
  - Bei offener Vorschau wechselt sie beim Überfahren sofort zum nächsten Icon.
- **Badges und Fortschritt wie in der Taskleiste:** Overlay-Symbole (z. B. Ungelesen-Zähler von Discord/Outlook) erscheinen oben rechts am Icon, Fortschrittsbalken (Downloads, Kopieren) unten im Icon: grün, gelb für pausiert, rot für Fehler.
  - Dazu nimmt das Dock die `ITaskbarList3`-Meldungen der Apps an (Eigenschaft `TaskbandHWND` am `Shell_TrayWnd`).
  - Der Explorer bekommt sie beim Beenden zurück, auch nach einem Absturz (Wächter-Prozess).
- **Sprunglisten im Rechtsklick-Menü** wie in der Taskleiste: zuletzt geöffnete Dateien/Ordner, eigene Kategorien der App (z. B. „Meistbesucht“ bei Brave) und Aufgaben (z. B. „Neues Inkognito-Fenster“).
  - Gelesen wird nur beim Öffnen des Menüs; danach bleibt nichts im Speicher.
  - Dokumente öffnen sich mit genau dieser App.
- **Mausrad über einem Icon:** hoch holt die App nach vorne bzw. wechselt zum nächsten Fenster, runter minimiert sie.
- **Dateien aufs Dock ziehen:**
  - Datei auf ein App-Icon ziehen: Die App öffnet sie (z. B. Bild auf Paint). Der Hügel folgt dabei dem gezogenen Objekt.
  - Etwa eine Sekunde auf dem Icon halten: Die App kommt nach vorne, die Datei kann dann direkt in ihr Fenster gezogen werden.
  - Programm (`.exe`) oder Verknüpfung auf eine freie Stelle ziehen: Die App wird angeheftet.
  - Einen Ordner irgendwo außer auf ein App-Icon ziehen: Er wird angeheftet.
- **Umsortieren per Drag & Drop:** Icon ziehen, die Nachbarn weichen aus; die Reihenfolge der angehefteten Apps wird gespeichert.
- **Schnellsuche:** **Alt+Leertaste** (oder Strg+Leertaste, oder aus) findet Apps und Dateien aus Desktop, Dokumente, Downloads, Bilder, Musik und Videos. Enter öffnet, Strg+Enter zeigt eine Datei in ihrem Ordner. Der Index entsteht erst beim Öffnen der Suche.
- **Ordner im Dock:** Rechtsklick auf eine freie Stelle → **Ordner anheften ›** für Downloads, Desktop, Dokumente oder Bilder, oder einen beliebigen Ordner aufs Dock ziehen. Ein Klick zeigt die 10 neuesten Einträge.
- **Widget-Leiste:** Medien-Steuerung, WLAN, Lautstärke, Akku, Uhr und Datum. Der Pfeil daneben öffnet den Infobereich als Symbol-Raster über dem Dock; Links- und Rechtsklick wirken wie in der Taskleiste.
- **Kalender:** Ein Klick auf die Uhr zeigt den Monat mit Kalenderwochen. Pfeile oder Mausrad blättern, **Mitteilungen** öffnet die Windows-Mitteilungszentrale. Termine zeigt er nicht.
- **Timer:** Vorgaben von 1 bis 60 Minuten, pausieren oder eine Minute dazugeben; eine Meldung kommt, wenn die Zeit um ist. Ein laufender Timer übersteht keinen Neustart des Docks.
- **Notizen:** bis zu 10 kurze Notizen zum Abhaken, gespeichert in `%APPDATA%\GlassDock\notes.txt`.
- **Mikrofon stumm:** Ein Klick schaltet die Standard-Mikrofone stumm und wieder frei; Rot heißt stumm. Ausblenden des Widgets hebt die Stummschaltung nicht auf.
- **Wach bleiben:** Ein Klick verhindert Standby und Bildschirm-Aus, bis du wieder klickst oder beendest.
- **Profile:** Arbeit, Gaming und Aufnahme merken sich je Widgets, Theme und Auto-Hide. Umschalten im Dock-Menü.
- **Eigenes Theme:** Farbe, Deckkraft und Akzent im **Editor** der Einstellungen.
- **Themes:** Wie Windows, Mitternacht, Graphit, Rosé, Wald, Abendrot und Frost (Einstellungen → **Themes** oder `Theme=` in der `settings.ini`).
- **Claude-Widget:** zeigt, was [Claude Code](https://claude.com/claude-code) gerade macht: *arbeitet…* (drehendes Symbol), *wartet auf dich* (orange), *fertig ✓* (grün). Ein Klick holt das Claude-Fenster nach vorne. Braucht einmalig Hooks, siehe [Claude-Widget](#claude-widget).
- **Systemmonitor:** CPU- und RAM-Balken, ab 70 % orange und ab 90 % rot. Ein Klick öffnet den Task-Manager. Er misst alle 2 s, nur solange das Dock sichtbar ist.
- **Zwischenablage-Verlauf:** die letzten 10 kopierten Texte. Sie liegen nur im Arbeitsspeicher und werden nie auf die Festplatte geschrieben. Was Passwort-Manager als privat markieren, wird übersprungen. Ein Klick auf einen Eintrag fügt ihn im vorherigen Fenster ein.
- **Einstellungsfenster** im Glas-Look des Docks (Rechtsklick aufs Dock → **Einstellungen …**):
  - **Widgets:** ein Schalter für jedes Widget.
  - **Dock:** Regler für Symbolgröße, Vergrößerung und Genie-Effekt, Welle oder Vergrößern, automatisches Ausblenden, Start-Knopf.
  - **Editor:** Regler für Glasfarbe, Deckkraft und Akzent des eigenen Themes.
  - **Profile:** zwischen Profilen wechseln und den jetzigen Stand in eines speichern.
  - **Allgemein:** Sprache (Auto, Deutsch, Englisch), Tastenkürzel der Suche, mit Windows starten, Taskleiste ausblenden, Monitor, `settings.ini` öffnen oder neu laden, Beenden.
  - Jede Änderung wirkt sofort, schon beim Ziehen eines Reglers; gespeichert wird beim Loslassen.
- **Schnell per Rechtsklick:** **Widgets ›** im Dock-Menü schaltet Widgets ein und aus, ein Rechtsklick auf ein Widget blendet nur dieses aus.
- **Taskleiste ersetzen:**
  - Die Windows-Taskleiste wird ausgeblendet. Das Dock reserviert seinen Platz als AppBar, maximierte Fenster überdecken es also nicht.
  - Beim Beenden, bei einem Absturz und beim Abmelden wird die Taskleiste wiederhergestellt.
  - Ein kleiner Wächter-Prozess stellt sie auch dann wieder her, wenn GlassDock hart beendet wird.
- **Weitere Optionen:** Start-Knopf (öffnet das Startmenü), automatisches Ausblenden, Monitor-Auswahl, Autostart, Ausblenden bei Vollbild-Apps.

## Bauen

Voraussetzungen: Visual Studio 2022 (oder die Build Tools) mit „Desktopentwicklung mit C++“, Windows-SDK und CMake ≥ 3.25.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
```

```powershell
cmake --build build --config Release
```

Ergebnis: `build\Release\GlassDock.exe`. Sie ist statisch gelinkt (`/MT`) und braucht keine Redistributables.

Der Debug-Build (`--config Debug`) schreibt Log-Meldungen mit dem Präfix `[GlassDock]` über `OutputDebugStringW`. Sichtbar sind sie z. B. in DebugView oder im Debugger. Der Release-Build loggt nichts.

## Bedienung

- **Starten:** `GlassDock.exe` ausführen. Es läuft immer nur eine Instanz.
- **Einstellungen:** Rechtsklick aufs Dock → **Einstellungen …** oder `GlassDock.exe --settings` (geht auch als Verknüpfung).
- **Tray-Menü** (Icon im Infobereich des Docks):
  - Taskleiste ausblenden/wiederherstellen
  - Dock automatisch ausblenden
  - Start-Knopf anzeigen
  - Monitor
  - Mit Windows starten
  - Einstellungen bearbeiten / neu laden
  - Beenden
- **Notfall:** Ist die Taskleiste nach einem Problem weg, hilft:

  ```powershell
  .\GlassDock.exe --restore-taskbar
  ```

### Einstellungen

Die Datei liegt unter `%APPDATA%\GlassDock\settings.ini`.

| Schlüssel (`[Dock]`) | Standard | Bedeutung                                     |
|----------------------|----------|-----------------------------------------------|
| `IconSize`           | 36       | Icon-Größe in Pixeln (bei 100 % Skalierung)   |
| `HoverHill`          | 1        | 1 = Hügel in der Leiste unter der Maus, Icons bleiben gleich groß; 0 = Icons vergrößern |
| `MaxIconSize`        | 50       | Größe des Icons direkt unter der Maus (nur bei `HoverHill=0`) |
| `MagnifyRadius`      | 3        | Wie viele Nachbar-Icons mitwachsen (nur bei `HoverHill=0`) |
| `GenieMinimizeMs`    | 550      | Dauer des Genie-Effekts beim Minimieren (ms)  |
| `GenieRestoreMs`     | 600      | Dauer des Genie-Effekts beim Wiederherstellen |
| `HideTaskbar`        | 1        | Windows-Taskleiste ausblenden                 |
| `AutoHide`           | 0        | Dock automatisch ausblenden                   |
| `StartButton`        | 1        | Start-Knopf im Dock                           |
| `Language`           | auto     | `auto` wie Windows, `de` oder `en`            |
| `SearchHotkey`       | 1        | 0 = aus, 1 = Alt+Leertaste, 2 = Strg+Leertaste |

- **Widgets** stehen in `[Widgets]`: `Tray`, `Media`, `Claude`, `SystemMonitor`, `Clipboard`, `Timer`, `Notes`, `Microphone`, `KeepAwake`, `Status`, `Clock` (1 = sichtbar). Das Einstellungsfenster ändert diese Werte für dich.
- **Angeheftete Apps** stehen in `[Pinned]` und `[Pinned.N]`.
- **`[Taskbar]`** merkt sich den ursprünglichen Zustand der Taskleiste. Diesen Abschnitt nicht von Hand ändern.
- **Kommandozeile zum Vergleichen der Glas-Varianten:**
  - `--blur`: einfacher Blur;
  - `--system-backdrop`: DWM-System-Acrylic.

### Claude-Widget

Claude Code meldet seinen Zustand über [Hooks](https://docs.claude.com/en/docs/claude-code/hooks) an GlassDock.

1. Füge in `%USERPROFILE%\.claude\settings.json` den Abschnitt `"hooks"` aus der [englischen README](README.md#claude-widget) ein. Ersetze dort `C:/path/to/GlassDock.exe` durch den echten Pfad, mit normalen Schrägstrichen.
2. Starte Claude neu.

`--claude-hook` schreibt je Session nur eine winzige Statusdatei nach `%USERPROFILE%\.glassdock\claude\`, und das Dock beobachtet diesen Ordner ohne Polling. Der Ordner liegt bewusst nicht in AppData: Windows leitet AppData-Schreibzugriffe der Claude-Desktop-App (einer Store-App) in deren privaten Paketordner um, wo das Dock sie nie sähe.

#### Nutzungsanzeige

Das Widget zeigt auch, wie viel vom 5-Stunden- und Wochenlimit verbraucht ist. GlassDock fragt dafür im Hintergrund die Claude-Code-Kommandozeile (`claude -p /usage`): alle 5 Minuten und höchstens einmal pro Minute, während Claude arbeitet. Das ist ein lokaler Befehl, keine Modellanfrage, und er zählt auch den Verbrauch aus der Desktop-App. Nötig sind ein Claude-Abo und die angemeldete [Claude-Code-CLI](https://code.claude.com/docs/en/setup).

## Messwerte

Gemessen am 06.12.2026, Windows 11 Build 26300, Intel-Arc-Grafik, 2880×1800 bei 200 %, Release-Build.
Fünf laufende Apps, Widget-Leiste aktiv. RAM ist der „private Arbeitssatz“ aus dem Task-Manager (Details).

| Messung                                             | Ergebnis                                                      |
|-----------------------------------------------------|---------------------------------------------------------------|
| RAM im Leerlauf 1–2 min nach dem Start (v1.1, alle Widgets an) | **~37 MB**                                         |
| RAM im Leerlauf direkt nach dem Start (v1.0, ohne Widgets) | 27,8 MB                                                |
| RAM im Leerlauf nach Genie-Animationen              | **29,9–30,0 MB**                                              |
| RAM im Leerlauf nach Nutzung des Glas-Menüs         | **~31 MB** (einmalig, wächst bei weiterem Öffnen nicht)       |
| RAM im Leerlauf nach Nutzung der Fenster-Vorschau  | **~32 MB** (einmalig, Grafikspeicher des Treibers)            |
| RAM während der Maus auf dem Dock liegt             | bis ~32 MB (vorab aufgenommenes Fensterbild, danach wieder frei) |
| CPU im Leerlauf                                     | **≈ 0 %** (15 ms in 30 s, eine einzige Zeitscheibe)           |
| CPU während Vergrößerung (Maus ständig in Bewegung) | **≈ 19 % eines Kerns** (2,4 % von 8 Kernen), 60 fps           |
| CPU nach Ende jeder Animation                       | sofort wieder 0 % (blockierendes `GetMessage`)                |
| Genie-Effekt                                        | Start nach 25–40 ms, ~2 ms pro Frame, 60 fps                  |
| RAM kurz nach dem Start (v1.3, die meisten Widgets an) | **28–30 MB**                                               |
| EXE-Größe                                           | **~800 KB** (v1.3)                                            |
| Threads / Handles im Leerlauf                       | 8 / ~530                                                      |

Woher der RAM kommt (Leerlauf v1.0, ~28 MB; Werte der alten Version):
- etwa 6,5 MB Grafikspeicher des Treibers (Swapchains, Icon-Bitmaps);
- etwa 2,4 MB beschriebene Seiten der Intel-Treiber-DLLs (`igd10umt64xe`, `igc-default64`);
- der Rest sind Heaps von D3D, Direct2D, DirectWrite und der Shell (Icons, Tray, Medien-API).

Nach dem ersten Genie-Effekt behält der Grafiktreiber etwa 1 MB als Puffer-Pool. D2D-Cache und Treiber-Trim werden nach jeder Animation und beim Verlassen des Docks ausgeführt.

## Bekannte Einschränkungen

- **RAM-Ziel < 15 MB nicht erreicht.**
  - Allein D3D11, D2D und der Intel-Treiber belegen schon ~18 MB, bevor das Dock etwas zeichnet.
  - Direkt nach dem Start sind es rund 30 MB. Bei normaler Nutzung wächst der Wert: 42 MB nach 14 Minuten, einmal gemessen 55 MB. Das wird noch untersucht. Auf anderen GPUs (NVIDIA/AMD) können die Werte abweichen.
- **Genie-Effekt nur bei Klicks im Dock.**
  - Wird ein Fenster über seine eigene Titelleiste minimiert, läuft die Windows-Animation (sie fliegt aber ins richtige Dock-Icon).
  - Wurde ein Fenster nicht über das Dock minimiert, zeigt das Wiederherstellen eine einfache Zoom-Vorschau statt des Genie-Effekts.
  - Fenster, die sich nicht mit `PrintWindow` aufnehmen lassen (manche Spiele, geschützte Videos), erscheinen im Effekt schwarz oder leer.
- **Datei auf Paint ziehen** startet Paint derzeit neu, statt die Datei zu öffnen. Andere Apps funktionieren.
- Die Reihenfolge nicht angehefteter (nur laufender) Apps wird nicht gespeichert.
- **Fortschritt „unbestimmt“** wird als ruhiger, halbtransparenter Balken gezeigt, ohne Lauf-Animation. So bleibt die CPU im Leerlauf bei 0 %.
- **Dateien ziehen bei Auto-Hide:** Das versteckte Dock fährt beim Ziehen einer Datei an den Rand nicht heraus.
- **Sprunglisten** nutzen für die AppID den undokumentierten `ApplicationResolver` der Shell (wie die Taskleiste). Angeheftete Einträge der Sprungliste werden nicht gesondert angezeigt.
- Badges und Fortschritt gibt es nur, solange die Taskleiste ausgeblendet ist. Bleibt sie sichtbar, zeigt weiter sie diese Infos.
- **Taskleiste ausblenden nutzt undokumentiertes Verhalten:** Es basiert auf `Shell_TrayWnd` plus AppBar.
  - Windows-Updates können das ändern. Notfalls `--restore-taskbar` verwenden.
  - Explorer-Neustarts werden erkannt.
- **Blur** nutzt unter Windows 11 die undokumentierte `SetWindowCompositionAttribute`-Acrylic-Variante. Die offizielle DWM-Variante wird grau, weil das Dock nie das aktive Fenster ist.
- **Multi-Monitor:** Das Dock erscheint auf genau einem wählbaren Monitor. Zweitmonitore bekommen keine eigene Leiste, deren Windows-Taskleiste wird aber ausgeblendet.
- Getestet nur auf Windows 11 mit Intel-Grafik. Windows 10 ist vorgesehen, aber nicht getestet.

## Unterstützen

GlassDock ist kostenlos und Open Source, und das bleibt so: keine Werbung, kein Tracking, keine Bezahlschranke.
Wenn es deinen Desktop ein bisschen schöner macht, kannst du mir einen Kaffee spendieren. Das hilft mir, weiter Fehler zu beheben und neue Features zu bauen. ☕💙

<a href="https://ko-fi.com/b1njelly"><img height="42" alt="Spendier mir einen Kaffee auf Ko-fi" src="https://ko-fi.com/img/githubbutton_sm.svg"></a>

Gerade kein Geld übrig? Ein ⭐ auf GitHub hilft auch.
