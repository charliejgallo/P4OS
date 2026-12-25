# P4OS: lo que falta confirmar en la placa

La placa llegó el 2026-09-28. Hasta ese día todo se escribió y se probó en el
simulador, contra servidores falsos en la Mac. Este archivo junta, en un solo
lugar, lo que **sólo la placa puede confirmar**, para ir tachando a medida que
se prueba.

## `p4os.local` sin la espera por IPv6 (2026-12-24, para la 0.42.1)

- [x] Desde la Mac por Wi-Fi, `curl` por el nombre: antes 5,1 a 5,2 s, de
      los que 5,0 eran la búsqueda del nombre; ahora 0,03 a 0,19 s, y la
      búsqueda 6 a 7 ms. `dns-sd -G v4v6` recibe enseguida "No Such Record"
      para la IPv6. La prueba del registro: `tests/mdns_host/run.sh`.
- [ ] Lo mismo por el cable USB, por Ethernet y desde un iPhone.

## Arranque, mouse Bluetooth, PWM y CAN atrás, Python nativo (2026-12-22)

Instalado `v0.41.0-60-g3fa1c668` con pwm, can, python y karts:

- [x] **Arranque**: "up" a los **4,27 s**, antes 6,75. `app_main` termina a
      los 4,26 (6,68); la búsqueda de apps, 1,33 s (2,13), y con el juego
      nuevo 1,59. Las 125 apps con su ícono, Lua y Python incluidas. La
      caída de abajo dejó su volcado.
- [ ] La consola serie entera, y las últimas líneas de un reinicio.
- [x] **Mouse Bluetooth** (el usuario, un Logitech MX Master: "funciona
      bien"): conectado a los 1,7 s de elegirlo, cifrado en 0,36 y listo en
      1 s más; 4 informes, mapa de 140 B, un paquete cada 11,25 ms con
      latencia 44, batería leída. La computadora del modo teclado siguió
      conectada a la vez. El primer intento no contestó en 15 s; olvidado y
      agregado de nuevo, entró. Pilas: `bt_input` 1 792 B libres de 4 096
      (PSRAM), `nimble_host` 1 588 de 5 120. Queda en el registro un `NVS
      update operation failed for RPA_REC` de NimBLE: es su tabla de
      direcciones que cambian, y este mouse tiene una fija.
- [x] **Vuelve solo después de reiniciar la placa**: con la clave guardada,
      sin emparejar de nuevo, y listo en 1,1 s desde que apareció. Apareció a
      los 98,7 s de prendida (la placa lo esperaba desde los 4,8): dormido,
      parece, hasta que lo movieron.
- [x] **Ir y volver entre la Mac y la placa** con el botón de canal del mouse
      (el usuario: "funcionó de una"): media hora en la Mac, y al volver
      cifrado en 0,1 s y listo en 0,22 desde que conectó, porque la placa ya
      tenía guardada su tabla (la vez anterior, 1,1 s).
- [ ] Ese mouse, que vuelva después de dormirse con la placa prendida; y con
      el iPhone conectado además (son los tres enlaces del C6).
- [ ] Un teclado o mouse USB, igual que antes (el lector es el mismo).
- [x] **Una caída en el arranque, encontrada y corregida** (2026-12-23):
      `assert failed: block_trim_free ... "block must be free"` en
      `eh_rpc_tx` a los 3,35 s, vista el 2026-12-22 al instalar PC 386.
      esp_hosted 3.0.10 crea la tarea `eh_auto_init`, que libera su propia
      ficha al terminar, y `xTaskCreateWithCaps()` anota después el
      identificador en esa ficha: memoria ya libre. Con la consola serie en
      su propio hilo (6701be45) la tarea termina antes de esa escritura.
      Encontrado con `aos_heapwatch_p4.c`: 11 de 16 arranques se cayeron con
      el vigilante puesto (que cambia los tiempos; con el firmware normal fue
      uno de unos cinco). Con el arreglo (`__wrap_eh_host_port_task_create`,
      docs/C6.md), cinco de cinco bien, cuatro de ellos revisados enteros.
- [x] **Un reinicio por falsa alarma del C6** (2026-12-23), con la PC 386
      en `A:\>`: `C6 link: dead (an RPC out for over 20 s)`. El enlace estaba
      bien: la tarea `stats` (prioridad 1, atada al núcleo 0 por usar la FPU)
      tenía la respuesta y no le tocaba turno, porque la app ocupaba el
      núcleo entero. Ahora el control sólo cuenta si la tarea está bloqueada
      de verdad (`link_timer_cb`). Comprobado con la misma PC 386 que la
      hizo caer: más de un minuto con `stats` lista y sin un turno (29 ms de
      CPU, sin moverse), y esa alarma no saltó.
- [x] **La otra alarma, por la misma causa** (2026-12-23, 9:06, en esa misma
      prueba; visto después en el core dump): `hang watchdog: the main loop
      stopped beating` a los 171 s. El pulso lo da la tarea `tick` (`main.c`,
      prioridad 1), que estaba lista y sin turno; `lvgl` seguía sana. Con la
      PC 386 que cede cada 50 ms no debería pasar. Arreglado en
      `hang_check` (docs/BUILDING.md): si `tick` sólo espera su turno y la
      pantalla responde, avisa en el registro y sigue; bloqueada, girando
      sobre sí misma o con `lvgl` también muda, reinicia como antes. Los
      casos, probados en la Mac. En la placa (`v0.41.0-86`), con la PC 386
      vieja al 100 % en `A:\>`: a los 981 s, `the main loop has had no turn
      for 30 s`, sin reiniciar, y a los 5 s `the main loop is back`. No pasa
      siempre: la app suelta a lo sumo 1 ms por segundo, y en otras dos
      corridas de 3 y 6 minutos a `tick` siempre le tocó algo.
- [x] **DOS y Linux ceden el núcleo 0 cada 50 ms** (2026-12-24, eran 1 ms por
      segundo). Linux en la placa con `while :;do :;done`, 40 consultas a
      cada uno: mDNS contesta en 228 ms de mediana (máximo 371) donde
      tardaba 2775 (y más de 5 s en más de una de cada diez); el portal,
      igual (60 ms). Cuesta un 2,5 %: 8,65 M instr/s donde daba 8,89. DOS con
      Windows 3.1 anda como siempre: apunta al 85 % del núcleo, así que casi
      siempre dejaba lugar.
- [x] **Linux sin teclado con un disco de la 0.41** (2026-12-24; el error
      estaba en la 0.42.0): el kernel nuevo tiene la consola virtio lista
      aunque el shell del disco esté en `ttyS0`, y las teclas iban ahí. Ahora
      van a `hvc0` recién cuando Linux escribió algo en ella (`con.used`, en
      lo que era relleno: los estados guardados sirven). Probado con el disco
      de la tarjeta y con el del paquete en la Mac, y en la placa retomando un
      estado guardado con la 0.42.0.
- [x] **Archivos abre `.ics` con Agenda** (2026-12-24), en la placa; el
      `.vcf`, en el simulador.
- [ ] **El parche negro de los avisos** (2026-12-24): el aviso nacía en (0,0)
      y LVGL repintaba esa esquina (608x70) al aparecer. Ahora nace oculto y se
      muestra ya ubicado: en el simulador (`areas 1` en el guión lista lo que
      se repinta) la esquina no aparece más. Falta verlo en la placa: con
      la PC 386 o DOS abiertos, mantener BOOT (la captura avisa).
- [ ] **Tocar un aviso de la app que ya está adelante** (2026-12-24): recibe
      su argumento (`hide()` y `show()` de nuevo). Probado en el simulador con
      Agenda y Ajustes; falta con un aviso real en la placa.
- [x] **Windows 95 instalado en la placa** (2026-12-25, `pc386-850ffabb`,
      firmware `cd362f784a87bf82`): el usuario siguió la guía con su CD (OSR
      2.5) y la placa en un powerbank de 10.000 mAh. 18 min hasta la copia
      con las respuestas, 72 de copia, 14 y medio de primer arranque, 1 h 50
      en total; escritorio con sonido y apagado limpio. Falta probar un corte
      durante el primer arranque.
- [x] **Cerrar Linux sin que se reinicie la placa** (2026-12-25): guardar
      7 MB tardó 3 s y la app liberaba la memoria que se estaba escribiendo
      (volcado `cd362f784a87bf82-59620`, 2026-12-24). Ahora espera hasta 25 s.
      En la placa, cinco cierres seguidos sin reinicio, con Linux ocupado:
      2,5 a 3,3 s, y uno de 7,2 s que antes la reiniciaba; dos de ellos
      tocando inicio cuando ya estaba guardando.
- [ ] **El primer toque en la consola de Linux se pierde** (2026-12-25, visto
      con toques del portal): después de elegir el sistema en la lista, el
      toque siguiente no llega, ni sosteniéndolo 1,5 s; el segundo sí. En el
      simulador no pasa. Falta saber si pasa con un dedo.
- [ ] **Ctrl, Alt y Shift encendidos** en el teclado de Linux, SSH y VNC
      (2026-12-25): visto en el simulador; falta en la placa.
- [ ] **PC 386** (rama `claude/app-pc386-84bd81`, en `main` desde el 2026-12-23;
      medida el 2026-12-23, las velocidades con `f5c2103b`): todas las comprobaciones del emulador bien;
      6,18 / 8,90 / 6,94 / 3,46 / 6,13 / 1,61 / 2,03 / 0,51 M instr/s (sort,
      crc, calls, blit, walk, syscalls, seg16, switches); FreeDOS llega a
      `A:\>` en menos de 7 s, EDIT, cuatro modos gráficos y la Sound Blaster
      detectada. Los restos de color del borde derecho ya no están; acostada
      se ve bien en texto. Cediendo el núcleo cada 50 ms, 3,40 M instr/s donde
      daba 3,50. A veces, al salir de los modos gráficos de `video.img`, unos
      renglones de `A:\>` quedan llenos de un carácter repetido (pasaba
      también antes de ese cambio). Falta: el sonido de oído.
- [x] **Windows 95 en la PC 386** (2026-12-23, `ec5c7bd9`; 486,
      8 MB, 640x480 de 16 colores, disco de 300 MB en la tarjeta): arranca,
      se usa y se apaga solo. Dos arranques, con fotos cada 8 s y casi sin
      fotos: pasa a gráficos a los 56 y 41 s, escritorio completo a los 76 y
      68 s, y queda tranquilo a los 111 y 101 s (180 y 172 M de
      instrucciones, 13,4 MB leídos, 15 a 17 s de tarjeta). Da de 1 a 3,3 M
      instr/s, 1,7 de promedio (la estimación era de 45 a 75 s con 2 a 3).
      Quieto: 17 a 20 % del núcleo (1 % en el simulador). El mouse con el
      dedo, el menú Inicio, Ejecutar, el Bloc de notas y el teclado en
      pantalla andan; se apaga en unos 7 s y la app devuelve su memoria.
      Falta: sonido, CD y programas más pesados.
- [x] **El mouse Bluetooth en la PC 386** (visto por el usuario con Windows
      95, 2026-12-23): se movía la flecha de P4OS, dejando cuadros negros, y
      no el puntero de Windows. La app pide el mouse en su `create()` y
      `aos_ui_hwmouse_handler` lo descartaba (todavía no era la app de
      adelante; con el teclado, igual); y la flecha se dibujaba aunque una
      app se quedara con todo el mouse. Arreglado en `aos_hwmouse.c`,
      `aos_hwkbd.c` y `aos_ui.c`; en el simulador (orden nueva `mouse` de los
      guiones) Windows 95 recibe el movimiento, el clic y el botón derecho.
      En la placa (`v0.41.0-88`) el usuario confirma que anda con Windows 95.
- [ ] **El mouse real en DOS, Amiga y ScummVM**: ya lo recibían, pero con
      la flecha de P4OS encima; con `v0.41.0-88` no debería verse. En Atari
      ST el usuario confirma que anda (2026-12-23).
- [x] **Atari ST: restos de cuadros anteriores** (visto por el usuario,
      2026-12-23): pedazos de punteros y de menús viejos en el escritorio.
      La pantalla dibuja en dos imágenes por turno y `ats_view.c` llevaba una
      sola lista de lo dibujado; ahora una por imagen. En la Mac, 20.000
      cuadros: con restos 19.930 antes y 0 después. El Amiga usa las dos
      imágenes pero redibuja todo. En la placa el usuario confirma que se ve
      bien. Y estaba en castellano con el sistema en inglés porque al
      instalarla no se copió `lang/<idioma>/demo.atarist.lang` a la tarjeta:
      copiados en y de (fr, it y pt no están escritos).
- [ ] **Ramas** (rama `claude/app-github-b8be50`, `331cd51f`, en `main`;
      2026-12-23): lee P4OS y AmoledOS de GitHub de verdad, sin token:
      README con imágenes, archivos, commits, un diff, Actions, releases (7 s;
      antes 38 y un error) y acostada en dos columnas. El centrado se cierra,
      ningún `jpeg.decoder: no mem` (antes 71) y 13,4 MB de PSRAM libres con
      el README de P4OS (antes 2,9). Falta: con token (lo carga el usuario),
      bajar un archivo de una release.
- [ ] **Agenda** (rama `claude/app-agenda-b2ae96`, `e3149749`, en `main`;
      2026-12-23): importa un `.ics`; avisa puntual y con sonido con la app
      cerrada, y también después de reiniciar sin abrirla, con la placa
      bloqueada, y el que vence durante un reinicio. Saliendo al instante de guardar,
      queda en segundo plano y para arrancar con la placa; con la PC 386 al
      100 % avisa a horario. Falta: una suscripción grande y una por HTTPS, la semana y
      el mes con muchos eventos.
- [ ] **PWM**: un patrón parejo mientras se abre otra app; un servo en el
      PCA9685 con la app atrás; «Prender con la placa» después de
      reiniciar. Abre bien; no se prendió ninguna salida sin saber qué tiene
      conectado.
- [ ] **CAN**: grabar, reiniciar la placa y ver que siga en otro archivo.
      Abre bien; no se conectó.
- [x] **Python nativo**: la primera vez **reinició la placa** (`pc
      0x20000000`): una función nativa con `try` no guardaba sus registros,
      y la primera excepción saltaba a la nada. Arreglado (`0a904f5b`). Once
      casos dan lo mismo que el bytecode (recursión, bucles, punto flotante,
      excepciones anidadas, `with`, generadores). `native` va de 1,3 a 2,4
      veces más rápido (`fib(22)` 115 ms contra 199); `viper`, 34 veces en un
      bucle de enteros (13,7 ms contra 464). Un `while True` nativo o viper
      de 8 s se corta con Parar y la placa sigue.
- [ ] **Mila Kart** (rama `claude/app-karts-b14aca`, `f85e047a`, en
      `main` desde el 2026-12-24; medida el 2026-12-23): en el banco (Bahía), 44,2 ms a 640x360
      (antes 63,4), 27,4 a 426x240, 61,3 y 40,2 en pantalla dividida, con la
      misma imagen (0 píxeles de diferencia contra sus propios modos). En una
      carrera sola, 16,9-21,9 cuadros por segundo, media 20 (antes 14,6). La
      pista se arma en 2,4-2,6 s (antes 13-18). El usuario la jugó en Bahía
      (2026-12-24) y le gustó mucho: 110 s de carrera a 640x360, 20,1 cuadros
      por segundo de media, de 13,9 a 26,3, y por debajo de 18 en 6 de 22
      lecturas; el peor cuadro, 113,7 ms; 10 MB de PSRAM libres y ningún
      error. Faltan las otras tres pistas.

## Optimización del firmware (2026-12-21)

- [x] **El reposo no dibuja lo tapado** (`ac7a55f0`): `swdraw` y `lvgl`
      juntos usaban 38,4 % de un núcleo con la placa quieta; ahora 1,2 %.
      Redibujar entera la pantalla de reposo: 206 ms antes, 98 después.
- [x] **Las fuentes comprimidas** (`743ca489`, `e8f4c994`): el firmware pesa
      833 KB menos y arranca bien; 12 fuentes abiertas al arrancar, la peor
      en 14 ms; las pilas de `swdraw` con 2 788 bytes libres.
- [x] **Los avisos perdidos del C6** (`a7d49b06`): con el contador
      corregido, 1 en 36 minutos (Wi-Fi, Zigbee y MQTT
      andando); el de antes marcaba uno cada 11 s, casi todos falsos. La
      espera queda en tandas de 100 ms.
- [x] **PSRAM, segunda tanda**: 12 565 KB libres en reposo contra 10 330, el
      bloque mayor 12 032 contra 9 728; los íconos HD 1 570 KB (2 091), el
      idioma 163 (932); el arranque y el dibujo, igual que antes.
- [x] **Rover** (el usuario, 2026-12-21): abre con 17,1 MB libres, 8,6 MB
      libres manejando y 1,9 en el peor momento, al armar el planeta (576 KB
      el 2026-12-05, con otra versión del juego); 33-36 fps; al cerrar volvió
      toda. Usa ~900 KB de fuentes. **Zigbee** abrir y cerrar: volvió toda.
- [x] **El bloque mayor después de un juego**: quedaba en 8,7 MB (12,0 antes
      de Rover); con las fuentes cerradas también al volver, 10,2. El resto
      es, parece, el código del juego, que se suelta 2 s después de cerrarlo,
      con el inicio ya armado. Al abrir la próxima app grande todo eso se va.
- [x] **La pila de `swdraw` después de un juego** (`7983836c`): quedaban
      1 116 bytes, por la línea del registro que escribía al abrir una
      fuente; la escribe el hilo que la descomprime y quedan 2 520, como
      antes de comprimir las fuentes.
- [ ] Fotos y el Programador del portal, abrir y cerrar.
- [ ] A ojo: entrar y salir del reposo y del bloqueo; el texto de Ajustes,
      Archivos y las apps de la tarjeta, sin letras faltantes ni tirones.
- [x] **El Programador grabando un ESP32 con su auxiliar comprimido** (el
      usuario, 2026-12-21): un ESP32 v3.1 por un CP2102 en el USB, detectado
      y grabado con el auxiliar, 3 archivos (233 KB) en 24,2 s a 115200, el
      MD5 bien en los tres. Los otros 14 auxiliares, comparados en la Mac
      con los de la librería: iguales.
- [ ] Casi 1 s del arranque se va entre "boot stage: usb" y "P4OS up", sin
      explicar todavía.

## ESP-IDF fijado (2026-12-16)

- [x] **IDF v5.5.7**: el firmware cae en la placa y vuelve solo al
      anterior (la vuelta atrás de la OTA funcionó). Volcado: la tarea
      `zigbee` en `crypto_secure_msg` → `zmsg_write_bytes` (lectura en 0xe),
      dentro de esp-zigbee-lib 2.1.x, un binario hecho sobre v5.5.6; la 5.5.7
      trae mbedtls 3.6.8.
- [x] **IDF en `a45de8cc`** (release/v5.5, v5.5.6-436, el de las releases
      0.40-0.41) con el parche del bus SPI, por OTA: arranca y se confirma,
      Zigbee forma su red con sus 5 equipos y miles de tramas con el C6,
      la tarjeta y el Wi-Fi bien, Linux retoma donde estaba y DOS llega a
      Windows 3.11. El USB host con los arreglos de v5.5.7 pasados a
      `components/usb` (no hubo un equipo USB enchufado para probarlo).
- [x] **IDF v5.5.7 con `components/mbedtls` de a45de8cc** (mbedtls 3.6.7,
      el resto 5.5.7): arranca y se confirma, Zigbee forma su red con sus 5
      equipos (6283 tramas al C6, 8851 del C6 en minuto y medio), sin
      volcados. La caída de la 5.5.7 sola era mbedtls 3.6.8 con
      esp-zigbee-lib 2.1.x. Queda así fijado (`tools/idf-patches`).
- [x] **DOS, la PSRAM al cerrar** (2026-12-19, con el arreglo de la lista
      de discos): abrir y cerrar DOS dos veces deja la PSRAM igual entre
      una y otra; el registro de la app dice `-3248 against the opening` y
      la interfaz "its PSRAM is back". La primera vez quedan ~104 KB
      guardados a propósito (el anillo del parlante, 88 KB, y el ayudante
      del segundo núcleo, 16 KB). Falta repetirlo después de correr
      Windows, y medir el arranque de Windows con la lectura de 32 KB.
- [ ] **Atari ST** (2026-12-19, instalada con EmuTOS y `atarist/demo.st`):
      que arranque hasta GEM en la placa y los cuadros por segundo "Sin
      disco" (la línea `[atarist] ... frames/s` cada 5 s). Con `demo.st`
      en el escritorio de GEM (2026-12-23): 50 cuadros por segundo, 4,4 a
      5,8 ms cada uno, 22 a 29 % del núcleo. Falta "Sin disco" y juegos.
- [x] **cJSON del registro** (`espressif/cjson` 1.7.19, 2026-12-19): el
      mismo código que el `json` de IDF; el firmware mide lo mismo
      (0x6d5fa0). En la placa: el portal responde y acepta JSON, el
      cargador registra los 110 módulos. Los tests backup_host,
      store_fw_host y netout_host (dlna) pasan, y el simulador compila con
      él. Al agregarlo, el gestor de componentes subió solo usb_host_cdc_acm,
      esp_lcd_hx8394 y esp_lcd_touch_gt911: se dejaron como estaban en
      `dependencies.lock`.
- [x] **Tres cambios chicos para IDF 6, hechos en la 5.5** (2026-12-19,
      docs/IDF6.md): la libc escrita (newlib), `-std=gnu17` en las apps y
      los usos de `MALLOC_CAP_EXEC` protegidos. El `sdkconfig` y el tamaño
      del firmware quedan iguales; c64, linux y amiga salen idénticas byte
      por byte. En la placa: arranca y se confirma, 149 KB de RAM interna
      libre, "exec" en 0 como siempre, y el cargador registra los 110
      módulos (123 apps) al arrancar.
- [x] **El rodeo que dio Espressif en #957** (2026-12-17: un cambio de ABI
      en el GCM de mbedtls; apagar `MBEDTLS_GCM_C`, que usamos, o
      `MBEDTLS_HARDWARE_AES`): la 5.5.7 con su mbedtls 3.6.8 y el AES por
      software arranca y Zigbee forma su red con sus 5 equipos. Pero la
      misma descarga HTTPS de 7 MB desde GitHub fue a 0,25-0,27 MB/s (4
      veces) contra 0,33-0,40 con AES por hardware (2 veces). Queda el
      mbedtls 3.6.7; se lo contamos en el issue.
- [x] **USB host en la 5.5.7** (2026-12-16, un ESP32 con CP2102 en el
      puerto 2.0 y un pendrive Kingston en el 1.1): con los arreglos de
      v5.5.7 pasados a `components/usb`, el CP2102 leía 1,26 MB de un patrón
      repetido en 3 s (basura, con el DMA en RAM interna); con la copia de
      antes, limpio. La copia queda como estaba. **El DMA del USB en
      PSRAM**, con la copia de antes: el CP2102 no lee nada hasta el
      reinicio del ESP32 y después su registro (2964 bytes, sin caracteres
      raros), el pendrive lee 960-970 KB/s (el tope de Full Speed), y la RAM
      interna libre pasa de ~135 KB a ~147 KB. Queda prendido.

## Después de la 0.40.1 (2026-12-12)

- [x] **Linux** (`apps/linux`, rama `claude/app-linux-16a7eb`, 551bffdd):
      el pack (7,2 MB) se descomprime en la tarjeta en 14 s la primera
      vez. Con la RAM en un bloque de 8 MB no arrancaba (el más grande
      libre, 6656 KB); con la RAM en pedazos de 1 MB arranca: Linux 6.12
      en modo usuario a los 4,3 s y **el prompt a los 20,2 s**, con DHCP.
      Quieto, 1 % de CPU; con `sl` corriendo, 5 M instrucciones por
      segundo al 63-69 % (**7,5-7,9 M ocupado**, 45-48 ciclos por
      instrucción).
      0246a01b (un arranque de 91 M instrucciones en vez de 118 M; el pack
      nuevo pone el kernel nuevo y deja el disco): **el prompt a los 18,9
      s** (modo usuario a los 4,6 s; ext4 se recuperó solo de la vez que
      la placa se reinició con Linux abierto), 7,4-7,7 M por segundo
      arrancando. Salir con la flecha guarda la máquina y **volver la
      retoma en 1,6 s**, con la pantalla como estaba.
      e955d6e7 (las atómicas por la TLB, una TLB más grande): los fallos de
      TLB arrancando bajan de 205-223 mil a 32-42 mil cada 5 s, pero el
      prompt casi igual: **18,5 s**. 91 M instrucciones a ~7,5 M/s son 12 s;
      el resto parecen esperas del arranque del guest (DHCP, init).
      7f0d289d/e2b9de04 (el arranque de 91 M a 35 M instrucciones, sin
      esperas; el disco nuevo, el viejo apartado como `rootfs.ext4.old`):
      **el prompt a los 6,9 s** (modo usuario a los 3,2 s).
      25dc8f11 (un disco nuevo en el pack se ofrece en lugar del del
      usuario): con el disco viejo puesto, la lista dice "El paquete trae un
      disco nuevo…" con "Usar el nuevo" y "Seguir con el mío"; "Usar el
      nuevo" lo pone y guarda el del usuario como `rootfs.ext4.old`. El
      prompt a los 7,3 s y `ping -c 2 10.0.2.2` responde (3,5-7,3 ms, 0 %
      de pérdida), con DHCP en segundo plano. El aviso salió en castellano
      porque en la tarjeta había un `lang/en/demo.linux.lang` viejo: la rama
      tiene sus traducciones.

## Después de la 0.39.1 (2026-12-09)

- [x] **Arduboy** (`apps/arduboy`, mergeada a `main`): en la placa, CastleBoy
      a velocidad real (60 pasos por segundo, la CPU emulada en el 79 % del
      tiempo real de un núcleo, 55-60 cuadros mostrados), con los cinco
      juegos de prueba en `/arduboy/`. Falta que el usuario juegue: los
      botones en pantalla, el menú de imagen y consola, el joystick, el
      sonido y que retome donde quedó.
      **Jugado por el usuario:** en plena acción no llega a tiempo real (el
      núcleo AVR al 100 % de un núcleo): Ardu-Racer 35-38 pasos por
      segundo (~60 %), Hollow Seeker 36-42, CastleBoy 49-53; en menús, 60.
      Pedida la optimización a la sesión de Arduboy. **Con el intérprete
      rápido** (rama `claude/arduboy-rapido`, instalado a mano para medir):
      Ardu-Racer en la misma pantalla, sin dormir, a 60 pasos por segundo
      (antes 35-38), la CPU al 94-99 %: llega justo.
- [x] **ZX Spectrum** (`apps/spectrum`, mergeada a `main`): en la placa,
      GLAZX en el 128K a 50 cuadros por segundo con la CPU emulada al 55 %
      de un núcleo; GLAZX y Znake en `/spectrum/`. Falta que el usuario
      juegue: el teclado en pantalla y uno USB, el joystick, el sonido (el
      AY), la carga de cinta a velocidad real, el +3.
- [x] **Amiga** (`apps/amiga`, mergeada a `main`, en la 0.40.0; resuelto
      lo de abajo): con AROS cualquier
      disco da "Falta memoria" (el picture pide 7,3 MB y la ROM se lee dos
      veces; en manos de la sesión de Amiga). Con el Kickstart 1.3 del
      usuario (no va en git) arranca: `Stress test` (el peor caso) a 50
      cuadros, **17,1-18,2 ms por cuadro (peor 33), CPU 86-91 %**; la
      imagen en el otro núcleo, 9,2 ms. En la Mac se estimaban 6-11 ms:
      va justo, hace falta optimizarla.
      **El arreglo de memoria** (rama `claude/amiga-mem-7b1088`, instalada
      a mano): el picture baja a 3,1 MB y las ROM se leen directo a su
      lugar. Con el 1.3 quedan 5,9 MB de PSRAM libres; con AROS (ROM de
      1 MB) arranca su disco hasta el shell, 5,1 MB libres, 9-14 ms por
      cuadro. Stress test igual que antes: 17,4-17,6 ms, CPU 87 %.
      **La rápida** (rama `claude/amiga-speed-7b1088`: sin GOT, el código
      caliente junto, la imagen dibujada en su lugar): Stress test
      16,3-16,7 ms (CPU 81-84 %), la imagen 7,7 ms (antes 9); dibujando la
      mitad de los cuadros, 15,4 ms. Juegos del usuario (discos de
      paquetes WHDLoad de 880 KB pasados a .adf, fuera de git), todos con
      1.3: Altered Beast 9-10 ms, Speedball 2 7,5-9,5, Magic Pockets
      7-8, F29 Retaliator 8,2-8,5, Wings of Fury y RoboCop 3 ~5 (este pide
      la palabra del manual: es el disco original); al límite James Pond
      (la intro, 18,7-20 ms, CPU 93-99 %) y Pinball Magic (18-21 ms, baja
      a 47 cuadros). Rainbow Islands: Guru Meditation 0000000B (línea F)
      en 00C01570; Xenon 2 en negro a los 45 s. Los dos son de las
      imágenes, no del emulador: los Disk.N de WHDLoad son datos ya
      decodificados, sin las pistas protegidas (Copylock en Rainbow
      Islands) ni las propias de Xenon 2; ahora la app avisa.
      Con el despacho empaquetado (f75b11d3) **la placa se reinició**: el
      hang watchdog, a los 42 s de James Pond al 100 % de CPU, al salir.
      Con 0874acb5 (el worker cede 1 ms cada 40) no cuelga, pero James
      Pond baja a 46-48 cuadros (20,4-21,4 ms, imagen 14 ms) y Pinball
      Magic a 49 (19,9 ms, se muestran 38-44). En la placa el 68000 se
      lleva el 60 % del cuadro en los dos.
      9b3ee600 (cede 1 ms cada 100, sprites más rápidos): sin cuelgues;
      Pinball Magic 47,7-49,8 cuadros, James Pond 48-49 con la imagen en
      13,2 ms + 7 ms de flip (pierde ~3 por segundo), Stress test 50 (16,8-
      17,4 ms). El flip lleva 7-8 ms en los tres.
      825316fb (el escalado y el flip en un hilo del núcleo 0): no se
      pierden imágenes; James Pond 46-47 cuadros, Pinball Magic 49-50. Con
      "la mitad" James Pond llega a 50 (19,4 ms): los núcleos se frenan
      ~10 % entre sí. 00c4c93d, "Automático" por defecto (la mitad sólo
      cuando no llega): James Pond 49-50 cuadros con 25 mostrados, Pinball
      Magic 49-50 con 19-24, Stress test 50 con todos.
      7e859f66 (el automático espera 3 s y dos segundos lentos seguidos):
      Pinball Magic 49,3-50,5 cuadros, mostrados 36-48 según el momento;
      James Pond 49-50 con 25; Stress test 50 con todos. Sin cuelgues.
