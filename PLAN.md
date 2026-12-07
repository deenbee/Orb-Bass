# ORB Bass: un módulo de VCV Rack con la voz 303 de OpenRB-338

Plan del proyecto. Un módulo de VCV Rack 2 que toca la voz TB-303 de `orb-engine` (la
reimplementación en Rust del motor de ReBirth RB-338 2.01): una sola voz, dos modos de uso
(Gate/Note desde otro secuenciador, o Clock/Reset con su propio secuenciador de 16 pasos y un
editor de notas en el panel) y skins propios.

Estado: módulo completo en una primera versión (voz, modos GATE y SEQ, 8 patrones, editor con
LEDs, RANDOM) en un panel de 50 HP. El plugin es C++ puro: la voz está portada de `tb303.rs` a
`src/Tb303.cpp` y es idéntica bit a bit al motor en Rust. Faltan los skins y la publicación en la librería de VCV.

## 1. Lo que hay en orb-engine

La voz está en `crates/orb-engine/src/tb303.rs` del repositorio OpenRB-338
(`L:\opencode\openrb-338-main\source\OpenRB-338-2026.1113.1528`):

- `Tb303::new()`: la voz con los parámetros por defecto de ReBirth y 32 patrones vacíos.
- `note_on(step: [u8; 6])` con los seis bytes de un paso de ReBirth:
  `[note, slide, accent, up, down, rest]`. `note` es el semitono (0..12 dentro de la octava),
  `up`/`down` suben o bajan una octava, `rest != 0` es un silencio (no abre el gate pero sí fija el
  tono y el slide), y un paso con `slide` hace que el siguiente se deslice y salte su note-off.
- `note_off()`: cierra el gate (no hace nada mientras el último paso desliza).
- Los controles son bytes 0..127 en `live` (128 o más se sale de la tabla de afinación,
  `tune >> 2`, y de las filas de resonancia, `resonance >> 4`): `TUNE`, `CUTOFF`, `RESONANCE`, `ENVMOD`, `DECAY`,
  `ACCENT`, `WAVEFORM` (índices exportados en `tb303.rs`).
- `vintage: bool` elige el modelo de sonido: "ReBirth 2.0" (controles cada 64 muestras,
  coeficientes en rampa cada 2) o "Vintage" (controles cada 4 muestras).
- El audio sale de `ChannelDevice::process(&mut Block, &BlockContext)`, en bloques de
  `BLOCK = 64` muestras mono f32, con las tablas de `Tables::new()` en el contexto.
- El secuenciador propio de ReBirth (`SongDevice::step`) cuenta 48 ticks por paso (semicorchea),
  cierra el gate a los 24 ticks (medio paso) y lee el patrón de 98 bytes:
  `[shuffle, length, 16 × 6 bytes de paso]`.

Límites que importan aquí:

- **44.1 kHz fijos.** Las tablas (`tables/mod.rs`) llevan 1/44100 dentro.
- **Bloques de 64 muestras.** VCV procesa muestra a muestra.
- La voz sola no incluye el mezclador, la distorsión, el PCF ni el delay de ReBirth: el módulo
  saca la voz cruda.

## 2. Arquitectura

**Cambio (para la librería de VCV):** VCV compila los plugins desde el código fuente con su
toolchain de C++, sin Rust. Por eso el plugin ya no enlaza `orb-bass-core`:

- `src/Tb303.cpp`: la voz de `orb-engine/src/tb303.rs` portada línea por línea a C++
  (note-on, note-off, reset y los dos motores), con el mismo orden de operaciones y los mismos
  redondeos a f32. Se compila con `-fno-unsafe-math-optimizations -ffp-contract=off` (el
  Makefile lo añade solo a ese archivo): sin ellos el resultado cambia en el último bit.
- `src/Tb303Tables.cpp`: las tablas de la 303 (afinación, filtro, suavizador) como
  patrones de bits de f32, generadas desde el motor en Rust (`cargo test write_cpp_tables --
  --ignored` en `orb-bass-core`), para no depender del `pow`/`cos` de cada plataforma.
- `src/orb_bass.cpp`: la API en C de `orb_bass.h` sobre la voz en C++; `orb_bass.h` está
  ahora en `src/`.
- `orb-bass-core` (Rust) queda como referencia para las pruebas: `test/voice_test.cpp`
  compara la voz en C++ con ella en 2000 secuencias aleatorias (~50 millones de muestras),
  compilando con los mismos flags que Rack. `sh test/run.sh` corre todas las pruebas.

