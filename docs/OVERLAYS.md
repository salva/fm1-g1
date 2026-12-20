# Overlays comprimidos: contrato y criterio de activación

G1 0.2.0 mantiene el código en XIP y las secciones RAM de fm1-base. No hay
carga de código desde la biblioteca de datos. Para una versión con overlays,
los módulos se comprimirían **en el ordenador, dentro del firmware**. El
códec de código es independiente de G1FS. `boot_pack` de fm1-base descomprime
al arranque y no implementa por sí solo esta política.

## Una única ventana, sin anidamiento

- El enlazador asigna a todos los segmentos la misma dirección de ejecución
  y distintas posiciones comprimidas en flash. No hace falta PIC si la
  ventana tiene dirección fija. Tamaño de RAM: máximo de los tamaños
  descomprimidos y alineados, más estado residente del cargador.
- Secuencia permitida: `resident → A → resident → B → resident`, **después**
  de retornar por completo de A. `A → B` y `A → resident → B` están prohibidas,
  incluso si A y B caben juntos. Si A y B comparten una función, esa función
  debe ser residente o formar parte de un único módulo común con ambos.
- Un solo despachador residente, exclusivamente desde el bucle principal.
  Estados libre, cargando, ejecutando; rechazar reentrada incluso al mismo
  módulo. Nunca esperar por el cerrojo desde una interrupción. Liberar solo
  después del retorno, sin marcos, temporizadores, callbacks, punteros a
  constantes, DMA ni operaciones pendientes que dependan de esa ventana.
- Excluir las clausuras de llamadas de ISR, audio, CPU2, servicio USB en
  tiempo real, programación/borrado de flash, cargador, recuperación y
  comprobación de integridad. Ninguna dirección de overlay se publica.
- Antes de empaquetar, verificar con símbolos y relocaciones el grafo de
  llamadas transitivo, incluidos los retornos a residentes. Rechazar saltos
  indirectos sin conjunto de destinos demostrado y punteros escapados. Verificar
  tamaño, CRC, coherencia de caché y límites de ejecución en el equipo antes
  de transferir control. Una carga incompleta no es ejecutable.

## Medición

Tras `./build.sh --release 0.2.0`, ejecutar `python3 tools/overlay_budget.py`
(o pasar símbolos concretos). Mide y comprueba la descompresión LZ4 por
función; no prueba que cada función sea elegible o relocatable. En el primer
binario de prueba, las seis funciones sumaban 3794 B y ocupaban 3632 B
comprimidas. Los 162 B brutos no justifican aún el despachador, las tablas,
la descompresión y una ventana de al menos 1006 B. Repetir con módulos de
edición mayores antes de reservar SRAM. Criterio: ahorro neto medido en el
paquete, sin reducir el margen de seguridad de RAM ni la continuidad de audio.