- [x] **TI-99/4A** (`apps/ti99`, mergeada a `main`): con las ROM del
      usuario en `/ti99/bios/` (no van en git), el cartucho de prueba
      `p4os` acostado a 60 cuadros, CPU 46-49 % (7,6-8,1 ms por cuadro),
      mostrado a unos 44 por segundo (factor 2, 732x564). Joystick y
      botones en pantalla bien. Una captura salió con el menú encimado
      y desordenado: el usuario lo estaba abriendo en ese momento (una
      captura a mitad de la animación, no una falla).
- [x] **DOS** (`apps/dos`, mergeada a `main`): FreeDOS arranca hasta
      `C:\>` acostada. La primera versión no llegaba: 286 a 12 MHz con la
      CPU al 100 %, 1,27 M instrucciones por segundo, 40 cuadros de 70.
      **La rápida** (rama `claude/dos-speed-5a5b38`, instalada a mano):
      el prompt a 70 cuadros con la CPU al 3 % (duerme esperando una
      tecla); Sudoku86 en VGA (modo 13h) a 70 cuadros, CPU 5-6 %.
      **El techo** (2026-12-10): un bucle sin esperas (ADD, MOV a memoria,
      MUL, SHL, LOOP; un .COM de 22 bytes desde AUTOEXEC.BAT), 286 "lo más
      rápido que dé": **1,19 M instrucciones por segundo con el núcleo al
      85 %**, el reloj se asienta en 8,7-9 MHz. Unos 300 ciclos de la placa
      por instrucción; en la Mac el mismo bucle da 123 M. Lo optimizado
      fue la espera, no el intérprete.
      **El intérprete en una función** (rama `claude/dos-cpu-5a5b38`,
      69ed254c): el mismo bucle a **2,47 M instrucciones por segundo**
      (×2,08), núcleo al 86 %, el reloj en 19,3-20 MHz. Perfil: 73-75
      ciclos por instrucción; decodificar 33-39 %, ejecutar 27-29 %,
      flags 12-13 %, el bucle 19-25 %, memoria 1 %.
      779a89f6 (despacho encadenado): **3,08 M por segundo**, el reloj en
      24,5 MHz; 99-100 ciclos de la placa por instrucción (277 ns), el
      bucle de la CPU el 98 % del cuadro. Perfil: ejecutar 49-50 %,
      decodificar 31-32 %, el bucle 11 %, memoria 4 %, flags 4 %.
      26fa76e6 (el despacho encadenado que GCC ya no junta, MUL y
      corrimientos perezosos): **3,98 M por segundo**, el reloj en 32 MHz;
      77 ciclos por instrucción (213 ns). Por opcode, con el perfil (~20
      ciclos de marca incluidos): ADD r,[m] 109, MOV [m],r 106-115, MUL
      93-101, SHL 64-71, INC 54, LOOP 47, ADD r,r 42-45.
      7a537250 (un solo chequeo entre instrucciones, la palabra en memoria
      con una comparación): **4,30 M por segundo**, el reloj en 33-34
      MHz; 71 ciclos por instrucción (197 ns).
      d00a7882 (los caminos raros junto a su caso, sin saltos en el
      común): **4,94 M por segundo**, el reloj en 38-40 MHz; 62 ciclos
      por instrucción (172 ns). ×4,15 desde el principio.
      5a19c670 (cada forma de ModR/M por su lado): **4,75 M, un 4 % menos**
      (64 ciclos por instrucción), aunque en la Mac mejoraba.
      eb5374b8 (el comienzo de la instrucción otra vez en un registro, el
      estado de la PC en RAM interna): 4,90-4,95 M, vuelve a lo de
      d00a7882. Con el estado en PSRAM (`iram=0`) da lo mismo (4,95 M): la
      caché alcanza para esos 8 KB.
      1bd89544 (el estado otra vez en PSRAM, la versión de la rama): **5,0
      M por segundo**, 61 ciclos por instrucción, el reloj en 39-40 MHz.
      **El modo protegido del 286** (rama `claude/dos-pm-5a5b38`, para
      Windows 3.1 en modo estándar), 2026-12-11: el modo real no pierde
      nada (4,92-4,94 M con el mismo bucle) y `PMTEST.COM` con 1 MB de
      memoria extendida da sus **40 pruebas bien** en la placa (A20, INT 15h,
      excepciones con su código, anillos, compuertas, cambio de tarea, la
      vuelta por el 8042, la triple falta, LOADALL).
      **Windows 3.11 en la placa** (2026-12-11, 836f59b3, los discos del
      usuario, fuera de git): `C:\WINDOWS` instalado en la Mac por la sesión
      de DOS, HIMEM.SYS en FDCONFIG.SYS, el 286 "lo más rápido" con 4 MB
      extendidos: `WIN /S` desde AUTOEXEC y **el Administrador de programas
      a los ~20 s de abrir la app** (con el arranque de FreeDOS). En
      Windows, quieto: 1,7-1,8 M instrucciones por segundo, el reloj en
      6,8-7,2 MHz, la CPU al 86 % (no duerme: Windows sondea).
      83248006 (Windows quieto duerme por INT 2Fh 1689h; las cargas de
      segmento más rápidas): Windows quieto **2-3 % de CPU** (antes 86 %);
      moviendo el mouse 18-19 %, 16 imágenes por segundo. El modo real,
      4,78-4,86 M (un 2 % menos que 4,93).
      **Un reinicio al cerrar DOS** (0.40.0, 2026-12-11): abierta desde la
      tercera página del inicio, cerrada, abierta y cerrada a los 15 s;
      panic en `lv_obj_get_scroll_x` desde `aos_home_back` (el inicio,
      soltado para la app grande, todavía sin armar: `s_pages` NULL). Del
      firmware, no de DOS. Arreglado en `fe5aacaa`; por OTA
      (`v0.40.1-5-gfe5aacaa`), tres vueltas de abrir y cerrar DOS desde la
      tercera página sin un reinicio.
- [x] **Commodore 64 / 128** (`apps/c64`, la rama del C128 mergeada a
      `main`): en la placa con las MEGA65 Open ROMs (libres, LGPL) en
      `c64/bios/`, la demo a 50 cuadros por segundo, 15,5-16,8 ms por cuadro
      de 20, la CPU emulada al 78-84 %. En vertical, el teclado en pantalla
      tapa la cruz y el FIRE (pedido a la sesión del C64; **arreglado** en
      `claude/c64-kbd-layout-713f78`: mostrar y ocultar el teclado en la
      placa deja la pantalla limpia). Los 28 juegos del backup del usuario
      en `/c64/`; Arkanoid carga con las Open ROMs, su intro a 50 cuadros
      por segundo y hasta 18,5 ms por cuadro (93 %); jugando, 16,2-18,4 ms
      (81-92 %). **Con la versión rápida** (rama `claude/c64-speed-713f78`,
      instalada a mano): Arkanoid jugándose a 50 cuadros por segundo con
      7,6-8,2 ms por cuadro (38-41 %), el sonido en el otro núcleo
      (espera 0,03-0,10 ms). El C128 no se midió: faltan sus ROM. **Los
      bordes** acostada (`7a62663b`, la imagen pedida al tamaño que da el
      PPA y el margen pintado en cada cuadro): en ocho capturas, las cuatro
      bandas alrededor de la imagen sin un píxel cambiado, sólo negro y el
      fondo. **El joystick oculto** anda (lo probó el usuario). Falta: los
      programas del usuario con las ROM originales, el C128 (sus ROM), la
      1541 exacta, el SID.

## Después de la 0.38.0 (2026-12-08)

- [ ] **Charla** (`apps/charla`) con un servicio de verdad, la clave del
      usuario cargada por él (en la placa o en la página `#charla`): una
      respuesta larga que llegue de a poco, cortarla a la mitad, una clave
      mala (tiene que decir 401 y "Revisá la clave"), "Ver los modelos", la
      pantalla acostada. Probada sólo contra `tools/fake_llm.py` en el
      simulador. Necesita el firmware de este día (`aos_hal_http_request_stream`).
- [x] **La voz** (`aos_hal_say`, PicoTTS, 2026-12-08, con OK del usuario):
      las voces es-ES y en-US en `/tts`; por `/api/say` habló en castellano
      (la voz arriba en 148 ms, 841 KB de la tarjeta) y en inglés (240 ms,
      1,4 MB), y el corte a la mitad fue inmediato. Hablando usa 2,0 MB de
      PSRAM; a los 30 s de silencio los devuelve. Falta que el usuario diga
      cómo suena.
- [ ] **Charla por voz** (el micrófono y un servicio de voz a texto con la
      clave del usuario: OpenAI o Groq), y que lea la respuesta.
- [x] **Visión, modo Texto** (2026-12-09, con la webcam): el modelo se
      arma y lee los renglones de lo que se le muestra, ~1,2 s por cuadro
      (el detector exportado acá a 512 × 384, `docs/plan/IA-LOCAL.md`).
      También pasando a Texto desde otro modo con la app abierta. Falta:
      Leer, Traducir y Copiar en la placa, y el reconocedor de 16 bits. El
      pack va en la 0.39.0.
- [ ] **AirPlay cifrado** (`et=1`) con un receptor que lo pida (un AirPort
      Express o uno de esa época), si el usuario tiene uno.
- [ ] **El primer arranque después de actualizar desde GitHub** con un
      firmware que ya tenga la espera en tramos del SDIO del C6: que no se
      reinicie a los 38 s (arriba, en la 0.37.0).

## Después de la 0.37.0 (2026-12-01)

- [x] USB con hubs (2026-12-06/07): un hub en 25/27 reinició la placa
      (assert de `ext_hub.c` al soltarlo dos veces, corregido, `e0648ac5`);
      después se enchufó y desenchufó varias veces sin cuelgues. Un teclado
      detrás del hub en 25/27 no anda (hace falta un TT,
      `docs/plan/USB-TT.md`), en 21/23 sí; el aviso del rechazado se vio en
      el Analizador, Ajustes y `/api/usb`. El hub del usuario (1a40:0101,
      7 puertos con fuente) son dos chips encadenados: el Analizador los
      mostró como dos hubs de 4 puertos con fuente propia, uno colgado del
      otro, con "1 de 4 puertos con algo" y "Vacío". Una vez los dos chips
      fallaron juntos (error en su transferencia de interrupción) y la
      librería los dio por muertos hasta desenchufarlos: ahora se reintenta
      hasta tres veces (falta probarlo en la placa).
      Después (mismo día), el cableado recomendado: el hub de 7 puertos con
      fuente en 25/27 con un pendrive (Kingston, 8 GB, montado en `/usb`, en
      alta velocidad) y una webcam (046d:0825, cinco tamaños MJPEG y su
      micrófono) a la vez, y el teclado en 21/23: todo anda. El TT propio
      quedó de lado: el DMA por descriptores del host de Espressif no hace
      splits (`docs/plan/USB-TT.md`).
      Instalar el firmware de main con todo eso enchufado **volvió atrás
      tres veces**: el arranque a prueba se caía en el host USB (un assert
      en `enum.c`, después un `abort()`, después un `ESP_ERROR_CHECK`), con
      el teclado en 21/23 y el hub en 25/27 enumerando a la vez. La causa:
      un solo enumerador, y los puertos de un hub no esperaban su turno
      (`bf1db3a0`, `components/usb/P4OS.md`). Con eso, el mismo arranque:
      "Hub port 2: waits for the enumeration under way", y después el hub,
      el teclado, la webcam, el segundo chip y el pendrive, uno por vez, sin
      un error; confirmado a los 32 s.

- [x] Asistente de inicio (2026-12-06, abierto desde Ajustes, Acerca de;
      firmware con `81e874ab`), en inglés: las siete páginas, sin errores.
      La prueba de los cinco puntos dos veces: los toques caían 15-25 px a
      la izquierda del punto (más en los bordes; el peor, 22 y 26 px); el
      ajuste `x*1,016+12,5, y*1,017-5,6` dejó 12 px, y quedó puesto. Los dos
      dedos, vistos. La Tienda: 0 para instalar (las 112 ya estaban; antes
      pedía Explorador, puesto a mano y fuera del catálogo: corregido).
      Falta: que los toques con la corrección se sientan mejor en el uso, y
      el asistente de verdad en una placa nueva (sin Wi-Fi guardado), con
      la Tienda bajando los paquetes.
- [x] Analizador USB (2026-12-03): detectó un teclado, un iPhone y un
      joystick enchufados.
- [x] Parlantes de red, AirPlay con un parlante real del usuario
      (2026-12-06, firmware 28b486b5, `37614faa`): la búsqueda encontró 5
      dispositivos; RTSP arriba en 130 ms y sonando enseguida; "suena bien,
      controles de volumen responden" (el usuario). Panel sin cuadros tarde.
      La tarea `netout` usa 24 % de un núcleo (el remuestreador y el ALAC
      escrito bit a bit): a mejorar. Falta probar Google Cast y DLNA con
      equipos reales.
      En estéreo y con la música directo del decodificador (`bf8cff5d`,
      firmware 651b8d73): "suena bien" (el usuario), MP3 de 320 kbps a 44,1
      kHz, sin cortes ni errores; `netout` bajó sólo a 18 %. La causa: la
      posición del remuestreador en `double`, que el P4 hace por software;
      pasada a punto fijo, y el resto en silencio sin cuentas (siguiente
      firmware). Con eso (`d5caebca`), una radio de 96 kbps por AirPlay:
      `netout` 10 % de un núcleo (antes 24, después 18), `aos_player` 11 %,
      el núcleo 0 al 34 %; sin cortes (el anillo de la radio nunca bajó de
      3 s).
      Después, 35 minutos seguidos de radio por AirPlay (dos emisoras, el
      usuario cambió una): la sesión siguió sola, `netout` 11 %, panel sin
      cuadros tarde, PSRAM libre mínima 5,2 MB; el reproductor contó 11
      vacíos de la radio en ese rato (la emisora por internet, no la salida).
