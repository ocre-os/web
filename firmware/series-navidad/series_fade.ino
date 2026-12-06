/*
  Series navideñas - biblioteca de efectos, 3 canales (uno por serie)
  -------------------------------------------------------------------
  Placa: ESP32-S3 Super Mini · Core Arduino-ESP32 3.x / 4.x

  Efectos (todos salen de tablas fijas, sin cálculos pesados):
    0 Respiración  cada serie sube y baja por su cuenta
    1 Ola          una onda recorre serie 1 -> 2 -> 3
    2 Vela         titileo suave alrededor de un brillo medio
    3 Destellos    tenues y de vez en cuando una destella y se apaga despacio
    4 Latido       doble pulso y pausa, con las series ligeramente desfasadas
    5 Fijo         brillo estable
  "Irregular" usa la tabla de tiempos desordenados; si está apagado, el ritmo es parejo.

  Sincronizar con la música (v14): un micrófono electret con amplificador
  (BC327) en GPIO 4 escucha el cuarto; el efecto elegido sube de brillo con el
  volumen, da un pulso en cada golpe y avanza más rápido con música intensa.

  MIDI (v19): el panel convierte un MIDI en una melodía de una voz (formato MEL1:
  nota + duración en ms) y la sube; la placa la descarga y la toca como las demás.

  MP3 (v18): el panel sube MP3 al hosting y la placa los reproduce por streaming
  en la misma bocina (delta-sigma por I2S en GPIO 11), con ecualizador de graves
  y agudos; las luces siguen graves (serie 1), medios (2) y agudos (3).

  Música (v17): 15 piezas de dominio público (villancicos completos y clásicos)
  con reproducción en secuencia de las que se elijan en el panel. Antes (v12): 5 villancicos en una bocina
  conectada a GPIO 11 con un transistor. Mientras suena, las luces siguen las
  notas: graves en la serie 1, medias en la 2 y agudas en la 3.

  - Brillo: curva con umbral (nunca baja a cero en un desvanecido) y gamma.
  - Control remoto: panel en apps.ocre.mx/series-navidad/ con "espera abierta":
    la placa deja una consulta abierta y el servidor contesta al instante cuando
    cambia algo. Corre en una tarea aparte para no interrumpir los efectos.
  - Órdenes del panel: reiniciar y buscar actualización.
  - AUTO-ACTUALIZACIÓN desde ocre.mx al arrancar y cada hora; mientras descarga,
    las series parpadean 0.5 s / 0.5 s.
*/

#include <Arduino.h>
#include <WiFi.h>
#include <ArduinoOTA.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <NetworkClientSecure.h>
#include <Preferences.h>
#include <WebServer.h>
#include <AudioGeneratorMP3.h>      // biblioteca ESP8266Audio (Earle F. Philhower)
#include <AudioOutputI2SNoDAC.h>
#include <AudioFileSourceBuffer.h>

// Credenciales Wi-Fi: NUNCA van en el firmware publicado.
// - Compilación de aprovisionamiento (por USB, con secrets.h): las guarda en la NVS.
// - Compilación pública (-DPUBLICO, la que se sube a ocre.mx): las lee de la NVS.
#ifndef PUBLICO
#include "secrets.h"
#endif
#define OTA_NOMBRE "series-navidad"

// ---------- Versión y actualización ----------

#ifndef FW_VER
#define FW_VER 19
#endif
const int      FW_VERSION      = FW_VER;
const char*    URL_BASE        = "https://ocre.mx/firmware/series-navidad/";
const uint32_t REVISAR_CADA_MS = 60UL * 60UL * 1000UL;  // cada hora
const uint32_t PRIMERA_REVISION_MS = 20000;              // 20 s tras conectar

// ---------- Control remoto ----------

const char* URL_REMOTO = "https://apps.ocre.mx/series-navidad/api/dispositivo.php";

// ---------- Configuración de hardware ----------

const uint8_t N_CANALES = 3;
const uint8_t PINES[N_CANALES] = {8, 9, 10};  // salidas a los optos (serie 1, 2, 3)
const uint8_t PIN_LED_PLACA = 48;             // LED RGB integrado
const uint8_t PIN_BOCINA    = 11;             // base del 2N2222A (330 Ω)
const uint8_t PIN_MIC       = 4;              // salida del amplificador del micrófono (ADC1)
const bool    MIC_INSTALADO = false;          // v16: el micrófono ya no se usa; la sincronía queda desactivada

const uint32_t PWM_FREQ_HZ = 1200;  // múltiplo de 120 Hz (sin batido)
const uint8_t  PWM_BITS    = 14;    // 0..16383: pasos de 0.006 % para graduar fino el umbral
const uint32_t DUTY_MAX    = (1UL << PWM_BITS) - 1;
const bool     INVERTIR    = false; // opto encendido = serie encendida

const uint8_t COLOR_R = 255, COLOR_G = 140, COLOR_B = 45;  // blanco cálido
const float   BRILLO_LED_PLACA = 0.25f;

// ---------- Ajustes (NVS + panel remoto) ----------

enum { EF_RESPIRA, EF_OLA, EF_VELA, EF_DESTELLOS, EF_LATIDO, EF_FIJO, N_EFECTOS };

float brilloMin  = 0.02f;  // umbral: brillo mínimo de los desvanecidos
float brilloMax  = 0.60f;  // brillo máximo
float gammaCurva = 2.4f;   // curva perceptual

volatile uint8_t  efecto    = EF_RESPIRA;
volatile bool     irregular = true;
volatile uint16_t periodo   = 3500;   // ms de cada subida o bajada
volatile bool     encendido = true;
volatile uint8_t  mascara   = 0b111;  // bit i = serie i habilitada
volatile int32_t  revRemota = 0;      // revisión de configuración aplicada
volatile bool     pausarRemoto = false;
volatile int32_t  ordenHecha   = 0;      // última orden del panel ya ejecutada
volatile bool     pedirRevision = false; // orden "buscar actualización"
volatile bool     pedirReinicio = false; // orden "reiniciar"
volatile int8_t   pedirCancion  = -1;    // orden "tocarN"
volatile bool     pedirParar    = false; // orden "parar"
volatile bool     pedirSecuencia = false; // orden "secuencia": tocar la lista elegida
volatile uint16_t listaSel      = 0x7FFF; // bit i = canción i incluida en la secuencia
volatile bool     enSecuencia   = false;  // para el reporte al panel
volatile int8_t   graves        = 0;      // dB, -12..+12 (MP3)
volatile int8_t   agudos        = 0;      // dB, -12..+12 (MP3)
volatile uint8_t  volumen       = 60;    // 0..100
volatile int8_t   tono          = 0;     // semitonos (-12..+12) para todas las canciones
volatile bool     sincro        = false; // efecto sigue la música del micrófono
volatile uint8_t  sensibilidad  = 60;    // 0..100
volatile uint16_t medirSeg      = 0;     // >0: reportar nivel seguido (medidor del panel)
volatile int8_t   cancionSonando = -1;   // para el reporte al panel
volatile uint16_t cancionResta   = 0;    // s que faltan

// Prueba de brillo fijo (calibración)
volatile float    fijoDuty   = -1.0f;  // <0 = desactivada
volatile uint32_t fijoHasta  = 0;
volatile bool     fijoRemoto = false;

// Estado de cada serie dentro del efecto (declarado antes de cualquier función
// para que el IDE de Arduino genere bien los prototipos).
struct Canal {
  uint32_t inicioMs;    // inicio del tramo actual
  uint16_t duracionMs;  // duración del tramo actual
  uint8_t  indice;      // posición en la tabla de tiempos
  uint8_t  estado;      // respiración: 1 sube / 0 baja; destellos: 0 espera, 1 sube, 2 baja
  float    desde, hacia;
};

// ---------- Tablas ----------

// Tiempos desordenados (2 a 5 s, promedio 3.5 s); se escalan con la velocidad.
const uint16_t TIEMPOS[] = {
  3200, 2100, 4700, 2600, 3900, 5000, 2300, 4100,
  2900, 4500, 2000, 3600, 4900, 2500, 3400, 4300
};
const uint8_t N_TIEMPOS = sizeof(TIEMPOS) / sizeof(TIEMPOS[0]);

// Onda suave (coseno elevado) 0..255, 64 pasos.
const uint8_t SENO[64] = {
  0, 1, 2, 5, 10, 15, 21, 29, 37, 47, 57, 67, 79, 90, 103, 115,
  127, 140, 152, 165, 176, 188, 198, 208, 218, 226, 234, 240, 245, 250, 253, 254,
  255, 254, 253, 250, 245, 240, 234, 226, 218, 208, 198, 188, 176, 165, 152, 140,
  128, 115, 103, 90, 79, 67, 57, 47, 37, 29, 21, 15, 10, 5, 2, 1
};

