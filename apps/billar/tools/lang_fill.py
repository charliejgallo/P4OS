#!/usr/bin/env python3
"""BILLAR - fills the English and German catalogues of demo.billar from the
template gen_lang.py wrote (HANDOFF-APPS.md, section 6):

    cp -R lang <scratch>/lang
    python3 tools/gen_lang.py --out <scratch>/lang template en   # and de
    python3 apps/billar/tools/lang_fill.py <scratch>/lang lang

Keys it does not know stay untranslated (it says which)."""
import sys, os

T = {
 "Recta a la esquina": ("Straight into the corner", "Gerade in die Ecke"),
 "Tiro recto: la 1 a la tronera de la esquina.": ("A straight shot: the 1 into the corner pocket.", "Ein gerader Stoß: die 1 in die Ecktasche."),
 "Corte a 30 grados": ("A 30 degree cut", "Ein Schnitt von 30 Grad"),
 "Pegale de costado a la 1 para que vaya a la esquina.": ("Hit the 1 on its side so it goes into the corner.", "Triff die 1 seitlich, damit sie in die Ecke geht."),
 "Corte fino": ("A thin cut", "Ein dünner Schnitt"),
 "Un corte de 60 grados: apenas rozá la 1.": ("A 60 degree cut: just graze the 1.", "Ein Schnitt von 60 Grad: streif die 1 nur."),
 "Golpe seco": ("Stop shot", "Stoppball"),
 "Metela y que la blanca quede donde estaba la 1.": ("Pot it and leave the cue ball where the 1 was.", "Versenke sie und lass die Weiße dort, wo die 1 lag."),
 "Retroceso": ("Draw", "Rückläufer"),
 "Pegale abajo a la blanca: que vuelva después del golpe.": ("Hit the cue ball low: it comes back after the hit.", "Triff die Weiße unten: sie kommt nach dem Stoß zurück."),
 "Corrido": ("Follow", "Nachläufer"),
 "Pegale arriba a la blanca: que siga detrás de la 1.": ("Hit the cue ball high: it follows the 1.", "Triff die Weiße oben: sie läuft der 1 nach."),
 "Por la banda": ("Bank shot", "Über die Bande"),
 "La 1 a la tronera del medio de enfrente, de rebote.": ("The 1 into the far side pocket, off the cushion.", "Die 1 über die Bande in die gegenüberliegende Mitteltasche."),
 "Combinación": ("Combination", "Kombination"),
 "La blanca a la 1, la 1 a la 2, la 2 a la esquina.": ("The cue ball to the 1, the 1 to the 2, the 2 into the corner.", "Die Weiße auf die 1, die 1 auf die 2, die 2 in die Ecke."),
 "Bola tapada": ("Snookered", "Gesnookert"),
 "La 2 tapa el camino: tocá la 1 primero, por la banda.": ("The 2 is in the way: hit the 1 first, off a cushion.", "Die 2 ist im Weg: triff zuerst die 1, über die Bande."),
 "Tres bandas: el paraguas": ("Three cushions: the umbrella", "Dreiband: der Regenschirm"),
 "La blanca a la roja, tres bandas y a la amarilla.": ("The white to the red, three cushions and to the yellow.", "Die Weiße auf die Rote, drei Banden und auf die Gelbe."),
 "Tres bandas: la vuelta": ("Three cushions: around the table", "Dreiband: um den Tisch"),
 "Pegale fino a la roja y dale la vuelta a la mesa con efecto.": ("Hit the red thin and go round the table with side.", "Triff die Rote dünn und lauf mit Effet um den Tisch."),
 "¡Bien hecho!": ("Well done!", "Gut gemacht!"),
 "Casi: otra vez": ("Close: again", "Knapp: noch mal"),
 "Falta: no tocaste ninguna bola": ("Foul: you hit no ball", "Foul: keine Kugel getroffen"),
 "Falta: con la mesa abierta no se toca primero la 8": ("Foul: on an open table the 8 is not hit first", "Foul: bei offenem Tisch nicht zuerst die 8"),
 "Falta: primero tenías que tocar la 8": ("Foul: you had to hit the 8 first", "Foul: zuerst musste die 8 kommen"),
 "Falta: primero tenías que tocar una lisa": ("Foul: you had to hit a solid first", "Foul: zuerst musste eine Volle kommen"),
 "Falta: primero tenías que tocar una rayada": ("Foul: you had to hit a stripe first", "Foul: zuerst musste eine Halbe kommen"),
 "Falta: la blanca entró": ("Foul: the cue ball went in", "Foul: die Weiße ist gefallen"),
 "Falta: ninguna bola tocó una banda": ("Foul: no ball reached a cushion", "Foul: keine Kugel an der Bande"),
 "La 8 vuelve a su lugar": ("The 8 goes back on its spot", "Die 8 kommt auf ihren Punkt zurück"),
 "¡La 8 adentro!": ("The 8 is in!", "Die 8 ist drin!"),
 "La 8 entró con falta": ("The 8 went in on a foul", "Die 8 fiel mit einem Foul"),
 "La 8 entró antes de tiempo": ("The 8 went in too early", "Die 8 fiel zu früh"),
 "Lisas para %s": ("Solids for %s", "Volle für %s"),
 "Rayadas para %s": ("Stripes for %s", "Halbe für %s"),
 "Falta: primero tenías que tocar la %d": ("Foul: you had to hit the %d first", "Foul: zuerst musste die %d kommen"),
 "¡La 9 adentro!": ("The 9 is in!", "Die 9 ist drin!"),
 "Tres faltas seguidas": ("Three fouls in a row", "Drei Fouls in Folge"),
 "La 9 vuelve a su lugar": ("The 9 goes back on its spot", "Die 9 kommt auf ihren Punkt zurück"),
 "¡Carambola!": ("Carom!", "Karambolage!"),
 "Faltaron bandas": ("Not enough cushions", "Zu wenige Banden"),
 "Mesa limpia: otra vez": ("Table cleared: again", "Tisch leer: noch mal"),
 "Tiro %d de %d, bien %d de %d": ("Shot %d of %d, made %d of %d", "Stoß %d von %d, %d von %d geschafft"),
 "Práctica libre": ("Free practice", "Freies Training"),
 "Quedan %d bolas": ("%d balls left", "Noch %d Kugeln"),
 "Mesa abierta": ("Open table", "Offener Tisch"),
 "A la 8": ("On the 8", "Auf die 8"),
 "Faltas seguidas: %d": ("Fouls in a row: %d", "Fouls in Folge: %d"),
 "a %d": ("to %d", "bis %d"),
 "Más rápido": ("Faster", "Schneller"),
 "Tocá la mesa para apurar": ("Tap the table to hurry", "Tippe auf den Tisch zum Beschleunigen"),
 "La placa piensa...": ("The board is thinking...", "Das Board überlegt..."),
 "Tira la placa": ("The board shoots", "Das Board stößt"),
 "Bola en mano detrás de la línea: arrastrá la blanca": ("Ball in hand behind the line: drag the cue ball", "Ball in der Hand hinter der Linie: zieh die Weiße"),
 "Bola en mano: arrastrá la blanca": ("Ball in hand: drag the cue ball", "Ball in der Hand: zieh die Weiße"),
 "Saque: tirá fuerte a la punta": ("The break: hit the front ball hard", "Anstoß: kräftig auf die Spitze"),
 "Tira %s": ("%s to shoot", "%s ist am Stoß"),
 "3D": ("3D", "3D"),
 "Arriba": ("Top", "Oben"),
 "Detrás": ("Behind", "Dahinter"),
 "Bola 8, bola 9 y tres bandas": ("8-ball, 9-ball and three cushions", "8-Ball, 9-Ball und Dreiband"),
 "Contra la placa": ("Against the board", "Gegen das Board"),
 "De a dos": ("Two players", "Zu zweit"),
 "Práctica": ("Practice", "Training"),
 "Mesa": ("Table", "Tisch"),
 "Ajustes": ("Settings", "Einstellungen"),
 "Juego": ("Game", "Spiel"),
 "Bola 8": ("8-ball", "8-Ball"),
 "Bola 9": ("9-ball", "9-Ball"),
 "Tres bandas": ("Three cushions", "Dreiband"),
 "La placa juega": ("The board plays", "Das Board spielt"),
 "Principiante": ("Beginner", "Anfänger"),
 "Aficionado": ("Amateur", "Amateur"),
 "Bueno": ("Good", "Gut"),
 "Experto": ("Expert", "Experte"),
 "Carambolas para ganar": ("Points to win", "Punkte zum Sieg"),
 "Volver": ("Back", "Zurück"),
 "Jugar": ("Play", "Spielen"),
 "Libre, con las quince": ("Free, with all fifteen", "Frei, mit allen fünfzehn"),
 "Tiros armados": ("Set-up shots", "Aufgebaute Stöße"),
 "Madera": ("Wood", "Holz"),
 "Paño": ("Cloth", "Tuch"),
 "Listo": ("Done", "Fertig"),
 "Línea guía": ("Guide line", "Hilfslinie"),
 "No": ("Off", "Aus"),
 "Corta": ("Short", "Kurz"),
 "Larga": ("Long", "Lang"),
 "Sonido": ("Sound", "Ton"),
 "Sonido: sí": ("Sound: on", "Ton: an"),
 "Sonido: no": ("Sound: off", "Ton: aus"),
 "Roble": ("Oak", "Eiche"),
 "Nogal": ("Walnut", "Nussbaum"),
 "Caoba": ("Mahogany", "Mahagoni"),
 "Negra": ("Black", "Schwarz"),
 "Verde": ("Green", "Grün"),
 "Azul": ("Blue", "Blau"),
 "Bordó": ("Burgundy", "Bordeaux"),
 "Gris": ("Grey", "Grau"),
 "Turquesa": ("Teal", "Türkis"),
 "Vos": ("You", "Du"),
 "La placa": ("The board", "Das Board"),
 "Jugador 1": ("Player 1", "Spieler 1"),
 "Jugador 2": ("Player 2", "Spieler 2"),
 "Línea guía: no": ("Guide line: off", "Hilfslinie: aus"),
 "Línea guía: corta": ("Guide line: short", "Hilfslinie: kurz"),
 "Línea guía: larga": ("Guide line: long", "Hilfslinie: lang"),
 "Pausa": ("Pause", "Pause"),
 "Seguir": ("Resume", "Weiter"),
 "Tiro siguiente": ("Next shot", "Nächster Stoß"),
 "Tiro anterior": ("Previous shot", "Vorheriger Stoß"),
 "Empezar de nuevo": ("Start again", "Neu beginnen"),
 "Salir al menú": ("Back to the menu", "Zurück zum Menü"),
 "¡Ganaste!": ("You won!", "Gewonnen!"),
 "Ganó la placa": ("The board won", "Das Board hat gewonnen"),
 "¡Ganó %s!": ("%s won!", "%s hat gewonnen!"),
 "%d entradas, mejor serie %d": ("%d innings, best run %d", "%d Aufnahmen, beste Serie %d"),
 "Revancha": ("Rematch", "Revanche"),
 "Menú": ("Menu", "Menü"),
 "No hay memoria para el billar": ("Not enough memory for the billiards", "Nicht genug Speicher für das Billard"),
}

src, dst = sys.argv[1], sys.argv[2]
for i, code in enumerate(("en", "de")):
    p = os.path.join(src, code, "demo.billar.lang")
    out = []
    missing = []
    for line in open(p, encoding="utf-8"):
        if line.startswith("#") or "\t" not in line:
            out.append(line)
            continue
        k = line.rstrip("\n").split("\t")[0]
        if k in T:
            out.append(k + "\t" + T[k][i] + "\n")
        else:
            missing.append(k)
            out.append(line)
    open(os.path.join(dst, code, "demo.billar.lang"), "w", encoding="utf-8").write("".join(out))
    print(code, len(out), "lines;", "missing:", missing if missing else "none")
