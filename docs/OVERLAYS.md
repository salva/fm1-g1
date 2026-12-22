# Overlays comprimidos: contrato y criterio de activación

Para el diseño objetivo, manda el [contrato de DLL de aplicación](FORTH_APPLICATION.md#native-application-dlls).
La aplicación y los sonidos comparten una ventana. La propuesta histórica
de alternar bancos durante un fotograma no se aplica a ese diseño.

G1 0.2.0 mantiene el código en XIP y las secciones RAM de fm1-base. No hay
carga de código desde la biblioteca de datos. Para una versión con overlays,
los módulos se comprimirían **en el ordenador, dentro del firmware**. El
códec de código es independiente de G1FS. `boot_pack` de fm1-base descomprime
al arranque y no implementa por sí solo esta política.

## Unidad de carga: funcionalidad con varias entradas

Cada pantalla o banco se enlaza y comprime como bloque. En flash se propone
una cabecera de 16 bytes (versión ABI y número de entradas u16, tamaño en
RAM, tamaño comprimido y CRC32 u32), seguida del bloque LZ4. El bloque
descomprimido comienza con la tabla de punteros de función de 32 bits,
seguida del código público, auxiliares privados y constantes del módulo.
Los datos mutables que deban sobrevivir al cambio de pantalla son residentes.

Por ejemplo, la interfaz de la vista de capas sería:

```c
typedef struct {
    int  (*button)(int btn);
    void (*hold)(void);
    int  (*key)(int key, int down);
    void (*volume)(int delta);
    void (*draw)(void);
} LayersApi;
```

El código residente selecciona por ID y versión, valida la tabla y llama a
la entrada tipada dentro del despacho. No entrega el puntero al cliente.
`lv_key_up` y `lv_toast` son privados; no necesitan entrada. Un módulo puede
seguir **en caché, inactivo**, tras volver al despachador: un giro y cien
fotogramas en la misma pantalla requieren una sola descompresión. Las
pruebas de si la vista está activa deben quedar en el residente para que
`layview_hold` no provoque una carga en cada fotograma de HOME.

En HOME el renderizador del instrumento invoca primitivas `g_*`. Si se
superponen los dibujos, las primitivas, `G_POLL` y `send_some` deben quedar
residentes. La tabla `insts` conservaría un ID de banco e índice de entrada
o un adaptador residente, nunca una dirección reemplazable. `draw_layview`
puede aparecer encima de HOME: cargar dos bancos por fotograma sería legal
tras cada retorno pero costoso. Mantener esa vista residente si se eligen
los bancos de dibujos. La interfaz de audio de cada instrumento se separa
siempre de su dibujo.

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

Tras `./build.sh --release 0.2.0`, ejecutar `python3 tools/overlay_budget.py`.
Los símbolos pasados como argumentos forman un único módulo. El ensayo usa
desplazamientos en vez de direcciones definitivas, alinea a cuatro bytes,
comprime conjuntamente y comprueba cada entrada después de descomprimir.
No genera código ejecutable. Estimación del ELF E60C0150, en bytes:

| Alternativa | Entradas | XIP | Flash con tabla y cabecera | RAM máxima | Ahorro |
|---|---:|---:|---:|---:|---:|
| Vista de capas | 5 | 1 254 | 1 212 | 1 276 | 42 |
| Primitivas gráficas | 22 | 14 382 | 12 396 | 14 500 | 1 986 |
| Dibujos en un módulo | 16 | 109 410 | 86 276 | 109 492 | 23 134 |
| Dibujos en siete bancos | 2–3 por banco | 109 410 | 91 908 | 16 368 | 17 502 |

No sumar alternativas. Faltan el coste del cargador, adaptadores, cambios
del enlazado y auxiliares no capturados por los símbolos. En esa compilación
quedaban 2 364 B de SRAM sobre el margen de 8 KiB. Con el [perfil gráfico
de 4 bits y búferes rotativos](ARCHITECTURE.md#the-picture) y la tabla de seno
de un cuarto de onda en `uint16_t` quedan 89 224 B sobre ese margen;
la ventana de 16 KiB cabría sin compartir el lienzo de sistema `cv_px`.
Repetir la simulación con el nuevo ELF antes de elegir bancos.
Las bandas de pantalla de G1 sí están en uso mientras se dibuja.
