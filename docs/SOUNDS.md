# Sonidos de usuario: SND2, mapas USB 3 y 4 (experimental)

Cada subdirectorio de `/sounds` con `config.json` es un preset. El nombre
del directorio es su identidad: cambiar `name` o `priority` la conserva;
renombrar el directorio crea otra. El ordenador comprueba colisiones de
CRC32, ordena por prioridad ascendente y desempata por directorio.
`listed: false` quita una entrada del selector sin borrarla. Se admiten
hasta 128 entradas, al menos una visible.

```json
{
  "name": "MOON", "engine": "haunt", "algorithm": 2,
  "knobs": [30, 65, 50, 80], "display": "moon/display.fs",
  "priority": 35, "listed": true
}
```

Los motores son los 16 originales en minúsculas. `algorithm` empieza en
cero. Sin `algorithm` o `knobs` se conserva el valor actual del motor.
`display` es una ruta desde `/sounds`. Por ejemplo, `"display":
"haunt/display.g1f"` usa la animación de HAUNT con cualquier motor.
`"display": "moon/display.fs"` ejecuta el programa de MOON junto con
su extensión, si existe. Para superponerlo a HAUNT, usa `"display":
"haunt/display.g1f", "overlay": "moon/display.fs"`. Un propietario
oculto (`listed: false`) sigue disponible. El empaquetador resuelve las
rutas y almacena una sola copia de cada programa compartido.

Los `.g1f` son programas Forth de fábrica compilados para la tabla de
palabras nativas del propietario. El primer enlace genera cada uno en
`$out/sounds/<propietario>/display.g1f`. `extract` los incluye junto a
la configuración. Para editar una animación de usuario, usa `display.fs`.
Los proyectos conservan los números originales de motor y algoritmo;
la selección de la biblioteca se anexa como cuatro bytes al estado de
3344 bytes dentro de G1W1. Al cargar se restaura la pantalla sin reaplicar
los valores iniciales. Se leen también proyectos anteriores. Los presets
de un mismo motor comparten su estado y sus muestras; no son motores
adicionales ni canales independientes.

## Preparación

Desde la raíz, con `AC79_SDK` y `JIELI_TOOLCHAIN` configurados:

```sh
python3 tools/sounds.py init build/sounds
cp -r examples/sounds/moon build/sounds/
G1_SOUNDS=build/sounds ./build.sh --freertos --forth --release 0.2.0
out=build/freertos-forth-sounds/app/build
python3 tools/sounds.py extract "$out/sounds.g1fs" build/edited
```

Editar `build/edited`, obtener una copia completa con Companion y generar
un paquete sin recompilar G1:

```sh
python3 tools/sounds.py update before.zip "$out" build/edited build/custom.fwsc
```

El comando comprueba el manifiesto, SHA256 y CRC32 del MiB, monta GFP1
con el lector del dispositivo, extrae y verifica cada fichero, rechaza GC
pendiente y comprueba el paquete base y la capacidad antes de crear la
salida. Requiere `cc`. No escribe en el dispositivo. Para leer sonidos de
una copia de mapa 3 y comprobar una instalación con otra copia completa:

```sh
python3 tools/sounds.py extract after.zip build/recovered
python3 tools/sounds.py verify before.zip build/custom.fwsc after.zip
```

`verify` compara el intervalo completo del instalador, SPL, sector de
fábrica y contenido lógico de GFP1. También señala cambios legítimos como
un autoguardado o la importación de la calibración entre las dos copias.
No usar firmware de mapa 2 sobre un mapa 3: desconocería parte del volumen.

## Archivos y ejecución

En SND2 el propietario de Render prepara el sonido antes del primer
fotograma. Reserva conjuntamente el estado del dibujo y su programa
descomprimido, comprueba los CRC, prepara la superposición y carga el
módulo nativo si lo hay. No se asigna ni libera memoria por fotograma.
Una pausa de Render conserva el contexto. Al cambiar de sonido se espera
el retorno de la ejecución anterior antes de reutilizar la memoria.

