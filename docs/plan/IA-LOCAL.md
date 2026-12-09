# IA en la placa: qué corre bien en P4OS

Estado al 2026-12-08. Lo online ya está: **Charla** (`apps/charla`) habla con
Anthropic, OpenAI, OpenRouter, Groq, Gemini, Mistral, DeepSeek y con un
servidor en la red (Ollama, LM Studio, llama.cpp). Esto es lo que se puede
sumar que corra **en la placa**, con lo que hay: dos núcleos RISC-V a 360 MHz
(chip rev 1.3) con las instrucciones vectoriales del P4, unos 14 MB de PSRAM
para una app con el sistema andando, poca RAM interna (~100 KB libres), la
tarjeta para los modelos (15-20 MB/s), dos micrófonos y el parlante.

Lo que ya corre: Visión (esp-dl: caras, personas, YOLO11n COCO a ~2 cuadros
por segundo, manos, códigos) y el Traductor (Bergamot "tiny", 17 M de
parámetros, 1 a 5 s por oración, la tabla de embeddings leída de la tarjeta).

## PFor (`cyfrit/p-for-llm`), un LLM en el P4

Un modelo de 180,9 M de parámetros (MoE: 29 expertos por capa, uno por
token; pesos ternarios), unos 9 tokens/s en un P4 solo, MIT. Usa 42 MB:
13,9 MB en una partición de flash propia (los embeddings por capa, leídos por
XIP) y ~27 MB en PSRAM (los expertos, 20 MB, y la tabla de salida, 6,3 MB).
El autor mismo dice que contesta "a menudo disparates".

- **Tal cual, no entra:** P4OS deja ~14 MB de PSRAM y su tabla de
  particiones no se cambia por OTA.
- **Adaptado, entraría:** la tabla de salida y la memoria del contexto
  (1,6 MB) en PSRAM; los embeddings por capa leídos de la tarjeta en cada
  token (cientos de bytes); los expertos de la tarjeta con una caché en
  PSRAM (un experto de ~59 KB por capa y por token). Estimado: 4-6 tokens/s.
  El núcleo está en Zig: portarlo a C o compilarlo como objeto aparte.
- **Para qué:** una demo ("un LLM sin internet"), no un asistente. Si se
  hace, entra en Charla como un servicio más ("en la placa"). Varios días de
  trabajo; queda para cuando haya un modelo mejor entrenado.

Lo mismo vale para los LLM chicos conocidos: SmolLM2-135M o Qwen 0.5B pasan
de los 70 MB aun en 4 bits; los de TinyStories (llama2.c, 15M) entran y
vuelan, pero sólo escriben cuentitos en inglés.

## Lo que sí conviene (investigado el 2026-12-08)

M: medido por otros (casi siempre en un P4 rev 3 a 400 MHz: contar un 10-20 %
menos acá). E: estimado. **Ojo con la rev 1.3:** los proyectos con núcleos
vectoriales escritos a mano para el P4 rev 3 (esp32-pie-asr, varios ports)
no corren en la nuestra sin reescribirlos; esp-dl sí (Visión lo usa). Las
librerías de ESP-SR vienen compiladas: probar primero que anden en la 1.3.

