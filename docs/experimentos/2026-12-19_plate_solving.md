# Tiempo de plate solving y tests de integración
- **Fecha:** 2026-12-19 · **Autor:** Adrián · **Issue:** #29
- **Pregunta:** Comprobar si el plate solving realmente tarda 12-17 ms
- **Resultado esperado:** 12-17 ms por solve, según la cifra del ROA

## Técnica
El método a utilizar será el modo a ciegas. Las mediciones se harán a Solver::solve, descartando los tiempos de carga de la base de datos, creación del índice o lecturas de las fotos.

## Parámetros
| Parámetro | Valor |
| --- | --- |
| Toolchain | ucrt64 y clang64 |
| Compilacion | release |
| Modo | A ciegas |
| Base de estrellas | D80 | 
| Repeticiones | 50  | 
| Hilos | 16 |
| Lectura del PNG | Fuera del tiempo de medición |
| Indice | Fuera del tiempo de medición |

## Datos usados
En este experimento de serie real del paquete ROA entregado el 17/11/2026 usamos la base de datos `D80`. También usamos las imagenes de la cámara `RASA-8 + ASI2600MM Pro`, obtenidas el 28/10/2026 por la noche, alojadas en la carpeta `images`.

## Métrica
El plate solving se mide en memoria y se mide en ms.

## Resultado
Tras varios tests ejecutados para cada toolchain, tenemos el siguiente tiempo medio de plate solving:

| Preset | Astro | Tiempo medio (ms)
|---|---|---
| clang64 | ALTAIR | 7.912
| | FK51481 | 8.149
| | MATAR | 7.741
| | POLARIS | 7.391
| | Total | 7.798
| ucrt64 | ALTAIR | 8.094 
| | FK51481 | 8.363 
| | MATAR | 8.046
| | POLARIS | 7.535
| | Total | 8.010

Nos quedamos con unos ~8 ms de plate solving.

## Comparación con lo esperado
Los resultados no coinciden exacramente con las expectativas del experimento, pues tenemos un tiempo medio de plate solving incluso menor al sugerido por el ROA (12-17 ms). 

## Limitaciones
Este experimento tiene en ceunta la cámara RASA-8 + ASI2600MM Pro, pero no la SFEL con ASI585MC. 

Además, las imágenes no cubren todo tipo de cielos. No aparecen fotos con nubes, Luna o pocas estrellas, cuyo plate solving podría tardar más o siquiera detectarse. 

También usamos un número limitado de imágenes, por lo que el resultado puede verse sesgado a esta muestra y no ser representativo de las demás imagenes disponibles. 

En cuánto a los métodos, solo contamos el tiempo del plate solving de las estrellas Fk5. Ignoramos la lectura del PNG ni la creación del índice. Tampoco se contempla el modo con pistas.

Por último, puntuar que las mediciones se realizan en un solo equipo, cuando dependen del número de hilos y del procesador.

## Cómo repetirlo
Una vez listo el entorno, con la base de estrellas y la carpeta images en su sitio, podemos ejecutar las pruebas. El único parámetro será el preset deseado, y anteriormente compilado. Tomamos como ejemplo el preset clang64-rel:

        cmake --preset clang64-rel
        cmake --build --preset clang64-rel
        ctest --preset clang64-rel