# experimentos
Registro de experimentos: técnica, parámetros, datos usados, resultado y decisión. Incluye también lo descartado.

## Tests de integración

Los tests de integracion se componen por `IT_SpotSfel` y `IT_SolveRasa`. Para ejecutarse, necesitan de:
1. La base de datos D80. Instrucciones de como descargarla en `docs/dpot-databases_LEEME.txt`
2. La carpeta images. Esta se puede extraer del .zip suministrado por el cliente en el archivo MEGA de recursos. La carpeta deberá incluirse en la raíz del proyecto.

Ambas carpetas NO serán inlcuidas en el repo.

Una vez listo el entorno, podemos ejecutar las pruebas. El único parámetro será el preset deseado, y anteriormente compilado. Tomamos como ejemplo el preset clang64-rel:

        cmake --preset clang64-rel
        cmake --build --preset clang64-rel
        ctest --preset clang64-rel

### Tiempos medios
Tras varios tests ejecutados para cada toolchain, tenemos el siguiente tiempo medio de plate solving:

| Preset | Tiempo medio (s) |  |  |
|---|---|---|---|
| clang64-deb | 5,597 | 
| clang64-rel | 1,024 | 
| ucrt64-deb | 4,369 | 
| ucrt64-rel | 1,001 | 
| Total | 2,997 | 



