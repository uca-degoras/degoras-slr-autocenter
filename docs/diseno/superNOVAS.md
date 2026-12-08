# Issue 17 — Diseño de Apuntado Astrométrico con SuperNOVAS `[SUPUESTO]`

## Punto 2 del Issue 17 `[SUPUESTO]`

### 1. EOP interpolados por imagen

Para esto se realizará una interpolación lineal de algunos valores de las filas de la tabla EOP (`xp`, `yp` y `UT1 - UTC`) obtenidas mediante fechas julianas (comienzo del día a las `00:00` se representa con la parte decimal `.5`) adyacentes al momento en el que se tomó la imagen, teniendo en cuenta el tiempo de exposición de la imagen (lo que se tardó en obtenerla si es que es necesario) mediante esta fórmula con el tiempo de inicio de captación de la imagen (`t_inicio`) y el tiempo que tardó en tomarse esta (`t_exp`), se da por supuesto que ya lo tenemos:

$$t_{\text{imagen}} = t_{\text{inicio}} + \frac{t_{\text{exp}}}{2}$$

Este es el momento medio de obtención de la imagen que nos servirá como referencia. Este lo convertiremos a su fecha juliana y se le resta `2400000.5` para así obtener el día (`MJD_imagen`) que buscar en la tabla EOP para así obtener la fila que se busca teniendo en cuenta la parte entera (`MJD_0`, días transcurridos desde medianoche del 17 de noviembre de 1858). La parte decimal (`f`) indica el transcurso total del día en el que se tomó la foto.

Este valor de la tabla se interpola con el día siguiente o consecuente (`MJD_1`) de la siguiente forma (por ejemplo, `xp(MJD_0)` es igual a la entrada de la tabla EOP del día en fecha juliana `MJD_0`):

$$x_p(t_{\text{imagen}}) = x_p(\text{MJD}_0) + f \cdot \big[x_p(\text{MJD}_1) - x_p(\text{MJD}_0)\big]$$

$$y_p(t_{\text{imagen}}) = y_p(\text{MJD}_0) + f \cdot \big[y_p(\text{MJD}_1) - y_p(\text{MJD}_0)\big]$$

Se emplea una interpolación lineal ya que el movimiento del polo a través del día varía de forma continua y lenta.

A su vez debemos interpolar `UT1 - UTC`, que es otro valor dentro de la fila obtenida de la tabla EOP, para conocer cuánto ha girado la Tierra alrededor de su eje en comparación a su estimación de tiempo real ya que su velocidad de giro no es constante al verse afectada por varias variables. Se obtiene de esta forma:

$$(\text{UT1}-\text{UTC})(t_{\text{imagen}}) = (\text{UT1}-\text{UTC})(\text{MJD}_0) + f \cdot \big[(\text{UT1}-\text{UTC})(\text{MJD}_1) - (\text{UT1}-\text{UTC})(\text{MJD}_0)\big]$$

De nuevo de forma lineal ya que el cambio es continuo.

### 2. `TAI − UTC`

Para obtener esta diferencia se debe acudir a una fuente oficial del IERS (si se quiere procesar imágenes de años anteriores) o directamente de la tabla EOP anteriormente mencionada, si es que de la que se obtiene lo trae.

* Esta diferencia varía de forma escalonada (en valores enteros), esto implica que no la podemos calcular. Se van introduciendo segundos intercalares (*leap seconds*) cuando se ve conveniente.
* La diferencia que se tendrá en cuenta será la más próxima sin superar la fecha de la imagen (en fecha juliana).

### 3. Flujo `novas_make_frame` $\rightarrow$ `novas_sky_pos` $\rightarrow$ `novas_app_to_hor`

#### 3.1. `novas_make_frame` (1 vez por imagen)

Dentro del procesamiento de una misma imagen, para lograr mayor eficiencia, `novas_make_frame` se ejecuta solo una vez por cada imagen.

* **Entradas que recibe:**
  * **Modos de precisión:** queremos `NOVAS_FULL_ACCURACY`.
  * **Ubicación del observador:** ya obtenido en `horizon.cpp`.
  * **Escalas de tiempo:** referido a `TAI - UTC` y `UT1 - UTC`.
  * **Movimiento del polo:** interpolación calculada antes (`xp`, `yp`), ambas en arcosegundos siendo `xp` a lo largo del meridiano de Greenwich (`0º`) e `yp` del de `90º Oeste` o `270º Este`.