Diseño original (etapa 1):

```
orb-bass/
  PLAN.md
  orb-bass-core/      crate Rust: staticlib con API en C sobre orb_engine::tb303
    Cargo.toml        orb-engine = { path = "../../openrb-338-main/source/.../crates/orb-engine" }
    src/lib.rs
    include/orb_bass.h  (escrito a mano; una prueba comprueba las constantes)
  plugin/             plugin de VCV Rack 2 en C++ (slug `ORB`)
    plugin.json
    Makefile          llama a cargo y enlaza liborb_bass_core.a
    src/OrbBass.cpp   el módulo (slug `Bass`)
    res/              paneles SVG (skins)
```

### 2.1 API en C (`orb-bass-core`)

Un tipo opaco y funciones planas; nada de Rust cruza la frontera salvo punteros y números.

```c
typedef struct OrbBass OrbBass;

OrbBass* orb_bass_new(void);
void    orb_bass_free(OrbBass*);

/* TUNE..WAVEFORM (2..8, los índices de `live`), 0..127; lo mayor se limita a 127 */
void    orb_bass_set_param(OrbBass*, uint8_t which, uint8_t value);
uint8_t orb_bass_get_param(const OrbBass*, uint8_t which);
void    orb_bass_set_vintage(OrbBass*, bool vintage);

/* un paso: semitono -12..24 (se parte en note/up/down; fuera de rango se limita) */
void    orb_bass_note_on(OrbBass*, int32_t semitone, bool slide, bool accent, bool rest);
void    orb_bass_note_off(OrbBass*);
/* el reset de ReBirth: estado a silencio, se conservan controles y modelo de sonido */
void    orb_bass_reset(OrbBass*);

/* renderiza 64 muestras a 44.1 kHz en out[64] */
void    orb_bass_render_block(OrbBass*, float* out);
```

`Tables` se construye una vez en un `OnceLock` global (la primera llamada a `orb_bass_new`) y se
pasa en el `BlockContext`. El crate no toca nada de canciones, mods ni archivos de ReBirth.
Ninguna función entra en pánico y todas ignoran un puntero nulo; el perfil release usa
`panic = "abort"` para que nada se desenrolle hacia C++.

`orb-engine` ya expone todo lo necesario (`Tb303` y sus campos, `BlockContext`, `Tables::new`,
los traits `SongDevice`/`ChannelDevice`): no hizo falta cambiar nada en OpenRB-338.

Nota: el reset de ReBirth conserva los coeficientes del sonido 2.0, así que el primer bloque
después de `orb_bass_reset` lleva una rampa de la ganancia anterior a cero. Es fiel al original.

### 2.2 El módulo en C++

- `process()` corre por muestra. Un búfer de 64 muestras a 44.1 kHz se rellena con
  `orb_bass_render_block` cuando se vacía, y se convierte a la frecuencia de Rack con
  `dsp::SampleRateConverter` (speex) de Rack. Latencia: un bloque, ~1.5 ms.
- Los eventos (gate, nota) se aplican en el borde del bloque siguiente, como en ReBirth, donde los
  controles también se leen por bloque. Opción "precisa" a estudiar: partir el bloque en el
  evento (rompe la equivalencia con ReBirth, mejora la respuesta a gates muy cortos).
- Salida: la voz × 5 V (el 1.0 de ReBirth, su fondo de escala digital, es el nivel de audio de
  Rack) y un limitador suave (`src/Limiter.hpp`): intacto hasta 8 V, curva tanh hasta un techo
  de 10 V, continuo en valor y pendiente. Medido sobre 7500 ajustes tocando una línea a 120 BPM:
  pico mediano 1.36, percentil 90 2.76, máximo 5.65; saltos bruscos de controles en mitad de una
  nota llegan a ~21. Se puede apagar en el menú.

Alternativa descartada por ahora: rehacer las tablas para cualquier frecuencia de muestreo. Sin
conversión ni latencia, pero se pierde la equivalencia muestra a muestra con ReBirth. Se puede
retomar como un modo "nativo" más adelante.

## 3. Panel: entradas, salidas y controles

**Perillas**: TUNE, CUTOFF, RESO, ENV MOD, DECAY, ACCENT; selector WAVE (saw/square);
selector SOUND (2.0 / Vintage); selector MODE (GATE / SEQ).

**Entradas CV** (se suman a la perilla y se limitan a 0..127): CUTOFF, RESO, ENV MOD, DECAY,
ACCENT (nivel).