- [ ] `-Os` por defecto (2026-12-05, firmware 2483e26b, `5f87c204` y lo de
      `docs/plan/FLASH.md`): instalado, el Wi-Fi arriba en 299 ms. Mirar
      que no vuelva a pasar el arranque en que el C6 no contestó por SDIO
      (una vez con la B, con el vigilante reiniciando a los 38 s); ahora
      el enlace va en `-O2`.
      **Volvió a pasar el 2026-12-07**, en el primer arranque de la 0.38.0
      bajada de GitHub desde Ajustes (con el enlace ya en `-O2`, así que
      `-Os` no parece la causa): el C6 reseteado por GPIO54, el enlace
      arriba a los 4 s, y desde los 9 s cada RPC sin respuesta y "SDIO aggr:
      no slave credits"; la radio "arriba" a los 15 s pero sin conectar, y
      el vigilante reinició la placa a los 38,6 s (la imagen ya estaba
      confirmada a los 32 s). El arranque siguiente, normal. Las dos veces
      fue justo después de instalar un firmware.
      **Resuelto el mismo día** (`b390a7eb`, `docs/C6.md`, "The first boot
      after an update"): pasaba en *cada* primer arranque de un firmware
      instalado por red, también con `tools/ota.sh` (el reinicio llegaba
      después de la confirmación y no se notaba). Siete arranques de prueba
      con permiso del usuario: falla sólo justo después de una instalación
      y con la caché de las apps de otro firmware, y no es la lectura de la
      tarjeta (esperar a la radio antes de leer no sirvió, dos veces). La
      instalación ahora se lleva la caché ("apps cache: adopted for the
      firmware installed"): el primer arranque de `v0.38.0-7-g2103b867`,
      instalado desde un firmware con el arreglo, arrancó la radio en 295
      ms, se confirmó a los 32 s y siguió. Ojo: lo hace el firmware que
      instala, así que pasar de la 0.38.0 a la siguiente va a fallar una
      vez más; desde ahí, no. Y el reloj nuevo del inicio: 4×1 y sus cinco
      estilos, desde el modo edición y desde el portal.
      **No alcanzaba (2026-12-08):** con la caché adoptada volvió a pasar
      tres veces. La causa: el P4 perdía la interrupción del C6 por SDIO
      (la controladora es la de la tarjeta) y la esperaba para siempre; el
      C6, sin créditos para recibir, no podía mandar otra. La espera ahora
      va en tramos de 100 ms que vuelven a mirar DAT1
      (`__wrap_sdmmc_io_wait_int`, `docs/C6.md`). Probado con permiso del
      usuario, sin abrir la caja: tres OTA seguidas sin un corte; en dos el
      log dice "the C6's SDIO: something waiting with no interrupt for it",
      a los 7,35 s, y siguió. Un reset del C6 de 100 ms no cambió nada.
      **Falta:** la próxima actualización desde GitHub (Ajustes → Actualizar)
      desde un firmware con esto, y mirar que el primer arranque no se
      reinicie a los 38 s.
- [x] Explorador (`apps/rover`, rama `claude/juego-jeep-4c71e2` sin
      mergear) en la placa (2026-12-05, firmware 2483e26b, `-Os`): jugado
      por el usuario en Espora ("se ve bien"). **8,7-21,5 fps, mediana 17,8**
      (14 muestras): cuadro de 55,7 ms de mediana, cosas 19,2, suelo y cielo
      17,1, encima y HUD 15,9 (con picos de 72 ms), presentar 11,3 al
      costado, hasta 3632 triángulos. Hacer Espora: 3,7 s. Panel sin cuadros
      tarde. **PSRAM: mínimo 576 KB libres**, poco (Gecko se colgó con 39).
      Después de `976f2d44` (discos por fila y con tope, props en caché con
      tres niveles de detalle, menos memoria al armar el planeta; mismo
      día): **26,1-30,3 fps, mediana 29,0** (19 muestras, Espora), cuadro
      de 33,9 ms: cosas 8,7, suelo y cielo 17,6, encima y HUD 6,5 (máximo
      7,7, sin picos), ~1430 triángulos. PSRAM: 2,1 MB libres en el peor
      momento (al armar Óxido), 5,9 MB manejando. Panel sin cuadros tarde.
- [x] Piratas en la placa (2026-12-04, firmware B de la prueba de `-Os`,
      `docs/plan/FLASH.md`): jugado por el usuario en el mundo de hielo,
      **17-20 fps** a 426×240, por debajo de los 22-29 que estimaba su README.
      Cada cuadro: mundo y cielo 23-28 ms, barcos 1-9 ms, HUD 6 ms y
      presentar 11,2 ms por la PPA, uno detrás del otro. Hacer los mundos:
      2,8-3 s. El panel, sin cuadros tarde ni vacíos (hueco máximo 18 ms);
      PSRAM libre 6,6 MB, el mínimo 2,1 MB. El dibujo es del `.so`, igual con
      `-O2` y con `-Os`.
      Después de `605b85f7` (orden radix, tabla de senos, el HUD en los dos
      núcleos; 2026-12-05): **22-28 fps, mediana 24,9** en 33 muestras
      (4 min, hielo), cuadro de 39 ms (antes 52): mundo y cielo 23,6 ms,
      barcos, efectos y HUD 5,9 ms, presentar 11,4 ms al costado. La línea
      de fps pasa de 255 caracteres y el registro la corta sin salto de
      línea: la siguiente queda pegada.
- [x] ADB (ex Celulares) con la tablet Android del usuario por USB
      (2026-12-03): una Rockchip RK3566 en alta velocidad, la clave
      aceptada y conservada al cambiar de nombre, "online". La ficha
      completa (Android 11, batería, almacenamiento, pantalla, uptime, build)
      y una captura de la tablet guardada en `/adb` (PNG de 1280×800, se ve
      bien). Foto en `docs/img/photo-adb-tablet.jpg`, con la IP y el número
      de serie borroneados. La consola y logcat también mostraron datos
      (el usuario, 2026-12-04). Falta: archivos y apps. El
      reinicio de después fue un corte de alimentación ("power-on"), no una
      caída.
- [ ] Una caída sin explicar: core dump del 2026-12-02 10:18 en la tarea
      "stats" (firmware c857b34d, v0.37.0-13). El 2026-12-04 bajó bien: el
      "could not be downloaded" del otro día era la red de la casa, lenta en
      ese momento. El volcado no dice la causa: el puntero de pila de "stats"
      no era de su pila, y espcoredump puso una pila y registros falsos (pc
      0x20000000, ra 0). La notita del volcado dice que no fue en una
      interrupción, ni un abort ni el watchdog de tareas. Tampoco un desborde
      por profundidad: la guarda de pila del hardware lo hubiera atrapado con
      el marco bueno (y "stats" tiene 1,3 KB libres de 3,9). Lo más probable
      es que algo pisó su pila en PSRAM. El registro de ese arranque se
      perdió con los reinicios de después.
      Desde el firmware siguiente (`aos_panic_p4.c`) el pánico deja en el
      registro su motivo, los registros verdaderos y las direcciones de
      código de la pila, y el arranque siguiente lo copia a la tarjeta
      (`/crash/`). Probado en la placa el 2026-12-04 con `POST
      /api/coredump/test` (firmware 742e3d0c): el arranque siguiente copió
      `/crash/742e3d0c16a01e4d-55940.log`, y `tools/coredump.sh` mostró el
      motivo, mepc/ra/sp/mcause y la cadena panic_abort, __assert_func,
      panic_later, thread_main, vPortTaskWrapper. Después se sumó el texto
      de `abort()`/`assert`: instalado (58f80291) y probado igual, la línea
      "abort() was called at PC 0x48048939" que coredump.sh nombra
      panic_later, aos_coredump_p4.c:320. Queda esperar que "stats" se
      repita.
- [ ] Central MQTT: el explorador contra el broker de casa (lo usa el
      usuario), el broker de la placa y el puente.

- [x] La Tienda instala varias veces más rápido (2026-12-02, firmware
      después de la 0.37.0): Gecko reinstalado, revisado en 1,2 s (antes
      5,5 s Billar y unos 12 s Monitor serie, por los recibos leídos una vez
      por archivo) y "done" 49 ms después de instalar (antes 2,7 s). Su pack
      de 3,7 MB bajó en 35 s.

## Después de la 0.36.0 (2026-11-28)

- [x] Gecko en la placa (2026-11-30). La primera versión cargaba los
      cuatro mundos y dejaba 39 KB de PSRAM: panic al abrirlo. Con dos
      mundos en memoria quedan 7,4 MB libres, y anda a 34-43 fps (dibuja
      a 360x640 y el PPA lo agranda); el sonido, por el hilo del sistema.
      Falta: llegar a un cambio de mundo (las corridas fueron de 43 a 126
      m, en la selva).
- [x] Ruedas y Cauce, la victoria (2026-11-30): de 5 cuadros por segundo
      con el sonido cortado a 34-37 y entero.

- [x] Las notas de voz de Mensajes en la placa (firmware y apps después de
      la 0.36.0, instalados el 2026-11-29): suenan bien, y decodificar
      cuesta 85-87 ms de un núcleo por segundo de voz (56 KB de estado).
- [ ] Tocar las notificaciones de Mensajes, Correo, Malla y Cielo; que
      Bolsa sin alertas y los juegos se cierren al salir.
- [x] Los stickers de Mensajes (2026-11-30): las dos miniaturas que no se
      decodificaban eran stickers WebP; con libwebp en la app se ven bien
      en la placa, transparentes sobre el chat.

- [x] Actualizada desde Ajustes, desde GitHub (2026-11-28): diez horas
      arriba sin fallas, Zigbee de vuelta en su red con los 7 equipos y el
      contador de tramas por encima de lo guardado, MQTT conectado y el
      puente publicando, la Tienda actualizó las apps sin errores.
- [ ] Accesibilidad: texto más grande en los dos pasos (después de
      reiniciar), más contraste, reducir movimiento (abrir una app, el
      modo edición, los paneles), el destello con una notificación y con
      una alarma, y el botón flotante con sus seis acciones, arrastrado a
      otro lado y después de reiniciar.
- [ ] Con la placa en inglés: las etiquetas de Datalog (el selector de
      sensor, la descripción de una línea), el aviso de error GPIO de
      Infrarrojo, los tipos de aparato de Luces, el error de Ethernet en
      Ajustes y en Red.
- [x] Sin publicar todavía (firmware después de la 0.36.0, instalado por
      OTA el 2026-11-29): los avisos de una app desde atrás en el idioma de
      la placa. Con la placa en inglés, una corrida de Cartero de 15 s
      (la colección "Prueba de idioma" contra `fake_api.py --host`) que
      terminó con otra app adelante: su aviso salió en inglés. El inglés
      del firmware, ahora comprimido, cargó bien (7848 textos con los de la
      tarjeta). Falta: un aviso de Infrarrojo con otra app adelante.

## Después de la 0.35.0 (2026-11-27)

- [x] La Tienda con las descargas trabadas por las capturas (arreglo
      `bf4d1118`, instalado por OTA): entrando a las páginas de Malla y de
      Grabador y saliendo con las capturas todavía bajando, "Reemplazar" las
      copiadas a mano reemplazó las 12 (Planeo, Tanques, Vitral, DJ y las 8
      nuevas) sin un "-2", y los idiomas fr, it y pt se instalaron desde la
      Tienda. Sin reinicios. Quedan copiadas a mano `blittest` y `pato`, que
      no son del catálogo.

## El bot de Telegram y el emparejamiento BLE (2026-11-27, sin publicar)

- [x] El bot contra Telegram de verdad (2026-11-27, @P4os_bot del usuario):
      el token desde el portal, su chat vinculado con el código, `/estado`,
      `/captura`, `/zigbee` (arrancó la red Zigbee él solo después de un
      reinicio) y los botones de las dos salidas del módulo de dos relés:
      los dos relés hicieron clic. Prendido, el bot cuesta ~2 KB de RAM
      interna (205 → 203 KB libres). Falta: `/ir` con un código guardado.
      Con la placa en inglés, el pack de idioma de la tarjeta todavía no
      tiene los textos del bot (quedan en castellano hasta la release).
- [x] Una regla con un sensor real (2026-11-27): la puerta que se abre
      (SNZB, IAS) mandó "🔔 sensor puerta: open" al iPhone del usuario.
- [ ] Una temperatura que pasa de un valor; reenviar los avisos del iPhone.
- [ ] La RAM interna libre con el bot prendido y apagado (los hilos y sus
      buferes van a PSRAM; lo único interno son los dos TCB).
- [ ] El emparejamiento con PIN desde la app Malla (Meshtastic) con la
      EkoBadge; después, que el iPhone y la computadora sigan emparejándose
      como antes (la capacidad de E/S pasó a KEYBOARD_DISPLAY: tiene que
      seguir siendo comparación numérica) y que "Olvidar" en Ajustes no se
      lleve el vínculo de la EkoBadge.

## La 0.34.0 publicada (2026-11-25): lo que falta mirar en la placa

- [ ] Actualizar la placa desde Ajustes, Actualización, desde GitHub, a la
      0.34.0, y seguir el paso a paso de la radio de las notas tal cual
      está escrito (su C6 ya tiene 154.15: ver qué dice la Tienda de
      "Firmware de la radio (C6)", que no lo ofrezca de más).
- [ ] Los íconos "línea" en la placa (bajados de la Tienda, Sistema).
- [ ] Emular contra ZHA; un equipo Tuya TS0601 (los nombres de sus datapoints).

## Zigbee, para probar el 2026-11-25 (rama `zigbee-p4`, con el usuario)

Todo esto anda en el simulador; nada se instaló en la placa. En orden,
de lo más rápido a lo que lleva más tiempo (detalle en
`docs/plan/ZIGBEE.md` y `ZIGBEE-EMULAR.md`):

1. **Instalar** el firmware (`NOBUILD=1 tools/ota.sh`, ya compilado), la
   app Infrarrojo (`tools/install_apps.sh p4os.local infrarrojo`) y el
   pack de idioma (`tools/install_lang.sh p4os.local en`). Después, para
   la tabla Tuya: subir `build/zigbee/zigbee_tuya.txt` a
   `/sdcard/zigbee/tuya.txt` (lo arma `tools/zigbee/gen_tuya.py`).
- [ ] La red propia vuelve sola con sus 7 equipos (Mi red, Armar la red).
- [x] **Nombre propio:** tocar el título de una tarjeta, ponerle nombre;
      reiniciar y que siga (2026-11-25: el TS1201 como "iR Test", siguió
      después de dos reinicios).
- [x] **Tabla Tuya:** el TS0002 dice "Tuya TS0002_basic, 2 gang switch
      module" (2026-11-25; el primer intento hizo caer el portal: el caché
      sin poner en cero, arreglado). Ningún TS0601 para probar los
      datapoints.
- [x] **Códigos IR guardados:** aprender uno, "Guardarlo...", reiniciar,
      tocarlo: la tele responde. Mantener dos veces: se borra.
      2026-11-25: guardar y mandar andan (~1 s por envío); el primero
      guardado fue un eco del emisor (arreglado e instalado). Aprendido de
      nuevo (71 bytes, sin eco), guardado como "vol+", mandado en 0,5 s.
- [x] **Infrarrojo por el hub** (2026-11-25: un comando de la biblioteca
      SmartIR de la tele del usuario salió por el TS1201 en 0,6 s y la tele
      respondió. Aprender por el hub desde Infrarrojo: anda (68 bytes, 203
      duraciones a la pestaña Aprender). Un envío lento (17 s) después de
      prender y apagar la escucha del emisor cuatro veces en 3 s:
      arreglado, y probado otra vez yendo y viniendo de Aprender: 0,5 s): en Cableado, Salida = el TS1201; un
      control de la biblioteca SmartIR (la tele del usuario) por el hub;
      Aprender por el hub. El primer envío puede tardar: mirar el log
      ("IR: from the blaster").
- [x] **El portal:** la página Zigbee con Mi red, desde el celular
      (2026-11-25: "vol+" mandado desde ahí en 0,5 s, las salidas del
      TS0002 prendidas y apagadas; los dos primeros pedidos al relé no
      llegaron, 167, y los siguientes sí: el relé de siempre, no el
      portal).
- [x] **Emular**, hecho el 2026-11-25 contra Zigbee2MQTT (ember): entró,
      la entrevista, la luz en los dos sentidos, los valores, un reinicio
      vuelve solo, Volver a Mi red trae los 7 equipos
      (`ZIGBEE-EMULAR.md`, "Etapa 1 en la placa"). Lo que decía:
      (lo que más tiempo lleva, necesita el Home Assistant del
      usuario): antes, preguntarle qué coordinador tiene (ZHA o
      Zigbee2MQTT, y el dongle). Pestaña Emular, "Reiniciar y emular"; en
      Home Assistant abrir la red; la placa entra como "P4OS-EMU-LT".
      Mirar: la entrevista en el registro, la luz desde Home Assistant y
      desde la placa, la temperatura y la batería en Home Assistant,
      "Reportar ahora", un reinicio (vuelve sola), "Salir de la red" y
      **"Volver a Mi red": que la red propia vuelva con sus equipos** (es
      lo más importante: el desvío del NVS a "zbemu"). Los nueve pasos
      están en `ZIGBEE-EMULAR.md`, etapa 1.

## Pendientes al 2026-11-22, después de la 0.32.0

La placa corre `v0.32.0`, la imagen del CI, con las 73 apps del catálogo
manejadas por la Tienda. La 0.32.1 (un arreglo de la Tienda) salió después;
la placa la toma desde Ajustes. Esto es todo lo que queda abierto de
noviembre, junto; el detalle de cada cosa está en su sección, más abajo.
De antes de noviembre quedan 69 renglones sin tachar desde "Pendientes,
en resumen": no se revisaron en esta pasada.

**Lo que entra en la 0.33.0 (2026-11-23/24), publicada el 2026-11-24:**

- [ ] **Tanques**: el usuario lo jugó en la placa (vista de arriba ~30 fps
      quieta y 16-22 fps deslizando; primera persona 36-77 ms; 9,9-12,6 MB de
      PSRAM de 16,5 libres). Falta abrir los dos DLC en la placa.
- [ ] **Tortuga**, **Monitor serie** (con el WH5000: el perfil del
      multímetro supone qué es el último número; verificar con otros rangos)
      y **Mi casa** (Estado de la casa): sólo probadas en el simulador.
- [ ] **Deriva**: medir los fps en la placa (el registro da una línea cada
      5 s) y jugarla con los pulgares y con joystick.
- [ ] **Fusión**: los fps en 6×6 y las flechas de un teclado a mano.
- [x] **Vitral** en la placa (2026-11-23, sin el usuario): 59,5-59,9 fps en
      maratón, 1,6-2,6 ms de dibujo; 1,1 MB de PSRAM.
- [x] **DJ** en la placa (2026-11-23, sin el usuario, con temas sintetizados y
      leyendo sus MP3): el hilo de audio 20 % con dos bandejas, 25 % con
      efectos; cola 8 ms + 10 ms de salida; sin faltas; la interfaz 28-30 fps;
      8,7 MB de PSRAM libres con la app abierta.
- [x] **Planeo** en la placa (2026-11-24, con el piloto automático): 426x240
      a 26-34 fps sin caídas por el rumbo (mapa en mosaicos), PPA 12-13 ms en
      paralelo, un mundo en 4,0 s, 8 MB de PSRAM. El usuario lo miró en la
      pantalla: se ve bien.
- [x] **Planeo** jugado a mano por el usuario un rato (2026-11-24): sin
      problemas.
- [ ] **Planeo** con joystick, y las misiones enteras.
- [x] **Corsario** y **Planeo** con el motor de Explorador (2026-12-22, con
      el piloto automático): en Normal, 26-28 y 29-38 fps; en Fina
      (640 x 360), 21-24 y 22-27. Los bancos y las tablas, en sus README.
- [ ] **Corsario** y **Planeo** en Fina, jugados a mano.
- [ ] **DJ** a mano: escucharla, los dos platos con las dos manos, MIDI.
- [x] **Vitral** probado a mano por el usuario (2026-11-24): "funciona todo
      bien".
- [ ] **Vitral**, lo que falta a mano: los gestos, dos pulgares de a dos, un vitral de
      verdad con los rayos, acostada y el rompecabezas 19.
- [ ] **Portugués, francés e italiano** desde la Tienda: que Ajustes los
      liste con su nombre, recorrer el inicio, Ajustes y un par de apps.
- [ ] La Tienda tras la release: casi todas las apps ofrecen actualizar
      (traen sus idiomas nuevos); que se actualicen todas de una sin
      problemas.

**La Terminal con cualquier velocidad y formato (2026-11-23, para la próxima release):**
instalada en la placa por OTA (`v0.32.1-1-gadd4d83a-dirty`, confirmada).

- [x] **El tester del usuario, leído** (2026-11-23): un multímetro WH5000
      ("USB True-RMS, 6000 counts") con su cable USB, que es un CP2102
      (`usb0 Silicon Labs CP2102 USB to UART Bridge`), a **2400 8N1** con
      DTR y RTS como quedan (prendidos). Llega una línea de texto por
      lectura, como `+0265 4`: el signo, los cuatro dígitos de la pantalla
      (026.5) y un número más (la posición del punto o el rango, sin
      descifrar). 101 líneas seguidas sin basura. Antes no se podía: la
      lista empezaba en 9600. En el simulador anduvo además contra un pty
      a 2400 7E1, a 1800 tipeado a mano y a 1234 8O2.
- [ ] Una velocidad baja en un UART del header (`uart.a`/`uart.b`) con algo
      real del otro lado.

**La 0.32.1 (publicada el 2026-11-22, un solo arreglo):**

- [ ] La Tienda espera una descarga libre: tocar "Obtener" apenas se abre
      la ficha de una app, mientras bajan sus imágenes, y que instale al
      primer toque. Probado en la Mac (`tests/store_fw_host` reproduce el
      fallo de la placa sin el arreglo); en la placa falta verlo, y no es
      fácil: con las 73 apps instaladas y sus imágenes ya en la tarjeta no
      queda ficha que las baje.

**Las cuatro apps de la 0.32.0:**

- [ ] **Estudio:** mandar todo a una computadora por el puerto OTG, con un
      programa que muestre los canales y el reloj; las faltas que muestra
      Canción → Audio en Baja, Normal y Segura; la latencia de verdad, de
      una tecla al parlante, con un micrófono.
- [ ] **Hockey de mesa:** dos dedos a la vez, las mesas de neón y de
      hielo, y ajustar los niveles contra una persona.
- [ ] **Traductor:** el diccionario de una palabra, la página del portal,
      el modo en línea contra `fake_translate.py`; los packs de francés y
      alemán bajados en la placa (italiano, español y portugués ya están).
- [ ] **Oficina:** abrir en la computadora una planilla y un documento
      guardados en la placa; el teclado físico; y en `fuentes.pdf` la
      línea de la fuente TrueType simbólica, que sale sin tildes y no se
      comparó con la Mac.
- [ ] **Vuelos:** el paso solo de airplanes.live a adsb.lol (visto en el
      simulador).
- [ ] El chip "Nuevas" visto en la pantalla.

**Las de la 0.31.0:**

- [ ] **Sudoku y Bolsa:** sin abrir en la placa; Bolsa contra los
      servicios de verdad.
- [ ] **Metegol:** de a dos y con joystick; y volver a mirar el aviso de
      memoria al cerrarla, ahora que no cuenta las fotos del fondo.
- [ ] **Juegos de mesa:** los fps del 3D, el motor de ajedrez en el nivel
      más alto, y los cuatro juegos que no se jugaron.
- [ ] Abrir algunas de las 39 apps reemplazadas por las de la Tienda y ver
      que lo guardado sigue.

**Respaldos:**

- [ ] Restaurar uno que cambie algo a la vista, uno simple, y deshacer una
      restauración.
- [ ] La copia de antes de un firmware, con un ajuste cambiado; la del
      otro día; la semanal al servidor, sola.
- [ ] Un pendrive de verdad: copiar, sacar en medio, traer en una tarjeta
      nueva.
- [ ] `sftp p4os.local` y `scp` desde la Mac.
- [ ] Con la flash borrada: el cartel que ofrece el respaldo de la
      tarjeta. Sólo cuando el usuario lo diga.

**La Tienda:**

- [ ] Cortar el Wi-Fi en medio de una bajada.
- [ ] Proponer una fuente desde el portal, quitar una fuente con sus apps
      y sin ellas, quitar un paquete suelto, y una fuente de terceros de
      verdad.
- [ ] Instalar el firmware del C6 que baja la Tienda.

**El audio:**

- [ ] Con Música sonando y "Mezclar música y apps", y empezar a grabar
      con la salida corta abierta.

**Ideas anotadas, que no son pruebas:**

- **El portal y los gestos.** Sus toques ya llegan a los botones y a los
  juegos que leen los dedos (`aos_touch_points`), no al lector de gestos
  del sistema (`aos_gesture_attach`): no se puede desplazar un mapa ni una
  página de PDF, ni presentar diapositivas, desde el portal. Tampoco pega
  texto en los campos de Oficina, que usa el teclado de Notas.
- **Traductor:** pasando por el inglés recarga los dos modelos en cada
  traducción (3,2 s de los 5 a 11); y el camino int8 sólo rinde con el
  SIMD del núcleo, que no está escrito.
- **Packs:** el de fuentes de Oficina se subió a mano y podría armarlo el
  CI, como el de Notas; los de idioma del Traductor también tienen fuentes
  bajables. Los de idioma viven en la release `v0.31.0`, que por eso no se
  borra.
- **El simulador:** un comando de guion para el teclado físico (`hwkey`),
  pedido por Oficina.

## Estado al 2026-09-30 (lo de después, en los resúmenes de abajo)

- **La placa corre P4OS entero:** rev 1.3 del chip, perfil `rev1_3`, firmware
  por `tools/build_fw.sh rev1_3 … app-flash`, portal en `p4os.local`.
- **Arranque:** pantalla de arranque con el avance real y el sistema listo a los
  4,2 s con 40 apps de la tarjeta (04c5309).
- **Memoria:** todo lo que puede va a PSRAM: pilas, estáticos, esp_hosted,
  cJSON y mDNS. La RAM interna libre pasó de 46 a ~120 KB (`docs/MEMORY.md`).
- **Pantalla:** tres framebuffers del panel, con cambio de búfer para las apps
  (`aos_hal_display_back/flip/blit_into`). Además, reparto de un cuadro entre
  los dos núcleos con `aos_hal_worker_split`.
- **Apps en la tarjeta** (`docs/APPS-P4.md` tiene la tabla con los fps):
  - los juegos retro a pantalla completa;
  - Doom, Visor 3D (con modelos HD de 100 000 triángulos), Mapas, Video, Lua
    y Pixel Art;
  - Chatarra con arte 2×;
  - Monster Hop, Turbo, Mila y Golf con arte HD de Blender;
  - Blackjack, Truco y Neon Snakes.
- **Inicio:** carpetas completas (agregar, quitar, renombrar) y la página
  `#inicio` del portal para ordenarlo desde la computadora. Probado por el
  usuario el 2026-10-17: carpetas de 3×4, pasar apps y carpetas entre
  páginas sin salir del modo edición (deslizar pasa de página, sostener un
  instante toma el ícono) y el dock editable (reordenar, sacar, meter, y
  con el dock lleno cambiar de lugar).
- **Firmware por Wi-Fi:** `tools/ota.sh` o la página **Firmware** del portal,
  con arranque a prueba y vuelta sola a la imagen anterior; el registro del
  arranque anterior y el volcado del último cuelgue se leen desde el portal
  (`docs/BUILDING.md`).

### La Tienda (0.30, 2026-11-20 y 21)

El plan, con cada número, es `docs/plan/TIENDA.md`. En la placa, con el
firmware de la rama `tienda` y contra una pre-release de prueba en GitHub
y un servidor de prueba en la Mac:

- [x] Bajar a archivo desde GitHub por TLS (0,38 MB/s), con sus dos
      redirecciones; reiniciar en medio de una bajada y retomarla.
- [x] El chequeo de símbolos sin cargar (10 ms) y sacar y poner el código
      de una app en caliente (0,2 s).
- [x] Un `.so` roto a propósito: apartado tras dos caídas.
- [x] El servicio por la API: catálogo, instalar, actualizar, quitar.
- [x] La app Tienda: la lista, la página de una app con sus imágenes y su
      descripción, los extras (usuario).
- [x] Una segunda fuente: mirarla, el aviso, agregarla, su app con
      imagen, y la que se llama como una oficial, afuera (usuario).
- [x] Un `.p4app` desde Archivos, y verlo en la Tienda como paquete suelto;
      los filtros por origen (usuario).
- [x] El firmware desde el catálogo: por la API, y entero desde Ajustes →
      Actualización con los dos reinicios (usuario). 57 s del toque a
      "lista".
- [x] Las partes del sistema: los dos idiomas, los emojis reconocidos sin
      bajar y el firmware del C6 reemplazado (usuario).
- [x] Contra una release **publicada** de GitHub (la pre-release
      `v0.30.0-tienda.4`): el catálogo con el firmware y las partes del
      sistema en 4,1 s, una app reinstalada en 4,6 s, y el firmware bajado
      por HTTPS y escrito en la otra ranura en 64 s.
- [x] Reiniciar a ese firmware, el primero compilado por el CI que
      arranca en la placa: a prueba, confirmado a los 32 s (usuario).
- [x] Las imágenes de las apps desde un catálogo del CI (los cuatro tags
      de prueba salieron sin ellas): con la 0.32.0 la placa las bajó al
      abrir cada ficha (en el registro, `shots/hockey-1-…jpg` y las de
      Estudio, 2 s cada una). Los tags de prueba `v0.30.0-tienda.1` a `.4`
      y sus releases se borraron el 2026-11-22.
- [ ] Cortar el Wi-Fi en medio de una bajada.
- [ ] Confirmar que proponer una fuente desde el portal se recorrió en la
      placa (en el simulador sí).
- [ ] Quitar una fuente (con sus apps y sin ellas) y quitar un paquete
      suelto.
- [ ] Una fuente de terceros de verdad, en otro repositorio de GitHub.
- [ ] Instalar el firmware del C6 que bajó la Tienda (Ajustes).

### Respaldos (0.31, 2026-11-21)

El plan y lo medido, en `docs/plan/RESPALDO.md` ("En la placa"). Con
`v0.30.0-9-g40b9b5e`, por la API del portal:

- [x] Un respaldo simple: 0,4 s, 419 preferencias y 8 afuera, 14 KB.
- [x] Uno cifrado: 4 s, 427 preferencias, 19 KB; abierto en la Mac con la
      misma frase y no con otra. Borrado de la tarjeta.
- [x] Las 8 que deja afuera el simple son credenciales. **Se le escapó
      una, `sshc_seed`** (la clave del cliente SSH): arreglado en el
      código.
- [x] El arreglo instalado (`v0.30.0-10-gcbd43ce`): un simple nuevo con 9
      afuera y ninguna credencial; el de la primera prueba, borrado.
- [x] Un respaldo cifrado hecho y restaurado desde Ajustes → Respaldo,
      con la frase escrita en la pantalla: 427 preferencias escritas y el
      `…-antes` cifrado con la misma frase.
- [x] Reiniciada después de restaurar: arrancó normal, en la red y con
      la Tienda leyendo su catálogo.
- [ ] Restaurar uno que cambie algo a la vista (cambiar un ajuste después
      del respaldo, restaurar, reiniciar y ver que volvió).
- [ ] Restaurar uno simple, y deshacer una restauración con su `…-antes`.
- [ ] Con la flash borrada: volver desde el archivo y que la Tienda
      ofrezca reinstalar. Sólo cuando el usuario lo diga.

### Respaldos, las copias solas, el pendrive y el servidor (0.31)

Instalado el 2026-11-21, `v0.30.0-16-g021f337`.

- [x] La copia del día, sola, a los 126 s de arrancar: 418 preferencias,
      9 credenciales afuera, 14 KB. RAM interna libre: 209,2 KB.
- [ ] Al otro día, con algo cambiado: otra. Sin cambios: ninguna.
- [ ] Instalar un firmware después de cambiar un ajuste: la copia
      `…-fw.p4bak` antes de escribir.
- [ ] Ajustes → Respaldo → "Cifrarlas con una frase…": la primera copia
      cifrada enseguida, y cuánto tarda.
- [ ] `erase_flash`, grabar, arrancar con la tarjeta: el cartel "Hay un
      respaldo en la tarjeta". Sólo cuando el usuario lo diga.
- [ ] Un pendrive en el host USB: Ajustes → Respaldo → "Copiar al
      pendrive", cuánto tarda, y la segunda vez que no copia nada.
- [ ] Sacar el pendrive en medio de una copia: sin archivos a medias.
- [ ] "Traer del pendrive" en una tarjeta nueva, y restaurar el respaldo
      que vino: las notas y el inicio de la anterior.
- [x] La etapa 4 instalada (`v0.30.0-21-gd2bc7d3`): confirmada, 209,1 KB
      de RAM interna libres, la línea de la clave en el portal.
- [x] "Hacer una clave nueva" instalado (`v0.30.0-23-g2cb14b8`).
- [x] Tocado en la placa: la clave cambió (se ve en el portal) y es la
      que quedó autorizada en el NAS.
- [ ] `sftp p4os.local` y `scp` desde la Mac:
      listar, bajar y subir un archivo grande, y cuánta RAM interna queda.
- [x] Ajustes → Respaldo → Servidor propio, contra el NAS del usuario
      (con su permiso, un usuario y una carpeta armados para eso): la
      clave nueva de la placa, "Probar la conexión", "Aceptar esta clave",
      la frase, "Subir ahora": tres respaldos cifrados byte por byte.
- [x] El aviso de "falta la frase" instalado (`v0.30.0-26-gac10384`).
- [ ] Verlo: con la frase puesta no aparece; "Probar la conexión" y
      "Subir ahora" tienen que decir abajo cómo terminaron.
- [ ] La copia de antes de un firmware: en cuatro instalaciones no hubo
      ninguna, cada vez sin cambios desde la copia del día. Falta verla
      una vez, cambiando un ajuste antes de instalar.
- [ ] La copia semanal, sola, a la semana.

### El audio para tocar en vivo (en `main`, 2026-11-22)

Pedido de Estudio. El firmware arma ahora el canal I2S y los dos códecs
(antes lo hacía el BSP), y eso toca **todo lo que suena**. Instalado con
permiso (`v0.31.0-16-g66168c5`), probado por el portal:

- [x] El audio arranca como antes: "I2S ok, ES8311 ok, ES7210 ok" en el
      registro, los dos micrófonos habilitados. RAM interna libre: 209,1
      KB, la de siempre.
- [x] `GET /api/spk?low=0`: el tono por el camino de siempre, 40 ms, sin
      un corte.
- [x] `GET /api/spk?low=1&queue=4`: el mismo por el bus corto: **10 ms**,
      sin un corte en 3 s. Con cola de 2 ms, tampoco; con 1 ms (menos de
      un bloque del mezclador), todos los bloques cortos, como tiene que
      ser. Rehacer la salida al abrir y al cerrar: unos 60 a 90 ms en
      total, por lo que tardó cada prueba.
- [x] Con la tarjeta y el Wi-Fi ocupados (15 MB leídos por el portal
      mientras sonaba): cola de 4 ms y de 2 ms, ni un bloque corto en 4 s.
- [x] **Con la cuenta del driver I2S sumada** (sus buffers que salieron
      sin nada detrás: la salida misma atrasada), `v0.31.0-17-gabd0a8c`:
      por el camino de siempre, 0 en 9 s. Por el corto, **5, siempre 5**:
      con 0,5 s de tono, con 1, con 4 y con 9, con cola de 2, 4 u 8 ms,
      con la placa libre o con la tarjeta y el Wi-Fi ocupados. No crece
      con el tiempo: son del momento en que la salida se rehace al abrir
      (el canal corre unos milisegundos antes de que haya qué escribir),
      no cortes mientras suena. La cuenta que ve la app ya no los incluye
      (arranca cuando el anillo volvió a llenarse): compila, sin instalar.
- [x] Con el oído, por el usuario (2026-11-22): la música suena bien, la
      radio también, y la Grabadora grabó un audio de prueba que se
      escucha bien. Con eso entró a `main` (`420af9a`).
- [x] **Estudio en la placa, con el bus corto:** instalada a mano el
      2026-11-22 (rama `estudio-baja-latencia`: su rama sobre `main` y
      tres cambios en `es_engine.c` para abrir con `aos_hal_spk_open_low`).
      **Tocada por el usuario: "se siente bien".** Mirado después por el
      portal, con la app abierta: ninguna caída, la pantalla sin un cuadro
      tardío (17,4 ms el mayor intervalo), RAM interna libre 214 KB
      (154 KB de mínima desde el arranque), y el hilo de audio de la app
      con un cuarto de un núcleo.
- [ ] Estudio: las faltas que muestra Canción → Audio con Baja (4 ms),
      Normal (8) y Segura (20) tocando de verdad, y si hace ruido al
      abrir y cerrar.
- [ ] Con Música sonando y "Mezclar música y apps": el tono sale por el
      camino de siempre (`latency_ms` 40) y la música no se corta.
- [ ] Empezar a grabar con el bus corto abierto: la grabación sale entera
      y el bus vuelve al de siempre.
- [ ] La latencia de verdad, de una tecla al parlante: con un micrófono
      aparte o un osciloscopio. La placa no la puede medir sola: sus
      micrófonos sacan el bus corto. Por el código: 10 ms más la cola de
      la app (2 a 4 ms), donde había 50 a 70.

### Solitario, una partida entera en la placa (2026-11-22)

Jugada por el usuario con `v0.31.0-3-gc47efcd`, la app instalada desde la
Tienda. Mirado después por el portal: ninguna caída; la pantalla sin un
cuadro tardío ni un corte en 242 000 cuadros (17,7 ms el mayor intervalo);
`/data/solitario.dat` guardado (376 bytes). RAM interna libre con la app
abierta: 204 KB.

### La 0.31.0 desde la placa (publicada el 2026-11-22)

La placa corre `v0.30.0-26-gac10384` y su catálogo guardado todavía es el
de la 0.30.0: se pone al día al abrir la Tienda o Ajustes → Actualización.

- [x] Ajustes → Actualización → Desde GitHub, por el usuario
      (2026-11-22): ofreció la 0.31.0, la bajó (7 155 008 bytes en 27 s,
      1,5 s de conexión y 0,6 s de verificación), la escribió en la otra
      ranura, arrancó a prueba y quedó confirmada a los 30 s. **La primera
      vez que una placa baja sola una release nueva**, y la primera imagen
      de esta release que corre en una placa. RAM interna libre: 211,3 KB
      (2 KB más que con la compilación de la Mac). La ranura anterior
      conserva `v0.30.0-26-gac10384`.
- [ ] La copia "de antes de actualizar": el paso corrió (el registro dice
      `backup: auto: nothing changed since the last copy`, justo antes de
      `ota: writing`) y no hizo copia porque nada había cambiado. Falta
      verla una vez con un ajuste cambiado antes de instalar.
- [x] Tienda con el catálogo de la 0.31.0: de actualizaciones, sólo los
      dos idiomas del sistema, y ninguna app de las 58 de antes; las cinco
      apps nuevas para obtener y Metegol como copiada a mano.
- [x] Las dos actualizaciones de idioma, instaladas desde la Tienda por
      el usuario (2026-11-22).
- [x] **Sudoku, Solitario, Bolsa, Vuelos y Juegos de mesa, obtenidas
      desde la Tienda por el usuario** (2026-11-22), y Metegol
      reemplazada por la del catálogo. Revisado después por el portal:
      las seis en la 0.31.0, con cada archivo como dice su recibo y cada
      pack con el tamaño y el SHA-256 del catálogo publicado (23,7 MB
      leídos de la tarjeta), los packs que necesitan en su lugar,
      registradas en el inicio, y sin una línea de problema en el
      registro. La Tienda: 69 instaladas, ninguna para actualizar,
      ninguna por obtener. **El circuito completo de una app nueva**
      (rama, `main`, CI, pack en una release, catálogo, tag, la placa que
      la baja) **quedó cerrado con estas seis.**
- [x] Solitario y Juegos de mesa, jugadas por el usuario (más abajo, en
      "Las apps nuevas de noviembre").
- [x] **Vuelos en la placa, contra adsb.lol** (2026-11-22): no traía
      aviones con ninguna fuente. Tres causas, una detrás de otra: pedía
      1,5 MB de un solo bloque para cada respuesta y con sus propios
      buffers a la placa le quedan 1,7 MB (ningún pedido salía, y no lo
      decía); adsb.lol contesta 426 a HTTP/1.0, que era lo que hablaba el
      cliente del firmware; y airplanes.live contesta 403 a esta red. Con
      el firmware `v0.31.0-27-g2745195` y la app nueva: 11 aviones, los
      mismos 11 que da el servicio pedido desde la Mac 48 s después.
- [x] **Una app actualizada por la Tienda** (2026-11-22): Vuelos, dos
      veces, desde un catálogo de prueba servido de la Mac con el modo
      desarrollo. 0,6 s de descarga, instalada y cargada en 6 s, byte por
      byte. De vuelta en el catálogo oficial, Vuelos queda con
      "Actualizar" (que sería volver a la publicada) hasta la 0.32.0.
- [ ] Vuelos: el paso solo de airplanes.live a adsb.lol, en la placa
      (visto en el simulador).
- [ ] Sudoku y Bolsa, sin abrir todavía en la placa; Bolsa contra los
      servicios de verdad.
- [x] **"Que las maneje la Tienda" sólo tomó tres o cuatro** (2026-11-22,
      dicho por el usuario): es lo esperado, las demás eran compilaciones
      de la Mac y no los bytes del catálogo. **"Reemplazarlas por las de
      la Tienda"** (`v0.31.0-3-gc47efcd`, pedido por el portal con su
      permiso): **las 39 reemplazadas en 265 s, ninguna falló**, 6,8 s por
      app en promedio (CAS 24 s, el emulador 18, Python 16; las demás,
      menos de 10). Ningún pack bajado: la tarjeta quedó con 1,4 MB menos
      libres, y los recibos tomaron como propios los extras que estaban
      (las seis mesas del pinball, los once mundos de Bastión, los nueve
      estadios de Metegol). RAM interna: 205,7 KB de mínima mientras
      corría, 208,7 después. Quedan dos copiadas a mano, las que ningún
      catálogo lista. De 23 instaladas por la Tienda a 62.
- [ ] Abrir algunas de las reemplazadas y ver que lo guardado sigue
      (puntajes, proyectos, notas).

### La 0.32.0 desde la placa (publicada el 2026-11-22)

- [x] Publicada, la Tienda de la placa (con `v0.31.0-49-ge594fae`) la ve
      al refrescar: firmware 0.32.0 para bajar, cuatro apps nuevas, tres
      actualizaciones (Vuelos, y los idiomas inglés y alemán del
      sistema), y Estudio pidiendo el firmware nuevo.
- [x] **La placa se actualizó sola a la 0.32.0** (2026-11-22, el
      usuario, desde Ajustes y la Tienda): corre `v0.32.0`, la imagen del
      CI, confirmada a los 30 s. La Tienda quedó con 73 apps suyas, sin
      actualizaciones pendientes y con todas entrando en el firmware;
      sólo dos `.so` propios siguen "a mano" (no están en el catálogo).
- [x] **Las cuatro apps copiadas a mano pasaron a la Tienda** y Vuelos se
      actualizó: los cinco `.so` de la tarjeta son los publicados
      (SHA-256 contra el catálogo).
- [x] **Un idioma del Traductor, solo:** el usuario bajó el italiano. La
      Tienda trajo sus 7 partes (46,5 MB en 134 s, 350 KB/s) y ninguna de
      francés ni de alemán; español y portugués, que estaban copiados a
      mano y son los del catálogo, quedaron anotados sin bajarse de
      nuevo. Las 7 partes leídas de la tarjeta son iguales a las armadas.
- [x] Sin caídas en el registro de toda la actualización.
- [ ] **Encontrado:** "Obtener" tocado mientras la página de la app baja
      sus cuatro imágenes falla ("could not start the download (-2)") y
      anda al segundo toque; pasó con Hockey y con Oficina. Corregido en
      `main` para la próxima versión: la Tienda espera a que se libere una
      descarga. Falta verlo en la placa.
- [ ] El chip "Nuevas" visto en la pantalla (la Tienda lo informa; no hay
      captura).

### Hockey de mesa, Traductor y Oficina (2026-11-22, para la 0.32.0)