| | Qué | Tamaño | Licencia | Castellano | Velocidad | Cómo entra |
|---|---|---|---|---|---|---|
| 1 | **PicoTTS**, texto a voz (`jmattsson/picotts`, componente ESP-IDF en C) | 175 KB de código, 0,75-1,4 MB de recursos por idioma, ~1,1 MB de RAM | Apache-2.0 | **Sí** (es-ES) | tiempo real en un S3 (M) | recursos en la tarjeta, todo en PSRAM |
| 2 | **OCR PP-OCRv6** (esp-dl) | 5,4 MB | MIT | sí (46 idiomas latinos) | detección 2,3 s, cada renglón 0,1-0,5 s (M, P4) | con el Traductor: foto → traducción sin red |
| 3 | **Palabra de activación** WakeNet10 `wn10_es_holaesp` (ESP-SR 2.6) | 16 KB internos + 523 KB PSRAM | Espressif (sólo en sus chips) | **"Hola ESP"** | 4,1 ms por cuadro de 32 ms, 14 % de un núcleo (M, P4) | en el firmware, no como `.so` |
| 4 | **Más modelos de esp-dl** para Visión: reconocer caras (registrar y reconocer), pose, segmentación, 1000 clases de ImageNet, gato y perro | 1-5 MB cada uno | MIT | n/a | ImageNet MobileNetV2 125 ms (M) | como los de Visión |
| 5 | **Quién habla** (speaker verification, esp-dl) | 4,8 MB | MIT | cualquiera | 150 ms por ventana de 3 s (M, P4) | desbloqueo por voz, filtrar al dueño |
| 6 | **Limpieza del audio** (AFE de ESP-SR: ruido, eco, dos micrófonos, VAD) | 49-79 KB **internos** + 1,2 MB PSRAM | Espressif | n/a | ~25 % de un núcleo (M) | justo en RAM interna: probar con un micrófono |
| 7 | **Sonidos** (YAMNet o uno recortado): timbre, alarma, vidrio, bebé | 4 MB, o 50-200 KB recortado | Apache-2.0 | n/a | 0,2-0,5 s por segundo de audio (E) | avisos |
| 8 | **Reconocimiento de voz** Whistle (Cactus) | 14,5 MB | Apache-2.0 | sí | 7-12 s por frase en un S3 (M); 3-6 s en el P4 (E) | ocupa los 14 MB: al límite |

**No conviene:** Whisper tiny/base y Vosk (no entran, no hay ports);
Moonshine (inglés y alemán, no entra con el sistema); Piper y Kokoro (15-80
MB); espeak-ng (anda en ESP32 y habla rioplatense, pero es GPL-3); ESP-TTS
(sólo chino); MultiNet (comandos, sólo inglés y chino); embeddings de texto
(los multilingües pasan de 14 MB: para buscar en castellano, una tabla de
"static embeddings" en la tarjeta, o hunspell para ortografía).

## Un asistente de voz, mezclando lo local y lo online

```
micrófonos → [placa] limpieza de 1 micrófono (o nada) → [placa] "Hola ESP"
  → [placa] fin de la frase (VAD) (+ quién habla, opcional)
  → [red]   voz a texto: whisper.cpp en una computadora de la red, o un servicio
  → [red]   el LLM de Charla, con herramientas (abrir apps, timers, la casa por el bot o HA)
  → [placa] la respuesta en voz con PicoTTS (o una voz online, con PicoTTS de respaldo)
```

Sin red: la palabra, comandos fijos y PicoTTS. Lo primero a medir en la
placa: que ESP-SR corra en la rev 1.3, cuánta RAM interna usa de verdad la
limpieza, y cuánto tarda PicoTTS leyendo de la tarjeta.

## El orden propuesto, y dónde quedó

1. ✅ PicoTTS como servicio del sistema (`aos_hal_say()`, `docs/VOICE.md`),
   2026-12-08: Charla y Visión leen en voz alta. Falta que el Traductor lea.
