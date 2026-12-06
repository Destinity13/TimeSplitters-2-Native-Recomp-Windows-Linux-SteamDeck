// TS2 Native Recomp Launcher - Oberfläche
"use strict";
const $ = (s, r = document) => r.querySelector(s);
const $$ = (s, r = document) => [...r.querySelectorAll(s)];
const esc = (s) => String(s ?? "").replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));

// ---------------- Texte ----------------
const L = {
  de: {
    "nav.play": "Start", "play.sub": "Spiel ist aktuell", "setup.sub": "Disc-Abbild wählen", "stat.srv": "Server",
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
    "on.title": "Online", "on.sub": "Gateway wählen, Spiel aussuchen, losspielen. Der offizielle EU-Gateway ist schon drin, jeder kann auch ein eigenes Gateway hosten.",
    "on.search": "Server suchen …", "on.f.free": "Freie Plätze", "on.f.open": "Ohne Passwort", "on.f.fav": "Favoriten", "on.refresh": "Aktualisieren",
    "on.c.name": "Gateway", "on.c.players": "Spieler", "on.c.ping": "Ping",
    "on.direct": "Direkte Adresse (host oder host:port)", "on.add": "Hinzufügen", "on.official": "OFFIZIELL", "on.online": "online", "on.game": "Spiel", "on.games": "Spiele", "on.gateway": "Gateway", "on.gamesHere": "Spiele auf diesem Gateway",
    "on.noGames": "Gerade kein Spiel offen. Erstell im Spiel eins: Online+ → Server Browser → Create Game.", "on.playOnline": "Online spielen", "on.playNote": "Das Spiel öffnet nach deinem Profil direkt den Server Browser. Join-Knöpfe treten dem Spiel sofort bei.",
    "on.you": "Dein Spielername", "on.name": "Name (max. 15 Zeichen)", "on.nameNote": "So sehen dich die anderen in der Lobby.",
    "on.pick": "Wähle links einen Server aus.", "on.join": "Beitreten", "on.joinPlay": "Beitreten & Spielen",
    "on.how1": "Spiel startet und verbindet sich mit dem Server", "on.how2": "Im Spiel: Arcade → Network", "on.how3": "Join Game (Beitreten) oder Start Game (selbst hosten)",
    "on.offline": "Nicht erreichbar", "on.full": "Voll", "on.pwTitle": "Server-Passwort",
    "on.host": "Eigenes Gateway hosten", "on.h.name": "Servername", "on.h.pw": "Passwort (optional)",
    "on.h.start": "Gateway starten", "on.h.stop": "Gateway stoppen", "on.h.note": "Port 27713 TCP+UDP im Router freigeben, damit Freunde von außen beitreten können.",
    "on.h.running": "Dein Server läuft auf Port 27713.", "on.loading": "Server werden abgefragt …", "on.empty": "Keine Server gefunden.",
    "news.title": "News", "news.sub": "Updates, Releases und Ankündigungen direkt aus dem Projekt.", "news.offline": "News konnten nicht geladen werden (offline?).",
    "news.open": "Auf GitHub ansehen", "dc.title": "Dem Community-Server beitreten", "news.update": "Update verfügbar", "news.latest": "Neueste Meldung", "upd.run": "Update wird installiert …", "upd.done": "Update auf {v} installiert. Spielstände wurden vorher gesichert.", "upd.fail": "Update fehlgeschlagen: {e} – nichts wurde verändert.",
    "upd.crit": "Großes Update {v}: Das Spiel muss neu eingerichtet werden (dauert ein paar Minuten). Spielstände bleiben erhalten und werden vorher gesichert.", "upd.now": "Jetzt aktualisieren", "upd.later": "Später",
    "upd.rebuild": "Update installiert – das Spiel wird jetzt neu verknüpft …", "upd.restart": "Launcher wurde aktualisiert und startet neu …",
    "upd.title": "Neues Update verfügbar", "upd.ask": "Version {v} ist da ({mb}). Du kannst jetzt aktualisieren oder erst mit deiner aktuellen Version spielen.", "upd.playOld": "Ohne Update spielen", "upd.install": "Jetzt updaten",
    "upd.btn": "Update", "upd.btnSub": "{v} verfügbar", "upd.head": "Update auf {v} wird installiert …", "upd.s.backup": "Spielstände sichern", "upd.s.download": "Herunterladen", "upd.s.install": "Installieren",
    "upd.dl": "Heruntergeladen", "upd.speed": "Tempo", "upd.finTitle": "Fertig!", "upd.fin": "Version {v} ist installiert. Du kannst starten, viel Spaß!", "upd.notes": "Was ist neu", "upd.stale": "Nach dem Update muss das Spiel einmal neu verknüpft werden. Das dauert ein paar Minuten, deine Spielstände bleiben erhalten.", "upd.relink": "Jetzt verknüpfen", "upd.staleTitle": "Noch ein Schritt",
    "upd.s.verify": "Dateien prüfen", "upd.s.finish": "Fertig", "upd.bg": "Im Hintergrund weiter", "upd.files": "{i} von {n} Dateien", "upd.saved": "{n} Einträge gesichert",
    "upd.pkgDelta": "nur geänderte Dateien", "upd.pkgFull": "komplettes Paket", "upd.facts": "Download {dl} · {n} Dateien ändern sich · Spielstände werden vorher gesichert", "upd.left": "noch",
    "upd.what": "Der Launcher sichert zuerst deine Spielstände, lädt dann nur die geänderten Dateien, prüft jede einzelne und tauscht sie erst aus, wenn alles stimmt. Geht etwas schief, bleibt alles wie es war.",
    "set.title": "Optionen", "set.sub": "Alles, was das Spielmenü auch kann, schon vor dem Start. Änderungen gelten beim nächsten Spielstart.",
    "set.save": "Speichern", "set.reset": "Standard", "set.saved": "Gespeichert ✓", "set.unsaved": "Ungespeicherte Änderungen",
    "tab.gfx": "Grafik", "s.mkey": "Spielmenü: zusätzliche Taste neben F1", "s.mkey.s": "ESC schließt ein offenes Menü immer", "tab.cc": "Crystal Cut", "s.cc.pre": "Voreinstellungen", "s.cc.pre.s": "Ändert nur die Einstellungen, um die es geht. Alles lässt sich danach anpassen", "s.cc.p0": "Crystal Cut (alles an)", "s.cc.p1": "Original (PS2)", "s.cc.p2": "Steam Deck 60 fps", "s.cc.p3": "Leistung", "s.cc.p4": "Reizarm", "s.cc.all": "Alle wiederhergestellten Inhalte", "s.cc.all.s": "Aus dem Spiel geschnittene Inhalte, auf der Disc gefunden und zurückgeholt", "s.lp": "Erweiterter Leicht-Modus", "s.lp.s": "Volle Level auf Leicht, Normal und Schwer bleiben gleich", "s.fs": "Frühere Sprachaufnahmen", "s.fs.s": "Louie Bignose spricht mit seiner zuerst aufgenommenen Stimme", "s.mmb": "Großer MapMaker-Speicher", "s.mmb.s": "Vierfaches MapMaker-Budget und die zusätzlichen Arcade-Karten, die es brauchen. Aus = originale Speicheraufteilung", "s.mmg": "MapMaker-Gegnerspawns (0 = Original 10)", "s.prof": "Profile", "s.prof.s": "Ein Profil merkt sich alle Einstellungen. Gleiche Profile wie im Spielmenü (ESC/F1)", "s.prof.name": "Profilname", "s.prof.save": "Als Profil speichern", "s.prof.load": "Laden", "s.prof.del": "Löschen", "s.prof.none": "Noch keine Profile", "toast.prof": "Profil gespeichert", "toast.profl": "Profil geladen", "s.cc.more_arcade_maps": "Mehr Arcade-Karten", "s.cc.more_arcade_maps.s": "Chicago, Atom Smasher, NeoTokyo, Spacestation und Robot Factory in der Arcade-Kartenliste", "s.cc.planet_x_arcade": "Planet X im Arcade", "s.cc.planet_x_arcade.s": "Planet X in den Deathmatch-Modi", "s.cc.chicago_spawns": "Chicago-Spawnpunkte", "s.cc.chicago_spawns.s": "19 Spawnpunkte aus dem Story-Aufbau im Arcade", "s.cc.more_characters": "Mehr Figuren", "s.cc.more_characters.s": "25 zusätzliche Figuren, John Vattic eingeschlossen", "s.cc.restored_names": "Wiederhergestellte Namen", "s.cc.restored_names.s": "Gestrichene Figuren und Gegenstände mit richtigen Namen", "s.cc.more_modes": "Mehr Modi", "s.cc.more_modes.s": "One on One, Dam und Wild West in Flame Tag und Virus", "s.cc.thief_teams": "Thief mit Teams", "s.cc.thief_teams.s": "Thief geht mit oder ohne Teams", "s.cc.virus_until_all": "Virus bis alle infiziert sind", "s.cc.virus_until_all.s": "Die Runde endet erst, wenn alle infiziert sind, nicht schon beim letzten Überlebenden", "s.cc.skating": "Skating-Cheat", "s.cc.skating.s": "Der gestrichene Skating-Cheat ist wieder freischaltbar", "s.cc.gothic_tileset": "Gothic-Kachelsatz", "s.cc.gothic_tileset.s": "Der gestrichene Gothic-Kachelsatz im MapMaker", "s.cc.deagle_texture": "Desert-Eagle-Textur", "s.cc.deagle_texture.s": "Fehlende Textur wird nachgeliefert, keine weiße Waffe mehr", "s.cc.story_enemies": "Gestrichene Story-Gegner", "s.cc.story_enemies.s": "Lean Molly und Ample Sally in Wild West, Marco und der Reaper Splitter in Notre Dame", "s.cc.mapmaker_story_coop": "MapMaker-Story-Koop", "s.cc.mapmaker_story_coop.s": "Jeder angeschlossene Controller spielt MapMaker-Storykarten mit (2 bis 4)", "tab.fx": "Bild", "tab.audio": "Ton & Pad", "tab.input": "Steuerung", "tab.launch": "Start & System",
    "s.res": "Interne Auflösung", "s.asp": "Bildformat", "s.filt": "Texturfilter", "s.aniso": "Anisotrop", "s.tri": "Trilinear",
    "s.vsync": "VSync", "s.vsync.s": "Kein Tearing, minimal mehr Verzögerung", "s.hdtext": "HD-Text", "s.hdtext.s": "Neu gesetzte, scharfe Textseiten",
    "s.cas": "Schärfe (CAS)", "s.cass": "Schärfe-Stärke", "s.fxaa": "FXAA", "s.fxaa.s": "Weiche Kanten (leicht unscharf)",
    "s.tv": "TV-Filter", "s.fx": "Effekte (vkBasalt, Linux)", "s.dith": "Dithering",
    "s.vol": "Lautstärke", "s.rumble": "Vibration", "s.rumble.s": "Rumble am Controller", "s.rumblep": "Vibrationsstärke",
    "s.mouse": "Mauszielen", "s.mouse.s": "Klick ins Fenster fängt die Maus", "s.msens": "Mausempfindlichkeit", "s.minv": "Maus invertiert",
    "s.chp": "Cheat: unendlich Leben", "s.chp.s": "Nur Einzelspieler und Splitscreen. Aus in Online+ und Online-Partien", "s.car": "Cheat: unendlich Rüstung", "s.car.s": "Nur Einzelspieler und Splitscreen", "s.cam": "Cheat: unendlich Munition", "s.cam.s": "Der Vorrat sinkt beim Nachladen nicht",
    "s.steady": "Ruhiges Fadenkreuz", "s.xalways": "Fadenkreuz immer an (Gamepad klassisch)", "s.xalways.s": "Fadenkreuz auch ohne Zielen in der Mitte. Aus = wie auf der PS2", "s.steady.s": "Kein Wackeln beim Zielen (Maus und modernes Gamepad-Zielen). Aus = wie im Original", "s.aaim": "Zielhilfe (Maus)", "s.aaim.s": "Zieht das Ziel wie auf der PS2 zu Gegnern. Aus = Schüsse gehen genau aufs Fadenkreuz",
    "s.padm": "Gamepad: modernes Zielen", "s.padm.s": "Rechter Stick dreht die Sicht, Fadenkreuz fest in der Mitte, L2 zoomt. Aus = Original-PS2-Steuerung", "s.pads": "Gamepad: Drehgeschwindigkeit", "s.unlock": "Alles freischalten", "s.unlock.s": "Level, Charaktere und Cheats offen, solange dies an ist. Eigener Fortschritt bleibt",
    "s.mmode": "Zielmodus immer halten", "s.mmode.s": "Original-Fadenkreuz, aber langsameres Laufen", "s.zoom": "Zoom-Empfindlichkeit", "s.xhair": "Fadenkreuz (Maus)", "s.pitch": "Blick hoch/runter bis (Original 40°)", "s.scope": "Zielfernrohr", "tab.op": "Online+", "s.imp": "Treffer-Effekte (Online+)", "s.imp.s": "Aus = Spiel exakt wie auf der PS2", "s.mark": "Treffer- und Kill-Marker", "s.snd": "Treffer- und Kill-Sound", "s.kick": "Kamerastoß bei Treffern", "s.cuts": "Weiche Szenenwechsel", "s.cuts.s": "Harte Kameraschnitte blenden kurz aus dem Dunklen ein (reizarm)", "s.arc": "Lebensbogen bei Treffern", "s.muzzle": "Mündungsfeuer", "s.expl": "Explosionen", "s.arc.s": "Deckkraft des gelb-roten Bogens links, der bei Treffern aufploppt (100 % = Original)", "s.tint": "Rote Tönung bei Treffern", "s.tint.s": "0 % = kein roter Schleier bei Treffern (reizarm), 100 % = Original", "s.opnote": "Level, XP und Abschüsse siehst du im Spielmenü (ESC/F1) im Tab Online+.",
    "s.keys": "Tastenbelegung und Controller stellst du direkt im Spiel ein (ESC / F1 / Guide-Taste).",
    "s.lang": "Sprache (Launcher + Spielmenü)", "s.gamelang": "Spielsprache (PAL-Disc, ab dem nächsten Start)", "s.renderer": "Grafik-API (Windows)",
    "s.setupAgain": "Neu einrichten", "s.setupAgain.s": "Andere Disc oder nach einem Update neu bauen",
    "apk.btn": "Android-APK bauen", "apk.title": "Android-APK bauen",
    "apk.intro": "Baut aus deinem eingerichteten Spiel eine App für dein eigenes Android-Gerät (64 Bit, ab Android 12). Dauert ein paar Minuten. Die App enthält Code aus deiner Disc: nur für dich, nicht weitergeben.",
    "apk.start": "Bauen", "apk.done": "Fertig. Kopiere die APK auf dein Gerät und installiere sie dort (Installation aus unbekannten Quellen erlauben).",
    "apk.fail": "Das APK konnte nicht gebaut werden.", "apk.open": "Ordner öffnen",
    "s.shortcut": "Verknüpfung anlegen", "s.folder": "Spielordner", "s.log": "Protokoll", "s.cfg": "Einstellungsordner",
    "su.title": "Ersteinrichtung", "su.intro": "Dieser Port enthält keine Spieldaten. Der Spielcode wird einmalig aus deiner eigenen Disc gebaut.",
    "su.1": "Disc-Abbild wählen: TimeSplitters 2, USA (SLUS-20314) oder Europa (SLES-50877)", "su.2": "Prüfen und entpacken (die ISO wird nur gelesen)", "su.3": "Rekompilieren und bauen, ca. 5–20 Minuten",
    "su.pick": "ISO auswählen", "su.run": "Baue", "su.done": "Fertig! Viel Spaß.", "su.fail": "Einrichtung fehlgeschlagen", "su.close": "Schließen",
    "toast.saved": "Einstellungen gespeichert", "toast.exit": "Das Spiel hat sich beendet (Code {c}). Protokoll: app/build/play.log",
    "toast.join": "Server gesetzt: {s}. Spiel startet …", "toast.noName": "Bitte erst einen Spielernamen eingeben.",
    "sb.ready": "Bereit", "sb.setup": "Einrichtung nötig", "sb.running": "Spiel läuft", cancel: "Abbrechen",
    "ticker": "Willkommen zurück, Timesplitter!  ·  Online: Arcade → Network → Join Game  ·  ESC/F1 im Spiel öffnet das Menü  ·  Eigene Server: ts2-server liegt im Paket  ·  ",
  },
  en: {
    "nav.play": "Home", "play.sub": "Game is up to date", "setup.sub": "Choose disc image", "stat.srv": "Servers",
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
    "on.title": "Online", "on.sub": "Pick a gateway, pick a game, play. The official EU gateway is built in, and anybody can host an own gateway.",
    "on.search": "Search servers …", "on.f.free": "Free slots", "on.f.open": "No password", "on.f.fav": "Favourites", "on.refresh": "Refresh",
    "on.c.name": "Gateway", "on.c.players": "Players", "on.c.ping": "Ping",
    "on.direct": "Direct address (host or host:port)", "on.add": "Add", "on.official": "OFFICIAL", "on.online": "online", "on.game": "game", "on.games": "games", "on.gateway": "Gateway", "on.gamesHere": "Games on this gateway",
    "on.noGames": "No game open right now. Create one in game: Online+ → Server Browser → Create Game.", "on.playOnline": "Play online", "on.playNote": "After your profile the game opens its server browser. Join buttons join that game right away.",
    "on.you": "Your player name", "on.name": "Name (max. 15 characters)", "on.nameNote": "This is how others see you in the lobby.",
    "on.pick": "Pick a server on the left.", "on.join": "Join", "on.joinPlay": "Join & play",
    "on.how1": "The game starts and connects to the server", "on.how2": "In game: Arcade → Network", "on.how3": "Join Game, or Start Game to host",
    "on.offline": "Unreachable", "on.full": "Full", "on.pwTitle": "Server password",
    "on.host": "Host your own gateway", "on.h.name": "Server name", "on.h.pw": "Password (optional)",
    "on.h.start": "Start gateway", "on.h.stop": "Stop gateway", "on.h.note": "Open port 27713 TCP+UDP on your router so friends can join from outside.",
    "on.h.running": "Your server is running on port 27713.", "on.loading": "Querying servers …", "on.empty": "No servers found.",
    "news.title": "News", "news.sub": "Updates, releases and announcements straight from the project.", "news.offline": "Could not load news (offline?).",
    "news.open": "View on GitHub", "dc.title": "Join the community server", "news.update": "Update available", "news.latest": "Latest", "upd.run": "Installing update …", "upd.done": "Updated to {v}. Your saves were backed up first.", "upd.fail": "Update failed: {e} – nothing was changed.",
    "upd.crit": "Major update {v}: the game has to be set up again (takes a few minutes). Saves are kept and backed up first.", "upd.now": "Update now", "upd.later": "Later",
    "upd.rebuild": "Update installed – relinking the game …", "upd.restart": "The launcher was updated and restarts …",
    "upd.title": "New update available", "upd.ask": "Version {v} is here ({mb}). You can update now or play your current version first.", "upd.playOld": "Play without updating", "upd.install": "Update now",
    "upd.btn": "Update", "upd.btnSub": "{v} available", "upd.head": "Installing update {v} …", "upd.s.backup": "Backing up saves", "upd.s.download": "Downloading", "upd.s.install": "Installing",
    "upd.dl": "Downloaded", "upd.speed": "Speed", "upd.finTitle": "Done!", "upd.fin": "Version {v} is installed. You can start now, have fun!", "upd.notes": "What's new", "upd.stale": "After the update the game has to be linked once more. This takes a few minutes, your saves are kept.", "upd.relink": "Link now", "upd.staleTitle": "One more step",
    "upd.s.verify": "Checking files", "upd.s.finish": "Done", "upd.bg": "Continue in background", "upd.files": "{i} of {n} files", "upd.saved": "{n} items backed up",
    "upd.pkgDelta": "changed files only", "upd.pkgFull": "full package", "upd.facts": "Download {dl} · {n} files change · saves are backed up first", "upd.left": "left",
    "upd.what": "The launcher backs up your saves first, then downloads only the changed files, checks every single one and replaces them only when all of them are right. If anything goes wrong, nothing changes.",
    "set.title": "Options", "set.sub": "Everything the in-game menu can do, before you launch. Changes apply on the next launch.",
    "set.save": "Save", "set.reset": "Defaults", "set.saved": "Saved ✓", "set.unsaved": "Unsaved changes",
    "tab.gfx": "Graphics", "s.mkey": "Game menu: extra key besides F1", "s.mkey.s": "ESC always closes an open menu", "tab.cc": "Crystal Cut", "s.cc.pre": "Presets", "s.cc.pre.s": "Changes only the settings it is about. Everything can be changed afterwards", "s.cc.p0": "Crystal Cut (everything on)", "s.cc.p1": "Original (PS2)", "s.cc.p2": "Steam Deck 60 fps", "s.cc.p3": "Performance", "s.cc.p4": "Low stimulus", "s.cc.all": "All restored content", "s.cc.all.s": "Content cut from the game, found on the disc and brought back", "s.lp": "Extended Easy Mode", "s.lp.s": "Full levels on Easy, Normal and Hard do not change", "s.fs": "Earlier voice takes", "s.fs.s": "Louie Bignose uses the voice recorded for him first", "s.mmb": "Big MapMaker memory", "s.mmb.s": "Four times the MapMaker budget and the extra arcade maps that need it. Off = original memory layout", "s.mmg": "MapMaker enemy spawns (0 = original 10)", "s.prof": "Profiles", "s.prof.s": "A profile keeps every setting. The same profiles as in the game menu (ESC/F1)", "s.prof.name": "Profile name", "s.prof.save": "Save as profile", "s.prof.load": "Load", "s.prof.del": "Delete", "s.prof.none": "No profiles yet", "toast.prof": "Profile saved", "toast.profl": "Profile loaded", "s.cc.more_arcade_maps": "More arcade maps", "s.cc.more_arcade_maps.s": "Chicago, Atom Smasher, NeoTokyo, Spacestation and Robot Factory in the arcade map list", "s.cc.planet_x_arcade": "Planet X in arcade", "s.cc.planet_x_arcade.s": "Planet X in the Deathmatch modes", "s.cc.chicago_spawns": "Chicago spawn points", "s.cc.chicago_spawns.s": "19 spawn points from the story setup in arcade", "s.cc.more_characters": "More characters", "s.cc.more_characters.s": "25 extra characters, John Vattic included", "s.cc.restored_names": "Restored names", "s.cc.restored_names.s": "Cut characters and items get their proper names", "s.cc.more_modes": "More modes", "s.cc.more_modes.s": "One on One, Dam and Wild West in Flame Tag and Virus", "s.cc.thief_teams": "Thief with teams", "s.cc.thief_teams.s": "Thief with or without teams", "s.cc.virus_until_all": "Virus until all are infected", "s.cc.virus_until_all.s": "The round only ends when everyone is infected, not at the last survivor", "s.cc.skating": "Skating cheat", "s.cc.skating.s": "The cut Skating cheat can be unlocked again", "s.cc.gothic_tileset": "Gothic tile set", "s.cc.gothic_tileset.s": "The cut Gothic tile set in the MapMaker", "s.cc.deagle_texture": "Desert Eagle texture", "s.cc.deagle_texture.s": "The missing texture is delivered, no more white gun", "s.cc.story_enemies": "Cut story enemies", "s.cc.story_enemies.s": "Lean Molly and Ample Sally in Wild West, Marco and the Reaper Splitter in Notre Dame", "s.cc.mapmaker_story_coop": "MapMaker Story co-op", "s.cc.mapmaker_story_coop.s": "Every connected controller plays MapMaker story maps (2 to 4)", "tab.fx": "Picture", "tab.audio": "Sound & pad", "tab.input": "Controls", "tab.launch": "Launch & system",
    "s.res": "Internal resolution", "s.asp": "Aspect ratio", "s.filt": "Texture filter", "s.aniso": "Anisotropic", "s.tri": "Trilinear",
    "s.vsync": "VSync", "s.vsync.s": "No tearing, slightly more latency", "s.hdtext": "HD text", "s.hdtext.s": "Re-typeset, sharp text pages",
    "s.cas": "Sharpening (CAS)", "s.cass": "Sharpening strength", "s.fxaa": "FXAA", "s.fxaa.s": "Smoother edges (slightly soft)",
    "s.tv": "TV filter", "s.fx": "Effects (vkBasalt, Linux)", "s.dith": "Dithering",
    "s.vol": "Volume", "s.rumble": "Vibration", "s.rumble.s": "Controller rumble", "s.rumblep": "Vibration strength",
    "s.mouse": "Mouse aiming", "s.mouse.s": "Click into the window to capture the mouse", "s.msens": "Mouse sensitivity", "s.minv": "Invert mouse",
    "s.chp": "Cheat: infinite health", "s.chp.s": "Single player and split screen only. Off in Online+ and online matches", "s.car": "Cheat: infinite armor", "s.car.s": "Single player and split screen only", "s.cam": "Cheat: infinite ammo", "s.cam.s": "The reserve does not go down when you reload",
    "s.steady": "Steady crosshair", "s.xalways": "Crosshair always on (classic gamepad)", "s.xalways.s": "Crosshair in the centre also when not aiming. Off = as on the PS2", "s.steady.s": "No aim sway (mouse and modern gamepad aiming). Off = like the original", "s.aaim": "Auto-aim (mouse)", "s.aaim.s": "Pulls the aim to enemies like on the PS2. Off = shots go exactly to the crosshair",
    "s.padm": "Gamepad: modern aiming", "s.padm.s": "Right stick turns the view, crosshair fixed in the centre, L2 zooms. Off = original PS2 controls", "s.pads": "Gamepad: turn speed", "s.unlock": "Unlock everything", "s.unlock.s": "Levels, characters and cheats open while this is on. Your own progress stays",
    "s.mmode": "Always hold aim mode", "s.mmode.s": "Original crosshair, but slower walking", "s.zoom": "Zoom sensitivity", "s.xhair": "Crosshair (mouse)", "s.pitch": "Look up/down limit (original 40°)", "s.scope": "Sniper scope", "tab.op": "Online+", "s.imp": "Impact effects (Online+)", "s.imp.s": "Off = the game exactly as on the PS2", "s.mark": "Hit and kill markers", "s.snd": "Hit and kill sounds", "s.kick": "Camera kick when hit", "s.cuts": "Soft scene cuts", "s.cuts.s": "Hard camera cuts fade in from dark for a moment (low stimulus)", "s.arc": "Health arc when hit", "s.muzzle": "Muzzle flash", "s.expl": "Explosions", "s.arc.s": "Opacity of the yellow/red arc on the left that pops up when you get hit (100 % = original)", "s.tint": "Red tint when hit", "s.tint.s": "0 % = no red flash when you get hit (low stimulus), 100 % = original", "s.opnote": "Level, XP and kills are shown in the game menu (ESC/F1), tab Online+.",
    "s.keys": "Key bindings and controllers are set in game (ESC / F1 / Guide button).",
    "s.lang": "Language (launcher + in-game menu)", "s.gamelang": "Game language (PAL disc, from the next start)", "s.renderer": "Graphics API (Windows)",
    "s.setupAgain": "Set up again", "s.setupAgain.s": "Rebuild from another disc or after an update",
    "apk.btn": "Build Android APK", "apk.title": "Build Android APK",
    "apk.intro": "Builds an app for your own Android device (64 bit, Android 12 or newer) from your set-up game. Takes a few minutes. The app holds code made from your disc: it is for you only, do not share it.",
    "apk.start": "Build", "apk.done": "Done. Copy the APK to your device and install it there (allow installing from unknown sources).",
    "apk.fail": "The APK could not be built.", "apk.open": "Open folder",
    "s.shortcut": "Add shortcut", "s.folder": "Game folder", "s.log": "Log", "s.cfg": "Settings folder",
    "su.title": "First-time setup", "su.intro": "This port contains no game data. The game code is built once from your own disc.",
    "su.1": "Select your disc image: TimeSplitters 2, USA (SLUS-20314) or Europe (SLES-50877)", "su.2": "Verify and extract (the ISO is only read)", "su.3": "Recompile and build, about 5–20 minutes",
    "su.pick": "Choose ISO", "su.run": "Building", "su.done": "Done! Have fun.", "su.fail": "Setup failed", "su.close": "Close",
    "toast.saved": "Settings saved", "toast.exit": "The game exited (code {c}). Log: app/build/play.log",
    "toast.join": "Server set: {s}. Launching …", "toast.noName": "Please enter a player name first.",
    "sb.ready": "Ready", "sb.setup": "Setup needed", "sb.running": "Game running", cancel: "Cancel",
    "ticker": "Welcome back, Timesplitter!  ·  Online: Arcade → Network → Join Game  ·  ESC/F1 in game opens the menu  ·  Host your own: ts2-server ships in the package  ·  ",
  },
};
let lang = "en";
const t = (k, v = {}) => (L[lang][k] ?? L.en[k] ?? k).replace(/\{(\w+)\}/g, (_, x) => v[x] ?? "");

