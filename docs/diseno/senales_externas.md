# Contrato de las señales externas (`mount_signal`)

**Estado:** aprobado (PR #69 del oficial; con las decisiones de Juan del 14/12/2026 aplicadas) · **Autor del diseño:** Juan, con Guille (equipo de imagen y apuntado) · **Revisores:** Adrián, Jose
**Issue:** «Contrato de las señales externas (señal de montura y `laser_firing`)» (issue 5 de `docs/plan-issues.md`; #18 en GitHub), milestone *Fase 1 – Contratos*.
**Requisitos que cubre:** `docs/contexto_proyecto.md` §5 (señal «montura aplicando offsets / en tránsito») y §8.6 (`mount_signal`, ampliada a señales externas, incluida la futura `laser_firing`).
**Depende de:** la issue 4 (`docs/diseno/estados.md`, aprobado, PR #13 del oficial). Usa también `docs/diseno/fuente_fotogramas.md` (`FrameTime`, §2.3), `docs/diseno/contrato_salida.md` (campos `mount_signal`, `mount_link_lost` y `laser_firing`, aprobado, PR #32 del oficial) y `docs/diseno/arquitectura.md` (módulo `mount_signal`, D7, D12; aprobado, PR #34 del oficial).

## Cómo leer este documento

Cada decisión lleva una etiqueta, según `docs/diseno/README.md` («Etiquetas de decisión»):

- **[Decidido]**: lo ha decidido Juan de forma explícita.
- **[Propuesta]**: no lo ha decidido Juan. Es una propuesta con su justificación, pendiente de revisión.
- **SUPUESTO**: depende de algo no confirmado por el ROA o no comprobado. Se resuelve con la pregunta o la prueba indicada.
- **Requisito (ROA, fecha)**: lo ha pedido o respondido el ROA en esa fecha; se respeta y no se discute aquí.

Una etiqueta dentro de un párrafo o de una fila prevalece sobre la del párrafo o la fila que la contiene.

**Regla de este borrador.** Lo que ya está decidido o es requisito en otros documentos se **copia** con su etiqueta y su referencia (§2) y no se reformula aquí. Lo que Juan decidió el 14/12/2026 lleva **[Decidido]** (§3, §4 y la tabla de §10); lo demás (§3 a §8) sigue como **[Propuesta]**, con sus alternativas, para que se decida. No hay datos del ROA inventados: lo que el ROA no ha dicho va como SUPUESTO o como pregunta (§9).

Todo el pseudocódigo es C++20 sin implementación y no se ha compilado. Los nombres son provisionales.

---

## 1. Alcance y qué no cubre

**Qué cubre.** Las **entradas externas** que el núcleo consulta en cada fotograma y que no vienen de la imagen:

- la señal de montura («montura aplicando offsets / en tránsito»), hoy inexistente (contexto §5: «el ROA la añadirá»);
- la futura señal `laser_firing` («el láser está disparando»), solo informativa (`estados.md` §6.4).

Para cada una, este documento define qué significa, cómo se asocia a un fotograma, cómo se detecta un corte del enlace, qué interfaz C++ ofrece `mount_signal`, cómo se simula mientras no exista y cómo se prueba.

**Qué no cubre.**

- **Qué hace la máquina de estados con la señal.** Es de `estados.md` (issue 4, aprobado): prioridad (§6.1), holdoff (§4.3) y filas 4, 8, 19, 20 y 21 de §8. Aquí solo se define la **entrada**.
- **El formato del resultado y del JSON.** Los campos `mount_signal`, `mount_link_lost` y `laser_firing` ya están en `contrato_salida.md` (issue 2).
- **El transporte real** (socket, ZMQ, fichero…): depende de lo que ofrezca el ROA y de la decisión sobre dependencias (§3.5, §9). Aquí se fija el mensaje y la interfaz, no la tubería.
- **La señal real del ROA.** Hoy no existe; la definición la propone el equipo (requisito (ROA, 05/12/2026), contexto §5).

---

## 2. Lo ya decidido (resumen con referencias)

Todo lo de esta sección se copia de otros documentos con su etiqueta. **No se modifica aquí.** Si algo cambiara, se cambia en su documento de origen.

### 2.1 Qué hace la señal en la máquina de estados (`estados.md`)

| Regla | Etiqueta y referencia |
|---|---|
| La señal de montura activa fuerza `Unstable` con causa `MountSignal`, **por encima de cualquier criterio de imagen**. Mientras está activa, en `Tracking` pasa a `Unstable` en ese mismo fotograma (que no se usa); en `Unstable` mantiene la causa, `stable_count = 0`, reinicia el holdoff y detiene el reloj de §4.3; en `Searching` y `Lost` congela los contadores y no hay transición; no se cuentan fallos ni confirmaciones. | **[Decidido, D9]**, `estados.md` §6.1 y filas 4 y 8 de §8 |
| La detección se sigue calculando con la señal activa si el presupuesto de ~100 ms lo permite, **sin cambiar el estado ni el vector** y sin alimentar los contadores. | **[Decidido]**, `estados.md` §6.1 |
| Señal **no configurada**: se trata como **inactiva**. | **[Decidido]**, `estados.md` §6.2, fila 20 de §8, D9 |
| Señal configurada y activa: activa, con causa `MountSignal`. | **[Decidido]**, `estados.md` §6.2 |
| Corte del enlace **hasta `mount_link_timeout`**: se **conserva el último valor recibido** y se sigue procesando. El corte **no** es inestabilidad: desaparece la causa `MountLinkLost`. | Requisito (ROA, 05/12/2026), `estados.md` §6.2, fila 21 de §8, D9 |
| Corte **más largo que `mount_link_timeout`** (por defecto 1 s): se trata como **inactiva** y el resultado lo marca (`mount_link_lost = true`, nombre provisional). | **[Propuesta]** (el valor por defecto del temporizador y la marca), `estados.md` §6.2 y D9 |
| Si el último valor era `Active` y el corte supera `mount_link_timeout`, se trata como una **desactivación** de la señal (fila 21 de §8). Se valida con el ROA cuando exista la señal. | **[Propuesta]**, `estados.md` §6.2 |
| Al desactivarse la señal: en `Unstable`, la máquina espera `post_signal_holdoff_frames` fotogramas entregados (`Ok`) con causa `Settling` y después cuenta `settle_frames` estables; en `Searching` y `Lost`, los contadores se reinician a 0 (fila 19 de §8). | **[Decidido]**, `estados.md` §4.3, §6.1 y fila 19 de §8 (la redacción general de §6.3 es una errata, ver §9) |
| El temporizador lo mide `mount_signal` (con reloj inyectable en las pruebas); la máquina solo recibe el valor y el indicador `mount_link_lost`. | `estados.md` §6.2 y §2.1; arquitectura D12 **[Propuesta]** |
| `mount_link_timeout` = 1 s por defecto, en los tres modos. Lo aplica `mount_signal`, no la máquina. | **[Propuesta]**, `estados.md` §4.5 |
| La señal de montura **no es un estado** del seguimiento: es un campo de contexto ortogonal. | **[Decidido]**, `estados.md` §3.1 |
| `laser_firing`: entrada futura y opcional, análoga a la señal de montura, con su propio tipo de estado. Es una sugerencia del ROA (05/12: «se podría hacer lo mismo que con la montura»). **[Propuesta]** el nombre, el valor por defecto `NotConfigured` y que sea **solo informativa**: se publica junto al resultado y **no cambia el estado del objetivo** ni tiene prioridad sobre nada. | Sugerencia del ROA (05/12); el resto **[Propuesta]**, `estados.md` §6.4 y fila de `laser_firing` de la tabla de decisiones (§14) |
| El haz láser no tiene un tiempo normal sin verse: se publica si se ve o no, sin límite de tiempo ni pérdida por no verlo. | Requisito (ROA, 05/12/2026), `estados.md` §7.5 |

### 2.2 Tipos y campos

| Elemento | Etiqueta y referencia |
|---|---|
| `enum class MountSignalStatus { NotConfigured, Inactive, Active };` en el espacio `tracking`, declarado en el target `result`. El corte del enlace va aparte (`mount_link_lost`). | `estados.md` §11; **[Decidido, D7]** de `arquitectura.md` (los tipos viven en `result` conservando el espacio `tracking`) |
| `tracking::LaserFiringStatus`, junto a `MountSignalStatus`; tipo aprobado en `contrato_salida.md`; valores **[Propuesta]** hasta esta issue (`arquitectura.md` D7). | **[Propuesta]**, `arquitectura.md` D7 y §2 (fila 6) |
| Entrada de la máquina: `mount` (`MountSignalStatus`, por defecto `NotConfigured`) y `mount_link_lost` (`bool`). Salida: `mount_link_lost`. | `estados.md` §2.1 y §11 |
| Campos de salida `mount_signal`, `mount_link_lost` y `laser_firing` (por defecto `NotConfigured`). | `contrato_salida.md` §2 (aprobado, PR #32 del oficial) |

### 2.3 Módulo y errores

| Regla | Etiqueta y referencia |
|---|---|
| `mount_signal` depende solo de `result`. | **[Decidido, D7]**, `arquitectura.md` §2 |
| `mount_signal` es el módulo de señales externas; hoy contiene solo la señal de montura y `laser_firing` se añadirá con una interfaz análoga, sin cambiar el nombre del módulo ni sus dependencias. | **[Propuesta, issue 5]**, `arquitectura.md` §2 y contexto §8.6 |
| Nada lanza hacia fuera: el fallo es un estado en el resultado. `MountSignal::read()` devuelve siempre un `MountSignalStatus` y un indicador `mount_link_lost`: el fallo del enlace es un estado, no una excepción. | Requisito (contexto §5: pérdida de blanco sin excepciones ni cierres); **[Propuesta, D12]** de `arquitectura.md` §7 |
| La interfaz es una clase abstracta con una implementación simulada o manual hoy; el formato real de la señal sigue abierto. | `arquitectura.md` §7 (D12); contexto §8.6 |
| Qt solo en la interfaz (`apps/gui`); nuestros targets en C++20. | Contexto §5 y §7; `fuente_fotogramas.md` D6 |
| La definición de la señal la propone el equipo; los cortes del enlace serán de microsegundos y el algoritmo debe seguir. | Requisito (ROA, 05/12/2026), contexto §5 y §12 |

---

## 3. Definición de la señal de montura

Cada punto lleva su etiqueta: las decisiones de Juan del 14/12/2026 son **[Decidido]**; lo que sigue abierto, **[Propuesta]** o SUPUESTO. Cada punto da sus alternativas y la justificación.

### 3.1 Nivel frente a evento **[Decidido]**

- **Nivel con latido [Decidido, 14/12/2026].** El emisor envía el **estado actual** de la señal (`active = true/false`) y lo **repite periódicamente** (§3.3), aunque no cambie.
- **Alternativa: eventos** de inicio y de fin (`start`, `end`), enviados solo cuando algo cambia.

Justificación:

- Con **nivel**, un mensaje perdido se corrige con el siguiente. Con eventos, perder un `end` deja la señal activa para siempre (o perder un `start` hace que se use un fotograma en plena maniobra) y no hay forma de saberlo.
- El **corte del enlace** (`estados.md` §6.2) solo se puede detectar si llegan mensajes con regularidad: con eventos, el silencio es indistinguible de «no ha cambiado nada». El latido del nivel hace de detector del corte.
- Con eventos habría que añadir un latido aparte, y entonces es un nivel con más complejidad.
- Coste del nivel: más mensajes (pequeños). Ver §3.3.

### 3.2 Qué significa «activa» y cuándo se desactiva **[Decidido]**

**Activa** = la montura está **aplicando offsets o en tránsito** (contexto §5: «montura aplicando offsets / en tránsito»).

Cuándo pasa a inactiva, dos opciones:

| Opción | Se desactiva… | Consecuencia con `estados.md` |
|---|---|---|
| **(a)** | **al terminar de mover** (la montura deja de aplicar offsets o de estar en tránsito) | La máquina ya espera el asentamiento por su cuenta: `post_signal_holdoff_frames` (3) fotogramas con causa `Settling` y `settle_frames` (3) estables (`estados.md` §4.3, §4.5 y fila 19 de §8). |
| **(b)** | **al terminar de asentarse** (cuando la montura considera que ya está estable) | La espera de asentamiento la define el emisor, y la máquina volvería a esperar encima (holdoff + estables), con lo que se espera dos veces. |

**Decidido (14/12/2026): opción (a), se desactiva al terminar de mover.** El asentamiento lo cubren el holdoff y `settle_frames` de `estados.md` (fila 19 de §8 y §4.3), que existen precisamente para el tiempo de asentamiento tras la señal:

- el criterio de «asentado» queda en un solo sitio (`estados.md`: parámetros de §4.5, validables con datos reales en `docs/experimentos/`) y no depende de una definición que tendría que dar el ROA;
- el emisor solo necesita saber si la montura se mueve, que es lo que ya sabe;
- si el ROA tuviera que usar (b), no hace falta cambiar nada en la máquina: se puede poner `post_signal_holdoff_frames` a un valor menor (parámetro configurable) y se mantiene el criterio de estables de la imagen.

`estados.md` §6.3 deja esta elección a la issue 5: «si se desactiva al terminar de asentarse o antes, son de la issue 5».

### 3.3 Latido y detección del corte

- **Periodo del mensaje (latido):** `signal_heartbeat_s`. **SUPUESTO:** 0,1 s (10 mensajes por segundo). **Petición al ROA (§8): el periodo lo fija quien envía**; el 0,1 s es solo nuestra suposición para dimensionar el resto.
  - Justificación: el periodo entre fotogramas medido es de 0,24–0,285 s (contexto §3; `estados.md` §4.5). Con 0,1 s, cada fotograma tiene al menos un mensaje reciente y un corte de microsegundos (requisito (ROA, 05/12)) casi nunca se nota.
- **Relación con `mount_link_timeout`:** `mount_link_timeout` es 1 s por defecto (**[Propuesta]** de `estados.md` §4.5). Con el latido de 0,1 s son **10 periodos**: se toleran hasta 9 mensajes perdidos seguidos antes de dar el enlace por perdido. **[Decidido, 14/12/2026]** `signal_heartbeat_s ≤ mount_link_timeout / 5`, para que un solo mensaje perdido no dispare el corte. El periodo concreto sigue como SUPUESTO.
- **Cómo se mide el corte [Decidido, 14/12/2026]:** como el tiempo transcurrido, en un **reloj monótono** (`steady_clock`, inyectable), desde la **llegada** del último mensaje válido. No se usa la hora UTC del mensaje, porque depende de que los relojes de las dos máquinas estén sincronizados (§3.4). Si ese tiempo supera `mount_link_timeout`: la señal se trata como `Inactive` y `mount_link_lost = true` (`estados.md` §6.2). Cuando llega un mensaje válido, `mount_link_lost` vuelve a `false`.
- **Señal manual** (§6a): no hay enlace, así que no hay corte (`mount_link_lost` siempre `false`). La simulada por mensajes (§6c) **sí** tiene enlace y corte, con las mismas reglas que la real.
- **Señal no configurada:** no hay enlace que cortar: `mount_link_lost = false` y estado `NotConfigured`.

### 3.4 Marca de tiempo y asociación a fotogramas

**Cada mensaje lleva su hora UTC** (la del instante al que se refiere el estado, según el emisor). El núcleo necesita decidir **qué valor de la señal aplica a cada fotograma**.

**El problema.** La hora del fotograma tiene incertidumbre (`FrameTime.uncertainty`, semiancho: `fuente_fotogramas.md` §2.3). Con el material actual es de 0,45 s (CSV) o más (0,5 s con carpeta de sesión, 3 s con el nombre), y solo en directo, con hora de la cámara (`TimeQuality::Measured`), será pequeña. Y la señal puede cambiar en decenas de ms.

**Reglas [Decidido, 14/12/2026]** (la regla conservadora de la ventana; los valores numéricos de las reglas 5 y 7 siguen como SUPUESTO) (`utc` y `u` = `FrameTime.utc` y `FrameTime.uncertainty`):

1. **Estado en un instante *t*:** el del **último mensaje con hora ≤ *t***. Si no hay ninguno, `Inactive` (con la señal configurada) o `NotConfigured`.
2. **Valor que aplica a un fotograma con hora** (`quality` `Measured` o `Estimated`): `Active` si el estado en **algún instante** de `[utc − u, utc + u]` fue `Active`; si no, `Inactive`. Es el criterio **conservador**: ante la duda, no se usa el fotograma.
3. **Fotograma sin hora** (`quality = Unknown`) **o señal manual:** el último valor recibido **en el momento de la lectura**.
4. **Si el último mensaje es anterior a `utc + u`:** para el tramo sin mensajes se conserva el último valor (coherente con `estados.md` §6.2: «se conserva el último valor recibido»), siempre que no haya corte del enlace (§3.3).
5. **Historial:** `mount_signal` guarda los cambios de estado de los últimos `signal_history_s` segundos (valor **SUPUESTO**: 5 s, ≥ `u` + el retraso máximo habitual; con hora por CSV, u = 0,45 s). Más antiguos se descartan.
6. **Mensajes fuera de orden, repetidos o con hora anterior al último ya aplicado:** se descartan (el contador de secuencia, §3.6, los detecta). Se cuentan en las estadísticas.
7. **Retraso máximo tolerado:** `max_signal_delay_s`. Valor **SUPUESTO**: 0,25 s (≈ un periodo entre fotogramas). Un mensaje que llega con más de ese retraso respecto a su hora UTC **se aplica igual** (su estado vale en su hora) y se cuenta como **tardío** en las estadísticas y con un aviso. No se espera a mensajes que aún no han llegado: el procesado no se retrasa. Un mensaje tardío no recalcula los fotogramas ya procesados; lo que la señal no alcance lo cubren el análisis de imagen y el holdoff (contexto §5: «complementario»).

**Justificación.**

- Equivocarse con `Active` cuesta un fotograma descartado. Equivocarse con `Inactive` usa un fotograma en plena maniobra para el vector, que es lo que se quiere evitar (contexto §6: «sin usarlo para el vector»). Por eso el criterio es conservador.
- El análisis de imagen (salto, emborronamiento, cambio global) y el holdoff cubren lo que la señal no alcance: el propio contexto lo llama «complementario» (contexto §5).
- La **incertidumbre de `FrameTime`** manda: con `u` grande (nombre de fichero: 3 s) la ventana abarca varios segundos y el criterio marcaría casi todo como `Active` si hay maniobras cerca. Es el comportamiento correcto (no se puede saber), pero hace que las pruebas con señal por hora solo tengan sentido con series de buena calidad de hora (CSV, o datos sintéticos con `Measured`). Con series sin hora, el fichero de eventos puede ir por `index` (§6).
- Los mensajes llevan hora para poder asociarlos aunque el procesado y la lectura vayan a distinto ritmo (`Fast`/`Realtime`, `fuente_fotogramas.md` §6).

**Alternativas descartadas:**

- *Último mensaje con hora ≤ `utc`* (sin ventana): más sencillo, pero ignora la incertidumbre y puede usar un fotograma en plena maniobra.
- *Esperar a que llegue un mensaje posterior a `utc + u`* antes de procesar: da el valor exacto, pero retrasa el procesado hasta `u` (0,45 s con el CSV, solo con tiempo real) y rompe el presupuesto de ~100 ms.
- *Usar solo el instante de llegada del mensaje:* no sirve en modo `Fast` (se leen fotogramas más deprisa que el tiempo real) ni con ficheros.

**SUPUESTO:** los relojes del emisor (montura/ROA) y de la cámara/fuente están sincronizados al nivel de `u` (hora de red NTP o GPS). Si no, el ROA debe decirlo (§9).

### 3.5 Transporte **[Decidido]**: no fijarlo todavía

**[Decidido, 14/12/2026]** No fijar el transporte hasta hablar con el ROA. La señal hoy no existe (contexto §5). Este documento no lo fija: define el **mensaje** (§3.6) y la **interfaz** (§5), de modo que cualquier transporte se puede añadir sin tocar la máquina ni el resto del núcleo.

Opciones que se hablarán con el ROA:

| Opción | Pros | Contras |
|---|---|---|
| **Líneas de texto JSON por socket TCP** (una línea por mensaje) | Sencillo, legible, fácil de simular con `nc` o un script | Los sockets no están en la biblioteca estándar de C++20: o se usa el API del sistema (distinto en Windows y Linux, y con Winsock) o hace falta una biblioteca nueva (p. ej. Asio). Qt solo en `apps/gui` |
| **UDP** (un datagrama por mensaje) | El nivel se repite: perder un datagrama no importa | Mismo problema de portabilidad; sin garantía de orden |
| **ZMQ** (PUB/SUB) | Reconexión y mensajería hechas | **No está en el entorno** (zeromq/cppzmq no están en la configuración; contexto §5 «solo si da tiempo» y §10); añadirlo exige pedirlo al ROA |
| **Fichero o canalización** (el ROA escribe líneas en un fichero) | Sin dependencias; sirve de pruebas | Latencia y rotación del fichero; poco natural en tiempo real |

**[Decidido, 14/12/2026]** Para la **demo**, **fichero de eventos y botón** (§6). El mensaje de §3.6 es el mismo sea cual sea el transporte. El transporte real queda **fuera de la issue 5**; si requiere una dependencia nueva (Asio, ZMQ), se pregunta antes de añadirla (contexto §7: no se añaden dependencias sin preguntar).

### 3.6 Formato del mensaje **[Decidido]**

Una línea de texto UTF-8 con un objeto JSON y un salto de línea al final. **[Decidido, 14/12/2026]**

Campos mínimos:

| Campo | Tipo | Significado |
|---|---|---|
| `signal` | texto | Nombre de la señal: `"mount"` o `"laser_firing"` |
| `active` | booleano | Valor del nivel: `true` = activa |
| `utc` | texto | Hora UTC a la que se refiere el estado, ISO 8601 con milisegundos y `Z` (como `frame_times.csv`: `2026-10-28T19:18:06.105Z`) |
| `seq` | entero sin signo | Contador de secuencia, +1 por mensaje y por señal |

Ejemplo:

```json
{"signal":"mount","active":true,"utc":"2026-10-28T19:18:06.105Z","seq":1042}
```

Reglas:

- Un mensaje mal formado, con una `signal` desconocida o con campos que faltan se **descarta** y se cuenta; no cambia el estado y **no cuenta como llegada** para el temporizador del corte (§3.3).
- `seq` permite detectar **pérdidas** (saltos), **duplicados** y **reordenamientos**. Si `seq` retrocede y la hora `utc` avanza respecto al último mensaje aplicado, se interpreta como reinicio del emisor y se acepta **[Propuesta]**; si `seq` retrocede y `utc` no avanza, se descarta como fuera de orden (regla 6 de §3.4).
- Los campos desconocidos se ignoran: así se puede ampliar el mensaje sin romper la versión actual.
- Con `laser_firing` el formato es el mismo (§4).

---

## 4. `laser_firing`

Referencias ya decididas (§2.1): sugerencia del ROA (05/12); nombre, valor por defecto `NotConfigured` y carácter informativo, **[Propuesta]** de `estados.md` §6.4. Con dos excepciones, el tipo propio y el corte del enlace (**[Decidido]**, abajo), lo que sigue en esta sección es **[Propuesta]**.

- **Mismo formato** que la señal de montura (§3.6), con `"signal":"laser_firing"`; mismo **nivel con latido** (§3.1, §3.3) y misma **asociación a fotogramas** (§3.4, reglas 1 a 7).
- **Tipo de estado [Decidido, 14/12/2026]:** `laser_firing` usa su propio tipo `tracking::LaserFiringStatus` (aprobado en `contrato_salida.md`), no `MountSignalStatus`. Sus valores son **[Propuesta]**: los **mismos valores provisionales** que `MountSignalStatus`: `NotConfigured`, `Inactive`, `Active` (`arquitectura.md` D7: «valores provisionales hasta la issue 5»). Declarado en `result`.
  - Alternativa descartada: reutilizar `MountSignalStatus` para las dos señales. Se descarta porque son señales distintas con tipos distintos en `contrato_salida.md` y para que un cambio en una no arrastre a la otra.
- **Solo informativa:** no cambia el estado del objetivo, no tiene prioridad sobre nada ni congela contadores (`estados.md` §6.4).
- **Qué se publica:** el campo `laser_firing` de cada resultado (`contrato_salida.md` §2), con el valor que aplica al fotograma (§3.4). Con `NotConfigured` hoy.
- **Corte del enlace [Decidido, 14/12/2026]:** si el enlace de `laser_firing` se corta más de `mount_link_timeout`, se trata como «no disparando» (`Inactive`). **Sin indicador de corte propio y sin cambiar `contrato_salida.md`** (donde solo existe `mount_link_lost`, de la montura).
  - Alternativa descartada: un indicador propio (`laser_firing_link_lost`); exigiría cambiar `contrato_salida.md` (issue 2, aprobada).
- **Qué NO se define aquí:** qué hace la interfaz con `laser_firing` (por ejemplo, mostrar «se espera ver el haz»); eso es de las issues de la GUI y del modo haz. Lo único fijado es que no cambia el estado (`estados.md` §6.4, §7.5).

---

## 5. Interfaz de `mount_signal` **[Propuesta]**

Solo firmas, sin implementación. C++20, `noexcept`, **sin excepciones y sin Qt**. Los nombres de los tipos de estado respetan `estados.md` §11 y `arquitectura.md` §2 (`tracking::MountSignalStatus`, `tracking::LaserFiringStatus`, `MountSignal`, `LaserFiring`).

```cpp
namespace mount_signal {

// Qué señal. Por ahora, estas dos (§1).
enum class SignalId { Mount, LaserFiring };

// Un mensaje ya interpretado (formato de §3.6). Lo produce el transporte (§3.5) o la simulación (§6).
struct SignalMessage {
    SignalId signal;
    bool active;
    std::chrono::system_clock::time_point utc;   // hora a la que se refiere el estado
    std::uint64_t seq;
};

// Reloj inyectable (solo la parte que necesita este módulo): en producción envuelve a steady_clock;
// en los tests es un reloj controlado. Es el mismo criterio que el Clock de fuente_fotogramas.md §6.
class Clock {
public:
    virtual ~Clock() = default;
    virtual std::chrono::steady_clock::time_point now() const noexcept = 0;
    // Hora UTC actual: la necesita la regla 7 de §3.4 (mensaje tardío). Por defecto, system_clock.
    virtual std::chrono::system_clock::time_point utc_now() const noexcept { return std::chrono::system_clock::now(); }
};

struct SignalParams {
    std::chrono::milliseconds link_timeout{1000};       // mount_link_timeout (estados.md §4.5, [Propuesta])
    std::chrono::milliseconds history{5000};            // signal_history_s (§3.4, regla 5)
    std::chrono::milliseconds max_delay{250};           // max_signal_delay_s (§3.4, regla 7)
};

// Lo que se devuelve para un fotograma.
struct MountReading {
    tracking::MountSignalStatus status = tracking::MountSignalStatus::NotConfigured;
    bool link_lost = false;                             // corte del enlace > link_timeout (estados.md §6.2)
};

// Estadísticas para diagnóstico (no entran en el contrato de salida).
struct SignalStats {
    std::uint64_t received = 0, discarded = 0, duplicated = 0, out_of_order = 0, gaps = 0, late = 0;
};

// Señal de montura. Clase abstracta; las implementaciones están en §6.
class MountSignal {
public:
    virtual ~MountSignal() = default;

    // Estado que aplica al fotograma de hora `time` (reglas de §3.4). Nunca lanza.
    // Sin señal configurada: {NotConfigured, false}. Sin hora (quality == Unknown): último valor recibido.
    virtual MountReading read(const frame_source::FrameTime& time, std::uint64_t index) noexcept = 0;

    virtual void reset() noexcept = 0;                  // nueva sesión o cambio de serie
    virtual SignalStats stats() const noexcept = 0;
    virtual std::vector<std::string> warnings() const noexcept = 0;   // los últimos 64 avisos
};

// Señal informativa. Mismas reglas; no devuelve indicador de corte (§4).
class LaserFiring {
public:
    virtual ~LaserFiring() = default;
    virtual tracking::LaserFiringStatus read(const frame_source::FrameTime& time, std::uint64_t index) noexcept = 0;
    virtual void reset() noexcept = 0;
    virtual SignalStats stats() const noexcept = 0;
    virtual std::vector<std::string> warnings() const noexcept = 0;   // los últimos 64 avisos
};

// Resultados de las fábricas que dan acceso a su control (ver MessageSink y ManualControl, abajo).
struct ManualMount  { std::unique_ptr<MountSignal> signal; std::shared_ptr<ManualControl> control; };
struct MessageMount { std::unique_ptr<MountSignal> signal; std::shared_ptr<MessageSink> sink; };
struct ManualLaser  { std::unique_ptr<LaserFiring> signal; std::shared_ptr<ManualControl> control; };
struct MessageLaser { std::unique_ptr<LaserFiring> signal; std::shared_ptr<MessageSink> sink; };

// Fábricas (§6). Todas son noexcept: con un error de configuración devuelven una señal NotConfigured y un aviso.
std::unique_ptr<MountSignal> make_unconfigured_mount() noexcept;
ManualMount                  make_manual_mount() noexcept;
std::unique_ptr<MountSignal> make_scripted_mount(std::filesystem::path events,
                                                 std::shared_ptr<Clock> clock = nullptr) noexcept;
// Mismo guion con el texto de eventos ya en memoria, sin fichero [Decidido, 26/12/2026].
std::unique_ptr<MountSignal> make_scripted_mount_from_text(std::string_view events,
                                                           std::shared_ptr<Clock> clock = nullptr) noexcept;
MessageMount                 make_message_mount(SignalParams, std::shared_ptr<Clock> clock = nullptr) noexcept;

// Fábricas análogas de LaserFiring.
std::unique_ptr<LaserFiring> make_unconfigured_laser() noexcept;
ManualLaser                  make_manual_laser() noexcept;
std::unique_ptr<LaserFiring> make_scripted_laser(std::filesystem::path events,
                                                 std::shared_ptr<Clock> clock = nullptr) noexcept;
MessageLaser                 make_message_laser(SignalParams, std::shared_ptr<Clock> clock = nullptr) noexcept;

// Entrada de mensajes para la implementación «por mensajes» (la usa el transporte real o los tests).
class MessageSink {
public:
    virtual ~MessageSink() = default;
    virtual void push(const SignalMessage&) noexcept = 0;               // seguro desde otro hilo
    virtual void push_malformed() noexcept = 0;                         // línea no interpretable (§3.6)
};

// Control manual (GUI o tests): seguro desde cualquier hilo.
class ManualControl {
public:
    virtual ~ManualControl() = default;
    virtual void set_active(bool active) noexcept = 0;
};

}  // namespace mount_signal
```

Notas:

- **Quién llama.** El hilo de procesado llama a `read()` una vez por fotograma, antes de pasar el `StepInput` a la máquina (`arquitectura.md` §4, paso 2: «`core` pregunta a `mount_signal` por su estado»). `MountReading.status` y `.link_lost` van tal cual a `StepInput.mount` y `StepInput.mount_link_lost` (`estados.md` §11), y de ahí al resultado.
- **Qué devuelve con la señal no configurada [Decidido, 14/12/2026].** `read()` devuelve y publica `NotConfigured`, con `link_lost = false`. La máquina lo trata como inactiva (`estados.md` fila 20 de §8) y el resultado publica `NotConfigured` (`contrato_salida.md` §2). Resolución en §9.
- **Hilos.** `push()` puede llamarse desde un hilo del transporte, distinto del de procesado: la implementación por mensajes protege su estado con un `std::mutex`. Es lo mismo que se propone para el hilo de captura de la fuente (`arquitectura.md` §6.1): el hilo vive **dentro** de la implementación.
- **`Clock::utc_now()` [Decidido, 24/12/2026].** El temporizador del corte usa `now()` (monótono), pero la regla 7 de §3.4 (mensaje «tardío») compara la **llegada** con la hora UTC del mensaje, y eso necesita la hora UTC actual. Por eso `Clock` tiene también `utc_now()`, que por defecto es `system_clock::now()` y que los tests controlan junto con `now()`.
- **`warnings()` [Decidido, 24/12/2026].** `MountSignal` y `LaserFiring` devuelven con `warnings()` los **últimos 64 avisos** (error de configuración de una fábrica, mensaje tardío, línea ignorada del fichero de eventos…). Es donde se publican los avisos que §5 y §6 prometen sin decir dónde.
- **Reloj.** El temporizador del corte usa `Clock` (monótono), inyectable en los tests, como pide `estados.md` §6.2. El `Clock` de `fuente_fotogramas.md` vive con las implementaciones de la fuente (`PacedSource`), que `mount_signal` no puede incluir (solo depende de `result`, **[Decidido, D7]**), por eso aquí hay una interfaz mínima propia. **[Propuesta]** (`now()` y `utc_now()`; **[Decidido]** no depender de `frame_source`): mover `Clock` a un sitio común (por ejemplo `frame_source_api`) para que lo compartan la fuente y `mount_signal` se decide al implementar.
- **Dependencias de cabeceras.** `FrameTime` es de `frame_source` (interfaz); `tracking::StepInput` ya la usa, así que llega a `mount_signal` a través de `result`. No se añade ninguna dependencia nueva a `mount_signal`.
- **Sin excepciones.** Un mensaje mal formado, un fichero de eventos que no se puede leer, una hora ilegible o una cola llena no lanzan: la señal pasa a `NotConfigured`/`Inactive` según el caso, con un aviso, y se sigue procesando (`estados.md` §13, test 10).
- **Horas aceptadas y límites [Decidido, 25/12/2026].** Una hora UTC (la de un mensaje o la de una línea del fichero de eventos) solo es válida si es **posterior a 1970-01-01T00:00:00Z** (límite inferior exclusivo: una hora sin inicializar cuenta como imposible) y **anterior a 2200-01-01T00:00:00Z**; el año se comprueba antes de calcular nada. Una hora fuera de rango se trata como mal formada: el mensaje se descarta y la línea del fichero se ignora, con un aviso. `link_timeout`, `history` y `max_delay` se acotan a **24 h** (con aviso) y los no positivos se sustituyen por el valor por defecto (con aviso). Los avisos de configuración **sobreviven a `reset()`**. Sin reloj (solo si no hubo memoria para el reloj por defecto) la señal por mensajes queda `NotConfigured`, con aviso.
- **Ventana de asociación y fichero de eventos [Decidido, 25/12/2026].** Al pasar la incertidumbre del fotograma a la precisión del reloj del sistema se redondea hacia fuera (borde inferior hacia abajo, superior hacia arriba): la ventana nunca se estrecha. En el fichero de eventos una línea con coma final se ignora con aviso, y varios `link_down` seguidos sin `link_up` no reinician el instante del corte (cuenta desde el primero).
- **Fábricas y control.** `make_manual_*` y `make_message_*` devuelven la señal **y** el acceso a su control (`ManualControl` o `MessageSink`), compartido con `std::shared_ptr` para que la GUI, el transporte o el test lo conserven aunque la señal se entregue a `core`. Todas son `noexcept`: con un error de configuración devuelven una señal `NotConfigured` y un aviso, nunca un puntero nulo.
- **Guion desde texto en memoria [Decidido, 26/12/2026].** `make_scripted_mount_from_text(std::string_view, clock)` crea la misma señal por guion a partir del texto de eventos ya en memoria, sin fichero ni ficheros temporales. Aplica **las mismas reglas** que `make_scripted_mount` con fichero (formato de §6b, líneas ignoradas con aviso, rechazo de mezclas de horas e índices, ordenación, `link_down` y `link_up`), porque comparten el analizador. La usa el simulador (`simulador.md` §6 y §7). No se ha añadido una análoga para `LaserFiring` porque el simulador no la necesita.
- **`index`.** Solo lo usa la implementación por guion (§6) cuando el fichero de eventos va por índice de fotograma; las demás lo ignoran.

---

## 6. Simulación y activación a mano mientras el ROA no tenga la señal **[Propuesta]**

Mientras no exista la señal real (contexto §5), hay tres formas de probarla y de usar la aplicación. Se pueden combinar, y no hace falta elegir una: comparten la interfaz de §5.

| | Qué es | Para qué sirve | Límites |
|---|---|---|---|
| **(a) Botón en la GUI** | Un botón (o casilla) «montura en tránsito» en `apps/gui` que llama a `ManualControl::set_active()`. Implementación `make_manual_mount()`. Siempre usa la regla 3 de §3.4: el último valor en el momento de la lectura | Demostraciones y pruebas a mano con datos en directo o con ficheros | No es reproducible; con ficheros en modo `Fast`, el botón se aplica a «los fotogramas que se estén leyendo ahora» y no a la hora de cada uno |
| **(b) Fichero de eventos** (CLI y tests) | Un fichero de texto con una línea por evento: la hora UTC (o el índice de fotograma, `frame:N`, para series sin hora) y el nuevo valor de la señal. Implementación `make_scripted_mount(ruta)` | Pruebas **reproducibles** con datos reales (`tests/data/`) y en la CLI. Aplica las reglas de §3.4 | Para series con hora de poca calidad, la ventana de §3.4 es ancha; por eso admite el índice |
| **(c) Fuente simulada con reloj inyectado** | Una `MessageMountSignal` (`make_message_mount`) a la que el test le da mensajes (`push`) y el `Clock` controlado | Pruebas de las reglas de tiempo: corte del enlace, latido, retraso, orden y duplicados | Solo para pruebas |

**Formato del fichero de eventos (b).** **[Decidido, 14/12/2026]** que admite `link_down` y `link_up` para simular cortes del enlace (necesario para probar la fila 21 de `estados.md`). El resto del formato es **[Propuesta]**: texto, una línea por evento, ordenado. Los comentarios son solo líneas completas que empiezan por `#`; no hay comentarios al final de línea. Un mismo fichero usa horas UTC **o** índices, no las dos cosas: si se mezclan, el fichero se rechaza (la señal queda `NotConfigured` con un aviso).

Fichero por horas UTC:

```
# señal, hora UTC, valor
mount, 2026-10-28T19:18:30.000Z, active
mount, 2026-10-28T19:18:34.500Z, inactive
# corte del enlace desde la hora indicada
mount, 2026-10-28T19:19:00.000Z, link_down
mount, 2026-10-28T19:19:02.500Z, link_up
```

Fichero por índices de fotograma (series sin hora):

```
# señal, índice de fotograma, valor
mount, frame:180, active
mount, frame:205, inactive
```

- `link_down` y `link_up` simulan un corte del enlace. Con `link_down`, la implementación por guion aplica las mismas reglas que en directo (`estados.md` §6.2): conserva el último valor hasta `mount_link_timeout` y después da `Inactive` y `link_lost = true`. Aquí el tiempo del corte se mide **sobre la hora del fotograma**, no sobre un reloj de pared (no hay llegada real de mensajes).
- Un fichero ilegible, que mezcle horas e índices o con líneas malformadas no lanza: la señal se queda en `NotConfigured` (o ignora la línea mala) con un aviso.

**Qué se recomienda hacer primero.** (b) y (c) primero, porque son las que permiten probar la máquina de forma reproducible (`estados.md` §13, test 4); (a) cuando exista la GUI. Ninguna requiere una dependencia nueva.

---

## 7. Pruebas

Enlaza con `estados.md` §13, test 4 («Señal de montura (D9)»). Datos sintéticos de resultado conocido, con reloj inyectado y sin red. **[Propuesta]**

| Regla | Prueba |
|---|---|
| Sin configurar → `NotConfigured`, `link_lost = false` (`estados.md` §6.2, fila 20) | `make_unconfigured_mount()`: todas las lecturas dan `NotConfigured` |
| Nivel: un mensaje perdido se corrige con el siguiente (§3.1) | Secuencia con `seq` con huecos: el estado converge al del siguiente mensaje y `gaps` cuenta el hueco |
| Latido y corte (§3.3, `estados.md` §6.2) | `Clock` controlado: sin mensajes durante `link_timeout − ε` → se conserva el último valor y `link_lost = false`; durante `link_timeout + ε` → `Inactive` y `link_lost = true`; un mensaje válido lo restaura |
| Corte mientras estaba `Active` (`estados.md` §6.2, fila 21) | Tras el corte, la lectura es `Inactive` + `link_lost`; al pasarla a la máquina, equivale a una desactivación (prueba de integración con `TrackingMachine`, filas 19 y 21). **[Decidido, 24/12/2026]**: esa prueba se hace en la issue 18 (`libs/core`), porque la máquina es de `core` y `mount_signal` solo depende de `result`; aquí se comprueba que la lectura rellena `StepInput.mount` y `StepInput.mount_link_lost` |
| Asociación a fotogramas (§3.4, reglas 1 y 2) | Mensajes `Active` entre `t1` y `t2`; fotogramas con `utc` y `u` dentro, fuera y en el borde: `Active` solo si la ventana `[utc − u, utc + u]` toca el intervalo |
| Sin hora (§3.4, regla 3) | `quality = Unknown`: devuelve el último valor |
| Orden, duplicados y mensajes fuera de orden (§3.4, regla 6) | Se descartan y se cuentan; el estado no retrocede |
| Retraso tolerado (§3.4, regla 7) | Un mensaje con llegada `> max_delay` tras su `utc` se aplica y cuenta como `late` |
| Mensajes mal formados, señal desconocida (§3.6) | `push_malformed()` y mensajes con `signal` desconocida: no cambian el estado, no reinician el temporizador del corte y no lanzan |
| Sin excepciones ni cierres (`estados.md` §13, test 10) | Inyección de fallos: fichero de eventos ilegible, mensajes enormes, horas imposibles, `seq` aleatorios. Nada escapa y la máquina sigue |
| Manual (§6a) | `set_active(true/false)` desde otro hilo mientras otro llama a `read()`; sin carreras (con `-fsanitize=thread` si el entorno lo permite) |
| Por guion (§6b) | Eventos por hora y por índice; `link_down`/`link_up`; resultados idénticos en dos ejecuciones |
| Integración (`estados.md` §13, test 4) | `scripted + TrackingMachine`: la señal activa fuerza `Unstable`/`MountSignal` en `Tracking`, congela contadores en `Searching` y `Lost`, y al desactivarse hay holdoff (`Settling`) y luego `S` estables. Esta prueba se hace en la issue 18 (`libs/core`) |
| `laser_firing` (§4) | Mismas pruebas de tiempo; además, que **nunca** cambia el estado del objetivo ni los contadores, y que un corte del enlace de más de `link_timeout` da `Inactive` («no disparando») sin ningún indicador de corte |

Las pruebas viven en `libs/mount_signal/tests` (`arquitectura.md` §9.3, D15) con `check.h` de `dpot`. **[Decidido, 24/12/2026]**

---

## 8. Propuesta para el ROA

Texto corto, listo para pegar en Discord. **[Propuesta]**, pendiente de que Juan lo apruebe y lo envíe.

> **Señal de montura y `laser_firing`: lo que vamos a hacer y lo que os pedimos**
>
> Como nos indicasteis el 05/12, la definición la proponemos nosotros. Esto es lo que hemos decidido:
>
> 1. **Nivel, no evento.** Un mensaje con el estado actual (`active` true/false), repetido aunque no cambie. Así un mensaje perdido se corrige con el siguiente, y nosotros detectamos un corte del enlace si pasa más de 1 s (configurable) sin mensajes. Si hay un corte de microsegundos seguimos con el último valor.
> 2. **«Activa» = la montura está aplicando offsets o en tránsito.** Se pone inactiva **al terminar de mover**; el asentamiento lo esperamos nosotros con las imágenes.
> 3. **Cada mensaje lleva su hora UTC** (milisegundos) y un contador de secuencia. Usamos el valor de la señal en la hora de cada fotograma (con un margen por la incertidumbre de la hora de la imagen).
> 4. **Formato:** una línea JSON por mensaje, por ejemplo `{"signal":"mount","active":true,"utc":"2026-10-28T19:18:06.105Z","seq":1042}`. `laser_firing` igual, con `"signal":"laser_firing"`, y solo informativa (no cambia nada del seguimiento).
> 5. **Transporte:** no lo fijamos hasta hablar con vosotros. Mientras no exista la señal, la simulamos con un botón y con ficheros de eventos.
>
> Lo que os pedimos:
> - **El periodo del latido lo fija quien envía:** ¿qué periodo podéis dar? Nosotros dimensionamos todo con 0,1 s (10 mensajes por segundo), pero es una suposición nuestra.
> - ¿Cómo la enviaríais (socket, ZMQ, fichero…)? Nosotros no tenemos ZMQ en el entorno.
> - ¿Los relojes de la montura y de las cámaras están sincronizados (NTP o GPS)? ¿Con qué error?
> - ¿Qué retraso suele haber entre que cambia la señal y llega el mensaje?
> - ¿Hay `laser_firing` en el sistema, o es solo prevista?

---

## 9. Preguntas abiertas

### Para el ROA (Discord)

Las de §8 (resumen):

1. ¿Qué periodo de latido puede dar el emisor? Lo fija quien envía (§3.3). La suposición de trabajo es 0,1 s.
2. ¿Cómo se transporta (socket, ZMQ, fichero…)? ¿Podemos añadir una dependencia si hace falta? (§3.5.)
3. ¿Están sincronizados los relojes de la montura y de las cámaras, y con qué error? (§3.4.)
4. ¿Qué retraso máximo hay entre el cambio de estado y la llegada del mensaje? (§3.4, regla 7.)
5. ¿Hay `laser_firing` en el sistema, o es solo prevista? ¿Con qué granularidad (por pulso o por ráfaga)? (§4.)

### Cerradas el 14/12/2026 (antes abiertas para Juan)

- `laser_firing` usa su propio tipo `LaserFiringStatus`, no `MountSignalStatus` **[Decidido]** (§4; el tipo está aprobado en `contrato_salida.md`).
- El fichero de eventos admite `link_down` y `link_up` para simular cortes del enlace **[Decidido]** (§6; necesario para probar la fila 21 de `estados.md`).
- `signal_heartbeat_s ≤ mount_link_timeout / 5` **[Decidido]** (§3.3): un mensaje perdido no dispara el corte. El periodo concreto sigue como SUPUESTO.

### Siguen como SUPUESTO hasta la respuesta del ROA

- El periodo del latido (0,1 s), el retraso máximo (`max_signal_delay_s`, 0,25 s) y el historial (`signal_history_s`, 5 s). Se validan con la señal real cuando exista.
- `mount_link_timeout` (1 s) es **[Propuesta]** de `estados.md` §4.5; no se decide aquí.

### Contradicciones y ambigüedades de las fuentes (resueltas el 14/12/2026)

Se anotaron al redactar el borrador y se resolvieron así; pasan a la tabla de §10.

1. **`NotConfigured` frente a «inactiva» [Decidido].** `MountSignal::read()` devuelve y publica `NotConfigured`; la máquina de estados lo trata como inactiva (`estados.md` §6.2 y fila 20 de §8). (D14.)
2. **`estados.md` §6.3 frente a la fila 19 de §8 y §4.3 [Decidido].** Manda la fila 19: `Settling` solo en `Unstable`; en `Searching` y `Lost` se reinician los contadores; en `Tracking` no aplica. **Errata de redacción en `estados.md` §6.3 (habla de `Settling` en general); se corrige aparte.** (D15.)
3. **`Clock` [Propuesta].** `Clock` mínimo propio en `mount_signal` (`now()` y `utc_now()`), para no depender de `frame_source` (D7 de `arquitectura.md`). Moverlo a un sitio común se decide al implementar. (D11.)
4. **`laser_firing` y `mount_link_lost` [Decidido].** Resuelto por la regla del corte del enlace de `laser_firing` de §4: «no disparando», sin indicador propio y sin cambiar `contrato_salida.md`. (D16.)
5. **`LaserFiringStatus` [Decidido].** Es un tipo aprobado en `contrato_salida.md`; lo que sigue como **[Propuesta]** son sus valores (`arquitectura.md` D7). (D17.)
6. **Formato de la señal de montura en el contexto.** Añadir al `contexto_proyecto.md` §10 en la próxima actualización (no se toca aquí).

### Internas (las resolvemos nosotros)

- Si `Clock` se mueve a `frame_source_api` para que lo compartan la fuente y `mount_signal` (§5, §9 contradicción 3).
- Si hace falta una dependencia para el transporte (§3.5) y quién la pide al ROA.
- Valores de `signal_heartbeat_s`, `signal_history_s` y `max_signal_delay_s`: SUPUESTO hasta la respuesta del ROA; validar con la señal real cuando exista y anotarlo en `docs/experimentos/`.
- Dónde se configura la señal (parámetros, ruta del fichero de eventos): lo decide el diseño de configuración de la aplicación (issue 6 y siguientes).
- Cómo se muestra la señal en la GUI (botón, indicador, `mount_link_lost`): issue 9.

---

## 10. Decisiones tomadas y alternativas descartadas

Pensado para la memoria de I+D. Las decisiones de Juan del 14/12/2026 llevan **[Decidido]**; el resto, la etiqueta que se indica.

| # | Decisión | Alternativas descartadas y motivo | Etiqueta |
|---|---|---|---|
| D1 | La señal es un **nivel** repetido periódicamente (§3.1). | *Eventos de inicio y fin*: un `end` perdido deja la señal activa; el silencio no distingue un corte del enlace. *Nivel sin repetir*: sin detector del corte. | [Decidido] (14/12/2026) |
| D2 | «Activa» = la montura aplica offsets o está en tránsito; se desactiva **al terminar de mover** (opción a, §3.2). | *Al terminar de asentarse* (b): espera de asentamiento duplicada con el holdoff de `estados.md` (fila 19 de §8 y §4.3) y exige que el ROA defina «asentado». El asentamiento lo cubren el holdoff y `settle_frames` (`estados.md` fila 19 y §4.3). | [Decidido] (14/12/2026) |
| D3 | Latido de 0,1 s y `signal_heartbeat_s ≤ mount_link_timeout / 5` (§3.3). | *Latido igual al periodo del fotograma* (~0,25 s): un solo mensaje perdido casi dispara el corte. *Sin relación fija*: no se garantiza que un mensaje perdido no dé corte. | [Decidido] (14/12/2026), salvo el periodo de 0,1 s, que es SUPUESTO (lo fija quien envía: petición al ROA) |
| D4 | El corte se mide con un reloj monótono desde la **llegada** del último mensaje válido (§3.3). | *Con la hora UTC del mensaje*: exige relojes sincronizados. | [Decidido] (14/12/2026) |
| D5 | Asociación a fotogramas **conservadora**: `Active` si lo fue en algún instante de `[utc − u, utc + u]`; sin hora, el último valor (§3.4). | *Último mensaje ≤ `utc`*: ignora la incertidumbre. *Esperar al mensaje posterior*: retrasa el procesado hasta `u`. *Solo la llegada*: no sirve con ficheros ni en `Fast`. | [Decidido] (14/12/2026); los valores de 5 s y 0,25 s, SUPUESTO |
| D6 | Retraso máximo `max_signal_delay_s` = 0,25 s: los mensajes tardíos se aplican y se cuentan (§3.4, regla 7). | *Descartar los tardíos*: se perdería información válida. | Regla [Decidido] (14/12/2026); el valor, SUPUESTO |
| D7 | Mensaje: una línea JSON con `signal`, `active`, `utc` y `seq` (§3.6). | *Binario*: ilegible y difícil de simular. *Sin `seq`*: no se detectan pérdidas, duplicados ni desorden. | [Decidido] (14/12/2026) |
| D8 | El **transporte** no se fija aquí: lo decide el ROA (§3.5). Solo se fijan mensaje e interfaz. | *Fijar ZMQ*: no está en el entorno. *Sockets propios*: sin portabilidad estándar y sin dependencia nueva. Para la demo: fichero de eventos y botón. | [Decidido] (14/12/2026): no fijarlo hasta hablar con el ROA |
| D9 | `laser_firing` con el mismo formato, el mismo nivel con latido y un tipo propio `LaserFiringStatus`, solo informativa (§4). | *Reutilizar `MountSignalStatus`*: acopla dos señales distintas. *Indicador de corte propio*: cambia `contrato_salida.md`. | Tipo propio: [Decidido] (14/12/2026). Resto: [Propuesta] (`estados.md` §6.4; sugerencia del ROA, 05/12). El corte, en D16 |
| D10 | Interfaz: `MountSignal::read(FrameTime, index) noexcept` devuelve `MountReading {status, link_lost}`; `LaserFiring` análoga; entrada de mensajes por `MessageSink`; control manual por `ManualControl`; las fábricas son `noexcept` y las manual y por mensajes devuelven la señal junto con su control (`ManualMount`, `MessageMount` y sus análogas de `LaserFiring`) (§5). | *Una sola clase para las dos señales*: mezcla un tipo con indicador de corte y otro sin él. | [Propuesta] |
| D11 | `Clock` mínimo propio en `mount_signal` (`now()` y `utc_now()`), para no depender de `frame_source` (D7 de `arquitectura.md`). Moverlo a un sitio común se decide al implementar (§5, §9). | *Reutilizar el `Clock` de la fuente*: vive con `PacedSource` y `mount_signal` solo depende de `result`. *Moverlo ya a `frame_source_api`*: cambia la arquitectura. | [Propuesta] |
| D12 | Simulación: botón en la GUI, fichero de eventos (por hora o índice) y fuente con reloj inyectado; ninguna exige una dependencia (§6). | *Esperar a la señal real*: no se podría probar la máquina. | [Propuesta]; que el fichero de eventos admita `link_down` y `link_up`, [Decidido] (14/12/2026) |
| D13 | Pruebas de §7 (reloj inyectado, datos sintéticos, integración con `TrackingMachine`). | — | [Propuesta] |
| D14 | `MountSignal::read()` devuelve y publica `NotConfigured`; la máquina de estados lo trata como inactiva (`estados.md` §6.2, fila 20) (§5, §9). | *Devolver `Inactive` con la señal sin configurar*: se perdería la diferencia entre «sin señal» y «señal inactiva» en el resultado (`contrato_salida.md`). | [Decidido] (14/12/2026) |
| D15 | Para la desactivación manda la fila 19 de `estados.md`: `Settling` solo en `Unstable`; en `Searching` y `Lost` se reinician los contadores; en `Tracking` no aplica. La redacción de `estados.md` §6.3 es una errata (habla de `Settling` en general) y se corrige aparte (§9). | *Seguir la redacción de §6.3*: contradice la fila 19 y §4.3. | [Decidido] (14/12/2026) |
| D16 | Si el enlace de `laser_firing` se corta más de `mount_link_timeout`, se trata como «no disparando» (`Inactive`), sin indicador de corte propio y sin cambiar `contrato_salida.md` (§4). | *`laser_firing_link_lost`*: exige cambiar el contrato de salida, ya aprobado. | [Decidido] (14/12/2026) |
| D17 | `LaserFiringStatus` es un tipo aprobado en `contrato_salida.md`; lo que sigue como [Propuesta] son sus valores (`arquitectura.md` D7). | — | [Decidido] (14/12/2026) (el tipo); [Propuesta] (los valores) |
| — | Lo de §2 (prioridad absoluta, no configurada → inactiva, corte, holdoff, `laser_firing` informativa, tipos y módulo) se copia de `estados.md` y `arquitectura.md` con sus etiquetas. | — | Ver §2 |
