# Art Forth: animaciones sobre FreeRTOS

En la rama `more-forth`, ver también [Forth de aplicación](PANEL_FORTH.md).
`--listing build/listings` añade a cada dibujo el mapa de locales y globales,
las funciones originales y comentarios sobre las fases del dibujo. Los
comentarios no ocupan espacio en la imagen. Las cifras siguientes son
históricas, anteriores al experimento del panel.

`experiment/forth-animations` parte de `ad653ba`. **Mantener el dibujo
nativo por defecto.** La variante `--freertos --forth` de los 16 instrumentos
ahorra 55 388 B de flash en dos núcleos a cambio de 2048 B de SRAM.
El límite de audio y la respuesta a los controles son requisitos distintos.

## Qué se ejecuta

La fuente sigue siendo el C de `core/inst_*.c`. Una traducción
manual duplicaría la lógica de notas, el orden del RNG y las transiciones.
`tools/compile_art.py` lee el AST de Clang 19 con la opción nativa y traduce
las 16 funciones de dibujo y auxiliares seleccionados a palabras posfijas. Por
ejemplo, `l@2 l@3 f* l!4` multiplica dos locales FP32 y guarda el resultado.
Las definiciones `: nombre ... ;` reciben parámetros en locales propios.
Las llamadas no son recursivas. La aritmética conserva el redondeo FP32
entre multiplicación y suma (`-ffp-contract=off`).

