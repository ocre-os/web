# Melodías (una voz) de piezas tradicionales y de dominio público.
# Notación: NOTA+OCTAVA/duración en dieciseisavos (4 = negra). R = silencio.
# Las secciones se repiten aquí para tener versiones completas.
import re

N = {'C':0,'C#':1,'D':2,'D#':3,'E':4,'F':5,'F#':6,'G':7,'G#':8,'A':9,'A#':10,'B':11}
def midi(t):
    if t == 'R': return 0
    m = re.fullmatch(r'([A-G]#?)(\d)', t); return 12*(int(m.group(2))+1)+N[m.group(1)]
def notas(txt):
    out=[]
    for tok in txt.replace('|',' ').split():
        n,d = tok.split('/'); out.append((midi(n), int(d)))
    return out

# ---------- Villancicos (versiones completas) ----------
JB_VERSO = """G4/4 E5/4 D5/4 C5/4 G4/12 G4/2 G4/2 G4/4 E5/4 D5/4 C5/4 A4/16
A4/4 F5/4 E5/4 D5/4 B4/16 G5/4 G5/4 F5/4 D5/4 E5/16
G4/4 E5/4 D5/4 C5/4 G4/16 G4/4 E5/4 D5/4 C5/4 A4/12 A4/4
A4/4 F5/4 E5/4 D5/4 G5/4 G5/4 G5/4 G5/4 A5/4 G5/4 F5/4 D5/4 C5/16"""
JB_CORO = """E5/4 E5/4 E5/8 E5/4 E5/4 E5/8 E5/4 G5/4 C5/6 D5/2 E5/16
F5/4 F5/4 F5/6 F5/2 F5/4 E5/4 E5/4 E5/2 E5/2 E5/4 D5/4 D5/4 E5/4 D5/8 G5/8
E5/4 E5/4 E5/8 E5/4 E5/4 E5/8 E5/4 G5/4 C5/6 D5/2 E5/16
F5/4 F5/4 F5/6 F5/2 F5/4 E5/4 E5/4 E5/2 E5/2 G5/4 G5/4 F5/4 D5/4 C5/16"""
JINGLE = (JB_VERSO+" "+JB_CORO+" ")*2

WISH_A = """G4/4 C5/4 C5/2 D5/2 C5/2 B4/2 A4/4 A4/4 A4/4 D5/4 D5/2 E5/2 D5/2 C5/2 B4/4 G4/4 G4/4
E5/4 E5/2 F5/2 E5/2 D5/2 C5/4 A4/4 G4/2 G4/2 A4/4 D5/4 B4/4 C5/8"""
WISH_B = """G4/4 C5/4 C5/4 C5/4 B4/8 B4/4 C5/4 B4/4 A4/4 G4/8 D5/4 E5/4 D5/4 C5/4 G5/4 G4/4 G4/2 G4/2 A4/4 D5/4 B4/4 C5/8"""
WISH = " ".join([WISH_A, WISH_B]*3 + [WISH_A])

NOCHE_V = """G4/6 A4/2 G4/4 E4/12 G4/6 A4/2 G4/4 E4/12 D5/8 D5/4 B4/12 C5/8 C5/4 G4/12
A4/8 A4/4 C5/6 B4/2 A4/4 G4/6 A4/2 G4/4 E4/12 A4/8 A4/4 C5/6 B4/2 A4/4 G4/6 A4/2 G4/4 E4/12
D5/8 D5/4 F5/6 D5/2 B4/4 C5/12 E5/12 C5/6 G4/2 E4/4 G4/6 F4/2 D4/4 C4/24"""
NOCHE = " ".join([NOCHE_V]*3)

DECK_V = """G5/6 F5/2 E5/4 D5/4 C5/4 D5/4 E5/4 C5/4 D5/2 E5/2 F5/2 D5/2 E5/6 D5/2 C5/4 B4/4 C5/8
G5/6 F5/2 E5/4 D5/4 C5/4 D5/4 E5/4 C5/4 D5/2 E5/2 F5/2 D5/2 E5/6 D5/2 C5/4 B4/4 C5/8
D5/6 E5/2 F5/4 D5/4 E5/6 F5/2 G5/4 D5/4 E5/2 F#5/2 G5/4 A5/2 B5/2 C6/4 B5/4 A5/4 G5/8
G5/6 F5/2 E5/4 D5/4 C5/4 D5/4 E5/4 C5/4 A5/2 A5/2 A5/2 A5/2 G5/6 F5/2 E5/4 D5/4 C5/8"""
DECK = " ".join([DECK_V]*3)