// ---------------- Zustand ----------------
const S = {
  status: { platform: "linux", version: "?", ready: false },
  ini: {}, start: {}, saved: null,
  servers: [], sel: null, sort: { k: "players", d: -1 }, filt: new Set(), extra: [], games: {}, playOnline: null,
  news: [], running: false, hosting: false, setTab: "cc",
};
const DEF = { menue_taste: "0", more_arcade_maps: "0", planet_x_arcade: "0", chicago_spawns: "0", more_characters: "0", restored_names: "0", more_modes: "0", thief_teams: "0", virus_until_all: "0", skating: "0", gothic_tileset: "0", deagle_texture: "0", story_enemies: "0", mapmaker_story_coop: "0", leicht_plus: "0", fruehere_stimmen: "0", mapmaker_big_budget: "0", mapmaker_gegner: "0", aufloesung: "9", bildformat: "4", fxaa: "0", cas: "1", cas_staerke: "25", texturfilter: "2", anisotrop: "16", tv_shader: "0", effekte: "aus",
  vsync: "0", fps_anzeige: "0", hd_text: "1", lautstaerke: "100", maus_zielen: "1", maus_empfindlichkeit: "30", maus_invertiert: "0", maus_zielmodus_dauer: "0",
  zoom_empfindlichkeit: "50", fadenkreuz: "0", blickwinkel_max: "40", pad_modern: "0", pad_tempo: "100", auto_ziel: "0", ruhiges_fadenkreuz: "0", fadenkreuz_immer: "0", leben_unendlich: "0", ruestung_unendlich: "0", munition_unendlich: "0", alles_frei: "0", zielfernrohr: "1", online_plus_effekte: "1", schaden_stoss: "50", treffer_toenung: "100", lebensbogen: "100", weiche_schnitte: "0", treffermarker: "1", treffer_klang: "1", vibration: "1", vibration_staerke: "100", trilinear: "2", dithering: "2" };
