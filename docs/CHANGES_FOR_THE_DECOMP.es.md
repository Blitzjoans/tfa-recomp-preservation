# Cambios de este fork, uno a uno, pensando en la decomp nativa

[English](CHANGES_FOR_THE_DECOMP.md) · [Resumen para jugadores](../FORK.es.md)

Inventario de todo lo que este fork añade o cambia sobre
[kayliox/transformers-armada-recomp](https://github.com/kayliox/transformers-armada-recomp), para decidir qué merece la pena llevar a la
versión hecha desde la decompilación. Cada cambio tiene un código (A1, C2...) para poder hablar de él.

- **Punto de partida:** el commit `93e53aa` del original (versión 1.0.9, 23 de diciembre de 2026).
- **Hasta aquí:** la edición 0.27 del fork, 31 de diciembre de 2026.
- **Probado con** el disco europeo (SLES-52388) en un PC con Windows (Direct3D 12 y Vulkan), una Steam Deck y un móvil Android. Con el
  disco americano nadie lo ha probado.
- **La decomp nativa:** a 31 de diciembre de 2026 no tiene código ni descargas públicas. Lo que se dice aquí de cómo encajaría cada cambio
  sale de lo que cuenta el README del original y de su `native_render/README.md`, no de haber visto la beta.

## Cómo leerlo

| Marca | Qué quiere decir |
|---|---|
| 🟢 **Directo** | Es comportamiento del juego o del renderizador que comparten las dos versiones (`nr_core`). La idea y buena parte del código sirven |
| 🟡 **Adaptar** | La idea sirve, pero hoy se engancha a funciones recompiladas. En la decomp se escribiría dentro de la función del juego, y más corto |
| 🔵 **Suelto** | Una pieza independiente: se puede copiar casi tal cual |
| ⚪ **Solo recomp** | Existe por cómo está hecha la recompilación. En la decomp no haría falta |

Las rutas `src/` y `nr/` son `transformers/src/` y `transformers/native_render/`. Las direcciones son las del disco americano
(SLUS-20668) si no se dice otra cosa; [PAL_ADDRESSES.md](PAL_ADDRESSES.md) explica cómo pasan al europeo.

## Lo que ofrecería primero

1. **A1 y A2**: dos fallos que se notan con cualquier disco en otro idioma y en el primer nivel. Pocas líneas, sin nada que decidir.
2. **A3, A4 y A5**: fallos de Vulkan.
3. **B1**: el desenfoque de la PS2, que el renderizador nativo no dibujaba, con la explicación de cómo funciona.
4. **C1 y C2**: los cambios de detalle del escenario sin saltos.
5. **B2**: el modo europeo de 50 Hz.
6. **D1 y D2**: hierba en la gráfica y objetos tapados sin dibujar.
7. **F4**: los menús en cinco idiomas.
8. **G1**: el modo PS2, como lista de «qué cambió el port y cómo se deshace».
9. **I**: Android, si la decomp quiere llegar ahí.

---

## A. Fallos arreglados que también tiene el original

### A1. Los vídeos sonaban con dos idiomas a la vez 🟢
En cualquier idioma menos el inglés, los vídeos con varias pistas mezclaban la inglesa y la elegida en trozos de 4 KB: se oía un petardeo,
por ejemplo en la película de «Partida nueva». Hay 46 vídeos con cinco pistas entre los 94 `.PSS` del disco europeo.
La causa: la biblioteca de vídeo de Sony reparte cada pista por su tipo **y** su número (tabla en `0x619D78`: PCM es `FF A0 00 <pista>`,
ADPCM es `FF A1 00 <pista>`), y el port aceptaba cualquiera de los dos tipos. Además, un reproductor nuevo heredaba los avisos del anterior.
**Dónde:** parche `1014`. **Commit:** `010e548`. **En la decomp:** mirar si su lector de `.PSS` reparte igual; si usa el del port, tiene
el mismo fallo.

### A2. Agua y personajes a bloques cuando la textura no tiene niveles 🟢
Con `TEX1.MXL = 0` la PS2 usa siempre el filtro de ampliación. El port usaba el de reducción al alejarse, que en este juego es «el más
cercano»: el reflejo del río del Amazonas salía a cuadros (con las texturas del disco). Son cuatro líneas.
**Dónde:** `nr/nr_draw.cpp`. **Commit:** `010e548`. **En la decomp:** igual, si usa `nr_core`.

### A3. Vulkan: la mitad de las imágenes no llegaba a la pantalla 🟢
Tras un tirón, el límite de imágenes por segundo descartaba alguna sin devolver su hueco a la ventana. Con unos pocos huecos perdidos, el
juego dibujaba 60 y se veían 27 a 30 durante el resto de la sesión.
**Dónde:** `nr/vulkan/nr_vulkan.cpp`, `nr_vulkan_window.cpp`. **Commit:** `93a15dc`.

### A4. Vulkan: FSR 1 cerraba el juego 🟢
EASU y RCAS funcionan ahora en la ventana de Vulkan. Si se pide FSR 3 / 4 donde no puede funcionar, se usa FSR 1 en vez de un estirado simple.
**Dónde:** `nr/vulkan/nr_vulkan_window.cpp`, `nr/nr_taa.cpp`. **Commit:** `41be2c1`.

### A5. Vulkan: objetos que desaparecían un instante 🟢
Dos causas probables corregidas: una textura lisa de relleno durante un fotograma mientras cargaba la buena, y una barrera que faltaba entre
dos pasadas sobre el mismo destino. **El fallo nunca se pudo reproducir a voluntad**, así que la prueba es que no ha vuelto a verse.
**Dónde:** `nr/nr_frame.cpp`, `nr/vulkan/nr_vulkan.cpp`. **Commit:** `7043b7a`.

### A6. Empezar en el menú principal se saltaba la película de la historia 🟢
`NINTRO` se trataba como un logo más y no salía al elegir dificultad. No es una pantalla de inicio: el juego la pone al empezar partida.
**Dónde:** `src/start_screens.cpp`. **Commit:** `8f0b8ef`.

### A7. Clics del ratón en los menús del juego con la ventana de SDL 🔵
Los menús contaban los clics con los avisos de GLFW, que no llegan cuando la ventana es de SDL. Por eso el ratón no hacía nada en los menús
de Android. Por lo que dice el código, en Linux con `PS2X_PLATFORM=sdl3` pasaría lo mismo, pero no se ha probado.
**Dónde:** `src/profiler.cpp`, parche `1021`. **Edición:** 0.24.

### A8. Otros más pequeños
- ⚪ Cada reinicio desde F1 dejaba un proceso más abierto (`src/restart_wait.cpp`, `309a60c`).
- 🔵 El menú F1 reabierto tras un reinicio dibujaba antes de que Vulkan estuviera listo y cerraba el juego (`a699725`).
- 🔵 Unas comillas sin cerrar en el `PATH` de Windows impedían al instalador encontrar Git (`0b21ccb`).
- 🔵 Con una pantalla de muchas líneas, FSR 1 se quedaba fuera sin avisar (`802dc46`).

## B. Fidelidad con la PS2

### B1. El desenfoque de movimiento original 🟡
La PS2 mezcla la imagen anterior con la nueva al acabar cada fotograma. El renderizador nativo no lo dibujaba, porque son copias hechas con
los búferes de pantalla cuando la lista ya está cerrada.

- Se hace en `vlSupersamplingRenderScheme`, entrada 2 (`0x244E10`), con la copia mezclada `0x206A50`.
- El peso es 0,5 por el float 19 del estado de dibujo, entre 0 y 1. Las cámaras lo fijan: 0,6 en tercera persona (queda un 30 % de la imagen
  anterior) y hasta 1,3 al apuntar.
- A 60 imágenes por segundo (`0x6CD984` a 0) el propio juego sube el valor a 1,1 para que la estela dure lo mismo.
- La copia va en líneas alternas (`SCANMSK`), así que lo que se ve de verdad es `(p + p·p) / 2`.

Aquí se lee el peso que calcula el juego y se aplica antes del HUD. La duración no cambia con la tasa de imágenes.
**Dónde:** `src/screen_blur.cpp`, `nr/nr_frame.cpp` (`runEcho`). **Ajuste:** `TF_IMAGE_BLUR`. **Commit:** `7043b7a`.
**En la decomp:** la función del juego ya existirá; solo falta que el renderizador haga la mezcla.

### B2. El modo europeo de 50 Hz 🟡
El disco europeo pregunta 50 o 60 Hz al empezar, y el port lo ignoraba. Ahora, a 50 Hz el juego va a 25 imágenes por segundo, con las 512
líneas y las películas propias de ese modo (`FMV\P*.PSS`), y a la misma velocidad. Se puede cambiar en mitad de un nivel, en el cuartel, con
coches en marcha y al cargar un punto guardado.
**Dónde:** `src/overrides.cpp` (`updatePalTiming`, `setConsoleRate`), `decomp/timing/rates.cpp`, `src/start_screens.cpp`, parche `1016`.
**Ajuste:** `TF_PAL_RATE`. **Commit:** `d35ac84`. **En la decomp:** el juego ya trae las dos tasas; lo difícil es no dejar restos de una en la
otra (periodo del nivel, coches, el regulador).

### B3. La resolución de la consola 🟢
«PS2 original» dibuja a 512x448 (512 líneas a 50 Hz) sea cual sea la pantalla.
**Dónde:** `nr/nr_frame.cpp` (`ps2Size`). **Commit:** `58156ee`.

### B4. Tres formas de empezar 🟡
Directo al menú, todo como en la PS2, o como en la PS2 sin la pregunta de 50 / 60 Hz.
**Dónde:** `src/start_screens.cpp`. **Ajuste:** `TF_START_SCREENS`. **Commit:** `b51ea77`.

### B5. Invertir el eje Y en todos los modos 🟡
Una fila que cambia al momento. El byte del juego significa lo contrario en el modo PC que en la consola, así que cada modo guarda el suyo.
**Dónde:** `src/pc_settings_row.cpp`, `src/play_mode.cpp`. **Commit:** `8f0b8ef`.

## C. Imagen

### C1. Cambio de detalle del escenario, con tramado 🟡
Puentes, templos, ruinas y escaleras saltaban de un modelo a otro de un fotograma al siguiente. En el último 15 % de la distancia se dibujan
los dos niveles y se reparten los píxeles con un patrón, en dos mitades, de modo que uno de los dos está siempre entero y nunca se ve a través.

Lo que se averiguó del juego:

- `vlLODSwitcher::Cull` (`0x26B260`): hijos con un byte de niveles en `+0x60`; manda el nivel más alto cuya distancia (`0x61A960`, seis
  floats por nivel) pasa de la profundidad de la pieza.
- Objetos sueltos (`taIncidentalObjectStreamlined`, `0x33FEE0`, europeo `0x33FED0`): desaparecen a la menor de la distancia de su nivel y 750
  entre el factor de la vista (`0x2B2130`).
- Modelos repetidos (`vlSceneNodeInstance`, `0x2173D0`): sus partes no saben que pertenecen a una pieza que cambia.
- Dos piezas que se turnan (`Swap_LoBrick` / `Swap_HiBrick`, `Swap_loStairs` / `Swap_HiStairs`): una sola cosa en dos objetos.

**Dónde:** `src/lod_dither.cpp`, `nr/nr_frame.cpp`. **Ajuste:** `TF_LOD_DITHER=1`. **Commits:** `b51ea77`, `0cf8941`, `d13cb20`.
**En la decomp:** mucho más simple: se escribe dentro de `Cull`. La mitad del código de aquí es para seguir a las listas de dibujo desde fuera.

### C2. Cambio de detalle del escenario, con morph 🟡
Cada vértice de un modelo recibe el punto más cercano de la superficie del otro, y las dos formas se convierten una en otra. Se calcula en un
hilo aparte (de 1 a 70 ms por tanda) sin preparar nada antes. Cuesta unos 0,3 ms del hilo de dibujo en el peor sitio medido, y solo mientras cambia.
**Dónde:** `nr/nr_lodmorph.cpp` (sin nada de la API gráfica), `nr/nr_lodshare.h`. **Ajuste:** `TF_LOD_DITHER=2`. **Commit:** `d13cb20`.
**Explicado en** [RENDERER.md](RENDERER.md), con las dos trampas que costaron más. **En la decomp:** `nr_lodmorph` se puede aprovechar casi entero;
con los modelos a mano, los puntos se podrían calcular al cargar el nivel.

### C3. Los árboles pasan de dibujo a 3D píxel a píxel 🟡
El original funde la imagen plana con el árbol entero y luego baja su transparencia. Aquí el patrón reparte los píxeles, también en los árboles
de solo tronco y en los que se crean tarde (32 por fotograma como mucho). Los píxeles escriben su profundidad, para que el agua de detrás no los tape.
**Dónde:** `src/overrides.cpp` (`treeDitherFrame`), `nr/nr_frame.cpp` (`ditherTree`). **Ajuste:** `TF_TREE_DITHER`. **Commits:** `41be2c1`, `802dc46`.

### C4. Todos los efectos se difuminan donde tocan algo 🟢
El agua pulverizada, la niebla, el humo, los disparos, los destellos y las explosiones se cortaban en línea recta contra una pared, el suelo o el
agua (en la PS2 también). El original solo suavizaba las partículas del juego (`TF_SOFT_PARTICLES`), con una profundidad fija, y el último lote de
cada grupo seguía cortado. Ahora un solo ajuste vale para todo, y cada efecto se difumina en proporción a su tamaño y a la distancia.

- **Del juego:** hay cuatro clases. Los paquetes de las partículas, los sprites de VU1 (rutinas `0x2740` y `0x22A0`), los cuadros que miran a la
  cámara y los que van a lo largo de un disparo. Lo que está pegado a una superficie (marcas, sombras, anillos, segundas capas del terreno) no se toca.
- **La trampa:** el GIF retiene las últimas primitivas de un grupo hasta que cambia el estado, y salían como si fueran de la lista de dibujo.

**Dónde:** `nr/nr_frame.cpp` (`softOf`), `nr/nr_capture.cpp` (`heldParticles`), el shader de `nr/nr_d3d.cpp`. **Ajuste:** `TF_SOFT_PARTICLES`.
**Commits:** `0cf8941`, edición 0.25. **Explicado en** [RENDERER.md](RENDERER.md). **En la decomp:** igual, si usa `nr_core`; la trampa no existe
si dibuja sus partículas sin pasar por el GIF.

### C5. Desenfoque al transformarse 🟡
**No es del original**: es un añadido opcional. Una mezcla de un quinto de segundo cuando el robot se cambia por el vehículo, que en el juego
ocurre de un fotograma al siguiente (estado 13 al 8, y vuelta por el 12; la fase de la animación va por `0x2D87F0`).
**Dónde:** `src/screen_blur.cpp`. **Ajuste:** `TF_TRANSFORM_BLUR`. **Commit:** `7043b7a`.

### C6. La mira del juego ya no tiembla 🟡
Dos cosas: el giro de cámara entre imágenes arrastraba el anillo hasta 14 de las 448 líneas, y ya no lo hace nunca. Además, al pasar por un borde
saltaba hasta 9 líneas, porque el juego apunta desde el hombro y no desde la cámara; una opción lo suaviza en una décima de segundo. La puntería no cambia.
**Dónde:** `src/view_turn.cpp`, `src/photo_mode.cpp`, `src/crosshair_row.cpp`. **Ajuste:** `TF_CROSSHAIR_STEADY`. **Commit:** `0292b91`.

### C7. Mira pequeña: separación y punto 🔵
`TF_CROSSHAIR_GAP` y `TF_CROSSHAIR_DOT`, en `src/small_crosshair.cpp`. **Commit:** `41be2c1`.

### C8. Filtro CRT 🔵
Tele con cable AV, tele con euroconector, monitor de estudio y monitor de ordenador, con intensidad y cristal curvo o plano. Escrito desde cero
a partir de cómo funciona un tubo: señal PAL de 922 muestras por línea, filtro de cada cable, brillo del cristal, haz y máscara. Son cinco
pasadas, y los menús del port quedan sin filtrar. La máscara mantiene un tamaño visible en un móvil, donde la pantalla agranda la imagen de la
ventana (0.25), y hay ajustes para el tamaño de los puntos y las líneas.
**Dónde:** `nr/nr_crt.h`, `nr_crt.cpp`, `nr_crt_body.inc` (el mismo texto para OpenGL y Vulkan). **Ajustes:** `TF_CRT*`. **Commit:** `9e6ec12`.
**En la decomp:** haría falta el envoltorio de Direct3D 12 si presenta por ahí.

### C9. Zoom en tercera persona 🟡
**No es del original**: es un añadido opcional. El botón derecho del ratón pone la cámara sobre el hombro derecho del robot, más cerca y con menos campo
de visión, con un clic para entrar y otro para salir o mientras se mantiene. El juego no se entera: el robot anda, salta, dispara y se transforma igual.

- **Del juego:** `taThirdPersonCameraScriptThree::update` (`0x2D0B50`) calcula la cámara de nuevo cada vez: campo de visión en `+0x04`, su sitio en
  `+0x10` y el punto al que mira en `+0x20`. Si se cambia justo después, la mezcla de cámaras y el choque con las paredes van más tarde y lo respetan.
- La línea de la mira sale del pivote que da `0x2D1330`; movido lo mismo, la mira y los disparos coinciden.
- El ratón gira más despacio en la misma medida en que el zoom agranda.
- Con él, la primera persona del juego (la vista de reconocimiento) pasa al clic de la rueda, y dentro el derecho hace zoom (0.26).
- La mira se queda en el mismo punto al entrar y al salir (0.27). Con la cámara en el hombro la línea salía de otro sitio con el mismo rumbo y pasaba
  de largo, más cuanto más cerca; ahora el rumbo y la inclinación giran con la cámara durante esos 0,22 s para seguir pasando por él.
- Con el mando es R3, que a pie no hace nada salvo con la opción «Recon con R3» del juego (0.27, parche `1023`). El stick también gira más despacio.

**Dónde:** `src/camera_mode.cpp` (`thirdPersonFn`), `src/static_aim.cpp`. **Ajustes:** `TF_RIGHT_AIM` 2 y 3, `TF_AIM_ZOOM`. **Edición:** 0.25 a 0.27.
**En la decomp:** unas líneas al final de esa función.

## D. Rendimiento

### D1. La hierba, en la gráfica 🟢
Vulkan genera las briznas en la gráfica, como ya hacía Direct3D 12. En los dos, solo se mandan los triángulos que dan briznas a la vista. El
resultado es idéntico bit a bit al del procesador, y hay una comprobación para verlo (`TF_GRASS_GPU_CHECK`).
**Dónde:** `nr/nr_grassgpu.h`, `nr/nr_grass.cpp`, `nr/nr_d3d.cpp`, `nr/vulkan/nr_vulkan.cpp`. **Commit:** `41be2c1`.

### D2. Lo que está tapado no se dibuja 🟡
El juego solo descarta lo que queda fuera de cámara. Aquí la profundidad de la escena opaca se lee de la gráfica en bloques de 64x64, uno a tres
fotogramas más tarde, y lo que queda detrás no entra en las listas de dibujo. En la Antártida, al empezar, 2.165 de 2.623 dibujos estaban tapados.
**Del juego:** el recorrido de la escena es `0x20C3A0`; dibuja una lista `0x20AE60`; las 14 primeras son las opacas.
**Dónde:** `src/occlusion_cull.cpp`, `nr/nr_frame.cpp` (`runOcclusion`). **Ajuste:** `TF_OCCLUSION_CULL`. **Commit:** `cd7ae70`.

### D3. Objetos diminutos a lo lejos 🟡
La misma prueba de tamaño del juego (`0x213524`), con otro factor. **Dónde:** `src/occlusion_cull.cpp`. **Ajuste:** `TF_SMALL_OBJECTS`.

### D4. Menos píxeles 🟢
- **Resolución horizontal** (`TF_NATIVE_SCALE_X`): menos píxeles a lo ancho y todas las líneas.
- **Búferes exactos** (`TF_EXACT_SCALE`): al tamaño que se ve y no al siguiente múltiplo de la consola. Alrededor de un quinto menos de trabajo.

**Dónde:** `nr/nr_frame.cpp`. **Commit:** `cd7ae70`.

### D5. La escala automática y la calidad «Baja» 🔵
La automática cuenta también el trabajo de la ventana (FSR 1, CRT), respeta la resolución horizontal y es la inicial en gráficas integradas. La
página de gráficos empieza por la calidad, marca lo que se ha cambiado y permite deshacerlo. En una gráfica integrada de AMD a 1280x800,
«Baja» pasó de unos 13 a 8 ms por fotograma.
**Dónde:** `src/dynamic_scale.cpp`, `src/graphics_driver.cpp`, `src/mod_menu.cpp`. **Commits:** `cd7ae70`, `309a60c`, `737d6a8`.

## E. Vulkan en gráficas de móvil 🟢

Una gráfica de móvil carga y guarda la imagen en cada pasada. Lo que cuesta son los píxeles de las pasadas, no los dibujos. Está contado con
medidas en [RENDERER.md](RENDERER.md).

- **E1.** Tras una partícula suave, la profundidad sigue en solo lectura y la pasada no se corta (`TF_NATIVE_DEPTHKEEP`). `737d6a8`
- **E2.** Se dibuja solo la mitad del búfer con el campo de TV que se usa (`TF_NATIVE_BOTHFIELDS`). `58156ee`
- **E3.** Los borrados son la carga de la primera pasada (`TF_VK_CLEARS`), y los destinos se preparan para leer entre pasadas. `58156ee`
- **E4.** La ventana espera a la pantalla en el procesador y no en la única cola (`TF_VK_ACQUIRE`), y se turna con el juego cuando la gráfica
  está llena (`TF_VK_TURNS`). `737d6a8`
- **E5.** Las imágenes de la ventana son más pequeñas que una pantalla muy densa y van giradas como está montado el panel (`TF_WINDOW_LINES`,
  `TF_VK_TURN`). `58156ee`

Medido con el perfil de móvil en un PC, en píxeles de pasadas por fotograma: el primer puente bajó de 56 a 60 millones a 28 (E1 y la mitad
del búfer), y una pelea, de 12,9 a 8,9 (E2, E3 y E5).

## F. Mandos, avisos y menús

### F1. Botones de Nintendo Switch y teclas 🔵
Dos juegos de dibujos más y el cambio en vivo según lo que se usa. **Dónde:** `nr/nr_hires.cpp`, `nr/nr_prompt_style.h`, `assets/crisp_fonts/`,
`tools/hd_textures/make_crisp_fonts.py`. **Commits:** `0292b91`, `0cf8941`.

### F2. El mando de verdad detrás de Steam Input 🔵
Steam enseña siempre un mando de Xbox virtual. El archivo que nombra en `SteamVirtualGamepadInfo` dice cuál es el real. Los dibujos de la Deck
y de los mandos actuales de Xbox se leen del Steam del jugador; no están en el repositorio.
**Dónde:** `src/pad_look.cpp/.h`, con pruebas en `tests/prompt_style_tests.cpp`. **Commits:** `0292b91`, `5a11dc7`.

### F3. El menú F1 con mando y con el dedo 🔵
Izquierda y derecha cambian una fila, el foco sigue a la fila, la página se arrastra con el dedo y el texto puede ser más grande.
**Dónde:** `src/mod_menu.cpp`, `src/menu_style.cpp`. **Commits:** `309a60c`, `802dc46`.

### F4. Todos los menús añadidos, en cinco idiomas 🔵
Inglés, francés, español, alemán e italiano, también *Quit Game* y su pregunta. El texto inglés es la clave, así que uno sin traducir sale en
inglés. **Dónde:** `src/menu_text.cpp`, `src/menu_words.inc` (la tabla). **Commits:** `309a60c`, `5a11dc7`.

### F5. FSR se explica 🔵
Qué versión funciona ahora, cuáles puede usar la tarjeta y un botón para activarla. **Dónde:** `nr/nr_taa.cpp`, `src/mod_menu.cpp`. **Commit:** `b619bcd`.

### F6. «Cómo se hizo» en el menú principal 🔵
Una fila que solo sale si el jugador aporta ese vídeo, con un reproductor propio: línea de tiempo, pausa y saltos.
**Dónde:** `src/film_player.cpp`, `src/making_of.cpp`. **Commits:** `7043b7a`, `0cf8941`.

### F7. El manual impreso en el menú principal 🔵
Lo mismo con las páginas del manual, por idiomas. **Dónde:** `src/game_manual.cpp`. **Commit:** `010e548`.

### F8. El logo del juego en F1 🔵
Sacado del disco del jugador al compilar o instalar. **Dónde:** `src/menu_logo.cpp`. **Commit:** `cd7ae70`.

### F9. Una tecla para cada cosa 🔵
El reparto por defecto del teclado repetía cada acción en hasta cuatro teclas y dejaba las habituales en sitios raros. Ahora: Mayús transforma, F activa,
Q y E son los Mini-Cons, R enlaza, espacio salta, clic izquierdo dispara. Quien había cambiado alguna conserva las suyas y el resto pasa a las nuevas.
**Dónde:** parche `1022`, `src/mod_menu.cpp` (`withNewDefaults`), `assets/crisp_fonts/keys_*.png`. **Edición:** 0.26.

## G. Modos y aparatos

### G1. Modos PC y PS2 🟡
Se cambia desde F1 en mitad de la partida: guarda el momento, arranca en el otro modo y sigue en el mismo sitio. Cada modo tiene sus ajustes y
comparten partidas. **Lo útil para la decomp es la lista** de `src/play_mode.cpp`: unos 65 ajustes con el valor que devuelve el comportamiento de la
consola (30 imágenes, 4:3, distancias, árboles, mira, cámara, zona muerta, sonido, música). Se dejan a propósito los arreglos de fallos del juego.
**Commit:** `fc57a1a`.

### G2. Steam Deck y Steam Machine 🔵
La Deck se reconoce por el nombre de la placa en `/sys`, que Proton muestra como `Z:\sys`. Usa 1280x800 en su pantalla y cualquier monitor
al conectarla, sin reiniciar. Se puede dejar el escalado a SteamOS. La Steam Machine tiene su modo, **sin probar en una real**.
**Dónde:** `src/deck.cpp`, parche `1011`, `tests/check_steam_deck.py`. **Commits:** `309a60c`, `5a11dc7`, `9e6ec12`.

### G3. El límite sigue a la pantalla 🔵
«Igual que la pantalla», mirada cada segundo por si cambia. **Dónde:** `src/screen_rate.cpp`. **Commit:** `5a11dc7`.

### G4. Powerlinx mejorado 🟡
**No es del original**: es una opción, apagada de serie. Gasta un 15 % menos, devuelve toda la salud gastada hasta la que había al enlazar, y los ataques
del jugador hacen más daño mientras dura (+20 %, ajustable hasta el 50 %; nunca en el modo PS2). Si te transformas con él puesto, el coche embiste: 1,5 s de turbo y el triple de daño al
chocar.

- **Del juego:** la actualización por imagen es `0x34FFE0` (ficha del jugador en `0x716FB0`: enlace en `+0x2`, salud en `+0x4`, gasto por devolver en
  `+0xA8`). Los números están en la ficha de cada Autobot de los datos MetaGame: `SidekickDrainRate` 10 (`+0x220`), `SidekickDrainRateHurt` 3,3
  (`+0x224`), `SidekickEnergyRetentionLevel` 0,5 (`+0x22C`) y `SidekickEnergyRecoverRatePerSecond` 3 (`+0x230`).
- Mientras dura, el mundo va al 45 % y el jugador no; el gasto se cuenta con ese tiempo, así que son 4,5 por segundo de los de verdad. No hay ningún
  multiplicador de daño: la única ventaja es el tiempo lento. Tres Mini-Cons de un equipo quitan del 10 al 50 % del gasto (ficha del equipo,
  `0x717430 + 16 * equipo`, `+0x8`).
- **El turbo es del juego, y no hay forma de usarlo:** la actualización de `taTransformerStateCar` (`0x46F0D0`) pide un empujón (`+0x21` de los mandos
  del coche) mientras acelera un Autobot enlazado, pero la función del botón de enlazar (`0x28D0F0`) suelta el enlace al transformarse. La embestida le
  enseña el enlace a esa actualización durante 1,5 s desde el primer acelerón; el enlace de verdad se suelta como en el original.
- **Atropellar** es un golpe de clase 64 (`+0x44` de sus datos), de 50 como mucho; el Decepticon ligero tiene 50 de vida (`+0x28` de la criatura).
- El daño se sube en `taCreatureBase::TakeDamage` (`0x2A6300`; la nave de desembarco tiene el suyo, `0x3E29A0`) solo durante la llamada.

**Dónde:** `src/powerlinx.cpp`. **Ajustes:** `TF_POWERLINX`, `TF_POWERLINX_DAMAGE`. **Edición:** 0.27, la embestida 0.28. **En la decomp:** tres números, una
condición y un temporizador.

## H. Sonido y vídeo

- **H1. Volumen hasta el 200 %** 🔵 con un limitador que ve los picos 2 ms antes, en vez de recortarlos. `ps2_limiter.h`, parche `1018`. `0cf8941`
- **H2. Descodificador MPEG-2 propio** 🔵 para aparatos sin FFmpeg. En los 102 vídeos del disco europeo (114.104 imágenes) da lo mismo que FFmpeg, bit
  a bit. `Mpeg2Decoder.cpp`, parche `1010`. `a699725`

## I. Android

Si la decomp quiere un port de móvil, casi todo esto vale: el renderizador de Vulkan es común. Necesita Android 13 y una gráfica con las
funciones de [android/README.md](../android/README.md). **Probado en un solo móvil** (Adreno 829); a casi todas las Mali les falta algo.

- **I1. La app** 🔵: SDL3, sin Gradle, con `android/build_apk.py`. La ventana se rehace al salir o plegar el móvil. Parche `1009`. `4482c57`, `a699725`
- **I2. Controles táctiles** 🔵 con los botones del mando de PS2; se quitan al conectar un mando. `TouchControls.java`, `TouchJoystick.java`. `737d6a8`
- **I3. Teclado y ratón** 🔵 como en el PC. El movimiento va directo a SDL para no perder nada. Desde la 0.24 funciona también en el modo PS2 y en los
  menús del juego, confirmado en el móvil. `Desk.java`, parches `1020` y `1021`. `4fd24fa`
- **I4. Calor** 🔵: mira el margen térmico y baja el tamaño antes de que el móvil se frene. `src/phone.cpp`, `src/dynamic_scale.cpp`. `58156ee`
- **I5. Vídeos dentro de un nivel**, dibujados por la ventana. `src/hd_movies.cpp`. `802dc46`
- **I6. El registro** se puede compartir tras un fallo. `StartActivity.java`. `175ad70`
- **I7. El icono** está hecho con filtros sobre capturas de la copia original del dueño del fork. El personaje es de sus dueños: no lo llevaría a otro
  proyecto sin pensarlo. `29aaf4d`

## J. Instalación y descargas

- **J1. El programa y el juego, por separado** ⚪: el programa se publica sin nada del juego, y el código del juego se traduce y compila en cada aparato
  a partir del disco, con un compilador que va dentro. Resuelve no poder publicar código recompilado. `game_module/`, `src/game_module.cpp`,
  parche `1019`. `9d9983c`, `b14b9c7`
- **J2. Una pantalla de instalación** 🔵 con el aspecto del menú del juego, para PC, Deck y Android. Comprueba el disco (edición, región, entero, sin
  cambios), sigue si se corta, y encuentra la imagen, el vídeo y el manual que estén cerca, también dentro de un `.zip` sin descomprimirlo.
  `src/setup_*.cpp`. `f352ea1`, `b51ea77`, `544678d`
- **J3. Imágenes y letras sacadas del disco** 🔵 en el propio aparato, sin Python. `src/disc_art.cpp`. `544678d`
- **J4. Un solo archivo para Windows** 🔵 `installer/one_file/`, y un icono que lo instala todo en la Deck y lo añade a Steam, `installer/deck/`. `0d96ce1`
- **J5. Se actualiza solo** 🔵: avisa en el menú, descarga la versión de GitHub, la comprueba y la pone encima. `src/updates.cpp`, `src/setup_place.cpp`. `7b6cefe`
- **J6. Desinstalar desde el juego** 🔵 conservando las partidas o no. `src/setup_work.cpp`. `d35ac84`
- **J7. GitHub lo compila y lo publica todo** 🔵 al poner una etiqueta. `.github/workflows/`. `0d96ce1`

**En la decomp:** si se puede distribuir el programa entero, J1 sobra. J2 a J6 siguen valiendo, porque los datos salen igualmente del disco.

## K. Herramientas y ayudas para probar 🔵

- `tools/film_to_pss/`: convierte un MP4 al formato de vídeo del juego (codificador MPEG-2 propio, quita bandas negras). `010e548`
- `tools/manual_pages/`: un PDF o unas fotos, a páginas. `010e548`
- `tools/hd_textures/make_font_overlays.py` y las nuevas opciones de `make_crisp_fonts.py`.
- Variables para probar sin tocar nada: `TF_PHONE`, `TF_DECK`, `TF_D3D_ADAPTER`, `PS2X_TEST_PAD`, `PS2X_TEST_MOUSE`, `TF_SETTING_AT`, `TF_PICTURE_LOG`
  (cada imagen de la ventana en pequeño, para encontrar algo que falta un instante), `TF_VK_PASS_TRACE`, `TF_NATIVE_UNKNOWN_LOG`.

## L. PS Vita ⚪

Un experimento: el código recompilado, reducido de 59 a 28 MB para ese procesador, llega al cuartel en un emulador a una imagen por segundo.
**Nunca ha funcionado en una consola.** Con la decomp este camino sería otro: sin emular el procesador de la PS2, la Vita sería bastante más
viable. Lo aprovechable es `vita/vita_main.cpp` (arranque, carpetas, memoria). `a03001f`, `010e548`

## Los parches del motor (PS2Recomp)

La mayoría solo tiene sentido con la recompilación. Los que importan fuera están marcados.

| Parche | Para qué | En la decomp |
|---|---|---|
| `1009` | Android con SDL3 | 🔵 Si hay port de Android |
| `1010` | Descodificador MPEG-2 propio | 🔵 |
| `1011` | Pantalla y mando de una consola portátil | 🔵 |
| `1012` | Textura del presentador, para el filtro CRT | ⚪ |
| `1013` | 32 MB de RAM y PS Vita | ⚪ |
| `1014` | Pistas de sonido de los vídeos (A1) | 🟢 |
| `1015` | Carpetas del disco en la Vita | ⚪ |
| `1016` | Campos a 50 por segundo (B2) | 🟡 |
| `1017` | Puntos guardados al añadir archivos | ⚪ |
| `1018` | Volumen y limitador (H1) | 🔵 |
| `1019` | Cabeceras del código recompilado (J1) | ⚪ |
| `1020`, `1021` | Dedo, ratón y teclado en el móvil (I3) | 🔵 |
| `1022` | El reparto de teclas (F9) | 🔵 |
| `1023` | Un botón del mando que contesta el port (C9) | 🔵 |

## Antes de proponérselo a los autores

- **Un tema por propuesta.** Es lo que pide su guía de [contribución](CONTRIBUTING.md), con capturas de antes y después. En el fork, muchos
  commits mezclan varios temas: habría que separarlos.
- **A1 a A7 y los efectos sirven también para la recomp**, que sigue disponible. Se podrían proponer ya, sin esperar a la decomp.
- **Hecho con ayuda de una IA** (Claude), dirigido y probado por el dueño del fork. Conviene decirlo y preguntar si lo aceptan.
- **Licencia:** GPL-3.0, la misma que el original. Si la decomp usara otra, habría que hablarlo.
- **Qué preguntarles:** si la decomp usa `nr_core` tal cual, si tendrá Vulkan, si admite el disco europeo, y si prefieren código o la explicación.
- **Falta por probar:** el disco americano con todo esto, Linux nativo, la Steam Machine y más móviles.
