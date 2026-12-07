# GlassDock

> **🚀 Morgen kommt ein großes Update!** Neues Claude-Status-Widget, CPU- & RAM-Anzeige, Zwischenablage-Verlauf und Anpassen per Rechtsklick. [Zur Ankündigung →](https://github.com/b1njelly/GlassDock/issues/1)

[![GlassDock – coming tomorrow](docs/teaser.png)](https://github.com/b1njelly/GlassDock/issues/1)

*English version: [README.md](README.md)*

Ein Dock im macOS-Stil für Windows 11 (und Windows 10 22H2). Es ersetzt die Windows-Taskleiste.
Geschrieben in C++20 mit Win32, Direct2D und DirectComposition, ohne Fremdbibliotheken.
Die EXE hat rund 570 KB und läuft ohne Installation und ohne Admin-Rechte.

<p align="left">
  <a href="https://ko-fi.com/b1njelly"><img alt="GlassDock auf Ko-fi unterstützen" src="https://img.shields.io/badge/GlassDock_unterst%C3%BCtzen-Ko--fi-FF5E5B?style=for-the-badge&logo=ko-fi&logoColor=white"></a>
  <a href="../../releases/latest"><img alt="Download" src="https://img.shields.io/github/v/release/b1njelly/GlassDock?style=for-the-badge&label=Download&color=5AA2FF"></a>
</p>

## Features

- **Glas-Optik:** Blur hinter dem Dock (Acrylic), abgerundet, folgt dem dunklen oder hellen Systemmodus.
- **Apps im Dock:** laufende und angeheftete Apps erscheinen sofort.
  - Fenster werden ereignisbasiert über den Shell-Hook verfolgt, ohne Polling.
  - Gruppiert wird nach Programm bzw. AppUserModelID (Store-Apps).
  - Ein Punkt markiert laufende Apps.
- **Klick:**
  - startet die App bzw. holt ihr Fenster nach vorne;
  - minimiert das Fenster, wenn es schon aktiv ist;
  - wechselt bei mehreren Fenstern reihum.
- **Genie-Effekt (wie macOS):** Beim Minimieren und Wiederherstellen über das Dock wird das Fenster in das Icon gesaugt bzw. herausgezogen.
  - Das Fenster wird schon im Hintergrund aufgenommen, sobald die Maus aufs Dock kommt. So startet der Effekt ohne Verzögerung.
  - Die Windows-eigene Minimier-Animation zielt ebenfalls auf das Dock-Icon.
- **Animationen:**
  - Hügel beim Überfahren: Die Oberkante des Glases wölbt sich unter der Maus und folgt ihr federnd (Form nach Lucent). Alternativ die klassische Vergrößerung (`HoverHill=0`);
  - Hüpfen beim App-Start;
  - einzelnes Hüpfen bei „Aufmerksamkeit“ (blinkende Taskleisten-Schaltfläche);
  - Ein- und Ausblenden von Icons.
- **Rechtsklick-Menü im Dock-Look** (gleiches Glas, gleiche Tönung, runde Ecken, Tastatur bedienbar): Öffnen bzw. Neues Fenster, Im Dock behalten / Vom Dock lösen, Alle Fenster schließen, Beenden. Rechtsklick auf eine freie Stelle öffnet das GlassDock-Menü (mit Task-Manager ganz oben).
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
- **Umsortieren per Drag & Drop:** Icon ziehen, die Nachbarn weichen aus; die Reihenfolge der angehefteten Apps wird gespeichert.
- **Widget-Leiste:** Infobereich (Tray-Icons), Medien-Steuerung, WLAN, Lautstärke, Akku, Uhr und Datum.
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

- **Angeheftete Apps** stehen in `[Pinned]` und `[Pinned.N]`.
- **`[Taskbar]`** merkt sich den ursprünglichen Zustand der Taskleiste. Diesen Abschnitt nicht von Hand ändern.
- **Kommandozeile zum Vergleichen der Glas-Varianten:**
  - `--blur`: einfacher Blur;
  - `--system-backdrop`: DWM-System-Acrylic.

## Messwerte

Gemessen am 06.12.2026, Windows 11 Build 26300, Intel-Arc-Grafik, 2880×1800 bei 200 %, Release-Build.
Fünf laufende Apps, Widget-Leiste aktiv. RAM ist der „private Arbeitssatz“ aus dem Task-Manager (Details).

| Messung                                             | Ergebnis                                                      |
|-----------------------------------------------------|---------------------------------------------------------------|
| RAM im Leerlauf direkt nach dem Start               | **27,8 MB**                                                   |
| RAM im Leerlauf nach Genie-Animationen              | **29,9–30,0 MB**                                              |
| RAM im Leerlauf nach Nutzung des Glas-Menüs         | **~31 MB** (einmalig, wächst bei weiterem Öffnen nicht)       |
| RAM im Leerlauf nach Nutzung der Fenster-Vorschau  | **~32 MB** (einmalig, Grafikspeicher des Treibers)            |
| RAM während der Maus auf dem Dock liegt             | bis ~32 MB (vorab aufgenommenes Fensterbild, danach wieder frei) |
| CPU im Leerlauf                                     | **≈ 0 %** (15 ms in 30 s, eine einzige Zeitscheibe)           |
| CPU während Vergrößerung (Maus ständig in Bewegung) | **≈ 19 % eines Kerns** (2,4 % von 8 Kernen), 60 fps           |
| CPU nach Ende jeder Animation                       | sofort wieder 0 % (blockierendes `GetMessage`)                |
| Genie-Effekt                                        | Start nach 25–40 ms, ~2 ms pro Frame, 60 fps                  |
| EXE-Größe                                           | **~570 KB**                                                   |
| Threads / Handles im Leerlauf                       | 8 / ~530                                                      |

Woher der RAM kommt (Leerlauf, ~28 MB):
- etwa 6,5 MB Grafikspeicher des Treibers (Swapchains, Icon-Bitmaps);
- etwa 2,4 MB beschriebene Seiten der Intel-Treiber-DLLs (`igd10umt64xe`, `igc-default64`);
- der Rest sind Heaps von D3D, Direct2D, DirectWrite und der Shell (Icons, Tray, Medien-API).

Nach dem ersten Genie-Effekt behält der Grafiktreiber etwa 1 MB als Puffer-Pool. D2D-Cache und Treiber-Trim werden nach jeder Animation und beim Verlassen des Docks ausgeführt.

## Bekannte Einschränkungen

- **RAM-Ziel < 15 MB nicht erreicht.**
  - Allein D3D11, D2D und der Intel-Treiber belegen schon ~18 MB, bevor das Dock etwas zeichnet.
  - Die harte Grenze von 30 MB wird gerade so eingehalten. Auf anderen GPUs (NVIDIA/AMD) können die Werte abweichen.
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
