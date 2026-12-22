# Forth de aplicación: `more-forth`

La fuente de las luces del panel es [buttons.fs](../core/forth/buttons.fs).
La del indicador LOOP/STEP es [transport.fs](../core/forth/transport.fs).
Editar esos archivos directamente. Las versiones en `ui.c` son la referencia
nativa para comparar y para las compilaciones sin `--forth`. El compilador
del panel no lee el AST de esas funciones.

## Escribir y revisar una palabra

```forth
\ Un parpadeo por cada medio segundo; no depende del número de cuadros.
: blink? ( -- flag )
    seconds 2.0 f* fraction 0.5 f<
;
```

Cada definición lleva su efecto de pila entre paréntesis. El tope está a
la derecha. El ensamblador verifica profundidades y uniones, no tipos. `2`
es entero y `2.0` es FP32. `if` consume la condición; `and` y `or` son
operadores de bits, así que hay que normalizar valores con `0 <>` antes
de combinarlos como booleanos. `pitch!` guarda y `pitch@` lee un local.
Los locales pertenecen al programa, no a cada palabra. Inicializarlos en
cada ejecución. Preferir nombres de dominio y comentarios que expliquen
qué debe ver el músico. No escribir números de opcode ni offsets a mano.

`tools/panel_forth.py` enlaza los nombres con lecturas de campos y primitivas.
Los nombres en mayúsculas son constantes de C comprobadas al compilar para
el destino. No hay intérprete de texto ni diccionario en el FM-1.

## Carga bajo demanda

En el FM-1 los programas son ficheros independientes del volumen de sistema
[G1FS SYS2](G1FS.md#volumen-de-sistema-sys2). Se comprimen en el ordenador.
La primera llamada lee el fichero, lo descomprime y comprueba su CRC antes
de entrar en la VM. Las siguientes reutilizan la copia hasta cambiar de
instrumento. No se cargan todos al arrancar. La compilación de referencia
para el host conserva vectores locales: sus offsets y punteros no tienen
las dimensiones de PI32v2.

Render usa el espacio de trabajo de las animaciones **después** de volver
del dibujo para ejecutar `transport`. Control puede interrumpir Render
en un punto seguro: `buttons` usa sus propios locales y pilas en la pila
de Control (2 + 3 + 2 celdas de 4 B en PI32v2, sin contar llamadas C).
No puede usar el área temporal de dibujo, bucles ni operaciones gráficas.
No invocar la VM desde audio ni desde otras interrupciones.

Solo Render puede sustituir la animación, y solo al entrar en otro dibujo,
después de retornar de la VM anterior. El PC y los retornos de un dibujo
suspendido permanecen válidos aunque Control cambie de instrumento. Las
luces y el indicador tienen cada uno su propia caché de código.

## Reproducir

```sh
python3 tools/compile_art.py --listing build/listings
python3 tools/compile_art.py --check
python3 tests/artforth.py
G1_FORTH=1 sh tests/run_rtos.sh
./build.sh --freertos --forth --release 0.2.0
out=build/freertos-forth/app/build
python3 tools/forth_inventory.py "$out/system.g1fs" --export build/forth-raw
python3 tests/g1fs_system.py "$out"
```

El inventario extrae los 18 ficheros de SYS2. Los binarios exportados contienen los offsets reales de PI32v2;
no son módulos independientes de sus tablas de enlaces. Los listados de
las animaciones conservan la traducción optimizada del C comentado.

## Mediciones

SYS2: para los mismos 51 981 B de bytecode, 35 928 B de flujos comprimidos,
608 B de tabla compartida y 232 B de directorio. La imagen completa de dos
núcleos pasa de 504 224 a 498 432 B (5792 B menos), sin aumentar la SRAM
estática. La diferencia de 302 B entre el ahorro del volumen y el de la
imagen incluye alineación y cambios en el código del cargador.

Como referencia, sumando los flujos de 18 compresiones independientes en
el ordenador, sin directorio ni coste del descodificador: DEFLATE crudo
`-9` 37 208 B; Zstandard `-19` 37 186 B; LZMA1 crudo con `lc=lp=pb=0`
35 650 B, con los parámetros del arranque `lc=lp=pb=1` 36 145 B.

En el emulador estricto, el máximo entre lecturas durante la grabación fue
7604 µs al descomprimir sin ceder y 4569 µs con los puntos de cesión.
No se perdieron mitades de audio. Dos recorridos desde COZY, de ocho
cambios de instrumento cada uno (PRESET +1 y −1 cada 310 ms), dieron
4064 y 4356 µs con SYS2 frente a 4200 y 4421 µs con SYS1. Son intervalos
de servicio de entrada, no tiempos de carga de un fichero.

Con SYS1, el ejecutable de dos núcleos ocupa 461 360 B y el volumen
42 862 B (232 B de directorio incluidos). Con dos bytes de alineación,
la imagen ocupa 504 224 B. El ahorro neto es de 8404 B frente a `3471398`;
la SRAM estática aumenta en 6880 B. Quedan 43 568 B tras reservar 8192 B.
El ensayo de grabación en emulador estricto dio 4803 µs de intervalo máximo
de entrada, sin mitades de audio tardías, desbordamientos ni timeouts LCD.
El volcado de RAM coincidió con el bytecode de COZY, luces e indicador.
En la frase MIDI USB de los 16 instrumentos, 37,25 FPS de media y 5993 µs
de intervalo máximo de entrada (PLUNK/HALL); todos por debajo de 8000 µs.

En `3471398`, 51 981 B de bytecode (197 B de luces y 521 B de transporte).
Imagen de dos núcleos: 512 628 B frente a 513 628 B en `f840a9b`, con
416 496 B de SRAM en ambos casos. No atribuir todo el ahorro a Forth:
el ensayo previo con `APART` en ambos auxiliares nativos del indicador
ya reducía la imagen a 512 748 B. En el ensayo de grabación del emulador
estricto el intervalo máximo de entrada fue de 4707 µs, sin pérdidas TRS
ni mitades de audio tardías. Falta medirlo en el dispositivo.