**Modo GATE (desde otro secuenciador)**:

- `GATE`: flanco de subida = note-on; flanco de bajada = note-off.
- `V/OCT`: 1 V/oct, 0 V = C4 (convención de Rack), redondeado al semitono, porque la voz toca
  semitonos. La voz toca C1..C4 (el semitono 0 de la API es C2, 65.41 Hz; C4 es
  `ORB_BASS_SEMITONE_C4` = 24): lo que cae fuera se dobla por octavas hacia dentro.
- `ACC`: gate de accent, leído en el note-on.
- `SLIDE`: gate de slide, leído en el note-on. Además, un legato (nuevo flanco de V/OCT con el
  gate todavía alto, o gate que se solapa) se puede tratar como slide automático: opción del menú.

**Modo SEQ (secuenciador interno)**:

- `CLOCK`: cada flanco avanza un paso. Menú: pulsos por paso (1 = semicorcheas; 2, 4, 6, 24 PPQN
  divididos).
- `RESET`: vuelve al paso 1 (el siguiente CLOCK toca el paso 1).
- `RUN` (opcional): gate de marcha.
- El gate dura medio paso (como ReBirth: 24 de 48 ticks), medido con el período entre clocks.
- `ACC`/`SLIDE` de entrada no se usan; salen del patrón.
- **Salidas extra**: `GATE`, `V/OCT`, `ACC` del secuenciador, para encadenar otros módulos.

**Salida**: `OUT` (audio).

## 3.1 Gate corto en modo GATE

El Vintage cierra el amplificador en ~1 ms al soltar el gate (constantes 0.1/0.9 cada 4
muestras); el 2.0, en ~23 ms (0.063/0.937 por bloque). En ReBirth el gate siempre dura medio paso,
pero los secuenciadores de Rack mandan gates cortos o triggers, y el Vintage sonaba cortado. Por
eso, en modo GATE, el gate de la voz dura como mínimo medio período entre gates (opción del menú,
activada por defecto); un gate más largo se respeta.

## 4. El secuenciador y el editor de notas

Hecho así (`src/Sequencer.hpp`, sin Rack, con pruebas en `test/`):

- 8 patrones de 16 pasos, longitud 1..16 y flag de shuffle por patrón; la perilla SHUFFLE es la
  cantidad global (0..127, como la de la canción en ReBirth: retrasa los pasos pares
  `shuffle/6` ticks de 48).
- El gate dura medio paso, medido con el período del reloj; el menú elige los pulsos por paso
  (1, 2, 3, 4, 6 = 24 PPQN, 12).
- El cambio de patrón espera al final del patrón; antes del primer pulso es inmediato.
- En modo SEQ la entrada V/OCT transpone el patrón.
- Salidas NOTE OUT (GATE, V/OCT, ACC) en los dos modos.
- Editor en el panel: fila de patrones + SHUF + CLEAR, fila LEN (clic = longitud), rejilla de
  13 notas (clic otra vez en la nota = silencio) y filas GATE, UP, DOWN, ACC, SLIDE. Menú:
  copiar, pegar y borrar patrón.

- Sección RANDOM (panel de 50 HP): botón y entrada TRIG que rellenan el patrón que se edita.
  Es el Random del piano roll de `orb-ui` (`tb303_editor.rs`) portado a `src/Random.hpp`,
  con el mismo generador (SplitMix64) y el mismo orden de sorteos: por porcentajes de notas,
  accent, slide y slide rest (silencio con slide, que sostiene la nota), en un rango C1..C4 y una
  escala (cromática, mayor, menor, pentatónica menor, frigia) con su tónica. Solo se rellenan los
  pasos de la longitud del patrón.

Plan original:


- Patrón con el mismo modelo que ReBirth: longitud 1..16, shuffle on/off, y por paso nota
  (C..C), octava arriba/abajo, accent, slide, silencio. Guardar varios patrones (por ejemplo 8,
  o los 32 de ReBirth) con selector.
- El estado (patrones, modo, opciones) se guarda en el JSON del patch con
  `dataToJson`/`dataFromJson`.
- Editor en el panel, dibujado con widgets propios de Rack (NanoVG): 16 columnas de paso, una
  fila de teclado de una octava para la nota, y filas de botones para UP, DOWN, ACC, SLIDE,
  silencio. El paso que suena se ilumina. Edición con ratón; teclado opcional.
