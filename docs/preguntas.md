# Preguntas abiertas sobre la detección del satélite (issue #27)

Fecha: 2026-12-28. Las posiciones son píxeles (x, y) del fotograma completo. La cámara RASA tiene 1,932″/px.

## Para el ROA

### Qué se ve en las imágenes

1. **TERRASARX, RASA, serie `2026-10-28_18_42_08Z`: hay dos puntos brillantes.** Uno está en la punta del haz
   (3084, 2066) y otro a su izquierda (3038, 2069), separados unos 47 px (90″). Sabemos que la punta se lleva al objeto
   más un offset Az/El. ¿TerraSAR-X es el de la punta, o en esa serie se disparaba con offset y es el otro? ¿El segundo
   punto es TanDEM-X? Ahora mismo el detector marca el de la izquierda.
2. **TANDEMX:** también aparece un segundo objeto blanco brillante. ¿Es TerraSAR-X? ¿Cuál era el objetivo?
3. **STARLETTE:** el satélite es tan tenue que casi nunca lo localizamos a ojo. ¿Lo ven ustedes en esas series?
4. **RASA, punto fijo en (3065, 2008):** no se mueve en series de ETALON2 ni de PAZ. ¿Es un defecto conocido del
   sensor?

### Datos que necesitamos

5. **¿Tienen la posición real del satélite en alguna serie,** aunque sea marcada a mano? Es para saber si es posible hacer comprobaciones de verdadero positivo, falso positivo, verdadero negativo, falso negativo.
6. **¿En qué series y en qué momentos estaba encendido el láser?**
7. **¿Pueden grabar unos segundos del mismo objetivo con el láser encendido y apagado?**
8. **Hora de la montura y de las cámaras:** ¿el reloj de `posiciones.dat` y el del PC de captura están sincronizados
   (NTP, GPS)? Si no, ¿qué diferencia puede haber?

### Condiciones de funcionamiento

9. **Error de apuntado:** ¿a qué distancia del centro puede quedar el satélite? Buscamos en un radio de 250 px
   alrededor de (3060, 2110), un centro que hemos estimado nosotros. ¿Es correcto o hay un valor calibrado?
10. **Offset entre la punta del haz y el objeto:** ¿de qué tamaño suele ser cuando disparan con offset?
11. **Satélite en la punta del haz:** con el haz bien apuntado, el objeto queda bajo la punta. ¿Lo distinguen ustedes a
    ojo en la RASA en ese caso?
12. **La punta del haz satura en la RASA** y un objeto situado ahí no se ve ni en la imagen en bruto (serie
    TERRASARX `2026-10-28_18_42_08Z`, fotogramas 65 a 100). ¿Se puede evitar con menos exposición o ganancia, o
    atenuando el láser antes de la cámara? Eliminar el haz con un filtro no sirve sin más, porque su punta indica dónde
    está el láser.
13. **Satélite en sombra:** ¿se observan satélites que no reflejan luz solar? En la 585MC separamos el satélite del
    láser por el color, y eso necesita luz blanca.
14. **Qué se espera del detector:** ¿hay un brillo mínimo o una precisión de centroide exigidos? ¿Es preferible que
    no dé ninguna posición a que dé una dudosa?
15. **Si se pierde el satélite y aparece otro objeto,** hoy el detector se engancha a él y lo publica como válido
    (serie TERRASARX, fotograma 70). ¿Qué debe hacer: seguir con el nuevo, mantener la última posición sin dar medida,
    o avisar y esperar al operador?
16. **¿A qué velocidad se mueve el satélite en la imagen** durante el seguimiento, normalmente y como máximo? En
    sintéticas, a 1 píxel por fotograma y sin saturar, en la RASA casi deja de detectarse.