const DEF_START = { widescreen: true, fullscreen: false, letterbox: false, renderer: "3", editions: "both", edition: "original", game_lang: "en" };
const iv = (k) => S.ini[k] ?? DEF[k] ?? "";
// the official Online+ gateway (EU) is always in the list and starred by default
const OFFICIAL = "31.70.93.64:27713";
const favs = () => { const f = (S.ini.online_favoriten || "").split(",").map((s) => s.trim()).filter(Boolean); return f.includes(OFFICIAL) || S.ini.online_offiziell_entfernt === "1" ? f : [OFFICIAL, ...f]; };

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
const P = { active: false, pct: 0, step: "", t0: 0, stepT0: 0, stepPct0: 0, failed: "" };
const mmss = (sec) => { sec = Math.max(0, Math.round(sec)); return Math.floor(sec / 60) + ":" + String(sec % 60).padStart(2, "0"); };
function renderHome() {
  const st = S.status;
  const plat = st.platform === "windows" ? "Windows" : st.platform === "steamdeck" ? "Steam Deck" : "Linux";
  const btn = $("#playBtn");
  const updWait = !!(S.updInfo && !U.active && !P.active && !S.running && st.ready);
  btn.classList.toggle("busy", S.running || P.active || U.active);
  btn.classList.toggle("upd", updWait);
  btn.classList.toggle("setup", !st.ready && !P.active);
  $("#playLabel").textContent = U.active ? t("upd.btn") : updWait ? t("upd.btn") : P.active ? t("su.run") : S.running ? t("running") : st.ready ? t("play") : t("setupNeeded");
  $("#playSub").textContent = U.active ? U.pct + " %" : updWait ? t("upd.btnSub", { v: "v" + S.updInfo.version }) : P.active ? P.pct + " %" : S.running ? "" : st.ready ? (S.start.editions === "original" ? t("play.sub") : t(curEd() === "onlineplus" ? "ed.op" : "ed.orig")) : t("setup.sub");
  const sw = $("#edSwitch");
  if (sw) { sw.style.display = st.ready ? "" : "none";   // one build serves both editions: the switch is always there, the classic game stays preselected
    sw.innerHTML = [["original", "Original"], ["onlineplus", "Online+"]].map(([id, k]) => `<button data-edsel="${id}" class="${curEd() === id ? "on" : ""}">${k}</button>`).join(""); }
  $("#sbVer").textContent = `v${st.version} · ${plat}` + (st.region ? ` · ${st.region === "PAL" ? "PAL" : "USA"}` : "") + (S.update ? ` · ${t("news.update")}: ${S.update}` : "");
  // Serverstatus oben rechts
  const live = S.servers.filter((s) => s.ok), pl = live.reduce((n, s) => n + s.players, 0);
  $("#srvStat").innerHTML = S.servers.length
    ? `<span class="led ${live.length ? "" : "off"}"></span>${t("stat.srv")} <b>${live.length}</b> · ${t("on.c.players")} <b>${pl}</b>`
    : `<span class="led warn"></span>${t("on.loading")}`;
  // Meldungen
  const feed = [];
  if (S.update) feed.push({ tag: "Update", cls: "upd", title: t("news.update") + ": " + S.update, go: S.updInfo ? "upd" : "news" });
  for (const n of S.news.slice(0, S.update ? 2 : 3)) feed.push({ tag: n.src === "rel" ? "Release" : n.tag || "News", cls: n.src === "rel" ? "rel" : "", title: n.title, date: fmtDate(n.date), go: "news" });
  const top = live.slice().sort((a, b) => b.players - a.players)[0];
  if (top && top.players > 0) feed.push({ tag: "Online", cls: "", title: `${top.name} · ${top.players}/${top.max}`, addr: top.addr });
  $("#feed").innerHTML = feed.map((f) => `<div class="n" ${f.addr ? `data-srv="${esc(f.addr)}"` : `data-go="${f.go}"`}><span class="tag ${f.cls}">${esc(f.tag)}</span>
    <span class="ti">${esc(f.title)}${f.date ? `<small>${esc(f.date)}</small>` : ""}</span><span class="ar">›</span></div>`).join("");
  // Fortschritt / Zustand unten
  const head = $("#pgHead"), r1 = $("#pgRow1"), r2 = $("#pgRow2"), bar = $("#pgBar"), sbar = $("#pgStepBar");
  if (U.active) {
    const el = (Date.now() - U.t0) / 1000, rest = U.pct > 5 ? el * (100 - U.pct) / U.pct : null;
    head.textContent = t("upd.head", { v: "v" + U.ver });
    r1.innerHTML = `<span>${t("pg.step")}: <b>${esc(t("upd.s." + (U.step || "backup")))}</b></span><span>${esc(updDetail(U.step))}</span>`;
    r2.innerHTML = `<span>${t("pg.total")}: <b>${U.pct} %</b></span><span>${t("pg.elapsed")}: <b>${mmss(el)}</b></span><span>${t("pg.remain")}: <b>${rest == null ? "…" : "~" + mmss(rest)}</b></span>`;
    sbar.style.display = "none";
    bar.classList.remove("ok"); bar.firstElementChild.style.width = U.pct + "%";
    if (U.dlg) renderUpdDlg();
  } else if (P.active) {
    const el = (Date.now() - P.t0) / 1000, rest = P.pct > 3 ? el * (100 - P.pct) / P.pct : null;
    head.textContent = t("pg.building");
    r1.innerHTML = `<span>${t("pg.step")}: <b>${esc(P.step || "…")}</b></span>`;
    r2.innerHTML = `<span>${t("pg.total")}: <b>${P.pct} %</b></span><span>${t("pg.elapsed")}: <b>${mmss(el)}</b></span><span>${t("pg.remain")}: <b>${rest == null ? "…" : "~" + mmss(rest)}</b></span>`;
    sbar.style.display = "";
    bar.classList.remove("ok"); bar.firstElementChild.style.width = P.pct + "%";
  } else {
    sbar.style.display = "none";
    head.innerHTML = P.failed ? `<span class="err">${t("su.fail")}: ${esc(P.failed)}</span>` : S.running ? t("sb.running") : st.ready ? t("pg.ready") : t("pg.needSetup");
    r1.innerHTML = "";
    r2.innerHTML = st.ready
      ? `<span>${t("st.disc")}: <b>${t("pg.verified")}</b></span><span>${t("st.build")}: <b>${esc(st.build)}</b></span><span>${t("pg.total")}: <b>100 %</b></span>`
      : `<span>${t("st.disc")}: <b>${t("st.no")}</b></span><span>${t("pg.total")}: <b>0 %</b></span>`;
    bar.classList.toggle("ok", st.ready); bar.firstElementChild.style.width = st.ready ? "100%" : "0%";
  }
  const q = [["ws", "q.ws", S.start.widescreen], ["fs", "q.fs", S.start.fullscreen], ["fps", "q.fps", iv("fps_anzeige") === "1"]];
  $("#quick").innerHTML = q.map(([id, k, on]) => `<div class="tog ${on ? "on" : ""}" data-q="${id}"><span class="t">${t(k)}</span><span class="sw"></span></div>`).join("");
}

async function quickToggle(id) {
  if (id === "ws") S.start.widescreen = !S.start.widescreen;
  if (id === "fs") S.start.fullscreen = !S.start.fullscreen;
  if (id === "lb") S.start.letterbox = !S.start.letterbox;
  if (id === "fps") S.ini.fps_anzeige = iv("fps_anzeige") === "1" ? "0" : "1";
  if (id === "fs") S.ini.vollbild = S.start.fullscreen ? "1" : "0";
  await persist(false);
  renderHome();
}

