# FreeRTOS 10.6.2 en G1: cinco servicios cooperativos

La rama `experiment/freertos-10.6.2` parte de `3fd649e`. La variante es
opcional. Para comparar, la compilación normal sigue sin planificador.
Las medidas físicas de `docs/ART_FORTH.md` son anteriores a la tarea Render.

```sh
# Desde la raíz, con los mismos JIELI_TOOLCHAIN y AC79_SDK de fm1-base
./build.sh --release 0.2.0
./build.sh --freertos --release 0.2.0
FM1B_CPU2=0 ./build.sh --freertos --release 0.2.0
sh tests/run_rtos.sh                     # Linux, ucontext
```

Los paquetes `g1-0.2.0.fwsc` quedan respectivamente en `app/build/`,
`build/freertos/app/build/` y `build/freertos-single/app/build/`.
`tools/build_freertos.py` prepara copias de app y core, añade las unidades
al TOML e instala el resultado tras compilar. El submódulo queda fijado.
El puerto Linux prueba el mismo núcleo con otra primitiva de cambio de
contexto. RFM1/WASM sigue usando el núcleo musical portátil.

## Decisión y límites del puerto

`app/rtos/kernel` contiene `tasks.c`, `list.c`, sus cabeceras y licencia MIT,
sin cambios, de [FreeRTOS-Kernel V10.6.2](https://github.com/FreeRTOS/FreeRTOS-Kernel/tree/V10.6.2).
SHA-256 del tar.gz de codeload para `refs/tags/V10.6.2`:
`219dfc5d6f51d1e7664cdb162c33725ea7e89703bb5a2becfa6a755a0f765c45`.
El puerto de referencia de `jumkey/platform-ac79` instala sus propios
vectores y usa otra configuración de reloj e interrupciones. G1 conserva
los vectores del BSP, TIMER5 y ALNK0. CPU1 sigue dedicada al DSP. Ninguna
interrupción ni CPU1 llama al núcleo FreeRTOS.

1. El arranque, la recuperación y la selección del modo seguro siguen en
   fm1-base. En `app_boot`, Control adopta la pila en uso.
   La inicialización no escribe en ella. Se prohíben las opciones de
   FreeRTOS que la pintarían. En **esta versión** `xPortStartScheduler`
   puede volver al bucle original con el planificador activo. Revisar esta
   propiedad antes de actualizar el núcleo.
2. Los seis TCB son estáticos. Control, LCD, Storage, Comms y Render comparten
   prioridad 1; Idle tiene prioridad 0. Dar prioridad superior a Control
   impediría que una cesión voluntaria dejase avanzar a los demás. Pilas
   adicionales: LCD 4096 B, Storage 6144 B, Comms 4096 B, Render 6144 B e Idle 2048 B.
   No hay heap. El BSP amplía el límite inferior de
   pila; no aísla tareas. Hay centinelas, controles de rango al cambiar y
   medida de pila sin usar por CC 119 con lector activo. El SP guardado pertenece al
   puerto, no al TCB. El cambio síncrono `base/ble/shim/ctx.S` conserva
   `rets,r15-r4` en una llamada C. **No sirve para preempción**.
3. Las secciones críticas sólo aplazan el cambio hasta la última salida;
   no enmascaran audio. `g1_pass` e Idle recuperan hasta 32 ticks de 1 ms
   de TIMER5 por paso. Una espera finita cuenta desde la llamada, incluso
   si quedan ticks pendientes. Las notificaciones se agrupan: manda el
   estado del buzón, no el número de avisos. En Linux, Idle puede avanzar
   ticks del núcleo, pero sólo Control hace avanzar la simulación de E/S.

## Propiedad y puntos de cesión

* **Control** ejecuta el bucle de plataforma y alimenta el watchdog.
  Atiende hasta ocho paquetes MIDI por pasada (16 con más de 24 pendientes).
  Evalúa pulsaciones mantenidas antes de soltar botones
  aunque LCD siga ocupado. Una desconexión descarta los paquetes USB
  anteriores, sin perder los de TRS. El pánico tiene una marca independiente
  del canal y del espacio en la cola. CC 119 informa del intervalo máximo
  entre pasadas (GAP US) y entre lecturas de entrada (INPUT, µs), la cola
  máxima (Q), pérdidas TRS acumuladas (LOSS), desbordamientos del motor y
  pilas libres (LSCRI: LCD, Storage, Comms, Render, Idle). Una pérdida TRS
  corta el flujo dañado y solicita pánico para no dejar notas sostenidas.
* **Render** duerme hasta recibir un encargo. Control sólo lo admite con la
  superficie libre y tras la rotación anterior. `FREE → DRAWING → READY`
  no forma cola: si LCD sigue ocupado, Control continúa leyendo entradas.
  Al terminar LCD, Control publica una sola vez. No se repiten dibujos
  atrasados. El límite de 60 Hz sigue en la plataforma.
  El presupuesto de 1500 µs cuenta desde la lectura de entrada, incluyendo
  otras tareas e interrupciones. Es un umbral de cesión, no una garantía.
  Los puntos seguros incluyen primitivas después del paso SPI atómico,
  bucles de la VM, filas de LAVA, textos estables y límites entre columnas.
  La pila conserva la continuación nativa o de la VM, `Vis` y,
  para PIP, las muestras del osciloscopio. INK lee el tempo al entrar.
  Un cambio de instrumento descarta la imagen sin reiniciar el RNG ni
  consumir la inicialización de la siguiente. Control y los avisos sonoros
  de Render escriben en la misma cola de CPU0 sin ceder dentro de `post`.
  Un pánico o cambio de instrumento invalida avisos del dibujo interrumpido.
  La generación cambia al abrir una página o cambiar el significado de
  las columnas de SEQ: no se publica una mezcla de LOOP y STEP.
* **LCD** compara los colores reales y rota las dos superficies. Reserva la
  última imagen y su paleta, pero deja libre la otra para el siguiente dibujo.
  Las dos bandas RGB565 de 240 × 16 ocupan 15 360 bytes independientes.
  LCD cede tras la primera banda, al cambiar el milisegundo o tras cuatro
  bandas. Si SPI sigue ocupado cede hasta 32 veces por DMA, incluida la
  última, antes de recurrir al timeout del BSP. Render puede convertir una banda libre o
  enviarla si SPI ha terminado, sin ceder dentro de esa operación. Antes de
  volver a rotar espera la última DMA o la recuperación SPI. SEND incluye
  tiempo de dibujo concurrente; no se suma a DRAW. Linux espera la entrega
  para que las capturas sean deterministas.
* **Storage** es el único dueño de G1FS después del montaje. Control copia
  estado, LOOP y SONG sin modificar la grabación. Si audio interviene, se
  descarta la captura. El escritor secuencial conserva la continuación en
  su pila y publica la raíz al final. Control sólo confirma el guardado si
  los datos aún coinciden. GC puede suspenderse con la intención de borrado
  persistida; antes de borrar vuelve a comprobar 250 ms sin actividad,
  panel, FIFO, eventos, transporte, voces y silencio. Un nuevo SAVE o una
  edición permite reintentar después de falta de espacio. Una comparación
  interrumpida conserva el buzón ya duradero y sólo repite la comparación.
  Entre víctimas de GC se da turno a cambios pendientes sin omitir una
  recuperación obligatoria. Se miden los máximos de programación y borrado
  (`storage.program_max_us`, `storage.erase_max_us`).
* **Comms** procesa el SysEx prestado por Control antes de liberar la trama.
  Exporta una copia privada de LOOP en el lienzo de sistema `cv_px` durante
  el funcionamiento normal. Esto evita reservar otros 16396 B. Envía H/D/E
  con al menos 6 ms entre paquetes y duerme hasta el plazo o una petición.
  Control devuelve tramas ajenas sin despertar a Comms.
  La desconexión o 5 s sin progreso liberan el enlace. El backup exclusivo
  drena MIDI sin tocar notas, atiende una petición por vuelta y admite
  retransmisión. El host verifica las 4096 páginas y el CRC.

`tools/rtos-platform.patch` se aplica únicamente a la copia de compilación.
Al reintentar USB sin cable, Control separa el reset y la conexión al
menos 25 ms sin detener el bucle. Ante un primer fallo de SIE espera al
siguiente intento. El modo host y la desconexión cancelan la continuación.
El arranque inicial y la recuperación conservan la secuencia síncrona.
Antes de OTA o UBOOT se pausa Storage entre operaciones, se cancela Comms
y se espera a Render y LCD. Si OTA vuelve sin instalar, `app_ui_init` invalida la
pantalla y reanuda Storage. La ruta fatal se queda con el lienzo hasta el
reinicio. Los sectores 0–3 (`[0,0x4000)`) del paquete RTOS deben coincidir
con `7047d7a` antes de publicar el resultado local. CI también compara el
cargador RAM `loader/ota.bin` con la compilación normal.

## Coste y pruebas

### Render cooperativo (`217276a`)

| Variante 0.2.0 | Imagen (B) | SRAM usada (B) | Libre tras reserva de 8192 B |
|---|---:|---:|---:|
| RTOS nativo, CPU1 | 565928 | 414448 | 52496 |
| RTOS Forth, CPU1 | 513628 | 416496 | 50448 |
| RTOS Forth, sólo CPU0 | 511672 | 412928 | 54016 |

Respecto a la versión Forth de `55618ab`, el coste del conjunto fue de
1784 B de imagen y 6352 B de SRAM. Frente al nativo actual, Forth ahorra
52300 B de imagen. El margen de la pila Render se mide a partir del patrón
intacto, no del tamaño deducido de la cadena de llamadas.

`tools/bench_freertos.py` con `--forth` y su frase predeterminada de 6800 ms
incluye grabación, reproducción, cambios de panel, 19 operaciones de flash y
reintentos USB sin cable. En `fm1-live` 0.6.0 estricto:

| Máximo (µs) | RTOS nativo | RTOS Forth |
|---|---:|---:|
| Entre pasadas de Control | 5387 | 4987 |
| Entre lecturas de entrada | 4856 | 4829 |
| Render sin ceder, IRQ incluida | 4795 | 4774 |
| Audio, plazo 5805 | 2583 | 2499 |

No hubo mitades de audio tardías, desbordamientos ni timeouts LCD.
La primera versión con tarea Render aún dejó 44434 µs entre lecturas en
nativo. Medir por tarea permitió distinguir la espera USB en Control de
los textos y el sombreado del volumen en Render. El intervalo de lectura
no incluye el tiempo hasta la salida analógica ni mide la latencia óptica.

```sh
emu=build/fm1-emu-0.6.0-linux-x86_64/fm1-live
python3 tools/bench_freertos.py "$emu" --forth --max-input-us 8000
# Copia de flash de prueba, arrancando en BARD. No se escribe en el FM-1.
python3 tools/bench_input.py "$emu" build/freertos-forth/app/build/g1-0.2.0.fwsc flash.bin BARD
```

El ensayo USB de 16 instrumentos (misma flash, frase de 4,992 s y
arranque independiente por instrumento) dio 37,125 FPS de media. Las 16
lecturas cumplieron el límite de 8000 µs entre entradas; el máximo fue
5944 µs en PLUNK/HALL. Sin desbordamientos ni pérdidas TRS registradas.
Comparación con el paquete Forth de `55618ab` en el mismo emulador:

| Preset | FPS antes → después | Máximo entre pasadas de Control (µs) | Entrada actual (µs) |
|---|---:|---:|---:|
| HAUNT/DEEP | 26 → 24 | 63303 → 5567 | 5564 |
| KNOT/PURE | 36 → 35 | 38749 → 5158 | 4926 |
| LAVA/HOOVER | 41 → 40 | 28377 → 4005 | 3918 |

En un ensayo aparte de ocho notas USB sostenidas en HAUNT/SEANCE, CC 119
indicó 5397 µs entre entradas y un máximo del 61 % del plazo de audio.
Usar `--shot` para inyectar `FM1_USB_SEND`: en esta versión `--bench`
puede enumerar el dispositivo sin enviar la frase. Verificar siempre el
preset y las dos respuestas PERF.

### Referencias previas

Medidas históricas anteriores a las bandas independientes y a Art Forth:

| Variante 0.2.0 | Imagen (B) | SRAM usada (B) | Libre tras reserva de 8192 B |
|---|---:|---:|---:|
| Sin RTOS, doble núcleo | 561728 | 355884 | 111060 |
| FreeRTOS, doble núcleo | 566324 | 391648 | 75296 |
| FreeRTOS, un núcleo | 564192 | 388080 | 78864 |

Con dos núcleos, el coste frente a la variante normal es 4596 B de imagen
y 35764 B de SRAM. Quedan 15240 B en el espacio ejecutable de 581564 B.
No se toca la reserva de expansión de 64 KiB ni G1FS.

`tests/run_rtos.sh` comprueba cambios de tarea, reloj y desbordamiento,
reinicios simulados, DMA con punteros vivos y fallos SPI, proyectos, USB,
LOOP y exportación. Compara los 16 instrumentos y las pantallas adicionales
con el host normal, y exige WAV idénticos para las pistas y los silencios.
El host no simula el tiempo real de cada banda: el test de DMA fuerza los
cambios de milisegundo.

Tras compilar las tres variantes, `python3 tools/bench_freertos.py /ruta/a/fm1-live`
ejecuta fm1-emu v0.6.0, comprueba los cargadores y lee los contadores de
cada ELF con `readelf`. Los artefactos quedan en `build/bench-*/`. Comando
equivalente por variante, desde directorios separados:

```sh
FM1_STRICT=1 FM1_BENCH_KEYS='1900:mB07701,2100:REC,2200:REC^,2300:C4@100,2500:E4@95,2600:G4@90,2800:C4^,2900:E4^,3000:G4^,3500:REC,3600:REC^,3920:m904070,4200:m804000,4650:e0:+3,5300:C4@100,5700:C4^' \
  FM1_BENCH_WAV=audio.raw FM1_BENCH_PANEL=panel.ppm FM1_DUMPRAM=ram.bin \
  fm1-live --fwsc /ruta/al/g1-0.2.0.fwsc --bench 6800
```

Las tres imágenes produjeron 276992 cuadros reales según el emulador,
sin mitades de audio tardías, desbordamientos de eventos ni timeouts LCD.
El emulador contó 19 operaciones de flash con RTOS y 29 sin él. Los
máximos de `app_render` fueron 2577 µs (RTOS doble), 2950 µs (RTOS simple)
y 2653 µs (normal) frente a 5805 µs por bloque. Este ensayo no inyecta USB.

El máximo entre pasadas de Control, sin incluir el borrado inicial de
pantalla, fue 69008 µs con dos núcleos y 75464 µs con uno. En el doble,
el máximo de dibujo fue 33030 µs. **Sigue pendiente la latencia de entrada**:
no confundir un plazo de audio cumplido con respuesta inmediata al panel.
Los contadores se leen en `ram.bin` mediante los símbolos del ELF de cada
variante (`readelf -sW`, dirección menos `0x1c00000`). En ambos casos
quedaron intactos 3684 B de pila LCD, 5692 B de Storage, 3672 B de Comms
y 1988 B de Idle; la prueba no cubre el uso máximo de estas pilas.

SHA-256 idénticos en los tres paquetes de prueba:

* SPL, 16384 B a partir de `0x400 + 20` en el paquete:
  `f36f2ab8cd6f3ff14e4b4453a15909ff24132fbc9d76f81e70d42e532c0a99be`.
* `loader/ota.bin`:
  `4314438cd9cbdeed3f2565a5baaedada6060728f03f1b653acb62ba855eacfb5`.

## Pendiente en hardware

Validar en hardware arranques, recuperación REC, OTA, fallo de CPU1,
registros y pila con interrupciones anidadas. Medir máximos de audio,
latencia MIDI, rendimiento LCD y fallos USB con ocho voces, diez canales
USB y guardados. Comparar también con una llamada directa a MIDI entre
bandas: aún no se ha demostrado una ventaja de latencia por usar tareas.
El dibujo puede ceder, pero no se interrumpe el borrado físico de flash.
Medir por separado la pausa física de programación de página y la de
borrado de sector. Una variante con preempción requeriría otro puerto y
sincronización explícita de los recursos compartidos.
