// TS2 Native Recomp Launcher - Oberfläche
"use strict";
const $ = (s, r = document) => r.querySelector(s);
const $$ = (s, r = document) => [...r.querySelectorAll(s)];
const esc = (s) => String(s ?? "").replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));

// ---------------- Texte ----------------
const L = {
  de: {
    "nav.play": "Start", "play.sub": "Spiel ist aktuell", "stale.btn": "Neu bauen", "stale.sub": "Einmalig, ein paar Minuten", "stale.head": "Die Spieldateien sind neu. Das Spiel muss einmal neu gebaut werden, Spielstände und Einstellungen bleiben.", "setup.sub": "Disc-Abbild wählen", "stat.srv": "Server",
    "pg.building": "Bitte warten, das Spiel wird gebaut …", "pg.step": "Schritt", "pg.total": "Gesamtfortschritt", "pg.elapsed": "Vergangen", "pg.remain": "Verbleibend",
    "pg.ready": "Spiel ist bereit.", "pg.needSetup": "Ersteinrichtung nötig: Der Spielcode wird einmalig aus deiner Disc gebaut.", "pg.verified": "geprüft", "nav.online": "Online", "nav.news": "News", "nav.settings": "Optionen",
    play: "Spielen", running: "Läuft", setupNeeded: "Einrichten",
    "home.mp": "Multiplayer", "home.status": "System", "home.quick": "Schnellstart", "home.live": "Server",
    "st.ver": "Version", "st.plat": "System", "st.disc": "Disc", "st.build": "Build", "st.ok": "bereit", "st.no": "fehlt",
    "q.ws": "16:9 Breitbild", "q.ws.s": "Echtes Widescreen, mehr Sichtfeld", "ed.title": "Was möchtest du installieren?", "ed.orig": "TimeSplitters 2", "ed.orig.s": "Das Original, so nah wie möglich an der PS2. Nur Verbesserungen bei Bild, Steuerung und Leistung.", "ed.op": "TimeSplitters 2 Online+", "ed.op.s": "Eigene Spielversion mit Online+-Menü im Spiel: Serverbrowser, Level und XP, Statistiken, Treffer- und Kill-Marker, Treffer-Sounds und mehr Wucht. Eigener Spielstand.", "ed.both": "Beides", "ed.both.s": "Beide Versionen. Belegt kaum mehr Platz, beide nutzen denselben eingelesenen Spielcode.", "ed.s": "Installierte Versionen", "ed.pick": "Version", "on.top": "Online+ Bestenliste", "on.kills": "Kills",
    "q.fs": "Vollbild", "q.fs.s": "Direkt im Vollbild starten",
    "q.lb": "Kino-Balken", "q.lb.s": "Balken in Zwischensequenzen",
    "q.fps": "FPS-Anzeige", "q.fps.s": "Bildrate oben rechts",
    "mini.none": "Keine Server erreichbar", "mini.all": "Alle Server anzeigen",
    "on.title": "Online", "on.sub": "Server suchen, Favoriten merken, beitreten. Das Spiel verbindet sich automatisch mit dem gewählten Server.",
    "on.search": "Server suchen …", "on.f.free": "Freie Plätze", "on.f.open": "Ohne Passwort", "on.f.fav": "Favoriten", "on.refresh": "Aktualisieren",
    "on.c.name": "Server", "on.c.players": "Spieler", "on.c.ping": "Ping",
    "on.direct": "Direkte Adresse (host oder host:port)", "on.add": "Hinzufügen",
    "on.you": "Dein Spielername", "on.anon": "Anonym beitreten", "on.anonNote": "Zufallsname pro Sitzung, kein Online+-Rang, keine Statistik.", "on.name": "Name (max. 15 Zeichen)", "on.nameNote": "So sehen dich die anderen in der Lobby.",
    "on.pick": "Wähle links einen Server aus.", "on.join": "Beitreten", "on.coop": "Koop-Story spielen", "on.arcade": "Arcade spielen", "on.lan": "LAN",
    "on.how1": "Alle Mitspieler wählen denselben Server und dieselbe Schaltfläche", "on.how2": "Nach dem Profil öffnet das Spiel die passende Liste", "on.how3": "Einer erstellt dort ein Spiel, die anderen treten bei und drücken Ready",
    "on.offline": "Nicht erreichbar", "on.full": "Voll", "on.pwTitle": "Server-Passwort",
    "on.host": "Eigenen Server hosten", "on.h.name": "Servername", "on.h.pw": "Passwort (optional)",
    "on.h.start": "Server starten", "on.h.stop": "Server stoppen", "on.h.note": "Für PCs im selben Netzwerk reicht der Start. Für Freunde von außen Port 27713 TCP+UDP im Router freigeben.",
    "on.h.running": "Dein Server läuft auf Port 27713.", "on.h.lan": "PCs im selben Netzwerk sehen ihn in ihrer Serverliste. Falls nicht, dort diese direkte Adresse eintragen:", "on.h.fw": "Bleibt er dort unerreichbar, blockt die Firewall dieses PCs Port 27713 (TCP und UDP).", "on.copy": "Kopieren", "on.copied": "Adresse kopiert", "on.loading": "Server werden abgefragt …", "on.empty": "Keine Server gefunden.",
    "news.title": "News", "news.sub": "Updates, Releases und Ankündigungen direkt aus dem Projekt.", "news.offline": "News konnten nicht geladen werden (offline?).",
    "news.open": "Auf GitHub ansehen", "news.update": "Update verfügbar", "upd.managed": "RecompLauncher hält das Spiel aktuell", "news.latest": "Neueste Meldung", "upd.run": "Update wird installiert …", "upd.done": "Update auf {v} installiert. Spielstände wurden vorher gesichert.", "upd.fail": "Update fehlgeschlagen: {e} – nichts wurde verändert.",
    "upd.check": "Nach Updates suchen", "upd.checking": "Suche nach Updates …", "upd.none": "Alles aktuell. v{v} ist die neueste Version.", "upd.click": "Klicken zum Installieren", "upd.running": "Erst das Spiel beenden, dann geht das Update.",
    "upd.ask": "Version {v} ist da. Jetzt laden und installieren? Spielstände werden vorher gesichert.", "upd.askbuild": "Version {v} ist da. Jetzt laden und installieren? Das Spiel wird danach einmal neu gebaut, das dauert ein paar Minuten. Spielstände werden vorher gesichert.",
    "on.pw.password": "Das Passwort stimmt nicht.", "on.pw.wait": "Passwort wird geprüft …",
    "on.h.port": "Auf diesem PC läuft schon ein Server (Port 27713). Beende ihn zuerst.",
    "upd.crit": "Großes Update {v}: Das Spiel muss neu eingerichtet werden (dauert ein paar Minuten). Spielstände bleiben erhalten und werden vorher gesichert.", "upd.now": "Jetzt aktualisieren", "upd.later": "Später",
    "upd.rebuild": "Die Spieldateien sind neu, das Spiel wird einmal neu gebaut. Das dauert ein paar Minuten …", "upd.restart": "Launcher wurde aktualisiert und startet neu …",
    "set.title": "Optionen", "set.sub": "Alles, was das Spielmenü auch kann, schon vor dem Start. Änderungen gelten beim nächsten Spielstart.",
    "set.save": "Speichern", "set.reset": "Standard", "set.saved": "Gespeichert ✓", "set.unsaved": "Ungespeicherte Änderungen",
    "tab.gfx": "Grafik", "tab.fx": "Bild", "tab.audio": "Sound & Pad", "tab.input": "Steuerung", "tab.launch": "Start & System",
    "set.adv": "Erweitert: Filter, Kantenglättung, Bildrate, Schnittstelle", "s.res": "Bildgröße für Effekte", "s.asp": "Bildformat", "s.filt": "Texturfilter", "s.aniso": "Anisotrop", "s.tri": "Trilinear", "s.own": "Eigener Renderer (Beta)", "s.own.s": "Zeichnet exakt wie die PS2 auf der GPU, mit echter Kantenglättung und mehr Bildern pro Sekunde", "s.aa": "Kantenglättung", "s.hz": "Bilder pro Sekunde", "s.hz.off": "Zwischenbilder sind aus, deshalb bleibt es bei 60. Tippe die Zahl noch einmal an, dann sind sie an.", "s.zw": "Zwischenbilder", "s.fsr": "Leistungsmodus (AMD FSR)", "s.api": "Grafik-Schnittstelle", "s.scale": "Auflösung",
    "s.vsync": "VSync", "s.vsync.s": "Kein Tearing, minimal mehr Verzögerung", "s.hdtext": "HD-Text", "s.hdtext.s": "Neu gesetzte, scharfe Textseiten",
    "s.cas": "Schärfen", "s.cass": "Schärfe-Stärke", "s.fxaa": "FXAA", "s.fxaa.s": "Weiche Kanten (leicht unscharf)",
    "s.tv": "TV-Filter", "s.fx": "Farbeffekte", "s.dith": "Dithering",
    "s.vol": "Lautstärke", "s.rumble": "Vibration", "s.rumble.s": "Rumble am Controller", "s.rumblep": "Vibrationsstärke",
    "s.mouse": "Mauszielen", "s.mouse.s": "Klick ins Fenster fängt die Maus", "s.msens": "Mausempfindlichkeit", "s.minv": "Maus invertiert",
    "s.padm": "Gamepad: modernes Zielen", "s.padm.s": "Rechter Stick dreht die Sicht, Fadenkreuz fest in der Mitte, L2 zoomt. Aus = Original-PS2-Steuerung", "s.pads": "Gamepad: Drehgeschwindigkeit", "s.unlock": "Alles freischalten", "s.unlock.s": "Level, Charaktere und Cheats offen, solange dies an ist. Eigener Fortschritt bleibt",
    "s.mmode": "Zielmodus immer halten", "s.mmode.s": "Original-Fadenkreuz, aber langsameres Laufen", "s.zoom": "Zoom-Empfindlichkeit", "s.xhair": "Fadenkreuz (Maus)", "s.pitch": "Blick hoch/runter bis (Original 40°)", "s.scope": "Zielfernrohr", "tab.op": "Online+", "s.imp": "Treffer-Effekte (Online+)", "s.imp.s": "Aus = Spiel exakt wie auf der PS2", "s.mark": "Treffer- und Kill-Marker", "s.snd": "Treffer- und Kill-Sound", "s.kick": "Kamerastoß bei Treffern", "s.opnote": "Level, XP und Abschüsse siehst du im Spielmenü (ESC/F1) im Tab Online+.",
    "s.keys": "Tastenbelegung und Controller stellst du direkt im Spiel ein (ESC / F1 / Guide-Taste).",
    "s.lang": "Sprache (Launcher + Spielmenü)", "s.renderer": "Bildausgabe (Windows)",
    "s.setupAgain": "Neu einrichten", "s.setupAgain.s": "Andere Disc oder nach einem Update neu bauen",
    "s.shortcut": "Verknüpfung anlegen", "s.folder": "Spielordner", "s.log": "Protokoll", "s.cfg": "Einstellungsordner",
    "su.title": "Ersteinrichtung", "su.intro": "Dieser Port enthält keine Spieldaten. Der Spielcode wird einmalig aus deiner eigenen Disc gebaut.",
    "su.1": "Disc-Abbild wählen: TimeSplitters 2, USA, SLUS-20314", "su.2": "Prüfen und entpacken (die ISO wird nur gelesen)", "su.3": "Rekompilieren und bauen, ca. 5–20 Minuten",
    "su.pick": "ISO auswählen", "su.run": "Baue", "su.done": "Fertig! Viel Spaß.", "su.fail": "Einrichtung fehlgeschlagen", "su.close": "Schließen",
    "toast.saved": "Einstellungen gespeichert", "toast.exit": "Das Spiel hat sich beendet (Code {c}). Protokoll: app/build/play.log", "nostart.t": "Windows hat das Spiel nicht starten lassen", "nostart.p": "Das Spiel ist gar nicht erst losgelaufen. Das kann ein Virenschutz sein: schau in seine Quarantäne und trag den Spielordner als Ausnahme ein. Das hier hat Windows gemeldet, es steht auch in app/build/play.log:",
    "toast.join": "Server gesetzt: {s}. Spiel startet …", "toast.noName": "Bitte erst einen Spielernamen eingeben.",
    "sb.ready": "Bereit", "sb.setup": "Einrichtung nötig", "sb.running": "Spiel läuft", cancel: "Abbrechen",
    "ticker": "Willkommen zurück, Timesplitter!  ·  Online: Server Browser oder Co-op Story im Hauptmenü  ·  ESC/F1 im Spiel öffnet das Menü  ·  Eigene Server: ts2-server liegt im Paket  ·  ",
    "s.mkey": "Spielmenü: zusätzliche Taste neben F1", "s.mkey.s": "ESC schließt ein offenes Menü immer", "tab.cc": "Crystal Cut", "s.cc.pre": "Voreinstellungen", "s.cc.pre.s": "Ändert nur die Einstellungen, um die es geht. Alles lässt sich danach anpassen", "s.cc.p0": "Crystal Cut (alles an)", "s.cc.p1": "Original (PS2)", "s.cc.p2": "Steam Deck 60 fps", "s.cc.p3": "Leistung", "s.cc.p4": "Reizarm", "s.cc.all": "Alle wiederhergestellten Inhalte", "s.cc.all.s": "Aus dem Spiel geschnittene Inhalte, auf der Disc gefunden und zurückgeholt", "s.lp": "Erweiterter Leicht-Modus", "s.lp.s": "Volle Level auf Leicht, Normal und Schwer bleiben gleich", "s.fs": "Frühere Sprachaufnahmen", "s.fs.s": "Louie Bignose spricht mit seiner zuerst aufgenommenen Stimme", "s.mmb": "Großer MapMaker-Speicher", "s.mmb.s": "Vierfaches MapMaker-Budget und die zusätzlichen Arcade-Karten, die es brauchen. Aus = originale Speicheraufteilung", "s.mmg": "MapMaker-Gegnerspawns (0 = Original 10)", "s.cc.more_arcade_maps": "Mehr Arcade-Karten", "s.cc.more_arcade_maps.s": "Chicago, Atom Smasher, NeoTokyo, Spacestation und Robot Factory in der Arcade-Kartenliste", "s.cc.planet_x_arcade": "Planet X im Arcade", "s.cc.planet_x_arcade.s": "Planet X in den Deathmatch-Modi", "s.cc.chicago_spawns": "Chicago-Spawnpunkte", "s.cc.chicago_spawns.s": "19 Spawnpunkte aus dem Story-Aufbau im Arcade", "s.cc.more_characters": "Mehr Figuren", "s.cc.more_characters.s": "25 zusätzliche Figuren, John Vattic eingeschlossen", "s.cc.restored_names": "Wiederhergestellte Namen", "s.cc.restored_names.s": "Gestrichene Figuren und Gegenstände mit richtigen Namen", "s.cc.more_modes": "Mehr Modi", "s.cc.more_modes.s": "One on One, Dam und Wild West in Flame Tag und Virus", "s.cc.thief_teams": "Thief mit Teams", "s.cc.thief_teams.s": "Thief geht mit oder ohne Teams", "s.cc.virus_until_all": "Virus bis alle infiziert sind", "s.cc.virus_until_all.s": "Die Runde endet erst, wenn alle infiziert sind, nicht schon beim letzten Überlebenden", "s.cc.skating": "Skating-Cheat", "s.cc.skating.s": "Der gestrichene Skating-Cheat ist wieder freischaltbar", "s.cc.gothic_tileset": "Gothic-Kachelsatz", "s.cc.gothic_tileset.s": "Der gestrichene Gothic-Kachelsatz im MapMaker", "s.cc.deagle_texture": "Desert-Eagle-Textur", "s.cc.deagle_texture.s": "Fehlende Textur wird nachgeliefert, keine weiße Waffe mehr", "s.cc.story_enemies": "Gestrichene Story-Gegner", "s.cc.story_enemies.s": "Lean Molly und Ample Sally in Wild West, Marco und der Reaper Splitter in Notre Dame", "s.cc.mapmaker_story_coop": "MapMaker-Story-Koop", "s.cc.mapmaker_story_coop.s": "Jeder angeschlossene Controller spielt MapMaker-Storykarten mit (2 bis 4)", "s.chp": "Cheat: unendlich Leben", "s.chp.s": "Nur Einzelspieler und Splitscreen. Aus in Online+ und Online-Partien", "s.car": "Cheat: unendlich Rüstung", "s.car.s": "Nur Einzelspieler und Splitscreen", "s.cam": "Cheat: unendlich Munition", "s.cam.s": "Der Vorrat sinkt beim Nachladen nicht", "s.steady": "Ruhiges Fadenkreuz", "s.xalways": "Fadenkreuz immer an (Gamepad klassisch)", "s.xalways.s": "Fadenkreuz auch ohne Zielen in der Mitte. Aus = wie auf der PS2", "s.steady.s": "Kein Wackeln beim Zielen (Maus und modernes Gamepad-Zielen). Aus = wie im Original", "s.aaim": "Zielhilfe (Maus)", "s.aaim.s": "Zieht das Ziel wie auf der PS2 zu Gegnern. Aus = Schüsse gehen genau aufs Fadenkreuz", "s.cuts": "Weiche Szenenwechsel", "s.cuts.s": "Harte Kameraschnitte blenden kurz aus dem Dunklen ein (reizarm)", "s.arc": "Lebensbogen bei Treffern", "s.muzzle": "Mündungsfeuer", "s.expl": "Explosionen", "s.arc.s": "Deckkraft des gelb-roten Bogens links, der bei Treffern aufploppt (100 % = Original)", "s.tint": "Rote Tönung bei Treffern", "s.tint.s": "0 % = kein roter Schleier bei Treffern (reizarm), 100 % = Original",
    "s.prof": "Profile", "s.prof.s": "Ein Profil merkt sich alle Einstellungen. Gleiche Profile wie im Spielmenü (ESC/F1)", "s.prof.name": "Profilname", "s.prof.save": "Als Profil speichern", "s.prof.load": "Laden", "s.prof.del": "Löschen", "s.prof.none": "Noch keine Profile", "toast.prof": "Profil gespeichert", "toast.profl": "Profil geladen", "s.gamelang": "Spielsprache (PAL-Disc, ab dem nächsten Start)",
    "s.texq": "Texturqualität", "s.texq.s": "Rechnet jede Spieltextur einmal scharf hoch (nur mit 720p und mehr). Kostet keine Leistung pro Bild.",
    // 30 Dec 2026: errors that say what to do, reports with the logs
    "act.setup": "Das Spiel wird gebaut", "act.update": "Update wird installiert", "act.upd": "Update", "act.done.setup": "Spiel gebaut in {t}", "act.done.update": "Update auf {v} installiert in {t}", "act.tag.ok": "Fertig", "act.tag.bad": "Fehler", "act.open": "Ansehen und melden",
    "us.backup": "Spielstände sichern", "us.download": "Update herunterladen", "us.check": "Dateien entpacken und prüfen", "us.install": "Dateien austauschen", "upd.nocheck": "Updates konnten nicht geprüft werden", "upd.retry": "Nochmal",
    "pr.setup": "Das Spiel konnte nicht gebaut werden", "pr.update": "Das Update hat nicht geklappt", "pr.game": "Das Spiel ist abgestürzt", "pr.quick": "Das Spiel ist gleich wieder ausgegangen", "pr.other": "Problem melden", "pr.other.s": "Bild, Ton, Steuerung, Tempo, Online: Beschreib kurz, was los ist. Die Logs packt der Launcher dazu.",
    "pr.step": "Beim Schritt", "pr.after": "nach {t}", "pr.do": "Das kannst du tun", "pr.log": "Protokoll ansehen", "pr.rep": "Uns Bescheid geben", "pr.rep.s": "Alle Logs sind schon in einer Zip. Namen, IP-Adressen und Ordner sind entfernt. Veröffentlicht wird erst etwas, wenn du es selbst abschickst.",
    "pr.gh": "Auf GitHub melden", "pr.gh.s": "Öffnet eine fertig ausgefüllte Seite", "pr.dc": "In Discord melden", "pr.dc.s": "Kopiert den Text und öffnet den Server", "pr.again": "Nochmal versuchen", "pr.close": "Schließen", "pr.wait": "Logs werden gepackt …", "pr.what": "Das ist drin", "pr.nozip": "Die Logs konnten nicht gepackt werden: {e}",
    "pr.n1": "Logs gepackt", "pr.n2.gh": "GitHub ist offen und ausgefüllt", "pr.n3.gh": "Zieh die Zip in das Textfeld und drück auf „Create“", "pr.n2.dc": "Discord ist offen, der Text ist kopiert", "pr.n3.dc": "Füge den Text in #bug-reports ein (Strg+V) und zieh die Zip dazu", "pr.show": "Zip zeigen", "pr.copy": "Text kopieren", "pr.copied": "Text kopiert", "pr.page": "Seite nochmal öffnen", "pr.back": "Zurück",
    "pr.sys": "System", "pr.gfx": "Grafikkarte", "pr.ver": "Version", "pr.game.v": "Spiel", "pr.deck": "Im Gaming-Modus geht der Browser nicht auf. Wechsle dafür in den Desktop-Modus, die Zip bleibt liegen.", "pr.newer": "Es gibt schon {v}. Vielleicht ist das dort behoben, probier das Update zuerst.",
    "h.space": "Auf der Festplatte ist kein Platz mehr. Mach etwa 10 GB frei und versuch es nochmal.", "h.av.win": "Ein Virenschutz hält wahrscheinlich Dateien fest. Trag den Spielordner dort als Ausnahme ein und versuch es nochmal.", "h.rights": "Der Launcher darf in diesen Ordner nicht schreiben. Schieb den Spielordner an einen Ort, an dem du schreiben darfst.", "h.progs": "Der Ordner sollte nicht unter „C:\\Programme“ liegen, zum Beispiel besser unter C:\\Games\\TS2.",
    "h.disc": "Dieses Abbild passt nicht. Es muss TimeSplitters 2 für die PS2 sein (USA SLUS-20314 oder Europa SLES-50877), direkt von der Disc und unverändert.", "h.iso": "Das Disc-Abbild liegt nicht mehr dort. Wähl es über „Neu einrichten“ neu aus.", "h.pack": "Im Paket fehlt etwas. Lade es neu herunter und entpack es komplett, deine Spielstände kannst du behalten.", "h.net": "Die Verbindung ist abgerissen. Prüf dein Internet und versuch es nochmal.", "h.mem": "Der Arbeitsspeicher war voll. Schließ andere Programme und versuch es nochmal.",
    "h.retry": "Versuch es einmal neu. Manchmal reicht das schon.", "h.report": "Kommt der Fehler wieder, melde ihn unten. Mit den Logs sehen wir, woran es liegt.", "h.drv.win": "Installiere den neuesten Treiber deiner Grafikkarte, direkt von AMD, Nvidia oder Intel.", "h.drv.lin": "Bring dein System und Mesa bzw. den Nvidia-Treiber auf den neuesten Stand.", "h.res": "Stell unter Optionen, Grafik die Auflösung auf „PS2 (1x)“ und starte nochmal.", "h.deck.game": "Starte das Steam Deck einmal neu und versuch es nochmal.", "h.cache": "Windows lässt den Compiler seine eigenen Dateien nicht verschieben. Trag den Spielordner im Virenschutz als Ausnahme ein oder schieb ihn auf Laufwerk C, zum Beispiel nach C:\\Games\\TS2.", "h.sac": "Schalte Smart App Control aus: Windows-Sicherheit, App- und Browsersteuerung, Smart App Control, Aus. Danach startest du das Spiel nochmal.", "h.unchanged": "Am Spiel wurde nichts verändert, du kannst normal weiterspielen.", "h.inuse": "Eine Datei war gerade in Benutzung. Beende das Spiel und andere Launcher, dann versuch es nochmal.",
    "s.report": "Problem melden", "ver.report": "Problem melden", "run.since": "Spiel läuft seit {t}",
    "s.col": "Farbkorrektur", "s.colb": "Helligkeit", "s.colc": "Kontrast", "s.cols": "Sättigung", "s.blur": "Kamera-Unschärfe", "s.trail": "Nachzieheffekt", "s.inp": "Eingabeanzeige", "s.mpad": "Maus und Gamepad zusammen", "s.mmg.s": "Wie viele Gegner eine MapMaker-Karte gleichzeitig spawnen darf", "s.asp.s": "Wie im Spiel folgt dem Breitbild-Schalter. Gestreckt füllt das Fenster ohne Balken", "s.filt.s": "Wie PS2 ist das Original. Pixelig zeigt harte Pixel", "s.aniso.s": "Schärfere Böden und Wände in der Ferne. Kostet kaum Leistung", "s.tri.s": "Weiche Übergänge zwischen Texturstufen. Wie PS2 nutzt sie nur dort, wo das Spiel es tat", "s.aa.s": "Glättet Kanten an Figuren und Wänden. 8x kostet auf schwachen Grafikkarten Leistung", "s.hz.s": "Mehr als 60 braucht Zwischenbilder und einen passenden Monitor", "s.zw.s": "Rechnet Bilder zwischen zwei Spielbildern dazu. Das Spiel selbst läuft weiter mit 60", "s.fsr.s": "Rendert eine Stufe kleiner und rechnet hoch. Für schwache PCs und das Steam Deck", "s.scale.s": "Auto nimmt die Höhe deines Bildschirms", "s.cas.s": "Leichtes Nachschärfen. Aus ist am schnellsten", "s.cass.s": "Nur wenn Schärfen an ist", "s.tv.s": "Röhren-Look über dem fertigen Bild", "s.scope.s": "Extra klar nimmt den Schleier aus dem Zielfernrohr", "s.fx.s": "Farbfilter über dem ganzen Bild", "s.muzzle.s": "Helligkeit des Mündungsfeuers. 100 % ist das Original", "s.expl.s": "Helligkeit von Explosionen. 100 % ist das Original", "s.vol.s": "Gesamtlautstärke des Spiels. 100 % ist das Original", "s.rumblep.s": "Nur wenn Vibration an ist", "s.msens.s": "Höher dreht schneller", "s.xhair.s": "Form des Fadenkreuzes beim Zielen mit der Maus", "s.pitch.s": "Wie weit du nach oben und unten schauen kannst", "s.pads.s": "Nur mit modernem Zielen. 100 % ist der Standard", "s.zoom.s": "Wie schnell sich die Sicht im Zoom bewegt", "s.lang.s": "Default nimmt die Sprache deines Systems", "s.gamelang.s": "Texte und Stimmen im Spiel selbst", "ed.s.s": "Welche Versionen auf der Startseite zur Auswahl stehen", "s.renderer.s": "Bei Bildfehlern oder schwarzem Bild die andere Ausgabe probieren", "s.col.s": "Schaltet Helligkeit, Kontrast und Sättigung ein", "s.colb.s": "50 ist das Original", "s.colc.s": "50 ist das Original", "s.cols.s": "50 ist das Original", "s.blur.s": "Der Schleier des Originals über dem Bild. Aus = klares Bild", "s.trail.s": "Das Bild zieht nach wie auf der PS2. Aus = klares Bild", "s.inp.s": "Zeigt gedrückte Tasten im Bild, für Videos und Fehlersuche", "s.mpad.s": "Die Maus zielt weiter, auch wenn du den rechten Stick bewegst",
    "on.rm": "Aus der Liste nehmen", "on.h.keep": "Server weiterlaufen lassen, wenn der Launcher zu ist", "on.h.stale": "Auf diesem PC läuft noch ein Server von einem früheren Start.", "on.h.kill": "Server beenden", "on.h.killstart": "Alten Server beenden und neu starten", "on.h.killed": "Server beendet.", "on.h.state": "{n} von {m} Spielern verbunden.", "on.h.starting": "Server startet …", "on.h.log": "Server-Log zeigen", "on.h.nolog": "Noch keine Einträge.", "on.h.max": "Max. Spieler",
  },
  en: {
    "nav.play": "Home", "play.sub": "Game is up to date", "stale.btn": "Build again", "stale.sub": "Once, takes a few minutes", "stale.head": "The game files are new. The game has to be built again once, saves and settings stay.", "setup.sub": "Choose disc image", "stat.srv": "Servers",
    "pg.building": "Please wait, the game is being built …", "pg.step": "Step", "pg.total": "Total progress", "pg.elapsed": "Elapsed", "pg.remain": "Remaining",
    "pg.ready": "Game is ready.", "pg.needSetup": "First-time setup needed: the game code is built once from your disc.", "pg.verified": "verified", "nav.online": "Online", "nav.news": "News", "nav.settings": "Options",
    play: "Start Game", running: "Running", setupNeeded: "Set up",
    "home.mp": "Multiplayer", "home.status": "System", "home.quick": "Quick start", "home.live": "Servers",
    "st.ver": "Version", "st.plat": "Platform", "st.disc": "Disc", "st.build": "Build", "st.ok": "ready", "st.no": "missing",
    "q.ws": "16:9 widescreen", "q.ws.s": "True widescreen, wider view", "ed.title": "What do you want to install?", "ed.orig": "TimeSplitters 2", "ed.orig.s": "The original, as close to the PS2 as possible. Only picture, controls and performance improvements.", "ed.op": "TimeSplitters 2 Online+", "ed.op.s": "A separate version with an in-game Online+ menu: server browser, levels and XP, stats, hit and kill markers, hit sounds and more impact. Own save data.", "ed.both": "Both", "ed.both.s": "Both versions. Takes almost no extra space, both use the same game code built from your disc.", "ed.s": "Installed versions", "ed.pick": "Version", "on.top": "Online+ leaderboard", "on.kills": "kills",
    "q.fs": "Fullscreen", "q.fs.s": "Start in fullscreen",
    "q.lb": "Cinema bars", "q.lb.s": "Letterbox cutscenes",
    "q.fps": "FPS counter", "q.fps.s": "Frame rate top right",
    "mini.none": "No servers reachable", "mini.all": "Show all servers",
    "on.title": "Online", "on.sub": "Find servers, keep favourites, join. The game connects to the chosen server by itself.",
    "on.search": "Search servers …", "on.f.free": "Free slots", "on.f.open": "No password", "on.f.fav": "Favourites", "on.refresh": "Refresh",
    "on.c.name": "Server", "on.c.players": "Players", "on.c.ping": "Ping",
    "on.direct": "Direct address (host or host:port)", "on.add": "Add",
    "on.you": "Your player name", "on.anon": "Join anonymously", "on.anonNote": "Random name every session, no Online+ rank, no stats.", "on.name": "Name (max. 15 characters)", "on.nameNote": "This is how others see you in the lobby.",
    "on.pick": "Pick a server on the left.", "on.join": "Join", "on.coop": "Play Co-op Story", "on.arcade": "Play Arcade", "on.lan": "LAN",
    "on.how1": "Everyone picks the same server and the same button", "on.how2": "After the profile the game opens the matching list", "on.how3": "One player creates a game there, the others join it and press Ready",
    "on.offline": "Unreachable", "on.full": "Full", "on.pwTitle": "Server password",
    "on.host": "Host your own server", "on.h.name": "Server name", "on.h.pw": "Password (optional)",
    "on.h.start": "Start server", "on.h.stop": "Stop server", "on.h.note": "For PCs in the same network, starting it is enough. For friends from outside, open port 27713 TCP+UDP on your router.",
    "on.h.running": "Your server is running on port 27713.", "on.h.lan": "PCs in the same network see it in their server list. If not, enter this direct address there:", "on.h.fw": "If it stays unreachable there, the firewall of this PC blocks port 27713 (TCP and UDP).", "on.copy": "Copy", "on.copied": "Address copied", "on.loading": "Querying servers …", "on.empty": "No servers found.",
    "news.title": "News", "news.sub": "Updates, releases and announcements straight from the project.", "news.offline": "Could not load news (offline?).",
    "news.open": "View on GitHub", "news.update": "Update available", "upd.managed": "RecompLauncher keeps this up to date", "news.latest": "Latest", "upd.run": "Installing update …", "upd.done": "Updated to {v}. Your saves were backed up first.", "upd.fail": "Update failed: {e} – nothing was changed.",
    "upd.check": "Check for updates", "upd.checking": "Checking for updates …", "upd.none": "You are up to date. v{v} is the newest version.", "upd.click": "Click to install", "upd.running": "Close the game first, then the update can start.",
    "upd.ask": "Version {v} is out. Download and install it now? Your saves are backed up first.", "upd.askbuild": "Version {v} is out. Download and install it now? The game is built again once after that, which takes a few minutes. Your saves are backed up first.",
    "on.pw.password": "Wrong password.", "on.pw.wait": "Checking the password …",
    "on.h.port": "A server is already running on this PC (port 27713). Stop that one first.",
    "upd.crit": "Major update {v}: the game has to be set up again (takes a few minutes). Saves are kept and backed up first.", "upd.now": "Update now", "upd.later": "Later",
    "upd.rebuild": "The game files are new, building the game again once. This takes a few minutes …", "upd.restart": "The launcher was updated and restarts …",
    "set.title": "Options", "set.sub": "Everything the in-game menu can do, before you launch. Changes apply on the next launch.",
    "set.save": "Save", "set.reset": "Defaults", "set.saved": "Saved ✓", "set.unsaved": "Unsaved changes",
    "tab.gfx": "Graphics", "tab.fx": "Picture", "tab.audio": "Sound & pad", "tab.input": "Controls", "tab.launch": "Launch & system",
    "set.adv": "Advanced: filters, anti-aliasing, frame rate, API", "s.res": "Frame size for effects", "s.asp": "Aspect ratio", "s.filt": "Texture filter", "s.aniso": "Anisotropic", "s.tri": "Trilinear", "s.own": "Own renderer (beta)", "s.own.s": "Draws exactly like the PS2 on the GPU, with real anti-aliasing and more pictures per second", "s.aa": "Anti-aliasing", "s.hz": "Pictures per second", "s.hz.off": "In-between frames are off, so it stays at 60. Click the number once more to switch them on.", "s.zw": "In-between frames", "s.fsr": "Performance mode (AMD FSR)", "s.api": "Graphics API", "s.scale": "Resolution",
    "s.vsync": "VSync", "s.vsync.s": "No tearing, slightly more latency", "s.hdtext": "HD text", "s.hdtext.s": "Re-typeset, sharp text pages",
    "s.cas": "Sharpening", "s.cass": "Sharpening strength", "s.fxaa": "FXAA", "s.fxaa.s": "Smoother edges (slightly soft)",
    "s.tv": "TV filter", "s.fx": "Colour effects", "s.dith": "Dithering",
    "s.vol": "Volume", "s.rumble": "Vibration", "s.rumble.s": "Controller rumble", "s.rumblep": "Vibration strength",
    "s.mouse": "Mouse aiming", "s.mouse.s": "Click into the window to capture the mouse", "s.msens": "Mouse sensitivity", "s.minv": "Invert mouse",
    "s.padm": "Gamepad: modern aiming", "s.padm.s": "Right stick turns the view, crosshair fixed in the centre, L2 zooms. Off = original PS2 controls", "s.pads": "Gamepad: turn speed", "s.unlock": "Unlock everything", "s.unlock.s": "Levels, characters and cheats open while this is on. Your own progress stays",
    "s.mmode": "Always hold aim mode", "s.mmode.s": "Original crosshair, but slower walking", "s.zoom": "Zoom sensitivity", "s.xhair": "Crosshair (mouse)", "s.pitch": "Look up/down limit (original 40°)", "s.scope": "Sniper scope", "tab.op": "Online+", "s.imp": "Impact effects (Online+)", "s.imp.s": "Off = the game exactly as on the PS2", "s.mark": "Hit and kill markers", "s.snd": "Hit and kill sounds", "s.kick": "Camera kick when hit", "s.opnote": "Level, XP and kills are shown in the game menu (ESC/F1), tab Online+.",
    "s.keys": "Key bindings and controllers are set in game (ESC / F1 / Guide button).",
    "s.lang": "Language (launcher + in-game menu)", "s.renderer": "Display output (Windows)",
    "s.setupAgain": "Set up again", "s.setupAgain.s": "Rebuild from another disc or after an update",
    "s.shortcut": "Add shortcut", "s.folder": "Game folder", "s.log": "Log", "s.cfg": "Settings folder",
    "su.title": "First-time setup", "su.intro": "This port contains no game data. The game code is built once from your own disc.",
    "su.1": "Select your disc image: TimeSplitters 2, USA, SLUS-20314", "su.2": "Verify and extract (the ISO is only read)", "su.3": "Recompile and build, about 5–20 minutes",
    "su.pick": "Choose ISO", "su.run": "Building", "su.done": "Done! Have fun.", "su.fail": "Setup failed", "su.close": "Close",
    "toast.saved": "Settings saved", "toast.exit": "The game exited (code {c}). Log: app/build/play.log", "nostart.t": "Windows did not let the game start", "nostart.p": "The game never got to run. It can be an antivirus: look into its quarantine and add the game folder as an exception. This is what Windows reported, it is in app/build/play.log too:",
    "toast.join": "Server set: {s}. Launching …", "toast.noName": "Please enter a player name first.",
    "sb.ready": "Ready", "sb.setup": "Setup needed", "sb.running": "Game running", cancel: "Cancel",
    "ticker": "Welcome back, Timesplitter!  ·  Online: Server Browser or Co-op Story in the main menu  ·  ESC/F1 in game opens the menu  ·  Host your own: ts2-server ships in the package  ·  ",
    "s.mkey": "Game menu: extra key besides F1", "s.mkey.s": "ESC always closes an open menu", "tab.cc": "Crystal Cut", "s.cc.pre": "Presets", "s.cc.pre.s": "Changes only the settings it is about. Everything can be changed afterwards", "s.cc.p0": "Crystal Cut (everything on)", "s.cc.p1": "Original (PS2)", "s.cc.p2": "Steam Deck 60 fps", "s.cc.p3": "Performance", "s.cc.p4": "Low stimulus", "s.cc.all": "All restored content", "s.cc.all.s": "Content cut from the game, found on the disc and brought back", "s.lp": "Extended Easy Mode", "s.lp.s": "Full levels on Easy, Normal and Hard do not change", "s.fs": "Earlier voice takes", "s.fs.s": "Louie Bignose uses the voice recorded for him first", "s.mmb": "Big MapMaker memory", "s.mmb.s": "Four times the MapMaker budget and the extra arcade maps that need it. Off = original memory layout", "s.mmg": "MapMaker enemy spawns (0 = original 10)", "s.cc.more_arcade_maps": "More arcade maps", "s.cc.more_arcade_maps.s": "Chicago, Atom Smasher, NeoTokyo, Spacestation and Robot Factory in the arcade map list", "s.cc.planet_x_arcade": "Planet X in arcade", "s.cc.planet_x_arcade.s": "Planet X in the Deathmatch modes", "s.cc.chicago_spawns": "Chicago spawn points", "s.cc.chicago_spawns.s": "19 spawn points from the story setup in arcade", "s.cc.more_characters": "More characters", "s.cc.more_characters.s": "25 extra characters, John Vattic included", "s.cc.restored_names": "Restored names", "s.cc.restored_names.s": "Cut characters and items get their proper names", "s.cc.more_modes": "More modes", "s.cc.more_modes.s": "One on One, Dam and Wild West in Flame Tag and Virus", "s.cc.thief_teams": "Thief with teams", "s.cc.thief_teams.s": "Thief with or without teams", "s.cc.virus_until_all": "Virus until all are infected", "s.cc.virus_until_all.s": "The round only ends when everyone is infected, not at the last survivor", "s.cc.skating": "Skating cheat", "s.cc.skating.s": "The cut Skating cheat can be unlocked again", "s.cc.gothic_tileset": "Gothic tile set", "s.cc.gothic_tileset.s": "The cut Gothic tile set in the MapMaker", "s.cc.deagle_texture": "Desert Eagle texture", "s.cc.deagle_texture.s": "The missing texture is delivered, no more white gun", "s.cc.story_enemies": "Cut story enemies", "s.cc.story_enemies.s": "Lean Molly and Ample Sally in Wild West, Marco and the Reaper Splitter in Notre Dame", "s.cc.mapmaker_story_coop": "MapMaker Story co-op", "s.cc.mapmaker_story_coop.s": "Every connected controller plays MapMaker story maps (2 to 4)", "s.chp": "Cheat: infinite health", "s.chp.s": "Single player and split screen only. Off in Online+ and online matches", "s.car": "Cheat: infinite armor", "s.car.s": "Single player and split screen only", "s.cam": "Cheat: infinite ammo", "s.cam.s": "The reserve does not go down when you reload", "s.steady": "Steady crosshair", "s.xalways": "Crosshair always on (classic gamepad)", "s.xalways.s": "Crosshair in the centre also when not aiming. Off = as on the PS2", "s.steady.s": "No aim sway (mouse and modern gamepad aiming). Off = like the original", "s.aaim": "Auto-aim (mouse)", "s.aaim.s": "Pulls the aim to enemies like on the PS2. Off = shots go exactly to the crosshair", "s.cuts": "Soft scene cuts", "s.cuts.s": "Hard camera cuts fade in from dark for a moment (low stimulus)", "s.arc": "Health arc when hit", "s.muzzle": "Muzzle flash", "s.expl": "Explosions", "s.arc.s": "Opacity of the yellow/red arc on the left that pops up when you get hit (100 % = original)", "s.tint": "Red tint when hit", "s.tint.s": "0 % = no red flash when you get hit (low stimulus), 100 % = original",
    "s.prof": "Profiles", "s.prof.s": "A profile keeps every setting. The same profiles as in the game menu (ESC/F1)", "s.prof.name": "Profile name", "s.prof.save": "Save as profile", "s.prof.load": "Load", "s.prof.del": "Delete", "s.prof.none": "No profiles yet", "toast.prof": "Profile saved", "toast.profl": "Profile loaded", "s.gamelang": "Game language (PAL disc, from the next start)",
    "s.texq": "Texture quality", "s.texq.s": "Sharpens and upscales every game texture once (720p and up). No cost per frame.",
    // 30 Dec 2026: errors that say what to do, reports with the logs
    "act.setup": "Building the game", "act.update": "Installing the update", "act.upd": "Update", "act.done.setup": "Game built in {t}", "act.done.update": "Updated to {v} in {t}", "act.tag.ok": "Done", "act.tag.bad": "Error", "act.open": "Show and report",
    "us.backup": "Backing up your saves", "us.download": "Downloading the update", "us.check": "Unpacking and checking the files", "us.install": "Replacing the files", "upd.nocheck": "Could not check for updates", "upd.retry": "Try again",
    "pr.setup": "The game could not be built", "pr.update": "The update did not work", "pr.game": "The game crashed", "pr.quick": "The game closed right after the start", "pr.other": "Report a problem", "pr.other.s": "Picture, sound, controls, speed, online: tell us in a few words what is wrong. The launcher adds the logs.",
    "pr.step": "At the step", "pr.after": "after {t}", "pr.do": "What you can do", "pr.log": "Show the log", "pr.rep": "Let us know", "pr.rep.s": "All logs are already packed into one zip. Names, IP addresses and folders are taken out. Nothing is posted until you send it yourself.",
    "pr.gh": "Report on GitHub", "pr.gh.s": "Opens a page that is already filled in", "pr.dc": "Report on Discord", "pr.dc.s": "Copies the text and opens the server", "pr.again": "Try again", "pr.close": "Close", "pr.wait": "Packing the logs …", "pr.what": "What is in it", "pr.nozip": "The logs could not be packed: {e}",
    "pr.n1": "Logs packed", "pr.n2.gh": "GitHub is open and filled in", "pr.n3.gh": "Drag the zip into the text box and press \"Create\"", "pr.n2.dc": "Discord is open, the text is copied", "pr.n3.dc": "Paste the text into #bug-reports (Ctrl+V) and drag the zip in too", "pr.show": "Show the zip", "pr.copy": "Copy the text", "pr.copied": "Text copied", "pr.page": "Open the page again", "pr.back": "Back",
    "pr.sys": "System", "pr.gfx": "Graphics card", "pr.ver": "Version", "pr.game.v": "Game", "pr.deck": "The browser does not open in Gaming Mode. Switch to Desktop Mode for this, the zip stays where it is.", "pr.newer": "{v} is already out. It may be fixed there, try the update first.",
    "h.space": "The drive is full. Free about 10 GB and try again.", "h.av.win": "An antivirus is probably holding files back. Add the game folder as an exception there and try again.", "h.rights": "The launcher may not write to this folder. Move the game folder to a place you can write to.", "h.progs": "The folder should not be inside \"C:\\Program Files\", better use something like C:\\Games\\TS2.",
    "h.disc": "This image does not fit. It has to be TimeSplitters 2 for the PS2 (USA SLUS-20314 or Europe SLES-50877), straight from the disc and unchanged.", "h.iso": "The disc image is no longer there. Choose it again with \"Set up again\".", "h.pack": "Something is missing in the package. Download it again and extract all of it, you can keep your saves.", "h.net": "The connection broke off. Check your internet and try again.", "h.mem": "The memory was full. Close other programs and try again.",
    "h.retry": "Try it once more. Sometimes that is enough.", "h.report": "If it happens again, report it below. The logs show us what is wrong.", "h.drv.win": "Install the newest driver for your graphics card, straight from AMD, Nvidia or Intel.", "h.drv.lin": "Update your system and Mesa or the Nvidia driver.", "h.res": "Set the resolution to \"PS2 (1x)\" under Options, Graphics and start again.", "h.deck.game": "Restart the Steam Deck once and try again.", "h.cache": "Windows does not let the compiler move its own files. Add the game folder as an exception in your antivirus, or move it to drive C, for example C:\\Games\\TS2.", "h.sac": "Turn Smart App Control off: Windows Security, App & browser control, Smart App Control, Off. Then start the game again.", "h.unchanged": "Nothing was changed in the game, you can keep playing.", "h.inuse": "A file was in use. Close the game and other launchers, then try again.",
    "s.report": "Report a problem", "ver.report": "Report a problem", "run.since": "Game running for {t}",
    "s.col": "Colour correction", "s.colb": "Brightness", "s.colc": "Contrast", "s.cols": "Saturation", "s.blur": "Camera blur", "s.trail": "Motion trails", "s.inp": "Input display", "s.mpad": "Mouse and gamepad together", "s.mmg.s": "How many enemies a MapMaker map may spawn at once", "s.asp.s": "As in game follows the widescreen switch. Stretched fills the window without bars", "s.filt.s": "As PS2 is the original. Nearest shows hard pixels", "s.aniso.s": "Sharper floors and walls in the distance. Costs almost nothing", "s.tri.s": "Smooth steps between texture levels. As PS2 uses it only where the game did", "s.aa.s": "Smooths edges on characters and walls. 8x costs speed on weak graphics cards", "s.hz.s": "More than 60 needs in-between frames and a monitor that can show it", "s.zw.s": "Adds pictures between two game frames. The game itself keeps running at 60", "s.fsr.s": "Renders one step smaller and scales up. For weak PCs and the Steam Deck", "s.scale.s": "Auto takes the height of your screen", "s.cas.s": "Light sharpening. Off is the fastest", "s.cass.s": "Only when sharpening is on", "s.tv.s": "CRT look on top of the finished picture", "s.scope.s": "Extra clear removes the haze from the sniper scope", "s.fx.s": "Colour filter over the whole picture", "s.muzzle.s": "Brightness of the muzzle flash. 100 % is the original", "s.expl.s": "Brightness of explosions. 100 % is the original", "s.vol.s": "Overall game volume. 100 % is the original", "s.rumblep.s": "Only when vibration is on", "s.msens.s": "Higher turns faster", "s.xhair.s": "Shape of the crosshair when aiming with the mouse", "s.pitch.s": "How far you can look up and down", "s.pads.s": "Only with modern aiming. 100 % is the default", "s.zoom.s": "How fast the view moves while zoomed", "s.lang.s": "Default takes your system language", "s.gamelang.s": "Texts and voices in the game itself", "ed.s.s": "Which versions you can pick on the start page", "s.renderer.s": "Try the other output if the picture is broken or black", "s.col.s": "Turns on brightness, contrast and saturation", "s.colb.s": "50 is the original", "s.colc.s": "50 is the original", "s.cols.s": "50 is the original", "s.blur.s": "The original's haze over the picture. Off = clear picture", "s.trail.s": "The picture trails like on the PS2. Off = clear picture", "s.inp.s": "Shows pressed buttons in the picture, for videos and bug hunting", "s.mpad.s": "The mouse keeps aiming while you move the right stick",
    "on.rm": "Remove from the list", "on.h.keep": "Keep the server running when the launcher is closed", "on.h.stale": "A server from an earlier start is still running on this PC.", "on.h.kill": "Stop the server", "on.h.killstart": "Stop the old server and start again", "on.h.killed": "Server stopped.", "on.h.state": "{n} of {m} players connected.", "on.h.starting": "Server is starting …", "on.h.log": "Show the server log", "on.h.nolog": "No entries yet.", "on.h.max": "Max players",
  },
};
let lang = "en";
const t = (k, v = {}) => (L[lang][k] ?? L.en[k] ?? k).replace(/\{(\w)\}/g, (_, x) => v[x] ?? "");