const curEd = () => S.start.editions === "onlineplus" ? "onlineplus" : S.start.editions === "original" ? "original" : S.start.edition;
async function play() {
  if (U.active) { U.dlg = true; renderUpdDlg(); return; }
  if (S.running || P.active) return;
  if (S.status.ready && S.status.stale) return showStale();
  if (S.updInfo && S.status.ready) return showUpdateDialog(S.updInfo);
  if (!S.status.ready) return openSetup();
  S.start.edition = curEd();
  await persist(false);
  await playNow();
}
async function playNow() {
  S.start.edition = curEd();
  await persist(false);
  const o = S.playOnline || {}; S.playOnline = null;
  try { await API.play(o.lobby || null, !!o.browser); } catch (e) { toast(String(e)); }
}

// ---------------- Einrichtung ----------------
function openSetup() {
  const edCard = (id, k) => `<div class="edc ${S.start.editions === id ? "on" : ""}" data-ed="${id}"><b>${t(k)}</b><small>${t(k + ".s")}</small></div>`;
  $("#setupBox").innerHTML = `<h3>${t("su.title")}</h3><p class="sub" style="margin:0">${t("su.intro")}</p>
    
    <div class="steps"><div><b>1.</b>${t("su.1")}</div><div><b>2.</b>${t("su.2")}</div><div><b>3.</b>${t("su.3")}</div></div>
    <div style="display:flex;gap:10px;justify-content:flex-end"><button class="btn ghost" id="suCancel">${t("cancel")}</button><button class="btn hot" id="suPick">${t("su.pick")}</button></div>`;
  $("#setup").classList.add("on");
  $("#suCancel").onclick = () => $("#setup").classList.remove("on");
  $$("#setupBox .edc").forEach((el) => el.onclick = () => {
    S.start.editions = el.dataset.ed; S.start.edition = el.dataset.ed === "onlineplus" ? "onlineplus" : S.start.edition === "onlineplus" && el.dataset.ed === "original" ? "original" : S.start.edition;
    $$("#setupBox .edc").forEach((x) => x.classList.toggle("on", x === el)); persist(false); });
  $("#suPick").onclick = async () => {
    const iso = await API.pickIso();
    if (!iso) return;
    $("#setup").classList.remove("on"); go("home");
    Object.assign(P, { active: true, pct: 0, step: "", t0: Date.now(), stepT0: Date.now(), failed: "", log: "" });
    clearInterval(P.timer); P.timer = setInterval(renderHome, 500); renderHome();
    try { await API.setup(iso); } catch (e) { setupEvent({ kind: "error", value: String(e) }); }
  };
}
// ---------------- Android APK (kit: the player's set-up game -> a personal APK for their own phone)
const A = { log: "" };
function openApk() {
  $("#setupBox").innerHTML = `<h3>${t("apk.title")}</h3><p class="sub" style="margin:0">${t("apk.intro")}</p>
    <div style="display:flex;gap:10px;justify-content:flex-end;margin-top:14px"><button class="btn ghost" id="apkCancel">${t("cancel")}</button><button class="btn hot" id="apkGo">${t("apk.start")}</button></div>`;
  $("#setup").classList.add("on");
  $("#apkCancel").onclick = () => $("#setup").classList.remove("on");
  $("#apkGo").onclick = async () => {
    A.log = ""; apkRender(0, "");
    try { await API.androidApk(); } catch (e) { apkEvent({ kind: "error", value: String(e) }); }
  };
}
function apkRender(pct, step) {
  $("#setupBox").innerHTML = `<h3>${t("apk.title")}</h3><div>${esc(step || "")}</div>
    <div class="logbox" style="max-height:60px;margin-top:10px">${pct} %</div>`;
}
function apkEvent(e) {
  if (e.kind === "pct") { A.pct = parseInt(e.value, 10) || 0; apkRender(A.pct, A.step); }
  else if (e.kind === "step") { A.step = e.value; apkRender(A.pct || 0, A.step); }
  else if (e.kind === "line") A.log = (A.log + e.value + "\n").slice(-4000);
  else if (e.kind === "done") {
    $("#setupBox").innerHTML = `<h3>${t("apk.title")}</h3><div>${t("apk.done")}</div><div class="logbox" style="max-height:80px;margin-top:10px">${esc(e.value)}</div>
      <div style="display:flex;gap:10px;justify-content:flex-end;margin-top:14px"><button class="btn ghost" id="apkOpen">${t("apk.open")}</button><button class="btn hot" id="apkOk">${t("su.close")}</button></div>`;
    $("#apkOpen").onclick = () => API.open("android"); $("#apkOk").onclick = () => $("#setup").classList.remove("on");
  } else if (e.kind === "error") {
    $("#setupBox").innerHTML = `<h3 class="err">${t("apk.fail")}</h3><div>${esc(e.value)}</div><div class="logbox" style="max-height:220px">${esc(A.log)}</div>
      <div style="display:flex;justify-content:flex-end;margin-top:14px"><button class="btn hot" id="apkOk">${t("su.close")}</button></div>`;
    $("#apkOk").onclick = () => $("#setup").classList.remove("on");
  }
}
function setupEvent(e) {
  if (e.kind === "pct") P.pct = Math.max(0, Math.min(100, parseInt(e.value, 10) || 0));
  else if (e.kind === "step") { P.step = e.value; P.stepT0 = Date.now(); }
  else if (e.kind === "line") P.log = ((P.log || "") + e.value + "\n").slice(-4000);
  else if (e.kind === "done" || e.kind === "error") {
    clearInterval(P.timer); P.active = false;
    if (e.kind === "done") { P.failed = ""; refreshStatus().then(() => toast(t("su.done"))); }
    else {
      P.failed = e.value;
      $("#setupBox").innerHTML = `<h3 class="err">${t("su.fail")}</h3><div>${esc(e.value)}</div><div class="logbox" style="max-height:220px">${esc(P.log || "")}</div>
        <div style="display:flex;justify-content:flex-end;margin-top:14px"><button class="btn hot" id="suOk">${t("su.close")}</button></div>`;
      $("#setup").classList.add("on"); $("#suOk").onclick = () => $("#setup").classList.remove("on");
    }
  }
  renderHome();
}