En `main` desde el 2026-11-22, sin publicar; sólo probadas en el simulador.

- [x] **Traductor: el motor sin red, medido en la placa** (2026-11-22,
      `v0.31.0-27-g2745195`, manejada desde el portal). **1,1 s una
      oración corta, 4,3 s una de treinta palabras** con los dos núcleos
      (lo estimado era 0,4 y 1,8), más 1,5 s la primera vez por cargar el
      modelo. Un núcleo, 6,6 s: los dos rinden 1,53x. int8 es más lento
      que float (5,0 s). Inglés a español, 4,2 s. Con un modelo cargado
      quedan 1,7 MB de PSRAM (una dirección por vez; el portal no puede
      capturar la pantalla); al cerrar vuelve toda. Los números y el por
      qué, en `apps/traductor/README.md`.
- [x] **Traductor, pasando por el inglés** (2026-11-22): español a
      portugués con el pack pt-en subido a la tarjeta (queda ahí). La
      oración larga 11,2 s, la del mercado 7,9 s, la corta 5,3 s; 3,2 s de
      cada una son cargar los dos modelos, que se cargan en cada
      traducción porque en la PSRAM entra uno solo. Traduce bien. La
      memoria vuelve toda al cerrar.
- [x] **Los cinco packs de idioma, armados** (2026-11-22) en
      `apps/traductor/build/` del worktree `tienda`, fuera de git: es 46,6
      MB, pt 45,3, it 46,5, fr 59,7 y de 56,6 (254,8 MB, 37 partes).
      Probados en la Mac con el motor de la app (`bench_nmt.sh`), una
      oración en cada dirección de cada uno. **Sin publicar:** van a una
      release antes del tag que los nombre, cuando toque la 0.32.0.
- [ ] Traductor, lo que queda: el diccionario de una palabra, la página
      del portal, y en línea contra `fake_translate.py`. Que la Tienda
      ofrezca cada pack por separado se ve recién con los packs
      publicados.
- [x] **El firmware de la 0.32.0 en la placa** (2026-11-22,
      `v0.31.0-49-ge594fae`, el de `main`): la radio con HTTP/1.1 (tres
      emisoras guardadas, las tres suenan); la Tienda bajando el catálogo
      con HTTP/1.1; **Archivos abre un docx en Oficina** con un toque; y
      el aviso de memoria al cerrar un juego dice ahora "its PSRAM is
      back" (Hockey: 13 884 KB libres, 13 938 al abrir), donde antes
      decía que 1,9 MB no volvían.
- [ ] De ese firmware queda: Estudio mandando todo a una computadora por
      el puerto OTG (un programa que muestre los canales y el reloj), y el
      chip "Nuevas", que se ve recién con el catálogo de la 0.32.0.
- [x] **Hockey de mesa en la placa** (2026-11-22, `v0.31.0-34-g2c58fc4`,
      la app y sus tres mesas subidas a mano): **61 fps**, 1,0 a 1,3 ms
      por cuadro (dibujar 1,0), 4,9 MB de PSRAM, en la mesa del bar
      esperando el saque. El partido no se pudo jugar desde el portal:
      sus toques no llegaban a las apps que leen los dedos del panel
      (`aos_touch_points_n`). Arreglado en el firmware el mismo día
      (`aos_ui_injected_point`); en el simulador el portal ya mueve la
      paleta y hay goles.
- [x] **Hockey de mesa, un partido entero desde el portal** (2026-11-22,
      `v0.31.0-35-g5e95c18`): 62 fps todo el partido, 2,7 a 7,1 ms por
      cuadro con el disco en juego; la placa ganó 7 a 1 en nivel medio
      contra un dedo arrastrado al azar, en 78 s. El usuario lo miró: "se
      ve bien". La memoria volvió toda (15 009 KB libres antes, 14 945
      después); el aviso de "1881 KB no volvieron" era del firmware, que
      comparaba sin contar las fotos del fondo: corregido, sin instalar.
- [ ] Hockey de mesa, lo que queda: los dos dedos a la vez a mano, las
      otras dos mesas, y ajustar los niveles con el usuario, como Metegol.
- [x] **Oficina, las siete fases, primera pasada en la placa**
      (2026-11-22, `v0.31.0-35-g5e95c18`, desde el portal): los 55
      archivos de ejemplo abren, sin caídas ni falta de memoria. Las
      páginas de PDF dibujadas tardan 66 a 515 ms cada una y la app deja
      entre 9,5 y 14 MB de PSRAM libres según el documento. Un docx
      guardado como PDF en la placa se abre bien en la Mac. El detalle, en
      `apps/oficina/PRUEBAS-PLACA.md`, sección 0.
- [x] **Oficina, a mano** (2026-11-22, el usuario, con
      `v0.31.0-49-ge594fae`): la probó en la pantalla después de la pasada
      del portal y dijo "todo ok". No detalló qué recorrió; lo que el
      portal no alcanzaba era desplazar y hacer zoom en las páginas de PDF,
      presentar diapositivas, el pellizco, y editar y guardar.
- [ ] Oficina, sin confirmar una por una: abrir en la computadora una
      planilla y un documento guardados en la placa, y el teclado físico.

### Las apps nuevas de noviembre (2026-11-21, publicadas en la 0.31.0)

Seis apps de tarjeta en `main` desde el 2026-11-21 y en la Tienda desde la
0.31.0: Sudoku, Solitario, Bolsa, Vuelos, Juegos de mesa y Metegol (los pedidos
en `docs/internal/PEDIDOS-APPS-2026-11.md`). Estudio esperó a que el
firmware bajara la latencia del parlante y entró a `main` el 2026-11-22,
para la release siguiente.

- [x] **Metegol en la placa** (`bca146d`, instalada con `install_apps.sh`):
      Independiente contra Racing en Avellaneda, uno contra la placa en
      normal, **60-61 fps** jugando (6-11 ms por cuadro), 38-47 en el gol y
      su repetición; 12,8 MB de PSRAM con un estadio. La primera versión le
      metía un gol cada diez segundos en normal; con la placa más lenta
      (una demora antes de patear, un descanso después de cada patada,
      menos fuerza y puntería) **el usuario la jugó: "se siente bien"**.
- [ ] Metegol: al cerrarla el sistema dice que no volvieron ~3,9 MB de
      PSRAM, con el asignador de la app en 0 KB (pedido en
      `HANDOFF-NUEVAS-APPS.md`). Hasta la 0.32.0 ese aviso contaba como
      de la app los 1,9 MB de las fotos del fondo (Hockey, Vuelos y Juegos
      de mesa lo daban también, sin perder nada): con la 0.32.0 hay que
      volver a mirarlo. Si sigue saliendo, son los 2 MB que no eran fotos.
- [ ] Metegol de a dos en la misma pantalla, y con joystick.
- [x] **Jugadas en la placa por el usuario** (2026-11-22, instaladas
      desde la Tienda): **Solitario**, una partida entera; **Juegos de
      mesa**, el cuatro en línea y una partida rápida de ajedrez. Sin
      caídas ni cuadros tardíos en lo que mostró la placa después.
- [ ] Sudoku y Bolsa: abrirlas en la placa (instaladas, sin probar;
      Vuelos ya se probó, más arriba). En Juegos de mesa, medir los fps
      del 3D y el tiempo del motor de ajedrez en el nivel más alto; las
      damas, el reversi, el ludo y el backgammon.
- [ ] Bolsa contra los servicios de verdad (en el simulador, sólo contra
      su servidor falso).

### Pendientes, en resumen

Sin probar en la placa (2026-10-07, firmware `2611062` en adelante):
- [ ] **CAS después de una actualización y dos apps de fondo** (2026-11-08).
      `52a367b` instalado el 2026-11-08: el reintento tampoco entró y la
      caché vieja no tenía a CAS. Medido: 14 MB libres y el bloque mayor de
      9,4 MB en todo el escaneo (9,2 MB en el inicio ya arrancada; 15 MB con
      una app al frente, sin la foto del bloqueo). Las fotos de fondo
      parten la PSRAM: el commit siguiente las suelta antes de reintentar.
      `f249946` instalado el 2026-11-08: soltó las fotos (libre 14,0 -> 15,9
      MB) y el bloque mayor siguió en 9,4 MB: no son las fotos. Lo que parte
      la PSRAM es otra cosa: `free -m` en la consola SSH y el registro del
      fallo dan ahora el mapa de bloques grandes. `8ac8459` instalado el
      2026-11-08: **CAS entró en el escaneo** (bloque mayor 7,2 MB, pero
      dos libres de 6,4 y 7,5 MB: uno para el archivo y otro para el
      código) y quedó en la caché. `free -m` en el inicio: los tres
      framebuffers (3 x 1800 KB) al principio, y las dos fotos de fondo
      (1824 KB cada una) en +7607 KB y +15815 KB, partiendo la PSRAM libre
      en 6,4 y 7,5 MB. Falta: que las fotos no queden en el medio.
      `fc39250` instalado el 2026-11-08: CAS falló al principio (bloque
      mayor 6,5 MB), se soltaron las fotos, el reintento entró (11 MB) y
      quedó en la caché: el respaldo anda. Pero las ranuras quedaron en
      +9,0 y +12,7 MB: las fotos se decodificaban durante el arranque y los
      búferes del decodificador dejaban huecos. El commit siguiente reserva
      las ranuras al empezar `aos_ui_init` y decodifica después del escaneo.
      **`88f5081` instalado el 2026-11-08: resuelto.** `free -m`: los
      framebuffers en +148 KB, las dos fotos en +5937 y +7761 KB, y la
      PSRAM libre en **un solo bloque de 14080 KB** (antes 6,4 + 7,5 MB).
      CAS entró a la primera en el escaneo (bloque mayor 14080 KB) y quedó
      en la caché. El escaneo empezó a los 3,0 s (antes 6,4 s; sin ver
      todavía si es por las fotos o por el Wi-Fi). Falta mirar a mano las
      fotos (inicio, bloqueo, acostada, álbum).
      **Fotos más chicas** (2026-11-08): el bloqueo a media
      resolución estirada, y la misma foto en inicio y bloqueo compartida.
      **`2d3c8de` instalado el 2026-11-08:** `free -m` con la foto del
      inicio en 1824 KB y la del bloqueo en 456 KB (fotos distintas), y la
      PSRAM libre en un bloque de **15425 KB** (antes 14080). CAS entró a
      la primera. Falta mirar a mano: `free -m` con las fotos en 1824 + 460 KB (o sólo 1824
      con la misma foto); el bloqueo se ve bien (algo más blando) parado y
      acostado; con la misma foto, el bloqueo un poco más oscuro que el
      inicio; cambiar una foto desde Fotos o Ajustes pasa de compartida a
      propia y al revés; el álbum sigue cambiando de foto.
      **Ranuras para las fotos** (2026-11-08): tras instalar,
      `free -m` tiene que mostrar las dos fotos al lado de los framebuffers
      y un solo bloque libre grande (~14 MB); la foto del inicio y la del
      bloqueo se ven como antes, también acostada y con un álbum en el
      bloqueo; bloquear con una app al frente muestra la foto al instante.
      Tras la OTA de `64fbdb0` CAS faltó en el inicio: el
      escaneo lo abrió con la PSRAM partida (`5553904 B of code: no PSRAM
      block`; el mínimo libre del arranque fue 7,6 MB). En la placa: tras la
      OTA, CAS en el inicio (o la línea `registered from an older cache
      record`), y las líneas `opening X | PSRAM: free ... largest ...` del
      escaneo para ver quién parte la PSRAM; abrir CAS. Con cuatro apps
      abiertas seguidas, la más vieja sin nada andando se cierra (`more than
      3 apps alive`). Mila y Monster Hop: el usuario dice que andaban mal
      por la PSRAM; falta ver cómo, con el registro.
- [x] **El buscador** (2026-11-08, `aos_search.c`). **Probado por el
      usuario el 2026-11-08:** "brillo" abrió Ajustes en Pantalla, "CAS"
      la app, un MP3 por su nombre lo abrió en Archivos; "bastante rápido
      todo", sin llegar a ver el "Buscando en la tarjeta…". Falta: una nota
      por su texto. **Instalado el
      2026-11-08:** `notas.so` nuevo (`NORESTART=1 install_apps.sh`), el
      firmware `68a67c9` por OTA e `install_lang.sh en de`; arrancó y se
      confirmó sin errores, Notas registrada, el idioma con 5828 cadenas. Probado
      en el simulador con ASan: el gesto lo abre; "comp" y "leche" hallan la
      nota Compras con su línea; "aju" la app Ajustes y `ajustes.txt`;
      "2*(3+4)" da 14; tocar "Wi-Fi" abre Ajustes en Wi-Fi, la nota abre
      Notas en ella, la carpeta abre Archivos ahí. En la placa (con el
      `notas.so` nuevo): el gesto sin pelearse con el cambio de página,
      cuánto tarda en recorrer la tarjeta de verdad, y en inglés.
- [ ] **Ojito en las contraseñas y borrar por palabras** (2026-11-08).
      **Instalado el 2026-11-08** (firmware `b7b774d`, por OTA): arrancó y
      se confirmó, sin errores. Probado en el simulador con ASan: el ojo en la contraseña
      de MQTT muestra y oculta; el borrar mantenido pasó de letras a
      palabras. En la placa: el ojo en la contraseña de la app SSH, de
      MQTT y del Wi-Fi; que al cerrar el teclado vuelva a ocultarse; que
      mostrada no se pueda copiar; el borrar mantenido.
- [x] **Copiar y pegar** (2026-11-08, `aos_textsel.c`). **Probado por el
      usuario el 2026-11-08: anda, también desde el portapapeles del
      portal.** **Instalado el
      2026-11-08** (firmware `6537d8a` por OTA, y `install_lang.sh en de`):
      arrancó y se confirmó, sin errores; el idioma pasó de 5817 a 5820
      cadenas; `GET /api/clip` responde.
      Probado en el simulador con ASan: doble toque selecciona la palabra
      y abre el globo; Copiar llega a `/api/clip`; mantener un campo vacío
      ofrece Pegar y pega; la barra agranda la selección y una tecla la
      reemplaza; `POST /api/clip {"paste":true}` escribe en el campo
      abierto. En la placa: lo mismo con el dedo, en SSH y en Módulos; un
      campo de contraseña no ofrece Copiar; Ctrl+C/V con un teclado USB;
      el recuadro Portapapeles de la página Pantalla del portal (también
      "Traer de la placa"); y el globo en inglés tras `install_lang.sh`.
- [x] **El teclado: ñ, acentos, mayúsculas y la barra como trackpad**
      (2026-11-08, `aos_keyboard.c`). **Instalado el 2026-11-08**
      (firmware `2b19dbc`, por OTA): arrancó y se confirmó, sin errores en
      el registro, 206 KB de RAM interna y 16 MB de PSRAM libres en un
      bloque. **Probado por el usuario el 2026-11-08: "me gusta".** Lo que
      se pidió probar, en la app
      SSH, Módulos (editar `modules.txt`) y un teclado de una app de la
      tarjeta (Impresoras, VNC): la ñ; mantener a, e, i, o, u, n, c, ?, !
      abre el globo y deslizar elige; un toque de la flecha da una
      mayúscula, dos toques la dejan fija (ABC); arrastrar la barra mueve
      el cursor, y en `modules.txt` también de línea; un toque de la barra
      escribe el espacio. Que ninguna app con teclado haya quedado rara.
- [ ] **Los juegos de la 0.24.0 en la placa** (2026-11-08, los `.so` del
      borrador de la release, firmware `68a67c9`). **Golf:** menú con 4,7 MB
      libres (antes 216 KB), el juego en 10,6 MB. **Turbo:** etapa 0
      cargada con 4,3 MB libres (antes 2,4). **Monster Hop:** el menú con su
      mapa; el nivel 1-1 carga (`level 0 ok in 693 ms, art 6180 KB`) pero
      deja **11 KB** de PSRAM: `worker: no memory for the split helper on
      core 1` en cada cuadro (un núcleo, 15 fps), y la captura y el SSH no
      responden mientras se juega; volviendo al inicio la memoria vuelve.
      **Con `ee576bb` (las fotos de fondo se sueltan detrás de un juego):**
      Monster Hop abre con 17,8 MB libres (16,0 antes; la foto del bloqueo
      es la misma del inicio, así que se suelta sólo una), el nivel 1-1
      carga en 0,9 s y corre en los dos núcleos a 22 fps (15 antes), sin
      el error del ayudante. Su caché de arte toma lo que haya (7,6 MB esta
      vez), así que la captura sigue sin salir durante el nivel. Al volver:
      `wallpaper photos back`, la foto del inicio en el mismo lugar
      (+5976 KB) y la PSRAM libre en 11,9 + 2,9 MB.
      Después de Monster Hop y Turbo el bloque libre mayor quedó en 8,8 y
      4,4 MB con 15 MB libres: lo que guardan las apps escondidas sigue
      partiendo la PSRAM (pendiente en `HANDOFF-SISTEMA.md`). Ideas: soltar
      las fotos de fondo detrás de un juego a pantalla completa (+2,3 MB) y
      que Monster Hop baje el arte de un nivel.
- [ ] **Mila y Monster Hop con la PSRAM en un bloque** (2026-11-08, firmware
      `88f5081`, abiertas por SSH con permiso del usuario). **Mila:** abre
      con 12 MB libres de corrido, pero `pack MISSING, 0 worlds`: en la
      tarjeta está sólo `mila_p4.pak` (7.500.000 B, la primera parte) y su
      índice llega a 16.914.956 B; faltan `mila_p4.pak.1` y `.2`
      (`apps/mila/build/`). No es la PSRAM. **Monster Hop:** el paquete
      abre, pero `map: the sheet did not load (PSRAM free 7913860 B)`: el
      menú queda sin el mapa de fondo. El mapa pide 2,4 MB comprimidos más
      5,9 MB descomprimidos a la vez (8,4 MB), con el juego ya ocupando
      ~9,2 MB en el menú: ~17,6 MB contra 14 libres. Es de presupuesto, no
      de fragmentación; se arregla en la app (decodificar el mapa por filas
      sin el bloque de 5,9 MB), o soltando las fotos de fondo detrás de un
      juego (+3,6 MB, justo).
      **Después, el mismo día:** subidas `mila_p4.pak.1` y `.2` (la primera
      parte de la tarjeta coincidía con `apps/mila/build/`): Mila abre sus
      5 mundos, la casita a 14-43 fps con 8,5 MB de PSRAM. Los 12 `.pak`
      de la tarjeta coinciden en tamaño con los de la Mac. Abiertas una
      por una (PSRAM libre con la app al frente, de 14 MB al abrir):
      Golf anda, el juego ocupa 11,5 MB y la PSRAM libre llegó a **216 KB**
      en el menú; Pinball anda, mínima de **214 KB**; Turbo anda (etapa 0
      cargada), 1,3 MB libres; Notas e Infrarrojo andan (quedaron
      escondidas, Infrarrojo con algo andando). Todas devuelven su PSRAM al
      cerrarse. Pero al volver al inicio, con Notas (196 KB) e Infrarrojo
      (293 KB) escondidas, la PSRAM quedó con 13 MB libres y el bloque
      mayor de **3,9 MB**: lo que guardan las apps escondidas cayó en el
      medio de lo que dejaron los juegos.
      **Los juegos, más livianos** (2026-11-08, sesión de apps, medido en
      el simulador; **sin instalar**). PSRAM del juego por encima del
      inicio, pico / quieto, antes y después; en el simulador cada pico se
      toma después de cada reserva grande, sin la ventana de la Mac:
      - **Monster Hop** (`03053be`): el mapa se descomprime por tramos
        (ventana de 256 KB) directo a su imagen, sin los 2,4 + 5,9 MB de
        antes. Cargarlo pide ~4 MB en vez de ~9,7 sobre lo que el juego ya
        tiene (6,1 MB medidos en la placa). Pico al abrir **16,3 → 13,8
        MB**; quieto en el menú 13,5 (igual). El mapa sale idéntico byte
        por byte y vuelve al salir de un nivel (`menus back ... map ok`).
      - **Golf** (`d16cc7c`): los dos búferes de la vista 3D a un cuarto
        de resolución (0,9 MB) se reservan sólo mientras se dibuja.
        Quieto (menú, mapa, vuelo) **12,3 → 11,4 MB**; pico al dibujar la
        vista 3D 12,3-12,4 → 12,1; al abrir con el menú dibujado de cero
        12,7 → 11,3. La imagen del menú que se guarda en la tarjeta es
        idéntica byte por byte. En la placa, de 15,4 MB: ~2,4 MB libres en
        el menú (eran 216 KB de 14) y ~1,7 MB durante cada vista 3D (una
        fracción de segundo por golpe).
      - **Turbo** (`d2a9926`): los sprites se descomprimen directo en sus
        planos de color y alfa (el fondo de la etapa, 1,9 MB, estaba dos
        veces), y el auto del jugador se pinta de a una vista (antes, las
        siete en crudo, 1,3 MB, al lado de las pintadas). Pico al abrir
        **16,1 → 14,6 MB**; quieto en el menú 14,4 (igual); el menú se ve
        igual pixel por pixel. En la placa, de 15,4 MB: ~2,6 MB libres en
        el menú y ya no baja de ahí al cargar. La carrera usa ~2,5 MB más
        que el menú (los autos del tráfico y el auto pintado), y eso no
        cambió.
      - **Pinball**: sin cambios. Mesa cargada 14,2 / 14,0 MB. No hay nada
        duplicado: el cuadro (1,8 MB, se copia al panel sólo lo que
        cambia) y su profundidad (1,5), la imagen de la mesa (1,5) y su
        profundidad (1,5), luces, blancos y paletas (~2,8) y el sonido
        (0,6) se usan en cada cuadro; las tarjetas del carrusel ya se
        sueltan antes de cargar la mesa. Bajarlo es profundidad de 8 bits
        o descomprimir en cada cuadro: calidad o fps. En la placa, ~1,5
        MB libres de 15,4.
      Falta en la placa, después de instalar `monsterhop`, `golf` y
      `turbo`: el mapa de Monster Hop en el menú (sin `the sheet did not
      load`); la línea `golf: menu ... psram free` del menú; una carrera
      de Turbo; y **un nivel de Monster Hop**: en el simulador un nivel
      ocupa ~19 MB con dos cuadros (arte 7,6 MB, el anillo del mundo 4,9 y
      los cuadros 3,6), más que los 15,4 MB libres. Si la placa dice
      `level N FAILED`, eso es lo próximo.
- [ ] **Cursor y campo activo** (2026-11-08, `aos_textfield.c`).
      **Instalado el 2026-11-08** (firmware `64fbdb0`, por OTA; arrancó y
      se confirmó, 212 KB de RAM interna libre). Falta que el usuario lo
      mire. En la placa: el cursor de acento titila en el editor de la
      app SSH y en el de `modules.txt` (Módulos, Puertos, Editar); el
      anillo marca el campo del teclado abierto, sigue al tocar el fondo y
      se va al cerrar el teclado; tocar el texto pone el cursor ahí. Que el
      cambio de color de acento en Ajustes los recolore.
- [ ] **App SSH (cliente)** (2026-11-07, `apps/ssh/README.md`).
      **2026-11-08:** el usuario entró a una Raspberry Pi de casa y corrió
      `htop` (la captura está en el README, `docs/img/app-ssh-htop.png`).
      Instalada
      el 2026-11-07 con el firmware `65c8642` (por OTA; la app necesita
      sus símbolos nuevos): la placa la carga y la registra. Falta todo lo
      de usarla, que hace el usuario contra su Mac y su Raspberry Pi: la
      huella la primera vez, la contraseña (en la Mac por
      keyboard-interactive), el candado que instala la clave y entrar
      después sin contraseña, `vim`/`htop`, el teclado USB, girar la
      pantalla con una sesión abierta.
- [ ] **SSH** (2026-11-07, `docs/SSH.md`). **Instalado el 2026-11-07**
      (firmware `e88852f`, por OTA): el usuario entró desde la Mac por la
      red de casa (abierta, sin contraseña), la huella la mostró ssh, `ls`
      en columnas, y lo probó a mano: "genial". Falta lo de abajo con
      números. En la placa: prenderlo en Ajustes, Portal web; `ssh p4os.local` desde
      la Mac (la huella que muestra ssh tiene que ser la de Ajustes); `ls`,
      `top`, `log -f`, `free` (la RAM interna libre no debería moverse con
      una sesión abierta); `ssh p4os.local cat /apps/<algo>.pak | shasum`
      contra el archivo, y cuánto tarda; con contraseña y "también en casa",
      la contraseña y una clave nueva aprobada en la pantalla (y que no
      aparezca con la placa bloqueada hasta desbloquearla); quitar la
      clave en Ajustes corta la sesión; apagar SSH deja de escuchar.
- [x] **BLE** (`apps/ble`, docs/BLUETOOTH.md "The apps' scanner"). **Instalada
      el 2026-10-07** (firmware `0973f16`, por OTA). Medido: escanea (10-12
      equipos reales, ~9 paquetes/s al 30 %, ~16 al 100 %, ninguno perdido);
      el Wi-Fi sigue arriba sin pérdidas y baja de ~0,9 a ~0,7-0,8 MB/s al
      100 %; la RAM interna libre no se movió (217 → 216 KB). La primera OTA
      entró en pánico al sincronizar el Bluetooth (mutex sin crear) y volvió
      sola a la imagen anterior; arreglado. El iPhone se conectó con el
      escaneo andando (notificaciones y música bien). La Mac no reconectaba
      (nunca pidió la conexión, ya pasaba antes de BLE): olvidada y emparejada
      de nuevo, anduvo, y después de reiniciar la placa volvieron solos los
      dos. Su nombre trae un apóstrofo tipográfico que salía como rectángulo:
      fuentes ampliadas (`b57fe6d`). Cinco minutos al 100 % con los dos
      conectados y una descarga de 9 MB en el medio (0,74 MB/s): ningún
      enlace caído, 11-17 paquetes/s, 3300 paquetes sin perder ninguno; el
      ping es igual con y sin escaneo (lo que varía es la red). GATT como
      tercera conexión, con el iPhone y la Mac conectados (2026-10-10, a
      pedido del usuario): un radar HLK-LD2410 (puente serie listado y
      tramas tras el comando de permiso, también desde el portal) y el
      Xiaomi de fábrica, 10 de 10 a 15-30 ms (con el intervalo por defecto
      fallaban 4 de 6). Activación del Xiaomi desde la placa (2026-10-11,
      a pedido del usuario, firmware `2817c6d`): registro aceptado en ~5 s
      (identificación, intercambio de claves, confirmación), la clave nueva
      quedó en `ble/claves.txt` y los paquetes siguientes se descifran con
      ella (18,1 °C, 58 %). Su 0x0010 y su 0x0019 son de escritura sin
      respuesta.

Hecho entre el 2026-10-04 y el 2026-10-05 (0.9.0):
- [x] **Host USB** (docs/USB.md): los dos puertos a la vez (21/23 y 25/27)
      con la copia propia de la librería host (`components/usb`); probados
      en la placa un pendrive (lectura 7,4 MB/s, escritura), teclado (también
      en Notas), mouse, joystick, hub, webcam C270 en Cámaras, placa de
      audio (salida y micrófono), y por serie CH340, CP2102, FTDI, un
      Arduino Leonardo (serie + teclado) y una Pico (programada con su .uf2
      desde la placa, REPL de MicroPython). El detalle de cada uno, abajo en
      **USB**. Sin probar: MIDI con un aparato real.
- [x] **Joystick en todos los juegos** (2026-10-05, 0.9.1,
      `docs/GAMEPAD.md`): los 22 juegos y Atrapa (Lua) probados en la placa
      con el joystick genérico (cruceta como ejes, sin hat), todos bien.
      Turbo giraba de golpe porque tomaba la cruceta por palanca a fondo
      (arreglado en aos_pad.h). Sin probar: las partidas entre dos placas
      (carrera de Monster Hop, visitas de Mila, Truco de a dos).
- [x] **Programador por el host USB** (2026-10-05, para la 0.9.2): un
      ESP32 de desarrollo con CP2102 en `usb0` entra solo en modo de
      descarga por RTS/DTR; detectado en 0,8 s y grabado con
      `tools/usb_test/hola_esp32` (200 KB a 460800, MD5 bien, 6,6 s). La
      Terminal en `usb0` leyó los "Hola mundo" y le mandó texto (volvió
      "Recibido"). Y un ESP32-C3 por su USB-Serial-JTAG (otra secuencia de
      DTR/RTS): detectado en 0,5 s, grabado en 1,5 s, leído en la Terminal.
      Su firmware viejo se reiniciaba cada 2,7 s: el Programador espera
      hasta 3 s a que el puerto vuelva.
- [x] **RF con la RTL-SDR** (2026-10-06, `docs/plan/RF.md`): en 25/27, a
      2,048 y 2,4 Msps (4,1 y 4,8 MB/s) sin muestras perdidas, 25 cuadros/s
      con 25-35 % de CPU; desenchufada y vuelta a enchufar con la app
      abierta, vuelve sola. Sin probar: 21/23 (Full Speed).
- [x] **RF: la página del portal** (2026-10-07, `http://p4os.local/#rf`): el
      canal en vivo anda en la placa (espectro cada ~80 ms, estado, órdenes);
      el usuario la abrió: "se ve bien". Volumen y silenciar agregados el
      2026-10-07 (sin mirar todavía en el navegador).