// ---------------- Zustand ----------------
const S = {
  status: { platform: "linux", version: "?", ready: false },
  ini: {}, start: {}, saved: null,
  servers: [], sel: null, sort: { k: "players", d: -1 }, filt: new Set(), extra: [],
  news: [], running: false, hosting: false, setTab: "gfx",
};
const DEF = { texturqualitaet: "2", aufloesung: "9", bildformat: "0", farbe: "0", helligkeit: "50", kontrast: "50", saettigung: "50", kamera_unschaerfe: "0", nachzieheffekt: "0", eingabeanzeige: "0", maus_mit_pad: "0", muendungsfeuer: "100", explosionen: "100", fxaa: "0", cas: "1", cas_staerke: "25", texturfilter: "2", anisotrop: "16", tv_shader: "0", effekte: "aus",
  vsync: "0", fps_anzeige: "0", hd_text: "1", lautstaerke: "100", maus_zielen: "1", maus_empfindlichkeit: "30", maus_invertiert: "0", maus_zielmodus_dauer: "0",
  zoom_empfindlichkeit: "50", fadenkreuz: "0", blickwinkel_max: "40", pad_modern: "0", pad_tempo: "100", alles_frei: "0", zielfernrohr: "0", vibration: "1", vibration_staerke: "100", trilinear: "0", kantenglaettung: "0", fenster_hz: "60", zwischenbilder: "0", fsr: "0", eigene_aufloesung: "1", auto_ziel: "0", ruhiges_fadenkreuz: "0", fadenkreuz_immer: "0", leben_unendlich: "0", ruestung_unendlich: "0", munition_unendlich: "0", treffer_toenung: "100", lebensbogen: "100", weiche_schnitte: "0" , menue_taste: "0", more_arcade_maps: "0", planet_x_arcade: "0", chicago_spawns: "0", more_characters: "0", restored_names: "0", more_modes: "0", thief_teams: "0", virus_until_all: "0", skating: "0", gothic_tileset: "0", deagle_texture: "0", story_enemies: "0", mapmaker_story_coop: "0", leicht_plus: "0", fruehere_stimmen: "0", mapmaker_big_budget: "0", mapmaker_gegner: "0" };