// ---------------- Online ----------------
function pingHtml(p) {
  const g = p == null ? 0 : p < 60 ? 3 : p < 130 ? 2 : 1;
  return `<span class="ms g${g}">${p == null ? "–" : p + " ms"}</span>`;
}
async function loadServers() {
  $("#srvBody").innerHTML = `<tr><td colspan="4" class="empty">${t("on.loading")}</td></tr>`;
  let list = [];
  try { list = (await API.fetchText(API.URLS.servers)).split(/\r?\n/).map((l) => l.replace(/#.*/, "").trim()).filter(Boolean); } catch (_) {}
  const addrs = [...new Set([...favs(), ...list, ...S.extra, ...(S.ini.online_server ? [S.ini.online_server] : [])])];
  let res = [];
  try { res = await API.queryServers(addrs); } catch (e) { toast(String(e)); }
  S.servers = res.map((r) => ({ ...r, name: r.ok ? r.name : r.addr, players: r.ok ? r.players : -1, max: r.max || 0 }));
  if (!S.sel && S.ini.online_server) S.sel = S.ini.online_server;
  renderOnline(); renderHome();
}
function renderOnline() {
  const q = $("#srvSearch").value.trim().toLowerCase(), F = favs();
  let rows = S.servers.filter((s) => (!q || (s.name + " " + s.addr + " " + (s.motd || "")).toLowerCase().includes(q))
    && (!S.filt.has("free") || (s.ok && s.players < s.max)) && (!S.filt.has("open") || (s.ok && !s.pw)) && (!S.filt.has("fav") || F.includes(s.addr)));
  const { k, d } = S.sort;
  rows.sort((a, b) => (b.ok - a.ok) || (k === "name" ? d * a.name.localeCompare(b.name) : k === "ping" ? d * ((a.ping ?? 1e4) - (b.ping ?? 1e4)) : d * (a.players - b.players)));
  $$("table.srv th[data-s]").forEach((th) => th.classList.toggle("sorted", th.dataset.s === k));
  $$("#srvFilt button").forEach((b) => b.classList.toggle("on", S.filt.has(b.dataset.f)));
  $("#srvBody").innerHTML = rows.length ? rows.map((s) => `<tr class="${s.addr === S.sel ? "sel" : ""} ${s.ok ? "" : "dead"}" data-addr="${esc(s.addr)}">
      <td><button class="star ${F.includes(s.addr) ? "on" : ""}" data-fav="${esc(s.addr)}">★</button></td>
      <td class="nm"><b>${s.addr === OFFICIAL ? `<span class="badge off">${t("on.official")}</span> ` : ""}${s.pw ? '<span class="lock">🔒</span> ' : ""}${esc(s.name)}</b><small>${esc(s.addr)}${s.ok && s.motd ? " · " + esc(s.motd) : ""}</small></td>
      <td class="pl">${s.ok ? `<b>${s.players}</b> ${t("on.online")}<small class="games">${S.games[s.addr] ? S.games[s.addr].length + " " + t(S.games[s.addr].length === 1 ? "on.game" : "on.games") : ""}</small>` : `<span class="ms">${t("on.offline")}</span>`}</td>
      <td>${s.ok ? pingHtml(s.ping) : ""}</td></tr>`).join("")
    : `<tr><td colspan="4" class="empty">${t("on.empty")}</td></tr>`;
  const s = S.servers.find((x) => x.addr === S.sel);
  const games = s ? S.games[s.addr] || null : null;
  $("#srvDet").innerHTML = s ? `<h3>${t("on.gateway")}</h3><div class="big">${esc(s.name)}</div>
      <div style="display:flex;gap:8px;flex-wrap:wrap">${s.ok ? `<span class="chip">${s.players} ${t("on.online")}</span><span class="chip">${games ? games.length : 0} ${t("on.games")}</span><span class="chip">${s.ping} ms</span>` : `<span class="chip o">${t("on.offline")}</span>`}${s.pw ? `<span class="chip">${t("on.pwTitle")}</span>` : ""}</div>
      <div class="motd">${esc(s.motd || s.addr)}</div>
      <h3 style="margin-top:14px">${t("on.gamesHere")}</h3>
      <div class="games">${games && games.length ? games.map((g) => `<div class="game"><span><b>${esc(g.host)}</b>'s ${t("on.game")}</span><span class="gp">${g.players} / 8</span><button class="btn" data-join="${g.session}">${t("on.join")}</button></div>`).join("") : `<div class="note">${t("on.noGames")}</div>`}</div>
      <div id="opBoard">${S.board && S.board.addr === s.addr ? S.board.html : ""}</div>
      <button class="btn hot" id="joinBtn" style="width:100%;justify-content:center;margin-top:16px" ${s.ok ? "" : "disabled"}>${t("on.playOnline")}</button>
      <div class="note" style="margin-top:8px">${t("on.playNote")}</div>`
    : `<h3>${t("on.gateway")}</h3><div class="note">${t("on.pick")}</div>`;
  $$("#srvDet [data-join]").forEach((b) => b.onclick = () => join(s, undefined, parseInt(b.dataset.join, 10)));
  if (s && s.ok && API.queryLobbies && renderOnline.gamesFor !== s.addr) {
    renderOnline.gamesFor = s.addr;
    API.queryLobbies(s.addr).then((g) => { S.games[s.addr] = g || []; if (S.sel === s.addr) { renderOnline.gamesFor = s.addr; renderOnline(); } }).catch(() => {});
  }
  const jb = $("#joinBtn"); if (jb) jb.onclick = () => join(s);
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
  $("#hNote").textContent = S.hosting ? t("on.h.running") : t("on.h.note");
}
async function join(s, pw, lobby) {
  const name = $("#playerName").value.trim();
  if (!name) { toast(t("toast.noName")); $("#playerName").focus(); return; }
  if (s.pw && pw === undefined) { $("#pwInp").value = S.ini.online_server === s.addr ? S.ini.online_passwort || "" : ""; $("#pwDlg").classList.add("on"); $("#pwInp").focus(); join.pending = s; join.lobby = lobby; return; }
  S.ini.online_name = name; S.ini.online_server = s.addr; S.ini.online_passwort = s.pw ? pw : "";
  await persist(false);
  toast(t("toast.join", { s: s.name }));
  // straight into Online+: the game opens its server browser after the profile, or joins the picked game
  S.playOnline = { lobby: lobby || null, browser: true };
  if (S.start.editions !== "original") S.start.edition = "onlineplus";
  play();
}
async function toggleFav(addr) {
  const F = favs(); const i = F.indexOf(addr);
  if (i >= 0) F.splice(i, 1); else F.push(addr);
  S.ini.online_favoriten = F.join(",");
  await persist(false); renderOnline();
}
async function toggleHost() {
  try {
    if (S.hosting) { await API.hostStop(); S.hosting = false; }
    else {
      const max = Math.max(2, Math.min(16, parseInt($("#hMax").value, 10) || 16));
      await API.hostStart({ name: $("#hName").value.trim() || "TS2 Server", password: $("#hPw").value, max, motd: "" });
      S.hosting = true;
      if (!S.extra.includes("localhost")) S.extra.push("localhost");
      setTimeout(loadServers, 800);
    }
  } catch (e) { toast(String(e)); }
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
    if (latest && cmpVer(latest.tag_name, S.status.version) > 0) S.update = latest.tag_name;
  } catch (_) {}
  items.sort((a, b) => new Date(b.date) - new Date(a.date));
  S.news = items; renderNews(); renderHome();
}
function cmpVer(a, b) { const p = (v) => String(v).replace(/^v/, "").split(/[.-]/).map((x) => parseInt(x, 10) || 0); const A = p(a), B = p(b);
  for (let i = 0; i < 3; i++) if ((A[i] || 0) !== (B[i] || 0)) return (A[i] || 0) - (B[i] || 0); return 0; }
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
    gfx: [
      { k: "aufloesung", type: "seg", label: "s.res", opts: [["9", opt("Auto (beste)", "Auto (best)")], ["1", "1x"], ["2", "2x 720p"], ["3", "3x 1080p"], ["4", "4x 1440p"], ["6", "6x 4K"], ["8", "8x 5K"]] },
      { k: "bildformat", type: "seg", label: "s.asp", opts: [["4", opt("Auto (passt immer)", "Auto (fits any screen)")], ["0", "16:9"], ["1", opt("Wie im Spiel", "As in game")], ["2", "4:3"], ["3", opt("Gestreckt", "Stretched")]] },
      { k: "texturfilter", type: "seg", label: "s.filt", opts: [["0", opt("Pixelig", "Nearest")], ["1", opt("Bilinear", "Bilinear")], ["2", opt("Wie PS2", "As PS2")], ["3", opt("Ohne Sprites", "No sprites")]] },
      { k: "anisotrop", type: "seg", label: "s.aniso", opts: [["0", opt("Aus", "Off")], ["2", "2x"], ["4", "4x"], ["8", "8x"], ["16", "16x"]] },
      { k: "trilinear", type: "seg", label: "s.tri", opts: [["0", "Auto"], ["1", opt("Wie PS2", "As PS2")], ["2", opt("Erzwungen", "Forced")]] },
      { k: "vsync", type: "tog", label: "s.vsync" }, { k: "hd_text", type: "tog", label: "s.hdtext" },
    ],
    fx: [
      { k: "cas", type: "seg", label: "s.cas", opts: [["0", opt("Aus", "Off")], ["1", opt("Schärfen", "Sharpen")], ["2", opt("Schärfen + Skalieren", "Sharpen + upscale")]] },
      { k: "cas_staerke", type: "range", label: "s.cass", min: 0, max: 100, unit: "%" },
      { k: "fxaa", type: "tog", label: "s.fxaa" },
      { k: "tv_shader", type: "seg", label: "s.tv", opts: [["0", opt("Kein", "None")], ["1", "Scanlines"], ["2", "Diagonal"], ["3", opt("Dreieck", "Triangular")], ["4", opt("Welle", "Wave")], ["5", "CRT"], ["6", "4x RGSS"], ["7", "NxAGSS"]] },
      { k: "treffer_toenung", type: "range", label: "s.tint", min: 0, max: 100, unit: "%" },
      { k: "lebensbogen", type: "range", label: "s.arc", min: 0, max: 100, unit: "%" },
      { k: "muendungsfeuer", type: "range", label: "s.muzzle", min: 0, max: 100, unit: "%" },
      { k: "explosionen", type: "range", label: "s.expl", min: 0, max: 100, unit: "%" },
      { k: "weiche_schnitte", type: "tog", label: "s.cuts" },
      { k: "zielfernrohr", type: "seg", label: "s.scope", opts: [["0", opt("Original (Standard)", "Original (default)")], ["2", opt("Extra klar", "Extra clear")]] },
      { k: "dithering", type: "seg", label: "s.dith", opts: [["0", opt("Aus", "Off")], ["1", opt("Skaliert", "Scaled")], ["2", "Original"]] },
      ...(win ? [] : [{ k: "effekte", type: "seg", label: "s.fx", opts: [["aus", opt("Aus", "Off")], ["original-plus", "Original+"], ["klar", opt("Klar", "Clear")], ["filmisch", opt("Filmisch", "Cinematic")]] }]),
    ],
    cc: [
      { type: "presets" },
      { k: "@cc_all", type: "tog", label: "s.cc.all" },
      { k: "more_arcade_maps", type: "tog", label: "s.cc.more_arcade_maps" },
      { k: "planet_x_arcade", type: "tog", label: "s.cc.planet_x_arcade" },
      { k: "chicago_spawns", type: "tog", label: "s.cc.chicago_spawns" },
      { k: "more_characters", type: "tog", label: "s.cc.more_characters" },
      { k: "restored_names", type: "tog", label: "s.cc.restored_names" },
      { k: "more_modes", type: "tog", label: "s.cc.more_modes" },
      { k: "thief_teams", type: "tog", label: "s.cc.thief_teams" },
      { k: "virus_until_all", type: "tog", label: "s.cc.virus_until_all" },
      { k: "skating", type: "tog", label: "s.cc.skating" },
      { k: "gothic_tileset", type: "tog", label: "s.cc.gothic_tileset" },
      { k: "deagle_texture", type: "tog", label: "s.cc.deagle_texture" },
      { k: "story_enemies", type: "tog", label: "s.cc.story_enemies" },
      { k: "mapmaker_story_coop", type: "tog", label: "s.cc.mapmaker_story_coop" },
      { k: "leicht_plus", type: "tog", label: "s.lp" },
      { k: "fruehere_stimmen", type: "tog", label: "s.fs" },
      { k: "mapmaker_big_budget", type: "tog", label: "s.mmb" },
      { k: "mapmaker_gegner", type: "range", label: "s.mmg", min: 0, max: 1000, unit: "" },
      { type: "profiles" },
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
      { k: "alles_frei", type: "tog", label: "s.unlock" },
      { k: "leben_unendlich", type: "tog", label: "s.chp" },
      { k: "ruestung_unendlich", type: "tog", label: "s.car" },
      { k: "munition_unendlich", type: "tog", label: "s.cam" },
      { k: "zoom_empfindlichkeit", type: "range", label: "s.zoom", min: 5, max: 200, unit: "%" },
      { type: "note", label: "s.keys" },
    ],
    op: [
      { k: "online_plus_effekte", type: "tog", label: "s.imp" },
      { k: "treffermarker", type: "tog", label: "s.mark" },
      { k: "treffer_klang", type: "tog", label: "s.snd" },
      { k: "schaden_stoss", type: "range", label: "s.kick", min: 0, max: 100, unit: "%" },
      { type: "note", label: "s.opnote" },
    ],
    launch: [
      { k: "@widescreen", type: "tog", label: "q.ws" }, { k: "@fullscreen", type: "tog", label: "q.fs" }, { k: "@letterbox", type: "tog", label: "q.lb" },
      { k: "fps_anzeige", type: "tog", label: "q.fps" },
      { k: "menue_taste", type: "seg", label: "s.mkey", opts: [["0", opt("Nur F1", "F1 only")], ["1", "ESC"], ["2", "F2"], ["3", "F3"], ["4", "F4"], ["5", "^ / `"]] },
      { k: "sprache", type: "seg", label: "s.lang", opts: [["-1", "Default"], ["0", "English"], ["1", "Deutsch"]] },
      ...(S.status.region === "PAL" ? [{ k: "@game_lang", type: "seg", label: "s.gamelang", opts: [["en", "English"], ["fr", "Français"], ["de", "Deutsch"], ["es", "Español"], ["it", "Italiano"]] }] : []),
      ...(win ? [{ k: "@renderer", type: "seg", label: "s.renderer", opts: [["3", "Direct3D 11"], ["14", "Vulkan"]] }] : []),
      { type: "actions" },
    ],
  };
}
const CC_KEYS = ["more_arcade_maps", "planet_x_arcade", "chicago_spawns", "more_characters", "restored_names", "more_modes", "thief_teams", "virus_until_all", "skating", "gothic_tileset", "deagle_texture", "story_enemies", "mapmaker_story_coop"];
const getV = (k) => (k === "@cc_all" ? (CC_KEYS.every((x) => iv(x) === "1") ? "1" : "0") : k[0] === "@" ? S.start[k.slice(1)] : iv(k));
const isOn = (k) => { const v = getV(k); return v === true || v === "1" || v === "true"; };
// The in-game menu (ESC/F1) writes the same settings file. After the game exits (and when the window gets the focus
// back) the file is read again, so both always show the same values; settings changed here but not saved yet stay.
async function reloadSettings() {
  if (S.running) return;
  let r; try { r = await API.settingsLoad(); } catch (_) { return; }
  const fresh = r.ini || {};
  for (const k of Object.keys(fresh)) { if (fresh[k] === "true") fresh[k] = "1"; else if (fresh[k] === "false") fresh[k] = "0"; }
  const base = JSON.parse(S.saved || "[{},{}]");
  for (const k of Object.keys(fresh)) if (S.ini[k] === base[0][k] || !(k in S.ini)) S.ini[k] = fresh[k];
  S.saved = JSON.stringify([{ ...base[0], ...fresh }, base[1]]);
  renderSettings(); dirty();
}

// Presets: the same five as in the game menu (Crystal Cut tab); each changes only the settings it is about
function preset(n) {
  const set = (o) => { for (const [k, v] of Object.entries(o)) S.ini[k] = String(v); };
  if (n === 0) { for (const k of CC_KEYS) S.ini[k] = "1"; set({ leicht_plus: 1, fruehere_stimmen: 1 }); }
  if (n === 1) { for (const k of CC_KEYS) S.ini[k] = "0"; set({ leicht_plus: 0, fruehere_stimmen: 0, mapmaker_gegner: 0, alles_frei: 0, nachzieheffekt: 1, kamera_unschaerfe: 1, treffer_toenung: 100, lebensbogen: 100, muendungsfeuer: 100, explosionen: 100, weiche_schnitte: 0 }); }
  if (n === 2) set({ aufloesung: 2, fxaa: 0, cas: 1, cas_staerke: 25, anisotrop: 4, tv_shader: 0, effekte: "aus", dithering: 0, vsync: 1, bildformat: 4 });
  if (n === 3) set({ aufloesung: 1, fxaa: 0, cas: 0, anisotrop: 0, tv_shader: 0, effekte: "aus", dithering: 0 });
  if (n === 4) set({ treffer_toenung: 0, lebensbogen: 0, muendungsfeuer: 25, explosionen: 30, weiche_schnitte: 1, nachzieheffekt: 0, kamera_unschaerfe: 0, vibration_staerke: 40, schaden_stoss: 0 });
  dirty(); renderSettings();
}
function setV(k, v) {
  if (k === "@cc_all") { for (const x of CC_KEYS) S.ini[x] = v ? "1" : "0"; dirty(); return; }
  if (k[0] === "@") { const n = k.slice(1); S.start[n] = typeof DEF_START[n] === "boolean" ? !!v : v; if (n === "fullscreen") S.ini.vollbild = v ? "1" : "0"; }
  else S.ini[k] = typeof v === "boolean" ? (v ? "1" : "0") : String(v);   // toggles: the settings file uses 1/0 ("true" was read as off)
  dirty();
}
function dirty() { $("#saveMsg").textContent = JSON.stringify([S.ini, S.start]) !== S.saved ? t("set.unsaved") : ""; }
function renderSettings() {
  const tabs = [["cc", "tab.cc"], ["gfx", "tab.gfx"], ["fx", "tab.fx"], ["audio", "tab.audio"], ["input", "tab.input"], ["op", "tab.op"], ["launch", "tab.launch"]];
  $("#setTabs").innerHTML = tabs.map(([id, k]) => `<button data-tab="${id}" class="${S.setTab === id ? "on" : ""}">${t(k)}</button>`).join("");
  const list = SETTINGS()[S.setTab];
  const half = Math.ceil(list.length / 2);
  const col = (items) => `<div class="panel">${items.map(field).join("")}</div>`;
  $("#setBody").innerHTML = `<div class="cols">${col(list.slice(0, half))}${list.length > 1 ? col(list.slice(half)) : ""}</div>`;
  $$("#setBody input[type=range]").forEach(paintRange);
}
function field(f) {
  if (f.type === "presets") return `<div class="field"><div class="lab"><span>${t("s.cc.pre")}</span></div><small class="note">${t("s.cc.pre.s")}</small>
      <div class="seg" style="margin-top:10px;flex-wrap:wrap">${[0, 1, 2, 3, 4].map((n) => `<button data-preset="${n}">${t("s.cc.p" + n)}</button>`).join("")}</div></div>`;
  if (f.type === "profiles") return `<div class="field"><div class="lab"><span>${t("s.prof")}</span></div><small class="note">${t("s.prof.s")}</small>
      <div class="seg" style="margin-top:10px"><input id="profName" placeholder="${t("s.prof.name")}" maxlength="40" style="flex:1;min-width:0"><button data-prof="save">${t("s.prof.save")}</button></div>
      ${(S.profiles || []).length ? S.profiles.map((n) => `<div class="seg" style="margin-top:6px"><span style="flex:1;align-self:center">${esc(n)}</span><button data-prof="load" data-n="${esc(n)}">${t("s.prof.load")}</button><button data-prof="del" data-n="${esc(n)}">${t("s.prof.del")}</button></div>`).join("") : `<small class="note">${t("s.prof.none")}</small>`}</div>`;
  if (f.type === "note") return `<p class="note">${t(f.label)}</p>`;
  if (f.type === "actions") return `<div class="field"><div class="lab"><span>${t("s.setupAgain")}</span></div><small class="note">${t("s.setupAgain.s")}</small>
      <div class="seg" style="margin-top:10px"><button data-act="setup">${t("s.setupAgain")}</button>${S.status.platform !== "windows" ? `<button data-act="shortcut">${t("s.shortcut")}</button>` : ""}
      <button data-act="folder">${t("s.folder")}</button><button data-act="config">${t("s.cfg")}</button><button data-act="log">${t("s.log")}</button>${S.status.android && S.status.ready ? `<button data-act="apk">${t("apk.btn")}</button>` : ""}</div></div>`;
  if (f.type === "tog") { const sub = L[lang][f.label + ".s"] && !f.nosub ? `<small>${t(f.label + ".s")}</small>` : "";
    return `<div class="tog ${isOn(f.k) ? "on" : ""}" data-k="${f.k}"><span class="t">${t(f.label)}${sub}</span><span class="sw"></span></div>`; }
  if (f.type === "seg") { const v = String(getV(f.k));
    return `<div class="field"><div class="lab"><span>${t(f.label)}</span></div><div class="seg" data-k="${f.k}">${f.opts.map(([a, b]) => `<button data-v="${a}" class="${a === v ? "on" : ""}">${esc(b)}</button>`).join("")}</div></div>`; }
  if (f.type === "range") { const v = parseInt(getV(f.k), 10) || 0; const sub = L[lang][f.label + ".s"] ? `<small class="note">${t(f.label + ".s")}</small>` : "";
    return `<div class="field"><div class="lab"><span>${t(f.label)}</span></div>${sub}<div class="range"><input type="range" min="${f.min}" max="${f.max}" value="${v}" data-k="${f.k}" data-div="${f.div || 1}" data-unit="${f.unit}"><output>${fmtR(v, f.div || 1, f.unit)}</output></div></div>`; }
  return "";
}
const fmtR = (v, d, u) => (d > 1 ? (v / d).toFixed(1) : v) + u;
function paintRange(r) { r.style.setProperty("--p", ((r.value - r.min) / (r.max - r.min)) * 100 + "%"); }

async function loadProfiles() { try { S.profiles = await API.profileList(); } catch (_) { S.profiles = []; } }
async function profileAction(act, n) {
  try {
    if (act === "save") { const name = ($("#profName").value || "").trim(); if (!name) return; await persist(false); await API.profileSave(name); toast(t("toast.prof")); }
    if (act === "load") { await API.profileLoad(n); await reloadSettingsForce(); toast(t("toast.profl")); }
    if (act === "del") await API.profileDelete(n);
  } catch (e) { toast(String(e)); }
  await loadProfiles(); renderSettings();
}
async function reloadSettingsForce() {
  const r = await API.settingsLoad(); S.ini = r.ini || {}; if (S.ini.zielfernrohr === "1") S.ini.zielfernrohr = "0";
  for (const k of Object.keys(S.ini)) { if (S.ini[k] === "true") S.ini[k] = "1"; else if (S.ini[k] === "false") S.ini[k] = "0"; } if (S.ini.zielfernrohr === "1") S.ini.zielfernrohr = "0";
  S.saved = JSON.stringify([S.ini, S.start]); renderSettings(); dirty();
}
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
    const g = e.target.closest("[data-go]"); if (g) { if (g.dataset.go === "upd" && S.updInfo) showUpdateDialog(S.updInfo); else go(g.dataset.go); return; }
    const u = e.target.closest("[data-url]"); if (u) { API.openUrl(u.dataset.url); return; }
    const nb = e.target.closest("#nav button[data-view]"); if (nb) { go(nb.dataset.view); return; }
    const q = e.target.closest("#quick .tog"); if (q) { quickToggle(q.dataset.q); return; }
    const ed = e.target.closest("#edSwitch [data-edsel]"); if (ed) { S.start.edition = ed.dataset.edsel; persist(false); renderHome(); return; }
    const ms = e.target.closest("[data-srv]"); if (ms) { S.sel = ms.dataset.srv; go("online"); renderOnline(); return; }
    const fav = e.target.closest("[data-fav]"); if (fav) { e.stopPropagation(); toggleFav(fav.dataset.fav); return; }
    const row = e.target.closest("#srvBody tr[data-addr]"); if (row) { S.sel = row.dataset.addr; renderOnline(); return; }
    const th = e.target.closest("th[data-s]"); if (th) { S.sort = { k: th.dataset.s, d: S.sort.k === th.dataset.s ? -S.sort.d : th.dataset.s === "ping" || th.dataset.s === "name" ? 1 : -1 }; renderOnline(); return; }
    const fb = e.target.closest("#srvFilt button"); if (fb) { const f = fb.dataset.f; S.filt.has(f) ? S.filt.delete(f) : S.filt.add(f); renderOnline(); return; }
    const pr = e.target.closest("#setBody [data-preset]"); if (pr) { preset(parseInt(pr.dataset.preset, 10)); return; }
    const pf = e.target.closest("#setBody [data-prof]"); if (pf) { profileAction(pf.dataset.prof, pf.dataset.n); return; }
    const tb = e.target.closest("#setTabs button"); if (tb) { S.setTab = tb.dataset.tab; renderSettings(); return; }
    const tg = e.target.closest("#setBody .tog"); if (tg) { setV(tg.dataset.k, !isOn(tg.dataset.k)); renderSettings(); return; }
    const sg = e.target.closest("#setBody .seg[data-k] button"); if (sg) { const k = sg.parentElement.dataset.k; setV(k, sg.dataset.v); if (k === "sprache") { lang = detectLang(); applyLang(); } else renderSettings(); return; }
    const ac = e.target.closest("[data-act]"); if (ac) { const a = ac.dataset.act; if (a === "setup") openSetup(); else if (a === "apk") openApk(); else if (a === "shortcut") API.shortcut().then(() => toast("✓")); else API.open(a); }
  });
  document.addEventListener("input", (e) => {
    const r = e.target.closest("#setBody input[type=range]");
    if (r) { paintRange(r); r.nextElementSibling.textContent = fmtR(+r.value, +r.dataset.div, r.dataset.unit); setV(r.dataset.k, r.value); }
    if (e.target.id === "srvSearch") renderOnline();
  });
  $("#playBtn").onclick = play;
  $("#srvRefresh").onclick = loadServers;
  $("#srvAdd").onclick = () => { const a = $("#srvDirect").value.trim(); if (!a) return; if (!S.extra.includes(a)) S.extra.push(a); S.sel = a; $("#srvDirect").value = ""; loadServers(); };
  $("#srvDirect").addEventListener("keydown", (e) => e.key === "Enter" && $("#srvAdd").click());
  $("#playerName").addEventListener("change", (e) => { S.ini.online_name = e.target.value.trim(); persist(false); });
  $("#hBtn").onclick = toggleHost;
  $("#pwOk").onclick = () => { $("#pwDlg").classList.remove("on"); join(join.pending, $("#pwInp").value, join.lobby); };
  $("#pwCancel").onclick = () => $("#pwDlg").classList.remove("on");
  $("#pwInp").addEventListener("keydown", (e) => e.key === "Enter" && $("#pwOk").click());
  $("#setSave").onclick = () => persist(true);
  $("#setReset").onclick = () => { const keep = ["online_name", "online_server", "online_passwort", "online_favoriten", "sprache", "texturpakete"];
    for (const k of Object.keys(DEF)) if (!keep.includes(k)) S.ini[k] = DEF[k]; S.start = { ...DEF_START, renderer: S.start.renderer, editions: S.start.editions, edition: S.start.edition }; renderSettings(); dirty(); };
  $("#langBtn").onclick = () => { lang = lang === "de" ? "en" : "de"; S.ini.sprache = lang === "de" ? "1" : "0"; persist(false); applyLang(); };
  $("#wMin").onclick = () => API.minimize(); $("#wClose").onclick = () => API.close();
  document.addEventListener("keydown", (e) => {
    if (e.target.closest("input")) return;
    if (e.key === "Enter" && $("#v-home").classList.contains("on") && !$(".overlay.on")) play();
    if (e.key === "Escape") $$(".overlay.on").forEach((o) => o.id !== "setup" && o.classList.remove("on"));
  });
  API.on("setup", setupEvent);
  API.on("apk", apkEvent);
  API.on("game", (g) => {
    S.running = g.state === "running"; renderHome();
    if (g.state === "exited") reloadSettings();
    if (g.state === "exited" && g.code && g.tail) {
      $("#setupBox").innerHTML = `<h3 class="err">${t("toast.exit", { c: g.code })}</h3><div class="logbox" style="max-height:260px">${esc(g.tail)}</div>
        <div style="display:flex;gap:10px;justify-content:flex-end;margin-top:14px"><button class="btn" data-act="log">${t("s.log")}</button><button class="btn hot" id="exOk">OK</button></div>`;
      $("#setup").classList.add("on"); $("#exOk").onclick = () => $("#setup").classList.remove("on");
    } else if (g.state === "exited" && g.code) toast(t("toast.exit", { c: g.code }), 6000);
  });
}


