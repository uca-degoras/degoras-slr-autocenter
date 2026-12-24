# mount_signal
Entrada de las señales externas: «montura aplicando offsets / en tránsito» y la futura `laser_firing` (solo informativa). Mientras la señal real del ROA no exista, hay una implementación manual (botón), una por guion (fichero de eventos, reproducible) y una por mensajes con reloj inyectable (para probar el corte del enlace). Sin dependencia de Qt; ninguna función lanza.

Contrato: `docs/diseno/senales_externas.md` (§3 a §7) y `docs/diseno/arquitectura.md` §7. Depende solo de `result` (tipos `tracking::MountSignalStatus` y `tracking::LaserFiringStatus`).

- `degoras/mount_signal/mount_signal.hpp`: `MountSignal`, `LaserFiring`, `Clock`, `MessageSink`, `ManualControl` y las fábricas `make_*`.
- Una señal sin configurar da `NotConfigured`; la manual no tiene enlace (nunca hay corte); la de guion y la de mensajes aplican la ventana conservadora de §3.4 y el corte de §3.3 (por defecto 1 s).
- `laser_firing` usa las mismas reglas pero devuelve solo su estado: con el enlace cortado da `Inactive`, sin indicador, y no cambia el estado del objetivo.
