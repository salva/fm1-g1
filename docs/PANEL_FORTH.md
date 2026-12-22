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

Cada programa es un vector `static const` independiente en flash XIP.
Al entrar, el PC de la VM apunta al primer byte del programa solicitado;
el procesador trae las líneas de flash según las necesita. No hay copia de
todos los programas al arrancar, ni una copia RAM por instrumento. La caché
del chip puede retener líneas; no hay una operación de descarga explícita.

Render usa el espacio de trabajo de las animaciones **después** de volver
del dibujo para ejecutar `transport`. Control puede interrumpir Render
en un punto seguro: `buttons` usa sus propios locales y pilas en la pila
de Control (2 + 3 + 2 celdas de 4 B en PI32v2, sin contar llamadas C).
No puede usar el área temporal de dibujo, bucles ni operaciones gráficas.
No invocar la VM desde audio ni desde otras interrupciones.

Si en el futuro se comprimen programas, comparar cada `.bin` por separado
e incluir en el coste el índice, el decodificador y el espacio de trabajo.
No sustituir el código de Render suspendido: su PC y sus retornos apuntan
al programa activo. Control necesita acceso independiente incluso entonces.

## Reproducir

```sh
python3 tools/compile_art.py --listing build/listings
python3 tools/compile_art.py --check
python3 tests/artforth.py
G1_FORTH=1 sh tests/run_rtos.sh
./build.sh --freertos --forth --release 0.2.0
python3 tools/forth_inventory.py build/freertos-forth/app/build/g1.elf --export build/forth-raw
```

El inventario comprueba la ubicación de los 18 programas en el ELF de
destino. Los binarios exportados contienen los offsets reales de PI32v2;
no son módulos independientes de sus tablas de enlaces. Los listados de
las animaciones conservan la traducción optimizada del C comentado.

En `3471398`, 51 981 B de bytecode (197 B de luces y 521 B de transporte).
Imagen de dos núcleos: 512 628 B frente a 513 628 B en `f840a9b`, con
416 496 B de SRAM en ambos casos. No atribuir todo el ahorro a Forth:
el ensayo previo con `APART` en ambos auxiliares nativos del indicador
ya reducía la imagen a 512 748 B. En el ensayo de grabación del emulador
estricto el intervalo máximo de entrada fue de 4707 µs, sin pérdidas TRS
ni mitades de audio tardías. Falta medirlo en el dispositivo.
