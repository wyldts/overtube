#pragma once

// Volumen del sistema (el de los botones de la consola), en 0-100, de la
// salida activa (altavoz, auriculares, TV...). Lo usan las barras de volumen
// de OverTube para enseñar lo que de verdad se oye y moverse con los botones.
namespace system_volume {

// Desde el bucle del reproductor (va limitado a una vez cada 100 ms).
void Tick();
// 0-100, o -1 si no se puede leer.
int Percent();
// Sube el volumen del sistema al primer escalón que llegue a percent.
// Devuelve el porcentaje que queda (el de antes si no se pudo).
int RaiseTo(int percent);

}  // namespace system_volume