// ---------------- Controller navigation (Steam Deck, gamepads) ----------------
// Rebuilt for 1.4.4 (user report: stuck at some points, needed the mouse again, did not scroll everywhere):
//  * every clickable thing counts (news links, server rows, feed entries, setup cards), not only buttons
//  * the highlight survives re-renders (a toggle redraws the page): it is found again by a stable key, otherwise the
//    nearest control to where it was
//  * nothing to go to in that direction: the page scrolls instead (long news, the bottom of the settings); the right
//    stick scrolls freely
//  * text fields: A starts typing (Steam + X opens the Deck keyboard), B / D-pad up/down leave the field
//  * Deck trackpads and gyro send tiny mouse moves: only a real mouse move hides the highlight
// D-pad / left stick = move, A = press, B = back, X = refresh (online), Start = play, L1/R1 = main pages,
// L2/R2 = sub pages (settings), right stick = scroll. Arrow keys, Enter, Escape, PageUp/PageDown do the same.
const GP = { cur: null, key: "", pos: null, held: {}, next: {}, raf: 0, lastPad: 0, mouse: null, hint: null };
const gpSel = ['button:not([disabled])', '.tog', 'input:not([type=hidden]):not([disabled])', 'select', 'a[href]', '[data-go]', '[data-url]',
  '[data-srv]', '#srvBody tr[data-addr]', 'th[data-s]', '.edc', '[tabindex]:not([tabindex="-1"])'].join(",");
const gpKeyAttrs = ["id", "data-k", "data-v", "data-tab", "data-view", "data-addr", "data-fav", "data-srv", "data-go", "data-url", "data-act",
  "data-preset", "data-prof", "data-n", "data-q", "data-edsel", "data-f", "data-s", "data-join", "data-ed"];