Un programa de usuario puede declarar de 1 a 24 celdas al principio
de `draw`. Sus valores empiezan a cero y persisten entre fotogramas
de esa selección. `v0!` guarda un valor y `v0@` lo lee. Los sonidos
que comparten el mismo archivo no heredan las celdas del anterior.

```forth
: draw ( -- )
  1 cells
  120 120 40 v0@ disc    \ Brillo del fotograma anterior.
  level v0!              \ Guardar para el siguiente fotograma.
;
```

La pila de operandos y las variables temporales de los programas de
fábrica no son persistentes. Se dimensionan al compilar y se reutilizan
secuencialmente entre la animación, la superposición y el transporte.
Los botones siguen usando una pila independiente en Control.

* `bard/samples` y `twang/samples`: una grabación ADPCM-XQ por zona.
  `shared/samples`: CELLO, compartido por ambos. `plunk/drums.adpcm`:
  banco IMA. Las sustituciones deben respetar `assets/xq/mixed.json`,
  los puntos de reinicio y las tablas de PLUNK. El empaquetador valida
  tamaños e índices, no la calidad perceptual. No recomprime audio.
* `display.fs`: `: draw ( -- ) ... ;`, comentarios con `\`. Literales
  FP32, `time level k1 k2 k3 k4`, `sin cos` en vueltas, `disc glow`
  (x y radio opacidad), `ring` (x y radio ancho opacidad), `line`
  (x0 y0 x1 y1 ancho opacidad), `rect` (x y ancho alto opacidad).
  Vocabulario lineal, sin direcciones ni saltos; máximo 17 celdas y
  1024 bytes descomprimidos. El dispositivo valida opcodes y pila.
* `extension.c` opcional: módulo nativo PI32v2 con palabras `ext0` a
  `ext9` y un despachador `sound_draw`. Ver `core/sound_api.h` y
  `examples/sounds/moon`. Se enlaza para la ventana de 2048 bytes del
  ELF de destino. Solo Render la carga y ejecuta; sin datos persistentes,
  llamadas anidadas, interrupciones ni DSP. Es código nativo de confianza
  con los mismos privilegios que el firmware. El CRC no autentica código.
* SND2 guarda directorio, bancos contiguos para XIP, programas y módulos
  comprimidos por separado, y fuentes comprimidas para reedición. SYS2
  sólo contiene los programas de transporte y botones y la tabla Huffman. Las
  primitivas gráficas y los motores siguen residentes.

## Capacidad y recuperación

El comienzo de SND2 sigue al final alineado de SYS2. En el [mapa 4](MAP4.md)
se usa `G1_DYNAMIC=1` y el Companion reconstruye el volumen de proyectos.
En el mapa 3 el cargador reescribe el intervalo `[0x4000,0x93000)`:
el hueco sirve para ampliar SND2, **no**
para autoguardado. La biblioteca se cambia mediante paquete, no en caliente.
Conservar la copia completa y el paquete previo para recuperación.

GFP1 conserva sus 37 primeros sectores lógicos. Añade `[0x97000,0xA3000)`,
`[0xC8000,0xE0000)` y `[0xE5000,0xFC000)`, excluyendo sectores ocupados
por otros formatos. Son como máximo 96 sectores (384 KiB brutos), 14
páginas de 232 bytes de datos por sector antes de índices y reservas.
No se mueve el SPL, la zona de registros inferior, la preparación OTA ni
los globales y MAC finales. Se importa el panel a la clave 33 y se
mantiene la copia antigua.

Pruebas: `python3 tests/sounds.py`, `cc -O2 -DG1_FREERTOS -DG1_LIBRARY
tests/g1fs.c -o build/fs-sounds` y `build/fs-sounds`. Para el ensayo de
audio añadir `G1_BENCH_CC=1` a la compilación con MOON y ejecutar
`python3 tools/bench_xq.py /ruta/fm1-live --moon`.