- Shuffle: los pasos pares se retrasan como en ReBirth (el `shuffled` tick del motor); con reloj
  externo, el retraso es una fracción del período medido.
- egui no corre dentro de Rack: el editor de `orb-ui` (`tb303_editor.rs`) sirve de referencia de
  diseño, no de código.

## 5. Skins

- Paneles SVG en `res/`, varios temas elegibles en el menú contextual del módulo
  (Rack lo permite cambiando el SVG del panel).
- **Solo arte propio.** El panel clásico de ReBirth (el de `Standard.rbm`, sacado del Rebirth.exe
  del CD) es de Propellerhead/Reason Studios: no se distribuye en el plugin. Hay que revisar si el
  skin "modern" de `orb-ui-art` es completamente propio antes de reutilizarlo.
- **Nombre**: "TB-303" es marca de Roland y "ReBirth" de Reason Studios, y "RB-338" es el
  modelo de ReBirth: ninguno aparece en el panel ni en los nombres.
  - Plugin: nombre "ORB", slug `ORB`. Es la familia y deja sitio para más módulos (distorsión,
    PCF, 808...). El slug no se cambia una vez publicado: los patches guardados lo usan.
  - Módulo: nombre "Bass", slug `Bass` (Rack lo muestra como "ORB Bass", con la marca).
  - Carpeta y crate: `orb-bass/`, `orb-bass-core`; prefijo de la API en C: `orb_bass_`.

## 6. Compilación

- Compilar: `sh build.sh` (o `sh build.sh install`). El script pone las
  herramientas de MSYS2 en el PATH y pasa `TMP`/`TEMP`, que el runtime de MSYS2 no hereda: sin
  ellas g++ intenta escribir en `C:\WINDOWS` y falla con "Error 3".
- Rack SDK 2.x: el 2.6.6 para Windows está en `sdk/Rack-SDK` (fuera del control de versiones;
  se baja de `https://vcvrack.com/downloads/Rack-SDK-latest-win-x64.zip`). En local se compila
  con g++ de MSYS2 (`C:\msys64\mingw64\bin`, que tiene que ir primero en el PATH: si no, g++
  falla sin mensaje). La toolchain de plugins de Rack (`rack-plugin-toolchain`) para los cuatro
  destinos de la librería: Windows x64, macOS x64, macOS arm64, Linux x64.
- Rust: `crate-type = ["staticlib"]`; los destinos de cargo correspondientes
  (`x86_64-pc-windows-gnu`, porque Rack en Windows compila con MinGW, no MSVC;
  `x86_64-apple-darwin`, `aarch64-apple-darwin`, `x86_64-unknown-linux-gnu`).
- El `Makefile` del plugin llama a `cargo build --release --target ...` antes de enlazar y añade
  `liborb_bass_core.a` y las librerías del sistema que pide Rust (en Windows, según `--print native-static-libs`:
  `kernel32`, `ntdll`, `userenv`, `ws2_32`, `dbghelp`). `orb-bass-core/ctest/run.sh` ya enlaza
  así un programa en C++ con los flags de Rack y comprueba que suena.
- Riesgo principal: integrar cargo en la toolchain de Rack y en el build de la librería oficial
  (que compila desde el código fuente). Primero se prueba en local; la librería oficial después.
- `orb-engine` calcula en f64 sin FMA y redondea a f32 donde ReBirth guarda un float; compilar
  con optimizaciones normales mantiene eso (Rust no fusiona multiplicaciones y sumas solo).

## 7. Licencia

- OpenRB-338 es GPL-3.0-only; el SDK de Rack es GPL-3.0-or-later. Compatibles: el plugin se
  publica como **GPL-3.0**, con su código fuente, que es lo que exige la librería de VCV para
  plugins gratuitos de código abierto.
- Ningún archivo del original (exe, dll, DAT, mods) entra en el repo ni en el plugin.

## 8. Pruebas

- `orb-bass-core`: una prueba en Rust que toca una nota y compara el bloque con el render de
  `orb-engine` de la misma nota (iguales bit a bit).
- Una prueba que toca un patrón de ReBirth con el secuenciador del módulo a 120 BPM y lo compara
  con `orb render` de una canción de prueba que solo tiene ese patrón en el 303 (sin mezclador
  ni efectos, o con ellos neutros): mide que la conversión a Rack no cambia el sonido más allá
  del remuestreo.
- Prueba manual en Rack: un reloj (Clocked, LFO) en CLOCK, un secuenciador externo en
  GATE/V/OCT, a 44.1, 48 y 96 kHz.