JOY_V = """C6/4 B5/3 A5/1 G5/6 F5/2 E5/4 D5/4 C5/6 G5/2 A5/6 A5/2 B5/6 B5/2 C6/6
C6/2 C6/2 B5/2 A5/2 G5/2 G5/3 F5/1 E5/2 C6/2 C6/2 B5/2 A5/2 G5/2 G5/3 F5/1 E5/2 E5/2
E5/2 E5/2 E5/2 E5/1 F5/1 G5/6 F5/1 E5/1 D5/2 D5/2 D5/2 D5/1 E5/1 F5/6 E5/1 D5/1
C5/2 C6/4 A5/2 G5/3 F5/1 E5/2 F5/2 E5/4 D5/4 C5/8"""
JOY = " ".join([JOY_V]*3)

# ---------- Piezas de dominio público ----------
GREEN_V = """A4/2 C5/4 D5/2 E5/3 F5/1 E5/2 D5/4 B4/2 G4/3 A4/1 B4/2 C5/4 A4/2 A4/3 G#4/1 A4/2 B4/4 G#4/2 E4/4
A4/2 C5/4 D5/2 E5/3 F5/1 E5/2 D5/4 B4/2 G4/3 A4/1 B4/2 C5/3 B4/1 A4/2 G#4/3 F#4/1 G#4/2 A4/6 A4/4 R/2"""
GREEN_C = """G5/6 G5/3 F#5/1 E5/2 D5/4 B4/2 G4/3 A4/1 B4/2 C5/4 A4/2 A4/3 G#4/1 A4/2 B4/4 G#4/2 E4/6
G5/6 G5/3 F#5/1 E5/2 D5/4 B4/2 G4/3 A4/1 B4/2 C5/3 B4/1 A4/2 G#4/3 F#4/1 G#4/2 A4/6 A4/4 R/2"""
GREEN = (GREEN_V+" "+GREEN_C+" ")*3

CANON = (" ".join([
 "F#5/8 E5/8 D5/8 C#5/8 B4/8 A4/8 B4/8 C#5/8"]*2) + " " +
 " ".join(["D5/4 C#5/4 B4/4 A4/4 G4/4 F#4/4 G4/4 E4/4"]*2) + " " +
 " ".join(["D5/2 F#5/2 A5/2 G5/2 F#5/2 D5/2 F#5/2 E5/2 D5/2 B4/2 D5/2 A5/2 G5/2 B5/2 A5/2 G5/2"]*2) + " " +
 " ".join(["""F#5/2 D5/1 E5/1 F#5/2 D5/1 E5/1 F#5/1 F#4/1 G4/1 A4/1 B4/1 C#5/1 D5/1 E5/1
 D5/2 B4/1 C#5/1 D5/2 D4/1 E4/1 F#4/1 G4/1 F#4/1 E4/1 F#4/1 D4/1 E4/1 F#4/1
 G4/2 B4/1 A4/1 G4/2 F#4/1 E4/1 F#4/1 E4/1 D4/1 E4/1 F#4/1 G4/1 A4/1 B4/1
 G4/2 B4/1 A4/1 B4/2 C#5/1 D5/1 A4/1 B4/1 C#5/1 D5/1 E5/1 F#5/1 G5/1 A5/1"""]*2) + " " +
 "F#5/8 E5/8 D5/8 C#5/8 B4/8 A4/8 B4/8 C#5/8 D5/16")

