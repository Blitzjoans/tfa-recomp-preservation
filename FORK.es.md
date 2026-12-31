# Qué cambia en este fork

[English](FORK.md) · [README, con imágenes](README.es.md) · [Cada cambio, para desarrolladores](docs/CHANGES_FOR_THE_DECOMP.es.md)

Esto es un fork de [kayliox/transformers-armada-recomp](https://github.com/kayliox/transformers-armada-recomp), la recompilación
estática de *Transformers* (PlayStation 2, 2004). Parte de la versión 1.0.9 del original. La recompilación, el motor gráfico y el
sonido son obra del proyecto original. Esta página cuenta lo que se ha añadido o cambiado aquí.

La idea es conservar el juego tal como era en las máquinas que la gente tiene hoy: un modo PS2 fiel junto al de PC, un modo para la
Steam Deck, una versión de Android y los primeros pasos de una de PS Vita.

**Aquí no está el juego**, ni en las descargas: llevan el programa, y la parte que sale del disco la crea cada aparato con el disco de
su dueño ([game_module/README.md](game_module/README.md)). Un programa compilado a mano, con `setup.ps1` o `android/build_apk.py`, sí
lleva código del juego dentro y es solo para quien lo hace.

## De un vistazo

| Dónde | Estado |
|---|---|
| PC con Windows | Funciona. Direct3D 12 como en el original, y Vulkan como opción |
| Steam Deck | Funciona con Proton, con su propio modo |
| Steam Machine | Tiene su propio modo, sin probar en una de verdad |
| Android | Funciona en el único móvil en que se ha probado (Snapdragon 8 Gen 5, Adreno 829) |
| PS Vita | Un experimento, no se puede jugar: dibuja el cuartel general en un emulador, a una imagen por segundo más o menos |
| Linux nativo | Como en el original. Los scripts aceptan ya el disco europeo; sin compilar desde estos cambios |

Todo se ha hecho y probado con el **disco europeo (SLES-52388)**. El americano (SLUS-20668) debería compilar como antes, pero nadie
lo ha probado con estos cambios.

## Modos de juego

La fila **Modo**, arriba en la primera página de F1, cambia de uno a otro durante la partida: el juego se reinicia en el otro modo y sigue en el mismo sitio. Cada modo
guarda sus propios ajustes y todos comparten las partidas.

- **PC** (en Android se llama *Móvil*): el aspecto del port original, con lo que se cuenta abajo.
- **PS2:** como en la consola. 30 imágenes por segundo, 4:3, y las texturas, letras, árboles, distancias, mira, controles y sonido
  del disco, con los extras del port apagados. F1 > Pantalla > *Extras del menú principal* quita también las filas añadidas del menú
  principal, *Salir del juego* incluida: quedan las cuatro del disco.
- **Original de PS2**, en F1 > Gráficos > Escala de dibujo, dibuja con los píxeles de la consola (512x448) en cualquier modo. En el
  modo PS2 la escala automática parte de ahí y solo baja.
- **PS2 a 50 Hz:** la pregunta de 50 / 60 Hz del disco vuelve a servir. A 50 Hz el juego europeo va a 25 imágenes por segundo con sus
  propios vídeos, y la velocidad del juego es la misma.
- **Steam Deck:** se elige solo en una Deck. 1280x800 (16:10) en su pantalla, y cualquier monitor o tele como en un PC, aunque lo
  cambies jugando. Enseña los botones del mando, nunca teclas.
- **Steam Machine:** pantalla completa, calidad alta y FSR 3 / 4 con pantalla 4K.

## Android

- El juego entero como aplicación: Vulkan, mandos por Bluetooth o USB, controles táctiles y cinco idiomas.
- Las imágenes por segundo siguen a la pantalla del móvil; también hay límites fijos y sin límite. Baja a 60 si el móvil se calienta
  o no llega.
- El tamaño del dibujo se ajusta solo a lo que da la gráfica, y cada pasada carga únicamente la parte de la imagen que toca.
- Le pide menos al móvil cuando se templa, antes de que el móvil se frene solo.
- Los controles táctiles enseñan los botones del mando de la PS2. Al conectar un mando, salen los suyos.
- Con teclado y ratón conectados se juega como en el PC, también en el modo PS2: se quitan los controles táctiles, el ratón mueve la
  cámara y señala en los menús, y los avisos enseñan las teclas. Al tocar la pantalla con el dedo, los controles vuelven.
- El juego se instala dentro de la app con la imagen de tu disco o con un `.zip` que la lleve.
- Sonido hasta el 200 % con limitador, y un registro que se puede compartir si algo falla.
- Necesita Android 13 y una gráfica con lo que pide [android/README.md](android/README.md). A casi todas las Mali les falta algo.

## Gráficos

Cada cosa tiene su propia fila en F1.

- **El escenario que cambia de detalle** (puentes, templos, ruinas, escaleras) ya no salta de un modelo a otro. Tres opciones:
  *Original*, *Con tramado* (ligero y siempre macizo) y *Morph* (una forma se convierte en la otra).
- **Los árboles** pasan de imagen a modelo 3D píxel a píxel.
- **Desenfoque de movimiento:** el de la PS2, que el motor del port no dibujaba, y uno breve y opcional al transformarte.
- **Filtro CRT:** tele con cable AV, tele con euroconector, monitor de estudio o monitor de ordenador, con intensidad, cristal curvo,
  tamaño de los puntos (por sí solo más grande en un móvil, donde no llegaban a verse) y líneas gruesas.
- **Partículas suaves:** el agua pulverizada, la niebla, el humo, los disparos, los destellos y las explosiones se difuminan donde tocan
  una pared, el suelo o el agua en vez de cortarse en línea recta. Una sola fila para todo, en F1 > Gráficos > Efectos.
- **El FSR** se explica solo: cuál funciona ahora, cuáles admite tu gráfica y un botón para activarlo. FSR 1 va también en Vulkan.

## Rendimiento

- **La hierba** se genera en la gráfica también en Vulkan, y solo la que se ve.
- **Los objetos tapados** por paredes y colinas no se dibujan (opcional).
- **Resolución horizontal:** menos píxeles a lo ancho y todas las líneas; más nítido que bajar los dos ejes.
- Búferes internos exactos, objetos diminutos a lo lejos fuera y sin margen más allá de los bordes (opcionales).
- El nivel *Bajo* lo activa todo, y cada cosa se puede devolver por separado. En una gráfica integrada AMD a 1280x800 y escala
  completa, *Bajo* pasó de unos 13 a 8 ms de gráfica por imagen.

## Controles y menús

- Dibujos de los botones de Nintendo Switch y del teclado. Los de la Steam Deck y los mandos actuales de Xbox se leen de tu propio
  Steam y no están en este repositorio.
- La mira del juego ya no tiembla con el ratón, y la cruz pequeña tiene separación y punto ajustables.
- **Zoom en tercera persona** con el botón derecho del ratón (opcional): la cámara se pone sobre el hombro del robot, con un clic para
  entrar y otro para salir o mientras lo mantienes, y puedes andar, saltar y disparar como siempre. La mira sigue puesta en lo mismo. La
  primera persona del juego pasa al clic de la rueda. Con mando, el zoom es R3 y la primera persona sigue en Círculo. F1 > Controles >
  *Apuntar*.
- **Powerlinx mejorado** (opcional, apagado de serie): gasta un 15 % menos de salud, la devuelve toda hasta donde estabas y tus golpes
  hacen un 20 % más de daño mientras dura (del 0 al 50 %, a tu gusto). Si te transformas con él puesto, el coche embiste: 1,5 segundos de turbo y el
  triple de daño al chocar. En el modo PS2 viene apagado, y se puede activar. F1 > Partida > *Powerlinx*.
- **Una tecla para cada cosa** en el teclado, como en los juegos de disparos de ahora: Mayús transforma, F activa, Q y E son los Mini-Cons.
- F1 se maneja con el mando y con el dedo. Su página de gráficos empieza por el nivel, marca lo que has cambiado y lo devuelve.
- Todos los menús que añadió el port, también *Quit Game*, en inglés, francés, español, alemán e italiano.
- *Invertir eje Y* en todos los modos.
- Al arrancar: directo al menú principal, como en la PS2, o como en la PS2 sin la pregunta de 50 / 60 Hz.

## Instalación y extras

- **Descargas para Windows, Steam Deck y Android** en [Releases](https://github.com/Blitzjoans/tfa-recomp-preservation/releases), que no
  necesitan Visual Studio, Python ni Git. El programa trae un traductor y un compilador propios y crea con ellos la parte del juego, en
  el PC o en el mismo móvil. Si se corta, sigue por donde iba.
- **Una sola pantalla de instalación en todas**, con el aspecto del menú principal. Encuentra la imagen del disco, el vídeo y el manual
  que haya cerca, también dentro de un `.zip`, y saca del disco los fondos, las letras nítidas y el icono en cuanto lo tiene.
- **Desde el PC** prepara también una carpeta para la Steam Deck o para el móvil.
- **En la Steam Deck** se añade solo a Steam, con Proton elegido.
- **Se actualiza solo.** El menú principal dice cuándo hay una versión nueva, y *Actualizar ahora* la descarga de las versiones de este
  fork, la comprueba y la pone encima de la que tienes, en Windows y en Android. En una Steam Deck solo avisa.
- **Desinstalar desde el programa**, conservando las partidas si quieres.
- **Dos filas nuevas en el menú principal**, solo si pones tú los archivos: el *Cómo se hizo* del Director's Cut (con línea de
  tiempo) y el *Manual* impreso. No van incluidos.

## Fallos corregidos que también tiene el original

Van aparte porque allí pueden servir igual:

- Los vídeos en cualquier idioma menos el inglés sonaban con dos pistas a la vez y petardeaban (parche 1014).
- Vulkan: tras un tirón, solo una de cada dos imágenes llegaba a la pantalla durante el resto de la sesión.
- Vulkan: FSR 1 cerraba el juego.
- Vulkan: podían desaparecer objetos un momento (corregidas dos causas probables; el fallo en sí nunca se reprodujo).
- El agua del Amazonas se veía a bloques con las texturas de la PS2.
- Arrancar *directo al menú principal* se saltaba también el vídeo de la historia tras *Nueva partida*.
- Cada reinicio desde F1 dejaba un proceso más abierto.

## Qué cambia sin tocar nada

Comparado con el modo PC del original: los árboles cambian por píxeles, el escenario usa el morph, los disparos y explosiones son
suaves (de *Medio* para arriba), al transformarte hay un desenfoque ligero, la mira va firme y el teclado tiene
[otras teclas](docs/PLAYING.md#keyboard-and-mouse). F1 apaga cada cosa y cambia cualquier tecla. El modo PS2 no lleva ninguno de los
cambios de imagen.

## Cómo instalarlo

Con las descargas: los pasos están en el [README](README.es.md#instalar). Para compilarlo a mano, [docs/BUILDING.md](docs/BUILDING.md) y
[android/README.md](android/README.md). La [PS Vita](vita/README.md), de momento, solo así.

El `tfa-setup.exe` del original instala y actualiza el original, sin estos cambios. El número propio de este fork está en
[EDITION](EDITION) y en F1 > Acerca de.

## Límites conocidos

- Lo ha probado muy poca gente: un PC, una Steam Deck y un móvil.
- El disco americano, Linux nativo y la Steam Machine están sin probar con estos cambios.
- Los objetos sueltos que aparecen a lo lejos (cabañas, barriles) siguen entrando a puntitos: no hay otro modelo del que partir.
- En Android no hay texturas ni vídeos HD. Con Proton, la pantalla de instalación no puede abrir un PDF.

## Créditos y licencia

La recompilación y el port son de **kayliox** y de las personas que nombra el [README original](README-ORIGINAL.md#credits), sobre
[PS2Recomp](https://github.com/ran-j/PS2Recomp), de ran-j. Los cambios de este fork se han escrito con un asistente de IA (Claude) y
los ha dirigido y probado el dueño del fork. Misma licencia: GPL-3.0. No es oficial ni tiene relación con Hasbro, Atari, Melbourne
House o Sony.
