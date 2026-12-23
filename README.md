# G1 para M‑VAVE FM‑1

Firmware experimental 0.2.0. Deriva de [H1](https://github.com/jakehandy/h1)
`144e131` y G1 Companion `2218b7c`. [Manual de H1](H1-README.md) para
síntesis y secuenciador. Sus descargas e instrucciones de instalación son de
H1, no de esta variante. El ejecutable permanece en XIP.

**Diseño objetivo de G1:** [aplicación musical en Forth y servicios
nativos](docs/FORTH_APPLICATION.md) · [migración, presupuestos y pruebas
de aceptación](docs/FORTH_MIGRATION.md). Para el estado ya implementado,
ver [Forth de panel](docs/PANEL_FORTH.md), [arranque editable en Forth](docs/STARTUP.md)
y [FreeRTOS](docs/FREERTOS.md).

## Funcionalidad

- **Base de sistema:** FreeRTOS 10.6.2 cooperativo opcional (`--freertos`),
  servicios y políticas en Forth, y sistema de ficheros G1FS con migración
  desde H1. La aplicación sigue ejecutándose en XIP.
- **Varias canciones:** hasta 32 proyectos musicales guardados además del
  trabajo actual, con instantáneas completas y selección 01–32 desde el panel.
- **Motores y sonidos reemplazables:** biblioteca de sonidos de usuario SND2
  con presets que eligen motor, algoritmo, knobs y programa de dibujo Forth;
  admite overlays, dibujos propios y extensiones nativas (mapas USB 3 y 4).
- **Todo reprogramable:** luces, transporte y decisiones de Control en Forth
  (`core/forth/*.fs`), arranque editable `startup.fs` (G1I4) y programas de
  dibujo por sonido, sin recompilar el firmware para cambiarlos.
- **Copia de solo lectura por USB-MIDI:** volcado verificado de la flash
  (protocolo G1, mapa 2; mapas 3 y 4 con SND2) sin operaciones de escritura,
  borrado ni restauración.

El [perfil gráfico de animación](docs/ARCHITECTURE.md#the-picture) usa 4 bits
por píxel: negro, blanco, rojo, verde y doce tonos del instrumento. En LOOP,
el indicador parpadea en blanco al armar, se vuelve rojo al grabar y verde al
reproducir. Cada fotograma conserva su paleta para actualizar solo las zonas
cuyo color visible ha cambiado.

## Primer arranque

Conservar antes un volcado completo verificado. El primer arranque busca
G1FS en `[0xA3000,0xC8000)`. Si está en blanco, importa el estado A/B de H1,
el último registro íntegro del anillo con su arreglo SONG (en su defecto,
el bucle antiguo) y publica `work/current`. Si no hay música crea un trabajo
vacío. Antes de usarlo vuelve a montar y leer la copia. No hay un formateo
masivo ni se reclama el espacio antiguo. Una vez publicada la raíz, los
arranques siguientes usan G1FS. No volver a H1 para editar en paralelo:
H1 verá el punto de partida, no las ediciones posteriores en G1.

`G1FS READ ONLY` indica almacenamiento no reconocido, fallo de validación o
arranque de recuperación. No guardar en este estado; conservar el volcado.
La copia USB sigue siendo de lectura y comunica **mapa 2**. Un lector que
solo entienda el anillo de H1 puede mostrar la pieza anterior a la conversión.

## Proyectos

Con el transporte parado, mantener **EDIT**, pulsar **SAVE** y soltar
ambos. Girar **SELECT** para elegir 01–32. El número no reserva espacio.

| Botón | Resultado |
|---|---|
| SAVE | Guardar la pieza en el número elegido. Si está ocupado, repetir para reemplazar. |
| EDIT | Repetir para cargar. Sustituye el trabajo actual y reinicia el aparato, incluido USB. |
| REC | Repetir para borrar la copia elegida. No borra la pieza activa. |
| HOME | Cancelar y salir. |

Confirmación de tres segundos. Los proyectos en esta primera versión son
instantáneas completas **incluidos los ajustes H1**. Guardar una variación
antes de cargar otra. SAVE normal solicita persistir el trabajo, sin tocar
las copias numeradas. `STOP TO SAVE` pide parar para reciclar sectores;
no apagar con cambios pendientes. `NO SPACE` no confirma un proyecto.

## Compilación y pruebas

```sh
git submodule update --init --recursive
sh tests/run_tests.sh
# Definir JIELI_TOOLCHAIN y AC79_SDK como indica base/README.md
./build.sh --release 0.2.0
```

Resultado local: `app/build/g1-0.2.0.fwsc` (`FM-1_471000200`). Probar
primero en simulación. No validado aún en un FM‑1 físico. Las imágenes
`dist/h1.rfm1` y los metadatos de publicación de H1 son históricos.

[Formato, migración y desgaste](docs/G1FS.md) · [Overlays](docs/OVERLAYS.md)

[Biblioteca de sonidos, programas de dibujo y extensiones nativas](docs/SOUNDS.md)

[Comparación con FM1 Open: arquitectura, RTOS y plan de trabajo](docs/FM1-OPEN-COMPARISON.md)

[Experimento FreeRTOS 10.6.2: compilación, arquitectura y pruebas](docs/FREERTOS.md)

[Art Forth: tamaño, fidelidad y cadencia de los 16 instrumentos](docs/ART_FORTH.md)

## Licencia y créditos

- H1 © 2026 Jake Handy, MIT (`LICENSE`).
- Cambios de G1 © 2026 Salvador Fandiño (sfandino@yahoo.com), MIT.
- fm1-base y felucca-bsp, MPL-2.0; ver `base/LICENSING.md`, `base/bsp/NOTICE`
  y `docs/SAMPLES.md`.
