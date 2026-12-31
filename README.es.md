<p align="center">
  <img src="docs/images/fork-hero-es.jpg" alt="El mismo sitio en el modo PS2 con el filtro CRT y en el modo PC" width="100%">
</p>

<h1 align="center">Transformers (PS2, 2004): edición de preservación</h1>

<p align="center">
  <a href="README.md"><b>English</b></a> &nbsp;·&nbsp;
  <a href="#instalar">Instalar</a> &nbsp;·&nbsp;
  <a href="#antes-y-después">Antes y después</a> &nbsp;·&nbsp;
  <a href="FORK.es.md">Lista completa de cambios</a> &nbsp;·&nbsp;
  <a href="README-ORIGINAL.md">README del proyecto original</a>
</p>

Esta es una versión alternativa de
[kayliox/transformers-armada-recomp](https://github.com/kayliox/transformers-armada-recomp), el proyecto que lleva al PC el
*Transformers* de PlayStation 2. Todo ese trabajo sigue aquí. Esta versión se fija en otras dos cosas:

- **Preservación.** Un modo que se juega como en la consola, incluida la versión europea a 50 Hz, la imagen de 512x448 y la tele en
  la que se veía.
- **Ajustes.** Detalles del juego original que cantaban en una pantalla moderna (escenario que salta, humo cortado en línea recta)
  se suavizan sin cambiarlos por otros. Cada uno tiene su fila en el menú, y al apagarlo vuelve el original.

> [!IMPORTANT]
> **Aquí no está el juego.** Lo que se descarga es el programa, y la parte del juego la crea cada aparato con tu propio disco: abres
> un archivo, pulsas *Instalar el juego* y a jugar. [Cómo se instala](#instalar).

## Dónde funciona

| | Estado |
|---|---|
| **PC con Windows** | Funciona. Direct3D 12, con Vulkan como opción |
| **Steam Deck** | Funciona con Proton, con su propio modo |
| **Android** | Funciona en el único móvil en que se ha probado (Snapdragon 8 Gen 5) |
| **Steam Machine** | Tiene su propio modo, sin probar en una de verdad |
| **PS Vita** | Un experimento, todavía no se puede jugar |
| **Linux sin Proton** | Como en el proyecto original, sin volver a compilar desde estos cambios |

Todo se ha hecho y probado con el **disco europeo (SLES-52388)**, el único que admiten las descargas. El americano (SLUS-20668) solo sirve
compilando a mano, y nadie lo ha probado con estos cambios.

## Dos formas de jugar, que se cambian desde el menú

![Modo PS2 y modo PC en el mismo combate](docs/images/fork-modes-es.jpg)

**F1** abre los ajustes, y con el mando View + Menu. Su primera fila cambia de modo. El juego se reinicia en el otro, en el mismo
sitio. Cada modo guarda sus propios ajustes y todos comparten tus partidas.

| | Modo PS2 | Modo PC |
|---|---|---|
| Imagen | 4:3, las texturas y letras del disco | 16:9, 21:9 y más ancho, letras nítidas y texturas HD si las creas |
| Imágenes por segundo | 30, o 25 a 50 Hz | Hasta las de tu pantalla |
| Árboles, hierba y distancias | Los de la consola | Mucho más lejos |
| Mira, controles y sonido | Los de la consola | Ajustables |
| Los ajustes de esta página | Apagados | Encendidos, cada uno en su fila |

*Steam Deck* y *Steam Machine* son otros dos modos. El primero se elige solo en una Deck.

![La primera página de los ajustes](docs/images/fork-f1-display-es.jpg)

## Instalar

Necesitas **tu propio disco europeo (SLES-52388) en un archivo `.iso`**. De las [descargas](https://github.com/Blitzjoans/tfa-recomp-preservation/releases/latest), coge la de tu aparato:

| Aparato | Descarga | Al terminar |
|---|---|---|
| **PC con Windows** | [Transformers-Armada-setup.exe](https://github.com/Blitzjoans/tfa-recomp-preservation/releases/latest/download/Transformers-Armada-setup.exe) | Un icono en el escritorio |
| **Steam Deck** | [Transformers-Armada-Steam-Deck.desktop](https://github.com/Blitzjoans/tfa-recomp-preservation/releases/latest/download/Transformers-Armada-Steam-Deck.desktop) | El juego en tu biblioteca de Steam |
| **Móvil Android** | [Transformers-Armada.apk](https://github.com/Blitzjoans/tfa-recomp-preservation/releases/latest/download/Transformers-Armada.apk) | La app lista. No hace falta un PC |

La pantalla de instalación es la misma en todos. En cuanto encuentra tu disco, saca de él los fondos y las letras del juego:

![La pantalla de instalación: con el disco encontrado, instalando e instalado](docs/images/fork-setup-es.jpg)

Hay dos cosas opcionales, que aparecen luego en el menú principal del juego: el vídeo *Cómo se hizo* del Director's Cut (un `.mp4` con
*making of* o *cómo se hizo* en el nombre) y el manual impreso (un `.pdf` con *manual* en el nombre). Déjalos junto a la imagen del
disco y los encontrará.

### En un PC con Windows

Windows 10 u 11 (64 bits), una gráfica con DirectX 12 y unos 6 GB libres.

1. Deja la imagen del disco en Descargas, o en la misma carpeta que el instalador.
2. Abre `Transformers-Armada-setup.exe` y pulsa *Instalar el juego*. Tarda unos minutos: copia el disco y crea la parte del juego en
   tu PC. No instala nada más ni pide permisos de administrador.
3. Abre **Transformers Armada** desde el escritorio.

> [!NOTE]
> Si Windows dice que *protegió su PC*, es porque el programa no va firmado: *Más información > Ejecutar de todas formas*.

### En una Steam Deck

1. En el modo escritorio, con la imagen del disco en Descargas, abre `Transformers-Armada-Steam-Deck.desktop`. Si la Deck pregunta,
   di que quieres ejecutarlo.
2. Di que sí en la ventana. Descarga el programa, cierra Steam un momento, añade el juego a tu biblioteca con Proton ya elegido y
   vuelve a abrir Steam.
3. Abre **Transformers Armada** desde la biblioteca y pulsa *Instalar el juego*. Después ya se juega también desde el modo Juego.

### En un móvil Android

Android 13 o posterior y una gráfica Adreno 700 u 800. La mayoría de las Mali no pueden con él ([qué hace falta](android/README.md)).

1. Con la imagen del disco en Descargas, abre `Transformers-Armada.apk` e instálala. Android pide permiso, porque no viene de su tienda.
2. Abre la app y pulsa *Instalar el juego*. El móvil copia el disco y crea su parte del juego. Eso último le cuesta un rato, una sola
   vez; si lo cortas, sigue por donde iba.

### Todo desde el PC

En la pantalla de instalación del PC, *Steam Deck y móvil* crea una carpeta con todo listo para copiarla a la Deck o al móvil, con un
texto que dice qué hacer con ella. Sirve si no quieres descargar nada allí.

### Después

| | |
|---|---|
| **Volver a la pantalla de instalación** | F1 > *Acerca de*. Ahí añades el vídeo o el manual, o desinstalas |
| **Actualizar** | Cuando hay una versión nueva, el menú principal lo dice al empezar. *Actualizar ahora* la descarga y la pone encima de la que tienes; en el móvil, Android pregunta antes de instalarla. El juego, las partidas y los ajustes se quedan. También está en F1 > *Acerca de*, donde se puede apagar el aviso. En una Steam Deck, vuelve a abrir en el modo escritorio el archivo con el que lo instalaste |
| **Desinstalar** | Desde la pantalla de instalación, conservando las partidas si quieres |
| **Texturas HD** | No están en esta versión descargada: hace falta compilar el juego a mano, como se explica abajo |

<details>
<summary><b>Compilarlo a mano, con las texturas HD</b></summary>

&nbsp;

Hacen falta unos 15 GB libres. Con [Git](https://git-scm.com/download/win) instalado, en PowerShell:

```powershell
git clone --recursive -b modos-ps2-pc https://github.com/Blitzjoans/tfa-recomp-preservation
```

```powershell
cd tfa-recomp-preservation
```

```powershell
powershell -ExecutionPolicy Bypass -File .\setup.ps1 -Iso "D:\Juegos\Transformers.iso" -InstallPrerequisites
```

Instala las herramientas gratuitas que falten (Python y las de C++ de Microsoft), crea el juego y luego las texturas HD, que tardan de
diez minutos a una hora o más. `-SkipHdTextures` las deja fuera. Para el vídeo y el manual, añade
`-MakingOf "video.mp4" -Manual "manual.pdf"`. Luego se juega con `Play.bat`.

| Más cosas | |
|---|---|
| Repetir solo las letras y los botones nítidos | `.\tools\make_hd_textures.ps1 -FontsOnly` |
| Versión con Vulkan | `.\build.ps1 -SkipRecompile -Vulkan -BuildDir build-vulkan` |
| Una APK con el juego dentro, para tu móvil | [android/README.md](android/README.md) |
| Cómo se hacen las descargas | [game_module/README.md](game_module/README.md) |

Más en [docs/BUILDING.md](docs/BUILDING.md), en inglés.

</details>

Si algo falla: [docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md), en inglés.

## Antes y después

Las imágenes de «antes» son este mismo programa con el cambio apagado, que deja la imagen como estaba.

### El escenario que cambia de detalle

El juego cambia los modelos sencillos de lejos por otros detallados según te acercas. En la consola el cambio es un salto. Anda por
el agua hacia el puente y fíjate en sus pilares y losas:

![Andando hacia el puente con las tres opciones](docs/images/fork-bridge.gif)

El mismo cambio de cerca, en la esquina en ruinas de un templo. Con *Morph* las piedras salen de la forma sencilla:

![La esquina del templo con las tres opciones](docs/images/fork-temple.gif)

- **Original:** el salto de la PS2.
- **Con tramado:** un modelo deja paso al otro píxel a píxel. Es la opción más ligera.
- **Morph:** la forma sencilla se convierte en la detallada.

### Árboles

Un árbol lejano es una imagen plana. En la PS2 el árbol 3D aparece encima poco a poco, y durante un momento los dos son
transparentes. Aquí cambian píxel a píxel.

![Árboles, antes y después](docs/images/fork-trees-es.jpg)

### Disparos, humo y explosiones

Los destellos y el humo también son imágenes planas. Donde tocaban una pared se cortaban en línea recta. Ahora se difuminan en ella.

![Una explosión contra una pared, antes y después](docs/images/fork-shots-es.jpg)

### Desenfoque de movimiento

El de la PS2 faltaba en el motor gráfico del proyecto original y vuelve como opción. Hay además uno nuevo, muy breve, al transformarte.
Ese no es de la PS2 y tiene su propia fila.

![Al transformarse, antes y después](docs/images/fork-blur-es.jpg)

### La resolución de la PS2

*Escala de dibujo > Original de PS2* dibuja con los 512x448 píxeles de la consola, en cualquier modo. En el modo PS2, la escala
automática parte de ahí y solo baja.

![El modo PS2 al tamaño de la ventana y al de la consola](docs/images/fork-ps2-size-es.jpg)

### Filtro CRT

Cuatro pantallas de la época, con intensidad, tamaño de los puntos, grosor de las líneas y cristal curvo ajustables:

![Las cuatro pantallas CRT de cerca](docs/images/fork-crt-es.jpg)

<p align="center"><img src="docs/images/fork-crt-tv.jpg" alt="La imagen entera en una tele con cable AV" width="80%"></p>

### Mira

La del juego ya no tiembla con el ratón. La cruz pequeña tiene separación y punto ajustables.

![Tres miras](docs/images/fork-crosshair-es.jpg)

### Dibujos de los botones

Siguen a lo que estés usando, o se quedan en el que elijas. Los de Nintendo Switch son nuevos. Los de la Steam Deck y los mandos
actuales de Xbox se leen de tu propio Steam.

![La misma indicación con cuatro controles](docs/images/fork-buttons-es.jpg)

### Menú principal

*Cómo se hizo* y *Manual* aparecen si pones esos archivos. Todo lo que añade el port está en inglés, francés, español, alemán e
italiano.

<p align="center"><img src="docs/images/fork-menu-es.jpg" alt="El menú principal con las filas nuevas" width="70%"></p>

### Lo que no se ve en una imagen

| | Antes | Después |
|---|---|---|
| **Vídeos en cualquier idioma menos el inglés** | Dos pistas de sonido a la vez: petardeaban | Una sola pista, limpia |
| **Versión europea a 50 Hz** | Siempre a 60 Hz | La pregunta del disco vuelve a servir: 25 imágenes por segundo, sus propios vídeos y la misma velocidad de juego |
| **Vulkan tras un tirón** | Solo llegaba a la pantalla la mitad de las imágenes el resto de la sesión | Se recupera |
| **FSR 1 en Vulkan** | Se cerraba el juego | Funciona |
| **El agua del Amazonas con texturas de PS2** | A bloques | Suave |
| **Tiempo de gráfica en *Bajo***, gráfica integrada AMD, 1280x800 | Unos 13 ms por imagen | Unos 8 ms |
| **Reiniciar desde F1** | Dejaba un proceso más abierto cada vez | Ninguno |

Cada cambio gráfico tiene su fila en F1, con una explicación:

![La página de gráficos de los ajustes](docs/images/fork-f1-graphics-es.jpg)

La lista completa, con lo que cambia sin tocar nada, está en **[FORK.es.md](FORK.es.md)**.

## Límites conocidos

- Lo ha probado muy poca gente: un PC, una Steam Deck y un móvil.
- Los objetos sueltos a lo lejos (cabañas, barriles) siguen entrando a puntitos. No tienen un modelo sencillo del que partir.
- En Android no hay texturas ni vídeos HD, y la mayoría de móviles con gráfica Mali no pueden con él.
- La app que crea el juego en el propio móvil y el instalador de la Steam Deck son nuevos y se han probado poco.

## Créditos y licencia

La recompilación, el motor gráfico y el sonido son obra de **kayliox** y de las personas que nombra el
[README original](README-ORIGINAL.md#credits), sobre [PS2Recomp](https://github.com/ran-j/PS2Recomp), de ran-j. Si te gusta esto, visita
[el proyecto original](https://github.com/kayliox/transformers-armada-recomp).

Los cambios de esta versión se han escrito con un asistente de IA (Claude) y los ha dirigido y probado el dueño de este fork.

Licencia: [GPL-3.0](LICENSE), la misma que el original. Terceros: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

Es un proyecto de aficionados, no oficial y sin relación con Hasbro, Atari, Melbourne House o Sony. *Transformers* es una marca de
Hasbro. Las imágenes son capturas del juego, a modo de ilustración.

El icono de la app de Android lo ha creado el dueño de este fork, pasando filtros ([make_icon.py](android/make_icon.py)) a capturas del
menú hechas con su copia original del juego. No es un archivo del disco. El personaje es de sus propietarios: si el icono no se puede
redistribuir, se quita.
