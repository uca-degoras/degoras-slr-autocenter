# Tiempo de plate solving y tests de integración
- **Fecha:** 2026-12-19 · **Autor:** Adrián · **Issue:** #29
- **Pregunta:** ¿Se ejecutan los test de integración correctamente? ¿Cuál es el tiempo medio de plate solving?
- **Resultado esperado:** Test ejecutados correctamente con unos 12-17 ms por solve, según la cifra del ROA.

## Técnica
Para comprobar la ejecución de los tests, se compilará cada toolchain para ejecutar ctest. Comprobando así que no dan error ni se saltan.

Respecto al plate solving, el método a utilizar será el modo a ciegas. Las mediciones se harán a Solver::solve, descartando los tiempos de carga de la base de datos, creación del índice o lecturas de las fotos. Las repeticiones y mediciones serán  tomadas con un script auxiliar, omitiendo así los tiempos que no deseamos recoger en el experimento.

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
Los tests de integración se componen por `IT_SpotSfel` y `IT_SolveRasa`. Para ejecutarse, necesitan de:
1. La base de datos `D80`. Instrucciones de como descargarla en `docs/dpot_databases_LEEME.txt`
2. La carpeta `images`. Esta se puede extraer del .zip suministrado por el ROA en el archivo MEGA de recursos. La carpeta deberá incluirse en la raíz del proyecto.

De la carpeta images solo serán usadas las tomadas por la cámara `RASA-8 + ASI2600MM Pro`, obtenidas el 28/10/2026 por la noche.

## Métrica
La ejecución de los tests puede ser correcta, errónea o saltada (Esto ocurre cuando faltan datos, como la base de estrellas).

El plate solving se mide en memoria y en ms.

## Resultado
Tras varios tests ejecutados para cada toolchain, tenemos el siguiente tiempo medio de plate solving:


| Preset | Astro | Tiempo medio | Mediana | Min - Max |
| --- | --- | --- | --- | --- |
| ucrt64 | ALTAIR | 7.757 | 7.690 | 7.507 - 8.779 |
| | FK51481 | 7.904 | 7.823 | 7.677 - 8.591 |
| | MATAR | 7.800 | 7.786 | 7.579 - 8.613 |
| | POLARIS | 7.491 | 7.434 | 7.307 - 8.198 |
| | Total | 7.738 | 7.737 | 7.307 - 8.779 |
| --- | --- | --- | --- | --- |
| clang64 | ALTAIR | 7.499 | 7.435 | 7.289 - 8.165 |
| | FK51481 | 7.807 | 7.759 | 7.425 - 8.728 |
| | MATAR | 7.615 | 7.516 | 7.374 - 8.334 |
| | POLARIS | 7.431 | 7.307 | 7.114 - 8.229 |
| | Total | 7.588 | 7.513 | 7.114 - 8.728 |

Nos quedamos con unos ~8 ms de plate solving.

## Comparación con lo esperado
Los resultados no coinciden exactamente con las expectativas del experimento, pues tenemos un tiempo medio de plate solving incluso menor al sugerido por el ROA (12-17 ms). 

Además, los dos tests pasan correctamente.

## Limitaciones
Este experimento tiene en cuenta la cámara RASA-8 + ASI2600MM Pro, pero no la SFEL con ASI585MC. 

Además, las imágenes no cubren todo tipo de cielos. No aparecen fotos con nubes, Luna o pocas estrellas, cuyo plate solving podría tardar más o siquiera detectarse. 

También usamos un número limitado de imágenes, por lo que el resultado puede verse sesgado a esta muestra y no ser representativo de las demás imagenes disponibles. 

En cuánto a los métodos, solo contamos el tiempo del plate solving de las estrellas Fk5. Ignoramos la lectura del PNG ni la creación del índice.

Por último, puntuar que las mediciones se realizan en un solo equipo, cuando dependen del número de hilos y del procesador (Intel i5-12600KF; 10 cores, 16 threads).

## Cómo repetirlo
Una vez listo el entorno, con la base de estrellas y la carpeta images en su sitio, podemos ejecutar las pruebas. El único parámetro será el preset deseado, y anteriormente compilado. Tomamos como ejemplo el preset clang64-rel:

        cmake --preset clang64-rel
        cmake --build --preset clang64-rel
        ctest --preset clang64-rel

Para el tiempo de plate solving:

1. Compilar y ejecutar el ctests al menos una vez (Como se muestra areriba). Así se crea el índice.
2. Activar el script auxiliar con

        -DEGORAS_BUILD_BENCH=ON

3. Ejecutar

        cmake --build --preset clang64-rel --target BM_SolveRasa

4. Lanzar el ejecutable con el número de repeticiones deseadas como argumento
   
   clang
        
        S:\bt\x64-mingw-clang-dynamic-release\degoras-slr-autocenter\clang64-dynamic-release\tests\bench\BM_SolveRasa.exe [repeticiones]
   ucrt
        
        S:\bt\x64-mingw-ucrt-dynamic-release\degoras-slr-autocenter\ucrt64-dynamic-release\tests\bench\BM_SolveRasa.exe [repeticiones]