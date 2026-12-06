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
#include <WebServer.h>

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

// ---------- Control remoto (panel en apps.ocre.mx/series-navidad/) ----------
// La placa consulta la configuración cada CONSULTA_CADA_MS en una tarea aparte
// (núcleo 0) para que la conexión HTTPS nunca interrumpa el desvanecido.
const char*    URL_REMOTO       = "https://apps.ocre.mx/series-navidad/api/dispositivo.php";
const uint32_t CONSULTA_CADA_MS = 5000;

// ---------- Configuración ----------

const uint8_t N_CANALES = 3;                 // 1 canal por serie
const uint8_t PINES[N_CANALES] = {8, 9, 10};  // salidas a los optos (canal 1, 2, 3)
const uint8_t PIN_LED_PLACA = 48;            // LED RGB integrado

const uint32_t PWM_FREQ_HZ = 1200;  // múltiplo de 120 Hz (sin batido); pulsos largos encienden mejor en niveles bajos
const uint8_t  PWM_BITS    = 12;             // 0..4095

// Ajustes de brillo (se guardan en la NVS y se cambian en vivo desde http://<ip>/ajustar)
float brilloMin   = 0.02f;  // piso: umbral donde la serie apenas enciende (evita el "apagón de golpe")
float brilloMax   = 0.60f;  // tope de brillo
float gammaCurva  = 2.4f;   // curva perceptual

// Modo de prueba: mantiene un ciclo de trabajo fijo para calibrar el piso
volatile float    fijoDuty  = -1.0f;   // <0 = desactivado
volatile uint32_t fijoHasta = 0;
volatile bool     fijoRemoto = false;  // la prueba la pidió el panel

// Ajustes que también llegan del panel remoto
volatile bool     encendido = true;
volatile uint8_t  mascara   = 0b111;   // bit i = canal i habilitado
volatile uint16_t durMin    = 2000;    // ms
volatile uint16_t durMax    = 5000;    // ms
volatile int32_t  revRemota = 0;       // revisión de configuración aplicada
volatile bool     pausarRemoto = false; // durante la auto-actualización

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

void escribirBrillo(uint8_t i, float nivel) {  // nivel 0..1
  float b;
  float fd = fijoDuty;
  if (!(mascara & (1 << i))) {
    b = 0.0f;                                      // canal deshabilitado
  } else if (fd >= 0.0f) {
    b = fd;                                        // modo de prueba
  } else if (!encendido) {
    b = 0.0f;
  } else {
    // El fondo del desvanecido es el umbral, NUNCA cero: un instante en cero
    // se ve como parpadeo al cambiar de bajada a subida.
    if (nivel < 0.0f) nivel = 0.0f;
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
  for (uint8_t i = 0; i < N_CANALES; i++) ledcWrite(PINES[i], INVERTIR ? DUTY_MAX : 0);
  rgbLedWrite(PIN_LED_PLACA, 0, 0, 0);
}

// Señal de "actualizando": las series parpadean 0.5 s encendidas / 0.5 s apagadas
// (a 30 % de brillo) mientras se descarga el firmware nuevo. Se llama desde el
// aviso de avance de la descarga, porque el programa principal está detenido.
const float BRILLO_SENAL = 0.30f;
void senalActualizando(int, int) {
  bool on = ((millis() / 500) % 2) == 0;
  uint32_t duty = on ? (uint32_t)(BRILLO_SENAL * DUTY_MAX) : 0;
  for (uint8_t i = 0; i < N_CANALES; i++) {
    if (mascara & (1 << i)) ledcWrite(PINES[i], INVERTIR ? DUTY_MAX - duty : duty);
  }
  rgbLedWrite(PIN_LED_PLACA, on ? 40 : 0, on ? 22 : 0, on ? 7 : 0);
}

// ---------- Ajustes en vivo (solo red local) ----------
// http://<ip>/                       -> estado en JSON
// http://<ip>/ajustar?min=&max=&gamma= -> cambia y guarda la curva
// http://<ip>/fijo?duty=0.03&seg=30    -> mantiene un ciclo fijo (calibrar); duty=-1 cancela

WebServer servidor(80);
bool servidorListo = false;

void cargarAjustes() {
  Preferences p; p.begin("ajustes", true);
  brilloMin  = p.getFloat("min", brilloMin);
  brilloMax  = p.getFloat("max", brilloMax);
  gammaCurva = p.getFloat("gamma", gammaCurva);
  encendido  = p.getBool("enc", true);
  mascara    = p.getUChar("masc", 0b111);
  durMin     = p.getUShort("dmin", 2000);
  durMax     = p.getUShort("dmax", 5000);
  revRemota  = p.getInt("rev", 0);
  p.end();
}

void guardarAjustes() {
  Preferences p; p.begin("ajustes", false);
  p.putFloat("min", brilloMin); p.putFloat("max", brilloMax); p.putFloat("gamma", gammaCurva);
  p.putBool("enc", encendido); p.putUChar("masc", mascara);
  p.putUShort("dmin", durMin); p.putUShort("dmax", durMax); p.putInt("rev", revRemota);
  p.end();
}

// Escala la tabla fija (2–5 s) al rango elegido en el panel, conservando su irregularidad.
uint16_t duracionDe(uint8_t indice) {
  uint32_t a = durMin, b = durMax;
  if (b < a) b = a;
  return (uint16_t)(a + ((uint32_t)(TIEMPOS[indice] - 2000) * (b - a)) / 3000UL);
}

String estado() {
  char b[200];
  snprintf(b, sizeof b, "{\"version\":%d,\"min\":%.3f,\"max\":%.3f,\"gamma\":%.2f,\"fijo\":%.3f}\n",
           FW_VERSION, brilloMin, brilloMax, gammaCurva, fijoDuty);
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
    fijoDuty  = (d < 0.0f) ? -1.0f : constrain(d, 0.0f, 1.0f);
    fijoHasta = millis() + s * 1000UL;
    fijoRemoto = false;
    servidor.send(200, "application/json", estado());
  });
  servidor.begin();
  servidorListo = true;
}

