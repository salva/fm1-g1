# G1FS: perfil implementado 1, mapa USB 2

El experimento opcional [SND2 y mapas USB 3 y 4](SOUNDS.md) amplía GFP1 y
separa los sonidos editables de los proyectos y de SYS2. Las direcciones
y límites de mapa 2 siguientes son los de la compilación normal.

## Volumen de sistema SYS2

En las compilaciones con `G1_SOUNDS`, SYS2 sólo contiene `transport`,
`buttons`, `policy` y la tabla de compresión compartida. Las 16 animaciones
residen en sus carpetas de sonido en SND2. Lo que sigue describe el
perfil sin biblioteca de sonidos.

`--freertos --forth` usa dos volúmenes distintos. SYS2 contiene los
programas Forth de solo lectura y GFP1 los datos de usuario. SYS2 no ocupa
sectores de GFP1 ni de la reserva de expansión. No se asignan claves del
usuario, no hay GC en SYS2 y el mapa de copia USB no cambia.

1. La primera pasada del enlazador resuelve offsets y tamaños para PI32v2.
   `tools/forth_inventory.py` extrae el bytecode de ese ELF provisional.
   No se publica un paquete de esta pasada.
2. `tools/g1fs_system.py` comprime cada fichero por separado y genera las
   claves, tamaños de caché y CRC esperado del directorio. La segunda pasada
   enlaza el cargador sin los vectores originales. `_g1_system` señala el
   final alineado de las imágenes de carga de código y datos.
3. La herramienta entrega `executable.bin` y `system.g1fs` juntos en `g1.bin`,
   con alineación final de cuatro bytes. El límite de la aplicación se
   comprueba sobre la suma. El instalador habitual actualiza ambos en el
   mismo paquete `.fwsc`. No instalar el volumen por separado ni escribirlo
   con la herramienta de recursos. No hay actualización independiente en
   caliente ni una segunda copia de recuperación de SYS2.

Cabecera de 16 B: `G1FS`, `SYS2`, cantidad de ficheros y longitud total
(enteros LE32). Directorio denso, una entrada de 12 B por fichero: clave
desde 1, offset desde el volumen, tamaño comprimido y tamaño original
(LE16), CRC32 de los bytes originales (LE32). Orden de `FILES` en
`tools/g1fs_system.py`. El lector del ordenador admite también el anterior
SYS1 (LZSS); el dispositivo solo necesita el perfil de su compilación.

SYS2 comparte una tabla Huffman canónica en flash entre todos los ficheros.
Tras las entradas hay 16 contadores LE16 (códigos de 1 a 16 bits) y 288
símbolos LE16 en orden canónico. El CRC del directorio incluye la tabla.
`tools/forth_lz.py` alterna la selección de coincidencias de coste mínimo
y el ajuste de las longitudes de código. Cada fichero empieza con historial
vacío y se lee del bit alto al bajo. Los símbolos 0–255 son literales;
256–287 copian de 2 a 33 bytes de la salida, hacia delante incluso si se
solapan. La distancia se representa por 4 bits de exponente `k` y `k` bits
de valor a sumar a `2^k`. Solo se admite relleno cero hasta el siguiente
byte. No hay tablas de probabilidad ni diccionario en RAM.

En una carga en frío de animación se comprueba el presupuesto de Render
cada 512 bytes de salida aproximadamente. El búfer sigue siendo privado
hasta validar el CRC. Control no cede al descomprimir las luces.

`app/g1fs_system.h` coteja el directorio con el ejecutable y valida límites,
longitud y CRC al abrir. Ante un error no se ejecuta el programa: el dibujo
afectado se omite o las luces se apagan. Los CRC detectan corrupción, no
autentican programas de terceros. Solo se admiten programas de la propia
compilación. Ver [pruebas y consumo de memoria](PANEL_FORTH.md).

## Volumen de usuario GFP1

Las publicaciones nuevas (`ROOT` y `DELETE`) llevan ordinal 0, marcador
`FFFF` en 18 y una entrada de 64 bits en 40, en orden little-endian. Los
diez campos de seis bits empiezan por el menos significativo: ocho para
el nombre y dos para la extensión. El cero rellena a la derecha cada
campo por separado, 1–26 son `a-z`, 27–52 `A-Z`, 53–62 `0-9` y 63 `_`.
El punto es implícito. Se distingue entre mayúsculas y minúsculas.

Los 60 bits inferiores son la identidad, incluso para una lápida.
El bit 60 activa PackBits y el 61 indica ejecución desde RAM (no concede
por sí solo permiso de ejecución). El 62 exige almacenamiento contiguo
estable, imposible en el diario móvil; el 63 está reservado. El diario
rechaza ambos. El identificador de publicación en 8 sigue siendo una
revisión, nunca el nombre del archivo. Hay 35 posiciones de caché para
nombres de aplicación y otras 29 para nombres arbitrarios, incluidas
sus lápidas. Las posiciones no se guardan en la flash.

## Geometría y primer montaje