## 9. Etapas

1. **Núcleo** (hecho): `orb-bass-core` con la API en C y su prueba bit a bit contra `orb-engine`.
2. **Módulo GATE**: plugin con panel provisional, GATE/V/OCT/ACC/SLIDE, perillas, CV, remuestreo.
   Compila y suena en Rack en Windows.
3. **Modo SEQ**: CLOCK/RESET, patrones en el JSON del patch, salidas GATE/V/OCT/ACC.
4. **Editor de notas** en el panel.
5. **Skins** propios y menú de temas.
6. **Compilación multiplataforma** (los cuatro destinos) y envío a la librería de VCV.

## 10. Preguntas abiertas

- ¿Cuántos patrones guarda el módulo? Por ahora 8; se puede subir a 16 o 32.
- ¿El slide por legato en modo GATE va activado por defecto?
- ¿Se agregan la distorsión y el PCF de ReBirth como opciones del módulo, o quedan para otros
  módulos?
- ¿Modo "nativo" a la frecuencia de Rack (sin remuestreo, sin equivalencia exacta) como opción?
- ¿Qué skins se dibujan primero?

## 11. ORB FX

Segundo módulo del plugin (nombre "FX", slug `FX`, 20 HP; Rack lo muestra como "ORB FX"): la distorsión (`dist.rs`), el
delay (`delay.rs`) y el compresor (`comp.rs`) de `orb-engine`, en serie, con el mismo método que
la voz:

- `src/Effects.cpp` / `Effects.hpp`: los tres efectos portados línea por línea (mismo orden de
  operaciones, mismos redondeos a f32, los `as i64` de Rust con saturación), compilados con
  `-fno-unsafe-math-optimizations -ffp-contract=off` (regla en el `Makefile`).
- `src/EffectsTables.cpp`: la curva de nivel `T`, la fila `PAN[127]` y el waveshaper
  `dist_shaper` como patrones de bits, generados desde Rust (`cargo test write_cpp_fx_tables --
  --ignored` en `orb-bass-core`).
- `src/orb_fx.h` / `orb_fx.cpp`: la API en C de la cadena; `orb-bass-core/src/fx.rs`, la misma API
  sobre los objetos de `orb-engine` (`Distortion`, `Delay`, `Compressor`), que es la referencia.
- `test/fx_test.cpp`: 1500 secuencias aleatorias (parámetros con todos los bytes, encendido y
  apagado, send, tempos, incluidos los que desbordan o dividen por cero, posición del compresor,
  resets y audio aleatorio: silencio, ruido, senos, impulsos, señales enormes y diminutas), unos
  260 millones de muestras, comparando bit a bit las dos salidas y todos los bytes de parámetros
  y medidores. Detecta una diferencia de un ulp.

### 11.1 La cadena

Es un canal del mezclador de ReBirth, en el orden del bloque del mezclador (`frame/mod.rs`,
`sub_10013444`):

1. Cada 16 bloques, el slot 16 de los inserts (la comprobación de sus medidores); el índice del
   medidor avanza 23 (mod 64) por bloque.
2. La entrada pasa por la distorsión (insert del canal) y, si el compresor está en el canal, por
   el compresor (mono).
3. La señal seca va a L y R sin cambios (el canal a nivel 127 y centrado, sin el suavizado de
   ganancias del mezclador).
4. `send += bus * sendGain`, con la fórmula del sonido 2.0: `f32(T[127] * T[send] + 1e-6)`.
5. El delay lee el bus de envío, suma su línea a L y R y rellena el envío con 1e-6.
6. Si el compresor está en el master (por defecto), procesa L y R enlazados.

Diferencias con ReBirth, a propósito:

- La línea del delay es global del proceso en ReBirth (`process.rs`); aquí cada módulo tiene la
  suya (512 KB), que empieza a cero como la BSS de la DLL. Apagar el delay la rellena con 1e-6
  una vez, como el original; "Initialize" del módulo hace el reset de ReBirth (slot 5).
- El tempo de la canción sale de la entrada CLOCK: el período medio de los últimos 8 pulsos (se
  reinicia si salta más de un 5 % o si pasan más de 3 s), con una histéresis de 0.05 BPM para que
  un reloj con jitter no mueva la posición de lectura. Sin cable en CLOCK, la perilla TEMPO
  (120 BPM por defecto). Pulsos por paso en el menú, como en ORB Bass, más "uno por pulso
  de negra".

### 11.2 El módulo