- [ ] **Datalog** (2026-10-18, `apps/datalog/README.md`). **Probada en la
      placa el 2026-10-18:** dos líneas hechas con el formulario por toques
      del portal, el MAX6675 (25 °C) y el DS18B20 (23,9 °C) cada 10 s; los
      CSV de `/datalog` crecen con otra app al frente; una alarma alta de
      24 °C (con sonido) salió encima del Reloj y del inicio, y su nota en
      el CSV al empezar, mientras dura y al terminar; editar `datalog.txt`
      por el portal la recarga sola; reiniciada con el registro andando,
      arrancó oculta ("started hidden") y siguió anotando; pausar y
      reanudar por `/api/live` la saca y la pone en la lista de arranque.
      Ocupa 262 KB de PSRAM y ~3 KB de RAM interna. Arreglado en la placa:
      los textos salían en castellano con otra app al frente (ahora lee su
      propio catálogo). Falta: la salida GPIO de una alarma con un LED o un
      relé, la página `#datalog` abierta en un navegador contra la placa
      (en el simulador anda; en la placa se probaron sus pedidos), un
      ADS1115 y una entrada digital reales. Quedan en la tarjeta las dos
      líneas de prueba, en pausa.
- [ ] **RF: datos de 433 MHz y guardar** (2026-10-07): el modo Datos corre en la
      placa (16 % del hilo de la radio). **Un control copiador (EV1527, dos
      códigos, dos botones cada uno) y uno de fábrica (EV1527, cuatro botones)
      probados el 2026-10-07:** al
      principio salían códigos cortados (el piso de ruido del detector);
      arreglado con una grabación I/Q de la placa y vuelto a probar: los
      ocho botones en su línea, 18-20 dB, sin basura (el de fábrica es de
      código fijo, no variable). Grabar la señal (I/Q) y bajarla por el
      portal, probado; las grabaciones quedan en la tarjeta para pruebas.
      Nunca anotar los códigos de los controles del usuario en el repo:
      abren su portón. Falta: un sensor de temperatura, la captura de
      pantalla, grabar audio y reproducir.
- [ ] **RF: escuchar** (2026-10-07, `apps/rf/README.md`): FM, AM y FM
      angosta medidas en la placa (CPU 36-40 % del núcleo 0 a 240 k, el
      piloto estéreo de una FM real a 36-43 dB). **FM oída por el usuario
      el 2026-10-07: se escucha bien.** AM y FM angosta probadas el
      2026-10-07 sin tráfico que valga (antena adentro, con lluvia): en
      121,9 se abrió el silenciador una vez, 1 s a 8 dB; en 156,8 nada en
      2,5 min; en 121,6 hay una portadora fija de ~50 kHz de ancho, de la
      casa o de la placa (no sigue a la sintonía). Falta: AM y FM angosta
      con tráfico fuerte (antena afuera, o un handy a varios metros y en
      baja potencia: de cerca puede quemar la entrada del R820T y la placa
      se reinició con uno cerca, sin volcado: sospecha de RF en los cables
      del host USB), y que siga sonando bloqueada y con otra app adelante.
- [x] **Apps del taller** (los cableados en `docs/img/bench-*.svg`, que arma
      `tools/bench_diagrams.py`: PWM, IR, tira WS2812B y 24LC;
      instaladas el 2026-10-05, probadas en la placa; el CAN con
      transceptores, recién el 2026-11-07, más abajo): EEPROM con una 24LC256 en i2c.ext (pines 15/17,
      pull-ups de 4,7 kΩ): detectada en 0x50 y el tamaño medido
      escribiendo da 24LC256 (2026-10-05); leída entera y guardada como
      versión, editada, escrita y verificada, restaurada a la original y
      vuelta a escribir: los CRC32/MD5 de las versiones coinciden con los
      archivos medidos en la Mac (original y restaurada 1B43EABD, la
      editada 39CE0FF3); PWM con LEDs (**anduvo
      el 2026-10-05**: un LED en GPIO28, a mano, rampa, respirar y estrobo)
      y un servo (**anduvo el 2026-10-05**, cableado como
      `docs/img/bench-pwm.svg`: tres frecuencias a la vez, 998 Hz, 5 kHz y
      50 Hz, más el nivel analógico en GPIO30, 1,34 V pedido y 1,313 V
      medidos con tester; el servo en GPIO32: los dos extremos de
      500 a 2500 us y el barrido; al apagar el canal se movía solo porque el
      pin quedaba con el pull-up, arreglado: el pin suelto queda tirado al
      nivel de apagado); Infrarrojo con receptor y emisor (**mandar anduvo
      el 2026-10-05**: receptor en GPIO5, LED IR con transistor en GPIO31,
      un código del monitor mandado, NEC a 38 kHz; cambiar los pines
      colgaba la placa, arreglado: el esquema de Cableado le pasaba a LVGL
      un texto de la pila sin `text_local`; aprender anduvo: un botón del
      control del monitor quedó como Samsung, dirección 0x0707, comando 7,
      y se volvió a mandar, y el monitor subió el volumen; con la base de
      SmartIR, "subir volumen" desde el listado también anduvo); CAN, la
      autoprueba en un pin (el bus con transceptores, más abajo);
      Visor VNC contra una computadora (**anduvo el 2026-10-05** con una
      MacBook Air y dos monitores, Compartir pantalla con contraseña VNC,
      RFB 3.889, ZRLE: login escrito con la burbuja del teclado, mouse y
      teclado andando, 60 eventos de mouse y 40 de teclado en el registro.
      La Mac manda los dos monitores como una sola pantalla de 4860x2316 y
      no dice dónde está cada uno; el botón de monitor ofrece la lista del
      servidor si la manda y "Marcar con el dedo". Adivinar los monitores
      por el negro entre ellos cortó el escritorio real en 8 y se sacó.
      Una trampa que parece un fallo: con la pantalla de bloqueo, la Mac
      apaga la pantalla al minuto y sigue mandando la última imagen, así
      que los toques parecen no hacer nada; una tecla la despierta);
      Dibujo con el dedo y el mouse USB (**probado por el usuario en la
      placa, funciona bien**, confirmado el 2026-10-09).
- [x] CAN con dos transceptores SN65HVD230 entre la placa y otro nodo
      (**anduvo el 2026-11-07**): la P4 y un ESP32 DevKit que hace de auto
      (`tools/can_test/auto_esp32`), cableados como
      `docs/img/bench-can.svg`, 60,3 Ω entre CANH y CANL. A 500 kbit/s en
      Normal, unas 162 tramas por segundo (4 % del bus), sin errores ni
      pérdidas en 25 000 tramas; Por id y Señales con las RPM y las
      temperaturas del auto (fotos en `apps/can/README.md`). En el camino:
      la P4 sola en Normal queda en *passive* con el TEC en 128, como dice
      la norma; la autoprueba con TX y RX en dos pines prueba los cables y
      el transceptor (así aparecieron dos cables mal puestos); el ESP32 con
      la P4 en Solo escucha llegó a bus off sólo con errores de ACK.
- [ ] CAN, lo que queda del bus de verdad (cuando haga falta): la pestaña
      OBD contra el auto del ESP32 grabado con el firmware de `9471b0b`
      (dos unidades, 18 PIDs) y contra un auto de verdad (sólo leer); el
      bus off y su recuperación con fallas a propósito (CANL suelto, sin
      terminación, velocidades distintas: el ESP32 cambia con 1/2/5/m);
      la carga medida contra el Rigol; un bus cargado (el driver encola
      64 tramas); cuánto tarda en leerse un `.dbc` grande de la tarjeta; y
      grabar y abrir el CSV en SavvyCAN.
- [x] **La noche del 2026-11-09: RS485, DMX y Luces nuevos** (**anduvo en
      la placa el 2026-11-09 a la mañana**, con el OK del usuario: OTA
      confirmada, las tres apps y los idiomas, el ESP32 grabado por `usb0`
      y verificado). Lo probado:
      - **RDM** con los módulos automáticos: la búsqueda encontró al ESP32
        (UID 7FF0:E90AEBA8, "Tira del banco", canales 1-24) con 0
        respuestas malas; Identificar on y off; la dirección a 25 y de
        vuelta a 1 (el ESP32 pasó a leer 25-27). El DMX siguió a 40
        paquetes/s con 0 malos mientras tanto.
      - **Nodo Art-Net:** desde la Mac a la IP de la placa, universo 0, 35
        paquetes/s por Wi-Fi; el arcoíris de la Mac llegó a la tira del
        ESP32 por RS485.
      - **Buscar velocidad** con el ESP32 en 19200 8E1: 8E1 limpio y
        primero; 8N1 con 3 bytes errados, 8O1 con 7, 8N2 con 3.
      - **Pasarela** en el puerto 502: desde la Mac, lecturas del variador
        del ESP32, una escritura releída, 0B para las unidades 2 y 9.
      - **Luces con Art-Net** a la IP de la Mac, base 7: llegó el universo
        7, ~40 paquetes/s.
      - Visto en el camino y arreglado: en inglés, el texto del nodo
        ("Receive from the network and send it out as DMX") empujaba el
        interruptor fuera de la pantalla; ahora el texto se parte en dos
        líneas (lo mismo en Luces y en la pasarela de Modbus).
      Falta: sACN y el ArtPoll desde una consola de verdad, el esclavo por
      TCP en la placa, el importador de YAML y los perfiles nuevos en la
      página, el RDM contra un aparato comercial. Lo pedido era, en orden:
      1. Firmware nuevo por OTA (`tools/ota.sh`): `aos_io_uart_errors`,
         `aos_io_dmx_rdm`, `aos_hal_tcp_listen`/`accept`,
         `aos_hal_udp_*`. Las apps nuevas usan esos símbolos: sin el
         firmware no cargan.
      2. Las apps `modbus`, `dmx` y `luces` y los idiomas en/de
         (`tools/install_apps.sh p4os.local modbus dmx luces`,
         `tools/install_lang.sh p4os.local en de`).
      3. El ESP32 del banco con RDM (`tools/rs485_test/esp32/build`, por
         el Programador de la P4 por `usb0`, como la otra vez).
      A probar:
      - **RDM:** el ESP32 en el rol de luz, la app DMX en la pestaña RDM:
        Buscar lo encuentra (UID 7FF0 y el final de su MAC), Identificar
        hace parpadear la tira en blanco, una dirección nueva corre los
        pixeles. Medir si la respuesta llega a tiempo con los módulos
        automáticos (el ESP32 contesta 200 µs después del pedido).
      - **Nodo Art-Net:** la pestaña Red en Art-Net universo 0; desde la
        Mac, un emisor Art-Net a la IP de la placa (o Luces en el
        simulador con Art-Net a esa IP): la tira del ESP32 sigue lo que
        llega. sACN igual, por multicast.
      - **Luces con Art-Net:** a la IP de la Mac (no a toda la red: puede
        haber equipos del usuario), escuchado con un receptor UDP.
      - **Modbus:** Buscar velocidad con el ESP32 en 19200 8E1 (ahora tiene
        que marcar 8E1 limpio); el monitor contando errores de línea con el
        ESP32 en otro formato; la pasarela en el puerto 502 con un cliente
        Modbus TCP desde la Mac pidiendo al ESP32 esclavo; el esclavo por
        TCP; los dos perfiles nuevos y el importador de YAML en la página.
- [x] **DMX con el ESP32 de `tools/rs485_test`** (**anduvo el 2026-11-09**
      con los módulos automáticos: 40 paquetes/s en las dos direcciones,
      512 canales, 0 malos, BREAK medido 176-177 µs; el MAB sale de 33-50
      µs aunque se pidan 16, dentro de norma; `apps/dmx/README.md`). La
      tira con el arcoíris de la Consola anduvo (foto en
      `docs/img/bench-dmx-photo.jpg`). Falta Aparato con el ESP32 de
      consola, el Rigol, y paquetes malos mientras se escribe la flash.
- [x] **Luces con la tira del ESP32** (`apps/luces`, 2026-11-09; **anduvo**
      con las escenas de muestra en `uart.a`, video en
      `docs/img/luces-strip.gif`). Falta: el
      tap, Blackout y master con la tira, la página del portal desde el
      celular, y la salida con la app en segundo plano. Lo pedido: el
      primer show son los 8 pixeles RGB en 1-24 y un PAR en 25. A probar:
      elegir pixeles y darles color, efectos, dos escenas y la secuencia
      con tap, Blackout y master; lo mismo desde la página del portal en
      el celular; y que siga saliendo con la app en segundo plano.
      El primer intento (2026-11-09): la secuencia no cambiaba nada porque
      había una sola escena, oscura, y la salida estaba en `uart.b` (el
      banco está en `uart.a`). Desde entonces: "Escenas de muestra", un
      aviso con menos de dos escenas, y los modos de prueba Recorrido,
      Colores y Respirar.
      Lo pedido antes: Firmware nuevo (`aos_io_dmx_*`), `dmx.so`, y el ESP32
      con los roles DMX y la tira de 8 WS2812B en IO18. A probar: si los
      módulos automáticos andan a 250 000 baudios con el BREAK (si no, uno
      con DE); la Consola de la P4 contra el ESP32 de luz (el arcoíris en
      la tira, el recorrido pixel por pixel); el ESP32 de consola contra
      Analizador (40 paquetes/s, 512 canales, BREAK ~176 µs y MAB ~16 µs
      medidos) y Aparato; los BREAK y MAB que mide cada lado contra el
      Rigol; paquetes malos mientras se escribe la flash.
- [x] **RS485 y Modbus con el ESP32 de `tools/rs485_test`** (**anduvo el
      2026-11-09**, foto y detalle en `apps/modbus/README.md`, "On the
      board"): maestro con el perfil del variador (Marcha desde la placa,
      14 ms de demora), las fallas del ESP32 en cada punto, 08/17/43,
      Buscar velocidad (la velocidad sí, el formato no: la paridad no se
      ve en la respuesta), la P4 de esclava con cada falla vista del otro
      lado, y el monitor. Queda: instalar el `modbus.so` con el rótulo
      "sin respuesta" que se borra al leer bien (ya compilado), Equipos con
      la Riden, y la página del portal en la placa. Visto en el camino, del
      portal y no de la app: después de un `GET /api/serial/lines` los
      `POST /api/touch` se pierden un rato (los toques de verdad no se
      probaron así); y desde la Mac `p4os.local` tarda 5 s en resolver por
      IPv6 (`curl -4` contesta en 30 ms). Lo pedido antes: Cableado como
      `docs/img/bench-rs485.svg`: la P4 en `uart.a` (TX 30, RX 31, DE 29) y
      el ESP32 en IO17/IO4, dos módulos automáticos "RS485 to TTL" (sin DE,
      con su 120 Ω) alimentados con 3,3 V (60 Ω entre A y B con todo
      apagado); TX a TXD y RX a RXD, o al revés si el LED TXD no parpadea. Hace falta el
      firmware nuevo (sin la Modbus integrada, y el RS485 que entrega a 3
      caracteres) y las apps `modbus` y `equipos` instaladas. A probar:
      que el módulo automático dé vuelta la línea a tiempo a cada
      velocidad (el ESP32 esclavo contesta a Maestro, de 1200 a 115200);
      Buscar unidades y Buscar velocidad (cambiando la del ESP32 con `b` y
      `f`); `05 Coil` 0 encendida y `04 Input` en vivo (la velocidad sube
      por la rampa); las cuatro fallas del ESP32 (`x`) en las cuentas y en
      Tráfico; el ESP32 de maestro contra Esclavo, con cada falla de la
      app vista del otro lado; Monitor con el ESP32 de maestro; las
      demoras que muestra Tráfico contra el Rigol; A y B invertidos (nadie
      contesta, nada se rompe); sin terminación a 115200. Y que Equipos
      siga hablando con la Riden y que el Banco la siga viendo. **Perfiles**:
      `variador-esp32.csv` en Maestro contra el ESP32 esclavo (la marcha
      con un toque en "Marcha", la velocidad subiendo), el multisensor en
      Esclavo con el ESP32 de maestro, y la página Modbus del portal
      (editar, subir, bajar, "Usar en la placa", la columna en vivo).
- [x] Red, pestaña Wi-Fi fluida (2026-10-06, `5362893`): los gráficos de
      canales y el nivel en vivo se dibujaban en cada cuadro del scroll;
      ahora se pintan una vez en una imagen en PSRAM cuando cambian los
      datos. Probado por el usuario en la placa: el scroll va fluido
      también sobre los gráficos. 5 y 6 GHz no: el ESP32-C6 es sólo 2,4 GHz.
- [x] El cuelgue del primer arranque tras algunas OTA (resuelto el
      2026-10-06): no era de las OTA, era de cualquier arranque (~1 de cada
      18), y sólo se veía en una OTA porque la vuelta atrás lo delataba. El
      cargador de apps sincronizaba TODA la caché con la ROM después de
      cada `.so` mientras el otro núcleo dibujaba la pantalla de arranque, y
      a veces rompía datos de la PSRAM durante el escaneo de apps. Medido
      con `tools/boot_loop.sh`: 4 caídas en 70 reinicios antes, 0 en 80
      después (sincronizando por rango sólo el bloque del módulo), y 0 en
      27 con la imagen de producción. Detalle en `docs/MEMORY.md`.
- [x] Apps en segundo plano (2026-10-08): al salir, una app con KEEP se
      cierra si ocupa 1 MB de PSRAM o más y no tiene nada andando (Ajustes,
      Desarrollador). Medido en la placa: Fotos 2,1 MB, Pixel 2,0 MB y
      Dibujo 1,7 MB se cierran; Radio 490 KB, Notas 343 KB, Música 156 KB,
      CAN 154 KB y las chicas se quedan. Los juegos no tienen KEEP (ya se
      cerraban) y Gemas, Mila, Monster Hop y Turbo devuelven toda su PSRAM.
      PSRAM libre en el inicio: ~17 MB. Falta ver en la placa una app
      "ocupada" (PWM con un canal prendido, RF sonando, VNC conectado: este
      último probado en el simulador).
- [x] Volcado de cuelgue (2026-10-08): pánico de prueba
      (`POST /api/coredump/test`), el volcado dice tarea, pc, sha de 16 y
      versión, `coredump.sh` lo decodifica hasta `panic_later` con su ELF y
      se niega sin él.