// ---------- Auto-actualización desde ocre.mx ----------

void revisarActualizacionSinVigilante();

void revisarActualizacion() {
  disableLoopWDT();   // la consulta y la descarga pueden tardar más que el vigilante
  pausarRemoto = true;
  revisarActualizacionSinVigilante();
  pausarRemoto = false;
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
  httpUpdate.onProgress(senalActualizando);
  httpUpdate.rebootOnUpdate(true);
  String urlBin = String(URL_BASE) + "firmware.bin?v=" + String(remota);
  t_httpUpdate_return r = httpUpdate.update(cliente, urlBin);
  if (r == HTTP_UPDATE_FAILED) {
    Serial.printf("[ACT] Falló: %s\n", httpUpdate.getLastErrorString().c_str());
  }
}

// ---------- Control remoto: tarea de consulta ----------

TaskHandle_t tareaRemota = nullptr;

void aplicarLinea(const String &clave, const String &valor, bool &cambio, int32_t revNueva) {
  if (revNueva == revRemota) return;  // ya aplicada; solo la prueba se atiende siempre
  if (clave == "encendido")      { encendido = valor.toInt() != 0; cambio = true; }
  else if (clave == "canales")   { uint8_t m = 0; for (uint8_t i = 0; i < N_CANALES && i < valor.length(); i++) if (valor[i] == '1') m |= 1 << i; mascara = m; cambio = true; }
  else if (clave == "min")       { brilloMin  = constrain(valor.toFloat(), 0.0f, 0.3f); cambio = true; }
  else if (clave == "max")       { brilloMax  = constrain(valor.toFloat(), 0.05f, 1.0f); cambio = true; }
  else if (clave == "gamma")     { gammaCurva = constrain(valor.toFloat(), 1.0f, 4.0f); cambio = true; }
  else if (clave == "durMin")    { durMin = constrain(valor.toInt(), 300, 30000); cambio = true; }
  else if (clave == "durMax")    { durMax = constrain(valor.toInt(), 300, 30000); cambio = true; }
}

void consultarRemoto(NetworkClientSecure &cliente) {
  HTTPClient http;
  http.setTimeout(4000);
  char url[220];
  snprintf(url, sizeof url, "%s?v=%d&rev=%ld&rssi=%d&up=%lu&ip=%s", URL_REMOTO, FW_VERSION,
           (long)revRemota, WiFi.RSSI(), (unsigned long)(millis() / 1000),
           WiFi.localIP().toString().c_str());
  if (!http.begin(cliente, url)) return;
  int codigo = http.GET();
  if (codigo != 200) { http.end(); return; }
  String cuerpo = http.getString();
  http.end();
  if (cuerpo.indexOf("fin=1") < 0) return;  // respuesta incompleta: no aplicar nada

  // Primero la revisión, para saber si hay que aplicar la configuración.
  int p = cuerpo.indexOf("rev=");
  if (p < 0) return;
  int32_t revNueva = cuerpo.substring(p + 4).toInt();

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
    if (clave == "pruebaDuty") pDuty = valor.toFloat();
    else if (clave == "pruebaSeg") pSeg = valor.toInt();
    else aplicarLinea(clave, valor, cambio, revNueva);
  }
  if (brilloMin > brilloMax) brilloMin = brilloMax;

  // Prueba de brillo fijo pedida desde el panel
  if (pSeg > 0 && pDuty >= 0.0f) {
    fijoDuty = constrain(pDuty, 0.0f, 1.0f);
    fijoHasta = millis() + (uint32_t)min(pSeg, 120) * 1000UL;
    fijoRemoto = true;
  } else if (fijoRemoto) {
    fijoDuty = -1.0f; fijoRemoto = false;
  }

  if (revNueva != revRemota) {
    revRemota = revNueva;
    if (cambio) guardarAjustes();
    Serial.printf("[REM] Configuración rev %ld aplicada\n", (long)revNueva);
  }
}

void bucleRemoto(void *) {
  NetworkClientSecure cliente;
  cliente.useBuiltinCACertBundle();
  for (;;) {
    if (!pausarRemoto && WiFi.status() == WL_CONNECTED) consultarRemoto(cliente);
    vTaskDelay(pdMS_TO_TICKS(CONSULTA_CADA_MS));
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
  cargarAjustes();

  uint32_t ahora = millis();
  for (uint8_t i = 0; i < N_CANALES; i++) {
    ledcAttach(PINES[i], PWM_FREQ_HZ, PWM_BITS);
    canales[i].indice     = (i * 5) % N_TIEMPOS;
    canales[i].duracionMs = duracionDe(canales[i].indice);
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
      c.duracionMs = duracionDe(c.indice);
      c.inicioMs   = ahora;
      transcurrido = 0;
    }
    float t = (float)transcurrido / c.duracionMs;
    escribirBrillo(i, c.subiendo ? t : 1.0f - t);
  }

  atenderWifi();
  if (fijoDuty >= 0.0f && (int32_t)(millis() - fijoHasta) >= 0) { fijoDuty = -1.0f; fijoRemoto = false; }
  if (servidorListo) servidor.handleClient();
  delay(10);
}