- Entrada mono a 5 V por unidad, como la salida de ORB Bass. Se convierte a 44.1 kHz con el
  `SampleRateConverter` de Rack en trozos de 16 muestras, se procesa por bloques de 64 y se
  vuelve a convertir en estéreo. La salida espera a tener un bloque y un trozo antes de sonar, así
  que no se vacía; latencia medida: 2.9 ms a 44.1 kHz, 4.4 ms a 48 y 96 kHz.
- Salidas L/R × 5 V con el limitador suave de ORB Bass (`Limiter.hpp`, en el menú): el compresor
  sube mucho una señal floja (con el umbral bajo su ganancia pasa de 10) y un feedback alto se
  acumula. Con R
  sin cable, L lleva la mezcla mono.
- Controles por efecto, con botón ON iluminado y CV (±10 V = ±127; STEPS ±32): DIST AMOUNT y
  SHAPE; DELAY STEPS (1..32), 1/16 o 1/8 de tresillo, FEEDBACK, PAN, SEND; COMP AMOUNT y
  THRESHOLD. Valores por defecto de ReBirth (los tres encendidos), salvo SEND a 64 para que el
  delay se oiga al conectar.
- Medidores de LEDs en la capa de luz, con los bytes de medidor del propio motor: entrada de la
  distorsión, envío del delay, ganancia y entrada del compresor. Un visor con los pasos y el
  tempo. Menú: pulsos por paso, posición del compresor, limitador.
- Comprobado aparte con un programa enlazado a `libRack` (no está en el repositorio, necesita
  la DLL de Rack): a 44.1, 48 y 96 kHz, una senoide pasa sin cortes con todo apagado, el eco de un
  impulso llega a los 3/16 exactos a 120 BPM y con un reloj de 150 BPM, y la salida queda dentro
  de ±10 V.

## 12. Paneles (2.2.0)

Cada módulo elige su panel con clic derecho (menú "Panel"), guardado en el patch (`theme`):

- **Light metal, 303 knobs**: gris metálico claro (degradado y un cepillado de líneas finas),
  placas claras con bisel, letras oscuras y el naranja más oscuro. El editor de pasos y los
  visores siguen oscuros, como pantallas, para que los LEDs brillen.
- **Dark, 808 knobs**: el panel oscuro de antes con las perillas rojas del 808.
- **Dark, 909 knobs**: el panel oscuro con las perillas del 909 (tapa oscura, puntero naranja).

Un módulo nuevo empieza en claro, o en oscuro con 808 si Rack tiene "Prefer dark panels"; un
patch guardado antes de los temas abre en oscuro con 808, lo más parecido a como se veía.

