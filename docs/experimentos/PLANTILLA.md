# Plantilla del registro de experimentos 
Cada experimento comenzará con una copia de la plantilla con nombre `AAAA-MM-DD_tema.md`

Por ejemplo, `2026-12-09_pendiente.md`

---

La plantilla del registro tendrá este esqueleto

# <Título del experimento>
- **Fecha:** AAAA-MM-DD · **Autor:** <nombre> · **Issue:** #NN
- **Pregunta:** <qué queremos saber>
- **Resultado esperado:** <que esperamos obtener y de dónde sale esa expectativa>

## Técnica
<método probado>

## Parámetros
| Parámetro | Valor |
| --- | --- |

## Datos usados
<serie real (ruta, cámara, fecha) o sintética (generador y semilla)>

## Métrica
<cómo se mide>

## Resultado
| Caso | Valor |
| --- | --- |

## Comparación con lo esperado
<¿coincide? Si no, por qué creemos que no ha coincidido>

## Coste por fotograma
<ms por fotograma; equipo; toolchain ucrt64/clang64>

## Decisión
<elegida / descartada / pendiente, y por qué>

## Limitaciones
<qué no cubre>

## Cómo repetirlo
\<comando o script\>

<details>
<summary>Ver ejemplo rellenado</summary>

# Tiempo plate solving
- **Fecha:** 2026-12-10 · **Autor:** Adriana · **Issue:** #29
- **Pregunta:** Comprobar si el plate solving realmente tarda 12-17 ms
- **Resultado esperado:** 12-17 ms por solve, según la cifra del ROA

## Técnica
El método que utilizamos es el modo a ciegas

## Parámetros
| Parámetro | Valor |
| --- | --- |
| Lectura del PNG | Fuera del tiempo de medición |
| Tipo de compilacion | release |
| Repeticiones | pendiente | 
| Base de estrellas | D80 | 
| Modo | a ciegas |
| Indice | Fuera del tiempo de medición |
| Toolchain | ucrt64 y clang64 |
| Hilos | 16 |

## Datos usados
En este experimento de serie real del paquete ROA entregado el 17/11/2026 usamos `pendiente` imágenes para el experimento. Para ello, usamos la cámara RASA-8 + ASI2600MM Pro cuyas imágenes se obtuvieron el 28/10/2026 por la noche y se pueden ver en esta ruta `images/RASA-8_ASI2600MMPRO/<OBJETIVO>/*/*.PNG`

## Métrica
El plate solving se mide en memoria sin contar la lectura del PNG y se mide en ms

## Resultado
| Caso | Valor |
| --- | --- |
| ucrt64 | pendiente ms |
| clang64 | pendiente ms |

## Comparación con lo esperado
Pendiente

## Coste por fotograma
Pendiente

## Decisión
pendiente

## Limitaciones
En este experimento medimos solo con la cámara RASA-8 + ASI2600MM Pro pero no con la SFEL con ASI585MC además de que las imágenes no cubren todo tipo de cielos ya que no hay con nubes, Luna o pocas estrellas por lo que podrían tardar más o no detectarlas del todo. También usamos un número limitado de imágenes por lo que puede no cumplir con todas las imágenes disponibles y en cuánto a los métodos, no se mide el modo con pista, tampoco incluimos la lectura del PNG dentro del tiempo además de contar con el índice ya creado y solo contamos con la medida de las estrellas Fk5 y el solve. Por último, contamos que medimos en 1 solo ordenador y depende del número de hilos y del procesador

## Cómo repetirlo
pendiente

</details>