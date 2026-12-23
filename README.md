# G1 para M‑VAVE FM‑1

Firmware experimental 0.2.0, fork de [H1](https://github.com/jakehandy/h1)
(`144e131`) con base [fm1-base](https://github.com/charlesvestal/fm1-base) y
felucca-bsp. El [manual de H1](H1-README.md) sirve para síntesis y
secuenciador, pero sus descargas e instrucciones de instalación son de H1, no
de esta variante. El ejecutable permanece en XIP.

El [G1 Companion](https://github.com/salva/fm1-g1-companion) es la aplicación
independiente para capturar copias por USB‑MIDI, editar proyectos, escuchar,
exportar MIDI/WAV y preparar actualizaciones.

## Funcionalidad

- **Base de sistema FreeRTOS + Forth + G1FS:** FreeRTOS 10.6.2 cooperativo
  opcional (`--freertos`) con servicios Control, LCD, Storage, Comms, Render e
  Idle, TCB estáticos y sin heap; políticas y decisión en Forth; sistema de
  ficheros G1FS con migración desde H1. La compilación normal conserva el
  bucle sin planificador.
- **G1FS y almacenamiento:** volúmenes SYS2 de solo lectura para programas
  Forth y GFP1 para datos de usuario, con reparto de desgaste, publicación por
  sectores y mapa USB 2. La variante SND2 añade mapas USB 3 y 4 para separar
  sonidos, dibujos y proyectos.
- **Varias canciones (proyectos 01–32):** hasta 32 instantáneas completas
  guardadas además del trabajo actual, con selección desde el panel y
  conservación de la selección de sonido.
- **Motores y sonidos reemplazables:** biblioteca de sonidos de usuario SND2
  (`/sounds/*/config.json`) con hasta 128 presets que eligen motor, algoritmo,
  knobs, pantalla y prioridad. Los presets de un mismo motor comparten estado
  y muestras; admite dibujos Forth propios (`.fs`/`.g1f`), overlays y
  extensiones nativas.
- **Todo reprogramable:** luces, transporte y decisiones de Control en Forth
  (`core/forth/*.fs`), arranque editable `startup.fs` (G1I4 experimental),
  programas de dibujo por sonido y extensiones nativas. Sonidos, dibujos y
  arranque se sustituyen sin recompilar el firmware.
- **Copia de solo lectura por USB‑MIDI:** volcado verificado de la flash
  (protocolo G1, mapa 2; mapas 3 y 4 con SND2) con CRC por página y de toda la
  imagen, sin operaciones de escritura, borrado ni restauración.

**Diseño objetivo de G1:** [aplicación musical en Forth y servicios
nativos](docs/FORTH_APPLICATION.md) · [migración, presupuestos y pruebas
de aceptación](docs/FORTH_MIGRATION.md). Para el estado ya implementado,
ver [Forth de panel](docs/PANEL_FORTH.md), [arranque editable en Forth](docs/STARTUP.md)
y [FreeRTOS](docs/FREERTOS.md).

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

## Sonidos, dibujos y arranque editables

- **Sonidos:** cada carpeta de `/sounds` con `config.json` define nombre,
  motor, algoritmo, knobs, `display`, `overlay`, prioridad y visibilidad. El
  empaquetador resuelve rutas y comparte una copia de cada programa; el
  resultado se extrae como `sounds.g1fs` con `tools/sounds.py` y se incorpora
  con `G1_SOUNDS=...`. Ver [SOUNDS.md](docs/SOUNDS.md).
- **Dibujos y overlays:** los `.g1f` son programas Forth de fábrica compilados
  para el motor; `display.fs` permite editar una animación de usuario y
  `overlay` superpone un programa a la pantalla de otro sonido.
- **Forth de panel:** [buttons.fs](core/forth/buttons.fs),
  [transport.fs](core/forth/transport.fs) y
  [policy.fs](core/forth/policy.fs) definen luces, LOOP/STEP y decisiones
  de Control; se compilan en la variante `--forth`. Ver
  [PANEL_FORTH.md](docs/PANEL_FORTH.md).
- **Arranque en Forth (G1I4):** con `G1_INIT=1`, el BSP interpreta
  `startup.fs` antes de habilitar DSP/audio, valida palabras nativas, CRC,
  muestras y lista de sonidos, y monta los servicios; sin acceso arbitrario a
  memoria ni bucles. El Companion puede planificar, verificar y conservar el
  arranque en actualizaciones G1I4. Ver [STARTUP.md](docs/STARTUP.md).

## Compilación y pruebas

```sh
git submodule update --init --recursive
sh tests/run_tests.sh
# Definir JIELI_TOOLCHAIN y AC79_SDK como indica base/README.md
./build.sh --release 0.2.0
```

Variantes principales:

```sh
./build.sh --freertos --release 0.2.0
./build.sh --freertos --forth --release 0.2.0
sh tests/run_rtos.sh
```

Resultado local de la compilación normal: `app/build/g1-0.2.0.fwsc`
(`FM-1_471000200`). Las variantes `--freertos` y `--freertos --forth` salen
en `build/freertos/`, `build/freertos-forth/`,
`build/freertos-single/` o `build/freertos-forth-single/` según las opciones,
y `G1_SOUNDS`, `G1_INIT`, `G1_MTP`, `G1_DYNAMIC` y `G1_KERNEL` activan las
extensiones experimentales correspondientes. Probar primero en simulación. No
validado aún en un FM‑1 físico. Las imágenes `dist/h1.rfm1` y los metadatos de
publicación de H1 son históricos.

## Documentación

[G1FS: formato, migración y desgaste](docs/G1FS.md) · [Overlays](docs/OVERLAYS.md) ·
[Mapa 4](docs/MAP4.md) · [MTP](docs/MTP.md) · [GFX1](docs/GFX1.md)

[Biblioteca de sonidos, programas de dibujo y extensiones nativas](docs/SOUNDS.md)

[Arquitectura](docs/ARCHITECTURE.md) · [Kernel](docs/KERNEL.md) ·
[FreeRTOS 10.6.2](docs/FREERTOS.md)

[Forth de panel](docs/PANEL_FORTH.md) · [Arranque editable](docs/STARTUP.md) ·
[Forth: aplicación objetivo](docs/FORTH_APPLICATION.md) ·
[Forth: memoria](docs/FORTH_MEMORY.md) · [propietarios](docs/FORTH_OWNERS.md) ·
[migración](docs/FORTH_MIGRATION.md)

[Comparación con FM1 Open](docs/FM1-OPEN-COMPARISON.md) ·
[Art Forth](docs/ART_FORTH.md) · [Muestras](docs/SAMPLES.md)

## Licencia y créditos

- G1 © 2026 Salvador Fandiño (sfandino@yahoo.com), MIT.
- H1 © 2026 Jake Handy, MIT (`LICENSE`).
- fm1-base y felucca-bsp, MPL-2.0; ver `base/LICENSING.md`, `base/bsp/NOTICE`
  y `docs/SAMPLES.md`.