- [x] Escanear Wi-Fi lejos de casa (2026-10-09): en una convención la app
      Red no encontraba ninguna red (la estación reintentando conectarse a
      la red guardada y el IDF negándose a escanear). Arreglado tomando
      prestada la radio como en AmoledOS. Probado con una red guardada que
      no existe (`POST /api/wifi` desde la Mac): escanea ("funciona muy
      bien", el usuario en la pantalla), y conectada sigue escaneando bien.
- [x] Lejos de casa la placa se reiniciaba cada minuto (2026-10-09, visto
      por el cable): el vigilante de red decía siempre "try 1 of 2" porque
      su contador quedaba en la caché y se perdía al reiniciar (igual el de
      cuelgues y el del enlace del C6). Ahora se escribe a PSRAM, y sin red
      por un motivo claro (201 no está, 15/202/204 contraseña) no reinicia:
      "no restart" en el registro, un solo arranque.
- [x] Caché del escaneo de apps (2026-10-12, firmware con el caché por
      OTA): el primer arranque abre las 44 `.so` (2643 ms) y escribe
      `/data/apps.cache`; el siguiente sólo abre `lua.so` (503 ms). Los
      íconos AIC llegan del caché (48 apps con ícono), y una app del caché
      abre y cierra bien (Gemas, CAS).
- [x] Rotar con CAS abierta (2026-10-12, pedido de la sesión de CAS):
      el cargador no pasaba `resize()`, así que la app se destruía y se
      volvía a crear sin recargar la `.so`, y CAS se niega a arrancar el
      motor dos veces en la misma carga. Arreglado: rotando, no hay "arena
      freed" ni corte de `/api/screen.bmp` (10 de 10). La pantalla de
      bloqueo no la pone la rotación: la placa arranca bloqueada y
      `/api/open` abre la app debajo (capturas de antes y después). Con el
      bloqueo apagado por el usuario: CAS girada de vertical a horizontal
      y de vuelta, rearmada por su `resize()` sin cerrarse.
- [x] Dos apps de un mismo módulo (2026-10-13, pedido URGENTE de la sesión
      de Python): pasar de una app de Python a otra reiniciaba la placa (el
      `dlopen` del cargador devuelve el mismo módulo sin contar y el
      `dlclose` lo descargaba). Arreglado (`module_release`): cinco apps de
      Python y tres guiones de Lua seguidos sin pasar por el inicio, sin
      reinicio, con "stays loaded" en cada salto. `f.flush()` de Python llega
      a la tarjeta con el `fsync` del firmware. La consola de Python en
      segundo plano no alcanza con el arreglo: las apps comparten un
      intérprete y una app abierta en el medio lo reinicia (probado: la
      consola vuelve muda); queda para la sesión de Python.
- [x] Programador con ESP32-P4 (2026-10-15): una P4-Nano v3.1 (CH343
      por USB) con ESPHome, 254 s a 115200, y el gateway Modbus v1.3 a
      460800 en 30 s; los mensajes del Programador en inglés.
- [x] Portal web en inglés (2026-10-15): el portal, las 22 páginas de las
      apps y los mensajes de la API siguen el idioma de la placa; revisado
      en el simulador (38 páginas) y probado por el usuario en la placa
      ("anda bien").
- [x] Destellos celestes del panel (2026-10-16): Duke a 640x400 los daba
      varias veces por minuto. Medido en la placa: ni un underrun del puente,
      la prioridad del bus no cambiaba nada; cada refresco atrasado venía
      30-37 ms después de un disparo del task watchdog (IDLE0 sin correr).
      Sin vigilar IDLE0 y con porch vertical 120: 640x400 y 640x480 sin
      ninguno, y el usuario sin ver destellos (docs/MEMORY.md).
- [x] Emulador (2026-10-17): GBA con el recompilador a 59,7 fps (5-7 ms por
      cuadro) sin las instrucciones que el rev 1.3 no tiene; Metal Slug a
      59 fps (13-17 ms, 98-99 % de la caché de sprites); los .zip del
      usuario en la biblioteca; las catorce consolas en once módulos.
- [x] Táctil con cinco dedos (2026-10-17, ddc159c): la cruceta con B (y con
      R) a la vez en el emulador; antes un dedo quieto al lado de otro no
      contaba nunca.
- [x] Pinball 3D (2026-10-17): seis mesas, cada una con su rampa, sus
      juguetes y su modo de video; jugado por el usuario ("me gusta").
      Medido del registro: 68-70 fps (3-6 ms por cuadro) en Zombis y
      Piratas; Casino 62 fps de mediana con bajones a 38-45 mientras gira la
      ruleta. La primera versión se quedaba sin PSRAM (una paleta sin
      dibujar y después colgado): arreglado cargando sólo en PSRAM y
      liberando las tarjetas del carrusel antes de la mesa.
- [x] Bastión (2026-11-20, `ff2fee1`, firmware v0.27.0-10): instalada con
      `install_apps.sh` (35,9 MB entre el `.so` y sus doce packs, 2 min) y
      registrada sin errores. El primer sector del primer mundo jugado
      entero por los toques del portal (ocho oleadas, 312 bajas, tres
      estrellas): **62,5 fps** fijos con page flipping, 3-4 ms de trabajo
      por cuadro entre oleadas y 8,4 ms con 43 aliens y nueve torres
      (280 mosaicos, 184 cosas en la lista); 9,1 MB de PSRAM con las cuatro
      torres del comienzo, 8,2 MB libres durante la batalla y 208 KB de RAM
      interna. La interfaz en inglés, el guardado y el paso de sector, bien.
- [x] Sin Wi-Fi después de un reinicio por software (visto otra vez el
      2026-10-06, 1 vez en ~140 reinicios seguidos): la interfaz anda, el
      C6 no levanta la red, y no lo arreglan ni apagar y prender el Wi-Fi
      ni los dos reinicios del vigilante de red; el botón de reset (que
      corta la alimentación) sí, al instante. Desde ahora el registro se
      guarda en `/sdcard/logs/sin-red-N.txt` antes de reintentar: la
      próxima vez, leerlo de la tarjeta. **Hay tres, del 2026-10-09**
      (`sin-red-1.txt` a `-3.txt`, ~21 KB cada uno), sin leer todavía.
      **Cerrado el 2026-12-22**: arreglado en cuatro pasos, y desde el
      último no volvió a pasar (el usuario; tampoco hay más `sin-red` en la
      tarjeta): la microSD se desmonta antes de reiniciar (`b5a57479`,
      2026-11-24), la tarjeta a 20 MHz (`e701299d`), la interrupción del
      SDIO del C6 esperada en tandas de 100 ms (`eda10a78`, 2026-12-08) y
      el arranque del Wi-Fi que espera a que el sistema termine de levantar
      (`6cadb019`, 2026-12-08).

Hecho el 2026-10-04 (0.7.0):
- [x] Bluetooth con el iPhone 15 Pro Max: aparece en Ajustes del iPhone
      (anuncia HID), empareja por comparación de números, notificaciones en
      avisos y bloqueo, batería y hora del teléfono.
- [x] Emojis en color (paquete Noto en /fonts/emoji.pak): avisos, centro de
      notificaciones y bloqueo, vistos por el usuario.
- [x] Modo Teclado Bluetooth con una MacBook Air y el iPhone a la vez: texto
      de 72 caracteres, subir volumen, trackpad del Macro pad (dice BLE).
      Los dos se reconectan solos después de reiniciar el Bluetooth.
- [x] Seguridad del portal (2026-10-04, docs/SECURITY.md): rechazo de
      pedidos de otros sitios y de otros nombres, redes de confianza,
      contraseña con sesión y «Cerrar sesión» (probados por el usuario).
- [x] HTTPS con la autoridad propia (2026-10-04): instalada como confiable
      en la Mac (llavero Sistema, `security add-trusted-cert -d -r
      trustRoot`), candado en Chrome visto por el usuario. Las páginas de
      las apps cargan por HTTPS (conexiones que esperan lugar, sesiones TLS
      reanudadas). Falta el iPhone.
      Trampas: el doble clic al .cer puede dar -25294 (no encuentra el
      llavero) o dejarlo importado sin confianza; `security dump-trust-settings
      -d` y `security verify-cert -p ssl -s p4os.local` dicen la verdad.
- [x] Páginas de Grabadora, Clima y Cotizaciones (2026-10-04, después de la
      0.8.0) y rangos en `/api/fs/get`: probadas en la placa por el
      usuario, con las apps abiertas.
- [x] Ajustes, Desarrollador (2026-10-04): toques y fps encima de todo, el
      nivel del registro, los ajustes de dibujo de `/api/tune` con su vuelta
      a fábrica, y reiniciar en modo seguro sin BOOT. Probados en la placa
      por el usuario los toques, los fps y el modo seguro pedido.
- [x] La música del iPhone (AMS) y las acciones de las notificaciones desde
      la interfaz (2026-10-04): centro de control, bloqueo, botones en el
      centro de notificaciones y pantalla de llamada entrante. Probado por el
      usuario con el iPhone: la música, una llamada atendida y una
      rechazada, y «Borrar en el teléfono» en un WhatsApp.
- [x] Páginas del portal enchufables (docs/PORTAL-PAGES.md): la de
      hello_app sale de /web de la tarjeta y aparece en el menú, probada por
      el usuario; una rota no tumba el portal (probado en el simulador).
- [x] Mudadas a sus apps las páginas que vivían en el firmware: Notas,
      Pixel Art, Lua, Mapas y el Visor 3D (`app.js` de 5300 a 2565 líneas).
      Revisadas una por una en el simulador; en la placa cargan de /web.
- [x] Páginas nuevas de Radio (`/api/radio`, las nueve teclas, buscar y
      arrastrar) y Cámaras (`/cameras.txt` con vista previa), desde sus apps
      (2026-10-04). Radio probada en la placa por el usuario: emisoras
      nuevas en las teclas. Cámaras, sólo en el simulador con la cámara
      falsa.
- [x] Red guarda cada barrido en `/redes` (NDJSON, los 40 últimos) y el
      portal tiene la página Red: lanzar un barrido (`/api/net`), ver los
      guardados, cambios contra el anterior, gráfico de canales, CSV.
      Barrido real en la placa hecho por el usuario (2026-10-04): anda.
- [x] Las MAC en el barrido (tabla ARP leída tanda por tanda) y los equipos
      «sólo ARP»: vistas en la placa por el usuario (2026-10-04), con el
      fabricante de `/redes/oui.txt` (40.033 OUI, sacados del `manuf` de
      Wireshark porque la IEEE rechaza la descarga automática).

Hecho el 2026-10-03:
- [x] esp_hosted 3.0.9 en el P4 con el C6 de fábrica: Wi-Fi, AP (probado
      desde el celular), portal, OTA y el vigilante del enlace andan.
- [x] Respaldo de los 4 MB del C6 por J7 (pinzas, 115200) y el C6 actualizado
      a 3.0.9 desde el P4. También 3.0.9 → 2.12.13 → 3.0.9 y la vuelta al de
      fábrica con la app sacada del respaldo, todo sin cables.
- [x] Caudal: 32 buffers TX del C6 (desde el P4) o la bajada cae a 0,4 MB/s;
      con 32, 0,8–1,3 MB/s, igual que el de fábrica (docs/C6.md).
- [ ] La consola del C6 por J7 no mostró nada después de sacar el puente de
      IO9 (¿se movió la pinza del TX?). Sirve para el próximo corte.
- [x] Vigilante del enlace con el C6: tres consultas al C6 sin respuesta (o una
      trabada más de 20 s) vuelcan las tareas al registro y reinician. Probado
      en la placa con `POST /api/wifi/linktest` (congela `sdio_process_rx`):
      detecta a los 18 s y la red vuelve a los 28 s. Un C6 en reset lo ve
      solo esp_hosted (las escrituras SDIO fallan y reinicia en 30 ms).
      Pendiente: ver si la próxima OTA que se corte la recupera sola.

Hecho el 2026-09-30:
- [x] Traducciones completas en/de (3821 textos, `lang/`), instaladas con
      `tools/install_lang.sh`; la app en primer plano ahora carga su catálogo.
- [x] Páginas del portal `#3d`, `#mapas`, `#lua` y `#pixel` (09a5414).
- [x] Casita de Mila más grande, en los dos sentidos (1,92×, f0cabee).
- [x] OTA por el portal y `tools/ota.sh`: ~25 s para 5,7 MB, arranque a
      prueba confirmado a los 30 s y vuelta atrás probada con una imagen
      que se colgaba a propósito (la ranura quedó "aborted").
- [x] Registro del arranque anterior (64 KB, sobrevive un reinicio, no un
      corte de luz) y volcado del cuelgue descargable (`tools/coredump.sh`);
      Registro con filtro, colores y descarga.
- [x] Perro guardián de la red: si a los 60 s no conectó, reinicia (dos veces
      como mucho). La causa de que a veces no vuelva tras un reinicio por
      software sigue sin encontrarse.

Del sistema:
- [x] Juegos acostados: girar franjas de RAM interna con el PPA (hecho por la
      auditoría de RAM interna del 2026-09-30: Monster Hop toma dos franjas
      de 9 filas acostado, Mila las suyas), que necesita
      dos bloques de 20 KB internos por app. Acostada faltan los ~57 KB del
      búfer de rotación de LVGL (sólo existe así): la idea es que el HAL se
      lo preste al juego mientras se juega y lo recupere en los menús
      (medido: vertical 169 KB libres, acostada 112).
- [x] Un cambio de búfer para las apps que redibujan por partes (Mila):
      `aos_hal_display_back_age()` (011dc81) y Mila con un anillo de daños
      (5a05606). Parada, la casita cambia de búfer en todos los cuadros.
- [x] Mila acostada cambia de búfer (2026-09-30, después de la auditoría de
      RAM interna: el bloque DMA más grande pasó de 30 a 139 KB). Medido:
      franjas de 44 KB internas, mapa 139 cuadros por cambio de búfer y 0
      empujados, 46 fps, dibujo 11 ms; nivel 8-12 ms por cuadro, cambio de
      búfer ~20 µs. Antes: Mila acostada no cambiaba de búfer: caía sola al envío de siempre (0
      cambios, todo "pushed") y se ve bien. La causa: acostada quedan ~36 KB
      de RAM interna apta para DMA, en pedazos de 10,7 KB como máximo, y el
      PPA necesita franjas de 8 filas (20 KB). Para arreglarlo hay que ver
      quién usa la RAM interna DMA (búferes de LVGL 2 x 80 KB, Wi-Fi, audio,
      SD) y liberar un bloque. El bloque de 31 KB que muestra el monitor es la
      LP SRAM, que no sirve.
- [x] `AOS_APP_FLAG_KEEP_AWAKE` que dure mientras la app está al frente, con
      el apagado automático nuevo en Ajustes → Pantalla (e58844d).
- [x] `aos_ui_overlay()` para las apps que escriben en la pantalla: Monster Hop,
      Turbo, Doom, Video, Visor 3D, Mapas y Golf se pausan debajo de un
      panel, y Doom, Video, Visor 3D y Mapas cambian de búfer (sin cortes).
      Doom medido: 35 fps con cambio de búfer.
- [x] El servicio del lienzo retro: `LR_SPLIT`, dedos sobre controles, A/B
      (15ff279); Claude Jump usa ya los botones del servicio.
- [ ] Exportar `open`/`read`/`close` en la tabla de símbolos, que pidieron Mila
      y Golf.
- [ ] Chicos: `i2s_channel_disable … not enabled` al reabrir el códec; `curl
      p4os.local` sin `-4` espera 5 s por un AAAA; el teclado de LVGL sale
      claro sobre la hoja oscura (renombrar una carpeta).
- [ ] Simulador:
  - `LUAI_MAXCCALLS=100` para `aos_lua`, como en la placa (el simulador usa
    el valor de Lua);
  - que informe la PSRAM y los fps reales;
  - agregar las apps nuevas a `P4OS_SIM_APPS` (`sim/CMakeLists.txt`);
  - que llame a `aos_hal_sim_link_tick()`.
- [x] Claudito por filas que cambian (quieto ~3 % de un núcleo, antes ~15 %).
- [ ] 2043 a 30 fps: ~24 fps presentando sólo las baldosas que cambian (antes
      26 medido con otro decorado; 20,7 presentando todo). El techo es LVGL
      refrescando por tandas con el PPA: un camino directo al búfer libre
      necesitaría dibujar los botones dentro del lienzo.
- [x] Doom con cambio de búfer: 35 fps y sin corte posible entre cuadros.

Que necesitan la mano del usuario o equipos:
- [x] Pantalla de bloqueo (2026-10-03): probada por el usuario en la placa
      de reemplazo, con código; las traducciones sin tarjeta, en el
      simulador.
- [x] Tira WS2812B desde Tiras LED (2026-10-05): 12 LEDs en GPIO4 (pin 14),
      dato a 3,3 V directo con 330 Ω en serie (sin level shifter, anda),
      5 V del header, límite de fuente 500 mA. Orden GRB correcto (rojo,
      verde y azul sólidos salen bien). Los efectos a 50 fps (Rainbow
      cycle, ~128 mA estimados), y vuelve sola con su efecto después de
      reiniciar. Falta medir el limitador en blanco pleno con el tester.
- [ ] DS18B20 real en Bus → 1-Wire (pin 16, 4,7 kΩ a 3V3).
- [ ] RC522 en spi.a con el ejemplo de Bus (VersionReg 0x91/0x92).
- [x] SPI en el conector (2026-10-01): el lazo del pin 34 al 36 a 1, 10 y 40 MHz,
      los 16 bytes de vuelta (captura en el README). Con el puerto abierto,
      314 KB de interna libre. Falta un chip real: un RC522 (ejemplo nuevo
      en Bus, `44bbace`), y una memoria flash.
- [x] I2C con un BME280 real (2026-10-01): en i2c.ext (pines 15/17, 3V3 en
      el 18), Bus lo ve en 0x76 y Módulos lo detecta solo; 181 lecturas sin
      errores, 23,1 °C, 43 % y 1020 hPa. Fotos en el README.
- [x] SPI con un MAX6675 real (2026-10-18): módulo con termocupla K en
      spi.a (3V3 en el pin 2, SCK 38, CS 32, SO 36). Bus > "MAX6675:
      temperatura" dio 03 89 = 28,25 °C; declarado desde Módulos > Agregar
      (CS del puerto) se lee cada segundo en Sensores: 156 lecturas sin
      errores, 25-26 °C en reposo, 26 → 63 °C en ~15 s con un encendedor en
      la punta y la bajada lenta de la vaina.
- [x] DS18B20 en el servicio de sensores (2026-10-18): en el pin 16
      (GPIO28), declarado desde Módulos > Agregar (escribió `port gpio.ow
      pin=28` y `module ds18b20 gpio.ow`); apareció solo como
      `ds18b20_37E966`, 52 lecturas sin errores, bajando de 35 a 34 °C
      después de tenerlo en la mano, junto con el MAX6675 a 26 °C.
- [x] Arrancar con la placa (2026-10-18): el Reloj puesto en la lista desde
      `POST /api/apps/boot`, reinicio, y el registro dijo `aos.clock started
      hidden` a los 3,9 s; el usuario lo sacó desde Ajustes > Desarrollador
      y la lista quedó vacía.
- [x] Apps en segundo plano (2026-10-19): Datalog registrando muestra el
      punto rojo en la barra y sigue vivo con cinco apps más abiertas
      (`keeping aos.datalog ... running: background`); después de una OTA
      arrancó solo (`started hidden`). Dibujo, con el DS18B20 leyéndose,
      ya no queda como "running: pins": se cierra al salir (1674 KB).
- [ ] **Cartero** (`apps/cartero`, 2026-10-26): hecha y probada en el
      simulador contra `apps/cartero/tools/fake_api.py` (la colección demo:
      18 pedidos, 36 tests, en la pantalla y en el Runner del portal vía la
      placa). Falta en la placa (el HTTPS a un servicio público ya anduvo,
      abajo): una respuesta grande (4 MB)
      y cuánto tarda en el árbol JSON, el tiempo de una corrida (el
      intérprete con doble precisión por software), la página del portal
      vía la placa con otra app adelante, y la RAM interna libre antes y
      después (todo va a PSRAM: arenas, la pila de 96 KB del hilo).
  - 2026-10-26, primera prueba del usuario contra un servidor HTTPS de
    prueba (TLS 1.2, certificado válido: `openssl` verifica bien):
    `TLS handshake ... failed (-0x6a00)`, que es
    `MBEDTLS_ERR_SSL_BUFFER_TOO_SMALL`. El servidor da un ticket de sesión
    de ~5,5 KB; la HAL (`aos_tls.c`, `session_save`) lo guarda y en la
    conexión siguiente lo pone en el ClientHello, que no entra en
    `CONFIG_MBEDTLS_SSL_OUT_CONTENT_LEN=4096`. Como el apretón falla, la
    sesión rota nunca se reemplaza: todas las conexiones a ese servidor
    fallan hasta reiniciar. Es de firmware y pega a cualquier app.
    Cartero ya no lo llama "certificado" (sólo lo es cuando la razón de la
    HAL habla del certificado).
  - Arreglado en el firmware el 2026-10-26 (`aos_tls.c`, sin OTA todavía):
    un ticket que no entra en el ClientHello (más de 3 KB con el búfer de
    4 KB) no se guarda, y un apretón que falla retomando una sesión guardada
    la olvida y reintenta una vez sin ella. Reproducido y probado en el
    simulador con `tools/fake_tls_tickets.c` (ticket de 5520 B, el servidor
    corta los ClientHello de más de 4096 B): las tres conexiones seguidas
    de Cartero andan, con el ticket descartado y con el reintento. El
    ClientHello sin ticket mide 329 B en el simulador. Falta en la placa,
    después de la OTA: tres pedidos seguidos de Cartero al mismo servidor
    de prueba (el registro dice "a 5520-byte session ticket does not fit a
    ClientHello here; not kept"), y que otro servidor HTTPS cualquiera
    siga retomando su sesión (la segunda conexión más rápida que la
    primera).
  - Probado en la placa el 2026-10-26 (OTA `v0.22.1-3-g32888d4`): el
    usuario mandó pedidos seguidos con Cartero a su servidor de prueba y
    andan, sin el -0x6a00.
  - 2026-10-26, en la placa con el arreglo instalado: el usuario hizo
    desde Cartero un POST al mismo servidor de prueba que devuelve un
    token, y anduvo. Cada conexión a ese servidor es un apretón completo
    con "not kept" en el registro, como se esperaba.
  - Los demás servidores siguen retomando (el registro de la placa, donde
    `esp-x509-crt-bundle: Certificate validated` marca cada apretón
    completo): Cotizaciones contra dolarapi, el primer pedido valida el
    certificado y tarda 1116 ms con la respuesta; el segundo, enseguida,
    no valida nada y tarda 603 ms; otro 2,5 min después, 431 ms sin
    validar. Con Cartero contra open-meteo, en cambio, cada conexión
    (separadas 20-30 s) validó el certificado y tardó ~1,7 s: es del
    servidor, que desde una Mac (`openssl s_client -tls1_2 -reconnect`)
    tampoco retomó la primera sesión (salió otra, con otro certificado,
    RSA y después ECDSA) y sí las siguientes.
- [x] Programador por SWD (F2, 2026-10-29): en la placa con una RP2040,
      un nRF52840 (la Ekobadge) y un STM32F1 (la Blue Pill, más abajo); lo
      que falta, en el ítem siguiente a éste. En la placa:
  - Medir el reloj (SWCLK) con el analizador o el osciloscopio: el lazo
    de espera de `aos_io_pulse_p4.c` apunta a ~1 MHz sin medir.
  - La RP2040 del usuario (una Pico) por el conector DEBUG a `uart.b`
    (pines 12 y 14, GND), con el firmware `015ae4f`: **Detectar anduvo**
    (RP2040, Cortex-M0+, DPIDR 0BC12477, flash externa) - el bit-bang
    contesta, al reloj que sea. Fotos: `docs/img/photo-flasher-swd-rp2040.jpg`
    (detectada) y `photo-flasher-swd-done.jpg` (grabada, 25,9 KB/s).
  - Encontrado ahí: el trabajo siguiente (grabar `doble.uf2`) decía
    "Cortex-M?" y "no sé grabar". La primera vez los DP de la RP2040 están
    dormidos y se despiertan eligiendo el núcleo 0 con TARGETSEL; después
    quedan despiertos, contestan los tres juntos al primer DPIDR (el mismo
    valor) y el Programador no los elegía: todo lo demás chocaba. Ahora un
    DPIDR 0BC12477 siempre lleva a un reset de línea y TARGETSEL, y el
    simulador hace chocar a los tres DP igual que la placa. Con eso
    instalado (`e03fa9c`) elegía bien el núcleo 0, y grabar fallaba en
    "No se pudo preparar la flash": la tabla de funciones de la ROM se
    leía por palabras desde su dirección, que no es múltiplo de 4, y el bus
    alinea para abajo. Ahora se lee alineada y se recorre por medias
    palabras, y cada paso de la preparación dice en el registro si falló;
    el simulador pone su tabla desalineada y alinea los accesos como el
    bus. **Con `3756ab5`, anduvo:** `doble.uf2` (de
    `tools/swd_test/blink_pico/`) grabado sobre el Blink de medio segundo
    en 0,4 s, verificado, el objetivo reiniciado y el LED con el doble
    destello. **La consola RTT también, con `00e81f4`:** encontró el
    bloque en 0x20001000 (buscando en los 264 KB de RAM), leyó las líneas
    "doble N" y lo enviado por `POST /api/flash/console/send` volvió como
    "recibido: hola desde P4OS". Lo que el firmware escribió antes de abrir
    la consola llena los 512 B del buffer y el resto se pierde (el modo
    NO_BLOCK_SKIP de RTT, como en cualquier sonda): por eso las primeras
    líneas saltan de "doble 50" a "doble 817". La barra para escribirle
    desde la app, sin probar en la placa.
  - **El reloj, medido desde la placa** (Detectar lo cronometra: 10240
    ciclos en vacío y 200 lecturas del DP de 48 ciclos, con
    `aos_hal_uptime_us`): con el primer retardo, 390 kHz para 1000
    pedidos. Ahora el backend se calibra al abrir el puerto (512 ciclos con
    dos retardos) y da 1005 kHz medidos, 200 lecturas de 200 bien; regrabar
    `doble.uf2` bajó de 0,4 a 0,2 s. El techo con `gpio_ll` es ~1,14 MHz
    (retardo 0): cada escritura de un GPIO cuesta casi medio microsegundo.
    Más rápido pide los GPIO dedicados del P4 o PARLIO, no este lazo.
  - La Ekobadge 2026 (desde el 2026-10-31): ver su chip, grabar y RTT.
    **Probada el 2026-11-02** (SWCLK, SWDIO y GND a `uart.b`, con su
    batería): Detectar dijo nRF52840 AAD0 (la revisión vieja, sin
    APPROTECT por hardware), abierta, 1 MB, DPIDR 2BA01477, y del UICR el
    bootloader en 0x000F4000. Leer la flash: 1 MB en 8 s (133 KB/s, leído
    dos veces; 7,7 s de cable, 0 WAIT). Adentro: el MBR, la SoftDevice
    desde 0x1000, Meshtastic 2.8.0 hecho para `ekoparty_badge_v1` desde
    0x27000 (hasta 0xDA000), su LittleFS en 0xED000 y el bootloader UF2
    0.11 de Adafruit ("Ekoparty Badge v1"). La consola RTT no encontró el
    bloque: Meshtastic no usa RTT, habla por su USB.

    <p align="center"><img src="../img/photo-flasher-ekobadge-dump.jpg" width="300" alt="El Programador con la Ekobadge por SWD: volcado guardado, 1 MB en 8 s a 133 KB/s, leído dos veces"></p>

    Su consola es la de Meshtastic por su USB: la badge en el host de la
    placa ("Ekoparty Badge v1", cafe:e001, tomada como serie), y en la
    Terminal `usb0` a 115200 sale el registro entero (paquetes LoRa de
    otros nodos, la batería, el router, HopScaling). Es Meshtastic 2.8.0
    de base; lo propio de la badge es un módulo `EkopartyBadge`: la intro
    animada de la OLED (EKO/OS :: CHAOS, ORDER IS AN ILLUSION...), los
    créditos en "Acerca de", sus mensajes rápidos, una melodía y las
    animaciones de reposo. La Terminal no la listaba (armaba la lista al
    abrirse): arreglado en `64fb8e4`, que también reabre `usb0` si el
    aparato se va y vuelve. Probado: la lista con la badge enchufada y la
    captura en el canal B. **Probado el 2026-11-03:** con la Terminal en
    `usb0` (canal B) se apagó y prendió la badge: se fue del host a los
    80,7 s, volvió a los 84,5 y el canal la reabrió solo 250 ms después;
    la Terminal tiene el arranque desde el segundo 0 (`S:B:255,2.8.0...,
    ekoparty_badge_v1`, `EkopartyBadge enabled: startup demo, NeoPixel
    pin=13, count=6`, la demo de ~12 s, el Bluetooth anunciado después).
    Mientras no estaba, el registro decía "no USB serial port usb0" cada
    medio segundo: ahora lo intenta sólo cuando el host tiene ese puerto
    (una línea al irse). Y apagar el host USB con `usb0` abierto tiraba la
    placa (`serial1`, un spinlock sobre memoria liberada): el host al
    parar liberaba el búfer del puerto mientras el lector lo esperaba. Ya
    no: un puerto abierto queda cerrado con su búfer hasta que su dueño lo
    cierra, como al desenchufar. Probado: host apagado y prendido con
    `usb0` abierto, sin caída, y el canal volvió solo.

    <p align="center"><img src="../img/photo-terminal-ekobadge.jpg" width="300" alt="La Terminal leyendo usb0, la Ekobadge por USB: el registro de Meshtastic, con la badge al lado"></p>
    Para la primera vez (el Programador ya sabe de los nRF52 nuevos, los
    que cierran el SWD en cada reinicio, sólo en el simulador):
    1. Buscar en la badge SWDIO, SWCLK, GND (y RESET, si está a mano):
       un conector de 10 pines de 1,27 mm, pads de prueba o un Tag-Connect.
       Con su propia batería o USB; el 3V3 de acá sólo si no tiene.
    2. SWCLK al pin 12, SWDIO al 14, GND, y RESET al 11 si hay. Detectar.
       El registro dice el chip, la flash, si está protegido, y del UICR
       la dirección del bootloader y si va por VDDH con sus pines a 3,3 V.
       Si dice "APPROTECT por hardware", es de las revisiones nuevas.
    3. **Abierto:** antes de tocar nada, Leer la flash entera: es la
       copia del firmware de fábrica (`firmware/volcados`). Para volver a
       él, grabar ese volcado: graba página por página y deja el UICR
       (bootloader, REGOUT0) como está. Mejor no usar "Borrar la flash"
       en una badge abierta: se lleva el UICR (REGOUT0 se repone solo).
    4. **Protegido:** no se lee (se respeta). Sólo queda Borrar la flash,
       que se lleva su firmware. Si es de las nuevas, queda abierta (el
       UICR en HwDisabled y 24 bytes de arranque); si va por VDDH, avisa
       que sus pines bajaron a 1,8 V: desconectar y que su firmware nuevo
       ponga REGOUT0, o grabarle uno que lo haga.
    5. Grabar algo propio (un blink o su firmware) y la consola RTT, si
       el firmware la trae.
  - **2026-11-05: OpenIPC instalado** por la consola desde P4OS: a la RAM
    desde la microSD de la cámara, grabado y verificado por CRC
    (05f1243a); arranca OpenIPC con su OV9732 (`PROGRAMADOR.md`, F7).
  - **Hecho el 2026-11-04:** dos volcados enteros por la familia U-Boot,
    102 min cada uno (a 115200: su U-Boot no acepta más), **iguales byte
    a byte**, SHA-256 `1f508d2720af6fa0c129afbad47227b29da52cd5870247b70e3008b91b70e295`.
    Revisado en la Mac (sin binwalk, a mano): U-Boot en 0, el uImage
    `Linux-3.4.35` de 2208808 bytes en 0x80000, jffs2 en 0x300000 y la
    config en 0xF80000, como dice mtdparts. Lo que costó: la fuente de la
    cámara (con la primera llegaba basura), y que se frena sólo con
    Ctrl+C. Para la cámara: `camara-sc10w/HANDOFF-DESDE-P4OS.md`.

    <p align="center"><img src="../img/photo-flasher-uboot-camera.jpg" width="300" alt="El Programador leyendo la flash de la cámara por su U-Boot"></p>
  - La cámara SC10W del usuario por U-Boot (F7, 2026-11-04): su consola
    en `uart.b` (TXD de la cámara al pin 14, RXD al 12, GND; su 3,3 V
    no), la cámara con su propia fuente. Detectar con la familia U-Boot
    y Leer la flash entera (16 MB); en la Mac, `binwalk` tiene que ver
    U-Boot, el uImage y el jffs2 donde dice mtdparts, y un segundo
    volcado dar el mismo SHA-256. Antes, a mano por el portal: la consola
    a 115200, frenada con Ctrl+C, `version`, `printenv`, `sf probe 0`
    (detalles en `PROGRAMADOR.md`, F7).
  - El Arduino Due del usuario (SAM3X8E, desde el 2026-11-02; hecho
    sólo en el simulador): su conector "JTAG" de 10 pines a 1,27 mm
    junto al chip, SWDIO (pin 2) al 14 del header, SWCLK (4) al 12, GND
    (3, 5 o 9) a GND, y su reset (10) al 11 si se quiere; el Due con su
    propio USB. Detectar: SAM3X8E, 512 KB, CIDR 285E0A60, y si arranca
    desde la flash (GPNVM1). Leer la flash entera antes de tocar nada
    (es el sketch que trae). Grabar un sketch (el `.bin` que deja el IDE
    de Arduino va solo a 0x80000) y ver que corre al reiniciar; Borrar
    entero y ver que queda el SAM-BA de la ROM (el puerto "Programming"
    del Due lo ve como antes). En espera (2026-11-03): faltan cables
    de 1,27 mm para su conector; el firmware ya lo tiene (`6e5c65c`).
  - Una RP2350 (Pico 2), si aparece una: Detectar (`DPIDR 4C013477`,
    Cortex-M33) y grabar un `.uf2` que arranque (con su IMAGE_DEF).
- [ ] SWD, lo que queda: el Arduino Due (en espera de cables de 1,27 mm;
      cómo, en el ítem de arriba), una RP2350 si aparece, y escribirle a la
      consola RTT desde la barra de la app (por el portal anduvo).
- [x] El puente del Programador (F4, 2026-10-29; en la placa el
      2026-11-05 con stm32loader, esptool y avrdude): desde la Mac en la red
      de casa, `esptool --port rfc2217://p4os.local:4000 chip_id` con un
      ESP32 en `uart.b`, y `write_flash`; un Arduino con avrdude por
      `net:p4os.local:4001`.
  - Con `2d38897` instalado: el puente abre en `uart.b`, acepta a la Mac
    desde la red de casa y negocia RFC 2217 con pyserial (velocidad a
    230400 incluida). Sin un ESP32 en el puerto todavía (está la Pico por
    SWD), así que esptool queda para cuando haya uno conectado.
  - **Hecho con un STM32 el 2026-11-05:** la Blue Pill en `uart.b` con
    BOOT0 en 1 (TX al PA10, RX al PA9) y stm32loader 0.7.1 en la Mac por
    `rfc2217://<placa>:4000`. stm32loader abre `serial.Serial(port=...)`,
    que no acepta URLs: un envoltorio de cuatro líneas lo cambia por
    `serial.serial_for_url`. El 8E1 se negoció por RFC 2217 solo.
    Identificó (bootloader 0x22, 0x410, UID, 128 KB), borró todo, grabó
    `charla.bin` y verificó ("Verification OK", 9 s), y leyó los 128 KB
    (113 s: un pedido de 256 bytes por vez, cada uno con la ida y vuelta
    por la red; el Programador directo tarda 32). El registro del puente
    dice cada cliente y los bytes de cada lado. Si una conexión empieza
    con el bootloader ya sincronizado por la anterior, stm32loader dice
    "activation timeout -- retrying" y sigue bien. Sin EN ni BOOT
    cableados; con ellos (EN al R, BOOT al BOOT0) irían `-s -B`, que no se
    probó.
  - **Y con un ESP32 el mismo día**, cableado como en
    `docs/img/bench-esp32.svg`: esptool 4.13 en la Mac,
    `--port "rfc2217://<placa>:4000?ign_set_control"`. `chip_id` y
    `write_flash` de `hola_esp32` a 460800 (el puente siguió los cambios de
    velocidad: 9600 para el reset, 115200, 460800), los tres hashes bien,
    y el reset al final por RTS lo dejó corriendo. El reset y el modo de
    descarga, por RTS/DTR → EN/BOOT del header, como en el simulador.
  - **Y avrdude por 4001 con el Nano** en el header (2026-11-05): el
    puente a 57600 (su bootloader viejo) y el avrdude del IDE de Arduino,
    `-c arduino -p m328p -P net:<placa>:4001`: la firma (1E 95 0F), y
    `rapido.hex` y `charla.hex` grabados y verificados. Cada conexión lo
    resetea por EN; el registro del puente dice cada una con sus bytes.
    Con esto el puente queda probado con las tres herramientas.
- [x] La sonda CMSIS-DAP del Programador (F5, 2026-10-30, `adfe1b2`): la
      Pico en `uart.b` (SWCLK al pin 12, SWDIO al 14, GND), el conector
      OTG de la placa a la Mac, pyOCD 0.46 en la Mac:
  - La primera vez macOS pide permiso para el accesorio nuevo, y hasta
    aceptarlo la deja a medio enumerar (en `ioreg`, `!registered`);
    después aparece en High Speed y `pyocd list` la muestra como "P4OS
    p4os CMSIS-DAP", sin drivers.
  - Con `-t rp2040`: conecta en 0,04 s con el multidrop (TARGETSEL por
    `DAP_SWD_Sequence`, DPIDR 0BC12477, CHIP_ID 10002927), frena el blink,
    lee los registros, un paso, 1 KB de RAM ida y vuelta, **64 KB de la
    flash en 1,8 s (35,7 KB/s)**, y la suelta corriendo.
  - El préstamo del OTG: con el host de pendrives en "los dos", la sonda
    abre y el host queda en 21/23; pyOCD igual que arriba; al cerrarla el
    USB vuelve solo a host en los dos, el ajuste intacto.
- [x] SWD por los GPIO dedicados (2026-10-31, `7abf845`): la Pico en
      `uart.b`. Detectar a 1, 4 (el valor por defecto), 8 y 9 MHz pedidos:
      0,93, 3,8 y 5,5 MHz medidos con lo que cuesta cada llamada, un DPIDR
      cada 52, 14 y 8 µs, 200 de 200 bien en todas; la calibración da 4060
      kHz para 4000, techo ~9 MHz. pyOCD por la sonda: 64 KB iguales a 1,
      4, 8, 12 y 16 MHz pedidos, 34 KB/s a 1 MHz y ~55 KB/s arriba (el
      límite es pyOCD: una ronda USB con la sonda tarda 0,16 ms).
- [x] Grabar la Pico con el Programador por los GPIO dedicados
      (2026-10-31): `blink256.uf2` en la tarjeta (el blink de medio
      segundo y relleno hasta 256 KB, 64 sectores), grabado y verificado:
      16,7 s a 1 MHz (31 KB/s), **11,6 s a 4 MHz** (44 KB/s, el valor por
      defecto) y 10,8 s a 9 MHz (48 KB/s). Más allá de 4 MHz manda la
      propia RP2040 borrando y grabando su flash QSPI. La Pico quedó con
      el blink de medio segundo.
- [x] Leer la flash por SWD (2026-10-31, `7786953`): la Pico en `uart.b`
      a 4 MHz. Midió su flash donde se repite (2048 KB), la leyó entera dos
      veces en 45,5 s (`RP2040-…@0x10000000.bin` en `firmware/volcados`) y
      sus primeros 256 KB son byte a byte lo que grabó `blink256.uf2`.
      Lento al lado del cable (cada lectura cuesta poco): el tiempo se va
      en leer dos veces y en la tarjeta; para mejorar si hace falta.
  - Con la suma del DMA de la RP en vez de la segunda lectura: el mismo
    SHA-256, 36,7 s (cable 35,5 s, tarjeta 1,1 s, 4,6 millones de WAIT:
    la flash de la Pico de pruebas, en serie lenta, es el límite). Por
    la sonda, 64 KB de su RAM salen en 0,32 s y de su flash en 1,2 s.
  - [x] Volcar una Pico que corre como un firmware del SDK (2026-10-31):
        `rapido.uf2` de `tools/swd_test/blink_pico` (cristal y PLL a
        125 MHz, flash quad a 62,5 MHz) grabado por SWD en 0,2 s. Los
        2 MB salieron en 9,5 s (cable 8,2 s, tarjeta 1,2 s, 0 WAIT): el
        límite es el cable, y la suma del DMA no se nota. Son byte a byte
        lo grabado (el resto, lo de `blink256.uf2`), y la consola RTT
        mostró el blink corriendo a medio segundo por vuelta.
- [x] La sonda con OpenOCD (`-f interface/cmsis-dap.cfg -f
      target/rp2040.cfg`) y gdb con un breakpoint en el blink; `program`
      de OpenOCD con su algoritmo; probe-rs; y abrirla desde la fila de
      Ajustes → USB (en el simulador anduvo; en la placa se abrió por la
      API, que es el mismo trabajo).
  - Preparado el 2026-10-31: OpenOCD 0.12, probe-rs 0.32 y
    arm-none-eabi-gdb 18.1 en la Mac (Homebrew), y
    `tools/swd_test/debuggers.sh rp2040|nrf52 [imagen]`, que hace todo de
    una (probe-rs la lista; OpenOCD conecta, frena, lee y sigue; gdb con
    un breakpoint de hardware en el reset handler; `program` si se le da
    una imagen; probe-rs lee la flash). Los descriptores coinciden con lo
    que pide el driver CMSIS-DAP v2 de OpenOCD 0.12 (interfaz vendor
    "CMSIS-DAP", bulk OUT y después IN), y el TARGETSEL de la RP2040 lo
    manda por DAP_SWD_Sequence (33 bits), que la sonda maneja. OpenOCD y
    probe-rs sólo hablan USB: esto no corre contra el simulador. Con el
    cable de la Mac en el OTG, nada en el enchufe "2.0".
  - **Probada el 2026-11-03 con la Ekobadge** (nRF52840 por SWD en
    `uart.b`, con su batería): `debuggers.sh nrf52` todo bien. probe-rs
    la lista ("P4OS p4os CMSIS-DAP", 303a:4020); OpenOCD 0.12 la toma
    como CMSIS-DAP v2 (firmware 2.1.1), DPIDR 2BA01477, Cortex-M4 r0p1,
    "nRF52840-xxAA (build code D0)", la frena, lee la PC y la RAM y la
    suelta; gdb, con OpenOCD de servidor, la reinicia frenada, pone un
    breakpoint de hardware en el reset handler (0xA80, el del MBR) y se
    para justo ahí; probe-rs lee las primeras palabras de la flash. La
    Mac la ve a High Speed. Lo que costó: con los cables de los enchufes
    de atrás conectados al header (aun con la badge en el "1.1") la Mac
    no la enumeraba (ni rastro en su registro; la placa sólo decía
    "suspended by the computer"); sin ellos, al toque. Para usar la
    sonda, los enchufes de atrás desconectados.
  - Visto ese día: después de cortes de corriente (los cambios de
    cable), la placa volvió con el host USB apagado y sin restaurarlo
    (la preferencia estaba en apagado; no hubo caída: el volcado que
    tiene es viejo, del 2026-10-26). No se pudo ver cuándo se guardó
    así: los cortes se llevaron el registro anterior. A mirar.
    Revisado el mismo día por el portal, con reinicios: el host en
    "both" vuelve prendido tanto si la placa se reinicia con la sonda
    abierta (el host prestado a 21/23) como si se abre y se cierra antes.
    No se reprodujo. El único camino que lo apaga es elegir la fila
    "libre" del puerto OTG con el host en "both" (el OTG es del host, así
    que esa fila lo apaga), con o sin sonda: si se cerró la sonda así,
    es eso.
- [ ] La sonda, lo que queda: `program` de OpenOCD con su algoritmo (la
      Ekobadge no se grabó, sólo se leyó), y abrirla desde la fila de
      Ajustes → USB en vez de por la API.
- [x] **Programador con STM32 por su bootloader serie** (F4, 2026-10-29;
      en la placa el 2026-11-05 con la Blue Pill de abajo): BOOT0 en 1 por
      el jumper, `uart.b` TX al PA10 y RX al PA9, sin EN ni BOOT (el
      "Placa reiniciada" del log no llega: el reset y BOOT0 a mano).
      Detectar (AN3155 v2.2, 115200 8E1, PID 0x410, 128 KB, 1,4 s), leer
      los 128 KB (32 s; igual al volcado por SWD), grabar un `.bin` y un
      `.hex` (verificados, ~1 s), borrar todo (1,3 s; el volcado siguiente,
      todo 0xFF). Con BOOT0 en 0 y reset, arrancó lo grabado. Falta: EN al
      NRST y BOOT al BOOT0, para que P4OS maneje las dos líneas solo.
- [ ] La Black Pill por SWD (2026-10-30, sólo en el simulador: F411, G071,
      L476; el F1 ya probado con la Blue Pill): SWCLK y SWDIO del conector
      de 4 pines de la placa al pin 12 y al 14 de `uart.b`, GND, y NRST al
      EN si se quiere el reset. Detectar (STM32F411, 512 KB, sin página:
      sectores), grabar un `.bin` o `.hex` que cruce el sector 4 (64 KB),
      verificar, borrar todo. Y si aparece una con RDP, que "Borrar" la
      deje limpia.
- [x] **La Blue Pill del usuario por SWD** (2026-11-05), con
      `tools/swd_test/blink_bluepill` (`rapido`: el LED de PC13 cada
      100 ms; `charla`: cada 200 ms y USART1 a 115200). Foto en el README
      (`docs/img/photo-flasher-bluepill.jpg`).
      - **Es un clon:** DPIDR `2BA01477` (un CKS32; un ST dice `1BA01477`),
        DBGMCU 0x410 como un F103 "medium". Dice 128 KB y los tiene: datos
        al azar grabados en 0x08010000 y 0x0801F800 volvieron iguales, sin
        repetir la mitad de abajo.
      - SWCLK medido 3657 kHz (200 de 200 lecturas bien). Volcado de
        fábrica, 128 KB en 1,1 s: 1,2 KB de programa (el blink de siempre,
        sin textos). `rapido` grabado y verificado en 0,4 s, el LED a
        100 ms; `charla` igual, a 200 ms.
      - **Terminal** en `uart.b` (TX al PA10, RX al PA9): el saludo, las
        vueltas (202 ms de promedio: el HSI del clon atrasa ~1 %, la UART ni
        se entera) y `recibido: ...` de vuelta, con acentos y eñe. Basura
        `0x7F`/`0xFF` antes del primer eco: ruido de mover los cables con el
        programa andando, juntado en la línea hasta el primer Enter.
- [ ] Una SAMD21 o SAMD51 por SWD (2026-10-30, sólo en el simulador): una
      Seeed XIAO SAMD21 (SWCLK y SWDIO en sus pads de abajo), una Arduino
      Zero (su conector SWD de 10 pines) o una Adafruit M0/M4, al pin 12 y
      14 de `uart.b` y GND. Detectar (BOOTPROT dice el bootloader), grabar
      el `.bin` que exporta el IDE de Arduino (va solo a 0x2000 en una D21,
      0x4000 en una D51), que arranque;
      "Borrar" y ver que el bootloader UF2 sigue (doble toque al reset).
- [x] Programador con Arduino (F3, 2026-10-29): en la placa un Nano por
      USB (2026-11-03) y por el header (2026-11-05); el Mega y el Leonardo,
      en el ítem siguiente. En la placa:
  - Un Uno o un Nano por USB (`usb0`, reset por DTR): Detectar (firma y
    "optiboot 8.0" o "STK500 v1 1.16, 57600"), grabar el `.hex` de Blink,
    Monitor a 9600, Leer y Borrar el programa.
    **Hecho el 2026-11-03** con un Nano de cajón (CH340, 1a86:7523) en el
    enchufe "1.1" del host: Detectar dijo ATmega328P (1E 95 0F), 32 KB,
    "STK500 v1 1.16, 57600" (el bootloader viejo), reseteado por DTR.
    Leer la flash: 32 KB en 16 s, leído dos veces. Grabar `rapido.hex` de
    `tools/avr_test/blink_nano` (2 páginas) en 1,9 s, verificado, y el LED
    "L" parpadeando rápido; `charla.hex` (6 páginas) en 2,1 s, y por la
    Terminal en `usb0` a 115200 sus líneas y el eco de lo que se le manda
    (la primera versión leía la entrada cada milisegundo y perdía casi
    todo: ahora por interrupción). Borrar: 0xFF sobre los 30 KB del
    programa en 8,9 s, el bootloader queda; los primeros 4 KB leídos de
    vuelta, todos 0xFF. De paso: la captura de la Terminal en `usb0` (de
    la badge, que ya no estaba) había tomado al Nano al ocupar ese lugar,
    y el Programador no lo podía abrir; arreglado en `30b6431` (reabre
    sólo el mismo VID:PID), instalado el mismo día.

    <p align="center"><img src="../img/photo-terminal-nano.jpg" width="300" alt="La Terminal en usb0 a 115200 con el Nano por el host USB: las vueltas del programa charla, y el Nano al lado"></p>
  - El mismo por el header: TX/RX cruzados con un divisor en su TX, EN al
    RESET. Uno de 3,3 V (Pro Mini) va directo. Cableado en
    `docs/img/bench-nano.svg`. **Hecho el 2026-11-05**, el divisor con tres
    de 1 kΩ (3,33 V): la Terminal leyó `charla` y le contestó; Detectar
    (ATmega328P, STK500 v1 1.16 a 57600, 2,2 s), grabar `rapido.hex`
    (1,3 s) y `charla.hex` (1,7 s) verificados página por página, leer los
    32 KB (15,5 s). La primera vez el cable de EN no estaba en RST:
    Detectar "no respondió" y el contador de `charla` siguió de largo, sin
    reiniciarse; el diagrama lo dice. Foto en el README. Desde `57d715d`
    (en la 0.23.1) eso tiene su mensaje: con el cable de RST afuera,
    Detectar dijo "Its program is talking: the reset does not reach it (EN
    to RST) or it has no bootloader"; con el cable puesto, lo encontró.
- [x] **Un Arduino Yún por USB** (2026-11-05): su 32U4 con el Programador
      (los IDs del Yún faltaban en la lista de Caterina: `ac84f47`),
      `YunSerialTerminal` grabado, y por ese puente su Linux (OpenWrt de
      2013, root sin clave) y su U-Boot 1.1.4 (`ar7240>`, 250000 baudios,
      se frena con cualquier tecla). Con la familia U-Boot nueva: Detectar
      y los primeros 256 KB (su U-Boot) leídos sin `sf` ni `crc32`, con el
      mismo MD5 que su `/dev/mtd0` (`PROGRAMADOR.md`, F7). Su Linux tira
      errores de squashfs al arrancar: tiene parte de la flash corrupta.
      **Los 16 MB enteros** (2026-11-05/06, `75432b5`): sin tocar nada, la
      familia vio su Linux ("no es U-Boot"), lo esperó, frenó el U-Boot al
      reiniciarse (AR9331, flash Winbond 0xEF 40 18) y leyó todo en 94,5
      min (2,9 KB/s; en 66 de los 256 pedazos repitió algún tramo, 7
      vacíos). Revisado en la Mac: los 256 KB de U-Boot con el MD5 de su
      Linux, el uImage "MIPS OpenWrt Linux-3.8.3" con los dos CRC de su
      encabezado bien (1,17 MB leídos sin un error), el squashfs (6,8 MB)
      en 0x50000, el jffs2 en 0x720000 y ART con la MAC. El volcado queda
      en la tarjeta (tiene su MAC y su configuración: no va al repo).

      <p align="center"><img src="../img/photo-terminal-yun.jpg" width="300" alt="La Terminal en usb0 con el Linux del Yún a través del puente del 32U4: md5sum de /dev/mtd0, el mismo del volcado por U-Boot"></p>
- [x] **Un Mega 2560 y una Pro Micro por USB** (2026-11-05), con
      `tools/avr_test/blink_nano` (que ahora arma también `mega-rapido` y
      `mega-charla`) y `tools/usb_test/p4os_leonardo` (con `-DRAPIDO`, otra
      línea para notar el cambio).
  - El Mega (de un cajón; venía de una impresora 3D): Detectar dijo
    ATmega2560 (1E 98 01), STK500 v2 "AVRISP_2" a 115200, reset por DTR.
    Leer los 256 KB: 61 s, leídos dos veces. Traía un sketch casero en
    castellano (un panel con reloj, SD, mails por ESP8266 y SMS por un
    SIM800) y detrás, sin pisar, la cola de un Marlin 1.0.2 de una Replikat
    XY: el bootloader sólo regraba las páginas del sketch nuevo. El volcado
    queda en la tarjeta; tiene un número de teléfono, no copiarlo al repo.
    Grabar `mega-rapido` (0,5 s) y `mega-charla` (0,6 s), verificados; la
    Terminal en `usb0` leyó las vueltas y devolvió lo mandado. Borrar el
    programa: 0xFF sobre 248 KB en 37 s, el bootloader queda; los primeros
    8 KB leídos de vuelta, todos 0xFF.

    <p align="center"><img src="../img/photo-flasher-mega.jpg" width="300" alt="El Programador después de grabar mega-charla.hex en un Arduino Mega 2560 por USB: verificado"></p>
  - La Pro Micro (CJMCU, ATmega32U4 con Caterina; es la placa de las
    pruebas del host USB, con `p4os_leonardo` adentro): **el toque a 1200
    baudios anduvo a la primera**, el bootloader volvió como otro aparato y
    el Programador lo tomó. Detectar: ATmega32U4 (1E 95 87), AVR109
    (Caterina). Leer los 32 KB en 2 s. Grabar la variante `rapido` (48
    páginas, 1,2 s), verificada, y el sketch volvió solo: la Terminal leyó
    "P4OS Leonardo rapido N" y devolvió "HOLA PRO MICRO". Borrar en 1,8 s
    (los primeros 4 KB leídos de vuelta, 0xFF) y de nuevo su sketch.

    <p align="center"><img src="../img/photo-flasher-promicro.jpg" width="300" alt="El Programador con una Pro Micro por USB: el toque a 1200 baudios, ATmega32U4 con Caterina, volcado guardado"></p>
- [x] Programador: leer y borrar (2026-10-27, después de la 0.22.2), en la
      placa con el reloj AmoledOS del usuario (ESP32-S3 v0.2, 16 MB) por
      su propia USB-Serial-JTAG en `usb0`:
  - Leer la flash entera: 16 MB en 121 s (~135 KB/s, con el stub y el MD5
    de cada pedazo), guardada en `firmware/volcados/` con su `.json`.
  - Grabar ese volcado de vuelta: 98,5 s (~190 KB/s, la velocidad en
    baudios no cuenta por esa USB), MD5 bien; el reloj arrancó con todo
    como estaba (ajustes, Wi-Fi). Fotos en `docs/img/photo-flasher-*.jpg`.
  - Encontrado y arreglado en la prueba: después del primer trabajo, todos
    los siguientes en el mismo puerto daban "The board did not answer"
    hasta desenchufar el reloj. Al reiniciarse en su programa, un pedido
    IN de la USB terminaba con error (`a transfer failed (1)`) y el
    driver CDC-ACM no lo vuelve a armar; el HAL dejaba el puerto "en
    reposo" con esa lectura muerta. Ahora el puerto que tuvo un error se
    abre de cero la vez siguiente, y el Programador reintenta una vez por
    USB. Probado: grabar y enseguida Detectar, sin tocar el cable,
    conecta al primer intento (`its transfers had failed, opened anew`).
  - Falta: borrar la flash en la placa (probado sólo en el simulador) y
    leer por el header con EN/BOOT.
- [x] Impresoras 3D (2026-10-25, 0.22.1), en la placa con las tres MK3S
      del usuario por OctoPrint:
  - Lista con estado, temperaturas, avance y modelo (del perfil de
    OctoPrint); detalle de la que imprimía, pausar y cancelar a mano.
  - Cámaras por MJPEG: una webcam USB a 640x480, 14,6-16,5 fps con
    ~460 KB/s y 6 ms de decodificación; una raspicam a 1920x1080, ~1 fps
    con ~540 KB/s (la red, no la placa: cada cuadro que llega se muestra).
  - Falta: PrusaLink, Bambu, Klipper, Duet, Elegoo, FlashForge y Creality
    con máquinas reales (sólo contra `fake_printers.py`), y el tiempo
    restante de un trabajo que OctoPrint todavía no estima.
- [x] Widgets y fotos (2026-10-25, 0.22.0), en la placa, probados por el
      usuario:
  - "+ Widget", la hoja de cada widget y arrastrarlos en el modo edición.
  - Widget de sensores en automático con la MAX6675 y el DS18B20 (22,5 y
    21,8 °C, igual que `/api/sensors`); el SCD41 no estaba conectado.
  - Home Assistant configurado y probado, con entidades elegidas en la hoja.
  - Fotos del bloqueo rotando por carpeta.
  - La foto del inicio queda en PSRAM con una app al frente: vuelve al
    instante (antes 1,5 s de degradado, visto en video). Con las fotos
    cargadas: 14,7 MB de PSRAM y 265 KB de RAM interna libres. Cámaras la
    suelta sólo en HD.
- [x] Fondos, cámaras, grabación de pantalla y sonidos (2026-10-22, 0.21.5 y
      lo que siguió), en la placa:
  - Fotos de fondo de Mila en el inicio y el bloqueo: 3,7 MB de PSRAM, nada
    de RAM interna; redibujar el inicio entero 72,9 -> 101,7 ms con la foto.
    Desde 0.21.5 se sueltan con una app al frente; desde 0.22.0 sólo la del
    bloqueo (la del inicio tardaba 1,5 s en volver).
  - El bloqueo ya no dibuja lo de abajo: con foto, 143 -> 108 ms.
  - Aceleradores para copiar (PPA escalador, PPA mezclador, AXI-GDMA):
    todos más lentos que la CPU en el inicio y el bloqueo (133,6 / 113,5 /
    111,3 contra 102,5 ms). El PPA convirtiendo cámaras: 6,1 fps contra 8,9
    por CPU. Quedaron apagados (`draw_hw`, `video_hw`): el cuello es la PSRAM.
  - Cámaras: el timbre en SD directo al framebuffer, 7-9 fps sin descartar;
    en HD (1920x1080) ~1 cuadro por segundo, sólo los completos (590 ms por
    cuadro de decodificación). SD/HD y girar sólo la imagen probados por el
    usuario. "Entrada" manda H.264 Main y se rechaza con un mensaje (sólo
    Baseline): pendiente que la cámara o go2rtc mande Baseline.
  - Grabación de pantalla: MP4 de 720x1280 a 14,5 fps en pantalla quieta y
    7-9 usando apps; PPA + codificador 64-70 ms por cuadro; 60 KB de RAM
    interna mientras graba (el búfer de desbloqueo del codificador), que
    vuelven al terminar. ffmpeg lo decodifica entero; se ve en la Mac.
  - Color de acento, fondo según la hora, reloj del bloqueo y sonidos del
    sistema: probados por el usuario ("suena bien").
- [x] Sensores nuevos con los módulos del usuario (2026-10-19, 0.20.0), en
      i2c.ext, uno a la vez, todos reconocidos solos salvo los que se
      declaran:
  - AHT10 en 0x38: antes se tomaba por un AHT20 y quedaba en "CRC mal";
    ahora se reconoce como AHT10 (22,2 °C, 52,7 %).
  - SGP30 en 0x58: 400 ppm / 0 ppb los primeros segundos, después
    410 / 6; algunos errores mientras se enchufaba con el bus andando.
  - INA219 en 0x40: midiendo el consumo del MAX6675, el DS18B20 y él
    mismo a 3,288 V: 1,3 a 1,7 mA.
  - TSL2561 en 0x29: 34-36 lx de noche.
  - TCS34725 en 0x29: un valor absurdo (344 259 lx) al cambiar de ganancia:
    arreglado (la integración se reinicia), sin probar en la placa todavía;
    se desconectaba por el lío de cables.
  - PCF8574A en 0x3F, declarado: P1 a GND leído como 0.
  - PCF8591 (YL-40) en 0x48, declarado: a 400 kHz leía cualquier cosa;
    leído a 100 kHz, estable. En este módulo AIN0 es el potenciómetro y
    AIN1 la LDR. Su DAC leído por el ADS1115: 64 -> 0,808 V, 128 -> 1,629 V;
    con 200 y 255 se cayó el bus (los dos módulos dejaron de contestar
    hasta apagar la salida): seguramente el LED de AOUT y el cableado,
    repetir con el banco ordenado.
  - ADS1115 en 0x49 (ADDR a VCC), junto al PCF8591: 3,277 V en A0 (3V3),
    0 en A1 (GND).
  - BME688 en 0x76 (2026-10-21): reconocido solo como BME688 (variante
    del registro 0xF0), 24 °C, 53 %, 1016,9 hPa, gas 170 -> 200 kΩ
    calentándose. Con un algodón con alcohol cerca el gas bajó a ~112 kΩ
    y volvió solo (112 -> 174 kΩ en un par de minutos).
  - MPU-9250 en 0x68 (2026-10-21): reconocido solo (0x71) con su AK8963
    detrás, 11 valores. Moviéndolo, un falso contacto lo reiniciaba: volvía
    despierto, a ±2 g / ±250 °/s y con el paso a la brújula cerrado, y se
    leía 3,3 g en reposo con la brújula congelada. Arreglado (d171eba: cada
    lectura mira los rangos y el bypass) y visto en la placa: reinicios
    durante las pruebas, cada uno con una sola lectura vacía y la siguiente
    bien. La primera lectura después de configurarlo daba ~4 g (muestra
    vieja en los registros): arreglado (0ffd07b). Inclinado para todos
    lados: X e Y de -1 a +1 g, |a| en reposo 0,997 g (0,96-1,04 en 136
    lecturas), los tres ejes del giróscopo respondiendo (hasta 169 °/s), la
    brújula cambiando con la orientación. No se pudo girar plano una vuelta
    entera por los cables: el rumbo queda sin probar (y sin calibrar el
    hierro duro da un arco, no los 360°). Mientras el bus tenía falsos
    contactos el portal dejó de contestar 1-2 s varias veces (el servicio
    no tiene el lock durante la lectura): sin explicar todavía.
  - SCD41 en 0x62 (2026-10-22): reconocido solo como SCD41 (variante del
    chip), una lectura cada 5 s: 740-767 ppm, 21,7 °C, 60 % en el cuarto.
    Al moverlo para soplarle se quedó sin medir (un instante sin
    alimentación lo deja en reposo) y el driver repetía 722 ppm como nuevo
    con el estado "ok": arreglado (0ec2e67: cuatro períodos sin resultado,
    se configura de nuevo; lo mismo para el SCD30). Con el arreglo, al
    soplarle: 519 -> 3067 ppm en 25 s (humedad 63 -> 75 %), y de vuelta a
    1681 ppm un minuto después.
  - PCA9685 en 0x40: Bus lo nombra, no queda como candidato a sensor.
    El 2026-10-20, con una fuente de 5 V en V+ y cuatro servos en las
    salidas 0-3: la app PWM los movió uno por uno (1000/2000/1500 µs), cada
    uno en su turno, y después los cuatro a la vez en una ola senoidal
    (4 s, 1000-2000 µs, desfasados 1 s), fluida; después con un quinto servo
    (desfase 0,8 s), filmada para el README. Visto de paso: al salir de PWM
    y volver, los botones de modo y de la perilla mostraban basura en
    inglés (el catálogo de la app se liberaba y se cargaba en otro lado);
    arreglado en eab143c, comprobado en el simulador. Con el chip abierto, el
    servicio de sensores siguió viendo i2c.ext "ok" (el puerto compartido)
    y Datalog siguió grabando. Falta medir el pulso con el osciloscopio
    por si el oscilador del módulo pide `osc=`.
  - Particiones: las ranuras OTA de 9,44 MB fallaron al verificar (la
    caché no mapea más allá de 16 MB); quedaron de 7,94 MB, grabadas por
    cable, y las OTA siguientes anduvieron.
  - Cambiar el idioma cerraba Datalog en segundo plano, y `_sistema.lang`
    pasaba los 256 KB del cargador: arreglados y vistos en la placa
    (`started hidden` después de recargar el inglés, 4994 textos).
- [x] Punto de acceso propio (2026-10-01): el C6 de fábrica hace SoftAP en
      APSTA; el usuario se unió con el QR desde el teléfono y abrió el portal
      con el otro. Con el AP prendido la RAM interna no cambió (291 KB) y la
      red de casa siguió igual (1,59 MB/s por Wi-Fi contra 1,7 de antes).
      Del teléfono a la placa por el AP: los 7,5 MB de mila_p4.pak en 2-3 s
      (~3 MB/s, cronometrado a mano: el doble que por el router). El
      contador de Ajustes y el registro vieron al teléfono entrar.
- [x] Ajustes nuevos (2026-09-30), en vertical y acostada (Almacenamiento y el QR probados por el usuario):
      Almacenamiento (la barra por tipo, el recuento de la tarjeta real,
      Expulsar y Montar), Actualización (las dos ranuras; "Volver a esta
      versión" pide dos toques y reinicia con la otra), Diagnóstico
      (temperatura, CPU, motivo del reinicio, modo seguro, volcado) y el QR
      del portal en Acerca de, leído con el teléfono.
- [x] El botón BOOT (2026-09-30): toque = inicio (y despierta la pantalla
      apagada), largo = captura en `/sdcard/photos/Capturas` (un álbum de
      Fotos), apretado durante la pantalla de arranque = modo seguro. Los
      tres probados por el usuario. Una vez, tras el reinicio de una OTA,
      el pin no dio ningún flanco hasta el RESET (`docs/BUILDING.md`, el
      vigilante de cuelgues).
- [x] El primer login real de Claude (anduvo a la primera).
- [x] USB como teclado, mouse y macro pad (2026-09-30): enumera en HS,
      los tres reports, despierta la Mac y la placa se alimenta por el OTG.
- [x] USB como disco (2026-09-30): la tarjeta en la Mac y de vuelta.
- [ ] Cámaras: la de la entrada (manda H.264 Main y sólo se decodifica
      Baseline). El timbre anda desde la 0.21.5 (arriba).
- [ ] Ganancia del micrófono (ES7210), calentamiento del amplificador y
      latencia.
- [ ] Riden por TTL y Rigol por la LAN. (La Terminal a 460800 y el
      Programador contra un ESP32, hechos: 2026-10-05 por USB y 2026-11-05
      por el header.)
- [ ] HA con `wss://` real y Mosquitto real. (Módulos I2C reales, hechos:
      BME280, AHT10, SGP30, INA219, 24LC256.)
- [ ] La prueba 17: la hora con una pila en H3.
- [ ] Jugar a mano en la placa lo que no se puede tocar por el portal: Mila y
      Golf leen el táctil del panel.

Apps del reloj que no se pasan (necesitan IMU o el enlace ESP-NOW): escáner,
laberinto, pong, radar, walkie, remoto y sensores.

## Punto de partida

- **Estado del repo:** 54 commits, hasta `94f04c6`.
- **Firmware:** compila con `tools/build_fw.sh rev3_x` y deja 42 % libre en la
  partición.
- **RAM interna:** 215 KB en uso de 512.
- **Hecho en la Fase 1** (el detalle está en PLAN.md, puntos 1 a 8):
  - el shell completo;
  - 23 apps portadas;
  - Ajustes, Home Assistant, Terminal, Programador, Bus, Modbus y Banco;
  - MQTT, Red, Monitor, Archivos, Claude, Cámaras, Macro pad y Módulos;
  - el lienzo retro con cinco juegos;
  - el portal web.
- **Documentación por tema:** `docs/BENCH.md`, `CAMERAS.md`, `CLAUDE-APP.md`,
  `HOME-ASSISTANT.md`, `MACROPAD.md`, `MODULES.md`, `MQTT.md` y `RETRO.md`.

## Orden

1. **Fase 2, el banco de pruebas** (`bench/README.md`, `docs/plan/HARDWARE.md`):
   - chip_id y respaldo completo del firmware de fábrica;
   - `p4bench`, las 21 pruebas y las variantes de LVGL;
   - congelar las decisiones marcadas con 🔒.
2. **P4OS en la placa** (Fase 3), en este orden:
   1. arranque y pantalla;
   2. táctil y rotación;
   3. tarjeta, NVS y hora;
   4. Wi-Fi por el C6;
   5. portal;
   6. el resto.
3. **Las apps**, con los equipos de verdad: la lista de abajo.

## Plataforma

- [x] **Qué chip vino:** revisión del chip (perfil `rev3_x` o `rev1_3`) y
      tamaño de la flash.
- [x] **Pantalla:**
  - [x] el panel DSI con LVGL;
  - [x] la rotación: por CPU a un buffer interno y DMA2D al panel (el PPA
        escribiendo PSRAM era 11 veces más lento);
  - [x] el doble framebuffer: queda uno solo (con dos, `esp_async_fbcpy`
        dibujaba basura); **cambiado el 2026-09-29**: tres framebuffers para
        que las apps cambien de uno a otro (`aos_hal_display_back/flip`),
        LVGL sigue copiando al que se ve;
  - [x] la variante de LVGL: lvB, 35 fps vertical y 22 horizontal.
- [x] **Táctil:** el GT911, con dos dedos (pinch, y scroll a dos dedos en el
      Macro pad). Probado por el usuario: pinch en Chatarra y Mila, pinch y
      giro con dos dedos en el Visor 3D (2026-09-29).
- [x] **Almacenamiento:** tarjeta SD (SDMMC), NVS, SNTP.
  - [x] SD (10,8 MB/s de lectura), NVS y SNTP con la zona horaria. No hay
        chip RTC en esta placa (HARDWARE.md): queda la prueba 17.
  - [x] Un montaje de la SD falló una vez tras un reinicio por software
        (2026-09-29): ahora se intenta tres veces (d2e1955).
- [ ] **Wi-Fi por el C6:**
  - [x] que esp_hosted funcione con el firmware de fábrica del C6 (en modo
        streaming, el de paquete corta el enlace);
  - [x] throughput y ventana TCP (2026-09-29): 1,1 MB/s de subida y 1,8
        de bajada por el portal, detalle en `docs/MEMORY.md`;
  - [ ] cuántos sockets entran a la vez: portal + HA + MQTT + cámaras;
    `aos_tcp` dice tener 10 lugares, pero hasta el 2026-11-05 usaba 6: los
    últimos cuatro arrancaban en 0 y nunca contaban como libres (arreglado,
    probado en la Mac: entran 10, la 11 da sin lugar; falta en la placa).
- [ ] **Audio:**
  - [ ] calentamiento del amplificador;
  - [ ] curva de volumen: la de esp_codec_dev (-50..0 dB, lineal) dejaba
        mudo el medio; ahora -36/-20/-10/-4/0 dB en 1/25/50/75/100, a
        confirmar de oído;
  - [ ] ganancia del ES7210;
  - [x] CPU que usa el decodificador MP3: 10-11 % de un núcleo con un MP3
        de 320 kbps a 44,1 kHz pasado a 48 (AAC sin medir);
  - [ ] latencia del parlante.
- [ ] **Imágenes:**
  - [x] el motor JPEG anda (una sonda real de 64x64 en lugar de la de 16x16
        que daba timeout, 02ddfb0): 640x360 en 3 ms;
  - [ ] el orden de colores del motor JPEG (se detecta solo);
  - [ ] la regla de relleno del motor;
  - [ ] la velocidad para fotos de 12 MP.
  - [x] Fotos en la placa (2026-09-29): 348 fotos y 3 álbumes, colores bien,
        PNG bien. El JPEG progresivo no abría (ni el motor ni esp_new_jpeg
        los decodifican): ahora va por stb_image, hasta 2,5 MP.
- [x] **PSRAM:** que `AOS_BSS_PSRAM` (con
      `CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY`) no rompa nada, porque
      la tabla de apps y el servicio de HA viven ahí ahora.
  - [x] Pilas de los hilos, de esp_hosted, de mDNS y los estáticos de las
        apps en PSRAM (2026-09-29): la RAM interna libre pasó de 46,5 a
        ~117 KB. Las reglas están en `docs/MEMORY.md`.
  - [x] Preferencias escritas desde un hilo con pila en PSRAM (el portal),
        sin el assert de la flash.
  - [x] Recorrer las apps una por una con las pilas en PSRAM, mirando que no
        haya destellos ni reinicios: 16 apps seguidas sin reinicio (APPS-P4.md).
- [x] **Cargador de apps .so para RISC-V** (Fase 3), `build_apps.sh` para el
      P4 y `aos_symbols.c` regenerado (5ba450e, c04ef3c): 34 módulos y 40
      apps en la tarjeta (2026-09-30). Detalle en `docs/APPS-P4.md`.

## Por app

**Terminal y Programador**
- [x] El UART a 460800 por el header (2026-11-05): el Programador grabó un
      ESP32 a 460800 (45 KB/s) y a 921600 (89 KB/s), MD5 bien. Y la
      Terminal a 460800 con `hola_esp32` compilado con la consola a esa
      velocidad (`sdkconfig.defaults.460800`): sus "Hola mundo" y diez
      líneas de 120 caracteres mandadas seguidas, devueltas idénticas, sin
      un byte raro.
- [x] **EN/BOOT reales para programar otra placa** (2026-11-05): un ESP32
      DevKit de 38 pines (ESP32-D0WD-V3 v3.1, flash 4 MB) por `uart.b`,
      cableado en `docs/img/bench-esp32.svg`, foto en el README. Detectar
      lo pone solo en modo de descarga (1,2 s); `hola_esp32` grabado a
      115200, 460800 y 921600, y la Terminal leyó sus "Hola mundo" y le
      contestó ("Recibido: ..."). **Lo que costó:** GND puesto en CMD (la
      selección de la flash, al lado del GND de abajo a la izquierda): el
      ESP32 contesta, el stub arranca, pero la flash no (ID ff/ffff, "Flash
      size detection failed", la grabación "did not start") y en la consola
      un bucle de "invalid header: 0xffffffff". El diagrama marca esas
      patas.
- [x] esp-serial-flasher contra un ESP32 de verdad (por USB: 2026-10-05 y
      2026-10-27, el reloj AmoledOS leído y grabado entero).
- [x] **La lista de firmware de la tarjeta** (2026-11-14/15, 0.28.0): la
      carpeta nueva que no aparecía con el tope de 24 ahora sale (160),
      los tres órdenes y la búsqueda en la placa y en el portal, y
      "versión nueva" después de regrabar el firmware de Lógica para el C3
      con otro contenido; con el CRC del contenido (`h:83d184af` en
      `.grabados.txt`, el mismo que da la computadora) dejó de avisar al
      grabar lo mismo.

**Lógica** (el analizador lógico, 0.28.0; `apps/logica/README.md`)
- [x] **El FX2 clonado ("Logic Analyzer 24MHz 8CH")** en el host USB, pines
      25/27 (2026-11-14): fx2lafw subido desde el portal, de 1 a 24 MHz,
      seis capturas seguidas sin perder muestras; disparo por nivel y por
      flanco (CH1 suelto de masa a mano). **Lo que costó:** preguntarle la
      versión al chip sin fx2lafw colgaba el host (ahora en la placa se
      mira el nombre USB); el endpoint quedaba frenado por el toggle de
      datos (`CLEAR_FEATURE` después del claim); un dispositivo que volvió
      al bus con el host andando no recibía transferencias hasta reiniciar
      el host (la app lo hace sola si el analizador está solo; pedido al
      firmware anotado).
- [x] **La prueba del header en GPIO34** (`/api/expansion/selftest?gpio=34`)
      leída con el FX2: PWM a 998,1 Hz, la portadora del infrarrojo a
      37,995 kHz y las cuatro tramas CAN decodificadas exactas.
- [x] **El firmware propio en un ESP32-C3 Super Mini** (2026-11-14/15),
      grabado desde el Programador por `usb0`: la 0.2 decía 8,33 MHz y
      leía bien un PWM fijo (998,41 Hz), pero desfasaba el arranque
      después del disparo (los primeros 15 caracteres de una UART); la
      0.3 mide su propio lazo de captura y dice 5 MHz.
- [x] **Una UART real** (2026-11-15): `uart.b` TX (pin 12) a 115200 desde
      `/api/serial/send`, dos líneas con acentos. Con el C3 a 5 MHz y con
      el FX2 a 4 MHz: los 107 caracteres desde el primero, sin errores de
      trama. Salieron dos arreglos: un carácter pegado al anterior ya no
      corta el paquete, y el FX2 no lee más allá del final de la captura
      (pisaba el arranque: 16320 muestras planas).
- [ ] Los otros decodificadores en buses reales (I2C, SPI, 1-Wire, WS2812,
      DMX, Modbus): andan con la demo y con señales armadas.
- [x] **El firmware en un C6** (2026-11-16), grabado desde el Programador
      (`firmware/logica-esp32c6`): 5 MHz como el C3 (el mismo núcleo a
      160 MHz; el lazo da 28-29 ciclos y la tasa se redondea a 100 MHz /
      20), pero 401408 muestras contra 155648. PWM de la prueba a
      998,38 Hz con una muestra de jitter, y tres líneas UART, 318
      caracteres en 27 ms, sin errores.
- [ ] El firmware en un S3 (compila; el que más promete, a 240 MHz y con
      la captura en el segundo núcleo).

**Modbus y Banco**
- [ ] La Riden por TTL: los 20 ms entre pedidos y las escrituras que rechaza en
      silencio.
- [ ] El Rigol por la LAN:
  - [ ] trazas por segundo (en el simulador dio entre 11 y 16);
  - [ ] la pausa entre comandos;
  - [ ] que `*OPC?` espere al autoscale;
  - [ ] el tamaño y el tiempo de la captura PNG;
  - [ ] lo que le cuesta a LVGL dibujar el lienzo de la traza.

**Home Assistant**
- [ ] `wss://` con un certificado real.
- [ ] Cerrar una notificación en la P4 y ver que se cierra también en HA.

**MQTT**
- [ ] Un Mosquitto de verdad: usuario y contraseña, y los rechazos por ACL.
- [ ] Una ráfaga de mensajes.
- [ ] Que el Wi-Fi se corte y se reconecte.

**Red**
- [ ] ICMP por lwIP.
- [x] La tabla ARP (10 entradas) durante el barrido de la /24 (terminó bien
      el 2026-09-29, después de pasar los buffers de esp_hosted a PSRAM).
- [ ] mDNS con 15 búsquedas a la vez.
- [ ] Que el C6 pase el ancho de canal; el C6 es sólo 2,4 GHz.

**Monitor**
- [x] La carga por núcleo.
- [x] Pila y CPU por tarea (las pilas en PSRAM se miden de a una por vuelta).
- [x] El sensor de temperatura del chip (~34 °C en reposo).
- [x] heap_caps DMA y EXEC (EXEC da 0: el P4 no tiene montón ejecutable).
- [x] Los datos de la tarjeta (CID).

**Archivos**
- [x] `aos_hal_dir_scan` sobre FatFs: 3000 archivos listados de una pasada
      (el portal tardaba por un `stat` por archivo). Falta ver que las
      fechas lleguen en hora local (se vieron archivos de "1980-12-31"
      subidos antes de que llegue el SNTP).
- [x] Copiar con un buffer de 32 KB en PSRAM: 2,8 MB/s con `aos_hal_io_alloc`,
      el bounce buffer fijo y `read()` (MEMORY.md).

**Claude**
- [x] El primer login real, que confirma o corrige (2026-09-30, a la primera,
      con las direcciones por defecto):
  - [x] la dirección de canje del token;
  - [x] el redirect;
  - [x] los scopes;
  - [x] la forma de la respuesta de `/api/oauth/usage`: 5 h al 3 % y semana al
        82 %, con los mismos reinicios que muestra Claude Code.
  - [x] Que siga andando solo: a la noche del 2026-09-30, horas después del
        login y una docena de reinicios y OTAs, trajo los números a la
        primera. (El servicio arranca cuando algo lo consulta: la app, el
        widget o el portal.)
  - [ ] Que el ritmo aparezca después de 20 minutos de historial.

  Si algo falla, el portal muestra el error del servidor y las direcciones se
  cambian en las preferencias (`claude_*`) sin grabar firmware.

**Cámaras**
- [x] tinyh264 a la resolución del timbre: 704x576 directo al framebuffer
      a 7-9 fps sin descartar; 1920x1080 a ~1 cuadro por segundo (590 ms de
      decodificación), 2026-10-22, en "Fondos, cámaras..." arriba.
- [x] El motor JPEG con los MJPEG (`aos_jpeg_p4.c`, el motor del P4 para
      JPEG baseline): una webcam USB por MJPEG a 640x480, 14,6-16,5 fps con
      6 ms por cuadro, 2026-10-25, en "Impresoras 3D" arriba.
- [x] El escalado por CPU: alcanza, y el PPA convirtiendo cámaras dio menos
      (6,1 fps contra 8,9 por CPU), así que quedó apagado (`video_hw`),
      2026-10-22.
- [ ] Cuatro cámaras a la vez con la RAM interna que queda.

**Macro pad (USB OTG en modo dispositivo)** (probado el 2026-09-30, todo seguido
por el Registro del portal sin cable serie)
- [x] Que la Mac enumere el dispositivo HS: "P4OS p4os" a 480 Mbit/s, a la
      primera (macOS pide aceptar el accesorio; configurado ~12 s después).
- [x] Los reports de teclado, multimedia y mouse: volumen 63 → 69 → 63
      medido desde la Mac, ⌘⇧3 dejó las capturas, Spotlight, pegar, puntero,
      clic con un toque y scroll a dos dedos para el lado correcto.
- [x] Que una tecla de 8 ms no se pierda: "hello world", Enter, dos borrados,
      exactos; ningún report fallido en el registro.
- [x] Los LEDs de vuelta: la Mac manda el report de salida (se ve en el
      registro).
- [x] Despertar a la Mac dormida: un botón del Macro pad la despierta (pide
      la clave, como debe ser). No llegó ningún "suspended": con la placa
      colgada del puerto, macOS no suspendió el bus, así que despertó con el
      report mismo y el remote wakeup no se usó. Falta verlo con un bus que
      sí se suspenda.
- [x] Alimentarse por el OTG: desenchufada la consola, la placa sigue sola
      con el OTG desde la Mac, sin reiniciarse.
- [x] **Modo disco** (2026-09-30, `docs/USB.md`): la microSD como pendrive
      desde Ajustes → USB; lectura 8,2 MB/s, escritura 3,3 MB/s, 64 MB
      íntegros, y expulsarla en la Mac la devuelve sola a la placa. Spotlight
      trababa la expulsión: ahora la placa deja `.metadata_never_index`.
      2026-10-16: no montaba (la Mac con cientos de "transaction error" en
      el OTG, también en Teclado) mientras había algo enchufado al zócalo
      USB del header en 25/27, que son los mismos D+/D− del OTG. Sacado de
      ahí, montó enseguida. Descartados el reloj del panel y los búferes de
      TinyUSB en PSRAM (`docs/USB.md`, "When the computer sees nothing").
- [x] **Mando, MIDI y red por el cable** (2026-09-30, `docs/USB.md`): el
      Macro pad suma las caras Mando y MIDI; la red da el portal en
      192.168.7.1 a 7,4 MB/s (4 veces el Wi-Fi). Tres arreglos de
      descriptor hasta que la Mac lo tomó (intervalo de NCM en HS, MIDI de
      un solo sentido, mando en su propia interfaz).
- [x] El modo del puerto se guarda (pref `usb_mode`): tras una OTA vuelve
      solo a Teclado y mouse a los 4,1 s y la Mac lo toma a los 4,5 s. El
      modo Disco no se guarda (el arranque lee la tarjeta).
- [x] **Host de pendrives** (2026-10-04, `docs/USB.md`): un Kingston
      DataTraveler 2.0 de 8 GB montado en `/usb` en los dos puertos. En
      21/23 (segundo controlador, Full Speed, pasado de GPIO26/27 a
      GPIO24/25 porque el 26 es la retroiluminación) montó con cables de
      70 cm, también con el pendrive puesto desde el arranque, y a la vez
      que el OTG era Teclado y mouse con la Mac (tomado en HS). En 25/27
      (alta velocidad) falló el reset del puerto con 70 cm y anduvo con
      menos de 15 cm: 7,4 MB/s de lectura en la placa; por Wi-Fi, ~450 KB/s
      en los dos.
- [x] Pasar el host de 21/23 a 25/27 con el pendrive montado reiniciaba la
      placa (assert en `hub_root_stop`): arreglado, probado.
- [x] Escribir en el pendrive: 4 MB por el portal, leídos de vuelta
      idénticos (SHA-256) y borrados (2026-10-04, con permiso del usuario).
- [x] **Los dos puertos a la vez** (2026-10-04, copia propia de la
      librería host en `components/usb`): teclado Chicony en 21/23 y el
      Kingston en 25/27, el pendrive a 7,5 MB/s con el teclado puesto, y los
      dos enchufados desde el arranque (el segundo espera la dirección 0).
- [x] Teclado por su descriptor HID: sus dos interfaces (teclado; teclas
      multimedia y de sistema) en la lista de dispositivos.
- [x] Escribir con el teclado físico en Notas (2026-10-04, el usuario).
- [ ] Distribución latinoamericana a fondo (ñ, tildes, @) y teclas
      multimedia (volumen).
- [x] Mouse Logitech (046d:c077, baja velocidad, 4 campos): puntero, clic y
      rueda andan (2026-10-04, el usuario).
- [x] Joystick genérico estilo SNES (081f:e401): cruceta como ejes X/Y
      (+-32767, diagonales incluidas) y d-pad; X=1, A=2, B=3, Y=4, L=5, R=6,
      Select=9, Start=10, leído en vivo por `/api/usb` (2026-10-04). Manda
      reportes todo el tiempo aunque se le pida SET_IDLE: sin problema.
- [ ] Teclado MIDI (`midi_last`, y MIDI thru con el OTG en modo teclado).
- [x] Adaptador CH340 (1a86:7523, "USB2.0-Serial") en 25/27 (2026-10-04):
      listado como `usb0`, abierto por el servicio serie a 115200 y 13
      bytes mandados (`/api/serial/send`).
- [x] Recepción por `usb0` con TX y RX puenteados (2026-10-04): eco
      idéntico (UTF-8 incluido) y los mismos bytes recibidos que enviados
      a 115200, 9600 y 921600 baudios.
- [x] **Arduino Leonardo** (2341:8036) con `tools/usb_test/p4os_leonardo`
      (2026-10-04): dispositivo compuesto, serie CDC-ACM y teclado HID a la
      vez, cada parte con su driver. Por `usb0` llegan sus líneas y el eco
      (`hola placa` -> `HOLA PLACA`); con `!` escribió "hola desde el
      Leonardo" en una nota (con el teclado de Notas abierto: sin él, Notas
      no toma teclas físicas).
- [x] CP2102 de una placa ESP32 (10c4:ea60, 2026-10-04): con los búferes
      en RAM interna, nada hasta apretar EN y después el registro de
      arranque limpio (ROM, bootloader IDF 5.5.5, ESPHome), 5172 bytes.
- [x] **FTDI FT232R** (0403:6001, 2026-10-04): eco con TX y RX puenteados
      a 9600, 115200 y 921600, cerrando y reabriendo entre cada una: todo
      vuelve. Antes se perdía el primer paquete tras cada reapertura (data
      toggle desfasado por el cierre del driver CDC-ACM): ahora el lado USB
      queda abierto hasta que se desenchufa. Al enchufarlo en caliente dos
      veces no enumeró: desde entonces la placa reintenta sola.
- [x] **Raspberry Pi Pico** (2026-10-04): en BOOTSEL se montó en `/usb`
      como disco; copiar MicroPython v1.29.0 (.uf2) ahí la programó (el
      portal contesta error porque el disco se va antes de cerrar el
      archivo: es la señal de que tomó). Volvió como CDC-ACM y su REPL
      contestó comandos mandados desde la placa.
- [x] **Webcam** Logitech C270 (046d:0825, sin nombre declarado) en 25/27
      (2026-10-04): MJPEG 640x480 (su máximo en MJPEG), 14-19 cuadros/s en
      la app Cámaras, decodificar 4-5 ms por cuadro, escalar a 720x540
      16-29 ms, sin cuadros descartados; "funciona muy bien" (el usuario).
      Antes hizo falta: descriptores de configuración de hasta 4 KB (la
      librería traía 256) y sacar dos tablas de la pila de la tarea del
      driver UVC (se desbordaba al llegar la cámara: reinicio).
- [x] Pendrive con los búferes DMA del host en PSRAM: 6,1-6,4 MB/s (en
      RAM interna, 7,4). **Pero se volvió a RAM interna**: con PSRAM un
      CP2102 leía 400 KB/s de basura repetida (imposible por el cable) y
      cerrar el puerto en medio abortaba en el driver CDC-ACM (reinicio).
- [x] **Hub** de 7 puertos (dos chips de 4 encadenados) en 21/23 con el
      joystick (2026-10-04): entra en cualquier puerto y se lee. Visto: (a)
      una vez el hub contestó STALL a GET_PORT_STATUS justo tras encender
      sus puertos y quedó descartado hasta desenchufarlo (no se repitió en
      ~6 conexiones más); (b) 2 de 4 veces, al resetear el puerto del
      joystick (baja velocidad) se cayó el hub entero y volvió solo.
      Probablemente los 5 V que caen por los cables. Queda así: anda con
      hub, se recomienda cablear directo (el usuario no lo va a usar con
      hub; decisión del 2026-10-04).
- [ ] Varios pendrives detrás del hub (`/usb2`, `/usb3`).
- [x] **Placa de audio USB** GeneralPlus (1b3f:2008, 2026-10-04): salida 48
      kHz estéreo, micrófono 48 kHz mono y teclas de volumen (HID). La radio
      (MP3 44,1 kHz remuestreado a 48) sonó por auriculares y el parlante de
      la placa se calló; "suena limpio" (el usuario), 4 bloques de 10 ms
      perdidos en 12 s. Su micrófono en la Grabadora: 335 376 muestras en
      6,99 s (48 kHz, sin pérdidas), ruido de fondo media 74 pico 2944 (sin
      micrófono enchufado). Falta: un micrófono de verdad.
- [ ] Visto de paso: `E i2s_common: i2s_channel_disable … not enabled` al
      reabrir el códec para el sonido de las teclas; inofensivo, a limpiar.

**Módulos**
- [ ] Abrir y cerrar el bus I2C en cada vuelta.
- [ ] Más de 8 dispositivos en un puerto.
- [ ] Que los chips reales se identifiquen como supone el código: falta un
      SHT4x y un AHT20 de verdad (el INA219 y el AHT10, que antes se tomaba
      por AHT20, ya: 2026-10-19).
- [ ] Precisión contra un instrumento de referencia.

**Lienzo retro**
- [x] El escalado del PPA dejaba mal la primera fila de cada bloque: Atrapa
      (Lua) dejaba una raya por cada estrella que caía (2026-10-05). Desde
      ed96d74 escala la CPU por omisión (`retro_hw=1` en `/api/settings`
      vuelve al PPA). Medido por CPU: Atrapa 49,8 fps (escalar 0,25 ms),
      2043 a pantalla completa 29 fps (escalar 4,2-4,9 ms, refresco 15 ms);
      los dos se ven bien. `/api/sysmon` muestra el lienzo en `lvgl.retro`.
- [ ] Que el PPA acepte los buffers de LVGL.
- [ ] Que no haya costuras entre franjas.
- [ ] Jugar con dos dedos.

**Emulador**
- [ ] Anotar cuadros y tiempos de las otras consolas (NES, Game Boy, SNES,
      Mega Drive, Master System, PC Engine, Ataris, Lynx).
- [ ] Dos jugadores: uno en pantalla y otro en el teclado USB.
- [ ] Joystick USB en el emulador, y SELECT+START para el menú.

**Pinball 3D**
- [x] Casino Real a 60 fps (2026-10-17, a8951d8): el DMD redibuja sólo los
      puntos que cambian y la ruleta cambia de cuadro cada dos. Jugado por el
      usuario con la tragamonedas: 63-70 fps, 2-4,3 ms de dibujo (antes
      bajaba a 38-45 con picos de 16 ms).
- [ ] Jugar las seis mesas con joystick USB.
- [ ] Ajustar la dificultad con jugadores de verdad (tiempo por bola, outlanes).

**Bastión**
- [x] Jugada por el usuario en la placa (2026-11-20): "el sonido anda bien,
      la dificultad también" (los 37 efectos y los cinco temas son
      sintetizados y hasta ahí sólo se habían revisado con números). Ganó
      los tres sectores del primer mundo con el fuerte intacto (el jefe
      incluido) y el primero del segundo con 4 vidas de 20 ("con los
      voladores se complicó bastante"). Del registro, unos 40 minutos de
      juego: nunca menos de 60,9 fps, el cuadro más pesado 11,8 ms (38
      aliens, 385 mosaicos), 9,8 MB de PSRAM, ningún error.
- [ ] Lo que salió de esa partida, hecho en el simulador e instalado en la
      placa el mismo día (el `.so` nuevo registró bien; falta jugarlo ahí): los modos Supervivencia (oleadas sin fin, récord por mundo)
      y Libre (todo desbloqueado), la dificultad (más o menos créditos),
      el aviso de voladores antes de la oleada, y la Selva 1 y 2 un 10 %
      más livianas. El guardado pasa a la versión 2 leyendo el de la 1.
      Y del tercer mundo ("el Titán fue muy difícil y no soltaba monedas"):
      los jefes pagan 15 créditos por cada vigésimo de vida que pierden y
      100 al caer, en vez de 250 sólo al final. Y una galería con una ficha
      por alien, torre y mundo, que se abre al conocerlos (retratos
      grandes renderizados aparte; el pack común pasa a 15,9 MB).
- [ ] Supervivencia jugada por el usuario hasta la oleada 23 ("¿hay algún
      punto que me permita salir ganando?"): de ahí, en el simulador, una
      meta cada 20 oleadas (núcleos, créditos, un cuarto de la vida del
      fuerte y una estrella de tres) y "Retirarse y cobrar" en la pausa;
      antes, salir al mapa perdía el récord y los núcleos. Instalado. Esa
      partida terminó en la oleada 49 (4758 bajas); del registro: con 121
      aliens y 810 cosas en la lista, 27 fps (36 ms por cuadro, 31 de
      dibujo). Hasta unos cuarenta aliens sostiene los 60. La experiencia
      de una partida sin fin pasó a un tercio (esa dio 6379).
- [ ] Bastión con multitudes: bajar el dibujo de una oleada de más de
      100 aliens (27 fps medidos).
- [ ] Jugarla con joystick USB.
- [ ] Los mundos del final: oleadas de 50 por grupo, jefes, y una batalla
      con las catorce torres desbloqueadas (13,3 MB en el simulador, contra
      ~17 MB libres al abrir la app).
- [ ] La dificultad de los mundos del final con un jugador de verdad: la
      mide un bot (`apps/bastion/tools/harness.sh -c`) y los primeros
      sectores ya se jugaron bien.

## Pendientes anotados en la placa

- [x] **Traducciones al inglés** (visto en la placa en inglés, 2026-09-29;
      hechas el 2026-09-30 en 1b7c445, en/de completas; queda sólo lo del
      teclado de LVGL claro sobre la hoja oscura, en "Chicos" arriba):
  varios nombres de apps en el inicio siguen en castellano (Reloj, Red,
  Banco, Módulos, entre otros) y dentro de Ajustes hay textos sin traducir.
  Revisar que los nombres pasen por `N_()`/`_()` y que estén en el paquete de
  idioma (`tools/gen_lang.py`); se hace junto con la próxima compilación del
  firmware.
  Nuevos de las carpetas (2026-09-29): "Editar", "Nombre de la carpeta",
  "Carpeta vacía"; y el teclado de LVGL sale claro sobre la hoja oscura.
- [x] **Servicio del lienzo retro** (hecho en 15ff279), pedido por los juegos
      pasados a pantalla completa (2026-09-29): 2043 y Claude Jump dibujan y
      leen sus propios botones porque el servicio no alcanza.
  - En modo `OVERLAY`, un dedo sobre un botón también se informa como dedo del
    lienzo (se elige el primero que tocó): excluir de `aos_retro_touch()` y
    `aos_retro_tap()` los dedos que caen sobre un control.
  - Un flag `AOS_RETRO_LR_SPLIT`: IZQUIERDA abajo a la izquierda y DERECHA
    abajo a la derecha (a los lados de la píldora de pausa; en horizontal,
    uno por columna lateral).
  - A/B abajo a la derecha en vertical (hoy se centran si no hay control a la
    izquierda).
  - `docs/RETRO.md` sigue diciendo que los juegos fuerzan vertical y describe
    ARKANOS con slider y botón A: ya no es así.
- [x] **Claudito** (hecho: por filas que cambian) redibujaba casi todo el lienzo en cada cuadro (~9,6 pantallas
      por segundo, 15 % de un núcleo): pasar a rectángulos sucios.
- [ ] **2043** en la placa: ~24 fps (apunta a 30); sigue en "Del sistema"
      arriba.
- [x] **Pantalla de arranque de P4OS** (pedido del usuario, 2026-09-29): al
      arrancar se ven aparecer los íconos de las apps de a uno mientras se lee
      la tarjeta. Una animación de arranque (~5 s) que cubra hasta que el
      inicio esté completo. Se hace cuando haya más apps portadas, para medir
      cuánto tarda de verdad todo en estar cargado. Punto de partida medido:
      19 apps de la tarjeta registradas en 3,3 s (casi 2 s de eso es dar de
      alta los íconos, `aos_dynapp` "register"), más ~5 s hasta que el Wi-Fi
      conecta. Que termine cuando el escaneo termine, no por reloj.
      Hecho el 2026-09-30 (04c5309): la minimalista que eligió el usuario
      (P4OS en blanco sobre negro y una barra fina con el avance real del
      escaneo), y el inicio se arma una sola vez al final del escaneo: con
      40 apps el escaneo bajó de 8,3 s a 1,5 s y el sistema queda listo a
      los 4,2 s. Visto: sin hora real hasta que llega el SNTP ("--:--",
      "WED 31 DEC"): la placa no tiene chip RTC (HARDWARE.md), sólo el
      RTC interno del P4; queda la prueba 17 (si guarda la hora con una pila
      en H3).
- [x] **Pedidos al sistema de las apps portadas** (2026-09-29; hechos salvo
      el simulador, que sigue en "Del sistema" arriba):
  - `AOS_APP_FLAG_KEEP_AWAKE` sólo despierta la pantalla al abrir la app
    (`aos_ui.c`): que la mantenga despierta mientras la app esté al frente
    (Doom lo esquiva llamando a `aos_hal_activity()` cada 5 s).
  - Las apps que vuelcan directo al framebuffer no saben cuándo hay un panel,
    banner o el selector de apps encima, y los pisan: un
    `aos_ui_overlay_active()` o un aviso de pausa/reanudar.
  - Doom en la placa: 34 fps, volcado 7,1 ms. En una captura del framebuffer
    se vio un corte vertical entre dos cuadros (el PPA escribiendo mientras
    se lee): mirar si se nota como desgarro en el vidrio.
  - `aos_retro_begin()` borra `s.gen` con el `memset` (visto por Lua).
  - Simulador: `aos_hal_sim_link_tick()` no se llama nunca (el enlace del sim
    no entrega tramas) y `LUAI_MAXCCALLS=100` para `aos_lua` como en la placa.
  - Página `/lua` en el portal (sólo `components/aos_portal/web/app.js`, con
    la API de archivos que ya existe) y `/pixel`.
- [x] **Juegos acostados, techo del PPA** (medido con Monster Hop, 2026-09-29):
  parado va a 20 fps y acostado a 15,4, porque girar el cuadro de 1280x720
  con el PPA tarda 62 ms. Girarlo con la CPU cuesta más (~42 ms por núcleo,
  PSRAM). Hecho el 2026-09-29: tres framebuffers del panel con
  `aos_hal_display_back/flip` (parado 20 -> 22 fps, sin cortes; acostado
  sigue en ~15,5 porque el PPA y el dibujo se pelean la PSRAM). Falta: que
  una app consiga dos bloques de 20 KB de RAM interna para girar franjas
  con el PPA (32 ms el cuadro, medido); con franjas de 4 filas el PPA se
  cuelga.