function gpShown(el) {
  if (el.closest(".view") && !el.closest(".view.on")) return false;
  const ov = el.closest(".overlay"); if (ov && !ov.classList.contains("on")) return false;
  const r = el.getBoundingClientRect(); if (r.width < 2 || r.height < 2) return false;
  const cs = getComputedStyle(el); return cs.visibility !== "hidden" && cs.display !== "none" && cs.pointerEvents !== "none";
}
function gpScope() { return [...document.querySelectorAll(".overlay.on")].pop() || document; }
function gpItems() { return [...gpScope().querySelectorAll(gpSel)].filter((e) => !e.matches("#wMin, #wClose") && gpShown(e)); }   // closing stays with Steam / the mouse
function gpKey(el) {
  if (!el) return "";
  let k = el.tagName + "|" + gpKeyAttrs.map((a) => el.getAttribute(a) || "").join("|");
  const p = el.parentElement && el.parentElement.closest("[data-k],[id]"); if (p) k += "|" + (p.getAttribute("data-k") || p.id);
  if (!gpKeyAttrs.some((a) => el.hasAttribute(a))) k += "|" + (el.textContent || "").trim().slice(0, 40);
  return k;
}
function gpCenter(el) { const r = el.getBoundingClientRect(); return { x: r.left + r.width / 2, y: r.top + r.height / 2 }; }
function gpScroller(el) {   // the scrolling box the control sits in (a view, a dialog, a log box)
  for (let n = el; n && n !== document.body; n = n.parentElement) {
    const cs = getComputedStyle(n); if (/(auto|scroll)/.test(cs.overflowY) && n.scrollHeight > n.clientHeight + 2) return n;
  }
  return document.querySelector(".overlay.on .dialog") || document.querySelector(".view.on");
}
function gpShowHint(on) {
  if (!GP.hint) {
    GP.hint = document.createElement("div"); GP.hint.className = "gphint"; document.body.appendChild(GP.hint);
  }
  GP.hint.innerHTML = lang === "de" ? "<b>A</b> Auswählen · <b>B</b> Zurück · <b>L1/R1</b> Seiten · <b>L2/R2</b> Reiter · <b>R-Stick</b> Scrollen"
    : "<b>A</b> Select · <b>B</b> Back · <b>L1/R1</b> Pages · <b>L2/R2</b> Tabs · <b>R stick</b> Scroll";
  GP.hint.classList.toggle("on", on);
}
function gpSet(el, scroll = true) {
  if (GP.cur && GP.cur !== el) GP.cur.classList.remove("gpf");
  GP.cur = el; if (!el) { GP.key = ""; return; }
  GP.key = gpKey(el); GP.pos = gpCenter(el);
  el.classList.add("gpf");
  if (scroll) el.scrollIntoView({ block: "center", inline: "nearest", behavior: "smooth" });
  if (el.matches("button, select, [tabindex]")) el.focus({ preventScroll: true });
  else if (document.activeElement && document.activeElement !== document.body && !document.activeElement.matches("input, textarea")) document.activeElement.blur();
  document.body.classList.add("gp");
}
function gpDefault(all) {
  const ov = document.querySelector(".overlay.on");
  if (ov) return ov.querySelector("button.hot") && all.includes(ov.querySelector("button.hot")) ? ov.querySelector("button.hot") : all[0];
  const v = document.querySelector(".view.on");
  const pick = { "v-home": "#playBtn", "v-online": "#srvBody tr[data-addr], #srvRefresh", "v-news": "#newsList [data-url]", "v-settings": "#setTabs button.on" }[v && v.id];
  const p = pick && document.querySelector(pick); return p && all.includes(p) ? p : (all.find((e) => !e.closest("header")) || all[0]);
}
function gpRestore() {   // after a re-render the highlighted element is gone: find it again
  if (GP.cur && GP.cur.isConnected && gpShown(GP.cur)) { GP.cur.classList.add("gpf"); return; }
  if (!GP.key) return;
  const all = gpItems(); let el = all.find((e) => gpKey(e) === GP.key);
  if (!el && GP.pos) { let bd = 1e9; for (const e of all) { const c = gpCenter(e), d = Math.hypot(c.x - GP.pos.x, c.y - GP.pos.y); if (d < bd) { bd = d; el = e; } } }
  if (el) gpSet(el, false);
}
function gpScroll(dy) { const s = gpScroller(GP.cur || document.querySelector(".view.on")); if (s) s.scrollBy({ top: dy, behavior: "auto" }); }
function gpMove(dx, dy) {
  const all = gpItems(); if (!all.length) { if (dy) gpScroll(dy * 160); return; }
  gpRestore();
  if (!GP.cur || !all.includes(GP.cur)) { gpSet(gpDefault(all)); return; }
  const c = GP.cur;
  if (c.matches("input[type=range]") && dx) {
    const st = parseFloat(c.step) || 1; c.value = Math.min(parseFloat(c.max), Math.max(parseFloat(c.min), parseFloat(c.value) + dx * st));
    c.dispatchEvent(new Event("input", { bubbles: true })); c.dispatchEvent(new Event("change", { bubbles: true })); return;
  }
  if (c.matches("select") && dx) {
    c.selectedIndex = Math.min(c.options.length - 1, Math.max(0, c.selectedIndex + dx)); c.dispatchEvent(new Event("change", { bubbles: true })); return;
  }
  if (c.matches("input:not([type=range]), textarea") && document.activeElement === c) c.blur();
  const a = c.getBoundingClientRect(), ax = a.left + a.width / 2, ay = a.top + a.height / 2;
  let best = null, bs = 1e9;
  for (const el of all) {
    if (el === c || el.contains(c)) continue;   // not the row the control sits in
    const b = el.getBoundingClientRect(), bx = b.left + b.width / 2, by = b.top + b.height / 2;
    // overlap on the cross axis counts as "in line" (rows of toggles, button bars, table rows)
    const vor = dx ? (dx > 0 ? b.left - a.right : a.left - b.right) : (dy > 0 ? b.top - a.bottom : a.top - b.bottom);
    const vorC = dx ? (bx - ax) * dx : (by - ay) * dy; if (vorC <= 2) continue;
    const ueber = dx ? Math.min(a.bottom, b.bottom) - Math.max(a.top, b.top) : Math.min(a.right, b.right) - Math.max(a.left, b.left);
    const quer = ueber > 0 ? 0 : (dx ? Math.abs(by - ay) : Math.abs(bx - ax));
    if (ueber <= 0 && quer > Math.abs(vorC) * (dx ? 1.2 : 3)) continue;   // only within a cone in that direction, no jumps across the window
    const sc = Math.max(vor, 0) + vorC * 0.1 + quer * 2.2; if (sc < bs) { bs = sc; best = el; }
  }
  if (best) {
    // a long gap (text, pictures) between here and the next control: scroll the text first so it can be read
    const s = gpScroller(c);
    if (dy && s && s !== document.body) {
      const br = best.getBoundingClientRect(), sr = s.getBoundingClientRect();
      const weg = dy > 0 ? br.top - sr.bottom : sr.top - br.bottom;
      if (weg > sr.height * 0.6 && (dy > 0 ? s.scrollTop + s.clientHeight < s.scrollHeight - 2 : s.scrollTop > 0)) { gpScroll(dy * sr.height * 0.6); return; }
    }
    gpSet(best);
  } else if (dy) {
    // nothing straight below/above: scroll on; at the end of the page take the nearest control in that direction
    // anywhere in the row (the Save bar under a two-column page)
    const s = gpScroller(c); const kannS = s && (dy > 0 ? s.scrollTop + s.clientHeight < s.scrollHeight - 2 : s.scrollTop > 0);
    if (kannS) { gpScroll(dy * 200); return; }
    let nb = null, nd = 1e9;
    for (const el of all) { if (el === c || el.contains(c)) continue; const b = el.getBoundingClientRect(); const d = dy > 0 ? b.top - a.bottom : a.top - b.bottom; if (d > -2 && d < nd) { nd = d; nb = el; } }
    if (nb) gpSet(nb);
  }
}
function gpPress() {
  gpRestore();
  if (!GP.cur || !gpItems().includes(GP.cur)) { gpMove(0, 0); return; }
  const c = GP.cur;
  if (c.matches("input:not([type=range]):not([type=checkbox]), textarea")) {
    if (document.activeElement === c) { c.blur(); return; }
    c.focus(); if (S.status && S.status.platform === "steamdeck") toast(lang === "de" ? "Steam + X öffnet die Tastatur" : "Steam + X opens the keyboard", 3500);
    return;
  }
  if (c.matches("select")) { c.selectedIndex = (c.selectedIndex + 1) % c.options.length; c.dispatchEvent(new Event("change", { bubbles: true })); return; }
  c.click();
  setTimeout(gpRestore, 0); setTimeout(gpRestore, 120);
}
function gpBack() {
  const a = document.activeElement;
  if (a && a.matches("input, textarea") && a !== document.body) { a.blur(); return; }
  const ov = [...$$(".overlay.on")].filter((o) => o.id !== "setup" || !o.querySelector(".prog"));
  if (ov.length) { const o = ov.pop(); const c = o.querySelector("#suCancel, #pwCancel, #updLater, #stLater, #finClose, #exOk, #updBg"); if (c) c.click(); else o.classList.remove("on"); GP.cur = null; setTimeout(() => gpMove(0, 0), 0); return; }
  if (!$("#v-home").classList.contains("on")) { const h = $('#nav button[data-view="home"]'); if (h) h.click(); setTimeout(() => gpSet($("#playBtn")), 0); }
}
function gpPage(d) {
  if ($(".overlay.on")) return;
  const tabs = [...$$("#nav button[data-view]")]; const i = tabs.findIndex((b) => b.classList.contains("on"));
  const n = tabs[(i + d + tabs.length) % tabs.length]; if (n) { n.click(); GP.cur = null; GP.key = ""; setTimeout(() => gpMove(0, 0), 0); }
}
function gpSubPage(d) {
  if ($(".overlay.on") || !$("#v-settings").classList.contains("on")) return;
  const tabs = [...$$("#setTabs button")]; const i = tabs.findIndex((b) => b.classList.contains("on"));
  const n = tabs[(i + d + tabs.length) % tabs.length]; if (n) { n.click(); setTimeout(() => { const t2 = $("#setTabs button.on"); if (t2) gpSet(t2); }, 0); }
}
function gpTick() {
  const pads = navigator.getGamepads ? [...navigator.getGamepads()].filter(Boolean) : [];
  const now = {}; let sy = 0;
  for (const p of pads) {
    const b = (i) => p.buttons[i] && (p.buttons[i].pressed || p.buttons[i].value > 0.5);
    const ax = p.axes[0] || 0, ay = p.axes[1] || 0, ry = p.axes[3] || 0;
    const halt = (k, v) => GP.held[k] ? v > 0.35 : v > 0.6;   // hysteresis: no flicker at the edge of the stick
    now.up = now.up || b(12) || halt("up", -ay); now.down = now.down || b(13) || halt("down", ay);
    now.left = now.left || b(14) || halt("left", -ax); now.right = now.right || b(15) || halt("right", ax);
    now.a = now.a || b(0); now.b = now.b || b(1); now.x = now.x || b(2); now.start = now.start || b(9);
    now.l1 = now.l1 || b(4); now.r1 = now.r1 || b(5); now.l2 = now.l2 || b(6); now.r2 = now.r2 || b(7);
    if (Math.abs(ry) > 0.2) sy = ry;
  }
  const t0 = performance.now();
  // 1.5.1 hotfix (YouTube report: ~40 browser tabs after 30 minutes of play): the browser engine reports the gamepad also
  // while the launcher is in the background, so the presses in the game clicked links here. Controller input only counts
  // while no game is running, the window is visible and (where the platform reports it) focused, and for 1.5 s after
  // the game has ended. Buttons held meanwhile are taken as the new state, so nothing fires when control comes back.
  if (S.running) GP.ruheBis = t0 + 1500;
  if (S.running || document.hidden || GP.blurred || t0 < (GP.ruheBis || 0)) { GP.held = now; GP.raf = requestAnimationFrame(gpTick); return; }
  if (Object.values(now).some(Boolean) || sy) { if (!GP.lastPad || t0 - GP.lastPad > 4000) { gpShowHint(true); gpRestore(); } GP.lastPad = t0; }
  const flanke = (k) => now[k] && !GP.held[k];
  for (const [k, dx, dy] of [["up", 0, -1], ["down", 0, 1], ["left", -1, 0], ["right", 1, 0]]) {
    if (flanke(k)) { gpMove(dx, dy); GP.next[k] = t0 + 380; }
    else if (now[k] && t0 >= (GP.next[k] || 0)) { gpMove(dx, dy); GP.next[k] = t0 + 110; }
  }
  if (sy) gpScroll(Math.sign(sy) * Math.pow(Math.abs(sy), 1.6) * 22);
  if (flanke("a")) gpPress();
  if (flanke("b")) gpBack();
  if (flanke("x") && $("#v-online").classList.contains("on") && !$(".overlay.on")) $("#srvRefresh").click();
  if (flanke("start") && $("#v-home").classList.contains("on") && !$(".overlay.on")) play();
  if (flanke("l1")) gpPage(-1);
  if (flanke("r1")) gpPage(1);
  if (flanke("l2")) gpSubPage(-1);
  if (flanke("r2")) gpSubPage(1);
  GP.held = now;
  GP.raf = requestAnimationFrame(gpTick);
}
function gpInit() {
  if (!GP.raf) GP.raf = requestAnimationFrame(gpTick);
  // window focus (Windows/Linux desktop): no controller input while another window is in front. Platforms that never send
  // blur (Steam Deck Game Mode) are not affected.
  window.addEventListener("blur", () => { GP.blurred = true; });
  window.addEventListener("focus", () => { GP.blurred = false; GP.ruheBis = performance.now() + 300; });
  // re-renders (toggle, tab, server list refresh) replace the DOM: put the highlight back on the same control
  new MutationObserver(() => { if (GP.cur && !GP.cur.isConnected) requestAnimationFrame(gpRestore); }).observe(document.body, { childList: true, subtree: true });
  document.addEventListener("keydown", (e) => {
    const inField = e.target.closest && e.target.closest("input:not([type=range]), textarea");
    if (inField) {
      if (e.key === "Escape" || ((e.key === "ArrowUp" || e.key === "ArrowDown") && e.target.type !== "number")) { e.preventDefault(); e.target.blur(); if (e.key !== "Escape") gpMove(0, e.key === "ArrowUp" ? -1 : 1); }
      return;
    }
    const m = { ArrowUp: [0, -1], ArrowDown: [0, 1], ArrowLeft: [-1, 0], ArrowRight: [1, 0] }[e.key];
    if (m) { e.preventDefault(); GP.lastPad = performance.now(); gpMove(m[0], m[1]); }
    else if ((e.key === " " || e.key === "Enter") && GP.cur) { e.preventDefault(); gpPress(); }
    else if (e.key === "Escape") { e.preventDefault(); gpBack(); }
    else if (e.key === "PageDown" || e.key === "PageUp") { e.preventDefault(); gpScroll((e.key === "PageDown" ? 1 : -1) * 400); }
  });
  // only a real mouse move hides the highlight (the Deck's trackpads and gyro send tiny moves all the time)
  document.addEventListener("mousemove", (e) => {
    const t = performance.now();
    if (!GP.mouse || t - GP.mouse.t > 300) { GP.mouse = { x: e.screenX, y: e.screenY, t }; return; }
    if (Math.hypot(e.screenX - GP.mouse.x, e.screenY - GP.mouse.y) < 40 || t - GP.lastPad < 1500) return;
    GP.mouse = null;
    if (GP.cur && !(GP.cur.matches("input") && document.activeElement === GP.cur)) { GP.cur.classList.remove("gpf"); GP.cur = null; GP.key = ""; }
    document.body.classList.remove("gp");
    gpShowHint(false);
  });
}

