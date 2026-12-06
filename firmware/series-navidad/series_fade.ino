/*
  Series navideñas - fade irregular, 3 canales (uno por serie)
  -------------------------------------------------------------
  Placa: ESP32-S3 Super Mini · Core Arduino-ESP32 3.x / 4.x

  - Cada canal sube y baja sin parar; la duración de cada tramo sale de una
    TABLA FIJA de tiempos irregulares (2 a 5 s). Brillo máximo limitado.
  - El LED RGB de la placa (GPIO 48) imita al canal 1.
  - Wi-Fi (secrets.h) + OTA local.
  - AUTO-ACTUALIZACIÓN: revisa ocre.mx al arrancar y cada hora. Si la versión
    publicada es mayor que FW_VERSION, descarga el firmware nuevo y reinicia.
    Para publicar una versión: subir FW_VERSION, compilar y publicar el .bin
    y version.txt en ocre.mx/firmware/series-navidad/.
*/

#include <Arduino.h>
#include <WiFi.h>
#include <ArduinoOTA.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <NetworkClientSecure.h>
#include <Preferences.h>

// Credenciales Wi-Fi: NUNCA van en el firmware publicado.
// - Compilación de aprovisionamiento (por USB, con secrets.h): las guarda en la
//   memoria interna (NVS) de la placa.
// - Compilación pública (-DPUBLICO, la que se sube a ocre.mx): no las contiene
//   y las lee de la NVS.
#ifndef PUBLICO
#include "secrets.h"
#endif
#define OTA_NOMBRE "series-navidad"

// ---------- Versión y actualización ----------

#ifndef FW_VER
#define FW_VER 4
#endif
const int      FW_VERSION      = FW_VER;
const char*    URL_BASE        = "https://ocre.mx/firmware/series-navidad/";
const uint32_t REVISAR_CADA_MS = 60UL * 60UL * 1000UL;  // cada hora
const uint32_t PRIMERA_REVISION_MS = 20000;              // 20 s tras conectar

// ---------- Configuración ----------

const uint8_t N_CANALES = 3;                 // 1 canal por serie
const uint8_t PINES[N_CANALES] = {8, 9, 10};  // salidas a los optos (canal 1, 2, 3)
const uint8_t PIN_LED_PLACA = 48;            // LED RGB integrado

const uint32_t PWM_FREQ_HZ = 2400;  // múltiplo exacto de 120 Hz: sin batido con la red
const uint8_t  PWM_BITS    = 12;             // 0..4095
const float    BRILLO_MAX  = 0.60f;          // tope de brillo

const uint8_t COLOR_R = 255, COLOR_G = 140, COLOR_B = 45;  // blanco cálido
const float   BRILLO_LED_PLACA = 0.25f;

// Duraciones en ms, "desordenadas" entre 2 y 5 s; se recorren en orden.
const uint16_t TIEMPOS[] = {
  3200, 2100, 4700, 2600, 3900, 5000, 2300, 4100,
  2900, 4500, 2000, 3600, 4900, 2500, 3400, 4300
};
const uint8_t N_TIEMPOS = sizeof(TIEMPOS) / sizeof(TIEMPOS[0]);

const bool INVERTIR = false;  // opto encendido = serie encendida

// ---------- Estado ----------

struct Canal {
  uint32_t inicioMs;
  uint16_t duracionMs;
  uint8_t  indice;
  bool     subiendo;
};

Canal canales[N_CANALES];
const uint32_t DUTY_MAX = (1UL << PWM_BITS) - 1;

void escribirBrillo(uint8_t i, float nivel) {  // nivel 0..1, curva t*t
  float b = nivel * nivel * BRILLO_MAX;
  uint32_t duty = (uint32_t)(b * DUTY_MAX);
  if (INVERTIR) duty = DUTY_MAX - duty;
  ledcWrite(PINES[i], duty);

  if (i == 0) {
    float k = nivel * nivel * BRILLO_LED_PLACA;
    rgbLedWrite(PIN_LED_PLACA, COLOR_R * k, COLOR_G * k, COLOR_B * k);
  }
}

void apagarTodo() {
  for (uint8_t i = 0; i < N_CANALES; i++) escribirBrillo(i, 0.0f);
}

// ---------- Auto-actualización desde ocre.mx ----------

void revisarActualizacionSinVigilante();

void revisarActualizacion() {
  disableLoopWDT();   // la consulta y la descarga pueden tardar más que el vigilante
  revisarActualizacionSinVigilante();
  enableLoopWDT();
}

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
  httpUpdate.rebootOnUpdate(true);
  String urlBin = String(URL_BASE) + "firmware.bin?v=" + String(remota);
  t_httpUpdate_return r = httpUpdate.update(cliente, urlBin);
  if (r == HTTP_UPDATE_FAILED) {
    Serial.printf("[ACT] Falló: %s\n", httpUpdate.getLastErrorString().c_str());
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
      ArduinoOTA.begin();
      otaListo = true;
    }
  } else if (!ahora && conectado) {
    Serial.println("[WiFi] Desconectado, reintentando...");
  }
  conectado = ahora;
  if (otaListo) ArduinoOTA.handle();

  if (conectado) {
    uint32_t t = millis();
    if (!primeraRevisionHecha && t - conectadoDesde >= PRIMERA_REVISION_MS) {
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

  uint32_t ahora = millis();
  for (uint8_t i = 0; i < N_CANALES; i++) {
    ledcAttach(PINES[i], PWM_FREQ_HZ, PWM_BITS);
    canales[i].indice     = (i * 5) % N_TIEMPOS;
    canales[i].duracionMs = TIEMPOS[canales[i].indice];
    canales[i].subiendo   = (i % 2 == 0);
    canales[i].inicioMs   = ahora;
    escribirBrillo(i, 0.0f);
  }
  Serial.printf("Series navidad v%d: fade irregular en %d canales\n", FW_VERSION, N_CANALES);

  iniciarWifi();
  enableLoopWDT();  // si el programa se traba más de unos segundos, la placa se reinicia sola
}

void loop() {
  uint32_t ahora = millis();

  for (uint8_t i = 0; i < N_CANALES; i++) {
    Canal &c = canales[i];
    uint32_t transcurrido = ahora - c.inicioMs;
    if (transcurrido >= c.duracionMs) {
      c.subiendo   = !c.subiendo;
      c.indice     = (c.indice + 1) % N_TIEMPOS;
      c.duracionMs = TIEMPOS[c.indice];
      c.inicioMs   = ahora;
      transcurrido = 0;
    }
    float t = (float)transcurrido / c.duracionMs;
    escribirBrillo(i, c.subiendo ? t : 1.0f - t);
  }

  atenderWifi();
  delay(10);
}