* **Devuelve:** una estructura `novas_frame`.

#### 3.2. `novas_sky_pos` (1 vez por estrella)

A la hora de procesar las estrellas de una imagen, se llama 1 vez por estrella a `novas_sky_pos` que utiliza un catálogo moderno de coordenadas fijas de estrellas para predecir dónde se encontrará la estrella en el cielo real dado el instante de la captura.

* **Entradas que recibe:**
  * **Objeto celeste:** junto con sus valores característicos (ascensión recta, declinación, movimientos propios, paralaje y velocidad radial) en referencia a la época `J2000.0`.
  * **Marco:** `novas_frame`, calculado antes en `novas_make_frame`.
  * **Sistema de referencia de salida:** puede ser `NOVAS_TOD` (*True of Date*, ecuador y equinoccio verdaderos de la fecha) o `NOVAS_CIRS` (*Celestial Intermediate Reference System*). No mezclar debido a que si no ocurre un error de alrededor `18"`.
* **Devuelve (`sky_pos`):** ascensión recta aparente en horas (`ra`), declinación aparente en grados (`dec`) y vector unitario topocéntrico (`r_hat`).

#### 3.3. `novas_app_to_hor` (1 vez por estrella)

También se llama una vez por estrella a `novas_app_to_hor` con lo que, dada la posición aparente, obtiene las coordenadas aparentes en azimut y elevación (horizonte local).

* **Entradas que recibe:**
  * **Marco:** `novas_frame`, calculado antes en `novas_make_frame`.
  * **Sistema de entrada:** debe coincidir con el usado en `novas_sky_pos` (`NOVAS_TOD` o `NOVAS_CIRS`).
  * **Posición aparente:** `ra` y `dec` calculados antes en `novas_sky_pos`.
  * **Modelo de refracción:** `NOVAS_NO_ATMOSPHERE` (no hace ningún cálculo, devuelve posición geométrica pura), `NOVAS_STANDARD_ATMOSPHERE` o `NOVAS_WEATHER_AT_LOCATION` (aplica corrección por refracción empleando presión y temperatura estándar o las que estén registradas). Se utilizará la indicada por el cliente, ya sea la *standard* o la *weather_at_location* dependiendo de si se quiere con los valores del día específico o los estándares.
* **Devuelve:** `az` (azimut, `[0º, 360º)`) y `el` (elevación, `[-90º, +90º]`), ambos en grados.

> **Nota sobre ángulo paraláctico:** Para obtener el ángulo paraláctico si se sigue requiriendo, SuperNOVAS implementa `novas_epa(&frame, ra, dec)`.

### 4. Unidades de `xp`/`yp` comprobadas en `novas.h`

Como ya se indicó antes, ambas deben estar en arcosegundos siendo `xp` a lo largo del meridiano de Greenwich (`0º`) e `yp` del de `90º Oeste` o `270º Este`.

* Además: `|xp| < 1.0"` y `|yp| < 1.0"`.
* Tener cuidado si se cargan archivos que los traten en miliarcosegundos.

## Punto 3 del Issue 17 `[SUPUESTO]`

Sobre las condiciones que suponer y tratar para la refracción a tener en consideración y corregir en la llamada a `novas_app_to_hor`, el parámetro descrito como modelo de refracción se debe utilizar `NOVAS_STANDARD_ATMOSPHERE` hasta otra especificación dada. `[SUPUESTO]`

Ahora, si necesitásemos trabajar con datos reales y actuales de presión, temperatura y humedad (marcar `NOVAS_WEATHER_AT_LOCATION`) se obtendrían de la siguiente fuente:

* **Presión atmosférica:** medida a la altitud de la estación (`98.2684 m`) y también obtenida de la página meteorológica del ROA o registros instrumentales de ellos (como el del 28 de octubre).
* **Temperatura ambiente:** obtenida de la página meteorológica del ROA o registros instrumentales de ellos (como el del 28 de octubre).
* **Humedad relativa:** obtenida de la página meteorológica del ROA o registros instrumentales de ellos (como el del 28 de octubre).

> **Fuente oficial del ROA:** <https://www2.roa.es/cgi-bin/meteosf.cgi> `[SUPUESTO]`

En `novas_app_to_hor` se utiliza directamente la presión y temperatura debido a que la humedad tiene un efecto de variación menor a `1"`, pero es importante dejar marcadas las 3 puesto que caracterizan en su completitud el momento de la observación (en nuestro caso `28/10`).