# PCS-Anpassungen an hMailServer

Arbeitsbranch: `pcs/main`. `origin/master` bleibt der unveränderte Upstream von
https://github.com/hmailserver/hmailserver. Der Import basiert auf
`6b2acc9c92afbf00dcb57ee54fa22a49e963752a` und der ausschließlich gelesenen Quelle
`C:\Dev\Projekte\HmailServer\hmailserver_08_26`.

## Künftige Updates

Änderungen an PCS auf `pcs/main` committen. Anschließend im Projektordner:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File pcs\Update-Upstream.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File pcs\Prepare-Dependencies.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File pcs\Build.ps1
```

Das Update-Skript verlangt einen sauberen Arbeitsbaum, lädt `origin/master` und
führt einen normalen Git-Merge durch. Die PCS-Commits bleiben erhalten. Bei
Konflikten stoppt es; Konflikte müssen fachlich geprüft werden. Danach `git add`
und `git commit`, oder zum Abbrechen `git merge --abort`. Auch ein konfliktfreier
Merge ersetzt keine Regressionstests. Upstream-Änderungen können Anpassungen an
APIs, Bibliotheksversionen und Verhalten erfordern. Kein Skript pusht auf GitHub.

`git diff origin/master...pcs/main` zeigt die PCS-Anpassungsschicht.
`pcs/import-manifest.json` enthält die 15 ursprünglichen markierten Blöcke in
11 Dateien und Hashes sowie die zwei ergänzenden ExternalPickup-Quelldateien.
Zusätzlich waren Projekt-Einträge, die drei CreateTables-Skripte und die
Pickup-Oberfläche im alten Designer erforderlich. Die Oberfläche wird jetzt als
eigener Tab ergänzt, ohne die aktuellen Upstream-Tabs zu ersetzen.

## Übernommenes Verhalten und Korrekturen

- SMTP Pickup: `.eml` aus dem konfigurierten Ordner lesen; Absender aus From,
  Empfänger aus To und Cc; `onlylocal.` begrenzt auf lokale Konten.
- Ein-/Ausschalten und Pfadwechsel wirken ohne Dienstneustart. Beim Serverstopp
  wird der Pickup-Thread vor den Zustellkomponenten beendet und abgewartet.
- Produzenten schreiben zunächst eine temporäre Datei und benennen sie erst
  nach vollständigem Schließen atomar in `.eml` um. Das Dienstkonto benötigt
  Schreibrechte im Pickup-Ordner.
- `.work` beansprucht eine Datei ohne vorhandene Dateien zu überschreiben.
  Erfolgreiche Imports werden `.send`, abgelehnte `.error`. Bestehende Archive
  bleiben erhalten; bei Namenskollision wird eine GUID angehängt.
- Vorhandene `.work` nach Absturz oder Archivierungsfehler werden absichtlich
  nicht automatisch erneut versendet. Zustellqueue und Logs prüfen, bevor eine
  Datei erneut als `.eml` eingereicht wird. Dateisystem und Datenbank bilden
  keine gemeinsame Transaktion; exakt einmalige Zustellung ist nicht garantiert.
- Dateischreibfehler führen nicht mehr zu einer erfolgreichen Queue-Eintragung.
- Watchdog: Route-ID ist initialisiert, wird kopiert und bleibt 64 Bit breit.
  Im alten Quellbaum ist dieses Feld ansonsten unbenutzt; es ist weder eine
  vollständige Watchdog-Funktion noch eine persistierte Routing-Einstellung.

## Datenbank und COM-Kompatibilität

Die Namen `SmtpPickupDirEnable` und `SmtpPickupDirPath` bleiben bestehen.
Fehlende Einstellungszeilen werden vor dem Laden der Konfiguration mit
parametrisierten Abfragen angelegt. Vorhandene Werte bleiben erhalten;
abweichende Groß-/Kleinschreibung alter SQL-Skripte wird normalisiert.
Es gibt keine eigene Schema-Versionsnummer, die mit späteren Upstream-Migrationen
kollidieren könnte. Upstream-DB-Upgrades bleiben weiterhin erforderlich.

Die alten PCS-DISPIDs 109/110 kollidieren inzwischen mit Upstream-Funktionen.
PCS verwendet deshalb 10001/10002 und hängt seine Methoden hinten an die aktuelle
Settings-Schnittstelle an. Alte kompilierte PCS-COM-Clients müssen gegen die neue
Typbibliothek neu gebaut werden. Der mitgelieferte Administrator wird passend
neu gebaut. Skripte mit den Eigenschaftsnamen bleiben verwendbar.

## Build und Prüfung

Abhängigkeiten und Ausgaben liegen unter `out/`; keine Build-Schritte schreiben
nach `C:\Dev\Projekte\HmailServer`. Der Build stoppt/registriert keinen Dienst.
`pcs/Build.ps1` baut Server und Tools und paketiert sie mit Laufzeitbibliotheken.
Die benötigten Versionen stammen aus dem aktuellen Upstream-Projekt; nach einem
Update fehlende Versionen mit den Skripten in `libraries/` unter `out/libs` bauen.

`python pcs/check-integration.py` prüft insbesondere COM-Nummern und die
unveränderte Reihenfolge der Upstream-COM-Methoden. Neue NUnit-Tests stehen in
`hmailserver/test/RegressionTests/SMTP/PcsPickup.cs`. Sie prüfen To/Cc-Zustellung,
Umschalten, Quarantäne und Schutz vorhandener `.work`-Dateien. Sie dürfen nur in
einer isolierten Testinstallation laufen: Die bestehende Regressionstestbasis
löscht Serverkonten und verändert die Datenbank. Ein erfolgreicher Build allein
ist noch keine Bestätigung dieser Laufzeittests.

Das Release ist ein ZIP mit Binärdateien und kein installierendes Setup. Es
registriert keinen Dienst. Das daneben liegende `-source.zip` enthält den
zugehörigen Git-Quellstand. Für eine Installation müssen Datenbank, Dienstkonto,
COM-Registrierung und die passende Visual-C++-Laufzeit eingerichtet sein.
Der Build verlangt einen sauberen, committeten Stand, stempelt die Version aus
`VERSION` temporär und stellt danach die ursprünglichen Quelldateien wieder her.
`build-manifest.json` enthält Commit, Upstream-Stand, Bibliotheksversionen und
SHA-256-Prüfsummen. Das Paket ist nicht digital signiert.

Das ZIP enthält die aktuelle Visual-C++-Laufzeit für Windows 10 oder neuer (x64).
Die mitgelieferte SQLCE-MSI liegt unter `Prerequisites/SQLCE` für Installationen
mit interner Datenbank. Ältere Windows-Versionen benötigen den regulären
Upstream-Installer mit dessen passender Laufzeitauswahl.

## Log SEND FETCH

Unter Settings > Logging steht rechts neben IMAP die Checkbox `Log SEND FETCH`.
Sie ist standardmaessig aus und wird im vorhandenen Logging-Bitfeld (Bit 512)
gespeichert; ein Datenbankschema-Upgrade ist nicht erforderlich.
Bei deaktivierter Checkbox werden Datenantworten auf FETCH und UID FETCH samt
Fortsetzungszeilen auch bei Debug/LogLevel > 2 nicht protokolliert. RECEIVED und
getaggte OK/NO/BAD-Abschluesse bleiben sichtbar. Bei aktivierter Checkbox werden
die FETCH-Antwortzeilen auch ohne Debug protokolliert. Nachrichten-Literale
bleiben wie bisher ungeprotokolliert; die IMAP-Netzwerkantwort bleibt gleich.
Unaufgeforderte FETCH-Updates durch STORE/IDLE behalten die bisherige Logregel.
Die neue COM-Eigenschaft heisst `Settings.Logging.LogSendFetch` (DISPID 10001).
Native Policytests: `powershell.exe -NoProfile -File pcs/tests/Test-IMAPLogging.ps1`.
Ende-zu-Ende-Faelle stehen in `RegressionTests/IMAP/Fetch.cs` und benoetigen eine
isolierte Testinstallation.

## IMAP METADATA und PHPWebAdmin

METADATA nach RFC 5464 ist standardmaessig aktiviert. Administrator > Settings >
Protocols > IMAP > METADATA und PHPWebAdmin > IMAP > METADATA verwalten Aktivierung,
Serverkommentar (/shared/comment) und Administrator-URI (/shared/admin).
GETMETADATA/SETMETADATA unterstuetzen Server (leerer Mailboxname) und Ordner,
private/gemeinsame Eintraege, DEPTH, MAXSIZE, NIL, leere Werte und Binaerwerte.
Private Eintraege gehoeren dem angemeldeten Konto. Gemeinsame Servereintraege
sind nur durch Serveradministratoren aenderbar; /shared/admin ist per IMAP immer
schreibgeschuetzt. Optionale unsolicited-METADATA/ENABLE-Benachrichtigungen sind
nicht implementiert. INBOX kann weiterhin nicht umbenannt werden.

Grenzen: 64 KiB je Wert, 255 ASCII-Bytes je Schluessel, 128 Eintraege je
Ordner/Server und gemeinsamem bzw. privatem Benutzerbereich, 1 MiB je Befehl.
Aenderungen eines SET-Befehls werden gemeinsam bestaetigt oder zurueckgenommen.
Die SQL-Tabelle hm_pcs_metadata speichert Binaerwerte verlustfrei als Hextext.
Ordnerumbenennungen behalten die Daten; Ordner-/Kontoloeschungen bereinigen sie.

Vor Installation Datenbank sichern und mit dem mitgelieferten DBUpdater von
5713 auf PCS-Version 5714 aktualisieren. Migrationen liegen fuer alle vier
Datenbanktypen vor. Keine automatische produktive Migration im Build.
Upstream-Schemaaenderungen stoppen den PCS-Updateablauf zur bewussten Abstimmung;
eine spaetere Versionsnummer darf bestehende PCS-5714-Datenbanken nicht verwechseln.
Die integrierte XML/7z-Sicherung enthaelt METADATA ab PCS 7 (Abschnitt
PCSMetadata, Formatversion 1). Werte werden als Hextext verlustfrei gespeichert,
auch leer, binaer und bis 64 KiB. Kontoadressen und einzelne Ordnerpfadteile
ersetzen Datenbank-IDs; die Wiederherstellung ordnet sie den neuen IDs zu.
Gemeinsame Serverwerte gehoeren zu "Settings", private Serverwerte zu "Domains".
Ordnerwerte setzen zusaetzlich "Messages" voraus, da upstream nur damit Ordner
wiederherstellt: private Postfaecher unter "Domains", oeffentliche unter "Settings".
Fuer alle METADATA-Werte daher Settings, Domains und Messages auswaehlen.
Die METADATA-Ersetzung betrifft nur ausgewaehlte Bereiche. Die normale
upstream-Wiederherstellung kann jedoch Konten/Ordner samt METADATA loeschen,
auch wenn Messages nicht ausgewaehlt ist. Ein vorhandener leerer Abschnitt
leert die ausgewaehlten Bereiche; aeltere Sicherungen ohne Abschnitt spielen keine
METADATA ein. Durch die normale Konten-/Ordnerloeschung beim Restore geloeschte
Eintraege koennen aus alten Sicherungen natuerlich nicht wiederhergestellt werden.
Ungueltige Abschnitte werden vor dem destruktiven Restore abgewiesen. Fehlende
Konten-/Ordnerreferenzen fuehren zu einem Fehler statt einer falschen Zuordnung;
die METADATA-Ersetzung selbst ist transaktional, der gesamte upstream-Restore nicht.
Eine neue Datenbankmigration ist fuer die XML-Unterstuetzung nicht erforderlich.

Settings > Logging bietet "Log METADATA values", standardmaessig aus. Debug allein
schreibt keine Werte. Bei expliziter Aktivierung werden maximal acht Werte je
Befehl mit maximal 256 UTF-8-Bytes je Vorschau protokolliert. Zeilenumbrueche sind
escaped, Binaerwerte/ungueltiges UTF-8 werden durch einen Groessenhinweis ersetzt.
Aktivierte Textvorschauen koennen private Inhalte enthalten. Beide Oberflaechen
speichern die Option unabhaengig von Log SEND FETCH und behalten ausgegraute Werte.
PHPWebAdmin bietet ausserdem SMTP Pickup Directory inklusive Pfad und Aktivierung.

Pruefungen: Test-IMAPMetadata.ps1 (native Protokoll-/Vorschautests),
webadmin-pcs.php (mit PHP CLI), PcsMetadata.cs (NUnit-Integration).
Test-MetadataBackup.ps1 prueft den echten XML/7z-Backup-/Restore-Ablauf in einer
wegwerfbaren SQLCE-Instanz, einschliesslich neuer IDs, Teilwiederherstellung,
Binaer-/Leer-/64-KiB-Werten, ungueltigem XML und alten Sicherungen. Der normale
NUnit-Test BackupRestore.MetadataSurvivesXmlBackupAndRestoreWithNewObjectIds
wird mitgebaut; Ausfuehrung nur in einer separaten COM-Testinstallation.
Test-IsolatedMetadata.ps1 erstellt eine eigene SQLCE-Datenbank unter out und startet
nur /PCSIsolatedTest auf 127.0.0.1:11430. Zweiter Lauf mit -LogValues prueft die
Wertevorschauen. Die Instanz wird geordnet beendet und fuer Persistenztests neu
gestartet. /Debug ist nicht isoliert: Der Registry-Pfad hat dort Vorrang.
PHP CLI wird fuer Release-Pruefungen benoetigt (PATH oder out/tools/php/php.exe).

GitHub-Ziel: remote pcs = https://github.com/PCSAGDev/hmailserver.git,
Branch PCSAGMods. Lokale Arbeit bleibt auf pcs/main, origin bleibt offizieller
Upstream. Veroeffentlichung nur als normales Fast-Forward, niemals Force-Push.

PCS 8 integriert die beiden Upstream-Commits zu #721 aus origin/5.7.3 bis
8fdef22b0 auf dem unveraenderten master 61f8ebb0b. Grosse FETCH-Antworten
pausieren beim Versand. Der isolierte Test prueft FETCH und UID FETCH mit
mehr als 1 MiB, nachfolgendem NOOP und METADATA. Im zweiten Durchlauf mit
-LogValues sind beide PCS-Loggingoptionen im Testprofil eingeschaltet.
