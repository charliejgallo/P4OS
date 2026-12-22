# La flash del firmware: qué ocupa y cómo hacer lugar

Medido el 2026-11-29 sobre la 0.36.0 (perfil `rev1_3`).

**Hecho el mismo día (la opción 1, con un cambio del usuario):** el inglés
embebido va comprimido (87 KB en la flash) y **el alemán dejó el
firmware**: viene sólo de la Tienda, como el portugués, el francés y el
italiano. Una placa en alemán sin el pack en la tarjeta muestra el inglés
hasta que esté. El firmware pasó de 7 921 872 a 7 555 664 bytes: **358 KB
menos, 767 KB libres (9 %)**. Lo demás sigue sin moverse.

**Hecho el 2026-12-21: las fuentes y los auxiliares del Programador,
comprimidos.** Los dibujos de las letras de las 19 fuentes (Inter, mono e
íconos) pasaron de 1 507 KB a 750 KB con deflate (`tools/font_z.py`, que los
generadores llaman solos), y los 15 auxiliares de `esp-serial-flasher` de 111
KB a 44 (`tools/gen_flasher_stubs.py`; `tools/build_fw.sh` avisa si la
librería cambió). El firmware pasó de 7 167 904 a 6 334 624 bytes: **833 KB
menos, 24 % libre**. Cada fuente se abre en PSRAM la primera vez que se mide
una letra suya (1 a 15 ms) y queda abierta (`components/aos_fonts/aos_font_z.c`).
No cuesta mucha PSRAM porque las constantes del firmware ya se copiaban ahí al
arrancar: con 12 fuentes abiertas, en reposo, quedaron 10,58 MB libres contra
10,70 antes. Lo abierto se cuenta en el Monitor junto con las constantes.

Lo que sigue, estimado sobre el binario ese día y sin hacer: los nombres de
las funciones que usan las apps como números (~65 KB, cambia el cargador), los
formatos de mezcla de LVGL que nadie usa (AL88, I1 y ARGB8888 premultiplicado
como destino, ~35 KB, con cuidado por el QR y las apps de terceros),
`BLAKE2_NO_UNROLLING` en monocypher (~15 KB) y PicoTTS a la tarjeta (~150 KB).

## Dónde estamos

- `p4os.bin`: 7 921 024 bytes. La partición de la app (`ota_0` y `ota_1`,
  `partitions.csv`) tiene 0x7F0000 = 8 323 072: **quedan 385 KB, un 5 %**.
- La tabla de particiones no se puede cambiar por OTA sin riesgo: agrandar
  las de la app pediría grabar por USB cada placa. Queda como último
  recurso, no como plan.

## Qué ocupa (`esp_idf_size --archives` y `--files`, `build/rev1_3/p4os.map`)

| Qué | KB | Nota |
|---|---:|---|
| Las fuentes (`aos_fonts`: Inter de 14 a 64, seminegrita 20, números 96 y 144, mono 18 y 22) | 1 330 | ya comprimidas por LVGL (`bitmap_format` 2) |
| Todos los textos literales del firmware, juntos | 600 | el enlazador los junta en una sección sola, que la herramienta le atribuye a `system_time.c` de `esp_timer`; ~150 KB son formatos de `ESP_LOG`, ~75 KB textos de la interfaz en castellano |
| `aos_ui` sin fuentes (íconos `aos_sym_28/44/72` ~270, idiomas embebidos 455, el resto) | 930 | |
| `aos_apps` (las 25 apps propias y los servicios) | 840 | sin sus textos, que están en la fila de arriba |
| LVGL | 505 | |
| `aos_hal` | 490 | |
| La pila Zigbee | 330 | |
| El portal (con la página comprimida, 111 KB) | 215 | |
| `aos_io`, Bluetooth (NimBLE), lwIP, JPEG, mbedTLS, los stubs de `esp-serial-flasher`, códecs de audio, PNG, H.264 por software, SSH, USB... | 100-180 cada uno | |

### Los idiomas embebidos

`aos_lang_embedded.c` trae el catálogo del sistema en inglés (222 KB) y en
alemán (234 KB) **sin comprimir**, para que haya un segundo idioma sin
tarjeta. Al usarlo se copia entero a PSRAM (`embedded_dup` en
`aos_i18n.c`). Comprimidos con deflate quedan en 91 y 96 KB. La ROM del P4
trae `tinfl_decompress`, y el firmware ya tiene zlib.