2. ✅ "Cámara traductora": el modo Texto de Visión (PP-OCRv6) y su botón
   Traducir, que abre el Traductor con el texto. Probado en el simulador.
   En la placa el detector de Espressif (736 × 736) pedía 12,4 MB juntos y
   no entraba: desde 2026-12-08 el pack lleva el mismo modelo
   (PP-OCRv6_tiny_det, Apache-2.0) exportado acá para 640 × 480, la medida
   de la cámara (`apps/vision/tools/export_ocr_det.py`):
   - **Cómo:** el ONNX oficial de PaddlePaddle; la entrada fija; el GELU de
     Paddle (`x·(1+erf(x/√2))`, el 0,5 metido en la convolución siguiente)
     como un nodo Gelu con el 2 en los pesos de esa convolución, como lo
     tiene el de Espressif (esp-dl no tiene Erf, y esp-ppq sólo junta el
     patrón de libro); cuantizado a 8 bits con esp-ppq 1.3.15 (el esp-dl
     3.3.15 del motor) con 256 imágenes de texto dibujadas;
     `PYTHONHASHSEED=0`, si no cada corrida sale en otro orden. El entorno:
     un Python 3.12 y un venv propios en `~/.cache/p4os-ocr-export`
     (`uv`), nada en el sistema.
   - **Calidad, en el motor del simulador con el mismo reconocedor**
     (`apps/vision/tools/ocr_det_compare.py`, 20 hojas de texto conocido
     como las ve la webcam): el de Espressif lee el 90,9 % de los renglones,
     el nuestro el 91,5 %; en el cartel y la foto de ejemplo de Espressif
     leen lo mismo. El modelo, un 30 % más rápido (196 contra 292 ms en el
     simulador).
   - **En la placa no entró a 640 × 480 (7,2 MB) ni a 512 × 384 (4,5 MB):**
     el pack lleva el de 512 × 384 (lee el 90,8 %, lo mismo). El sistema
     no es el problema (al abrir Visión el bloque libre más grande es de
     10,5 MB); lo es el orden de Visión: el cargador de módulos lee
     `engine.so` (2,5 MB) entero a un búfer, arma la imagen al lado y
     suelta el búfer, y el lugar de los modelos (2,9 MB) parte lo que
     queda: con 9,9 MB libres, el bloque más grande era de 2,6 MB. Probado:
     tomar el bloque del modelo antes del motor (anduvo una vez; otra, con
     Vuelos en el medio, no hubo lugar ni para el reconocedor) y reiniciar
     la corrida sin soltar el motor al pasar a Texto. Lo que sigue: que el
     cargador reserve la imagen antes de leer el archivo (el hueco del búfer
     queda atrás, junto a lo libre, para cualquier módulo grande) y que el
     motor no copie el cuadro entero a RGB (0,9 MB). Visión en Texto pide
     unos 13 MB a la vez de los ~15 que hay: está en el límite.
   - **2026-12-09, deshecho:** tomar el bloque primero y armar el modelo
     antes que la cámara dejaba al decodificador JPEG sin sus 600 KB
     (`jpeg.decoder: no mem for 614400 bytes`): en Texto la cámara abría
     pero no mostraba nada. Visión volvió al orden de antes (motor, lugar
     de los modelos, cuadros, cámara, modelo); queda el registro de la
     memoria al armar el modelo. El modo Texto, en espera del cargador.
   - **2026-12-09, anda en la placa con la webcam** (~1,2 s por cuadro;
     el de Espressif a 736 × 736, 2 s). Lo que hizo falta, en orden:
     1. el cargador reserva el lugar de la imagen antes de leer un módulo
        grande (`aos_dynapp.c`): el motor dejó de partir el bloque grande
        (2,6 → 5,1 MB libres en un pedazo al armar el modelo);
     2. el motor lee el cuadro RGB565 en su lugar (los recortes de cada
        renglón) y, con el detector de la misma forma que el cuadro (4:3),
        lo escala directo a la entrada del modelo: sin la copia RGB888
        (0,9 MB) ni el letterbox (0,6 MB); lee igual (91,5 %);
     3. en Texto, Visión decodifica un cuadro antes de armar el modelo (el
        motor JPEG toma ahí sus 600 KB) y reserva el lugar de los modelos
        sólo para Texto (1,9 MB, no los 2,9 de Objetos).
     Pasar a Texto desde otro modo con la app abierta reinicia la corrida
     sin soltar el motor (`vi_run_restart`): probado en la placa, Personas
     → Texto → Objetos → Texto, el modelo se arma las dos veces.
3. A medias: Charla por voz (el micrófono y la voz a texto por la red) está;
   la palabra de activación ("Hola ESP", ESP-SR: hay librerías para el P4
   anterior a la rev 3 y el modelo `wn10_es_holaesp`) falta.
4. Visión con los modelos nuevos de esp-dl.