const DEF_START = { widescreen: true, fullscreen: false, letterbox: false, renderer: "3", editions: "original", edition: "original", game_lang: "en" };
// 31 Dec 2026 (settings audit): values an older launcher or the game menu stored that have no button any more are shown as what the game does with them
const ALT = { bildformat: { "4": "0" }, trilinear: { "2": "0" }, cas: { "2": "1" }, tv_shader: { "6": "0", "7": "0" }, effekte: { "original-plus": "aus" } };
const iv = (k) => { const v = S.ini[k] ?? DEF[k] ?? ""; return (ALT[k] && ALT[k][v]) || v; };
const favs = () => (S.ini.online_favoriten || "").split(",").map((s) => s.trim()).filter(Boolean);

function toast(msg, ms = 3200) {
  const el = $("#toast"); el.textContent = msg; el.classList.add("on");
  clearTimeout(toast.h); toast.h = setTimeout(() => el.classList.remove("on"), ms);
}

// ---------------- Sprache ----------------
function applyLang() {
  document.documentElement.lang = lang;
  $$("[data-t]").forEach((e) => (e.textContent = t(e.dataset.t)));
  $$("[data-ph]").forEach((e) => (e.placeholder = t(e.dataset.ph)));
  $("#langBtn").textContent = lang === "de" ? "DE" : "EN";
  renderAll();
}
function detectLang() {
  const s = S.ini.sprache;
  if (s === "1") return "de";
  if (s === "0") return "en";
  return "en" /* default: English (US); German only when chosen */;
}