ELISA_A1 = "E5/2 D#5/2 E5/2 D#5/2 E5/2 B4/2 D5/2 C5/2 A4/6 C4/2 E4/2 A4/2 B4/6 E4/2 G#4/2 B4/2 C5/6 E4/2"
ELISA_A2 = "E5/2 D#5/2 E5/2 D#5/2 E5/2 B4/2 D5/2 C5/2 A4/6 C4/2 E4/2 A4/2 B4/6 E4/2 C5/2 B4/2 A4/6"
ELISA_B  = "B4/2 C5/2 D5/2 E5/6 G4/2 F5/2 E5/2 D5/6 F4/2 E5/2 D5/2 C5/6 E4/2 D5/2 C5/2 B4/4 R/2 E4/2 E5/2 R/2 R/2 E5/2 E6/2 R/2 R/2 D#5/2 E5/2 R/2 R/2 D#5/2"
ELISA = " ".join([ELISA_A1, ELISA_A2, ELISA_A1, ELISA_A2, ELISA_B, ELISA_A1, ELISA_A2, "R/4", ELISA_B, ELISA_A1, ELISA_A2, "R/4", ELISA_A1, ELISA_A2])

ODA_V = """F#5/4 F#5/4 G5/4 A5/4 A5/4 G5/4 F#5/4 E5/4 D5/4 D5/4 E5/4 F#5/4 F#5/6 E5/2 E5/8
F#5/4 F#5/4 G5/4 A5/4 A5/4 G5/4 F#5/4 E5/4 D5/4 D5/4 E5/4 F#5/4 E5/6 D5/2 D5/8
E5/4 E5/4 F#5/4 D5/4 E5/4 F#5/2 G5/2 F#5/4 D5/4 E5/4 F#5/2 G5/2 F#5/4 E5/4 D5/4 E5/4 A4/8
F#5/4 F#5/4 G5/4 A5/4 A5/4 G5/4 F#5/4 E5/4 D5/4 D5/4 E5/4 F#5/4 E5/6 D5/2 D5/8"""
ODA = " ".join([ODA_V]*2)

BRAHMS_V = """E5/2 E5/2 G5/8 E5/2 E5/2 G5/8 E5/2 G5/2 C6/4 B5/6 A5/2 A5/4 G5/4
D5/2 E5/2 F5/4 D5/4 D5/2 E5/2 F5/8 D5/2 F5/2 B5/2 A5/2 G5/4 B5/4 C6/8
C5/2 C5/2 C6/8 A5/2 F5/2 G5/8 E5/2 C5/2 F5/4 G5/4 A5/4 G5/8
C5/2 C5/2 C6/8 A5/2 F5/2 G5/8 E5/2 C5/2 F5/4 E5/2 D5/2 C5/12"""
BRAHMS = " ".join([BRAHMS_V]*3)

CISNE_V = "F#5/16 B4/4 C#5/4 D5/4 E5/4 F#5/6 D5/2 F#5/6 D5/2 F#5/6 B4/2 D5/2 B4/2 G4/2 D5/2 B4/16"
CISNES = " ".join([CISNE_V]*6)

DANUBIO_V = """D4/4 D4/4 F#4/4 A4/4 A4/12 A5/4 A5/4 R/4 F#5/4 F#5/4 R/4
D4/4 D4/4 F#4/4 A4/4 A4/12 A5/4 A5/4 R/4 G5/4 G5/4 R/4
C#4/4 C#4/4 E4/4 B4/4 B4/12 B5/4 B5/4 R/4 G5/4 G5/4 R/4
C#4/4 C#4/4 E4/4 B4/4 B4/12 B5/4 B5/4 R/4 F#5/4 F#5/4 R/4
D4/4 D4/4 F#4/4 A4/4 D5/12 D6/4 D6/4 R/4 A5/4 A5/4 R/4
D4/4 D4/4 F#4/4 A4/4 D5/12 D6/4 D6/4 R/4 B5/4 B5/4 R/4
E4/4 E4/4 G4/4 B4/12 G#4/4 A4/4 F#5/12 D5/4 F#4/8 E4/4 B4/8 A4/4 D4/12"""
DANUBIO = " ".join([DANUBIO_V]*2)

GYMNO_V = """F#5/4 A5/4 G5/4 F#5/4 C#5/4 B4/4 C#5/4 D5/4 A4/4 F#4/24
F#5/4 A5/4 G5/4 F#5/4 C#5/4 B4/4 C#5/4 D5/4 A4/4 C#5/24
F#5/12 E5/12 D5/12 C#5/12 B4/4 C#5/4 D5/4 E5/12 C#5/12 D5/4 E5/4 F#5/4 B4/24"""
GYMNO = "R/24 " + " ".join([GYMNO_V]*2)

