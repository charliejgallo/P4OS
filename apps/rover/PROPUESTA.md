# Propuesta: un todoterreno armado en planetas desconocidos

Primera vuelta, para decidir el estilo antes de hacer el juego entero
(2026-12-05). Decidido todo con el usuario el mismo día y hecho el juego
entero: lo que quedó está en `README.md`. "Reconocimiento" pasó a llamarse
"Patrulla" (no entraba en las tarjetas). La carpeta y el id (`apps/rover`, `demo.rover`) son de
trabajo: quedan aunque cambie el nombre, como `piratas` con Corsario.

## Nombre

**Explorador** (elegido por el usuario el 2026-12-05; en inglés, *Explorer*).
Se habían propuesto también Baqueano y Rover.

## El vehículo

Un todoterreno abierto con jaula antivuelco y una torreta de dos caños
atrás, que gira sola, aparte del rumbo. Cuatro ruedas con resorte cada una:
la caja se inclina con el terreno, las de adelante doblan, levanta polvo
(nieve en Escarcha, esporas en Espora). Las armas se calientan si se
dispara de corrido. De noche, faros y barra de luces.

## Los mundos

Cada planeta se arma desde una semilla al entrar (como las islas de
Corsario), con su cielo, su luz, su líquido y sus cosas.

| Planeta | Cómo es | Enemigos de la casa | En la muestra |
| --- | --- | --- | --- |
| **Óxido** | desierto rojo de día: mesas con paredes en capas, cañones, cráteres, dunas, agujas de piedra; dos lunas chicas | marcianitos | sí |
| **Escarcha** | hielo violeta al atardecer, lagos de metano, agujas y cristales de hielo, grietas; un gigante con anillos en el cielo | robots | sí |
| **Espora** | noche de hongos gigantes que brillan, musgo luminoso, charcos de ácido verde; luna verde y nebulosa | arañas gigantes | sí |
| **Brasa** | volcánico: ríos de lava, ceniza, cielo rojo oscuro | robots de fundición, gusano de lava | no |
| **Prisma** | llanura blanca de cristales, dos soles, poca gravedad (saltos largos) | platillos, colmena | no |

## Los enemigos

- **Marcianitos** verdes con traje plateado, casco burbuja y pistola de
  rayos: en grupo, guardan distancia y te rodean.
- **Robots caminantes** de tres metros: lentos, blindados, cañón en cada
  brazo. Una versión pesada con escudo.
- **Arañas gigantes**: rápidas, vienen derecho y muerden; nidos que largan
  arañitas.
- **Platillos voladores**: dan vueltas y disparan desde el aire; en las
  escoltas tratan de abducir lo que protegés.
- Jefes, uno por planeta: gusano de arena, robot titán, reina araña,
  nave nodriza al final.
- Además: torretas, minas, drones.

## Las misiones

Cuatro o cinco por planeta, con estrellas que abren el siguiente (como
Corsario), y un jefe al final:

- **Cacería**: eliminar a N invasores (la de la muestra).
- **Escolta**: llevar un científico, un camión o una sonda hasta la base.
- **Defensa**: proteger una antena o la base de oleadas.
- **Supervivencia**: aguantar unos minutos con oleadas cada vez más grandes.
- **Rescate**: juntar astronautas varados y volver a la nave a tiempo.
- **Reconocimiento**: puntos de control contra reloj por el terreno.
- **Recolección**: juntar cristales o combustible mientras te atacan.
- **Modo libre**: el planeta sin fin, enemigos que vuelven, cajas con
  créditos y la base para mejorar.

## Las mejoras

Con los créditos de las misiones, en el taller de la base:

- **Rendimiento**: motor (velocidad), suspensión (trepar y saltar más),
  cubiertas (agarre y giro), blindaje, turbo.
- **Armamento**: cadencia y enfriamiento del cañón, cañón doble o
  cuádruple, plasma (daño en área), cohetes guiados, arco eléctrico, minas,
  escudo.