### Las fuentes

Cada tamaño de Inter de 14 a 36 trae 870 glifos: latín completo, griego,
flechas, matemática, formas, símbolos varios y dingbats
(0x2000-0x27BF). Más o menos el 40 % de cada fuente son esos símbolos y
otro 30 % latín extendido y griego. En los tamaños grandes (28, 32 y 36:
336 KB) casi seguro sobran, pero las apps de la tarjeta también usan estas
fuentes y no se puede saber de antemano qué dibujan.

### Las apps propias, por tamaño (código y datos, sin sus textos)

| App | KB | Se puede pasar a la Tienda |
|---|---:|---|
| Programador (`aos_app_flasher` y `aos_flasher`, más los stubs de `esp-serial-flasher`) | ~265 | sí, pero Ajustes (la sonda SWD del USB) y el portal (`/api/flasher`) lo usan: hay que mover también su página |
| Red (con las herramientas de red cableada) | ~105 | sí; Ethernet en sí queda en el firmware |
| El banco del taller (Banco, Osciloscopio, Electrónica, Serie, Tiras LED) | ~100 | sí, aunque Serie es la consola de otras apps |
| Bus y Módulos | ~70 | mejor no: configuran los sensores del sistema |
| Macro pad | ~47 | sí |
| Monitor | ~30 | sí |
| Home Assistant | ~30 | sí |
| Conversor, Claude, Vida | ~10 cada una | sí, pero ganan poco |
| Ajustes, Archivos, Tienda, Reloj, Fotos, Música, Calendario, Calculadora | | no: son el sistema |

Una app que pasa a la Tienda deja de andar sin tarjeta, se actualiza sola
sin firmware nuevo, y necesita que el firmware exporte lo que usa (la tabla
de símbolos de `aos_dynapp`).

## La medición con `-Os`

El firmware se compila con `CONFIG_COMPILER_OPTIMIZATION_PERF` (`-O2`).
Compilado con `-Os` en un directorio aparte (`build/os_probe`, sin tocar
`build/rev1_3`), **pesa 803 KB menos**: 7 092 048 bytes, un 15 % libre.

| Componente | KB menos | % |
|---|---:|---:|
| `aos_apps` | 163 | 19 |
| LVGL | 107 | 21 |
| Zigbee | 91 | 27 |
| `aos_hal` | 40 | 8 |
| Bluetooth | 33 | 21 |
| `aos_ui` | 30 | 3 |
| `aos_io` | 28 | 16 |
| lwIP | 23 | 18 |
| `aos_flasher` | 19 | 21 |
| mbedTLS, SSH, PNG, la Tienda, 802.15.4, mDNS... | 5 a 20 cada uno | |

Con `-Os`, GCC avisa unos veinte `format-truncation` más (sus cuentas de
rangos son peores), que hoy son errores: para medir se apagaron con un
envoltorio del compilador. Para usarlo de verdad, cada uno se arregla.

**El costo es velocidad.** LVGL dibuja por software en parte, y `aos_hal`
tiene el audio y la pantalla: esos dos conviene dejarlos en `-O2` (se puede
por componente). Las apps de la tarjeta no cambian: se compilan aparte.

## La prueba en la placa (2026-12-04)

Mismo commit (`13ddc337` y los merges de idiomas e íconos), dos firmwares:

- **A**, como siempre (`-O2`): 7 570 192 bytes, 9 % libre.
- **B**, `-Os` en todo menos LVGL, `aos_hal` y libpng, que quedan en `-O2`
  (`-D "P4OS_KEEP_O2=lvgl__lvgl;aos_hal;espressif__libpng"`, el
  `CMakeLists.txt` de arriba). Los códecs de audio, JPEG y H.264 vienen
  compilados de Espressif y no cambian. 6 892 112 bytes: **678 KB menos,
  17 % libre**. Los `format-truncation` se apagaron con un envoltorio del
  compilador sólo para medir.

`tools/os_bench.py` midió cada uno tres veces por el portal (medianas),
con un reinicio para el arranque:

| | A (`-O2`) | B (`-Os`) | B/A |
|---|---:|---:|---:|
| Arranque, "P4OS up" | 6,38 s | 6,53 s | +2 % |
| CPU en reposo (inicio, Zigbee, MQTT, bot) | 5,2 % | 3,7 % | ruido |
| Dibujar la pantalla entera: inicio con foto | 99,2 ms | 98,7 ms | igual |
| Ajustes / Archivos / Reloj | 50,4 / 47,2 / 41,3 ms | 50,5 / 46,6 / 41,1 ms | igual |
| Saludo TLS del portal (HTTPS) | 323 ms | 242 ms | ruido |
| Tarjeta por HTTP, escribir / leer | 301 / 210 KB/s | 377 / 399 KB/s | ruido |
| Panel: cuadros tarde o vacíos | 0 / 0 | 0 / 0 | |

Lo de la red varía el doble o el triple de una corrida a otra (el Wi-Fi de
la casa a esa hora): sólo dice que B no es peor. El dibujo es estable (±2
%) y queda igual porque LVGL sigue en `-O2`. Nada medible empeoró.

Lo que se mira a mano con B puesto: los juegos (sus fps en el registro),
la radio un rato (cortes en `/api/player`), Zigbee contestando, una
instalación de la Tienda, deslizar el inicio y Ajustes.

**Quedó así desde 2026-12-05**, con el OK del usuario tras jugar Piratas y
usar la placa con B un día:

- `CONFIG_COMPILER_OPTIMIZATION_SIZE` en `sdkconfig.defaults`.
- La lista de `-O2` fija en el `CMakeLists.txt` de arriba: LVGL,
  `aos_hal`, libpng, y además esp_hosted y esp_wifi_remote (el enlace con
  el C6, que cuida sus tiempos: 27 KB). Esp_hosted es un INTERFACE sobre
  una docena de librerías propias, así que el `CMakeLists.txt` recorre los
  directorios del componente. `-D "P4OS_KEEP_O2=..."` da otra lista, para
  medir.
- Los 24 `format-truncation` que `-Os` sacó a la luz eran todos nombres de
  archivo (`d_name`, hasta 255) o rutas en buffers del tamaño de su
  pantalla: pasan por `aos_fmt_cut()` (`aos_hal.h`), un `vsnprintf` que
  sigue chequeando el formato y dice que el recorte es a propósito.

El firmware pesa 6,92 MB y la flash queda con **17 % libre** (antes 9 %).

Una vez, con B, el C6 no contestó por SDIO en un arranque ("no slave
credits ... slave stalled?") y el vigilante del enlace reinició la placa a
los 38 s, como debe. No hay otro caso anotado, y la falla es del lado del
C6. Igual, por eso el enlace quedó en `-O2`. Si se repite con el enlace en
`-O2`, no es `-Os`.

## Las opciones, de menos a más riesgo

| # | Qué | Se gana | Qué cuesta |
|---|---|---:|---|
| 1 | Idiomas embebidos comprimidos | ~265 KB | casi nada: descomprimir al arrancar o al cambiar de idioma, a PSRAM, como ya se copian hoy |
| 2 | `-Os` para todo menos LVGL, `aos_hal` y los códecs | ~650 KB | arreglar los avisos de formato; medir en la placa que la interfaz, el audio y Zigbee no se pongan lentos |
| 3 | Los registros de los componentes del IDF hasta "advertencia" | ~50 KB | se pierden los mensajes de información del IDF en el registro; los nuestros quedan |
| 4 | Recortar los símbolos de Inter 28, 32 y 36 | ~150 KB | saber qué glifos usan las apps de la tarjeta en esos tamaños |
| 5 | El Programador a la Tienda | ~265 KB | moverlo con su página del portal; Ajustes tiene que dejar de depender de él |
| 6 | Red, el banco del taller, Macro pad, Monitor, Home Assistant a la Tienda | ~300 KB entre todas | una por una, con su página y sus símbolos |
| 7 | Las fuentes grandes desde la tarjeta | ~500 KB | sin tarjeta no hay tamaños grandes; LVGL las cargaría a PSRAM |

**Recomendado:** primero la 1 y la 2. Juntas dejan cerca de 900 KB más
(alrededor del 16 % libre) sin quitarle nada a nadie. Pasar apps a la
Tienda es una decisión de producto aparte, y el Programador es el que más
rinde.