MINUETO_V = """D5/4 G4/2 A4/2 B4/2 C5/2 D5/4 G4/4 G4/4 E5/4 C5/2 D5/2 E5/2 F#5/2 G5/4 G4/4 G4/4
C5/4 D5/2 C5/2 B4/2 A4/2 B4/4 C5/2 B4/2 A4/2 G4/2 F#4/4 G4/2 A4/2 B4/2 G4/2 A4/12
D5/4 G4/2 A4/2 B4/2 C5/2 D5/4 G4/4 G4/4 E5/4 C5/2 D5/2 E5/2 F#5/2 G5/4 G4/4 G4/4
C5/4 D5/2 C5/2 B4/2 A4/2 B4/4 C5/2 B4/2 A4/2 G4/2 A4/4 B4/2 A4/2 G4/2 F#4/2 G4/12"""
MINUETO = " ".join([MINUETO_V]*3)

JESUS_F = """G4/2 A4/2 B4/2 D5/2 C5/2 C5/2 E5/2 D5/2 D5/2 G5/2 F#5/2 G5/2 D5/2 B4/2 G4/2 A4/2 B4/2 C5/2
D5/2 E5/2 D5/2 C5/2 B4/2 A4/2 B4/2 G4/2 F#4/2 G4/2 A4/2 D4/2 F#4/2 A4/2 C5/2 B4/2 A4/2 B4/2"""
JESUS = " ".join([JESUS_F]*5) + " G4/12"

CANCIONES = [
 ("Jingle Bells", JINGLE, 100, 0),
 ("We Wish You a Merry Christmas", WISH, 105, 0),
 ("Noche de paz", NOCHE, 115, 12),
 ("Deck the Halls", DECK, 95, 0),
 ("Joy to the World", JOY, 115, 0),
 ("Greensleeves", GREEN, 130, 0),
 ("Canon en Re", CANON, 120, 0),
 ("Para Elisa", ELISA, 105, 0),
 ("Himno de la alegría", ODA, 110, 0),
 ("Canción de cuna de Brahms", BRAHMS, 120, 0),
 ("El lago de los cisnes", CISNES, 125, 0),
 ("Danubio azul", DANUBIO, 95, 12),
 ("Gymnopédie n.º 1", GYMNO, 150, 0),
 ("Minueto en Sol", MINUETO, 105, 0),
 ("Jesús, alegría de los hombres", JESUS, 115, 0),
]

if __name__ == '__main__':
    import sys
    tot = 0
    c = ["// ---------- Canciones (generado por canciones.py: melodías de dominio público) ----------",
         "// Cada nota: número MIDI (0 = silencio) y duración en dieciseisavos.",
         "struct Nota { uint8_t n; uint8_t d; };",
         "struct Cancion { const char* nombre; const Nota* notas; uint16_t cuantas; uint16_t msDieciseisavo; int8_t transponer; };", ""]
    for i,(nom,txt,ms,tr) in enumerate(CANCIONES):
        ns = notas(txt); tot += len(ns)
        seg = sum(d for _,d in ns)*ms/1000
        c.append(f"// {nom}: {len(ns)} notas, {seg:.0f} s")
        filas = [", ".join(f"{{{n},{d}}}" for n,d in ns[k:k+12]) for k in range(0,len(ns),12)]
        c.append(f"const Nota CANCION_{i}[] = {{\n  " + ",\n  ".join(filas) + "\n};")
        print(f"{i:2} {nom:32} {len(ns):4} notas {seg:5.0f} s  rango {min(n for n,_ in ns if n)}-{max(n for n,_ in ns)}", file=sys.stderr)
    c.append("#define N_DE(x) (sizeof(x) / sizeof(x[0]))")
    c.append("const Cancion CANCIONES[] = {")
    for i,(nom,_,ms,tr) in enumerate(CANCIONES):
        c.append(f'  {{"{nom}", CANCION_{i}, N_DE(CANCION_{i}), {ms}, {tr}}},')
    c.append("};")
    c.append("const uint8_t N_CANCIONES = N_DE(CANCIONES);")
    print("\n".join(c))
    print(f"total {tot} notas, {tot*2} bytes", file=sys.stderr)
