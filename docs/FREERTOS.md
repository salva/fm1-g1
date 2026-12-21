# FreeRTOS 10.6.2 en G1: primera etapa cooperativa

La rama `experiment/freertos-10.6.2` parte de `3fd649e`. La variante es
opcional. Para comparar, la compilación normal sigue sin planificador.
No se ha probado aún en un FM-1 físico.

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
   fm1-base. En `app_boot`, Control (prioridad 2) adopta la pila en uso.
   La inicialización no escribe en ella. Se prohíben las opciones de
   FreeRTOS que la pintarían. En **esta versión** `xPortStartScheduler`
   puede volver al bucle original con el planificador activo. Revisar esta
   propiedad antes de actualizar el núcleo.
2. Los tres TCB son estáticos. LCD (prioridad 1) tiene 4096 bytes y la
   tarea inactiva 1024. No hay heap. El BSP amplía el límite inferior de
   pila; no aísla tareas. Hay centinelas, controles de rango al cambiar y
   medida de pila LCD sin usar por CC 119. El SP guardado pertenece al
   puerto, no al TCB. El cambio síncrono `base/ble/shim/ctx.S` conserva
   `rets,r15-r4` en una llamada C. **No sirve para preempción**.
3. Las secciones críticas sólo aplazan el cambio hasta la última salida;
   no enmascaran audio. `app_loop` recupera hasta 32 ticks de 1 ms por
   pasada de Control. Usar sólo notificaciones de espera indefinida:
   si Control se bloquea, el reloj del núcleo no avanza. Llegar a idle
   indicaría un fallo del protocolo; se deja actuar al watchdog.
4. Control conserva entradas, MIDI, dibujo completo, USB, OTA, G1FS y
   watchdog. Tras dibujar, pide a LCD que compare las paletas, rote los
   buffers y haga la transferencia. Si cambia el milisegundo tras enviar
   una banda, LCD notifica a Control y espera. Control atiende como máximo
   cuatro paquetes MIDI y devuelve la ejecución. Sólo Control escribe en
   la cola musical. Ningún dibujo nuevo empieza hasta recibir DONE, tras
   sincronizar la última DMA o recuperar el SPI. El modo de copia de
   seguridad mantiene su presentación directa.

## Coste y pruebas

| Variante 0.2.0 | Imagen (B) | SRAM usada (B) | Libre tras reserva de 8192 B |
|---|---:|---:|---:|
| Sin RTOS, doble núcleo | 560512 | 355836 | 111108 |
| FreeRTOS, doble núcleo | 563192 | 361464 | 105480 |
| FreeRTOS, un núcleo | 560852 | 357896 | 109048 |

Quedan 18372 bytes en el espacio ejecutable de 581564 bytes con dos
núcleos. No se toca la reserva de expansión de 64 KiB ni G1FS.

`tests/run_rtos.sh` comprueba cambios de tarea, reloj y desbordamiento,
reinicios simulados, DMA con punteros vivos y fallos SPI, proyectos, USB,
LOOP y exportación. Compara los 16 instrumentos y las pantallas adicionales
con el host normal, y exige WAV idénticos para las pistas y los silencios.
El host no simula el tiempo real de cada banda: el test de DMA fuerza los
cambios de milisegundo.

Prueba adicional con `fm1-live` de fm1-emu v0.6.0, desde un directorio
distinto por variante:

```sh
FM1_STRICT=1 FM1_BENCH_KEYS='2300:C4@100,3100:C4^' \
  FM1_BENCH_WAV=audio.raw FM1_BENCH_PANEL=panel.ppm \
  fm1-live --fwsc /ruta/al/g1-0.2.0.fwsc --bench 3400
```

Las tres imágenes produjeron audio (126976 cuadros reales según el
emulador), con cero mitades sin rellenar a tiempo. El audio de estas
ejecuciones temporizadas no es idéntico muestra por muestra.

## Antes de ampliar el planificador

Validar en hardware arranques, recuperación REC, OTA, fallo de CPU1,
registros y pila con interrupciones anidadas. Medir máximos de audio,
latencia MIDI, rendimiento LCD y fallos USB con ocho voces, diez canales
USB y guardados. Comparar también con una llamada directa a MIDI entre
bandas: aún no se ha demostrado una ventaja de latencia por usar tareas.
El cambio cooperativo no interrumpe dibujos largos ni el borrado de flash.
Antes de introducir esperas temporizadas, cambiar el origen de ticks;
antes de preempción, diseñar y verificar otro puerto y la sincronización
de recursos compartidos.
