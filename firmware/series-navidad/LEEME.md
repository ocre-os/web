# Firmware: series navideñas (ESP32-S3 Super Mini)

Fade irregular en 3 canales (una serie LED de 125 V por canal, TIP41C + 4N25).

La placa revisa al arrancar y cada hora `https://ocre.mx/firmware/series-navidad/version.txt`.
Si el número publicado es mayor que el suyo, descarga `firmware.bin` (HTTPS validado) y reinicia.

## Publicar una versión nueva

1. Subir `FW_VER` (o compilar con `-DFW_VER=<n>`).
2. Compilar la versión **pública** (sin credenciales Wi-Fi):
   `arduino-cli compile --fqbn "esp32:esp32:esp32s3:USBMode=hwcdc,CDCOnBoot=cdc,FlashSize=4M,PSRAM=disabled,PartitionScheme=min_spiffs" --build-property "compiler.cpp.extra_flags=-DPUBLICO -DFW_VER=<n>" --output-dir publico .`
3. Copiar `publico/series_fade.ino.bin` a `public/firmware/series-navidad/firmware.bin`
   y poner `<n>` en `public/firmware/series-navidad/version.txt`.
4. Commit en `main` y `bash scripts/publicar.sh produccion`.

## Credenciales

Nunca se publican. Se cargan una sola vez por USB con una compilación que incluye
`secrets.h` (no está en este repositorio); la placa las guarda en su memoria interna (NVS).