// ---------------- Navigation ----------------
function go(v) {
  $$("#nav button[data-view]").forEach((b) => b.classList.toggle("on", b.dataset.view === v));
  $$(".view").forEach((s) => s.classList.toggle("on", s.id === "v-" + v));
  if (v === "online" && !S.servers.length) loadServers();
}

// ---------------- Start ----------------
const P = { active: false, kind: "setup", pct: 0, step: "", t0: 0, stepT0: 0, steps: [], line: "", bytes: "", failed: "", log: "", last: null };
// 30 Dec 2026: one way for everything that takes time (setup, update): the steps with their times, nothing hidden in a short note
function begin(kind) {
  Object.assign(P, { active: true, kind, pct: 0, step: "", t0: Date.now(), stepT0: Date.now(), steps: [], line: "", bytes: "", failed: "", log: "", last: null });
  S.problem = null; clearInterval(P.timer); P.timer = setInterval(renderHome, 500); go("home"); renderHome();
}
// the setup's steps come in English from its script
const STEP_DE = { "Checking tools": "Werkzeuge prüfen", "Verifying disc image": "Disc-Abbild prüfen", "Extracting disc": "Disc entpacken", "Recompiling game code (MIPS -> C++)": "Spielcode umwandeln (MIPS nach C++)", "Decoding VU1 microcode": "VU1-Programme lesen",
  "Reading the IOP modules": "IOP-Module lesen", "Translating VU1 microcode to C++": "VU1-Programme umwandeln", "Compiling game code (pass 1 of 2, takes longest)": "Spielcode bauen (1 von 2, dauert am längsten)", "Final build": "Spiel fertig bauen", "Final build (pass 2 of 2)": "Spiel fertig bauen (2 von 2)", "The compiler could not use its folder, trying another way (2 of 3)": "Der Compiler kam nicht an seinen Ordner, neuer Versuch (2 von 3)", "The compiler could not use its folder, trying another way (3 of 3)": "Der Compiler kam nicht an seinen Ordner, neuer Versuch (3 von 3)", "The last step got stuck, trying another way (2 of 3)": "Der letzte Schritt hing, neuer Versuch (2 von 3)", "The last step got stuck, trying another way (3 of 3)": "Der letzte Schritt hing, neuer Versuch (3 von 3)", "Already built": "Ist schon gebaut", "The game is already up to date": "Das Spiel ist schon aktuell", "Done": "Fertig" };
const stepName = (s) => (lang === "de" && STEP_DE[s]) || s;
function step(name) {
  const n = Date.now(), old = P.steps[P.steps.length - 1];
  if (old && !old.t1) old.t1 = n;
  P.step = name; P.stepT0 = n; P.line = ""; P.bytes = ""; P.steps.push({ name, t0: n });
}
function finish(ok) {
  const n = Date.now(), old = P.steps[P.steps.length - 1];
  if (old && !old.t1) { old.t1 = n; old.bad = !ok; }
  clearInterval(P.timer); P.active = false; P.secs = (n - P.t0) / 1000;
}
async function startSetup(iso) {
  begin("setup");
  try { await API.setup(iso); } catch (e) { setupEvent({ kind: "error", value: String(e) }); }
}
const mmss = (sec) => { sec = Math.max(0, Math.round(sec)); return Math.floor(sec / 60) + ":" + String(sec % 60).padStart(2, "0"); };
function renderHome() {
  const st = S.status;
  const plat = st.platform === "windows" ? "Windows" : st.platform === "steamdeck" ? "Steam Deck" : "Linux";
  const btn = $("#playBtn");
  btn.classList.toggle("busy", S.running || P.active);
  btn.classList.toggle("setup", !st.ready && !P.active);
  $("#playLabel").textContent = P.active ? t(P.kind === "update" ? "act.upd" : "su.run") : S.running ? t("running") : st.ready ? t(st.stale ? "stale.btn" : "play") : t("setupNeeded");
  $("#playSub").textContent = P.active ? P.pct + " %" : S.running ? "" : st.ready && st.stale ? t("stale.sub") : st.ready && S.update && !st.managed ? t("news.update") : st.ready ? (S.start.editions === "original" ? t("play.sub") : t(curEd() === "onlineplus" ? "ed.op" : "ed.orig")) : t("setup.sub");
  const sw = $("#edSwitch");
  if (sw) { sw.style.display = S.start.editions === "both" && st.ready ? "" : "none";
    sw.innerHTML = [["original", "Original"], ["onlineplus", "Online+"]].map(([id, k]) => `<button data-edsel="${id}" class="${curEd() === id ? "on" : ""}">${k}</button>`).join(""); }
  $("#sbVer").innerHTML = `v${esc(st.version)} · ${plat}` + (st.managed ? ` · ${t("upd.managed")}` : S.updating ? "" : S.checking ? ` · ${t("upd.checking")}` : S.update ? ` · <a class="link" data-act="updnow">${t("news.update")}: ${esc(S.update)}</a>` : `${S.updErr ? ` · ${t("upd.nocheck")}` : ""} · <a class="link" data-act="updnow">${t(S.updErr ? "upd.retry" : "upd.check")}</a>`);
  // Serverstatus oben rechts
  const live = S.servers.filter((s) => s.ok), pl = live.reduce((n, s) => n + s.players, 0);
  $("#srvStat").innerHTML = S.servers.length
    ? `<span class="led ${live.length ? "" : "off"}"></span>${t("stat.srv")} <b>${live.length}</b> · ${t("on.c.players")} <b>${pl}</b>`
    : `<span class="led warn"></span>${t("on.loading")}`;
  // Meldungen
  const feed = [];
  if (S.problem) feed.push({ tag: t("act.tag.bad"), cls: "bad", title: S.problem.title, date: "", small: t("act.open"), prob: true });
  if (P.last && !P.active) feed.push({ tag: t("act.tag.ok"), cls: "upd", title: P.last, go: "home" });
  if (S.update) feed.push({ tag: "Update", cls: "upd", title: t("news.update") + ": " + S.update, small: t("upd.click"), act: "updnow" });
  for (const n of S.news.slice(0, S.update ? 2 : 3)) feed.push({ tag: n.src === "rel" ? "Release" : n.tag || "News", cls: n.src === "rel" ? "rel" : "", title: n.title, date: fmtDate(n.date), go: "news" });
  const top = live.slice().sort((a, b) => b.players - a.players)[0];
  if (top && top.players > 0) feed.push({ tag: "Online", cls: "", title: `${top.name} · ${top.players}/${top.max}`, addr: top.addr });
  if (P.active) $("#feed").innerHTML = `<div class="act"><h4>${t("act." + P.kind)}</h4>${P.steps.slice(-7).map((s) => {
      const run = !s.t1, sec = ((s.t1 || Date.now()) - s.t0) / 1000;
      return `<div class="s ${run ? "run" : "done"}"><i></i><span>${esc(stepName(s.name))}${run && (P.bytes || P.line) ? `<small>${esc(P.bytes || P.line)}</small>` : ""}</span><b>${mmss(sec)}</b></div>`; }).join("")}</div>`;
  else $("#feed").innerHTML = feed.map((f) => `<div class="n ${f.prob ? "bad" : ""}" ${f.prob ? `data-act="problem"` : f.act ? `data-act="${f.act}"` : f.addr ? `data-srv="${esc(f.addr)}"` : `data-go="${f.go}"`}><span class="tag ${f.cls}">${esc(f.tag)}</span>
    <span class="ti">${esc(f.title)}${f.date || f.small ? `<small>${esc(f.date || f.small)}</small>` : ""}</span><span class="ar">›</span></div>`).join("");
  // Fortschritt / Zustand unten
  const head = $("#pgHead"), r1 = $("#pgRow1"), r2 = $("#pgRow2"), bar = $("#pgBar"), sbar = $("#pgStepBar");
  if (P.active) {
    const el = (Date.now() - P.t0) / 1000, rest = P.pct > 3 ? el * (100 - P.pct) / P.pct : null;
    head.textContent = t(P.kind === "update" ? "upd.run" : "pg.building");
    r1.innerHTML = `<span>${t("pg.step")}: <b>${esc(stepName(P.step) || "…")}</b></span>`;
    r2.innerHTML = `<span>${t("pg.total")}: <b>${P.pct} %</b></span><span>${t("pg.elapsed")}: <b>${mmss(el)}</b></span><span>${t("pg.remain")}: <b>${rest == null ? "…" : "~" + mmss(rest)}</b></span>`;
    sbar.style.display = "";
    bar.classList.remove("ok", "bad"); bar.firstElementChild.style.width = P.pct + "%";
  } else {
    sbar.style.display = "none";
    head.innerHTML = P.failed ? `<span class="err">${P.kind === "update" ? "" : t("su.fail") + ": "}${esc(P.failed)}</span>` : S.running ? (S.runT0 ? t("run.since", { t: mmss((Date.now() - S.runT0) / 1000) }) : t("sb.running")) : st.ready ? t(st.stale ? "stale.head" : "pg.ready") : t("pg.needSetup");
    r1.innerHTML = "";
    r2.innerHTML = st.ready
      ? `<span>${t("st.disc")}: <b>${t("pg.verified")}</b></span><span>${t("st.build")}: <b>${esc(st.build)}</b></span><span>${t("pg.total")}: <b>100 %</b></span>`
      : `<span>${t("st.disc")}: <b>${t("st.no")}</b></span><span>${t("pg.total")}: <b>0 %</b></span>`;
    bar.classList.toggle("ok", st.ready && !P.failed); bar.classList.toggle("bad", !!P.failed);
    if (P.failed) r2.innerHTML = `<span>${t("pr.step")}: <b>${esc(stepName(P.step))}</b></span><span>${t("pg.total")}: <b>${P.pct} %</b></span><a class="link" data-act="problem">${t("act.open")}</a>`;
    bar.firstElementChild.style.width = P.failed ? P.pct + "%" : st.ready ? "100%" : "0%";
  }
  const q = [["ws", "q.ws", wideOn()], ["fs", "q.fs", S.start.fullscreen], ["fps", "q.fps", iv("fps_anzeige") === "1"]];
  $("#quick").innerHTML = q.map(([id, k, on]) => `<div class="tog ${on ? "on" : ""}" data-q="${id}"><span class="t">${t(k)}</span><span class="sw"></span></div>`).join("");
}

// 31 Dec 2026 (#66, preset "Original"): a 4:3 picture means that the game draws 4:3 too (main.rs play_command), so the widescreen switch is off then;
// switching it on leaves the 4:3 picture
const wideOn = () => !!S.start.widescreen && iv("bildformat") !== "2";
const setWide = (on) => { S.start.widescreen = !!on; if (on && iv("bildformat") === "2") S.ini.bildformat = "4"; };
async function quickToggle(id) {
  if (id === "ws") setWide(!wideOn());
  if (id === "fs") S.start.fullscreen = !S.start.fullscreen;
  if (id === "lb") S.start.letterbox = !S.start.letterbox;
  if (id === "fps") S.ini.fps_anzeige = iv("fps_anzeige") === "1" ? "0" : "1";
  if (id === "fs") S.ini.vollbild = S.start.fullscreen ? "1" : "0";
  await persist(false);
  renderHome();
}

const curEd = () => S.start.editions === "onlineplus" ? "onlineplus" : S.start.editions === "original" ? "original" : S.start.edition;
async function play(page) {
  if (S.running || P.active) return;
  if (S.updating) { toast(t("upd.run")); return; }
  // 22 Dec 2026 (review): an update was installed but the game was not linked again yet (launcher closed in between):
  // the old game must not start with the new files. Link first, with the remembered disc image.
  if (S.status.ready && S.status.stale) {
    const iso = await API.lastIso();
    if (!iso) return openSetup();
    return startSetup(iso);   // the start page shows what happens
  }
  if (!S.status.ready) return openSetup();
  S.start.edition = curEd();
  await persist(false);
  try { await API.play(typeof page === "string" ? page : null); } catch (e) { toast(String(e)); }
}

// ---------------- Einrichtung ----------------
function openSetup() {
  const edCard = (id, k) => `<div class="edc ${S.start.editions === id ? "on" : ""}" data-ed="${id}"><b>${t(k)}</b><small>${t(k + ".s")}</small></div>`;
  $("#setupBox").innerHTML = `<h3>${t("su.title")}</h3><p class="sub" style="margin:0">${t("su.intro")}</p>
    <div class="edh">${t("ed.title")}</div><div class="eds">${edCard("original", "ed.orig")}${edCard("onlineplus", "ed.op")}${edCard("both", "ed.both")}</div>
    <div class="steps"><div><b>1.</b>${t("su.1")}</div><div><b>2.</b>${t("su.2")}</div><div><b>3.</b>${t("su.3")}</div></div>
    <div style="display:flex;gap:10px;justify-content:flex-end"><button class="btn ghost" id="suCancel">${t("cancel")}</button><button class="btn hot" id="suPick">${t("su.pick")}</button></div>`;
  dialog("");
  $("#suCancel").onclick = () => $("#setup").classList.remove("on");
  $$("#setupBox .edc").forEach((el) => el.onclick = () => {
    S.start.editions = el.dataset.ed; S.start.edition = el.dataset.ed === "onlineplus" ? "onlineplus" : S.start.edition === "onlineplus" && el.dataset.ed === "original" ? "original" : S.start.edition;
    $$("#setupBox .edc").forEach((x) => x.classList.toggle("on", x === el)); persist(false); });
  $("#suPick").onclick = async () => {
    const iso = await API.pickIso();
    if (!iso) return;
    $("#setup").classList.remove("on");
    startSetup(iso);
  };
}
function setupEvent(e) {
  if (e.kind === "pct") P.pct = Math.max(0, Math.min(100, parseInt(e.value, 10) || 0));
  else if (e.kind === "step") step(e.value);
  else if (e.kind === "line") { P.line = String(e.value).trim().slice(0, 90); P.log = ((P.log || "") + e.value + "\n").slice(-4000); }
  else if (e.kind === "tail") P.log = e.value || P.log;
  else if (e.kind === "done") {
    finish(true); P.last = t("act.done.setup", { t: mmss(P.secs) });
    refreshStatus().then(() => toast(t("su.done")));
    // 22 Dec 2026 (review): an update that replaced the launcher and relinked the game left the OLD launcher running
    if (S.restartNachSetup) { S.restartNachSetup = false; toast(t("upd.restart"), 3000); setTimeout(() => API.restart(), 2500); }
  } else if (e.kind === "error") {
    finish(false); P.failed = e.value.replace(/\s*\(see (app\/)?build\/[\w.]+\)/, ""); refreshStatus();
    problem({ kind: "setup", title: t("pr.setup"), en: L.en["pr.setup"], step: P.step, secs: P.secs, msg: e.value.replace(/\s*\(see (app\/)?build\/[\w.]+\)/, ""), log: P.log, retry: async () => { const iso = await API.lastIso(); iso && !/ISO|disc/i.test(e.value) ? startSetup(iso) : openSetup(); } });
  }
  renderHome();
}

