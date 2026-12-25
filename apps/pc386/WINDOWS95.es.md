# Instalar Windows 95 en PC 386

*[In English](WINDOWS95.md)*

De tu propio CD de Windows 95 a Windows andando en la placa, paso a paso,
para alguien que nunca lo instaló. Con P4OS no viene nada de Windows, y acá
nadie te lo puede dar: hace falta **tu propio CD y su clave**.

> **Hasta dónde está probado** (25/12/2026). Una sola edición: Windows 95
> OSR 2.5, en inglés, de un CD que arranca solo. Con otras ediciones e idiomas
> puede andar o no. Con esta guía se instaló **una vez en la placa**, del disco
> vacío al escritorio con sonido, sin cortes ni errores, y otra en el simulador
> de P4OS. Los tiempos grandes (la copia, el primer arranque, el total) son los
> de esa única instalación en la placa: en la tuya pueden cambiar. Los de cada
> paso hasta la copia están calculados.

## Qué hace falta

- El **CD de Windows 95** y su **clave** (está en la caja o en el certificado
  que venía con él). El instalador la pide.
- Una computadora con lectora de CD, para hacer una imagen del CD.
- La placa, con una **tarjeta microSD** que tenga **1,2 GB libres**: unos 600
  MB del CD y 500 del disco de la PC.
- La placa **enchufada a una fuente**. No con su batería sola: esto lleva unas
  dos horas, y un corte de luz en el medio es una PC apagada en el medio. Un
  powerbank de 10.000 mAh, cargado a medias y con el brillo en 20 a 30 %,
  alcanzó.
- Un teclado y un mouse USB o Bluetooth ayudan, pero con los de la pantalla
  alcanza.

**Qué trae la app**: la PC, su BIOS, el disco vacío ya con formato, y el
disquete para un CD que no arranca. **Qué no trae**: Windows, su clave, ni un
disquete de arranque de Microsoft.

## Antes de empezar: dejarla tranquila

- Mientras la PC está prendida, la app deja la pantalla encendida y la placa no
  se bloquea sola.
- **Una notificación o una llamada del teléfono ponen la PC en pausa**, y el
  menú de la app también. Cuando se van, la PC sigue desde donde estaba; la
  pantalla de la llamada espera hasta que la atendés, la rechazás o el teléfono
  se cansa.
- **Salir**, en el menú, apaga la PC como si la desenchufaras. Cortar la
  corriente de la placa, también. El botón BOOT de la placa sólo abre el menú.
- Para que no te corten en ese rato, silenciá las notificaciones: deslizá
  desde arriba para abrir el panel, y tocá el botón de la luna. Las llamadas
  pueden sonar igual.
- Si abriste el menú de la app, se vuelve a la PC con **Seguir**.
- No abras otras apps hasta terminar.

## El teclado y el mouse de la pantalla

Con un teclado y un mouse de verdad, son los de la PC. Con el dedo:

- **Mover la flecha**: deslizá el dedo sobre la pantalla de la PC, como en el
  touchpad de una notebook. Despacio, para apuntar; rápido, va más lejos. Lo que
  marca es la punta de la flecha. Si no la ves, está en un borde.
- **No dejes el dedo quieto antes de deslizar**: quieto un momento es como
  apretar el botón izquierdo, para arrastrar cosas.
- **Hacer clic**: con la flecha donde querés, un toque corto en cualquier parte
  de la pantalla de la PC. El clic cae donde está la flecha, no donde tocás.
- El botón **Mouse** cambia el teclado por un panel más grande para lo mismo,
  con los botones **Izquierdo** y **Derecho**.
- **Alt y una letra**: en **Teclado**, tocá **Alt**, soltalo (queda encendido) y
  tocá la letra. Para una mayúscula, lo mismo con **Shift**.
- **PgUp** y **PgDn**, abajo a la derecha, suben y bajan una página.

Las fotos de la app en esta guía están con la app en inglés; los botones están
en el mismo lugar.

## 1. La imagen de tu CD

Una imagen es un solo archivo con todo lo que tiene el CD. Su nombre tiene que
terminar en `.iso`: ponele `win95.iso`.

**En una Mac.** (Probado con el mismo CD: la imagen sale igual, byte por byte.)