- **Estéticas**: pintura, franjas y calcos, llantas, color de los faros y
  de los disparos, el banderín de la antena, la bocina.

## Los controles

- **Táctil, acostada**: una palanca redonda maneja, como la de Planeo: su
  base aparece donde se apoya el pulgar izquierdo (arriba acelera, abajo
  frena y da marcha atrás, los costados doblan, cuanto más lejos más
  fuerte). La cruceta derecha apunta la torreta hacia donde se inclina
  (arriba es adelante del vehículo) y dispara mientras se la mantiene.
  Pausa y cámara en las esquinas de arriba; en la muestra, la pausa tiene
  "Otro planeta". Los textos "MOVER" y "APUNTAR Y DISPARAR" salen sólo la
  primera vez que se juega, cuatro segundos; después lo dice la pausa, que
  es también la ayuda.
- **Joystick** (`aos_pad.h`): palanca izquierda o cruz maneja; la palanca
  derecha apunta y dispara (ejes Z/Rz o Rx/Ry, la que tenga el mando); A
  dispara hacia donde mira la torreta; L y R la giran (para mandos sin
  segunda palanca, y para el celular como mando); B la cámara; START pausa.
- **Teclado**: WASD maneja, las flechas apuntan y disparan, espacio
  dispara, C la cámara, P pausa, M otro planeta.

## La técnica (lo de Corsario)

- Cuadros de 426 × 240 que la PPA lleva a la pantalla al costado del
  dibujo, con tres buffers.
- El suelo y el cielo por columnas, el resto por filas, repartidos entre
  los dos núcleos y balanceados en cada cuadro.
- Todos los triángulos del cuadro (vehículo, bichos, hongos, cristales) en
  una sola lista ordenada por radix.
- Senos de una tabla para las animaciones (ruedas, patas, torreta).
- Sin muestras donde nada puede verse (la cota de lo más alto del planeta).
- Registro de fps por partes cada 5 s, en dos líneas.
- Memoria: todo en PSRAM (7 MB con el planeta hecho). `rover.so` pesa
  96 KB, 102 símbolos.

**Medido sólo en la Mac** (simulador): 8 a 22 ms por cuadro,
lo más caro en Espora por el bosque de hongos (hasta 3000 triángulos). En
la placa no está medido; la primera prueba diría si hace falta achicar
los hongos lejanos.

## Para decidir juntos

1. ~~El nombre~~: Explorador.
2. ~~La cruceta derecha~~: dispara sola mientras se apunta (como está).
3. ~~La cámara~~: detrás del vehículo, con dos alturas como Corsario
   (cerca y baja, lejos y alta); el botón de arriba a la derecha (o B en
   el joystick, C en el teclado) cambia, y queda guardada.
4. ~~Cuántos planetas~~: los cinco en la primera versión (faltan Brasa y
   Prisma).
5. ~~Tono~~: arcade (muchos enemigos, el blindaje se recupera solo, se
   avanza rápido).

## Las muestras y el prototipo

Las capturas están en las notas de la sesión (`rover-muestra-*.jpg`). El
prototipo corre en el simulador:

```
cd sim && cmake -B build-rover -DCMAKE_BUILD_TYPE=Release -DP4OS_SIM_APPS="hello_app;rover" && cmake --build build-rover -j8
```

- `RV_WORLD=0..2` abre en ese planeta; `RV_AUTO=1` maneja solo;
  `RV_STAGE=1` avanza derecho con los enemigos adelante (2: quieto);
  `RV_SHOWCASE=1` la vitrina; `RV_CAM=1` la cámara baja de costado;
  `RV_VIEW=1` la cámara alta;
  `RV_SPEED=n` n veces más rápido.
- En la placa, un `rover_dev.txt` con `auto` en la carpeta de datos de la
  app maneja solo, para medir.

Falta, para después del visto bueno: menús, las demás misiones, mejoras,
sonido (`aos_hal_snd_open`), traducciones, la ficha de la Tienda y sus
capturas en inglés, el README.
