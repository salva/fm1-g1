# Art Forth: animaciones sobre FreeRTOS

`experiment/forth-animations` parte de `ad653ba`. **Mantener el dibujo
nativo por defecto.** El prototipo ahorra 12 392 B en el equipo de dos
núcleos, pero el máximo de dibujo sube de 33,03 a 39,93 ms en el emulador.
El límite de audio y la respuesta a los controles son requisitos distintos.

## Qué se ejecuta

La fuente sigue siendo el C de `core/inst_{cozy,bard,tilt}.c`. Una traducción
manual duplicaría la lógica de notas, el orden del RNG y las transiciones.
`tools/compile_art.py` lee el AST de Clang 19 con la opción nativa y traduce
las tres funciones de dibujo y nueve auxiliares a palabras posfijas. Por
ejemplo, `l@2 l@3 f* l!4` multiplica dos locales FP32 y guarda el resultado.
Las definiciones `: nombre ... ;` reciben parámetros en locales propios.
Las llamadas no son recursivas. La aritmética conserva el redondeo FP32
entre multiplicación y suma (`-ffp-contract=off`).

`tools/artforth.py` verifica profundidades en saltos, uniones y llamadas,
empaqueta constantes frecuentes y combina instrucciones adyacentes.
El compilador de destino resuelve `offsetof` y los pasos de arrays. Las
celdas admiten punteros del host sin truncarlos; en PI32v2 ocupan 32 bits.
Las tablas de `core/forth/` se compilan en flash y no se descomprimen.
No hay diccionario, intérprete de texto ni asignación dinámica en el FM-1.

| Programa | Bytes | Locales | FP32 temporales | Pila / retornos |
|---|---:|---:|---:|---:|
| COZY: weather, glass, pot | 5788 | 180 | 68 | 10 / 1 |
| BARD: leaf, vine, cr_update, creature | 7549 | 185 | 208 | 9 / 2 |
| TILT: draw_drum, draw_ball | 5244 | 92 | 8 | 10 / 1 |

`art_run` usa una zona estática de 1620 B exclusiva de Control. No es
reentrante. La física de TILT, el mosaico, las primitivas, el sondeo de
hardware, la presentación y el audio siguen siendo nativos. No se toca el
lienzo de exportación, el área persistente ni la partición de expansión.

Sólo se admite este subconjunto revisado de C. El verificador comprueba
profundidades, no tipos, índices dinámicos ni terminación. Las direcciones
son reales y los bucles tienen los límites del original. No cargar programas
externos. Al cambiar una rutina hay que regenerar, revisar conversiones,
orden de evaluación y vidas de locales, y repetir la comparación.

## Medidas

Imágenes de versión 0.2.0, mismo SDK y compilador PI32v2. Las diferencias
incluyen tablas, funciones que siguen en C, enlaces y VM.

| Variante | Imagen nativa → VM (B) | SRAM nativa → VM (B) |
|---|---:|---:|
| Dos núcleos | 566324 → 553932 | 391648 → 393328 |
| Un núcleo | 564192 → 551784 | 388080 → 389760 |

En dos núcleos quedan 27 632 B de ejecutable y 73 616 B de SRAM después
de la reserva. El primer intento con sólo las tres entradas y adaptadores
compilados para tamaño ahorró 28 B: gran parte del código estaba en los
auxiliares. Ahora `art_run` ocupa 1076 B y `art_builtin` 1026 B. Los tres
adaptadores privados incluyen código nativo integrado (546, 108 y 6556 B).

Extrapolación **optimista**: si los otros 77 416 B de funciones `*_draw`
ahorrasen la misma proporción marginal que los 31 782 B seleccionados,
contando una sola vez esos dos símbolos compartidos, resultarían
`12392 + 77416 × (12392 + 2102) / 31782 ≈ 47700 B`. No es una previsión
fiable: los tres casos incluyen auxiliares fuera de esos símbolos y los
costes de enlace dependen del instrumento. Los 40 KiB no están demostrados.

GCC 15.2, Linux, tres pasadas: mediana de la media por pasada y percentil
99 de los tiempos individuales de CPU, en µs por dibujo.

| Escena | Media nativa → VM | p99 nativo → VM |
|---|---:|---:|
| COZY | 347 → 428 | 553 → 651 |
| BARD | 525 → 720 | 758 → 1338 |
| TILT | 642 → 724 | 1016 → 1250 |
| Conjunto | 505 → 624 | 934 → 1261 |

Las 24 combinaciones iniciales × 128 fotogramas coinciden en píxeles
empaquetados, paleta, RGB565, RNG, área activa de `g_art` y momento de
los avisos sonoros (8 COZY, 8 TILT). Una entrada en la VM por dibujo.
También se comprobó con ASan y UBSan. No se compara cada variable estática
privada ni se deduce de ello identidad de audio a tiempo real.
La prueba larga añade reposo y otra serie de golpes tras el rearme de la
maceta. Coincidieron los 12 288 dibujos (512 por combinación).

`fm1-live` 0.6.0 estricto, secuencia estándar de 6,8 s, máximos en µs:

| Núcleos | Audio nativo → VM | Dibujo nativo → VM | Intervalo Control nativo → VM |
|---|---:|---:|---:|
| 2 | 2577 → 2788 | 33030 → 39930 | 69008 → 78618 |
| 1 | 2950 → 3124 | 34081 → 40220 | 75464 → 80729 |

Cada ejecución produjo 276 992 fotogramas de audio, sin perder recargas,
desbordar eventos ni agotar esperas LCD. Guardas de pila intactas. El SPL
de cuatro sectores y el cargador OTA son idénticos a los de referencia.
No son mediciones físicas. El coste de primer plano supera el margen del
10 % en dibujo. Antes de portar otros instrumentos conviene medir qué
bucles repetitivos merece la pena devolver a primitivas nativas, en especial
en BARD, y volver a medir el paquete completo.

Dos secuencias adicionales de 5,6 s confirman la pérdida de cadencia.
`pf.0` cuenta todos los fotogramas de la prueba, incluido el arranque en
COZY; `cur_i` confirma la selección final en ambas imágenes. No son FPS
aislados del instrumento ni una comparación de píxeles en el dispositivo.

| Selección final | Núcleos | Fotogramas | Máx. dibujo (µs) | Máx. intervalo Control (µs) |
|---|---:|---:|---:|---:|
| BARD (12) | 2 | 115 → 85 | 42696 → 64973 | 76290 → 93459 |
| TILT (14) | 1 | 121 → 109 | 34560 → 38326 | 79058 → 80795 |

## Reproducción en Linux

```sh
# Clang 19 sólo para regenerar o comprobar los ficheros versionados.
python3 tools/compile_art.py --check
# Para editarlos desde el C: python3 tools/compile_art.py --listing build/ir
python3 tests/artforth.py
python3 tests/artbench.py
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
