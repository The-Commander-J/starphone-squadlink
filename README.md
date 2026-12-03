# StarPhone Squad Link

Dein Trupp als App für die Starfield-Mod [StarPhone Pro Max](https://www.nexusmods.com/starfield/mods/18959), gedacht
für die Zusammenarbeit mit [The Gang's All Here](https://www.nexusmods.com/starfield/mods/7469) (TGAH).

- Alle aktiven Follower, getrennt nach **Constellation** und **Crew**, mit Zustand statt Zahlen:
  **NOMINAL** (grün, über 60 % Lebenspunkte), **CAUTION** (gelb, 30–60 %), **CRITICAL** (rot, unter 30 %),
  **DOWN** (kampfunfähig)
- Kampfstatus für jeden Follower und für dich (**IM KAMPF** oben rechts)
- Darunter alle **verfügbaren** Mitglieder, die du schon getroffen oder angeheuert hast, mit Ort; für eine Mission
  festgelegte Begleiter erscheinen als **GESPERRT**
- **Truppbefehle** für alle: Folgen, Position halten, Sammeln
- **Einzelbefehle** direkt aus der Liste (Enter): Position halten / Folgen, Zu mir holen, Inventar, Als Hauptbegleiter
  (über TGAH); für Verfügbare: Zu mir holen, Als Hauptbegleiter
- Weitere Befehle (Entlassen, Anheuern, Affinität, Folgen reparieren) lassen sich in der INI ergänzen; TGAH bietet
  dafür keine Funktionen an, die andere Mods aufrufen können
- Avatarbild pro Mitglied (optional), Nachricht und Zeile auf dem Startbildschirm, wenn jemand kampfunfähig ist
- Deutsch / English

Die App ist ein eigenes SFSE-Plugin (`StarPhoneSquadLink.dll`) und nutzt die App-Schnittstelle des Handys
([`include/StarPhoneAPI.h`](include/StarPhoneAPI.h), aus dem [Repo der Mod](https://github.com/Stevenzsc/starfield-phone)).

## Voraussetzungen

- Starfield mit [SFSE](https://www.nexusmods.com/starfield/mods/106)
- StarPhone Pro Max (mit ihren eigenen Voraussetzungen)
- Für mehrere Follower und *Als Hauptbegleiter*: The Gang's All Here

## Installation

Lade unter [Releases](https://github.com/The-Commander-J/starphone-squadlink/releases/latest) die Datei
`StarPhoneSquadLink-….zip` herunter und entpacke sie in den Starfield-Ordner (dort, wo `Starfield.exe` liegt), oder
installiere die ZIP mit MO2 / Vortex als Mod.

## Bedienung

| Wo | Tasten |
|---|---|
| Liste | ←→ wechselt zwischen Constellation und Crew, ↑↓ wählt, **Enter öffnet die Befehle** für das Mitglied |
| Truppbefehle | ↑ über dem ersten Mitglied, ←→ wählt, Enter führt aus (*Alle entlassen* fragt vorher), ↓ zurück zur Liste |
| Befehlsmenü | ↑↓ wählt, Enter führt aus, Rücktaste schließt. Der erste Eintrag schaltet zwischen *Position halten* und *Folgen* um |

Die Liste aktualisiert sich jede Sekunde, solange die App offen ist. Bei weggestecktem Handy prüft sie alle drei
Sekunden, ob jemand kampfunfähig ist (Nachricht und Zeile auf dem Startbildschirm, beides abschaltbar).

**Einstellungen** (unter *Einstellungen > App-Einstellungen* des Handys): Sprache, Zeile auf dem Startbildschirm,
Nachricht bei kampfunfähig.

## Befehle und The Gang's All Here: `StarPhoneSquadLink.ini`

Beim ersten Start legt die App `Data\SFSE\Plugins\StarPhoneSquadLink.ini` an. Jeder Befehl ist dort eine
Konsolenzeile: `{id}` steht für die Referenz-ID des Mitglieds, `{name}` für den Namen, `{first}` für den Vornamen
(„Sam“ bei „Sam Coe“). Ohne Eintrag fehlt der Befehl in der App. Voreingestellt:

```ini
[commands]
; Zu mir holen / Sammeln
rally = {id}.moveto player
inventory = {id}.openactorcontainer 1
; das Folgen-System des Spiels (Quest SQ_Followers), das auch TGAH nutzt
follow = cqf SQ_Followers "SQ_FollowersScript.CommandFollow" {id}
hold = cqf SQ_Followers "SQ_FollowersScript.CommandWait" {id}
follow_all = cqf SQ_Followers "SQ_FollowersScript.AllFollowersFollow"
hold_all = cqf SQ_Followers "SQ_FollowersScript.AllFollowersWait"
; Hauptbegleiter über TGAH (SetMCAndreja / SetMCBarrett / SetMCSam / SetMCSarah)
main = cgf "Aurie:TGAH:Util.SetMC{first}"
```

`..._all` ist der Befehl für den ganzen Trupp; leer = der Einzelbefehl für jedes Mitglied. Mehrere Zeilen für einen
Befehl mit ` | ` trennen, Kommentare in eigene Zeilen (mit `;` am Anfang). Unter `[constellation] names` steht, wer
als Constellation gilt. Die Datei bleibt bei Updates erhalten; nur eine Datei aus 0.1.0 (ohne `[general] version`)
wird durch die neuen Vorgaben ersetzt und als `.bak` aufgehoben.

## Avatare

Ein Bild pro Mitglied als PNG oder JPG im Hochformat 4:5 (z. B. 320 × 400) nach
`Data\SFSE\Plugins\StarPhoneSquadLink\avatars\`. Dateiname = Name des Mitglieds: `sarah.png`, `sarah_morgan.png`,
`sarah-morgan.png` oder `sarahmorgan.png` (auch `.jpg`). Ohne Bild zeigt die App die Initialen.

## Wie die App den Trupp erkennt

- **Im Trupp:** alle, die das Spiel gerade als Begleiter führt (Teammate), plus alle, denen Squad Link *Position
  halten* gesagt hat. *Folgt* / *Hält Position* kommt aus dem Folgen-Zustand des Spiels (`FollowerState`).
- **Verfügbar:** die Crew deines Heimatschiffs und alle, die schon einmal im Trupp waren (pro Charakter gemerkt).
  Nie getroffene oder nie angeheuerte Crew erscheint nicht.
- **Zustand:** Lebenspunkte aktuell / maximal; *DOWN* bei Bleedout.
- **Gesperrt:** der Wert `COM_PQ_LockedIn` des Begleiters (änderbar in der INI unter `[status]`).

## Bauen (Windows)

Benötigt: Visual Studio 2022 (C++-Workload) und [xmake](https://xmake.io) 3.0 oder neuer.

```
git clone --recursive https://github.com/The-Commander-J/starphone-squadlink
cd starphone-squadlink
xmake config -y --mode=releasedbg --toolchain=msvc
xmake build StarPhoneSquadLink
```

Tests (ohne Spiel; schreiben Bilder aller Ansichten in den Ordner):

```
xmake build SquadTest
xmake run SquadTest %TEMP%\squad-scratch
```