`tools/artforth.py` verifica profundidades en saltos, uniones y llamadas,
empaqueta constantes frecuentes y combina instrucciones adyacentes.
Los saltos relativos cortos se amplían hasta estabilizar las distancias.
Los índices constantes de arrays temporales se incorporan a la dirección.
El compilador de destino resuelve `offsetof` y los pasos de arrays. Las
celdas admiten punteros del host sin truncarlos; en PI32v2 ocupan 32 bits.
La referencia original ejecutaba las tablas de `core/forth/` desde flash.
En `more-forth` con biblioteca de sonidos, los botones, el transporte y `policy`
se descomprimen desde [G1FS SYS2](G1FS.md#volumen-de-sistema-sys2)
al arrancar. Las animaciones se cargan desde [SND2](SOUNDS.md) al
iniciar cada selección. El espacio compartido se dimensiona por el máximo
de `estado + programa` de un mismo dibujo. No hay diccionario, intérprete
de texto ni asignaciones por fotograma.

| Programa | Bytes | Locales | Celdas temporales | Pila / retornos |
|---|---:|---:|---:|---:|
| COZY | 5481 | 176 | 68 | 10 / 1 |
| ORBIT | 3460 | 89 | 24 | 10 / 3 |
| KOI | 3937 | 129 | 28 | 8 / 1 |
| HAUNT | 5309 | 121 | 56 | 17 / 2 |
| TIDE | 3743 | 126 | 102 | 11 / 2 |
| PIP | 1331 | 37 | 0 | 10 / 0 |
| BONK | 2568 | 64 | 20 | 9 / 1 |
| URCHIN | 1182 | 32 | 12 | 8 / 1 |
| TWANG | 2454 | 73 | 37 | 9 / 1 |
| LAVA | 1021 | 33 | 0 | 7 / 0 |
| KNOT | 1302 | 42 | 38 | 11 / 0 |
| INK | 1318 | 38 | 16 | 9 / 0 |
| BARD | 6155 | 167 | 120 | 10 / 2 |
| TURBO | 4782 | 125 | 28 | 10 / 1 |
| TILT | 4666 | 88 | 8 | 9 / 1 |
| PLUNK | 3069 | 68 | 48 | 10 / 0 |

`art_run` usa una zona estática de 1264 B exclusiva de Control. No es
reentrante. La física de TILT, el mosaico, las primitivas, el sondeo de
hardware, la presentación y el audio siguen siendo nativos. No se toca el
lienzo de exportación, el área persistente ni la partición de expansión.

## Un solo tipo de curva

`tools/artpaths.py` genera cuatro motivos de BARD de 111 B en total.
La espiral se convierte fuera del equipo en diez Bézier cúbicas. El trazo
de la pluma es otra cúbica. Las hojas y el doble recuadro reutilizan
polígonos. `art_path` recibe la dirección del motivo, un origen, dos
vectores de base, grosor y tinta. Así se gira, escala o refleja cada
instancia sin pila de transformaciones global. Las coordenadas locales
son pares de bytes con signo. El grosor se expresa en píxeles de pantalla.

`core/artpath.c` subdivide las curvas ya transformadas con un límite de
error de cuerda de 0,4 píxeles respecto a la cúbica cuantizada. El máximo
son seis niveles, 64 puntos y 688 B estáticos. Si se supera el límite se
omite el motivo entero. Sólo se rellenan polígonos convexos de 3–8 puntos
validados al generar. La trama no admite datos externos.

Los bucles de notación y tallos, ventanas de COZY y paredes y selección
de profundidad de TILT se ejecutan por lotes en C. La ondulación de cada
tallo conserva su fase y ruido. `strands` necesita un array automático de
272 B. Las guardas de las tareas auxiliares no miden la pila de Control.

Sólo se admite este subconjunto revisado de C. El verificador comprueba
profundidades, no tipos, índices dinámicos ni terminación. Las direcciones
son reales y los bucles tienen los límites del original. No cargar programas
externos. Al cambiar una rutina hay que regenerar, revisar conversiones,
orden de evaluación y vidas de locales, y repetir la comparación.

## Qué trazos merece la pena sustituir

Se miden fotogramas terminados en la frase de 4,992 s descrita abajo.
Cada fila compara el Forth previo con el cambio indicado; no son medidas
físicas. Las diferencias de uno o dos fotogramas no demuestran una mejora.

| Cambio | Muestras o tramos anteriores → nuevos | Fotogramas |
|---|---|---:|
| LAVA, MOLTEN | 41×41 → 37×37 muestras del campo | 182 → 199 |
| TIDE | 44 → 37 controles en las siete olas cercanas | 115 → 117 |
| TWANG | 23 → 12 puntos sin zumbido en una cuerda activa | 290 → 298 |
| ORBIT | 12 segmentos → 2 cúbicas por semielipse | 241 → 247 |
| PLUNK | 10 segmentos → 2 cúbicas en la junta | 78 → 77 |
| TURBO | 15 segmentos → 1 cúbica por borde de carretera | 96 → 94 |

`ff1246c` conserva la resolución de ACID y las demás variantes de LAVA,
las olas cortas y el remolino de TIDE y los dientes de TWANG junto al
puente. Al comparar con el original sólo se excluye del estado la rejilla
temporal de LAVA, no las gotas. A igual geometría se compara toda la unión.

`8369d13` reutiliza dos cuartos de círculo en ORBIT y PLUNK y transforma
la parábola `(3t, 3t²)` en ambos bordes de TURBO. La máscara conserva su
fórmula. El rasterizador sigue convirtiendo las cúbicas en líneas según
su curvatura. La imagen dual baja de 511 216 a 510 936 B, con 393 696 B de
SRAM estática. Los tres cambios dieron menos de un 1 % de píxeles distintos
por dibujo frente al C original en la prueba larga.

Conservar los segmentos cuando definen dientes o facetas (BONK, KOI),
cuando varía la tinta o el cruce en cada paso (HAUNT, KNOT) y cuando
las muestras representan directamente el sonido o la silueta (INK,
URCHIN). En TILT los óvalos reutilizan una tabla y se rellenan con ocho
vértices: la ruta de curvas sólo admite trazos. Las oscilaciones de BARD
y la niebla de COZY dependen de la fase; no son motivos rígidos.

## Coste de HAUNT, KNOT y LAVA con bandas independientes (`55618ab`)

La comparación de referencia usa `8ec8c1a` con dos bandas RGB565
independientes, FreeRTOS, Art Forth y tramado Bayer. Las bandas permiten
dibujar mientras se transmite la imagen anterior. El emulador estricto
`fm1-live` 0.6.0 con USB y la misma copia de flash dio estos FPS por CC 119:

| Instrumento | Referencia | Nativo sin VM ni rutas rediseñadas | Optimizado |
|---|---:|---:|---:|
| HAUNT / DEEP | 23 | 25 | 26 |
| KNOT / PURE | 27 | 39 | 36 |
| LAVA / HOOVER | 40 | 46 | 41 |

El ensayo nativo también cambia la geometría de LAVA; la diferencia no
se puede atribuir íntegramente a la VM. Cada lectura cubre una frase de
4,992 s (60 64 67 72 71 67 64 62 65 69 72 76 74 71 67 60, separación
312 ms, duración 266 ms, velocidades 106 84 94 80 repetidas). La resolución
es de 1 FPS; diferencias de esa magnitud no son concluyentes.

* **KNOT**: el controlador Forth calcula el estado una vez por imagen y
  encarga a C el trazado completo, sin despachar instrucciones de la VM
  para cada uno de los 385 puntos de PURE. Se conservan anchos, opacidades,
  cruces y estilos, incluido el paso especial de BOX.
* **HAUNT**: la tela sólo consume los dos bordes y hasta dos pliegues de
  once trayectorias. Se mantienen los índices originales para los hashes.
  Los haces horizontales uniformes calculan la cobertura una vez por fila,
  salvo los extremos. Se conservan las líneas de niebla y los reflejos de H1.
  El oscilador comparte el mismo valor `tsin(p2)` sin reagrupar las sumas.
* **LAVA**: cada contorno clasifica una fila a la vez. Dos máscaras de 20
  celdas comparten el vértice central. Se recorren sólo los cambios de signo
  en orden, conservando las uniones y los casos ambiguos. Se descartó una
  malla HOOVER de 36 celdas por lado: llegó a 45 FPS pero cambió hasta el
  12,61 % de los píxeles de una imagen frente a las 40 celdas originales.

La comparación con `8ec8c1a` cubrió 16 512 imágenes (129 inicios × 128):
índices, paletas, RNG y señales idénticos. Se excluyeron los caminos de
trabajo de HAUNT, no sus voces. El audio de los 129 algoritmos coincidió
bit a bit con H1 en el ensayo de acordes. La imagen de dos núcleos ocupa
511 844 B, con 410 144 B de SRAM en uso y 64 992 B libres antes de la
reserva de 8192 B.

En el FM-1 físico, tres frases consecutivas por instrumento con esta
imagen dieron HAUNT/DEEP 27, 19, 20 FPS; KNOT/PURE 40, 34, 34 FPS y
LAVA/HOOVER 42, 40, 41 FPS. Las lecturas anteriores con bandas y Bayer
fueron 17, 29 y 40 FPS respectivamente (una frase, otra sesión). No son
ensayos A/B emparejados: las voces anteriores, los controles y las colas
de sonido pueden variar. Los mayores intervalos entre pasadas de Control
fueron 58 341, 39 484 y 28 787 µs, sin desbordamientos de eventos.

## Uniones de LAVA y TIDE (`0a76426`)

`art_join` aproxima un tramo corto de B-spline entre puntos medios.
La cúbica equivalente tiene controles `(a+2k)/3` y `(b+2k)/3`, donde
`k` es el vértice original. Sólo se añade la muestra central si se aparta
más de 0,30 píxeles de la recta. No es el aplanador general de BARD.
LAVA comparte con éste el espacio temporal: conserva un punto medio
por columna y otro a la izquierda, antes de resolver los dos segmentos
de una silla. TIDE conserva los extremos y suaviza después del remolino.

La imagen de dos núcleos pasa de 509 900 a 510 844 B (+944 B), con la misma
SRAM estática. En la frase de 4,992 s descrita abajo, la VM anterior y la
nueva dieron 191 → 182 fotogramas en LAVA y 118 → 115 en TIDE.
Con ASan/UBSan, 8704 dibujos de ambos instrumentos coinciden exactamente
con el C que utiliza las mismas curvas. Frente al C original los máximos
de píxeles modificados / MAE normalizado fueron 13,89 % / 2,53 % en LAVA
(QUAKE) y 8,61 % / 2,47 % en TIDE. Los límites son 15 % / 3 % y 10 % / 3 %
respectivamente. Sólo se toleran cambios de píxeles, nunca de estado.

## Medidas de los 16 instrumentos antes de suavizar LAVA y TIDE (`46b4baa`)

| Variante 0.2.0 | Imagen original → VM (B) | SRAM original → VM (B) |
|---|---:|---:|
| Dos núcleos | 566324 → 509900 | 391648 → 393696 |
| Un núcleo | 564192 → 507752 | 388080 → 390128 |

Son 51 921 B de bytecode. En dos núcleos quedan 71 664 B en la ranura
ejecutable, aparte de los 64 KiB reservados, y 73 248 B de SRAM utilizables
tras la reserva. Se supera el umbral de ahorro de 40 KiB.

La primera versión completa (`c9ef08f`) ocupaba 511 388 B. Compartir las
llamadas a `sqrtfx`, `rsqrtf`, `exp2fx`, `rng_s` y `ease_out` entre instrumentos
y codificar en un byte los desplazamientos de campos de registros pequeños
ahorra otros 1488 B de imagen en conjunto. El compilador C comprueba que
cada desplazamiento cabe en destino. Los registros grandes siguen usando
dos bytes. HAUNT usa la llamada extendida para 17 argumentos.

Se mantienen en C, entre otros, el campo de LAVA, las máscaras de PIP y la
precipitación de PLUNK. No se añaden variantes de línea y disco: ya tienen
una única implementación. Una pareja seno/coseno sólo compensa si se
reutiliza exactamente el mismo argumento sin repetir efectos laterales.
Las transformaciones de BONK y BARD difieren en reflexión y orden FP32;
antes de compartirlas se debe medir el coste total y comprobar la imagen.

Para comprobar la refactorización de C se compiló el mismo banco contra
`d24fbd0`: 129 arranques × 128 dibujos sin diferencias frente al C actual
sin curvas nuevas. Se prueban ocho algoritmos por instrumento y nueve en
LAVA. `--only knot` permite aislar un instrumento. El banco comprueba la
unión `g_art`, paletas, panel incremental RGB565, RNG y avisos, no todas
las variables estáticas privadas. Sólo BARD admite cambios de imagen
respecto al original (0,6 % de píxeles y 0,15 % de MAE de índice / 12).
`tests/eggs.c` con la VM cubre también las pulsaciones sostenidas que no
activa la partitura de `artbench` (52 comprobaciones superadas).

Secuencia estándar de COZY, `fm1-live` 0.6.0 estricto, 6,8 s. Tiempos
máximos en µs; el recuento incluye el arranque.

| Núcleos | Fotogramas | Audio | Dibujo | Intervalo Control |
|---|---:|---:|---:|---:|
| 2 | 169 → 153 | 2577 → 2537 | 33030 → 35488 | 69008 → 72020 |
| 1 | 162 → 146 | 2950 → 2864 | 34081 → 36435 | 75464 → 78968 |

Cada ejecución produjo 276 992 fotogramas de audio, sin perder recargas,
desbordar eventos ni agotar esperas LCD. Falta medir la pila máxima de
Control y la respuesta a los controles en hardware.

### Cadencia por instrumento

Dos núcleos, emulador estricto, una ejecución por versión e instrumento.
Selección con `e6` a los 1700 ms desde COZY. Se resta `pf.0` a los 3408 ms
del valor a los 8400 ms, verificando `cur_i` y la coincidencia del prefijo
LCD de ambas duraciones de cada versión. Desde 3408 ms, una nota MIDI cada
312 ms, duración 266 ms, velocidades cíclicas 106/84/94/80:
60 64 67 72 71 67 64 62 65 69 72 76 74 71 67 60.
Se muestrea el LCD cada 16 ms; un cambio parcial durante DMA no cuenta
como fotograma adicional. La cadencia depende de la escena y del guion.

| Instrumento | FPS original | FPS VM | Cambio según recuento |
|---|---:|---:|---:|
| COZY | 27,4 | 24,8 | −9,5 % |
| ORBIT | 44,5 | 48,3 | +8,6 % |
| KOI | 14,6 | 14,0 | −4,1 % |
| HAUNT | 21,2 | 20,8 | −1,9 % |
| TIDE | 22,0 | 23,6 | +7,3 % |
| PIP | 54,7 | 54,5 | −0,4 % |
| BONK | 22,2 | 19,6 | −11,7 % |
| URCHIN | 21,4 | 24,6 | +15,0 % |
| TWANG | 58,1 | 58,1 | 0 % |
| LAVA | 37,7 | 38,3 | +1,6 % |
| KNOT | 27,6 | 21,4 | −22,5 % |
| INK | 56,5 | 56,1 | −0,7 % |
| BARD | 23,4 | 22,4 | −4,3 % |
| TURBO | 22,0 | 19,2 | −12,7 % |
| TILT | 21,8 | 22,8 | +4,6 % |
| PLUNK | 14,8 | 15,6 | +5,4 % |

En total 2447 → 2418 fotogramas (−1,2 %). KNOT, TURBO y BONK pierden
más del 10 %; el total oculta esas pérdidas. Priorizar el bucle de puntos
de KNOT antes de promover la variante. No hubo desbordamientos de eventos
ni esperas LCD agotadas en las capturas.

## Referencia histórica: prototipo de tres instrumentos (`a496e86`)

Imágenes de versión 0.2.0, mismo SDK y compilador PI32v2. Las diferencias
incluyen tablas, funciones que siguen en C, enlaces y VM.

| Variante | Imagen nativa → VM (B) | SRAM nativa → VM (B) |
|---|---:|---:|
| Dos núcleos | 566324 → 554632 | 391648 → 393616 |
| Un núcleo | 564192 → 552500 | 388080 → 390048 |

En dos núcleos quedan 26 932 B de ejecutable y 73 328 B de SRAM después
de la reserva. Frente a `d24fbd0`, el bytecode baja de 18 581 a 16 309 B
pero la imagen crece 700 B y la SRAM 288 B. El coste de los lotes nativos
y las curvas supera el ahorro en instrucciones. `art_run` ocupa 1100 B,
`art_builtin` 1026 B y `art_path` 660 B. Los 40 KiB no están demostrados.

GCC 15.2, Linux, tres pasadas: mediana de la media por pasada y percentil
99 de los tiempos individuales de CPU, en µs por dibujo.

| Escena | Media nativa → VM | p99 nativo → VM |
|---|---:|---:|
| COZY | 367 → 427 | 582 → 760 |
| BARD | 562 → 638 | 909 → 1007 |
| TILT | 700 → 739 | 1257 → 1312 |
| Conjunto | 545 → 604 | 1147 → 1190 |

Con `G1_ART_PATHS=1` en C y en la VM las 24 combinaciones iniciales
× 128 fotogramas coinciden en píxeles
empaquetados, paleta, RGB565, RNG, área activa de `g_art` y momento de
los avisos sonoros (8 COZY, 8 TILT). Una entrada en la VM por dibujo.
También se comprobó con ASan y UBSan. No se compara cada variable estática
privada ni se deduce de ello identidad de audio a tiempo real. Frente al
original, COZY y TILT siguen siendo exactos y BARD cambia como máximo
el 0,401 % de los píxeles en la prueba corta. Sólo BARD permite diferencias
de píxeles; los demás campos se comparan sin tolerancia.
La prueba larga añade reposo y otra serie de golpes tras el rearme de la
maceta. Coincidieron los 12 288 dibujos con el C vectorial (512 por
combinación). El peor cambio respecto al original fue 0,4167 % de
píxeles y el mayor error absoluto medio de índice dividido por 12 fue
0,1056 %. Se exigen límites de 0,6 % y 0,15 % por fotograma.

`fm1-live` 0.6.0 estricto, secuencia estándar de 6,8 s, máximos en µs:

| Núcleos | Audio nativo → VM | Dibujo nativo → VM | Intervalo Control nativo → VM |
|---|---:|---:|---:|
| 2 | 2577 → 2596 | 33030 → 35150 | 69008 → 71359 |
| 1 | 2950 → 2870 | 34081 → 38078 | 75464 → 75169 |

Cada ejecución produjo 276 992 fotogramas de audio, sin perder recargas,
desbordar eventos ni agotar esperas LCD. Guardas de pila intactas. El SPL
de cuatro sectores y el cargador OTA son idénticos a los de referencia.
No son mediciones físicas. En un núcleo el máximo de dibujo de esta
secuencia de COZY aún supera el margen del 10 % (+11,7 %).

Dos secuencias adicionales de 5,6 s confirman la pérdida de cadencia.
`pf.0` cuenta todos los fotogramas de la prueba, incluido el arranque en
COZY; `cur_i` confirma la selección final en ambas imágenes. No son FPS
aislados del instrumento ni una comparación de píxeles en el dispositivo.

| Selección final | Núcleos | Fotogramas | Máx. dibujo (µs) | Máx. intervalo Control (µs) |
|---|---:|---:|---:|---:|
| BARD (12) | 2 | 115 → 106 | 42696 → 45239 | 76290 → 80130 |
| TILT (14) | 1 | 121 → 118 | 34560 → 36626 | 79058 → 75582 |

## Reproducción en Linux

```sh
# Clang 19 sólo para regenerar o comprobar los ficheros versionados.
python3 tools/compile_art.py --check
# Para editarlos desde el C: python3 tools/compile_art.py --listing build/ir
python3 tests/artforth.py
cc -Icore -DG1_FORTH=1 core/artpath.c tests/artpath.c -o build/test-artpath
build/test-artpath
python3 tests/artbench.py --captures build/path-preview
python3 tests/artbench.py --long --runs 1
CC='clang-19 -fsanitize=address,undefined -fno-sanitize-recover=all' python3 tests/artbench.py --runs 1
G1_FORTH=1 sh tests/run_rtos.sh

# JIELI_TOOLCHAIN y AC79_SDK como en FREERTOS.md
./build.sh --freertos --release 0.2.0
./build.sh --freertos --forth --release 0.2.0
python3 tools/bench_freertos.py /ruta/a/fm1-live --forth
# Repetir los tres comandos con FM1B_CPU2=0 para un núcleo.
notes='2900:C4@100,3150:E4@95,3300:G4@90,3850:C4^,3950:E4^,4100:G4^'
python3 tools/bench_freertos.py /ruta/a/fm1-live --forth --duration 5600 --keys "1800:e6:-4,$notes"
FM1B_CPU2=0 python3 tools/bench_freertos.py /ruta/a/fm1-live --forth --duration 5600 --keys "1800:e6:-2,$notes"
```

Los paquetes experimentales se guardan en
`build/freertos-forth[-single]/app/build/`. Para volver al dibujo nativo
basta con omitir `--forth`.