Se excluyen por completo la imagen actual `[0,0x93000)`, **64 KiB** para
crecimiento `[0x93000,0xA3000)`, y todo a partir de `0xC8000` (anillo,
calibración, bucle anterior, actualización, diagnóstico, estado y fábrica).
La reserva no cambia el límite de imagen del cargador existente. No está
habilitada para ejecutar una imagen mayor. Nunca se borra al reservarla.

G1FS gestiona 37 sectores físicos NOR de 4096 B, 148 KiB brutos. Página 0:
`G1FS`, etiqueta de perfil `GFP1`, época u64, borrados estimados u32, CRC
u32 y sector físico u32. Se inicializa según demanda sobre sectores en blanco.
Página 15 siempre a FF. Páginas 1 a 14: registros `G1PG`. Todo little endian,
relleno FF. CRC32 reflejado, polinomio 0xEDB88320, estado inicial
`~0x31504647`, complemento final, 256 B con campo CRC a cero. No hay FAT ni
sector fijo de publicación. La etiqueta de perfil no identifica una unidad.

`app/work.h` solo lee el legado. Encuentra la secuencia más nueva con CRC
válido, incluyendo wrap de 32 bits. Usa los lectores de versiones H1 y vuelve
a serializar en el formato vigente. El resultado `G1W1`, longitud del estado,
longitud de bucle con SONG (ambas u32), estado, H1LP y H1SG, forma un único
fichero. Antes del primer dibujo, el montaje toma prestados hasta 18 748 bytes
del búfer de dibujo para el bucle y SONG. La carga del estado no debe borrarlos.
La raíz de clave 0 confirma toda la conversión. Los datos huérfanos
sin raíz no activan el formato. No existe conversión inversa automática. El
legado se congela y consume espacio a propósito, como punto de retorno.

## Registros y códec

Cabecera: magia (4), tipo (1), versión (1), bytes útiles (2), ID (8), ordinal
(2), clave (2), CRC (4). Datos en byte 24. ID lógico monotónico, recuperado
por barrido. Una copia de GC conserva ID y contenido. Tipos:

1. DATA: clave FFFF, hasta 232 B; máximo ocho páginas por fragmento.
2. ROOT: tamaño lógico y CRC32 zlib del fichero en 24 y 28, número de
   fragmentos en 32. Desde 88, hasta 15 descriptores de 11 B: ID, longitud
   lógica u16 y número de páginas. Máximo lógico 24 KiB por fichero.
3. DELETE: lápida persistente, una como máximo por clave eliminada.
4. RECLAIM: sector víctima relativo, desgaste nuevo y época anterior a
   partir de 24. Su ID es la época de la nueva cabecera. La intención
   pendiente se resuelve en reposo antes de admitir más escrituras.

Solo al importar páginas antiguas, la clave fija la representación y se
traduce al nombre de aplicación. Trabajo (0), proyectos (1–32), presets y
recursos (34–47): PackBits G1, siempre. Configuración separada (33) y bancos
(48–63): bytes exactos. El host prepara el audio; G1FS nunca lo recomprime.
Las claves 33–63 son infraestructura: no hay todavía instalador de bancos ni
se han extraído del ejecutable las muestras de H1. Sin política adaptativa.
Cada fragmento de 1640 B se procesa por separado. Control bajo 7 bits =
longitud menos uno; bit 7 repite el byte siguiente, sin él siguen literales.
Se codifican repeticiones de al menos tres bytes. Peor caso 1653 B: cada
corte por repetición ahorra como mínimo el control extra de literales.

## Escritura y desgaste

Comparación exacta de fragmentos antes de escribir; si no cambia nada no
se publica otra raíz. Copiar un proyecto solo publica otra raíz. Escribir
primero los datos y después la raíz, con relectura por página. Se conservan
28 páginas para reciclaje y se presupuesta un máximo de 121 para trabajo.
El límite de admisión de copias es conservador: páginas vivas + 121 + nueva
raíz ≤ 370. Puede agotarse la capacidad antes que los números de proyecto.

Guardado de tomas por páginas durante reproducción como H1, sin borrados;
la generación de la toma invalida una escritura incompleta. Ajustes con el
retardo del motor y SAVE explícito. Reciclaje en reposo, sin voces ni colas
según `h1_silent`. La recogida puede copiar varias páginas antes de un
borrado. Primero se revalida el volumen sin la víctima. Los sectores menos
gastados tienen preferencia; hay rotación de datos fríos al superar 32 ciclos
de diferencia. El contador es una estimación desde la inicialización, no
incluye desgaste anterior ni todos los reintentos físicos tras un apagado.

`tests/g1fs.c` simula NOR con cortes en programación y borrado. `tests/migrate.py`
verifica la primera conversión, el contenido de SONG, la independencia del
original y el rechazo de datos ajenos. `tests/projects.txt` y `looppower.txt`
recorren panel, reinicio y reproducción. Pendiente en hardware: arranque,
latencia máxima de programación y GC, interrupción de alimentación real,
polifonía, ambas memorias y conservación durante una actualización.
