# StarPhone Squad Link

Dein Trupp als App für die Starfield-Mod [StarPhone Pro Max](https://www.nexusmods.com/starfield/mods/18959), gedacht
für die Zusammenarbeit mit [The Gang's All Here](https://www.nexusmods.com/starfield/mods/7469) (TGAH).

- Drei Seiten (← / →): **Aktiv** (alle, die gerade dabei sind, nach Trupp gegliedert), **Trupps** und
  **Verfügbar** (Constellation und Crew), mit Zustand statt Zahlen:
  **NOMINAL** (grün, über 60 % Lebenspunkte), **CAUTION** (gelb, 30–60 %), **CRITICAL** (rot, unter 30 %),
  **DOWN** (kampfunfähig)
- **Trupps** (bis zu 6, pro Charakter gespeichert): Mitglieder im Menü eines Begleiters mit *Trupp ‹ ›* zuordnen
  (oder *+ Neuer Trupp*), Namen über die Handytastatur. Aktive Trupps bekommen eigene Befehle (Folgen, Position halten,
  Herbeirufen, Deaktivieren); gespeicherte lassen sich mit *Aktivieren* auf einmal anheuern und herbeirufen
- Topografischer, grünlicher Hintergrund; Herzmonitor (EKG) mit Puls neben dem Avatar, Lebensleiste darunter (Roboter wie Vasco: Oszilloskop des Energiekerns, INI `[status] robots`): ruhig und grün in Bereitschaft, schneller und höher im Kampf, gelb verwundet, rot kritisch, Nulllinie bei kampfunfähig
- Kampfstatus für jeden Follower und für dich (oben rechts grün **STAND-BY** oder rot **IM KAMPF** mit Warndreieck)
- **Quest-Begleiter** (wer folgt, ohne Companion oder Crew zu sein) stehen unter eigener Überschrift: nur Herbeirufen und
  Inventar, kein Entlassen, kein Trupp, und Truppbefehle wie *Alle entlassen* lassen sie aus (wie TGAH ab dem
  Dezember-Update); nach der Quest erscheinen sie nicht unter Verfügbar
- Unter **Verfügbar** alle Mitglieder, die du schon angeheuert oder rekrutiert hast, mit Ort, auch auf
  Außenposten oder anderen Schiffen; für eine Mission
  festgelegte Begleiter erscheinen als **GESPERRT**
- **Truppbefehle** für alle: Folgen, Position halten, Sammeln, Alle entlassen
- **Einzelbefehle** direkt aus der Liste (Enter), mit Linien-Icons: Position halten / Folgen, Herbeirufen, Inventar, Trupp,
  Als Hauptbegleiter, Entlassen (ohne Rückfrage); für Verfügbare: Aktivieren, Herbeirufen, Trupp, Als Hauptbegleiter
- Entlassen, Anheuern, Position halten und Folgen reparieren rufen dieselben Funktionen auf wie das TGAH-Terminal;
  ohne TGAH fällt die App auf das Folgen-System des Spiels zurück (Entlassen / Anheuern gibt es dann nicht)
- Avatarbild pro Mitglied (optional), Push-Benachrichtigung und Warnzeile auf dem Startbildschirm, wenn jemand kritisch oder kampfunfähig ist
- English / Deutsch (Englisch voreingestellt, umschaltbar in den Einstellungen)

Die App ist ein eigenes SFSE-Plugin (`StarPhoneSquadLink.dll`) und nutzt die App-Schnittstelle des Handys
([`include/StarPhoneAPI.h`](include/StarPhoneAPI.h), aus dem [Repo der Mod](https://github.com/Stevenzsc/starfield-phone)).

## Voraussetzungen

- Starfield mit [SFSE](https://www.nexusmods.com/starfield/mods/106)
- StarPhone Pro Max (mit ihren eigenen Voraussetzungen)
- Für mehrere Follower, Entlassen, Anheuern und *Als Hauptbegleiter*: The Gang's All Here

## Installation

Lade unter [Releases](https://github.com/The-Commander-J/starphone-squadlink/releases/latest) die Datei
`StarPhoneSquadLink-….zip` herunter und entpacke sie in den Starfield-Ordner (dort, wo `Starfield.exe` liegt), oder
installiere die ZIP mit MO2 / Vortex als Mod.

## Bedienung

| Wo | Tasten |
|---|---|
| Liste | ←→ wechselt zwischen Constellation und Crew, ↑↓ wählt, **Enter öffnet die Befehle** für das Mitglied |
| Truppbefehle | ↑ über dem ersten Mitglied, ←→ wählt, Enter führt aus (*Alle entlassen* fragt vorher), ↓ zurück zur Liste |
| Befehlsmenü | ↑↓ wählt, Enter führt aus, Rücktaste schließt. *Position halten* und *Folgen* stehen beide oben, der gerade passende zuerst |

Die Liste aktualisiert sich jede Sekunde, solange die App offen ist. Bei weggestecktem Handy prüft sie alle drei
Sekunden, ob jemand kampfunfähig ist (Push-Benachrichtigung und Warnzeile auf dem Startbildschirm, beides abschaltbar).

**Einstellungen** (Zahnrad rechts neben den Truppbefehlen, oder *Einstellungen > App-Einstellungen* des Handys): Sprache, Warnzeile auf dem Startbildschirm
(zeigt z. B. „Sam Coe kritisch“, wenn jemand im Trupp kritisch oder kampfunfähig ist), Push-Benachrichtigung bei Kampfunfähigkeit, *Texteingabe (Trupp-Namen)*: Automatisch (Controller angeschlossen = Handy-Tastatur, sonst PC-Tastatur),
Controller oder Tastatur (die Spielsteuerung ist beim Tippen gesperrt, Enter speichert, Esc oder B bricht ab) und
*Folgen reparieren (ganzer Trupp)*: die Reparatur aus dem TGAH-Terminal für alle im Trupp, wenn jemand hängt oder nicht mehr folgt.

## Befehle und The Gang's All Here: `StarPhoneSquadLink.ini`

Beim ersten Start legt die App `Data\SFSE\Plugins\StarPhoneSquadLink.ini` an. Jeder Befehl ist dort eine
Konsolenzeile: `{id}` steht für die Referenz-ID des Mitglieds, `{name}` für den Namen, `{first}` für den Vornamen
(„Sam“ bei „Sam Coe“). Ohne Eintrag fehlt der Befehl in der App. Voreingestellt:

```ini
[commands]
; Herbeirufen / Sammeln
rally = {id}.moveto player
inventory = {id}.openactorcontainer 1
; Folgen: das Folgen-System des Spiels (Quest SQ_Followers), das auch TGAH nutzt
follow = cqf SQ_Followers "SQ_FollowersScript.CommandFollow" {id} | {id}.setav FollowerState {global:iFollower_Com_Follow} || {id}.evp | {id}.evp
; die Terminal-Funktionen von TGAH, mit Rückfall auf das Spiel ( || )
hold = cqf {quest:TGAH_TerminalSystemQuest} "Aurie:TGAH:Quest:TerminalSystemQuestScript.WaitFollower" {id} || cqf SQ_Followers "SQ_FollowersScript.CommandWait" {id}
fix = cqf {quest:TGAH_TerminalSystemQuest} "Aurie:TGAH:Quest:TerminalSystemQuestScript.TryStopFollowingFix" {id}
dismiss = cqf {quest:TGAH_TerminalSystemQuest} "Aurie:TGAH:Quest:TerminalSystemQuestScript.DismissFollower" {id}
hire = cqf {quest:TGAH_TerminalSystemQuest} "Aurie:TGAH:Quest:TerminalSystemQuestScript.TeleportFollower" {id}
main = cqf {quest:TGAH_Companions} "Aurie:TGAH:Quest:CompanionsScript.SetMainCompanion" {id} || cgf "Aurie:TGAH:Util.SetMC{first}"
; leer: der Einzelbefehl für jedes Mitglied (erreicht auch Vasco)
follow_all =
hold_all =
dismiss_all =
```

`{quest:EDITOR_ID}` setzt die Form-ID einer Quest ein, `{global:EDITOR_ID}` den Wert einer globalen Variable; findet die App sie nicht (TGAH fehlt), gilt die nächste
Alternative hinter ` || `, sonst meldet die App *Befehl nicht möglich*. Das SFSE-Log (`StarPhoneSquadLink.log`) zeigt
für jede gesuchte Quest eine Zeile `form '…'`. `..._all` ist der Befehl für den ganzen Trupp; leer = der Einzelbefehl
für jedes Mitglied. Mehrere Zeilen für einen Befehl mit ` | ` trennen, Kommentare in eigene Zeilen (mit `;` am
Anfang). Affinität ist nicht belegt: TGAH hat dafür keine aufrufbare Funktion. Unter `[constellation] names` steht, wer
als Constellation gilt. Die Datei bleibt bei Updates erhalten; nur eine Datei mit älterer `[general] version` wird durch die
neuen Vorgaben ersetzt und als `.bak` aufgehoben.

## Avatare

Ein Bild pro Mitglied als PNG oder JPG im Hochformat 4:5 (z. B. 320 × 400) nach
`Data\SFSE\Plugins\StarPhoneSquadLink\avatars\`. Dateiname = Name des Mitglieds: `sarah.png`, `sarah_morgan.png`,
`sarah-morgan.png` oder `sarahmorgan.png` (auch `.jpg`). Ohne Bild zeigt die App die Initialen.

## Wie die App den Trupp erkennt

- **Im Trupp:** alle, die das Spiel gerade als Begleiter führt (Teammate), plus alle, denen Squad Link *Position
  halten* gesagt hat. *Folgt* / *Hält Position* kommt aus dem Folgen-Zustand des Spiels (`FollowerState`).
- **Verfügbar:** alle, die das Spiel als angeheuerte Crew oder rekrutierte Begleiter führt (Fraktionen
  `CurrentCrewFaction`, `AvailableCrewFaction`, `PotentialCrewFaction`; egal ob Schiff, Außenposten oder ohne
  Posten), die Crew deines Heimatschiffs und alle, die schon einmal im Trupp waren (pro Charakter gemerkt). Nie
  getroffene oder nie angeheuerte Crew erscheint nicht.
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