// ---------------- Fehler: was ist los, was kann man tun, wie meldet man es ----------------
// 30 Dec 2026 (user: "Wenn Fehler kommen sollte direkt eine Verlinkung zu GitHub Issues mit angehängten Logs oder in den Discord"):
// every error ends here. The logs are packed at once (only on this PC); sending is the player's own click.
let PR = null;
const DISCORD = "https://discord.gg/2pG9a8HNSh";
function dialog(cls) { if (!cls) PR = null; $("#setupBox").className = "panel dialog " + cls; $("#setup").classList.add("on"); }
function hints(p) {
  const x = (p.msg || "") + "\n" + (p.log || ""), win = S.status.platform === "windows", deck = S.status.platform === "steamdeck", m = (re) => re.test(x), o = [];
  if (m(/no space left|not enough space|disk full|os error (28|112)\b/i)) o.push("h.space");
  if (m(/not TimeSplitters 2|Wrong disc version|Cannot read ISO/i)) return ["h.disc"];
  if (m(/ISO not found/i)) return ["h.iso"];
  if (m(/extract the package again|Bundled compiler missing|missing in package/i)) o.push("h.pack");
  if (m(/out of memory|bad_alloc|\bKilled\b|LLVM ERROR: out/i)) o.push("h.mem");
  if (win && m(/failed to rename|into (local|global) cache|move its own files/i)) o.push("h.cache");
  if (p.kind === "update") {
    if (m(/timed out|timeout|dns|resolve|connect|network|tls|status code|os error 1\d{3,4}\b/i)) o.push("h.net");
    if (m(/os error (32|33)\b|being used|server is running/i)) o.push("h.inuse");
  }
  if (win && m(/blocked a program|virus|access is denied|os error (5|225)\b/i)) o.push("h.av.win", "h.progs");
  else if (!win && m(/permission denied|read-only file system|os error (13|30)\b/i)) o.push("h.rights");
  if (m(/Smart App Control/i)) return ["h.sac", "h.report"];
  if (p.not_started) o.push("h.av.win");
  if (p.kind === "game" && !o.length) o.push("h.retry", deck ? "h.deck.game" : win ? "h.drv.win" : "h.drv.lin", "h.res");
  if (!o.length) o.push("h.retry");
  if (p.kind === "update" && !/not every old file/.test(x)) o.push("h.unchanged");
  o.push("h.report");
  return [...new Set(o)];
}
function copyText(s) {
  const a = document.createElement("textarea"); a.value = s; a.style.cssText = "position:fixed;opacity:0"; document.body.appendChild(a); a.select();
  let ok = false; try { ok = document.execCommand("copy"); } catch (_) {}
  a.remove(); if (navigator.clipboard) navigator.clipboard.writeText(s).catch(() => {});
  return ok;
}

function problem(p) {
  PR = p; p.rep = null; p.sent = ""; if (p.kind !== "other") { S.problem = p; renderHome(); }   // stays on the start page after the window is closed
  renderProblem(); dialog("prob" + (p.kind === "other" ? " calm" : ""));
  const f = $("#setupBox .rbtn, #setupBox .btn.hot"); if (f) f.focus();
  API.reportMake(p.kind, p.en || p.title, p.step || "", p.msg || "").then((r) => (p.rep = r), (e) => (p.repErr = String(e))).then(() => { if (PR === p) renderProblem(); });
}
function renderProblem() {
  const p = PR, r = p.rep, other = p.kind === "other", keep = document.activeElement && document.activeElement.id;
  const facts = r ? `<div class="facts"><div><small>${t("pr.ver")}</small>${esc(S.status.version)}</div><div><small>${t("pr.game.v")}</small>${esc(r.built)}</div><div><small>${t("pr.sys")}</small>${esc(r.system)}</div><div><small>${t("pr.gfx")}</small>${esc(r.graphics)}</div></div>` : "";
  let mid;
  if (p.sent) mid = `<ol class="next"><li class="ok"><b>${t("pr.n1")}</b><small>${esc(r.name)}</small></li><li class="ok"><b>${t("pr.n2." + p.sent)}</b></li><li><b>${t("pr.n3." + p.sent)}</b></li></ol>
      ${S.status.platform === "steamdeck" ? `<p class="tip">${t("pr.deck")}</p>` : ""}
      <div class="acts"><button class="btn hot" id="prShow">${t("pr.show")}</button><button class="btn" id="prCopy">${t("pr.copy")}</button><button class="btn" id="prPage">${t("pr.page")}</button><span class="sp"></span><button class="btn ghost" id="prBack">${t("pr.back")}</button><button class="btn ghost" id="prClose">${t("pr.close")}</button></div>`;
  else mid = `${p.msg ? `<div class="msg">${esc(p.msg)}</div>` : ""}
      ${S.update && !S.status.managed ? `<p class="tip">${esc(t("pr.newer", { v: S.update }))}</p>` : ""}
      ${other ? "" : `<h4>${t("pr.do")}</h4><ul class="do">${hints(p).map((h) => `<li>${esc(t(h))}</li>`).join("")}</ul>`}
      ${other ? facts : ""}
      <h4>${t("pr.rep")}</h4><p class="note">${p.repErr ? `<span class="err">${esc(t("pr.nozip", { e: p.repErr }))}</span>` : t("pr.rep.s")}</p>
      <div class="two"><button class="rbtn gh" id="prGh" ${r || p.repErr ? "" : "disabled"}><b>${t("pr.gh")}</b><small>${r || p.repErr ? t("pr.gh.s") : t("pr.wait")}</small></button>
        <button class="rbtn dc" id="prDc" ${r || p.repErr ? "" : "disabled"}><b>${t("pr.dc")}</b><small>${r || p.repErr ? t("pr.dc.s") : t("pr.wait")}</small></button></div>
      ${p.log ? `<details${p.logOpen ? " open" : ""} id="prLog"><summary>${t("pr.log")}</summary><div class="logbox">${esc(p.log)}</div></details>` : ""}
      ${r ? `<details><summary>${t("pr.what")} (${r.files.length})</summary><div class="logbox">${esc(r.files.join(", "))}\n\n${esc(r.text)}</div></details>` : ""}
      <div class="acts">${p.retry ? `<button class="btn hot" id="prAgain">${t("pr.again")}</button>` : ""}<span class="sp"></span><button class="btn ghost" id="prClose">${t("pr.close")}</button></div>`;
  $("#setupBox").innerHTML = `<header><i></i><div><h2>${esc(p.title)}</h2><p>${other ? t("pr.other.s") : [p.step ? `${t("pr.step")}: <b>${esc(stepName(p.step))}</b>` : "", p.secs ? t("pr.after", { t: mmss(p.secs) }) : "", p.code ? `Code ${p.code < 0 ? "0x" + (p.code >>> 0).toString(16).toUpperCase() : p.code}` : ""].filter(Boolean).join(" · ")}</p></div></header><div class="in">${mid}</div>`;
  const on = (id, fn) => { const e = $(id); if (e) e.onclick = fn; };
  const close = () => { $("#setup").classList.remove("on"); PR = null; };
  const send = (to) => { const url = to === "dc" ? DISCORD : r ? r.url : API.URLS.repo + "/issues/new";
    if (r) { copyText(to === "dc" ? r.discord : r.text); API.reportShow(r.name).catch(() => {}); }
    setTimeout(() => API.openUrl(url), r ? 700 : 0);
    if (r) { p.sent = to; renderProblem(); } };
  on("#prGh", () => send("gh")); on("#prDc", () => send("dc")); on("#prClose", close);
  on("#prAgain", () => { close(); S.problem = null; renderHome(); p.retry(); });
  on("#prShow", () => API.reportShow(r.name).catch((e) => toast(String(e))));
  on("#prCopy", () => { copyText(p.sent === "dc" ? r.discord : r.text); toast(t("pr.copied")); });
  on("#prPage", () => API.openUrl(p.sent === "dc" ? DISCORD : r.url)); on("#prBack", () => { p.sent = ""; renderProblem(); });
  const l = $("#prLog"); if (l) l.addEventListener("toggle", () => (p.logOpen = l.open));
  if (keep && keep.startsWith("pr") && $("#" + keep)) $("#" + keep).focus();
}