// Latido: dos golpes y descanso, 32 pasos.
const uint8_t LATIDO[32] = {
  0, 64, 191, 255, 191, 64, 0, 48, 142, 190, 142, 48, 0, 0, 0, 0,
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

// Niveles de la vela (con algunas caídas), 32 pasos.
const uint8_t VELA[32] = {
  181, 159, 190, 223, 146, 149, 88, 186, 214, 147, 204, 167, 144, 151, 195, 193,
  148, 170, 151, 98, 147, 212, 155, 168, 220, 220, 214, 103, 214, 190, 146, 168
};

// ---------- Canciones (generado por canciones.py: melodías de dominio público) ----------
// Cada nota: número MIDI (0 = silencio) y duración en dieciseisavos.
struct Nota { uint8_t n; uint8_t d; };
struct Cancion { const char* nombre; const Nota* notas; uint16_t cuantas; uint16_t msDieciseisavo; int8_t transponer; };

// Jingle Bells: 194 notas, 102 s
const Nota CANCION_0[] = {
  {67,4}, {76,4}, {74,4}, {72,4}, {67,12}, {67,2}, {67,2}, {67,4}, {76,4}, {74,4}, {72,4}, {69,16},
  {69,4}, {77,4}, {76,4}, {74,4}, {71,16}, {79,4}, {79,4}, {77,4}, {74,4}, {76,16}, {67,4}, {76,4},
  {74,4}, {72,4}, {67,16}, {67,4}, {76,4}, {74,4}, {72,4}, {69,12}, {69,4}, {69,4}, {77,4}, {76,4},
  {74,4}, {79,4}, {79,4}, {79,4}, {79,4}, {81,4}, {79,4}, {77,4}, {74,4}, {72,16}, {76,4}, {76,4},
  {76,8}, {76,4}, {76,4}, {76,8}, {76,4}, {79,4}, {72,6}, {74,2}, {76,16}, {77,4}, {77,4}, {77,6},
  {77,2}, {77,4}, {76,4}, {76,4}, {76,2}, {76,2}, {76,4}, {74,4}, {74,4}, {76,4}, {74,8}, {79,8},
  {76,4}, {76,4}, {76,8}, {76,4}, {76,4}, {76,8}, {76,4}, {79,4}, {72,6}, {74,2}, {76,16}, {77,4},
  {77,4}, {77,6}, {77,2}, {77,4}, {76,4}, {76,4}, {76,2}, {76,2}, {79,4}, {79,4}, {77,4}, {74,4},
  {72,16}, {67,4}, {76,4}, {74,4}, {72,4}, {67,12}, {67,2}, {67,2}, {67,4}, {76,4}, {74,4}, {72,4},
  {69,16}, {69,4}, {77,4}, {76,4}, {74,4}, {71,16}, {79,4}, {79,4}, {77,4}, {74,4}, {76,16}, {67,4},
  {76,4}, {74,4}, {72,4}, {67,16}, {67,4}, {76,4}, {74,4}, {72,4}, {69,12}, {69,4}, {69,4}, {77,4},
  {76,4}, {74,4}, {79,4}, {79,4}, {79,4}, {79,4}, {81,4}, {79,4}, {77,4}, {74,4}, {72,16}, {76,4},
  {76,4}, {76,8}, {76,4}, {76,4}, {76,8}, {76,4}, {79,4}, {72,6}, {74,2}, {76,16}, {77,4}, {77,4},
  {77,6}, {77,2}, {77,4}, {76,4}, {76,4}, {76,2}, {76,2}, {76,4}, {74,4}, {74,4}, {76,4}, {74,8},
  {79,8}, {76,4}, {76,4}, {76,8}, {76,4}, {76,4}, {76,8}, {76,4}, {79,4}, {72,6}, {74,2}, {76,16},
  {77,4}, {77,4}, {77,6}, {77,2}, {77,4}, {76,4}, {76,4}, {76,2}, {76,2}, {79,4}, {79,4}, {77,4},
  {74,4}, {72,16}
};
// We Wish You a Merry Christmas: 186 notas, 71 s
const Nota CANCION_1[] = {
  {67,4}, {72,4}, {72,2}, {74,2}, {72,2}, {71,2}, {69,4}, {69,4}, {69,4}, {74,4}, {74,2}, {76,2},
  {74,2}, {72,2}, {71,4}, {67,4}, {67,4}, {76,4}, {76,2}, {77,2}, {76,2}, {74,2}, {72,4}, {69,4},
  {67,2}, {67,2}, {69,4}, {74,4}, {71,4}, {72,8}, {67,4}, {72,4}, {72,4}, {72,4}, {71,8}, {71,4},
  {72,4}, {71,4}, {69,4}, {67,8}, {74,4}, {76,4}, {74,4}, {72,4}, {79,4}, {67,4}, {67,2}, {67,2},
  {69,4}, {74,4}, {71,4}, {72,8}, {67,4}, {72,4}, {72,2}, {74,2}, {72,2}, {71,2}, {69,4}, {69,4},
  {69,4}, {74,4}, {74,2}, {76,2}, {74,2}, {72,2}, {71,4}, {67,4}, {67,4}, {76,4}, {76,2}, {77,2},
  {76,2}, {74,2}, {72,4}, {69,4}, {67,2}, {67,2}, {69,4}, {74,4}, {71,4}, {72,8}, {67,4}, {72,4},
  {72,4}, {72,4}, {71,8}, {71,4}, {72,4}, {71,4}, {69,4}, {67,8}, {74,4}, {76,4}, {74,4}, {72,4},
  {79,4}, {67,4}, {67,2}, {67,2}, {69,4}, {74,4}, {71,4}, {72,8}, {67,4}, {72,4}, {72,2}, {74,2},
  {72,2}, {71,2}, {69,4}, {69,4}, {69,4}, {74,4}, {74,2}, {76,2}, {74,2}, {72,2}, {71,4}, {67,4},
  {67,4}, {76,4}, {76,2}, {77,2}, {76,2}, {74,2}, {72,4}, {69,4}, {67,2}, {67,2}, {69,4}, {74,4},
  {71,4}, {72,8}, {67,4}, {72,4}, {72,4}, {72,4}, {71,8}, {71,4}, {72,4}, {71,4}, {69,4}, {67,8},
  {74,4}, {76,4}, {74,4}, {72,4}, {79,4}, {67,4}, {67,2}, {67,2}, {69,4}, {74,4}, {71,4}, {72,8},
  {67,4}, {72,4}, {72,2}, {74,2}, {72,2}, {71,2}, {69,4}, {69,4}, {69,4}, {74,4}, {74,2}, {76,2},
  {74,2}, {72,2}, {71,4}, {67,4}, {67,4}, {76,4}, {76,2}, {77,2}, {76,2}, {74,2}, {72,4}, {69,4},
  {67,2}, {67,2}, {69,4}, {74,4}, {71,4}, {72,8}
};
// Noche de paz: 138 notas, 99 s
const Nota CANCION_2[] = {
  {67,6}, {69,2}, {67,4}, {64,12}, {67,6}, {69,2}, {67,4}, {64,12}, {74,8}, {74,4}, {71,12}, {72,8},
  {72,4}, {67,12}, {69,8}, {69,4}, {72,6}, {71,2}, {69,4}, {67,6}, {69,2}, {67,4}, {64,12}, {69,8},
  {69,4}, {72,6}, {71,2}, {69,4}, {67,6}, {69,2}, {67,4}, {64,12}, {74,8}, {74,4}, {77,6}, {74,2},
  {71,4}, {72,12}, {76,12}, {72,6}, {67,2}, {64,4}, {67,6}, {65,2}, {62,4}, {60,24}, {67,6}, {69,2},
  {67,4}, {64,12}, {67,6}, {69,2}, {67,4}, {64,12}, {74,8}, {74,4}, {71,12}, {72,8}, {72,4}, {67,12},
  {69,8}, {69,4}, {72,6}, {71,2}, {69,4}, {67,6}, {69,2}, {67,4}, {64,12}, {69,8}, {69,4}, {72,6},
  {71,2}, {69,4}, {67,6}, {69,2}, {67,4}, {64,12}, {74,8}, {74,4}, {77,6}, {74,2}, {71,4}, {72,12},
  {76,12}, {72,6}, {67,2}, {64,4}, {67,6}, {65,2}, {62,4}, {60,24}, {67,6}, {69,2}, {67,4}, {64,12},
  {67,6}, {69,2}, {67,4}, {64,12}, {74,8}, {74,4}, {71,12}, {72,8}, {72,4}, {67,12}, {69,8}, {69,4},
  {72,6}, {71,2}, {69,4}, {67,6}, {69,2}, {67,4}, {64,12}, {69,8}, {69,4}, {72,6}, {71,2}, {69,4},
  {67,6}, {69,2}, {67,4}, {64,12}, {74,8}, {74,4}, {77,6}, {74,2}, {71,4}, {72,12}, {76,12}, {72,6},
  {67,2}, {64,4}, {67,6}, {65,2}, {62,4}, {60,24}
};
// Deck the Halls: 204 notas, 73 s
const Nota CANCION_3[] = {
  {79,6}, {77,2}, {76,4}, {74,4}, {72,4}, {74,4}, {76,4}, {72,4}, {74,2}, {76,2}, {77,2}, {74,2},
  {76,6}, {74,2}, {72,4}, {71,4}, {72,8}, {79,6}, {77,2}, {76,4}, {74,4}, {72,4}, {74,4}, {76,4},
  {72,4}, {74,2}, {76,2}, {77,2}, {74,2}, {76,6}, {74,2}, {72,4}, {71,4}, {72,8}, {74,6}, {76,2},
  {77,4}, {74,4}, {76,6}, {77,2}, {79,4}, {74,4}, {76,2}, {78,2}, {79,4}, {81,2}, {83,2}, {84,4},
  {83,4}, {81,4}, {79,8}, {79,6}, {77,2}, {76,4}, {74,4}, {72,4}, {74,4}, {76,4}, {72,4}, {81,2},
  {81,2}, {81,2}, {81,2}, {79,6}, {77,2}, {76,4}, {74,4}, {72,8}, {79,6}, {77,2}, {76,4}, {74,4},
  {72,4}, {74,4}, {76,4}, {72,4}, {74,2}, {76,2}, {77,2}, {74,2}, {76,6}, {74,2}, {72,4}, {71,4},
  {72,8}, {79,6}, {77,2}, {76,4}, {74,4}, {72,4}, {74,4}, {76,4}, {72,4}, {74,2}, {76,2}, {77,2},
  {74,2}, {76,6}, {74,2}, {72,4}, {71,4}, {72,8}, {74,6}, {76,2}, {77,4}, {74,4}, {76,6}, {77,2},
  {79,4}, {74,4}, {76,2}, {78,2}, {79,4}, {81,2}, {83,2}, {84,4}, {83,4}, {81,4}, {79,8}, {79,6},
  {77,2}, {76,4}, {74,4}, {72,4}, {74,4}, {76,4}, {72,4}, {81,2}, {81,2}, {81,2}, {81,2}, {79,6},
  {77,2}, {76,4}, {74,4}, {72,8}, {79,6}, {77,2}, {76,4}, {74,4}, {72,4}, {74,4}, {76,4}, {72,4},
  {74,2}, {76,2}, {77,2}, {74,2}, {76,6}, {74,2}, {72,4}, {71,4}, {72,8}, {79,6}, {77,2}, {76,4},
  {74,4}, {72,4}, {74,4}, {76,4}, {72,4}, {74,2}, {76,2}, {77,2}, {74,2}, {76,6}, {74,2}, {72,4},
  {71,4}, {72,8}, {74,6}, {76,2}, {77,4}, {74,4}, {76,6}, {77,2}, {79,4}, {74,4}, {76,2}, {78,2},
  {79,4}, {81,2}, {83,2}, {84,4}, {83,4}, {81,4}, {79,8}, {79,6}, {77,2}, {76,4}, {74,4}, {72,4},
  {74,4}, {76,4}, {72,4}, {81,2}, {81,2}, {81,2}, {81,2}, {79,6}, {77,2}, {76,4}, {74,4}, {72,8}
};
// Joy to the World: 171 notas, 52 s
const Nota CANCION_4[] = {
  {84,4}, {83,3}, {81,1}, {79,6}, {77,2}, {76,4}, {74,4}, {72,6}, {79,2}, {81,6}, {81,2}, {83,6},
  {83,2}, {84,6}, {84,2}, {84,2}, {83,2}, {81,2}, {79,2}, {79,3}, {77,1}, {76,2}, {84,2}, {84,2},
  {83,2}, {81,2}, {79,2}, {79,3}, {77,1}, {76,2}, {76,2}, {76,2}, {76,2}, {76,2}, {76,1}, {77,1},
  {79,6}, {77,1}, {76,1}, {74,2}, {74,2}, {74,2}, {74,1}, {76,1}, {77,6}, {76,1}, {74,1}, {72,2},
  {84,4}, {81,2}, {79,3}, {77,1}, {76,2}, {77,2}, {76,4}, {74,4}, {72,8}, {84,4}, {83,3}, {81,1},
  {79,6}, {77,2}, {76,4}, {74,4}, {72,6}, {79,2}, {81,6}, {81,2}, {83,6}, {83,2}, {84,6}, {84,2},
  {84,2}, {83,2}, {81,2}, {79,2}, {79,3}, {77,1}, {76,2}, {84,2}, {84,2}, {83,2}, {81,2}, {79,2},
  {79,3}, {77,1}, {76,2}, {76,2}, {76,2}, {76,2}, {76,2}, {76,1}, {77,1}, {79,6}, {77,1}, {76,1},
  {74,2}, {74,2}, {74,2}, {74,1}, {76,1}, {77,6}, {76,1}, {74,1}, {72,2}, {84,4}, {81,2}, {79,3},
  {77,1}, {76,2}, {77,2}, {76,4}, {74,4}, {72,8}, {84,4}, {83,3}, {81,1}, {79,6}, {77,2}, {76,4},
  {74,4}, {72,6}, {79,2}, {81,6}, {81,2}, {83,6}, {83,2}, {84,6}, {84,2}, {84,2}, {83,2}, {81,2},
  {79,2}, {79,3}, {77,1}, {76,2}, {84,2}, {84,2}, {83,2}, {81,2}, {79,2}, {79,3}, {77,1}, {76,2},
  {76,2}, {76,2}, {76,2}, {76,2}, {76,1}, {77,1}, {79,6}, {77,1}, {76,1}, {74,2}, {74,2}, {74,2},
  {74,1}, {76,1}, {77,6}, {76,1}, {74,1}, {72,2}, {84,4}, {81,2}, {79,3}, {77,1}, {76,2}, {77,2},
  {76,4}, {74,4}, {72,8}
};
// Greensleeves: 222 notas, 76 s
const Nota CANCION_5[] = {
  {69,2}, {72,4}, {74,2}, {76,3}, {77,1}, {76,2}, {74,4}, {71,2}, {67,3}, {69,1}, {71,2}, {72,4},
  {69,2}, {69,3}, {68,1}, {69,2}, {71,4}, {68,2}, {64,4}, {69,2}, {72,4}, {74,2}, {76,3}, {77,1},
  {76,2}, {74,4}, {71,2}, {67,3}, {69,1}, {71,2}, {72,3}, {71,1}, {69,2}, {68,3}, {66,1}, {68,2},
  {69,6}, {69,4}, {0,2}, {79,6}, {79,3}, {78,1}, {76,2}, {74,4}, {71,2}, {67,3}, {69,1}, {71,2},
  {72,4}, {69,2}, {69,3}, {68,1}, {69,2}, {71,4}, {68,2}, {64,6}, {79,6}, {79,3}, {78,1}, {76,2},
  {74,4}, {71,2}, {67,3}, {69,1}, {71,2}, {72,3}, {71,1}, {69,2}, {68,3}, {66,1}, {68,2}, {69,6},
  {69,4}, {0,2}, {69,2}, {72,4}, {74,2}, {76,3}, {77,1}, {76,2}, {74,4}, {71,2}, {67,3}, {69,1},
  {71,2}, {72,4}, {69,2}, {69,3}, {68,1}, {69,2}, {71,4}, {68,2}, {64,4}, {69,2}, {72,4}, {74,2},
  {76,3}, {77,1}, {76,2}, {74,4}, {71,2}, {67,3}, {69,1}, {71,2}, {72,3}, {71,1}, {69,2}, {68,3},
  {66,1}, {68,2}, {69,6}, {69,4}, {0,2}, {79,6}, {79,3}, {78,1}, {76,2}, {74,4}, {71,2}, {67,3},
  {69,1}, {71,2}, {72,4}, {69,2}, {69,3}, {68,1}, {69,2}, {71,4}, {68,2}, {64,6}, {79,6}, {79,3},
  {78,1}, {76,2}, {74,4}, {71,2}, {67,3}, {69,1}, {71,2}, {72,3}, {71,1}, {69,2}, {68,3}, {66,1},
  {68,2}, {69,6}, {69,4}, {0,2}, {69,2}, {72,4}, {74,2}, {76,3}, {77,1}, {76,2}, {74,4}, {71,2},
  {67,3}, {69,1}, {71,2}, {72,4}, {69,2}, {69,3}, {68,1}, {69,2}, {71,4}, {68,2}, {64,4}, {69,2},
  {72,4}, {74,2}, {76,3}, {77,1}, {76,2}, {74,4}, {71,2}, {67,3}, {69,1}, {71,2}, {72,3}, {71,1},
  {69,2}, {68,3}, {66,1}, {68,2}, {69,6}, {69,4}, {0,2}, {79,6}, {79,3}, {78,1}, {76,2}, {74,4},
  {71,2}, {67,3}, {69,1}, {71,2}, {72,4}, {69,2}, {69,3}, {68,1}, {69,2}, {71,4}, {68,2}, {64,6},
  {79,6}, {79,3}, {78,1}, {76,2}, {74,4}, {71,2}, {67,3}, {69,1}, {71,2}, {72,3}, {71,1}, {69,2},
  {68,3}, {66,1}, {68,2}, {69,6}, {69,4}, {0,2}
};
// Canon en Re: 185 notas, 56 s
const Nota CANCION_6[] = {
  {78,8}, {76,8}, {74,8}, {73,8}, {71,8}, {69,8}, {71,8}, {73,8}, {78,8}, {76,8}, {74,8}, {73,8},
  {71,8}, {69,8}, {71,8}, {73,8}, {74,4}, {73,4}, {71,4}, {69,4}, {67,4}, {66,4}, {67,4}, {64,4},
  {74,4}, {73,4}, {71,4}, {69,4}, {67,4}, {66,4}, {67,4}, {64,4}, {74,2}, {78,2}, {81,2}, {79,2},
  {78,2}, {74,2}, {78,2}, {76,2}, {74,2}, {71,2}, {74,2}, {81,2}, {79,2}, {83,2}, {81,2}, {79,2},
  {74,2}, {78,2}, {81,2}, {79,2}, {78,2}, {74,2}, {78,2}, {76,2}, {74,2}, {71,2}, {74,2}, {81,2},
  {79,2}, {83,2}, {81,2}, {79,2}, {78,2}, {74,1}, {76,1}, {78,2}, {74,1}, {76,1}, {78,1}, {66,1},
  {67,1}, {69,1}, {71,1}, {73,1}, {74,1}, {76,1}, {74,2}, {71,1}, {73,1}, {74,2}, {62,1}, {64,1},
  {66,1}, {67,1}, {66,1}, {64,1}, {66,1}, {62,1}, {64,1}, {66,1}, {67,2}, {71,1}, {69,1}, {67,2},
  {66,1}, {64,1}, {66,1}, {64,1}, {62,1}, {64,1}, {66,1}, {67,1}, {69,1}, {71,1}, {67,2}, {71,1},
  {69,1}, {71,2}, {73,1}, {74,1}, {69,1}, {71,1}, {73,1}, {74,1}, {76,1}, {78,1}, {79,1}, {81,1},
  {78,2}, {74,1}, {76,1}, {78,2}, {74,1}, {76,1}, {78,1}, {66,1}, {67,1}, {69,1}, {71,1}, {73,1},
  {74,1}, {76,1}, {74,2}, {71,1}, {73,1}, {74,2}, {62,1}, {64,1}, {66,1}, {67,1}, {66,1}, {64,1},
  {66,1}, {62,1}, {64,1}, {66,1}, {67,2}, {71,1}, {69,1}, {67,2}, {66,1}, {64,1}, {66,1}, {64,1},
  {62,1}, {64,1}, {66,1}, {67,1}, {69,1}, {71,1}, {67,2}, {71,1}, {69,1}, {71,2}, {73,1}, {74,1},
  {69,1}, {71,1}, {73,1}, {74,1}, {76,1}, {78,1}, {79,1}, {81,1}, {78,8}, {76,8}, {74,8}, {73,8},
  {71,8}, {69,8}, {71,8}, {73,8}, {74,16}
};
// Para Elisa: 237 notas, 66 s
const Nota CANCION_7[] = {
  {76,2}, {75,2}, {76,2}, {75,2}, {76,2}, {71,2}, {74,2}, {72,2}, {69,6}, {60,2}, {64,2}, {69,2},
  {71,6}, {64,2}, {68,2}, {71,2}, {72,6}, {64,2}, {76,2}, {75,2}, {76,2}, {75,2}, {76,2}, {71,2},
  {74,2}, {72,2}, {69,6}, {60,2}, {64,2}, {69,2}, {71,6}, {64,2}, {72,2}, {71,2}, {69,6}, {76,2},
  {75,2}, {76,2}, {75,2}, {76,2}, {71,2}, {74,2}, {72,2}, {69,6}, {60,2}, {64,2}, {69,2}, {71,6},
  {64,2}, {68,2}, {71,2}, {72,6}, {64,2}, {76,2}, {75,2}, {76,2}, {75,2}, {76,2}, {71,2}, {74,2},
  {72,2}, {69,6}, {60,2}, {64,2}, {69,2}, {71,6}, {64,2}, {72,2}, {71,2}, {69,6}, {71,2}, {72,2},
  {74,2}, {76,6}, {67,2}, {77,2}, {76,2}, {74,6}, {65,2}, {76,2}, {74,2}, {72,6}, {64,2}, {74,2},
  {72,2}, {71,4}, {0,2}, {64,2}, {76,2}, {0,2}, {0,2}, {76,2}, {88,2}, {0,2}, {0,2}, {75,2},
  {76,2}, {0,2}, {0,2}, {75,2}, {76,2}, {75,2}, {76,2}, {75,2}, {76,2}, {71,2}, {74,2}, {72,2},
  {69,6}, {60,2}, {64,2}, {69,2}, {71,6}, {64,2}, {68,2}, {71,2}, {72,6}, {64,2}, {76,2}, {75,2},
  {76,2}, {75,2}, {76,2}, {71,2}, {74,2}, {72,2}, {69,6}, {60,2}, {64,2}, {69,2}, {71,6}, {64,2},
  {72,2}, {71,2}, {69,6}, {0,4}, {71,2}, {72,2}, {74,2}, {76,6}, {67,2}, {77,2}, {76,2}, {74,6},
  {65,2}, {76,2}, {74,2}, {72,6}, {64,2}, {74,2}, {72,2}, {71,4}, {0,2}, {64,2}, {76,2}, {0,2},
  {0,2}, {76,2}, {88,2}, {0,2}, {0,2}, {75,2}, {76,2}, {0,2}, {0,2}, {75,2}, {76,2}, {75,2},
  {76,2}, {75,2}, {76,2}, {71,2}, {74,2}, {72,2}, {69,6}, {60,2}, {64,2}, {69,2}, {71,6}, {64,2},
  {68,2}, {71,2}, {72,6}, {64,2}, {76,2}, {75,2}, {76,2}, {75,2}, {76,2}, {71,2}, {74,2}, {72,2},
  {69,6}, {60,2}, {64,2}, {69,2}, {71,6}, {64,2}, {72,2}, {71,2}, {69,6}, {0,4}, {76,2}, {75,2},
  {76,2}, {75,2}, {76,2}, {71,2}, {74,2}, {72,2}, {69,6}, {60,2}, {64,2}, {69,2}, {71,6}, {64,2},
  {68,2}, {71,2}, {72,6}, {64,2}, {76,2}, {75,2}, {76,2}, {75,2}, {76,2}, {71,2}, {74,2}, {72,2},
  {69,6}, {60,2}, {64,2}, {69,2}, {71,6}, {64,2}, {72,2}, {71,2}, {69,6}
};
// Himno de la alegría: 124 notas, 56 s
const Nota CANCION_8[] = {
  {78,4}, {78,4}, {79,4}, {81,4}, {81,4}, {79,4}, {78,4}, {76,4}, {74,4}, {74,4}, {76,4}, {78,4},
  {78,6}, {76,2}, {76,8}, {78,4}, {78,4}, {79,4}, {81,4}, {81,4}, {79,4}, {78,4}, {76,4}, {74,4},
  {74,4}, {76,4}, {78,4}, {76,6}, {74,2}, {74,8}, {76,4}, {76,4}, {78,4}, {74,4}, {76,4}, {78,2},
  {79,2}, {78,4}, {74,4}, {76,4}, {78,2}, {79,2}, {78,4}, {76,4}, {74,4}, {76,4}, {69,8}, {78,4},
  {78,4}, {79,4}, {81,4}, {81,4}, {79,4}, {78,4}, {76,4}, {74,4}, {74,4}, {76,4}, {78,4}, {76,6},
  {74,2}, {74,8}, {78,4}, {78,4}, {79,4}, {81,4}, {81,4}, {79,4}, {78,4}, {76,4}, {74,4}, {74,4},
  {76,4}, {78,4}, {78,6}, {76,2}, {76,8}, {78,4}, {78,4}, {79,4}, {81,4}, {81,4}, {79,4}, {78,4},
  {76,4}, {74,4}, {74,4}, {76,4}, {78,4}, {76,6}, {74,2}, {74,8}, {76,4}, {76,4}, {78,4}, {74,4},
  {76,4}, {78,2}, {79,2}, {78,4}, {74,4}, {76,4}, {78,2}, {79,2}, {78,4}, {76,4}, {74,4}, {76,4},
  {69,8}, {78,4}, {78,4}, {79,4}, {81,4}, {81,4}, {79,4}, {78,4}, {76,4}, {74,4}, {74,4}, {76,4},
  {78,4}, {76,6}, {74,2}, {74,8}
};
// Canción de cuna de Brahms: 153 notas, 69 s
const Nota CANCION_9[] = {
  {76,2}, {76,2}, {79,8}, {76,2}, {76,2}, {79,8}, {76,2}, {79,2}, {84,4}, {83,6}, {81,2}, {81,4},
  {79,4}, {74,2}, {76,2}, {77,4}, {74,4}, {74,2}, {76,2}, {77,8}, {74,2}, {77,2}, {83,2}, {81,2},
  {79,4}, {83,4}, {84,8}, {72,2}, {72,2}, {84,8}, {81,2}, {77,2}, {79,8}, {76,2}, {72,2}, {77,4},
  {79,4}, {81,4}, {79,8}, {72,2}, {72,2}, {84,8}, {81,2}, {77,2}, {79,8}, {76,2}, {72,2}, {77,4},
  {76,2}, {74,2}, {72,12}, {76,2}, {76,2}, {79,8}, {76,2}, {76,2}, {79,8}, {76,2}, {79,2}, {84,4},
  {83,6}, {81,2}, {81,4}, {79,4}, {74,2}, {76,2}, {77,4}, {74,4}, {74,2}, {76,2}, {77,8}, {74,2},
  {77,2}, {83,2}, {81,2}, {79,4}, {83,4}, {84,8}, {72,2}, {72,2}, {84,8}, {81,2}, {77,2}, {79,8},
  {76,2}, {72,2}, {77,4}, {79,4}, {81,4}, {79,8}, {72,2}, {72,2}, {84,8}, {81,2}, {77,2}, {79,8},
  {76,2}, {72,2}, {77,4}, {76,2}, {74,2}, {72,12}, {76,2}, {76,2}, {79,8}, {76,2}, {76,2}, {79,8},
  {76,2}, {79,2}, {84,4}, {83,6}, {81,2}, {81,4}, {79,4}, {74,2}, {76,2}, {77,4}, {74,4}, {74,2},
  {76,2}, {77,8}, {74,2}, {77,2}, {83,2}, {81,2}, {79,4}, {83,4}, {84,8}, {72,2}, {72,2}, {84,8},
  {81,2}, {77,2}, {79,8}, {76,2}, {72,2}, {77,4}, {79,4}, {81,4}, {79,8}, {72,2}, {72,2}, {84,8},
  {81,2}, {77,2}, {79,8}, {76,2}, {72,2}, {77,4}, {76,2}, {74,2}, {72,12}
};
// El lago de los cisnes: 96 notas, 60 s
const Nota CANCION_10[] = {
  {78,16}, {71,4}, {73,4}, {74,4}, {76,4}, {78,6}, {74,2}, {78,6}, {74,2}, {78,6}, {71,2}, {74,2},
  {71,2}, {67,2}, {74,2}, {71,16}, {78,16}, {71,4}, {73,4}, {74,4}, {76,4}, {78,6}, {74,2}, {78,6},
  {74,2}, {78,6}, {71,2}, {74,2}, {71,2}, {67,2}, {74,2}, {71,16}, {78,16}, {71,4}, {73,4}, {74,4},
  {76,4}, {78,6}, {74,2}, {78,6}, {74,2}, {78,6}, {71,2}, {74,2}, {71,2}, {67,2}, {74,2}, {71,16},
  {78,16}, {71,4}, {73,4}, {74,4}, {76,4}, {78,6}, {74,2}, {78,6}, {74,2}, {78,6}, {71,2}, {74,2},
  {71,2}, {67,2}, {74,2}, {71,16}, {78,16}, {71,4}, {73,4}, {74,4}, {76,4}, {78,6}, {74,2}, {78,6},
  {74,2}, {78,6}, {71,2}, {74,2}, {71,2}, {67,2}, {74,2}, {71,16}, {78,16}, {71,4}, {73,4}, {74,4},
  {76,4}, {78,6}, {74,2}, {78,6}, {74,2}, {78,6}, {71,2}, {74,2}, {71,2}, {67,2}, {74,2}, {71,16}
};
// Danubio azul: 158 notas, 75 s
const Nota CANCION_11[] = {
  {62,4}, {62,4}, {66,4}, {69,4}, {69,12}, {81,4}, {81,4}, {0,4}, {78,4}, {78,4}, {0,4}, {62,4},
  {62,4}, {66,4}, {69,4}, {69,12}, {81,4}, {81,4}, {0,4}, {79,4}, {79,4}, {0,4}, {61,4}, {61,4},
  {64,4}, {71,4}, {71,12}, {83,4}, {83,4}, {0,4}, {79,4}, {79,4}, {0,4}, {61,4}, {61,4}, {64,4},
  {71,4}, {71,12}, {83,4}, {83,4}, {0,4}, {78,4}, {78,4}, {0,4}, {62,4}, {62,4}, {66,4}, {69,4},
  {74,12}, {86,4}, {86,4}, {0,4}, {81,4}, {81,4}, {0,4}, {62,4}, {62,4}, {66,4}, {69,4}, {74,12},
  {86,4}, {86,4}, {0,4}, {83,4}, {83,4}, {0,4}, {64,4}, {64,4}, {67,4}, {71,12}, {68,4}, {69,4},
  {78,12}, {74,4}, {66,8}, {64,4}, {71,8}, {69,4}, {62,12}, {62,4}, {62,4}, {66,4}, {69,4}, {69,12},
  {81,4}, {81,4}, {0,4}, {78,4}, {78,4}, {0,4}, {62,4}, {62,4}, {66,4}, {69,4}, {69,12}, {81,4},
  {81,4}, {0,4}, {79,4}, {79,4}, {0,4}, {61,4}, {61,4}, {64,4}, {71,4}, {71,12}, {83,4}, {83,4},
  {0,4}, {79,4}, {79,4}, {0,4}, {61,4}, {61,4}, {64,4}, {71,4}, {71,12}, {83,4}, {83,4}, {0,4},
  {78,4}, {78,4}, {0,4}, {62,4}, {62,4}, {66,4}, {69,4}, {74,12}, {86,4}, {86,4}, {0,4}, {81,4},
  {81,4}, {0,4}, {62,4}, {62,4}, {66,4}, {69,4}, {74,12}, {86,4}, {86,4}, {0,4}, {83,4}, {83,4},
  {0,4}, {64,4}, {64,4}, {67,4}, {71,12}, {68,4}, {69,4}, {78,12}, {74,4}, {66,8}, {64,4}, {71,8},
  {69,4}, {62,12}
};
// Gymnopédie n.º 1: 67 notas, 76 s
const Nota CANCION_12[] = {
  {0,24}, {78,4}, {81,4}, {79,4}, {78,4}, {73,4}, {71,4}, {73,4}, {74,4}, {69,4}, {66,24}, {78,4},
  {81,4}, {79,4}, {78,4}, {73,4}, {71,4}, {73,4}, {74,4}, {69,4}, {73,24}, {78,12}, {76,12}, {74,12},
  {73,12}, {71,4}, {73,4}, {74,4}, {76,12}, {73,12}, {74,4}, {76,4}, {78,4}, {71,24}, {78,4}, {81,4},
  {79,4}, {78,4}, {73,4}, {71,4}, {73,4}, {74,4}, {69,4}, {66,24}, {78,4}, {81,4}, {79,4}, {78,4},
  {73,4}, {71,4}, {73,4}, {74,4}, {69,4}, {73,24}, {78,12}, {76,12}, {74,12}, {73,12}, {71,4}, {73,4},
  {74,4}, {76,12}, {73,12}, {74,4}, {76,4}, {78,4}, {71,24}
};
// Minueto en Sol: 192 notas, 60 s
const Nota CANCION_13[] = {
  {74,4}, {67,2}, {69,2}, {71,2}, {72,2}, {74,4}, {67,4}, {67,4}, {76,4}, {72,2}, {74,2}, {76,2},
  {78,2}, {79,4}, {67,4}, {67,4}, {72,4}, {74,2}, {72,2}, {71,2}, {69,2}, {71,4}, {72,2}, {71,2},
  {69,2}, {67,2}, {66,4}, {67,2}, {69,2}, {71,2}, {67,2}, {69,12}, {74,4}, {67,2}, {69,2}, {71,2},
  {72,2}, {74,4}, {67,4}, {67,4}, {76,4}, {72,2}, {74,2}, {76,2}, {78,2}, {79,4}, {67,4}, {67,4},
  {72,4}, {74,2}, {72,2}, {71,2}, {69,2}, {71,4}, {72,2}, {71,2}, {69,2}, {67,2}, {69,4}, {71,2},
  {69,2}, {67,2}, {66,2}, {67,12}, {74,4}, {67,2}, {69,2}, {71,2}, {72,2}, {74,4}, {67,4}, {67,4},
  {76,4}, {72,2}, {74,2}, {76,2}, {78,2}, {79,4}, {67,4}, {67,4}, {72,4}, {74,2}, {72,2}, {71,2},
  {69,2}, {71,4}, {72,2}, {71,2}, {69,2}, {67,2}, {66,4}, {67,2}, {69,2}, {71,2}, {67,2}, {69,12},
  {74,4}, {67,2}, {69,2}, {71,2}, {72,2}, {74,4}, {67,4}, {67,4}, {76,4}, {72,2}, {74,2}, {76,2},
  {78,2}, {79,4}, {67,4}, {67,4}, {72,4}, {74,2}, {72,2}, {71,2}, {69,2}, {71,4}, {72,2}, {71,2},
  {69,2}, {67,2}, {69,4}, {71,2}, {69,2}, {67,2}, {66,2}, {67,12}, {74,4}, {67,2}, {69,2}, {71,2},
  {72,2}, {74,4}, {67,4}, {67,4}, {76,4}, {72,2}, {74,2}, {76,2}, {78,2}, {79,4}, {67,4}, {67,4},
  {72,4}, {74,2}, {72,2}, {71,2}, {69,2}, {71,4}, {72,2}, {71,2}, {69,2}, {67,2}, {66,4}, {67,2},
  {69,2}, {71,2}, {67,2}, {69,12}, {74,4}, {67,2}, {69,2}, {71,2}, {72,2}, {74,4}, {67,4}, {67,4},
  {76,4}, {72,2}, {74,2}, {76,2}, {78,2}, {79,4}, {67,4}, {67,4}, {72,4}, {74,2}, {72,2}, {71,2},
  {69,2}, {71,4}, {72,2}, {71,2}, {69,2}, {67,2}, {69,4}, {71,2}, {69,2}, {67,2}, {66,2}, {67,12}
};
// Jesús, alegría de los hombres: 181 notas, 43 s
const Nota CANCION_14[] = {
  {67,2}, {69,2}, {71,2}, {74,2}, {72,2}, {72,2}, {76,2}, {74,2}, {74,2}, {79,2}, {78,2}, {79,2},
  {74,2}, {71,2}, {67,2}, {69,2}, {71,2}, {72,2}, {74,2}, {76,2}, {74,2}, {72,2}, {71,2}, {69,2},
  {71,2}, {67,2}, {66,2}, {67,2}, {69,2}, {62,2}, {66,2}, {69,2}, {72,2}, {71,2}, {69,2}, {71,2},
  {67,2}, {69,2}, {71,2}, {74,2}, {72,2}, {72,2}, {76,2}, {74,2}, {74,2}, {79,2}, {78,2}, {79,2},
  {74,2}, {71,2}, {67,2}, {69,2}, {71,2}, {72,2}, {74,2}, {76,2}, {74,2}, {72,2}, {71,2}, {69,2},
  {71,2}, {67,2}, {66,2}, {67,2}, {69,2}, {62,2}, {66,2}, {69,2}, {72,2}, {71,2}, {69,2}, {71,2},
  {67,2}, {69,2}, {71,2}, {74,2}, {72,2}, {72,2}, {76,2}, {74,2}, {74,2}, {79,2}, {78,2}, {79,2},
  {74,2}, {71,2}, {67,2}, {69,2}, {71,2}, {72,2}, {74,2}, {76,2}, {74,2}, {72,2}, {71,2}, {69,2},
  {71,2}, {67,2}, {66,2}, {67,2}, {69,2}, {62,2}, {66,2}, {69,2}, {72,2}, {71,2}, {69,2}, {71,2},
  {67,2}, {69,2}, {71,2}, {74,2}, {72,2}, {72,2}, {76,2}, {74,2}, {74,2}, {79,2}, {78,2}, {79,2},
  {74,2}, {71,2}, {67,2}, {69,2}, {71,2}, {72,2}, {74,2}, {76,2}, {74,2}, {72,2}, {71,2}, {69,2},
  {71,2}, {67,2}, {66,2}, {67,2}, {69,2}, {62,2}, {66,2}, {69,2}, {72,2}, {71,2}, {69,2}, {71,2},
  {67,2}, {69,2}, {71,2}, {74,2}, {72,2}, {72,2}, {76,2}, {74,2}, {74,2}, {79,2}, {78,2}, {79,2},
  {74,2}, {71,2}, {67,2}, {69,2}, {71,2}, {72,2}, {74,2}, {76,2}, {74,2}, {72,2}, {71,2}, {69,2},
  {71,2}, {67,2}, {66,2}, {67,2}, {69,2}, {62,2}, {66,2}, {69,2}, {72,2}, {71,2}, {69,2}, {71,2},
  {67,12}
};
#define N_DE(x) (sizeof(x) / sizeof(x[0]))
const Cancion CANCIONES[] = {
  {"Jingle Bells", CANCION_0, N_DE(CANCION_0), 100, 0},
  {"We Wish You a Merry Christmas", CANCION_1, N_DE(CANCION_1), 105, 0},
  {"Noche de paz", CANCION_2, N_DE(CANCION_2), 115, 12},
  {"Deck the Halls", CANCION_3, N_DE(CANCION_3), 95, 0},
  {"Joy to the World", CANCION_4, N_DE(CANCION_4), 115, 0},
  {"Greensleeves", CANCION_5, N_DE(CANCION_5), 130, 0},
  {"Canon en Re", CANCION_6, N_DE(CANCION_6), 120, 0},
  {"Para Elisa", CANCION_7, N_DE(CANCION_7), 105, 0},
  {"Himno de la alegría", CANCION_8, N_DE(CANCION_8), 110, 0},
  {"Canción de cuna de Brahms", CANCION_9, N_DE(CANCION_9), 120, 0},
  {"El lago de los cisnes", CANCION_10, N_DE(CANCION_10), 125, 0},
  {"Danubio azul", CANCION_11, N_DE(CANCION_11), 95, 12},
  {"Gymnopédie n.º 1", CANCION_12, N_DE(CANCION_12), 150, 0},
  {"Minueto en Sol", CANCION_13, N_DE(CANCION_13), 105, 0},
  {"Jesús, alegría de los hombres", CANCION_14, N_DE(CANCION_14), 115, 0},
};
const uint8_t N_CANCIONES = N_DE(CANCIONES);

// Lee una tabla cíclica con interpolación lineal; f es la fase (se toma su parte fraccionaria).
float leerTabla(const uint8_t* t, uint8_t n, float f) {
  f -= floorf(f);
  float x = f * n;
  uint8_t i = (uint8_t)x;
  if (i >= n) i = n - 1;
  float r = x - i;
  uint8_t j = (i + 1) % n;
  return (t[i] + (t[j] - (int)t[i]) * r) / 255.0f;
}

// Duración del siguiente tramo: irregular (tabla escalada) o pareja.
uint8_t indiceGlobal = 0;
uint16_t tramo(uint8_t &indice) {
  uint32_t p = periodo;
  if (!irregular) return p;
  indice = (indice + 1) % N_TIEMPOS;
  return (uint16_t)((uint32_t)TIEMPOS[indice] * p / 3500UL);
}

uint32_t aleatorio(uint32_t a, uint32_t b) { return a + esp_random() % (b - a + 1); }

// ---------- Salida ----------

void escribirBrillo(uint8_t i, float nivel) {  // nivel 0..1
  float b;
  float fd = fijoDuty;
  if (!(mascara & (1 << i))) {
    b = 0.0f;                                   // serie deshabilitada
  } else if (fd >= 0.0f) {
    b = fd;                                     // prueba de brillo fijo
  } else if (!encendido) {
    b = 0.0f;
  } else {
    // El fondo es el umbral, NUNCA cero (un instante en cero se ve como parpadeo).
    nivel = constrain(nivel, 0.0f, 1.0f);
    b = brilloMin + (brilloMax - brilloMin) * powf(nivel, gammaCurva);
  }
  uint32_t duty = (uint32_t)(b * DUTY_MAX + 0.5f);
  if (INVERTIR) duty = DUTY_MAX - duty;
  ledcWrite(PINES[i], duty);

  if (i == 0) {
    float k = (b > 0.0f ? nivel * nivel : 0.0f) * BRILLO_LED_PLACA;
    rgbLedWrite(PIN_LED_PLACA, COLOR_R * k, COLOR_G * k, COLOR_B * k);
  }
}

void apagarTodo() {  // apagado real (actualizaciones), sin pasar por la curva
  ledcWrite(PIN_BOCINA, 0);
  for (uint8_t i = 0; i < N_CANALES; i++) ledcWrite(PINES[i], INVERTIR ? DUTY_MAX : 0);
  rgbLedWrite(PIN_LED_PLACA, 0, 0, 0);
}

// Señal de "actualizando": 0.5 s encendidas / 0.5 s apagadas al 30 %.
const float BRILLO_SENAL = 0.30f;
void senalActualizando(int, int) {
  bool on = ((millis() / 500) % 2) == 0;
  uint32_t duty = on ? (uint32_t)(BRILLO_SENAL * DUTY_MAX) : 0;
  for (uint8_t i = 0; i < N_CANALES; i++) {
    if (mascara & (1 << i)) ledcWrite(PINES[i], INVERTIR ? DUTY_MAX - duty : duty);
  }
  rgbLedWrite(PIN_LED_PLACA, on ? 40 : 0, on ? 22 : 0, on ? 7 : 0);
}

// ---------- Escucha (micrófono) ----------
// Una tarea lee el micrófono cada milisegundo y calcula: energía corta (~50 ms),
// energía larga (~1.5 s), un pico que decae despacio y un contador de golpes.
volatile float    micCorta = 0, micLarga = 0, micPico = 0, micPiso = 8;
volatile uint32_t micGolpes = 0;
TaskHandle_t tareaMic = nullptr;

// Umbral automático: un poco arriba del ruido de fondo medido; la sensibilidad
// decide cuánto (100 % = justo arriba del ruido, 0 % = 4 veces el ruido).
float umbralRuido() { return micPiso * (1.15f + (100 - sensibilidad) * 0.03f) + 1.0f; }

void bucleMic(void *) {
  float dc = 2000.0f;
  uint32_t ultimoGolpe = 0;
  for (;;) {
    int suma = 0;
    for (uint8_t k = 0; k < 16; k++) suma += analogRead(PIN_MIC);   // promedio: baja el ruido del ADC
    float x = suma / 16.0f;
    dc += (x - dc) * 0.002f;                 // nivel medio (~0.5 s)
    float v = fabsf(x - dc);
    float c = micCorta + (v - micCorta) * 0.02f;    // ~50 ms
    float l = micLarga + (v - micLarga) * 0.0007f;  // ~1.5 s
    micCorta = c; micLarga = l;
    // ruido de fondo: baja rápido con el silencio, sube muy despacio (~10 s)
    float ps = micPiso;
    ps += (c < ps) ? (c - ps) * 0.01f : (c - ps) * 0.0001f;
    micPiso = ps;
    float pk = micPico * 0.99995f; if (c > pk) pk = c; micPico = pk;  // decae en ~20 s
    uint32_t t = millis();
    if (c > l * 1.5f && c > umbralRuido() && t - ultimoGolpe > 180) { ultimoGolpe = t; micGolpes++; }
    vTaskDelay(1);
  }
}

// ---------- Motor de efectos ----------

Canal canales[N_CANALES];

float    faseGlobal = 0.0f;   // ola y latido
uint16_t cicloMs    = 7000;
uint8_t  efectoActivo = 255;
uint32_t ultimoMs   = 0;

const float BASE_DESTELLOS = 0.06f;

void iniciarEfecto(uint32_t ahora) {
  efectoActivo = efecto;
  faseGlobal = 0.0f;
  indiceGlobal = 0;
  for (uint8_t i = 0; i < N_CANALES; i++) {
    Canal &c = canales[i];
    c.inicioMs = ahora;
    c.indice   = (i * 5) % N_TIEMPOS;
    c.estado   = (i % 2 == 0) ? 1 : 0;
    c.desde = c.hacia = 0.0f;
    switch (efectoActivo) {
      case EF_RESPIRA:
        c.duracionMs = tramo(c.indice);
        break;
      case EF_VELA:
        c.desde = c.hacia = VELA[(i * 11) % 32] / 255.0f;
        c.duracionMs = 200;
        break;
      case EF_DESTELLOS:
        c.estado = 0;
        c.desde = c.hacia = BASE_DESTELLOS;
        c.duracionMs = (uint16_t)aleatorio(300, 1500 + i * 700);
        break;
      default:
        c.duracionMs = 1000;
    }
  }
  cicloMs = (efectoActivo == EF_LATIDO) ? max<uint16_t>(tramo(indiceGlobal) / 2, 400)
                                        : (uint16_t)min<uint32_t>(2UL * tramo(indiceGlobal), 60000UL);
}

float nivelRespira(Canal &c, uint32_t ahora) {
  uint32_t t = ahora - c.inicioMs;
  if (t >= c.duracionMs) {
    c.estado = !c.estado;
    c.duracionMs = tramo(c.indice);
    c.inicioMs = ahora;
    t = 0;
  }
  float x = (float)t / c.duracionMs;
  return c.estado ? x : 1.0f - x;
}

float nivelVela(Canal &c, uint32_t ahora) {
  uint32_t t = ahora - c.inicioMs;
  if (t >= c.duracionMs) {
    c.desde = c.hacia;
    c.hacia = VELA[esp_random() % 32] / 255.0f;
    uint32_t paso = periodo / 6;
    c.duracionMs = (uint16_t)constrain(aleatorio(paso / 2, paso + paso / 2), 80UL, 4000UL);
    c.inicioMs = ahora;
    t = 0;
  }
  float x = (float)t / c.duracionMs;
  return c.desde + (c.hacia - c.desde) * x;
}

float nivelDestellos(Canal &c, uint32_t ahora) {
  uint32_t t = ahora - c.inicioMs;
  uint32_t p = periodo;
  if (t >= c.duracionMs) {
    c.inicioMs = ahora;
    t = 0;
    if (c.estado == 0)      { c.estado = 1; c.duracionMs = (uint16_t)max<uint32_t>(p * 15 / 100, 120); }
    else if (c.estado == 1) { c.estado = 2; c.duracionMs = (uint16_t)min<uint32_t>(p, 12000); }
    else                    { c.estado = 0; c.duracionMs = (uint16_t)min<uint32_t>(aleatorio(p / 2, p * 3), 30000); }
  }
  float x = (float)t / c.duracionMs;
  if (c.estado == 1) return BASE_DESTELLOS + (1.0f - BASE_DESTELLOS) * x;
  if (c.estado == 2) return BASE_DESTELLOS + (1.0f - BASE_DESTELLOS) * (1.0f - x) * (1.0f - x);
  return BASE_DESTELLOS;
}

// Reloj del efecto: con «Sincronizar» avanza más rápido cuando la música es intensa.
uint32_t relojEfecto = 0;
float    pulsoGolpe = 0.0f;
uint32_t golpesVistos = 0;
uint32_t ultimoSonido = 0;

void avanzarEfectos() {
  uint32_t ahoraReal = millis();
  uint32_t dt = ahoraReal - ultimoMs;
  ultimoMs = ahoraReal;
  if (dt > 200) dt = 200;

  // ---- música del micrófono ----
  float fuerza = 0.0f;      // 0..1
  bool  musica = false;
  if (sincro) {
    float c = micCorta, u = umbralRuido();
    if (c > u) ultimoSonido = ahoraReal;
    musica = (ahoraReal - ultimoSonido) < 1500;            // sigue activo 1.5 s tras el último sonido
    float tope = max((float)micPico, u * 2.0f);
    fuerza = constrain((c - u) / (tope - u), 0.0f, 1.0f);
    uint32_t g = micGolpes;
    if (g != golpesVistos) { golpesVistos = g; if (musica) pulsoGolpe = 1.0f; }
  }
  pulsoGolpe *= expf(-(float)dt / 160.0f);
  float multiplo = musica ? 1.0f + 1.5f * fuerza : 1.0f;
  relojEfecto += (uint32_t)(dt * multiplo + 0.5f);
  uint32_t ahora = relojEfecto;

  if (efecto != efectoActivo) iniciarEfecto(ahora);

  if (efectoActivo == EF_OLA || efectoActivo == EF_LATIDO) {
    faseGlobal += (float)dt * multiplo / cicloMs;
    if (faseGlobal >= 1.0f) {
      faseGlobal -= floorf(faseGlobal);
      cicloMs = (efectoActivo == EF_LATIDO) ? max<uint16_t>(tramo(indiceGlobal) / 2, 400)
                                            : (uint16_t)min<uint32_t>(2UL * tramo(indiceGlobal), 60000UL);
    }
  }

  for (uint8_t i = 0; i < N_CANALES; i++) {
    float n;
    switch (efectoActivo) {
      case EF_RESPIRA:   n = nivelRespira(canales[i], ahora); break;
      case EF_OLA:       n = leerTabla(SENO, 64, faseGlobal - i / 3.0f); break;
      case EF_VELA:      n = nivelVela(canales[i], ahora); break;
      case EF_DESTELLOS: n = nivelDestellos(canales[i], ahora); break;
      case EF_LATIDO:    n = leerTabla(LATIDO, 32, faseGlobal - i * 0.06f); break;
      default:           n = 1.0f;  // fijo
    }
    if (musica) n = n * (0.35f + 0.65f * fuerza);          // el volumen manda el brillo
    n += pulsoGolpe * (1.0f - n) * 0.85f;                   // destello en cada golpe
    escribirBrillo(i, n);
  }
}

// ---------- MP3 por streaming ----------
const char* URL_AUDIO = "https://apps.ocre.mx/series-navidad/api/audio.php?id=";

// Fuente HTTPS para el decodificador (lee el MP3 del hosting mientras suena).
class FuenteHTTPS : public AudioFileSource {
 public:
  bool abrir(const char *url) {
    cliente.useBuiltinCACertBundle();
    http.setTimeout(8000);
    if (!http.begin(cliente, url)) return false;
    if (http.GET() != 200) { http.end(); return false; }
    tam = http.getSize(); pos = 0; flujo = http.getStreamPtr(); abierta = (flujo != nullptr);
    return abierta;
  }
  uint32_t read(void *d, uint32_t len) override { return leer(d, len, true); }
  uint32_t readNonBlock(void *d, uint32_t len) override { return leer(d, len, false); }
  bool seek(int32_t, int) override { return false; }
  bool close() override { if (abierta) { http.end(); abierta = false; } return true; }
  bool isOpen() override { return abierta; }
  uint32_t getSize() override { return tam > 0 ? (uint32_t)tam : 0; }
  uint32_t getPos() override { return pos; }
 private:
  uint32_t leer(void *d, uint32_t len, bool bloquear) {
    if (!abierta || !flujo) return 0;
    if (tam > 0 && pos >= (uint32_t)tam) return 0;
    uint32_t n = 0, t0 = millis();
    while (n < len) {
      int disp = flujo->available();
      if (disp > 0) {
        int k = flujo->read((uint8_t *)d + n, min<uint32_t>(len - n, (uint32_t)disp));
        if (k > 0) { n += k; pos += k; }
      } else {
        if (!bloquear || n > 0 || !flujo->connected() || millis() - t0 > 4000) break;
        delay(2);
      }
    }
    return n;
  }
  NetworkClientSecure cliente;
  HTTPClient http;
  NetworkClient *flujo = nullptr;
  int tam = -1;
  uint32_t pos = 0;
  bool abierta = false;
};

// Filtro biquad (fórmulas de R. Bristow-Johnson) para graves y agudos.
struct Biquad {
  float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
  void repisa(bool baja, float f0, float dB, float fs) {
    float A = powf(10.0f, dB / 40.0f), w = 2.0f * PI * f0 / fs, c = cosf(w), s = sinf(w);
    float al = s / 2.0f * sqrtf(2.0f), r = 2.0f * sqrtf(A) * al, a0;
    if (baja) {
      b0 = A * ((A + 1) - (A - 1) * c + r); b1 = 2 * A * ((A - 1) - (A + 1) * c); b2 = A * ((A + 1) - (A - 1) * c - r);
      a0 = (A + 1) + (A - 1) * c + r; a1 = -2 * ((A - 1) + (A + 1) * c); a2 = (A + 1) + (A - 1) * c - r;
    } else {
      b0 = A * ((A + 1) + (A - 1) * c + r); b1 = -2 * A * ((A - 1) + (A + 1) * c); b2 = A * ((A + 1) + (A - 1) * c - r);
      a0 = (A + 1) - (A - 1) * c + r; a1 = 2 * ((A - 1) - (A + 1) * c); a2 = (A + 1) - (A - 1) * c - r;
    }
    b0 /= a0; b1 /= a0; b2 /= a0; a1 /= a0; a2 /= a0;
  }
  float paso(float x) {
    float y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
    x2 = x1; x1 = x; y2 = y1; y1 = y; return y;
  }
};

// Medidores por banda para las luces (0..1, con ganancia automática).
volatile float mp3Banda[N_CANALES] = {0, 0, 0};

// Salida: mezcla a mono, ecualiza, aplica volumen y mide; luego delta-sigma por I2S.
class SalidaBocina : public AudioOutputI2SNoDAC {
 public:
  bool SetRate(int hz) override { fs = hz > 0 ? hz : 44100; preparar(); return AudioOutputI2SNoDAC::SetRate(hz); }
  void preparar() {
    eqG = graves; eqA = agudos;
    bajo.repisa(true, 150.0f, eqG, fs); alto.repisa(false, 3500.0f, eqA, fs);
    kLP1 = 1.0f - expf(-2.0f * PI * 200.0f / fs); kLP2 = 1.0f - expf(-2.0f * PI * 2500.0f / fs);
  }
  bool ConsumeSample(int16_t muestra[2]) override {
    if (!pendiente) {
      if (eqG != graves || eqA != agudos) preparar();
      float x = (muestra[0] + (float)muestra[1]) * 0.5f;
      float y = alto.paso(bajo.paso(x)) * (volumen / 100.0f);
      int v = (int)constrain(y, -32767.0f, 32767.0f);
      salida[0] = salida[1] = (int16_t)v;
      // bandas: graves < 200 Hz, agudos > 2.5 kHz, medios el resto
      lp1 += (x - lp1) * kLP1; lp2 += (x - lp2) * kLP2;
      float e[3] = {fabsf(lp1), fabsf(lp2 - lp1), fabsf(x - lp2)};
      for (uint8_t i = 0; i < 3; i++) {
        env[i] += (e[i] - env[i]) * (e[i] > env[i] ? 0.01f : 0.0006f);
        pico[i] = max(pico[i] * 0.99997f, env[i]);
      }
      if (++cuenta >= 256) {
        cuenta = 0;
        for (uint8_t i = 0; i < 3; i++) mp3Banda[i] = constrain(env[i] / max(pico[i], 300.0f), 0.0f, 1.0f);
      }
    }
    pendiente = !AudioOutputI2SNoDAC::ConsumeSample(salida);   // si el búfer está lleno, se reintenta igual
    return !pendiente;
  }
 private:
  int fs = 44100; int8_t eqG = 0, eqA = 0;
  Biquad bajo, alto;
  float kLP1 = 0.03f, kLP2 = 0.3f, lp1 = 0, lp2 = 0, env[3] = {0, 0, 0}, pico[3] = {300, 300, 300};
  int16_t salida[2] = {0, 0}; bool pendiente = false; uint16_t cuenta = 0;
};

volatile bool  pedirMp3 = false, pararMp3 = false, mp3Sonando = false;
volatile uint8_t mp3Avance = 0;          // % reproducido (para el panel)
char mp3Id[40] = "";

// Melodía externa (MIDI convertido): "MEL1" + cuántas (uint16) + [nota uint8, ms uint16]...
const int8_t  CANCION_EXTERNA = 100;
const uint32_t MEL_MAX = 24000;           // bytes (~8000 notas)
volatile bool pedirMidi = false, midiListo = false;
char midiId[40] = "";
uint8_t *melNueva = nullptr; uint16_t melNuevaCuantas = 0;   // descargada, esperando
uint8_t *melRaw = nullptr;   uint16_t melCuantas = 0;        // la que suena

bool descargarMelodia() {
  NetworkClientSecure cli; cli.useBuiltinCACertBundle();
  HTTPClient h; h.setTimeout(8000);
  String url = String(URL_AUDIO) + midiId;
  if (!h.begin(cli, url) || h.GET() != 200) { h.end(); return false; }
  int tam = h.getSize();
  if (tam < 6 || (uint32_t)tam > MEL_MAX) { h.end(); return false; }
  uint8_t *b = (uint8_t *)malloc(tam);
  if (!b) { h.end(); return false; }
  NetworkClient *f = h.getStreamPtr();
  int n = 0; uint32_t t0 = millis();
  while (n < tam && millis() - t0 < 10000) {
    int k = f->read(b + n, tam - n);
    if (k > 0) n += k; else delay(5);
  }
  h.end();
  uint16_t cuantas = b[4] | (b[5] << 8);
  if (n != tam || memcmp(b, "MEL1", 4) != 0 || 6 + cuantas * 3 > tam || cuantas == 0) { free(b); return false; }
  if (melNueva) free(melNueva);
  melNueva = b; melNuevaCuantas = cuantas;
  return true;
}

void bocinaComoTono();                   // definida en el motor de música

void tareaAudio(void *) {
  AudioGeneratorMP3 *mp3 = nullptr; FuenteHTTPS *fuente = nullptr;
  AudioFileSourceBuffer *bufer = nullptr; SalidaBocina *salida = nullptr;
  auto liberar = [&]() {
    if (mp3) { mp3->stop(); delete mp3; mp3 = nullptr; }
    if (bufer) { delete bufer; bufer = nullptr; }
    if (fuente) { fuente->close(); delete fuente; fuente = nullptr; }
    if (salida) { delete salida; salida = nullptr; }
    if (mp3Sonando) { mp3Sonando = false; bocinaComoTono(); }
    mp3Avance = 0;
    for (uint8_t i = 0; i < N_CANALES; i++) mp3Banda[i] = 0;
  };
  for (;;) {
    if (pedirMidi) {
      pedirMidi = false;
      if (descargarMelodia()) { midiListo = true; Serial.printf("[MIDI] %s: %u notas\n", midiId, melNuevaCuantas); }
      else Serial.println("[MIDI] No se pudo descargar");
    }
    if (pedirMp3) {
      pedirMp3 = false; pararMp3 = false;
      liberar();
      String url = String(URL_AUDIO) + mp3Id;
      fuente = new FuenteHTTPS();
      if (fuente->abrir(url.c_str())) {
        ledcDetach(PIN_BOCINA);                       // la bocina pasa del tono (LEDC) al I2S
        salida = new SalidaBocina();
        salida->SetPinout(5, 6, PIN_BOCINA);          // 5 y 6: relojes I2S, no se conectan
        bufer = new AudioFileSourceBuffer(fuente, 8192);
        mp3 = new AudioGeneratorMP3();
        mp3Sonando = true;
        if (!mp3->begin(bufer, salida)) liberar();
        else Serial.printf("[MP3] %s\n", mp3Id);
      } else {
        Serial.println("[MP3] No se pudo abrir");
        liberar();
      }
    }
    if (mp3 && mp3->isRunning()) {
      if (pararMp3 || !mp3->loop()) { pararMp3 = false; liberar(); }
      else if (fuente && fuente->getSize()) mp3Avance = (uint8_t)min<uint32_t>(100, (uint64_t)fuente->getPos() * 100 / fuente->getSize());
      vTaskDelay(1);
    } else {
      if (mp3) liberar();
      vTaskDelay(pdMS_TO_TICKS(20));
    }
  }
}

// ---------- Motor de música ----------

int8_t   cancion = -1;      // canción que suena (-1 = ninguna)
uint16_t notaIdx = 0;
uint32_t notaInicio = 0, notaDur = 0;
bool     notaSonando = false;
uint8_t  notaMin = 127, notaMax = 0;
float    envolvente[N_CANALES] = {0, 0, 0};

void silencio() { if (!mp3Sonando) ledcWrite(PIN_BOCINA, 0); }

// Devuelve la bocina al modo de tonos (LEDC) cuando termina un MP3.
void bocinaComoTono() { ledcAttach(PIN_BOCINA, 2000, 10); ledcWrite(PIN_BOCINA, 0); }

// Acceso a las notas: canción interna o melodía externa (MIDI).
uint16_t cuantasNotas() { return cancion == CANCION_EXTERNA ? melCuantas : CANCIONES[cancion].cuantas; }
uint8_t  notaN(uint16_t i) { return cancion == CANCION_EXTERNA ? melRaw[6 + i * 3] : CANCIONES[cancion].notas[i].n; }
uint32_t notaMs(uint16_t i) {
  if (cancion == CANCION_EXTERNA) return melRaw[7 + i * 3] | (melRaw[8 + i * 3] << 8);
  return (uint32_t)CANCIONES[cancion].notas[i].d * CANCIONES[cancion].msDieciseisavo;
}

void tocarNota(uint8_t n) {
  if (n == 0 || volumen == 0) { silencio(); return; }
  int8_t tr = cancion == CANCION_EXTERNA ? 0 : CANCIONES[cancion].transponer;
  float f = 440.0f * powf(2.0f, (n + tr + tono - 69) / 12.0f);
  ledcChangeFrequency(PIN_BOCINA, (uint32_t)(f + 0.5f), 10);
  ledcWrite(PIN_BOCINA, (uint32_t)(volumen * 5.12f));  // 100 % = 50 % de ciclo (lo más fuerte)
}

void empezarNota(uint32_t ahora) {
  uint8_t n = notaN(notaIdx);
  notaInicio = ahora;
  notaDur = notaMs(notaIdx);
  notaSonando = true;
  tocarNota(n);
  if (n) {  // luces: graves -> serie 1, medias -> 2, agudas -> 3
    uint8_t ch = (uint8_t)(((uint16_t)(n - notaMin) * N_CANALES) / (notaMax - notaMin + 1));
    if (ch >= N_CANALES) ch = N_CANALES - 1;
    envolvente[ch] = 1.0f;
  }
  // tiempo restante (para el panel)
  uint32_t resta = 0;
  for (uint16_t i = notaIdx, k = cuantasNotas(); i < k; i++) resta += notaMs(i);
  cancionResta = resta / 1000;
}

void iniciarCancion(int8_t n) {
  cancion = n;
  notaMin = 127; notaMax = 0;
  for (uint16_t i = 0, k = cuantasNotas(); i < k; i++) { uint8_t x = notaN(i); if (x) { notaMin = min(notaMin, x); notaMax = max(notaMax, x); } }
  if (notaMax < notaMin) { notaMin = 60; notaMax = 72; }
  for (uint8_t i = 0; i < N_CANALES; i++) envolvente[i] = 0.0f;
  notaIdx = 0;
  cancionSonando = n;
  Serial.printf("[MUS] %s\n", n == CANCION_EXTERNA ? midiId : CANCIONES[n].nombre);
  empezarNota(millis());
}

void terminarCancion() {
  silencio();
  cancion = -1;
  cancionSonando = -1;
  cancionResta = 0;
  efectoActivo = 255;  // reiniciar el efecto al volver
}

// Siguiente canción elegida después de 'desde' (-1 = desde el principio); -1 si no hay.
int8_t siguienteElegida(int8_t desde) {
  uint16_t m = listaSel;
  for (int8_t i = desde + 1; i < (int8_t)N_CANCIONES; i++) if (m & (1 << i)) return i;
  return -1;
}

int8_t   siguientePendiente = -1;   // en secuencia: canción que sigue tras la pausa
uint32_t siguienteEn = 0;

// Devuelve true mientras suena una canción (los efectos quedan en pausa).
bool avanzarMusica() {
  if (pedirParar) { pedirParar = false; pedirCancion = -1; pedirSecuencia = false; enSecuencia = false; siguientePendiente = -1; pararMp3 = true; if (cancion >= 0) terminarCancion(); }
  if ((pedirCancion >= 0 || pedirSecuencia) && mp3Sonando) { pararMp3 = true; return true; }  // primero termina el MP3
  if (mp3Sonando) {   // luces al ritmo del MP3: graves, medios y agudos
    static float suave[N_CANALES] = {0, 0, 0};
    for (uint8_t i = 0; i < N_CANALES; i++) { suave[i] += (mp3Banda[i] - suave[i]) * 0.35f; escribirBrillo(i, suave[i]); }
    return true;
  }
  if (midiListo && mp3Sonando) { pararMp3 = true; return true; }
  if (midiListo) {
    midiListo = false;
    if (cancion >= 0) terminarCancion();
    enSecuencia = false; siguientePendiente = -1;
    if (melRaw) free(melRaw);
    melRaw = melNueva; melCuantas = melNuevaCuantas; melNueva = nullptr;
    iniciarCancion(CANCION_EXTERNA);
  }
  if (pedirCancion >= 0) { int8_t n = pedirCancion; pedirCancion = -1; enSecuencia = false; siguientePendiente = -1; iniciarCancion(n); }
  if (pedirSecuencia) {
    pedirSecuencia = false;
    int8_t n = siguienteElegida(-1);
    siguientePendiente = -1;
    if (n >= 0) { enSecuencia = true; iniciarCancion(n); }
  }
  // pausa de 2 s entre canciones de la secuencia
  if (cancion < 0 && siguientePendiente >= 0 && (int32_t)(millis() - siguienteEn) >= 0) {
    int8_t n = siguientePendiente; siguientePendiente = -1; iniciarCancion(n);
  }
  if (cancion < 0) {
    if (siguientePendiente < 0) return false;
    // pausa entre canciones de la secuencia: las luces se apagan suavemente hasta el umbral
    static uint32_t ultPausa = 0;
    uint32_t ah = millis(), d = ah - ultPausa; ultPausa = ah; if (d > 100) d = 100;
    float kp = expf(-(float)d / 280.0f);
    for (uint8_t i = 0; i < N_CANALES; i++) { envolvente[i] *= kp; escribirBrillo(i, envolvente[i]); }
    return true;
  }

  uint32_t ahora = millis();
  uint32_t t = ahora - notaInicio;
  // articulación: un respiro al final de cada nota (88 % en las internas; 20 ms en MIDI)
  uint32_t corte = cancion == CANCION_EXTERNA ? (notaDur > 60 ? notaDur - 20 : notaDur * 2 / 3) : notaDur * 88 / 100;
  if (notaSonando && t >= corte) { silencio(); notaSonando = false; }
  if (t >= notaDur) {
    notaIdx++;
    if (notaIdx >= cuantasNotas()) {
      int8_t actual = cancion;
      terminarCancion();
      if (enSecuencia) {
        int8_t n = siguienteElegida(actual);
        if (n >= 0) { siguientePendiente = n; siguienteEn = millis() + 2000; cancionSonando = n; return true; }
        enSecuencia = false;
      }
      return false;
    }
    empezarNota(ahora);
  }
  static uint32_t ultimo = 0;
  uint32_t dt = ahora - ultimo; ultimo = ahora;
  if (dt > 100) dt = 100;
  float k = expf(-(float)dt / 280.0f);
  for (uint8_t i = 0; i < N_CANALES; i++) { envolvente[i] *= k; escribirBrillo(i, envolvente[i]); }
  return true;
}

// ---------- Ajustes guardados ----------

void cargarAjustes() {
  Preferences p; p.begin("ajustes", true);
  brilloMin  = p.getFloat("min", brilloMin);
  brilloMax  = p.getFloat("max", brilloMax);
  gammaCurva = p.getFloat("gamma", gammaCurva);
  encendido  = p.getBool("enc", true);
  mascara    = p.getUChar("masc", 0b111);
  efecto     = p.getUChar("ef", EF_RESPIRA);
  irregular  = p.getBool("irr", true);
  periodo    = p.getUShort("per", 3500);
  revRemota  = p.getInt("rev", 0);
  ordenHecha = p.getInt("orden", 0);
  volumen    = p.getUChar("vol", 60);
  listaSel   = p.getUShort("lista", 0x7FFF);
  graves     = p.getChar("graves", 0);
  agudos     = p.getChar("agudos", 0);
  tono       = p.getChar("tono", 0);
  sincro     = MIC_INSTALADO && p.getBool("sincro", false);
  sensibilidad = p.getUChar("sens", 60);
  // Tras actualizar el firmware, volver a aplicar toda la configuración del panel
  // (la v11 no tomó el efecto porque la revisión ya estaba guardada por la v10).
  if (p.getInt("fw", 0) != FW_VERSION) revRemota = 0;
  p.end();
  if (efecto >= N_EFECTOS) efecto = EF_RESPIRA;
}

void guardarAjustes() {
  Preferences p; p.begin("ajustes", false);
  p.putFloat("min", brilloMin); p.putFloat("max", brilloMax); p.putFloat("gamma", gammaCurva);
  p.putBool("enc", encendido); p.putUChar("masc", mascara);
  p.putUChar("ef", efecto); p.putBool("irr", irregular); p.putUShort("per", periodo);
  p.putInt("rev", revRemota);
  p.putUChar("vol", volumen); p.putUShort("lista", listaSel); p.putChar("graves", graves); p.putChar("agudos", agudos); p.putChar("tono", tono); p.putBool("sincro", sincro); p.putUChar("sens", sensibilidad); p.putInt("fw", FW_VERSION);
  p.end();
}

// ---------- Ajustes en vivo (solo red local) ----------
// http://<ip>/                         -> estado en JSON
// http://<ip>/ajustar?min=&max=&gamma=  -> cambia y guarda la curva
// http://<ip>/fijo?duty=0.03&seg=30     -> ciclo fijo para calibrar; duty=-1 cancela

WebServer servidor(80);
bool servidorListo = false;

String estado() {
  char b[220];
  snprintf(b, sizeof b,
           "{\"version\":%d,\"efecto\":%d,\"irregular\":%d,\"periodo\":%d,\"min\":%.3f,\"max\":%.3f,\"gamma\":%.2f,\"fijo\":%.3f,\"rev\":%ld}\n",
           FW_VERSION, efecto, irregular ? 1 : 0, periodo, brilloMin, brilloMax, gammaCurva, (float)fijoDuty, (long)revRemota);
  return String(b);
}

void iniciarServidor() {
  servidor.on("/", []() { servidor.send(200, "application/json", estado()); });
  servidor.on("/ajustar", []() {
    if (servidor.hasArg("min"))   brilloMin  = constrain(servidor.arg("min").toFloat(), 0.0f, 0.3f);
    if (servidor.hasArg("max"))   brilloMax  = constrain(servidor.arg("max").toFloat(), 0.05f, 1.0f);
    if (servidor.hasArg("gamma")) gammaCurva = constrain(servidor.arg("gamma").toFloat(), 1.0f, 4.0f);
    if (brilloMin > brilloMax) brilloMin = brilloMax;
    guardarAjustes();
    servidor.send(200, "application/json", estado());
  });
  servidor.on("/fijo", []() {
    float d = servidor.hasArg("duty") ? servidor.arg("duty").toFloat() : -1.0f;
    uint32_t s = servidor.hasArg("seg") ? (uint32_t)servidor.arg("seg").toInt() : 30;
    if (s > 300) s = 300;
    fijoDuty   = (d < 0.0f) ? -1.0f : constrain(d, 0.0f, 1.0f);
    fijoHasta  = millis() + s * 1000UL;
    fijoRemoto = false;
    servidor.send(200, "application/json", estado());
  });
  servidor.begin();
  servidorListo = true;
}

// ---------- Auto-actualización desde ocre.mx ----------

void revisarActualizacionSinVigilante() {
  NetworkClientSecure cliente;
  cliente.useBuiltinCACertBundle();  // valida el certificado de ocre.mx

  HTTPClient http;
  String urlVersion = String(URL_BASE) + "version.txt?t=" + String(esp_random());
  if (!http.begin(cliente, urlVersion)) {
    Serial.println("[ACT] No se pudo iniciar la consulta");
    return;
  }
  int codigo = http.GET();
  if (codigo != 200) {
    Serial.printf("[ACT] version.txt respondió %d\n", codigo);
    http.end();
    return;
  }
  int remota = http.getString().toInt();
  http.end();
  Serial.printf("[ACT] Versión instalada %d, publicada %d\n", FW_VERSION, remota);
  if (remota <= FW_VERSION) return;

  Serial.println("[ACT] Descargando firmware nuevo...");
  apagarTodo();
  httpUpdate.onProgress(senalActualizando);
  httpUpdate.rebootOnUpdate(true);
  String urlBin = String(URL_BASE) + "firmware.bin?v=" + String(remota);
  t_httpUpdate_return r = httpUpdate.update(cliente, urlBin);
  if (r == HTTP_UPDATE_FAILED) {
    Serial.printf("[ACT] Falló: %s\n", httpUpdate.getLastErrorString().c_str());
  }
}

void revisarActualizacion() {
  disableLoopWDT();   // la consulta y la descarga pueden tardar más que el vigilante
  pausarRemoto = true;
  revisarActualizacionSinVigilante();
  pausarRemoto = false;
  enableLoopWDT();
}

// ---------- Control remoto: tarea con espera abierta ----------

TaskHandle_t tareaRemota = nullptr;

void aplicarLinea(const String &clave, const String &valor, bool &cambio) {
  if (clave == "encendido")      { encendido = valor.toInt() != 0; cambio = true; }
  else if (clave == "canales")   { uint8_t m = 0; for (uint8_t i = 0; i < N_CANALES && i < valor.length(); i++) if (valor[i] == '1') m |= 1 << i; mascara = m; cambio = true; }
  else if (clave == "efecto")    { int e = valor.toInt(); efecto = (e >= 0 && e < N_EFECTOS) ? e : EF_RESPIRA; cambio = true; }
  else if (clave == "irregular") { irregular = valor.toInt() != 0; cambio = true; }
  else if (clave == "periodo")   { periodo = constrain(valor.toInt(), 600, 12000); cambio = true; }
  else if (clave == "min")       { brilloMin  = constrain(valor.toFloat(), 0.0f, 0.3f); cambio = true; }
  else if (clave == "max")       { brilloMax  = constrain(valor.toFloat(), 0.05f, 1.0f); cambio = true; }
  else if (clave == "gamma")     { gammaCurva = constrain(valor.toFloat(), 1.0f, 4.0f); cambio = true; }
  else if (clave == "volumen")   { volumen = constrain(valor.toInt(), 0, 100); cambio = true; }
  else if (clave == "graves")    { graves = constrain(valor.toInt(), -12, 12); cambio = true; }
  else if (clave == "agudos")    { agudos = constrain(valor.toInt(), -12, 12); cambio = true; }
  else if (clave == "lista")     { uint16_t m = 0; for (uint8_t i = 0; i < 16 && i < valor.length(); i++) if (valor[i] == '1') m |= 1 << i; listaSel = m; cambio = true; }
  else if (clave == "tono")      { tono = constrain(valor.toInt(), -12, 12); cambio = true; }
  else if (clave == "sincro")    { sincro = MIC_INSTALADO && valor.toInt() != 0; cambio = true; }
  else if (clave == "sens")      { sensibilidad = constrain(valor.toInt(), 0, 100); cambio = true; }
}

// Devuelve true si el servidor contestó bien.
uint32_t ultimaDuracionMs = 0;   // cuánto tardó la última consulta
bool ultimaConCambio = false;
bool consultarRemoto(HTTPClient &http, NetworkClientSecure &cliente) {
  char url[240];
  char url2[300];
  snprintf(url, sizeof url, "%s?v=%d&rev=%ld&rssi=%d&up=%lu&ip=%s&cancion=%d&resta=%u", URL_REMOTO, FW_VERSION,
           (long)revRemota, WiFi.RSSI(), (unsigned long)(millis() / 1000),
           WiFi.localIP().toString().c_str(), cancionSonando, cancionResta);
  if (enSecuencia) strncat(url, "&sec=1", sizeof url - strlen(url) - 1);
  if (mp3Sonando) { char m[48]; snprintf(m, sizeof m, "&mp3=%s&avance=%u", mp3Id, mp3Avance); strncat(url, m, sizeof url - strlen(url) - 1); }
  else if (cancionSonando == CANCION_EXTERNA) { char m[48]; snprintf(m, sizeof m, "&midi=%s", midiId); strncat(url, m, sizeof url - strlen(url) - 1); }
  // Medidor activo: consultas cortas y seguidas con el nivel del micrófono; si no, espera abierta.
  snprintf(url2, sizeof url2, "%s&nivel=%d&pico=%d&golpes=%lu&umbral=%d&piso=%d%s", url, (int)(micCorta * 10), (int)(micPico * 10),
           (unsigned long)micGolpes, (int)(umbralRuido() * 10), (int)(micPiso * 10), medirSeg > 0 ? "" : "&espera=1");
  if (!http.begin(cliente, url2)) return false;
  uint32_t t0 = millis();
  int codigo = http.GET();
  ultimaDuracionMs = millis() - t0;
  if (codigo != 200) { http.end(); return false; }
  String cuerpo = http.getString();
  http.end();
  if (cuerpo.indexOf("fin=1") < 0) return false;  // respuesta incompleta: no aplicar nada

  int p = cuerpo.indexOf("rev=");
  if (p < 0) return false;
  int32_t revNueva = cuerpo.substring(p + 4).toInt();
  bool aplicar = (revNueva != revRemota);
  ultimaConCambio = aplicar;

  bool cambio = false;
  float pDuty = -1.0f; int pSeg = 0;
  int inicio = 0;
  while (inicio < (int)cuerpo.length()) {
    int fin = cuerpo.indexOf('\n', inicio);
    if (fin < 0) fin = cuerpo.length();
    String linea = cuerpo.substring(inicio, fin);
    inicio = fin + 1;
    int igual = linea.indexOf('=');
    if (igual <= 0) continue;
    String clave = linea.substring(0, igual), valor = linea.substring(igual + 1);
    if (clave == "orden") {
      int dos = valor.indexOf(':');
      int32_t id = valor.toInt();
      String tipo = dos > 0 ? valor.substring(dos + 1) : "";
      if (id > 0 && id != ordenHecha) {
        ordenHecha = id;
        Preferences pr; pr.begin("ajustes", false); pr.putInt("orden", id); pr.end();  // antes de ejecutar: no se repite tras reiniciar
        if (tipo == "reiniciar") pedirReinicio = true;
        else if (tipo == "actualizar") pedirRevision = true;
        else if (tipo == "parar") pedirParar = true;
        else if (tipo.startsWith("midi") && tipo.length() > 4 && tipo.length() < 36) {
          strncpy(midiId, tipo.c_str() + 4, sizeof midiId - 1); midiId[sizeof midiId - 1] = 0;
          pedirMidi = true;
        }
        else if (tipo.startsWith("mp3") && tipo.length() > 3 && tipo.length() < 36) {
          strncpy(mp3Id, tipo.c_str() + 3, sizeof mp3Id - 1); mp3Id[sizeof mp3Id - 1] = 0;
          if (cancion >= 0) pedirParar = true;   // detiene la melodía
          enSecuencia = false; pedirMp3 = true;
        }
        else if (tipo == "secuencia") pedirSecuencia = true;
        else if (tipo.startsWith("tocar")) { int c = tipo.substring(5).toInt(); if (c >= 0 && c < N_CANCIONES) pedirCancion = c; }
        Serial.printf("[REM] Orden %ld: %s\n", (long)id, tipo.c_str());
      }
    }
    else if (clave == "medir") medirSeg = constrain(valor.toInt(), 0, 600);
    else if (clave == "pruebaDuty") pDuty = valor.toFloat();
    else if (clave == "pruebaSeg") pSeg = valor.toInt();
    else if (aplicar) aplicarLinea(clave, valor, cambio);
  }
  if (brilloMin > brilloMax) brilloMin = brilloMax;

  // Prueba de brillo fijo pedida desde el panel
  if (pSeg > 0 && pDuty >= 0.0f) {
    fijoDuty   = constrain(pDuty, 0.0f, 1.0f);
    fijoHasta  = millis() + (uint32_t)min(pSeg, 120) * 1000UL;
    fijoRemoto = true;
  } else if (fijoRemoto) {
    fijoDuty = -1.0f; fijoRemoto = false;
  }

  if (aplicar) {
    revRemota = revNueva;
    if (cambio) guardarAjustes();
    Serial.printf("[REM] Configuración rev %ld aplicada\n", (long)revNueva);
  }
  return true;
}

void bucleRemoto(void *) {
  NetworkClientSecure cliente;
  cliente.useBuiltinCACertBundle();
  HTTPClient http;
  http.setReuse(true);       // conserva la conexión segura entre consultas
  http.setTimeout(30000);    // el servidor retiene hasta 20 s
  http.setConnectTimeout(8000);
  for (;;) {
    if (pausarRemoto || WiFi.status() != WL_CONNECTED) { vTaskDelay(pdMS_TO_TICKS(1000)); continue; }
    if (!consultarRemoto(http, cliente)) vTaskDelay(pdMS_TO_TICKS(3000));  // error: reintento en 3 s
    // Si el servidor contestó rápido sin cambios, no está reteniendo la consulta:
    // esperar 5 s para no saturarlo. Con espera abierta, volver a preguntar al instante.
    else if (medirSeg > 0) vTaskDelay(pdMS_TO_TICKS(350));   // medidor del panel abierto
    else if (!ultimaConCambio && ultimaDuracionMs < 2000) vTaskDelay(pdMS_TO_TICKS(5000));
    else vTaskDelay(pdMS_TO_TICKS(50));
  }
}

// ---------- Wi-Fi + OTA local ----------

bool otaListo = false;
uint32_t conectadoDesde = 0;
uint32_t ultimaRevision = 0;
bool primeraRevisionHecha = false;

void iniciarWifi() {
  Preferences prefs;
  prefs.begin("wifi", false);
#ifndef PUBLICO
  prefs.putString("ssid", WIFI_SSID);   // aprovisionamiento por USB
  prefs.putString("pass", WIFI_PASS);
#endif
  String ssid = prefs.getString("ssid", "");
  String pass = prefs.getString("pass", "");
  prefs.end();

  if (ssid.isEmpty()) {
    Serial.println("[WiFi] Sin credenciales guardadas; cargar una vez la versión por USB");
    return;
  }
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(OTA_NOMBRE);
  WiFi.setAutoReconnect(true);
  WiFi.begin(ssid.c_str(), pass.c_str());
  Serial.printf("[WiFi] Conectando a %s...\n", ssid.c_str());
}

void atenderWifi() {
  static bool conectado = false;
  bool ahora = (WiFi.status() == WL_CONNECTED);
  if (ahora && !conectado) {
    conectadoDesde = millis();
    Serial.printf("[WiFi] Conectado. IP: %s  RSSI: %d dBm\n",
                  WiFi.localIP().toString().c_str(), WiFi.RSSI());
    if (!otaListo) {
      ArduinoOTA.setHostname(OTA_NOMBRE);
      ArduinoOTA.onStart([]() { apagarTodo(); });
      ArduinoOTA.onProgress([](unsigned int a, unsigned int b) { senalActualizando(a, b); });
      ArduinoOTA.begin();
      otaListo = true;
      if (!servidorListo) iniciarServidor();
      if (!tareaRemota) xTaskCreatePinnedToCore(bucleRemoto, "remoto", 12288, nullptr, 1, &tareaRemota, 0);
    }
  } else if (!ahora && conectado) {
    Serial.println("[WiFi] Desconectado, reintentando...");
  }
  conectado = ahora;
  if (otaListo) ArduinoOTA.handle();

  if (conectado) {
    uint32_t t = millis();
    if (cancion >= 0) {
      // no interrumpir una canción con la revisión de actualizaciones
    } else if (!primeraRevisionHecha && t - conectadoDesde >= PRIMERA_REVISION_MS) {
      primeraRevisionHecha = true;
      ultimaRevision = t;
      revisarActualizacion();
    } else if (primeraRevisionHecha && t - ultimaRevision >= REVISAR_CADA_MS) {
      ultimaRevision = t;
      revisarActualizacion();
    }
  }
}

// ---------- Programa ----------

void setup() {
  Serial.begin(115200);
  cargarAjustes();
  for (uint8_t i = 0; i < N_CANALES; i++) ledcAttach(PINES[i], PWM_FREQ_HZ, PWM_BITS);
  // La bocina usa otra resolución (10 bits) para tener su propio temporizador:
  // cambiar su frecuencia nunca toca el PWM de las series.
  ledcAttach(PIN_BOCINA, 2000, 10);
  xTaskCreatePinnedToCore(tareaAudio, "audio", 12288, nullptr, 2, nullptr, 1);
  ledcWrite(PIN_BOCINA, 0);
  ultimoMs = millis();
  relojEfecto = ultimoMs;
  iniciarEfecto(relojEfecto);
  if (MIC_INSTALADO) {
    analogReadResolution(12);
    analogSetPinAttenuation(PIN_MIC, ADC_11db);
    xTaskCreatePinnedToCore(bucleMic, "mic", 3072, nullptr, 2, &tareaMic, 1);
  }
  Serial.printf("Series navidad v%d: efecto %d en %d canales\n", FW_VERSION, efecto, N_CANALES);

  iniciarWifi();
  enableLoopWDT();  // si el programa se traba más de unos segundos, la placa se reinicia sola
}

void loop() {
  if (!avanzarMusica()) avanzarEfectos();
  atenderWifi();
  if (fijoDuty >= 0.0f && (int32_t)(millis() - fijoHasta) >= 0) { fijoDuty = -1.0f; fijoRemoto = false; }
  if (servidorListo) servidor.handleClient();
  if (pedirReinicio) { apagarTodo(); delay(300); ESP.restart(); }
  if (pedirRevision && cancion < 0 && WiFi.status() == WL_CONNECTED) { pedirRevision = false; ultimaRevision = millis(); revisarActualizacion(); }
  delay(10);
}
