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
> **Aquí no está el juego ni hay nada para descargar y jugar.** Se compila con tu propio disco. Un programa o una APK terminados
> llevarían código sacado del juego, así que no se comparten. El `tfa-setup.exe` del proyecto original instala el original, sin
> nada de esto.

## Dónde funciona

| | Estado |
|---|---|
| **PC con Windows** | Funciona. Direct3D 12, con Vulkan como opción |
| **Steam Deck** | Funciona con Proton, con su propio modo |
| **Android** | Funciona en el único móvil en que se ha probado (Snapdragon 8 Gen 5) |
| **Steam Machine** | Tiene su propio modo, sin probar en una de verdad |
| **PS Vita** | Un experimento, todavía no se puede jugar |
| **Linux sin Proton** | Como en el proyecto original, sin volver a compilar desde estos cambios |

Todo se ha hecho y probado con el **disco europeo (SLES-52388)**. El americano (SLUS-20668) debería funcionar, pero nadie lo ha
probado con estos cambios.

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

Necesitas Windows 10 u 11 (64 bits), una gráfica con DirectX 12, unos 15 GB libres y **tu propio disco en un archivo `.iso`**.

**1. Descarga el código.** Con [Git](https://git-scm.com/download/win) instalado, abre PowerShell en la carpeta donde quieras el
juego:

```powershell
git clone --recursive -b modos-ps2-pc https://github.com/Blitzjoans/tfa-recomp-preservation
```

```powershell
cd tfa-recomp-preservation
```

**2. Compílalo con tu disco.** Cambia la ruta por la tuya:

```powershell
powershell -ExecutionPolicy Bypass -File .\setup.ps1 -Iso "D:\Juegos\Transformers.iso" -InstallPrerequisites -SkipHdTextures
```

Comprueba el disco, copia sus archivos, traduce el código del juego y crea el programa. `-InstallPrerequisites` instala las
herramientas que te falten (Python y las de C++ de Microsoft, varios GB). La primera vez tarda entre 15 y 25 minutos.

**3. Juega** con `Play.bat`.

### La pantalla de instalación

En otro PC, una Deck o un móvil, el programa puede llegar sin los archivos del juego. Entonces abre esta pantalla, busca la imagen de tu disco a su
lado y pregunta antes de copiarla:

![La pantalla de instalación: encontrado, listo, instalando, instalado](docs/images/fork-setup-es.jpg)

También sirve para desinstalar el juego más adelante, y conserva tus partidas si quieres.

### En una Steam Deck

1. Compílalo en un PC y copia la carpeta entera a la Deck.
2. En el modo escritorio, añade `out\build\transformers\RelWithDebInfo\TransformersRecomp.exe` a Steam como juego que no es de Steam.
3. En sus propiedades, en Compatibilidad, elige Proton Experimental.

### En Android

La APK la creas en tu PC, con tu disco. Pide varias herramientas instaladas a mano: en
[android/README.md](android/README.md) están los pasos y qué móviles pueden con ella (en inglés). Los archivos del juego se meten desde la propia
app, con la pantalla de arriba.

### Extras

| Qué | Cómo |
|---|---|
| **Texturas HD**, creadas en tu gráfica a partir de tu disco | En el juego, F1 > Gráficos > *Crear texturas HD*, o quita `-SkipHdTextures` del paso 2. De diez minutos a una hora o más |
| Solo **letras y botones nítidos** | El paso 2 ya los crea. Para repetirlo: `.\tools\make_hd_textures.ps1 -FontsOnly` |
| **El fondo de la pantalla de instalación** | [tools/setup_screen/README.md](tools/setup_screen/README.md) |
| **Versión con Vulkan** | `.\build.ps1 -SkipRecompile -Vulkan -BuildDir build-vulkan` |
| **Cómo se hizo y manual impreso** en el menú principal | Pon tú los archivos: [docs/PLAYING.md](docs/PLAYING.md) |

Si Windows no deja abrir un `.ps1`, pon delante `powershell -ExecutionPolicy Bypass -File`, como en el paso 2.

Más sobre compilar: [docs/BUILDING.md](docs/BUILDING.md). Si algo falla: [docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md). Las dos
guías están en inglés.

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

Cuatro pantallas de la época, con intensidad y cristal curvo ajustables:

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
- El actualizador del juego sigue a este repositorio, así que cada actualización se vuelve a compilar en tu PC.

## Créditos y licencia

La recompilación, el motor gráfico y el sonido son obra de **kayliox** y de las personas que nombra el
[README original](README-ORIGINAL.md#credits), sobre [PS2Recomp](https://github.com/ran-j/PS2Recomp), de ran-j. Si te gusta esto, visita
[el proyecto original](https://github.com/kayliox/transformers-armada-recomp).

Los cambios de esta versión se han escrito con un asistente de IA (Claude) y los ha dirigido y probado el dueño de este fork.

Licencia: [GPL-3.0](LICENSE), la misma que el original. Terceros: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

Es un proyecto de aficionados, no oficial y sin relación con Hasbro, Atari, Melbourne House o Sony. *Transformers* es una marca de
Hasbro. Las imágenes son capturas del juego, a modo de ilustración.