1. Poné el CD. Su ícono aparece en el escritorio.
2. Abrí **Utilidad de Discos** (en Aplicaciones, Utilidades) y hacé clic en el
   CD, en la lista de la izquierda.
3. En la barra de menús, **Archivo, Nueva imagen, Imagen de "..."**.
4. En **Formato**, elegí **Máster de CD/DVD**. Guardala.
5. El archivo termina en `.cdr`. Cambiale el nombre a `win95.iso` y aceptá el
   cambio de extensión.

**En Linux.** (No lo probamos.)

1. Poné el CD.
2. En una terminal: `dd if=/dev/sr0 of=win95.iso bs=2048 status=progress`

**En Windows.** (No lo probamos.) Windows abre imágenes pero no las hace: hace
falta un programa gratuito, como InfraRecorder o ImgBurn.

1. Poné el CD.
2. En ImgBurn, elegí **Create image file from disc**. En InfraRecorder,
   **Read Disc**.
3. Elegí una carpeta, ponele `win95.iso` y empezá.

**Revisala**: el archivo pesa cientos de MB, y con doble clic se abre un CD con
una carpeta **WIN95**. Si esa carpeta no está, no es el CD de Windows 95.

## 2. La imagen a la tarjeta

1. Abrí **PC 386** en la placa una vez, y salí: crea su carpeta en la tarjeta.
   Después apagá la placa y poné la tarjeta en la computadora.
2. Copiá `win95.iso` en la carpeta **pc386** de la tarjeta.
3. Expulsá la tarjeta, volvé a ponerla en la placa y prendela.

También se puede por Wi-Fi, desde el portal, pero es lento: 600 MB llevan cerca
de media hora, contra unos minutos en un lector de tarjetas.

## 3. El disco y el CD

1. Abrí **PC 386**. Dice que no hay ningún disco puesto.
2. Tocá **Discos**, debajo de la pantalla de la PC.
3. Bajá hasta **Crear un disco vacío** y tocá **500 MB**, una sola vez. Lleva
   unos segundos y el menú vuelve arriba: en **Unidad**, **Disco 1**, dice
   `disco1.img` en letras grandes. Ya está puesto.

   <img src="../../docs/img/pc386-guide-1.png" width="300" alt="La pestaña Discos, más abajo: Arrancar primero de, en Disco; Crear un disco vacío, de 1,44 MB a 1 GB; e Instalar Windows 95 (la app en inglés)">

   Con 250 MB alcanza, si en la tarjeta hay poco lugar y tu CD arranca solo;
   si no arranca hacen falta los 500. Con 50 MB no.
4. Arriba de todo, en **Unidad**, tocá **CD**. (Más abajo hay otro **CD**, en
   **Arrancar primero de**: ese no.)
5. Tocá **win95.iso**. Su nombre queda en letras grandes.

   <img src="../../docs/img/pc386-guide-2.png" width="300" alt="La pestaña Discos: en Unidad está elegido CD, y entre los CD, win95.iso">
6. Debajo, **Arrancar primero de** tiene que estar en **Disco**. Ya está así,
   si no lo cambiaste. Dejalo, ahora y después de instalar, y dejá también el CD
   puesto.
7. Tocá la pestaña **PC**, y ahí **Apagar y prender**.

   <img src="../../docs/img/pc386-guide-3.png" width="300" alt="La pestaña PC: Seguir, Reiniciar, Apagar y prender, resaltado, y Salir">

## 4. El instalador, hasta la licencia

La PC muestra unas letras blancas (`SeaBIOS`, `Press ESC for boot menu`): no hay
que apretar nada. No encuentra nada en su disco y sigue con el CD: `Starting
Windows 95...`. El instalador habla el idioma de tu CD; acá van los textos en
inglés.

