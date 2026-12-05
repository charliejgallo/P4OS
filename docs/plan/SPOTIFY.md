# Spotify en P4OS: en pausa (2026-12-05)

Lo que el usuario quería: un cliente de Spotify que viva en la placa, con su
cuenta Premium, que busque y elija música desde la pantalla de P4OS y que
la haga sonar en la placa o en sus parlantes AirPlay (`docs/NETWORK-AUDIO.md`).

**Quedó en pausa por decisión del usuario** ("así no sirve, la verdad"):
la placa no puede reproducir Spotify, sólo manejarlo a distancia.

## Por qué la placa no puede reproducir Spotify

- No hay una vía oficial: el SDK de Spotify para dispositivos (eSDK) es sólo
  para fabricantes con convenio.
- Los clientes no oficiales (librespot, go-librespot, cspot,
  squeezelite-esp32, SpotConnect) siguen pudiendo iniciar sesión y leer el
  catálogo, pero **desde fines de noviembre de 2025 Spotify no les da la
  clave de audio** a la mayoría de las cuentas: bajan el archivo cifrado y
  no lo pueden abrir. Al parecer se salvan sólo las cuentas que usaron
  cierto tipo de dispositivo Spotify Connect viejo en el último año. No hay
  arreglo conocido ([librespot #1649](https://github.com/librespot-org/librespot/issues/1649),
  [#1735](https://github.com/librespot-org/librespot/issues/1735)).
- **La prueba con la cuenta del usuario (2026-12-05)**: librespot 0.8.0 en
  su Mac, elegido desde el Spotify del celular; inició sesión, recibió el
  tema y lo bajó, y Spotify negó la clave:
  `ERROR librespot_core::audio_key] error audio key 0 1`, "Unable to load
  key, continuing without decryption: Service unavailable { audio key
  error }". No sonó nada.
- Además: el login con usuario y contraseña de los clientes no oficiales
  murió en 2024 (quedan Zeroconf y tokens OAuth); cspot es GPL-3 y no tiene
  commits desde julio de 2024; en 2026 hubo cortes de las credenciales
  guardadas (Login5).

## Lo que quedó hecho: Tocadiscos, el control remoto

En la rama `claude/elastic-darwin-27ac9b` (sesión "App de Spotify que vive
en la placa"), **sin mergear a `main`**: `apps/tocadiscos`, con su
`PROPUESTA.md` y su README.

- Login OAuth con PKCE y la app de desarrollador propia del usuario (sólo
  el Client ID, sin secreto): la placa muestra un QR, el celular autoriza y
  Spotify vuelve al portal (`https://p4os.local/`, HTTPS del portal
  prendido). Dura seis meses; la app cuenta los días.
- Buscar, playlists, Me gusta, álbum, artista y la cola; lo que suena con
  tapa, avance, anterior, pausa, siguiente, aleatorio, repetir, volumen y
  guardar en Me gusta; elegir en qué dispositivo Spotify Connect suena (el
  celular, la Mac con Spotify abierto, un parlante con Spotify Connect).
- Página del portal `#tocadiscos` para pegar el Client ID.
- Probada sólo en el simulador contra un Spotify falso (38 pruebas,
  AddressSanitizer limpio); `.so` de 64 KB que carga con el firmware de hoy.
  **Nunca probada en la placa ni con la cuenta real.**
- Límites de la API web en 2026: búsquedas de a 10 por tipo, sólo las
  playlists propias o colaborativas muestran sus temas, los artistas sin
  "populares", dueño Premium para el modo desarrollo.

Para probarla algún día, el usuario tiene que:
1. Crear su app en developer.spotify.com (alcanza con Web API).
2. Registrar exactamente la redirect URI `https://p4os.local/`. Si el panel
   rechaza un `.local`, la sesión tenía pensada la IP fija de la placa.
3. Agregarse en User Management.
4. Prender el HTTPS del portal (Ajustes, Portal web) y reiniciar.
5. Pegar el Client ID en la página `#tocadiscos` del portal.

## Si se retoma

- Como control remoto, Tocadiscos está casi lista: le faltan la prueba en la
  placa, el nombre en `_sistema.lang` (Tocadiscos / Turntable /
  Plattenspieler), sumarla al simulador, íconos HD e idiomas.
- Para que suene en la placa (la "etapa B"), primero repetir la prueba de
  librespot de arriba: sólo si la cuenta vuelve a recibir claves vale la
  pena portar un motor (cspot o derivado) y pasar su audio por el camino de
  la música hacia AirPlay.