// ---------------- Automatische Updates ----------------
// Normal updates install by themselves on start (only changed files, checked by hash, saves backed up first).
// Updates that need a new setup ("critical") ask first. After a "rebuild" update the game is linked again with the
// disc image remembered from the last setup.
const U = { active: false, pct: 0, step: "", t0: 0, ver: "", dlDone: 0, dlTotal: 0, dlT0: 0, timer: 0 };
const mb = (n) => (n / 1048576).toFixed(n >= 104857600 ? 0 : 1) + " MB";
let updListener = false;
async function autoUpdate() {
  let u; try { u = await API.updateCheck(); } catch (_) { return; }
  if (!u || !u.available || S.running || P.active || U.active) return;
  S.update = "v" + u.version; S.updInfo = u; renderHome();
  showUpdateDialog(u);
}
// pop-up: update now or play the current version first (a critical update can still be put off, but not skipped when playing)
function showUpdateDialog(u) {
  const txt = u.critical ? t("upd.crit", { v: u.version }) : t("upd.ask", { v: u.version, mb: mb(u.download || u.bytes || 0) });
  const facts = t("upd.facts", { dl: mb(u.download || u.bytes || 0) + " (" + t(u.delta ? "upd.pkgDelta" : "upd.pkgFull") + ")", n: u.changed || 0 });
  const canOld = S.status.ready;
  $("#setupBox").innerHTML = `<h3>${t("upd.title")}: v${esc(u.version)}</h3><p>${esc(txt)}</p><p class="sub" style="margin:6px 0 0">${esc(facts)}</p><p class="sub" style="margin:6px 0 0">${esc(t("upd.what"))}</p>${u.notes ? `<div class="sub" style="margin-top:8px"><b>${t("upd.notes")}</b></div><div class="body" style="max-height:240px;overflow:auto">${md(u.notes)}</div>` : ""}
    <div style="display:flex;gap:10px;justify-content:flex-end;margin-top:14px"><button class="btn ghost" id="updLater">${t("upd.later")}</button>${canOld ? `<button class="btn" id="updOld">${t("upd.playOld")}</button>` : ""}<button class="btn hot" id="updNow">${t("upd.install")}</button></div>`;
  $("#setup").classList.add("on");
  const close = () => $("#setup").classList.remove("on");
  $("#updLater").onclick = close;
  if (canOld) $("#updOld").onclick = () => { close(); playNow(); };
  $("#updNow").onclick = () => { close(); installUpdate(u); };
}
// game code was replaced by an update: link the game again with the disc image of the last setup
async function startRelink() {
  const iso = await API.lastIso();
  if (!iso) { openSetup(); return; }
  toast(t("upd.rebuild"), 8000); go("home");
  Object.assign(P, { active: true, pct: 0, step: "", t0: Date.now(), stepT0: Date.now(), failed: "", log: "" });
  clearInterval(P.timer); P.timer = setInterval(renderHome, 500); renderHome();
  try { await API.setup(iso); } catch (er) { setupEvent({ kind: "error", value: String(er) }); }
}
function showStale() {
  $("#setupBox").innerHTML = `<h3>${t("upd.staleTitle")}</h3><p>${esc(t("upd.stale"))}</p>
    <div style="display:flex;gap:10px;justify-content:flex-end;margin-top:14px"><button class="btn ghost" id="stLater">${t("upd.later")}</button><button class="btn hot" id="stGo">${t("upd.relink")}</button></div>`;
  $("#setup").classList.add("on");
  $("#stLater").onclick = () => $("#setup").classList.remove("on");
  $("#stGo").onclick = () => { $("#setup").classList.remove("on"); startRelink(); };
}
function showUpdateDone(v) {
  $("#setupBox").innerHTML = `<h3>${t("upd.finTitle")}</h3><p>${esc(t("upd.fin", { v: "v" + v }))}</p>
    <div style="display:flex;gap:10px;justify-content:flex-end;margin-top:14px"><button class="btn ghost" id="finClose">${t("su.close")}</button><button class="btn hot" id="finPlay">${t("play")}</button></div>`;
  $("#setup").classList.add("on");
  $("#finClose").onclick = () => $("#setup").classList.remove("on");
  $("#finPlay").onclick = () => { $("#setup").classList.remove("on"); play(); };
}
const UPD_STEPS = ["backup", "download", "verify", "install", "finish"];
function updDetail(st) {
  if (st === "backup") return U.backupN != null ? t("upd.saved", { n: U.backupN }) : "";
  if (st === "download") {
    if (!U.dlDone) return t(U.delta ? "upd.pkgDelta" : "upd.pkgFull");
    const sec = Math.max(0.5, (Date.now() - U.dlT0) / 1000), sp = U.dlDone / sec;
    const left = U.dlTotal && sp > 0 ? (U.dlTotal - U.dlDone) / sp : null;
    return `${mb(U.dlDone)}${U.dlTotal ? " / " + mb(U.dlTotal) : ""} · ${mb(sp)}/s${left != null ? " · " + t("upd.left") + " ~" + mmss(left) : ""}`;
  }
  if (st === "verify" || st === "install") return U.fileI ? `${t("upd.files", { i: U.fileI, n: U.fileN })} · ${U.file}` : "";
  return "";
}
function renderUpdDlg() {
  if (!U.dlg) return;
  const cur = UPD_STEPS.indexOf(U.step || "backup");
  const rows = UPD_STEPS.map((st, i) => {
    const done = i < cur || (st === "finish" && !U.active), now = i === cur && U.active;
    const icon = done ? "✓" : now ? "●" : "○";
    const det = now || (done && st === "backup") ? updDetail(st) : done && st === "download" && U.dlTotal ? mb(U.dlTotal) : done && (st === "verify" || st === "install") && U.fileN ? t("upd.files", { i: U.fileN, n: U.fileN }) : "";
    return `<div class="ustep ${done ? "done" : now ? "now" : ""}"><span class="ui">${icon}</span><span class="un">${esc(t("upd.s." + st))}</span><span class="ud">${esc(det)}</span></div>`;
  }).join("");
  const el = (Date.now() - U.t0) / 1000, rest = U.pct > 5 ? el * (100 - U.pct) / U.pct : null;
  $("#setupBox").innerHTML = `<h3>${esc(t("upd.head", { v: "v" + U.ver }))}</h3><div class="usteps">${rows}</div>
    <div class="pbar" style="margin-top:12px"><i style="width:${U.pct}%"></i></div>
    <div class="sub" style="display:flex;gap:18px;margin-top:6px"><span>${t("pg.total")}: <b>${U.pct} %</b></span><span>${t("pg.elapsed")}: <b>${mmss(el)}</b></span><span>${t("pg.remain")}: <b>${rest == null ? "…" : "~" + mmss(rest)}</b></span></div>
    <div style="display:flex;justify-content:flex-end;margin-top:14px"><button class="btn ghost" id="updBg">${t("upd.bg")}</button></div>`;
  $("#setup").classList.add("on");
  $("#updBg").onclick = () => { U.dlg = false; $("#setup").classList.remove("on"); };
}
function installUpdate(u) {
  if (U.active) return;
  go("home");
  Object.assign(U, { active: true, pct: 0, step: "backup", t0: Date.now(), ver: u.version, dlDone: 0, dlTotal: 0, dlT0: 0, backupN: null, fileI: 0, fileN: 0, file: "", delta: !!u.delta, dlg: true });
  renderUpdDlg();
  clearInterval(U.timer); U.timer = setInterval(renderHome, 500); renderHome();
  const stop = () => { clearInterval(U.timer); U.active = false; renderHome(); };
  if (!updListener) { updListener = true; API.on("update", (e) => updateEvent(e)); }
  U.u = u;
  API.updateInstall().catch((er) => { stop(); toast(t("upd.fail", { e: String(er) }), 9000); });
}
async function updateEvent(e) {
  const u = U.u || {};
  if (e.kind === "step") { U.step = e.value; if (e.value === "download") U.dlT0 = Date.now(); if (e.value === "verify" || e.value === "install") { U.fileI = 0; U.file = ""; } }
  else if (e.kind === "pct") U.pct = Math.max(U.pct, Math.min(100, parseInt(e.value, 10) || 0));
  else if (e.kind === "file") { const m = String(e.value).match(/^(\d+)\/(\d+)\/(.*)$/); if (m) { U.fileI = +m[1]; U.fileN = +m[2]; U.file = m[3].split("/").pop(); } }
  else if (e.kind === "info") { const v = String(e.value); if (v.startsWith("backup:")) U.backupN = +v.slice(7); }
  else if (e.kind === "dl") { const [d, tot] = String(e.value).split("/").map(Number); U.dlDone = d || 0; U.dlTotal = tot || 0; }
  else if (e.kind === "done") {
    clearInterval(U.timer); U.active = false; U.pct = 100; U.dlg = false; $("#setup").classList.remove("on");
    S.update = ""; S.updInfo = null; await refreshStatus(); renderHome();
    const flags = String(e.value || "");
    if (flags.includes("rebuild") && !flags.includes("restart")) { await startRelink(); return; }
    if (flags.includes("restart")) {
      try { localStorage.setItem("ts2UpdDone", u.version || ""); } catch (_) {}
      toast(t("upd.restart"), 3000); setTimeout(() => API.restart(), 2500); return;
    }
    showUpdateDone(u.version || "");
  } else if (e.kind === "error") {
    clearInterval(U.timer); U.active = false; U.dlg = false; $("#setup").classList.remove("on"); renderHome();
    toast(t("upd.fail", { e: e.value }), 9000);
  }
  if (U.active) renderHome();
}

(async function init() {
  wire();
  gpInit();   // controller navigation (1.4.3, issue #34)
  window.addEventListener("focus", () => { reloadSettings(); });
  try { const r = await API.settingsLoad(); S.ini = r.ini || {}; for (const k of Object.keys(S.ini)) { if (S.ini[k] === "true") S.ini[k] = "1"; else if (S.ini[k] === "false") S.ini[k] = "0"; } S.start = { ...DEF_START, ...(r.start || {}) }; S.start.editions = "both"; } catch (e) { S.start = { ...DEF_START }; }
  await loadProfiles();
  S.start.editions = "both";
  S.saved = JSON.stringify([S.ini, S.start]);
  $("#playerName").value = S.ini.online_name || "";
  lang = detectLang();
  try { S.hosting = await API.hostRunning(); } catch (_) {}
  await refreshStatus();
  applyLang();
  loadNews();
  loadServers();
  let fertig = ""; try { fertig = localStorage.getItem("ts2UpdDone") || ""; localStorage.removeItem("ts2UpdDone"); } catch (_) {}
  if (S.status.ready && S.status.stale) showStale();
  else if (fertig) showUpdateDone(fertig); else setTimeout(autoUpdate, 1500);
})();

// Background: Chicago and Planet X take turns, one per launcher start (remembered in the launcher's own storage;
// without storage the second decides, so it still changes)
(function () {
  const bilder = ["img/bg_a.jpg", "img/bg_b.jpg"];
  let i = 0;
  try { i = (parseInt(localStorage.getItem("ts2_bg") || "-1", 10) + 1) % bilder.length; localStorage.setItem("ts2_bg", String(i)); }
  catch (e) { i = Math.floor(Date.now() / 1000) % bilder.length; }
  const el = document.querySelector(".bgimg");
  if (el) el.style.backgroundImage = `url(${bilder[i]})`;
})();