// ---------------- Online ----------------
function pingHtml(p) {
  const g = p == null ? 0 : p < 60 ? 3 : p < 130 ? 2 : 1;
  return `<span class="ms g${g}">${p == null ? "–" : p + " ms"}</span>`;
}
const directs = () => (S.ini.online_direkt || "").split(",").map((x) => x.trim()).filter(Boolean);
async function loadServers(silent) {
  if (loadServers.busy) return; loadServers.busy = true;
  try { await loadServers.run(silent === true); } finally { loadServers.busy = false; }
}
loadServers.run = async function (silent) {
  if (!silent) $("#srvBody").innerHTML = `<tr><td colspan="4" class="empty">${t("on.loading")}</td></tr>`;
  let list = [];
  const lan = API.lanSearch().catch(() => null);   // servers in the local network, runs beside the list
  try { list = (await API.fetchText(API.URLS.servers)).split(/\r?\n/).map((l) => l.replace(/#.*/, "").trim()).filter(Boolean); } catch (_) {}
  S.lan = (await lan) || { own: [], found: [] };
  const addrs = [...new Set([...S.lan.found, ...favs(), ...list, ...S.extra, ...directs(), ...(S.ini.online_server ? [S.ini.online_server] : [])])];
  let res = [];
  try { res = await API.queryServers(addrs); } catch (e) { toast(String(e)); }
  S.servers = res.map((r) => ({ ...r, name: r.ok ? r.name : r.addr, players: r.ok ? r.players : -1, max: r.max || 0 }));
  if (!S.sel && S.ini.online_server) S.sel = S.ini.online_server;
  // a server on this PC that this launcher did not start (left over from an earlier start, or kept running on purpose)
  try { S.hosting = await API.hostRunning(); S.stale = !S.hosting && (await API.hostLocal()); } catch (_) {}
  if ((S.hosting || S.stale) && !S.extra.includes("localhost")) { S.extra.push("localhost"); if (!S.sel) S.sel = "localhost"; return loadServers.run(true); }
  if (S.hosting && $("#hLog") && !$("#hLog").hidden) try { $("#hLog").textContent = await API.hostLog(); } catch (_) {}
  renderOnline(); renderHome();
};
function renderOnline() {
  const q = $("#srvSearch").value.trim().toLowerCase(), F = favs();
  let rows = S.servers.filter((s) => (!q || (s.name + " " + s.addr + " " + (s.motd || "")).toLowerCase().includes(q))
    && (!S.filt.has("free") || (s.ok && s.players < s.max)) && (!S.filt.has("open") || (s.ok && !s.pw)) && (!S.filt.has("fav") || F.includes(s.addr)));
  const { k, d } = S.sort;
  const isLan = (s) => S.lan && S.lan.found.includes(s.addr);
  rows.sort((a, b) => (b.ok - a.ok) || (isLan(b) - isLan(a)) || (k === "name" ? d * a.name.localeCompare(b.name) : k === "ping" ? d * ((a.ping ?? 1e4) - (b.ping ?? 1e4)) : d * (a.players - b.players)));
  $$("table.srv th[data-s]").forEach((th) => th.classList.toggle("sorted", th.dataset.s === k));
  $$("#srvFilt button").forEach((b) => b.classList.toggle("on", S.filt.has(b.dataset.f)));
  $("#srvBody").innerHTML = rows.length ? rows.map((s) => `<tr class="${s.addr === S.sel ? "sel" : ""} ${s.ok ? "" : "dead"}" data-addr="${esc(s.addr)}">
      <td><button class="star ${F.includes(s.addr) ? "on" : ""}" data-fav="${esc(s.addr)}">★</button></td>
      <td class="nm"><b>${s.pw ? '<span class="lock">🔒</span> ' : ""}${esc(s.name)}${isLan(s) ? ` <span class="chip">${t("on.lan")}</span>` : ""}</b><small>${esc(s.addr)}${s.ok && s.motd ? " · " + esc(s.motd) : ""}</small></td>
      <td class="pl">${s.ok ? `${s.players}/${s.max}<span class="bar"><i style="width:${s.max ? (100 * s.players) / s.max : 0}%"></i></span>` : `<span class="ms">${t("on.offline")}</span>`}</td>
      <td>${s.ok ? pingHtml(s.ping) : directs().includes(s.addr) ? `<button class="star" data-rm="${esc(s.addr)}" title="${t("on.rm")}">✕</button>` : ""}</td></tr>`).join("")
    : `<tr><td colspan="4" class="empty">${t("on.empty")}</td></tr>`;
  const s = S.servers.find((x) => x.addr === S.sel);
  $("#srvDet").innerHTML = s ? `<h3>${t("on.c.name")}</h3><div class="big">${esc(s.name)}</div>
      <div style="display:flex;gap:8px;flex-wrap:wrap">${s.ok ? `<span class="chip">${s.players}/${s.max} ${t("on.c.players")}</span><span class="chip">${s.ping} ms</span>` : `<span class="chip o">${t("on.offline")}</span>`}${s.pw ? `<span class="chip">${t("on.pwTitle")}</span>` : ""}${s.ok && s.players >= s.max ? `<span class="chip o">${t("on.full")}</span>` : ""}</div>
      <div class="motd">${esc(s.motd || s.addr)}</div>
      <ol class="how"><li>${t("on.how1")}</li><li>${t("on.how2")}</li><li>${t("on.how3")}</li></ol>
      <div id="opBoard">${S.board && S.board.addr === s.addr ? S.board.html : ""}</div>
      <div class="two-go"><button class="btn hot" id="joinCoop" ${s.ok ? "" : "disabled"}>${t("on.coop")}</button><button class="btn hot" id="joinArcade" ${s.ok ? "" : "disabled"}>${t("on.arcade")}</button></div>`
    : `<h3>${t("on.c.name")}</h3><div class="note">${t("on.pick")}</div>`;
  if (s) { $("#joinCoop").onclick = () => join(s, undefined, "coop"); $("#joinArcade").onclick = () => join(s, undefined, "arcade"); }
  if (s && s.ok && API.queryBoard && renderOnline.boardFor !== s.addr) {
    renderOnline.boardFor = s.addr;
    API.queryBoard(s.addr).then((top) => {
      const html = top && top.length ? `<h3 style="margin-top:14px">${t("on.top")}</h3><ol class="top">${top.map((e) => `<li><b>${esc(e.name)}</b><span>${e.xp} XP · ${e.kills} ${t("on.kills")}</span></li>`).join("")}</ol>` : "";
      S.board = { addr: s.addr, html };
      const el = $("#opBoard"); if (el && S.sel === s.addr) el.innerHTML = html;
    }).catch(() => {});
  }
  $("#hBtn").textContent = S.hosting ? t("on.h.stop") : t("on.h.start");
  $("#hBtn").className = "btn " + (S.hosting ? "" : "hot");
  const own = (S.lan && S.lan.own) || [];
  const mine = S.servers.find((x) => x.ok && isOwn(x.addr));
  $("#hKeep").closest("label").hidden = !S.hosting;
  for (const id of ["hName", "hPw", "hMax"]) $("#" + id).disabled = !!S.hosting;   // a running server keeps what it was started with
  $("#hBtn").hidden = !!S.stale;
  $("#hNote").innerHTML = S.stale ? `${t("on.h.stale")} <span class="ips"><button class="btn" data-hact="kill">${t("on.h.kill")}</button></span>`
    : S.portBusy ? `${t("on.h.port")} <span class="ips"><button class="btn hot" data-hact="killstart">${t("on.h.killstart")}</button></span>`
    : !S.hosting ? t("on.h.note") : `<b>${mine ? t("on.h.state", { n: mine.players, m: mine.max }) : t("on.h.starting")}</b> ${t("on.h.running")}${own.length ? ` ${t("on.h.lan")}<span class="ips">${own.slice(0, 3).map((a) => `<button class="btn" data-ip="${esc(a)}" title="${t("on.copy")}">${esc(a)}</button>`).join("")}</span>${t("on.h.fw")}` : ""} <span class="ips"><button class="btn" data-hact="log">${t("on.h.log")}</button></span>`;
  $$("#hNote [data-hact]").forEach((b) => (b.onclick = () => hostAct(b.dataset.hact)));
  if (!S.hosting) $("#hLog").hidden = true;
  $$("#hNote [data-ip]").forEach((b) => (b.onclick = () => { copyText(b.dataset.ip); toast(t("on.copied")); }));
}
const isOwn = (addr) => { const h = String(addr).replace(/:27713$/, ""); return h === "localhost" || h === "127.0.0.1" || ((S.lan && S.lan.own) || []).includes(h); };
async function join(s, pw, page) {
  const name = $("#playerName").value.trim();
  if (!name && S.ini.online_anonym !== "1") { toast(t("toast.noName")); $("#playerName").focus(); return; }
  // 31 Dec 2026 (#60): the game started with any password and stood there offline without a word. Now the launcher asks the server first,
  // and it knows the password of the server that it started itself.
  if (s.pw && pw === undefined && (S.hosting || S.stale) && isOwn(s.addr) && (S.hostPw || S.ini.online_host_passwort)) pw = S.hostPw || S.ini.online_host_passwort;
  if (s.pw && pw === undefined) { $("#pwInp").value = S.ini.online_server === s.addr ? S.ini.online_passwort || "" : ""; $("#pwErr").textContent = ""; $("#pwDlg").classList.add("on"); $("#pwInp").focus(); join.pending = s; join.page = page; return; }
  if (s.pw) {
    pw = pw.trim();
    // only a wrong password stops the start. Full, another version or no answer: the game says that itself, and a check that
    // is wrong about those must never keep anybody out
    $("#pwErr").textContent = ""; $("#pwOk").disabled = true; toast(t("on.pw.wait"), 8000);
    let why = ""; try { why = await API.loginCheck(s.addr, name || "Player", pw); } catch (_) {}
    $("#pwOk").disabled = false;
    if (why === "password") {
      toast("", 1);
      join.pending = s; join.page = page; $("#pwInp").value = pw; $("#pwDlg").classList.add("on"); $("#pwInp").focus(); $("#pwInp").select();
      $("#pwErr").textContent = t("on.pw." + why); return;
    }
    $("#pwDlg").classList.remove("on");
  }
  S.ini.online_name = name; S.ini.online_server = s.addr; S.ini.online_passwort = s.pw ? pw : "";
  await persist(false);
  toast(t("toast.join", { s: s.name }));
  play(page);
}
async function toggleFav(addr) {
  const F = favs(); const i = F.indexOf(addr);
  if (i >= 0) F.splice(i, 1); else F.push(addr);
  S.ini.online_favoriten = F.join(",");
  await persist(false); renderOnline();
}
async function hostAct(what) {
  if (what === "log") { const el = $("#hLog"); el.hidden = !el.hidden; if (!el.hidden) try { el.textContent = (await API.hostLog()) || t("on.h.nolog"); } catch (_) {} return; }
  try { await API.hostKillStale(); } catch (_) {}
  S.stale = false; S.portBusy = false; S.hosting = false;
  if (what === "killstart") return toggleHost();
  toast(t("on.h.killed")); loadServers(true);
}
async function toggleHost() {
  try {
    if (S.hosting) { await API.hostStop(); S.hosting = false; setTimeout(() => loadServers(true), 400); }
    else {
      const max = Math.max(2, Math.min(16, parseInt($("#hMax").value, 10) || 16));
      // what was typed is kept for the next time
      S.ini.online_host_name = $("#hName").value.trim(); S.ini.online_host_passwort = $("#hPw").value.trim(); S.ini.online_host_max = String(max);
      persist(false);
      await API.hostStart({ name: $("#hName").value.trim() || "TS2 Server", password: $("#hPw").value.trim(), max, motd: "" });
      S.hosting = true; S.portBusy = false; S.stale = false; S.hostPw = $("#hPw").value.trim();
      if (!S.extra.includes("localhost")) S.extra.push("localhost");
      S.sel = "localhost";   // the own server is picked at once, the play buttons are right there
      setTimeout(loadServers, 800);
    }
  } catch (e) { if (String(e) === "PORT") S.portBusy = true; toast(String(e) === "PORT" ? t("on.h.port") : String(e), 6000); }
  renderOnline();
}

// ---------------- News ----------------
function fmtDate(d) { const x = new Date(d); return isNaN(x) ? d : x.toLocaleDateString(lang === "de" ? "de-DE" : "en-GB", { day: "2-digit", month: "short", year: "numeric" }); }
function plain(md) { return String(md || "").replace(/[#*`>_]/g, "").replace(/\[([^\]]+)\]\([^)]+\)/g, "$1").replace(/\s+/g, " ").trim(); }
function md(src) {
  const inline = (s) => esc(s).replace(/`([^`]+)`/g, "<code>$1</code>").replace(/\*\*([^*]+)\*\*/g, "<b>$1</b>")
    .replace(/\[([^\]]+)\]\((https?:\/\/[^)\s]+)\)/g, '<a data-url="$2">$1</a>');
  let out = "", ul = false;
  for (const raw of String(src || "").split(/\r?\n/)) {
    const l = raw.trim();
    if (/^[-*] /.test(l)) { if (!ul) { out += "<ul>"; ul = true; } out += `<li>${inline(l.slice(2))}</li>`; continue; }
    if (ul) { out += "</ul>"; ul = false; }
    if (!l) continue;
    if (/^#{1,6} /.test(l)) out += `<div class="h3" style="margin:12px 0 6px">${inline(l.replace(/^#+ /, ""))}</div>`;
    else if (/^<!--/.test(l) || /^\|/.test(l) || /^>/.test(l)) out += `<p>${inline(l.replace(/^[>|]\s?/, "").replace(/\|/g, " · "))}</p>`;
    else out += `<p>${inline(l)}</p>`;
  }
  return out + (ul ? "</ul>" : "");
}
async function loadNews() {
  const items = [];
  try { for (const n of JSON.parse(await API.fetchText(API.URLS.news))) items.push({ ...n, src: "news" }); } catch (_) {}
  try {
    const rel = JSON.parse(await API.fetchText(API.URLS.releases)).filter((r) => !r.draft);
    for (const r of rel) items.push({ date: r.published_at, title: r.name || r.tag_name, tag: "Release " + r.tag_name, body: r.body, url: r.html_url, src: "rel" });
    const latest = rel.find((r) => !r.prerelease);
    if (latest && !S.status.managed && cmpVer(latest.tag_name, S.status.version) > 0) S.update = latest.tag_name;
  } catch (_) {}
  items.sort((a, b) => new Date(b.date) - new Date(a.date));
  S.news = items; renderNews(); renderHome();
}
// 22 Dec 2026 (review): same order as the updater (main.rs ver_key): every part counts (1.6.6.1 > 1.6.6; only three were
// compared), a letter counts (1.6.6a > 1.6.6; "6a" was read as 6), a pre-release is older than its release.
function verKey(v) {
  const t = String(v).trim().replace(/^v/, ""), i = t.indexOf("-"), basis = i < 0 ? t : t.slice(0, i), vor = i < 0 ? null : t.slice(i + 1);
  const teil = (x) => { const m = /^(\d*)([a-z]?)/.exec(x); return (parseInt(m[1], 10) || 0) * 100 + (m[2] ? m[2].charCodeAt(0) - 96 : 0); };
  return [basis.split(".").map(teil), vor === null ? Infinity : teil(vor.replace(/^(dev|rc|beta)/, ""))];
}
function cmpVer(a, b) { const [A, av] = verKey(a), [B, bv] = verKey(b);
  for (let i = 0; i < Math.max(A.length, B.length); i++) if ((A[i] || 0) !== (B[i] || 0)) return (A[i] || 0) - (B[i] || 0);
  return av === bv ? 0 : av > bv ? 1 : -1; }
function renderNews() {
  const el = $("#newsList");
  if (!S.news.length) { el.innerHTML = `<div class="panel note">${t("news.offline")}</div>`; return; }
  el.innerHTML = S.news.map((n) => `<article class="panel item"><div class="when">${esc(fmtDate(n.date))} · ${esc(n.tag || "News")}</div>
      <h2>${esc(n.title)}</h2><div class="body">${md(n.body)}</div>
      ${n.url ? `<div class="more"><a class="link" data-url="${esc(n.url)}">${t("news.open")}</a></div>` : ""}</article>`).join("");
}

// ---------------- Einstellungen ----------------
const opt = (de, en) => (lang === "de" ? de : en);
function SETTINGS() {
  const win = S.status.platform === "windows";
  return {
    // Crystal Cut: restored content, presets, profiles (ported from the old launcher, 12 Dec)
    cc: [
      { type: "presets" },
      { k: "@cc_all", type: "tog", label: "s.cc.all" },
      ...CC_KEYS.map((k) => ({ k, type: "tog", label: "s.cc." + k })),
      { k: "leicht_plus", type: "tog", label: "s.lp" },
      { k: "fruehere_stimmen", type: "tog", label: "s.fs" },
      { k: "mapmaker_big_budget", type: "tog", label: "s.mmb" },
      { k: "mapmaker_gegner", type: "range", label: "s.mmg", min: 0, max: 1000, unit: "" },
      { type: "profiles" },
    ],
    gfx: [
      { k: "bildformat", type: "seg", label: "s.asp", opts: [["0", "16:9"], ["1", opt("Wie im Spiel", "As in game")], ["2", "4:3"], ["3", opt("Gestreckt", "Stretched")]] },
      { adv: true, k: "texturfilter", type: "seg", label: "s.filt", opts: [["0", opt("Pixelig", "Nearest")], ["1", opt("Bilinear", "Bilinear")], ["2", opt("Wie PS2", "As PS2")], ["3", opt("Ohne Sprites", "No sprites")]] },
      { adv: true, k: "anisotrop", type: "seg", label: "s.aniso", opts: [["0", opt("Aus", "Off")], ["2", "2x"], ["4", "4x"], ["8", "8x"], ["16", "16x"]] },
      { adv: true, k: "trilinear", type: "seg", label: "s.tri", opts: [["0", opt("An", "On")], ["1", opt("Wie PS2", "As PS2")]] },
      { k: "@fullscreen", type: "tog", label: "q.fs" }, { k: "vsync", type: "tog", label: "s.vsync" }, { adv: true, k: "hd_text", type: "tog", label: "s.hdtext" },
      // own GPU renderer: same keys as the game menu (Display -> Own renderer), applies on the next start
      ...([...[
        { adv: true, k: "kantenglaettung", type: "seg", label: "s.aa", opts: [["0", opt("Aus", "Off")], ["4", "4x"], ["8", "8x"]] },
        { adv: true, k: "fenster_hz", type: "seg", label: "s.hz", opts: [["60", opt("60 (wie PS2)", "60 (like PS2)")], ["120", "120"], ["144", "144"], ["165", "165"], ["240", "240"]] },
        { adv: true, k: "zwischenbilder", type: "seg", label: "s.zw", opts: [["0", opt("Aus", "Off")], ["1", opt("Interpolieren", "Interpolate")], ["2", opt("Extrapolieren", "Extrapolate")]] },
        { k: "@fsr", type: "seg", label: "s.fsr", opts: [["0", opt("Aus (schärfstes Bild)", "Off (sharpest picture)")], ["1", opt("An (mehr FPS, weicher)", "On (more FPS, softer)")]] },
        { k: "texturqualitaet", type: "seg", label: "s.texq", opts: [["0", opt("Original", "Original")], ["1", opt("Hoch (2x)", "High (2x)")], ["2", opt("Ultra (4x)", "Ultra (4x)")]] },
        // 17 Dec 2026: no Graphics API row (the own renderer runs on OpenGL until the new renderer has its Vulkan version)
        { k: "@ziel", type: "seg", label: "s.scale", opts: [["auto", opt("Auto (Bildschirm)", "Auto (screen)")], ["720", "720p"], ["1080", "1080p"], ["1440", "1440p"], ["2160", "4K"], ["ps2", opt("PS2 (1x)", "PS2 (1x)")]] },
      ]]),
    ],
    fx: [
      { k: "cas", type: "seg", label: "s.cas", opts: [["0", opt("Aus", "Off")], ["1", opt("An", "On")]] },
      { k: "cas_staerke", type: "range", label: "s.cass", min: 0, max: 100, unit: "%" },
      { k: "fxaa", type: "tog", label: "s.fxaa" },
      { k: "tv_shader", type: "seg", label: "s.tv", opts: [["0", opt("Kein", "None")], ["1", "Scanlines"], ["2", "Diagonal"], ["3", opt("Dreieck", "Triangular")], ["4", opt("Welle", "Wave")], ["5", "CRT"]] },
      { k: "farbe", type: "tog", label: "s.col" },
      { k: "helligkeit", type: "range", label: "s.colb", min: 1, max: 100, unit: "" },
      { k: "kontrast", type: "range", label: "s.colc", min: 1, max: 100, unit: "" },
      { k: "saettigung", type: "range", label: "s.cols", min: 1, max: 100, unit: "" },
      { k: "kamera_unschaerfe", type: "tog", label: "s.blur" },
      { k: "nachzieheffekt", type: "tog", label: "s.trail" },
      { k: "zielfernrohr", type: "seg", label: "s.scope", opts: [["0", "Original"], ["2", opt("Extra klar", "Extra clear")]] },
      // 23 Dec 2026 (code check): no "PS2 dithering" row: the own renderer (the only one) draws in 32 bits and has nothing to dither
      ...(win ? [] : [{ k: "effekte", type: "seg", label: "s.fx", opts: [["aus", opt("Aus", "Off")], ["klar", opt("Klar", "Clear")], ["filmisch", opt("Filmisch", "Cinematic")]] }]),
      { k: "treffer_toenung", type: "range", label: "s.tint", min: 0, max: 100, unit: "%" },
      { k: "lebensbogen", type: "range", label: "s.arc", min: 0, max: 100, unit: "%" },
      { k: "muendungsfeuer", type: "range", label: "s.muzzle", min: 0, max: 100, unit: "%" },
      { k: "explosionen", type: "range", label: "s.expl", min: 0, max: 100, unit: "%" },
      { k: "weiche_schnitte", type: "tog", label: "s.cuts" },
    ],
    audio: [
      { k: "lautstaerke", type: "range", label: "s.vol", min: 0, max: 200, unit: "%" },
      { k: "vibration", type: "tog", label: "s.rumble" },
      { k: "vibration_staerke", type: "range", label: "s.rumblep", min: 0, max: 100, unit: "%" },
    ],
    input: [
      { k: "maus_zielen", type: "tog", label: "s.mouse" },
      { k: "maus_empfindlichkeit", type: "range", label: "s.msens", min: 1, max: 100, div: 10, unit: "" },
      { k: "maus_invertiert", type: "tog", label: "s.minv", nosub: true },
      { k: "maus_zielmodus_dauer", type: "tog", label: "s.mmode" },
      { k: "fadenkreuz", type: "seg", label: "s.xhair", opts: [["0", opt("Kreuz", "Cross")], ["1", opt("Punkt", "Dot")], ["2", opt("Kreis", "Circle")], ["3", opt("Aus", "Off")]] },
      { k: "blickwinkel_max", type: "range", label: "s.pitch", min: 40, max: 85, unit: "°" },
      { k: "auto_ziel", type: "tog", label: "s.aaim" },
      { k: "ruhiges_fadenkreuz", type: "tog", label: "s.steady" },
      { k: "fadenkreuz_immer", type: "tog", label: "s.xalways" },
      { k: "pad_modern", type: "tog", label: "s.padm" },
      { k: "pad_tempo", type: "range", label: "s.pads", min: 20, max: 300, unit: " %" },
      { k: "maus_mit_pad", type: "tog", label: "s.mpad" },
      { k: "alles_frei", type: "tog", label: "s.unlock" },
      { k: "leben_unendlich", type: "tog", label: "s.chp" },
      { k: "ruestung_unendlich", type: "tog", label: "s.car" },
      { k: "munition_unendlich", type: "tog", label: "s.cam" },
      { k: "zoom_empfindlichkeit", type: "range", label: "s.zoom", min: 5, max: 200, unit: "%" },
      { type: "note", label: "s.keys" },
    ],
    // 23 Dec 2026 (code check): no Online+ tab: its two switches (impact effects, damage kick) did nothing since the effects were taken out (3 Dec)
    launch: [
      { k: "@widescreen", type: "tog", label: "q.ws" }, { k: "@fullscreen", type: "tog", label: "q.fs" }, { k: "@letterbox", type: "tog", label: "q.lb" },
      { k: "fps_anzeige", type: "tog", label: "q.fps" }, { k: "eingabeanzeige", type: "tog", label: "s.inp" },
      { k: "menue_taste", type: "seg", label: "s.mkey", opts: [["0", opt("Nur F1", "F1 only")], ["1", "ESC"], ["2", "F2"], ["3", "F3"], ["4", "F4"], ["5", "^ / `"]] },
      { k: "sprache", type: "seg", label: "s.lang", opts: [["-1", "Default"], ["0", "English"], ["1", "Deutsch"]] },
      ...(S.status.region === "PAL" ? [{ k: "@game_lang", type: "seg", label: "s.gamelang", opts: [["en", "English"], ["fr", "Français"], ["de", "Deutsch"], ["es", "Español"], ["it", "Italiano"]] }] : []),
      { k: "@editions", type: "seg", label: "ed.s", opts: [["original", "TS2"], ["onlineplus", "Online+"], ["both", opt("Beides", "Both")]] },
      ...(win ? [{ k: "@renderer", type: "seg", label: "s.renderer", opts: [["3", "Direct3D 11"], ["14", "Vulkan"]] }] : []),
      { type: "actions" },
    ],
  };
}
// 13 Dec (user test of rc2: "krumme Zahlen", blurry): one clean target resolution instead of scale x FSR stacked on top
// of each other (3x render x FSR 3x = 9x, then scaled down to the screen = soft picture). The own renderer draws in whole
// multiples of the PS2 picture (448 lines): the target picks the smallest multiple that covers it, FSR only on request
// (performance mode: one step lower, FSR 2x up).
const ZIEL_ZEILEN = { "720": 720, "1080": 1080, "1440": 1440, "2160": 2160 };
function zielStufe(z) {
  if (z === "ps2") return 1;
  const h = z === "auto" ? Math.round((window.screen && window.screen.height ? window.screen.height : 1080) * (window.devicePixelRatio || 1)) : (ZIEL_ZEILEN[z] || 1080);
  return Math.max(1, Math.min(4, Math.ceil(h / 448 - 0.05)));
}
function zielAnwenden() {
  const z = iv("ziel_aufloesung") || "auto", f = iv("fsr_leistung") === "1";
  const st = zielStufe(z);
  S.ini.eigene_aufloesung = String(f && st > 1 ? st - 1 : st);
  S.ini.fsr = f && st > 1 ? "2" : "0";
  // 28 Dec 2026 (GitHub #66: "Original" chosen, the game still drew 3x): the file has two resolution keys and the renderer takes the
  // higher one. The game's own menu writes both, the launcher wrote only this one, so a lower choice here did nothing. 9 = not set.
  S.ini.aufloesung = "9";
}
const CC_KEYS = ["more_arcade_maps", "planet_x_arcade", "chicago_spawns", "more_characters", "restored_names", "more_modes", "thief_teams", "virus_until_all", "skating", "gothic_tileset", "deagle_texture", "story_enemies", "mapmaker_story_coop"];
const getV = (k) => (k === "@ziel" ? (iv("ziel_aufloesung") || "auto") : k === "@fsr" ? (iv("fsr_leistung") === "1" ? "1" : "0") : k === "@cc_all" ? (CC_KEYS.every((x) => iv(x) === "1") ? "1" : "0") : k === "@widescreen" ? wideOn() : k[0] === "@" ? S.start[k.slice(1)] : iv(k));
// Crystal Cut presets: the same five as in the game menu; each changes only the settings it is about (old launcher, 12 Dec)
function ccPreset(n) {
  const set = (o) => { for (const [k, v] of Object.entries(o)) S.ini[k] = String(v); };
  if (n === 0) { for (const k of CC_KEYS) S.ini[k] = "1"; set({ leicht_plus: 1, fruehere_stimmen: 1 }); }
  if (n === 1) { for (const k of CC_KEYS) S.ini[k] = "0"; set({ leicht_plus: 0, fruehere_stimmen: 0, mapmaker_gegner: 0, alles_frei: 0, nachzieheffekt: 1, kamera_unschaerfe: 1, treffer_toenung: 100, lebensbogen: 100, muendungsfeuer: 100, explosionen: 100, weiche_schnitte: 0 }); }
  if (n === 2) set({ ziel_aufloesung: "auto", fsr_leistung: 0, fxaa: 0, cas: 1, cas_staerke: 25, anisotrop: 4, tv_shader: 0, effekte: "aus", vsync: 1, bildformat: 0 });
  if (n === 3) set({ ziel_aufloesung: "ps2", fsr_leistung: 0, fxaa: 0, cas: 0, anisotrop: 0, tv_shader: 0, effekte: "aus" });
  if (n === 4) set({ treffer_toenung: 0, lebensbogen: 0, muendungsfeuer: 25, explosionen: 30, weiche_schnitte: 1, nachzieheffekt: 0, kamera_unschaerfe: 0, vibration_staerke: 40 });
  zielAnwenden(); dirty(); renderSettings();
}
async function loadProfiles() { try { S.profiles = await API.profileList(); } catch (_) { S.profiles = []; } }
async function profileAction(act, n) {
  try {
    if (act === "save") { const name = ($("#profName").value || "").trim(); if (!name) return; await persist(false); await API.profileSave(name); toast(t("toast.prof")); }
    if (act === "load") { await API.profileLoad(n); const r = await API.settingsLoad(); S.ini = iniNorm(r.ini); zielAbgleich(); S.saved = JSON.stringify([S.ini, S.start]); toast(t("toast.profl")); }
    if (act === "del") await API.profileDelete(n);
  } catch (e) { toast(String(e)); }
  await loadProfiles(); renderSettings(); dirty();
}
const isOn = (k) => { const v = getV(k); return v === true || v === "1" || v === "true"; };
function setV(k, v) {
  if (k === "@cc_all") { for (const x of CC_KEYS) S.ini[x] = v ? "1" : "0"; dirty(); return; }
  if (k === "@ziel") { S.ini.ziel_aufloesung = String(v); zielAnwenden(); dirty(); return; }
  if (k === "@fsr") { S.ini.fsr_leistung = String(v) === "1" ? "1" : "0"; zielAnwenden(); dirty(); return; }
  if (k === "@widescreen") { setWide(v); dirty(); return; }
  if (k[0] === "@") { const n = k.slice(1); S.start[n] = typeof DEF_START[n] === "boolean" ? !!v : v; if (n === "fullscreen") S.ini.vollbild = v ? "1" : "0"; }
  else S.ini[k] = typeof v === "boolean" ? (v ? "1" : "0") : String(v);   // toggles: the settings file uses 1/0 ("true" was read as off)
  dirty();
}
function dirty() { $("#saveMsg").textContent = JSON.stringify([S.ini, S.start]) !== S.saved ? t("set.unsaved") : ""; }
const PRESETS = [
  { id: "remaster", t: ["REMASTER", "REMASTER"], u: ["volle Auflösung, scharf", "full resolution, sharp"], v: { ziel_aufloesung: "auto", fsr_leistung: "0", texturqualitaet: "2", cas: "1", cas_staerke: "25", fxaa: "0", tv_shader: "0", anisotrop: "16", texturfilter: "2" } },
  { id: "p1440", t: ["1440P LEISTUNG", "1440P PERFORMANCE"], u: ["1440p mit FSR, Deck und Laptop", "1440p with FSR, Deck and laptop"], v: { ziel_aufloesung: "1440", fsr_leistung: "1", texturqualitaet: "1", cas: "0", fxaa: "0", tv_shader: "0", anisotrop: "4" } },
  { id: "orig", t: ["ORIGINAL", "ORIGINAL"], u: ["wie auf der PS2", "like on the PS2"], v: { ziel_aufloesung: "ps2", fsr_leistung: "0", texturqualitaet: "0", cas: "0", fxaa: "0", tv_shader: "5", anisotrop: "0", bildformat: "2" } },
  { id: "weak", t: ["SCHWACHER PC", "WEAK PC"], u: ["720p, keine Filter", "720p, no filters"], v: { ziel_aufloesung: "720", fsr_leistung: "0", texturqualitaet: "1", cas: "0", fxaa: "0", tv_shader: "0", anisotrop: "0" } },
];
const presetOn = (p) => Object.entries(p.v).every(([k, v]) => String(iv(k)) === v);
function applyPreset(id) { const p = PRESETS.find((x) => x.id === id); if (!p) return; for (const [k, v] of Object.entries(p.v)) setV(k, v); zielAnwenden(); dirty(); renderSettings(); }
function renderSettings() {
  const tabs = [["cc", "tab.cc"], ["gfx", "tab.gfx"], ["fx", "tab.fx"], ["input", "tab.input"], ["audio", "tab.audio"], ["launch", "tab.launch"]];
  $("#setTabs").innerHTML = tabs.map(([id, k]) => `<button data-tab="${id}" class="${S.setTab === id ? "on" : ""}">${t(k)}</button>`).join("");
  $("#setTitle").textContent = t(tabs.find((x) => x[0] === S.setTab)[1]);
  const list = SETTINGS()[S.setTab];
  const de = lang === "de" ? 0 : 1;
  let html = "";
  if (S.setTab === "gfx") html += `<div class="cards">${PRESETS.map((p) => `<button class="card${presetOn(p) ? " on" : ""}" data-preset="${p.id}"><b>${p.t[de]}</b><small>${p.u[de]}</small></button>`).join("")}</div>`;
  const prio = ["@ziel", "texturqualitaet", "@fsr", "bildformat"];
  const main = list.filter((f) => !f.adv).sort((x, y) => (prio.indexOf(x.k) + 1 || 99) - (prio.indexOf(y.k) + 1 || 99));
  const adv = list.filter((f) => f.adv);
  html += `<div class="rows">${main.map(field).join("")}</div>`;
  if (adv.length) html += `<details class="adv"${S.advOpen ? " open" : ""}><summary>${t("set.adv")}</summary><div class="rows">${adv.map(field).join("")}</div></details>`;
  $("#setBody").innerHTML = html;
  $$("#setBody input[type=range]").forEach(paintRange);
  const d = $("#setBody details.adv"); if (d) d.addEventListener("toggle", () => (S.advOpen = d.open));
}
const subOf = (f) => (L[lang][f.label + ".s"] && !f.nosub ? `<small class="note">${t(f.label + ".s")}</small>` : "");
function field(f) {
  if (f.type === "presets") return `<div class="field"><div class="lab"><span>${t("s.cc.pre")}</span></div><small class="note">${t("s.cc.pre.s")}</small>
      <div class="seg" style="margin-top:10px;flex-wrap:wrap">${[0, 1, 2, 3, 4].map((n) => `<button data-ccpreset="${n}">${t("s.cc.p" + n)}</button>`).join("")}</div></div>`;
  if (f.type === "profiles") return `<div class="field"><div class="lab"><span>${t("s.prof")}</span></div><small class="note">${t("s.prof.s")}</small>
      <div class="seg" style="margin-top:10px"><input id="profName" placeholder="${t("s.prof.name")}" maxlength="40" style="flex:1;min-width:0"><button data-prof="save">${t("s.prof.save")}</button></div>
      ${(S.profiles || []).length ? S.profiles.map((n) => `<div class="seg" style="margin-top:6px"><span style="flex:1;align-self:center">${esc(n)}</span><button data-prof="load" data-n="${esc(n)}">${t("s.prof.load")}</button><button data-prof="del" data-n="${esc(n)}">${t("s.prof.del")}</button></div>`).join("") : `<small class="note">${t("s.prof.none")}</small>`}</div>`;
  if (f.type === "note") return `<p class="note">${t(f.label)}</p>`;
  if (f.type === "actions") return `<div class="field"><div class="lab"><span>${t("s.setupAgain")}</span></div><small class="note">${t("s.setupAgain.s")}</small>
      <div class="seg" style="margin-top:10px"><button data-act="setup">${t("s.setupAgain")}</button>${S.status.platform !== "windows" ? `<button data-act="shortcut">${t("s.shortcut")}</button>` : ""}
      <button data-act="folder">${t("s.folder")}</button><button data-act="config">${t("s.cfg")}</button><button data-act="log">${t("s.log")}</button><button data-act="report" class="on">${t("s.report")}</button></div></div>`;
  if (f.type === "tog") { const sub = L[lang][f.label + ".s"] && !f.nosub ? `<small>${t(f.label + ".s")}</small>` : "";
    return `<div class="tog ${isOn(f.k) ? "on" : ""}" data-k="${f.k}"><span class="t">${t(f.label)}${sub}</span><span class="sw"></span></div>`; }
  if (f.type === "seg") { const v = String(getV(f.k));
    const hint = f.k === "fenster_hz" && +v > 60 && !(+getV("zwischenbilder") > 0) ? `<small class="note">${t("s.hz.off")}</small>` : "";   // stored by an older version
    return `<div class="field"><div class="lab"><span>${t(f.label)}</span></div>${subOf(f)}${hint}<div class="seg" data-k="${f.k}">${f.opts.map(([a, b]) => `<button data-v="${a}" class="${a === v ? "on" : ""}">${esc(b)}</button>`).join("")}</div></div>`; }
  if (f.type === "range") { const v = parseInt(getV(f.k), 10) || 0;
    return `<div class="field"><div class="lab"><span>${t(f.label)}</span></div>${subOf(f)}<div class="range"><input type="range" min="${f.min}" max="${f.max}" value="${v}" data-k="${f.k}" data-div="${f.div || 1}" data-unit="${f.unit}"><output>${fmtR(v, f.div || 1, f.unit)}</output></div></div>`; }
  return "";
}
const fmtR = (v, d, u) => (d > 1 ? (v / d).toFixed(1) : v) + u;
function paintRange(r) { r.style.setProperty("--p", ((r.value - r.min) / (r.max - r.min)) * 100 + "%"); }

async function persist(showToast = true) {
  try {
    await API.settingsSave(S.ini, S.start);
    S.saved = JSON.stringify([S.ini, S.start]); dirty();
    if (showToast) { toast(t("toast.saved")); $("#saveMsg").textContent = t("set.saved"); }
  } catch (e) { toast(String(e)); }
}

// ---------------- Laden / Ereignisse ----------------
async function refreshStatus() { try { S.status = await API.status(); } catch (e) { toast(String(e)); } renderHome(); }
function renderAll() { renderHome(); renderOnline(); renderNews(); renderSettings(); }

function wire() {
  document.addEventListener("click", (e) => {
    const g = e.target.closest("[data-go]"); if (g) { go(g.dataset.go); return; }
    const u = e.target.closest("[data-url]"); if (u) { API.openUrl(u.dataset.url); return; }
    const nb = e.target.closest("#nav button[data-view]"); if (nb) { go(nb.dataset.view); return; }
    const q = e.target.closest("#quick .tog"); if (q) { quickToggle(q.dataset.q); return; }
    const ed = e.target.closest("#edSwitch [data-edsel]"); if (ed) { S.start.edition = ed.dataset.edsel; persist(false); renderHome(); return; }
    const ms = e.target.closest("[data-srv]"); if (ms) { S.sel = ms.dataset.srv; go("online"); renderOnline(); return; }
    const fav = e.target.closest("[data-fav]"); if (fav) { e.stopPropagation(); toggleFav(fav.dataset.fav); return; }
    const row = e.target.closest("#srvBody tr[data-addr]"); if (row) { S.sel = row.dataset.addr; renderOnline(); return; }
    const th = e.target.closest("th[data-s]"); if (th) { S.sort = { k: th.dataset.s, d: S.sort.k === th.dataset.s ? -S.sort.d : th.dataset.s === "ping" || th.dataset.s === "name" ? 1 : -1 }; renderOnline(); return; }
    const fb = e.target.closest("#srvFilt button"); if (fb) { const f = fb.dataset.f; S.filt.has(f) ? S.filt.delete(f) : S.filt.add(f); renderOnline(); return; }
    const tb = e.target.closest("#setTabs button"); if (tb) { S.setTab = tb.dataset.tab; renderSettings(); $("#v-settings").scrollTop = 0; return; }
    const pr = e.target.closest("#setBody [data-preset]"); if (pr) { applyPreset(pr.dataset.preset); return; }
    const cp = e.target.closest("#setBody [data-ccpreset]"); if (cp) { ccPreset(parseInt(cp.dataset.ccpreset, 10)); return; }
    const pf = e.target.closest("#setBody [data-prof]"); if (pf) { profileAction(pf.dataset.prof, pf.dataset.n); return; }
    const tg = e.target.closest("#setBody .tog"); if (tg) { setV(tg.dataset.k, !isOn(tg.dataset.k)); renderSettings(); return; }
    const sg = e.target.closest("#setBody .seg[data-k] button"); if (sg) { const k = sg.parentElement.dataset.k; setV(k, sg.dataset.v);
      // 23 Dec 2026 (user: 240 chosen, still 60): more than 60 pictures only exist with in-between frames, so the two rows follow each other
      if (k === "fenster_hz" && +sg.dataset.v > 60 && !(+getV("zwischenbilder") > 0)) setV("zwischenbilder", "1");
      if (k === "zwischenbilder" && !(+sg.dataset.v > 0)) setV("fenster_hz", "60");
      if (k === "sprache") { lang = detectLang(); applyLang(); } else renderSettings(); return; }
    const ac = e.target.closest("[data-act]"); if (ac) { const a = ac.dataset.act; if (a === "setup") openSetup(); else if (a === "report") problem({ kind: "other", title: t("pr.other"), en: "Problem" });
      else if (a === "problem") { if (S.problem) { PR = S.problem; PR.sent = ""; renderProblem(); dialog("prob"); } } else if (a === "updnow") autoUpdate(true); else if (a === "shortcut") API.shortcut().then(() => toast("✓")); else API.open(a); }
  });
  document.addEventListener("input", (e) => {
    const r = e.target.closest("#setBody input[type=range]");
    if (r) { paintRange(r); r.nextElementSibling.textContent = fmtR(+r.value, +r.dataset.div, r.dataset.unit); setV(r.dataset.k, r.value); }
    if (e.target.id === "srvSearch") renderOnline();
  });
  $("#playBtn").onclick = play;
  $("#srvRefresh").onclick = () => loadServers();
  // 31 Dec 2026: a direct address stays in the list after a restart (it was gone with the launcher), ✕ takes it out again
  $("#srvAdd").onclick = () => { const a = $("#srvDirect").value.trim().replace(/[,\s]/g, ""); if (!a) return; const D = directs(); if (!D.includes(a)) { D.push(a); S.ini.online_direkt = D.join(","); persist(false); } S.sel = a; $("#srvDirect").value = ""; loadServers(); };
  $("#srvBody").addEventListener("click", (e) => { const b = e.target.closest("[data-rm]"); if (!b) return; e.stopPropagation(); S.ini.online_direkt = directs().filter((x) => x !== b.dataset.rm).join(","); S.servers = S.servers.filter((x) => x.addr !== b.dataset.rm); if (S.sel === b.dataset.rm) S.sel = ""; persist(false); renderOnline(); }, true);
  $("#hKeep").addEventListener("change", (e) => { S.ini.online_host_bleibt = e.target.checked ? "1" : "0"; persist(false); API.hostKeep(e.target.checked).catch(() => {}); });
  // the list keeps itself fresh while the page is open (LAN servers showed up only after "Refresh")
  setInterval(() => { if ($("#v-online").classList.contains("on") && !$(".overlay.on") && !document.hidden && document.activeElement !== $("#srvDirect")) loadServers(true); }, 15000);
  $("#srvDirect").addEventListener("keydown", (e) => e.key === "Enter" && $("#srvAdd").click());
  $("#playerName").addEventListener("change", (e) => { S.ini.online_name = e.target.value.trim(); persist(false); });
  $("#anonym").addEventListener("change", (e) => { S.ini.online_anonym = e.target.checked ? "1" : "0"; persist(false); });
  $("#hBtn").onclick = toggleHost;
  $("#pwOk").onclick = () => { join(join.pending, $("#pwInp").value, join.page); };
  $("#pwCancel").onclick = () => $("#pwDlg").classList.remove("on");
  $("#pwInp").addEventListener("keydown", (e) => e.key === "Enter" && !$("#pwOk").disabled && $("#pwOk").click());
  $("#setSave").onclick = () => persist(true);
  $("#setReset").onclick = () => { const keep = ["online_name", "online_server", "online_passwort", "online_favoriten", "online_direkt", "online_host_name", "online_host_passwort", "online_host_max", "online_host_bleibt", "sprache", "texturpakete"];
    for (const k of Object.keys(DEF)) if (!keep.includes(k)) S.ini[k] = DEF[k]; S.start = { ...DEF_START, renderer: S.start.renderer, editions: S.start.editions, edition: S.start.edition }; renderSettings(); dirty(); };
  $("#langBtn").onclick = () => { lang = lang === "de" ? "en" : "de"; S.ini.sprache = lang === "de" ? "1" : "0"; persist(false); applyLang(); };
  $("#wMin").onclick = () => API.minimize(); $("#wClose").onclick = () => API.close();
  document.addEventListener("keydown", (e) => {
    if (e.target.closest("input")) return;
    if (e.key === "Enter" && $("#v-home").classList.contains("on") && !$(".overlay.on")) play();
    if (e.key === "Escape") $$(".overlay.on").forEach((o) => (o.id !== "setup" || PR) && o.classList.remove("on"));
    // arrow keys move between the buttons of an open window (Steam Deck: D-pad as arrow keys)
    const ov = $(".overlay.on");
    if (ov && /^Arrow/.test(e.key)) { const b = $$("button:not(:disabled), summary, .edc", ov), i = b.indexOf(document.activeElement); if (b.length) { b[(i + (/Right|Down/.test(e.key) ? 1 : -1) + b.length) % b.length].focus(); e.preventDefault(); } }
  });
  API.on("setup", setupEvent);
  API.on("game", (g) => {
    S.running = g.state === "running"; clearInterval(S.runTimer);
    if (S.running) { S.runT0 = Date.now(); S.problem = null; P.last = null; P.failed = ""; S.runTimer = setInterval(renderHome, 1000); } else S.runT0 = 0;
    renderHome();
    if (g.state !== "exited") return;
    nachSpielNeuLaden();
    // 4, 5, 6: the start script has said why; 130, 137, 143: ended from outside (Ctrl+C, task manager, shutdown)
    if (!g.code || g.own || [130, 137, 143].includes(g.code)) return;
    problem({ kind: "game", not_started: g.not_started, title: t(g.not_started ? "nostart.t" : g.secs < 20 ? "pr.quick" : "pr.game"), en: g.not_started ? L.en["nostart.t"] : g.secs < 20 ? L.en["pr.quick"] : L.en["pr.game"],
      code: g.code, secs: g.secs, msg: g.not_started ? (g.tail || "").split("\n").filter((l) => !/^\[launcher\] the game did not start/.test(l)).slice(0, 3).join("\n") : "", log: g.tail, retry: play });
  });
}

// ---------------- Automatische Updates ----------------
// Normal updates install by themselves on start (only changed files, checked by hash, saves backed up first).
// Updates that need a new setup ("critical") ask first. After a "rebuild" update the game is linked again with the
// disc image remembered from the last setup.
// 31 Dec 2026 (#71): by hand too ("Check for updates" under the play button, or a click on the update message). By hand it always
// asks before it installs and always answers, also when there is nothing new.
function updateDialog(u) {
  const mb = u.bytes ? ` (${Math.max(1, Math.round(u.bytes / 1048576))} MB)` : "";
  $("#setupBox").innerHTML = `<h3>${t("news.update")}</h3><p>${esc(t(u.critical ? "upd.crit" : u.rebuild ? "upd.askbuild" : "upd.ask", { v: u.version }) + mb)}</p>${u.notes ? `<div class="body">${md(u.notes)}</div>` : ""}
    <div style="display:flex;gap:10px;justify-content:flex-end;margin-top:14px"><button class="btn ghost" id="updLater">${t("upd.later")}</button><button class="btn hot" id="updNow">${t("upd.now")}</button></div>`;
  dialog("");
  $("#updLater").onclick = () => $("#setup").classList.remove("on");
  $("#updNow").onclick = () => { $("#setup").classList.remove("on"); if (!S.running && !P.active && !S.updating) installUpdate(u); };
}
async function autoUpdate(byHand) {
  if (byHand) {
    if (S.updating) return toast(t("upd.run"));
    if (S.running) return toast(t("upd.running"));
    if (P.active) return toast(t("su.run"));
  }
  if (S.checking) { S.askAfter = S.askAfter || !!byHand; return; }   // the check at the start still runs: it asks when it is done
  S.checking = true; S.askAfter = !!byHand; renderHome();
  let u; try { u = await API.updateCheck(); } catch (e) { u = { error: String(e) }; }
  const ask = S.askAfter; S.checking = false; S.askAfter = false;
  S.updErr = (u && u.error) || "";
  if (u && u.available) S.update = "v" + u.version; else if (u && !u.error) S.update = "";
  renderHome();
  if (ask && !(u && u.available)) { toast(S.updErr ? t("upd.nocheck") : t("upd.none", { v: S.status.version }), 4000); return; }
  if (!u || !u.available || S.running || P.active) return;
  if (u.critical || ask) return updateDialog(u);
  installUpdate(u);
}
let UPDINFO = null;
function installUpdate(u) {
  // 22 Dec 2026 (review): Play / Setup wait while files are replaced. 30 Dec 2026: the steps are on the start page like those of the setup.
  UPDINFO = u; S.updating = true; begin("update");
  if (!installUpdate.on) { installUpdate.on = true; API.on("update", updateEvent); }
  API.updateInstall().catch((er) => updateEvent({ kind: "error", value: String(er) }));
}
async function updateEvent(e) {
  const u = UPDINFO;
  if (e.kind === "pct") P.pct = Math.max(0, Math.min(100, parseInt(e.value, 10) || 0));
  else if (e.kind === "step") step(t("us." + e.value));
  else if (e.kind === "bytes") { const [a, b] = String(e.value).split("/").map((x) => (+x / 1048576)); P.bytes = `${a.toFixed(0)} / ${b.toFixed(0)} MB`; }
  else if (e.kind === "error") {
    finish(false); S.updating = false; P.failed = t("pr.update");
    problem({ kind: "update", title: t("pr.update"), en: L.en["pr.update"] + " (" + u.version + ")", step: P.step, secs: P.secs, msg: e.value, retry: () => installUpdate(u) });
  } else if (e.kind === "done") {
    finish(true); S.updating = false; P.last = t("act.done.update", { v: u.version, t: mmss(P.secs) });
    S.update = ""; await refreshStatus();
    const flags = String(e.value || ""), rebuild = flags.includes("rebuild") || (S.status.ready && S.status.stale);
    if (rebuild) {
      const iso = await API.lastIso();
      S.restartNachSetup = flags.includes("restart");
      if (iso) startSetup(iso); else openSetup();
    } else if (flags.includes("restart")) { toast(t("upd.restart"), 3000); setTimeout(() => API.restart(), 2500); }
  }
  renderHome();
}

// 22 Dec 2026 (review): the game menu can change the render scale too (Display -> Internal resolution). The launcher kept
// showing its stored target ("Auto") although the file said 1x. When the stored target no longer gives the scale in the
// file, the target follows the file, so the launcher shows what the game really uses and a save does not change it.
// 23 Dec 2026 (code check): without a stored target (the game's own menu writes the file without it) the target is derived in
// ONE place, at the start and after every game. Before, only the start did it: after a game the launcher showed "Auto" while
// the file held a fixed step, and FSR chosen in the game menu was switched off at the next launcher start.
// (FSR 3x and more is the old stacking of 12 Dec: off, as before.)
const stufeZiel = (n) => (n <= 1 ? "ps2" : n === 2 ? "720" : n === 3 ? "1080" : "1440");
function zielHerleiten() {
  const ist = Math.max(1, Math.min(4, parseInt(S.ini.eigene_aufloesung || "2", 10) || 2)), perf = String(S.ini.fsr || "0") === "2" && ist <= 3;
  S.ini.ziel_aufloesung = stufeZiel(perf ? ist + 1 : ist); S.ini.fsr_leistung = perf ? "1" : "0"; zielAnwenden();
}
function zielAbgleich() {
  // both resolution keys in the file (see zielAnwenden): what the game really draws is the higher one, so that is what the launcher shows
  const zwei = parseInt(S.ini.aufloesung, 10);
  if (zwei >= 1 && zwei <= 4) { if (zwei > (parseInt(S.ini.eigene_aufloesung, 10) || 0)) S.ini.eigene_aufloesung = String(zwei); S.ini.aufloesung = "9"; }
  if (!S.ini.ziel_aufloesung) { zielHerleiten(); return; }
  if (!S.ini.eigene_aufloesung) return;
  const ist = parseInt(S.ini.eigene_aufloesung, 10) || 1, fsrIst = parseInt(S.ini.fsr || "0", 10) >= 2;
  const f = iv("fsr_leistung") === "1", st = zielStufe(iv("ziel_aufloesung"));
  const soll = f && st > 1 ? st - 1 : st, fsrSoll = f && st > 1;
  if (soll === ist && fsrSoll === fsrIst) return;
  const ziel = fsrIst ? ist + 1 : ist;
  S.ini.ziel_aufloesung = stufeZiel(ziel);
  S.ini.fsr_leistung = fsrIst ? "1" : "0";
}
const iniNorm = (m) => { const o = m || {}; for (const k of Object.keys(o)) { if (o[k] === "true") o[k] = "1"; else if (o[k] === "false") o[k] = "0"; }
  if (o.zielfernrohr === "1") o.zielfernrohr = "0";   // 23 Dec 2026: step 1 of the sniper scope is gone in the game (it draws the original)
  return o; };
// 22 Dec 2026 (review): the launcher read the settings once at its start and wrote ALL of them back on every save and on
// every Play. Anything changed in the game menu (ESC/F1) while the launcher stayed open was silently overwritten with the
// launcher's old values on the next Play. After the game ends the file is read again; only what the player changed in the
// launcher and has not saved yet is kept on top of it.
async function nachSpielNeuLaden() {
  try {
    const r = await API.settingsLoad(); const datei = iniNorm(r.ini);
    let alt = {}; try { alt = JSON.parse(S.saved)[0] || {}; } catch (e) { alt = {}; }
    const offen = {}; for (const k of Object.keys(S.ini)) if (S.ini[k] !== alt[k]) offen[k] = S.ini[k];
    S.ini = datei; zielAbgleich();
    S.saved = JSON.stringify([S.ini, S.start]);
    Object.assign(S.ini, offen);
    if ($("#playerName")) $("#playerName").value = S.ini.online_name || "";
    if ($("#anonym")) $("#anonym").checked = S.ini.online_anonym === "1";
    renderSettings(); dirty();
  } catch (e) { /* the old values stay */ }
}
(async function init() {
  wire();
  try { const r = await API.settingsLoad(); S.ini = iniNorm(r.ini); S.start = { ...DEF_START, ...(r.start || {}) }; } catch (e) { S.start = { ...DEF_START }; }
  $("#hName").value = S.ini.online_host_name || ""; $("#hPw").value = S.ini.online_host_passwort || ""; if (S.ini.online_host_max) $("#hMax").value = S.ini.online_host_max;
  $("#hKeep").checked = S.ini.online_host_bleibt === "1"; API.hostKeep($("#hKeep").checked).catch(() => {});
  zielAbgleich();
  await loadProfiles();   // ported from the old launcher (12 Dec)
  S.saved = JSON.stringify([S.ini, S.start]);
  $("#playerName").value = S.ini.online_name || "";
  $("#anonym").checked = S.ini.online_anonym === "1";
  lang = detectLang();
  try { S.hosting = await API.hostRunning(); } catch (_) {}
  await refreshStatus();
  applyLang();
  loadNews();
  loadServers();
  setTimeout(autoUpdate, 1500);
})();

// ---- background slideshow (own 4x pictures in img/bg/, list in img/bg/list.json; falls back to img/bg.jpg) ----
(function bgShow() {
  const layers = document.querySelectorAll("#bg .bgl"); if (!layers.length) return;
  let list = ["img/bg.jpg"], i = 0, cur = 0;
  const show = (src) => { const nxt = layers[1 - cur]; const im = new Image(); im.onload = () => { nxt.style.backgroundImage = `url("${src}")`; nxt.classList.add("on"); layers[cur].classList.remove("on"); cur = 1 - cur; }; im.src = src; };
  layers[0].style.backgroundImage = 'url("img/bg.jpg")';
  fetch("img/bg/list.json").then((r) => r.json()).then((l) => { if (Array.isArray(l) && l.length) { list = l.map((n) => "img/bg/" + n); i = 0; show(list[0]); setInterval(() => { i = (i + 1) % list.length; show(list[i]); }, 12000); } }).catch(() => {});
})();
