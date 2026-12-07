# USB: el traductor de transacciones (TT), en una rama aparte

Estado al 2026-12-07: **no empezado**. El usuario lo quiere hacer y
probar en una rama propia, en la sesión de firmware, después de la 0.38:
para la versión siguiente, o cuando estén terminadas las pruebas que
quedan. Este archivo deja el camino listo.

## El problema

Un teclado, un mouse o un joystick (baja velocidad, 1,5 Mbit/s) o un
adaptador serie (velocidad completa, 12 Mbit/s) enchufados en un hub de
alta velocidad (USB 2.0) en el puerto 25/27 no andan. El hub les habla en
su velocidad, pero el host le tiene que hablar al hub en alta velocidad
con **transacciones partidas** (*split transactions*): un "empezá" (SSPLIT)
y, más tarde, un "terminá" (CSPLIT) por cada transferencia. Eso es lo que
el hub llama su traductor (TT). La librería USB de Espressif (`components/usb`,
nuestra copia de la IDF 5.5) no las hace: `hub.c` los rechaza con "Connected
device is LS, transaction translator (TT) is not supported".

Hoy:

- En 21/23 (velocidad completa) anda: ahí el hub trabaja a 12 Mbit/s y no
  hace falta el traductor.
- Desde 2026-12-07 el rechazo se ve: Ajustes, USB, el analizador y
  `/api/usb` (`refused`) dicen qué puerto del hub tiene un dispositivo que
  no se puede usar, y por qué (`aos_hal_usb_refused`, `docs/USB.md`).

## Lo que ya está preparado

- `components/usb/hub.c`: el rechazo está bajo `P4OS_USB_TT` (0). En la
  rama se compila con 1 para que la librería deje pasar al dispositivo y
  lo enumere detrás del hub.
- El gancho `aos_p4_usb_hub_refused()` y el aviso quedan como están: con
  el traductor andando no se llaman más.

## Lo que hay en el chip

La controladora es una DWC2 de Synopsys (DWC_otg). Sus canales tienen el
registro **HCSPLT** (`usb_dwc_hcsplt_reg_t` en
`soc/esp32p4/include/soc/usb_dwc_struct.h`): `prtaddr` (el puerto del
hub), `hubaddr` (la dirección del hub), `xactpos` (para OUT isócronas
partidas), `compsplt` (0 empezar, 1 terminar) y `spltena` (prenderlo). El
driver de la IDF (`components/usb/hcd_dwc.c` sobre `hal/usb_dwc_hal.c` y
`hal/esp32p4/include/hal/usb_dwc_ll.h`) nunca los escribe.

## Las dudas a resolver primero

1. **El modo DMA.** La IDF usa el DMA por listas de descriptores (*scatter
   gather*, las QTD de `usb_dwc_hal.c`). Hay que ver en el manual de la
   DWC2 y en el driver de Linux (`drivers/usb/dwc2`) si las transacciones
   partidas andan en ese modo o piden el DMA por búfer (*buffer DMA*), que
   el driver de Linux usa para esto. Si es lo segundo, el canal de un
   dispositivo detrás de un TT tiene que usar el otro modo, sin cambiar
   los demás canales.
2. **Lo que trae este chip.** Leer GHWCFG2, GHWCFG3 y GHWCFG4 en la placa y
   anotarlos acá: canales, modos de DMA y si se compiló con soporte de
   hubs.
3. **El tiempo.** Las periódicas (las interrupciones de un teclado) tienen
   que empezar el SSPLIT en un microcuadro y el CSPLIT dos o tres
   microcuadros después, dentro del mismo cuadro de 1 ms. Las de control
   y bulk no tienen horario: CSPLIT hasta que el hub deje de contestar
   NYET.

## Los pasos, en la rama

1. Leer los GHWCFG y anotarlos (un log al prender el host).
2. Lo más chico: con `P4OS_USB_TT` en 1, **control** a un teclado detrás
   del hub en 25/27, sólo `GET_DESCRIPTOR`. Con eso se enumera y aparece en
   la lista.
3. **Interrupción IN**, el teclado escribiendo (`aos_usb_hid_p4.c` sin
   cambios). Después un mouse y un joystick.
4. **Bulk** a velocidad completa: un adaptador serie (CH340, CP210x) o un
   Arduino detrás del hub.
5. Las isócronas (una placa de sonido de velocidad completa detrás del hub)
   quedan para después, o fuera.

Cada paso, en la placa del usuario, con su permiso, y sin romper lo de alta
velocidad: un pendrive y la webcam en el mismo hub tienen que seguir
andando igual. Y siempre se prueba también lo de antes: un teclado directo
en 25/27, el hub en 21/23.

## Lo que hace falta del usuario

Un hub USB 2.0 con fuente (ya lo tiene), un teclado y un mouse USB comunes,
un adaptador serie y un pendrive, todos en el mismo hub en 25/27.