Las perillas son el arte de OpenRB-338 (`crates/orb-ui-art/src/parts.rs`, `knob_body`): es
arte propio del proyecto, dibujado en código y GPL-3.0 (`assets/ui/README.md`, "License and
origin"), así que se puede usar citándolo; no es arte de ReBirth (sección 5).
`tools/make_art.py` lo traduce para el renderizador de SVG de Rack (nanosvg), que no dibuja
filtros, recortes ni trazos discontinuos: los reflejos difuminados de la 303 son cuñas
apiladas cortadas al radio de la tapa, el moleteado son trazos radiales, y la 808 lleva marcas
claras para leer la posición sobre el panel oscuro (la 909 también, más claras que en el
original). Cada perilla es un cuerpo fijo (marcas, sombra, tapa) y un puntero que gira ±135°,
centrados en un cuadrado del mismo tamaño en los tres estilos (15 mm las grandes, 11 mm las
pequeñas), así que se cambian en su sitio. El mismo script hace los paneles claros a partir de
los oscuros cambiando sus colores. `src/Theme.hpp` tiene el tema, las perillas y los colores
de las letras; las capturas de los tres temas salen de `make EXTRA_FLAGS=-DORB_SCREENSHOT_THEME=n`
con `Rack -t`.

## 13. Teclado de patterns (2.3.0)

Los botones de pattern salen del editor de pasos a un teclado vertical, estilo calculadora como
el de OpenRB-338, entre la voz y el secuenciador: teclas 1-8 en dos columnas, SHUF y CLR
debajo, y una entrada PATTERN CV. El panel pasa de 50 a 54 HP (todo lo de la derecha se corre
20,32 mm); en un patch viejo el módulo crece hacia la derecha y Rack empuja a los vecinos.

- Las teclas (blancas, la elegida en rojo con su brillo en la capa de luz) se dibujan en NanoVG
  sobre dos pozos oscuros del SVG, iguales en los tres temas.
- Pattern elegido = (tecla + offset del CV) mod 8. El offset son voltios enteros con histéresis
  (cambia cuando el voltaje se aleja más de 0,6 V del último entero). Al pulsar una tecla se
  guarda la tecla que, con el CV de ese momento, da justo ese pattern: la tecla siempre gana y
  el CV mueve desde ahí. Sin cable el offset es 0.
- La selección la hace `process()` (`updatePattern`), no la interfaz: la tecla solo deja
  `patternKey`. El patch guarda `pattern` = la tecla, como antes guardaba el pattern elegido.
- El editor pierde la fila PAT: LEN arriba (23 mm) y el piano un poco más alto (4,4 mm por fila).

## 14. Nombres para la VCV Library (2.3.0)

Revisión de VCV (issue #1064): el slug y el nombre de un módulo no deben repetir el slug, el
nombre ni la marca del plugin, porque Rack antepone la marca ("ORB ORB Bass"). Los módulos pasan
a slug y nombre `Bass` y `FX`; Rack y la Library los muestran como "ORB Bass" y "ORB FX". Los
slugs cambian antes de entrar en la Library: los patches hechos con las versiones de GitHub
(2.0.0-2.2.0) ya no encuentran esos módulos. También se quitan del manifiesto los campos vacíos
(authorEmail, authorUrl, donateUrl, changelogUrl).

## 15. Bancos y etiquetas (2.4.0)

- 32 patterns en 4 bancos (A-D, 8 cada uno). El teclado tiene las teclas 1-8 en dos filas de
  cuatro y los bancos debajo; pulsar un banco conserva el número del pattern. El PATTERN CV
  cuenta sobre los 32 (8 V = B1) y da la vuelta después de D8. El panel pasa a 58 HP.
- Revisión de VCV (#1064, "labels misaligned"): todas las etiquetas de una fila van a la misma
  altura y con el mismo tamaño (en ORB FX, las de los jacks a la altura de las de las
  perillas). El nombre de cada efecto queda sobre su botón y las salidas se llaman OUT L /
  OUT R. Ninguna etiqueta toca el borde de su placa, y NOTE OUT queda dentro de la suya.

## 16. Maderas (2.5.0)

Las franjas naranjas de arriba y abajo pueden ser madera, como los laterales de OpenRB-338
(`assets/ui/wood_left*.svg`), puestas en horizontal: menú "Trim" con Orange y las maderas
original, oak, walnut, cherry y ebony. Un módulo nuevo empieza con la madera original; un patch
guardado antes conserva el naranja (`trim` en el patch). `tools/make_art.py` escribe
`res/wood/<estilo>.svg` (300 x 3 mm): el degradado de cada madera y la veta, que en OpenRB es un
filtro de turbulencia, como trazos finos ondulados que nanosvg sí dibuja. `orbtheme::WoodTrim`
la dibuja sobre las franjas del panel, recortada al ancho del módulo, en un framebuffer.

Menú "Background": Plain o Grain, el grano de los paneles del rack de OpenRB-338
(`assets/ui/rack_grain.svg`). Allí son filtros de turbulencia; aquí una textura de ruido que se
repite, hecha en código una vez (ruido de valor sobre una red que da la vuelta, con las
opacidades y curvas de los filtros: granos finos oscuros y claros, manchas grandes tenues), más
suave sobre el metal claro. Se dibuja debajo del panel, que en ese modo usa una variante sin
color de fondo (`res/<Módulo>-grain.svg`, `-light-grain.svg`, de `tools/make_art.py`): el grano
reemplaza solo el fondo, no las placas.

## 17. ORB PCF (2.6.0)

Tercer módulo (nombre "PCF", slug `PCF`, 16 HP): el PCF de ReBirth 2.0 (`pcf.rs`), un filtro
LP/BP de 2 polos cuyo corte sigue una envolvente que disparan 55 patrones de pasos.

- Referencia Rust: `orb-bass-core/src/pcf.rs` (API C `src/orb_pcf.h`); el WAVE se limita a
  0..54 (pasado los 55 patrones el original lee bytes de después y 17 dividen por cero) y los
  demás controles a 0..127. Port C++: `src/Pcf.cpp` (mismas banderas estrictas que
  `Effects.cpp`), tablas `src/PcfTables.cpp` (`cargo test write_cpp_pcf_tables -- --ignored`).
  `test/pcf_test.cpp`: 1500 guiones, ~24 M muestras, bit a bit; una mutación de 1 ulp se detecta.
- La posición de la canción (ticks, 48 por semicorchea) sale del CLOCK: cada pulso avanza
  48/pulsos-por-paso ticks y entre pulsos se interpola con el período medido, sin llegar al
  siguiente pulso; RESET vuelve al primer paso con el próximo pulso. Sin CLOCK, la perilla
  TEMPO hace correr los ticks. Bloques de 64 a 44,1 kHz con el remuestreo de ORB FX.
- Panel: visor con el número de wave, largo y resolución, los pasos (huecos: ataque lento) con
  el que suena encendido y la envolvente; PCF (on), WAVE + CV, LP/BP; FREQ, RESO, AMOUNT, DECAY
  con CV; IN, CLOCK, RESET, TEMPO, OUT. Temas, maderas y grano como los otros.
- Prueba del módulo (fuera del repo, enlazada a libRack): a 44,1/48/96 kHz el paso sigue los
  pulsos del reloj, RESET vuelve al paso 1, apagado deja pasar la entrada al mismo nivel, salida
  finita y dentro de ±10 V.

## 18. Madera en las placas y grano azul (2.6.0)

- Con una madera en "Trim", las placas cálidas (relleno `#3a2a1e`: NOTE OUT, OUT, CV, RANDOM,
  la fila de entradas y salidas de FX y PCF) también son de madera. `orbtheme::warmPlates` las
  lee del SVG oscuro del módulo; `WoodTrim` dibuja en cada una `res/wood/<estilo>-plate.svg`
  (120 x 30 mm, vetas más gruesas y bandas, de `tools/make_art.py`) recortada a la placa con las
  esquinas redondeadas (NVG_ATOP sobre un rectángulo redondeado) y un borde oscuro fino. Las
  etiquetas sobre la madera usan los colores del tema oscuro (`orbtheme::labelColor`), también
  en el panel claro. Con "Orange" las placas quedan como antes.
- "Background" suma "Grain, OpenRB blue": el mismo grano sobre el azul gris de los paneles del
  rack de OpenRB-338 (`#5f7079`), con el contraste completo.

## 19. ORB Vinyl y ORB BCSH (2.7.0)

Dos módulos nuevos con unidades del Master Rack de OpenRB-F38 (`master_rack.rs`): el simulador
de vinilo (nombre "Vinyl", slug `Vinyl`, 20 HP) y el bitcrusher F38-BCSH ("BCSH", `BCSH`, 16 HP).
Los nombres no repiten la marca: Rack muestra "ORB Vinyl" y "ORB BCSH".

- Referencia Rust: `orb-bass-core/src/master.rs` (API C `src/orb_master.h`). Cada objeto es un
  `MasterRack` entero, encendido, con todas las unidades apagadas salvo la suya (trim de 0 dB,
  sin sub-clean, EQ, estéreo, saturación, compresor ni limitador): la salida es lo que hace el
  rack con esa unidad. Port C++: `src/Master.cpp` (banderas estrictas, como `Effects.cpp`).
  `test/master_test.cpp`: 400 guiones por unidad, ~35 M cuadros, bit a bit; detecta una
  mutación de 1 ulp en el vinilo. El rack usa `sin`, `exp`, `pow` y `tanh` de la biblioteca de C:
  la igualdad bit a bit vale con la misma biblioteca (la prueba enlaza las dos juntas).
- Módulos: estéreo (IN R normalizado a IN L, OUT L con la mezcla mono si OUT R no está
  conectado), bloques de 64 a 44,1 kHz con el remuestreo de ORB FX, ahora compartido en
  `src/StereoBlocks.hpp`. Vinyl: CRACKLE, DENSITY, HISS, RUMBLE, WEAR, CART, WOW, FLUTTER, MIX con
  CV, ON, 33/45, RUN (con cable, el disco gira solo con RUN alto) y el disco girando en el visor.
  BCSH: ON, MODE (+CV), RATE, BITS, MIX, LEVEL con CV; el visor muestra el modo, bits, frecuencia,
  un seno escalonado y el pico.
- Prueba de los módulos (fuera del repo, enlazada a libRack): a 44,1/48/96 kHz, apagados dejan
  pasar la entrada al mismo nivel; el vinilo hace ruido en silencio y se calla con RUN bajo; el
  BCSH a 1 bit da una cuadrada; salidas finitas y dentro de ±10 V.