1. Pasan unas líneas sobre el CD. En menos de un minuto hay una pantalla azul,
   **Microsoft Windows 95 Setup, Welcome to Setup**. Apretá **Enter**.

   Si en cambio dice `No bootable device`, tu CD no arranca solo: andá a
   [el CD que no arranca](#el-cd-que-no-arranca).
2. Unas líneas, y la última es "To continue, press ENTER": va a revisar la PC.
   Apretá **Enter**. Pasa la revisión y después "Copying files needed
   for Windows Setup...": un minuto y medio en total.
3. Una imagen azul oscura con una ventana chica, **Welcome to Windows 95
   Setup!** Apretá **Enter**, que es su botón **Continue**. (Los "30 a 60
   minutos" de los que habla son para una PC de la época. Acá toma casi
   dos horas.)
4. "Setup is now preparing the Windows 95 Setup Wizard", con una barra. Lleva
   unos **7 minutos** y a veces se queda quieta: pasados los 3 minutos va por el
   21 %. Dejala. Cada tanto el botón **Discos** de la app se pone naranja y dice
   **Guardando**: es la PC que escribe en la tarjeta, y va a pasar todo el tiempo.
5. **Software License Agreement**, la **licencia**. Leela: con **PgDn** se baja.
   Acá no uses Enter. Con **Yes** (un clic, o Alt y la Y) la aceptás y la
   instalación sigue; con **No** termina ahí.

Desde que la prendés hasta la licencia hay unos **9 minutos**. Hasta que empieza
la copia, en la placa, fueron **18**, contando lo que se tarda en leer, contestar
y escribir la clave.

## 5. Las preguntas

1. **Windows 95 Setup Wizard**, con las tres partes de la instalación. Apretá
   **Enter**, que acá y en las páginas que siguen es **Next** (siguiente).
2. **Choose Directory** (la carpeta): está marcada `C:\WINDOWS`. **Enter**.
3. **Preparing Directory**. Trabaja solo, unos **3 minutos**. Mientras **Next**
   está en gris no hay que apretar nada: Enter sería **Cancel**. Si pregunta si
   querés salir, decile que no.
4. **Setup Options** (el tipo de instalación): está marcada **Typical**.
   **Enter**.
5. **Certificate of Authenticity**: tu **clave**. Escribí los números de
   corrido, sin los guiones: pasa solo de un casillero al otro. Después,
   **Enter**. Si se queda en la página, hay algún número mal: hacé clic en el
   casillero, borralo con la flecha de borrar y escribilo de nuevo. (Probamos
   sólo una clave de este formato: `12345-OEM-1234567-12345`.)
6. **User Information**: escribí un nombre, el que quieras, y **Enter**. La
   empresa puede quedar vacía.
7. **Analyzing Your Computer** (va a buscar las partes de la PC), con una lista
   de dos casillas. **Marcá "Sound, MIDI, or Video Capture Card"**, con un clic
   en su cuadradito, y fijate que quede con una tilde: así Windows va a tener
   sonido. **Network Adapter** dejala sin marcar: esta PC no tiene placa de red.
   **Enter**. Busca unos **2 minutos**, con una barra. Mientras busca no aprietes
   nada: Enter sería **Cancel**. La pantalla dice que, si el disco queda quieto
   mucho tiempo, apagues la PC: antes de eso esperá 20 minutos.
8. **Windows Components**: está marcado "Install the most common components"
   (lo más común). **Enter**.
9. **Startup Disk** (un disquete de arranque): esta hay que cambiarla. Hacé
   clic en **No, I do not want a startup disk** (o Alt y la N) y después
   **Enter**.
10. **Start Copying Files**. **Enter**, y no pregunta nada más por un buen
    rato. Primero se queda cerca de **un minuto y medio** en "preparing to copy
    files", sin barra y sin tocar el disco: no se colgó.

## 6. La copia

Una barra, abajo, va de 0 a 100 %, con dibujos que cuentan qué hace Windows.
En la placa llevó **72 minutos**: es el momento de dejarla tranquila y enchufada.
**No aprietes ninguna tecla mientras copia**: Enter sería **Exit**, salir.

**La barra no avanza pareja, y no es que se colgó.** Empieza rápido, al 15 %
parece que se frena, y del 80 % en adelante vuelve a ir lenta. Así fue en la
placa:

| Minuto | 1 | 2 | 5 | 18 | 32 | 46 | 69 | 72 |
|---|---|---|---|---|---|---|---|---|
| Barra | 5 % | 15 % | 17 % | 33 % | 60 % | 80 % | 98 % | fin |

Al final aparece **Finishing Setup**. Dice que saques los discos: no hace falta,
dejá el CD puesto. Apretá **Enter**, sobre **Finish**. Puede
decir "Setup detected a disk in your floppy disk drive" (que hay un disquete
puesto): no hay que hacer nada, **Enter** otra vez. La PC reinicia sola.

## 7. El primer arranque

1. Dice `Starting Windows 95...` y después muestra las nubes. Lleva unos **15
   minutos** en total, sin preguntar nada:
   - Los primeros **11**, más o menos, son un fondo azul y negro con el reloj de
     arena y **la imagen quieta**. Está trabajando con el disco: dejala.
   - Recién después sale una lista que avanza sola: el Panel de control, el menú
     Inicio, la ayuda.
2. **Date/Time Properties**, con un mapa: la flechita de la lista de arriba la
   abre, y las de su costado la suben y la bajan. Elegí tu huso horario y apretá
   **Close**; **Apply** no hace falta.
3. **Add Printer Wizard** (una impresora): hacé clic en **Cancel**. Acá no uses
   Enter, que es **Next**.
4. "Setup has finished configuring your system. You must restart your
   computer" (terminó, y hay que reiniciar): **OK**. Reinicia una vez más. Desde
   el mapa hasta el escritorio son menos de 5 minutos.
5. El escritorio, con **Start** abajo y un **parlante** chiquito al lado del
   reloj. Windows 95 está instalado.

Ahora apagala una vez, como dice en [todos los días](#todos-los-días), y hacé
una [copia del disco](#todos-los-días): con ella no tenés que pasar por esto
nunca más.

En total, desde que se prendió hasta el escritorio, en la placa fue **1 hora y 50
minutos**. Es una sola instalación: contá unas dos horas, y no te preocupes
si la tuya lleva más.

## El CD que no arranca

Muchos CD de Windows 95 venían con un disquete, porque el CD solo no
arrancaba. Ese disquete no te hace falta: la app trae uno propio, con FreeDOS y
un programa que copia la carpeta **WIN95** del CD al disco rígido y abre el
instalador desde ahí.

1. Hacé todo [el disco y el CD](#3-el-disco-y-el-cd), si no lo hiciste ya. Por
   este camino el disco tiene que ser de **500 MB**: la copia queda en él.
2. En **Discos**, **Unidad**, tocá **Disquete**, y después
   **p4os/cdsetup.img**.
3. En la pestaña **PC**, tocá **Apagar y prender**.
4. La PC prueba con el disco, después con el CD, y arranca del disquete.
   Pregunta `Start now[Y,N]?` (¿empezar?). Apretá la **Y**.
5. Cuenta los archivos que copia: `57 of 216`. Con 130 MB tendría que llevar
   unos 6 minutos. Si se corta, repetí los pasos 3 y 4: sigue desde el archivo
   en el que estaba.
6. El instalador se abre solo, en una pantalla negra: seguí desde el paso 2 de
   [el instalador](#4-el-instalador-hasta-la-licencia).

Está probado hasta la licencia, con un CD de OSR 2.5 al que se le sacó el
arranque. Si el programa dice `The CD has no folder WIN95`, no es un CD de
Windows 95.

## Todos los días

**Apagarla.** Siempre desde Windows: **Start**, **Shut Down** (no
**Suspend**, que está justo arriba), y **Yes**: "Shut down the computer" ya está
marcado. En unos segundos la PC se apaga sola y la app dice "La PC se
apagó sola". Recién ahí salí de la app.

**Prenderla.** Al abrir PC 386 se prende sola. Si la app ya está abierta y la PC
apagada: **Menú**, **PC**, **Apagar y prender**.

**Si se cortó** (la batería, la luz, un Salir sin querer): volvé a prenderla.
Windows corre **ScanDisk** solo, unos 2 minutos, y sigue.

**Una copia de todo.** Con Windows cerrado y la placa apagada, poné la tarjeta
en la computadora y copiá `pc386/disco1.img` en otro lado. Ese archivo es la PC
entera. Para volver atrás, copialo encima del otro. Tiene adentro tu clave: no
se lo des a nadie.

**Disquetes.** Windows ve la disquetera sólo si había un disquete puesto cuando
se prendió la PC. Sirve uno vacío: en **Crear un disco vacío**, **1,44 MB**.

## Si se cortó en medio de la instalación

No se pierde nada más que tiempo. Volvé a prender la PC, con **Arrancar primero
de** en **Disco**, como siempre.

- **Si no había terminado la copia**, arranca otra vez del CD, en la pantalla
  azul **Welcome to Setup**:
  1. Apretá **Enter** como la primera vez. ScanDisk encuentra los restos del
     corte: elegí **Save** (Enter) y, cuando ofrezca un disquete para deshacer,
     **Skip Undo** (la letra S).
  2. Vienen de nuevo **Welcome** y la licencia.
  3. **Safe Recovery** (recuperación segura): está marcado "Use Safe Recovery".
     Dejalo así y apretá **Enter**.
  4. Las mismas preguntas, pero menos: no pregunta la carpeta ni vuelve a buscar
     la placa de sonido. Sí pide la **clave**, tu nombre y el **disquete de
     arranque** (elegí No, como antes).
  5. La copia. Repasa los archivos desde el principio, así que contá casi todo
     el tiempo de nuevo. De ahí en más es todo
     [como en el primer arranque](#7-el-primer-arranque).
- **Si ya había terminado la copia**, durante el primer arranque, arranca el
  disco y Windows debería seguir solo.

El primer caso está probado con dos cortes, más o menos al 40 % y al 80 % de la
copia: los dos terminaron en el escritorio, con sonido. El segundo no lo
probamos. Si algo sale mal en cualquiera de los dos, la salida es un disco nuevo
de 500 MB, desde [el disco y el CD](#3-el-disco-y-el-cd). El viejo se puede
borrar de la tarjeta.

## Si Windows no tiene sonido

Si la casilla de la placa de sonido quedó sin marcar, no hay un parlante al
lado del reloj. Con `win95.iso` en su unidad:

1. **Start, Settings, Control Panel**, y ahí **Add New Hardware**.
2. **Next**, otra vez **Next** con **Yes** marcado, y **Next** una vez más.
   Busca unos 3 minutos.
3. **Finish**. Si pide el disco "Windows 95 Disk11", apretá **OK**: ese disco es
   tu CD.
4. En **Copy files from** dice `X:\WIN95`. Escribí `D:\WIN95` en su lugar y
   apretá **OK**. La barra se queda en 0 % unos minutos. Mientras tanto no
   aprietes Enter: sería **Cancel**.
5. Cuando la ventana se cierra, reiniciá: **Start, Shut Down, Restart the
   computer, Yes**. Ahora sí está el parlante.

## Cuando algo sale mal

| Qué ves | Qué hacer |
|---|---|
| `No bootable device. Retrying in 60 seconds.` | El CD no está en su unidad, no es `win95.iso`, o no arranca solo. Mirá en **Discos, Unidad, CD**; si está, [usá el disquete](#el-cd-que-no-arranca). |
| `win95.iso` no está en la lista | Tiene que estar en la carpeta `pc386` de la tarjeta y terminar en `.iso`. Algunas computadoras esconden el final, y puede ser `win95.iso.cdr`. |
| El instalador pregunta si prepara el disco, o por "large disk support" | El disco no se creó en el menú de la app. Anda igual: apretá Enter cada vez, y reinicia una vez más. |
| "Low Disk Space" | El disco es chico. Creá uno de 500 MB, elegilo en **Disco 1**, y empezá de nuevo desde [el disco y el CD](#3-el-disco-y-el-cd). |
| No encuentra un archivo, al 38 % o en otro punto | Lo vimos cuando en el disco había sólo una parte de la carpeta `WIN95` del CD. Usá el CD entero, o el disquete de la app, que copia todo. No saltees archivos. |
| La imagen no se mueve hace rato | Puede estar trabajando. Si en 20 minutos no cambia nada, abrí el menú, **PC**, **Reiniciar**, y mirá [si se cortó](#si-se-cortó-en-medio-de-la-instalación). |
| "Label a disk Windows 95 Startup Disk and insert it into drive A:" | En **Startup Disk** quedó marcado el sí. Apretá **Cancel** y después **OK**: sigue con la copia. |
| `Invalid system disk` | El disco no se creó en el menú de la app, y la instalación se cortó. En **Discos**, poné **Arrancar primero de** en **CD**, y volvé a **Disco** cuando termine la copia. |
| ScanDisk arranca solo | La PC se apagó sin cerrar Windows. Dejalo terminar. |
